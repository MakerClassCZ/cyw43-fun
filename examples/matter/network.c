// The Thread network as matter-c sees it: a controller may read its state, look for networks and
// move the board to another one. If a move fails, matter-c asks for the old network again.
//
// OpenThread keeps the dataset that is used, matter-c its own copy. If both are of the same network,
// that of OpenThread counts, it may be newer.
#include "network.h"
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include <openthread/dataset.h>
#include <openthread/link.h>
#include <openthread/netdata.h>
#include <openthread/thread.h>

enum { EXT_PAN = 2, KEY = 5, RESTORE_MS = 30000, LOOK_AGAIN_MS = 60000 };

static otInstance *ot;
static Matter_Wifi_Settings_T mine;  // what matter-c has set, not always used already
static uint64_t token;               // the request that runs
static bool scan, scan_done, look_now;
static Matter_Wifi_Completion_T done;
static uint64_t restore_until;

static uint64_t now(void) { return time_us_64() / 1000; }

static const uint8_t *tlv(const uint8_t *p, uint32_t n, uint8_t type, uint8_t *size) {
    while (n >= 2 && p[1] <= n - 2) {
        if (p[0] == type) {
            if (size)
                *size = p[1];
            return p + 2;
        }
        n -= 2 + p[1];
        p += 2 + p[1];
    }
    return NULL;
}

static bool attached(void) {
    otDeviceRole r = otThreadGetDeviceRole(ot);
    return r != OT_DEVICE_ROLE_DISABLED && r != OT_DEVICE_ROLE_DETACHED;
}

static bool current(Matter_Wifi_Network_T *n) {
    otOperationalDatasetTlvs d;
    if (otDatasetGetActiveTlvs(ot, &d))
        return false;
    const uint8_t *id = tlv(d.mTlvs, d.mLength, EXT_PAN, NULL);
    if (!id)
        return false;
    memset(n, 0, sizeof *n);
    n->id.size = 8;
    memcpy(n->id.bytes, id, 8);
    n->credential_size = d.mLength;
    memcpy(n->credentials, d.mTlvs, d.mLength);
    return true;
}

static bool is_current(const Matter_Wifi_Network_T *n) {
    Matter_Wifi_Network_T c;
    if (!current(&c) || memcmp(&c.id, &n->id, sizeof c.id))
        return false;
    const uint8_t *a = tlv(c.credentials, c.credential_size, KEY, NULL);
    const uint8_t *b = tlv(n->credentials, n->credential_size, KEY, NULL);
    return a && b && !memcmp(a, b, 16);
}

static bool move(const Matter_Wifi_Network_T *n) {
    otOperationalDatasetTlvs d = {.mLength = n->credential_size};
    memcpy(d.mTlvs, n->credentials, n->credential_size);
    otThreadSetEnabled(ot, false);
    otError e = otDatasetSetActiveTlvs(ot, &d);
    otIp6SetEnabled(ot, true);
    otThreadSetEnabled(ot, true);
    look_now = true;
    printf("matter: to another network: %s\n", otThreadErrorToString(e));
    return !e;
}

static Matter_Wifi_Id_T connected(void) {
    Matter_Wifi_Id_T none = {0};
    return mine.count && attached() && is_current(&mine.networks[0]) ? mine.networks[0].id : none;
}

static Matter_Result_T load(void *user, Matter_Wifi_Settings_T *s, Matter_Wifi_Id_T *c) {
    if (!mine.enabled) {  // the first time
        mine.enabled = true;
        mine.count = current(&mine.networks[0]);
    }
    *s = mine;
    *c = connected();
    return MATTER_OK;
}

// Only kept: the board goes to the network when it is told to connect. Thread is the only way to
// the board, so it cannot be switched off
static Matter_Result_T configure(void *user, const Matter_Wifi_Settings_T *s) {
    if (!s->enabled)
        return MATTER_PORT_ERROR;
    mine = *s;
    return MATTER_OK;
}

