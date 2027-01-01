# LTE cell information

Finds LTE cells in band 7 (2620 to 2690 MHz) and reads their broadcast messages: cell number, channel width, number of antennas, and from SIB1 the network (country and operator code), tracking area and cell identity. Works with a Pico W or Pico 2 W and its board antenna. The board only receives. It records, the PC decodes.

## Usage

1. Flash `sdr.uf2` from [Releases](https://github.com/MakerClassCZ/cyw43-fun/releases) (0.3.0 or newer) or build [examples/sdr](../sdr), and put the board at a window.
2. Install `pyserial` and `numpy` on the PC (Python 3.10 or newer).
3. Run `python examples/lte/lte.py PORT`.

```
2670.0 MHz: cell number 88 (PCI), 16 sigma
  channel width 20 MHz, 4 antennas (MIB, 43 sigma)
  received 19 of 19 pieces, crystal +3.81 ppm
  network 001-01, area 1234, cell 1234567
  (base station 4822, sector 135), band 7
```

Searching the band takes about 3.5 minutes, reading a 20 MHz channel 3 minutes or more. If you know the middle frequency of a channel, skip the search with `python examples/lte/lte.py PORT 2670`. Phone apps that show the cell usually give the EARFCN: the frequency is 2620 + (EARFCN - 2750) / 10 MHz.

| Option | |
|---|---|
| `--range 2620 2690` | search only this range |
| `--seconds 6` | length of each record. Longer ones help with weak signals |
| `--save FOLDER` | keep the records. `python examples/lte/lte.py FOLDER 2670` decodes them again |

## How it works

The board streams 1 MHz of the spectrum without gaps, 2 bits each for I and Q. An LTE channel is up to 20 MHz wide, but the station repeats SIB1 unchanged every 80 ms. The program therefore records the channel in pieces of 1 MHz, one after another, and combines them.

1. The synchronization signals give the time and the cell number, the MIB gives the channel width and the frame number.
2. The pilots of each piece give the exact start of a frame and the state of the radio channel, which changes within about 10 ms.
3. The symbols of all repetitions are added up. This makes a signal readable that is 20 dB below the noise.
4. The control channel tells where SIB1 is. A checksum (CRC) confirms the message.

The crystal of the board drifts as it warms up, by 0.25 ppm in 5 minutes in one test. The station is much more accurate, so the program returns to the middle of the channel after every 5 pieces, measures the error there and interpolates it for the others.

| File | |
|---|---|
| `lte.py` | recording, search, the order of the steps |
| `phy.py` | synchronization, pilots, transmit diversity, mapping of the channels |
| `coding.py` | convolutional and turbo code, MIB, control messages, SIB1 |

The code is written from the 3GPP specifications TS 36.211, 36.212, 36.213 and 36.331.

## Test results

With one station (2670 MHz, 20 MHz channel, 4 antennas) and a Pico 2 W under a window, about 21 dB below the noise per subcarrier:

- One complete run with search took 6.5 minutes. Two more runs with the known frequency took 3 minutes each. All three read SIB1 in the first round.
- The signal strength changed a lot within minutes. When it was weakest, 4 of 19 pieces were not received in one round.
- Inside the room, away from the window, nothing was received.

The decoder was also checked with signals of 3, 10 and 20 MHz with 1, 2 and 4 antennas, made with srsRAN 4G. On a Pico W, the recording was tested without lost samples, but not with an LTE signal.

## Limitations

- Band 7 only (FDD, normal cyclic prefix). Most LTE bands are outside the tuning range of the chip.
- No user data: phone traffic is encrypted and not repeated, so it cannot be received this way.
- A cell can be missed when its signal fades during the search. Try again, or try another place at the window.
- Overclocks the Wi-Fi CPU to 160 MHz.
