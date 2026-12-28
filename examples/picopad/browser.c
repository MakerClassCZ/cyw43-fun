// Receiver for the ESP-WebSDR page, https://espargos.net/espsdr/app/: 20 MHz of spectrum in Chrome
// or Edge. Speaks the serial protocol of ESP-SDR, version 6, written from its docs/protocol.md
// (github.com/ESPARGOS/esp-sdr). The recording and the spectra are in chip/burst.c.
#include "pico/stdio/driver.h"
#include "pico/stdio_usb.h"
#include "screen.h"
#include "burst.h"

#define NAME "C61"  // the page takes only names of ESP32 chips. CHIP? tells the truth

enum { MHZ_MIN = 2300, MHZ_MAX = 2860, GAIN_MAX = 32, RATE = 20000000 };

static uint32_t mhz = 2437, gain = 20, peak, total, rate;
static bool automatic = true, connected;
static uint8_t data[28 + BURST * 5 / 2 + 4];

static struct {
    bool on, keep;
    uint32_t log2, frames, ffts;
    uint64_t began, last, end;  // us; end 0 = until the page stops it
} spectra;

static void out(const void *from, int n) {
    stdio_usb.out_chars(from, n);
}

static void say(const char *s) {
    out(s, strlen(s));
    out("\n", 1);
}

