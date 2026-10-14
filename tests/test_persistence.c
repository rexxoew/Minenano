#include "game.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define MKDIR(path) _mkdir(path)
#define SETENV(name, value) _putenv_s(name, value)
#define PATH_JOIN(out, size, base, name) snprintf(out, size, "%s\\%s", base, name)
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define MKDIR(path) mkdir(path, 0755)
#define SETENV(name, value) setenv(name, value, 1)
#define PATH_JOIN(out, size, base, name) snprintf(out, size, "%s/%s", base, name)
#endif

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* The scenario this test must prove (and the unit-level region-store test
   does not): the real game save path — game_save -> flush_dirty_columns ->
   storage_write -> region files on disk, then game_close_storage, a fresh
   game_alloc and game_load, which reads the manifest and pulls every section
   back through storage_read. Regenerating a chunk from the seed would fail
   the byte comparison; surviving only in RAM would fail the close/reopen. */

#define TEST_SEED 0xC0FFEE01u
#define PATH_LIMIT 320

static uint32_t hash_byte(uint32_t hash, uint8_t byte) {
    hash ^= byte;
    hash *= 16777619u;
    return hash;
}

/* FNV-1a over the full block+meta volume of one resident column. Any byte
   that cannot be read hashes as a sentinel so a silently missing column can
   never alias a real one. */
static uint32_t hash_column(const Game *game, int chunk_x, int chunk_z) {
    uint32_t hash = 2166136261u;
    for (int y = 0; y < WORLD_HEIGHT; ++y)
        for (int lz = 0; lz < 16; ++lz)
            for (int lx = 0; lx < 16; ++lx) {
                uint8_t block = 0, meta = 0;
                const int x = chunk_x * 16 + lx;
                const int z = chunk_z * 16 + lz;
                if (world_get_block(game->world, x, y, z, &block) !=
                    WORLD_ACCESS_OK)
                    block = 0xEEu;
                if (world_get_meta(game->world, x, y, z, &meta) !=
                    WORLD_ACCESS_OK)
                    meta = 0xEEu;
                hash = hash_byte(hash_byte(hash, block), meta);
            }
    return hash;
}

/* Same drain the frame loop uses after LOAD (main.c): pump real
   game_load_progress steps until gameplay may resume. */
static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i)
        if (game_load_progress(game) == WORLD_STEP_READY) return;
    (void)fprintf(stderr, "window never became ready\n");
}

static int file_exists(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}

typedef struct {
    int x, y, z;
    uint8_t id;
} Edit;

/* Round 1: spawn neighborhood (window 25..29, region 1.1), one explicit air
   write, and every column the later hash covers. */
static const Edit EDITS_1[] = {
    {27 * 16 + 3,  60, 27 * 16 + 3,  BLOCK_WOOD},
    {26 * 16,      30, 27 * 16,      BLOCK_STONE},
    {26 * 16 + 15, 90, 26 * 16 + 15, BLOCK_GLASS},
    {28 * 16,       1, 28 * 16,      BLOCK_SAND},
    {28 * 16 + 15, 120, 28 * 16 + 15, BLOCK_COBBLESTONE},
    {28 * 16 + 15, 121, 28 * 16 + 15, BLOCK_AIR},
    {26 * 16 + 1,  40, 28 * 16 + 1,  BLOCK_COAL_ORE},
};
#define EDITS_1_COUNT (int)(sizeof(EDITS_1) / sizeof(EDITS_1[0]))

/* Round 2: straddles the region 0/1 boundary (chunks 15 and 16). The same
   cell as EDITS_1[0] is re-edited later, after its column was evicted and
   reloaded from the region file. */
static const Edit EDITS_2[] = {
    {15 * 16 + 15, 50, 15 * 16 + 15, BLOCK_BRICKS},
    {16 * 16,      50, 16 * 16,      BLOCK_IRON_BLOCK},
};
#define EDITS_2_COUNT (int)(sizeof(EDITS_2) / sizeof(EDITS_2[0]))

/* Third update of one column, mid-session: write the same cell three times
   and expect only the final value on disk. */
#define MULTI_X (27 * 16 + 4)
#define MULTI_Y 61
#define MULTI_Z (27 * 16 + 4)

/* Spawn-neighbourhood columns: the window a fresh game_load drains to. The
   region-boundary columns are hashed separately, while that window holds. */
#define HASHED_COLUMNS 9
static void hash_spawn_window(const Game *game, uint32_t *out) {
    int index = 0;
    for (int cz = 26; cz <= 28; ++cz)
        for (int cx = 26; cx <= 28; ++cx)
            out[index++] = hash_column(game, cx, cz);
}

