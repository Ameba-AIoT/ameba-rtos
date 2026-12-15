#include <string.h>
#include "os_wrapper.h"
#include "ameba.h"
#include "basic_types.h"
#include "ftl.h"

#if defined(CONFIG_VFS_ENABLED)
#include "vfs.h"

static const char *const TAG = "FTL";

#define FTL_FILE_NAME "ftl_for_ble"
#define FTL_TRACE_FILE_NAME "ftl_trace_for_ble"
#define MAX_FILE_NAME_LEN 32

/* Current size of an open file, backend independent (littlefs / realfs): seek to the end and read the offset. */
static int ftl_file_size(FILE *f)
{
	long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
	fseek(f, 0, SEEK_SET);
	return (int)size;
}

static char *prefix;
static rtos_mutex_t ftl_op_mux = NULL;
static char *path = NULL;
static char *path_trace = NULL;

uint32_t ftl_save_to_storage(u8 *pdata_tmp, uint16_t offset, uint16_t size)
{
	FILE *finfo;
	int res;
	int file_size;
	int pad_size, write_size;
	u8 *buffer = NULL;

	rtos_mutex_take(ftl_op_mux, MUTEX_WAIT_TIMEOUT);

	/* vfs_ftl_init() creates the file at boot; "r+" never creates, so a missing file means init failed */
	finfo = fopen(path_trace, "r+");
	if (finfo == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "ftl init file error\r\n");
		rtos_mutex_give(ftl_op_mux);
		return FTL_WRITE_ERROR_NOT_INIT;
	}

	file_size = ftl_file_size(finfo);

	if (file_size < offset) {
		pad_size = offset - file_size;
		buffer = (u8 *)rtos_mem_zmalloc(2048);
		fseek(finfo, 0, SEEK_END);

		while (pad_size > 0) {
			write_size = pad_size > 2048 ? 2048 : pad_size;
			res = fwrite(buffer, write_size, 1, finfo);
			if (res != write_size) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "fwrite fail, res : %d\r\n", res);
				res = FTL_WRITE_ERROR_INVALID_ADDR;
				goto exit;
			}
			pad_size -= write_size;
		}
		rtos_mem_free(buffer);
		buffer = NULL;
	}

	res = fseek(finfo, offset, SEEK_SET);
	if (res < 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "fseek fail, res : %d\r\n", res);
		res = FTL_WRITE_ERROR_INVALID_ADDR;
		goto exit;
	}

	buffer = (u8 *)rtos_mem_zmalloc(2048);
	memset(buffer, 1, 2048);
	pad_size = size;
	while (pad_size > 0) {
		write_size = pad_size > 2048 ? 2048 : pad_size;
		res = fwrite(buffer, write_size, 1, finfo);
		if (res != write_size) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "fwrite fail, res : %d\r\n", res);
			res = FTL_WRITE_ERROR_INVALID_ADDR;
			goto exit;
		}
		pad_size -= write_size;
	}
	rtos_mem_free(buffer);
	buffer = NULL;
	if (fclose(finfo) < 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "trace fclose fail\r\n");
		rtos_mutex_give(ftl_op_mux);
		return FTL_WRITE_ERROR_INVALID_ADDR;
	}

	finfo = fopen(path, "r+");
	if (finfo == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "ftl init file error\r\n");
		rtos_mutex_give(ftl_op_mux);
		return FTL_WRITE_ERROR_NOT_INIT;
	}

	file_size = ftl_file_size(finfo);

	if (file_size < offset) {
		pad_size = offset - file_size;
		buffer = (u8 *)rtos_mem_zmalloc(2048);
		fseek(finfo, 0, SEEK_END);

		while (pad_size > 0) {
			write_size = pad_size > 2048 ? 2048 : pad_size;
			res = fwrite(buffer, write_size, 1, finfo);
			if (res != write_size) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "fwrite fail, res : %d\r\n", res);
				res = FTL_WRITE_ERROR_INVALID_ADDR;
				goto exit;
			}
			pad_size -= write_size;
		}
		rtos_mem_free(buffer);
		buffer = NULL;
	}

	res = fseek(finfo, offset, SEEK_SET);
	if (res < 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "fseek fail, res : %d\r\n", res);
		res = FTL_WRITE_ERROR_INVALID_ADDR;
		goto exit;
	}

	res = fwrite(pdata_tmp, size, 1, finfo);
	if (res != size) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "fwrite fail, res : %d\r\n", res);
		res = FTL_WRITE_ERROR_INVALID_ADDR;
		goto exit;
	}

	res = FTL_WRITE_SUCCESS;

exit:
	if (buffer) {
		rtos_mem_free(buffer);
	}
	/* fclose is the commit point on REALFS (and syncs on littlefs): a failure means the data is not stored */
	if (fclose(finfo) < 0 && res == FTL_WRITE_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "fclose fail\r\n");
		res = FTL_WRITE_ERROR_INVALID_ADDR;
	}
	rtos_mutex_give(ftl_op_mux);

	return res;
}

