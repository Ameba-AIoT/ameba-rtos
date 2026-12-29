#Note: Previously defined variables cannot be used directly in this file
#unless passed through -D
cmake_minimum_required(VERSION 3.20.0)
include(${c_CMAKE_FILES_DIR}/image_postbuild.cmake)

set(img ${c_IMAGE_OUTPUT_DIR})
set(app    ${img}/${c_APP_BINARY_NAME})
set(ota    ${img}/ota_all.bin)
set(ota_ns ${img}/ota_all_ns.bin)
ameba_modify_file_path(${app} app_ns p_SUFFIX _ns)

# 1. FULLMAC firmware for the host driver
if(CONFIG_WHC_DEV_MENU AND (CONFIG_WHC_INTF_SPDIO OR CONFIG_WHC_INTF_USB))
    ameba_set_if(CONFIG_WHC_INTF_USB fw_name RTL8851FU_FW p_ELSE RTL8851FS_FW)
    ameba_set_if(CONFIG_MP_INCLUDED fw_suffix _MP)
    ameba_axf2bin_fw_pack(${img}/${fw_name}_1${fw_suffix}.bin p_FULLMAC_IMAGE ${img}/fullmac_ram_1_prepend.bin)
    ameba_axf2bin_fw_pack(${img}/${fw_name}_2${fw_suffix}.bin p_FULLMAC_IMAGE ${img}/km4tz_image2_all.bin)
    ameba_copy_file(${img}/${fw_name}_1${fw_suffix}.bin ${FINAL_IMAGE_DIR})
    ameba_copy_file(${img}/${fw_name}_2${fw_suffix}.bin ${FINAL_IMAGE_DIR})
endif()

# 2. Package image2 and image3 (empty without TrustZone) into the app image, also makes app_ns
ameba_axf2bin_fw_pack(${app} p_IMAGE2 ${c_IMAGE2_ALL_FILES} p_IMAGE3 ${c_IMAGE3_ALL_FILES})

# 3. Append the read-only volumes
if(CONFIG_LITTLEFS_WITHIN_APP_IMG)
    ameba_append_rolfs(${app})
    ameba_append_rolfs(${app_ns})
endif()
if(CONFIG_FATFS_WITHIN_APP_IMG)
    ameba_append_fatfs(${app} ${img}/target_img2.map)
    ameba_append_fatfs(${app_ns} ${img}/target_img2.map)
endif()

# 4. Make the OTA image, with the bootloader if it is upgraded too
if(CONFIG_UPGRADE_BOOTLOADER)
    set(boot ${c_IMAGE1_ALL_FILES})
    ameba_modify_file_path(${boot} boot_ns p_SUFFIX _ns)
endif()
ameba_make_ota(${ota} ${app} ${boot})
ameba_make_ota(${ota_ns} ${app_ns} ${boot_ns})

# 5. Deliver
ameba_copy_file(${app} ${FINAL_IMAGE_DIR})
ameba_copy_file(${ota} ${FINAL_IMAGE_DIR})
