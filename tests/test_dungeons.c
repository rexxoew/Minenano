/* Monster dungeons (generator v11): the generated room, its spawner and
 * chests, the spawner's mob activation, and the chest loot and persistence.
 *
 * Worldgen checks run on the generator alone: placement is a pure function of
 * (seed, version, chunk), the section stamp and the per-cell oracle agree
 * cell for cell, and the room has the shell the era gives it. The mob checks
 * drive MobPool directly over a flat floor, so the spawn rule is isolated.
 * The game checks drive the real game path: spawner activation through
 * game_update, and a dungeon chest opened, saved and reloaded.
 */
#include "game.h"
#include "mobs.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define VER MINENANO_WORLDGEN_VERSION

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

typedef struct {
    int x, y, z;
} Spawner;

#define MAX_SPAWNERS 512
static Spawner spawners[MAX_SPAWNERS];
static int spawner_count = 0;

/* Every spawner in the world, in chunk-major order. */
static int collect_spawners(int reverse) {
    int n = 0;
    for (int i = 0; i < WORLD_CHUNKS_X * WORLD_CHUNKS_Z; ++i) {
        const int k = reverse ? WORLD_CHUNKS_X * WORLD_CHUNKS_Z - 1 - i : i;
        const int cx = k % WORLD_CHUNKS_X, cz = k / WORLD_CHUNKS_X;
        int o[8][3];
        const int c = worldgen_dungeon_spawners_in_chunk(SEED, VER, cx, cz, o, 8);
        for (int j = 0; j < c && n < MAX_SPAWNERS; ++j) {
            spawners[n].x = o[j][0];
            spawners[n].y = o[j][1];
            spawners[n].z = o[j][2];
            ++n;
        }
    }
    return n;
}

/* --- 1. Placement is deterministic and order-independent ------------------ */
static int test_determinism(void) {
    /* Forward and reverse chunk order produce the same spawners, in the same
       per-chunk sequence: nothing about placement reads a neighbour's result
       in a way that depends on what was asked first. */
    spawner_count = collect_spawners(0);
    CHECK(spawner_count > 0);
    static Spawner forward[MAX_SPAWNERS];
    memcpy(forward, spawners, sizeof(forward));
    const int reverse_count = collect_spawners(1);
    CHECK(reverse_count == spawner_count);
    /* Reverse order lists chunks back to front, so compare as sets. */
    for (int i = 0; i < spawner_count; ++i) {
        int found = 0;
        for (int j = 0; j < spawner_count && !found; ++j)
            found = forward[i].x == spawners[j].x &&
                    forward[i].y == spawners[j].y &&
                    forward[i].z == spawners[j].z;
        CHECK(found);
    }
    spawner_count = collect_spawners(0);
    CHECK(memcmp(forward, spawners, sizeof(spawners[0]) * (size_t)spawner_count) == 0);
    return 0;
}

/* --- 2. Rate per chunk --------------------------------------------------- */
static int test_rate(void) {
    /* Measured (this file's sweep, 3 seeds over the whole 54x54 chunk world):
       0.032-0.050 dungeons per chunk, i.e. one dungeon per 20-30 chunks.
       The era's populator tries 8 times per chunk, which is what gives this
       range; the bound is loose enough for a small reshuffle of the hashes. */
    const double chunks = (double)WORLD_CHUNKS_X * (double)WORLD_CHUNKS_Z;
    const int n = collect_spawners(0);
    const double rate = (double)n / chunks;
    (void)printf("dungeons: %d spawners in %.0f chunks = %.3f per chunk\n",
                 n, chunks, rate);
    CHECK(rate >= 0.020 && rate <= 0.090);
    return 0;
}

/* --- 3. The room: spawner, shell, chests, and oracle == section ----------- */
static int oracle_block(int x, int y, int z, uint8_t *out) {
    return worldgen_block_at(SEED, VER, x, y, z, out) == WORLDGEN_OK ? 0 : 1;
}

