/* Minecarts and boats end to end: place, board, ride, detector power,
 * dismount, and a boat breaking on the rocks.
 *
 * On a flat stone arena: a rail line takes a placed cart, Select boards it,
 * holding forward rolls it down the line (player synced to the hull), a
 * detector under the line reads 15 while the hull stands on it, and Jump
 * steps off. A water pool takes a boat the same way; driving it into a
 * wall at speed shatters it into planks and sticks.
 *
 * Run with a private save directory. Usage: test_vehicles
 */
#include "game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_SEED 0x5eed0001u

static int failures = 0;
static int checks = 0;

#define CHECK(condition) do { \
    ++checks; \
    if (!(condition)) { \
        (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, \
                      #condition); \
        ++failures; \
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

static void press(Game *game, uint32_t pressed) {
    game_update(game, 0, pressed, 0.02f);
}

static void hold(Game *game, uint32_t held, float seconds) {
    for (float t = 0.0f; t < seconds; t += 0.05f)
        game_update(game, held, 0, 0.05f);
}

static int arena_feet = 0;
static int arena_px = 0, arena_pz = 0;

static void build_arena(Game *game) {
    arena_px = minenano_floorf(game->x);
    arena_pz = minenano_floorf(game->z);
    arena_feet = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    for (int dx = -6; dx <= 12; ++dx) {
        for (int dz = -6; dz <= 12; ++dz) {
            (void)game_set_block(game, arena_px + dx, arena_feet - 1,
                                 arena_pz + dz, BLOCK_STONE);
            (void)game_set_meta(game, arena_px + dx, arena_feet - 1,
                                arena_pz + dz, 0);
            for (int dy = 0; dy <= 8; ++dy) {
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
}

static void face_block(Game *game, int x, int y, int z) {
    const float dx = (float)x + 0.5f - game->x;
    const float dy = (float)y + 0.5f - game->y;
    const float dz = (float)z + 0.5f - game->z;
    game->yaw = atan2f(dx, dz);
    game->pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
    if (game->pitch > 1.3f) game->pitch = 1.3f;
    if (game->pitch < -1.3f) game->pitch = -1.3f;
    game_update(game, 0, 0, 0.02f);
}

static int slot_of_item(Game *game, uint8_t kind, uint8_t id) {
    for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
        if (game->slots[i].count > 0 && game->slots[i].kind == kind &&
            game->slots[i].id == id)
            return i;
    }
    return -1;
}

int main(void) {
    Game game;
    new_game(&game, 0x5eed0001u);
    build_arena(&game);

    /* --- Lay a rail line south (+z) with a detector mid-way ------------- */
    const int rx = arena_px, rz0 = arena_pz + 2;
    for (int i = 0; i < 8; ++i)
        CHECK(game_set_block(&game, rx, arena_feet, rz0 + i, BLOCK_RAIL) ==
              WORLD_ACCESS_OK);
    CHECK(game_set_block(&game, rx, arena_feet, rz0 + 4,
                         BLOCK_DETECTOR_RAIL) == WORLD_ACCESS_OK);

    /* --- A cart places onto the rail ------------------------------------ */
    CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_MINECART, 1) == 0);
    CHECK(game_hotbar_bind(&game, 0,
                           slot_of_item(&game, RECIPE_MATERIAL,
                                        ITEM_MINECART)) == 1);
    game.hotbar_index = 0;
    face_block(&game, rx, arena_feet, rz0);
    hold(&game, 0, 0.3f);
    face_block(&game, rx, arena_feet, rz0);
    press(&game, INPUT_PLACE);
    int cart = -1;
    for (int i = 0; i < VEHICLE_LIMIT; ++i)
        if (game.vehicles[i].alive &&
            game.vehicles[i].kind == VEHICLE_CART)
            cart = i;
    CHECK(cart >= 0);
    CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_MINECART) == 0);

    /* --- Select boards it ------------------------------------------------ */
    game.x = (float)rx + 0.5f;
    game.z = (float)rz0 - 1.5f;
    game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    face_block(&game, rx, arena_feet, rz0);
    hold(&game, 0, 0.2f);
    press(&game, INPUT_CRAFT);
    CHECK(game.riding == (uint8_t)(cart + 1));

    /* --- Holding forward rolls it down the line -------------------------- */
    game.yaw = 0.0f;
    game.pitch = 0.0f;
    const float z_before = game.vehicles[cart].z;
    hold(&game, INPUT_FORWARD, 3.0f);
    CHECK(game.riding == (uint8_t)(cart + 1));
    CHECK(game.vehicles[cart].z > z_before + 2.0f);
    /* The body rides the hull. */
    CHECK(fabsf(game.x - game.vehicles[cart].x) < 0.01f);
    CHECK(fabsf(game.z - game.vehicles[cart].z) < 0.01f);

    /* --- A detector under a standing hull reads full strength ------------ */
    {
        /* Park the hull exactly on the detector cell. */
        game.vehicles[cart].x = (float)rx + 0.5f;
        game.vehicles[cart].z = (float)(rz0 + 4) + 0.5f;
        game.vehicles[cart].vx = 0.0f;
        game.vehicles[cart].vz = 0.0f;
        game.x = game.vehicles[cart].x;
        game.z = game.vehicles[cart].z;
        CHECK(game_cell_power_level(&game, rx, arena_feet, rz0 + 4) == 15);
        CHECK(game_cell_is_powered(&game, rx, arena_feet, rz0 + 4));
    }

    /* --- Jump steps off --------------------------------------------------- */
    press(&game, INPUT_JUMP);
    CHECK(game.riding == 0);

    /* --- A boat places onto open water and floats it ---------------------- */
    const int qx = arena_px + 6, qz = arena_pz + 2;
    for (int dx = -1; dx <= 1; ++dx)
        for (int dz = -1; dz <= 1; ++dz) {
            CHECK(game_set_block(&game, qx + dx, arena_feet, qz + dz,
                                 BLOCK_WATER) == WORLD_ACCESS_OK);
            CHECK(game_set_meta(&game, qx + dx, arena_feet, qz + dz, 0) ==
                  WORLD_ACCESS_OK);
        }
    CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_BOAT, 1) == 0);
    CHECK(game_hotbar_bind(&game, 1,
                           slot_of_item(&game, RECIPE_MATERIAL,
                                        ITEM_BOAT)) == 1);
    game.hotbar_index = 1;
    game.x = (float)qx + 0.5f;
    game.z = (float)(qz - 2) + 0.5f;
    game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game.grounded = 1;
    game.vertical_velocity = 0.0f;
    face_block(&game, qx, arena_feet, qz);
    hold(&game, 0, 0.3f);
    face_block(&game, qx, arena_feet, qz);
    press(&game, INPUT_PLACE);
    int boat = -1;
    for (int i = 0; i < VEHICLE_LIMIT; ++i)
        if (game.vehicles[i].alive &&
            game.vehicles[i].kind == VEHICLE_BOAT)
            boat = i;
    CHECK(boat >= 0);
    CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_BOAT) == 0);

    /* --- Board and sail: it moves on water with the body aboard ----------- */
    face_block(&game, qx, arena_feet + 1, qz);
    hold(&game, 0, 0.2f);
    press(&game, INPUT_CRAFT);
    CHECK(game.riding == (uint8_t)(boat + 1));
    game.yaw = 0.0f;
    game.pitch = 0.0f;
    const float bz_before = game.vehicles[boat].z;
    hold(&game, INPUT_FORWARD, 2.0f);
    CHECK(game.vehicles[boat].z > bz_before + 1.0f);

    /* --- Ramming a wall at speed shatters the hull ------------------------ */
    const int wx = qx, wz = (int)game.vehicles[boat].z + 8;
    /* A canal from the pool to the wall: open water the whole way, so the
       hull arrives at speed instead of beaching at the pool's edge. */
    for (int z = qz - 1; z <= wz; ++z) {
        CHECK(game_set_block(&game, wx, arena_feet, z, BLOCK_WATER) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, wx, arena_feet, z, 0) == WORLD_ACCESS_OK);
    }
    for (int dy = 0; dy <= 2; ++dy)
        CHECK(game_set_block(&game, wx, arena_feet + dy, wz, BLOCK_STONE) ==
              WORLD_ACCESS_OK);
    hold(&game, INPUT_FORWARD, 6.0f);
    CHECK(!game.vehicles[boat].alive);
    CHECK(game.riding == 0);

    if (failures == 0)
        (void)printf("vehicles: place, board, ride, detector, sail and "
                     "shatter, %d checks passed\n",
                     checks);
    else
        (void)printf("vehicles: %d of %d checks failed\n", failures, checks);
    game_free(&game);
    return failures != 0;
}
