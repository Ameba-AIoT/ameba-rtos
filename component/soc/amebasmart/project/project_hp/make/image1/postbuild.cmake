#Note: Previously defined variables cannot be used directly in this file
#unless passed through -D
cmake_minimum_required(VERSION 3.20.0)
include(${c_CMAKE_FILES_DIR}/image_postbuild.cmake)
set(t_USER_CUSTOM_LOG_PREFIX "HP_POSTBUILD")

set(img ${c_SDK_IMAGE_TARGET_DIR})
set(axf ${img}/target_pure_loader.axf)
set(map ${img}/target_loader.map)

# 1. Extract the sections from the axf
ameba_axf2bin_extract(${img}/ram_1.bin    ${axf} .ram_image1.entry .ram_image1.text .ram_image1.data)
ameba_axf2bin_extract(${img}/xip_boot.bin ${axf} .xip_image1.text)

# 2. Align, then add the image header. The symbol gives the load address.
ameba_axf2bin_pad(${img}/ram_1.bin 32)
ameba_axf2bin_prepend_head(${img}/ram_1_prepend.bin ${img}/ram_1.bin __ram_start_table_start__ ${map})

# The floaders also run this script, they only need ram_1
if(IMGTOOL_LOADER)
    ameba_axf2bin_fw_pack(${img}/imgtool_flashloader.bin p_IMAGE_IMGTOOL_FLOADER ${img}/ram_1_prepend.bin)
    return()
endif()

# 3. Package the bootloader, it is ram_1 only
ameba_copy_file(${img}/ram_1_prepend.bin ${img}/km4_boot.bin)
ameba_axf2bin_fw_pack(${img}/${c_BOOT_BINARY_NAME} p_IMAGE1 ${img}/km4_boot.bin)
ameba_copy_file(${img}/${c_BOOT_BINARY_NAME} ${FINAL_IMAGE_DIR})
