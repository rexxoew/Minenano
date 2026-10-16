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
        const WorldStepResult r = game_load_progress(game);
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

/* One oracle block. Every scene query goes through here or through
   `worldgen_block_at` directly, never through `game_block`: the resident window
   is whatever happens to be loaded, so a scene that read it would pick a
   different camera depending on which scene ran first. */
static uint8_t oracle(const Game *game, int x, int y, int z) {
    uint8_t id = BLOCK_AIR;
    if (worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x, y, z,
                          &id) != WORLDGEN_OK)
        return BLOCK_AIR;
    return id;
}

static int is_air(const Game *game, int x, int y, int z) {
    return oracle(game, x, y, z) == BLOCK_AIR;
}

/* Air in a `dx` by `dy` by `dz` box whose low corner is (x,y,z). A scene that
   stands the camera on a surface without checking the space above it ends up
   inside a sugar cane or a canopy: `scene_probe` reported the beach scene's
   first solid block 0.5 blocks from the eye, which is exactly this mistake. */
static int box_is_air(const Game *game, int x, int y, int z, int dx, int dy,
                      int dz) {
    for (int j = 0; j < dy; ++j)
        for (int k = 0; k < dz; ++k)
            for (int i = 0; i < dx; ++i)
                if (!is_air(game, x + i, y + j, z + k)) return 0;
    return 1;
}

/* Consecutive open cells from (x,y,z) along (dx,dz), at eye height and one
   block below it. Used to aim a camera down the longest axis of a cavity, so
   an underground frame shows depth instead of a wall one block away. */
static int open_run(const Game *game, int x, int y, int z, int dx, int dz,
                    int limit) {
    int n = 0;
    for (int i = 1; i <= limit; ++i) {
        const int px = x + dx * i, pz = z + dz * i;
        if (!is_air(game, px, y, pz) || !is_air(game, px, y + 1, pz)) break;
        ++n;
    }
    return n;
}

/* Pumps the stream queue without asking for a new window.
 *
 * `recenter_caches` is the wrong tool after a scene writes a block: it calls
 * `world_request_window` first, which marks the column for a full reload from
 * the generator, and the reload discards the edit. `world_set_block` marks the
 * column `light_dirty` so the next stream step relights it — which is exactly
 * what is needed here, and the only thing needed. */
static int pump_stream(Game *game, int iterations) {
    for (int i = 0; i < iterations; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_ERROR) return 0;
        if (r == WORLD_STEP_READY) break;
    }
    return 1;
}

/* True when the block emits light. Mirrors the emitter list in
   `game_light_emission`, which is static to game.c; kept in step with it. */
static int block_emits(uint8_t id) {
    switch (id) {
    case BLOCK_TORCH:
    case BLOCK_LIT_FURNACE:
    case BLOCK_STATIONARY_LAVA:
    case BLOCK_FLOWING_LAVA:
    case BLOCK_FIRE:
    case BLOCK_GLOWSTONE:
    case BLOCK_JACK_O_LANTERN:
    case BLOCK_NETHER_PORTAL:
    case BLOCK_LIT_REDSTONE_ORE:
    case BLOCK_REDSTONE_TORCH_ON:
        return 1;
    default:
        return 0;
    }
}

/* Is there a light source within `r` blocks, from the oracle? The cave scene
   needs a pocket with none: the first version did not check, and the pocket it
   picked already sat at block light 13 from a generator emitter, so the torch
   it placed added nothing and `cave` and `cave-torch` came out byte-identical.
   A torch only demonstrates "little light, and a lamp you brought" in a hole
   that is otherwise dark. */
static int near_emitter(const Game *game, int x, int y, int z, int r) {
    for (int dy = -r; dy <= r; ++dy) {
        const int yy = y + dy;
        if (yy < 1 || yy >= WORLD_HEIGHT) continue;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
                if (block_emits(oracle(game, x + dx, yy, z + dz))) return 1;
    }
    return 0;
}

/* The pocket a cave scene stands in: the low corner of a 3x3x3 air pocket with
   solid rock on its roof, plus the horizontal direction with the longest open
   run. Shared by `cave` and `cave-torch` so both describe the same hole in the
   ground and differ only in whether the torch is there. */
