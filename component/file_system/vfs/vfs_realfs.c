/*
 * VFS adapter for REALFS.
 *
 * REALFS stores whole files (create / atomic-replace), so this adapter bridges
 * POSIX-style streaming I/O onto it:
 *   - read-only opens read straight through realfs_read() with a position cursor;
 *   - any write/append/update mode buffers the whole file in RAM and flushes it
 *     with one realfs_write() on fflush/close (matches REALFS's write model and
 *     the KB~hundreds-KB UI-asset size range).
 *
 * Directories are virtual in REALFS (flat hash space), so mkdir/rmdir are
 * no-ops and readdir is unsupported for now (no enumeration API in the core).
 */
#include "platform_autoconf.h"

#if defined(CONFIG_VFS_REALFS_INCLUDED)

#include <string.h>
#include <sys/stat.h>
#include "ameba.h"
#include "vfs.h"
#include "vfs_realfs.h"
#include "os_wrapper.h"
#include "realfs.h"
#include "realfs_bdev_sd.h"
#include "realfs_bdev_flash.h"
#if defined(CONFIG_REALFS_FLASH_NAND_LBM) || defined(CONFIG_REALFS_SECOND_FLASH_NAND)
#include "realfs_erasedev_lbm.h"
#endif
#if defined(CONFIG_REALFS_FLASH_NOR_MAP)
#include "realfs_erasedev_nor.h"
#endif
#if defined(VFS_RAM_REALFS)
#include "realfs_bdev_ram.h"
#endif

/* Erase-aware (route-B) mode is used by raw NAND (via LBM, on-chip or external)
 * and the NOR@512B map. */
#if defined(CONFIG_REALFS_FLASH_NAND_LBM) || defined(CONFIG_REALFS_FLASH_NOR_MAP) \
	|| defined(CONFIG_REALFS_SECOND_FLASH_NAND)
#define REALFS_EDEV_MODE   1
#endif

#define RFS_BLOCK_SIZE   4096u

/* NOR@512B map mode: physical page = 512 B (block = 496 B after the 16 B page
 * header); each 4 KB NOR sector is one 8-page segment. */
#define RFS_NOR_MAP_PAGE_SIZE   512u

/* On-chip flash REALFS lives on VFS1 or VFS2 (Kconfig allows only one of them). */
#if defined(CONFIG_REALFS_FLASH)
#if defined(CONFIG_VFS1_REALFS)
#define RFS_FLASH_TARGET   VFS_TARGET_FLASH_VFS1
#define RFS_FLASH_REGION   VFS1
#else
#define RFS_FLASH_TARGET   VFS_TARGET_FLASH_VFS2
#define RFS_FLASH_REGION   VFS2
#endif
#endif

/* One instance per storage medium (on-chip flash / second flash / SD / RAM), each
 * ~17 KB BSS, only the ones Kconfig selects are built. vfs passes the instance to
 * every callback as `fs` (user->fs), so the callbacks never touch a global. */
struct rfs_inst {
	struct realfs      rfs;
	struct realfs_bdev bdev;
#if defined(REALFS_EDEV_MODE)
	struct realfs_erasedev edev;   /* erase-device backend (NAND-LBM / NOR-map) */
#endif
	volatile uint8_t   mounted;
};

#if defined(CONFIG_REALFS_FLASH)
static struct rfs_inst g_inst_flash;
#endif
#if defined(CONFIG_REALFS_SECOND_FLASH_NAND)
static struct rfs_inst g_inst_second;
#endif
#if defined(CONFIG_REALFS_SD_MODE)
static struct rfs_inst g_inst_sd;
#endif
#if defined(VFS_RAM_REALFS)
static struct rfs_inst g_inst_ram;
#endif

static struct rfs_inst *rfs_get_inst(int target)
{
	switch (target) {
#if defined(CONFIG_REALFS_FLASH)
	case RFS_FLASH_TARGET:
		return &g_inst_flash;
#endif
#if defined(CONFIG_REALFS_SECOND_FLASH_NAND)
	case VFS_TARGET_SECOND_FLASH:
		return &g_inst_second;
#endif
#if defined(CONFIG_REALFS_SD_MODE)
	case VFS_TARGET_SD:
		return &g_inst_sd;
#endif
#if defined(VFS_RAM_REALFS)
	case VFS_TARGET_RAM:
		return &g_inst_ram;
#endif
	default:
		return NULL;
	}
}

void *realfs_get_inst(int target)
{
	return rfs_get_inst(target);
}

volatile uint8_t *realfs_get_mount_flag(int target)
{
	struct rfs_inst *inst = rfs_get_inst(target);
	return inst ? &inst->mounted : NULL;
}

#if defined(REALFS_ENABLE_DEBUG) || defined(REALFS_EDEV_MODE)
static struct rfs_inst *const g_insts[] = {
#if defined(CONFIG_REALFS_FLASH)
	&g_inst_flash,
#endif
#if defined(CONFIG_REALFS_SECOND_FLASH_NAND)
	&g_inst_second,
#endif
#if defined(CONFIG_REALFS_SD_MODE)
	&g_inst_sd,
#endif
#if defined(VFS_RAM_REALFS)
	&g_inst_ram,
#endif
};

/* The no-argument dump helpers act on the first mounted instance, in the order above. */
static struct rfs_inst *rfs_primary(void)
{
	for (u32 i = 0; i < sizeof(g_insts) / sizeof(g_insts[0]); i++) {
		if (g_insts[i]->mounted) {
			return g_insts[i];
		}
	}
	return NULL;
}
#endif

