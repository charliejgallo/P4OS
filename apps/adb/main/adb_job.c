/*
 * P4OS - ADB: the service thread (adb.h).
 *
 * It lives as long as the app. First it loads the board's key, or makes
 * one (seconds on the board, once). Then, between jobs, it looks at the USB
 * host every second and a half: a device whose configuration has the ADB
 * interface (vendor class, subclass 0x42, protocol 1) or fastboot's
 * (protocol 3) is a phone, and one that just appeared is connected to on
 * its own, so rebooting into the bootloader lands on the fastboot screen.
 *
 * The screens ask for one job at a time (adb_job); it runs here, and leaves
 * its results in ADB_JOBS under the lock for the UI timer to show. Texts for the
 * screen are Spanish keys (N_) translated there, in LVGL's thread: _() here
 * would read the catalog of whatever app is in front.
 */
#include "adb.h"

#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

adb_jobs_t ADB_JOBS;

static void *s_mx;
static volatile bool s_stop, s_alive, s_cancel;
static struct {
    int job;
    char a[256], b[256];
    const char *bkey;           /* b as given: for SHELL, an N_() literal */
    int w, h;
} s_req;
static bool s_auto = true;
static uint8_t s_forgot[8];                 /* addresses the user disconnected */
static char s_dir[96];

void adb_lock(void)
{
    if (!s_mx) s_mx = aos_hal_mutex_create();
    aos_hal_mutex_lock(s_mx);
}
void adb_unlock(void) { aos_hal_mutex_unlock(s_mx); }

uint32_t adb_now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

const char *adb_card_dir(void)
{
    const char *root = aos_hal_path_sd_root();
    if (!root) return NULL;
    snprintf(s_dir, sizeof s_dir, "%s/" ADB_DIR, root);
    mkdir(s_dir, 0777);
    return s_dir;
}

void adb_set_auto(bool on) { s_auto = on; }

void adb_usb_forget(uint8_t addr)
{
    for (int i = 0; i < 8; i++)
        if (!s_forgot[i] || s_forgot[i] == addr) {
            s_forgot[i] = addr;
            return;
        }
}

static bool forgotten(uint8_t addr)
{
    for (int i = 0; i < 8; i++)
        if (s_forgot[i] == addr) return true;
    return false;
}

/* ---- results ---- */

static void finish(bool ok, const char *key, const char *detail)
{
    adb_lock();
    ADB_JOBS.last_job = ADB_JOBS.job;
    ADB_JOBS.last_ok = ok;
    ADB_JOBS.last_key = key;
    snprintf(ADB_JOBS.last_detail, sizeof ADB_JOBS.last_detail, "%s", detail ? detail : "");
    ADB_JOBS.job = ADB_JOB_NONE;
    ADB_JOBS.done = ADB_JOBS.total = 0;
    ADB_JOBS.seq++;
    adb_unlock();
}

static void progress(uint32_t done, uint32_t total)
{
    adb_lock();
    ADB_JOBS.done = done;
    ADB_JOBS.total = total;
    adb_unlock();
}

