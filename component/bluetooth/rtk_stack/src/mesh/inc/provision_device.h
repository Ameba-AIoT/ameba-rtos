/*
 * Copyright (c) 2026, Realtek Semiconductor Corporation
 *
 * SPDX-License-Identifier: LicenseRef-Realtek-5-Clause
 */

#ifndef _PROVISION_DEVICE_H_
#define _PROVISION_DEVICE_H_

/* Add Includes here */
#include "provision_generic.h"
#include "provision_adv.h"
#include "mesh_provision.h"

BEGIN_DECLS

/** @addtogroup Mesh_Prov_Device
  * @brief
  * @{
  */

/** @defgroup Mesh_Prov_Device_Exported_Functions Exported Functions
  * @brief
  * @{
  */


/**
  * @brief disconnect the prov bearer
  *
  * The spec requires the provisioner to disconnect the bearer after the provision procedure.
  * The mesh stack leaves the app to decide whether to disconnect at the case @ref PROV_CB_TYPE_COMPLETE.
  * @deprecated
  * @param[in] reason: pb-adv bearer need the disconnect reason
  * @return operation result
  */
bool prov_disconnect_dev(pb_adv_link_close_reason_t reason);

/**
  * @brief set the auth random value
  *
  * The function shall be called at the appropriate time.
  * @deprecated
  * @param[in] random: random value
  * @return operation result
  */
bool prov_auth_random_set_dev(uint8_t random[]);

/**
  * @brief change the auth value
  *
  * The function shall be called at the appropriate time. The auth value will changed immediately
  * @param[in] pvalue: auth value
  * @param[in] len: value length
  * @return operation result
  */
bool prov_auth_value_change_dev(uint8_t *pvalue, uint8_t len);

/**
  * @brief set the auth value
  *
  * The function shall be called at the appropriate time. The auth value shall be
  * set with the appropriate length and data format.
  * @param[in] pvalue: auth value
  * @param[in] len: value length
  * @return operation result
  */
bool prov_auth_value_set_dev(uint8_t *pvalue, uint8_t len);

/**
 * @brief device process provision data
 * @param[in] pdata: provision data
 * @param[in] len: provision data length
 */
void device_receive(uint8_t *pdata, uint16_t len);

/**
 * @brief device send data
 * @deprecated
 * @param[in] pprov_ctx: provision information
 * @param[in] pdata: provision data
 * @param[in] len: provision data length
 */
bool prov_send_dev(prov_ctx_p pprov_ctx, uint8_t *pdata, uint16_t len);

/**
 * @brief initialize provision resources
 */
void prov_init_dev(void);

#if MESH_CBP
/**
 * @brief register provisioning records exposed to the provisioner
 *
 * Certificate-based provisioning is disabled until the app calls this API, so
 * the legacy provisioning flow is untouched by default. The stack only keeps the
 * pointer; the records and their data shall stay valid while unprovisioned.
 * It also updates bit 7/8 of the beacon OOB Information, call it before mesh_init().
 * @param[in] records: array of records, NULL or num 0 to unregister
 * @param[in] num: number of records
 * @return operation result
 */
bool prov_records_register(const prov_record_t *records, uint8_t num);
#endif

/** @} */
/** @} */

END_DECLS

#endif /* _PROVISION_DEVICE_H_ */
