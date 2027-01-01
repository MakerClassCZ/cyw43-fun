# Bluetooth without the vendor firmware

The Bluetooth side of the CYW43439 has its own processor and a baseband that sends, receives, hops and answers by itself. A program on that processor (loaded with `cyw_bt_load()`, no vendor firmware) only writes registers and reads events. This page gives the register sequence for each procedure. The registers are described in [registers.md](registers.md); the names below are the names there.

Example code:

- `examples/ble_bare`: Bluetooth LE advertising and a connection as the peripheral
- `examples/classic_bare`: classic Bluetooth inquiry scan, page scan and a connection as the peripheral
- `examples/classic_audio`: classic Bluetooth page and a connection as the central, repeated connections, 2 Mb/s packets with repeating, adaptive channels (AFH)

The other procedures have no example yet. [Status](#status) says what each one was checked against.

## Common

- Turn the radio block on first: `RADIO_WAKE |= 0x200`, wait 5 ms. Before that, an access to its registers can hang the bus.
- Events come in `RADIO_EVENTS`: `DONE` (a packet ended), `HEADER` (a header was received), `SENT` (the own packet or the automatic answer went out). Write the bits back to clear them.
- Classic Bluetooth counts time in ticks of 312.5 us (`BR_CLOCK`). A slot is 2 ticks, a frame 4 ticks (1.25 ms).
- Read `BR_CLOCK` before `BR_CLOCK_US`, `BR_PICONET_CLOCK` and `BR_PICONET_CLOCK_US`: that read takes the values of all of them. Without it they show the old ones.
- A received header is right when `BR_RESULT.HEADER` and `BR_HEADER.GOOD` are set and `BR_RESULT.HEADER_BAD` is not. Check all three before using its acknowledge bit.
- To move the native clock: `BR_SELECT = 0`, `BR_CLOCK_MOVE = 0`, wait 20 us, `BR_CLOCK_ADD_US` = microseconds (0 to 312), `BR_CLOCK_ADD` = ticks, `BR_CLOCK_MOVE = 5`, wait 50 us. To move it back by d microseconds: `BR_CLOCK_ADD = 0xfffffff` (one tick back), `BR_CLOCK_ADD_US` = 312 - d.

## Bluetooth LE

### One packet and its answer

One board sends a packet and listens. The board that hears it answers by itself 151 us after the end of the packet. Every other LE procedure builds on this.

1. `LE_CONTROL = 0x1306340` on the board that sends first, `0x1302140` on the board that answers.
2. `LE_ACCESS_ADDRESS`, `LE_CRC_START`: the same on both boards.
3. `LE_CHANNEL = 0x80 | (MHz - 2402)`, `LE_WHITEN_INDEX` = the channel index.
4. Data in `LE_SEND`, header and length in `LE_HEADER`. The answering board prepares its answer the same way before it listens.
5. To send: `LE_CLOCK.SEND = 1`, `LE_START = 0x80000005`. The packet starts at the next point of a free-running 1.25 ms grid. After `SENT` the chip listens for the answer.
6. To listen: `LE_CLOCK.SEND = 0`, `LE_LISTEN_TIME = 0xffffffff`, `LE_START = 0x80000085`.
7. On `DONE`: `LE_RESULT.GOOD` says whether the CRC was right, the data is in `LE_HEARD`. The header is in `LE_HEADER_NOW` from about 10 us after `HEADER` until the end of the packet.
8. To stop the radio: `LE_STOP = 0x60000`, `LE_START = 0`, `LE_STOP = 0x260000`. `LE_START = 0` alone does not stop the receiver, and a new channel then has no effect.

### Advertising, packet by packet

Send one packet per channel as above, with access address 0x8e89bed6, CRC start 0x555555 and channels 37, 38, 39 (2402, 2426, 2480 MHz). The program puts its own address in front of the data. After each `SENT`, listen 200 us for a connection request. This is what `examples/ble_bare` does.

### Advertising, a whole event at once

The chip sends the three packets on the three channels and answers scan requests by itself.

1. `LE_ADV_ADDRESS`, `LE_ADV_ADDRESS_HIGH`: the own address. The chip sends it in front of the data.
2. `LE_SEND`: the advertising data without the address. `LE_SEND_2`: the scan response data.
3. `LE_HEADER`: header of the advertisement in the low half, header of the scan response in the high half. Both lengths include the 6 bytes of the address.
4. `LE_ADV_CHANNELS = 0x80138c00`, `LE_WHITEN_INDEX = 0x800279a5`: channels 37, 38, 39 and their whitening.
5. `LE_CONTROL = 0xd300140`.
6. `LE_START = 0x8000000c`. The event takes about 2.2 ms. Repeat it every advertising interval.

Keep this order of the three channels.

### Scanning

1. `LE_CHANNEL`, `LE_WHITEN_INDEX`: one advertising channel.
2. `LE_LISTEN_TIME` = length of the scan window in microseconds.
3. `LE_START = 0x8000000f`, then `LE_CONTROL = 0xd3e4103`.
4. Every `DONE` with `LE_RESULT.GOOD` is an advertisement. `LE_HEARD` starts with the address of the advertiser.
5. At the end of the window: `LE_CONTROL = 0`, `LE_START = 0`. Then open the next window on the next channel.

This is a passive scan.

### Active scan

The chip answers an advertisement with a scan request by itself and receives the scan response.

1. `LE_ADV_ADDRESS`, `LE_ADV_ADDRESS_HIGH`: address of the device to ask. `LE_OWN_ADDRESS`, `LE_OWN_ADDRESS_HIGH`: the own address.
2. `LE_CHANNEL`, `LE_WHITEN_INDEX`: one advertising channel.
3. `LE_HEADER = 0xc03`: a scan request of 12 bytes. The chip fills in both addresses. Add 0x80 if the other device has a random address, 0x40 if the own one is random. The chip compares the 0x80 with the advertisement and stays silent when they differ.
4. `LE_LISTEN_TIME` = length of the scan window in microseconds.
5. `LE_START = 0x8000000e`, then `LE_CONTROL = 0xd324108`.
6. `DONE` with `LE_RESULT.GOOD` comes for the advertisement and again for the scan response; `SENT` in between is the request. Both packets start with the address of the advertiser, the data after it tells them apart.
7. End the window as in the passive scan.

To ask several devices in one scan, use the accept list.

### Accept list

The chip can choose the devices by itself, from a list of 128 addresses. Without it the program names one device in `LE_ADV_ADDRESS`.

1. For entry i (0 to 127) write `ACCEPT_LIST_LOW[i]` = the low four bytes of the address and `ACCEPT_LIST_HIGH[i]` = the two highest bytes + 0x20000. Add 0x10000 for a random address. An entry with the wrong address type does not match.
2. To empty an entry: `ACCEPT_LIST_LOW[i]` = i, `ACCEPT_LIST_HIGH[i]` = i + 0x100.
3. Turn the list on with another value of `LE_CONTROL`:

| State | `LE_CONTROL` | The list decides |
|---|---|---|
| Active scan (`0x8000000e`) | 0xd3e4103 | whom the chip asks |
| Connection request (`0x80000007`) | 0xd3e4103 | whom the chip connects to |
| Advertising event (`0x8000000c`) | 0xd3c0154 | whose scan request it answers |
| Advertising event | 0xd3c01c4 | whose connection request is accepted |
| Advertising event | 0xd3c0144 | both |

In the first two states the chip takes the address and its type from the advertisement: `LE_ADV_ADDRESS` and the 0x80 in `LE_HEADER` do not matter. With an empty list nothing goes out.

In an advertising event the chip does not answer the scan request of a device outside the list. The program still gets the packet, with `LE_RESULT.NOT_LISTED` set. For connection requests the program has to check this bit and ignore the request.

### A connection as the peripheral

Starts when a connection request (34 bytes, addressed to the own address) follows an advertisement. This is what `examples/ble_bare` does.

1. Stop the radio.
2. `LE_CLOCK.SEND = 0`, `LE_CONTROL = 0x1302140`, `LE_ACCESS_ADDRESS` and `LE_CRC_START` from the request, `LE_LISTEN_TIME = 0xffffffff`.
3. Put two packets in `LE_SEND` (sequence number 0 in its header) and `LE_SEND_2` (sequence number 1). The chip answers with one until the central acknowledges it, then with the other. It fills in the acknowledge bit itself.
4. Every connection event: set the channel, write `LE_START = 0x80000085` about 1 ms before the packet of the central is due, wait for `DONE`, stop the radio. The chip sends the answer.
5. The program counts the events, chooses the channels, takes the time of the next event from the time of the header, and refills the packet that was acknowledged.

### A connection as the central

The chip waits for the advertisement of one device and sends the connection request by itself.

1. `LE_ADV_ADDRESS`, `LE_ADV_ADDRESS_HIGH`: address of the device to connect to. `LE_OWN_ADDRESS`, `LE_OWN_ADDRESS_HIGH`: the own address.
2. `LE_SEND` and `LE_SEND_2`: the 22 bytes of the request after the two addresses (access address, CRC start, window size and offset, interval, latency, timeout, channel map, hop). The chip sends both addresses in front.
3. `LE_HEADER = 0x2205` in both halves: a connection request of 34 bytes. Add 0x80 if the other device has a random address, 0x40 if the own one is random.
4. `LE_STATE_SETUP = 0x85`, `LE_CLOCK.SEND = 0`, one advertising channel in `LE_CHANNEL` and `LE_WHITEN_INDEX`. Without `LE_STATE_SETUP` no request goes out.
5. `LE_LISTEN_TIME` = window in microseconds, `LE_START = 0x80000007`, `LE_CONTROL = 0xd324108`.
6. `SENT`: the request went out. Stop the radio.
7. `LE_CLOCK.SEND = 1`, `LE_ACCESS_ADDRESS` and `LE_CRC_START` as in the request, `LE_LISTEN_TIME = 0x68`.
8. Every connection event, the first one inside the window named in the request: set the channel, put the packet with the same header and data in both `LE_SEND` and `LE_SEND_2`, `LE_CONTROL = 0x1306340`, `LE_START = 0x80000005`. The answer of the peripheral arrives as in "One packet". Stop the radio.
9. The program keeps both sequence bits of the header: it repeats a packet until the answer acknowledges it, and acknowledges every answer with a good CRC.

**Keep bit 3 of `LE_CONTROL` (`ONLY_ADVERTISER`) set in step 5, or use the accept list.** Without either (0xd324100) the chip sends the request after an advertisement of any device nearby.

## Classic Bluetooth

### Setup

1. `BR_OWN_SYNC`: the sync word of the own address (computed in `examples/classic_bare/classic.c`), `BR_ADDRESS`, `BR_CLASS`.
2. `BR_INQUIRY_SYNC`: the sync word of the general inquiry address 0x9e8b33.
3. `BR_FHS_HEADER = 0x290`, `BR_PACKET_TABLE = 1` (basic rate), `BR_WINDOW = 11250`.

Every command below is given the same way: reset the state machine (set bit 31 of `BR_COMMAND`, wait 2 us, clear it, write 0), set `BR_HOP`, clear `BR_STATUS` and `RADIO_EVENTS`, set `BR_PICONET`, write `BR_COMMAND`.

### Inquiry scan and page scan

Being found and being called. This is what `examples/classic_bare` does.

1. `BR_SCAN_PHASE` = bits 16 to 12 of `BR_CLOCK`.
2. Inquiry scan: `BR_HOP = 0x64`, `BR_PICONET = 1`, `BR_COMMAND = 0x800600`. Page scan: `BR_HOP = 0x24`, `BR_COMMAND = 0x800300`.
3. The chip answers an inquiry or a page by itself; `BR_STATUS.ANSWERING` is set for about 1.9 ms. It can also stay set together with `DONE`; that is an answer too. Without an answer the window ends with `BR_STATUS.DONE`.
4. With `BR_INQUIRY_ANSWER.MORE` the answer to an inquiry is followed by one more packet, the name. Load it into `BR_SEND`, `BR_SEND_LENGTH` and `BR_SEND_HEADER` after the first `SENT`.
5. After a page, the FHS packet of the caller is in `BR_HEARD`, and the chip has set its clock offset (`BR_CLOCK_OFFSET`, `BR_CLOCK_USED`).

### A connection as the peripheral

After the page, with the FHS packet of the central. This is what `examples/classic_bare` does.

1. `BR_SELECT = 1`, `BR_PEER_UAP` and `BR_PEER_SYNC` from the FHS.
2. `BR_SEND_HEADER` = a NULL packet with the own LT_ADDR (from the FHS).
3. `BR_HOP = 0x25`, `BR_PICONET = 1`, `BR_COMMAND = 0x800100`. The chip hops and answers every packet addressed to it.
4. On `HEADER`: clear the acknowledge bit in `BR_SEND_HEADER` until the checksum of the packet is known.
5. On `DONE`: `BR_HEADER` and `BR_RESULT` describe the packet, `BR_HEARD` holds its data. Write `BR_SEND_HEADER` with the acknowledgement at once. Load own data into `BR_SEND` and `BR_SEND_LENGTH` when the previous packet was acknowledged.

### Inquiry and page

Finding and calling. `examples/classic_audio` calls the other board.

- Inquiry: `BR_TARGET_SYNC` = sync word of 0x9e8b33, `BR_INQUIRY_COUNT = 0xff`, `BR_HOP = 0x20`, `BR_PICONET = 0`, `BR_COMMAND = 0x800004`. Every `DONE` with an FHS packet and a good `BR_RESULT` is a device; its address is in `BR_HEARD`.
- Page: `BR_TARGET_SYNC` and `BR_TARGET_UAP` of the device, `BR_INQUIRY_ANSWER = 0x60` (the called device gets LT_ADDR 1), `BR_HOP = 0`, `BR_PICONET = 2`, `BR_COMMAND = 0x820000`. `BR_STATUS.ANSWERING` followed by `DONE` means the device answered.

Before every page after the first connection:

1. Make the clock of the connection equal to the own clock again: `BR_SELECT = 0`, `BR_CLOCK_USED = 0`, `LE_CLOCK = 0x84`, `LE_CLOCK = 0x86` for 700 us, `LE_CLOCK = 4`.
2. Put the phase of the native clock right. `BR_CLOCK_US` at the `DONE` of a page shows it: about 70 after a reset of the chip, 6 less after every page, and it moves with the native clock. It must be between 25 and 60; otherwise the other device answers the page but does not hear the connection. Move the clock by the difference to 45.

### A connection as the central

After the page. This is what `examples/classic_audio` does.

1. Reset the state machine and read `BR_CLOCK_US`. Move the native clock back by 4 ticks (`BR_CLOCK_ADD = 0xffffffc`, see [Common](#common)), because it is one frame ahead of what the page told the other device. In the same move add 81 - `BR_CLOCK_US` microseconds; 74 to 92 works. Remember the new phase for the next page.
2. `LE_CLOCK = 0x84` with `BR_SELECT = 0` (the `CENTRAL` bit).
3. `BR_HOP = 1`, `BR_SEND_HEADER = 0x689` (a POLL packet for LT_ADDR 1), `BR_PICONET = 0`, `BR_COMMAND = 0x800001`.
4. Write `BR_SEND_HEADER` again after every event, with the current sequence and acknowledge bits. With a single write only the first poll is answered. An acknowledgement is valid once: clear its bit after every `SENT`. Otherwise, when the next answer is not heard, the old bit confirms a packet that never arrived.
5. Received packets and own data work as in the connection as the peripheral.

### Role switch

Both sides first agree over LMP: `switch_req` with the instant, `slot_offset` from the device that becomes the central, then `accepted`. Set the feature bits for slot offset and role switch in the answer to the feature request, or the other side does not ask.

From the instant on, the new central sends its FHS packet in a slot of the old central, still with the old timing and on the old channels. The old central answers one slot later. Then both move to the new piconet.

**The old central, which becomes the peripheral:**

1. `BR_SWITCH_MODE = 0x18b`, `BR_SWITCH_SLOT = 0`. The `ANSWER` bit of `BR_SWITCH_MODE` makes the chip answer the FHS; the vendor firmware on the other side gives the switch up without that answer.
2. Two slots before the instant: clear `BR_STATUS` and `RADIO_EVENTS`, `BR_PICONET = 0`, `BR_COMMAND = 0x800008`.
3. The FHS arrives in the first slot of the central at or after the instant: `DONE`, type FHS, good `BR_RESULT`. Read `BR_CLOCK` at that event.
4. 1.3 ms after that `DONE`: `BR_COMMAND = 0x800000`.
5. Set the clock of the new piconet; the chip does not do it. With T = the native tick in which the FHS began (`BR_CLOCK` at its `DONE` minus 1), N = the clock in the FHS and s = the slot offset from the LMP message, the new clock at T is N plus (1250 - s) us:
   - Move the native clock by the part of (1250 - s - 20) us below one tick.
   - `BR_SELECT = 1`, `BR_PEER_UAP` from the FHS.
   - Load the offset N - T plus the whole ticks of (1250 - s - 20) us: `LE_CLOCK = 0`, `BR_CLOCK_USED` = the offset, `LE_CLOCK = 2` for 700 us, `LE_CLOCK = 0`.
6. About 1 ms later continue as in "A connection as the peripheral" from `BR_PEER_SYNC` on, with the LT_ADDR from the FHS and without a reset before the command.

**The old peripheral, which becomes the central:**

1. `BR_INQUIRY_ANSWER = 0x60`, `BR_FHS_HEADER = 0x290 | the own LT_ADDR in the old connection`.
2. At the instant: clear `RADIO_EVENTS`, `BR_PICONET = 1`, `BR_COMMAND = 0x800900`. The FHS goes out in the next slot of the central. Give the command at least 150 us before that slot: a command 100 to 125 us before it is lost, and a later one sends the FHS a frame later.
3. 1.2 ms later: `BR_COMMAND = 0x800000`.
4. Move the native clock forward by 4 ticks, or by 8 when the own slot offset is below about 235 us.
5. `LE_CLOCK = 0x84` with `BR_SELECT = 0`. 2.5 ms after the switch command: `BR_HOP = 1`, `BR_SEND_HEADER = 0x689`, `BR_PICONET = 0`, `BR_COMMAND = 0x800001`. Continue as in "A connection as the central" from step 4.

The limit of 235 us in step 4 is approximate. A slot offset within a few microseconds of it can end up on the wrong side, and the switch then fails.

### Sniff mode

The two sides are silent most of the time and meet only at the anchor points. The chip has no command for this: the program stops the connection after each anchor point and starts it again at the next one. The native clock keeps running in between, and it says when.

1. Agree on the interval and on the phase, see [below](#agreeing-on-sniff-mode). An anchor point is where the clock of the central modulo the interval equals the phase.
2. The central reads its own `BR_CLOCK`. The peripheral adds the clock offset to its own: `BR_CLOCK + BR_CLOCK_USED`, 28 bits, with `BR_SELECT = 1`.
3. To pause: `BR_COMMAND = 0x800000`.
4. Start 2 ticks before every anchor point, on both sides: clear `RADIO_EVENTS` and `BR_STATUS`, then
   - central: `BR_SEND_HEADER` = a POLL packet, `BR_COMMAND = 0x800001`;
   - peripheral: `BR_SEND_HEADER` = a NULL packet, `LE_LISTEN_TIME = 0x7a` (200 for an interval of 2.56 s), `BR_COMMAND = 0x800100`. Return to `LE_LISTEN_TIME = 0x58` after the first frame.
5. Exchange packets as in the running connection for 2 frames (the peripheral for the agreed number of attempts), or longer while there is data. Then pause again.
6. To leave sniff mode, give the command and do not pause any more.

**Clock correction.** The clocks of two boards drift apart, 13 us a second between the two measured, and the chip does not correct this in sniff mode. The peripheral does it in the program:

1. At the first anchor point with a packet, keep the time from the command to the first good `HEADER` as the reference. The time of `DONE` depends on the length of the packet.
2. At every later anchor point compare that time with the reference. Ignore a difference above 100 us: the first packet was missed and this is a later one.
3. When the packet came d microseconds early and d is above 7, move the native clock forward by d; when it came late, move it back (see [Common](#common)). Set `BR_SELECT = 1` again afterwards.

With an interval of 100 ms and 2 frames the radio is on for about 3 % of the time, with 1.28 s for 0.3 %.

#### Agreeing on sniff mode

With another device the two sides agree over LMP. Either side can ask. Times are in slots of 625 us.

| Message | Opcode | Data |
|---|---|---|
| `sniff_req` | 23 | flags (1 byte), phase, interval, attempts, timeout (2 bytes each) |
| `unsniff_req` | 24 | none |

1. The side that is asked answers with `accepted` and the opcode. Its `features` must have the bit for sniff mode set (byte 0, bit 7).
2. The anchor points are where (clock of the central >> 1) modulo the interval equals the phase. When bit 27 of the clock is 1, set bit 1 of the flags and calculate with that bit inverted.
3. Go to the next anchor point right after sending `accepted`. Do not wait for its acknowledgement: the other side may already be silent.
4. After `unsniff_req` is accepted, let the connection run without pauses.

#### Sleeping between the anchor points

The radio block and the CPU can both be off in the pause. The native clock stands still then, and the program puts the missing time back.

1. Wait for a change of `BR_CLOCK`. Note its value and the time from `TIMER1_VALUE` (1 MHz, counts down).
2. `RADIO_WAKE`: clear 0x200. The registers keep their values.
3. Set a timer to end about 2 ms before the connection has to start again and sleep: `cyw_timer()`, `cyw_sleep()`. The CPU slows down to 4 MHz by itself (`CLOCK.SLEEP_DIV`).
4. `RADIO_WAKE`: set 0x200, wait until `RADIO_SLEEP` is 0 and 50 us more.
5. Wait for a change of `BR_CLOCK` again. The missing time is the time passed minus the ticks passed * 312.5 us. Move the native clock by it (see [Common](#common)).
6. Load the clock of the connection, which did not move with it:
   - peripheral: `BR_SELECT = 1`, `LE_CLOCK = 0`, `BR_CLOCK_USED` = the clock offset, `LE_CLOCK = 2` for 700 us, `LE_CLOCK = 0`;
   - central: `BR_SELECT = 0`, `LE_CLOCK = 0x84`, `BR_CLOCK_USED = 0`, `LE_CLOCK = 0x86` for 700 us, `LE_CLOCK = 0x84`.

The load drops the part of the offset below one tick. The peripheral therefore adds it to its native clock in step 5 of the first pause: the difference (`BR_PICONET_CLOCK` - `BR_CLOCK` - the clock offset) * 312.5 us + `BR_PICONET_CLOCK_US` - `BR_CLOCK_US`, read before step 2. After that it takes a new reference for the clock correction.

Both are off for 92 % of the time with an interval of 100 ms and for 99 % with 1.28 s. The current was not measured.

### A fixed channel

`BR_FIXED.ENABLE = 1` turns the hopping off. The state machine then transmits on `BR_FIXED_SEND` and listens on `BR_FIXED_LISTEN` (both MHz - 2402). The vendor test commands use this: the transmit test with the connection command of the central, the receive test with the one of the peripheral.

### Voice packets

Sound between two own boards: one HV3 packet of 30 bytes each way in every frame, 24000 bytes a second in each direction. HV3 has no checksum and is not repeated; about 1 packet of 100 is lost or damaged on the desk. Both boards:

1. Before the page: `BR_PACKET_TABLE = 4`, `SCO_LENGTH = 0x1e001e`, `SCO_CODEC_SELECT = 0x3f73ffff`.
2. Connect as above. A connection of two own boards needs no LMP messages.
3. On `SENT`: `SCO_REWIND = 1`. The received packet then starts at `SCO_VOICE`.
4. On `DONE` with a good header of type 7 (HV3): read 30 bytes from `SCO_VOICE`, in words.
5. Right after that: `SCO_REWIND = 1`, write the next 30 bytes to `SCO_VOICE` in words, `BR_SEND_HEADER = 0x49b8 | LT_ADDR`. The central does this after every `DONE`, the peripheral after every voice packet it heard.
6. The peripheral puts a NULL header (`0x180 | LT_ADDR`) into `BR_SEND_HEADER` after every `DONE` without a voice packet.

### Packet types and EDR

`BR_SEND_HEADER` holds the packet type in bits 6:3 and a second code for the same packet in bits 13:10. Both have to fit, and both sides need the same `BR_PACKET_TABLE`, written before the page.

| Packet | Slots | Most bytes | Type (6:3) | Code (13:10) | `BR_PACKET_TABLE` |
|---|---|---|---|---|---|
| DM1 | 1 | 17 | 3 | 3 | any |
| DH1 | 1 | 27 | 4 | 4 | 1 |
| DM3 | 3 | 121 | 10 | 5 | 1 |
| DH3 | 3 | 183 | 11 | 6 | 1 |
| DM5 | 5 | 224 | 14 | 5 | 1 |
| DH5 | 5 | 339 | 15 | 6 | 1 |
| 2-DH1 | 1 | 54 | 4 | 9 | 0 |
| 2-DH3 | 3 | 367 | 10 | 10 | 0 |
| 2-DH5 | 5 | 679 | 14 | 11 | 0 |
| 3-DH1 | 1 | 83 | 8 | 12 | 0 |
| 3-DH3 | 3 | 552 | 11 | 13 | 0 |
| 3-DH5 | 5 | 1021 | 15 | 14 | 0 |

1. Data in `BR_SEND`, `BR_SEND_LENGTH` = length << 3 | 4 | LLID.
2. `BR_SEND_HEADER` = code << 10 | SEQN << 9 | ARQN << 8 | 0x80 | type << 3 | LT_ADDR. The chip makes the frame longer for 3 and 5 slots by itself.
3. The other side finds the length in `BR_RESULT.LENGTH` and the data in `BR_HEARD`.

With another device, agree on the packet types over LMP first.

### Data longer than 128 bytes

The program can write `BR_SEND` and read `BR_HEARD` itself only up to 128 bytes. For more, channel 0 of the DMA moves the data. Set `DMA_CONFIG = 1` once.

To send, before every transmission:

1. `BR_DATA_PATH = 6`, `DMA_CHANNEL = 0x28c6`.
2. `DMA_FROM` = the buffer, `DMA_TO = 0x370400` (`BR_SEND`), `DMA_NEXT = 0`, `DMA_CONTROL = 0x8c492000`.
3. `DMA_CHANNEL = 0x28c7`, then `BR_SEND_LENGTH` and `BR_SEND_HEADER` as usual.
4. After `SENT`: `DMA_CHANNEL = 0x28c6`, `BR_DATA_PATH = 3`. Do all of it again when the packet was not acknowledged.

To receive, before the connection and again after every packet:

1. `BR_DATA_PATH = 1`.
2. `DMA_FROM = 0x370000` (`BR_HEARD`), `DMA_TO` = the buffer, `DMA_NEXT = 0`, `DMA_CONTROL = 0x8c492ff8`, `DMA_CHANNEL = 0x30c7`.
3. On `DONE` the data is in the buffer.

### Signal strength and transmit power

- Signal strength: read `RADIO_RSSI.DBM` at the `DONE` of a packet. It is a signed number of dBm.
- Transmit power: `BR_POWER.CONNECTION` for the packets of a connection, `BR_POWER.SEARCH` for inquiry and page. 0 is the strongest, 7 is about 30 dB weaker.

### Leaving channels out (AFH)

1. `BR_AFH_MAP` (three registers): one bit for every allowed channel, 0 to 78.
2. `BR_AFH_COUNT` and `BR_AFH_COUNT_2` = the number of bits set.
3. `BR_AFH = 0x61`.

Do this on both sides after the page and before the connection command; with AFH on, the page itself fails. In a running connection with another device the map comes in the LMP message `set_AFH`, which also says from which clock on it applies.

To change the map during a connection, turn AFH on with all 79 channels at its start. Then agree on a frame (clock of the central >> 2) from which the new map applies. Both sides write the map and both counts in the frame before it: the central after `DONE`, the peripheral after `SENT`. The peripheral gets the clock of the central as `BR_CLOCK + BR_CLOCK_USED`. Before the next page write 0x60 to `BR_AFH` and 0 to both counts.

## Status

The procedures ran on a Pico W, a PicoPad or both; the three examples also on a Pico 2 W.

| Procedure | Checked against |
|---|---|
| LE: one packet and its answer | a second board with the same program |
| LE: advertising and connection as the peripheral (`ble_bare`) | a PC with Windows 10, an iPhone |
| LE: advertising, a whole event at once | the vendor firmware scanning |
| LE: scanning, passive and active, public and random addresses | the vendor firmware advertising |
| LE: connection as the central, public and random addresses | the vendor firmware |
| LE: accept list | the vendor firmware |
| Classic: inquiry scan, page scan, connection as the peripheral (`classic_bare`) | a PC with Windows 10, an iPhone (connection only) |
| Classic: inquiry, page, connection as the central | `classic_bare`, the vendor firmware |
| Classic: role switch, both directions | a second board without firmware, the vendor firmware |
| Classic: voice packets | a second board with the same program |
| Classic: sniff mode as the central and the peripheral, 100 ms to 2.56 s | the vendor firmware |
| Classic: sleeping in sniff mode, 100 ms to 1.28 s | the vendor firmware |
| Classic: all packet types of the table, long data, AFH | a second board with the same program |
| Classic: repeated connections as the central, acknowledged 2 Mb/s data both ways, changing the channels during a connection (`classic_audio`) | a second board with the same program |
| Classic: signal strength, transmit power | a second board, the vendor firmware |
| Classic: a fixed channel | the vendor transmit and receive tests on two boards |

The iPhone was an iPhone 18 Pro with iOS 27.2.1. No Android phone was tried yet.

Not done:

- Pairing and encryption, in both kinds of Bluetooth.
- Bluetooth LE: 2 Mb/s, extended advertising.
- Classic Bluetooth: an audio link (SCO) negotiated over LMP, as a headset needs it; hold and park mode.
- Sleep of the whole chip with the crystal off.
