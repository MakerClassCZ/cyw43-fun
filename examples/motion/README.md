# Motion detection

Detects moving people with one Pico W or Pico 2 W and an ordinary Wi-Fi access point. A person who moves changes the reflections of the radio signal in the room. The board does not join the network and needs no password.

## Usage

1. Flash `motion.uf2` and open the USB serial port. The board looks for networks for 5 seconds and lists them.
2. Type the number of your network and press Enter. Use your own access point.
3. Nobody should move for the next 10 seconds: the detection limit is derived from this time.

The board then prints the change of the signal five times per second. The LED is on while it is above the limit.

| Command | |
|---|---|
| `3` | measure with network 3 of the list |
| `t 4.5` | set the limit to 4.5 % |
| `q` | derive the limit again, 10 seconds without movement |
| `n` | look for networks again |
| Enter | show the list |

## How it works

100 times per second, `csi.c` sends an RTS (request to send, 20 bytes at 6 Mb/s) to the access point. Its hardware answers with a CTS after 10 us, also to a board that is not connected. This takes about 1% of the air time of the channel. From the training symbols of the CTS, the chip calculates the channel response (channel state information, CSI): amplitude and phase of 52 subcarriers.

`motion.c` runs on the Pico and measures how much the amplitudes change within the last 100 responses. To use the CSI for something else, read `csi_t` from the queue `responses`.

## Test results

One room, one access point at -62 dBm, 105 seconds, alternating 15 seconds of walking and 15 seconds of standing still:

- About 85 of 100 requests per second were answered.
- Walking changed the signal by 8 to 26%, typically 17%. Without movement it was typically below 1.3%, with one short peak of 5%.
- With the limit derived from the first quiet period, walking was detected all the time. One of the three later quiet periods had a false alarm of about one second.

These numbers come from a recording that was evaluated with `motion.c` on a PC. The example itself was tried by walking and standing still next to a Pico W; on a Pico 2 W, the list of networks and the measurement were checked.

## Limitations

- People in other rooms can be detected too if they are near the path between the board and the access point.
- Detection through walls, small movements and other access points have not been tested. An access point that does not answer an RTS from an unknown device cannot be used.
- The board cannot use Wi-Fi at the same time.
