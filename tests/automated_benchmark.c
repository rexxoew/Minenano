/* Minenano automated performance suite.
 *
 * Runs ten deterministic scenarios, each in every configuration of interest,
 * without any input from the player. The point is that a performance claim
 * about this renderer should be reproducible by running one command, not by
 * someone playing for ten minutes and forming an impression.
 *
 * Design rules, in order of importance:
 *
 *  1. **Deterministic.** Same seed, same start pose, same day phase, same
 *     resolution, same number of frames. Two runs of the same scenario on the
 *     same machine produce the same picture; only the timings differ.
 *  2. **Repeated, not averaged.** Each (scenario, configuration) is measured
 *     in several interleaved blocks. Host timing drifts by tens of percent
 *     between runs, so the reported figure is the median of the per-block
 *     medians and p95/p99/worst are reported beside it. A mean alone would
 *     hide exactly the stalls this suite exists to find.
 *  3. **Attributed.** Cell counts, world lookups, distant probes, section
 *     skips and distant cache hits/misses are reported per scenario, so a cost
 *     can be traced to a mechanism instead of to "the raycast".
 *  4. **Honest about the target.** These are DESKTOP BENCHMARK numbers. The
 *     `--target=nano` mode applies the device's own measured cost per unit
 *     (from the in-game PERFORMANCE CALIBRATION screen) to this run's work
 *     counters. It is a calibrated model: it is labelled as one everywhere it
 *     appears, it carries the device's per-unit costs and this host's work,
 *     and it never replaces a real device measurement.
 *
 * Usage:
 *   automated_benchmark <atlas.ppm> [frames] [width] [blocks] [scenario|all]
 *                       [--target=host|nano] [--profile=path]
 *
 * Output: a CSV on stdout, a human summary on stderr, and `--target=nano`
 * adds model columns derived from the calibration profile.
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define MAX_SAMPLES 8192
#define MAX_BLOCKS 64
#define FRAME_BUDGET_MS 33.3    /* the 30 FPS budget, for the over-budget count */

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static double ns_per_count = 0.0;
    LARGE_INTEGER count;
    if (ns_per_count == 0.0) {
        LARGE_INTEGER frequency;
        if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart == 0)
            return 0;
        ns_per_count = 1.0e9 / (double)frequency.QuadPart;
    }
    if (!QueryPerformanceCounter(&count)) return 0;
    return (uint64_t)((double)count.QuadPart * ns_per_count);
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull + (uint64_t)value.tv_nsec;
}
#endif

/* The world seed. Overridable with `--seed=` / `--seed=profile` so the
   calibrated model can be evaluated on the same world the device measured:
   the calibration profile records the seed its frame stages ran on, and a
   model built from a different world's cell counts is comparing two different
   pictures rather than a prediction against a measurement. */
static unsigned g_seed = SEED;
static int g_seed_from_profile = 0;

static int compare_u64(const void *left, const void *right) {
    const uint64_t a = *(const uint64_t *)left;
    const uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

static int compare_double(const void *left, const void *right) {
    const double a = *(const double *)left;
    const double b = *(const double *)right;
    return (a > b) - (a < b);
}

static double median_of(double *values, int count) {
    if (count <= 0) return 0.0;
    qsort(values, (size_t)count, sizeof(double), compare_double);
    return count % 2 ? values[count / 2]
                     : (values[count / 2 - 1] + values[count / 2]) / 2.0;
}

/* ------------------------------------------------------------------------- */
/* Sample set                                                                */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint64_t values[MAX_SAMPLES];
    int count;
} Samples;

static void samples_add(Samples *s, uint64_t ns) {
    if (s->count < MAX_SAMPLES) s->values[s->count++] = ns;
}

static void samples_sort(Samples *s) {
    qsort(s->values, (size_t)s->count, sizeof(uint64_t), compare_u64);
}

/* p in 0..100. Requires a sorted set. */
static double samples_percentile_ms(const Samples *s, double p) {
    if (s->count <= 0) return 0.0;
    int index = (int)((p / 100.0) * (double)(s->count - 1) + 0.5);
    if (index < 0) index = 0;
    if (index >= s->count) index = s->count - 1;
    return (double)s->values[index] / 1e6;
}

/* ------------------------------------------------------------------------- */
/* Scenario description                                                      */
/* ------------------------------------------------------------------------- */

/* Where the scenario starts, and how it moves. `setup` places the camera and
   returns 0 if the world has no suitable place for it (the scenario is then
   skipped and reported as such rather than silently measuring nothing). */
typedef struct {
    const char *name;
    int (*setup)(Game *game);
    void (*advance)(Game *game, float dt);
    int frames;
} Scenario;

static void pose(Game *game, float x, float y, float z, float yaw,
                 float pitch) {
    game->x = x;
    game->y = y;
    game->z = z;
    game->yaw = yaw;
    game->pitch = pitch;
}

/* Ground height from the generator, so a moving camera stays above terrain
   without depending on the physics or on which columns happen to be resident. */
static float surface_eye(Game *game, float x, float z) {
    const int h = worldgen_surface_height(game->seed,
                                          MINENANO_WORLDGEN_VERSION,
                                          minenano_floorf(x),
                                          minenano_floorf(z));
    return (float)(h < 0 ? WORLD_SEA_LEVEL : h) + 1.05f + PLAYER_EYE_HEIGHT;
}

