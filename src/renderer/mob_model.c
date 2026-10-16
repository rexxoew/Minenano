#include "mob_model.h"

#include <math.h>
#include <string.h>
#include <time.h>

/* Articulated cuboid models. One yaw rotation per mob plus small limb swings
   from a lookup table: no per-limb sin/cos, no matrices, no heap. Vertices
   go local -> limb swing (X about the pivot) -> mob yaw (Y) -> world ->
   camera, reusing exactly the camera basis draw_mobs already builds, so a
   model pixel lands where the same math would put a billboard pixel. */

#define MOB_NEAR_PLANE 0.25f
/* The world's per-pixel ray is dir = fw + rt*Sx + up*Sy with Sx,Sy in [-1,1]
   (voxel_renderer.c:7220-7250), and its rt/up carry the 0.68 — so a world
   point whose coordinates against the UNIT basis are (a, b, c) lands at
       px = half_w + (a/c) * (half_w / 0.68).
   MobCam's rt/up carry that same 0.68, so the model sees a' = 0.68*a and the
   inverse becomes px = half_w + (a'/c) * (half_w / 0.68^2): the tangent has
   to be divided out twice, once for the basis and once for the focal. The
   model used half_w/half_h straight, which put every mob at 0.46 of its
   screen size and pulled it toward the frame centre — the floating-sprite
   look (measured: a sheep's feet sat 92 rows above the ground it stood on).
   Same bug, same factor, in the break-particle overlay. */
#define MOB_FOV_TAN 0.68f
#define MOB_FOCAL_SCALE (MOB_FOV_TAN * MOB_FOV_TAN)
#define MOB_MAX_FACES 96
#define MOB_MODEL_MAX_PARTS 16

/* Face brightness by orientation: top lit, bottom dark, camera-facing front
   brighter than the far side. These are the only "lights" in the game for
   mobs; the values are calibrated by eye at 240x240, not physical. */
#define SHADE_TOP 1.0f
#define SHADE_FRONT 0.85f
#define SHADE_SIDE 0.60f
#define SHADE_BOTTOM 0.45f

/* Walk cycle: +/-20 degrees in 8 phases. Indexed by the mob's own state
   timer so no animation clock or struct field is needed (the save format
   stays untouched). */
static const float MOB_SWING[8] = {0.0f, 0.25f,  0.35f,  0.25f,
                                   0.0f, -0.25f, -0.35f, -0.25f};
/* Zombie reach pose: arms rotated forward ~80 degrees; higher on attack. */
#define ZOMBIE_ARM_REST (-1.4f)
#define ZOMBIE_ARM_ATTACK (-2.2f)

/* Base palette: the flat era colours the old billboard used, kept so the
   kinds read the same (pink pig, wool sheep, swamp zombie). Derived shades
   come only from SHADE_* multiplies. */
#define PIG_BODY 0xe59aaeu
#define PIG_HEAD 0xf2c2ceu
#define PIG_DARK 0xc97b8cu
#define PIG_EYES 0x2a2028u
#define SHEEP_WOOL 0xdcdcd2u
#define SHEEP_FACE 0xcdb59eu
#define SHEEP_LEGS 0xbfa78fu
#define SHEEP_EYES 0x2a2028u
#define ZOMBIE_SHIRT 0x2e8a8cu
#define ZOMBIE_ARMS 0x5a8a44u
#define ZOMBIE_SKIN 0x5e9048u
#define ZOMBIE_PANTS 0x3f3b8au
#define ZOMBIE_EYES 0x7a1a1au
#define CREEPER_BODY 0x5aa848u
#define CREEPER_DARK 0x3f7f34u
#define CREEPER_FACE 0x1b2d18u
#define SKELETON_BONE 0xc8c8c8u
#define SKELETON_DARK 0x8c8c8cu
#define SKELETON_EYES 0x222220u
#define COW_BODY 0x45362au
#define COW_PATCH 0xdcdcd2u
#define COW_HORNS 0x8a8a82u
#define COW_NOSE 0xb08874u
#define COW_EYES 0x2a2028u
#define CHICKEN_BODY 0xf0f0e8u
#define CHICKEN_BEAK 0xd88c24u
#define CHICKEN_COMB 0xb82828u
#define CHICKEN_LEGS 0xd88c24u
#define CHICKEN_EYES 0x2a2028u
#define SPIDER_BODY 0x3a3230u
#define SPIDER_HEAD 0x302826u
#define SPIDER_EYES 0xd8443cu
#define SPIDER_LEGS 0x2a201cu
#define GHAST_BODY 0xe8e8e0u
#define GHAST_DARK 0xb8b8a8u
#define GHAST_EYES 0x2a2a2au
#define PIGMAN_SKIN 0xe5948eu
#define PIGMAN_SHIRT 0xdb8a86u
#define PIGMAN_PANTS 0x7a5a3cu
#define PIGMAN_EYES 0x2a2028u
#define PIGMAN_SWORD 0xe8c832u
#define SLIME_BODY 0x6fc46fu
#define SLIME_CORE 0x3f9f3fu
#define SLIME_EYES 0x1a2a1au
/* Natural fleeces (MOB_FLEECE_* order) and the skin a sheared sheep shows. */
static const uint32_t SHEEP_FLEECES[MOB_FLEECE_COUNT] = {
    0xdcdcd2u, 0xa8a8a0u, 0x5e5e5au, 0x2e2c2au, 0x6b4a32u, 0xe8a8bcu};
#define SHEEP_SKIN 0xcdb59cu
/* Hit flash: the era's red wash over the whole body. */
#define HURT_TINT 0xff3030u

typedef struct {
    float minx, miny, minz, maxx, maxy, maxz;
    float px, py, pz; /* swing pivot in mob-local blocks */
    float ang;        /* X rotation about the pivot, radians */
    uint32_t color;
} Part;

/* Face decals: the painted faces the era's mobs wear on the front of their
   heads, 8x8, top row first, as seen from in front. '.' keeps the part's own
   hide; every other letter is a fixed ink (see decal_ink). Eyes used to be
   protruding detail cubes, which at 240x240 read as two dark dots on a box;
   a painted face reads as the creature. Original pixel art, drawn for this
   renderer. */
enum {
    MOB_DECAL_NONE = 0,
    MOB_DECAL_PIG,
    MOB_DECAL_PIG_SNOUT,
    MOB_DECAL_SHEEP,
    MOB_DECAL_ZOMBIE,
    MOB_DECAL_CREEPER,
    MOB_DECAL_SKELETON,
    MOB_DECAL_COW,
    MOB_DECAL_CHICKEN,
    MOB_DECAL_SPIDER,
    MOB_DECAL_PIGMAN,
    MOB_DECAL_COUNT
};

static const char *const MOB_DECALS[MOB_DECAL_COUNT][8] = {
    [MOB_DECAL_PIG] = {"........", "........", "........", "wk....kw",
                       "........", "........", "........", "........"},
    [MOB_DECAL_PIG_SNOUT] = {"pppppppp", "pnpppnpp", "pnpppnpp", "pppppppp",
                             "pppppppp", "pppppppp", "pppppppp", "pppppppp"},
    [MOB_DECAL_SHEEP] = {"........", "........", "........", "kw....wk",
                         "........", "...ss...", "...ss...", "........"},
    [MOB_DECAL_ZOMBIE] = {"........", "........", "........", ".kk..kk.",
                          "........", "...dd...", "..dddd..", "........"},
    [MOB_DECAL_CREEPER] = {"........", ".kk..kk.", ".kk..kk.", "...kk...",
                           "..kkkk..", "..kkkk..", "..k..k..", "........"},
    [MOB_DECAL_SKELETON] = {"........", "........", ".kk..kk.", ".kk..kk.",
                            "...kk...", "........", ".kkkkkk.", ".k.k.k.."},
    [MOB_DECAL_COW] = {"hh....hh", "........", "........", "wk....kw",
                       "........", "........", "........", "........"},
    [MOB_DECAL_CHICKEN] = {"........", "........", "k......k", "........",
                           "........", "........", "........", "........"},
    [MOB_DECAL_SPIDER] = {"........", "..r..r..", ".r.rr.r.", "........",
                          "..rr.rr.", "..rr.rr.", "........", "........"},
    [MOB_DECAL_PIGMAN] = {"....gggg", "....gbgg", "........", "wk...kbw",
                          "....gggg", "....gbbg", "....gggg", "........"},
};

