##########################################################################################
## * This part defines public part of the component
## * Public part will be used as global build configures for all component

set(public_includes)                #public include directories, NOTE: relative path is OK
set(public_definitions)             #public definitions
set(public_libraries)               #public libraries(files), NOTE: linked with whole-archive options

#----------------------------------------#
# Component public part, user config begin

# You may use if-else condition to set or update predefined variable above
ameba_list_append(public_includes
    inc
)
# Component public part, user config end
#----------------------------------------#

#WARNING: Fixed section, DO NOT change!
ameba_global_include(${public_includes})
ameba_global_define(${public_definitions})
ameba_global_library(${public_libraries}) #default: whole-archived

##########################################################################################
## * This part defines private part of the component
## * Private part is used to build target of current component
## * NOTE: The build API guarantees the global build configures(mentioned above)
## *       applied to the target automatically. So if any configure was already added
## *       to public above, it's unnecessary to add again below.

#NOTE: User defined section, add your private build configures here
# You may use if-else condition to set these predefined variable
# They are only for ameba_add_internal_library/ameba_add_external_app_library/ameba_add_external_soc_library
set(private_sources)                 #private source files, NOTE: relative path is OK
set(private_includes)                #private include directories, NOTE: relative path is OK
set(private_definitions)             #private definitions
set(private_compile_options)         #private compile_options

#------------------------------#
# Component private part, user config begin

# This library replaces fwlib/ram_km4tz/ameba_nor_flash.c, providing the same four
# flash_nor_* entry points. ameba_flashclk.c keeps SPIC clock / handshake /
# calibration and is built either way.
ameba_list_append(private_sources
    src/nor_flash_boot.c
    src/nor_flash_dev.c
    src/nor_flash_hpm.c
    src/nor_flash_lock.c
    src/nor_flash_probe.c
    src/nor_flash_sr.c
    src/nor_flash_strategy.c
)

# The fallback device used when no ID matches. NOT a table file - it defines a
# named symbol instead, so it cannot shadow a real entry. Removing it would leave
# nor_flash_match() with an unresolved reference, which is intended: the driver
# has no meaningful behaviour for an unidentified part without it.
ameba_list_append(private_sources
    src/vendor/nor_flash_generic.c
)

# Per-vendor device tables. Each file drops its entries into the
# .nor.flash.table.data section; dropping a file here simply removes its
# devices from the match table. Selected by CONFIG_NOR_FLASH_VENDOR_*, see Kconfig.
set(nor_flash_vendor_sources)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_BOYA nor_flash_vendor_sources src/vendor/nor_flash_boya.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_ESMT nor_flash_vendor_sources src/vendor/nor_flash_esmt.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_GD nor_flash_vendor_sources src/vendor/nor_flash_gd.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_HUAHONG nor_flash_vendor_sources src/vendor/nor_flash_huahong.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_ISSI nor_flash_vendor_sources src/vendor/nor_flash_issi.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_MISC nor_flash_vendor_sources src/vendor/nor_flash_misc.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_MXIC nor_flash_vendor_sources src/vendor/nor_flash_mxic.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_PUYA nor_flash_vendor_sources src/vendor/nor_flash_puya.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_TSINGTENG nor_flash_vendor_sources src/vendor/nor_flash_tsingteng.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_WINBOND nor_flash_vendor_sources src/vendor/nor_flash_winbond.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_XMC nor_flash_vendor_sources src/vendor/nor_flash_xmc.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_XTX nor_flash_vendor_sources src/vendor/nor_flash_xtx.c)
ameba_list_append_if(CONFIG_NOR_FLASH_VENDOR_ZBIT nor_flash_vendor_sources src/vendor/nor_flash_zbit.c)
ameba_list_append(private_sources ${nor_flash_vendor_sources})

# image2 gets the Security Register OTP API (nor_flash_otp.h), which works on the
# boot flash through xip_flash, so it needs the status-register helpers.
# set() REPLACES the boot list above on purpose. A source added there is not in
# image2; add it here too if image2 code starts to reference it.
if(${c_CURRENT_IMAGE_TYPE} STREQUAL "image2")
    set(private_sources
        src/nor_flash_dev.c
        src/nor_flash_otp.c
        src/nor_flash_sr.c
    )

    # A second flash, and the flash AVL test that reprograms the boot flash from
    # image2, run the same identification and set up code as the bootloader, so
    # image2 needs the probe and the device tables too. Nothing is added otherwise.
    if(CONFIG_SECOND_FLASH_NOR OR CONFIG_FLASH_AVL)
        ameba_list_append(private_sources
            src/nor_flash_boot.c
            src/nor_flash_hpm.c
            src/nor_flash_lock.c
            src/nor_flash_probe.c
            src/nor_flash_strategy.c
            src/vendor/nor_flash_generic.c
            ${nor_flash_vendor_sources}
        )
    endif()

    ameba_list_append_if(CONFIG_SECOND_FLASH_NOR private_sources
        src/nor_flash_data_dev.c
    )
endif()

# Component private part, user config end
#------------------------------#

#WARNING: Select right API based on your component's release/not-release/standalone

###NOTE: For open-source component, always build from source
ameba_add_internal_library(nor_flash
    p_SOURCES
        ${private_sources}
    p_INCLUDES
        ${private_includes}
    p_DEFINITIONS
        ${private_definitions}
    p_COMPILE_OPTIONS
        ${private_compile_options}
)

##########################################################################################
