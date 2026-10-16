/* Mechanics pass: the chain piston, the era's fire numbers, the bed's
 * "obstructed" rule and the falling-block crush - driven through game_update
 * and the public game_* surface like the survival pass. Each case builds its
 * own fixture in a cleared arena around the spawn.
 */
#include "game.h"
#include "mobs.h"
#include "shapes.h"
#include "world.h"
#include "world_sim.h"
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

static uint8_t block_at(Game *game, int x, int y, int z) {
    return game_block(game, x, y, z);
}

static int falling_alive(Game *game) {
    int n = 0;
    for (int i = 0; i < FALLING_LIMIT; ++i)
        if (game->falling[i].alive) ++n;
    return n;
}

static void clear_box(Game *game, int x0, int x1, int y0, int y1, int z0,
                      int z1) {
    for (int x = x0; x <= x1; ++x)
        for (int z = z0; z <= z1; ++z)
            for (int y = y0; y <= y1; ++y) {
                (void)game_set_block(game, x, y, z, BLOCK_AIR);
                (void)game_set_meta(game, x, y, z, 0);
            }
}

/* A piston facing +x at (x,y,z) with a lever behind it, lever off. */
static void setup_piston(Game *game, int x, int y, int z, uint8_t kind) {
    (void)game_set_block(game, x - 1, y, z, BLOCK_LEVER);
    (void)game_set_meta(game, x - 1, y, z, 0);
    (void)game_set_block(game, x, y, z, kind);
    (void)game_set_meta(game, x, y, z, 1);
}

static int piston_extended(Game *game, int x, int y, int z) {
    uint8_t meta = 0;
    (void)world_get_meta(game->world, x, y, z, &meta);
    return (meta & 0x4u) != 0;
}

/* --- 1. Chain piston: 12 move, 13 refuse, immovables stop the line ---- */
static int test_piston_chain(Game *game) {
    const int x = arena_px - 2, y = arena_feet, z = arena_pz + 3;
    clear_box(game, x - 1, x + 20, y, y + 1, z, z);
    for (int i = -1; i <= 20; ++i)
        (void)game_set_block(game, x + i, y - 1, z, BLOCK_STONE);

    /* Twelve dirt in a row: all twelve shift one cell. */
    setup_piston(game, x, y, z, BLOCK_PISTON);
    for (int i = 1; i <= 12; ++i)
        (void)game_set_block(game, x + i, y, z, BLOCK_DIRT);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.3f);
    CHECK(piston_extended(game, x, y, z));
    CHECK(game_block(game, x + 1, y, z) == BLOCK_PISTON_HEAD);
    for (int i = 2; i <= 13; ++i)
        CHECK(game_block(game, x + i, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 14, y, z) == BLOCK_AIR);

    /* A plain piston leaves them where they stand on retract. */
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);
    CHECK(!piston_extended(game, x, y, z));
    CHECK(game_block(game, x + 1, y, z) == BLOCK_AIR);
    CHECK(game_block(game, x + 2, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 13, y, z) == BLOCK_DIRT);

    /* Thirteen in a row: the whole extension is refused. */
    clear_box(game, x + 1, x + 20, y, y, z, z);
    for (int i = 1; i <= 13; ++i)
        (void)game_set_block(game, x + i, y, z, BLOCK_DIRT);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.3f);
    CHECK(!piston_extended(game, x, y, z));
    CHECK(game_block(game, x + 1, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 13, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 14, y, z) == BLOCK_AIR);
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.2f);

    /* Immovables anywhere in the line refuse it. */
    const uint8_t stoppers[] = {BLOCK_OBSIDIAN, BLOCK_BEDROCK, BLOCK_CHEST,
                                BLOCK_FURNACE, BLOCK_MONSTER_SPAWNER};
    for (size_t s = 0; s < sizeof(stoppers); ++s) {
        clear_box(game, x + 1, x + 20, y, y, z, z);
        for (int i = 1; i <= 5; ++i)
            (void)game_set_block(game, x + i, y, z, BLOCK_DIRT);
        (void)game_set_block(game, x + 4, y, z, stoppers[s]);
        (void)game_set_meta(game, x - 1, y, z, 1);
        advance(game, 0.3f);
        CHECK(!piston_extended(game, x, y, z));
        CHECK(game_block(game, x + 1, y, z) == BLOCK_DIRT);
        CHECK(game_block(game, x + 4, y, z) == stoppers[s]);
        CHECK(game_block(game, x + 6, y, z) == BLOCK_AIR);
        (void)game_set_meta(game, x - 1, y, z, 0);
        advance(game, 0.2f);
    }

    /* A retracted piston body rides in the chain. */
    clear_box(game, x + 1, x + 20, y, y, z, z);
    (void)game_set_block(game, x + 1, y, z, BLOCK_DIRT);
    (void)game_set_block(game, x + 2, y, z, BLOCK_PISTON);
    (void)game_set_meta(game, x + 2, y, z, 1);
    (void)game_set_block(game, x + 3, y, z, BLOCK_DIRT);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.3f);
    CHECK(piston_extended(game, x, y, z));
    CHECK(game_block(game, x + 3, y, z) == BLOCK_PISTON);
    CHECK(game_block(game, x + 4, y, z) == BLOCK_DIRT);
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);

    /* Sticky pulls exactly one block back. */
    clear_box(game, x + 1, x + 20, y, y, z, z);
    setup_piston(game, x, y, z, BLOCK_STICKY_PISTON);
    (void)game_set_block(game, x + 2, y, z, BLOCK_DIRT);
    (void)game_set_block(game, x + 3, y, z, BLOCK_DIRT);
    (void)game_set_block(game, x + 4, y, z, BLOCK_DIRT);
    (void)game_set_meta(game, x - 1, y, z, 1);
    advance(game, 0.3f);
    /* The head cell was air, so nothing was shoved; the arm just stands. */
    CHECK(game_block(game, x + 1, y, z) == BLOCK_PISTON_HEAD);
    CHECK(game_block(game, x + 2, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 4, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 5, y, z) == BLOCK_AIR);
    (void)game_set_meta(game, x - 1, y, z, 0);
    advance(game, 0.3f);
    /* Retract: the block one past the head comes back into the head's cell;
       the rest of the line stays put. */
    CHECK(game_block(game, x + 1, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 2, y, z) == BLOCK_AIR);
    CHECK(game_block(game, x + 3, y, z) == BLOCK_DIRT);
    CHECK(game_block(game, x + 4, y, z) == BLOCK_DIRT);
    clear_box(game, x - 1, x + 20, y, y + 1, z, z);
    return 0;
}