/* Serialises every operation that touches core state (an instance's shared io_buf /
 * bm_cache / meta_cache / transaction buffers, plus the file-scope scratch g_ea_pgbuf /
 * g_ea_batch in realfs.c, which every instance shares - hence ONE lock for all instances).
 * The REALFS core is single-threaded and the VFS layer does not
 * serialise per-file I/O (littlefs/fatfs rely on their own reentrancy locks),
 * so without this two concurrent fwrite/fopen would corrupt each other.
 * Created on the first mount/format and kept for the process lifetime (never
 * deleted, so an in-flight op can never race a lock teardown).  Handle-local
 * ops (seek/tell/eof and buffered-mode memcpy read/write) don't take it. */
static rtos_mutex_t g_rfs_lock = NULL;

static void rfs_lock_init(void)
{
	if (g_rfs_lock == NULL) {
		rtos_mutex_create(&g_rfs_lock);
	}
}
static inline void rfs_lock(void)
{
	if (g_rfs_lock) {
		rtos_mutex_take(g_rfs_lock, MUTEX_WAIT_TIMEOUT);
	}
}
static inline void rfs_unlock(void)
{
	if (g_rfs_lock) {
		rtos_mutex_give(g_rfs_lock);
	}
}

/* Per-open handle stored in vfs_file->file.
 * write_mode: 0 = read-only, 1 = streaming write ("w"), 2 = buffered write */
struct rfs_fh {
	int      write_mode;
	int      can_read;
	int      dirty;                    /* buffered write mode only */
	uint32_t pos;
	char     path[REALFS_MAX_NAME + 1];
	struct realfs_file     *rf;        /* read mode only */
	struct realfs_write_ctx *wctx;     /* streaming write mode (write_mode=1) */
	uint8_t *wbuf;                     /* buffered write mode (write_mode=2) */
	uint32_t wsize;
	uint32_t wcap;
};

/* ---- write-buffer helpers ------------------------------------------------- */
static int rfs_ensure(struct rfs_fh *h, uint32_t need)
{
	if (need <= h->wcap) {
		return 0;
	}
	uint32_t ncap = h->wcap ? h->wcap : 256;
	while (ncap < need) {
		ncap <<= 1;
	}
	uint8_t *nb = (uint8_t *)rtos_mem_malloc(ncap);
	if (!nb) {
		return -1;
	}
	if (h->wsize) {
		memcpy(nb, h->wbuf, h->wsize);
	}
	if (h->wbuf) {
		rtos_mem_free(h->wbuf);
	}
	h->wbuf = nb;
	h->wcap = ncap;
	return 0;
}

/* Load the current on-disk contents into the write buffer (for a/a+/r+). */
static int rfs_preload(struct rfs_inst *inst, struct rfs_fh *h, int required)
{
	/* struct realfs_file holds a 4 KB inode buffer: keep it off the (possibly small) caller stack */
	struct realfs_file *rf = (struct realfs_file *)rtos_mem_malloc(sizeof(*rf));
	if (!rf) {
		return -1;
	}
	int ret = 0;
	if (realfs_open(&inst->rfs, h->path, rf)) {
		ret = required ? -1 : 0;      /* not found */
		goto out;
	}
	uint32_t sz = rf->file_size;
	if (sz) {
		h->wbuf = (uint8_t *)rtos_mem_malloc(sz);
		if (!h->wbuf) {
			ret = -1;
		} else if (realfs_read(rf, h->wbuf, 0, sz) != (int)sz) {
			rtos_mem_free(h->wbuf);
			h->wbuf = NULL;
			ret = -1;
		} else {
			h->wsize = sz;
			h->wcap  = sz;
		}
	}
	realfs_close(rf);
out:
	rtos_mem_free(rf);
	return ret;
}

/* Directories are only name prefixes here, but a name cannot be a file and a directory at once (POSIX ENOTDIR).
 * Returns 1 when a proper prefix of `path` ("a", "a/b" for "a/b/c") is an existing file. Caller holds the lock.
 * Costs one realfs_stat per path separator, none for a name without '/'. */
static int rfs_parent_is_file(struct rfs_inst *inst, const char *path)
{
	size_t len = strlen(path);
	if (len > REALFS_MAX_NAME || strchr(path, '/') == NULL) {
		return 0;
	}
	/* heap, not stack: the name buffer is ~256 bytes and this runs on deep fopen/mkdir/rename paths */
	char *tmp = (char *)rtos_mem_malloc(len + 1);
	if (!tmp) {
		return 1;   /* out of memory: refuse the operation rather than skip the check */
	}
	memcpy(tmp, path, len + 1);
	int hit = 0;
	for (size_t i = 1; i < len && !hit; i++) {
		if (tmp[i] == '/' && tmp[i - 1] != '/') {
			struct realfs_stat st;
			tmp[i] = '\0';
			hit = (realfs_stat(&inst->rfs, tmp, &st) == 0);
			tmp[i] = '/';
		}
	}
	rtos_mem_free(tmp);
	return hit;
}

