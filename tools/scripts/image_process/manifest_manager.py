from abc import ABC
import json5
import json
import importlib
import shutil
from ctypes import *
from enum import Enum, unique
from typing import Union, List
import copy
import hashlib
from cryptography.hazmat.primitives.asymmetric import ed25519
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives import serialization

from ameba_enums import *
from context import Context
from utility import *


def _derive_rtk_hsm_pubkey(priv_spec: str):
    """Derive (public_key_hex, public_key_hash_hex) from an rtk_hsm: spec.

    Fetches the ECDSA SECP256R1 public key (X||Y, 64 bytes) from the Realtek HSM;
    public_key_hash = SHA256(X||Y), the value burned into OTP for ROM verification.
    """
    import hashlib
    from rtk_hsm import rtk_hsm_get_pubkey
    pub_bytes = rtk_hsm_get_pubkey(priv_spec)          # X||Y, 64 bytes
    pub_hex = pub_bytes.hex().upper()
    pub_hash = hashlib.sha256(pub_bytes).hexdigest().upper()
    return pub_hex, pub_hash


SIGN_MAX_LEN = 144
PKEY_MAX_LEN = 144
HASH_MAX_LEN = 64

# Extended manifest sizes for PQC ml-dsa-87 support
SIGN_MAX_LEN_EXT = 4640
PKEY_MAX_LEN_EXT = 2592

# Manifest size constants
MANIFEST_SIZE_4K = 4096
MANIFEST_SIZE_8K = 8192

# Certificate size constants
CERT_SIZE_4K_ALIGN = 0x1000
CERT_SIZE_8K_ALIGN = 0x2000
CERT_MAX_KEYINFO = 5

# Debug public key, secp256r1 X||Y in the last bytes of the certificate area. Must match boot_swd_auth.h
KEYID_SWD_AUTH = 0x53574441
SWD_AUTH_PUBKEY_LEN = 64

# Manifest version flags
MANIFEST_VERSION_4KB = 1
MANIFEST_VERSION_8KB = 2

FlashCalibPattern = [0x96969999, 0xFC66CC3F]
ImagePattern = [0x35393138, 0x31313738]
CompressFlag = [0x504D4F43, 0x53534552]

class ImgID(Enum):
    IMGID_BOOT = 0
    IMGID_APP = 1
    IMGID_DSP = 2
    IMGID_BL1 = 3
    IMGID_CERT = 4

@unique
class AuthAlg(Enum):
    AuthID_ED25519 = 0

class Manifest_TypeDef(Structure):
    _fields_=[('Pattern',c_uint32 * 2),
              ('Rsvd1',c_uint8 * 6),
              ('RsipKeyGrp',c_uint8),
              ('RsipCfg',c_uint8),
              ('Ver',c_uint8),
              ('ImgID',c_uint8),
              ('AuthAlg',c_uint8),
              ('HashAlg',c_uint8),
              ('MajorImgVer',c_uint16),
              ('MinorImgVer',c_uint16),
              ('ImgSize',c_uint32),
              ('HukEpoch',c_uint32),
              ('RsipIV',c_uint8 * 16),
              ('ImgHash',c_uint8 * HASH_MAX_LEN),
              ('SBPubKey',c_uint8 * PKEY_MAX_LEN),
              ('Signature',c_uint8 * SIGN_MAX_LEN)]

# Extended manifest structure for 8KB support and PQC algorithms
class Manifest_TypeDef_Ext(Structure):
    _fields_=[
        # 嵌套基础结构体
        ('basic_manifest', Manifest_TypeDef),

        # Extension area for PQC algorithms
        ('PQC_AuthAlg',c_uint8),                # PQC authentication algorithm
        ('Rsvd2',c_uint8 * 3),
        ('PQC_KeySize',c_uint16),               # PQC public key size
        ('PQC_SigSize',c_uint16),               # PQC signature size
        ('Rsvd3',c_uint8 * 8),
        ('PQCPubKey',c_uint8 * PKEY_MAX_LEN_EXT),    # PQC public key (up to 4096 bytes)
        ('PQCSignature',c_uint8 * SIGN_MAX_LEN_EXT)] # PQC signature (up to 4096 bytes)

class CertEntry_TypeDef(Structure):
    _fields_=[('KeyID',c_uint),
              ('Hash',c_uint8 * 32)]

class Certificate_TypeDef(Structure):
    _fields_=[('Pattern',c_uint8 * 8),
              ('Rsvd1',c_uint8 * 8),
              ('Ver',c_uint8),
              ('ImgID',c_uint8),
              ('AuthAlg',c_uint8),
              ('HashAlg',c_uint8),
              ('MajorKeyVer',c_uint16),
              ('MinorKeyVer',c_uint16),
              ('TableSize',c_uint32),
              ('EntryNum',c_uint32),
              ('SBPubKey',c_uint8 * PKEY_MAX_LEN),
              ('PKInfo',c_uint8 * sizeof(CertEntry_TypeDef) * CERT_MAX_KEYINFO),
              ('Signature',c_uint8 * SIGN_MAX_LEN)]

# Extended certificate structure for 8KB support and PQC algorithms
class Certificate_TypeDef_Ext(Structure):
    _fields_=[
        # 嵌套基础结构体
        ('basic_cert', Certificate_TypeDef),

        # Extension area for PQC algorithms
        ('PQC_AuthAlg',c_uint8),                # PQC authentication algorithm
        ('Rsvd2',c_uint8 * 3),
        ('PQC_KeySize',c_uint16),               # PQC public key size
        ('PQC_SigSize',c_uint16),               # PQC signature size
        ('Rsvd3',c_uint8 * 8),
        ('PQCPubKey',c_uint8 * PKEY_MAX_LEN_EXT),    # PQC public key (up to 4096 bytes)
        ('PQCSignature',c_uint8 * SIGN_MAX_LEN_EXT)] # PQC signature (up to 4096 bytes)

class SB_HEADER(Structure):
    _fields_=[('reserved', c_uint32*4),
              ('img_hash', c_uint8*32),     # amebad IMG2: SHA256 of image body, including the first IMAGE_HEADER
              ('sb_sig', c_uint8*64)]

def merge_kconfig(manifest: dict, kconfig: dict) -> None:
    """Settings in .config replace those in the preprocessed manifest."""
    manifest['image1'].update({
        'huk_epoch': int(kconfig.get('CONFIG_HUK_EPOCH', 1)),     # .config may lack the option, 1 must stay the Kconfig default
        'huk_derive': 'CONFIG_HUK_DERIVE' in kconfig,
        'kv_v0_curve': int(kconfig.get('CONFIG_KV_V0_CURVE', 0xF)),
        'kv_v1_curve': int(kconfig.get('CONFIG_KV_V1_CURVE', 0xF)),
        'kv_v0_lock': 'CONFIG_KV_V0_LOCK' in kconfig,
        'kv_v1_lock': 'CONFIG_KV_V1_LOCK' in kconfig,
        'kv_pcr_vault': 'CONFIG_KV_PCR_VAULT' in kconfig,
        'kv_pcr_sha': int(kconfig.get('CONFIG_KV_PCR_SHA', 0)),
    })