/* Highest and lowest column in a box, used to frame relief. */
static int relief_columns(const Game *game, int cx, int cz, int half,
                          int *hi_x, int *hi_z, int *hi_h, int *lo_x,
                          int *lo_z) {
    int best = -1, worst = 1 << 30;
    int bx = cx, bz = cz, lx = cx, lz = cz;
    for (int z = cz - half; z <= cz + half; z += 2) {
        for (int x = cx - half; x <= cx + half; x += 2) {
            const int h = worldgen_surface_height(game->seed,
                                                  MINENANO_WORLDGEN_VERSION, x,
                                                  z);
            if (h < 0) continue;
            if (h > best) { best = h; bx = x; bz = z; }
            if (h < worst) { worst = h; lx = x; lz = z; }
        }
    }
    if (best < 0) return 0;
    *hi_x = bx; *hi_z = bz; *hi_h = best;
    *lo_x = lx; *lo_z = lz;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Scenarios                                                                 */
/* ------------------------------------------------------------------------- */

static float g_anchor_x, g_anchor_z;   /* scenario start, for repeatability */

static int setup_relief(Game *game) {
    int hx, hz, hh, lx, lz;
    if (!relief_columns(game, WORLD_WIDTH / 2, WORLD_DEPTH / 2, 40, &hx, &hz,
                        &hh, &lx, &lz))
        return 0;
    pose(game, (float)hx + 0.5f, (float)hh + 2.0f + PLAYER_EYE_HEIGHT,
         (float)hz + 0.5f, atan2f((float)(lx - hx), (float)(lz - hz)), -0.30f);
    g_anchor_x = game->x;
    g_anchor_z = game->z;
    return 1;
}

static int setup_flat(Game *game) {
    /* Flattest column in a box: the ground a player actually stands on. */
    int best_spread = 1 << 30, bx = WORLD_WIDTH / 2, bz = WORLD_DEPTH / 2;
    int best_h = 0;
    for (int z = WORLD_DEPTH / 2 - 40; z <= WORLD_DEPTH / 2 + 40; z += 2) {
        for (int x = WORLD_WIDTH / 2 - 40; x <= WORLD_WIDTH / 2 + 40; x += 2) {
            int lo = 1 << 30, hi = -1;
            for (int i = 0; i < 5; ++i) {
                static const int off[5][2] = {{0, 0}, {-2, 0}, {2, 0},
                                              {0, -2}, {0, 2}};
                const int h = worldgen_surface_height(
                    game->seed, MINENANO_WORLDGEN_VERSION, x + off[i][0],
                    z + off[i][1]);
                if (h < 0) { hi = -1; break; }
                if (h < lo) lo = h;
                if (h > hi) hi = h;
            }
            if (hi < 0) continue;
            if (hi - lo < best_spread) {
                best_spread = hi - lo;
                bx = x;
                bz = z;
                best_h = hi;
            }
        }
    }
    if (best_spread > 4) return 0;
    pose(game, (float)bx + 0.5f, (float)best_h + 1.05f + PLAYER_EYE_HEIGHT,
         (float)bz + 0.5f, 0.0f, -0.12f);
    g_anchor_x = game->x;
    g_anchor_z = game->z;
    return 1;
}

static int setup_water(Game *game) {
    /* Nearest sea column with water ahead of it and on both sides. */
    int best = -1, bx = 0, bz = 0;
    for (int z = 64; z < WORLD_DEPTH - 64; z += 2) {
        for (int x = 64; x < WORLD_WIDTH - 64; x += 2) {
            uint8_t here = BLOCK_AIR, ahead = BLOCK_AIR, side = BLOCK_AIR;
            /* game->seed, not SEED: with --seed= this must look at the same
               world the rest of the scenario is placed in. */
            if (worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x,
                                  WORLD_SEA_LEVEL, z, &here) != WORLDGEN_OK ||
                worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x,
                                  WORLD_SEA_LEVEL, z + 4,
                                  &ahead) != WORLDGEN_OK ||
                worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x + 4,
                                  WORLD_SEA_LEVEL, z, &side) != WORLDGEN_OK)
                continue;
            if (here != BLOCK_WATER || ahead != BLOCK_WATER ||
                side != BLOCK_WATER)
                continue;
            const int dx = x - WORLD_WIDTH / 2, dz = z - WORLD_DEPTH / 2;
            const int distance = dx * dx + dz * dz;
            if (best >= 0 && distance >= best) continue;
            best = distance;
            bx = x;
            bz = z;
        }
    }
    if (best < 0) return 0;
    pose(game, (float)bx + 0.5f, (float)WORLD_SEA_LEVEL + 2.4f,
         (float)bz + 0.5f, 0.0f, -0.22f);
    g_anchor_x = game->x;
    g_anchor_z = game->z;
    return 1;
}

static int setup_air(Game *game) {
    if (!setup_relief(game)) return 0;
    game->y += 26.0f;
    game->pitch = -0.55f;      /* looking down at the ground from above */
    return 1;
}

static int setup_sky(Game *game) {
    if (!setup_flat(game)) return 0;
    game->pitch = 0.62f;       /* predominantly up */
    return 1;
}

static int setup_horizon(Game *game) {
    if (!setup_relief(game)) return 0;
    game->pitch = -0.03f;      /* as close to level as the framing allows */
    return 1;
}

static int setup_terrain(Game *game) { return setup_relief(game); }

static int setup_idle(Game *game) { return setup_relief(game); }

static int setup_turn(Game *game) { return setup_relief(game); }

static int setup_forward(Game *game) {
    if (!setup_flat(game)) return 0;
    game->yaw = 0.0f;
    game->pitch = -0.16f;
    return 1;
}

static int setup_transition(Game *game) {
    /* Stand exactly on a chunk boundary and sweep across it, so the
       detailed -> distant handoff fires on every frame rather than once. */
    if (!setup_flat(game)) return 0;
    game->x = (float)((minenano_floorf(game->x) >> 4) << 4) + 0.5f;
    game->z = (float)((minenano_floorf(game->z) >> 4) << 4) + 0.5f;
    g_anchor_x = game->x;
    g_anchor_z = game->z;
    return 1;
}

static int setup_stress(Game *game) { return setup_forward(game); }

/* --- motion ------------------------------------------------------------- */

static void advance_none(Game *game, float dt) { (void)game; (void)dt; }