/* Fixed decal inks; '.' is the hide and never reaches here. */
static uint32_t decal_ink(char c) {
    switch (c) {
    case 'k': return 0x1c1c1cu;   /* pupils, sockets, the creeper's face */
    case 'w': return 0xf2f2f2u;   /* eye whites */
    case 'p': return 0xf2b2bcu;   /* pig snout */
    case 'n': return 0x8e4a58u;   /* nostrils */
    case 'd': return 0x3a5e2cu;   /* zombie's sunken mouth */
    case 's': return 0xe8a8b0u;   /* sheep's pink nose */
    case 'h': return 0xd8d8d0u;   /* cow's pale brow */
    case 'r': return 0xd02828u;   /* spider eyes */
    case 'g': return 0x6f9a54u;   /* pigman rot */
    case 'b': return 0xe8e4d4u;   /* pigman bone */
    default: return 0x000000u;
    }
}

/* Which built part wears which face, by kind: the head (and the pig's
   snout). Indices follow the build_* order. */
typedef struct {
    int8_t part;
    uint8_t decal;
} DecalSlot;
static const DecalSlot MOB_DECAL_SLOTS[MOB_KIND_COUNT][2] = {
    [MOB_KIND_PIG] = {{1, MOB_DECAL_PIG}, {2, MOB_DECAL_PIG_SNOUT}},
    [MOB_KIND_SHEEP] = {{1, MOB_DECAL_SHEEP}, {-1, 0}},
    [MOB_KIND_ZOMBIE] = {{5, MOB_DECAL_ZOMBIE}, {-1, 0}},
    [MOB_KIND_CREEPER] = {{5, MOB_DECAL_CREEPER}, {-1, 0}},
    [MOB_KIND_SKELETON] = {{5, MOB_DECAL_SKELETON}, {-1, 0}},
    [MOB_KIND_COW] = {{1, MOB_DECAL_COW}, {-1, 0}},
    [MOB_KIND_CHICKEN] = {{1, MOB_DECAL_CHICKEN}, {-1, 0}},
    [MOB_KIND_SPIDER] = {{1, MOB_DECAL_SPIDER}, {-1, 0}},
    [MOB_KIND_ZOMBIE_PIGMAN] = {{5, MOB_DECAL_PIGMAN}, {-1, 0}},
};

static uint8_t decal_for(uint8_t kind, int part) {
    if (kind >= MOB_KIND_COUNT) return 0;
    for (int i = 0; i < 2; ++i) {
        const DecalSlot *slot = &MOB_DECAL_SLOTS[kind][i];
        if (slot->decal != 0 && slot->part == part) return slot->decal;
    }
    return 0;
}

/* Head rig per kind: which built parts are the head and where the neck
   pivots, in mob-local blocks. count 0 = no head pose (spider, ghast,
   slimes keep their whole body rigid). */
typedef struct {
    uint8_t first, count;
    float px, py, pz;
} HeadRig;
static const HeadRig HEAD_RIGS[MOB_KIND_COUNT] = {
    [MOB_KIND_PIG] = {1, 4, 0.0f, 0.50f, 0.22f},
    [MOB_KIND_SHEEP] = {1, 2, 0.0f, 0.80f, 0.30f},
    [MOB_KIND_ZOMBIE] = {5, 1, 0.0f, 1.45f, 0.0f},
    [MOB_KIND_CREEPER] = {5, 1, 0.0f, 1.15f, 0.0f},
    [MOB_KIND_SKELETON] = {5, 1, 0.0f, 1.45f, 0.0f},
    [MOB_KIND_COW] = {1, 4, 0.0f, 0.80f, 0.30f},
    [MOB_KIND_CHICKEN] = {1, 3, 0.0f, 0.42f, 0.10f},
    [MOB_KIND_ZOMBIE_PIGMAN] = {5, 2, 0.0f, 1.45f, 0.0f},
};

/* Steps per block travelled (8 phases = one stride): short legs patter,
   long ones stride. */
static float gait_for(uint8_t kind) {
    switch (kind) {
    case MOB_KIND_CHICKEN: return 14.0f;
    case MOB_KIND_SPIDER: return 9.0f;
    case MOB_KIND_PIG:
    case MOB_KIND_SHEEP:
    case MOB_KIND_COW: return 7.0f;
    default: return 5.5f;
    }
}

typedef struct {
    float wx, wy, wz;
    float cx, cy, cz;
    float lx, ly, lz; /* part-space corner (post-swing, pre-yaw): stable UVs */
} Vert;

typedef struct {
    float cx[4], cy[4], cz[4];
    float depth;
    uint32_t color;
    /* Textured faces carry their tile seed, per-corner UVs and the float
       shade; flat faces (details, hurt flash) use color only. */
    uint32_t tex;
    float u[4], v[4];
    float shade;
    uint8_t decal;    /* MOB_DECAL_* for a painted front face, else 0 */
} Face;

static int stat_boxes, stat_faces, stat_pixels;
static int prof_on;
static unsigned long long prof_transform_ns, prof_project_ns, prof_raster_ns,
    prof_mobs;
static unsigned long long now_ns(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (unsigned long long)ts.tv_sec * 1000000000ull +
           (unsigned long long)ts.tv_nsec;
}

void mob_model_stats_reset(void) {
    stat_boxes = stat_faces = stat_pixels = 0;
}

void mob_model_stats_get(int *boxes, int *faces, int *pixels) {
    if (boxes) *boxes = stat_boxes;
    if (faces) *faces = stat_faces;
    if (pixels) *pixels = stat_pixels;
}

void mob_model_profile_enable(int enabled) {
    prof_on = enabled ? 1 : 0;
}

void mob_model_profile_reset(void) {
    prof_transform_ns = prof_project_ns = prof_raster_ns = prof_mobs = 0;
}

void mob_model_profile_get(unsigned long long *transform_ns,
                           unsigned long long *project_ns,
                           unsigned long long *raster_ns,
                           unsigned long long *mob_count) {
    if (transform_ns) *transform_ns = prof_transform_ns;
    if (project_ns) *project_ns = prof_project_ns;
    if (raster_ns) *raster_ns = prof_raster_ns;
    if (mob_count) *mob_count = prof_mobs;
}

/* Quadruped diagonal gait: front-left with back-right. */
static int build_pig(Part *parts, float swing) {
    int n = 0;
    parts[n++] =
        (Part){-0.28f, 0.28f, -0.30f, 0.28f, 0.68f, 0.30f, 0, 0, 0, 0,
               PIG_BODY};
    parts[n++] =
        (Part){-0.18f, 0.50f, 0.22f, 0.18f, 0.80f, 0.40f, 0, 0, 0, 0,
               PIG_HEAD};
    parts[n++] =
        (Part){-0.09f, 0.53f, 0.40f, 0.09f, 0.65f, 0.46f, 0, 0, 0, 0,
               PIG_DARK};
    parts[n++] =
        (Part){-0.18f, 0.80f, 0.24f, -0.10f, 0.88f, 0.32f, 0, 0, 0, 0,
               PIG_DARK};
    parts[n++] =
        (Part){0.10f, 0.80f, 0.24f, 0.18f, 0.88f, 0.32f, 0, 0, 0, 0,
               PIG_DARK};
    const float leg_y0 = 0.0f, leg_y1 = 0.28f;
    const float xs[4] = {-0.16f, 0.16f, -0.16f, 0.16f};
    const float zs[4] = {0.20f, 0.20f, -0.20f, -0.20f};
    const float sw[4] = {swing, -swing, -swing, swing};
    for (int i = 0; i < 4; ++i)
        parts[n++] = (Part){xs[i] - 0.07f, leg_y0, zs[i] - 0.07f,
                            xs[i] + 0.07f, leg_y1, zs[i] + 0.07f, xs[i],
                            leg_y1, zs[i], sw[i], PIG_DARK};
    return n;
}

