/*
 * P4OS - the board's Zigbee devices on MQTT, for Home Assistant. See
 * aos_zigbee_mqtt.h for the topics.
 *
 * One thread, while it is on, that once a second looks at the devices
 * (aos_zigbee_devices) and the MQTT service:
 *
 *  - a new connection: "online" on <base>/bridge/state, the subscription to
 *    the commands, and every device's discovery again (the broker may have
 *    lost the retained ones);
 *  - a device whose kind of values changed (a first temperature, a name
 *    given): its discovery configs, one message each, as many as the
 *    service's queue (8) takes this second and the rest on the next ones;
 *  - a device whose values changed, or every five minutes: its state;
 *  - a device that left: its configs emptied, so Home Assistant drops it.
 *
 * The commands come on the MQTT service's thread (aos_mqtt_add_handler) and
 * go straight to the network (aos_zigbee_onoff, aos_zigbee_level: queued,
 * nothing waits); the device's own report brings the new state back.
 *
 * Only what the board reads into values is published: temperature,
 * humidity, battery, voltage, occupancy, an IAS zone (door, motion, water,
 * smoke, gas), each output, a dimmer's level, the last button pressed, the
 * measured values the board knows (aos_zigbee_meas_text) and the signal.
 * Tuya datapoints and IR stay in the Zigbee app.
 */
#include "aos_zigbee_mqtt.h"
#include "aos_mqtt.h"
#include "aos_mqtt_device.h"
#include "aos_zigbee.h"
#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define TAG        "zbmqtt"
#define TICK_MS    1000
#define STATE_EVERY_MS (5 * 60 * 1000)
#define MAX_ENT    24                       /* entities a device can have */
#define PREF_ON    "zbm_on"
#define PREF_BASE  "zbm_base"
#define PREF_DISC  "zbm_disc"

/* what was published of each device, by its slot */
typedef struct {
    bool     used;
    uint8_t  ieee[8];
    uint32_t sig;                   /* its kinds of values: a change republishes the configs */
    uint32_t state_hash;
    uint32_t state_ms;
    int      next;                  /* the next config to publish, -1 when all are */
    int      nent;
    char     ent[MAX_ENT][24];      /* "<component>/<what>", to empty them when it leaves */
} pub_t;

static aos_zbm_config_t s_cfg;
static bool s_cfg_read, s_running;
static volatile int s_state;
static volatile uint32_t s_states, s_commands;
static volatile int s_ndev, s_nent;
static pub_t *s_pub;                        /* AOS_ZB_DEVICES_MAX of them, PSRAM */
static aos_zigbee_dev_t *s_devs;            /* the copy read each second, PSRAM */
static uint32_t s_connects = UINT32_MAX;

static void cfg_read(void)
{
    if (s_cfg_read) return;
    s_cfg_read = true;
    int32_t v = 0;
    s_cfg.on = aos_hal_pref_get_i32(PREF_ON, &v) && v;
    if (!aos_hal_pref_get_str(PREF_BASE, s_cfg.base, sizeof s_cfg.base) || !s_cfg.base[0])
        snprintf(s_cfg.base, sizeof s_cfg.base, "p4os/zigbee");
    if (!aos_hal_pref_get_str(PREF_DISC, s_cfg.disc, sizeof s_cfg.disc) || !s_cfg.disc[0])
        snprintf(s_cfg.disc, sizeof s_cfg.disc, "homeassistant");
}

void aos_zbm_config(aos_zbm_config_t *out)
{
    cfg_read();
    *out = s_cfg;
}

void aos_zbm_info(aos_zbm_info_t *out)
{
    out->state = s_cfg.on ? s_state : AOS_ZBM_OFF;
    out->devices = s_ndev;
    out->entities = s_nent;
    out->states = s_states;
    out->commands = s_commands;
}

/* "0x00124b001234abcd", as Zigbee2MQTT and Home Assistant write an IEEE
 * (most significant byte first; the board keeps it as on the air) */
