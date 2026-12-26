# Registers of the CYW43439

Made by `tools/gen_regs.py` from `regs/registers.csv`; correct mistakes there. Broadcom and Infineon do not document any of this, so each line says how it is known:

- **measured**: seen to work this way on a board
- **public**: from public source code or the datasheet, used here
- **code**: read from code that runs in the chip, not tested alone
- **guess**: a guess

"PicoPad" is one board with a Pico W module; the names are ours unless the source is public. `f` is the carrier in MHz.

## Bus, function 0

The registers of the bus interface itself. The library sets them, there is no call for them.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x0 | `BUS_CONTROL` |  |  | word length, byte order, speed, interrupt polarity, wake-up | public | datasheet; cyw43-driver |
| 0x1 | `RESPONSE_DELAY` |  |  | bytes between command and data on function 0 | public | datasheet |
| 0x4 | `INTERRUPT` |  |  | error and interrupt flags; write 1 to clear | public | datasheet |
| 0x4 | `INTERRUPT` | 0 | NO_DATA | the data of a read were not ready | public | datasheet |
| 0x4 | `INTERRUPT` | 7 | F1_OVERFLOW | the last write to function 1 came too fast | public | datasheet |
| 0x8 | `STATUS` |  |  | bus status | public | datasheet |
| 0x8 | `STATUS` | 0 | NO_DATA | the data of a read were not ready | public | datasheet |
| 0x8 | `STATUS` | 2 | OVERFLOW | the last write came too fast | public | datasheet |
| 0x14 | `TEST` |  |  | reads 0xFEEDBEAD when the bus works | public | datasheet |
| 0x1d | `RESPONSE_DELAY_F1` |  |  | padding bytes before the data of a function 1 read | public | cyw43-driver |

## Bus, function 1, above the window

Window into the chip and clock requests. The library sets them.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x1000a | `WINDOW_LOW` |  |  | address bits 15:8 of the 32 KB window, only bit 7 counts | public | cyw43-driver |
| 0x1000b | `WINDOW_MID` |  |  | address bits 23:16 | public | cyw43-driver |
| 0x1000c | `WINDOW_HIGH` |  |  | address bits 31:24 | public | cyw43-driver |
| 0x1000e | `CLOCK_CSR` |  |  | clock requests and state | public | cyw43-driver |
| 0x1000e | `CLOCK_CSR` | 3 | ALP_REQ | ask for the slow clock (crystal) | public | cyw43-driver |
| 0x1000e | `CLOCK_CSR` | 4 | HT_REQ | ask for the fast clock (PLL) | public | cyw43-driver |
| 0x1000e | `CLOCK_CSR` | 6 | ALP_ON | slow clock runs | public | cyw43-driver |
| 0x1000e | `CLOCK_CSR` | 7 | HT_ON | fast clock runs | public | cyw43-driver |

## Cores

Base addresses. Every core also has a wrapper 1 MB higher.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x18000000 | `CC_BASE` |  |  | chipcommon and PMU, wrapper at 0x18100000 | public | cyw43-driver |
| 0x18001000 | `MAC_BASE` |  |  | d11: MAC, and the way to PHY and radio, wrapper at 0x18101000 | public | Nexmon |
| 0x18002000 | `SDIO_BASE` |  |  | host interface, wrapper at 0x18102000 | public | cyw43-driver |
| 0x18002040 | `SDIO_MAILBOX` | 1 | INT_ACK | the host interrupts the Wi-Fi firmware; it does nothing more than wake up | measured | brcmfmac (sdio.c of Linux); Pico 2 W |
| 0x18003000 | `CM3_BASE` |  |  | the Cortex-M3, wrapper at 0x18103000 | public | cyw43-driver |
| 0x18004000 | `SOCSRAM_BASE` |  |  | RAM, ROM and ROM patches, wrapper at 0x18104000 | public | cyw43-driver |
| 0x18100000 | `CC_WRAP` |  |  | wrapper of chipcommon | public | cyw43-driver |
| 0x18101000 | `MAC_WRAP` |  |  | wrapper of the MAC | public | cyw43-driver |
| 0x18103000 | `CM3_WRAP` |  |  | wrapper of the CPU | public | cyw43-driver |
| 0x18104000 | `SOCSRAM_WRAP` |  |  | wrapper of the memory | public | cyw43-driver |

## Wrapper of a core

Add to `..._WRAP`, for example `CM3_WRAP + AI_RESETCTRL`.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x408 | `AI_IOCTRL` | 0 | CLOCK | core clock on | public | cyw43-driver |
| 0x408 | `AI_IOCTRL` | 1 | FORCE | clock forced through all of the core | public | cyw43-driver |
| 0x408 | `AI_IOCTRL` | 2 | PHY_CLOCK | MAC core only: PHY clock on | code | rom 0x84f11c |
| 0x408 | `AI_IOCTRL` | 3 | PHY_RESET | MAC core only: PHY held in reset | code | rom 0x84f11c, 0x84e5b8 |
| 0x408 | `AI_IOCTRL` | 7:6 | WIDTH | MAC core only: channel width, 0 = 10, 1 = 20, 2 = 40 MHz | code | rom 0x84d178 |
| 0x800 | `AI_RESETCTRL` | 0 | RESET | core in reset | public | cyw43-driver |

## Chipcommon

Direct: `cyw_r32()` on the host, `REG32()` in the chip.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x18000000 | `CC_CHIP_ID` | 15:0 | ID | 43439 (0xa9af) | measured | PicoPad; brcmsmac |
| 0x18000000 | `CC_CHIP_ID` | 19:16 | REV | chip revision (5 on the PicoPad) | measured | PicoPad; brcmsmac |
| 0x18000060 | `CC_GPIO_IN` |  |  | level of the GPIO pins of the chip; on a Pico W 0 = LED, 1 = power supply mode, 2 = USB power | measured | PicoPad; brcmsmac |
| 0x18000064 | `CC_GPIO_OUT` |  |  | output level | measured | PicoPad; brcmsmac |
| 0x18000068 | `CC_GPIO_OE` |  |  | output enable | measured | PicoPad; brcmsmac |
| 0x1800006c | `CC_GPIO_CONTROL` |  |  | who drives the pin; 0 = the two registers above | public | brcmsmac |
| 0x18000c40 | `CC_PIN_GROUP` |  |  | which 8 pins CC_PIN_FUNCTION is about: 0 = pins 0 to 7, 1 = the next ones | measured | Pico 2 W; bcmdhd (gci_indirect_addr) |
| 0x18000e00 | `CC_PIN_FUNCTION` |  |  | what the pins are connected to, 4 bits per pin; 1 = the GPIO registers. After a reset it is 0 and the LED stays dark, whatever the GPIO registers say | measured | Pico 2 W; bcmdhd (gci_chipctrl) |
| 0x18000c7c | `CC_BT_CTRL` | 8 | AWAKE | the Bluetooth firmware is awake | public | cybt_shared_bus of pico-sdk; PicoPad |
| 0x18000c7c | `CC_BT_CTRL` | 24 | FW_READY | the Bluetooth firmware runs, about 0.29 s after its start | public | cybt_shared_bus of pico-sdk; PicoPad |
| 0x18000d68 | `CC_BT_BUFFER` |  |  | address of the packet buffer in the Wi-Fi RAM; write it before the Bluetooth firmware starts | public | cybt_shared_bus of pico-sdk; PicoPad |
| 0x18000d6c | `CC_BT_HOST_CTRL` | 1 | DATA_VALID | change it after a packet is written or read | public | cybt_shared_bus of pico-sdk; PicoPad |
| 0x18000d6c | `CC_BT_HOST_CTRL` | 17 | WAKE_BT | keep the Bluetooth firmware awake | public | cybt_shared_bus of pico-sdk; PicoPad |
| 0x18000d6c | `CC_BT_HOST_CTRL` | 24 | HOST_READY | the host may be sent packets | public | cybt_shared_bus of pico-sdk; PicoPad |
| 0x180001e0 | `CC_CLOCK` | 1 | REQ | ask for the fast clock; without it the clock of the Wi-Fi CPU stops while it sleeps (wfi), and its SysTick timer with it | measured | PicoPad |

