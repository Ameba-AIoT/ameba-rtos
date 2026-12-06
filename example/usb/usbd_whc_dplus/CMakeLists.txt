ameba_internal_library(example_usbd_whc)

target_sources(
    ${CURRENT_LIB_NAME} PRIVATE

    example_usbd_whc_dplus.c
    app_example.c
)

target_include_directories(
    ${CURRENT_LIB_NAME} PRIVATE

    ${BASEDIR}/component/usb/common/core
    ${BASEDIR}/component/usb/common/class
    ${BASEDIR}/component/usb/device/core
    ${BASEDIR}/component/usb/device/whc_dplus

)

