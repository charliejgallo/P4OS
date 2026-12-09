/*
 * P4OS - The Tienda's service. See aos_store.h and docs/plan/TIENDA.md.
 *
 * An install, in order (the same steps as tools/store_cli.py, whose header
 * spells them out):
 *
 *  1. The catalogue's line against this firmware: the ABI and fw_min.
 *  2. The package downloaded to apps/.store/tmp, its size and SHA-256 the
 *     catalogue's (aos_fetch does both).
 *  3. The package opened: a zip without compression, a p4app.json that
 *     agrees with the catalogue, every path one a package may write and not
 *     another package's, every file copied out to apps/.store/tmp with the
 *     hash p4app.json gives it. On the board, every .so asked whether it
 *     would load here (aos_dynapp_check), without loading it.
 *  4. The packs it needs and the extras asked for, to apps/.store/tmp too;
 *     a part the card already has with the right hash is not downloaded.
 *  Nothing of the installed app has been touched so far: any failure up to
 *  here leaves the card as it was.
 *  5. The app off the launcher, the files moved to their places, the old
 *     version's files and packs that the new one does not have deleted.
 *  6. The receipt, written last. Then the app registered again.
 *
 * Memory: the catalogue's text, the tables, the block and the thread's stack
 * are PSRAM. cJSON's nodes are the C library's malloc: a line of the
 * catalogue or a receipt at a time, a few kilobytes for a moment, never the
 * whole catalogue as a tree.
 */
#include "aos_store.h"
#include "aos_fetch.h"
#include "aos_backup.h"
#include "aos_hal.h"
#include "cJSON.h"

/* the one thing of the shell this service calls (aos_ui.h): declared here so
 * the service builds without LVGL (tests/store_fw_host) */
void aos_ui_request_icons(void);

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef AOS_STORE_ABI
  #include "aos_app.h"
  #define AOS_STORE_ABI AOS_ABI_VERSION
#endif

#ifdef AOS_SIM
  /* the simulator's network is the Mac's: there is no "away" to tell from home */
  static bool net_trusted(void) { return true; }
  #define BIG_ALLOC(n)  calloc(1, (n))
  /* the simulator links its apps in: nothing to check, load or unload */
  static int  dyn_check(const char *path, char *missing, size_t n) { (void)path; if (missing && n) missing[0] = 0; return 0; }
  static void dyn_unload(const char *so) { (void)so; }
  static bool dyn_load(const char *so) { (void)so; return true; }
#else
  #include "sdkconfig.h"
  #include "esp_heap_caps.h"
  #include "aos_dynapp.h"
  #include "aos_access.h"
  static bool net_trusted(void) { return aos_access_here_trusted(); }
  #define BIG_ALLOC(n)  heap_caps_calloc(1, (n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
  static int  dyn_check(const char *path, char *missing, size_t n) { return aos_dynapp_check(path, missing, n); }
  static void dyn_unload(const char *so) { aos_dynapp_unload_file(so); }
  static bool dyn_load(const char *so) { return aos_dynapp_load(so); }
#endif

#define TAG             "store"
#define SCHEMA          1
#define DIR_STORE       "apps/.store"
#define DIR_TMP         "apps/.store/tmp"
#define DIR_IN          "apps/.store/in"        /* a package handed in, until its turn */
#define PROBE_FILE      "apps/.store/probe.ndjson"
#define SRC_MAX         AOS_STORE_SOURCES_MAX
#define CATALOG_FILE    "apps/.store/catalog.ndjson"
#define CATALOG_MAX     (1024 * 1024)
#define APPS_MAX        256
#define JSON_MAX        (128 * 1024)    /* a receipt or a p4app.json */
#define ZIP_ENTRIES     96
#define PATH_MAX_       160             /* a path of the card, from its root */
#define FULL_MAX        224             /* with the mount point in front */
#define BLOCK           (64 * 1024)
#define QUEUE           96              /* a backup's whole list of apps asked for at once (aos_backup.h) */
#define STACK           (12 * 1024)

/* ---- state ----------------------------------------------------------------- */

typedef struct {
    aos_store_app_t pub;
    char pkg_sha[65];
    char so_sha[65];
    char sys_path[72];      /* a part of the system: the first of its files, to tell whether it is there */
} app_t;

enum { J_REFRESH = 1, J_INSTALL, J_REMOVE, J_ADOPT, J_PROBE, J_ADD, J_UNSOURCE, J_SIDELOAD, J_FIRMWARE, J_REPLACE };

typedef struct {
    int  kind;
    char file[32];
    char packs[208];        /* the packs asked for; or the job's own argument: an address, a path */
} job_t;

/* A source: an address a catalogue is read from. The first is the official
 * one; the others are the person's, added at the board (aos_store.h). */
typedef struct {
    char url[200];
    char name[40], home[160], base[200], release[28];
    int  apps, skipped;
    bool loaded;
} src_t;

static void   *s_lock;
static bool    s_inited;
static char   *s_cat;               /* the catalogue's text */
static size_t  s_cat_len;
static app_t  *s_apps;
static int     s_n;
/* The tables are PSRAM (docs/MEMORY.md): none is touched from an interrupt
 * or with the flash's cache off, and together they are ~12 KB. */
AOS_BSS_PSRAM static src_t   s_src[SRC_MAX];
static int     s_nsrc = 1;
AOS_BSS_PSRAM static char    s_url[200];          /* the first source's address when not the official one */
static bool    s_dev;               /* developer mode: http:// and another first source */
AOS_BSS_PSRAM static aos_store_probe_t s_probe;
AOS_BSS_PSRAM static char    s_proposal[200];     /* a source the portal asked for: the board decides */
/* the firmware the official catalogue offers for this board, "" in 'ver' when none */
AOS_BSS_PSRAM static struct { char ver[28], url[200], sha[65]; uint32_t size; } s_fw;
static bool    s_fw_ready;          /* written to the other slot in this run */
AOS_BSS_PSRAM static job_t   s_queue[QUEUE];
static int     s_qn;
static bool    s_running, s_cancel;
AOS_BSS_PSRAM static aos_store_status_t s_st;
static int     s_shot_nbad;         /* pictures that could not be had (below) */

static void lock(void)   { aos_hal_mutex_lock(s_lock); }
static void unlock(void) { aos_hal_mutex_unlock(s_lock); }

/* ---- small things ---------------------------------------------------------- */

/* How something failed: 'why' is a line for the log, in English as the log
 * is; 'kind' is what the screen says, in the person's language. */
typedef struct { char why[160]; int kind; } err_t;

static bool fail(err_t *e, int kind, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static bool fail(err_t *e, int kind, const char *fmt, ...)
{
    va_list ap;
    e->kind = kind;
    va_start(ap, fmt);
    vsnprintf(e->why, sizeof e->why, fmt, ap);
    va_end(ap);
    return false;
}

static void step(const char *what)
{
    lock();
    snprintf(s_st.step, sizeof s_st.step, "%s", what);
    s_st.got = s_st.total = 0;
    unlock();
}

/* A path of the card as one of the file system. */
static const char *full(char out[FULL_MAX], const char *rel)
{
    const char *root = aos_hal_path_sd_root();
    snprintf(out, FULL_MAX, "%s/%s", root ? root : ".", rel);
    return out;
}

static void make_dirs(const char *rel)
{
    char f[FULL_MAX];
    full(f, rel);
    const char *root = aos_hal_path_sd_root();
    for (char *p = f + (root ? strlen(root) : 1) + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(f, 0755);
            *p = '/';
        }
    }
}

static bool exists(const char *rel, uint32_t *size)
{
    char f[FULL_MAX];
    struct stat st;
    if (stat(full(f, rel), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (size) *size = (uint32_t)st.st_size;
    return true;
}

static void del(const char *rel)
{
    char f[FULL_MAX];
    remove(full(f, rel));
}

static bool move(const char *from, const char *to)
{
    char a[FULL_MAX], b[FULL_MAX];
    make_dirs(to);
    remove(full(b, to));            /* FAT's rename does not replace */
    return rename(full(a, from), b) == 0;
}

static void hex(const uint8_t in[32], char out[65])
{
    for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", in[i]);
}

/* The SHA-256 of bytes [off, off+size) of a file, or of all of it with
 * size 0 and off 0. 'copy_to', when not NULL, gets the same bytes. */
static bool hash_range(const char *rel, uint32_t off, uint32_t size, bool whole, const char *copy_to, char out[65])
{
    char f[FULL_MAX];
    int in = open(full(f, rel), O_RDONLY);
    if (in < 0) return false;
    int dst = -1;
    if (copy_to) {
        make_dirs(copy_to);
        dst = open(full(f, copy_to), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (dst < 0) { close(in); return false; }
    }
    uint8_t *buf = aos_hal_io_alloc(BLOCK);
    aos_hal_sha256_ctx_t *h = buf ? aos_hal_sha256_begin() : NULL;
    bool ok = h != NULL && lseek(in, (off_t)off, SEEK_SET) == (off_t)off;
    uint32_t left = size;
    while (ok && (whole || left)) {
        int want = whole || left > BLOCK ? BLOCK : (int)left;
        int n = (int)read(in, buf, (size_t)want);
        if (n < 0 || (n == 0 && !whole)) { ok = false; break; }
        if (n == 0) break;
        aos_hal_sha256_update(h, buf, (size_t)n);
        if (dst >= 0 && write(dst, buf, (size_t)n) != n) { ok = false; break; }
        left -= whole ? 0 : (uint32_t)n;
    }
    uint8_t d[32];
    if (h) aos_hal_sha256_end(h, d);
    if (ok) hex(d, out);
    if (buf) aos_hal_io_free(buf);
    close(in);
    if (dst >= 0) close(dst);
    return ok;
}

static bool file_sha(const char *rel, char out[65])
{
    return hash_range(rel, 0, 0, true, NULL, out);
}

/* A whole small file, NUL-terminated, in PSRAM; NULL when it is not there
 * or is larger than max. */
static char *slurp(const char *rel, size_t max, size_t *len)
{
    char f[FULL_MAX];
    FILE *fp = fopen(full(f, rel), "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *buf = (n >= 0 && (size_t)n <= max) ? BIG_ALLOC((size_t)n + 1) : NULL;
    if (buf && fread(buf, 1, (size_t)n, fp) != (size_t)n) { free(buf); buf = NULL; }
    fclose(fp);
    if (buf && len) *len = (size_t)n;
    return buf;
}

static bool spit(const char *rel, const char *text)
{
    char tmp[PATH_MAX_ + 8], f[FULL_MAX];
    snprintf(tmp, sizeof tmp, "%.*s.part", PATH_MAX_ - 1, rel);
    make_dirs(tmp);
    FILE *fp = fopen(full(f, tmp), "wb");
    if (!fp) return false;
    size_t n = strlen(text);
    bool ok = fwrite(text, 1, n, fp) == n;
    ok = fclose(fp) == 0 && ok;
    return ok && move(tmp, rel);
}

static const char *jstr(const cJSON *o, const char *key)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(o, key));
    return s ? s : "";
}

static uint32_t jnum(const cJSON *o, const char *key)
{
    const cJSON *n = cJSON_GetObjectItem(o, key);
    return cJSON_IsNumber(n) && n->valuedouble >= 0 ? (uint32_t)n->valuedouble : 0;
}

/* "v0.29.0-5-gefef5a5", "0.31.0" -> 0x001D00 and such, to compare; -1 when
 * there is no version in it (the simulator's "sim"): not one to refuse by. */
static int32_t version_of(const char *v)
{
    while (*v && !isdigit((unsigned char)*v)) v++;
    int a = 0, b = 0, c = 0;
    if (sscanf(v, "%d.%d.%d", &a, &b, &c) < 2) return -1;
    return (a & 0xFF) << 16 | (b & 0xFF) << 8 | (c & 0xFF);
}

/* Which kind of board this firmware was built for: the name of its profile,
 * which is also in the name of its image in a release (p4os-<profile>.bin).
 * The two differ in the chip revision they start at. */
static const char *fw_profile(void)
{
#ifdef AOS_SIM
    const char *p = getenv("P4_PROFILE");
    return p && p[0] ? p : "rev1_3";
#elif defined(CONFIG_ESP32P4_REV_MIN_300)
    return "rev3_x";
#else
    return "rev1_3";
#endif
}

/* Whether the release 'offered' is newer than the firmware 'running', whose
 * version is what git describe said when it was built: "v0.30.0" is the
 * release itself, "v0.30.0-4-g1a2b3c4" (and "-dirty") is that release and
 * some commits more, and "v0.30.0-tienda.2" is a test tag BEFORE it - so
 * the release is newer than its own test tags, and not than a build made
 * after it. Between two test tags of one release there is no order to read
 * from their names: one is "newer" than the other either way, which is what
 * a test wants; only the tag that is running is not newer than itself. */
static bool fw_newer(const char *offered, const char *running)
{
    int32_t want = version_of(offered), have = version_of(running);
    if (want < 0 || have < 0) return false;
    if (want != have) return want > have;
    /* the very tag that is running, or a build made some commits after it:
     * a test catalogue offers a test tag, and the board that runs it must
     * not be offered itself */
    size_t ol = strlen(offered);
    if (!strncmp(running, offered, ol)) {
        const char *t = running + ol;
        if (!t[0]) return false;
        const char *q = t + 1;
        while (isdigit((unsigned char)*q)) q++;
        if (t[0] == '-' && q > t + 1 && q[0] == '-' && q[1] == 'g') return false;
    }
    const char *r = running;
    while (*r && !isdigit((unsigned char)*r)) r++;
    while (*r && (isdigit((unsigned char)*r) || *r == '.')) r++;
    /* what follows x.y.z: nothing, "-N-g<hash>" of a later build, or a test tag's word */
    if (r[0] != '-') return false;
    const char *q = r + 1;
    while (isdigit((unsigned char)*q)) q++;
    bool later = q > r + 1 && q[0] == '-' && q[1] == 'g';
    return !later;
}

static bool fw_fits(const char *fw_min)
{
    int32_t have = version_of(aos_hal_firmware_version()), need = version_of(fw_min);
    return have < 0 || need < 0 || have >= need;
}

/* ---- what a package may write ---------------------------------------------- */

static bool name_ok(const char *s, size_t n, const char *also)
{
    if (!n) return false;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)s[i]) && !strchr(also, s[i])) return false;
    return true;
}

