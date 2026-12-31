// 2.4 GHz radio toolkit for the PicoPad with a Pico W: six programs for the Wi-Fi chip, their
// results on the display. The Wi-Fi firmware is not used.
//
// Menu: arrows, A opens. In a program: B menu, Y next program, A hold, X clear, arrows as the menu
// says. A program on the PC opens its screen by itself: rtl_tcp.py the one for SDR programs, the
// ESP-WebSDR page the one for the browser.
//
// Lines from USB for tests: key u|d|l|r|a|b|x|y, open 1 to 6, state, shot
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "pico/stdio_usb.h"
#include <stdlib.h>
#include "screen.h"

static const screen_t *const screens[] = {&spectrum, &networks, &bluetooth, &mesh, &sdr, &browser};

enum { SCREENS = count_of(screens), SDR = 4, BROWSER = 5 };

static const screen_t *open;  // NULL = menu
static int chosen, error;
static uint32_t failed_at, errors;
static bool changed;
bool frozen;

int first_error(int a, int b) {
    return a ? a : b;
}

int db8(uint32_t power) {
    if (power < 16)
        return 0;
    int k = 31 - __builtin_clz(power);
    uint32_t m = k >= 8 ? power >> (k - 8) : power << (8 - k);   // 256 to 511
    uint32_t f = m - 256, l = f + ((f * (256 - f) * 88) >> 16);  // 256 * log2(1 + f / 256)
    return ((k - 4) * 256 + l) * 6165 >> 16;                     // 80 * log10(2) / 256
}

static void show_now(void) {
    for (lcd_show(); lcd_busy();)
        lcd_step();
    lcd_light(true);
}

static void message(const char *a, const char *b) {
    while (lcd_busy())
        lcd_step();
    memset(lcd, BLACK, sizeof lcd);
    text(20, 100, a, WHITE);
    text(20, 116, b, GREY);
    show_now();
}

static void draw_menu(void) {
    memset(lcd, BLACK, sizeof lcd);
    text(10, 6, "2.4 GHz radio toolkit", WHITE);
    text(10, 20, "own code in the Wi-Fi chip, no Wi-Fi firmware", GREY);
    for (int i = 0; i < SCREENS; i++) {
        int x = 6 + i % 2 * 156, y = 38 + i / 2 * 50;
        bool s = i == chosen;
        fill(x, y, 152, 46, s ? SELECTED : BLACK);
        if (s)
            fill(x, y, 3, 46, SKY);
        screens[i]->icon(x + 10, y + 7, s ? SKY : BLUE);
        text(x + 50, y + 17, screens[i]->name, s ? WHITE : GREY);
    }
    fill(6, 190, LCD_W - 12, 1, GRID);
    text(10, 195, screens[chosen]->about, WHITE);
    text(10, 209, screens[chosen]->keys, GREY);
    text(10, 225, "A open/hold  B menu  X clear  Y next", YELLOW);
}

static void fail(int e) {
    error = e;
    errors++;
    failed_at = now_ms();
    message(open->name, cyw_strerror(e));
}

static void start(void) {
    error = 0;
    int e = open->open();
    if (e < 0)
        fail(e);
}

static void open_screen(int i) {
    chosen = i;
    open = screens[i];
    frozen = false;
    message(open->name, "starting...");
    start();
}

static void close_screen(void) {
    open = NULL;
    cyw_down();
    changed = true;
}

static void key(int c) {
    if (!open) {
        if (c == 'l' || c == 'r')
            chosen ^= 1;
        else if (c == 'u' || c == 'd')
            chosen = (chosen + (c == 'd' ? 2 : SCREENS - 2)) % SCREENS;
        else if (c == 'a')
            open_screen(chosen);
        changed = true;
    } else if (c == 'b')
        close_screen();
    else if (c == 'y')
        open_screen((chosen + 1) % SCREENS);
    else if (c == 'a')
        frozen = !frozen, changed = true;
    else if (!error)
        open->key(c), changed = true;
}

static void command(const char *s) {  // a line from USB
    if (!strncmp(s, "key ", 4))
        key(s[4]);
    else if (!strncmp(s, "open ", 5) && s[5] >= '1' && s[5] < '1' + SCREENS)
        open_screen(s[5] - '1');
    else if (!strcmp(s, "shot"))
        lcd_dump();
    else if (!strcmp(s, "state")) {
        printf("STATE %s, errors %lu, now %s; ", open ? open->name : "menu", errors,
               cyw_strerror(error));
        if (open && !error)
            open->state();
        else
            printf("\n");
    } else {
        int to = s[0] == 'F' && strtoul(s + 1, NULL, 10) ? SDR
                 : !strncmp(s, "SYNC ", 5)               ? BROWSER
                                                         : -1;
        if (to >= 0 && open != screens[to])
            open_screen(to);
        if (open && open->line && !error)
            open->line(s);
    }
}

static void read_usb(void) {
    static char line[96];
    static uint32_t n;
    for (int c; (c = getchar_timeout_us(0)) >= 0;) {
        if (c == '\n' || c == '\r') {
            line[n] = 0;
            n = 0;
            command(line);
        } else if (n < sizeof line - 1)
            line[n++] = c;
    }
}

static void read_buttons(void) {
    static const uint8_t pins[] = {4, 5, 3, 2, 7, 6, 9, 8};
    static uint32_t was, since;
    static bool ready;
    if (!ready) {
        for (int i = 0; i < 8; i++) {
            gpio_init(pins[i]);
            gpio_pull_up(pins[i]);
        }
        ready = true;
        return;
    }
    if (now_ms() - since < 30)  // they bounce
        return;
    uint32_t down = 0;
    for (int i = 0; i < 8; i++)
        down |= !gpio_get(pins[i]) << i;
    uint32_t pressed = down & ~was;
    if (down != was)
        since = now_ms();
    was = down;
    for (int i = 0; i < 8; i++)
        if (pressed >> i & 1)
            key("udlrabxy"[i]);
}

int main(void) {
#if PICO_RP2040
    set_sys_clock_khz(200000, true);  // for the filter in ../sdr/stream.c
#endif
    stdio_init_all();
    stdio_set_translate_crlf(&stdio_usb, false);  // the SDR programs get binary data
    lcd_init();
    cyw_check(cyw_wifi_set_mhz(160));  // Thread and SDR need all of it
    changed = true;
    uint32_t drawn = 0;
    while (true) {
        read_usb();
        read_buttons();
        if (open && error) {
            if (now_ms() - failed_at > 2000) {
                cyw_up();
                start();
            }
            continue;
        }
        int e = open ? open->poll() : 0;
        if (e < 0) {
            fail(e);
            continue;
        }
        static bool fresh;
        fresh |= e > 0 && !frozen;
        if (!lcd_busy() && (changed || (fresh && now_ms() - drawn >= open->every))) {
            changed = fresh = false;
            drawn = now_ms();
            if (open)
                open->draw();
            else
                draw_menu();
            lcd_show();
        }
        lcd_step();
        if (!open && !lcd_busy())
            lcd_light(true);
    }
}