static int build_sheep(Part *parts, float swing, uint32_t wool, int sheared) {
    int n = 0;
    /* A sheared sheep is a thinner pink-beige body with a bare head. */
    const float trim = sheared ? 0.07f : 0.0f;
    parts[n++] =
        (Part){-0.32f + trim, 0.35f + trim * 0.5f, -0.35f + trim,
               0.32f - trim, 0.95f - trim, 0.30f - trim, 0, 0, 0, 0,
               sheared ? SHEEP_SKIN : wool};
    parts[n++] =
        (Part){-0.14f, 0.80f, 0.30f, 0.14f, 1.10f, 0.44f, 0, 0, 0, 0,
               SHEEP_FACE};
    parts[n++] =
        (Part){-0.20f, 1.05f, 0.24f, 0.20f, 1.22f - trim, 0.44f, 0, 0, 0, 0,
               sheared ? SHEEP_FACE : wool};
    const float xs[4] = {-0.18f, 0.18f, -0.18f, 0.18f};
    const float zs[4] = {0.20f, 0.20f, -0.25f, -0.25f};
    const float sw[4] = {swing, -swing, -swing, swing};
    for (int i = 0; i < 4; ++i)
        parts[n++] = (Part){xs[i] - 0.07f, 0.0f, zs[i] - 0.07f,
                            xs[i] + 0.07f, 0.35f, zs[i] + 0.07f, xs[i],
                            0.35f, zs[i], sw[i], SHEEP_LEGS};
    return n;
}

static int build_zombie(Part *parts, float swing, int attacking) {
    int n = 0;
    parts[n++] =
        (Part){-0.24f, 0.0f, -0.14f, -0.03f, 0.85f, 0.14f, -0.135f, 0.85f,
               0, swing, ZOMBIE_PANTS};
    parts[n++] =
        (Part){0.03f, 0.0f, -0.14f, 0.24f, 0.85f, 0.14f, 0.135f, 0.85f, 0,
               -swing, ZOMBIE_PANTS};
    parts[n++] =
        (Part){-0.26f, 0.85f, -0.14f, 0.26f, 1.45f, 0.14f, 0, 0, 0, 0,
               ZOMBIE_SHIRT};
    const float arm_ang =
        attacking ? ZOMBIE_ARM_ATTACK : (ZOMBIE_ARM_REST + swing * 0.5f);
    parts[n++] =
        (Part){-0.42f, 0.90f, -0.11f, -0.26f, 1.40f, 0.11f, -0.34f, 1.35f,
               0, arm_ang, ZOMBIE_ARMS};
    parts[n++] =
        (Part){0.26f, 0.90f, -0.11f, 0.42f, 1.40f, 0.11f, 0.34f, 1.35f, 0,
               attacking ? ZOMBIE_ARM_ATTACK : (ZOMBIE_ARM_REST - swing * 0.5f),
               ZOMBIE_ARMS};
    parts[n++] =
        (Part){-0.19f, 1.45f, -0.17f, 0.19f, 1.80f, 0.17f, 0, 0, 0, 0,
               ZOMBIE_SKIN};
    return n;
}

static int build_creeper(Part *parts, float swing, int attacking) {
    int n = 0;
    const float leg_sw[4] = {swing, -swing, -swing, swing};
    const float xs[4] = {-0.12f, 0.12f, -0.12f, 0.12f};
    const float zs[4] = {0.14f, 0.14f, -0.14f, -0.14f};
    for (int i = 0; i < 4; ++i) {
        parts[n++] = (Part){xs[i] - 0.08f, 0.0f, zs[i] - 0.08f,
                            xs[i] + 0.08f, 0.40f, zs[i] + 0.08f,
                            xs[i], 0.40f, zs[i], leg_sw[i], CREEPER_DARK};
    }
    parts[n++] = (Part){-0.18f, 0.40f, -0.10f, 0.18f, 1.15f, 0.10f, 0, 0, 0, 0, CREEPER_BODY};
    const uint32_t head_col = attacking ? 0x6ac462u : CREEPER_BODY;
    parts[n++] = (Part){-0.18f, 1.15f, -0.16f, 0.18f, 1.55f, 0.16f, 0, 0, 0, 0, head_col};
    return n;
}

static int build_skeleton(Part *parts, float swing, int attacking) {
    int n = 0;
    parts[n++] = (Part){-0.14f, 0.0f, -0.07f, -0.04f, 0.85f, 0.07f, -0.09f, 0.85f, 0, swing, SKELETON_BONE};
    parts[n++] = (Part){0.04f, 0.0f, -0.07f, 0.14f, 0.85f, 0.07f, 0.09f, 0.85f, 0, -swing, SKELETON_BONE};
    parts[n++] = (Part){-0.18f, 0.85f, -0.08f, 0.18f, 1.45f, 0.08f, 0, 0, 0, 0, SKELETON_DARK};
    const float arm_ang = attacking ? ZOMBIE_ARM_ATTACK : (ZOMBIE_ARM_REST + swing * 0.5f);
    parts[n++] = (Part){-0.28f, 0.90f, -0.06f, -0.18f, 1.40f, 0.06f, -0.23f, 1.35f, 0, arm_ang, SKELETON_BONE};
    parts[n++] = (Part){0.18f, 0.90f, -0.06f, 0.28f, 1.40f, 0.06f, 0.23f, 1.35f, 0,
                        attacking ? ZOMBIE_ARM_ATTACK : (ZOMBIE_ARM_REST - swing * 0.5f), SKELETON_BONE};
    parts[n++] = (Part){-0.17f, 1.45f, -0.15f, 0.17f, 1.80f, 0.15f, 0, 0, 0, 0, SKELETON_BONE};
    return n;
}

static int build_cow(Part *parts, float swing) {
    int n = 0;
    parts[n++] = (Part){-0.30f, 0.35f, -0.35f, 0.30f, 0.95f, 0.30f, 0, 0, 0, 0, COW_BODY};
    parts[n++] = (Part){-0.16f, 0.80f, 0.30f, 0.16f, 1.15f, 0.48f, 0, 0, 0, 0, COW_BODY};
    parts[n++] = (Part){-0.10f, 0.75f, 0.48f, 0.10f, 0.90f, 0.55f, 0, 0, 0, 0, COW_NOSE};
    parts[n++] = (Part){-0.22f, 1.12f, 0.32f, -0.16f, 1.25f, 0.38f, 0, 0, 0, 0, COW_HORNS};
    parts[n++] = (Part){0.16f, 1.12f, 0.32f, 0.22f, 1.25f, 0.38f, 0, 0, 0, 0, COW_HORNS};
    const float xs[4] = {-0.18f, 0.18f, -0.18f, 0.18f};
    const float zs[4] = {0.20f, 0.20f, -0.25f, -0.25f};
    const float sw[4] = {swing, -swing, -swing, swing};
    for (int i = 0; i < 4; ++i) {
        parts[n++] = (Part){xs[i] - 0.07f, 0.0f, zs[i] - 0.07f,
                            xs[i] + 0.07f, 0.35f, zs[i] + 0.07f,
                            xs[i], 0.35f, zs[i], sw[i], COW_BODY};
    }
    return n;
}

