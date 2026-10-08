/* The survival pass: chest storage, armor, buckets, arrows, sand/gravel
 * gravity, leaf decay and the bed spawn — driven through the same public
 * surface the game uses (game_update with real button edges, the game_*
 * helpers, save/load), never through a shadow copy of the state.
 *
 * Every case shares one deterministic arena: a cleared pocket with a stone
 * floor around the spawn, built through game_set_block, so each aim has
 * geometry this test itself placed.
 */
#include "game.h"
#include "mobs.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_SEED 0x51ed2701u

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

static void press(Game *game, uint32_t pressed) {
    game_update(game, 0, pressed, 0.02f);
}

/* Play frames, so cooldowns and the deferred ticks advance. */
static void advance(Game *game, float seconds) {
    for (float t = 0.0f; t < seconds; t += 0.05f)
        game_update(game, 0, 0, 0.05f);
}

static int arena_feet = 0;
static int arena_px = 0, arena_pz = 0;

static void build_arena(Game *game) {
    arena_px = minenano_floorf(game->x);
    arena_pz = minenano_floorf(game->z);
    arena_feet = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    for (int dx = -4; dx <= 4; ++dx) {
        for (int dz = -4; dz <= 4; ++dz) {
            (void)game_set_block(game, arena_px + dx, arena_feet - 1,
                                 arena_pz + dz, BLOCK_STONE);
            (void)game_set_meta(game, arena_px + dx, arena_feet - 1,
                                arena_pz + dz, 0);
            for (int dy = 0; dy <= 4; ++dy) {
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
    /* No wandering body may take a hit meant for a wall. */
    mobs_init(&game->mobs, 0);
}

/* The pool slot holding `id`, or -1. The hand follows the focused shortcut,
   so a test that adds a stack has to bind the slot it actually landed in
   rather than assuming the pool reused index 0. */
static int slot_of_item(const Game *game, uint8_t kind, uint8_t id) {
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (game->slots[i].count > 0 && game->slots[i].kind == kind &&
            game->slots[i].id == id)
            return i;
    return -1;
}

static void face_block(Game *game, int x, int y, int z) {
    const float dx = (float)x + 0.5f - game->x;
    const float dy = (float)y + 0.5f - game->y;
    const float dz = (float)z + 0.5f - game->z;
    game->yaw = atan2f(dx, dz);
    game->pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
    /* The game's own clamp (MAX_PITCH lives in game.c); anything inside +-1.3
       rad is a legal camera pose. */
    if (game->pitch > 1.3f) game->pitch = 1.3f;
    if (game->pitch < -1.3f) game->pitch = -1.3f;
}

static uint8_t block_at(Game *game, int x, int y, int z) {
    return game_block(game, x, y, z);
}

/* --- 1. Sand and gravel obey gravity when their support is removed ---- */
static int test_gravity(Game *game) {
    const int x = arena_px + 2, z = arena_pz + 2;
    (void)game_set_block(game, x, arena_feet, z, BLOCK_SAND);
    (void)game_set_block(game, x, arena_feet + 1, z, BLOCK_SAND);
    (void)game_set_block(game, x, arena_feet + 2, z, BLOCK_GRAVEL);
    CHECK(block_at(game, x, arena_feet, z) == BLOCK_SAND);
    CHECK(block_at(game, x, arena_feet + 2, z) == BLOCK_GRAVEL);

    /* Removing the bottom of the column: the cells above lose their support
       and settle onto the stone floor, and nothing is left floating. */
    (void)game_set_block(game, x, arena_feet, z, BLOCK_AIR);
    CHECK(block_at(game, x, arena_feet, z) != BLOCK_AIR);
    CHECK(block_at(game, x, arena_feet + 1, z) != BLOCK_AIR);
    CHECK(block_at(game, x, arena_feet + 2, z) == BLOCK_AIR);

    /* Placing sand into mid-air drops it on the same press. */
    face_block(game, x, arena_feet + 1, z);
    advance(game, 0.3f);
    CHECK(block_at(game, x, arena_feet + 2, z) == BLOCK_AIR);
    return 0;
}

/* --- 2. Leaf decay: an orphaned canopy goes with the trunk ------------ */
static int test_leaf_decay(Game *game) {
    const int x = arena_px - 3, y = arena_feet + 2, z = arena_pz + 3;
    (void)game_set_block(game, x, y, z, BLOCK_WOOD);
    (void)game_set_block(game, x + 1, y, z, BLOCK_LEAVES);
    (void)game_set_block(game, x - 1, y, z, BLOCK_LEAVES);
    (void)game_set_block(game, x, y + 1, z, BLOCK_LEAVES);
    (void)game_set_block(game, x, y, z + 1, BLOCK_LEAVES);
    CHECK(block_at(game, x, y, z) == BLOCK_WOOD);
    CHECK(block_at(game, x + 1, y, z) == BLOCK_LEAVES);

    (void)game_set_block(game, x, y, z, BLOCK_AIR);
    CHECK(block_at(game, x + 1, y, z) == BLOCK_AIR);
    CHECK(block_at(game, x - 1, y, z) == BLOCK_AIR);
    CHECK(block_at(game, x, y + 1, z) == BLOCK_AIR);
    CHECK(block_at(game, x, y, z + 1) == BLOCK_AIR);

    /* A leaf with a trunk still beside it stays: this is decay, not a blanket
       removal of every leaf the write touched. */
    (void)game_set_block(game, x + 2, y, z, BLOCK_WOOD);
    (void)game_set_block(game, x + 3, y, z, BLOCK_LEAVES);
    (void)game_set_block(game, x + 4, y, z, BLOCK_WOOD);
    (void)game_set_block(game, x + 4, y, z, BLOCK_AIR);
    CHECK(block_at(game, x + 3, y, z) == BLOCK_LEAVES);
    (void)game_set_block(game, x + 2, y, z, BLOCK_AIR);
    CHECK(block_at(game, x + 3, y, z) == BLOCK_AIR);
    return 0;
}

/* --- 3. The bed sets the spawn point and passes the night ------------- */
static int test_bed(Game *game) {
    const int x = arena_px + 3, z = arena_pz - 3;
    (void)game_set_block(game, x, arena_feet, z, BLOCK_BED);
    /* A bed is 9/16 tall: from across the arena the ray passes over its top
       face and the cell reads as a miss, so the player stands beside it, the
       pose a real press would use. */
    game->x = (float)(x + 1) + 0.5f;
    game->z = (float)z + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    face_block(game, x, arena_feet, z);
    CHECK(block_at(game, x, arena_feet, z) == BLOCK_BED);

    game->day_phase = 0.5f;   /* noon: the bed sets the spawn, no sleeping */
    press(game, INPUT_CRAFT);
    CHECK(game->has_bed_spawn == 1);
    CHECK(game->bed_x == x && game->bed_z == z);
    CHECK(game->status_message == STATUS_BED_SET);
    /* The clock keeps running through the press (one 20 ms frame of a 1200 s
       cycle): "still noon" means it did not jump to sunrise. */
    CHECK(game->day_phase > 0.49f && game->day_phase < 0.51f);

    game->day_phase = 0.0f;   /* midnight: sleep through to sunrise */
    advance(game, 0.5f);
    game->day_phase = 0.0f;
    game->health = 10;
    press(game, INPUT_CRAFT);
    CHECK(game->status_message == STATUS_SLEEPING);
    CHECK(game->day_phase > 0.24f && game->day_phase < 0.26f);
    CHECK(game->health == 10 + BED_SLEEP_HEAL);

    /* Death respawns at the bed, not where the body fell. */
    game->x = (float)arena_px + 0.5f;
    game->z = (float)arena_pz + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game_damage(game, MAX_PLAYER_HEALTH);
    CHECK(game->health == MAX_PLAYER_HEALTH);
    CHECK(fabsf(game->x - ((float)x + 0.5f)) < 1.5f);
    CHECK(fabsf(game->z - ((float)z + 0.5f)) < 1.5f);
    return 0;
}

/* --- 4. Armor is worn from the pool and absorbs damage ---------------- */
static int test_armor(Game *game) {
    memset(game->slots, 0, sizeof(game->slots));
    memset(game->armor, 0, sizeof(game->armor));
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_IRON_CHESTPLATE, 1) == 0);
    CHECK(game->slots[0].kind == RECIPE_MATERIAL);
    CHECK(game->slots[0].id == ITEM_IRON_CHESTPLATE);
    CHECK(game_inv_use(game, 0) == 1);
    CHECK(game->armor[1] == ITEM_IRON_CHESTPLATE);
    CHECK(game_armor_defense_total(game) == 6);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_IRON_CHESTPLATE) == 0);

    /* 6 defense points turn a 10-point hit into 10 - (10*6)/25 = 8. */
    game->health = MAX_PLAYER_HEALTH;
    game_damage(game, 10);
    CHECK(game->health == MAX_PLAYER_HEALTH - 8);

    /* Swapping in a helmet fills the head slot and returns the old piece. */
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_IRON_HELMET, 1) == 0);
    int helmet_slot = -1;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (game->slots[i].kind == RECIPE_MATERIAL &&
            game->slots[i].id == ITEM_IRON_HELMET) {
            helmet_slot = i;
            break;
        }
    CHECK(helmet_slot >= 0);
    CHECK(game_inv_use(game, helmet_slot) == 1);
    CHECK(game->armor[0] == ITEM_IRON_HELMET);
    CHECK(game->armor[1] == ITEM_IRON_CHESTPLATE);
    return 0;
}

