# The receiver as a stream of samples without gaps, as a ready program for the chip. After cyw43_fun.cmake:
#   include(/path/to/cyw43-fun/modules/stream/stream.cmake)
#   target_link_libraries(my_project cyw_host cyw_stream)
include_guard(GLOBAL)
cyw_add_program(cyw_stream SOURCES ${CMAKE_CURRENT_LIST_DIR}/stream.c HEADERS ${CMAKE_CURRENT_LIST_DIR}/cyw_stream_types.h
  RADIO OPTIONS -O3)
