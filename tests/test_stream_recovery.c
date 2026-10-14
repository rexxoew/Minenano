/* Stream failure recovery (P1, pos-correcao do chunk streaming).
 *
 * Fluxo de erro explicito do mundo:
 * - carregar devagar nao e falha (sem timeout como prova);
 * - falha de geracao e definitiva de imediato (mesmos inputs falham igual);
 * - falha de leitura/escrita tem WORLD_FAIL_ATTEMPTS tentativas limitadas
 *   (mesmos buffers, sem alocacao nova) e depois estaciona a coluna;
 * - coluna estacionada (failed) e pulada pelo picker: as sadias continuam,
 *   a janela completa com buracos (READY com failed>0), o jogador segura na
 *   borda sem dano e pode se afastar; o HUD distingue via LOAD FAILED;
 * - recuperacao: clear explicito (recomeca do parcial) ou despejo-e-retorno
 *   (slot reciclado recomeca limpo). Nada tenta sozinho para sempre.
 */
#include "game.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SEED 0x51ed2701u
#define DT (1.0f / 60.0f)

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* --- fault-injecting storage fixture ---------------------------------- */

typedef struct {
    int fail_reads_left;   /* transient: N faults, then missing->generate */
    int fail_read_always;  /* persistent read fault */
    int fail_write_always; /* persistent write fault */
    int target_cx, target_cz; /* faulty column (-1 = every column) */
    int error_events;      /* WORLD_STEP_ERROR returns observed by driver */
} FaultStore;

static int fault_match(const FaultStore *f, int chunk_x, int chunk_z) {
    if (f->target_cx < 0) return 1;
    return chunk_x == f->target_cx && chunk_z == f->target_cz;
}

static int fault_read(void *ctx, int rx, int rz, int lx, int lz, int sy,
                      uint8_t *blocks, uint8_t *meta) {
    FaultStore *f = (FaultStore *)ctx;
    (void)rx;
    (void)rz;
    (void)sy;
    (void)blocks;
    (void)meta;
    if (!fault_match(f, (rx << 4) + lx, (rz << 4) + lz)) return 2;
    if (f->fail_read_always) return 1;
    if (f->fail_reads_left > 0) {
        --f->fail_reads_left;
        return 1;
    }
    return 2; /* missing: caller generates from seed */
}

static int fault_write(void *ctx, int rx, int rz, int lx, int lz, int sy,
                       const uint8_t *blocks, const uint8_t *meta) {
    const FaultStore *f = (const FaultStore *)ctx;
    (void)sy;
    (void)blocks;
    (void)meta;
    if (f->fail_write_always &&
        fault_match(f, (rx << 4) + lx, (rz << 4) + lz))
        return 1;
    return 0;
}

static int ok_generator(void *ctx, uint32_t seed, uint32_t ver, int cx,
                        int sy, int cz, uint8_t *b, uint8_t *m) {
    (void)ctx;
    return worldgen_generate_section_callback(NULL, seed, ver, cx, sy, cz,
                                              b, m);
}

static int dead_generator(void *ctx, uint32_t seed, uint32_t ver, int cx,
                          int sy, int cz, uint8_t *b, uint8_t *m) {
    (void)ctx;
    (void)seed;
    (void)ver;
    (void)cx;
    (void)sy;
    (void)cz;
    (void)b;
    (void)m;
    return 9;
}

static World *make_world(FaultStore *store, int use_dead_gen) {
    WorldConfig config;
    memset(&config, 0, sizeof(config));
    config.save_root = "unused";
    config.seed = SEED;
    config.generator_version = MINENANO_WORLDGEN_VERSION;
    config.generate_section =
        use_dead_gen ? dead_generator : ok_generator;
    config.generate_context = NULL;
    config.biome_at = worldgen_biome_at;
    World *world = NULL;
    if (!world_create(&config, &world)) return NULL;
    world_attach_storage(world, fault_read, fault_write, store);
    return world;
}

/* Drain that counts definitive-failure events and always terminates: ERROR
   is an event (a column just parked), not a halt, so the drain continues
   past it and stops only on READY/IDLE (or the wedge cap). */
static WorldStepResult drain_count(World *world, FaultStore *store,
                                   int *steps_out) {
    int steps = 0;
    for (;;) {
        const WorldStepResult r = world_stream_step(world);
        if (r == WORLD_STEP_ERROR) {
            if (store) ++store->error_events;
            continue;
        }
        if (r != WORLD_STEP_PENDING) {
            if (steps_out) *steps_out = steps;
            return r;
        }
        if (++steps > 100000) {
            if (steps_out) *steps_out = steps;
            return WORLD_STEP_PENDING; /* wedged: caller fails loudly */
        }
    }
}

