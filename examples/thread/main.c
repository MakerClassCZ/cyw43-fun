// A Thread device: OpenThread runs in the Pico, the Wi-Fi chip is its 802.15.4 radio, see
// ../ieee802154/radio.c. The console of OpenThread is on USB, with one command more: "chip" shows
// the state of the radio. It joins a network that exists and is never a router.
//
// To join:   dataset set active HEX      (from the network, "dataset active -x")
//            ifconfig up
//            thread start
//
// The network is kept in the flash, with its key, and joined again after a reset or another
// program. "factoryreset" forgets it.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "hardware/watchdog.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include <openthread/cli.h>
#include <openthread/dataset.h>
#include <openthread/instance.h>
#include <openthread/ip6.h>
#include <openthread/tasklet.h>
#include <openthread/thread.h>
#include <openthread/platform/alarm-milli.h>
#include <openthread/platform/flash.h>
#include <openthread/platform/logging.h>
#include <openthread/platform/misc.h>
#include <openthread/platform/radio.h>
#include "chance.h"
#include "cyw/host.h"
#include "thread_radio.h"  // made from radio.c

enum {
    FLOOR = -95,  // dBm of the noise: a guess from the bandwidth, not measured
    WEAKEST = -4,
    STRONGEST = 10  // dBm that the transmitter can do, about
};

static otInstance *ot;

// ---- radio -------------------------------------------------------------------------------------

static otRadioState state = OT_RADIO_STATE_DISABLED;
static uint8_t channel = 11;
static uint16_t pan = 0xffff, address = 0xfffe;
static uint8_t long_address[8];
static bool everything;
static int8_t dbm = STRONGEST;

static uint8_t tx_data[128];  // length, frame
static otRadioFrame tx = {.mPsdu = tx_data + 1};
static otRadioFrame *sending;  // what the chip works on

static struct {
    uint32_t sent, no_answer, busy, heard, restarts;
} count;

static void write_settings(void);

static void restart(int why) {  // also the first start
    if (why) {
        count.restarts++;
        printf("radio: %s, it starts again\n", cyw_strerror(why));
        cyw_print_log();
    }
    while (true) {
        int result = 0, e = cyw_up();
        if (!e)
            e = cyw_run(&thread_radio);
        if (!e)
            e = thread_radio_start(channel, dbm, &result);
        if (!e)
            e = result;
        if (!e)
            break;
        printf("radio: %s\n", cyw_strerror(e));
        cyw_print_log();
        sleep_ms(500);
    }
    write_settings();
}

static void check(int e) {
    if (e)
        restart(e);
}

static void write_settings(void) {
    bool answers = state >= OT_RADIO_STATE_RECEIVE && !everything;
    int e = thread_radio_write_my_pan(pan);
    if (!e)
        e = thread_radio_write_my_addr(address);
    if (!e)
        e = thread_radio_write_my_long(0, 8, long_address);
    if (!e)
        e = thread_radio_write_all_too(everything);
    if (!e)
        e = thread_radio_write_ack_on(answers);
    check(e);
}

static int8_t strength(uint32_t level, uint32_t noise) {
    return level > noise ? FLOOR + (int)(10 * log10f((float)level / noise) + .5f) : FLOOR;
}

otRadioCaps otPlatRadioGetCaps(otInstance *i) {
    return OT_RADIO_CAPS_ACK_TIMEOUT | OT_RADIO_CAPS_CSMA_BACKOFF;
}

int8_t otPlatRadioGetReceiveSensitivity(otInstance *i) {
    return FLOOR;
}

void otPlatRadioGetIeeeEui64(otInstance *i, uint8_t *to) {
    pico_unique_board_id_t u;
    pico_get_unique_board_id(&u);
    memcpy(to, u.id, 8);
    to[0] = (to[0] & 0xfe) | 2;
}

void otPlatRadioSetPanId(otInstance *i, otPanId p) {
    pan = p;
    write_settings();
}

