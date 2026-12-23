/*
 * P4OS - Agenda: the settings, the calendars, the subscriptions, what will
 * ring, and bringing files in (agd_ui.h).
 */
#include "agd_ui.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

/* ---- why a reminder may not be heard ------------------------------------------------------------------ */

static void bg_on_cb(lv_event_t *e)
{
    (void)e;
    AG.bg = true;
    agd_cfg_touch();
    agu_rebuild();
}

/* The reason 'i' of a set of them, translated; NULL past the last */
const char *agd_mute_text(unsigned m, int i)
{
    static const struct { unsigned bit; const char *t; } W[] = {
        { AGD_MUTE_CLOCK, N_("La placa no sabe la hora: ningún recordatorio puede sonar hasta que se conecte a Internet o la pongas en Ajustes.") },
        { AGD_MUTE_CAT, N_("Los avisos de Calendario están apagados en Ajustes, Notificaciones: los recordatorios no salen.") },
        { AGD_MUTE_CLOSED, N_("Con la app cerrada los recordatorios no suenan.") },
        { AGD_MUTE_DND, N_("No molestar está activado: los recordatorios quedan en el centro de avisos, sin sonar.") },
        { AGD_MUTE_SOUND, N_("Los avisos están en silencio en Ajustes: se ven, pero no suenan.") },
        { AGD_MUTE_VOL, N_("El volumen está en 0: se ven, pero no se escuchan.") },
    };
    for (size_t k = 0; k < sizeof W / sizeof *W; k++) if (m & W[k].bit && !i--) return _(W[k].t);
    return NULL;
}

void agd_mute_card(lv_obj_t *parent, bool all)
{
    unsigned m = agd_remind_mute();
    /* On the first page, only what makes reminders useless; the rest where
     * somebody is looking at reminders. */
    if (!all) m &= AGD_MUTE_CLOCK | AGD_MUTE_CAT | AGD_MUTE_CLOSED;
    if (!all && !agd_remind_next(0)) m &= AGD_MUTE_CLOCK;
    if (!m) return;
    lv_obj_t *k = agu_card(parent);
    lv_obj_set_style_border_width(k, 2, 0);
    lv_obj_set_style_border_color(k, AOS_C_ORANGE, 0);
    const char *t;
    for (int i = 0; (t = agd_mute_text(m, i)); i++) agu_wrap(k, t, aos_font_small, AOS_C_TEXT);
    if (m & AGD_MUTE_CLOSED) agu_btn(k, AOS_SYM_BELL_RING, _("Que suenen siempre"), AOS_C_CARD2, bg_on_cb, NULL);
}

/* ---- settings -------------------------------------------------------------------------------------------- */

static void go_cb(lv_event_t *e) { agu_go((int)(intptr_t)lv_event_get_user_data(e)); }

static void wkst_cb(lv_event_t *e)
{
    AG.wkst = (int)(intptr_t)lv_event_get_user_data(e);
    AG.ver++;
    agd_cfg_touch();
    agu_rebuild();
}

/* Another day for who was born on a 29 February: the rule of each changes */
static void feb_cb(lv_event_t *e)
{
    int to = (int)(intptr_t)lv_event_get_user_data(e);
    if (to == AG.feb29) return;
    AG.feb29 = to;
    agd_cfg_touch();
    for (int i = 0; i < AG.n; i++) {
        agd_cal_t *c = AG.c[i];
        if (c->sub) continue;
        bool any = false;
        /* the new ones go at the end: only what was there is looked at */
        for (int k = 0, n = c->n; k < n; k++) {
            agd_ev_t *b = c->ev[k];
            int y, m, d;
            if (!(b->flags & AGD_FL_BDAY)) continue;
            agd_bday_date(b, &y, &m, &d);
            if (m != 2 || d != 29) continue;
            agd_ev_t *x = agd_ev_new(AGD_EVENT), *p = NULL;
            agd_rule_t *r = agd_alloc(sizeof *r);
            if (x && r) {
                *x = *b;
                x->ovr = NULL;
                x->modified = agd_now();
                if (agd_bday_make(x, r, y, m, d, to)) p = agd_ev_dup(x);
            }
            if (p && agd_cal_add(c, p)) {
                agd_cal_del(c, b);
                k--, n--;
                any = true;
            } else
                agd_free(p);
            agd_free(r);
            agd_free(x);
        }
        if (any) agd_touch(c);
    }
    agu_rebuild();
}

static void dayat_set(int32_t v, void *ud)
{
    (void)ud;
    AG.day_at = v;
    AG.ver++;
    agd_cfg_touch();
    agu_rebuild();
}

