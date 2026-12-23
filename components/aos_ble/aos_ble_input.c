/*
 * P4OS - Bluetooth keyboards, mice and gamepads for the board to use
 * (aos_hal_bt_input_* in aos_hal.h, docs/BLUETOOTH.md).
 *
 * The other half of aos_ble_hid.c: there the board is a computer's keyboard,
 * here it is the computer. A HOGP device (HID over GATT) is found and bonded
 * from Settings, its report map read, its input reports subscribed, and what
 * it sends goes to the same parser as a USB device's (aos_p4_hid_ext.h), so
 * the pointer, the key layouts, the emulators and the games take it as they
 * take one on the cable. Bluetooth LE only: the C6 has no classic radio, and
 * an old Bluetooth 2/3 mouse is never seen.
 *
 * Threads:
 *   - everything that talks to NimBLE runs in its host task: the callers
 *     (Settings, the portal) leave an order in a small ring and post an
 *     event, as in aos_ble_scan.c;
 *   - a report is copied into a queue and taken from there by a thread of
 *     ours, "bt_input": reading one looks up the key layout in the
 *     preferences, which is no work for the host task's 5 KB stack, and the
 *     key held repeats from there too.
 *
 * One air for everybody. NimBLE makes one connection at a time and will not
 * scan meanwhile, and a device of ours that went to sleep is waited for by
 * leaving a connection to it open-ended, on the controller's accept list
 * (pump). An app that wants to scan or to connect comes first: it asks for
 * the air (aos_ble_input_yield), ours is cancelled, and comes back when the
 * app is done (aos_ble_input_resume). The C6 holds three links in all: the
 * phone, a computer, an app's device and these share them.
 *
 * What is typed on a keyboard is as sensitive as a password, and what a
 * device sends moves the board. So nothing is read from a link that is not
 * encrypted, and a device that comes back without its keys is not paired
 * again by itself: whoever added it has to do it again.
 */
#include "aos_ble.h"
#include "aos_hal.h"
#include "aos_p4_hid_ext.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "nimble/nimble_port.h"
#include "host/ble_hs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "bt_input";

#define DEV_MAX     AOS_BT_INPUT_MAX
#define FOUND_MAX   16
#define REP_MAX     12              /* input reports of one device */
#define MAP_MAX     1024            /* its report descriptor */
#define ORDER_MAX   6
#define NO_CONN     0xFFFF
#define PREF        "bt_inputs"
#define SCAN_MS     60000           /* Settings asks again if it is still looking */
#define ADD_MS      15000           /* the first connection to a device being added */
#define SETUP_MS    20000           /* from connected to ready */
#define PIN_MS      60000           /* the same while a PIN is being typed */

typedef struct {
    uint16_t val, end, cccd, ref;
    uint8_t  id, type;              /* its Report Reference: 1 input, 2 output, 3 feature */
    bool     notify;
} rep_t;

typedef struct {
    bool used;
    ble_addr_t addr;                /* its identity, once bonded */
    char name[32];
    uint16_t looks;                 /* the GAP appearance */
    aos_bt_input_state_t state;
    bool adding;                    /* asked for in Settings, not bonded yet */
    bool lost;                      /* it came back without its keys: not waited for */
    uint16_t conn;
    int  slot;                      /* in the HID reader, -1 none; the thread's */
    int  battery;                   /* -1 unknown */
    uint32_t pin;                   /* to be typed on it, 0 none */
    uint32_t limit;                 /* the setup under way ends by then (ms), 0 none */
    /* what its GATT table says, kept while the board is on: a mouse waking
     * up is ready as soon as the link is encrypted */
    bool known;
    uint8_t *map;                   /* MAP_MAX, PSRAM */
    uint16_t map_len;
    rep_t rep[REP_MAX];
    uint8_t nrep, step;
    uint16_t svc_start, svc_end, map_h, led_h;
} indev_t;

typedef struct { uint8_t op; aos_bt_input_found_t who; } order_t;
enum { ORDER_ADD = 1, ORDER_FORGET };

/* to the thread */
enum { MSG_REPORT, MSG_OPEN, MSG_CLOSE };
typedef struct { uint8_t what, dev, id, len; uint8_t data[64]; } msg_t;

AOS_BSS_PSRAM static indev_t s_dev[DEV_MAX];
AOS_BSS_PSRAM static aos_bt_input_found_t s_found[FOUND_MAX];
AOS_BSS_PSRAM static order_t s_order[ORDER_MAX];
static int s_nfound, s_order_r, s_order_w;
static SemaphoreHandle_t s_mx;      /* the three above, between threads */
static QueueHandle_t s_q;           /* 48 msg_t, PSRAM */

