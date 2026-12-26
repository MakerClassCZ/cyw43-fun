# A Zigbee light

A Zigbee light, the LED of the board, with [avr-zigbee](https://github.com/dantudose/avr-zigbee). It joins the coordinator you already have and can be switched from both sides.

The radio is the module [ieee802154](../../modules/ieee802154), which runs the Wi-Fi CPU at 160 MHz. That is overclocking.

It is an end device that always listens, and comes back by itself after a reset. It stays on the channel where it joined. `j` with another channel only gives up the network it has when it finds an open one there. The LED blinks when the coordinator asks the light to identify itself.

Encryption is the work of avr-zigbee. The network and its key stay in the flash as plain data until you type `l`, which erases them.

## Building it

It is only built if you say where avr-zigbee is: `-DAVR_ZIGBEE_PATH=/path/to/avr-zigbee`, commit c447804.

## Tested

With Zigbee2MQTT 2.14.4 and an ESP32-C6 as its adapter ([esp-coordinator](https://github.com/tostmann/esp-coordinator) 1.5.83): pairing, switching from both sides, identify, binding, reporting, and coming back after a restart of the board and after 40 s without the coordinator. Zigbee2MQTT calls the light "not supported", but makes a definition for it by itself. Not tested with ZHA or an adapter of another maker.
