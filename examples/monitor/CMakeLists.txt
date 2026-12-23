cyw_add_program(mon SOURCES mon.c HEADERS mon_cmd.h RADIO)
add_executable(monitor main.c ${CYW_GUARD_SRC})
target_link_libraries(monitor cyw_host mon hardware_watchdog hardware_exception)
pico_enable_stdio_usb(monitor 1)
pico_enable_stdio_uart(monitor 0)                          # or every byte also waits for 115200 baud
pico_add_extra_outputs(monitor)
