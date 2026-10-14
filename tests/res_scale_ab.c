/* Resolution-scaling A/B below 120x120 (Cycle 2, harness only).
 *
 * Question: does AUTO below 120 buy 25-30 FPS? One ray per internal pixel, so
 * 120/96/88/80 burn 14400/9216/7744/6400 rays for the same view. This harness
 * measures, in ONE process with interleaved rounds (no cross-session drift):
 * draw wall time per resolution over five static scenes at shipping NORMAL
 * (34 steps / 28 fog / 28 LOD, applied by the renderer from
 * game.settings.render_dist), plus work counters and 240x240 visual pairs.
 *
 * What it is NOT: a streaming, mob, or gameplay measurement. Frames are static
 * (pose reset per round, windows drained), mobs off, HUD on (shipping), fb
 * fixed at 240x240 output like the device (so present_scaled is included).
 * Host milliseconds are ranks, not device claims: the controller simulation
 * anchors the traverse-like scene at the run_0003 device figure (68.2 ms at
 * 120) and scales the rest by host ratios, stated plainly in the output.
 *
 * Build (mirrors run-performance-suite.ps1, plus world_sim.c):
 *   zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING
 *     -I include -I src/game -I src/renderer tests/res_scale_ab.c
 *     src/game/shapes.c src/game/game.c src/game/save.c src/game/world.c
 *     src/game/region_store.c src/game/worldgen.c src/game/lod.c
 *     src/game/lod2.c src/game/mobs.c src/game/farming.c src/game/world_sim.c
 *     src/game/calib.c src/renderer/sky.c src/renderer/voxel_renderer.c
 *     src/renderer/mob_model.c -lm -o build/perf-ab/res-scale-ab.exe
 *
 * Usage:
 *   res_scale_ab <atlas.ppm> [outdir]
 *
 * Not wired into tests/run.ps1: experiment harness, not a gate.
 */

#include "adapt_resolution.h"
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
#define OUT_W 240
#define OUT_H 240
#define ROUNDS 6
#define WARMUP 4
#define TIMED 20
#define MAX_SAMPLES (ROUNDS * TIMED)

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

static int compare_u64(const void *left, const void *right) {
    const uint64_t a = *(const uint64_t *)left;
    const uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

static double percentile_ms(uint64_t *sorted, int count, double pct) {
    if (count <= 0) return 0.0;
    int index = (int)((pct / 100.0) * (double)count + 0.5) - 1;
    if (index < 0) index = 0;
    if (index >= count) index = count - 1;
    return (double)sorted[index] / 1e6;
}

/* --- poses (same worldgen queries as tests/automated_benchmark.c) -------- */

static void pose(Game *game, float x, float y, float z, float yaw,
                 float pitch) {
    game->x = x;
    game->y = y;
    game->z = z;
    game->yaw = yaw;
    game->pitch = pitch;
}

static int relief_spot(Game *game, int *hx, int *hz, int *hh, int *lx,
                       int *lz) {
    int best = -1, worst = 1 << 30;
    int bx = WORLD_WIDTH / 2, bz = WORLD_DEPTH / 2, lx0 = bx, lz0 = bz;
    for (int z = WORLD_DEPTH / 2 - 40; z <= WORLD_DEPTH / 2 + 40; z += 2) {
        for (int x = WORLD_WIDTH / 2 - 40; x <= WORLD_WIDTH / 2 + 40; x += 2) {
            const int h = worldgen_surface_height(game->seed,
                                                  MINENANO_WORLDGEN_VERSION,
                                                  x, z);
            if (h < 0) continue;
            if (h > best) { best = h; bx = x; bz = z; }
            if (h < worst) { worst = h; lx0 = x; lz0 = z; }
        }
    }
    if (best < 0) return 0;
    *hx = bx; *hz = bz; *hh = best; *lx = lx0; *lz = lz0;
    return 1;
}

static int flat_spot(Game *game, int *bx, int *bz, int *bh) {
    int best_spread = 1 << 30, x0 = WORLD_WIDTH / 2, z0 = WORLD_DEPTH / 2;
    int h0 = 0;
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
                x0 = x; z0 = z; h0 = hi;
            }
        }
    }
    if (best_spread > 4) return 0;
    *bx = x0; *bz = z0; *bh = h0;
    return 1;
}

