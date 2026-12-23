/*
 * KARTS - the characters with their karts, and the props: what kt_mesh.c's
 * shapes put together. All built once, as the game loads.
 *
 * A kart is parts that move apart: the body, the wheels, the driver's trunk
 * and arms, the head. x ahead, y left, z up, metres; the origin on the
 * ground between the wheels.
 */
#pragma once

#include "kt_render.h"

enum { KC_MILA = 0, KC_GECKO, KC_MARTIAN, KC_ROBOT, KC_COUNT };
/* the names are proper ones: the same in every language */
extern const char *const kc_name[KC_COUNT];
extern const uint32_t    kc_color[KC_COUNT];

typedef struct {
    kt_mesh_t body, driver, head;
    kt_mesh_t wheel[2];             /* front, rear */
    kt_mesh_t extra;                /* what each has of its own: a tail, an antenna */
} kc_parts_t;

typedef struct {
    kc_parts_t part[2];             /* near; some metres away, a third of the triangles */
    kt_mesh_t far;                  /* all of it in one, few triangles */
    float wx[2], wy[2], wr[2];      /* where the wheels are, and their radius */
    float seat[3], neck[3], tail[3];
    float pipe[2][3];               /* where the smoke comes out */
} kc_model_t;

extern kc_model_t kc_model[KC_COUNT];

bool kt_models_init(void);
void kt_models_free(void);

/* the props (kt_world.h's KP_*), a metre tall */
const kt_mesh_t *kt_prop_mesh(int kind, int var, bool far);
float kt_prop_reach(int kind);      /* its half width, by its size */

/* what is picked up and thrown */
extern kt_mesh_t kc_capsule[2], kc_yarn[2];       /* near, away */
