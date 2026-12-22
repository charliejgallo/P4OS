/*
 * AmoledOS - translation catalogs
 *
 * See aos_i18n.h for the design and docs/I18N.md for the whole plan.
 *
 * A catalog is one tab-separated file read whole into memory, unescaped in
 * place, and boiled down to its translations, one after the other, and a
 * sorted array of {hash, second hash, offset}. Lookup is a binary search over
 * the hashes. For the ~4000 strings the system has, that is about twelve
 * comparisons - nothing next to the cost of building a screen.
 *
 * The keys are not kept, nor the comments, nor the firmware's copy of a
 * line the card has too (2026-12-21): the board's English held 932 KB of
 * PSRAM for 170 KB of translations and index. Two independent 32-bit hashes
 * stand for the key instead: that two of a few thousand strings share both
 * is one chance in 10^12.
 */

#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_lang_embedded.h"

#ifdef AOS_SIM
#include <zlib.h>
#else
#include "miniz.h"
#endif

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PREF_KEY        "lang"
#define BASE_CODE       "es"
#define SYSTEM_CATALOG  "_sistema.lang"
#define META_FILE       "meta.txt"

/* A pack bigger than this is a corrupt or hostile file, not a translation.
 * The system catalog is ~11 KB of Spanish today; 256 KB is room to grow into
 * languages that are much wordier without risking the heap on a bad card. */
/* _sistema.lang passed 256 KB with the 112 sensors' texts (2026-10-19) and
 * was dropped without a word: the board went on with the firmware's
 * strings only. The blob and its index go to PSRAM (malloc over 1 KB). */
#define CATALOG_MAX_BYTES  (1024 * 1024)

typedef struct {
    uint32_t hash;
    uint32_t check; /* the key's other hash, in place of the key itself */
    uint32_t val;   /* offset into blob */
} entry_t;

typedef struct {
    char    *blob;      /* the translations, each NUL-terminated */
    entry_t *index;     /* sorted by hash */
    int      count;
    size_t   bytes;     /* blob and index, for Monitor (aos_ui_mem_lang) */
} catalog_t;

static catalog_t s_system;

/* The apps' catalogues, one per app alive, and the one in front (s_app).
 * An app keeps pointers into its catalogue: an LVGL button matrix does not
 * copy its labels. Freeing the catalogue when the app left the front and
 * loading it again elsewhere when it came back left those buttons on freed
 * memory: blank, or showing pieces of other strings (PWM, 2026-10-20). So a
 * catalogue lives as long as its app: aos_i18n_app_forget() frees it when
 * the app is destroyed, and a change of language frees them all (every app
 * is closed for it). */
#define APP_CATS 8
static struct { char id[48]; catalog_t cat; uint32_t used; } s_cats[APP_CATS];
static uint32_t s_cat_tick;
static catalog_t s_none;
static catalog_t *s_appc = &s_none;
#define s_app (*s_appc)
static char      s_code[AOS_LANG_CODE_MAX] = BASE_CODE;

/* -------------------------------------------------------------------------
 * hashing and lookup
 * ------------------------------------------------------------------------- */

/* FNV-1a, 32 bit. Cheap, no table, good enough spread for text keys - and
 * a collision is not a correctness problem here because every hit is
 * confirmed with the other hash. */
