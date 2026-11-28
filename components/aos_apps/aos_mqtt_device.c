/*
 * P4OS - the board itself as a Home Assistant device, over MQTT (the MQTT
 * app's broker; aos_mqtt_device.h).
 *
 * While it is on and the MQTT service is connected, every 30 s:
 *
 *   p4os/<name>/state       a retained JSON with what the Monitor app shows:
 *                           the two cores' load, the chip's temperature, the
 *                           internal RAM and the PSRAM free, the Wi-Fi's
 *                           signal and address, the card's free space (every
 *                           ten minutes: a FAT statvfs is slow), when it started,
 *                           the firmware and the last reset's reason
 *   p4os/<name>/restart     PRESS restarts the board (Home Assistant's button)
 *   homeassistant/.../config  the discovery of each, once a session
 *
 * <name> is the board's name (Settings, About; p4os by default), so two
 * boards on one broker are two devices.
 */
#include "aos_mqtt_device.h"
#include "aos_mqtt.h"
#include "aos_zigbee_mqtt.h"
#include "aos_hal.h"
#include "aos_i18n.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define TAG       "mqttdev"
#define EVERY_MS  30000
#define SD_EVERY_MS (10 * 60 * 1000)
#define PREF_ON   "mqtt_hadev"

static bool s_on, s_read, s_running;
static uint32_t s_connects = UINT32_MAX;
static int s_next = -1;                  /* the next config to publish, -1 when all are */
static uint32_t s_sent_ms, s_sd_ms;
static double s_sd_free_gb = NAN;

bool aos_mqtt_device_on(void)
{
    if (!s_read) {
        s_read = true;
        int32_t v = 0;
        s_on = aos_hal_pref_get_i32(PREF_ON, &v) && v;
    }
    return s_on;
}

/* the board's name as a topic level and an id: [a-z0-9_-] */
static void slug(char *out, size_t n)
{
    const char *d = aos_hal_device_name();
    size_t k = 0;
    for (; d && *d && k + 1 < n; d++) {
        char c = *d;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') out[k++] = c;
    }
    if (!k) k = (size_t)snprintf(out, n, "p4os");
    out[k] = 0;
}

typedef struct { const char *comp, *what, *name, *rest; } ent_t;

/* names in the person's language when the entities are created */
static int entities(ent_t *e)
{
    int n = 0;
#define E(c, w, nm, r) e[n++] = (ent_t){ c, w, nm, r }
    E("sensor", "cpu0", _("CPU 0"), "\"val_tpl\":\"{{value_json.cpu0}}\",\"unit_of_meas\":\"%\",\"stat_cla\":\"measurement\",\"ic\":\"mdi:cpu-32-bit\"");
    E("sensor", "cpu1", _("CPU 1"), "\"val_tpl\":\"{{value_json.cpu1}}\",\"unit_of_meas\":\"%\",\"stat_cla\":\"measurement\",\"ic\":\"mdi:cpu-32-bit\"");
    E("sensor", "chip_temp", _("Temperatura del chip"), "\"val_tpl\":\"{{value_json.chip_temp}}\",\"dev_cla\":\"temperature\",\"unit_of_meas\":\"°C\",\"stat_cla\":\"measurement\"");
    E("sensor", "ram_free", _("RAM interna libre"), "\"val_tpl\":\"{{value_json.ram_free}}\",\"unit_of_meas\":\"KB\",\"stat_cla\":\"measurement\",\"ic\":\"mdi:memory\",\"ent_cat\":\"diagnostic\"");
    E("sensor", "psram_free", _("PSRAM libre"), "\"val_tpl\":\"{{value_json.psram_free}}\",\"unit_of_meas\":\"MB\",\"stat_cla\":\"measurement\",\"ic\":\"mdi:memory\",\"ent_cat\":\"diagnostic\"");
    E("sensor", "rssi", _("Wi-Fi"), "\"val_tpl\":\"{{value_json.rssi}}\",\"dev_cla\":\"signal_strength\",\"unit_of_meas\":\"dBm\",\"stat_cla\":\"measurement\",\"ent_cat\":\"diagnostic\"");
    E("sensor", "ip", _("Dirección IP"), "\"val_tpl\":\"{{value_json.ip}}\",\"ic\":\"mdi:ip-network\",\"ent_cat\":\"diagnostic\"");
    E("sensor", "sd_free", _("Tarjeta libre"), "\"val_tpl\":\"{{value_json.sd_free}}\",\"dev_cla\":\"data_size\",\"unit_of_meas\":\"GB\",\"ic\":\"mdi:micro-sd\",\"ent_cat\":\"diagnostic\"");
    /* when it started, which Home Assistant shows as "2 hours ago" (seconds
     * of uptime came out as "130.00 s") */
    E("sensor", "started", _("Encendida desde"), "\"val_tpl\":\"{{value_json.started}}\",\"dev_cla\":\"timestamp\",\"ent_cat\":\"diagnostic\"");
    E("sensor", "firmware", _("Firmware"), "\"val_tpl\":\"{{value_json.firmware}}\",\"ic\":\"mdi:chip\",\"ent_cat\":\"diagnostic\"");
    E("sensor", "reset", _("Último reinicio"), "\"val_tpl\":\"{{value_json.reset}}\",\"ic\":\"mdi:restart-alert\",\"ent_cat\":\"diagnostic\"");
    E("button", "restart", C_("ha", "Reiniciar"), "\"cmd_t\":\"~/restart\",\"pl_prs\":\"PRESS\",\"dev_cla\":\"restart\",\"ent_cat\":\"config\"");
#undef E
    return n;
}

