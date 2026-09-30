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
 * (steps, fog, texture cutoff), so the candidates are written out in full rather
 * than by moving the fog alone. The first run of this instrument showed that the
 * step budget, not the fog distance, is what the frame time responds to — the
 * detailed walk has no fog stop, it ends on a solid hit, the world border or the
 * budget — so the candidate set spans both axes:
 *
 *   n15     {30, 15, 15}  the shipping preset, for reference
 *   n24s30  {30, 24, 24}  fog 24 with the shipping budget (6-block margin)
 *   n24     {48, 24, 24}  fog 24 with the preset's 2x budget convention
 *   n30s40  {40, 30, 30}  fog 30 with a 10-block margin
 *   n30     {60, 30, 30}  fog 30 with the 2x convention
 *   n30s30  {30, 30, 30}  fog 30 with the shipping budget (no margin at all)
 *   n24_hi  {240, 24, 24} the 24-block fog with a budget that cannot bind
 *   n30_hi  {240, 30, 30} the same for 30
 *
 * The `_hi` pair separates "what the fog distance costs" from "what the step
 * budget costs", and it is the pair whose picture matches the visual experiment
 * (which pinned `steps` high on purpose).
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
    {"n24s30", 30, 24.0f, 24.0f, 0},
    {"n24",    48, 24.0f, 24.0f, 0},
    {"n30s40", 40, 30.0f, 30.0f, 0},
    {"n30",    60, 30.0f, 30.0f, 0},
    {"n30s30", 30, 30.0f, 30.0f, 0},
    {"n24_hi", 240, 24.0f, 24.0f, 0},
    {"n30_hi", 240, 30.0f, 30.0f, 0},
    {"n24s24", 24, 24.0f, 24.0f, 0},
};
#define CONFIG_COUNT ((int)(sizeof(configs) / sizeof(configs[0])))

typedef struct {
    const char *label;
    int a;
    int b;
} Pair;

static const Pair pairs[] = {
    {"n15_vs_n24s30",  0, 1},   /* fog 24, shipping budget kept */
    {"n15_vs_n24",     0, 2},   /* fog 24, preset 2x convention */
    {"n15_vs_n30s40",  0, 3},   /* fog 30, 10-block margin */
    {"n15_vs_n30",     0, 4},   /* fog 30, preset 2x convention */
    {"n24_vs_n30",     2, 4},   /* the two candidates, coherent presets */
    {"n24hi_vs_n30hi", 6, 7},   /* the fog distance alone, budget non-binding */
};

/* One frozen frame per config, compared pixel by pixel. This is the half of the
   measurement the timings cannot give: two of these pairs are expected to differ
   in ZERO pixels (a budget larger than the fog end cannot change a pixel, because
   everything past the fog end is already the fog colour), and the rest quantify
   exactly how much picture the fog distance buys. */
