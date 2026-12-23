/*
 * P4OS - GitHub client: a run of Actions with its jobs and steps, followed
 * while it goes; the log of a step; a release and its files, and bringing
 * one of them to the card.
 *
 * The API gives a job's log only once the job is over, whole: what a step
 * said is cut out of it by its times.
 */
#include "gh_ui.h"

#include "aos_fetch.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define JOBS_MAX 100
#define STEP_ALL 999

static bool over(const gj_t *o)
{
    return !strcmp(gj_s(o, "status"), "completed");
}

static bool bad(const gj_t *o)
{
    const char *c = gj_s(o, "conclusion");
    return !strcmp(c, "failure") || !strcmp(c, "timed_out");
}

static void lasted(char *o, size_t n, const gj_t *it, const char *from, const char *to)
{
    uint32_t a = gh_time_parse(gj_s(it, from)), b = gh_time_parse(gj_s(it, to));
    if (!b && !over(it)) b = gh_now();
    *o = '\0';
    if (!a || b < a) return;
    uint32_t s = b - a;
    if (s < 60) snprintf(o, n, "%lu s", (unsigned long)s);
    else if (s < 3600) snprintf(o, n, "%lu min %lu s", (unsigned long)(s / 60), (unsigned long)(s % 60));
    else snprintf(o, n, "%lu h %lu min", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
}

/* ---- the run ------------------------------------------------------------------------------------------- */

typedef struct {
    int8_t open[JOBS_MAX];          /* 0: as it is due, 1 open, -1 closed */
    bool   busy, follow;
    int    rerun;                   /* 1 all of it, 2 what failed */
    gh_err_t jerr;
} run_t;

static void ask(gh_scr_t *s, int slot, int flags)
{
    char p[GH_REPO_MAX + 100];
    snprintf(p, sizeof p, "/repos/%s/actions/runs/%.24s%s", s->repo, s->arg, slot ? "/jobs?per_page=100" : "");
    gh_ask(s->id, slot, GH_J_GET, p, flags);
}

static void run_load(gh_scr_t *s, int flags)
{
    ask(s, 0, flags | GH_F_LIVE);
    ask(s, 1, flags | GH_F_LIVE);
}

static void run_job(gh_scr_t *s, gh_job_t *j)
{
    run_t *x = s->x;
    ghu_dirty(s);
    if (j->kind == GH_J_WRITE) {
        x->busy = false;
        if (j->err) {
            char t[260];
            snprintf(t, sizeof t, "%s %.160s", ghu_err_text(j->err), j->why);
            aos_ui_toast(t, 4000);
            return;
        }
        aos_ui_toast(_("Relanzada"), 1800);
        memset(x->open, 0, sizeof x->open);
        x->follow = true;
        s->asked = aos_hal_uptime_ms();             /* GitHub takes a moment to start it: the next look */
        return;
    }
    if (j->slot == 0) ghu_took(s, j);
    else x->jerr = j->err;
    if (!j->doc) return;
    /* all its jobs over, the run's own state changes right after */
    if (j->slot == 1 && s->doc[0] && !over(gj_root(s->doc[0]))) {
        const gj_t *a = gj_get(gj_root(j->doc), "jobs");
        bool all = gj_len(a) > 0;
        for (const gj_t *it = gj_first(a); it; it = gj_next(a, it)) all = all && over(it);
        if (all) ask(s, 0, GH_F_LIVE);
    }
    if (j->slot == 0) x->follow = !over(gj_root(j->doc));
    gj_free(s->doc[j->slot]);
    s->doc[j->slot] = j->doc;
    j->doc = NULL;
}

/* How often it looks by itself, in ms. Without a token there are 60
 * requests an hour: one every two minutes, and not the last ones. */
static uint32_t pace(void)
{
    if (gh_has_token()) return 5000;
    return GH.rate.limit > 0 && GH.rate.left < 15 ? 0 : 120000;
}

static void run_tick(gh_scr_t *s)
{
    run_t *x = s->x;
    uint32_t p = pace();
    if (!x->follow || !p || gh_jobs_busy(s->id) || aos_hal_uptime_ms() - s->asked < p) return;
    s->asked = aos_hal_uptime_ms();
    ask(s, 1, GH_F_LIVE);
    if (!s->doc[0] || over(gj_root(s->doc[0]))) ask(s, 0, GH_F_LIVE);       /* just started again */
}

static void rerun_path(gh_scr_t *s, char *p, size_t n)
{
    snprintf(p, n, "/repos/%s/actions/runs/%.24s/%s", s->repo, s->arg, ((run_t *)s->x)->rerun == 2 ? "rerun-failed-jobs" : "rerun");
}

static void rerun_go(int k, void *ud)
{
    gh_scr_t *s = ud;
    run_t *x = s->x;
    if (k != 0 || x->busy) return;
    char p[GH_REPO_MAX + 90];
    rerun_path(s, p, sizeof p);
    x->busy = gh_send(s->id, 2, "POST", p, NULL) != NULL;
    ghu_dirty(s);
}

static void rerun_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    run_t *x = s->x;
    if (!gh_has_right(_("relanzar una corrida"))) return;
    x->rerun = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    char p[GH_REPO_MAX + 90];
    rerun_path(s, p, sizeof p);
    ghu_ask_write(x->rerun == 2 ? _("Relanzar los trabajos que fallaron") : _("Relanzar la corrida entera"), "POST", p, NULL, false, rerun_go, s);
}