static bool publish_config(const char *id, const ent_t *e)
{
    char topic[128], buf[AOS_MQTT_PUB_MAX + 1], ip[24];
    snprintf(topic, sizeof topic, "homeassistant/%s/p4os_board_%s/%s/config", e->comp, id, e->what);
    snprintf(ip, sizeof ip, "%s", aos_hal_net_ip() ? aos_hal_net_ip() : "");
    bool button = !strcmp(e->comp, "button");
    int k = snprintf(buf, sizeof buf,
                     "{\"~\":\"p4os/%s\",\"name\":\"%s\",\"uniq_id\":\"p4os_board_%s_%s\",\"avty_t\":\"%s\",%s%s,"
                     "\"dev\":{\"ids\":[\"p4os_board_%s\"],\"name\":\"P4OS %.24s\",\"mf\":\"Waveshare\","
                     "\"mdl\":\"ESP32-P4-WIFI6-Touch-LCD-5\",\"sw\":\"%.32s\",\"cu\":\"http://%s.local\"}}",
                     id, e->name, id, e->what, aos_mqtt_avail_topic(), button ? "" : "\"stat_t\":\"~/state\",", e->rest, id,
                     aos_hal_device_name(), aos_hal_firmware_version(), id);
    (void)ip;
    if (k <= 0 || k > AOS_MQTT_PUB_MAX) return true;      /* does not fit: skipped */
    return aos_mqtt_publish(topic, buf, 1, true);
}

static void publish_state(const char *id)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!s_sd_ms || now - s_sd_ms > SD_EVERY_MS) {
        uint64_t tot = 0, fr = 0;
        s_sd_free_gb = aos_hal_sd_present() && aos_hal_sd_usage(&tot, &fr) ? fr / 1e9 : NAN;
        s_sd_ms = now ? now : 1;
    }
    aos_sys_info_t si;
    bool have_si = aos_hal_sys_info(&si);
    aos_sys_stats_t ss;
    bool have_ss = aos_hal_sys_stats(&ss);
    char buf[AOS_MQTT_PUB_MAX + 1], topic[96];
    int k = snprintf(buf, sizeof buf, "{\"uptime\":%lu,\"firmware\":\"%.40s\"", (unsigned long)(aos_hal_uptime_ms() / 1000),
                     aos_hal_firmware_version());