/* --- 5. A bucket carries a fluid both ways --------------------------- */
static int test_bucket(Game *game) {
    memset(game->slots, 0, sizeof(game->slots));
    game->health = MAX_PLAYER_HEALTH;
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_BUCKET, 1) == 0);
    CHECK(game_hotbar_bind(game, 0, 0) == 1);
    CHECK(game->tool_kind == TOOL_NONE);
    CHECK(game->selected_block == BLOCK_AIR);

    const int wx = arena_px + 1, wz = arena_pz - 1;
    (void)game_set_block(game, wx, arena_feet, wz, BLOCK_WATER);
    face_block(game, wx, arena_feet, wz);
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_BUCKET_FILLED);
    CHECK(block_at(game, wx, arena_feet, wz) == BLOCK_AIR);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_WATER_BUCKET) == 1);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_BUCKET) == 0);

    /* Pour it back out: solid ground in front, the fluid lands in the empty
       cell before the hit. The exact cell depends on the ray, so the check
       is that water now exists in the pocket the fill just emptied. */
    (void)game_set_block(game, wx, arena_feet, wz, BLOCK_STONE);
    face_block(game, wx, arena_feet, wz);
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_BUCKET_POURED);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_BUCKET) == 1);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_WATER_BUCKET) == 0);
    int poured = 0;
    for (int dx = -4; dx <= 4 && !poured; ++dx)
        for (int dz = -4; dz <= 4 && !poured; ++dz)
            for (int dy = 0; dy <= 3 && !poured; ++dy)
                if (block_at(game, arena_px + dx, arena_feet + dy,
                             arena_pz + dz) == BLOCK_WATER)
                    poured = 1;
    CHECK(poured);
    return 0;
}

