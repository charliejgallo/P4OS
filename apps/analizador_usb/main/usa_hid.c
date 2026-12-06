/*
 * P4OS - USB analyser: HID report descriptors.
 *
 * Three things from the same bytes:
 *   - the listing: every item on a line with its bytes, indented by
 *     collection, in the spec's own words ("Usage Page (Generic Desktop)",
 *     "Input (Data, Var, Abs)"), which is how every HID document and tool
 *     writes them;
 *   - the fields: each Input, Output and Feature main item with its report
 *     ID, where its bits are, how many of how many bits, its usages or
 *     usage range, its logical range and unit;
 *   - a report decoded with those fields: variables as "name = value",
 *     arrays as the usages pressed.
 *
 * Parsing follows HID 1.11, section 6.2.2: globals carried (with Push and
 * Pop), locals cleared after each main item, bit offsets counted per kind
 * and report ID. A descriptor that ends mid-item stops there.
 */
#include "usa.h"

#include "aos_i18n.h"

#include <stdio.h>
#include <string.h>

const char *usa_hid_page_name(uint16_t page)
{
    switch (page) {
    case 0x01: return "Generic Desktop";
    case 0x02: return "Simulation";
    case 0x03: return "VR";
    case 0x04: return "Sport";
    case 0x05: return "Game";
    case 0x06: return "Generic Device";
    case 0x07: return "Keyboard/Keypad";
    case 0x08: return "LED";
    case 0x09: return "Button";
    case 0x0A: return "Ordinal";
    case 0x0B: return "Telephony";
    case 0x0C: return "Consumer";
    case 0x0D: return "Digitizer";
    case 0x0E: return "Haptics";
    case 0x0F: return "Physical Input Device";
    case 0x10: return "Unicode";
    case 0x14: return "Auxiliary Display";
    case 0x20: return "Sensors";
    case 0x40: return "Medical Instrument";
    case 0x41: return "Braille Display";
    case 0x59: return "Lighting";
    case 0x80: return "Monitor";
    case 0x84: return "Power Device";
    case 0x85: return "Battery System";
    case 0x8C: return "Barcode Scanner";
    case 0x8D: return "Scale";
    case 0xF1D0: return "FIDO Alliance";
    default:   return page >= 0xFF00 ? "Vendor-defined" : NULL;
    }
}

static const char *gd_name(uint16_t u)
{
    switch (u) {
    case 0x01: return "Pointer";
    case 0x02: return "Mouse";
    case 0x04: return "Joystick";
    case 0x05: return "Gamepad";
    case 0x06: return "Keyboard";
    case 0x07: return "Keypad";
    case 0x08: return "Multi-axis Controller";
    case 0x09: return "Tablet PC System Controls";
    case 0x30: return "X";
    case 0x31: return "Y";
    case 0x32: return "Z";
    case 0x33: return "Rx";
    case 0x34: return "Ry";
    case 0x35: return "Rz";
    case 0x36: return "Slider";
    case 0x37: return "Dial";
    case 0x38: return "Wheel";
    case 0x39: return "Hat switch";
    case 0x3A: return "Counted Buffer";
    case 0x3B: return "Byte Count";
    case 0x3C: return "Motion Wakeup";
    case 0x3D: return "Start";
    case 0x3E: return "Select";
    case 0x40: return "Vx";
    case 0x41: return "Vy";
    case 0x42: return "Vz";
    case 0x48: return "Resolution Multiplier";
    case 0x80: return "System Control";
    case 0x81: return "System Power Down";
    case 0x82: return "System Sleep";
    case 0x83: return "System Wake Up";
    case 0x84: return "System Context Menu";
    case 0x85: return "System Main Menu";
    case 0x86: return "System App Menu";
    case 0x90: return "D-pad Up";
    case 0x91: return "D-pad Down";
    case 0x92: return "D-pad Right";
    case 0x93: return "D-pad Left";
    default:   return NULL;
    }
}

