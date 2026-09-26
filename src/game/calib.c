/* Minenano runtime self-calibration — see calib.h for the contract.
 *
 * Design rules, in order:
 *
 *  0. **A stage's setup runs outside the timed region.** The clock in this
 *     file wraps the measured work and nothing else: `calib_run_chunk` calls
 *     `voxel_renderer_calibrate_prepare` (or the buffer fill) first, then reads
 *     the clock, then runs the work. This is rule zero because breaking it is
 *     invisible — the stage still reports a number, and the number is wrong. It
 *     is what the first real device profile exposed: 569 ns for one jump.
 *
 *  1. **A fixed wall-clock budget per stage, not a fixed loop count.** The
 *     device's speed is the unknown being measured, so a workload sized on the
 *     host would be instant there and take a minute on the Cortex-A7. Each
 *     stage runs chunks until it has spent CALIB_STAGE_TARGET_NS, then reports
 *     ns/unit. The total run is then predictable (about twelve budgeted
 *     stages) regardless of how fast the hardware turns out to be.
 *  2. **Sliced, never blocking.** `calib_service` spends at most one frame
 *     budget per call and returns, so the panel keeps redrawing and the player
 *     can abort. That is also why the renderer stages are chunked rather than
 *     run to completion.
 *  3. **Unavailable, never zero.** A stage that cannot run (no world, no
 *     atlas, no LOD cache) is marked and left out of the profile. A zero would
 *     turn into a free primitive in the calibrated model, which is exactly the
 *     kind of quiet lie this module exists to avoid.
 *  4. **Absolute device numbers.** The profile holds nanoseconds per unit of
 *     work on the device. It holds no host number at all, so it cannot be
 *     mistaken for a comparison or a simulation.
 *
 * Nothing here is linked into a test that only needs game logic: the state
 * machine is driven by main.c, and game.c only sets `game->calibrating`. */

#include "calib.h"

#include "game.h"
#include "voxel_renderer.h"

#include <stdio.h>
#include <string.h>

_Static_assert(CALIB_RENDERER_STAGES == VOXEL_CALIB_RENDERER_COUNT,
               "the calibration stage list must mirror the renderer's");

/* Work per chunk for the pure stages. Small enough that one chunk is a
   fraction of a frame even on the slowest target, since the caller only gets
   to check the clock between chunks. */
#define CALIB_CHUNK_INT 2048u
#define CALIB_CHUNK_BYTES 16384u
#define CALIB_COPY_BYTES 65536u

/* ------------------------------------------------------------------------- */
/* Clock                                                                     */
/* ------------------------------------------------------------------------- */

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
uint64_t minenano_now_ns(void) {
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
uint64_t minenano_now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull + (uint64_t)value.tv_nsec;
}
#endif

/* ------------------------------------------------------------------------- */
/* Stage names                                                               */
/* ------------------------------------------------------------------------- */

static const char *const pure_names[CALIB_PURE_COUNT] = {
    "INT MATH", "FLOAT MATH", "MEMCPY", "MEM SCAN"
};
static const char *const pure_units[CALIB_PURE_COUNT] = {
    "ITER", "ITER", "BYTE", "BYTE"
};
static const char *const pure_keys[CALIB_PURE_COUNT] = {
    "int_math_ns", "float_math_ns", "memcpy_ns", "mem_scan_ns"
};

static int stage_is_renderer(int stage) { return stage >= CALIB_PURE_COUNT; }

const char *calib_stage_name(int stage) {
    if (stage < 0 || stage >= CALIB_STAGE_COUNT) return "?";
    if (stage < CALIB_PURE_COUNT) return pure_names[stage];
    return voxel_renderer_calibrate_name(stage - CALIB_PURE_COUNT);
}

const char *calib_unit_name(int stage) {
    if (stage < 0 || stage >= CALIB_STAGE_COUNT) return "";
    if (stage < CALIB_PURE_COUNT) return pure_units[stage];
    return voxel_renderer_calibrate_unit(stage - CALIB_PURE_COUNT);
}

