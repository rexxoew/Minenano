/* Minenano full-frame profile — OBSERVABILITY ONLY.
 *
 * The renderer has its own suite (tests/automated_benchmark.c) and its own
 * calibrated model (docs/NANO_PERFORMANCE_PROFILE.md). Neither of them has
 * ever looked at the rest of the frame. main.c runs, per rendered frame, up to
 * MAX_SUBSTEPS simulation steps, and each of those steps also runs one
 * streaming unit (game.c:1012-1013 puts game_step_lod and world_stream_step
 * inside game_load_progress). docs/FPS_OPPORTUNITIES.md §G says outright that
 * none of that appears in the 67.04 / 95.65 ms the profile reports — so the
 * "traversal is 69-89% of the frame" claim has never been tested against the
 * frame the player actually waits for.
 *
 * This harness times the loop main.c runs, split into the four terms that can
 * be timed without touching the game:
 *
 *   input    the frame's authored input. The harness has no devices, so this
 *            term is the scenario's own step (a teleport, a load) plus the
 *            empty event consume. main.c's SAVE/LOAD handlers live here too.
 *   sim      game_update, summed over the substeps this frame ran.
 *   stream   game_load_progress, summed over the same substeps. It carries
 *            BOTH streams: game_step_lod (LOD1/LOD2) and world_stream_step.
 *   render   voxel_renderer_draw.
 *   other    the residual: game_perf_sample, the loop's bookkeeping, and the
 *            cost of taking the measurements themselves.
 *
 * Rules, in order of importance:
 *
 *  1. Observability only. Nothing here changes a policy: no occupancy skip, no
 *     column-top jump, no sky optimisation, no LOD2, no render-size change, no
 *     streaming change, no substep change. The only switches the harness flips
 *     are the two the benchmark already A/B's — the distant level and the
 *     render-distance preset — and both are set exactly as apply_config() in
 *     tests/automated_benchmark.c sets them.
 *  2. The frame loop is a transcription of main.c:280-345, not a redesign.
 *     Same FIXED_STEP, same MAX_SUBSTEPS, same accumulator policy (drop the
 *     remainder once the cap is hit), same ordering of game_update and
 *     game_load_progress inside the substep, same game_perf_sample call.
 *  3. The frame's wall time is MODELLED, not slept for: dt_N =
 *     max(work_{N-1}, frame_budget), which is what main.c's
 *     dt = now - previous observes when the poll either sleeps out the budget
 *     or is woken by the work itself. Sleeping here would burn the same wall
 *     time with a 15.6 ms Windows timer, and would buy a different substep
 *     count for the same reason. See docs/FULL_FRAME_PROFILE.md §"Method".
 *  4. Host numbers are host numbers. The calibrated model is NOT applied to
 *     the simulation and streaming terms, because the device profile has no
 *     stage for either (docs/nano_profile-*.txt: int_math, float_math, memcpy,
 *     mem_scan, pixel, shade, texture, world_lookup, lod_probe, dda, cast,
 *     section_skip — nothing that prices a substep). Projecting them would be
 *     an invention, not a measurement.
 *  5. Deterministic poses: every scenario starts from the same shared camera
 *     scene (preview_scenes.c "flat") and the same seed, so a row can be
 *     reproduced by running the same command.
 *
 * Usage:
 *   frame_profile <atlas.ppm> [frames] [--scenario=name|all]
 *                 [--config=lod_off|lod_on|both] [--preset=short|normal|far|all]
 *                 [--seed=N] [--fps=30|60|uncapped] [--raw=path.csv]
 *
 * Output: an aggregate CSV on stdout (one row per scenario x config x preset),
 * a human summary on stderr, and optional per-frame rows in --raw.
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define MAX_FRAMES 4096

/* main.c:25-26. Duplicated rather than exported: the harness must measure the
   shipping loop, and a shared header would let the two drift apart silently. */
#define FIXED_STEP (1.0f / 60.0f)
#define MAX_SUBSTEPS 5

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

static double ms_since(uint64_t start, uint64_t end) {
    return end > start ? (double)(end - start) / 1.0e6 : 0.0;
}

/* ------------------------------------------------------------------------- */
/* Tables the harness must pin                                                */
/* ------------------------------------------------------------------------- */

