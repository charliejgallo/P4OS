/*
 * P4OS - TI-99/4A: typing by itself.
 *
 * Text pressed on the TI's keyboard a character at a time: each key held
 * a few frames and let go a few more, long enough for the console's
 * keyboard scan (KSCAN) to see it go down and come up. Capitals and the
 * symbols over the digits go with SHIFT, the rest of the symbols with
 * FCTN as the keyboard's strip shows them; '\n' is ENTER and TI_TYPE_WAIT
 * a second with nothing pressed. Used to pick a cartridge in the
 * console's menu, and by the tests.
 */
#include "ti_type.h"

#include <string.h>

#define DOWN_FRAMES 2                       /* at least, and until the column is read */
#define UP_FRAMES   2
#define GIVE_UP     120                     /* frames: nobody reads the keyboard */

typedef struct { char ch; uint8_t key, mod; } map_t;

static const map_t MAP[] = {
    { ' ', TIK_SPACE, 0 }, { '\n', TIK_ENTER, 0 }, { '=', TIK_EQUALS, 0 }, { '.', TIK_PERIOD, 0 },
    { ',', TIK_COMMA, 0 }, { ';', TIK_SEMI, 0 }, { '/', TIK_SLASH, 0 },
    { '+', TIK_EQUALS, TIK_SHIFT }, { '>', TIK_PERIOD, TIK_SHIFT }, { '<', TIK_COMMA, TIK_SHIFT },
    { ':', TIK_SEMI, TIK_SHIFT }, { '-', TIK_SLASH, TIK_SHIFT },
    { '!', TIK_1, TIK_SHIFT }, { '@', TIK_2, TIK_SHIFT }, { '#', TIK_3, TIK_SHIFT }, { '$', TIK_4, TIK_SHIFT },
    { '%', TIK_5, TIK_SHIFT }, { '^', TIK_6, TIK_SHIFT }, { '&', TIK_7, TIK_SHIFT }, { '*', TIK_8, TIK_SHIFT },
    { '(', TIK_9, TIK_SHIFT }, { ')', TIK_0, TIK_SHIFT },
    { '"', TIK_P, TIK_FCTN }, { '\'', TIK_O, TIK_FCTN }, { '?', TIK_I, TIK_FCTN }, { '_', TIK_U, TIK_FCTN },
    { '[', TIK_R, TIK_FCTN }, { ']', TIK_T, TIK_FCTN }, { '{', TIK_F, TIK_FCTN }, { '}', TIK_G, TIK_FCTN },
    { '|', TIK_A, TIK_FCTN }, { '\\', TIK_Z, TIK_FCTN }, { '~', TIK_W, TIK_FCTN }, { '`', TIK_C, TIK_FCTN },
};

static const uint8_t LETTER[26] = {
    TIK_A, TIK_B, TIK_C, TIK_D, TIK_E, TIK_F, TIK_G, TIK_H, TIK_I, TIK_J, TIK_K, TIK_L, TIK_M,
    TIK_N, TIK_O, TIK_P, TIK_Q, TIK_R, TIK_S, TIK_T, TIK_U, TIK_V, TIK_W, TIK_X, TIK_Y, TIK_Z,
};
static const uint8_t DIGIT[10] = { TIK_0, TIK_1, TIK_2, TIK_3, TIK_4, TIK_5, TIK_6, TIK_7, TIK_8, TIK_9 };

bool ti_type_key(char ch, uint8_t *key, uint8_t *mod)
{
    *mod = TIK_NONE;
    if (ch >= 'a' && ch <= 'z') {
        *key = LETTER[ch - 'a'];
        return true;
    }
    if (ch >= 'A' && ch <= 'Z') {
        *key = LETTER[ch - 'A'];
        *mod = TIK_SHIFT;
        return true;
    }
    if (ch >= '0' && ch <= '9') {
        *key = DIGIT[ch - '0'];
        return true;
    }
    for (size_t i = 0; i < sizeof MAP / sizeof MAP[0]; i++) {
        if (MAP[i].ch != ch) continue;
        *key = MAP[i].key;
        *mod = MAP[i].mod ? MAP[i].mod : TIK_NONE;
        return true;
    }
    return false;
}

void ti_type_start(ti_typer_t *t, const char *text, int wait_frames)
{
    memset(t, 0, sizeof *t);
    size_t n = strlen(text);
    if (n >= sizeof t->text) n = sizeof t->text - 1;
    memcpy(t->text, text, n);
    t->text[n] = 0;
    t->wait = wait_frames;
    t->active = n > 0;
}

void ti_type_stop(ti_typer_t *t)
{
    t->active = false;
}

void ti_type_frame(ti_typer_t *t, ti_mach_t *m)
{
    if (!t->active) return;
    if (t->wait > 0) {
        t->wait--;
        return;
    }
    char ch = t->text[t->i];
    if (!ch) {
        t->active = false;
        return;
    }
    if (ch == TI_TYPE_WAIT) {
        t->i++;
        t->wait = 60;
        return;
    }
    uint8_t key, mod;
    if (!ti_type_key(ch, &key, &mod)) {
        t->i++;
        return;
    }
    /* first the program has to be waiting for a key: the whole keyboard
     * scanned (KSCAN) four frames running, not just the BREAK key between
     * statements, which would take the key and lose it. Then the key down
     * until its column (and its shift's) has been read, then up until it
     * has been read up. */
    uint8_t cols = (uint8_t)(1u << (key >> 3));
    if (mod != TIK_NONE) cols |= (uint8_t)(1u << (mod >> 3));
    if (t->state == 0) {
        t->ready = (m->cols_read & 0x3F) == 0x3F ? t->ready + 1 : 0;
        m->cols_read = 0;
        if (t->ready >= 4 || ++t->phase > GIVE_UP) {
            t->state = 1;
            t->phase = 0;
            t->ready = 0;
        }
        return;
    }
    t->phase++;
    if (t->state == 1) {
        m->keys[key >> 3] |= (uint8_t)(1u << (key & 7));
        if (mod != TIK_NONE) m->keys[mod >> 3] |= (uint8_t)(1u << (mod & 7));
        if ((t->phase > DOWN_FRAMES && (m->cols_read & cols) == cols) || t->phase > GIVE_UP) {
            t->state = 2;
            t->phase = 0;
            m->cols_read = 0;
        }
    } else if ((t->phase > UP_FRAMES && (m->cols_read & cols) == cols) || t->phase > GIVE_UP) {
        t->state = 0;
        t->phase = 0;
        t->i++;
        m->cols_read = 0;
    }
}
