cyw_add_program(wmac SOURCES wmac.c HEADERS frame.h INCLUDES ${CYW_ROOT}/modules/wifi_mac RADIO OPTIONS -O3)
add_executable(wifi_bare main.c wifi.c wpa.c ${CYW_GUARD_SRC})
target_include_directories(wifi_bare PRIVATE .)  # lwipopts.h, mbedtls_config.h
target_link_libraries(wifi_bare cyw_host wmac pico_unique_id pico_rand pico_mbedtls_crypto
  pico_mbedtls_headers pico_lwip pico_lwip_arch hardware_watchdog hardware_exception)
pico_enable_stdio_usb(wifi_bare 1)
pico_enable_stdio_uart(wifi_bare 0)
pico_add_extra_outputs(wifi_bare)