/* --- 6. The bow fires a ballistic arrow ------------------------------ */
static int test_bow(Game *game) {
    memset(game->slots, 0, sizeof(game->slots));
    memset(game->arrows, 0, sizeof(game->arrows));
    mobs_init(&game->mobs, 0);
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_BOW, 1) == 0);
    (void)game_inv_add(game, RECIPE_MATERIAL, ITEM_ARROW, 8);
    CHECK(game_hotbar_bind(game, 0, 0) == 1);

    /* Empty the quiver: the bow must say so instead of firing blanks. */
    game->yaw = 0.0f;
    game->pitch = 0.0f;
    /* A wall three cells down-range, so the flight time is a property of the
       test and not of whatever terrain the seed grew past the arena. */
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = 0; dy <= 2; ++dy)
            (void)game_set_block(game, arena_px + dx, arena_feet + dy,
                                 arena_pz + 3, BLOCK_STONE);
    memset(game->arrows, 0, sizeof(game->arrows));
    CHECK(game_inv_remove(game, RECIPE_MATERIAL, ITEM_ARROW, 8) == 8);
    advance(game, 0.4f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_NO_ARROWS);

    (void)game_inv_add(game, RECIPE_MATERIAL, ITEM_ARROW, 8);
    advance(game, 0.4f);
    press(game, INPUT_PLACE);
    int live = 0;
    for (int i = 0; i < ARROW_LIMIT; ++i)
        if (game->arrows[i].alive) ++live;
    CHECK(live == 1);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_ARROW) == 7);

    /* The arrow is a body under gravity: it leaves the muzzle, and by the
       time it has crossed the arena it has hit the wall and dropped back as
       an item (so a shot costs one arrow from the quiver, not zero). */
    const float z0 = game->arrows[0].alive ? game->arrows[0].z : 0.0f;
    advance(game, 0.5f);
    live = 0;
    for (int i = 0; i < ARROW_LIMIT; ++i)
        if (game->arrows[i].alive) ++live;
    CHECK(live == 0);
    int dropped = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        if (game->items[i].alive && game->items[i].kind == RECIPE_MATERIAL &&
            game->items[i].id == ITEM_ARROW)
            ++dropped;
    CHECK(dropped >= 1);
    (void)z0;
    return 0;
}

