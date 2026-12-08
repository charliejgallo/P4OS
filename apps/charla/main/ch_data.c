/*
 * P4OS - Charla: what it keeps (ch.h has where), and the bit of JSON it
 * needs: escaping a string for a request, and finding a string by its key
 * in an answer. The answers are walked as text, not parsed whole: an event
 * of the stream is one small object, and the key looked for is always
 * matched with its quotes, so "reasoning_content" is not "content".
 */
#include "ch.h"

#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void path(char *out, size_t n, const char *rel)
{
    snprintf(out, n, "%s/charla/%s", aos_hal_path_data(), rel);
}

void ch_data_dirs(void)
{
    char p[160];
    snprintf(p, sizeof p, "%s/charla", aos_hal_path_data());
    mkdir(p, 0777);
    path(p, sizeof p, "chats");
    mkdir(p, 0777);
}

/* -------------------------------------------------------------------------- */
/* Services                                                                    */

void ch_svc_load(ch_t *c)
{
    char p[160], line[512];
    path(p, sizeof p, "servicios.txt");
    c->nsvc = 0;
    FILE *f = fopen(p, "r");
    if (!f) return;
    while (c->nsvc < CH_MAX_SVC && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        char *fld[5] = { 0 };
        int nf = 0;
        char *s = line;
        while (nf < 5) {
            fld[nf++] = s;
            char *bar = strchr(s, '|');
            if (!bar) break;
            *bar = 0;
            s = bar + 1;
        }
        if (nf < 4) continue;
        ch_svc_t *v = &c->svc[c->nsvc];
        memset(v, 0, sizeof *v);
        v->id = atoi(fld[0]);
        if (v->id <= 0) continue;
        v->kind = !strcmp(fld[1], "anthropic") ? CH_KIND_ANTHROPIC : CH_KIND_OPENAI;
        snprintf(v->name, sizeof v->name, "%s", fld[2]);
        snprintf(v->url, sizeof v->url, "%s", fld[3]);
        size_t ul = strlen(v->url);
        while (ul && v->url[ul - 1] == '/') v->url[--ul] = 0;     /* the paths are appended with their slash */
        if (nf >= 5) snprintf(v->model, sizeof v->model, "%s", fld[4]);
        c->nsvc++;
    }
    fclose(f);
}

void ch_svc_save(const ch_t *c)
{
    char p[160], tmp[168];
    path(p, sizeof p, "servicios.txt");
    snprintf(tmp, sizeof tmp, "%s.part", p);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# Charla's services: id|kind (openai or anthropic)|name|url|model. Keys are not here.\n");
    for (int i = 0; i < c->nsvc; i++) {
        const ch_svc_t *v = &c->svc[i];
        fprintf(f, "%d|%s|%s|%s|%s\n", v->id, v->kind == CH_KIND_ANTHROPIC ? "anthropic" : "openai", v->name, v->url,
                v->model);
    }
    fclose(f);
    remove(p);
    rename(tmp, p);
}

/* when the services or the settings last changed on the card: the portal's
 * page writes them too */
uint32_t ch_files_mtime(void)
{
    char p[160];
    uint32_t m = 0;
    struct stat st;
    path(p, sizeof p, "servicios.txt");
    if (!stat(p, &st)) m = (uint32_t)st.st_mtime;
    path(p, sizeof p, "ajustes.txt");
    if (!stat(p, &st) && (uint32_t)st.st_mtime > m) m = (uint32_t)st.st_mtime;
    return m;
}

ch_svc_t *ch_svc_by_id(ch_t *c, int id)
{
    for (int i = 0; i < c->nsvc; i++)
        if (c->svc[i].id == id) return &c->svc[i];
    return NULL;
}

static void key_name(char *out, size_t n, int id)
{
    snprintf(out, n, "chl_key_%d", id);
}

bool ch_key_get(int id, char *out, size_t n)
{
    char k[16];
    key_name(k, sizeof k, id);
    out[0] = 0;
    return aos_hal_pref_get_str(k, out, n) && out[0];
}

void ch_key_set(int id, const char *key)
{
    char k[16];
    key_name(k, sizeof k, id);
    if (key && key[0]) aos_hal_pref_set_str(k, key);
    else aos_hal_pref_erase(k);
}

