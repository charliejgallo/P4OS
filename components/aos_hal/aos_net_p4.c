/*
 * P4OS HAL - the network, through the ESP32-C6.
 *
 * The P4 has no radio: esp_wifi_remote turns the ordinary esp_wifi_* calls
 * into RPCs to the C6 over SDIO (esp_hosted 3.x since P4OS 0.7, 1.4 before;
 * docs/C6.md). From here on it is a plain station:
 *
 *   - the network is kept in NVS (wf_ssid / wf_pass) and the switch in
 *     "net_on", so Settings and the Control Centre survive a restart;
 *   - a lost connection is retried with growing pauses (1 s ... 60 s) and
 *     never given up: this is a bench device on a wall plug, not a watch;
 *   - with an address it starts SNTP (the board has no RTC with a cell) and
 *     answers as <device name>.local;
 *   - the radio comes up in a task of its own after boot: the C6's firmware
 *     handshake takes a moment and the screen must not wait for it.
 *
 * And an access point of its own (P4OS-XXXX), for when there is no network
 * to join: away from home, the phone joins the board and opens the portal at
 * 192.168.4.1. See "The access point" below.
 *
 * Not here yet: Bluetooth, ESP-NOW (esp_hosted does not carry it, 3.0.9 neither:
 * HARDWARE.md test 10).
 */
#include "aos_hal.h"
#include "aos_mdns_nsec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/idf_additions.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "lwip/def.h"
#include "lwip/ip.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_hosted.h"
#include "eh_host_mcu_transport_init_event.h"
#include "esp_hosted_ota.h"
#include "esp_app_format.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "mdns.h"

static const char *TAG = "net";

#define EV_INITED   BIT0
#define EV_GOT_IP   BIT1

static EventGroupHandle_t s_ev;
static esp_netif_t *s_sta;
static esp_timer_handle_t s_retry;
static volatile aos_net_state_t s_state = AOS_NET_OFF;
static volatile bool s_inited, s_want;
static uint32_t s_failures;
static uint8_t s_reason;
static uint32_t s_next_s;
static char s_ip[16];
static char s_ssid[33];
static bool s_mdns, s_sntp;
static volatile bool s_ap_on;           /* the access point is up (see below) */
static char s_c6_fw[24];                /* the C6's esp_hosted firmware, asked once at boot */
static volatile int s_ap_clients;       /* phones on it, counted from its events */

/* ---- credentials ---- */

static bool creds_get(char *ssid, size_t sn, char *pass, size_t pn)
{
    if (!aos_hal_pref_get_str("wf_ssid", ssid, sn) || !ssid[0]) return false;
    if (!aos_hal_pref_get_str("wf_pass", pass, pn)) pass[0] = 0;
    return true;
}

bool aos_hal_net_has_credentials(void)
{
    char s[33], p[65];
    return creds_get(s, sizeof s, p, sizeof p);
}

bool aos_hal_net_enabled(void)
{
    int32_t on = 1;
    aos_hal_pref_get_i32("net_on", &on);
    return on != 0;
}

/* ---- connecting ---- */

static void connect_now(void)
{
    char ssid[33], pass[65];
    if (!s_inited || !s_want || !creds_get(ssid, sizeof ssid, pass, sizeof pass)) return;
    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, ssid, sizeof wc.sta.ssid);
    strlcpy((char *)wc.sta.password, pass, sizeof wc.sta.password);
    wc.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    snprintf(s_ssid, sizeof s_ssid, "%s", ssid);
    s_state = AOS_NET_CONNECTING;
    esp_err_t e = esp_wifi_connect();
    if (e != ESP_OK) ESP_LOGW(TAG, "connect: %s", esp_err_to_name(e));
}

static void retry_cb(void *arg) { connect_now(); }

/* ---- borrowing the radio to scan ----
 * The IDF refuses to scan while the station is connecting
 * (ESP_ERR_WIFI_STATE), and away from home the station is always
 * connecting: the saved network is out of reach and it retries for ever.
 * At a convention (2026-10-09) the Network app found nothing at all, while
 * at home, connected, it scanned fine. AmoledOS had the same and borrowed
 * the radio (aos_wifi_scan_prepare there): the retries stop, the attempt
 * under way is let go, the scan runs (a few tries while the radio lets go),
 * and then the station looks for its network again. A connected station,
 * or one not trying, scans as it is. */
/* Not a flag but a count: the portal's Wi-Fi page and the board can scan at
 * once, and the station must not go back to its network while one of them
 * still has the radio. */
static volatile int s_scan_holds;

/* A station that is looking for its network and has failed at least once
 * (away from home it never stops); during a first attempt that is only
 * taking its time -the network is there- it is let alone. */
static bool scan_should_hold(void)
{
    return s_inited && s_want && s_state != AOS_NET_CONNECTED && s_failures > 0;
}