static const char *consumer_name(uint16_t u)
{
    switch (u) {
    case 0x01: return "Consumer Control";
    case 0x02: return "Numeric Key Pad";
    case 0x30: return "Power";
    case 0x40: return "Menu";
    case 0x6F: return "Brightness Up";
    case 0x70: return "Brightness Down";
    case 0xB0: return "Play";
    case 0xB1: return "Pause";
    case 0xB2: return "Record";
    case 0xB3: return "Fast Forward";
    case 0xB4: return "Rewind";
    case 0xB5: return "Scan Next Track";
    case 0xB6: return "Scan Previous Track";
    case 0xB7: return "Stop";
    case 0xB8: return "Eject";
    case 0xCD: return "Play/Pause";
    case 0xE2: return "Mute";
    case 0xE9: return "Volume Increment";
    case 0xEA: return "Volume Decrement";
    case 0x183: return "AL Consumer Control Configuration";
    case 0x18A: return "AL Email Reader";
    case 0x192: return "AL Calculator";
    case 0x194: return "AL Local Machine Browser";
    case 0x221: return "AC Search";
    case 0x223: return "AC Home";
    case 0x224: return "AC Back";
    case 0x225: return "AC Forward";
    case 0x226: return "AC Stop";
    case 0x227: return "AC Refresh";
    case 0x22A: return "AC Bookmarks";
    case 0x238: return "AC Pan";
    default:    return NULL;
    }
}

static const char *kbd_name(uint16_t u, char *tmp, size_t cap)
{
    static const char *const SPECIAL[] = { "Enter", "Escape", "Backspace", "Tab", "Space", "-", "=", "[", "]", "\\", "#",
                                           ";", "'", "`", ",", ".", "/", "Caps Lock" };
    static const char *const NAV[] = { "Print Screen", "Scroll Lock", "Pause", "Insert", "Home", "Page Up", "Delete",
                                       "End", "Page Down", "Right Arrow", "Left Arrow", "Down Arrow", "Up Arrow", "Num Lock" };
    static const char *const MOD[] = { "Left Control", "Left Shift", "Left Alt", "Left GUI", "Right Control",
                                       "Right Shift", "Right Alt", "Right GUI" };
    if (u == 0) return "No Event";
    if (u == 1) return "ErrorRollOver";
    if (u >= 0x04 && u <= 0x1D) {
        snprintf(tmp, cap, "%c", 'A' + (u - 0x04));
        return tmp;
    }
    if (u >= 0x1E && u <= 0x27) {
        snprintf(tmp, cap, "%c", u == 0x27 ? '0' : '1' + (u - 0x1E));
        return tmp;
    }
    if (u >= 0x28 && u <= 0x39) return SPECIAL[u - 0x28];
    if (u >= 0x3A && u <= 0x45) {
        snprintf(tmp, cap, "F%d", u - 0x39);
        return tmp;
    }
    if (u >= 0x46 && u <= 0x53) return NAV[u - 0x46];
    if (u >= 0x54 && u <= 0x63) {
        static const char K[] = "/*-+E1234567890.";
        if (u == 0x58) return "Keypad Enter";
        snprintf(tmp, cap, "Keypad %c", K[u - 0x54]);
        return tmp;
    }
    if (u == 0x64) return "Non-US \\";
    if (u == 0x65) return "Application";
    if (u >= 0x68 && u <= 0x73) {
        snprintf(tmp, cap, "F%d", u - 0x68 + 13);
        return tmp;
    }
    if (u >= 0xE0 && u <= 0xE7) return MOD[u - 0xE0];
    return NULL;
}

void usa_hid_usage_name(uint32_t usage, char *out, size_t cap)
{
    uint16_t page = (uint16_t)(usage >> 16), u = (uint16_t)usage;
    char tmp[24];
    const char *s = NULL;
    switch (page) {
    case 0x01: s = gd_name(u); break;
    case 0x07: s = kbd_name(u, tmp, sizeof tmp); break;
    case 0x08: {
        static const char *const L[] = { NULL, "Num Lock", "Caps Lock", "Scroll Lock", "Compose", "Kana", "Power", "Shift" };
        s = u < 8 ? L[u] : NULL;
        break;
    }
    case 0x09:
        if (u) {
            snprintf(out, cap, "Button %u", u);
            return;
        }
        s = "No button";
        break;
    case 0x0A:
        snprintf(out, cap, "Instance %u", u);
        return;
    case 0x0C: s = consumer_name(u); break;
    case 0x0D: s = u == 0x01 ? "Digitizer" : u == 0x02 ? "Pen" : u == 0x04 ? "Touch Screen" : u == 0x05 ? "Touch Pad"
                 : u == 0x22 ? "Finger" : u == 0x30 ? "Tip Pressure" : u == 0x32 ? "In Range" : u == 0x42 ? "Tip Switch"
                 : u == 0x51 ? "Contact Identifier" : u == 0x54 ? "Contact Count" : NULL; break;
    case 0x02: s = u == 0xBB ? "Throttle" : u == 0xBA ? "Rudder" : u == 0xC4 ? "Accelerator" : u == 0xC5 ? "Brake"
                 : u == 0xC8 ? "Steering" : NULL; break;
    }
    if (s) snprintf(out, cap, "%s", s);
    else if (page >= 0xFF00) snprintf(out, cap, "Vendor 0x%04X:0x%02X", page, u);
    else snprintf(out, cap, "0x%04X:0x%02X", page, u);
}