const char *calib_stage_key(int stage) {
    if (stage < 0 || stage >= CALIB_STAGE_COUNT) return "unknown_ns";
    if (stage < CALIB_PURE_COUNT) return pure_keys[stage];
    return voxel_renderer_calibrate_key(stage - CALIB_PURE_COUNT);
}

/* ------------------------------------------------------------------------- */
/* Pure stages                                                               */
/* ------------------------------------------------------------------------- */

/* Every pure stage ends by writing to this sink. Without it the compiler is
   entitled to delete the whole loop, which is the classic way a microbenchmark
   reports an impossible number. `volatile` is what makes the write observable;
   nothing reads it. */
static volatile uint32_t calib_sink;

static uint32_t calib_int_work(uint32_t seed, uint32_t count) {
    uint32_t a = seed | 1u;
    uint32_t b = seed ^ 0x9e3779b9u;
    for (uint32_t i = 0; i < count; ++i) {
        a = a * 1664525u + 1013904223u;
        b ^= a >> 7;
        b = (b << 3) | (b >> 29);
        a = (a + b) ^ (a >> 11);
    }
    return a ^ b;
}

/* The shape of a DDA step: a dependent multiply/add chain, a reciprocal and
   two compares that stay unpredictable. A plain throughput loop would measure
   the FPU's best case, which no raycast ever reaches. */
static float calib_float_work(uint32_t seed, uint32_t count) {
    float f = (float)(seed & 0xffffu) * 0.001533f + 1.0f;
    float g = 1.0f / f;
    for (uint32_t i = 0; i < count; ++i) {
        f = f * 1.0009765f + g;
        g = g * 0.9990234f - 1.0f;
        if (f > 4096.0f) f = 1.0f;
        if (g < 0.5f) g = 1.0f;
    }
    return f + g;
}

static uint8_t calib_buffer_a[CALIB_COPY_BYTES];
static uint8_t calib_buffer_b[CALIB_COPY_BYTES];
static int calib_buffers_ready = 0;

static void calib_fill_buffers(void) {
    if (calib_buffers_ready) return;
    uint32_t state = 0x1234567u;
    for (size_t i = 0; i < sizeof(calib_buffer_a); ++i) {
        state = calib_mix32(state);
        calib_buffer_a[i] = (uint8_t)state;
        calib_buffer_b[i] = 0;
    }
    calib_buffers_ready = 1;
}

/* Returns the number of units (bytes) moved. Touching the last byte keeps the
   copy from being reduced to nothing. */
static uint32_t calib_memcpy_work(uint32_t bytes) {
    calib_fill_buffers();
    const uint32_t size = bytes < CALIB_COPY_BYTES ? bytes : CALIB_COPY_BYTES;
    memcpy(calib_buffer_b, calib_buffer_a, size);
    calib_sink = calib_buffer_b[size - 1];
    return size;
}

static uint32_t calib_scan_work(uint32_t bytes) {
    calib_fill_buffers();
    const uint32_t size = bytes < CALIB_COPY_BYTES ? bytes : CALIB_COPY_BYTES;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < size; ++i) sum += calib_buffer_a[i];
    calib_sink = sum;
    return size;
}

/* ------------------------------------------------------------------------- */
/* State machine                                                             */
/* ------------------------------------------------------------------------- */

double calib_ns_per_unit(const Calib *calib, int stage) {
    if (!calib || stage < 0 || stage >= CALIB_STAGE_COUNT) return 0.0;
    if (!calib->stages[stage].done || calib->stages[stage].unavailable)
        return 0.0;
    return calib->ns_per_unit[stage];
}

