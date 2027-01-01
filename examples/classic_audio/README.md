# Sound over classic Bluetooth without vendor firmware

One board sends a tune, the other plays it on a speaker. They are connected with classic Bluetooth, without the Bluetooth firmware of the chip. Data goes both ways at the same time: a button on the playing board sends a tone back, and the LED of the first board lights up.

Headphones and phones cannot connect: there is no pairing, no encryption and no audio profile (A2DP). For those use BTstack, see `examples/bluetooth`.

## Hardware

Two boards, each a Pico W or a Pico 2 W. The playing one needs:

| GPIO | |
|---|---|
| 15 | sound (PWM), for the input of a small amplifier with a speaker. Do not connect a speaker or headphones directly to the pin |
| 7 | optional button to GND: sends the tone while pressed |
| 6 | optional button to GND: speaker off and on |

These are also the pins of the speaker and of the buttons A and B on the PicoPad, so it can play without any wiring. Other pins: `-DCLASSIC_AUDIO_SPEAKER=`, `-DCLASSIC_AUDIO_BUTTON=`, `-DCLASSIC_AUDIO_MUTE=` for cmake.

Without a speaker, the LED of the playing board shows the tune.

## Usage

Build the examples and flash `classic_audio_send.uf2` to one board and `classic_audio_play.uf2` to the other. They connect by themselves, and again after a lost connection. The LED of each board is on while it hears something.

Both print their state on USB once a second:

```
connected (1), 49 channels, sent 3473, repeated 34, frames 5561, lost 31, damaged 17, gaps 0, 104 ms buffered, 0 skips
```

- `frames`: times when a packet of the other board was due. In `lost` ones nothing was heard, `damaged` ones had a wrong checksum.
- `gaps`: packets that never arrived. It should stay 0.
- `skips`: how often the sound ran out.

Key `a` on the sending board switches between all 79 channels and only the good ones.

## How it works

- `link.c` on the Bluetooth CPU: the connection, repeating, choosing channels. For it the data is just bytes.
- `board.c` on the Wi-Fi CPU: the shared data and the LED.
- `main.c` on the Pico: makes the tune and the tone, passes the sound on.
- `player.c` on the Pico: plays it with PWM and DMA.

**Connection.** The sending board is the central. It calls (pages) the other one at a fixed address until it answers. Link messages (LMP) are not used.

**Packets.** The sound has 24000 samples a second with 8 bits. 48 samples go into one 2-DH1 packet (2 Mb/s). Both boards can send a packet every 1.25 ms, the sound needs 500 of these 800 packets a second. The rest is for repeating: a packet is sent again until the other board acknowledges it.

**Channels.** Bluetooth hops over 79 channels, and Wi-Fi nearby disturbs some of them. Both boards count the losses on each channel. The central leaves out the bad ones for a minute, but always keeps at least 20. It tells the other board the new list and the frame from which it applies, because both have to change at the same moment.

**Playing.** About 0.1 s of sound waits in a buffer, so repeated packets are not heard. The clocks of the two boards differ slightly; the player adds or leaves out half a sample now and then.

The register sequences are described in [docs/bluetooth.md](../../docs/bluetooth.md).

To send your own data, write bytes into `send` and raise `in`, as `main.c` does. The chip sends them in blocks of 48. They arrive complete and in order as long as the connection lasts.

## Test results

Tested with a Pico W, a Pico 2 W and a PicoPad in a room with Wi-Fi networks:

- No packet missing in 6 minutes, 385 000 packets in both directions. 6 % were sent again because of interference.
- Reconnects in about 1.5 s after a lost connection.
- The speaker was tried with the PicoPad. Range was not measured.

## Limitations

- Anybody nearby can listen: no pairing and no encryption.
- One pair in a room. For another pair change `LAP_CENTRAL` and `LAP_CALLED` in `link.c`.
- Sound is lost while the boards are not connected.