/* Render-distance presets, mirroring voxel_renderer.c's render_dist_presets
   (the same duplication and the same reason as automated_benchmark.c: the
   harness must measure the shipping presets without being able to change
   them, and apply_render_dist() would rewrite the budget from the setting on
   every frame if the harness drove it instead). */
typedef struct {
    const char *name;
    int steps;
    float fog;
    float lod;
    int skip;
    uint8_t render_dist;
} Preset;

static const Preset PRESETS[] = {
    {"short",  22, 12.0f, 12.0f, 0, RENDER_DIST_SHORT},
    {"normal", 30, 15.0f, 15.0f, 0, RENDER_DIST_NORMAL},
    {"far",   240, 96.0f, 96.0f, 1, RENDER_DIST_FAR},
};
#define PRESET_COUNT ((int)(sizeof(PRESETS) / sizeof(PRESETS[0])))

typedef struct {
    const char *name;
    int lod;
    int detail_skip;
    int distant_skip;
} Config;

static const Config CONFIGS[] = {
    {"lod_off", 0, 1, 1},
    {"lod_on",  1, 1, 1},
};
#define CONFIG_COUNT ((int)(sizeof(CONFIGS) / sizeof(CONFIGS[0])))

/* ------------------------------------------------------------------------- */
/* Scenario plumbing                                                          */
/* ------------------------------------------------------------------------- */

/* Ground height from the generator oracle, exactly as automated_benchmark.c's
   surface_eye(): a pose must not depend on which columns happen to be
   resident, or the same scenario would frame a different camera after another
   scenario moved the window. */
static float surface_eye(const Game *game, float x, float z) {
    const int h = worldgen_surface_height(game->seed, MINENANO_WORLDGEN_VERSION,
                                          minenano_floorf(x),
                                          minenano_floorf(z));
    return (float)(h < 0 ? WORLD_SEA_LEVEL : h) + 1.05f + PLAYER_EYE_HEIGHT;
}

static void center_request(Game *game) {
    const int bx = minenano_floorf(game->x);
    const int bz = minenano_floorf(game->z);
    world_request_window(game->world, bx >> 4, bz >> 4);
    if (game->lod) lod_request_window(game->lod, bx, bz);
}

/* Both windows to completion, so a frame never measures generation that the
   scenario did not ask for. Same drain as automated_benchmark.c. */
static void drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
}

/* Every scenario starts from the same camera and the same resident window.
   preview_scenes.c's "flat" is the ground a player stands on, level camera,
   inside the spawn window (so it places but does not drain — the drain is
   this function's job). */
static void setup_flat(Game *game) {
    game->day_phase = 0.35f;      /* daytime, so the scene does not drift */
    game->main_menu = 0;
    if (!preview_setup_scene(game, "flat"))
        fputs("warning: scene 'flat' unavailable, keeping the spawn camera\n",
              stderr);
    center_request(game);
    drain(game);
}

static void pin_to_ground(Game *game) {
    game->y = surface_eye(game, game->x, game->z);
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
}

/* --- scenario hooks ----------------------------------------------------- */

static void step_none(Game *game, int frame) {
    (void)game;
    (void)frame;
}

static uint32_t held_idle(Game *game, int frame) {
    (void)game;
    (void)frame;
    return 0;
}

static uint32_t held_walk(Game *game, int frame) {
    (void)game;
    (void)frame;
    return INPUT_FORWARD;
}

static uint32_t held_sprint(Game *game, int frame) {
    (void)game;
    (void)frame;
    return INPUT_FORWARD | INPUT_SPRINT;
}

/* `recenter`: one teleport 160 blocks away (the resident window is 80 blocks
   across) on frame 0, then stand still. This is the scenario that drives the
   streaming policy at full rate without changing it: world_ready stays 1, so
   physics keeps running against cells that are still arriving — the state a
   player reaches by walking off the edge of the window, at a speed no player
   can walk. The pose is re-pinned every frame so a column that has not landed
   yet cannot push the camera up one block per frame and drift the scenario. */
static void setup_recenter(Game *game) {
    setup_flat(game);
}
static void step_recenter(Game *game, int frame) {
    if (frame != 0) return;
    game->x += 160.0f;
    if (game->x > (float)(WORLD_WIDTH - 32)) game->x -= 320.0f;
    pin_to_ground(game);
}

