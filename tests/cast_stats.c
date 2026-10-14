/* Cast-work census (Cycle 3, Experiment A, harness only).
 *
 * One frame per scene at 120/NORMAL (shipping 34/28/28), fb 240 output,
 * HUD on, mobs off, seed 0x51ed2701, day 0.35. Dumps the testing-only
 * LodStats split the shipping loop never reads: where the walk spends its
 * iterations (air/water/solid, near/far, inband/outband/edge), what the
 * adopted skips actually remove (section skips, entry saves, vertical,
 * column-range pools), the ray-step histogram (cells/ray distribution),
 * water re-cast decomposition, shade-detail timers (AO/tex/tint/core/haze
 * on 1 px in 64), sky time, and the occupancy-cache invariant (occ_stale).
 *
 * Purpose: separate DDA steps from effective world queries from shading, so
 * the next intervention (if any) targets the measured term. Not a gate.
 *
 * Build:
 *   zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING
 *     -I include -I src/game -I src/renderer tests/cast_stats.c
 *     src/game/shapes.c src/game/game.c src/game/save.c src/game/world.c
 *     src/game/region_store.c src/game/worldgen.c src/game/lod.c
 *     src/game/lod2.c src/game/mobs.c src/game/farming.c src/game/world_sim.c
 *     src/game/calib.c src/renderer/sky.c src/renderer/voxel_renderer.c
 *     src/renderer/mob_model.c -lm -o build/perf-ab/cast-stats.exe
 *
 * Usage:
 *   cast_stats <atlas.ppm>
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

static void drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
}

static void dump(const char *scene, const LodStats *s) {
    const uint64_t cells = s->cells[0] + s->cells[1];
    printf("== %s ==\n", scene);
    printf("rays=%llu lod0_cells=%llu lod1_cells=%llu cells_total=%llu "
           "cells_per_ray=%.2f\n",
           (unsigned long long)s->rays, (unsigned long long)s->cells[0],
           (unsigned long long)s->cells[1], (unsigned long long)cells,
           s->rays ? (double)cells / (double)s->rays : 0.0);
    printf("air=%llu water=%llu solid=%llu cutout_tests=%llu\n",
           (unsigned long long)s->lod0_cells_air,
           (unsigned long long)s->lod0_cells_water,
           (unsigned long long)s->lod0_cells_solid,
           (unsigned long long)s->lod0_cutout_tests);
    printf("near=%llu far=%llu inband=%llu outband=%llu edge=%llu "
           "colrange_singles=%llu\n",
           (unsigned long long)s->lod0_cells_near,
           (unsigned long long)s->lod0_cells_far,
           (unsigned long long)s->lod0_air_inband,
           (unsigned long long)s->lod0_air_outband,
           (unsigned long long)s->lod0_air_edge,
           (unsigned long long)s->colrange_singles);
    printf("world_lookups=%llu lod_lookups=%llu section_skips=%llu "
           "(lod1 %llu) cache_hits=%llu cache_misses=%llu\n",
           (unsigned long long)s->world_lookups,
           (unsigned long long)s->lod_lookups,
           (unsigned long long)s->section_skips,
           (unsigned long long)s->section_skips_lod1,
           (unsigned long long)s->lod_cache_hits,
           (unsigned long long)s->lod_cache_misses);
    printf("skip_pool=%llu skip_empty_pool=%llu lod1_rays=%llu "
           "lod1_unknown=%llu lod1_budget=%llu lod1_fog_steps=%llu "
           "(up %llu/down %llu) cap_stops=%llu\n",
           (unsigned long long)s->skip_pool,
           (unsigned long long)s->skip_empty_pool,
           (unsigned long long)s->lod1_rays,
           (unsigned long long)s->lod1_unknown,
           (unsigned long long)s->lod1_budget,
           (unsigned long long)s->lod1_fog_steps,
           (unsigned long long)s->lod1_fog_steps_up,
           (unsigned long long)s->lod1_fog_steps_down,
           (unsigned long long)s->lod1_cap_stops);
    printf("entry: sections=%llu fallbacks=%llu cells_saved=%llu | "
           "vertical: skips=%llu pool=%llu | colrange: pool=%llu hits=%llu "
           "skips=%llu saved=%llu len_max=%u | occ_stale=%llu\n",
           (unsigned long long)s->section_entries,
           (unsigned long long)s->entry_fallbacks,
           (unsigned long long)s->entry_cells_saved,
           (unsigned long long)s->vertical_skips,
           (unsigned long long)s->vertical_pool,
           (unsigned long long)s->colrange_pool,
           (unsigned long long)s->colrange_hits,
           (unsigned long long)s->colrange_skips,
           (unsigned long long)s->colrange_cells_saved, s->colrange_len_max,
           (unsigned long long)s->occ_stale);
    printf("hits: lod0_px=%llu lod1_px=%llu haze(shade)=%llu "
           "sh_tex=%llu sh_flat=%llu sh_haze=%llu sh_water=%llu "
           "sh_near=%llu sh_far=%llu\n",
           (unsigned long long)s->lod0_hit_pixels,
           (unsigned long long)s->lod1_hit_pixels, (unsigned long long)s->sh_haze,
           (unsigned long long)s->sh_tex, (unsigned long long)s->sh_flat,
           (unsigned long long)s->sh_haze, (unsigned long long)s->sh_water,
           (unsigned long long)s->sh_near, (unsigned long long)s->sh_far);
    printf("shade_detail_n=%llu ao_calls=%llu probes=%llu tint_eval=%llu "
           "tint_applied=%llu blend=%llu resolves=%llu "
           "colreuse_ao=%llu colreuse_biome=%llu\n",
           (unsigned long long)s->sh_detail_n,
           (unsigned long long)s->sh_ao, (unsigned long long)s->sh_probes,
           (unsigned long long)s->sh_tint_eval,
           (unsigned long long)s->sh_tint_applied,
           (unsigned long long)s->sh_blend, (unsigned long long)s->sh_resolves,
           (unsigned long long)s->colreuse_ao,
           (unsigned long long)s->colreuse_biome);
    printf("water: pixels=%llu recast_cells=%llu prefix=%llu skips=%llu "
           "empty=%llu inside=%llu behind=%llu back_sky=%llu near=%llu "
           "deep=%llu lod1_cells=%llu\n",
           (unsigned long long)s->water_pixels,
           (unsigned long long)s->water_recast_cells,
           (unsigned long long)s->water_recast_prefix_cells,
           (unsigned long long)s->water_recast_skips,
           (unsigned long long)s->water_recast_empty_cells,
           (unsigned long long)s->water_recast_inside_cells,
           (unsigned long long)s->water_recast_behind_cells,
           (unsigned long long)s->water_back_sky,
           (unsigned long long)s->water_back_near,
           (unsigned long long)s->water_back_deep,
           (unsigned long long)s->water_recast_lod1_cells);
    printf("ns: cast=%llu cast_lod1=%llu shade=%llu sky=%llu "
           "(samples %llu) water_recast=%llu\n",
           (unsigned long long)s->ns_cast,
           (unsigned long long)s->ns_cast_lod1, (unsigned long long)s->ns_shade,
           (unsigned long long)s->ns_sky, (unsigned long long)s->sky_samples,
           (unsigned long long)s->ns_water_recast);
    printf("shade_detail_ns: ao=%llu tex=%llu tint=%llu core=%llu haze=%llu "
           "(n=%llu tex_n=%llu tint_n=%llu haze_n=%llu)\n",
           (unsigned long long)s->ns_sh_ao, (unsigned long long)s->ns_sh_tex,
           (unsigned long long)s->ns_sh_tint,
           (unsigned long long)s->ns_sh_core,
           (unsigned long long)s->ns_sh_haze,
           (unsigned long long)s->sh_detail_n,
           (unsigned long long)s->sh_detail_tex,
           (unsigned long long)s->sh_detail_tint,
           (unsigned long long)s->sh_detail_haze);
    printf("miss: init=%llu world=%llu budget=%llu lod1=%llu "
           "ray_steps_max=%u\n",
           (unsigned long long)s->miss_init,
           (unsigned long long)s->miss_world,
           (unsigned long long)s->miss_budget,
           (unsigned long long)s->miss_lod1, s->ray_steps_max);
    printf("ray_steps_hist[exact 0..8,16,24,32,64+]:");
    for (int i = 0; i <= 8; ++i) printf(" %u", s->ray_steps_hist[i]);
    printf(" |16:%u 24:%u 32:%u 64+:%u\n", s->ray_steps_hist[16],
           s->ray_steps_hist[24], s->ray_steps_hist[32],
           s->ray_steps_hist[64]);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: cast_stats <atlas.ppm>\n");
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        fprintf(stderr, "could not load the texture atlas\n");
        return 3;
    }
    voxel_renderer_set_size(120, 120);

    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc((size_t)240 * 240, sizeof(uint32_t));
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

    voxel_renderer_set_lod_stats(1);
    voxel_renderer_set_shade_detail(1);
    voxel_renderer_set_occ_check(1);

    for (int s = 0; s < SCENE_COUNT; ++s) {
        if (!SCENES[s].setup(&game)) {
            fprintf(stderr, "scene %s: no pose, skipped\n", SCENES[s].name);
            continue;
        }
        drain(&game);
        /* The window must be resident AT the pose: request it explicitly,
           then drain to READY (drain alone only finishes what was already
           requested, e.g. the spawn window). */
        world_request_window(game.world, minenano_floorf(game.x) >> 4,
                             minenano_floorf(game.z) >> 4);
        if (game.lod)
            lod_request_window(game.lod, minenano_floorf(game.x),
                               minenano_floorf(game.z));
        drain(&game);
        for (int i = 0; i < 4; ++i) voxel_renderer_draw(&fb, &game);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_draw(&fb, &game);
        LodStats st;
        memset(&st, 0, sizeof(st));
        voxel_renderer_get_lod_stats(&st);
        dump(SCENES[s].name, &st);
    }

    voxel_renderer_set_lod_stats(0);
    voxel_renderer_set_shade_detail(0);
    voxel_renderer_set_occ_check(0);
    game_free(&game);
    free(fb.pixels);
    return 0;
}