static int setup_terrain(Game *game) {
    int hx, hz, hh, lx, lz;
    if (!relief_spot(game, &hx, &hz, &hh, &lx, &lz)) return 0;
    pose(game, (float)hx + 0.5f, (float)hh + 2.0f + PLAYER_EYE_HEIGHT,
         (float)hz + 0.5f, atan2f((float)(lx - hx), (float)(lz - hz)), -0.30f);
    return 1;
}

static int setup_forward(Game *game) {
    int bx, bz, bh;
    if (!flat_spot(game, &bx, &bz, &bh)) return 0;
    pose(game, (float)bx + 0.5f, (float)bh + 1.05f + PLAYER_EYE_HEIGHT,
         (float)bz + 0.5f, 0.0f, -0.16f);
    return 1;
}

static int setup_horizon(Game *game) {
    int hx, hz, hh, lx, lz;
    if (!relief_spot(game, &hx, &hz, &hh, &lx, &lz)) return 0;
    pose(game, (float)hx + 0.5f, (float)hh + 2.0f + PLAYER_EYE_HEIGHT,
         (float)hz + 0.5f, atan2f((float)(lx - hx), (float)(lz - hz)), -0.03f);
    return 1;
}

static int setup_water(Game *game) {
    int best = -1, bx = 0, bz = 0;
    for (int z = 64; z < WORLD_DEPTH - 64; z += 2) {
        for (int x = 64; x < WORLD_WIDTH - 64; x += 2) {
            uint8_t here = BLOCK_AIR, ahead = BLOCK_AIR, side = BLOCK_AIR;
            if (worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x,
                                  WORLD_SEA_LEVEL, z,
                                  &here) != WORLDGEN_OK ||
                worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x,
                                  WORLD_SEA_LEVEL, z + 4,
                                  &ahead) != WORLDGEN_OK ||
                worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x + 4,
                                  WORLD_SEA_LEVEL, z,
                                  &side) != WORLDGEN_OK)
                continue;
            if (here != BLOCK_WATER || ahead != BLOCK_WATER ||
                side != BLOCK_WATER)
                continue;
            const int dx = x - WORLD_WIDTH / 2, dz = z - WORLD_DEPTH / 2;
            const int distance = dx * dx + dz * dz;
            if (best >= 0 && distance >= best) continue;
            best = distance;
            bx = x; bz = z;
        }
    }
    if (best < 0) return 0;
    pose(game, (float)bx + 0.5f, (float)WORLD_SEA_LEVEL + 2.4f,
         (float)bz + 0.5f, 0.0f, -0.22f);
    return 1;
}

/* Eye-level walk-like view (traversal proxy): flat ground, level gaze. */
static int setup_traverse(Game *game) {
    int bx, bz, bh;
    if (!flat_spot(game, &bx, &bz, &bh)) return 0;
    pose(game, (float)bx + 0.5f, (float)bh + 1.05f + PLAYER_EYE_HEIGHT,
         (float)bz + 0.5f, 0.0f, -0.05f);
    return 1;
}

typedef struct {
    const char *name;
    int (*setup)(Game *game);
} Scene;

static const Scene SCENES[] = {
    {"terrain", setup_terrain},
    {"forward", setup_forward},
    {"horizon", setup_horizon},
    {"water", setup_water},
    {"traverse", setup_traverse},
};
#define SCENE_COUNT ((int)(sizeof(SCENES) / sizeof(SCENES[0])))

static const int RESOLUTIONS[] = {120, 96, 88, 80};
#define RES_COUNT ((int)(sizeof(RESOLUTIONS) / sizeof(RESOLUTIONS[0])))

static void drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
}

static void pump(Game *game) {
    const int bx = minenano_floorf(game->x);
    const int bz = minenano_floorf(game->z);
    world_request_window(game->world, bx >> 4, bz >> 4);
    if (game->lod) lod_request_window(game->lod, bx, bz);
    for (int i = 0; i < 4; ++i) {
        if (game_load_progress(game) == WORLD_STEP_READY) break;
    }
    if (game->lod) (void)lod_stream_step(game->lod);
}