static uint32_t hash32(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

/* The other one: sdbm's step, finished with murmur3's mix. Nothing in common
 * with FNV's, so a pair of keys that meet in one does not in the other. */
static uint32_t check32(const char *s)
{
    uint32_t h = 0x9E3779B9u;
    while (*s) h = (uint8_t)*s++ + (h << 6) + (h << 16) - h;
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    return h ^ h >> 16;
}

/* By both hashes, and among equal keys by where the translation is in the
 * file: a merged catalogue has the card's lines first, so the card's
 * translation of a key is the one that stays. */
static int cmp_entry(const void *a, const void *b)
{
    const entry_t *ea = a, *eb = b;
    if (ea->hash != eb->hash) return (ea->hash > eb->hash) - (ea->hash < eb->hash);
    if (ea->check != eb->check) return (ea->check > eb->check) - (ea->check < eb->check);
    return (ea->val > eb->val) - (ea->val < eb->val);
}

static const char *catalog_find(const catalog_t *cat, const char *key, uint32_t h)
{
    if (!cat->index || cat->count == 0) {
        return NULL;
    }

    int lo = 0, hi = cat->count - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (cat->index[mid].hash < h) {
            lo = mid + 1;
        } else if (cat->index[mid].hash > h) {
            hi = mid - 1;
        } else {
            /* Walk back to the first entry with this hash, then forward over
             * all of them: a collision could put the wanted one on either
             * side of 'mid'. */
            while (mid > 0 && cat->index[mid - 1].hash == h) {
                mid--;
            }
            uint32_t c = check32(key);
            for (int i = mid; i < cat->count && cat->index[i].hash == h; i++) {
                if (cat->index[i].check == c) {
                    return cat->blob + cat->index[i].val;
                }
            }
            return NULL;
        }
    }
    return NULL;
}

/* AOS_I18N_MARK=1 prefixes every string that reached aos_tr() and came back
 * without a translation.
 *
 * What this catches: a key that is not in the catalog. Either nobody wrote
 * the translation yet, or the key does not match what the extractor filed -
 * the LV_SYMBOL_* paste being the classic case, where the run-time string
 * carries the glyph's bytes and the catalog entry does not.
 *
 * What it does NOT catch, and this is worth knowing: a string drawn from a
 * site nobody wrapped in _(). No call happens, so there is nothing to mark,
 * and the extractor is perfectly happy because the N_ in the table did its
 * job. The converter shipped exactly that bug - the unit names were in the
 * catalog and still drew in Spanish - and only a screenshot found it. For
 * that class, look at the screen.
 *
 * Off by default, read once. */
static bool mark_untranslated(void)
{
    static int cached = -1;
    if (cached < 0) {
        const char *v = getenv("AOS_I18N_MARK");
        cached = (v && *v && *v != '0') ? 1 : 0;
    }
    return cached == 1;
}

static const char *marked(const char *es)
{
    /* A handful of rotating buffers: LVGL copies the text on the spot, so the
     * only requirement is surviving until the caller is done with it. */
    static char ring[8][96];
    static int slot;
    slot = (slot + 1) % 8;
    snprintf(ring[slot], sizeof(ring[slot]), "\xc2\xbb%s", es);
    return ring[slot];
}

/* Whose code is asking. An app's _() used to be looked up in the catalogue
 * of the app in FRONT, so a toast or a notice an app made from behind
 * (Infrarrojo's GPIO error, the end of a run in Cartero) came out with the
 * front app's strings, which do not have it: in Spanish. aos_dynapp tells
 * which app's code an address is in; the firmware's own code is in none,
 * and keeps the old way (the front app's, then the system's), which is
 * right for the helpers that translate what an app hands them. */
static aos_i18n_owner_fn s_owner;

void aos_i18n_set_owner(aos_i18n_owner_fn fn)
{
    s_owner = fn;
}

static const catalog_t *app_catalog(const void *pc)
{
    if (!s_owner || !pc) {
        return &s_app;
    }
    const char *front = NULL;
    for (int i = 0; i < APP_CATS; i++)
        if (s_cats[i].id[0] && s_appc == &s_cats[i].cat) front = s_cats[i].id;
    char id[48];
    if (!s_owner(pc, front, id, sizeof id)) {
        return &s_app;          /* the firmware's own code */
    }
    for (int i = 0; i < APP_CATS; i++)
        if (s_cats[i].id[0] && !strcmp(s_cats[i].id, id)) return &s_cats[i].cat;
    return &s_none;             /* an app whose catalogue is not loaded: the system's only */
}

static const char *tr_in(const catalog_t *app, const char *key, uint32_t h)
{
    const char *hit = catalog_find(app, key, h);
    return hit ? hit : catalog_find(&s_system, key, h);
}

