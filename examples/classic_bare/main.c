// A classic Bluetooth device without the firmware of the Wi-Fi and Bluetooth chip. A computer or a
// phone finds "Pico classic" in its Bluetooth search and can connect to it. The device has no
// services: it tells its name, answers an L2CAP echo (l2ping) and refuses everything else.
// Everything runs inside the chip: classic.c and proto.c on its Bluetooth CPU, board.c on its
// Wi-Fi CPU. The Pico only starts them and prints what happens.
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "cyw/host.h"
#include "classic_board.h"
#include "classic.h"

int main(void) {
    stdio_init_all();
    cyw_check(cyw_run(&classic_board));
    cyw_check(cyw_run(&classic));

    // An address of our own, always the same for one board
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    classic_shared_t s;
    cyw_check(classic_board_read_shared(&s));
    memcpy(s.address, id.id + 2, 6);
    ((uint8_t *)s.address)[5] = 0xc6;  // not a company prefix
    strcpy(s.name, "Pico classic");
    s.device_class = 0x001f00;  // uncategorized
    cyw_check(classic_board_write_shared(&s));
    cyw_check(classic_start(classic_board_shared));

    classic_shared_t was = s;
    was.connected = ~0u;
    uint32_t said = -5000000;
    for (;;) {
        cyw_check(classic_board_read_shared(&s));
        if (s.connected != was.connected)
            printf("%s\n", s.connected ? "connected" : "waiting, visible as Pico classic");
        if (s.found != was.found && time_us_32() - said > 5000000) {  // a search asks many times
            printf("somebody is searching\n");
            said = time_us_32();
        }
        if (s.echoes != was.echoes)
            printf("%lu echoes answered\n", s.echoes);
        if (was.connected && !s.connected && was.connected != ~0u)
            printf("%lu connections, %lu packets, %lu with a wrong checksum\n", s.connections,
                   s.packets, s.bad);
        was = s;
        cyw_print_log();
        sleep_ms(200);
    }
}
