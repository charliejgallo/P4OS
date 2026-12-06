/*
 * P4OS - USB analyser: the descriptors, as a tree of nodes, and each
 * node's fields explained in words.
 *
 * The tree is built from the bytes as they came: the device descriptor,
 * the device qualifier, BOS and its capabilities, and each configuration
 * walked descriptor by descriptor. An interface association (IAD) holds its
 * interfaces; an interface holds what follows it (class descriptors, its
 * endpoints); a class endpoint descriptor hangs from its endpoint. A
 * descriptor whose length does not fit ends the walk there: whatever the
 * device sent is shown, never read past.
 *
 * The class descriptors explained: HID, CDC (header, call management, ACM,
 * union, Ethernet), USB Audio 1 and 2 (control and streaming), USB MIDI,
 * USB Video (control and streaming: terminals, units, formats, frames).
 * Mass storage has none: its interface's subclass and protocol say it all.
 */
#include "usa.h"

#include "aos_i18n.h"
#include "aos_theme.h"

#include <stdio.h>
#include <string.h>

/* ---- names ---- */

const char *usa_class_name(uint8_t cls)
{
    switch (cls) {
    case 0x00: return _("Según cada interfaz");
    case 0x01: return _("Audio");
    case 0x02: return _("Comunicaciones (CDC)");
    case 0x03: return _("HID (teclados, mouse, joysticks)");
    case 0x05: return _("Física");
    case 0x06: return _("Imagen (cámaras de fotos, PTP)");
    case 0x07: return _("Impresora");
    case 0x08: return _("Almacenamiento masivo");
    case 0x09: return _("Hub");
    case 0x0A: return _("Datos de CDC");
    case 0x0B: return _("Tarjeta inteligente");
    case 0x0D: return _("Seguridad de contenido");
    case 0x0E: return _("Video");
    case 0x0F: return _("Salud personal");
    case 0x10: return _("Audio y video");
    case 0x11: return _("Billboard (USB-C)");
    case 0x12: return _("Puente USB-C");
    case 0xDC: return _("Diagnóstico");
    case 0xE0: return _("Inalámbrico (Bluetooth)");
    case 0xEF: return _("Varios (con IAD)");
    case 0xFE: return _("De aplicación (DFU, IrDA, medición)");
    case 0xFF: return _("Del fabricante");
    default:   return _("Desconocida");
    }
}

void usa_class_text(uint8_t cls, uint8_t sub, uint8_t proto, char *out, size_t cap)
{
    const char *s = NULL;
    switch (cls) {
    case 0x01:
        s = sub == 1 ? _("control de audio") : sub == 2 ? _("audio en streaming") : sub == 3 ? _("MIDI") : NULL;
        break;
    case 0x02:
        s = sub == 2 ? _("puerto serie (ACM)") : sub == 6 ? _("red Ethernet (ECM)") : sub == 0x0D ? _("red (NCM)")
          : sub == 0x0E ? _("módem (MBIM)") : sub == 0x0A ? _("red (EEM)") : NULL;
        break;
    case 0x03:
        s = sub == 1 && proto == 1 ? _("teclado de arranque") : sub == 1 && proto == 2 ? _("mouse de arranque")
          : sub == 1 ? _("de arranque") : NULL;
        break;
    case 0x06: s = sub == 1 && proto == 1 ? _("PTP") : NULL; break;
    case 0x07: s = proto == 1 ? _("unidireccional") : proto == 2 ? _("bidireccional") : NULL; break;
    case 0x08:
        s = sub == 6 && proto == 0x50 ? _("SCSI por bulk-only") : sub == 6 && proto == 0x62 ? _("SCSI por UAS")
          : sub == 4 ? _("disquetera (UFI)") : sub == 2 ? _("CD/DVD (MMC-5)") : sub == 6 ? _("SCSI") : NULL;
        break;
    case 0x09:
        s = proto == 0 ? _("Full Speed") : proto == 1 ? _("High Speed, un TT") : proto == 2 ? _("High Speed, un TT por puerto")
          : NULL;
        break;
    case 0x0E:
        s = sub == 1 ? _("control de video") : sub == 2 ? _("video en streaming") : sub == 3 ? _("colección de interfaces")
          : NULL;
        break;
    case 0xE0: s = sub == 1 && proto == 1 ? _("Bluetooth") : NULL; break;
    case 0xEF: s = sub == 2 && proto == 1 ? _("compuesto, con IAD") : NULL; break;
    case 0xFE:
        s = sub == 1 ? _("actualización de firmware (DFU)") : sub == 2 ? _("IrDA") : sub == 3 ? _("medición (USBTMC)") : NULL;
        break;
    case 0xFF:
        s = sub == 0x42 && proto == 1 ? "ADB" : sub == 0x42 && proto == 3 ? "fastboot" : NULL;
        break;
    }
    if (s) snprintf(out, cap, "%s · %s", usa_class_name(cls), s);
    else snprintf(out, cap, "%s", usa_class_name(cls));
}

const char *usa_lang_name(uint16_t lang)
{
    switch (lang) {
    case 0x0000: return _("El que eligió el host");
    case 0x0409: return _("Inglés (EE. UU.)");
    case 0x0809: return _("Inglés (Reino Unido)");
    case 0x040A: return _("Castellano (España, tradicional)");
    case 0x0C0A: return _("Castellano (España)");
    case 0x2C0A: return _("Castellano (Argentina)");
    case 0x080A: return _("Castellano (México)");
    case 0x0407: return _("Alemán");
    case 0x040C: return _("Francés");
    case 0x0410: return _("Italiano");
    case 0x0416: return _("Portugués (Brasil)");
    case 0x0816: return _("Portugués (Portugal)");
    case 0x0411: return _("Japonés");
    case 0x0412: return _("Coreano");
    case 0x0804: return _("Chino simplificado");
    case 0x0404: return _("Chino tradicional");
    case 0x0419: return _("Ruso");
    case 0x0413: return _("Neerlandés");
    case 0x041D: return _("Sueco");
    case 0x0415: return _("Polaco");
    default:     return _("Otro idioma");
    }
}

const char *usa_speed_name(uint8_t speed)
{
    return speed == 2 ? _("High Speed, 480 Mbit/s") : speed == 1 ? _("Full Speed, 12 Mbit/s") : _("Low Speed, 1,5 Mbit/s");
}

const char *usa_port_name(uint8_t port)
{
    return port == AOS_HAL_USB_HOST_HEADER ? _("pines 21/23") : _("pines 25/27");
}

const char *usa_string(const usa_detail_t *d, uint8_t index)
{
    if (!index || !d->str) return NULL;
    for (int i = 0; i < d->nstr; i++)
        if (d->str[i].index == index) return d->str[i].text;
    return NULL;
}

void usa_uses_text(const char *uses, char *out, size_t n)
{
    static const struct { const char *tok, *es; } T[] = {
        { "keyboard", N_("teclado") }, { "mouse", N_("mouse") }, { "gamepad", N_("joystick") },
        { "media keys", N_("teclas multimedia") }, { "system keys", N_("teclas de sistema") }, { "hub", N_("hub") },
        { "disk", N_("disco") }, { "not mounted", N_("sin montar") }, { "MIDI", N_("MIDI") },
        { "serial", N_("puerto serie") }, { "camera", N_("cámara") }, { "speaker", N_("parlante") },
        { "microphone", N_("micrófono") }, { "HID", "HID" },
    };
    size_t o = 0;
    out[0] = 0;
    while (*uses && o + 1 < n) {
        const char *e = strchr(uses, ',');
        size_t l = e ? (size_t)(e - uses) : strlen(uses);
        const char *show = NULL;
        for (size_t i = 0; i < sizeof T / sizeof T[0] && !show; i++)
            if (strlen(T[i].tok) == l && !strncmp(uses, T[i].tok, l)) show = _(T[i].es);
        int w = show ? snprintf(out + o, n - o, "%s%s", o ? ", " : "", show)
                     : snprintf(out + o, n - o, "%s%.*s", o ? ", " : "", (int)l, uses);
        o += w > 0 ? (size_t)w : 0;
        if (o >= n) o = n - 1;
        uses += l;
        while (*uses == ',' || *uses == ' ') uses++;
    }
}