static void ieee_id(const uint8_t ieee[8], char out[19])
{
    snprintf(out, 19, "0x%02x%02x%02x%02x%02x%02x%02x%02x", ieee[7], ieee[6], ieee[5], ieee[4], ieee[3], ieee[2],
             ieee[1], ieee[0]);
}

static bool id_ieee(const char *s, size_t n, uint8_t ieee[8])
{
    if (n != 18 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return false;
    for (int i = 0; i < 8; i++) {
        char b[3] = { s[2 + 2 * i], s[3 + 2 * i], 0 };
        if (!isxdigit((unsigned char)b[0]) || !isxdigit((unsigned char)b[1])) return false;
        ieee[7 - i] = (uint8_t)strtoul(b, NULL, 16);
    }
    return true;
}

/* a topic level must not carry the base's own '/' twice, '+' or '#' */
static bool base_ok(const char *b)
{
    if (!b[0] || b[0] == '/' || b[strlen(b) - 1] == '/') return false;
    for (const char *c = b; *c; c++)
        if (*c == '+' || *c == '#' || *c == ' ' || (unsigned char)*c < 0x20) return false;
    return true;
}

static void start_thread(void);

bool aos_zbm_set_config(const aos_zbm_config_t *c)
{
    cfg_read();
    if (!base_ok(c->base) || !base_ok(c->disc)) return false;
    bool topics = strcmp(c->base, s_cfg.base) || strcmp(c->disc, s_cfg.disc);
    s_cfg = *c;
    aos_hal_pref_set_i32(PREF_ON, c->on);
    aos_hal_pref_set_str(PREF_BASE, c->base);
    aos_hal_pref_set_str(PREF_DISC, c->disc);
    if (topics) s_connects = UINT32_MAX;     /* everything again, under the new topics */
    if (!c->on && !aos_mqtt_device_on()) aos_mqtt_availability(false);
    if (c->on) start_thread();
    return true;
}

/* ---- the commands, on the MQTT service's thread ---- */

static void on_message(const char *topic, const uint8_t *payload, size_t len)
{
    if (!s_cfg.on) return;
    size_t bl = strlen(s_cfg.base);
    if (strncmp(topic, s_cfg.base, bl) || topic[bl] != '/') return;
    const char *id = topic + bl + 1, *slash = strchr(id, '/');
    uint8_t ieee[8];
    if (!slash || strncmp(slash, "/set/", 5) || !id_ieee(id, (size_t)(slash - id), ieee)) return;
    const char *key = slash + 5;
    char p[16] = "";
    size_t n = len < sizeof p - 1 ? len : sizeof p - 1;
    memcpy(p, payload, n);
    p[n] = 0;
    bool ok = false;
    if (key[0] == 'l' && isdigit((unsigned char)key[1])) {
        int ep = atoi(key + 1), cmd = !strcasecmp(p, "ON") ? 1 : !strcasecmp(p, "OFF") ? 0 : !strcasecmp(p, "TOGGLE") ? 2 : -1;
        if (ep > 0 && ep < 241 && cmd >= 0) ok = aos_zigbee_onoff(ieee, (uint8_t)ep, cmd);
    } else if (!strncmp(key, "dp", 2) && isdigit((unsigned char)key[2])) {
        /* a Tuya datapoint that is a yes/no (a relay, a child lock) */
        int dp = atoi(key + 2), v = !strcasecmp(p, "ON") ? 1 : !strcasecmp(p, "OFF") ? 0 : -1;
        if (dp > 0 && dp < 256 && v >= 0) ok = aos_zigbee_tuya_dp(ieee, (uint8_t)dp, 1, v);
    } else if (!strncmp(key, "bri", 3) && isdigit((unsigned char)key[3])) {
        int ep = atoi(key + 3), lvl = atoi(p);
        if (ep > 0 && ep < 241 && lvl >= 0 && lvl <= 254) ok = aos_zigbee_level(ieee, (uint8_t)ep, lvl);
    }
    if (ok) s_commands++;
    else aos_hal_log(TAG, "a command not taken: %s = %s", topic, p);
}

/* ---- what a device publishes ---- */

/* its kinds of values and its name: when they change, its configs again */
static uint32_t sig_of(const aos_zigbee_dev_t *d)
{
    uint32_t h = 2166136261u;
#define MIX(x) do { h ^= (uint32_t)(x); h *= 16777619u; } while (0)
    MIX(d->clusters); MIX(d->onoff_eps); MIX(d->level_ep); MIX(d->zone_known ? d->zone_type : 0xFFFF);
    MIX(d->temp != INT16_MIN); MIX(d->hum != 0xFFFF); MIX(d->battery != 0xFF); MIX(d->voltage != 0xFF && d->voltage);
    MIX(d->occupancy != 0xFF); MIX(d->event[0] != 0); MIX(d->nmeas);
    for (int i = 0; i < d->nmeas; i++) MIX((uint32_t)d->meas[i].cluster << 16 | d->meas[i].attr);
    for (int i = 0; i < d->ndp; i++) MIX(d->dps[i].dp << 8 | d->dps[i].type);
    for (const char *c = d->name; *c; c++) MIX(*c);
    for (const char *c = d->model; *c; c++) MIX(*c);
#undef MIX
    return h;
}

static bool meas_value(const aos_zigbee_dev_t *d, const aos_zigbee_meas_t *m, const char **name, char *num, size_t nn,
                       char *unit, size_t un)
{
    char text[40];
    if (aos_zigbee_meas_hidden(m->cluster, m->attr) || !aos_zigbee_meas_text(d, m, name, text, sizeof text)) return false;
    /* "430 ppm", "21,5 °C": the number, with a point, and its unit */
    char *sp = strchr(text, ' ');
    if (sp) *sp = 0;
    for (char *c = text; *c; c++) if (*c == ',') *c = '.';
    char *end;
    strtod(text, &end);
    if (end == text || *end) return false;
    snprintf(num, nn, "%.15s", text);
    snprintf(unit, un, "%.11s", sp ? sp + 1 : "");
    return true;
}

/* A Tuya datapoint as the card's table names it (aos_zigbee_dp_text):
 * a number with its unit, a yes/no, or a word. kind 0 nothing, 1 number,
 * 2 yes/no, 3 text */
static int dp_value(const aos_zigbee_dev_t *d, const aos_zigbee_dp_t *q, char *name, size_t nn, char *val, size_t vn,
                    char *unit, size_t un)
{
    char text[40];
    bool is_bool = false;
    if (!aos_zigbee_dp_text(d, q, name, nn, text, sizeof text, &is_bool)) return 0;
    unit[0] = 0;
    if (is_bool || q->type == 1) {
        snprintf(val, vn, "%s", q->v ? "ON" : "OFF");
        return 2;
    }
    char num[24];
    snprintf(num, sizeof num, "%.23s", text);
    char *sp = strchr(num, ' ');
    if (sp) *sp = 0;
    for (char *c = num; *c; c++) if (*c == ',') *c = '.';
    char *end;
    strtod(num, &end);
    if (end != num && !*end) {
        snprintf(val, vn, "%s", num);
        if (sp && strchr(text, ' ')) snprintf(unit, un, "%.11s", strchr(text, ' ') + 1);
        return 1;
    }
    /* a word: quoted, without what would break the JSON */
    size_t k = 0;
    for (const char *c = text; *c && k + 1 < vn; c++) if (*c != '"' && *c != '\\') val[k++] = *c;
    val[k] = 0;
    return 3;
}

/* Home Assistant's device class from a value's unit and name, or NULL */
static const char *dev_class(const char *unit, const char *name)
{
    if (!strcmp(unit, "°C") || !strcmp(unit, "°F")) return "temperature";
    if (!strcmp(unit, "lx")) return "illuminance";
    if (!strcmp(unit, "W")) return "power";
    if (!strcmp(unit, "V")) return "voltage";
    if (!strcmp(unit, "A") || !strcmp(unit, "mA")) return "current";
    if (!strcmp(unit, "kWh") || !strcmp(unit, "Wh")) return "energy";
    if (!strcmp(unit, "hPa") || !strcmp(unit, "kPa")) return "pressure";
    if (!strcmp(unit, "ppm") && (strstr(name, "CO2") || strstr(name, "co2"))) return "carbon_dioxide";
    if (!strcmp(unit, "%")) {
        /* the name is in the board's language: humidity and battery in the
         * five ("humedad", "humidity", "Feuchte", "umidità", "umidade";
         * "batería", "Batterie", "bateria", "Akku") */
        char low[40];
        size_t k = 0;
        for (; name[k] && k + 1 < sizeof low; k++) low[k] = (char)((name[k] >= 'A' && name[k] <= 'Z') ? name[k] + 32 : name[k]);
        low[k] = 0;
        if (strstr(low, "hum") || strstr(low, "umid") || strstr(low, "feucht")) return "humidity";
        if (strstr(low, "bat") || strstr(low, "akku")) return "battery";
    }
    return NULL;
}

/* A ZCL value's device class by its cluster (and attribute), whatever the
 * language of its name */
static const char *cluster_class(uint16_t cl, uint16_t attr)
{
    switch (cl) {
    case 0x0402: return "temperature";
    case 0x0405: return "humidity";
    case 0x0403: return "pressure";
    case 0x0400: return "illuminance";
    case 0x040D: return "carbon_dioxide";
    case 0x042A: return "pm25";
    case 0x0702: return "energy";
    case 0x0B04: return attr == 0x050B ? "power" : attr == 0x0505 ? "voltage" : attr == 0x0508 ? "current" : NULL;
    default: return NULL;
    }
}

/* the device's state: every value it has, as Home Assistant's templates read them */
static int state_json(const aos_zigbee_dev_t *d, char *o, size_t n)
{
    int k = snprintf(o, n, "{\"linkquality\":%d", d->rssi);
#define ADD(...) do { if (k < (int)n) k += snprintf(o + k, n - (size_t)k, __VA_ARGS__); } while (0)
    if (d->temp != INT16_MIN) ADD(",\"temperature\":%.2f", d->temp / 100.0);
    if (d->hum != 0xFFFF) ADD(",\"humidity\":%.1f", d->hum / 100.0);
    if (d->battery != 0xFF) ADD(",\"battery\":%d", d->battery / 2);
    if (d->voltage != 0xFF && d->voltage) ADD(",\"voltage\":%.1f", d->voltage / 10.0);
    if (d->occupancy != 0xFF) ADD(",\"occupancy\":%s", d->occupancy & 1 ? "true" : "false");
    if (d->zone_known) {
        ADD(",\"alarm\":%s", d->zone_status & 1 ? "true" : "false");
        ADD(",\"battery_low\":%s", d->zone_status & 8 ? "true" : "false");
    }
    for (int i = 0; i < d->neps && i < 4; i++)
        if (d->onoff_eps & (1 << i) && d->onoff_known & (1 << i))
            ADD(",\"state_l%d\":\"%s\"", d->eps_list[i], d->onoff & (1 << i) ? "ON" : "OFF");
    if (d->level_ep && d->level != 0xFF) ADD(",\"brightness\":%d", d->level);
    if (d->event[0]) ADD(",\"action\":\"%.38s\"", d->event);
    for (int i = 0; i < d->nmeas; i++) {
        const char *name;
        char num[16], unit[12];
        if (meas_value(d, &d->meas[i], &name, num, sizeof num, unit, sizeof unit))
            ADD(",\"m%04x_%04x\":%s", d->meas[i].cluster, d->meas[i].attr, num);
    }
    for (int i = 0; i < d->ndp; i++) {
        char name[32], val[40], unit[12];
        int kind = dp_value(d, &d->dps[i], name, sizeof name, val, sizeof val, unit, sizeof unit);
        if (kind == 1) ADD(",\"dp%d\":%s", d->dps[i].dp, val);
        else if (kind) ADD(",\"dp%d\":\"%s\"", d->dps[i].dp, val);
    }
    ADD("}");
#undef ADD
    return k;
}

static uint32_t hash_of(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; }
    return h;
}

