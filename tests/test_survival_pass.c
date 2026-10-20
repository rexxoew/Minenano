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
#include "shapes.h"
#include "world.h"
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
    /* Six, not four: a world now opens beside a tree (the spawn bias), so the
       pocket has to clear the trunk and canopy it can land next to — the leaf
       decay case below reads "is any log within reach" and a leftover trunk
       from the opening scene would answer it. */
    for (int dx = -6; dx <= 6; ++dx) {
        for (int dz = -6; dz <= 6; ++dz) {
            (void)game_set_block(game, arena_px + dx, arena_feet - 1,
                                 arena_pz + dz, BLOCK_STONE);
            (void)game_set_meta(game, arena_px + dx, arena_feet - 1,
                                arena_pz + dz, 0);
            /* Eight up, not four: leaf decay looks a few cells around, so a
               canopy left overhead would answer its neighbour test. */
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

/* Sound recorder: game_set_audio routes every fired event here, so behavior
   tests assert the shot/hit actually sang (NULL everywhere else keeps the
   suite silent). The mask records every voice in the window: background
   ambience (rain patter, mob idle calls) may sing too, so membership — not
   last-wins — is the assertion. */
static int heard_sound = -1;
static unsigned heard_mask = 0;

static void hear_sound(int sound) {
    heard_sound = sound;
    if (sound >= 0 && sound < 32) heard_mask |= 1u << (unsigned)sound;
}

static void hear_reset(void) {
    heard_sound = -1;
    heard_mask = 0;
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
static int falling_alive(Game *game) {
    int n = 0;
    for (int i = 0; i < FALLING_LIMIT; ++i)
        if (game->falling[i].alive) ++n;
    return n;
}

static int test_gravity(Game *game) {
    const int x = arena_px + 2, z = arena_pz + 2;
    (void)game_set_block(game, x, arena_feet, z, BLOCK_SAND);
    (void)game_set_block(game, x, arena_feet + 1, z, BLOCK_SAND);
    (void)game_set_block(game, x, arena_feet + 2, z, BLOCK_GRAVEL);
    CHECK(block_at(game, x, arena_feet, z) == BLOCK_SAND);
    CHECK(block_at(game, x, arena_feet + 2, z) == BLOCK_GRAVEL);

    /* Removing the bottom of the column: the cells above become falling
       entities on the spot (their cells read air immediately — the fall is
       motion now, not a teleport), then settle onto the stone floor with
       nothing left floating and no entities left behind. */
    (void)game_set_block(game, x, arena_feet, z, BLOCK_AIR);
    CHECK(block_at(game, x, arena_feet + 1, z) == BLOCK_AIR);
    CHECK(block_at(game, x, arena_feet + 2, z) == BLOCK_AIR);
    CHECK(falling_alive(game) == 2);
    advance(game, 2.0f);
    CHECK(falling_alive(game) == 0);
    CHECK(block_at(game, x, arena_feet, z) == BLOCK_SAND);
    CHECK(block_at(game, x, arena_feet + 1, z) == BLOCK_GRAVEL);
    CHECK(block_at(game, x, arena_feet + 2, z) == BLOCK_AIR);

    /* Placing sand into mid-air starts a fall on the same press: the cell
       stays air while the cube is in flight, then lands on the floor. */
    memset(game->slots, 0, sizeof(game->slots));
    CHECK(game_inv_add(game, RECIPE_BLOCK, BLOCK_SAND, 4) == 0);
    game->selected_block = BLOCK_SAND;
    face_block(game, x, arena_feet + 1, z);
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(falling_alive(game) == 1);
    CHECK(block_at(game, x, arena_feet + 2, z) == BLOCK_AIR);
    advance(game, 2.0f);
    CHECK(falling_alive(game) == 0);
    CHECK(block_at(game, x, arena_feet + 2, z) == BLOCK_AIR);
    {
        /* The placed cube landed on the floor beside the column. */
        int landed = 0;
        landed += block_at(game, x + 1, arena_feet, z) == BLOCK_SAND;
        landed += block_at(game, x - 1, arena_feet, z) == BLOCK_SAND;
        landed += block_at(game, x, arena_feet, z + 1) == BLOCK_SAND;
        landed += block_at(game, x, arena_feet, z - 1) == BLOCK_SAND;
        CHECK(landed == 1);
    }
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

    /* Midnight with a zombie 4 blocks away: the era refuses the sleep
       ("you may not rest now"), the clock does not jump and nothing heals.
       The spawn still sits on the bed. A pigman at the same distance is
       neutral and does not count. */
    game->day_phase = 0.0f;
    mobs_init(&game->mobs, 0);
    mob_setup(&game->mobs.mobs[0], MOB_KIND_ZOMBIE, game->x + 4.0f,
              (float)arena_feet, game->z);
    game->mobs.mobs[0].alive = 1;
    game->health = 10;
    press(game, INPUT_CRAFT);
    CHECK(game->status_message == STATUS_MONSTERS_NEARBY);
    CHECK(game->day_phase < 0.05f || game->day_phase > 0.95f);
    CHECK(game->health == 10);
    CHECK(game->has_bed_spawn == 1 && game->bed_x == x && game->bed_z == z);
    CHECK(strcmp(game_status_text(STATUS_MONSTERS_NEARBY), "MONSTERS NEARBY") == 0);
    /* Beyond 8 blocks the zombie no longer bars the bed. */
    CHECK(!mobs_hostile_near(&game->mobs, game->x + 12.5f, (float)arena_feet,
                             game->z, BED_MONSTER_RADIUS, BED_MONSTER_HEIGHT));
    mob_setup(&game->mobs.mobs[0], MOB_KIND_ZOMBIE_PIGMAN, game->x + 4.0f,
              (float)arena_feet, game->z);
    game->mobs.mobs[0].alive = 1;
    CHECK(!mobs_hostile_near(&game->mobs, game->x, (float)arena_feet, game->z,
                             BED_MONSTER_RADIUS, BED_MONSTER_HEIGHT));

    game->day_phase = 0.0f;   /* midnight, room clear: sleep to sunrise */
    mobs_init(&game->mobs, 0);
    advance(game, 0.5f);
    game->day_phase = 0.0f;
    game->health = 10;
    mobs_init(&game->mobs, 0);   /* nothing the night spawned stays near */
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

/* --- 3b. Fall death without a bed: world-spawn respawn, window follows - */
static int test_fall_death_respawn(Game *game) {
    /* The no-bed path (test_bed covers the bed anchor): lethal damage lands
       exactly like a 45-block fall does, through game_damage. */
    game->has_bed_spawn = 0;
    game->health = MAX_PLAYER_HEALTH;
    game_damage(game, MAX_PLAYER_HEALTH);
    CHECK(game->health == MAX_PLAYER_HEALTH);
    CHECK(game->status_message == STATUS_RESPAWNED);
    /* The destination streams like a load first: physics frozen meanwhile,
       so the body never simulates against an incomplete window. */
    CHECK(!game->world_ready);
    drain_window(game);
    CHECK(game->world_ready == 1);
    /* Pose valid: grounded, supported, standing in a ready chunk. */
    CHECK(game->grounded);
    {
        const int pcx = minenano_floorf(game->x) >> 4;
        const int pcz = minenano_floorf(game->z) >> 4;
        CHECK(world_chunk_is_ready(game->world, pcx, pcz));
    }
    /* No wedge afterwards: frames run, window stays up, nobody bleeds. */
    for (int f = 0; f < 60; ++f) {
        game_update(game, 0, 0, 0.02f);
        if (game_load_progress(game) == WORLD_STEP_ERROR) break;
    }
    CHECK(game->world_ready == 1);
    CHECK(game->health == MAX_PLAYER_HEALTH);
    CHECK(game->grounded);
    return 0;
}

/* --- 4. Armor is worn from the pool and absorbs damage ---------------- */
static int test_armor_wear(Game *game);
static int test_armor(Game *game) {
    memset(game->slots, 0, sizeof(game->slots));
    memset(game->armor, 0, sizeof(game->armor));
    memset(game->armor_durability, 0, sizeof(game->armor_durability));
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_IRON_CHESTPLATE, 1) == 0);
    CHECK(game->slots[0].kind == RECIPE_MATERIAL);
    CHECK(game->slots[0].id == ITEM_IRON_CHESTPLATE);
    CHECK(game_inv_use(game, 0) == 1);
    CHECK(game->armor[1] == ITEM_IRON_CHESTPLATE);
    CHECK(game->armor_durability[1] == 240);
    CHECK(game_armor_defense_total(game) == 6);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_IRON_CHESTPLATE) == 0);

    /* 6 defense points turn a 10-point hit into 10 - (10*6)/25 = 8, and the
       hit wears the piece by one. */
    game->health = MAX_PLAYER_HEALTH;
    game_damage(game, 10);
    CHECK(game->health == MAX_PLAYER_HEALTH - 8);
    CHECK(game->armor_durability[1] == 239);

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
    return test_armor_wear(game);
}

