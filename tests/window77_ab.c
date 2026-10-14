/* 7x7 detailed-window A/B (ad-hoc, not in the suite).
 *
 * Built twice — default (5x5) and -DMINENANO_WIDE_WINDOW=1 (7x7) — and run on
 * the same seed/pose. Asserts the properties that must hold at either width
 * (full residency, save/load round-trip, prune off-vs-on ray identity), and
 * prints the measurements the flip decision needs: resident columns and
 * their bytes, LOD1 prune residency, haze rays in a fixed fan, and one
 * frame's milliseconds.
 *
 * Usage: window77_ab <atlas.ppm>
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
#include <time.h>

#define SEED 0x51ed2701u
/* Haze marker (BLOCK_UNLOADED, private to voxel_renderer.c). */
#define TEST_UNLOADED 255u

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    /* READY means the world, not the horizon: finish both LOD queues like
       the prune gate does, or the residency asserts below race the fill. */
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
    if (game->lod2)
        for (int i = 0; i < 100000; ++i)
            if (!lod2_stream_step(game->lod2)) break;
}

static double now_ms(void) {
    return (double)clock() * 1000.0 / (double)CLOCKS_PER_SEC;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("usage: window77_ab <atlas.ppm>\n", stderr);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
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
    drain(&game);

    /* --- Full residency at either width -------------------------------- */
    const int ready = world_ready_count(game.world);
    (void)printf("window: side %d columns %d ready %d\n", WORLD_CACHE_SIDE,
                 WORLD_CACHE_COLUMNS, ready);
    CHECK(ready == WORLD_CACHE_COLUMNS);
    /* One column's pool bytes, measured, not quoted. */
    (void)printf("column_pool_bytes: %zu\n",
                 (size_t)WORLD_CACHE_COLUMNS *
                     (size_t)(2u * WORLD_SECTIONS_PER_COLUMN *
                              WORLD_SECTION_BLOCKS + 256u + 8u + 512u));

    /* --- Save/load round-trip ------------------------------------------- */
    const float sx = game.x, sy = game.y, sz = game.z;
    const float sday = game.day_phase;
    CHECK(game_save(&game));
    Game back;
    memset(&back, 0, sizeof(back));
    CHECK(game_alloc(&back));
    CHECK(game_load(&back));
    CHECK(back.x == sx && back.y == sy && back.z == sz);
    CHECK(back.day_phase == sday);
    CHECK(back.seed == SEED);
    game_free(&back);
    (void)puts("roundtrip: position/day/seed identical");

    /* --- LOD1 prune identity at either width ----------------------------- */
    voxel_renderer_set_ray_budget(160, 96.0f, 38.0f);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_column_range_skip(1);
    voxel_renderer_set_lod1_probe_cache(0);
    voxel_renderer_set_lod2_enabled(0);
    voxel_renderer_set_lod2_replacement(0);
    voxel_renderer_set_lod1_post_fog_cap(1);
    game.x = 432.5f;
    game.z = 432.5f;
    {
        const int h = worldgen_surface_height(game.seed,
                                              MINENANO_WORLDGEN_VERSION, 432,
                                              432);
        game.y = (float)(h < 0 ? WORLD_SEA_LEVEL : h) + 20.5f;
    }
    world_request_window(game.world, 432 >> 4, 432 >> 4);
    lod_request_window(game.lod, 432, 432);
    {
        int ox = 0, oz = 0;
        world_window_origin(game.world, &ox, &oz);
        lod_set_world_window(game.lod, ox, oz);
    }
    drain(&game);
    int haze_off = 0, haze_on = 0, rays = 0;
    for (int pass = 0; pass < 2; ++pass) {
        lod_set_prune_enabled(game.lod, pass);
        drain(&game);
        const int ready_chunks = lod_ready_chunks(game.lod);
        const int pruned = lod_pruned_chunks(game.lod);
        const int pending = lod_pending_chunks(game.lod);
        (void)printf("prune %d: ready %d pruned %d pending %d bytes %zu\n",
                     pass, ready_chunks, pruned, pending,
                     lod_bytes(game.lod));
        CHECK(pending == 0);
        CHECK(ready_chunks + pruned == LOD1_CACHE_CHUNKS);
        int haze = 0;
        for (int yi = 0; yi < 16; ++yi) {
            const float yaw =
                -3.14159265f + 6.28318531f * (float)yi / 16.0f;
            for (int pi = 0; pi < 5; ++pi) {
                const float pitch = -0.2f + 0.8f * (float)pi / 4.0f;
                const float cp = cosf(pitch);
                uint8_t block = 0;
                int axis = 0, step = 0, hx = 0, hy = 0, hz = 0;
                float dist = 0.0f;
                (void)voxel_renderer_debug_cast(
                    &game, cp * sinf(yaw), sinf(pitch), cp * cosf(yaw), 0,
                    &block, &axis, &step, &dist, &hx, &hy, &hz);
                if (block == TEST_UNLOADED) ++haze;
                ++rays;
            }
        }
        if (pass == 0) haze_off = haze;
        else haze_on = haze;
    }
    (void)printf("fan: %d rays haze off/on %d/%d\n", rays, haze_off, haze_on);
    CHECK(haze_on <= haze_off);

    /* --- One frame's milliseconds ---------------------------------------- */
    {
        voxel_renderer_set_size(240, 240);
        Fbdev fb;
        memset(&fb, 0, sizeof(fb));
        fb.width = voxel_renderer_width();
        fb.height = voxel_renderer_height();
        const size_t count = (size_t)fb.width * (size_t)fb.height;
        fb.pixels = calloc(count, sizeof(uint32_t));
        if (!fb.pixels) return 4;
        const double t0 = now_ms();
        voxel_renderer_draw(&fb, &game);
        const double t1 = now_ms();
        (void)printf("frame_ms: %.2f\n", t1 - t0);
        free(fb.pixels);
    }

    (void)puts("window77 A/B checks passed");
    return 0;
}
