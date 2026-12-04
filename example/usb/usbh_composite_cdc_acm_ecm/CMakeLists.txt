ameba_internal_library(example_usbh_composite_cdc_acm_ecm)

target_sources(
    ${CURRENT_LIB_NAME} PRIVATE

    example_usbh_composite_cdc_acm_ecm.c
    app_example.c
)

target_include_directories(
    ${CURRENT_LIB_NAME} PRIVATE

    ${BASEDIR}/component/usb/common/core
    ${BASEDIR}/component/usb/common/class
    ${BASEDIR}/component/usb/common/app
    ${BASEDIR}/component/usb/host/core
    ${BASEDIR}/component/usb/host/common/cdc
    ${BASEDIR}/component/usb/host/cdc_acm
    ${BASEDIR}/component/usb/host/cdc_ecm
)