/* A key the portal's page left: "<id>\n<key>". It goes to the preference
 * and the file goes away, whatever it said. An id the app does not know
 * yet (the page added the service a moment ago) re-reads the services. */
bool ch_key_import(ch_t *c)
{
    char p[160];
    path(p, sizeof p, "clave.txt");
    FILE *f = fopen(p, "r");
    if (!f) return false;
    char idl[24] = "", key[400] = "";
    if (!fgets(idl, sizeof idl, f)) idl[0] = 0;
    if (!fgets(key, sizeof key, f)) key[0] = 0;
    fclose(f);
    remove(p);
    key[strcspn(key, "\r\n")] = 0;
    int id = atoi(idl);
    if (id <= 0) return false;
    if (!key[0]) {                                      /* a service deleted from the page: its key goes */
        ch_key_set(id, NULL);
        return false;
    }
    if (!ch_svc_by_id(c, id)) ch_svc_load(c);
    if (!ch_svc_by_id(c, id)) return false;
    ch_key_set(id, key);
    memset(key, 0, sizeof key);
    return true;
}

/* -------------------------------------------------------------------------- */
/* Settings: the active service and the instructions (one line, escaped)       */

static void unescape_line(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (*r == '\\' && r[1]) {
            r++;
            *w++ = *r == 'n' ? '\n' : *r;
        } else {
            *w++ = *r;
        }
    }
    *w = 0;
}

static void write_escaped(FILE *f, const char *s)
{
    for (; *s; s++) {
        if (*s == '\n') fputs("\\n", f);
        else if (*s == '\\') fputs("\\\\", f);
        else if (*s != '\r') fputc(*s, f);
    }
}

void ch_settings_load(ch_t *c)
{
    char p[160];
    path(p, sizeof p, "ajustes.txt");
    c->active = 0;
    c->voice = false;
    c->stt = 0;
    c->stt_model[0] = 0;
    c->system[0] = 0;
    FILE *f = fopen(p, "r");
    if (!f) return;
    char *line = malloc(4096);
    while (line && fgets(line, 4096, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "activo=", 7)) c->active = atoi(line + 7);
        else if (!strncmp(line, "voz=", 4)) c->voice = line[4] == '1';
        else if (!strncmp(line, "stt=", 4)) c->stt = atoi(line + 4);
        else if (!strncmp(line, "stt_modelo=", 11)) snprintf(c->stt_model, sizeof c->stt_model, "%s", line + 11);
        else if (!strncmp(line, "sistema=", 8)) {
            unescape_line(line + 8);
            snprintf(c->system, sizeof c->system, "%s", line + 8);
        }
    }
    free(line);
    fclose(f);
}

void ch_settings_save(const ch_t *c)
{
    char p[160];
    path(p, sizeof p, "ajustes.txt");
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "activo=%d\nvoz=%d\nstt=%d\nstt_modelo=%s\nsistema=", c->active, c->voice ? 1 : 0, c->stt,
            c->stt_model);
    write_escaped(f, c->system);
    fputc('\n', f);
    fclose(f);
}

/* -------------------------------------------------------------------------- */
/* The conversation                                                            */

void ch_chat_clear(ch_t *c)
{
    for (int i = 0; i < c->nmsg; i++) free(c->msgs[i].text);
    c->nmsg = 0;
    c->chat_id = 0;
    c->title[0] = 0;
}

void ch_chat_add(ch_t *c, char role, const char *text, int len)
{
    if (len < 0) len = (int)strlen(text);
    if (c->nmsg == c->capmsg) {
        int cap = c->capmsg ? c->capmsg * 2 : 16;
        ch_msg_t *m = realloc(c->msgs, cap * sizeof *m);
        if (!m) return;
        c->msgs = m;
        c->capmsg = cap;
    }
    char *t = malloc(len + 1);
    if (!t) return;
    memcpy(t, text, len);
    t[len] = 0;
    c->msgs[c->nmsg].role = role;
    c->msgs[c->nmsg].text = t;
    c->nmsg++;
    if (!c->title[0] && role == 'u') {
        /* the first words, cut on a character's boundary */
        int n = 0, last = 0;
        for (const char *s = t; *s && n < 56; s++, n++) {
            if (*s == '\n') break;
            if (((unsigned char)*s & 0xC0) != 0x80) last = n;
        }
        int cut = t[n] && t[n] != '\n' ? last : n;
        memcpy(c->title, t, cut);
        c->title[cut] = 0;
        if (cut < len && t[cut] != '\n') strcat(c->title, "…");
    }
}

