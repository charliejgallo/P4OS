/* quick checks of the physics on the Mac:
 *   cc -O2 -DBI_HOST -I apps/billar/main -o /tmp/pt apps/billar/tools/phys_test.c apps/billar/main/bi_phys.c -lm */
#include "bi_phys.h"
#include <stdio.h>

static void show(const char *what, bi_sim_t *s, int n)
{
    printf("%-34s t=%.2fs", what, s->time);
    for (int i = 0; i < n; i++) printf("  b%d (%.3f,%.3f) st%d pk%d", i, s->b[i].x, s->b[i].y, s->b[i].st, s->b[i].pocket);
    printf("\n");
}

int main(void)
{
    bi_table_t t;
    bi_table_pool(&t);
    bi_sim_t s;
    float R = t.R;

    /* a straight shot along the long rail into the corner */
    bi_sim_init(&s, &t, 2);
    s.b[0].x = 0.3f; s.b[0].y = -0.5f;
    s.b[1].x = 0.3f + (0.635f - 0.3f) * 0.5f; s.b[1].y = 0.2f;
    {
        float px = t.pk[3].ax, py = t.pk[3].ay;
        float ox = s.b[1].x, oy = s.b[1].y;
        float dx = px - ox, dy = py - oy, l = sqrtf(dx*dx+dy*dy);
        float gx = ox - dx / l * 2 * R, gy = oy - dy / l * 2 * R;
        bi_sim_strike(&s, 0, gx - s.b[0].x, gy - s.b[0].y, 2.0f, 0, 0);
        bi_sim_run(&s, 20);
        show("cut into the top right corner", &s, 2);
    }
    /* straight: stun, draw, follow */
    const char *names[3] = { "stun (b=-0.2)", "draw (b=-0.45)", "follow (b=+0.45)" };
    float bs[3] = { -0.2f, -0.45f, 0.45f };
    for (int k = 0; k < 3; k++) {
        bi_sim_init(&s, &t, 2);
        s.b[0].x = 0; s.b[0].y = -0.6f;
        s.b[1].x = 0; s.b[1].y = 0.0f;
        bi_sim_strike(&s, 0, 0, 1, 2.5f, 0, bs[k]);
        bi_sim_run(&s, 20);
        show(names[k], &s, 2);
    }
    /* a rail at 45 degrees, no side, right, left */
    float as[3] = { 0, 0.4f, -0.4f };
    for (int k = 0; k < 3; k++) {
        bi_sim_init(&s, &t, 1);
        s.b[0].x = 0; s.b[0].y = -0.3f;
        bi_sim_strike(&s, 0, 1, 1, 1.5f, as[k], 0);
        int guard = 0;
        while (s.shot.cue_cush == 0 && guard++ < 40000) bi_sim_step(&s);
        float vx = s.b[0].vx, vy = s.b[0].vy;
        for (int i = 0; i < 200; i++) bi_sim_step(&s);
        printf("45 deg into the right rail, side %+.1f: leaves at (%.2f, %.2f) -> angle %.1f deg (then %.2f,%.2f)\n", as[k],
               vx, vy, atan2f(vy, -vx) * 57.3f, s.b[0].vx, s.b[0].vy);
    }
    /* how far a ball rolls at each speed */
    for (float v = 0.5f; v < 8.1f; v *= 2) {
        bi_sim_init(&s, &t, 1);
        s.b[0].x = 0.2f; s.b[0].y = -1.2f;
        bi_sim_strike(&s, 0, 0, 1, v, 0, 0);
        bi_sim_run(&s, 60);
        printf("speed %.1f m/s: %.1f s, cushions %d, ends at (%.2f, %.2f)\n", v, s.time, s.shot.cue_cush, s.b[0].x, s.b[0].y);
    }
    /* the break: a rack of 15 */
    bi_sim_init(&s, &t, 16);
    s.b[0].x = 0.1f; s.b[0].y = -t.L / 4;
    int n = 1;
    float gap = 0.0002f, D = 2 * R + gap;
    for (int row = 0; row < 5; row++)
        for (int k = 0; k <= row; k++) {
            s.b[n].x = (k - row * 0.5f) * D;
            s.b[n].y = t.L / 4 + row * D * 0.8660254f;
            n++;
        }
    bi_sim_strike(&s, 0, -0.1f, t.L / 2, 7.5f, 0, -0.1f);
    int ev = 0;
    while (bi_sim_moving(&s) && s.time < 30) { bi_sim_step(&s); ev += s.nev; s.nev = 0; }
    printf("break: %.1f s, %d events, pocketed %d:", s.time, ev, s.shot.npot);
    for (int i = 0; i < s.shot.npot; i++) printf(" %d(pk%d)", s.shot.pot[i], s.shot.pot_pk[i]);
    printf(", cue at (%.2f,%.2f) st %d\n", s.b[0].x, s.b[0].y, s.b[0].st);
    /* down the rail into the corner, slowly, hugging it */
    bi_sim_init(&s, &t, 1);
    s.b[0].x = t.W / 2 - R - 0.001f; s.b[0].y = 0.4f;
    bi_sim_strike(&s, 0, 0, 1, 1.2f, 0, 0);
    bi_sim_run(&s, 20);
    show("hugging the rail into the corner", &s, 1);
    /* at the side pocket's mouth from straight across */
    bi_sim_init(&s, &t, 1);
    s.b[0].x = 0; s.b[0].y = 0;
    bi_sim_strike(&s, 0, 1, 0, 1.0f, 0, 0);
    bi_sim_run(&s, 20);
    show("straight into the side pocket", &s, 1);
    /* at a side pocket's jaw: should rattle out */
    bi_sim_init(&s, &t, 1);
    s.b[0].x = 0; s.b[0].y = 0.08f;
    bi_sim_strike(&s, 0, 1, 0.0f, 1.0f, 0, 0);
    bi_sim_run(&s, 20);
    show("at the side pocket's jaw (y=.08)", &s, 1);
    /* carom: a long ball with right english around the table */
    bi_table_t c;
    bi_table_carom(&c);
    bi_sim_init(&s, &c, 1);
    s.b[0].x = 0.2f; s.b[0].y = -0.9f;
    bi_sim_strike(&s, 0, 0.5f, 1, 4.0f, 0.3f, 0.2f);
    bi_sim_run(&s, 60);
    printf("carom 4 m/s: %.1f s, %d cushions\n", s.time, s.shot.cue_cush);
    return 0;
}
