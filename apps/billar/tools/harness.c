/*
 * BILLAR - the board against itself, with no screen: whole games of every
 * mode at every level, to see the rules end and the levels in order.
 *
 *   cc -O2 -DBI_HOST -I apps/billar/main -o /tmp/bh apps/billar/tools/harness.c \
 *      apps/billar/main/bi_phys.c apps/billar/main/bi_game.c apps/billar/main/bi_ai.c -lm
 *   /tmp/bh [mode 0..2] [level a] [level b] [games]
 */
#include "bi_ai.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv)
{
    int mode = argc > 1 ? atoi(argv[1]) : 0;
    int la = argc > 2 ? atoi(argv[2]) : 3, lb = argc > 3 ? atoi(argv[3]) : 3;
    int games = argc > 4 ? atoi(argv[4]) : 10;
    static bi_game_t g, w;
    static bi_ai_t ai;
    int wins[2] = { 0, 0 }, shots_total = 0, fouls = 0, stuck = 0;
    double think = 0, think_max = 0;
    long sims = 0;
    int decisions = 0;
    for (int n = 0; n < games; n++) {
        g.ai[0] = g.ai[1] = true;
        g.nplayers = 2;
        bi_game_new(&g, mode, mode == 2 ? 10 : 0, 1000 + n * 7919);
        int shots = 0;
        while (g.state != GS_OVER && shots < 400) {
            g.level = g.cur == 0 ? la : lb;
            double t0 = now();
            bi_ai_begin(&ai, &g, &w, 99 + shots + n * 131);
            while (!bi_ai_step(&ai, &g, 8)) {}
            double dt = now() - t0;
            think += dt;
            if (dt > think_max) think_max = dt;
            sims += ai.sims;
            decisions++;
            if (ai.place) {
                if (!bi_game_place(&g, ai.px, ai.py)) printf("  placement refused (%.2f, %.2f)\n", ai.px, ai.py);
            }
            g.aim = ai.aim;
            g.spin_a = ai.a;
            g.spin_b = ai.b;
            bi_game_shoot(&g, ai.speed);
            g.sim.quiet = true;
            bi_sim_run(&g.sim, 40);
            if (bi_sim_moving(&g.sim)) stuck++;
            bi_game_shot_end(&g);
            fouls += g.foul;
            shots++;
        }
        shots_total += shots;
        if (g.winner >= 0) wins[g.winner]++;
        printf("game %d: winner %d after %d shots (score %d-%d, innings %d) %s\n", n, g.winner, shots, g.score[0], g.score[1],
               g.innings, g.msg ? g.msg : "");
    }
    printf("mode %d, levels %d vs %d: %d-%d, %.1f shots a game, %d fouls, %d stuck; thinking %.1f ms avg, %.0f ms max, %.1f sims a shot\n",
           mode, la, lb, wins[0], wins[1], (double)shots_total / games, fouls, stuck, think * 1000 / decisions, think_max * 1000,
           (double)sims / decisions);
    return 0;
}