/* --- 4b. Armor wears out and the swap keeps the remainder ----------- */
static int test_armor_wear(Game *game) {
    memset(game->slots, 0, sizeof(game->slots));
    memset(game->armor, 0, sizeof(game->armor));
    memset(game->armor_durability, 0, sizeof(game->armor_durability));
    game->game_mode = GAME_MODE_SURVIVAL;
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_LEATHER_BOOTS, 1) == 0);
    CHECK(game_inv_use(game, 0) == 1);
    CHECK(game->armor[3] == ITEM_LEATHER_BOOTS);
    CHECK(game->armor_durability[3] == 65);

    /* Grind it down to 2 hits left: each damaging hit wears by one. */
    for (int i = 0; i < 63; ++i) {
        game->health = MAX_PLAYER_HEALTH;
        game_damage(game, 5);
        CHECK(game->armor[3] == ITEM_LEATHER_BOOTS);
    }
    CHECK(game->armor_durability[3] == 2);

    /* Swapping in a fresh pair parks the worn one in the pool with its
       remainder, not repaired and not merged. */
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_LEATHER_BOOTS, 1) == 0);
    int fresh = -1;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (game->slots[i].kind == RECIPE_MATERIAL &&
            game->slots[i].id == ITEM_LEATHER_BOOTS &&
            game->slots[i].durability == 0) {
            fresh = i;
            break;
        }
    CHECK(fresh >= 0);
    CHECK(game_inv_use(game, fresh) == 1);
    CHECK(game->armor_durability[3] == 65);
    int worn_slot = -1;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (game->slots[i].kind == RECIPE_MATERIAL &&
            game->slots[i].id == ITEM_LEATHER_BOOTS &&
            game->slots[i].count > 0) {
            worn_slot = i;
            break;
        }
    CHECK(worn_slot >= 0);
    CHECK(game->slots[worn_slot].durability == 2);

    /* Re-equipping the worn pair restores its 2 hits, and two more hits
       break it off with the toast (defense drops with it). */
    CHECK(game_inv_use(game, worn_slot) == 1);
    CHECK(game->armor_durability[3] == 2);
    game->health = MAX_PLAYER_HEALTH;
    game_damage(game, 5);
    CHECK(game->armor[3] == ITEM_LEATHER_BOOTS);
    CHECK(game->armor_durability[3] == 1);
    game->health = MAX_PLAYER_HEALTH;
    game_damage(game, 5);
    CHECK(game->armor[3] == 0);
    CHECK(game->armor_durability[3] == 0);
    CHECK(game_armor_defense_total(game) == 0);
    CHECK(game->status_message == STATUS_ARMOR_BROKE);

    /* Wear persists through a save/load round-trip. */
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_IRON_HELMET, 1) == 0);
    int hs = -1;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (game->slots[i].kind == RECIPE_MATERIAL &&
            game->slots[i].id == ITEM_IRON_HELMET) {
            hs = i;
            break;
        }
    CHECK(hs >= 0);
    CHECK(game_inv_use(game, hs) == 1);
    game->health = MAX_PLAYER_HEALTH;
    game_damage(game, 5);
    game_damage(game, 5);
    CHECK(game->armor_durability[0] == 163);
    CHECK(game_save(game));
    game_free(game);
    new_game(game, 1u);
    CHECK(game_load(game));
    drain_window(game);
    CHECK(game->armor[0] == ITEM_IRON_HELMET);
    CHECK(game->armor_durability[0] == 163);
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
    game_set_audio(hear_sound);
    hear_reset();
    press(game, INPUT_PLACE);
    CHECK((heard_mask & (1u << (unsigned)MINENANO_SOUND_SHOOT)) != 0);
    game_set_audio(NULL);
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

    /* Walk-over pickup: the magnet (3 blocks) drags the stuck shaft in and
       the quiver is whole again — a shot the wall stops costs nothing when
       collected. */
    advance(game, 4.0f);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_ARROW) == 8);
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        CHECK(!(game->items[i].alive &&
                game->items[i].kind == RECIPE_MATERIAL &&
                game->items[i].id == ITEM_ARROW));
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

    /* A swing at the cow connects: the cow cries in its own voice (melee
       range, full volume) and the animal bolts. */
    mobs_init(&game->mobs, 0);
    mob_setup(&game->mobs.mobs[0], MOB_KIND_COW, (float)cx + 0.5f,
              (float)arena_feet, (float)cz + 0.5f);
    face_block(game, cx, arena_feet, cz);
    advance(game, 0.3f);
    game_set_audio(hear_sound);
    hear_reset();
    press(game, INPUT_BREAK);
    CHECK((heard_mask & (1u << (unsigned)MINENANO_SOUND_COW)) != 0);
    game_set_audio(NULL);
    return 0;
}

