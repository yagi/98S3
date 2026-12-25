# TinyUSB 0.21.0 (github.com/espressif/tinyusb 8d265ad1), the device stack only: src/ is unmodified.
# Kept in the tree so that the build needs no access to the ESP Component Registry.
idf_component_register(
    SRCS src/tusb.c src/common/tusb_fifo.c src/device/usbd.c
         src/class/cdc/cdc_device.c src/class/msc/msc_device.c
         src/portable/synopsys/dwc2/dcd_dwc2.c src/portable/synopsys/dwc2/dwc2_common.c
    INCLUDE_DIRS src
    REQUIRES freertos soc hal esp_hw_support esp_system
)
target_compile_definitions(${COMPONENT_LIB} PUBLIC CFG_TUSB_MCU=OPT_MCU_ESP32S3)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
