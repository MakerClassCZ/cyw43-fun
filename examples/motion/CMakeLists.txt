# After examples/picopad: its beacons.c finds the networks
cyw_add_program(csi SOURCES csi.c HEADERS csi_types.h INCLUDES ${CYW_ROOT}/modules/wifi_mac RADIO OPTIONS -O3)
add_executable(motion main.c motion.c ${CYW_GUARD_SRC})
target_link_libraries(motion cyw_host csi beacons pico_unique_id hardware_watchdog hardware_exception)
pico_enable_stdio_usb(motion 1)
pico_enable_stdio_uart(motion 0)
pico_add_extra_outputs(motion)
