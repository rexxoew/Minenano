/* Fire budget bench: what one deferred batch of world_sim_tick costs with
 * 0, 1, 12, 64 and 256 live flames on a netherrack floor (eternal, so the
 * count holds for the whole run). Report only: nothing here gates a build.
 *
 * Built with -DBENCH_FIRE_NOTE when the fire pass has a registry to tell
 * about new flames (the MECHANICS_PASS tree); the pre-pass tree lacks it and
 * finds flames by its own scan, which is the comparison in
 * docs/MECHANICS_PASS.md.
 */
#include "game.h"
#include "world.h"
#include "world_sim.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BATCHES 600
#define SEED 0x51ed2701u

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

static void place(Game *game, int x, int y, int z, uint8_t id) {
    (void)game_set_block(game, x, y, z, id);
    (void)game_set_meta(game, x, y, z, 0);
}

int main(void) {
    static Game game;
    const int counts[] = {0, 1, 12, 64, 256};
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game) || !game_new_world(&game, SEED)) {
        (void)fputs("could not start the bench world\n", stderr);
        return 2;
    }
    drain_window(&game);
    game.game_mode = GAME_MODE_SURVIVAL;
    game.weather = WEATHER_CLEAR;
    game.weather_timer = 1e9f;

    const int px = minenano_floorf(game.x), pz = minenano_floorf(game.z);
    const int feet = minenano_floorf(game.y - PLAYER_EYE_HEIGHT);
    /* A 16x16 netherrack floor with open air above it, far from the spawn's
       own geometry: the flames stand on something that cannot burn out. */
    for (int dx = -8; dx < 8; ++dx)
        for (int dz = -8; dz < 8; ++dz) {
            place(&game, px + dx, feet - 1, pz + dz, BLOCK_NETHERRACK);
            for (int dy = 0; dy <= 3; ++dy)
                place(&game, px + dx, feet + dy, pz + dz, BLOCK_AIR);
        }

    for (size_t c = 0; c < sizeof(counts) / sizeof(counts[0]); ++c) {
        const int want = counts[c];
        /* Clear the previous set, then light `want` flames in row-major order. */
        for (int dx = -8; dx < 8; ++dx)
            for (int dz = -8; dz < 8; ++dz)
                place(&game, px + dx, feet, pz + dz, BLOCK_AIR);
        int lit = 0;
        for (int dx = -8; dx < 8 && lit < want; ++dx)
            for (int dz = -8; dz < 8 && lit < want; ++dz) {
                place(&game, px + dx, feet, pz + dz, BLOCK_FIRE);
#ifdef BENCH_FIRE_NOTE
                world_sim_note_fire(px + dx, feet, pz + dz);
#endif
                ++lit;
            }
        /* Warm one batch so the scan and registry settle. */
        world_sim_tick(&game);
        const clock_t t0 = clock();
        for (int b = 0; b < BATCHES; ++b) {
            game.changed_blocks++;   /* the hashed visit order moves per batch */
            world_sim_tick(&game);
        }
        const double us =
            (double)(clock() - t0) * 1e6 / CLOCKS_PER_SEC / BATCHES;
        int alive = 0;
        for (int dx = -8; dx < 8; ++dx)
            for (int dz = -8; dz < 8; ++dz)
                if (game_block(&game, px + dx, feet, pz + dz) == BLOCK_FIRE)
                    ++alive;
        (void)printf("flames=%3d  batch_us=%8.1f  flames_left=%3d\n", want, us,
                     alive);
    }
    return 0;
}