static bool s_ready;
static struct ble_npl_event s_kick;
static struct ble_npl_callout s_later;
static volatile bool s_scan_want, s_scanning;
static bool s_waiting;              /* our open-ended connection is out */
static bool s_direct;               /* or the one to a device being added */
static bool s_loaded;
static volatile bool s_caps_new, s_caps_on;

static void kick(void) { if (s_ready) ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_kick); }
static void later(uint32_t ms) { if (s_ready) ble_npl_callout_reset(&s_later, ble_npl_time_ms_to_ticks32(ms)); }
static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }
static void lock(void) { xSemaphoreTake(s_mx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mx); }
static int gap_cb(struct ble_gap_event *ev, void *arg);
static void setup_next(indev_t *d);

/* ---- the list, in a preference: "t:aabbccddeeff:looks:name;" each, the
 * address as on the air, most significant byte first ---- */

static void save(void)
{
    char buf[DEV_MAX * 64 + 1];
    size_t o = 0;
    buf[0] = 0;
    for (int i = 0; i < DEV_MAX; i++) {
        const indev_t *d = &s_dev[i];
        if (!d->used || d->adding) continue;
        o += snprintf(buf + o, sizeof buf - o, "%u:%02x%02x%02x%02x%02x%02x:%u:%s;", d->addr.type,
                      d->addr.val[5], d->addr.val[4], d->addr.val[3], d->addr.val[2], d->addr.val[1], d->addr.val[0],
                      d->looks, d->name);
        if (o >= sizeof buf) break;
    }
    aos_hal_pref_set_str(PREF, buf);
}

static void clean_name(char *s)
{
    for (; *s; s++) if (*s == ';' || (uint8_t)*s < 32) *s = ' ';
}

static indev_t *new_dev(void)
{
    for (int i = 0; i < DEV_MAX; i++) {
        indev_t *d = &s_dev[i];
        if (d->used) continue;
        uint8_t *map = d->map;
        memset(d, 0, sizeof *d);
        d->map = map ? map : heap_caps_malloc(MAP_MAX, MALLOC_CAP_SPIRAM);
        if (!d->map) return NULL;
        d->conn = NO_CONN;
        d->slot = -1;
        d->battery = -1;
        d->state = AOS_BT_INPUT_AWAY;
        return d;
    }
    return NULL;
}

/* From whoever asks first, under the mutex. */
static void load(void)
{
    if (s_loaded) return;
    s_loaded = true;
    char buf[DEV_MAX * 64 + 1] = "";
    aos_hal_pref_get_str(PREF, buf, sizeof buf);
    for (char *p = buf, *next; *p; p = next) {
        next = strchr(p, ';');
        if (next) *next++ = 0;
        else next = p + strlen(p);
        unsigned t, b[6], looks;
        int at = 0;
        if (sscanf(p, "%u:%2x%2x%2x%2x%2x%2x:%u:%n", &t, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &looks, &at) != 8 || !at) continue;
        indev_t *d = new_dev();
        if (!d) break;
        d->addr.type = (uint8_t)t;
        for (int i = 0; i < 6; i++) d->addr.val[i] = (uint8_t)b[5 - i];
        d->looks = (uint16_t)looks;
        snprintf(d->name, sizeof d->name, "%s", p + at);
        d->used = true;
    }
}

static bool mem_ready(void)
{
    if (!s_mx) s_mx = xSemaphoreCreateMutex();
    if (!s_mx) return false;
    lock();
    load();
    unlock();
    return true;
}

static indev_t *by_conn(uint16_t conn)
{
    for (int i = 0; i < DEV_MAX && conn != NO_CONN; i++)
        if (s_dev[i].used && s_dev[i].conn == conn) return &s_dev[i];
    return NULL;
}

static indev_t *by_addr(const ble_addr_t *a)
{
    for (int i = 0; i < DEV_MAX; i++)
        if (s_dev[i].used && !memcmp(s_dev[i].addr.val, a->val, 6) && (s_dev[i].addr.type & 1) == (a->type & 1)) return &s_dev[i];
    return NULL;
}

/* A bond made here, for aos_ble.c: neither the phone's nor a computer's. */
bool aos_ble_input_is_bond(uint8_t type, const uint8_t val[6])
{
    ble_addr_t a = { .type = type };
    memcpy(a.val, val, 6);
    return mem_ready() && by_addr(&a) != NULL;
}

/* ---- the thread: the reports, off NimBLE's task ---- */

static void caps_cb(void *arg, bool on)
{
    (void)arg;
    s_caps_on = on;
    s_caps_new = true;
    kick();
}