static bool ends(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    return a > b && !strcmp(s + a - b, tail);
}

/* apps/<file>.so, apps/<folder>/<module>.so, web/<page>.js|.mjs,
 * lang/<code>/<name>.lang - and nothing else. */
static bool allowed(const char *path, const char *file)
{
    if (strlen(path) >= PATH_MAX_ - 8 || strstr(path, "..") || strchr(path, '\\') || strstr(path, "//")) return false;
    const char *a = strchr(path, '/');
    if (!a) return false;
    const char *b = strchr(a + 1, '/');
    if (b && strchr(b + 1, '/')) return false;                  /* three levels at most */
    if (!strncmp(path, "apps/", 5)) {
        if (!b) {
            char own[48];
            snprintf(own, sizeof own, "%.31s.so", file);
            return !strcmp(a + 1, own);
        }
        return a[1] != '.' && name_ok(a + 1, (size_t)(b - a - 1), "_-") && ends(b + 1, ".so") &&
               name_ok(b + 1, strlen(b + 1), "_-.");
    }
    if (!strncmp(path, "web/", 4))
        return !b && (ends(a + 1, ".js") || ends(a + 1, ".mjs")) && name_ok(a + 1, strlen(a + 1), "_-.");
    if (!strncmp(path, "lang/", 5))
        return b && b - a - 1 == 2 && islower((unsigned char)a[1]) && islower((unsigned char)a[2]) &&
               ends(b + 1, ".lang") && name_ok(b + 1, strlen(b + 1), "_-.");
    return false;
}

/* Where a part of the system may put a file - the official source's own
 * (see "System parts" below): lang/<code>/_<name>.lang, the system's and
 * the portal's translations; fonts/<name>.pak, the colour emoji;
 * icons/<name>.pak, the HD icons (aos_icon_pack.h); zigbee/<name>.bin or
 * .txt, the Zigbee app's tables (the makers of radios, aos_154.c; what each
 * Tuya device is, aos_zigbee_tuya.c); tts/<lang>_<name>.bin, the voices
 * the board speaks with (aos_tts.c, as the Android sources name them:
 * "es-ES_ta.bin", since 0.39.0); and
 * firmware/<name>.bin, the radio's firmware, which Settings installs. */
static bool sys_allowed(const char *path)
{
    if (strlen(path) >= sizeof(((app_t *)0)->sys_path) || strstr(path, "..") || strchr(path, '\\') || strstr(path, "//")) return false;
    const char *a = strchr(path, '/');
    if (!a) return false;
    const char *b = strchr(a + 1, '/');
    if (!strncmp(path, "lang/", 5))
        return b && b - a - 1 == 2 && islower((unsigned char)a[1]) && islower((unsigned char)a[2]) && !strchr(b + 1, '/') &&
               b[1] == '_' && ends(b + 1, ".lang") && name_ok(b + 1, strlen(b + 1), "_.");
    if (!strncmp(path, "fonts/", 6)) return !b && ends(a + 1, ".pak") && name_ok(a + 1, strlen(a + 1), "_.") && a[1] != '.';
    if (!strncmp(path, "zigbee/", 7))
        return !b && (ends(a + 1, ".bin") || ends(a + 1, ".txt")) && name_ok(a + 1, strlen(a + 1), "_.") && a[1] != '.';
    if (!strncmp(path, "icons/", 6)) return !b && ends(a + 1, ".pak") && name_ok(a + 1, strlen(a + 1), "_.") && a[1] != '.';
    if (!strncmp(path, "firmware/", 9)) return !b && ends(a + 1, ".bin") && name_ok(a + 1, strlen(a + 1), "_.") && a[1] != '.';
    if (!strncmp(path, "tts/", 4)) return !b && ends(a + 1, ".bin") && name_ok(a + 1, strlen(a + 1), "_-.") && a[1] != '.';
    return false;
}

static bool pack_name_ok(const char *s)
{
    return ends(s, ".pak") && name_ok(s, strlen(s), "_.") && strlen(s) < 64 && s[0] != '.';
}

static bool file_name_ok(const char *s)
{
    return s[0] && strlen(s) < 32 && name_ok(s, strlen(s), "_-");
}

/* ---- receipts -------------------------------------------------------------- */

static cJSON *receipt_read(const char *file)
{
    char rel[PATH_MAX_];
    snprintf(rel, sizeof rel, DIR_STORE "/%.31s.json", file);
    char *text = slurp(rel, JSON_MAX, NULL);
    cJSON *r = text ? cJSON_Parse(text) : NULL;
    free(text);
    return r;
}

/* What the other packages on the card own: every file and every pack's
 * part, by path ("apps/x_p4.pak" for a part), with its package. Read once
 * for an install (owners_load) and asked for each of its files: asking the
 * receipts again for each file read and parsed all of them (about a
 * hundred) per file, 5 s for Billar's 6 files and 12 s for the Serial
 * Plotter's 12 on the board (2026-12-01). */
static cJSON *owners_load(const char *mine)
{
    cJSON *own = cJSON_CreateObject();
    char d[FULL_MAX];
    DIR *dir = own ? opendir(full(d, DIR_STORE)) : NULL;
    if (!dir) return own;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (!ends(de->d_name, ".json")) continue;
        char file[32];
        snprintf(file, sizeof file, "%.*s", (int)(strlen(de->d_name) - 5 < 31 ? strlen(de->d_name) - 5 : 31), de->d_name);
        if (!strcmp(file, mine)) continue;
        cJSON *r = receipt_read(file);
        const cJSON *f, *p, *part;
        cJSON_ArrayForEach(f, cJSON_GetObjectItem(r, "files"))
            if (!cJSON_GetObjectItemCaseSensitive(own, jstr(f, "path"))) cJSON_AddStringToObject(own, jstr(f, "path"), file);
        cJSON_ArrayForEach(p, cJSON_GetObjectItem(r, "packs"))
            cJSON_ArrayForEach(part, cJSON_GetObjectItem(p, "parts")) {
                char rel[PATH_MAX_];
                snprintf(rel, sizeof rel, "apps/%.80s", jstr(part, "name"));
                if (!cJSON_GetObjectItemCaseSensitive(own, rel)) cJSON_AddStringToObject(own, rel, file);
            }
        cJSON_Delete(r);
    }
    closedir(dir);
    return own;
}

/* Whether 'path' is a file (or a pack's part) of a package other than
 * the one 'own' was loaded for: its name goes to 'owner'. */
static bool owned_by_other(const cJSON *own, const char *path, char owner[32])
{
    const cJSON *o = own ? cJSON_GetObjectItemCaseSensitive(own, path) : NULL;
    if (!cJSON_IsString(o)) return false;
    snprintf(owner, 32, "%s", o->valuestring);
    return true;
}

/* ---- the catalogue --------------------------------------------------------- */

/* An app's state from its receipt and the card, with the lock held. */
static void state_of(app_t *a)
{
    {
        a->pub.have[0] = 0;
        char so[PATH_MAX_], off[PATH_MAX_];
        snprintf(so, sizeof so, "apps/%s.so", a->pub.file);
        snprintf(off, sizeof off, "apps/%s.so.off", a->pub.file);
        bool there = exists(a->pub.system ? a->sys_path : so, NULL);
        cJSON *r = receipt_read(a->pub.file);
        if (r) {
            snprintf(a->pub.have, sizeof a->pub.have, "%s", jstr(r, "ver"));
            a->pub.state = !strcmp(jstr(r, "pkg_sha256"), a->pkg_sha) ? AOS_STORE_INSTALLED : AOS_STORE_UPDATE;
            cJSON_Delete(r);
        } else {
            a->pub.state = there ? AOS_STORE_BY_HAND : AOS_STORE_ABSENT;
        }
        /* the loader set it aside: whatever the receipt says, it is not running */
        if (!a->pub.system && !there && exists(off, NULL)) a->pub.state = AOS_STORE_SET_ASIDE;
    }
}

/* Whether a source lists 'file' (with the lock held) */
static bool listed_app(const char *file)
{
    for (int i = 0; i < s_n; i++)
        if (s_apps[i].pub.src >= 0 && !strcmp(s_apps[i].pub.file, file)) return true;
    return false;
}

/* Every app's, with the lock held: each a receipt read, ~95 of them. */
static void states(void)
{
    for (int i = 0; i < s_n; i++) state_of(&s_apps[i]);
}

