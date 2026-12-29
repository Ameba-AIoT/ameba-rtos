#Note: Previously defined variables cannot be used directly in this file
#unless passed through -D
cmake_minimum_required(VERSION 3.20.0)
include(${c_CMAKE_FILES_DIR}/image_postbuild.cmake)
set(t_USER_CUSTOM_LOG_PREFIX "KM4TZ_IMG2_POSTBUILD")

set(img ${c_SDK_IMAGE_TARGET_DIR})
set(axf ${img}/target_pure_img2.axf)
set(map ${img}/target_img2.map)

# 1. Extract the sections from the axf
# The C++ unwind tables are in PSRAM or SRAM, see ARM_EXCEPTION_SECTION in the linker script
if(CONFIG_IMG2_PSRAM AND NOT (CONFIG_MP_SHRINK AND CONFIG_WHC_INTF_IPC))
    set(psram_unwind .ARM.extab .ARM.exidx)
else()
    set(sram_unwind .ARM.extab .ARM.exidx)
endif()
ameba_axf2bin_extract(${img}/xip_image2.bin ${axf} .xip_image2.text)
ameba_axf2bin_extract(${img}/sram_2.bin     ${axf} .sram_image2.text.data ${sram_unwind})
ameba_axf2bin_extract(${img}/psram_2.bin    ${axf} .psram_image2.text.data ${psram_unwind})
if(CONFIG_BT)
    ameba_axf2bin_extract(${img}/APP.trace ${axf} .bluetooth_trace.text)
endif()
if(CONFIG_BT_COEXIST AND CONFIG_COEXIST_DEV)
    ameba_axf2bin_extract(${img}/COEX.trace ${axf} .coex_trace.text)
endif()

# 2. Align, then add the image header. The symbol gives the load address.
ameba_axf2bin_pad(${img}/xip_image2.bin 32)
ameba_axf2bin_pad(${img}/psram_2.bin 32)
if(CONFIG_MP_SHRINK AND CONFIG_WHC_INTF_IPC)
    ameba_axf2bin_pad(${img}/sram_2.bin 163776)
else()
    ameba_axf2bin_pad(${img}/sram_2.bin 32)
endif()
ameba_axf2bin_prepend_head(${img}/xip_image2_prepend.bin ${img}/xip_image2.bin __flash_text_start__   ${map})
ameba_axf2bin_prepend_head(${img}/sram_2_prepend.bin     ${img}/sram_2.bin     __sram_image2_start__  ${map})
ameba_axf2bin_prepend_head(${img}/psram_2_prepend.bin    ${img}/psram_2.bin    __psram_image2_start__ ${map})

# 3. Join them into image2. MP shrink starts with its own entry instead of xip.
if(CONFIG_MP_SHRINK AND CONFIG_WHC_INTF_IPC)
    ameba_axf2bin_extract(${img}/entry.bin ${axf} .sram_image2.entry)
    ameba_axf2bin_pad(${img}/entry.bin 992)
    ameba_axf2bin_prepend_head(${img}/entry_prepend.bin ${img}/entry.bin __image2_entry_func__ ${map})
    ameba_file_concat(${img}/km4tz_image2_all.bin ${img}/entry_prepend.bin ${img}/sram_2_prepend.bin ${img}/psram_2_prepend.bin)
else()
    ameba_file_concat(${img}/km4tz_image2_all.bin ${img}/xip_image2_prepend.bin ${img}/sram_2_prepend.bin ${img}/psram_2_prepend.bin)
endif()

ameba_image_analyze()
