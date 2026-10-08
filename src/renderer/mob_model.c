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
#define SHEEP_FACE 0x8a8a82u
#define SHEEP_LEGS 0x6e6e66u
#define SHEEP_EYES 0x2a2028u
#define ZOMBIE_SHIRT 0x567e3eu
#define ZOMBIE_ARMS 0x6a9450u
#define ZOMBIE_SKIN 0x6e9a4eu
#define ZOMBIE_PANTS 0x3a4a6bu
#define ZOMBIE_EYES 0x7a1a1au
#define CREEPER_BODY 0x4a9442u
#define CREEPER_DARK 0x2e6628u
#define CREEPER_FACE 0x1b2d18u
#define SKELETON_BONE 0xc4c4bbu
#define SKELETON_DARK 0x76766cu
#define SKELETON_EYES 0x222220u
#define COW_BODY 0x4d3826u
#define COW_PATCH 0xdcdcd2u
#define COW_HORNS 0x8a8a82u
#define COW_NOSE 0xb08874u
#define COW_EYES 0x2a2028u
#define CHICKEN_BODY 0xf0f0e8u
#define CHICKEN_BEAK 0xd88c24u
#define CHICKEN_COMB 0xb82828u
#define CHICKEN_LEGS 0xd88c24u
#define CHICKEN_EYES 0x2a2028u
#define SPIDER_BODY 0x3a2c26u
#define SPIDER_HEAD 0x2e231eu
#define SPIDER_EYES 0xd8443cu
#define SPIDER_LEGS 0x2a201cu

typedef struct {
    float minx, miny, minz, maxx, maxy, maxz;
    float px, py, pz; /* swing pivot in mob-local blocks */
    float ang;        /* X rotation about the pivot, radians */
    uint32_t color;
} Part;

typedef struct {
    float wx, wy, wz;
    float cx, cy, cz;
} Vert;