/* Where a source's catalogue is kept on the card. */
static void src_file(int i, char out[PATH_MAX_])
{
    if (i == 0) {
        snprintf(out, PATH_MAX_, "%s", CATALOG_FILE);
        return;
    }
    uint32_t h = 2166136261u;
    for (const char *c = s_src[i].url; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
    snprintf(out, PATH_MAX_, DIR_STORE "/cat-%08x.ndjson", (unsigned)h);
}

/* Whether the file is a catalogue this firmware reads: its first line the
 * source's, of this schema, and every other line an object. How many apps
 * it lists, or -1 with why. 'source', when not NULL, gets the first line's
 * "source" printed (900 bytes). */
static int catalog_check(const char *rel, char *source, err_t *e)
{
    size_t len = 0;
    char *text = slurp(rel, CATALOG_MAX, &len);
    if (!text) { fail(e, AOS_STORE_E_CATALOG, "no catalogue there, or one over %d KB", CATALOG_MAX / 1024); return -1; }
    int n = -1;
    bool head = false, bad = false;
    for (size_t at = 0; at < len && !bad;) {
        size_t end = at;
        while (end < len && text[end] != '\n') end++;
        if (end > at) {
            cJSON *o = cJSON_ParseWithLength(text + at, end - at);
            if (!cJSON_IsObject(o)) { fail(e, AOS_STORE_E_CATALOG, "the catalogue does not read at byte %u", (unsigned)at); bad = true; }
            else if (!head) {
                head = true;
                n = 0;
                const cJSON *src = cJSON_GetObjectItem(o, "source");
                if (jnum(o, "schema") != SCHEMA) { fail(e, AOS_STORE_E_CATALOG, "a catalogue of another schema: update P4OS to read it"); bad = true; }
                else if (!jstr(src, "name")[0] || !jstr(o, "base")[0]) { fail(e, AOS_STORE_E_CATALOG, "a catalogue that does not say whose it is"); bad = true; }
                else if (source) {
                    char *js = cJSON_PrintUnformatted(src);
                    snprintf(source, 900, "%s", js ? js : "{}");
                    free(js);
                }
            } else n++;
            cJSON_Delete(o);
        }
        at = end + 1;
    }
    free(text);
    if (!bad && !head) { fail(e, AOS_STORE_E_CATALOG, "an empty catalogue"); bad = true; }
    return bad ? -1 : n;
}

/* What is on the card and no source lists, after the apps of the sources:
 * first what has a receipt (a package handed in, or an app whose source was
 * taken off), then every other .so of apps/. Each gets a line of its own in
 * the text, made here, with the little that is known of it. Returns the new
 * count. */
#define LOOSE_MAX   64
#define LOOSE_ROOM  (LOOSE_MAX * 512)

static int loose_apps(app_t *apps, int n, char *all, size_t *w, size_t cap)
{
    char d[FULL_MAX], rel[PATH_MAX_];
    int added = 0;
    for (int pass = 0; pass < 2; pass++) {
        const char *tail = pass ? ".so" : ".json";
        DIR *dir = opendir(full(d, pass ? "apps" : DIR_STORE));
        struct dirent *de;
        while (dir && (de = readdir(dir)) != NULL && n < APPS_MAX && added < LOOSE_MAX) {
            if (!ends(de->d_name, tail)) continue;
            char file[32];
            size_t len = strlen(de->d_name) - strlen(tail);
            if (len >= sizeof file) continue;
            memcpy(file, de->d_name, len);
            file[len] = 0;
            if (!file_name_ok(file)) continue;
            bool known = false;
            for (int k = 0; k < n && !known; k++) known = !strcmp(apps[k].pub.file, file);
            if (known) continue;
            cJSON *r = pass ? NULL : receipt_read(file);
            if (!pass && !r) continue;
            const cJSON *from = cJSON_GetObjectItem(r, "source"), *f;
            uint32_t size = 0;
            cJSON *o = cJSON_CreateObject(), *pkg = cJSON_CreateObject(), *name = NULL;
            cJSON_AddStringToObject(o, "file", file);
            if (r) {
                cJSON_AddStringToObject(o, "id", jstr(r, "id"));
                name = cJSON_Duplicate(cJSON_GetObjectItem(r, "name"), true);
                cJSON_AddStringToObject(o, "ver", jstr(r, "ver"));
                if (jstr(from, "catalog")[0]) cJSON_AddStringToObject(o, "from", jstr(from, "name"));
                cJSON_ArrayForEach(f, cJSON_GetObjectItem(r, "files")) size += jnum(f, "size");
            } else {
                snprintf(rel, sizeof rel, "apps/%s.so", file);
                exists(rel, &size);
            }
            if (!name) {
                name = cJSON_CreateObject();
                cJSON_AddStringToObject(name, "es", file);
            }
            cJSON_AddItemToObject(o, "name", name);
            cJSON_AddStringToObject(o, "local", r ? "pkg" : "hand");
            cJSON_AddNumberToObject(pkg, "installed", size);
            cJSON_AddItemToObject(o, "pkg", pkg);
            char *line = cJSON_PrintUnformatted(o);
            size_t ll = line ? strlen(line) : 0;
            if (ll && *w + ll + 2 < cap) {
                app_t *a = &apps[n++];
                memset(a, 0, sizeof *a);
                snprintf(a->pub.file, sizeof a->pub.file, "%s", file);
                snprintf(a->pub.id, sizeof a->pub.id, "%s", jstr(r, "id"));
                snprintf(a->pub.ver, sizeof a->pub.ver, "%s", jstr(r, "ver"));
                snprintf(a->pub.cat, sizeof a->pub.cat, "%s", jstr(r, "cat"));
                /* its own receipt's package: "installed", never "update" */
                snprintf(a->pkg_sha, sizeof a->pkg_sha, "%s", jstr(r, "pkg_sha256"));
                a->pub.fits = true;
                a->pub.src = -1;
                a->pub.origin = r ? AOS_STORE_LOOSE : AOS_STORE_HAND;
                a->pub.line_off = (uint32_t)*w;
                a->pub.line_len = (uint32_t)ll;
                memcpy(all + *w, line, ll);
                *w += ll;
                all[(*w)++] = '\n';
                added++;
            }
            free(line);
            cJSON_Delete(o);
            cJSON_Delete(r);
        }
        if (dir) closedir(dir);
    }
    return n;
}

/* Reads every source's catalogue from the card into one text: each source's
 * own first line, then the apps it lists that no source before it has. An
 * app's file and id are its own across sources - what the official source
 * lists cannot be replaced by another's, and between two others the first
 * added wins - and the one left out is said in the log. false, with why,
 * when no source has a catalogue yet; what was loaded stays. */
static bool catalog_load(err_t *e)
{
    char  *texts[SRC_MAX] = { 0 };
    size_t lens[SRC_MAX] = { 0 }, total = 0;
    char   rel[PATH_MAX_];
    int    nsrc;
    lock();
    nsrc = s_nsrc;
    unlock();
    for (int i = 0; i < nsrc; i++) {
        src_file(i, rel);
        texts[i] = slurp(rel, CATALOG_MAX, &lens[i]);
        total += lens[i] + 2;
    }
    app_t *apps = BIG_ALLOC(sizeof(app_t) * APPS_MAX);
    size_t cap = total + LOOSE_ROOM + 1;
    char *all = BIG_ALLOC(cap);
    src_t found[SRC_MAX];
    memset(found, 0, sizeof found);
    __typeof__(s_fw) fw_found;
    memset(&fw_found, 0, sizeof fw_found);
    int n = 0, loaded = 0;
    size_t w = 0;
    for (int i = 0; i < nsrc && apps && all; i++) {
        bool head = false;
        char news[28] = "";         /* this source's newest release with apps of its own */
        for (size_t at = 0; texts[i] && at < lens[i];) {
            size_t end = at;
            while (end < lens[i] && texts[i][end] != '\n') end++;
            cJSON *o = end > at ? cJSON_ParseWithLength(texts[i] + at, end - at) : NULL;
            bool keep = false;
            if (o && !head) {
                if (jnum(o, "schema") != SCHEMA) { cJSON_Delete(o); break; }
                const cJSON *src = cJSON_GetObjectItem(o, "source");
                snprintf(found[i].name, sizeof found[i].name, "%s", jstr(src, "name"));
                snprintf(found[i].home, sizeof found[i].home, "%s", jstr(src, "url"));
                snprintf(found[i].base, sizeof found[i].base, "%s", jstr(o, "base"));
                snprintf(found[i].release, sizeof found[i].release, "%s", jstr(o, "release"));
                snprintf(news, sizeof news, "%s", jstr(o, "news"));
                found[i].loaded = head = keep = true;
                if (i == 0) {
                    /* the system's firmware: the official source's to offer, and nobody else's */
                    const cJSON *fw = cJSON_GetObjectItem(o, "fw");
                    const cJSON *im = cJSON_GetObjectItem(cJSON_GetObjectItem(fw, "images"), fw_profile());
                    memset(&fw_found, 0, sizeof fw_found);
                    if (im && jnum(im, "size") && strlen(jstr(im, "sha256")) == 64 && jstr(im, "url")[0]) {
                        snprintf(fw_found.ver, sizeof fw_found.ver, "%s", jstr(fw, "ver"));
                        snprintf(fw_found.url, sizeof fw_found.url, "%s", jstr(im, "url"));
                        snprintf(fw_found.sha, sizeof fw_found.sha, "%s", jstr(im, "sha256"));
                        fw_found.size = jnum(im, "size");
                    }
                }
                loaded++;
            } else if (o && n < APPS_MAX && file_name_ok(jstr(o, "file"))) {
                const char *file = jstr(o, "file"), *id = jstr(o, "id");
                int theirs = -1;
                for (int k = 0; k < n && theirs < 0; k++)
                    if (!strcmp(apps[k].pub.file, file) || (id[0] && !strcmp(apps[k].pub.id, id))) theirs = apps[k].pub.src;
                if (theirs >= 0) {
                    found[i].skipped++;
                    aos_hal_log(TAG, "%s of %s is not offered: %s already lists it", file, found[i].name, found[theirs].name);
                } else if (cJSON_IsTrue(cJSON_GetObjectItem(o, "sys")) &&
                           (i != 0 || !sys_allowed(jstr(cJSON_GetArrayItem(cJSON_GetObjectItem(o, "files"), 0), "path")))) {
                    /* parts of the system are the official source's to offer, and nobody else's */
                    found[i].skipped++;
                    aos_hal_log(TAG, "%s of %s is not offered: a part of the system is the official source's", file, found[i].name);
                } else {
                    app_t *a = &apps[n++];
                    const cJSON *pkg = cJSON_GetObjectItem(o, "pkg");
                    memset(a, 0, sizeof *a);
                    a->pub.system = cJSON_IsTrue(cJSON_GetObjectItem(o, "sys"));
                    if (a->pub.system)
                        snprintf(a->sys_path, sizeof a->sys_path, "%s", jstr(cJSON_GetArrayItem(cJSON_GetObjectItem(o, "files"), 0), "path"));
                    snprintf(a->pub.file, sizeof a->pub.file, "%s", file);
                    snprintf(a->pub.id, sizeof a->pub.id, "%s", id);
                    snprintf(a->pub.ver, sizeof a->pub.ver, "%s", jstr(o, "ver"));
                    snprintf(a->pub.fw_min, sizeof a->pub.fw_min, "%s", jstr(o, "fw_min"));
                    snprintf(a->pub.cat, sizeof a->pub.cat, "%s", jstr(o, "cat"));
                    snprintf(a->pkg_sha, sizeof a->pkg_sha, "%s", jstr(pkg, "sha256"));
                    snprintf(a->so_sha, sizeof a->so_sha, "%s", jstr(pkg, "so_sha256"));
                    a->pub.fits = (a->pub.system || jnum(o, "abi") == AOS_STORE_ABI) && fw_fits(a->pub.fw_min);
                    a->pub.src = i;
                    a->pub.fresh = news[0] && !a->pub.system && !strcmp(jstr(o, "first"), news);
                    a->pub.line_off = (uint32_t)w;
                    a->pub.line_len = (uint32_t)(end - at);
                    found[i].apps++;
                    keep = true;
                }
            }
            if (keep) {
                memcpy(all + w, texts[i] + at, end - at);
                w += end - at;
                all[w++] = '\n';
            }
            cJSON_Delete(o);
            at = end + 1;
        }
    }
    for (int i = 0; i < nsrc; i++) free(texts[i]);
    if (apps && all && loaded) n = loose_apps(apps, n, all, &w, cap);
    if (!apps || !all || !loaded) {
        free(apps);
        free(all);
        return fail(e, apps && all ? AOS_STORE_E_CATALOG : AOS_STORE_E_MEMORY, "%s", apps && all ? "no catalogue yet" : "no memory for the catalogue");
    }
    all[w] = 0;

    lock();
    free(s_cat);
    free(s_apps);
    s_cat = all;
    s_cat_len = w;
    s_apps = apps;
    s_n = n;
    for (int i = 0; i < nsrc && i < s_nsrc; i++) {
        snprintf(found[i].url, sizeof found[i].url, "%.199s", s_src[i].url);
        s_src[i] = found[i];
    }
    snprintf(s_st.release, sizeof s_st.release, "%s", s_src[0].release);
    snprintf(s_st.source, sizeof s_st.source, "%s", s_src[0].name);
    s_fw = fw_found;
    s_st.apps = 0;
    for (int i = 0; i < n; i++) s_st.apps += apps[i].pub.src >= 0;
    s_shot_nbad = 0;
    states();
    unlock();
    return true;
}

/* The catalogue's line of a package, parsed; NULL when it is not there. */
static cJSON *entry_of(const char *file, app_t *copy)
{
    cJSON *o = NULL;
    lock();
    for (int i = 0; i < s_n && !o; i++) {
        if (!strcmp(s_apps[i].pub.file, file) || !strcmp(s_apps[i].pub.id, file)) {
            o = cJSON_ParseWithLength(s_cat + s_apps[i].pub.line_off, s_apps[i].pub.line_len);
            if (copy) *copy = s_apps[i];
        }
    }
    unlock();
    return o;
}

/* "v0.29.0/x.p4app" as an address, from where its source keeps its files. */
static void url_of(char *out, size_t n, const char *base, const char *rel)
{
    if (!strncmp(rel, "http://", 7) || !strncmp(rel, "https://", 8)) snprintf(out, n, "%s", rel);
    else snprintf(out, n, "%s%s", base, rel);
}

/* https always; http only for a developer, at home: a catalogue or a
 * package over http can be anybody's on a network that is not one's own. */
static bool url_allowed(const char *url, err_t *e)
{
    if (!strncmp(url, "https://", 8)) return true;
    if (strncmp(url, "http://", 7)) return fail(e, AOS_STORE_E_SOURCE, "not an http(s) address");
    if (!s_dev) return fail(e, AOS_STORE_E_SOURCE, "http:// is for developer mode (Tienda, Sources)");
    if (!net_trusted()) return fail(e, AOS_STORE_E_SOURCE, "http:// only on a trusted network");
    return true;
}

/* ---- downloads ------------------------------------------------------------- */

static void shots_reap(bool busy_too);

/* 'cap' is for a file whose size nobody published - a catalogue: it stops
 * the download as soon as the server announces more than that, or sends it,
 * so a source cannot fill the card with one. 0 is no limit: a package and a
 * pack come with their size, which aos_fetch holds them to. */
static bool download(const char *url, const char *rel, const char *sha, uint32_t size, uint32_t cap, err_t *e)
{
    char f[FULL_MAX];
    if (!url_allowed(url, e)) return false;
    /* -2 is every download taken. They are the pictures of the page the
     * person is on, a couple of seconds each: on the board, "Get" tapped
     * while Air Hockey's four pictures came failed there, and worked at the
     * second tap (2026-11-22, with Office too). So wait for one to end. */
    int id;
    for (int tries = 0; ; tries++) {
        /* the pictures' slots that ended go back first; after two seconds a
         * picture still coming gives its slot up too: a package or the
         * catalogue comes before a page's pictures, which ask again */
        lock();
        shots_reap(tries >= 10);
        unlock();
        id = aos_fetch_start(url, full(f, rel), sha, size);
        if (id != -2 || tries >= 100 || s_cancel) break;
        aos_hal_sleep_ms(200);
    }
    if (id <= 0) return fail(e, AOS_STORE_E_NETWORK, "could not start the download (%d)", id);
    aos_fetch_info_t in;
    bool over = false;
    for (;;) {
        aos_hal_sleep_ms(100);
        if (!aos_fetch_info(id, &in)) return fail(e, AOS_STORE_E_NETWORK, "the download went missing");
        if (in.state != AOS_FETCH_BUSY) break;
        if (cap && (in.got > cap || in.total > cap) && !over) {
            over = true;
            aos_fetch_cancel(id);
        }
        lock();
        s_st.got = in.got;
        s_st.total = in.total ? in.total : size;
        unlock();
        if (s_cancel) aos_fetch_cancel(id);
    }
    aos_fetch_release(id);
    if (cap && (in.got > cap || in.total > cap)) over = true;   /* it all came between two looks */
    if (over) {
        /* what arrived is of no use to a later try */
        char part[PATH_MAX_ + 8];
        snprintf(part, sizeof part, "%s.part", rel);
        del(part);
        del(rel);
        return fail(e, AOS_STORE_E_CATALOG, "it is over %u KB", (unsigned)(cap / 1024));
    }
    if (in.state == AOS_FETCH_DONE) return true;
    if (in.state == AOS_FETCH_CANCELLED) return fail(e, AOS_STORE_E_CANCELLED, "cancelled");
    int kind = in.status == 404 || in.status == 410 ? AOS_STORE_E_NOT_THERE :
               in.status == AOS_HTTP_ERR_SIN_HORA   ? AOS_STORE_E_CLOCK :
               in.status == AOS_HTTP_ERR_TLS        ? AOS_STORE_E_SERVER :
               in.status == AOS_FETCH_ERR_FILE      ? AOS_STORE_E_CARD :
               in.status == AOS_FETCH_ERR_HASH || in.status == AOS_FETCH_ERR_SIZE ? AOS_STORE_E_PACKAGE : AOS_STORE_E_NETWORK;
    /* the clock's failure hides behind the retries: its reason is in the text */
    if (in.status == AOS_FETCH_ERR_GAVE_UP && strstr(in.why, "no valid time")) kind = AOS_STORE_E_CLOCK;
    return fail(e, kind, "%.150s", in.why[0] ? in.why : "the download failed");
}

/* ---- the pictures of an app's page ----------------------------------------- */

#define DIR_SHOTS   "apps/.store/shots"
#define SHOTS_LIVE  2
#define SHOTS_BAD   16
#define SHOT_MAX    (512 * 1024)

AOS_BSS_PSRAM static struct { char name[72]; int id; } s_shot[SHOTS_LIVE];
AOS_BSS_PSRAM static char s_shot_bad[SHOTS_BAD][72];

/* The pictures' downloads whose page stopped asking: a slot was given back
 * only when the page asked for the same picture again, so leaving a page
 * while its pictures came kept the download slots (both of them, SLOTS in
 * aos_fetch.c) taken for good, and every package after it failed with "could
 * not start the download (-2)" (on the board, 2026-11-27, replacing the apps
 * copied by hand after Cielo's page). One that ended is let go here: done,
 * its file is on the card and found by name; failed, it is not tried again.
 * busy_too also stops the ones still coming. With the lock held. */
static void shots_reap(bool busy_too)
{
    for (int i = 0; i < SHOTS_LIVE; i++) {
        if (!s_shot[i].id) continue;
        aos_fetch_info_t in;
        bool known = aos_fetch_info(s_shot[i].id, &in);
        bool busy = known && in.state == AOS_FETCH_BUSY;
        if (busy && !busy_too) continue;
        bool done = known && in.state == AOS_FETCH_DONE && in.got <= SHOT_MAX;
        aos_fetch_release(s_shot[i].id);
        if (!done && !busy && s_shot_nbad < SHOTS_BAD)
            memcpy(s_shot_bad[s_shot_nbad++], s_shot[i].name, sizeof s_shot_bad[0]);   /* both 72 */
        s_shot[i].id = 0;
    }
}

int aos_store_shot(const char *url, char *path, size_t path_len)
{
    aos_store_init();
    if (!url || !aos_hal_path_sd_root()) return -1;
    const char *name = strrchr(url, '/');
    name = name ? name + 1 : url;
    if (!ends(name, ".jpg") || strlen(name) >= sizeof s_shot[0].name || !name_ok(name, strlen(name), "_-.") || name[0] == '.')
        return -1;
    char rel[PATH_MAX_], f[FULL_MAX], full_url[512];
    snprintf(rel, sizeof rel, DIR_SHOTS "/%s", name);
    full(f, rel);
    int result = 0;
    lock();
    shots_reap(false);          /* another page's that ended, so this one has a slot */
    int slot = -1, free_slot = -1;
    for (int i = 0; i < SHOTS_LIVE; i++) {
        if (s_shot[i].id && !strcmp(s_shot[i].name, name)) slot = i;
        if (!s_shot[i].id && free_slot < 0) free_slot = i;
    }
    if (slot >= 0) {
        aos_fetch_info_t in;
        bool known = aos_fetch_info(s_shot[slot].id, &in);
        /* a picture is a hundred KB: one that goes on and on is not kept */
        bool over = known && (in.got > SHOT_MAX || in.total > SHOT_MAX);
        if (known && in.state == AOS_FETCH_BUSY && !over) result = 0;
        else {
            result = known && in.state == AOS_FETCH_DONE && !over ? 1 : -1;
            aos_fetch_release(s_shot[slot].id);
            if (over) {
                char part[PATH_MAX_ + 8];
                snprintf(part, sizeof part, "%s.part", rel);
                del(part);
                del(rel);
            }
            s_shot[slot].id = 0;
            if (result < 0 && s_shot_nbad < SHOTS_BAD) snprintf(s_shot_bad[s_shot_nbad++], sizeof s_shot_bad[0], "%s", name);
        }
    } else if (exists(rel, NULL)) result = 1;
    else {
        for (int i = 0; i < s_shot_nbad; i++)
            if (!strcmp(s_shot_bad[i], name)) result = -1;
        if (result == 0 && free_slot >= 0) {
            err_t no;
            url_of(full_url, sizeof full_url, s_src[0].base, url);
            int id = url_allowed(full_url, &no) ? aos_fetch_start(full_url, f, NULL, 0) : -1;
            if (id <= 0) result = -1;
            if (id > 0) {
                s_shot[free_slot].id = id;
                snprintf(s_shot[free_slot].name, sizeof s_shot[0].name, "%s", name);
            }
        }
    }
    unlock();
    if (result == 1 && path) snprintf(path, path_len, "%s", f);
    return result;
}

/* ---- a zip without compression --------------------------------------------- */

typedef struct {
    char     name[PATH_MAX_];
    uint32_t off, size;         /* its bytes in the zip */
} zent_t;

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* The entries of the zip at 'rel' into 'ents' (ZIP_ENTRIES of them): how
 * many, or -1 with why. Every offset is checked against the file's size. */
static int zip_list(const char *rel, zent_t *ents, err_t *e)
{
    char f[FULL_MAX];
    FILE *fp = fopen(full(f, rel), "rb");
    if (!fp) { fail(e, AOS_STORE_E_PACKAGE, "the package cannot be opened"); return -1; }
    int n = -1;
    uint8_t *cd = NULL;
    fseek(fp, 0, SEEK_END);
    long flen = ftell(fp);
    uint8_t tail[1024];
    long tl = flen < (long)sizeof tail ? flen : (long)sizeof tail;
    if (tl < 22 || fseek(fp, flen - tl, SEEK_SET) != 0 || fread(tail, 1, (size_t)tl, fp) != (size_t)tl) {
        fail(e, AOS_STORE_E_PACKAGE, "not a package: too short");
        goto out;
    }
    long at = tl - 22;
    while (at >= 0 && le32(tail + at) != 0x06054b50) at--;
    if (at < 0) { fail(e, AOS_STORE_E_PACKAGE, "not a package: no zip directory"); goto out; }
    uint32_t count = le16(tail + at + 10), cdsize = le32(tail + at + 12), cdoff = le32(tail + at + 16);
    if (count == 0 || count > ZIP_ENTRIES || cdsize > 64 * 1024 || cdoff > (uint32_t)flen || cdsize > (uint32_t)flen - cdoff) {
        fail(e, AOS_STORE_E_PACKAGE, "not a package: %u files in it, %d at most", (unsigned)count, ZIP_ENTRIES);
        goto out;
    }
    cd = BIG_ALLOC(cdsize + 1);
    if (!cd || fseek(fp, (long)cdoff, SEEK_SET) != 0 || fread(cd, 1, cdsize, fp) != cdsize) {
        fail(e, AOS_STORE_E_PACKAGE, "the package's directory does not read");
        goto out;
    }
    uint32_t p = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (p + 46 > cdsize || le32(cd + p) != 0x02014b50) { fail(e, AOS_STORE_E_PACKAGE, "the package's directory is cut short"); goto out; }
        uint16_t flags = le16(cd + p + 8), method = le16(cd + p + 10);
        uint32_t csize = le32(cd + p + 20), usize = le32(cd + p + 24), local = le32(cd + p + 42);
        uint16_t nl = le16(cd + p + 28), xl = le16(cd + p + 30), cl = le16(cd + p + 32);
        if (p + 46 + nl > cdsize || nl == 0 || nl >= PATH_MAX_) { fail(e, AOS_STORE_E_PACKAGE, "a name in the package is too long"); goto out; }
        zent_t *z = &ents[i];
        memcpy(z->name, cd + p + 46, nl);
        z->name[nl] = 0;
        if (method != 0 || csize != usize || (flags & 1)) {
            fail(e, AOS_STORE_E_PACKAGE, "%.80s is compressed: a package is a zip without compression", z->name);
            goto out;
        }
        uint8_t lh[30];
        if (local > cdoff || fseek(fp, (long)local, SEEK_SET) != 0 || fread(lh, 1, 30, fp) != 30 || le32(lh) != 0x04034b50) {
            fail(e, AOS_STORE_E_PACKAGE, "%.80s is not where the package says", z->name);
            goto out;
        }
        z->off = local + 30 + le16(lh + 26) + le16(lh + 28);
        z->size = usize;
        if (z->off > cdoff || z->size > cdoff - z->off) { fail(e, AOS_STORE_E_PACKAGE, "%.80s runs past the package's end", z->name); goto out; }
        p += 46u + nl + xl + cl;
    }
    n = (int)count;
out:
    free(cd);
    fclose(fp);
    return n;
}

