# CMake integration of cyw43-fun. Include it after pico_sdk_init(). It provides:
#
#   cyw_host        library: host-side API, cyw/host.h
#   cyw_wifi        library: host-side API for WIFI programs, together with pico_cyw43_arch
#   cyw_bluetooth   library: vendor Bluetooth firmware, cyw/bluetooth.h
#   cyw_btstack     library: BTstack on top of cyw_bluetooth
#
#   cyw_add_program(name SOURCES a.c ... [BT] [WIFI [STACK bytes]] [RADIO [PSM p.psm ...]] [OPTIONS -O3 ...] [INCLUDES dir ...]
#                   [HEADERS types.h ...] [LIBRARIES lib ...])
#       builds a chip program and creates the library `name` with the generated header name.h
#         BT       build for the Bluetooth CPU instead of the Wi-Fi CPU
#         WIFI     run alongside the Wi-Fi firmware, requires cyw_wifi; STACK defaults to 4096
#         RADIO    include radio support, cyw_radio.h
#         PSM      PSM programs, cyw_psm.h; each generates a header p.psm.h
#         OPTIONS  compiler options
#         INCLUDES include directories
#         HEADERS  headers with types shared by the host and the chip, for CYW_CALL() and CYW_SHARED()
#         LIBRARIES  libraries created by cyw_add_library()
#
#   cyw_add_library(name SOURCES a.c ... [OPTIONS ...] [INCLUDES dir ...])
#       compiles third-party code for the chip, for LIBRARIES of cyw_add_program(). Programs inherit the INCLUDES and
#       OPTIONS of their libraries.
include_guard(GLOBAL)
set(CYW_ROOT ${CMAKE_CURRENT_LIST_DIR})
if(NOT TARGET pico_stdlib)
  message(FATAL_ERROR "cyw43-fun: call pico_sdk_init() before include(cyw43_fun.cmake)")
endif()
if(NOT PICO_CYW43_SUPPORTED)
  message(FATAL_ERROR "cyw43-fun: the board '${PICO_BOARD}' has no CYW43439. Set PICO_BOARD to pico_w or pico2_w.")
endif()

if(CMAKE_HOST_WIN32 AND "${CMAKE_BINARY_DIR}${PICO_SDK_PATH}" MATCHES "[^ -~]")
  message(FATAL_ERROR "cyw43-fun: the compiler for the Pico fails on Windows if the path has letters with accents. Move the project and pico-sdk, for example to C:/pico.")
endif()

# The compiler of the Pico also builds for the chip, except on the RISC-V side of an RP2350
if(CMAKE_C_COMPILER MATCHES "arm-none-eabi-gcc")
  set(CYW_GCC ${CMAKE_C_COMPILER})
else()
  find_program(CYW_GCC arm-none-eabi-gcc)
  if(NOT CYW_GCC)
    message(FATAL_ERROR "cyw43-fun: arm-none-eabi-gcc not found; the processors in the chip need it. Set CYW_GCC to its path.")
  endif()
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_library(cyw_host INTERFACE)
target_sources(cyw_host INTERFACE ${CYW_ROOT}/host/cyw_host.c ${CYW_ROOT}/host/cyw_program.c ${CYW_ROOT}/host/cyw_log.c)
target_include_directories(cyw_host INTERFACE ${CYW_ROOT}/include)
target_link_libraries(cyw_host INTERFACE pico_stdlib hardware_pio hardware_dma hardware_clocks)
# The functions that read from the chip run from RAM. Otherwise other code that uses the flash a lot, on the other core or in
# interrupts, slows them down.
# set(CYW_HOST_IN_RAM ON) before include().
option(CYW_HOST_IN_RAM "Reading from the chip runs from RAM" OFF)
if(CYW_HOST_IN_RAM)
  target_compile_definitions(cyw_host INTERFACE CYW_HOST_IN_RAM=1)
endif()
pico_generate_pio_header(cyw_host ${PICO_SDK_PATH}/src/rp2_common/pico_cyw43_driver/cyw43_bus_pio_spi.pio)

