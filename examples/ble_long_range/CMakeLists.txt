cyw_add_program(ble_long_range SOURCES radio.c ${CYW_ROOT}/modules/gfsk1m/gfsk1m.c HEADERS types.h
  INCLUDES ${CYW_ROOT}/modules/gfsk1m RADIO OPTIONS -O3)
add_executable(ble_long_range_usb main.c ${CYW_GUARD_SRC})
target_link_libraries(ble_long_range_usb cyw_host ble_long_range hardware_watchdog hardware_exception)
pico_enable_stdio_usb(ble_long_range_usb 1)
pico_enable_stdio_uart(ble_long_range_usb 0)
pico_add_extra_outputs(ble_long_range_usb)