/* --- 7b. Shears take a sheep's fleece; grazing grass grows it back --- */
static int count_wool_drops(const Game *game) {
    int n = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        if (game->items[i].alive && game->items[i].kind == RECIPE_BLOCK &&
            game->items[i].id == BLOCK_WOOL)
            n += game->items[i].count;
    return n;
}

static int test_shear_sheep(Game *game) {
    memset(game->slots, 0, sizeof(game->slots));
    memset(game->items, 0, sizeof(game->items));
    game->item_count = 0;
    game->slots[0].kind = RECIPE_TOOL;
    game->slots[0].id = TOOL_OUTPUT(TOOL_SHEARS, TIER_SHEARS);
    game->slots[0].count = 1;
    game->slots[0].durability = 200;
    CHECK(game_hotbar_bind(game, 0, 0) == 1);
    game_sync_hand(game);
    CHECK(game->tool_kind == TOOL_SHEARS);

    const int cx = arena_px + 2, cz = arena_pz + 2;
    (void)game_set_block(game, cx + 1, arena_feet, cz, BLOCK_STONE);
    mobs_init(&game->mobs, 0);
    Mob *sheep = &game->mobs.mobs[0];
    mob_setup(sheep, MOB_KIND_SHEEP, (float)cx + 0.5f, (float)arena_feet,
              (float)cz + 0.5f);
    sheep->ai_state = MOB_AI_IDLE;
    sheep->state_timer = 30.0f;
    face_block(game, cx, arena_feet, cz);
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_SHEARED);
    CHECK(sheep->alive && sheep->sheared == 1);
    CHECK(game->slots[0].durability == 199);
    const int wool = count_wool_drops(game);
    CHECK(wool >= 1 && wool <= 3);

    /* A bare sheep gives nothing more. */
    advance(game, 0.5f);
    sheep->ai_state = MOB_AI_IDLE;
    sheep->state_timer = 30.0f;
    face_block(game, cx, arena_feet, cz);
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_ALREADY_SHEARED);
    CHECK(count_wool_drops(game) == wool);

    /* Grazing a grass block regrows the fleece and leaves dirt behind. */
    (void)game_set_block(game, minenano_floorf(sheep->x), arena_feet - 1,
                         minenano_floorf(sheep->z), BLOCK_GRASS);
    sheep->ai_state = MOB_AI_IDLE;
    sheep->state_timer = 30.0f;
    sheep->graze_timer = 0.1f;
    advance(game, 0.5f);
    CHECK(sheep->sheared == 0);
    CHECK(game_block(game, minenano_floorf(sheep->x), arena_feet - 1,
                     minenano_floorf(sheep->z)) == BLOCK_DIRT);
    mobs_init(&game->mobs, 0);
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