static const char *dev_name(const aos_zigbee_dev_t *d, char *buf, size_t n)
{
    if (d->name[0]) return d->name;
    if (d->model[0]) return d->model;
    ieee_id(d->ieee, buf);
    (void)n;
    return buf;
}

/* The device's configs, each one an entity: its list (component, what,
 * the entity's name, and the rest of its JSON). Built every time, cheap. */
typedef struct { char comp[16], what[24], name[40], rest[260]; } ent_t;

static int entities(const aos_zigbee_dev_t *d, ent_t *e, int max)
{
    int n = 0;
#define ENT(c, w, nm, ...) do { if (n < max) { snprintf(e[n].comp, sizeof e[n].comp, "%s", c); \
    snprintf(e[n].what, sizeof e[n].what, "%s", w); snprintf(e[n].name, sizeof e[n].name, "%s", nm); \
    snprintf(e[n].rest, sizeof e[n].rest, __VA_ARGS__); n++; } } while (0)
    if (d->temp != INT16_MIN)
        ENT("sensor", "temperature", _("Temperatura"), "\"val_tpl\":\"{{value_json.temperature}}\",\"dev_cla\":\"temperature\",\"unit_of_meas\":\"°C\",\"stat_cla\":\"measurement\"");
    if (d->hum != 0xFFFF)
        ENT("sensor", "humidity", _("Humedad"), "\"val_tpl\":\"{{value_json.humidity}}\",\"dev_cla\":\"humidity\",\"unit_of_meas\":\"%%\",\"stat_cla\":\"measurement\"");
    if (d->battery != 0xFF)
        ENT("sensor", "battery", _("Batería"), "\"val_tpl\":\"{{value_json.battery}}\",\"dev_cla\":\"battery\",\"unit_of_meas\":\"%%\",\"ent_cat\":\"diagnostic\"");
    if (d->voltage != 0xFF && d->voltage)
        ENT("sensor", "voltage", _("Tensión"), "\"val_tpl\":\"{{value_json.voltage}}\",\"dev_cla\":\"voltage\",\"unit_of_meas\":\"V\",\"ent_cat\":\"diagnostic\"");
    if (d->occupancy != 0xFF)
        ENT("binary_sensor", "occupancy", _("Presencia"), "\"val_tpl\":\"{{value_json.occupancy}}\",\"pl_on\":true,\"pl_off\":false,\"dev_cla\":\"occupancy\"");
    if (d->zone_known) {
        const char *cla = d->zone_type == 0x0015 ? "door" : d->zone_type == 0x000d ? "motion" : d->zone_type == 0x002a ? "moisture"
                        : d->zone_type == 0x0028 ? "smoke" : d->zone_type == 0x002b ? "gas" : "safety";
        const char *nm = d->zone_type == 0x0015 ? _("Puerta") : d->zone_type == 0x000d ? _("Movimiento") : d->zone_type == 0x002a ? _("Agua")
                       : d->zone_type == 0x0028 ? _("Humo") : d->zone_type == 0x002b ? _("Gas") : _("Alarma");
        ENT("binary_sensor", "alarm", nm, "\"val_tpl\":\"{{value_json.alarm}}\",\"pl_on\":true,\"pl_off\":false,\"dev_cla\":\"%s\"", cla);
        ENT("binary_sensor", "battery_low", _("Batería baja"), "\"val_tpl\":\"{{value_json.battery_low}}\",\"pl_on\":true,\"pl_off\":false,\"dev_cla\":\"battery\",\"ent_cat\":\"diagnostic\"");
    }
    int outs = 0;
    for (int i = 0; i < d->neps && i < 4; i++) if (d->onoff_eps & (1 << i)) outs++;
    for (int i = 0, k = 0; i < d->neps && i < 4; i++) {
        if (!(d->onoff_eps & (1 << i))) continue;
        int ep = d->eps_list[i];
        char w[24], nm[40];
        snprintf(w, sizeof w, "l%d", ep);
        if (outs > 1) snprintf(nm, sizeof nm, _("Salida %d"), ++k);
        else snprintf(nm, sizeof nm, "%s", ep == d->level_ep ? _("Luz") : _("Salida"));
        if (ep == d->level_ep)
            ENT("light", w, nm, "\"cmd_t\":\"~/set/l%d\",\"stat_val_tpl\":\"{{value_json.state_l%d}}\",\"bri_cmd_t\":\"~/set/bri%d\",\"bri_stat_t\":\"~\",\"bri_val_tpl\":\"{{value_json.brightness}}\",\"bri_scl\":254",
                ep, ep, ep);
        else
            ENT("switch", w, nm, "\"cmd_t\":\"~/set/l%d\",\"val_tpl\":\"{{value_json.state_l%d}}\"", ep, ep);
    }
    if (d->event[0])
        ENT("sensor", "action", _("Acción"), "\"val_tpl\":\"{{value_json.action}}\",\"ic\":\"mdi:gesture-tap-button\"");
    for (int i = 0; i < d->nmeas; i++) {
        const char *name;
        char num[16], unit[12], w[24];
        if (!meas_value(d, &d->meas[i], &name, num, sizeof num, unit, sizeof unit)) continue;
        snprintf(w, sizeof w, "m%04x_%04x", d->meas[i].cluster, d->meas[i].attr);
        const char *cla = cluster_class(d->meas[i].cluster, d->meas[i].attr);
        char extra[48] = "";
        if (cla) snprintf(extra, sizeof extra, ",\"dev_cla\":\"%s\"", cla);
        /* energy is a total that only grows, as Home Assistant's energy panel wants it */
        const char *stc = cla && !strcmp(cla, "energy") ? "total_increasing" : "measurement";
        ENT("sensor", w, name ? name : w, "\"val_tpl\":\"{{value_json.%s}}\",\"unit_of_meas\":\"%s\",\"stat_cla\":\"%s\"%s", w,
            unit, stc, extra);
    }
    for (int i = 0; i < d->ndp; i++) {
        char name[32], val[40], unit[12], w[24];
        int kind = dp_value(d, &d->dps[i], name, sizeof name, val, sizeof val, unit, sizeof unit);
        if (!kind) continue;
        int dp = d->dps[i].dp;
        snprintf(w, sizeof w, "dp%d", dp);
        if (name[0] >= 'a' && name[0] <= 'z') name[0] = (char)(name[0] - 32);     /* "Temperatura" */
        if (kind == 2)
            ENT("switch", w, name, "\"cmd_t\":\"~/set/dp%d\",\"val_tpl\":\"{{value_json.dp%d}}\"", dp, dp);
        else if (kind == 1) {
            const char *cla = dev_class(unit, name);
            char extra[48] = "";
            if (cla) snprintf(extra, sizeof extra, ",\"dev_cla\":\"%s\"", cla);
            ENT("sensor", w, name, "\"val_tpl\":\"{{value_json.dp%d}}\",\"unit_of_meas\":\"%s\",\"stat_cla\":\"measurement\"%s",
                dp, unit, extra);
        } else
            ENT("sensor", w, name, "\"val_tpl\":\"{{value_json.dp%d}}\"", dp);
    }
    ENT("sensor", "linkquality", _("Señal"), "\"val_tpl\":\"{{value_json.linkquality}}\",\"dev_cla\":\"signal_strength\",\"unit_of_meas\":\"dBm\",\"ent_cat\":\"diagnostic\"");
