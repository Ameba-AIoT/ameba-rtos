##########################################################################################
## * This part defines public part of the component
## * Public part will be used as global build configures for all component

set(public_includes)                #public include directories, NOTE: relative path is OK
set(public_definitions)             #public definitions
set(public_libraries)               #public libraries(files), NOTE: linked with whole-archive options

#----------------------------------------#
# Component public part, user config begin

# You may use if-else condition to set or update predefined variable above
set(release_target_name)
set(release_sources)
if(CONFIG_WLAN AND CONFIG_WHC_HOST AND CONFIG_WHC_INTF_IPC)
    set(release_target_name whc_ap)
    ameba_list_append(public_libraries
        ${c_SDK_LIB_APPLICATION_DIR}/lib_${release_target_name}.a
    )
endif()

ameba_list_append(public_includes
    ${CMAKE_CURRENT_SOURCE_DIR}
    whc_common
    whc_common/ipc
    whc_dev
    whc_host_rtos
    whc_dev/spi
    whc_dev/spdio
    whc_dev/usb
    whc_dev/ipc
    whc_host_rtos/spi
    whc_host_rtos/ipc
)
# Component public part, user config end
#----------------------------------------#

#WARNING: Fixed section, DO NOT change!
ameba_global_include(${public_includes})
ameba_global_define(${public_defines})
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
set(target_name)

if(CONFIG_WHC_DEV AND NOT CONFIG_WHC_INTF_IPC)
    ameba_list_append(private_sources
        whc_dev/whc_dev_init.c
        whc_dev/whc_dev_msg_queue.c
        whc_dev/whc_dev_trx.c
        whc_dev/whc_dev_api.c
        whc_dev/whc_dev_powersave.c
    )

    if(CONFIG_WAR_OFFLOAD)
        ameba_list_append(private_sources
            whc_dev/whc_dev_protocal_offload.c
        )
    endif()

    if(CONFIG_WHC_DEV_TCPIP_KEEPALIVE)
        ameba_list_append(private_sources
            whc_dev/whc_dev_tcpip.c
        )
    endif()

    if(CONFIG_WHC_WIFI_API_PATH)
        ameba_list_append(private_sources
            whc_dev/whc_dev_api_path.c
        )
    endif()

    if(CONFIG_WHC_CMD_PATH)
        ameba_list_append(private_sources
            whc_dev/whc_dev_app.c
            whc_dev/whc_dev_ota.c
        )
        if(CONFIG_RTW_CLI AND CONFIG_WPA_LITE)
            ameba_list_append(private_sources
                whc_dev/whc_dev_rtw_cli/whc_dev_rtw_cli_cmd_parse.c
                whc_dev/whc_dev_rtw_cli/whc_dev_rtw_cli_common.c
                whc_dev/whc_dev_rtw_cli/wpa_lite_intf/whc_wpa_lite_app.c
            )
        elseif(CONFIG_RTW_CLI AND CONFIG_WPA_STD)
            ameba_list_append(private_sources
                whc_dev/whc_dev_rtw_cli/whc_dev_rtw_cli_cmd_parse.c
                whc_dev/whc_dev_rtw_cli/whc_dev_rtw_cli_common.c
                whc_dev/whc_dev_rtw_cli/wpas_std_intf/whc_wpas_std_app.c
            )
        endif()

    endif()
endif()


if(CONFIG_WHC_HOST AND NOT CONFIG_WHC_INTF_IPC)
    ameba_list_append(private_sources
        whc_host_rtos/whc_host_common.c
    )

    if(CONFIG_WHC_CMD_PATH)
        ameba_list_append(private_sources
        whc_host_rtos/whc_host_app.c
        )
    endif()

    if(CONFIG_WHC_WIFI_API_PATH)
        ameba_list_append(private_sources
            whc_host_rtos/whc_host_api.c
            whc_host_rtos/whc_host_api_basic.c
            whc_host_rtos/whc_host_api_ext.c
            whc_host_rtos/whc_host_regd.c
        )
    endif()
endif()

