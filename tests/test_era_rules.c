/* Era rules, end to end: the batch of Beta behaviors with pinning power.
 *
 * Sword/hand damage by tier, ceil fall damage, tool speeds, trampling,
 * lava/fire/cactus/suffocation hazards, plates (wood hears drops, stone
 * does not), note-block rising edge, repeater click-cycle with matching
 * delay, cake by the slice, wool dyeing, snowball shove without hurt,
 * ladder climbing, and sneak pace with edge refusal.
 *
 * Run with a private save directory. Usage: test_era_rules
 */
#include "game.h"
#include "mobs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    for (int dx = -8; dx <= 16; ++dx) {
        for (int dz = -8; dz <= 16; ++dz) {
            (void)game_set_block(game, arena_px + dx, arena_feet - 1,
                                 arena_pz + dz, BLOCK_STONE);
            (void)game_set_meta(game, arena_px + dx, arena_feet - 1,
                                arena_pz + dz, 0);
            for (int dy = 0; dy <= 10; ++dy) {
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

/* Equip a fresh tool of kind+tier straight into pool slot 0. */
static void give_tool(Game *game, uint8_t kind, uint8_t tier) {
    memset(game->slots, 0, sizeof(game->slots));
    game->slots[0].kind = RECIPE_TOOL;
    game->slots[0].id = TOOL_OUTPUT(kind, tier);
    game->slots[0].count = 1;
    game->slots[0].durability =
        (uint16_t)tool_durability_for(kind, tier);
    CHECK(game_hotbar_bind(game, 0, 0) == 1);
    game->hotbar_index = 0;
}

static uint8_t meta_at(Game *game, int x, int y, int z) {
    uint8_t meta = 0xff;
    if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
        return 0xff;
    return meta;
}

static void clear_mobs(Game *game) {
    for (int i = 0; i < MOB_LIMIT; ++i)
        game->mobs.mobs[i].alive = 0;
}

/* Back to the arena pad: sections that teleport (plates, repeater) must not
   leak their pose into later aims, which are written in arena cells. */
static void go_arena(Game *game) {
    game->x = (float)arena_px + 0.5f;
    game->z = (float)arena_pz + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    game->yaw = 0.0f;
    game->pitch = 0.0f;
}

/* A heard-sound mask for the note block (ambience may sing too). */
static unsigned heard_mask = 0;
static void hear_note(int sound) {
    if (sound >= 0 && sound < 32) heard_mask |= 1u << (unsigned)sound;
}

int main(void) {
    Game game;
    new_game(&game, 0xE2A04u);
    build_arena(&game);

    /* --- Sword and fist damage follow the era table ----------------------
       Pigs, not zombies: the world starts at sunrise and day-burners would
       despawn mid-aim. */
    {
        static const struct {
            uint8_t tier;
            int damage;
        } swords[] = {{PICKAXE_WOOD, 5}, {PICKAXE_STONE, 7},
                      {PICKAXE_IRON, 9}, {PICKAXE_DIAMOND, 11},
                      {PICKAXE_GOLD, 5}};
        for (size_t s = 0; s < sizeof(swords) / sizeof(swords[0]); ++s) {
            for (int i = 0; i < MOB_LIMIT; ++i)
                game.mobs.mobs[i].alive = 0;
            mob_setup(&game.mobs.mobs[0], MOB_KIND_PIG,
                      game.x, (float)arena_feet, game.z + 2.0f);
            game.mobs.mobs[0].health = 100.0f;
            give_tool(&game, TOOL_SWORD, swords[s].tier);
            face_block(&game, arena_px, arena_feet,
                       (int)(game.z + 2.0f));
            hold(&game, 0, 0.3f);
            face_block(&game, arena_px, arena_feet,
                       (int)(game.z + 2.0f));
            press(&game, INPUT_BREAK);
            CHECK(game.mobs.mobs[0].health ==
                  100.0f - (float)swords[s].damage);
        }
        /* Bare hands hit for 2. */
        for (int i = 0; i < MOB_LIMIT; ++i)
            game.mobs.mobs[i].alive = 0;
        mob_setup(&game.mobs.mobs[0], MOB_KIND_PIG, game.x,
                  (float)arena_feet, game.z + 2.0f);
        game.mobs.mobs[0].health = 100.0f;
        memset(game.slots, 0, sizeof(game.slots));
        CHECK(game_hotbar_bind(&game, 0, 0) == 1);
        game.hotbar_index = 0;
        face_block(&game, arena_px, arena_feet, (int)(game.z + 2.0f));
        hold(&game, 0, 0.3f);
        face_block(&game, arena_px, arena_feet, (int)(game.z + 2.0f));
        press(&game, INPUT_BREAK);
        CHECK(game.mobs.mobs[0].health == 98.0f);
        for (int i = 0; i < MOB_LIMIT; ++i)
            game.mobs.mobs[i].alive = 0;
    }

    /* --- Tool speeds: gold runs 12x, redstone digs at hand pace ---------- */
    {
        Game probe;
        memset(&probe, 0, sizeof(probe));
        probe.game_mode = GAME_MODE_SURVIVAL;
        probe.tool_kind = TOOL_PICKAXE;
        probe.pickaxe_tier = PICKAXE_GOLD;
        CHECK(fabsf(game_mining_seconds(&probe, BLOCK_STONE) -
                    (1.5f * 1.5f / 12.0f)) < 0.0001f);
        probe.tool_kind = TOOL_PICKAXE;
        probe.pickaxe_tier = PICKAXE_IRON;
        /* The era's pickaxe harvests redstone ore at iron but is not fast
           on it: hardness 3 x 1.5, no speed divisor. */
        CHECK(fabsf(game_mining_seconds(&probe, BLOCK_REDSTONE_ORE) -
                    (3.0f * 1.5f)) < 0.0001f);
    }

    /* --- Falls round up: 3.5 costs 1, 5.0 costs 2 ------------------------- */
    {
        clear_mobs(&game);
        game.health = MAX_PLAYER_HEALTH;
        game.x = (float)arena_px + 0.5f;
        game.z = (float)arena_pz + 0.5f;
        game.y = (float)arena_feet + 3.5f + PLAYER_EYE_HEIGHT;
        game.vertical_velocity = 0.0f;
        game.grounded = 0;
        game.fall_start_y = 0.0f;
        hold(&game, 0, 2.0f);
        CHECK(game.grounded == 1);
        CHECK(game.health == MAX_PLAYER_HEALTH - 1);
        game.y = (float)arena_feet + 5.0f + PLAYER_EYE_HEIGHT;
        game.vertical_velocity = 0.0f;
        game.grounded = 0;
        game.fall_start_y = 0.0f;
        hold(&game, 0, 2.0f);
        CHECK(game.health == MAX_PLAYER_HEALTH - 1 - 2);
    }

    /* --- Hard landings trample farmland ----------------------------------- */
    {
        clear_mobs(&game);
        const int tx = arena_px + 4, tz = arena_pz;
        CHECK(game_set_block(&game, tx, arena_feet, tz, BLOCK_FARMLAND) ==
              WORLD_ACCESS_OK);
        game.health = MAX_PLAYER_HEALTH;
        game.x = (float)tx + 0.5f;
        game.z = (float)tz + 0.5f;
        game.y = (float)arena_feet + 2.5f + PLAYER_EYE_HEIGHT;
        game.vertical_velocity = 0.0f;
        game.grounded = 0;
        game.fall_start_y = 0.0f;
        hold(&game, 0, 2.0f);
        CHECK(game_block(&game, tx, arena_feet, tz) == BLOCK_DIRT);
    }

    /* --- Lava burns and ignites; water puts the fire out ------------------ */
    {
        clear_mobs(&game);
        const int qx = arena_px - 4, qz = arena_pz;
        for (int dx = -1; dx <= 1; ++dx)
            for (int dz = -1; dz <= 1; ++dz)
                CHECK(game_set_block(&game, qx + dx, arena_feet, qz + dz,
                                     BLOCK_STATIONARY_LAVA) ==
                      WORLD_ACCESS_OK);
        game.health = MAX_PLAYER_HEALTH;
        game.burn_timer = 0.0f;
        game.x = (float)qx + 0.5f;
        game.z = (float)qz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        hold(&game, 0, 2.0f);
        CHECK(game.health < MAX_PLAYER_HEALTH);
        CHECK(game.burn_timer > 0.0f);
        /* Climb out onto stone: the burn keeps biting without water. */
        game.x = (float)arena_px + 0.5f;
        game.z = (float)arena_pz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        const int hp_out = game.health;
        hold(&game, 0, 1.2f);
        CHECK(game.health < hp_out);
        for (int dx = -1; dx <= 1; ++dx)
            for (int dz = -1; dz <= 1; ++dz)
                CHECK(game_set_block(&game, qx + dx, arena_feet, qz + dz,
                                     BLOCK_STONE) == WORLD_ACCESS_OK);
    }

    /* --- Cactus pricks and a solid head suffocates ------------------------ */
    {
        clear_mobs(&game);
        const int cx = arena_px - 2, cz = arena_pz + 4;
        CHECK(game_set_block(&game, cx, arena_feet, cz, BLOCK_SAND) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_block(&game, cx, arena_feet + 1, cz, BLOCK_CACTUS) ==
              WORLD_ACCESS_OK);
        game.health = MAX_PLAYER_HEALTH;
        game.burn_timer = 0.0f;
        game.burn_acc = 0.0f;
        game.x = (float)(cx + 1) + 0.5f;
        game.z = (float)cz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        hold(&game, 0, 1.5f);
        CHECK(game.health < MAX_PLAYER_HEALTH);
        CHECK(game_set_block(&game, cx, arena_feet + 1, cz, BLOCK_AIR) ==
              WORLD_ACCESS_OK);
        const int ex = arena_px + 2, ez = arena_pz - 4;
        const int ey = arena_feet + 1;
        CHECK(game_set_block(&game, ex, ey, ez, BLOCK_STONE) ==
              WORLD_ACCESS_OK);
        game.health = MAX_PLAYER_HEALTH;
        game.burn_timer = 0.0f;
        game.burn_acc = 0.0f;
        game.x = (float)ex + 0.5f;
        game.z = (float)ez + 0.5f;
        /* Feet on the floor, head inside the stone above: eye cell solid. */
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        hold(&game, 0, 1.2f);
        CHECK(game.health < MAX_PLAYER_HEALTH);
        CHECK(game_set_block(&game, ex, ey, ez, BLOCK_AIR) == WORLD_ACCESS_OK);
    }

    /* --- Plates: wood hears drops, stone only feet ------------------------ */
    {
        clear_mobs(&game);
        const int wx = arena_px + 8, wz = arena_pz;
        const int sx = arena_px + 10, sz = arena_pz;
        CHECK(game_set_block(&game, wx, arena_feet, wz,
                             BLOCK_WOOD_PRESSURE_PLATE) == WORLD_ACCESS_OK);
        CHECK(game_set_block(&game, sx, arena_feet, sz,
                             BLOCK_STONE_PRESSURE_PLATE) == WORLD_ACCESS_OK);
        game.x = (float)wx + 0.5f;
        game.z = (float)wz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        hold(&game, 0, 0.5f);
        CHECK((meta_at(&game, wx, arena_feet, wz) & 0x1u) != 0);
        game.x = (float)arena_px + 0.5f;
        game.z = (float)arena_pz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        /* Nearby, inside the redstone sweep: the sweep only sees ±6, so an
           unpress asserted from across the arena would read stale meta. */
        game.x = (float)(wx - 3) + 0.5f;
        game.z = (float)wz + 0.5f;
        hold(&game, 0, 0.5f);
        CHECK((meta_at(&game, wx, arena_feet, wz) & 0x1u) == 0);
        /* A dropped stick presses wood but never stone. */
        CHECK(game_spawn_item(&game, RECIPE_MATERIAL, ITEM_STICK, 1,
                              (float)wx + 0.5f, (float)arena_feet + 0.5f,
                              (float)wz + 0.5f) != 0);
        CHECK(game_spawn_item(&game, RECIPE_MATERIAL, ITEM_STICK, 1,
                              (float)sx + 0.5f, (float)arena_feet + 0.5f,
                              (float)sz + 0.5f) != 0);
        hold(&game, 0, 1.0f);
        CHECK((meta_at(&game, wx, arena_feet, wz) & 0x1u) != 0);
        CHECK((meta_at(&game, sx, arena_feet, sz) & 0x1u) == 0);
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
            game.items[i].alive = 0;
        game.item_count = 0;
    }

    /* --- Note blocks sing once per rising edge ----------------------------
       Stand it near: the redstone sweep only sees ±6. */
    {
        clear_mobs(&game);
        const int nx = arena_px - 6, nz = arena_pz - 2;
        CHECK(game_set_block(&game, nx, arena_feet, nz, BLOCK_NOTE_BLOCK) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_block(&game, nx + 1, arena_feet, nz, BLOCK_LEVER) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, nx + 1, arena_feet, nz, 0) ==
              WORLD_ACCESS_OK);
        /* The player stands the rig: the sweep box follows the body. */
        game.x = (float)(nx - 2) + 0.5f;
        game.z = (float)nz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        game_set_audio(hear_note);
        heard_mask = 0;
        hold(&game, 0, 0.5f);
        CHECK((heard_mask & (1u << (unsigned)MINENANO_SOUND_PLACE)) == 0);
        CHECK(game_set_meta(&game, nx + 1, arena_feet, nz, 1) ==
              WORLD_ACCESS_OK);
        hold(&game, 0, 0.5f);
        CHECK((heard_mask & (1u << (unsigned)MINENANO_SOUND_PLACE)) != 0);
        heard_mask = 0;
        hold(&game, 0, 0.5f);
        CHECK((heard_mask & (1u << (unsigned)MINENANO_SOUND_PLACE)) == 0);
        game_set_audio(NULL);
    }

    /* --- Repeater click cycles 1-4 with a matching delay ------------------
       The rig sits two cells out: Select must reach the repeater, or the
       press falls through to the inventory and freezes the rest of the run.
       Aim steeply from one cell south: repeaters lie flat, and a level
       crosshair sails over them. */
    {
        clear_mobs(&game);
        const int gx = arena_px + 2, gz = arena_pz + 1;
        CHECK(game_set_block(&game, gx, arena_feet, gz, BLOCK_LEVER) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, gx, arena_feet, gz, 0) == WORLD_ACCESS_OK);
        CHECK(game_set_block(&game, gx + 1, arena_feet, gz,
                             BLOCK_REDSTONE_REPEATER_OFF) == WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, gx + 1, arena_feet, gz, 0) ==
              WORLD_ACCESS_OK);
        /* Stand one cell south: the aim drops steeply onto the flat box. */
        game.x = (float)(gx + 1) + 0.5f;
        game.z = (float)(gz + 1) + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        face_block(&game, gx + 1, arena_feet, gz);
        hold(&game, 0, 0.3f);
        for (int want = 1; want <= 3; ++want) {
            press(&game, INPUT_CRAFT);
            hold(&game, 0, 0.3f);
            CHECK((meta_at(&game, gx + 1, arena_feet, gz) & 0x3u) ==
                  (uint8_t)want);
        }
        press(&game, INPUT_CRAFT);
        hold(&game, 0, 0.3f);
        CHECK((meta_at(&game, gx + 1, arena_feet, gz) & 0x3u) == 0);
        /* At click 3 (4 batches) the output lags a full 0.6 s. */
        press(&game, INPUT_CRAFT);
        hold(&game, 0, 0.3f);
        press(&game, INPUT_CRAFT);
        hold(&game, 0, 0.3f);
        press(&game, INPUT_CRAFT);
        hold(&game, 0, 0.3f);
        CHECK((meta_at(&game, gx + 1, arena_feet, gz) & 0x3u) == 3);
        CHECK(game_set_meta(&game, gx, arena_feet, gz, 1) == WORLD_ACCESS_OK);
        hold(&game, 0, 0.3f);
        CHECK(game_block(&game, gx + 1, arena_feet, gz) ==
              BLOCK_REDSTONE_REPEATER_OFF);
        hold(&game, 0, 1.0f);
        CHECK(game_block(&game, gx + 1, arena_feet, gz) ==
              BLOCK_REDSTONE_REPEATER_ON);
    }

    /* --- Cake eats by the slice, six bites to the block ------------------- */
    {
        clear_mobs(&game);
        go_arena(&game);
        const int kx = arena_px + 3, kz = arena_pz - 3;
        CHECK(game_set_block(&game, kx, arena_feet, kz, BLOCK_CAKE) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, kx, arena_feet, kz, 0) == WORLD_ACCESS_OK);
        /* Six bites heal 18: start at 2 so the last bite lands exactly full
           instead of refusing at MAX mid-cake. Burn cleared: the lava rig
           would otherwise keep ticking through dessert. */
        game.health = 2;
        game.burn_timer = 0.0f;
        game.burn_acc = 0.0f;
        memset(game.slots, 0, sizeof(game.slots));
        CHECK(game_hotbar_bind(&game, 0, 0) == 1);
        game.hotbar_index = 0;
        face_block(&game, kx, arena_feet, kz);
        for (int bite = 0; bite < 6; ++bite) {
            hold(&game, 0, 0.3f);
            face_block(&game, kx, arena_feet, kz);
            press(&game, INPUT_PLACE);
            if (bite < 5)
                CHECK(meta_at(&game, kx, arena_feet, kz) ==
                      (uint8_t)(bite + 1));
        }
        CHECK(game_block(&game, kx, arena_feet, kz) == BLOCK_AIR);
        CHECK(game.health == MAX_PLAYER_HEALTH);
    }

    /* --- Dye recolors wool, same color spends nothing ---------------------
       Off the repeater rig's aim line: the lever there eats crosshairs. */
    {
        clear_mobs(&game);
        go_arena(&game);
        const int dx = arena_px + 2, dz = arena_pz + 4;
        CHECK(game_set_block(&game, dx, arena_feet, dz, BLOCK_WOOL) ==
              WORLD_ACCESS_OK);
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_ROSE_RED, 2) == 0);
        CHECK(game_hotbar_bind(&game, 0,
                               slot_of_item(&game, RECIPE_MATERIAL,
                                            ITEM_ROSE_RED)) == 1);
        game.hotbar_index = 0;
        face_block(&game, dx, arena_feet, dz);
        hold(&game, 0, 0.3f);
        face_block(&game, dx, arena_feet, dz);
        press(&game, INPUT_PLACE);
        CHECK((meta_at(&game, dx, arena_feet, dz) & 0xFu) == 14);
        CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_ROSE_RED) == 1);
        hold(&game, 0, 0.3f);
        face_block(&game, dx, arena_feet, dz);
        press(&game, INPUT_PLACE);
        CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_ROSE_RED) == 1);
    }

    /* --- Snowballs shove flesh without wounding it ------------------------ */
    {
        clear_mobs(&game);
        go_arena(&game);
        for (int i = 0; i < MOB_LIMIT; ++i)
            game.mobs.mobs[i].alive = 0;
        mob_setup(&game.mobs.mobs[0], MOB_KIND_PIG, game.x,
                  (float)arena_feet, game.z + 2.0f);
        game.mobs.mobs[0].health = 10.0f;
        const float sx = game.mobs.mobs[0].x, sz = game.mobs.mobs[0].z;
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_SNOWBALL, 2) == 0);
        CHECK(game_hotbar_bind(&game, 0,
                               slot_of_item(&game, RECIPE_MATERIAL,
                                            ITEM_SNOWBALL)) == 1);
        game.hotbar_index = 0;
        /* Aim at the body, not the horizon: a flat throw sails over a
           pig's back. Cooldown first: the dye presses spent it. */
        face_block(&game, arena_px, arena_feet,
                   (int)(game.z + 2.0f));
        hold(&game, 0, 0.3f);
        face_block(&game, arena_px, arena_feet,
                   (int)(game.z + 2.0f));
        press(&game, INPUT_PLACE);
        hold(&game, 0, 1.5f);
        CHECK(game.mobs.mobs[0].health == 10.0f);
        CHECK(game.mobs.mobs[0].x != sx || game.mobs.mobs[0].z != sz);
        int arrows = 0;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
            if (game.items[i].alive && game.items[i].id == ITEM_ARROW)
                ++arrows;
        CHECK(arrows == 0);
        for (int i = 0; i < MOB_LIMIT; ++i)
            game.mobs.mobs[i].alive = 0;
    }

    /* --- Ladders climb while jump is held --------------------------------- */
    {
        clear_mobs(&game);
        const int lx = arena_px - 8, lz = arena_pz;
        for (int dy = 0; dy <= 4; ++dy)
            CHECK(game_set_block(&game, lx, arena_feet + dy, lz,
                                 BLOCK_LADDER) == WORLD_ACCESS_OK);
        game.x = (float)lx + 0.5f;
        game.z = (float)lz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        const float y0 = game.y;
        hold(&game, INPUT_JUMP, 1.5f);
        CHECK(game.y > y0 + 2.0f);
    }

    /* --- Sneak crawls slow and refuses the edge --------------------------- */
    {
        clear_mobs(&game);
        game.x = (float)arena_px + 0.5f;
        game.z = (float)arena_pz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        game.yaw = 0.0f;
        game.pitch = 0.0f;
        hold(&game, INPUT_FORWARD, 2.0f);
        const float walked = game.z - ((float)arena_pz + 0.5f);
        game.x = (float)arena_px + 0.5f;
        game.z = (float)arena_pz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        hold(&game, INPUT_FORWARD | INPUT_SNEAK, 2.0f);
        const float sneaked =
            game.z - ((float)arena_pz + 0.5f);
        CHECK(walked > 6.0f);
        CHECK(sneaked > 1.5f && sneaked < walked * 0.45f);
        /* A pit ahead: sneak stops at the lip, still grounded. */
        for (int dx = 3; dx <= 6; ++dx)
            for (int dz = -1; dz <= 1; ++dz)
                CHECK(game_set_block(&game, arena_px + dx, arena_feet - 1,
                                     arena_pz + dz, BLOCK_AIR) ==
                      WORLD_ACCESS_OK);
        game.x = (float)arena_px + 0.5f;
        game.z = (float)arena_pz + 0.5f;
        game.y = (float)arena_feet + PLAYER_EYE_HEIGHT;
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        game.yaw = 1.5707963f;
        game.pitch = 0.0f;
        hold(&game, INPUT_FORWARD | INPUT_SNEAK, 4.0f);
        CHECK(game.grounded == 1);
        CHECK(game.x < (float)arena_px + 3.4f);
        for (int dx = 3; dx <= 6; ++dx)
            for (int dz = -1; dz <= 1; ++dz)
                CHECK(game_set_block(&game, arena_px + dx, arena_feet - 1,
                                     arena_pz + dz, BLOCK_STONE) ==
                      WORLD_ACCESS_OK);
    }

    if (failures == 0)
        (void)printf("era rules: damage, falls, hazards, plates, note, "
                     "repeater, cake, dye, snow, ladder and sneak, %d checks "
                     "passed\n",
                     checks);
    else
        (void)printf("era rules: %d of %d checks failed\n", failures,
                     checks);
    game_free(&game);
    return failures != 0;
}
