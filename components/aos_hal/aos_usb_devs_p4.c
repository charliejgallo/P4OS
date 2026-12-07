/*
 * P4OS - every device on the USB host, known or not (aos_hal_usb_devices,
 * docs/USB.md).
 *
 * A client of ESP-IDF's USB Host Library that opens every new device, keeps
 * what it is - vendor and product (IDs and names), class, speed, the root
 * port and the hub port it hangs from - and holds it open until it goes, so
 * the library tells this client when it does. The drivers (the pendrives in
 * aos_usb_p4.c, HID in aos_usb_hid_p4.c, MIDI, serial, the camera) say what
 * the board does with each one (aos_p4_usb_dev_use), so Settings and the
 * portal can show a device nothing takes, too: what to write a driver for.
 */
#include "aos_hal.h"

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "usb/usb_host.h"

static const char *TAG = "usb";
#define DEV_MAX 12

typedef struct {
    usb_device_handle_t hdl;
    aos_usb_dev_t d;
} entry_t;

static struct {
    usb_host_client_handle_t client;
    volatile bool stop, done;
    SemaphoreHandle_t mx;
    entry_t e[DEV_MAX];
} D;

/* Devices a hub has and the host refused (components/usb/hub.c: a low- or
 * full-speed one behind a high-speed hub, which needs a transaction
 * translator). Kept while the hub's port says something is plugged in:
 * devs_task asks the hub once a second, without waiting (GET_STATUS of the
 * port, its answer handled in this client's callback). The refusal itself
 * disables the port, which the library reports as a disconnection at once,
 * so that event cannot tell when the device is really unplugged. */
#define REF_MAX 4
static aos_usb_refused_t s_ref[REF_MAX];
static bool s_ref_used[REF_MAX];
static struct {
    usb_transfer_t *t;
    usb_device_handle_t hub;
    int idx;                    /* the entry asked about */
    volatile int state;         /* 0 idle, 1 asked, 2 answered */
    bool ok, conn;
    TickType_t next;
} RC;

static void wide_to_str(const usb_str_desc_t *d, char *out, size_t n)
{
    size_t i = 0;
    if (d)
        for (int k = 0; k < (d->bLength - 2) / 2 && i + 1 < n; k++) {
            uint16_t w = d->wData[k];
            if (!w) break;              /* Espressif's own strings end in a NUL */
            out[i++] = w >= 32 && w < 127 ? (char)w : '?';
        }
    out[i] = 0;
    /* some pad their names with spaces (" USB gamepad           ") */
    while (i && out[i - 1] == ' ') out[--i] = 0;
    size_t lead = 0;
    while (out[lead] == ' ') lead++;
    if (lead) memmove(out, out + lead, i - lead + 1);
}

/* the root port a device hangs from, up its parents (P4OS's host library
 * numbers a root port as the parent's port when there is no parent,
 * components/usb/P4OS.md) */
static uint8_t root_of(const usb_device_info_t *di)
{
    usb_device_info_t pi = *di;
    for (int up = 0; up < 6 && pi.parent.dev_hdl; up++)
        if (usb_host_device_info(pi.parent.dev_hdl, &pi) != ESP_OK) break;
    return !pi.parent.dev_hdl && pi.parent.port_num ? AOS_HAL_USB_HOST_HEADER : AOS_HAL_USB_HOST_OTG;
}

static entry_t *by_hdl(usb_device_handle_t h)
{
    for (int i = 0; i < DEV_MAX; i++) if (D.e[i].hdl == h) return &D.e[i];
    return NULL;
}