static void open_log(gh_scr_t *from, const gj_t *job, const gj_t *step);

static void row_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    run_t *x = s->x;
    int i = ghu_item_i(e), jn = i / 1000, sn = i % 1000;
    const gj_t *a = gj_get(gj_root(s->doc[1]), "jobs"), *j = gj_first(a);
    for (int k = 0; j && k < jn; k++) j = gj_next(a, j);
    if (!j || jn >= JOBS_MAX) return;
    if (sn == STEP_ALL) {
        bool now = x->open[jn] ? x->open[jn] > 0 : bad(j) || !over(j);
        x->open[jn] = now ? -1 : 1;
        ghu_dirty(s);
        return;
    }
    const gj_t *st = gj_get(j, "steps"), *t = gj_first(st);
    for (int k = 0; t && k < sn; k++) t = gj_next(st, t);
    if (!t) return;
    if (!over(j)) {
        aos_ui_toast(_("GitHub da el registro cuando el trabajo termina"), 2500);
        return;
    }
    s->chosen = i;
    open_log(s, j, t);
}

static void whole_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int jn = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    const gj_t *a = gj_get(gj_root(s->doc[1]), "jobs"), *j = gj_first(a);
    for (int k = 0; j && k < jn; k++) j = gj_next(a, j);
    if (j) open_log(s, j, NULL);
}

static void commit_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    gh_open_commit(s, s->repo, gj_s(gj_root(s->doc[0]), "head_sha"));
}

