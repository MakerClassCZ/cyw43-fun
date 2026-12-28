// Bluetooth LE: the chip receives advertisements with its Wi-Fi radio, chip/adverts.c
#include <stdlib.h>
#include "screen.h"
#include "adverts.h"

enum { MOST = 64, ROWS = 13, GAIN = 22 };  // GAIN: 58 dB

static struct {
    uint8_t address[6];
    uint32_t heard, last;
    int db;  // 1/8 dB, relative
    char name[27], kind[27];
} devices[MOST];

static uint32_t channel, total;
static int top;

static int open(void) {
    int result = 0, e = cyw_run(&adverts);
    if (!e)
        e = adverts_start(channel, GAIN, &result);
    return first_error(e, result);
}

static void copy_name(char *to, const uint8_t *from, int n) {
    snprintf(to, 27, "%.*s", n, (const char *)from);
}

static int s16(const uint8_t *p) {
    return (int16_t)(p[0] | p[1] << 8);
}

static void climate(char *to, int tenths, int humidity) {
    snprintf(to, 27, "%s%d.%d C  %d %%", tenths < 0 ? "-" : "", abs(tenths) / 10, abs(tenths) % 10,
             humidity);
}

static const char *maker(int id, int what) {
    switch (id) {
    case 0x004c:
        return what == 0x02   ? "iBeacon"
               : what == 0x07 ? "Apple earphones"
               : what == 0x09 ? "Apple AirPlay"
               : what == 0x12 ? "Apple Find My"
                              : "Apple device";
    case 0x0006:
        return "Microsoft device";
    case 0x0075:
        return "Samsung device";
    case 0x00e0:
        return "Google device";
    case 0x0499:
        return "Ruuvi sensor";
    }
    return NULL;
}

static const char *service(int id) {
    switch (id) {
    case 0xfcd2:
        return "BTHome sensor";
    case 0xfe95:
        return "Xiaomi device";
    case 0xfeaa:
        return "Eddystone / Find Hub";
    case 0xfd5a:
        return "Samsung SmartTag";
    case 0xfe2c:
        return "Google Fast Pair";
    case 0xfef3:
        return "Google Nearby";
    }
    return NULL;
}

static void describe(int i, const advert_t *a) {  // elements: length, type, data
    char *kind = devices[i].kind;
    for (int p = 0; p + 1 < a->length && a->data[p]; p += a->data[p] + 1) {
        int n = a->data[p] - 1, type = a->data[p + 1];
        const uint8_t *d = &a->data[p + 2];
        const char *k = NULL;
        if (n < 0 || p + 2 + n > a->length)
            return;
        int id = n >= 2 ? d[0] | d[1] << 8 : 0;
        if ((type == 8 || type == 9) && n)
            copy_name(devices[i].name, d, n);
        else if (type == 0xff && n >= 2) {
            k = maker(id, n > 2 ? d[2] : 0);
            if (!k && !*kind)
                snprintf(kind, 27, "maker %04x", id);
        } else if (type == 0x16 && id == 0x181a && n == 15)  // thermometers, pvvx firmware
            climate(kind, s16(d + 8) / 10, s16(d + 10) / 100);
        else if (type == 0x16 && id == 0x181a && n == 13)  // the same, atc1441
            climate(kind, (int16_t)(d[8] << 8 | d[9]), d[10]);
        else if (type == 0x16 && n >= 2)
            k = service(id);
        if (k)
            snprintf(kind, 27, "%s", k);
    }
}

static void take(const advert_t *a) {
    int type = a->type & 15, place = 0;
    if (type != 0 && type != 2 && type != 4 && type != 6)  // not from the device itself
        return;
    for (int i = 0; i < MOST; i++) {
        if (devices[i].heard && !memcmp(devices[i].address, a->address, 6)) {
            place = i;
            break;
        }
        if (devices[i].last < devices[place].last)
            place = i;
        if (i == MOST - 1)  // a new one takes the place of the oldest
            memset(&devices[place], 0, sizeof devices[place]);
    }
    int db = db8((uint32_t)a->level * a->level * 16) - a->gain * 3 * 8;
    devices[place].db =
        devices[place].heard ? devices[place].db + (db - devices[place].db) / 4 : db;
    memcpy(devices[place].address, a->address, 6);
    devices[place].heard++;
    devices[place].last = now_ms();
    describe(place, a);
    total++;
}