if(CONFIG_WHC_DEV)
    if(CONFIG_WHC_INTF_SPI)
        ameba_list_append(private_sources
            whc_dev/spi/whc_spi_dev.c
        )
        set(target_name wifi_whc_spi_dev)
    elseif(CONFIG_WHC_INTF_SPDIO)
        ameba_list_append(private_sources
            whc_dev/spdio/whc_spdio_dev.c
        )
        set(target_name wifi_whc_spdio_dev)
    elseif(CONFIG_WHC_INTF_USB)
        ameba_list_append(private_sources
            whc_dev/usb/whc_usb_dev.c
        )
        if(CONFIG_WHC_ETH)
            ameba_list_append(private_sources
                whc_dev/whc_dev_eth.c
                whc_dev/usb/whc_dev_eth_usb.c
            )
        endif()
        set(target_name wifi_whc_usb_dev)
    elseif(CONFIG_WHC_INTF_UART)
        ameba_list_append(private_sources
            whc_dev/uart/whc_uart_dev.c
        )
        set(target_name wifi_whc_spdio_dev)
    endif()
elseif(CONFIG_WHC_HOST)
    if(CONFIG_WHC_INTF_SPI)
        ameba_list_append(private_sources
            whc_host_rtos/whc_host_init.c
            whc_host_rtos/spi/whc_spi_host.c
            whc_host_rtos/spi/whc_spi_host_trx.c
        )

        set(target_name wifi_whc_spi_host)
    elseif(CONFIG_WHC_INTF_SPDIO)
        ameba_list_append(private_sources
            whc_host_rtos/whc_host_init.c
            whc_host_rtos/sdio/rtw_sdio_drvio.c
            whc_host_rtos/sdio/whc_sdio_host.c
            whc_host_rtos/sdio/whc_sdio_host_trx.c
            whc_host_rtos/sdio/whc_sdio_init.c
        )
        set(target_name wifi_whc_sdio_host)
    elseif(CONFIG_WHC_INTF_UART)
        ameba_list_append(private_sources
            whc_host_rtos/whc_host_init.c
            whc_host_rtos/uart/whc_uart_host.c
            whc_host_rtos/uart/whc_uart_host_trx.c
        )

        set(target_name wifi_whc_spi_host)
    elseif(CONFIG_WHC_INTF_GSPI)
        # GSPI as the WHC host HW INTERFACE has no WHC host transport yet. Keep this branch so that the choice does not
        # fall into the IPC branch below, and fail with a clear reason instead.
        message(FATAL_ERROR "WHC_INTF_GSPI is not usable yet: the WHC host transport over GSPI (whc_host_send etc.) "
                            "is not implemented. Use WHC_IPC for the GSPI examples and pytest.")
    else()
        ameba_list_append(private_sources
            whc_host_rtos/ipc/whc_ipc_host.c
            whc_host_rtos/ipc/whc_ipc_host_trx.c
            whc_host_rtos/ipc/whc_ipc_host_api.c
            whc_host_rtos/ipc/whc_ipc_host_api_basic.c
            whc_host_rtos/ipc/whc_ipc_host_api_ext.c
            whc_host_rtos/ipc/whc_ipc_host_msg_queue.c
            whc_host_rtos/whc_host_regd.c
        )
        ameba_list_append(release_sources
            whc_host_rtos/ipc/whc_ipc_host_rom_to_flash.c
        )
        if(CONFIG_WIFI_NAN_HOST_APP)
            ameba_list_append(private_sources
                whc_host_rtos/ipc/whc_ipc_host_nan.c
            )
            ameba_list_append(private_definitions
                CONFIG_WIFI_NAN_HOST_APP
            )
        endif()
        if(CONFIG_PLATFORM_ZEPHYR)
            ameba_list_append(private_sources
                whc_host_rtos/ipc/whc_ipc_host_zephyr.c
            )
        endif()
        set(target_name wifi_whc_ipc_host)
    endif()
endif()


ameba_list_append(private_includes
    ${c_CMPT_WIFI_DIR}/common
    ${c_CMPT_WIFI_DIR}/driver
    ${c_CMPT_WIFI_DIR}/driver/halmac
    ${c_CMPT_WIFI_DIR}/driver/halcommon
    ${c_CMPT_WIFI_DIR}/driver/halbtc
    ${c_CMPT_WIFI_DIR}/driver/phl
    ${c_CMPT_BLUETOOTH_DIR}/driver/bt_inic
    ${c_CMPT_WIFI_DIR}/wpa_supplicant/wpa_supplicant
)

