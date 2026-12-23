/*
 * P4OS - Agenda: the app around the engine (agd.h): the files and the
 * subscriptions (agd_store.c), the reminders (agd_remind.c), the portal's
 * page (agd_portal.c). The screens are in agd_ui.h.
 *
 * Only LVGL's thread changes the model. Files are read, written and parsed
 * in a thread of its own that lives while there is work (agd_store.c), and
 * what it brings is taken in by agd_store_tick().
 */
#pragma once

#include "agd.h"

#define AGD_SUB_MAX     16
#define AGD_SUB_BYTES   (8 * 1024 * 1024)

/* What came of the last update of a subscription (agd_cal_t.err) */
enum { AGD_SUB_OK = 0, AGD_SUB_NET, AGD_SUB_HTTP, AGD_SUB_NOTCAL, AGD_SUB_CUT, AGD_SUB_BIG, AGD_SUB_MEM, AGD_SUB_NOURL, AGD_SUB_CARD };

typedef struct {
    agd_cal_t *c[AGD_CAL_MAX];
    int        n;
    /* the preferences, in agenda.cfg */
    int        wkst;            /* the week's first day: 0 Monday, 5 Saturday, 6 Sunday */
    int        day_at;          /* minutes: when a whole day's reminder and a birthday's ring */
    int        feb29;           /* AGD_FEB28, AGD_MAR1 */
    int        def_alarm;       /* a new event's reminder, minutes before; -1 none */
    bool       bg;              /* remind with the app closed, from the board's start */
    bool       insist;          /* keep beeping until somebody looks */
    int        view;            /* the last tab */
    /* */
    bool       loading;         /* the files are being read */
    bool       nocard;
    int        save_err;        /* a write failed: said on the screen until one works */
    uint32_t   ver;             /* moves when what is shown of the calendars changes */
    uint32_t   sver;            /* ...and when only how a subscription is doing does */
} agd_state_t;

#define AG agd_state
extern agd_state_t AG;

/* ---- agd_store.c ------------------------------------------------------------------------------- */

void        agd_store_open(void);
void        agd_store_tick(void);               /* a few times a second */
void        agd_store_close(void);              /* writes what is pending and waits for the thread */
void        agd_store_flush(void);              /* writes what is pending now, on the way out of the screen */
bool        agd_store_busy(void);
const char *agd_store_dir(void);
void        agd_cfg_touch(void);                /* a preference changed */

/* After changing a calendar's events, name or colour: links it, saves it soon. */
void        agd_touch(agd_cal_t *c);
int         agd_cal_index(const agd_cal_t *c);
agd_cal_t  *agd_cal_by_file(const char *file);
agd_cal_t  *agd_cal_of_kind(int kind, bool make);       /* the first the person can write */
agd_cal_t  *agd_cal_make(int kind, const char *name, uint32_t color);
bool        agd_cal_remove(agd_cal_t *c);
extern const uint32_t agd_colors[10];

/* A subscription. NULL: 'why' says what is wrong with the address. */
agd_cal_t  *agd_sub_add(const char *url, const char *name, uint32_t color, const char **why);
void        agd_sub_update(agd_cal_t *c);       /* now, NULL all */
bool        agd_sub_updating(const agd_cal_t *c);

/* Importing: read in the thread, then asked where to. */
typedef struct {
    int        state;           /* 0 none, 1 reading, 2 ready, 3 not a calendar nor contacts */
    char       path[200];
    agd_cal_t *cal;             /* what an .ics brought, or a .vcf's birthdays */
    agd_read_t rd;
    bool       vcf;
    int        cards;
} agd_import_t;
extern agd_import_t agd_imp;
bool        agd_import_start(const char *path);
void        agd_import_drop(void);
/* Tasks go to the tasks' list, birthdays to theirs, events to 'to' (NULL: a
 * new calendar with the file's name). */
void        agd_import_take(agd_cal_t *to, int *added, int *updated, int *same);
/* One calendar, or all (NULL), to a file of the card; in the thread. */
bool        agd_export(const agd_cal_t *c, const char *path);
int         agd_export_state(void);             /* 0 none, 1 writing, 2 done, 3 failed */

/* ---- agd_remind.c -------------------------------------------------------------------------------- */

typedef struct {
    int64_t  at;                /* utc: when it rings */
    int64_t  t0, t1;
    int64_t  wall;
    uint32_t uh, fh;            /* the event's and the calendar's file's hashes */
    bool     allday, todo, quiet, snoozed;
    char     title[96];
    char     place[48];
} agd_ring_t;

#define AGD_RINGS 48

/* Why a reminder may not be heard or seen: bits, the worst first */
enum {
    AGD_MUTE_CLOCK = 1 << 0,    /* the board does not know the time */
    AGD_MUTE_CAT   = 1 << 1,    /* Calendar's notices are off in Settings */
    AGD_MUTE_DND   = 1 << 2,    /* do not disturb, right now */
    AGD_MUTE_SOUND = 1 << 3,    /* the notices make no sound */
    AGD_MUTE_VOL   = 1 << 4,    /* the volume is at 0 */
    AGD_MUTE_CLOSED = 1 << 5,   /* not with the app closed: the option is off */
};

void        agd_remind_open(void);
void        agd_remind_tick(void);              /* once a second is enough */
void        agd_remind_close(bool leaving);
unsigned    agd_remind_mute(void);
const agd_ring_t *agd_remind_next(int i);       /* the coming ones, in order; NULL past the end */
bool        agd_remind_needed(void);            /* there is something to stay alive for */
const agd_ring_t *agd_remind_ringing(void);     /* the one that rang and nobody saw yet */
void        agd_remind_ack(void);
void        agd_remind_snooze(const agd_ring_t *r, int minutes);        /* < 0: tomorrow at day_at */
void        agd_remind_unsnooze(uint32_t uh, int64_t wall);
int64_t     agd_remind_snoozed(uint32_t uh, int64_t wall);              /* until when, 0 no */
int         agd_remind_missed(const agd_ring_t **list);                 /* rang with the board off */
void        agd_remind_missed_seen(void);
int  agd_remind_missed_new(void);       /* those not looked at yet */
/* "e|uid|wall|file" of a notice touched, to its event */
bool        agd_find(uint32_t uh, uint32_t fh, int64_t wall, agd_cal_t **c, agd_ev_t **e);
bool        agd_arg_parse(const char *arg, uint32_t *uh, uint32_t *fh, int64_t *wall);

int64_t     agd_now(void);                      /* utc */
int32_t     agd_today(void);

/* ---- agd_portal.c ----------------------------------------------------------------------------------- */

void        agd_portal_tick(void);
void        agd_portal_stop(void);
