/* BETA173 palette cost instrument.
 *
 * The palette pass changes the texture atlas and nothing else: no renderer code,
 * no path, no resolution, no draw call. The claim to check is therefore the
 * narrow one — *the same work runs, on the same number of pixels, through the
 * same branches* — and it is checked two ways rather than asserted:
 *
 *   1. the per-frame counters (shaded pixels by path, cells, lookups) must be
 *      equal between the two atlases, because they are a function of geometry
 *      and not of texel values;
 *   2. the frame time, measured with the two atlases ALTERNATED inside one
 *      process so host drift cancels, must not move outside the harness's own
 *      noise band.
 *
 * `voxel_renderer_load_atlas` is called again between the arms, so both
 * pictures come from one binary and one build.
 *
 * usage: palette_cost_ab <before.ppm> <after.ppm> [size] [reps] [block]
 *
 * DESKTOP BENCHMARK. No RG Nano number is implied.
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u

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

static double pct_ms(const uint64_t *ascending, size_t n, double p) {
    if (n == 0) return 0.0;
    size_t index = (size_t)(p * (double)(n - 1) + 0.5);
    if (index >= n) index = n - 1;
    return (double)ascending[index] / 1e6;
}

typedef struct {
    const char *name;
    const char *scene;
    float phase;
} Scene;

static const Scene scenes[] = {
    {"forest",  "forest",  0.50f},
    {"grass",   "grass",   0.50f},
    {"beach",   "beach",   0.50f},
    {"village", "village", 0.50f},
    {"cave",    "cave",    0.50f},
    {"water",   "water",   0.50f},
};
#define SCENE_COUNT ((int)(sizeof(scenes) / sizeof(scenes[0])))

int main(int argc, char **argv) {
    if (argc < 3 || argc > 6) {
        (void)fprintf(stderr,
                      "usage: %s <before.ppm> <after.ppm> [size] [reps] [block]\n",
                      argv[0]);
        return 2;
    }
    int size = argc > 3 ? atoi(argv[3]) : 240;
    if (size < 96 || size > 240) size = 240;
    int reps = argc > 4 ? atoi(argv[4]) : 9;
    int block = argc > 5 ? atoi(argv[5]) : 6;
    if (reps < 1 || reps > 32) return 2;
    if (block < 4 || block > 64) return 2;
    voxel_renderer_set_size(size, size);

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = size;
    fb.height = size;
    fb.pixels = (uint32_t *)calloc((size_t)size * (size_t)size,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) { free(fb.pixels); return 5; }
    game.settings.lighting = 1;
    game.settings.render_dist = RENDER_DIST_NORMAL;
    game_apply_lighting(&game);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod)
        for (int i = 0; i < 10000; ++i)
            if (!lod_stream_step(game.lod)) break;
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod1_post_fog_cap(1);
    voxel_renderer_set_hud_enabled(0);

    const size_t count = (size_t)size * (size_t)size;
    uint32_t *frame_a = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint64_t *samples = (uint64_t *)malloc((size_t)block * sizeof(uint64_t));
    uint64_t *pool_a = (uint64_t *)malloc((size_t)block * (size_t)reps *
                                          sizeof(uint64_t));
    uint64_t *pool_b = (uint64_t *)malloc((size_t)block * (size_t)reps *
                                          sizeof(uint64_t));
    if (!frame_a || !samples || !pool_a || !pool_b) return 6;

    (void)printf("# palette cost A/B: %dx%d, seed 0x51ed2701, hud off, lighting "
                 "on, NORMAL preset (steps 34, fog 28)\n", size, size);
    (void)printf("# interleaved: %d repetitions x %d frames per arm, the two "
                 "atlases alternated inside one process\n", reps, block);
    (void)printf("# DESKTOP BENCHMARK - no RG Nano number is implied\n");
    (void)printf("scene,arm,median_ms,p95_ms,p99_ms,max_ms,rays,cells_lod0,"
                 "cells_lod1,world_lookups,lod_lookups,sh_tex,sh_flat,sh_haze,"
                 "water_pixels,ms_cast,ms_shade,ms_sky,differ,mean_delta\n");
    fflush(stdout);

    for (int s = 0; s < SCENE_COUNT; ++s) {
        const Scene *scene = &scenes[s];
        if (preview_setup_scene(&game, scene->scene) < 0) {
            (void)fprintf(stderr, "scene %s unavailable\n", scene->scene);
            continue;
        }
        game.day_phase = scene->phase;

        double deltas[32], base_med[32];
        size_t na = 0, nb = 0;
        for (int r = 0; r < reps; ++r) {
            for (int arm = 0; arm < 2; ++arm) {
                if (!voxel_renderer_load_atlas(arm == 0 ? argv[1] : argv[2]))
                    return 3;
                for (int i = 0; i < 3; ++i) voxel_renderer_draw(&fb, &game);
                for (int i = 0; i < block; ++i) {
                    const uint64_t start = now_ns();
                    voxel_renderer_draw(&fb, &game);
                    const uint64_t end = now_ns();
                    samples[i] = end > start ? end - start : 1;
                }
                qsort(samples, (size_t)block, sizeof(uint64_t), compare_u64);
                if (arm == 0) {
                    base_med[r] = (double)samples[block / 2] / 1e6;
                    memcpy(pool_a + na, samples,
                           (size_t)block * sizeof(uint64_t));
                    na += (size_t)block;
                } else {
                    deltas[r] = (double)samples[block / 2] / 1e6 - base_med[r];
                    memcpy(pool_b + nb, samples,
                           (size_t)block * sizeof(uint64_t));
                    nb += (size_t)block;
                }
            }
        }
        qsort(pool_a, na, sizeof(uint64_t), compare_u64);
        qsort(pool_b, nb, sizeof(uint64_t), compare_u64);

        double sorted[32];
        memcpy(sorted, deltas, sizeof(double) * (size_t)reps);
        for (int i = 1; i < reps; ++i) {
            const double value = sorted[i];
            int j = i - 1;
            while (j >= 0 && sorted[j] > value) { sorted[j + 1] = sorted[j]; --j; }
            sorted[j + 1] = value;
        }
        const double median_delta = reps % 2
            ? sorted[reps / 2]
            : (sorted[reps / 2 - 1] + sorted[reps / 2]) / 2.0;

        /* Counting pass and frame diff, per atlas, on the same frozen camera. */
        size_t differ = 0;
        double sum_delta = 0.0;
        for (int arm = 0; arm < 2; ++arm) {
            if (!voxel_renderer_load_atlas(arm == 0 ? argv[1] : argv[2]))
                return 3;
            voxel_renderer_draw(&fb, &game);
            if (arm == 0) {
                memcpy(frame_a, fb.pixels, count * sizeof(uint32_t));
            } else {
                for (size_t i = 0; i < count; ++i) {
                    const uint32_t a = frame_a[i], b = fb.pixels[i];
                    if (a == b) continue;
                    ++differ;
                    const int dr = abs((int)((a >> 16) & 0xffu) -
                                       (int)((b >> 16) & 0xffu));
                    const int dg = abs((int)((a >> 8) & 0xffu) -
                                       (int)((b >> 8) & 0xffu));
                    const int db = abs((int)(a & 0xffu) - (int)(b & 0xffu));
                    sum_delta += dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
                }
            }
            voxel_renderer_reset_lod_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            LodStats stats;
            voxel_renderer_get_lod_stats(&stats);
            const uint64_t *pool = arm == 0 ? pool_a : pool_b;
            const size_t n = arm == 0 ? na : nb;
            (void)printf("%s,%s,%.3f,%.3f,%.3f,%.3f,%llu,%llu,%llu,%llu,%llu,"
                         "%llu,%llu,%llu,%llu,%.3f,%.3f,%.3f,%zu,%.2f\n",
                         scene->name, arm == 0 ? "before" : "after",
                         pct_ms(pool, n, 0.50), pct_ms(pool, n, 0.95),
                         pct_ms(pool, n, 0.99), (double)pool[n - 1] / 1e6,
                         (unsigned long long)stats.rays,
                         (unsigned long long)stats.cells[0],
                         (unsigned long long)stats.cells[1],
                         (unsigned long long)stats.world_lookups,
                         (unsigned long long)stats.lod_lookups,
                         (unsigned long long)stats.sh_tex,
                         (unsigned long long)stats.sh_flat,
                         (unsigned long long)stats.sh_haze,
                         (unsigned long long)stats.water_pixels,
                         (double)stats.ns_cast / 1e6,
                         (double)stats.ns_shade / 1e6,
                         (double)stats.ns_sky / 1e6, differ,
                         differ ? sum_delta / (double)differ : 0.0);
            fflush(stdout);
        }
        (void)fprintf(stderr,
                      "%-8s median %+.3f ms (%+.1f%% of %.2f ms)  p95 %+.3f  "
                      "%zu/%zu px differ (%.1f%%), mean delta %.1f  deltas",
                      scene->name, median_delta,
                      pct_ms(pool_a, na, 0.50) > 0.0
                          ? 100.0 * median_delta / pct_ms(pool_a, na, 0.50) : 0.0,
                      pct_ms(pool_a, na, 0.50),
                      pct_ms(pool_b, nb, 0.95) - pct_ms(pool_a, na, 0.95),
                      differ, count, 100.0 * (double)differ / (double)count,
                      differ ? sum_delta / (double)differ : 0.0);
        for (int r = 0; r < reps; ++r) (void)fprintf(stderr, " %+.2f", deltas[r]);
        (void)fprintf(stderr, "\n");
        fflush(stderr);
    }

    free(frame_a);
    free(samples);
    free(pool_a);
    free(pool_b);
    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    return 0;
}
