// Made by tools/gen_regs.py from regs/rom.csv. Functions in the ROM of the CYW43439; call with CYW_ROM(name, ...).
// Valid while cyw_rom_ok() is true.
#pragma once
#define ROM_MEMSET           0x8070acu  // (to, value, bytes)
#define ROM_DELAY_US         0x80bab4u  // (us) needs the function at [0x124] and MHz at [0x3b4]
#define ROM_CORE_RESET       0x800a34u  // reset of a core through its wrapper
#define ROM_MAC_RESET        0x84e668u
#define ROM_PHY_MOD          0x86bf38u  // (phy, reg, mask, value)
#define ROM_PHY_READ         0x86bf78u  // (phy, reg)
#define ROM_PHY_WRITE        0x86bf9cu  // (phy, reg, value)
#define ROM_PHY_WRITE_LIST   0x86bfa8u  // (phy, list, count)
#define ROM_RADIO_READ       0x86c064u  // (phy, reg)
#define ROM_RADIO_MOD        0x86bedcu  // (phy, reg, mask, value)
#define ROM_RADIO_WRITE      0x86e2f8u  // (phy, reg, value)
#define ROM_TABLE_WRITE      0x874960u  // (phy, desc) desc: pointer, count, table, offset, bits
#define ROM_TABLE_READ       0x8721ccu  // (phy, desc) same description
#define ROM_GCD              0x86d350u  // (a, b)
#define ROM_PHY_PULSE        0x8712ecu  // (phy) start of the PHY setup
#define ROM_PHY_PRE          0x86f8d8u  // (phy) PHY 0x448, 0x408
#define ROM_AGC_INIT         0x86f2e8u  // (phy) thresholds and AGC, about 90 registers
#define ROM_RADIO_INIT       0x871668u  // (phy) radio on, RC calibration, ADC
#define ROM_RX_OFF           0x86e95cu  // (phy, 1 = off / 0 = on)
#define ROM_RADIO_TUNE       0x8714e4u  // (phy, channel) with the calibration of the oscillator
#define ROM_VCO_CAL          0x8720a4u  // (phy)
#define ROM_CHANNEL_PHY      0x873d6cu  // (phy, channel) PHY registers that depend on the channel
#define ROM_CHANNEL_MORE     0x8725a8u  // (phy, channel)
#define ROM_LOWPASS          0x8719a8u  // (phy, 2, 2, 2, 1) analog filter of the transmitter
#define ROM_DC_CAL           0x86fdd4u  // (phy, 3, 10) DC offset calibration
#define ROM_CHANNEL_RATIOS   0x8723e0u  // 0x9ad, 0x9ae, 0x9b1
#define ROM_SFO              0x8733d4u  // 0x657, 0x658
#define ROM_RESAMPLER        0x873ce0u  // 0x980 to 0x987
#define ROM_GAIN_SET         0x872484u  // receive gain, all stages
#define ROM_GAIN_MANUAL      0x872534u  // manual gain on
#define ROM_TX_ON            0x874478u  // (phy, 1 = on / 0 = off, the same) transmitter
#define ROM_TX_GAIN          0x873514u  // transmit gain, all stages
#define ROM_POWER_MEASURE    0x872e5cu  // sums of I*I, Q*Q, I*Q
#define ROM_CRC32            0x807dfcu  // (data, bytes, crc) start with ~0, invert the result; 13 cycles a byte
#define ROM_MD5_INIT         0x80c2d8u  // (context) context: 104 bytes
#define ROM_MD5_UPDATE       0x80c300u  // (context, data, bytes) 28 cycles a byte
#define ROM_MD5_FINAL        0x80c248u  // (digest, context)
#define ROM_SHA1_INIT        0x80f770u  // (context) context: 104 bytes
#define ROM_SHA1_UPDATE      0x80f700u  // (context, data, bytes) 82 cycles a byte
#define ROM_SHA1_FINAL       0x80f7b0u  // (context, digest) the other way round than the other two
#define ROM_SHA256_INIT      0x80fb34u  // (context) context: 112 bytes
#define ROM_SHA256_UPDATE    0x80fb84u  // (context, data, bytes) 68 cycles a byte
#define ROM_SHA256_FINAL     0x80fa1cu  // (digest, context)
#define ROM_SHA256_BLOCKS    0x80fdb8u  // (state, data, blocks, 0) blocks of 64 bytes, for a SHA-256 of your own; state: 8 words
#define ROM_AES_KEY_ENCRYPT  0x80d84cu  // (schedule, key, bits) 128, 192 or 256 bits; schedule: 240 bytes; returns the rounds
#define ROM_AES_KEY_DECRYPT  0x80d6c4u  // (schedule, key, bits) the same for the other direction
#define ROM_AES_ENCRYPT      0x80d320u  // (schedule, rounds, from, to) one block, 1190 cycles with 128 bits
#define ROM_AES_DECRYPT      0x80cf98u  // (schedule, rounds, from, to) one block
#define ROM_SENSE            0x8738acu  // (phy, 1) the temperature sensor, raw; changes PHY 0x4a4, 0x480 and 0x6da. With 2 another input: it follows the clock of the CPU at once, not understood