void usa_power_text(const usa_dev_t *v, char *out, size_t cap, lv_color_t *color)
{
    if (color) *color = AOS_C_DIM;
    if (!v->has_power) {
        snprintf(out, cap, "%s", _("Consumo: no se pudo leer"));
        return;
    }
    if (v->self_powered && v->max_ma <= 2) {
        snprintf(out, cap, "%s", _("Tiene fuente propia: no le pide corriente al puerto"));
        return;
    }
    if (!v->d.hub_port) {
        /* a root port: the header's 5 V, as USB 2.0 budgets it */
        snprintf(out, cap, _("Pide %u mA de los 500 mA que da el puerto%s"), (unsigned)v->max_ma,
                 v->self_powered ? _(" (y tiene fuente propia)") : "");
        if (color) *color = v->max_ma > 500 ? AOS_C_RED : AOS_C_GREEN;
    } else if (v->hub_power == 1) {
        /* the hub said it runs on its own supply: 500 mA a port */
        snprintf(out, cap, _("Pide %u mA de los 500 mA que da el hub, que tiene fuente propia%s"), (unsigned)v->max_ma,
                 v->self_powered ? _(" (y tiene fuente propia)") : "");
        if (color) *color = v->max_ma > 500 ? AOS_C_RED : AOS_C_GREEN;
    } else if (v->hub_power == 0) {
        /* a hub on the bus gives 100 mA a port */
        snprintf(out, cap, _("Pide %u mA de los 100 mA que da el hub, que se alimenta del USB%s"), (unsigned)v->max_ma,
                 v->self_powered ? _(" (y tiene fuente propia)") : "");
        if (color) *color = v->max_ma > 100 && !v->self_powered ? AOS_C_RED : AOS_C_GREEN;
    } else {
        snprintf(out, cap, _("Pide %u mA; el hub da 500 mA si tiene fuente, 100 mA si no%s"), (unsigned)v->max_ma,
                 v->self_powered ? _(" (y tiene fuente propia)") : "");
        if (color) *color = v->max_ma > 500 ? AOS_C_RED : v->max_ma > 100 && !v->self_powered ? AOS_C_ORANGE : AOS_C_GREEN;
    }
}

/* ---- the tree ---- */

typedef struct {
    usa_node_t *out;
    int n, max;
} nb_t;

static usa_node_t *add(nb_t *b, uint8_t kind, uint8_t depth, int8_t cfg, int off, int len)
{
    if (b->n >= b->max) return NULL;
    usa_node_t *n = &b->out[b->n++];
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->depth = depth;
    n->cfg = cfg;
    n->off = (uint16_t)off;
    n->len = (uint16_t)len;
    return n;
}

int usa_desc_nodes(const usa_detail_t *d, usa_node_t *out, int max)
{
    nb_t b = { out, 0, max };
    if (!d->dev_len) return 0;
    add(&b, USA_N_DEVICE, 0, -1, 0, d->dev_len);
    if (d->qual_len >= 10) add(&b, USA_N_QUALIFIER, 1, -1, 0, d->qual_len);
    if (d->bos_len >= 5) {
        add(&b, USA_N_BOS, 1, -1, 0, 5);
        for (int o = d->bos[0]; o + 3 <= d->bos_len && d->bos[o] >= 3 && o + d->bos[o] <= d->bos_len; o += d->bos[o])
            add(&b, USA_N_BOSCAP, 2, -1, o, d->bos[o]);
    }
    for (int ci = 0; ci < d->ncfg; ci++) {
        const uint8_t *c = d->cfg[ci];
        int len = d->cfg_len[ci];
        add(&b, USA_N_CONFIG, 1, (int8_t)ci, 0, 9);
        int iad_first = -1, iad_count = 0;
        uint8_t icls = 0, isub = 0, iproto = 0, intf = 0, alt = 0, idepth = 2;
        uint16_t audio_ver = 0, video_ver = 0, cdc_ver = 0;
        bool in_intf = false, after_ep = false;
        for (int o = c[0]; o + 2 <= len && c[o] >= 2 && o + c[o] <= len; o += c[o]) {
            const uint8_t *p = c + o;
            usa_node_t *n = NULL;
            switch (p[1]) {
            case 0x0B:
                n = add(&b, USA_N_IAD, 2, (int8_t)ci, o, p[0]);
                if (p[0] >= 8) {
                    iad_first = p[2];
                    iad_count = p[3];
                    if (p[4] == 0x01) audio_ver = 0;
                    if (p[4] == 0x0E) video_ver = 0;
                }
                break;
            case 0x04:
                if (p[0] < 9) break;
                intf = p[2];
                alt = p[3];
                icls = p[5];
                isub = p[6];
                iproto = p[7];
                idepth = iad_first >= 0 && intf >= iad_first && intf < iad_first + iad_count ? 3 : 2;
                in_intf = true;
                after_ep = false;
                n = add(&b, USA_N_INTERFACE, idepth, (int8_t)ci, o, p[0]);
                break;
            case 0x05:
                n = add(&b, USA_N_ENDPOINT, in_intf ? idepth + 1 : 2, (int8_t)ci, o, p[0]);
                after_ep = true;
                break;
            case 0x21:
                n = add(&b, icls == 0x03 ? USA_N_HID : USA_N_OTHER, in_intf ? idepth + 1 : 2, (int8_t)ci, o, p[0]);
                break;
            case 0x24:
                if (p[0] >= 5 && p[2] == 0x01) {
                    if (icls == 0x01 && isub == 1) audio_ver = (uint16_t)(p[3] | p[4] << 8);
                    if (icls == 0x0E && isub == 1) video_ver = (uint16_t)(p[3] | p[4] << 8);
                }
                if (p[0] >= 5 && icls == 0x02 && p[2] == 0x00) cdc_ver = (uint16_t)(p[3] | p[4] << 8);
                n = add(&b, USA_N_CS_INTF, in_intf ? idepth + 1 : 2, (int8_t)ci, o, p[0]);
                break;
            case 0x25:
                n = add(&b, USA_N_CS_EP, in_intf ? idepth + (after_ep ? 2 : 1) : 2, (int8_t)ci, o, p[0]);
                break;
            default:
                n = add(&b, USA_N_OTHER, in_intf ? idepth + 1 : 2, (int8_t)ci, o, p[0]);
                break;
            }
            if (n) {
                n->icls = icls;
                n->isub = isub;
                n->iproto = iproto;
                n->intf = intf;
                n->alt = alt;
                n->cls_ver = icls == 0x01 ? audio_ver : icls == 0x0E ? video_ver : icls == 0x02 ? cdc_ver : 0;
            }
        }
    }
    return b.n;
}

const uint8_t *usa_node_bytes(const usa_detail_t *d, const usa_node_t *n)
{
    switch (n->kind) {
    case USA_N_DEVICE:    return d->dev;
    case USA_N_QUALIFIER: return d->qual;
    case USA_N_BOS:
    case USA_N_BOSCAP:    return d->bos + n->off;
    default:              return n->cfg >= 0 && n->cfg < d->ncfg ? d->cfg[n->cfg] + n->off : d->dev;
    }
}

static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t u24(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16); }
static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static const char *ep_type_name(uint8_t a)
{
    switch (a & 3) {
    case 0: return _("control");
    case 1: return _("isócrono");
    case 2: return _("bulk");
    default: return _("interrupción");
    }
}

/* the class-specific interface descriptors' names */
static const char *cs_name(const usa_node_t *n, const uint8_t *p)
{
    uint8_t st = n->len >= 3 ? p[2] : 0xFF;
    if (n->icls == 0x02) {
        switch (st) {
        case 0x00: return _("CDC: cabecera");
        case 0x01: return _("CDC: manejo de llamadas");
        case 0x02: return _("CDC: control abstracto (ACM)");
        case 0x06: return _("CDC: unión de interfaces");
        case 0x0F: return _("CDC: red Ethernet");
        case 0x1A: return _("CDC: NCM");
        case 0x1B: return _("CDC: MBIM");
        default:   return _("CDC: descriptor funcional");
        }
    }
    if (n->icls == 0x01 && n->isub == 1) {
        switch (st) {
        case 0x01: return _("Audio: cabecera");
        case 0x02: return _("Audio: terminal de entrada");
        case 0x03: return _("Audio: terminal de salida");
        case 0x04: return _("Audio: mezclador");
        case 0x05: return _("Audio: selector");
        case 0x06: return _("Audio: unidad de controles");
        case 0x07: return n->cls_ver >= 0x0200 ? _("Audio: efecto") : _("Audio: procesamiento");
        case 0x08: return n->cls_ver >= 0x0200 ? _("Audio: procesamiento") : _("Audio: extensión");
        case 0x0A: return _("Audio: fuente de reloj");
        case 0x0B: return _("Audio: selector de reloj");
        case 0x0C: return _("Audio: multiplicador de reloj");
        default:   return _("Audio: descriptor de control");
        }
    }
    if (n->icls == 0x01 && n->isub == 2) {
        switch (st) {
        case 0x01: return _("Audio: streaming general");
        case 0x02: return _("Audio: formato");
        default:   return _("Audio: descriptor de streaming");
        }
    }
    if (n->icls == 0x01 && n->isub == 3) {
        switch (st) {
        case 0x01: return _("MIDI: cabecera");
        case 0x02: return _("MIDI: jack de entrada");
        case 0x03: return _("MIDI: jack de salida");
        case 0x04: return _("MIDI: elemento");
        default:   return _("MIDI: descriptor");
        }
    }
    if (n->icls == 0x0E && n->isub == 1) {
        switch (st) {
        case 0x01: return _("Video: cabecera de control");
        case 0x02: return p[0] >= 6 && u16(p + 4) == 0x0201 ? _("Video: terminal de entrada (cámara)") : _("Video: terminal de entrada");
        case 0x03: return _("Video: terminal de salida");
        case 0x04: return _("Video: selector");
        case 0x05: return _("Video: unidad de procesamiento");
        case 0x06: return _("Video: extensión del fabricante");
        case 0x07: return _("Video: codificador");
        default:   return _("Video: descriptor de control");
        }
    }
    if (n->icls == 0x0E && n->isub == 2) {
        switch (st) {
        case 0x01: return _("Video: cabecera de entrada");
        case 0x02: return _("Video: cabecera de salida");
        case 0x03: return _("Video: foto fija");
        case 0x04: return _("Video: formato sin comprimir");
        case 0x05: return _("Video: cuadro sin comprimir");
        case 0x06: return _("Video: formato MJPEG");
        case 0x07: return _("Video: cuadro MJPEG");
        case 0x0D: return _("Video: color");
        case 0x10: return _("Video: formato por cuadros (H.264...)");
        case 0x11: return _("Video: cuadro por cuadros");
        case 0x13: return _("Video: formato H.264");
        default:   return _("Video: descriptor de streaming");
        }
    }
    return _("Descriptor de la clase");
}

