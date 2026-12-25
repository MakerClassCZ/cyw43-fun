# A project of its own, because it sets up OpenThread and its Mbed TLS in another way than ../thread:
#   cmake -S examples/matter -B build-matter -G Ninja -DPICO_BOARD=pico2_w
#     -DOPENTHREAD_PATH=/path/to/openthread -DMATTER_C_PATH=/path/to/matter-c
# matter-c is commit 02d521e with Thread added: git -C /path/to/matter-c apply matter-c.patch
cmake_minimum_required(VERSION 3.13)
if(NOT PICO_BOARD)
  set(PICO_BOARD pico_w)
endif()
include($ENV{PICO_SDK_PATH}/pico_sdk_init.cmake)
project(cyw43_fun_matter C CXX ASM)
pico_sdk_init()
include(${CMAKE_CURRENT_LIST_DIR}/../../cyw43_fun.cmake)
set(thread ${CMAKE_CURRENT_LIST_DIR}/../thread)
set(radio ${CMAKE_CURRENT_LIST_DIR}/../ieee802154)
set(stack ${MATTER_C_PATH}/main/apps/matter)
if(NOT EXISTS ${stack}/clusters/matter_diagnostics_thread_internal.h)
  message(FATAL_ERROR "matter-c has no Thread yet: git -C ${MATTER_C_PATH} apply ${CMAKE_CURRENT_LIST_DIR}/matter-c.patch")
endif()

# As ../thread, and the registration at the border router (SRP) with its signatures
foreach(option OT_PLATFORM=external OT_THREAD_VERSION=1.1 OT_FTD=OFF OT_MTD=ON OT_RCP=OFF OT_APP_CLI=OFF OT_APP_NCP=OFF
        OT_APP_RCP=OFF OT_BUILD_EXECUTABLES=OFF OT_PING_SENDER=ON OT_SLAAC=ON OT_TCP=OFF OT_COMPILE_WARNING_AS_ERROR=OFF BUILD_TESTING=OFF
        OT_SRP_CLIENT=ON OT_ECDSA=ON OT_EXTERNAL_HEAP=ON OT_PLATFORM_CONFIG=${thread}/ot_config.h)
  string(REPLACE "=" ";" option ${option})
  list(GET option 0 name)
  list(GET option 1 value)
  set(${name} ${value} CACHE STRING "" FORCE)
endforeach()
add_compile_options(-ffunction-sections -fdata-sections)
add_compile_definitions(MBEDTLS_USER_CONFIG_FILE="${CMAKE_CURRENT_LIST_DIR}/mbedtls_add.h")
add_subdirectory(${OPENTHREAD_PATH} openthread EXCLUDE_FROM_ALL)

# The files of matter-c are listed in its sources.json
file(READ ${MATTER_C_PATH}/cmake/sources.json json)
set(sources ${MATTER_C_PATH}/examples/esp32-runtime/main/rgb_light.c)
foreach(part core runtime)
  string(JSON n LENGTH "${json}" ${part})
  math(EXPR n "${n} - 1")
  foreach(i RANGE ${n})
    string(JSON name GET "${json}" ${part} ${i})
    list(APPEND sources ${stack}/${name}.c)
  endforeach()
endforeach()
add_library(matterc STATIC ${sources})
target_include_directories(matterc PUBLIC ${stack} ${MATTER_C_PATH}/examples/esp32-runtime/main)
# Its switches for the certification tests are off; more room for messages, a controller sends many at once
target_compile_definitions(matterc PUBLIC MATTER_NETWORK_THREAD=1 MATTER_TRANSPORT_CAPACITY=56 MATTER_EVENTS_CAPACITY=16
  MATTER_CSA_COMPAT=0 MATTER_CSA_COMPAT_FAILSAFE_SECONDS=20 MATTER_CSA_COMPAT_PENDING_ROOT=0 MATTER_CSA_COMPAT_PROXY_VIEW=0
  MATTER_CSA_COMPAT_REVOKE_REPLY=0 MATTER_CSA_COMPAT_FAILSAFE_REARM=0)
target_compile_options(matterc PRIVATE -Os)
target_link_libraries(matterc PRIVATE ot-config mbedcrypto mbedx509 pico_platform_headers)

string(TIMESTAMP now "%s" UTC)
cyw_add_program(thread_radio SOURCES ${radio}/radio.c HEADERS ${radio}/frame.h RADIO OPTIONS -O3)
add_executable(matter light.c network.c place.c ${thread}/main.c ${thread}/chance.c ${thread}/store.c)
target_include_directories(matter PRIVATE ${thread})
# The board has no clock, so the time of the build is its time. The stack: 2.7 KB were seen in use
target_compile_definitions(matter PRIVATE BUILT=${now}ull PICO_STACK_SIZE=0x1000 PICO_MALLOC_PANIC=0)
target_link_libraries(matter matterc ot-config cyw_host thread_radio hardware_flash pico_unique_id hardware_watchdog hardware_exception
  openthread-cli-mtd openthread-mtd openthread-cli-mtd mbedx509 mbedcrypto)
pico_enable_stdio_usb(matter 1)
pico_enable_stdio_uart(matter 0)
pico_add_extra_outputs(matter)