/* ---- file ops ------------------------------------------------------------- */
static int realfs_vfs_open(void *fs, const char *filename, const char *mode, vfs_file *finfo)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	if (!inst->mounted || !filename || !mode) {
		return -1;
	}
	size_t pl = strlen(filename);
	if (pl == 0 || pl > REALFS_MAX_NAME) {
		return -1;
	}

	struct rfs_fh *h = (struct rfs_fh *)rtos_mem_malloc(sizeof(*h));
	if (!h) {
		return -1;
	}
	memset(h, 0, sizeof(*h));
	memcpy(h->path, filename, pl);
	h->path[pl] = '\0';

	int has_r = (strchr(mode, 'r') != NULL);
	int has_w = (strchr(mode, 'w') != NULL);
	int has_a = (strchr(mode, 'a') != NULL);
	int has_p = (strchr(mode, '+') != NULL);

	rfs_lock();
	if (!inst->mounted) {            /* re-check under lock vs a racing unmount */
		rfs_unlock();
		rtos_mem_free(h);
		return -1;
	}
	if (strchr(mode, 'x')) {         /* exclusive create (POSIX "wx"): fail if the file already exists */
		struct realfs_stat st;
		if (realfs_stat(&inst->rfs, h->path, &st) == 0) {
			rfs_unlock();
			rtos_mem_free(h);
			return -1;
		}
	}

	if ((has_w || has_a || has_p) && strchr(h->path, '/') && rfs_parent_is_file(inst, h->path)) {
		rfs_unlock();                /* a path component is a file: the new file cannot live below it */
		rtos_mem_free(h);
		return -1;
	}

	if (!has_w && !has_a && !has_p) {
		/* pure read */
		h->rf = (struct realfs_file *)rtos_mem_malloc(sizeof(*h->rf));
		if (!h->rf) {
			rfs_unlock();
			rtos_mem_free(h);
			return -1;
		}
		if (realfs_open(&inst->rfs, h->path, h->rf)) {
			rfs_unlock();
			rtos_mem_free(h->rf);
			rtos_mem_free(h);
			return -1;
		}
		h->write_mode = 0;
		h->can_read   = 1;
	} else {
		h->can_read = (has_r || has_p);

		if (has_w && !has_p && !strchr(mode, 'x')) {
			/* pure "w": streaming write — data blocks written eagerly, commit at fclose.
			 * Streaming cannot seek, so exclusive create ("wx", used by KV before an fseek) is buffered. */
			h->write_mode = 1;
			h->wctx = (struct realfs_write_ctx *)rtos_mem_malloc(sizeof(*h->wctx));
			if (!h->wctx) {
				rfs_unlock();
				rtos_mem_free(h);
				return -1;
			}
			if (realfs_write_begin(&inst->rfs, filename, h->wctx)) {
				rfs_unlock();
				rtos_mem_free(h->wctx);
				rtos_mem_free(h);
				return -1;
			}
		} else {
			/* w+, a, a+, r+: buffered write */
			h->write_mode = 2;
			if (has_w) {
				/* w+ / wx : truncate to empty, nothing to preload (wx: the file is known to be missing) */
				h->dirty = 1;
			} else if (has_a) {
				if (rfs_preload(inst, h, 0)) {   /* a / a+ : keep existing if any */
					rfs_unlock();
					rtos_mem_free(h);
					return -1;
				}
				h->pos = h->wsize;         /* append at end */
			} else {
				/* "r+": update in place, file must exist. Any other mode that gets here ("+") is
				 * created when missing and never truncated, same as littlefs/fatfs. */
				if (rfs_preload(inst, h, mode[0] == 'r')) {
					rfs_unlock();
					rtos_mem_free(h);
					return -1;
				}
				if (mode[0] != 'r') {
					struct realfs_stat st;
					h->dirty = (realfs_stat(&inst->rfs, h->path, &st) != 0);   /* missing: create an empty file on close */
				}
			}
		}
	}

	rfs_unlock();
	finfo->file = (void *)h;
	return 0;
}

static int realfs_vfs_read(void *fs, unsigned char *buf, unsigned int size,
						   unsigned int count, vfs_file *finfo)
{
	(void)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (!h || !h->can_read) {
		return -1;
	}
	uint32_t n = size * count;
	if (n == 0) {
		return 0;
	}

	if (h->write_mode) {
		/* buffered/streaming handle: data served from the per-handle wbuf */
		if (h->pos >= h->wsize) {
			return 0;
		}
		uint32_t avail = h->wsize - h->pos;
		if (n > avail) {
			n = avail;
		}
		memcpy(buf, h->wbuf + h->pos, n);
		h->pos += n;
		return (int)n;
	}

	rfs_lock();
	int rc = realfs_read(h->rf, buf, h->pos, n);
	rfs_unlock();
	if (rc < 0) {
		return -1;
	}
	h->pos += (uint32_t)rc;
	return rc;
}

static int realfs_vfs_write(void *fs, unsigned char *buf, unsigned int size,
							unsigned int count, vfs_file *finfo)
{
	(void)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (!h || !h->write_mode) {
		return -1;
	}
	uint32_t n = size * count;
	if (n == 0) {
		return 0;
	}

	if (h->write_mode == 1) {
		/* streaming: feed directly to write_chunk (touches core scratch) */
		rfs_lock();
		int rc = realfs_write_chunk(h->wctx, buf, n);
		rfs_unlock();
		if (rc) {
			return -1;
		}
		h->pos += n;
		return (int)n;
	}

	/* buffered write (write_mode == 2): accumulate in the per-handle wbuf */
	if (rfs_ensure(h, h->pos + n)) {
		return -1;
	}
	if (h->pos > h->wsize) {
		memset(h->wbuf + h->wsize, 0, h->pos - h->wsize);
	}
	memcpy(h->wbuf + h->pos, buf, n);
	h->pos += n;
	if (h->pos > h->wsize) {
		h->wsize = h->pos;
	}
	h->dirty = 1;
	return (int)n;
}

/* Commit a buffered-write handle to flash.  Caller MUST hold g_rfs_lock (so it
 * can be reused by realfs_vfs_close without re-taking a non-recursive lock). */
static int rfs_flush_locked(struct rfs_inst *inst, struct rfs_fh *h)
{
	if (h->write_mode == 2 && h->dirty) {
		int rc = realfs_write(&inst->rfs, h->path, h->wsize ? h->wbuf : NULL, h->wsize);
		if (rc == REALFS_ERR_FRAGMENTED) {
			VFS_DBG(VFS_ERROR, "realfs: write failed - filesystem too fragmented, defrag needed");
		}
		if (rc) {
			return -1;
		}
		h->dirty = 0;
	}
	return 0;
}