/* --- 2. Bed: the obstructed rule -------------------------------------- */
static int test_bed_obstructed(Game *game) {
    /* Two blocks off, the aim ray dips under a roof stone at head height and
       enters the bed's top face: adjacent, the roof itself would be hit. */
    const int x = arena_px - 1, z = arena_pz;
    (void)game_set_block(game, x, arena_feet, z, BLOCK_BED);
    game->x = (float)(x + 2) + 0.5f;
    game->z = (float)z + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    face_block(game, x, arena_feet, z);
    CHECK(block_at(game, x, arena_feet, z) == BLOCK_BED);
    CHECK(strcmp(game_status_text(STATUS_BED_OBSTRUCTED), "BED OBSTRUCTED") == 0);

    /* A solid block in either cell above: the night is not slept, the
       spawn still moves. */
    for (int roof = 1; roof <= 2; ++roof) {
        (void)game_set_block(game, x, arena_feet + roof, z, BLOCK_STONE);
        game->day_phase = 0.0f;
        game->health = 10;
        game->status_message = STATUS_NONE;
        press(game, INPUT_CRAFT);
        CHECK(game->status_message == STATUS_BED_OBSTRUCTED);
        CHECK(game->day_phase < 0.05f || game->day_phase > 0.95f);
        CHECK(game->health == 10);
        CHECK(game->has_bed_spawn == 1 && game->bed_x == x && game->bed_z == z);
        (void)game_set_block(game, x, arena_feet + roof, z, BLOCK_AIR);
    }
    /* A solid block three above is no obstruction, nor is a plant. */
    (void)game_set_block(game, x, arena_feet + 3, z, BLOCK_STONE);
    (void)game_set_block(game, x, arena_feet + 1, z, BLOCK_TALL_GRASS);
    game->day_phase = 0.0f;
    press(game, INPUT_CRAFT);
    CHECK(game->status_message == STATUS_SLEEPING);
    CHECK(game->day_phase > 0.24f && game->day_phase < 0.26f);
    /* By day the roof does not matter: the bed only sets the spawn. */
    (void)game_set_block(game, x, arena_feet + 1, z, BLOCK_STONE);
    game->day_phase = 0.5f;
    press(game, INPUT_CRAFT);
    CHECK(game->status_message == STATUS_BED_SET);
    (void)game_set_block(game, x, arena_feet + 1, z, BLOCK_AIR);
    (void)game_set_block(game, x, arena_feet + 3, z, BLOCK_AIR);
    return 0;
}