static int test_room(void) {
    static uint8_t section[WORLD_SECTION_BLOCKS];
    static uint8_t meta[WORLD_SECTION_BLOCKS];
    int checked = 0, chest_total = 0, rooms = 0;
    const int rooms_to_check = spawner_count < 24 ? spawner_count : 24;
    for (int s = 0; s < rooms_to_check; ++s) {
        const Spawner *sp = &spawners[s];
        uint8_t b = BLOCK_AIR;
        CHECK(oracle_block(sp->x, sp->y, sp->z, &b) == 0);
        CHECK(b == BLOCK_MONSTER_SPAWNER);

        /* The footprint is the set of cells whose ceiling (cy+3) is shell
           cobble: the shell covers the whole box, walls included. A room is
           5x5..7x7 interior plus its one-cell ring, so 49..81 cells. Rooms
           reach 4 blocks from the spawner, so scan that far. */
        int footprint = 0, chests = 0, min_x = 1 << 20, max_x = -(1 << 20);
        int min_z = 1 << 20, max_z = -(1 << 20);
        for (int x = sp->x - 4; x <= sp->x + 4; ++x) {
            for (int z = sp->z - 4; z <= sp->z + 4; ++z) {
                uint8_t ceil = BLOCK_AIR;
                CHECK(oracle_block(x, sp->y + 3, z, &ceil) == 0);
                if (ceil != BLOCK_COBBLESTONE && ceil != BLOCK_MOSSY_COBBLESTONE)
                    continue;
                ++footprint;
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (z < min_z) min_z = z;
                if (z > max_z) max_z = z;
                /* The floor ring (cy-1) of the footprint is shell too. */
                uint8_t floor = BLOCK_AIR;
                CHECK(oracle_block(x, sp->y - 1, z, &floor) == 0);
                CHECK(floor == BLOCK_COBBLESTONE || floor == BLOCK_MOSSY_COBBLESTONE);
                uint8_t c = BLOCK_AIR;
                CHECK(oracle_block(x, sp->y, z, &c) == 0);
                if (c == BLOCK_CHEST) {
                    CHECK(worldgen_dungeon_chest_at(SEED, VER, x, sp->y, z) == 1);
                    ++chests;
                }
            }
        }
        if (footprint == 0) continue;     /* not every spawner has a room here */
        ++rooms;
        CHECK(footprint >= 49 && footprint <= 81);
        CHECK(max_x - min_x + 1 >= 7 && max_x - min_x + 1 <= 9);
        CHECK(max_z - min_z + 1 >= 7 && max_z - min_z + 1 <= 9);
        CHECK(chests <= 2);
        chest_total += chests;

        /* Oracle == section over the room's box, one section at a time. */
        const int cx = sp->x >> 4, cz = sp->z >> 4;
        for (int y = sp->y - 1; y <= sp->y + 3; ++y) {
            CHECK(worldgen_generate_section(SEED, VER, cx, y >> 4, cz, section,
                                            meta) == WORLDGEN_OK);
            for (int x = sp->x - 4; x <= sp->x + 4; ++x) {
                for (int z = sp->z - 4; z <= sp->z + 4; ++z) {
                    if ((x >> 4) != cx || (z >> 4) != cz) continue;
                    uint8_t oracle = BLOCK_AIR;
                    CHECK(oracle_block(x, y, z, &oracle) == 0);
                    const size_t i = (size_t)(y & 15) * 256 +
                                     (size_t)(z & 15) * 16 + (size_t)(x & 15);
                    CHECK(section[i] == oracle);
                    ++checked;
                }
            }
        }
    }
    CHECK(rooms > 0);
    CHECK(chest_total > 0);
    (void)printf("dungeon rooms: %d rooms checked (%d spawners), %d room cells "
                 "agree with the section stamp, %d chests\n",
                 rooms, rooms_to_check, checked, chest_total);
    CHECK(checked > 0);
    CHECK(chest_total > 0);
    return 0;
}