## Power and clocks

Direct.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x18000600 | `PMU_CONTROL` | 10 | PLL_UPDATE | take over new PLL values; works only before the PLL starts | measured | PicoPad; field name from the public sbchipc.h |
| 0x18000614 | `PMU_TIMER` |  |  | counts the internal slow oscillator: about 33 kHz +-30 % (datasheet), 34.8 kHz on one Pico 2 W; not for measuring time | measured | Pico 2 W; datasheet |
| 0x18000618 | `PMU_MIN_RES` |  |  | resources that always run | public | brcmsmac |
| 0x1800061c | `PMU_MAX_RES` |  |  | resources that may run. 0x7fffffff = everything | measured | PicoPad |
| 0x1800061c | `PMU_MAX_RES` | 20 | PHY_A | needed for the PHY clock | measured | PicoPad |
| 0x1800061c | `PMU_MAX_RES` | 21 | PHY_B | needed for the PHY clock | measured | PicoPad |
| 0x1800061c | `PMU_MAX_RES` | 28 | HT_START | needed for the fast clock | measured | PicoPad |
| 0x1800061c | `PMU_MAX_RES` | 29 | HT_AVAIL | needed for the fast clock | measured | PicoPad |
| 0x1800061c | `PMU_MAX_RES` | 30 | MACPHY_CLOCK | needed for the PHY clock | measured | PicoPad |
| 0x18000660 | `PMU_PLL_ADDR` |  |  | selects one of the PLL control words | public | brcmsmac |
| 0x18000664 | `PMU_PLL_DATA` |  |  | words 4 and 5 hold the dividers of the 960 MHz oscillator, one byte each. Word 4: bits 7:0 the Wi-Fi CPU, 15:8 the buses and the MAC. With all of them at 5 the receiver fails | measured | PicoPad; Pico 2 W |

## Memory

Direct.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x18004010 | `SOCSRAM_BANK_INDEX` |  |  | selects a RAM bank for BANK_PDA | public | cyw43-driver |
| 0x18004028 | `SOCSRAM_PATCH_CONTROL` | 31 | ON | ROM patches: 8-byte pieces of ROM are read from RAM instead. Off after power-up, the Wi-Fi firmware turns it on | measured | PicoPad; firmware 0x17016 |
| 0x1800402c | `SOCSRAM_PATCH_BASE` |  |  | address of the replacements in RAM | code | firmware 0x1702a |
| 0x18004030 | `SOCSRAM_PATCH_INDEX` |  |  | line of the patch table, bit 31 = busy | code | firmware 0x16ff4 |
| 0x18004034 | `SOCSRAM_PATCH_LINE` |  |  | content of the line | code | firmware 0x16ff4 |
| 0x18004044 | `SOCSRAM_BANK_PDA` |  |  | power-down of the selected bank; 0 = keeps running | public | cyw43-driver |

## MAC (d11)