static int build_chicken(Part *parts, float swing) {
    int n = 0;
    parts[n++] = (Part){-0.14f, 0.18f, -0.16f, 0.14f, 0.46f, 0.14f, 0, 0, 0, 0, CHICKEN_BODY};
    parts[n++] = (Part){-0.08f, 0.42f, 0.06f, 0.08f, 0.65f, 0.20f, 0, 0, 0, 0, CHICKEN_BODY};
    parts[n++] = (Part){-0.05f, 0.48f, 0.20f, 0.05f, 0.56f, 0.26f, 0, 0, 0, 0, CHICKEN_BEAK};
    parts[n++] = (Part){-0.03f, 0.40f, 0.18f, 0.03f, 0.48f, 0.24f, 0, 0, 0, 0, CHICKEN_COMB};
    parts[n++] = (Part){-0.17f, 0.24f, -0.10f, -0.14f, 0.44f, 0.10f, 0, 0, 0, 0, CHICKEN_BODY};
    parts[n++] = (Part){0.14f, 0.24f, -0.10f, 0.17f, 0.44f, 0.10f, 0, 0, 0, 0, CHICKEN_BODY};
    parts[n++] = (Part){-0.07f, 0.0f, -0.03f, -0.01f, 0.18f, 0.03f, -0.04f, 0.18f, 0, swing, CHICKEN_LEGS};
    parts[n++] = (Part){0.01f, 0.0f, -0.03f, 0.07f, 0.18f, 0.03f, 0.04f, 0.18f, 0, -swing, CHICKEN_LEGS};
    return n;
}

/* Spider: a wide, low body so the 1.4-wide collider reads as a creature
   rather than a plank, with eight splayed legs that step on the walk cycle.
   Legs are the only parts that swing; abdomen and head stay planted. */
static int build_spider(Part *parts, float swing) {
    int n = 0;
    parts[n++] = (Part){-0.30f, 0.45f, -0.55f, 0.30f, 0.85f, -0.05f, 0, 0, 0, 0, SPIDER_BODY};
    parts[n++] = (Part){-0.24f, 0.45f, -0.05f, 0.24f, 0.78f, 0.45f, 0, 0, 0, 0, SPIDER_HEAD};
    parts[n++] = (Part){-0.34f, 0.40f, -0.10f, -0.26f, 0.60f, 0.30f, 0, 0, 0, 0, SPIDER_HEAD};
    parts[n++] = (Part){0.26f, 0.40f, -0.10f, 0.34f, 0.60f, 0.30f, 0, 0, 0, 0, SPIDER_HEAD};
    /* Four legs a side, pivoted at the body so the swing scythes them. */
    const float lx[8] = {-0.62f, 0.62f, -0.66f, 0.66f, -0.66f, 0.66f, -0.62f, 0.62f};
    const float lz[8] = {-0.34f, -0.34f, -0.12f, -0.12f, 0.14f, 0.14f, 0.36f, 0.36f};
    const float sw[8] = {swing, -swing, -swing, swing,
                         swing, -swing, -swing, swing};
    for (int i = 0; i < 8; ++i) {
        const float sgn = lx[i] < 0.0f ? -1.0f : 1.0f;
        parts[n++] = (Part){lx[i] - 0.05f, 0.0f, lz[i] - 0.05f,
                            lx[i] + 0.05f, 0.50f, lz[i] + 0.05f,
                            sgn * 0.30f, 0.50f, lz[i], sw[i], SPIDER_LEGS};
    }
    return n;
}

/* Ghast: a wailing 3.2-cube with four dangling strands. Faces +z; the eyes
   and the mouth plate stay flat (detail cubes at 2-3 px). */
static int build_ghast(Part *parts, float swing) {
    int n = 0;
    (void)swing;
    parts[n++] =
        (Part){-1.60f, 0.40f, -1.60f, 1.60f, 3.60f, 1.60f, 0, 0, 0, 0,
               GHAST_BODY};
    parts[n++] =
        (Part){-0.90f, 2.30f, 1.60f, -0.30f, 2.90f, 1.72f, 0, 0, 0, 0,
               GHAST_EYES};
    parts[n++] =
        (Part){0.30f, 2.30f, 1.60f, 0.90f, 2.90f, 1.72f, 0, 0, 0, 0,
               GHAST_EYES};
    parts[n++] =
        (Part){-0.45f, 1.55f, 1.60f, 0.45f, 2.05f, 1.72f, 0, 0, 0, 0,
               GHAST_EYES};
    const float tx[4] = {-1.10f, -0.40f, 0.40f, 1.10f};
    for (int i = 0; i < 4; ++i)
        parts[n++] = (Part){tx[i] - 0.14f, 0.0f, -0.14f, tx[i] + 0.14f,
                            0.60f, 0.14f, 0, 0, 0, 0, GHAST_DARK};
    return n;
}

/* Slime: a translucent-looking cube with a darker core and two eyes on the
   +z face. `half` is the half-width (0.3 small, 0.6 big); the hop squash the
   era loved is simplified away — the body slides. Faces +z. */
static int build_slime(Part *parts, float swing, float half) {
    int n = 0;
    (void)swing;
    const float h = half * 2.0f;
    parts[n++] = (Part){-half, 0.0f, -half, half, h, half, 0, 0, 0, 0,
                        SLIME_BODY};
    const float c = half * 0.6f;
    parts[n++] = (Part){-c, half * 0.4f, -c, c, h - half * 0.2f, c, 0, 0, 0,
                        0, SLIME_CORE};
    const float ey = h * 0.62f;
    const float ex = half * 0.38f;
    parts[n++] = (Part){-ex - half * 0.08f, ey, half + 0.005f,
                        -ex + half * 0.08f, ey + half * 0.16f, half + 0.02f,
                        0, 0, 0, 0, SLIME_EYES};
    parts[n++] = (Part){ex - half * 0.08f, ey, half + 0.005f,
                        ex + half * 0.08f, ey + half * 0.16f, half + 0.02f,
                        0, 0, 0, 0, SLIME_EYES};
    return n;
}

/* Zombie pigman: the zombie's frame with a snout, and a gold sword held in
   the right fist (flat: a 0.06-thin glint, not a hide). */
static int build_pigman(Part *parts, float swing, int attacking) {
    int n = 0;
    parts[n++] =
        (Part){-0.24f, 0.0f, -0.14f, -0.03f, 0.85f, 0.14f, -0.135f, 0.85f,
               0, swing, PIGMAN_PANTS};
    parts[n++] =
        (Part){0.03f, 0.0f, -0.14f, 0.24f, 0.85f, 0.14f, 0.135f, 0.85f, 0,
               -swing, PIGMAN_PANTS};
    parts[n++] =
        (Part){-0.26f, 0.85f, -0.14f, 0.26f, 1.45f, 0.14f, 0, 0, 0, 0,
               PIGMAN_SHIRT};
    const float arm_ang =
        attacking ? ZOMBIE_ARM_ATTACK : (ZOMBIE_ARM_REST + swing * 0.5f);
    parts[n++] =
        (Part){-0.42f, 0.90f, -0.11f, -0.26f, 1.40f, 0.11f, -0.34f, 1.35f,
               0, arm_ang, PIGMAN_SHIRT};
    parts[n++] =
        (Part){0.26f, 0.90f, -0.11f, 0.42f, 1.40f, 0.11f, 0.34f, 1.35f, 0,
               attacking ? ZOMBIE_ARM_ATTACK : (ZOMBIE_ARM_REST - swing * 0.5f),
               PIGMAN_SHIRT};
    parts[n++] =
        (Part){-0.19f, 1.45f, -0.17f, 0.19f, 1.80f, 0.17f, 0, 0, 0, 0,
               PIGMAN_SKIN};
    parts[n++] =
        (Part){-0.08f, 1.52f, 0.17f, 0.08f, 1.64f, 0.26f, 0, 0, 0, 0,
               PIGMAN_SKIN};
    /* Gold sword upright in the right fist. */
    parts[n++] =
        (Part){0.36f, 0.90f, 0.05f, 0.42f, 1.70f, 0.11f, 0, 0, 0, 0,
               PIGMAN_SWORD};
    return n;
}