void otPlatRadioSetExtendedAddress(otInstance *i, const otExtAddress *a) {
    memcpy(long_address, a->m8, 8);
    write_settings();
}

void otPlatRadioSetShortAddress(otInstance *i, otShortAddress a) {
    address = a;
    write_settings();
}

otError otPlatRadioGetTransmitPower(otInstance *i, int8_t *p) {
    *p = dbm;
    return OT_ERROR_NONE;
}

otError otPlatRadioSetTransmitPower(otInstance *i, int8_t p) {
    if (sending)
        return OT_ERROR_BUSY;
    dbm = p < WEAKEST ? WEAKEST : p > STRONGEST ? STRONGEST : p;
    check(thread_radio_set_power(dbm));
    return OT_ERROR_NONE;
}

otError otPlatRadioGetCcaEnergyDetectThreshold(otInstance *i, int8_t *t) {
    return OT_ERROR_NOT_IMPLEMENTED;
}

otError otPlatRadioSetCcaEnergyDetectThreshold(otInstance *i, int8_t t) {
    return OT_ERROR_NOT_IMPLEMENTED;
}

bool otPlatRadioGetPromiscuous(otInstance *i) {
    return everything;
}

void otPlatRadioSetPromiscuous(otInstance *i, bool on) {
    everything = on;
    write_settings();
}

otRadioState otPlatRadioGetState(otInstance *i) {
    return state;
}

bool otPlatRadioIsEnabled(otInstance *i) {
    return state != OT_RADIO_STATE_DISABLED;
}

static otError go(otRadioState s) {
    if (state == OT_RADIO_STATE_TRANSMIT)
        return OT_ERROR_INVALID_STATE;
    if (s != state) {
        state = s;
        write_settings();
    }
    return OT_ERROR_NONE;
}

otError otPlatRadioEnable(otInstance *i) {
    return state == OT_RADIO_STATE_DISABLED ? go(OT_RADIO_STATE_SLEEP) : OT_ERROR_NONE;
}

otError otPlatRadioDisable(otInstance *i) {
    return go(OT_RADIO_STATE_DISABLED);
}

otError otPlatRadioSleep(otInstance *i) {  // only for OpenThread, the radio goes on
    return state == OT_RADIO_STATE_DISABLED ? OT_ERROR_INVALID_STATE : go(OT_RADIO_STATE_SLEEP);
}

otError otPlatRadioReceive(otInstance *i, uint8_t c) {
    if (state == OT_RADIO_STATE_DISABLED || state == OT_RADIO_STATE_TRANSMIT)
        return OT_ERROR_INVALID_STATE;
    if (c != channel) {
        int result = 0;
        channel = c;
        int e = thread_radio_tune(c, &result);
        check(e ? e : result);
        heard_t old;
        while (thread_radio_pop_frames(&old, 1) > 0) {
        }
    }
    return go(OT_RADIO_STATE_RECEIVE);
}

otRadioFrame *otPlatRadioGetTransmitBuffer(otInstance *i) {
    return &tx;
}

otError otPlatRadioTransmit(otInstance *i, otRadioFrame *f) {
    if (state != OT_RADIO_STATE_RECEIVE)
        return OT_ERROR_INVALID_STATE;
    if (f->mChannel != channel)
        otPlatRadioReceive(i, f->mChannel);
    tx_data[0] = f->mLength;
    bool listen_first = f->mInfo.mTxInfo.mCsmaCaEnabled;
    int e = thread_radio_send_start(tx_data, 1, listen_first);
    if (e) {
        restart(e);
        e = thread_radio_send_start(tx_data, 1, listen_first);
    }
    if (e)
        return OT_ERROR_FAILED;
    count.sent++;
    sending = f;
    state = OT_RADIO_STATE_TRANSMIT;
    otPlatRadioTxStarted(i, f);
    return OT_ERROR_NONE;
}

