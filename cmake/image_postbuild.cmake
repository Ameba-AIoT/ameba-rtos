#Note: Common part of the postbuild.cmake scripts, which run with "cmake -P": variables of the build are only those passed through -D
include(${CMAKE_CURRENT_LIST_DIR}/axf2bin.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/utility.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/global_define.cmake)
import_kconfig("CONFIG" ${c_MCU_KCONFIG_FILE})
ameba_reset_global_define() #NOTE: Some variables like c_MP need to update after import kconfig

# Copy the given sections of an axf into a bin file
#   ameba_axf2bin_extract(<bin> <axf> <section>...)
function(ameba_axf2bin_extract bin axf)
    set(sections ${ARGN})
    list(TRANSFORM sections PREPEND "-j;")
    ameba_execute_process(COMMAND ${CMAKE_OBJCOPY} ${sections} -Obinary ${axf} ${bin})
endfunction()

# Join files in the given order
#   ameba_file_concat(<output> <file>...)
function(ameba_file_concat output)
    ameba_execute_process(COMMAND ${CMAKE_COMMAND} -E cat ${ARGN} OUTPUT_FILE ${output})
endfunction()

# Code size and stack analysis of image2, reports only, changes no image
function(ameba_image_analyze)
    if(CONFIG_AMEBA_RLS OR DEFINED ENV{AMEBA_SKIP_IMAGE_ANALYZE})
        return()
    endif()
    message("========== Image analyze start ==========")
    ameba_execute_process(p_SHOW_OUTPUT
        COMMAND ${CODE_ANALYZE_PYTHON} ${ANALYZE_MP_IMG} ${DAILY_BUILD} ${CODE_ANALYZE_RETRY}
        WORKING_DIRECTORY ${c_SDK_IMAGE_TARGET_DIR}
    )
    # The static analyze (stack/task parsing) only understands GNU objdump output, skip it for llvm-objdump
    if(NOT CONFIG_TOOLCHAIN_LLVM)
        ameba_execute_process(p_SHOW_OUTPUT
            COMMAND ${STATIC_ANALYZE_PYTHON} ${DAILY_BUILD} ${c_MCU_PROJECT_DIR}
            WORKING_DIRECTORY ${c_SDK_IMAGE_TARGET_DIR}/../
        )
    endif()
    message("========== Image analyze end ==========")
endfunction()

# Append the read-only littlefs volume "rolfs:" to an app image. vfs.c looks for it 32B aligned after the app.
function(ameba_append_rolfs app)
    if(NOT IS_DIRECTORY "${ROLFS_CONTENT_DIR}")
        message(FATAL_ERROR "CONFIG_LITTLEFS_WITHIN_APP_IMG needs a content directory, register it with ameba_add_rolfs_content()")
    endif()
    set(rolfs ${c_IMAGE_OUTPUT_DIR}/littlefs_rolfs.bin)
    ameba_execute_process(COMMAND python ${c_BASEDIR}/tools/image_scripts/vfs.py -t LITTLEFS --rolfs-header -dir ${ROLFS_CONTENT_DIR} -out ${rolfs})
    ameba_axf2bin_pad(${app} 32)
    ameba_file_append(${app} ${rolfs})
endfunction()

# Append fatfs.bin of the SoC project to an app image. vfs.c looks for it 4KB aligned after the app.
#   <map>  map of the core that mounts it, gives the address in the header
function(ameba_append_fatfs app map)
    set(fatfs ${c_SOC_PROJECT_DIR}/fatfs.bin)
    if(NOT EXISTS ${fatfs})
        message(FATAL_ERROR "Lack of fatfs.bin when enabling CONFIG_FATFS_WITHIN_APP_IMG")
    endif()
    set(fatfs_prepend ${c_SOC_PROJECT_DIR}/fatfs_prepend.bin)
    ameba_axf2bin_pad(${app} 4096)
    ameba_axf2bin_prepend_head(${fatfs_prepend} ${fatfs} VFS1_FLASH_BASE_ADDR ${map})
    ameba_file_append(${app} ${fatfs_prepend})
endfunction()

# Make an OTA image from an app image, compressed if CONFIG_COMPRESS_OTA_IMG
#   ameba_make_ota(<ota> <app> [<boot>])  <boot>: bootloader to upgrade together with the app
function(ameba_make_ota ota app)
    # ota_prepend_header tells the input types apart by file name, so its input must be called tmp_app
    set(tmp_app ${c_IMAGE_OUTPUT_DIR}/tmp_app.bin)
    if(CONFIG_COMPRESS_OTA_IMG)
        ameba_modify_file_path(${app} app_compress p_SUFFIX _compress)
        ameba_axf2bin_compress(${app_compress} ${app})
        ameba_copy_file(${app_compress} ${tmp_app})
    else()
        ameba_copy_file(${app} ${tmp_app})
    endif()
    ameba_axf2bin_ota_prepend_head(${ota} ${tmp_app} ${ARGN})
    ameba_remove_file(${tmp_app})
endfunction()
