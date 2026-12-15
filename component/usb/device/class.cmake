# Class-specific configuration

set(USBD_CLASS_DIR "${CMAKE_CURRENT_LIST_DIR}")

ameba_list_append(private_includes
    ${USBD_CLASS_DIR}/../common/core
    ${USBD_CLASS_DIR}/../common/class
    ${USBD_CLASS_DIR}/core
)

# Ring buffer shared by the classes that queue frames between the ISR and a task. The path is spelled from
# c_CMPT_USB_DIR on both sides, so a DRD build that includes device and host class.cmake drops the duplicate
if(CONFIG_USBD_CDC_ECM OR CONFIG_USBD_CDC_NCM OR CONFIG_USBD_RNDIS OR CONFIG_USBD_UAC OR CONFIG_USBD_UVC)
    ameba_list_append(private_sources
        ${c_CMPT_USB_DIR}/common/class/usb_ring_buf.c
    )
endif()

# Application layer interfaces of common/app, see host/class.cmake
ameba_list_append(private_includes
    ${c_CMPT_USB_DIR}/common/app
)
ameba_list_append_if(CONFIG_USB_ETH_ADAPTER private_sources
    ${c_CMPT_USB_DIR}/common/app/usb_eth_adapter.c
)
ameba_list_append_if(CONFIG_USB_AUDIO_ADAPTER private_sources
    ${c_CMPT_USB_DIR}/common/app/usb_audio_adapter.c
)

# Helpers shared by the Ethernet-carrying CDC classes
if(CONFIG_USBD_CDC_ECM OR CONFIG_USBD_CDC_NCM)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/common/cdc
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/common/cdc/usbd_cdc.c
    )
endif()

if(CONFIG_USBD_CDC_ACM)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/cdc_acm
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/cdc_acm/usbd_cdc_acm.c
    )
endif()

if(CONFIG_USBD_CDC_ECM)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/cdc_ecm
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/cdc_ecm/usbd_cdc_ecm.c
    )
endif()

if(CONFIG_USBD_CDC_NCM)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/cdc_ncm
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/cdc_ncm/usbd_cdc_ncm.c
    )
endif()

if(CONFIG_USBD_RNDIS)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/rndis
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/rndis/usbd_rndis.c
    )
endif()

ameba_list_append_if(CONFIG_USBD_COMPOSITE private_includes
    ${USBD_CLASS_DIR}/common/composite
)

if(CONFIG_USBD_HID)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/hid
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/hid/usbd_hid.c
    )
endif()

if(CONFIG_USBD_MSC)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/msc
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/msc/usbd_msc.c
        ${USBD_CLASS_DIR}/msc/usbd_msc_scsi.c
    )
endif()

if(CONFIG_USBD_WHC)
    if(CONFIG_AMEBADPLUS)
        ameba_list_append(private_includes
            ${USBD_CLASS_DIR}/whc_dplus
        )
        ameba_list_append(private_sources
            ${USBD_CLASS_DIR}/whc_dplus/usbd_whc.c
        )
    else()
        ameba_list_append(private_includes
            ${USBD_CLASS_DIR}/whc
        )
        ameba_list_append(private_sources
            ${USBD_CLASS_DIR}/whc/usbd_whc.c
            ${USBD_CLASS_DIR}/whc/usbd_whc_otp.c
        )
    endif()
endif()

if(CONFIG_USBD_UAC)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/uac
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/uac/usbd_uac_common.c
    )
    if(CONFIG_USBD_UAC1)
        ameba_list_append(private_sources
            ${USBD_CLASS_DIR}/uac/usbd_uac1.c
        )
    else()
        ameba_list_append(private_sources
            ${USBD_CLASS_DIR}/uac/usbd_uac2.c
        )
    endif()
endif()

if(CONFIG_USBD_VENDOR)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/vendor
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/vendor/usbd_vendor.c
    )
endif()

if(CONFIG_USBD_DFU)
    ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/dfu
    )
    ameba_list_append(private_sources
        ${USBD_CLASS_DIR}/dfu/usbd_dfu.c
    )
endif()

# Sub-function class drivers (CDC ACM, HID, MSC, UAC, etc.) are each enabled
# by their own CONFIG_USBD_xxx and linked independently.
ameba_list_append_if(CONFIG_USBD_COMPOSITE private_sources
    ${USBD_CLASS_DIR}/common/composite/usbd_composite.c
)

if(CONFIG_USBD_UVC)
ameba_list_append(private_includes
        ${USBD_CLASS_DIR}/uvc
    )
ameba_list_append(private_sources
	${USBD_CLASS_DIR}/uvc/usbd_uvc.c
	${USBD_CLASS_DIR}/uvc/usbd_uvc_descriptor.c
	${USBD_CLASS_DIR}/uvc/usbd_uvc_event.c
)
endif()