#undef ENT
    return n;
}

static bool publish_config(const aos_zigbee_dev_t *d, const ent_t *e)
{
    char id[19], topic[128], buf[AOS_MQTT_PUB_MAX + 1], nb[19];
    ieee_id(d->ieee, id);
    snprintf(topic, sizeof topic, "%s/%s/p4os_%s/%s/config", s_cfg.disc, e->comp, id, e->what);
    bool stat_in_rest = strstr(e->rest, "\"stat_t\"") != NULL;
    char vendor[33] = "", model[33] = "", desc[48] = "";
    bool known = aos_zigbee_ident(d, vendor, sizeof vendor, model, sizeof model, desc, sizeof desc);
    /* the device's name in Home Assistant: the user's, else what the table
     * says it is ("Tuya RSH-HS06"), else its model or its address */
    char dn[72];
    if (d->name[0]) snprintf(dn, sizeof dn, "%s", d->name);
    else if (known && model[0]) snprintf(dn, sizeof dn, "%s %s", vendor, model);
    else snprintf(dn, sizeof dn, "%s", dev_name(d, nb, sizeof nb));
    int k = snprintf(buf, sizeof buf,
                     "{\"~\":\"%s/%s\",\"name\":\"%s\",\"uniq_id\":\"p4os_%s_%s\",\"avty_t\":\"%s\",%s%s,"
                     "\"dev\":{\"ids\":[\"p4os_%s\"],\"name\":\"%.32s\",\"mf\":\"%.32s\",\"mdl\":\"%.32s\"}}",
                     s_cfg.base, id, e->name, id, e->what, aos_mqtt_avail_topic(), stat_in_rest ? "" : "\"stat_t\":\"~\",", e->rest, id,
                     dn, known && vendor[0] ? vendor : d->manuf[0] ? d->manuf : "Zigbee",
                     known && model[0] ? model : d->model[0] ? d->model : "?");
    if (k <= 0 || k > AOS_MQTT_PUB_MAX) {
        aos_hal_log(TAG, "%s: its config does not fit (%d bytes)", topic, k);
        return true;                    /* skipped, not retried */
    }
    return aos_mqtt_publish(topic, buf, 1, true);
}

