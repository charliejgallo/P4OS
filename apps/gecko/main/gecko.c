/*
 * GECKO - an endless runner: the app (P4OS)
 *
 * gk_world.c   the causeway ahead: runs, corners, gaps, what stands on them
 * gk_game.c    the gecko, the camera, the score; the bot
 * gk_render.c  the frame, in bands
 * gk_tex.c     the worlds from the pack
 * gk_art.c     the gecko from the pack
 * gk_hud.c     the HUD inside the frame
 * gk_snd.c     the cues and the music, synthesised
 * gecko.c      this: the worker, putting frames on the screen, touch, the
 *              gamepad and the keyboard, the panels, the records
 *
 * The watch's game (AmoledOS) on the P4. The frame is drawn small, 360 x 640
 * upright or 640 x 360 lying down (the same pixels, so the buffers serve
 * both), by both cores: the worker (core 0) steps the game and prepares the
 * frame once, then aos_hal_worker_split() has each core draw every other
 * band of 32 rows. LVGL's timer, every 8 ms, reads the fingers, the gamepad
 * and the keyboard, tells the sound what goes on and puts the newest finished frame
 * on the panel: the PPA scales it twice into the panel's free buffer,
 * which is then flipped to (Planeo's way), while the worker already draws
 * the next. Only the gecko's world and the next one are in memory: a
 * thread of the app's reads the next from the card while the run goes on
 * (the four at once took 11.8 MB of the board's PSRAM and it ran out).
 * The panels are LVGL over the last frame shown in a canvas;
 * where there is no panel to flip (the simulator) the run goes through the
 * canvas too.
 *
 * Every word on screen goes through _(): the panels directly, the words in
 * the frame rendered from _() into masks when the app opens.
 */
#include "gk_art.h"
#include "gk_game.h"
#include "gk_gfx.h"
#include "gk_hud.h"
#include "gk_pak.h"
#include "gk_render.h"
#include "gk_snd.h"
#include "gk_tex.h"
#include "gk_world.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_pad.h"
#include "aos_pad_menu.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK_MS         8
#define NF              2               /* the PPA copies a frame at once: two do */
#define WORKER_STACK    (12 * 1024)
#define FRAME_MIN_US    15000           /* at most ~66 frames a second       */
#define PERF_MS         5000
#define ACCENT          0x6AD04A
#define SWIPE_PX        44              /* on the screen                     */
#define WORLD_M         750.0f          /* a world every 750 m (gk_world.c)  */
#define TOP_N           5
#define PAK_NAME        "gecko_p4.pak"

#define KEY_BEST    "gk_best"
#define KEY_COINS   "gk_coins"
#define KEY_SFX     "gk_sfx"
#define KEY_MUSIC   "gk_music"
#define KEY_SKIN    "gk_skin"
#define KEY_START   "gk_start"
#define KEY_FAR     "gk_far"

enum { F_FREE = 0, F_BUSY, F_READY, F_SHOWN };
enum { ST_BOOT = 0, ST_MENU, ST_SETTINGS, ST_RECORDS, ST_RUN, ST_RESULT, ST_NOPAK };
enum { JOB_NONE = 0, JOB_BOOT, JOB_NEW, JOB_SCENE };
enum { LD_IDLE = 0, LD_BUSY, LD_DONE, LD_FAIL };
enum { ERR_NONE = 0, ERR_PAK, ERR_MEM };

typedef struct {
    int32_t dist, coins, world;
} rec_t;

typedef struct app {
    aos_app_t  *self;
    lv_obj_t   *root, *canvas, *touch;
    int         SW, SH;                 /* the screen                             */
    bool        land;

    /* frames */
    uint16_t   *fr[NF];
    volatile int fst[NF];
    uint32_t    fseq[NF];
    uint32_t    seq;
    int         shown;
    uint16_t   *cv;                     /* the canvas, screen-sized               */
    uint8_t    *mask[2];
    int         ppa;                    /* -1 unknown, 0 canvas, 1 flipped        */
    uint16_t   *band_fb;                /* the frame the bands go into            */
    bool        band_hud;

    /* the worker */
    volatile int  job;
    volatile bool job_done;
    volatile bool running;
    volatile bool paused;
    volatile bool scene_ready;
    volatile int  view_req;             /* 1 upright, 2 lying down, 0 none        */
    bool        worker_ok;
    uint32_t    w_last_us;
    uint32_t    seed;
    float       start_dist;
    volatile bool pak_ok;
    volatile int  boot_err;             /* ERR_*: why the game cannot start      */
    volatile bool mem_fail;             /* a path or a world found no memory     */
    volatile int  boot_pct;

    /* the next world, read by a thread of the app's (loader_fn) */
    gk_theme_t  pend;
    volatile int  ld_theme, ld_state;
    volatile bool ld_thread;
    uint32_t    ld_retry_ms;

    gk_theme_t  th[TH_N];
    gk_art_t    art;
    gk_coins_t  coin_art;
    gk_world_t  *world;
    gk_game_t   game;
    gk_render_t *ren;
    gk_hud_t    hud;
    gk_hud_state_t hs;

    /* worker -> UI */
    volatile uint32_t ev_acc;
    volatile bool over;

    /* UI -> worker: inputs */
    volatile int  in_ring[16];
    volatile uint32_t in_w;
    uint32_t    in_r;

    /* the fingers */
    lv_point_t  p0;
    bool        pressed, swiped;
    uint32_t    last_swipe_ms;
    bool        autoplay;

    /* the gamepad */
    aos_pad_t      pad;
    aos_pad_menu_t pad_menu;

    /* measures */
    uint32_t    perf_t0, perf_frames, perf_presents;
    uint32_t    perf_frame_us, perf_present_us;
    uint32_t    perf_cyc[GK_PROF_N];
    uint32_t    run_t0, run_frames;

    /* preferences */
    int32_t     best, coins, far;
    bool        sfx, music;
    int         skin, start_world;
    rec_t       top[TOP_N];

    /* LVGL */
    lv_obj_t   *p_boot, *boot_bar, *boot_msg;
    lv_obj_t   *p_menu, *m_best, *m_coins, *b_play, *b_world, *b_records, *b_settings;
    lv_obj_t   *p_settings, *c_skin, *c_sfx, *c_music, *s_back;
    lv_obj_t   *p_records, *r_list, *rc_back;
    lv_obj_t   *p_pause, *pz_resume, *pz_sfx, *pz_quit;
    lv_obj_t   *p_result, *r_title, *r_body, *r_rec, *r_again, *r_menu;

    int         state;
    uint32_t    st_ms;
    bool        want_exit, closing;
    uint32_t    prev_ms;
    lv_timer_t *timer;
    bool        fell;
    int         last_world;
} app_t;

static app_t *s_app;                    /* for the keyboard's handler            */

static const char *const WORLD_NAME[TH_N] = { N_("La selva"), N_("El templo"), N_("El desierto"), N_("El glaciar") };
static const char *const WORLD_LOG[TH_N] = { "jungle", "temple", "desert", "glacier" };

/* the camera for each orientation (gk_gfx.h): upright the gecko runs at
 * 65 % of the height with the horizon a third of the way down; lying down
 * the camera stands a little higher and further back so the wider frame
 * still shows the causeway ahead and the gecko at 79 % */
static const gk_view_t VIEW_UP   = { 360, 640, 230, 300.0f, 180.0f, 2.5f, 4.0f };
static const gk_view_t VIEW_LAND = { 640, 360, 100, 330.0f, 320.0f, 2.6f, 4.6f };

/* --------------------------------------------------------------------------
 * Preferences and records
 * -------------------------------------------------------------------------- */

static int32_t pref_i(const char *k, int32_t def)
{
    int32_t v;
    return aos_hal_pref_get_i32(k, &v) ? v : def;
}

static void prefs_load(app_t *a)
{
    a->best = pref_i(KEY_BEST, 0);
    a->coins = pref_i(KEY_COINS, 0);
    a->far = pref_i(KEY_FAR, 0);
    a->sfx = pref_i(KEY_SFX, 1) != 0;
    a->music = pref_i(KEY_MUSIC, 1) != 0;
    a->skin = (int)pref_i(KEY_SKIN, 0);
    a->start_world = (int)pref_i(KEY_START, 0);
    if (a->start_world < 0 || a->start_world >= TH_N) a->start_world = 0;
    for (int i = 0; i < TOP_N; i++) {
        char k[16];
        snprintf(k, sizeof k, "gk_td%d", i);
        a->top[i].dist = pref_i(k, 0);
        snprintf(k, sizeof k, "gk_tc%d", i);
        a->top[i].coins = pref_i(k, 0);
        snprintf(k, sizeof k, "gk_tw%d", i);
        a->top[i].world = pref_i(k, 0);
    }
}

