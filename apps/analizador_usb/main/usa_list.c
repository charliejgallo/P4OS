/*
 * P4OS - USB analyser: the list of what is plugged in.
 *
 * Grouped by the port it hangs from (21/23 is the Full-Speed controller,
 * 25/27 the High-Speed one), behind a hub or not; the hubs themselves are
 * not announced to the host's clients, so they are not listed, only what
 * hangs from them, with the hub's port. A card per device; tap it for its
 * descriptors. The list is rebuilt when the thread's changes, but never
 * under a finger (the row pressed would vanish before the release).
 */
#include "usa.h"

#include "aos_i18n.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <string.h>

static void dev_cb(lv_event_t *e)
{
    uint32_t key = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    uint8_t addr = 0;
    usa_lock();
    for (int i = 0; i < usa_sh.ndevs; i++)
        if (usa_sh.devs[i].key == key) addr = usa_sh.devs[i].d.addr;
    usa_unlock();
    if (addr) usa_show_device(addr, key);
}

void usa_list_build(lv_obj_t *root)
{
    const int32_t pad = 20;
    lv_obj_t *t = aos_label(root, _("Analizador USB"), aos_font_title, AOS_C_TEXT);
    lv_obj_set_pos(t, pad, 12);
    usa_ui.list_status = aos_label(root, "", aos_font_caption, AOS_C_DIM);
    lv_obj_set_width(usa_ui.list_status, usa_ui.W - 2 * pad);
    lv_label_set_long_mode(usa_ui.list_status, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(usa_ui.list_status, pad, 64);
    int32_t y = 64 + 2 * lv_font_get_line_height(aos_font_caption) + 12;
    usa_ui.list = usa_column(root, usa_ui.W - 2 * pad, usa_ui.H - y);
    lv_obj_set_pos(usa_ui.list, pad, y);
    usa_ui.list_gen_shown = 0;
    usa_list_refresh(true);
}

static void add_card(lv_obj_t *parent, const usa_dev_t *v, int32_t w)
{
    char buf[256], a[96], b[96];
    lv_obj_t *c = usa_card(parent);
    lv_obj_set_width(c, w);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(c, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_add_event_cb(c, dev_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)v->key);

    /* the name: the product's string, or the host's, or the IDs */
    const char *prod = v->product[0] ? v->product : v->d.product;
    const char *vend = v->vendor[0] ? v->vendor : v->d.vendor;
    if (prod[0]) usa_safe(a, sizeof a, prod);
    else snprintf(a, sizeof a, "%04x:%04x", v->d.vid, v->d.pid);
    lv_obj_t *l = aos_label(c, a, aos_font_body, AOS_C_TEXT);
    lv_obj_set_size(l, LV_PCT(100), lv_font_get_line_height(aos_font_body));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);

    usa_safe(b, sizeof b, vend);
    snprintf(buf, sizeof buf, "%04X:%04X%s%s · %s", v->d.vid, v->d.pid, b[0] ? " · " : "", b,
             usa_speed_name(v->d.speed));
    lv_obj_t *ids = usa_text(c, buf, aos_font_small, AOS_C_ACCENT);
    (void)ids;

    uint8_t cls = v->probed && !v->probe_failed && v->dclass && v->dclass != 0xEF ? v->dclass : v->d.cls;
    uint8_t sub = cls == v->d.cls ? v->d.sub : v->dsub;
    usa_class_text(cls, sub, cls == v->dclass ? v->dproto : 0, a, sizeof a);
    int n = snprintf(buf, sizeof buf, _("Clase: %s"), a);
    if (v->serial[0]) {
        usa_safe(b, sizeof b, v->serial);
        n += snprintf(buf + n, sizeof buf - (size_t)n, _("\nN.º de serie: %s"), b);
    }
    if (v->d.hub_port && v->hub_product[0]) {
        usa_safe(b, sizeof b, v->hub_product);
        snprintf(buf + n, sizeof buf - (size_t)n, _("\nPuerto %d del hub «%s» en los %s · dirección %d"), v->d.hub_port, b,
                 usa_port_name(v->d.port), v->d.addr);
    } else if (v->d.hub_port)
        snprintf(buf + n, sizeof buf - (size_t)n, _("\nPuerto %d del hub en los %s · dirección %d"), v->d.hub_port,
                 usa_port_name(v->d.port), v->d.addr);
    else snprintf(buf + n, sizeof buf - (size_t)n, _("\nDirecto en los %s · dirección %d"), usa_port_name(v->d.port), v->d.addr);
    usa_text(c, buf, aos_font_caption, AOS_C_DIM);

    lv_color_t pc;
    if (v->probe_failed && !v->has_power) {
        snprintf(buf, sizeof buf, "%s", v->other[0] ? _("Otra app lo tiene abierto: no se pudo leer más") : _("No se pudo leer más"));
        pc = AOS_C_ORANGE;
    } else if (!v->probed) {
        snprintf(buf, sizeof buf, "%s", _("Leyendo..."));
        pc = AOS_C_DIM;
    } else usa_power_text(v, buf, sizeof buf, &pc);
    usa_text(c, buf, aos_font_caption, pc);

    if (v->system) {
        usa_uses_text(v->uses, a, sizeof a);
        snprintf(buf, sizeof buf, _("Lo usa el sistema: %s. Se ve en sólo lectura."), a);
        usa_text(c, buf, aos_font_caption, AOS_C_ORANGE);
    } else if (v->other[0]) {
        snprintf(buf, sizeof buf, _("Lo abrió una app: %s"), v->other);
        usa_text(c, buf, aos_font_caption, AOS_C_YELLOW);
    } else usa_text(c, _("Libre: nada del sistema lo usa"), aos_font_caption, AOS_C_GREEN);
    aos_make_decorative(c);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
}

