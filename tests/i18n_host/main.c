/*
 * aos_i18n.c on the Mac: whose catalogue an app's _() is looked up in.
 * The owner hook (aos_i18n_set_owner, aos_dynapp's code_owner on the board)
 * is faked here: it answers what the test says, whatever the address.
 *
 *   tests/i18n_host/run.sh
 */
#include "aos_i18n.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ---- what aos_i18n.c asks of the HAL ---- */
static char s_card[512];
static char s_lang_pref[16] = "en";
const char *aos_hal_path_lang(void) { return s_card; }
bool aos_hal_pref_get_str(const char *key, char *out, size_t len)
{
    if (strcmp(key, "lang")) return false;
    snprintf(out, len, "%s", s_lang_pref);
    return true;
}
bool aos_hal_pref_set_str(const char *key, const char *v)
{
    if (!strcmp(key, "lang")) snprintf(s_lang_pref, sizeof s_lang_pref, "%s", v);
    return true;
}
void aos_hal_log(const char *tag, const char *fmt, ...)
{
    (void)tag; (void)fmt;
}

#ifndef REAL_EMBED
#include "aos_lang_embedded.h"
const aos_lang_pack_t aos_lang_packs[1];
const int aos_lang_pack_count = 0;
#endif

/* ---- the fake owner ---- */
static int  s_is_app;               /* 0: the firmware's code */
static char s_who[48];
static char s_front_seen[48];
static bool owner(const void *pc, const char *front, char *id, size_t len)
{
    (void)pc;
    snprintf(s_front_seen, sizeof s_front_seen, "%s", front ? front : "");
    if (!s_is_app) return false;
    snprintf(id, len, "%s", s_who);
    return true;
}
static void as_app(const char *id) { s_is_app = 1; snprintf(s_who, sizeof s_who, "%s", id); }
static void as_firmware(void) { s_is_app = 0; }

static int s_fail;
static void expect(const char *what, const char *got, const char *want)
{
    if (strcmp(got, want)) { printf("FAIL %s: \"%s\", want \"%s\"\n", what, got, want); s_fail++; }
    else printf("ok   %s\n", what);
}

static void put(const char *dir, const char *file, const char *text)
{
    char p[700];
    snprintf(p, sizeof p, "%s/%s", dir, file);
    FILE *f = fopen(p, "w");
    if (!f) { perror(p); exit(2); }
    fputs(text, f);
    fclose(f);
}

#ifdef REAL_EMBED
/* The firmware's own English (aos_lang_embedded.c, zlib): read with no card,
 * and under a card that has only some of it */
int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    snprintf(s_card, sizeof s_card, "%s", argv[1]);
    aos_i18n_init();
    expect("the embedded English, no card", aos_tr("Listo"), "Done");
    expect("a text it does not have", aos_tr("No existe en ningún catálogo"), "No existe en ningún catálogo");
    char en[600];
    snprintf(en, sizeof en, "%s/en", s_card);
    mkdir(en, 0755);
    put(en, "_sistema.lang", "Listo\tReady (card)\n");
    aos_i18n_set("es");
    aos_i18n_set("en");
    expect("the card's wins", aos_tr("Listo"), "Ready (card)");
    expect("the firmware's for what the card lacks", aos_tr("Editar"), "Edit");
    expect("German is not in the firmware", aos_i18n_set("de") ? "set" : "not set", "not set");

    /* a board left in German with no German on its card: the firmware's
     * English until the pack is there, and German still chosen */
    char de_pref[16];
    snprintf(s_lang_pref, sizeof s_lang_pref, "de");
    aos_i18n_set("es");
    snprintf(s_lang_pref, sizeof s_lang_pref, "de");
    aos_i18n_init();
    expect("German missing: English meanwhile", aos_tr("Editar"), "Edit");
    aos_hal_pref_get_str("lang", de_pref, sizeof de_pref);
    expect("German missing: still the choice", de_pref, "de");
    printf(s_fail ? "%d FAILED\n" : "all good\n", s_fail);
    return s_fail ? 1 : 0;
}
#else
int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    snprintf(s_card, sizeof s_card, "%s", argv[1]);
    char en[600];
    snprintf(en, sizeof en, "%s/en", s_card);
    mkdir(en, 0755);
    put(en, "_sistema.lang", "Hola\tHello\nGuardar\tSave\n");
    put(en, "demo.a.lang", "Abrir\tOpen (A)\nCorrida terminada\tRun finished\nmes\x04" "MAR\tMAR (A)\n");
    put(en, "demo.b.lang", "Abrir\tOpen (B)\n");

    aos_i18n_init();
    expect("the system catalogue", aos_tr("Hola"), "Hello");

    /* A opened, then B in front: A stays alive behind */
    aos_i18n_app_load("demo.a");
    aos_i18n_app_load("demo.b");

    /* without the hook: the front app's, as before */
    expect("no hook: the front app's", aos_tr("Abrir"), "Open (B)");
    expect("no hook: A's string, with B in front, is not found", aos_tr("Corrida terminada"), "Corrida terminada");

    aos_i18n_set_owner(owner);
    as_app("demo.a");
    expect("A behind: its own catalogue", aos_tr("Abrir"), "Open (A)");
    expect("A behind: its toast", aos_tr("Corrida terminada"), "Run finished");
    expect("A behind: the system's still", aos_tr("Guardar"), "Save");
    expect("A behind: with a context", aos_trc("mes", "MAR"), "MAR (A)");
    expect("the hook hears who is in front", s_front_seen, "demo.b");

    as_app("demo.b");
    expect("B in front: its own", aos_tr("Abrir"), "Open (B)");

    as_firmware();
    expect("the firmware's code: the front app's", aos_tr("Abrir"), "Open (B)");
    expect("the firmware's code: the system's", aos_tr("Hola"), "Hello");

    as_app("demo.c");               /* alive, but its catalogue is not loaded */
    expect("an app with no catalogue: not another's", aos_tr("Abrir"), "Abrir");
    expect("an app with no catalogue: the system's", aos_tr("Guardar"), "Save");

    /* B closed: its catalogue goes, A's stays */
    aos_i18n_app_forget("demo.b");
    aos_i18n_app_unload();
    as_app("demo.a");
    expect("nothing in front: A's own", aos_tr("Abrir"), "Open (A)");
    as_firmware();
    expect("nothing in front, the firmware: the system's only", aos_tr("Abrir"), "Abrir");

    /* back to Spanish: nothing translated, whoever asks */
    aos_i18n_set("es");
    as_app("demo.a");
    expect("Spanish: the key itself", aos_tr("Abrir"), "Abrir");

    printf(s_fail ? "%d FAILED\n" : "all good\n", s_fail);
    return s_fail ? 1 : 0;
}
#endif