static void prefs_save(app_t *a)
{
    aos_hal_pref_set_i32(KEY_BEST, a->best);
    aos_hal_pref_set_i32(KEY_COINS, a->coins);
    aos_hal_pref_set_i32(KEY_FAR, a->far);
    aos_hal_pref_set_i32(KEY_SFX, a->sfx ? 1 : 0);
    aos_hal_pref_set_i32(KEY_MUSIC, a->music ? 1 : 0);
    aos_hal_pref_set_i32(KEY_SKIN, a->skin);
    aos_hal_pref_set_i32(KEY_START, a->start_world);
    for (int i = 0; i < TOP_N; i++) {
        char k[16];
        snprintf(k, sizeof k, "gk_td%d", i);
        aos_hal_pref_set_i32(k, a->top[i].dist);
        snprintf(k, sizeof k, "gk_tc%d", i);
        aos_hal_pref_set_i32(k, a->top[i].coins);
        snprintf(k, sizeof k, "gk_tw%d", i);
        aos_hal_pref_set_i32(k, a->top[i].world);
    }
}

/* a run into the table; its place (0..TOP_N-1), or -1 */
static int top_add(app_t *a, int dist, int coins, int world)
{
    if (dist <= 0) return -1;
    int at = TOP_N;
    for (int i = 0; i < TOP_N; i++)
        if (dist > a->top[i].dist) {
            at = i;
            break;
        }
    if (at >= TOP_N) return -1;
    for (int i = TOP_N - 1; i > at; i--) a->top[i] = a->top[i - 1];
    a->top[at].dist = dist;
    a->top[at].coins = coins;
    a->top[at].world = world;
    return at;
}

/* the worlds a run can start in: the first, and each one reached before */
static int worlds_open(const app_t *a)
{
    int n = 1 + (int)((float)a->far / WORLD_M);
    return n > TH_N ? TH_N : n;
}

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */

static uint32_t now_us(void)
{
    return (uint32_t)aos_hal_uptime_us();
}

static void band_part(void *arg, int part)
{
    app_t *a = (app_t *)arg;
    uint8_t *mask = a->mask[part & 1];
    for (int y0 = part * GK_BAND; y0 < GK_H; y0 += 2 * GK_BAND) {
        int y1 = y0 + GK_BAND > GK_H ? GK_H : y0 + GK_BAND;
        gk_img_t im;
        gk_img_init(&im, a->band_fb, GK_W, GK_H);
        gk_img_clip(&im, 0, y0, GK_W, y1);
        gk_render_band(a->ren, &im, mask, y0, y1, part);
        uint32_t k1 = gk_cycles();
        if (a->band_hud) gk_hud_draw(&a->hud, &im, &a->hs);
        gk_render_cycles(a->ren, part)[GK_PROF_HUD] += gk_cycles() - k1;
    }
}

static void render_into(app_t *a, uint16_t *fb, bool hud)
{
    gk_render_prepare(a->ren, &a->game);
    gk_hud_prepare(&a->hs, &a->game);
    gk_art_prepare(&a->art, &a->game, GK_F / GK_CAM_BACK);
    a->band_fb = fb;
    a->band_hud = hud;
    if (!aos_hal_worker_split(band_part, a)) {
        band_part(a, 0);
        band_part(a, 1);
    }
}

static bool new_run(app_t *a)
{
    a->seed = a->seed * 1664525u + 1013904223u;
    a->start_dist = (float)a->start_world * WORLD_M;
    if (!gk_world_init(a->world, a->seed | 1u, a->start_dist)) return false;
    gk_game_init(&a->game, a->world, a->seed, (float)a->best + a->start_dist);
    memset(&a->hs, 0, sizeof a->hs);
    a->hs.banner = -1;
    a->game.bot = a->autoplay;
    return true;
}

static void apply_view(app_t *a)
{
    int v = a->view_req;
    if (!v) return;
    a->view_req = 0;
    gk_render_view(a->ren, v == 2 ? &VIEW_LAND : &VIEW_UP);
    /* the camera keeps its place behind the gecko at the new distance */
    if (a->game.w) {
        a->game.cam_set = false;
        gk_game_step(&a->game, 0.0f);
    }
}

/* --------------------------------------------------------------------------
 * The worlds in memory: the gecko's and the next
 * -------------------------------------------------------------------------- */

static void log_psram(const char *what, int t)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("gecko", "world %s %s | psram %u B free, internal %u", WORLD_LOG[t % TH_N], what, (unsigned)hp,
                (unsigned)hi);
}

static bool world_wanted(int cur, int t)
{
    return t == cur || t == (cur + 1) % TH_N;
}

/* some run still laid in that world (one behind the gecko, a branch) */
static bool world_in_use(const app_t *a, int t)
{
    for (int i = 0; i < GK_RUNS; i++) {
        const gk_run_t *r = &a->world->run[i];
        if (r->used && r->theme == t) return true;
    }
    return false;
}

static void loader_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    bool ok = gk_tex_load(&a->pend, a->ld_theme);
    __atomic_store_n(&a->ld_state, ok ? LD_DONE : LD_FAIL, __ATOMIC_RELEASE);
    __atomic_store_n(&a->ld_thread, false, __ATOMIC_RELEASE);
}

/* From the worker, between frames (the bands read the worlds only there):
 * takes what the loader made, lets go of the worlds that are not wanted
 * and no longer under the gecko's feet, and starts reading the next. With
 * sync (the jobs, nothing running) whatever is missing is read here and
 * now. false: the gecko's own world is not in memory. */
static bool worlds_tick(app_t *a, int cur, bool sync)
{
    cur = ((cur % TH_N) + TH_N) % TH_N;
    if (sync) {
        for (int guard = 0; guard < 3000 && __atomic_load_n(&a->ld_thread, __ATOMIC_ACQUIRE); guard++)
            aos_hal_worker_sleep(5);
        if (__atomic_load_n(&a->ld_thread, __ATOMIC_ACQUIRE)) return a->th[cur].ok;
    }
    int st = __atomic_load_n(&a->ld_state, __ATOMIC_ACQUIRE);
    if (st == LD_DONE) {
        int t = a->ld_theme;
        if (!a->th[t].ok && world_wanted(cur, t)) {
            a->th[t] = a->pend;
            log_psram("read", t);
        } else {
            gk_tex_free(&a->pend);
        }
        memset(&a->pend, 0, sizeof a->pend);
        __atomic_store_n(&a->ld_state, LD_IDLE, __ATOMIC_RELEASE);
    } else if (st == LD_FAIL) {
        log_psram("NOT read (no memory?), again in 3 s", a->ld_theme);
        a->ld_retry_ms = aos_hal_uptime_ms() + 3000;
        __atomic_store_n(&a->ld_state, LD_IDLE, __ATOMIC_RELEASE);
    }
    int stale = 0;              /* worlds kept only because runs are still in them */
    for (int t = 0; t < TH_N; t++) {
        if (!a->th[t].ok || world_wanted(cur, t)) continue;
        if (world_in_use(a, t)) {
            stale++;
            continue;
        }
        gk_tex_free(&a->th[t]);
        log_psram("let go", t);
    }
    const int want[2] = { cur, (cur + 1) % TH_N };
    if (sync) {
        for (int k = 0; k < 2; k++) {
            int t = want[k];
            if (a->th[t].ok) continue;
            if (gk_tex_load(&a->th[t], t)) log_psram("read", t);
            else log_psram("NOT read (no memory?)", t);
        }
        return a->th[cur].ok;
    }
    /* never three worlds at once: the next is read once the last is let go */
    if (!stale && __atomic_load_n(&a->ld_state, __ATOMIC_ACQUIRE) == LD_IDLE && !__atomic_load_n(&a->ld_thread, __ATOMIC_ACQUIRE) &&
        (int32_t)(aos_hal_uptime_ms() - a->ld_retry_ms) >= 0) {
        for (int k = 0; k < 2; k++) {
            int t = want[k];
            if (a->th[t].ok) continue;
            a->ld_theme = t;
            memset(&a->pend, 0, sizeof a->pend);
            __atomic_store_n(&a->ld_state, LD_BUSY, __ATOMIC_RELEASE);
            __atomic_store_n(&a->ld_thread, true, __ATOMIC_RELEASE);
            /* below the worker (3): it reads the card while the cores wait */
            if (!aos_hal_thread_start("gecko_ld", loader_fn, a, 8192, 2)) {
                __atomic_store_n(&a->ld_thread, false, __ATOMIC_RELEASE);
                __atomic_store_n(&a->ld_state, LD_IDLE, __ATOMIC_RELEASE);
                a->ld_retry_ms = aos_hal_uptime_ms() + 3000;
            }
            break;
        }
    }
    return a->th[cur].ok;
}