/* ---- install --------------------------------------------------------------- */

typedef struct {
    char     name[72];          /* "x_p4.pak.1" */
    char     sha[65];
    uint32_t size;
    bool     staged;            /* downloaded to tmp/, to be moved in */
} part_t;

#define PARTS_MAX 48

/* Whether 'name' is in the comma-separated list. */
static bool listed(const char *list, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = list; p && *p;) {
        const char *c = strchr(p, ',');
        size_t l = c ? (size_t)(c - p) : strlen(p);
        if (l == n && !strncmp(p, name, n)) return true;
        p = c ? c + 1 : NULL;
    }
    return false;
}

static void tmp_clean(bool keep_parts)
{
    char d[FULL_MAX], rel[PATH_MAX_];
    DIR *dir = opendir(full(d, DIR_TMP));
    if (!dir) return;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.') continue;
        /* a pack cut short is worth keeping: the next try goes on from it */
        if (keep_parts && ends(de->d_name, ".part")) continue;
        snprintf(rel, sizeof rel, DIR_TMP "/%.100s", de->d_name);
        del(rel);
    }
    closedir(dir);
}

/* 'entry' is the app's line of a catalogue (deleted here); 'local' the
 * package itself, on the card, when it was handed in and not listed. */
static bool install_core(cJSON *entry, app_t app, const char *local, const char *packs_arg, bool adopt, err_t *e)
{
    const char *file = app.pub.file;
    const cJSON *pkg = cJSON_GetObjectItem(entry, "pkg");
    src_t from = { .name = "local" };
    lock();
    if (app.pub.src >= 0 && app.pub.src < s_nsrc) from = s_src[app.pub.src];
    unlock();
    cJSON *old = receipt_read(file), *inside = NULL, *receipt = NULL, *own = NULL;
    zent_t *ents = BIG_ALLOC(sizeof(zent_t) * ZIP_ENTRIES);
    part_t *parts = BIG_ALLOC(sizeof(part_t) * PARTS_MAX);
    char *missing = BIG_ALLOC(1024);
    char rel[PATH_MAX_], tmp[PATH_MAX_], url[512], sha[65], owner[32];
    int nents = 0, nparts = 0;
    bool ok = false;

    if (!ents || !parts || !missing) { fail(e, AOS_STORE_E_MEMORY, "no memory"); goto out; }
    if (jnum(entry, "abi") != AOS_STORE_ABI) { fail(e, AOS_STORE_E_FIRMWARE, "built for ABI %u; this firmware's is %d", (unsigned)jnum(entry, "abi"), AOS_STORE_ABI); goto out; }
    if (!fw_fits(app.pub.fw_min)) { fail(e, AOS_STORE_E_FIRMWARE, "needs P4OS %s or newer", app.pub.fw_min); goto out; }

    /* 2. the package */
    step("downloading");
    tmp_clean(true);
    snprintf(tmp, sizeof tmp, DIR_TMP "/%s.p4app", file);
    make_dirs(tmp);
    if (local) {
        /* a copy: the file handed in is the person's */
        if (!hash_range(local, 0, 0, true, tmp, sha)) { fail(e, AOS_STORE_E_PACKAGE, "the package cannot be read"); goto out; }
    } else {
        url_of(url, sizeof url, from.base, jstr(pkg, "url"));
        /* its size is what stops a download that never ends */
        if (!jnum(pkg, "size")) { fail(e, AOS_STORE_E_CATALOG, "the catalogue does not say the package's size"); goto out; }
        if (!download(url, tmp, app.pkg_sha, jnum(pkg, "size"), 0, e)) goto out;
    }

    /* 3. opened, and every file out to tmp/ with its hash */
    step("checking");
    /* where an install's time goes, in one line at the end (2026-12-01:
     * "Update all" spent 12 to 15 s per app after a 3 s download, with
     * nothing in the log) */
    uint64_t t_chk = aos_hal_uptime_ms(), t_hash = 0, t_dyn = 0, t_list;
    nents = zip_list(tmp, ents, e);
    t_list = aos_hal_uptime_ms() - t_chk;
    if (nents < 0) goto out;
    int mi = -1;
    for (int i = 0; i < nents; i++)
        if (!strcmp(ents[i].name, "p4app.json")) mi = i;
    if (mi < 0 || ents[mi].size > JSON_MAX) { fail(e, AOS_STORE_E_PACKAGE, "no p4app.json in the package"); goto out; }
    {
        char f[FULL_MAX];
        char *text = BIG_ALLOC(ents[mi].size + 1);
        FILE *fp = text ? fopen(full(f, tmp), "rb") : NULL;
        if (fp && fseek(fp, (long)ents[mi].off, SEEK_SET) == 0 && fread(text, 1, ents[mi].size, fp) == ents[mi].size)
            inside = cJSON_Parse(text);
        if (fp) fclose(fp);
        free(text);
    }
    if (!inside) { fail(e, AOS_STORE_E_PACKAGE, "p4app.json does not read"); goto out; }
    if (strcmp(jstr(inside, "file"), file) || strcmp(jstr(inside, "id"), app.pub.id) || jnum(inside, "abi") != AOS_STORE_ABI) {
        fail(e, AOS_STORE_E_CATALOG, "the package says it is %.40s (%.40s), not what the catalogue lists", jstr(inside, "file"), jstr(inside, "id"));
        goto out;
    }
    const cJSON *files = cJSON_GetObjectItem(inside, "files"), *f;
    if (cJSON_GetArraySize(files) != nents - 1) { fail(e, AOS_STORE_E_PACKAGE, "the package's files are not the ones its p4app.json lists"); goto out; }
    bool has_so = false;
    int fi = 0;
    own = owners_load(file);
    cJSON_ArrayForEach(f, files) {
        const char *path = jstr(f, "path");
        int zi = -1;
        for (int i = 0; i < nents; i++)
            if (!strcmp(ents[i].name, path)) zi = i;
        if (zi < 0) { fail(e, AOS_STORE_E_PACKAGE, "the package's files are not the ones its p4app.json lists"); goto out; }
        if (!allowed(path, file)) { fail(e, AOS_STORE_E_RULES, "a package may not write %.100s", path); goto out; }
        if (owned_by_other(own, path, owner)) { fail(e, AOS_STORE_E_RULES, "%.90s belongs to %s, installed already", path, owner); goto out; }
        snprintf(tmp, sizeof tmp, DIR_TMP "/f%d", fi);
        snprintf(rel, sizeof rel, DIR_TMP "/%s.p4app", file);
        uint64_t t0 = aos_hal_uptime_ms();
        if (ents[zi].size != jnum(f, "size") || !hash_range(rel, ents[zi].off, ents[zi].size, false, tmp, sha) ||
            strcmp(sha, jstr(f, "sha256"))) {
            fail(e, AOS_STORE_E_PACKAGE, "%.100s is not what p4app.json says", path);
            goto out;
        }
        t_hash += aos_hal_uptime_ms() - t0;
        if (ends(path, ".so")) {
            char ff[FULL_MAX];
            t0 = aos_hal_uptime_ms();
            int miss = dyn_check(full(ff, tmp), missing, 1024);
            t_dyn += aos_hal_uptime_ms() - t0;
            bool main_so = !strchr(path + 5, '/');
            has_so = has_so || main_so;
            if (miss > 0) { fail(e, AOS_STORE_E_FIRMWARE, "needs a newer P4OS: this one lacks %.100s", missing); goto out; }
            if (miss == -1 || (miss == -2 && main_so)) { fail(e, AOS_STORE_E_FIRMWARE, "%.60s: %.80s", path, missing); goto out; }
        }
        fi++;
        if (s_cancel) { fail(e, AOS_STORE_E_CANCELLED, "cancelled"); goto out; }
    }
    if (!has_so) { fail(e, AOS_STORE_E_PACKAGE, "the package has no apps/%s.so", file); goto out; }

    uint64_t t_checked = aos_hal_uptime_ms();
    /* 4. the packs */
    step("packs");
    const cJSON *p, *part;
    cJSON_ArrayForEach(p, cJSON_GetObjectItem(entry, "packs")) {
        const char *pf = jstr(p, "file");
        if (!pack_name_ok(pf)) { fail(e, AOS_STORE_E_PACKAGE, "a pack with a name that is not one"); goto out; }
        bool had = false;
        const cJSON *op;
        cJSON_ArrayForEach(op, cJSON_GetObjectItem(old, "packs"))
            if (!strcmp(jstr(op, "file"), pf)) had = true;
        bool need = cJSON_IsTrue(cJSON_GetObjectItem(p, "need"));
        const char *choice = packs_arg && packs_arg[0] ? packs_arg : "need";
        bool want = had || !strcmp(choice, "all") || (strcmp(choice, "none") && (need || listed(choice, pf)));
        /* An app that had no receipt (copied by hand) and is being installed
         * over: an extra nobody asked for is still the app's when the card
         * has all of it already, as the catalogue's bytes. Nothing is
         * downloaded for it; without this the extras a person copied would
         * be left on the card as nobody's, offered again with "Get". */
        bool if_here = adopt || (!want && !old);
        if (!want && !if_here) continue;
        int first = nparts, i = 0;
        bool all_here = true;
        cJSON_ArrayForEach(part, cJSON_GetObjectItem(p, "parts")) {
            if (nparts >= PARTS_MAX) { fail(e, AOS_STORE_E_MEMORY, "too many pack parts"); goto out; }
            part_t *t = &parts[nparts];
            if (i) snprintf(t->name, sizeof t->name, "%s.%d", pf, i);
            else snprintf(t->name, sizeof t->name, "%s", pf);
            snprintf(t->sha, sizeof t->sha, "%s", jstr(part, "sha256"));
            t->size = jnum(part, "size");
            t->staged = false;
            snprintf(rel, sizeof rel, "apps/%s", t->name);
            if (owned_by_other(own, rel, owner)) { fail(e, AOS_STORE_E_RULES, "%.90s belongs to %s, installed already", rel, owner); goto out; }
            uint32_t have = 0;
            /* the bytes the card has already are not downloaded again */
            bool here = exists(rel, &have) && have == t->size && file_sha(rel, sha) && !strcmp(sha, t->sha);
            if (!here) {
                all_here = false;
                if (!if_here) {
                    lock();
                    snprintf(s_st.step, sizeof s_st.step, "pack %.30s", t->name);
                    unlock();
                    snprintf(tmp, sizeof tmp, DIR_TMP "/%s", t->name);
                    url_of(url, sizeof url, from.base, jstr(part, "url"));
                    if (!t->size) { fail(e, AOS_STORE_E_CATALOG, "the catalogue does not say the size of %.60s", t->name); goto out; }
                    if (!download(url, tmp, t->sha, t->size, 0, e)) goto out;
                    t->staged = true;
                }
            }
            nparts++;
            i++;
        }
        /* adopting, or an extra found on the card: a pack counts as the
         * app's only when all of it is there */
        if (if_here && !all_here) nparts = first;
    }

    /* 5. from here on the card changes */
    step("installing");
    uint64_t t_packs = aos_hal_uptime_ms() - t_checked, t_inst = aos_hal_uptime_ms(), t_unload, t_move;
    char so_name[40];
    snprintf(so_name, sizeof so_name, "%s.so", file);
    if (!adopt) dyn_unload(so_name);
    t_unload = aos_hal_uptime_ms() - t_inst;
    fi = 0;
    cJSON_ArrayForEach(f, files) {
        const char *path = jstr(f, "path");
        snprintf(tmp, sizeof tmp, DIR_TMP "/f%d", fi++);
        /* the same bytes there already (an adoption, a reinstall): left alone */
        if (exists(path, NULL) && file_sha(path, sha) && !strcmp(sha, jstr(f, "sha256"))) continue;
        if (!move(tmp, path)) { fail(e, AOS_STORE_E_CARD, "could not write %.100s (errno %d)", path, errno); goto out; }
    }
    for (int i = 0; i < nparts; i++) {
        if (!parts[i].staged) continue;
        snprintf(tmp, sizeof tmp, DIR_TMP "/%s", parts[i].name);
        snprintf(rel, sizeof rel, "apps/%s", parts[i].name);
        if (!move(tmp, rel)) { fail(e, AOS_STORE_E_CARD, "could not write %.100s (errno %d)", rel, errno); goto out; }
    }
    /* what the old version had and this one does not */
    cJSON_ArrayForEach(f, cJSON_GetObjectItem(old, "files")) {
        bool still = false;
        const cJSON *nf;
        cJSON_ArrayForEach(nf, files)
            if (!strcmp(jstr(nf, "path"), jstr(f, "path"))) still = true;
        if (!still && allowed(jstr(f, "path"), file)) del(jstr(f, "path"));
    }
    cJSON_ArrayForEach(p, cJSON_GetObjectItem(old, "packs"))
        cJSON_ArrayForEach(part, cJSON_GetObjectItem(p, "parts")) {
            bool still = false;
            for (int i = 0; i < nparts; i++)
                if (!strcmp(parts[i].name, jstr(part, "name"))) still = true;
            snprintf(rel, sizeof rel, "apps/%.80s", jstr(part, "name"));
            if (!still && strstr(rel, ".pak") && !strstr(rel, "..") && !strchr(rel + 5, '/')) del(rel);
        }

    t_move = aos_hal_uptime_ms() - t_inst - t_unload;
    /* 6. the receipt, last */
    uint64_t t_rec = aos_hal_uptime_ms();
    receipt = cJSON_CreateObject();
    cJSON_AddNumberToObject(receipt, "schema", SCHEMA);
    cJSON_AddStringToObject(receipt, "file", file);
    cJSON_AddStringToObject(receipt, "id", app.pub.id);
    cJSON_AddItemToObject(receipt, "name", cJSON_Duplicate(cJSON_GetObjectItem(entry, "name"), true));
    cJSON_AddStringToObject(receipt, "ver", app.pub.ver);
    cJSON_AddStringToObject(receipt, "pkg_sha256", app.pkg_sha);
    cJSON *src = cJSON_AddObjectToObject(receipt, "source");
    cJSON_AddStringToObject(src, "name", from.name);
    cJSON_AddStringToObject(src, "url", from.home);
    cJSON_AddStringToObject(src, "catalog", from.url);
    cJSON_AddNumberToObject(receipt, "installed", aos_hal_time_is_valid() ? (double)time(NULL) : 0);
    if (adopt) cJSON_AddTrueToObject(receipt, "adopted");
    cJSON_AddItemToObject(receipt, "files", cJSON_Duplicate(files, true));
    cJSON *rp = cJSON_AddArrayToObject(receipt, "packs"), *cur = NULL, *cur_parts = NULL;
    for (int i = 0; i < nparts; i++) {
        /* "x.pak.1" belongs to the pack "x.pak" */
        const char *dot = strstr(parts[i].name, ".pak");
        if (!dot[4]) {
            cur = cJSON_CreateObject();
            cJSON_AddStringToObject(cur, "file", parts[i].name);
            cur_parts = cJSON_AddArrayToObject(cur, "parts");
            cJSON_AddItemToArray(rp, cur);
        }
        if (!cur_parts) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", parts[i].name);
        cJSON_AddNumberToObject(o, "size", parts[i].size);
        cJSON_AddStringToObject(o, "sha256", parts[i].sha);
        cJSON_AddItemToArray(cur_parts, o);
    }
    {
        char *text = cJSON_Print(receipt);
        snprintf(rel, sizeof rel, DIR_STORE "/%s.json", file);
        bool wrote = text && spit(rel, text);
        free(text);
        if (!wrote) { fail(e, AOS_STORE_E_CARD, "could not write the receipt"); goto out; }
    }
    /* a copy the loader had set aside: this install is the way back */
    snprintf(rel, sizeof rel, "apps/%s.so.off", file);
    del(rel);
    t_rec = aos_hal_uptime_ms() - t_rec;
    uint64_t t_load = aos_hal_uptime_ms();
    if (!adopt && !dyn_load(so_name)) {
        /* the files and the receipt are right: a restart registers it */
        aos_hal_log(TAG, "%s is installed and did not register now: at the next start", file);
    }
    t_load = aos_hal_uptime_ms() - t_load;
    aos_hal_log(TAG, "install %s, %d files: checked in %u ms (list %u, out and hashed %u, symbols %u), packs %u, "
                     "unload %u, moved %u, receipt %u, load %u",
                file, nents - 1, (unsigned)(t_checked - t_chk), (unsigned)t_list, (unsigned)t_hash, (unsigned)t_dyn,
                (unsigned)t_packs, (unsigned)t_unload, (unsigned)t_move, (unsigned)t_rec, (unsigned)t_load);
    ok = true;

out:
    tmp_clean(!ok);
    cJSON_Delete(entry);
    cJSON_Delete(old);
    cJSON_Delete(inside);
    cJSON_Delete(receipt);
    cJSON_Delete(own);
    free(ents);
    free(parts);
    free(missing);
    return ok;
}