static void stamp(char *out, int cap)
{
    time_t t = time(NULL);
    struct tm tm;
    if (aos_hal_time_is_valid() && localtime_r(&t, &tm))
        snprintf(out, cap, "%04d%02d%02d-%02d%02d%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                 tm.tm_min, tm.tm_sec);
    else snprintf(out, cap, "t%u", (unsigned)(adb_now_ms() / 1000));
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

/* a path for the shell, between single quotes */
static void quote(char *out, int cap, const char *in)
{
    int o = 0;
    if (o < cap - 1) out[o++] = '\'';
    for (; *in && o < cap - 6; in++) {
        if (*in == '\'') {
            memcpy(out + o, "'\\''", 4);
            o += 4;
        } else out[o++] = *in;
    }
    out[o++] = '\'';
    out[o] = 0;
}

/* ---- the phone's sheet ---- */

static void trim(char *s)
{
    int n = (int)strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\t')) s[--n] = 0;
    int i = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (i) memmove(s, s + i, n - i + 1);
}

static void prop(const char *line, const char *key, char *out, int cap)
{
    /* [ro.product.model]: [Pixel 7] */
    size_t kl = strlen(key);
    if (line[0] != '[' || strncmp(line + 1, key, kl) || line[1 + kl] != ']') return;
    const char *v = strchr(line + 1 + kl, '[');
    if (!v) return;
    v++;
    const char *e = strrchr(v, ']');
    int n = e ? (int)(e - v) : (int)strlen(v);
    if (n >= cap) n = cap - 1;
    if (n <= 0 || out[0]) return;   /* the first that has a value wins */
    memcpy(out, v, n);
    out[n] = 0;
}

/* "12345", "12.5G", "800M": in KB */
static uint32_t kb_of(const char *s)
{
    char *end;
    float v = strtof(s, &end);
    if (end == s) return 0;
    switch (*end) {
    case 'G': case 'g': return (uint32_t)(v * 1024 * 1024);
    case 'M': case 'm': return (uint32_t)(v * 1024);
    case 'T': case 't': return (uint32_t)(v * 1024 * 1024 * 1024);
    default: return (uint32_t)v;
    }
}

static void job_info(void)
{
    int cap = 96 * 1024;
    char *out = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!out) {
        finish(false, N_("No hay memoria"), NULL);
        return;
    }
    int n = adb_shell("getprop; echo ::BAT; dumpsys battery; echo ::DF; df /data; echo ::IP; "
                      "ip -f inet -o addr show 2>/dev/null; echo ::WM; wm size; wm density; echo ::UP; uptime",
                      out, cap, 20000);
    if (n <= 0) {
        free(out);
        finish(false, N_("El dispositivo no contestó"), NULL);
        return;
    }
    adb_info_t in;
    memset(&in, 0, sizeof in);
    in.battery = in.bat_temp = in.bat_mv = -1;
    int sec = 0;
    char ac = 0, usb = 0, wl = 0;
    for (char *line = out; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (!strncmp(line, "::", 2)) {
            sec = !strcmp(line, "::BAT") ? 1 : !strcmp(line, "::DF") ? 2 : !strcmp(line, "::IP") ? 3
                : !strcmp(line, "::WM") ? 4 : !strcmp(line, "::UP") ? 5 : sec;
        } else if (sec == 0) {
            prop(line, "ro.product.manufacturer", in.maker, sizeof in.maker);
            prop(line, "ro.product.model", in.model, sizeof in.model);
            prop(line, "ro.product.brand", in.brand, sizeof in.brand);
            prop(line, "ro.product.device", in.device, sizeof in.device);
            prop(line, "ro.build.version.release", in.release, sizeof in.release);
            prop(line, "ro.build.version.sdk", in.sdk, sizeof in.sdk);
            prop(line, "ro.build.version.security_patch", in.patch, sizeof in.patch);
            prop(line, "ro.build.display.id", in.build, sizeof in.build);
            prop(line, "ro.serialno", in.serial, sizeof in.serial);
            prop(line, "ro.boot.serialno", in.serial, sizeof in.serial);
            prop(line, "ro.product.cpu.abi", in.abi, sizeof in.abi);
        } else if (sec == 1) {
            char *c = strchr(line, ':');
            if (c) {
                *c = 0;
                char *k = line, *v = c + 1;
                trim(k);
                trim(v);
                if (!strcmp(k, "level")) in.battery = atoi(v);
                else if (!strcmp(k, "temperature")) in.bat_temp = atoi(v);
                else if (!strcmp(k, "voltage")) in.bat_mv = atoi(v);
                else if (!strcmp(k, "status")) {
                    int st = atoi(v);
                    snprintf(in.bat_status, sizeof in.bat_status, "%s",
                             st == 2 ? N_("cargando") : st == 3 ? N_("descargando") : st == 4 ? N_("sin cargar")
                             : st == 5 ? N_("llena") : "");
                } else if (!strcmp(k, "AC powered")) ac = !strcmp(v, "true");
                else if (!strcmp(k, "USB powered")) usb = !strcmp(v, "true");
                else if (!strcmp(k, "Wireless powered")) wl = !strcmp(v, "true");
            }
        } else if (sec == 2) {
            /* "Filesystem 1K-blocks Used Available Use% Mounted on" and the
             * line of /data; old phones: "/data 12G 3G 9G 4096" */
            char *tok[8];
            int nt = 0;
            /* split on blanks (strtok is not in the firmware's table) */
            for (char *t = line; *t && nt < 8;) {
                while (*t == ' ' || *t == '\t') *t++ = 0;
                if (!*t) break;
                tok[nt++] = t;
                while (*t && *t != ' ' && *t != '\t') t++;
            }
            if (nt >= 4 && tok[1][0] >= '0' && tok[1][0] <= '9') {
                in.data_total_k = kb_of(tok[1]);
                in.data_used_k = kb_of(tok[2]);
            }
        } else if (sec == 3) {
            /* "30: wlan0    inet 10.20.30.7/24 brd ..." */
            char *p = strstr(line, " inet ");
            if (p && !strstr(line, " lo ") && !in.ip[0]) {
                p += 6;
                while (*p == ' ') p++;
                int k = 0;
                while (p[k] && p[k] != '/' && p[k] != ' ' && k < (int)sizeof in.ip - 1) k++;
                if (strncmp(p, "127.", 4)) {
                    memcpy(in.ip, p, k);
                    in.ip[k] = 0;
                }
            }
        } else if (sec == 4) {
            char *p;
            if ((p = strstr(line, "size:")) && !in.screen[0]) {
                snprintf(in.screen, sizeof in.screen, "%s", p + 5);
                trim(in.screen);
            } else if ((p = strstr(line, "density:")) && !in.density[0]) {
                snprintf(in.density, sizeof in.density, "%s", p + 8);
                trim(in.density);
            }
        } else if (sec == 5 && line[0] && !in.uptime[0]) {
            char *p = strstr(line, "up ");
            snprintf(in.uptime, sizeof in.uptime, "%s", p ? p + 3 : line);
            /* "3 days,  4:17,  0 users,  load average: ..." -> "3 days,  4:17" */
            char *cut = strstr(in.uptime, "user");
            if (!cut) cut = strstr(in.uptime, "load average");
            if (cut) {
                *cut = 0;
                char *c2 = strrchr(in.uptime, ',');
                if (c2 && strstr(line, "user")) *c2 = 0;
            }
            trim(in.uptime);
            int l = (int)strlen(in.uptime);
            if (l && in.uptime[l - 1] == ',') in.uptime[l - 1] = 0;
        }
        line = nl ? nl + 1 : NULL;
    }
    snprintf(in.bat_power, sizeof in.bat_power, "%s", ac ? "AC" : usb ? "USB" : wl ? N_("inalámbrica") : "");
    in.valid = true;
    free(out);
    adb_lock();
    ADB_JOBS.info = in;
    ADB_JOBS.info_seq++;
    adb_unlock();
    finish(true, NULL, NULL);
}

/* ---- packages ---- */

static int pkg_cmp(const void *a, const void *b)
{
    const adb_pkg_t *x = a, *y = b;
    if (x->system != y->system) return x->system ? 1 : -1;
    return strcmp(x->name, y->name);
}

static int add_pkgs(adb_pkg_t *list, int n, const char *text, bool system)
{
    for (const char *p = text; p && *p && n < ADB_PKG_MAX;) {
        const char *nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p);
        if (len > 8 && !strncmp(p, "package:", 8)) {
            int k = len - 8 < (int)sizeof list[n].name - 1 ? len - 8 : (int)sizeof list[n].name - 1;
            memcpy(list[n].name, p + 8, k);
            list[n].name[k] = 0;
            list[n].system = system;
            n++;
        }
        p = nl ? nl + 1 : NULL;
    }
    return n;
}