static void advance_turn(Game *game, float dt) {
    game->yaw += 0.9f * dt;                 /* a full sweep every ~7 s */
    if (game->yaw > 6.2831853f) game->yaw -= 6.2831853f;
}

static void advance_forward(Game *game, float dt) {
    const float speed = 3.2f;               /* walking, not sprinting */
    game->x += sinf(game->yaw) * speed * dt;
    game->z += cosf(game->yaw) * speed * dt;
    game->y = surface_eye(game, game->x, game->z);
}

static float g_transition_phase;

static void advance_transition(Game *game, float dt) {
    /* Oscillate across the boundary so the handoff and the window edge are hit
       continuously, in both directions. */
    float *phase = &g_transition_phase;
    *phase += dt;
    const float swing = sinf(*phase * 2.0f) * 26.0f;
    game->x = g_anchor_x + swing;
    game->y = surface_eye(game, game->x, game->z);
}

static void advance_stress(Game *game, float dt) {
    advance_forward(game, dt);
    game->yaw += 1.1f * dt;
    game->pitch = -0.10f + 0.35f * sinf(game->yaw * 0.7f);
}

static const Scenario SCENARIOS[] = {
    {"idle",       setup_idle,       advance_none,       300},
    {"turn",       setup_turn,       advance_turn,       300},
    {"forward",    setup_forward,    advance_forward,    300},
    {"air",        setup_air,        advance_none,       300},
    {"sky",        setup_sky,        advance_none,       300},
    {"horizon",    setup_horizon,    advance_none,       300},
    {"terrain",    setup_terrain,    advance_none,       300},
    {"water",      setup_water,      advance_none,       300},
    {"transition", setup_transition, advance_transition, 300},
    {"stress",     setup_stress,     advance_stress,     300},
};
#define SCENARIO_COUNT ((int)(sizeof(SCENARIOS) / sizeof(SCENARIOS[0])))

/* ------------------------------------------------------------------------- */
/* Configurations                                                            */
/* ------------------------------------------------------------------------- */

/* Render-distance presets, mirroring the table in voxel_renderer.c
   (`render_dist_presets`). Duplicated rather than exported because the harness
   must be able to measure the shipping presets without being able to change
   them, and because the preset has to be pinned: apply_render_dist() rewrites
   the budget and the skip flag from the preset on every frame, so an unpinned
   harness switch would silently do nothing. `--preset=` selects one; the
   default is FAR, which is what the measurements in docs/ used. */
typedef struct {
    const char *name;
    int steps;
    float fog;
    float lod;
    int skip;
} RenderPreset;

static const RenderPreset PRESETS[] = {
    {"short",  18,  9.0f,  9.0f, 0},
    {"normal", 30, 15.0f, 15.0f, 0},
    {"far",   240, 96.0f, 96.0f, 1},
};
#define PRESET_COUNT ((int)(sizeof(PRESETS) / sizeof(PRESETS[0])))
static int g_preset = 2;   /* far */

/* The only variable left between configurations is the switch under test. */
typedef struct {
    const char *name;
    int lod;            /* distant level */
    int detail_skip;    /* detailed empty-section skip */
    int distant_skip;   /* distant empty-section skip */
} Config;

static const Config CONFIGS[] = {
    {"lod_off",         0, 1, 1},
    {"lod_on",          1, 1, 1},
    {"lod_off_noskip",  0, 0, 0},
    {"lod_on_noskip",   1, 0, 0},
    {"lod_on_lod0skip", 1, 1, 0},
};
#define CONFIG_COUNT ((int)(sizeof(CONFIGS) / sizeof(CONFIGS[0])))

static void apply_config(const Config *c) {
    const RenderPreset *p = &PRESETS[g_preset];
    voxel_renderer_set_ray_budget(p->steps, p->fog, p->lod);
    voxel_renderer_set_lod_enabled(c->lod);
    /* The configs that are meant to be "the shipping configuration" follow the
       preset's own skip setting; the ones that exist to measure the skip force
       it off. At SHORT and NORMAL the preset ships with the skip off, so
       `lod_off_noskip` and `lod_off` there measure the same thing — which is
       itself the answer to "is the skip in that preset doing anything". */
    voxel_renderer_set_section_skip(c->detail_skip ? p->skip : 0);
    voxel_renderer_set_lod1_section_skip(c->distant_skip);
}

/* ------------------------------------------------------------------------- */
/* Calibrated performance model                                              */
/* ------------------------------------------------------------------------- */