/* the loader has to be back before the app's code goes (destroy) */
static void loader_wait(app_t *a)
{
    for (int guard = 0; guard < 1000 && __atomic_load_n(&a->ld_thread, __ATOMIC_ACQUIRE); guard++) aos_hal_sleep_ms(10);
    if (__atomic_load_n(&a->ld_state, __ATOMIC_ACQUIRE) == LD_DONE) gk_tex_free(&a->pend);
}

static void boot_job(app_t *a)
{
    uint32_t t0 = aos_hal_uptime_ms();
    char path[160];
    snprintf(path, sizeof path, "%s/%s", aos_hal_path_apps(), PAK_NAME);
    a->boot_pct = 5;
    if (!gk_pak_open(path)) {
        FILE *f = fopen(path, "rb");
        if (f) fclose(f);
        aos_hal_log("gecko", "pack %s %s", path, f ? "there, but no memory for its table" : "MISSING");
        a->boot_err = f ? ERR_MEM : ERR_PAK;
        return;
    }
    if (gk_art_load(&a->art)) {
        gk_art_skin(&a->art, a->skin);
        gk_render_gecko(a->ren, gk_art_draw_gecko, &a->art);
    } else {
        aos_hal_log("gecko", "the gecko: not in the pack, or no memory");
        a->boot_err = ERR_MEM;
        return;
    }
    a->boot_pct = 40;
    if (gk_coins_load(&a->coin_art)) gk_render_coins(a->ren, &a->coin_art);
    gk_render_themes(a->ren, a->th);
    a->boot_pct = 50;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("gecko", "the gecko and the coins read in %u ms | internal %u, psram %u B free",
                (unsigned)(aos_hal_uptime_ms() - t0), (unsigned)hi, (unsigned)hp);
    a->pak_ok = true;
}

static void run_job(app_t *a, int j)
{
    if (j == JOB_BOOT) {
        boot_job(a);
        if (!a->pak_ok) return;
    }
    a->mem_fail = false;
    if (j != JOB_SCENE && !new_run(a)) {
        aos_hal_log("gecko", "no memory for the path");
        a->mem_fail = true;
        return;
    }
    if (!a->game.w || !worlds_tick(a, a->game.theme, true)) {
        a->mem_fail = true;
        return;
    }
    a->boot_pct = 100;
    gk_game_step(&a->game, 0.0f);
    /* a still frame for the menu, in slot 0 */
    for (int guard = 0; guard < 200 && __atomic_load_n(&a->fst[0], __ATOMIC_ACQUIRE) == F_SHOWN && a->ppa == 0; guard++)
        aos_hal_worker_sleep(5);
    __atomic_store_n(&a->fst[0], F_BUSY, __ATOMIC_RELEASE);
    render_into(a, a->fr[0], false);
    __atomic_store_n(&a->fst[0], F_FREE, __ATOMIC_RELEASE);
    a->scene_ready = true;
}

static int free_slot(app_t *a)
{
    for (int i = 0; i < NF; i++)
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_FREE) return i;
    return -1;
}

static void run_frame(app_t *a)
{
    uint32_t now = now_us();
    int i = free_slot(a);
    if (i < 0 || (a->w_last_us && now - a->w_last_us < FRAME_MIN_US)) {
        aos_hal_worker_sleep(1);
        return;
    }
    __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
    float dt = a->w_last_us ? (float)(now - a->w_last_us) / 1e6f : 1.0f / 30.0f;
    if (dt > 0.1f) dt = 0.1f;
    a->w_last_us = now;
    uint32_t ks = gk_cycles();
    gk_game_t *g = &a->game;
    while (a->in_r != a->in_w) {
        gk_game_input(g, a->in_ring[a->in_r & 15]);
        a->in_r++;
    }
    if (g->bot) gk_game_bot(g);
    gk_game_step(g, dt);
    worlds_tick(a, g->theme, false);
    uint32_t ev = g->events;
    g->events = 0;
    gk_hud_events(&a->hs, g, ev, dt);
    gk_render_cycles(a->ren, 0)[GK_PROF_STEP] += gk_cycles() - ks;
    __atomic_fetch_or(&a->ev_acc, ev, __ATOMIC_RELAXED);
    if (ev & EV_OVER) a->over = true;
    render_into(a, a->fr[i], true);
    a->perf_frame_us += now_us() - now;
    a->perf_frames++;
    a->run_frames++;
    for (int p = 0; p < 2; p++) {
        uint32_t *c = gk_render_cycles(a->ren, p);
        for (int k = 0; k < GK_PROF_N; k++) {
            if (p == 0) a->perf_cyc[k] += c[k];
            c[k] = 0;
        }
    }
    a->fseq[i] = ++a->seq;
    __atomic_store_n(&a->fst[i], F_READY, __ATOMIC_RELEASE);
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    while (!aos_hal_worker_should_stop()) {
        if (a->view_req && (!a->running || a->paused)) apply_view(a);
        if (a->job) {
            run_job(a, a->job);
            a->job = JOB_NONE;
            a->job_done = true;
            continue;
        }
        if (a->running && !a->paused && !a->over) {
            if (a->view_req) apply_view(a);
            run_frame(a);
            continue;
        }
        a->w_last_us = 0;
        aos_hal_worker_sleep(10);
    }
}

static void job(app_t *a, int j)
{
    if (j == JOB_NEW) a->scene_ready = false;
    a->job_done = false;
    a->job = j;
}

/* --------------------------------------------------------------------------
 * Frames on the screen (LVGL's thread)
 * -------------------------------------------------------------------------- */

/* the frame (panel order, big-endian) scaled into the canvas (LVGL's order):
 * byte by byte, as the watch did */
static void canvas_show(app_t *a, int i)
{
    if (i < 0 || !a->cv) return;
    const int W = GK_W, H = GK_H;
    const uint8_t *src = (const uint8_t *)a->fr[i];
    if (W * 2 == a->SW && H * 2 == a->SH) {
        /* twice: each pixel and the halves towards its neighbours, as the
         * PPA's bilinear scaling softens it on the board */
        for (int y = 0; y < H; y++) {
            const uint8_t *r0 = src + (size_t)y * W * 2, *r1 = src + (size_t)(y + 1 < H ? y + 1 : y) * W * 2;
            uint16_t *d0 = a->cv + (size_t)(2 * y) * a->SW, *d1 = d0 + a->SW;
            for (int x = 0; x < W; x++) {
                int xn = x + 1 < W ? x + 1 : x;
                uint32_t p00 = ((uint32_t)r0[x * 2] << 8) | r0[x * 2 + 1], p01 = ((uint32_t)r0[xn * 2] << 8) | r0[xn * 2 + 1];
                uint32_t p10 = ((uint32_t)r1[x * 2] << 8) | r1[x * 2 + 1], p11 = ((uint32_t)r1[xn * 2] << 8) | r1[xn * 2 + 1];
                /* the 565 halves: spread, add, shift */
                uint32_t s00 = (p00 | (p00 << 16)) & 0x07E0F81FU, s01 = (p01 | (p01 << 16)) & 0x07E0F81FU;
                uint32_t s10 = (p10 | (p10 << 16)) & 0x07E0F81FU, s11 = (p11 | (p11 << 16)) & 0x07E0F81FU;
                uint32_t h = ((s00 + s01) >> 1) & 0x07E0F81FU, v = ((s00 + s10) >> 1) & 0x07E0F81FU;
                uint32_t c = ((s00 + s01 + s10 + s11) >> 2) & 0x07E0F81FU;
                d0[2 * x] = (uint16_t)p00;
                d0[2 * x + 1] = (uint16_t)(h | (h >> 16));
                d1[2 * x] = (uint16_t)(v | (v >> 16));
                d1[2 * x + 1] = (uint16_t)(c | (c >> 16));
            }
        }
        lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(a->canvas);
        return;
    }
    uint32_t sx = ((uint32_t)W << 16) / (uint32_t)a->SW, sy = ((uint32_t)H << 16) / (uint32_t)a->SH;
    for (int y = 0; y < a->SH; y++) {
        const uint8_t *row = src + (size_t)((y * sy) >> 16) * W * 2;
        uint8_t *d = (uint8_t *)(a->cv + (size_t)y * a->SW);
        uint32_t acc = 0;
        for (int x = 0; x < a->SW; x++, acc += sx) {
            const uint8_t *p = row + (acc >> 16) * 2;
            d[x * 2] = p[1];
            d[x * 2 + 1] = p[0];
        }
    }
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(a->canvas);
}