esp_err_t aos_net_p4_scan_start(const wifi_scan_config_t *sc, bool *held)
{
    *held = false;
    esp_err_t e = ESP_FAIL;
    for (int i = 0; i < 25; i++) {          /* up to 5 s: a connect under way takes a moment to let go */
        /* hold from the start for a station that keeps failing; for a
         * first attempt, only if it is still at it after 2.4 s */
        if (!*held && (scan_should_hold() || (i == 12 && s_inited && s_want && s_state != AOS_NET_CONNECTED))) {
            *held = true;
            __atomic_add_fetch(&s_scan_holds, 1, __ATOMIC_SEQ_CST);
            esp_timer_stop(s_retry);
            esp_wifi_disconnect();
        }
        e = esp_wifi_scan_start(sc, true);
        if (e != ESP_ERR_WIFI_STATE) break;
        if (*held) esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (e != ESP_OK) ESP_LOGW(TAG, "scan did not start: %s", esp_err_to_name(e));
    return e;
}

void aos_net_p4_scan_done(bool held)
{
    if (!held) return;
    /* the last one to give the radio back sends the station looking again */
    if (__atomic_sub_fetch(&s_scan_holds, 1, __ATOMIC_SEQ_CST) > 0) return;
    if (s_want && !s_ap_on) connect_now();
}

static void schedule_retry(void)
{
    static const uint32_t STEPS[] = { 1, 2, 5, 10, 20, 30, 60 };
    uint32_t i = s_failures < sizeof STEPS / sizeof STEPS[0] ? s_failures : sizeof STEPS / sizeof STEPS[0] - 1;
    s_next_s = STEPS[i];
    esp_timer_stop(s_retry);
    esp_timer_start_once(s_retry, (uint64_t)s_next_s * 1000000);
}

/* Every packet mDNS sends goes through here (CMakeLists.txt, --wrap), to say
 * that the name has no IPv6 address when it gives the IPv4 one
 * (aos_mdns_nsec.h). The two enums of its private header travel as the ints
 * they are, and 'data' is one of its static buffers of 1460 bytes
 * (MDNS_MAX_PACKET_SIZE). */
size_t __real_mdns_priv_if_write(int tcpip_if, int ip_protocol, const esp_ip_addr_t *ip,
                                 uint16_t port, uint8_t *data, size_t len);
size_t __wrap_mdns_priv_if_write(int tcpip_if, int ip_protocol, const esp_ip_addr_t *ip,
                                 uint16_t port, uint8_t *data, size_t len)
{
    return __real_mdns_priv_if_write(tcpip_if, ip_protocol, ip, port, data, aos_nsec_add(data, len, 1460));
}

/* mDNS, once: with the Wi-Fi, or with the network over the USB cable
 * (aos_usb_net_p4.c), whichever comes first. */
static void mdns_up(void)
{
    if (!s_mdns && mdns_init() == ESP_OK) {
        s_mdns = true;
        mdns_hostname_set(aos_hal_device_name());
        mdns_instance_name_set(aos_hal_device_name());
        ESP_LOGI(TAG, "answers as %s.local", aos_hal_device_name());
    }
}

void aos_hal_net_mdns_visible(bool on)
{
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!s_mdns || !sta) return;
    esp_err_t e = mdns_netif_action(sta, on ? (MDNS_EVENT_ENABLE_IP4 | MDNS_EVENT_ANNOUNCE_IP4) : MDNS_EVENT_DISABLE_IP4);
    ESP_LOGI(TAG, "mDNS on the Wi-Fi: %s (%s)", on ? "answers" : "quiet", esp_err_to_name(e));
}

void aos_hal_net_mdns_visible_wired(bool on)
{
    esp_netif_t *eth = esp_netif_get_handle_from_ifkey("ETH_DEF");
    if (!s_mdns || !eth) return;
    esp_err_t e = mdns_netif_action(eth, on ? (MDNS_EVENT_ENABLE_IP4 | MDNS_EVENT_ANNOUNCE_IP4) : MDNS_EVENT_DISABLE_IP4);
    ESP_LOGI(TAG, "mDNS on the wire: %s (%s)", on ? "answers" : "quiet", esp_err_to_name(e));
}

bool aos_hal_mdns_add_netif(void *esp_netif)
{
    mdns_up();
    if (!s_mdns) return false;
    esp_err_t e = mdns_register_netif((esp_netif_t *)esp_netif);
    if (e == ESP_OK) e = mdns_netif_action((esp_netif_t *)esp_netif, MDNS_EVENT_ENABLE_IP4 | MDNS_EVENT_ANNOUNCE_IP4);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "mDNS on the USB network: %s", esp_err_to_name(e));
        mdns_unregister_netif((esp_netif_t *)esp_netif);
        return false;
    }
    ESP_LOGI(TAG, "%s.local also answers over the USB cable", aos_hal_device_name());
    return true;
}

void aos_hal_mdns_remove_netif(void *esp_netif)
{
    mdns_netif_action((esp_netif_t *)esp_netif, MDNS_EVENT_DISABLE_IP4);
    mdns_unregister_netif((esp_netif_t *)esp_netif);
}

static void start_services(void)
{
    if (!s_sntp) {
        esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        cfg.start = true;
        s_sntp = esp_netif_sntp_init(&cfg) == ESP_OK;
    } else {
        esp_netif_sntp_start();
    }
    mdns_up();
}

static esp_netif_t *s_ap_netif;
static volatile bool s_ap_ready;        /* the access point's interface is up, its DHCP server too */
static void *s_share_mx;                /* keeps the decisions of who is shared with apart (share_apply) */
static void share_apply(void);

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = data;
        xEventGroupClearBits(s_ev, EV_GOT_IP);
        s_ip[0] = 0;
        /* let go of on purpose, to scan: no retry until it is done, and the
         * reason stays the last real one (main.c's network check reads it) */
        if (s_scan_holds > 0 && s_want) return;
        s_reason = d->reason;
        if (!s_want) { s_state = AOS_NET_OFF; return; }
        s_failures++;
        s_state = s_failures > 3 ? AOS_NET_FAILED : AOS_NET_CONNECTING;
        if (s_ap_on) {
            /* Looking for the home network scans every channel, and the
             * access point stops beaconing on its own while it does: the
             * phone on it would drop every few seconds. With the AP up the
             * board stops looking; choosing a network, or turning the AP
             * off, looks again. */
            ESP_LOGW(TAG, "disconnected (reason %d); not retrying while the access point is up", d->reason);
            s_state = AOS_NET_FAILED;
            return;
        }
        ESP_LOGW(TAG, "disconnected (reason %d), retry %u", d->reason, (unsigned)s_failures);
        schedule_retry();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *c = data;
        s_ap_clients++;
        ESP_LOGI(TAG, "access point: " MACSTR " joined (%d on it)", MAC2STR(c->mac), s_ap_clients);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *c = data;
        if (s_ap_clients > 0) s_ap_clients--;
        ESP_LOGI(TAG, "access point: " MACSTR " left (reason %d, %d on it)", MAC2STR(c->mac), c->reason, s_ap_clients);
    } else if (base == IP_EVENT && id == IP_EVENT_AP_STAIPASSIGNED) {
        ip_event_ap_staipassigned_t *a = data;
        /* every DHCP server says so, the USB cable's too: only ours */
        if (a->esp_netif == s_ap_netif) ESP_LOGI(TAG, "access point: gave " IPSTR, IP2STR(&a->ip));
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *g = data;
        snprintf(s_ip, sizeof s_ip, IPSTR, IP2STR(&g->ip_info.ip));
        s_failures = 0;
        s_next_s = 0;
        s_state = AOS_NET_CONNECTED;
        xEventGroupSetBits(s_ev, EV_GOT_IP);
        ESP_LOGI(TAG, "%s: %s", s_ssid, s_ip);
        start_services();
        share_apply();              /* a way out, and its name server, for whoever the board shares with */
    }
}