static void run_build(gh_scr_t *s)
{
    run_t *x = s->x;
    const gj_t *d = s->doc[0] ? gj_root(s->doc[0]) : NULL;
    char t[300], a[48];
    if (d) snprintf(t, sizeof t, "%.100s #%d", gj_s(d, "name"), (int)gj_i(d, "run_number"));
    else gh_copy(t, sizeof t, _("Corrida"));
    lv_obj_t *bar = ghu_bar(s, t, s->repo);
    (void)bar;
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    if (!d) {
        if (s->err) ghu_error(s, c);
        else ghu_wait(s, c);
        return;
    }
    ghu_stale(s, c);
    lv_obj_t *r = ghu_row(c, lv_pct(100), 14);
    ghu_state(r, gj_s(d, "status"), gj_s(d, "conclusion"));
    lv_obj_t *l = ghu_text(r, gj_s(d, "display_title"), aos_font_body, AOS_C_TEXT);
    lv_obj_set_width(l, 10);
    lv_obj_set_flex_grow(l, 1);
    ghu_ago(a, sizeof a, gh_time_parse(gj_s(d, "run_started_at")));
    snprintf(t, sizeof t, "%.100s  \xC2\xB7  %.60s  \xC2\xB7  %.40s  \xC2\xB7  %s", gj_s(d, "head_branch"), gj_s(d, "actor.login"), gj_s(d, "event"), a);
    ghu_text(c, t, aos_font_caption, AOS_C_DIM);
    int at = (int)gj_i(d, "run_attempt");
    if (at > 1) {
        snprintf(t, sizeof t, _("Intento %d"), at);
        ghu_label(c, t, aos_font_caption, AOS_C_DIM);
    }
    if (x->follow) {
        uint32_t p = pace();
        ghu_wrap(c, !p ? _("En curso. Quedan pocas consultas: se actualiza sólo a pedido.") : p > 5000 ?
                 _("En curso. Sin token se mira cada dos minutos, para no gastar las consultas de la hora.") : _("En curso: se actualiza sola."),
                 aos_font_caption, AOS_C_YELLOW);
    }
    r = ghu_box(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(r, 12, 0);
    ghu_chip(r, _("Ver el commit"), false, commit_cb, s);
    if (x->busy) {
        ghu_label(r, _("Mandando..."), aos_font_small, AOS_C_DIM);
    } else if (over(d) && !x->follow) {
        lv_obj_set_user_data(ghu_chip(r, _("Relanzar"), false, rerun_cb, s), (void *)(intptr_t)1);
        if (bad(d)) lv_obj_set_user_data(ghu_chip(r, _("Relanzar lo que falló"), false, rerun_cb, s), (void *)(intptr_t)2);
    }

    const gj_t *js = s->doc[1] ? gj_get(gj_root(s->doc[1]), "jobs") : NULL;
    if (!js) {
        if (x->jerr) ghu_wrap(c, ghu_err_text(x->jerr), aos_font_small, AOS_C_ORANGE);
        else ghu_wait(s, c);
        return;
    }
    int jn = 0;
    for (const gj_t *j = gj_first(js); j && jn < JOBS_MAX; j = gj_next(js, j), jn++) {
        lv_obj_t *k = ghu_card(c);
        lv_obj_set_style_pad_all(k, 6, 0);
        lv_obj_set_style_pad_row(k, 2, 0);
        lv_obj_t *o = ghu_item(s, k, jn * 1000 + STEP_ALL, row_cb);
        lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(o, 14, 0);
        ghu_state(o, gj_s(j, "status"), gj_s(j, "conclusion"));
        lv_obj_set_flex_grow(ghu_dots(o, gj_s(j, "name"), aos_font_small, AOS_C_TEXT, 10), 1);
        lasted(a, sizeof a, j, "started_at", "completed_at");
        ghu_label(o, a, aos_font_caption, AOS_C_DIM);
        bool open = x->open[jn] ? x->open[jn] > 0 : bad(j) || !over(j);
        ghu_label(o, open ? AOS_SYM_CHEVRON_UP : AOS_SYM_CHEVRON_DOWN, &aos_sym_28, AOS_C_DIM);
        if (!open) continue;
        const gj_t *st = gj_get(j, "steps");
        int sn = 0;
        for (const gj_t *q = gj_first(st); q && sn < STEP_ALL; q = gj_next(st, q), sn++) {
            o = ghu_item(s, k, jn * 1000 + sn, row_cb);
            lv_obj_set_style_pad_ver(o, 12, 0);
            lv_obj_set_style_pad_left(o, 40, 0);
            lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(o, 14, 0);
            ghu_state(o, gj_s(q, "status"), gj_s(q, "conclusion"));
            lv_obj_set_flex_grow(ghu_dots(o, gj_s(q, "name"), aos_font_small, bad(q) ? AOS_C_RED : lv_color_hex(0xC8C8CE), 10), 1);
            lasted(a, sizeof a, q, "started_at", "completed_at");
            ghu_label(o, a, aos_font_caption, AOS_C_DIM);
        }
        if (over(j)) {
            lv_obj_t *w = ghu_row(k, lv_pct(100), 0);
            lv_obj_set_style_pad_all(w, 10, 0);
            lv_obj_set_user_data(ghu_chip(w, _("El registro entero"), false, whole_cb, s), (void *)(intptr_t)jn);
        }
    }
    if (!jn) ghu_label(c, _("Todavía no tiene trabajos."), aos_font_small, AOS_C_DIM);
    ghu_scroll_back(s);
}

static const gh_ops_t RUN = { .load = run_load, .build = run_build, .job = run_job, .tick = run_tick };

void gh_open_run(gh_scr_t *from, const char *repo, const char *id)
{
    if (!*id || id[strspn(id, "0123456789")]) return;
    gh_scr_t *s = ghu_new(&RUN, repo);
    if (!s) return;
    s->x = gh_alloc(sizeof(run_t));
    if (!s->x) {
        gh_free(s);
        return;
    }
    gh_copy(s->arg, sizeof s->arg, id);
    ghu_go(from, s);
}

/* ---- a log --------------------------------------------------------------------------------------------------- */

/* The last one, whole, for going from a step to another without asking */
static struct {
    char   key[GH_REPO_MAX + 30];
    char  *t;
    size_t n;
    bool   cut;
} LG;

void gh_logs_forget(void)
{
    gh_free(LG.t);
    memset(&LG, 0, sizeof LG);
}

typedef struct {
    uint32_t from, to;
    bool     failed, all, jumped, none;
    bool     small;
} log_t;

static void log_key(const gh_scr_t *s, char *k, size_t n)
{
    snprintf(k, n, "%s %.24s", s->repo, s->arg);
}

static void log_lines(gh_scr_t *s)
{
    log_t *x = s->x;
    char k[sizeof LG.key];
    log_key(s, k, sizeof k);
    if (!LG.t || strcmp(k, LG.key)) return;
    gh_lines_free(s->lines);
    s->lines = gh_lines_log(gh_strndup(LG.t, LG.n), LG.n, x->all ? 0 : x->from, x->all ? 0 : x->to);
    x->none = false;
    if (s->lines && !s->lines->n && !x->all) {          /* its times say nothing: all of it, better than nothing */
        gh_lines_free(s->lines);
        x->all = x->none = true;
        s->lines = gh_lines_log(gh_strndup(LG.t, LG.n), LG.n, 0, 0);
    }
    if (!s->lines) s->err = GH_E_MEM;
    x->jumped = false;
    s->scroll = s->sx = 0;
}

static void log_load(gh_scr_t *s, int flags)
{
    char k[sizeof LG.key], p[GH_REPO_MAX + 80];
    log_key(s, k, sizeof k);
    if (!flags && LG.t && !strcmp(k, LG.key)) {
        log_lines(s);
        return;
    }
    snprintf(p, sizeof p, "/repos/%s/actions/jobs/%.24s/logs", s->repo, s->arg);
    gh_ask(s->id, 0, GH_J_TEXT, p, GH_F_TAIL | flags);
}

static void log_job(gh_scr_t *s, gh_job_t *j)
{
    ghu_took(s, j);
    ghu_dirty(s);
    if (!j->text) return;
    gh_logs_forget();
    log_key(s, LG.key, sizeof LG.key);
    LG.t = j->text;
    LG.n = j->len;
    LG.cut = j->cut;
    j->text = NULL;
    log_lines(s);
}

static void err_jump(gh_scr_t *s)
{
    if (!s->code || !s->lines) return;
    int at = ghv_top(s->code) + (int)(lv_obj_get_height(s->code) / 3 / ghv_line_h(s->code)) + 1;
    int k = gh_lines_find(s->lines, at, GH_LN_ERR);
    if (k < 0) k = gh_lines_find(s->lines, 0, GH_LN_ERR);
    if (k >= 0) ghv_goto(s->code, k, true);
}

static void err_cb(lv_event_t *e) { err_jump(ghu_ev(e)); }

static void size_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    log_t *x = s->x;
    x->small = !x->small;
    ghu_dirty(s);
}

