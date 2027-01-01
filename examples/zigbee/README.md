# Zigbee light

Controls the LED of the board as a Zigbee light, using [avr-zigbee](https://github.com/dantudose/avr-zigbee). It joins an existing coordinator and can be switched from the coordinator or the board.

The radio module [ieee802154](../../modules/ieee802154) overclocks the Wi-Fi CPU to 160 MHz.

The light is an always-listening end device and reconnects after a reset. It stays on the channel where it joined. The command `j` with another channel leaves the current network only if an open one is found there. The LED blinks on an identify request.

## Building

Pass the path to avr-zigbee: `-DAVR_ZIGBEE_PATH=/path/to/avr-zigbee`, commit c447804. Without it the example is skipped.

## Security

Encryption is done by avr-zigbee. The network key is stored unencrypted in flash; erase it with the command `l`.

## Test results

Works with Zigbee2MQTT 2.14.4 and an ESP32-C6 adapter ([esp-coordinator](https://github.com/tostmann/esp-coordinator) 1.5.83): pairing, switching from both sides, identify, binding, reporting, and reconnecting after a restart of the board or an outage of the coordinator. Zigbee2MQTT lists the light as "not supported" but generates a working definition. ZHA and other adapters were not tested.
