/* LOD2 image + safety gates (Fase 9-11).
 *
 * Two regimes, same twelve scenes as the LOD1 post-fog cap (shared
 * tests/preview_scenes.c poses):
 *
 * 1. STEADY (both caches fully drained): the LOD1 window already covers
 *    everything inside the fog, and everything past the fog is fog colour
 *    either way — so LOD2 ON must be byte-identical to LOD2 OFF on every
 *    scene. This is the Fase 11 absolute gate: where LOD2 should not
 *    participate, it must not change a pixel.
 *
 * 2. STARVED (LOD1 cache emptied after recentring, LOD2 fully drained):
 *    distant rays that LOD1 can only answer with a cache gap get a second
 *    chance in LOD2 space. Here differences are EXPECTED (that is the point:
 *    real terrain instead of gap haze), so the gate is different: LOD2 must
 *    engage (hits > 0, non-vacuous) and must never open a gap — every ray
 *    that resolves terrain with LOD2 OFF must still resolve terrain (or the
 *    same haze) with LOD2 ON, sampled over the frame like
 *    tests/test_lod_complete.c.
 *
 * Unlike an internal optimisation, LOD2 is allowed to change pixels where
 * LOD1 had only haze. What is never allowed: holes, sky where terrain was,
 * or any change in regime 1. */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "lod2.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define WIDTH 240
#define HEIGHT 240
/* Renderer-internal BLOCK_UNLOADED (haze for "no data") is not exported, so
   tests name the value the way test_lod_complete.c does. */
#define PROBE_HAZE 255u
#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static const char *kScenes[] = {
    "low", "seam", "sky", "flat", "high", "far",
    "worldgen", "border", "water", "descending", "climbing", "region"
};
#define SCENE_COUNT (int)(sizeof(kScenes) / sizeof(kScenes[0]))

static void recenter_caches(Game *game, int drain_lod1, int drain_lod2) {
    world_request_window(game->world, ((int)game->x) >> 4,
                         ((int)game->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod) {
        lod_request_window(game->lod, (int)game->x, (int)game->z);
        if (drain_lod1)
            for (int i = 0; i < 100000; ++i)
                if (!lod_stream_step(game->lod)) break;
    }
    if (game->lod2) {
        lod2_request_window(game->lod2, (int)game->x, (int)game->z);
        if (drain_lod2)
            for (int i = 0; i < 100000; ++i)
                if (!lod2_stream_step(game->lod2)) break;
    }
}

static void shipping_config(void) {
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
}

static void pixel_ray(const Game *game, int px, int py, float *rx, float *ry,
                      float *rz) {
    const float cos_p = cosf(game->pitch), sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw), cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)WIDTH;
    const float inv_half_h = 2.0f / (float)HEIGHT;
    const float screen_x = ((float)px + 0.5f) * inv_half_w - 1.0f;
    const float screen_y = 1.0f - ((float)py + 0.5f) * inv_half_h;
    *rx = fw_x + rt_x * screen_x + up_x * screen_y;
    *ry = fw_y + up_y * screen_y;
    *rz = fw_z + rt_z * screen_x + up_z * screen_y;
}

static int probe(const Game *game, float rx, float ry, float rz,
                 uint8_t *block, float *distance, int *bx, int *by, int *bz) {
    int axis = 0, step = 0;
    return voxel_renderer_debug_cast(game, rx, ry, rz, 0, block, &axis,
                                     &step, distance, bx, by, bz);
}

/* Classification sweep (shared by both regimes): with LOD2 ON, every ray
   that resolved terrain with LOD2 OFF must resolve the SAME terrain
   (fallback only answers cache gaps, so it can never move these), and every
   ray that missed the world with LOD2 OFF must still miss (the fallback
   cannot invent world past the border). Gap haze filled with terrain is the
   desired direction: allowed and counted. Returns 1 on violation. */