/* ---- System parts -----------------------------------------------------------
 *
 * What the system reads from the card and is not an app: its translations
 * and the portal's (lang/<code>/_*.lang), the colour emoji (fonts/emoji.pak)
 * and the radio's firmware (firmware/c6.bin, which Settings installs).
 * The OFFICIAL source lists each as a line with "sys": true and its files,
 * every one a file of a release with its size and SHA-256 and the place it
 * goes to, which has to be one of sys_allowed()'s. There is no package:
 * each file is downloaded, checked and moved into place, and the receipt
 * is the list of them.
 *
 * A file that is on the card already with those bytes is not downloaded,
 * so a card filled by hand is taken over by hashing it once. They are not
 * removed from here: nothing lists what else may be using them.
 *
 * The emoji's pack is held open by the system from the start (aos_emoji.c),
 * and FAT cannot replace a file that is open: a newer one goes beside it as
 * <path>.new and takes its place at the next start, before it is opened.
 * -------------------------------------------------------------------------- */
#define SYS_FILES   8

static bool install_system(cJSON *entry, app_t app, bool adopt, err_t *e)
{
    const char *file = app.pub.file;
    const cJSON *files = cJSON_GetObjectItem(entry, "files"), *f;
    char url[420], tmp[PATH_MAX_], dest[PATH_MAX_], sha[65];
    bool staged[SYS_FILES] = { false }, ok = false, waits = false;
    src_t from;
    int n = cJSON_GetArraySize(files), i = 0;
    cJSON *receipt = NULL;
    lock();
    from = s_src[0];
    unlock();
    if (!app.pub.fits) { fail(e, AOS_STORE_E_FIRMWARE, "%s needs P4OS %s or newer", file, app.pub.fw_min); goto out; }
    if (n < 1 || n > SYS_FILES) { fail(e, AOS_STORE_E_CATALOG, "%s lists no files, or too many", file); goto out; }
    cJSON_ArrayForEach(f, files)
        if (!sys_allowed(jstr(f, "path")) || !jnum(f, "size") || strlen(jstr(f, "sha256")) != 64 || !jstr(f, "url")[0]) {
            fail(e, AOS_STORE_E_RULES, "%s would write %.60s, where a part of the system may not", file, jstr(f, "path"));
            goto out;
        }
    tmp_clean(true);
    cJSON_ArrayForEach(f, files) {
        const char *path = jstr(f, "path"), *want = jstr(f, "sha256");
        uint32_t size = jnum(f, "size"), have = 0;
        /* the bytes the card has already, in place or waiting for a restart, are not downloaded again */
        snprintf(dest, sizeof dest, "%s.new", path);
        bool here = (exists(dest, &have) && have == size && file_sha(dest, sha) && !strcmp(sha, want)) ||
                    (!exists(dest, NULL) && exists(path, &have) && have == size && file_sha(path, sha) && !strcmp(sha, want));
        if (!here) {
            if (adopt) { fail(e, AOS_STORE_E_PACKAGE, "%s on the card is not the catalogue's", path); goto out; }
            if (s_cancel) { fail(e, AOS_STORE_E_CANCELLED, "cancelled"); goto out; }
            step("downloading");
            snprintf(tmp, sizeof tmp, DIR_TMP "/%s.%d", file, i);
            make_dirs(tmp);
            url_of(url, sizeof url, from.base, jstr(f, "url"));
            if (!download(url, tmp, want, size, 0, e)) goto out;
            staged[i] = true;
        }
        i++;
    }
    step("installing");
    i = 0;
    cJSON_ArrayForEach(f, files) {
        const char *path = jstr(f, "path");
        if (staged[i]) {
            snprintf(tmp, sizeof tmp, DIR_TMP "/%s.%d", file, i);
            /* held open while the board runs: beside it, for the next start to swap */
            bool held = !strncmp(path, "fonts/", 6) && exists(path, NULL);
            snprintf(dest, sizeof dest, "%s%s", path, held ? ".new" : "");
            if (!move(tmp, dest)) { fail(e, AOS_STORE_E_CARD, "could not put %.80s in place", dest); goto out; }
            waits = waits || held;
            if (!strncmp(path, "icons/", 6)) aos_ui_request_icons();   /* the home screen shows it now */
        }
        i++;
    }
    receipt = cJSON_CreateObject();
    cJSON_AddNumberToObject(receipt, "schema", SCHEMA);
    cJSON_AddStringToObject(receipt, "file", file);
    cJSON_AddTrueToObject(receipt, "sys");
    cJSON_AddStringToObject(receipt, "id", app.pub.id);
    cJSON_AddItemToObject(receipt, "name", cJSON_Duplicate(cJSON_GetObjectItem(entry, "name"), true));
    cJSON_AddStringToObject(receipt, "ver", app.pub.ver);
    cJSON_AddStringToObject(receipt, "pkg_sha256", app.pkg_sha);
    cJSON *src = cJSON_AddObjectToObject(receipt, "source");
    cJSON_AddStringToObject(src, "name", from.name);
    cJSON_AddStringToObject(src, "url", from.home);
    cJSON_AddStringToObject(src, "catalog", from.url);
    cJSON_AddNumberToObject(receipt, "installed", aos_hal_time_is_valid() ? (double)time(NULL) : 0);
    if (adopt) cJSON_AddTrueToObject(receipt, "adopted");
    cJSON *rf = cJSON_AddArrayToObject(receipt, "files");
    cJSON_ArrayForEach(f, files) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "path", jstr(f, "path"));
        cJSON_AddNumberToObject(o, "size", jnum(f, "size"));
        cJSON_AddStringToObject(o, "sha256", jstr(f, "sha256"));
        cJSON_AddItemToArray(rf, o);
    }
    cJSON_AddArrayToObject(receipt, "packs");
    {
        char *text = cJSON_Print(receipt);
        snprintf(dest, sizeof dest, DIR_STORE "/%s.json", file);
        bool wrote = text && spit(dest, text);
        free(text);
        if (!wrote) { fail(e, AOS_STORE_E_CARD, "could not write the receipt"); goto out; }
    }
    if (waits) snprintf(e->why, sizeof e->why, "done: it is used from the next start");
    ok = true;