static void job_pkgs(bool all)
{
    int cap = 128 * 1024;
    char *out = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    adb_pkg_t *list = heap_caps_malloc(ADB_PKG_MAX * sizeof *list, MALLOC_CAP_SPIRAM);
    if (!out || !list) {
        free(out);
        free(list);
        finish(false, N_("No hay memoria"), NULL);
        return;
    }
    int n = 0;
    if (adb_shell("pm list packages -3", out, cap, 20000) < 0) {
        free(out);
        free(list);
        finish(false, N_("El dispositivo no contestó"), NULL);
        return;
    }
    n = add_pkgs(list, n, out, false);
    if (all && adb_shell("pm list packages -s", out, cap, 20000) >= 0) n = add_pkgs(list, n, out, true);
    qsort(list, n, sizeof *list, pkg_cmp);
    free(out);
    adb_lock();
    free(ADB_JOBS.pkgs);
    ADB_JOBS.pkgs = list;
    ADB_JOBS.npkgs = n;
    ADB_JOBS.pkgs_seq++;
    adb_unlock();
    finish(true, NULL, NULL);
}

/* "Success", or the line with "Failure [WHY]" */
static bool pm_result(const char *out, char *detail, int dlen)
{
    if (strstr(out, "Success")) return true;
    const char *f = strstr(out, "Failure");
    if (!f) f = strstr(out, "Error");
    if (!f) f = out;
    int n = 0;
    while (f[n] && f[n] != '\n' && n < dlen - 1) n++;
    memcpy(detail, f, n);
    detail[n] = 0;
    return false;
}

static void job_uninstall(const char *pkg)
{
    char cmd[160], out[512], detail[160] = "";
    snprintf(cmd, sizeof cmd, "pm uninstall %.120s", pkg);
    if (adb_shell(cmd, out, sizeof out, 60000) < 0) {
        finish(false, N_("El dispositivo no contestó"), NULL);
        return;
    }
    bool ok = pm_result(out, detail, sizeof detail);
    if (ok) {
        adb_lock();
        for (int i = 0; i < ADB_JOBS.npkgs; i++)
            if (!strcmp(ADB_JOBS.pkgs[i].name, pkg)) {
                memmove(&ADB_JOBS.pkgs[i], &ADB_JOBS.pkgs[i + 1], (ADB_JOBS.npkgs - i - 1) * sizeof *ADB_JOBS.pkgs);
                ADB_JOBS.npkgs--;
                break;
            }
        ADB_JOBS.pkgs_seq++;
        adb_unlock();
    }
    finish(ok, ok ? N_("Desinstalada") : N_("No se pudo desinstalar"), ok ? pkg : detail);
}

static const char *sync_why(const char *why)
{
    if (!strcmp(why, "card")) return N_("No se pudo escribir en la tarjeta");
    if (!strcmp(why, "cancel")) return N_("Cancelado");
    if (!strcmp(why, "link") || !strcmp(why, "garbled")) return N_("Se cortó la conexión");
    return NULL;
}

static void job_install(const char *local)
{
    static const char TMP[] = "/data/local/tmp/p4os-adb.apk";
    char why[160] = "";
    int s = adb_sync_open();
    if (s < 0) {
        finish(false, N_("El dispositivo no contestó"), NULL);
        return;
    }
    bool ok = adb_sync_send(s, local, TMP, 0100644, progress, &s_cancel, why, sizeof why);
    adb_sync_close(s);
    if (!ok) {
        const char *k = sync_why(why);
        finish(false, k ? k : N_("No se pudo copiar al dispositivo"), k ? NULL : why);
        return;
    }
    adb_lock();
    snprintf(ADB_JOBS.job_arg, sizeof ADB_JOBS.job_arg, "%s", base_name(local));
    ADB_JOBS.job_key = N_("Instalando %s");
    ADB_JOBS.done = ADB_JOBS.total = 0;
    adb_unlock();
    char out[1024], detail[160] = "";
    int n = adb_shell("pm install -r /data/local/tmp/p4os-adb.apk", out, sizeof out, 180000);
    adb_shell("rm -f /data/local/tmp/p4os-adb.apk", why, sizeof why, 5000);
    if (n < 0) {
        finish(false, N_("El dispositivo no contestó"), NULL);
        return;
    }
    ok = pm_result(out, detail, sizeof detail);
    finish(ok, ok ? N_("Instalada") : N_("No se pudo instalar"), ok ? base_name(local) : detail);
}