/* `postload`: save, then load on frame 0. game_load re-keys the world (every
   resident column is discarded, save.c:608) and requests the window without
   draining it — which is exactly the progressive loading path main.c takes.
   world_ready is 0 until the window is resident, so game_update returns at
   game.c:2629 and the frame is streaming plus render and nothing else. */
static void setup_postload(Game *game) {
    setup_flat(game);
    if (!game_save(game))
        fputs("warning: game_save failed; the load will fall back to a cold "
              "window\n", stderr);
}
static void step_postload(Game *game, int frame) {
    if (frame != 0) return;
    if (!game_load(game))
        fputs("warning: game_load failed\n", stderr);
}

typedef struct {
    const char *name;
    const char *what;
    int warmup;    /* frames run and discarded before recording */
    void (*setup)(Game *);
    void (*step)(Game *, int frame);
    uint32_t (*held)(Game *, int frame);
} Scenario;

static const Scenario SCENARIOS[] = {
    {"nostream", "standing still, both windows drained", 30,
     setup_flat, step_none, held_idle},
    {"recenter", "one 160-block teleport, then standing still", 0,
     setup_recenter, step_recenter, held_idle},
    {"postload", "save + load, then the frames of the reload", 0,
     setup_postload, step_postload, held_idle},
    {"walk", "walking (3.2 blocks/s), window follows", 30,
     setup_flat, step_none, held_walk},
    {"sprint", "sprinting (5.2 blocks/s), window follows", 30,
     setup_flat, step_none, held_sprint},
};
#define SCENARIO_COUNT ((int)(sizeof(SCENARIOS) / sizeof(SCENARIOS[0])))

/* ------------------------------------------------------------------------- */
/* One frame                                                                  */
/* ------------------------------------------------------------------------- */

typedef struct {
    double work;       /* busy time: input..render, modelled dt excluded */
    double input;
    double sim;
    double stream;
    double render;
    double other;      /* work - (input + sim + stream + render) */
    double frame;      /* modelled wall frame = max(prev work, budget) */
    int substeps;
    int stream_calls;
    int ready;         /* world_ready at the end of the frame */
} Frame;

enum {
    M_WORK, M_INPUT, M_SIM, M_STREAM, M_RENDER, M_OTHER, M_FRAME,
    M_SUBSTEPS, M_CALLS, M_READY, M_METRICS
};
static const char *const METRIC[M_METRICS] = {
    "work", "input", "sim", "stream", "render", "other", "frame",
    "substeps", "stream_calls", "ready"
};

/* The frame body, transcribed from main.c:280-345. Returns the terms. */
static Frame run_frame(Game *game, Fbdev *fb, const Scenario *sc, int frame,
                       double budget, double prev_work, double *accumulator) {
    Frame f;
    memset(&f, 0, sizeof(f));

    /* main.c:284-293: dt is the wall time since the previous frame's input
       point, which is the budget when the loop slept and the work when it did
       not. Modelled, never slept for (rule 3 in the file header). */
    double dt = prev_work > budget ? prev_work : budget;
    if (dt > 0.25) dt = 0.25;               /* main.c:300 */
    if (dt < 0.0) dt = 0.0;
    f.frame = dt * 1.0e3;

    const uint64_t t0 = now_ns();

    /* input: the authored step (teleport/load) plus the empty event consume.
       In main.c this window also holds the SAVE and INPUT_LOAD handlers. */
    const uint64_t i0 = now_ns();
    sc->step(game, frame);
    const uint32_t held = sc->held(game, frame);
    const uint64_t i1 = now_ns();
    f.input = ms_since(i0, i1);

    /* Fixed-step simulation, main.c:310-332. */
    uint32_t edge = 0;
    *accumulator += dt;
    int substeps = 0;
    while (*accumulator >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
        uint64_t a = now_ns();
        game_update(game, held, edge, FIXED_STEP);
        uint64_t b = now_ns();
        f.sim += ms_since(a, b);
        edge = 0;
        *accumulator -= FIXED_STEP;
        ++substeps;

        a = now_ns();
        const WorldStepResult r = game_load_progress(game);
        b = now_ns();
        f.stream += ms_since(a, b);
        ++f.stream_calls;
        (void)r;                    /* main.c reports WORLD_STEP_ERROR */
        if (game->exit_requested) break;
    }
    if (substeps == 0 && !game->exit_requested) {
        const float step = (float)*accumulator;
        *accumulator = 0.0;
        uint64_t a = now_ns();
        game_update(game, held, edge, step);
        uint64_t b = now_ns();
        f.sim += ms_since(a, b);

        a = now_ns();
        const WorldStepResult r = game_load_progress(game);
        b = now_ns();
        f.stream += ms_since(a, b);
        ++f.stream_calls;
        (void)r;
    } else if (substeps >= MAX_SUBSTEPS) {
        *accumulator = 0.0;
    }
    f.substeps = substeps;

    /* main.c:336. Untimed inside `other` by construction: it is bookkeeping. */
    game_perf_sample(game, (float)dt, substeps >= MAX_SUBSTEPS);

    const uint64_t r0 = now_ns();
    voxel_renderer_draw(fb, game);
    const uint64_t r1 = now_ns();
    f.render = ms_since(r0, r1);

    const uint64_t t1 = now_ns();
    f.work = ms_since(t0, t1);
    f.other = f.work - (f.input + f.sim + f.stream + f.render);
    if (f.other < 0.0) f.other = 0.0;   /* timer quantisation */
    f.ready = game->world_ready;
    return f;
}

