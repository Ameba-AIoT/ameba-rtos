#Note: Previously defined variables cannot be used directly in this file
#unless passed through -D
cmake_minimum_required(VERSION 3.20.0)
include(${c_CMAKE_FILES_DIR}/image_postbuild.cmake)
set(v_USER_CUSTOM_LOG_PREFIX "AP_POSTBUILD")

set(img ${c_SDK_IMAGE_TARGET_DIR})
set(axf ${img}/target_pure_img2.axf)
set(map ${img}/target_img2.map)

# 1. Extract the sections from the axf
# The C++ unwind and constructor tables are in flash or DRAM, CONFIG_IMG2_FLASH selects the linker script
set(tables .ARM.extab .ARM.exidx .ctors .dtors .preinit_array .init_array .fini_array)
if(CONFIG_IMG2_FLASH)
    set(xip_tables ${tables})
else()
    set(ram_tables ${tables})
endif()
ameba_axf2bin_extract(${img}/ram_2.bin      ${axf} .code .data .mmu_tbl ${ram_tables})
ameba_axf2bin_extract(${img}/xip_image2.bin ${axf} .xip_image2.text ${xip_tables})
if(CONFIG_BT)
    ameba_axf2bin_extract(${img}/APP.trace ${axf} .bluetooth_trace.text)
endif()
ameba_copy_file(${img}/ram_2.bin ${img}/ca32_image2_all.bin)

# 2. Build ATF, it packs ca32_image2_all.bin into fip.bin
# TODO: need to catch the error
ameba_execute_process(
    COMMAND ${CMAKE_COMMAND} -E echo "Building atf img"
    COMMAND ${CMAKE_COMMAND} -E env make -j CROSS_COMPILE=${CROSS_COMPILE} PROJECT_DIR=${c_SOC_PROJECT_DIR}/project_ap BUILD_BASE=${BUILD_BASE} -C ${c_BASEDIR}/component/soc/${c_SOC_TYPE}/atf image
    WORKING_DIRECTORY ${c_BASEDIR}/component/soc/${c_SOC_TYPE}/atf
)

ameba_execute_process(
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl1/bl1.dump ${c_SDK_IMAGE_TARGET_DIR}/bl1.dump
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl2/bl2.dump ${c_SDK_IMAGE_TARGET_DIR}/bl2.dump
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl32/bl32.dump ${c_SDK_IMAGE_TARGET_DIR}/bl32.dump
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl1/bl1.map ${c_SDK_IMAGE_TARGET_DIR}/bl1.map
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl2/bl2.map ${c_SDK_IMAGE_TARGET_DIR}/bl2.map
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl32/bl32.map ${c_SDK_IMAGE_TARGET_DIR}/bl32.map
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl1/bl1.elf ${c_SDK_IMAGE_TARGET_DIR}/bl1.elf
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl2/bl2.elf ${c_SDK_IMAGE_TARGET_DIR}/bl2.elf
    COMMAND ${CMAKE_COMMAND} -E copy ${BUILD_BASE}/project_ap/make/atf/bl32/bl32.elf ${c_SDK_IMAGE_TARGET_DIR}/bl32.elf
)

# 3. Align, then add the image header. The symbol gives the load address.
ameba_axf2bin_pad(${img}/bl1_sram.bin 32)
ameba_axf2bin_pad(${img}/bl1.bin 32)
ameba_axf2bin_pad(${img}/fip.bin 32)
ameba_axf2bin_pad(${img}/xip_image2.bin 32)
ameba_axf2bin_prepend_head(${img}/xip_image2_prepend.bin ${img}/xip_image2.bin __flash_text_start__    ${map})
ameba_axf2bin_prepend_head(${img}/bl1_sram_prepend.bin   ${img}/bl1_sram.bin   __ca32_bl1_sram_start__ ${map})
ameba_axf2bin_prepend_head(${img}/bl1_prepend.bin        ${img}/bl1.bin        __ca32_bl1_dram_start__ ${map})
ameba_axf2bin_prepend_head(${img}/fip_prepend.bin        ${img}/fip.bin        __ca32_fip_dram_start__ ${map})

# 4. Join them into image2
ameba_file_concat(${img}/ap_image_all.bin ${img}/xip_image2_prepend.bin ${img}/bl1_sram_prepend.bin ${img}/bl1_prepend.bin ${img}/fip_prepend.bin)

if(NOT CONFIG_CP_TEST_CA32)
    ameba_image_analyze()
endif()