static void dayat_cb(lv_event_t *e) { (void)e; agu_pick_time(_("Los de todo el día"), AG.day_at, dayat_set, NULL); }

static const int16_t DEF[8] = { -1, 0, 5, 10, 15, 30, 60, 1440 };

static void def_text(char *out, size_t n, int min)
{
    if (min < 0) {
        agd_copy(out, n, _("Ninguno"));
        return;
    }
    agd_alarm_t a = { .off = -min * 60 };
    agd_ui_alarm(out, n, &a, false);
    agd_ui_capital(out);
}

static void def_sheet(int now, agu_pick_t cb)
{
    static char t[8][60];
    const char *l[8];
    int on = -1;
    for (int i = 0; i < 8; i++) {
        def_text(t[i], sizeof t[i], DEF[i]);
        l[i] = t[i];
        if (DEF[i] == now) on = i;
    }
    agu_sheet(_("Recordatorio"), l, 8, on, cb, NULL);
}

static void def_set(int i, void *ud)
{
    (void)ud;
    AG.def_alarm = DEF[i];
    agd_cfg_touch();
    agu_rebuild();
}

static void def_cb(lv_event_t *e) { (void)e; def_sheet(AG.def_alarm, def_set); }

static void bg_cb(lv_event_t *e)
{
    AG.bg = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    agd_cfg_touch();
}

static void insist_cb(lv_event_t *e)
{
    AG.insist = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    agd_cfg_touch();
}

static void export_go(const agd_cal_t *c)
{
    const char *sd = aos_hal_path_sd_root();
    char p[200], base[64];
    if (!sd) {
        aos_ui_toast(_("No hay tarjeta"), 1800);
        return;
    }
    /* one that is not there yet: an export never writes over another file */
    agd_copy(base, sizeof base, c ? c->file : "agenda.ics");
    char *dot = strrchr(base, '.');
    if (dot) *dot = 0;
    for (char *q = base; *q; q++) if (*q == '/') *q = '-';
    int y, m, d;
    agd_civil(agd_today(), &y, &m, &d);
    for (int i = 0; i < 100; i++) {
        char n[12] = "";
        if (i) snprintf(n, sizeof n, "_%d", i + 1);
        snprintf(p, sizeof p, "%.80s/%.60s_%04d%02d%02d%s.ics", sd, base, y, m, d, n);
        struct stat st;
        if (stat(p, &st)) break;
    }
    if (!agd_export(c, p)) {
        aos_ui_toast(_("No se pudo exportar"), 1800);
        return;
    }
    char t[260];
    snprintf(t, sizeof t, _("Exportado en la tarjeta: %s"), p + strlen(sd) + 1);
    aos_ui_toast(t, 3500);
}

static void export_all_cb(lv_event_t *e) { (void)e; export_go(NULL); }
static void files_cb(lv_event_t *e) { (void)e; agd_files_open(); }

void agd_settings_build(lv_obj_t *page)
{
    char t[120], h[16];
    agu_bar(page, _("Atrás"), _("Ajustes"));
    lv_obj_t *b = agu_body(page), *k = agu_card(b), *r;
    snprintf(t, sizeof t, "%d", AG.n);
    agu_row(k, _("Calendarios y listas"), t, go_cb, (void *)(intptr_t)AGS_CALS);
    agu_row(k, _("Suscribirse a un calendario"), NULL, go_cb, (void *)(intptr_t)AGS_SUB);
    agu_row(k, _("Traer un archivo (.ics, .vcf)"), NULL, files_cb, NULL);
    agu_row(k, _("Exportar todo (.ics)"), NULL, export_all_cb, NULL);

    agu_head(b, _("Recordatorios"));
    k = agu_card(b);
    agu_switch(k, _("Avisar con la app cerrada"), AG.bg, bg_cb, NULL);
    agu_wrap(k, _("Agenda arranca con la placa y queda esperando sin mostrarse. Si la cerrás desde las apps abiertas, no avisa hasta que la vuelvas a abrir."), aos_font_small, AOS_C_DIM);
    agu_switch(k, _("Insistir hasta que lo vea"), AG.insist, insist_cb, NULL);
    def_text(t, sizeof t, AG.def_alarm);
    agu_row(k, _("En los eventos nuevos"), t, def_cb, NULL);
    agd_ui_hour(h, sizeof h, AG.day_at * 60);
    agu_row(k, _("Los de todo el día"), h, dayat_cb, NULL);
    agu_row(k, _("Próximos avisos"), NULL, go_cb, (void *)(intptr_t)AGS_REMIND);

    agu_head(b, _("La semana empieza el"));
    r = agu_chips(b);
    static const int8_t WS[3] = { 0, 6, 5 };
    for (int i = 0; i < 3; i++) {
        agd_copy(t, sizeof t, agd_wd_name(WS[i]));
        agd_ui_capital(t);
        agu_chip(r, t, AG.wkst == WS[i], wkst_cb, (void *)(intptr_t)WS[i]);
    }
    agu_head(b, _("Cumpleaños del 29 de febrero, los demás años"));
    r = agu_chips(b);
    agu_chip(r, _("El 28 de febrero"), AG.feb29 == AGD_FEB28, feb_cb, (void *)(intptr_t)AGD_FEB28);
    agu_chip(r, _("El 1 de marzo"), AG.feb29 == AGD_MAR1, feb_cb, (void *)(intptr_t)AGD_MAR1);
}