static uint32_t crc(const uint8_t *p, uint32_t n) {
    static uint32_t table[256];
    uint32_t c = ~0u;
    for (uint32_t i = 0; i < 256 && !table[255]; i++) {
        uint32_t v = i;
        for (int k = 0; k < 8; k++)
            v = v >> 1 ^ (v & 1 ? 0xedb88320u : 0);
        table[i] = v;
    }
    while (n--)
        c = table[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}

static int tune(void) {
    int result = 0, e = burst_tune(mhz, gain, &result);
    return first_error(e, result);
}

static int open(void) {
    int result = 0, e = cyw_run(&burst);
    if (!e)
        e = burst_start(&result);
    spectra.on = false;
    return first_error(first_error(e, result), e || result ? 0 : tune());
}

static void adjust_gain(void) {  // keeps the peak in the upper part of the 13 bits
    static int weak;
    if (!automatic)
        return;
    // down at once, up slowly: most recordings fall between two frames
    if (peak > 3600) {
        weak = 0;
        gain -= MIN(gain, 3u);
    } else if (peak > 1100)
        weak = 0;
    else if (++weak >= 25 && gain < GAIN_MAX) {
        gain++;
        weak = 15;
    }
    burst_gain_to(gain);
}

static void record(uint32_t n, uint32_t mode, uint32_t bits) {
    burst_t b = {0};
    char t[48];
    if (!n || n > BURST || mode != 2) {
        say("ERR args");
        return;
    }
    uint32_t bytes = (n * bits * 2 + 7) / 8;
    int e = burst_record(n, bits, &b);
    if (e || burst_read_data(0, bytes, data)) {
        say("ERR capture");
        return;
    }
    peak = b.peak;
    snprintf(t, sizeof t, "DATA %lu %08lx %lu", n, crc(data, bytes), b.us);
    say(t);
    out(data, bytes);
    adjust_gain();
    total++;
}

// ---- spectra: they go out until the time is up or the page sends anything

static void end_spectra(int status, int by_page) {
    char t[160];
    spectra.on = false;
    burst_spectra(0, false);
    snprintf(t, sizeof t, "SPECEND %d 0 %lu %lu %lu 0 0 %lu 0 0 %lu %d", status, spectra.frames,
             spectra.ffts << spectra.log2, (uint32_t)(time_us_64() - spectra.began), spectra.frames,
             spectra.ffts, by_page);
    say(t);
}

static int send_spectrum(void) {
    static frame_t f;
    uint64_t now = time_us_64();
    if (!stdio_usb_connected()) {
        spectra.on = connected = false;
        return burst_spectra(0, false);
    }
    if (spectra.end && now > spectra.end) {
        end_spectra(0, 0);
        return 1;
    }
    int k = burst_pop_frames(&f, 1);
    if (k <= 0) {
        if (k < 0 || now - spectra.last > 500000)
            end_spectra(1, 0);
        return k;
    }
    burst_write_want(1);
    peak = f.peak;
    adjust_gain();
    uint32_t n = 1u << spectra.log2, span = (now - spectra.last) * (RATE / 1000000), c;
    uint64_t first = (spectra.last - spectra.began) * (RATE / 1000000);
    memcpy(data, "SPC1", 4);
    memcpy(data + 4, &spectra.frames, 4);
    memcpy(data + 8, &first, 8);
    memcpy(data + 16, &span, 4);
    memcpy(data + 20, &f.ffts, 2);
    data[22] = spectra.keep | 8;
    data[23] = gain;
    data[24] = data[25] = 0;
    data[26] = spectra.log2;
    data[27] = 2;
    memcpy(data + 28, f.bins, n);
    c = crc(data, 28 + n);
    memcpy(data + 28 + n, &c, 4);
    out(data, 32 + n);
    spectra.last = now;
    spectra.frames++;
    spectra.ffts += f.ffts;
    total++;
    if (time_us_64() - now > 400000)  // the page does not read any more
        end_spectra(0, 0);
    return 1;
}

static bool number(const char *s, uint32_t *v) {  // digits only
    if (!*s || strlen(s) > 6)
        return false;
    for (*v = 0; *s; s++) {
        if (*s < '0' || *s > '9')
            return false;
        *v = *v * 10 + *s - '0';
    }
    return true;
}

static void begin_spectra(char **word, int words) {
    // ms (0 = no end), 1, 1 or more, keep the largest, 2 = 20 MS/s, bins, 0 or 1
    uint32_t v[7] = {0, 1, 1, 0, 2, 2048, 0};
    char t[64];
    for (int i = 1; i < words; i++)
        if (!number(word[i], &v[i - 1])) {
            say("ERR args");
            return;
        }
    if (words < 6 || v[1] != 1 || !v[2] || v[3] > 1 || v[4] != 2 || v[5] < 256 || v[5] > BINS ||
        v[5] & (v[5] - 1) || v[6] > 1) {
        say("ERR spec");
        return;
    }
    memset(&spectra, 0, sizeof spectra);
    spectra.keep = v[3];
    spectra.log2 = 31 - __builtin_clz(v[5]);
    if (burst_spectra(spectra.log2, spectra.keep) || burst_write_want(1)) {
        say("ERR capture");
        return;
    }
    snprintf(t, sizeof t, "SPEC %lu %d %d %lu", v[5], RATE, BURST, mhz);
    say(t);
    spectra.on = true;
    spectra.began = spectra.last = time_us_64();
    if (v[0])
        spectra.end = spectra.began + v[0] * 1000ull;
}

static void line(const char *s) {
    static const struct {
        const char *ask, *answer;
    } fixed[] = {
        {"INFO", NAME "SDR 6 burst 8192"},
        {"CAPS",
         "CAPS UARTBAUD SERIALLEASE TUNEEXT GAIN HWAGC RXLIMITS VERSION SPEC SPECN SPECCAPS"},
        {"CHIP?", "CHIP CYW43439 on a Pico"},
        {"TRANSPORT?", "TRANSPORT USB 0"},
        {"VERSION?",
         "VERSION {\"revision\":\"unknown\",\"build_date\":\"2026-12-28\",\"build_timestamp\":"
         "\"2026-12-28T00:00:00Z\",\"profile\":\"cyw43439\"}"},
        {"SPECINFO?", "SPECINFO {\"continuous\":false,\"transports\":[\"USB\"],\"profiles\":["
                      "[20000000,2,256,1,1,0],[20000000,2,512,1,1,0],[20000000,2,1024,1,1,0],"
                      "[20000000,2,2048,1,1,0]]}"},
    };

    char copy[96], t[128], *word[8];
    int words = 0;
    uint32_t v, w;
    if (spectra.on)
        end_spectra(0, 1);
    if (!*s)
        return;
    connected = true;
    if (!strncmp(s, "SYNC ", 5)) {
        say(s);
        return;
    }
    for (unsigned i = 0; i < count_of(fixed); i++)
        if (!strcmp(s, fixed[i].ask)) {
            say(fixed[i].answer);
            return;
        }
    snprintf(copy, sizeof copy, "%s", s);
    for (char *p = strtok(copy, " "); p && words < 8; p = strtok(NULL, " "))
        word[words++] = p;
    if (!words)
        return;
#define IS(name, n) (words == (n) && !strcmp(word[0], name))
    if (IS("RELEASE", 1)) {
        connected = false;
        say("OK");
    } else if (IS("RANGE?", 1)) {
        snprintf(t, sizeof t, "RANGE %d %d 1", MHZ_MIN, MHZ_MAX);
        say(t);
    } else if (IS("LIMITS?", 1)) {
        snprintf(t, sizeof t,
                 "LIMITS {\"gain\":[0,%d,1],\"bandwidth\":null,\"rates\":[%d],\"bits\":[8,10]}",
                 GAIN_MAX, RATE);
        say(t);
    } else if (IS("GAIN?", 1)) {
        snprintf(t, sizeof t, "GAIN %s %lu 0 %d", automatic ? "HARDWARE" : "MANUAL", gain,
                 GAIN_MAX);
        say(t);
    } else if (IS("GAIN", 2) && !strcmp(word[1], "HARDWARE")) {
        automatic = true;
        say("OK");
    } else if (IS("GAIN", 3) && !strcmp(word[1], "MANUAL") && number(word[2], &v) &&
               v <= GAIN_MAX) {
        automatic = false;
        gain = v;
        say(burst_gain_to(gain) ? "ERR capture" : "OK");
    } else if (IS("FREQ", 2) && number(word[1], &v) && v >= MHZ_MIN && v <= MHZ_MAX) {
        w = mhz;
        mhz = v;
        if (!tune())
            say("OK");
        else {
            mhz = w;
            tune();
            say("ERR pll");
        }
    } else if (IS("CAP16", 3) && number(word[1], &v) && number(word[2], &w))
        record(v, w, 8);
    else if (IS("CAP20", 3) && number(word[1], &v) && number(word[2], &w))
        record(v, w, 10);
    else if (words > 1 && !strcmp(word[0], "SPEC"))
        begin_spectra(word, words);
    else
        say(!strcmp(word[0], "GAIN") || !strcmp(word[0], "FREQ") || !strncmp(word[0], "CAP", 3)
                ? "ERR args"
                : "ERR command");
#undef IS
}

static int poll(void) {
    static uint32_t t, before;
    int k = spectra.on ? send_spectrum() : 0;
    if (k < 0)
        return k;
    if (now_ms() - t < 1000)
        return 0;
    rate = (total - before) * 1000 / (now_ms() - t);
    before = total;
    t = now_ms();
    if (!spectra.on && !cyw_ready(&burst))
        return CYW_E_TIMEOUT;
    return 1;
}

static void draw(void) {
    char t[64];
    memset(lcd, BLACK, sizeof lcd);
    header("SDR in the browser", connected ? "connected" : "waiting", connected ? YELLOW : GREY);
    snprintf(t, sizeof t, "center   %lu MHz", mhz);
    text(20, 40, t, WHITE);
    text(20, 56, "span     20 MHz", WHITE);
    snprintf(t, sizeof t, "gain     %ld dB %s", (long)gain * 3 - 8,
             automatic ? "automatic" : "manual");
    text(20, 72, t, WHITE);
    snprintf(t, sizeof t, "%s %lu/s", spectra.on ? "spectra " : "bursts  ", rate);
    text(20, 88, t, WHITE);
    bar(20, 108, 280, peak, 4095, peak > 4000 ? RED : SKY);
    text(20, 140, "In Chrome or Edge on the computer open", GREY);
    text(20, 156, "espargos.net/espsdr/app", YELLOW);
    text(20, 172, "press Connect and choose this board.", GREY);
}

static void key(int c) {}

static void state(void) {
    printf("%lu MHz, gain %lu, peak %lu, %lu sent, %lu/s\n", mhz, gain, peak, total, rate);
}

static void icon(int x, int y, int colour) {  // a window with a spectrum
    static const uint8_t h[] = {2, 4, 3, 9, 14, 8, 3, 5, 2};
    fill(x, y + 2, 32, 5, colour);
    fill(x, y + 2, 1, 28, colour);
    fill(x + 31, y + 2, 1, 28, colour);
    fill(x, y + 29, 32, 1, colour);
    for (int i = 0; i < 9; i++)
        fill(x + 3 + i * 3, y + 27 - h[i], 2, h[i], colour);
}

const screen_t browser = {
    .name = "Web browser",
    .about = "20 MHz of spectrum on a web page",
    .keys = "controlled from the page",
    .icon = icon,
    .open = open,
    .poll = poll,
    .draw = draw,
    .key = key,
    .line = line,
    .state = state,
};
