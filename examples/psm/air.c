// The CPU starts peak.psm in the PSM and only collects: how strong the strongest moment was
#include "cyw_psm.h"
#include "peak.psm.h"
#include "seen.h"
CYW_QUEUE(seen_t, seen, 16);

static uint32_t timer, was;
static seen_t now;

CYW_CALL(int, start, uint32_t mhz) {
    static uint32_t ring[CYW_RADIO_RING];
    int e = cyw_radio_start(), i = 0, q = 0;
    if (!e)
        e = cyw_psm_load(peak_psm, sizeof peak_psm);
    if (e || (e = cyw_radio_tune(mhz)) < 0)
        return e;
    cyw_radio_gain(20);
    cyw_radio_capture(CYW_RADIO_NO_EVENT, 0);
    cyw_wait_us(500);
    cyw_radio_samples(0, CYW_RADIO_RING, ring);
    for (int k = 0; k < CYW_RADIO_RING; k++)
        i += cyw_radio_i(ring[k]), q += cyw_radio_q(ring[k]);
    cyw_psm_put(peak_ZERO_I, i / CYW_RADIO_RING);
    cyw_psm_put(peak_ZERO_Q, q / CYW_RADIO_RING);
    cyw_psm_start();
    was = 0;
    return CYW_OK;
}

CYW_CALL(int, tune, uint32_t mhz) {
    cyw_psm_pause();
    int e = cyw_radio_tune(mhz);
    cyw_psm_resume();
    return e < 0 ? e : CYW_OK;
}

void cyw_loop(void) {
    uint32_t n = cyw_psm_report();
    if (n != was) {
        uint32_t peak = cyw_psm_get(peak_PEAK);
        now.windows += (n - was) & 0xffff;
        was = n;
        if (peak > now.peak)
            now.peak = peak;
    }
    if (cyw_every_ms(&timer, 100)) {
        cyw_push(seen, &now);
        now = (seen_t){0};
    }
}