/* Modem sleep between beacons put the ping at ~200 ms on the board and, with
 * it, TCP at 170 KB/s (2026-09-29). The board runs on USB for now, so the
 * radio stays awake; the preference wifi_ps=1 brings the saving back for the
 * day it runs on a battery. */
static wifi_ps_type_t idle_ps(void)
{
    int32_t v = 0;
    aos_hal_pref_get_i32("wifi_ps", &v);
    return v ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE;
}

void aos_bt_p4_radio_up(void) __attribute__((weak));

static void net_task(void *arg)
{
    esp_netif_init();
    esp_event_loop_create_default();
    s_sta = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_sta, aos_hal_device_name());
    /* the C6's link comes up after the card (aos_hal_p4.c, c6_link_start);
     * the netif and the event loop above may not wait for it: the portal
     * starts on them (lwip's "Invalid mbox" otherwise, on the board) */
    extern bool aos_hal_c6_link_wait(uint32_t ms);
    if (!aos_hal_c6_link_wait(8000)) ESP_LOGW(TAG, "the C6's link is not up");
    /* The Wi-Fi starts once the boot got to "up" (20 s at most). Its
     * WifiStart, the first time the C6's radio is asked for anything, was
     * left unanswered now and then while the P4 was busy booting (the most
     * on the first boot after an update, which opens every app's .so), and
     * the link stayed dead until the watchdog restarted the board at 38 s.
     * The firmware run from flash made it happen on every boot, and this
     * wait cured it there, 4 boots in 4 (docs/C6.md, 2026-12-08). It costs
     * the network ~2.5 s more on a plain boot. */
    {
        extern bool aos_p4_boot_up(void);
        int64_t w0 = esp_timer_get_time();
        while (!aos_p4_boot_up() && esp_timer_get_time() - w0 < 20000000) vTaskDelay(pdMS_TO_TICKS(50));
        vTaskDelay(pdMS_TO_TICKS(300));
        ESP_LOGI(TAG, "wifi: started after the boot, %lld ms after the C6's link", (esp_timer_get_time() - w0) / 1000);
    }
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    int64_t t = esp_timer_get_time();
    esp_err_t e = esp_wifi_init(&cfg);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "wifi init: %s (is the C6 answering?)", esp_err_to_name(e));
        vTaskDeleteWithCaps(NULL);
        return;
    }
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, on_event, NULL);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_AP_STADISCONNECTED, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_AP_STAIPASSIGNED, on_event, NULL);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);     /* the network lives in our prefs, not in the C6 */
    esp_wifi_set_mode(WIFI_MODE_STA);
    /* the RPC the C6 left unanswered on the first boot of a new firmware
     * (2026-12-07): its time, to tell a slow start from a dead one */
    int64_t ts = esp_timer_get_time();
    esp_err_t se = esp_wifi_start();
    ESP_LOGI(TAG, "wifi start: %s in %lld ms", esp_err_to_name(se), (esp_timer_get_time() - ts) / 1000);
    esp_err_t pe = esp_wifi_set_ps(idle_ps());
    wifi_ps_type_t ps = WIFI_PS_NONE;
    esp_wifi_get_ps(&ps);
    ESP_LOGI(TAG, "power save: asked %d (%s), the C6 has %d", (int)idle_ps(), esp_err_to_name(pe), (int)ps);
    s_inited = true;
    xEventGroupSetBits(s_ev, EV_INITED);
    ESP_LOGI(TAG, "radio up in %lld ms", (esp_timer_get_time() - t) / 1000);
    s_want = aos_hal_net_enabled();
    int32_t ap = 0;
    aos_hal_pref_get_i32("ap_on", &ap);
    if (ap) aos_hal_net_ap_start();     /* it was up before the restart */
    connect_now();
    /* the co-processor's firmware, once. A C6 from esp_hosted 2.x on says
     * it in its INIT event, kept by the transport: no RPC. Without it, the
     * RPC, from this task: one made from the UI under LVGL's lock is what
     * froze the screen once (see the RSSI below). Settings' Diagnostics
     * reads the copy. After the connection has been started: the factory
     * firmware of the replacement board's C6 (2026-10-03) says 0.0.0 in
     * that event and lets the RPC time out after 5 s, and the network must
     * not wait for that. */
    uint32_t v = eh_host_mcu_transport_get_fw_version();
    esp_hosted_coprocessor_fwver_t fw = { 0 };
    if (v) {
        snprintf(s_c6_fw, sizeof s_c6_fw, "%u.%u.%u", (unsigned)(v >> 16 & 0xFF), (unsigned)(v >> 8 & 0xFF),
                 (unsigned)(v & 0xFF));
        ESP_LOGI(TAG, "the C6 runs esp_hosted %s", s_c6_fw);
    } else if (esp_hosted_get_coprocessor_fwversion(&fw) == ESP_OK) {
        snprintf(s_c6_fw, sizeof s_c6_fw, "%u.%u.%u", (unsigned)fw.major1, (unsigned)fw.minor1, (unsigned)fw.patch1);
        ESP_LOGI(TAG, "the C6 runs esp_hosted %s", s_c6_fw);
    } else {
        snprintf(s_c6_fw, sizeof s_c6_fw, "?");
        ESP_LOGW(TAG, "the C6 did not say its firmware version");
    }
    /* Bluetooth goes through the same link (components/aos_ble) */
    if (aos_bt_p4_radio_up) aos_bt_p4_radio_up();
    vTaskDeleteWithCaps(NULL);
}

