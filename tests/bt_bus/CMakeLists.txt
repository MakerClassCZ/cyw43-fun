add_executable(bt_bus main.c ${CYW_GUARD_SRC})
target_link_libraries(bt_bus cyw_bluetooth hardware_watchdog hardware_exception)
pico_enable_stdio_usb(bt_bus 1)
pico_add_extra_outputs(bt_bus)