/* ---- items ---- */

typedef struct {
    uint8_t type, tag, size;
    uint32_t u;                     /* the data, unsigned */
    int32_t s;                      /* and sign-extended */
} item_t;

/* the next item at *o; false at the end or a broken one */
static bool next_item(const uint8_t *rd, int len, int *o, item_t *it)
{
    if (*o >= len) return false;
    uint8_t b = rd[*o];
    if (b == 0xFE) {                /* a long item: skipped whole */
        if (*o + 2 >= len) return false;
        int n = rd[*o + 1];
        it->type = 3;
        it->tag = 0xF;
        it->size = (uint8_t)n;
        it->u = 0;
        it->s = 0;
        *o += 3 + n;
        return *o <= len;
    }
    int n = b & 3;
    if (n == 3) n = 4;
    if (*o + 1 + n > len) return false;
    it->type = (b >> 2) & 3;
    it->tag = b >> 4;
    it->size = (uint8_t)n;
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v |= (uint32_t)rd[*o + 1 + i] << (8 * i);
    it->u = v;
    it->s = n == 1 ? (int8_t)v : n == 2 ? (int16_t)v : (int32_t)v;
    *o += 1 + n;
    return true;
}

static void flags_text(uint32_t f, bool main_out, char *out, size_t cap)
{
    snprintf(out, cap, "%s, %s, %s%s%s%s%s%s%s", (f & 1) ? "Cnst" : "Data", (f & 2) ? "Var" : "Arr", (f & 4) ? "Rel" : "Abs",
             (f & 8) ? ", Wrap" : "", (f & 16) ? ", NLin" : "", (f & 32) ? ", NPrf" : "", (f & 64) ? ", Null" : "",
             main_out && (f & 128) ? ", Vol" : "", (f & 256) ? ", Buf" : "");
}

static void unit_text(uint32_t unit, int8_t exp, char *out, size_t cap)
{
    static const char *const LEN[] = { NULL, "cm", "rad", "in", "deg" };
    static const char *const MASS[] = { NULL, "g", "g", "slug", "slug" };
    static const char *const TEMP[] = { NULL, "K", "K", "°F", "°F" };
    int sys = unit & 0xF;
    if (!unit || sys > 4) {
        snprintf(out, cap, "%s", unit ? "?" : "none");
        return;
    }
    size_t o = 0;
    const char *base[7] = { NULL, LEN[sys], MASS[sys], "s", TEMP[sys], "A", "cd" };
    for (int k = 1; k < 7; k++) {
        int e = (int)((unit >> (4 * k)) & 0xF);
        if (e >= 8) e -= 16;
        if (!e) continue;
        int w = e == 1 ? snprintf(out + o, cap - o, "%s%s", o ? "·" : "", base[k])
                       : snprintf(out + o, cap - o, "%s%s^%d", o ? "·" : "", base[k], e);
        if (w < 0 || (size_t)w >= cap - o) break;
        o += (size_t)w;
    }
    if (exp && o < cap) snprintf(out + o, cap - o, " ×10^%d", exp);
}

uint32_t usa_hid_app_usage(const uint8_t *rd, int len)
{
    int o = 0;
    item_t it;
    uint16_t page = 0;
    uint32_t usage = 0;
    while (next_item(rd, len, &o, &it)) {
        if (it.type == 1 && it.tag == 0) page = (uint16_t)it.u;
        else if (it.type == 2 && it.tag == 0) usage = it.size == 4 ? it.u : (uint32_t)page << 16 | (it.u & 0xFFFF);
        else if (it.type == 0 && it.tag == 0xA && it.u == 1) return usage;
    }
    return 0;
}

