/* Plant growth: a sapling becomes an era oak, sugar cane and cactus climb to
 * three, and bonemeal fertilizes a sapling, a crop and a lawn — the direct
 * rules (world_sim_grow_tree / world_sim_fertilize) and the same rules
 * reached through game_update: the deferred tick near the player and a
 * bonemeal press with the item in hand.
 */
#include "game.h"
#include "mobs.h"
#include "world.h"
#include "world_sim.h"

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

static int arena_feet = 0;
static int arena_px = 0, arena_pz = 0;

static void put(Game *game, int x, int y, int z, uint8_t id) {
    (void)game_set_block(game, x, y, z, id);
    (void)game_set_meta(game, x, y, z, 0);
}

/* A grass lawn 11x11 with open sky up to +14, so a tree has room. */
static void build_lawn(Game *game) {
    arena_px = minenano_floorf(game->x);
    arena_pz = minenano_floorf(game->z);
    arena_feet = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    if (arena_feet > WORLD_HEIGHT - 20) arena_feet = WORLD_HEIGHT - 20;
    for (int dx = -5; dx <= 5; ++dx)
        for (int dz = -5; dz <= 5; ++dz) {
            put(game, arena_px + dx, arena_feet - 2, arena_pz + dz, BLOCK_DIRT);
            put(game, arena_px + dx, arena_feet - 1, arena_pz + dz, BLOCK_GRASS);
            for (int dy = 0; dy <= 14; ++dy)
                put(game, arena_px + dx, arena_feet + dy, arena_pz + dz,
                    BLOCK_AIR);
        }
    game->x = (float)arena_px + 0.5f;
    game->z = (float)arena_pz + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    game->health = MAX_PLAYER_HEALTH;
    mobs_init(&game->mobs, 0);
}

static void face_block(Game *game, int x, int y, int z) {
    const float dx = (float)x + 0.5f - game->x;
    const float dy = (float)y + 0.5f - game->y;
    const float dz = (float)z + 0.5f - game->z;
    game->yaw = atan2f(dx, dz);
    game->pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
    if (game->pitch > 1.3f) game->pitch = 1.3f;
    if (game->pitch < -1.3f) game->pitch = -1.3f;
}

static int trunk_height(Game *game, int x, int y, int z) {
    int h = 0;
    while (game_block(game, x, y + h, z) == BLOCK_WOOD) ++h;
    return h;
}

static int leaves_around(Game *game, int x, int y0, int y1, int z) {
    int n = 0;
    for (int y = y0; y <= y1; ++y)
        for (int dx = -2; dx <= 2; ++dx)
            for (int dz = -2; dz <= 2; ++dz)
                if (game_block(game, x + dx, y, z + dz) == BLOCK_LEAVES) ++n;
    return n;
}