/* noinline: the return address has to be the caller's */
__attribute__((noinline)) const char *aos_tr(const char *es)
{
    if (!es || !*es) {
        return es;
    }
    if (!strcmp(s_code, BASE_CODE)) {
        return es;              /* nothing loaded: the common case, no hashing */
    }

    const char *hit = tr_in(app_catalog(__builtin_return_address(0)), es, hash32(es));
    if (hit) {
        return hit;
    }
    return mark_untranslated() ? marked(es) : es;
}

__attribute__((noinline)) const char *aos_trc(const char *ctx, const char *es)
{
    if (!es || !*es || !strcmp(s_code, BASE_CODE)) {
        return es;
    }
    const catalog_t *app = app_catalog(__builtin_return_address(0));
    if (!ctx || !*ctx) {
        const char *hit = tr_in(app, es, hash32(es));
        return hit ? hit : (mark_untranslated() ? marked(es) : es);
    }

    char key[160];
    int n = snprintf(key, sizeof(key), "%s\x04%s", ctx, es);
    if (n < 0 || (size_t)n >= sizeof(key)) {
        return es;              /* does not fit: better Spanish than the other sense */
    }

    const char *hit = tr_in(app, key, hash32(key));
    if (hit) {
        return hit;
    }
    return mark_untranslated() ? marked(es) : es;
}

/* -------------------------------------------------------------------------
 * parsing
 * ------------------------------------------------------------------------- */

/* Unescapes in place and returns the new length.
 *
 * This is the whole reason the file format is escaped at all. In C,
 * _("Ene\nFeb") hands aos_tr() a string with a REAL newline in it - the
 * compiler resolved the escape long ago. A line-oriented catalog cannot carry
 * a raw newline inside a field, so the file stores the escaped form and we
 * undo it here, on both sides of the pair, before anything is hashed. Without
 * this the 24 multi-line strings in the system (the month rollers, the
 * dropdowns) miss every lookup in silence and stay Spanish while the UI around
 * them changes language.
 *
 * Unescaping only ever shrinks, so writing over the source is safe. An escape
 * we do not know is left exactly as it was found, backslash included, rather
 * than being swallowed - a catalog with a Windows path in it should survive a
 * round trip. */
static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static size_t unescape(char *s)
{
    char *w = s;
    for (const char *r = s; *r; ) {
        if (*r != '\\') {
            *w++ = *r++;
            continue;
        }
        switch (r[1]) {
        case 'n':  *w++ = '\n'; r += 2; break;
        case 't':  *w++ = '\t'; r += 2; break;
        case 'r':  *w++ = '\r'; r += 2; break;
        case '\\': *w++ = '\\'; r += 2; break;
        /* The double quote. gen_lang.py copies the key EXACTLY as it appears
         * between the quotes in the C source, so a _("dice \\"hola\\"") leaves
         * a real backslash in the catalogue, while the compiler already ate it
         * and at run time the string carries a bare quote. Without this case
         * the two never match.
         *
         * And they fail to match SILENTLY, which is the expensive part:
         * aos_tr() returns its own argument when it does not find the key, so
         * the screen looks perfect in Spanish and the English is not applied
         * with nothing to say so. There was already a victim in the tree
         * before this was written: buscaminas.c:385, with the seconds
         * symbol. */
        case '"':  *w++ = '"';  r += 2; break;
        case '\'': *w++ = '\''; r += 2; break;
        case 'x': {
            /* \xHH. It exists because of the 0x04 that separates context from
             * key: that way the catalogue stays printable ASCII and can be
             * opened in any editor without seeing a control character. */
            int hi = hexval(r[2]), lo = (hi >= 0) ? hexval(r[3]) : -1;
            if (lo >= 0) {
                *w++ = (char)((hi << 4) | lo);
                r += 4;
            } else {
                *w++ = *r++; *w++ = *r++;
            }
            break;
        }
        case '\0': *w++ = *r++;         break;   /* trailing backslash */
        default:   *w++ = *r++; *w++ = *r++; break;
        }
    }
    *w = '\0';
    return (size_t)(w - s);
}

