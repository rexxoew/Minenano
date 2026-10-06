/* BETA173 fog-distance cost instrument.
 *
 * The visual measurement (docs/BETA173_VISUAL_GATE.md §4) says NORMAL's 15-block
 * fog end leaves the open scenes as sky: `water-land` is 100% horizon colour with
 * a 0.0-block silhouette, `village` is 60.5% washed. It also says the next
 * question is *cost*, and that the earlier experiment deliberately did not
 * answer it because it pinned `steps` high to isolate the picture.
 *
 * This is that answer. One binary, one scene, one camera, one day phase; the only
 * thing that differs between the two arms is the pinned render-distance
 * configuration. The arms are alternated block by block (many repetitions) and
 * the headline number is the median of the per-repetition differences, because a
 * sequential "all A then all B" cannot resolve a few-millisecond difference on a
 * host whose frame time drifts by tens of percent.
 *
 * Configuration under test. `render_dist_presets` ties three numbers together
 * (steps, fog, texture cutoff) and the step budget is sized about 2x the fog, so
 * two candidate NORMAL presets are measured coherently rather than by moving the
 * fog alone:
 *
 *   n15    {30, 15, 15}  the shipping preset, for reference
 *   n24    {48, 24, 24}  NORMAL with a 24-block fog end
 *   n30    {60, 30, 30}  NORMAL with a 30-block fog end
 *   n24_hi {240, 24, 24} the 24-block fog with a budget that cannot bind
 *   n30_hi {240, 30, 30} the same for 30
 *
 * The `_hi` pair separates "what the fog distance costs" from "what the step
 * budget costs", and it is the pair whose picture matches the visual experiment.
 *
 * The counters that decide the attribution are printed beside the times:
 *   - cells[0] / cells[1] split the traversal between the detailed walk and the
 *     distant level, and ns_cast_lod1 says what the distant level cost in
 *     milliseconds, so "how much of 24 -> 30 is LOD1" is read, not inferred;
 *   - miss_budget counts rays the detailed walk ended by running out of steps.
 *     That path returns BLOCK_AIR, i.e. sky, so a non-zero value on a scene with
 *     a horizon means the budget is no longer covering the fog end;
 *   - sh_tex / sh_flat split shaded pixels by whether they took the textured
 *     path, and `textured` is `distance < ray_lod_distance` — so a fog increase
 *     moves pixels from the cheap flat path to the expensive textured one. That
 *     is the mechanism a fog-distance change actually costs.
 *
 * DESKTOP BENCHMARK. No RG Nano number is implied.
 *
 * usage: fog_distance_ab <atlas.ppm> [size] [reps] [block]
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

/* Nearest-rank percentile on an ascending array. n >= 1. */
static double pct_ms(const uint64_t *ascending, size_t n, double p) {
    if (n == 0) return 0.0;
    size_t index = (size_t)(p * (double)(n - 1) + 0.5);
    if (index >= n) index = n - 1;
    return (double)ascending[index] / 1e6;
}

typedef struct {
    const char *name;
    int steps;
    float fog;
    float lod;
    int skip;
} Config;

static const Config configs[] = {
    {"n15",    30, 15.0f, 15.0f, 0},
    {"n24",    48, 24.0f, 24.0f, 0},
    {"n30",    60, 30.0f, 30.0f, 0},
    {"n24_hi", 240, 24.0f, 24.0f, 0},
    {"n30_hi", 240, 30.0f, 30.0f, 0},
    /* Shipping NORMAL vs the 28-block candidate (skip ON both, as shipped):
       fog 24->28 keeps a 5-block margin to the measured 33-block resident
       window edge (24 has 9, the rejected 30 has 3); 34 steps still cover
       28 blocks at >= 1 block per step, so the fog keeps hiding the
       budget stop by the same construction. */
    {"ship24", 30, 24.0f, 24.0f, 1},
    {"n28",    34, 28.0f, 28.0f, 1},
};
#define CONFIG_COUNT ((int)(sizeof(configs) / sizeof(configs[0])))

typedef struct {
    const char *label;
    int a;
    int b;
} Pair;

static const Pair pairs[] = {
    {"n15_vs_n24",    0, 1},   /* the shipping decision, coherent presets */
    {"n15_vs_n30",    0, 2},
    {"n24_vs_n30",    1, 2},   /* coherent presets, the two candidates */
    {"n24hi_vs_n30hi", 3, 4},  /* the fog distance alone, budget non-binding */
    {"ship24_vs_n28", 5, 6},   /* shipping NORMAL vs the 28-block candidate */
};
#define PAIR_COUNT ((int)(sizeof(pairs) / sizeof(pairs[0])))

typedef struct {
    const char *name;
    const char *scene;
    float phase;
} Scene;

static const Scene scenes[] = {
    {"village",    "village",    0.50f},
    {"water-land", "border",     0.50f},
    {"mountain",   "overlook",   0.50f},
    {"forest",     "forest",     0.50f},
    {"beach",      "beach",      0.50f},
    {"cave",       "cave",       0.50f},
    {"cave-torch", "cave-torch", 0.50f},
    {"sunset",     "overlook",   0.75f},
    {"night",      "overlook",   0.00f},
};
#define SCENE_COUNT ((int)(sizeof(scenes) / sizeof(scenes[0])))

