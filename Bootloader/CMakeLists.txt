add_executable(cfox68-bootloader
    boot_main.c
    usb_dfu_device.c
    dfu_flash.c
    ../User/bsp/usb_dfu.c
    ../startup_stm32f446xx.s
    ../Core/Src/system_stm32f4xx.c
    ../Core/Src/syscalls.c
    ../USB_DEVICE/Target/usbd_conf.c
)

set(hal "${CMAKE_CURRENT_SOURCE_DIR}/../Drivers/STM32F4xx_HAL_Driver")
set(usb_device "${CMAKE_CURRENT_SOURCE_DIR}/../Middlewares/ST/STM32_USB_Device_Library")
target_sources(cfox68-bootloader PRIVATE
    ${hal}/Src/stm32f4xx_hal.c
    ${hal}/Src/stm32f4xx_hal_cortex.c
    ${hal}/Src/stm32f4xx_hal_flash.c
    ${hal}/Src/stm32f4xx_hal_flash_ex.c
    ${hal}/Src/stm32f4xx_hal_gpio.c
    ${hal}/Src/stm32f4xx_hal_pcd.c
    ${hal}/Src/stm32f4xx_hal_pcd_ex.c
    ${hal}/Src/stm32f4xx_hal_rcc.c
    ${hal}/Src/stm32f4xx_hal_rcc_ex.c
    ${hal}/Src/stm32f4xx_ll_usb.c
    ${usb_device}/Core/Src/usbd_core.c
    ${usb_device}/Core/Src/usbd_ctlreq.c
    ${usb_device}/Core/Src/usbd_ioreq.c
)
target_include_directories(cfox68-bootloader PRIVATE
    ../User
    ../Core/Inc
    ../Drivers/CMSIS/Include
    ../Drivers/CMSIS/Device/ST/STM32F4xx/Include
    ../USB_DEVICE/Target
    ${hal}/Inc
    ${hal}/Inc/Legacy
    ${usb_device}/Core/Inc
    ${usb_device}/Class/HID/Inc
)
target_compile_definitions(cfox68-bootloader PRIVATE USE_HAL_DRIVER STM32F446xx)
# Bootloader 固定占用头两个扇区，Debug 构建也需要控制体积。
target_compile_options(cfox68-bootloader PRIVATE $<$<COMPILE_LANGUAGE:C>:-Os>)
target_link_options(cfox68-bootloader PRIVATE
    "LINKER:--defsym,__bootloader__=1"
    "LINKER:-T,${firmware_linker_script}"
    "LINKER:-Map,cfox68-bootloader.map"
)
set_property(TARGET cfox68-bootloader APPEND PROPERTY LINK_DEPENDS "${firmware_linker_script}")
set_target_properties(cfox68-bootloader PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
