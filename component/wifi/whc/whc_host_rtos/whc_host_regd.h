/**
  ******************************************************************************
  * @file    whc_host_regd.h
  * @author
  * @version
  * @date
  * @brief   regulatory domain lookup on host, result is sent to device by SET_REGD
  ******************************************************************************
  * @attention
  *
  * This module is a confidential and proprietary property of RealTek and
  * possession or use of this module requires written permission of RealTek.
  *
  * Copyright(c) 2024, Realtek Semiconductor Corporation. All rights reserved.
  ******************************************************************************
  */

#ifndef __WHC_HOST_REGD_H__
#define __WHC_HOST_REGD_H__

void whc_host_regd_init(void);
s32 wifi_set_regd(struct whc_regd_info *info);
void wifi_get_efuse_regd(struct whc_efuse_regd *efuse);

#endif /* __WHC_HOST_REGD_H__ */
