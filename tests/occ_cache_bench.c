/* Interleaved A/B for the conditional occupancy cache (FASE conditional
 * occupancy): occcachebench.
 *
 *   A (off) = the detailed walk reads `view.section_empty[y >> 4]` every
 *             iteration. Byte-for-byte the pre-change renderer.
 *   B (on)  = the flag is kept in a register and refreshed only where the
 *             cell's section can change. The shipping path.
 *
 * Host timing drifts by tens of percent between runs, so an "all A then all B"
 * pass cannot resolve a few-millisecond difference. The two states are
 * alternated block by block, many times over, and the median of the
 * per-repetition differences is reported instead of an average — the same
 * method, and the same reason, as tests/lod_benchmark.c's interleaved A/B.
 * The individual deltas are printed so a bimodal result cannot hide behind the
 * median.
 *
 * `tests/occ_cache_gate.c` is the correctness half of this experiment: it
 * requires the two states to produce byte-identical frames, identical cell
 * counts and identical skip counts, and requires zero stale flags over a
 * yaw/pitch sweep. Run the gate first; a timing number for a mechanism that
 * changes the picture is not a result.
 *
 * DESKTOP BENCHMARK. No RG Nano number is implied by anything here.
 *
 * Usage: occ_cache_bench atlas [scene|all] [res] [reps] [block]
 *        defaults: all, 240, 9, 12
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define DAY_PHASE 0.35f

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds = (uint64_t)(count.QuadPart / frequency.QuadPart);
    const uint64_t remainder = (uint64_t)(count.QuadPart % frequency.QuadPart);
    return seconds * 1000000000u + remainder * 1000000000u /
           (uint64_t)frequency.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}
#endif

static int compare_u64(const void *left, const void *right) {
    const uint64_t a = *(const uint64_t *)left;
    const uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_load_progress(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (g->lod) {
        lod_request_window(g->lod, (int)g->x, (int)g->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(g->lod)) break;
    }
}

/* Build the ray fan the micro measurement walks: a strided grid over the same
   camera basis the draw loop uses, so the direction population is the frame's
   own rather than a synthetic cone. */
static int build_fan(const Game *game, int w, int h, int stride, float *out,
                     int max_dirs) {
    const float cos_p = cosf(game->pitch);
    const float sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw);
    const float cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f,
                up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)w;
    const float inv_half_h = 2.0f / (float)h;
    const float base_screen_x = -((float)w * 0.5f - 0.5f) * inv_half_w;
    const float rt_step_x = rt_x * inv_half_w * (float)stride;
    const float rt_step_z = rt_z * inv_half_w * (float)stride;
    int n = 0;
    for (int y = 0; y < h; y += stride) {
        const float screen_y = ((float)h * 0.5f - ((float)y + 0.5f)) * inv_half_h;
        float rx = fw_x + rt_x * base_screen_x + up_x * screen_y;
        float rz = fw_z + rt_z * base_screen_x + up_z * screen_y;
        const float ry = fw_y + up_y * screen_y;
        for (int x = 0; x < w; x += stride) {
            if (n >= max_dirs) return n;
            out[n * 3 + 0] = rx;
            out[n * 3 + 1] = ry;
            out[n * 3 + 2] = rz;
            ++n;
            rx += rt_step_x;
            rz += rt_step_z;
        }
    }
    return n;
}

/* Traversal-only A/B, in nanoseconds per cast.
 *
 * The frame A/B above measures the whole pipeline, where the change is a small
 * part of a noisy total. This one calls the real raycaster directly — no
 * shading, no sky, no framebuffer, no HUD — so the only thing being timed is
 * the walk the cache lives in. Each block runs long enough (hundreds of
 * thousands of casts) that the machine's drift averages out inside the block
 * instead of landing on one of the two arms.
 *
 * Reported per cast and per cell, so the device figure can be projected from
 * its own measured ns/cell rather than from the host's absolute time. */