/* The device profile, written by the in-game PERFORMANCE CALIBRATION screen.
   Every *_ns value in it is DEVICE nanoseconds per unit of work measured on
   the device that produced it. There is no host number and no ratio in the
   file, which is the whole point: the model below is then

       model_ns = pixels * (pixel_ns + shade_ns)   (a pixel stored and shaded)
                + cells  * dda_ns                 (a detailed or distant step)
                + texels * texture_ns             (a textured hit fetched)
                + entries * entry_test_ns         (a section-entry decision)
                + saved  * dda_ns                 (entry-simulated steps, off
                   the cells count — priced at dda_ns as a stated
                   approximation)
                + blends * water_blend_ns         (a water back-surface blend)

   Six terms, no free parameter: a device cost per unit against a host count.

   **The world-lookup and distant-probe counters are deliberately not terms.**
   They mix costs that differ by a factor of about thirty: `world_lookups`
   counts both the cached `blocks[index]` reads inside the walk (which the DDA
   stage already carries, and which are most of the count) and the per-chunk
   `world_resolve_column` calls (which are few, and which are what the standalone
   lookup stage actually measures — 179 ns on the RG Nano). Pricing the total by
   the standalone figure overcounted the device's own frames by about 1.9x,
   which is why it is out. The values stay in the profile and are printed as
   diagnostics; they are not model inputs.

   **Scoring rules, because an earlier version of this comment got them right
   only by accident.** The device's frame stages rendered one particular world,
   so a model scored against another seed's cell counts is not being tested at
   all. Pass `--seed=profile` (`run-performance-suite.*` does it automatically
   whenever a profile is applied); without it the run warns and the model column
   is not comparable to the device frames printed beside it.

   **And the per-cell cost has to be a measured cost.** A `profile_version` 1
   file cannot supply one: its walk stages were timed with the direction fan
   inside the clock, so `dda_ns` is the step plus a share of four
   transcendentals, and a Cortex-A7 takes far longer over those than over the
   step. The loader warns and this comment repeats it because the failure mode
   is silent — the model still produces a number, and the number is wrong by
   more than the effect anyone is trying to measure. Use a v2 profile for the
   per-cell term, or use none at all.

   On the first real device profile, scored on the device's own world, the three
   terms land at 60.1 vs 57.8 ms (distant level off, 1.04x) and 130.0 vs 89.3 ms
   (on, 1.46x). The second figure is not the model's error: on those frames the
   per-cell term is about 93% of the total, and that profile's `dda_ns` is
   inflated by the harness defect in docs/NANO_PERFORMANCE_PROFILE.md §2.3. With
   a clean per-cell cost the model is expected to fall to the ~0.6 of a measured
   frame that a host profile gives on the host — an out-of-order desktop core
   does not run a standalone microbenchmark the way it runs the real interleaved
   loop, while the in-order Cortex-A7 does. That prediction is what the next
   device run tests, and docs/NANO_PERFORMANCE_PROFILE.md §4 carries the table.

   with the unit counts taken from the HOST run's counters. That is a
   calibrated model, not a cycle-accurate simulation and not a measurement:
   it carries the device's real per-unit costs and this host's real work, and
   nothing about the device's memory system, cache behaviour or scheduler.

   A key that is missing from the profile leaves its term at zero and is
   reported as missing rather than being treated as a free primitive. */
typedef struct {
    int loaded;
    double pixel_ns;        /* per framebuffer pixel stored */
    double shade_ns;        /* per pixel shaded: light, fog, clamps */
    double texture_ns;      /* per atlas texel fetched */
    double dda_ns;          /* per DDA cell step */
    double cast_ns;         /* per cast() call, traversal only */
    double world_lookup_ns; /* per detailed block read */
    double lod_probe_ns;    /* per distant probe */
    double section_skip_ns; /* per empty-section jump */
    double entry_test_ns;   /* per section-entry vertical decision */
    double water_blend_ns;  /* per water back-surface blend */
    double frame_lod0_ns;   /* per whole frame, distant level off */
    double frame_lod1_ns;   /* per whole frame, distant level on */
    double int_math_ns, float_math_ns, memcpy_ns, mem_scan_ns;
    int frame_width, frame_height;
    /* The configuration the device's frame stages ran under. A frame time
       without it is uninterpretable: the same renderer at SHORT and at FAR
       differs by more than a factor of two on the RG Nano. Both the preset and
       the numbers behind it are carried, so the comparison never rests on an
       enum's ordering. */
    int render_dist;
    int steps;
    double fog, lod_distance;
    int section_skip;
    double pose_yaw, pose_pitch;
    unsigned seed;
    /* 2 or later means a stage's setup was kept outside its timed region. A
       version 1 file's walk stages were measured with the direction fan inside
       the clock, which is what the WARNING in main() is about. */
    int profile_version;
} NanoProfile;

static void profile_defaults(NanoProfile *p) { memset(p, 0, sizeof(*p)); }

/* The profile writes its floats with three decimals, so an exact compare would
   be a coin toss on the parse. (Not named `near`: windows.h still defines that
   as a macro for a 16-bit pointer qualifier, which is a compile error the
   moment this is built on Windows.) */
static int close_enough(double a, double b) { return fabs(a - b) < 0.05; }

/* Line-oriented, because the profile carries comments and a comment that
   tripped a `fscanf("%s %lf")` loop would silently truncate the profile. */
static int profile_load(NanoProfile *p, const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    char line[256];
    int keys = 0;
    while (fgets(line, sizeof(line), file)) {
        char *cursor = line;
        while (*cursor == ' ' || *cursor == '\t') ++cursor;
        if (*cursor == '#' || *cursor == '\n' || *cursor == '\r' || !*cursor)
            continue;
        char key[64];
        double value = 0.0;
        if (sscanf(cursor, "%63s %lf", key, &value) != 2) continue;
        if (strcmp(key, "pixel_ns") == 0) p->pixel_ns = value;
        else if (strcmp(key, "shade_ns") == 0) p->shade_ns = value;
        else if (strcmp(key, "texture_ns") == 0) p->texture_ns = value;
        else if (strcmp(key, "dda_ns") == 0) p->dda_ns = value;
        else if (strcmp(key, "cast_ns") == 0) p->cast_ns = value;
        else if (strcmp(key, "world_lookup_ns") == 0) p->world_lookup_ns = value;
        else if (strcmp(key, "lod_probe_ns") == 0) p->lod_probe_ns = value;
        else if (strcmp(key, "section_skip_ns") == 0) p->section_skip_ns = value;
        else if (strcmp(key, "entry_test_ns") == 0) p->entry_test_ns = value;
        else if (strcmp(key, "water_blend_ns") == 0) p->water_blend_ns = value;
        else if (strcmp(key, "frame_lod0_ns") == 0) p->frame_lod0_ns = value;
        else if (strcmp(key, "frame_lod1_ns") == 0) p->frame_lod1_ns = value;
        else if (strcmp(key, "int_math_ns") == 0) p->int_math_ns = value;
        else if (strcmp(key, "float_math_ns") == 0) p->float_math_ns = value;
        else if (strcmp(key, "memcpy_ns") == 0) p->memcpy_ns = value;
        else if (strcmp(key, "mem_scan_ns") == 0) p->mem_scan_ns = value;
        else if (strcmp(key, "frame_width") == 0) p->frame_width = (int)value;
        else if (strcmp(key, "frame_height") == 0) p->frame_height = (int)value;
        else if (strcmp(key, "profile_version") == 0)
            p->profile_version = (int)value;
        else if (strcmp(key, "render_dist") == 0) p->render_dist = (int)value;
        else if (strcmp(key, "steps") == 0) p->steps = (int)value;
        else if (strcmp(key, "fog") == 0) p->fog = value;
        else if (strcmp(key, "lod_distance") == 0) p->lod_distance = value;
        else if (strcmp(key, "section_skip") == 0) p->section_skip = (int)value;
        else if (strcmp(key, "pose_yaw") == 0) p->pose_yaw = value;
        else if (strcmp(key, "pose_pitch") == 0) p->pose_pitch = value;
        else if (strcmp(key, "seed") == 0) p->seed = (unsigned)value;
        else continue;
        ++keys;
    }
    fclose(file);
    p->loaded = keys > 0;
    return p->loaded;
}

