# The radio of Thread and Zigbee

IEEE 802.15.4 at 2.4 GHz as a ready program for the chip. It receives, answers frames for its own address after 192 us, waits for a free channel, sends and repeats. It has no encryption, that belongs to the layers above. The examples `ieee802154`, `sniffer`, `thread`, `zigbee` and `matter` use it.

```cmake
include(/path/to/cyw43-fun/cyw43_fun.cmake)     # after pico_sdk_init()
include(${CYW_ROOT}/modules/ieee802154/ieee802154.cmake)
target_link_libraries(my_project cyw_host cyw_154)
```
```c
#include "cyw/host.h"
#include "cyw_154.h"

int result;
cyw_check(cyw_wifi_set_mhz(160));               // the receiver needs all of it
cyw_check(cyw_run(&cyw_154));
cyw_check(cyw_154_start(15, 0, &result));       // channel 11 to 26, power in dBm
cyw_check(result);
while (true) {
    cyw_154_heard_t h;
    int n = cyw_154_pop_frames(&h, 1);          // 1 = there was a frame, below 0 = an error
    if (n < 0)
        cyw_check(n);
    if (n > 0)
        printf("%ld dBm, %d bytes\n", h.dbm, h.data[0]);
}
```

160 MHz is overclocking. 96 MHz is not enough.

| | |
|---|---|
| `cyw_154_start(channel, dbm, &result)` | starts the radio, -4 to 10 dBm |
| `cyw_154_tune(channel, &result)`, `cyw_154_set_power(dbm)` | later changes |
| `cyw_154_pop_frames(to, most)` | what was heard, only frames with a good checksum; `cyw_154_lost_frames(&n)` = the Pico was too slow for them |
| `cyw_154_send(frame, tries, listen_first, &sent)` | `frame[0]` is the length with the checksum, 5 to 127; the chip adds the checksum. If the frame asks for an acknowledgement, it is repeated up to `tries` times |
| `cyw_154_send_start(...)`, `cyw_154_send_wait(&sent)` | the same in two parts, the Pico works in between |
| `cyw_154_write_my_pan(pan)`, `_my_addr(address)`, `_my_long(0, 8, address)` | who we are; the long address with its first byte on air first |
| `cyw_154_write_ack_on(1)` | from now on frames for these addresses are acknowledged. At first it is off |
| `cyw_154_write_acks_too(1)` | acknowledgements of others go to the Pico too |
| `cyw_154_write_pending_n(n)`, `cyw_154_write_pending(first, bytes, from)` | devices with data waiting: their polls are answered with the pending bit |
| `cyw_154_read_count(&count)` | good and bad frames, sent, acknowledged |
| `cyw_154_dbm_now(&dbm)`, `cyw_154_noise_now(words)` | how loud the channel is; samples of the noise for random numbers |

The structures are in [cyw_154_types.h](cyw_154_types.h). It hands over all good frames, also those for others.

## The PSM

The PSM looks for the start of frames and sends them ([mac.py](mac.py)). With `-DCYW_154_PSM=OFF` the CPU of the chip does that too, and the program is 11 KB smaller.

With the PSM the CPU misses less, because it no longer runs after noise: from an ESP32-C5 on the same table, near and with a weak antenna, 4 of 2358 frames were lost instead of 38 of 2362. In a Thread network with much traffic in both directions 3.5 % of the frames it sent had to be repeated instead of 7.0 %, and 1.2 % of those it received instead of 3.3 %. The rest are mostly collisions: with time between the messages it was 0 of 1400. Next to a neighbour much stronger than the frames both ways lose about the same. Those numbers are from a Pico W; on a Pico 2 W it was 4 of 790 frames instead of 36.

Thread and Zigbee were tested with it on both boards. Matter was only tested as a Thread device: it joined and answered pings, but no controller has added it since the PSM is in use.
