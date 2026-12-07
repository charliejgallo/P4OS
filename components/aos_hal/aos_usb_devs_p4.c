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
 *
 * The hubs are listed too (since 2026-12-07): the library does not announce
 * them to its clients, so devs_task looks for them in its address list once
 * a second and holds them open like the rest. What a hub is (its ports, its
 * supply) and whether a port it had refused still has something plugged in
 * are asked by devs_task as well, one control request at a time and without
 * waiting (the "questions" below): their answers come through this client's
 * own events, which only that task handles.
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
    /* a hub's: its downstream ports (0 not known yet) and its supply (1 its
     * own, 0 the bus, -1 not known), asked by devs_task */
    uint8_t ports;
    int8_t power;
    bool ports_asked;
    TickType_t power_next;
} entry_t;

static struct {
    usb_host_client_handle_t client;
    volatile bool stop, done;
    SemaphoreHandle_t mx;
    entry_t e[DEV_MAX];
} D;

/* Devices a hub has and the host refused (components/usb/hub.c: a low- or
 * full-speed one behind a high-speed hub, which needs a transaction
 * translator). Kept while the hub's port says something is plugged in
 * (GET_STATUS of the port, asked once a second). The refusal itself
 * disables the port, which the library reports as a disconnection at once,
 * so that event cannot tell when the device is really unplugged. */
#define REF_MAX 4
static aos_usb_refused_t s_ref[REF_MAX];
static bool s_ref_used[REF_MAX];

/* devs_task's one question in flight, to a hub it holds open */
enum { Q_PORT = 1, Q_HUB_STATUS, Q_HUB_DESC };
static struct {
    usb_transfer_t *t;
    usb_device_handle_t hdl;    /* the hub asked */
    uint8_t addr, kind;
    int idx;                    /* Q_PORT: the refused entry */
    volatile int state;         /* 0 idle, 1 asked, 2 answered */
    bool ok, close_after;       /* close_after: the hub went while asked */
    int len;
    uint8_t data[16];
    TickType_t next, ref_next, poll_next;
} Q;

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

static entry_t *by_addr(uint8_t addr)
{
    for (int i = 0; i < DEV_MAX; i++) if (D.e[i].hdl && D.e[i].d.addr == addr) return &D.e[i];
    return NULL;
}