int8_t otPlatRadioGetRssi(otInstance *i) {
    uint32_t now[2];
    if (state != OT_RADIO_STATE_RECEIVE)
        return OT_RADIO_RSSI_INVALID;
    int e = thread_radio_level_now(now);
    if (e) {
        check(e);
        return OT_RADIO_RSSI_INVALID;
    }
    return strength(now[0], now[1]);
}

// Not offered in GetCaps(): OpenThread asks for the RSSI again and again instead
otError otPlatRadioEnergyScan(otInstance *i, uint8_t c, uint16_t ms) {
    return OT_ERROR_NOT_IMPLEMENTED;
}

// A list of sleeping children: this device is never a parent
void otPlatRadioEnableSrcMatch(otInstance *i, bool on) {}

otError otPlatRadioAddSrcMatchShortEntry(otInstance *i, otShortAddress a) {
    return OT_ERROR_NO_BUFS;
}

otError otPlatRadioAddSrcMatchExtEntry(otInstance *i, const otExtAddress *a) {
    return OT_ERROR_NO_BUFS;
}

otError otPlatRadioClearSrcMatchShortEntry(otInstance *i, otShortAddress a) {
    return OT_ERROR_NO_ADDRESS;
}

otError otPlatRadioClearSrcMatchExtEntry(otInstance *i, const otExtAddress *a) {
    return OT_ERROR_NO_ADDRESS;
}

void otPlatRadioClearSrcMatchShortEntries(otInstance *i) {}

void otPlatRadioClearSrcMatchExtEntries(otInstance *i) {}

static void sent(int e, const sent_t *r) {
    static uint8_t ack_data[8];
    otRadioFrame *f = sending, ack = {.mPsdu = ack_data, .mLength = 5, .mChannel = channel};
    otError result = OT_ERROR_NONE;
    bool answered = false;
    sending = NULL;
    state = OT_RADIO_STATE_RECEIVE;
    if (e) {
        restart(e);
        result = OT_ERROR_ABORT;
    } else if (r->failed) {
        count.busy++;
        result = OT_ERROR_CHANNEL_ACCESS_FAILURE;
    } else if (!r->ok) {
        count.no_answer++;
        result = OT_ERROR_NO_ACK;
    } else if (tx_data[1] & 0x20) {
        answered = true;
        memcpy(ack_data, r->answer + 1, 5);
        ack.mInfo.mRxInfo.mTimestamp = time_us_64();
        ack.mInfo.mRxInfo.mRssi = strength(r->level, r->noise);
    }
    otPlatRadioTxDone(ot, f, answered ? &ack : NULL, result);
}

static void radio_poll(void) {
    static heard_t h;
    if (sending && cyw_ready(&thread_radio)) {
        sent_t r;
        int e = thread_radio_send_wait(&r);
        sent(e, &r);
    }
    int k = thread_radio_pop_frames(&h, 1);
    if (k < 0) {
        if (sending)
            sent(k, NULL);
        else
            restart(k);
    }
    if (k < 1 || state < OT_RADIO_STATE_RECEIVE || ((h.data[1] & 7) == 2 && !everything))
        return;
    count.heard++;
    otRadioFrame f = {.mPsdu = h.data + 1, .mLength = h.data[0], .mChannel = channel};
    f.mInfo.mRxInfo.mTimestamp = time_us_64();
    f.mInfo.mRxInfo.mRssi = strength(h.level, h.noise);
    f.mInfo.mRxInfo.mLqi = OT_RADIO_LQI_NONE;
    f.mInfo.mRxInfo.mAckedWithFramePending = h.answered >> 4 & 1;
    otPlatRadioReceiveDone(ot, &f, OT_ERROR_NONE);
}

// ---- time, reset, log ------------------------------------------------------------------

static bool alarm_on;
static uint32_t alarm_at;

