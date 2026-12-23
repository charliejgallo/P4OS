/*
 * P4OS - Agenda: the reminders (agd_app.h).
 *
 * What an app can do today, and this does: with AOS_APP_FLAG_BACKGROUND it
 * goes on ticking when it is left, with aos_ui_boot_start_set() it is
 * started with the board, hidden, and aos_ui_notify() is a notice under its
 * name with the system's sound, over whatever is on the screen or on the
 * lock screen. So a reminder rings as long as the app is alive, and it is
 * alive while it is needed: it leaves the memory when there is nothing to
 * wait for.
 *
 * What it cannot: ring with the board off (it says afterwards what passed),
 * nor after somebody closes it from the open apps (it says so on its way
 * out). And the system may keep a notice quiet: agd_remind_mute() asks why,
 * and the screens say it.
 *
 * remind.txt keeps the moment up to which reminders were looked at, and the
 * put-off ones, so a restart neither repeats nor forgets one.
 */
#include "agd_app.h"
#include "agd_ui.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define AHEAD_S     (25 * 3600)
#define SNOOZES     16
#define MISSED      12
#define LATE_S      90                  /* later than this, it says when it was */
#define BACK_S      (7 * AGD_DAY)       /* of a board that was off for a month, the last week */
#define INSIST_S    60
#define BOOT_PREF   "ag_boot"

static struct {
    bool       open, ready;             /* ready: the files are in and the clock is right */
    int64_t    last;                    /* up to when they were rung */
    int64_t    saved;                   /* 'last' as it is on the card */
    agd_ring_t next[AGD_RINGS];
    int        n;
    int64_t    until;                   /* 'next' has everything up to here */
    uint32_t   ver;
    int64_t    made;
    agd_ring_t snooze[SNOOZES];
    int        ns;
    agd_ring_t missed[MISSED];
    int        nm;
    bool       seen;                    /* and they were looked at */
    agd_ring_t ringing;
    bool       is_ringing;
    uint32_t   ring_ms, beep_ms;
    bool       needed;
    bool       boot_was;                /* what we last asked of the boot's list (BOOT_PREF) */
    bool       dirty;
} R;

static const char KEY_CLOSED[] = "closed";

/* ---- finding, naming --------------------------------------------------------------------------------- */

bool agd_find(uint32_t uh, uint32_t fh, int64_t wall, agd_cal_t **c, agd_ev_t **e)
{
    for (int i = 0; i < AG.n; i++) {
        if (agd_hash(AG.c[i]->file) != fh) continue;
        agd_ev_t *m = NULL;
        for (int k = 0; k < AG.c[i]->n; k++) {
            agd_ev_t *x = AG.c[i]->ev[k];
            if (x->uh != uh) continue;
            if (x->rid.kind == AGD_T_NONE) m = m ? m : x;
            else if (x->start.wall == wall) {       /* one changed by itself */
                m = x;
                break;
            }
        }
        if (!m) return false;
        *c = AG.c[i];
        *e = m;
        return true;
    }
    return false;
}

static void arg_of(const agd_ring_t *r, char *out, size_t n)
{
    snprintf(out, n, "e|%08lx|%08lx|%lld", (unsigned long)r->uh, (unsigned long)r->fh, (long long)r->wall);
}

bool agd_arg_parse(const char *arg, uint32_t *uh, uint32_t *fh, int64_t *wall)
{
    unsigned long a, b;
    long long w;
    if (!arg || sscanf(arg, "e|%lx|%lx|%lld", &a, &b, &w) != 3) return false;
    *uh = (uint32_t)a;
    *fh = (uint32_t)b;
    *wall = w;
    return true;
}

static void key_of(const agd_ring_t *r, char *out, size_t n)
{
    snprintf(out, n, "r%08lx%llx", (unsigned long)r->uh, (unsigned long long)r->wall);
}

/* ---- the state on the card ----------------------------------------------------------------------------- */

static void path_of(char *out, size_t n, const char *ext) { snprintf(out, n, "%s/remind.txt%s", agd_store_dir(), ext); }