static void dev_new(uint8_t addr)
{
    if (by_addr(addr)) return;                  /* a hub found by the poll, and then announced */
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
    /* a hub: what its configuration says of its supply until it is asked
     * (bus-powered, self-powered, or either: then not known) */
    int8_t power = -1;
    if (d.cls == 0x09) {
        snprintf(d.uses, sizeof d.uses, "hub");
        const usb_config_desc_t *hc;
        if (usb_host_get_active_config_descriptor(dev, &hc) == ESP_OK && hc)
            power = !(hc->bmAttributes & 0x40) ? 0 : !hc->bMaxPower ? 1 : -1;
    }
    xSemaphoreTake(D.mx, portMAX_DELAY);
    memset(e, 0, sizeof *e);
    e->hdl = dev;
    e->d = d;
    e->power = power;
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
        uint8_t addr = e->d.addr;
        xSemaphoreTake(D.mx, portMAX_DELAY);
        memset(e, 0, sizeof *e);
        /* a hub gone: what it had refused goes with it */
        for (int i = 0; i < REF_MAX; i++)
            if (s_ref_used[i] && s_ref[i].hub_addr == addr) s_ref_used[i] = false;
        xSemaphoreGive(D.mx);
        /* a question to it still out: closed once it is answered */
        if (Q.state == 1 && Q.hdl == h) Q.close_after = true;
        else usb_host_device_close(D.client, h);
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

static void ref_drop(int i)
{
    xSemaphoreTake(D.mx, portMAX_DELAY);
    s_ref_used[i] = false;
    xSemaphoreGive(D.mx);
}

static void q_done(usb_transfer_t *t)
{
    Q.ok = t->status == USB_TRANSFER_STATUS_COMPLETED;
    Q.len = t->actual_num_bytes > 8 ? t->actual_num_bytes - 8 : 0;
    if (Q.len > (int)sizeof Q.data) Q.len = sizeof Q.data;
    memcpy(Q.data, t->data_buffer + 8, Q.len);
    Q.state = 2;
}

/* an answer: what it says goes where it belongs */
static void q_answer(void)
{
    xSemaphoreTake(D.mx, portMAX_DELAY);
    entry_t *e = by_addr(Q.addr);
    if (Q.kind == Q_PORT) {
        /* wPortStatus bit 0: something is plugged in. Unplugged, or a hub
         * that would not say: the refusal goes */
        if (!(Q.ok && Q.len >= 4 && (Q.data[0] & 1)) && s_ref_used[Q.idx] && s_ref[Q.idx].hub_addr == Q.addr)
            s_ref_used[Q.idx] = false;
    } else if (e && e->hdl == Q.hdl && Q.kind == Q_HUB_DESC) {
        e->ports_asked = true;
        if (Q.ok && Q.len >= 3) e->ports = Q.data[2];       /* bNbrPorts */
    } else if (e && e->hdl == Q.hdl && Q.kind == Q_HUB_STATUS) {
        /* GET_STATUS bit 0: running on its own supply now; asked again in a
         * while, as a supply can be plugged in later */
        if (Q.ok && Q.len >= 2) e->power = Q.data[0] & 1;
        e->power_next = xTaskGetTickCount() + pdMS_TO_TICKS(5000);
    }
    xSemaphoreGive(D.mx);
}

static bool q_ask(usb_device_handle_t hdl, uint8_t addr, uint8_t kind, int idx, uint8_t type, uint8_t req,
                  uint16_t value, uint16_t index, uint8_t len)
{
    /* the host's transfer buffers are DMA-capable, placed by the library */
    if (!Q.t && usb_host_transfer_alloc(8 + sizeof Q.data, 0, &Q.t) != ESP_OK) return false;
    uint8_t *b = Q.t->data_buffer;
    b[0] = type; b[1] = req; b[2] = value & 0xFF; b[3] = value >> 8;
    b[4] = index & 0xFF; b[5] = index >> 8; b[6] = len; b[7] = 0;
    Q.t->num_bytes = 8 + len;
    Q.t->device_handle = hdl;
    Q.t->bEndpointAddress = 0;
    Q.t->callback = q_done;
    Q.t->context = NULL;
    Q.hdl = hdl;
    Q.addr = addr;
    Q.kind = kind;
    Q.idx = idx;
    Q.close_after = false;
    Q.state = 1;
    if (usb_host_transfer_submit_control(D.client, Q.t) == ESP_OK) return true;
    Q.state = 0;
    return false;
}

static bool addr_present(uint8_t addr)
{
    uint8_t list[24];
    int n = 0;
    if (usb_host_device_addr_list_fill(sizeof list, list, &n) != ESP_OK) return true;   /* not known: kept */
    for (int i = 0; i < n; i++) if (list[i] == addr) return true;
    return false;
}

/* the hubs the library did not announce, found in its address list */
static void hub_poll(void)
{
    uint8_t list[24];
    int n = 0;
    if (usb_host_device_addr_list_fill(sizeof list, list, &n) != ESP_OK) return;
    for (int i = 0; i < n; i++) {
        xSemaphoreTake(D.mx, portMAX_DELAY);
        bool known = by_addr(list[i]) != NULL;
        xSemaphoreGive(D.mx);
        if (known) continue;
        usb_device_handle_t h;
        if (usb_host_device_open(D.client, list[i], &h) != ESP_OK) continue;
        const usb_device_desc_t *dd;
        bool hub = usb_host_get_device_descriptor(h, &dd) == ESP_OK && dd && dd->bDeviceClass == 0x09;
        usb_host_device_close(D.client, h);
        if (hub) dev_new(list[i]);
    }
}

/* devs_task, between its events: an answer handled, the next question asked */
static void q_step(void)
{
    if (Q.state == 2) {
        q_answer();
        if (Q.close_after) usb_host_device_close(D.client, Q.hdl);
        Q.state = 0;
    }
    TickType_t now = xTaskGetTickCount();
    if ((int32_t)(now - Q.poll_next) >= 0) {
        Q.poll_next = now + pdMS_TO_TICKS(1000);
        hub_poll();
    }
    if (Q.state || (int32_t)(now - Q.next) < 0) return;
    Q.next = now + pdMS_TO_TICKS(100);
    /* a hub's ports once, its supply every 5 s */
    usb_device_handle_t hdl = NULL;
    uint8_t addr = 0, kind = 0;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    for (int i = 0; i < DEV_MAX && !kind; i++) {
        entry_t *e = &D.e[i];
        if (!e->hdl || e->d.cls != 0x09) continue;
        if (!e->ports_asked) kind = Q_HUB_DESC;
        else if ((int32_t)(now - e->power_next) >= 0) kind = Q_HUB_STATUS;
        hdl = e->hdl;
        addr = e->d.addr;
    }
    xSemaphoreGive(D.mx);
    if (kind == Q_HUB_DESC && q_ask(hdl, addr, kind, 0, 0xA0, 0x06, 0x2900, 0, 9)) return;     /* the hub descriptor */
    if (kind == Q_HUB_STATUS && q_ask(hdl, addr, kind, 0, 0x80, 0x00, 0, 0, 2)) return;        /* GET_STATUS */
    /* the refused ones, each port asked about once a second */
    if ((int32_t)(now - Q.ref_next) < 0) return;
    int idx = -1, nref = 0;
    uint8_t port = 0;
    xSemaphoreTake(D.mx, portMAX_DELAY);
    for (int k = 1; k <= REF_MAX; k++) {
        int j = (Q.idx + k) % REF_MAX;
        if (!s_ref_used[j]) continue;
        nref++;
        if (idx < 0) idx = j;
    }
    entry_t *hub = NULL;
    if (idx >= 0) {
        addr = s_ref[idx].hub_addr;
        port = s_ref[idx].hub_port;
        hub = by_addr(addr);
        hdl = hub ? hub->hdl : NULL;
    }
    xSemaphoreGive(D.mx);
    /* each one about once a second */
    Q.ref_next = now + pdMS_TO_TICKS(1000 / (nref ? nref : 1));
    if (idx < 0) return;
    Q.idx = idx;
    if (!hdl) {
        /* its hub is not listed yet (the poll finds it), or gone */
        if (!addr_present(addr)) ref_drop(idx);
        return;
    }
    q_ask(hdl, addr, Q_PORT, idx, 0xA3, 0x00, 0, port, 4);                                    /* GET_STATUS of the port */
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
        usb_host_client_handle_events(D.client, pdMS_TO_TICKS(100));
        q_step();
    }
    /* a question still out: its answer first */
    for (int i = 0; i < 25 && Q.state == 1; i++) usb_host_client_handle_events(D.client, pdMS_TO_TICKS(20));
    if (Q.state == 2 && Q.close_after) usb_host_device_close(D.client, Q.hdl);
    if (Q.t && Q.state != 1) {
        usb_host_transfer_free(Q.t);
        Q.t = NULL;
    }
    Q.state = 0;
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

bool aos_hal_usb_device_detail(uint8_t addr, aos_usb_dev_detail_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof *out);
    out->hub_power = -1;
    if (!D.mx || !D.client) return false;
    uint8_t hub_attr = 0, hub_mp = 0;
    out->power = -1;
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
    if (e->d.cls == 0x09) {
        out->ports = e->ports;                  /* a hub itself: what devs_task asked it */
        out->power = e->power;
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
                out->hub_power = !(hub_attr & 0x40) ? 0 : !hub_mp ? 1 : -1;
            }
            /* what devs_task asked it, once it has found it */
            entry_t *h = by_addr(hi.dev_addr);
            if (h) {
                out->hub_ports = h->ports;
                if (h->power >= 0) out->hub_power = h->power;
            }
        }
    }
    xSemaphoreGive(D.mx);
    return true;
}