void usa_node_title(const usa_detail_t *d, const usa_node_t *n, char *out, size_t cap)
{
    const uint8_t *p = usa_node_bytes(d, n);
    char cls[96];
    switch (n->kind) {
    case USA_N_DEVICE: {
        uint16_t bcd = n->len >= 4 ? u16(p + 2) : 0;
        snprintf(out, cap, _("Dispositivo · USB %x.%x · %04x:%04x"), bcd >> 8, (bcd >> 4) & 0xF,
                 n->len >= 12 ? u16(p + 8) : 0, n->len >= 12 ? u16(p + 10) : 0);
        break;
    }
    case USA_N_QUALIFIER: snprintf(out, cap, "%s", _("Calificador: cómo sería a la otra velocidad")); break;
    case USA_N_BOS: snprintf(out, cap, _("BOS: %d capacidades del dispositivo"), n->len >= 5 ? p[4] : 0); break;
    case USA_N_BOSCAP: {
        uint8_t t = n->len >= 3 ? p[2] : 0;
        const char *s = t == 0x02 ? _("USB 2.0 extendido (LPM)") : t == 0x03 ? _("SuperSpeed") : t == 0x04 ? _("identificador del contenedor")
                      : t == 0x05 ? _("plataforma (WebUSB, Microsoft OS 2.0)") : t == 0x0A ? _("SuperSpeed Plus") : t == 0x0F ? _("Billboard")
                      : _("otra");
        snprintf(out, cap, _("Capacidad: %s"), s);
        break;
    }
    case USA_N_CONFIG: {
        const char *name = n->len >= 7 ? usa_string(d, p[6]) : NULL;
        char nm[80] = "";
        if (name) snprintf(nm, sizeof nm, " «%.60s»", name);
        snprintf(out, cap, _("Configuración %d%s%s"), p[5], nm, d->active == p[5] ? _(" · en uso") : "");
        break;
    }
    case USA_N_IAD:
        usa_class_text(n->len >= 6 ? p[4] : 0, n->len >= 6 ? p[5] : 0, n->len >= 7 ? p[6] : 0, cls, sizeof cls);
        snprintf(out, cap, _("Función: %s (interfaces %d a %d)"), cls, p[2], p[2] + p[3] - 1);
        break;
    case USA_N_INTERFACE:
        usa_class_text(p[5], p[6], p[7], cls, sizeof cls);
        snprintf(out, cap, _("Interfaz %d · alternativa %d · %s"), p[2], p[3], cls);
        break;
    case USA_N_ENDPOINT:
        if (n->len < 7) snprintf(out, cap, "%s", _("Endpoint (corto)"));
        else snprintf(out, cap, _("Endpoint 0x%02X · %s · %s · %d bytes"), p[2], (p[2] & 0x80) ? _("entrada") : _("salida"),
                      ep_type_name(p[3]), u16(p + 4) & 0x7FF);
        break;
    case USA_N_HID:
        snprintf(out, cap, _("HID %x.%02x · descriptor de reporte de %d bytes"), n->len >= 4 ? p[3] : 0,
                 n->len >= 4 ? p[2] : 0, n->len >= 9 ? u16(p + 7) : 0);
        break;
    case USA_N_CS_INTF: snprintf(out, cap, "%s", cs_name(n, p)); break;
    case USA_N_CS_EP:
        snprintf(out, cap, "%s", n->icls == 0x01 && n->isub == 3 ? _("MIDI: endpoint") : n->icls == 0x01 ? _("Audio: endpoint")
                                 : n->icls == 0x0E ? _("Video: endpoint de interrupción") : _("Endpoint de la clase"));
        break;
    default:
        snprintf(out, cap, _("Descriptor 0x%02X (%d bytes)"), n->len >= 2 ? p[1] : 0, n->len);
        break;
    }
}

/* ---- fields ---- */

typedef struct {
    const usa_detail_t *d;
    const usa_node_t *n;
    usa_field_cb cb;
    void *ud;
} fc_t;

static void fld(fc_t *c, const char *name, const char *value, const char *meaning)
{
    usa_field_t f = { .name = name };
    snprintf(f.value, sizeof f.value, "%s", value);
    snprintf(f.meaning, sizeof f.meaning, "%s", meaning ? meaning : "");
    c->cb(c->ud, &f);
}

static void f8(fc_t *c, const char *name, uint8_t v, const char *meaning)
{
    char b[16];
    snprintf(b, sizeof b, "0x%02X (%u)", v, v);
    fld(c, name, b, meaning);
}

static void fdec(fc_t *c, const char *name, unsigned v, const char *meaning)
{
    char b[16];
    snprintf(b, sizeof b, "%u", v);
    fld(c, name, b, meaning);
}

static void fhex16(fc_t *c, const char *name, uint16_t v, const char *meaning)
{
    char b[16];
    snprintf(b, sizeof b, "0x%04X", v);
    fld(c, name, b, meaning);
}

static void fbcd(fc_t *c, const char *name, uint16_t v, const char *what)
{
    char b[16], m[96];
    snprintf(b, sizeof b, "0x%04X", v);
    snprintf(m, sizeof m, "%s %x.%02x", what, v >> 8, v & 0xFF);
    fld(c, name, b, m);
}

static void fstr(fc_t *c, const char *name, uint8_t idx, const char *what)
{
    char b[16], m[200];
    snprintf(b, sizeof b, "%u", idx);
    if (!idx) snprintf(m, sizeof m, _("%s: no tiene"), what);
    else {
        const char *s = usa_string(c->d, idx);
        if (s) snprintf(m, sizeof m, "%s: «%.150s»", what, s);
        else snprintf(m, sizeof m, _("%s: el texto %u, que no se pudo leer"), what, idx);
    }
    usa_field_t f = { .name = name, .str_index = idx };
    snprintf(f.value, sizeof f.value, "%s", b);
    snprintf(f.meaning, sizeof f.meaning, "%s", m);
    c->cb(c->ud, &f);
}

/* a bitmap's set bits by name, "a, b, c" */
static void bits_text(uint32_t v, const char *const *names, int n, char *out, size_t cap)
{
    size_t o = 0;
    out[0] = 0;
    int lim = names ? n : 32;
    for (int i = 0; i < lim && i < 32; i++)
        if ((v >> i) & 1) {
            const char *s = names && names[i] ? _(names[i]) : NULL;
            char tmp[16];
            if (!s) {
                snprintf(tmp, sizeof tmp, _("bit %d"), i);
                s = tmp;
            }
            int w = snprintf(out + o, cap - o, "%s%s", o ? ", " : "", s);
            if (w < 0 || (size_t)w >= cap - o) break;
            o += (size_t)w;
        }
    if (!o) snprintf(out, cap, "%s", _("ninguno"));
}

static void fbits(fc_t *c, const char *name, const uint8_t *p, int nbytes, const char *const *names, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < nbytes && i < 4; i++) v |= (uint32_t)p[i] << (8 * i);
    char b[24], m[200];
    if (nbytes == 1) snprintf(b, sizeof b, "0x%02X", (unsigned)v);
    else if (nbytes == 2) snprintf(b, sizeof b, "0x%04X", (unsigned)v);
    else snprintf(b, sizeof b, nbytes == 3 ? "0x%06X" : "0x%08X", (unsigned)v);
    bits_text(v, names, n, m, sizeof m);
    fld(c, name, b, m);
}

static void head(fc_t *c, const uint8_t *p)
{
    char m[64];
    snprintf(m, sizeof m, _("el descriptor mide %u bytes"), p[0]);
    f8(c, "bLength", p[0], m);
    const char *t;
    switch (p[1]) {
    case 0x01: t = _("dispositivo"); break;
    case 0x02: t = _("configuración"); break;
    case 0x04: t = _("interfaz"); break;
    case 0x05: t = _("endpoint"); break;
    case 0x06: t = _("calificador del dispositivo"); break;
    case 0x0B: t = _("asociación de interfaces (IAD)"); break;
    case 0x0F: t = "BOS"; break;
    case 0x10: t = _("capacidad del dispositivo"); break;
    case 0x21: t = c->n->icls == 0x03 ? "HID" : _("de la clase"); break;
    case 0x24: t = _("de la clase, para la interfaz (CS_INTERFACE)"); break;
    case 0x25: t = _("de la clase, para el endpoint (CS_ENDPOINT)"); break;
    default:   t = _("otro"); break;
    }
    f8(c, "bDescriptorType", p[1], t);
}

