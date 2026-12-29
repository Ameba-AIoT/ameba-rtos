#Note: Previously defined variables cannot be used directly in this file
#unless passed through -D
cmake_minimum_required(VERSION 3.20.0)
include(${c_CMAKE_FILES_DIR}/image_postbuild.cmake)

set(img ${c_IMAGE_OUTPUT_DIR})
set(app ${img}/${c_APP_BINARY_NAME})
# SOLO delivers the km55ns image and its OTA separately, see the km55ns script
ameba_set_if(CONFIG_IOT_MCU_COMBINED ota ${img}/mcu_app_ota.bin p_ELSE ${img}/ota_all.bin)
ameba_modify_file_path(${app} app_ns p_SUFFIX _ns)
ameba_modify_file_path(${ota} ota_ns p_SUFFIX _ns)

ameba_set_if(CONFIG_MP_INCLUDED c_SDK_IMAGE_FOLDER_NAME image_mp p_ELSE image)
ameba_set_if(CONFIG_WHC_HOST_LOC_KM55NS_MENU AP_IMAGEDIR ${CMAKE_BINARY_DIR}/project_km55ns/${c_SDK_IMAGE_FOLDER_NAME} p_ELSE ${img})

# 1. FULLMAC firmware for the host driver, the second one is image2 of both cores
if(CONFIG_WHC_INTF_SPDIO AND CONFIG_WHC_DEV_MENU)
    ameba_set_if(CONFIG_MP_INCLUDED fw_suffix _MP)
    ameba_file_concat(${img}/combined_image2_all.bin ${c_IMAGE2_ALL_FILES})
    # Keep FW_2 last: both write manifest_fullmac_image.bin beside the output, and the one left must be that of FW_2
    ameba_axf2bin_fw_pack(${FINAL_IMAGE_DIR}/RTL8720F_FW_1${fw_suffix}.bin p_FULLMAC_IMAGE ${img}/fullmac_ram_1_prepend.bin)
    ameba_axf2bin_fw_pack(${FINAL_IMAGE_DIR}/RTL8720F_FW_2${fw_suffix}.bin p_FULLMAC_IMAGE ${img}/combined_image2_all.bin)
endif()

# 2. Package image2 and image3 (empty without TrustZone) into the app image, also makes app_ns
ameba_axf2bin_fw_pack(${app} p_IMAGE2 ${c_IMAGE2_ALL_FILES} p_IMAGE3 ${c_IMAGE3_ALL_FILES})

# 3. Append the read-only volumes
if(CONFIG_LITTLEFS_WITHIN_APP_IMG)
    ameba_append_rolfs(${app})
    ameba_append_rolfs(${app_ns})
endif()
if(CONFIG_FATFS_WITHIN_APP_IMG)
    ameba_append_fatfs(${app} ${AP_IMAGEDIR}/target_img2.map)
    ameba_append_fatfs(${app_ns} ${AP_IMAGEDIR}/target_img2.map)
endif()

# 4. Make the OTA image, with the bootloader if it is upgraded too
if(CONFIG_UPGRADE_BOOTLOADER)
    set(boot ${img}/${c_BOOT_BINARY_NAME})
    ameba_modify_file_path(${boot} boot_ns p_SUFFIX _ns)
endif()
ameba_make_ota(${ota} ${app} ${boot})
ameba_make_ota(${ota_ns} ${app_ns} ${boot_ns})

# 5. Deliver
ameba_copy_file(${app} ${FINAL_IMAGE_DIR})
ameba_copy_file(${ota} ${FINAL_IMAGE_DIR})