/* --- 9b. Flint and steel lights the aimed cell ----------------------- */
static int test_flint(Game *game) {
    const int x = arena_px + 1, z = arena_pz - 2;
    memset(game->slots, 0, sizeof(game->slots));
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL, 2) == 0);
    CHECK(game_hotbar_bind(game, 0,
                           slot_of_item(game, RECIPE_MATERIAL,
                                        ITEM_FLINT_AND_STEEL)) == 1);
    (void)game_set_block(game, x, arena_feet, z, BLOCK_STONE);
    face_block(game, x, arena_feet, z);
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_FIRE_LIT);
    /* One spark spent, and exactly one of the six neighbours burns. */
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL) == 1);
    int burning = 0;
    static const int DX[6] = {1, -1, 0, 0, 0, 0};
    static const int DY[6] = {0, 0, 1, -1, 0, 0};
    static const int DZ[6] = {0, 0, 0, 0, 1, -1};
    int fx = x, fy = arena_feet, fz = z;
    for (int n = 0; n < 6; ++n) {
        if (game_block(game, x + DX[n], arena_feet + DY[n], z + DZ[n]) ==
            BLOCK_FIRE) {
            ++burning;
            fx = x + DX[n];
            fy = arena_feet + DY[n];
            fz = z + DZ[n];
        }
    }
    CHECK(burning == 1);

    /* Aiming at the sky refuses without spending the last steel. */
    game->pitch = 1.3f;
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    CHECK(game->status_message == STATUS_CANNOT_PLACE);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL) == 1);
    (void)game_set_block(game, fx, fy, fz, BLOCK_AIR);
    game->pitch = 0.0f;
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

    /* --- Repeater: a delay, not a source ------------------------------ */
    /* Clear the NOT fixture above (its powered wires would hold any input
       high), then lay lever -> repeater -> wire in a row. */
    for (int dx = -6; dx <= 6; ++dx)
        for (int dz = -6; dz <= 6; ++dz)
            for (int dy = 0; dy <= 1; ++dy) {
                (void)game_set_block(game, px + dx, top + dy, pz + dz,
                                     BLOCK_AIR);
                (void)game_set_meta(game, px + dx, top + dy, pz + dz, 0);
            }
    (void)game_set_block(game, px - 3, top, pz, BLOCK_LEVER);
    (void)game_set_meta(game, px - 3, top, pz, 1);
    (void)game_set_block(game, px - 2, top, pz, BLOCK_REDSTONE_REPEATER_OFF);
    (void)game_set_meta(game, px - 2, top, pz, 0);
    (void)game_set_block(game, px - 1, top, pz, BLOCK_REDSTONE_WIRE);
    (void)game_set_meta(game, px - 1, top, pz, 0);
    CHECK(block_at(game, px - 2, top, pz) == BLOCK_REDSTONE_REPEATER_OFF);
    /* One batch is not enough: the output lags the input (delay proof). */
    advance(game, 0.1f);
    CHECK(block_at(game, px - 2, top, pz) == BLOCK_REDSTONE_REPEATER_OFF);
    /* After a few batches the repeater follows high and powers its wire. */
    advance(game, 0.6f);
    CHECK(block_at(game, px - 2, top, pz) == BLOCK_REDSTONE_REPEATER_ON);
    {
        uint8_t meta = 0;
        CHECK(world_get_meta(game->world, px - 1, top, pz, &meta) ==
              WORLD_ACCESS_OK);
        /* Powered means a level above zero, not bit 0: the repeater drives
           15, so this wire settles at 14. */
        CHECK((meta & 0xFu) != 0);
    }
    /* Falling edge lags the same way, and the circuit does not latch: once
       the lever drops, the middle wire is held by the repeater alone and
       stops counting as input. */
    (void)game_set_meta(game, px - 3, top, pz, 0);
    advance(game, 0.1f);
    CHECK(block_at(game, px - 2, top, pz) == BLOCK_REDSTONE_REPEATER_ON);
    advance(game, 0.6f);
    CHECK(block_at(game, px - 2, top, pz) == BLOCK_REDSTONE_REPEATER_OFF);
    {
        uint8_t meta = 0;
        CHECK(world_get_meta(game->world, px - 1, top, pz, &meta) ==
              WORLD_ACCESS_OK);
        CHECK((meta & 0xFu) == 0);
    }
    advance(game, 0.6f);
    CHECK(block_at(game, px - 2, top, pz) == BLOCK_REDSTONE_REPEATER_OFF);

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

/* --- 9c. Doors swing by hand (wood) and by wire (both) -------------- */
static uint8_t door_meta(Game *game, int x, int y, int z) {
    uint8_t meta = 0xff;
    if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
        return 0xff;
    return meta;
}