typedef struct {
    float cx[4], cy[4], cz[4];
    float depth;
    uint32_t color;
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
        (Part){-0.07f, 0.54f, 0.40f, 0.07f, 0.64f, 0.45f, 0, 0, 0, 0,
               PIG_DARK};
    parts[n++] =
        (Part){-0.18f, 0.80f, 0.24f, -0.10f, 0.88f, 0.32f, 0, 0, 0, 0,
               PIG_DARK};
    parts[n++] =
        (Part){0.10f, 0.80f, 0.24f, 0.18f, 0.88f, 0.32f, 0, 0, 0, 0,
               PIG_DARK};
    /* Eyes as real protruding cubes, not painted pixels: they parallax
       against the head when the camera orbits, which flat detail cannot.
       Sized >= 0.08 blocks: a 0.06 eye projects to ~1 px at five blocks
       and vanishes on rounding, while these survive as 2-3 px. */
    parts[n++] =
        (Part){-0.15f, 0.62f, 0.40f, -0.05f, 0.72f, 0.47f, 0, 0, 0, 0,
               PIG_EYES};
    parts[n++] =
        (Part){0.05f, 0.62f, 0.40f, 0.15f, 0.72f, 0.47f, 0, 0, 0, 0,
               PIG_EYES};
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

static int build_sheep(Part *parts, float swing) {
    int n = 0;
    parts[n++] =
        (Part){-0.32f, 0.35f, -0.35f, 0.32f, 0.95f, 0.30f, 0, 0, 0, 0,
               SHEEP_WOOL};
    parts[n++] =
        (Part){-0.14f, 0.80f, 0.30f, 0.14f, 1.10f, 0.44f, 0, 0, 0, 0,
               SHEEP_FACE};
    parts[n++] =
        (Part){-0.20f, 1.05f, 0.24f, 0.20f, 1.22f, 0.44f, 0, 0, 0, 0,
               SHEEP_WOOL};
    parts[n++] =
        (Part){-0.11f, 0.92f, 0.44f, -0.03f, 1.00f, 0.50f, 0, 0, 0, 0,
               SHEEP_EYES};
    parts[n++] =
        (Part){0.03f, 0.92f, 0.44f, 0.11f, 1.00f, 0.50f, 0, 0, 0, 0,
               SHEEP_EYES};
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
    parts[n++] =
        (Part){-0.13f, 1.60f, 0.17f, -0.05f, 1.70f, 0.25f, 0, 0, 0, 0,
               ZOMBIE_EYES};
    parts[n++] =
        (Part){0.05f, 1.60f, 0.17f, 0.13f, 1.70f, 0.25f, 0, 0, 0, 0,
               ZOMBIE_EYES};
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
    parts[n++] = (Part){-0.08f, 1.25f, 0.16f, 0.08f, 1.45f, 0.22f, 0, 0, 0, 0, CREEPER_FACE};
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
    parts[n++] = (Part){-0.12f, 1.60f, 0.15f, -0.04f, 1.70f, 0.22f, 0, 0, 0, 0, SKELETON_EYES};
    parts[n++] = (Part){0.04f, 1.60f, 0.15f, 0.12f, 1.70f, 0.22f, 0, 0, 0, 0, SKELETON_EYES};
    return n;
}

static int build_cow(Part *parts, float swing) {
    int n = 0;
    parts[n++] = (Part){-0.30f, 0.35f, -0.35f, 0.30f, 0.95f, 0.30f, 0, 0, 0, 0, COW_BODY};
    parts[n++] = (Part){-0.16f, 0.80f, 0.30f, 0.16f, 1.15f, 0.48f, 0, 0, 0, 0, COW_BODY};
    parts[n++] = (Part){-0.10f, 0.75f, 0.48f, 0.10f, 0.90f, 0.55f, 0, 0, 0, 0, COW_NOSE};
    parts[n++] = (Part){-0.22f, 1.12f, 0.32f, -0.16f, 1.25f, 0.38f, 0, 0, 0, 0, COW_HORNS};
    parts[n++] = (Part){0.16f, 1.12f, 0.32f, 0.22f, 1.25f, 0.38f, 0, 0, 0, 0, COW_HORNS};
    parts[n++] = (Part){-0.17f, 0.95f, 0.44f, -0.10f, 1.05f, 0.51f, 0, 0, 0, 0, COW_EYES};
    parts[n++] = (Part){0.10f, 0.95f, 0.44f, 0.17f, 1.05f, 0.51f, 0, 0, 0, 0, COW_EYES};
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
    parts[n++] = (Part){-0.14f, 0.68f, 0.45f, -0.04f, 0.76f, 0.51f, 0, 0, 0, 0, SPIDER_EYES};
    parts[n++] = (Part){0.04f, 0.68f, 0.45f, 0.14f, 0.76f, 0.51f, 0, 0, 0, 0, SPIDER_EYES};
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
    /* Frustum pre-check: skip the whole model when its bounding sphere
       projects fully off-screen. */
    {
        const float rr = dx0 * cam->rt_x + dz0 * cam->rt_z;
        const float uu =
            dx0 * cam->up_x + dy0 * cam->up_y + dz0 * cam->up_z;
        const float rad =
            (mob->height * 0.68f * cam->half_h / center_depth) * 0.75f + 4.0f;
        const float sx = cam->half_w + (rr / center_depth) * cam->half_w;
        const float sy = cam->half_h - (uu / center_depth) * cam->half_h;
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
    const int hurt = mob->ai_state == MOB_AI_HURT;
    const float swing =
        walking ? MOB_SWING[((int)(mob->state_timer * 6.0f)) & 7] : 0.0f;
    Part parts[MOB_MODEL_MAX_PARTS];
    int part_count = 0;
    if (mob->kind == MOB_KIND_PIG)
        part_count = build_pig(parts, swing);
    else if (mob->kind == MOB_KIND_SHEEP)
        part_count = build_sheep(parts, swing);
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
    else
        return;
    const float cos_y = cosf(mob->yaw);
    const float sin_y = sinf(mob->yaw);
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
            v[i].cx = ox * cam->rt_x + oz * cam->rt_z;
            v[i].cy = ox * cam->up_x + oy * cam->up_y + oz * cam->up_z;
            v[i].cz = ox * cam->fw_x + oy * cam->fw_y + oz * cam->fw_z;
        }
        for (int f = 0; f < 6 && face_count < MOB_MAX_FACES; ++f) {
            /* Normal: part-space axis -> swing -> yaw, in both spaces. */
            float nx = FACE_N[f][0], ny = FACE_N[f][1], nz = FACE_N[f][2];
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
            if (hurt) {
                dst->color = 0xffffffu;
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
                dst->color = shade_rgb(pt->color, shade);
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
                                (poly[k][0] * inv) * cam->half_w + 0.5f);
            sy[k] = (int)floorf(cam->half_h -
                                (poly[k][1] * inv) * cam->half_h + 0.5f);
        }
        for (int k = 1; k + 1 < n; ++k)
            fill_tri(target, w, h, sx[0], sy[0], sx[k], sy[k], sx[k + 1],
                     sy[k + 1], faces[f].color, &pixels);
    }
    if (prof_on) {
        prof_raster_ns += now_ns() - t2;
        ++prof_mobs;
    }
    stat_boxes += part_count;
    stat_faces += face_count;
    stat_pixels += pixels;
}
