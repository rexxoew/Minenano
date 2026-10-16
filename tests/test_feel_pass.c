/* The feel pass: Beta-paced jump and fall, look acceleration, the four
 * difficulties and creative flight — driven through game_update with real
 * button words, on a cleared stone arena this test builds itself.
 */
#include "game.h"
#include "mobs.h"
#include "world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_SEED 0x5eed7e11u
#define STEP (1.0f / 60.0f)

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

static void new_game(Game *game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    if (!game_alloc(game)) {
        (void)fputs("could not allocate the world layer\n", stderr);
        exit(2);
    }
    if (!game_new_world(game, seed)) {
        (void)fputs("could not start a new world\n", stderr);
        exit(2);
    }
    drain_window(game);
    game->game_mode = GAME_MODE_SURVIVAL;
}

static int arena_feet = 0;
static int arena_px = 0, arena_pz = 0;

/* A stone floor with a tall shaft of air over it, so drops have room. */
static void build_arena(Game *game) {
    arena_px = minenano_floorf(game->x);
    arena_pz = minenano_floorf(game->z);
    arena_feet = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    if (arena_feet > WORLD_HEIGHT - 20) arena_feet = WORLD_HEIGHT - 20;
    for (int dx = -3; dx <= 3; ++dx) {
        for (int dz = -3; dz <= 3; ++dz) {
            (void)game_set_block(game, arena_px + dx, arena_feet - 1,
                                 arena_pz + dz, BLOCK_STONE);
            (void)game_set_meta(game, arena_px + dx, arena_feet - 1,
                                arena_pz + dz, 0);
            for (int dy = 0; dy <= 16; ++dy) {
                (void)game_set_block(game, arena_px + dx, arena_feet + dy,
                                     arena_pz + dz, BLOCK_AIR);
                (void)game_set_meta(game, arena_px + dx, arena_feet + dy,
                                    arena_pz + dz, 0);
            }
        }
    }
    game->x = (float)arena_px + 0.5f;
    game->z = (float)arena_pz + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    game->fall_start_y = 0.0f;
    game->health = MAX_PLAYER_HEALTH;
    mobs_init(&game->mobs, 0);
}

static float feet(const Game *game) { return game->y - PLAYER_EYE_HEIGHT; }

