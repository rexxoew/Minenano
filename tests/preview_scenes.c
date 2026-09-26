/* Camera scenes for tests/render_preview.c and tests/lod_benchmark.c.
 * One definition, two consumers: a PNG capture and the A/B numbers printed
 * next to it always describe the same pose. */
#include "preview_scenes.h"

#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Every pose is built from the generator oracle, never from the resident
   window: a scan that reads game_block() returns whatever happens to be
   loaded, so the same scene would pick a different camera after another
   scene moved the window â€” and a camera above Y=127 makes every ray miss at
   init, which is the "0 cells, nothing rendered" trap this file used to fall
   into. Returns the surface block's Y (1..121 for this generator). */
static int surface_h(const Game *game, int x, int z) {
    const int h = worldgen_surface_height(game->seed,
                                          MINENANO_WORLDGEN_VERSION, x, z);
    return h < 1 ? 1 : h;
}

/* Feet-first placement, clamped so the eye can never leave the finite world
   (WORLD_HEIGHT is the first Y outside it; 3 blocks of headroom below). */
static void place(Game *game, float x, float feet, float z, float yaw,
                  float pitch) {
    if (feet > (float)(WORLD_HEIGHT - 3)) feet = (float)(WORLD_HEIGHT - 3);
    if (feet < 1.0f) feet = 1.0f;
    game->x = x;
    game->z = z;
    game->y = feet + PLAYER_EYE_HEIGHT;
    game->yaw = yaw;
    game->pitch = pitch;
    game->grounded = 1;
}

/* Streams both caches onto the camera that was just placed. Named scenes that
   stand outside the spawn window (water, border) call it, so their near field
   is resident and the A/B of any renderer switch compares the same world. */