static void usb_version(uint16_t bcd, char *out, size_t cap)
{
    const char *extra = bcd == 0x0201 || bcd == 0x0210 ? _(" (con BOS: LPM y capacidades)") : bcd >= 0x0300 ? _(" (SuperSpeed)") : "";
    snprintf(out, cap, "USB %x.%x%s", bcd >> 8, (bcd >> 4) & 0xF, extra);
}

static void class_triplet(fc_t *c, const char *ncls, const char *nsub, const char *nproto, uint8_t cls, uint8_t sub,
                          uint8_t proto, bool device)
{
    char m[120];
    if (device && cls == 0) snprintf(m, sizeof m, "%s", _("cada interfaz dice su clase"));
    else snprintf(m, sizeof m, "%s", usa_class_name(cls));
    f8(c, ncls, cls, m);
    char t[120];
    usa_class_text(cls, sub, proto, t, sizeof t);
    const char *dot = strstr(t, " · ");
    f8(c, nsub, sub, dot ? dot + 4 : _("sin un significado propio"));
    f8(c, nproto, proto, !proto ? _("ninguno en particular") : dot ? _("junto con la subclase, lo de arriba") : _("sin un significado propio"));
}

static void fields_device(fc_t *c, const uint8_t *p, int len, bool qualifier)
{
    char m[160];
    head(c, p);
    if (len < 8) return;
    usb_version(u16(p + 2), m, sizeof m);
    fhex16(c, "bcdUSB", u16(p + 2), m);
    class_triplet(c, "bDeviceClass", "bDeviceSubClass", "bDeviceProtocol", p[4], p[5], p[6], true);
    snprintf(m, sizeof m, _("el endpoint 0 (el de control) lleva paquetes de %u bytes"), p[7]);
    f8(c, "bMaxPacketSize0", p[7], m);
    if (qualifier) {
        if (len >= 9) fdec(c, "bNumConfigurations", p[8], _("las configuraciones que tendría a la otra velocidad"));
        return;
    }
    if (len < 18) return;
    fhex16(c, "idVendor", u16(p + 8), _("el fabricante, como lo registró en el USB-IF"));
    fhex16(c, "idProduct", u16(p + 10), _("el producto, como lo numera el fabricante"));
    fbcd(c, "bcdDevice", u16(p + 12), _("la versión del aparato:"));
    fstr(c, "iManufacturer", p[14], _("el fabricante"));
    fstr(c, "iProduct", p[15], _("el producto"));
    fstr(c, "iSerialNumber", p[16], _("el número de serie"));
    snprintf(m, sizeof m, _("tiene %u configuraciones; el host elige una"), p[17]);
    fdec(c, "bNumConfigurations", p[17], p[17] == 1 ? _("tiene una sola configuración") : m);
}

static void fields_config(fc_t *c, const uint8_t *p, int len)
{
    char m[160];
    head(c, p);
    if (len < 9) return;
    snprintf(m, sizeof m, _("la configuración entera, con todo lo que cuelga, mide %u bytes"), u16(p + 2));
    fdec(c, "wTotalLength", u16(p + 2), m);
    fdec(c, "bNumInterfaces", p[4], _("cuántas interfaces tiene"));
    snprintf(m, sizeof m, _("el número que manda SET_CONFIGURATION para elegirla%s"),
             c->d->active == p[5] ? _("; es la que está en uso") : "");
    fdec(c, "bConfigurationValue", p[5], m);
    fstr(c, "iConfiguration", p[6], _("el nombre de la configuración"));
    snprintf(m, sizeof m, "%s%s", (p[7] & 0x40) ? _("con fuente propia") : _("se alimenta del USB"),
             (p[7] & 0x20) ? _("; puede despertar al host (remote wakeup)") : "");
    f8(c, "bmAttributes", p[7], m);
    snprintf(m, sizeof m, _("pide hasta %u mA del bus (en unidades de 2 mA)"), p[8] * 2);
    f8(c, "bMaxPower", p[8], m);
}

static void fields_iad(fc_t *c, const uint8_t *p, int len)
{
    head(c, p);
    if (len < 8) return;
    fdec(c, "bFirstInterface", p[2], _("la primera interfaz de la función"));
    fdec(c, "bInterfaceCount", p[3], _("cuántas interfaces seguidas forman la función"));
    class_triplet(c, "bFunctionClass", "bFunctionSubClass", "bFunctionProtocol", p[4], p[5], p[6], false);
    fstr(c, "iFunction", p[7], _("el nombre de la función"));
}

static void fields_interface(fc_t *c, const uint8_t *p, int len)
{
    char m[160];
    head(c, p);
    if (len < 9) return;
    fdec(c, "bInterfaceNumber", p[2], _("el número de la interfaz"));
    snprintf(m, sizeof m, "%s", p[3] ? _("una alternativa: otros endpoints u otro ancho de banda, que se elige con SET_INTERFACE")
                                     : _("la alternativa de siempre, la que rige al configurar"));
    fdec(c, "bAlternateSetting", p[3], m);
    fdec(c, "bNumEndpoints", p[4], _("los endpoints, sin contar el 0"));
    class_triplet(c, "bInterfaceClass", "bInterfaceSubClass", "bInterfaceProtocol", p[5], p[6], p[7], false);
    fstr(c, "iInterface", p[8], _("el nombre de la interfaz"));
}

static void fields_endpoint(fc_t *c, const uint8_t *p, int len)
{
    char m[200], v[24];
    head(c, p);
    if (len < 7) return;
    snprintf(m, sizeof m, _("el endpoint %u, %s"), p[2] & 0x0F,
             (p[2] & 0x80) ? _("de entrada (del aparato al host)") : _("de salida (del host al aparato)"));
    f8(c, "bEndpointAddress", p[2], m);
    uint8_t t = p[3] & 3;
    if (t == 1) {
        static const char *const SYNC[] = { N_("sin sincronizar"), N_("asincrónico"), N_("adaptativo"), N_("sincrónico") };
        static const char *const USE[] = { N_("de datos"), N_("de realimentación"), N_("de datos con realimentación implícita"), N_("reservado") };
        snprintf(m, sizeof m, _("isócrono, %s, %s"), _(SYNC[(p[3] >> 2) & 3]), _(USE[(p[3] >> 4) & 3]));
    } else snprintf(m, sizeof m, "%s", ep_type_name(p[3]));
    f8(c, "bmAttributes", p[3], m);
    uint16_t w = u16(p + 4);
    int sz = w & 0x7FF, extra = (w >> 11) & 3;
    snprintf(v, sizeof v, "0x%04X", w);
    if (extra) snprintf(m, sizeof m, _("paquetes de %d bytes, %d por microcuadro: hasta %d bytes cada 125 µs"), sz, extra + 1,
                        sz * (extra + 1));
    else snprintf(m, sizeof m, _("paquetes de hasta %d bytes"), sz);
    fld(c, "wMaxPacketSize", v, m);
    uint8_t iv = p[6];
    bool hs = c->d->info.d.speed == 2;
    if (t == 3 || t == 1) {
        if (t == 3 && !hs) snprintf(m, sizeof m, _("el host lo atiende cada %u ms"), iv);
        else if (iv >= 1 && iv <= 16) {
            uint32_t units = 1u << (iv - 1);
            if (hs && units < 8) snprintf(m, sizeof m, _("cada %u microcuadros: cada %u µs"), (unsigned)units, (unsigned)(units * 125));
            else if (hs) snprintf(m, sizeof m, _("cada %u microcuadros: cada %u ms"), (unsigned)units, (unsigned)(units / 8));
            else snprintf(m, sizeof m, _("cada %u cuadros: cada %u ms"), (unsigned)units, (unsigned)units);
        } else snprintf(m, sizeof m, "%s", _("fuera de rango"));
    } else if (hs && !(p[2] & 0x80) && iv)
        snprintf(m, sizeof m, _("a lo sumo un NAK cada %u microcuadros"), iv);
    else snprintf(m, sizeof m, "%s", _("no se usa para este tipo"));
    fdec(c, "bInterval", iv, m);
    if (len >= 9) {
        fdec(c, "bRefresh", p[7], _("de Audio 1: cada cuánto informa la realimentación"));
        f8(c, "bSynchAddress", p[8], p[8] ? _("el endpoint de sincronización") : _("no tiene"));
    }
}