static void all_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    log_t *x = s->x;
    x->all = !x->all;
    if (s->code) lv_obj_scroll_to(s->code, 0, 0, LV_ANIM_OFF);
    log_lines(s);
    ghu_dirty(s);
}

static void log_build(gh_scr_t *s)
{
    log_t *x = s->x;
    char t[200];
    if (s->lines && s->lines->n == 1) gh_copy(t, sizeof t, _("1 línea"));
    else if (s->lines) snprintf(t, sizeof t, x->none ? _("El registro entero: el paso no dejó nada  \xC2\xB7  %d líneas") : LG.cut ? _("%d líneas, las últimas") : _("%d líneas"), s->lines->n);
    else gh_copy(t, sizeof t, s->repo);
    lv_obj_t *r = ghu_bar(s, s->title, t);
    if (s->lines) {
        if (gh_lines_find(s->lines, 0, GH_LN_ERR) >= 0) ghu_icon(r, AOS_SYM_ALERT_OUTLINE, AOS_C_RED, err_cb, s);
        if (x->from) ghu_chip(r, x->all ? _("El paso") : _("Todo"), false, all_cb, s);
        ghu_icon(r, AOS_SYM_FORMAT_SIZE, AOS_C_ACCENT, size_cb, s);
        s->code = ghv_new(s->page, s->lines, false, &(ghv_opt_t){ .numbers = true, .small = x->small, .w = s->w, .h = s->h - GHU_BAR, .sx = s->sx, .sy = s->scroll });
        if (!s->code) return;
        lv_obj_set_pos(s->code, 0, GHU_BAR);
        if (x->failed && !x->jumped) {
            lv_obj_update_layout(s->code);
            int k = gh_lines_find(s->lines, 0, GH_LN_ERR);
            if (k >= 0) ghv_goto(s->code, k, false);
        }
        x->jumped = true;
        return;
    }
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    if (!s->err) {
        ghu_wait(s, c);
        ghu_wrap(c, _("El registro viene entero, con lo de todos los pasos: puede tardar."), aos_font_caption, AOS_C_DIM);
        return;
    }
    if (s->err == GH_E_FORBIDDEN && !gh_has_token())
        ghu_wrap(c, _("GitHub no da los registros sin una cuenta, ni siquiera los de un repositorio público. Alcanza un token de sólo lectura."), aos_font_small, AOS_C_TEXT);
    if (s->err == GH_E_GONE || s->err == GH_E_NOTFOUND) ghu_wrap(c, _("GitHub borra los registros con el tiempo: a los 90 días, si el dueño no puso otro plazo."), aos_font_small, AOS_C_TEXT);
    ghu_error(s, c);
}

