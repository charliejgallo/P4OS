/*
 * PUENTES - the bridge as the player draws it, and the physics that tests it.
 *
 * The design is joints on a half-metre grid and beams between them; the
 * level's anchors are its first joints and cannot move. The test turns it
 * into particles and distance constraints (XPBD: positions projected in
 * small substeps, each constraint with the compliance of its material), so
 * steel hardly gives, wood gives more, a cable only pulls and a hydraulic
 * changes its own length while a boat goes under. Every beam's force comes
 * out of its multiplier; a beam that holds more than its limit for a few
 * milliseconds breaks in two halves that keep hanging from their joints.
 *
 * The vehicles are particles too: two wheels and two corners of the body,
 * held by stiff constraints, the wheels rolling on the road beams and on the
 * banks (their weight goes into the joints at both ends of the beam under
 * them, by where it is), the motor pushing through the friction of the
 * contact. The rest of the bridge stands beside the road, as a truss does:
 * the body's corners only meet the ground.
 *
 * Nothing here knows the HAL: the board runs it in a thread of its own,
 * the Mac's test (tools/pu_test.c) runs it as fast as it can.
 */
#pragma once

#include "pu_level.h"

#define PU_DES_NODES  180
#define PU_DES_BEAMS  360
#define PU_MAX_PTS    (PU_DES_NODES + 2 * PU_DES_BEAMS / 3 + 40)
#define PU_MAX_BEAMS  (PU_DES_BEAMS + PU_DES_BEAMS / 3 + 64)
#define PU_MAX_VEH    6
#define PU_MAX_FX     240
#define PU_CAND       64
#define PU_HZ         60
#define PU_SUB        16

typedef struct {
    float kg_m;         /* mass per metre */
    float cost_m;       /* $ per metre */
    float k;            /* stiffness: N per unit of strain */
    float tmax, cmax;   /* N it holds pulled, pushed */
    float maxlen;       /* m */
    float thick;        /* m, as it is drawn (and the road's surface) */
    uint32_t rgb;       /* its colour in the toolbar */
} pu_mat_t;

extern const pu_mat_t PU_MAT[PU_MATS];
#define PU_JOINT_COST 40

/* --------------------------------------------------------------------------
 * The design
 * -------------------------------------------------------------------------- */

typedef struct {
    int      nn, nb, nanch;
    int16_t  gx[PU_DES_NODES], gy[PU_DES_NODES];
    uint16_t ba[PU_DES_BEAMS], bb[PU_DES_BEAMS];
    uint8_t  bm[PU_DES_BEAMS];
} pu_design_t;

enum {
    PU_ADD_OK = 0,
    PU_ADD_SAME,        /* both ends on one joint */
    PU_ADD_LONG,        /* longer than the material allows */
    PU_ADD_DUP,         /* that beam is there already */
    PU_ADD_GROUND,      /* an end inside the rock */
    PU_ADD_OUT,         /* outside the building area */
    PU_ADD_FULL,
};

void  pu_design_init(pu_design_t *d, const pu_terrain_t *t);
int   pu_design_node_at(const pu_design_t *d, int gx, int gy);
int   pu_design_add(pu_design_t *d, const pu_level_t *L, const pu_terrain_t *t, int gx0, int gy0, int gx1,
                    int gy1, int mat);
void  pu_design_del_beam(pu_design_t *d, int i);
void  pu_design_del_node(pu_design_t *d, int n);
int32_t pu_design_cost(const pu_design_t *d);
float pu_beam_len(const pu_design_t *d, int i);
/* Where a beam of mat from (gx0, gy0) towards (fx, fy) (half metres, not
 * snapped) may end: the grid point (step 1 or 2) nearest the finger within
 * the material's length. */
void  pu_design_reach(const pu_level_t *L, const pu_terrain_t *t, int mat, int step, int gx0, int gy0, float fx,
                      float fy, int *gx, int *gy);

/* --------------------------------------------------------------------------
 * The test
 * -------------------------------------------------------------------------- */

