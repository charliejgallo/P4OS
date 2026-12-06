/*
 * P4OS - USB analyser: a device's report on the card.
 *
 * <card>/analizador_usb/<vid>-<pid>_<serial or address>.txt and .json, the
 * same device always to the same name. Both carry the same: who it is, how
 * it hangs (port, hub, speed, power, what the system does with it), every
 * descriptor with its fields and what each means (in the language of the
 * screen when it was saved), the raw bytes, the strings in every language,
 * and each HID interface's report descriptor taken apart. The portal's page
 * (web/analizador_usb.js) reads the JSON.
 *
 * Written through a small buffer straight to the file: a webcam's report is
 * tens of KB and nothing of it needs to be whole in memory.
 */
#include "usa.h"

#include "aos_i18n.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

typedef struct {
    FILE *f;
    char buf[2048];
    int n;
    bool err;
} wr_t;

static void wflush(wr_t *w)
{
    if (w->n && w->f && fwrite(w->buf, 1, (size_t)w->n, w->f) != (size_t)w->n) w->err = true;
    w->n = 0;
}

static void wputs(wr_t *w, const char *s)
{
    while (*s) {
        if (w->n == (int)sizeof w->buf) wflush(w);
        w->buf[w->n++] = *s++;
    }
}

static void wprintf(wr_t *w, const char *fmt, ...)
{
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    wputs(w, tmp);
}

/* a JSON string, quotes included */
static void wjs(wr_t *w, const char *s)
{
    wputs(w, "\"");
    char e[8];
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            e[0] = '\\';
            e[1] = (char)c;
            e[2] = 0;
            wputs(w, e);
        } else if (c < 0x20) {
            snprintf(e, sizeof e, "\\u%04x", c);
            wputs(w, e);
        } else {
            e[0] = (char)c;
            e[1] = 0;
            wputs(w, e);
        }
    }
    wputs(w, "\"");
}

static void whex(wr_t *w, const uint8_t *p, int n)
{
    char b[4];
    for (int i = 0; i < n; i++) {
        snprintf(b, sizeof b, i ? " %02X" : "%02X", p[i]);
        wputs(w, b);
    }
}

const char *usa_report_dir(void)
{
    static char dir[96];
    const char *sd = aos_hal_path_sd_root();
    if (!sd) return NULL;
    snprintf(dir, sizeof dir, "%s/analizador_usb", sd);
    mkdir(dir, 0777);
    return dir;
}

static void slug(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (; *in && o + 1 < cap; in++) {
        char c = *in;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') out[o++] = c;
        else if (c >= 'A' && c <= 'Z') out[o++] = (char)(c - 'A' + 'a');
        else if (o && out[o - 1] != '_') out[o++] = '_';
    }
    while (o && out[o - 1] == '_') o--;
    out[o] = 0;
}

