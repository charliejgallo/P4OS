/*
 * P4OS - Agenda: the model and the engine under the screens (README.md).
 *
 * Nothing here knows about LVGL, and only agd_store.c, agd_remind.c and
 * agd_portal.c know about the HAL: the rest (iCalendar, repetitions, zones,
 * vCard, what happens between two moments) builds on the Mac as it is, for
 * tests/agenda_host.
 *
 * Two kinds of time, both int64_t seconds:
 *   wall   what a clock on the wall says, counted as if it were UTC. A date
 *          is a wall time at 00:00.
 *   utc    the instant.
 * agd_dt_t is a wall time with the zone that makes it an instant.
 */
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define AGD_APP_ID  "aos.agenda"
#define AGD_TAG     "agenda"
#define AGD_DAY     86400
#define AGD_FOREVER INT64_MAX

/* ---- memory and text (agd_util.c) ---------------------------------------------------------------- */

void  *agd_alloc(size_t n);             /* zeroed, in PSRAM */
void  *agd_realloc(void *p, size_t n);
void   agd_free(void *p);
char  *agd_strdup(const char *s);

typedef struct {
    char  *p;
    size_t n, cap;
    bool   oom;
} agd_buf_t;

void agd_buf_add(agd_buf_t *b, const void *s, size_t n);
void agd_buf_str(agd_buf_t *b, const char *s);
void agd_buf_ch(agd_buf_t *b, char c);
void agd_buf_printf(agd_buf_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void agd_buf_json(agd_buf_t *b, const char *s);         /* quoted and escaped */
void agd_buf_free(agd_buf_t *b);

void  agd_copy(char *dst, size_t n, const char *src);   /* cut at a character */
bool  agd_ieq(const char *a, const char *b);
bool  agd_istarts(const char *s, const char *head);
bool  agd_ihas(const char *s, const char *what);        /* contains, ASCII case and accents folded */
char *agd_trim(char *s);
long long agd_ll(const char *s);
bool  agd_utf8_ok(const char *s);
char *agd_to_utf8(const char *s);       /* a copy: as it is if it is UTF-8, else read as Latin-1 */
uint32_t agd_hash(const char *s);
uint32_t agd_hash_more(uint32_t h, const void *p, size_t n);
int   agd_cmp_i64(const void *a, const void *b);

/* ---- dates (agd_util.c) ---------------------------------------------------------------------------- */

int32_t agd_days(int y, int m, int d);                  /* days since 1970-01-01; m 1..12 */
void    agd_civil(int32_t days, int *y, int *m, int *d);
int     agd_wday(int32_t days);                         /* 0 Monday .. 6 Sunday */
int     agd_dim(int y, int m);
bool    agd_leap(int y);
int     agd_iso_week(int32_t day);
int32_t agd_day_of(int64_t wall);                       /* the floor, also before 1970 */
int32_t agd_sec_of(int64_t wall);
static inline int64_t agd_wall(int32_t day, int32_t sec) { return (int64_t)day * AGD_DAY + sec; }

/* ---- zones (agd_tz.c) ------------------------------------------------------------------------------- */

enum { AGD_T_NONE = 0, AGD_T_DATE, AGD_T_FLOAT, AGD_T_UTC, AGD_T_ZONE };

typedef struct {
    int64_t wall;
    uint8_t kind;               /* AGD_T_* */
    int16_t zone;               /* an index of agd_tz_*, with AGD_T_ZONE */
} agd_dt_t;

typedef struct {
    int64_t at;                 /* utc */
    int32_t before, after;      /* seconds east of UTC */
} agd_trans_t;

/* One STANDARD or DAYLIGHT of a VTIMEZONE */
typedef struct {
    int64_t start;              /* wall, in 'from' */
    int32_t from, to;
    bool    has_rule;
    struct agd_rule *rule;
    int64_t rdate[64];
    int     nrdate;
} agd_obs_t;

typedef struct { const char *name; int rule; } agd_zone_name_t;
extern const char *const agd_zone_rules[];
extern const agd_zone_name_t agd_zone_names[];
extern const int agd_zone_names_n;

int         agd_tz_posix(const char *id, const char *rule);     /* -1: not a rule */
int         agd_tz_named(const char *tzid);                     /* the table's, or an offset in the name; -1 none */
int         agd_tz_observed(const char *id, const agd_obs_t *o, int n, const char *raw);
int         agd_tz_find(const char *id);                        /* the last one known by that name */
const char *agd_tz_id(int zone);
const char *agd_tz_raw(int zone);                               /* its VTIMEZONE as it came, or NULL */
const char *agd_tz_rule(int zone);                              /* its POSIX rule, or NULL */
int32_t     agd_tz_offset(int zone, int64_t utc);
int64_t     agd_tz_to_utc(int zone, int64_t wall);              /* RFC 5545's reading of gaps and repeated hours */
int64_t     agd_tz_to_wall(int zone, int64_t utc);
bool        agd_tz_set_local(const char *posix);                /* the board's; true when it changed */
int         agd_tz_local(void);
void        agd_tz_vtimezone(agd_buf_t *b, int zone);           /* writes its VTIMEZONE */
void        agd_tz_free_all(void);
void        agd_tz_set_lock(void (*lock)(void), void (*unlock)(void));

int64_t agd_dt_utc(const agd_dt_t *t);          /* a date and a floating time, in the board's zone */
int64_t agd_dt_utc_at(const agd_dt_t *t, int64_t wall);         /* the same for another wall time of it */
bool    agd_dt_same(const agd_dt_t *a, const agd_dt_t *b);
static inline int64_t agd_local(int64_t utc) { return agd_tz_to_wall(agd_tz_local(), utc); }
static inline int64_t agd_local_utc(int64_t wall) { return agd_tz_to_utc(agd_tz_local(), wall); }

/* ---- repetitions (agd_rule.c) ----------------------------------------------------------------------- */

enum { AGD_F_NONE = 0, AGD_F_SEC, AGD_F_MIN, AGD_F_HOUR, AGD_F_DAY, AGD_F_WEEK, AGD_F_MONTH, AGD_F_YEAR };

typedef struct { int8_t ord; uint8_t wd; } agd_byday_t;         /* wd 0 Monday */

#define AGD_BYDAY_MAX   28
#define AGD_BYYDAY_MAX  24
#define AGD_BYPOS_MAX   16

typedef struct agd_rule {
    uint8_t     freq;
    uint8_t     wkst;                   /* 0 Monday */
    uint16_t    interval;               /* 1.. */
    int32_t     count;                  /* 0 none */
    agd_dt_t    until;                  /* kind AGD_T_NONE: none */
    uint8_t     bysec[8], bymin[8];     /* bitmaps */
    uint32_t    byhour;
    uint16_t    bymonth;                /* bit 1 January */
    uint32_t    bymday, bymday_neg;     /* bit d; bit -d */
    uint8_t     nbyday, nbyyday, nbyweek, nbypos;
    agd_byday_t byday[AGD_BYDAY_MAX];
    int16_t     byyday[AGD_BYYDAY_MAX];
    int8_t      byweek[AGD_BYYDAY_MAX];
    int16_t     bypos[AGD_BYPOS_MAX];
} agd_rule_t;

bool agd_rule_parse(agd_rule_t *r, const char *s);      /* "FREQ=WEEKLY;BYDAY=MO,WE" */
void agd_rule_print(const agd_rule_t *r, agd_buf_t *b);
bool agd_dt_parse(agd_dt_t *t, const char *s);          /* "20261222T090000Z": DATE, FLOAT or UTC */
void agd_dt_print(const agd_dt_t *t, char *out, size_t n);

/* The wall times of a rule, in order, DTSTART always the first (RFC 5545,
 * 3.8.5.3). Seek, for a rule without COUNT, jumps near a wall time: what
 * comes next may still be somewhat before it. */
typedef struct {
    agd_rule_t r;                       /* with what DTSTART fills in */
    agd_dt_t   start;
    int32_t    py, pm;
    int64_t    pt;                      /* the period's start: a day, or an instant */
    int64_t    until_utc;
    int32_t    d0;
    int16_t    days[372];
    int        nd;
    uint8_t    h[24], m[60], s[60];
    int        nh, nm, ns;
    int32_t    set[AGD_BYPOS_MAX];
    int        nset;
    int32_t    i, total;
    int64_t    last;
    int32_t    count;
    bool       first, end;
} agd_iter_t;

void agd_iter_init(agd_iter_t *it, const agd_rule_t *r, const agd_dt_t *start);
void agd_iter_seek(agd_iter_t *it, int64_t wall);
bool agd_iter_next(agd_iter_t *it, int64_t *wall);
bool agd_rule_has(const agd_rule_t *r, const agd_dt_t *start, int64_t wall);
/* The first time of the rule at or after a start: what a start that the
 * rule itself does not give moves to. */
int64_t agd_rule_align(const agd_rule_t *r, const agd_dt_t *start);

/* ---- the model (agd_model.c) ------------------------------------------------------------------------ */

enum { AGD_EVENT = 0, AGD_TODO };

enum {
    AGD_FL_CANCELLED = 1 << 0,
    AGD_FL_BDAY      = 1 << 1,          /* a birthday: the age is the year less DTSTART's */
    AGD_FL_NOYEAR    = 1 << 2,          /* ...whose year nobody knows */
    AGD_FL_DONE      = 1 << 3,          /* a task: COMPLETED */
    AGD_FL_FREE      = 1 << 4,          /* TRANSP:TRANSPARENT */
};

typedef struct {
    int32_t off;                        /* seconds from the start (negative: before) */
    uint8_t from_end;
    uint8_t is_abs;
    int64_t at;                         /* utc, when is_abs */
} agd_alarm_t;

#define AGD_ALARMS_MAX 6

/* An event or a task, one block of memory: agd_ev_dup() packs it. */
typedef struct agd_ev {
    uint8_t      type;
    uint8_t      prio;                  /* 0 none, 1 high .. 9 low */
    uint8_t      pct;
    uint8_t      nal;
    uint16_t     flags;
    uint16_t     nex, nrd;
    uint32_t     color;                 /* 0: the calendar's */
    agd_dt_t     start;                 /* a task: DTSTART if any, else DUE */
    agd_dt_t     end;                   /* a task: its DUE when it is not the start; an event: NONE */
    int64_t      dur;                   /* exact seconds... */
    int32_t      ddays;                 /* ...and nominal days before them */
    agd_dt_t     rid;                   /* RECURRENCE-ID; kind NONE: not an exception */
    int64_t      done_at, created, modified;            /* utc, 0 none */
    int32_t      seq;
    const char  *uid, *title, *place, *notes, *url;     /* never NULL */
    const char  *extra;                 /* what we do not read, line by line, to write it back */
    agd_rule_t  *rule;
    agd_dt_t    *ex, *rd;
    agd_alarm_t *al;
    /* worked out by agd_cal_link() */
    int64_t      lo, hi;                /* utc: nothing of it happens outside */
    uint32_t     uh;                    /* hash of the uid */
    struct agd_ev *ovr;                 /* its exceptions, and each one's next */
} agd_ev_t;

enum { AGD_CAL_EVENTS = 0, AGD_CAL_TASKS, AGD_CAL_BDAYS };

typedef struct {
    char      file[40];                 /* "personal.ics", in the app's folder */
    char      name[64];
    uint32_t  color;
    uint8_t   kind;                     /* AGD_CAL_* */
    bool      visible;
    bool      quiet;                    /* its reminders do not ring */
    int32_t   def_alarm;                /* minutes before for an event with no reminder of its own; -1 none */
    agd_ev_t **ev;
    int       n, cap;
    uint32_t  ver;
    bool      loaded;
    /* a subscription (agd_store.c) */
    bool      sub;
    char      host[72];                 /* all that is shown of its address */
    int32_t   every_min;
    int64_t   last_ok, last_try;
    int       err;                      /* AGD_SUB_*, 0 fine */
    int       err_code;
    uint32_t  hash;                     /* of the file it holds */
} agd_cal_t;

#define AGD_CAL_MAX 32

agd_ev_t *agd_ev_dup(const agd_ev_t *e);
agd_ev_t *agd_ev_new(int type);         /* an empty one to fill in, not packed: free it with agd_free */
int64_t   agd_ev_end(const agd_ev_t *e, int64_t wall, int64_t utc);     /* of the instance that starts there */
bool      agd_ev_allday(const agd_ev_t *e);
void      agd_ev_uid(char *out, size_t n);              /* a new one */

bool      agd_cal_add(agd_cal_t *c, agd_ev_t *e);       /* takes a packed one */
void      agd_cal_del(agd_cal_t *c, agd_ev_t *e);       /* and frees it */
void      agd_cal_clear(agd_cal_t *c);
void      agd_cal_link(agd_cal_t *c);                   /* after any change */
agd_ev_t *agd_cal_find(const agd_cal_t *c, const char *uid);            /* the master */
agd_ev_t *agd_cal_find_rid(const agd_cal_t *c, const char *uid, int64_t rid_wall);

/* Something that happens: an event, or one of a repeated one's times. */
typedef struct {
    agd_ev_t *ev;
    int64_t   t0, t1;                   /* utc */
    int64_t   wall;                     /* its start in the event's own zone: which one it is */
    int32_t   day0, day1;               /* the board's days it touches */
    int16_t   cal;
    int16_t   age;                      /* a birthday's; -1 */
    bool      allday;
} agd_occ_t;

typedef struct {
    agd_occ_t *o;
    int        n, cap;
    int        max;                     /* 0: 4000 */
} agd_occs_t;

/* Every event that touches [from, to), in utc, added to out; sort puts
 * whole days first within a day. Tasks go by agd_tasks(). */
void agd_occ_ev(agd_occs_t *out, agd_ev_t *e, int cal, int64_t from, int64_t to);
void agd_occ_cal(agd_occs_t *out, const agd_cal_t *c, int cal, int64_t from, int64_t to);
void agd_occ_sort(agd_occs_t *out);
void agd_occ_free(agd_occs_t *out);

/* Places in a day's column for events that overlap: 'col' of 'cols' for
 * each of n spans (minutes), as every calendar draws them. */
typedef struct { int32_t a, b; int16_t col, cols; } agd_span_t;
void agd_spans(agd_span_t *s, int n);

/* Changing a repeated event. 'wall' is the instance's own time. */
enum { AGD_ONLY = 0, AGD_FOLLOWING, AGD_ALL };
bool agd_edit_del(agd_cal_t *c, agd_ev_t *master, int64_t wall, int scope);
/* 'e' is the instance as the form left it (its start is that instance's
 * new start; its rule the new rule). NULL: no memory. */
agd_ev_t *agd_edit_put(agd_cal_t *c, agd_ev_t *master, int64_t wall, int scope, const agd_ev_t *e);

/* A task done or not. A repeated one leaves a finished copy and moves to
 * its next time; true: the task itself is now done. */
bool agd_todo_done(agd_cal_t *c, agd_ev_t *e, bool done, int64_t now);
int64_t agd_todo_due(const agd_ev_t *e, bool *has_time);        /* utc; AGD_FOREVER none */

/* Birthdays: a yearly event whose 29 February has a day every year. */
enum { AGD_FEB28 = 0, AGD_MAR1 };
bool agd_bday_make(agd_ev_t *e, agd_rule_t *r, int y, int m, int d, int feb29); /* y 0: unknown */
void agd_bday_date(const agd_ev_t *e, int *y, int *m, int *d);
bool agd_bday_next(const agd_ev_t *e, int32_t from_day, int32_t *day, int *age);

/* ---- iCalendar (agd_ics.c) ------------------------------------------------------------------------- */

typedef struct {
    bool     subscribed;                /* read only: what we do not read is dropped */
    int64_t  since;                     /* utc: what ended before it is dropped; 0 keeps all */
    int      max;                       /* events; 0: 20000 */
    /* out */
    bool     is_ics;
    bool     whole;                     /* it got to END:VCALENDAR */
    int      events, todos, dropped, bad;
    char     name[64];                  /* X-WR-CALNAME */
    uint32_t color;
    int      kind;                      /* AGD_CAL_*, -1 not said */
} agd_read_t;

typedef int (*agd_read_fn)(void *ctx, char *buf, int n);        /* bytes, 0 the end, < 0 an error */

bool agd_ics_read(agd_cal_t *c, agd_read_t *o, agd_read_fn rd, void *ctx);
bool agd_ics_read_mem(agd_cal_t *c, agd_read_t *o, const char *s, size_t n);
void agd_ics_write(const agd_cal_t *c, agd_buf_t *b);           /* the whole calendar */
/* Adds what 'from' has to 'to' (its events change hands): the same uid is
 * updated when the new one is not older. types: a mask of 1 << AGD_EVENT... */
void agd_cal_merge(agd_cal_t *to, agd_cal_t *from, int types, int *added, int *updated, int *same);
bool agd_dur_parse(const char *s, int32_t *days, int64_t *secs);

/* ---- vCard (agd_vcf.c) ------------------------------------------------------------------------------ */

typedef struct { char name[120]; int y, m, d; } agd_vcf_t;      /* y 0: unknown */
/* Calls cb for each contact that has a birthday; returns how many cards. */
int agd_vcf_read(agd_read_fn rd, void *ctx, void (*cb)(const agd_vcf_t *v, void *ud), void *ud);
bool agd_vcf_date(const char *s, int *y, int *m, int *d);