static void fields_hid(fc_t *c, const uint8_t *p, int len)
{
    char m[120];
    head(c, p);
    if (len < 6) return;
    fbcd(c, "bcdHID", u16(p + 2), _("la versión de HID:"));
    static const char *const CC[] = { N_("no dice"), N_("árabe"), N_("belga"), N_("canadiense bilingüe"), N_("canadiense francés"),
                                      N_("checo"), N_("danés"), N_("finlandés"), N_("francés"), N_("alemán"), N_("griego"),
                                      N_("hebreo"), N_("húngaro"), N_("internacional (ISO)"), N_("italiano"), N_("japonés (Katakana)"),
                                      N_("coreano"), N_("latinoamericano"), N_("neerlandés"), N_("noruego"), N_("persa"), N_("polaco"),
                                      N_("portugués"), N_("ruso"), N_("eslovaco"), N_("español"), N_("sueco"), N_("suizo francés"),
                                      N_("suizo alemán"), N_("suizo"), N_("taiwanés"), N_("turco Q"), N_("británico"), N_("estadounidense"),
                                      N_("yugoslavo"), N_("turco F") };
    snprintf(m, sizeof m, _("el país del teclado: %s"), p[4] < sizeof CC / sizeof CC[0] ? _(CC[p[4]]) : _("reservado"));
    fdec(c, "bCountryCode", p[4], m);
    fdec(c, "bNumDescriptors", p[5], _("los descriptores de la clase que siguen"));
    for (int k = 0; k < p[5] && 6 + 3 * k + 2 < len; k++) {
        uint8_t t = p[6 + 3 * k];
        f8(c, "bDescriptorType", t, t == 0x22 ? _("de reporte: qué datos manda y recibe") : t == 0x23 ? _("físico") : _("otro"));
        snprintf(m, sizeof m, _("mide %u bytes"), u16(p + 7 + 3 * k));
        fdec(c, "wDescriptorLength", u16(p + 7 + 3 * k), m);
    }
}

/* ---- the class descriptors ---- */

static void fields_cdc(fc_t *c, const uint8_t *p, int len)
{
    char m[160];
    head(c, p);
    if (len < 3) return;
    uint8_t st = p[2];
    f8(c, "bDescriptorSubtype", st, cs_name(c->n, p));
    switch (st) {
    case 0x00:
        if (len >= 5) fbcd(c, "bcdCDC", u16(p + 3), _("la versión de CDC:"));
        break;
    case 0x01:
        if (len < 5) break;
        snprintf(m, sizeof m, "%s%s", (p[3] & 1) ? _("maneja las llamadas él mismo") : _("no maneja llamadas"),
                 (p[3] & 2) ? _(", por la interfaz de datos") : "");
        f8(c, "bmCapabilities", p[3], m);
        fdec(c, "bDataInterface", p[4], _("la interfaz de datos"));
        break;
    case 0x02: {
        static const char *const B[] = { N_("Set/Get/Clear_Comm_Feature"), N_("velocidad y formato (Set/Get_Line_Coding), DTR/RTS y estado"),
                                         N_("Send_Break"), N_("Network_Connection") };
        if (len >= 4) fbits(c, "bmCapabilities", p + 3, 1, B, 4);
        break;
    }
    case 0x06:
        if (len < 5) break;
        fdec(c, "bControlInterface", p[3], _("la interfaz que manda"));
        for (int i = 4; i < len; i++) fdec(c, "bSubordinateInterface", p[i], _("una interfaz que le obedece"));
        break;
    case 0x0F:
        if (len < 13) break;
        fstr(c, "iMACAddress", p[3], _("la dirección MAC"));
        f8(c, "bmEthernetStatistics", p[4], _("las estadísticas que lleva"));
        snprintf(m, sizeof m, _("tramas de hasta %u bytes"), u16(p + 8));
        fdec(c, "wMaxSegmentSize", u16(p + 8), m);
        fdec(c, "wNumberMCFilters", u16(p + 10) & 0x7FFF, _("filtros de multicast"));
        fdec(c, "bNumberPowerFilters", p[12], _("filtros para despertar"));
        break;
    }
}

static const char *terminal_type(uint16_t t)
{
    switch (t) {
    case 0x0100: return _("USB sin especificar");
    case 0x0101: return _("streaming por USB");
    case 0x01FF: return _("USB del fabricante");
    case 0x0200: return _("entrada sin especificar");
    case 0x0201: return _("micrófono");
    case 0x0202: return _("micrófono de escritorio");
    case 0x0203: return _("micrófono personal");
    case 0x0204: return _("micrófono omnidireccional");
    case 0x0205: return _("arreglo de micrófonos");
    case 0x0300: return _("salida sin especificar");
    case 0x0301: return _("parlante");
    case 0x0302: return _("auriculares");
    case 0x0304: return _("parlante de escritorio");
    case 0x0402: return _("auricular con micrófono");
    case 0x0603: return _("entrada de línea");
    case 0x0605: return _("S/PDIF");
    default:     return _("otro");
    }
}

static void fields_audio_ac(fc_t *c, const uint8_t *p, int len)
{
    char m[200];
    bool v2 = c->n->cls_ver >= 0x0200;
    head(c, p);
    if (len < 3) return;
    uint8_t st = p[2];
    f8(c, "bDescriptorSubtype", st, cs_name(c->n, p));
    switch (st) {
    case 0x01:
        if (len < 8) break;
        fbcd(c, "bcdADC", u16(p + 3), _("la versión de USB Audio:"));
        if (v2) {
            f8(c, "bCategory", p[5], _("qué clase de aparato de audio es"));
            fdec(c, "wTotalLength", u16(p + 6), _("todos los descriptores de control juntos"));
            if (len >= 9) f8(c, "bmControls", p[8], _("si se puede pedir la latencia"));
        } else {
            fdec(c, "wTotalLength", u16(p + 5), _("todos los descriptores de control juntos"));
            fdec(c, "bInCollection", p[7], _("las interfaces de streaming que maneja"));
            for (int i = 8; i < len; i++) fdec(c, "baInterfaceNr", p[i], _("una interfaz de streaming"));
        }
        break;
    case 0x02:
        if (len < 8) break;
        fdec(c, "bTerminalID", p[3], _("el número del terminal, para conectarlo"));
        snprintf(m, sizeof m, "%s", terminal_type(u16(p + 4)));
        fhex16(c, "wTerminalType", u16(p + 4), m);
        fdec(c, "bAssocTerminal", p[6], p[6] ? _("el terminal que va con este") : _("ninguno"));
        if (v2 && len >= 17) {
            fdec(c, "bCSourceID", p[7], _("el reloj que usa"));
            fdec(c, "bNrChannels", p[8], _("los canales"));
            fbits(c, "bmChannelConfig", p + 9, 4, NULL, 0);
            fstr(c, "iChannelNames", p[13], _("el nombre del primer canal"));
            fhex16(c, "bmControls", u16(p + 14), _("los controles del terminal"));
            fstr(c, "iTerminal", p[16], _("el nombre del terminal"));
        } else if (len >= 12) {
            snprintf(m, sizeof m, p[7] == 1 ? _("%u canal") : _("%u canales"), p[7]);
            fdec(c, "bNrChannels", p[7], m);
            static const char *const CH[] = { N_("izquierdo"), N_("derecho"), N_("centro"), N_("graves (LFE)"), N_("izquierdo de atrás"),
                                              N_("derecho de atrás"), N_("izquierdo del centro"), N_("derecho del centro"), N_("atrás"),
                                              N_("izquierdo del costado"), N_("derecho del costado"), N_("arriba") };
            fbits(c, "wChannelConfig", p + 8, 2, CH, 12);
            fstr(c, "iChannelNames", p[10], _("el nombre del primer canal"));
            fstr(c, "iTerminal", p[11], _("el nombre del terminal"));
        }
        break;
    case 0x03:
        if (len < 8) break;
        fdec(c, "bTerminalID", p[3], _("el número del terminal, para conectarlo"));
        fhex16(c, "wTerminalType", u16(p + 4), terminal_type(u16(p + 4)));
        fdec(c, "bAssocTerminal", p[6], p[6] ? _("el terminal que va con este") : _("ninguno"));
        snprintf(m, sizeof m, _("recibe del terminal o unidad %u"), p[7]);
        fdec(c, "bSourceID", p[7], m);
        if (v2 && len >= 12) {
            fdec(c, "bCSourceID", p[8], _("el reloj que usa"));
            fhex16(c, "bmControls", u16(p + 9), _("los controles del terminal"));
            fstr(c, "iTerminal", p[11], _("el nombre del terminal"));
        } else if (len >= 9) fstr(c, "iTerminal", p[8], _("el nombre del terminal"));
        break;
    case 0x06: {
        if (len < 6) break;
        fdec(c, "bUnitID", p[3], _("el número de la unidad"));
        snprintf(m, sizeof m, _("recibe del terminal o unidad %u"), p[4]);
        fdec(c, "bSourceID", p[4], m);
        static const char *const FU[] = { N_("silencio"), N_("volumen"), N_("graves"), N_("medios"), N_("agudos"), N_("ecualizador"),
                                          N_("control automático de ganancia"), N_("retardo"), N_("refuerzo de graves"), N_("loudness") };
        if (v2) {
            for (int i = 5, ch = 0; i + 4 <= len - 1; i += 4, ch++) {
                char nm[32];
                snprintf(nm, sizeof nm, "bmaControls(%d)", ch);
                uint32_t v = u32(p + i), b = 0;
                for (int k = 0; k < 16; k++)
                    if ((v >> (2 * k)) & 3) b |= 1u << k;
                char tx[160];
                bits_text(b, FU, 10, tx, sizeof tx);
                if (ch) snprintf(m, sizeof m, _("canal %d: %s"), ch, tx);
                else snprintf(m, sizeof m, _("todos los canales: %s"), tx);
                char hv[16];
                snprintf(hv, sizeof hv, "0x%08X", (unsigned)v);
                fld(c, nm, hv, m);
            }
        } else {
            int cs = p[5];
            fdec(c, "bControlSize", cs, _("bytes de controles por canal"));
            for (int i = 6, ch = 0; cs > 0 && i + cs <= len - 1; i += cs, ch++) {
                uint32_t v = cs >= 2 ? u16(p + i) : p[i];
                char tx[160];
                bits_text(v, FU, 10, tx, sizeof tx);
                if (ch) snprintf(m, sizeof m, _("canal %d: %s"), ch, tx);
                else snprintf(m, sizeof m, _("todos los canales: %s"), tx);
                char hv[16], nm[24];
                snprintf(hv, sizeof hv, cs >= 2 ? "0x%04X" : "0x%02X", (unsigned)(v & 0xFFFF));
                snprintf(nm, sizeof nm, "bmaControls(%d)", ch);
                fld(c, nm, hv, m);
            }
        }
        fstr(c, "iFeature", p[len - 1], _("el nombre de la unidad"));
        break;
    }
    case 0x0A:
        if (len < 8) break;
        fdec(c, "bClockID", p[3], _("el número del reloj"));
        {
            static const char *const K[] = { N_("externo"), N_("interno fijo"), N_("interno variable"), N_("interno programable") };
            snprintf(m, sizeof m, "%s%s", _(K[p[4] & 3]), (p[4] & 4) ? _(", sincronizado con los SOF") : "");
        }
        f8(c, "bmAttributes", p[4], m);
        f8(c, "bmControls", p[5], _("si se puede pedir o cambiar la frecuencia"));
        fdec(c, "bAssocTerminal", p[6], _("el terminal que va con este"));
        fstr(c, "iClockSource", p[7], _("el nombre del reloj"));
        break;
    default:
        if (len >= 4) fdec(c, "bUnitID", p[3], _("el número de la unidad"));
        break;
    }
}

