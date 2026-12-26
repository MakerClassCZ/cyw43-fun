// A client of a WPA2 network for lwIP. Everything runs from wifi_poll(), call it all the time
#pragma once
#include <stdbool.h>
#include "lwip/netif.h"
#include "wmac.h"  // made from wmac.c

extern struct netif wifi_if;
extern int wifi_channel, wifi_dbm;  // of the access point; 0 = not found yet

void wifi_begin(void);  // starts the chip and lwIP
// Finds the network, joins, asks for an address, and comes back by itself when it was lost. The
// password has 8 to 63 characters. Both stay in the RAM only
void wifi_join(const char *name, const char *password);
void wifi_leave(void);
void wifi_poll(void);
bool wifi_up(void);  // there is an address
