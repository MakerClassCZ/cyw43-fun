# HTTPS in the chip

The TLS side runs in the chip, built from lwIP, [BearSSL](https://www.bearssl.org) and [micro-ecc](https://github.com/kmackay/micro-ecc). The Pico gives the chip a host name and exchanges plain text with it. The chip does DNS, TCP, TLS 1.2 and the check of the certificate, next to its Wi-Fi firmware. The program for the Pico gets web pages; the commands are at the top of `main.c`. For your own project take `tunnel.h`, it fits everything that runs over TLS.

- Two connections at a time. A new one to api.open-meteo.com takes 0.6 s, the next one goes on with the old session and takes 0.1 s. Data come with 230 to 460 KB/s, it depends on the cipher (measured on a PicoPad).
- It needs about 171 KB of the chip, 70 KB stay free for the firmware.
- The Pico holds the roots that it trusts in `roots.h`, 10 of them. `roots.py` makes it, add yours there.
- BearSSL does TLS and checks the certificates, micro-ecc has the elliptic curves. The example adds its own faster check of RSA signatures, SHA-256 and AES from the ROM of the chip, and the seed for the keys from the oscillator of the Pico. The dates of certificates are checked with the time from SNTP; without it the example gets no pages.
- Only connections to a server, no TLS 1.3. It uses the ports 40000 to 40999 of the common IP address.
- It is only built with `-DBEARSSL_PATH=/path/to/BearSSL -DMICRO_ECC_PATH=/path/to/micro-ecc`. Tested with the commits 7bea48e and 13d27b5.