/* Small, and here: once an hour, when one rings and when one is put off */
static void state_save(void)
{
    char p[200], t[200];
    R.dirty = false;
    R.saved = R.last;
    if (AG.nocard) return;
    agd_buf_t b = { 0 };
    agd_buf_printf(&b, "last %lld\n", (long long)R.last);
    for (int i = 0; i < R.ns; i++) {
        const agd_ring_t *s = &R.snooze[i];
        agd_buf_printf(&b, "snooze %lld %lld %lld %lld %lx %lx %d %d %s\n", (long long)s->at, (long long)s->t0, (long long)s->t1, (long long)s->wall,
                       (unsigned long)s->uh, (unsigned long)s->fh, s->allday, s->todo, s->title);
    }
    agd_buf_str(&b, "end\n");
    path_of(t, sizeof t, ".tmp");
    path_of(p, sizeof p, "");
    int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        bool ok = b.p && write(fd, b.p, b.n) == (int)b.n && fsync(fd) == 0;
        ok = close(fd) == 0 && ok;
        if (ok) {
            unlink(p);
            rename(t, p);
        }
    }
    agd_buf_free(&b);
}

static void state_load(void)
{
    char p[200], *t = agd_alloc(8193);
    if (!t) return;
    for (int i = 0; i < 2; i++) {
        path_of(p, sizeof p, i ? ".tmp" : "");
        int fd = open(p, O_RDONLY, 0);
        if (fd < 0) continue;
        int n = (int)read(fd, t, 8192);
        close(fd);
        t[n > 0 ? n : 0] = 0;
        if (n < 5 || strcmp(t + n - 4, "end\n")) continue;
        for (char *s = t; s && *s;) {
            char *e = strchr(s, '\n');
            if (e) *e = 0;
            long long a, b, c, d;
            unsigned long u, f;
            int al, todo, at = 0;
            if (sscanf(s, "last %lld", &a) == 1) R.last = R.saved = a;
            else if (R.ns < SNOOZES && sscanf(s, "snooze %lld %lld %lld %lld %lx %lx %d %d %n", &a, &b, &c, &d, &u, &f, &al, &todo, &at) == 8 && at) {
                agd_ring_t *r = &R.snooze[R.ns++];
                *r = (agd_ring_t){ .at = a, .t0 = b, .t1 = c, .wall = d, .uh = (uint32_t)u, .fh = (uint32_t)f, .allday = al, .todo = todo, .snoozed = true };
                agd_copy(r->title, sizeof r->title, s + at);
            }
            s = e ? e + 1 : NULL;
        }
        break;
    }
    agd_free(t);
}

/* ---- what comes ------------------------------------------------------------------------------------------- */

typedef struct {
    agd_ring_t *l;
    int         n, cap;
    int64_t     from, to;               /* (from, to] */
    bool        cut;
} list_t;

static void put(list_t *l, const agd_ring_t *r)
{
    if (r->at <= l->from || r->at > l->to) return;
    int i = l->n;
    if (i == l->cap) {
        l->cut = true;
        if (r->at >= l->l[i - 1].at) return;
        i--;
    } else
        l->n++;
    while (i > 0 && l->l[i - 1].at > r->at) {
        l->l[i] = l->l[i - 1];
        i--;
    }
    l->l[i] = *r;
}

static void one(list_t *l, const agd_cal_t *c, const agd_ev_t *e, int64_t t0, int64_t t1, int64_t wall, const agd_alarm_t *al, int nal, bool allday)
{
    for (int k = 0; k < nal; k++) {
        agd_ring_t r = { .t0 = t0, .t1 = t1, .wall = wall, .uh = e->uh, .fh = agd_hash(c->file), .allday = allday, .todo = e->type == AGD_TODO, .quiet = c->quiet };
        if (al[k].is_abs) r.at = al[k].at;
        else if (allday && !al[k].from_end) r.at = agd_local_utc(agd_wall(agd_day_of(wall), 0) + al[k].off);     /* 9:00 is 9:00 the day the clock changes too */
        else r.at = (al[k].from_end ? t1 : t0) + al[k].off;
        if (r.at <= l->from || r.at > l->to) continue;
        agd_copy(r.title, sizeof r.title, e->title);
        for (char *p = r.title; *p; p++) if (*p == '\n') *p = ' ';
        agd_copy(r.place, sizeof r.place, e->place);
        put(l, &r);
    }
}

