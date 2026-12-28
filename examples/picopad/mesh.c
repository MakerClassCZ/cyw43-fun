// Thread and Zigbee: goes through the 16 channels of IEEE 802.15.4 and lists the networks it hears.
// The chip program is modules/ieee802154. It only listens.
#include "screen.h"
#include "cyw_154.h"

enum { FIRST = 11, CHANNELS = 16, MOST = 24, ROWS = 7, DEVICES = 24, DWELL = 250 };  // ms

enum { UNKNOWN, ZIGBEE, THREAD };

static struct {
    uint16_t pan;
    uint8_t channel, kind, devices;
    uint32_t heard, last, device[DEVICES];
    int dbm;
} nets[MOST];

static struct {
    int dbm, peak;  // 1/8 dB
    uint32_t frames;
} channels[CHANNELS];

static uint32_t wanted, channel = FIRST, since, total, measured;

static int tune(uint32_t to) {
    cyw_154_heard_t old[4];
    int result = 0, e = cyw_154_tune(to, &result);
    while (!e && cyw_154_pop_frames(old, 4) > 0) {  // heard on the channel before
    }
    channel = to;
    since = now_ms();
    return first_error(e, result);
}

static int open(void) {
    int result = 0, e = cyw_run(&cyw_154);
    channel = wanted ? wanted : FIRST;
    since = now_ms();
    for (int i = 0; i < CHANNELS; i++)
        channels[i].dbm = channels[i].peak = -100 * 8;
    if (!e)
        e = cyw_154_start(channel, 0, &result);
    return first_error(e, result);
}

typedef struct {
    int pan;  // -1 = not in the frame
    int kind;
    uint32_t from;  // 0 = not in the frame
} frame_t;

static uint32_t get(const uint8_t *p, int bytes) {  // of a long address the last 4
    uint32_t v = 0;
    for (int i = 0; i < 4 && i < bytes; i++)
        v |= (uint32_t)p[i] << 8 * i;
    return v;
}

static frame_t parse(const uint8_t *f, int n) {  // f: without the length
    static const uint8_t sizes[4] = {0, 0, 2, 8};
    frame_t r = {.pan = -1};
    uint32_t c = f[0] | f[1] << 8, type = c & 7, to = c >> 10 & 3, from = c >> 14,
             version = c >> 12 & 3;
    bool secured = c >> 3 & 1, one_pan = c >> 6 & 1, to_pan = to, from_pan = from && !one_pan;
    int p = 2 + !(version == 2 && c >> 8 & 1);
    if (type > 1 && type != 3)
        return r;
    if (version == 2) {  // other rules for which network numbers are left out
        to_pan = to && !(one_pan && (!from || (to == 3 && from == 3)));
        from_pan = from && !one_pan && !(to == 3 && from == 3);
    }
    if (to_pan && p + 2 <= n)
        r.pan = get(f + p, 2);
    p += 2 * to_pan + sizes[to];
    if (from_pan && p + 2 <= n && (r.pan < 0 || r.pan == 0xffff))
        r.pan = get(f + p, 2);
    p += 2 * from_pan;
    if (from && p + sizes[from] <= n)
        r.from = get(f + p, sizes[from]) | (from == 2 ? 0x10000 : 0);
    p += sizes[from];
    if (type == 0 && p + 5 <= n)  // a beacon says which protocol it is
        r.kind = f[p + 4] == 3 ? THREAD : f[p + 4] == 0 ? ZIGBEE : UNKNOWN;
    else if (type == 1 && secured)  // Zigbee encrypts one layer higher
        r.kind = THREAD;
    else if (type == 1 && p + 1 <= n && (f[p] & 0x3c) == 0x08 && (f[p] & 3) < 2)
        r.kind = ZIGBEE;
    return r;
}

static void take(const cyw_154_heard_t *h) {
    frame_t f = parse(h->data + 1, h->data[0] - 2);
    int c = channel - FIRST, dbm = h->dbm * 8, place = 0;
    channels[c].frames++;
    total++;
    if (f.pan < 0 || f.pan == 0xffff)
        return;
    for (int i = 0; i < MOST; i++) {
        if (nets[i].heard && nets[i].pan == f.pan && nets[i].channel == channel) {
            place = i;
            break;
        }
        if (nets[i].last < nets[place].last)
            place = i;
        if (i == MOST - 1) {  // a new one takes the place of the oldest
            memset(&nets[place], 0, sizeof nets[place]);
            nets[place].dbm = dbm;
        }
    }
    nets[place].pan = f.pan;
    nets[place].channel = channel;
    if (f.kind)
        nets[place].kind = f.kind;
    nets[place].dbm += (dbm - nets[place].dbm) / 4;
    nets[place].heard++;
    nets[place].last = now_ms();
    int k = 0;
    while (k < nets[place].devices && nets[place].device[k] != f.from)
        k++;
    if (f.from && k == nets[place].devices && k < DEVICES)
        nets[place].device[nets[place].devices++] = f.from;
}

static int poll(void) {
    static cyw_154_heard_t h[4];
    int e = 0, k = cyw_154_pop_frames(h, 4), dbm = 0, i = channel - FIRST;
    if (k < 0)
        return k;
    for (int j = 0; j < k && !frozen; j++)
        take(&h[j]);
    if (now_ms() - measured >= 5) {
        measured = now_ms();
        if ((e = cyw_154_dbm_now(&dbm)) < 0)
            return e;
        if (!frozen) {
            channels[i].dbm += (dbm * 8 - channels[i].dbm) / 8;
            channels[i].peak = MAX(channels[i].peak - 1, dbm * 8);
        }
    }
    if (!wanted && now_ms() - since > DWELL)
        e = tune(channel == FIRST + CHANNELS - 1 ? FIRST : channel + 1);
    return e < 0 ? e : 1;
}