static void apply_config(const Config *c) {
    voxel_renderer_set_ray_budget(c->steps, c->fog, c->lod);
    voxel_renderer_set_section_skip(c->skip);
    voxel_renderer_set_section_entry_vertical(c->skip);
    voxel_renderer_set_column_range_skip(c->skip);
}

static void print_stats_row(const char *scene, const char *cfg,
                            const LodStats *s) {
    (void)printf("%s,%s,STATS,"
                 "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                 "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                 "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
                 "%u,%llu,%llu,%llu,%llu\n",
                 scene, cfg,
                 (unsigned long long)s->rays,
                 (unsigned long long)s->cells[0],
                 (unsigned long long)s->cells[1],
                 (unsigned long long)s->lod1_rays,
                 (unsigned long long)s->lod1_unknown,
                 (unsigned long long)s->lod1_fog_steps,
                 (unsigned long long)s->lod1_hit_pixels,
                 (unsigned long long)s->lod0_hit_pixels,
                 (unsigned long long)s->section_skips,
                 (unsigned long long)s->world_lookups,
                 (unsigned long long)s->lod_lookups,
                 (unsigned long long)s->miss_budget,
                 (unsigned long long)s->miss_world,
                 (unsigned long long)s->miss_init,
                 (unsigned long long)s->sh_tex,
                 (unsigned long long)s->sh_flat,
                 (unsigned long long)s->sh_haze,
                 (unsigned long long)s->water_pixels,
                 (unsigned long long)s->water_recast_cells,
                 (double)s->ns_cast / 1e6,
                 (double)s->ns_cast_lod1 / 1e6,
                 (double)s->ns_shade / 1e6,
                 (double)s->ns_sky / 1e6,
                 (double)s->ns_water_recast / 1e6,
                 (double)s->ns_sh_tex / 1e6,
                 (unsigned)s->ray_steps_max,
                 (unsigned long long)s->lod0_cells_air,
                 (unsigned long long)s->lod0_cells_solid,
                 (unsigned long long)s->lod0_cells_water,
                 (unsigned long long)s->skip_empty_pool);
    fflush(stdout);
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 5) {
        (void)fprintf(stderr,
                      "usage: %s <atlas.ppm> [size] [reps] [block]\n", argv[0]);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    int size = 240;
    if (argc > 2) {
        const int requested = atoi(argv[2]);
        if (requested >= 96 && requested <= 240) size = requested;
    }
    int reps = argc > 3 ? atoi(argv[3]) : 9;
    int block = argc > 4 ? atoi(argv[4]) : 9;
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
    /* Shipping defaults, as `game_load_settings` sets them. */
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

    (void)printf("# fog distance A/B: %dx%d, seed 0x51ed2701, hud off, lighting "
                 "on, LOD1 on, post-fog cap on\n", size, size);
    (void)printf("# interleaved: %d repetitions x %d frames per arm, arms "
                 "alternated inside every repetition; headline = median of the "
                 "per-repetition differences\n", reps, block);
    (void)printf("# DESKTOP BENCHMARK - no RG Nano number is implied\n");
    (void)printf("# configs:");
    for (int i = 0; i < CONFIG_COUNT; ++i)
        (void)printf(" %s={steps %d, fog %.0f, texture cutoff %.0f, skip %d}",
                     configs[i].name, configs[i].steps, (double)configs[i].fog,
                     (double)configs[i].lod, configs[i].skip);
    (void)printf("\n");
    (void)printf("scene,pair,arm,median_ms,p95_ms,p99_ms,max_ms,"
                 "deltas_ms\n");
    fflush(stdout);
    (void)printf("scene,config,STATS,"
                 "rays,cells_lod0,cells_lod1,lod1_rays,lod1_unknown,"
                 "lod1_fog_steps,lod1_hit_pixels,lod0_hit_pixels,section_skips,"
                 "world_lookups,lod_lookups,miss_budget,miss_world,miss_init,"
                 "sh_tex,sh_flat,sh_haze,water_pixels,water_recast_cells,"
                 "ms_cast,ms_cast_lod1,ms_shade,ms_sky,ms_water_recast,"
                 "ms_sh_tex,ray_steps_max,lod0_cells_air,lod0_cells_solid,"
                 "lod0_cells_water,skip_empty_pool\n");
    fflush(stdout);

    uint64_t *samples = (uint64_t *)malloc((size_t)block * sizeof(uint64_t));
    uint64_t *pooled_a = (uint64_t *)malloc((size_t)block * (size_t)reps *
                                            sizeof(uint64_t));
    uint64_t *pooled_b = (uint64_t *)malloc((size_t)block * (size_t)reps *
                                            sizeof(uint64_t));
    if (!samples || !pooled_a || !pooled_b) {
        free(samples); free(pooled_a); free(pooled_b); free(fb.pixels);
        return 6;
    }

    for (int s = 0; s < SCENE_COUNT; ++s) {
        const Scene *scene = &scenes[s];
        if (preview_setup_scene(&game, scene->scene) < 0) {
            (void)fprintf(stderr, "scene %s unavailable\n", scene->scene);
            continue;
        }
        game.day_phase = scene->phase;

        for (int p = 0; p < PAIR_COUNT; ++p) {
            const Config *ca = &configs[pairs[p].a];
            const Config *cb = &configs[pairs[p].b];
            double deltas[32];
            double base_med[32];
            size_t na = 0, nb = 0;

            for (int r = 0; r < reps; ++r) {
                for (int arm = 0; arm < 2; ++arm) {
                    apply_config(arm == 0 ? ca : cb);
                    for (int i = 0; i < 3; ++i) voxel_renderer_draw(&fb, &game);
                    for (int i = 0; i < block; ++i) {
                        const uint64_t start = now_ns();
                        voxel_renderer_draw(&fb, &game);
                        const uint64_t end = now_ns();
                        samples[i] = end > start ? end - start : 1;
                    }
                    qsort(samples, (size_t)block, sizeof(uint64_t),
                          compare_u64);
                    if (arm == 0) {
                        base_med[r] = (double)samples[block / 2] / 1e6;
                        memcpy(pooled_a + na, samples,
                               (size_t)block * sizeof(uint64_t));
                        na += (size_t)block;
                    } else {
                        deltas[r] = (double)samples[block / 2] / 1e6 - base_med[r];
                        memcpy(pooled_b + nb, samples,
                               (size_t)block * sizeof(uint64_t));
                        nb += (size_t)block;
                    }
                }
            }
            qsort(pooled_a, na, sizeof(uint64_t), compare_u64);
            qsort(pooled_b, nb, sizeof(uint64_t), compare_u64);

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

            for (int arm = 0; arm < 2; ++arm) {
                const Config *c = arm == 0 ? ca : cb;
                const uint64_t *pool = arm == 0 ? pooled_a : pooled_b;
                const size_t n = arm == 0 ? na : nb;
                const double med = pct_ms(pool, n, 0.50);
                (void)printf("%s,%s,%s,%.3f,%.3f,%.3f,%.3f,%s%s%s",
                             scene->name, pairs[p].label, c->name, med,
                             pct_ms(pool, n, 0.95), pct_ms(pool, n, 0.99),
                             (double)pool[n - 1] / 1e6,
                             arm == 0 ? "A" : "B", arm == 0 ? "" : " delta",
                             "");
                if (arm == 1) {
                    (void)printf(" median%+.3fms", median_delta);
                    for (int r = 0; r < reps; ++r)
                        (void)printf(" %+.2f", deltas[r]);
                }
                (void)printf("\n");
            }
            (void)fprintf(stderr,
                          "%-10s %-16s median %+.3f ms over %d reps (%+.1f%% of "
                          "%.2f ms)  p95 %+.3f  deltas",
                          scene->name, pairs[p].label, median_delta, reps,
                          pct_ms(pooled_a, na, 0.50) > 0.0
                              ? 100.0 * median_delta / pct_ms(pooled_a, na, 0.50)
                              : 0.0,
                          pct_ms(pooled_a, na, 0.50),
                          pct_ms(pooled_b, nb, 0.95) - pct_ms(pooled_a, na, 0.95));
            for (int r = 0; r < reps; ++r)
                (void)fprintf(stderr, " %+.2f", deltas[r]);
            (void)fprintf(stderr, "\n");
            fflush(stdout);
            fflush(stderr);
        }

        /* Counting pass: one frame per config with the counters on, so the work
           accounting describes the same picture the timings did. */
        for (int c = 0; c < CONFIG_COUNT; ++c) {
            apply_config(&configs[c]);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_reset_lod_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            LodStats stats;
            voxel_renderer_get_lod_stats(&stats);
            int steps = 0, skip = 0;
            float fog = 0.0f, lod = 0.0f;
            voxel_renderer_calibrate_config(&steps, &fog, &lod, &skip);
            print_stats_row(scene->name, configs[c].name, &stats);
            (void)fprintf(stderr,
                          "  %-10s %-7s resolved steps %d fog %.0f cutoff %.0f "
                          "skip %d | lod0 %llu cells (max %u steps), lod1 %llu "
                          "cells / %llu rays / %.2f ms, cast %.2f ms, shade "
                          "%.2f ms, budget stops %llu\n",
                          scene->name, configs[c].name, steps, (double)fog,
                          (double)lod, skip,
                          (unsigned long long)stats.cells[0],
                          (unsigned)stats.ray_steps_max,
                          (unsigned long long)stats.cells[1],
                          (unsigned long long)stats.lod1_rays,
                          (double)stats.ns_cast_lod1 / 1e6,
                          (double)stats.ns_cast / 1e6,
                          (double)stats.ns_shade / 1e6,
                          (unsigned long long)stats.miss_budget);
            fflush(stderr);
        }
    }

    free(samples);
    free(pooled_a);
    free(pooled_b);
    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    return 0;
}
