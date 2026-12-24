/*
 * A look at Karts' world without the system: draws it from a place of the
 * circuit, from above, or a kart on a turntable, into PPM files. For whoever
 * changes the world or a model; nothing of the app needs it.
 *
 *   cc -O2 -std=gnu11 -DKT_HOST -I main -o look tools/look.c main/kt_render.c main/kt_tex.c main/kt_track.c \
 *      main/kt_world.c main/kt_seen.c main/kt_mesh.c main/kt_models.c main/kt_mem.c main/kt_theme.c -lm
 *   KT_WORLD=n (0 to 3) picks the world
 *   ./look out.ppm road <metres along> [<metres to the left> <up> <turn, degrees> <pitch, degrees>]
 *   ./look out.ppm air <x> <y> <z> <turn> <pitch>
 *   ./look out.ppm kart <which> <turn> [1: the coarse one]
 */
#include "kt_mem.h"
#include "kt_models.h"
#include "kt_render.h"
#include "kt_tex.h"
#include "kt_theme.h"
#include "kt_track.h"
#include "kt_world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

uint32_t ktr_now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000000 + t.tv_nsec / 1000);
}

static void put(kt_scene_t *s, const kt_mesh_t *m, const float o[3], float yaw, float scale, const float at[3])
{
    if (!m->nt) return;
    float c = cosf(yaw) * scale, n = sinf(yaw) * scale;
    kt_item_t *it = &s->item[s->nitem++];
    memset(it, 0, sizeof *it);
    it->m = m;
    it->ax[0] = c, it->ax[1] = n;
    it->ay[0] = -n, it->ay[1] = c;
    it->az[2] = scale;
    it->o[0] = o[0] + at[0] * c - at[1] * n;
    it->o[1] = o[1] + at[0] * n + at[1] * c;
    it->o[2] = o[2] + at[2] * scale;
    it->dim = 1;
}

int main(int argc, char **argv)
{
    enum { W = 1280, H = 720, DW = 640, DH = 360 };
    if (argc < 4) return 1;
    float a[6] = { 0 };
    for (int i = 0; i < 6 && i + 3 < argc; i++) a[i] = (float)atof(argv[i + 3]);
    if (getenv("KT_WORLD")) kt_theme_set(atoi(getenv("KT_WORLD")));
    const char *bad = !ktr_init(DW, DH) ? "render" : !kx_init(NULL) ? "textures" : !kt_models_init() ? "models" : !kt_track_init(kt_world_id) ? "track" : !kt_world_init(NULL, NULL, NULL) ? "world" : NULL;
    if (bad) {
        fprintf(stderr, "no %s\n", bad);
        return 2;
    }
    fprintf(stderr, "pieces %d props %d tris %d list %d/%d shape %u us seen %u us, %zu KB of world, %zu in all\n", kw_info.pieces, kw_info.props,
            kw_info.tris, kw_info.list_mean, kw_info.list_max, kw_info.us_shape, kw_info.us_seen, kw_info.bytes / 1024, kt_mem_used() / 1024);
    kt_scene_t s;
    ktr_scene_alloc(&s);
    kt_cam_t c = { .tanfov = 0.80f, .pitch = -0.12f };
    ktr_time = 3;
    int seg = 0;
    bool road = !strcmp(argv[2], "road");
    kt_on_t o;
    if (road) {
        kt_track_at(a[0], a[1], &o, &c.x, &c.y);
        c.z = o.z + (argc > 5 ? a[2] : 2.3f);
        c.yaw = atan2f(o.ty, o.tx) + a[3] * 0.0174533f;
        if (argc > 7) c.pitch = a[4] * 0.0174533f;
        seg = o.seg;
    } else if (!strcmp(argv[2], "air")) {
        c.x = a[0], c.y = a[1], c.z = a[2], c.yaw = a[3] * 0.0174533f, c.pitch = a[4] * 0.0174533f;
    } else {
        float x, y;
        kt_track_at(100, 0, &o, &x, &y);
        c.tanfov = 0.42f;
        c.yaw = 0.05f;
        c.pitch = -0.28f;
        c.x = x - 3.6f, c.y = y, c.z = o.z + 1.65f;
        seg = o.seg;
    }
    ktr_view(&c, 0, 0, DW, DH, &s.v);
    if (!strcmp(argv[2], "kart")) {
        float p[3] = { c.x + 3.6f, c.y + 0.15f, o.z + 0.04f }, yaw = a[1] * 0.0174533f, z[3] = { 0 };
        const kc_model_t *m = &kc_model[(int)a[0] % KC_COUNT];
        const kc_parts_t *t = &m->part[a[2] > 0 ? 1 : 0];
        put(&s, &t->body, p, yaw, 1, z);
        put(&s, &t->driver, p, yaw, 1, m->seat);
        put(&s, &t->head, p, yaw, 1, m->neck);
        put(&s, &t->extra, p, yaw, 1, m->tail);
        for (int i = 0; i < 4; i++) {
            float w[3] = { m->wx[i >> 1], (i & 1) ? m->wy[i >> 1] : -m->wy[i >> 1], m->wr[i >> 1] };
            put(&s, &t->wheel[i >> 1], p, yaw, 1, w);
        }
        fprintf(stderr, "body %d driver %d head %d wheels %d extra %d far %d triangles\n", t->body.nt, t->driver.nt, t->head.nt, t->wheel[0].nt, t->extra.nt, m->far.nt);
    }
    kt_world_view(&s, seg, road);
    static uint16_t out[W * H] __attribute__((aligned(64)));
    kt_prof_t p;
    kt_scene_t *sc[1] = { &s };
    ktr_frame(sc, 1, out, DW, DH, NULL, NULL, &p);
    fprintf(stderr, "items %u verts %u tris %u px %u dropped %u geo %u bands %u us\n", p.items, p.verts, p.tris, p.px, p.dropped, p.us_geo, p.us_bands);
    FILE *f = fopen(argv[1], "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint16_t q = out[y / 2 * DW + x / 2];
            uint8_t b[3] = { (uint8_t)((q >> 11) << 3), (uint8_t)(((q >> 5) & 63) << 2), (uint8_t)((q & 31) << 3) };
            fwrite(b, 1, 3, f);
        }
    fclose(f);
    return 0;
}
