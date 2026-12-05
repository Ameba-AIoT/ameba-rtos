/*
 * Copyright (c) 2026, Realtek Semiconductor Corporation
 *
 * SPDX-License-Identifier: LicenseRef-Realtek-5-Clause
 */

#ifndef _PROVISION_CERT_H_
#define _PROVISION_CERT_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @addtogroup Mesh_Prov_Cert
  * @brief Device Certificate validation for certificate-based provisioning (Mesh Protocol v1.1 5.5)
  * @{
  */

/** Max intermediate certificates of a chain (Record ID 0x0002 - 0x0010) */
#define PROV_CERT_INTER_NUM_MAX     15

/** Max trusted root certificates */
#define PROV_CERT_ROOT_NUM_MAX      4

/** certificate validation result */
typedef enum
{
    PROV_CERT_OK = 0,
    PROV_CERT_ERR_PARAM,            //!< invalid input parameter
    PROV_CERT_ERR_FORMAT,           //!< DER encoding error
    PROV_CERT_ERR_VERSION,          //!< not a v3 certificate
    PROV_CERT_ERR_SIG_ALG,          //!< signature algorithm is not ecdsa-with-SHA256
    PROV_CERT_ERR_KEY_ALG,          //!< key is not id-ecPublicKey on secp256r1 or invalid point
    PROV_CERT_ERR_EXTENSION,        //!< extension constraint of 5.5.1.1.4 is violated
    PROV_CERT_ERR_SUBJECT,          //!< subject has no Organization or a malformed Common Name
    PROV_CERT_ERR_UUID,             //!< Common Name UUID does not match the device UUID
    PROV_CERT_ERR_VALIDITY,         //!< outside of the validity period
    PROV_CERT_ERR_ROOT_IN_CHAIN,    //!< a self-signed root certificate is provided by the device
    PROV_CERT_ERR_ISSUER,           //!< issuer is not the subject of the next certificate
    PROV_CERT_ERR_CA,               //!< issuer certificate is not a CA allowed to sign certificates
    PROV_CERT_ERR_PATH_LEN,         //!< pathLenConstraint is exceeded
    PROV_CERT_ERR_SIGNATURE,        //!< signature verification failed
    PROV_CERT_ERR_NO_ROOT,          //!< no trusted root certificate issued the chain
    PROV_CERT_ERR_NO_MEMORY,        //!< out of memory
} prov_cert_result_t;

/** information of a validated Device Certificate */
typedef struct
{
    uint8_t public_key[64];         //!< device OOB public key, big endian X || Y as used in provisioning
    bool cid_pid_present;           //!< BCID and BPID are present in the Common Name
    uint16_t cid;                   //!< company identifier from BCID
    uint16_t pid;                   //!< product identifier from BPID
} prov_cert_info_t;

/**
  * @brief get the current time for the validity check
  * @param[out] utc_seconds: seconds since 1970-01-01 00:00:00 UTC
  * @return false if the time is unknown, the validity check is skipped then
  */
typedef bool (*prov_cert_time_get_t)(uint32_t *utc_seconds);

/**
  * @brief add a trusted root certificate
  *
  * The stack keeps the pointer only, the DER data shall stay valid while in use.
  * @param[in] der: DER encoded self-signed root certificate
  * @param[in] len: length of der
  * @return validation result of the root certificate itself
  */
prov_cert_result_t prov_cert_root_add(const uint8_t *der, uint16_t len);

/**
  * @brief remove all trusted root certificates
  */
void prov_cert_root_clear(void);

/**
  * @brief register the time source for the validity check, NULL to skip the check
  * @param[in] time_get: time source
  */
void prov_cert_time_source_set(prov_cert_time_get_t time_get);

/**
  * @brief validate a Device Certificate and its chain per Mesh Protocol v1.1 5.5.1
  *
  * Checks the format constraints of the Device Certificate, the Device UUID in the
  * Common Name, then the certification path through the intermediate certificates
  * up to a trusted root certificate added by @ref prov_cert_root_add.
  * The CID/PID in the Common Name shall be compared with the Composition Data Page 0
  * by the app after provisioning when cid_pid_present is set.
  * @param[in] dev_cert: DER encoded Device Certificate
  * @param[in] dev_cert_len: length of dev_cert
  * @param[in] inter_certs: DER encoded intermediate certificates, index 0 signs the Device Certificate
  * @param[in] inter_lens: lengths of inter_certs
  * @param[in] inter_num: number of intermediate certificates, 0 to PROV_CERT_INTER_NUM_MAX
  * @param[in] dev_uuid: UUID of the device being provisioned, provided by the app: the one used to
  *                      open the PB-ADV / PB-Remote link, or for PB-GATT the one in the Mesh
  *                      Provisioning Service advertising of the peer address
  * @param[out] pinfo: information of the Device Certificate, may be NULL
  * @return validation result
  */
prov_cert_result_t prov_cert_verify(const uint8_t *dev_cert, uint16_t dev_cert_len,
                                    const uint8_t *const *inter_certs, const uint16_t *inter_lens,
                                    uint8_t inter_num, const uint8_t dev_uuid[16],
                                    prov_cert_info_t *pinfo);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* _PROVISION_CERT_H_ */