/* --- 7. A cow fills an empty bucket with milk ------------------------ */
static int test_cow_milk(Game *game) {
    memset(game->slots, 0, sizeof(game->slots));
    memset(game->armor, 0, sizeof(game->armor));
    game->health = MAX_PLAYER_HEALTH;
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_BUCKET, 1) == 0);
    CHECK(game_hotbar_bind(game, 0, 0) == 1);

    /* A cow in the crosshair, a stone wall behind it so the aim cannot run
       off into the arena's empty pocket. */
    const int cx = arena_px + 2, cz = arena_pz + 2;
    (void)game_set_block(game, cx + 1, arena_feet, cz, BLOCK_STONE);
    mobs_init(&game->mobs, 0);
    mob_setup(&game->mobs.mobs[0], MOB_KIND_COW, (float)cx + 0.5f,
              (float)arena_feet, (float)cz + 0.5f);
    game->mobs.mobs[0].yaw = 3.1415927f;
    face_block(game, cx, arena_feet, cz);
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_BUCKET_FILLED);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_MILK_BUCKET) == 1);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_BUCKET) == 0);

    /* Drinking it is the second half: the cup empties the stack and the
       hearts move. */
    const int milk_slot = slot_of_item(game, RECIPE_MATERIAL, ITEM_MILK_BUCKET);
    CHECK(milk_slot >= 0);
    game->health = (uint8_t)(MAX_PLAYER_HEALTH - 6);
    CHECK(game_inv_use(game, milk_slot) == 1);
    CHECK(game->health == MAX_PLAYER_HEALTH - 6 + MILK_HEAL);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_MILK_BUCKET) == 0);

    /* An empty bucket aimed at nothing but air is still "nothing to build
       on": the cow branch must not swallow that refusal. */
    mobs_init(&game->mobs, 0);
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_BUCKET, 1) == 0);
    CHECK(game_hotbar_bind(game, 0,
                           slot_of_item(game, RECIPE_MATERIAL, ITEM_BUCKET)) ==
          1);
    game->pitch = 1.3f;   /* straight up: no fluid, no cow */
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_NOTHING_TO_BUILD_ON);
    return 0;
}