int usa_hid_listing(const uint8_t *rd, int len, char *out, int cap)
{
    int o = 0, w = 0, depth = 0;
    item_t it;
    uint16_t page = 0;
    out[0] = 0;
    while (w < cap - 1) {
        int at = o;
        if (!next_item(rd, len, &o, &it)) break;
        char hex[16] = "", txt[96] = "";
        int hn = 0;
        for (int i = at; i < o && i < at + 5 && hn < (int)sizeof hex - 3; i++) hn += snprintf(hex + hn, sizeof hex - (size_t)hn, "%02X ", rd[i]);
        if (it.type == 0) {
            switch (it.tag) {
            case 0x8:
            case 0x9:
            case 0xB: {
                char fl[64];
                flags_text(it.u, it.tag != 0x8, fl, sizeof fl);
                snprintf(txt, sizeof txt, "%s (%s)", it.tag == 0x8 ? "Input" : it.tag == 0x9 ? "Output" : "Feature", fl);
                break;
            }
            case 0xA: {
                static const char *const C[] = { "Physical", "Application", "Logical", "Report", "Named Array",
                                                 "Usage Switch", "Usage Modifier" };
                snprintf(txt, sizeof txt, "Collection (%s)", it.u < 7 ? C[it.u] : it.u >= 0x80 ? "Vendor" : "Reserved");
                break;
            }
            case 0xC: snprintf(txt, sizeof txt, "End Collection"); break;
            default: snprintf(txt, sizeof txt, "Main 0x%X", it.tag); break;
            }
        } else if (it.type == 1) {
            switch (it.tag) {
            case 0x0: {
                page = (uint16_t)it.u;
                const char *n = usa_hid_page_name(page);
                if (n) snprintf(txt, sizeof txt, "Usage Page (%s)", n);
                else snprintf(txt, sizeof txt, "Usage Page (0x%04X)", page);
                break;
            }
            case 0x1: snprintf(txt, sizeof txt, "Logical Minimum (%d)", (int)it.s); break;
            case 0x2: snprintf(txt, sizeof txt, "Logical Maximum (%d)", (int)it.s); break;
            case 0x3: snprintf(txt, sizeof txt, "Physical Minimum (%d)", (int)it.s); break;
            case 0x4: snprintf(txt, sizeof txt, "Physical Maximum (%d)", (int)it.s); break;
            case 0x5: snprintf(txt, sizeof txt, "Unit Exponent (%d)", (int)((it.u & 0xF) >= 8 ? (int)(it.u & 0xF) - 16 : (int)(it.u & 0xF))); break;
            case 0x6: {
                char u[48];
                unit_text(it.u, 0, u, sizeof u);
                snprintf(txt, sizeof txt, "Unit (%s)", u);
                break;
            }
            case 0x7: snprintf(txt, sizeof txt, "Report Size (%u)", (unsigned)it.u); break;
            case 0x8: snprintf(txt, sizeof txt, "Report ID (%u)", (unsigned)it.u); break;
            case 0x9: snprintf(txt, sizeof txt, "Report Count (%u)", (unsigned)it.u); break;
            case 0xA: snprintf(txt, sizeof txt, "Push"); break;
            case 0xB: snprintf(txt, sizeof txt, "Pop"); break;
            default: snprintf(txt, sizeof txt, "Global 0x%X", it.tag); break;
            }
        } else if (it.type == 2) {
            char un[48];
            uint32_t full = it.size == 4 ? it.u : (uint32_t)page << 16 | (it.u & 0xFFFF);
            usa_hid_usage_name(full, un, sizeof un);
            switch (it.tag) {
            case 0x0: snprintf(txt, sizeof txt, "Usage (%s)", un); break;
            case 0x1: snprintf(txt, sizeof txt, "Usage Minimum (%s)", un); break;
            case 0x2: snprintf(txt, sizeof txt, "Usage Maximum (%s)", un); break;
            case 0x3: snprintf(txt, sizeof txt, "Designator Index (%u)", (unsigned)it.u); break;
            case 0x7: snprintf(txt, sizeof txt, "String Index (%u)", (unsigned)it.u); break;
            case 0xA: snprintf(txt, sizeof txt, "Delimiter (%s)", it.u ? "Open" : "Close"); break;
            default: snprintf(txt, sizeof txt, "Local 0x%X (%u)", it.tag, (unsigned)it.u); break;
            }
        } else snprintf(txt, sizeof txt, "Long item (%u bytes)", it.size);
        if (it.type == 0 && it.tag == 0xC && depth) depth--;
        w += snprintf(out + w, (size_t)(cap - w), "%s%-12s %*s%s", w ? "\n" : "", hex, depth * 2, "", txt);
        if (w >= cap) {
            w = cap - 1;
            break;
        }
        if (it.type == 0 && it.tag == 0xA) depth++;
    }
    if (o < len && w < cap - 1)
        w += snprintf(out + w, (size_t)(cap - w), _("\n(se corta en el byte %d de %d)"), o, len);
    if (w >= cap) w = cap - 1;
    return w;
}

