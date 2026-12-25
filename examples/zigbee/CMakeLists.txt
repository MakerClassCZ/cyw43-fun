# Only built with -DAVR_ZIGBEE_PATH=/path/to/avr-zigbee
set(stack ${CMAKE_CURRENT_BINARY_DIR}/avr-zigbee)
file(COPY ${AVR_ZIGBEE_PATH}/src/zigbee/ DESTINATION ${stack})

# Two changes in the copy: a device may listen all the time, and commands go to the application
function(change name from to)
  file(READ ${stack}/${name} text)
  string(FIND "${text}" "${from}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "${name} of avr-zigbee is not as expected, use commit c447804")
  endif()
  string(REPLACE "${from}" "${to}" text "${text}")
  file(WRITE ${stack}/${name} "${text}")
endfunction()
change(zb_stack.h "#define ZB_CAPABILITY          ZB_CAP_ALLOC_ADDR "
  "#define ZB_CAPABILITY (ZB_CAP_ALLOC_ADDR | ZB_CAP_RX_ON_IDLE | ZB_CAP_MAINS) ")
change(zb_zcl.h "} zb_device_t;"
  "    uint8_t (*on_command)(uint16_t cluster, uint8_t cmd, const uint8_t *data, uint8_t len);\n} zb_device_t;")
change(zb_zcl.c "    return ZCL_UNSUP_CLUSTER_CMD;\n}"
  "    return dev->on_command(ind->cluster, cmd, p, n);\n}")
file(GLOB stack_sources ${stack}/*.c)

cyw_add_program(zigbee_radio SOURCES ../ieee802154/radio.c HEADERS ../ieee802154/frame.h RADIO OPTIONS -O3)
add_executable(zigbee main.c port.c ${stack_sources} ${CYW_GUARD_SRC})
target_include_directories(zigbee PRIVATE ${stack})
target_link_libraries(zigbee cyw_host zigbee_radio hardware_flash pico_rand pico_unique_id hardware_watchdog hardware_exception)
pico_enable_stdio_usb(zigbee 1)
# Nothing is connected to its input, and that puts a wrong character before the first command
pico_enable_stdio_uart(zigbee 0)
pico_add_extra_outputs(zigbee)