static void fields_audio_as(fc_t *c, const uint8_t *p, int len)
{
    char m[200];
    bool v2 = c->n->cls_ver >= 0x0200;
    head(c, p);
    if (len < 3) return;
    uint8_t st = p[2];
    f8(c, "bDescriptorSubtype", st, cs_name(c->n, p));
    if (st == 0x01) {
        if (len < 7) return;
        snprintf(m, sizeof m, _("está conectada al terminal %u"), p[3]);
        fdec(c, "bTerminalLink", p[3], m);
        if (v2 && len >= 16) {
            f8(c, "bmControls", p[4], _("si se pueden pedir los formatos activos"));
            f8(c, "bFormatType", p[5], p[5] == 1 ? _("tipo I: muestras PCM, una tras otra") : _("otro tipo"));
            fbits(c, "bmFormats", p + 6, 4, (const char *const[]){ N_("PCM"), N_("PCM8"), N_("IEEE float"), N_("A-law"), N_("mu-law") }, 5);
            fdec(c, "bNrChannels", p[10], _("los canales"));
            fbits(c, "bmChannelConfig", p + 11, 4, NULL, 0);
            fstr(c, "iChannelNames", p[15], _("el nombre del primer canal"));
        } else {
            snprintf(m, sizeof m, _("se demora %u cuadros"), p[4]);
            fdec(c, "bDelay", p[4], m);
            uint16_t ft = u16(p + 5);
            fhex16(c, "wFormatTag", ft, ft == 1 ? _("PCM") : ft == 2 ? _("PCM de 8 bits") : ft == 3 ? _("IEEE float") : ft == 0x1001 ? _("AC-3")
                                       : _("otro"));
        }
    } else if (st == 0x02) {
        if (len < 6) return;
        f8(c, "bFormatType", p[3], p[3] == 1 ? _("tipo I: muestras PCM, una tras otra") : _("otro tipo"));
        if (v2) {
            snprintf(m, sizeof m, _("cada muestra ocupa %u bytes"), p[4]);
            fdec(c, "bSubslotSize", p[4], m);
            snprintf(m, sizeof m, _("de esos, %u bits son de sonido"), p[5]);
            fdec(c, "bBitResolution", p[5], m);
        } else if (len >= 8) {
            fdec(c, "bNrChannels", p[4], _("los canales"));
            snprintf(m, sizeof m, _("cada muestra ocupa %u bytes"), p[5]);
            fdec(c, "bSubframeSize", p[5], m);
            snprintf(m, sizeof m, _("de esos, %u bits son de sonido"), p[6]);
            fdec(c, "bBitResolution", p[6], m);
            uint8_t nf = p[7];
            fdec(c, "bSamFreqType", nf, nf ? _("frecuencias fijas, en la lista") : _("un rango continuo"));
            for (int i = 8, k = 0; i + 3 <= len; i += 3, k++) {
                snprintf(m, sizeof m, _("%u muestras por segundo"), (unsigned)u24(p + i));
                char v[16];
                snprintf(v, sizeof v, "%u", (unsigned)u24(p + i));
                fld(c, nf ? "tSamFreq" : (k ? "tUpperSamFreq" : "tLowerSamFreq"), v, m);
            }
        }
    }
}

static void fields_midi(fc_t *c, const uint8_t *p, int len)
{
    char m[160];
    head(c, p);
    if (len < 3) return;
    uint8_t st = p[2];
    f8(c, "bDescriptorSubtype", st, cs_name(c->n, p));
    switch (st) {
    case 0x01:
        if (len >= 7) {
            fbcd(c, "bcdMSC", u16(p + 3), _("la versión de USB MIDI:"));
            fdec(c, "wTotalLength", u16(p + 5), _("todos los descriptores de MIDI juntos"));
        }
        break;
    case 0x02:
        if (len < 6) break;
        f8(c, "bJackType", p[3], p[3] == 1 ? _("embebido: el lado del USB") : _("externo: un conector del aparato"));
        fdec(c, "bJackID", p[4], _("el número del jack"));
        fstr(c, "iJack", p[5], _("el nombre del jack"));
        break;
    case 0x03:
        if (len < 6) break;
        f8(c, "bJackType", p[3], p[3] == 1 ? _("embebido: el lado del USB") : _("externo: un conector del aparato"));
        fdec(c, "bJackID", p[4], _("el número del jack"));
        fdec(c, "bNrInputPins", p[5], _("de cuántos lados recibe"));
        for (int k = 0; k < p[5] && 6 + 2 * k + 1 < len; k++) {
            snprintf(m, sizeof m, _("recibe del jack %u, pin %u"), p[6 + 2 * k], p[7 + 2 * k]);
            fdec(c, "baSourceID", p[6 + 2 * k], m);
        }
        fstr(c, "iJack", p[len - 1], _("el nombre del jack"));
        break;
    }
}