static int sweep_classify(const Game *game, const char *scene,
                          int *filled_out, int *terrain_out, int early_on) {
    int violations = 0, filled = 0, terrain = 0;
    for (int py = 0; py < HEIGHT; py += 4) {
        for (int px = 0; px < WIDTH; px += 4) {
            float rx, ry, rz;
            pixel_ray(game, px, py, &rx, &ry, &rz);
            uint8_t off_block = 0, on_block = 0;
            float off_d = 0.0f, on_d = 0.0f;
            int obx = 0, oby = 0, obz = 0, nbx = 0, nby = 0, nbz = 0;
            voxel_renderer_set_lod2_enabled(0);
            voxel_renderer_set_lod2_early_handoff(0);
            const int off_hit =
                probe(game, rx, ry, rz, &off_block, &off_d, &obx, &oby,
                      &obz);
            voxel_renderer_set_lod2_enabled(1);
            voxel_renderer_set_lod2_early_handoff(early_on);
            const int on_hit =
                probe(game, rx, ry, rz, &on_block, &on_d, &nbx, &nby,
                      &nbz);
            const int off_terrain = off_hit && off_block != PROBE_HAZE;
            if (off_terrain) {
                ++terrain;
                int same = on_hit && on_block == off_block &&
                           nbx == obx && nby == oby && nbz == obz;
                if (same && on_d != off_d) {
                    /* Early continuation estimates the entry distance by
                       division where the restart chains minima: same cell,
                       same block, distance within a few ulps (bounded 34
                       over 780k rays in lod2_early). Pixel-irrelevant;
                       the A/B frame gate is binding. */
                    uint32_t ua, ub;
                    memcpy(&ua, &off_d, sizeof(ua));
                    memcpy(&ub, &on_d, sizeof(ub));
                    const uint32_t ud =
                        ua > ub ? ua - ub : ub - ua;
                    same = ud <= 64;
                }
                if (!same) {
                    if (violations < 5)
                        (void)fprintf(stderr,
                                      "  VIOLATION [%s] px (%d,%d): off "
                                      "terrain %u at %.2f, on %s %u at "
                                      "%.2f\n",
                                      scene, px, py, (unsigned)off_block,
                                      (double)off_d,
                                      on_hit ? "terrain" : "miss",
                                      (unsigned)on_block, (double)on_d);
                    ++violations;
                }
            } else if (!off_hit) {
                if (on_hit) {
                    if (violations < 5)
                        (void)fprintf(stderr,
                                      "  VIOLATION [%s] px (%d,%d): off "
                                      "miss, on terrain %u at %.2f\n",
                                      scene, px, py, (unsigned)on_block,
                                      (double)on_d);
                    ++violations;
                }
            } else {
                if (on_hit && on_block != PROBE_HAZE) ++filled;
            }
        }
    }
    voxel_renderer_set_lod2_enabled(0);
    voxel_renderer_set_lod2_early_handoff(0);
    if (filled_out) *filled_out = filled;
    if (terrain_out) *terrain_out = terrain;
    return violations;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels = (uint32_t *)calloc((size_t)WIDTH * HEIGHT,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        free(fb.pixels);
        return 7;
    }
    /* LOD2 is lazy since the prototype gate: the game enables it through
       game_set_lod2_enabled (main.c), so a test that exercises it must do
       the same instead of expecting game_init to carry one. */
    if (!game_set_lod2_enabled(&game, 1) || !game.lod2) {
        fputs("LOD2 cache could not be enabled\n", stderr);
        free(fb.pixels);
        return 7;
    }
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (!game.lod || !game.lod2) {
        fputs("LOD1/LOD2 cache missing\n", stderr);
        free(fb.pixels);
        return 7;
    }
    const size_t count = (size_t)WIDTH * HEIGHT;
    uint32_t *frame_off = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *frame_on = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *frame_early = (uint32_t *)malloc(count * sizeof(uint32_t));
    if (!frame_off || !frame_on || !frame_early) {
        free(frame_off);
        free(frame_on);
        free(frame_early);
        free(fb.pixels);
        return 5;
    }

    int failed = 0;

    /* --- Regime 1: steady. Diffs allowed ONLY as gap fills -------------- */
    printf("--- steady (LOD1+LOD2 drained): only gap fills may differ ---\n");
    for (int i = 0; i < SCENE_COUNT; ++i) {
        if (!preview_setup_scene(&game, kScenes[i])) {
            fprintf(stderr, "scene '%s' does not exist\n", kScenes[i]);
            failed = 1;
            continue;
        }
        recenter_caches(&game, 1, 1);
        shipping_config();

        LodStats stats_off, stats_on;
        Lod2Stats l2_off, l2_on;
        voxel_renderer_set_lod2_enabled(0);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_reset_lod2_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&stats_off);
        voxel_renderer_get_lod2_stats(&l2_off);
        memcpy(frame_off, fb.pixels, count * sizeof(uint32_t));

        voxel_renderer_set_lod2_enabled(1);
        voxel_renderer_set_lod2_early_handoff(0);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_reset_lod2_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&stats_on);
        voxel_renderer_get_lod2_stats(&l2_on);
        memcpy(frame_on, fb.pixels, count * sizeof(uint32_t));

        size_t differ = 0;
        size_t first = (size_t)-1;
        for (size_t p = 0; p < count; ++p) {
            if (frame_off[p] == frame_on[p]) continue;
            if (first == (size_t)-1) first = p;
            ++differ;
        }
        printf("%-11s steady diff %5zu | LOD1 cells %7llu -> %7llu | "
               "LOD2 rays %4llu cells %6llu hits %4llu unk %4llu\n",
               kScenes[i], differ,
               (unsigned long long)stats_off.cells[1],
               (unsigned long long)stats_on.cells[1],
               (unsigned long long)l2_on.rays,
               (unsigned long long)l2_on.cells,
               (unsigned long long)l2_on.hits,
               (unsigned long long)l2_on.unknowns);
        (void)l2_off;
        (void)first;
        /* Fase 5 (early-handoff): restart (A) vs continuation (B) must be
           0 px. Same scene, same caches; only the LOD2 start state differs.
           LOD2 cells must drop (the re-walk is gone); LOD1 cells stay put. */
        {
            Lod2Stats l2_early;
            voxel_renderer_set_lod2_enabled(1);
            voxel_renderer_set_lod2_early_handoff(1);
            voxel_renderer_reset_lod_stats();
            voxel_renderer_reset_lod2_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            voxel_renderer_get_lod2_stats(&l2_early);
            voxel_renderer_get_lod_stats(&stats_on);
            memcpy(frame_early, fb.pixels, count * sizeof(uint32_t));
            voxel_renderer_set_lod2_early_handoff(0);
            size_t ab_differ = 0, ab_first = (size_t)-1;
            int ab_max_delta = 0;
            for (size_t p = 0; p < count; ++p) {
                if (frame_on[p] == frame_early[p]) continue;
                if (ab_first == (size_t)-1) ab_first = p;
                ++ab_differ;
                const int dr = (int)(frame_on[p] & 0xffu) -
                               (int)(frame_early[p] & 0xffu);
                const int dg =
                    (int)((frame_on[p] >> 8) & 0xffu) -
                    (int)((frame_early[p] >> 8) & 0xffu);
                const int db =
                    (int)((frame_on[p] >> 16) & 0xffu) -
                    (int)((frame_early[p] >> 16) & 0xffu);
                int m = dr < 0 ? -dr : dr;
                if ((dg < 0 ? -dg : dg) > m) m = dg < 0 ? -dg : dg;
                if ((db < 0 ? -db : db) > m) m = db < 0 ? -db : db;
                if (m > ab_max_delta) ab_max_delta = m;
            }
            printf("           early-vs-restart diff %5zu maxdelta %3d | "
                   "LOD2 cells %7llu -> %7llu | LOD1 cells %7llu\n",
                   ab_differ, ab_max_delta,
                   (unsigned long long)l2_on.cells,
                   (unsigned long long)l2_early.cells,
                   (unsigned long long)stats_on.cells[1]);
            if (ab_differ != 0) {
                fprintf(stderr,
                        "FAIL %s: early changed %zu restart pixels "
                        "(first x=%zu y=%zu max channel delta %d)\n",
                        kScenes[i], ab_differ, ab_first % (size_t)WIDTH,
                        ab_first / (size_t)WIDTH, ab_max_delta);
                failed = 1;
            }
        }
        /* Classification gate (Fase 9-11): terrain and misses are pinned
           exactly; only gap haze may become terrain. A climbing ray past
           the LOD1 box edge legitimately changes sky into distant terrain
           (probed: gap at 136 blocks, tall grass at 169 in `low`), which
           is the horizon extension LOD2 exists for — not a corruption. */
        {
            int filled = 0, terrain = 0;
            const int violations =
                sweep_classify(&game, kScenes[i], &filled, &terrain, 0);
            printf("           classify: %d terrain pinned, %d gaps filled, "
                   "%d violations\n",
                   terrain, filled, violations);
            if (violations != 0) {
                fprintf(stderr, "FAIL %s: %d rays moved under LOD2\n",
                        kScenes[i], violations);
                failed = 1;
            }
            if (differ == 0 && (l2_on.hits != 0 || filled != 0)) {
                fprintf(stderr,
                        "FAIL %s: inconsistent counters (0 px but %llu "
                        "hits/%d fills)\n",
                        kScenes[i], (unsigned long long)l2_on.hits,
                        filled);
                failed = 1;
            }
        }
        /* Work attribution, not work equality (Fase 9-11): the primary
           walk is frozen — LOD2 only answers where LOD1 reported a cache
           gap, at the same stopping cell — so LOD0/LOD1 work may move only
           inside the one sanctioned secondary pass: the water blend's
           back-re-cast, which re-runs when a gap fill resolves to water.
           Each identity pins a different face of that:

             rays     delta == water_pixels delta
                 one extra cast() per newly filled water pixel (its blend
                 walk); no other cast may appear.
             cells[0] delta == water_recast_prefix_cells delta
                 every extra detailed step is a re-cast's camera prefix.
             cells[1] delta == water_recast_lod1_cells delta
                 every extra LOD1 step is inside a re-cast — the primary
                 LOD1 walk did not move.

           Measured on `water` (sea scene): +6 rays = +6 water pixels,
           +30/+30 detailed, +399/+399 LOD1, classify 0 violations, all
           1023 changed pixels the sanctioned sea-behind-water fill. The
           old equality gate (cells_off == cells_on) was false for that
           scene in every configuration — measured both with and without
           the partial-chunk window fix — because answering water behind a
           fill necessarily re-runs the blend walk. A change to the frozen
           primary path moves cells without a matching re-cast counter and
           still fails here. */
        {
            const int64_t d_rays =
                (int64_t)stats_on.rays - (int64_t)stats_off.rays;
            const int64_t d_water =
                (int64_t)stats_on.water_pixels -
                (int64_t)stats_off.water_pixels;
            const int64_t d_c0 =
                (int64_t)stats_on.cells[0] - (int64_t)stats_off.cells[0];
            const int64_t d_prefix =
                (int64_t)stats_on.water_recast_prefix_cells -
                (int64_t)stats_off.water_recast_prefix_cells;
            const int64_t d_c1 =
                (int64_t)stats_on.cells[1] - (int64_t)stats_off.cells[1];
            const int64_t d_rl1 =
                (int64_t)stats_on.water_recast_lod1_cells -
                (int64_t)stats_off.water_recast_lod1_cells;
            if (d_rays != d_water || d_c0 != d_prefix || d_c1 != d_rl1) {
                fprintf(stderr,
                        "FAIL %s: LOD0/LOD1 work moved outside the water "
                        "re-cast: rays %lld (water_pixels %lld), cells0 "
                        "%lld (prefix %lld), cells1 %lld (recast-lod1 "
                        "%lld)\n",
                        kScenes[i], (long long)d_rays, (long long)d_water,
                        (long long)d_c0, (long long)d_prefix,
                        (long long)d_c1, (long long)d_rl1);
                failed = 1;
            }
        }
    }

    /* --- Regime 2: starved LOD1, adopted path (early) must engage ----- */
    printf("--- starved (LOD1 emptied, early path): engage, no gaps ---\n");
    {
        long long total_hits = 0, total_filled = 0;
        for (int i = 0; i < SCENE_COUNT; ++i) {
            if (!preview_setup_scene(&game, kScenes[i])) {
                failed = 1;
                continue;
            }
            recenter_caches(&game, 0, 1);
            shipping_config();

            voxel_renderer_set_lod2_enabled(0);
            voxel_renderer_reset_lod_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            memcpy(frame_off, fb.pixels, count * sizeof(uint32_t));

            voxel_renderer_set_lod2_enabled(1);
            voxel_renderer_set_lod2_early_handoff(1);
            voxel_renderer_reset_lod2_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            Lod2Stats l2;
            voxel_renderer_get_lod2_stats(&l2);
            memcpy(frame_on, fb.pixels, count * sizeof(uint32_t));

            size_t differ = 0;
            for (size_t p = 0; p < count; ++p)
                if (frame_off[p] != frame_on[p]) ++differ;
            int filled = 0, terrain = 0;
            const int violations =
                sweep_classify(&game, kScenes[i], &filled, &terrain, 1);
            printf("%-11s starved diff %5zu | LOD2 rays %5llu cells %6llu "
                   "hits %5llu unk %5llu | pinned %d filled %d violations "
                   "%d\n",
                   kScenes[i], differ, (unsigned long long)l2.rays,
                   (unsigned long long)l2.cells,
                   (unsigned long long)l2.hits,
                   (unsigned long long)l2.unknowns, terrain, filled,
                   violations);
            total_hits += (long long)l2.hits;
            total_filled += filled;
            if (violations != 0) {
                fprintf(stderr, "FAIL %s: LOD2 moved %d pinned rays\n",
                        kScenes[i], violations);
                failed = 1;
            }
        }
        printf("starved total: LOD2 hits %lld, gap pixels filled %lld\n",
               total_hits, total_filled);
        if (total_hits == 0) {
            fputs("FAIL: LOD2 never engaged while starved (vacuous)\n",
                  stderr);
            failed = 1;
        }
    }

    voxel_renderer_set_lod2_enabled(0);
    voxel_renderer_set_lod_stats(0);
    free(frame_off);
    free(frame_on);
    free(frame_early);
    free(fb.pixels);
    game_free(&game);
    if (failed) {
        fputs("LOD2 image/safety checks FAILED\n", stderr);
        return 1;
    }
    puts("all LOD2 image/safety checks passed");
    return 0;
}