static void micro_ab(const Game *game, const char *scene, int w, int h,
                     int stride, int passes, int reps) {
    enum { MAX_DIRS = 4096 };
    static float fan[MAX_DIRS * 3];
    const int ndir = build_fan(game, w, h, stride, fan, MAX_DIRS);
    if (ndir <= 0) return;

    double deltas[32];
    double ns_off[32], ns_on[32];
    for (int r = 0; r < reps; ++r) {
        for (int m = 0; m < 2; ++m) {
            voxel_renderer_set_occ_cache(m);
            uint8_t b;
            int ax, st, bx, by, bz;
            float dist;
            for (int i = 0; i < ndir; ++i)
                (void)voxel_renderer_debug_cast(game, fan[i * 3], fan[i * 3 + 1],
                                                fan[i * 3 + 2], 0, &b, &ax, &st,
                                                &dist, &bx, &by, &bz);
            const uint64_t start = now_ns();
            for (int p = 0; p < passes; ++p)
                for (int i = 0; i < ndir; ++i)
                    (void)voxel_renderer_debug_cast(
                        game, fan[i * 3], fan[i * 3 + 1], fan[i * 3 + 2], 0, &b,
                        &ax, &st, &dist, &bx, &by, &bz);
            const uint64_t end = now_ns();
            const double ns =
                (double)(end - start) / (double)((uint64_t)passes * (uint64_t)ndir);
            if (m == 0) ns_off[r] = ns;
            else {
                ns_on[r] = ns;
                deltas[r] = ns - ns_off[r];
            }
        }
    }
    voxel_renderer_set_occ_cache(1);

    double sorted[32];
    memcpy(sorted, deltas, sizeof(double) * (size_t)reps);
    for (int i = 1; i < reps; ++i) {
        const double value = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > value) {
            sorted[j + 1] = sorted[j];
            --j;
        }
        sorted[j + 1] = value;
    }
    const double median_delta = reps % 2
        ? sorted[reps / 2]
        : (sorted[reps / 2 - 1] + sorted[reps / 2]) / 2.0;
    printf("  %-11s micro %6d rays x %4d passes | %8.1f ns/cast off -> %8.1f on "
           "| median %+7.2f ns/cast (%+.2f%%)\n",
           scene, ndir, passes, ns_off[reps / 2], ns_on[reps / 2], median_delta,
           ns_off[reps / 2] > 0.0 ? 100.0 * median_delta / ns_off[reps / 2] : 0.0);
    fprintf(stderr, "%s micro deltas:", scene);
    for (int r = 0; r < reps; ++r)
        fprintf(stderr, " %+.2f", deltas[r]);
    fputs(" ns/cast\n", stderr);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *only = argc > 2 ? argv[2] : "all";
    const int res = argc > 3 ? atoi(argv[3]) : 240;
    int repetitions = argc > 4 ? atoi(argv[4]) : 9;
    int block = argc > 5 ? atoi(argv[5]) : 12;
    if (repetitions < 1) repetitions = 1;
    if (repetitions > 32) repetitions = 32;
    if (block < 4) block = 4;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    static const char *scenes[] = {"down",   "sky",     "flat",   "low",
                                   "far",    "high",    "water",  "seam",
                                   "region", "worldgen", "border", "descending"};

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = DAY_PHASE;
    game.settings.render_dist = 2;
    voxel_renderer_set_size(res, res);
    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    const size_t count = (size_t)fb.width * (size_t)fb.height;
    fb.pixels = calloc(count, sizeof(uint32_t));
    uint64_t *samples = malloc((size_t)block * sizeof(uint64_t));
    if (!fb.pixels || !samples) return 4;

    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);
    voxel_renderer_set_occ_cache(1);

    double all_deltas[32];
    double all_base[32];
    int nscenes = 0;

    for (int si = 0; si < 12; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only, "all") && strcmp(only, sc)) continue;
        if (!preview_setup_scene(&game, sc)) return 8;
        recenter(&game);

        double deltas[32];
        double base_med[32];
        for (int r = 0; r < repetitions; ++r) {
            for (int m = 0; m < 2; ++m) {
                voxel_renderer_set_occ_cache(m);
                for (int i = 0; i < 3; ++i) voxel_renderer_draw(&fb, &game);
                for (int i = 0; i < block; ++i) {
                    const uint64_t start = now_ns();
                    voxel_renderer_draw(&fb, &game);
                    const uint64_t end = now_ns();
                    samples[i] = end > start ? end - start : 1;
                }
                qsort(samples, (size_t)block, sizeof(uint64_t), compare_u64);
                const double median = (double)samples[block / 2] / 1e6;
                if (m == 0) base_med[r] = median;
                else deltas[r] = median - base_med[r];
            }
        }
        voxel_renderer_set_occ_cache(1);

        double sorted[32];
        memcpy(sorted, deltas, sizeof(double) * (size_t)repetitions);
        for (int i = 1; i < repetitions; ++i) {
            const double value = sorted[i];
            int j = i - 1;
            while (j >= 0 && sorted[j] > value) {
                sorted[j + 1] = sorted[j];
                --j;
            }
            sorted[j + 1] = value;
        }
        const double median_delta = repetitions % 2
            ? sorted[repetitions / 2]
            : (sorted[repetitions / 2 - 1] + sorted[repetitions / 2]) / 2.0;
        const double base = base_med[repetitions / 2];

        /* Work denominator: identical in both arms (the gate proves it), so it
           is measured once, with the cache on, to say what the time is spent
           on rather than only how much of it there was. */
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        LodStats s;
        voxel_renderer_get_lod_stats(&s);

        printf("%-11s %2d reps x %2d frames | median %+.3f ms (%+.2f%% of "
               "%6.2f ms) | cells %8llu lod0 + %8llu lod1 | skips %8llu\n",
               sc, repetitions, block, median_delta,
               base > 0.0 ? 100.0 * median_delta / base : 0.0, base,
               (unsigned long long)s.cells[0],
               (unsigned long long)s.cells[1],
               (unsigned long long)s.section_skips);
        fprintf(stderr, "%s deltas:", sc);
        for (int r = 0; r < repetitions; ++r)
            fprintf(stderr, " %+.2f", deltas[r]);
        fputs(" ms\n", stderr);

        /* Traversal-only measurement of the same pair, on the same pose. */
        micro_ab(&game, sc, fb.width, fb.height, 6, 300, 9);

        if (nscenes < 32) {
            all_deltas[nscenes] = median_delta;
            all_base[nscenes] = base;
            ++nscenes;
        }
    }

    if (nscenes > 0) {
        double sum_delta = 0.0, sum_base = 0.0;
        for (int i = 0; i < nscenes; ++i) {
            sum_delta += all_deltas[i];
            sum_base += all_base[i];
        }
        printf("mean over %d scenes: %+.3f ms (%+.2f%% of %.2f ms)\n", nscenes,
               sum_delta / nscenes,
               sum_base > 0.0 ? 100.0 * sum_delta / sum_base : 0.0,
               sum_base / nscenes);
        /* A negative mean with a negative median in most scenes is the shape
           that justifies adopting; a sign that flips scene to scene is the
           shape the rejected index-incremental experiment had. */
        int negatives = 0;
        for (int i = 0; i < nscenes; ++i)
            if (all_deltas[i] < 0.0) ++negatives;
        printf("scenes faster with the cache: %d of %d\n", negatives, nscenes);
    }

    free(samples);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    return 0;
}
