ameba_internal_library(example_usbd_rndis)

target_sources(
    ${CURRENT_LIB_NAME} PRIVATE

    example_usbd_rndis.c
    app_example.c
)

target_include_directories(
    ${CURRENT_LIB_NAME} PRIVATE

    ${BASEDIR}/component/usb/common/core
    ${BASEDIR}/component/usb/common/class
    ${BASEDIR}/component/usb/common/app
    ${BASEDIR}/component/usb/device/core
    ${BASEDIR}/component/usb/device/common/cdc
    ${BASEDIR}/component/usb/device/rndis
)