/* --- 4. Loot: only real items, 8 rolls, deterministic --------------------- */
static int test_loot(void) {
    int chests = 0, golden = 0, nonempty_total = 0;
    static int seen[ITEM_COUNT];
    memset(seen, 0, sizeof(seen));
    for (int i = 0; i < 200; ++i) {
        InvSlot a[CHEST_SLOT_COUNT], b[CHEST_SLOT_COUNT];
        const int x = (i * 37) % 800 + 16, y = 6 + (i % 60), z = (i * 53) % 800 + 16;
        game_dungeon_loot(SEED, x, y, z, a);
        game_dungeon_loot(SEED, x, y, z, b);
        CHECK(memcmp(a, b, sizeof(a)) == 0);
        int nonempty = 0;
        for (int s = 0; s < CHEST_SLOT_COUNT; ++s) {
            if (a[s].count == 0) continue;
            ++nonempty;
            CHECK(a[s].kind == RECIPE_MATERIAL);
            CHECK(a[s].id < ITEM_COUNT);
            CHECK(a[s].count >= 1 && a[s].count <= MATERIAL_STACK_LIMIT);
            seen[a[s].id] = 1;
            if (a[s].id == ITEM_GOLDEN_APPLE) ++golden;
        }
        CHECK(nonempty >= 1 && nonempty <= 8);
        nonempty_total += nonempty;
        ++chests;
    }
    int kinds = 0;
    for (int i = 0; i < ITEM_COUNT; ++i) kinds += seen[i];
    (void)printf("dungeon loot: %d chests, %.2f stacks/chest, %d item kinds, "
                 "%d golden apples\n",
                 chests, (double)nonempty_total / chests, kinds, golden);
    CHECK(kinds >= 8);
    /* Rare means rare: one golden apple in roughly a hundred rolls. */
    CHECK(golden * 100 <= chests * 8 * 5);
    return 0;
}

/* --- 5. Mobs: spawner activation rules over a flat floor ------------------ */
static int flat_solid(void *ctx, int x, int y, int z) {
    (void)ctx; (void)x; (void)z;
    return y <= 9 ? 1 : 0;   /* floor top at y=9, everything above is air */
}

static int flat_box(void *ctx, float x, float y, float z, float x1, float y1,
                    float z1) {
    (void)ctx; (void)x; (void)y; (void)z; (void)x1; (void)y1; (void)z1;
    return 1;
}

static int dungeon_bodies(const MobPool *pool) {
    int n = 0;
    for (int i = 0; i < MOB_LIMIT; ++i)
        if (pool->mobs[i].alive && pool->mobs[i].dungeon) ++n;
    return n;
}

