/* TNT end to end: the recipe's block, the fuse, the hole and the chain.
 *
 * On a flat stone arena: a TNT block is placed, flint and steel is aimed at it
 * and the place button pressed. The era's fuse is four seconds — the block
 * stands for them (the era swaps it for a flashing falling entity; a
 * stationary block is this device's substitute) and the blast then tears a
 * sphere like the creeper's, hurting the player who is standing too close.
 * Lighting an already-lit block is refused without spending a flint, and a
 * block that is mined away before its fuse runs out cancels its own blast.
 * The chain: a second TNT inside the first blast's radius is lit by it rather
 * than erased, and detonates four seconds later.
 *
 * Run with no arguments. Usage: test_tnt
 */
#include "game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_SEED 0x74071337u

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

static void advance(Game *game, float seconds) {
    for (float t = 0.0f; t < seconds; t += 0.05f)
        game_update(game, 0, 0, 0.05f);
}

static int arena_feet = 0;
static int arena_px = 0, arena_pz = 0;

/* Floor plus a tall clearance. The clearance has to reach well above the
   test cells: the natural surface around the spawn is sand, and sand above the
   arena falls into it on the first simulated frames (the ray then finds the
   fallen block instead of the charge — the first version of this test failed
   exactly that way). 16 cells up is past any dune the spawn terrain raises. */
