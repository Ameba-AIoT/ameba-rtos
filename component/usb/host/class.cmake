# Class-specific configuration

set(USBH_CLASS_DIR "${CMAKE_CURRENT_LIST_DIR}")

ameba_list_append(private_includes
    ${USBH_CLASS_DIR}/../common/core
    ${USBH_CLASS_DIR}/../common/class
    ${USBH_CLASS_DIR}/core
)

# Ring buffer shared by the classes that queue data between the ISR and a task, see device/class.cmake
if(CONFIG_USBH_HID OR CONFIG_USBH_UAC)
    ameba_list_append(private_sources
        ${c_CMPT_USB_DIR}/common/class/usb_ring_buf.c
    )
endif()

# Application layer interfaces of common/app, built with the classes, each by the Kconfig symbol of its name:
# usb_eth_adapter.c links the Ethernet-carrying classes with the network stack, usb_audio_adapter.c is the local
# audio of the UAC applications. usb_eth_itf.c is built by the network stack. The paths are spelled from
# c_CMPT_USB_DIR on both sides, so a DRD build that includes device and host class.cmake drops the duplicates
ameba_list_append(private_includes
    ${c_CMPT_USB_DIR}/common/app
)
ameba_list_append_if(CONFIG_USB_ETH_ADAPTER private_sources
    ${c_CMPT_USB_DIR}/common/app/usb_eth_adapter.c
)
ameba_list_append_if(CONFIG_USB_AUDIO_ADAPTER private_sources
    ${c_CMPT_USB_DIR}/common/app/usb_audio_adapter.c
)

# Helpers shared by the Ethernet-carrying CDC classes, and the Realtek dongle requests of ECM and NCM
if(CONFIG_USBH_CDC_ECM OR CONFIG_USBH_CDC_NCM OR CONFIG_USBH_RNDIS)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/common/cdc
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/common/cdc/usbh_cdc.c
    )
endif()
if(CONFIG_USBH_CDC_ECM OR CONFIG_USBH_CDC_NCM)
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/common/cdc/usbh_rtl815x.c
    )
endif()

if(CONFIG_USBH_CDC_ACM)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/cdc_acm
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/cdc_acm/usbh_cdc_acm.c
    )
endif()

if(CONFIG_USBH_CDC_ECM)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/cdc_ecm
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/cdc_ecm/usbh_cdc_ecm.c
    )
endif()


if(CONFIG_USBH_CDC_NCM)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/cdc_ncm
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/cdc_ncm/usbh_cdc_ncm.c
    )
endif()

if(CONFIG_USBH_RNDIS)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/rndis
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/rndis/usbh_rndis.c
    )
endif()

if(CONFIG_USBH_MSC)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/msc
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/msc/usbh_msc.c
        ${USBH_CLASS_DIR}/msc/usbh_msc_scsi.c
    )
    # FatFs disk I/O glue of the SDK VFS; a platform without it binds usbh_msc_read/write to its own disk layer
    ameba_list_append_if(CONFIG_VFS_USB_HOST private_sources
        ${USBH_CLASS_DIR}/msc/usbh_msc_disk.c
    )
endif()

if(CONFIG_USBH_UAC)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/uac
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/uac/usbh_uac.c
    )
endif()

if(CONFIG_USBH_UVC)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/uvc
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/uvc/usbh_uvc_class.c
        ${USBH_CLASS_DIR}/uvc/usbh_uvc.c
        ${USBH_CLASS_DIR}/uvc/usbh_uvc_parse.c
        ${USBH_CLASS_DIR}/uvc/usbh_uvc_stream.c
    )
endif()

if(CONFIG_USBH_VENDOR)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/vendor
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/vendor/usbh_vendor.c
    )
endif()

if(CONFIG_USBH_DFU)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/dfu
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/dfu/usbh_dfu.c
    )
endif()

if(CONFIG_USBH_HID)
    ameba_list_append(private_includes
        ${USBH_CLASS_DIR}/hid
    )
    ameba_list_append(private_sources
        ${USBH_CLASS_DIR}/hid/usbh_hid.c
    )
endif()