static void fields_video_vc(fc_t *c, const uint8_t *p, int len)
{
    char m[200];
    head(c, p);
    if (len < 3) return;
    uint8_t st = p[2];
    f8(c, "bDescriptorSubtype", st, cs_name(c->n, p));
    switch (st) {
    case 0x01:
        if (len < 12) break;
        fbcd(c, "bcdUVC", u16(p + 3), _("la versión de USB Video:"));
        fdec(c, "wTotalLength", u16(p + 5), _("todos los descriptores de control juntos"));
        snprintf(m, sizeof m, _("su reloj: %u Hz (para las marcas de tiempo)"), (unsigned)u32(p + 7));
        fdec(c, "dwClockFrequency", u32(p + 7), m);
        fdec(c, "bInCollection", p[11], _("las interfaces de streaming"));
        for (int i = 12; i < len; i++) fdec(c, "baInterfaceNr", p[i], _("una interfaz de streaming"));
        break;
    case 0x02:
        if (len < 8) break;
        fdec(c, "bTerminalID", p[3], _("el número del terminal, para conectarlo"));
        fhex16(c, "wTerminalType", u16(p + 4), u16(p + 4) == 0x0201 ? _("un sensor de cámara") : u16(p + 4) == 0x0101 ? _("streaming por USB")
                                                : _("otra entrada"));
        fdec(c, "bAssocTerminal", p[6], p[6] ? _("el terminal que va con este") : _("ninguno"));
        fstr(c, "iTerminal", p[7], _("el nombre del terminal"));
        if (u16(p + 4) == 0x0201 && len >= 15) {
            fdec(c, "wObjectiveFocalLengthMin", u16(p + 8), _("para el zoom óptico; 0 si no tiene"));
            fdec(c, "wObjectiveFocalLengthMax", u16(p + 10), _("para el zoom óptico; 0 si no tiene"));
            fdec(c, "wOcularFocalLength", u16(p + 12), _("para el zoom óptico; 0 si no tiene"));
            int cs = p[14];
            fdec(c, "bControlSize", cs, _("bytes de controles"));
            static const char *const CT[] = { N_("barrido"), N_("modo de exposición automática"), N_("prioridad de exposición"),
                                              N_("exposición"), N_("exposición relativa"), N_("foco"), N_("foco relativo"),
                                              N_("iris"), N_("iris relativo"), N_("zoom"), N_("zoom relativo"), N_("paneo e inclinación"),
                                              N_("paneo e inclinación relativos"), N_("giro"), N_("giro relativo"), NULL, NULL,
                                              N_("foco automático"), N_("privacidad"), N_("foco simple"), N_("ventana"), N_("región de interés") };
            if (cs > 0 && 15 + cs <= len) fbits(c, "bmControls", p + 15, cs > 4 ? 4 : cs, CT, 22);
        }
        break;
    case 0x03:
        if (len < 9) break;
        fdec(c, "bTerminalID", p[3], _("el número del terminal, para conectarlo"));
        fhex16(c, "wTerminalType", u16(p + 4), u16(p + 4) == 0x0101 ? _("streaming por USB: el video sale por acá") : _("otra salida"));
        fdec(c, "bAssocTerminal", p[6], p[6] ? _("el terminal que va con este") : _("ninguno"));
        snprintf(m, sizeof m, _("recibe del terminal o unidad %u"), p[7]);
        fdec(c, "bSourceID", p[7], m);
        fstr(c, "iTerminal", p[8], _("el nombre del terminal"));
        break;
    case 0x05: {
        if (len < 9) break;
        fdec(c, "bUnitID", p[3], _("el número de la unidad"));
        snprintf(m, sizeof m, _("recibe del terminal o unidad %u"), p[4]);
        fdec(c, "bSourceID", p[4], m);
        fdec(c, "wMaxMultiplier", u16(p + 5), _("el zoom digital máximo, por 100; 0 si no tiene"));
        int cs = p[7];
        fdec(c, "bControlSize", cs, _("bytes de controles"));
        static const char *const PU[] = { N_("brillo"), N_("contraste"), N_("tono"), N_("saturación"), N_("nitidez"), N_("gamma"),
                                          N_("temperatura del blanco"), N_("componentes del blanco"), N_("compensación de contraluz"),
                                          N_("ganancia"), N_("frecuencia de la red eléctrica"), N_("tono automático"),
                                          N_("temperatura del blanco automática"), N_("componentes del blanco automáticos"),
                                          N_("zoom digital"), N_("límite del zoom digital"), N_("video analógico"), N_("bloqueo analógico"),
                                          N_("contraste automático") };
        if (cs > 0 && 8 + cs <= len) fbits(c, "bmControls", p + 8, cs > 4 ? 4 : cs, PU, 19);
        if (8 + cs < len) fstr(c, "iProcessing", p[8 + cs], _("el nombre de la unidad"));
        if (9 + cs < len) f8(c, "bmVideoStandards", p[9 + cs], _("las normas de video analógico que conoce"));
        break;
    }
    case 0x06:
        if (len < 24) break;
        {
            char g[48];
            const uint8_t *q = p + 4;
            snprintf(g, sizeof g, "%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X", (unsigned)u32(q), u16(q + 4), u16(q + 6),
                     q[8], q[9], q[10], q[11], q[12], q[13], q[14], q[15]);
            fdec(c, "bUnitID", p[3], _("el número de la unidad"));
            fld(c, "guidExtensionCode", g, _("identifica los controles propios del fabricante"));
            fdec(c, "bNumControls", p[20], _("cuántos controles propios tiene"));
            fdec(c, "bNrInPins", p[21], _("de cuántos lados recibe"));
            fstr(c, "iExtension", p[len - 1], _("el nombre de la unidad"));
        }
        break;
    default:
        if (len >= 4) fdec(c, "bUnitID", p[3], _("el número de la unidad"));
        break;
    }
}

static void interval_text(uint32_t iv, char *out, size_t cap)
{
    if (!iv) {
        snprintf(out, cap, "%s", "-");
        return;
    }
    float fps = 10000000.0f / (float)iv;
    snprintf(out, cap, _("%.1f cuadros por segundo"), (double)fps);
}

static void fields_video_vs(fc_t *c, const uint8_t *p, int len)
{
    char m[200], v[24];
    head(c, p);
    if (len < 3) return;
    uint8_t st = p[2];
    f8(c, "bDescriptorSubtype", st, cs_name(c->n, p));
    switch (st) {
    case 0x01:
        if (len < 13) break;
        fdec(c, "bNumFormats", p[3], _("cuántos formatos ofrece"));
        fdec(c, "wTotalLength", u16(p + 4), _("todos los descriptores de streaming juntos"));
        f8(c, "bEndpointAddress", p[6], _("el endpoint por el que llega el video"));
        f8(c, "bmInfo", p[7], (p[7] & 1) ? _("cambia de formato solo") : _("sin cambios dinámicos de formato"));
        snprintf(m, sizeof m, _("está conectada al terminal %u"), p[8]);
        fdec(c, "bTerminalLink", p[8], m);
        fdec(c, "bStillCaptureMethod", p[9], p[9] == 0 ? _("no saca fotos fijas") : p[9] == 1 ? _("fotos del mismo video")
                                               : p[9] == 2 ? _("fotos parando el video") : _("fotos por un endpoint aparte"));
        f8(c, "bTriggerSupport", p[10], p[10] ? _("tiene un botón de disparo") : _("no tiene botón de disparo"));
        f8(c, "bTriggerUsage", p[11], p[11] ? _("el botón avisa al host") : _("el botón saca una foto"));
        fdec(c, "bControlSize", p[12], _("bytes de controles por formato"));
        break;
    case 0x04:
    case 0x06:
    case 0x10:
        if (len < 6) break;
        fdec(c, "bFormatIndex", p[3], _("el número del formato"));
        snprintf(m, sizeof m, _("tiene %u tamaños de cuadro"), p[4]);
        fdec(c, "bNumFrameDescriptors", p[4], m);
        if (st == 0x06) {
            if (len < 11) break;
            f8(c, "bmFlags", p[5], (p[5] & 1) ? _("cuadros de tamaño fijo") : _("cuadros de tamaño variable"));
            fdec(c, "bDefaultFrameIndex", p[6], _("el tamaño que usa si no se le pide otro"));
            fdec(c, "bAspectRatioX", p[7], _("la proporción; 0 si no la dice"));
            fdec(c, "bAspectRatioY", p[8], _("la proporción; 0 si no la dice"));
            f8(c, "bmInterlaceFlags", p[9], (p[9] & 1) ? _("entrelazado") : _("progresivo"));
            f8(c, "bCopyProtect", p[10], p[10] ? _("pide que no se copie") : _("sin restricciones"));
        } else {
            if (len < 22) break;
            char fourcc[8];
            for (int i = 0; i < 4; i++) fourcc[i] = p[5 + i] >= 32 && p[5 + i] < 127 ? (char)p[5 + i] : '.';
            fourcc[4] = 0;
            snprintf(m, sizeof m, _("el formato %s"), fourcc);
            fld(c, "guidFormat", fourcc, m);
            snprintf(m, sizeof m, _("%u bits por pixel"), p[21]);
            fdec(c, "bBitsPerPixel", p[21], m);
            if (len >= 23) fdec(c, "bDefaultFrameIndex", p[22], _("el tamaño que usa si no se le pide otro"));
        }
        break;
    case 0x05:
    case 0x07:
    case 0x11: {
        if (len < 26) break;
        fdec(c, "bFrameIndex", p[3], _("el número del tamaño"));
        f8(c, "bmCapabilities", p[4], (p[4] & 1) ? _("también fotos fijas") : _("sólo video"));
        snprintf(v, sizeof v, "%u x %u", u16(p + 5), u16(p + 7));
        fld(c, "wWidth x wHeight", v, _("el tamaño del cuadro, en pixeles"));
        snprintf(m, sizeof m, _("%u kbit/s"), (unsigned)(u32(p + 9) / 1000));
        fdec(c, "dwMinBitRate", u32(p + 9), m);
        snprintf(m, sizeof m, _("%u kbit/s"), (unsigned)(u32(p + 13) / 1000));
        fdec(c, "dwMaxBitRate", u32(p + 13), m);
        int o = 17;
        if (st != 0x11) {
            snprintf(m, sizeof m, _("un cuadro ocupa hasta %u KB"), (unsigned)(u32(p + 17) / 1024));
            fdec(c, "dwMaxVideoFrameBufferSize", u32(p + 17), m);
            o = 21;
        }
        interval_text(u32(p + o), m, sizeof m);
        fdec(c, "dwDefaultFrameInterval", u32(p + o), m);
        uint8_t nt = p[o + 4];
        int base = st == 0x11 ? o + 9 : o + 5;
        fdec(c, "bFrameIntervalType", nt, nt ? _("intervalos fijos, en la lista") : _("un rango continuo"));
        if (nt) {
            for (int k = 0; k < nt && base + 4 * k + 4 <= len; k++) {
                interval_text(u32(p + base + 4 * k), m, sizeof m);
                fdec(c, "dwFrameInterval", u32(p + base + 4 * k), m);
            }
        } else if (base + 12 <= len) {
            interval_text(u32(p + base), m, sizeof m);
            fdec(c, "dwMinFrameInterval", u32(p + base), m);
            interval_text(u32(p + base + 4), m, sizeof m);
            fdec(c, "dwMaxFrameInterval", u32(p + base + 4), m);
            fdec(c, "dwFrameIntervalStep", u32(p + base + 8), _("el paso, en unidades de 100 ns"));
        }
        break;
    }
    case 0x0D:
        if (len < 6) break;
        fdec(c, "bColorPrimaries", p[3], p[3] == 1 ? _("BT.709, sRGB") : p[3] == 0 ? _("no lo dice") : _("otra"));
        fdec(c, "bTransferCharacteristics", p[4], p[4] == 1 ? _("BT.709") : p[4] == 0 ? _("no lo dice") : _("otra"));
        fdec(c, "bMatrixCoefficients", p[5], p[5] == 4 ? _("SMPTE 170M (BT.601)") : p[5] == 1 ? _("BT.709") : _("otra"));
        break;
    }
}

