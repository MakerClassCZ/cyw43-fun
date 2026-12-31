# ExpressLRS receiver

![Screen with made-up data](../../docs/img/elrs.png)

Receives the packets of an [ExpressLRS](https://www.expresslrs.org) 2.4 GHz transmitter with a Pico W and shows stick positions, switches, link quality and the last changes. No LoRa chip is needed: the Wi-Fi radio of the CYW43439 delivers samples and its CPU decodes them.

**Not a receiver for flying.** It has no failsafe and no outputs for servos or a flight controller, and it was not tested for range or reliability. It only listens and never answers, so the transmitter shows no telemetry.

## Usage

- `elrs.uf2` prints on USB, for any Pico W or Pico 2 W.
- `elrs_picopad.uf2` also uses the display of a [PicoPad](https://picopad.eu).

Set the transmitter to ExpressLRS 3.x, packet rate 250 Hz. Binding is not necessary. The receiver waits on channel 41 for a SYNC packet, which comes about every 1.3 s, and then finds the hop order, usually in less than a second. If several transmitters are on, it follows the first one it hears.

On the display, the left square shows channels 4 and 3, the right one channels 1 and 2. The percentage is the share of the last 100 expected packets that arrived. Up and down change the gain, Y switches to made-up data.

Commands over USB, one per line:

| | |
|---|---|
| `state` | counters |
| `gain 0` to `gain 7` | 3 dB per step, 3 at the start |
| `demo` | made-up data on and off |
| `log` | one line per packet slot: ms, channel, hop position, packet counter, received, dBm, quality |
| `packets` | the same with the packet contents |
| `quiet` | no periodic output |
| `shot` | the display as text |

`packets` prints part of the binding ID of the transmitter. Do not publish it.

## What works

Tested with a RadioMaster Pocket and both boards, also from another floor.

- LoRa mode 250 Hz with Wide switches. Hybrid switches are implemented but not tested.
- Not supported: other packet rates, the FLRC and FSK modes, and telemetry. The decoder also handles the signals of 150 Hz and 500 Hz, tested only on a PC; the receiver does not use them.

## How it works

Everything runs in the Wi-Fi chip, so it makes no difference whether the Pico has an RP2040 or an RP2350.

- `pick.psm`: the PSM reads four samples per LoRa chip from the 40 MS/s ring buffer and adds them up. This takes 30 % of its time at 160 MHz.
- `lora.c`: removes the chirp, runs a 64-point FFT per symbol, corrects carrier and timing, and decodes with soft decisions.
- `elrs.c`: checksum, sticks, and the hop order. The part of the binding ID that sets the order is not sent completely, which leaves 128 possible orders. The receiver always listens where most of the remaining ones agree. Packets that leak in from other channels are recognized by their carrier offset or by being 20 dB weaker, and do not count for the hop order.
- `radio.c`: timing and tuning. Changing the channel takes less than 0.1 ms, the pause between packets is 0.67 ms.
- `main.c`, `view.c`, `screen.c`: the Pico side.

`lora.c` and `elrs.c` are plain C. `python tests/elrs.py` compiles and tests them on a PC.

This is an independent implementation. It contains no ExpressLRS code and is not affiliated with that project. The display driver and font come from [`picopad`](../picopad), the font is under the SIL Open Font License, see [LICENSE-Terminus.txt](../picopad/LICENSE-Terminus.txt).