/* ---- files ---- */

static void job_ls(const char *path)
{
    adb_dent_t *list = heap_caps_malloc(ADB_LS_MAX * sizeof *list, MALLOC_CAP_SPIRAM);
    if (!list) {
        finish(false, N_("No hay memoria"), NULL);
        return;
    }
    char p[260];
    /* a link to a folder (/sdcard) lists with a slash after it */
    int l = (int)strlen(path);
    snprintf(p, sizeof p, "%s%s", path, l && path[l - 1] != '/' ? "/" : "");
    int s = adb_sync_open();
    int n = s < 0 ? -1 : adb_sync_list(s, p, list, ADB_LS_MAX);
    adb_sync_close(s);
    adb_lock();
    free(ADB_JOBS.ls);
    ADB_JOBS.ls = list;
    ADB_JOBS.nls = n < 0 ? 0 : n;
    ADB_JOBS.ls_ok = n >= 0;
    snprintf(ADB_JOBS.ls_path, sizeof ADB_JOBS.ls_path, "%s", path);
    ADB_JOBS.ls_seq++;
    adb_unlock();
    finish(n >= 0, n >= 0 ? NULL : N_("No se pudo leer la carpeta"), NULL);
}

static void job_pull(const char *remote, uint32_t size)
{
    const char *dir = adb_card_dir();
    if (!dir) {
        finish(false, N_("No hay tarjeta"), NULL);
        return;
    }
    char local[320], why[160] = "";
    snprintf(local, sizeof local, "%s/%.200s", dir, base_name(remote));
    int s = adb_sync_open();
    if (s < 0) {
        finish(false, N_("El dispositivo no contestó"), NULL);
        return;
    }
    bool ok = adb_sync_recv(s, remote, local, size, progress, &s_cancel, why, sizeof why);
    /* a RECV cut short leaves the phone sending: the stream goes with it */
    if (ok) adb_sync_close(s);
    else adb_close(s);
    const char *k = ok ? N_("Guardado en la tarjeta: %s") : sync_why(why);
    finish(ok, k ? k : N_("No se pudo bajar"), ok ? local + strlen(aos_hal_path_sd_root()) : why);
}

static void job_push(const char *local, const char *dir)
{
    char remote[320], why[160] = "";
    snprintf(remote, sizeof remote, "%s%s%.200s", dir, dir[0] && dir[strlen(dir) - 1] == '/' ? "" : "/",
             base_name(local));
    int s = adb_sync_open();
    if (s < 0) {
        finish(false, N_("El dispositivo no contestó"), NULL);
        return;
    }
    bool ok = adb_sync_send(s, local, remote, 0100644, progress, &s_cancel, why, sizeof why);
    adb_sync_close(s);
    const char *k = ok ? N_("Subido: %s") : sync_why(why);
    finish(ok, k ? k : N_("No se pudo subir"), ok ? base_name(local) : why);
}

static void job_shell_simple(const char *fmt, const char *path, const char *ok_key, const char *fail_key)
{
    char q[300], cmd[340], out[512];
    quote(q, sizeof q, path);
    snprintf(cmd, sizeof cmd, fmt, q);
    /* the exit status, since a plain shell does not tell it */
    strcat(cmd, " && echo ::OK");
    int n = adb_shell(cmd, out, sizeof out, 20000);
    bool ok = n >= 0 && strstr(out, "::OK");
    char *nl = strchr(out, '\n');
    if (nl) *nl = 0;
    finish(ok, ok ? ok_key : fail_key, ok ? base_name(path) : out);
}

/* ---- the screen ---- */