int main(void) {
    char root[PATH_LIMIT], path[PATH_LIMIT];
#ifdef _WIN32
    const char *base = getenv("TEMP");
    if (!base || !base[0]) base = ".";
    PATH_JOIN(root, sizeof(root), base, "minenano-persistence-test");
#else
    const char *base = getenv("TMPDIR");
    if (!base || !base[0]) base = "/tmp";
    PATH_JOIN(root, sizeof(root), base, "minenano-persistence-test");
#endif
    MKDIR(root);
    /* Every run starts from an empty save directory. */
    PATH_JOIN(path, sizeof(path), root, "world.dat");
    (void)remove(path);
    PATH_JOIN(path, sizeof(path), root, "world.dat.tmp");
    (void)remove(path);
    for (int rz = 0; rz < WORLD_REGIONS_Z; ++rz)
        for (int rx = 0; rx < WORLD_REGIONS_X; ++rx) {
            char name[32];
            (void)snprintf(name, sizeof(name), "r.%d.%d.mnr", rx, rz);
            PATH_JOIN(path, sizeof(path), root, name);
            (void)remove(path);
        }
    SETENV("MINENANO_SAVE_DIR", root);

    /* --- Session A: create, generate, edit, save ---------------------- */
    Game a;
    memset(&a, 0, sizeof(a));
    CHECK(game_alloc(&a));
    CHECK(game_new_world(&a, TEST_SEED));
    /* Creating a world requests it; the window streams through the frame
       loop's own function. Drain it the way the loop would, then the world
       is playable and the spawn has been chosen against real terrain. */
    CHECK(!a.world_ready);
    drain_window(&a);
    CHECK(a.world_ready == 1);
    CHECK(game_probe_save() == SAVE_PROBE_MISSING);

    for (int i = 0; i < EDITS_1_COUNT; ++i) {
        uint8_t value = 0;
        CHECK(world_get_block(a.world, EDITS_1[i].x, EDITS_1[i].y,
                              EDITS_1[i].z, &value) == WORLD_ACCESS_OK);
        CHECK(game_set_block(&a, EDITS_1[i].x, EDITS_1[i].y, EDITS_1[i].z,
                             EDITS_1[i].id) == WORLD_ACCESS_OK);
        value = 0;
        CHECK(world_get_block(a.world, EDITS_1[i].x, EDITS_1[i].y,
                              EDITS_1[i].z, &value) == WORLD_ACCESS_OK);
        CHECK(value == EDITS_1[i].id);
    }
    CHECK(game_set_meta(&a, EDITS_1[0].x, EDITS_1[0].y, EDITS_1[0].z, 7) ==
          WORLD_ACCESS_OK);

    /* Move the window to the region boundary and edit both sides. The first
       request only drains the round-1 edits to storage (the shift is deferred
       while anything is dirty, see test_world); the second performs it, so
       the spawn columns with their edits are evicted for real. */
    world_request_window(a.world, 16, 16);
    drain_window(&a);
    world_request_window(a.world, 16, 16);
    drain_window(&a);
    for (int i = 0; i < EDITS_2_COUNT; ++i) {
        CHECK(game_set_block(&a, EDITS_2[i].x, EDITS_2[i].y, EDITS_2[i].z,
                             EDITS_2[i].id) == WORLD_ACCESS_OK);
    }
    CHECK(game_set_meta(&a, EDITS_2[0].x, EDITS_2[0].y, EDITS_2[0].z, 3) ==
          WORLD_ACCESS_OK);

    /* The boundary columns are resident only while the window sits on the
       region edge: hash them here, where every byte in the hash is real. */
    const uint32_t edge15_a = hash_column(&a, 15, 15);
    const uint32_t edge16_a = hash_column(&a, 16, 16);

    /* Back to spawn: the edited column must come back from the region file
       with round-1 values, then take two more writes of the same cell. Same
       double request: EDITS_2 left columns dirty, so the first drain flushes
       and the second shifts the window. */
    world_request_window(a.world, 27, 27);
    drain_window(&a);
    world_request_window(a.world, 27, 27);
    drain_window(&a);
    {
        uint8_t value = 0;
        /* The round-1 edit survived its column's eviction through the real
           region file, not the RAM cache. */
        CHECK(world_get_block(a.world, EDITS_1[0].x, EDITS_1[0].y,
                              EDITS_1[0].z, &value) == WORLD_ACCESS_OK);
        CHECK(value == EDITS_1[0].id);
        /* Second edit of the same cell in a later streaming stage. */
        CHECK(game_set_block(&a, EDITS_1[0].x, EDITS_1[0].y, EDITS_1[0].z,
                             BLOCK_GOLD_BLOCK) == WORLD_ACCESS_OK);
        CHECK(game_set_block(&a, MULTI_X, MULTI_Y, MULTI_Z, BLOCK_WOOD) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_block(&a, MULTI_X, MULTI_Y, MULTI_Z, BLOCK_STONE) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_block(&a, MULTI_X, MULTI_Y, MULTI_Z, BLOCK_GLASS) ==
              WORLD_ACCESS_OK);
    }

    uint32_t hashes_a[HASHED_COLUMNS];
    hash_spawn_window(&a, hashes_a);

    const uint32_t seed_a = a.seed;
    const float x_a = a.x, y_a = a.y, z_a = a.z;
    const float yaw_a = a.yaw, pitch_a = a.pitch, day_a = a.day_phase;
    const uint8_t health_a = a.health, food_a = a.food;
    const uint8_t selected_a = a.selected_block, mode_a = a.game_mode;
    const uint32_t changed_a = a.changed_blocks;

    CHECK(game_save(&a) == 1);
    CHECK(game_save_progress(&a) == SAVE_COMPLETE);
    CHECK(a.saved_changed_blocks == changed_a);

    /* The bytes must be on disk under the real region names. */
    PATH_JOIN(path, sizeof(path), root, "r.0.0.mnr");
    CHECK(file_exists(path));
    PATH_JOIN(path, sizeof(path), root, "r.1.1.mnr");
    CHECK(file_exists(path));
    CHECK(game_probe_save() == SAVE_PROBE_VALID);

    game_close_storage();
    game_free(&a);   /* nothing of session A survives in memory */

    /* --- Session B: fresh process-equivalent, LOAD --------------------- */
    Game b;
    memset(&b, 0, sizeof(b));
    CHECK(game_alloc(&b));
    CHECK(game_load(&b) == 1);

    /* Manifest integrity first, before any pose recovery runs. */
    CHECK(b.seed == seed_a);
    CHECK(b.x == x_a && b.y == y_a && b.z == z_a);
    CHECK(b.yaw == yaw_a && b.pitch == pitch_a);
    CHECK(b.day_phase == day_a);
    CHECK(b.health == health_a && b.food == food_a);
    CHECK(b.selected_block == selected_a);
    CHECK(b.game_mode == mode_a);
    CHECK(b.changed_blocks == changed_a);
    CHECK(b.world_ready == 0);   /* physics stays frozen until streamed */

    drain_window(&b);
    CHECK(b.world_ready == 1);

    /* The LOD cache must be keyed to the LOADED seed and show the loaded
       world's terrain, not the previous (or zero) seed's horizon. The frame
       loop re-centres the LOD window from game_update and pumps the stream
       from game_load_progress; this mimics that pair. The probe reads every
       chunk including the pruned interior, so it runs with the prune held
       off and re-arms it afterwards: what is under test here is the seed
       keying, not the suppression. */
    {
        lod_set_prune_enabled(b.lod, 0);
        lod_request_window(b.lod, (int)b.x, (int)b.z);
        for (int i = 0; i < 4096 && lod_pending_chunks(b.lod) > 0; ++i)
            (void)game_load_progress(&b);
        CHECK(lod_ready_chunks(b.lod) == LOD1_CACHE_CHUNKS);
        CHECK(lod_pending_chunks(b.lod) == 0);
        int samples = 0, mismatches = 0;
        for (int bz = 416; bz <= 448; bz += 8)
            for (int by = 32; by <= 96; by += 32)
                for (int bx = 416; bx <= 448; bx += 8) {
                    const uint8_t got =
                        lod1_cell(b.lod, bx >> 1, by >> 1, bz >> 1);
                    const uint8_t want = lod1_derive_cell(
                        TEST_SEED, MINENANO_WORLDGEN_VERSION, bx, by, bz);
                    ++samples;
                    if (got != want) ++mismatches;
                }
        CHECK(mismatches == 0);
        (void)printf("lod re-key probe: %d cells vs oracle, %d mismatches\n",
                     samples, mismatches);
        /* Re-arm the shipping prune for the rest of the test. */
        lod_set_prune_enabled(b.lod, 1);
    }

    /* Byte-level content: every hashed spawn column must be identical. */
    uint32_t hashes_b[HASHED_COLUMNS];
    hash_spawn_window(&b, hashes_b);
    CHECK(memcmp(hashes_a, hashes_b, sizeof(hashes_a)) == 0);

    /* And the exact edits, metas included. */
    for (int i = 1; i < EDITS_1_COUNT; ++i) {   /* [0] is checked below */
        uint8_t value = 0;
        CHECK(world_get_block(b.world, EDITS_1[i].x, EDITS_1[i].y,
                              EDITS_1[i].z, &value) == WORLD_ACCESS_OK);
        CHECK(value == EDITS_1[i].id);
    }
    {
        uint8_t value = 0;
        CHECK(world_get_block(b.world, EDITS_1[0].x, EDITS_1[0].y,
                              EDITS_1[0].z, &value) == WORLD_ACCESS_OK);
        CHECK(value == BLOCK_GOLD_BLOCK);   /* the later re-edit won */
    }
    {
        uint8_t meta = 0, value = 0;
        CHECK(world_get_meta(b.world, EDITS_1[0].x, EDITS_1[0].y,
                             EDITS_1[0].z, &meta) == WORLD_ACCESS_OK);
        CHECK(meta == 7);
        CHECK(world_get_block(b.world, MULTI_X, MULTI_Y, MULTI_Z,
                              &value) == WORLD_ACCESS_OK);
        CHECK(value == BLOCK_GLASS);   /* last of three writes wins */
    }

    /* Region-boundary window: the EDITS_2 columns must match byte for byte
       as well, metas included. */
    world_request_window(b.world, 16, 16);
    drain_window(&b);
    world_request_window(b.world, 16, 16);
    drain_window(&b);
    CHECK(hash_column(&b, 15, 15) == edge15_a);
    CHECK(hash_column(&b, 16, 16) == edge16_a);
    for (int i = 0; i < EDITS_2_COUNT; ++i) {
        uint8_t value = 0;
        CHECK(world_get_block(b.world, EDITS_2[i].x, EDITS_2[i].y,
                              EDITS_2[i].z, &value) == WORLD_ACCESS_OK);
        CHECK(value == EDITS_2[i].id);
    }
    {
        uint8_t meta = 0;
        CHECK(world_get_meta(b.world, EDITS_2[0].x, EDITS_2[0].y,
                             EDITS_2[0].z, &meta) == WORLD_ACCESS_OK);
        CHECK(meta == 3);
    }

    /* --- Session B edits: a second real save cycle --------------------- */
    CHECK(game_set_block(&b, 16 * 16 + 5, 70, 16 * 16 + 9,
                         BLOCK_DIAMOND_BLOCK) == WORLD_ACCESS_OK);
    const uint32_t edge16_b = hash_column(&b, 16, 16);
    /* Full, fragmented pool: split stacks (dirt 99+1, sticks 64+6), partial
       singles, and every other slot a full stack — plus live hotbar
       bindings. Session C must read back the identical layout. */
    memset(b.slots, 0, sizeof(b.slots));
    (void)game_inv_add(&b, RECIPE_BLOCK, BLOCK_DIRT, 100);
    (void)game_inv_add(&b, RECIPE_BLOCK, BLOCK_STONE, 99);
    (void)game_inv_add(&b, RECIPE_BLOCK, BLOCK_PLANKS, 5);
    (void)game_inv_add(&b, RECIPE_MATERIAL, ITEM_STICK, 70);
    (void)game_inv_add(&b, RECIPE_MATERIAL, ITEM_COAL, 64);
    (void)game_inv_add(&b, RECIPE_BLOCK, BLOCK_TORCH, 1);
    int filler = 0;
    for (int id = 1; id < BLOCK_COUNT && filler < 28; ++id) {
        if (id == BLOCK_DIRT || id == BLOCK_STONE || id == BLOCK_PLANKS ||
            id == BLOCK_TORCH)
            continue;
        (void)game_inv_add(&b, RECIPE_BLOCK, (uint8_t)id, 99);
        ++filler;
    }
    CHECK(filler == 28);
    CHECK(inv_empty_slots(b.slots) == 0);
    game_hotbar_reset_default(&b);
    CHECK(game_hotbar_assign(&b, 8, BLOCK_TORCH) == 1);
    b.selected_block = BLOCK_TORCH;
    InvSlot snap_slots[INV_SLOT_LIMIT];
    uint8_t snap_hotbar[9];
    memcpy(snap_slots, b.slots, sizeof(snap_slots));
    memcpy(snap_hotbar, b.hotbar, sizeof(snap_hotbar));
    const uint8_t snap_focus = b.hotbar_index;
    CHECK(game_save(&b) == 1);
    CHECK(game_save_progress(&b) == SAVE_COMPLETE);
    game_close_storage();
    game_free(&b);

    /* --- Session C: the second save must also round-trip --------------- */
    Game c;
    memset(&c, 0, sizeof(c));
    CHECK(game_alloc(&c));
    CHECK(game_load(&c) == 1);
    CHECK(c.seed == seed_a);
    drain_window(&c);
    {
        uint32_t hashes_c[HASHED_COLUMNS];
        uint8_t value = 0;
        hash_spawn_window(&c, hashes_c);
        CHECK(memcmp(hashes_a, hashes_c, sizeof(hashes_a)) == 0);
        CHECK(world_get_block(c.world, MULTI_X, MULTI_Y, MULTI_Z,
                              &value) == WORLD_ACCESS_OK);
        CHECK(value == BLOCK_GLASS);
    }
    world_request_window(c.world, 16, 16);
    drain_window(&c);
    world_request_window(c.world, 16, 16);
    drain_window(&c);
    {
        uint8_t value = 0, meta = 0;
        CHECK(world_get_block(c.world, 16 * 16 + 5, 70, 16 * 16 + 9,
                              &value) == WORLD_ACCESS_OK);
        CHECK(value == BLOCK_DIAMOND_BLOCK);
        CHECK(world_get_block(c.world, EDITS_2[0].x, EDITS_2[0].y,
                              EDITS_2[0].z, &value) == WORLD_ACCESS_OK);
        CHECK(value == EDITS_2[0].id);
        CHECK(world_get_meta(c.world, EDITS_2[0].x, EDITS_2[0].y,
                             EDITS_2[0].z, &meta) == WORLD_ACCESS_OK);
        CHECK(meta == 3);
        CHECK(hash_column(&c, 15, 15) == edge15_a);
        CHECK(hash_column(&c, 16, 16) == edge16_b);
    }
    /* The full fragmented pool round-trips slot-for-slot, hotbar included. */
    CHECK(memcmp(c.slots, snap_slots, sizeof(snap_slots)) == 0);
    CHECK(memcmp(c.hotbar, snap_hotbar, sizeof(snap_hotbar)) == 0);
    CHECK(c.hotbar_index == snap_focus);
    CHECK(c.selected_block == BLOCK_TORCH);
    CHECK(game_inv_count(&c, RECIPE_BLOCK, BLOCK_DIRT) == 100);
    CHECK(game_inv_count(&c, RECIPE_MATERIAL, ITEM_STICK) == 70);
    CHECK(game_hotbar_block(&c, 8) == BLOCK_TORCH);

    /* --- Session D: drops with a dead slot below the high-water mark --- */
    /* item_count is a high-water mark: after a pickup or merge, dead slots
       can sit below live ones. The saver compacts the live entries first
       (order preserved); the loader still requires every entry below the
       count to be alive. A save taken in that state must load. */
    {
        int spawned = 0;
        for (int i = 0; i < 3; ++i) {
            if (game_spawn_item(&c, RECIPE_BLOCK, BLOCK_DIRT, 1,
                                c.x + (float)i, c.y, c.z))
                ++spawned;
        }
        CHECK(spawned == 3);
        /* Simulate a partial pickup: the middle slot dies while a higher
           slot stays live (dead below high-water). */
        int top = -1;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
            if (c.items[i].alive) top = i;
        CHECK(top >= 2);
        c.items[top - 1].alive = 0;
        c.items[top - 1].count = 0;
        CHECK(game_save(&c) == 1);
        CHECK(game_save_progress(&c) == SAVE_COMPLETE);
    }
    game_close_storage();
    game_free(&c);

    /* --- Session E: the compacted manifest loads with live drops intact - */
    {
        Game d;
        memset(&d, 0, sizeof(d));
        CHECK(game_alloc(&d));
        CHECK(game_load(&d) == 1);
        int live = 0;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
            if (!d.items[i].alive) continue;
            ++live;
            CHECK(d.items[i].kind == RECIPE_BLOCK);
            CHECK(d.items[i].id == BLOCK_DIRT);
            CHECK(d.items[i].count == 1);
        }
        CHECK(live == 2);
        game_close_storage();
        game_free(&d);
    }

    (void)printf(
        "persistence: seed 0x%08x, %d + %d edits, %d spawn + 2 boundary "
        "columns hashed byte-wise, 3 sessions, 2 saves, region r.0.0 + "
        "r.1.1 verified on disk, 0 divergences\n",
        TEST_SEED, EDITS_1_COUNT, EDITS_2_COUNT, HASHED_COLUMNS);
    return 0;
}