out:
    tmp_clean(!ok);
    cJSON_Delete(entry);
    cJSON_Delete(receipt);
    return ok;
}

static bool install(const char *file, const char *packs_arg, bool adopt, err_t *e)
{
    app_t app;
    cJSON *entry = entry_of(file, &app);
    if (entry && app.pub.src < 0) {
        /* on the card, and listed by nobody: there is nowhere to bring it from */
        cJSON_Delete(entry);
        entry = NULL;
    }
    if (!entry) return fail(e, AOS_STORE_E_NOT_LISTED, "%.40s is not in the catalogue", file);
    if (app.pub.system) return install_system(entry, app, adopt, e);
    return install_core(entry, app, NULL, packs_arg, adopt, e);
}

/* A package handed in - dropped on the portal, or a file of the card or of a
 * pendrive - installed by the same steps. It may not take the place of what
 * a source offers or installed: that is updated from its source. */
static bool sideload(const char *rel, err_t *e)
{
    zent_t *ents = BIG_ALLOC(sizeof(zent_t) * ZIP_ENTRIES);
    cJSON *inside = NULL, *entry = NULL, *r = NULL;
    app_t app;
    char f[FULL_MAX], owner[40] = "";
    bool ok = false;
    memset(&app, 0, sizeof app);
    if (!ents) { fail(e, AOS_STORE_E_MEMORY, "no memory"); goto out; }
    step("checking");
    int n = zip_list(rel, ents, e), mi = -1;
    if (n < 0) goto out;
    for (int i = 0; i < n; i++)
        if (!strcmp(ents[i].name, "p4app.json")) mi = i;
    if (mi < 0 || ents[mi].size > JSON_MAX) { fail(e, AOS_STORE_E_PACKAGE, "no p4app.json in the package"); goto out; }
    {
        char *text = BIG_ALLOC(ents[mi].size + 1);
        FILE *fp = text ? fopen(full(f, rel), "rb") : NULL;
        if (fp && fseek(fp, (long)ents[mi].off, SEEK_SET) == 0 && fread(text, 1, ents[mi].size, fp) == ents[mi].size)
            inside = cJSON_Parse(text);
        if (fp) fclose(fp);
        free(text);
    }
    if (!inside || !file_name_ok(jstr(inside, "file")) || !jstr(inside, "id")[0]) { fail(e, AOS_STORE_E_PACKAGE, "p4app.json does not read"); goto out; }
    snprintf(app.pub.file, sizeof app.pub.file, "%s", jstr(inside, "file"));
    snprintf(app.pub.id, sizeof app.pub.id, "%s", jstr(inside, "id"));
    snprintf(app.pub.ver, sizeof app.pub.ver, "local");
    snprintf(app.pub.fw_min, sizeof app.pub.fw_min, "%s", jstr(inside, "fw_min"));
    app.pub.src = -1;
    lock();
    for (int i = 0; i < s_n; i++)
        if (s_apps[i].pub.src >= 0 && (!strcmp(s_apps[i].pub.file, app.pub.file) || !strcmp(s_apps[i].pub.id, app.pub.id)))
            snprintf(owner, sizeof owner, "%s", s_src[s_apps[i].pub.src].name);
    unlock();
    if (owner[0]) { fail(e, AOS_STORE_E_IN_STORE, "%s is in the Tienda (%s): install it from there", app.pub.file, owner); goto out; }
    r = receipt_read(app.pub.file);
    if (r && jstr(cJSON_GetObjectItem(r, "source"), "catalog")[0]) {
        fail(e, AOS_STORE_E_IN_STORE, "%s was installed from %.40s: remove it first", app.pub.file, jstr(cJSON_GetObjectItem(r, "source"), "name"));
        goto out;
    }
    if (!file_sha(rel, app.pkg_sha)) { fail(e, AOS_STORE_E_PACKAGE, "the package cannot be read"); goto out; }
    entry = cJSON_CreateObject();
    cJSON_AddStringToObject(entry, "file", app.pub.file);
    cJSON_AddStringToObject(entry, "id", app.pub.id);
    cJSON_AddItemToObject(entry, "name", cJSON_Duplicate(cJSON_GetObjectItem(inside, "name"), true));
    cJSON_AddNumberToObject(entry, "abi", jnum(inside, "abi"));
    ok = install_core(entry, app, rel, "none", false, e);
    entry = NULL;
out:
    cJSON_Delete(inside);
    cJSON_Delete(entry);
    cJSON_Delete(r);
    free(ents);
    if (!strncmp(rel, DIR_IN "/", sizeof DIR_IN)) del(rel);
    return ok;
}

static bool uninstall(const char *file, err_t *e)
{
    if (!file_name_ok(file)) return fail(e, AOS_STORE_E_NOT_STORE, "not a package's name");
    cJSON *r = receipt_read(file);
    if (!r) return fail(e, AOS_STORE_E_NOT_STORE, "%.40s was not installed by the store: no receipt", file);
    if (cJSON_IsTrue(cJSON_GetObjectItem(r, "sys"))) {
        cJSON_Delete(r);
        return fail(e, AOS_STORE_E_RULES, "%.40s is a part of the system: it is not removed from the store", file);
    }
    char so[40], rel[PATH_MAX_];
    snprintf(so, sizeof so, "%s.so", file);
    dyn_unload(so);
    const cJSON *f, *p, *part;
    cJSON_ArrayForEach(f, cJSON_GetObjectItem(r, "files"))
        if (allowed(jstr(f, "path"), file)) del(jstr(f, "path"));
    cJSON_ArrayForEach(p, cJSON_GetObjectItem(r, "packs"))
        cJSON_ArrayForEach(part, cJSON_GetObjectItem(p, "parts")) {
            snprintf(rel, sizeof rel, "apps/%.80s", jstr(part, "name"));
            if (strstr(rel, ".pak") && !strstr(rel, "..") && !strchr(rel + 5, '/')) del(rel);
        }
    snprintf(rel, sizeof rel, DIR_STORE "/%s.json", file);
    del(rel);
    snprintf(rel, sizeof rel, "apps/%s.so.off", file);
    del(rel);
    cJSON_Delete(r);
    return true;
}