int main(void) {
    static Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game) || !game_new_world(&game, TEST_SEED)) {
        (void)fputs("could not start a new world\n", stderr);
        return 2;
    }
    drain_window(&game);
    game.game_mode = GAME_MODE_CREATIVE;   /* nothing may kill the gardener */
    game.settings.difficulty = DIFFICULTY_PEACEFUL;

    /* --- 1. A sapling grows into an era oak, the soil goes to dirt ---- */
    {
        build_lawn(&game);
        const int x = arena_px + 3, y = arena_feet, z = arena_pz + 3;
        put(&game, x, y, z, BLOCK_SAPLING);
        CHECK(world_sim_grow_tree(&game, x, y, z, 12345u) == 1);
        const int h = trunk_height(&game, x, y, z);
        CHECK(h >= 4 && h <= 6);
        CHECK(game_block(&game, x, y - 1, z) == BLOCK_DIRT);
        CHECK(game_block(&game, x, y + h, z) == BLOCK_LEAVES);   /* cap */
        const int top = y + h - 1;
        /* Two wide layers (21-25 cells each minus trunk), two narrow. */
        const int n = leaves_around(&game, x, top - 2, top + 1, z);
        CHECK(n >= 2 * 16 + 5 + 4);
        CHECK(n <= 2 * 24 + 8 + 5);
        /* The cap is a plus: no diagonal corner on the top layer. */
        CHECK(game_block(&game, x + 1, top + 1, z + 1) == BLOCK_AIR);
        /* Every height appears for some roll. */
        int seen[7] = {0};
        for (uint32_t r = 0; r < 64; ++r) {
            build_lawn(&game);
            put(&game, x, y, z, BLOCK_SAPLING);
            CHECK(world_sim_grow_tree(&game, x, y, z, r * 7919u) == 1);
            seen[trunk_height(&game, x, y, z)] = 1;
        }
        CHECK(seen[4] && seen[5] && seen[6]);
    }

    /* --- 2. A boxed-in sapling stays a sapling -------------------------- */
    {
        build_lawn(&game);
        const int x = arena_px + 3, y = arena_feet, z = arena_pz + 3;
        put(&game, x, y, z, BLOCK_SAPLING);
        put(&game, x, y + 2, z, BLOCK_STONE);
        CHECK(world_sim_grow_tree(&game, x, y, z, 1u) == 0);
        CHECK(game_block(&game, x, y, z) == BLOCK_SAPLING);
        CHECK(game_block(&game, x, y + 1, z) == BLOCK_AIR);
        CHECK(game_block(&game, x, y - 1, z) == BLOCK_GRASS);
        /* A solid crown cell refuses too. */
        put(&game, x, y + 2, z, BLOCK_AIR);
        put(&game, x + 2, y + 3, z, BLOCK_STONE);
        CHECK(world_sim_grow_tree(&game, x, y, z, 1u) == 0);
        CHECK(game_block(&game, x, y + 1, z) == BLOCK_AIR);
        /* Wrong soil: a sapling on stone never grows. */
        put(&game, x + 2, y + 3, z, BLOCK_AIR);
        put(&game, x, y - 1, z, BLOCK_STONE);
        CHECK(world_sim_grow_tree(&game, x, y, z, 1u) == 0);
    }

    /* --- 3. The deferred tick grows a sapling, cane and cactus -------- */
    {
        build_lawn(&game);
        const int y = arena_feet;
        const int sx = arena_px + 3, sz = arena_pz + 3;
        const int cx = arena_px - 3, cz = arena_pz + 3;
        const int kx = arena_px - 3, kz = arena_pz - 3;
        put(&game, sx, y, sz, BLOCK_SAPLING);
        put(&game, cx, y - 1, cz, BLOCK_SAND);
        put(&game, cx + 1, y - 1, cz, BLOCK_WATER);
        put(&game, cx, y, cz, BLOCK_SUGAR_CANE);
        put(&game, kx, y - 1, kz, BLOCK_SAND);
        put(&game, kx, y, kz, BLOCK_CACTUS);
        /* A crop too: with LIGHTING off (this world's setting) the field
           must still ripen — a render option is not a season. */
        const int wx = arena_px + 3, wz = arena_pz - 3;
        put(&game, wx, y - 1, wz, BLOCK_FARMLAND);
        put(&game, wx + 1, y - 1, wz, BLOCK_WATER);
        put(&game, wx, y, wz, BLOCK_CROPS);
        CHECK(!world_lighting_enabled(game.world));
        int tree_at = -1, cane3_at = -1, cactus3_at = -1, ripe_at = -1;
        const float step = 1.0f / 20.0f;
        for (int f = 0; f < 20 * 60 * 30; ++f) {   /* 30 minutes */
            game.health = MAX_PLAYER_HEALTH;
            game.weather = WEATHER_CLEAR;
            game.weather_timer = 1000.0f;
            game_update(&game, 0, 0, step);
            if (tree_at < 0 && game_block(&game, sx, y, sz) == BLOCK_WOOD)
                tree_at = f;
            if (cane3_at < 0 &&
                game_block(&game, cx, y + 2, cz) == BLOCK_SUGAR_CANE)
                cane3_at = f;
            if (cactus3_at < 0 &&
                game_block(&game, kx, y + 2, kz) == BLOCK_CACTUS)
                cactus3_at = f;
            uint8_t crop = 0;
            if (ripe_at < 0 &&
                world_get_meta(game.world, wx, y, wz, &crop) ==
                    WORLD_ACCESS_OK &&
                crop == 7)
                ripe_at = f;
            if (tree_at >= 0 && cane3_at >= 0 && cactus3_at >= 0 &&
                ripe_at >= 0)
                break;
        }
        (void)printf("plant growth: tree %.0f s, cane x3 %.0f s, cactus x3 "
                     "%.0f s\n",
                     tree_at * step, cane3_at * step, cactus3_at * step);
        CHECK(tree_at >= 0);
        CHECK(cane3_at >= 0);
        CHECK(cactus3_at >= 0);
        CHECK(ripe_at >= 0);
        /* Not instant: growth takes minutes, not frames. */
        CHECK(tree_at * step > 20.0f);
        CHECK(cane3_at * step > 20.0f);
        /* Three is the ceiling. */
        for (int f = 0; f < 20 * 60 * 5; ++f) game_update(&game, 0, 0, step);
        CHECK(game_block(&game, cx, y + 3, cz) != BLOCK_SUGAR_CANE);
        CHECK(game_block(&game, kx, y + 3, kz) != BLOCK_CACTUS);
    }

    /* --- 3b. With the light volume on, daylight still grows a sapling -- */
    {
        CHECK(world_set_lighting_enabled(game.world, 1) == 1);
        build_lawn(&game);
        for (int i = 0; i < 300000 && world_light_pending(game.world) > 0; ++i)
            (void)game_load_progress(&game);
        const int y = arena_feet;
        const int sx = arena_px + 3, sz = arena_pz - 3;
        put(&game, sx, y, sz, BLOCK_SAPLING);
        for (int i = 0; i < 300000 && world_light_pending(game.world) > 0; ++i)
            (void)game_load_progress(&game);
        uint8_t lamp = 0;
        CHECK(world_get_light(game.world, sx, y, sz, &lamp) == WORLD_ACCESS_OK);
        CHECK(((lamp >> 4) & 15) >= 9);
        int grown = 0;
        for (int f = 0; f < 20 * 60 * 30 && !grown; ++f) {
            game.weather = WEATHER_CLEAR;
            game.weather_timer = 1000.0f;
            game_update(&game, 0, 0, 1.0f / 20.0f);
            grown = game_block(&game, sx, y, sz) == BLOCK_WOOD;
        }
        CHECK(grown);
        (void)world_set_lighting_enabled(game.world, 0);
    }

    /* --- 4. Bonemeal: crop ripens, lawn sprouts, others refuse -------- */
    {
        build_lawn(&game);
        const int y = arena_feet;
        const int fx = arena_px + 2, fz = arena_pz;
        put(&game, fx, y - 1, fz, BLOCK_FARMLAND);
        put(&game, fx, y, fz, BLOCK_CROPS);
        CHECK(world_sim_fertilize(&game, fx, y, fz, 99u) == 1);
        uint8_t meta = 0;
        CHECK(world_get_meta(game.world, fx, y, fz, &meta) == WORLD_ACCESS_OK);
        CHECK(meta == 7);
        CHECK(world_sim_fertilize(&game, arena_px - 2, y - 1, arena_pz, 7u) ==
              1);
        int plants = 0;
        for (int dx = -5; dx <= 0; ++dx)
            for (int dz = -3; dz <= 3; ++dz) {
                const uint8_t id =
                    game_block(&game, arena_px + dx, y, arena_pz + dz);
                if (id == BLOCK_TALL_GRASS || id == BLOCK_ROSE ||
                    id == BLOCK_DANDELION)
                    ++plants;
            }
        CHECK(plants >= 5);
        CHECK(world_sim_fertilize(&game, arena_px, y - 3, arena_pz, 1u) == 0);
    }

    /* --- 5. Bonemeal in hand: one press, one dose, one tree ----------- */
    {
        build_lawn(&game);
        game.game_mode = GAME_MODE_SURVIVAL;
        const int y = arena_feet;
        const int x = arena_px + 2, z = arena_pz;
        put(&game, x, y, z, BLOCK_SAPLING);
        memset(game.slots, 0, sizeof(game.slots));
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_BONEMEAL, 3) == 0);
        int slot = -1;
        for (int i = 0; i < INV_SLOT_LIMIT; ++i)
            if (game.slots[i].count > 0 && game.slots[i].id == ITEM_BONEMEAL)
                slot = i;
        CHECK(slot >= 0);
        CHECK(game_hotbar_bind(&game, 0, (uint8_t)slot) == 1);
        face_block(&game, x, y, z);
        for (int i = 0; i < 10; ++i) game_update(&game, 0, 0, 0.05f);
        game_update(&game, INPUT_PLACE, INPUT_PLACE, 0.02f);
        CHECK(game_block(&game, x, y, z) == BLOCK_WOOD);
        CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_BONEMEAL) == 2);
        game.game_mode = GAME_MODE_CREATIVE;
    }

    (void)puts("all plant growth checks passed");
    return 0;
}
