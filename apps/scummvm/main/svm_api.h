/*
 * P4OS - ScummVM: the plain C table between the app and its modules.
 *
 * The app (scummvm.so: the game list, the settings, the game screen) is C
 * and LVGL. ScummVM itself, C++ and megabytes of it, lives in modules the
 * app opens with aos_hal_module_open() only while it needs them: detect.so
 * (every engine's detection, to name the games on the card) and one module
 * per engine (scumm.so, sci.so, sky.so...), each with its own copy of
 * ScummVM's common code, since a module resolves its symbols against the
 * firmware's table only. Each module exports svm_module_api(), which
 * returns this table. In the simulator every engine is linked into the app
 * and the one table runs them all.
 *
 * Threads: start() runs ScummVM's main in a thread of the module's own,
 * which never touches LVGL; the app's LVGL timer takes the frames it makes
 * (frame_take/frame_release) and hands it the input (post).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SVM_ABI 1

/* A game found in a folder of the card, as ScummVM's detection names it.
 * target is the section of the configuration file that runs it. */
typedef struct {
    char target[48];
    char gameid[32];
    char engine[16];
    char desc[96];
    char lang[8];
    char platform[16];
} svm_found_t;

/* What the app lends a module: locks (the firmware has no way to free one,
 * so the app keeps them in a pool across games) and its log. */
typedef struct {
    void *(*mutex_get)(void);
    void  (*mutex_put)(void *m);
    void  (*log)(const char *line);
} svm_host_t;

/* Options for a game, from the app's settings. */
typedef struct {
    int  rate;              /* output sample rate, mono */
    bool subtitles;
    bool speech;
    int  music_volume;      /* 0..256 */
    int  sfx_volume;
    int  speech_volume;
    int  talkspeed;         /* 0..255 */
    char music[16];         /* "adlib", "pcspk", "null"... ScummVM's music_driver */
    char lang[8];           /* "" the game's own */
} svm_opts_t;

/* Input, in the coordinates of the frame being shown (the game's screen or
 * ScummVM's own menus, whichever the last frame was). */
enum {
    SVM_EV_MOVE = 1,        /* x, y */
    SVM_EV_MOVE_REL,        /* x, y are a delta (a trackpad, a mouse, a stick) */
    SVM_EV_LDOWN,           /* the button at the pointer, wherever it is */
    SVM_EV_LUP,
    SVM_EV_RDOWN,
    SVM_EV_RUP,
    SVM_EV_MDOWN,
    SVM_EV_MUP,
    SVM_EV_WHEEL,           /* y: notches, positive away from the user */
    SVM_EV_KEYDOWN,         /* key: ScummVM's KeyCode; ascii; mods (SVM_MOD_*) */
    SVM_EV_KEYUP,
    SVM_EV_MENU,            /* ScummVM's main menu (save, load, options, quit) */
    SVM_EV_QUIT,            /* end the game */
    SVM_EV_SKIP,            /* skip a cutscene or a line (the engine's own key) */
};
enum { SVM_MOD_SHIFT = 1, SVM_MOD_CTRL = 2, SVM_MOD_ALT = 4 };

typedef struct {
    uint8_t  type;
    uint8_t  mods;
    int16_t  x, y;
    uint16_t key;
    uint16_t ascii;
} svm_event_t;

/* A finished frame: RGB565 in the CPU's byte order, w x h, stride pixels a
 * row, with the cursor already in it. */
typedef struct {
    const uint16_t *px;
    int  w, h, stride;
    int  mx, my;            /* where the pointer is, in the frame */
    bool overlay;           /* ScummVM's own menus are up */
    bool cursor;            /* the pointer is shown */
    uint32_t seq;           /* counts frames */
} svm_frame_t;

enum {
    SVM_ST_IDLE = 0,
    SVM_ST_STARTING,
    SVM_ST_RUNNING,
    SVM_ST_ENDED,           /* the game ended; call shutdown() */
    SVM_ST_FAILED,          /* error() says why; call shutdown() */
};

typedef struct {
    int abi;
    const char *engines;    /* the engines this module runs: "scumm", "sky"... or "*" */

    void (*init)(const svm_host_t *host);

    /* Names the game in dir (a folder of the card) and adds it to the
     * configuration file ini as a target if it is not there yet. A folder
     * with the game in several languages (Drascula's international pack)
     * gives the one in lang ("es", "en"...), else English, else the first.
     * Returns how many were named (0 or 1, up to max into out). */
    int (*detect)(const char *ini, const char *dir, const char *lang, svm_found_t *out, int max);

    bool (*start)(const char *ini, const char *target, const svm_opts_t *opts);
    int  (*state)(void);
    const char *(*error)(void);
    void (*post)(const svm_event_t *ev);
    bool (*frame_take)(svm_frame_t *f);    /* the newest frame, if a new one */
    void (*frame_release)(void);
    void (*pause)(bool on);                /* the app is covered: the game holds still */
    bool (*wants_text)(void);              /* ScummVM asked for a keyboard (a text field) */
    void (*stats)(char *out, int len);     /* a line for the log */
    /* After ENDED or FAILED, or to stop a running game: ends it (up to
     * wait_ms), and frees all it took. false: it did not end in time, and
     * the module must not be closed. */
    bool (*shutdown)(int wait_ms);
} svm_api_t;

typedef const svm_api_t *(*svm_module_api_fn)(void);

#ifdef __cplusplus
}
#endif