static void job_shot(int w, int h)
{
    const char *dir = adb_card_dir();
    if (!dir) {
        finish(false, N_("No hay tarjeta"), NULL);
        return;
    }
    char st[24], path[160];
    stamp(st, sizeof st);
    snprintf(path, sizeof path, "%s/captura-%s.png", dir, st);
    bool ok = false;
    int id = adb_open("exec:screencap -p", 512 * 1024, 0);
    if (id >= 0 && adb_wait_open(id, 8000) == 1) {
        FILE *f = fopen(path, "wb");
        uint8_t *buf = heap_caps_malloc(32 * 1024, MALLOC_CAP_SPIRAM);
        uint32_t got = 0, t0 = adb_now_ms();
        if (f && buf) {
            for (;;) {
                int r = adb_read(id, buf, 32 * 1024, 300);
                if (r < 0) break;
                if (r && fwrite(buf, 1, r, f) != (size_t)r) break;
                got += r;
                progress(got, 0);
                if (s_cancel || (int)(adb_now_ms() - t0) > 30000) break;
            }
        }
        if (f) fclose(f);
        free(buf);
        /* a PNG starts with \x89PNG: anything else is an error message */
        f = fopen(path, "rb");
        uint8_t sig[4] = { 0 };
        if (f) {
            fread(sig, 1, 4, f);
            fclose(f);
        }
        ok = got > 64 && sig[0] == 0x89 && sig[1] == 'P';
    }
    if (id >= 0) adb_close(id);
    if (!ok) {
        /* old phones have no exec: the picture goes to a file and comes by sync */
        char out[256];
        adb_shell("screencap -p /data/local/tmp/p4os-adb.png", out, sizeof out, 20000);
        int s = adb_sync_open();
        uint32_t size = 0;
        char why[96];
        if (s >= 0 && adb_sync_stat(s, "/data/local/tmp/p4os-adb.png", NULL, &size, NULL) && size > 64)
            ok = adb_sync_recv(s, "/data/local/tmp/p4os-adb.png", path, size, progress, &s_cancel, why, sizeof why);
        if (s >= 0) adb_sync_close(s);
        adb_shell("rm -f /data/local/tmp/p4os-adb.png", out, sizeof out, 5000);
    }
    if (!ok) {
        remove(path);
        finish(false, N_("No se pudo capturar la pantalla"), NULL);
        return;
    }
    int ow = 0, oh = 0, sw = 0, sh = 0;
    uint16_t *px = aos_hal_image_decode(path, 0, 0, w, h, false, &ow, &oh, &sw, &sh);
    adb_lock();
    if (ADB_JOBS.shot_px) aos_hal_image_free(ADB_JOBS.shot_px);
    ADB_JOBS.shot_px = px;
    ADB_JOBS.shot_w = ow;
    ADB_JOBS.shot_h = oh;
    ADB_JOBS.shot_src_w = sw;
    ADB_JOBS.shot_src_h = sh;
    snprintf(ADB_JOBS.shot_path, sizeof ADB_JOBS.shot_path, "%s", path);
    ADB_JOBS.shot_seq++;
    adb_unlock();
    finish(px != NULL, px ? N_("Guardada en la tarjeta: %s") : N_("No se pudo leer la captura"),
           path + strlen(aos_hal_path_sd_root()));
}

/* ---- the connection ---- */

static void job_reboot(const char *to)
{
    char svc[64], out[128];
    snprintf(svc, sizeof svc, "reboot:%.40s", to);
    adb_service(svc, out, sizeof out, 3000);
    /* it goes away: a clean end, not a lost connection */
    aos_hal_sleep_ms(300);
    adb_conn_disconnect();
    finish(true, N_("Reiniciando el dispositivo"), NULL);
}

static void job_tcpip(void)
{
    char ip[48];
    adb_lock();
    snprintf(ip, sizeof ip, "%s", ADB_JOBS.info.ip);
    adb_unlock();
    char out[128];
    int n = adb_service("tcpip:5555", out, sizeof out, 4000);
    if (n < 0 || !strstr(out, "5555")) {
        finish(false, N_("El dispositivo no aceptó el pedido"), out);
        return;
    }
    if (!ip[0]) {
        finish(true, N_("El dispositivo escucha en el puerto 5555: conectate por su dirección"), NULL);
        return;
    }
    /* the phone drops the USB link and comes back on the network */
    aos_hal_sleep_ms(500);
    adb_conn_disconnect();
    for (int i = 0; i < 8 && !s_stop; i++) {
        aos_hal_sleep_ms(1000);
        if (adb_conn_connect_tcp(ip, ADB_PORT)) {
            aos_hal_pref_set_str("adb_host", ip);
            break;
        }
    }
    finish(true, N_("Por Wi-Fi: %s"), ip);
}

/* ---- fastboot ---- */

typedef struct {
    char *buf;
    int n, cap;
} vars_t;

static void var_line(const char *line, void *ud)
{
    vars_t *v = ud;
    int l = (int)strlen(line);
    if (v->n + l + 2 > v->cap) return;
    memcpy(v->buf + v->n, line, l);
    v->n += l;
    v->buf[v->n++] = '\n';
    v->buf[v->n] = 0;
}

static void job_fb_vars(void)
{
    vars_t v = { heap_caps_malloc(ADB_VARS_MAX, MALLOC_CAP_SPIRAM), 0, ADB_VARS_MAX };
    if (!v.buf) {
        finish(false, N_("No hay memoria"), NULL);
        return;
    }
    v.buf[0] = 0;
    char resp[128];
    bool ok = adb_fb_cmd("getvar:all", resp, sizeof resp, var_line, &v, 20000);
    if (!ok && v.n == 0) {
        /* some bootloaders have no "all": the ones that matter, one by one */
        static const char *const VARS[] = { "product", "serialno", "version-bootloader", "version-baseband",
                                            "unlocked", "secure", "current-slot", "max-download-size", NULL };
        for (int i = 0; VARS[i]; i++) {
            char cmd[48], line[200];
            snprintf(cmd, sizeof cmd, "getvar:%s", VARS[i]);
            if (adb_fb_cmd(cmd, resp, sizeof resp, NULL, NULL, 5000)) {
                snprintf(line, sizeof line, "%s: %s", VARS[i], resp);
                var_line(line, &v);
                ok = true;
            }
        }
    }
    adb_lock();
    free(ADB_JOBS.vars);
    ADB_JOBS.vars = v.buf;
    ADB_JOBS.nvars = v.n;
    ADB_JOBS.vars_seq++;
    adb_unlock();
    finish(ok, ok ? NULL : N_("El bootloader no contestó"), ok ? NULL : resp);
}