static const Pair compares[] = {
    /* Budget convergence at a fixed fog: where does the picture stop moving?
       The detailed walk has no fog stop, so a ray that exhausts its budget
       paints the sky for its own direction — below the horizon that is the
       ground-haze blend, not the fog colour — while the same ray with one more
       step paints the fog colour. These four pairs locate the budget at which
       that band closes, which is the real question behind "the preset scales
       the budget with the fog". */
    {"n24_bud24_vs_30",  8, 1},
    {"n24_bud30_vs_48",  1, 2},
    {"n24_bud48_vs_240", 2, 6},
    {"n30_bud30_vs_40",  5, 3},
    {"n30_bud40_vs_60",  3, 4},
    {"n30_bud60_vs_240", 4, 7},
    /* The change itself, at the shipping budget and at the preset's 2x one. */
    {"n15_vs_n24s30",    0, 1},
    {"n15_vs_n24",       0, 2},
    /* The fog distance alone, with the budget held out of the way: this is the
       picture the visual experiment measured (it pinned `steps` high). */
    {"n15_vs_n24_hi",    0, 6},
    {"n15_vs_n30_hi",    0, 7},
    {"n24hi_vs_n30hi",   6, 7},
    {"n24_vs_n30",       2, 4},
};
#define COMPARE_COUNT ((int)(sizeof(compares) / sizeof(compares[0])))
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
                            const LodStats *s) {    /* 2 names, 11 work counters, 8 more counters, 6 stage times, then the step
       histogram tail. The counts are written out because a specifier/argument
       mismatch here shifts every later column (see tests/lod_benchmark.c). */
    (void)printf("%s,%s,STATS,"
                 "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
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

/* Frozen-frame comparison. Draws config A, keeps the frame, draws config B and
   counts the pixels that moved. Reported as a coarse delta histogram so the
   difference can be classified (0 = provably identical, small = a shading band,
   large = the picture changed) rather than only counted. */
static void compare_configs(const Game *game, Fbdev *fb, const char *scene,
                            const Config *ca, const Config *cb,
                            const char *label) {
    const size_t count = (size_t)fb->width * (size_t)fb->height;
    uint32_t *frame_a = (uint32_t *)malloc(count * sizeof(uint32_t));
    if (!frame_a) return;
    apply_config(ca);
    for (int i = 0; i < 2; ++i) voxel_renderer_draw(fb, game);
    memcpy(frame_a, fb->pixels, count * sizeof(uint32_t));
    apply_config(cb);
    for (int i = 0; i < 2; ++i) voxel_renderer_draw(fb, game);

    size_t differ = 0;
    size_t bucket[5] = {0, 0, 0, 0, 0};   /* 1-4, 5-16, 17-64, 65-160, >160 */
    int max_delta = 0;
    long sum = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t a = frame_a[i], b = fb->pixels[i];
        if (a == b) continue;
        ++differ;
        const int dr = abs((int)((a >> 16) & 0xffu) - (int)((b >> 16) & 0xffu));
        const int dg = abs((int)((a >> 8) & 0xffu) - (int)((b >> 8) & 0xffu));
        const int db = abs((int)(a & 0xffu) - (int)(b & 0xffu));
        const int delta = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
        if (delta > max_delta) max_delta = delta;
        sum += delta;
        if (delta <= 4) ++bucket[0];
        else if (delta <= 16) ++bucket[1];
        else if (delta <= 64) ++bucket[2];
        else if (delta <= 160) ++bucket[3];
        else ++bucket[4];
    }
    (void)printf("%s,%s,FRAME,%zu,%zu,%.3f,%d,%.3f,%zu,%zu,%zu,%zu,%zu\n",
                 scene, label, differ, count,
                 100.0 * (double)differ / (double)count, max_delta,
                 differ ? (double)sum / (double)differ : 0.0,
                 bucket[0], bucket[1], bucket[2], bucket[3], bucket[4]);
    (void)fprintf(stderr,
                  "  FRAME %-10s %-18s %zu/%zu px differ (%.2f%%), max delta "
                  "%d, mean %.2f | buckets 1-4 %zu, 5-16 %zu, 17-64 %zu, "
                  "65-160 %zu, >160 %zu%s\n",
                  scene, label, differ, count,
                  100.0 * (double)differ / (double)count, max_delta,
                  differ ? (double)sum / (double)differ : 0.0, bucket[0],
                  bucket[1], bucket[2], bucket[3], bucket[4],
                  differ == 0 ? "  (identical)" : "");
    fflush(stdout);
    fflush(stderr);
    free(frame_a);
}

/* Where the resident window ends, along the four horizontal axes. This is the
   load-bearing number for choosing between a 24- and a 30-block fog end: the
   detailed walk hands the ray to LOD1 the moment `world_resolve_column` fails,
   and LOD1 is capped at the fog distance. As long as the fog end stays INSIDE
   the window, the handoff seam is a fog-coloured haze meeting a fog-coloured
   terrain, i.e. invisible by construction; past it, the seam is real terrain
   (coarsely sampled) meeting haze. So the window edge is the ceiling on the fog
   end, and it is measured here rather than derived from the 5x5 pool size. */
static void probe_window(const Game *game, const char *scene) {
    static const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    static const char *const names[4] = {"px", "nx", "pz", "nz"};
    const int cx = (int)game->x, cz = (int)game->z;
    int smallest = -1;
    int edges[4] = {-1, -1, -1, -1};
    (void)printf("%s,WINDOW,WINDOW,", scene);
    for (int d = 0; d < 4; ++d) {
        for (int r = 1; r <= 400; ++r) {
            const int x = cx + dirs[d][0] * r, z = cz + dirs[d][1] * r;
            WorldColumnView view;
            if (world_resolve_column(game->world, x >> 4, z >> 4, &view) !=
                WORLD_ACCESS_OK) {
                edges[d] = r;
                break;
            }
        }
        if (edges[d] > 0 && (smallest < 0 || edges[d] < smallest))
            smallest = edges[d];
        (void)printf("%s_%s=%d,", scene, names[d], edges[d]);
    }
    (void)printf("%s_min=%d\n", scene, smallest);
    (void)fprintf(stderr,
                  "  WINDOW %-10s inner edge: +x %d, -x %d, +z %d, -z %d blocks "
                  "(smallest %d)\n",
                  scene, edges[0], edges[1], edges[2], edges[3], smallest);
    fflush(stdout);
    fflush(stderr);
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
    (void)printf("scene,compare,FRAME,differ,count,pct,max_delta,mean_delta,"
                 "b1_4,b5_16,b17_64,b65_160,b_gt160\n");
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
        probe_window(&game, scene->name);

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

        for (int c = 0; c < COMPARE_COUNT; ++c) {
            compare_configs(&game, &fb, scene->name, &configs[compares[c].a],
                            &configs[compares[c].b], compares[c].label);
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