/* ------------------------------------------------------------------------- */
/* Statistics                                                                 */
/* ------------------------------------------------------------------------- */

typedef struct {
    double mean, median, p95, p99, max;
} Stat;

static int cmp_double(const void *a, const void *b) {
    const double l = *(const double *)a, r = *(const double *)b;
    return l < r ? -1 : l > r ? 1 : 0;
}

/* Sorts a copy, so the caller's order (frame order) survives for the raw CSV. */
static Stat stat_of(const double *values, int count, double *scratch) {
    Stat s;
    memset(&s, 0, sizeof(s));
    if (count <= 0) return s;
    for (int i = 0; i < count; ++i) scratch[i] = values[i];
    qsort(scratch, (size_t)count, sizeof(double), cmp_double);
    double total = 0.0;
    for (int i = 0; i < count; ++i) total += scratch[i];
    s.mean = total / (double)count;
    s.median = scratch[count / 2];
    s.p95 = scratch[(int)((double)(count - 1) * 0.95)];
    s.p99 = scratch[(int)((double)(count - 1) * 0.99)];
    s.max = scratch[count - 1];
    return s;
}

/* ------------------------------------------------------------------------- */
/* Reporting                                                                  */
/* ------------------------------------------------------------------------- */

static void print_aggregate_header(void) {
    printf("scenario,config,preset,width,frames,");
    for (int m = 0; m < M_METRICS; ++m)
        printf("%s_mean,%s_median,%s_p95,%s_p99,%s_max,",
               METRIC[m], METRIC[m], METRIC[m], METRIC[m], METRIC[m]);
    printf("share_render_pct,share_sim_pct,share_stream_pct,share_other_pct,"
           "share_input_pct,loading_frames,ready_frames,"
           "rays,lod0_cells,lod1_cells,lod0_air,lod0_solid,world_lookups,"
           "section_skips,lod_bytes,world_ready_columns\n");
    fflush(stdout);
}

