/* Mining feel: dig times follow the Beta 1.7.3 hardness table and the era's
 * pickaxe effective list, gold harvests like wood, and only a pickaxe
 * harvests the stone family — the pure timing rule (game_mining_seconds)
 * and the same rules through game_update with BREAK held on a test arena.
 */
#include "game.h"
#include "mobs.h"
#include "world.h"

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

#define NEAR(a, b) (fabsf((a) - (b)) < 0.001f)

static float secs(uint8_t kind, uint8_t tier, uint8_t block) {
    Game probe;
    memset(&probe, 0, sizeof(probe));
    probe.game_mode = GAME_MODE_SURVIVAL;
    probe.tool_kind = kind;
    probe.pickaxe_tier = tier;
    return game_mining_seconds(&probe, block);
}

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

static int arena_feet = 0, arena_px = 0, arena_pz = 0;

static void build_arena(Game *game) {
    arena_px = minenano_floorf(game->x);
    arena_pz = minenano_floorf(game->z);
    arena_feet = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    for (int dx = -3; dx <= 3; ++dx)
        for (int dz = -3; dz <= 3; ++dz) {
            (void)game_set_block(game, arena_px + dx, arena_feet - 1,
                                 arena_pz + dz, BLOCK_STONE);
            for (int dy = 0; dy <= 4; ++dy)
                (void)game_set_block(game, arena_px + dx, arena_feet + dy,
                                     arena_pz + dz, BLOCK_AIR);
        }
    game->x = (float)arena_px + 0.5f;
    game->z = (float)arena_pz + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    mobs_init(&game->mobs, 0);
}

static void give_tool(Game *game, uint8_t kind, uint8_t tier) {
    memset(game->slots, 0, sizeof(game->slots));
    game->slots[0].kind = RECIPE_TOOL;
    game->slots[0].id = TOOL_OUTPUT(kind, tier);
    game->slots[0].count = 1;
    game->slots[0].durability = (uint16_t)tool_durability_for(kind, tier);
    (void)game_hotbar_bind(game, 0, 0);
    game->hotbar_index = 0;
}

/* Puts `block` one cell ahead at eye-ish height, holds BREAK for `seconds`
   and returns what is left in the cell. */
static uint8_t dig(Game *game, uint8_t block, float seconds) {
    const int x = arena_px, y = arena_feet + 1, z = arena_pz + 2;
    (void)game_set_block(game, x, y, z, block);
    (void)game_set_meta(game, x, y, z, 0);
    const float dx = 0.0f, dy = (float)y + 0.5f - game->y, dz = 2.0f;
    game->yaw = atan2f(dx, dz);
    game->pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
    for (int i = 0; i < 10; ++i) game_update(game, 0, 0, 0.02f);
    for (float t = 0.0f; t < seconds; t += 0.05f) {
        game->health = MAX_PLAYER_HEALTH;
        game_update(game, INPUT_BREAK, 0, 0.05f);
        if (game_block(game, x, y, z) != block) break;
    }
    const uint8_t left = game_block(game, x, y, z);
    for (int i = 0; i < 10; ++i) game_update(game, 0, 0, 0.02f);
    return left;
}

