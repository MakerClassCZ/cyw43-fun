# SPDX-License-Identifier: MIT
# elrs prints on USB, elrs_picopad also has the display of a PicoPad
cyw_add_program(radio SOURCES radio.c lora.c elrs.c HEADERS types.h RADIO PSM pick.psm OPTIONS -O3)
foreach(name elrs elrs_picopad)
  add_executable(${name} main.c view.c ${CYW_GUARD_SRC})
  target_link_libraries(${name} cyw_host radio hardware_watchdog hardware_exception)
  pico_enable_stdio_usb(${name} 1)
  pico_enable_stdio_uart(${name} 0)
  pico_add_extra_outputs(${name})
endforeach()
target_sources(elrs_picopad PRIVATE screen.c ../picopad/lcd.c)
target_include_directories(elrs_picopad PRIVATE ../picopad)
target_compile_definitions(elrs_picopad PRIVATE ELRS_SCREEN)
target_link_libraries(elrs_picopad hardware_spi hardware_dma)