static void dev_new(uint8_t addr)
{
    usb_device_handle_t dev;
    if (usb_host_device_open(D.client, addr, &dev) != ESP_OK) return;
    entry_t *e = by_hdl(NULL);
    if (!e) {
        ESP_LOGW(TAG, "devices: more than %d, %u not listed", DEV_MAX, addr);
        usb_host_device_close(D.client, dev);
        return;
    }
    aos_usb_dev_t d = { .addr = addr };
    const usb_device_desc_t *dd;
    if (usb_host_get_device_descriptor(dev, &dd) == ESP_OK) {
        d.vid = dd->idVendor;
        d.pid = dd->idProduct;
        d.cls = dd->bDeviceClass;
    }
    /* a class per interface: the device's is 0 (or 0xEF, "miscellaneous")
     * on composite devices; the first interface's then */
    const usb_config_desc_t *cfg;
    if ((d.cls == 0 || d.cls == 0xEF) && usb_host_get_active_config_descriptor(dev, &cfg) == ESP_OK) {
        int off = 0;
        const usb_standard_desc_t *s = (const usb_standard_desc_t *)cfg;
        while ((s = usb_parse_next_descriptor(s, cfg->wTotalLength, &off)))
            if (s->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
                const usb_intf_desc_t *it = (const usb_intf_desc_t *)s;
                /* audio control comes before streaming and MIDI: the MIDI one wins */
                if (!d.cls || (d.cls == 0x01 && it->bInterfaceClass == 0x01 && it->bInterfaceSubClass == 3)) {
                    d.cls = it->bInterfaceClass;
                    d.sub = it->bInterfaceSubClass;
                }
                if (d.cls && d.cls != 0x01) break;
            }
    }
    usb_device_info_t di;
    if (usb_host_device_info(dev, &di) == ESP_OK) {
        d.speed = di.speed == USB_SPEED_HIGH ? 2 : di.speed == USB_SPEED_FULL ? 1 : 0;
        wide_to_str(di.str_desc_manufacturer, d.vendor, sizeof d.vendor);
        wide_to_str(di.str_desc_product, d.product, sizeof d.product);
        /* the root port: P4OS's host library numbers it as the parent's
         * port when there is no parent (components/usb/P4OS.md) */
        /* behind hubs: up the parents to the root port (the hubs
         * themselves are not announced to clients, so not listed) */
        d.port = root_of(&di);
        if (di.parent.dev_hdl) {
            d.hub_port = di.parent.port_num;
            /* a device the same hub port had refused is not refused now */
            usb_device_info_t hi;
            if (usb_host_device_info(di.parent.dev_hdl, &hi) == ESP_OK) {
                xSemaphoreTake(D.mx, portMAX_DELAY);
                for (int i = 0; i < REF_MAX; i++)
                    if (s_ref_used[i] && s_ref[i].hub_addr == hi.dev_addr && s_ref[i].hub_port == d.hub_port)
                        s_ref_used[i] = false;
                xSemaphoreGive(D.mx);
            }
        }
    }
    if (d.cls == 0x09) snprintf(d.uses, sizeof d.uses, "hub");
    xSemaphoreTake(D.mx, portMAX_DELAY);
    e->hdl = dev;
    e->d = d;
    xSemaphoreGive(D.mx);
    ESP_LOGI(TAG, "device %u: %04x:%04x \"%s%s%s\", class %02x, %s speed, on %s%s", addr, d.vid, d.pid, d.vendor,
             d.vendor[0] && d.product[0] ? " " : "", d.product, d.cls, d.speed == 2 ? "high" : d.speed == 1 ? "full" : "low",
             d.port == AOS_HAL_USB_HOST_HEADER ? "21/23" : "25/27", d.hub_port ? ", behind a hub" : "");
}

static void client_event(const usb_host_client_event_msg_t *msg, void *arg)
{
    (void)arg;
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
        dev_new(msg->new_dev.address);
    } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
        entry_t *e = by_hdl(msg->dev_gone.dev_hdl);
        if (!e) return;
        ESP_LOGI(TAG, "device %u gone", e->d.addr);
        /* out of the list first: aos_hal_usb_descriptors reads the device
         * under the mutex, so it never reads one being closed */
        usb_device_handle_t h = e->hdl;
        xSemaphoreTake(D.mx, portMAX_DELAY);
        memset(e, 0, sizeof *e);
        xSemaphoreGive(D.mx);
        usb_host_device_close(D.client, h);
    }
}

/* ---- the refused ones, asked after ------------------------------------------------ */

void aos_p4_usb_hub_refused(usb_device_handle_t hub, uint8_t port, usb_speed_t speed)
{
    usb_device_info_t hi;
    if (!D.mx || usb_host_device_info(hub, &hi) != ESP_OK) return;
    aos_usb_refused_t r = {
        .port = root_of(&hi), .hub_addr = hi.dev_addr, .hub_port = port,
        .speed = speed == USB_SPEED_HIGH ? 2 : speed == USB_SPEED_FULL ? 1 : 0,
        .reason = AOS_USB_REFUSED_TT, .since_ms = (uint32_t)aos_hal_uptime_ms(),
    };
    xSemaphoreTake(D.mx, portMAX_DELAY);
    int k = -1;
    for (int i = 0; i < REF_MAX && k < 0; i++)
        if (s_ref_used[i] && s_ref[i].hub_addr == r.hub_addr && s_ref[i].hub_port == r.hub_port) k = i;
    for (int i = 0; i < REF_MAX && k < 0; i++) if (!s_ref_used[i]) k = i;
    if (k < 0) k = 0;                           /* full: the first goes */
    if (s_ref_used[k] && s_ref[k].hub_addr == r.hub_addr && s_ref[k].hub_port == r.hub_port)
        r.since_ms = s_ref[k].since_ms;         /* the same one again */
    s_ref[k] = r;
    s_ref_used[k] = true;
    xSemaphoreGive(D.mx);
    ESP_LOGW(TAG, "a %s-speed device on port %u of the hub at %u, on %s: refused, it needs a transaction translator",
             r.speed == 1 ? "full" : "low", port, hi.dev_addr, r.port == AOS_HAL_USB_HOST_HEADER ? "21/23" : "25/27");
}

