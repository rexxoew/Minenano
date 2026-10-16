#include "game.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define TEST_SEED 0x51ed2701u

/* Flat deterministic arena: stone floor at y=4 on bedrock, air above, within
   the resident window. Centers the window on the player's chunk first so the
   edits through game_set_block actually land and prefetch keeps it there. */
static void flat_arena(Game *game) {
    /* The arena is the test stage: put the player on it first, center the
       window on that chunk, and drain before editing. */
    game->x = 8.5f;
    game->z = 8.5f;
    game->y = 5.0f + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    world_request_window(game->world, 0, 0);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) break;
    }
    for (int z = 0; z < 16; ++z) {
        for (int x = 0; x < 16; ++x) {
            (void)game_set_block(game, x, 0, z, BLOCK_BEDROCK);
            for (int y = 1; y <= 4; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_STONE);
            for (int y = 5; y < 24; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_AIR);
        }
    }
}

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

/* Hold the break key until the targeted cell changes, then let drops settle. */
static void mine_block(Game *game, int x, int y, int z) {
    const uint8_t before = game_block(game, x, y, z);
    game->break_cooldown = 0.0f;
    game->mining_progress = 0.0f;
    for (int step = 0; step < 500; ++step) {
        game_update(game, INPUT_BREAK, step == 0 ? INPUT_BREAK : 0, 0.05f);
        if (game_block(game, x, y, z) != before) break;
    }
    for (int step = 0; step < 40; ++step) game_update(game, 0, 0, 0.1f);
}

/* Attempt a full mining cycle that must leave the block intact. */
static int mine_block_expect_held(Game *game, int x, int y, int z) {
    const uint8_t before = game_block(game, x, y, z);
    game->break_cooldown = 0.0f;
    game->mining_progress = 0.0f;
    for (int step = 0; step < 500; ++step)
        game_update(game, INPUT_BREAK, step == 0 ? INPUT_BREAK : 0, 0.05f);
    const int held = game_block(game, x, y, z) == before;
    for (int step = 0; step < 40; ++step) game_update(game, 0, 0, 0.1f);
    return held;
}

/* Iterates the player footprint corners and body cells through game_block. */
static int test_player_pose_clear(const Game *game) {
    const float feet_y = game->y - PLAYER_EYE_HEIGHT;
    const float offsets[4][2] = {{-PLAYER_RADIUS, -PLAYER_RADIUS},
                                 {-PLAYER_RADIUS,  PLAYER_RADIUS},
                                 { PLAYER_RADIUS, -PLAYER_RADIUS},
                                 { PLAYER_RADIUS,  PLAYER_RADIUS}};
    const int bottom = (int)floorf(feet_y + 0.02f);
    const int top = (int)floorf(feet_y + PLAYER_HEIGHT - 0.02f);
    if (bottom < 0 || top >= WORLD_HEIGHT) return 0;
    for (int i = 0; i < 4; ++i) {
        const int bx = (int)floorf(game->x + offsets[i][0]);
        const int bz = (int)floorf(game->z + offsets[i][1]);
        for (int y = bottom; y <= top; ++y)
            if (game_block_is_solid(game_block(game, bx, y, bz))) return 0;
    }
    return 1;
}

static int count_live_break_particles(const Game *game) {
    int count = 0;
    for (int i = 0; i < BREAK_PARTICLE_LIMIT; ++i)
        if (game->break_particles[i].alive) ++count;
    return count;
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
}

/* Exact pool total for one kind+id (setup shorthand for the slot pool). */
static void set_stock(Game *game, uint8_t kind, uint8_t id, unsigned amount) {
    (void)game_inv_remove(game, kind, id, 1000000u);
    (void)game_inv_add(game, kind, id, amount);
}

static uint32_t settings_test_checksum(const uint8_t *data, size_t length) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; ++i)
        hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

/* Writes the v4 settings shape from the removed CPU FREQ release. The final
   byte is deliberately nonzero so loading it proves the old preference is
   accepted as data but has no surviving setting to restore or apply. */
static int write_settings_fixture(uint32_t version, const uint8_t *payload,
                                  size_t length) {
    char path[512];
    const int path_length = snprintf(path, sizeof(path), "%s/minenano.cfg",
                                     game_save_dir());
    if (path_length < 0 || (size_t)path_length >= sizeof(path)) return 0;
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    static const char magic[8] = {'M','N','C','F','G','S','E','T'};
    const uint32_t hash = settings_test_checksum(payload, length);
    const uint8_t version_bytes[4] = {(uint8_t)version, 0, 0, 0};
    const uint8_t hash_bytes[4] = {(uint8_t)hash, (uint8_t)(hash >> 8),
                                   (uint8_t)(hash >> 16),
                                   (uint8_t)(hash >> 24)};
    const int ok = fwrite(magic, 1, sizeof(magic), file) == sizeof(magic) &&
                   fwrite(version_bytes, 1, sizeof(version_bytes), file) ==
                       sizeof(version_bytes) &&
                   fwrite(payload, 1, length, file) == length &&
                   fwrite(hash_bytes, 1, sizeof(hash_bytes), file) ==
                       sizeof(hash_bytes);
    return fclose(file) == 0 && ok;
}

static int write_v4_settings_fixture(const uint8_t payload[8]) {
    return write_settings_fixture(4, payload, 8);
}

/* A v5 file: seven bytes, no sound field. */
static int write_v5_settings_fixture(const uint8_t payload[7]) {
    return write_settings_fixture(5, payload, 7);
}

/* A legacy v12 marker byte sequence, kept untouched by MNR2 first-run. */
static int write_legacy_marker(const char *path) {
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    static const char marker[16] = {'M', 'I', 'N', 'E', 'N', 'A', 'N', 'O',
                                    12, 0,  0,  0,  'L', 'E', 'G', 'A'};
    const int ok = fwrite(marker, 1, sizeof(marker), file) == sizeof(marker);
    return fclose(file) == 0 && ok;
}

static int file_digest_matches(const char *path, const char *expected,
                               size_t length) {
    char buffer[64];
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    const size_t got = fread(buffer, 1, sizeof(buffer), file);
    fclose(file);
    return got >= length && memcmp(buffer, expected, length) == 0;
}