int main(void) {
    /* --- 1. Hardness follows the era's table ------------------------- */
    CHECK(NEAR(game_block_hardness(BLOCK_COBBLESTONE), 2.0f));
    CHECK(NEAR(game_block_hardness(BLOCK_IRON_ORE), 3.0f));
    CHECK(NEAR(game_block_hardness(BLOCK_NETHERRACK), 0.4f));
    CHECK(NEAR(game_block_hardness(BLOCK_GLOWSTONE), 0.3f));
    CHECK(NEAR(game_block_hardness(BLOCK_WOOL), 0.8f));
    CHECK(NEAR(game_block_hardness(BLOCK_SNOW_BLOCK), 0.2f));
    CHECK(NEAR(game_block_hardness(BLOCK_IRON_BLOCK), 5.0f));
    CHECK(NEAR(game_block_hardness(BLOCK_CACTUS), 0.4f));
    CHECK(game_block_hardness(BLOCK_TNT) == 0.0f);
    CHECK(game_block_hardness(BLOCK_BEDROCK) < 0.0f);

    /* --- 2. A pickaxe is fast on the whole effective list ------------- */
    /* Cobblestone used to get no pickaxe speed at all (3.75 s with any
       pick); a stone pick takes it in 0.75 s now. */
    CHECK(NEAR(secs(TOOL_PICKAXE, PICKAXE_STONE, BLOCK_COBBLESTONE),
               2.0f * 1.5f / 4.0f));
    CHECK(NEAR(secs(TOOL_PICKAXE, PICKAXE_WOOD, BLOCK_NETHERRACK),
               0.4f * 1.5f / 2.0f));
    CHECK(NEAR(secs(TOOL_PICKAXE, PICKAXE_IRON, BLOCK_ICE),
               0.5f * 1.5f / 6.0f));
    CHECK(NEAR(secs(TOOL_PICKAXE, PICKAXE_GOLD, BLOCK_STONE),
               1.5f * 1.5f / 12.0f));
    /* Harvestable but not on the list: bare-hand pace. Redstone ore takes
       4.5 s under iron (it used to take 17.5), obsidian 15 s under diamond
       (it used to take 1.9). */
    CHECK(NEAR(secs(TOOL_PICKAXE, PICKAXE_IRON, BLOCK_REDSTONE_ORE),
               3.0f * 1.5f));
    CHECK(NEAR(secs(TOOL_PICKAXE, PICKAXE_DIAMOND, BLOCK_OBSIDIAN),
               10.0f * 1.5f));
    /* Below the tier: the no-harvest rate, not a fast useless swing. */
    CHECK(NEAR(secs(TOOL_PICKAXE, PICKAXE_WOOD, BLOCK_IRON_ORE), 3.0f * 5.0f));
    CHECK(NEAR(secs(TOOL_PICKAXE, PICKAXE_GOLD, BLOCK_DIAMOND_ORE),
               3.0f * 5.0f));
    CHECK(NEAR(secs(TOOL_AXE, PICKAXE_DIAMOND, BLOCK_STONE), 1.5f * 5.0f));
    /* Other tools keep their own lists; a bare hand stays at x1.5. */
    CHECK(NEAR(secs(TOOL_SHOVEL, PICKAXE_STONE, BLOCK_DIRT),
               0.5f * 1.5f / 4.0f));
    CHECK(NEAR(secs(TOOL_AXE, PICKAXE_IRON, BLOCK_WOOD), 2.0f * 1.5f / 6.0f));
    CHECK(NEAR(secs(TOOL_NONE, PICKAXE_NONE, BLOCK_GLOWSTONE), 0.3f * 1.5f));
    CHECK(NEAR(secs(TOOL_SHOVEL, PICKAXE_DIAMOND, BLOCK_COBBLESTONE),
               2.0f * 1.5f));

    /* --- 3. Through the game: gold harvests like wood, an axe takes no
              cobblestone out of stone ---------------------------------- */
    static Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game) || !game_new_world(&game, TEST_SEED)) {
        (void)fputs("could not start a new world\n", stderr);
        return 2;
    }
    drain_window(&game);
    game.game_mode = GAME_MODE_SURVIVAL;
    game.settings.difficulty = DIFFICULTY_PEACEFUL;
    build_arena(&game);

    /* A gold pickaxe no longer takes obsidian or diamond ore. */
    give_tool(&game, TOOL_PICKAXE, PICKAXE_GOLD);
    CHECK(dig(&game, BLOCK_OBSIDIAN, 20.0f) == BLOCK_OBSIDIAN);
    give_tool(&game, TOOL_PICKAXE, PICKAXE_GOLD);
    CHECK(dig(&game, BLOCK_DIAMOND_ORE, 20.0f) == BLOCK_DIAMOND_ORE);
    CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_DIAMOND) == 0);
    /* ...but it still harvests stone, fast. */
    give_tool(&game, TOOL_PICKAXE, PICKAXE_GOLD);
    CHECK(dig(&game, BLOCK_COBBLESTONE, 1.0f) == BLOCK_AIR);
    /* Diamond takes the ore. */
    give_tool(&game, TOOL_PICKAXE, PICKAXE_DIAMOND);
    CHECK(dig(&game, BLOCK_DIAMOND_ORE, 2.0f) == BLOCK_AIR);
    /* An axe breaks stone the slow way and yields nothing. Earlier drops
       are swept first so only this break could feed the pool. */
    memset(game.items, 0, sizeof(game.items));
    game.item_count = 0;
    give_tool(&game, TOOL_AXE, PICKAXE_DIAMOND);
    CHECK(dig(&game, BLOCK_STONE, 10.0f) == BLOCK_AIR);
    for (int i = 0; i < 40; ++i) game_update(&game, 0, 0, 0.05f);
    CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE) == 0);
    /* A stone pickaxe through cobblestone in well under a second. */
    give_tool(&game, TOOL_PICKAXE, PICKAXE_STONE);
    CHECK(dig(&game, BLOCK_COBBLESTONE, 0.9f) == BLOCK_AIR);

    (void)puts("all mining feel checks passed");
    return 0;
}
