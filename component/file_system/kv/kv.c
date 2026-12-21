/////////////////////////////////////////////////
//
// kv , key-value pair
//
/////////////////////////////////////////////////

#include "platform_autoconf.h"
#include <string.h>
#include "os_wrapper.h"
#include "kv.h"

#if defined(CONFIG_VFS_ENABLED)
#include "vfs.h"
#include "diag.h"

int kv_init_done = 0;

static char *prefix;
int vfs_kv_init(void)
{
	int ret = -1;
	char *path = NULL;

	if ((path = rtos_mem_zmalloc(MAX_KEY_LENGTH + 1)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	prefix = vfs_get_prefix(VFS_TARGET_FLASH_VFS1);   /* NULL unless VFS1 is mounted */
	if (prefix == NULL) {
		goto exit;
	}

	DiagSnPrintf(path, MAX_KEY_LENGTH + 1, "%s:KV", prefix);
	ret = mkdir(path, 0);
	if (ret != 0) {
		/* "already exists" has a different code on every backend: treat it as success if the dir can be opened */
		void *dir = opendir(path);
		if (dir) {
			closedir(dir);
			VFS_DBG(VFS_INFO, "KV dir already exist");
			ret = 0;
		}
	}

exit:
	if (ret == 0) {
		kv_init_done = 1;
	} else {
		kv_init_done = -1;
	}

	if (path) {
		rtos_mem_free(path);
	}
	return ret;
}

int32_t rt_kv_set(const char *key, const void *val, int32_t len)
{
	FILE *finfo;
	int res = -1;
	char *path = NULL;

	if (kv_init_done != 1) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	if ((path = rtos_mem_zmalloc(MAX_KEY_LENGTH + 2)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	if (strlen(key) > KV_KEY_MAX_LEN) {
		VFS_DBG(VFS_ERROR, "key len limit exceed, max len is %d", KV_KEY_MAX_LEN);
		goto exit;
	}

	if (prefix == NULL) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	DiagSnPrintf(path, MAX_KEY_LENGTH + 2, "%s:KV/%s", prefix, key);
	finfo = fopen(path, "w");
	if (finfo == NULL) {
		VFS_DBG(VFS_ERROR, "fopen failed, res is %d", res);
		goto exit;
	}

	res = fwrite(val, len, 1, finfo);
	if (res != len) {
		VFS_DBG(VFS_ERROR, "fwrite failed,err is %d!!", res);
	}
	/* fclose is the commit point on REALFS (and syncs on littlefs): a failure means the data is not stored */
	if (fclose(finfo) < 0) {
		VFS_DBG(VFS_ERROR, "fclose failed");
		res = -1;
	}

exit:
	if (path) {
		rtos_mem_free(path);
	}

	return res;
}


int32_t rt_kv_set_offset(const char *key, const void *val, int32_t len, int32_t offset)
{
	FILE *finfo;
	int res = -1;
	char *path = NULL;

	if (kv_init_done != 1) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	if ((path = rtos_mem_zmalloc(MAX_KEY_LENGTH + 2)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	if (strlen(key) > KV_KEY_MAX_LEN) {
		VFS_DBG(VFS_ERROR, "key len limit exceed, max len is %d", KV_KEY_MAX_LEN);
		goto exit;
	}

	if (prefix == NULL) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	DiagSnPrintf(path, MAX_KEY_LENGTH + 2, "%s:KV/%s", prefix, key);
	finfo = fopen(path, "wx");
	if (finfo == NULL) {
		finfo = fopen(path, "+");
		if (finfo == NULL) {
			VFS_DBG(VFS_ERROR, "fopen failed, res is %d", res);
			goto exit;
		}
	}

	if (offset > 0) {
		res = fseek(finfo, offset, SEEK_SET);
		if (res < 0) {
			VFS_DBG(VFS_ERROR, "fseek failed,err is %d!!", res);
			fclose(finfo);
			goto exit;
		}
	}

	res = fwrite(val, len, 1, finfo);
	if (res != len) {
		VFS_DBG(VFS_ERROR, "fwrite failed,err is %d!!", res);
	}
	/* fclose is the commit point on REALFS (and syncs on littlefs): a failure means the data is not stored */
	if (fclose(finfo) < 0) {
		VFS_DBG(VFS_ERROR, "fclose failed");
		res = -1;
	}

exit:
	if (path) {
		rtos_mem_free(path);
	}

	return res;
}

int32_t rt_kv_get(const char *key, void *buffer, int32_t len)
{
	FILE *finfo;
	int res = -1;
	char *path = NULL;

	if (kv_init_done != 1) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	if ((path = rtos_mem_zmalloc(MAX_KEY_LENGTH + 2)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	if (strlen(key) > KV_KEY_MAX_LEN) {
		VFS_DBG(VFS_ERROR, "key len limite exceed, max len is %d", KV_KEY_MAX_LEN);
		goto exit;
	}

	if (prefix == NULL) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	DiagSnPrintf(path, MAX_KEY_LENGTH + 2, "%s:KV/%s", prefix, key);
	finfo = fopen(path, "r");
	if (finfo == NULL) {
		VFS_DBG(VFS_WARNING, "fopen failed ");
		goto exit;
	}

	res = fread(buffer, len, 1, finfo);
	if (res < 0) {
		VFS_DBG(VFS_ERROR, "fread failed,err is %d!!!", res);
	}
	fclose(finfo);

exit:
	if (path) {
		rtos_mem_free(path);
	}

	return res;
}

int32_t rt_kv_get_offset(const char *key, void *buffer, int32_t len, int32_t offset)
{
	FILE *finfo;
	int res = -1;
	char *path = NULL;

	if (kv_init_done != 1) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	if ((path = rtos_mem_zmalloc(MAX_KEY_LENGTH + 2)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	if (strlen(key) > KV_KEY_MAX_LEN) {
		VFS_DBG(VFS_ERROR, "key len limite exceed, max len is %d", KV_KEY_MAX_LEN);
		goto exit;
	}

	if (prefix == NULL) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	DiagSnPrintf(path, MAX_KEY_LENGTH + 2, "%s:KV/%s", prefix, key);
	finfo = fopen(path, "r");
	if (finfo == NULL) {
		VFS_DBG(VFS_WARNING, "fopen failed ");
		goto exit;
	}

	if (offset > 0) {
		res = fseek(finfo, offset, SEEK_SET);
		if (res < 0) {
			VFS_DBG(VFS_ERROR, "fseek failed,err is %d!!", res);
			fclose(finfo);
			goto exit;
		}
	}

	res = fread(buffer, len, 1, finfo);
	if (res < 0) {
		VFS_DBG(VFS_ERROR, "fread failed,err is %d!!!", res);
	}
	fclose(finfo);

exit:
	if (path) {
		rtos_mem_free(path);
	}

	return res;
}

int32_t rt_kv_size(const char *key)
{
	struct stat *stat_buf = NULL;
	int res = -1;
	char *path = NULL;

	if (kv_init_done != 1) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	if ((path = rtos_mem_zmalloc(MAX_KEY_LENGTH + 2)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	if ((stat_buf = rtos_mem_zmalloc(sizeof(struct stat))) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	if (strlen(key) > KV_KEY_MAX_LEN) {
		VFS_DBG(VFS_ERROR, "key len limite exceed, max len is %d", KV_KEY_MAX_LEN);
		goto exit;
	}

	if (prefix == NULL) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	DiagSnPrintf(path, MAX_KEY_LENGTH + 2, "%s:KV/%s", prefix, key);

	res = stat(path, stat_buf);
	if (res < 0) {
		VFS_DBG(VFS_WARNING, "stat failed,err is %d!!!", res);
	} else {
		res = stat_buf->st_size;
	}

exit:
	if (path) {
		rtos_mem_free(path);
	}

	if (stat_buf) {
		rtos_mem_free(stat_buf);
	}

	return res;
}

int32_t rt_kv_delete(const char *key)
{
	int res = -1;
	char *path = NULL;

	if (kv_init_done != 1) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	if ((path = rtos_mem_zmalloc(MAX_KEY_LENGTH + 2)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	if (strlen(key) > KV_KEY_MAX_LEN) {
		VFS_DBG(VFS_ERROR, "key len limite exceed, max len is %d", KV_KEY_MAX_LEN);
		goto exit;
	}

	if (prefix == NULL) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	DiagSnPrintf(path, MAX_KEY_LENGTH + 2, "%s:KV/%s", prefix, key);
	res = remove(path);

exit:
	if (path) {
		rtos_mem_free(path);
	}

	return res;
}

int rt_kv_list(char *buf, int32_t len)
{
	dirent *info;
	void *dir = NULL;
	char *path = NULL;
	char *name_str = NULL;
	int ret = -1;

	if (kv_init_done != 1) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	if (prefix == NULL) {
		VFS_DBG(VFS_ERROR, "KV init fail");
		goto exit;
	}

	if ((path = rtos_mem_zmalloc(MAX_KEY_LENGTH + 2)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	DiagSnPrintf(path, MAX_KEY_LENGTH + 2, "%s:KV", prefix);

	dir = opendir(path);
	if (dir == NULL) {
		VFS_DBG(VFS_ERROR, "opendir failed");
		goto exit;
	}

	if ((name_str = rtos_mem_zmalloc(MAX_KEY_LENGTH + 10)) == NULL) {
		VFS_DBG(VFS_ERROR, "KV malloc fail");
		goto exit;
	}

	char *buf_ptr = buf;
	u32 len_left = len - 1;
	u8 fmt_len = 0;
	while (1) {
		info = readdir(dir);
		if (info == NULL) {
			break;
		} else if (strcmp(info->d_name, ".") != 0 && strcmp(info->d_name, "..") != 0) {
			fmt_len = DiagSnPrintf(name_str, MAX_KEY_LENGTH + 10, "%s : %d\n", info->d_name, info->d_reclen);
			if (len_left < fmt_len) {
				VFS_DBG(VFS_WARNING, "buf len is not enough");
				break;
			}

			memcpy(buf_ptr, name_str, fmt_len);
			memset(name_str, 0, MAX_KEY_LENGTH + 10);
			buf_ptr += fmt_len;
			len_left -= fmt_len;
		}
	}

	ret = closedir(dir);
	dir = NULL;

exit:
	if (dir) {
		closedir(dir);
	}

	if (path) {
		rtos_mem_free(path);
	}

	if (name_str) {
		rtos_mem_free(name_str);
	}

	return ret;
}

#else /* VFS disabled in menuconfig, every KV op fails */

/* atcmd_service.c checks this directly; keep it "not initialized" */
int kv_init_done = -1;

extern void vfs_stub_log(void);

int vfs_kv_init(void)
{
	vfs_stub_log();
	return -1;
}

int32_t rt_kv_set(const char *key, const void *val, int32_t len)
{
	(void)key;
	(void)val;
	(void)len;
	vfs_stub_log();
	return -1;
}

int32_t rt_kv_set_offset(const char *key, const void *val, int32_t len, int32_t offset)
{
	(void)key;
	(void)val;
	(void)len;
	(void)offset;
	vfs_stub_log();
	return -1;
}

int32_t rt_kv_get(const char *key, void *buffer, int32_t len)
{
	(void)key;
	(void)buffer;
	(void)len;
	vfs_stub_log();
	return -1;
}

int32_t rt_kv_get_offset(const char *key, void *buffer, int32_t len, int32_t offset)
{
	(void)key;
	(void)buffer;
	(void)len;
	(void)offset;
	vfs_stub_log();
	return -1;
}

int32_t rt_kv_size(const char *key)
{
	(void)key;
	vfs_stub_log();
	return -1;
}

int32_t rt_kv_delete(const char *key)
{
	(void)key;
	vfs_stub_log();
	return -1;
}

int rt_kv_list(char *buf, int32_t len)
{
	(void)buf;
	(void)len;
	vfs_stub_log();
	return -1;
}

#endif /* CONFIG_VFS_ENABLED */