static void job_fb_flash(const char *part, const char *path)
{
    char why[160] = "";
    bool ok = adb_fb_flash(part, path, progress, &s_cancel, why, sizeof why);
    const char *k = ok ? N_("Grabado: %s") : !strcmp(why, "toobig") ? N_("La imagen es más grande de lo que el bootloader recibe de una vez")
                  : !strcmp(why, "cancel") ? N_("Cancelado: el bootloader quedó esperando, reconectá")
                  : !strcmp(why, "card") ? N_("No se pudo leer la imagen") : N_("No se pudo grabar");
    finish(ok, k, ok ? part : why);
}

static void job_fb_cmd(const char *cmd)
{
    char resp[160];
    bool ok = adb_fb_cmd(cmd, resp, sizeof resp, NULL, NULL, 120000);
    /* older bootloaders unlock with oem */
    if (!ok && !strncmp(cmd, "flashing ", 9) && adb_fb_state() == ADB_ONLINE) {
        char alt[48];
        snprintf(alt, sizeof alt, "oem %s", cmd + 9);
        ok = adb_fb_cmd(alt, resp, sizeof resp, NULL, NULL, 120000);
    }
    bool reboot = !strncmp(cmd, "reboot", 6);
    if (reboot && ok) adb_fb_disconnect();
    finish(ok, ok ? (reboot ? N_("Reiniciando el dispositivo") : N_("Hecho: %s")) : N_("El bootloader no aceptó: %s"),
           ok ? (reboot ? NULL : cmd) : resp);
}

/* ---- the USB scan ---- */

/* the configuration descriptor's ADB or fastboot interface */
static bool parse_config(const uint8_t *d, int len, adb_usbdev_t *out)
{
    int i = 0;
    bool in_ours = false;
    out->ep_in = out->ep_out = 0;
    while (i + 2 <= len && d[i] >= 2) {
        uint8_t l = d[i], type = d[i + 1];
        if (i + l > len) break;
        if (type == 4 && l >= 9) {
            if (in_ours && out->ep_in && out->ep_out) return true;
            in_ours = d[i + 5] == 0xFF && d[i + 6] == 0x42 && (d[i + 7] == 1 || d[i + 7] == 3) && d[i + 3] == 0;
            if (in_ours) {
                out->intf = d[i + 2];
                out->kind = d[i + 7] == 1 ? ADB_USB_ADB : ADB_USB_FASTBOOT;
                out->ep_in = out->ep_out = 0;
            }
        } else if (type == 5 && l >= 7 && in_ours && (d[i + 3] & 3) == 2) {
            uint8_t ep = d[i + 2];
            if (ep & 0x80) out->ep_in = ep;
            else out->ep_out = ep;
            out->mps = (uint16_t)(d[i + 4] | (d[i + 5] & 7) << 8);
        }
        i += l;
    }
    return in_ours && out->ep_in && out->ep_out;
}

static struct {
    uint8_t addr;
    uint16_t vid, pid;
    bool phone;
    adb_usbdev_t dev;
} s_seen[8];