/* ---- fields ---- */

typedef struct {
    uint16_t page;
    int32_t  lmin, lmax;
    uint32_t lmax_u;
    uint32_t unit;
    int8_t   unit_exp;
    uint8_t  size, id;
    uint16_t count;
} glob_t;

void usa_hid_parse(const uint8_t *rd, int len, usa_hparse_t *p)
{
    memset(p, 0, sizeof *p);
    static uint16_t bits[3][256];
    memset(bits, 0, sizeof bits);
    glob_t g = { 0 }, stack[4];
    int sp = 0;
    uint32_t usages[USA_HF_USAGES];
    int nus = 0;
    uint32_t umin = 0, umax = 0;
    bool has_min = false, has_max = false;
    uint32_t app = 0, last_usage = 0;
    int depth = 0;
    item_t it;
    int o = 0;
    while (next_item(rd, len, &o, &it)) {
        if (it.type == 1) {
            switch (it.tag) {
            case 0x0: g.page = (uint16_t)it.u; break;
            case 0x1: g.lmin = it.s; break;
            case 0x2: g.lmax = it.s; g.lmax_u = it.u; break;
            case 0x5: g.unit_exp = (int8_t)((it.u & 0xF) >= 8 ? (int)(it.u & 0xF) - 16 : (int)(it.u & 0xF)); break;
            case 0x6: g.unit = it.u; break;
            case 0x7: g.size = (uint8_t)(it.u > 32 ? 32 : it.u); break;
            case 0x8: g.id = (uint8_t)it.u; p->ids = true; break;
            case 0x9: g.count = (uint16_t)(it.u > 4096 ? 4096 : it.u); break;
            case 0xA: if (sp < 4) stack[sp++] = g; break;
            case 0xB: if (sp) g = stack[--sp]; break;
            }
        } else if (it.type == 2) {
            uint32_t full = it.size == 4 ? it.u : (uint32_t)g.page << 16 | (it.u & 0xFFFF);
            if (it.tag == 0) {
                if (nus < USA_HF_USAGES) usages[nus++] = full;
                last_usage = full;
            } else if (it.tag == 1) {
                umin = full;
                has_min = true;
            } else if (it.tag == 2) {
                umax = full;
                has_max = true;
            }
        } else if (it.type == 0) {
            if (it.tag == 0xA) {
                if (it.u == 1 && depth == 0) app = nus ? usages[0] : last_usage;
                depth++;
            } else if (it.tag == 0xC) {
                if (depth) depth--;
            } else if (it.tag == 0x8 || it.tag == 0x9 || it.tag == 0xB) {
                int kind = it.tag == 0x8 ? 0 : it.tag == 0x9 ? 1 : 2;
                if (p->nf < USA_HF_MAX) {
                    usa_hfield_t *f = &p->f[p->nf++];
                    memset(f, 0, sizeof *f);
                    f->kind = (uint8_t)kind;
                    f->report_id = g.id;
                    f->bit_off = bits[kind][g.id];
                    f->size = g.size;
                    f->count = g.count;
                    f->flags = (uint16_t)it.u;
                    f->page = g.page;
                    f->lmin = g.lmin;
                    f->lmax = g.lmax;
                    /* a maximum that only looks negative because of its size (25 FF) */
                    if (f->lmin >= 0 && f->lmax < 0) f->lmax = (int32_t)g.lmax_u;
                    f->unit = g.unit;
                    f->unit_exp = g.unit_exp;
                    f->app = app;
                    if (has_min && has_max) {
                        f->umin = umin;
                        f->umax = umax;
                    }
                    memcpy(f->usages, usages, sizeof(uint32_t) * (size_t)nus);
                    f->nusages = (uint8_t)nus;
                }
                uint32_t nb = (uint32_t)bits[kind][g.id] + (uint32_t)g.size * g.count;
                bits[kind][g.id] = (uint16_t)(nb > 65535 ? 65535 : nb);
            }
            nus = 0;
            has_min = has_max = false;
            umin = umax = 0;
        }
    }
    if (o < len) snprintf(p->error, sizeof p->error, _("se corta en el byte %d de %d"), o, len);
    for (int k = 0; k < 3; k++)
        for (int id = 0; id < 256; id++) p->bytes[k][id] = (bits[k][id] + 7) / 8;
}

