#Note: Previously defined variables cannot be used directly in this file
#unless passed through -D
cmake_minimum_required(VERSION 3.20.0)
include(${c_CMAKE_FILES_DIR}/image_postbuild.cmake)
set(t_USER_CUSTOM_LOG_PREFIX "KM55NS_IMG2_POSTBUILD")

set(img ${c_SDK_IMAGE_TARGET_DIR})
set(axf ${img}/target_pure_img2.axf)
set(map ${img}/target_img2.map)

# 1. Extract the sections from the axf
# The C++ unwind tables are next to the code, see IMG2_TEXT_LMA_REGION in the linker script
if(CONFIG_IMG2_FLASH)
    set(xip_unwind .ARM.extab .ARM.exidx)
elseif(CONFIG_IMG2_SRAM)
    set(sram_unwind .ARM.extab .ARM.exidx)
else()
    set(psram_unwind .ARM.extab .ARM.exidx)
endif()
ameba_axf2bin_extract(${img}/sram_2.bin     ${axf} .sram_image2.text.data ${sram_unwind})
ameba_axf2bin_extract(${img}/xip_image2.bin ${axf} .xip_image2.text ${xip_unwind})
ameba_axf2bin_extract(${img}/psram_2.bin    ${axf} .psram_image2.text.data ${psram_unwind})
if(CONFIG_BT)
    ameba_axf2bin_extract(${img}/APP.trace ${axf} .bluetooth_trace.text)
endif()
if(CONFIG_BT_COEXIST AND CONFIG_COEXIST_DEV)
    ameba_axf2bin_extract(${img}/COEX.trace ${axf} .coex_trace.text)
endif()
if(CONFIG_SDN_DEV)
    ameba_axf2bin_extract(${img}/SDN.trace ${axf} .sdn_trace.text)
endif()

# 2. Align, then add the image header. The symbol gives the load address.
ameba_axf2bin_pad(${img}/xip_image2.bin 32)
ameba_axf2bin_pad(${img}/sram_2.bin 32)
ameba_axf2bin_pad(${img}/psram_2.bin 32)
ameba_axf2bin_prepend_head(${img}/sram_2_prepend.bin     ${img}/sram_2.bin     __sram_image2_start__  ${map} p_BOOT_INDEX 0x02020202)
ameba_axf2bin_prepend_head(${img}/psram_2_prepend.bin    ${img}/psram_2.bin    __psram_image2_start__ ${map})
ameba_axf2bin_prepend_head(${img}/xip_image2_prepend.bin ${img}/xip_image2.bin __flash_text_start__   ${map})

# 3. Join them into image2
ameba_file_concat(${img}/km55ns_image2_all.bin ${img}/xip_image2_prepend.bin ${img}/sram_2_prepend.bin ${img}/psram_2_prepend.bin)

# 4. SOLO: deliver this core as its own app and OTA image
if(CONFIG_IOT_MCU_COMBINED)
    set(iot_app ${img}/iot_app.bin)
    set(iot_ota ${img}/iot_app_ota.bin)
    ameba_axf2bin_fw_pack(${iot_app} p_IMAGE2 ${img}/km55ns_image2_all.bin)
    ameba_copy_file(${iot_app} ${FINAL_IMAGE_DIR})
    # ota_prepend_header takes an input named iot*_app as the NP image
    if(CONFIG_COMPRESS_OTA_IMG)
        ameba_axf2bin_compress(${img}/iot_app_compress.bin ${iot_app})
        ameba_copy_file(${img}/iot_app_compress.bin ${img}/iot_tmp_app.bin)
        ameba_axf2bin_ota_prepend_head(${iot_ota} ${img}/iot_tmp_app.bin)
        ameba_remove_file(${img}/iot_tmp_app.bin)
    else()
        ameba_axf2bin_ota_prepend_head(${iot_ota} ${iot_app})
    endif()
    ameba_copy_file(${iot_ota} ${FINAL_IMAGE_DIR})
endif()

ameba_image_analyze()
