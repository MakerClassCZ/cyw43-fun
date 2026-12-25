#pragma once
#include <stdint.h>
#include <stddef.h>
#define BYTE_ORDER LITTLE_ENDIAN
#define LWIP_PLATFORM_DIAG(x) do {} while (0)
#define LWIP_PLATFORM_ASSERT(x) chip_assert(__LINE__)
#define LWIP_NO_CTYPE_H 1
#define LWIP_NO_UNISTD_H 1
#define LWIP_NO_INTTYPES_H 1
#define X8_F "02x"
#define U16_F "u"
#define U32_F "u"
#define S16_F "d"
#define S32_F "d"
#define X16_F "x"
#define X32_F "x"
#define SZT_F "u"
void chip_assert(int line);
uint32_t chip_rand(void);
#define LWIP_RAND() chip_rand()
#define LWIP_HOOK_TCP_ISN(a, b, c, d) chip_isn(ip_2_ip4(a)->addr, b, ip_2_ip4(c)->addr, d)
uint32_t chip_isn(uint32_t from, uint32_t from_port, uint32_t to, uint32_t to_port);
// pbufs are also taken in the interrupt that receives packets
typedef uint32_t sys_prot_t;