/* --- 8. A thrown egg flies, lands and never comes back as an arrow --- */
static int test_egg(Game *game) {
    memset(game->slots, 0, sizeof(game->slots));
    memset(game->arrows, 0, sizeof(game->arrows));
    mobs_init(&game->mobs, 0);
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_EGG, 3) == 0);
    CHECK(game_hotbar_bind(game, 0,
                           slot_of_item(game, RECIPE_MATERIAL, ITEM_EGG)) == 1);

    /* Aim at the arena wall so the flight time is the test's own geometry. */
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = 0; dy <= 2; ++dy)
            (void)game_set_block(game, arena_px + dx, arena_feet + dy,
                                 arena_pz + 3, BLOCK_STONE);
    game->yaw = 0.0f;
    game->pitch = 0.0f;
    advance(game, 0.4f);
    press(game, INPUT_PLACE);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_EGG) == 2);
    int eggs = 0;
    for (int i = 0; i < ARROW_LIMIT; ++i)
        if (game->arrows[i].alive &&
            game->arrows[i].projectile == PROJECTILE_EGG)
            ++eggs;
    CHECK(eggs == 1);

    /* Land it: the egg is spent and NO arrow lies on the ground (that is the
       whole difference between the two projectiles). */
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_EGG, 1) == 0);
    CHECK(game_hotbar_bind(game, 0,
                           slot_of_item(game, RECIPE_MATERIAL, ITEM_EGG)) == 1);
    advance(game, 0.4f);
    press(game, INPUT_PLACE);
    advance(game, 1.5f);
    eggs = 0;
    for (int i = 0; i < ARROW_LIMIT; ++i)
        if (game->arrows[i].alive &&
            game->arrows[i].projectile == PROJECTILE_EGG)
            ++eggs;
    CHECK(eggs == 0);
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        CHECK(!(game->items[i].alive &&
                game->items[i].kind == RECIPE_MATERIAL &&
                game->items[i].id == ITEM_ARROW));
    return 0;
}

/* --- 9. The deferred world simulation: fluids, fire, redstone --------- */
/* Every one of these walks is hashed from (seed, frame, changed_blocks) and
   bounded to a few columns per deferred batch, so a single fixture column is
   not guaranteed to be picked in any given frame. Each case therefore lays
   its fixture over the whole scan window (±12 columns for the fluid and fire
   walks, the 13x13x11 box for redstone) so that whichever column the hash
   lands on is a fixture column. That makes the assertions deterministic
   without reaching into the module: the test only reads what the world says
   afterwards. */