static int test_door(Game *game) {
    const int x = arena_px - 1, z = arena_pz - 1;
    /* A facing-0 wood door: lower meta 0, upper UPPER. */
    (void)game_set_block(game, x, arena_feet, z, BLOCK_WOOD_DOOR);
    (void)game_set_meta(game, x, arena_feet, z, 0);
    (void)game_set_block(game, x, arena_feet + 1, z, BLOCK_WOOD_DOOR);
    (void)game_set_meta(game, x, arena_feet + 1, z, SHAPE_META_DOOR_UPPER);
    face_block(game, x, arena_feet, z);
    advance(game, 0.3f);

    /* Hand toggle opens both halves, and again closes them. */
    press(game, INPUT_CRAFT);
    CHECK((door_meta(game, x, arena_feet, z) & SHAPE_META_DOOR_OPEN) != 0);
    CHECK((door_meta(game, x, arena_feet + 1, z) & SHAPE_META_DOOR_OPEN) != 0);
    press(game, INPUT_CRAFT);
    CHECK((door_meta(game, x, arena_feet, z) & SHAPE_META_DOOR_OPEN) == 0);
    CHECK((door_meta(game, x, arena_feet + 1, z) & SHAPE_META_DOOR_OPEN) == 0);

    /* An iron door ignores the hand. */
    (void)game_set_block(game, x, arena_feet, z, BLOCK_IRON_DOOR);
    (void)game_set_meta(game, x, arena_feet, z, 0);
    (void)game_set_block(game, x, arena_feet + 1, z, BLOCK_IRON_DOOR);
    (void)game_set_meta(game, x, arena_feet + 1, z, SHAPE_META_DOOR_UPPER);
    face_block(game, x, arena_feet, z);
    advance(game, 0.3f);
    press(game, INPUT_CRAFT);
    CHECK((door_meta(game, x, arena_feet, z) & SHAPE_META_DOOR_OPEN) == 0);

    /* Wire opens iron: a live lever beside the lower half. */
    (void)game_set_block(game, x + 1, arena_feet, z, BLOCK_LEVER);
    (void)game_set_meta(game, x + 1, arena_feet, z, 1);
    advance(game, 0.3f);
    CHECK((door_meta(game, x, arena_feet, z) & SHAPE_META_DOOR_OPEN) != 0);
    CHECK((door_meta(game, x, arena_feet + 1, z) & SHAPE_META_DOOR_OPEN) != 0);

    /* Unpowering closes what stands — doors track the power state, so a
       wired-open door shuts when the wire goes dead. */
    (void)game_set_meta(game, x + 1, arena_feet, z, 0);
    advance(game, 0.3f);
    CHECK((door_meta(game, x, arena_feet, z) & SHAPE_META_DOOR_OPEN) == 0);
    CHECK((door_meta(game, x, arena_feet + 1, z) & SHAPE_META_DOOR_OPEN) == 0);

    /* Same pair as wood: while powered, the wire owns the state — a hand
       close is reopened by the next sweep, so the settled state is open
       whichever order the press and the batch ran in. */
    (void)game_set_block(game, x, arena_feet, z, BLOCK_WOOD_DOOR);
    (void)game_set_meta(game, x, arena_feet, z, 0);
    (void)game_set_block(game, x, arena_feet + 1, z, BLOCK_WOOD_DOOR);
    (void)game_set_meta(game, x, arena_feet + 1, z, SHAPE_META_DOOR_UPPER);
    (void)game_set_meta(game, x + 1, arena_feet, z, 1);
    advance(game, 0.3f);
    CHECK((door_meta(game, x, arena_feet, z) & SHAPE_META_DOOR_OPEN) != 0);
    face_block(game, x, arena_feet, z);
    advance(game, 0.1f);
    press(game, INPUT_CRAFT);
    advance(game, 0.3f);
    CHECK((door_meta(game, x, arena_feet, z) & SHAPE_META_DOOR_OPEN) != 0);
    (void)game_set_meta(game, x + 1, arena_feet, z, 0);
    (void)game_set_block(game, x + 1, arena_feet, z, BLOCK_AIR);
    return 0;
}