if(CONFIG_AMEBALITE)
    ameba_list_append(private_includes
        ${c_CMPT_WIFI_DIR}/driver/phy_g6/bb
        ${c_CMPT_WIFI_DIR}/driver/phy_g6/rf
        ${c_CMPT_WIFI_DIR}/driver/rtl8720e
        ${c_CMPT_WIFI_DIR}/driver/rtl8720e_rom
        ${c_CMPT_WIFI_DIR}/wifi_fw/amebalite/include
    )
elseif(CONFIG_AMEBADPLUS)
    ameba_list_append(private_includes
        ${c_CMPT_WIFI_DIR}/driver/phydm
        ${c_CMPT_WIFI_DIR}/driver/rtl8721da
        ${c_CMPT_WIFI_DIR}/driver/rtl8721da_rom
        ${c_CMPT_WIFI_DIR}/wifi_fw/amebadplus/include
    )
elseif(CONFIG_AMEBASMART)
    ameba_list_append(private_includes
        ${c_CMPT_WIFI_DIR}/driver/phy_g6
        ${c_CMPT_WIFI_DIR}/driver/phy_g6/bb
        ${c_CMPT_WIFI_DIR}/driver/phy_g6/rf
        ${c_CMPT_WIFI_DIR}/driver/rtl8730e
        ${c_CMPT_WIFI_DIR}/driver/rtl8730e_rom
        ${c_CMPT_WIFI_DIR}/wifi_fw/amebasmart/include
    )
endif()

if(CONFIG_WHC_INTF_USB)
    ameba_list_append(private_includes
        ${c_CMPT_USB_DIR}/common/core
        ${c_CMPT_USB_DIR}/common/class
        ${c_CMPT_USB_DIR}/device/core
    )
    if(CONFIG_AMEBADPLUS)
        ameba_list_append(private_includes ${c_CMPT_USB_DIR}/device/whc_dplus)
    elseif(CONFIG_AMEBAGREEN2 OR CONFIG_RLE1509)
        ameba_list_append(private_includes ${c_CMPT_USB_DIR}/device/whc)
    endif()
endif()


if(CONFIG_WHC_DEV AND NOT CONFIG_WHC_INTF_IPC)
    if(CONFIG_WHC_CMD_PATH)
        if(CONFIG_RTW_CLI)
            ameba_list_append(private_includes ${c_CMPT_WIFI_DIR}/whc/whc_dev/whc_dev_rtw_cli)

            if(CONFIG_WPA_LITE)
                ameba_list_append(private_includes ${c_CMPT_WIFI_DIR}/whc/whc_dev/whc_dev_rtw_cli/wpa_lite_intf)
            elseif(CONFIG_WPA_STD)
                ameba_list_append(private_includes ${c_CMPT_WIFI_DIR}/whc/whc_dev/whc_dev_rtw_cli/wpas_std_intf)
            endif()

        endif()
    endif()
endif()

# Component private part, user config end
#------------------------------#

#WARNING: Select right API based on your component's release/not-release/standalone
if(private_sources)
    if(CONFIG_PLATFORM_ZEPHYR)
        ameba_add_external_app_library(${target_name}
            p_SOURCES
            ${private_sources}
            p_INCLUDES
                ${private_includes}
            p_DEFINITIONS
                ${private_definitions}
            p_COMPILE_OPTIONS
                ${private_compile_options}
        )
        ameba_global_library(${c_SDK_LIB_APPLICATION_DIR}/lib_${target_name}.a)
    else()
    ###NOTE: For open-source component, always build from source
        ameba_add_internal_library(${target_name}
            p_SOURCES
            ${private_sources}
            p_INCLUDES
                ${private_includes}
            p_DEFINITIONS
                ${private_definitions}
            p_COMPILE_OPTIONS
                ${private_compile_options}
        )
    endif()

endif()

if(release_sources)
    ameba_add_external_app_library(${release_target_name}
        p_SOURCES
            ${release_sources}
        p_INCLUDES
            ${private_includes}
        p_DEFINITIONS
            ${private_definitions}
        p_COMPILE_OPTIONS
            ${private_compile_options}
    )
endif()
##########################################################################################