static void found(otActiveScanResult *r, void *user) {
    if (!r) {
        scan_done = true;
        return;
    }
    if (!token || !scan)
        return;
    int at = done.count;
    if (at == MATTER_WIFI_SCAN_RESULTS) {
        if (done.aps[--at].rssi >= r->mRssi)
            return;
    } else
        done.count++;
    for (; at && done.aps[at - 1].rssi < r->mRssi; at--)  // the strongest first
        done.aps[at] = done.aps[at - 1];
    Matter_Wifi_Ap_T *a = &done.aps[at];
    *a = (Matter_Wifi_Ap_T){.pan_id = r->mPanId, .channel = r->mChannel, .version = r->mVersion,
                            .lqi = r->mLqi, .rssi = r->mRssi};
    for (int i = 0; i < 8; i++)
        a->extended_pan_id = a->extended_pan_id << 8 | r->mExtendedPanId.m8[i];
    memcpy(a->extended_address, r->mExtAddress.m8, 8);
    a->name_size = strnlen(r->mNetworkName.m8, sizeof a->name);
    memcpy(a->name, r->mNetworkName.m8, a->name_size);
    if (!a->name_size)
        a->name[a->name_size++] = '?';
}

static Matter_Result_T start(void *user, uint64_t t, bool look, const Matter_Wifi_Network_T *n) {
    if (token || otThreadIsDiscoverInProgress(ot))
        return MATTER_BUSY;
    memset(&done, 0, sizeof done);
    scan_done = false;
    if (look) {
        if (otThreadDiscover(ot, otLinkGetSupportedChannelMask(ot), OT_PANID_BROADCAST, false, false, found, NULL))
            return MATTER_PORT_ERROR;
    } else if (!is_current(n) && !move(n))
        return MATTER_PORT_ERROR;
    scan = look;
    token = t;
    return MATTER_PENDING;
}

static Matter_Result_T cancel(void *user, uint64_t t) {
    token = 0;  // a scan ends by itself
    return MATTER_OK;
}

static Matter_Result_T restore(void *user, const Matter_Wifi_Settings_T *s, const Matter_Wifi_Id_T *c) {
    mine = *s;
    if (!mine.count)
        return MATTER_OK;
    if (!restore_until) {
        if (!is_current(&mine.networks[0]) && !move(&mine.networks[0]))
            return MATTER_PORT_ERROR;
        restore_until = now() + RESTORE_MS;
    }
    if (c->size && !attached() && now() < restore_until)
        return MATTER_PENDING;
    restore_until = 0;  // OpenThread goes on trying
    return MATTER_OK;
}

static Matter_Result_T initialize(void *user, const Matter_Wifi_Settings_T *s, const Matter_Wifi_Id_T *c) {
    mine = *s;
    if (mine.count && !is_current(&mine.networks[0]) && !move(&mine.networks[0]))
        return MATTER_PORT_ERROR;
    Matter_Wifi_Network_T n;
    if (current(&n)) {
        mine.count = 1;
        mine.networks[0] = n;
    }
    return MATTER_OK;
}

static Matter_Result_T process(void *user, Matter_Wifi_T w, uint64_t t) {
    Matter_Result_T r = matter_wifi_process(w, t);
    if (r != MATTER_OK && r != MATTER_PENDING)
        return r;
    if (token && (scan ? scan_done : attached())) {
        r = matter_wifi_complete(w, token, &done);
        if (r != MATTER_OK)
            return r;
        token = 0;
    }
    if (token)
        return MATTER_PENDING;
    Matter_Wifi_Id_T c = connected();
    r = matter_wifi_observe_connection(w, &c);
    return r == MATTER_INVALID_ARGUMENT ? MATTER_OK : r;  // that network was just removed
}

// ---- diagnostics -------------------------------------------------------------------------------

static uint32_t big_endian(const uint8_t *p, int n) {
    uint32_t v = 0;
    while (n--)
        v = v << 8 | *p++;
    return v;
}

