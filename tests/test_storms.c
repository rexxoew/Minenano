/* Thunderstorms: plain rain never strikes, a storm strikes every few
 * seconds (not several times a second, the bug this replaces), a strike
 * sets a flammable top alight only on Normal/Hard, flashes the frame for
 * LIGHTNING_FLASH_SECONDS and lifts the sky's daylight while it lasts.
 * Driven through game_update on a cleared, flammable arena.
 */
#include "game.h"
#include "mobs.h"
#include "sky.h"
#include "world.h"
#include "world_sim.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_SEED 0x51ed2701u
#define STEP (1.0f / 20.0f)

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

/* Fire cells in the strike ring. */
static int fires_near(Game *game) {
    const int px = minenano_floorf(game->x), pz = minenano_floorf(game->z);
    int n = 0;
    for (int dx = -24; dx <= 24; ++dx)
        for (int dz = -24; dz <= 24; ++dz)
            for (int y = 1; y < WORLD_HEIGHT - 1; ++y)
                if (game_block(game, px + dx, y, pz + dz) == BLOCK_FIRE) ++n;
    return n;
}

/* Hold the weather in one state for `seconds`; returns the strikes seen
   (rising edges of the flash). */
static int run_weather(Game *game, uint8_t weather, uint8_t storm,
                       float seconds) {
    int strikes = 0;
    float prev = game->lightning_flash;
    for (float t = 0.0f; t < seconds; t += STEP) {
        game->weather = weather;
        game->storm = storm;
        game->weather_timer = 1000.0f;
        game->health = MAX_PLAYER_HEALTH;
        game_update(game, 0, 0, STEP);
        if (game->lightning_flash > prev) ++strikes;
        prev = game->lightning_flash;
    }
    return strikes;
}

int main(void) {
    static Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game) || !game_new_world(&game, TEST_SEED)) {
        (void)fputs("could not start a new world\n", stderr);
        return 2;
    }
    drain_window(&game);
    game.game_mode = GAME_MODE_CREATIVE;
    game.settings.difficulty = DIFFICULTY_NORMAL;
    mobs_init(&game.mobs, 0);

    /* --- 1. Plain rain: no strike, no flash, no new fire ------------- */
    {
        const int before = fires_near(&game);
        const int strikes = run_weather(&game, WEATHER_RAIN, 0, 120.0f);
        CHECK(strikes == 0);
        CHECK(game.lightning_flash == 0.0f);
        CHECK(fires_near(&game) <= before);
    }

    /* --- 2. A storm strikes every 6-21 s, not every few frames ------- */
    {
        const int strikes = run_weather(&game, WEATHER_RAIN, 1, 240.0f);
        (void)printf("storm: %d strikes in 240 s\n", strikes);
        CHECK(strikes >= 240 / 22);
        CHECK(strikes <= 240 / 6 + 1);
        /* The flash fades in its own time. */
        game.weather = WEATHER_CLEAR;
        game.storm = 0;
        game.lightning_flash = LIGHTNING_FLASH_SECONDS;
        for (int i = 0; i < 8; ++i) game_update(&game, 0, 0, STEP);
        CHECK(game.lightning_flash == 0.0f);
    }

    /* --- 3. A strike on timber burns on Normal, not on Easy ---------- */
    {
        int sx = 0, sy = 0, sz = 0;
        const uint32_t h = 0xdecafbadu;
        CHECK(world_sim_lightning(&game, h, &sx, &sy, &sz) == 1);
        /* Make the struck column a plank top under open air, then strike
           the same column again. */
        (void)game_set_block(&game, sx, sy, sz, BLOCK_PLANKS);
        for (int y = sy + 1; y < WORLD_HEIGHT - 1; ++y)
            (void)game_set_block(&game, sx, y, sz, BLOCK_AIR);
        game.settings.difficulty = DIFFICULTY_EASY;
        int ex, ey, ez;
        CHECK(world_sim_lightning(&game, h, &ex, &ey, &ez) == 1);
        CHECK(ex == sx && ey == sy && ez == sz);
        CHECK(game_block(&game, sx, sy + 1, sz) == BLOCK_AIR);
        game.settings.difficulty = DIFFICULTY_NORMAL;
        CHECK(world_sim_lightning(&game, h, &ex, &ey, &ez) == 1);
        CHECK(game_block(&game, sx, sy + 1, sz) == BLOCK_FIRE);
    }

    /* --- 4. The weather roll only ever storms in rain ---------------- */
    {
        int storms = 0, calm_rains = 0;
        uint8_t prev = WEATHER_CLEAR;
        game.weather = WEATHER_CLEAR;
        game.storm = 0;
        game.weather_timer = 0.0f;
        for (int i = 0; i < 20 * 60 * 120; ++i) {   /* two hours */
            game.health = MAX_PLAYER_HEALTH;
            game_update(&game, 0, 0, STEP);
            CHECK(!game.storm || game.weather == WEATHER_RAIN);
            if (game.weather != prev && game.weather == WEATHER_RAIN) {
                if (game.storm) ++storms; else ++calm_rains;
            }
            prev = game.weather;
        }
        (void)printf("weather: %d storms, %d calm rains in two hours\n",
                     storms, calm_rains);
        CHECK(storms > 0);
        CHECK(calm_rains > 0);
    }

    /* --- 5. The flash lifts the sky's daylight, midnight or noon ----- */
    {
        VoxelSkyFrame dark, lit;
        voxel_sky_set_overcast(1.0f);
        voxel_sky_set_flash(0.0f);
        voxel_sky_prepare(0.0f, &dark);   /* midnight */
        voxel_sky_set_flash(1.0f);
        voxel_sky_prepare(0.0f, &lit);
        CHECK(dark.daylight < 0.1f);
        CHECK(lit.daylight > 0.8f);
        voxel_sky_set_flash(0.0f);
        VoxelSkyFrame again;
        voxel_sky_prepare(0.0f, &again);
        CHECK(again.daylight == dark.daylight);
        voxel_sky_set_overcast(0.0f);
    }

    (void)puts("all storm checks passed");
    return 0;
}