static int realfs_vfs_fflush(void *fs, vfs_file *finfo)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (!h) {
		return -1;
	}
	if (h->write_mode == 1) {
		/* streaming: fflush is a no-op (data already on flash, commit at fclose) */
		return 0;
	}
	rfs_lock();
	int rc = rfs_flush_locked(inst, h);
	rfs_unlock();
	return rc;
}

static int realfs_vfs_close(void *fs, vfs_file *finfo)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (!h) {
		return -1;
	}
	int ret = 0;
	rfs_lock();
	if (h->write_mode == 1) {
		if (h->wctx->active) {
			int rc = realfs_write_end(h->wctx);
			if (rc == REALFS_ERR_FRAGMENTED) {
				VFS_DBG(VFS_ERROR, "realfs: write failed - filesystem too fragmented, defrag needed");
			}
			ret = rc ? -1 : 0;
		} else {
			realfs_write_abort(h->wctx);
			ret = -1;
		}
		rtos_mem_free(h->wctx);
	} else if (h->write_mode == 2) {
		ret = rfs_flush_locked(inst, h);   /* already holding the lock */
		if (h->wbuf) {
			rtos_mem_free(h->wbuf);
		}
	} else if (h->rf) {
		realfs_close(h->rf);
		rtos_mem_free(h->rf);
	}
	rfs_unlock();
	rtos_mem_free(h);
	finfo->file = NULL;
	return ret;
}

static uint32_t rfs_cur_size(struct rfs_fh *h)
{
	if (h->write_mode == 1) {
		return h->wctx ? h->wctx->total_written : 0;
	}
	if (h->write_mode == 2) {
		return h->wsize;
	}
	return h->rf ? h->rf->file_size : 0;
}

static int realfs_vfs_seek(void *fs, long int offset, int origin, vfs_file *finfo)
{
	(void)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (!h) {
		return -1;
	}
	long base;
	switch (origin) {
	case SEEK_SET:
		base = 0;
		break;
	case SEEK_CUR:
		base = (long)h->pos;
		break;
	case SEEK_END:
		base = (long)rfs_cur_size(h);
		break;
	default:
		return -1;
	}
	long np = base + offset;
	if (np < 0) {
		return -1;
	}
	/* Streaming write ("w") appends blocks as they come and cannot reposition: only a seek to
	 * the current offset is a no-op, anything else would silently write at the wrong place. */
	if (h->write_mode == 1 && (uint32_t)np != h->pos) {
		return -1;
	}
	/* read mode cannot seek past EOF; buffered write may (the gap is zero filled on write) */
	if (!h->write_mode && (uint32_t)np > rfs_cur_size(h)) {
		np = (long)rfs_cur_size(h);
	}
	h->pos = (uint32_t)np;
	return 0;
}

static void realfs_vfs_rewind(void *fs, vfs_file *finfo)
{
	(void)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (h && h->write_mode != 1) {   /* streaming write cannot reposition (see realfs_vfs_seek) */
		h->pos = 0;
	}
}

static int realfs_vfs_tell(void *fs, vfs_file *finfo)
{
	(void)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	return h ? (int)h->pos : -1;
}

static int realfs_vfs_fgetpos(void *fs, vfs_file *finfo)
{
	return realfs_vfs_tell(fs, finfo);
}

static int realfs_vfs_fsetpos(void *fs, unsigned int offset, vfs_file *finfo)
{
	(void)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (!h || (h->write_mode == 1 && offset != h->pos)) {
		return -1;
	}
	h->pos = offset;
	return 0;
}

static int realfs_vfs_eof(void *fs, vfs_file *finfo)
{
	(void)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (!h) {
		return -1;
	}
	return (h->pos >= rfs_cur_size(h)) ? 1 : 0;
}

static int realfs_vfs_error(vfs_file *finfo)
{
	(void)finfo;
	return 0;
}

static int realfs_vfs_ftruncate(void *fs, vfs_file *finfo, off_t length)
{
	(void)fs;
	struct rfs_fh *h = (struct rfs_fh *)finfo->file;
	if (!h || !h->write_mode || length < 0) {
		return -1;
	}
	uint32_t len = (uint32_t)length;
	if (len > h->wsize) {
		if (rfs_ensure(h, len)) {
			return -1;
		}
		memset(h->wbuf + h->wsize, 0, len - h->wsize);
	}
	h->wsize = len;
	if (h->pos > len) {
		h->pos = len;
	}
	h->dirty = 1;
	return 0;
}

static int realfs_vfs_remove(void *fs, const char *name)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	if (!inst->mounted) {
		return -1;
	}
	rfs_lock();
	int rc = inst->mounted ? realfs_delete(&inst->rfs, name) : REALFS_ERR_IO;
	rfs_unlock();
	return rc ? -1 : 0;
}

static int realfs_vfs_rename(void *fs, const char *old_name, const char *new_name)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	if (!inst->mounted) {
		return -1;
	}
	/* struct realfs_file holds a 4 KB inode buffer: keep it off the caller stack */
	struct realfs_file *rf = (struct realfs_file *)rtos_mem_malloc(sizeof(*rf));
	if (!rf) {
		return -1;
	}
	uint8_t *buf = NULL;
	int ret = -1;

	rfs_lock();
	if (!inst->mounted || rfs_parent_is_file(inst, new_name) || realfs_open(&inst->rfs, old_name, rf)) {
		rfs_unlock();
		rtos_mem_free(rf);
		return -1;
	}
	uint32_t sz = rf->file_size;
	if (sz) {
		buf = (uint8_t *)rtos_mem_malloc(sz);
		if (!buf) {
			realfs_close(rf);
			rfs_unlock();
			rtos_mem_free(rf);
			return -1;
		}
		if (realfs_read(rf, buf, 0, sz) != (int)sz) {
			goto out;
		}
	}
	if (realfs_write(&inst->rfs, new_name, sz ? buf : NULL, sz)) {
		goto out;
	}
	realfs_delete(&inst->rfs, old_name);
	ret = 0;
