ameba_add_image(target_imgtool_floader p_EXCLUDE_FROM_ALL)
# Use variable c_CURRENT_IMAGE to represent full image target name

###############################  ADD COMPONENT  ###################################
add_compile_definitions(
    CONFIG_NON_OS
    CONFIG_NAND_DOWNLOAD_EN
)

ameba_add_subdirectory_internal(${c_COMPONENT_DIR}/soc/common/flash_download/imgtool_floader)
ameba_add_subdirectory(${c_COMPONENT_DIR}/soc/common/flash_wrapper)
ameba_add_subdirectory(${c_CMPT_CHIPINFO_DIR})
ameba_add_subdirectory(${c_CMPT_SOC_DIR}/lib/bootloader lib_bootloader)

target_sources(${c_CURRENT_IMAGE} PRIVATE
    ${c_CMPT_FWLIB_DIR}/ram_common/ameba_reset.c
    ${c_CMPT_FWLIB_DIR}/ram_common/ameba_tim.c
    ${c_CMPT_FWLIB_DIR}/ram_common/ameba_clk.c
    ${c_CMPT_FWLIB_DIR}/ram_km4tz/ameba_flashclk.c
    ${c_CMPT_FWLIB_DIR}/ram_common/ameba_pll.c
    ${c_CMPT_FWLIB_DIR}/ram_common/ameba_ldo.c
    ${c_CMPT_USRCFG_DIR}/ameba_bootcfg.c
    ${c_CMPT_BOOTLOADER_DIR}/bootloader_clk.c

    ${c_CMPT_USB_DIR}/common/hal/amebagreen2_usb.c
    ${c_CMPT_USB_DIR}/common/core/usb_os.c
    ${c_CMPT_USB_DIR}/common/core/usb_hal.c
    ${c_CMPT_USB_DIR}/common/core/usb_phy.c
)

target_include_directories(${c_CURRENT_IMAGE} PRIVATE ${c_CMPT_USB_DIR}/common/core)

# NOR chip handling: this image picks single fwlib sources by name, so it needs
# the same either/or as fwlib/ram_km4tz/CMakeLists.txt.
if (CONFIG_NOR_FLASH_NEW_STRATEGY)
    ameba_add_subdirectory(${c_COMPONENT_DIR}/soc/common/nor_flash)
else()
    target_sources(${c_CURRENT_IMAGE} PRIVATE
        ${c_CMPT_FWLIB_DIR}/ram_km4tz/ameba_nor_flash.c
    )
endif()

###############################  GENERATE IMAGE  ###################################

#---------------- PRE LINK -------------------#
add_custom_command(
    TARGET ${c_CURRENT_IMAGE} PRE_LINK
    COMMAND ${CMAKE_C_COMPILER} -E -P -xc -c -DGENERATE_FLOADER_LD ${c_IMG1_LD} -o ${CMAKE_CURRENT_BINARY_DIR}/rlx8721d.ld -I ${c_MENUCONFIG_DIR}
    COMMAND ${CMAKE_COMMAND} -E cat ${c_LINK_ROM_SYMBOL_S} >> ${CMAKE_CURRENT_BINARY_DIR}/rlx8721d.ld
    COMMENT "build imgtool_flashloader linkerscript rlx8721d.ld"
)

#----------------- LINKING -------------------#
target_link_libraries(${c_CURRENT_IMAGE}
    PRIVATE
    -T${CMAKE_CURRENT_BINARY_DIR}/rlx8721d.ld
    ${c_MCU_PROJ_CONFIG}
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/text.map

    -Wl,--whole-archive
    $<TARGET_PROPERTY:${c_MCU_PROJ_CONFIG},${c_CURRENT_IMAGE}_libraries>
    $<TARGET_PROPERTY:${c_MCU_PROJ_CONFIG},${c_CURRENT_IMAGE}_whole_archive_libs>
    -Wl,--no-whole-archive

    $<TARGET_PROPERTY:${c_MCU_PROJ_CONFIG},${c_CURRENT_IMAGE}_no_whole_archive_libs>

    ${c_LINK_ROM_LIB} #WARNING: keep this at last
)