#define PU_PF_FIXED   0x01
#define PU_PF_DEBRIS  0x02
#define PU_PF_VEH     0x04
#define PU_PF_NEARG   0x08
#define PU_PF_WET     0x10

typedef struct {
    float x, y, px, py, vx, vy;
    float w, m;
    uint8_t flags;
} pu_pt_t;

#define PU_BF_HALF    0x01      /* the half of a broken beam */
#define PU_BF_VEH     0x02      /* a vehicle's own frame: not drawn, never breaks */
#define PU_BF_SLACK   0x04      /* a cable shorter than its length */
#define PU_BF_ROAD    0x08      /* the wheels roll on it */
#define PU_BOAT_HW    1.7f      /* the boat's half width, m */

typedef struct {
    uint16_t a, b;
    uint8_t  mat, flags;
    uint16_t des;               /* the design's beam it came from */
    float rest, rest0, alpha;
    float f, fs;                /* N, + pulled; and smoothed */
    float ratio;                /* fs over its limit, + pulled, - pushed */
} pu_beam_t;

typedef struct {
    uint8_t  kind;
    int8_t   dir;               /* +1 to the right */
    uint16_t p[4];              /* rear wheel, front wheel, rear top, front top */
    float    r;                 /* the wheels' radius */
    float    speed, acc;
    float    ang[2];
    uint8_t  on[2];
    bool     done, fell;
    float    best, best_t;      /* progress, for "stuck" */
    float    goal;
    uint8_t  ncand;
    uint16_t cand[PU_CAND];
} pu_veh_t;

enum { PU_FX_SPLASH = 1, PU_FX_SPLINTER, PU_FX_SPARK, PU_FX_DUST, PU_FX_SNOW };

typedef struct {
    float x, y, vx, vy, life, size;
    uint8_t kind;
} pu_fx_t;

enum { PU_RUN = 0, PU_WON, PU_LOST };
enum { PU_WHY_NONE = 0, PU_WHY_FELL, PU_WHY_STUCK, PU_WHY_BOAT, PU_WHY_TIME };

typedef struct {
    const pu_level_t *L;
    pu_terrain_t ter;
    int      np, nb, nveh, nnodes, nbdes;
    pu_pt_t  pt[PU_MAX_PTS];
    pu_beam_t bm[PU_MAX_BEAMS];
    pu_veh_t veh[PU_MAX_VEH];
    float    t;
    int      state, why;
    float    end_t;             /* when it was decided */
    /* the boat and the hydraulics */
    bool     boat;
    float    boat_z, boat_hit_t;    /* the boat comes from behind (z < 0) through the bridge's plane */
    float    hyd;               /* the hydraulics' length now, x their own */
    float    hyd_p;             /* how far they went, 0..1 */
    bool     crossing;          /* the vehicles have left */
    float    cross_t;
    float    wind;              /* N a metre of beam, now (+ to the right) */
    float    mu;
    /* what the sound and the picture want to know */
    uint32_t breaks[PU_MATS];
    uint32_t splashes;
    float    max_ratio;
    int      on_bridge;         /* vehicles on the road beams */
    pu_fx_t  fx[PU_MAX_FX];
    int      nfx;
    uint32_t rng;
    /* scratch: the ground near the vehicles and joints */
    uint16_t nearg[PU_MAX_PTS];
    int      nnearg;
} pu_sim_t;

void pu_sim_build(pu_sim_t *s, const pu_level_t *L, const pu_design_t *d);
/* One 1/60 s step (PU_SUB substeps) */
void pu_sim_step(pu_sim_t *s);
/* The vehicle's place: its middle, and its angle */
void pu_veh_pose(const pu_sim_t *s, const pu_veh_t *v, float *x, float *y, float *ang);

/* The vehicles' sizes (also for the picture) */
typedef struct {
    float len, wheel_r, top, mass, speed, acc;
} pu_vkind_t;
extern const pu_vkind_t PU_VKIND[PU_V_KINDS];