/* Called at the end of aos_hal_init. */
void aos_net_p4_start(void)
{
    s_ev = xEventGroupCreate();
    s_share_mx = aos_hal_mutex_create();
    const esp_timer_create_args_t ta = { .callback = retry_cb, .name = "wifi-retry" };
    esp_timer_create(&ta, &s_retry);
    xTaskCreateWithCaps(net_task, "net-up", 6144, NULL, 5, NULL, MALLOC_CAP_SPIRAM);   /* no flash in it */
}

bool aos_net_p4_up(void) { return s_inited; }

/* ---- the HAL's network API ---- */

/* The wire (aos_hal.h): it has an address or it does not. With one, there is a network. */
static volatile bool s_wired;
static char s_wired_ip[16];

aos_net_state_t aos_hal_net_state(void) { return s_wired ? AOS_NET_CONNECTED : s_state; }
bool aos_hal_net_wired(void) { return s_wired; }
aos_net_state_t aos_hal_net_wifi_state(void) { return s_state; }

/* The list is the stack's own, walked in the stack's thread: an interface
 * can go while it is read (Ethernet stops for an app that takes its SPI). */
typedef struct { aos_netif_t *out; int max, n; } netif_walk_t;

static esp_err_t netif_walk(void *ctx)
{
    netif_walk_t *w = ctx;
    esp_netif_t *def = esp_netif_get_default_netif();
    for (esp_netif_t *it = esp_netif_next_unsafe(NULL); it && w->n < w->max; it = esp_netif_next_unsafe(it)) {
        aos_netif_t *o = &w->out[w->n++];
        memset(o, 0, sizeof *o);
        char name[8] = "";
        esp_netif_get_netif_impl_name(it, name);
        snprintf(o->name, sizeof o->name, "%s", name);
        const char *key = esp_netif_get_ifkey(it);
        if (!key) key = "";
        snprintf(o->kind, sizeof o->kind, "%s", strstr(key, "STA") ? "wifi" : strstr(key, "AP") ? "ap"
                 : strstr(key, "ETH") ? "ethernet" : strstr(key, "USB") || strstr(key, "NCM") ? "usb" : key);
        esp_netif_ip_info_t ip;
        if (esp_netif_get_ip_info(it, &ip) == ESP_OK && ip.ip.addr) {
            snprintf(o->ip, sizeof o->ip, IPSTR, IP2STR(&ip.ip));
            snprintf(o->mask, sizeof o->mask, IPSTR, IP2STR(&ip.netmask));
            if (ip.gw.addr) snprintf(o->gw, sizeof o->gw, IPSTR, IP2STR(&ip.gw));
        }
        o->up = esp_netif_is_netif_up(it) && o->ip[0];
        o->way_out = o->up && it == def;
        esp_netif_get_mac(it, o->mac);
    }
    return ESP_OK;
}

/* ---- sharing the way out ---- */

static struct netif *volatile s_share_inner;   /* the shared network's interface; NULL: nothing is forwarded */
static esp_netif_t *s_share_netif;              /* the one shared right now */
static esp_netif_t *s_share_asked;              /* the one a caller asked for (aos_hal_net_share_on) */
static uint32_t s_share_dns;                    /* the name server its DHCP server was last told to offer */

/* lwIP asks before forwarding a packet (aos_lwip_hooks.h), in its own thread.
 * Only two kinds pass, and only while sharing: what comes in from the shared
 * network, and the answers to it, which the NAT has already readdressed to a
 * station of that network. Everything else the board keeps to itself, as it
 * did before forwarding was built in. */
int aos_ip4_canforward(struct pbuf *p, unsigned int dest)
{
    (void)p;
    struct netif *inner = s_share_inner;
    if (!inner) return 0;
    if (ip_current_input_netif() == inner) return -1;
    ip4_addr_t d;
    d.addr = lwip_htonl(dest);
    if (ip4_addr_netcmp(&d, netif_ip4_addr(inner), netif_ip4_netmask(inner))) return -1;
    return 0;
}

/* The shared network's DHCP server hands out the name server the board itself uses: without it a
 * device given an address and a gateway still resolves nothing. Told again when the way out
 * changes (the cable went in after the sharing started), and only then: telling it restarts the
 * server. */
static void share_dns(esp_netif_t *n)
{
    esp_netif_dns_info_t dns = { 0 };
    esp_netif_t *out = esp_netif_get_default_netif();
    if (out && out != n) esp_netif_get_dns_info(out, ESP_NETIF_DNS_MAIN, &dns);
    uint32_t a = dns.ip.u_addr.ip4.addr;
    if (!a || a == s_share_dns) return;
    uint8_t offer = 2;                          /* OFFER_DNS, as the IDF's own router example sets it */
    esp_netif_dhcps_stop(n);
    esp_netif_dhcps_option(n, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof offer);
    esp_netif_set_dns_info(n, ESP_NETIF_DNS_MAIN, &dns);
    esp_netif_dhcps_start(n);
    s_share_dns = a;
}