Direct, after `cyw_radio_start()`. Before it the core is in reset and an access from the chip stops the bus until the next `cyw_up()`.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x18001120 | `MAC_CONTROL` |  |  | MAC control; 0x04000400 after reset | code | rom 0x84d844 |
| 0x18001120 | `MAC_CONTROL` | 1 | RUN | the PSM runs; see `cyw_psm.h` | measured | PicoPad |
| 0x18001120 | `MAC_CONTROL` | 2 | FROM_START | the PSM goes to its first instruction; set it together with RUN, then only RUN | measured | PicoPad |
| 0x18001120 | `MAC_CONTROL` | 8 | SHARED | switches the shared memory of the PSM on | measured | PicoPad |
| 0x18001128 | `MAC_INTSTATUS` | 0 | SUSPENDED | the MAC microcode has stopped itself | code | rom 0x84ff44 |
| 0x18001130 | `MAC_SAMPLE_ADDR` |  |  | byte address in the sample memory (8192 words, normally MAC templates and transmit queues). The capture and the player share it | measured | PicoPad |
| 0x18001134 | `MAC_SAMPLE_DATA` |  |  | a read returns one word and moves the address on; 15.6 to 20 CPU cycles | measured | PicoPad |
| 0x18001160 | `MAC_MEM_ADDR` |  |  | address in 32-bit words for MEM_DATA; bits 19:16: 0 = program of the PSM (16384 words), 1 = its shared memory (2048); bit 24 moves on with each write, bit 25 with each read. Read it back before using MEM_DATA | measured | PicoPad; bcm-v4 wiki |
| 0x18001164 | `MAC_MEM_DATA` |  |  | the word there; in shared memory 16 bits alone work too, at 0x164 and 0x166 | measured | PicoPad; bcm-v4 wiki |
| 0x18001180 | `MAC_TIME_LO` |  |  | microseconds, once TIME_CONTROL is on and TIME_STEP is right. The Wi-Fi standard calls it TSF | measured | Pico 2 W |
| 0x180011e0 | `MAC_CLOCK` | 1 | REQ | ask for the fast clock | measured | PicoPad; rom 0x84d57c |
| 0x180011e0 | `MAC_CLOCK` | 17 | ON | the MAC has the fast clock | measured | PicoPad; rom 0x84d57c |
| 0x18001200 | `MAC_DMA0` |  |  | transmit queue 0, 64-bit descriptors. Control bit 2 = loopback, copies memory to memory without the CPU | measured | PicoPad |
| 0x18001220 | `MAC_RX_DMA` | 0 | ON | receive queue 0: long frames into the RAM, chip/cyw_rx.c | measured | PicoPad; brcmsmac |
| 0x18001220 | `MAC_RX_DMA` | 7:1 | OFFSET | so many bytes stay free at the beginning of the room | measured | PicoPad; brcmsmac |
| 0x18001220 | `MAC_RX_DMA` | 11 | NO_PARITY | no parity bits in the ring | measured | PicoPad; brcmsmac |
| 0x18001224 | `MAC_RX_DMA_STOP` |  |  | address of the place in the ring where it stops, the lower 16 bits | measured | PicoPad; brcmsmac |
| 0x18001228 | `MAC_RX_DMA_RING` |  |  | address of the ring. A place is 4 words: flags (bit 28 = the last one, go round), bytes of the room, its address, 0 | measured | PicoPad; brcmsmac |
| 0x1800122c | `MAC_RX_DMA_RING_HIGH` |  |  | the upper half of the address, 0 | measured | PicoPad; brcmsmac |
| 0x18001230 | `MAC_RX_DMA_STATUS` | 11:0 | AT | the place it works on, the lower bits of its address. Moves on when a frame is in the RAM | measured | PicoPad; brcmsmac |
| 0x180013d8 | `MAC_RADIO_ADDR` |  |  | number of a radio register | measured | PicoPad; rom 0x86c064 |
| 0x180013da | `MAC_RADIO_DATA` |  |  | its value | measured | PicoPad; rom 0x86c064 |
| 0x180013e0 | `MAC_PHY_VERSION` | 11:8 | TYPE | PHY type; 12 (LCN20) here | measured | PicoPad; rom 0x84e668 |
| 0x180013fc | `MAC_PHY_ADDR` |  |  | number of a PHY register | measured | PicoPad; rom 0x86bf78 |
| 0x180013fe | `MAC_PHY_DATA` |  |  | its value | measured | PicoPad; rom 0x86bf78 |
| 0x18001402 | `MAC_RX_TO` |  |  | where in the shared memory the next Wi-Fi frame goes, in 16-bit words. There lie 2 bytes nobody needs, the 6 of the PLCP header, and the frame | measured | PicoPad; Pico 2 W |
| 0x18001404 | `MAC_RX_MOST` |  |  | no more bytes than this; at most 512. Longer ones: chip/cyw_rx.h | measured | PicoPad; Pico 2 W |
| 0x18001408 | `MAC_RX_QUEUE` |  |  | 0x40 = take the frame that is coming. Right when HEADER is there or later, else it stops after 2 bytes. 0x14 = throw it away; done when bit 2 is 0 again. 2 = the frame may go on to the DMA, too; write it while the frame comes in, at its end it is too late. 1 = put the words of RX_HEADER before it: then it moves, and what has not come in yet is cut off | measured | PicoPad; Pico 2 W |
| 0x1800140e | `MAC_RX_HEADER` |  |  | where in the shared memory the words lie that go before a frame to the DMA, in 16-bit words | measured | PicoPad |
| 0x18001410 | `MAC_RX_HEADER_WORDS` |  |  | how many, 16 bits each; 12 was tried | measured | PicoPad |
| 0x18001414 | `MAC_RX_RSSI` | 7:0 | DBM | strength of the frame that has just ended, signed. The Wi-Fi firmware reports the same | measured | Pico 2 W; PicoPad |
| 0x18001418 | `MAC_RX_BYTES` |  |  | bytes that are in so far, 6 of the PLCP header included; at most 510, there it stops until bytes are taken away | measured | PicoPad; Pico 2 W |
| 0x1800141a | `MAC_RX_STATUS` | 11 | HEADER | the PLCP header is read | measured | PicoPad; Pico 2 W |
| 0x1800141a | `MAC_RX_STATUS` | 12 | SIGNAL | a frame is on air | measured | PicoPad; Pico 2 W |
| 0x18001448 | `MAC_RX_LONG` |  |  | 2 lets RX_QUEUE = 2 and 1 bring frames to the DMA; what else it does is not known | measured | PicoPad |
| 0x18001454 | `MAC_RX_EXPECT` |  |  | 0 = the length comes from the PLCP header. Else the length with these 6 bytes, a smaller number cuts the frame off | measured | Pico 2 W |
| 0x18001492 | `MAC_CAPTURE` | 1 | ON_A | capture into the sample memory, set with ON_B | measured | PicoPad |
| 0x18001492 | `MAC_CAPTURE` | 4 | ON_B | capture into the sample memory, set with ON_A | measured | PicoPad |
| 0x18001492 | `MAC_CAPTURE` | 5 | ONCE | 1 = stop at the end; 0 = go round | measured | PicoPad |
| 0x18001492 | `MAC_CAPTURE` | 11 | PLAY | with ON_A: the sample memory from PLAY_START to PLAY_END goes to the transmitter, round and round, once PHY_PLAY is on. Write 0 to the register before | measured | PicoPad, Pico 2 W; idea from nexmon and Schulz 2018 |
| 0x18001492 | `MAC_CAPTURE` | 12 | PLAY_ONCE | with PLAY: play once | guess | nexmon for BCM4339, not tried |
| 0x180014c4 | `MAC_PSM_REPORT` |  |  | register spr062 of the PSM, here REPORT: a plain word that both sides read and write | measured | PicoPad |
| 0x180014c6 | `MAC_PSM_ASK` |  |  | register spr063 of the PSM, here ASK: the same | measured | PicoPad |
| 0x180014f0 | `MAC_PHY_PLL` | 5 | REQ | PLL for the PHY on | measured | PicoPad; rom 0x84e600 |
| 0x180014f0 | `MAC_PHY_PLL` | 6 | CAPTURE | set for a capture | measured | PicoPad |
| 0x180014f0 | `MAC_PHY_PLL` | 13 | ON | the PLL runs | measured | PicoPad; rom 0x84e600 |
| 0x18001500 | `MAC_TX_CONTROL` | 0 | START | sends what TX_MOVE names. Written while a frame still comes in, it starts when that has ended for 10 us: an acknowledgement. Needs IFS_CONTROL | measured | PicoPad |
| 0x18001500 | `MAC_TX_CONTROL` | 4 | LISTEN | with START: waits until nobody is on air | measured | PicoPad |
| 0x18001500 | `MAC_TX_CONTROL` | 14 | CHECKSUM | with START: puts the 4 bytes of the checksum behind the frame | measured | PicoPad |
| 0x18001502 | `MAC_TX_AUX` |  |  | 0xc0 or nothing is heard, though ON_AIR says so. 0 after a reset | measured | PicoPad |
| 0x1800150c | `MAC_TX_RATE` |  |  | 0x40 = 1 to 11 Mb/s, 0x41 = OFDM; the rate itself is in the PLCP header | measured | PicoPad; Pico 2 W |
| 0x1800150e | `MAC_TX_STATUS` | 7 | ON_AIR | the frame is being sent | measured | PicoPad; Pico 2 W |
| 0x18001514 | `MAC_TX_OFDM` |  |  | for OFDM: 2, bits 10:8 = coding (0 = 1/2, 1 = 2/3, 2 = 3/4), 13:11 = BPSK, QPSK, 16-QAM, 64-QAM | measured | Pico 2 W |
| 0x1800154c | `MAC_TX_FROM` |  |  | where the frame lies in the sample memory, in 32-bit words | measured | PicoPad |
| 0x18001552 | `MAC_CAPTURE_START` |  |  | first word of the capture | measured | PicoPad |
| 0x18001554 | `MAC_CAPTURE_END` |  |  | last word | measured | PicoPad |
| 0x18001556 | `MAC_CAPTURE_POS` |  |  | word written last; the oldest sample is the one after it | measured | PicoPad |
| 0x1800155a | `MAC_PLAY_START` |  |  | first word to play; used when the player jumps back | measured | PicoPad; name from nexmon |
| 0x1800155c | `MAC_PLAY_END` |  |  | last word to play; compared all the time. For a jump write this one first, then PLAY_START | measured | PicoPad; name from nexmon |
| 0x18001568 | `MAC_TX_MOVE` |  |  | 0, then 0x826 = the frame from there to the transmitter. CAPTURE.ON_A has to be 1, cyw_radio_capture_stop() clears it | measured | PicoPad; Pico 2 W |
| 0x1800156a | `MAC_TX_BYTES` |  |  | its length, the PLCP header included | measured | PicoPad; Pico 2 W |
| 0x18001600 | `MAC_TIME_CONTROL` | 15 | ON | TIME_LO counts | measured | Pico 2 W |
| 0x1800162e | `MAC_TIME_STEP_LO` |  |  | 2^26 / clock of the Wi-Fi CPU in MHz, lower 16 bits. It is right for 88 MHz after our start | measured | Pico 2 W |
| 0x18001630 | `MAC_TIME_STEP_HI` |  |  | upper bits | measured | Pico 2 W |
| 0x18001684 | `MAC_SLOT` |  |  | 510 + length of a slot in us; 20 after our start | measured | Pico 2 W |
| 0x18001688 | `MAC_IFS_CONTROL` |  |  | 0x0f07 = the MAC keeps the pauses between frames and counts IFS_IDLE. 0 after our start | measured | PicoPad |
| 0x1800168a | `MAC_BACKOFF` |  |  | counts down to 0, one for each slot in which nobody is on air. TX_CONTROL.START with LISTEN waits for the 0, without LISTEN it does not. Needs IFS_CONTROL and BACKOFF_CONTROL | measured | Pico 2 W |
| 0x1800168c | `MAC_IFS_IDLE` | 14:0 | SLOTS | slots in which nobody was on air | measured | PicoPad |
| 0x1800168c | `MAC_IFS_IDLE` | 15 | BUSY | somebody is on air | measured | PicoPad |
| 0x18001690 | `MAC_IFS_STATUS` | 8 | TX_BUSY | a transmission runs | code | rom 0x86d194 |
| 0x1800169c | `MAC_BACKOFF_CONTROL` | 0 | ON | BACKOFF counts | measured | Pico 2 W |
| 0x180016b4 | `MAC_ANT_A` | 1:0 | WIFI | with ANT_B: the antenna shared with Bluetooth goes to Wi-Fi. Without it signals are 23 dB weaker | measured | PicoPad |
| 0x180016b8 | `MAC_ANT_B` | 7:6 | WIFI | see ANT_A | measured | PicoPad |
| 0x180017c0 | `MAC_CRYPTO` |  |  | the way to the radio (0x100) or from it to the DMA (0x8300, chip/cyw_rx.c; chip/cyw_ccmp.c with AES): one at a time. WEP, TKIP and AES of 802.11 frames, up to 0x7d6. Works only on data on the way to or from the radio, not from memory to memory; for your data use ROM_AES_ENCRYPT | measured | brcmsmac; PicoPad |
| 0x180017c0 | `MAC_CRYPTO` | 15 | WRONG | after a frame that was decrypted: the proof is wrong. Also 0 if the AES never ran, look at AES_STATE | measured | brcmsmac; PicoPad |
| 0x180017c2 | `MAC_AES_NUMBER_AT` |  |  | where in the frame its number is, in bytes, with the 6 of the PLCP header | measured | PicoPad |
| 0x180017c4 | `MAC_KEY` |  |  | the key, 8 times 16 bits, one after the other | measured | PicoPad |
| 0x180017c6 | `MAC_AES_MODE` |  |  | 0x110 for CCMP; the bits are not known | measured | PicoPad |
| 0x180017c8 | `MAC_KEY_AT` |  |  | place for the next write to KEY, probably; 0 before a key | code | PicoPad |
| 0x180017d0 | `MAC_AES_CONTROL` |  |  | 0x305 starts, 0x309 and then 0x300 stop it | measured | PicoPad |
| 0x180017d0 | `MAC_AES_CONTROL` | 5 | OFDM | the frame has 6 to 54 Mb/s; with the wrong value it does not run | measured | PicoPad |
| 0x180017d2 | `MAC_AES_STATE` |  |  | 0 after a frame that went through; 3 and 0x8000 were seen when it did not run | measured | PicoPad |

