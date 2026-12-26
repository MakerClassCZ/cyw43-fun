# A Thread device with OpenThread

A Thread device with [OpenThread](https://github.com/openthread/openthread). OpenThread runs in the Pico and uses the chip as its radio. It joins a network you already have, as Thread 1.1, is never a router, and comes back by itself after a reset.

The radio is the module [ieee802154](../../modules/ieee802154), which runs the Wi-Fi CPU at 160 MHz. That is overclocking.

Encryption and keys are the work of OpenThread and its Mbed TLS, both unchanged. The example adds the radio, the storage in the flash and the random numbers, which are made from the noise of the receiver and the oscillator of the Pico with SHA-256.

The network and its key stay in the flash as plain data, even when you flash another program, until you type `factoryreset`. Like the whole library it is meant for experiments and learning.

## Building it

It is only built if you say where OpenThread is: `-DOPENTHREAD_PATH=/path/to/openthread`. Tested with its commit b678a4f63 and the submodule `third_party/mbedtls/repo`.