# Programs next to the Wi-Fi firmware. Link it together with one of the pico_cyw43_arch libraries. The firmware comes from
# your pico-sdk; tools/wifi_firmware.py puts a small loader into a copy of it in the build folder.
set(CYW_FW ${CMAKE_CURRENT_BINARY_DIR}/cyw_wifi_firmware/cyw_wifi_firmware.h)
set(CYW_FW_FROM ${PICO_CYW43_DRIVER_PATH}/firmware/w43439A0_7_95_49_00_combined.h)
if(NOT EXISTS ${CYW_FW_FROM})
  set(CYW_FW_FROM ${PICO_SDK_PATH}/lib/cyw43-driver/firmware/w43439A0_7_95_49_00_combined.h)
endif()
add_custom_command(OUTPUT ${CYW_FW}
  DEPENDS ${CYW_FW_FROM} ${CYW_ROOT}/tools/wifi_firmware.py ${CYW_ROOT}/chip/loader.c ${CYW_ROOT}/chip/loader.ld ${CYW_ROOT}/chip/firmware.h
  COMMAND ${Python3_EXECUTABLE} ${CYW_ROOT}/tools/wifi_firmware.py ${CYW_FW_FROM} ${CYW_FW} --gcc ${CYW_GCC}
  COMMENT "Wi-Fi firmware with the loader" VERBATIM)
add_custom_target(cyw_wifi_firmware DEPENDS ${CYW_FW})
add_library(cyw_wifi INTERFACE)
add_dependencies(cyw_wifi cyw_wifi_firmware)
target_sources(cyw_wifi INTERFACE ${CYW_ROOT}/host/cyw_wifi.c ${CYW_ROOT}/host/cyw_program.c ${CYW_ROOT}/host/cyw_log.c)
target_include_directories(cyw_wifi INTERFACE ${CYW_ROOT}/include)
target_compile_definitions(cyw_wifi INTERFACE CYW43_CHIPSET_FIRMWARE_INCLUDE_FILE="${CYW_FW}")
target_link_libraries(cyw_wifi INTERFACE pico_stdlib)

# The official Bluetooth firmware, driven with HCI packets (include cyw/bluetooth.h)
add_library(cyw_bluetooth INTERFACE)
target_sources(cyw_bluetooth INTERFACE ${CYW_ROOT}/host/cyw_hci.c ${CYW_ROOT}/host/cyw_bt_air.c)
target_include_directories(cyw_bluetooth INTERFACE ${PICO_SDK_PATH}/lib/cyw43-driver/firmware)
target_link_libraries(cyw_bluetooth INTERFACE cyw_host)

# BTstack from pico-sdk on top of it. Add pico_btstack_ble, pico_btstack_classic or both, and a btstack_config.h in your include path.
# Only there if pico-sdk has its submodule lib/btstack.
if(TARGET pico_btstack_base)
  add_library(cyw_btstack INTERFACE)
  target_sources(cyw_btstack INTERFACE ${CYW_ROOT}/host/cyw_btstack.c)
  target_link_libraries(cyw_btstack INTERFACE cyw_bluetooth pico_btstack_base pico_btstack_run_loop_async_context pico_btstack_flash_bank)
endif()

macro(cyw_compile_args LIST)
  foreach(o ${A_OPTIONS})
    list(APPEND ${LIST} --option=${o})
  endforeach()
  foreach(i ${A_INCLUDES})
    get_filename_component(p ${i} ABSOLUTE)
    list(APPEND ${LIST} --include ${p})
  endforeach()
endmacro()