static void lay_floor(Game *game) {
    for (int dx = -4; dx <= 10; ++dx) {
        for (int dz = -4; dz <= 10; ++dz) {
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
}

static void build_arena(Game *game) {
    arena_px = minenano_floorf(game->x);
    arena_pz = minenano_floorf(game->z);
    arena_feet = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    lay_floor(game);
    game->x = (float)arena_px + 0.5f;
    game->z = (float)arena_pz + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    /* Let anything the clearance unmoored settle, then lay the arena again so
       the test starts from the intended air, not from a fallen dune. */
    advance(game, 1.0f);
    lay_floor(game);
    advance(game, 0.2f);
    lay_floor(game);
}

static void face_block(Game *game, int x, int y, int z) {
    const float dx = (float)x + 0.5f - game->x;
    const float dy = (float)y + 0.5f - game->y;
    const float dz = (float)z + 0.5f - game->z;
    game->yaw = atan2f(dx, dz);
    game->pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
    game_update(game, 0, 0, 0.02f);   /* the frame that selects the target */
}

static int slot_of_item(Game *game, uint8_t kind, uint8_t id) {
    for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
        if (game->slots[i].count > 0 && game->slots[i].kind == kind &&
            game->slots[i].id == id)
            return i;
    }
    return -1;
}

/* How many fuse slots are lit. */
static int lit_fuses(const Game *game) {
    int lit = 0;
    for (int i = 0; i < PRIMED_TNT_LIMIT; ++i)
        if (game->primed_tnt[i].fuse > 0.0f) ++lit;
    return lit;
}

static int fuse_at(const Game *game, int x, int y, int z) {
    for (int i = 0; i < PRIMED_TNT_LIMIT; ++i)
        if (game->primed_tnt[i].fuse > 0.0f && game->primed_tnt[i].x == x &&
            game->primed_tnt[i].y == y && game->primed_tnt[i].z == z)
            return 1;
    return 0;
}

static int block_at(Game *game, int x, int y, int z) {
    return game_block(game, x, y, z);
}

/* Stands two cells back from (x, y, z) with a clear line of sight: the same
   z, feet on the arena floor, eye above. Every spark in this test goes
   through game_ray_target (REACH 5.0), so the body must be close and nothing
   may stand between the eye and the charge. */
static void stand_near(Game *game, int x, int y, int z) {
    game->x = (float)(x - 2) + 0.5f;
    game->z = (float)z + 0.5f;
    game->y = (float)y + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
}

int main(void) {
    Game game;
    new_game(&game, TEST_SEED);
    build_arena(&game);

    /* --- the ingredients the era needs are in the world ------------------ */
    CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL, 2) == 0);
    CHECK(game_hotbar_bind(&game, 0,
                           slot_of_item(&game, RECIPE_MATERIAL,
                                        ITEM_FLINT_AND_STEEL)) == 1);

    const int tx = arena_px + 4, ty = arena_feet, tz = arena_pz;
    const int health_before = game.health;

    /* --- the fuse: aim at TNT, one flint spent, block still standing ----- */
    CHECK(game_block(&game, tx, ty, tz) == BLOCK_AIR);
    CHECK(game_set_block(&game, tx, ty, tz, BLOCK_TNT) == WORLD_ACCESS_OK);
    CHECK(game_set_block(&game, tx + 1, ty, tz, BLOCK_COBBLESTONE) ==
          WORLD_ACCESS_OK);   /* behind the charge: torn, never occluding */
    CHECK(game_set_block(&game, tx, ty + 1, tz, BLOCK_COBBLESTONE) ==
          WORLD_ACCESS_OK);   /* above the charge: torn */
    CHECK(game_set_block(&game, tx, ty, tz + 1, BLOCK_COBBLESTONE) ==
          WORLD_ACCESS_OK);   /* beside it: torn */
    CHECK(game_set_block(&game, tx, ty, tz + 4, BLOCK_COBBLESTONE) ==
          WORLD_ACCESS_OK);   /* four cells out: survives */
    game.status_message = STATUS_NONE;
    stand_near(&game, tx, ty, tz);
    face_block(&game, tx, ty, tz);
    advance(&game, 0.3f);
    face_block(&game, tx, ty, tz);
    press(&game, INPUT_PLACE);
    CHECK(game.status_message == STATUS_TNT_LIT);
    CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL) == 1);
    CHECK(lit_fuses(&game) == 1);
    CHECK(fuse_at(&game, tx, ty, tz));
    CHECK(block_at(&game, tx, ty, tz) == BLOCK_TNT);   /* standing for now */

    /* A second spark on the same block is refused and spends nothing. */
    game.status_message = STATUS_NONE;
    advance(&game, 0.3f);
    face_block(&game, tx, ty, tz);
    press(&game, INPUT_PLACE);
    CHECK(game.status_message == STATUS_CANNOT_PLACE);
    CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL) == 1);
    CHECK(lit_fuses(&game) == 1);

    /* --- four seconds later: the hole, the neighbour, the survivor ------- */
    advance(&game, 4.2f);
    CHECK(block_at(&game, tx, ty, tz) == BLOCK_AIR);
    CHECK(block_at(&game, tx + 1, ty, tz) == BLOCK_AIR);
    CHECK(block_at(&game, tx, ty + 1, tz) == BLOCK_AIR);
    CHECK(block_at(&game, tx, ty, tz + 1) == BLOCK_AIR);
    CHECK(block_at(&game, tx, ty, tz + 4) == BLOCK_COBBLESTONE);
    CHECK(lit_fuses(&game) == 0);
    /* TNT is the player's own device: standing two cells away hurts. */
    CHECK(game.health < health_before);

    /* --- a block mined away cancels its own blast ------------------------ */
    const int cx = arena_px + 8, cy = arena_feet, cz = arena_pz;
    CHECK(game_block(&game, cx, cy, cz) == BLOCK_AIR);
    CHECK(game_set_block(&game, cx, cy, cz, BLOCK_TNT) == WORLD_ACCESS_OK);
    CHECK(game_set_block(&game, cx + 1, cy, cz, BLOCK_COBBLESTONE) ==
          WORLD_ACCESS_OK);
    stand_near(&game, cx, cy, cz);
    face_block(&game, cx, cy, cz);
    advance(&game, 0.3f);
    face_block(&game, cx, cy, cz);
    press(&game, INPUT_PLACE);
    CHECK(game.status_message == STATUS_TNT_LIT);
    CHECK(game_set_block(&game, cx, cy, cz, BLOCK_AIR) == WORLD_ACCESS_OK);
    advance(&game, 4.5f);
    CHECK(block_at(&game, cx + 1, cy, cz) == BLOCK_COBBLESTONE);
    CHECK(lit_fuses(&game) == 0);

    /* --- the chain: the first blast lights the second -------------------- */
    const int ax = arena_px + 2, ay = arena_feet, az = arena_pz + 8;
    const int bx = ax + 2;
    /* The cancel above spent the last steel: restock and rebind hotbar 0 so
       the chain's spark has something to spend. */
    CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL, 2) == 0);
    CHECK(game_hotbar_bind(&game, 0,
                           slot_of_item(&game, RECIPE_MATERIAL,
                                        ITEM_FLINT_AND_STEEL)) == 1);
    game.hotbar_index = 0;
    /* Top up: the first blast left the body hurt, and the chain's own blast
       must not kill mid-test — death now streams the spawn window like a
       load, which would freeze the second fuse and hang the chain. */
    game.health = MAX_PLAYER_HEALTH;
    CHECK(game_block(&game, ax, ay, az) == BLOCK_AIR);
    CHECK(game_set_block(&game, ax, ay, az, BLOCK_TNT) == WORLD_ACCESS_OK);
    CHECK(game_set_block(&game, bx, ay, az, BLOCK_TNT) == WORLD_ACCESS_OK);
    stand_near(&game, ax, ay, az);
    face_block(&game, ax, ay, az);
    advance(&game, 0.3f);
    face_block(&game, ax, ay, az);
    press(&game, INPUT_PLACE);
    CHECK(game.status_message == STATUS_TNT_LIT);
    CHECK(fuse_at(&game, ax, ay, az));
    advance(&game, 4.2f);
    /* The first is gone; the second was lit by its blast, not erased. */
    CHECK(block_at(&game, ax, ay, az) == BLOCK_AIR);
    CHECK(block_at(&game, bx, ay, az) == BLOCK_TNT);
    CHECK(fuse_at(&game, bx, ay, az));
    advance(&game, 4.2f);
    CHECK(block_at(&game, bx, ay, az) == BLOCK_AIR);
    CHECK(lit_fuses(&game) == 0);

    if (failures == 0)
        (void)printf("TNT: fuse, hole, refusal, cancel and chain, %d checks "
                     "passed\n", checks);
    else
        (void)printf("TNT: %d of %d checks failed\n", failures, checks);
    game_free(&game);
    return failures != 0;
}