/* --- 3. Falling blocks crush what they land on ------------------------- */
static int test_crush(Game *game) {
    const int px = arena_px, pz = arena_pz;
    /* A column above the player: stone at +9, sand on it; pull the stone. */
    clear_box(game, px, px, arena_feet + 1, arena_feet + 12, pz, pz);
    (void)game_set_block(game, px, arena_feet + 9, pz, BLOCK_STONE);
    (void)game_set_block(game, px, arena_feet + 10, pz, BLOCK_SAND);
    game->health = MAX_PLAYER_HEALTH;
    (void)game_set_block(game, px, arena_feet + 9, pz, BLOCK_AIR);
    CHECK(falling_alive(game) == 1);
    advance(game, 2.0f);
    CHECK(falling_alive(game) == 0);
    /* Fell ~8 blocks onto the head: ceil(distance) half-hearts, 1..10. */
    CHECK(game->health < MAX_PLAYER_HEALTH);
    CHECK(game->health >= MAX_PLAYER_HEALTH - FALL_CRUSH_MAX);
    /* The block shattered to its item instead of fusing into the body. */
    CHECK(block_at(game, px, arena_feet, pz) == BLOCK_AIR);
    CHECK(block_at(game, px, arena_feet + 1, pz) == BLOCK_AIR);

    /* A short fall (about two blocks over the head) hits for less. */
    clear_box(game, px, px, arena_feet + 1, arena_feet + 12, pz, pz);
    (void)game_set_block(game, px, arena_feet + 3, pz, BLOCK_STONE);
    (void)game_set_block(game, px, arena_feet + 4, pz, BLOCK_GRAVEL);
    const int before = game->health;
    (void)game_set_block(game, px, arena_feet + 3, pz, BLOCK_AIR);
    advance(game, 1.5f);
    CHECK(game->health < before);
    CHECK(before - game->health <= 3);

    /* Creative players take nothing. */
    game->game_mode = GAME_MODE_CREATIVE;
    clear_box(game, px, px, arena_feet + 1, arena_feet + 12, pz, pz);
    (void)game_set_block(game, px, arena_feet + 6, pz, BLOCK_STONE);
    (void)game_set_block(game, px, arena_feet + 7, pz, BLOCK_SAND);
    const int h2 = game->health;
    (void)game_set_block(game, px, arena_feet + 6, pz, BLOCK_AIR);
    advance(game, 1.5f);
    CHECK(game->health == h2);
    game->game_mode = GAME_MODE_SURVIVAL;

    /* A pig under the column is hurt the same way. */
    clear_box(game, px + 3, px + 3, arena_feet + 1, arena_feet + 12, pz + 3,
              pz + 3);
    mobs_init(&game->mobs, 0);
    mob_setup(&game->mobs.mobs[0], MOB_KIND_PIG, (float)(px + 3) + 0.5f,
              (float)arena_feet, (float)(pz + 3) + 0.5f);
    game->mobs.mobs[0].alive = 1;
    const float pig_hp = game->mobs.mobs[0].health;
    (void)game_set_block(game, px + 3, arena_feet + 7, pz + 3, BLOCK_STONE);
    (void)game_set_block(game, px + 3, arena_feet + 8, pz + 3, BLOCK_SAND);
    (void)game_set_block(game, px + 3, arena_feet + 7, pz + 3, BLOCK_AIR);
    advance(game, 1.5f);
    CHECK(!game->mobs.mobs[0].alive || game->mobs.mobs[0].health < pig_hp);
    return 0;
}

/* --- 4. Fire: era rates, spread, TNT, eternal flame -------------------- */
static int count_blocks(Game *game, int x0, int x1, int y0, int y1, int z0,
                        int z1, uint8_t id) {
    int n = 0;
    for (int x = x0; x <= x1; ++x)
        for (int z = z0; z <= z1; ++z)
            for (int y = y0; y <= y1; ++y)
                if (block_at(game, x, y, z) == id) ++n;
    return n;
}

static void light(Game *game, int x, int y, int z) {
    (void)game_set_block(game, x, y, z, BLOCK_FIRE);
    (void)game_set_meta(game, x, y, z, 0);
    world_sim_note_fire(x, y, z);
}

