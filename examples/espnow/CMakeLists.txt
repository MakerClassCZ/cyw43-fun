# Only pico-sdk with its Wi-Fi firmware, nothing of this library
add_executable(espnow main.c espnow.c)
target_link_libraries(espnow pico_stdlib pico_cyw43_arch_lwip_threadsafe_background pico_rand)
target_include_directories(espnow PRIVATE ${CMAKE_CURRENT_LIST_DIR})
# The driver throws away the events that carry the messages: espnow.c looks at them first
target_link_options(espnow PRIVATE -Wl,--wrap=cyw43_cb_process_async_event)
pico_enable_stdio_usb(espnow 1)
pico_enable_stdio_uart(espnow 0)
pico_add_extra_outputs(espnow)
