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
cyw_check(cyw_stream_listen(2440000000, 3, &result)); // Hz, gain 0 to 7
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
| `cyw_stream_listen(hz, gain, &result)` | tune and start the stream, 2301 to 2860 MHz, gain 0 to 7 in 3 dB steps. Sample numbers start from 0 |
| `cyw_stream_pop_blocks(to, most)` | read received blocks. The chip stores 48 blocks, 12 ms |
| `cyw_stream_tune_at(sample, hz, &result)` | change the frequency when this sample arrives, or immediately if it already has. `CYW_E_BUSY` if the previous change is still waiting |
| `cyw_stream_stop()` | stop |
| `cyw_stream_read_health(&health)` | counters of delays and lost blocks, see [cyw_stream_types.h](cyw_stream_types.h) |

`blocks[i].sample` is the number of the first sample in the block and also its time in microseconds. Numbers stay correct over lost blocks and frequency changes.

## Changing the frequency

The receiver leaves the old frequency up to 16 samples after the requested one and receives on the new one at most 60 samples after it. The samples in between are set to zero and counted in `silent`. Request the change at least 2 ms ahead. Tested with 500 changes per second.

For an immediate change, pass the sample number of the latest block you received. The call returns the tuning result. For a future change, check `health.error` afterwards. A failed change stops the stream.

## Speed

A block arrives every 256 us. No overclocking is needed to read them:

| | Pico W, 125 MHz | Pico 2 W, 150 MHz |
|---|---|---|
| `cyw_stream_pop_blocks()`, per block | 168 us | 132 us |
| the same while the other core reads from flash all the time | 209 us | 183 us |
| CPU time when reading in two steps | 33 us | 18 us |

`cyw_stream_pop_blocks()` waits until the data has arrived. To use that time, read in two steps:

```c
int n = cyw_stream_pop_start_blocks(blocks, 2);     // returns at once
while (n > 0 && !cyw_pop_ready())
    draw_something();
if (n > 0)
    n = cyw_stream_pop_finish_blocks();             // now n blocks are valid
```

It returns 3 blocks at most. If you change the system clock, do it before `cyw_run()`.