/* The model's three terms, in nanoseconds, for one measured frame. Each term
   is dropped and counted as missing when its device cost is absent, so a
   profile that only carries some stages produces a partial model that says so
   instead of a confident number. */
/* The six terms separately, because the total alone cannot answer "what do I
   make cheaper". pixels*pixel and pixels*shade are constant across scenarios at
   a fixed resolution; the traversal, texture, entry-test and blend terms move
   with the scene, which is what makes them the ones worth attributing. */
typedef struct {
    double ns;
    double pixel_ns, shade_ns, dda_ns, texture_ns, entry_ns, blend_ns;
    int missing;
} ModelEstimate;

static ModelEstimate model_frame_ns(const NanoProfile *p, int width, int height,
                                    const LodStats *counters) {
    ModelEstimate out;
    out.ns = 0.0;
    out.missing = 0;
    out.pixel_ns = 0.0;
    out.shade_ns = 0.0;
    out.dda_ns = 0.0;
    out.texture_ns = 0.0;
    out.entry_ns = 0.0;
    out.blend_ns = 0.0;
    const double pixels = (double)width * (double)height;
    const double cells = (double)(counters->cells[0] + counters->cells[1]);
    const double texels =
        (double)(counters->lod0_hit_pixels + counters->lod1_hit_pixels);
    /* Entry-simulated steps are not in cells (one outer iteration covers N),
       so without this term a frame that skips more would model as cheaper
       than the walk it runs. Priced at dda_ns: an approximation stated
       plainly — the simulation skips the block loads, so this slightly
       overstates them, erring toward a conservative model. */
    const double saved = (double)counters->entry_cells_saved;
    const double entries = (double)counters->section_entries;
    const double blends = (double)counters->water_pixels;
    if (p->pixel_ns > 0.0) out.pixel_ns = pixels * p->pixel_ns;
    else ++out.missing;
    if (p->shade_ns > 0.0) out.shade_ns = pixels * p->shade_ns;
    else ++out.missing;
    if (p->dda_ns > 0.0) out.dda_ns = (cells + saved) * p->dda_ns;
    else ++out.missing;
    if (p->texture_ns > 0.0) out.texture_ns = texels * p->texture_ns;
    else ++out.missing;
    if (p->entry_test_ns > 0.0) out.entry_ns = entries * p->entry_test_ns;
    else ++out.missing;
    if (p->water_blend_ns > 0.0) out.blend_ns = blends * p->water_blend_ns;
    else ++out.missing;
    out.ns = out.pixel_ns + out.shade_ns + out.dda_ns + out.texture_ns +
             out.entry_ns + out.blend_ns;
    return out;
}

/* ------------------------------------------------------------------------- */
/* Frame pumping                                                             */
/* ------------------------------------------------------------------------- */

/* Windows and streaming only. The day phase is deliberately NOT advanced: the
   lighting has to be identical between configurations or the comparison is
   between two different pictures. */
static void pump(Game *game) {
    const int bx = minenano_floorf(game->x);
    const int bz = minenano_floorf(game->z);
    world_request_window(game->world, bx >> 4, bz >> 4);
    if (game->lod) lod_request_window(game->lod, bx, bz);
    for (int i = 0; i < 4; ++i) {
        if (game_world_stream_step(game) == WORLD_STEP_READY) break;
    }
    if (game->lod) (void)lod_stream_step(game->lod);
}

/* Drains both windows completely, so a block never starts with a cold cache
   and the first frames of a block are not measuring generation. */
static void drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
}

/* ------------------------------------------------------------------------- */
/* One measurement                                                           */
/* ------------------------------------------------------------------------- */

typedef struct {
    double draw_median, draw_p95, draw_p99, draw_worst, draw_mean;
    double stream_median;
    double avg_fps, min_fps;
    int frames_over_budget;
    LodStats counters;          /* from one counting pass on the same frame */
    double model_ms;            /* calibrated estimate, when a profile is set */
    double model_terms[6];      /* pixel, shade, traversal, texture, entry,
                                   blend, in ms */
    int model_missing;          /* cost terms the profile did not carry */
    /* Resident pools, which do not drift between runs: the two numbers a
       memory claim has to be based on. docs/NANO_MEMORY.md reads them. */
    unsigned long long lod_bytes;
    int lod_ready_chunks;
    int world_ready_columns;
} Result;

