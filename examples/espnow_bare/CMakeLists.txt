cyw_add_program(wlan SOURCES wlan.c HEADERS frame.h INCLUDES ${CYW_ROOT}/modules/wifi_mac RADIO OPTIONS -O3)
add_executable(espnow_bare main.c espnow.c ${CYW_GUARD_SRC})
target_link_libraries(espnow_bare cyw_host wlan pico_unique_id pico_rand hardware_watchdog hardware_exception)
target_include_directories(espnow_bare PRIVATE ../espnow)  # espnow.h is the same
pico_enable_stdio_usb(espnow_bare 1)
pico_enable_stdio_uart(espnow_bare 0)
pico_add_extra_outputs(espnow_bare)