#--------------- POST BUILD ------------------#
add_custom_command(TARGET ${c_CURRENT_IMAGE} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${c_SDK_IMAGE_TARGET_DIR}
    COMMAND ${CMAKE_COMMAND} -E touch ${c_SDK_IMAGE_TARGET_DIR}/.gitignore
    COMMAND ${CMAKE_COMMAND} -E copy text.map ${c_SDK_IMAGE_TARGET_DIR}/text_loader.map
    COMMAND ${CMAKE_COMMAND} -E copy ${c_CURRENT_IMAGE}.axf ${c_SDK_IMAGE_TARGET_DIR}/target_imgtool_floader.axf
    COMMAND ${CMAKE_NM} ${c_SDK_IMAGE_TARGET_DIR}/target_imgtool_floader.axf | sort > ${c_SDK_IMAGE_TARGET_DIR}/target_loader.map
    COMMAND ${CMAKE_OBJDUMP} -d ${c_SDK_IMAGE_TARGET_DIR}/target_imgtool_floader.axf > ${c_SDK_IMAGE_TARGET_DIR}/target_imgtool_floader.asm
    COMMAND ${CMAKE_COMMAND} -E copy ${c_SDK_IMAGE_TARGET_DIR}/target_imgtool_floader.axf ${c_SDK_IMAGE_TARGET_DIR}/target_pure_loader.axf
    COMMAND ${CMAKE_STRIP} ${c_SDK_IMAGE_TARGET_DIR}/target_pure_loader.axf
    COMMAND ${CMAKE_COMMAND} -E copy ${c_SDK_IMAGE_TARGET_DIR}/target_loader.map ${c_SDK_IMAGE_TARGET_DIR}/target_imgtool_floader.map

    COMMAND ${CMAKE_COMMAND} -E echo "  BIN      imgtool_flashloader.bin"

    COMMAND ${CMAKE_COMMAND}
        # common variables
        -Dc_BASEDIR=${c_BASEDIR}  # dir of sdk's root
        -Dc_CMAKE_FILES_DIR=${c_CMAKE_FILES_DIR} # dir of cmake scripts
        -Dc_SOC_PROJECT_DIR=${c_SOC_PROJECT_DIR} # dir of soc project
        -Dc_MCU_PROJECT_DIR=${c_MCU_PROJECT_DIR} # dir of current mcu project
        -Dc_MCU_PROJECT_NAME=${c_MCU_PROJECT_NAME} # name of current mcu project
        -Dc_MCU_KCONFIG_FILE=${c_MCU_KCONFIG_FILE} # file of current project's kconfig file
        -Dc_SDK_IMAGE_TARGET_DIR=${c_SDK_IMAGE_TARGET_DIR} # dir of image output

        # user's variables
        -DFINAL_IMAGE_DIR=${FINAL_IMAGE_DIR}
        -DBUILD_TYPE=${BUILD_TYPE}
        -DANALYZE_MP_IMG=${ANALYZE_MP_IMG}
        -DDAILY_BUILD=${DAILY_BUILD}
        -DEXTERN_DIR=${EXTERN_DIR}

        -DIMGTOOL_LOADER=y

        # cmake toolchain variables
        -DIMAGESCRIPTDIR=${IMAGESCRIPTDIR}
        -DCMAKE_SIZE=${CMAKE_SIZE}
        -DCMAKE_OBJCOPY=${CMAKE_OBJCOPY}

        -P ${CMAKE_CURRENT_SOURCE_DIR}/../image1/${c_POST_BUILD_SCRIPT}

    COMMAND ${CMAKE_COMMAND} -E copy ${c_SDK_IMAGE_TARGET_DIR}/imgtool_flashloader.bin     ${c_SDK_FLOADER_BIN_DIR}/floader_${c_SOC_TYPE}.bin
    COMMAND ${CMAKE_COMMAND} -E remove -f ${c_SDK_IMAGE_TARGET_DIR}/imgtool_flashloader.bin
)

################################  EXTRA PROCESS  ###################################
set(link_deps
    ${c_LAYOUT_LD}
    ${c_IMG1_LD}
    ${c_LINK_ROM_SYMBOL_S}
    ${c_LINK_ROM_LIB}
)

set_target_properties(${c_CURRENT_IMAGE} PROPERTIES
    #WARNING: values for these parameter MUST be placed inside a pair of quotes
    # ADDITIONAL_CLEAN_FILES
    #     "${clean_files}"
    LINK_DEPENDS
        "${link_deps}"
)

################################  CUSTOM TARGET  ###################################

add_custom_target(
    imgtool_flashloader
    COMMENT "build imgtool_flashloader only"
    DEPENDS ${c_CURRENT_IMAGE}
)