static void usb_scan(void)
{
    aos_usb_dev_t list[8];
    int n = aos_hal_usb_devices(list, 8);
    if (n < 0) n = 0;
    adb_usbdev_t found[4];
    int nf = 0;
    for (int i = 0; i < n; i++) {
        aos_usb_dev_t *u = &list[i];
        int k = -1;
        for (int j = 0; j < 8; j++)
            if (s_seen[j].addr == u->addr && s_seen[j].vid == u->vid && s_seen[j].pid == u->pid) k = j;
        if (k < 0) {
            /* new: look inside, unless one of the board's drivers has it */
            for (int j = 0; j < 8 && k < 0; j++)
                if (!s_seen[j].addr) k = j;
            if (k < 0) continue;
            memset(&s_seen[k], 0, sizeof s_seen[k]);
            s_seen[k].addr = u->addr;
            s_seen[k].vid = u->vid;
            s_seen[k].pid = u->pid;
            if (u->uses[0] || u->cls == 9) continue;
            aos_usb_raw_t *r = aos_hal_usb_raw_open(u->addr, "ADB");
            if (!r) continue;
            uint8_t *cfg = malloc(1024);
            int got = cfg ? aos_hal_usb_raw_control(r, 0x80, 6, 0x0200, 0, cfg, 9, 1000) : -1;
            if (got == 9) {
                int total = cfg[2] | cfg[3] << 8;
                if (total > 1024) total = 1024;
                got = aos_hal_usb_raw_control(r, 0x80, 6, 0x0200, 0, cfg, (uint16_t)total, 1000);
                adb_usbdev_t d;
                memset(&d, 0, sizeof d);
                if (got > 9 && parse_config(cfg, got, &d)) {
                    d.addr = u->addr;
                    d.vid = u->vid;
                    d.pid = u->pid;
                    snprintf(d.name, sizeof d.name, "%.24s%s%.36s", u->vendor, u->vendor[0] && u->product[0] ? " " : "",
                             u->product);
                    if (!d.name[0]) snprintf(d.name, sizeof d.name, "%04x:%04x", u->vid, u->pid);
                    s_seen[k].phone = true;
                    s_seen[k].dev = d;
                    aos_hal_log("adb", "USB %u: %s, %s on interface %u (%02x/%02x, %u bytes)", u->addr, d.name,
                                d.kind == ADB_USB_ADB ? "adb" : "fastboot", d.intf, d.ep_in, d.ep_out, d.mps);
                }
            }
            free(cfg);
            aos_hal_usb_raw_close(r);
        }
        if (s_seen[k].phone && nf < 4) found[nf++] = s_seen[k].dev;
    }
    /* forget what was unplugged */
    for (int j = 0; j < 8; j++) {
        if (!s_seen[j].addr) continue;
        bool there = false;
        for (int i = 0; i < n; i++)
            if (list[i].addr == s_seen[j].addr) there = true;
        if (!there) {
            for (int f = 0; f < 8; f++)
                if (s_forgot[f] == s_seen[j].addr) s_forgot[f] = 0;
            memset(&s_seen[j], 0, sizeof s_seen[j]);
        }
    }
    adb_lock();
    if (nf != ADB_JOBS.nusb || memcmp(found, ADB_JOBS.usb, nf * sizeof *found)) ADB_JOBS.seq++;
    memcpy(ADB_JOBS.usb, found, nf * sizeof *found);
    ADB_JOBS.nusb = nf;
    adb_unlock();

    /* a dead USB connection lets go of its device */
    adb_fb_info_t fi;
    adb_fb_info(&fi);
    if (fi.state == ADB_FAILED && fi.usb) adb_fb_disconnect();
    int as = adb_conn_state();
    /* connect on its own to what just appeared */
    if (!s_auto || (as != ADB_OFF && as != ADB_FAILED) || adb_fb_state() == ADB_ONLINE) return;
    for (int i = 0; i < nf; i++) {
        if (forgotten(found[i].addr)) continue;
        if (as == ADB_FAILED) adb_conn_disconnect();
        if (found[i].kind == ADB_USB_ADB) {
            if (adb_key_ready()) adb_conn_connect_usb(&found[i]);
        } else {
            char why[32];
            adb_fb_connect_usb(&found[i], why, sizeof why);
        }
        adb_lock();
        ADB_JOBS.seq++;
        adb_unlock();
        break;
    }
}

/* ---- the thread ---- */

static void run(int job)
{
    s_cancel = false;
    switch (job) {
    case ADB_JOB_INFO: job_info(); break;
    case ADB_JOB_PKGS: job_pkgs(s_req.w != 0); break;
    case ADB_JOB_UNINSTALL: job_uninstall(s_req.a); break;
    case ADB_JOB_INSTALL: job_install(s_req.a); break;
    case ADB_JOB_LS: job_ls(s_req.a); break;
    case ADB_JOB_PULL: job_pull(s_req.a, (uint32_t)s_req.w); break;
    case ADB_JOB_PUSH: job_push(s_req.a, s_req.b); break;
    case ADB_JOB_RM: job_shell_simple("rm -rf %s", s_req.a, N_("Borrado: %s"), N_("No se pudo borrar: %s")); break;
    case ADB_JOB_MKDIR: job_shell_simple("mkdir -p %s", s_req.a, N_("Carpeta creada: %s"), N_("No se pudo crear: %s")); break;
    case ADB_JOB_SHOT: job_shot(s_req.w, s_req.h); break;
    case ADB_JOB_REBOOT: job_reboot(s_req.a); break;
    case ADB_JOB_TCPIP: job_tcpip(); break;
    case ADB_JOB_FB_VARS: job_fb_vars(); break;
    case ADB_JOB_FB_FLASH: job_fb_flash(s_req.a, s_req.b); break;
    case ADB_JOB_FB_CMD: job_fb_cmd(s_req.a); break;
    case ADB_JOB_NEWKEY: {
        adb_lock();
        ADB_JOBS.key_making = true;
        adb_unlock();
        bool ok = adb_key_new(&s_stop);
        adb_lock();
        ADB_JOBS.key_making = false;
        ADB_JOBS.key_ready = adb_key_ready();
        adb_key_fingerprint(ADB_JOBS.key_fp, sizeof ADB_JOBS.key_fp);
        adb_unlock();
        finish(ok, ok ? N_("Clave nueva lista: el dispositivo la va a preguntar otra vez") : N_("No se pudo crear la clave"), NULL);
        break;
    }
    case ADB_JOB_FB_CONNECT: {
        char why[32] = "";
        bool ok = adb_fb_connect_tcp(s_req.a, s_req.w, why, sizeof why);
        finish(ok, ok ? NULL : N_("Fastboot: %s"), ok ? NULL : why);
        break;
    }
    case ADB_JOB_SHELL: {
        /* a one-line command whose first line of output is the answer */
        char out[512];
        int n = adb_shell(s_req.a, out, sizeof out, 20000);
        char *nl = strchr(out, '\n');
        if (nl) *nl = 0;
        bool ok = n >= 0 && !strstr(out, "Error") && !strstr(out, "not found") && !strstr(out, "Exception") && !strstr(out, "aborted");
        finish(ok, ok ? s_req.bkey : N_("El dispositivo contestó: %s"), ok ? "" : out);
        break;
    }
    default: finish(false, NULL, NULL); break;
    }
}

