// Wi-Fi networks: the chip receives the beacons, chip/beacons.c
#include "screen.h"
#include "beacons.h"

enum { MOST = 48, ROWS = 13 };

static struct {
    beacon_t b;
    uint32_t heard, last;
    int dbm;  // 1/8 dB
} nets[MOST];

static uint32_t channel, total;
static int top;

static int open(void) {
    int result = 0, e = cyw_run(&beacons);
    if (!e)
        e = beacons_start(channel, &result);
    return first_error(e, result);
}

static void take(const beacon_t *b) {
    int place = 0;
    for (int i = 0; i < MOST; i++) {
        if (nets[i].heard && !memcmp(nets[i].b.bssid, b->bssid, 6)) {
            place = i;
            break;
        }
        if (nets[i].last < nets[place].last)
            place = i;
        if (i == MOST - 1)
            nets[place].heard = 0;  // a new one takes the place of the oldest
    }
    int dbm = b->dbm * 8;
    nets[place].dbm = nets[place].heard ? nets[place].dbm + (dbm - nets[place].dbm) / 4 : dbm;
    nets[place].b = *b;
    nets[place].heard++;
    nets[place].last = now_ms();
    total++;
}

static int poll(void) {
    static beacon_t b[4];
    int k = beacons_pop_beacons(b, 4);
    for (int i = 0; i < k && !frozen; i++)
        take(&b[i]);
    static uint32_t t;
    if (!k && now_ms() - t > 500)  // the times change
        k = 1;
    if (k)
        t = now_ms();
    return k;
}

static int sort(int *order) {  // the strongest first
    int k = 0;
    for (int i = 0; i < MOST; i++)
        if (nets[i].heard && now_ms() - nets[i].last < 60000) {
            int j = k++;
            for (; j && nets[order[j - 1]].dbm < nets[i].dbm; j--)
                order[j] = order[j - 1];
            order[j] = i;
        }
    return k;
}

static const char *security(uint32_t s) {
    return s & ENTERPRISE              ? "802.1X"
           : (s & 12) == (WPA2 | WPA3) ? "WPA2/3"
           : s & WPA3                  ? "WPA3"
           : s & WPA2                  ? "WPA2"
           : s & WPA                   ? "WPA"
           : s & OWE                   ? "OWE"
           : s & WEP                   ? "WEP"
                                       : "open";
}

static void draw(void) {
    char t[64];
    int order[MOST], k = sort(order);
    memset(lcd, BLACK, sizeof lcd);
    if (channel)
        snprintf(t, sizeof t, "channel %lu", channel);
    header("Wi-Fi networks", frozen ? "HOLD" : channel ? t : "all channels", frozen ? RED : GREY);
    fill(0, 17, LCD_W, 1, GRID);
    text(4, 20, "network", GREY);
    text(160, 20, "ch", GREY);
    text(178, 20, "keys", GREY);
    text(220, 20, "dBm", GREY);
    text(310, 20, "s", GREY);
    top = clamp(top, 0, k > ROWS ? k - ROWS : 0);
    for (int i = 0; i < ROWS && i + top < k; i++) {
        const beacon_t *b = &nets[order[i + top]].b;
        int y = 34 + i * 15, dbm = nets[order[i + top]].dbm / 8;
        uint32_t age = (now_ms() - nets[order[i + top]].last) / 1000;
        bool old = age > 10, hidden = !b->length || !b->name[0];
        if (hidden)
            snprintf(t, sizeof t, "(hidden) %02x:%02x:%02x", b->bssid[3], b->bssid[4], b->bssid[5]);
        else
            snprintf(t, 26, "%.*s", b->length, b->name);
        text(4, y, t, old || hidden ? GREY : WHITE);
        snprintf(t, sizeof t, "%2d", b->channel);
        text(160, y, t, YELLOW);
        text(178, y, security(b->security), b->security > WPA ? GREY : RED);
        snprintf(t, sizeof t, "%d", dbm);
        text(220, y, t, old ? GREY : WHITE);
        bar(244, y + 2, 50, dbm + 95, 55, old ? BLUE : SKY);
        snprintf(t, sizeof t, "%lu", age);
        text_right(316, y, t, old ? RED : GREY);
    }
    if (!k)
        text(4, 40, "listening...", GREY);
    snprintf(t, sizeof t, "%d networks, %lu beacons", k, total);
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
    if (c == 'l' || c == 'r') {
        channel = (channel + (c == 'r' ? 1 : 13)) % 14;
        beacons_channel(channel, &result);
    }
    if (c == 'x') {
        memset(nets, 0, sizeof nets);
        total = 0;
    }
}

static void state(void) {
    int order[MOST];
    beacon_count_t c = {0};
    beacons_read_count(&c);
    printf("%d networks, %lu beacons, good %lu, bad %lu, channel %lu\n", sort(order), total, c.good,
           c.bad, c.channel);
}

static void icon(int x, int y, int colour) {  // three arcs above a dot
    for (int j = 0; j < 27; j++)
        for (int i = -16; i < 16; i++) {
            int h = 26 - j, r = i * i + h * h;
            bool inside = h >= (i < 0 ? -i : i);
            if (r <= 9 || (inside && ((r >= 64 && r <= 121) || (r >= 225 && r <= 324) ||
                                      (r >= 484 && r <= 625))))
                lcd[y + j + 2][x + 16 + i] = colour;
        }
}

const screen_t networks = {
    .name = "Wi-Fi networks",
    .about = "beacons received without the Wi-Fi firmware",
    .keys = "left/right channel   up/down scroll",
    .icon = icon,
    .open = open,
    .poll = poll,
    .draw = draw,
    .key = key,
    .state = state,
    .every = 200,
};