int main(void) {
    /* --- Spawn and world sanity on the streaming window ----------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) == 20);
        CHECK(game.x > 0.0f && game.x < WORLD_WIDTH);
        CHECK(game.z > 0.0f && game.z < WORLD_DEPTH);
        CHECK(game.y > 1.0f && game.y < WORLD_HEIGHT);
        CHECK(game_alloc(&game)); /* re-init must not leak or crash */
        drain_window(&game);
        game_free(&game);
    }

    /* --- The player can walk and jump immediately after spawning -------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        /* Regression: clear_player_at used to clamp the body against the
           legacy 48-block ceiling, so every normal spawn above y~46 was
           rejected and the player could neither move nor jump. At least one
           cardinal direction must actually displace the body. */
        const float yaws[4] = {0.0f, 1.5707963f, 3.1415927f, -1.5707963f};
        int moved = 0;
        for (int i = 0; i < 4 && !moved; ++i) {
            game.yaw = yaws[i];
            game.grounded = 1;
            game.vertical_velocity = 0.0f;
            const float start_x = game.x, start_z = game.z;
            for (int step = 0; step < 20; ++step)
                game_update(&game, INPUT_FORWARD, 0, 0.05f);
            if (fabsf(game.x - start_x) > 0.3f ||
                fabsf(game.z - start_z) > 0.3f)
                moved = 1;
        }
        CHECK(moved);
        /* A grounded jump must leave the ground and gain height at once. */
        game.grounded = 1;
        game.vertical_velocity = 0.0f;
        const float ground_y = game.y;
        game_update(&game, INPUT_JUMP, INPUT_JUMP, 0.02f);
        CHECK(!game.grounded);
        CHECK(game.y > ground_y);
        game_free(&game);
    }

    /* --- Generated terrain contains every biome ingredient -------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        int grass = 0, stone = 0, coal = 0, bedrock_ok = 1;
        /* Sample the streamed 5x5 window around the spawn chunks. */
        const int pcx = (int)game.x >> 4, pcz = (int)game.z >> 4;
        const int x0 = (pcx - 2) * 16, z0 = (pcz - 2) * 16;
        for (int z = 0; z < WORLD_CACHE_SIDE * 16; ++z) {
            for (int x = 0; x < WORLD_CACHE_SIDE * 16; ++x) {
                if (game_block(&game, x0 + x, 0, z0 + z) != BLOCK_BEDROCK)
                    bedrock_ok = 0;
                for (int y = 1; y < 90; ++y) {
                    switch (game_block(&game, x0 + x, y, z0 + z)) {
                        case BLOCK_GRASS: ++grass; break;
                        case BLOCK_STONE: ++stone; break;
                        case BLOCK_COAL_ORE: ++coal; break;
                        default: break;
                    }
                }
            }
        }
        CHECK(bedrock_ok);
        CHECK(grass > 1000);
        CHECK(stone > 10000);
        CHECK(coal > 20);

        /* Water and beach sand exist somewhere in the generated world even if
           the spawn window itself happens to be inland. */
        int world_water = 0, world_sand = 0;
        for (int i = 0; i < 6000 && (!world_water || !world_sand); ++i) {
            const int x = (i * 7919) % WORLD_WIDTH;
            const int z = (i * 104729) % WORLD_DEPTH;
            uint8_t probe = BLOCK_AIR;
            (void)worldgen_block_at(TEST_SEED, MINENANO_WORLDGEN_VERSION, x,
                                    WORLD_SEA_LEVEL, z, &probe);
            if (probe == BLOCK_WATER) world_water = 1;
            const int h = worldgen_surface_height(TEST_SEED,
                                                  MINENANO_WORLDGEN_VERSION,
                                                  x, z);
            (void)worldgen_block_at(TEST_SEED, MINENANO_WORLDGEN_VERSION, x, h,
                                    z, &probe);
            if (probe == BLOCK_SAND) world_sand = 1;
        }
        CHECK(world_water);
        CHECK(world_sand);

        /* Water fills to sea level wherever the surface sits lower. */
        for (int i = 0; i < 120; ++i) {
            const int hx = x0 + (i * 37) % (WORLD_CACHE_SIDE * 16);
            const int hz = z0 + (i * 53) % (WORLD_CACHE_SIDE * 16);
            const int h = worldgen_surface_height(TEST_SEED,
                                                  MINENANO_WORLDGEN_VERSION,
                                                  hx, hz);
            CHECK(h >= 1 && h <= 121);
            const uint8_t surf = game_block(&game, hx, h, hz);
            if (h < WORLD_SEA_LEVEL) {
                const uint8_t top = game_block(&game, hx, h + 1, hz);
                CHECK(top == BLOCK_WATER || top == BLOCK_AIR);
                CHECK(surf != BLOCK_AIR);
            }
        }

        const int sx = (int)floorf(game.x), sz = (int)floorf(game.z);
        const float feet_y = game.y - PLAYER_EYE_HEIGHT;
        CHECK(game_block(&game, sx, (int)floorf(feet_y), sz) != BLOCK_WATER);
        CHECK(test_player_pose_clear(&game));
        game_free(&game);
    }

    /* --- Seed determinism of the section generator ---------------------- */
    {
        uint8_t a[WORLD_SECTION_BLOCKS], b[WORLD_SECTION_BLOCKS];
        uint8_t am[WORLD_SECTION_BLOCKS], bm[WORLD_SECTION_BLOCKS];
        CHECK(worldgen_generate_section(TEST_SEED, MINENANO_WORLDGEN_VERSION,
                                        3, 2, 4, a, am) == WORLDGEN_OK);
        CHECK(worldgen_generate_section(TEST_SEED, MINENANO_WORLDGEN_VERSION,
                                        3, 2, 4, b, bm) == WORLDGEN_OK);
        CHECK(memcmp(a, b, sizeof(a)) == 0 && memcmp(am, bm, sizeof(am)) == 0);
        memset(a, 0xA5, sizeof(a));
        CHECK(worldgen_generate_section(TEST_SEED, 999, 3, 2, 4, a, am) ==
              WORLDGEN_UNSUPPORTED_VERSION);
        CHECK(a[0] == 0xA5);
        /* Same global cell via the oracle matches the section. */
        uint8_t cell = 0;
        CHECK(worldgen_block_at(TEST_SEED, MINENANO_WORLDGEN_VERSION, 50, 60,
                                70, &cell) == WORLDGEN_OK);
        CHECK(worldgen_generate_section(TEST_SEED, MINENANO_WORLDGEN_VERSION,
                                        3, 3, 4, a, am) == WORLDGEN_OK);
        const size_t i = (size_t)(60 - 48) * 256 + (size_t)(70 - 64) * 16 +
                         (size_t)(50 - 48);
        CHECK(a[i] == cell);
    }

    /* --- Surface height bounds and relief ------------------------------- */
    {
        int peak = 0, valley = 0;
        for (int i = 0; i < 400; ++i) {
            const int x = (i * 137) % WORLD_WIDTH;
            const int z = (i * 251) % WORLD_DEPTH;
            const int h = worldgen_surface_height(TEST_SEED,
                                                  MINENANO_WORLDGEN_VERSION,
                                                  x, z);
            CHECK(h >= 1 && h <= 121);
            if (h > 80) peak = 1;
            if (h < WORLD_SEA_LEVEL - 4) valley = 1;
        }
        CHECK(peak);
        CHECK(valley);
    }

    /* --- Day clock defaults, advances, pauses --------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        CHECK(fabsf(game.day_phase - 0.25f) < 0.000001f);
        game_update(&game, 0, 0, 0.1f);
        CHECK(fabsf(game.day_phase - (0.25f + 0.1f / 1200.0f)) < 0.000001f);
        game_update(&game, 0, INPUT_MENU, 0.1f);
        CHECK(game.paused);
        const float paused_phase = game.day_phase;
        game_update(&game, 0, 0, 0.1f);
        CHECK(game.day_phase == paused_phase);
        game_free(&game);
    }

    /* --- Movement, strafe, sprint and jump on the arena ----------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        const float start_z = game.z;
        for (int i = 0; i < 20; ++i) game_update(&game, INPUT_FORWARD, 0, 0.05f);
        CHECK(game.z > start_z + 1.0f);

        const float start_yaw = game.yaw;
        game_update(&game, INPUT_LOOK_RIGHT, 0, 0.05f);
        CHECK(game.yaw > start_yaw);
        game.settings.invert_x = 1;
        game_update(&game, INPUT_LOOK_RIGHT, 0, 0.05f);
        CHECK(game.yaw < start_yaw + 1.8f * 0.05f * 1.0f + 0.01f);
        game.settings.invert_x = 0;

        const float jump_start = game.y;
        game.grounded = 1;
        game_update(&game, 0, INPUT_JUMP, 0.05f);
        CHECK(game.y > jump_start && !game.grounded);
        for (int i = 0; i < 40; ++i) game_update(&game, 0, 0, 0.05f);
        CHECK(game.grounded && fabsf(game.y - jump_start) < 0.01f);
        game_free(&game);
    }

    /* --- Pause menu basics ---------------------------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game_update(&game, 0, INPUT_MENU, 0.016f);
        CHECK(game.paused && game.menu_index == MENU_RESUME);
        const float paused_x = game.x;
        game_update(&game, INPUT_FORWARD, 0, 0.05f);
        CHECK(game.x == paused_x && game.paused);
        game_update(&game, 0, INPUT_BACK, 0.016f);
        CHECK(game.menu_index == MENU_SAVE);
        game_update(&game, 0, INPUT_FORWARD, 0.016f);   /* back to RESUME */
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.016f);
        CHECK(!game.paused);
        game_free(&game);
    }

    /* --- NEW WORLD double confirmation regenerates ---------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game_update(&game, 0, INPUT_MENU, 0.016f);
        game.menu_index = MENU_NEW_WORLD;
        const uint32_t old_seed = game.seed;
        game_update(&game, 0, INPUT_BREAK, 0.016f);
        CHECK(game.paused);
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.016f);
        CHECK(game.menu_confirm == 1);
        game_update(&game, 0, INPUT_MENU_CANCEL, 0.016f);
        CHECK(game.paused && !game.menu_confirm);
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.016f);
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.016f);
        CHECK(game.seed != old_seed);
        CHECK(!game.paused);
        drain_window(&game);
        game_free(&game);
    }

    /* --- A valid saved pose is preserved; an embedded one is recovered -- */
    {
        Game saved;
        new_game(&saved, 0xabcdefu);
        /* Stand on the generated terrain near spawn; no arena, so the pose
           is valid against the same world that gets loaded back. */
        saved.x = (float)(int)saved.x + 0.5f;
        saved.z = (float)(int)saved.z + 0.5f;
        {
            const int gx = (int)saved.x, gz = (int)saved.z;
            int ground = WORLD_HEIGHT - 2;
            while (ground > 0 &&
                   !game_block_is_solid(game_block(&saved, gx, ground, gz)))
                --ground;
            saved.y = (float)ground + 1.0f + PLAYER_EYE_HEIGHT;
        }
        saved.grounded = 1;
        saved.vertical_velocity = 0.0f;
        const float saved_x = saved.x, saved_y = saved.y, saved_z = saved.z;
        CHECK(game_save(&saved));

        Game loaded;
        new_game(&loaded, TEST_SEED);
        CHECK(game_load(&loaded));
        /* Drain through the load path so the deferred pose recovery runs
           against resident terrain before gameplay assertions. */
        for (int i = 0; i < 300000; ++i) {
            const WorldStepResult result = game_load_progress(&loaded);
            if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) break;
        }
        CHECK(fabsf(loaded.x - saved_x) < 0.001f);
        CHECK(fabsf(loaded.z - saved_z) < 0.001f);
        /* Recovery may settle the player onto the surface (+0.05 offset). */
        CHECK(fabsf(loaded.y - saved_y) < 0.101f);
        CHECK(test_player_pose_clear(&loaded));
        game_free(&saved);
        game_free(&loaded);

        /* Head/body embedded in stone: load must relocate the player. The
           recovery search needs a dry column above sea level, so the trap
           sits on a platform above WORLD_SEA_LEVEL. */
        Game trapped;
        new_game(&trapped, 0xabcdefu);
        flat_arena(&trapped);
        const int py = WORLD_SEA_LEVEL + 6;
        for (int z = 4; z <= 12; ++z)
            for (int x = 4; x <= 12; ++x)
                for (int y = py - 2; y <= py; ++y)
                    (void)game_set_block(&trapped, x, y, z, BLOCK_STONE);
        trapped.x = 8.5f;
        trapped.z = 8.5f;
        trapped.y = (float)(py + 1) + PLAYER_EYE_HEIGHT;
        trapped.grounded = 1;
        trapped.vertical_velocity = 0.0f;
        (void)game_set_block(&trapped, 8, py + 1, 8, BLOCK_STONE);
        (void)game_set_block(&trapped, 8, py + 2, 8, BLOCK_STONE);
        CHECK(game_save(&trapped));

        Game recovered;
        new_game(&recovered, TEST_SEED);
        CHECK(game_load(&recovered));
        for (int i = 0; i < 300000; ++i) {
            const WorldStepResult result = game_load_progress(&recovered);
            if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) break;
        }
        CHECK(test_player_pose_clear(&recovered));
        CHECK(recovered.seed == 0xabcdefu);
        uint8_t value = 0;
        CHECK(game_set_block(&recovered, 0, 0, 0, BLOCK_STONE) ==
                  WORLD_ACCESS_OK &&
              world_get_block(recovered.world, 0, 0, 0, &value) ==
                  WORLD_ACCESS_OK && value == BLOCK_STONE);
        game_free(&trapped);
        game_free(&recovered);
    }

    /* --- Break particles: emit, bound, age and pause -------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = -1.2f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        const uint8_t mined_block = game_block(&game, hx, hy, hz);
        for (int step = 0; step < 500; ++step) {
            game_update(&game, INPUT_BREAK, step == 0 ? INPUT_BREAK : 0, 0.05f);
            if (game_block(&game, hx, hy, hz) == BLOCK_AIR) break;
        }
        CHECK(game_block(&game, hx, hy, hz) == BLOCK_AIR);
        CHECK(count_live_break_particles(&game) > 0);
        int saw_mined_id = 0;
        for (int i = 0; i < BREAK_PARTICLE_LIMIT; ++i)
            if (game.break_particles[i].alive &&
                game.break_particles[i].block_id == mined_block)
                saw_mined_id = 1;
        CHECK(saw_mined_id);

        game_update(&game, 0, INPUT_MENU, 0.05f);
        CHECK(game.paused);
        /* Pausing freezes debris. The assertion is per-slot: flakes shed while
           the block was being mined share the pool with the break burst and
           legitimately have different ages, so a single captured age would be
           comparing the wrong fragments. */
        float frozen_age[BREAK_PARTICLE_LIMIT];
        int had_alive = 0;
        for (int i = 0; i < BREAK_PARTICLE_LIMIT; ++i) {
            frozen_age[i] = game.break_particles[i].alive
                                ? game.break_particles[i].age
                                : -1.0f;
            if (game.break_particles[i].alive) had_alive = 1;
        }
        CHECK(had_alive);
        game_update(&game, 0, 0, 0.5f);
        int still_frozen = 1;
        for (int i = 0; i < BREAK_PARTICLE_LIMIT; ++i)
            if (game.break_particles[i].alive &&
                game.break_particles[i].age != frozen_age[i])
                still_frozen = 0;
        CHECK(still_frozen);
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.05f);
        for (int step = 0; step < 200; ++step) game_update(&game, 0, 0, 0.6f);
        CHECK(count_live_break_particles(&game) == 0);
        game_free(&game);
    }

    /* --- Mining, placing, crafting -------------------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = -1.2f;
        int thx, thy, thz, tlx, tly, tlz;
        CHECK(game_ray_target(&game, &thx, &thy, &thz, &tlx, &tly, &tlz));
        CHECK(thy == 4);
        mine_block(&game, thx, thy, thz);
        CHECK(game.changed_blocks > 0);
        CHECK(game_block(&game, thx, thy, thz) == BLOCK_AIR);
        const uint32_t after_break = game.changed_blocks;

        game.pitch = -0.7f;
        CHECK(game_ray_target(&game, &thx, &thy, &thz, &tlx, &tly, &tlz));
        set_stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 20);
        game.selected_block = BLOCK_DIRT;
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        CHECK(game.changed_blocks > after_break);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) < 20);

        set_stock(&game, RECIPE_BLOCK, BLOCK_WOOD, 1);
        set_stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 0);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_PLANKS));
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_PLANKS) == 4);
        set_stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 3);
        set_stock(&game, RECIPE_MATERIAL, ITEM_STICK, 2);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
        CHECK(game_inv_count(&game, RECIPE_TOOL,
                             TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD)) == 1);

        /* Gated ore without a pickaxe: block intact, no drop, no particles. */
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.pitch = -1.2f;
        game.pickaxe_tier = PICKAXE_NONE;
        game.pickaxe_durability = 0;
        int rx = 0, ry = 0, rz2 = 0, rlx = 0, rly = 0, rlz = 0;
        CHECK(game_ray_target(&game, &rx, &ry, &rz2, &rlx, &rly, &rlz));
        (void)game_set_block(&game, rx, ry, rz2, BLOCK_LAPIS_ORE);
        const int before_refused = count_live_break_particles(&game);
        CHECK(mine_block_expect_held(&game, rx, ry, rz2));
        CHECK(game_block(&game, rx, ry, rz2) == BLOCK_LAPIS_ORE);
        CHECK(count_live_break_particles(&game) == before_refused);
        game_free(&game);
    }

    /* --- Furnace smelts and keeps the block lit -------------------------- */
    {
        Game furnace;
        new_game(&furnace, TEST_SEED);
        flat_arena(&furnace);
        (void)game_set_block(&furnace, 8, 5, 12, BLOCK_FURNACE);
        furnace.furnace_count = 1;
        memset(&furnace.furnaces[0], 0, sizeof(FurnaceEntity));
        furnace.furnaces[0].x = 8;
        furnace.furnaces[0].y = 5;
        furnace.furnaces[0].z = 12;
        furnace.furnaces[0].input_id = BLOCK_IRON_ORE;
        furnace.furnaces[0].input_count = 1;
        furnace.furnaces[0].fuel_id = ITEM_COAL;
        furnace.furnaces[0].fuel_count = 1;
        for (int tick = 0; tick < 100; ++tick)
            game_update(&furnace, 0, 0, 0.1f);
        CHECK(furnace.furnaces[0].output_id == ITEM_IRON_INGOT);
        CHECK(furnace.furnaces[0].output_count == 1);
        CHECK(game_block(&furnace, 8, 5, 12) == BLOCK_LIT_FURNACE);
        game_free(&furnace);
    }

    /* --- Collision suite ------------------------------------------------- */
    {
        Game wall_test;
        new_game(&wall_test, TEST_SEED);
        flat_arena(&wall_test);
        (void)game_set_block(&wall_test, 11, 5, 8, BLOCK_STONE);
        (void)game_set_block(&wall_test, 11, 6, 8, BLOCK_STONE);
        wall_test.x = 10.2f;
        wall_test.z = 8.5f;
        wall_test.y = 5.0f + PLAYER_EYE_HEIGHT;
        wall_test.yaw = 1.57079f;
        wall_test.grounded = 1;
        for (int i = 0; i < 20; ++i)
            game_update(&wall_test, INPUT_FORWARD, 0, 0.05f);
        CHECK(wall_test.x < 10.8f);
        game_free(&wall_test);
    }
    {
        Game step_test;
        new_game(&step_test, TEST_SEED);
        flat_arena(&step_test);
        (void)game_set_block(&step_test, 10, 4, 8, BLOCK_STONE);
        for (int x = 11; x <= 14; ++x) {
            (void)game_set_block(&step_test, x, 5, 8, BLOCK_STONE);
            (void)game_set_block(&step_test, x, 6, 8, BLOCK_AIR);
        }
        step_test.x = 10.2f;
        step_test.z = 8.5f;
        step_test.y = 5.0f + PLAYER_EYE_HEIGHT;
        step_test.yaw = 1.57079f;
        step_test.grounded = 1;
        for (int i = 0; i < 20; ++i)
            game_update(&step_test, INPUT_FORWARD, 0, 0.05f);
        CHECK(step_test.x > 10.8f);
        CHECK(fabsf(step_test.y - (6.0f + PLAYER_EYE_HEIGHT)) < 0.05f);
        game_free(&step_test);
    }
    {
        Game water_test;
        new_game(&water_test, TEST_SEED);
        flat_arena(&water_test);
        (void)game_set_block(&water_test, 8, 4, 8, BLOCK_WATER);
        (void)game_set_block(&water_test, 8, 3, 8, BLOCK_SAND);
        water_test.x = 8.5f;
        water_test.z = 8.5f;
        water_test.y = 4.0f + PLAYER_EYE_HEIGHT;
        water_test.grounded = 1;
        game_update(&water_test, 0, 0, 0.05f);
        CHECK(water_test.in_water);
        CHECK(!game_block_is_solid(BLOCK_WATER));
        game_free(&water_test);
    }

    /* --- Unloaded chunks are never air ----------------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        /* Detach from the drained spawn window: point the window far away. */
        world_request_window(game.world, 50, 50);
        /* Without draining, most spawn chunks are unloaded; reads must not
           report air and writes must be rejected. */
        uint8_t value = 0;
        const WorldAccess far_status =
            world_get_block(game.world, 8, 20, 8, &value);
        CHECK(far_status == WORLD_ACCESS_UNLOADED ||
              far_status == WORLD_ACCESS_OK);
        if (far_status == WORLD_ACCESS_UNLOADED) {
            CHECK(game_block(&game, 8, 20, 8) == BLOCK_BEDROCK);
            CHECK(game_set_block(&game, 8, 20, 8, BLOCK_STONE) ==
                  WORLD_ACCESS_UNLOADED);
        }
        CHECK(world_get_block(game.world, -1, 5, 8, &value) ==
              WORLD_ACCESS_OUTSIDE);
        CHECK(world_get_block(game.world, 8, WORLD_HEIGHT, 8, &value) ==
              WORLD_ACCESS_OUTSIDE);
        game_free(&game);
    }

    /* --- Cross-chunk edits survive save, unload and reload --------------- */
    {
        const char *home = getenv("HOME");
        CHECK(home && home[0]);
        Game game;
        new_game(&game, TEST_SEED);
        /* Center the window on the chunk containing (255, 255): the 15/16
           block border of chunks (15,15)/(16,15). */
        world_request_window(game.world, 15, 15);
        drain_window(&game);
        CHECK(game_set_block(&game, 255, 70, 255, BLOCK_GOLD_ORE) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, 255, 70, 255, 7) == WORLD_ACCESS_OK);
        CHECK(game_set_block(&game, 256, 70, 255, BLOCK_STONE) ==
              WORLD_ACCESS_OK);
        CHECK(game_save(&game));
        CHECK(game_save_progress(&game) == SAVE_COMPLETE);
        game_free(&game);

        Game reloaded;
        new_game(&reloaded, 1u); /* different seed first */
        CHECK(game_load(&reloaded));
        CHECK(reloaded.seed == TEST_SEED);
        world_request_window(reloaded.world, 15, 15);
        drain_window(&reloaded);
        uint8_t value = 0, meta = 0;
        CHECK(world_get_block(reloaded.world, 255, 70, 255, &value) ==
              WORLD_ACCESS_OK);
        CHECK(value == BLOCK_GOLD_ORE);
        CHECK(world_get_meta(reloaded.world, 255, 70, 255, &meta) ==
              WORLD_ACCESS_OK);
        CHECK(meta == 7);
        CHECK(world_get_block(reloaded.world, 256, 70, 255, &value) ==
              WORLD_ACCESS_OK);
        CHECK(value == BLOCK_STONE);
        game_free(&reloaded);
    }

    /* --- Distant LOD fill pauses while translating ----------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        drain_window(&game);
        /* Restart the distant cache from empty with the window centred: every
           exterior chunk is wanted and none is resident. The window request
           re-syncs the world origin by itself, so the prune is already
           armed here: the 2x2 interior is suppressed, not pending. */
        lod_set_seed(game.lod, TEST_SEED);
        lod_request_window(game.lod, (int)game.x, (int)game.z);
        CHECK(lod_pruned_chunks(game.lod) == 4);
        CHECK(lod_pending_chunks(game.lod) == LOD1_CACHE_CHUNKS - 4);
        /* One step of forward input raises the travel flag ... */
        game_update(&game, INPUT_FORWARD, INPUT_FORWARD, 0.05f);
        CHECK(game.moving == 1);
        /* ... and while it is raised, streaming serves the world only: the
           distant pending count must not move even though the world is idle
           and the LOD has work to do. The update also re-ran the window sync,
           so the prune is active again: the 2x2 interior is suppressed, not
           pending, and the count holds at 49 - 4. */
        for (int i = 0; i < 4; ++i) {
            CHECK(game_load_progress(&game) != WORLD_STEP_ERROR);
            CHECK(game.moving == 1);
        }
        CHECK(lod_pruned_chunks(game.lod) == 4);
        CHECK(lod_pending_chunks(game.lod) == LOD1_CACHE_CHUNKS - 4);
        /* Hands off the keys: the flag clears and the same calls fill. One
           call is one 16-column slice, so twenty calls complete the first
           chunk (16 slices) and start the second. */
        game_update(&game, 0, 0, 0.05f);
        CHECK(game.moving == 0);
        for (int i = 0; i < 20; ++i)
            CHECK(game_load_progress(&game) != WORLD_STEP_ERROR);
        CHECK(lod_pending_chunks(game.lod) < LOD1_CACHE_CHUNKS);
        game_free(&game);
    }

    /* --- Relight queue: big backlogs pause while translating ----------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        drain_window(&game);
        CHECK(world_set_lighting_enabled(game.world, 1) == 1);
        /* Drain the enablement cascade with no input (still). */
        for (int i = 0; i < 100000; ++i) {
            game_update(&game, 0, 0, 0.05f);
            if (game_load_progress(&game) != WORLD_STEP_PENDING) break;
        }
        CHECK(world_light_pending(game.world) == 0);
        CHECK(world_dirty_count(game.world) == 0);
        /* Re-queue the whole window without touching dirty: toggling
           lighting re-marks every ready column (25 pending, big backlog). */
        CHECK(world_set_lighting_enabled(game.world, 0) == 1);
        CHECK(world_set_lighting_enabled(game.world, 1) == 1);
        CHECK(world_light_pending(game.world) == WORLD_CACHE_COLUMNS);
        /* Over budget (as on late device frames): a big backlog must not
           move, whether translating or not. */
        game.stream_conserve = 1;
        for (int i = 0; i < 6; ++i) {
            game_update(&game, INPUT_FORWARD, INPUT_FORWARD, 0.05f);
            CHECK(game.moving == 1);
            CHECK(game_load_progress(&game) != WORLD_STEP_ERROR);
        }
        CHECK(world_light_pending(game.world) == WORLD_CACHE_COLUMNS);
        /* Back on budget: the same calls drain it, still or translating
           (relights are gated by budget, not by motion). */
        game.stream_conserve = 0;
        for (int i = 0; i < 6; ++i) {
            game_update(&game, INPUT_FORWARD, INPUT_FORWARD, 0.05f);
            CHECK(game_load_progress(&game) != WORLD_STEP_ERROR);
        }
        CHECK(world_light_pending(game.world) < WORLD_CACHE_COLUMNS);
        for (int i = 0; i < 100000; ++i) {
            game_update(&game, 0, 0, 0.05f);
            if (game_load_progress(&game) != WORLD_STEP_PENDING) break;
        }
        CHECK(world_light_pending(game.world) == 0);
        game_free(&game);
    }

    /* --- A mined block still flushes and re-lights once stopped --------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        drain_window(&game);
        CHECK(world_set_lighting_enabled(game.world, 1) == 1);
        for (int i = 0; i < 100000; ++i) {
            game_update(&game, 0, 0, 0.05f);
            if (game_load_progress(&game) != WORLD_STEP_PENDING) break;
        }
        CHECK(world_light_pending(game.world) == 0);
        /* Pin the window on the player column so the edit below always
           lands resident. */
        world_request_window(game.world, ((int)game.x) >> 4,
                             ((int)game.z) >> 4);
        drain_window(&game);
        /* One edit while translating: the flush is load-bearing (never
           gated) and completes; the relight queue it leaves behind waits
           for the player to stop, then drains. */
        const int bx = ((int)game.x & ~15) + 8, bz = ((int)game.z & ~15) + 8;
        CHECK(game_set_block(&game, bx, 70, bz, BLOCK_STONE) ==
              WORLD_ACCESS_OK);
        for (int i = 0; i < 200; ++i) {
            game_update(&game, INPUT_FORWARD, INPUT_FORWARD, 0.05f);
            CHECK(game_load_progress(&game) != WORLD_STEP_ERROR);
            if (world_dirty_count(game.world) == 0) break;
        }
        CHECK(world_dirty_count(game.world) == 0);
        CHECK(world_light_pending(game.world) > 0);
        uint8_t value = 0;
        CHECK(world_get_block(game.world, bx, 70, bz, &value) ==
              WORLD_ACCESS_OK && value == BLOCK_STONE);
        for (int i = 0; i < 100000; ++i) {
            game_update(&game, 0, 0, 0.05f);
            if (game_load_progress(&game) != WORLD_STEP_PENDING) break;
        }
        CHECK(world_light_pending(game.world) == 0);
        CHECK(world_get_block(game.world, bx, 70, bz, &value) ==
              WORLD_ACCESS_OK && value == BLOCK_STONE);
        game_free(&game);
    }

    /* --- MNR2 first-run policy keeps legacy files untouched -------------- */
    {
        const char *home = getenv("HOME");
        CHECK(home && home[0]);
        char path[512];
        CHECK(snprintf(path, sizeof(path), "%s/minenano-save.dat", home) > 0);
        CHECK(write_legacy_marker(path));
        /* The manifest from the earlier cross-chunk test is still present, so
           the probe reports VALID even though a legacy file also exists. */
        CHECK(game_probe_save() == SAVE_PROBE_VALID);
        /* A fresh save must not read, rewrite or delete the legacy marker. */
        Game game;
        new_game(&game, TEST_SEED);
        CHECK(game_save(&game));
        static const char marker[16] = {'M', 'I', 'N', 'E', 'N', 'A', 'N', 'O',
                                        12, 0,  0,  0,  'L', 'E', 'G', 'A'};
        CHECK(file_digest_matches(path, marker, sizeof(marker)));
        game_free(&game);
    }

    /* --- Settings persistence and v4 compatibility ---------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.settings.invert_pitch = 1;
        game.settings.render_size = RENDER_200;
        game.settings.sound = 0;
        game.settings.difficulty = DIFFICULTY_PEACEFUL;
        CHECK(game_save_settings(&game));

        /* The current writer emits v7: the eight still-supported fields plus
           the difficulty byte. */
        char settings_path[512];
        const int path_length = snprintf(settings_path, sizeof(settings_path),
                                         "%s/minenano.cfg", game_save_dir());
        CHECK(path_length > 0 && (size_t)path_length < sizeof(settings_path));
        FILE *settings_file = fopen(settings_path, "rb");
        CHECK(settings_file != NULL);
        CHECK(fseek(settings_file, 0, SEEK_END) == 0);
        CHECK(ftell(settings_file) == 25L);
        CHECK(fseek(settings_file, 8, SEEK_SET) == 0);
        uint8_t version_bytes[4];
        CHECK(fread(version_bytes, 1, sizeof(version_bytes), settings_file) ==
              sizeof(version_bytes));
        CHECK(fclose(settings_file) == 0);
        CHECK(version_bytes[0] == 7 && version_bytes[1] == 0 &&
              version_bytes[2] == 0 && version_bytes[3] == 0);

        Game reloaded;
        new_game(&reloaded, TEST_SEED);
        CHECK(game_load_settings(&reloaded));
        CHECK(reloaded.settings.invert_pitch == 1);
        CHECK(reloaded.settings.render_size == RENDER_200);
        CHECK(reloaded.settings.sound == 0);
        CHECK(reloaded.settings.difficulty == DIFFICULTY_PEACEFUL);

        /* Existing v4 files had an eighth byte for CPU FREQ. It must remain
           readable, while that obsolete preference is ignored completely;
           every pre-v7 file comes back with sound on and NORMAL. */
        const uint8_t old_v4_payload[8] = {
            1, 1, SENS_HIGH, RENDER_176, FPS_60, RENDER_DIST_FAR, 0, 4};
        CHECK(write_v4_settings_fixture(old_v4_payload));
        CHECK(game_load_settings(&reloaded));
        CHECK(reloaded.settings.invert_pitch == 1);
        CHECK(reloaded.settings.invert_x == 1);
        CHECK(reloaded.settings.sensitivity == SENS_HIGH);
        CHECK(reloaded.settings.render_size == RENDER_176);
        CHECK(reloaded.settings.fps_limit == FPS_60);
        CHECK(reloaded.settings.render_dist == RENDER_DIST_FAR);
        CHECK(reloaded.settings.lighting == 0);
        CHECK(reloaded.settings.sound == 1);
        CHECK(reloaded.settings.difficulty == DIFFICULTY_NORMAL);

        /* A v5 file (seven bytes, no sound) also loads with sound on. */
        const uint8_t old_v5_payload[7] = {
            1, 1, SENS_HIGH, RENDER_176, FPS_60, RENDER_DIST_FAR, 1};
        CHECK(write_v5_settings_fixture(old_v5_payload));
        CHECK(game_load_settings(&reloaded));
        CHECK(reloaded.settings.lighting == 1);
        CHECK(reloaded.settings.sound == 1);

        game_new_world(&reloaded, 999u);
        CHECK(reloaded.settings.invert_pitch == 1);
        CHECK(game_save_settings(&reloaded));
        drain_window(&reloaded);
        game_free(&game);
        game_free(&reloaded);
    }

    /* --- Hotbar excludes built-in-only blocks ---------------------------- */
    {
        for (int i = 0; i < MINENANO_HOTBAR_SLOTS; ++i) {
            CHECK(MINENANO_HOTBAR[i] != BLOCK_AIR);
            CHECK(MINENANO_HOTBAR[i] != BLOCK_WATER);
            CHECK(MINENANO_HOTBAR[i] != BLOCK_BEDROCK);
        }
    }

    /* --- Creative mode: invincible, instant break, unlimited blocks ------ */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game_set_game_mode(&game, GAME_MODE_CREATIVE);
        CHECK(game_is_creative(&game));
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;      /* forward = +Z */
        game.pitch = 0.0f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;

        /* Stone in front of the eye: creative removes it in a single frame
           even with no pickaxe equipped. */
        CHECK(game_set_block(&game, 8, 6, 10, BLOCK_STONE) == WORLD_ACCESS_OK);
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        CHECK(hx == 8 && hy == 6 && hz == 10);
        game_update(&game, INPUT_BREAK, INPUT_BREAK, 0.05f);
        CHECK(game_block(&game, 8, 6, 10) == BLOCK_AIR);

        /* Survival needs real time for the same block: one frame is not
           enough, which is what makes the creative path above meaningful. */
        game_set_game_mode(&game, GAME_MODE_SURVIVAL);
        CHECK(!game_is_creative(&game));
        CHECK(game_set_block(&game, 8, 6, 10, BLOCK_STONE) == WORLD_ACCESS_OK);
        game_update(&game, INPUT_BREAK, INPUT_BREAK, 0.05f);
        CHECK(game_block(&game, 8, 6, 10) == BLOCK_STONE);

        /* Unlimited blocks: creative places with an empty stack and does not
           consume; survival with the same empty stack refuses. */
        game_set_game_mode(&game, GAME_MODE_CREATIVE);
        CHECK(game_set_block(&game, 8, 6, 9, BLOCK_AIR) == WORLD_ACCESS_OK);
        set_stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 0);
        game.selected_block = BLOCK_PLANKS;
        game.place_cooldown = 0.0f;
        game_update(&game, INPUT_PLACE, INPUT_PLACE, 0.05f);
        CHECK(game_block(&game, 8, 6, 9) == BLOCK_PLANKS);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_PLANKS) == 0);

        game_set_game_mode(&game, GAME_MODE_SURVIVAL);
        CHECK(game_set_block(&game, 8, 6, 9, BLOCK_AIR) == WORLD_ACCESS_OK);
        /* Survival with an empty hand refuses: clear every stock, re-derive
           the hand, and the placement has nothing to spend. */
        set_stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 0);
        set_stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 0);
        game_sync_hand(&game);
        CHECK(game.selected_block == BLOCK_AIR);
        game.place_cooldown = 0.0f;
        game_update(&game, INPUT_PLACE, INPUT_PLACE, 0.05f);
        CHECK(game_block(&game, 8, 6, 9) == BLOCK_AIR);

        /* Invincible: damage is ignored in creative, applied in survival. */
        game_set_game_mode(&game, GAME_MODE_CREATIVE);
        game.health = MAX_PLAYER_HEALTH;
        game_damage(&game, 7);
        CHECK(game.health == MAX_PLAYER_HEALTH);
        game_set_game_mode(&game, GAME_MODE_SURVIVAL);
        game_damage(&game, 7);
        CHECK(game.health == MAX_PLAYER_HEALTH - 7);
        game_free(&game);
    }

    /* --- Game mode survives save and reload ------------------------------ */
    {
        const char *home = getenv("HOME");
        CHECK(home && home[0]);
        Game game;
        new_game(&game, TEST_SEED);
        game_set_game_mode(&game, GAME_MODE_CREATIVE);
        CHECK(game_save(&game));
        game_free(&game);

        Game reloaded;
        new_game(&reloaded, TEST_SEED);
        CHECK(reloaded.game_mode == GAME_MODE_SURVIVAL);
        CHECK(game_load(&reloaded));
        CHECK(reloaded.game_mode == GAME_MODE_CREATIVE);
        CHECK(game_is_creative(&reloaded));
        drain_window(&reloaded);
        game_free(&reloaded);
    }

    /* --- Startup menu: continue, select world and mode selection --------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        /* Slot 1 of this private save directory is ours for the block. */
        (void)game_world_slot_delete(0);
        game.main_menu = 1;
        game.main_menu_index = MAIN_CONTINUE;
        game.main_menu_has_save = 0;
        game.game_mode = GAME_MODE_SURVIVAL;

        /* Navigation wraps through the menu rows. */
        game_update(&game, 0, INPUT_BACK, 0.05f);
        CHECK(game.main_menu_index == MAIN_SELECT_WORLD);
        game_update(&game, 0, INPUT_FORWARD, 0.05f);
        CHECK(game.main_menu_index == MAIN_CONTINUE);

        /* Continue without a save reports it and keeps the menu open. */
        game_update(&game, INPUT_MENU_CONFIRM, INPUT_MENU_CONFIRM, 0.05f);
        CHECK(game.main_menu);
        CHECK(game.status_message == STATUS_NO_WORLD);

        /* SELECT WORLD opens the list; A on the empty first slot opens the
           create screen with its cursor on CREATE. */
        game.main_menu_index = MAIN_SELECT_WORLD;
        game_update(&game, INPUT_MENU_CONFIRM, INPUT_MENU_CONFIRM, 0.05f);
        CHECK(game.world_menu.screen == WORLD_SCREEN_LIST);
        game.world_menu.list_index = 0;
        game_update(&game, INPUT_MENU_CONFIRM, INPUT_MENU_CONFIRM, 0.05f);
        CHECK(game.world_menu.screen == WORLD_SCREEN_CREATE);
        CHECK(game.world_menu.row == CREATE_ROW_CREATE);

        /* The mode row picks the mode of this world. */
        game_update(&game, 0, INPUT_FORWARD, 0.05f);
        CHECK(game.world_menu.row == CREATE_ROW_MODE);
        game_update(&game, INPUT_MENU_CONFIRM, INPUT_MENU_CONFIRM, 0.05f);
        CHECK(game.world_menu.game_mode == GAME_MODE_CREATIVE);
        game_update(&game, 0, INPUT_BACK, 0.05f);
        CHECK(game.world_menu.row == CREATE_ROW_CREATE);

        /* CREATE makes the world with that mode and closes the menu. The
           window then streams through the frame loop: creating a world must
           not block the loop for a whole 5x5 window, and the spawn search
           waits for the terrain exactly the way a load's pose recovery does. */
        game_update(&game, INPUT_MENU_CONFIRM, INPUT_MENU_CONFIRM, 0.05f);
        CHECK(!game.main_menu);
        CHECK(game_world_slot_active() == 0);
        CHECK(game_is_creative(&game));
        CHECK(!game.world_ready);
        CHECK(game.needs_spawn_search);
        drain_window(&game);
        CHECK(game.world_ready);
        CHECK(!game.needs_spawn_search);
        CHECK(game.x > 0.0f && game.x < WORLD_WIDTH);
        CHECK(game.y > 1.0f && game.y < WORLD_HEIGHT);
        game_free(&game);
        /* Hand the root layout back to the rest of the suite. */
        CHECK(game_world_slot_delete(0));
        CHECK(game_world_slot_active() == -1);
    }

    /* --- Startup menu: settings page and quit ---------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.main_menu = 1;
        game.main_menu_settings = 1;
        game.main_menu_index = 0;   /* BACK */
        game.settings.invert_pitch = 0;
        game_update(&game, 0, INPUT_BACK, 0.05f);
        CHECK(game.main_menu_index == 1);
        /* Row 1 is the first settings entry, MENU_INVERT_Y. */
        game_update(&game, INPUT_MENU_CONFIRM, INPUT_MENU_CONFIRM, 0.05f);
        CHECK(game.settings.invert_pitch == 1);
        game_update(&game, 0, INPUT_MENU_CANCEL, 0.05f);
        CHECK(!game.main_menu_settings);

        game.main_menu_index = MAIN_QUIT;
        game_update(&game, INPUT_MENU_CONFIRM, INPUT_MENU_CONFIRM, 0.05f);
        CHECK(game.exit_requested);
        game_free(&game);
    }

    /* --- First-person view model state ---------------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.walk_phase = 0.0f;
        game.yaw = 1.5707963f;   /* walk toward +X */
        game.grounded = 1;
        for (int step = 0; step < 20; ++step)
            game_update(&game, INPUT_FORWARD, 0, 0.05f);
        CHECK(game.walk_phase > 0.0f);   /* the bob advanced while walking */

        /* Standing still must not advance the bob at all. */
        const float resting = game.walk_phase;
        for (int step = 0; step < 20; ++step) game_update(&game, 0, 0, 0.05f);
        CHECK(game.walk_phase == resting);

        /* A placement pulses the swing, which then eases back to rest. */
        game.held_swing = 0.0f;
        game.selected_block = BLOCK_PLANKS;
        set_stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 5);
        game.place_cooldown = 0.0f;
        game.yaw = 0.0f;
        game.pitch = 0.0f;
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        CHECK(game_set_block(&game, 8, 6, 10, BLOCK_STONE) == WORLD_ACCESS_OK);
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        game_update(&game, INPUT_PLACE, INPUT_PLACE, 0.02f);
        CHECK(game.held_swing > 0.5f);
        for (int step = 0; step < 60; ++step) game_update(&game, 0, 0, 0.05f);
        CHECK(game.held_swing == 0.0f);   /* eased back to rest */
        game_free(&game);
    }

    /* --- B0 metadata foundation: placement writes exact bits ------------ */
    {
        /* Slab bottom: clicked top face (placed above hit) -> meta 0. */
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = -1.2f;
        game.selected_block = BLOCK_SLAB;
        set_stock(&game, RECIPE_BLOCK, BLOCK_SLAB, 20);
        game.place_cooldown = 0.0f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        CHECK(ly == hy + 1);
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        CHECK(game_block(&game, lx, ly, lz) == BLOCK_SLAB);
        {
            uint8_t meta = 0xff;
            CHECK(world_get_meta(game.world, lx, ly, lz, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK(meta == 0);
        }
        game_free(&game);
    }
    {
        /* Slab top: clicked bottom face (placed below hit) -> meta 0x8. */
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        for (int z = 4; z <= 12; ++z)
            for (int x = 4; x <= 12; ++x)
                CHECK(game_set_block(&game, x, 8, z, BLOCK_STONE) ==
                      WORLD_ACCESS_OK);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = 1.2f;
        game.selected_block = BLOCK_SLAB;
        set_stock(&game, RECIPE_BLOCK, BLOCK_SLAB, 20);
        game.place_cooldown = 0.0f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        CHECK(hy == 8 && ly == 7);
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        CHECK(game_block(&game, lx, ly, lz) == BLOCK_SLAB);
        {
            uint8_t meta = 0;
            CHECK(world_get_meta(game.world, lx, ly, lz, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK(meta == 0x8);
        }
        game_free(&game);
    }
    {
        /* Stairs facing from yaw: 0 -> +Z (2), +90deg -> +X (1). */
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = -0.7f;
        game.selected_block = BLOCK_WOOD_STAIRS;
        set_stock(&game, RECIPE_BLOCK, BLOCK_WOOD_STAIRS, 20);
        game.place_cooldown = 0.0f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        CHECK(game_block(&game, lx, ly, lz) == BLOCK_WOOD_STAIRS);
        {
            uint8_t meta = 0xff;
            CHECK(world_get_meta(game.world, lx, ly, lz, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK((meta & 0x3) == 2);
        }
        game_free(&game);
    }
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 1.5707963f;
        game.pitch = -0.7f;
        game.selected_block = BLOCK_COBBLESTONE_STAIRS;
        set_stock(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE_STAIRS, 20);
        game.place_cooldown = 0.0f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        CHECK(game_block(&game, lx, ly, lz) == BLOCK_COBBLESTONE_STAIRS);
        {
            uint8_t meta = 0xff;
            CHECK(world_get_meta(game.world, lx, ly, lz, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK((meta & 0x3) == 1);
        }
        game_free(&game);
    }
    {
        /* Torch floor (top face) -> 5; wall (side face) -> 1..4. */
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = -1.2f;
        game.selected_block = BLOCK_TORCH;
        set_stock(&game, RECIPE_BLOCK, BLOCK_TORCH, 20);
        game.place_cooldown = 0.0f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        CHECK(ly == hy + 1);
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        CHECK(game_block(&game, lx, ly, lz) == BLOCK_TORCH);
        {
            uint8_t meta = 0;
            CHECK(world_get_meta(game.world, lx, ly, lz, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK(meta == 5);
        }
        /* Wall: stone at eye height ahead, click its side. */
        CHECK(game_set_block(&game, 8, 6, 10, BLOCK_STONE) ==
              WORLD_ACCESS_OK);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = 0.0f;
        game.selected_block = BLOCK_TORCH;
        set_stock(&game, RECIPE_BLOCK, BLOCK_TORCH, 20);
        game.place_cooldown = 0.0f;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        CHECK(hx == 8 && hy == 6 && hz == 10);
        CHECK(lx == 8 && ly == 6 && lz == 9);
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        CHECK(game_block(&game, 8, 6, 9) == BLOCK_TORCH);
        {
            uint8_t meta = 0;
            CHECK(world_get_meta(game.world, 8, 6, 9, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK(meta >= 1 && meta <= 4);
        }
        game_free(&game);
    }
    {
        /* Snow stacking: snow onto snow bumps hit meta+1, cap 7. */
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        CHECK(game_set_block(&game, 8, 5, 8, BLOCK_SNOW_LAYER) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, 8, 5, 8, 0) == WORLD_ACCESS_OK);
        game.x = 8.5f;
        game.z = 7.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = -1.2f;
        game.selected_block = BLOCK_SNOW_LAYER;
        set_stock(&game, RECIPE_BLOCK, BLOCK_SNOW_LAYER, 20);
        game.place_cooldown = 0.0f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        CHECK(hx == 8 && hy == 5 && hz == 8);
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        {
            uint8_t meta = 0xff;
            CHECK(world_get_meta(game.world, 8, 5, 8, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK((meta & 0x7) == 1);
        }
        CHECK(game_block(&game, lx, ly, lz) == BLOCK_AIR);
        /* Cap: meta 7 stays 7 and spills a fresh layer on top. From feet 6.0
           the ray enters from above (last 8,6,8) with no player overlap. */
        CHECK(game_set_meta(&game, 8, 5, 8, 7) == WORLD_ACCESS_OK);
        game.y = 6.0f + PLAYER_EYE_HEIGHT;
        game.place_cooldown = 0.0f;
        set_stock(&game, RECIPE_BLOCK, BLOCK_SNOW_LAYER, 20);
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        CHECK(hx == 8 && hy == 5 && hz == 8);
        CHECK(lx == 8 && ly == 6 && lz == 8);
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        {
            uint8_t meta = 0;
            CHECK(world_get_meta(game.world, 8, 5, 8, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK((meta & 0x7) == 7);
        }
        CHECK(game_block(&game, 8, 6, 8) == BLOCK_SNOW_LAYER);
        game_free(&game);
    }
    {
        /* Door pair: lower (facing<<2), upper (facing<<2)|0x2. */
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;   /* facing 2 -> lower meta 0x8 */
        game.pitch = -0.7f;
        game.selected_block = BLOCK_WOOD_DOOR;
        set_stock(&game, RECIPE_BLOCK, BLOCK_WOOD_DOOR, 20);
        game.place_cooldown = 0.0f;
        int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
        CHECK(game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz));
        game_update(&game, 0, INPUT_PLACE, 0.016f);
        CHECK(game_block(&game, lx, ly, lz) == BLOCK_WOOD_DOOR);
        CHECK(game_block(&game, lx, ly + 1, lz) == BLOCK_WOOD_DOOR);
        {
            uint8_t lo = 0xff, hi = 0xff;
            CHECK(world_get_meta(game.world, lx, ly, lz, &lo) ==
                  WORLD_ACCESS_OK);
            CHECK(world_get_meta(game.world, lx, ly + 1, lz, &hi) ==
                  WORLD_ACCESS_OK);
            CHECK(lo == (uint8_t)(2 << 2));
            CHECK(hi == (uint8_t)((2 << 2) | 0x2));
        }
        /* Wool/cake fresh placement stores 0. */
        Game wool;
        new_game(&wool, TEST_SEED);
        flat_arena(&wool);
        wool.x = 8.5f;
        wool.z = 8.5f;
        wool.y = 5.0f + PLAYER_EYE_HEIGHT;
        wool.yaw = 0.0f;
        wool.pitch = -0.7f;
        wool.selected_block = BLOCK_WOOL;
        set_stock(&wool, RECIPE_BLOCK, BLOCK_WOOL, 20);
        wool.place_cooldown = 0.0f;
        CHECK(game_ray_target(&wool, &hx, &hy, &hz, &lx, &ly, &lz));
        wool.place_cooldown = 0.0f;
        game_update(&wool, 0, INPUT_PLACE, 0.016f);
        {
            uint8_t meta = 0xff;
            CHECK(world_get_meta(wool.world, lx, ly, lz, &meta) ==
                  WORLD_ACCESS_OK);
            CHECK(meta == 0);
        }
        game_free(&wool);
        game_free(&game);
    }

    /* --- anim_time advances on play frames, frozen on pause ------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        CHECK(game.anim_time == 0.0f);
        game_update(&game, 0, 0, 0.05f);
        CHECK(fabsf(game.anim_time - 0.05f) < 0.0001f);
        game_update(&game, 0, INPUT_MENU, 0.05f);
        CHECK(game.paused);
        const float frozen = game.anim_time;
        game_update(&game, 0, 0, 0.05f);
        CHECK(game.anim_time == frozen);
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.05f);
        CHECK(!game.paused);
        game_update(&game, 0, 0, 0.05f);
        CHECK(game.anim_time > frozen);
        CHECK(game.tick_div <= 2);
        game_free(&game);
    }

    /* --- Deferred tick: furnace still smelts; torch smoke puffs rise ---- */
    {
        Game furnace;
        new_game(&furnace, TEST_SEED);
        flat_arena(&furnace);
        (void)game_set_block(&furnace, 8, 5, 12, BLOCK_FURNACE);
        furnace.furnace_count = 1;
        memset(&furnace.furnaces[0], 0, sizeof(FurnaceEntity));
        furnace.furnaces[0].x = 8;
        furnace.furnaces[0].y = 5;
        furnace.furnaces[0].z = 12;
        furnace.furnaces[0].input_id = BLOCK_IRON_ORE;
        furnace.furnaces[0].input_count = 1;
        furnace.furnaces[0].fuel_id = ITEM_COAL;
        furnace.furnaces[0].fuel_count = 1;
        for (int tick = 0; tick < 120; ++tick)
            game_update(&furnace, 0, 0, 0.1f);
        CHECK(furnace.furnaces[0].output_id == ITEM_IRON_INGOT);
        CHECK(furnace.furnaces[0].output_count == 1);
        CHECK(game_block(&furnace, 8, 5, 12) == BLOCK_LIT_FURNACE);
        game_free(&furnace);
    }
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        CHECK(game_set_block(&game, 9, 5, 9, BLOCK_TORCH) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, 9, 5, 9, 5) == WORLD_ACCESS_OK);
        for (int step = 0; step < 12; ++step)
            game_update(&game, 0, 0, 0.1f);
        int smokes = 0;
        for (int i = 0; i < BREAK_PARTICLE_LIMIT; ++i) {
            if (game.break_particles[i].alive &&
                game.break_particles[i].smoke) {
                ++smokes;
                CHECK(game.break_particles[i].vy > 0.0f);
            }
        }
        CHECK(smokes >= 1 && smokes <= 2);
        game_free(&game);
    }
    /* Ground drops: a spawned block falls, comes to rest on the arena floor
       instead of sinking through it, drifts toward a nearby player (magnet)
       and is collected into the inventory; an old drop expires on its own.
       The bob the renderer draws is cosmetic and never moves the body. */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        const unsigned dirt_before =
            game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT);
        CHECK(game_spawn_item(&game, RECIPE_BLOCK, BLOCK_DIRT, 1,
                              13.5f, 10.0f, 8.5f));
        /* Ten blocks out is past the magnet: sixty frames must settle it on
           the floor without collecting it. */
        for (int step = 0; step < 60; ++step) game_update(&game, 0, 0, 0.1f);
        const ItemEntity *rested = NULL;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
            if (game.items[i].alive && game.items[i].kind == RECIPE_BLOCK &&
                game.items[i].id == BLOCK_DIRT) {
                rested = &game.items[i];
                break;
            }
        }
        CHECK(rested != NULL);
        CHECK(rested->y > 4.8f && rested->y < 5.4f);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) == dirt_before);
        /* Step to two blocks out: the magnet must drag it in and the pickup
           must store exactly one dirt. */
        game.x = 11.3f;
        for (int step = 0; step < 120; ++step) game_update(&game, 0, 0, 0.1f);
        int still_alive = 0;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
            if (game.items[i].alive && game.items[i].kind == RECIPE_BLOCK &&
                game.items[i].id == BLOCK_DIRT)
                ++still_alive;
        }
        CHECK(still_alive == 0);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) == dirt_before + 1);
        /* A drop past its lifetime winks out instead of lingering. */
        CHECK(game_spawn_item(&game, RECIPE_BLOCK, BLOCK_DIRT, 1,
                              16.5f, 10.0f, 8.5f));
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
            if (game.items[i].alive) game.items[i].age = ITEM_ENTITY_LIFETIME;
        }
        for (int step = 0; step < 5; ++step) game_update(&game, 0, 0, 0.1f);
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
            CHECK(!game.items[i].alive);
        game_free(&game);
    }
    /* Partial pickup: room for 3 of a 10-drop stores 3, shrinks the entity
       to 7 (no dupe, nothing vanishes), and the rest lands once room frees.
       Totals across pool + entity are conserved at every step. */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        game.x = 8.5f;
        game.z = 8.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        set_stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 96);
        /* Nearly-full pool: every other slot a full stack, so the 10-drop
           has merge room for exactly 3 and nowhere for the rest. */
        int filler = 0;
        for (int id = 1; id < BLOCK_COUNT && filler < 35; ++id) {
            if (id == BLOCK_DIRT) continue;
            set_stock(&game, RECIPE_BLOCK, (uint8_t)id, 99);
            ++filler;
        }
        CHECK(filler == 35);
        CHECK(inv_empty_slots(game.slots) == 0);
        CHECK(game_spawn_item(&game, RECIPE_BLOCK, BLOCK_DIRT, 10,
                              8.5f, 5.2f, 8.5f));
        for (int step = 0; step < 120; ++step) game_update(&game, 0, 0, 0.1f);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) == 99);
        const ItemEntity *rest = NULL;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
            if (game.items[i].alive && game.items[i].kind == RECIPE_BLOCK &&
                game.items[i].id == BLOCK_DIRT) {
                rest = &game.items[i];
                break;
            }
        }
        CHECK(rest != NULL);
        CHECK(rest->count == 7);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) + rest->count ==
              106);
        /* Free ten: the shrunken drop finishes. */
        CHECK(game_inv_remove(&game, RECIPE_BLOCK, BLOCK_DIRT, 10) == 10);
        for (int step = 0; step < 120; ++step) game_update(&game, 0, 0, 0.1f);
        int still_alive = 0;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
            if (game.items[i].alive && game.items[i].kind == RECIPE_BLOCK &&
                game.items[i].id == BLOCK_DIRT)
                ++still_alive;
        }
        CHECK(still_alive == 0);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) == 96);
        game_free(&game);
    }
    /* Throw-away through the real UI path: L+A on the INVENTORY pane drops
       one from the pointed slot (partial by design), keeps the pane open, and
       toasts DROPPED. */
    {
        Game game;
        new_game(&game, TEST_SEED);
        set_stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 5);
        game.selected_block = BLOCK_DIRT;
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_INVENTORY;
        game.inv_cursor = (uint8_t)game_find_block_slot(&game, BLOCK_DIRT);
        CHECK(game.inv_cursor < INV_SLOT_LIMIT);
        game_update(&game, INPUT_MODIFIER, INPUT_MENU_CONFIRM, 0.02f);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) == 4);
        CHECK(game.inventory_open == 1);
        CHECK(game.status_message == STATUS_DROPPED);
        const ItemEntity *thrown = NULL;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
            if (game.items[i].alive && game.items[i].kind == RECIPE_BLOCK &&
                game.items[i].id == BLOCK_DIRT) {
                thrown = &game.items[i];
                break;
            }
        }
        CHECK(thrown != NULL);
        CHECK(thrown->count == 1);
        game_free(&game);
    }

    /* --- Mob collision reads partial shapes through the live wiring ------ */
    {
        /* game_mob_box_free is the callback the shipping game hands to the
           mob module and the only place the live world's geometry meets a mob
           body. A bottom slab must support a body at its own top (half a
           block above the floor), a stone block one whole block above it, and
           a torch -- a shape with no collision volume -- must not support a
           body at all. The module-level geometry cases live in
           tests/test_mob_shapes.c; this is the end-to-end guard that the two
           agree. */
        static const struct {
            uint8_t id;
            const char *name;
            float lowest;   /* expected feet, exclusive */
            float highest;
        } cases[] = {
            {BLOCK_SLAB, "bottom slab", 5.30f, 5.60f},
            {BLOCK_STONE, "stone", 5.90f, 6.10f},
            {BLOCK_TORCH, "torch", 4.90f, 5.10f},
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            Game game;
            new_game(&game, TEST_SEED);
            flat_arena(&game);   /* the stone floor tops out at y = 5 */
            CHECK(game_set_block(&game, 10, 5, 10, cases[i].id) ==
                  WORLD_ACCESS_OK);
            CHECK(game_set_meta(&game, 10, 5, 10, 0) == WORLD_ACCESS_OK);
            /* Park the spawner: the pool holds only the body under test. */
            game.mobs.spawner.timer = -1.0e9f;
            mob_setup(&game.mobs.mobs[0], MOB_KIND_PIG, 10.5f, 8.5f, 10.5f);
            game.mobs.mobs[0].ai_state = MOB_AI_IDLE;
            game.mobs.mobs[0].state_timer = 1.0e9f;
            game.mobs.mobs[0].on_ground = 0;
            for (int step = 0; step < 50; ++step)
                game_update(&game, 0, 0, 0.05f);
            const Mob *mob = mobs_at(&game.mobs, 0);
            if (!mob) {
                (void)fprintf(stderr, "mob fell out of the world over %s\n",
                              cases[i].name);
                game_free(&game);
                return 1;
            }
            CHECK(mob->on_ground == 1);
            CHECK(mob->y > cases[i].lowest && mob->y < cases[i].highest);
            game_free(&game);
        }
    }

    /* --- A mob slides along a live wall instead of stopping dead -------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        flat_arena(&game);
        /* A wall plane at x == 11, tall enough that no step-up clears it. */
        for (int z = 6; z <= 14; ++z)
            for (int y = 5; y <= 8; ++y)
                CHECK(game_set_block(&game, 11, y, z, BLOCK_STONE) ==
                      WORLD_ACCESS_OK);
        game.mobs.spawner.timer = -1.0e9f;
        /* A passive body with a parked heading, walking north-west, so the
           desired motion is a true diagonal into the wall (sin and cos of
           5*pi/4 are both -0.707). */
        mob_setup(&game.mobs.mobs[0], MOB_KIND_PIG, 13.5f, 5.0f, 9.5f);
        game.mobs.mobs[0].ai_state = MOB_AI_WANDER;
        game.mobs.mobs[0].state_timer = 1.0e9f;
        game.mobs.mobs[0].yaw = 5.0f * 3.14159265f / 4.0f;
        const float start_z = game.mobs.mobs[0].z;
        for (int step = 0; step < 60; ++step) {
            game_update(&game, 0, 0, 0.05f);
            const Mob *mob = mobs_at(&game.mobs, 0);
            CHECK(mob != NULL);
            CHECK(mob->x - mob->width * 0.5f >= 11.0f - 1.0e-3f);
        }
        const Mob *mob = mobs_at(&game.mobs, 0);
        CHECK(mob != NULL);
        CHECK(mob->x - mob->width * 0.5f > 11.4f);   /* pressed on the wall */
        CHECK(start_z - mob->z > 1.5f);              /* and slid along it */
        game_free(&game);
    }

    (void)puts("all game logic, world and collision checks passed successfully!");
    return 0;
}