uint32_t otPlatAlarmMilliGetNow(void) {
    return time_us_64() / 1000;
}

void otPlatAlarmMilliStartAt(otInstance *i, uint32_t t0, uint32_t dt) {
    alarm_at = t0 + dt;
    alarm_on = true;
}

void otPlatAlarmMilliStop(otInstance *i) {
    alarm_on = false;
}

static void alarm_poll(void) {
    if (alarm_on && (int32_t)(otPlatAlarmMilliGetNow() - alarm_at) >= 0) {
        alarm_on = false;
        otPlatAlarmMilliFired(ot);
    }
}

// ../matter is this program with more work in the loop
__attribute__((weak)) void app_poll(otInstance *i) {}
__attribute__((weak)) void app_forget(void) {}

void otPlatReset(otInstance *i) {
    // "factoryreset" empties only one of the two sectors, and an old key may be in the other
    if (!otDatasetIsCommissioned(i)) {
        app_forget();
        otPlatFlashErase(i, 0);
        otPlatFlashErase(i, 1);
    }
    watchdog_reboot(0, 0, 10);
    while (true)
        tight_loop_contents();
}

otPlatResetReason otPlatGetResetReason(otInstance *i) {
    return watchdog_caused_reboot() ? OT_PLAT_RESET_REASON_SOFTWARE : OT_PLAT_RESET_REASON_POWER_ON;
}

void otPlatAssertFail(const char *file, int line) {
    while (true) {
        printf("OpenThread stopped at %s:%d\n", file, line);
        sleep_ms(1000);
    }
}

void otPlatWakeHost(void) {}

void otPlatLog(otLogLevel l, otLogRegion r, const char *format, ...) {
    va_list a;
    va_start(a, format);
    printf("log: ");
    vprintf(format, a);
    printf("\n");
    va_end(a);
}

// ---- console -----------------------------------------------------------------------------------

static int out(void *context, const char *format, va_list a) {
    return vprintf(format, a);
}

static otError show_chip(void *context, uint8_t argc, char *argv[]) {
    count_t n;
    if (sending)
        return OT_ERROR_BUSY;
    int e = thread_radio_read_n(&n);
    if (e)
        return OT_ERROR_FAILED;
    otCliOutputFormat("channel %u, sent %lu, not acknowledged %lu, channel busy %lu, heard %lu, "
                      "restarts %lu\r\n",
                      channel, count.sent, count.no_answer, count.busy, count.heard,
                      count.restarts);
    otCliOutputFormat(
        "chip: good %lu, bad %lu, acknowledged %lu, sent %lu, late %lu, behind %lu\r\n", n.good,
        n.bad, n.acks, n.sent, n.late, n.behind);
    return OT_ERROR_NONE;
}

static const otCliCommand COMMANDS[] = {{"chip", show_chip}};

static void console_poll(void) {
    static char line[640];
    static uint32_t n;
    int c;
    while ((c = getchar_timeout_us(0)) >= 0) {
        if (c == '\r' || c == '\n') {
            if (!n)
                continue;
            line[n] = 0;
            n = 0;
            otCliInputLine(line);
            return;
        }
        if (n < sizeof line - 1)
            line[n++] = c;
    }
}

int main(void) {
    stdio_init_all();
    cyw_check(cyw_wifi_set_mhz(160));
    restart(0);
    while (!chance_start()) {
        printf("random numbers: once more\n");
        sleep_ms(500);
    }
    ot = otInstanceInitSingle();
    otCliInit(ot, out, NULL);
    otCliSetUserCommands(COMMANDS, 1, NULL);
    if (otDatasetIsCommissioned(ot)) {
        otIp6SetEnabled(ot, true);
        otThreadSetEnabled(ot, true);
    }
    while (true) {
        otTaskletsProcess(ot);
        radio_poll();
        alarm_poll();
        console_poll();
        app_poll(ot);
        cyw_print_log();
    }
}