static void measure(Game *game, Fbdev *fb, const Scenario *sc, const Config *cfg,
                    int frames, int blocks, const NanoProfile *profile,
                    Result *out) {
    memset(out, 0, sizeof(*out));
    Samples draw = {0}, stream = {0};
    double block_medians[MAX_BLOCKS];
    int block_count = 0;
    double stream_medians[MAX_BLOCKS];
    int stream_count = 0;

    for (int b = 0; b < blocks; ++b) {
        /* Reset the pose so every block starts from the same place: a scenario
           that moves must not drift across blocks, or the blocks would be
           measuring different terrain. */
        if (!sc->setup(game)) return;
        drain(game);
        apply_config(cfg);

        /* Warm up on this block's own frames, then measure. */
        for (int i = 0; i < 4; ++i) {
            sc->advance(game, 1.0f / 60.0f);
            pump(game);
            voxel_renderer_draw(fb, game);
        }

        Samples block_draw = {0};
        Samples block_stream = {0};
        for (int i = 0; i < frames; ++i) {
            sc->advance(game, 1.0f / 60.0f);
            const uint64_t s0 = now_ns();
            pump(game);
            const uint64_t s1 = now_ns();
            voxel_renderer_draw(fb, game);
            const uint64_t s2 = now_ns();
            if (s1 > s0) samples_add(&block_stream, s1 - s0);
            if (s2 > s1) samples_add(&block_draw, s2 - s1);
        }
        if (block_draw.count == 0) return;
        samples_sort(&block_draw);
        block_medians[block_count++] = samples_percentile_ms(&block_draw, 50.0);
        /* Everything feeds the global set too, so p95/p99/worst describe all
           the measured frames rather than one block's. */
        for (int i = 0; i < block_draw.count; ++i)
            samples_add(&draw, block_draw.values[i]);
        if (block_stream.count > 0) {
            samples_sort(&block_stream);
            stream_medians[stream_count++] =
                samples_percentile_ms(&block_stream, 50.0);
            for (int i = 0; i < block_stream.count; ++i)
                samples_add(&stream, block_stream.values[i]);
        }
    }
    if (block_count == 0) return;

    /* Median of the per-block medians: the drift-cancelling figure. */
    out->draw_median = median_of(block_medians, block_count);
    out->stream_median = median_of(stream_medians, stream_count);

    samples_sort(&draw);
    out->draw_p95 = samples_percentile_ms(&draw, 95.0);
    out->draw_p99 = samples_percentile_ms(&draw, 99.0);
    out->draw_worst = samples_percentile_ms(&draw, 100.0);
    double total = 0.0;
    for (int i = 0; i < draw.count; ++i) total += (double)draw.values[i];
    out->draw_mean = total / (double)draw.count / 1e6;
    out->avg_fps = out->draw_mean > 0.0 ? 1000.0 / out->draw_mean : 0.0;
    out->min_fps = out->draw_worst > 0.0 ? 1000.0 / out->draw_worst : 0.0;
    for (int i = 0; i < draw.count; ++i)
        if ((double)draw.values[i] / 1e6 > FRAME_BUDGET_MS)
            ++out->frames_over_budget;

    /* Counting pass on the same frame the timing pass ended on. */
    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_lod_stats(1);
    voxel_renderer_draw(fb, game);
    voxel_renderer_set_lod_stats(0);
    voxel_renderer_get_lod_stats(&out->counters);

    out->lod_bytes = (unsigned long long)lod_bytes(game->lod);
    out->lod_ready_chunks = lod_ready_chunks(game->lod);
    out->world_ready_columns = world_ready_count(game->world);

    if (profile) {
        /* The counters this needs are already in `out->counters`: the counting
           pass above ran on the last frame of the timed pass. No second
           measurement is taken, because a second pass would put two different
           moments in one row. */
        const ModelEstimate estimate =
            model_frame_ns(profile, fb->width, fb->height, &out->counters);
        out->model_ms = estimate.ns / 1.0e6;
        out->model_terms[0] = estimate.pixel_ns / 1.0e6;
        out->model_terms[1] = estimate.shade_ns / 1.0e6;
        out->model_terms[2] = estimate.dda_ns / 1.0e6;
        out->model_terms[3] = estimate.texture_ns / 1.0e6;
        out->model_terms[4] = estimate.entry_ns / 1.0e6;
        out->model_terms[5] = estimate.blend_ns / 1.0e6;
        out->model_missing = estimate.missing;
    }
}

/* ------------------------------------------------------------------------- */
/* Reporting                                                                 */
/* ------------------------------------------------------------------------- */

static void print_header(int with_model) {
    printf("scenario,config,preset,width,frames,blocks,draw_median_ms,"
           "draw_mean_ms,"
           "draw_p95_ms,draw_p99_ms,draw_worst_ms,stream_median_ms,"
           "avg_fps,min_fps,frames_over_budget,rays,lod0_cells,lod1_cells,"
           "world_lookups,lod_lookups,section_skips,lod_cache_hits,"
           "lod_cache_misses,lod1_hits,lod1_unknown,lod1_fog_steps,"
           "lod_bytes,lod_ready_chunks,world_ready_columns%s\n",
            with_model ? ",model_ms,model_pixel_ms,model_shade_ms,"
                          "model_traversal_ms,model_texture_ms,model_entry_ms,"
                          "model_blend_ms"
                        : "");
    fflush(stdout);
}

static void print_row(const Scenario *sc, const Config *cfg, int width,
                      int frames, int blocks, const Result *r,
                      int with_model) {
    const LodStats *s = &r->counters;
    printf("%s,%s,%s,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.1f,%.1f,%d,"
           "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu",
           sc->name, cfg->name, PRESETS[g_preset].name, width, frames, blocks,
           r->draw_median,
           r->draw_mean, r->draw_p95, r->draw_p99, r->draw_worst,
           r->stream_median, r->avg_fps, r->min_fps, r->frames_over_budget,
           (unsigned long long)s->rays, (unsigned long long)s->cells[0],
           (unsigned long long)s->cells[1],
           (unsigned long long)s->world_lookups,
           (unsigned long long)s->lod_lookups,
           (unsigned long long)s->section_skips,
           (unsigned long long)s->lod_cache_hits,
           (unsigned long long)s->lod_cache_misses,
           (unsigned long long)s->lod1_hit_pixels,
           (unsigned long long)s->lod1_unknown,
           (unsigned long long)s->lod1_fog_steps);
    printf(",%llu,%d,%d", r->lod_bytes, r->lod_ready_chunks,
           r->world_ready_columns);
    if (with_model)
        printf(",%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f", r->model_ms, r->model_terms[0],
               r->model_terms[1], r->model_terms[2], r->model_terms[3],
               r->model_terms[4], r->model_terms[5]);
    printf("\n");
    fflush(stdout);
}