static bool log_keys(gh_scr_t *s, uint32_t k, uint8_t mods)
{
    (void)mods;
    if (k != 'e' && k != 'n') return false;
    err_jump(s);
    return true;
}

static const gh_ops_t LOG = { .load = log_load, .build = log_build, .job = log_job, .key = log_keys, .wide = true };

static void open_log(gh_scr_t *from, const gj_t *job, const gj_t *step)
{
    gh_scr_t *s = ghu_new(&LOG, from->repo);
    if (!s) return;
    log_t *x = s->x = gh_alloc(sizeof *x);
    if (!x) {
        gh_free(s);
        return;
    }
    x->small = true;
    x->failed = step ? bad(step) : bad(job);
    x->from = step ? gh_time_parse(gj_s(step, "started_at")) : 0;
    x->to = step ? gh_time_parse(gj_s(step, "completed_at")) : 0;
    x->all = !x->from;
    gh_copy(s->arg, sizeof s->arg, gj_num(job, "id"));
    gh_copy(s->title, sizeof s->title, gj_s(step ? step : job, "name"));
    ghu_go(from, s);
}

/* ---- the download: one at a time, and it goes on if its screen closes -------------------------------------- */

enum { DL_NONE, DL_WHERE, DL_GO, DL_DONE, DL_FAIL };
static struct {
    int      st, id;
    char     name[110], path[220], sha[65], why[200];
    char    *direct;                /* its public address, if the API sends the file itself */
    uint32_t size, got, total, rate_at, rate_got;
    int      kbs;
    uint32_t ver;
} DL;

bool gh_dl_busy(void)
{
    return DL.st == DL_WHERE || DL.st == DL_GO;
}

static void dl_end(int st, const char *why)
{
    DL.st = st;
    DL.ver++;
    gh_copy(DL.why, sizeof DL.why, why);
    if (DL.id > 0) aos_fetch_release(DL.id);
    DL.id = 0;
    gh_free(DL.direct);
    DL.direct = NULL;
    aos_ui_set_busy(GH_APP_ID, false);
}

void gh_dl_stop(void)
{
    if (!gh_dl_busy()) return;
    gh_jobs_drop(GH_DL_OWNER);
    dl_end(DL_FAIL, _("Cancelada. Lo que llegó queda en la tarjeta: si la pedís de nuevo, sigue desde ahí."));
}

static void dl_fetch(const char *url)
{
    DL.id = aos_fetch_start(url, DL.path, DL.sha[0] ? DL.sha : NULL, DL.size);
    if (DL.id <= 0) {
        dl_end(DL_FAIL, DL.id == -1 ? _("La dirección no sirve.") : _("No se pudo empezar: puede haber otras descargas en marcha."));
        return;
    }
    DL.st = DL_GO;
    DL.ver++;
}

/* The API said where the file is: a signed address of another host, which
 * is asked for without the token */
void gh_dl_job(gh_job_t *j)
{
    if (DL.st != DL_WHERE) return;
    if (j->err) {
        char t[200];
        snprintf(t, sizeof t, "%.110s %.80s", ghu_err_text(j->err), j->why);
        dl_end(DL_FAIL, t);
    } else if (j->location) {
        gh_url_t u;
        if (!gh_url_parse(j->location, &u) || !u.tls) dl_end(DL_FAIL, ghu_err_text(GH_E_REDIRECT));
        else dl_fetch(j->location);
    } else if (DL.direct && gh_istarts(DL.direct, "https://")) {
        char *u = DL.direct;
        DL.direct = NULL;
        dl_fetch(u);
        gh_free(u);
    } else {
        dl_end(DL_FAIL, ghu_err_text(GH_E_PROTO));
    }
}

