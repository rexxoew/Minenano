/* LOD2 save/load contract (Fase 18): LOD2 is visual-only and never saved,
 * so after save -> close -> fresh alloc -> load the rebuilt LOD2 must equal
 * the pre-save representation. Uses the real game save path like
 * tests/test_persistence.c, with its own TEMP directory. */

#include "game.h"
#include "lod2.h"
#include "world.h"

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

#define TEST_SEED 0x51ed2701u
#define PATH_LIMIT 320

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i)
        if (game_load_progress(game) == WORLD_STEP_READY) return;
}

static void drain_lod2(Game *game) {
    if (!game->lod2) return;
    lod2_request_window(game->lod2, (int)game->x, (int)game->z);
    for (int i = 0; i < 100000; ++i)
        if (!lod2_stream_step(game->lod2)) break;
}

/* Full-content hash through public probes (what the renderer sees). */
static uint32_t content_hash(const Game *game) {
    uint32_t hash = 2166136261u;
    for (int cz = 0; cz < WORLD_DEPTH / LOD2_CELL; ++cz)
        for (int cx = 0; cx < WORLD_WIDTH / LOD2_CELL; ++cx)
            for (int cy = 0; cy < WORLD_HEIGHT / LOD2_CELL; ++cy) {
                const uint8_t v = lod2_cell(game->lod2, cx, cy, cz);
                hash ^= v;
                hash *= 16777619u;
            }
    return hash;
}

int main(void) {
    char root[PATH_LIMIT], path[PATH_LIMIT];
#ifdef _WIN32
    const char *base = getenv("TEMP");
    if (!base || !base[0]) base = ".";
    PATH_JOIN(root, sizeof(root), base, "minenano-lod2-save-test");
#else
    const char *base = getenv("TMPDIR");
    if (!base || !base[0]) base = "/tmp";
    PATH_JOIN(root, sizeof(root), base, "minenano-lod2-save-test");
#endif
    MKDIR(root);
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

    Game a;
    memset(&a, 0, sizeof(a));
    CHECK(game_alloc(&a));
    /* LOD2 is a prototype the renderer leaves off, so game_alloc no longer
       creates the cache: the program asks for it only when the renderer wants
       it. This test is about the cache, so it asks. The NULL check first is the
       regression guard for that policy — a cache created by default is a cache
       streamed for a renderer that never reads it. */
    CHECK(a.lod2 == NULL);
    CHECK(game_set_lod2_enabled(&a, 1));
    CHECK(game_new_world(&a, TEST_SEED));
    drain_window(&a);
    CHECK(a.world_ready == 1);
    CHECK(a.lod2 != NULL);
    drain_lod2(&a);
    CHECK(lod2_pending_chunks(a.lod2) == 0);
    const uint32_t before = content_hash(&a);
    CHECK(game_save(&a) == 1);
    CHECK(game_save_progress(&a) == SAVE_COMPLETE);
    game_close_storage();
    game_free(&a);

    Game b;
    memset(&b, 0, sizeof(b));
    CHECK(game_alloc(&b));
    CHECK(b.lod2 == NULL);
    CHECK(game_set_lod2_enabled(&b, 1));
    CHECK(game_load(&b) == 1);
    CHECK(b.seed == TEST_SEED);
    drain_window(&b);
    CHECK(b.world_ready == 1);
    CHECK(b.lod2 != NULL);
    drain_lod2(&b);
    CHECK(lod2_pending_chunks(b.lod2) == 0);
    const uint32_t after = content_hash(&b);
    (void)fprintf(stderr, "lod2 save/load: %08x -> %08x\n", before, after);
    CHECK(before == after);
    game_close_storage();
    game_free(&b);
    (void)fprintf(stderr, "all LOD2 save/load checks passed\n");
    return 0;
}