static int next_id(void)
{
    int max = 0;
    char p[160];
    path(p, sizeof p, "chats");
    DIR *d = opendir(p);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            int n = atoi(e->d_name);
            if (n > max) max = n;
        }
        closedir(d);
    }
    return max + 1;
}

void ch_chat_save(ch_t *c)
{
    if (!c->nmsg) return;
    if (!c->chat_id) c->chat_id = next_id();
    char p[160], rel[40], tmp[168];
    snprintf(rel, sizeof rel, "chats/%d.txt", c->chat_id);
    path(p, sizeof p, rel);
    snprintf(tmp, sizeof tmp, "%s.part", p);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fputs("T ", f);
    write_escaped(f, c->title);
    fputc('\n', f);
    for (int i = 0; i < c->nmsg; i++) {
        fputc(c->msgs[i].role == 'u' ? 'U' : 'A', f);
        fputc(' ', f);
        write_escaped(f, c->msgs[i].text);
        fputc('\n', f);
    }
    fclose(f);
    remove(p);
    rename(tmp, p);
}

/* one line of any length, without its line break; NULL at the end */
static char *read_line(FILE *f)
{
    int cap = 1024, n = 0;
    char *s = malloc(cap);
    if (!s) return NULL;
    s[0] = 0;
    while (fgets(s + n, cap - n, f)) {
        n += (int)strlen(s + n);
        if (n && s[n - 1] == '\n') {
            s[--n] = 0;
            return s;
        }
        if (n + 1 >= cap) {
            char *b = realloc(s, cap * 2);
            if (!b) return s;
            s = b;
            cap *= 2;
        }
    }
    if (n) return s;
    free(s);
    return NULL;
}

bool ch_chat_load(ch_t *c, int id)
{
    char p[160], rel[40];
    snprintf(rel, sizeof rel, "chats/%d.txt", id);
    path(p, sizeof p, rel);
    FILE *f = fopen(p, "r");
    if (!f) return false;
    ch_chat_clear(c);
    char *l;
    while ((l = read_line(f))) {
        if (strlen(l) >= 2 && l[1] == ' ') {
            unescape_line(l + 2);
            if (l[0] == 'T') snprintf(c->title, sizeof c->title, "%s", l + 2);
            else if (l[0] == 'U' || l[0] == 'A') ch_chat_add(c, l[0] == 'U' ? 'u' : 'a', l + 2, -1);
        }
        free(l);
    }
    fclose(f);
    c->chat_id = id;
    return true;
}

void ch_chat_delete(int id)
{
    char p[160], rel[40];
    snprintf(rel, sizeof rel, "chats/%d.txt", id);
    path(p, sizeof p, rel);
    remove(p);
}

/* the saved conversations, newest first */
int ch_chat_list(int *ids, char (*titles)[64], uint32_t *times, int max)
{
    char p[160];
    path(p, sizeof p, "chats");
    DIR *d = opendir(p);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        int id = atoi(e->d_name);
        const char *dot = strrchr(e->d_name, '.');
        if (id <= 0 || !dot || strcmp(dot, ".txt")) continue;
        ids[n++] = id;
    }
    closedir(d);
    for (int i = 1; i < n; i++)                        /* newest (largest id) first */
        for (int j = i; j > 0 && ids[j] > ids[j - 1]; j--) {
            int t = ids[j];
            ids[j] = ids[j - 1];
            ids[j - 1] = t;
        }
    for (int i = 0; i < n; i++) {
        char rel[40], fp[160];
        snprintf(rel, sizeof rel, "chats/%d.txt", ids[i]);
        path(fp, sizeof fp, rel);
        titles[i][0] = 0;
        times[i] = 0;
        struct stat st;
        if (!stat(fp, &st)) times[i] = (uint32_t)st.st_mtime;
        FILE *f = fopen(fp, "r");
        if (f) {
            char l[200];
            if (fgets(l, sizeof l, f) && l[0] == 'T' && l[1] == ' ') {
                l[strcspn(l, "\r\n")] = 0;
                unescape_line(l + 2);
                size_t tl = strlen(l + 2);
                if (tl > 63) tl = 63;
                memcpy(titles[i], l + 2, tl);
                titles[i][tl] = 0;
            }
            fclose(f);
        }
    }
    return n;
}