/* The apps copied by hand that a source lists and that are NOT the
 * catalogue's bytes (adopt_all() takes the ones that are): each installed
 * over from its source, one after another, so that the Tienda knows what
 * they are from then on. What an app saved stays, and so do its packs: the
 * ones the card has as the catalogue's are not downloaded again. One that
 * fails (no network, a newer P4OS needed) is left as it was and the rest
 * go on; three in a row with no network end it. */
static bool replace_all(err_t *e)
{
    int done = 0, failed = 0, net = 0;
    for (int i = 0;; i++) {
        app_t a;
        lock();
        bool more = i < s_n;
        if (more) a = s_apps[i];
        unlock();
        if (!more || s_cancel || net >= 3) break;
        if (a.pub.state != AOS_STORE_BY_HAND || a.pub.src < 0 || a.pub.system || !a.pub.fits) continue;
        lock();
        snprintf(s_st.file, sizeof s_st.file, "%s", a.pub.file);
        unlock();
        err_t one = { "", 0 };
        if (install(a.pub.file, NULL, false, &one)) { done++; net = 0; }
        else {
            failed++;
            net = one.kind == AOS_STORE_E_NETWORK ? net + 1 : 0;
            aos_hal_log(TAG, "%s not replaced: %s", a.pub.file, one.why);
        }
    }
    snprintf(e->why, sizeof e->why, "%d replaced by the catalogue's, %d left as they were%s", done, failed,
             net >= 3 ? " (no network: stopped)" : "");
    if (net >= 3) e->kind = AOS_STORE_E_NETWORK;
    return net < 3;
}

static bool adopt_all(err_t *e)
{
    int done = 0, left = 0;
    for (int i = 0;; i++) {
        app_t a;
        lock();
        bool more = i < s_n;
        if (more) a = s_apps[i];
        unlock();
        if (!more || s_cancel) break;
        if (a.pub.state != AOS_STORE_BY_HAND || a.pub.src < 0) continue;
        char rel[PATH_MAX_], sha[65];
        snprintf(rel, sizeof rel, "apps/%s.so", a.pub.file);
        /* a part of the system is its files: install_system() hashes them */
        if (!a.pub.system && (!file_sha(rel, sha) || strcmp(sha, a.so_sha))) { left++; continue; }
        lock();
        snprintf(s_st.file, sizeof s_st.file, "%s", a.pub.file);
        unlock();
        err_t one = { "", 0 };
        if (install(a.pub.file, "none", true, &one)) done++;
        else {
            left++;
            aos_hal_log(TAG, "%s not adopted: %s", a.pub.file, one.why);
        }
    }
    snprintf(e->why, sizeof e->why, "%d adopted, %d left as they are", done, left);
    return true;
}

/* ---- sources --------------------------------------------------------------- */

/* The addresses the person added, a line each, kept in the board's own
 * memory and not on the card: a card from elsewhere brings no sources. */
static void sources_save(void)      /* with the lock held */
{
    char all[SRC_MAX * 201] = "";
    size_t w = 0;
    for (int i = 1; i < s_nsrc; i++) w += (size_t)snprintf(all + w, sizeof all - w, "%s\n", s_src[i].url);
    aos_hal_pref_set_str("store_srcs", all);
}

static void sources_read(void)
{
    AOS_BSS_PSRAM static char all[SRC_MAX * 201];
    s_nsrc = 1;
    memset(s_src, 0, sizeof s_src);
    snprintf(s_src[0].url, sizeof s_src[0].url, "%s", aos_store_url());
    if (!aos_hal_pref_get_str("store_srcs", all, sizeof all)) return;
    for (char *line = strtok(all, "\n"); line && s_nsrc < SRC_MAX; line = strtok(NULL, "\n"))
        if (line[0] && strlen(line) < sizeof s_src[0].url) snprintf(s_src[s_nsrc++].url, sizeof s_src[0].url, "%s", line);
}

/* Every source's catalogue again. One that fails keeps the one it had; the
 * whole is a failure only when the first, the official one, is. */
static bool refresh_all(err_t *e)
{
    char rel[PATH_MAX_], url[200], names[120] = "";
    bool first_ok = false;
    int nsrc;
    lock();
    nsrc = s_nsrc;
    unlock();
    for (int i = 0; i < nsrc && !s_cancel; i++) {
        lock();
        snprintf(url, sizeof url, "%.199s", s_src[i].url);
        snprintf(s_st.file, sizeof s_st.file, "%.31s", s_src[i].name);
        unlock();
        src_file(i, rel);
        step("downloading");
        make_dirs(rel);
        err_t one = { "", 0 };
        /* to a name of its own first: a catalogue that does not read must
         * not take the place of the one that does */
        bool ok = download(url, DIR_STORE "/catalog.new", NULL, 0, CATALOG_MAX, &one) &&
                  catalog_check(DIR_STORE "/catalog.new", NULL, &one) >= 0 && move(DIR_STORE "/catalog.new", rel);
        del(DIR_STORE "/catalog.new");
        if (i == 0) {
            first_ok = ok;
            if (!ok) *e = one;
        } else if (!ok) {
            size_t w = strlen(names);
            snprintf(names + w, sizeof names - w, "%s%.30s", w ? ", " : "", url + (strlen(url) > 30 ? strlen(url) - 30 : 0));
            aos_hal_log(TAG, "%s: %s", url, one.why);
        }
    }
    err_t load;
    bool loaded = catalog_load(&load);
    if (first_ok && names[0]) snprintf(e->why, sizeof e->why, "done, but not %.110s", names);
    return first_ok && loaded;
}

/* A look at a catalogue before its source is added: who it says it is and
 * how much it lists, for the person to read with the warning. */
static bool probe(const char *url, err_t *e)
{
    lock();
    memset(&s_probe, 0, sizeof s_probe);
    snprintf(s_probe.url, sizeof s_probe.url, "%.199s", url);
    bool have = false;
    for (int i = 0; i < s_nsrc; i++) have = have || !strcmp(s_src[i].url, url);
    bool full_list = s_nsrc >= SRC_MAX;
    unlock();
    if (have) return fail(e, AOS_STORE_E_SOURCE, "that source is there already");
    if (full_list) return fail(e, AOS_STORE_E_SOURCE, "%d sources at most", SRC_MAX);
    step("downloading");
    make_dirs(PROBE_FILE);
    del(PROBE_FILE);
    if (!download(url, PROBE_FILE, NULL, 0, CATALOG_MAX, e)) return false;
    char source[900];
    int n = catalog_check(PROBE_FILE, source, e);
    if (n < 0) { del(PROBE_FILE); return false; }
    lock();
    s_probe.ok = true;
    s_probe.apps = n;
    snprintf(s_probe.source_json, sizeof s_probe.source_json, "%s", source);
    unlock();
    return true;
}

static bool source_add(const char *url, err_t *e)
{
    char rel[PATH_MAX_];
    lock();
    bool ok = s_probe.ok && !strcmp(s_probe.url, url) && s_nsrc < SRC_MAX;
    if (ok) {
        memset(&s_src[s_nsrc], 0, sizeof s_src[0]);
        snprintf(s_src[s_nsrc].url, sizeof s_src[0].url, "%.199s", url);
        src_file(s_nsrc, rel);
        s_nsrc++;
        sources_save();
        memset(&s_probe, 0, sizeof s_probe);
    }
    unlock();
    if (!ok) return fail(e, AOS_STORE_E_SOURCE, "look at the source first");
    move(PROBE_FILE, rel);
    err_t load;
    catalog_load(&load);
    return true;
}

/* Takes a source off, and with 'apps' what was installed from it. */
static bool source_remove(int index, bool apps, err_t *e)
{
    char url[200], rel[PATH_MAX_], d[FULL_MAX];
    lock();
    bool ok = index > 0 && index < s_nsrc;
    if (ok) {
        snprintf(url, sizeof url, "%s", s_src[index].url);
        src_file(index, rel);
    }
    unlock();
    if (!ok) return fail(e, AOS_STORE_E_SOURCE, "no such source (the official one stays)");
    int gone = 0;
    if (apps) {
        /* the names first: removing changes the folder being read */
        AOS_BSS_PSRAM static char names[64][32];
        int n = 0;
        DIR *dir = opendir(full(d, DIR_STORE));
        struct dirent *de;
        while (dir && (de = readdir(dir)) != NULL && n < 64) {
            size_t l = strlen(de->d_name);
            if (l < 6 || l > 36 || strcmp(de->d_name + l - 5, ".json")) continue;
            char file[32];
            snprintf(file, sizeof file, "%.*s", (int)(l - 5), de->d_name);
            cJSON *r = receipt_read(file);
            if (r && !strcmp(jstr(cJSON_GetObjectItem(r, "source"), "catalog"), url)) snprintf(names[n++], sizeof names[0], "%s", file);
            cJSON_Delete(r);
        }
        if (dir) closedir(dir);
        for (int i = 0; i < n; i++) {
            err_t one;
            gone += uninstall(names[i], &one);
        }
    }
    del(rel);
    lock();
    memmove(&s_src[index], &s_src[index + 1], sizeof(src_t) * (size_t)(s_nsrc - index - 1));
    s_nsrc--;
    sources_save();
    unlock();
    err_t load;
    catalog_load(&load);
    if (apps) snprintf(e->why, sizeof e->why, "done, with %d of its apps", gone);
    return true;
}

/* ---- the system's firmware ------------------------------------------------- */

#define FW_FILE     DIR_TMP "/firmware.bin"
#define FW_CHUNK    (64 * 1024)

/* Downloads the image the official catalogue offers for this board, whole
 * and checked, and only then writes it to the other slot. The board is not
 * restarted here. */
static bool firmware(err_t *e)
{
    __typeof__(s_fw) fw;
    char base[200], url[420], f[FULL_MAX];
    lock();
    fw = s_fw;
    snprintf(base, sizeof base, "%s", s_src[0].base);
    unlock();
    if (!fw.ver[0]) return fail(e, AOS_STORE_E_NOT_LISTED, "the catalogue offers no firmware for this board (%s)", fw_profile());
    if (!fw_newer(fw.ver, aos_hal_firmware_version()))
        return fail(e, AOS_STORE_E_UP_TO_DATE, "%.27s is not newer than %.40s, which is running", fw.ver, aos_hal_firmware_version());
    lock();
    snprintf(s_st.file, sizeof s_st.file, "%.27s", fw.ver);
    unlock();
    step("downloading");
    make_dirs(FW_FILE);
    url_of(url, sizeof url, base, fw.url);
    /* aos_fetch holds it to the size and reads it back for its hash: what
     * goes to the flash below is the image that was published, or nothing */
    if (!download(url, FW_FILE, fw.sha, fw.size, 0, e)) return false;

    step("writing");
    uint8_t *buf = BIG_ALLOC(FW_CHUNK);
    FILE *fp = buf ? fopen(full(f, FW_FILE), "rb") : NULL;
    bool ok = false;
    uint32_t done = 0;
    if (!fp) fail(e, buf ? AOS_STORE_E_CARD : AOS_STORE_E_MEMORY, "the image cannot be read back from the card");
    else if (aos_backup_before_firmware(), !aos_hal_ota_begin(fw.size)) fail(e, AOS_STORE_E_FLASH, "%.120s", aos_hal_ota_error());
    else {
        lock();
        s_st.got = 0;
        s_st.total = fw.size;
        unlock();
        for (;;) {
            size_t n = fread(buf, 1, FW_CHUNK, fp);
            if (!n) break;
            if (s_cancel) { fail(e, AOS_STORE_E_CANCELLED, "cancelled"); break; }
            if (!aos_hal_ota_write(buf, n)) { fail(e, AOS_STORE_E_FLASH, "%.120s", aos_hal_ota_error()); break; }
            done += (uint32_t)n;
            lock();
            s_st.got = done;
            unlock();
        }
        if (e->why[0] || done != fw.size) {
            if (!e->why[0]) fail(e, AOS_STORE_E_CARD, "the image read back short: %u of %u bytes", (unsigned)done, (unsigned)fw.size);
            aos_hal_ota_abort();
        } else if (!aos_hal_ota_end()) fail(e, AOS_STORE_E_FLASH, "%.120s", aos_hal_ota_error());
        else ok = true;
    }
    if (fp) fclose(fp);
    free(buf);
    del(FW_FILE);
    if (ok) {
        lock();
        s_fw_ready = true;
        unlock();
        snprintf(e->why, sizeof e->why, "%.27s is in the other slot: restart to run it", fw.ver);
    }
    return ok;
}

/* ---- the worker ------------------------------------------------------------ */

