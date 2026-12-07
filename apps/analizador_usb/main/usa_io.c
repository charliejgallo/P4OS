/*
 * P4OS - USB analyser: the thread that talks to the devices.
 *
 * It is the only one that calls aos_hal_usb_raw_*. Each round it:
 *   - every 700 ms reads the host's list, keeps what it knew of each device
 *     (by address, VID and PID) and reads a little of one new device: its
 *     device descriptor, the first configuration's header (power), and the
 *     manufacturer, product and serial number in its first language;
 *   - opens the device the screen asks for and reads it whole (every
 *     configuration, the device qualifier, BOS, every string in every
 *     language, the HID report descriptors), then publishes it in
 *     usa_sh.det_new for the UI to take;
 *   - runs one control request by hand, or one step of the live HID
 *     reader or of the bulk test, so none of them holds up the others.
 *
 * Nothing here calls _(): the thread may run while another app is in front,
 * and _() translates with the catalog of the app in front. States go to the
 * UI as numbers and the UI says them.
 *
 * Every transfer has a short timeout (a second at most), so destroy()
 * waits for the thread to return before the .so is unloaded.
 */
#include "usa.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

#define CTL_MS     500              /* a control request of the thread's own */
#define LIST_MS    700
#define CFG_MAX_B  4096             /* a configuration this long is plenty */

usa_shared_t usa_sh;

static void *s_mx;
static volatile bool s_done = true;
static aos_usb_raw_t *s_h;          /* the device on screen, while it is open */
static uint8_t s_h_addr;
static uint32_t s_h_key;
static uint8_t s_cur_addr;          /* the device on screen, open or not */
static uint32_t s_cur_key;
static uint32_t s_read_key;         /* the device whose detail went out last */
static bool s_watching;             /* the HID driver copies us a device's reports */

void usa_lock(void) { aos_hal_mutex_lock(s_mx); }
void usa_unlock(void) { aos_hal_mutex_unlock(s_mx); }
uint32_t usa_ms(void) { return (uint32_t)(aos_hal_uptime_us() / 1000); }

void *usa_alloc(size_t n)
{
    if (!n) n = 1;
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (p) {
        memset(p, 0, n);
        return p;
    }
#endif
    return calloc(1, n);
}

void usa_free(void *p)
{
    if (!p) return;
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    heap_caps_free(p);
#else
    free(p);
#endif
}

bool usa_known_loopback(uint16_t vid, uint16_t pid)
{
    static const struct { uint16_t vid, pid; } K[] = {
        { 0x0525, 0xA4A0 },         /* Linux's Gadget Zero */
        { 0x0525, 0xA4A4 },         /* Gadget Zero, as some kernels number it */
        { 0x04B4, 0x1004 },         /* Cypress FX2 bulkloop example */
        { 0x04B4, 0x1003 },         /* Cypress FX2 bulksrc example */
        { 0xCAFE, 0x4010 },         /* TinyUSB's vendor loopback example */
    };
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++)
        if (K[i].vid == vid && K[i].pid == pid) return true;
    return false;
}