static void print_aggregate(const Scenario *sc, const Config *cfg,
                            const Preset *preset, int width, int frames,
                            const double values[M_METRICS][MAX_FRAMES],
                            const LodStats *s, unsigned long long lod_bytes,
                            int world_ready_columns) {
    double scratch[MAX_FRAMES];
    Stat st[M_METRICS];
    for (int m = 0; m < M_METRICS; ++m)
        st[m] = stat_of(values[m], frames, scratch);

    printf("%s,%s,%s,%d,%d,", sc->name, cfg->name, preset->name, width, frames);
    for (int m = 0; m < M_METRICS; ++m)
        printf("%.4f,%.4f,%.4f,%.4f,%.4f,",
               st[m].mean, st[m].median, st[m].p95, st[m].p99, st[m].max);

    /* Share of the busy frame, as a ratio of means: the number that answers
       "what fraction of the frame is this term", immune to a single outlier
       frame dragging a per-frame average. */
    const double work = st[M_WORK].mean > 0.0 ? st[M_WORK].mean : 1.0;
    int loading = 0, ready = 0;
    for (int i = 0; i < frames; ++i) {
        if (values[M_READY][i] >= 0.5) ++ready;
        else ++loading;
    }
    printf("%.2f,%.2f,%.2f,%.2f,%.2f,",
           100.0 * st[M_RENDER].mean / work, 100.0 * st[M_SIM].mean / work,
           100.0 * st[M_STREAM].mean / work, 100.0 * st[M_OTHER].mean / work,
           100.0 * st[M_INPUT].mean / work);
    printf("%d,%d,", loading, ready);
    printf("%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%d\n",
           (unsigned long long)s->rays, (unsigned long long)s->cells[0],
           (unsigned long long)s->cells[1], (unsigned long long)s->lod0_cells_air,
           (unsigned long long)s->lod0_cells_solid,
           (unsigned long long)s->world_lookups,
           (unsigned long long)s->section_skips, lod_bytes,
           world_ready_columns);
    fflush(stdout);

    fprintf(stderr,
            "%-9s %-8s %-7s  work %7.3f | render %7.3f (%5.1f%%) "
            "sim %6.3f (%4.1f%%) stream %7.3f (%5.1f%%) other %6.3f (%4.1f%%) "
            "| frame %6.1f ms, %d substeps, %d stream calls\n",
            sc->name, cfg->name, preset->name, st[M_WORK].mean,
            st[M_RENDER].mean, 100.0 * st[M_RENDER].mean / work,
            st[M_SIM].mean, 100.0 * st[M_SIM].mean / work,
            st[M_STREAM].mean, 100.0 * st[M_STREAM].mean / work,
            st[M_OTHER].mean, 100.0 * st[M_OTHER].mean / work,
            st[M_FRAME].mean, (int)(st[M_SUBSTEPS].mean + 0.5),
            (int)(st[M_CALLS].mean + 0.5));
}

/* ------------------------------------------------------------------------- */
/* main                                                                       */
/* ------------------------------------------------------------------------- */

