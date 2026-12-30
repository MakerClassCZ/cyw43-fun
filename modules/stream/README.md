# Sample stream

A chip program that receives continuously: 1 000 000 complex samples per second, 8 bits each for I and Q, without gaps. Decode any signal up to about 0.9 MHz wide on the Pico. Used by the examples `sdr`, `lte` and `picopad`.

```cmake
include(/path/to/cyw43-fun/cyw43_fun.cmake)     # after pico_sdk_init()
include(${CYW_ROOT}/modules/stream/stream.cmake)
target_link_libraries(my_project cyw_host cyw_stream)
```
```c
#include "cyw/host.h"
#include "cyw_stream.h"

static cyw_stream_block_t blocks[8];
int result;
cyw_check(cyw_wifi_set_mhz(160));                   // required
cyw_check(cyw_run(&cyw_stream));
cyw_check(cyw_stream_start(&result));
cyw_check(result);
cyw_check(cyw_stream_listen(2440, 3, &result));     // MHz, gain 0 to 7
cyw_check(result);
while (true) {
    int n = cyw_stream_pop_blocks(blocks, 8);       // number of blocks, negative on error
    if (n < 0)
        cyw_check(n);
    for (int i = 0; i < n; i++)
        work(blocks[i].sample, blocks[i].iq);       // 256 samples
}
```

| | |
|---|---|
| `cyw_stream_start(&result)` | start the radio, once after `cyw_run()` |
| `cyw_stream_listen(mhz, gain, &result)` | tune and start the stream, 2301 to 2860 MHz, gain 0 to 7 in 3 dB steps. Sample numbers start from 0 |
| `cyw_stream_pop_blocks(to, most)` | read received blocks. The chip stores 48 blocks, 12 ms |
| `cyw_stream_tune_at(sample, mhz, &result)` | change the frequency when this sample arrives, or immediately if it already has. `CYW_E_BUSY` if the previous change is still waiting |
| `cyw_stream_stop()` | stop |
| `cyw_stream_read_health(&health)` | counters of delays and lost blocks, see [cyw_stream_types.h](cyw_stream_types.h) |

`blocks[i].sample` is the number of the first sample in the block and also its time in microseconds. Numbers stay correct over lost blocks and frequency changes.

## Changing the frequency

The receiver leaves the old frequency up to 16 samples after the requested one and receives on the new one after 110 samples. The samples in between are set to zero and counted in `silent`. Request the change at least 2 ms ahead. Tested with 500 changes per second.

## Speed

Reading takes most of one Pico core at the default clock:

| Time to read a block (256 us) | |
|---|---|
| Pico W, 125 MHz | 242 us |
| Pico W, 200 MHz | 159 us |
| Pico 2 W, 150 MHz | 193 us |

On a Pico W, call `set_sys_clock_khz(200000, true)` before `cyw_run()`. Do the signal processing on the other core.

If the other core reads a lot of data from flash, reading blocks becomes slower and blocks are lost. In a test with constant flash access, a Pico W at 125 MHz lost 37 % of the blocks and a Pico 2 W 4 %. This option keeps the functions that read from the chip in RAM; both boards then lost none:

```cmake
set(CYW_HOST_IN_RAM ON)                         # before including cyw43_fun.cmake
```