static bool ppa_show(app_t *a, int i)
{
    uint16_t *back = aos_hal_display_back();
    if (!back) return false;
    if (!aos_hal_display_blit_into_fit(back, 0, 0, a->SW, a->SH, a->fr[i], GK_W, GK_H, GK_W, true)) return false;
    return aos_hal_display_flip(back);
}

static void present(app_t *a)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < NF; i++) {
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_READY && (best < 0 || a->fseq[i] > bs)) {
            best = i;
            bs = a->fseq[i];
        }
    }
    if (best < 0) return;
    for (int i = 0; i < NF; i++)
        if (i != best && __atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_READY)
            __atomic_store_n(&a->fst[i], F_FREE, __ATOMIC_RELEASE);
    uint32_t t0 = now_us();
    bool shown = false;
    if (a->ppa != 0) {
        shown = ppa_show(a, best);
        if (a->ppa < 0) {
            a->ppa = shown ? 1 : 0;
            aos_hal_log("gecko", "frames through %s", shown ? "the PPA, flipped" : "the canvas");
        }
    }
    if (shown) {
        /* the PPA copied it: the slot is free for the next at once */
        if (!lv_obj_has_flag(a->canvas, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
        if (a->shown >= 0 && a->shown != best && __atomic_load_n(&a->fst[a->shown], __ATOMIC_ACQUIRE) == F_SHOWN)
            __atomic_store_n(&a->fst[a->shown], F_FREE, __ATOMIC_RELEASE);
        __atomic_store_n(&a->fst[best], F_FREE, __ATOMIC_RELEASE);
    } else {
        canvas_show(a, best);
        if (a->shown >= 0 && a->shown != best) __atomic_store_n(&a->fst[a->shown], F_FREE, __ATOMIC_RELEASE);
        __atomic_store_n(&a->fst[best], F_SHOWN, __ATOMIC_RELEASE);
    }
    a->shown = best;
    a->perf_present_us += now_us() - t0;
    a->perf_presents++;
}

static void perf_log(app_t *a)
{
    uint32_t now = aos_hal_uptime_ms();
    if (!a->perf_t0) {
        a->perf_t0 = now;
        return;
    }
    uint32_t el = now - a->perf_t0;
    if (el < PERF_MS) return;
    unsigned n = a->perf_frames ? a->perf_frames : 1, np = a->perf_presents ? a->perf_presents : 1;
    unsigned fps10 = a->perf_presents * 10000u / el;
    char line[240];
    int k = snprintf(line, sizeof line, "%u.%u fps %dx%d, frame %u.%u ms (core 0:", fps10 / 10, fps10 % 10, GK_W, GK_H,
                     (unsigned)(a->perf_frame_us / n / 1000), (unsigned)(a->perf_frame_us / n / 100 % 10));
    static const char *const nm[GK_PROF_N] = { "step", "prep", "sky", "wall", "floor", "sprite", "hud", "copy", "wait" };
    /* gk_cycles() is the microsecond clock (gk_set_clock) */
    for (int p = 0; p < GK_PROF_N && k < (int)sizeof line - 24; p++) {
        if (p == GK_PROF_COPY || p == GK_PROF_WAIT) continue;
        k += snprintf(line + k, sizeof line - (size_t)k, " %s %u", nm[p], (unsigned)(a->perf_cyc[p] / n));
    }
    snprintf(line + k, sizeof line - (size_t)k, " us), present %u.%u ms, %s", (unsigned)(a->perf_present_us / np / 1000),
             (unsigned)(a->perf_present_us / np / 100 % 10), WORLD_LOG[a->game.theme % TH_N]);
    aos_hal_log("gecko", "%s", line);
    a->perf_t0 = now;
    a->perf_frames = a->perf_presents = 0;
    a->perf_frame_us = a->perf_present_us = 0;
    memset(a->perf_cyc, 0, sizeof a->perf_cyc);
}

/* --------------------------------------------------------------------------
 * Text in the frame: LVGL renders it once into masks, the HUD bakes them
 * -------------------------------------------------------------------------- */

static bool text_mask(gk_mask_t *m, const char *txt, const lv_font_t *font)
{
    lv_point_t sz;
    lv_text_get_size(&sz, txt, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = sz.x + 2, h = sz.y;
    memset(m, 0, sizeof(*m));
    if (w <= 2 || h <= 0) return false;
    lv_draw_buf_t *db = lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_L8, 0);
    if (!db) return false;
    lv_obj_t *c = lv_canvas_create(lv_layer_top());
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_draw_buf(c, db);
    lv_canvas_fill_bg(c, lv_color_hex(0x000000), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(c, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = lv_color_hex(0xFFFFFF);
    d.font = font;
    d.text = txt;
    lv_area_t area = { 1, 0, w - 1, h - 1 };
    lv_draw_label(&layer, &d, &area);
    lv_canvas_finish_layer(c, &layer);
    m->a = (uint8_t *)gk_malloc((size_t)w * h);
    if (m->a) {
        m->w = (int16_t)w;
        m->h = (int16_t)h;
        for (int y = 0; y < h; y++) memcpy(m->a + (size_t)y * w, db->data + (size_t)y * db->header.stride, (size_t)w);
    }
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return m->a != NULL;
}

static void bake_text(gk_sprite_t *out, const char *txt, const lv_font_t *font, uint32_t top, uint32_t bot, int ol)
{
    gk_mask_t m;
    if (text_mask(&m, txt, font)) {
        gk_hud_bake(out, &m, top, bot, ol);
        free(m.a);
    }
}

static void hud_build(app_t *a)
{
    static const char glyphs[GK_GLYPHS + 1] = "0123456789m";
    gk_hud_t *h = &a->hud;
    for (int i = 0; i < GK_GLYPHS; i++) {
        char s[2] = { glyphs[i], 0 };
        bake_text(&h->big[i], s, i == 10 ? &aos_inter_24 : &aos_inter_32, 0xFFFFFF, 0xC8F0B0, 3);
        bake_text(&h->sml[i], s, &aos_inter_24, 0xFFF0A0, 0xFFC830, 2);
    }
    bake_text(&h->word[TX_RECORD], _("¡NUEVO RÉCORD!"), &aos_inter_28, 0xFFF45A, 0xFF8A1E, 3);
    bake_text(&h->word[TX_TURN], _("¡GIRÁ!"), &aos_inter_36, 0xFFF45A, 0xFFB020, 3);
    bake_text(&h->word[TX_JUNGLE], _("La selva"), &aos_inter_28, 0xD8FFB0, 0x6AD04A, 3);
    bake_text(&h->word[TX_TEMPLE], _("El templo"), &aos_inter_28, 0xF0E0FF, 0xB090D0, 3);
    bake_text(&h->word[TX_DESERT], _("El desierto"), &aos_inter_28, 0xFFF0C0, 0xF0A050, 3);
    bake_text(&h->word[TX_GLACIER], _("El glaciar"), &aos_inter_28, 0xF0FAFF, 0x7AB8E8, 3);
    h->ok = true;
}

/* --------------------------------------------------------------------------
 * Interface pieces
 * -------------------------------------------------------------------------- */

static app_t *app_of(lv_event_t *e) { return (app_t *)lv_event_get_user_data(e); }

static lv_obj_t *panel(lv_obj_t *parent, int dim)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(p, 0, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    if (dim) {
        lv_obj_set_style_bg_color(p, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(p, (lv_opa_t)dim, 0);
    }
    return p;
}

static lv_obj_t *card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, w, h);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x06140A), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_70, 0);
    lv_obj_set_style_radius(c, AOS_UI_RADIUS, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int x, int y, int w, int h, lv_event_cb_t cb, void *data,
                        bool main_btn)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(main_btn ? 0x2E7A22 : 0x102414), 0);
    lv_obj_set_style_bg_opa(b, main_btn ? LV_OPA_COVER : LV_OPA_80, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(ACCENT), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(ACCENT), 0);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, main_btn ? aos_font_title : aos_font_body, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w - 24);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(l);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return b;
}

static void btn_text(lv_obj_t *b, const char *t)
{
    if (b) lv_label_set_text(lv_obj_get_child(b, 0), t);
}