int main(void) {
    Game game;
    new_game(&game, TEST_SEED);
    CHECK(game.settings.difficulty == DIFFICULTY_NORMAL);

    /* --- Jump: the era's 1.25-block apex and 0.6 s in the air ---------- */
    {
        build_arena(&game);
        const float floor = feet(&game);
        float apex = 0.0f;
        int frames = 0;
        game_update(&game, INPUT_JUMP, INPUT_JUMP, STEP);
        ++frames;
        CHECK(!game.grounded);
        while (!game.grounded && frames < 240) {
            game_update(&game, 0, 0, STEP);
            ++frames;
            if (feet(&game) - floor > apex) apex = feet(&game) - floor;
        }
        CHECK(game.grounded);
        CHECK(apex > 1.15f && apex < 1.35f);   /* clears one block, not 1.5 */
        const float airtime = (float)frames * STEP;
        CHECK(airtime > 0.5f && airtime < 0.7f);
        CHECK(fabsf(feet(&game) - floor) < 0.01f);
    }

    /* --- Fall: ten blocks in ~0.9 s, era damage, exact landing --------- */
    {
        build_arena(&game);
        const float floor = feet(&game);
        game.y += 10.0f;
        game.grounded = 0;
        int frames = 0;
        while (!game.grounded && frames < 600) {
            game_update(&game, 0, 0, STEP);
            ++frames;
        }
        CHECK(game.grounded);
        const float t = (float)frames * STEP;
        CHECK(t > 0.8f && t < 1.0f);
        CHECK(fabsf(feet(&game) - floor) < 0.01f);
        /* ceil(10 - 3) = 7: environmental, never scaled by difficulty. */
        /* The landing is billed on the next frame (survival runs before the
           body moves in game_update). */
        game_update(&game, 0, 0, STEP);
        CHECK(game.health == MAX_PLAYER_HEALTH - 7);
    }

    /* --- A fast fall still meets a one-block pillar top it crosses ------ */
    {
        build_arena(&game);
        (void)game_set_block(&game, arena_px, arena_feet, arena_pz,
                             BLOCK_STONE);
        game.y = (float)arena_feet + 15.0f + PLAYER_EYE_HEIGHT;
        game.grounded = 0;
        game.vertical_velocity = -55.0f;   /* near terminal speed */
        int frames = 0;
        while (!game.grounded && frames < 600) {
            game_update(&game, 0, 0, STEP);
            ++frames;
        }
        CHECK(game.grounded);
        CHECK(fabsf(feet(&game) - (float)(arena_feet + 1)) < 0.01f);
        (void)game_set_block(&game, arena_px, arena_feet, arena_pz, BLOCK_AIR);
    }

    /* --- Look acceleration: a tap aims, a hold turns -------------------- */
    {
        build_arena(&game);
        game.settings.sensitivity = SENS_NORMAL;
        game.yaw = 0.0f;
        game_update(&game, INPUT_LOOK_RIGHT, 0, 1.0f / 30.0f);
        const float tap = game.yaw;
        CHECK(tap > 0.0f);
        CHECK(tap < 1.8f * (1.0f / 30.0f) * 0.6f);   /* finer than before */
        game_update(&game, 0, 0, 1.0f / 30.0f);       /* release resets */
        game.yaw = 0.0f;
        for (int i = 0; i < 60; ++i)
            game_update(&game, INPUT_LOOK_RIGHT, 0, 1.0f / 60.0f);
        CHECK(game.yaw > 1.8f * 1.0f);                /* faster than before */
        /* Reversing starts the ramp over instead of carrying the speed. */
        const float before = game.yaw;
        game_update(&game, INPUT_LOOK_LEFT, 0, 1.0f / 30.0f);
        CHECK(before - game.yaw < 1.8f * (1.0f / 30.0f) * 0.6f);
        /* Pitch obeys the same ramp and stays clamped. */
        for (int i = 0; i < 240; ++i)
            game_update(&game, INPUT_LOOK_UP, 0, 1.0f / 60.0f);
        CHECK(game.pitch < 1.5708f);   /* clamped short of straight up */
        game_update(&game, 0, 0, STEP);
    }

    /* --- Difficulty: the era's hostile-damage scaling ------------------ */
    {
        build_arena(&game);
        static const int expect[DIFFICULTY_COUNT] = {0, 3, 6, 9};
        for (int d = 0; d < DIFFICULTY_COUNT; ++d) {
            game.settings.difficulty = (uint8_t)d;
            game.health = MAX_PLAYER_HEALTH;
            game_damage_from_mob(&game, 6);
            CHECK(MAX_PLAYER_HEALTH - game.health == expect[d]);
        }
        /* Easy never zeroes a hit: 1 -> 1. */
        game.settings.difficulty = DIFFICULTY_EASY;
        game.health = MAX_PLAYER_HEALTH;
        game_damage_from_mob(&game, 1);
        CHECK(game.health == MAX_PLAYER_HEALTH - 1);
        /* Environmental damage ignores the difficulty. */
        game.settings.difficulty = DIFFICULTY_PEACEFUL;
        game.health = MAX_PLAYER_HEALTH;
        game_damage(&game, 4);
        CHECK(game.health == MAX_PLAYER_HEALTH - 4);

        /* Peaceful heals a point a second. */
        game.health = 10;
        for (int i = 0; i < 60 * 3 + 2; ++i) game_update(&game, 0, 0, STEP);
        CHECK(game.health >= 12 && game.health <= 14);
        game.settings.difficulty = DIFFICULTY_NORMAL;
        const uint8_t held = game.health;
        for (int i = 0; i < 60 * 3; ++i) game_update(&game, 0, 0, STEP);
        CHECK(game.health == held);

        /* Peaceful clears a live hostile without loot and spares a herd. */
        mobs_init(&game.mobs, 0);
        mob_setup(&game.mobs.mobs[0], MOB_KIND_ZOMBIE, game.x + 6.0f,
                  (float)arena_feet, game.z);
        mob_setup(&game.mobs.mobs[1], MOB_KIND_PIG, game.x - 2.0f,
                  (float)arena_feet, game.z);
        CHECK(game.mobs.mobs[0].alive && game.mobs.mobs[1].alive);
        game.settings.difficulty = DIFFICULTY_PEACEFUL;
        const int items_before = game.item_count;
        game_update(&game, 0, 0, STEP);
        CHECK(!game.mobs.mobs[0].alive);
        CHECK(game.mobs.mobs[1].alive);
        CHECK(game.item_count == items_before);
        CHECK(game.mobs.peaceful == 1);
        game.settings.difficulty = DIFFICULTY_NORMAL;
        game_update(&game, 0, 0, STEP);
        CHECK(game.mobs.peaceful == 0);

        /* The pause menu cycles it: NORMAL -> HARD -> PEACEFUL. */
        game.paused = 1;
        game.menu_index = MENU_DIFFICULTY;
        game_update(&game, 0, INPUT_MENU_CONFIRM, STEP);
        CHECK(game.settings.difficulty == DIFFICULTY_HARD);
        game_update(&game, 0, INPUT_MENU_CONFIRM, STEP);
        CHECK(game.settings.difficulty == DIFFICULTY_PEACEFUL);
        game.settings.difficulty = DIFFICULTY_NORMAL;
        game.paused = 0;
        /* The startup settings page lists it too. */
        int listed = 0;
        for (int i = 0; i < MAIN_SETTINGS_ITEM_COUNT; ++i)
            if (MAIN_SETTINGS_ITEMS[i] == MENU_DIFFICULTY) listed = 1;
        CHECK(listed);
    }

    /* --- Creative flight: double tap, rise, hover, sink to land -------- */
    {
        build_arena(&game);
        mobs_init(&game.mobs, 0);
        /* Survival never flies, however fast the taps. */
        game_update(&game, INPUT_JUMP, INPUT_JUMP, STEP);
        game_update(&game, INPUT_JUMP, 0, STEP);
        game_update(&game, INPUT_JUMP, INPUT_JUMP, STEP);
        CHECK(!game.flying);
        for (int i = 0; i < 90 && !game.grounded; ++i)
            game_update(&game, 0, 0, STEP);
        CHECK(game.grounded);

        game_set_game_mode(&game, GAME_MODE_CREATIVE);
        const float floor = feet(&game);
        game_update(&game, INPUT_JUMP, INPUT_JUMP, STEP);
        for (int i = 0; i < 6; ++i) game_update(&game, 0, 0, STEP);
        game_update(&game, INPUT_JUMP, INPUT_JUMP, STEP);
        CHECK(game.flying);
        for (int i = 0; i < 60; ++i) game_update(&game, INPUT_JUMP, 0, STEP);
        const float high = feet(&game);
        CHECK(high - floor > 5.0f);
        for (int i = 0; i < 120; ++i) game_update(&game, 0, 0, STEP);
        CHECK(game.flying);
        CHECK(fabsf(feet(&game) - high) < 0.01f);   /* hovers */
        /* Flight cruises faster than a walk. */
        const float x0 = game.x, z0 = game.z;
        game.yaw = 0.0f;
        for (int i = 0; i < 20; ++i) game_update(&game, INPUT_FORWARD, 0, STEP);
        const float flown = sqrtf((game.x - x0) * (game.x - x0) +
                                  (game.z - z0) * (game.z - z0));
        CHECK(flown > 4.3f * 20.0f * STEP * 1.3f);
        game.x = x0;
        game.z = z0;
        for (int i = 0; i < 240 && game.flying; ++i)
            game_update(&game, INPUT_SNEAK, 0, STEP);
        CHECK(!game.flying);
        CHECK(game.grounded);
        CHECK(fabsf(feet(&game) - floor) < 0.01f);

        /* Two quick taps from the ground take off again; switching to
           survival cancels the flight and the body falls. */
        game_update(&game, INPUT_JUMP, INPUT_JUMP, STEP);
        game_update(&game, INPUT_JUMP, INPUT_JUMP, STEP);
        CHECK(game.flying);
        game_set_game_mode(&game, GAME_MODE_SURVIVAL);
        CHECK(!game.flying);
        for (int i = 0; i < 120 && !game.grounded; ++i)
            game_update(&game, 0, 0, STEP);
        CHECK(game.grounded);
    }

    game_free(&game);
    puts("all feel-pass checks passed");
    return 0;
}