void mob_model_bounds(uint8_t kind, float *min_x, float *min_y,
                      float *min_z, float *max_x, float *max_y,
                      float *max_z) {
    /* Rest-pose AABBs straight from the tables above. */
    static const float bounds[MOB_KIND_COUNT][6] = {
        {0, 0, 0, 0, 0, 0}, /* NONE */
        {-0.28f, 0.0f, -0.30f, 0.28f, 0.88f, 0.47f}, /* PIG */
        {-0.32f, 0.0f, -0.35f, 0.32f, 1.22f, 0.50f}, /* SHEEP */
        /* ZOMBIE z reaches past the collider: the reach pose throws the
           arm tips ~0.46 forward of centre (collider half-width is 0.30).
           Protruding parts are allowed +0.20 in the consistency test. */
        {-0.42f, 0.0f, -0.14f, 0.42f, 1.80f, 0.47f}, /* ZOMBIE */
        {-0.25f, 0.0f, -0.25f, 0.25f, 1.60f, 0.25f}, /* CREEPER */
        {-0.42f, 0.0f, -0.14f, 0.42f, 1.80f, 0.47f}, /* SKELETON */
        {-0.32f, 0.0f, -0.35f, 0.32f, 1.25f, 0.56f}, /* COW */
        {-0.18f, 0.0f, -0.18f, 0.18f, 0.65f, 0.26f}, /* CHICKEN */
        {-0.71f, 0.0f, -0.55f, 0.71f, 0.85f, 0.51f}, /* SPIDER */
        {-1.60f, 0.0f, -1.60f, 1.60f, 3.60f, 1.60f}, /* GHAST */
        {-0.42f, 0.0f, -0.17f, 0.48f, 1.80f, 0.47f}, /* PIGMAN */
        {-0.30f, 0.0f, -0.30f, 0.30f, 0.60f, 0.32f}, /* SLIME_SMALL */
        {-0.60f, 0.0f, -0.60f, 0.60f, 1.20f, 0.62f}, /* SLIME_BIG */
    };
    const float *b =
        bounds[kind < MOB_KIND_COUNT ? kind : MOB_KIND_NONE];
    if (min_x) *min_x = b[0];
    if (min_y) *min_y = b[1];
    if (min_z) *min_z = b[2];
    if (max_x) *max_x = b[3];
    if (max_y) *max_y = b[4];
    if (max_z) *max_z = b[5];
}

/* Box corners: bit2 = x max, bit1 = y max, bit0 = z max. Winding is
   irrelevant (explicit normal cull + order-free fan fill). */
static const uint8_t FACE_IDX[6][4] = {
    {0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1},
    {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3},
};
static const float FACE_N[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0},
                                   {0, 1, 0},  {0, 0, -1}, {0, 0, 1}};

static uint32_t shade_rgb(uint32_t base, float f) {
    unsigned r = (unsigned)(((base >> 16) & 0xff) * f);
    unsigned g = (unsigned)(((base >> 8) & 0xff) * f);
    unsigned b = (unsigned)((base & 0xff) * f);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (r << 16) | (g << 8) | b;
}

/* Sutherland-Hodgman against the near plane (cam z > MOB_NEAR_PLANE).
   Ping-pong buffers, convex in and out. */
static int clip_near(float in_out[8][3]) {
    float tmp[8][3];
    int n = 4, m = 0;
    for (int i = 0; i < n; ++i) {
        const float *a = in_out[i];
        const float *b = in_out[(i + 1) % n];
        const int a_in = a[2] > MOB_NEAR_PLANE;
        const int b_in = b[2] > MOB_NEAR_PLANE;
        if (a_in) {
            memcpy(tmp[m++], a, sizeof(tmp[0]));
            if (!b_in && m < 8) {
                const float t = (a[2] - MOB_NEAR_PLANE) / (a[2] - b[2]);
                tmp[m][0] = a[0] + (b[0] - a[0]) * t;
                tmp[m][1] = a[1] + (b[1] - a[1]) * t;
                tmp[m][2] = MOB_NEAR_PLANE;
                ++m;
            }
        } else if (b_in && m < 8) {
            const float t = (MOB_NEAR_PLANE - b[2]) / (a[2] - b[2]);
            tmp[m][0] = b[0] + (a[0] - b[0]) * t;
            tmp[m][1] = b[1] + (a[1] - b[1]) * t;
            tmp[m][2] = MOB_NEAR_PLANE;
            ++m;
        }
    }
    for (int i = 0; i < m; ++i) memcpy(in_out[i], tmp[i], sizeof(tmp[0]));
    return m;
}

/* Mob skin tiles, procedural and deterministic: an 8x8 two-tone noise over
   the part's base colour, stretched per face like the block shader stretches
   a tile over a shape-box face. No atlas, no pipeline, no save state: the
   texel is a pure function of (seed, tx, ty), so every frame and every device
   paints the same hide. Seed 0 (eyes, mouths, beaks, combs, noses) stays
   flat: detail cubes read better solid at 2-3 px. */
static uint32_t mob_tile_for(uint32_t color) {
    /* Detail cubes read better solid at 2-3 px. Values repeat across kinds
       (every eye is dark), so this is an if-chain, not a switch. */
    if (color == PIG_EYES || color == SHEEP_EYES || color == ZOMBIE_EYES ||
        color == CREEPER_FACE || color == SKELETON_EYES ||
        color == COW_EYES || color == COW_NOSE || color == CHICKEN_EYES ||
        color == CHICKEN_BEAK || color == CHICKEN_COMB ||
        color == SPIDER_EYES || color == GHAST_EYES ||
        color == PIGMAN_EYES || color == PIGMAN_SWORD || color == SLIME_EYES)
        return 0;
    return color;
}

/* One texel of the procedural hide, shaded. Tones: 5/8 base, 2/8 pressed
   (x0.90), 1/8 speckle (x0.78) — hide grain, not confetti. The tone index
   per texel is cached per seed (the palette is ~20 colours, computed once);
   shading is per face, so the raster preshades one 8x8 per face and the
   inner loop is a fetch plus a store. */
static const uint8_t *mob_tone_tile(uint32_t seed) {
    /* Single-threaded renderer: one tiny cache, no locks. Deep-suite
       parallelism is process-level, so no sharing. */
    static uint32_t cache_seed[48];
    static uint8_t cache_tone[48][64];
    static int cache_n = 0;
    for (int i = 0; i < cache_n; ++i)
        if (cache_seed[i] == seed) return cache_tone[i];
    if (cache_n >= 48) return NULL;
    const int slot = cache_n++;
    cache_seed[slot] = seed;
    for (int ty = 0; ty < 8; ++ty) {
        for (int tx = 0; tx < 8; ++tx) {
            uint32_t h = (uint32_t)(tx * 73 + ty * 149) ^
                         (seed * 0x9e3779b1u);
            h ^= h >> 13;
            h *= 0x5bd1e995u;
            h ^= h >> 15;
            const unsigned pick = h & 7u;
            uint8_t tone =
                (uint8_t)(pick >= 5u ? (pick == 7u ? 2u : 1u) : 0u);
            if (seed == COW_BODY) {
                /* The cow's white patches: 3x3-texel blobs, about a third
                   of the hide, so they read as markings and not as grain. */
                uint32_t b = (uint32_t)((tx + 1) / 3 * 31 + (ty + 1) / 3 * 17) ^
                             0x2545f491u;
                b ^= b >> 7;
                b *= 0x9e3779b1u;
                if (((b >> 11) % 3u) == 0u) tone = 3u;
            }
            cache_tone[slot][ty * 8 + tx] = tone;
        }
    }
    return cache_tone[slot];
}