float calib_progress(const Calib *calib) {
    if (!calib) return 0.0f;
    if (calib->finished) return 1.0f;
    float whole = (float)calib->stage;
    if (calib->stage < CALIB_STAGE_COUNT) {
        const CalibStage *s = &calib->stages[calib->stage];
        const double target = calib->stage_target_ns
                                  ? (double)calib->stage_target_ns : 1.0;
        float share = (float)((double)s->ns / target);
        if (share > 1.0f) share = 1.0f;
        whole += share;
    }
    return whole / (float)CALIB_STAGE_COUNT;
}

double calib_elapsed_seconds(const Calib *calib) {
    if (!calib) return 0.0;
    uint64_t total = 0;
    for (int i = 0; i < CALIB_STAGE_COUNT; ++i) total += calib->stages[i].ns;
    return (double)total / 1.0e9;
}

void calib_begin(Calib *calib, uint32_t seed) {
    if (!calib) return;
    memset(calib, 0, sizeof(*calib));
    calib->active = 1;
    /* A zero seed would make `seed | 1` the only entropy in the integer chain
       and leave the index walks degenerate. */
    calib->seed = seed ? seed : 0x51ed2701u;
    /* Names and units are copied into the struct here so the panel can be
       drawn without linking this module into the renderer. */
    for (int stage = 0; stage < CALIB_STAGE_COUNT; ++stage) {
        calib->stages[stage].name = calib_stage_name(stage);
        calib->stages[stage].unit = calib_unit_name(stage);
    }
    calib->profile_path = calib_profile_path();
    calib->elapsed_seconds = 0.0;
    calib->progress = 0.0f;
    calib->stage_target_ns = CALIB_STAGE_TARGET_NS_DEFAULT;
}

void calib_set_stage_target(Calib *calib, uint64_t ns) {
    if (calib) calib->stage_target_ns = ns ? ns : 1ull;
}

/* Runs one chunk of the stage in progress. Returns 0 when the stage could not
   run at all, which marks it unavailable. */
static int calib_run_chunk(Calib *calib, struct Game *game, struct Fbdev *fb,
                           uint64_t *units, uint64_t *ns) {
    const int stage = calib->stage;
    *units = 0;
    *ns = 0;
    if (stage_is_renderer(stage)) {
        /* Setup runs BEFORE the clock starts, and it is this function — not the
           renderer — that has to honour that, because the timer is here.
           Whatever a stage does that is not the operation being measured must
           be outside these two reads, or `ns/unit` is the cost of the stage
           plus its preparation. The first real device profile was recorded
           without that split and reported 569 ns for one empty-section jump.
           `voxel_renderer_calibrate` now refuses to run an unprepared stage, so
           this call is not optional. */
        voxel_renderer_calibrate_prepare(stage - CALIB_PURE_COUNT, game, fb);
        uint32_t done = 0;
        const uint64_t start = minenano_now_ns();
        const int ran = voxel_renderer_calibrate(
            stage - CALIB_PURE_COUNT, game, fb, &done);
        const uint64_t end = minenano_now_ns();
        if (!ran || done == 0) return 0;
        *units = done;
        *ns = end > start ? end - start : 0;
        return 1;
    }
    /* The same rule for the pure stages: the 64 KiB buffer fill is setup, it
       happens once per stage, and leaving it inside the clock would tax
       exactly one chunk of the whole run instead of all of them — which is the
       quiet version of the same defect. */
    calib_fill_buffers();
    const uint64_t start = minenano_now_ns();
    switch (stage) {
        case CALIB_INT_MATH:
            calib_sink = calib_int_work(calib->seed, CALIB_CHUNK_INT);
            *units = CALIB_CHUNK_INT;
            break;
        case CALIB_FLOAT_MATH:
            calib_sink = (uint32_t)calib_float_work(calib->seed, CALIB_CHUNK_INT);
            *units = CALIB_CHUNK_INT;
            break;
        case CALIB_MEMCPY:
            *units = calib_memcpy_work(CALIB_CHUNK_BYTES);
            break;
        case CALIB_MEM_SCAN:
            *units = calib_scan_work(CALIB_CHUNK_BYTES);
            break;
        default:
            return 0;
    }
    const uint64_t end = minenano_now_ns();
    *ns = end > start ? end - start : 0;
    return 1;
}

