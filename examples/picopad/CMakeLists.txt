# The screen for SDR programs uses the receiver of examples/sdr
include(${CYW_ROOT}/modules/ieee802154/ieee802154.cmake)
include(${CYW_ROOT}/modules/stream/stream.cmake)
cyw_add_program(sweep SOURCES chip/sweep.c HEADERS chip/sweep_types.h RADIO)
cyw_add_program(beacons SOURCES chip/beacons.c HEADERS chip/beacons_types.h RADIO)
cyw_add_program(adverts SOURCES chip/adverts.c HEADERS chip/adverts_types.h RADIO)
cyw_add_program(burst SOURCES chip/burst.c HEADERS chip/burst_types.h RADIO OPTIONS -O3)
add_executable(picopad main.c lcd.c spectrum.c networks.c bluetooth.c mesh.c sdr.c browser.c
  ../sdr/stream.c ${CYW_GUARD_SRC})
target_include_directories(picopad PRIVATE ${CMAKE_CURRENT_LIST_DIR})
set_source_files_properties(../sdr/stream.c PROPERTIES COMPILE_OPTIONS -O3)
# Fewer packets than examples/sdr, the picture needs memory too. The receive buffer has to be larger
# than one transfer (EP), or the board gets nothing from the PC
target_compile_definitions(picopad PRIVATE SDR_PACKETS=80 CFG_TUD_CDC_TX_BUFSIZE=8192
  CFG_TUD_CDC_RX_BUFSIZE=2048 CFG_TUD_CDC_EP_BUFSIZE=1024)
target_link_libraries(picopad cyw_host sweep beacons adverts burst cyw_154 cyw_stream pico_multicore
  hardware_dma hardware_spi hardware_watchdog hardware_exception)
pico_enable_stdio_usb(picopad 1)
pico_enable_stdio_uart(picopad 0)
pico_add_extra_outputs(picopad)