## PHY

`phy_r()`, `phy_w()`, `phy_m()` in the chip only; from the host through a chip program, such as the monitor.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x440 | `PHY_RX_ENABLE` | 0 | ON | receiver runs | code | rom 0x86e95c |
| 0x440 | `PHY_RX_ENABLE` | 2 | HOLD | held during calibration | code | rom 0x86fdd4 |
| 0x44a | `PHY_DC_CAL` | 0 | START | start of the DC offset calibration | code | rom 0x86fdd4 |
| 0x472 | `PHY_GAIN_START` | 7:0 | DB | gain in dB the AGC starts from; 0x51 | code | rom 0x86f2e8 |
| 0x481 | `PHY_POWER` | 0 | GO | start of a power measurement; reads 0 when done | measured | PicoPad; rom 0x872e5c |
| 0x482 | `PHY_POWER_WAIT` | 7:0 | TIME | wait before the measurement | code | rom 0x872e5c |
| 0x483 | `PHY_POWER_COUNT` |  |  | number of samples | measured | PicoPad; rom 0x872e5c |
| 0x484 | `PHY_POWER_IQ_LO` |  |  | sum of I*Q; a result | code | rom 0x872e5c |
| 0x485 | `PHY_POWER_IQ_HI` |  |  | sum of I*Q; a result | code | rom 0x872e5c |
| 0x486 | `PHY_POWER_II_LO` |  |  | sum of I*I; a result | measured | PicoPad; rom 0x872e5c |
| 0x487 | `PHY_POWER_II_HI` |  |  | sum of I*I; a result | measured | PicoPad; rom 0x872e5c |
| 0x488 | `PHY_POWER_QQ_LO` |  |  | sum of Q*Q; a result | measured | PicoPad; rom 0x872e5c |
| 0xa9a | `PHY_POWER_QQ_HI` |  |  | sum of Q*Q; a result | measured | PicoPad; rom 0x872e5c |
| 0x439 | `PHY_TX_DAC` | 10:7 | GAIN | attenuator of the converter in bits 9:7: 7 = most, 0 = 4 dB more; bit 10 changes nothing | measured | Pico W; rom 0x873514 |
| 0x43a | `PHY_TX_MANUAL` | 6 | DAC | use TX_DAC | code | rom 0x873514 |
| 0x49c | `PHY_PLAYER` | 0 | ON | 1 while samples are played; the transmitter stays on until it is 0. The write only works with the next access to the PHY | measured | PicoPad, Pico 2 W; rom 0x86ea6c, list 0x89dc12 |
| 0x4b0 | `PHY_MANUAL_A` | 12 | SWITCH | use GAIN_FRONT SWITCH | measured | PicoPad; rom 0x872534 |
| 0x4b0 | `PHY_MANUAL_A` | 7 | TX | use TX_GAIN_A and TX_GAIN_B | code | rom 0x873514 |
| 0x4b0 | `PHY_MANUAL_A` | 10 | LNA2 | use GAIN_FRONT LNA2 | measured | PicoPad; rom 0x872534 |
| 0x4b0 | `PHY_MANUAL_A` | 2:0 | DC | 7 = use the manual DC offset, with GAIN_FRONT DC | measured | PicoPad; rom 0x87000c |
| 0x4b1 | `PHY_GAIN_FRONT` | 0 | DC | use the manual DC offset | measured | PicoPad; rom 0x87000c |
| 0x4b1 | `PHY_GAIN_FRONT` | 15 | SWITCH | input switch | measured | PicoPad; rom 0x872484 |
| 0x4b1 | `PHY_GAIN_FRONT` | 13:11 | LNA2 | 6 dB a step | measured | PicoPad; rom 0x872484 |
| 0x4b5 | `PHY_TX_GAIN_A` | 7:0 | GM | transmit gain; 0x18 | measured | Pico 2 W; rom 0x873514 |
| 0x4b5 | `PHY_TX_GAIN_A` | 15:8 | PGA | transmit gain; 0x7f | measured | Pico 2 W; rom 0x873514 |
| 0x4bb | `PHY_DC_Q` |  |  | manual DC offset of Q: size, bit 8 = up; about 23 a step at gain_narrow(5) | measured | PicoPad; rom 0x87000c |
| 0x4bc | `PHY_DC_I` |  |  | the same of I | measured | PicoPad; rom 0x87000c |
| 0x4f9 | `PHY_MANUAL_B` | 7 | LNA1 | use GAIN_LNA1 | measured | PicoPad; rom 0x872534 |
| 0x4fa | `PHY_GAIN_LNA1` | 11:8 | STEP | 6 dB a step | measured | PicoPad; rom 0x872484 |
| 0x4fb | `PHY_TX_GAIN_B` | 7:0 | PAD | transmit gain; 0x0f | measured | Pico 2 W; rom 0x873514 |
| 0x4fb | `PHY_TX_GAIN_B` | 15:8 | PA | transmit gain; one bit = one of eight equal stages. 0xff | measured | Pico W and Pico 2 W; rom 0x873514 |
| 0x53c | `PHY_GAIN_MID` | 3:0 | GM | mixer stage, 6 dB: 0, 1, 3 | measured | PicoPad; rom 0x872484 |
| 0x53c | `PHY_GAIN_MID` | 12:9 | TIA | 3 dB a step, 0 to 11 | measured | PicoPad; rom 0x872484 |
| 0x53d | `PHY_MANUAL_C` | 0 | GM | use GAIN_MID GM | measured | PicoPad; rom 0x872534 |
| 0x53d | `PHY_MANUAL_C` | 3 | TIA | use GAIN_MID TIA | measured | PicoPad; rom 0x872534 |
| 0x547 | `PHY_PLAY` | 0 | ON | 1 = the player of the MAC sends its samples, 40 MS/s. Bit 1 is always 1 | measured | PicoPad, Pico 2 W |
| 0x631 | `PHY_DIG_FILTER` | 2 | IQ | transmitter: use the I/Q correction of PHY_TAB_TX entries 96, 97 | measured | Pico W; rom 0x872a24 |
| 0x631 | `PHY_DIG_FILTER` | 3 | SWAP | transmitter: I and Q swapped, the spectrum is mirrored | measured | Pico W |
| 0x631 | `PHY_DIG_FILTER` | 4 | CARRIER | transmitter: use the carrier correction of PHY_TAB_TX entry 98 | measured | Pico W |
| 0x63f | `PHY_TONE` | 0 | START | start of the PHY's own player: up to 256 samples from table 0x15 | measured | PicoPad; rom 0x872334, 0x86ea6c |
| 0x63f | `PHY_TONE` | 1 | STOP | stop of it | measured | PicoPad; rom 0x86eb6c |
| 0x63f | `PHY_TONE` | 2 | DOUBLE | plays with 80 MS/s | measured | Pico W |
| 0x640 | `PHY_TONE_LOOPS` |  |  | loops minus 1; 0xffff = endless | code | rom 0x872334; name from brcmsmac |
| 0x641 | `PHY_TONE_WAIT` |  |  | wait between the loops | code | rom 0x872334; name from brcmsmac |
| 0x642 | `PHY_TONE_COUNT` | 7:0 | LAST | samples minus 1 | code | rom 0x872334; name from brcmsmac |
| 0x657 | `PHY_SFO_A` | 11:0 | RATIO | 0.8 f / 2 rounded; f in MHz | measured | PicoPad channels 1-11; rom 0x8733d4 |
| 0x658 | `PHY_SFO_B` |  |  | 0x500000 / f / 2 rounded | measured | PicoPad channels 1-11; rom 0x8733d4 |
| 0x6d6 | `PHY_PLAY_SOURCE` | 1:0 | WHAT | 0 while samples are played; 1 when stopped | code | rom 0x86ea6c, 0x86eb6c |
| 0x6da | `PHY_CLOCKS` | 13 | CAPTURE | clock of the capture | measured | PicoPad |
| 0x6da | `PHY_CLOCKS` | 8 | POWER_A | clock of the power measurement | code | rom 0x871060 |
| 0x6da | `PHY_CLOCKS` | 5 | POWER_B | clock of the power measurement | code | rom 0x871060 |
| 0x6da | `PHY_CLOCKS` | 3 | PLAY_A | clock of the player | code | rom 0x86ea6c, list 0x89dc12 |
| 0x6da | `PHY_CLOCKS` | 7 | PLAY_B | clock of the player, set with bit 15 | code | rom 0x872334, list 0x89dc12 |
| 0x6da | `PHY_CLOCKS` | 15 | PLAY_C | see PLAY_B | code | rom 0x872334, list 0x89dc12 |
| 0x7d0 | `PHY_CAP_CONTROL` | 0 | ON | capture block on | measured | PicoPad |
| 0x7d0 | `PHY_CAP_CONTROL` | 1 | CLEAR | pulse: clears its state | measured | PicoPad |
| 0x7d1 | `PHY_CAP_SOURCE` | 5:0 | WHAT | 8 = 20 MS/s, I in bits 12:0, Q in 28:16, less within 0.5 MHz of the middle. 1 = 40 MS/s, I in 12:0, Q in 25:13, no gap in the middle. 37 = what goes to the transmitter, 80 MS/s, Q in 12:0, I in 25:13 | measured | PicoPad, Pico W |
| 0x7d1 | `PHY_CAP_SOURCE` | 13:12 | RATE | 0 = that of the source, 1 = 80, 2 = 40, 3 = 20 MS/s. Samples are repeated or left out, not averaged | measured | PicoPad, Pico W |
| 0x7d4 | `PHY_CAP_EVENTS` | 4:0 | START | event that starts the capture; 0x12 = at once | measured | PicoPad |
| 0x7d4 | `PHY_CAP_EVENTS` | 9:5 | STOP | event that stops it, 0 = none; list below | measured | PicoPad |
| 0x7d4 | `PHY_CAP_EVENTS` | 15 | ONE | always 1 | code | read only |
| 0x7d5 | `PHY_CAP_START` | 0 | GO | start | measured | PicoPad |
| 0x7d6 | `PHY_CAP_UNKNOWN` |  |  | no effect on the sample rate with 1, 2, 3, 7, 100 | measured | PicoPad |
| 0x7d8 | `PHY_CAP_AFTER_LO` |  |  | samples still taken after the stop event | measured | PicoPad |
| 0x7d9 | `PHY_CAP_AFTER_HI` |  |  | upper 16 bits of it | code | read only |
| 0x7dc | `PHY_CAP_LATCH` | 3 | LOAD | 1, write CAP_AFTER, 0 | measured | PicoPad |
| 0x7dc | `PHY_CAP_LATCH` | 4 | ANY_START | events 27, 28: do not compare the value (start) | code | read only |
| 0x7dc | `PHY_CAP_LATCH` | 5 | ANY_STOP | events 27, 28: do not compare the value (stop) | code | read only |
| 0x7dd | `PHY_CAP_COMPARE` |  |  | values for events 27 and 28; 7:0 start, 15:8 stop | code | read only |
| 0x7e9 | `PHY_CAP_STATE` | 0 | BUSY | write 0x161 to arm; reads 1 while waiting or running | measured | PicoPad |
| 0x965 | `PHY_DC_CONTROL` | 3:2 | MODE | DC offset compensation | code | rom 0x86fdd4 |
| 0x975 | `PHY_DC_LOOPS` | 3:1 | OFF | DC loops off | code | rom 0x870060 |
| 0x978 | `PHY_DC_DONE` |  |  | 0xff = DC calibration finished; a result | code | rom 0x86fdd4 |
| 0x979 | `PHY_GAIN_EIGHTH` | 0 | MANUAL | use STEP | measured | PicoPad; rom 0x872484 |
| 0x979 | `PHY_GAIN_EIGHTH` | 8:1 | STEP | always 0 in the vendor's tables | code | rom 0x872484 |
| 0x980 | `PHY_RESAMPLE_A_HI` |  |  | 2^16 * 245760 / f; bits 23:16. The sample clock comes from the carrier | measured | PicoPad channels 1-11; rom 0x873ce0 |
| 0x981 | `PHY_RESAMPLE_A_LO` |  |  | bits 15:0 | measured | PicoPad channels 1-11; rom 0x873ce0 |
| 0x984 | `PHY_RESAMPLE_B_HI` |  |  | same value again | measured | PicoPad channels 1-11; rom 0x873ce0 |
| 0x985 | `PHY_RESAMPLE_B_LO` |  |  | same value again | measured | PicoPad channels 1-11; rom 0x873ce0 |
| 0x986 | `PHY_RATIO_F` |  |  | f / gcd(f, 1920) | measured | PicoPad channels 1-11; rom 0x873ce0 |
| 0x987 | `PHY_RATIO_2` |  |  | 2 | code | rom 0x873ce0 |
| 0x9a5 | `PHY_TABLE_ACCESS` | 1 | ON | set around reads and writes of PHY tables. If it stays set, the transmitter often does not start and capture source 1 runs twice as fast | measured | PicoPad; rom 0x8721cc, 0x874960 |
| 0x9ac | `PHY_GAIN_DIG` | 0 | MANUAL | use STEP | measured | PicoPad; rom 0x872534 |
| 0x9ac | `PHY_GAIN_DIG` | 9:6 | STEP | digital gain; 3 dB a step | measured | PicoPad; rom 0x872484 |
| 0x9ad | `PHY_RATE_FRACTION` |  |  | fraction of f / 5, 16 bits | measured | PicoPad; rom 0x8723e0 |
| 0x9ae | `PHY_RATE` | 9:0 | WHOLE | f / 5. Sets the sample rate: 1 to 1.5 times this value gives 20 to 13.3 MS/s, above that the data breaks | measured | PicoPad; rom 0x8723e0 |
| 0x9b1 | `PHY_RATIO_1280` | 12:0 | VALUE | 1280 / gcd(1280, f) | measured | PicoPad channels 1-11; rom 0x8723e0 |
| 0x9d3 | `PHY_NARROW` |  |  | bits 11 and 12: narrow-band interference filter, possibly | guess | rom 0x872a24 |
| 0x9de | `PHY_IQ_FIX_A` |  |  | I/Q imbalance correction; 0 = off | code | rom 0x872e00 |
| 0x9df | `PHY_IQ_FIX_B` |  |  | I/Q imbalance correction; 0 = off | code | rom 0x872e00 |
| 0xa57 | `PHY_BUSY_LEVEL` |  |  | threshold for a busy channel | code | rom 0x86f8c0 |