void calib_service(Calib *calib, struct Game *game, struct Fbdev *fb,
                   uint64_t budget_ns) {
    if (!calib || !calib->active || calib->finished) return;
    if (game) {
        /* The frame loop samples resident memory four times a second; taking
           its figure here means the memory number in the profile comes from
           the same process and the same session as the timings. */
        calib->resident_kib = game->perf_rss_kib;
        /* The frame stages measure whatever the player's render distance is,
           so the profile has to say what it was: on the RG Nano the same
           renderer at SHORT and at FAR differs by more than a factor of two. */
        calib->render_dist = game->settings.render_dist;
        /* And the concrete numbers behind the preset, so a frame time in the
           profile can be reproduced without trusting an enum's ordering — a
           harness that overrides the ray budget would otherwise be recorded as
           having run the shipping preset. */
        {
            int steps = 0, skip = 0;
            float fog = 0.0f, lod = 0.0f;
            voxel_renderer_calibrate_config(&steps, &fog, &lod, &skip);
            calib->render_steps = steps;
            calib->render_fog = fog;
            calib->render_lod_distance = lod;
            calib->render_section_skip = (uint8_t)skip;
        }
        calib->pose_x = game->x;
        calib->pose_y = game->y;
        calib->pose_z = game->z;
        calib->pose_yaw = game->yaw;
        calib->pose_pitch = game->pitch;
    }
    const uint64_t frame_start = minenano_now_ns();
    /* A stuck or unavailable clock would make the budget test below never
       fire, so the loop also has a hard slice ceiling. Reaching it means the
       platform cannot time anything, which is worth more as a stopped
       calibration than as a frozen screen. */
    int slices = 0;
    while (calib->stage < CALIB_STAGE_COUNT && ++slices < 200000) {
        CalibStage *s = &calib->stages[calib->stage];
        uint64_t units = 0;
        uint64_t ns = 0;
        if (!calib_run_chunk(calib, game, fb, &units, &ns)) {
            /* No world, no atlas, no LOD cache: say so instead of reporting a
               free primitive. */
            s->unavailable = 1;
            s->done = 1;
            ++calib->stage;
            continue;
        }
        s->units += units;
        s->ns += ns;
        if (stage_is_renderer(calib->stage) && fb) {
            calib->frame_width = fb->width;
            calib->frame_height = fb->height;
        }
        if (s->ns >= calib->stage_target_ns) {
            if (s->units > 0)
                calib->ns_per_unit[calib->stage] =
                    (double)s->ns / (double)s->units;
            s->done = 1;
            ++calib->stage;
        }
        if (minenano_now_ns() - frame_start >= budget_ns) {
            calib->progress = calib_progress(calib);
            calib->elapsed_seconds = calib_elapsed_seconds(calib);
            return;
        }
    }
    calib->finished = 1;
    calib->active = 0;
    calib->wrote_profile = (uint8_t)calib_write_profile(calib);
    calib->progress = 1.0f;
    calib->elapsed_seconds = calib_elapsed_seconds(calib);
    calib->profile_path = calib_profile_path();
}

/* ------------------------------------------------------------------------- */
/* Profile                                                                   */
/* ------------------------------------------------------------------------- */

#define CALIB_PROFILE_NAME "nano_profile.txt"
static char calib_path[CALIB_PATH_LIMIT];

const char *calib_profile_path(void) {
    const char *dir = game_save_dir();
    if (!dir || !dir[0]) dir = ".";
    const size_t length = strlen(dir);
    const int needs_separator =
        length > 0 && dir[length - 1] != '/' && dir[length - 1] != '\\';
    snprintf(calib_path, sizeof(calib_path), "%s%s%s", dir,
             needs_separator ? "/" : "", CALIB_PROFILE_NAME);
    return calib_path;
}