static void field_usages(const usa_hfield_t *f, char *out, size_t cap)
{
    char a[48], b[48];
    if (f->umax >= f->umin && (f->umin || f->umax)) {
        usa_hid_usage_name(f->umin, a, sizeof a);
        usa_hid_usage_name(f->umax, b, sizeof b);
        snprintf(out, cap, "%s .. %s", a, b);
        return;
    }
    size_t o = 0;
    out[0] = 0;
    for (int i = 0; i < f->nusages && o < cap; i++) {
        usa_hid_usage_name(f->usages[i], a, sizeof a);
        int w = snprintf(out + o, cap - o, "%s%s", o ? ", " : "", a);
        if (w < 0) break;
        o += (size_t)w;
    }
    if (!o) snprintf(out, cap, "%s", (f->flags & 1) ? _("relleno") : _("sin uso"));
}

int usa_hid_fields_text(const usa_hparse_t *p, char *out, int cap)
{
    static const char *const KIND[] = { N_("Entrada"), N_("Salida"), N_("Característica") };
    int w = 0;
    out[0] = 0;
    for (int k = 0; k < 3; k++)
        for (int id = 0; id < 256; id++) {
            if (!p->bytes[k][id]) continue;
            if (w >= cap - 1) break;
            if (p->ids) w += snprintf(out + w, (size_t)(cap - w), _("%s%s, reporte %d: %d bytes (más el del número)"),
                                      w ? "\n\n" : "", _(KIND[k]), id, p->bytes[k][id]);
            else w += snprintf(out + w, (size_t)(cap - w), _("%s%s: %d bytes"), w ? "\n\n" : "", _(KIND[k]), p->bytes[k][id]);
            for (int i = 0; i < p->nf && w < cap - 1; i++) {
                const usa_hfield_t *f = &p->f[i];
                if (f->kind != k || f->report_id != id) continue;
                char us[160], fl[64], un[48] = "";
                field_usages(f, us, sizeof us);
                flags_text(f->flags, k > 0, fl, sizeof fl);
                int last = f->bit_off + f->size * f->count - 1;
                if (f->unit) {
                    char u[40];
                    unit_text(f->unit, f->unit_exp, u, sizeof u);
                    snprintf(un, sizeof un, " · %s", u);
                }
                if (f->flags & 1)
                    w += snprintf(out + w, (size_t)(cap - w), _("\n  bits %d-%d: %d × %d bits, %s"), f->bit_off, last, f->count,
                                  f->size, us);
                else
                    w += snprintf(out + w, (size_t)(cap - w), _("\n  bits %d-%d: %d × %d bits · %s · %d..%d%s · %s"), f->bit_off,
                                  last, f->count, f->size, us, (int)f->lmin, (int)f->lmax, un, fl);
            }
        }
    if (w >= cap) w = cap - 1;
    if (!w) w = snprintf(out, (size_t)cap, "%s", _("No describe ningún reporte."));
    return w;
}

static uint32_t get_bits(const uint8_t *d, int len, int bit, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        int b = bit + i;
        if (b / 8 >= len) break;
        if ((d[b / 8] >> (b % 8)) & 1) v |= 1u << i;
    }
    return v;
}