static const char *job_name(int kind)
{
    static const char *names[] = { "", "refresh", "install", "remove", "adopt", "look", "add", "unsource", "sideload", "firmware", "replace" };
    return names[kind >= J_REFRESH && kind <= J_FIRMWARE ? kind : 0];
}

static void work(void *arg)
{
    (void)arg;
    for (;;) {
        job_t j;
        lock();
        if (s_qn == 0 || s_cancel) {
            s_qn = 0;
            s_running = false;
            s_cancel = false;
            s_st.busy = false;
            s_st.job[0] = s_st.file[0] = s_st.step[0] = 0;
            s_st.queued = 0;
            unlock();
            return;
        }
        j = s_queue[0];
        memmove(&s_queue[0], &s_queue[1], sizeof(job_t) * (size_t)(--s_qn));
        s_st.busy = true;
        s_st.queued = s_qn;
        snprintf(s_st.job, sizeof s_st.job, "%s", job_name(j.kind));
        snprintf(s_st.file, sizeof s_st.file, "%s", j.file);
        s_st.step[0] = 0;
        unlock();

        err_t e = { "", 0 };
        bool ok = false;
        if (!aos_hal_path_sd_root()) fail(&e, AOS_STORE_E_CARD, "no card");
        else if (j.kind == J_REFRESH) ok = refresh_all(&e);
        else if (j.kind == J_PROBE) ok = probe(j.packs, &e);
        else if (j.kind == J_ADD) ok = source_add(j.packs, &e);
        else if (j.kind == J_UNSOURCE) ok = source_remove(atoi(j.file), j.packs[0] == '1', &e);
        else if (j.kind == J_SIDELOAD) ok = sideload(j.packs, &e);
        else if (j.kind == J_INSTALL) ok = install(j.file, j.packs, false, &e);
        else if (j.kind == J_REMOVE) ok = uninstall(j.file, &e);
        else if (j.kind == J_ADOPT) ok = adopt_all(&e);
        else if (j.kind == J_REPLACE) ok = replace_all(&e);
        else if (j.kind == J_FIRMWARE) ok = firmware(&e);

        /* what is on the card changed: the apps no source lists are read
         * again. An install of an app a catalogue lists changes nothing of
         * that, and only its own state: reading the catalogue and every
         * receipt again was 2.7 s after each app of "Update all"
         * (2026-12-01). */
        lock();
        bool one = j.kind == J_INSTALL && listed_app(j.file);
        unlock();
        if (!one && (j.kind == J_INSTALL || j.kind == J_REMOVE || j.kind == J_SIDELOAD || j.kind == J_ADOPT ||
                     j.kind == J_REPLACE)) {
            err_t again = { "", 0 };
            catalog_load(&again);
        }
        lock();
        if (one) {
            for (int i = 0; i < s_n; i++)
                if (!strcmp(s_apps[i].pub.file, j.file)) state_of(&s_apps[i]);
        } else {
            states();
        }
        s_st.jobs_done++;
        s_st.last_ok = ok;
        s_st.last_kind = ok ? AOS_STORE_E_NONE : e.kind ? e.kind : AOS_STORE_E_OTHER;
        snprintf(s_st.last_job, sizeof s_st.last_job, "%s", job_name(j.kind));
        snprintf(s_st.last_file, sizeof s_st.last_file, "%s", j.file);
        if (ok && !e.why[0]) snprintf(s_st.last, sizeof s_st.last, "%s%s%s: done", job_name(j.kind), j.file[0] ? " " : "", j.file);
        else snprintf(s_st.last, sizeof s_st.last, "%s%s%s: %.110s", job_name(j.kind), j.file[0] ? " " : "", j.file, e.why);
        aos_hal_log(TAG, "%s", s_st.last);
        unlock();
    }
}

static bool enqueue(int kind, const char *file, const char *packs)
{
    aos_store_init();
    lock();
    /* an install that waits already, or is in hand, is not queued twice
     * ("Actualizar todas" after tapping one, or a tap that went twice) */
    if (kind == J_INSTALL && file) {
        bool there = s_st.busy && !strcmp(s_st.job, "install") && !strcmp(s_st.file, file);
        for (int i = 0; i < s_qn && !there; i++)
            there = s_queue[i].kind == J_INSTALL && !strcmp(s_queue[i].file, file);
        if (there) {
            unlock();
            return true;
        }
    }
    bool ok = s_qn < QUEUE;
    if (ok) {
        job_t *j = &s_queue[s_qn++];
        memset(j, 0, sizeof *j);
        j->kind = kind;
        snprintf(j->file, sizeof j->file, "%s", file ? file : "");
        snprintf(j->packs, sizeof j->packs, "%s", packs ? packs : "");
        s_st.queued = s_qn;
        if (!s_running) {
            s_running = true;
            s_cancel = false;
            s_st.busy = true;
            /* below the interface: it waits on the network and the card */
            if (!aos_hal_thread_start("aos_store", work, NULL, STACK, 2)) {
                s_running = false;
                s_st.busy = false;
                s_qn = 0;
                ok = false;
            }
        }
    }
    unlock();
    return ok;
}

/* ---- the calls ------------------------------------------------------------- */

void aos_store_init(void)
{
    if (s_inited) return;
    s_lock = aos_hal_mutex_create();
    s_inited = true;
    int32_t dev = 0;
    s_dev = aos_hal_pref_get_i32("store_dev", &dev) && dev;
    /* another first source is a developer's: without the mode, the official one */
    if (!s_dev || !aos_hal_pref_get_str("store_url", s_url, sizeof s_url)) s_url[0] = 0;
    sources_read();
    err_t e;
    if (!aos_hal_path_sd_root()) return;
    /* what an install cut short by a restart left staged; a pack's .part
     * stays, for the next try to go on from */
    tmp_clean(true);
    if (!catalog_load(&e)) aos_hal_log(TAG, "%s", e.why);
}

const char *aos_store_url(void)
{
    return s_url[0] ? s_url : AOS_STORE_URL_DEFAULT;
}

bool aos_store_set_url(const char *url)
{
    aos_store_init();
    bool to_official = !url || !url[0];
    if (!to_official && (!s_dev || (strncmp(url, "https://", 8) && strncmp(url, "http://", 7)) || strlen(url) >= sizeof s_url))
        return false;
    lock();
    snprintf(s_url, sizeof s_url, "%s", to_official ? "" : url);
    snprintf(s_src[0].url, sizeof s_src[0].url, "%s", aos_store_url());
    unlock();
    return aos_hal_pref_set_str("store_url", s_url);
}

bool aos_store_dev(void)
{
    aos_store_init();
    return s_dev;
}

void aos_store_set_dev(bool on)
{
    aos_store_init();
    lock();
    s_dev = on;
    unlock();
    aos_hal_pref_set_i32("store_dev", on ? 1 : 0);
    /* off: back to the official catalogue. The test one stays remembered, and
     * comes back with the mode: turning it on again is not typing it again */
    lock();
    if (!on || !aos_hal_pref_get_str("store_url", s_url, sizeof s_url)) s_url[0] = 0;
    snprintf(s_src[0].url, sizeof s_src[0].url, "%.199s", aos_store_url());
    unlock();
}

bool aos_store_source_url(const char *text, char *out, size_t n)
{
    static const char TAIL[] = "/releases/latest/download/p4os-store.ndjson";
    if (!text || !out) return false;
    while (*text == ' ') text++;
    char t[200];
    snprintf(t, sizeof t, "%s", text);
    size_t l = strlen(t);
    while (l && (t[l - 1] == ' ' || t[l - 1] == '/' || t[l - 1] == '\n')) t[--l] = 0;
    if (!l || strchr(t, ' ')) return false;
    const char *repo = !strncmp(t, "https://github.com/", 19) ? t + 19 : !strncmp(t, "github.com/", 11) ? t + 11 : t;
    const char *slash = strchr(repo, '/');
    /* "user/repo", with or without github.com in front: its latest release's catalogue */
    if (slash && slash > repo && slash[1] && !strchr(slash + 1, '/') && !strstr(repo, "://") &&
        name_ok(repo, (size_t)(slash - repo), "_-.") && name_ok(slash + 1, strlen(slash + 1), "_-."))
        return snprintf(out, n, "https://github.com/%s%s", repo, TAIL) < (int)n;
    if (strncmp(t, "https://", 8) && strncmp(t, "http://", 7)) return false;
    return snprintf(out, n, "%s", t) < (int)n;
}

int aos_store_sources(void)
{
    aos_store_init();
    return s_nsrc;
}

bool aos_store_source(int index, aos_store_source_t *out)
{
    aos_store_init();
    lock();
    bool ok = index >= 0 && index < s_nsrc;
    if (ok) {
        const src_t *sp = &s_src[index];
        memset(out, 0, sizeof *out);
        snprintf(out->url, sizeof out->url, "%s", sp->url);
        snprintf(out->name, sizeof out->name, "%s", sp->name);
        snprintf(out->home, sizeof out->home, "%s", sp->home);
        snprintf(out->base, sizeof out->base, "%s", sp->base);
        snprintf(out->release, sizeof out->release, "%s", sp->release);
        out->apps = sp->apps;
        out->skipped = sp->skipped;
        out->loaded = sp->loaded;
    }
    unlock();
    return ok;
}

bool aos_store_propose(const char *text)
{
    aos_store_init();
    char url[200];
    err_t e;
    if (!aos_store_source_url(text, url, sizeof url) || !url_allowed(url, &e)) return false;
    lock();
    snprintf(s_proposal, sizeof s_proposal, "%s", url);
    unlock();
    return true;
}

bool aos_store_proposal(char *out, size_t n)
{
    aos_store_init();
    lock();
    bool have = s_proposal[0] != 0;
    if (have && out) snprintf(out, n, "%s", s_proposal);
    unlock();
    return have;
}

void aos_store_proposal_clear(void)
{
    aos_store_init();
    lock();
    s_proposal[0] = 0;
    unlock();
}

bool aos_store_probe(const char *url)
{
    return url && strlen(url) < sizeof s_probe.url && enqueue(J_PROBE, NULL, url);
}

void aos_store_probe_result(aos_store_probe_t *out)
{
    aos_store_init();
    lock();
    *out = s_probe;
    unlock();
}

bool aos_store_source_add(const char *url)
{
    return url && strlen(url) < sizeof s_probe.url && enqueue(J_ADD, NULL, url);
}

bool aos_store_source_remove(int index, bool with_apps)
{
    char n[8];
    snprintf(n, sizeof n, "%d", index);
    return index > 0 && enqueue(J_UNSOURCE, n, with_apps ? "1" : "0");
}

bool aos_store_sideload(const char *card_path)
{
    if (!card_path) return false;
    while (*card_path == '/') card_path++;
    return card_path[0] && !strstr(card_path, "..") && strlen(card_path) < PATH_MAX_ && enqueue(J_SIDELOAD, NULL, card_path);
}

bool aos_store_refresh(void) { return enqueue(J_REFRESH, NULL, NULL); }
bool aos_store_adopt(void)   { return enqueue(J_ADOPT, NULL, NULL); }
bool aos_store_replace_by_hand(void) { return enqueue(J_REPLACE, NULL, NULL); }

bool aos_store_fw(aos_store_fw_t *out)
{
    aos_store_init();
    memset(out, 0, sizeof *out);
    snprintf(out->profile, sizeof out->profile, "%s", fw_profile());
    lock();
    bool have = s_fw.ver[0] != 0;
    if (have) {
        snprintf(out->ver, sizeof out->ver, "%s", s_fw.ver);
        out->size = s_fw.size;
        out->ready = s_fw_ready;
    }
    unlock();
    if (have) out->newer = fw_newer(out->ver, aos_hal_firmware_version());
    return have;
}

bool aos_store_fw_install(void) { return enqueue(J_FIRMWARE, NULL, NULL); }

bool aos_store_install(const char *file, const char *packs)
{
    if (!file || !file[0] || strlen(file) >= 40 || (packs && strlen(packs) >= sizeof s_queue[0].packs)) return false;
    return enqueue(J_INSTALL, file, packs);
}

bool aos_store_remove(const char *file)
{
    return file && file_name_ok(file) && enqueue(J_REMOVE, file, NULL);
}

void aos_store_cancel(void)
{
    if (!s_inited) return;
    lock();
    if (s_running) s_cancel = true;
    unlock();
}

void aos_store_status(aos_store_status_t *out)
{
    aos_store_init();
    lock();
    *out = s_st;
    unlock();
}

int aos_store_count(void)
{
    aos_store_init();
    return s_n;
}

bool aos_store_app(int index, aos_store_app_t *out)
{
    aos_store_init();
    lock();
    bool ok = index >= 0 && index < s_n;
    if (ok) *out = s_apps[index].pub;
    unlock();
    return ok;
}

char *aos_store_catalog(size_t *len)
{
    aos_store_init();
    lock();
    char *copy = s_cat ? BIG_ALLOC(s_cat_len + 1) : NULL;
    if (copy) {
        memcpy(copy, s_cat, s_cat_len);
        if (len) *len = s_cat_len;
    }
    unlock();
    return copy;
}