out:
	realfs_close(rf);
	rfs_unlock();
	rtos_mem_free(rf);
	if (buf) {
		rtos_mem_free(buf);
	}
	return ret;
}

static int realfs_vfs_stat(void *fs, char *path, struct stat *buf)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	if (!inst->mounted) {
		return -1;
	}
	struct realfs_stat s;
	rfs_lock();
	int rc = inst->mounted ? realfs_stat(&inst->rfs, path, &s) : REALFS_ERR_IO;
	rfs_unlock();
	if (rc) {
		return -1;
	}
	memset(buf, 0, sizeof(*buf));
	buf->st_mode  = S_IFREG | 0777;
	buf->st_size  = s.size;
	buf->st_nlink = 1;
	return 0;
}

static int realfs_vfs_access(void *fs, const char *pathname, int mode)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	(void)mode;
	if (!inst->mounted) {
		return -1;
	}
	struct realfs_stat s;
	rfs_lock();
	int rc = inst->mounted ? realfs_stat(&inst->rfs, pathname, &s) : REALFS_ERR_IO;
	rfs_unlock();
	return rc ? -1 : 0;
}

/* Directories are virtual (a flat hash space, no directory objects), so:
 *   - mkdir creates nothing. It succeeds unless it would clash with a file (POSIX EEXIST / ENOTDIR): the name is
 *     already a file, or a parent component is a file. mkdir of a directory that "exists" also succeeds, there is
 *     no way to tell;
 *   - rmdir is a no-op success: it neither checks that the directory is empty nor removes anything;
 *   - opendir lists the files whose name starts with "<dir>/" (a snapshot, so the FS lock is not held between
 *     readdir calls). A directory that does not exist lists nothing instead of failing, and "." / ".." are not listed.
 * Known gap: creating a file "a" while "a/x" exists is not refused (it would need a scan of every file); the listing
 * then shows "a" once, as a directory. */
static int realfs_vfs_mkdir(void *fs, const char *pathname)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	if (!inst->mounted || !pathname) {
		return -1;
	}
	size_t l = strlen(pathname);
	while (l && pathname[l - 1] == '/') {
		l--;
	}
	if (l == 0) {
		return 0;                    /* the root of the volume */
	}
	if (l > REALFS_MAX_NAME) {
		return -1;
	}
	char *tmp = (char *)rtos_mem_malloc(l + 1);   /* heap: keep the ~256-byte name off the stack */
	if (!tmp) {
		return -1;
	}
	memcpy(tmp, pathname, l);
	tmp[l] = '\0';

	struct realfs_stat st;
	int ret = 0;
	rfs_lock();
	if (!inst->mounted || realfs_stat(&inst->rfs, tmp, &st) == 0 || rfs_parent_is_file(inst, tmp)) {
		ret = -1;
	}
	rfs_unlock();
	rtos_mem_free(tmp);
	return ret;
}
static int realfs_vfs_rmdir(void *fs, const char *path)
{
	(void)fs;
	(void)path;
	return 0;
}

struct rfs_dir {
	uint32_t n;
	uint32_t pos;
	uint32_t cap;
	struct {
		uint32_t size;
		uint8_t  is_dir;     /* the entry stands for a "name/..." group, not a file */
		char     name[REALFS_MAX_NAME + 1];
	} *ent;
	char prefix[REALFS_MAX_NAME + 2];
	uint32_t plen;
	uint8_t  oom;            /* the listing is incomplete: opendir must fail instead of returning it */
};

static int rfs_dir_cb(const struct realfs_dirent *e, void *user)
{
	struct rfs_dir *d = (struct rfs_dir *)user;
	if (strncmp(e->name, d->prefix, d->plen) != 0 || e->name[d->plen] == '\0') {
		return 0;
	}
	/* only the first path component below the directory is an entry (nested dirs collapse) */
	const char *rest = e->name + d->plen;
	size_t l = strcspn(rest, "/");
	for (uint32_t i = 0; i < d->n; i++) {
		if (strncmp(d->ent[i].name, rest, l) == 0 && d->ent[i].name[l] == '\0') {
			/* a file "a" and files "a/..." can coexist here (flat namespace); a listing needs unique
			 * names, so the directory wins: the file stays reachable by fopen, it is just not listed */
			if (rest[l] != '\0' && !d->ent[i].is_dir) {
				d->ent[i].is_dir = 1;
				d->ent[i].size = 0;
			}
			return 0;
		}
	}
	if (d->n == d->cap) {   /* grow only for a genuinely new entry */
		uint32_t ncap = d->cap ? d->cap * 2 : 8;
		void *nb = rtos_mem_malloc(ncap * sizeof(d->ent[0]));
		if (!nb) {
			d->oom = 1;
			return 1;
		}
		if (d->ent) {
			memcpy(nb, d->ent, d->n * sizeof(d->ent[0]));
			rtos_mem_free(d->ent);
		}
		d->ent = nb;
		d->cap = ncap;
	}
	memcpy(d->ent[d->n].name, rest, l);
	d->ent[d->n].name[l] = '\0';
	d->ent[d->n].is_dir = (rest[l] != '\0');
	d->ent[d->n].size = d->ent[d->n].is_dir ? 0 : e->size;
	d->n++;
	return 0;
}