uint32_t ftl_load_from_storage(void *pdata_tmp, uint16_t offset, uint16_t size)
{
	FILE *finfo;
	int res;
	int file_size;

	rtos_mutex_take(ftl_op_mux, MUTEX_WAIT_TIMEOUT);

	finfo = fopen(path_trace, "r");
	if (finfo == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "ftl open file error\r\n");
		rtos_mutex_give(ftl_op_mux);
		return FTL_READ_ERROR_NOT_INIT;
	}

	file_size = ftl_file_size(finfo);

	if (offset + size > file_size) {
		RTK_LOGS(TAG, RTK_LOG_DEBUG, "ftl region is not writed\r\n");
		res = FTL_READ_ERROR_READ_NOT_FOUND;
		goto exit;
	} else {
		res = fseek(finfo, offset, SEEK_SET);
		if (res < 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "fseek fail, res : %d\r\n", res);
			res = FTL_READ_ERROR_INVALID_LOGICAL_ADDR;
			goto exit;
		}

		res = fread(pdata_tmp, size, 1, finfo);
		if (res < 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "fread fail, res : %d\r\n", res);
			res = FTL_READ_ERROR_INVALID_LOGICAL_ADDR;
			goto exit;
		}

		for (int i = 0; i < size; i++) {
			if (((u8 *)pdata_tmp)[i] == 0) {
				res = FTL_READ_ERROR_READ_NOT_FOUND;
				goto exit;
			}
		}

		fclose(finfo);
	}

	finfo = fopen(path, "r");
	if (finfo == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "ftl open file error\r\n");
		rtos_mutex_give(ftl_op_mux);
		return FTL_READ_ERROR_NOT_INIT;
	}

	file_size = ftl_file_size(finfo);

	if (offset > file_size) {
		memset(pdata_tmp, 0, size);
		res = FTL_READ_SUCCESS;
		goto exit;
	}

	res = fseek(finfo, offset, SEEK_SET);
	if (res < 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "fseek fail, res : %d\r\n", res);
		res = FTL_READ_ERROR_INVALID_LOGICAL_ADDR;
		goto exit;
	}

	res = fread(pdata_tmp, size, 1, finfo);
	if (res < 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "fread fail, res : %d\r\n", res);
		res = FTL_READ_ERROR_INVALID_LOGICAL_ADDR;
		goto exit;
	}

	res = FTL_READ_SUCCESS;

exit:
	fclose(finfo);
	rtos_mutex_give(ftl_op_mux);

	return res;
}

uint32_t vfs_ftl_init(void)
{
	FILE *finfo;

	if ((path == NULL) && ((path = rtos_mem_zmalloc(MAX_FILE_NAME_LEN + 1)) == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "ftl_init fail\r\n");
		return FTL_INIT_ERROR_ERASE_FAIL;
	}

	if ((path_trace == NULL) && ((path_trace = rtos_mem_zmalloc(MAX_FILE_NAME_LEN + 1)) == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "ftl_init fail\r\n");
		return FTL_INIT_ERROR_ERASE_FAIL;
	}

	prefix = vfs_get_prefix(VFS_TARGET_FLASH_VFS1);
	if (prefix == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "littlefs init fail\r\n");
		return FTL_INIT_ERROR_ERASE_FAIL;
	}

	DiagSnPrintf(path, MAX_FILE_NAME_LEN + 1, "%s:%s", prefix, FTL_FILE_NAME);
	finfo = fopen(path, "r");
	if (finfo == NULL) {
		finfo = fopen(path, "+");
		if (finfo == NULL) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "littlefs open file error\r\n");
			return FTL_INIT_ERROR_ERASE_FAIL;
		}
	}

	fclose(finfo);

	DiagSnPrintf(path_trace, MAX_FILE_NAME_LEN + 1, "%s:%s", prefix, FTL_TRACE_FILE_NAME);
	finfo = fopen(path_trace, "r");
	if (finfo == NULL) {
		finfo = fopen(path_trace, "+");
		if (finfo == NULL) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "littlefs open file error\r\n");
			return FTL_INIT_ERROR_ERASE_FAIL;
		}
	}

	fclose(finfo);

	RTK_LOGS(TAG, RTK_LOG_INFO, "init ftl lfs file success\r\n");

	rtos_mutex_create(&ftl_op_mux);

	return 0;
}

#else /* VFS disabled in menuconfig, BT bond info is not persisted */

extern void vfs_stub_log(void);

uint32_t ftl_save_to_storage(u8 *pdata_tmp, uint16_t offset, uint16_t size)
{
	(void)pdata_tmp;
	(void)offset;
	(void)size;
	vfs_stub_log();
	return FTL_WRITE_ERROR_NOT_INIT;
}

uint32_t ftl_load_from_storage(void *pdata_tmp, uint16_t offset, uint16_t size)
{
	(void)pdata_tmp;
	(void)offset;
	(void)size;
	vfs_stub_log();
	return FTL_READ_ERROR_NOT_INIT;
}

uint32_t vfs_ftl_init(void)
{
	vfs_stub_log();
	return FTL_INIT_ERROR_ERASE_FAIL;
}

#endif /* CONFIG_VFS_ENABLED */
