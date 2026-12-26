# The radio of Thread and Zigbee as a ready program for the chip. After cyw43_fun.cmake:
#   include(/path/to/cyw43-fun/modules/ieee802154/ieee802154.cmake)
#   target_link_libraries(my_project cyw_host cyw_154)
include_guard(GLOBAL)
option(CYW_154_PSM "The PSM looks for the start of frames and sends them, see mac.py" ON)
if(CYW_154_PSM)
  set(psm -DCYW_154_PSM PSM ${CMAKE_CURRENT_LIST_DIR}/mac.py)
endif()
cyw_add_program(cyw_154 SOURCES ${CMAKE_CURRENT_LIST_DIR}/radio.c HEADERS ${CMAKE_CURRENT_LIST_DIR}/cyw_154_types.h
  RADIO OPTIONS -O3 ${psm})
unset(psm)
