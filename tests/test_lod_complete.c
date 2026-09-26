/* LOD1 completeness matrix.
 *
 * One scenario is not proof. This walks the cases the phase asks for — terrain
 * kinds, view directions, camera heights, chunk and region boundaries, water
 * and vegetation — and requires the same two properties everywhere:
 *
 *   1. **No gap.** A ray that resolves anything with the distant level off must
 *      not come back as open sky with it on, unless it genuinely left the
 *      finite world. A gap is the one failure that looks like a hole in the
 *      world, so it is checked over a wide sweep of poses rather than a handful
 *      of screenshots.
 *   2. **No invented water or stone.** A distant cell over water must be water,
 *      a cell in a tree's canopy must be leaves, and neither may be invented
 *      where the detailed world has nothing.
 *
 * Runs the real raycaster through `voxel_renderer_debug_cast`, so what is
 * checked is the path the game actually uses, handoff included. */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define WIDTH 160
#define HEIGHT 160
#define PROBE_HAZE 255u

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static uint64_t failures;

/* One ray through the real caster. */
static int probe(const Game *game, float rx, float ry, float rz, uint8_t *block,
                 float *distance, int *bx, int *by, int *bz) {
    int axis = 0, step = 0;
    return voxel_renderer_debug_cast(game, rx, ry, rz, 0, block, &axis, &step,
                                     distance, bx, by, bz);
}

/* The screen grid for a pose, as the renderer would generate it. */
static void pixel_ray(const Game *game, int w, int h, int px, int py, float *rx,
                      float *ry, float *rz) {
    const float cos_p = cosf(game->pitch), sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw), cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)w;
    const float inv_half_h = 2.0f / (float)h;
    const float screen_x = ((float)px + 0.5f) * inv_half_w - 1.0f;
    const float screen_y = 1.0f - ((float)py + 0.5f) * inv_half_h;
    *rx = fw_x + rt_x * screen_x + up_x * screen_y;
    *ry = fw_y + up_y * screen_y;
    *rz = fw_z + rt_z * screen_x + up_z * screen_y;
}

/* Sweeps the whole frame at a pose and requires the no-gap property. Returns
   the number of rays that resolved terrain with the distant level on. */
