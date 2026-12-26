include(${CYW_ROOT}/modules/ieee802154/ieee802154.cmake)
add_executable(ieee802154 main.c ${CYW_GUARD_SRC})
target_link_libraries(ieee802154 cyw_host cyw_154 hardware_watchdog hardware_exception)
pico_enable_stdio_usb(ieee802154 1)
# Nothing is connected to its input, and that puts a wrong character before the first command
pico_enable_stdio_uart(ieee802154 0)
pico_add_extra_outputs(ieee802154)