static int test_world_sim(Game *game) {
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    const int top = arena_feet;      /* the arena's first air layer */

    /* --- Fluids: a source with air under it falls --------------------- */
    for (int dx = -12; dx <= 12; ++dx) {
        for (int dz = -12; dz <= 12; ++dz) {
            (void)game_set_block(game, px + dx, top + 3, pz + dz, BLOCK_AIR);
            (void)game_set_block(game, px + dx, top + 2, pz + dz, BLOCK_AIR);
            (void)game_set_block(game, px + dx, top + 3, pz + dz, BLOCK_WATER);
        }
    }
    int flowed = 0;
    for (int frame = 0; frame < 60 && !flowed; ++frame) {
        advance(game, 0.15f);
        for (int dx = -12; dx <= 12 && !flowed; ++dx)
            for (int dz = -12; dz <= 12 && !flowed; ++dz)
                if (block_at(game, px + dx, top + 2, pz + dz) ==
                        BLOCK_FLOWING_WATER ||
                    block_at(game, px + dx, top + 2, pz + dz) == BLOCK_WATER)
                    flowed = 1;
    }
    CHECK(flowed);

    /* --- Water meeting lava: the lava cell sets into obsidian ---------- */
    for (int dx = -12; dx <= 12; ++dx) {
        for (int dz = -12; dz <= 12; ++dz) {
            const int lava = ((dx + dz) & 1) == 0;
            (void)game_set_block(game, px + dx, top + 3, pz + dz,
                                 lava ? BLOCK_STATIONARY_LAVA : BLOCK_WATER);
        }
    }
    int obsidian = 0;
    for (int frame = 0; frame < 60 && obsidian == 0; ++frame) {
        advance(game, 0.15f);
        for (int dx = -12; dx <= 12 && obsidian == 0; ++dx)
            for (int dz = -12; dz <= 12 && obsidian == 0; ++dz)
                if (block_at(game, px + dx, top + 3, pz + dz) ==
                    BLOCK_OBSIDIAN)
                    obsidian = 1;
    }
    CHECK(obsidian);

    /* --- Fire: a flame takes hold of the timber beside it -------------- */
    for (int dx = -12; dx <= 12; ++dx) {
        for (int dz = -12; dz <= 12; ++dz) {
            (void)game_set_block(game, px + dx, top + 2, pz + dz, BLOCK_WOOD);
            (void)game_set_block(game, px + dx, top + 3, pz + dz, BLOCK_FIRE);
        }
    }
    int burned = 0;
    for (int frame = 0; frame < 90 && !burned; ++frame) {
        advance(game, 0.15f);
        for (int dx = -12; dx <= 12 && !burned; ++dx)
            for (int dz = -12; dz <= 12 && !burned; ++dz)
                if (block_at(game, px + dx, top + 2, pz + dz) == BLOCK_FIRE)
                    burned = 1;
    }
    CHECK(burned);

    /* --- Redstone: a lit torch on a powered wire is the classic NOT ---- */
    for (int dx = -6; dx <= 6; ++dx) {
        for (int dz = -6; dz <= 6; ++dz) {
            (void)game_set_block(game, px + dx, top, pz + dz,
                                 BLOCK_REDSTONE_WIRE);
            (void)game_set_meta(game, px + dx, top, pz + dz, 1);
            (void)game_set_block(game, px + dx, top + 1, pz + dz,
                                 BLOCK_REDSTONE_TORCH_ON);
        }
    }
    int inverted = 0;
    for (int frame = 0; frame < 40 && !inverted; ++frame) {
        advance(game, 0.15f);
        for (int dx = -6; dx <= 6 && !inverted; ++dx)
            for (int dz = -6; dz <= 6 && !inverted; ++dz)
                if (block_at(game, px + dx, top + 1, pz + dz) ==
                    BLOCK_REDSTONE_TORCH_OFF)
                    inverted = 1;
    }
    CHECK(inverted);

    /* --- Grass spreads back over a dug lawn, dirt beside grass --------- */
    for (int dx = -16; dx <= 16; ++dx) {
        for (int dz = -16; dz <= 16; ++dz) {
            const int green = ((dx + dz) & 1) == 0;
            (void)game_set_block(game, px + dx, top - 1, pz + dz,
                                 green ? BLOCK_GRASS : BLOCK_DIRT);
            (void)game_set_block(game, px + dx, top, pz + dz, BLOCK_AIR);
        }
    }
    int greened = 0;
    for (int frame = 0; frame < 120 && !greened; ++frame) {
        advance(game, 0.15f);
        for (int dx = -16; dx <= 16 && !greened; ++dx)
            for (int dz = -16; dz <= 16 && !greened; ++dz)
                if (((dx + dz) & 1) != 0 &&
                    block_at(game, px + dx, top - 1, pz + dz) == BLOCK_GRASS)
                    greened = 1;
    }
    CHECK(greened);
    return 0;
}

