// Sound over classic Bluetooth between two boards, without the firmware of the Wi-Fi and Bluetooth
// chip. classic_audio_send (PLAYS = 0) sends a tune, classic_audio_play (PLAYS = 1) plays it on a
// speaker and sends a tone back while its button is pressed. The LED of both is on while they hear
// something. link.c on the Bluetooth CPU of the chip does the connection; for it the sound is just
// bytes, so replace next_sample() and the use of `part` below to send something else.
// Once a second the state is printed on USB. Key a (on the board that sends): use all channels or
// leave out the bad ones.
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "cyw/host.h"
#include "audio_board.h"
#include "audio_link.h"
#include "player.h"

#define AT(field) (audio_board_shared + offsetof(link_t, field))

// The Pico moves the sound in parts of 5 ms
enum { RATE = 24000, PART = 120, PART_US = 1000000 / (RATE / PART) };
enum { SILENCE = 128 };

// The sound in the chip lies in a ring; a part can cross its end
static void ring_write(uint32_t ring, uint32_t n, const uint8_t *part) {
    uint32_t at = n % LINK_RING, first = MIN(PART, LINK_RING - at);
    cyw_write(ring + at, part, first);
    if (first < PART)
        cyw_write(ring, part + first, PART - first);
}

static void ring_read(uint32_t ring, uint32_t n, uint8_t *part) {
    uint32_t at = n % LINK_RING, first = MIN(PART, LINK_RING - at);
    cyw_read(ring + at, part, first);
    if (first < PART)
        cyw_read(ring, part + first, PART - first);
}

static uint8_t tune(void) {  // Ode to Joy
    static const uint8_t notes[] = {64, 64, 65, 67, 67, 65, 64, 62, 60, 60, 62, 64, 64, 62, 62, 0,
                                    64, 64, 65, 67, 67, 65, 64, 62, 60, 60, 62, 64, 62, 60, 60, 0};
    enum { COUNT = sizeof notes, NOTE = RATE * 2 / 5, EDGE = RATE / 100 };
    static int8_t wave[256];
    static uint32_t step[COUNT], phase, sample;
    if (!sample) {
        for (int i = 0; i < 256; i++)
            wave[i] = 100 * sinf(i * 6.2831853f / 256);
        for (int i = 0; i < COUNT; i++)
            step[i] = 440 * powf(2, (notes[i] - 69) / 12.0f) * 4294967296.0f / RATE;
    }
    uint32_t note = sample / NOTE % COUNT;
    int at = sample % NOTE, loud = EDGE;  // every note fades in and out
    if (at < EDGE)
        loud = at;
    else if (at > NOTE - 5 * EDGE)
        loud = (NOTE - at) / 5;
    sample = (sample + 1) % (NOTE * COUNT);
    phase = at ? phase + step[note] : 0;
    return notes[note] ? SILENCE + wave[phase >> 24] * loud / EDGE : SILENCE;
}

static uint8_t next_sample(void) {
    static uint32_t n;
    if (!PLAYS)
        return tune();
    return gpio_get(BUTTON) ? SILENCE : ++n / 12 & 1 ? 188 : 68;  // 1 kHz
}

static void mute_button(void) {
    static uint32_t changed;
    static bool was, on = true;
    bool down = !gpio_get(MUTE);
    if (down == was || time_us_32() - changed < 30000)
        return;
    was = down;
    changed = time_us_32();
    if (down)
        player_switch(on = !on);
}

int main(void) {
    stdio_init_all();
    cyw_check(cyw_run(&audio_board));
    cyw_check(cyw_run(&audio_link));
    cyw_w32(AT(central), !PLAYS);
    cyw_w32(AT(adapt), 1);
    cyw_check(audio_link_start(audio_board_shared));
    if (PLAYS) {
        gpio_init(BUTTON);
        gpio_pull_up(BUTTON);
        gpio_init(MUTE);
        gpio_pull_up(MUTE);
        player_start(SPEAKER, RATE);
    }

    uint8_t part[PART] __attribute__((aligned(4)));
    uint32_t in = 0, got = 0, made_at = 0, printed = time_us_32(), led = 0;
    float level = 0;
    for (;;) {
        link_t l;
        cyw_read(audio_board_shared, &l, offsetof(link_t, send));  // all but the sound
        if (!l.connected) {  // forget the rest of the last connection
            in = l.out;
            cyw_w32(AT(in), in);
            got = l.got;
            made_at = time_us_32();
            level = 0;
            if (PLAYS)
                player_clear();
        }

        // The sound to send, as fast as the clock of this board says
        if (time_us_32() - made_at > 100000)
            made_at = time_us_32() - 100000;
        while (l.connected && time_us_32() - made_at >= PART_US && in - l.out < LINK_RING - PART) {
            for (int i = 0; i < PART; i++)
                part[i] = next_sample();
            ring_write(AT(send), in, part);
            in += PART;
            cyw_w32(AT(in), in);
            made_at += PART_US;
        }

        // The sound received
        if (l.got - got > LINK_RING - 5 * PART)  // too late, a part is already overwritten
            got = l.got;
        for (; l.connected && l.got - got >= PART; got += PART) {
            ring_read(AT(hear), got, part);
            if (PLAYS)
                player_add(part, PART);
            uint32_t sum = 0;
            for (int i = 0; i < PART; i++)
                sum += abs(part[i] - SILENCE);
            level += ((float)sum / PART - level) / 8;
        }
        if (led != (level > 10)) {
            led = level > 10;
            cyw_w32(AT(led), led);
        }

        if (PLAYS)
            mute_button();
        if (getchar_timeout_us(0) == 'a')
            cyw_w32(AT(adapt), !l.adapt);
        if (time_us_32() - printed > 1000000) {
            printed += 1000000;
            printf("%s (%lu), %lu channels, sent %lu, repeated %lu, ",
                   l.connected ? "connected" : "waiting", l.connections, l.channels, l.packets,
                   l.again);
            printf("frames %lu, lost %lu, damaged %lu, gaps %lu", l.frames, l.lost, l.damaged,
                   l.gaps);
            if (PLAYS)
                printf(", %ld ms buffered, %lu skips", player_waiting_ms(), player_skips);
            printf("\n");
            cyw_print_log();
        }
    }
}