static int write_ppm(const char *path, const uint32_t *pixels, int w, int h) {
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    fprintf(file, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; ++i) {
        const uint32_t p = pixels[i];
        const uint8_t rgb[3] = {(uint8_t)(p >> 16), (uint8_t)(p >> 8),
                                (uint8_t)p};
        if (fwrite(rgb, 1, 3, file) != 3) {
            fclose(file);
            return 0;
        }
    }
    fclose(file);
    return 1;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: res_scale_ab <atlas.ppm> [outdir]\n");
        return 2;
    }
    const char *outdir = argc > 2 ? argv[2] : "build/perf-ab/res-scale";
    if (!voxel_renderer_load_atlas(argv[1])) {
        fprintf(stderr, "could not load the texture atlas\n");
        return 3;
    }
#ifdef MINENANO_TESTING
    voxel_renderer_set_low_res_floor(1);
#endif

    Fbdev fb = {0};
    fb.width = OUT_W;
    fb.height = OUT_H;
    fb.pixels = (uint32_t *)calloc((size_t)OUT_W * OUT_H, sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        free(fb.pixels);
        return 5;
    }
    game.day_phase = 0.35f;
    game.settings.render_dist = RENDER_DIST_NORMAL;
    game.main_menu = 0;
    game.world_ready = 1;

    /* Effective config check: apply_render_dist runs inside draw, so draw once
       at 120 first and read back what the renderer really uses. */
    voxel_renderer_set_size(120, 120);
    {
        int bx = WORLD_WIDTH / 2, bz = WORLD_DEPTH / 2;
        int bh = worldgen_surface_height(SEED, MINENANO_WORLDGEN_VERSION, bx,
                                         bz);
        if (bh < 0) bh = WORLD_SEA_LEVEL;
        pose(&game, (float)bx + 0.5f, (float)bh + 1.05f + PLAYER_EYE_HEIGHT,
             (float)bz + 0.5f, 0.0f, -0.16f);
        drain(&game);
        voxel_renderer_draw(&fb, &game);
    }
    {
        int steps = 0, skip = 0;
        float fog = 0.0f, lod = 0.0f;
        voxel_renderer_calibrate_config(&steps, &fog, &lod, &skip);
        fprintf(stderr,
                "effective NORMAL config: steps=%d fog=%.1f lod=%.1f "
                "section_skip=%d (shipping 34/28/28/1)\n",
                steps, (double)fog, (double)lod, skip);
        if (steps != 34 || fog < 27.9f || fog > 28.1f || lod < 27.9f ||
            lod > 28.1f) {
            fprintf(stderr,
                    "CONFIG MISMATCH: not the shipping NORMAL preset; abort\n");
            game_free(&game);
            free(fb.pixels);
            return 6;
        }
    }

    printf("scene,res,pixels,rays,frames,mean_ms,median_ms,p50_ms,p95_ms,p99_ms,"
           "max_ms,lod0_cells,lod1_cells,world_lookups,lod_lookups,section_"
           "skips,lod0_hits,lod1_hits,water_pixels\n");

    /* Per-scene host means at each res (for the controller projection). */
    double host_mean[SCENE_COUNT][RES_COUNT];
    memset(host_mean, 0, sizeof(host_mean));

    for (int s = 0; s < SCENE_COUNT; ++s) {
        float sx = 0.0f, sy = 0.0f, sz = 0.0f, syaw = 0.0f, spitch = 0.0f;
        if (!SCENES[s].setup(&game)) {
            fprintf(stderr, "scene %s: no suitable pose, skipped\n",
                    SCENES[s].name);
            continue;
        }
        sx = game.x; sy = game.y; sz = game.z;
        syaw = game.yaw; spitch = game.pitch;
        drain(&game);
        /* Resident AT the pose before round 1: request explicitly, then drain
           to READY (per-round pumps only advance an already-requested window
           and would leave round 1 measuring a cold cache). */
        world_request_window(game.world, minenano_floorf(game.x) >> 4,
                             minenano_floorf(game.z) >> 4);
        if (game.lod)
            lod_request_window(game.lod, minenano_floorf(game.x),
                               minenano_floorf(game.z));
        drain(&game);

        uint64_t samples[RES_COUNT][MAX_SAMPLES];
        int counts[RES_COUNT];
        memset(counts, 0, sizeof(counts));
        LodStats counters[RES_COUNT];
        memset(counters, 0, sizeof(counters));

        for (int r = 0; r < ROUNDS; ++r) {
            /* Rotate the resolution order per round: no res always pays the
               cold-cache / warmup position. */
            for (int k = 0; k < RES_COUNT; ++k) {
                const int ri = (k + r) % RES_COUNT;
                const int res = RESOLUTIONS[ri];
                pose(&game, sx, sy, sz, syaw, spitch);
                pump(&game);
                voxel_renderer_set_size(res, res);
                if (voxel_renderer_width() != res) {
                    fprintf(stderr,
                            "res %d did not apply (renderer at %d); abort\n",
                            res, voxel_renderer_width());
                    game_free(&game);
                    free(fb.pixels);
                    return 7;
                }
                for (int i = 0; i < WARMUP; ++i)
                    voxel_renderer_draw(&fb, &game);
                for (int i = 0; i < TIMED; ++i) {
                    const uint64_t t0 = now_ns();
                    voxel_renderer_draw(&fb, &game);
                    const uint64_t t1 = now_ns();
                    if (t1 > t0 && counts[ri] < MAX_SAMPLES)
                        samples[ri][counts[ri]++] = t1 - t0;
                }
            }
        }

        for (int ri = 0; ri < RES_COUNT; ++ri) {
            const int res = RESOLUTIONS[ri];
            pose(&game, sx, sy, sz, syaw, spitch);
            pump(&game);
            voxel_renderer_set_size(res, res);
            for (int i = 0; i < 4; ++i)
                voxel_renderer_draw(&fb, &game);
            voxel_renderer_reset_lod_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            voxel_renderer_get_lod_stats(&counters[ri]);

            qsort(samples[ri], (size_t)counts[ri], sizeof(uint64_t),
                  compare_u64);
            double total = 0.0;
            for (int i = 0; i < counts[ri]; ++i)
                total += (double)samples[ri][i];
            const double mean = counts[ri]
                                    ? total / (double)counts[ri] / 1e6
                                    : 0.0;
            host_mean[s][ri] = mean;
            printf("%s,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%llu,%llu,"
                   "%llu,%llu,%llu,%llu,%llu,%llu\n",
                   SCENES[s].name, res, res * res, res * res, counts[ri], mean,
                   percentile_ms(samples[ri], counts[ri], 50.0),
                   percentile_ms(samples[ri], counts[ri], 50.0),
                   percentile_ms(samples[ri], counts[ri], 95.0),
                   percentile_ms(samples[ri], counts[ri], 99.0),
                   percentile_ms(samples[ri], counts[ri], 100.0),
                   (unsigned long long)counters[ri].cells[0],
                   (unsigned long long)counters[ri].cells[1],
                   (unsigned long long)counters[ri].world_lookups,
                   (unsigned long long)counters[ri].lod_lookups,
                   (unsigned long long)counters[ri].section_skips,
                   (unsigned long long)counters[ri].lod0_hit_pixels,
                   (unsigned long long)counters[ri].lod1_hit_pixels,
                   (unsigned long long)counters[ri].water_pixels);
            fflush(stdout);
        }

        /* Visual pairs: one frame per res, upscaled nearest to 240, plus diff
           stats against the 120 frame (the current shipping floor). */
        {
            static uint32_t ref[OUT_W * OUT_H];
            static uint32_t img[OUT_W * OUT_H];
            static uint32_t small[120 * 120];
            for (int ri = 0; ri < RES_COUNT; ++ri) {
                const int res = RESOLUTIONS[ri];
                pose(&game, sx, sy, sz, syaw, spitch);
                pump(&game);
                voxel_renderer_set_size(res, res);
                for (int i = 0; i < 4; ++i)
                    voxel_renderer_draw(&fb, &game);
                /* Re-render into a native buffer: set fb to res temporarily
                   is invasive; instead capture the 240 output (already
                   upscaled by present_scaled + HUD) — the shipped pixels. */
                memcpy(img, fb.pixels, sizeof(img));
                if (ri == 0) memcpy(ref, img, sizeof(ref));
                char path[256];
                snprintf(path, sizeof(path), "%s/%s-%d.ppm", outdir,
                         SCENES[s].name, res);
                if (!write_ppm(path, img, OUT_W, OUT_H))
                    fprintf(stderr, "warn: could not write %s\n", path);
                else
                    fprintf(stderr, "shot %s\n", path);
                if (ri > 0) {
                    uint64_t diff = 0, abs_sum = 0;
                    for (int i = 0; i < OUT_W * OUT_H; ++i) {
                        const uint32_t a = ref[i], b = img[i];
                        const int dr = abs((int)(a >> 16 & 0xff) -
                                           (int)(b >> 16 & 0xff));
                        const int dg = abs((int)(a >> 8 & 0xff) -
                                           (int)(b >> 8 & 0xff));
                        const int db = abs((int)(a & 0xff) - (int)(b & 0xff));
                        if (dr || dg || db) ++diff;
                        abs_sum += (uint64_t)(dr + dg + db);
                    }
                    fprintf(stderr,
                            "visual %s %d vs 120: %.2f%% pixels differ, mean "
                            "abs diff %.2f/765 per pixel\n",
                            SCENES[s].name, res,
                            100.0 * (double)diff / (double)(OUT_W * OUT_H),
                            (double)abs_sum / (double)(OUT_W * OUT_H));
                }
            }
            (void)small;
        }
    }

    /* Controller simulation on the SHARED policy (no duplicated controller):
       per-scene device projection anchored at run_0003 traversal 68.2 ms @120,
       scaled by host ratios to the traverse scene. 600 frames from 240. */
    {
        const double anchor_ms = 68.2;
        const int traverse = SCENE_COUNT - 1; /* "traverse" is last */
        const double traverse120 =
            host_mean[traverse][0] > 0.0 ? host_mean[traverse][0] : 1.0;
        static const struct {
            const char *name;
            double up_s, down_s;
        } policies[] = {
            {"P1-shipping-30fps (32/17ms)", 0.032, 0.017},
            {"P2-budget-25fps (38.4/20.4ms)", 0.0384, 0.0204},
        };
        fprintf(stderr, "\n-- controller simulation (shared adapt_update_on_"
                        "ladder, experimental 9-rung table) --\n");
        fprintf(stderr,
                "anchor: traverse@120 = %.1f ms device (run_0003); other "
                "cells = anchor * host_ratio_to_traverse120\n",
                anchor_ms);
        for (int s = 0; s < SCENE_COUNT; ++s) {
            double scene_cost[RES_COUNT];
            for (int ri = 0; ri < RES_COUNT; ++ri)
                scene_cost[ri] =
                    anchor_ms * host_mean[s][ri] / traverse120;
            for (int p = 0; p < 2; ++p) {
                AdaptState adapt;
                memset(&adapt, 0, sizeof(adapt));
                adapt.index = 0; /* start at 240 like a fresh boot */
                int reversals = 0, last_dir = 0;
                int rung_at_eval[20];
                int evals = 0;
                for (int f = 0; f < 600; ++f) {
                    const int size =
                        adapt_experimental_ladder_size(adapt.index);
                    int ri = 0;
                    for (int q = 0; q < RES_COUNT; ++q)
                        if (RESOLUTIONS[q] == size) { ri = q; break; }
                    /* Nearest rung at/below the size for the cost model. */
                    int samples_before = adapt.samples;
                    int old_size = 0, new_size = 0;
                    double avg_ms = 0.0;
                    const char *reason = NULL;
                    const int stepped = adapt_update_on_ladder(
                        &adapt, scene_cost[ri] / 1000.0, policies[p].up_s,
                        policies[p].down_s, &old_size, &new_size, &avg_ms,
                        &reason, adapt_experimental_ladder,
                        ADAPT_EXPERIMENTAL_STEPS);
                    (void)samples_before;
                    if (stepped) {
                        const int dir = (new_size < old_size) ? -1 : 1;
                        if (last_dir && dir != last_dir) ++reversals;
                        last_dir = dir;
                    }
                    if ((f + 1) % 30 == 0 && evals < 20)
                        rung_at_eval[evals++] = adapt_experimental_ladder_size(
                            adapt.index);
                }
                fprintf(stderr,
                        "sim %s %s: costs(120/96/88/80)=%.1f/%.1f/%.1f/%.1f "
                        "ms -> settle %d, reversals %d, rung@evals:",
                        SCENES[s].name, policies[p].name, scene_cost[0],
                        scene_cost[1], scene_cost[2], scene_cost[3],
                        adapt_experimental_ladder_size(adapt.index),
                        reversals);
                for (int e = 0; e < evals; ++e)
                    fprintf(stderr, " %d", rung_at_eval[e]);
                fprintf(stderr, "\n");
            }
        }
    }

    game_free(&game);
    free(fb.pixels);
    return 0;
}