static int find_cave_pocket(const Game *game, int *out_x, int *out_y,
                            int *out_z, int *out_dir) {
    for (int z = 64; z < WORLD_DEPTH - 64; z += 4) {
        for (int x = 64; x < WORLD_WIDTH - 64; x += 4) {
            const int h = surface_h(game, x, z);
            for (int y = 14; y <= h - 8; ++y) {
                /* A 3x3x3 open pocket with solid rock on its roof. */
                if (!box_is_air(game, x - 1, y, z - 1, 3, 3, 3)) continue;
                if (is_air(game, x, y + 3, z)) continue;
                static const int DX[4] = {1, -1, 0, 0};
                static const int DZ[4] = {0, 0, 1, -1};
                int run = 0, dir = 0;
                for (int d = 0; d < 4; ++d) {
                    const int r = open_run(game, x, y, z, DX[d], DZ[d], 24);
                    if (r > run) { run = r; dir = d; }
                }
                /* Require some depth: a one-block alcove is not a cave. */
                if (run < 6) continue;
                /* And require it to be dark, so a torch placed here is the
                   only light in the frame. */
                if (near_emitter(game, x, y, z, 12)) continue;
                *out_x = x;
                *out_y = y;
                *out_z = z;
                *out_dir = dir;
                return 1;
            }
        }
    }
    return 0;
}

/* A pocket just over the deep-cave lava (generator v10: cave cells at
   y <= 10 hold lava, as in Beta 1.7.3): the low corner of a 3x3x3 air pocket
   at y 11..13 standing on lava, with the longest open run as its view. */
static int find_lava_pocket(const Game *game, int *out_x, int *out_y,
                            int *out_z, int *out_dir) {
    static const int DX[4] = {1, -1, 0, 0};
    static const int DZ[4] = {0, 0, 1, -1};
    for (int z = 64; z < WORLD_DEPTH - 64; z += 2) {
        for (int x = 64; x < WORLD_WIDTH - 64; x += 2) {
            for (int y = 11; y <= 13; ++y) {
                if (!box_is_air(game, x - 1, y, z - 1, 3, 3, 3)) continue;
                if (oracle(game, x, y - 1, z) != BLOCK_STATIONARY_LAVA)
                    continue;
                int run = 0, dir = 0;
                for (int d = 0; d < 4; ++d) {
                    const int r = open_run(game, x, y, z, DX[d], DZ[d], 24);
                    if (r > run) { run = r; dir = d; }
                }
                if (run < 8) continue;
                *out_x = x;
                *out_y = y;
                *out_z = z;
                *out_dir = dir;
                return 1;
            }
        }
    }
    return 0;
}

/* The first monster dungeon whose spawner sits away from the world edge, from
   the generator alone (no streaming needed to find it). */
static int find_dungeon(uint32_t seed, int *out_x, int *out_y, int *out_z) {
    for (int cz = 4; cz < WORLD_CHUNKS_Z - 4; ++cz) {
        for (int cx = 4; cx < WORLD_CHUNKS_X - 4; ++cx) {
            int spawns[8][3];
            const int n = worldgen_dungeon_spawners_in_chunk(
                seed, MINENANO_WORLDGEN_VERSION, cx, cz, spawns, 8);
            for (int i = 0; i < n; ++i) {
                *out_x = spawns[i][0];
                *out_y = spawns[i][1];
                *out_z = spawns[i][2];
                return 1;
            }
        }
    }
    return 0;
}

