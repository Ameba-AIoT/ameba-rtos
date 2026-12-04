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
    ${CMAKE_CURRENT_SOURCE_DIR}/include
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

if (NOT CONFIG_OTA_ENABLED)
    return()
endif()

ameba_list_append(private_includes
    ${c_CMPT_WIFI_DIR}/api
    ${c_CMPT_WIFI_DIR}/common
)
ameba_list_append(private_sources
    ota_core.c
    ota_storage.c
    transport/ota_transport.c
    transport/ota_http.c
    transport/ota_https.c
    transport/ota_vfs.c
)

# OTA_USB transport: the FIFO depths in ota_usb.c are per-SoC, and SoCs without a branch would end
# up with a zero-depth config, so USB DFU OTA is limited to AmebaPro3.
if(CONFIG_USBD_DFU_MENU AND CONFIG_USBD_DFU AND CONFIG_AMEBAPRO3)
    ameba_list_append(private_sources
        transport/ota_usb.c
    )
    ameba_list_append(private_includes
        ${c_CMPT_USB_DIR}/common/core
        ${c_CMPT_USB_DIR}/common/class
        ${c_CMPT_USB_DIR}/device/core
        ${c_CMPT_USB_DIR}/device/dfu
    )
    ameba_list_append(private_definitions
        OTA_USB_TRANSPORT
    )
endif()
# Component private part, user config end
#------------------------------#

#WARNING: Select right API based on your component's release/not-release/standalone

###NOTE: For open-source component, always build from source
ameba_add_internal_library(ota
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