/* 1. Transient read fault heals inside the bounded retries: no ERROR event,
      no parked column, no cause latched. */
static int test_transient_read_heals(void) {
    FaultStore store;
    memset(&store, 0, sizeof(store));
    store.fail_reads_left = 2;
    store.target_cx = 27;
    store.target_cz = 27;
    World *world = make_world(&store, 0);
    CHECK(world != NULL);
    world_request_window(world, 27, 27);
    int steps = 0;
    CHECK(drain_count(world, &store, &steps) == WORLD_STEP_READY);
    CHECK(store.error_events == 0);
    CHECK(world_failed_count(world) == 0);
    CHECK(world_stream_error(world) == WORLD_STREAM_OK);
    CHECK(world_chunk_is_ready(world, 27, 27));
    CHECK(world_ready_count(world) == WORLD_CACHE_COLUMNS);
    world_destroy(world);
    return 0;
}

/* 2. Persistent single-column read fault: isolated, window completes with a
      hole, exactly one definitive ERROR event, cause latched. */
static int test_persistent_single_isolated(void) {
    FaultStore store;
    memset(&store, 0, sizeof(store));
    store.fail_read_always = 1;
    store.target_cx = 28;
    store.target_cz = 27;
    World *world = make_world(&store, 0);
    CHECK(world != NULL);
    world_request_window(world, 27, 27);
    int steps = 0;
    CHECK(drain_count(world, &store, &steps) == WORLD_STEP_READY);
    CHECK(store.error_events == 1);
    CHECK(world_failed_count(world) == 1);
    CHECK(world_stream_error(world) == WORLD_STREAM_STORAGE_READ_FAILED);
    CHECK(!world_chunk_is_ready(world, 28, 27));
    CHECK(world_chunk_is_ready(world, 27, 27));
    CHECK(world_chunk_is_ready(world, 29, 27));
    {
        uint8_t v = 0;
        CHECK(world_get_block(world, 28 * 16, 17, 27 * 16, &v) ==
              WORLD_ACCESS_UNLOADED);
    }
    CHECK(world_window_progress(world) == WORLD_STEP_READY);
    world_destroy(world);
    return 0;
}

/* 3. Dead generator: definitive at once per column, cause GENERATE, the
      drain still terminates (no wedge). */
static int test_dead_generator_parks(void) {
    FaultStore store;
    memset(&store, 0, sizeof(store));
    World *world = make_world(&store, 1);
    CHECK(world != NULL);
    world_request_window(world, 27, 27);
    int steps = 0;
    CHECK(drain_count(world, &store, &steps) == WORLD_STEP_READY);
    CHECK(world_failed_count(world) == WORLD_CACHE_COLUMNS);
    CHECK(world_stream_error(world) == WORLD_STREAM_GENERATE_FAILED);
    CHECK(store.error_events == WORLD_CACHE_COLUMNS);
    CHECK(world_window_progress(world) == WORLD_STEP_READY);
    world_destroy(world);
    return 0;
}

/* 4. Persistent write fault: parked with the dirty flag kept (RAM edits are
      never discarded), then clear_error retries into a clean flush. */
static int test_write_fail_then_clear(void) {
    FaultStore store;
    memset(&store, 0, sizeof(store));
    store.fail_write_always = 1;
    store.target_cx = 27;
    store.target_cz = 27;
    World *world = make_world(&store, 0);
    CHECK(world != NULL);
    world_request_window(world, 27, 27);
    CHECK(drain_count(world, &store, NULL) == WORLD_STEP_READY);
    CHECK(world_failed_count(world) == 0);
    CHECK(world_set_block(world, 27 * 16 + 2, 17, 27 * 16 + 2, 3) ==
          WORLD_ACCESS_OK);
    CHECK(world_set_meta(world, 27 * 16 + 2, 17, 27 * 16 + 2, 6) ==
          WORLD_ACCESS_OK);
    store.error_events = 0;
    CHECK(drain_count(world, &store, NULL) == WORLD_STEP_READY);
    CHECK(store.error_events == 1);
    CHECK(world_failed_count(world) == 1);
    CHECK(world_stream_error(world) == WORLD_STREAM_STORAGE_WRITE_FAILED);
    CHECK(world_dirty_count(world) == 1); /* kept, not dropped */
    /* Recovery: the fault heals, clear re-parks to LOADING, flush lands. */
    store.fail_write_always = 0;
    CHECK(world_clear_error(world) != WORLD_STREAM_OK);
    CHECK(world_failed_count(world) == 0);
    CHECK(drain_count(world, &store, NULL) == WORLD_STEP_READY);
    CHECK(world_dirty_count(world) == 0);
    CHECK(world_failed_count(world) == 0);
    {
        uint8_t v = 0, m = 0;
        CHECK(world_get_block(world, 27 * 16 + 2, 17, 27 * 16 + 2, &v) ==
              WORLD_ACCESS_OK && v == 3);
        CHECK(world_get_meta(world, 27 * 16 + 2, 17, 27 * 16 + 2, &m) ==
              WORLD_ACCESS_OK && m == 6);
    }
    world_destroy(world);
    return 0;
}