static int realfs_vfs_opendir(void *fs, const char *name, vfs_file *finfo)
{
	struct rfs_inst *inst = (struct rfs_inst *)fs;
	size_t l = name ? strlen(name) : 0;
	while (l && name[l - 1] == '/') {
		l--;
	}
	if (!inst->mounted || l > REALFS_MAX_NAME) {
		return -1;
	}
	struct rfs_dir *d = (struct rfs_dir *)rtos_mem_zmalloc(sizeof(*d));
	if (!d) {
		return -1;
	}
	if (l) {
		memcpy(d->prefix, name, l);
		d->prefix[l++] = '/';
	}
	d->plen = (uint32_t)l;
	rfs_lock();
	int rc = inst->mounted ? realfs_foreach(&inst->rfs, rfs_dir_cb, d) : REALFS_ERR_IO;
	rfs_unlock();
	/* an early stop returns the visited count (>= 0), so the allocation failure is carried by d->oom */
	if (rc < 0 || d->oom) {
		rtos_mem_free(d->ent);
		rtos_mem_free(d);
		return -1;
	}
	finfo->file = d;
	return 0;
}

static struct dirent *realfs_vfs_readdir(void *fs, vfs_file *finfo)
{
	(void)fs;
	struct rfs_dir *d = (struct rfs_dir *)finfo->file;
	if (!d || d->pos >= d->n) {
		return NULL;
	}
	finfo->ent.d_ino = 0;
	finfo->ent.d_off = 0;
	finfo->ent.d_reclen = d->ent[d->pos].size;
	finfo->ent.d_type = d->ent[d->pos].is_dir ? DT_DIR : DT_REG;
	strcpy(finfo->ent.d_name, d->ent[d->pos].name);
	finfo->ent.d_namlen = strlen(finfo->ent.d_name);
	d->pos++;
	return &finfo->ent;
}

static int realfs_vfs_closedir(void *fs, vfs_file *finfo)
{
	(void)fs;
	struct rfs_dir *d = (struct rfs_dir *)finfo->file;
	if (d) {
		rtos_mem_free(d->ent);
		rtos_mem_free(d);
		finfo->file = NULL;
	}
	return 0;
}

static int realfs_vfs_get_interface(int target)
{
	return rfs_get_inst(target) ? target : -1;
}

/* Open the backend of `target` into its instance. NAND/NOR-map flash use the erase
 * device (inst->edev), NOR-direct / SD / RAM the rewritable-block device (inst->bdev). */
static int realfs_open_bdev(int target, struct rfs_inst *inst)
{
#if defined(VFS_RAM_REALFS)
	if (target == VFS_TARGET_RAM) {
		return realfs_bdev_ram_open(&inst->bdev, CONFIG_VFS_RAM_REALFS_BLOCK_SIZE);
	}
#endif
#if defined(CONFIG_REALFS_SD_MODE)
	if (target == VFS_TARGET_SD) {
		return realfs_bdev_sd_open(&inst->bdev, RFS_BLOCK_SIZE);
	}
#endif
#if defined(CONFIG_REALFS_SECOND_FLASH_NAND)
	if (target == VFS_TARGET_SECOND_FLASH) {
		/* external SPI NAND, erase-aware (edev) path over its own LBM context */
		if (realfs_erasedev_lbm_second_open(&inst->edev) != 0) {
			VFS_DBG(VFS_ERROR, "REALFS: second nand LBM init failed");
			return -1;
		}
		return 0;
	}
#endif
#if defined(CONFIG_REALFS_FLASH)
	if (target == RFS_FLASH_TARGET) {
		u32 start = 0, end = 0;
		flash_get_layout_info(RFS_FLASH_REGION, &start, &end);
		if (start == 0xFFFFFFFF || end == 0xFFFFFFFF || end <= start) {
			VFS_DBG(VFS_ERROR, "REALFS flash region (VFS layout) not allocated");
			return -1;
		}
		uint32_t off  = start - SPI_FLASH_BASE;
		uint32_t size = (end - start) + 1;
#if defined(CONFIG_REALFS_FLASH_NAND_LBM)
		/* Runtime selection: NAND vs NOR (mirrors littlefs_adapter.c) */
		if (SHOULD_USE_NAND()) {
			if (realfs_erasedev_lbm_open(&inst->edev, off, size) != 0) {
				VFS_DBG(VFS_ERROR, "REALFS: LBM init failed");
				return -1;
			}
			return 0;
		}
#endif /* CONFIG_REALFS_FLASH_NAND_LBM */
#if defined(CONFIG_REALFS_FLASH_NOR_MAP)
		/* Erase-aware (route-B) 512 B map over raw NOR */
		if (realfs_erasedev_nor_open(&inst->edev, off, size, RFS_NOR_MAP_PAGE_SIZE) != 0) {
			VFS_DBG(VFS_ERROR, "REALFS: NOR map init failed");
			return -1;
		}
		return 0;
#else
		return realfs_bdev_flash_open(&inst->bdev, off, size, RFS_BLOCK_SIZE);
#endif
	}
#endif
	(void)inst;
	VFS_DBG(VFS_ERROR, "REALFS: unsupported target %d", target);
	return -1;
}

#if defined(REALFS_EDEV_MODE)
/* Returns non-zero if `target` uses the erase-aware (route-B) edev path
 * (raw NAND via LBM, or NOR@512B map) rather than the rewritable-block bdev.
 * Only referenced under REALFS_EDEV_MODE; guarded so a bdev-only build (e.g.
 * SD card) does not trip -Werror=unused-function. */
