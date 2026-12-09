/*
 * P4OS - ScummVM: what the app's own files share.
 *
 *   scummvm.c     the app: life cycle, icon, which screen is up
 *   svm_files.c   the card: folders, the games found, the settings, the
 *                 packs of the Store unpacked into folders
 *   svm_mod.c     ScummVM's modules: which one runs a game, opening and
 *                 closing them, naming the games of a folder
 *   svm_lib.c     the list of games
 *   svm_set.c     the settings
 *   svm_game.c    the game screen: the picture, the bar, the pointer by
 *                 finger, mouse or joystick (LVGL's task)
 *   svm_kb.c      the keyboard on the screen
 */
#pragma once

#include "svm_api.h"

#include "aos_app.h"
#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define SVM_TAG "scummvm"
#define SVM_PATH 320

#define SVM_C_BG     0x0B0B12
#define SVM_C_CARD   0x1C1C26
#define SVM_C_ACCENT 0x34C759

/* ---- the card (svm_files.c) ---- */

/* /sdcard/scummvm: a folder per game. In the simulator an absolute path to
 * sim_fs/scummvm, since ScummVM keeps the paths it is given. */
const char *svm_root(void);
/* the app's own: the configuration file ScummVM reads and writes (its
 * targets, the games' options), and the saved games in partidas/ */
const char *svm_ini(void);
void svm_folders_make(void);

typedef struct {
    char folder[64];        /* the game's folder under svm_root() */
    char target[48];        /* ScummVM's name for it in the ini; "" not known */
    char engine[16];
    char desc[96];
    char lang[8];
    uint32_t stamp;         /* the folder's date and count of files, to see it changed */
    uint32_t last;          /* when it was last played (a counter) */
} svm_game_t;

typedef struct {
    svm_game_t *v;
    int n, cap;
} svm_games_t;

/* The folders under svm_root(), with what the cache (svm_root()/.juegos.txt)
 * says of each; a folder that changed or is new comes with target "". */
void svm_games_scan(svm_games_t *g);
void svm_games_save(const svm_games_t *g);
void svm_games_free(svm_games_t *g);
uint32_t svm_folder_stamp(const char *folder);

/* The packs of the Store (apps/scummvm_*_p4.pak: a zip without compression,
 * in parts past 8 MB) not unpacked yet: unpacks the next one into its
 * folder. Returns false when there is none left; *name says which. */
bool svm_pak_next(char *name, size_t len);
bool svm_pak_unpack(const char *name, char *err, size_t errlen);

/* Settings (the board's preferences) */
enum { SVM_KB_ASK = 0, SVM_KB_ALWAYS, SVM_KB_NOHW, SVM_KB_NEVER };     /* keyboard on screen */
enum { SVM_PTR_DIRECT = 0, SVM_PTR_PAD };                              /* the finger */
enum { SVM_SCALE_FILL = 0, SVM_SCALE_INT };
typedef struct {
    int kb;
    int ptr;
    int scale;
    bool smooth;
    bool aspect;            /* 320x200 shown 4:3, as a monitor of the time did */
    bool subs;
    bool speech;
    int music;              /* 0 AdLib, 1 PC speaker, 2 none */
    int volume;             /* 0..10 */
    int speed;              /* the pointer by trackpad, mouse and stick: 1..10 */
} svm_settings_t;
extern svm_settings_t svm_set;
void svm_settings_load(void);
void svm_settings_save(void);

/* ---- the modules (svm_mod.c) ---- */

const svm_api_t *svm_mod_open(const char *engine, char *err, size_t errlen);
void svm_mod_close(void);
/* names the game in a folder: opens the detection module for it */
bool svm_mod_detect(const char *folder, svm_game_t *g);
void svm_mod_pool_free(void);
const svm_host_t *svm_mod_host(void);

/* ---- the app ---- */

enum { SVM_SCR_LIB = 0, SVM_SCR_SET, SVM_SCR_GAME };

typedef struct svm_lib svm_lib_t;
typedef struct svm_play svm_play_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    int         scr;
    svm_lib_t  *L;
    svm_play_t *G;
    lv_obj_t   *set_page;
} svm_app_t;

void svm_lib_show(svm_app_t *a);
void svm_lib_destroy(svm_app_t *a);
void svm_lib_tick(svm_app_t *a);
void svm_lib_resize(svm_app_t *a);

void svm_set_show(svm_app_t *a);
void svm_set_destroy(svm_app_t *a);
void svm_set_tick(svm_app_t *a);

bool svm_game_open(svm_app_t *a, const svm_game_t *g);
void svm_game_tick(svm_app_t *a);
void svm_game_destroy(svm_app_t *a);
void svm_game_resize(svm_app_t *a);
bool svm_game_back(svm_app_t *a);

/* the keyboard on screen (svm_kb.c): keys go to post() */
typedef void (*svm_kb_key_cb)(void *arg, uint16_t key, uint16_t ascii, uint8_t mods);
lv_obj_t *svm_kb_create(lv_obj_t *parent, int w, int h, svm_kb_key_cb cb, void *arg);

/* memory in PSRAM (malloc in the simulator) */
void *svm_psram(size_t n);
