# TLS offload

The Wi-Fi chip runs a TLS 1.2 client alongside its firmware. The Pico passes it a host name and exchanges plain text; the chip handles DNS, TCP, TLS and certificate verification. The example downloads web pages, with commands listed at the top of `main.c`. To use another protocol over TLS, copy `tunnel.h` into your project.

It uses lwIP, [BearSSL](https://www.bearssl.org) for TLS and certificates, and [micro-ecc](https://github.com/kmackay/micro-ecc) for elliptic curves. The example adds faster RSA signature verification, SHA-256 and AES from the chip ROM, and a random seed from an oscillator in the Pico (the TRNG on RP2350).

## Building

Pass the paths to both libraries: `-DBEARSSL_PATH=/path/to/BearSSL -DMICRO_ECC_PATH=/path/to/micro-ecc`. Without them the example is skipped. Tested with commits 7bea48e and 13d27b5.

## Details

- **Connections:** two at a time, client only, no TLS 1.3. Local ports 40000 to 40999 of the shared IP address are reserved for it.
- **Speed**, measured on a PicoPad: 0.6 s for a new connection to api.open-meteo.com, 0.1 s with session resumption. Throughput is 230 to 460 KB/s depending on the cipher.
- **Memory:** about 171 KB on the chip; 70 KB stays free for the firmware.
- **Certificates:** the 10 trusted root certificates are in `roots.h`. To add others, edit `roots.py`, which generates it. Validity dates are checked against SNTP time; without it the example downloads nothing.