static void input_thread(void *arg)
{
    (void)arg;
    bool held = false;
    msg_t m;
    for (;;) {
        if (xQueueReceive(s_q, &m, held ? pdMS_TO_TICKS(20) : portMAX_DELAY) == pdTRUE) {
            indev_t *d = &s_dev[m.dev];
            if (m.what == MSG_REPORT) {
                aos_p4_hid_ext_report(d->slot, m.id, m.data, m.len);
            } else {
                if (d->slot >= 0) aos_p4_hid_ext_close(d->slot);
                d->slot = -1;
                if (m.what == MSG_OPEN) d->slot = aos_p4_hid_ext_open(d->name, d->map, d->map_len, d->led_h ? caps_cb : NULL, d);
            }
        }
        held = aos_p4_hid_ext_tick();
    }
}

static bool thread_ready(void)
{
    if (s_q) return true;
    s_q = xQueueCreateWithCaps(48, sizeof(msg_t), MALLOC_CAP_SPIRAM);
    if (s_q && aos_hal_thread_start("bt_input", input_thread, NULL, 4096, 4)) return true;
    if (s_q) vQueueDeleteWithCaps(s_q);
    s_q = NULL;
    return false;
}

static void tell(const indev_t *d, int what)
{
    msg_t m = { .what = (uint8_t)what, .dev = (uint8_t)(d - s_dev) };
    if (s_q) xQueueSend(s_q, &m, pdMS_TO_TICKS(100));
}

/* ---- setting a device up: one GATT procedure at a time, each step the
 * completion of the one before ---- */

enum { ST_MTU, ST_SVC, ST_CHR, ST_DSC, ST_REF, ST_MAP, ST_SUB, ST_BATT, ST_DONE };

static void give_up(indev_t *d, const char *why, int rc)
{
    ESP_LOGW(TAG, "\"%s\": %s (%d)", d->name, why, rc);
    if (d->adding) d->state = AOS_BT_INPUT_FAILED;
    if (d->conn != NO_CONN) ble_gap_terminate(d->conn, BLE_ERR_REM_USER_CONN_TERM);
}

/* the one a callback is about, if it is still the same connection */
static indev_t *of(uint16_t conn, void *arg)
{
    indev_t *d = arg;
    return d->used && d->conn == conn ? d : NULL;
}

/* the report a step is at */
static int s_at[DEV_MAX];
#define AT(d) s_at[(d) - s_dev]

static int on_mtu(uint16_t conn, const struct ble_gatt_error *e, uint16_t mtu, void *arg)
{
    (void)mtu;
    indev_t *d = of(conn, arg);
    if (!d) return 0;
    if (e->status && e->status != BLE_HS_EALREADY && e->status < BLE_HS_ERR_ATT_BASE) { give_up(d, "no MTU", e->status); return 0; }
    d->step = ST_SVC;
    setup_next(d);
    return 0;
}

static int on_svc(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_svc *svc, void *arg)
{
    indev_t *d = of(conn, arg);
    if (!d) return BLE_HS_EAPP;
    if (e->status == 0) {
        if (!d->svc_start) {
            d->svc_start = svc->start_handle;
            d->svc_end = svc->end_handle;
        } else ESP_LOGW(TAG, "\"%s\" has another HID service, not read", d->name);
        return 0;
    }
    if (e->status != BLE_HS_EDONE || !d->svc_start) { give_up(d, "no HID service", e->status); return 0; }
    d->step = ST_CHR;
    setup_next(d);
    return 0;
}

static int on_chr(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_chr *c, void *arg)
{
    indev_t *d = of(conn, arg);
    if (!d) return BLE_HS_EAPP;
    if (e->status == 0) {
        /* a characteristic ends where the next one is declared */
        if (d->nrep && !d->rep[d->nrep - 1].end) d->rep[d->nrep - 1].end = c->def_handle - 1;
        uint16_t u = ble_uuid_u16(&c->uuid.u);
        if (u == 0x2A4B) d->map_h = c->val_handle;
        else if (u == 0x2A4D && d->nrep < REP_MAX)
            d->rep[d->nrep++] = (rep_t){ .val = c->val_handle, .notify = c->properties & BLE_GATT_CHR_PROP_NOTIFY };
        return 0;
    }
    if (e->status != BLE_HS_EDONE || !d->map_h || !d->nrep) { give_up(d, "no reports", e->status); return 0; }
    if (!d->rep[d->nrep - 1].end) d->rep[d->nrep - 1].end = d->svc_end;
    d->step = ST_DSC;
    AT(d) = 0;
    setup_next(d);
    return 0;
}