void gh_dl_tick(void)
{
    if (DL.st != DL_GO) return;
    aos_fetch_info_t f;
    if (!aos_fetch_info(DL.id, &f)) {
        dl_end(DL_FAIL, ghu_err_text(GH_E_NET));
        return;
    }
    DL.got = f.got;
    DL.total = f.total ? f.total : DL.size;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - DL.rate_at >= 1000) {
        DL.kbs = f.got > DL.rate_got && DL.rate_at ? (int)((uint64_t)(f.got - DL.rate_got) * 1000 / 1024 / (now - DL.rate_at)) : 0;
        DL.rate_at = now;
        DL.rate_got = f.got;
    }
    if (f.state == AOS_FETCH_BUSY) return;
    if (f.state == AOS_FETCH_DONE) {
        dl_end(DL_DONE, "");
        char t[160];
        snprintf(t, sizeof t, _("%s ya está en la tarjeta"), DL.name);
        if (GU.hidden) aos_ui_notify(GH_APP_ID, AOS_NOTIF_OTHER, "dl", GH_NAME, t, "");
        else aos_ui_toast(t, 2500);
        return;
    }
    aos_hal_log(GH_TAG, "download failed: %d %.90s", f.status, f.why);
    char t[160];
    switch (f.status) {
    case AOS_FETCH_ERR_FILE: gh_copy(t, sizeof t, _("No se pudo escribir en la tarjeta: puede estar llena.")); break;
    case AOS_FETCH_ERR_HASH:
    case AOS_FETCH_ERR_SIZE: gh_copy(t, sizeof t, _("Lo que llegó no es lo que GitHub publicó: se borró.")); break;
    case AOS_FETCH_ERR_REDIRECT: gh_copy(t, sizeof t, _("La descarga manda a una dirección que no se sigue: no se bajó nada.")); break;
    case 404: gh_copy(t, sizeof t, _("El archivo ya no está donde GitHub dice (404).")); break;
    case 403:
    case 410: gh_copy(t, sizeof t, _("La dirección de la descarga venció: pedila de nuevo y sigue desde donde quedó.")); break;
    default: snprintf(t, sizeof t, _("Se cortó (%d). Pedila de nuevo y sigue desde donde quedó."), f.status);
    }
    dl_end(DL_FAIL, t);
}

