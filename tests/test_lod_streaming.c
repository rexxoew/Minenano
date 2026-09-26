/* LOD1 streaming behaviour.
 *
 * The distant cache is a fixed ring of slots that are re-assigned whenever the
 * window shifts, and a shift is triggered by the player walking. What must hold
 * across that: no slot ever answers for a chunk it does not hold, the window
 * never drifts away from the player, and a shift never leaves a chunk claiming
 * to be resident while holding another chunk's cells.
 *
 * The last one is the dangerous failure: a stale chunk_x/chunk_z with fresh
 * cells would put one part of the world's terrain in another part of the
 * world, which reads as terrain that teleports when you walk. */

#include "game.h"
#include "lod.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define VERSION MINENANO_WORLDGEN_VERSION

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void drain(Lod *lod) {
    for (int i = 0; i < 200000; ++i)
        if (!lod_stream_step(lod)) break;
}

/* The whole resident window must be internally consistent: every resident
   chunk's cells must equal the pure derivation for *that chunk's* coordinates.
   This is what catches a mis-assigned slot. */
static int window_is_consistent(const Lod *lod, int *checked_chunks) {
    int checked = 0;
    for (int cy = 0; cy < LOD1_CHUNK_CELLS_Y; cy += 11) {
        for (int chunk_z = 0; chunk_z < WORLD_DEPTH / LOD1_CHUNK_BLOCKS;
             ++chunk_z) {
            for (int chunk_x = 0; chunk_x < WORLD_WIDTH / LOD1_CHUNK_BLOCKS;
                 ++chunk_x) {
                for (int cz = 0; cz < LOD1_CHUNK_CELLS_Z; cz += 5) {
                    for (int cx = 0; cx < LOD1_CHUNK_CELLS_X; cx += 5) {
                        const int gx = chunk_x * LOD1_CHUNK_CELLS_X + cx;
                        const int gz = chunk_z * LOD1_CHUNK_CELLS_Z + cz;
                        const uint8_t value = lod1_cell(lod, gx, cy, gz);
                        if (value == LOD1_UNKNOWN) continue;
                        ++checked;
                        const uint8_t expected = lod1_derive_cell(
                            SEED, VERSION, gx * LOD1_CELL, cy * LOD1_CELL,
                            gz * LOD1_CELL);
                        if (value != expected) return 0;
                    }
                }
            }
        }
    }
    *checked_chunks = checked;
    return 1;
}

int main(void) {
    LodConfig config;
    memset(&config, 0, sizeof(config));
    config.seed = SEED;
    config.generator_version = VERSION;
    Lod *lod = NULL;
    CHECK(lod_create(&config, &lod));

    /* --- nothing resident before the first request ----------------------- */
    CHECK(lod_ready_chunks(lod) == 0);
    CHECK(lod_pending_chunks(lod) == 0);
    CHECK(lod_stream_step(lod) == 0);   /* idle, not a crash */
    CHECK(lod1_cell(lod, 0, 0, 0) == LOD1_UNKNOWN);

    /* --- fill, and stay consistent --------------------------------------- */
    {
        const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
        lod_request_window(lod, cx, cz);
        CHECK(lod_pending_chunks(lod) == LOD1_CACHE_CHUNKS);
        drain(lod);
        CHECK(lod_ready_chunks(lod) == LOD1_CACHE_CHUNKS);
        CHECK(lod_pending_chunks(lod) == 0);
        int checked = 0;
        CHECK(window_is_consistent(lod, &checked));
        CHECK(checked > 0);

        /* The window covers the player: a cell near the centre must resolve,
           and one far outside must not. */
        CHECK(lod1_cell(lod, cx / LOD1_CELL, 30, cz / LOD1_CELL) !=
              LOD1_UNKNOWN);
        const int far = cx / LOD1_CELL + LOD1_CACHE_SIDE * LOD1_CHUNK_CELLS_X;
        CHECK(lod1_cell(lod, far, 30, cz / LOD1_CELL) == LOD1_UNKNOWN);
    }

    /* --- walking in small steps does not churn the window ---------------- */
    {
        int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
        lod_request_window(lod, cx, cz);
        drain(lod);
        /* Step one chunk at a time across the inner window: the origin must not
           move, or every step would throw the horizon away and regenerate it.
           The inner window is 5 chunks wide with the origin at its edge, so
           three steps stay inside it; the fourth re-centres, which the next
           block covers. */
        for (int i = 0; i < 3; ++i) {
            cx += WORLD_CHUNK_SIZE;
            lod_request_window(lod, cx, cz);
            CHECK(lod_ready_chunks(lod) == LOD1_CACHE_CHUNKS);
            CHECK(lod_pending_chunks(lod) == 0);
        }
        int checked = 0;
        CHECK(window_is_consistent(lod, &checked));

        /* Leaving the inner window does re-centre, and the new window must be
           consistent as well — this is the slot-reassignment path. */
        for (int i = 0; i < 12; ++i) {
            cx += WORLD_CHUNK_SIZE * 2;
            if (cx >= WORLD_WIDTH - 64) cx = 64;
            lod_request_window(lod, cx, cz);
            drain(lod);
            CHECK(lod_ready_chunks(lod) == LOD1_CACHE_CHUNKS);
            int chk = 0;
            CHECK(window_is_consistent(lod, &chk));
            /* The player's own cell must be resident: the horizon has to cover
               where the player is, not where they were. */
            CHECK(lod1_cell(lod, cx / LOD1_CELL, 30, cz / LOD1_CELL) !=
                  LOD1_UNKNOWN);
        }
    }

    /* --- the world border clamps instead of wrapping ---------------------- */
    {
        /* A player in the corner: the window must clamp to the world, and every
           cell it does hold must still be internally consistent. A wrap would
           show up as terrain from the opposite edge appearing here. */
        static const int corners[4][2] = {
            {8, 8}, {WORLD_WIDTH - 8, 8}, {8, WORLD_DEPTH - 8},
            {WORLD_WIDTH - 8, WORLD_DEPTH - 8},
        };
        for (int i = 0; i < 4; ++i) {
            lod_request_window(lod, corners[i][0], corners[i][1]);
            drain(lod);
            CHECK(lod_ready_chunks(lod) == LOD1_CACHE_CHUNKS);
            int checked = 0;
            CHECK(window_is_consistent(lod, &checked));
            CHECK(checked > 0);
            CHECK(lod1_cell(lod, corners[i][0] / LOD1_CELL, 30,
                            corners[i][1] / LOD1_CELL) != LOD1_UNKNOWN);
        }
    }

    /* --- a shift with work still pending is safe -------------------------- */
    {
        /* Re-centre without draining: the queue is replaced mid-flight, and the
           window must still end up complete and consistent. */
        lod_request_window(lod, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
        (void)lod_stream_step(lod);
        (void)lod_stream_step(lod);
        lod_request_window(lod, WORLD_WIDTH / 3, WORLD_DEPTH / 3);
        (void)lod_stream_step(lod);
        lod_request_window(lod, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
        drain(lod);
        CHECK(lod_ready_chunks(lod) == LOD1_CACHE_CHUNKS);
        int checked = 0;
        CHECK(window_is_consistent(lod, &checked));
    }

    /* --- memory accounting stays bounded across all of that -------------- */
    CHECK(lod_bytes(lod) > 0);
    CHECK(lod_bytes(lod) < 4u * 1024u * 1024u);

    lod_destroy(lod);
    (void)puts("all LOD1 streaming checks passed");
    return 0;
}
