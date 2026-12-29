#Note: Previously defined variables cannot be used directly in this file
#unless passed through -D
cmake_minimum_required(VERSION 3.20.0)
include(${c_CMAKE_FILES_DIR}/image_postbuild.cmake)
set(t_USER_CUSTOM_LOG_PREFIX "LP_POSTBUILD")

set(img ${c_SDK_IMAGE_TARGET_DIR})
set(axf ${img}/target_pure_img2.axf)
set(map ${img}/target_img2.map)

# 1. Extract the sections from the axf
# ameba_img2_sram.ld does not place the C++ unwind tables, the linker puts them after .sram_image2.text.data
ameba_axf2bin_extract(${img}/sram_2.bin        ${axf} .sram_image2.text.data .ARM.extab .ARM.exidx)
ameba_axf2bin_extract(${img}/xip_image2.bin    ${axf} .xip_image2.text)
ameba_axf2bin_extract(${img}/psram_image2.bin  ${axf} .psram_image2.text.data)
ameba_axf2bin_extract(${img}/ram_retention.bin ${axf} .ram_retention.text .ram_retention.entry)

# 2. Align, then add the image header. The symbol gives the load address.
ameba_axf2bin_pad(${img}/sram_2.bin 32)
ameba_axf2bin_pad(${img}/psram_image2.bin 32)
ameba_axf2bin_pad(${img}/xip_image2.bin 32)
ameba_axf2bin_prepend_head(${img}/sram_2_prepend.bin       ${img}/sram_2.bin       __sram_image2_start__  ${map})
ameba_axf2bin_prepend_head(${img}/psram_image2_prepend.bin ${img}/psram_image2.bin __psram_image2_start__ ${map})
ameba_axf2bin_prepend_head(${img}/xip_image2_prepend.bin   ${img}/xip_image2.bin   __flash_text_start__   ${map})

# 3. Join them into image2
ameba_file_concat(${img}/km0_image2_all.bin ${img}/xip_image2_prepend.bin ${img}/sram_2_prepend.bin ${img}/psram_image2_prepend.bin)

ameba_image_analyze()
