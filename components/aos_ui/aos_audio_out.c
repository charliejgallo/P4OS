/*
 * P4OS - where the sound goes: the picker of network speakers (2026-12-06),
 * opened from the button on the Control Centre's now-playing tile, as the
 * iPhone's AirPlay picker. The board's own speaker first, then what the
 * search finds (aos_hal_netout_*, aos_netout.c): DLNA renderers, Google Cast
 * devices and AirPlay receivers, each with its kind. A tap chooses; the
 * line at the bottom says how it goes.
 *
 * A sheet on the top layer, over the panel. While it is open a timer looks
 * at the list and the state twice a second and rebuilds the rows only when
 * either changed; a search starts as it opens and again every twenty
 * seconds. Its objects are LVGL's (PSRAM).
 */
#include "aos_internal.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_sys_glyphs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ROWS 16

static struct {
    lv_obj_t   *sheet, *list, *status;
    lv_timer_t *timer;
    aos_netout_dev_t devs[MAX_ROWS];
    int         n;
    char        sig[256];           /* what the rows show, to rebuild only on a change */
    uint32_t    ticks;
} P;

/* a session's or a device's reason, as words */
static const char *why_text(const char *why, char *buf, size_t n)
{
    static const struct { const char *code, *text; } W[] = {
        { "encrypted", N_("Pide cifrado (sólo AirPlay 2)") },
        { "no-udp", N_("No acepta este formato") },
        { "no-alac", N_("No acepta este formato") },
        { "no-avtransport", N_("No acepta que le pasen audio") },
        { "no-network", N_("Sin red") },
        { "not-fetched", N_("No vino a buscar el audio") },
        { "stopped", N_("Lo detuvieron desde el parlante") },
        { "closed", N_("Se cortó la conexión") },
        { "silent", N_("Se cortó la conexión") },
        { "not-launched", N_("No abrió su reproductor") },
        { "media-error", N_("No pudo reproducir el audio") },
        { "gone", N_("Ya no está en la red") },
        { "no-memory", N_("Sin memoria") },
        { "no-ports", N_("Sin puertos libres") },
    };
    for (size_t i = 0; i < sizeof W / sizeof W[0]; i++)
        if (!strcmp(why, W[i].code)) return _(W[i].text);
    if (!strncmp(why, "unreachable", 11)) return _("No contesta");
    if (!strncmp(why, "refused:", 8)) {
        snprintf(buf, n, _("Lo rechazó (%s)"), why + 8);
        return buf;
    }
    return why;
}

static const char *kind_glyph(int kind)
{
    return kind == AOS_NETOUT_CAST ? AOS_SYM_CAST_AUDIO : kind == AOS_NETOUT_AIRPLAY ? AOS_SYM_CAST_VARIANT
         : kind == AOS_NETOUT_DLNA ? AOS_SYM_SPEAKER_WIRELESS : AOS_SYM_SPEAKER;
}

static const char *kind_name(int kind)
{
    return kind == AOS_NETOUT_CAST ? "Google Cast" : kind == AOS_NETOUT_AIRPLAY ? "AirPlay" : kind == AOS_NETOUT_DLNA ? "DLNA" : "";
}

static void close_sheet(void)
{
    if (P.timer) lv_timer_delete(P.timer);
    P.timer = NULL;
    if (P.sheet) lv_obj_delete_async(P.sheet);
    P.sheet = NULL;
}

static void dim_clicked(lv_event_t *e)
{
    if (lv_event_get_target(e) == P.sheet) close_sheet();
}

static void row_clicked(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0) aos_hal_netout_select(NULL);
    else if (i < P.n && P.devs[i].usable) aos_hal_netout_select(P.devs[i].id);
    P.sig[0] = 0;                   /* rebuilt on the next tick, with the new state */
}

static lv_obj_t *row(const char *glyph, const char *text, const char *sub, bool on, bool usable, int index)
{
    lv_obj_t *r = lv_obj_create(P.list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, AOS_UI_ROW_H, 0);
    lv_obj_set_style_bg_color(r, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, 22, 0);
    lv_obj_set_style_pad_hor(r, 22, 0);
    lv_obj_set_style_pad_ver(r, 12, 0);
    lv_obj_set_style_pad_column(r, 18, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    if (!usable) lv_obj_set_style_opa(r, LV_OPA_50, 0);
    aos_label(r, glyph, &aos_sym_44, on ? AOS_C_ACCENT : lv_color_white());
    lv_obj_t *col = lv_obj_create(r);
    lv_obj_remove_style_all(col);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *l = aos_label(col, text, aos_font_body, lv_color_white());
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    if (sub && sub[0]) {
        lv_obj_t *s = aos_label(col, sub, aos_font_small, AOS_C_DIM);
        lv_obj_set_width(s, LV_PCT(100));
        lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
    }
    if (on) aos_label(r, AOS_SYM_CHECK, &aos_sym_44, AOS_C_ACCENT);
    aos_make_decorative(r);
    if (usable) {
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, row_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)index);
    }
    return r;
}