static int on_dsc(uint16_t conn, const struct ble_gatt_error *e, uint16_t chr, const struct ble_gatt_dsc *dsc, void *arg)
{
    (void)chr;
    indev_t *d = of(conn, arg);
    if (!d) return BLE_HS_EAPP;
    if (e->status == 0) {
        uint16_t u = ble_uuid_u16(&dsc->uuid.u);
        if (u == 0x2902) d->rep[AT(d)].cccd = dsc->handle;
        if (u == 0x2908) d->rep[AT(d)].ref = dsc->handle;
        return 0;
    }
    if (e->status != BLE_HS_EDONE) { give_up(d, "no descriptors", e->status); return 0; }
    AT(d)++;
    setup_next(d);
    return 0;
}

static int on_ref(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
    indev_t *d = of(conn, arg);
    if (!d) return 0;
    uint8_t v[2];
    if (e->status == 0 && a->om && os_mbuf_copydata(a->om, 0, 2, v) == 0) {
        d->rep[AT(d)].id = v[0];
        d->rep[AT(d)].type = v[1];
        if (v[1] == 2) d->led_h = d->rep[AT(d)].val;
    }
    AT(d)++;
    setup_next(d);
    return 0;
}

static int on_map(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
    indev_t *d = of(conn, arg);
    if (!d) return BLE_HS_EAPP;
    if (e->status == 0 && a->om) {
        uint16_t n = OS_MBUF_PKTLEN(a->om);
        if (d->map_len + n > MAP_MAX) n = MAP_MAX - d->map_len;
        os_mbuf_copydata(a->om, 0, n, d->map + d->map_len);
        d->map_len += n;
        return 0;
    }
    if (e->status != BLE_HS_EDONE || !d->map_len) { give_up(d, "no report map", e->status); return 0; }
    d->known = true;
    d->step = ST_SUB;
    AT(d) = 0;
    setup_next(d);
    return 0;
}

static int on_sub(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
    (void)a;
    indev_t *d = of(conn, arg);
    if (!d) return 0;
    if (e->status) {
        if (d->step == ST_SUB && d->state != AOS_BT_INPUT_READY && AT(d) == 0) d->known = false;    /* another table: read it next time */
        ESP_LOGW(TAG, "\"%s\": report %u not subscribed (%d)", d->name, d->rep[AT(d)].id, e->status);
    }
    AT(d)++;
    setup_next(d);
    return 0;
}

static int on_battery(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
    indev_t *d = of(conn, arg);
    uint8_t v;
    if (d && e->status == 0 && a->om && os_mbuf_copydata(a->om, 0, 1, &v) == 0 && v <= 100) d->battery = v;
    return 0;
}

static void ask_battery(indev_t *d)
{
    static const ble_uuid16_t LEVEL = BLE_UUID16_INIT(0x2A19);
    ble_gattc_read_by_uuid(d->conn, 1, 0xFFFF, &LEVEL.u, on_battery, d);
}

static void setup_next(indev_t *d)
{
    static const ble_uuid16_t HID = BLE_UUID16_INIT(0x1812);
    static const uint8_t ON[2] = { 1, 0 };
    int rc = 0;
    for (;;) {
        switch (d->step) {
        case ST_MTU:
            rc = ble_gattc_exchange_mtu(d->conn, on_mtu, d);
            break;
        case ST_SVC:
            d->svc_start = d->map_h = d->led_h = d->map_len = 0;
            d->nrep = 0;
            rc = ble_gattc_disc_svc_by_uuid(d->conn, &HID.u, on_svc, d);
            break;
        case ST_CHR:
            rc = ble_gattc_disc_all_chrs(d->conn, d->svc_start, d->svc_end, on_chr, d);
            break;
        case ST_DSC:
            while (AT(d) < d->nrep && d->rep[AT(d)].end <= d->rep[AT(d)].val) AT(d)++;
            if (AT(d) >= d->nrep) { d->step = ST_REF; AT(d) = 0; continue; }
            rc = ble_gattc_disc_all_dscs(d->conn, d->rep[AT(d)].val, d->rep[AT(d)].end, on_dsc, d);
            break;
        case ST_REF:
            while (AT(d) < d->nrep && !d->rep[AT(d)].ref) {
                if (d->rep[AT(d)].notify) d->rep[AT(d)].type = 1;   /* no reference: the only one, with no ID */
                AT(d)++;
            }
            if (AT(d) >= d->nrep) { d->step = ST_MAP; continue; }
            rc = ble_gattc_read(d->conn, d->rep[AT(d)].ref, on_ref, d);
            break;
        case ST_MAP:
            d->map_len = 0;
            rc = ble_gattc_read_long(d->conn, d->map_h, 0, on_map, d);
            break;
        case ST_SUB:
            while (AT(d) < d->nrep && !(d->rep[AT(d)].type == 1 && d->rep[AT(d)].cccd)) AT(d)++;
            if (AT(d) >= d->nrep) { d->step = ST_BATT; continue; }
            rc = ble_gattc_write_flat(d->conn, d->rep[AT(d)].cccd, ON, sizeof ON, on_sub, d);
            break;
        case ST_BATT: {
            tell(d, MSG_OPEN);
            d->state = AOS_BT_INPUT_READY;
            d->limit = 0;
            d->step = ST_DONE;
            if (d->adding) {
                d->adding = false;
                lock();
                save();
                unlock();
            }
            struct ble_gap_conn_desc c;
            if (ble_gap_conn_find(d->conn, &c) == 0)
                ESP_LOGI(TAG, "\"%s\" ready: %u reports, map of %u B, every %u x1.25 ms, latency %u", d->name, d->nrep,
                         d->map_len, c.conn_itvl, c.conn_latency);
            ask_battery(d);
            return;
        }
        default:
            return;
        }
        break;
    }
    if (rc) give_up(d, "a GATT step failed", rc);
}