static void print_summary(const Scenario *sc, const Config *cfg,
                          const Result *r) {
    fprintf(stderr,
            "%-10s %-15s med %6.3f  p95 %6.3f  p99 %6.3f  worst %7.3f  "
            "avg %5.1f FPS  min %5.1f FPS  over-budget %4d  cells %8llu+%8llu  "
            "lookups %8llu+%8llu  skips %7llu",
            sc->name, cfg->name, r->draw_median, r->draw_p95, r->draw_p99,
            r->draw_worst, r->avg_fps, r->min_fps, r->frames_over_budget,
            (unsigned long long)r->counters.cells[0],
            (unsigned long long)r->counters.cells[1],
            (unsigned long long)r->counters.world_lookups,
            (unsigned long long)r->counters.lod_lookups,
            (unsigned long long)r->counters.section_skips);
    if (r->model_ms > 0.0 || r->model_missing > 0) {
        fprintf(stderr, "  model %7.3f ms%s", r->model_ms,
                r->model_missing ? " (terms missing)" : "");
        /* The split, so the number can be acted on: "the frame is expensive"
           is not a place to optimise, "this term is 80% of it" is. */
        if (r->model_ms > 0.0)
            fprintf(stderr,
                    " [pixel %.1f shade %.1f traversal %.1f texture %.1f "
                    "entry %.1f blend %.1f]",
                    r->model_terms[0], r->model_terms[1], r->model_terms[2],
                    r->model_terms[3], r->model_terms[4], r->model_terms[5]);
    }
    fputc('\n', stderr);
}