static uint32_t mob_shaded_texel(uint32_t seed, unsigned tone, float shade) {
    static const float TONE_MUL[3] = {1.0f, 0.90f, 0.78f};
    if (tone == 3u) {
        seed = COW_PATCH;
        tone = 0u;
    }
    const float mul = shade * TONE_MUL[tone > 2u ? 2u : tone];
    float r = (float)((seed >> 16) & 255u) * mul;
    float g = (float)((seed >> 8) & 255u) * mul;
    float b = (float)(seed & 255u) * mul;
    if (r > 255.0f) r = 255.0f;
    if (g > 255.0f) g = 255.0f;
    if (b > 255.0f) b = 255.0f;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void fill_tri(uint32_t *target, int w, int h, int x0, int y0, int x1,
                     int y1, int x2, int y2, uint32_t color, int *npix) {
    int minx = x0, maxx = x0, miny = y0, maxy = y0;
    if (x1 < minx) minx = x1;
    if (x1 > maxx) maxx = x1;
    if (x2 < minx) minx = x2;
    if (x2 > maxx) maxx = x2;
    if (y1 < miny) miny = y1;
    if (y1 > maxy) maxy = y1;
    if (y2 < miny) miny = y2;
    if (y2 > maxy) maxy = y2;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= w) maxx = w - 1;
    if (maxy >= h) maxy = h - 1;
    if (minx > maxx || miny > maxy) return;
    const int area =
        (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (area == 0) return;
    for (int y = miny; y <= maxy; ++y) {
        for (int x = minx; x <= maxx; ++x) {
            const int w0 = (x1 - x0) * (y - y0) - (x - x0) * (y1 - y0);
            const int w1 = (x2 - x1) * (y - y1) - (x - x1) * (y2 - y1);
            const int w2 = (x0 - x2) * (y - y2) - (x - x2) * (y0 - y2);
            if ((w0 >= 0 && w1 >= 0 && w2 >= 0) ||
                (w0 <= 0 && w1 <= 0 && w2 <= 0)) {
                target[(size_t)y * w + x] = color;
                ++*npix;
            }
        }
    }
}

/* Textured triangle: same integer coverage as fill_tri (same edge math, so
   geometry is untouched — only the colour varies), with float barycentrics
   for the UVs. One 8x8 procedural hide per face,nearest texel, shade
   multiplied. */
static void fill_tri_textured(uint32_t *target, int w, int h, int x0, int y0,
                              int x1, int y1, int x2, int y2, float u0,
                              float v0, float u1, float v1, float u2,
                              float v2, const uint32_t *tile, int *npix) {
    int minx = x0, maxx = x0, miny = y0, maxy = y0;
    if (x1 < minx) minx = x1;
    if (x1 > maxx) maxx = x1;
    if (x2 < minx) minx = x2;
    if (x2 > maxx) maxx = x2;
    if (y1 < miny) miny = y1;
    if (y1 > maxy) maxy = y1;
    if (y2 < miny) miny = y2;
    if (y2 > maxy) maxy = y2;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= w) maxx = w - 1;
    if (maxy >= h) maxy = h - 1;
    if (minx > maxx || miny > maxy) return;
    const int area =
        (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (area == 0) return;
    const float inv_area = 1.0f / (float)area;
    for (int y = miny; y <= maxy; ++y) {
        for (int x = minx; x <= maxx; ++x) {
            const int w0 = (x1 - x0) * (y - y0) - (x - x0) * (y1 - y0);
            const int w1 = (x2 - x1) * (y - y1) - (x - x1) * (y2 - y1);
            const int w2 = (x0 - x2) * (y - y2) - (x - x2) * (y0 - y2);
            if ((w0 >= 0 && w1 >= 0 && w2 >= 0) ||
                (w0 <= 0 && w1 <= 0 && w2 <= 0)) {
                /* Each edge function weights the vertex OPPOSITE its edge:
                   w0 (edge v0->v1) belongs to v2, w1 (v1->v2) to v0 and
                   w2 (v2->v0) to v1. Pairing w0 with v0 sheared every hide
                   into diagonal smears and turned painted eyes into
                   slashes. */
                const float b0 = (float)w1 * inv_area;
                const float b1 = (float)w2 * inv_area;
                const float b2 = (float)w0 * inv_area;
                float uu = b0 * u0 + b1 * u1 + b2 * u2;
                float vv = b0 * v0 + b1 * v1 + b2 * v2;
                int txx = (int)(uu * 8.0f);
                int tyy = (int)(vv * 8.0f);
                if ((unsigned)txx > 7u) txx = txx < 0 ? 0 : 7;
                if ((unsigned)tyy > 7u) tyy = tyy < 0 ? 0 : 7;
                target[(size_t)y * w + x] = tile[(size_t)tyy * 8 + (size_t)txx];
                ++*npix;
            }
        }
    }
}

#ifdef MINENANO_MOB_PROFILE
#error "MINENANO_MOB_PROFILE is retired: use mob_model_profile_enable()."
#endif
void mob_model_draw(uint32_t *target, int w, int h, const MobCam *cam,
                    float cam_x, float cam_y, float cam_z, const Mob *mob,
                    float max_depth) {
    if (!target || !cam || !mob || !mob->alive || w <= 0 || h <= 0) return;
    const float dx0 = mob->x - cam_x;
    const float dy0 = mob->y + mob->height * 0.5f - cam_y;
    const float dz0 = mob->z - cam_z;
    const float center_depth =
        dx0 * cam->fw_x + dy0 * cam->fw_y + dz0 * cam->fw_z;
    if (center_depth <= 0.5f || center_depth > max_depth) return;
    /* px per unit of the basis the caller passed — see MOB_FOCAL_SCALE: the
       0.68 is in rt/up already, so it comes out twice. */
    const float focal_w = cam->half_w / MOB_FOCAL_SCALE;
    const float focal_h = cam->half_h / MOB_FOCAL_SCALE;
    /* Frustum pre-check: skip the whole model when its bounding sphere
       projects fully off-screen. */
    {
        const float rr = dx0 * cam->rt_x + dz0 * cam->rt_z;
        const float uu =
            dx0 * cam->up_x + dy0 * cam->up_y + dz0 * cam->up_z;
        const float rad =
            (mob->height * focal_h / center_depth) * 0.75f + 4.0f;
        const float sx = cam->half_w + (rr / center_depth) * focal_w;
        const float sy = cam->half_h - (uu / center_depth) * focal_h;
        if (sx < -rad || sx > cam->half_w * 2.0f + rad || sy < -rad ||
            sy > cam->half_h * 2.0f + rad)
            return;
    }
    unsigned long long t0 = 0;
    if (prof_on) t0 = now_ns();
    const int walking = mob->ai_state == MOB_AI_WANDER ||
                        mob->ai_state == MOB_AI_CHASE ||
                        mob->ai_state == MOB_AI_FLEE;
    const int attacking = mob->ai_state == MOB_AI_ATTACK;
    const int hurt = mob->ai_state == MOB_AI_HURT || mob->hurt_timer > 0.0f;
    /* Legs step with the distance actually covered (anim_time), so a slow
       cow ambles and a panicking chicken patters; a body placed by hand
       with no travel yet falls back to its state clock. */
    const int phase =
        mob->anim_time > 0.0f
            ? (int)(mob->anim_time * gait_for(mob->kind))
            : (int)(mob->state_timer * 6.0f);
    const float swing = walking ? MOB_SWING[phase & 7] : 0.0f;
    Part parts[MOB_MODEL_MAX_PARTS];
    int part_count = 0;
    if (mob->kind == MOB_KIND_PIG)
        part_count = build_pig(parts, swing);
    else if (mob->kind == MOB_KIND_SHEEP)
        part_count = build_sheep(parts, swing,
                                 SHEEP_FLEECES[mob_fleece(mob)], mob->sheared);
    else if (mob->kind == MOB_KIND_ZOMBIE)
        part_count = build_zombie(parts, swing, attacking);
    else if (mob->kind == MOB_KIND_CREEPER)
        part_count = build_creeper(parts, swing, attacking);
    else if (mob->kind == MOB_KIND_SKELETON)
        part_count = build_skeleton(parts, swing, attacking);
    else if (mob->kind == MOB_KIND_COW)
        part_count = build_cow(parts, swing);
    else if (mob->kind == MOB_KIND_CHICKEN)
        part_count = build_chicken(parts, swing);
    else if (mob->kind == MOB_KIND_SPIDER)
        part_count = build_spider(parts, swing);
    else if (mob->kind == MOB_KIND_GHAST)
        part_count = build_ghast(parts, swing);
    else if (mob->kind == MOB_KIND_ZOMBIE_PIGMAN)
        part_count = build_pigman(parts, swing, attacking);
    else if (mob->kind == MOB_KIND_SLIME_SMALL)
        part_count = build_slime(parts, swing, 0.3f);
    else if (mob->kind == MOB_KIND_SLIME_BIG)
        part_count = build_slime(parts, swing, 0.6f);
    else
        return;
    /* Head pose: mark the rig's parts; the transform below turns them. */
    const HeadRig *rig =
        mob->kind < MOB_KIND_COUNT ? &HEAD_RIGS[mob->kind] : NULL;
    const float head_yaw = mob->head_yaw;
    const float head_pitch = mob->head_pitch;
    const int head_posed =
        rig && rig->count > 0 && (head_yaw != 0.0f || head_pitch != 0.0f);
    /* Which built parts ride the head pose (look and graze). */
    uint8_t is_head[MOB_MODEL_MAX_PARTS];
    memset(is_head, 0, sizeof(is_head));
    if (head_posed)
        for (int i = rig->first; i < rig->first + rig->count && i < part_count;
             ++i)
            is_head[i] = 1;
    const float hcp = cosf(head_pitch), hsp = sinf(head_pitch);
    const float hcy = cosf(head_yaw), hsy = sinf(head_yaw);
    /* A chicken in the air beats its wings (parts 4 and 5). */
    if (mob->kind == MOB_KIND_CHICKEN && !mob->on_ground && part_count > 5) {
        const float beat =
            (((int)(mob->state_timer * 16.0f)) & 1) ? 0.06f : -0.04f;
        for (int i = 4; i <= 5; ++i) {
            parts[i].miny += beat;
            parts[i].maxy += beat;
        }
    }
    /* Individual hide tint, +-8 %: no two cows quite alike. */
    const float tint = 0.92f + (float)((mob->variant >> 3) & 7u) * 0.023f;
    /* The body faces its heading plus the turn it is still working off. */
    const float body_yaw = mob->yaw + mob->turn_offset;
    const float cos_y = cosf(body_yaw);
    const float sin_y = sinf(body_yaw);
    Face faces[MOB_MAX_FACES];
    int face_count = 0;
    unsigned long long t1 = 0;
    if (prof_on) {
        t1 = now_ns();
        prof_transform_ns += t1 - t0;
    }
    for (int p = 0; p < part_count; ++p) {
        const Part *pt = &parts[p];
        const float lx[2] = {pt->minx, pt->maxx};
        const float ly[2] = {pt->miny, pt->maxy};
        const float lz[2] = {pt->minz, pt->maxz};
        const float ca = cosf(pt->ang);
        const float sa = sinf(pt->ang);
        Vert v[8];
        for (int i = 0; i < 8; ++i) {
            float x = lx[(i >> 2) & 1];
            float y = ly[(i >> 1) & 1];
            float z = lz[i & 1];
            const float ux = x, uy = y, uz = z;
            if (is_head[p]) {
                /* Nod about the neck (positive = muzzle down), then turn. */
                const float dy = y - rig->py;
                const float dz = z - rig->pz;
                y = rig->py + dy * hcp - dz * hsp;
                z = rig->pz + dy * hsp + dz * hcp;
                const float dx = x - rig->px;
                const float dz2 = z - rig->pz;
                x = rig->px + dx * hcy + dz2 * hsy;
                z = rig->pz - dx * hsy + dz2 * hcy;
            }
            if (pt->ang != 0.0f) {
                const float dy = y - pt->py;
                const float dz = z - pt->pz;
                y = pt->py + dy * ca - dz * sa;
                z = pt->pz + dy * sa + dz * ca;
            }
            const float ry = y;
            const float rx = x * cos_y + z * sin_y;
            const float rz = -x * sin_y + z * cos_y;
            const float wx = mob->x + rx;
            const float wy = mob->y + ry;
            const float wz = mob->z + rz;
            const float ox = wx - cam_x;
            const float oy = wy - cam_y;
            const float oz = wz - cam_z;
            v[i].wx = wx;
            v[i].wy = wy;
            v[i].wz = wz;
            /* UVs come from the untransformed corner, so the hide stays
               glued to the box through swings and head turns. */
            v[i].lx = ux;
            v[i].ly = uy;
            v[i].lz = uz;
            v[i].cx = ox * cam->rt_x + oz * cam->rt_z;
            v[i].cy = ox * cam->up_x + oy * cam->up_y + oz * cam->up_z;
            v[i].cz = ox * cam->fw_x + oy * cam->fw_y + oz * cam->fw_z;
        }
        for (int f = 0; f < 6 && face_count < MOB_MAX_FACES; ++f) {
            /* Normal: part-space axis -> swing -> yaw, in both spaces. */
            float nx = FACE_N[f][0], ny = FACE_N[f][1], nz = FACE_N[f][2];
            const float ax_nx = nx, ax_ny = ny;
            if (is_head[p]) {
                const float y1 = ny * hcp - nz * hsp;
                const float z1 = ny * hsp + nz * hcp;
                ny = y1;
                const float x2 = nx * hcy + z1 * hsy;
                const float z2 = -nx * hsy + z1 * hcy;
                nx = x2;
                nz = z2;
            }
            if (pt->ang != 0.0f) {
                const float y2 = ny * ca - nz * sa;
                const float z2 = ny * sa + nz * ca;
                ny = y2;
                nz = z2;
            }
            const float wnx = nx * cos_y + nz * sin_y;
            const float wny = ny;
            const float wnz = -nx * sin_y + nz * cos_y;
            const float cnx = wnx * cam->rt_x + wnz * cam->rt_z;
            const float cny =
                wnx * cam->up_x + wny * cam->up_y + wnz * cam->up_z;
            const float cnz =
                wnx * cam->fw_x + wny * cam->fw_y + wnz * cam->fw_z;
            float pcx = 0, pcy = 0, pcz = 0, pwx = 0, pwy = 0, pwz = 0;
            for (int k = 0; k < 4; ++k) {
                const Vert *vv = &v[FACE_IDX[f][k]];
                pcx += vv->cx;
                pcy += vv->cy;
                pcz += vv->cz;
                pwx += vv->wx;
                pwy += vv->wy;
                pwz += vv->wz;
            }
            /* Backface: the face owns pixels only when its normal points
               back at the camera. */
            if (cnx * pcx + cny * pcy + cnz * pcz >= 0.0f) continue;
            Face *dst = &faces[face_count];
            for (int k = 0; k < 4; ++k) {
                const Vert *vv = &v[FACE_IDX[f][k]];
                dst->cx[k] = vv->cx;
                dst->cy[k] = vv->cy;
                dst->cz[k] = vv->cz;
            }
            dst->depth = pcz * 0.25f;
            /* Face-local UVs from part-space corners: the two spanning
               components normalized by the part's own extent, so the hide
               sticks to the box under any yaw or swing. */
            {
                const int ax = ax_nx != 0.0f ? 0 : (ax_ny != 0.0f ? 1 : 2);
                for (int k = 0; k < 4; ++k) {
                    const Vert *vv = &v[FACE_IDX[f][k]];
                    float cu, du, cv, dv, c0, c1;
                    if (ax == 0) {
                        c0 = vv->lz;
                        c1 = vv->ly;
                        du = pt->maxz - pt->minz;
                        dv = pt->maxy - pt->miny;
                        cu = du > 0.0f ? (c0 - pt->minz) / du : 0.0f;
                        cv = dv > 0.0f ? (c1 - pt->miny) / dv : 0.0f;
                    } else if (ax == 1) {
                        c0 = vv->lx;
                        c1 = vv->lz;
                        du = pt->maxx - pt->minx;
                        dv = pt->maxz - pt->minz;
                        cu = du > 0.0f ? (c0 - pt->minx) / du : 0.0f;
                        cv = dv > 0.0f ? (c1 - pt->minz) / dv : 0.0f;
                    } else {
                        c0 = vv->lx;
                        c1 = vv->ly;
                        du = pt->maxx - pt->minx;
                        dv = pt->maxy - pt->miny;
                        cu = du > 0.0f ? (c0 - pt->minx) / du : 0.0f;
                        cv = dv > 0.0f ? (c1 - pt->miny) / dv : 0.0f;
                    }
                    dst->u[k] = cu < 0.0f ? 0.0f : (cu > 1.0f ? 1.0f : cu);
                    dst->v[k] = cv < 0.0f ? 0.0f : (cv > 1.0f ? 1.0f : cv);
                }
            }
            if (hurt) {
                /* Red wash over the lit face, flat for the flash. */
                const uint32_t lit = shade_rgb(pt->color, 0.9f);
                const unsigned r = (((lit >> 16) & 255u) * 45u +
                                    ((HURT_TINT >> 16) & 255u) * 55u) / 100u;
                const unsigned g = (((lit >> 8) & 255u) * 45u +
                                    ((HURT_TINT >> 8) & 255u) * 55u) / 100u;
                const unsigned b = ((lit & 255u) * 45u +
                                    (HURT_TINT & 255u) * 55u) / 100u;
                dst->color = (r << 16) | (g << 8) | b;
                dst->tex = 0;
                dst->shade = 1.0f;
                dst->decal = 0;
            } else {
                float shade;
                if (wny > 0.5f) {
                    shade = SHADE_TOP;
                } else if (wny < -0.5f) {
                    shade = SHADE_BOTTOM;
                } else {
                    const float il2 = 1.0f / sqrtf((pwx - cam_x) * (pwx - cam_x) +
                                                   (pwy - cam_y) * (pwy - cam_y) +
                                                   (pwz - cam_z) * (pwz - cam_z) +
                                                   1e-6f);
                    const float facing =
                        wnx * (cam_x - pwx) * il2 +
                        wny * (cam_y - pwy) * il2 +
                        wnz * (cam_z - pwz) * il2;
                    shade = facing > 0.0f ? SHADE_FRONT : SHADE_SIDE;
                }
                dst->tex = mob_tile_for(pt->color);
                if (dst->tex) shade *= tint;   /* details stay true */
                dst->shade = shade;
                dst->color = shade_rgb(pt->color, shade);
                /* Only the front (+z) face of a decal part wears it. */
                dst->decal = f == 5 ? decal_for(mob->kind, p) : 0;
            }
            ++face_count;
        }
    }
    /* Painter within the mob, far to near: insertion sort, tiny N. */
    for (int i = 1; i < face_count; ++i) {
        Face tmp = faces[i];
        int j = i;
        while (j > 0 && faces[j - 1].depth < tmp.depth) {
            faces[j] = faces[j - 1];
            --j;
        }
        faces[j] = tmp;
    }
    unsigned long long t2 = 0;
    if (prof_on) {
        t2 = now_ns();
        prof_project_ns += t2 - t1;
    }
    int pixels = 0;
    for (int f = 0; f < face_count; ++f) {
        float poly[8][3];
        for (int k = 0; k < 4; ++k) {
            poly[k][0] = faces[f].cx[k];
            poly[k][1] = faces[f].cy[k];
            poly[k][2] = faces[f].cz[k];
        }
        const int n = clip_near(poly);
        if (n < 3) continue;
        int sx[8], sy[8];
        for (int k = 0; k < n; ++k) {
            const float inv = 1.0f / poly[k][2];
            sx[k] = (int)floorf(cam->half_w +
                                (poly[k][0] * inv) * focal_w + 0.5f);
            sy[k] = (int)floorf(cam->half_h -
                                (poly[k][1] * inv) * focal_h + 0.5f);
        }
        for (int k = 1; k + 1 < n; ++k) {
            /* Textured only for intact quads: near-plane clipping rebuilds
               positions without UVs, so a clipped face falls back to its
               flat shade (extreme close-ups only). The tile is preshaded
               once per face (64 texels); the inner loop is fetch+store. */
            if ((faces[f].tex != 0 || faces[f].decal != 0) && n == 4) {
                const uint8_t *tones =
                    faces[f].tex != 0 ? mob_tone_tile(faces[f].tex) : NULL;
                uint32_t tile[64];
                if (tones != NULL) {
                    for (int t = 0; t < 64; ++t)
                        tile[t] = mob_shaded_texel(faces[f].tex, tones[t],
                                                   faces[f].shade);
                } else {
                    for (int t = 0; t < 64; ++t) tile[t] = faces[f].color;
                }
                if (faces[f].decal != 0 && faces[f].decal < MOB_DECAL_COUNT) {
                    /* Rows are drawn top first and v grows upward; the
                       front face is seen from +z, where +x is the viewer's
                       left, so the columns mirror too. */
                    const char *const *rows = MOB_DECALS[faces[f].decal];
                    for (int ty = 0; ty < 8; ++ty) {
                        const char *row = rows[7 - ty];
                        if (!row) continue;
                        for (int tx = 0; tx < 8; ++tx) {
                            const char c = row[7 - tx];
                            if (c == '.' || c == '\0') continue;
                            tile[ty * 8 + tx] =
                                shade_rgb(decal_ink(c), faces[f].shade);
                        }
                    }
                }
                const int i0 = 0, i1 = k, i2 = k + 1;
                fill_tri_textured(target, w, h, sx[i0], sy[i0], sx[i1],
                                  sy[i1], sx[i2], sy[i2], faces[f].u[i0],
                                  faces[f].v[i0], faces[f].u[i1],
                                  faces[f].v[i1], faces[f].u[i2],
                                  faces[f].v[i2], tile, &pixels);
            } else {
                fill_tri(target, w, h, sx[0], sy[0], sx[k], sy[k], sx[k + 1],
                         sy[k + 1], faces[f].color, &pixels);
            }
        }
    }
    if (prof_on) {
        prof_raster_ns += now_ns() - t2;
        ++prof_mobs;
    }
    stat_boxes += part_count;
    stat_faces += face_count;
    stat_pixels += pixels;
}