static int recenter_caches(Game *game) {
    world_request_window(game->world, ((int)game->x) >> 4,
                         ((int)game->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(game);
        if (r == WORLD_STEP_ERROR) return 0;
        if (r == WORLD_STEP_READY) break;
    }
    if (game->lod) {
        lod_request_window(game->lod, (int)game->x, (int)game->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
    }
    return 1;
}

/* Highest and lowest column of the relief box, from the oracle. */
static void relief_extremes(const Game *game, int step, int *hi_x, int *hi_z,
                            int *hi_h, int *lo_x, int *lo_z, int *lo_h) {
    *hi_x = *hi_z = 432;
    *hi_h = -1;
    *lo_x = *lo_z = 432;
    *lo_h = 1 << 30;
    for (int z = 404; z <= 460; z += step)
        for (int x = 404; x <= 460; x += step) {
            const int h = surface_h(game, x, z);
            if (h > *hi_h) { *hi_h = h; *hi_x = x; *hi_z = z; }
            if (h < *lo_h) { *lo_h = h; *lo_x = x; *lo_z = z; }
        }
}

int preview_setup_scene(Game *game, const char *name) {
    if (!name) return 0;

    if (strcmp(name, "seam") == 0) {
        /* Chunk-boundary view: the camera stands on the x=432 seam between
           chunks 26 and 27 (the exact line the oracle and seam tests
           compare), a few blocks above the ground, looking straight down the
           seam. If generation disagreed across the boundary, the picture
           would show a step or a floating column along it. */
        const int bx = 432, bz = 440;
        place(game, (float)bx - 2.5f, (float)surface_h(game, bx, bz) + 9.0f,
              (float)bz + 0.5f, 0.0f, -0.35f);
    } else if (strcmp(name, "region") == 0) {
        /* Region-boundary view: x=256 is both the chunk 15/16 and the region
           0/1 seam, where writes go to different region files. Same rule as
           the chunk seam: the terrain must read as one surface. */
        const int bx = 256, bz = 264;
        place(game, (float)bx - 2.5f, (float)surface_h(game, bx, bz) + 9.0f,
              (float)bz + 0.5f, 0.0f, -0.35f);
    } else if (strcmp(name, "worldgen") == 0) {
        /* Seed showcase at eye level: the camera stands on the highest column
           of a small search box and looks down at the lowest one, which frames
           real relief instead of sky. */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        place(game, (float)hi_x + 0.5f, (float)hi_h + 1.05f,
              (float)hi_z + 0.5f,
              atan2f((float)(lo_x - hi_x), (float)(lo_z - hi_z)), -0.38f);
    } else if (strcmp(name, "flat") == 0) {
        /* Flattest column of the relief box: the column whose four neighbours
           agree with it, so the rays under the horizon run far over level
           ground. Post-fog cap scene 1 (terrain). */
        int best_x = 432, best_z = 432, best_h = 64, best_spread = 1 << 30;
        for (int z = 404; z <= 460; z += 2) {
            for (int x = 404; x <= 460; x += 2) {
                const int hs[5] = {
                    surface_h(game, x, z), surface_h(game, x - 2, z),
                    surface_h(game, x + 2, z), surface_h(game, x, z - 2),
                    surface_h(game, x, z + 2)
                };
                int lo_h = hs[0], hi_h = hs[0];
                for (int i = 1; i < 5; ++i) {
                    if (hs[i] < lo_h) lo_h = hs[i];
                    if (hs[i] > hi_h) hi_h = hs[i];
                }
                if (hi_h - lo_h < best_spread) {
                    best_spread = hi_h - lo_h;
                    best_x = x;
                    best_z = z;
                    best_h = hs[0];
                }
            }
        }
        place(game, (float)best_x + 0.5f, (float)best_h + 1.05f,
              (float)best_z + 0.5f, 0.35f, -0.15f);
    } else if (strcmp(name, "low") == 0) {
        /* Relief camera at eye height above the ground: the near field fills
           the frame and the distant band sits on the horizon.
           Post-fog cap scene 5 (low camera). */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        place(game, (float)hi_x + 0.5f, (float)hi_h + 1.05f,
              (float)hi_z + 0.5f,
              atan2f((float)(lo_x - hi_x), (float)(lo_z - hi_z)), -0.10f);
    } else if (strcmp(name, "high") == 0 || strcmp(name, "far") == 0) {
        /* Relief camera raised 38 blocks: the biggest LOD1 band the scene can
           make. `high` looks down at the valley (camera alta), `far` sits on
           the horizon line (muito terreno distante). */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        place(game, (float)hi_x + 0.5f, (float)hi_h + 38.0f,
              (float)hi_z + 0.5f,
              atan2f((float)(lo_x - hi_x), (float)(lo_z - hi_z)),
              strcmp(name, "high") == 0 ? -0.30f : -0.02f);
    } else if (strcmp(name, "sky") == 0) {
        /* Relief camera looking up: nearly every ray has ry > 0, the pool the
           post-fog cap refuses to touch. Post-fog cap scene 2 (sky). */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        place(game, (float)hi_x + 0.5f, (float)hi_h + 1.05f,
              (float)hi_z + 0.5f,
              atan2f((float)(lo_x - hi_x), (float)(lo_z - hi_z)), 0.75f);
    } else if (strcmp(name, "climbing") == 0) {
        /* Camera in the valley looking up the slope: the rays that keep
           climbing after the fog has saturated, the ones the cap must NOT
           stop. Eight blocks over the floor, not one — at eye height the
           slope fills the frame and no ray ever reaches the fog, which would
           leave the scene unable to prove anything.
           Post-fog cap scene 3 (climbing rays). */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        place(game, (float)lo_x + 0.5f, (float)lo_h + 8.0f,
              (float)lo_z + 0.5f,
              atan2f((float)(hi_x - lo_x), (float)(hi_z - lo_z)), 0.35f);
    } else if (strcmp(name, "down") == 0) {
        /* Decomposition pose: six blocks over the relief high point, looking
           almost straight down. Every ray hits the ground within a few
           cells, so the frame is per-ray init + a short DDA + a full
           shade_hit on nearly every pixel — the shade-dominated corner of
           the cast/shade split. LOD0 audit scene. */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        place(game, (float)hi_x + 0.5f, (float)hi_h + 6.0f,
              (float)hi_z + 0.5f, 0.0f, -1.55f);
    } else if (strcmp(name, "descending") == 0) {
        /* Camera 20 blocks over the valley, pitched down hard: rays that keep
           descending past the fog until they leave the frame or the world.
           Post-fog cap scene 8 (descending rays). */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        place(game, (float)lo_x + 0.5f, (float)lo_h + 20.0f,
              (float)lo_z + 0.5f,
              atan2f((float)(hi_x - lo_x), (float)(hi_z - lo_z)), -0.55f);
    } else if (strcmp(name, "water") == 0) {
        /* A real sea, located with the generator oracle: water at the camera
           and 64 blocks in all four directions, so what the rays cross past
           the fog is water and not a puddle. The caches are re-centred here.
           Post-fog cap scene 4 (water). */
        const int cx = (int)game->x, cz = (int)game->z;
        int best_x = -1, best_z = -1;
        long best_distance = -1;
        for (int z = 16; z < WORLD_DEPTH - 16; z += 8) {
            for (int x = 16; x < WORLD_WIDTH - 16; x += 8) {
                int water = 1;
                static const int cross[5][2] = {{0, 0}, {64, 0}, {-64, 0},
                                                {0, 64}, {0, -64}};
                for (int i = 0; i < 5 && water; ++i) {
                    uint8_t id = BLOCK_AIR;
                    if (worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION,
                                          x + cross[i][0], WORLD_SEA_LEVEL,
                                          z + cross[i][1], &id) != WORLDGEN_OK ||
                        id != BLOCK_WATER)
                        water = 0;
                }
                if (!water) continue;
                const long dx = x - cx, dz = z - cz;
                const long distance = dx * dx + dz * dz;
                if (best_distance >= 0 && distance >= best_distance) continue;
                best_distance = distance;
                best_x = x;
                best_z = z;
            }
        }
        if (best_x < 0) {
            fputs("no sea found for the water scene\n", stderr);
            return -1;
        }
        /* Eye 2.4 blocks over the sea: place() adds the eye height itself, so
           the feet-equivalent is sea + 0.78. */
        place(game, (float)best_x + 0.5f, (float)WORLD_SEA_LEVEL + 0.78f,
              (float)best_z + 0.5f, 0.0f, -0.15f);
        game->grounded = 0;
        if (!recenter_caches(game)) return -2;
    } else if (strcmp(name, "border") == 0) {
        /* 204 blocks inside the west edge, level camera: every ray that keeps
           descending leaves the finite world AFTER the fog has saturated, so
           this is the scene where the cap and the "world ended" sky path can
           disagree. Post-fog cap scene 11 (world border risk). */
        const int bx = 204, bz = 432;
        place(game, (float)bx + 0.5f, (float)surface_h(game, bx, bz) + 12.0f,
              (float)bz + 0.5f, -1.5707964f, -0.05f);
        if (!recenter_caches(game)) return -2;
    } else {
        return 0;
    }
    return 1;
}