/* ---- the air ---- */

/* Every minute and at each change: who has to be waited for, added or let
 * go. Host task. */
static void pump(struct ble_npl_event *unused)
{
    (void)unused;
    if (!s_mx || !ble_hs_synced()) return;
    /* the orders */
    for (;;) {
        AOS_BSS_PSRAM static order_t o;
        lock();
        bool any = s_order_r != s_order_w;
        if (any) o = s_order[s_order_r++ % ORDER_MAX];
        unlock();
        if (!any) break;
        ble_addr_t a = { .type = o.who.addr_type ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC };
        for (int i = 0; i < 6; i++) a.val[i] = o.who.addr[5 - i];
        indev_t *d = by_addr(&a);
        if (o.op == ORDER_FORGET) {
            if (!d) continue;
            if (s_direct && d->adding) ble_gap_conn_cancel();
            if (d->conn != NO_CONN) ble_gap_terminate(d->conn, BLE_ERR_REM_USER_CONN_TERM);
            tell(d, MSG_CLOSE);
            ble_store_util_delete_peer(&d->addr);
            lock();
            d->used = false;
            save();
            unlock();
            ESP_LOGI(TAG, "\"%s\" forgotten", d->name);
        } else {
            if (d && d->state >= AOS_BT_INPUT_CONNECTING && d->state != AOS_BT_INPUT_FAILED) continue;   /* on its way */
            if (!d) {
                /* one that failed gives its place */
                for (int i = 0; i < DEV_MAX; i++) if (s_dev[i].used && s_dev[i].adding && s_dev[i].state == AOS_BT_INPUT_FAILED) s_dev[i].used = false;
                lock();
                d = new_dev();
                if (d) d->used = true;
                unlock();
            }
            if (!d) { ESP_LOGW(TAG, "no room for another device"); continue; }
            ble_store_util_delete_peer(&a);         /* added again: from scratch */
            d->addr = a;
            snprintf(d->name, sizeof d->name, "%s", o.who.name[0] ? o.who.name : "Bluetooth");
            clean_name(d->name);
            d->looks = o.who.appearance;
            d->adding = true;
            d->lost = d->known = false;
            d->state = AOS_BT_INPUT_CONNECTING;
            s_scan_want = false;
        }
    }

    /* setups that never ended */
    uint32_t now = now_ms(), next = 60000;
    for (int i = 0; i < DEV_MAX; i++) {
        indev_t *d = &s_dev[i];
        if (!d->used || !d->limit) continue;
        if ((int32_t)(now - d->limit) >= 0) { d->limit = 0; give_up(d, "it did not finish", 0); }
        else if (d->limit - now < next) next = d->limit - now;
    }
    if (s_caps_new) {
        s_caps_new = false;
        uint8_t v = s_caps_on ? 2 : 0;
        for (int i = 0; i < DEV_MAX; i++)
            if (s_dev[i].used && s_dev[i].state == AOS_BT_INPUT_READY && s_dev[i].led_h)
                ble_gattc_write_no_rsp_flat(s_dev[i].conn, s_dev[i].led_h, &v, 1);
    }
    later(next + 50);

    /* the air: a scan of ours, a device being added, the ones away */
    indev_t *add = NULL;
    ble_addr_t away[DEV_MAX];
    int n = 0;
    for (int i = 0; i < DEV_MAX; i++) {
        indev_t *d = &s_dev[i];
        if (!d->used || d->conn != NO_CONN || d->state == AOS_BT_INPUT_FAILED || d->lost) continue;
        if (d->adding) add = d;
        else {
            away[n] = d->addr;
            away[n++].type &= 1;            /* the accept list knows public and random */
        }
    }
    bool app = aos_ble_scan_busy();
    if (s_scanning && (!s_scan_want || app)) {
        ble_gap_disc_cancel();
        s_scanning = false;
    }
    if (s_waiting && (app || s_scan_want || add || !n)) { ble_gap_conn_cancel(); return; }   /* its event brings us back */
    if (app || s_waiting || s_direct || s_scanning || ble_gap_conn_active() || ble_gap_disc_active()) return;

    if (s_scan_want) {
        static const struct ble_gap_disc_params p = { .itvl = 80, .window = 48, .filter_duplicates = 0 };     /* 50 ms, 30 of them */
        int rc = ble_gap_disc(aos_ble_own_addr_type(), SCAN_MS, &p, gap_cb, NULL);
        s_scanning = rc == 0;
        if (rc) { ESP_LOGW(TAG, "scan: %d", rc); later(1000); }
        return;
    }
    /* 7.5 to 15 ms between packets: what a pointer needs to look alive. The
     * device then asks for its own, with a latency that lets it rest. */
    static const struct ble_gap_conn_params FAST = { .scan_itvl = 32, .scan_window = 32, .itvl_min = 6, .itvl_max = 12,
                                                     .latency = 0, .supervision_timeout = 300 };
    /* waiting for one that sleeps: the radio listens 20 ms of every 100, the
     * rest is the Wi-Fi's */
    static const struct ble_gap_conn_params SLOW = { .scan_itvl = 160, .scan_window = 32, .itvl_min = 6, .itvl_max = 12,
                                                     .latency = 0, .supervision_timeout = 300 };
    int rc;
    if (add) {
        rc = ble_gap_connect(aos_ble_own_addr_type(), &add->addr, ADD_MS, &FAST, gap_cb, NULL);
        s_direct = rc == 0;
        if (rc) { add->state = AOS_BT_INPUT_FAILED; ESP_LOGW(TAG, "connect: %d", rc); }
        return;
    }
    if (!n) return;
    rc = ble_gap_wl_set(away, (uint8_t)n);
    if (!rc) rc = ble_gap_connect(aos_ble_own_addr_type(), NULL, BLE_HS_FOREVER, &SLOW, gap_cb, NULL);
    s_waiting = rc == 0;
    if (rc) {
        /* the three links taken, most likely: later */
        static int said;
        if (rc != said) ESP_LOGW(TAG, "waiting for the devices: %d", rc);
        said = rc;
        later(5000);
    }
}