## Radio 20692

`radio_r()`, `radio_w()`, `radio_m()` in the chip only.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x3d | `RADIO_TUNE_A` | 12 | MANUAL | cleared while tuning | measured | PicoPad |
| 0x42 | `RADIO_VCO_CONTROL` |  |  | steps of the oscillator calibration, see cyw_radio_tune() | measured | PicoPad; rom 0x8720a4 |
| 0x4e | `RADIO_LO_HI` |  |  | oscillator divider, 2^20 / 49.8667 per MHz, bits 31:16 | measured | PicoPad 2300-2600 MHz locks; rom 0x8714e4 |
| 0x4f | `RADIO_LO_LO` |  |  | bits 15:0 | measured | PicoPad; rom 0x8714e4 |
| 0x51 | `RADIO_VCO_RESET` | 0 | RUN | 0 then 1 before the calibration | measured | PicoPad; rom 0x8720a4 |
| 0x55 | `RADIO_LO_MHZ` |  |  | frequency in MHz | measured | PicoPad |
| 0x65 | `RADIO_LO_STATUS` | 0 | LOCKED | the oscillator is locked | measured | PicoPad; rom 0x8714e4 |
| 0x72 | `RADIO_LOWPASS` |  |  | analog low-pass of the transmitter, 0x72 to 0x77. No effect on what is received | measured | PicoPad; rom 0x8719a8 |
| 0x8a | `RADIO_VCO_CAL` | 8 | ON | oscillator calibration | measured | PicoPad; rom 0x8720a4 |
| 0x91 | `RADIO_RC_CAL` | 0 | DONE | RC calibration finished | code | rom 0x871b28 |
| 0xa0 | `RADIO_VCO_CAL_B` | 9:8 | ON | oscillator calibration | measured | PicoPad; rom 0x8720a4 |
| 0xa9 | `RADIO_TIA_C_A` |  |  | 0xa9 to 0xb5: capacitor of the TIA for GAIN_MID TIA 0 to 12. 0xb6 and 0xc3 start two more rows like it | code | rom 0x871fe0 |
| 0xca | `RADIO_TIA_C_7` |  |  | the one for TIA 7 in the third row; 0x20, with 0x70 the filter is narrow | measured | PicoPad, Pico W |
| 0xd7 | `RADIO_TIA_2_7` |  |  | second stage of the TIA for TIA 7, row 0xd0 to 0xdc; 0x40, narrow 0x20. 0 = no signal | measured | PicoPad, Pico W |
| 0xdd | `RADIO_TIA_R` |  |  | 0xdd to 0xe9: resistor of the TIA for each step | code | rom 0x871fe0 |
| 0xe4 | `RADIO_TIA_R_7` |  |  | the one for TIA 7; 0x5a, narrow 0x1a. 0 = no signal | measured | PicoPad, Pico W |

