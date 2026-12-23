cyw_add_program(survey SOURCES survey.c RADIO)
add_executable(bluetooth main.c ${CYW_GUARD_SRC})
target_include_directories(bluetooth PRIVATE ${CMAKE_CURRENT_LIST_DIR})        # btstack_config.h
pico_btstack_make_gatt_header(bluetooth PRIVATE ${CMAKE_CURRENT_LIST_DIR}/profile.gatt)
target_link_libraries(bluetooth cyw_btstack pico_btstack_ble pico_btstack_classic pico_async_context_poll survey hardware_watchdog hardware_exception)
pico_enable_stdio_usb(bluetooth 1)
pico_add_extra_outputs(bluetooth)
