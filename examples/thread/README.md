# Thread device with OpenThread

[OpenThread](https://github.com/openthread/openthread) runs on the Pico and uses the Wi-Fi chip as its radio. The board joins an existing network as a Thread 1.1 end device, never as a router, and reconnects after a reset.

The radio module [ieee802154](../../modules/ieee802154) overclocks the Wi-Fi CPU to 160 MHz.

## Building

Pass the path to OpenThread: `-DOPENTHREAD_PATH=/path/to/openthread`. Without it the example is skipped. Tested with commit b678a4f63 and the submodule `third_party/mbedtls/repo`.

## Security

Encryption and key handling are done by unmodified OpenThread and its Mbed TLS. The example provides the radio, flash storage and random numbers, which are generated with SHA-256 from receiver noise and an oscillator in the Pico (the TRNG on RP2350).

The network key is stored unencrypted in flash. It stays there even after you flash another program; erase it with `factoryreset`. The example is intended for experiments, not production use.