## Bluetooth CPU

Addresses as this CPU sees them, `REG32()` in a program built with `BT`. From the Wi-Fi CPU and the host add `CYW_BT_WINDOW`, 0x19000000.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0x204164 | `BT_HOOK` |  |  | RAM: function pointer, called by the ROM in its idle loop when not 0; starts firmware and programs | measured | cybt_shared_bus of pico-sdk; PicoPad |
| 0x320000 | `BT_CLOCK` | 3:0 | DIV | CPU clock: 0 = 48 MHz, 1 = 32, 2 = 24, 3 = 16, 4 = 12, 5 = 6, 6 = 4, 7 = 1; 8 to 15 = 24 | measured | PicoPad |
| 0x320004 | `BT_CLOCK_SOURCE` | 0 | PLL | 1 = PLL, 0 = crystal | code | ROM |
| 0x321004 | `BT_PLL_CONTROL` | 1:0 | ON | 3 = on, 0 = off | code | ROM |
| 0x321008 | `BT_PLL_MULTIPLY` | 17:0 | N | CPU clock = 37.4 MHz * N / 65536 with bit 24 set, 0x1488e = 48 MHz; can change while the CPU runs. 120 MHz worked, 136 crashed. Above 48 MHz the CPU hangs when it writes to the Wi-Fi RAM during a long DMA copy | measured | ROM; PicoPad; Pico 2 W |
| 0x329000 | `BT_WDOG_LOAD` |  |  | watchdog; the ROM sets 48000000 cycles = 1 s | code | ROM |
| 0x329008 | `BT_WDOG_CONTROL` |  |  | 0 = watchdog off | measured | PicoPad |
| 0x352600 | `BT_RNG_CONTROL` | 0 | ON | hardware random number generator; the ROM switches it on | code | ROM |
| 0x352604 | `BT_RNG_STATUS` |  |  | 0x200fffff = ready | measured | PicoPad |
| 0x352608 | `BT_RNG_DATA` |  |  | a new 32 bit random number with every read | measured | PicoPad |
| 0x3186a4 | `BT_LE_CHANNEL` |  |  | frequency of the baseband while an LE test runs: 0x80 + MHz - 2402; the radio follows it, without bit 7 it goes to 2402 MHz | measured | Pico W, PicoPad |
| 0x318b68 | `BT_LE_HEADER` |  |  | header of the packet to send: its first byte in bits 7:0, the length of the data in 15:8; 252 bytes were received whole | measured | Pico W, PicoPad |
| 0x318b6c | `BT_LE_CONTROL` | 11 | EMPTY | the LE test sends packets without data, header 0 | measured | Pico W, PicoPad |
| 0x318b6c | `BT_LE_CONTROL` | 20 | WHITEN_SEND | whitening of the packets sent. Every LE test command clears it | measured | Pico W, PicoPad; ROM |
| 0x318b6c | `BT_LE_CONTROL` | 21 | WHITEN_HEARD | the same for the packets received | measured | Pico W, PicoPad; ROM |
| 0x318b70 | `BT_LE_ACCESS_ADDRESS` |  |  | access address of the packets, to send and to receive; any value, two boards only hear each other with the same. Off before the first LE test: an access then can block the bus. The firmware writes 0x71764129 a moment after it answers an LE test command | measured | Pico W, PicoPad |
| 0x318b98 | `BT_LE_HEADER_NOW` |  |  | header of the packet that arrives right now, 0 between packets; not a place to read the length from | measured | Pico W, PicoPad |
| 0x318ba4 | `BT_LE_CRC_START` |  |  | start value of the CRC-24 of the packets, to send and to receive; 0x555555 in the LE test | measured | Pico W, PicoPad |
| 0x318bf4 | `BT_LE_WHITEN_INDEX` |  |  | start of the whitening: the channel index, 37, 38, 39 for advertising on 2402, 2426, 2480 MHz. The frequency does not follow it | measured | Pico W, PicoPad; ROM |
| 0x370800 | `BT_LE_SEND` |  |  | the data of the packet to send, up to 0x3708ff; sent as it is at that moment, also half changed | measured | Pico W, PicoPad |
| 0x370a00 | `BT_LE_HEARD` |  |  | the data of the last packet received, also one with a wrong CRC; then the three CRC bytes in the first whole word after it, bits reversed. Read only, word by word: a block read stops the bus | measured | Pico W, PicoPad |
| 0x600104 | `BT_RADIO_MHZ` |  |  | frequency of the Bluetooth radio: MHz - 2400, bit 7 = receive; a carrier follows a write at once | measured | Pico W |
| 0x60010c | `BT_RADIO_POWER` |  |  | power step of the carrier of the vendor command FC14: 0 = most, 7 = about 36 dB less. Does not keep a value during an LE test | measured | Pico W, PicoPad |
| 0x640894 | `BT_WLAN_PWRUP` |  |  | 3 = power for the way to the Wi-Fi RAM; the host writes it before it loads the firmware | public | cybt_shared_bus of pico-sdk; PicoPad |
| 0x300000 | `BT_DMA` |  |  | base of a PL081 DMA controller: channels 0 to 2 at +0x100, +0x120, +0x140; the Wi-Fi CPU reaches it at +0x19000000 | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x300008 | `BT_DMA_DONE_CLEAR` |  |  | write 1 << channel to clear the end-of-copy interrupt | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x300010 | `BT_DMA_ERROR_CLEAR` |  |  | write 1 << channel | public | ARM PrimeCell PL081 manual |
| 0x300014 | `BT_DMA_DONE` |  |  | a bit per channel: the copy has ended | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x300030 | `BT_DMA_CONFIG` | 0 | ON | switches the controller on | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x300100 | `BT_DMA_FROM` |  |  | channel 0, source; addresses as the Bluetooth CPU sees them | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x300104 | `BT_DMA_TO` |  |  | channel 0, destination | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x300108 | `BT_DMA_NEXT` |  |  | channel 0, address of the next four words from, to, next, control; 0 = last | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x30010c | `BT_DMA_CONTROL` |  |  | channel 0: 11:0 transfers, 14:12 and 17:15 burst, 20:18 and 23:21 width (0 = byte, 2 = word), 26 and 27 addresses grow, 31 interrupt | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x300110 | `BT_DMA_CHANNEL` | 0 | ON | channel 0: starts it, 0 again when finished; bits 14 and 15 let its interrupts through | measured | ARM PrimeCell PL081 manual; PicoPad |
| 0x318354 | `BT_AES_IN` |  |  | 4 words, the 16 bytes in reverse order, up to 0x318360 | measured | ROM; PicoPad |
| 0x318bf8 | `BT_AES_KEY` |  |  | 4 words, the 16 bytes of an AES-128 key in reverse order; answers only after RADIO_WAKE | measured | ROM; PicoPad |
| 0x318c08 | `BT_AES_CONTROL` |  |  | set 0xc00010 to encrypt one block, clear it after reading the result | measured | ROM; PicoPad |
| 0x318c2c | `BT_AES_OUT` |  |  | 4 words, the 16 bytes in reverse order | measured | ROM; PicoPad |
| 0x318c40 | `BT_AES_STATUS` | 24 | DONE | the result is ready, 13 us after the start; tables in software are as fast | measured | ROM; PicoPad |
| 0x320028 | `BT_RADIO_WAKE` |  |  | write 0x200 to wake the Bluetooth radio block with AES; it stays awake. From the Wi-Fi CPU only while a program runs on the Bluetooth CPU | measured | PicoPad |
| 0x320050 | `BT_RADIO_SLEEP` | 0 | ASLEEP | 0 about 0.1 ms after RADIO_WAKE; while 1, reads of 0x318000 give nonsense | measured | PicoPad |
| 0x32a000 | `BT_TIMER1_LOAD` |  |  | SP804 timer, counts down at 1 MHz whatever the CPU clock is; interrupt 17 | measured | ARM PrimeCell SP804 manual; PicoPad |
| 0x32a004 | `BT_TIMER1_VALUE` |  |  | the count | measured | ARM PrimeCell SP804 manual; PicoPad |
| 0x32a008 | `BT_TIMER1_CONTROL` |  |  | 0x80 on, 0x40 periodic, 0x20 interrupt, 0x0c divider 1, 16, 256, 0x02 32 bits, 0x01 once | measured | ARM PrimeCell SP804 manual; PicoPad |
| 0x32a00c | `BT_TIMER1_CLEAR` |  |  | any write clears the interrupt | measured | ARM PrimeCell SP804 manual; PicoPad |
| 0x32a020 | `BT_TIMER2_LOAD` |  |  | the second one, interrupt 18 | measured | ARM PrimeCell SP804 manual; PicoPad |
| 0x32a024 | `BT_TIMER2_VALUE` |  |  |  | measured | ARM PrimeCell SP804 manual; PicoPad |
| 0x32a028 | `BT_TIMER2_CONTROL` |  |  |  | measured | ARM PrimeCell SP804 manual; PicoPad |
| 0x32a02c | `BT_TIMER2_CLEAR` |  |  |  | measured | ARM PrimeCell SP804 manual; PicoPad |