/* 5. Evict-and-return is the walk-away recovery: a recycled slot restarts
      clean and the cause latch retires with the last parked column. */
static int test_evict_return_recovers(void) {
    FaultStore store;
    memset(&store, 0, sizeof(store));
    store.fail_read_always = 1;
    store.target_cx = 28;
    store.target_cz = 27;
    World *world = make_world(&store, 0);
    CHECK(world != NULL);
    world_request_window(world, 27, 27);
    CHECK(drain_count(world, &store, NULL) == WORLD_STEP_READY);
    CHECK(world_failed_count(world) == 1);
    store.fail_read_always = 0; /* storage healed (media fixed/replaced) */
    world_request_window(world, 40, 40);
    CHECK(drain_count(world, &store, NULL) == WORLD_STEP_READY);
    CHECK(world_failed_count(world) == 0);
    world_request_window(world, 27, 27);
    CHECK(drain_count(world, &store, NULL) == WORLD_STEP_READY);
    CHECK(world_failed_count(world) == 0);
    CHECK(world_stream_error(world) == WORLD_STREAM_OK);
    CHECK(world_chunk_is_ready(world, 28, 27));
    world_destroy(world);
    return 0;
}

/* --- game-level: corrupt region record end to end ---------------------- */

static void game_drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        /* ERROR is a parking event, not a halt: keep draining to READY. */
        if (game_load_progress(game) == WORLD_STEP_READY) break;
    }
}

static int region_path(char *out, size_t cap, int rx, int rz) {
    const char *root = getenv("MINENANO_SAVE_DIR");
    if (!root || !root[0]) {
        const char *home = getenv("HOME");
        if (!home || !home[0]) return 0;
        if (snprintf(out, cap, "%s/r.%d.%d.mnr", home, rx, rz) < 0)
            return 0;
        return 1;
    }
    if (snprintf(out, cap, "%s/r.%d.%d.mnr", root, rx, rz) < 0) return 0;
    return 1;
}

/* Corrupt a region file deterministically: flip one byte every 64 bytes
   across the record payload area (past the 24-byte header and the 16 KiB
   index, whose slots self-check into absent-on-damage and must stay intact
   so the records are found and then fail validation). Every record is
   kilobytes of CRC-covered prefix/directory/payload with no padding, so a
   64-byte stride lands several flips inside each record: section CRCs,
   directory CRCs or magic checks then report corrupt on read (never air,
   never silent regeneration — a prefix flip fails directory validation
   before the seed/key check could report missing). */
static int corrupt_region_file(int rx, int rz) {
    char path[512];
    if (!region_path(path, sizeof(path), rx, rz)) return 0;
    FILE *f = fopen(path, "r+b");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    const long size = ftell(f);
    /* On-disk layout, see region_store.c: header 24 B + index 256*2*32 B. */
    const long payload = 24L + 256L * 2L * 32L;
    if (size <= payload + 128) {
        fclose(f);
        return 0;
    }
    int flips = 0;
    for (long off = payload; off < size; off += 64) {
        if (fseek(f, off, SEEK_SET) != 0) {
            fclose(f);
            return 0;
        }
        const int byte = fgetc(f);
        if (byte == EOF) {
            fclose(f);
            return 0;
        }
        if (fseek(f, off, SEEK_SET) != 0) {
            fclose(f);
            return 0;
        }
        if (fputc(byte ^ 0xFF, f) == EOF) {
            fclose(f);
            return 0;
        }
        ++flips;
    }
    fclose(f);
    return flips > 0;
}

/* 6. Corrupt storage at game level, straddling a region boundary so only
      the west columns park: hold without damage, sidestep away works, the
      toast distinguishes failure, and delete+clear+drain resumes. */