void usa_utf16_to_utf8(const uint8_t *s, int n, char *out, size_t cap)
{
    size_t o = 0;
    for (int i = 0; i + 1 < n && o + 5 < cap; i += 2) {
        uint32_t c = (uint32_t)(s[i] | s[i + 1] << 8);
        if (!c) break;              /* Espressif's own strings end in a NUL */
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
            uint32_t lo = (uint32_t)(s[i + 2] | s[i + 3] << 8);
            if (lo >= 0xDC00 && lo < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        if (c < 0x20) c = '?';
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) {
            out[o++] = (char)(0xC0 | c >> 6);
            out[o++] = (char)(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out[o++] = (char)(0xE0 | c >> 12);
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[o++] = (char)(0xF0 | c >> 18);
            out[o++] = (char)(0x80 | ((c >> 12) & 0x3F));
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    out[o] = 0;
    /* some pad their names with spaces */
    while (o && out[o - 1] == ' ') out[--o] = 0;
}

static int ctl(aos_usb_raw_t *h, uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *buf, uint16_t len)
{
    return aos_hal_usb_raw_control(h, type, req, value, index, buf, len, CTL_MS);
}

/* a string descriptor's text; false if the device did not give it */
static bool get_string(aos_usb_raw_t *h, uint8_t index, uint16_t lang, char *out, size_t cap)
{
    uint8_t b[256];
    int r = ctl(h, 0x80, 0x06, (uint16_t)(0x0300 | index), lang, b, 255);
    if (r < 2 || b[1] != 3) return false;
    int n = b[0] < r ? b[0] : r;
    usa_utf16_to_utf8(b + 2, n - 2, out, cap);
    return true;
}

static int get_langs(aos_usb_raw_t *h, uint16_t *out, int max)
{
    uint8_t b[64];
    int r = ctl(h, 0x80, 0x06, 0x0300, 0, b, sizeof b);
    if (r < 4 || b[1] != 3) return 0;
    int n = (b[0] < r ? b[0] : r) - 2, k = 0;
    for (int i = 0; i + 1 < n && k < max; i += 2) out[k++] = (uint16_t)(b[2 + i] | b[3 + i] << 8);
    return k;
}

/* ---- the list ---- */

static uint32_t dev_key(const aos_usb_dev_t *d)
{
    return (uint32_t)d->addr << 24 ^ (uint32_t)d->vid << 8 ^ d->pid ^ (uint32_t)d->port << 20;
}

/* The board's tokens for what it does with a device: the system's (a
 * driver), ours, or another app's (its owner name for the raw access). */
static bool system_token(const char *t, size_t l)
{
    static const char *const S[] = { "keyboard", "mouse", "gamepad", "media keys", "system keys", "HID", "hub",
                                     "MIDI", "serial", "camera", "speaker", "microphone", "disk", "not mounted" };
    if (l && t[0] == '/') return true;
    for (size_t i = 0; i < sizeof S / sizeof S[0]; i++)
        if (strlen(S[i]) == l && !strncmp(S[i], t, l)) return true;
    return false;
}

static void split_uses(usa_dev_t *v)
{
    v->uses[0] = v->other[0] = 0;
    v->system = false;
    size_t ou = 0, oo = 0;
    for (const char *u = v->d.uses; *u;) {
        const char *e = strchr(u, ',');
        size_t l = e ? (size_t)(e - u) : strlen(u);
        if (system_token(u, l)) {
            v->system = true;
            ou += (size_t)snprintf(v->uses + ou, ou < sizeof v->uses ? sizeof v->uses - ou : 0, "%s%.*s",
                                   ou ? ", " : "", (int)l, u);
            if (ou >= sizeof v->uses) ou = sizeof v->uses - 1;
        } else if (l && !(l <= strlen(USA_OWNER) && !strncmp(u, USA_OWNER, l))) {
            /* ours is left out, also cut short: "uses" holds 39 characters
             * and the board's own come first ("keyboard, media keys,
             * system keys, anal") */
            oo += (size_t)snprintf(v->other + oo, oo < sizeof v->other ? sizeof v->other - oo : 0, "%s%.*s",
                                   oo ? ", " : "", (int)l, u);
            if (oo >= sizeof v->other) oo = sizeof v->other - 1;
        }
        u += l;
        while (*u == ',' || *u == ' ') u++;
    }
}

/* The old way, opening the device: for one the host keeps nothing of (the
 * simulator on the Mac's libusb). */
static void probe_open(usa_dev_t *v)
{
    aos_usb_raw_t *h = aos_hal_usb_raw_open(v->d.addr, USA_OWNER);
    if (!h) {
        v->probe_failed = true;
        return;
    }
    uint8_t b[18];
    int r = ctl(h, 0x80, 0x06, 0x0100, 0, b, 18);
    uint8_t imf = 0, ipr = 0, ise = 0;
    if (r >= 8) {
        v->bcd_usb = (uint16_t)(b[2] | b[3] << 8);
        v->dclass = b[4];
        v->dsub = b[5];
        v->dproto = b[6];
    }
    if (r >= 18) {
        imf = b[14];
        ipr = b[15];
        ise = b[16];
        v->nconf = b[17];
    }
    r = ctl(h, 0x80, 0x06, 0x0200, 0, b, 9);
    if (r >= 9 && b[1] == 2) {
        v->max_ma = (uint16_t)(b[8] * 2);
        v->self_powered = b[7] & 0x40;
        v->has_power = true;
    }
    uint16_t lang[1];
    if ((imf || ipr || ise) && get_langs(h, lang, 1) == 1) {
        if (imf) get_string(h, imf, lang[0], v->vendor, sizeof v->vendor);
        if (ipr) get_string(h, ipr, lang[0], v->product, sizeof v->product);
        if (ise) get_string(h, ise, lang[0], v->serial, sizeof v->serial);
    }
    if (r == AOS_USB_RAW_GONE) v->probe_failed = true;
    aos_hal_usb_raw_close(h);
}

/* What the list shows of a new device, from what the host read when it came
 * (no request reaches the device: it may be the system's), and the hub it
 * hangs from (that part does ask the hub, so it is this thread's). */
static void probe(usa_dev_t *v)
{
    v->probed = true;
    v->hub_power = -1;
    uint8_t b[64];
    int n = aos_hal_usb_descriptors(v->d.addr, b, sizeof b);
    if (n >= 18) {
        v->bcd_usb = (uint16_t)(b[2] | b[3] << 8);
        v->dclass = b[4];
        v->dsub = b[5];
        v->dproto = b[6];
        v->nconf = b[17];
        if (n >= 27 && b[19] == 2) {
            v->max_ma = (uint16_t)(b[26] * 2);
            v->self_powered = b[25] & 0x40;
            v->has_power = true;
        }
    }
    aos_usb_dev_detail_t dt;
    if (aos_hal_usb_device_detail(v->d.addr, &dt)) {
        snprintf(v->serial, sizeof v->serial, "%s", dt.serial);
        if (!v->has_power) {
            v->max_ma = dt.max_power_ma;
            v->self_powered = dt.self_powered;
            v->has_power = true;
        }
        v->hub_addr = dt.hub_addr;
        v->hub_ports = dt.hub_ports;
        v->hub_power = dt.hub_addr ? dt.hub_power : -1;
        v->hub_vid = dt.hub_vid;
        v->hub_pid = dt.hub_pid;
        snprintf(v->hub_product, sizeof v->hub_product, "%s", dt.hub_product);
        v->own_ports = dt.ports;
        v->own_power = dt.power;
    } else v->own_power = -1;
    v->is_hub = v->d.cls == 0x09;
    if (n < 18 && !v->system) probe_open(v);
}

static void list_round(void)
{
    static aos_usb_dev_t got[USA_DEV_MAX];
    static usa_dev_t next[USA_DEV_MAX];
    bool on = aos_hal_usb_host_on();
    int n = on ? aos_hal_usb_devices(got, USA_DEV_MAX) : 0;
    if (n < 0) n = 0;
    usa_lock();
    bool changed = on != usa_sh.host_on || n != usa_sh.ndevs;
    for (int i = 0; i < n; i++) {
        uint32_t k = dev_key(&got[i]);
        usa_dev_t *old = NULL;
        for (int j = 0; j < usa_sh.ndevs; j++)
            if (usa_sh.devs[j].key == k) old = &usa_sh.devs[j];
        if (old) next[i] = *old;
        else {
            memset(&next[i], 0, sizeof next[i]);
            changed = true;
        }
        if (strcmp(next[i].d.uses, got[i].uses) || !old || old != &usa_sh.devs[i]) changed = true;
        next[i].d = got[i];
        next[i].key = k;
        split_uses(&next[i]);
    }
    /* the refused ones: the board asks the hub once a second, this only reads */
    aos_usb_refused_t rf[8];
    int nr = on ? aos_hal_usb_refused(rf, 8) : 0;
    if (nr < 0) nr = 0;
    if (nr != usa_sh.nrefused || memcmp(rf, usa_sh.refused, sizeof rf[0] * (size_t)nr)) {
        memcpy(usa_sh.refused, rf, sizeof rf[0] * (size_t)nr);
        usa_sh.nrefused = nr;
        usa_sh.list_gen++;
    }
    /* a hub's ports come a moment after it does, and its supply is asked
     * again every 5 s: the stored values, read again (nothing is asked) */
    for (int i = 0; i < n; i++)
        if (next[i].probed && next[i].d.cls == 0x09) {
            aos_usb_dev_detail_t dt;
            if (aos_hal_usb_device_detail(next[i].d.addr, &dt) &&
                (dt.ports != next[i].own_ports || dt.power != next[i].own_power)) {
                next[i].own_ports = dt.ports;
                next[i].own_power = dt.power;
                changed = true;
            }
        }
    if (changed) {
        memcpy(usa_sh.devs, next, sizeof(usa_dev_t) * (size_t)n);
        usa_sh.ndevs = n;
        usa_sh.host_on = on;
        usa_sh.list_gen++;
    }
    usa_unlock();
    /* the new ones read, one at a time, outside the lock */
    for (int round = 0; round < USA_DEV_MAX && !usa_sh.quit; round++) {
        usa_lock();
        int pi = -1;
        for (int i = 0; i < usa_sh.ndevs && pi < 0; i++)
            if (!usa_sh.devs[i].probed) pi = i;
        usa_dev_t v;
        if (pi >= 0) v = usa_sh.devs[pi];
        usa_unlock();
        if (pi < 0) return;
        probe(&v);
        usa_lock();
        for (int i = 0; i < usa_sh.ndevs; i++)
            if (usa_sh.devs[i].key == v.key) {
                usa_dev_t keep = usa_sh.devs[i];
                usa_sh.devs[i] = v;
                usa_sh.devs[i].d = keep.d;         /* the list may have moved on meanwhile */
                split_uses(&usa_sh.devs[i]);
                usa_sh.list_gen++;
            }
        usa_unlock();
    }
}

/* ---- one device, whole ---- */

static void free_detail(usa_detail_t *d)
{
    if (!d) return;
    for (int i = 0; i < USA_CFG_MAX; i++) usa_free(d->cfg[i]);
    for (int i = 0; i < USA_HID_MAX; i++) usa_free(d->hid[i].rd);
    usa_free(d->bos);
    usa_free(d->str);
    usa_free(d);
}

static void set_det_state(int st)
{
    usa_lock();
    usa_sh.det_state = st;
    usa_sh.det_gen++;
    usa_unlock();
}

/* the HID interfaces of the configuration in use, and their report descriptors */
static void read_hid(aos_usb_raw_t *h, usa_detail_t *d, const uint8_t *c, int len)
{
    usa_hidif_t *cur = NULL;
    for (int o = 0; o + 2 <= len && c[o] >= 2 && o + c[o] <= len; o += c[o]) {
        const uint8_t *p = c + o;
        if (p[1] == 4 && p[0] >= 9) {
            cur = NULL;
            if (p[5] == 0x03 && p[3] == 0 && d->nhid < USA_HID_MAX) {
                cur = &d->hid[d->nhid++];
                cur->intf = p[2];
                cur->sub = p[6];
                cur->proto = p[7];
            }
        } else if (cur && p[1] == 0x21 && p[0] >= 9) {
            for (int k = 0; k < p[5] && 6 + 3 * k + 2 < p[0]; k++)
                if (p[6 + 3 * k] == 0x22) cur->rd_want = p[7 + 3 * k] | p[8 + 3 * k] << 8;
        } else if (cur && p[1] == 5 && p[0] >= 7 && (p[3] & 3) == 3) {
            if (p[2] & 0x80) {
                if (!cur->ep_in) {
                    cur->ep_in = p[2];
                    cur->in_mps = (uint16_t)((p[4] | p[5] << 8) & 0x7FF);
                    cur->in_interval = p[6];
                }
            } else if (!cur->ep_out) cur->ep_out = p[2];
        }
    }
    for (int i = 0; i < d->nhid; i++) {
        usa_hidif_t *f = &d->hid[i];
        int want = f->rd_want > 0 && f->rd_want <= 4096 ? f->rd_want : 1024;
        f->rd = usa_alloc((size_t)want);
        if (!f->rd) continue;
        /* without a handle, the one the system's HID driver read */
        int r = h ? aos_hal_usb_raw_control(h, 0x81, 0x06, 0x2200, f->intf, f->rd, (uint16_t)want, 1000)
                  : aos_hal_usb_hid_report_desc(d->addr, f->intf, f->rd, want);
        if (r > 0) f->rd_len = r;
        else {
            f->rd_err = h ? r : 0;
            usa_free(f->rd);
            f->rd = NULL;
        }
    }
}

static bool read_detail(aos_usb_raw_t *h, usa_detail_t *d)
{
    uint8_t b[16];
    int r = ctl(h, 0x80, 0x06, 0x0100, 0, d->dev, 18);
    if (r < 8) return false;
    d->dev_len = r;
    uint16_t bcd = (uint16_t)(d->dev[2] | d->dev[3] << 8);
    if (bcd >= 0x0200 || d->info.d.speed == 2) {
        r = ctl(h, 0x80, 0x06, 0x0600, 0, d->qual, 10);
        d->qual_len = r > 0 ? r : 0;
    }
    if (bcd >= 0x0201) {
        r = ctl(h, 0x80, 0x06, 0x0F00, 0, b, 5);
        if (r >= 5 && b[1] == 0x0F) {
            int tot = b[2] | b[3] << 8;
            if (tot > 1024) tot = 1024;
            d->bos = usa_alloc((size_t)tot);
            if (d->bos) {
                r = ctl(h, 0x80, 0x06, 0x0F00, 0, d->bos, (uint16_t)tot);
                d->bos_len = r > 0 ? r : 0;
            }
        }
    }
    r = ctl(h, 0x80, 0x08, 0, 0, b, 1);
    d->active = r == 1 ? b[0] : -1;
    int ncfg = d->dev_len >= 18 ? d->dev[17] : 1;
    if (ncfg > USA_CFG_MAX) ncfg = USA_CFG_MAX;
    for (int i = 0; i < ncfg; i++) {
        uint8_t hd[9];
        r = ctl(h, 0x80, 0x06, (uint16_t)(0x0200 | i), 0, hd, 9);
        if (r == AOS_USB_RAW_GONE) return false;
        if (r < 9 || hd[1] != 2) continue;
        int tot = hd[2] | hd[3] << 8;
        if (tot < 9) tot = 9;
        if (tot > CFG_MAX_B) tot = CFG_MAX_B;
        uint8_t *c = usa_alloc((size_t)tot);
        if (!c) break;
        r = aos_hal_usb_raw_control(h, 0x80, 0x06, (uint16_t)(0x0200 | i), 0, c, (uint16_t)tot, 1000);
        if (r < 9) {
            usa_free(c);
            continue;
        }
        d->cfg[d->ncfg] = c;
        d->cfg_len[d->ncfg] = r;
        d->ncfg++;
    }
    /* the strings: every index the descriptors name, in every language */
    d->str = usa_alloc(sizeof(usa_str_t) * USA_STR_MAX);
    d->nlangs = get_langs(h, d->langs, USA_LANG_MAX);
    if (d->str && d->nlangs) {
        uint8_t idx[USA_STR_MAX];
        int ni = usa_desc_string_refs(d, idx, USA_STR_MAX);
        for (int l = 0; l < d->nlangs; l++)
            for (int i = 0; i < ni && d->nstr < USA_STR_MAX; i++) {
                usa_str_t *s = &d->str[d->nstr];
                if (get_string(h, idx[i], d->langs[l], s->text, sizeof s->text)) {
                    s->index = idx[i];
                    s->lang = d->langs[l];
                    d->nstr++;
                }
                if (aos_hal_usb_raw_gone(h) || usa_sh.quit) return false;
            }
    }
    /* HID: the configuration in use, or the first */
    int ci = 0;
    for (int i = 0; i < d->ncfg; i++)
        if (d->cfg[i][5] == d->active) ci = i;
    if (d->ncfg) read_hid(h, d, d->cfg[ci], d->cfg_len[ci]);
    return !aos_hal_usb_raw_gone(h);
}

/* What the host read when the device came, nothing asked of the device:
 * its device descriptor, its active configuration, the strings the host
 * keeps (in the language it chose) and, for HID, the report descriptors
 * the system's driver read. */
static bool read_light(usa_detail_t *d)
{
    int cap = 18 + CFG_MAX_B;
    uint8_t *b = usa_alloc((size_t)cap);
    if (!b) return false;
    int n = aos_hal_usb_descriptors(d->addr, b, cap);
    if (n < 18) {
        usa_free(b);
        return false;
    }
    memcpy(d->dev, b, 18);
    d->dev_len = 18;
    d->active = -1;
    if (n >= 18 + 9 && b[19] == 2) {
        int cl = n - 18;
        d->cfg[0] = usa_alloc((size_t)cl);
        if (d->cfg[0]) {
            memcpy(d->cfg[0], b + 18, (size_t)cl);
            d->cfg_len[0] = cl;
            d->ncfg = 1;
            d->active = d->cfg[0][5];
        }
    }
    usa_free(b);
    d->light = true;
    d->str = usa_alloc(sizeof(usa_str_t) * USA_STR_MAX);
    if (d->str) {
        const char *t[3] = { d->info.d.vendor, d->info.d.product, d->info.serial };
        for (int i = 0; i < 3; i++)
            if (d->dev[14 + i] && t[i][0]) {
                usa_str_t *s = &d->str[d->nstr++];
                s->index = d->dev[14 + i];
                s->lang = 0;                /* the host's choice */
                snprintf(s->text, sizeof s->text, "%s", t[i]);
            }
    }
    if (d->ncfg) read_hid(NULL, d, d->cfg[0], d->cfg_len[0]);
    return true;
}

static void watch_stop(void)
{
    if (s_watching) aos_hal_usb_hid_watch(0);
    s_watching = false;
}

/* open the device on screen if it is not: the user asked for something
 * only the device itself can answer */
static bool ensure_open(void)
{
    if (s_h) return true;
    if (!s_cur_addr) return false;
    s_h = aos_hal_usb_raw_open(s_cur_addr, USA_OWNER);
    if (!s_h) return false;
    s_h_addr = s_cur_addr;
    s_h_key = s_cur_key;
    return true;
}

static void stop_jobs_locked(void)
{
    usa_sh.hid_on = false;
    usa_sh.hid_state = USA_HID_OFF;
    if (usa_sh.bulk_state == USA_BULK_RUNNING) usa_sh.bulk_state = USA_BULK_STOPPED;
    usa_sh.bulk_on = false;
    usa_sh.ctl_pending = false;
    usa_sh.hid_gen++;
    usa_sh.bulk_gen++;
}

static void close_handle(void)
{
    if (s_h) aos_hal_usb_raw_close(s_h);
    s_h = NULL;
    s_h_addr = 0;
    s_h_key = 0;
}

static void detail_round(void)
{
    usa_lock();
    uint8_t want = usa_sh.want_addr;
    uint32_t key = usa_sh.want_key;
    bool reload = usa_sh.want_reload, full = usa_sh.want_full;
    usa_sh.want_reload = usa_sh.want_full = false;
    int st_now = usa_sh.det_state;
    usa_dev_t info = { 0 };
    bool listed = false;
    for (int i = 0; i < usa_sh.ndevs; i++)
        if (usa_sh.devs[i].key == key) {
            info = usa_sh.devs[i];
            listed = true;
        }
    usa_unlock();

    if (!want || key != s_cur_key) {
        /* another device, or none: let go of this one */
        usa_lock();
        stop_jobs_locked();
        usa_unlock();
        watch_stop();
        close_handle();
        s_read_key = 0;
        s_cur_addr = want;
        s_cur_key = want ? key : 0;
    }
    if (!want) return;
    if ((s_h && aos_hal_usb_raw_gone(s_h)) || (s_read_key == key && !listed && st_now != USA_DET_GONE)) {
        close_handle();
        watch_stop();
        usa_lock();
        stop_jobs_locked();
        usa_sh.det_state = USA_DET_GONE;
        usa_sh.det_gen++;
        usa_unlock();
        return;
    }
    if (s_read_key == key && !reload) return;
    s_read_key = key;
    if (!listed) {
        set_det_state(USA_DET_GONE);
        return;
    }
    usa_detail_t *d = usa_alloc(sizeof *d);
    if (!d) {
        set_det_state(USA_DET_NOMEM);
        return;
    }
    d->addr = want;
    d->info = info;
    bool ok;
    int st = USA_DET_READY;
    if (info.system && !full) {
        /* the system's: never opened unless the user asks */
        set_det_state(USA_DET_READING);
        ok = read_light(d);
        if (!ok) st = USA_DET_OPEN_FAILED;
    } else {
        if (!s_h) {
            set_det_state(USA_DET_OPENING);
            ensure_open();
        }
        if (s_h) {
            set_det_state(USA_DET_READING);
            ok = read_detail(s_h, d);
            if (!ok && aos_hal_usb_raw_gone(s_h)) st = USA_DET_GONE;
        } else {
            /* another app has it: what the host read, if it kept it */
            ok = read_light(d);
            if (!ok) st = USA_DET_OPEN_FAILED;
        }
    }
    if (!d->dev_len) {
        free_detail(d);
        set_det_state(st == USA_DET_READY ? USA_DET_OPEN_FAILED : st);
        return;
    }
    usa_lock();
    if (usa_sh.want_key != key || usa_sh.quit) {
        usa_unlock();
        free_detail(d);
        return;
    }
    usa_detail_t *old = usa_sh.det_new;
    usa_sh.det_new = d;
    usa_sh.det_state = st;
    usa_sh.det_gen++;
    usa_unlock();
    free_detail(old);
    if (st == USA_DET_GONE) close_handle();
}

/* ---- control by hand ---- */

static void control_round(void)
{
    usa_lock();
    if (!usa_sh.ctl_pending) {
        usa_unlock();
        return;
    }
    usa_setup_t s = usa_sh.ctl;
    usa_sh.ctl_pending = false;
    usa_sh.ctl_busy = true;
    usa_unlock();

    usa_ctlrec_t rec = { .s = s, .t_ms = usa_ms() };
    bool in = s.type & 0x80;
    uint8_t *buf = usa_alloc(s.length ? s.length : 1);
    if (!buf) rec.result = AOS_USB_RAW_ERROR;
    else if (!ensure_open()) rec.result = AOS_USB_RAW_GONE;
    else {
        if (!in) memcpy(buf, s.out, s.out_len < s.length ? (size_t)s.out_len : s.length);
        uint64_t t0 = aos_hal_uptime_us();
        rec.result = aos_hal_usb_raw_control(s_h, s.type, s.req, s.value, s.index, buf, s.length, 1000);
        rec.took_us = (uint32_t)(aos_hal_uptime_us() - t0);
    }
    if (in && rec.result > 0) rec.data = buf;
    else usa_free(buf);

    usa_lock();
    if (usa_sh.nhist == USA_HIST_MAX) usa_free(usa_sh.hist[USA_HIST_MAX - 1].data);
    else usa_sh.nhist++;
    memmove(&usa_sh.hist[1], &usa_sh.hist[0], sizeof(usa_ctlrec_t) * (size_t)(usa_sh.nhist - 1));
    usa_sh.hist[0] = rec;
    usa_sh.ctl_busy = false;
    usa_sh.hist_gen++;
    usa_unlock();
}

/* ---- live HID ---- */

static void hid_log(const uint8_t *r, int n)
{
    if (n > USA_RPT_MAX) n = USA_RPT_MAX;
    usa_lock();
    memmove(&usa_sh.hlog[1], &usa_sh.hlog[0], sizeof usa_sh.hlog[0] * (USA_HLOG - 1));
    memmove(&usa_sh.hlog_len[1], &usa_sh.hlog_len[0], sizeof usa_sh.hlog_len[0] * (USA_HLOG - 1));
    memmove(&usa_sh.hlog_ms[1], &usa_sh.hlog_ms[0], sizeof usa_sh.hlog_ms[0] * (USA_HLOG - 1));
    memcpy(usa_sh.hlog[0], r, (size_t)n);
    usa_sh.hlog_len[0] = (uint8_t)n;
    usa_sh.hlog_ms[0] = usa_ms();
    if (usa_sh.nhlog < USA_HLOG) usa_sh.nhlog++;
    usa_sh.hid_reports++;
    usa_sh.hid_gen++;
    usa_unlock();
}

/* true when it did something (a read that waited) */
static bool hid_round(void)
{
    static uint8_t last[16][USA_RPT_MAX];
    static uint8_t last_len[16];
    usa_lock();
    bool on = usa_sh.hid_on, restart = usa_sh.hid_restart;
    usa_hidreq_t q = usa_sh.hreq;
    usa_sh.hid_restart = false;
    usa_unlock();
    if (!on) {
        watch_stop();
        return false;
    }
    if (restart) {
        memset(last_len, 0, sizeof last_len);
        watch_stop();
        int st;
        if (q.by_control && aos_hal_usb_hid_watch(q.addr)) {
            /* the system's driver reads it: a copy of what it gets */
            s_watching = true;
            st = USA_HID_WATCH;
        } else if (!ensure_open()) st = USA_HID_NOHANDLE;
        else if (q.by_control || !q.ep_in) st = USA_HID_CTRL;
        else st = aos_hal_usb_raw_claim(s_h, q.intf, 0) ? USA_HID_INTR : USA_HID_CTRL_CLAIM_FAILED;
        usa_lock();
        usa_sh.hid_state = st;
        if (st == USA_HID_NOHANDLE) usa_sh.hid_on = false;
        usa_sh.hid_gen++;
        usa_unlock();
        if (st == USA_HID_NOHANDLE) return false;
    }
    usa_lock();
    int st = usa_sh.hid_state;
    usa_unlock();
    if (st == USA_HID_WATCH) {
        static aos_usb_hid_report_t rp[16];
        int n = aos_hal_usb_hid_watch_read(rp, 16);
        for (int i = 0; i < n; i++)
            if (rp[i].intf == q.intf) hid_log(rp[i].data, rp[i].len);
        uint32_t lost = aos_hal_usb_hid_watch_dropped();
        usa_lock();
        if (lost != usa_sh.hid_dropped) {
            usa_sh.hid_dropped = lost;
            usa_sh.hid_gen++;
        }
        usa_unlock();
        if (n < 16) aos_hal_sleep_ms(20);
        return true;
    }
    if (!s_h) {
        usa_lock();
        usa_sh.hid_on = false;
        usa_sh.hid_state = USA_HID_NOHANDLE;
        usa_sh.hid_gen++;
        usa_unlock();
        return false;
    }
    uint8_t r[USA_RPT_MAX + 8];
    if (st == USA_HID_INTR) {
        int len = q.in_mps ? q.in_mps : 64;
        if (len > (int)sizeof r) len = sizeof r;
        int n = aos_hal_usb_raw_transfer(s_h, q.ep_in, r, len, 100);
        if (n > 0) hid_log(r, n);
        else if (n == AOS_USB_RAW_GONE) {
            usa_lock();
            usa_sh.hid_on = false;
            usa_sh.hid_state = USA_HID_GONE;
            usa_sh.hid_gen++;
            usa_unlock();
        } else if (n != AOS_USB_RAW_TIMEOUT && n != 0) {
            usa_lock();
            usa_sh.hid_errors++;
            usa_sh.hid_gen++;
            usa_unlock();
            aos_hal_sleep_ms(20);
        }
        return true;
    }
    /* by GET_REPORT, each input report in turn, about 20 times a second */
    int nids = q.nids ? q.nids : 1;
    for (int i = 0; i < nids && i < 16; i++) {
        uint8_t id = q.nids ? q.ids[i] : 0;
        int len = q.nids && q.lens[i] ? q.lens[i] : 64;
        if (len > USA_RPT_MAX) len = USA_RPT_MAX;
        int n = aos_hal_usb_raw_control(s_h, 0xA1, 0x01, (uint16_t)(0x0100 | id), q.intf, r, (uint16_t)len, 200);
        if (n > 0) {
            /* the same report again is not news */
            if (n != last_len[i] || memcmp(last[i], r, (size_t)n)) {
                memcpy(last[i], r, (size_t)n);
                last_len[i] = (uint8_t)n;
                hid_log(r, n);
            }
        } else if (n == AOS_USB_RAW_GONE) {
            usa_lock();
            usa_sh.hid_on = false;
            usa_sh.hid_state = USA_HID_GONE;
            usa_sh.hid_gen++;
            usa_unlock();
            return true;
        } else {
            usa_lock();
            usa_sh.hid_errors++;
            usa_sh.hid_gen++;
            usa_unlock();
        }
    }
    aos_hal_sleep_ms(50);
    return true;
}

/* ---- bulk speed ---- */

static bool bulk_round(void)
{
    static uint8_t *tx, *rx;
    static int buf_size;
    static uint32_t seq;
    usa_lock();
    bool on = usa_sh.bulk_on;
    int st = usa_sh.bulk_state, mode = usa_sh.bulk_mode, size = usa_sh.bulk_size, secs = usa_sh.bulk_secs;
    uint8_t intf = usa_sh.bulk_intf, alt = usa_sh.bulk_alt, out = usa_sh.bulk_out, in = usa_sh.bulk_in;
    uint32_t t0 = usa_sh.bulk_t0;
    usa_unlock();
    if (!on) {
        if (tx || rx) {
            usa_free(tx);
            usa_free(rx);
            tx = rx = NULL;
            buf_size = 0;
        }
        return false;
    }
    int fail = 0;
    if (!ensure_open()) fail = USA_BULK_NOHANDLE;
    else if (st != USA_BULK_RUNNING) {
        /* starting */
        if (!aos_hal_usb_raw_claim(s_h, intf, alt)) fail = USA_BULK_CLAIM_FAILED;
        else if (buf_size != size) {
            usa_free(tx);
            usa_free(rx);
            tx = usa_alloc((size_t)size);
            rx = usa_alloc((size_t)size);
            buf_size = size;
            if (!tx || !rx) fail = USA_BULK_NOMEM;
        }
        if (!fail) {
            usa_lock();
            usa_sh.bulk_state = USA_BULK_RUNNING;
            usa_sh.bulk_tx = usa_sh.bulk_rx = 0;
            usa_sh.bulk_errors = usa_sh.bulk_mismatch = usa_sh.bulk_timeouts = 0;
            usa_sh.bulk_t0 = t0 = usa_ms();
            usa_sh.bulk_ms = 0;
            usa_sh.bulk_gen++;
            usa_unlock();
            seq = 0;
        }
    }
    if (fail) {
        usa_lock();
        usa_sh.bulk_on = false;
        usa_sh.bulk_state = fail;
        usa_sh.bulk_gen++;
        usa_unlock();
        return false;
    }
    /* one step */
    int wrote = 0, got = 0, err = 0, tmo = 0, bad = 0;
    bool gone = false;
    if (mode != USA_BULK_READ) {
        seq++;
        for (int i = 0; i < size; i++) tx[i] = (uint8_t)(i * 7 + seq);
        int r = aos_hal_usb_raw_transfer(s_h, out, tx, size, 1000);
        if (r > 0) wrote = r;
        else if (r == AOS_USB_RAW_TIMEOUT) tmo++;
        else if (r == AOS_USB_RAW_GONE) gone = true;
        else err++;
    }
    if (!gone && (mode == USA_BULK_READ || (mode == USA_BULK_LOOP && wrote > 0))) {
        int want = mode == USA_BULK_LOOP ? wrote : size;
        while (got < want) {
            int r = aos_hal_usb_raw_transfer(s_h, in, rx + got, want - got, 1000);
            if (r > 0) got += r;
            else {
                if (r == AOS_USB_RAW_TIMEOUT) tmo++;
                else if (r == AOS_USB_RAW_GONE) gone = true;
                else err++;
                break;
            }
        }
        if (mode == USA_BULK_LOOP && got && memcmp(tx, rx, (size_t)got)) bad++;
    }
    uint32_t now = usa_ms();
    usa_lock();
    usa_sh.bulk_tx += (uint64_t)wrote;
    usa_sh.bulk_rx += (uint64_t)got;
    usa_sh.bulk_errors += (uint32_t)err;
    usa_sh.bulk_timeouts += (uint32_t)tmo;
    usa_sh.bulk_mismatch += (uint32_t)bad;
    usa_sh.bulk_ms = now - t0;
    if (gone) {
        usa_sh.bulk_on = false;
        usa_sh.bulk_state = USA_BULK_GONE;
    } else if (usa_sh.bulk_ms >= (uint32_t)secs * 1000 || usa_sh.bulk_timeouts >= 3 || usa_sh.bulk_errors >= 10) {
        usa_sh.bulk_on = false;
        usa_sh.bulk_state = USA_BULK_DONE;
    }
    usa_sh.bulk_gen++;
    usa_unlock();
    return true;
}

/* ---- the thread ---- */

static void io_main(void *arg)
{
    (void)arg;
    uint32_t next_list = usa_ms();
    while (!usa_sh.quit) {
        uint32_t now = usa_ms();
        if ((int32_t)(now - next_list) >= 0) {
            list_round();
            next_list = usa_ms() + LIST_MS;
        }
        detail_round();
        control_round();
        bool busy = hid_round();
        busy |= bulk_round();
        if (!busy) aos_hal_sleep_ms(30);
    }
    watch_stop();
    close_handle();
    s_cur_addr = 0;
    s_cur_key = s_read_key = 0;
    s_done = true;
}

bool usa_io_start(void)
{
    if (!s_mx) s_mx = aos_hal_mutex_create();
    if (!s_done) return true;
    memset(&usa_sh, 0, sizeof usa_sh);
    usa_sh.list_gen = 1;
    s_done = false;
    if (!aos_hal_thread_start("usb_ana", io_main, NULL, 8192, 3)) {
        s_done = true;
        return false;
    }
    return true;
}

void usa_io_stop(void)
{
    usa_sh.quit = true;
    for (int w = 0; !s_done && w < 1000; w++) aos_hal_sleep_ms(5);
    if (!s_done) aos_hal_log("usb_ana", "the thread did not stop in 5 s");
    usa_lock();
    usa_detail_t *d = usa_sh.det_new;
    usa_sh.det_new = NULL;
    for (int i = 0; i < usa_sh.nhist; i++) usa_free(usa_sh.hist[i].data);
    usa_sh.nhist = 0;
    usa_unlock();
    free_detail(d);
}

void usa_io_select(uint8_t addr, uint32_t key)
{
    usa_lock();
    usa_detail_t *d = usa_sh.det_new;
    usa_sh.det_new = NULL;
    usa_sh.want_addr = addr;
    usa_sh.want_key = key;
    usa_sh.want_reload = addr != 0;
    usa_sh.want_full = false;
    usa_sh.det_state = addr ? USA_DET_OPENING : USA_DET_NONE;
    stop_jobs_locked();
    for (int i = 0; i < usa_sh.nhist; i++) usa_free(usa_sh.hist[i].data);
    usa_sh.nhist = 0;
    usa_sh.nhlog = 0;
    usa_sh.hid_reports = usa_sh.hid_errors = 0;
    usa_sh.bulk_state = USA_BULK_IDLE;
    usa_sh.det_gen++;
    usa_sh.hist_gen++;
    usa_unlock();
    free_detail(d);
}

void usa_io_reread(void)
{
    usa_lock();
    usa_detail_t *d = usa_sh.det_new;
    usa_sh.det_new = NULL;
    usa_sh.want_reload = usa_sh.want_full = usa_sh.want_addr != 0;
    usa_sh.det_state = USA_DET_OPENING;
    stop_jobs_locked();
    usa_sh.det_gen++;
    usa_unlock();
    free_detail(d);
}

void usa_detail_free(usa_detail_t *d) { free_detail(d); }

void usa_io_control(const usa_setup_t *s)
{
    usa_lock();
    usa_sh.ctl = *s;
    usa_sh.ctl_pending = true;
    usa_unlock();
}

void usa_io_clear_history(void)
{
    usa_lock();
    for (int i = 0; i < usa_sh.nhist; i++) usa_free(usa_sh.hist[i].data);
    usa_sh.nhist = 0;
    usa_sh.hist_gen++;
    usa_unlock();
}

void usa_io_hid(const usa_hidreq_t *r)
{
    usa_lock();
    if (r) {
        usa_sh.hreq = *r;
        usa_sh.hid_on = true;
        usa_sh.hid_restart = true;
        usa_sh.nhlog = 0;
        usa_sh.hid_reports = usa_sh.hid_errors = usa_sh.hid_dropped = 0;
        usa_sh.hid_t0 = usa_ms();
    } else {
        usa_sh.hid_on = false;
        usa_sh.hid_state = USA_HID_OFF;
    }
    usa_sh.hid_gen++;
    usa_unlock();
}

void usa_io_bulk(bool on, int mode, int size, int secs, uint8_t intf, uint8_t alt, uint8_t out, uint8_t in)
{
    usa_lock();
    if (on) {
        usa_sh.bulk_mode = mode;
        usa_sh.bulk_size = size;
        usa_sh.bulk_secs = secs;
        usa_sh.bulk_intf = intf;
        usa_sh.bulk_alt = alt;
        usa_sh.bulk_out = out;
        usa_sh.bulk_in = in;
        usa_sh.bulk_state = USA_BULK_IDLE;
        usa_sh.bulk_on = true;
    } else {
        if (usa_sh.bulk_state == USA_BULK_RUNNING) usa_sh.bulk_state = USA_BULK_STOPPED;
        usa_sh.bulk_on = false;
    }
    usa_sh.bulk_gen++;
    usa_unlock();
}