## PHY tables

Through the ROM functions TABLE_READ and TABLE_WRITE.

| address | name | bits | field | meaning | known | source |
|---|---|---|---|---|---|---|
| 0xd | `PHY_TAB_GAIN` |  |  | 76 words: [21] switch, [20:17] LNA1, [16:14] LNA2, [13:7] line of TAB_GAIN2 | code | rom 0x8902b0 |
| 0x12 | `PHY_TAB_GAIN2` |  |  | 96 words: [3:0] GM, [10:7] TIA, [22:19] digital | code | rom 0x8903e0 |
| 0x15 | `PHY_TAB_TONE` |  |  | 256 words for the player of the PHY: I in bits 19:10, Q in 9:0 | measured | PicoPad; rom 0x86ea6c |
| 0x0 | `PHY_TAB_TX` |  |  | 16 bits each; 0x63 and 0x73 = digital transmit gain, over 152 it clips and 54 Mb/s frames break; 96, 97 = I/Q correction; 98 = carrier correction, bytes I and Q | measured | Pico 2 W; rom 0x873514 |

## PHY registers that can stop the bus

Started with `cyw_radio_start()`, 1042 PHY registers took a write with each bit changed in turn, and none stopped the bus (PicoPad). When the Wi-Fi firmware had started the radio, a write to one of these 161 stopped the bus of the chip until the next power cycle. Why is not known:

0x4, 0x5, 0x19, 0x27, 0x31, 0x43, 0x4c, 0x5e, 0x5f, 0x305, 0x306, 0x307, 0x308, 0x404, 0x405, 0x45a, 0x45b, 0x45c, 0x45d, 0x46f, 0x473, 0x47b, 0x47c, 0x47d, 0x47e, 0x47f, 0x484, 0x485, 0x486, 0x487, 0x488, 0x489, 0x48a, 0x490, 0x491, 0x492, 0x495, 0x498, 0x4a3, 0x4ab, 0x50d, 0x552, 0x553, 0x554, 0x5b0, 0x5b1, 0x5b2, 0x5b3, 0x5b4, 0x5b5, 0x5b6, 0x5b7, 0x5b8, 0x5b9, 0x5bb, 0x5bc, 0x5bd, 0x5be, 0x5bf, 0x5c0, 0x5c1, 0x5c2, 0x5c3, 0x5c4, 0x5c5, 0x5c6, 0x5c7, 0x5c8, 0x5c9, 0x63c, 0x63d, 0x644, 0x65c, 0x65d, 0x65e, 0x65f, 0x660, 0x665, 0x666, 0x667, 0x668, 0x669, 0x66a, 0x66b, 0x66c, 0x66d, 0x66e, 0x66f, 0x695, 0x696, 0x697, 0x698, 0x699, 0x69a, 0x6a7, 0x6a8, 0x6a9, 0x6aa, 0x6ab, 0x6ac, 0x6ad, 0x6c2, 0x6c3, 0x6c4, 0x6c5, 0x7e7, 0x88e, 0x88f, 0x891, 0x892, 0x893, 0x894, 0x895, 0x93e, 0x93f, 0x940, 0x944, 0x96f, 0x970, 0x974, 0x978, 0x991, 0x992, 0x993, 0xa9a, 0xac2, 0xac3, 0xac4, 0xadc, 0xadd, 0xade, 0xadf, 0xae0, 0xae1, 0xae2, 0xaf1, 0xaf2, 0xaf3, 0xaf4, 0xb18, 0xb19, 0xb1a, 0xb1b, 0xb1c, 0xb1d, 0xb1e, 0xb1f, 0xb20, 0xb21, 0xb22, 0xb23, 0xb24, 0xb25, 0xb26, 0xb27, 0xb28, 0xb29, 0xb2a, 0xb2b, 0xb2c, 0xb2d

