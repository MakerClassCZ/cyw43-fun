cyw_add_program(microbit SOURCES radio.c ${CYW_ROOT}/modules/gfsk1m/gfsk1m.c HEADERS types.h
  INCLUDES ${CYW_ROOT}/modules/gfsk1m RADIO OPTIONS -O3)
add_executable(microbit_usb main.c ${CYW_GUARD_SRC})
target_link_libraries(microbit_usb cyw_host microbit hardware_watchdog hardware_exception)
pico_enable_stdio_usb(microbit_usb 1)
pico_enable_stdio_uart(microbit_usb 0)
pico_add_extra_outputs(microbit_usb)