static int by_port(const void *x, const void *y)
{
    const usa_dev_t *a = x, *b = y;
    if (a->d.port != b->d.port) return a->d.port == AOS_HAL_USB_HOST_HEADER ? -1 : 1;
    if (a->d.hub_port != b->d.hub_port) return a->d.hub_port - b->d.hub_port;
    return a->d.addr - b->d.addr;
}

void usa_list_refresh(bool force)
{
    if (!usa_ui.list) return;
    usa_lock();
    uint32_t gen = usa_sh.list_gen;
    usa_unlock();
    if (!force && (gen == usa_ui.list_gen_shown || usa_finger_down())) return;
    usa_ui.list_gen_shown = gen;

    static usa_dev_t devs[USA_DEV_MAX];
    usa_lock();
    int n = usa_sh.ndevs;
    bool on = usa_sh.host_on;
    memcpy(devs, usa_sh.devs, sizeof(usa_dev_t) * (size_t)n);
    usa_unlock();
    qsort(devs, (size_t)n, sizeof devs[0], by_port);

    char buf[200];
    if (!on) {
        lv_label_set_text(usa_ui.list_status, _("El host USB está apagado. Se prende en Ajustes, USB, \"Host USB\"."));
        lv_obj_set_style_text_color(usa_ui.list_status, AOS_C_ORANGE, 0);
    } else {
        int sys = 0;
        for (int i = 0; i < n; i++) sys += devs[i].system;
        snprintf(buf, sizeof buf, n == 1 ? _("%d dispositivo en el host, %d en uso por el sistema. Tocá uno para ver todo.")
                                         : _("%d dispositivos en el host, %d en uso por el sistema. Tocá uno para ver todo."), n, sys);
        lv_label_set_text(usa_ui.list_status, buf);
        lv_obj_set_style_text_color(usa_ui.list_status, AOS_C_DIM, 0);
    }

    int32_t sy = lv_obj_get_scroll_y(usa_ui.list);
    lv_obj_clean(usa_ui.list);
    if (on && !n) {
        lv_obj_t *c = usa_card(usa_ui.list);
        usa_text(c, _("No hay nada enchufado"), aos_font_body, AOS_C_TEXT);
        usa_text(c, _("Los dispositivos van al conector de 40 pines: 5 V en el pin 1 o 3, GND en el 5, y D- y D+ en los pines 21 y 23 "
                      "(Full Speed) o 25 y 27 (High Speed). Con un hub entran varios."),
                 aos_font_caption, AOS_C_DIM);
        return;
    }
    lv_obj_update_layout(usa_ui.list);
    int32_t w = lv_obj_get_content_width(usa_ui.list);
    int32_t cw = usa_ui.land ? (w - 12) / 2 : w;
    lv_obj_t *row = NULL;
    int last_port = -1, last_hub = -1;
    for (int i = 0; i < n; i++) {
        const usa_dev_t *v = &devs[i];
        int hub = v->d.hub_port ? 1 : 0;
        if (v->d.port != last_port || hub != last_hub) {
            last_port = v->d.port;
            last_hub = hub;
            snprintf(buf, sizeof buf, "%s · %s%s", usa_port_name(v->d.port),
                     v->d.port == AOS_HAL_USB_HOST_HEADER ? _("controlador Full Speed") : _("controlador High Speed"),
                     hub ? _(" · detrás de un hub") : "");
            lv_obj_t *h = usa_text(usa_ui.list, buf, aos_font_small, AOS_C_DIM);
            lv_obj_set_style_pad_top(h, 8, 0);
            row = NULL;
        }
        if (usa_ui.land) {
            if (!row || lv_obj_get_child_count(row) == 2) {
                row = lv_obj_create(usa_ui.list);
                lv_obj_remove_style_all(row);
                lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
                lv_obj_set_style_pad_column(row, 12, 0);
                lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
            }
            add_card(row, v, cw);
        } else add_card(usa_ui.list, v, cw);
    }
    lv_obj_update_layout(usa_ui.list);
    lv_obj_scroll_to_y(usa_ui.list, sy, LV_ANIM_OFF);
}
