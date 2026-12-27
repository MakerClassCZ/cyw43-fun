# IEEE 802.15.4 radio

A chip program that implements the 2.4 GHz radio used by Thread and Zigbee: receiving, acknowledgements after 192 us, clear channel assessment, transmitting and retries. Encryption is left to the protocol stack. It is used by the examples `ieee802154`, `sniffer`, `thread`, `zigbee` and `matter`.

```cmake
include(/path/to/cyw43-fun/cyw43_fun.cmake)     # after pico_sdk_init()
include(${CYW_ROOT}/modules/ieee802154/ieee802154.cmake)
target_link_libraries(my_project cyw_host cyw_154)
```
```c
#include "cyw/host.h"
#include "cyw_154.h"

int result;
cyw_check(cyw_wifi_set_mhz(160));               // required by the receiver
cyw_check(cyw_run(&cyw_154));
cyw_check(cyw_154_start(15, 0, &result));       // channel 11 to 26, power in dBm
cyw_check(result);
while (true) {
    cyw_154_heard_t h;
    int n = cyw_154_pop_frames(&h, 1);          // number of frames, negative on error
    if (n < 0)
        cyw_check(n);
    if (n > 0)
        printf("%ld dBm, %d bytes\n", h.dbm, h.data[0]);
}
```

The Wi-Fi CPU must run at 160 MHz (overclocked); 96 MHz is not enough.

| | |
|---|---|
| `cyw_154_start(channel, dbm, &result)` | start the radio, -4 to 10 dBm |
| `cyw_154_tune(channel, &result)`, `cyw_154_set_power(dbm)` | change the channel or power |
| `cyw_154_pop_frames(to, most)` | read received frames with a valid checksum, including those for other devices; `cyw_154_lost_frames(&n)` counts frames the Pico did not read in time |
| `cyw_154_send(frame, tries, listen_first, &sent)` | send a frame. `frame[0]` is the length including the checksum, 5 to 127; the chip adds the checksum. Frames that request an acknowledgement are sent up to `tries` times |
| `cyw_154_send_start(...)`, `cyw_154_send_wait(&sent)` | asynchronous version |
| `cyw_154_write_my_pan(pan)`, `_my_addr(address)`, `_my_long(0, 8, address)` | set the PAN ID and addresses of the device; the long address is in over-the-air byte order |
| `cyw_154_write_ack_on(1)` | acknowledge frames for these addresses; off by default |
| `cyw_154_write_acks_too(1)` | also pass acknowledgements for other devices to the Pico |
| `cyw_154_write_pending_n(n)`, `cyw_154_write_pending(first, bytes, from)` | list of devices with pending data; their polls are acknowledged with the pending bit set |
| `cyw_154_read_count(&count)` | counters of valid, invalid, sent and acknowledged frames |
| `cyw_154_dbm_now(&dbm)`, `cyw_154_noise_now(words)` | channel signal level; noise samples for random number generation |

The structures are defined in [cyw_154_types.h](cyw_154_types.h).

## PSM

By default the PSM detects the start of frames and transmits them ([mac.py](mac.py)). With `-DCYW_154_PSM=OFF` the Wi-Fi CPU does both, and the program is 11 KB smaller.

The PSM reduces frame loss because the CPU no longer has to process noise:

| | with PSM | without PSM |
|---|---|---|
| lost frames from an adjacent ESP32-C5, Pico W | 4 of 2358 | 38 of 2362 |
| the same, Pico 2 W | 4 of 790 | 36 of 790 |
| Thread under heavy two-way traffic, Pico W: sent frames retransmitted | 3.5 % | 7.0 % |
| the same: received frames retransmitted | 1.2 % | 3.3 % |

Most of the remaining losses are collisions: with pauses between messages, 0 of 1400 were lost. When a neighbouring transmitter is much stronger than the received frames, both versions lose about the same.

## Test results

Thread and Zigbee were tested with the PSM on both boards. Matter was tested only as a Thread device (joining and pings), not with a controller.