/* --- 9d. Pistons push one block on power, pull back when sticky ------ */
static int test_piston(Game *game) {
    const int x = arena_px - 1, z = arena_pz + 1, y = arena_feet;
    /* Facing +x (meta 1), dirt ahead, live lever behind. */
    (void)game_set_block(game, x, y, z, BLOCK_PISTON);
    (void)game_set_meta(game, x, y, z, 1);
    (void)game_set_block(game, x + 1, y, z, BLOCK_DIRT);
    (void)game_set_meta(game, x + 1, y, z, 0);
    (void)game_set_block(game, x - 1, y, z, BLOCK_LEVER);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.3f);
    CHECK(game_block(game, x + 1, y, z) == BLOCK_PISTON_HEAD);
    CHECK(game_block(game, x + 2, y, z) == BLOCK_DIRT);
    {
        uint8_t meta = 0xff;
        CHECK(world_get_meta(game->world, x, y, z, &meta) ==
              WORLD_ACCESS_OK);
        CHECK((meta & 0x4u) != 0);
    }

    /* Silence retracts; a plain piston leaves the block where it stands. */
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);
    CHECK(game_block(game, x + 1, y, z) == BLOCK_AIR);
    CHECK(game_block(game, x + 2, y, z) == BLOCK_DIRT);

    /* Sticky drags it back. */
    (void)game_set_block(game, x, y, z, BLOCK_STICKY_PISTON);
    (void)game_set_meta(game, x, y, z, 1);
    (void)game_set_block(game, x + 1, y, z, BLOCK_AIR);
    (void)game_set_meta(game, x + 1, y, z, 0);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.3f);
    CHECK(game_block(game, x + 1, y, z) == BLOCK_PISTON_HEAD);
    CHECK(game_block(game, x + 2, y, z) == BLOCK_DIRT);
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);
    CHECK(game_block(game, x + 1, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 2, y, z) == BLOCK_AIR);

    /* Obsidian ahead refuses the whole extension. */
    (void)game_set_block(game, x, y, z, BLOCK_PISTON);
    (void)game_set_meta(game, x, y, z, 1);
    (void)game_set_block(game, x + 1, y, z, BLOCK_OBSIDIAN);
    (void)game_set_meta(game, x + 1, y, z, 0);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.3f);
    CHECK(game_block(game, x + 1, y, z) == BLOCK_OBSIDIAN);
    {
        uint8_t meta = 0xff;
        CHECK(world_get_meta(game->world, x, y, z, &meta) ==
              WORLD_ACCESS_OK);
        CHECK((meta & 0x4u) == 0);
    }

    /* Mining an extended base takes the arm with it. */
    (void)game_set_block(game, x + 1, y, z, BLOCK_AIR);
    (void)game_set_meta(game, x + 1, y, z, 0);
    advance(game, 0.3f);
    CHECK(game_block(game, x + 1, y, z) == BLOCK_PISTON_HEAD);
    face_block(game, x, y, z);
    int frames = 0;
    while (game_block(game, x, y, z) != BLOCK_AIR && frames < 300) {
        game_update(game, INPUT_BREAK, INPUT_BREAK, 0.05f);
        ++frames;
    }
    CHECK(game_block(game, x, y, z) == BLOCK_AIR);
    CHECK(game_block(game, x + 1, y, z) == BLOCK_AIR);
    (void)game_set_meta(game, x - 1, y, z, 0);
    (void)game_set_block(game, x - 1, y, z, BLOCK_AIR);
    return 0;
}

/* --- 9e. Dispensers store, pour and shoot on the rising edge --------- */
static int dispenser_slot_count(Game *game, int x, int y, int z) {
    int n = -1;
    for (uint8_t i = 0; i < game->dispenser_count; ++i)
        if (game->dispensers[i].x == x && game->dispensers[i].y == y &&
            game->dispensers[i].z == z) {
            n = 0;
            for (int s = 0; s < DISPENSER_SLOT_COUNT; ++s)
                n += game->dispensers[i].slots[s].count;
        }
    return n;
}

static int test_dispenser(Game *game) {
    const int x = arena_px + 1, z = arena_pz + 1, y = arena_feet;
    memset(game->slots, 0, sizeof(game->slots));
    memset(game->arrows, 0, sizeof(game->arrows));
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_ARROW, 3) == 0);
    CHECK(game_inv_add(game, RECIPE_BLOCK, BLOCK_DIRT, 2) == 0);
    /* Facing +x (meta 1), lever behind, mouth (x+1) clear air. The lever
       stays out of the aim column: on top it eats the ray and the press
       flips it instead of opening. */
    (void)game_set_block(game, x, y, z, BLOCK_DISPENSER);
    (void)game_set_meta(game, x, y, z, 1);
    (void)game_set_block(game, x - 1, y, z, BLOCK_LEVER);
    (void)game_set_meta(game, x - 1, y, z, 0);
    face_block(game, x, y, z);
    advance(game, 0.3f);
    press(game, INPUT_CRAFT);
    CHECK(game->dispenser_open != 0);
    CHECK(game_dispenser_view_slots(game) ==
          DISPENSER_SLOT_COUNT + INV_SLOT_LIMIT);

    /* Pool slot 0 (arrows) is view index 9: mark, up to box slot 0. */
    press(game, INPUT_BACK);
    CHECK(game->dispenser_selection == DISPENSER_SLOT_COUNT);
    press(game, INPUT_MENU_CONFIRM);
    press(game, INPUT_FORWARD);
    CHECK(game->dispenser_selection == 0);
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_ARROW) == 0);
    /* Pool dirt (slot 1, view 10) into box slot 1. */
    press(game, INPUT_BACK);
    press(game, INPUT_STRAFE_RIGHT);
    CHECK(game->dispenser_selection == DISPENSER_SLOT_COUNT + 1);
    press(game, INPUT_MENU_CONFIRM);
    press(game, INPUT_FORWARD);
    CHECK(game->dispenser_selection == 1);
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game_inv_count(game, RECIPE_BLOCK, BLOCK_DIRT) == 0);
    CHECK(dispenser_slot_count(game, x, y, z) == 5);
    press(game, INPUT_INVENTORY);
    CHECK(game->dispenser_open == 0);

    /* Rising edge: one arrow leaves, still exactly one mouth fire. */
    (void)game_set_meta(game, x - 1, y, z, 1);
    game_set_audio(hear_sound);
    hear_reset();
    advance(game, 0.15f);
    CHECK((heard_mask & (1u << (unsigned)MINENANO_SOUND_SHOOT)) != 0);
    game_set_audio(NULL);
    CHECK(dispenser_slot_count(game, x, y, z) == 4);
    int flying = 0;
    for (int i = 0; i < ARROW_LIMIT; ++i)
        if (game->arrows[i].alive &&
            game->arrows[i].projectile == PROJECTILE_ARROW)
            ++flying;
    CHECK(flying == 1);
    /* Held power does not refire. */
    memset(game->arrows, 0, sizeof(game->arrows));
    advance(game, 0.6f);
    CHECK(dispenser_slot_count(game, x, y, z) == 4);
    /* A new edge fires again. */
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.15f);
    CHECK(dispenser_slot_count(game, x, y, z) == 3);

    /* Arrows spent: the next edge drops dirt as an item entity. */
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.15f);
    CHECK(dispenser_slot_count(game, x, y, z) == 2);
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.15f);
    CHECK(dispenser_slot_count(game, x, y, z) == 0);
    int dirt_drops = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        if (game->items[i].alive &&
            game->items[i].kind == RECIPE_BLOCK &&
            game->items[i].id == BLOCK_DIRT)
            ++dirt_drops;
    CHECK(dirt_drops >= 1);

    /* A full bucket pours ahead and parks the pail back inside. */
    memset(game->slots, 0, sizeof(game->slots));
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_WATER_BUCKET, 1) == 0);
    face_block(game, x, y, z);
    advance(game, 0.3f);
    press(game, INPUT_CRAFT);
    CHECK(game->dispenser_open != 0);
    press(game, INPUT_BACK);
    press(game, INPUT_MENU_CONFIRM);
    press(game, INPUT_FORWARD);
    press(game, INPUT_MENU_CONFIRM);
    press(game, INPUT_INVENTORY);
    (void)game_set_block(game, x + 1, y, z, BLOCK_AIR);
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.15f);
    CHECK(game_block(game, x + 1, y, z) == BLOCK_WATER);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_BUCKET) == 0);
    {
        int pails = 0;
        for (uint8_t i = 0; i < game->dispenser_count; ++i)
            for (int s = 0; s < DISPENSER_SLOT_COUNT; ++s)
                if (game->dispensers[i].slots[s].kind == RECIPE_MATERIAL &&
                    game->dispensers[i].slots[s].id == ITEM_BUCKET)
                    pails += game->dispensers[i].slots[s].count;
        CHECK(pails == 1);
    }

    /* Contents survive a save/load inside the box. */
    CHECK(game_save(game));
    game_free(game);
    new_game(game, 1u);
    CHECK(game_load(game));
    drain_window(game);
    CHECK(dispenser_slot_count(game, x, y, z) == 1);

    /* Mining the box spills its pail as an entity and drops the record. */
    face_block(game, x, y, z);
    int frames = 0;
    while (game_block(game, x, y, z) != BLOCK_AIR && frames < 400) {
        game_update(game, INPUT_BREAK, INPUT_BREAK, 0.05f);
        ++frames;
    }
    CHECK(game_block(game, x, y, z) == BLOCK_AIR);
    CHECK(game->dispenser_count == 0);
    {
        int pails = 0;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
            if (game->items[i].alive &&
                game->items[i].kind == RECIPE_MATERIAL &&
                game->items[i].id == ITEM_BUCKET)
                ++pails;
        CHECK(pails >= 1);
    }
    return 0;
}