static int realfs_is_edev(int target)
{
#if defined(CONFIG_REALFS_SECOND_FLASH_NAND)
	if (target == VFS_TARGET_SECOND_FLASH) {
		return 1;   /* external SPI NAND always uses the erase-aware path */
	}
#endif
#if defined(CONFIG_REALFS_FLASH)
	if (target != RFS_FLASH_TARGET) {
		return 0;
	}
#if defined(CONFIG_REALFS_FLASH_NAND_LBM)
	if (SHOULD_USE_NAND()) {
		return 1;
	}
#endif
#if defined(CONFIG_REALFS_FLASH_NOR_MAP)
	return 1;   /* NOR-map targets have no NAND; edev is always used on flash */
#endif
#endif
	return 0;
}

/* Tear down whichever erase-device backend realfs_open_bdev opened for `target`. */
static void realfs_edev_close(int target, struct rfs_inst *inst)
{
	(void)target;
	(void)inst;
#if defined(CONFIG_REALFS_SECOND_FLASH_NAND)
	if (target == VFS_TARGET_SECOND_FLASH) {
		realfs_erasedev_lbm_second_close(&inst->edev);
		return;
	}
#endif
#if defined(CONFIG_REALFS_FLASH_NAND_LBM)
	if (SHOULD_USE_NAND()) {
		realfs_erasedev_lbm_close(&inst->edev);
		return;
	}
#endif
#if defined(CONFIG_REALFS_FLASH_NOR_MAP)
	realfs_erasedev_nor_close(&inst->edev);
#endif
}
#endif  /* REALFS_EDEV_MODE */

/* Close a rewritable-block backend (the edev path closes through realfs_edev_close). */
static void realfs_close_bdev(int target, struct rfs_inst *inst)
{
	(void)target;
	(void)inst;
#if defined(VFS_RAM_REALFS)
	if (target == VFS_TARGET_RAM) {
		realfs_bdev_ram_close(&inst->bdev);		/* frees the RAM disk, clears ram_mount_flag */
		return;
	}
#endif
#if defined(CONFIG_REALFS_SD_MODE)
	if (target == VFS_TARGET_SD) {
		realfs_bdev_sd_close(&inst->bdev);
		return;
	}
#endif
#if defined(CONFIG_REALFS_FLASH) && !defined(CONFIG_REALFS_FLASH_NOR_MAP)
	if (target == RFS_FLASH_TARGET) {
		realfs_bdev_flash_close(&inst->bdev);
	}
#endif
}

static int realfs_vfs_mount(int target)
{
	struct rfs_inst *inst = rfs_get_inst(target);
	if (!inst) {
		return -1;
	}
	if (inst->mounted) {
		return 0;
	}
	rfs_lock_init();
	rfs_lock();
	if (inst->mounted) {          /* mounted by another thread while we waited */
		rfs_unlock();
		return 0;
	}
	if (realfs_open_bdev(target, inst) != 0) {
		rfs_unlock();
		return -1;
	}

	int rc;
#if defined(REALFS_EDEV_MODE)
	if (realfs_is_edev(target)) {
		rc = realfs_ea_mount(&inst->rfs, &inst->edev);
		if (rc == REALFS_ERR_CORRUPT) {
			/* Unformatted / no valid superblock: format once and retry, matching
			 * the auto-format-on-first-mount that littlefs/fatfs do in the VFS
			 * layer. Only CORRUPT triggers this — an IO error (transient/HW) or
			 * INVAL (config) must never wipe the device. Reuse the already-open
			 * edev and held lock; do NOT call realfs_format_target() here (it
			 * re-takes rfs_lock and re-opens the device). */
			VFS_DBG(VFS_WARNING, "realfs(edev) unformatted; auto-formatting");
			if (realfs_ea_format(&inst->edev, 0) == 0) {
				rc = realfs_ea_mount(&inst->rfs, &inst->edev);
			}
		}
		if (rc) {
			VFS_DBG(VFS_ERROR, "realfs edev mount failed (%d)", rc);
			realfs_edev_close(target, inst);
			rfs_unlock();
			return -1;
		}
		inst->mounted = 1;
		rfs_unlock();
		return 0;
	}
#endif
#if defined(VFS_RAM_REALFS)
	if (target == VFS_TARGET_RAM) {
		/* volatile disk: always start from a fresh format */
		rc = realfs_format(&inst->bdev, 0);
		if (rc == REALFS_ERR_INVAL) {
			RTK_LOGE("VFS", "ram size invalid\n");
		}
		if (rc == 0) {
			rc = realfs_mount(&inst->rfs, &inst->bdev);
		}
		if (rc) {
			RTK_LOGE("VFS", "ram mkfs fail %d\n", rc);
			realfs_close_bdev(target, inst);
			rfs_unlock();
			return -1;
		}
		inst->mounted = 1;
		ram_mount_flag = 1;
		rfs_unlock();
		return 0;
	}
#endif
	rc = realfs_mount(&inst->rfs, &inst->bdev);
	if (rc == REALFS_ERR_CORRUPT) {
		/* See the edev branch: auto-format only on CORRUPT (unformatted / no
		 * valid superblock), reusing the already-open bdev and held lock. */
		VFS_DBG(VFS_WARNING, "realfs unformatted; auto-formatting");
		if (realfs_format(&inst->bdev, 0) == 0) {
			rc = realfs_mount(&inst->rfs, &inst->bdev);
		}
	}
	if (rc) {
		VFS_DBG(VFS_ERROR, "realfs_mount failed (%d)", rc);
		realfs_close_bdev(target, inst);
		rfs_unlock();
		return -1;
	}
	inst->mounted = 1;
	rfs_unlock();
	return 0;
}