#define ADD(...) do { if (k < (int)sizeof buf) k += snprintf(buf + k, sizeof buf - (size_t)k, __VA_ARGS__); } while (0)
    if (have_ss && ss.cpu_load[0] >= 0) ADD(",\"cpu0\":%d", ss.cpu_load[0]);
    if (have_ss && ss.cpu_load[1] >= 0) ADD(",\"cpu1\":%d", ss.cpu_load[1]);
    if (have_ss && !isnan(ss.chip_c)) ADD(",\"chip_temp\":%.1f", ss.chip_c);
    if (have_si) {
        ADD(",\"ram_free\":%lu", (unsigned long)(si.mem[AOS_MEM_INTERNAL].free / 1024));
        ADD(",\"psram_free\":%.1f", si.mem[AOS_MEM_SPIRAM].free / 1048576.0);
        if (si.reset_reason) ADD(",\"reset\":\"%.24s\"", si.reset_reason);
    }
    if (aos_hal_net_state() == AOS_NET_CONNECTED) {
        ADD(",\"rssi\":%d", aos_hal_net_rssi());
        ADD(",\"ip\":\"%.20s\"", aos_hal_net_ip());
    }
    if (!isnan(s_sd_free_gb)) ADD(",\"sd_free\":%.2f", s_sd_free_gb);
    if (aos_hal_time_is_valid()) {
        time_t boot = time(NULL) - (time_t)(aos_hal_uptime_ms() / 1000);
        struct tm t;
        gmtime_r(&boot, &t);
        ADD(",\"started\":\"%04d-%02d-%02dT%02d:%02d:%02dZ\"", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    }
    ADD("}");
#undef ADD
    snprintf(topic, sizeof topic, "p4os/%s/state", id);
    if (aos_mqtt_publish(topic, buf, 0, true)) s_sent_ms = now;
}

static void on_message(const char *topic, const uint8_t *payload, size_t len)
{
    if (!s_on) return;
    char id[40], want[96];
    slug(id, sizeof id);
    snprintf(want, sizeof want, "p4os/%s/restart", id);
    if (strcmp(topic, want) || len < 5 || memcmp(payload, "PRESS", 5)) return;
    aos_hal_log(TAG, "restart asked by MQTT (%s)", topic);
    aos_hal_reboot();
}

static void tick(void)
{
    aos_mqtt_availability(true);        /* the last will: "offline" in Home Assistant when the board goes */
    if (aos_mqtt_state() != AOS_MQTT_CONNECTED) return;
    char id[40], topic[96];
    slug(id, sizeof id);
    aos_mqtt_stats_t st;
    aos_mqtt_stats(&st);
    if (st.connects != s_connects) {
        snprintf(topic, sizeof topic, "p4os/%s/restart", id);
        aos_mqtt_subscribe(topic, 0);
        /* the "uptime" sensor of the first build, replaced by "started" */
        char old[128];
        snprintf(old, sizeof old, "homeassistant/sensor/p4os_board_%s/uptime/config", id);
        aos_mqtt_publish_len(old, "", 0, 1, true);
        s_connects = st.connects;
        s_next = 0;
        s_sent_ms = 0;
    }
    static ent_t ent[16];
    int n = entities(ent);
    while (s_next >= 0 && s_next < n) {
        if (!publish_config(id, &ent[s_next])) return;     /* the queue is full: next second */
        s_next++;
    }
    s_next = -1;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!s_sent_ms || now - s_sent_ms >= EVERY_MS) publish_state(id);
}

static void thread(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_on) tick();
        aos_hal_sleep_ms(1000);
    }
}

static void start(void)
{
    if (s_running) return;
    aos_mqtt_start();
    aos_mqtt_add_handler(on_message);
    s_running = aos_hal_thread_start("mqtt_dev", thread, NULL, 6144, 2);
}

void aos_mqtt_device_set(bool on)
{
    aos_mqtt_device_on();
    s_on = on;
    aos_hal_pref_set_i32(PREF_ON, on);
    if (on) { s_connects = UINT32_MAX; start(); }
    else {
        aos_zbm_config_t zc;
        aos_zbm_config(&zc);
        if (!zc.on) aos_mqtt_availability(false);
        /* the device leaves Home Assistant: its configs emptied */
        char id[40], topic[128];
        slug(id, sizeof id);
        static ent_t ent[16];
        int n = entities(ent);
        for (int i = 0; i < n; i++) {
            snprintf(topic, sizeof topic, "homeassistant/%s/p4os_board_%s/%s/config", ent[i].comp, id, ent[i].what);
            aos_mqtt_publish_len(topic, "", 0, 1, true);
        }
    }
}

void aos_mqtt_device_boot(void)
{
    if (aos_mqtt_device_on()) start();
}