static void when(char *out, size_t cap)
{
    if (!aos_hal_time_is_valid()) {
        out[0] = 0;
        return;
    }
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(out, cap, "%04d-%02d-%02d %02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
}

typedef struct {
    wr_t *w;
    bool json;
    int nf;
    int depth;
} fx_t;

static void field_txt(void *ud, const usa_field_t *f)
{
    fx_t *x = ud;
    wprintf(x->w, "%*s%-24s %-16s %s\n", x->depth * 2 + 4, "", f->name, f->value, f->meaning);
}

static void field_json(void *ud, const usa_field_t *f)
{
    fx_t *x = ud;
    wputs(x->w, x->nf++ ? ",\n      {\"name\": " : "\n      {\"name\": ");
    wjs(x->w, f->name);
    wputs(x->w, ", \"value\": ");
    wjs(x->w, f->value);
    wputs(x->w, ", \"meaning\": ");
    wjs(x->w, f->meaning);
    wputs(x->w, "}");
}

static void summary_lines(const usa_detail_t *d, char lines[][200], const char *names[], int *n)
{
    const usa_dev_t *v = &d->info;
    char a[96];
    int k = 0;
    names[k] = _("Fabricante");
    snprintf(lines[k++], 200, "%s", v->vendor[0] ? v->vendor : v->d.vendor);
    names[k] = _("Producto");
    snprintf(lines[k++], 200, "%s", v->product[0] ? v->product : v->d.product);
    names[k] = _("N.º de serie");
    snprintf(lines[k++], 200, "%s", v->serial);
    names[k] = "VID:PID";
    snprintf(lines[k++], 200, "%04X:%04X", v->d.vid, v->d.pid);
    names[k] = _("Velocidad");
    snprintf(lines[k++], 200, "%s", usa_speed_name(v->d.speed));
    names[k] = _("Puerto");
    if (v->d.hub_port) snprintf(lines[k++], 200, _("puerto %d del hub en los %s"), v->d.hub_port, usa_port_name(v->d.port));
    else snprintf(lines[k++], 200, _("directo en los %s"), usa_port_name(v->d.port));
    names[k] = _("Dirección");
    snprintf(lines[k++], 200, "%d", v->d.addr);
    names[k] = _("Clase");
    uint8_t cls = d->dev_len >= 7 ? d->dev[4] : v->d.cls;
    usa_class_text(cls ? cls : v->d.cls, cls ? d->dev[5] : v->d.sub, cls ? d->dev[6] : 0, a, sizeof a);
    snprintf(lines[k++], 200, "%s", a);
    names[k] = _("Consumo");
    usa_dev_t pv = *v;
    for (int i = 0; i < d->ncfg; i++)
        if (d->cfg[i][5] == d->active || i == 0) {
            pv.max_ma = (uint16_t)(d->cfg[i][8] * 2);
            pv.self_powered = d->cfg[i][7] & 0x40;
            pv.has_power = true;
        }
    usa_power_text(&pv, lines[k++], 200, NULL);
    names[k] = _("Uso");
    if (v->system) {
        usa_uses_text(v->uses, a, sizeof a);
        snprintf(lines[k++], 200, _("lo usa el sistema: %s"), a);
    } else snprintf(lines[k++], 200, "%s", _("libre"));
    *n = k;
}

static bool write_txt(const usa_detail_t *d, const char *path, const usa_node_t *nodes, int nn, char *big, int bigcap)
{
    wr_t w = { .f = fopen(path, "w") };
    if (!w.f) return false;
    char t[32], title[200];
    when(t, sizeof t);
    wprintf(&w, "%s%s%s\n\n", _("Analizador USB de P4OS"), t[0] ? " · " : "", t);
    if (d->light) wprintf(&w, "%s\n\n", _("Lo que leyó el host al conectarlo, sin pedirle nada al dispositivo: la configuración en uso y los textos que guardó."));
    char lines[12][200];
    const char *names[12];
    int n;
    summary_lines(d, lines, names, &n);
    for (int i = 0; i < n; i++) wprintf(&w, "%-14s %s\n", names[i], lines[i]);

    wprintf(&w, "\n== %s ==\n", _("Descriptores"));
    for (int i = 0; i < nn; i++) {
        const usa_node_t *nd = &nodes[i];
        usa_node_title(d, nd, title, sizeof title);
        wprintf(&w, "\n%*s%s\n", nd->depth * 2, "", title);
        fx_t x = { &w, false, 0, nd->depth };
        usa_node_fields(d, nd, field_txt, &x);
        wprintf(&w, "%*s", nd->depth * 2 + 4, "");
        whex(&w, usa_node_bytes(d, nd), nd->len);
        wputs(&w, "\n");
    }

    wprintf(&w, "\n== %s ==\n", _("Textos"));
    for (int i = 0; i < d->nlangs; i++) wprintf(&w, "%s 0x%04X\n", usa_lang_name(d->langs[i]), d->langs[i]);
    for (int i = 0; i < d->nstr; i++)
        wprintf(&w, "%3u  %04X  %s\n", d->str[i].index, d->str[i].lang, d->str[i].text);

    for (int i = 0; i < d->nhid; i++) {
        const usa_hidif_t *h = &d->hid[i];
        wprintf(&w, "\n== HID: %s %d ==\n", _("interfaz"), h->intf);
        if (!h->rd) {
            wprintf(&w, "%s\n", usa_result_text(h->rd_err));
            continue;
        }
        usa_hid_listing(h->rd, h->rd_len, big, bigcap);
        wputs(&w, big);
        wputs(&w, "\n\n");
        usa_hparse_t *hp = usa_alloc(sizeof *hp);
        if (hp) {
            usa_hid_parse(h->rd, h->rd_len, hp);
            usa_hid_fields_text(hp, big, bigcap);
            wputs(&w, big);
            wputs(&w, "\n");
            usa_free(hp);
        }
    }
    wflush(&w);
    bool ok = !w.err;
    if (fclose(w.f)) ok = false;
    return ok;
}

static bool write_json(const usa_detail_t *d, const char *path, const usa_node_t *nodes, int nn, char *big, int bigcap)
{
    wr_t w = { .f = fopen(path, "w") };
    if (!w.f) return false;
    const usa_dev_t *v = &d->info;
    char t[32], title[200], a[96];
    when(t, sizeof t);
    wputs(&w, "{\n  \"app\": \"" USA_APP_ID "\",\n  \"version\": 1,\n  \"date\": ");
    wjs(&w, t);
    wputs(&w, ",\n  \"device\": {\n    \"address\": ");
    wprintf(&w, "%d, \"port\": \"%s\", \"hub_port\": %d, \"speed\": \"%s\",\n", v->d.addr,
            v->d.port == AOS_HAL_USB_HOST_HEADER ? "21/23" : "25/27", v->d.hub_port,
            v->d.speed == 2 ? "high" : v->d.speed == 1 ? "full" : "low");
    wprintf(&w, "    \"vid\": \"%04X\", \"pid\": \"%04X\",\n    \"vendor\": ", v->d.vid, v->d.pid);
    wjs(&w, v->vendor[0] ? v->vendor : v->d.vendor);
    wputs(&w, ", \"product\": ");
    wjs(&w, v->product[0] ? v->product : v->d.product);
    wputs(&w, ", \"serial\": ");
    wjs(&w, v->serial);
    wputs(&w, ",\n    \"uses\": ");
    wjs(&w, v->uses);
    wprintf(&w, ", \"system\": %s,\n    \"summary\": [", v->system ? "true" : "false");
    char lines[12][200];
    const char *names[12];
    int n;
    summary_lines(d, lines, names, &n);
    for (int i = 0; i < n; i++) {
        wputs(&w, i ? ",\n      [" : "\n      [");
        wjs(&w, names[i]);
        wputs(&w, ", ");
        wjs(&w, lines[i]);
        wputs(&w, "]");
    }
    wputs(&w, "]\n  },\n  \"raw\": {\n    \"device\": \"");
    whex(&w, d->dev, d->dev_len);
    wputs(&w, "\",\n    \"qualifier\": \"");
    whex(&w, d->qual, d->qual_len);
    wputs(&w, "\",\n    \"bos\": \"");
    whex(&w, d->bos, d->bos_len);
    wputs(&w, "\",\n    \"configurations\": [");
    for (int i = 0; i < d->ncfg; i++) {
        wputs(&w, i ? ", \"" : "\"");
        whex(&w, d->cfg[i], d->cfg_len[i]);
        wputs(&w, "\"");
    }
    wprintf(&w, "],\n    \"active\": %d\n  },\n  \"light\": %s,\n  \"languages\": [", d->active, d->light ? "true" : "false");
    for (int i = 0; i < d->nlangs; i++) {
        wprintf(&w, "%s{\"id\": \"%04X\", \"name\": ", i ? ", " : "", d->langs[i]);
        wjs(&w, usa_lang_name(d->langs[i]));
        wputs(&w, "}");
    }
    wputs(&w, "],\n  \"strings\": [");
    for (int i = 0; i < d->nstr; i++) {
        wprintf(&w, "%s\n    {\"index\": %u, \"lang\": \"%04X\", \"text\": ", i ? "," : "", d->str[i].index, d->str[i].lang);
        wjs(&w, d->str[i].text);
        wputs(&w, "}");
    }
    wputs(&w, "],\n  \"tree\": [");
    for (int i = 0; i < nn; i++) {
        const usa_node_t *nd = &nodes[i];
        usa_node_title(d, nd, title, sizeof title);
        wprintf(&w, "%s\n    {\"depth\": %d, \"title\": ", i ? "," : "", nd->depth);
        wjs(&w, title);
        wputs(&w, ", \"raw\": \"");
        whex(&w, usa_node_bytes(d, nd), nd->len);
        wputs(&w, "\", \"fields\": [");
        fx_t x = { &w, true, 0, 0 };
        usa_node_fields(d, nd, field_json, &x);
        wputs(&w, "]}");
    }
    wputs(&w, "],\n  \"hid\": [");
    for (int i = 0; i < d->nhid; i++) {
        const usa_hidif_t *h = &d->hid[i];
        uint32_t app = h->rd ? usa_hid_app_usage(h->rd, h->rd_len) : 0;
        usa_hid_usage_name(app, a, sizeof a);
        wprintf(&w, "%s\n    {\"interface\": %d, \"endpoint\": \"%02X\", \"usage\": ", i ? "," : "", h->intf, h->ep_in);
        wjs(&w, app ? a : "");
        wputs(&w, ", \"raw\": \"");
        if (h->rd) whex(&w, h->rd, h->rd_len);
        wputs(&w, "\", \"items\": ");
        if (h->rd) usa_hid_listing(h->rd, h->rd_len, big, bigcap);
        else snprintf(big, (size_t)bigcap, "%s", usa_result_text(h->rd_err));
        wjs(&w, big);
        wputs(&w, ", \"fields\": ");
        big[0] = 0;
        usa_hparse_t *hp = h->rd ? usa_alloc(sizeof *hp) : NULL;
        if (hp) {
            usa_hid_parse(h->rd, h->rd_len, hp);
            usa_hid_fields_text(hp, big, bigcap);
            usa_free(hp);
        }
        wjs(&w, big);
        wputs(&w, "}");
    }
    (void)title;
    wputs(&w, "]\n}\n");
    wflush(&w);
    bool ok = !w.err;
    if (fclose(w.f)) ok = false;
    return ok;
}

bool usa_report_save(const usa_detail_t *d, bool txt, bool json, char *path, size_t cap)
{
    const char *dir = usa_report_dir();
    if (!dir) return false;
    char name[96], s[48];
    slug(d->info.serial, s, sizeof s);
    if (s[0]) snprintf(name, sizeof name, "%04x-%04x_%s", d->info.d.vid, d->info.d.pid, s);
    else snprintf(name, sizeof name, "%04x-%04x_a%d", d->info.d.vid, d->info.d.pid, d->info.d.addr);
    usa_node_t *nodes = usa_alloc(sizeof(usa_node_t) * 160);
    char *big = usa_alloc(48 * 1024);
    if (!nodes || !big) {
        usa_free(nodes);
        usa_free(big);
        return false;
    }
    int nn = usa_desc_nodes(d, nodes, 160);
    bool ok = true;
    if (txt) {
        snprintf(path, cap, "%s/%s.txt", dir, name);
        ok &= write_txt(d, path, nodes, nn, big, 48 * 1024);
    }
    if (json) {
        snprintf(path, cap, "%s/%s.json", dir, name);
        ok &= write_json(d, path, nodes, nn, big, 48 * 1024);
    }
    usa_free(nodes);
    usa_free(big);
    aos_hal_log("usb_ana", "report %s: %s", name, ok ? "saved" : "failed");
    return ok;
}