static void look(Matter_Diagnostics_Link_T *a) {
    static const uint8_t PARTS[] = {14, 51, KEY, 3, EXT_PAN, 7, 52, 1, 0, 4, 12, 53};
    otOperationalDatasetTlvs d = {0};
    otRouterInfo parent;
    uint8_t n;
    const uint8_t *p;
    memset(a, 0, sizeof *a);
    otDatasetGetActiveTlvs(ot, &d);
    for (int i = 0; i < 12; i++)
        a->components |= (tlv(d.mTlvs, d.mLength, PARTS[i], NULL) != NULL) << i;
    if ((p = tlv(d.mTlvs, d.mLength, 12, &n)) && n >= 3) {
        a->rotation_time = big_endian(p, 2);
        a->security_flags = n > 3 ? big_endian(p + 2, 2) : p[2] << 8;
    }
    if ((p = tlv(d.mTlvs, d.mLength, 53, &n)) && n >= 6 && !p[0] && p[1] == 4)
        memcpy(a->channel_mask, p + 2, 4);
    switch (otThreadGetDeviceRole(ot)) {
    case OT_DEVICE_ROLE_DISABLED: a->role = 0; break;
    case OT_DEVICE_ROLE_DETACHED: a->role = 1; break;
    case OT_DEVICE_ROLE_CHILD: a->role = otThreadGetLinkMode(ot).mRxOnWhenIdle ? 3 : 2; break;
    case OT_DEVICE_ROLE_ROUTER: a->role = 5; break;
    default: a->role = 6;
    }
    a->channel = otLinkGetChannel(ot);
    a->pan_id = otLinkGetPanId(ot);
    const uint8_t *x = otThreadGetExtendedPanId(ot)->m8;
    a->extended_pan_id = (uint64_t)big_endian(x, 4) << 32 | big_endian(x + 4, 4);
    a->name_size = strnlen(otThreadGetNetworkName(ot), sizeof a->name);
    memcpy(a->name, otThreadGetNetworkName(ot), a->name_size);
    memcpy(a->mesh_local_prefix, otThreadGetMeshLocalPrefix(ot)->m8, 8);
    a->partition = otThreadGetPartitionId(ot);
    a->weighting = otThreadGetLeaderWeight(ot);
    a->leader_router = otThreadGetLeaderRouterId(ot);
    a->data_version = otNetDataGetVersion(ot);
    a->stable_data_version = otNetDataGetStableVersion(ot);
    if (a->role == 2 || a->role == 3) {  // an end device talks to its parent only
        if (!otThreadGetParentInfo(ot, &parent)) {
            Matter_Diagnostics_Thread_Neighbor_T *b = &a->neighbors[a->neighbor_count++];
            x = parent.mExtAddress.m8;
            b->extended_address = (uint64_t)big_endian(x, 4) << 32 | big_endian(x + 4, 4);
            b->rloc16 = parent.mRloc16;
            b->age = parent.mAge;
            b->lqi = parent.mLinkQualityIn;
            b->average_rssi = b->last_rssi = 1;  // unknown
            otThreadGetParentAverageRssi(ot, &b->average_rssi);
            otThreadGetParentLastRssi(ot, &b->last_rssi);
            if (b->average_rssi > 0)
                b->average_rssi = 1;
            if (b->last_rssi > 0)
                b->last_rssi = 1;
            b->rx_on_when_idle = b->full_thread_device = b->full_network_data = true;
        }
    }
}

// matter-c asks all the time and tells its subscribers what is new. The signal changes always, so
// this is looked at once a minute, or when the place in the network is another one
static Matter_Result_T observe(void *user, Matter_Diagnostics_Link_T *a, bool *online) {
    static Matter_Diagnostics_Link_T last;
    static uint64_t next;
    static uint32_t was;
    uint32_t place = otThreadGetPartitionId(ot) * 31 + otThreadGetRloc16(ot) * 7 + otThreadGetDeviceRole(ot);
    if (look_now || place != was || now() >= next) {
        look(&last);
        look_now = false;
        if (place != was)
            printf("matter: network: %s, channel %u\n", otThreadDeviceRoleToString(otThreadGetDeviceRole(ot)),
                   last.channel);
        was = place;
        next = now() + LOOK_AGAIN_MS;
    }
    *a = last;
    *online = attached();
    return MATTER_OK;
}

Matter_Runtime_Wifi_Port_T network_port(otInstance *instance) {
    ot = instance;
    return (Matter_Runtime_Wifi_Port_T){{NULL, load, configure, start, cancel, restore}, initialize, process, observe};
}
