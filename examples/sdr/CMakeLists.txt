cyw_add_program(tuner SOURCES tuner.c HEADERS block.h RADIO OPTIONS -O3)
add_executable(sdr main.c stream.c ${CYW_GUARD_SRC})
target_compile_options(sdr PRIVATE -O3)
# The receive buffer has to be larger than one transfer (EP), or the board gets nothing from the PC
target_compile_definitions(sdr PRIVATE CFG_TUD_CDC_TX_BUFSIZE=8192 CFG_TUD_CDC_RX_BUFSIZE=2048 CFG_TUD_CDC_EP_BUFSIZE=1024)
target_link_libraries(sdr cyw_host tuner pico_multicore hardware_watchdog hardware_exception)
pico_enable_stdio_usb(sdr 1)
pico_enable_stdio_uart(sdr 0)
pico_add_extra_outputs(sdr)