/* --- 9f. A lava bucket smelts and leaves its pail -------------------- */
static int test_furnace_lava(Game *game) {
    const int x = arena_px + 1, z = arena_pz - 1, y = arena_feet;
    memset(game->slots, 0, sizeof(game->slots));
    /* Earlier cases leave drops and arrows lying about; the pail counts
       below must be this furnace's own. */
    memset(game->items, 0, sizeof(game->items));
    memset(game->arrows, 0, sizeof(game->arrows));
    CHECK(game_inv_add(game, RECIPE_BLOCK, BLOCK_IRON_ORE, 1) == 0);
    CHECK(game_inv_add(game, RECIPE_MATERIAL, ITEM_LAVA_BUCKET, 1) == 0);
    (void)game_set_block(game, x, y, z, BLOCK_FURNACE);
    (void)game_set_meta(game, x, y, z, 0);
    face_block(game, x, y, z);
    advance(game, 0.3f);
    press(game, INPUT_CRAFT);
    CHECK(game->furnace_open != 0);
    /* Slot 0 pulls the ore, slot 1 the lava bucket. */
    press(game, INPUT_MENU_CONFIRM);
    press(game, INPUT_BACK);
    press(game, INPUT_MENU_CONFIRM);
    press(game, INPUT_MENU_CANCEL);
    CHECK(game->furnace_open == 0);
    CHECK(game_inv_count(game, RECIPE_BLOCK, BLOCK_IRON_ORE) == 0);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_LAVA_BUCKET) == 0);
    /* One smelt takes 200 cook ticks (~10 s of frames). */
    advance(game, 12.0f);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_BUCKET) == 1);
    /* Collect the output through the pane. */
    face_block(game, x, y, z);
    advance(game, 0.3f);
    press(game, INPUT_CRAFT);
    CHECK(game->furnace_open != 0);
    press(game, INPUT_BACK);
    press(game, INPUT_BACK);
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game_inv_count(game, RECIPE_MATERIAL, ITEM_IRON_INGOT) == 1);
    press(game, INPUT_MENU_CANCEL);
    return 0;
}

/* --- 10. Chest storage round-trips through the combined view --------- */
static int test_double_chest(Game *game);
static int test_flint(Game *game);
static int test_door(Game *game);
static int test_piston(Game *game);
static int test_dispenser(Game *game);
static int test_furnace_lava(Game *game);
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
    CHECK(game_chest_view_slots(game) == CHEST_SLOT_COUNT + INV_SLOT_LIMIT);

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
    return test_double_chest(game);
}