static int realfs_vfs_unmount(int target)
{
	struct rfs_inst *inst = rfs_get_inst(target);
	if (!inst) {
		return -1;
	}
	rfs_lock();
	if (inst->mounted) {
#if defined(REALFS_EDEV_MODE)
		if (realfs_is_edev(target)) {
			realfs_ea_unmount(&inst->rfs);
			realfs_edev_close(target, inst);
			inst->mounted = 0;
			rfs_unlock();
			return 0;
		}
#endif
		realfs_unmount(&inst->rfs);
		realfs_close_bdev(target, inst);
		inst->mounted = 0;
	}
	rfs_unlock();
	return 0;
}

#if defined(CONFIG_REALFS_SD_MODE) || defined(CONFIG_REALFS_FLASH)
/* Format the device behind `target` (VFS_TARGET_SD / on-chip flash target). */
static int realfs_format_target(int target, unsigned int hash_buckets)
{
	struct rfs_inst *inst = rfs_get_inst(target);
	if (!inst) {
		return -1;
	}
	rfs_lock_init();
	rfs_lock();
	if (inst->mounted) {
		VFS_DBG(VFS_ERROR, "unmount REALFS before formatting");
		rfs_unlock();
		return -1;
	}
	if (realfs_open_bdev(target, inst) != 0) {
		rfs_unlock();
		return -1;
	}
#if defined(REALFS_EDEV_MODE)
	if (realfs_is_edev(target)) {
		int rc = realfs_ea_format(&inst->edev, (uint32_t)hash_buckets);
		realfs_edev_close(target, inst);
		rfs_unlock();
		return rc ? -1 : 0;
	}
#endif
	int rc = realfs_format(&inst->bdev, hash_buckets);
	realfs_close_bdev(target, inst);
	rfs_unlock();
	return rc ? -1 : 0;
}
#endif

#if defined(CONFIG_REALFS_SD_MODE)
int realfs_sd_format(unsigned int hash_buckets)
{
	return realfs_format_target(VFS_TARGET_SD, hash_buckets);
}
#endif

#if defined(CONFIG_REALFS_FLASH)
int realfs_flash_format(unsigned int hash_buckets)
{
	return realfs_format_target(RFS_FLASH_TARGET, hash_buckets);
}
#endif

#ifdef REALFS_ENABLE_DEBUG
/* DiagPrintf (declared u32-returning in diag.h via ameba.h) is ABI-compatible
 * with realfs_printf_t (int-returning, same varargs); cast at the call site. */
#define REALFS_DBG_PF  ((realfs_printf_t)DiagPrintf)

/* The dump / check helpers run on the shared erase-aware scratch buffers, so they take the same lock as every other
 * entry (it also keeps the instance from being unmounted under them). They print a lot, so the lock is held for a while. */
void realfs_vfs_dump(void)
{
	rfs_lock();
	struct rfs_inst *inst = rfs_primary();
	if (!inst) {
		rfs_unlock();
		DiagPrintf("REALFS not mounted\r\n");
		return;
	}
	realfs_dump_all(&inst->rfs, REALFS_DBG_PF);
	rfs_unlock();
}

int realfs_vfs_check(void)
{
	rfs_lock();
	struct rfs_inst *inst = rfs_primary();
	if (!inst) {
		rfs_unlock();
		DiagPrintf("REALFS not mounted\r\n");
		return -1;
	}
	int rc = realfs_check(&inst->rfs, REALFS_DBG_PF);
	rfs_unlock();
	return rc;
}
#endif /* REALFS_ENABLE_DEBUG */

#if defined(REALFS_EDEV_MODE)
/* Erase-aware segment/GC accounting dump (NAND-LBM or NOR-map) -- available
 * regardless of REALFS_ENABLE_DEBUG so benchmark examples (fs_gc) can print
 * allocator state on ENOSPC. Acts on the first mounted instance. */
void realfs_vfs_ea_dump(void)
{
	rfs_lock();
	struct rfs_inst *inst = rfs_primary();
	if (!inst) {
		rfs_unlock();
		DiagPrintf("REALFS not mounted\r\n");
		return;
	}
	realfs_ea_dump(&inst->rfs, (int (*)(const char *, ...))DiagPrintf);
	rfs_unlock();
}

uint32_t realfs_vfs_ea_free_segs(void)
{
	struct rfs_inst *inst = rfs_primary();
	if (!inst || !inst->rfs.edev) {
		return 0;
	}
	return inst->rfs.ea_free_segs;
}
#endif

const vfs_opt realfs_drv = {
	.open          = realfs_vfs_open,
	.read          = realfs_vfs_read,
	.write         = realfs_vfs_write,
	.close         = realfs_vfs_close,
	.seek          = realfs_vfs_seek,
	.rewind        = realfs_vfs_rewind,
	.fgetpos       = realfs_vfs_fgetpos,
	.fsetpos       = realfs_vfs_fsetpos,
	.fflush        = realfs_vfs_fflush,
	.remove        = realfs_vfs_remove,
	.rename        = realfs_vfs_rename,
	.eof           = realfs_vfs_eof,
	.error         = realfs_vfs_error,
	.tell          = realfs_vfs_tell,
	.ftruncate     = realfs_vfs_ftruncate,
	.opendir       = realfs_vfs_opendir,
	.readdir       = realfs_vfs_readdir,
	.closedir      = realfs_vfs_closedir,
	.rmdir         = realfs_vfs_rmdir,
	.mkdir         = realfs_vfs_mkdir,
	.access        = realfs_vfs_access,
	.stat          = realfs_vfs_stat,
	.mount         = realfs_vfs_mount,
	.unmount       = realfs_vfs_unmount,
	.get_interface = realfs_vfs_get_interface,
	.TAG           = "realfs",
	.vfs_type      = VFS_REALFS,
};

#endif /* CONFIG_VFS_REALFS_INCLUDED */