static void unpublish(pub_t *p)
{
    char id[19], topic[128];
    ieee_id(p->ieee, id);
    for (int i = 0; i < p->nent; i++) {
        char comp[16];
        const char *sl = strchr(p->ent[i], '/');
        if (!sl) continue;
        snprintf(comp, sizeof comp, "%.*s", (int)(sl - p->ent[i]), p->ent[i]);
        snprintf(topic, sizeof topic, "%s/%s/p4os_%s/%s/config", s_cfg.disc, comp, id, sl + 1);
        aos_mqtt_publish_len(topic, "", 0, 1, true);
    }
    snprintf(topic, sizeof topic, "%s/%s", s_cfg.base, id);
    aos_mqtt_publish_len(topic, "", 0, 1, true);
    memset(p, 0, sizeof *p);
}

/* ---- the thread ---- */

static void tick(void)
{
    /* the service first: it is what reads its settings (a boot with the
     * bridge on and the MQTT app never opened found "no broker" for ever) */
    aos_mqtt_start();
    aos_mqtt_config_t mc;
    aos_mqtt_config(&mc);
    if (!mc.host[0] || !mc.enabled) { s_state = AOS_ZBM_NO_BROKER; return; }
    aos_mqtt_availability(true);        /* the last will: "offline" in Home Assistant when the board goes */
    if (aos_mqtt_state() != AOS_MQTT_CONNECTED) { s_state = AOS_ZBM_WAITING; return; }
    aos_zigbee_info_t z;
    aos_zigbee_info(&z);
    if (z.state != AOS_ZB_FORMED) { s_state = AOS_ZBM_NO_NETWORK; return; }
    s_state = AOS_ZBM_ON;

    char topic[128];
    aos_mqtt_stats_t st;
    aos_mqtt_stats(&st);
    if (st.connects != s_connects) {
        /* a new session (or new topics): announce, subscribe, all again */
        snprintf(topic, sizeof topic, "%s/bridge/state", s_cfg.base);
        if (!aos_mqtt_publish(topic, "online", 1, true)) return;
        snprintf(topic, sizeof topic, "%s/+/set/#", s_cfg.base);
        aos_mqtt_subscribe(topic, 0);
        s_connects = st.connects;
        for (int i = 0; i < AOS_ZB_DEVICES_MAX; i++) if (s_pub[i].used) { s_pub[i].next = 0; s_pub[i].state_hash = 0; }
        aos_hal_log(TAG, "publishing the Zigbee devices on %s (discovery under %s)", s_cfg.base, s_cfg.disc);
    }

    int n = aos_zigbee_devices(s_devs, AOS_ZB_DEVICES_MAX);
    /* the ones that left: emptied */
    for (int i = 0; i < AOS_ZB_DEVICES_MAX; i++) {
        if (!s_pub[i].used) continue;
        bool there = false;
        for (int k = 0; k < n && !there; k++) there = !memcmp(s_devs[k].ieee, s_pub[i].ieee, 8) && s_devs[k].step != AOS_ZB_DEV_LEFT;
        if (!there) unpublish(&s_pub[i]);
    }
    static ent_t ent[MAX_ENT];
    static char js[AOS_MQTT_PUB_MAX + 1];
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    int ndev = 0, nent = 0;
    for (int k = 0; k < n; k++) {
        const aos_zigbee_dev_t *d = &s_devs[k];
        if (d->step != AOS_ZB_DEV_DONE) continue;
        pub_t *p = NULL;
        for (int i = 0; i < AOS_ZB_DEVICES_MAX && !p; i++) if (s_pub[i].used && !memcmp(s_pub[i].ieee, d->ieee, 8)) p = &s_pub[i];
        for (int i = 0; i < AOS_ZB_DEVICES_MAX && !p; i++)
            if (!s_pub[i].used) { p = &s_pub[i]; memset(p, 0, sizeof *p); p->used = true; memcpy(p->ieee, d->ieee, 8); }
        if (!p) break;
        ndev++;
        uint32_t sig = sig_of(d);
        if (sig != p->sig) { p->sig = sig; p->next = 0; }
        int ne = entities(d, ent, MAX_ENT);
        /* configs first: a state Home Assistant has no entity for yet is lost on it */
        while (p->next >= 0 && p->next < ne) {
            if (!publish_config(d, &ent[p->next])) return;          /* the queue is full: next second */
            snprintf(p->ent[p->next], sizeof p->ent[0], "%s/%s", ent[p->next].comp, ent[p->next].what);
            p->next++;
            if (p->next > p->nent) p->nent = p->next;
        }
        if (p->next >= ne) p->next = -1;
        nent += ne;
        state_json(d, js, sizeof js);
        uint32_t h = hash_of(js);
        if (h != p->state_hash || now - p->state_ms > STATE_EVERY_MS) {
            char id[19];
            ieee_id(d->ieee, id);
            snprintf(topic, sizeof topic, "%s/%s", s_cfg.base, id);
            if (!aos_mqtt_publish(topic, js, 0, true)) return;
            p->state_hash = h;
            p->state_ms = now;
            s_states++;
        }
    }
    s_ndev = ndev;
    s_nent = nent;
}

static void thread(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_cfg.on) tick();
        else s_state = AOS_ZBM_OFF;
        aos_hal_sleep_ms(TICK_MS);
    }
}

static void start_thread(void)
{
    if (s_running) return;
    s_pub = calloc(AOS_ZB_DEVICES_MAX, sizeof *s_pub);             /* PSRAM: over 1 KB */
    s_devs = calloc(AOS_ZB_DEVICES_MAX, sizeof *s_devs);
    if (!s_pub || !s_devs) {
        free(s_pub); free(s_devs);
        s_pub = NULL; s_devs = NULL;
        aos_hal_log(TAG, "no memory for the bridge");
        return;
    }
    aos_mqtt_add_handler(on_message);
    s_running = aos_hal_thread_start("zb_mqtt", thread, NULL, 8192, 2);
    if (!s_running) aos_hal_log(TAG, "no thread for the bridge");
}

void aos_zbm_boot(void)
{
    cfg_read();
    if (s_cfg.on) start_thread();
}