/* Every reminder in (from, to]; true when there is any later one too. */
static bool collect(list_t *l)
{
    bool later = false;
    agd_occs_t o = { .max = 400 };
    for (int i = 0; i < AG.n; i++) {
        agd_cal_t *c = AG.c[i];
        if (c->quiet) continue;
        for (int k = 0; k < c->n; k++) {
            agd_ev_t *e = c->ev[k];
            if (e->flags & (AGD_FL_DONE | AGD_FL_CANCELLED) || e->start.kind == AGD_T_NONE) continue;
            bool allday = agd_ev_allday(e);
            agd_alarm_t def = { .off = allday ? AG.day_at * 60 : -c->def_alarm * 60 };
            const agd_alarm_t *al = e->al;
            int nal = e->nal;
            if (!nal && c->def_alarm >= 0 && e->type == AGD_EVENT) {
                if (allday && c->def_alarm >= 1440) def.off -= c->def_alarm / 1440 * AGD_DAY;
                al = &def;
                nal = 1;
            }
            if (!nal) continue;
            int32_t lo = 0, hi = 0;
            for (int a = 0; a < nal; a++) {
                if (al[a].is_abs) {
                    if (al[a].at > l->to) later = true;
                    continue;
                }
                if (al[a].off < lo) lo = al[a].off;
                if (al[a].off > hi) hi = al[a].off;
            }
            if (e->type == AGD_TODO) {
                /* each time done, it moves: only this one is asked for */
                bool ht;
                int64_t due = agd_todo_due(e, &ht), t0 = agd_dt_utc(&e->start);
                if (due + hi > l->to) later = true;
                one(l, c, e, t0, due, e->start.wall, al, nal, allday);
                continue;
            }
            if (e->hi != AGD_FOREVER && e->hi + hi < l->from) continue;
            if (e->hi == AGD_FOREVER || e->hi + lo > l->to) later = true;
            if (al[0].is_abs && nal == 1) {
                one(l, c, e, agd_dt_utc(&e->start), agd_ev_end(e, e->start.wall, agd_dt_utc(&e->start)), e->start.wall, al, nal, allday);
                continue;
            }
            o.n = 0;
            agd_occ_ev(&o, e, i, l->from - hi - AGD_DAY, l->to - lo + AGD_DAY);
            for (int q = 0; q < o.n; q++) one(l, c, e, o.o[q].t0, o.o[q].t1, o.o[q].wall, al, nal, allday);
        }
    }
    agd_occ_free(&o);
    return later;
}

static void remake(int64_t now)
{
    list_t l = { .l = R.next, .cap = AGD_RINGS, .from = R.last, .to = now + AHEAD_S };
    memset(R.next, 0, sizeof R.next);
    bool later = collect(&l);
    for (int i = 0; i < R.ns; i++) {
        agd_ring_t s = R.snooze[i];
        if (s.at <= l.from) s.at = l.from + 1;
        put(&l, &s);
        later |= s.at > l.to;
    }
    R.n = l.n;
    R.until = l.cut ? R.next[R.n - 1].at : l.to;
    R.ver = AG.ver;
    R.made = now;
    R.needed = later || R.n > 0;
}

/* ---- ringing -------------------------------------------------------------------------------------------------- */

static void say_when(const agd_ring_t *r, char *out, size_t n, int64_t now)
{
    char day[48], hour[16];
    int32_t d = r->allday ? agd_day_of(r->wall) : agd_day_of(agd_local(r->todo ? r->t1 : r->t0)), today = agd_day_of(agd_local(now));
    agd_ui_day(day, sizeof day, d, today);
    if (r->allday) snprintf(out, n, "%s", day);
    else {
        agd_ui_hour(hour, sizeof hour, agd_local(r->todo ? r->t1 : r->t0));
        if (d == today) snprintf(out, n, "%s", hour);
        else snprintf(out, n, "%s, %s", day, hour);
    }
}

static void ring(const agd_ring_t *r, int64_t now)
{
    char msg[200], when[80], key[40], arg[64];
    say_when(r, when, sizeof when, now);
    if (r->place[0]) snprintf(msg, sizeof msg, "%s · %s", when, r->place);
    else if (r->todo) snprintf(msg, sizeof msg, "%s: %s", _("Tarea"), when);
    else snprintf(msg, sizeof msg, "%s", when);
    key_of(r, key, sizeof key);
    arg_of(r, arg, sizeof arg);
    aos_ui_notify(AGD_APP_ID, AOS_NOTIF_SCHEDULE, key, r->title[0] ? r->title : _("Sin título"), msg, arg);
    R.ringing = *r;
    R.is_ringing = true;
    R.ring_ms = R.beep_ms = lv_tick_get();
    if (r->snoozed)
        for (int i = 0; i < R.ns; i++)
            if (R.snooze[i].uh == r->uh && R.snooze[i].wall == r->wall) {
                R.snooze[i] = R.snooze[--R.ns];
                break;
            }
}