class ManifestImageConfig:
    def __init__(self, config: dict, image_type:ImageType) -> None:
        self.version:int = config["version"]
        self.img_id:Union[int, None] = config.get("img_id", None)
        self.img_ver_major:Union[int, None] = config.get("img_ver_major", None)
        self.img_ver_minor:Union[int, None] = config.get("img_ver_minor", None)
        self.huk_epoch:Union[int, None] = config.get("huk_epoch", config.get("sec_epoch", None))
        # Key Vault bits of the boot ROM, packed into the u32 huk_epoch, see MANIFEST_HUK_xxx in ameba_secure_boot.h:
        # huk_derive turns the derivation on, kv_v0_curve and kv_v1_curve (0 to 9) ask for the V0 and V1 key pairs,
        # kv_pcr_vault enables the PCR vault, it binds V0 as the PCR attestation key, kv_v0_lock and kv_v1_lock lock the slot.
        # kv_pcr_sha (0 to 3: SHA-224, SHA-256, SHA-384, SHA-512) is the SHA of the PCR. The curves are packed only with huk_derive.
        KV_CURVE_NONE = 0xF
        kv_v0_curve = config.get("kv_v0_curve", KV_CURVE_NONE)
        kv_v1_curve = config.get("kv_v1_curve", KV_CURVE_NONE)
        kv_derive = int(config.get("huk_derive", False))
        if self.huk_epoch is not None:
            if not 0 <= self.huk_epoch <= 0xFF:
                raise ValueError("huk_epoch must be 0 to 255")
            for curve in (kv_v0_curve, kv_v1_curve):
                if curve != KV_CURVE_NONE and not 0 <= curve <= 9:
                    raise ValueError(f"Key Vault curve {curve} is not in 0 to 9")
            kv_pcr_sha = config.get("kv_pcr_sha", 0)
            if not 0 <= kv_pcr_sha <= 3:
                raise ValueError(f"Key Vault PCR SHA {kv_pcr_sha} is not in 0 to 3")
            self.huk_epoch |= ((kv_derive << 8) | (int(config.get("kv_pcr_vault", False)) << 9) | (int(config.get("kv_v0_lock", False)) << 10) |
                               (int(config.get("kv_v1_lock", False)) << 11) | (kv_pcr_sha << 12))
            if kv_derive:
                self.huk_epoch |= (kv_v0_curve << 16) | (kv_v1_curve << 20)

        if image_type != ImageType.CERT:
            #RSIP
            # IMG3 enc: SoCs before amebagreen2 use RDP, not RSIP; new SoCs use RSIP, not RDP
            # Therefore, the rdp_ string is used to determine whether image3's RSIP is enabled.
            if image_type == ImageType.IMAGE3 and any(k.startswith("rdp_") for k in config):
                self.rsip_enable:bool = False
            else:
                self.rsip_enable:bool = config.get("rsip_enable", config.get("rsip_en", False))
            # Whether to encrypt at build time (True) or defer to floader-side encryption (False).
            # Default True to preserve backward compatibility with the pre-SFI behavior where
            # rsip_enable=True always implied compile-time encryption.
            # Set to False explicitly in manifest.json5 to use floader-side encryption (SFI flow).
            self.rsip_encrypt_on_build:bool = config.get("rsip_encrypt_on_build", True)

            # For IMAGE3 with RDP enabled, rsip_iv is needed for RDP encryption (combined with rdp_iv)
            # So we read rsip_iv even when rsip_enable is False for IMAGE3
            # For IMAGE2, we also read rsip_iv even when rsip_enable is False, because IMAGE3 RDP may need it
            if self.rsip_enable or (image_type == ImageType.IMAGE3 and config.get("rdp_enable", False)) or image_type == ImageType.IMAGE2:
                self.rsip_mode:int = config.get("rsip_mode", 1) #0 is CTR, 1 is XTS(CTR+ECB), 2 is GCM
                self.rsip_gcm_tag_len:int = config.get("rsip_gcm_tag_len", 0xFF)
                self.rsip_iv:str = config.get("rsip_iv", "")
                self.rsip_key:List[str] = []
                # rsip_key_grp_override goes into Manifest.RsipKeyGrp so the bootloader can pick
                # the RSIP key group at runtime. Stored inverted: 0 -> group1 (legacy default),
                # 1 -> group0, so images built before this field existed keep using group1.
                self.rsip_key_grp_override:int = 0
                if "rsip_key_group" in config:
                    self.rsip_key = [config[v] for v in config[config["rsip_key_group"]]]
                    self.rsip_key_grp_override = 1 if config["rsip_key_group"].strip().lower().endswith("_g0") else 0
                else:
                    if self.rsip_mode == 0 or self.rsip_mode == 2:
                        self.rsip_key = [config["ctr_key"] if isinstance(config["ctr_key"], str) else config["ctr_key"][config["rsip_key_id"]]]
                    elif self.rsip_mode == 1:
                        self.rsip_key = [
                            config["ecb_key"] if isinstance(config["ecb_key"], str) else config["ecb_key"][config["rsip_key_id"]],
                            config["ctr_key"] if isinstance(config["ctr_key"], str) else config["ctr_key"][config["rsip_key_id"]],
                        ]

            #RDP
            self.rdp_enable:bool = config.get("rdp_enable", config.get("rdp_en", False))
            if self.rdp_enable:
                self.rdp_iv:str = config.get("rdp_iv", "") #NOTE: amebaD dont need rdp_iv
                self.rdp_key:str = ""
                if "rdp_key" in config:
                    if len(config["rdp_key"]) == 64 or len(config["rdp_key"]) == 32:
                        self.rdp_key = config["rdp_key"]
                    else:
                        self.rdp_key = config[config["rdp_key"]]

        #SBOOT:
        if image_type in [ImageType.IMAGE1, ImageType.IMAGE2, ImageType.CERT, ImageType.VBMETA]:  #image3 is not required
            self.sboot_enable:bool = config.get("sboot_enable", config.get("secure_boot_en", False))
            self.sboot_algorithm:str = config["sboot_algorithm"] if "sboot_algorithm" in config else config.get("algorithm", "")
            self.sboot_hash_alg:str = config["sboot_hash_alg"] if "sboot_hash_alg" in config else config.get("hash_alg", "")
            if "sboot_hmac_key" in config:
                self.sboot_hmac_key:str = config[config["sboot_hmac_key"]] if config["sboot_hmac_key"] in config else config["sboot_hmac_key"]
            else:
                self.sboot_hmac_key:str = config.get("hmac_key", "")
            self.sboot_private_key:str = config["sboot_private_key"] if "sboot_private_key" in config else config.get("private_key", "")
            self.sboot_public_key:str = config["sboot_public_key"] if "sboot_public_key" in config else config.get("public_key", "")
            self.sboot_public_key_hash:str = config["sboot_public_key_hash"] if "sboot_public_key_hash" in config else config.get("public_key_hash", "")
            # rtk_hsm spec: the private key lives in the Realtek HSM, so the manifest
            # need not carry the public key.  Always derive it (and its hash) from
            # the HSM; a stale manifest value is overridden, not fatal.
            from rtk_hsm import is_rtk_hsm_spec
            if is_rtk_hsm_spec(self.sboot_private_key):
                derived_pub, derived_hash = _derive_rtk_hsm_pubkey(self.sboot_private_key)
                if self.sboot_public_key and self.sboot_public_key.upper() != derived_pub.upper():
                    print(
                        "rtk_hsm: sboot_public_key in manifest does not match the HSM key "
                        f"resolved from '{self.sboot_private_key}', ignoring manifest value.\n"
                        f"  manifest : {self.sboot_public_key}\n"
                        f"  HSM      : {derived_pub}")
                self.sboot_public_key = derived_pub
                self.sboot_public_key_hash = derived_hash

        #PQC Support (for image2 when version >= 2)
        if "sboot_pqc_algorithm" in config:
            self.sboot_pqc_algorithm = config["sboot_pqc_algorithm"]
        if "sboot_pqc_public_key_hash" in config:
            self.sboot_pqc_public_key_hash = config["sboot_pqc_public_key_hash"]
        if "sboot_pqc_public_key" in config:
            self.sboot_pqc_public_key = config["sboot_pqc_public_key"]
        if "sboot_pqc_private_key" in config:
            self.sboot_pqc_private_key = config["sboot_pqc_private_key"]