static void catalog_free(catalog_t *cat)
{
    free(cat->blob);
    free(cat->index);
    cat->blob = NULL;
    cat->index = NULL;
    cat->count = 0;
    cat->bytes = 0;
}

/* Reads a whole file into a NUL-terminated malloc'd buffer. Big buffers go
 * through malloc and not lv_malloc so they land in PSRAM. */
static char *slurp(const char *path, long *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long len = ftell(f);
    if (len < 0 || len > CATALOG_MAX_BYTES) {
        if (len > CATALOG_MAX_BYTES)
            aos_hal_log("i18n", "%s is %ld bytes, more than %d: not read", path, len, CATALOG_MAX_BYTES);
        fclose(f);
        return NULL;
    }
    rewind(f);

    char *buf = malloc((size_t)len + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t)len, f);
    fclose(f);
    buf[got] = '\0';
    if (out_len) {
        *out_len = (long)got;
    }
    return buf;
}

/* Parses an already-loaded blob into cat. Takes ownership of blob either way:
 * on failure it is freed here. */
static bool catalog_parse(catalog_t *cat, char *blob, const char *what)
{
    /* One pass to count candidate lines, so the index is allocated once. */
    int lines = 1;
    for (const char *p = blob; *p; p++) {
        if (*p == '\n') {
            lines++;
        }
    }

    entry_t *index = malloc(sizeof(entry_t) * (size_t)lines);
    if (!index) {
        free(blob);
        return false;
    }

    int n = 0;
    int malformed = 0;
    char *line = blob;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) {
            *nl = '\0';
        }
        char *next = nl ? nl + 1 : NULL;

        /* Tolerate CRLF: the catalogs are hand-edited and may come off a PC. */
        size_t ll = strlen(line);
        if (ll && line[ll - 1] == '\r') {
            line[ll - 1] = '\0';
        }

        if (*line && *line != '#') {
            char *tab = strchr(line, '\t');
            if (!tab) {
                malformed++;
            } else {
                *tab = '\0';
                char *key = line;
                char *val = tab + 1;
                unescape(key);
                unescape(val);
                /* a line left untranslated (both halves the same) says
                 * nothing a lookup would not: skipped, so that in a merge
                 * it does not hide the firmware's translation */
                if (*key && strcmp(key, val) != 0) {
                    index[n].hash = hash32(key);
                    index[n].check = check32(key);
                    index[n].val  = (uint32_t)(val - blob);
                    n++;
                }
            }
        }
        line = next;
    }

    qsort(index, (size_t)n, sizeof(entry_t), cmp_entry);

    /* one of each key, the first, and their translations on their own */
    int kept = 0;
    size_t bytes = 0;
    for (int i = 0; i < n; i++) {
        if (kept && index[kept - 1].hash == index[i].hash && index[kept - 1].check == index[i].check) continue;
        index[kept++] = index[i];
        bytes += strlen(blob + index[i].val) + 1;
    }
    char *vals = malloc(bytes + 1);
    if (vals) {
        size_t at = 0;
        for (int i = 0; i < kept; i++) {
            size_t l = strlen(blob + index[i].val) + 1;
            memcpy(vals + at, blob + index[i].val, l);
            index[i].val = (uint32_t)at;
            at += l;
        }
        free(blob);
        blob = vals;
    }                                   /* no memory for it: the whole file stays, as good */
    entry_t *fit = kept ? realloc(index, sizeof(entry_t) * (size_t)kept) : NULL;
    if (fit) index = fit;

    cat->blob  = blob;
    cat->index = index;
    cat->count = kept;
    cat->bytes = bytes + sizeof(entry_t) * (size_t)kept;

    if (malformed) {
        aos_hal_log("i18n", "%s: %d lines with no tab, ignored", what, malformed);
    }
    return true;
}

/* -------------------------------------------------------------------------
 * paths
 * ------------------------------------------------------------------------- */