/* What should have rung while the board was off, or the app closed */
static void catch_up(int64_t now)
{
    if (!R.last || R.last > now + AGD_DAY) {    /* the first time, or a clock that was wrong */
        R.last = now;
        return;
    }
    if (now - R.last < LATE_S) return;
    agd_ring_t *t = agd_alloc(sizeof *t * AGD_RINGS);
    if (!t) return;
    list_t l = { .l = t, .cap = AGD_RINGS, .from = R.last > now - BACK_S ? R.last : now - BACK_S, .to = now };
    collect(&l);
    for (int i = 0; i < R.ns; i++) if (R.snooze[i].at <= now) put(&l, &R.snooze[i]);
    int rung = 0;
    if (R.seen) R.nm = 0, R.seen = false;
    int had = R.nm;
    for (int i = 0; i < l.n; i++) {
        /* still worth it: it has not ended */
        int64_t over = t[i].todo ? AGD_FOREVER : t[i].allday ? agd_local_utc(agd_wall(agd_day_of(t[i].wall) + 1, 0)) : t[i].t1 > t[i].t0 ? t[i].t1 : t[i].t0 + 600;
        if (over > now && rung < 4) {
            ring(&t[i], now);
            rung++;
        } else if (R.nm < MISSED)
            R.missed[R.nm++] = t[i];
    }
    /* a put-off one whose moment passed was dealt with above, either way */
    for (int i = R.ns - 1; i >= 0; i--) if (R.snooze[i].at <= now) R.snooze[i] = R.snooze[--R.ns];
    if (R.nm > had) {
        char m[96];
        AG.ver++;                       /* Hoy has a card for them */
        snprintf(m, sizeof m, _("Pasaron mientras la Agenda no estaba abierta: %d"), R.nm);
        aos_ui_notify(AGD_APP_ID, AOS_NOTIF_SCHEDULE, "missed", _("Recordatorios perdidos"), m, "missed");
    }
    agd_free(t);
    R.last = now;
    R.dirty = true;
}

/* ---- staying alive ----------------------------------------------------------------------------------------------- */

static bool boot_want(void)
{
    if (!AG.bg) return false;
    if (R.needed) return true;
    /* a calendar of others may bring one tomorrow: somebody has to ask */
    for (int i = 0; i < AG.n; i++) if (AG.c[i]->sub && !AG.c[i]->quiet) return true;
    return false;
}

/* The boot's list is the person's too (Settings, Developer): taking the app
 * off there is the same as the switch here. That it was on the list is kept
 * in the board, where the list is, and not on the card: with a card that
 * comes from another board nobody took it off. */
static void boot_sync(void)
{
    bool is = aos_ui_boot_start_get(AGD_APP_ID);
    if (R.boot_was && !is && AG.bg) {
        AG.bg = false;
        agd_cfg_touch();
    }
    bool want = boot_want();
    if (want != is) aos_ui_boot_start_set(AGD_APP_ID, want);
    if (R.boot_was != want) {
        R.boot_was = want;
        if (want) aos_hal_pref_set_i32(BOOT_PREF, 1);
        else aos_hal_pref_erase(BOOT_PREF);
    }
}

bool agd_remind_needed(void) { return R.needed || !R.ready; }

unsigned agd_remind_mute(void)
{
    unsigned m = 0;
    if (!aos_hal_time_is_valid()) m |= AGD_MUTE_CLOCK;
    if (!(aos_hal_notif_categories() >> AOS_NOTIF_SCHEDULE & 1)) m |= AGD_MUTE_CAT;
    if (aos_hal_notif_dnd_active()) m |= AGD_MUTE_DND;
    if (!aos_hal_notif_sound()) m |= AGD_MUTE_SOUND;
    if (aos_hal_volume_get() <= 0) m |= AGD_MUTE_VOL;
    if (!AG.bg) m |= AGD_MUTE_CLOSED;
    return m;
}

/* Its notice is still in the centre: nobody touched it or swiped it off */
static bool listed(const agd_ring_t *r)
{
    char key[40];
    key_of(r, key, sizeof key);
    uint32_t uid = aos_ui_notify_uid(AGD_APP_ID, key);
    aos_notif_t *n = agd_alloc(sizeof *n);
    bool is = false;
    for (int i = 0; n && !is && i < aos_hal_notif_count(); i++) is = aos_hal_notif_at(i, n) && n->uid == uid;
    agd_free(n);
    return is;
}

/* ---- the rest of the API ------------------------------------------------------------------------------------------- */

const agd_ring_t *agd_remind_next(int i) { return i >= 0 && i < R.n ? &R.next[i] : NULL; }
const agd_ring_t *agd_remind_ringing(void) { return R.is_ringing ? &R.ringing : NULL; }

void agd_remind_ack(void)
{
    if (!R.is_ringing) return;
    char key[40];
    key_of(&R.ringing, key, sizeof key);
    aos_ui_notify_withdraw(AGD_APP_ID, key);
    R.is_ringing = false;
}