/* A name for the card out of one a stranger chose */
static void safe_name(char *o, size_t n, const char *s)
{
    size_t k = 0;
    for (; *s && k + 1 < n; s++) {
        bool ok = (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr("._-+() ", *s);
        if (k == 0 && (*s == '.' || *s == ' ')) ok = false;
        o[k++] = ok ? *s : '_';
    }
    while (k && (o[k - 1] == ' ' || o[k - 1] == '.')) k--;
    o[k] = '\0';
    if (!k) gh_copy(o, n, "archivo");
}

/* ---- a release ------------------------------------------------------------------------------------------------- */

typedef struct {
    int       pick;
    uint32_t  ver;
    lv_obj_t *bar, *txt;
    int       show;             /* how many of its files have a row */
} rel_t;

#define FILES_FEW   12          /* more than these go under the notes... */
#define FILES_STEP  30          /* ...and so many at a time */

static void rel_load(gh_scr_t *s, int flags)
{
    gh_buf_t b = { 0 };
    gh_buf_printf(&b, "/repos/%s/releases/", s->repo);
    if (s->arg[0] && strcmp(s->arg, "latest")) {
        gh_buf_str(&b, "tags/");
        gh_buf_url(&b, s->arg, false);
    } else {
        gh_buf_str(&b, "latest");
    }
    if (b.p) gh_ask(s->id, 0, GH_J_GET, b.p, flags);
    gh_buf_free(&b);
}

static void rel_job(gh_scr_t *s, gh_job_t *j)
{
    ghu_took(s, j);
    ghu_dirty(s);
    if (!j->doc) return;
    gj_free(s->doc[0]);
    s->doc[0] = j->doc;
    j->doc = NULL;
    mdr_free(s->md[0]);
    s->md[0] = ghu_md_read(gj_s(gj_root(s->doc[0]), "body"));
}

static const gj_t *asset(gh_scr_t *s, int i)
{
    const gj_t *a = gj_get(gj_root(s->doc[0]), "assets"), *f = gj_first(a);
    while (f && i--) f = gj_next(a, f);
    return f;
}

static const char *folder(void)
{
    static char d[80];
    const char *sd = aos_hal_path_sd_root();
    snprintf(d, sizeof d, "%.60s/descargas", sd ? sd : aos_hal_path_data());
    return d;
}

static void get_go(int k, void *ud)
{
    gh_scr_t *s = ud;
    const gj_t *f = asset(s, ((rel_t *)s->x)->pick);
    if (k != 0 || !f || gh_dl_busy()) return;
    uint32_t ver = DL.ver;
    memset(&DL, 0, sizeof DL);
    DL.ver = ver + 1;
    safe_name(DL.name, sizeof DL.name, gj_s(f, "name"));
    mkdir(folder(), 0755);
    snprintf(DL.path, sizeof DL.path, "%s/%s", folder(), DL.name);
    DL.size = DL.total = (uint32_t)gj_i(f, "size");
    const char *h = gj_s(f, "digest");
    if (gh_istarts(h, "sha256:") && strlen(h + 7) == 64) gh_copy(DL.sha, sizeof DL.sha, h + 7);
    DL.direct = gh_strdup(gj_s(f, "browser_download_url"));
    char p[GH_REPO_MAX + 70];
    snprintf(p, sizeof p, "/repos/%s/releases/assets/%.24s", s->repo, gj_num(f, "id"));
    DL.st = DL_WHERE;
    aos_ui_set_busy(GH_APP_ID, true);
    if (!gh_ask(GH_DL_OWNER, 0, GH_J_WHERE, p, 0)) dl_end(DL_FAIL, ghu_err_text(GH_E_MEM));
    ghu_dirty(s);
}

static void get_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int i = ghu_item_i(e);
    const gj_t *f = asset(s, i);
    if (!f) return;
    if (gh_dl_busy()) {
        aos_ui_toast(_("Hay otra descarga en marcha"), 2000);
        return;
    }
    ((rel_t *)s->x)->pick = i;
    char name[110], z[24], t[700], p[220];
    safe_name(name, sizeof name, gj_s(f, "name"));
    ghu_size(z, sizeof z, (uint32_t)gj_i(f, "size"));
    snprintf(p, sizeof p, "%s/%s", folder(), name);
    struct stat st;
    bool there = !stat(p, &st);
    const char *h = gj_s(f, "digest");
    snprintf(t, sizeof t, _("Archivo: %s\nTamaño: %s\nDe: GitHub, %s\nA la tarjeta: descargas/%s\n%s%s"), name, z, s->repo, name,
             gh_istarts(h, "sha256:") ? _("Al terminar se compara con la huella que publicó GitHub.") : _("GitHub no publicó su huella: sólo se compara el tamaño."),
             there ? _("\nYa hay uno con ese nombre: se reemplaza.") : "");
    ghu_ask(_("Bajar a la tarjeta"), t, _("Bajar"), false, get_go, s);
}

static void stop_cb(lv_event_t *e)
{
    (void)e;
    gh_dl_stop();
}

static void rel_show(rel_t *x)
{
    if (!x->txt) return;
    char t[260], a[24], b[24];
    ghu_size(a, sizeof a, DL.got);
    ghu_size(b, sizeof b, DL.total);
    if (DL.st == DL_WHERE) gh_copy(t, sizeof t, _("Preguntando dónde está..."));
    else if (DL.st == DL_GO && DL.total && DL.got >= DL.total) gh_copy(t, sizeof t, _("Comprobando que llegó bien..."));
    else if (DL.st == DL_GO) snprintf(t, sizeof t, _("%s de %s  \xC2\xB7  %d KB/s"), a, b, DL.kbs);
    else if (DL.st == DL_DONE) snprintf(t, sizeof t, _("En la tarjeta: descargas/%s"), DL.name);
    else gh_copy(t, sizeof t, DL.why);
    lv_label_set_text(x->txt, t);
    if (x->bar) lv_bar_set_value(x->bar, DL.total ? (int32_t)((uint64_t)DL.got * 1000 / DL.total) : 0, LV_ANIM_OFF);
}

static void rel_tick(gh_scr_t *s)
{
    rel_t *x = s->x;
    if (x->ver != DL.ver) ghu_dirty(s);
    else if (gh_dl_busy()) rel_show(x);
}

static void files_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    ((rel_t *)s->x)->show += FILES_STEP;
    ghu_dirty(s);
}

