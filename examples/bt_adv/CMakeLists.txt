add_executable(bt_adv main.c ${CYW_GUARD_SRC})
target_link_libraries(bt_adv cyw_bluetooth hardware_watchdog hardware_exception)
pico_enable_stdio_usb(bt_adv 1)
pico_add_extra_outputs(bt_adv)
