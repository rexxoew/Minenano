/* Cave darkness on real generated terrain.
 *
 * test_light.c proves the light volumes against a synthetic flat world with a
 * carved tunnel. This test proves the behaviour the player asked for: a cave
 * in actual generated terrain goes dark with lighting on, the surface above
 * it stays at full sky, a placed torch relights the cave locally, and the
 * settings toggle round-trips (off = flat ambient path, on = dark again).
 *
 * It links the real game layer (registry + world + generator), so the
 * attenuation/emission tables under test are the shipping ones.
 */

#include "game.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define SEARCH_RADIUS 40
#define STREAM_BUDGET 400000

static int failures;
#define CHECK(condition, ...) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: ", __FILE__, __LINE__); \
        (void)fprintf(stderr, __VA_ARGS__); \
        (void)fputc('\n', stderr); \
        ++failures; \
    } \
} while (0)

static void drain(Game *game) {
    for (int i = 0; i < STREAM_BUDGET; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY && world_light_pending(game->world) == 0)
            return;
        if (r == WORLD_STEP_ERROR) break;
    }
}

int main(void) {
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        (void)fprintf(stderr, "game_init failed\n");
        return 1;
    }
    game.settings.lighting = 1;
    game_apply_lighting(&game);

    /* Find an enclosed air pocket below the surface near spawn: air with at
       least two solid cells above it, so no skylight should reach it. */
    const int spawn_x = (int)game.x, spawn_z = (int)game.z;
    int cave_x = -1, cave_y = -1, cave_z = -1, surface_y = -1;
    for (int ring = 0; ring <= SEARCH_RADIUS && cave_x < 0; ++ring) {
        for (int dz = -ring; dz <= ring && cave_x < 0; ++dz) {
            for (int dx = -ring; dx <= ring && cave_x < 0; ++dx) {
                if (dx != ring && dx != -ring && dz != ring && dz != -ring)
                    continue;
                const int gx = spawn_x + dx, gz = spawn_z + dz;
                if (gx < 1 || gz < 1 || gx >= WORLD_WIDTH - 1 ||
                    gz >= WORLD_DEPTH - 1)
                    continue;
                const int h = worldgen_surface_height(SEED,
                                                      MINENANO_WORLDGEN_VERSION,
                                                      gx, gz);
                if (h < 20 || h > WORLD_HEIGHT - 8) continue;
                for (int y = h - 3; y >= h - 14 && y > 2; --y) {
                    uint8_t id = 0, above1 = 0, above2 = 0, side = 0;
                    if (worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION,
                                          gx, y, gz, &id) != WORLDGEN_OK ||
                        id != BLOCK_AIR)
                        continue;
                    if (worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION,
                                          gx + 1, y, gz, &side) !=
                            WORLDGEN_OK ||
                        side != BLOCK_AIR)
                        continue;
                    if (worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION,
                                          gx, y + 1, gz, &above1) !=
                            WORLDGEN_OK ||
                        worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION,
                                          gx, y + 2, gz, &above2) !=
                            WORLDGEN_OK ||
                        above1 == BLOCK_AIR || above2 == BLOCK_AIR)
                        continue;
                    cave_x = gx;
                    cave_y = y;
                    cave_z = gz;
                    surface_y = h;
                    break;
                }
            }
        }
    }
    CHECK(cave_x >= 0, "no enclosed cave within %d blocks of spawn (%d,%d)",
          SEARCH_RADIUS, spawn_x, spawn_z);
    if (cave_x < 0) {
        game_free(&game);
        return 1;
    }

    world_request_window(game.world, cave_x >> 4, cave_z >> 4);
    drain(&game);
    CHECK(world_light_pending(game.world) == 0,
          "relight did not settle (pending=%d)",
          world_light_pending(game.world));

    uint8_t cave_light = 0;
    CHECK(world_get_light(game.world, cave_x, cave_y, cave_z, &cave_light) ==
              WORLD_ACCESS_OK,
          "cave cell (%d,%d,%d) is not resident", cave_x, cave_y, cave_z);
    int cave_sky = (cave_light & WORLD_LIGHT_SKY_MASK) >>
        WORLD_LIGHT_SKY_SHIFT;
    CHECK(cave_sky == 0, "cave cell has skylight %d, expected 0 (dark cave)",
          cave_sky);

    uint8_t surface_light = 0;
    CHECK(world_get_light(game.world, cave_x, surface_y + 1, cave_z,
                          &surface_light) == WORLD_ACCESS_OK,
          "surface cell is not resident");
    const int surface_sky = (surface_light & WORLD_LIGHT_SKY_MASK) >>
        WORLD_LIGHT_SKY_SHIFT;
    CHECK(surface_sky == WORLD_LIGHT_MAX,
          "surface above the cave has skylight %d, expected %d", surface_sky,
          WORLD_LIGHT_MAX);

    /* A torch placed in the cave relights it locally. */
    CHECK(game_set_block(&game, cave_x, cave_y, cave_z, BLOCK_TORCH) ==
              WORLD_ACCESS_OK,
          "could not place torch in the cave");
    drain(&game);
    uint8_t torch_light = 0;
    CHECK(world_get_light(game.world, cave_x + 1, cave_y, cave_z,
                          &torch_light) == WORLD_ACCESS_OK,
          "cell next to the torch is not resident");
    const int torch_block = torch_light & WORLD_LIGHT_BLOCK_MASK;
    CHECK(torch_block > 0, "torch gives no block light (level %d)",
          torch_block);

    /* Toggle: off returns to the flat path, on restores the dark cave. */
    game.settings.lighting = 0;
    game_apply_lighting(&game);
    CHECK(world_lighting_enabled(game.world) == 0,
          "lighting did not turn off");
    CHECK(world_get_light(game.world, cave_x + 1, cave_y, cave_z,
                          &torch_light) != WORLD_ACCESS_OK,
          "light query should miss while lighting is off");
    (void)game_set_block(&game, cave_x, cave_y, cave_z, BLOCK_AIR);
    game.settings.lighting = 1;
    game_apply_lighting(&game);
    drain(&game);
    CHECK(world_get_light(game.world, cave_x, cave_y, cave_z, &cave_light) ==
              WORLD_ACCESS_OK,
          "cave cell is not resident after re-enabling lighting");
    cave_sky = (cave_light & WORLD_LIGHT_SKY_MASK) >> WORLD_LIGHT_SKY_SHIFT;
    CHECK(cave_sky == 0, "cave cell has skylight %d after toggle, expected 0",
          cave_sky);

    (void)printf("cave darkness: seed 0x%08x cave=(%d,%d,%d) surface=%d "
                 "sky_cave=%d sky_surface=%d torch_block=%d\n",
                 SEED, cave_x, cave_y, cave_z, surface_y, cave_sky,
                 surface_sky, torch_block);
    game_free(&game);
    if (failures != 0) {
        (void)fprintf(stderr, "cave light: %d failure(s)\n", failures);
        return 1;
    }
    (void)puts("all cave lighting checks passed");
    return 0;
}