static int test_game_corrupt_region(void) {
    Game game;
    memset(&game, 0, sizeof(game));
    CHECK(game_alloc(&game));
    CHECK(game_new_world(&game, SEED));
    game_drain(&game);
    CHECK(game.world_ready);
    game.game_mode = GAME_MODE_SURVIVAL;
    mobs_init(&game.mobs, 0);

    /* Window 14..18 (regions 0 and 1). Flat stone deck at y=110. */
    world_request_window(game.world, 16, 27);
    game_drain(&game);
    for (int x = 14 * 16; x <= 18 * 16 + 15; ++x)
        for (int z = 27 * 16; z <= 27 * 16 + 15; ++z) {
            if (game_set_block(&game, x, 110, z, BLOCK_STONE) !=
                WORLD_ACCESS_OK) {
                /* Outside the finite map edges: not part of the deck. */
            }
            (void)game_set_block(&game, x, 111, z, BLOCK_AIR);
            (void)game_set_block(&game, x, 112, z, BLOCK_AIR);
        }
    game_drain(&game);
    CHECK(world_dirty_count(game.world) == 0); /* r.0.1.mnr now on disk */
    CHECK(corrupt_region_file(0, 1));

    /* Evict everything, then come back: cols 14..15 read corrupt (parked),
       16..18 miss->generate (ready). */
    world_request_window(game.world, 40, 40);
    game_drain(&game);
    world_request_window(game.world, 16, 27);
    game_drain(&game);
    CHECK(world_failed_count(game.world) == 2);
    CHECK(world_stream_error(game.world) ==
          WORLD_STREAM_STORAGE_READ_FAILED);
    CHECK(!world_chunk_is_ready(game.world, 14, 27));
    CHECK(!world_chunk_is_ready(game.world, 15, 27));
    CHECK(world_chunk_is_ready(game.world, 16, 27));
    CHECK(world_chunk_is_ready(game.world, 17, 27));
    /* The completion latched LOAD FAILED, distinctly from LOADING. */
    CHECK(game.status_message == STATUS_LOAD_FAILED);

    /* Stand in 16 facing the parked west: hold, no damage. */
    game.x = 16.0f * 16.0f + 0.5f;
    game.z = 27.0f * 16.0f + 8.5f;
    game.y = 111.0f + PLAYER_EYE_HEIGHT;
    game.yaw = (float)(-M_PI / 2.0);
    game.pitch = 0.0f;
    game.grounded = 1;
    game.vertical_velocity = 0.0f;
    game.fall_start_y = 0.0f;
    game.health = MAX_PLAYER_HEALTH;
    for (int f = 0; f < 120; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if ((((int)floorf(game.x)) >> 4) == 15) {
            (void)fputs("game-corrupt: entered parked column\n", stderr);
            game_free(&game);
            return 1;
        }
        if (game.health != MAX_PLAYER_HEALTH || !game.grounded) {
            (void)fputs("game-corrupt: damage or fall while held\n", stderr);
            game_free(&game);
            return 1;
        }
    }
    /* Sidestep east (ready ground) works: the party is not trapped. */
    game.yaw = (float)(M_PI / 2.0);
    const float x0 = game.x;
    for (int f = 0; f < 120; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
    }
    if (!(game.x > x0 + 1.0f)) {
        (void)fputs("game-corrupt: cannot walk away east\n", stderr);
        game_free(&game);
        return 1;
    }
    CHECK(game.health == MAX_PLAYER_HEALTH);

    /* Recovery: remove the corrupt file (media fixed), clear, drain —
       the parked columns regenerate and walking west resumes. */
    {
        char path[512];
        CHECK(region_path(path, sizeof(path), 0, 1));
        (void)remove(path);
    }
    (void)world_clear_error(game.world);
    game_drain(&game);
    CHECK(world_failed_count(game.world) == 0);
    CHECK(world_chunk_is_ready(game.world, 15, 27));
    game.yaw = (float)(-M_PI / 2.0);
    for (int f = 0; f < 400; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if ((((int)floorf(game.x)) >> 4) == 15) break;
    }
    CHECK((((int)floorf(game.x)) >> 4) == 15);
    CHECK(game.grounded);
    CHECK(game.health == MAX_PLAYER_HEALTH);
    game_free(&game);
    return 0;
}

int main(void) {
    int fails = 0;
    fails += test_transient_read_heals();
    fails += test_persistent_single_isolated();
    fails += test_dead_generator_parks();
    fails += test_write_fail_then_clear();
    fails += test_evict_return_recovers();
    fails += test_game_corrupt_region();
    if (fails) {
        (void)fprintf(stderr, "%d stream-recovery check(s) failed\n", fails);
        return 1;
    }
    (void)puts("all stream-recovery checks passed");
    return 0;
}