static void pack_path(char *out, size_t len, const char *code, const char *file)
{
    aos_fmt_cut(out, len, "%s/%s/%s", aos_hal_path_lang(), code, file);
}

/* The embedded pack for that code, or NULL. */
static const aos_lang_pack_t *embedded_pack(const char *code)
{
    for (int i = 0; i < aos_lang_pack_count; i++) {
        if (strcmp(aos_lang_packs[i].code, code) == 0) {
            return &aos_lang_packs[i];
        }
    }
    return NULL;
}

/* An embedded catalogue inflated into a buffer of its own (it is zlib in
 * the flash, tools/gen_lang.py embed): catalog_parse() unescapes IN PLACE,
 * so it needed a copy anyway. On the board the decompressor is the P4's
 * ROM's (tinfl, no flash spent), its state on the heap: it is 11 KB, too
 * much for the stack of whoever changes the language. The simulator has
 * zlib. */
static bool inflate_to(const aos_lang_file_t *f, char *out)
{
#ifdef AOS_SIM
    uLongf n = f->len;
    return uncompress((Bytef *)out, &n, f->blob, f->zlen) == Z_OK && n == f->len;
#else
    tinfl_decompressor *d = malloc(sizeof *d);
    if (!d) {
        return false;
    }
    tinfl_init(d);
    size_t in = f->zlen, n = f->len;
    tinfl_status st = tinfl_decompress(d, f->blob, &in, (mz_uint8 *)out, (mz_uint8 *)out, &n,
                                       TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    free(d);
    return st == TINFL_STATUS_DONE && n == f->len;
#endif
}

static char *embedded_dup(const char *code, const char *file)
{
    const aos_lang_pack_t *p = embedded_pack(code);
    if (!p) {
        return NULL;
    }
    for (int i = 0; i < p->nfiles; i++) {
        if (strcmp(p->files[i].file, file) == 0) {
            char *copy = malloc(p->files[i].len + 1);
            if (copy && !inflate_to(&p->files[i], copy)) {
                aos_hal_log("i18n", "the firmware's %s/%s did not inflate", code, file);
                free(copy);
                return NULL;
            }
            if (copy) copy[p->files[i].len] = 0;
            return copy;
        }
    }
    return NULL;
}

/* The CARD beats the firmware, string by string (P4OS, 2026-10-03; it used
 * to be file by file):
 *
 *   1. /sdcard/lang/<code>/<file>
 *   2. the catalogue embedded in the binary, for what the card lacks (the
 *      system's only since 2026-10-21: an app's travels with its .so)
 *
 * That way a bad translation is fixed by copying a file, without recompiling
 * or reflashing; a card whose packs are older than the firmware does not
 * leave the new screens in Spanish; and with no card at all the firmware's
 * languages are still there. */
/* The card's and the firmware's catalogue for one file, joined: the card's
 * lines first (they win, see cmp_entry), the firmware's after, so a pack on
 * the card that is older than the firmware still gets the new strings, and
 * a fix copied to the card still beats the firmware. *where says which
 * there were: "card", "firmware" or "card+firmware". NULL when neither. */
static char *merged_blob(const char *code, const char *file, const char **where)
{
    char path[192];
    pack_path(path, sizeof(path), code, file);
    long len = 0;
    char *card = slurp(path, &len);
    char *fw = embedded_dup(code, file);
    if (!card || !fw) {
        *where = card ? "card" : "firmware";
        return card ? card : fw;
    }
    size_t a = strlen(card), b = strlen(fw);
    char *both = malloc(a + 1 + b + 1);
    if (!both) {
        free(fw);
        *where = "card";
        return card;
    }
    memcpy(both, card, a);
    both[a] = '\n';
    memcpy(both + a + 1, fw, b + 1);
    free(card);
    free(fw);
    *where = "card+firmware";
    return both;
}

static bool catalog_load(catalog_t *cat, const char *code, const char *file)
{
    catalog_free(cat);
    const char *where;
    char *blob = merged_blob(code, file, &where);
    if (!blob) {
        return false;
    }
    return catalog_parse(cat, blob, file);
}

/* -------------------------------------------------------------------------
 * public API
 * ------------------------------------------------------------------------- */

const char *aos_i18n_current(void)
{
    return s_code;
}

int aos_i18n_count(void)
{
    return s_system.count;
}

int aos_i18n_app_count(void)
{
    return s_app.count;
}

void aos_i18n_app_load(const char *app_id)
{
    s_appc = &s_none;
    if (!app_id || strcmp(s_code, BASE_CODE) == 0) {
        return;
    }
    /* already loaded for this app, still alive: the same strings, the same
     * addresses */
    int fr = -1, old = 0;
    for (int i = 0; i < APP_CATS; i++) {
        if (s_cats[i].id[0] && !strcmp(s_cats[i].id, app_id)) {
            s_cats[i].used = ++s_cat_tick;
            s_appc = &s_cats[i].cat;
            return;
        }
        if (!s_cats[i].id[0] && fr < 0) fr = i;
        if (s_cats[i].used < s_cats[old].used) old = i;
    }
    if (fr < 0) {
        /* more apps alive than slots: the one unused longest goes */
        aos_hal_log("i18n", "catalogue for %s dropped (%d apps alive)", s_cats[old].id, APP_CATS);
        catalog_free(&s_cats[old].cat);
        s_cats[old].id[0] = 0;
        fr = old;
    }
    char file[AOS_LANG_CODE_MAX + 64];
    snprintf(file, sizeof(file), "%s.lang", app_id);
    snprintf(s_cats[fr].id, sizeof s_cats[fr].id, "%s", app_id);
    s_cats[fr].used = ++s_cat_tick;
    if (catalog_load(&s_cats[fr].cat, s_code, file)) {
        aos_hal_log("i18n", "catalogue for %s: %d strings", app_id, s_cats[fr].cat.count);
    }
    s_appc = &s_cats[fr].cat;
}

/* The front has no app now: its catalogue stays, for when it comes back */
void aos_i18n_app_unload(void)
{
    s_appc = &s_none;
}

size_t aos_ui_mem_lang(void)
{
    size_t n = s_system.bytes;
    for (int i = 0; i < APP_CATS; i++) n += s_cats[i].cat.bytes;
    return n;
}

void aos_i18n_app_forget(const char *app_id)
{
    for (int i = 0; i < APP_CATS; i++)
        if (app_id && s_cats[i].id[0] && !strcmp(s_cats[i].id, app_id)) {
            if (s_appc == &s_cats[i].cat) s_appc = &s_none;
            catalog_free(&s_cats[i].cat);
            s_cats[i].id[0] = 0;
        }
}

static void forget_all(void)
{
    s_appc = &s_none;
    for (int i = 0; i < APP_CATS; i++) { catalog_free(&s_cats[i].cat); s_cats[i].id[0] = 0; }
}

static bool set_lang(const char *code, bool save);

bool aos_i18n_set(const char *code)
{
    return set_lang(code, true);
}

static bool set_lang(const char *code, bool save)
{
    if (!code || !*code) {
        return false;
    }

    if (strcmp(code, BASE_CODE) == 0) {
        forget_all();
        catalog_free(&s_system);
        snprintf(s_code, sizeof(s_code), "%s", BASE_CODE);
        if (save) aos_hal_pref_set_str(PREF_KEY, BASE_CODE);
        aos_hal_log("i18n", "language: es (source, no pack)");
        return true;
    }

    catalog_t fresh = { 0 };
    const char *where = "";
    char *blob = merged_blob(code, SYSTEM_CATALOG, &where);
    if (!blob || !catalog_parse(&fresh, blob, SYSTEM_CATALOG)) {
        aos_hal_log("i18n", "no %s catalogue on the card nor in the firmware; staying on %s", code, s_code);
        return false;
    }

    /* Only now that the new catalog is in hand do we drop the old one, so a
     * half-readable pack cannot leave the UI with no strings at all. */
    forget_all();
    catalog_free(&s_system);
    s_system = fresh;
    snprintf(s_code, sizeof(s_code), "%s", code);
    if (save) aos_hal_pref_set_str(PREF_KEY, s_code);
    aos_hal_log("i18n", "language: %s, %d strings (%s)", s_code, s_system.count, where);
    return true;
}

void aos_i18n_init(void)
{
    char saved[AOS_LANG_CODE_MAX] = { 0 };
    if (!aos_hal_pref_get_str(PREF_KEY, saved, sizeof(saved)) || !saved[0]) {
        return;                         /* never chosen: Spanish, nothing to do */
    }
    if (strcmp(saved, BASE_CODE) == 0) {
        return;
    }
    if (!aos_i18n_set(saved)) {
        /* The card with the pack on it may simply not be in the slot, or the
         * language is one the firmware no longer carries (German, since
         * 2026-11-29: it comes from the Store). Keep the preference so the
         * language comes back when it is there, and run meanwhile in the
         * firmware's English, closer to most than the Spanish source. */
        if (strcmp(saved, "en") && set_lang("en", false)) {
            aos_hal_log("i18n", "pack '%s' not available, in English until it is", saved);
        } else {
            aos_hal_log("i18n", "pack '%s' not available, starting in es", saved);
        }
    }
}

/* A language's own name by its code, for a pack with no meta.txt: the
 * Store installs only lang/<code>/_*.lang (aos_store.c, sys_allowed), so a
 * language it brings would otherwise show up in Settings as "pt". */
static const char *native_name(const char *code)
{
    /* only scripts the interface's fonts draw (Latin, Greek: aos_fonts) */
    static const char *const N[][2] = {
        { "en", "English" }, { "de", "Deutsch" }, { "pt", "Português (Brasil)" }, { "fr", "Français" },
        { "it", "Italiano" }, { "ca", "Català" }, { "gl", "Galego" }, { "eu", "Euskara" },
        { "nl", "Nederlands" }, { "pl", "Polski" }, { "cs", "Čeština" }, { "sk", "Slovenčina" },
        { "ro", "Română" }, { "hu", "Magyar" }, { "sv", "Svenska" }, { "da", "Dansk" },
        { "nb", "Norsk" }, { "fi", "Suomi" }, { "tr", "Türkçe" }, { "el", "Ελληνικά" },
        { "hr", "Hrvatski" }, { "sl", "Slovenščina" }, { "lt", "Lietuvių" }, { "lv", "Latviešu" },
        { "et", "Eesti" }, { "id", "Bahasa Indonesia" }, { "ms", "Bahasa Melayu" },
    };
    for (size_t i = 0; i < sizeof N / sizeof N[0]; i++)
        if (!strcmp(N[i][0], code)) return N[i][1];
    return NULL;
}

/* Reads the display name out of a pack's meta.txt. Falls back to the
 * language's own name when the firmware knows it, then to the directory
 * name, so a pack with a broken meta is still selectable. */
static void read_meta_name(const char *code, char *out, size_t len)
{
    const char *own = native_name(code);
    aos_fmt_cut(out, len, "%s", own ? own : code);

    char path[192];
    pack_path(path, sizeof(path), code, META_FILE);
    FILE *f = fopen(path, "r");
    if (!f) {
        return;
    }
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "name=", 5) != 0) {
            continue;
        }
        char *v = line + 5;
        v[strcspn(v, "\r\n")] = '\0';
        if (*v) {
            /* A precision and not a bare "%s": meta.txt comes from the card,
             * that is, from outside, and a long line has to be clipped. With
             * "%s" snprintf would clip it anyway, but
             * -Werror=format-truncation rejects that, and it is right to ask
             * for the limit to be written down. */
            snprintf(out, len, "%.*s", (int)len - 1, v);
        }
        break;
    }
    fclose(f);
}

