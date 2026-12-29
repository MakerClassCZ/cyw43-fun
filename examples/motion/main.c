// Detects people who move, with one Pico W and any Wi-Fi access point: they change the way the radio
// signal takes through the room. Neither joins the network nor needs its password. On USB:
//   3      measures with network 3 of the list
//   t 4.5  movement begins at 4.5 %
//   q      sets that limit again, from 10 s without movement
//   n      looks for networks again
// Enter alone shows the list.
// The LED is on while something moves
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "cyw/host.h"
#include "beacons.h"  // made from ../picopad/chip/beacons.c
#include "csi.h"      // made from csi.c
#include "motion.h"

enum { MOST = 24, SCAN_MS = 5000, QUIET_MS = 10000, PERIOD_US = 10000, DBM = 10 };
// limit, 1/100 %: this many times the largest change of the quiet time, within these bounds
enum { TIMES = 4, LEAST = 200, MOST_LIMIT = 600 };

static beacon_t nets[MOST];
static int found;
static uint32_t limit, largest;
static bool measures, moves;
static absolute_time_t quiet_until, print_at, heard_at;

// Anybody can send any name: only plain characters get to the terminal
static void print_name(const beacon_t *b) {
    for (int k = 0; k < b->length; k++)
        putchar(b->name[k] >= ' ' && b->name[k] < 127 ? b->name[k] : '.');
    if (!b->length)
        printf("(no name)");
}

static void show(void) {
    for (int i = 0; i < found; i++) {
        const beacon_t *b = &nets[i];
        printf("%2d  %4d dBm  channel %2d  ", i + 1, b->dbm, b->channel);
        print_name(b);
        printf("\n");
    }
    printf("Number of your network and Enter, n = look again\n");
    print_at = make_timeout_time_ms(10000);  // time to read it
}

static void scan(void) {
    int result;
    measures = false;
    found = 0;
    cyw_check(cyw_run(&beacons));
    cyw_check(beacons_start(0, &result));
    cyw_check(result);
    printf("\nlooking for networks\n");
    for (absolute_time_t end = make_timeout_time_ms(SCAN_MS); !time_reached(end);) {
        beacon_t b;
        if (beacons_pop_beacons(&b, 1) < 1)
            continue;
        int i = 0;
        while (i < found && memcmp(nets[i].bssid, b.bssid, 6))
            i++;
        if (i == found && found < MOST)
            nets[found++] = b;
        else if (i < found && b.dbm > nets[i].dbm)
            nets[i].dbm = b.dbm;
    }
    for (int i = 1; i < found; i++)  // the strongest first
        for (int k = i; k && nets[k].dbm > nets[k - 1].dbm; k--) {
            beacon_t b = nets[k];
            nets[k] = nets[k - 1], nets[k - 1] = b;
        }
    show();
}

// The strongest gain that does not distort: the response has to stay below MOST_LEVEL. false = the
// access point does not answer
static bool fit(void) {
    enum { FROM = 14, TO = 30, MOST_LEVEL = 3500 };
    int best = -1;
    for (int g = FROM; g <= TO; g += 2) {
        csi_t r;
        cyw_check(csi_gain(g));
        sleep_ms(50);
        while (csi_pop_responses(&r, 1) > 0) {
        }
        uint32_t level = 0, n = 0;
        for (absolute_time_t end = make_timeout_time_ms(300); !time_reached(end);)
            if (csi_pop_responses(&r, 1) > 0) {
                for (int i = 0; i < 104; i++)
                    level += abs(r.h[i]);
                n++;
            }
        if (n > 5 && level / n / 66 < MOST_LEVEL)  // 52 times |I| + |Q|, 1.27 times the strength
            best = g;
    }
    if (best < 0)
        return false;
    cyw_check(csi_gain(best));
    printf("gain %d\n", best);
    return true;
}

static void quiet(void) {
    limit = largest = 0;
    motion_reset();
    quiet_until = make_timeout_time_ms(QUIET_MS);
    printf("Nobody should move for %d s\n", QUIET_MS / 1000);
}

static void measure(const beacon_t *b) {
    csi_setup_t s = {.channel = b->channel, .dbm = DBM, .gain = 22, .us = PERIOD_US};
    pico_unique_board_id_t id;
    int result;
    pico_get_unique_board_id(&id);
    memcpy(s.to, b->bssid, 6);
    memcpy(s.from, id.id + 2, 6);
    s.from[0] = (s.from[0] & 0xfc) | 2;  // not an address of a maker
    printf("asking ");
    print_name(b);
    printf(" on channel %d\n", b->channel);
    cyw_check(cyw_run(&csi));
    cyw_check(csi_start(&s, &result));
    cyw_check(result);
    measures = fit();
    if (!measures) {
        printf("No answer. Another network, or move the board: 1 to 5 m is good\n");
        return;
    }
    heard_at = get_absolute_time();
    quiet();
}

static void command(const char *line) {
    int n = atoi(line);
    if (n >= 1 && n <= found)
        measure(&nets[n - 1]);
    else if (*line == 'n')
        scan();
    else if (*line == 'q' && measures)
        quiet();
    else if (*line == 't' && atof(line + 1) > 0) {
        limit = atof(line + 1) * 100;
        printf("limit %lu.%02lu %%\n", limit / 100, limit % 100);
    } else
        printf("NUMBER of a network, t PERCENT, q, n\n");
}

static void look(void) {
    static uint32_t change;
    csi_t r;
    while (csi_pop_responses(&r, 1) > 0) {
        heard_at = get_absolute_time();
        if (!motion_add(r.h, &change))
            continue;
        if (!limit) {
            largest = change > largest ? change : largest;
            if (!time_reached(quiet_until))
                continue;
            limit = largest * TIMES;
            if (limit > MOST_LIMIT)
                printf("That was not quiet, %lu.%02lu %%. q = again\n", largest / 100, largest % 100);
            limit = limit < LEAST ? LEAST : limit > MOST_LIMIT ? MOST_LIMIT : limit;
            printf("ready, limit %lu.%02lu %%\n", limit / 100, limit % 100);
        }
        if (moves != (change > limit)) {
            moves = !moves;
            cyw_check(csi_led(moves));
        }
    }
    if (absolute_time_diff_us(heard_at, get_absolute_time()) > 3000000) {
        printf("the access point does not answer\n");
        motion_reset();
        heard_at = get_absolute_time();
    } else if (limit && time_reached(print_at)) {
        print_at = make_timeout_time_ms(200);
        printf("%3lu.%02lu %%  %s\n", change / 100, change % 100, moves ? "MOVEMENT" : "quiet");
    }
}

int main(void) {
    stdio_init_all();
    while (!stdio_usb_connected())
        sleep_ms(10);
    scan();
    char line[32];
    bool open = true;
    for (uint32_t n = 0;;) {
        if (open != stdio_usb_connected()) {
            open = !open;
            if (open)
                show();  // to a terminal that was opened later
        }
        if (measures)
            look();
        cyw_print_log();
        int c = getchar_timeout_us(0);
        if (c == '\r' || c == '\n') {
            line[n] = 0;
            if (n || c == '\r')
                printf("\n");
            if (n)
                command(line);
            else if (c == '\r')
                show();
            n = 0;
        } else if (c == '\b' || c == 127) {
            if (n)
                n--, printf("\b \b");
        } else if (c >= ' ' && n < sizeof line - 1) {
            line[n++] = c;
            putchar(c);
        }
    }
}