static int poll(void) {
    static advert_t a[4];
    static uint32_t t;
    int k = adverts_pop_adverts(a, 4);
    for (int i = 0; i < k && !frozen; i++)
        take(&a[i]);
    if (!k && now_ms() - t > 500)  // the times change
        k = 1;
    if (k)
        t = now_ms();
    return k;
}

static int sort(int *order) {  // the strongest first
    int k = 0;
    for (int i = 0; i < MOST; i++)
        if (devices[i].heard && now_ms() - devices[i].last < 60000) {
            int j = k++;
            for (; j && devices[order[j - 1]].db < devices[i].db; j--)
                order[j] = order[j - 1];
            order[j] = i;
        }
    return k;
}

static void draw(void) {
    char t[64];
    int order[MOST], k = sort(order);
    memset(lcd, BLACK, sizeof lcd);
    if (channel)
        snprintf(t, sizeof t, "channel %lu", channel);
    header("Bluetooth LE", frozen ? "HOLD" : channel ? t : "channels 37-39", frozen ? RED : GREY);
    fill(0, 17, LCD_W, 1, GRID);
    text(4, 20, "address", GREY);
    text(82, 20, "name / kind", GREY);
    text(232, 20, "signal", GREY);
    text(272, 20, "heard", GREY);
    text(310, 20, "s", GREY);
    top = clamp(top, 0, k > ROWS ? k - ROWS : 0);
    for (int i = 0; i < ROWS && i + top < k; i++) {
        int j = order[i + top], y = 34 + i * 15;
        const uint8_t *a = devices[j].address;
        const char *name = devices[j].name, *kind = devices[j].kind;
        uint32_t age = (now_ms() - devices[j].last) / 1000;
        bool old = age > 10;
        snprintf(t, sizeof t, "%02x%02x%02x%02x%02x%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
        text(4, y, t, GREY);
        snprintf(t, 25, "%s", *name ? name : *kind ? kind : "-");
        text(82, y, t, old ? GREY : *name ? WHITE : SKY);
        bar(232, y + 2, 36, devices[j].db / 8 + 45, 45, old ? BLUE : SKY);
        snprintf(t, sizeof t, "%lu", devices[j].heard);
        text_right(302, y, t, GREY);
        snprintf(t, sizeof t, "%lu", age);
        text_right(318, y, t, old ? RED : GREY);
    }
    if (!k)
        text(4, 40, "listening...", GREY);
    snprintf(t, sizeof t, "%d devices, %lu packets, heard by the Wi-Fi radio", k, total);
    text(4, LCD_H - 13, t, GREY);
    if (k > ROWS) {
        snprintf(t, sizeof t, "%d-%d", top + 1, top + ROWS);
        text_right(LCD_W - 4, LCD_H - 13, t, YELLOW);
    }
}

static void key(int c) {
    int result;
    if (c == 'u')
        top -= 6;
    if (c == 'd')
        top += 6;
    if (c == 'r')
        channel = channel == 39 ? 0 : channel ? channel + 1 : 37;
    if (c == 'l')
        channel = channel == 37 ? 0 : channel ? channel - 1 : 39;
    if (c == 'l' || c == 'r')
        adverts_start(channel, GAIN, &result);
    if (c == 'x') {
        memset(devices, 0, sizeof devices);
        total = 0;
    }
}

static void state(void) {
    int order[MOST], k = sort(order);
    advert_count_t c = {0};
    adverts_read_count(&c);
    printf("%d devices, %lu packets, bursts %lu, found %lu, good %lu, bad %lu;", k, total, c.bursts,
           c.found, c.good, c.bad);
    for (int i = 0; i < k; i++)
        printf(" %d", devices[order[i]].db / 8);
    printf("\n");
}

static void line(int x0, int y0, int x1, int y1, int colour) {
    for (int i = 0; i <= 32; i++)
        fill(x0 + (x1 - x0) * i / 32, y0 + (y1 - y0) * i / 32, 2, 2, colour);
}

static void icon(int x, int y, int colour) {
    line(x + 15, y, x + 15, y + 30, colour);
    line(x + 15, y, x + 23, y + 8, colour);
    line(x + 23, y + 8, x + 7, y + 22, colour);
    line(x + 7, y + 8, x + 23, y + 22, colour);
    line(x + 23, y + 22, x + 15, y + 30, colour);
}

const screen_t bluetooth = {
    .name = "Bluetooth LE",
    .about = "advertisements through the Wi-Fi radio",
    .keys = "left/right channel   up/down scroll",
    .icon = icon,
    .open = open,
    .poll = poll,
    .draw = draw,
    .key = key,
    .state = state,
    .every = 200,
};
