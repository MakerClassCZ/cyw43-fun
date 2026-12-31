// SPDX-License-Identifier: MIT
// The whole ExpressLRS receiver, in the Wi-Fi CPU of the CYW43439 at 160 MHz. The PSM reads the
// samples (pick.psm), lora.c turns them into packets and elrs.c knows where the next one comes.
// It only receives.
#include <string.h>
#include "cyw_psm.h"
#include "pick.psm.h"
#include "lora.h"
#include "types.h"

// Time is counted in samples of the ring, 25 ns
enum {
    PERIOD = 160000,   // 250 Hz
    AIRTIME = 133120,  // 42.25 symbols of 64 chips
    PICK = 806597,     // from sample to sample, 1/65536: 40 MHz / 812.5 kHz / 4
    N = 64,
    BUFFER = 256,  // word address in the memory shared with the PSM
    MOST = 22,     // windows that fit there
    REAL = 44,     // least quality of a packet, noise has about 37
    LEAK = 20,     // dB: a packet that is so much weaker may come from another channel
};

static const lora_rate_t hz250 = {6, 14, 2, 22, 4};

CYW_QUEUE(slot_t, slots, 64);
CYW_QUEUE(status_t, status, 4);

static lora_t lora;
static elrs_t elrs;
static status_t now;
static bool on;
static int gain = 3;

static uint32_t clock_was, clock_low;
static uint32_t ring_time, ring_place;  // this sample was the newest at this time
static uint32_t start;                  // of the window, in 1/256 chip after `base`
static uint32_t base;                   // time
static uint16_t request;                // number of the last one
static uint32_t chips;                  // of it
static uint32_t taken;                  // windows of it already used
static bool asked;
static uint8_t tuned = 255;
static int offset;  // of the transmitter's carrier, see lora.h
static bool inverted;
static int sync_dbm;  // the last packet on ELRS_SYNC_CHANNEL, where all orders agree
static uint32_t timer;

static uint32_t time_now(void) {
    uint32_t c = cyw_cycles(), d = c - clock_was;
    clock_was += d & ~3u;
    return clock_low += d >> 2;
}

static void align_clock(void) {
    ring_time = time_now();
    ring_place = cyw_radio_newest();
}

// The carrier has to be a quarter of 3.25 MHz above the oscillator: 2399.5875 MHz + channel
static int tune(uint32_t channel) {
    cyw_psm_pause();  // it may still read ahead
    int e = cyw_radio_tune_hz((2400 + channel) * 1000000 - 412500);
    cyw_psm_resume();
    if (e < 0) {
        now.untuned++;
        return e;
    }
    tuned = channel;
    align_clock();
    return CYW_OK;
}

static int carrier_hz(void) {
    int hz = offset * (812500 / N) / LORA_Q;
    return inverted ? -hz : hz;
}

static uint32_t in_samples(uint32_t chips_q8) {  // 40 / 0.8125 / 256
    return (uint64_t)chips_q8 * 10 / 52;
}

static void ask(uint32_t windows) {               // the PSM for the samples from `start` on
    uint64_t at = (uint64_t)start * 655360 / 52;  // 16 bits after the point
    int32_t since = base + (uint32_t)(at >> 16) - ring_time;
    uint32_t ring = ring_place + since;
    uint32_t step = PICK - (lora.state == LORA_SEARCH ? 0 : carrier_hz() / 3025);
    cyw_psm_put(pick_START, ring % CYW_RADIO_RING);
    cyw_psm_put(pick_START_F, at & 0xffff);
    cyw_psm_put(pick_STEP, step >> 16);
    cyw_psm_put(pick_STEP_F, step & 0xffff);
    cyw_psm_put(pick_CHIPS, windows * N);
    cyw_psm_put(pick_OUT, BUFFER);
    cyw_psm_put(pick_REQUEST, ++request);
    chips = windows * N;
    taken = 0;
    asked = true;
}

static bool there(void) {  // the next window
    return cyw_psm_report() == request && chips - cyw_psm_get(pick_LEFT) >= (taken + 1) * N;
}

static void begin(uint32_t at) {
    base = at;
    start = 0;
    asked = false;
}

static void begin_search(void) {
    if (tuned != ELRS_SYNC_CHANNEL)
        tune(ELRS_SYNC_CHANNEL);
    lora_search(&lora);
    begin(time_now());
}