int calib_write_profile(const Calib *calib) {
    if (!calib) return 0;
    const char *path = calib_profile_path();
    FILE *file = fopen(path, "w");
    if (!file) return 0;
    fprintf(file,
            "# minenano nano performance profile v1\n"
            "# Written by the in-game PERFORMANCE CALIBRATION screen on the\n"
            "# device that produced it. Every *_ns value is NANOSECONDS PER UNIT\n"
            "# OF WORK on that device. There is no host number in this file and\n"
            "# nothing here is a ratio.\n"
            "#\n"
            "# Consumed by: tests/automated_benchmark.c --target=nano, which\n"
            "# multiplies these costs by the work counters of a HOST run to\n"
            "# produce a CALIBRATED MODEL. That model is not a measurement and\n"
            "# must never be reported as one; see docs/NANO_PERFORMANCE_PROFILE.md\n"
            "# for which numbers are device measurements and which are model.\n"
            "#\n"
            "# A stage's setup — the direction fan, the frame probe, the buffer\n"
            "# fill — runs BEFORE the clock starts, so every *_ns here is the\n"
            "# operation and not the preparation of its inputs. profile_version\n"
            "# 2 is the first version with that property. In a v1 file,\n"
            "# dda_ns, cast_ns and section_skip_ns are inflated by that setup\n"
            "# and must not be used for decisions; see\n"
            "# docs/NANO_PERFORMANCE_PROFILE.md section 2.3.\n");
    fprintf(file, "profile_version 2\n");
    fprintf(file, "seed %u\n", (unsigned)calib->seed);
    fprintf(file, "frame_width %d\n", calib->frame_width);
    fprintf(file, "frame_height %d\n", calib->frame_height);
    fprintf(file, "stage_target_ns %llu\n",
            (unsigned long long)calib->stage_target_ns);
    if (calib->resident_kib)
        fprintf(file, "resident_kib %u\n", (unsigned)calib->resident_kib);
    else
        fprintf(file, "# resident_kib unavailable in this run\n");
    fprintf(file, "render_dist %u\n", (unsigned)calib->render_dist);
    fprintf(file, "steps %d\n", calib->render_steps);
    fprintf(file, "fog %.3f\n", (double)calib->render_fog);
    fprintf(file, "lod_distance %.3f\n", (double)calib->render_lod_distance);
    fprintf(file, "section_skip %u\n", (unsigned)calib->render_section_skip);
    fprintf(file, "pose_x %.3f\npose_y %.3f\npose_z %.3f\n",
            (double)calib->pose_x, (double)calib->pose_y,
            (double)calib->pose_z);
    fprintf(file, "pose_yaw %.4f\npose_pitch %.4f\n", (double)calib->pose_yaw,
            (double)calib->pose_pitch);
    for (int stage = 0; stage < CALIB_STAGE_COUNT; ++stage) {
        const CalibStage *s = &calib->stages[stage];
        if (!s->done || s->unavailable) {
            fprintf(file, "# %s unavailable in this run\n",
                    calib_stage_key(stage));
            continue;
        }
        fprintf(file, "%s %.6f\n", calib_stage_key(stage),
                calib->ns_per_unit[stage]);
    }
    fprintf(file, "# measured work per stage, the denominator behind each value\n");
    for (int stage = 0; stage < CALIB_STAGE_COUNT; ++stage) {
        const CalibStage *s = &calib->stages[stage];
        if (!s->done) continue;
        fprintf(file, "# %-14s %llu %s in %llu ns\n", calib_stage_key(stage),
                (unsigned long long)s->units, calib_unit_name(stage),
                (unsigned long long)s->ns);
    }
    fclose(file);
    return 1;
}
