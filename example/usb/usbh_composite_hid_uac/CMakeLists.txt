ameba_internal_library(example_usbh_composite_hid_uac)

target_sources(
    ${CURRENT_LIB_NAME} PRIVATE

    example_usbh_composite_hid_uac.c
    app_example.c
)

target_include_directories(
    ${CURRENT_LIB_NAME} PRIVATE

    ${BASEDIR}/component/usb/common/core
    ${BASEDIR}/component/usb/common/class
    ${BASEDIR}/component/usb/common/app
    ${BASEDIR}/component/usb/host/core
    ${BASEDIR}/component/usb/host/uac
    ${BASEDIR}/component/usb/host/hid

    ${BASEDIR}/component/audio/interfaces
    ${BASEDIR}/component/audio/base/osal/osal_c/interfaces
)