static void refresh(void)
{
    aos_netout_status_t st;
    aos_hal_netout_status(&st);
    P.n = aos_hal_netout_devices(P.devs, MAX_ROWS);
    bool busy = st.state == AOS_NETOUT_CONNECTING || st.state == AOS_NETOUT_PLAYING;

    char sig[sizeof P.sig];
    int o = snprintf(sig, sizeof sig, "%d|%s|%d", (int)st.state, st.dev.id, aos_hal_netout_scanning());
    for (int i = 0; i < P.n && o < (int)sizeof sig - 8; i++)
        o += snprintf(sig + o, sizeof sig - (size_t)o, "|%.20s%d", P.devs[i].id, P.devs[i].usable);
    if (!strcmp(sig, P.sig)) return;
    snprintf(P.sig, sizeof P.sig, "%s", sig);

    lv_obj_clean(P.list);
    row(AOS_SYM_SPEAKER, _("Esta placa"), _("Su parlante"), !busy, true, -1);
    char buf[96];
    for (int i = 0; i < P.n; i++) {
        const aos_netout_dev_t *d = &P.devs[i];
        bool on = busy && !strcmp(d->id, st.dev.id);
        const char *sub = d->usable ? kind_name(d->kind) : why_text(d->why, buf, sizeof buf);
        char subl[96];
        if (d->usable) snprintf(subl, sizeof subl, "%s · %s", sub, d->host);
        else snprintf(subl, sizeof subl, "%s · %s", kind_name(d->kind), sub);
        row(kind_glyph(d->kind), d->name, subl, on, d->usable, i);
    }

    /* the line at the bottom */
    char line[160];
    switch (st.state) {
    case AOS_NETOUT_CONNECTING:
        snprintf(line, sizeof line, _("Conectando con %s…"), st.dev.name);
        break;
    case AOS_NETOUT_PLAYING:
        snprintf(line, sizeof line, _("Sonando en %s (llega uno o dos segundos tarde)"), st.dev.name);
        break;
    case AOS_NETOUT_FAILED:
        snprintf(line, sizeof line, _("%s: %s. Vuelve a sonar en la placa."), st.dev.name, why_text(st.why, buf, sizeof buf));
        break;
    default:
        snprintf(line, sizeof line, "%s", aos_hal_netout_scanning() ? _("Buscando parlantes en la red…")
                                         : P.n ? _("Tocá uno para que el sonido salga por ahí.")
                                               : _("No encontré parlantes en la red."));
    }
    lv_label_set_text(P.status, line);
}

static void tick(lv_timer_t *t)
{
    (void)t;
    if (!P.sheet) return;
    if (++P.ticks % 40 == 0 && !aos_hal_netout_scanning()) aos_hal_netout_scan();    /* every 20 s */
    refresh();
}

void aos_audio_out_open(void)
{
    if (P.sheet) return;
    const aos_geo_t *g = aos_ui_geo();
    memset(&P, 0, sizeof P);
    aos_hal_netout_scan();

    P.sheet = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(P.sheet);
    lv_obj_set_size(P.sheet, g->w, g->h);
    lv_obj_set_style_bg_color(P.sheet, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(P.sheet, LV_OPA_60, 0);
    lv_obj_add_flag(P.sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(P.sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(P.sheet, dim_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *p = lv_obj_create(P.sheet);
    lv_obj_remove_style_all(p);
    lv_obj_set_width(p, g->landscape ? g->w * 3 / 5 : g->w);
    lv_obj_set_height(p, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(p, g->h * 80 / 100, 0);
    lv_obj_set_style_bg_color(p, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 40, 0);
    lv_obj_set_style_pad_hor(p, 28, 0);
    lv_obj_set_style_pad_top(p, 24, 0);
    lv_obj_set_style_pad_bottom(p, 76, 0);
    lv_obj_set_style_pad_row(p, 14, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(p, LV_ALIGN_BOTTOM_MID, 0, 48);

    lv_obj_t *head = lv_obj_create(p);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 16, 0);
    aos_label(head, AOS_SYM_CAST_VARIANT, &aos_sym_44, AOS_C_ACCENT);
    aos_label(head, _("Salida de audio"), aos_font_title, lv_color_white());
    aos_make_decorative(head);

    P.list = lv_obj_create(p);
    lv_obj_remove_style_all(P.list);
    lv_obj_set_width(P.list, LV_PCT(100));
    lv_obj_set_height(P.list, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(P.list, g->h * 55 / 100, 0);
    lv_obj_set_flex_flow(P.list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(P.list, 10, 0);
    lv_obj_set_scroll_dir(P.list, LV_DIR_VER);

    P.status = aos_label(p, "", aos_font_small, AOS_C_DIM);
    lv_obj_set_width(P.status, LV_PCT(100));
    lv_label_set_long_mode(P.status, LV_LABEL_LONG_MODE_WRAP);

    refresh();
    P.timer = lv_timer_create(tick, 500, NULL);
}

bool aos_audio_out_close(void)
{
    if (!P.sheet) return false;
    close_sheet();
    return true;
}