static void share_stop(void)
{
    if (!s_share_netif) return;
    s_share_inner = NULL;                       /* first: from here nothing is forwarded */
    esp_netif_napt_disable(s_share_netif);
    s_share_netif = NULL;
    ESP_LOGI(TAG, "sharing: off");
}

static bool share_start(esp_netif_t *n)
{
    s_share_dns = 0;
    share_dns(n);
    esp_err_t e = esp_netif_napt_enable(n);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "sharing: the address translation did not start (%s)", esp_err_to_name(e));
        return false;
    }
    s_share_netif = n;
    s_share_inner = esp_netif_get_netif_impl(n);
    ESP_LOGI(TAG, "sharing the way out with the network on %s%s", esp_netif_get_ifkey(n),
             s_share_dns ? "" : " (no name server to offer yet: the board has none)");
    return true;
}

static bool ap_share_wanted(void)
{
    int32_t v = 0;
    aos_hal_pref_get_i32("ap_share", &v);
    return v != 0;
}

/* Who is shared with, decided again: the network a caller asked for (the bench's, on the wire)
 * or else the board's own Wi-Fi network, when it is up and its switch is on. One at a time: the
 * translation and the rule above know one inner network. Called whenever any of that changes,
 * and when the way out gets its address, for the name server. */
static void share_apply(void)
{
    if (s_share_mx) aos_hal_mutex_lock(s_share_mx);
    esp_netif_t *want = s_share_asked ? s_share_asked : s_ap_ready && ap_share_wanted() ? s_ap_netif : NULL;
    if (want != s_share_netif) {
        share_stop();
        if (want) share_start(want);
    } else if (want) {
        share_dns(want);
    }
    if (s_share_mx) aos_hal_mutex_unlock(s_share_mx);
}

bool aos_hal_net_share_on(void *netif)
{
    if (!netif) return false;
    s_share_asked = netif;
    share_apply();
    if (s_share_netif == netif) return true;
    s_share_asked = NULL;                       /* it did not start: the own network's turn again */
    share_apply();
    return false;
}

void aos_hal_net_share_off(void)
{
    if (!s_share_asked) return;
    /* its interface may be about to go: stop before anything else looks at it */
    if (s_share_mx) aos_hal_mutex_lock(s_share_mx);
    if (s_share_netif == s_share_asked) share_stop();
    s_share_asked = NULL;
    if (s_share_mx) aos_hal_mutex_unlock(s_share_mx);
    share_apply();
}

bool aos_hal_net_sharing(void) { return s_share_inner != NULL; }

void aos_hal_net_ap_share_set(bool on)
{
    aos_hal_pref_set_i32("ap_share", on ? 1 : 0);
    share_apply();
}

bool aos_hal_net_ap_share(void) { return ap_share_wanted(); }
bool aos_hal_net_ap_sharing(void) { return s_share_inner != NULL && s_share_netif == s_ap_netif; }

int aos_hal_netif_list(aos_netif_t *out, int max)
{
    netif_walk_t w = { .out = out, .max = max, .n = 0 };
    if (!out || max <= 0 || esp_netif_tcpip_exec(netif_walk, &w) != ESP_OK) return 0;
    return w.n;
}
const char *aos_hal_net_wired_ip(void) { return s_wired ? s_wired_ip : ""; }
const char *aos_hal_net_coprocessor_fw(void) { return s_c6_fw; }

bool aos_hal_net_test_freeze_link(void)
{
    /* Not a reset of the C6: that one esp_hosted sees by itself (the SDIO
     * writes fail and its driver restarts the board, tested). */
    TaskHandle_t t = xTaskGetHandle("sdio_process_rx");
    if (!t) return false;
    ESP_LOGW(TAG, "test: sdio_process_rx frozen; the link watchdog should restart the board");
    vTaskSuspend(t);
    return true;
}

/* ---- the C6's firmware, installed from the P4 ----
 *
 * The co-processor OTA of esp_hosted: begin, the image in chunks, end, and
 * on a C6 from 2.6 on, activate. The C6 writes it into the slot it is not
 * running and checks it (esp_ota_end) before it switches; a cut transfer or
 * a corrupt image leaves the running firmware in place. A firmware that is
 * sound but cannot talk to the P4 is the one case with no way back from
 * here: the C6 has no rollback, and its serial port (J7) is the recovery
 * (docs/C6.md). So the file must say it is an app for the ESP32-C6 before
 * anything is sent. Then the board restarts: the boot resets the C6
 * through its EN line, and both sides meet again from the start. */
#define C6_CHUNK 1400               /* old C6 firmware takes up to 1500 per RPC */

static aos_c6_update_t s_c6up;
static char s_c6_path[128];
static volatile bool s_c6_busy;

bool aos_net_p4_c6_updating(void) { return s_c6_busy; }

static bool c6_image_read(FILE *f, char *version, size_t n, uint32_t *size)
{
    esp_image_header_t h;
    esp_image_segment_header_t seg;
    esp_app_desc_t d;
    if (fread(&h, sizeof h, 1, f) != 1 || h.magic != ESP_IMAGE_HEADER_MAGIC || h.chip_id != ESP_CHIP_ID_ESP32C6)
        return false;
    if (fread(&seg, sizeof seg, 1, f) != 1 || fread(&d, sizeof d, 1, f) != 1 || d.magic_word != ESP_APP_DESC_MAGIC_WORD)
        return false;
    if (version) snprintf(version, n, "%.*s", (int)sizeof d.version, d.version);
    if (size) {
        fseek(f, 0, SEEK_END);
        *size = (uint32_t)ftell(f);
    }
    return true;
}