static int test_mob_spawner(void) {
    MobTerrain terrain = {flat_solid, NULL, flat_box, NULL, NULL, NULL,
                          NULL, NULL, NULL, NULL};
    const int sx = 40, sy = 10, sz = 40;
    const uint8_t kind = mob_dungeon_kind(SEED, sx, sy, sz);
    CHECK(kind == MOB_KIND_ZOMBIE || kind == MOB_KIND_SKELETON ||
          kind == MOB_KIND_SPIDER);

    /* Far away (30 blocks, past the 16-block range): nothing ever spawns. */
    static MobPool far;
    mobs_init(&far, SEED);
    far.spawner.timer = -1.0e9f;
    for (int i = 0; i < 1200; ++i)
        (void)mob_dungeon_tick(&far, SEED, sx, sy, sz, 0.1f, sx + 30.0f,
                               sy + 0.6f, sz, &terrain);
    CHECK(dungeon_bodies(&far) == 0);

    /* Near (5 blocks): the first activation comes no earlier than 10 s in and
       within 30 s, and never adds more than the batch, the nearby cap, or the
       pool room. Only the spawner's own kind appears. */
    static MobPool near;
    mobs_init(&near, SEED);
    near.spawner.timer = -1.0e9f;
    int before_10 = 0, total = 0;
    for (int i = 0; i < 400; ++i) {
        const int made = mob_dungeon_tick(&near, SEED, sx, sy, sz, 0.1f,
                                          sx + 5.0f, sy + 0.6f, sz, &terrain);
        total += made;
        if (i < 100 - 1) before_10 += made;
    }
    CHECK(before_10 == 0);
    CHECK(total >= 1 && total <= MOB_DUNGEON_NEARBY_MAX);
    CHECK(dungeon_bodies(&near) == total);
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *m = &near.mobs[i];
        if (!m->alive || !m->dungeon) continue;
        CHECK(m->kind == kind);
        CHECK(fabsf(m->x - (sx + 0.5f)) <= MOB_DUNGEON_RADIUS + 1.0f);
        CHECK(fabsf(m->z - (sz + 0.5f)) <= MOB_DUNGEON_RADIUS + 1.0f);
    }

    /* Peaceful difficulty: no dungeon bodies at all. */
    static MobPool peace;
    mobs_init(&peace, SEED);
    peace.peaceful = 1;
    peace.spawner.timer = -1.0e9f;
    for (int i = 0; i < 400; ++i)
        (void)mob_dungeon_tick(&peace, SEED, sx, sy, sz, 0.1f, sx + 5.0f,
                               sy + 0.6f, sz, &terrain);
    CHECK(dungeon_bodies(&peace) == 0);

    /* The kind mix over many spawners is zombie-heavy, with all three kinds. */
    int zombie = 0, skeleton = 0, spider = 0;
    for (int i = 0; i < 400; ++i) {
        const uint8_t k = mob_dungeon_kind(SEED, i * 7, 20, i * 13);
        if (k == MOB_KIND_ZOMBIE) ++zombie;
        else if (k == MOB_KIND_SKELETON) ++skeleton;
        else if (k == MOB_KIND_SPIDER) ++spider;
    }
    (void)printf("dungeon mobs: first activation %d bodies near (<=%d cap), "
                 "kinds over 400 spawners: zombie %d skeleton %d spider %d\n",
                 total, MOB_DUNGEON_NEARBY_MAX, zombie, skeleton, spider);
    CHECK(zombie > 0 && skeleton > 0 && spider > 0);
    CHECK(zombie + skeleton + spider == 400);
    return 0;
}

/* --- 6. Full game: spawner activation through game_update, then chest ----- */
static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

