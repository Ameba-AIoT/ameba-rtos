/**
****************************************************************************************************
*               Copyright(c) 2022, Realtek Semiconductor Corporation. All rights reserved.
****************************************************************************************************
* @file      kv.h
* @brief     key-value pair layer wraps littlefs or Fatfs for flash read/write
* @author    liang_cai
* @date      2022-6-20
* @version   v1.0
* **************************************************************************************************
*/

#ifndef _KV_H_
#define _KV_H_

#include <stdint.h>

#ifdef  __cplusplus
extern  "C" {
#endif  // __cplusplus

#define MAX_KEY_LENGTH 256

/* Longest key accepted by rt_kv_*. The path handed to the file system is "<prefix>:KV/<key>"; once the prefix is
 * stripped it is "KV/<key>", and REALFS limits a name to 252 bytes (REALFS_MAX_NAME), so 252 - 3 = 249. Using the
 * same limit on every back end keeps a key that works on LittleFS from failing on REALFS. */
#define KV_KEY_MAX_LEN 249

/*============================================================================*
  *                                Functions
  *============================================================================*/
int vfs_kv_init(void);
int32_t rt_kv_set(const char *key, const void *val, int32_t len);
int32_t rt_kv_set_offset(const char *key, const void *val, int32_t len, int32_t offset);
int32_t rt_kv_get(const char *key, void *buffer, int32_t len);
int32_t rt_kv_get_offset(const char *key, void *buffer, int32_t len, int32_t offset);
int32_t rt_kv_size(const char *key);
int32_t rt_kv_delete(const char *key);
int rt_kv_list(char *buf, int32_t len);

/** @} */ /* End of group KV */

#ifdef  __cplusplus
}
#endif // __cplusplus

#endif // _KV_H_
