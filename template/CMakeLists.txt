cmake_minimum_required(VERSION 3.20)

# Written by the Raspberry Pi Pico extension of VS Code, if you use it: where its tools are
if(WIN32)
  set(USERHOME $ENV{USERPROFILE})
else()
  set(USERHOME $ENV{HOME})
endif()
set(sdkVersion @SDK_VERSION@)
set(toolchainVersion @TOOLCHAIN_VERSION@)
set(picotoolVersion ${sdkVersion})
include(${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake OPTIONAL)

set(PICO_BOARD @BOARD@ CACHE STRING "pico_w or pico2_w")

if(NOT PICO_SDK_PATH)
  set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif()
if(NOT EXISTS "${PICO_SDK_PATH}/pico_sdk_init.cmake")
  message(FATAL_ERROR "Set PICO_SDK_PATH to the folder with pico-sdk. Now it is '${PICO_SDK_PATH}'.")
endif()
set(CYW43_FUN_PATH "@CYW43_FUN_PATH@" CACHE PATH "The folder with cyw43-fun")
if(NOT EXISTS "${CYW43_FUN_PATH}/cyw43_fun.cmake")
  message(FATAL_ERROR "Set CYW43_FUN_PATH to the folder with cyw43-fun. Now it is '${CYW43_FUN_PATH}'.")
endif()

include(${PICO_SDK_PATH}/pico_sdk_init.cmake)
project(@NAME@ C CXX ASM)
pico_sdk_init()
include(${CYW43_FUN_PATH}/cyw43_fun.cmake)

# The program for the chip. Add RADIO for the receiver. A second cyw_add_program(bt SOURCES bt.c BT)
# runs on the Bluetooth CPU.
cyw_add_program(chip SOURCES chip.c)

# The program for the Pico
add_executable(@NAME@ main.c)
target_link_libraries(@NAME@ cyw_host chip)
pico_enable_stdio_usb(@NAME@ 1)
pico_add_extra_outputs(@NAME@)