static int sort(int *order) {
    int k = 0;
    for (int i = 0; i < MOST; i++)
        if (nets[i].heard && now_ms() - nets[i].last < 120000) {
            int j = k++;
            for (; j && nets[order[j - 1]].dbm < nets[i].dbm; j--)
                order[j] = order[j - 1];
            order[j] = i;
        }
    return k;
}

static int height(int v) {  // -100 to -40 dBm in 60 pixels
    return clamp(v / 8 + 100, 1, 60);
}

static void draw(void) {
    static const char *const kinds[] = {"?", "Zigbee", "Thread"};

    enum { BOTTOM = 80 };

    char t[64];
    int order[MOST], k = sort(order);
    memset(lcd, BLACK, sizeof lcd);
    if (wanted)
        snprintf(t, sizeof t, "channel %lu", wanted);
    header("Thread and Zigbee", frozen ? "HOLD" : wanted ? t : "all channels", frozen ? RED : GREY);
    for (int i = 0; i < CHANNELS; i++) {
        int x = i * 20, h = height(channels[i].dbm);
        bool here = FIRST + i == (int)channel;
        fill(x + 1, BOTTOM - h, 18, h, here ? SKY : BLUE);
        fill(x + 1, BOTTOM - height(channels[i].peak), 18, 1, YELLOW);
        snprintf(t, sizeof t, "%d", FIRST + i);
        text(x + 4, BOTTOM + 2, t, here ? WHITE : GREY);
        if (channels[i].frames) {
            snprintf(t, sizeof t, channels[i].frames > 999 ? ">1k" : "%lu", channels[i].frames);
            text(x + 10 - (int)strlen(t) * 3, BOTTOM + 14, t, YELLOW);
        }
    }
    fill(0, 107, LCD_W, 1, GRID);
    text(4, 110, "network", GREY);
    text(64, 110, "ch", GREY);
    text(94, 110, "kind", GREY);
    text(142, 110, "devices", GREY);
    text(194, 110, "dBm", GREY);
    text(266, 110, "heard", GREY);
    text(310, 110, "s", GREY);
    for (int i = 0; i < ROWS && i < k; i++) {
        int j = order[i], y = 124 + i * 14, dbm = nets[j].dbm / 8;
        uint32_t age = (now_ms() - nets[j].last) / 1000;
        bool old = age > 15;
        snprintf(t, sizeof t, "%04x", nets[j].pan);
        text(4, y, t, old ? GREY : WHITE);
        snprintf(t, sizeof t, "%d", nets[j].channel);
        text(64, y, t, YELLOW);
        text(94, y, kinds[nets[j].kind], old ? GREY : SKY);
        snprintf(t, sizeof t, "%d%s", nets[j].devices, nets[j].devices == DEVICES ? "+" : "");
        text(142, y, t, GREY);
        snprintf(t, sizeof t, "%d", dbm);
        text(194, y, t, old ? GREY : WHITE);
        bar(218, y + 2, 40, dbm + 95, 55, old ? BLUE : SKY);
        snprintf(t, sizeof t, "%lu", nets[j].heard);
        text_right(296, y, t, GREY);
        snprintf(t, sizeof t, "%lu", age);
        text_right(316, y, t, old ? RED : GREY);
    }
    if (!k)
        text(4, 126, "listening...", GREY);
    snprintf(t, sizeof t, "%d networks, %lu frames", k, total);
    text(4, LCD_H - 13, t, GREY);
}

static void key(int c) {
    if (c == 'r')
        wanted = wanted == 26 ? 0 : wanted ? wanted + 1 : FIRST;
    if (c == 'l')
        wanted = wanted == FIRST ? 0 : wanted ? wanted - 1 : 26;
    if ((c == 'l' || c == 'r') && wanted)
        tune(wanted);
    if (c == 'x') {
        memset(nets, 0, sizeof nets);
        for (int i = 0; i < CHANNELS; i++)
            channels[i].frames = 0;
        total = 0;
    }
}

static void state(void) {
    int order[MOST], k = sort(order);
    cyw_154_count_t c = {0};
    cyw_154_read_count(&c);
    printf("%s, %d networks, %lu frames, good %lu, bad %lu, late %lu;",
           wanted ? "fixed" : "hopping", k, total, c.good, c.bad, c.behind);
    for (int i = 0; i < k; i++)
        printf(" ch %d kind %d devices %d heard %lu dBm %d,", nets[order[i]].channel,
               nets[order[i]].kind, nets[order[i]].devices, nets[order[i]].heard,
               nets[order[i]].dbm / 8);
    printf("\n");
}

static void icon(int x, int y, int colour) {  // five nodes, connected
    static const uint8_t p[5][2] = {{14, 0}, {0, 11}, {28, 11}, {5, 27}, {23, 27}};
    for (int a = 0; a < 5; a++) {
        fill(x + p[a][0], y + p[a][1], 5, 5, colour);
        for (int b = 0; b < a; b++)
            for (int i = 0; i <= 32; i++)
                lcd[y + 2 + p[a][1] + (p[b][1] - p[a][1]) * i / 32]
                   [x + 2 + p[a][0] + (p[b][0] - p[a][0]) * i / 32] = colour;
    }
}

const screen_t mesh = {
    .name = "Thread, Zigbee",
    .about = "networks on the channels 11 to 26",
    .keys = "left/right channel",
    .icon = icon,
    .open = open,
    .poll = poll,
    .draw = draw,
    .key = key,
    .state = state,
    .every = 100,
};
