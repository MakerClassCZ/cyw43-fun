# Two programs for two boards. The pins of the one that plays; the defaults fit the PicoPad too
set(CLASSIC_AUDIO_SPEAKER 15 CACHE STRING "GPIO of the speaker")
set(CLASSIC_AUDIO_BUTTON 7 CACHE STRING "GPIO of the button that sends a tone")
set(CLASSIC_AUDIO_MUTE 6 CACHE STRING "GPIO of the button that switches the speaker")

cyw_add_program(audio_link SOURCES link.c HEADERS shared.h INCLUDES . BT)
cyw_add_program(audio_board SOURCES board.c HEADERS shared.h)
foreach(name send play)
  add_executable(classic_audio_${name} main.c player.c ${CYW_GUARD_SRC})
  target_link_libraries(classic_audio_${name} cyw_host audio_link audio_board hardware_dma hardware_pwm
    hardware_watchdog hardware_exception)
  target_compile_definitions(classic_audio_${name} PRIVATE SPEAKER=${CLASSIC_AUDIO_SPEAKER}
    BUTTON=${CLASSIC_AUDIO_BUTTON} MUTE=${CLASSIC_AUDIO_MUTE})
  pico_enable_stdio_usb(classic_audio_${name} 1)
  pico_enable_stdio_uart(classic_audio_${name} 0)
  pico_add_extra_outputs(classic_audio_${name})
endforeach()
target_compile_definitions(classic_audio_send PRIVATE PLAYS=0)
target_compile_definitions(classic_audio_play PRIVATE PLAYS=1)