## Events for the capture

For `cyw_radio_capture(event, after)`. Times are from the start of a frame, measured on a PicoPad.

| event | happens |
|---|---|
| 2 | channel busy (a level, not an edge) |
| 3 | first sign of an OFDM frame, about 1.3 us (0.8 us before event 10) |
| 7 | OFDM, about 4.3 us (1.2 us after event 10) |
| 9 | OFDM, about 9.6 us (0.4 us before event 19) |
| 6, 11 | channel free |
| 10 | any energy, 3.1 us |
| 19 | OFDM, about 10 us |
| 20 | OFDM training, 16.6 us |
| 24, 25 | DSSS, 18 and 27 us |
| 26 | end of the DSSS sync, 146.5 us |
| 18, 21 | at once, always |
| 27, 28 | compare a value from `PHY_CAP_COMPARE`; not explored |

Events 3, 7 and 9 were measured on a Pico W against events 10, 19 and 20 of the same run and put on the scale of this
table; the steps between events are good to 0.1 us, the times from the frame start to about 0.8 us. The OFDM events
come at the same time for 6 and 54 Mb/s frames. They need a fixed gain that fits the signal: at gain 20 and 24 they
stopped 18 to 20 of 20 captures at the frame start of a sender on the same desk and none with that sender off; at
gain 30 events 3, 7, 9 and 19 also fire on noise.

## ROM functions

`phy` is the structure that `cyw_radio_start()` fills in, `cyw_phy`.

| address | name | arguments | meaning | known |
|---|---|---|---|---|
| 0x8070ac | `ROM_MEMSET` | (to, value, bytes) |  | code |
| 0x80bab4 | `ROM_DELAY_US` | (us) | needs the function at [0x124] and MHz at [0x3b4] | measured |
| 0x800a34 | `ROM_CORE_RESET` |  | reset of a core through its wrapper | code |
| 0x84e668 | `ROM_MAC_RESET` |  |  | code |
| 0x86bf38 | `ROM_PHY_MOD` | (phy, reg, mask, value) |  | measured |
| 0x86bf78 | `ROM_PHY_READ` | (phy, reg) |  | code |
| 0x86bf9c | `ROM_PHY_WRITE` | (phy, reg, value) |  | code |
| 0x86bfa8 | `ROM_PHY_WRITE_LIST` | (phy, list, count) |  | measured |
| 0x86c064 | `ROM_RADIO_READ` | (phy, reg) |  | code |
| 0x86bedc | `ROM_RADIO_MOD` | (phy, reg, mask, value) |  | code |
| 0x86e2f8 | `ROM_RADIO_WRITE` | (phy, reg, value) |  | code |
| 0x874960 | `ROM_TABLE_WRITE` | (phy, desc) | desc: pointer, count, table, offset, bits | measured |
| 0x8721cc | `ROM_TABLE_READ` | (phy, desc) | same description | code |
| 0x86d350 | `ROM_GCD` | (a, b) |  | code |
| 0x8712ec | `ROM_PHY_PULSE` | (phy) | start of the PHY setup | measured |
| 0x86f8d8 | `ROM_PHY_PRE` | (phy) | PHY 0x448, 0x408 | measured |
| 0x86f2e8 | `ROM_AGC_INIT` | (phy) | thresholds and AGC, about 90 registers | measured |
| 0x871668 | `ROM_RADIO_INIT` | (phy) | radio on, RC calibration, ADC | measured |
| 0x86e95c | `ROM_RX_OFF` | (phy, 1 = off / 0 = on) |  | measured |
| 0x8714e4 | `ROM_RADIO_TUNE` | (phy, channel) | with the calibration of the oscillator | measured |
| 0x8720a4 | `ROM_VCO_CAL` | (phy) |  | code |
| 0x873d6c | `ROM_CHANNEL_PHY` | (phy, channel) | PHY registers that depend on the channel | measured |
| 0x8725a8 | `ROM_CHANNEL_MORE` | (phy, channel) |  | measured |
| 0x8719a8 | `ROM_LOWPASS` | (phy, 2, 2, 2, 1) | analog filter of the transmitter | measured |
| 0x86fdd4 | `ROM_DC_CAL` | (phy, 3, 10) | DC offset calibration | measured |
| 0x8723e0 | `ROM_CHANNEL_RATIOS` |  | 0x9ad, 0x9ae, 0x9b1 | code |
| 0x8733d4 | `ROM_SFO` |  | 0x657, 0x658 | code |
| 0x873ce0 | `ROM_RESAMPLER` |  | 0x980 to 0x987 | code |
| 0x872484 | `ROM_GAIN_SET` |  | receive gain, all stages | code |
| 0x872534 | `ROM_GAIN_MANUAL` |  | manual gain on | code |
| 0x874478 | `ROM_TX_ON` | (phy, 1 = on / 0 = off, the same) | transmitter | measured |
| 0x873514 | `ROM_TX_GAIN` |  | transmit gain, all stages | code |
| 0x872e5c | `ROM_POWER_MEASURE` |  | sums of I*I, Q*Q, I*Q | code |
| 0x807dfc | `ROM_CRC32` | (data, bytes, crc) | start with ~0, invert the result; 13 cycles a byte | measured |
| 0x80c2d8 | `ROM_MD5_INIT` | (context) | context: 104 bytes | measured |
| 0x80c300 | `ROM_MD5_UPDATE` | (context, data, bytes) | 28 cycles a byte | measured |
| 0x80c248 | `ROM_MD5_FINAL` | (digest, context) |  | measured |
| 0x80f770 | `ROM_SHA1_INIT` | (context) | context: 104 bytes | measured |
| 0x80f700 | `ROM_SHA1_UPDATE` | (context, data, bytes) | 82 cycles a byte | measured |
| 0x80f7b0 | `ROM_SHA1_FINAL` | (context, digest) | the other way round than the other two | measured |
| 0x80fb34 | `ROM_SHA256_INIT` | (context) | context: 112 bytes | measured |
| 0x80fb84 | `ROM_SHA256_UPDATE` | (context, data, bytes) | 68 cycles a byte | measured |
| 0x80fa1c | `ROM_SHA256_FINAL` | (digest, context) |  | measured |
| 0x80fdb8 | `ROM_SHA256_BLOCKS` | (state, data, blocks, 0) | blocks of 64 bytes, for a SHA-256 of your own; state: 8 words | measured |
| 0x80d84c | `ROM_AES_KEY_ENCRYPT` | (schedule, key, bits) | 128, 192 or 256 bits; schedule: 240 bytes; returns the rounds | measured |
| 0x80d6c4 | `ROM_AES_KEY_DECRYPT` | (schedule, key, bits) | the same for the other direction | measured |
| 0x80d320 | `ROM_AES_ENCRYPT` | (schedule, rounds, from, to) | one block, 1190 cycles with 128 bits | measured |
| 0x80cf98 | `ROM_AES_DECRYPT` | (schedule, rounds, from, to) | one block | measured |
| 0x8738ac | `ROM_SENSE` | (phy, 1) | the temperature sensor, raw; changes PHY 0x4a4, 0x480 and 0x6da. With 2 another input: it follows the clock of the CPU at once, not understood | measured |