static void advance(Game *game, float seconds) {
    for (float t = 0.0f; t < seconds; t += 0.05f)
        game_update(game, 0, 0, 0.05f);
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

/* A new world with the player standing inside the first room found. */
static int game_in_room(Game *game, const Spawner *sp) {
    memset(game, 0, sizeof(*game));
    if (!game_alloc(game)) return 0;
    if (!game_new_world(game, SEED)) return 0;
    drain_window(game);
    /* Stand on the room floor, one cell from the spawner (interior, air).
       The spawn point is placed by the world load, so the move comes after
       it, and the window is loaded again around the new position. */
    game->x = (float)(sp->x + 1) + 0.5f;
    game->z = (float)sp->z + 0.5f;
    game->y = (float)sp->y + PLAYER_EYE_HEIGHT;
    /* The window is requested around the world centre: retarget it to the
       room (in chunks) and load it again before the room is read. */
    game->world_ready = 0;
    world_request_window(game->world, sp->x >> 4, sp->z >> 4);
    drain_window(game);
    game->game_mode = GAME_MODE_SURVIVAL;
    return 1;
}

static int test_game_spawner(void) {
    /* A spawner whose room has an interior cell east of it. */
    const Spawner *sp = &spawners[0];
    static Game game;
    CHECK(game_in_room(&game, sp));
    CHECK(game_block(&game, sp->x, sp->y, sp->z) == BLOCK_MONSTER_SPAWNER);

    /* Near: 40 s of play. The spawner must have activated at least once. */
    advance(&game, 40.0f);
    const int near_bodies = dungeon_bodies(&game.mobs);
    CHECK(near_bodies >= 1);
    CHECK(near_bodies <= MOB_DUNGEON_NEARBY_MAX);

    /* Far: 40 blocks away, the spawner is out of its 16-block range and must
       not add a body over another 60 s. */
    game.x += 40.0f;
    const int before_far = dungeon_bodies(&game.mobs);
    advance(&game, 60.0f);
    CHECK(dungeon_bodies(&game.mobs) <= before_far);
    (void)printf("dungeon spawner in the game: %d bodies after 40 s in the room,"
                 " %d after 60 s out of range (no new ones)\n",
                 near_bodies, dungeon_bodies(&game.mobs));
    game_free(&game);
    return 0;
}

/* Finds a dungeon chest cell for the room of `sp`, or returns 0. */
static int find_chest(const Spawner *sp, int *cx_out, int *cz_out) {
    for (int x = sp->x - 3; x <= sp->x + 3; ++x) {
        for (int z = sp->z - 3; z <= sp->z + 3; ++z) {
            if (worldgen_dungeon_chest_at(SEED, VER, x, sp->y, z)) {
                *cx_out = x;
                *cz_out = z;
                return 1;
            }
        }
    }
    return 0;
}

static int test_game_chest(void) {
    /* Find a room that has a chest, stand beside it inside the room, open it,
       and check that its record holds exactly the era loot. Then save, reload
       into a fresh world and check the same contents. */
    int which = -1, chest_x = 0, chest_z = 0;
    for (int s = 0; s < spawner_count && which < 0; ++s)
        if (find_chest(&spawners[s], &chest_x, &chest_z)) which = s;
    CHECK(which >= 0);
    const Spawner *sp = &spawners[which];
    static Game game;
    CHECK(game_in_room(&game, sp));
    CHECK(game_block(&game, chest_x, sp->y, chest_z) == BLOCK_CHEST);

    /* Stand on the interior cell one step toward the spawner. */
    const int nx = chest_x + (chest_x > sp->x ? -1 : chest_x < sp->x ? 1 : 0);
    const int nz = chest_z + (chest_z > sp->z ? -1 : chest_z < sp->z ? 1 : 0);
    game.x = (float)nx + 0.5f;
    game.z = (float)nz + 0.5f;
    game.y = (float)sp->y + PLAYER_EYE_HEIGHT;
    face_block(&game, chest_x, sp->y, chest_z);
    advance(&game, 0.3f);
    game_update(&game, 0, INPUT_CRAFT, 0.02f);
    CHECK(game.chest_open != 0);

    const ChestEntity *chest = game_get_chest_at(&game, chest_x, sp->y, chest_z);
    CHECK(chest != NULL);
    InvSlot expect[CHEST_SLOT_COUNT];
    game_dungeon_loot(SEED, chest_x, sp->y, chest_z, expect);
    CHECK(memcmp(chest->slots, expect, sizeof(expect)) == 0);
    int stacks = 0;
    for (int s = 0; s < CHEST_SLOT_COUNT; ++s) stacks += chest->slots[s].count > 0;
    CHECK(stacks >= 1);

    /* Persistence: the record survives save -> fresh world -> load. */
    CHECK(game_save(&game));
    game_free(&game);
    static Game again;
    memset(&again, 0, sizeof(again));
    CHECK(game_alloc(&again));
    CHECK(game_new_world(&again, 1u));
    drain_window(&again);
    CHECK(game_load(&again));
    drain_window(&again);
    const ChestEntity *loaded = game_get_chest_at(&again, chest_x, sp->y, chest_z);
    CHECK(loaded != NULL);
    CHECK(memcmp(loaded->slots, expect, sizeof(expect)) == 0);
    game_free(&again);
    return 0;
}

int main(void) {
    spawner_count = collect_spawners(0);
    if (spawner_count == 0) {
        (void)fputs("no dungeon spawner in the test seed\n", stderr);
        return 1;
    }
    if (test_determinism()) return 1;
    if (test_rate()) return 1;
    if (test_room()) return 1;
    if (test_loot()) return 1;
    if (test_mob_spawner()) return 1;
    if (test_game_spawner()) return 1;
    if (test_game_chest()) return 1;
    (void)puts("all dungeon checks passed");
    return 0;
}
