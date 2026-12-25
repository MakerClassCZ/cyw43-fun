# Only built with -DBEARSSL_PATH=/path/to/BearSSL -DMICRO_ECC_PATH=/path/to/micro-ecc
file(GLOB_RECURSE bear ${BEARSSL_PATH}/src/*.c)
# Without its random numbers, and SHA-256 and AES come from the ROM of the chip, see chip/rom_crypto.c
list(FILTER bear EXCLUDE REGEX "/(sysrng|sha2small|aes_common|aes_big_enc)[.]c$")
cyw_add_library(chip_bearssl SOURCES ${bear} INCLUDES ${BEARSSL_PATH}/inc ${BEARSSL_PATH}/src
  OPTIONS -DBR_USE_UNIX_TIME=0 -DBR_USE_URANDOM=0)

cyw_add_library(chip_ecc SOURCES ${MICRO_ECC_PATH}/uECC.c INCLUDES ${MICRO_ECC_PATH}
  OPTIONS -DuECC_OPTIMIZATION_LEVEL=2 -DuECC_VERIFY_METHOD=3 -DuECC_X25519_COMB=1 -DuECC_SUPPORTS_secp384r1=1
  -DuECC_SUPPORTS_x25519=1 -DuECC_SUPPORTS_secp160r1=0 -DuECC_SUPPORTS_secp192r1=0 -DuECC_SUPPORTS_secp224r1=0
  -DuECC_SUPPORTS_secp256k1=0)

set(lwip ${PICO_LWIP_PATH}/src)
foreach(f core/init core/def core/dns core/inet_chksum core/ip core/mem core/memp core/netif core/pbuf core/stats core/tcp
    core/tcp_in core/tcp_out core/timeouts core/udp core/ipv4/etharp core/ipv4/ip4 core/ipv4/ip4_addr netif/ethernet)
  list(APPEND lwip_sources ${lwip}/${f}.c)
endforeach()
cyw_add_library(chip_lwip SOURCES ${lwip_sources} INCLUDES chip ${lwip}/include OPTIONS -Os)

cyw_add_program(tls_chip SOURCES chip/tunnel.c chip/rom_crypto.c HEADERS protocol.h WIFI STACK 6800
  LIBRARIES chip_bearssl chip_ecc chip_lwip OPTIONS -Os)

add_executable(tls main.c tunnel.c)
target_include_directories(tls PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(tls tls_chip cyw_wifi pico_cyw43_arch_lwip_threadsafe_background pico_lwip_sntp)
pico_enable_stdio_usb(tls 1)
# Nothing is connected to its input, and that puts a wrong character before the first command
pico_enable_stdio_uart(tls 0)
pico_add_extra_outputs(tls)