class ManifestManager(ABC):
    valid_algorithm = importlib.import_module('security').secure_boot.valid_algorithm

    # PQC algorithm mapping shared between create_manifest and create_cert
    pqc_alg_mapping = {
        'ml_dsa_44': 240,   # AUTHID_PQC_ML_DSA_44
        'ml_dsa_65': 241,   # AUTHID_PQC_ML_DSA_65
        'ml_dsa_87': 242    # AUTHID_PQC_ML_DSA_87
    }
    pqc_sig_size_mapping = {
        'ml_dsa_44': 2420,
        'ml_dsa_65': 3309,
        'ml_dsa_87': 4627
    }
    pqc_key_size_mapping = {'ml_dsa_44': 1312, 'ml_dsa_65': 1952, 'ml_dsa_87': 2592}
    pqc_private_key_size_mapping = {'ml_dsa_44': 2560, 'ml_dsa_65': 4032, 'ml_dsa_87': 4896}

    @staticmethod
    def pqc_enabled(config) -> bool:
        return config.version >= 2 and bool(getattr(config, 'sboot_pqc_algorithm', None))

    def _validate_pqc_keys(self, config: dict):
        algorithm = config.get('sboot_pqc_algorithm')
        if algorithm not in self.pqc_alg_mapping:
            raise ValueError(f'Unsupported PQC algorithm: {algorithm}')
        public_key = self.lib_security.ml_dsa_hex(config.get('sboot_pqc_public_key'), self.pqc_key_size_mapping[algorithm], 'PQC public key')
        self.lib_security.ml_dsa_hex(config.get('sboot_pqc_private_key'), self.pqc_private_key_size_mapping[algorithm], 'PQC private key')
        key_hash = self.lib_security.ml_dsa_hex(config.get('sboot_pqc_public_key_hash'), 32, 'PQC public key hash')
        if hashlib.sha256(public_key).digest() != key_hash:
            raise ValueError('PQC public key SHA256 does not match configured trust hash')
        return public_key

    def _sign_pqc(self, target, config, msg: bytes) -> Error:
        try:
            # Preprocessing already applied section > inherit_from > global precedence.
            public_key = self._validate_pqc_keys(vars(config))
            algorithm = config.sboot_pqc_algorithm
            ret = self.sboot.ml_dsa_sign(algorithm, config.sboot_pqc_private_key, msg, len(msg), target.PQCSignature, config.sboot_pqc_public_key)
            if ret != 0:
                return Error(ErrorType.UNKNOWN_ERROR, f'{algorithm} signature generation/verification failed')
            target.PQC_AuthAlg = self.pqc_alg_mapping[algorithm]
            target.PQC_KeySize = self.pqc_key_size_mapping[algorithm]
            target.PQC_SigSize = self.pqc_sig_size_mapping[algorithm]
            memmove(addressof(target.PQCPubKey), public_key, len(public_key))
            return Error.success()
        except (ValueError, TypeError) as e:
            return Error(ErrorType.INVALID_ARGS, str(e))

    def __init__(self, context: Context) -> None:
        super().__init__()
        self.context = context

        with open(context.manifest_file, 'r') as f:
            self.origin_json_data = json5.load(f)

        self.lib_security = importlib.import_module('security')
        self.sboot = self.lib_security.secure_boot()

        self.new_json_data = manifest_preprocess(self.origin_json_data)
        if getattr(context, 'kconfig', None):    # absent when a script builds the context itself
            merge_kconfig(self.new_json_data, context.kconfig)

        if not self.validate_config(self.new_json_data):
            raise ValueError(f"Invalid JSON format")

        self.image1 = ManifestImageConfig(self.new_json_data['image1'], ImageType.IMAGE1)
        self.image2 = ManifestImageConfig(self.new_json_data['image2'], ImageType.IMAGE2)
        if 'image3' in self.new_json_data:
            self.image3 = ManifestImageConfig(self.new_json_data['image3'], ImageType.IMAGE3)
            # For early than Dplus ICs,  Image3 use RDP encryption, image3 needs image2's rsip_iv (even when image2.rsip_enable is False)
            # The IV for RDP encryption is: image2.rsip_iv + image3.rdp_iv
            if hasattr(self.image3, 'rdp_enable') and self.image3.rdp_enable:
                if hasattr(self.image2, 'rsip_iv') and self.image2.rsip_iv:
                    self.image3.rsip_iv = self.image2.rsip_iv
            elif hasattr(self.image2, 'rsip_iv'):
                # For G2 and later IC, Image3 use rsip protect. Image3 use image2 rsip iv.
                self.image3.rsip_iv = self.image2.rsip_iv
        else:
            context.logger.info(f"manifest file does not contains image3, will use hybrid config for image3")
            # Create a hybrid config for image3
            self.image3 = ManifestImageConfig(self.new_json_data['image1'], ImageType.IMAGE3)
            # Override with image2's IV
            if hasattr(self.image2, 'rsip_iv') and self.image2.rsip_enable:
                self.image3.rsip_iv = self.image2.rsip_iv
        self.dsp = self.image2 #DSP use image2 config
        if 'cert' in self.new_json_data:
            self.cert = ManifestImageConfig(self.new_json_data['cert'], ImageType.CERT)
        else:
            context.logger.info(f"manifest file does not contains cert, will use image2 config for cert")
            self.cert = self.image2
        self.app_all = self.image2 #NOTE: APP_ALL used in compress image
        if 'vbmeta' in self.new_json_data:
            self.vbmeta = ManifestImageConfig(self.new_json_data['vbmeta'], ImageType.VBMETA)

    def validate_pqc_config(self, data: dict) -> bool:
        """Validate PQC configuration based on manifest version for each section"""
        if self.context.soc_project == 'RLE1509':
            # Validate effective image sections, not partial global defaults. PQC is
            # selected independently of classical sboot_enable by its algorithm.
            sections = [data[k] for k in ['image1', 'image2', 'cert', 'vbmeta'] if k in data and isinstance(data[k], dict)]
            if not sections and 'version' in data:
                sections = [data]
            try:
                for section in sections:
                    if type(section.get('version', 1)) is not int or section.get('version', 1) not in [MANIFEST_VERSION_4KB, MANIFEST_VERSION_8KB]:
                        raise ValueError('RLE1509 manifest version must be 1 or 2')
                    if section.get('sboot_enable', section.get('secure_boot_en', False)):
                        algorithm = section.get('sboot_algorithm', section.get('algorithm', ''))
                        if algorithm in self.pqc_alg_mapping:
                            raise ValueError('Use sboot_pqc_algorithm for ML-DSA, not the classical sboot_algorithm')
                    if section.get('version', 1) >= 2:
                        if section.get('sboot_pqc_algorithm'):
                            self._validate_pqc_keys(section)
                        elif 'sboot_pqc_algorithm' not in section and any(k.startswith('sboot_pqc_') for k in section):
                            raise ValueError('PQC keys require sboot_pqc_algorithm')
                    elif any(k.startswith('sboot_pqc_') for k in section):
                        self.context.logger.warning('Version 1 ignores PQC fields; use version 2 to enable PQC')
                if 'image2' in data and 'cert' in data and data['cert']['version'] != data['image2']['version']:
                    raise ValueError('Certificate and image2 must use the same manifest version')
                image1 = data.get('image1', {})
                image2 = data.get('image2', {})
                cert = data.get('cert', image2)
                chain_pqc = [c.get('version', 1) >= 2 and bool(c.get('sboot_pqc_algorithm')) for c in [image1, cert, image2]]
                if any(chain_pqc) and not all(chain_pqc):
                    self.context.logger.warning('Partial PQC configuration cannot boot with PQC OTP enabled; image1, cert and image2 must all be signed')
                if all(chain_pqc[:2]):
                    # ROM IMG1 and the certificate share OTP SEC_PKKEY_PK2_0.
                    # IMG2 may use a different mode/key via its certificate entry.
                    if image1['sboot_pqc_public_key_hash'].upper() != cert['sboot_pqc_public_key_hash'].upper():
                        raise ValueError('IMG1 and certificate PQC keys must share the OTP root hash')
            except (ValueError, TypeError, KeyError) as e:
                self.context.logger.error(str(e))
                return False
            return True

        # List of all PQC fields to check
        pqc_fields = [
            "sboot_pqc_algorithm",
            "sboot_pqc_private_key",
            "sboot_pqc_public_key",
            "sboot_pqc_public_key_hash"
        ]

        # Helper function to validate a single section
        def validate_section(section_name: str, section_data: dict, parent_sboot_enable: bool) -> bool:
            """Validate PQC config for a single section (image1, image2, cert, or global)"""
            section_version = section_data.get("version", 1)
            section_sboot_enable = section_data.get("sboot_enable", parent_sboot_enable)

            # Check if PQC fields exist in this section
            found_pqc_fields = []
            for field in pqc_fields:
                if field in section_data:
                    found_pqc_fields.append(field)

            # Version 2 with secure boot: All PQC fields required
            if section_version >= 2 and section_sboot_enable:
                missing_fields = []
                for field in pqc_fields:
                    if field not in section_data:
                        missing_fields.append(field)

                if missing_fields:
                    self.context.logger.error(
                        f"{section_name}: version {section_version} with sboot_enable requires all PQC fields. "
                        f"Missing fields: {', '.join(missing_fields)}"
                    )
                    return False

            # Version 1 with PQC fields: warning only (will be ignored)
            if section_version == 1 and found_pqc_fields:
                self.context.logger.warning(
                    f"{section_name}: version 1 does not support PQC. "
                    f"Found PQC fields: {', '.join(found_pqc_fields)}. "
                    f"These fields will be ignored. Upgrade to version 2 to enable PQC."
                )

            return True

        # Get global sboot_enable as default
        global_sboot_enable = data.get("sboot_enable", False)

        # Validate global config (section-level PQC fields)
        for field in pqc_fields:
            if field in data:
                # Global has PQC fields, validate as a section
                if not validate_section("global", data, global_sboot_enable):
                    return False
                break

        # Validate each image section independently
        for img_key in ["image1", "image2", "image3", "cert"]:
            if img_key in data and isinstance(data[img_key], dict):
                if not validate_section(img_key, data[img_key], global_sboot_enable):
                    return False

        return True

    def validate_config(self, data:Union[str, dict]) -> bool:
        if isinstance(data, str):
            with open(data, 'r') as f:
                jdata = json5.load(f)
        else:
            jdata = data

        # First validate PQC configuration if this is the root config
        if isinstance(data, dict):
            # Validate PQC configuration based on version
            if not self.validate_pqc_config(jdata):
                return False

        for key, value in jdata.items():
            if isinstance(value, dict):
                res = self.validate_config(value)
                if res == False:
                    return False
                if value.get('rsip_en', False) and value.get('rdp_en', False):
                    self.context.logger.error(f'rsip_en and rdp_en cannot be enabled at same time')
                    return False
            else:
                if key in ["img_ver_major", "img_ver_minor"]:
                    img_id = jdata.get('img_id', None)
                    if img_id == ImgID.IMGID_BOOT.value:
                        if value > 0x7FFF:
                            self.context.logger.error(f'{key} should in range 0~32767!!!')
                            return False
                    else:
                        if value > 0xFFFF:
                            self.context.logger.error(f'{key} should in range 0~65535!!!')
                            return False
                elif key == "hmac_key":
                    if len(value) != 64:
                        self.context.logger.error(f'{key} format error: should be 64 bytes')
                        return False
                elif key in ["rsip_iv", "rdp_iv"]:
                    if len(value) != 16 and len(value) != 32:
                        self.context.logger.error(f'{key} format error: should be 16/32 bytes: {len(value)}')
                        return False
                elif key == "gcm_tag_len":
                    choices = [4, 8, 16]
                    if value not in choices:
                        self.context.logger.error(f'{key} format error: should be one of {choices}')
                        return False
                elif key == "rsip_mode":
                    #NOTE: amebad only support mode 0
                    choices = [0] if self.context.soc_project == "amebad" else [0, 1, 2]
                    if value not in choices:
                        self.context.logger.error(f'{key} format error: should be one of {choices}')
                        return False
                elif key == "rsip_key_id":
                    choices = [0, 1]
                    if value not in choices:
                        self.context.logger.error(f'{key} format error: should be one of {choices}')
                        return False
                elif key in ["ctr_key", "rdp_key", "sboot_public_key_hash"]:
                    if isinstance(value, list):
                        if any(len(v) != 64 and len(v) != 32 for v in value):
                            self.context.logger.error(f'{key} format error: should be 32/64 bytes')
                            return False
                    elif len(value) != 64 and len(value) != 32 and value not in jdata:
                        self.context.logger.error(f'{key} format error: should be 32/64 bytes: {value}, current len: {len(value)}')
                        return False
                elif key.startswith("ecb_key"):
                    if isinstance(value, list):
                        if any(len(v) != 64 for v in value):
                            self.context.logger.error(f'{key} format error: should be 64 bytes')
                            return False
                    elif len(value) != 64:
                        self.context.logger.error(f'{key} format error: should be 64 bytes')
                        return False
                elif key == "algorithm" or key == "sboot_algorithm":
                    if value not in self.valid_algorithm:
                        self.context.logger.error(f'{key} format error: should be one of {self.valid_algorithm}')
                        return False
                elif key == "rsip_key_group":
                    if value not in jdata:
                        self.context.logger.error(f'rsip_key_group: {value} not exist')
                        return False
                    for k in jdata[value]:
                        if k not in jdata:
                            self.context.logger.error(f'{value}: {k} not exist')
                            return False

                    # 验证rsip_key_group中的算法名与rsip_mode匹配
                    rsip_mode = jdata.get("rsip_mode", None)
                    if rsip_mode is not None:
                        # 从rsip_key_group名称中提取算法名
                        key_group_lower = value.lower()
                        if "xts" in key_group_lower and rsip_mode != 1:
                            self.context.logger.error(f'rsip_key_group "{value}" indicates XTS mode but rsip_mode is {rsip_mode} (expected 1 for XTS)')
                            return False
                        elif "gcm" in key_group_lower and rsip_mode != 2:
                            self.context.logger.error(f'rsip_key_group "{value}" indicates GCM mode but rsip_mode is {rsip_mode} (expected 2 for GCM)')
                            return False
                        elif "ctr" in key_group_lower and rsip_mode != 0:
                            self.context.logger.error(f'rsip_key_group "{value}" indicates CTR mode but rsip_mode is {rsip_mode} (expected 0 for CTR)')
                            return False
        return True

    def get_image_config(self, image_type:Union[ImageType, str]) -> ManifestImageConfig:
        if isinstance(image_type, str):
            return getattr(self, image_type.lower())
        else:
            return getattr(self, image_type.name.lower())

    def create_cert(self, output_file:str, *entry_pairs) -> Error:
        # Check if using extended certificate
        use_extended_cert = self.image2.version >= 2

        if use_extended_cert:
            cert = Certificate_TypeDef_Ext()
            memset(addressof(cert), 0xFF, sizeof(cert))
            # 使用 basic_cert_part 指向嵌套的基础结构
            basic_cert_part = cert.basic_cert
        else:
            cert = Certificate_TypeDef()
            memset(addressof(cert), 0xFF, sizeof(cert))
            # basic_cert_part 直接指向 cert 本身
            basic_cert_part = cert

        basic_cert_part.Ver = self.image2.version
        basic_cert_part.ImgID = self.image2.img_id
        ImagePattern_lsb = [htonl_to_ntohl(i) for i in ImagePattern]
        ImagePattern_bytes = bytes.fromhex(list_to_hex_str(ImagePattern_lsb))
        memmove(addressof(basic_cert_part.Pattern), ImagePattern_bytes, sizeof(basic_cert_part.Pattern))
        basic_cert_part.MajorKeyVer = self.image2.img_ver_major
        basic_cert_part.MinorKeyVer = self.image2.img_ver_minor

        print(f"Certificate set: Ver={basic_cert_part.Ver}, ImgID={basic_cert_part.ImgID}, MajorKeyVer={basic_cert_part.MajorKeyVer}, MinorKeyVer={basic_cert_part.MinorKeyVer}")

        # Build entry list dynamically
        entries = []

        # step-1: Add provided entry pairs (backward compatibility)
        if len(entry_pairs) % 2:
            return Error(ErrorType.INVALID_ARGS, 'Certificate entries must be KeyID/name pairs')
        for i in range(0, len(entry_pairs), 2):
            entries.append((int(entry_pairs[i]), entry_pairs[i+1]))
            print(f"Added entry pair: KeyID={entry_pairs[i]}, name={entry_pairs[i+1]}")

        # step-2: Add PQC entry if version >= 2 and not already added
        if self.image2.version >= 2:
            has_pqc = any(e[1] == 'image2_pqc' for e in entries)
            add_pqc = self.pqc_enabled(self.image2) if self.context.soc_project == 'RLE1509' else hasattr(self.image2, 'sboot_pqc_public_key_hash')
            if not has_pqc and add_pqc:
                entries.append((1, 'image2_pqc'))
                print(f"Auto-added PQC entry: KeyID=1, name=image2_pqc")

        # step-3: Add user-defined keys from global manifest configuration
        for key, value in self.new_json_data.items():
            if key.startswith('user_defined_key_') and isinstance(value, str) and len(value) == 64:  # 32 bytes = 64 hex chars
                try:
                    key_id = int(key.split('_')[-1])
                    entries.append((key_id, key))
                    print(f"Added user-defined key: KeyID={key_id}, name={key}")
                except (ValueError, IndexError):
                    self.context.logger.warning(f"Invalid user_defined_key format: {key}")

        # step-4: Debug authentication public key. KeyID is fixed, a user_defined_key with the same id would be ambiguous.
        swd_auth_pub = None
        swd_auth_pub_hex = self.new_json_data.get('swd_auth_public_key')
        if swd_auth_pub_hex:
            if any(e[0] == KEYID_SWD_AUTH for e in entries):
                return Error(ErrorType.INVALID_ARGS, f"KeyID {KEYID_SWD_AUTH:#x} is reserved for swd_auth_public_key, remove user_defined_key_{KEYID_SWD_AUTH}")
            try:
                pub_bytes = bytes.fromhex(swd_auth_pub_hex)
            except ValueError:
                return Error(ErrorType.INVALID_ARGS, "swd_auth_public_key is not hex")
            if len(pub_bytes) != SWD_AUTH_PUBKEY_LEN:
                return Error(ErrorType.INVALID_ARGS, f"swd_auth_public_key must be secp256r1 X||Y, {SWD_AUTH_PUBKEY_LEN} bytes, got {len(pub_bytes)}")
            half = SWD_AUTH_PUBKEY_LEN // 2
            try:
                ec.EllipticCurvePublicNumbers(int.from_bytes(pub_bytes[:half], 'big'), int.from_bytes(pub_bytes[half:], 'big'), ec.SECP256R1()).public_key()
            except ValueError:
                return Error(ErrorType.INVALID_ARGS, "swd_auth_public_key is not a point on secp256r1")
            swd_auth_pub = pub_bytes
            entries.append((KEYID_SWD_AUTH, 'swd_auth'))
            print(f"Added swd auth key: KeyID={KEYID_SWD_AUTH}, curve=secp256r1")

        print(f"Total entries: {len(entries)}")
        for i, (key_id, name) in enumerate(entries):
            print(f"  Entry[{i}]: KeyID={key_id}, name={name}")

        if self.context.soc_project == 'RLE1509':
            key_ids = [entry[0] for entry in entries]
            if len(entries) > CERT_MAX_KEYINFO or len(set(key_ids)) != len(key_ids) or any(k < 0 or k > 0xFFFFFFFF for k in key_ids):
                return Error(ErrorType.INVALID_ARGS, 'Certificate requires at most five unique uint32 KeyIDs')
            if self.pqc_enabled(self.image2) and (1, 'image2_pqc') not in entries:
                return Error(ErrorType.INVALID_ARGS, 'IMG2 PQC trust hash must use certificate KeyID 1')

        # Check entry limit (Certificate structure supports max CERT_MAX_KEYINFO entries)
        if len(entries) > CERT_MAX_KEYINFO:
            return Error(ErrorType.INVALID_ARGS, f"Too many certificate entries ({len(entries)}), at most {CERT_MAX_KEYINFO} are supported")

        entry_num = len(entries)
        entry_size = entry_num * sizeof(CertEntry_TypeDef)
        cert_entries = []
        for _ in range(0, entry_num):
            entry = CertEntry_TypeDef()
            memset(addressof(entry), 0xFF, sizeof(entry))
            cert_entries.append(entry)

        cert_size = sizeof(Certificate_TypeDef) - sizeof(CertEntry_TypeDef) * CERT_MAX_KEYINFO - SIGN_MAX_LEN
        basic_cert_part.TableSize = cert_size + entry_size
        basic_cert_part.EntryNum = entry_num

        # Process certificate entries
        for i, (key_id, entry_name) in enumerate(entries):
            cert_entries[i].KeyID = key_id

            # Handle special case for PQC key hash
            if entry_name == 'image2_pqc':
                if hasattr(self.image2, 'sboot_pqc_public_key_hash'):
                    if self.pqc_enabled(self.image2):
                        try:
                            self._validate_pqc_keys(vars(self.image2))
                        except (ValueError, TypeError) as e:
                            return Error(ErrorType.INVALID_ARGS, str(e))
                    hash_bytes = bytes.fromhex(self.image2.sboot_pqc_public_key_hash)
                    memmove(addressof(cert_entries[i].Hash), hash_bytes, min(len(hash_bytes), 32))
            elif entry_name == 'swd_auth':
                memmove(addressof(cert_entries[i].Hash), hashlib.sha256(swd_auth_pub).digest(), 32)   # as SBOOT_Validate_PubKey
            # Handle user-defined keys
            elif entry_name.startswith('user_defined_key_'):
                hash_value = self.new_json_data[entry_name]
                hash_bytes = bytes.fromhex(hash_value)
                memmove(addressof(cert_entries[i].Hash), hash_bytes, min(len(hash_bytes), 32))
            # Handle image-based keys (original behavior)
            else:
                entry_config = self.get_image_config(entry_name)
                if hasattr(entry_config, 'sboot_public_key_hash') and entry_config.sboot_public_key_hash is not None:
                    hash_bytes = bytes.fromhex(entry_config.sboot_public_key_hash)
                    memmove(addressof(cert_entries[i].Hash), hash_bytes, min(len(hash_bytes), 32))

        # Entries are signed by PQC even in a pure-PQC certificate.
        pkinfo_offset = addressof(basic_cert_part) + cert_size
        for i in range(0, entry_num):
            memmove(pkinfo_offset + i * sizeof(cert_entries[i]), addressof(cert_entries[i]), sizeof(cert_entries[i]))

        classical_enable = self.image2.sboot_enable or (self.context.soc_project == 'RLE1509' and self.cert.sboot_enable)
        if self.context.soc_project == 'RLE1509' and not classical_enable and self.pqc_enabled(self.cert):
            self.sboot.IsHMAC = 0
            if self.sboot.gen_hash_id(basic_cert_part, self.image2.sboot_hash_alg or 'sha256') != 0:
                return Error(ErrorType.UNKNOWN_ERROR, "self.sboot gen hash id failed")
        if classical_enable:
            if self.cert.sboot_algorithm in self.pqc_alg_mapping:
                return Error(ErrorType.INVALID_ARGS, 'ML-DSA must use the PQC extension, not classical authentication')
            # parse signing key json
            pubkey_bytes = bytes.fromhex(self.cert.sboot_public_key)
            if len(pubkey_bytes) > PKEY_MAX_LEN:
                return Error(ErrorType.INVALID_ARGS, 'Classical public key exceeds its fixed slot')
            memmove(addressof(basic_cert_part.SBPubKey), pubkey_bytes, len(pubkey_bytes))

            basic_cert_part.AuthAlg = self.sboot.gen_auth_id(self.cert.sboot_algorithm)
            if basic_cert_part.AuthAlg == -1:
                return Error(ErrorType.UNKNOWN_ERROR, "self.sboot gen auth id failed")

            self.sboot.IsHMAC = 0
            if self.sboot.gen_hash_id(basic_cert_part, self.image2.sboot_hash_alg) != 0:
                return Error(ErrorType.UNKNOWN_ERROR, "self.sboot gen hash id failed")

            # gen ECC signature
            self.sboot.HmacKey = self.image2.sboot_hmac_key
            self.sboot.HmacKeyLen = len(self.image2.sboot_hmac_key) // 2

            ret = self.sboot.gen_signature(basic_cert_part.AuthAlg, self.cert.sboot_private_key, basic_cert_part.SBPubKey, basic_cert_part, basic_cert_part.TableSize, basic_cert_part.Signature)
            if ret != 0:
                return Error(ErrorType.UNKNOWN_ERROR, f"self.sboot gen signature failed: {ret}")

        if use_extended_cert and self.pqc_enabled(self.cert):
            ret = self._sign_pqc(cert, self.cert, string_at(addressof(cert), basic_cert_part.TableSize))
            if ret:
                return ret

        # Write certificate to file
        with open(output_file, 'wb') as f:
            total_cert_size = 0
            # write cert part (include public key)
            f.write(string_at(addressof(cert), cert_size))
            total_cert_size += cert_size
            # write key entries
            for i in range(0, entry_num):
                f.write(string_at(addressof(cert_entries[i]), sizeof(cert_entries[i])))
                total_cert_size += sizeof(cert_entries[i])
            # write ecc signature
            f.write(string_at(addressof(basic_cert_part.Signature), SIGN_MAX_LEN))
            total_cert_size += SIGN_MAX_LEN
            print(f"PQC certificate basic done, total_cert_size: {total_cert_size}, entry_num:{entry_num}")

            if use_extended_cert:
                pqc_ext_size = sizeof(Certificate_TypeDef_Ext) - sizeof(Certificate_TypeDef)
                f.write(string_at(addressof(cert) + sizeof(Certificate_TypeDef), pqc_ext_size))
                total_cert_size += pqc_ext_size

                # Pad to CERT_SIZE_8K_ALIGN
                pad_count = CERT_SIZE_8K_ALIGN - total_cert_size
            else:
                # Pad to CERT_SIZE_4K_ALIGN
                pad_count = CERT_SIZE_4K_ALIGN - basic_cert_part.TableSize - SIGN_MAX_LEN
            # The debug public key takes the last SWD_AUTH_PUBKEY_LEN bytes of the padding
            if swd_auth_pub is not None:
                if pad_count < SWD_AUTH_PUBKEY_LEN:
                    return Error(ErrorType.UNKNOWN_ERROR, "no room for the swd auth public key in the certificate area")
                f.write(b'\xFF' * (pad_count - SWD_AUTH_PUBKEY_LEN) + swd_auth_pub)
            else:
                f.write(b'\xFF' * pad_count)

        return Error.success()

    def create_manifest(self, output_file:str, input_file:str, img_type = ImageType.UNKNOWN, compress = False, hash_skip_bytes = 0, hash_input_file = None) -> Error:
        image_type = img_type if img_type != ImageType.UNKNOWN else parse_image_type(input_file)
        valid_type = [ImageType.IMAGE1, ImageType.IMAGE2, ImageType.APP_ALL]
        if image_type not in valid_type: #NOTE: APP_ALL used in compress image
            return Error(ErrorType.INVALID_ARGS, f"create manifest only for {valid_type}: {image_type}")
        image_config = self.get_image_config(image_type)
        if image_type == ImageType.IMAGE1 and image_config.huk_epoch is None:
            return Error(ErrorType.INVALID_ARGS,
                         "SecEpoch is missing: pass --kconfig <project .config> or set huk_epoch in manifest.json5")

        if compress:
            global ImagePattern
            ImagePattern[0] = CompressFlag[0]
            ImagePattern[1] = CompressFlag[1]

        # Choose manifest structure based on version
        use_extended_manifest = image_config.version >= 2

        if use_extended_manifest:
            manifest = Manifest_TypeDef_Ext()
            memset(addressof(manifest), 0xFF, sizeof(manifest))
            # 使用 basic_manifest_part 指向嵌套的基础结构
            basic_manifest_part = manifest.basic_manifest
            manifest_size = MANIFEST_SIZE_8K
        else:
            manifest = Manifest_TypeDef()
            memset(addressof(manifest), 0xFF, sizeof(manifest))
            # basic_manifest_part 直接指向 manifest 本身
            basic_manifest_part = manifest
            manifest_size = MANIFEST_SIZE_4K

        basic_manifest_part.ImgID = image_config.img_id
        basic_manifest_part.Ver = image_config.version
        if basic_manifest_part.ImgID == ImgID.IMGID_BOOT.value:
            FlashCalibPattern_lsb = [htonl_to_ntohl(i) for i in FlashCalibPattern]
            FlashCalibPattern_bytes = bytes.fromhex(list_to_hex_str(FlashCalibPattern_lsb))
            memmove(addressof(basic_manifest_part.Pattern), FlashCalibPattern_bytes, sizeof(basic_manifest_part.Pattern))
        else:
            ImagePattern_lsb = [htonl_to_ntohl(i) for i in ImagePattern]
            ImagePattern_bytes = bytes.fromhex(list_to_hex_str(ImagePattern_lsb))
            memmove(addressof(basic_manifest_part.Pattern), ImagePattern_bytes, sizeof(basic_manifest_part.Pattern))

        basic_manifest_part.MajorImgVer = image_config.img_ver_major
        basic_manifest_part.MinorImgVer = image_config.img_ver_minor
        if image_config.huk_epoch is not None:
            basic_manifest_part.HukEpoch = image_config.huk_epoch

        print(f"Manifest set: Ver={basic_manifest_part.Ver}, ImgID={basic_manifest_part.ImgID}, MajorImgVer={basic_manifest_part.MajorImgVer}, MinorImgVer={basic_manifest_part.MinorImgVer}")

        if image_config.rsip_enable:
            for i, img in enumerate([self.image1, self.image2, self.image3], start=1):
                if img is None: continue #NOTE: manifest maybe not contain image3
                # Only process rsip_mode for images that have rsip_enable and rsip_mode attribute
                if not hasattr(img, 'rsip_enable') or not img.rsip_enable:
                    continue
                rsip_mode = getattr(img, 'rsip_mode', None)
                if rsip_mode is None:
                    continue
                basic_manifest_part.RsipCfg = basic_manifest_part.RsipCfg & (~(0x03 << (i * 2))|(rsip_mode << (i * 2)))

            memmove(addressof(basic_manifest_part.RsipIV), bytes.fromhex(image_config.rsip_iv), 8)
            basic_manifest_part.RsipCfg = basic_manifest_part.RsipCfg & (((image_config.rsip_gcm_tag_len // 4) >> 1) | ~0x03)
            # Record the RSIP key group so the bootloader can select group0/group1 at runtime
            # (see MANIFEST_RSIP_IMG2_KEY_GROUP in ameba_secure_boot.h).
            basic_manifest_part.RsipKeyGrp = getattr(image_config, "rsip_key_grp_override", 0) & 0x01
        if ImgID.IMGID_APP.value == basic_manifest_part.ImgID:
            # Check image3's rdp_enable configuration instead of current image's config
            rdp_enable = False
            if self.image3 is not None and hasattr(self.image3, 'rdp_enable'):
                rdp_enable = self.image3.rdp_enable
            print("image3.rdp_enable", rdp_enable)
            if rdp_enable:
                # Use rsip_iv from image_config (may be from image2), and rdp_iv from image3
                memmove(addressof(basic_manifest_part.RsipIV), bytes.fromhex(image_config.rsip_iv), 8)
                rdp_iv = self.image3.rdp_iv if hasattr(self.image3, 'rdp_iv') else image_config.rdp_iv
                memmove(byref(basic_manifest_part.RsipIV, 8), bytes.fromhex(rdp_iv), 8)

        basic_manifest_part.ImgSize = os.path.getsize(input_file)

        if image_config.sboot_enable:
            if image_config.sboot_algorithm in self.pqc_alg_mapping:
                return Error(ErrorType.INVALID_ARGS, 'ML-DSA must use the PQC extension, not classical authentication')
            if (ImagePattern[0] == CompressFlag[0]) and (ImagePattern[1] == CompressFlag[1]):
                #NOTE: compress use cert keys
                public_key = self.cert.sboot_public_key
                private_key = self.cert.sboot_private_key
            else:
                public_key = image_config.sboot_public_key
                private_key = image_config.sboot_private_key

            pubkey_bytes = bytes.fromhex(public_key)
            if len(pubkey_bytes) > PKEY_MAX_LEN:
                return Error(ErrorType.INVALID_ARGS, 'Classical public key exceeds its fixed slot')
            memmove(addressof(basic_manifest_part.SBPubKey), pubkey_bytes, len(pubkey_bytes))

            basic_manifest_part.AuthAlg = self.sboot.gen_auth_id(image_config.sboot_algorithm)
            if basic_manifest_part.AuthAlg == -1:
                return Error(ErrorType.UNKNOWN_ERROR, "self.sboot gen auth id failed")
            self.sboot.IsHMAC = 0
            if self.sboot.gen_hash_id(basic_manifest_part, image_config.sboot_hash_alg) != 0:
                return Error(ErrorType.UNKNOWN_ERROR, "self.sboot gen hash id failed")
            self.sboot.HmacKey = image_config.sboot_hmac_key
            self.sboot.HmacKeyLen = len(image_config.sboot_hmac_key) // 2
            # The image hash must exclude RSIP GCM tag bins (authenticated by RSIP HW OTF).
            # image1 has a single leading tag bin -> hash_skip_bytes skips it in input_file.
            # image2/3 have interspersed tag bins -> caller passes hash_input_file, a
            # plaintext-only concatenation (no gcm prepends). ImgSize still uses input_file.
            hash_file = hash_input_file if hash_input_file else input_file
            ret = self.sboot.gen_image_hash(hash_file, basic_manifest_part.ImgHash, hash_skip_bytes)
            if ret != 0:
                return Error(ErrorType.UNKNOWN_ERROR, f"self.sboot gen image hash failed: {ret}")

            ret = self.sboot.gen_signature(basic_manifest_part.AuthAlg, private_key, basic_manifest_part.SBPubKey, basic_manifest_part, sizeof(Manifest_TypeDef) - SIGN_MAX_LEN, basic_manifest_part.Signature)
            if ret != 0:
                return Error(ErrorType.UNKNOWN_ERROR, f"self.sboot gen signature failed: {ret}")
        elif self.pqc_enabled(image_config) or image_type in ([ImageType.IMAGE1, ImageType.IMAGE2, ImageType.APP_ALL]
                             if self.context.soc_project in ['RLE1509', 'RTL8720F', 'amebagreen2']
                             else [ImageType.IMAGE2, ImageType.APP_ALL]):
            # Always populate the image hash (plain SHA-256) even when secure boot
            # is disabled, so a boot stage that checks it can reject a flash-corrupted
            # image. IMAGE2(app) is validated by the bootloader on every SoC that
            # adopts the always-on hash. IMAGE1 is also hashed on RLE1509 (ROM validates
            # it) and on RTL8720F/amebagreen2, whose fullmac HCI boot packs IMG2 with an
            # IMAGE1-type manifest that the bootloader validates; their ROM ignores the
            # IMG1 HashAlg/ImgHash when secure boot is off. Other SoCs run a production
            # mask ROM that would misbehave on a non-0xFF IMG1 HashAlg when sboot is off.
            self.sboot.IsHMAC = 0
            hash_alg = (image_config.sboot_hash_alg or 'sha256') if self.pqc_enabled(image_config) else 'sha256'
            self.sboot.HmacKey = image_config.sboot_hmac_key
            self.sboot.HmacKeyLen = len(image_config.sboot_hmac_key) // 2
            if self.sboot.gen_hash_id(basic_manifest_part, hash_alg) != 0:
                return Error(ErrorType.UNKNOWN_ERROR, "self.sboot gen hash id failed")
            hash_file = hash_input_file if hash_input_file else input_file
            ret = self.sboot.gen_image_hash(hash_file, basic_manifest_part.ImgHash, hash_skip_bytes)
            if ret != 0:
                return Error(ErrorType.UNKNOWN_ERROR, f"self.sboot gen image hash failed: {ret}")

        if self.pqc_enabled(image_config):
            # PQC authenticates the same base bytes as classical ECC, not the
            # extension metadata or either signature slot (ROM wire format).
            msg = string_at(addressof(manifest), sizeof(Manifest_TypeDef) - SIGN_MAX_LEN)
            ret = self._sign_pqc(manifest, image_config, msg)
            if ret:
                return ret

        with open(output_file, 'wb') as f:
            # Write the correct manifest structure
            if use_extended_manifest:
                f.write(string_at(addressof(manifest), sizeof(Manifest_TypeDef_Ext)))
                pad_count = manifest_size - sizeof(Manifest_TypeDef_Ext)
            else:
                f.write(string_at(addressof(manifest), sizeof(Manifest_TypeDef)))
                pad_count = manifest_size - sizeof(Manifest_TypeDef)
            f.write(b'\xFF' * pad_count)
        return Error.success()

    def create_sboot(self, output_file:str, input_file:str, image_type = ImageType.UNKNOWN) -> Error:
        if image_type == ImageType.UNKNOWN:
            #Detect image type by image name
            image_type = parse_image_type(input_file)
        image_config = self.get_image_config(image_type)
        layout_file = self.context.layout_file
        if image_config.sboot_enable:
            lib_security = importlib.import_module('security')
            sboot = lib_security.secure_boot()

            with open(input_file, 'rb') as f:
                content = f.read()
            origin_size = len(content)
            padded_size = ((origin_size - 1) // 4 + 1) * 4
            content.ljust(padded_size, b'\xFF')

            if image_type == ImageType.IMAGE1:
                section_addr = get_layout_address(layout_file, "KM4_BOOT_XIP", "ORIGIN")
                if section_addr == '':
                    self.context.logger.fatal(f"Failed to parse addr for KM4_BOOT_XIP in {layout_file}")
                addr = (int(section_addr, 16) + padded_size).to_bytes(4, 'little')
            else: # image_config.secure_image2_en
                if image_type == ImageType.IMAGE2:
                    section_addr = get_layout_address(layout_file, "KM4_IMG2_XIP", "ORIGIN")
                    if section_addr == '':
                        self.context.logger.fatal(f"Failed to parse addr for KM4_IMG2_XIP in {layout_file}")
                    addr = (int(section_addr, 16) + padded_size).to_bytes(4, 'little')
                else:
                    addr = (0xFFFFFFFF).to_bytes(4, 'little')
            new_content = content[:0x10] + addr + content[0x14:]

            sbHdr = SB_HEADER()
            memset(addressof(sbHdr), 0xFF, sizeof(sbHdr))
            if image_type == ImageType.IMAGE2:
                # IMG2 is verified by bootloader: sign SHA256(whole image) instead of the image itself.
                # The first IMAGE_HEADER is included so image_size/sb_header(patched above) are authenticated too.
                img_hash = hashlib.sha256(new_content[:padded_size]).digest()
                memmove(sbHdr.img_hash, img_hash, len(img_hash))
                sboot.gen_signature(AuthAlg.AuthID_ED25519.value, image_config.sboot_private_key, image_config.sboot_public_key, img_hash, len(img_hash), sbHdr.sb_sig)
            else:
                # IMG1 is verified by ROM: keep signing the whole image
                sboot.gen_signature(AuthAlg.AuthID_ED25519.value, image_config.sboot_private_key, image_config.sboot_public_key, new_content[0x20:], padded_size - 0x20, sbHdr.sb_sig)

            with open(output_file, 'wb') as f:
                f.write(new_content)

                f.write(string_at(addressof(sbHdr), sizeof(sbHdr)))
                if image_type == ImageType.IMAGE2:
                    new_size = ((padded_size + sizeof(sbHdr) - 1) // 4096 + 1) * 4096
                    pad_count = new_size - sizeof(sbHdr) - padded_size
                    f.write(b'\xFF' * pad_count)
        else:
            shutil.copy(input_file, output_file)
        return Error.success()

    @staticmethod
    def create_keypair(context:Context, output_file:str, algorithm:str) -> Error:
        context.logger.info(f"create keypair file for {algorithm}")
        lib_security = importlib.import_module('security')
        sboot = lib_security.secure_boot()
        auth_alg_id = sboot.gen_auth_id(algorithm)
        if auth_alg_id == -1:
            print("Fail to create keypair, ret: %d"%auth_alg_id)
            return Error(ErrorType.UNKNOWN_ERROR, f"Fail to create keypair for {algorithm}, ret: {auth_alg_id}")

        # ML-DSA keys belong only to the PQC extension.
        if algorithm in ManifestManager.pqc_alg_mapping:
            key_info = {'sboot_pqc_algorithm': algorithm}
        else:
            key_info = {'sboot_algorithm': algorithm}

        if algorithm in ManifestManager.pqc_alg_mapping:
            ret = sboot.ml_dsa_genkey(algorithm, key_info)
            if ret != 0:
                return Error(ErrorType.UNKNOWN_ERROR, f"Failed to generate {algorithm} keypair, ret: {ret}")
        elif auth_alg_id == AuthAlg.AuthID_ED25519.value:
            sboot.ed25519_genkey(key_info)
        else:
            curve = sboot.get_supported_curve(auth_alg_id)
            sboot.ecdsa_genkey(curve, key_info)

        with open(output_file, 'w') as f:
            json5.dump(key_info, f, indent=2)
        return Error.success()

    def transform_to_pem(self, output_file:str, algorithm:str, image_type) -> Error:
        supportted_alg = ['ed25519', 'secp256r1']
        if algorithm not in supportted_alg:
            self.context.logger.error(f"not support algorithm: {algorithm}, support: {supportted_alg}")
            return Error(ErrorType.INVALID_ARGS, "not support algorithm")
        image_config = self.get_image_config(image_type)
        private_key = bytes.fromhex(image_config.sboot_private_key)
        public_key = bytes.fromhex(image_config.sboot_public_key)
        public_key_hash_hex = image_config.sboot_public_key_hash
        final_priv = None
        if algorithm == 'ed25519':
            seed = private_key[:32]
            expected_pk = public_key
            priv = ed25519.Ed25519PrivateKey.from_private_bytes(seed)
            pub = priv.public_key()
            pub_raw = pub.public_bytes(
                encoding=serialization.Encoding.Raw,
                format=serialization.PublicFormat.Raw
            )
            if pub_raw == expected_pk:
                final_priv = priv
            calc_hash = hashlib.sha256(pub_raw).hexdigest().upper()
            json_hash_upper = public_key_hash_hex.upper()
            if calc_hash != json_hash_upper:
                self.context.logger.warning(f"hash not match: {json_hash_upper} vs {calc_hash}")
        elif algorithm == 'secp256r1':
            private_value = int.from_bytes(private_key, byteorder='big')
            final_priv = ec.derive_private_key(private_value, ec.SECP256R1())
            pub = final_priv.public_key()
            pub_raw = pub.public_bytes(
                encoding=serialization.Encoding.X962,
                format=serialization.PublicFormat.UncompressedPoint
            )
            expected_pk = public_key
            pub_to_compare = pub_raw
            if len(expected_pk) == 64 and len(pub_raw) == 65:
                pub_to_compare = pub_raw[1:]

            if pub_to_compare != expected_pk:
                self.context.logger.warning(
                    f"Public key mismatch! Config: {expected_pk.hex()[:10]}... Derived: {pub_to_compare.hex()[:10]}..."
                )
            calc_hash = hashlib.sha256(pub_raw).hexdigest().upper()
            json_hash_upper = public_key_hash_hex.upper()

            if calc_hash != json_hash_upper:
                calc_hash_no_header = hashlib.sha256(pub_raw[1:]).hexdigest().upper()
                if calc_hash_no_header == json_hash_upper:
                    pass
                else:
                    self.context.logger.warning(f"hash not match: {json_hash_upper} vs {calc_hash}")

        enc = serialization.NoEncryption()
        pem_pkcs8 = final_priv.private_bytes(
            encoding=serialization.Encoding.PEM,
            format=serialization.PrivateFormat.PKCS8,
            encryption_algorithm=enc
        )
        with open(output_file, "wb") as f:
            f.write(pem_pkcs8)
        return Error.success()

    def transform_to_pem(self, output_file:str, algorithm:str, image_type) -> Error:
        supportted_alg = ['ed25519', 'secp256r1']
        if algorithm not in supportted_alg:
            self.context.logger.error(f"not support algorithm: {algorithm}, support: {supportted_alg}")
            return Error(ErrorType.INVALID_ARGS, "not support algorithm")
        image_config = self.get_image_config(image_type)
        private_key = bytes.fromhex(image_config.sboot_private_key)
        public_key = bytes.fromhex(image_config.sboot_public_key)
        public_key_hash_hex = image_config.sboot_public_key_hash
        final_priv = None
        if algorithm == 'ed25519':
            seed = private_key[:32]
            expected_pk = public_key
            priv = ed25519.Ed25519PrivateKey.from_private_bytes(seed)
            pub = priv.public_key()
            pub_raw = pub.public_bytes(
                encoding=serialization.Encoding.Raw,
                format=serialization.PublicFormat.Raw
            )
            if pub_raw == expected_pk:
                final_priv = priv
            calc_hash = hashlib.sha256(pub_raw).hexdigest().upper()
            json_hash_upper = public_key_hash_hex.upper()
            if calc_hash != json_hash_upper:
                self.context.logger.warning(f"hash not match: {json_hash_upper} vs {calc_hash}")
        elif algorithm == 'secp256r1':
            private_value = int.from_bytes(private_key, byteorder='big')
            final_priv = ec.derive_private_key(private_value, ec.SECP256R1())
            pub = final_priv.public_key()
            pub_raw = pub.public_bytes(
                encoding=serialization.Encoding.X962,
                format=serialization.PublicFormat.UncompressedPoint
            )
            expected_pk = public_key
            pub_to_compare = pub_raw
            if len(expected_pk) == 64 and len(pub_raw) == 65:
                pub_to_compare = pub_raw[1:]

            if pub_to_compare != expected_pk:
                self.context.logger.warning(
                    f"Public key mismatch! Config: {expected_pk.hex()[:10]}... Derived: {pub_to_compare.hex()[:10]}..."
                )
            calc_hash = hashlib.sha256(pub_raw).hexdigest().upper()
            json_hash_upper = public_key_hash_hex.upper()

            if calc_hash != json_hash_upper:
                calc_hash_no_header = hashlib.sha256(pub_raw[1:]).hexdigest().upper()
                if calc_hash_no_header == json_hash_upper:
                    pass
                else:
                    self.context.logger.warning(f"hash not match: {json_hash_upper} vs {calc_hash}")

        enc = serialization.NoEncryption()
        pem_pkcs8 = final_priv.private_bytes(
            encoding=serialization.Encoding.PEM,
            format=serialization.PrivateFormat.PKCS8,
            encryption_algorithm=enc
        )
        with open(output_file, "wb") as f:
            f.write(pem_pkcs8)
        return Error.success()