void agd_remind_unsnooze(uint32_t uh, int64_t wall)
{
    for (int i = R.ns - 1; i >= 0; i--)
        if (R.snooze[i].uh == uh && R.snooze[i].wall == wall) {
            R.snooze[i] = R.snooze[--R.ns];
            R.dirty = true;
            R.ver--;
        }
}

int64_t agd_remind_snoozed(uint32_t uh, int64_t wall)
{
    for (int i = 0; i < R.ns; i++) if (R.snooze[i].uh == uh && R.snooze[i].wall == wall) return R.snooze[i].at;
    return 0;
}

void agd_remind_snooze(const agd_ring_t *r, int minutes)
{
    agd_ring_t s = *r;
    char key[40];
    int64_t now = agd_now();
    agd_remind_unsnooze(r->uh, r->wall);
    s.at = minutes >= 0 ? now + minutes * 60 : agd_local_utc(agd_wall(agd_day_of(agd_local(now)) + 1, AG.day_at * 60));
    s.snoozed = true;
    if (R.ns == SNOOZES) memmove(R.snooze, R.snooze + 1, sizeof *R.snooze * (SNOOZES - 1)), R.ns--;
    R.snooze[R.ns++] = s;
    key_of(r, key, sizeof key);
    aos_ui_notify_withdraw(AGD_APP_ID, key);
    if (R.is_ringing && R.ringing.uh == r->uh && R.ringing.wall == r->wall) R.is_ringing = false;
    R.ver--;                            /* the list is made again */
    state_save();
}

int agd_remind_missed(const agd_ring_t **l)
{
    *l = R.missed;
    return R.nm;
}

/* The list stays: the page may be drawn again under the eyes */
void agd_remind_missed_seen(void)
{
    if (R.nm && !R.seen) aos_ui_notify_withdraw(AGD_APP_ID, "missed");
    R.seen = true;
}

int agd_remind_missed_new(void) { return R.seen ? 0 : R.nm; }

void agd_remind_open(void)
{
    memset(&R, 0, sizeof R);
    R.open = true;
    int32_t was = 0;
    R.boot_was = aos_hal_pref_get_i32(BOOT_PREF, &was) && was;
    state_load();
    aos_ui_notify_withdraw(AGD_APP_ID, KEY_CLOSED);
}

void agd_remind_tick(void)
{
    if (!R.open || AG.loading || !aos_hal_time_is_valid()) return;
    int64_t now = agd_now();
    if (!R.ready) {
        R.ready = true;
        catch_up(now);
    }
    /* the clock was put back, or jumped far ahead: from where it is now */
    if (now < R.last - 120) R.last = now, R.ver--;
    else if (now - R.last > 3600) catch_up(now), R.ver--;
    if (R.ver != AG.ver || now - R.made > 3600 || now < R.made || now >= R.until) {
        remake(now);
        boot_sync();
    } else if (boot_want() != R.boot_was)       /* the switch, a calendar's reminders */
        boot_sync();
    while (R.n && R.next[0].at <= now) {
        agd_ring_t r = R.next[0];
        memmove(R.next, R.next + 1, sizeof *R.next * (size_t)(R.n - 1));
        R.n--;
        ring(&r, now);
        R.dirty = true;
    }
    R.last = now;
    if (R.is_ringing) {
        uint32_t ms = lv_tick_get();
        bool there = listed(&R.ringing);
        if (AG.insist && there && ms - R.ring_ms < INSIST_S * 1000 && aos_hal_notif_sound() && !aos_hal_notif_dnd_active()) {
            if (ms - R.beep_ms > 1900) {
                R.beep_ms = ms;
                aos_hal_beep(1760, 140);
            }
        }
        if (!there && ms - R.ring_ms > 3000) R.is_ringing = false;      /* somebody saw it, or the board keeps them quiet */
    }
    if (R.dirty || now - R.saved > 3600) state_save();
}

void agd_remind_close(bool leaving)
{
    if (!R.open) return;
    if (R.ready) state_save();
    if (leaving && R.ready && AG.bg && R.n) {
        char day[80], m[200];
        say_when(&R.next[0], day, sizeof day, agd_now());
        snprintf(m, sizeof m, _("No va a avisar hasta que la abras o reinicies la placa. Lo próximo: %s, %s"), R.next[0].title, day);
        aos_ui_notify(AGD_APP_ID, AOS_NOTIF_SCHEDULE, KEY_CLOSED, _("La Agenda se cerró"), m, NULL);
    }
    R.open = false;
}