static void show_panel(app_t *a, lv_obj_t *show)
{
    lv_obj_t *const p[] = { a->p_boot, a->p_menu, a->p_settings, a->p_records, a->p_pause, a->p_result };
    for (size_t i = 0; i < sizeof p / sizeof p[0]; i++)
        if (p[i] && p[i] != show) lv_obj_add_flag(p[i], LV_OBJ_FLAG_HIDDEN);
    if (show) {
        lv_obj_remove_flag(show, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(show);
    }
    /* the pad goes through this panel's buttons */
    lv_obj_t *items[8];
    int n = 0;
    if (show == a->p_menu) {
        items[n++] = a->b_play;
        items[n++] = a->b_world;
        items[n++] = a->b_records;
        items[n++] = a->b_settings;
    } else if (show == a->p_settings) {
        items[n++] = a->c_skin;
        items[n++] = a->c_sfx;
        items[n++] = a->c_music;
        items[n++] = a->s_back;
    } else if (show == a->p_records) {
        items[n++] = a->rc_back;
    } else if (show == a->p_pause) {
        items[n++] = a->pz_resume;
        items[n++] = a->pz_sfx;
        items[n++] = a->pz_quit;
    } else if (show == a->p_result) {
        items[n++] = a->r_again;
        items[n++] = a->r_menu;
    }
    if (n) aos_pad_menu_set(&a->pad_menu, items, n, 0);
    else aos_pad_menu_clear(&a->pad_menu);
    aos_pad_reset(&a->pad, lv_tick_get());
}

/* --------------------------------------------------------------------------
 * States
 * -------------------------------------------------------------------------- */

static void menu_refresh(app_t *a)
{
    char b[96];
    snprintf(b, sizeof b, _("Récord: %d m"), (int)a->best);
    lv_label_set_text(a->m_best, b);
    snprintf(b, sizeof b, _("Monedas: %d"), (int)a->coins);
    lv_label_set_text(a->m_coins, b);
    if (a->start_world >= worlds_open(a)) a->start_world = 0;
    snprintf(b, sizeof b, _("Salida: %s"), _(WORLD_NAME[a->start_world]));
    btn_text(a->b_world, b);
    if (worlds_open(a) > 1) lv_obj_remove_flag(a->b_world, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(a->b_world, LV_OBJ_FLAG_HIDDEN);
}

static void chips_refresh(app_t *a)
{
    static const char *const skins[] = { N_("Piel: leopardo"), N_("Piel: verde"), N_("Piel: naranja"), N_("Piel: azul") };
    btn_text(a->c_skin, _(skins[a->skin & 3]));
    if (a->art.ok) lv_obj_remove_flag(a->c_skin, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(a->c_skin, LV_OBJ_FLAG_HIDDEN);
    btn_text(a->c_sfx, a->sfx ? _("Sonido: sí") : _("Sonido: no"));
    btn_text(a->pz_sfx, a->sfx ? _("Sonido: sí") : _("Sonido: no"));
    btn_text(a->c_music, a->music ? _("Música: sí") : _("Música: no"));
    gks_enable(a->sfx, a->music);
}

static void records_refresh(app_t *a)
{
    char b[512];
    int k = 0;
    b[0] = 0;
    for (int i = 0; i < TOP_N; i++) {
        if (a->top[i].dist <= 0) break;
        char row[128];
        snprintf(row, sizeof row, _("%d.  %d m  ·  %d monedas  ·  %s"), i + 1, (int)a->top[i].dist,
                 (int)a->top[i].coins, _(WORLD_NAME[a->top[i].world % TH_N]));
        k += snprintf(b + k, sizeof b - (size_t)k, "%s%s", i ? "\n\n" : "", row);
        if (k >= (int)sizeof b - 1) break;
    }
    lv_label_set_text(a->r_list, k ? b : _("Todavía no hay carreras."));
}

static void set_state(app_t *a, int st)
{
    a->state = st;
    a->st_ms = 0;
    switch (st) {
    case ST_MENU:
        a->running = false;
        a->paused = false;
        menu_refresh(a);
        show_panel(a, a->p_menu);
        if (a->scene_ready && a->job == JOB_NONE) canvas_show(a, 0);
        break;
    case ST_SETTINGS:
        chips_refresh(a);
        show_panel(a, a->p_settings);
        break;
    case ST_RECORDS:
        records_refresh(a);
        show_panel(a, a->p_records);
        break;
    case ST_RUN:
        show_panel(a, NULL);
        break;
    case ST_RESULT:
        show_panel(a, a->p_result);
        break;
    case ST_NOPAK:
        show_panel(a, a->p_boot);
        lv_obj_add_flag(a->boot_bar, LV_OBJ_FLAG_HIDDEN);
        if (a->boot_err == ERR_MEM) {
            lv_label_set_text(a->boot_msg, _("No hay memoria para el juego. Cerrá otras apps y abrilo de nuevo."));
        } else {
            char b[200];
            snprintf(b, sizeof b, _("Falta el paquete de arte %s en la carpeta apps de la tarjeta. Instalalo desde la Tienda."),
                     PAK_NAME);
            lv_label_set_text(a->boot_msg, b);
        }
        break;
    default:
        break;
    }
}

static void run_go(app_t *a)
{
    /* the path was made while the menu showed it: the gecko just starts */
    a->in_r = a->in_w = 0;
    a->over = false;
    a->fell = false;
    for (int i = 0; i < NF; i++) __atomic_store_n(&a->fst[i], F_FREE, __ATOMIC_RELEASE);
    a->shown = -1;
    a->ev_acc = 0;
    a->run_frames = 0;
    a->run_t0 = aos_hal_uptime_ms();
    a->perf_t0 = 0;
    a->last_world = a->game.theme;
    gk_game_start(&a->game);
    a->paused = false;
    a->running = true;
    gks_cue(GX_GO);
    set_state(a, ST_RUN);
}

static void pause_show(app_t *a)
{
    if (a->state != ST_RUN || a->paused) return;
    a->paused = true;
    chips_refresh(a);
    if (a->shown >= 0) canvas_show(a, a->shown);
    show_panel(a, a->p_pause);
}

static void resume(app_t *a)
{
    a->paused = false;
    show_panel(a, NULL);
}

static void log_run(app_t *a)
{
    uint32_t ms = aos_hal_uptime_ms() - a->run_t0;
    if (!a->run_frames || !ms) return;
    aos_hal_log("gecko", "run %d m, %d coins, %u frames, %u.%u fps", (int)(a->game.dist - a->start_dist), a->game.coins,
                (unsigned)a->run_frames, (unsigned)(a->run_frames * 1000u / ms), (unsigned)(a->run_frames * 10000u / ms % 10u));
}

static int run_dist(const app_t *a)
{
    return (int)(a->game.dist - a->start_dist);
}

/* the run ends: the records, the coins */
static bool run_end(app_t *a)
{
    log_run(a);
    gk_game_t *g = &a->game;
    int dist = run_dist(a);
    bool rec = dist > a->best;
    if (rec) a->best = dist;
    /* the furthest the gecko got, wherever the run began, opens the worlds */
    if ((int32_t)g->dist > a->far) a->far = (int32_t)g->dist;
    a->coins += g->coins;
    top_add(a, dist, g->coins, g->theme % TH_N);
    prefs_save(a);
    return rec;
}

static void result_show(app_t *a)
{
    a->running = false;
    bool rec = run_end(a);
    gk_game_t *g = &a->game;
    lv_label_set_text(a->r_title, a->fell ? _("¡Te caíste!") : _("¡Chocaste!"));
    char b[96];
    snprintf(b, sizeof b, _("%d m\n%d monedas"), run_dist(a), g->coins);
    lv_label_set_text(a->r_body, b);
    if (rec) lv_label_set_text(a->r_rec, _("¡Nuevo récord!"));
    else {
        snprintf(b, sizeof b, _("Récord: %d m"), (int)a->best);
        lv_label_set_text(a->r_rec, b);
    }
    if (a->shown >= 0) canvas_show(a, a->shown);
    set_state(a, ST_RESULT);
    gks_cue(GX_OVER);
    /* the next path, while the result shows */
    job(a, JOB_NEW);
}

/* --------------------------------------------------------------------------
 * Input
 * -------------------------------------------------------------------------- */

static void push_input(app_t *a, int in)
{
#ifdef AOS_SIM_BUILTIN
    if (getenv("GK_TRACE")) aos_hal_log("gecko", "input %d", in);
#endif
    a->in_ring[a->in_w & 15] = in;
    a->in_w++;
}

static int swipe_input(int dx, int dy)
{
    if (abs(dx) > abs(dy)) return dx > 0 ? IN_RIGHT : IN_LEFT;
    return dy > 0 ? IN_DOWN : IN_UP;
}

static bool in_pause_corner(const app_t *a, lv_point_t p)
{
    int r = GK_PAUSE_R * a->SW / GK_W;
    return p.x < r && p.y < r;
}

static void touch_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing || a->state != ST_RUN || a->paused) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        a->p0 = p;
        a->pressed = true;
        a->swiped = false;
        return;
    }
    if (!a->pressed) return;
    if (code == LV_EVENT_PRESSING) {
        int dx = p.x - a->p0.x, dy = p.y - a->p0.y;
        if (!a->swiped && dx * dx + dy * dy >= SWIPE_PX * SWIPE_PX) {
            push_input(a, swipe_input(dx, dy));
            a->swiped = true;
            a->last_swipe_ms = lv_tick_get();
        }
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        a->pressed = false;
        if (!a->swiped && code == LV_EVENT_RELEASED && in_pause_corner(a, a->p0)) pause_show(a);
    }
}