bool aos_hal_net_coprocessor_image(const char *path, char *version, size_t n)
{
    if (version && n) version[0] = 0;
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) return false;
    bool ok = c6_image_read(f, version, n, NULL);
    fclose(f);
    if (!ok && version && n) version[0] = 0;
    return ok;
}

/* the reasons are keys of the system catalog: the HAL cannot call aos_tr(),
 * Settings translates them (tools/gen_lang.py finds N_()) */
#ifndef N_
#define N_(s) s
#endif

static void c6_fail(const char *why, esp_err_t e)
{
    s_c6up.why = why;
    s_c6up.err = e ? esp_err_to_name(e) : NULL;
    snprintf(s_c6up.error, sizeof s_c6up.error, "%s%s%s", why, e ? ": " : "", e ? esp_err_to_name(e) : "");
    ESP_LOGE(TAG, "C6 update: %s", s_c6up.error);
    s_c6up.state = AOS_C6_FAILED;
}

static void c6_update_task(void *arg)
{
    FILE *f = fopen(s_c6_path, "rb");
    uint8_t *buf = heap_caps_malloc(C6_CHUNK, MALLOC_CAP_SPIRAM);
    esp_err_t e = ESP_OK;
    bool begun = false;
    if (!f || !buf) {
        c6_fail(N_("no se pudo abrir la imagen"), 0);
        goto out;
    }
    ESP_LOGW(TAG, "C6 update: %s, %u bytes, version %s (the C6 runs %s)", s_c6_path, (unsigned)s_c6up.total,
             s_c6up.version, s_c6_fw[0] ? s_c6_fw : "?");
    if ((e = esp_hosted_slave_ota_begin()) != ESP_OK) {
        c6_fail(N_("el C6 no aceptó empezar"), e);
        goto out;
    }
    begun = true;
    size_t got;
    while ((got = fread(buf, 1, C6_CHUNK, f)) > 0) {
        if ((e = esp_hosted_slave_ota_write(buf, got)) != ESP_OK) {
            c6_fail(N_("se cortó al mandar la imagen"), e);
            goto out;
        }
        s_c6up.sent += got;
    }
    if ((e = esp_hosted_slave_ota_end()) != ESP_OK) {
        c6_fail(N_("el C6 rechazó la imagen"), e);
        goto out;
    }
    /* From 2.6 on the C6 switches slots on activate; older ones did it at
     * end and restart by themselves 5 s later. Which one it is comes from
     * its INIT event (0 for the factory firmware, which predates it). */
    uint32_t v = eh_host_mcu_transport_get_fw_version();
    if (v >= ((2u << 16) | (6u << 8)) && (e = esp_hosted_slave_ota_activate()) != ESP_OK) {
        c6_fail(N_("el C6 no activó la imagen"), e);
        goto out;
    }
    ESP_LOGW(TAG, "C6 update: %u bytes sent and accepted; restarting", (unsigned)s_c6up.sent);
    s_c6up.state = AOS_C6_DONE;
    fclose(f);
    heap_caps_free(buf);
    vTaskDelay(pdMS_TO_TICKS(3000));    /* the screen says so; an old C6 restarts itself meanwhile */
    esp_unregister_shutdown_handler((shutdown_handler_t)esp_wifi_stop);
    esp_restart();
out:
    (void)begun;
    if (f) fclose(f);
    heap_caps_free(buf);
    s_c6_busy = false;
    vTaskDeleteWithCaps(NULL);
}