/* An app wants the air (aos_ble_scan.c, host task): true while it is not
 * free yet; the app's loop is run again once it is. */
bool aos_ble_input_yield(void)
{
    if (s_scanning) {
        ble_gap_disc_cancel();
        s_scanning = false;
    }
    if (!s_waiting) return s_direct;        /* one being added is a matter of seconds */
    ble_gap_conn_cancel();
    return true;
}

void aos_ble_input_resume(void) { if (s_mx) kick(); }

static bool looks_like_input(const struct ble_hs_adv_fields *f)
{
    if (f->appearance_is_present && f->appearance >= 0x03C0 && f->appearance <= 0x03C4) return true;
    for (int i = 0; i < f->num_uuids16; i++) if (ble_uuid_u16(&f->uuids16[i].u) == 0x1812) return true;
    return false;
}

static void heard(const struct ble_gap_disc_desc *d)
{
    struct ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, d->data, d->length_data) != 0) return;
    lock();
    int i = 0;
    while (i < s_nfound && !(s_found[i].addr_type == (d->addr.type & 1) && s_found[i].addr[0] == d->addr.val[5] &&
                             s_found[i].addr[1] == d->addr.val[4] && s_found[i].addr[2] == d->addr.val[3] &&
                             s_found[i].addr[3] == d->addr.val[2] && s_found[i].addr[4] == d->addr.val[1] &&
                             s_found[i].addr[5] == d->addr.val[0])) i++;
    if (i == s_nfound) {
        /* the name often comes only in the scan response, which has no
         * UUID: it is taken for one already known to be an input device */
        if (i == FOUND_MAX || !looks_like_input(&f)) { unlock(); return; }
        memset(&s_found[i], 0, sizeof s_found[i]);
        s_found[i].addr_type = d->addr.type & 1;
        for (int k = 0; k < 6; k++) s_found[i].addr[k] = d->addr.val[5 - k];
        s_nfound++;
    }
    aos_bt_input_found_t *o = &s_found[i];
    o->rssi = d->rssi;
    if (f.appearance_is_present) o->appearance = f.appearance;
    if (f.name && f.name_len && (f.name_is_complete || !o->name[0])) {
        size_t n = f.name_len < sizeof o->name - 1 ? f.name_len : sizeof o->name - 1;
        memcpy(o->name, f.name, n);
        o->name[n] = 0;
        clean_name(o->name);
    }
    unlock();
}

