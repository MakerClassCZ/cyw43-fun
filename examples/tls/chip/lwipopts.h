// lwIP inside the Wi-Fi chip: client only, own port range so it can share the address with the
// Pico.
#define WINDOW                     5  // packets a server may send ahead, 1.5 KB each and connection
#define NO_SYS                     1
#define SYS_LIGHTWEIGHT_PROT       1
#define LWIP_NETCONN               0
#define LWIP_SOCKET                0
#define LWIP_STATS                 0
#define MEM_ALIGNMENT              4
#define MEM_SIZE                   (CONNS * 3200 + 1200)
#define MEMP_NUM_TCP_PCB           (CONNS + 3)
#define MEMP_NUM_TCP_PCB_LISTEN    1
#define MEMP_NUM_UDP_PCB           2
#define MEMP_NUM_TCP_SEG           (CONNS * 10)
#define PBUF_POOL_SIZE             (CONNS * WINDOW + 3)
#define PBUF_POOL_BUFSIZE          1536
#define LWIP_ICMP                  0
#define LWIP_RAW                   0
#define LWIP_DHCP                  0
#define LWIP_DNS                   1
#define DNS_TABLE_SIZE             2
#define DNS_MAX_NAME_LENGTH        80
#define IP_REASSEMBLY              0
#define IP_FRAG                    0
#define TCP_MSS                    1460
#define TCP_WND                    (WINDOW * TCP_MSS)
#define TCP_SND_BUF                (2 * TCP_MSS)
#define TCP_LOCAL_PORT_RANGE_START 40000
#define TCP_LOCAL_PORT_RANGE_END   40999
#define TCP_ENSURE_LOCAL_PORT_RANGE(p) ((u16_t)(40000 + (p) % 1000))
#define UDP_LOCAL_PORT_RANGE_START     40000
#define UDP_LOCAL_PORT_RANGE_END       40999
#define UDP_ENSURE_LOCAL_PORT_RANGE(p) ((u16_t)(40000 + (p) % 1000))
#define DNS_PORT_ALLOWED(p)            ((p) >= 40000 && (p) <= 40999)
#define TCP_OOSEQ_MAX_PBUFS            4
#include "../protocol.h"
#define LWIP_NETIF_TX_SINGLE_PBUF 1