function(cyw_add_library NAME)
  cmake_parse_arguments(A "" "" "SOURCES;OPTIONS;INCLUDES" ${ARGN})
  if(NOT A_SOURCES OR A_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "cyw_add_library(${NAME} SOURCES a.c ... [OPTIONS ...] [INCLUDES dir ...]): ${A_UNPARSED_ARGUMENTS}")
  endif()
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/${NAME}_chip)
  cyw_compile_args(args)
  foreach(s ${A_SOURCES})
    get_filename_component(p ${s} ABSOLUTE)
    list(APPEND src ${p})
  endforeach()
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.20)
    cmake_policy(SET CMP0116 NEW)
    set(depfile DEPFILE ${dir}/lib${NAME}.d)      # headers of the sources
  endif()
  add_custom_command(OUTPUT ${dir}/lib${NAME}.a
    DEPENDS ${src} ${CYW_ROOT}/tools/chip_build.py ${depfile}
    COMMAND ${Python3_EXECUTABLE} ${CYW_ROOT}/tools/chip_build.py --make-library --name ${NAME} --out ${dir} --gcc ${CYW_GCC} ${args} ${src}
    COMMENT "Chip library ${NAME}" VERBATIM)
  add_custom_target(${NAME} DEPENDS ${dir}/lib${NAME}.a)
  set_target_properties(${NAME} PROPERTIES CYW_ARGS "${args}" CYW_FILE ${dir}/lib${NAME}.a)
endfunction()

function(cyw_add_program NAME)
  cmake_parse_arguments(A "RADIO;BT;WIFI" "STACK" "SOURCES;OPTIONS;INCLUDES;HEADERS;LIBRARIES;PSM" ${ARGN})
  if(NOT A_SOURCES OR A_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "cyw_add_program(${NAME} SOURCES a.c ... [BT] [RADIO] [OPTIONS ...]): ${A_UNPARSED_ARGUMENTS}")
  endif()
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/${NAME}_chip)
  set(args --c --name ${NAME} --out ${dir} --gcc ${CYW_GCC})
  if(A_BT)
    list(APPEND args --bt)
  endif()
  if(A_WIFI)
    list(APPEND args --wifi)
    if(A_STACK)
      list(APPEND args --stack ${A_STACK})
    endif()
  endif()
  if(A_RADIO)
    list(APPEND args --radio ${PICO_SDK_PATH})
  endif()
  foreach(l ${A_LIBRARIES})
    get_target_property(more ${l} CYW_ARGS)
    get_target_property(file ${l} CYW_FILE)
    list(APPEND args ${more} --library ${file})
    list(APPEND libraries ${l} ${file})
  endforeach()
  cyw_compile_args(args)
  foreach(h ${A_HEADERS})
    get_filename_component(p ${h} ABSOLUTE)
    get_filename_component(d ${p} DIRECTORY)
    list(APPEND args --header ${p})
    list(APPEND headers ${p})
    list(APPEND header_dirs ${d})
  endforeach()
  foreach(s ${A_SOURCES})
    get_filename_component(p ${s} ABSOLUTE)
    list(APPEND src ${p})
  endforeach()
  foreach(s ${A_PSM})
    get_filename_component(p ${s} ABSOLUTE)
    list(APPEND args --psm ${p})
    list(APPEND headers ${p})
  endforeach()
  file(GLOB own ${CYW_ROOT}/chip/* ${CYW_ROOT}/include/cyw/*.h ${CYW_ROOT}/tools/ch*.py ${CYW_ROOT}/tools/psm.py)
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.20)
    cmake_policy(SET CMP0116 NEW)
    set(depfile DEPFILE ${dir}/${NAME}.d)         # headers of the sources
  endif()
  add_custom_command(OUTPUT ${dir}/${NAME}.c ${dir}/${NAME}.h
    DEPENDS ${src} ${headers} ${own} ${libraries} ${depfile}
    COMMAND ${Python3_EXECUTABLE} ${CYW_ROOT}/tools/chip_build.py ${args} ${src}
    COMMENT "Chip program ${NAME}" VERBATIM)
  add_library(${NAME} STATIC ${dir}/${NAME}.c ${dir}/${NAME}.h)
  target_include_directories(${NAME} PUBLIC ${dir} ${CYW_ROOT}/include ${header_dirs})
endfunction()