static int gap_cb(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    indev_t *d;
    struct ble_gap_conn_desc c;
    switch (ev->type) {
    case BLE_GAP_EVENT_DISC:
        heard(&ev->disc);
        return 0;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        s_scanning = false;
        s_scan_want = false;
        kick();
        return 0;
    case BLE_GAP_EVENT_CONNECT: {
        bool direct = s_direct;
        s_direct = s_waiting = false;
        aos_ble_scan_kick();                /* an app may be waiting for the air */
        later(200);
        if (ev->connect.status) {
            if (direct)
                for (int i = 0; i < DEV_MAX; i++)
                    if (s_dev[i].used && s_dev[i].adding && s_dev[i].conn == NO_CONN) {
                        ESP_LOGW(TAG, "\"%s\" did not answer (%d)", s_dev[i].name, ev->connect.status);
                        s_dev[i].state = AOS_BT_INPUT_FAILED;
                    }
            return 0;
        }
        if (ble_gap_conn_find(ev->connect.conn_handle, &c) != 0) return 0;
        d = by_addr(&c.peer_id_addr);
        if (!d) d = by_addr(&c.peer_ota_addr);
        if (!d || !thread_ready()) {
            ble_gap_terminate(ev->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
            return 0;
        }
        d->conn = ev->connect.conn_handle;
        d->state = AOS_BT_INPUT_CONNECTING;
        d->limit = now_ms() + SETUP_MS;
        ESP_LOGI(TAG, "\"%s\" connected (%u)", d->name, d->conn);
        int rc = ble_gap_security_initiate(d->conn);
        if (rc && rc != BLE_HS_EALREADY) give_up(d, "no encryption", rc);
        return 0;
    }
    case BLE_GAP_EVENT_DISCONNECT:
        d = by_conn(ev->disconnect.conn.conn_handle);
        if (d) {
            ESP_LOGI(TAG, "\"%s\" gone (%d)", d->name, ev->disconnect.reason);
            tell(d, MSG_CLOSE);
            d->conn = NO_CONN;
            d->pin = d->limit = 0;
            if (d->state != AOS_BT_INPUT_FAILED) d->state = d->adding ? AOS_BT_INPUT_FAILED : AOS_BT_INPUT_AWAY;
        }
        later(200);
        return 0;
    case BLE_GAP_EVENT_ENC_CHANGE:
        d = by_conn(ev->enc_change.conn_handle);
        if (!d) return 0;
        d->pin = 0;
        if (ble_gap_conn_find(d->conn, &c) != 0 || !c.sec_state.encrypted) {
            if (!d->adding) {
                /* its keys or ours are gone: it was paired with something
                 * else since. Not again by itself: anyone could say so. */
                d->lost = true;
                d->state = AOS_BT_INPUT_FAILED;
            }
            give_up(d, "not encrypted", ev->enc_change.status);
            return 0;
        }
        if (d->state == AOS_BT_INPUT_SETUP || d->state == AOS_BT_INPUT_READY) return 0;    /* a second procedure's */
        d->addr = c.peer_id_addr;
        d->state = AOS_BT_INPUT_SETUP;
        d->limit = now_ms() + SETUP_MS;
        AT(d) = 0;
        d->step = d->known ? ST_SUB : ST_MTU;
        ESP_LOGI(TAG, "\"%s\" encrypted (authenticated %d, bonded %d)%s", d->name, c.sec_state.authenticated,
                 c.sec_state.bonded, d->known ? ", its table is known" : "");
        setup_next(d);
        return 0;
    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        d = by_conn(ev->passkey.conn_handle);
        if (!d) return 0;
        struct ble_sm_io io = { .action = ev->passkey.params.action };
        if (!d->adding || (io.action != BLE_SM_IOACT_DISP && io.action != BLE_SM_IOACT_NUMCMP)) {
            give_up(d, "a pairing method we do not do", io.action);
            return 0;
        }
        if (io.action == BLE_SM_IOACT_DISP) {
            /* a keyboard: the number shown here is typed there */
            uint32_t pk;
            aos_hal_random(&pk, sizeof pk);
            io.passkey = d->pin = 100000 + pk % 900000;
            d->state = AOS_BT_INPUT_PIN;
            d->limit = now_ms() + PIN_MS;
        } else io.numcmp_accept = 1;        /* it was chosen by hand a moment ago */
        ble_sm_inject_io(d->conn, &io);
        return 0;
    }
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        d = by_conn(ev->repeat_pairing.conn_handle);
        if (!d || !d->adding) return BLE_GAP_REPEAT_PAIRING_IGNORE;
        ble_store_util_delete_peer(&d->addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        d = by_conn(ev->notify_rx.conn_handle);
        if (!d || !s_q || d->state != AOS_BT_INPUT_READY) return 0;
        for (int i = 0; i < d->nrep; i++) {
            if (d->rep[i].val != ev->notify_rx.attr_handle) continue;
            msg_t m = { .what = MSG_REPORT, .dev = (uint8_t)(d - s_dev), .id = d->rep[i].id };
            uint16_t n = OS_MBUF_PKTLEN(ev->notify_rx.om);
            m.len = (uint8_t)(n > sizeof m.data ? sizeof m.data : n);
            os_mbuf_copydata(ev->notify_rx.om, 0, m.len, m.data);
            xQueueSend(s_q, &m, 0);
            return 0;
        }
        return 0;
    }
    case BLE_GAP_EVENT_CONN_UPDATE:
        d = by_conn(ev->conn_update.conn_handle);
        if (d && !ev->conn_update.status && ble_gap_conn_find(d->conn, &c) == 0)
            ESP_LOGI(TAG, "\"%s\": every %u x1.25 ms, latency %u, timeout %u0 ms", d->name, c.conn_itvl, c.conn_latency,
                     c.supervision_timeout);
        return 0;
    default:
        return 0;
    }
}