/* Counts the *.lang files in a pack other than the system one. */
static int count_app_catalogs(const char *code)
{
    char dir[192];
    aos_fmt_cut(dir, sizeof(dir), "%s/%s", aos_hal_path_lang(), code);
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    int n = 0;
    const struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l > 5 && strcmp(e->d_name + l - 5, ".lang") == 0 &&
            strcmp(e->d_name, SYSTEM_CATALOG) != 0) {
            n++;
        }
    }
    closedir(d);
    return n;
}

/* Adds the embedded languages the card has not already provided.
 *
 * They are compared by code and the card's wins, as in catalog_load(): if both
 * are present, the list has to show the one that will really be loaded, not
 * both. */
static int scan_add_embedded(aos_lang_t *out, int max, int n)
{
    for (int i = 0; i < aos_lang_pack_count && n < max; i++) {
        const aos_lang_pack_t *p = &aos_lang_packs[i];
        if (strcmp(p->code, BASE_CODE) == 0) {
            continue;               /* the source language is not embedded */
        }
        bool ya = false;
        for (int j = 0; j < n; j++) {
            if (strcmp(out[j].code, p->code) == 0) {
                ya = true;
                break;
            }
        }
        if (ya) {
            continue;
        }
        snprintf(out[n].code, sizeof(out[n].code), "%s", p->code);
        snprintf(out[n].name, sizeof(out[n].name), "%s", p->name);
        out[n].strings = p->strings;
        out[n].apps = p->apps;
        out[n].origin = AOS_LANG_EMBEDDED;
        n++;
    }
    return n;
}