/* ---- the calendars ------------------------------------------------------------------------------------------- */

static agd_cal_t *cal_of(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    return i >= 0 && i < AG.n ? AG.c[i] : NULL;
}

static void cal_go_cb(lv_event_t *e)
{
    AU.cal = cal_of(e);
    if (AU.cal) agu_go(AGS_CAL);
}

static void vis_cb(lv_event_t *e)
{
    agd_cal_t *c = cal_of(e);
    if (!c) return;
    c->visible = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    AG.ver++;
    agd_cfg_touch();
}

static int s_kind = -1;                 /* a new calendar's, with AU.cal NULL */
static char s_name[64];
static uint32_t s_color;

void agd_cal_new(int kind)
{
    s_kind = kind;
    s_name[0] = 0;
    s_color = agd_colors[AG.n % 10];
    AU.cal = NULL;
    agu_go(AGS_CAL);
}

static void new_cb(lv_event_t *e) { agd_cal_new((int)(intptr_t)lv_event_get_user_data(e)); }

static void group(lv_obj_t *b, const char *title, int kind, bool sub)
{
    lv_obj_t *k = NULL;
    for (int i = 0; i < AG.n; i++) {
        agd_cal_t *c = AG.c[i];
        if (c->sub != sub || (!sub && c->kind != kind)) continue;
        if (!k) {
            agu_head(b, title);
            k = agu_card(b);
        }
        char t[160];
        lv_obj_t *r = agu_box(k, lv_pct(100), sub ? 96 : 80);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(r, LV_OPA_60, LV_STATE_PRESSED);
        lv_obj_add_event_cb(r, cal_go_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *d = agu_box(r, 28, 28);
        lv_obj_set_style_radius(d, 14, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(c->color), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_align(d, LV_ALIGN_LEFT_MID, 0, 0);
        int32_t w = (AU.land ? AU.W * 3 / 4 : AU.W) - 2 * AOS_UI_PAD - 48 - 44 - 110;
        lv_obj_align(agu_text(r, c->name, aos_font_body, AOS_C_TEXT, w), LV_ALIGN_LEFT_MID, 44, sub ? -17 : 0);
        if (sub) {
            agd_ui_sub(t, sizeof t, c);
            lv_obj_align(agu_text(r, t, aos_font_caption, c->err ? AOS_C_ORANGE : AOS_C_DIM, w), LV_ALIGN_LEFT_MID, 44, 20);
        }
        lv_obj_t *s = lv_switch_create(r);
        lv_obj_set_size(s, 84, 48);
        lv_obj_set_style_bg_color(s, AOS_C_CARD2, 0);
        lv_obj_set_style_bg_color(s, AOS_C_GREEN, LV_PART_INDICATOR | LV_STATE_CHECKED);
        if (c->visible) lv_obj_add_state(s, LV_STATE_CHECKED);
        lv_obj_add_event_cb(s, vis_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
        lv_obj_align(s, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}

void agd_cals_build(lv_obj_t *page)
{
    agu_bar(page, _("Atrás"), _("Calendarios"));
    lv_obj_t *b = agu_body(page);
    group(b, _("Calendarios"), AGD_CAL_EVENTS, false);
    group(b, _("Tareas"), AGD_CAL_TASKS, false);
    group(b, _("Cumpleaños"), AGD_CAL_BDAYS, false);
    group(b, _("De afuera, sólo lectura"), 0, true);
    lv_obj_t *r = agu_chips(b);
    agu_btn(r, AOS_SYM_PLUS, _("Calendario"), AOS_C_CARD, new_cb, (void *)(intptr_t)AGD_CAL_EVENTS);
    agu_btn(r, AOS_SYM_PLUS, _("Lista de tareas"), AOS_C_CARD, new_cb, (void *)(intptr_t)AGD_CAL_TASKS);
    agu_btn(r, AOS_SYM_WEB, _("Suscribirse"), AOS_C_CARD, go_cb, (void *)(intptr_t)AGS_SUB);
}

/* ---- one calendar ------------------------------------------------------------------------------------------------ */

static agd_cal_t *cal_now(void)
{
    return AU.cal && agd_cal_index(AU.cal) >= 0 ? AU.cal : NULL;
}

static void name_cb(lv_event_t *e)
{
    const char *t = lv_textarea_get_text(lv_event_get_target(e));
    agd_cal_t *c = cal_now();
    if (!c) {
        agd_copy(s_name, sizeof s_name, t);
        return;
    }
    if (!*t) return;
    agd_copy(c->name, sizeof c->name, t);
    if (c->sub) AG.ver++;
    else agd_touch(c);
    agd_cfg_touch();
}

static void ccolor_cb(lv_event_t *e)
{
    uint32_t v = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    agd_cal_t *c = cal_now();
    if (!c) s_color = v;
    else {
        c->color = v;
        if (c->sub) AG.ver++;
        else agd_touch(c);
        agd_cfg_touch();
    }
    agu_rebuild();
}

static void make_cb(lv_event_t *e)
{
    (void)e;
    agu_kb_hide();
    char *n = agd_trim(s_name);
    if (!*n) {
        aos_ui_toast(_("Falta el nombre"), 1800);
        return;
    }
    if (!agd_cal_make(s_kind, n, s_color)) aos_ui_toast(_("No entran más calendarios."), 2000);
    agu_pop();
}

static void quiet_cb(lv_event_t *e)
{
    agd_cal_t *c = cal_now();
    if (!c) return;
    c->quiet = !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    AG.ver++;
    agd_cfg_touch();
}

static void cdef_set(int i, void *ud)
{
    (void)ud;
    agd_cal_t *c = cal_now();
    if (!c) return;
    c->def_alarm = DEF[i];
    AG.ver++;
    agd_cfg_touch();
    agu_rebuild();
}

static void cdef_cb(lv_event_t *e)
{
    (void)e;
    agd_cal_t *c = cal_now();
    if (c) def_sheet(c->def_alarm, cdef_set);
}

static const int16_t EVERY[6] = { 30, 60, 120, 360, 720, 1440 };

static void every_text(char *out, size_t n, int min)
{
    if (min < 60) snprintf(out, n, _("Cada %d minutos"), min);
    else if (min == 60) agd_copy(out, n, _("Cada hora"));
    else if (min < 1440) snprintf(out, n, _("Cada %d horas"), min / 60);
    else agd_copy(out, n, _("Una vez por día"));
}

static void every_set(int i, void *ud)
{
    (void)ud;
    agd_cal_t *c = cal_now();
    if (!c) return;
    c->every_min = EVERY[i];
    agd_cfg_touch();
    agu_rebuild();
}

static void every_cb(lv_event_t *e)
{
    (void)e;
    static char t[6][40];
    const char *l[6];
    agd_cal_t *c = cal_now();
    int on = -1;
    if (!c) return;
    for (int i = 0; i < 6; i++) {
        every_text(t[i], sizeof t[i], EVERY[i]);
        l[i] = t[i];
        if (EVERY[i] == c->every_min) on = i;
    }
    agu_sheet(_("Actualizar"), l, 6, on, every_set, NULL);
}

static void update_cb(lv_event_t *e)
{
    (void)e;
    agd_cal_t *c = cal_now();
    if (c) agd_sub_update(c);
    agu_rebuild();
}

static void cexport_cb(lv_event_t *e)
{
    (void)e;
    if (cal_now()) export_go(cal_now());
}

static void remove_yes(int i, void *ud)
{
    (void)i;
    (void)ud;
    agd_cal_t *c = cal_now();
    if (!c) return;
    agd_cal_remove(c);
    AU.cal = NULL;
    agu_pop();
}

static void remove_cb(lv_event_t *e)
{
    (void)e;
    agd_cal_t *c = cal_now();
    char t[200], n[80];
    if (!c) return;
    aos_text_safe(n, sizeof n, c->name);
    if (c->sub) snprintf(t, sizeof t, _("¿Dejar de seguir \"%s\"? No cambia nada en el calendario de afuera."), n);
    else snprintf(t, sizeof t, _("¿Borrar \"%s\" con todo lo que tiene (%d)?"), n, c->n);
    agu_confirm(t, c->sub ? _("Dejar de seguir") : _("Borrar"), true, remove_yes, NULL);
}

void agd_cal_build(lv_obj_t *page)
{
    agd_cal_t *c = cal_now();
    char t[200];
    if (!c && (AU.cal || s_kind < 0)) {         /* it was taken away from the portal */
        agu_bar(page, _("Atrás"), _("Calendario"));
        return;
    }
    lv_obj_t *bar = agu_bar(page, _("Atrás"), c ? _("Calendario") : s_kind == AGD_CAL_TASKS ? _("Lista nueva") : _("Calendario nuevo"));
    if (!c) agu_btn(agu_bar_right(bar), NULL, _("Crear"), AOS_C_ACCENT, make_cb, NULL);
    lv_obj_t *b = agu_body(page);
    lv_obj_t *ta = agu_field(b, NULL, c ? c->name : s_name, _("Nombre"), true, 60);
    lv_obj_add_event_cb(ta, name_cb, LV_EVENT_VALUE_CHANGED, NULL);
    agu_colors(b, c ? c->color : s_color, false, ccolor_cb);
    if (c) {
        lv_obj_t *k;
        if (c->sub) {
            k = agu_card(b);
            agu_row(k, _("Servidor"), c->host, NULL, NULL);
            agd_ui_sub(t, sizeof t, c);
            agu_wrap(k, t, aos_font_small, c->err ? AOS_C_ORANGE : AOS_C_DIM);
            snprintf(t, sizeof t, _("%d eventos y tareas"), c->n);
            agu_wrap(k, t, aos_font_small, AOS_C_DIM);
            every_text(t, sizeof t, (int)c->every_min);
            agu_row(k, _("Actualizar"), t, every_cb, NULL);
            agu_btn(k, AOS_SYM_UPDATE, _("Actualizar ahora"), AOS_C_CARD2, update_cb, NULL);
        }
        k = agu_card(b);
        agu_switch(k, _("Sus recordatorios suenan"), !c->quiet, quiet_cb, NULL);
        def_text(t, sizeof t, (int)c->def_alarm);
        if (c->kind != AGD_CAL_TASKS) agu_row(k, _("Si el evento no trae recordatorio"), t, cdef_cb, NULL);
        lv_obj_t *r = agu_chips(b);
        agu_btn(r, AOS_SYM_DOWNLOAD, _("Exportar (.ics)"), AOS_C_CARD, cexport_cb, NULL);
        agu_btn(r, AOS_SYM_DELETE, c->sub ? _("Dejar de seguir") : _("Borrar"), AOS_C_CARD, remove_cb, NULL);
    }
    agu_kb(page, b);
}

/* ---- a new subscription --------------------------------------------------------------------------------------------- */

static struct { char url[1024], name[64]; uint32_t color; lv_obj_t *ta; const char *why; } SB;

static void sub_text_cb(lv_event_t *e)
{
    bool url = lv_event_get_user_data(e) != NULL;
    const char *t = lv_textarea_get_text(lv_event_get_target(e));
    if (url) agd_copy(SB.url, sizeof SB.url, t);
    else agd_copy(SB.name, sizeof SB.name, t);
}

static void paste_cb(lv_event_t *e)
{
    (void)e;
    char *t = agd_alloc(1200);
    if (!t) return;
    if (!aos_ui_clip_get(t, 1200)) aos_ui_toast(_("No hay nada copiado"), 1600);
    else {
        agd_copy(SB.url, sizeof SB.url, agd_trim(t));
        lv_textarea_set_text(SB.ta, SB.url);
    }
    memset(t, 0, 1200);
    agd_free(t);
}

static void sub_color_cb(lv_event_t *e)
{
    SB.color = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    agu_rebuild();
}

static void sub_go_cb(lv_event_t *e)
{
    (void)e;
    agu_kb_hide();
    agd_cal_t *c = agd_sub_add(SB.url, agd_trim(SB.name), SB.color, &SB.why);
    if (!c) {
        agu_rebuild();
        return;
    }
    memset(&SB, 0, sizeof SB);          /* the address is a secret: it stays in one place */
    AU.depth--;
    AU.cal = c;
    agu_go(AGS_CAL);
}

void agd_sub_build(lv_obj_t *page)
{
    lv_obj_t *bar = agu_bar(page, _("Atrás"), _("Suscribirse"));
    agu_btn(agu_bar_right(bar), NULL, _("Agregar"), AOS_C_ACCENT, sub_go_cb, NULL);
    lv_obj_t *b = agu_body(page);
    if (!SB.color) SB.color = agd_colors[AG.n % 10];
    agu_wrap(b, _("Google, iCloud y Outlook dan una dirección que termina en .ics para ver un calendario desde otro lado. Acá se ve y se actualiza solo; no se puede cambiar."), aos_font_small, AOS_C_DIM);
    if (SB.why) agu_wrap(b, SB.why, aos_font_small, AOS_C_ORANGE);
    SB.why = NULL;
    SB.ta = agu_field(b, _("Dirección"), SB.url, "https://", true, 1000);
    lv_obj_add_event_cb(SB.ta, sub_text_cb, LV_EVENT_VALUE_CHANGED, (void *)1);
    agu_btn(agu_chips(b), AOS_SYM_CONTENT_PASTE, _("Pegar"), AOS_C_CARD, paste_cb, NULL);
    lv_obj_t *n = agu_field(b, _("Nombre"), SB.name, _("El del calendario"), true, 60);
    lv_obj_add_event_cb(n, sub_text_cb, LV_EVENT_VALUE_CHANGED, NULL);
    agu_colors(b, SB.color, false, sub_color_cb);
    agu_wrap(b, _("Quien tenga la dirección puede leer tu calendario: se guarda en la placa, no en la tarjeta, y no se vuelve a mostrar. Más cómodo desde la computadora: el portal, en la página Agenda."), aos_font_small, AOS_C_DIM);
    agu_kb(page, b);
}

/* ---- what will ring --------------------------------------------------------------------------------------------------- */

static void ring_cb(lv_event_t *e)
{
    const agd_ring_t *r = lv_event_get_user_data(e);
    agd_cal_t *c;
    agd_ev_t *v;
    if (!agd_find(r->uh, r->fh, r->wall, &c, &v)) return;
    int64_t w = r->wall;
    agd_detail_open(c, v, w);
}

static void ring_free_cb(lv_event_t *e) { agd_free(lv_event_get_user_data(e)); }

static void ring_row(lv_obj_t *k, const agd_ring_t *r)
{
    agd_ring_t *x = agd_alloc(sizeof *x);
    char d[80], h[16], t[160];
    if (!x) return;
    *x = *r;
    int64_t w = agd_local(r->at);
    agd_ui_day(d, sizeof d, agd_day_of(w), agd_today());
    agd_ui_capital(d);
    agd_ui_hour(h, sizeof h, w);
    snprintf(t, sizeof t, "%s, %s%s%s", d, h, r->snoozed ? " · " : "", r->snoozed ? _("pospuesto") : "");
    lv_obj_t *o = agu_box(k, lv_pct(100), 88);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, ring_cb, LV_EVENT_CLICKED, x);
    lv_obj_add_event_cb(o, ring_free_cb, LV_EVENT_DELETE, x);
    int32_t tw = (AU.land ? AU.W * 3 / 4 : AU.W) - 2 * AOS_UI_PAD - 60;
    lv_obj_align(agu_text(o, r->title[0] ? r->title : _("Sin título"), aos_font_body, AOS_C_TEXT, tw), LV_ALIGN_LEFT_MID, 0, -17);
    lv_obj_align(agu_text(o, t, aos_font_caption, AOS_C_DIM, tw), LV_ALIGN_LEFT_MID, 0, 21);
}

void agd_remind_build(lv_obj_t *page)
{
    agu_bar(page, _("Atrás"), _("Avisos"));
    lv_obj_t *b = agu_body(page), *k;
    agd_mute_card(b, true);
    const agd_ring_t *m;
    int n = agd_remind_missed(&m);
    if (n) {
        agu_head(b, _("Pasaron con la placa apagada o la app cerrada"));
        k = agu_card(b);
        for (int i = 0; i < n; i++) ring_row(k, &m[i]);
    }
    agu_head(b, _("En las próximas 24 horas"));
    k = agu_card(b);
    const agd_ring_t *r;
    int i = 0;
    for (; i < 30 && (r = agd_remind_next(i)); i++) ring_row(k, r);
    if (!i) agu_wrap(k, _("Ningún recordatorio."), aos_font_body, AOS_C_DIM);
    agu_wrap(b, _("Con la placa apagada no puede sonar nada: al prenderla, Agenda cuenta qué pasó mientras."), aos_font_small, AOS_C_DIM);
    agd_remind_missed_seen();
}

/* ---- bringing a file in ------------------------------------------------------------------------------------------------- */

typedef struct { char name[96]; bool dir; uint32_t size; } file_t;

static struct {
    char    dir[200];
    file_t *f;
    int     n, cap;
    int     seen;                       /* the import's state when it was drawn */
    char    result[200];
} FB;

#define FILES_MAX 300

static bool scan_cb(const aos_dir_entry_t *e, void *ctx)
{
    (void)ctx;
    size_t n = strlen(e->name);
    if (e->name[0] == '.' || n >= sizeof FB.f->name) return true;
    if (!e->dir && !(n > 4 && (agd_ieq(e->name + n - 4, ".ics") || agd_ieq(e->name + n - 4, ".vcf")))) return true;
    if (FB.n == FB.cap) {
        int cap = FB.cap ? FB.cap * 2 : 32;
        file_t *f = agd_realloc(FB.f, sizeof *f * (size_t)cap);
        if (!f) return false;
        FB.f = f;
        FB.cap = cap;
    }
    file_t *f = &FB.f[FB.n++];
    agd_copy(f->name, sizeof f->name, e->name);
    f->dir = e->dir;
    f->size = e->size;
    return FB.n < FILES_MAX;
}

static int cmp_file(const void *x, const void *y)
{
    const file_t *a = x, *b = y;
    return a->dir != b->dir ? a->dir - b->dir : strcmp(a->name, b->name);        /* the files first: they are what is looked for */
}

static void files_free(void)
{
    agd_free(FB.f);
    FB.f = NULL;
    FB.n = FB.cap = 0;
}

void agd_files_open(void)
{
    const char *sd = aos_hal_path_sd_root();
    FB.result[0] = 0;
    agd_copy(FB.dir, sizeof FB.dir, sd ? sd : "");
    agd_import_drop();
    agu_go(AGS_FILES);
}

bool agd_files_back(void)
{
    const char *sd = aos_hal_path_sd_root();
    if (agd_imp.state) {
        agd_import_drop();
        if (FB.dir[0]) {
            agu_rebuild();
            return true;
        }
        return false;
    }
    if (FB.result[0]) {
        FB.result[0] = 0;
        return false;
    }
    if (!sd || strlen(FB.dir) <= strlen(sd)) return false;
    *strrchr(FB.dir, '/') = 0;
    agu_rebuild();
    return true;
}

static void file_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    char p[300];
    if (i < 0 || i >= FB.n) return;
    snprintf(p, sizeof p, "%s/%s", FB.dir, FB.f[i].name);
    if (strlen(p) >= sizeof FB.dir) return;
    if (FB.f[i].dir) agd_copy(FB.dir, sizeof FB.dir, p);
    else agd_import_start(p);
    agu_rebuild();
}

static void take_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e), a, u, s;
    agd_import_take(i >= 0 && i < AG.n ? AG.c[i] : NULL, &a, &u, &s);
    snprintf(FB.result, sizeof FB.result, _("Nuevos: %d. Actualizados: %d. Ya estaban: %d."), a, u, s);
    agu_rebuild();
}

static void back_files_cb(lv_event_t *e)
{
    (void)e;
    FB.result[0] = 0;
    agd_import_drop();
    const char *sd = aos_hal_path_sd_root();
    if (!FB.dir[0]) agd_copy(FB.dir, sizeof FB.dir, sd ? sd : "");
    agu_rebuild();
}

void agd_files_build(lv_obj_t *page)
{
    char t[260], n[200];
    agu_bar(page, _("Atrás"), _("Traer un archivo"));
    lv_obj_t *b = agu_body(page), *k;
    FB.seen = agd_imp.state;
    if (FB.result[0]) {
        agu_wrap(agu_card(b), FB.result, aos_font_body, AOS_C_TEXT);
        agu_btn(agu_chips(b), NULL, _("Traer otro"), AOS_C_CARD, back_files_cb, NULL);
        return;
    }
    if (agd_imp.state) {
        const char *base = strrchr(agd_imp.path, '/');
        aos_text_safe(n, sizeof n, base ? base + 1 : agd_imp.path);
        k = agu_card(b);
        agu_wrap(k, n, aos_font_body, AOS_C_TEXT);
        if (agd_imp.state == 1) {
            agu_wrap(k, _("Leyendo..."), aos_font_small, AOS_C_DIM);
            return;
        }
        if (agd_imp.state == 3) {
            agu_wrap(k, _("No se pudo leer: no es un calendario (.ics) ni contactos (.vcf), o está dañado."), aos_font_small, AOS_C_ORANGE);
            agu_btn(agu_chips(b), NULL, _("Elegir otro"), AOS_C_CARD, back_files_cb, NULL);
            return;
        }
        int ev = 0, todo = 0;
        for (int i = 0; i < agd_imp.cal->n; i++) (agd_imp.cal->ev[i]->type == AGD_TODO ? todo++ : ev++);
        if (agd_imp.vcf) snprintf(t, sizeof t, _("%d cumpleaños en %d contactos"), ev, agd_imp.cards);
        else snprintf(t, sizeof t, _("%d eventos y %d tareas"), ev, todo);
        agu_wrap(k, t, aos_font_body, AOS_C_DIM);
        if (!agd_imp.vcf && !agd_imp.rd.whole) agu_wrap(k, _("El archivo está cortado: se trae lo que se pudo leer."), aos_font_small, AOS_C_ORANGE);
        if (!agd_imp.cal->n) {
            agu_btn(agu_chips(b), NULL, _("Elegir otro"), AOS_C_CARD, back_files_cb, NULL);
            return;
        }
        if (agd_imp.vcf || agd_imp.rd.kind == AGD_CAL_BDAYS || !ev) {
            agu_btn(b, AOS_SYM_DOWNLOAD, agd_imp.vcf || ev ? _("Agregar a Cumpleaños") : _("Agregar a las tareas"), AOS_C_ACCENT, take_cb, (void *)(intptr_t)-1);
            return;
        }
        agu_head(b, _("¿A qué calendario?"));
        agu_btn(b, AOS_SYM_PLUS, _("A uno nuevo"), AOS_C_ACCENT, take_cb, (void *)(intptr_t)-1);
        for (int i = 0; i < AG.n; i++) {
            if (AG.c[i]->sub || AG.c[i]->kind != AGD_CAL_EVENTS) continue;
            aos_text_safe(n, sizeof n, AG.c[i]->name);
            agu_btn(b, AOS_SYM_CALENDAR, n, AOS_C_CARD, take_cb, (void *)(intptr_t)i);
        }
        return;
    }
    if (!aos_hal_path_sd_root()) {
        agu_wrap(b, _("No hay tarjeta"), aos_font_body, AOS_C_DIM);
        return;
    }
    files_free();
    if (!FB.dir[0]) agd_copy(FB.dir, sizeof FB.dir, aos_hal_path_sd_root());
    aos_hal_dir_scan(FB.dir, scan_cb, NULL);
    if (FB.n) qsort(FB.f, (size_t)FB.n, sizeof *FB.f, cmp_file);
    const char *rel = FB.dir + strlen(aos_hal_path_sd_root());
    aos_text_safe(n, sizeof n, *rel ? rel + 1 : _("La tarjeta"));
    agu_wrap(b, n, aos_font_small, AOS_C_DIM);
    k = agu_card(b);
    int files = 0;
    for (int i = 0; i < FB.n; i++) {
        if (!FB.f[i].dir) {
            files++;
            snprintf(t, sizeof t, FB.f[i].size < 1024 * 1024 ? "%lu KB" : "%lu MB", (unsigned long)(FB.f[i].size < 1024 * 1024 ? (FB.f[i].size + 1023) / 1024 : FB.f[i].size >> 20));
        } else
            t[0] = 0;
        lv_obj_t *r = agu_box(k, lv_pct(100), 76);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(r, LV_OPA_60, LV_STATE_PRESSED);
        lv_obj_add_event_cb(r, file_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_align(agu_label(r, FB.f[i].dir ? AOS_SYM_FOLDER : AOS_SYM_FILE_DOCUMENT_OUTLINE, &aos_sym_28, FB.f[i].dir ? AOS_C_DIM : AOS_C_ACCENT), LV_ALIGN_LEFT_MID, 0, 0);
        int32_t w = (AU.land ? AU.W * 3 / 4 : AU.W) - 2 * AOS_UI_PAD - 48;
        lv_obj_align(agu_text(r, FB.f[i].name, aos_font_body, AOS_C_TEXT, w - 170), LV_ALIGN_LEFT_MID, 46, 0);
        lv_obj_align(agu_label(r, t, aos_font_caption, AOS_C_DIM), LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (!files) agu_wrap(k, _("No hay archivos .ics ni .vcf en esta carpeta."), aos_font_small, AOS_C_DIM);
}

/* The thread finished reading: the page asks where to */
void agd_import_tick(void)
{
    static int exp;
    int x = agd_export_state();
    if (x == 3 && exp != 3) aos_ui_toast(_("No se pudo exportar"), 2500);
    exp = x;
    if (agu_top() == AGS_FILES && FB.seen != agd_imp.state && !agu_sheet_is()) agu_rebuild();
    if (agu_top() != AGS_FILES && FB.f) files_free();
}