static int test_fire(Game *game) {
    const int px = arena_px, pz = arena_pz, y = arena_feet;
    game->weather = WEATHER_CLEAR;
    game->weather_timer = 1e9f;

    /* A wool wall with one flame beside it: the fire spreads and eats it. */
    clear_box(game, px - 4, px + 4, y, y + 4, pz - 4, pz + 4);
    for (int x = px - 3; x <= px + 3; ++x)
        for (int zz = pz + 2; zz <= pz + 3; ++zz)
            for (int h = 0; h <= 3; ++h)
                (void)game_set_block(game, x, y + h, zz, BLOCK_WOOL);
    light(game, px, y, pz + 1);
    int peak = 0;
    const int wool_start = count_blocks(game, px - 4, px + 4, y, y + 4,
                                        pz - 4, pz + 4, BLOCK_WOOL);
    for (int step = 0; step < 200; ++step) {
        advance(game, 0.5f);
        game->health = MAX_PLAYER_HEALTH;
        const int fires = count_blocks(game, px - 4, px + 4, y, y + 4,
                                       pz - 4, pz + 4, BLOCK_FIRE);
        if (fires > peak) peak = fires;
    }
    const int wool_end = count_blocks(game, px - 4, px + 4, y, y + 4, pz - 4,
                                      pz + 4, BLOCK_WOOL);
    CHECK(peak >= 2);
    CHECK(wool_end < wool_start);

    /* A flame with nothing to eat on stone dies. */
    clear_box(game, px - 4, px + 4, y, y + 4, pz - 4, pz + 4);
    light(game, px, y, pz + 1);
    for (int step = 0;
         step < 400 && block_at(game, px, y, pz + 1) == BLOCK_FIRE; ++step) {
        advance(game, 0.5f);
        game->health = MAX_PLAYER_HEALTH;
    }
    CHECK(block_at(game, px, y, pz + 1) == BLOCK_AIR);

    /* Eternal flame on netherrack. */
    (void)game_set_block(game, px, y - 1, pz + 1, BLOCK_NETHERRACK);
    light(game, px, y, pz + 1);
    for (int step = 0; step < 120; ++step) {
        advance(game, 0.5f);
        game->health = MAX_PLAYER_HEALTH;
    }
    CHECK(block_at(game, px, y, pz + 1) == BLOCK_FIRE);
    (void)game_set_block(game, px, y - 1, pz + 1, BLOCK_STONE);

    /* TNT touched by fire primes. */
    clear_box(game, px - 4, px + 4, y, y + 4, pz - 4, pz + 4);
    (void)game_set_block(game, px + 2, y, pz + 2, BLOCK_TNT);
    (void)game_set_block(game, px + 2, y, pz + 1, BLOCK_PLANKS);
    light(game, px + 2, y + 1, pz + 1);
    light(game, px + 2, y + 1, pz + 2);
    int lit = 0;
    for (int step = 0; step < 400 && !lit; ++step) {
        advance(game, 0.25f);
        game->health = MAX_PLAYER_HEALTH;
        for (int i = 0; i < PRIMED_TNT_LIMIT; ++i)
            if (game->primed_tnt[i].fuse > 0.0f) lit = 1;
    }
    CHECK(lit);

    /* Water beside the flame puts it out. */
    clear_box(game, px - 4, px + 4, y, y + 4, pz - 4, pz + 4);
    (void)game_set_block(game, px - 2, y, pz, BLOCK_PLANKS);
    light(game, px - 2, y + 1, pz);
    (void)game_set_block(game, px - 3, y + 1, pz, BLOCK_WATER);
    for (int step = 0;
         step < 200 && block_at(game, px - 2, y + 1, pz) == BLOCK_FIRE; ++step)
        advance(game, 0.5f);
    CHECK(block_at(game, px - 2, y + 1, pz) != BLOCK_FIRE);
    return 0;
}

int main(void) {
    static Game game;
    new_game(&game, TEST_SEED);
    build_arena(&game);
    if (test_piston_chain(&game)) return 1;
    build_arena(&game);
    if (test_bed_obstructed(&game)) return 1;
    build_arena(&game);
    if (test_crush(&game)) return 1;
    build_arena(&game);
    if (test_fire(&game)) return 1;
    (void)puts("mechanics pass checks passed successfully!");
    return 0;
}