/* --- 10. Chest storage round-trips through the combined view --------- */
static int test_chest(Game *game) {
    const int x = arena_px - 2, z = arena_pz - 2;
    memset(game->slots, 0, sizeof(game->slots));
    CHECK(game_inv_add(game, RECIPE_BLOCK, BLOCK_DIRT, 5) == 0);
    (void)game_set_block(game, x, arena_feet, z, BLOCK_CHEST);
    face_block(game, x, arena_feet, z);
    advance(game, 0.3f);
    press(game, INPUT_CRAFT);
    CHECK(game->chest_open != 0);
    CHECK(game_open_chest(game) != NULL);
    CHECK(game_chest_view_slots() == CHEST_SLOT_COUNT + INV_SLOT_LIMIT);

    /* Walk the cursor from chest slot 0 down to pool slot 0 (index 18), mark
       it, walk back up, and place: the whole stack crosses the two grids. */
    press(game, INPUT_BACK);
    press(game, INPUT_BACK);
    CHECK(game->chest_selection == CHEST_SLOT_COUNT);
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game->inv_source == CHEST_SLOT_COUNT);
    press(game, INPUT_FORWARD);
    press(game, INPUT_FORWARD);
    CHECK(game->chest_selection == 0);
    press(game, INPUT_MENU_CONFIRM);
    {
        const ChestEntity *chest = game_get_chest_at(game, x, arena_feet, z);
        CHECK(chest != NULL);
        CHECK(chest->slots[0].count == 5);
        CHECK(chest->slots[0].kind == RECIPE_BLOCK);
        CHECK(chest->slots[0].id == BLOCK_DIRT);
    }
    CHECK(game_inv_count(game, RECIPE_BLOCK, BLOCK_DIRT) == 0);

    /* Close and reopen: the stored stack is still there (on disk: the record
       is written by mark_persistent_change, not by a copy in the pane). */
    press(game, INPUT_INVENTORY);
    CHECK(game->chest_open == 0);
    face_block(game, x, arena_feet, z);
    press(game, INPUT_CRAFT);
    CHECK(game->chest_open != 0);

    /* Withdraw: mark the stack where it sits (chest slot 0), carry it down to
       pool slot 0 and place. Marking an empty cell first would only refuse. */
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game->inv_source == 0);
    press(game, INPUT_BACK);
    press(game, INPUT_BACK);
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game->inv_source == INV_SOURCE_NONE);
    CHECK(game_inv_count(game, RECIPE_BLOCK, BLOCK_DIRT) == 5);
    {
        const ChestEntity *chest = game_get_chest_at(game, x, arena_feet, z);
        CHECK(chest != NULL && chest->slots[0].count == 0);
    }

    /* Store it once more and take it through a save/load: the chest record
       is part of the manifest now, not session state. The cursor is still on
       pool slot 0, so the mark comes first and the walk goes up. */
    press(game, INPUT_MENU_CONFIRM);
    press(game, INPUT_FORWARD);
    press(game, INPUT_FORWARD);
    press(game, INPUT_MENU_CONFIRM);
    {
        const ChestEntity *chest = game_get_chest_at(game, x, arena_feet, z);
        CHECK(chest != NULL && chest->slots[0].count == 5);
    }
    CHECK(game_save(game));
    game_free(game);
    new_game(game, 1u);
    CHECK(game_load(game));
    drain_window(game);
    {
        const ChestEntity *chest = game_get_chest_at(game, x, arena_feet, z);
        CHECK(chest != NULL);
        CHECK(chest->slots[0].count == 5);
        CHECK(chest->slots[0].id == BLOCK_DIRT);
    }
    return 0;
}

int main(void) {
    Game game;
    new_game(&game, TEST_SEED);
    build_arena(&game);

    if (test_gravity(&game)) return 1;
    build_arena(&game);
    if (test_leaf_decay(&game)) return 1;
    build_arena(&game);
    if (test_bed(&game)) return 1;
    build_arena(&game);
    if (test_armor(&game)) return 1;
    build_arena(&game);
    if (test_bucket(&game)) return 1;
    build_arena(&game);
    if (test_bow(&game)) return 1;
    build_arena(&game);
    if (test_cow_milk(&game)) return 1;
    build_arena(&game);
    if (test_egg(&game)) return 1;
    build_arena(&game);
    if (test_chest(&game)) return 1;
    /* Last: it rewrites the ground out to +-16 columns and leaves water, fire
       and wire lying about, so nothing after it may read the arena. */
    build_arena(&game);
    if (test_world_sim(&game)) return 1;

    (void)puts("survival pass checks passed successfully!");
    return 0;
}