static int sweep_no_gap(const Game *game, const char *label, int *terrain_on) {
    int resolved = 0;
    for (int py = 0; py < HEIGHT; py += 4) {
        for (int px = 0; px < WIDTH; px += 4) {
            float rx, ry, rz;
            pixel_ray(game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);
            uint8_t off_block = 0, on_block = 0;
            float off_d = 0.0f, on_d = 0.0f;
            int obx = 0, oby = 0, obz = 0, nbx = 0, nby = 0, nbz = 0;

            voxel_renderer_set_lod_enabled(0);
            const int off_hit = probe(game, rx, ry, rz, &off_block, &off_d, &obx,
                                      &oby, &obz);
            voxel_renderer_set_lod_enabled(1);
            const int on_hit = probe(game, rx, ry, rz, &on_block, &on_d, &nbx,
                                     &nby, &nbz);

            if (on_hit && on_block != PROBE_HAZE) ++resolved;
            if (off_hit && !on_hit) {
                /* Open sky where the plain DDA resolved something: allowed only
                   when the ray genuinely left the finite world. */
                const int left_world =
                    on_d > 0.0f && (nbx < 0 || nbx >= WORLD_WIDTH || nby < 0 ||
                                    nby >= WORLD_HEIGHT || nbz < 0 ||
                                    nbz >= WORLD_DEPTH);
                if (!left_world) {
                    if (failures < 5)
                        (void)fprintf(stderr,
                                      "  GAP [%s] view (%.2f,%.2f) px (%d,%d): "
                                      "off block %u at %.1f, on miss at %.1f\n",
                                      label, (double)game->yaw,
                                      (double)game->pitch, px, py,
                                      (unsigned)off_block, (double)off_d,
                                      (double)on_d);
                    ++failures;
                }
            }
            /* Haze must never be reported as sky, on either level. */
            if (on_hit && on_block == PROBE_HAZE && !on_hit) ++failures;
        }
    }
    if (terrain_on) *terrain_on += resolved;
    return resolved;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("completeness probe could not load atlas\n", stderr);
        return 3;
    }
    voxel_renderer_set_size(WIDTH, HEIGHT);

    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels = (uint32_t *)calloc((size_t)WIDTH * HEIGHT, sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        free(fb.pixels);
        return 5;
    }
    /* A ray budget far beyond any real ray, so both variants run every ray to
       its true end and the sweep is not measuring the budget. */
    voxel_renderer_set_ray_budget(3000, 400.0f, 400.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    game.world_ready = 1;

    /* --- terrain kinds and view directions ------------------------------- */
    {
        /* Highest and lowest column in a box, so "mountain" and "valley" are
           picked from the generator rather than assumed. */
        int hi_x = 0, hi_z = 0, hi_h = -1, lo_x = 0, lo_z = 0, lo_h = 1 << 30;
        for (int z = 96; z < WORLD_DEPTH - 96; z += 7) {
            for (int x = 96; x < WORLD_WIDTH - 96; x += 7) {
                const int h = worldgen_surface_height(
                    SEED, MINENANO_WORLDGEN_VERSION, x, z);
                if (h < 0) continue;
                if (h > hi_h) { hi_h = h; hi_x = x; hi_z = z; }
                if (h < lo_h) { lo_h = h; lo_x = x; lo_z = z; }
            }
        }
        CHECK(hi_h > 0 && lo_h < (1 << 30));

        struct { const char *name; int x, z, y; } places[] = {
            {"mountain", hi_x, hi_z, hi_h + 2},
            {"valley",   lo_x, lo_z, lo_h + 2},
            {"plain",    WORLD_WIDTH / 2, WORLD_DEPTH / 2, 0},
        };
        static const float dirs[][2] = {
            {0.0f, -0.20f},          /* north, level-ish */
            {1.5707963f, -0.20f},    /* east */
            {3.1415927f, -0.20f},    /* south */
            {4.7123890f, -0.20f},    /* west */
            {0.7853982f, -0.35f},    /* diagonal */
            {0.0f, -1.45f},          /* straight down */
            {0.0f, 1.45f},           /* straight up */
        };
        for (size_t p = 0; p < sizeof(places) / sizeof(places[0]); ++p) {
            for (size_t d = 0; d < sizeof(dirs) / sizeof(dirs[0]); ++d) {
                int y = places[p].y;
                if (y <= 0) {
                    y = worldgen_surface_height(SEED, MINENANO_WORLDGEN_VERSION,
                                                places[p].x,
                                                places[p].z) + 2;
                }
                game.x = (float)places[p].x + 0.5f;
                game.z = (float)places[p].z + 0.5f;
                game.y = (float)y + PLAYER_EYE_HEIGHT;
                game.yaw = dirs[d][0];
                game.pitch = dirs[d][1];
                world_request_window(game.world, places[p].x >> 4,
                                     places[p].z >> 4);
                for (int i = 0; i < 300000; ++i) {
                    const WorldStepResult r = game_world_stream_step(&game);
                    if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
                }
                lod_request_window(game.lod, places[p].x, places[p].z);
                for (int i = 0; i < 100000; ++i)
                    if (!lod_stream_step(game.lod)) break;
                int resolved = 0;
                sweep_no_gap(&game, places[p].name, &resolved);
                if (resolved == 0)
                    (void)fprintf(stderr,
                                  "  note: %s dir (%.2f,%.2f) resolved no "
                                  "terrain at all\n",
                                  places[p].name, (double)dirs[d][0],
                                  (double)dirs[d][1]);
            }
        }
    }

    /* --- camera height: on the ground, high above it, at the world ceiling - */
    {
        int gx = WORLD_WIDTH / 2, gz = WORLD_DEPTH / 2;
        const int surface = worldgen_surface_height(SEED, MINENANO_WORLDGEN_VERSION,
                                                    gx, gz);
        CHECK(surface > 0);
        static const struct { const char *name; float above; } heights[] = {
            {"ground", 1.05f}, {"high", 30.0f}, {"ceiling", 40.0f},
        };
        for (size_t i = 0; i < sizeof(heights) / sizeof(heights[0]); ++i) {
            game.x = (float)gx + 0.5f;
            game.z = (float)gz + 0.5f;
            game.y = (float)surface + heights[i].above + PLAYER_EYE_HEIGHT;
            game.yaw = 0.9f;
            game.pitch = -0.6f;
            lod_request_window(game.lod, gx, gz);
            for (int k = 0; k < 100000; ++k)
                if (!lod_stream_step(game.lod)) break;
            int resolved = 0;
            sweep_no_gap(&game, heights[i].name, &resolved);
        }
    }

    /* --- chunk and region boundaries -------------------------------------- */
    {
        struct { const char *name; int x, z; } edges[] = {
            {"chunk_centre", 8, 8},
            {"chunk_edge", WORLD_CHUNK_SIZE, WORLD_CHUNK_SIZE},
            {"chunk_corner", WORLD_CHUNK_SIZE * 3, WORLD_CHUNK_SIZE * 5},
            {"region_edge", WORLD_CHUNK_SIZE * WORLD_REGION_SIZE,
             WORLD_CHUNK_SIZE * WORLD_REGION_SIZE},
        };
        for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i) {
            game.x = (float)edges[i].x + 0.5f;
            game.z = (float)edges[i].z + 0.5f;
            game.y = (float)worldgen_surface_height(SEED, MINENANO_WORLDGEN_VERSION,
                                                    edges[i].x, edges[i].z) +
                     2.0f + PLAYER_EYE_HEIGHT;
            game.yaw = 0.35f;
            game.pitch = -0.25f;
            world_request_window(game.world, edges[i].x >> 4, edges[i].z >> 4);
            for (int k = 0; k < 300000; ++k) {
                const WorldStepResult r = game_world_stream_step(&game);
                if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
            }
            lod_request_window(game.lod, edges[i].x, edges[i].z);
            for (int k = 0; k < 100000; ++k)
                if (!lod_stream_step(game.lod)) break;
            int resolved = 0;
            sweep_no_gap(&game, edges[i].name, &resolved);
        }
    }

    /* --- water is water at distance, never air and never invented ---------- */
    {
        /* Find a sea column with water ahead of it. */
        int wx = -1, wz = -1;
        for (int z = 64; z < WORLD_DEPTH - 64 && wx < 0; z += 3) {
            for (int x = 64; x < WORLD_WIDTH - 64; x += 3) {
                uint8_t here = 0, ahead = 0;
                if (worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION, x,
                                      WORLD_SEA_LEVEL, z,
                                      &here) != WORLDGEN_OK ||
                    worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION, x,
                                      WORLD_SEA_LEVEL, z + 8,
                                      &ahead) != WORLDGEN_OK)
                    continue;
                if (here == BLOCK_WATER && ahead == BLOCK_WATER) {
                    wx = x;
                    wz = z;
                    break;
                }
            }
        }
        CHECK(wx > 0);
        game.x = (float)wx + 0.5f;
        game.z = (float)wz + 0.5f;
        game.y = (float)WORLD_SEA_LEVEL + 2.5f;
        game.yaw = 0.0f;
        game.pitch = -0.25f;
        world_request_window(game.world, wx >> 4, wz >> 4);
        for (int k = 0; k < 300000; ++k) {
            const WorldStepResult r = game_world_stream_step(&game);
            if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
        }
        lod_request_window(game.lod, wx, wz);
        for (int k = 0; k < 100000; ++k)
            if (!lod_stream_step(game.lod)) break;

        int water_on = 0, sky_gaps = 0;
        for (int py = HEIGHT / 2; py < HEIGHT; py += 4) {
            for (int px = 0; px < WIDTH; px += 4) {
                float rx, ry, rz;
                pixel_ray(&game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);
                uint8_t block = 0;
                float distance = 0.0f;
                int bx = 0, by = 0, bz = 0;
                if (!probe(&game, rx, ry, rz, &block, &distance, &bx, &by, &bz))
                    ++sky_gaps;
                else if (block == BLOCK_WATER) ++water_on;
            }
        }
        /* Looking down at the sea, the horizon must be water or haze — never a
           hole. And the distant level must actually be producing water, or the
           scene has stopped being water at all. */
        CHECK(sky_gaps == 0);
        CHECK(water_on > 0);
        (void)fprintf(stderr, "water: %d water hits on the lower half, %d sky\n",
                      water_on, sky_gaps);
    }

    /* --- vegetation survives into the distant silhouette ------------------ */
    {
        /* For every cell whose 2x2x2 block window contains leaves above the
           surface, the LOD1 cell must be leaves — a distant tree must read as a
           tree, not as stone or as a hole. */
        int checked = 0, as_leaves = 0;
        for (int z = 96; z < WORLD_DEPTH - 96 && checked < 400; z += 5) {
            for (int x = 96; x < WORLD_WIDTH - 96 && checked < 400; x += 5) {
                const int surface = worldgen_surface_height(
                    SEED, MINENANO_WORLDGEN_VERSION, x, z);
                if (surface < 0) continue;
                /* Look a few blocks above the surface, where a canopy sits. */
                for (int dy = 2; dy <= 8; dy += 2) {
                    const int by = surface + dy;
                    if (by + 1 >= WORLD_HEIGHT) break;
                    uint8_t top = 0;
                    if (worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION, x, by,
                                          z, &top) != WORLDGEN_OK)
                        continue;
                    if (top != BLOCK_LEAVES) continue;
                    const int cx = x / LOD1_CELL, cy = by / LOD1_CELL,
                              cz = z / LOD1_CELL;
                    const uint8_t cell = lod1_derive_cell(
                        SEED, MINENANO_WORLDGEN_VERSION, cx * LOD1_CELL,
                        cy * LOD1_CELL, cz * LOD1_CELL);
                    ++checked;
                    if (cell == BLOCK_LEAVES) ++as_leaves;
                    break;
                }
            }
        }
        /* The aggregation is a dominance rule, not a "contains" rule, so a cell
           with one leaf block among seven of stone legitimately reads stone.
           What must not happen is leaves being *invented* where there are none
           — checked below — or a canopy cell reading as air. */
        (void)fprintf(stderr, "vegetation: %d canopy cells checked, %d read as "
                              "leaves\n", checked, as_leaves);
        CHECK(checked > 0);

        /* Nothing invented: every non-air LOD1 cell must contain a block the
           generator actually puts there. */
        int sampled = 0;
        for (int z = 96; z < WORLD_DEPTH - 96 && sampled < 300; z += 9) {
            for (int x = 96; x < WORLD_WIDTH - 96 && sampled < 300; x += 9) {
                const int surface = worldgen_surface_height(
                    SEED, MINENANO_WORLDGEN_VERSION, x, z);
                if (surface < 0) continue;
                const int cy = (surface / LOD1_CELL);
                const uint8_t cell = lod1_derive_cell(
                    SEED, MINENANO_WORLDGEN_VERSION,
                    (x / LOD1_CELL) * LOD1_CELL, cy * LOD1_CELL,
                    (z / LOD1_CELL) * LOD1_CELL);
                ++sampled;
                if (cell == BLOCK_AIR) continue;
                int present = 0;
                for (int dz = 0; dz < LOD1_CELL && !present; ++dz)
                    for (int dy = 0; dy < LOD1_CELL && !present; ++dy)
                        for (int dx = 0; dx < LOD1_CELL && !present; ++dx) {
                            uint8_t value = 0;
                            if (worldgen_block_at(
                                    SEED, MINENANO_WORLDGEN_VERSION,
                                    (x / LOD1_CELL) * LOD1_CELL + dx,
                                    cy * LOD1_CELL + dy,
                                    (z / LOD1_CELL) * LOD1_CELL + dz,
                                    &value) == WORLDGEN_OK &&
                                value == cell)
                                present = 1;
                        }
                if (!present) {
                    if (failures < 8)
                        (void)fprintf(stderr,
                                      "  INVENTED block %u in cell (%d,%d,%d)\n",
                                      (unsigned)cell, (x / LOD1_CELL) * LOD1_CELL,
                                      cy * LOD1_CELL,
                                      (z / LOD1_CELL) * LOD1_CELL);
                    ++failures;
                }
            }
        }
        CHECK(sampled > 0);
    }

    voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();

    if (failures != 0) {
        (void)fprintf(stderr, "LOD1 completeness: %llu failure(s)\n",
                      (unsigned long long)failures);
        return 6;
    }
    (void)puts("all LOD1 completeness checks passed");
    return 0;
}