/* -------------------------------------------------------------------------- */
/* JSON                                                                        */

size_t ch_json_esc_len(const char *s, int len)
{
    size_t n = 0;
    for (int i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch == '"' || ch == '\\' || ch == '\n' || ch == '\t' || ch == '\r') n += 2;
        else if (ch < 0x20) n += 6;
        else n++;
    }
    return n;
}

size_t ch_json_esc(char *out, const char *s, int len)
{
    static const char HEX[] = "0123456789abcdef";
    size_t o = 0;
    for (int i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch == '"' || ch == '\\') {
            out[o++] = '\\';
            out[o++] = (char)ch;
        } else if (ch == '\n') {
            out[o++] = '\\';
            out[o++] = 'n';
        } else if (ch == '\t') {
            out[o++] = '\\';
            out[o++] = 't';
        } else if (ch == '\r') {
            out[o++] = '\\';
            out[o++] = 'r';
        } else if (ch < 0x20) {
            memcpy(out + o, "\\u00", 4);
            out[o + 4] = HEX[ch >> 4];
            out[o + 5] = HEX[ch & 15];
            o += 6;
        } else {
            out[o++] = (char)ch;
        }
    }
    return o;
}

/* The value after "key": (spaces allowed) in [json, end), or NULL. */
const char *ch_json_key(const char *json, const char *end, const char *key)
{
    size_t kl = strlen(key);
    for (const char *p = json; p + kl + 2 < end; p++) {
        if (p[0] != '"' || memcmp(p + 1, key, kl) || p[kl + 1] != '"') continue;
        const char *v = p + kl + 2;
        while (v < end && (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n')) v++;
        if (v >= end || *v != ':') continue;
        v++;
        while (v < end && (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n')) v++;
        return v < end ? v : NULL;
    }
    return NULL;
}

static int hexv(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static int put_utf8(char *o, uint32_t cp)
{
    if (cp < 0x80) {
        o[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        o[0] = (char)(0xC0 | (cp >> 6));
        o[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        o[0] = (char)(0xE0 | (cp >> 12));
        o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        o[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    o[0] = (char)(0xF0 | (cp >> 18));
    o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    o[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static uint32_t hex4(const char *p, const char *end)
{
    if (p + 4 > end) return 0xFFFFFFFF;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hexv(p[i]);
        if (h < 0) return 0xFFFFFFFF;
        v = v * 16 + (uint32_t)h;
    }
    return v;
}

/* The string at p (its opening quote) decoded into out (NUL-terminated).
 * Returns its length, or -1 if p is not a string (null, a number...). */
int ch_json_str(const char *p, const char *end, char *out, int n)
{
    if (!p || p >= end || *p != '"' || n <= 0) return -1;
    int o = 0;
    for (p++; p < end && *p != '"'; p++) {
        if (o + 5 >= n) break;
        if (*p != '\\') {
            out[o++] = *p;
            continue;
        }
        if (++p >= end) break;
        switch (*p) {
        case 'n': out[o++] = '\n'; break;
        case 't': out[o++] = '\t'; break;
        case 'r': break;
        case 'b': case 'f': break;
        case 'u': {
            uint32_t cp = hex4(p + 1, end);
            if (cp == 0xFFFFFFFF) break;
            p += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && p + 6 < end && p[1] == '\\' && p[2] == 'u') {
                uint32_t lo = hex4(p + 3, end);
                if (lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    p += 6;
                }
            }
            if (cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD;
            o += put_utf8(out + o, cp);
            break;
        }
        default: out[o++] = *p; break;   /* \" \\ \/ */
        }
    }
    out[o] = 0;
    return o;
}
