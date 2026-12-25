// For tests/psm.py: the interface to the PSM, cyw_psm.h
#include "cyw_psm.h"
#include "deaf.psm.h"
#include "sum.psm.h"
CYW_SHARED(uint16_t, table[4096]);
CYW_SHARED(uint16_t, back[4096]);

CYW_CALL(int, radio) {
    return cyw_radio_start();
}

CYW_CALL(int, load, int which) {
    static const uint32_t none[2];
    return which == 2 ? cyw_psm_load(none, 8193 * 8)
           : which    ? cyw_psm_load(deaf_psm, sizeof deaf_psm)
                      : cyw_psm_load(sum_psm, sizeof sum_psm);
}

CYW_CALL(void, go) {
    cyw_radio_listen();
    cyw_psm_start();
}

CYW_CALL(void, stop) {
    cyw_psm_stop();
}

CYW_CALL(uint32_t, pause) {  // us, + 1000000 if it did not rest
    uint32_t t = cyw_time_us();
    bool ok = cyw_psm_pause();
    return cyw_time_us() - t + (ok ? 0 : 1000000);
}

CYW_CALL(void, resume) {
    cyw_psm_resume();
}

CYW_CALL(uint32_t, report) {
    return cyw_psm_report();
}

CYW_CALL(void, put, uint32_t at, uint32_t v) {
    cyw_psm_put(at, v);
}

CYW_CALL(uint32_t, get, uint32_t at) {
    return cyw_psm_get(at);
}

CYW_CALL(void, put_many, uint32_t at, uint32_t n) {
    cyw_psm_write(at, n, table);
}

CYW_CALL(void, get_many, uint32_t at, uint32_t n) {
    cyw_psm_read(at, n, back);
}

// The PSM adds up n values and `in`; the sum, or -1
CYW_CALL(int, sum, uint32_t n, uint32_t in) {
    uint32_t was = cyw_psm_report();
    cyw_psm_put(sum_IN, in);
    cyw_psm_write(sum_VALUES, n, table);
    cyw_psm_put(sum_COUNT, n);
    for (int i = 0; cyw_psm_report() == was; i++) {
        if (i == 10000)
            return -1;
        cyw_wait_us(1);
    }
    return cyw_psm_get(sum_SUM);
}

// Rounds of pause and resume, or of stop and start, at changing moments; how many went wrong
CYW_CALL(int, often, uint32_t rounds, bool restart) {
    int bad = 0;
    for (uint32_t i = 0; i < rounds; i++) {
        cyw_wait_us(i * 7 % 23);
        if (restart) {
            uint32_t was = cyw_psm_get(sum_STARTS);
            cyw_psm_stop();
            cyw_psm_start();
            cyw_wait_us(3);
            bad += cyw_psm_get(sum_STARTS) != ((was + 1) & 0xffff);
        } else {
            bad += !cyw_psm_pause();
            if (i & 1)  // the capture begins anew
                cyw_radio_listen();
            cyw_psm_resume();
        }
    }
    return bad;
}