/* the system's own swipes: a fast one may never reach LVGL's events */
static void take_gesture(app_t *a)
{
    int gst = aos_ui_take_gesture();
    if (gst == LV_DIR_NONE) return;
    if (a->state != ST_RUN || a->paused || (uint32_t)(lv_tick_get() - a->last_swipe_ms) < 250) return;
    push_input(a, gst == LV_DIR_TOP ? IN_UP : gst == LV_DIR_BOTTOM ? IN_DOWN : gst == LV_DIR_LEFT ? IN_LEFT : IN_RIGHT);
    a->last_swipe_ms = lv_tick_get();
}

static bool back_panel(app_t *a);
static void try_run(app_t *a);

static void pad_tick(app_t *a)
{
    aos_pad_update(&a->pad, lv_tick_get());
    if (a->state == ST_RUN && !a->paused) {
        const aos_pad_t *p = &a->pad;
        if (aos_pad_pressed(p, AOS_PAD_START)) {
            pause_show(a);
            return;
        }
        if (aos_pad_pressed(p, AOS_PAD_LEFT | AOS_PAD_L)) push_input(a, IN_LEFT);
        if (aos_pad_pressed(p, AOS_PAD_RIGHT | AOS_PAD_R)) push_input(a, IN_RIGHT);
        if (aos_pad_pressed(p, AOS_PAD_UP | AOS_PAD_A)) push_input(a, IN_UP);
        if (aos_pad_pressed(p, AOS_PAD_DOWN | AOS_PAD_B)) push_input(a, IN_DOWN);
        return;
    }
    if (aos_pad_menu_step(&a->pad_menu, &a->pad)) {
        gks_cue(GX_CLICK);
        return;
    }
    if (aos_pad_pressed(&a->pad, AOS_PAD_B)) back_panel(a);
    else if (aos_pad_pressed(&a->pad, AOS_PAD_START)) {
        if (a->state == ST_MENU || a->state == ST_RESULT) {
            try_run(a);
        } else if (a->state == ST_RUN && a->paused) {
            resume(a);
        }
    }
}

/* a USB keyboard: the arrows or WASD, space to jump, P or Esc to pause */
static bool kbd_cb(uint32_t key, uint8_t mods)
{
    (void)mods;
    app_t *a = s_app;
    if (!a || a->closing) return false;
    if (a->state != ST_RUN || a->paused) {
        if (key == ' ' || key == '\r' || key == '\n') {
            if (a->state == ST_MENU || a->state == ST_RESULT) try_run(a);
            else if (a->state == ST_RUN) resume(a);
            return true;
        }
        return false;
    }
    switch (key) {
    case AOS_KEY_LEFT: case 'a': case 'A': push_input(a, IN_LEFT); return true;
    case AOS_KEY_RIGHT: case 'd': case 'D': push_input(a, IN_RIGHT); return true;
    case AOS_KEY_UP: case 'w': case 'W': case ' ': push_input(a, IN_UP); return true;
    case AOS_KEY_DOWN: case 's': case 'S': push_input(a, IN_DOWN); return true;
    case 'p': case 'P': case AOS_KEY_ESC: pause_show(a); return true;
    default: return false;
    }
}

/* --------------------------------------------------------------------------
 * Panels
 * -------------------------------------------------------------------------- */

/* the run starts if its path and worlds are ready; after a failure for
 * memory, trying again makes them again */
static void try_run(app_t *a)
{
    if (a->job != JOB_NONE) return;
    if (a->scene_ready && !a->mem_fail) {
        run_go(a);
        return;
    }
    if (a->mem_fail) job(a, JOB_NEW);
}

static void play_cb(lv_event_t *e)
{
    try_run(app_of(e));
}
static void settings_cb(lv_event_t *e) { gks_cue(GX_CLICK); set_state(app_of(e), ST_SETTINGS); }
static void records_cb(lv_event_t *e) { gks_cue(GX_CLICK); set_state(app_of(e), ST_RECORDS); }
static void back_cb(lv_event_t *e) { gks_cue(GX_CLICK); set_state(app_of(e), ST_MENU); }
static void world_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->job != JOB_NONE) return;
    a->start_world = (a->start_world + 1) % worlds_open(a);
    prefs_save(a);
    menu_refresh(a);
    gks_set(false, 0, a->start_world, true);
    gks_cue(GX_CLICK);
    job(a, JOB_NEW);            /* the menu's gecko in that world */
}
static void sfx_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->sfx = !a->sfx;
    prefs_save(a);
    chips_refresh(a);
    gks_cue(GX_CLICK);
}
static void music_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->music = !a->music;
    prefs_save(a);
    chips_refresh(a);
}
static void skin_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (!a->art.ok || a->job != JOB_NONE) return;
    a->skin = (a->skin + 1) % (a->art.nskin ? a->art.nskin : 1);
    gk_art_skin(&a->art, a->skin);
    prefs_save(a);
    chips_refresh(a);
    gks_cue(GX_CLICK);
    job(a, JOB_SCENE);          /* the menu's gecko in its new skin */
}
static void resume_cb(lv_event_t *e) { resume(app_of(e)); }
static void quit_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->running = false;
    a->paused = false;
    run_end(a);
    job(a, JOB_NEW);
    set_state(a, ST_MENU);
}
static void again_cb(lv_event_t *e)
{
    try_run(app_of(e));
}

static void del(lv_obj_t **o)
{
    if (*o) lv_obj_delete(*o);
    *o = NULL;
}

/* every panel, for the screen as it is now: upright the buttons go under
 * the gecko and the title over it; lying down they stand in a column on
 * the right and the title on the left */