static void rel_files(gh_scr_t *s, lv_obj_t *c, const gj_t *as)
{
    rel_t *x = s->x;
    int all = (int)gj_len(as), i = 0;
    if (!all) return;
    char t[300], a[40], n[24];
    if (all > FILES_FEW) snprintf(t, sizeof t, "%s  \xC2\xB7  %d", _("Archivos"), all);
    else gh_copy(t, sizeof t, _("Archivos"));
    ghu_label(c, t, aos_font_small, AOS_C_DIM);
    if (x->show < FILES_STEP) x->show = FILES_STEP;
    for (const gj_t *f = gj_first(as); f && i < x->show; f = gj_next(as, f), i++) {
        lv_obj_t *o = ghu_item(s, c, i, get_cb);
        lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(o, 14, 0);
        ghu_label(o, AOS_SYM_DOWNLOAD, &aos_sym_28, AOS_C_ACCENT);
        lv_obj_t *m = ghu_box(o, 10, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(m, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_grow(m, 1);
        ghu_text(m, gj_s(f, "name"), aos_font_small, AOS_C_TEXT);
        ghu_size(a, sizeof a, (uint32_t)gj_i(f, "size"));
        ghu_count(n, sizeof n, (int)gj_i(f, "download_count"));
        snprintf(t, sizeof t, _("%s  \xC2\xB7  bajado %s veces"), a, n);
        ghu_label(m, t, aos_font_caption, AOS_C_DIM);
    }
    if (i < all) lv_obj_center(ghu_label(ghu_item(s, c, 100000, files_cb), _("Ver más"), aos_font_small, AOS_C_ACCENT));
}

static void rel_build(gh_scr_t *s)
{
    rel_t *x = s->x;
    x->bar = x->txt = NULL;
    x->ver = DL.ver;
    const gj_t *d = s->doc[0] ? gj_root(s->doc[0]) : NULL;
    const char *nm = d ? gj_s(d, "name") : "";
    ghu_bar(s, *nm ? nm : d ? gj_s(d, "tag_name") : s->arg, s->repo);
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    if (!d) {
        if (s->err) ghu_error(s, c);
        else ghu_wait(s, c);
        return;
    }
    ghu_stale(s, c);
    char t[300], a[40];
    ghu_ago(a, sizeof a, gh_time_parse(gj_s(d, "published_at")));
    snprintf(t, sizeof t, "%.100s  \xC2\xB7  %.60s  \xC2\xB7  %s", gj_s(d, "tag_name"), gj_s(d, "author.login"), a);
    lv_obj_t *r = ghu_row(c, lv_pct(100), 12);
    lv_obj_set_flex_grow(ghu_dots(r, t, aos_font_caption, AOS_C_DIM, 10), 1);
    if (gj_b(d, "prerelease")) ghu_tag(r, _("previa"), "B45309");
    if (DL.st != DL_NONE) {
        lv_obj_t *k = ghu_card(c);
        r = ghu_row(k, lv_pct(100), 12);
        ghu_label(r, DL.st == DL_DONE ? AOS_SYM_CHECK : DL.st == DL_FAIL ? AOS_SYM_ALERT_OUTLINE : AOS_SYM_DOWNLOAD, &aos_sym_28,
                  DL.st == DL_DONE ? AOS_C_GREEN : DL.st == DL_FAIL ? AOS_C_ORANGE : AOS_C_ACCENT);
        lv_obj_set_flex_grow(ghu_dots(r, DL.name, aos_font_small, AOS_C_TEXT, 10), 1);
        if (gh_dl_busy()) {
            ghu_chip(r, _("Cancelar"), false, stop_cb, s);
            x->bar = lv_bar_create(k);
            lv_obj_set_size(x->bar, lv_pct(100), 8);
            lv_bar_set_range(x->bar, 0, 1000);
            lv_obj_set_style_bg_color(x->bar, AOS_C_CARD2, 0);
            lv_obj_set_style_bg_opa(x->bar, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(x->bar, AOS_C_ACCENT, LV_PART_INDICATOR);
        }
        x->txt = ghu_wrap(k, "", aos_font_caption, AOS_C_DIM);
        rel_show(x);
    }
    const gj_t *as = gj_get(d, "assets");
    bool many = gj_len(as) > FILES_FEW;
    if (!many) rel_files(s, c, as);
    if (s->md[0] && s->md[0]->n) ghu_md(s, c, s->md[0], s->w - 36, "", true);
    if (many) rel_files(s, c, as);
    ghu_scroll_back(s);
}

static const gh_ops_t REL = { .load = rel_load, .build = rel_build, .job = rel_job, .tick = rel_tick };

void gh_open_release(gh_scr_t *from, const char *repo, const char *tag)
{
    gh_scr_t *s = ghu_new(&REL, repo);
    if (!s) return;
    s->x = gh_alloc(sizeof(rel_t));
    if (!s->x) {
        gh_free(s);
        return;
    }
    gh_copy(s->arg, sizeof s->arg, tag);
    ghu_go(from, s);
}