int usa_hid_decode(const usa_hparse_t *p, const uint8_t *r, int len, char *out, int cap)
{
    int w = 0;
    out[0] = 0;
    uint8_t id = 0;
    if (p->ids && len > 0) {
        id = r[0];
        r++;
        len--;
        w += snprintf(out, (size_t)cap, _("Reporte %d"), id);
    }
    for (int i = 0; i < p->nf && w < cap - 1; i++) {
        const usa_hfield_t *f = &p->f[i];
        if (f->kind != 0 || f->report_id != id || (f->flags & 1) || !f->size) continue;
        bool sgn = f->lmin < 0;
        if ((f->flags & 2) && f->size == 1) {
            /* one-bit variables (buttons, modifiers): the ones that are on,
             * after the range they come from ("Left Control .. Right GUI") */
            char rn[96];
            field_usages(f, rn, sizeof rn);
            w += snprintf(out + w, (size_t)(cap - w), "%s%s:", w ? "\n" : "", rn);
            int on = 0;
            for (int k = 0; k < f->count && w < cap - 1; k++) {
                int bit = f->bit_off + k;
                if (bit >= len * 8) break;
                if (!get_bits(r, len, bit, 1)) continue;
                uint32_t u = f->nusages ? f->usages[k < f->nusages ? k : f->nusages - 1]
                           : f->umax >= f->umin && (f->umin || f->umax) ? f->umin + (uint32_t)k : 0;
                char un[48];
                usa_hid_usage_name(u, un, sizeof un);
                w += snprintf(out + w, (size_t)(cap - w), "%s %s", on ? "," : "", un);
                on++;
            }
            if (!on && w < cap - 1) w += snprintf(out + w, (size_t)(cap - w), " %s", _("nada"));
        } else if (f->flags & 2) {
            /* variables: a value per usage */
            w += snprintf(out + w, (size_t)(cap - w), "%s", w ? "\n" : "");
            for (int k = 0; k < f->count && w < cap - 1; k++) {
                int bit = f->bit_off + k * f->size;
                if (bit + f->size > len * 8) break;
                uint32_t v = get_bits(r, len, bit, f->size);
                int32_t sv = (int32_t)v;
                if (sgn && f->size < 32 && (v >> (f->size - 1)) & 1) sv = (int32_t)(v | ~0u << f->size);
                uint32_t u = f->nusages ? f->usages[k < f->nusages ? k : f->nusages - 1]
                           : f->umax >= f->umin && (f->umin || f->umax) ? (f->umin + (uint32_t)k <= f->umax ? f->umin + (uint32_t)k : f->umax)
                           : 0;
                char un[48];
                usa_hid_usage_name(u, un, sizeof un);
                w += snprintf(out + w, (size_t)(cap - w), "%s%s = %d", k ? ", " : "", un, (int)(sgn ? sv : (int32_t)v));
            }
        } else {
            /* an array: each slot names a usage that is on */
            w += snprintf(out + w, (size_t)(cap - w), "%s%s:", w ? "\n" : "", usa_hid_page_name(f->page) ? usa_hid_page_name(f->page) : "Array");
            int on = 0;
            for (int k = 0; k < f->count && w < cap - 1; k++) {
                int bit = f->bit_off + k * f->size;
                if (bit + f->size > len * 8) break;
                int32_t v = (int32_t)get_bits(r, len, bit, f->size);
                if (sgn && f->size < 32 && (v >> (f->size - 1)) & 1) v = (int32_t)((uint32_t)v | ~0u << f->size);
                if (v < f->lmin || v > f->lmax) continue;
                uint32_t idx = (uint32_t)(v - f->lmin), u;
                if (f->nusages) u = idx < f->nusages ? f->usages[idx] : 0;
                else u = f->umin + idx;
                if ((u & 0xFFFF) == 0) continue;
                char un[48];
                usa_hid_usage_name(u, un, sizeof un);
                w += snprintf(out + w, (size_t)(cap - w), "%s %s", on ? "," : "", un);
                on++;
            }
            if (!on && w < cap - 1) w += snprintf(out + w, (size_t)(cap - w), " %s", _("nada"));
        }
    }
    if (w >= cap) w = cap - 1;
    return w;
}