static void begin_next(void) {
    for (;;) {
        elrs_next(&elrs);
        if ((int32_t)(elrs.time - time_now()) > -2000)
            break;
        now.late++;  // too late for the whole preamble
        elrs_result(&elrs, NULL, 0, ELRS_HERE);
        if (elrs.state == ELRS_WAIT) {
            begin_search();
            return;
        }
    }
    if (elrs.channel != tuned)
        tune(elrs.channel);
    lora_expect(&lora, offset, inverted, elrs_late(&elrs));
    begin(elrs.time);
}

static int level(void) {  // from the height of the peaks
    uint32_t a = lora.strength;
    return cyw_radio_dbm(a * a / 49);
}

static void packet_done(void) {
    uint32_t at = base + in_samples(start) - AIRTIME;
    bool real = lora.quality >= REAL;
    slot_t s = {cyw_time_ms(),
                tuned,
                elrs.place,
                elrs.n,
                0,
                {0},
                level(),
                lora.away ? -lora.quality : lora.quality};
    memcpy(s.packet, lora.packet, 8);
    if (elrs.state == ELRS_WAIT) {
        offset = lora.offset, inverted = lora.inverted;
        if (real && elrs_sync(&elrs, lora.packet, at, PERIOD - carrier_hz() / 15250)) {
            now.starts++;
            now.dbm = sync_dbm = s.dbm;
            s.good = 1, s.place = elrs.place, s.n = elrs.n;
        }
    } else {
        // The carrier does not tell packets from 13 MHz away, as this is 16 times the bandwidth
        elrs_from_t from = lora.away                 ? ELRS_AWAY
                           : s.dbm < sync_dbm - LEAK ? ELRS_UNSURE
                                                     : ELRS_HERE;
        s.good = elrs_result(&elrs, real ? lora.packet : NULL, at, from);
        if (s.good) {
            if (tuned == ELRS_SYNC_CHANNEL && !lora.away)
                sync_dbm = s.dbm;
            offset += (lora.offset - offset) / 4;
            now.dbm += (s.dbm - now.dbm) / 4;
        } else if (real)
            now.others++;
    }
    if (real || elrs.state != ELRS_WAIT)
        cyw_push(slots, &s);
    if (elrs.state == ELRS_WAIT)
        begin_search();
    else
        begin_next();
}

static void work(void) {
    static iq_t x[N];
    if (!asked) {
        if ((int32_t)(base + in_samples(start) - time_now()) > 800)
            return;
        ask(MOST);
        return;
    }
    if (!there())
        return;
    cyw_psm_read(BUFFER + taken * 2 * N, 2 * N, (uint16_t *)x);
    lora_state_t was = lora.state;
    int step = lora_window(&lora, x), behind;
    start += step;
    taken++;
    if (step != N * LORA_Q || taken == MOST || (was != LORA_PAYLOAD && lora.state == LORA_PAYLOAD))
        asked = false;  // the PSM reads ahead, but these samples are not the right ones
    if (lora.state == LORA_DONE)
        packet_done();
    else if (lora.state == LORA_LOST)
        begin_search();
    behind = time_now() - (base + in_samples(start));
    if (!asked && behind > now.behind)
        now.behind = behind;
    if (lora.state == LORA_SEARCH) {
        now.windows++;
        if (start > 1 << 24)  // before it overflows
            base += in_samples(start), start = 0, align_clock();
        if (!asked && behind > 6000) {
            now.late++;
            start += 4 * N * LORA_Q;  // whole windows, the peak stays in its place
        }
    }
}

CYW_CALL(int, start_receiver, int gain_step) {  // 0 to 7, 3 dB each
    gain = gain_step;
    int e = cyw_radio_start();
    if (!e)
        e = cyw_psm_load(pick_psm, sizeof pick_psm);
    if (e)
        return e;
    memset(&now, 0, sizeof now);
    lora_init(&lora, &hz250);
    elrs_wait(&elrs);
    tuned = 255;
    request = 0;
    cyw_radio_gain_narrow(gain);
    cyw_radio_listen();
    cyw_wait_us(300);
    cyw_psm_start();
    begin_search();
    on = true;
    return CYW_OK;
}

void cyw_loop(void) {
    if (!on)
        return;
    work();
    if (cyw_every_ms(&timer, 20)) {
        now.state = elrs.state;
        now.channel = tuned, now.place = elrs.place;
        now.ratio = elrs.ratio, now.hybrid = elrs.hybrid;
        now.sticks = elrs.sticks;
        now.packets = elrs.packets, now.expected = elrs.expected, now.syncs = elrs.syncs;
        now.percent = elrs_quality(&elrs);
        now.offset_hz = carrier_hz();
        now.missing = elrs.missing;
        cyw_push(status, &now);
    }
}