static void ref_done(usb_transfer_t *t)
{
    RC.ok = t->status == USB_TRANSFER_STATUS_COMPLETED && t->actual_num_bytes >= 8 + 4;
    RC.conn = RC.ok && (t->data_buffer[8] & 1);     /* wPortStatus bit 0: a device is connected */
    RC.state = 2;
}

static void ref_drop(int i)
{
    xSemaphoreTake(D.mx, portMAX_DELAY);
    s_ref_used[i] = false;
    xSemaphoreGive(D.mx);
}

/* devs_task, between its events: one hub port asked about at a time */
static void ref_check(void)
{
    if (RC.state == 2) {
        usb_host_device_close(D.client, RC.hub);
        RC.hub = NULL;
        if (!RC.conn) ref_drop(RC.idx);         /* unplugged, or the hub would not say */
        RC.state = 0;
    }
    if (RC.state || (int32_t)(xTaskGetTickCount() - RC.next) < 0) return;
    RC.next = xTaskGetTickCount() + pdMS_TO_TICKS(1000);
    int i = -1;
    uint8_t addr = 0, port = 0;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    for (int k = 1; k <= REF_MAX && i < 0; k++) {
        int j = (RC.idx + k) % REF_MAX;
        if (s_ref_used[j]) i = j;
    }
    if (i >= 0) {
        addr = s_ref[i].hub_addr;
        port = s_ref[i].hub_port;
    }
    xSemaphoreGive(D.mx);
    if (i < 0) return;
    RC.idx = i;
    if (usb_host_device_open(D.client, addr, &RC.hub) != ESP_OK) {
        RC.hub = NULL;
        ref_drop(i);                            /* the hub is gone */
        return;
    }
    /* the host's transfer buffers are DMA-capable, placed by the library */
    if (!RC.t && usb_host_transfer_alloc(8 + 4, 0, &RC.t) != ESP_OK) {
        usb_host_device_close(D.client, RC.hub);
        RC.hub = NULL;
        return;
    }
    uint8_t *b = RC.t->data_buffer;
    b[0] = 0xA3; b[1] = 0x00; b[2] = 0; b[3] = 0;       /* GET_STATUS of a hub's port */
    b[4] = port; b[5] = 0; b[6] = 4; b[7] = 0;
    RC.t->num_bytes = 8 + 4;
    RC.t->device_handle = RC.hub;
    RC.t->bEndpointAddress = 0;
    RC.t->callback = ref_done;
    RC.t->context = NULL;
    RC.state = 1;
    if (usb_host_transfer_submit_control(D.client, RC.t) != ESP_OK) {
        RC.state = 0;
        usb_host_device_close(D.client, RC.hub);
        RC.hub = NULL;
    }
}

int aos_hal_usb_refused(aos_usb_refused_t *out, int max)
{
    if (!D.mx || !D.client || !out) return 0;
    int n = 0;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    for (int i = 0; i < REF_MAX && n < max; i++) if (s_ref_used[i]) out[n++] = s_ref[i];
    xSemaphoreGive(D.mx);
    return n;
}

static void devs_task(void *arg)
{
    (void)arg;
    while (!D.stop) {
        usb_host_client_handle_events(D.client, pdMS_TO_TICKS(200));
        ref_check();
    }
    /* a question still out: its answer first, then the hub let go */
    for (int i = 0; i < 25 && RC.state == 1; i++) usb_host_client_handle_events(D.client, pdMS_TO_TICKS(20));
    if (RC.hub && RC.state != 1) usb_host_device_close(D.client, RC.hub);
    if (RC.t && RC.state != 1) {
        usb_host_transfer_free(RC.t);
        RC.t = NULL;
    }
    RC.hub = NULL;
    RC.state = 0;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    memset(s_ref_used, 0, sizeof s_ref_used);
    xSemaphoreGive(D.mx);
    for (int i = 0; i < DEV_MAX; i++)
        if (D.e[i].hdl) usb_host_device_close(D.client, D.e[i].hdl);
    xSemaphoreTake(D.mx, portMAX_DELAY);
    memset(D.e, 0, sizeof D.e);
    xSemaphoreGive(D.mx);
    usb_host_client_deregister(D.client);
    D.client = NULL;
    D.done = true;
    vTaskDelete(NULL);
}