static void build_panels(app_t *a)
{
    del(&a->p_boot);
    del(&a->p_menu);
    del(&a->p_settings);
    del(&a->p_records);
    del(&a->p_pause);
    del(&a->p_result);
    lv_obj_t *root = a->root;
    const int W = a->SW, H = a->SH;
    const bool land = a->land;
    const int bw = land ? 440 : W - 160, bh = 96, mh = 120;

    /* loading */
    a->p_boot = panel(root, 255);
    label(a->p_boot, "GECKO", aos_font_huge, ACCENT, 0, H / 2 - 160, W);
    a->boot_bar = lv_bar_create(a->p_boot);
    lv_obj_set_size(a->boot_bar, 400, 16);
    lv_obj_set_pos(a->boot_bar, (W - 400) / 2, H / 2 - 40);
    lv_obj_set_style_bg_color(a->boot_bar, lv_color_hex(0x203020), LV_PART_MAIN);
    lv_obj_set_style_bg_color(a->boot_bar, lv_color_hex(ACCENT), LV_PART_INDICATOR);
    lv_bar_set_range(a->boot_bar, 0, 100);
    a->boot_msg = label(a->p_boot, "", aos_font_body, 0xD0D8D0, 60, H / 2 + 10, W - 120);

    /* the menu, over the gecko waiting at the start */
    a->p_menu = panel(root, 0);
    int cx = land ? 40 : 60, cy = land ? 40 : 70, cw = land ? 560 : W - 120;
    card(a->p_menu, cx, cy, cw, 250);
    label(a->p_menu, "GECKO", aos_font_huge, 0xE8FFD0, cx, cy + 26, cw);
    a->m_best = label(a->p_menu, "", aos_font_body, 0xFFF0A0, cx, cy + 126, cw);
    a->m_coins = label(a->p_menu, "", aos_font_body, 0xFFD040, cx, cy + 170, cw);
    int bx = land ? W - bw - 50 : (W - bw) / 2, by = land ? 150 : H - 390;
    a->b_play = button(a->p_menu, _("Correr"), bx, by, bw, mh, play_cb, a, true);
    a->b_world = button(a->p_menu, "", bx, by + mh + 24, bw, bh, world_cb, a, false);
    int half = (bw - 20) / 2;
    a->b_records = button(a->p_menu, _("Récords"), bx, by + mh + bh + 48, half, bh, records_cb, a, false);
    a->b_settings = button(a->p_menu, _("Ajustes"), bx + half + 20, by + mh + bh + 48, half, bh, settings_cb, a, false);

    /* settings */
    a->p_settings = panel(root, 200);
    int sx = (W - bw) / 2, sy = land ? 60 : 260;
    label(a->p_settings, _("Ajustes"), aos_font_title, 0xFFFFFF, 0, sy - 80 + (land ? 30 : 0), W);
    if (land) sy += 40;
    a->c_skin = button(a->p_settings, "", sx, sy, bw, bh, skin_cb, a, false);
    a->c_sfx = button(a->p_settings, "", sx, sy + (bh + 20), bw, bh, sfx_cb, a, false);
    a->c_music = button(a->p_settings, "", sx, sy + 2 * (bh + 20), bw, bh, music_cb, a, false);
    a->s_back = button(a->p_settings, _("Volver"), sx + 60, sy + 3 * (bh + 20) + 20, bw - 120, bh, back_cb, a, false);

    /* records */
    a->p_records = panel(root, 210);
    label(a->p_records, _("Récords"), aos_font_title, 0xFFFFFF, 0, land ? 40 : 140, W);
    a->r_list = label(a->p_records, "", aos_font_body, 0xFFF0C0, 40, land ? 120 : 240, W - 80);
    a->rc_back = button(a->p_records, _("Volver"), (W - 400) / 2, H - (land ? 140 : 220), 400, bh, back_cb, a, false);

    /* pause */
    a->p_pause = panel(root, 170);
    int py = land ? 120 : 360;
    label(a->p_pause, _("Pausa"), aos_font_huge, 0xFFFFFF, 0, py - (land ? 100 : 150), W);
    a->pz_resume = button(a->p_pause, _("Seguir"), (W - bw) / 2, py, bw, mh, resume_cb, a, true);
    a->pz_sfx = button(a->p_pause, "", (W - bw) / 2 + 40, py + mh + 30, bw - 80, bh, sfx_cb, a, false);
    a->pz_quit = button(a->p_pause, _("Salir"), (W - bw) / 2 + 40, py + mh + bh + 60, bw - 80, bh, quit_cb, a, false);

    /* the result */
    a->p_result = panel(root, 150);
    int ry = land ? 50 : 220;
    a->r_title = label(a->p_result, "", aos_font_huge, 0xFFFFFF, 0, ry, W);
    a->r_body = label(a->p_result, "", aos_font_large, 0xFFFFFF, 0, ry + 100, W);
    a->r_rec = label(a->p_result, "", aos_font_body, 0xFFF0A0, 0, ry + 240, W);
    int rb = land ? ry + 310 : H - 470;
    a->r_again = button(a->p_result, _("Otra vez"), (W - bw) / 2, rb, bw, mh, again_cb, a, true);
    a->r_menu = button(a->p_result, _("Menú"), (W - bw) / 2 + 60, rb + mh + 24, bw - 120, bh, back_cb, a, false);
}

/* --------------------------------------------------------------------------
 * The timer
 * -------------------------------------------------------------------------- */

static void mem_toast(app_t *a);

static void boot_tick(app_t *a)
{
    /* (a style or value set again every tick invalidates it every tick) */
    if (lv_bar_get_value(a->boot_bar) != a->boot_pct) lv_bar_set_value(a->boot_bar, a->boot_pct, LV_ANIM_OFF);
    if (a->job_done && a->job == JOB_NONE) {
        a->job_done = false;
        if (!a->pak_ok) {
            set_state(a, ST_NOPAK);
            return;
        }
        set_state(a, ST_MENU);
        if (a->mem_fail) {
            mem_toast(a);
            return;
        }
        canvas_show(a, 0);
#ifdef AOS_SIM_BUILTIN
        /* GK_PLAY=1 straight into a run; GK_AUTO=1 the bot runs */
        const char *e = getenv("GK_PLAY");
        if ((e && e[0]) || a->autoplay) run_go(a);
        if ((e = getenv("GK_SCREEN")) && e[0]) {
            if (!strcmp(e, "records")) set_state(a, ST_RECORDS);
            else if (!strcmp(e, "settings")) set_state(a, ST_SETTINGS);
        }
#endif
    }
}

static void mem_toast(app_t *a)
{
    (void)a;
    aos_ui_toast(_("No hay memoria para el mundo. Cerrá otras apps y probá de nuevo."), 3500);
}

static void events(app_t *a, uint32_t ev)
{
    if (ev & EV_COIN) gks_cue(GX_COIN);
    if (ev & EV_JUMP) gks_cue(GX_JUMP);
    if (ev & EV_SLIDE) gks_cue(GX_SLIDE);
    if (ev & EV_LANE) gks_cue(GX_LANE);
    if (ev & EV_TURN) gks_cue(GX_TURN);
    if (ev & EV_CRASH) gks_cue(GX_CRASH);
    if (ev & EV_FALL) gks_cue(GX_FALL);
    if (ev & EV_RECORD) gks_cue(GX_RECORD);
    if (ev & EV_THEME) gks_cue(GX_WORLD);
}

static void frame(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();
        return;
    }
    take_gesture(a);
    pad_tick(a);
    uint32_t now = aos_hal_uptime_ms();
    int dt = a->prev_ms ? (int)(now - a->prev_ms) : TICK_MS;
    if (dt > 100) dt = 100;
    a->prev_ms = now;
    a->st_ms += (uint32_t)dt;
    bool run = a->state == ST_RUN && !a->paused;
    gks_set(run, a->game.speed, a->state == ST_RUN || a->state == ST_RESULT ? a->game.theme % TH_N : a->start_world,
            a->state != ST_BOOT && a->state != ST_NOPAK);
    switch (a->state) {
    case ST_BOOT:
        boot_tick(a);
        break;
    case ST_MENU:
    case ST_RESULT:
    case ST_SETTINGS:
    case ST_RECORDS:
        if (a->job_done && a->job == JOB_NONE) {
            a->job_done = false;
            if (a->mem_fail) mem_toast(a);
            else if (a->state != ST_RESULT) canvas_show(a, 0);
        }
        break;
    case ST_RUN:
        if (a->paused && a->job_done && a->job == JOB_NONE) {
            /* the still drawn after the screen turned */
            a->job_done = false;
            canvas_show(a, 0);
        }
        if (!a->paused) {
            /* something of the system's over the app: the frames wait, and
             * the run pauses for what takes the fingers (Corsario's) */
            uint32_t over = aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST;
            const uint32_t PAUSING = AOS_UI_OVER_PANEL | AOS_UI_OVER_SWITCHER | AOS_UI_OVER_GESTURE |
                                     AOS_UI_OVER_LOCK | AOS_UI_OVER_NOT_FRONT;
            if (over & PAUSING) {
                pause_show(a);
                break;
            }
            if (over) break;
            present(a);
            perf_log(a);
            uint32_t ev = __atomic_exchange_n(&a->ev_acc, 0, __ATOMIC_ACQ_REL);
            if (ev) events(a, ev);
#ifdef AOS_SIM_BUILTIN
            if (ev && getenv("GK_TRACE"))
                aos_hal_log("gecko", "ev %03x at %d m lane %d turns %d", (unsigned)ev, (int)a->game.dist, a->game.lane,
                            a->game.turns_done);
#endif
            if (ev & EV_FALL) a->fell = true;
            if (ev & EV_CRASH) a->fell = false;
            if (a->over) result_show(a);
        }
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static bool back_panel(app_t *a)
{
    switch (a->state) {
    case ST_MENU:
    case ST_BOOT:
    case ST_NOPAK:
        return false;
    case ST_RUN:
        if (a->paused) resume(a);
        else pause_show(a);
        return true;
    default:
        set_state(a, ST_MENU);
        return true;
    }
}

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    return a ? back_panel(a) : false;
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->state != ST_RUN) return false;
    if (action == AOS_BUTTON_CLICK) {
        if (a->paused) resume(a);
        else pause_show(a);
        return true;
    }
    return action == AOS_BUTTON_PRESS;
}

static void app_hide(aos_app_t *self, void *inst)
{
    (void)self;
    if (inst) pause_show((app_t *)inst);
    /* the system's thread would go on pulling the music in the background */
    gks_close();
}

static void app_show(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->closing) return;
    gks_enable(a->sfx, a->music);
    gks_open();
}