/* --- 10b. Double chest: two adjacent blocks open one 36-slot grid ----- */
static int test_double_chest(Game *game) {
    const int x = arena_px + 2, z = arena_pz + 2;
    memset(game->slots, 0, sizeof(game->slots));
    CHECK(game_inv_add(game, RECIPE_BLOCK, BLOCK_DIRT, 5) == 0);
    CHECK(game_inv_add(game, RECIPE_BLOCK, BLOCK_COBBLESTONE, 7) == 0);
    (void)game_set_block(game, x, arena_feet, z, BLOCK_CHEST);
    (void)game_set_block(game, x + 1, arena_feet, z, BLOCK_CHEST);
    face_block(game, x, arena_feet, z);
    advance(game, 0.3f);
    press(game, INPUT_CRAFT);
    CHECK(game->chest_open != 0);
    CHECK(game_open_chest(game) != NULL);
    CHECK(game_chest_is_double(game) != 0);
    CHECK(game_open_chest_second(game) != NULL);
    CHECK(game_chest_view_slots(game) ==
          DOUBLE_CHEST_SLOT_COUNT + INV_SLOT_LIMIT);

    /* Pool slot 0 sits at index 36 now. Mark it, walk up to second-half
       slot 0 (index 18), place: the dirt lands in the neighbour's record. */
    for (int i = 0; i < 4; ++i) press(game, INPUT_BACK);
    CHECK(game->chest_selection == DOUBLE_CHEST_SLOT_COUNT);
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game->inv_source == DOUBLE_CHEST_SLOT_COUNT);
    for (int i = 0; i < 2; ++i) press(game, INPUT_FORWARD);
    CHECK(game->chest_selection == CHEST_SLOT_COUNT);
    press(game, INPUT_MENU_CONFIRM);
    {
        const ChestEntity *second =
            game_get_chest_at(game, x + 1, arena_feet, z);
        CHECK(second != NULL);
        CHECK(second->slots[0].count == 5);
        CHECK(second->slots[0].id == BLOCK_DIRT);
        const ChestEntity *first = game_get_chest_at(game, x, arena_feet, z);
        CHECK(first != NULL && first->slots[0].count == 0);
    }

    /* Move within the chest: mark half-two slot 0, carry to half-one
       slot 1. */
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game->inv_source == CHEST_SLOT_COUNT);
    press(game, INPUT_FORWARD);
    press(game, INPUT_FORWARD);
    press(game, INPUT_STRAFE_RIGHT);
    CHECK(game->chest_selection == 1);
    press(game, INPUT_MENU_CONFIRM);
    CHECK(game->inv_source == INV_SOURCE_NONE);
    {
        const ChestEntity *first = game_get_chest_at(game, x, arena_feet, z);
        const ChestEntity *second =
            game_get_chest_at(game, x + 1, arena_feet, z);
        CHECK(first != NULL && first->slots[1].count == 5);
        CHECK(second != NULL && second->slots[0].count == 0);
    }

    /* Close and reopen: both halves persist, still paired. */
    press(game, INPUT_INVENTORY);
    CHECK(game->chest_open == 0);
    face_block(game, x + 1, arena_feet, z);
    press(game, INPUT_CRAFT);
    CHECK(game->chest_open != 0);
    CHECK(game_chest_is_double(game) != 0);
    {
        const ChestEntity *first = game_get_chest_at(game, x, arena_feet, z);
        CHECK(first != NULL && first->slots[1].count == 5);
    }

    /* Breaking one half keeps the other's items: remove the neighbour
       block, reopen the survivor as a single chest. */
    press(game, INPUT_INVENTORY);
    (void)game_set_block(game, x + 1, arena_feet, z, BLOCK_AIR);
    face_block(game, x, arena_feet, z);
    press(game, INPUT_CRAFT);
    CHECK(game->chest_open != 0);
    CHECK(game_chest_is_double(game) == 0);
    CHECK(game_chest_view_slots(game) == CHEST_SLOT_COUNT + INV_SLOT_LIMIT);
    {
        const ChestEntity *first = game_get_chest_at(game, x, arena_feet, z);
        CHECK(first != NULL && first->slots[1].count == 5);
    }
    press(game, INPUT_INVENTORY);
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
    if (test_fall_death_respawn(&game)) return 1;
    build_arena(&game);
    if (test_armor(&game)) return 1;
    build_arena(&game);
    if (test_bucket(&game)) return 1;
    build_arena(&game);
    if (test_bow(&game)) return 1;
    build_arena(&game);
    if (test_cow_milk(&game)) return 1;
    build_arena(&game);
    if (test_shear_sheep(&game)) return 1;
    build_arena(&game);
    if (test_egg(&game)) return 1;
    build_arena(&game);
    if (test_chest(&game)) return 1;
    build_arena(&game);
    if (test_flint(&game)) return 1;
    build_arena(&game);
    if (test_door(&game)) return 1;
    build_arena(&game);
    if (test_piston(&game)) return 1;
    build_arena(&game);
    if (test_dispenser(&game)) return 1;
    build_arena(&game);
    if (test_furnace_lava(&game)) return 1;
    /* Last: it rewrites the ground out to +-16 columns and leaves water, fire
       and wire lying about, so nothing after it may read the arena. */
    build_arena(&game);
    if (test_world_sim(&game)) return 1;

    (void)puts("survival pass checks passed successfully!");
    return 0;
}