static void apply(const Config *cfg, const Preset *preset) {
    voxel_renderer_set_ray_budget(preset->steps, preset->fog, preset->lod);
    voxel_renderer_set_lod_enabled(cfg->lod);
    voxel_renderer_set_section_skip(cfg->detail_skip ? preset->skip : 0);
    voxel_renderer_set_lod1_section_skip(cfg->distant_skip);
    voxel_renderer_set_size(240, 240);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: frame_profile <atlas.ppm> [frames] "
              "[--scenario=name|all] [--config=lod_off|lod_on|both] "
              "[--preset=short|normal|far|all] [--seed=N] "
              "[--fps=30|60|uncapped] [--raw=path.csv]\n", stderr);
        return 2;
    }
    int frames = 300;
    const char *only_scenario = "all";
    const char *only_config = "both";
    const char *only_preset = "all";
    const char *raw_path = NULL;
    unsigned seed = SEED;
    uint8_t fps_mode = FPS_30;

    for (int i = 2; i < argc; ++i) {
        if (strncmp(argv[i], "--scenario=", 11) == 0)
            only_scenario = argv[i] + 11;
        else if (strncmp(argv[i], "--config=", 9) == 0)
            only_config = argv[i] + 9;
        else if (strncmp(argv[i], "--preset=", 9) == 0)
            only_preset = argv[i] + 9;
        else if (strncmp(argv[i], "--raw=", 6) == 0)
            raw_path = argv[i] + 6;
        else if (strncmp(argv[i], "--seed=", 7) == 0)
            seed = (unsigned)strtoul(argv[i] + 7, NULL, 0);
        else if (strncmp(argv[i], "--fps=", 6) == 0) {
            const char *v = argv[i] + 6;
            fps_mode = strcmp(v, "60") == 0   ? FPS_60
                     : strcmp(v, "uncapped") == 0 ? FPS_UNCAPPED
                                                  : FPS_30;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "unknown option '%s'\n", argv[i]);
            return 2;
        } else if (i == 2) {
            frames = atoi(argv[i]);
        }
    }
    if (frames < 30) frames = 30;
    if (frames > MAX_FRAMES) frames = MAX_FRAMES;

    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    voxel_renderer_set_size(240, 240);

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, seed)) {
        fputs("game_init failed\n", stderr);
        free(fb.pixels);
        return 5;
    }
    game.main_menu = 0;
    game.world_ready = 1;

    FILE *raw = NULL;
    if (raw_path) {
        raw = fopen(raw_path, "w");
        if (!raw)
            fprintf(stderr, "could not open %s for writing\n", raw_path);
        else
            fprintf(raw, "scenario,config,preset,frame,work_ms,input_ms,"
                         "sim_ms,stream_ms,render_ms,other_ms,frame_ms,"
                         "substeps,stream_calls,ready\n");
    }

    const double budget = (double)game_frame_seconds(fps_mode);
    fprintf(stderr,
            "frame_profile: seed 0x%08x, %d frames per row, 240x240, "
            "fps mode %s (budget %.1f ms), %d scenarios x %d configs x "
            "%d presets\n",
            seed, frames, fps_mode == FPS_60 ? "60" :
                          fps_mode == FPS_UNCAPPED ? "uncapped" : "30",
            budget * 1.0e3, SCENARIO_COUNT, CONFIG_COUNT, PRESET_COUNT);

    print_aggregate_header();

    for (int pi = 0; pi < PRESET_COUNT; ++pi) {
        if (strcmp(only_preset, "all") != 0 &&
            strcmp(only_preset, PRESETS[pi].name) != 0)
            continue;
        for (int ci = 0; ci < CONFIG_COUNT; ++ci) {
            if (strcmp(only_config, "both") != 0 &&
                strcmp(only_config, CONFIGS[ci].name) != 0)
                continue;
            for (int si = 0; si < SCENARIO_COUNT; ++si) {
                const Scenario *sc = &SCENARIOS[si];
                if (strcmp(only_scenario, "all") != 0 &&
                    strcmp(only_scenario, sc->name) != 0)
                    continue;

                apply(&CONFIGS[ci], &PRESETS[pi]);
                sc->setup(&game);

                /* Warm-up: same frame path, not recorded, so a scenario that
                   wants a resident window gets one without being charged for
                   it — and a scenario that wants the loading frames (warmup 0)
                   keeps them. */
                double accumulator = 0.0;
                /* dt for frame 0: the budget, or one fixed step when the
                   budget is uncapped and there is no previous frame. */
                double prev_work = budget > 0.0 ? budget : (double)FIXED_STEP;
                for (int i = 0; i < sc->warmup; ++i) {
                    const Frame w = run_frame(&game, &fb, sc, -1 - i, budget,
                                              prev_work, &accumulator);
                    prev_work = w.work * 1.0e-3;   /* ms -> s */
                }

                static double values[M_METRICS][MAX_FRAMES];
                for (int i = 0; i < frames; ++i) {
                    const Frame f =
                        run_frame(&game, &fb, sc, i, budget, prev_work,
                                  &accumulator);
                    prev_work = f.work * 1.0e-3;   /* ms -> s */
                    values[M_WORK][i] = f.work;
                    values[M_INPUT][i] = f.input;
                    values[M_SIM][i] = f.sim;
                    values[M_STREAM][i] = f.stream;
                    values[M_RENDER][i] = f.render;
                    values[M_OTHER][i] = f.other;
                    values[M_FRAME][i] = f.frame;
                    values[M_SUBSTEPS][i] = (double)f.substeps;
                    values[M_CALLS][i] = (double)f.stream_calls;
                    values[M_READY][i] = (double)f.ready;
                    if (raw)
                        fprintf(raw,
                                "%s,%s,%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,"
                                "%.3f,%d,%d,%d\n",
                                sc->name, CONFIGS[ci].name, PRESETS[pi].name,
                                i, f.work, f.input, f.sim, f.stream, f.render,
                                f.other, f.frame, f.substeps, f.stream_calls,
                                f.ready);
                }
                if (raw) fflush(raw);

                /* Counting pass on the last frame's state: the cell counters
                   describe this row's world, and taking them inside the timed
                   frames would put the cost of the counters in the frame. */
                voxel_renderer_reset_lod_stats();
                voxel_renderer_set_lod_stats(1);
                voxel_renderer_draw(&fb, &game);
                voxel_renderer_set_lod_stats(0);
                LodStats stats;
                memset(&stats, 0, sizeof(stats));
                voxel_renderer_get_lod_stats(&stats);

                print_aggregate(sc, &CONFIGS[ci], &PRESETS[pi], fb.width,
                                frames, values, &stats,
                                (unsigned long long)lod_bytes(game.lod),
                                world_ready_count(game.world));
            }
        }
    }

    if (raw) fclose(raw);
    game_free(&game);
    game_close_storage();
    free(fb.pixels);
    return 0;
}