int preview_setup_scene(Game *game, const char *name) {
    if (!name) return 0;

    if (strcmp(name, "dungeon") == 0) {
        /* A monster dungeon: the camera stands inside the room, a block off its
           spawner's corner, and looks diagonally at the spawner. The room is dug into rock with
           no light of its own, so a torch stands on the floor beside the
           camera: the frame reads the cobblestone shell, the spawner and the
           wall chests, not a black box. */
        int sx = 0, sy = 0, sz = 0;
        if (!find_dungeon(game->seed, &sx, &sy, &sz)) {
            fputs("no dungeon found for the dungeon scene\n", stderr);
            return -1;
        }
        /* (sx-1, sz-1) and (sx-1, sz+1) are interior cells no wall chest can
           take (chests sit on the ring, at least two blocks from the centre),
           so neither the camera nor the torch replaces one. */
        place(game, (float)(sx - 1) + 0.5f, (float)sy, (float)(sz - 1) + 0.5f,
              atan2f(1.0f, 1.0f), -0.25f);
        if (!recenter_caches(game)) return -2;
        (void)game_set_block(game, sx - 1, sy, sz + 1, BLOCK_TORCH);
        return 1;
    }

    if (strcmp(name, "deep-cave") == 0) {
        /* The bottom of the caves: lava floors at y <= 10, the era's
           deep-cave signature. Lava emits light, so the frame needs no
           torch. Looks a little down so the floor is in view. */
        int cx = -1, cy = 0, cz = -1, dir = 0;
        static const int DX[4] = {1, -1, 0, 0};
        static const int DZ[4] = {0, 0, 1, -1};
        if (!find_lava_pocket(game, &cx, &cy, &cz, &dir)) {
            fputs("no lava pocket found for the deep-cave scene\n", stderr);
            return -1;
        }
        place(game, (float)cx + 0.5f, (float)cy, (float)cz + 0.5f,
              atan2f((float)DX[dir], (float)DZ[dir]), -0.35f);
        if (!recenter_caches(game)) return -2;
        return 1;
    }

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
        /* Camera 30 blocks over the valley, pitched down moderately: a wide
           band of descending rays that keep going past the fog until they
           leave the frame or the world. Post-fog cap scene 8 (descending
           rays). The old framing (+20, -0.55) left exactly one ray reaching
           past the fog, so any single new bush on the sightline turned the
           scene vacuous; this one keeps hundreds of stops in hand. */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        place(game, (float)lo_x + 0.5f, (float)lo_h + 30.0f,
              (float)lo_z + 0.5f,
              atan2f((float)(hi_x - lo_x), (float)(hi_z - lo_z)), -0.38f);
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
    } else if (strcmp(name, "grass") == 0) {
        /* Material reference for the tinted materials, staged so that one frame
           is nothing but the materials under test: a grass platform, a
           one-block grass step in front of the camera, and a single dirt block
           and a single leaf block set into that step's face — the
           pixel-for-pixel comparison the soil under the overhang has to win,
           and the leaf tile's own colour, are then one frame.

           The camera floats one block over the platform looking down at -0.8
           rad, so every ray in the frame meets a staged block within sixteen
           blocks and the near field (the step's face, the step's top, the
           platform between camera and step) lands in the middle rows, clear of
           the HUD. The platform reaches the highest column under it and is
           cleared above, so generated terrain cannot occlude anything, and it
            is built at the spawn, where the resident window already covers
            every block that is about to be written.
            Fixed spawn-centre site (not the current camera): the gate runs
            water right before grass in one process, and building at the sea
            camera would leave a dirt+grass platform around the water pose's
            eye for its re-draw (eye cell solid, every ray hits at
            distance 0). */
        const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
        world_request_window(game->world, cx >> 4, cz >> 4);
        for (int i = 0; i < 300000; ++i) {
            const WorldStepResult r = game_load_progress(game);
            if (r == WORLD_STEP_ERROR) return -2;
            if (r == WORLD_STEP_READY) break;
        }
        int top = 1;
        for (int z = cz - 16; z <= cz + 16; ++z)
            for (int x = cx - 16; x <= cx + 16; ++x) {
                const int h = surface_h(game, x, z);
                if (h > top) top = h;
            }
        const int floor_y = top + 2;
        for (int z = cz - 16; z <= cz + 16; ++z) {
            for (int x = cx - 16; x <= cx + 16; ++x) {
                (void)game_set_block(game, x, floor_y - 1, z, BLOCK_DIRT);
                (void)game_set_block(game, x, floor_y, z, BLOCK_GRASS);
                for (int y = floor_y + 1; y <= floor_y + 8; ++y)
                    (void)game_set_block(game, x, y, z, BLOCK_AIR);
            }
        }
        for (int z = cz + 3; z <= cz + 10; ++z) {
            for (int x = cx - 6; x <= cx + 5; ++x) {
                (void)game_set_block(game, x, floor_y + 1, z, BLOCK_GRASS);
                for (int y = floor_y + 2; y <= floor_y + 8; ++y)
                    (void)game_set_block(game, x, y, z, BLOCK_AIR);
            }
        }
        (void)game_set_block(game, cx, floor_y + 1, cz + 3, BLOCK_DIRT);
        (void)game_set_block(game, cx + 2, floor_y + 1, cz + 3, BLOCK_LEAVES);
        place(game, (float)cx + 0.5f, (float)floor_y + 2.0f,
              (float)cz + 0.5f, 0.0f, -0.80f);
        game->grounded = 0;
        /* The hand and the hotbar hold the material this scene is about, so a
           capture with the HUD left on is the test of those two paths: an
           icon stands at the player and has no biome, and it still has to
           colour the neutral detail layer instead of showing it grey. */
        (void)game_inv_add(game, RECIPE_BLOCK, BLOCK_GRASS, 64);
        game->selected_block = BLOCK_GRASS;
        if (!recenter_caches(game)) return -2;
    } else if (strcmp(name, "beach") == 0) {
        /* Postcard shoreline: sand in the foreground, open sea beyond it, sky
           above. The previous version stood the camera on the first cane
           column the oracle found and never checked the space above it, so it
           photographed the inside of a cane cluster — `scene_probe` puts the
           first solid block 0.5 blocks from the eye and the frame is one green
           wall. This one is built the other way round: find open sea first,
           leave it, and stand on the shore looking back across it.

           The sea test is the `water` scene's (water at the sea level with
           water 64 blocks in all four directions), so the body of water is a
           real sea and not a puddle. The camera's air column is checked, which
           is the specific mistake being fixed. */
        int sea_x = -1, sea_z = -1;
        for (int z = 80; z < WORLD_DEPTH - 80 && sea_x < 0; z += 8) {
            for (int x = 80; x < WORLD_WIDTH - 80; x += 8) {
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
                if (water) { sea_x = x; sea_z = z; break; }
            }
        }
        if (sea_x < 0) {
            fputs("no open sea found for the beach scene\n", stderr);
            return -1;
        }
        /* The sea column the scan finds first is usually mid-ocean, so walk a
           square ring outward and take the nearest dry land: that is the
           shore. Searching a ring rather than one fixed direction is what
           makes the scene reproducible — "walk east" found nothing when the
           sea ran east for 96 blocks. */
        int shore_x = -1, shore_z = -1, shore_h = 0;
        long shore_d2 = -1;
        for (int r = 2; r <= 200; r += 2) {
            for (int k = -r; k <= r; k += 2) {
                const int cand[4][2] = {{sea_x + k, sea_z - r},
                                        {sea_x + k, sea_z + r},
                                        {sea_x - r, sea_z + k},
                                        {sea_x + r, sea_z + k}};
                for (int c = 0; c < 4; ++c) {
                    const int x = cand[c][0], z = cand[c][1];
                    if (x < 4 || z < 4 || x >= WORLD_WIDTH - 4 ||
                        z >= WORLD_DEPTH - 4)
                        continue;
                    const int h = surface_h(game, x, z);
                    if (h <= WORLD_SEA_LEVEL) continue;
                    const uint8_t top = oracle(game, x, h, z);
                    if (top == BLOCK_WATER || top == BLOCK_FLOWING_WATER)
                        continue;
                    const long dx = x - sea_x, dz = z - sea_z;
                    const long d2 = dx * dx + dz * dz;
                    if (shore_d2 < 0 || d2 < shore_d2) {
                        shore_d2 = d2;
                        shore_x = x;
                        shore_z = z;
                        shore_h = h;
                    }
                }
            }
            if (shore_x >= 0) break;
        }
        if (shore_x < 0) {
            fputs("no shore found for the beach scene\n", stderr);
            return -1;
        }
        /* Stand a few blocks inland of the waterline, on a column open to the
           sky above the camera and not more than three blocks above the
           waterline (a cliff behind the beach would frame nothing but rock).
           The air check is the specific bug this scene used to have: it stood
           the camera on the first cane column it found and photographed the
           inside of the cane. */
        const int in_x = (shore_x >= sea_x) ? 1 : -1;
        const int in_z = (shore_z >= sea_z) ? 1 : -1;
        const int step_x = (shore_x == sea_x) ? 0 : in_x;
        const int step_z = (shore_z == sea_z) ? 0 : in_z;
        int cam_x = shore_x, cam_z = shore_z, cam_h = shore_h;
        {
            int found = 0;
            for (int d = 2; d <= 8 && !found; ++d) {
                const int x = shore_x + step_x * d;
                const int z = shore_z + step_z * d;
                if (x < 4 || z < 4 || x >= WORLD_WIDTH - 4 ||
                    z >= WORLD_DEPTH - 4)
                    break;
                const int h = surface_h(game, x, z);
                if (h > shore_h + 3 || h < WORLD_SEA_LEVEL) continue;
                if (!box_is_air(game, x, h + 1, z, 1, 4, 1)) continue;
                cam_x = x;
                cam_z = z;
                cam_h = h;
                found = 1;
            }
        }
        /* Three blocks over the sand and tilted down: the beach occupies the
           near field and the sea runs to the horizon, which is the composition
           the era's shoreline screenshots have. */
        place(game, (float)cam_x + 0.5f, (float)cam_h + 3.0f,
              (float)cam_z + 0.5f,
              atan2f((float)(sea_x - cam_x), (float)(sea_z - cam_z)), -0.18f);
        if (!recenter_caches(game)) return -2;
    } else if (strcmp(name, "cave") == 0 || strcmp(name, "cave-torch") == 0) {
        /* Underground. The camera stands in a pocket whose roof is solid, so
           the frame is stone, no sky and no direct sunlight. It is aimed down
           the longest open axis, because a cave scene that looks at the wall
           one block ahead shows nothing about how a cave reads.

           Two scenes, one pocket. `cave` is the unlit reference: sky light is
           0 down here and the ambient floor is 10%, so a stone face renders at
           about 7 of 255 and the frame is essentially black. That is the honest
           picture of an unlit cave, and it is the BEFORE of the torch pair.
           `cave-torch` adds the light source, which is what the era's caves
           looked like in practice — a cave was lit in order to be seen — and
           it is the frame that shows stone, depth and "little light".

           The pocket comes from the oracle, so neither scene depends on what
           happens to be streamed. */
        const int want_torch = strcmp(name, "cave-torch") == 0;
        int cx = -1, cy = 0, cz = -1, best_dir = 0;
        if (!find_cave_pocket(game, &cx, &cy, &cz, &best_dir)) {
            fputs("no cave pocket found for the cave scene\n", stderr);
            return -1;
        }
        {
            static const int DX[4] = {1, -1, 0, 0};
            static const int DZ[4] = {0, 0, 1, -1};
            place(game, (float)cx + 0.5f, (float)cy, (float)cz + 0.5f,
                  atan2f((float)DX[best_dir], (float)DZ[best_dir]), 0.0f);
        }
        if (!recenter_caches(game)) return -2;
        /* Write the lamp cell in BOTH scenes, explicitly, every run.
         *
         * The harness runs against a real save directory (`build/tests/`), so
         * `world_set_block` is persisted to a region file. The first
         * `cave-torch` run therefore left a torch on disk, and every later run
         * — `cave` included — loaded it back. The two scenes came out
         * byte-identical, `world_get_light` agreed to the digit, and it looked
         * exactly like a broken functional-lighting path rather than like a
         * scene that had been contaminated by its own previous run.
         *
         * The rule this generalises to: a scene that edits a block must write
         * every cell it depends on, so it is idempotent against whatever the
         * last run saved. `cave` writes air there (clearing a leftover), and
         * `cave-torch` writes the torch. */
        {
            static const int DX[4] = {1, -1, 0, 0};
            static const int DZ[4] = {0, 0, 1, -1};
            const int tx = cx + DX[best_dir] * 3;
            const int tz = cz + DZ[best_dir] * 3;
            const uint8_t want = want_torch ? BLOCK_TORCH : BLOCK_AIR;
            if (game_set_block(game, tx, cy, tz, want) != WORLD_ACCESS_OK) {
                fputs("could not write the cave lamp cell\n", stderr);
                return -1;
            }
            /* Relight the column. `world_set_block` only marks it dirty; the
               light volume is rebuilt by the stream step. Pumping here is what
               makes the lamp visible — without it the block is in the world and
               the light is not, a state a player never sees. Pumped with
               `pump_stream`, not `recenter_caches`: the latter requests the
               window again, which reloads the column from the generator and
               discards the edit. */
            if (!pump_stream(game, 4000)) return -2;
        }
    } else if (strcmp(name, "village") == 0) {
        /* A settlement. The generator places villages as a seed-deterministic
           feature, so the scene asks the feature table rather than hunting for
           cobblestone in the block stream: `worldgen_features_for_chunk`
           returns the anchor, and the camera stands outside the footprint
           looking in. */
        int vx = -1, vz = -1;
        for (int cz2 = 0; cz2 < WORLD_DEPTH / 16 && vx < 0; ++cz2) {
            for (int cx2 = 0; cx2 < WORLD_WIDTH / 16 && vx < 0; ++cx2) {
                WorldFeature feats[WORLDGEN_FEATURE_LIMIT];
                const size_t n = worldgen_features_for_chunk(
                    game->seed, MINENANO_WORLDGEN_VERSION, cx2, cz2, feats);
                for (size_t i = 0; i < n; ++i) {
                    if (feats[i].type != FEATURE_VILLAGE) continue;
                    vx = feats[i].anchor_x;
                    vz = feats[i].anchor_z;
                    break;
                }
            }
        }
        if (vx < 0) {
            fputs("no village found for the village scene\n", stderr);
            return -1;
        }
        /* Stand outside the 16-block footprint, well back and eight blocks up,
           on a column open to the sky, and look at the anchor so the houses,
           the farm and the lanes sit in the middle field under open sky. The
           first version stood at 20 blocks and a house filled half the frame:
           a settlement only reads as one when more than one building is in
           shot. */
        int cam_x = vx, cam_z = vz, cam_h = surface_h(game, vx, vz);
        {
            int found = 0;
            for (int r = 34; r <= 52 && !found; r += 2) {
                static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
                static const int DZ[8] = {0, 1, 1, 1, 0, -1, -1, -1};
                for (int d = 0; d < 8 && !found; ++d) {
                    const int x = vx + DX[d] * r, z = vz + DZ[d] * r;
                    if (x < 8 || z < 8 || x >= WORLD_WIDTH - 8 ||
                        z >= WORLD_DEPTH - 8)
                        continue;
                    const int h = surface_h(game, x, z);
                    if (!box_is_air(game, x, h + 1, z, 1, 7, 1)) continue;
                    cam_x = x;
                    cam_z = z;
                    cam_h = h;
                    found = 1;
                }
            }
        }
        place(game, (float)cam_x + 0.5f, (float)cam_h + 8.0f,
              (float)cam_z + 0.5f,
              atan2f((float)(vx - cam_x), (float)(vz - cam_z)), -0.20f);
        if (!recenter_caches(game)) return -2;
    } else if (strcmp(name, "overlook") == 0) {
        /* Postcard panorama: the highest GRASS column of the world (a stone
           summit photographs as a grey slope), feet on the grass, tilted
           enough to keep the valley in frame instead of only sky. */
        int best_x = 432, best_z = 432, best_h = -1;
        for (int z = 64; z < WORLD_DEPTH - 64; z += 8)
            for (int x = 64; x < WORLD_WIDTH - 64; x += 8) {
                const int h = surface_h(game, x, z);
                if (h <= best_h) continue;
                uint8_t ground = BLOCK_AIR;
                if (worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION,
                                      x, h, z, &ground) != WORLDGEN_OK ||
                    ground != BLOCK_GRASS)
                    continue;
                best_h = h;
                best_x = x;
                best_z = z;
            }
        if (best_h < 0) {
            fputs("no grass summit found for the overlook scene\n", stderr);
            return -1;
        }
        place(game, (float)best_x + 0.5f, (float)best_h + 1.05f,
              (float)best_z + 0.5f, 0.8f, -0.28f);
        if (!recenter_caches(game)) return -2;
    } else if (strcmp(name, "forest") == 0) {
        /* Under the canopy: the camera stands beside a trunk on the high
           ground and looks past it toward the valley, so trunks, leaves and
           the tinted ground fill the frame the way a player sees a forest. */
        int hi_x, hi_z, hi_h, lo_x, lo_z, lo_h;
        relief_extremes(game, 4, &hi_x, &hi_z, &hi_h, &lo_x, &lo_z, &lo_h);
        int tx = -1, tz = -1;
        long best_d = -1;
        for (int z = hi_z - 400; z <= hi_z + 400; z += 8) {
            if (z < 8 || z >= WORLD_DEPTH - 8) continue;
            for (int x = hi_x - 400; x <= hi_x + 400; x += 8) {
                if (x < 8 || x >= WORLD_WIDTH - 8) continue;
                const int h = surface_h(game, x, z);
                for (int dy = 1; dy <= 3; ++dy) {
                    uint8_t id = BLOCK_AIR;
                    if (worldgen_block_at(game->seed,
                                          MINENANO_WORLDGEN_VERSION,
                                          x, h + dy, z, &id) != WORLDGEN_OK)
                        continue;
                    if (id == BLOCK_WOOD || id == BLOCK_BIRCH_WOOD ||
                        id == BLOCK_SPRUCE_WOOD) {
                        const long dx = x - hi_x, dz = z - hi_z;
                        const long d = dx * dx + dz * dz;
                        if (best_d < 0 || d < best_d) {
                            best_d = d;
                            tx = x;
                            tz = z;
                        }
                        break;
                    }
                }
            }
        }
        if (tx < 0) {
            fputs("no tree found for the forest scene\n", stderr);
            return -1;
        }
        /* Camera spot: 6-10 blocks from the trunk, on a column whose air is
           actually open (the first pick stood inside a neighbouring canopy
           and photographed a wall of leaves), looking at the trunk so the
           canopy reads above it. */
        int cx2 = tx + 3, cz2 = tz;
        {
            static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
            static const int DZ[8] = {0, 1, 1, 1, 0, -1, -1, -1};
            int found = 0;
            for (int r = 6; r <= 10 && !found; r += 2)
                for (int d = 0; d < 8 && !found; ++d) {
                    const int x = tx + DX[d] * r, z = tz + DZ[d] * r;
                    if (x < 8 || z < 8 || x >= WORLD_WIDTH - 8 ||
                        z >= WORLD_DEPTH - 8)
                        continue;
                    int clear = 1;
                    for (int dy = 1; dy <= 5 && clear; ++dy) {
                        uint8_t id = BLOCK_AIR;
                        if (worldgen_block_at(game->seed,
                                              MINENANO_WORLDGEN_VERSION,
                                              x, surface_h(game, x, z) + dy,
                                              z, &id) != WORLDGEN_OK ||
                            id != BLOCK_AIR)
                            clear = 0;
                    }
                    if (clear) {
                        cx2 = x;
                        cz2 = z;
                        found = 1;
                    }
                }
        }
        const int ch = surface_h(game, cx2, cz2);
        place(game, (float)cx2 + 0.5f, (float)ch + 1.05f,
              (float)cz2 + 0.5f,
              atan2f((float)(tx - cx2), (float)(tz - cz2)), 0.10f);
        if (!recenter_caches(game)) return -2;
    } else if (strcmp(name, "falls") == 0) {
        /* Beta postcard: stand before a waterfall. Scans the map for a
           flowing-water stack above its surface (a spring pour, not sea
           or lake fill), then stands off on open air looking at its
           middle. Deterministic: first stack in scan order wins. */
        int fx = -1, fz = -1, fy0 = -1, fy1 = -1;
        for (int z = 8; z < WORLD_DEPTH - 8 && fx < 0; z += 2)
            for (int x = 8; x < WORLD_WIDTH - 8 && fx < 0; x += 2) {
                const int h = surface_h(game, x, z);
                int top = -1, bot = -1;
                for (int y = h + 1; y <= h + 14; ++y) {
                    uint8_t id = BLOCK_AIR;
                    if (worldgen_block_at(game->seed,
                                          MINENANO_WORLDGEN_VERSION,
                                          x, y, z, &id) != WORLDGEN_OK)
                        break;
                    if (id == BLOCK_FLOWING_WATER) {
                        if (top < 0) top = y;
                        bot = y;
                    } else if (top >= 0) {
                        break;
                    }
                }
                if (top >= 0 && bot - top >= 2) {
                    fx = x;
                    fz = z;
                    fy0 = top;
                    fy1 = bot;
                }
            }
        if (fx < 0) {
            fputs("no waterfall found for the falls scene\n", stderr);
            return -1;
        }
        {
            static const int DX[4] = {1, -1, 0, 0};
            static const int DZ[4] = {0, 0, 1, -1};
            /* Stand where the pour is actually visible: the water hugs the
               face, so the camera needs a clear air corridor to the fall
               column at eye height — an open spot alone still photographs
               the hill in front of it. Tries every side, near to far. */
            const int my = (fy0 + fy1) / 2;
            int cx = fx + 14, cz = fz, found = 0;
            float vpit = -0.08f;
            for (int r = 12; r <= 22 && !found; r += 2) {
                for (int d = 0; d < 4 && !found; ++d) {
                    const int x = fx + DX[d] * r, z = fz + DZ[d] * r;
                    int hc, ey, t, clear;
                    float feet;
                    uint8_t id;
                    if (x < 4 || z < 4 || x >= WORLD_WIDTH - 4 ||
                        z >= WORLD_DEPTH - 4)
                        continue;
                    hc = surface_h(game, x, z);
                    feet = (float)my - PLAYER_EYE_HEIGHT;
                    if (feet < (float)hc + 1.05f)
                        feet = (float)hc + 1.05f;
                    ey = (int)(feet + PLAYER_EYE_HEIGHT);
                    clear = 1;
                    for (t = 2; t <= r && clear; ++t) {
                        const float ft = (float)t / (float)r;
                        const int px = (int)((float)x + (float)(fx - x) * ft);
                        const int pz = (int)((float)z + (float)(fz - z) * ft);
                        const int py = ey + (int)(((float)my - (float)ey) * ft);
                        if (worldgen_block_at(game->seed,
                                              MINENANO_WORLDGEN_VERSION,
                                              px, py, pz, &id) != WORLDGEN_OK)
                            clear = 0;
                        else if (t < r - 2 && id != BLOCK_AIR)
                            clear = 0;
                        else if (t >= r - 2 && id != BLOCK_AIR &&
                                 id != BLOCK_FLOWING_WATER)
                            clear = 0;
                    }
                    if (clear) {
                        cx = x;
                        cz = z;
                        vpit = atan2f((float)my - (feet + PLAYER_EYE_HEIGHT),
                                      (float)r);
                        if (vpit < -0.5f) vpit = -0.5f;
                        if (vpit > 0.3f) vpit = 0.3f;
                        place(game, (float)cx + 0.5f, feet, (float)cz + 0.5f,
                              atan2f((float)(fx - cx), (float)(fz - cz)),
                              vpit);
                        found = 1;
                    }
                }
            }
            if (!found)
                place(game, (float)cx + 0.5f, (float)my - PLAYER_EYE_HEIGHT,
                      (float)cz + 0.5f,
                      atan2f((float)(fx - cx), (float)(fz - cz)), -0.08f);
        }
        if (!recenter_caches(game)) return -2;
    } else {
        return 0;
    }
    return 1;
}