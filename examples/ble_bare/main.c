// A Bluetooth LE device without the firmware of the Wi-Fi and Bluetooth chip. A phone with a
// general BLE app, such as nRF Connect or LightBlue, finds "Pico BLE", switches the LED and reads
// the temperature of the chip. Everything runs inside the chip: ble.c and gatt.c on its Bluetooth
// CPU, board.c on its Wi-Fi CPU. The Pico only starts them and prints what happens.
// Send l over USB to switch the LED from here.
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "cyw/host.h"
#include "board.h"
#include "ble.h"

int main(void) {
    stdio_init_all();
    cyw_check(cyw_run(&board));
    cyw_check(cyw_run(&ble));

    // A random static address, always the same for one board: the two highest bits must be 1
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    ble_shared_t s;
    cyw_check(board_read_shared(&s));
    memcpy(s.address, id.id + 2, 6);
    ((uint8_t *)s.address)[5] |= 0xc0;
    strcpy(s.name, "Pico BLE");
    cyw_check(board_write_shared(&s));
    cyw_check(ble_start(board_shared));

    ble_shared_t was = s;
    was.connected = ~0u;
    for (uint32_t ms = 0;; ms++) {
        int key = getchar_timeout_us(0);
        if (key == 'l') {
            cyw_check(board_read_shared(&s));
            cyw_check(board_set_led(!s.led));
        }
        if (ms % 200 == 0) {
            cyw_check(board_read_shared(&s));
            if (s.connected != was.connected)
                printf("%s\n", s.connected ? "connected" : "advertising as Pico BLE");
            if (s.led != was.led)
                printf("LED %s\n", s.led ? "on" : "off");
            if (ms % 10000 == 0)
                printf("%ld degrees, %lu connections, %lu of %lu events missed\n", s.temperature,
                       s.connections, s.missed, s.events);
            was = s;
            cyw_print_log();
        }
        sleep_ms(1);
    }
}