static void svc_main(void *arg)
{
    (void)arg;
    adb_lock();
    ADB_JOBS.key_making = !adb_key_ready();
    adb_unlock();
    bool ok = adb_key_load_or_make(&s_stop);
    adb_lock();
    ADB_JOBS.key_making = false;
    ADB_JOBS.key_ready = ok;
    adb_key_fingerprint(ADB_JOBS.key_fp, sizeof ADB_JOBS.key_fp);
    ADB_JOBS.seq++;
    adb_unlock();
    uint32_t last_scan = 0;
    while (!s_stop) {
        adb_lock();
        int job = ADB_JOBS.job;
        adb_unlock();
        if (job != ADB_JOB_NONE) {
            run(job);
            continue;
        }
        if (adb_now_ms() - last_scan > 1500) {
            last_scan = adb_now_ms();
            usb_scan();
        }
        aos_hal_sleep_ms(30);
    }
    s_alive = false;
}

bool adb_svc_start(void)
{
    if (s_alive) return true;
    s_stop = false;
    s_alive = true;
    if (!aos_hal_thread_start("adb_svc", svc_main, NULL, 16384, 3)) {
        s_alive = false;
        return false;
    }
    return true;
}

void adb_svc_stop(void)
{
    s_stop = true;
    s_cancel = true;
    for (int i = 0; i < 800 && s_alive; i++) aos_hal_sleep_ms(10);
    adb_conn_disconnect();
    adb_fb_disconnect();
    adb_lock();
    free(ADB_JOBS.pkgs);
    free(ADB_JOBS.ls);
    free(ADB_JOBS.vars);
    if (ADB_JOBS.shot_px) aos_hal_image_free(ADB_JOBS.shot_px);
    memset(&ADB_JOBS, 0, sizeof ADB_JOBS);
    adb_unlock();
    memset(s_seen, 0, sizeof s_seen);
}

bool adb_job(int job, const char *a, const char *b, int w, int h)
{
    adb_lock();
    if (ADB_JOBS.job != ADB_JOB_NONE) {
        adb_unlock();
        return false;
    }
    snprintf(s_req.a, sizeof s_req.a, "%s", a ? a : "");
    snprintf(s_req.b, sizeof s_req.b, "%s", b ? b : "");
    s_req.bkey = b;
    s_req.w = w;
    s_req.h = h;
    ADB_JOBS.job = job;
    ADB_JOBS.done = ADB_JOBS.total = 0;
    ADB_JOBS.job_key = NULL;
    ADB_JOBS.job_arg[0] = 0;
    switch (job) {
    case ADB_JOB_INFO: ADB_JOBS.job_key = N_("Leyendo el dispositivo"); break;
    case ADB_JOB_PKGS: ADB_JOBS.job_key = N_("Leyendo las apps"); break;
    case ADB_JOB_UNINSTALL: ADB_JOBS.job_key = N_("Desinstalando %s"); break;
    case ADB_JOB_INSTALL: ADB_JOBS.job_key = N_("Copiando %s al dispositivo"); break;
    case ADB_JOB_LS: ADB_JOBS.job_key = N_("Leyendo %s"); break;
    case ADB_JOB_PULL: ADB_JOBS.job_key = N_("Bajando %s"); break;
    case ADB_JOB_PUSH: ADB_JOBS.job_key = N_("Subiendo %s"); break;
    case ADB_JOB_RM: ADB_JOBS.job_key = N_("Borrando %s"); break;
    case ADB_JOB_SHOT: ADB_JOBS.job_key = N_("Capturando la pantalla"); break;
    case ADB_JOB_TCPIP: ADB_JOBS.job_key = N_("Pasando a Wi-Fi"); break;
    case ADB_JOB_FB_VARS: ADB_JOBS.job_key = N_("Leyendo las variables"); break;
    case ADB_JOB_FB_FLASH: ADB_JOBS.job_key = N_("Grabando %s"); break;
    case ADB_JOB_FB_CMD: ADB_JOBS.job_key = N_("Mandando %s"); break;
    case ADB_JOB_NEWKEY: ADB_JOBS.job_key = N_("Creando la clave de la placa"); break;
    case ADB_JOB_FB_CONNECT: ADB_JOBS.job_key = N_("Conectando con %s"); break;
    case ADB_JOB_SHELL: ADB_JOBS.job_key = N_("Mandando %s"); break;
    default: break;
    }
    const char *arg = job == ADB_JOB_FB_FLASH || job == ADB_JOB_LS || job == ADB_JOB_FB_CMD || job == ADB_JOB_SHELL ||
                      job == ADB_JOB_FB_CONNECT ? s_req.a : base_name(s_req.a);
    snprintf(ADB_JOBS.job_arg, sizeof ADB_JOBS.job_arg, "%.95s", arg);
    adb_unlock();
    return true;
}

void adb_job_cancel(void) { s_cancel = true; }