int aos_i18n_scan(aos_lang_t *out, int max)
{
    if (!out || max < 1) {
        return 0;
    }

    /* Entry 0 is always Spanish. It is not a pack and cannot be missing: it is
     * the language the code is written in. */
    int n = 0;
    snprintf(out[n].code, sizeof(out[n].code), "%s", BASE_CODE);
    snprintf(out[n].name, sizeof(out[n].name), "%s", _("Español"));
    out[n].strings = 0;
    out[n].apps = 0;
    out[n].origin = AOS_LANG_SOURCE;
    n++;

    DIR *d = opendir(aos_hal_path_lang());
    if (!d) {
        return scan_add_embedded(out, max, n);  /* with no card the firmware's are left */
    }

    const struct dirent *e;
    while (n < max && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= AOS_LANG_CODE_MAX) {
            continue;
        }
        if (strcmp(e->d_name, BASE_CODE) == 0) {
            continue;                   /* a pack cannot shadow the source */
        }

        /* A directory holding a readable system catalog is a pack. Testing for
         * the file rather than trusting dirent.d_type keeps this working the
         * same on FATFS and on the simulator's real filesystem. */
        char probe[192];
        pack_path(probe, sizeof(probe), e->d_name, SYSTEM_CATALOG);
        struct stat st;
        if (stat(probe, &st) != 0 || st.st_size <= 0) {
            continue;
        }

        aos_fmt_cut(out[n].code, sizeof(out[n].code), "%s", e->d_name);
        read_meta_name(e->d_name, out[n].name, sizeof(out[n].name));
        out[n].apps = count_app_catalogs(e->d_name);

        /* Counts the lines that really are a pair: with a tab and not starting
         * with '#'. Counting the line breaks outright is cheaper but gives a
         * number that means nothing -1092 for 355 strings, because the
         * template carries a "#: file:line" comment per entry- and a number
         * that means nothing on a screen is worse than none. */
        char *blob = slurp(probe, NULL);
        int pairs = 0;
        if (blob) {
            const char *line = blob;
            while (line && *line) {
                const char *nl = strchr(line, '\n');
                if (*line != '#' && *line != '\n' && *line != '\r') {
                    const char *tab = strchr(line, '\t');
                    if (tab && (!nl || tab < nl)) {
                        pairs++;
                    }
                }
                line = nl ? nl + 1 : NULL;
            }
            free(blob);
        }
        out[n].strings = pairs;
        out[n].origin = AOS_LANG_CARD;
        n++;
    }
    closedir(d);
    return scan_add_embedded(out, max, n);
}