bool aos_hal_net_coprocessor_update(const char *path)
{
    if (s_c6_busy || !s_inited || !path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    aos_c6_update_t u = { .state = AOS_C6_SENDING };
    bool ok = c6_image_read(f, u.version, sizeof u.version, &u.total);
    fclose(f);
    if (!ok) return false;
    snprintf(s_c6_path, sizeof s_c6_path, "%s", path);
    s_c6up = u;
    s_c6_busy = true;
    /* reads the card, never the flash: its stack can be in PSRAM */
    if (xTaskCreateWithCaps(c6_update_task, "c6-update", 4096, NULL, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_c6_busy = false;
        s_c6up.state = AOS_C6_IDLE;
        return false;
    }
    return true;
}

void aos_hal_net_coprocessor_status(aos_c6_update_t *out)
{
    if (out) *out = s_c6up;
}
const char *aos_hal_net_ip(void) { return s_wired ? s_wired_ip : s_ip; }
const char *aos_hal_net_wifi_ip(void) { return s_ip; }
const char *aos_hal_net_ssid(void) { return s_ssid; }

/* The last reading, kept by the stats task (aos_tasks_p4.c, every 5 s). Not
 * an RPC here: the status bar asks from the shell's tick, under LVGL's lock,
 * and one RPC to the C6 that timed out there froze the screen and then
 * panicked inside esp_hosted (2026-09-29). */
static volatile int s_rssi;

void aos_net_p4_note_rssi(int rssi) { s_rssi = rssi; }

int aos_hal_net_rssi(void)
{
    return s_state == AOS_NET_CONNECTED ? s_rssi : 0;
}

void aos_hal_net_enable(bool on)
{
    aos_hal_pref_set_i32("net_on", on);
    s_want = on;
    if (!s_inited) return;
    if (on) {
        s_failures = 0;
        connect_now();
    } else {
        esp_timer_stop(s_retry);
        esp_wifi_disconnect();
        s_state = AOS_NET_OFF;
        s_ip[0] = 0;
    }
}

bool aos_hal_net_set_credentials(const char *ssid, const char *pass)
{
    size_t sl = ssid ? strlen(ssid) : 0, pl = pass ? strlen(pass) : 0;
    if (sl < 1 || sl > 32 || (pl && (pl < 8 || pl > 63))) return false;
    aos_hal_pref_set_str("wf_ssid", ssid);
    aos_hal_pref_set_str("wf_pass", pass ? pass : "");
    aos_hal_pref_set_i32("net_on", 1);
    s_want = true;
    s_failures = 0;
    if (s_inited) {
        esp_timer_stop(s_retry);
        esp_wifi_disconnect();
        connect_now();
    }
    return true;
}

void aos_hal_net_forget(void)
{
    aos_hal_pref_erase("wf_ssid");
    aos_hal_pref_erase("wf_pass");
    if (s_inited) {
        esp_timer_stop(s_retry);
        esp_wifi_disconnect();
    }
    s_state = AOS_NET_OFF;
    s_ssid[0] = s_ip[0] = 0;
}

void aos_hal_net_retry_info(uint32_t *failures, bool *parked, uint32_t *next_s, uint8_t *reason)
{
    if (failures) *failures = s_failures;
    if (parked) *parked = false;
    if (next_s) *next_s = s_next_s;
    if (reason) *reason = s_reason;
}

bool aos_hal_net_sync_time(void)
{
    if (aos_hal_net_state() != AOS_NET_CONNECTED) return false;
    start_services();
    return true;
}

void aos_hal_net_wired_set(bool up, const char *ip)
{
    up = up && ip && ip[0];
    if (up) snprintf(s_wired_ip, sizeof s_wired_ip, "%s", ip);
    bool was = s_wired;
    s_wired = up;
    if (up && !was) {
        ESP_LOGI(TAG, "the wire has %s: the network is there, Wi-Fi or not", s_wired_ip);
        start_services();           /* the time and the name, as when the Wi-Fi gets its address */
        share_apply();              /* and a way out for the own network, when it shares */
    } else if (!up && was) {
        ESP_LOGI(TAG, "the wire is gone: the network is the Wi-Fi's again (%s)", s_state == AOS_NET_CONNECTED ? s_ip : "not connected");
    }
}

void aos_hal_net_low_latency(bool on)
{
    if (s_inited) esp_wifi_set_ps(on ? WIFI_PS_NONE : idle_ps());
}

static int ap_cmp(const void *a, const void *b)
{
    return ((const aos_wifi_ap_t *)b)->rssi - ((const aos_wifi_ap_t *)a)->rssi;
}

int aos_hal_net_scan(aos_wifi_ap_t *out, int max)
{
    if (!s_ev || !(xEventGroupWaitBits(s_ev, EV_INITED, false, true, pdMS_TO_TICKS(8000)) & EV_INITED)) return -1;
    wifi_scan_config_t sc = { .show_hidden = false };
    bool held;
    if (aos_net_p4_scan_start(&sc, &held) != ESP_OK) { aos_net_p4_scan_done(held); return -1; }
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    wifi_ap_record_t *rec = n ? calloc(n, sizeof *rec) : NULL;
    if (n && rec) esp_wifi_scan_get_ap_records(&n, rec);
    else esp_wifi_clear_ap_list();
    aos_net_p4_scan_done(held);             /* the records are read: the radio can go back */
    if (!n) return 0;
    if (!rec) return -1;
    int k = 0;
    for (int i = 0; i < n && k < max; i++) {
        if (!rec[i].ssid[0]) continue;
        bool dup = false;       /* one row per network, however many access points it has */
        for (int j = 0; j < k && !dup; j++) dup = !strcmp(out[j].ssid, (const char *)rec[i].ssid);
        if (dup) continue;
        snprintf(out[k].ssid, sizeof out[k].ssid, "%s", (const char *)rec[i].ssid);
        out[k].rssi = rec[i].rssi;
        out[k].secure = rec[i].authmode != WIFI_AUTH_OPEN;
        k++;
    }
    free(rec);
    qsort(out, k, sizeof *out, ap_cmp);
    return k;
}

/* aos_device_name.c: a new name is announced at once */
void aos_hal_device_name_applied(const char *name)
{
    if (s_sta) esp_netif_set_hostname(s_sta, name);
    if (s_mdns) {
        mdns_hostname_set(name);
        mdns_instance_name_set(name);
    }
}

/* ---- The access point ----
 *
 * P4OS-XXXX (the last two bytes of the board's MAC), WPA2, its password made
 * up once from an alphabet with nothing to confuse (no 0/O, no 1/l/I) and
 * nothing to escape in a Wi-Fi QR, and kept in "ap_pass"; a new one only
 * when asked for (ap_set_config with an empty password). "ap_on" brings it
 * back after a restart: on a trip the board keeps being reachable.
 *
 * APSTA, not AP: the board stays on its home network when there is one, and
 * can scan for others. One radio, so the AP takes the STA's channel; when
 * the STA has none it is channel 1. The DHCP server is esp_netif's default
 * AP one (192.168.4.1, the phone gets .2 onwards), and mDNS answers there
 * too (CONFIG_MDNS_PREDEF_NETIF_AP).
 *
 * Everything that talks to the C6 runs in a task of its own: an RPC under
 * LVGL's lock that times out freezes the screen (see the RSSI above). */

static volatile bool s_ap_busy;
static char s_ap_ssid[33], s_ap_pass[65];

static const char AP_ALPHABET[] = "abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789";

const char *aos_hal_net_ap_default_ssid(void)
{
    static char def[16];
    if (!def[0]) {
        uint8_t mac[6] = { 0 };
        esp_efuse_mac_get_default(mac);
        snprintf(def, sizeof def, "P4OS-%02X%02X", mac[4], mac[5]);
    }
    return def;
}

aos_ap_pass_mode_t aos_hal_net_ap_pass_mode(void) { return AOS_AP_PASS_FIXED; }

static void ap_resolve(void)
{
    if (!aos_hal_pref_get_str("ap_ssid", s_ap_ssid, sizeof s_ap_ssid) || !s_ap_ssid[0])
        snprintf(s_ap_ssid, sizeof s_ap_ssid, "%s", aos_hal_net_ap_default_ssid());
    if (!aos_hal_pref_get_str("ap_pass", s_ap_pass, sizeof s_ap_pass) || strlen(s_ap_pass) < 8) {
        for (int i = 0; i < 10; i++) s_ap_pass[i] = AP_ALPHABET[esp_random() % (sizeof AP_ALPHABET - 1)];
        s_ap_pass[10] = 0;
        aos_hal_pref_set_str("ap_pass", s_ap_pass);
    }
}

const char *aos_hal_net_ap_ssid(void) { if (!s_ap_ssid[0]) ap_resolve(); return s_ap_ssid; }
const char *aos_hal_net_ap_pass(void) { if (!s_ap_pass[0]) ap_resolve(); return s_ap_pass; }
const char *aos_hal_net_ap_ip(void) { return "192.168.4.1"; }
bool aos_hal_net_ap_active(void) { return s_ap_on; }
int aos_hal_net_ap_clients(void) { return s_ap_on ? s_ap_clients : 0; }

static void ap_task(void *arg)
{
    bool up = arg != NULL;
    if (!(xEventGroupWaitBits(s_ev, EV_INITED, false, true, pdMS_TO_TICKS(15000)) & EV_INITED)) {
        ESP_LOGW(TAG, "access point: the radio is not up");
        s_ap_busy = false;
        vTaskDeleteWithCaps(NULL);
        return;
    }
    if (up) {
        /* At boot, with a home network to go to, wait for it a little: the
         * AP takes the STA's channel, and coming up on 1 first means moving
         * a few seconds later, which drops whoever has joined. */
        if (s_want && s_state != AOS_NET_CONNECTED && aos_hal_net_has_credentials() && esp_timer_get_time() < 30000000LL)
            xEventGroupWaitBits(s_ev, EV_GOT_IP, false, true, pdMS_TO_TICKS(12000));
        ap_resolve();
        if (!s_ap_netif) s_ap_netif = esp_netif_create_default_wifi_ap();
        wifi_config_t ap = { 0 };
        strlcpy((char *)ap.ap.ssid, s_ap_ssid, sizeof ap.ap.ssid);
        ap.ap.ssid_len = strlen(s_ap_ssid);
        strlcpy((char *)ap.ap.password, s_ap_pass, sizeof ap.ap.password);
        ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
        ap.ap.max_connection = 4;
        ap.ap.pmf_cfg.capable = true;
        ap.ap.channel = 1;
        wifi_ap_record_t cur;
        if (s_state == AOS_NET_CONNECTED && esp_wifi_sta_get_ap_info(&cur) == ESP_OK && cur.primary) ap.ap.channel = cur.primary;
        esp_err_t e = esp_wifi_set_mode(WIFI_MODE_APSTA);
        if (e == ESP_OK) e = esp_wifi_set_config(WIFI_IF_AP, &ap);
        if (e == ESP_OK) {
            s_ap_on = true;
            esp_timer_stop(s_retry);            /* see on_event: no looking while it is up */
            mdns_up();
            ESP_LOGI(TAG, "access point up: %s on channel %d -> http://192.168.4.1/", s_ap_ssid, ap.ap.channel);
            /* its interface comes up a moment later, on the radio's event: sharing restarts its
             * DHCP server, which has to be running first */
            for (int i = 0; i < 40 && !esp_netif_is_netif_up(s_ap_netif); i++) vTaskDelay(pdMS_TO_TICKS(50));
            s_ap_ready = true;
            share_apply();
        } else {
            ESP_LOGE(TAG, "access point: %s (does the C6's firmware do SoftAP?)", esp_err_to_name(e));
            esp_wifi_set_mode(WIFI_MODE_STA);
        }
    } else {
        s_ap_on = false;
        s_ap_clients = 0;
        s_ap_ready = false;
        share_apply();              /* before its interface stops */
        esp_wifi_set_mode(WIFI_MODE_STA);
        ESP_LOGI(TAG, "access point down");
        if (s_want && s_state != AOS_NET_CONNECTED) { s_failures = 0; connect_now(); }
    }
    s_ap_busy = false;
    vTaskDeleteWithCaps(NULL);
}

static bool ap_spawn(bool up)
{
    if (s_ap_busy || !s_ev) return false;
    s_ap_busy = true;
    if (xTaskCreateWithCaps(ap_task, "net-ap", 4096, up ? (void *)1 : NULL, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_ap_busy = false;
        return false;
    }
    return true;
}

bool aos_hal_net_ap_start(void)
{
    aos_hal_pref_set_i32("ap_on", 1);
    return s_ap_on || ap_spawn(true);
}

void aos_hal_net_ap_stop(void)
{
    aos_hal_pref_set_i32("ap_on", 0);
    if (s_ap_on) ap_spawn(false);
}

bool aos_hal_net_ap_set_config(const char *ssid, const char *pass, aos_ap_pass_mode_t mode)
{
    (void)mode;
    size_t sl = ssid ? strlen(ssid) : 0, pl = pass ? strlen(pass) : 0;
    if (sl > 32 || (pl && (pl < 8 || pl > 63))) return false;
    aos_hal_pref_set_str("ap_ssid", ssid ? ssid : "");
    aos_hal_pref_set_str("ap_pass", pass ? pass : "");     /* empty: a new one is made up */
    s_ap_ssid[0] = s_ap_pass[0] = 0;
    ap_resolve();
    if (s_ap_on) ap_spawn(true);        /* the new name and password at once; whoever is on drops */
    return true;
}