/* ------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: automated_benchmark <atlas.ppm> [frames] [width] "
              "[blocks] [scenario|all] [--target=host|nano] [--profile=path] "
              "[--preset=short|normal|far] [--seed=N|profile]\n",
              stderr);
        return 2;
    }
    int frames = 300;
    int width = 240;
    int blocks = 4;
    const char *only = "all";
    int target_nano = 0;
    const char *profile_path = "nano_profile.txt";
    for (int i = 2; i < argc; ++i) {
        if (strncmp(argv[i], "--target=", 9) == 0) {
            target_nano = strcmp(argv[i] + 9, "nano") == 0;
        } else if (strncmp(argv[i], "--profile=", 10) == 0) {
            profile_path = argv[i] + 10;
        } else if (strncmp(argv[i], "--preset=", 9) == 0) {
            const char *value = argv[i] + 9;
            int found = -1;
            for (int p = 0; p < PRESET_COUNT; ++p)
                if (strcmp(value, PRESETS[p].name) == 0) found = p;
            if (found < 0 && value[0] >= '0' && value[0] <= '2' && value[1] == 0)
                found = value[0] - '0';
            if (found < 0) {
                fprintf(stderr, "unknown preset '%s' (short, normal or far)\n",
                        value);
                return 2;
            }
            g_preset = found;
        } else if (strncmp(argv[i], "--seed=", 7) == 0) {
            const char *value = argv[i] + 7;
            if (strcmp(value, "profile") == 0) {
                g_seed_from_profile = 1;
            } else {
                g_seed = (unsigned)strtoul(value, NULL, 0);
                g_seed_from_profile = 0;
            }
            if (g_seed == 0) g_seed = SEED;
        } else if (i == 2) frames = atoi(argv[i]);
        else if (i == 3) width = atoi(argv[i]);
        else if (i == 4) blocks = atoi(argv[i]);
        else if (i == 5) only = argv[i];
    }
    if (frames < 30) frames = 30;
    if (frames > MAX_SAMPLES) frames = MAX_SAMPLES;
    if (blocks < 1) blocks = 1;
    if (blocks > MAX_BLOCKS) blocks = MAX_BLOCKS;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    voxel_renderer_set_size(width, width);

    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;

    /* Loaded before game_init, because `--seed=profile` has to choose the world
       before the world exists. */
    NanoProfile profile;
    profile_defaults(&profile);
    if (target_nano) (void)profile_load(&profile, profile_path);
    if (g_seed_from_profile) {
        if (profile.loaded && profile.seed) {
            g_seed = profile.seed;
        } else {
            g_seed_from_profile = 0;
            fprintf(stderr,
                    "--seed=profile: the profile carries no seed to use, "
                    "keeping 0x%08x; the comparison below is then between two "
                    "different worlds.\n",
                    g_seed);
        }
    }

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, g_seed)) {
        free(fb.pixels);
        return 5;
    }
    game.day_phase = 0.35f;
    game.settings.render_dist = RENDER_DIST_FAR;
    game.main_menu = 0;
    game.world_ready = 1;

    if (target_nano) {
        if (!profile.loaded) {
            fprintf(stderr,
                    "--target=nano: no calibration profile at '%s'. The model "
                    "columns are left at 0 because there is no device cost to "
                    "apply — a model with no measurement behind it would say "
                    "nothing. Run PERFORMANCE CALIBRATION on the device first "
                    "(docs/NANO_PERFORMANCE_PROFILE.md).\n",
                    profile_path);
        } else {
            fprintf(stderr,
                    "--target=nano: device costs from '%s' (seed %u, measured "
                    "at %dx%d): pixel %.3f ns, shade %.3f ns, texture %.3f "
                    "ns, dda %.3f ns\n",
                    profile_path, profile.seed, profile.frame_width,
                    profile.frame_height, profile.pixel_ns, profile.shade_ns,
                    profile.texture_ns, profile.dda_ns);
            /* The device measured whole frames too. Printing them next to the
               model is what makes the model falsifiable: the reader can see
               how far the three unit terms land from the frame the device
               actually rendered. */
            if (profile.frame_lod0_ns > 0.0)
                fprintf(stderr,
                        "    device frame, distant level off: %.1f ms  "
                        "(render_dist %d, pose yaw %.2f pitch %.2f)\n",
                        profile.frame_lod0_ns / 1.0e6, profile.render_dist,
                        profile.pose_yaw, profile.pose_pitch);
            if (profile.frame_lod1_ns > 0.0)
                fprintf(stderr,
                        "    device frame, distant level on:  %.1f ms; the "
                        "model columns below are the same terms applied to this "
                        "host's work counters, and this run used preset %s\n",
                        profile.frame_lod1_ns / 1.0e6, PRESETS[g_preset].name);
            /* The preset is a name; these are the numbers. A harness that
               overrode the ray budget would leave the name matching and the
               configuration not. */
            if (profile.steps > 0 && profile.steps != PRESETS[g_preset].steps)
                fprintf(stderr,
                        "    NOTE: the device measured its frames at %d ray "
                        "steps and preset %s uses %d, so the two frame times "
                        "are not a like-for-like comparison.\n",
                        profile.steps, PRESETS[g_preset].name,
                        PRESETS[g_preset].steps);
            if (profile.fog > 0.0 &&
                !close_enough(profile.fog, (double)PRESETS[g_preset].fog))
                fprintf(stderr,
                        "    NOTE: the device measured its frames at fog %.1f "
                        "blocks and preset %s uses %.1f.\n",
                        profile.fog, PRESETS[g_preset].name,
                        (double)PRESETS[g_preset].fog);
            /* The defect this whole warning exists for: a stage's setup was
               timed as part of the stage, so the walk costs are the operation
               plus building its inputs. */
            if (profile.profile_version < 2)
                fprintf(stderr,
                        "    WARNING: this is a profile_version %d file. Its "
                        "stages were timed with their own setup inside the "
                        "clock, so dda_ns, cast_ns and section_skip_ns are "
                        "inflated by it and the model's per-cell term inherits "
                        "that. Do not use those three figures, or the model "
                        "column built from them, to choose between "
                        "optimisations. Re-run START -> CALIBRATE on a build "
                        "that keeps setup outside the timed region.\n",
                        profile.profile_version);
            if (profile.frame_width && profile.frame_width != width)
                fprintf(stderr,
                        "    NOTE: the profile measured at %d px and this run "
                        "renders at %d px; the per-pixel terms do not scale by "
                        "themselves.\n",
                        profile.frame_width, width);
            if (profile.render_dist != g_preset)
                fprintf(stderr,
                        "    NOTE: the device measured its frames at render_dist "
                        "%d and this run uses preset %s (%d). Comparing the two "
                        "frame times is only valid when they match.\n",
                        profile.render_dist, PRESETS[g_preset].name, g_preset);
            /* The device's frame stages rendered one particular world. The
               model's cell counts come from this run's world. If the seeds
               differ, the model is being scored against a picture it never
               saw, and the comparison says nothing either way. */
            if (profile.seed && profile.seed != g_seed)
                fprintf(stderr,
                        "    NOTE: the profile was measured on seed 0x%08x and "
                        "this run uses seed 0x%08x, so the device's frame "
                        "times and this run's work counters describe two "
                        "different worlds. Pass --seed=profile (or "
                        "--seed=%u), or run --model through "
                        "run-performance-suite.*, which does it for you, to "
                        "score the model against the frame the device "
                        "actually rendered.\n",
                        profile.seed, g_seed, profile.seed);
            else if (profile.seed)
                fprintf(stderr,
                        "    the device's frames and this run's work counters "
                        "are from the same world (seed 0x%08x), so the "
                        "device frames below are a valid reference for the "
                        "model column.\n",
                        g_seed);
            if (profile.cast_ns > 0.0)
                fprintf(stderr,
                        "    cross-check available: cast %.3f ns/ray, world "
                        "lookup %.3f ns, lod probe %.3f ns, section skip %.3f "
                        "ns\n",
                        profile.cast_ns, profile.world_lookup_ns,
                        profile.lod_probe_ns, profile.section_skip_ns);
        }
    }

    fprintf(stderr,
            "Minenano automated performance suite — %d scenario(s) x %d "
            "config(s), %d frames x %d blocks each, %dx%d, preset %s, "
            "day_phase 0.35, seed 0x%08x\n",
            SCENARIO_COUNT, CONFIG_COUNT, frames, blocks, fb.width, fb.height,
            PRESETS[g_preset].name, (unsigned)g_seed);
    fputs("DESKTOP BENCHMARK unless --target=nano, which is a MODEL.\n\n",
          stderr);

    print_header(target_nano);
    int measured = 0;
    for (int si = 0; si < SCENARIO_COUNT; ++si) {
        const Scenario *sc = &SCENARIOS[si];
        if (strcmp(only, "all") != 0 && strcmp(only, sc->name) != 0) continue;
        for (int ci = 0; ci < CONFIG_COUNT; ++ci) {
            Result r;
            measure(&game, &fb, sc, &CONFIGS[ci], frames, blocks,
                    target_nano ? &profile : NULL, &r);
            if (r.draw_median <= 0.0) {
                fprintf(stderr, "%-10s %-15s SKIPPED (no suitable terrain)\n",
                        sc->name, CONFIGS[ci].name);
                continue;
            }
            print_row(sc, &CONFIGS[ci], fb.width, frames, blocks, &r,
                      target_nano);
            print_summary(sc, &CONFIGS[ci], &r);
            ++measured;
        }
    }
    fprintf(stderr, "\n%d measurement(s) written to stdout as CSV.\n", measured);

    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    return measured > 0 ? 0 : 6;
}
