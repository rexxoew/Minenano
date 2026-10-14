/* LOD3/LOD4 pure derivation + sampling.
 *
 * LOD3 (8-block, dense majority) and LOD4 (16-block, sparse corners) have
 * no cache: the renderer samples them past the LOD2 window instead of
 * accepting the haze. This proves the derivation contract directly
 * (aggregation, determinism, bounds, seed sensitivity) and the sampling
 * end to end through the real raycaster:
 *   - an LOD3 terrain hit past the parked LOD2 window, with the hit cell
 *     byte-equal to the pure derivation and the distance inside LOD3 range;
 *   - a full-budget LOD3+LOD4 walk over open sky, with exact cell counts
 *     and the haze accepted only after both budgets run out.
 *
 * Usage: test_lod34 <atlas.ppm>
 */

#include "game.h"
#include "lod.h"
#include "lod2.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define VERSION MINENANO_WORLDGEN_VERSION
/* Haze marker (BLOCK_UNLOADED, private to voxel_renderer.c): a sampling hit
   must never be this — the derivation only ever returns real ids or air. */
#define TEST_UNLOADED 255u

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static float eye_for(const Game *game, int bx, int bz) {
    const int h = worldgen_surface_height(game->seed,
                                          MINENANO_WORLDGEN_VERSION, bx, bz);
    const int ground = h < 0 ? WORLD_SEA_LEVEL : h;
    int dh = 20;
    if (ground + dh > WORLD_HEIGHT - 2) dh = 3;
    return (float)ground + (float)dh + 0.5f;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("usage: test_lod34 <atlas.ppm>\n", stderr);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }

    /* --- 1. derivation: dense LOD3 == 8x LOD2 ------------------------- */
    {
        int checked = 0, differ = 0;
        for (int z = 0; z < WORLD_DEPTH - LOD3_CELL; z += 61) {
            for (int x = 0; x < WORLD_WIDTH - LOD3_CELL; x += 53) {
                for (int y = 0; y < WORLD_HEIGHT - LOD3_CELL; y += 11) {
                    uint8_t sub[8];
                    int k = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dz = 0; dz < 2; ++dz)
                            for (int dx = 0; dx < 2; ++dx)
                                sub[k++] = lod2_derive_cell(
                                    SEED, VERSION, x + dx * LOD2_CELL,
                                    y + dy * LOD2_CELL, z + dz * LOD2_CELL);
                    CHECK(lod3_derive_cell(SEED, VERSION, x, y, z) ==
                          lod2_derive_from_lod1(sub));
                    if (lod3_derive_cell(SEED, VERSION, x, y, z) !=
                        lod3_derive_cell(SEED ^ 0x9e3779b9u, VERSION, x, y,
                                         z))
                        ++differ;
                    ++checked;
                }
            }
        }
        (void)fprintf(stderr, "lod3: %d cells, %d differ with seed\n",
                      checked, differ);
        CHECK(checked > 0 && differ > 0);
    }

    /* --- 2. derivation: sparse LOD4 == 8 corners ----------------------- */
    {
        int checked = 0, differ = 0;
        for (int z = 0; z < WORLD_DEPTH - LOD4_CELL; z += 97) {
            for (int x = 0; x < WORLD_WIDTH - LOD4_CELL; x += 89) {
                for (int y = 0; y < WORLD_HEIGHT - LOD4_CELL; y += 13) {
                    uint8_t sub[8];
                    int k = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dz = 0; dz < 2; ++dz)
                            for (int dx = 0; dx < 2; ++dx)
                                sub[k++] = lod2_derive_cell(
                                    SEED, VERSION,
                                    x + dx * (LOD4_CELL - LOD2_CELL),
                                    y + dy * (LOD4_CELL - LOD2_CELL),
                                    z + dz * (LOD4_CELL - LOD2_CELL));
                    CHECK(lod4_derive_cell(SEED, VERSION, x, y, z) ==
                          lod2_derive_from_lod1(sub));
                    if (lod4_derive_cell(SEED, VERSION, x, y, z) !=
                        lod4_derive_cell(SEED ^ 0x9e3779b9u, VERSION, x, y,
                                         z))
                        ++differ;
                    ++checked;
                }
            }
        }
        (void)fprintf(stderr, "lod4: %d cells, %d differ with seed\n",
                      checked, differ);
        CHECK(checked > 0 && differ > 0);
    }

    /* --- 3. bounds: outside reads AIR, never a guess ------------------- */
    {
        CHECK(lod3_derive_cell(SEED, VERSION, -8, 0, 0) == BLOCK_AIR);
        CHECK(lod3_derive_cell(SEED, VERSION, 0, 0, -8) == BLOCK_AIR);
        CHECK(lod3_derive_cell(SEED, VERSION, WORLD_WIDTH - 7, 0, 0) ==
              BLOCK_AIR);
        CHECK(lod3_derive_cell(SEED, VERSION, 0, WORLD_HEIGHT - 7, 0) ==
              BLOCK_AIR);
        CHECK(lod3_derive_cell(SEED, 0xdeadbeefu, 64, 64, 64) == BLOCK_AIR);
        CHECK(lod4_derive_cell(SEED, VERSION, -16, 0, 0) == BLOCK_AIR);
        CHECK(lod4_derive_cell(SEED, VERSION, 0, 0, -16) == BLOCK_AIR);
        CHECK(lod4_derive_cell(SEED, VERSION, WORLD_WIDTH - 15, 0, 0) ==
              BLOCK_AIR);
        CHECK(lod4_derive_cell(SEED, VERSION, 0, WORLD_HEIGHT - 15, 0) ==
              BLOCK_AIR);
        CHECK(lod4_derive_cell(SEED, 0xdeadbeefu, 64, 64, 64) == BLOCK_AIR);
        /* Determinism: same inputs, same bytes. */
        CHECK(lod3_derive_cell(SEED, VERSION, 100, 64, 200) ==
              lod3_derive_cell(SEED, VERSION, 100, 64, 200));
        CHECK(lod4_derive_cell(SEED, VERSION, 96, 64, 192) ==
              lod4_derive_cell(SEED, VERSION, 96, 64, 192));
    }

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        fputs("game_init failed\n", stderr);
        return 5;
    }
    game.main_menu = 0;
    game.world_ready = 1;
    game.day_phase = 0.35f;

    /* Open sky: a huge fog the cap never trips, LOD2 replaced early so the
       pure levels answer, and the LOD2 window parked where the rays below
       never stand (streaming gaps would report haze instead). */
    voxel_renderer_set_ray_budget(300, 2000.0f, 2000.0f);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_column_range_skip(1);
    voxel_renderer_set_lod1_probe_cache(0);
    voxel_renderer_set_lod2_enabled(1);
    voxel_renderer_set_lod2_early_handoff(1);
    voxel_renderer_set_lod2_replacement(1);
    voxel_renderer_set_lod2_replacement_start(24.0f);
    /* LOD3/LOD4 sampling is harness-only (default off): this test turns it
       on the way the future fog extension would. */
    voxel_renderer_set_lod34_enabled(1);
    voxel_renderer_set_lod1_post_fog_cap(1);
    if (!game_set_lod2_enabled(&game, 1) || !game.lod2) {
        fputs("lod2 cache failed\n", stderr);
        return 5;
    }
    lod2_request_window(game.lod2, 800, 800);

    /* --- 4. sampling: an LOD3 terrain hit ------------------------------ */
    {
        game.x = 432.5f;
        game.z = 432.5f;
        game.y = eye_for(&game, 432, 432);
        static const float yaws[4] = {0.0f, 1.5707963f, 3.14159265f,
                                      4.71238898f};
        int hits = 0;
        for (int i = 0; i < 4; ++i) {
            const float rx = sinf(yaws[i]), rz = cosf(yaws[i]);
            uint8_t block = 0;
            int axis = 0, step = 0, hx = 0, hy = 0, hz = 0;
            float dist = 0.0f;
            voxel_renderer_reset_lod34_stats();
            const int hit = voxel_renderer_debug_cast(
                &game, rx, 0.0f, rz, 0, &block, &axis, &step, &dist, &hx,
                &hy, &hz);
            Lod34Stats stats;
            voxel_renderer_get_lod34_stats(&stats);
            if (stats.hits3 == 0) continue;
            /* The hit cell is byte-equal to the pure derivation, inside
               LOD3 range, past the replacement start. */
            CHECK(hit == 1);
            CHECK(block != BLOCK_AIR && block != TEST_UNLOADED);
            CHECK(block == lod3_derive_cell(SEED, VERSION, hx, hy, hz));
            CHECK(dist >= 24.0f && dist < 24.0f + LOD3_MAX_STEPS * LOD3_CELL);
            CHECK(stats.rays3 >= 1);
            (void)fprintf(stderr,
                          "lod3 hit: yaw %.2f block %u dist %.1f cells3 %llu\n",
                          (double)yaws[i], block, (double)dist,
                          (unsigned long long)stats.cells3);
            ++hits;
        }
        CHECK(hits > 0);
    }

    /* --- 5. sampling: a full-budget walk over open sky ----------------- */
    {
        /* Top of the world looking east: nothing above y=120 to stop the
           walk, so LOD3 runs its whole budget in open air and LOD4 walks to
           the world border, where the double budget exhaust accepts the
           haze (never a sky hole on the horizon). */
        game.x = 100.5f;
        game.y = 127.0f;
        game.z = 432.5f;
        uint8_t block = 0;
        int axis = 0, step = 0, hx = 0, hy = 0, hz = 0;
        float dist = 0.0f;
        voxel_renderer_reset_lod34_stats();
        const int hit = voxel_renderer_debug_cast(&game, 1.0f, 0.0f, 0.0f, 0,
                                                  &block, &axis, &step,
                                                  &dist, &hx, &hy, &hz);
        Lod34Stats stats;
        voxel_renderer_get_lod34_stats(&stats);
        (void)fprintf(stderr,
                      "sky walk: hit %d block %u dist %.1f "
                      "rays3/4 %llu/%llu cells3/4 %llu/%llu hits3/4 %llu/%llu\n",
                      hit, block, (double)dist,
                      (unsigned long long)stats.rays3,
                      (unsigned long long)stats.rays4,
                      (unsigned long long)stats.cells3,
                      (unsigned long long)stats.cells4,
                      (unsigned long long)stats.hits3,
                      (unsigned long long)stats.hits4);
        CHECK(stats.rays3 == 1);
        CHECK(stats.cells3 == LOD3_MAX_STEPS);
        CHECK(stats.hits3 == 0);
        CHECK(stats.rays4 == 1);
        CHECK(stats.cells4 == LOD4_MAX_STEPS);
        CHECK(stats.hits4 == 0);
        /* The pixel stays the LOD1 gap haze (the caller restores it when
           the continuation reports UNLOADED): the stats above are the proof
           the chained walk ran, accepted only after both budgets ran out. */
        CHECK(hit == 1);
        CHECK(block == TEST_UNLOADED);
        CHECK(dist < 8.0f);
    }

    (void)puts("all LOD3/LOD4 checks passed");
    return 0;
}