/* ---- from aos_ble.c ---- */

void aos_ble_input_init(void)
{
    if (s_ready || !mem_ready()) return;
    ble_npl_event_init(&s_kick, pump, NULL);
    ble_npl_callout_init(&s_later, nimble_port_get_dflt_eventq(), pump, NULL);
    s_ready = true;
}

/* Every link is gone: the host reset, or the stack is going down. */
void aos_ble_input_reset(void)
{
    s_waiting = s_direct = s_scanning = s_scan_want = false;
    for (int i = 0; i < DEV_MAX; i++) {
        indev_t *d = &s_dev[i];
        if (!d->used) continue;
        if (d->conn != NO_CONN) tell(d, MSG_CLOSE);
        d->conn = NO_CONN;
        d->pin = d->limit = 0;
        d->state = d->adding ? AOS_BT_INPUT_FAILED : AOS_BT_INPUT_AWAY;
    }
}

void aos_ble_input_deinit(void)
{
    if (!s_ready) return;
    s_ready = false;
    ble_npl_callout_stop(&s_later);
    ble_npl_callout_deinit(&s_later);
    ble_npl_event_deinit(&s_kick);
    aos_ble_input_reset();
}

void aos_ble_input_synced(void) { kick(); }

/* ---- the HAL ---- */

bool aos_hal_bt_input_scan(bool on)
{
    if (!mem_ready() || (on && !aos_ble_running())) return false;
    if (on && !s_scan_want) {
        lock();
        s_nfound = 0;
        unlock();
    }
    s_scan_want = on;
    kick();
    return true;
}

bool aos_hal_bt_input_scanning(void) { return s_scan_want; }

int aos_hal_bt_input_found(aos_bt_input_found_t *out, int max)
{
    if (!mem_ready()) return 0;
    lock();
    int n = s_nfound < max ? s_nfound : max;
    memcpy(out, s_found, (size_t)n * sizeof *out);
    unlock();
    return n;
}

static bool order(int op, const aos_bt_input_found_t *who)
{
    if (!mem_ready() || !aos_ble_running()) return false;
    lock();
    bool ok = s_order_w - s_order_r < ORDER_MAX;
    if (ok) s_order[s_order_w++ % ORDER_MAX] = (order_t){ .op = (uint8_t)op, .who = *who };
    unlock();
    kick();
    return ok;
}

bool aos_hal_bt_input_add(const aos_bt_input_found_t *who) { return who && order(ORDER_ADD, who); }

bool aos_hal_bt_input_forget(const uint8_t addr[6], uint8_t addr_type)
{
    aos_bt_input_found_t w = { .addr_type = addr_type };
    memcpy(w.addr, addr, 6);
    return order(ORDER_FORGET, &w);
}

int aos_hal_bt_input_list(aos_bt_input_t *out, int max)
{
    if (!mem_ready()) return 0;
    int n = 0;
    lock();
    for (int i = 0; i < DEV_MAX && n < max; i++) {
        const indev_t *d = &s_dev[i];
        if (!d->used) continue;
        aos_bt_input_t *o = &out[n++];
        memset(o, 0, sizeof *o);
        o->addr_type = d->addr.type & 1;
        for (int k = 0; k < 6; k++) o->addr[k] = d->addr.val[5 - k];
        snprintf(o->name, sizeof o->name, "%s", d->name);
        o->appearance = d->looks;
        o->state = d->state;
        o->battery = (int8_t)(d->state == AOS_BT_INPUT_READY ? d->battery : -1);
        o->pin = d->pin;
        o->lost = d->lost;
    }
    unlock();
    return n;
}