/* aos_usb_p4.c: first of the clients, so it sees every device first */
bool aos_p4_usb_devs_start(void)
{
    if (!D.mx) D.mx = xSemaphoreCreateMutex();
    D.stop = D.done = false;
    memset(D.e, 0, sizeof D.e);
    const usb_host_client_config_t cc = { .is_synchronous = false, .max_num_event_msg = 8,
                                          .async = { .client_event_callback = client_event } };
    if (usb_host_client_register(&cc, &D.client) != ESP_OK) return false;
    if (xTaskCreatePinnedToCore(devs_task, "usb_devs", 3072, NULL, 4, NULL, 0) != pdPASS) {
        usb_host_client_deregister(D.client);
        D.client = NULL;
        return false;
    }
    return true;
}

void aos_p4_usb_devs_stop(void)
{
    if (!D.client) return;
    D.stop = true;
    for (int i = 0; i < 100 && !D.done; i++) {
        usb_host_client_unblock(D.client);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* A driver says what it does with a device: "disco /usb", "keyboard"... */
void aos_p4_usb_dev_use(uint8_t addr, const char *what)
{
    if (!D.mx || !what) return;
    /* the registry may hear of the device after the driver: a moment */
    for (int t = 0; t < 10; t++) {
        xSemaphoreTake(D.mx, portMAX_DELAY);
        for (int i = 0; i < DEV_MAX; i++)
            if (D.e[i].hdl && D.e[i].d.addr == addr) {
                char *u = D.e[i].d.uses;
                size_t n = strlen(u);
                if (!strstr(u, what)) snprintf(u + n, sizeof D.e[i].d.uses - n, "%s%s", n ? ", " : "", what);
                xSemaphoreGive(D.mx);
                return;
            }
        xSemaphoreGive(D.mx);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/* ...and that it stopped: an app's raw access closed (aos_usb_raw_p4.c).
 * Its mark stayed for good, and the analyser opening a keyboard left "anal"
 * cut at the end of the 40 bytes (2026-12-02). */
void aos_p4_usb_dev_unuse(uint8_t addr, const char *what)
{
    if (!D.mx || !what || !*what) return;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    for (int i = 0; i < DEV_MAX; i++) {
        if (!D.e[i].hdl || D.e[i].d.addr != addr) continue;
        char *u = D.e[i].d.uses;
        char *at = strstr(u, what);
        size_t n = strlen(what);
        if (at && (at[n] == 0 || at[n] == ',')) {
            char *end = at + n;
            if (*end == ',') end += 2;                  /* ", " after it */
            else if (at > u) at -= 2;                   /* the last: the ", " before it */
            memmove(at, end, strlen(end) + 1);
        }
    }
    xSemaphoreGive(D.mx);
}

int aos_hal_usb_devices(aos_usb_dev_t *out, int max)
{
    if (!D.mx || !D.client) return 0;
    int n = 0;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    for (int i = 0; i < DEV_MAX && n < max; i++) if (D.e[i].hdl) out[n++] = D.e[i].d;
    xSemaphoreGive(D.mx);
    return n;
}

/* ---- what the host read from a device, without asking it ---------------------------- */

static entry_t *by_addr(uint8_t addr)
{
    for (int i = 0; i < DEV_MAX; i++) if (D.e[i].hdl && D.e[i].d.addr == addr) return &D.e[i];
    return NULL;
}

int aos_hal_usb_descriptors(uint8_t addr, void *out, int max)
{
    if (!D.mx || !D.client || !out || max <= 0) return 0;
    int n = 0;
    uint8_t *o = out;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    entry_t *e = by_addr(addr);
    const usb_device_desc_t *dd = NULL;
    const usb_config_desc_t *cfg = NULL;
    if (e && usb_host_get_device_descriptor(e->hdl, &dd) == ESP_OK && dd) {
        n = max < (int)sizeof *dd ? max : (int)sizeof *dd;
        memcpy(o, dd, n);
        if (n == (int)sizeof *dd && usb_host_get_active_config_descriptor(e->hdl, &cfg) == ESP_OK && cfg) {
            int k = cfg->wTotalLength < max - n ? cfg->wTotalLength : max - n;
            memcpy(o + n, cfg, k);
            n += k;
        }
    }
    xSemaphoreGive(D.mx);
    return n;
}

/* A control request IN to a device this client opens for it, waited for:
 * the answer comes through devs_task's usb_host_client_handle_events, so
 * this never runs on that task (an app's thread calls it). Answers the
 * bytes read, or -1. */
static void sync_done(usb_transfer_t *t) { xSemaphoreGive((SemaphoreHandle_t)t->context); }

static int control_in(usb_device_handle_t dev, uint8_t type, uint8_t req, uint16_t value, void *data, int len)
{
    /* the host's transfer buffers must be DMA-capable: the library places them */
    usb_transfer_t *t;
    if (usb_host_transfer_alloc(8 + 64, 0, &t) != ESP_OK) return -1;
    SemaphoreHandle_t done = xSemaphoreCreateBinary();
    if (!done) { usb_host_transfer_free(t); return -1; }
    if (len > 64) len = 64;
    uint8_t *b = t->data_buffer;
    b[0] = type; b[1] = req; b[2] = value & 0xFF; b[3] = value >> 8;
    b[4] = 0; b[5] = 0; b[6] = (uint8_t)len; b[7] = 0;
    t->num_bytes = 8 + len;
    t->device_handle = dev;
    t->bEndpointAddress = 0;
    t->callback = sync_done;
    t->context = done;
    int got = -1;
    if (usb_host_transfer_submit_control(D.client, t) != ESP_OK) {
        vSemaphoreDelete(done);
        usb_host_transfer_free(t);
        return -1;
    }
    if (xSemaphoreTake(done, pdMS_TO_TICKS(1000)) != pdTRUE) {
        /* still in flight: neither can be freed under it. A hub answers
         * these at once; one that does not costs this little. */
        ESP_LOGW(TAG, "a hub did not answer a control request");
        return -1;
    }
    if (t->status == USB_TRANSFER_STATUS_COMPLETED && t->actual_num_bytes >= 8) {
        got = t->actual_num_bytes - 8;
        memcpy(data, b + 8, got);
    }
    vSemaphoreDelete(done);
    usb_host_transfer_free(t);
    return got;
}

bool aos_hal_usb_device_detail(uint8_t addr, aos_usb_dev_detail_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof *out);
    out->hub_power = -1;
    if (!D.mx || !D.client) return false;
    uint8_t hub_attr = 0, hub_mp = 0;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    entry_t *e = by_addr(addr);
    if (!e) {
        xSemaphoreGive(D.mx);
        return false;
    }
    const usb_config_desc_t *cfg;
    if (usb_host_get_active_config_descriptor(e->hdl, &cfg) == ESP_OK && cfg) {
        out->self_powered = cfg->bmAttributes & 0x40;
        out->max_power_ma = (uint16_t)(cfg->bMaxPower * 2);
    }
    usb_device_info_t di;
    if (usb_host_device_info(e->hdl, &di) == ESP_OK) {
        wide_to_str(di.str_desc_serial_num, out->serial, sizeof out->serial);
        /* the hub it hangs from: alive while its child is listed */
        usb_device_handle_t hub = di.parent.dev_hdl;
        usb_device_info_t hi;
        if (hub && usb_host_device_info(hub, &hi) == ESP_OK) {
            out->hub_addr = hi.dev_addr;
            wide_to_str(hi.str_desc_product, out->hub_product, sizeof out->hub_product);
            const usb_device_desc_t *hd;
            if (usb_host_get_device_descriptor(hub, &hd) == ESP_OK && hd) {
                out->hub_vid = hd->idVendor;
                out->hub_pid = hd->idProduct;
            }
            const usb_config_desc_t *hc;
            if (usb_host_get_active_config_descriptor(hub, &hc) == ESP_OK && hc) {
                hub_attr = hc->bmAttributes;
                hub_mp = hc->bMaxPower;
            }
        }
    }
    xSemaphoreGive(D.mx);
    if (!out->hub_addr) return true;
    /* what its configuration says: bus-powered, self-powered, or either */
    if (!(hub_attr & 0x40)) out->hub_power = 0;
    else if (!hub_mp) out->hub_power = 1;
    /* and what it says now: GET_STATUS's bit 0 is its own supply in use;
     * the hub's descriptor has its ports */
    usb_device_handle_t hh;
    if (usb_host_device_open(D.client, out->hub_addr, &hh) == ESP_OK) {
        uint8_t b[16];
        if (control_in(hh, 0x80, 0x00, 0, b, 2) == 2) out->hub_power = b[0] & 1;
        if (control_in(hh, 0xA0, 0x06, 0x2900, b, 9) >= 3) out->hub_ports = b[2];
        usb_host_device_close(D.client, hh);
    }
    return true;
}