static void layout(app_t *a)
{
    a->SW = (int)lv_obj_get_width(a->root);
    a->SH = (int)lv_obj_get_height(a->root);
    if (a->SW <= 0 || a->SH <= 0) {
        a->SW = AOS_SCREEN_W;
        a->SH = AOS_SCREEN_H;
    }
    a->land = a->SW > a->SH;
    lv_canvas_set_buffer(a->canvas, a->cv, a->SW, a->SH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_set_size(a->touch, a->SW, a->SH);
    build_panels(a);
}

/* the screen turned: a run pauses, the panels are laid out again at once
 * and the worker takes the new frame (the same pixels turned) before the
 * next one; the menu's still is drawn again */
static bool app_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    app_t *a = (app_t *)inst;
    if (!a || a->closing) return false;
    int st = a->state;
    bool run_paused = st == ST_RUN && a->paused;
    if (st == ST_RUN && !a->paused) a->paused = true;     /* the worker stops drawing now */
    layout(a);
    a->view_req = a->land ? 2 : 1;
    lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
    /* the still again in the new shape, once the worker has it */
    if (a->job == JOB_NONE && a->scene_ready && st != ST_BOOT && st != ST_NOPAK) job(a, JOB_SCENE);
    if (st == ST_RUN) {
        (void)run_paused;
        chips_refresh(a);
        show_panel(a, a->p_pause);
    } else if (st == ST_BOOT) {
        show_panel(a, a->p_boot);
    } else {
        set_state(a, st);
    }
    return true;
}

static void free_all(app_t *a)
{
    for (int i = 0; i < NF; i++) {
        free(a->fr[i]);
        a->fr[i] = NULL;
    }
    free(a->cv);
    a->cv = NULL;
    for (int i = 0; i < 2; i++) {
        free(a->mask[i]);
        a->mask[i] = NULL;
    }
    if (a->world) {
        gk_world_free(a->world);
        free(a->world);
        a->world = NULL;
    }
    gk_render_free(a->ren);
    a->ren = NULL;
    gk_hud_free(&a->hud);
    for (int t = 0; t < TH_N; t++) gk_tex_free(&a->th[t]);
    gk_art_free(&a->art);
    gk_coins_free(&a->coin_art);
    gk_pak_close();
}

static void *gecko_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)gk_calloc(1, sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("gecko", "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
    /* upright and lying down the frame has the same pixels */
    const size_t fpx = (size_t)VIEW_UP.W * VIEW_UP.H;
    bool ok = true;
    for (int i = 0; i < NF; i++) {
        a->fr[i] = (uint16_t *)gk_malloc(fpx * 2);
        if (!a->fr[i]) ok = false;
        else memset(a->fr[i], 0, fpx * 2);
    }
    int sw = AOS_SCREEN_W, sh = AOS_SCREEN_H;
    a->cv = (uint16_t *)gk_malloc((size_t)sw * sh * 2);
    for (int i = 0; i < 2; i++) a->mask[i] = (uint8_t *)gk_malloc((size_t)GK_WMAX * GK_BAND);
    a->world = (gk_world_t *)gk_calloc(1, sizeof(gk_world_t));
    /* the cell map once, here: asked for later it found the board's PSRAM
     * spent, and a run went on with no map */
    if (a->world) a->world->map = (uint8_t *)gk_malloc(GK_MAP * GK_MAP);
    a->ren = gk_render_new();
    if (!ok || !a->cv || !a->mask[0] || !a->mask[1] || !a->world || !a->world->map || !a->ren) {
        aos_hal_log("gecko", "out of memory");
        free_all(a);
        free(a);
        return NULL;
    }
    memset(a->cv, 0, (size_t)sw * sh * 2);
    a->shown = -1;
    a->ppa = -1;
    a->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u;
    prefs_load(a);
#ifdef AOS_SIM_BUILTIN
    {
        const char *e;
        if ((e = getenv("GK_AUTO")) && e[0]) a->autoplay = true;
        if ((e = getenv("GK_SEED")) && e[0]) a->seed = (uint32_t)atoi(e);
        if ((e = getenv("GK_WORLD")) && e[0]) {
            a->start_world = atoi(e) % TH_N;
            if (a->far < (int32_t)(a->start_world * WORLD_M)) a->far = (int32_t)(a->start_world * WORLD_M);
        }
    }
#endif
    {
        /* gecko_dev.txt in the data folder: "auto", the bot runs (to measure on the board) */
        char path[160];
        snprintf(path, sizeof path, "%s/gecko_dev.txt", aos_hal_path_data());
        FILE *f = fopen(path, "r");
        if (f) {
            char b[32] = "";
            size_t n = fread(b, 1, sizeof b - 1, f);
            b[n] = 0;
            fclose(f);
            if (strstr(b, "auto")) a->autoplay = true;
        }
    }
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    a->canvas = lv_canvas_create(root);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESS_LOST, a);
    layout(a);
    gk_render_view(a->ren, a->land ? &VIEW_LAND : &VIEW_UP);
    hud_build(a);
    a->state = ST_BOOT;
    show_panel(a, a->p_boot);
    a->job = JOB_BOOT;
    s_app = a;
    gk_set_clock(now_us);
    aos_ui_hwkbd_handler(kbd_cb);
    gks_enable(a->sfx, a->music);
    gks_open();
    a->worker_ok = aos_hal_worker_start_on("gecko", worker_fn, a, WORKER_STACK, 0, 3);
    if (!a->worker_ok) aos_hal_log("gecko", "no worker");
    a->timer = lv_timer_create(frame, TICK_MS, a);
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("gecko", "ready %dx%d | internal %u B, psram %u B", a->SW, a->SH, (unsigned)hi, (unsigned)hp);
    return a;
}

static void gecko_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    a->running = false;
    if (a->timer) lv_timer_delete(a->timer);
    aos_hal_worker_stop();
    loader_wait(a);
    aos_ui_hwkbd_handler(NULL);
    gk_set_clock(NULL);
    s_app = NULL;
    gks_close();
    if (a->state == ST_RUN) run_end(a);
    prefs_save(a);
    if (a->root) lv_obj_clean(a->root);
    free_all(a);
    free(a);
}

/* The launcher icon: a green gecko from above, on a stone path. */
static const uint8_t GECKO_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0,   0, 52, 92, 8,          AIC_C_LIT(0x6E6450), 255),
    AIC_RECT(AIC_CENTER,   0,   0, 40, 92, 4,          AIC_C_LIT(0x8A7E64), 255),
    AIC_RECT(AIC_CENTER,   0,  30,  8, 34, 4,          AIC_C_LIT(0x3E9A2A), 255),   /* tail      */
    AIC_RECT(AIC_CENTER, -15, -14, 14,  6, 3,          AIC_C_LIT(0x3E9A2A), 255),   /* fore legs */
    AIC_RECT(AIC_CENTER,  15, -14, 14,  6, 3,          AIC_C_LIT(0x3E9A2A), 255),
    AIC_RECT(AIC_CENTER, -15,  12, 14,  6, 3,          AIC_C_LIT(0x3E9A2A), 255),   /* hind legs */
    AIC_RECT(AIC_CENTER,  15,  12, 14,  6, 3,          AIC_C_LIT(0x3E9A2A), 255),
    AIC_RECT(AIC_CENTER,   0,   0, 20, 38, 10,         AIC_C_LIT(0x5CCB3C), 255),   /* body      */
    AIC_RECT(AIC_CENTER,   0, -24, 24, 20, 10,         AIC_C_LIT(0x5CCB3C), 255),   /* head      */
    AIC_RECT(AIC_CENTER,  -9, -28,  8,  8, AIC_CIRCLE, AIC_C_LIT(0xF0C020), 255),   /* eyes      */
    AIC_RECT(AIC_CENTER,   9, -28,  8,  8, AIC_CIRCLE, AIC_C_LIT(0xF0C020), 255),
    AIC_RECT(AIC_CENTER,  -4,  -4,  5,  5, AIC_CIRCLE, AIC_C_LIT(0x1E4A18), 255),   /* spots     */
    AIC_RECT(AIC_CENTER,   4,   6,  5,  5, AIC_CIRCLE, AIC_C_LIT(0x1E4A18), 255),
    AIC_END
};

static bool gecko_init(aos_app_t *app)
{
    app->desc.id       = "demo.gecko";
    app->desc.name     = "Gecko";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, GECKO_ICON, sizeof GECKO_ICON);
    app->desc.color_a  = 0x3E9A2A;
    app->desc.color_b  = 0x123A20;
    app->desc.order    = 166;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    app->create  = gecko_create;
    app->destroy = gecko_destroy;
    app->hide    = app_hide;
    app->show    = app_show;
    app->back    = app_back;
    app->button  = app_button;
    app->resize  = app_resize;
    return true;
}

AOS_APP_ENTRY(gecko_init);