static void fields_cs_ep(fc_t *c, const uint8_t *p, int len)
{
    char m[160];
    head(c, p);
    if (len < 3) return;
    const usa_node_t *n = c->n;
    if (n->icls == 0x01 && n->isub == 3) {
        f8(c, "bDescriptorSubtype", p[2], _("general"));
        if (len < 4) return;
        fdec(c, "bNumEmbMIDIJack", p[3], _("los jacks embebidos de este endpoint"));
        for (int i = 4; i < len; i++) {
            snprintf(m, sizeof m, _("lleva el jack %u"), p[i]);
            fdec(c, "baAssocJackID", p[i], m);
        }
    } else if (n->icls == 0x01) {
        f8(c, "bDescriptorSubtype", p[2], _("general"));
        if (len < 7) return;
        if (n->cls_ver >= 0x0200) {
            f8(c, "bmAttributes", p[3], (p[3] & 0x80) ? _("sólo paquetes enteros") : _("sin restricciones"));
            f8(c, "bmControls", p[4], _("los controles del endpoint"));
        } else {
            snprintf(m, sizeof m, "%s%s", (p[3] & 1) ? _("se le puede cambiar la frecuencia") : _("frecuencia fija"),
                     (p[3] & 2) ? _("; tiene control de tono") : "");
            f8(c, "bmAttributes", p[3], m);
        }
        fdec(c, "bLockDelayUnits", p[len >= 8 ? 5 : 4], _("en qué mide el tiempo de enganche"));
        fdec(c, "wLockDelay", u16(p + (len >= 8 ? 6 : 5)), _("cuánto tarda en engancharse"));
    } else if (n->icls == 0x0E) {
        f8(c, "bDescriptorSubtype", p[2], _("de interrupción"));
        if (len >= 5) {
            snprintf(m, sizeof m, _("cada aviso mide hasta %u bytes"), u16(p + 3));
            fdec(c, "wMaxTransferSize", u16(p + 3), m);
        }
    } else f8(c, "bDescriptorSubtype", p[2], _("propio de la clase"));
}

static void fields_bos(fc_t *c, const uint8_t *p, int len)
{
    char m[160];
    head(c, p);
    if (c->n->kind == USA_N_BOS) {
        if (len < 5) return;
        fdec(c, "wTotalLength", u16(p + 2), _("BOS entero, con sus capacidades"));
        fdec(c, "bNumDeviceCaps", p[4], _("cuántas capacidades siguen"));
        return;
    }
    if (len < 3) return;
    f8(c, "bDevCapabilityType", p[2], _("qué capacidad describe"));
    if (p[2] == 0x02 && len >= 7) {
        uint32_t a = u32(p + 3);
        snprintf(m, sizeof m, "%s", (a & 2) ? _("maneja LPM: se duerme entre transferencias") : _("sin LPM"));
        char v[16];
        snprintf(v, sizeof v, "0x%08X", (unsigned)a);
        fld(c, "bmAttributes", v, m);
    } else if (p[2] == 0x05 && len >= 20) {
        const uint8_t *q = p + 4;
        char g[48];
        snprintf(g, sizeof g, "%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X", (unsigned)u32(q), u16(q + 4), u16(q + 6), q[8],
                 q[9], q[10], q[11], q[12], q[13], q[14], q[15]);
        const char *what = !strcmp(g, "3408B638-09A9-47A0-8BFD-A0768815B665") ? _("WebUSB: tiene una página web propia")
                         : !strcmp(g, "D8DD60DF-4589-4CC7-9CD2-659D9E648A9F") ? _("Microsoft OS 2.0: le dice a Windows qué driver usar")
                         : _("otra plataforma");
        fld(c, "PlatformCapabilityUUID", g, what);
    }
}

void usa_node_fields(const usa_detail_t *d, const usa_node_t *n, usa_field_cb cb, void *ud)
{
    fc_t c = { d, n, cb, ud };
    const uint8_t *p = usa_node_bytes(d, n);
    int len = n->len;
    if (len < 2) return;
    switch (n->kind) {
    case USA_N_DEVICE:    fields_device(&c, p, len, false); break;
    case USA_N_QUALIFIER: fields_device(&c, p, len, true); break;
    case USA_N_BOS:
    case USA_N_BOSCAP:    fields_bos(&c, p, len); break;
    case USA_N_CONFIG:    fields_config(&c, p, len); break;
    case USA_N_IAD:       fields_iad(&c, p, len); break;
    case USA_N_INTERFACE: fields_interface(&c, p, len); break;
    case USA_N_ENDPOINT:  fields_endpoint(&c, p, len); break;
    case USA_N_HID:       fields_hid(&c, p, len); break;
    case USA_N_CS_INTF:
        if (n->icls == 0x02) fields_cdc(&c, p, len);
        else if (n->icls == 0x01 && n->isub == 1) fields_audio_ac(&c, p, len);
        else if (n->icls == 0x01 && n->isub == 2) fields_audio_as(&c, p, len);
        else if (n->icls == 0x01 && n->isub == 3) fields_midi(&c, p, len);
        else if (n->icls == 0x0E && n->isub == 1) fields_video_vc(&c, p, len);
        else if (n->icls == 0x0E && n->isub == 2) fields_video_vs(&c, p, len);
        else {
            head(&c, p);
            if (len >= 3) f8(&c, "bDescriptorSubtype", p[2], _("propio de la clase"));
        }
        break;
    case USA_N_CS_EP:     fields_cs_ep(&c, p, len); break;
    default:              head(&c, p); break;
    }
}

/* ---- the strings the descriptors name (the thread's: no _() here) ---- */

static void ref(uint8_t *out, int *n, int max, uint8_t idx)
{
    if (!idx) return;
    for (int i = 0; i < *n; i++)
        if (out[i] == idx) return;
    if (*n < max) out[(*n)++] = idx;
}

int usa_desc_string_refs(const usa_detail_t *d, uint8_t *out, int max)
{
    int n = 0;
    if (d->dev_len >= 18) {
        ref(out, &n, max, d->dev[14]);
        ref(out, &n, max, d->dev[15]);
        ref(out, &n, max, d->dev[16]);
    }
    for (int ci = 0; ci < d->ncfg; ci++) {
        const uint8_t *c = d->cfg[ci];
        int len = d->cfg_len[ci];
        ref(out, &n, max, c[6]);
        uint8_t icls = 0, isub = 0;
        uint16_t audio_ver = 0;
        for (int o = c[0]; o + 2 <= len && c[o] >= 2 && o + c[o] <= len; o += c[o]) {
            const uint8_t *p = c + o;
            uint8_t l = p[0];
            if (p[1] == 0x0B && l >= 8) ref(out, &n, max, p[7]);
            else if (p[1] == 0x04 && l >= 9) {
                icls = p[5];
                isub = p[6];
                ref(out, &n, max, p[8]);
            } else if (p[1] == 0x24 && l >= 3) {
                uint8_t st = p[2];
                if (icls == 0x02 && st == 0x0F && l >= 4) ref(out, &n, max, p[3]);
                if (icls == 0x01 && isub == 1) {
                    if (st == 0x01 && l >= 5) audio_ver = (uint16_t)(p[3] | p[4] << 8);
                    bool v2 = audio_ver >= 0x0200;
                    if (st == 0x02 && !v2 && l >= 12) {
                        ref(out, &n, max, p[10]);
                        ref(out, &n, max, p[11]);
                    } else if (st == 0x02 && v2 && l >= 17) {
                        ref(out, &n, max, p[13]);
                        ref(out, &n, max, p[16]);
                    } else if (st == 0x03 && !v2 && l >= 9) ref(out, &n, max, p[8]);
                    else if (st == 0x03 && v2 && l >= 12) ref(out, &n, max, p[11]);
                    else if (st == 0x0A && l >= 8) ref(out, &n, max, p[7]);
                    else if (st >= 0x04 && st <= 0x08) ref(out, &n, max, p[l - 1]);
                }
                if (icls == 0x01 && isub == 3) {
                    if (st == 0x02 && l >= 6) ref(out, &n, max, p[5]);
                    if (st == 0x03 && l >= 7) ref(out, &n, max, p[l - 1]);
                }
                if (icls == 0x0E && isub == 1) {
                    if (st == 0x02 && l >= 8) ref(out, &n, max, p[7]);
                    if (st == 0x03 && l >= 9) ref(out, &n, max, p[8]);
                    if (st == 0x05 && l >= 9 && 8 + p[7] < l) ref(out, &n, max, p[8 + p[7]]);
                    if ((st == 0x04 || st == 0x06) && l >= 5) ref(out, &n, max, p[l - 1]);
                }
            }
        }
    }
    return n;
}
