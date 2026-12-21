# USB runs on the core Kconfig gives the stack to (USB_OTG_EN is selected only if WHC_HOST || WHC_NONE) and on the
# WHC USB device core (USB_HAL_LIB); no other core builds the USB libraries.
if(NOT (CONFIG_WHC_HOST OR CONFIG_WHC_NONE OR CONFIG_USB_HAL_LIB))
    return()
endif()

ameba_add_subdirectory(device)
ameba_add_subdirectory_if_exist(host)

if (NOT CONFIG_SUPPORT_USB_DEVICE_ONLY)
    include(drd_lib.cmake)
endif()

if(CONFIG_USB_DRD_EN)
    include(drd_class.cmake)
endif()
