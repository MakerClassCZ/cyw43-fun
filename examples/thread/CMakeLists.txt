# Only built with -DOPENTHREAD_PATH=/path/to/openthread
foreach(option OT_PLATFORM=external OT_THREAD_VERSION=1.1 OT_FTD=OFF OT_MTD=ON OT_RCP=OFF OT_APP_CLI=OFF OT_APP_NCP=OFF
        OT_APP_RCP=OFF OT_BUILD_EXECUTABLES=OFF OT_PING_SENDER=ON OT_SLAAC=ON OT_COMPILE_WARNING_AS_ERROR=OFF BUILD_TESTING=OFF
        OT_PLATFORM_CONFIG=${CMAKE_CURRENT_LIST_DIR}/ot_config.h)
  string(REPLACE "=" ";" option ${option})
  list(GET option 0 name)
  list(GET option 1 value)
  set(${name} ${value} CACHE STRING "" FORCE)
endforeach()
add_compile_options(-ffunction-sections -fdata-sections)
add_subdirectory(${OPENTHREAD_PATH} openthread EXCLUDE_FROM_ALL)

cyw_add_program(thread_radio SOURCES ../ieee802154/radio.c HEADERS ../ieee802154/frame.h RADIO OPTIONS -O3)
add_executable(thread main.c ${OPENTHREAD_PATH}/examples/platforms/utils/settings_ram.c ${CYW_GUARD_SRC})
target_include_directories(thread PRIVATE ${OPENTHREAD_PATH}/examples/platforms/utils ${OPENTHREAD_PATH}/src/core)
target_compile_definitions(thread PRIVATE OPENTHREAD_SETTINGS_RAM=1)
target_link_libraries(thread ot-config cyw_host thread_radio pico_rand pico_unique_id hardware_watchdog hardware_exception
  openthread-cli-mtd openthread-mtd openthread-cli-mtd)
pico_enable_stdio_usb(thread 1)
# Nothing is connected to its input, and that puts a wrong character before the first command
pico_enable_stdio_uart(thread 0)
pico_add_extra_outputs(thread)
