/* LOD1 worldgen contract.
 *
 * The distant level's whole justification is that a cell is a pure function of
 * (seed, generator version, cell coordinates): nothing about the resident
 * window, the streaming order or the order of past queries may influence it.
 * If that ever stopped being true, the horizon would depend on how the player
 * walked there, which is exactly the kind of bug that only shows up on a
 * device, after a long session, at a chunk boundary.
 *
 * This checks the contract directly, including the cold-start case: a LOD
 * cache that has never generated anything must answer identically to one that
 * has generated everything. */

#include "game.h"
#include "lod.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define VERSION MINENANO_WORLDGEN_VERSION
#define SAMPLE_COUNT 96

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* A spread of cells: mid-world, near each border, on chunk boundaries, and —
   most importantly — at and around the surface, which is the only part of the
   column a distant viewer ever sees. Sampling uniformly over the full 128-block
   height would be dominated by "stone for every seed" cells that cannot
   distinguish one seed from another. */
static void sample_cell(int index, int *cell_x, int *cell_y, int *cell_z) {
    const int span_x = WORLD_WIDTH / LOD1_CELL - 1;
    const int span_z = WORLD_DEPTH / LOD1_CELL - 1;
    switch (index % 6) {
        case 0:   /* interior */
            *cell_x = 40 + (index * 7) % (span_x - 80);
            *cell_z = 40 + (index * 11) % (span_z - 80);
            break;
        case 1:   /* west border */
            *cell_x = index % 3;
            *cell_z = 20 + (index * 5) % (span_z - 40);
            break;
        case 2:   /* east border */
            *cell_x = span_x - (index % 3);
            *cell_z = 20 + (index * 5) % (span_z - 40);
            break;
        case 3:   /* north border */
            *cell_x = 20 + (index * 5) % (span_x - 40);
            *cell_z = index % 3;
            break;
        case 4:   /* south border */
            *cell_x = 20 + (index * 5) % (span_x - 40);
            *cell_z = span_z - (index % 3);
            break;
        default:  /* on a LOD chunk boundary */
            *cell_x = ((index * 3) % (span_x / LOD1_CHUNK_CELLS_X)) *
                      LOD1_CHUNK_CELLS_X;
            *cell_z = ((index * 5) % (span_z / LOD1_CHUNK_CELLS_Z)) *
                      LOD1_CHUNK_CELLS_Z;
            break;
    }
    /* Surface-relative height: the surface, two cells below it, and one above,
       cycling so the sample covers ground, subsurface and sky. */
    const int surface = worldgen_surface_height(
        SEED, MINENANO_WORLDGEN_VERSION, *cell_x * LOD1_CELL,
        *cell_z * LOD1_CELL);
    const int base = surface < 0 ? WORLD_SEA_LEVEL : surface;
    const int offset = (index % 3) - 1;   /* -1, 0, +1 cells */
    int surface_cell = base / LOD1_CELL + offset;
    if (surface_cell < 0) surface_cell = 0;
    if (surface_cell >= WORLD_HEIGHT / LOD1_CELL)
        surface_cell = WORLD_HEIGHT / LOD1_CELL - 1;
    *cell_y = surface_cell;
}

int main(void) {
    /* --- pure derivation: same inputs, same answer, order-independent ---- */
    {
        uint8_t first[SAMPLE_COUNT], second[SAMPLE_COUNT];
        for (int i = 0; i < SAMPLE_COUNT; ++i) {
            int cx, cy, cz;
            sample_cell(i, &cx, &cy, &cz);
            first[i] = lod1_derive_cell(SEED, VERSION, cx * LOD1_CELL,
                                        cy * LOD1_CELL, cz * LOD1_CELL);
        }
        /* Ask again in a different order and with repeats interleaved. */
        for (int i = SAMPLE_COUNT - 1; i >= 0; --i) {
            int cx, cy, cz;
            sample_cell(i, &cx, &cy, &cz);
            (void)lod1_derive_cell(SEED, VERSION, cx * LOD1_CELL,
                                   cy * LOD1_CELL, cz * LOD1_CELL);
            second[i] = lod1_derive_cell(SEED, VERSION, cx * LOD1_CELL,
                                         cy * LOD1_CELL, cz * LOD1_CELL);
        }
        CHECK(memcmp(first, second, sizeof(first)) == 0);

        /* A different seed must change a meaningful fraction of them, or the
           sample is not actually exercising the generator. */
        int differing = 0;
        for (int i = 0; i < SAMPLE_COUNT; ++i) {
            int cx, cy, cz;
            sample_cell(i, &cx, &cy, &cz);
            if (lod1_derive_cell(SEED ^ 0x9e3779b9u, VERSION, cx * LOD1_CELL,
                                 cy * LOD1_CELL, cz * LOD1_CELL) != first[i])
                ++differing;
        }
        /* The threshold is measured, not guessed: the surface-relative sample
           above puts roughly a third of the cells in the "changes with the
           seed" band (a cell entirely under the surface is stone for every
           seed, and one high above it is air for every seed). Reporting the
           count makes a drift in that band visible instead of silent. */
        (void)fprintf(stderr, "worldgen contract: %d of %d sampled cells "
                              "differ with the seed\n", differing, SAMPLE_COUNT);
        CHECK(differing > SAMPLE_COUNT / 6);
    }

    /* --- the cache must agree with the pure derivation, cold or warm ------ */
    {
        LodConfig config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;

        /* Cold: a cache that has generated nothing. Every query must answer
           UNKNOWN — not a guess, and not a hole. */
        Lod *cold = NULL;
        CHECK(lod_create(&config, &cold));
        for (int i = 0; i < SAMPLE_COUNT; ++i) {
            int cx, cy, cz;
            sample_cell(i, &cx, &cy, &cz);
            CHECK(lod1_cell(cold, cx, cy, cz) == LOD1_UNKNOWN);
            int empty = 1;
            CHECK(lod1_probe(cold, cx, cy, cz, &empty) == LOD1_UNKNOWN);
            CHECK(empty == 0);
        }
        lod_destroy(cold);

        /* Warm, in two different windows, so the resident window cannot be
           influencing the answer. */
        const int centres[2][2] = {
            {WORLD_WIDTH / 2, WORLD_DEPTH / 2},
            {WORLD_WIDTH / 4, 3 * WORLD_DEPTH / 4},
        };
        for (int w = 0; w < 2; ++w) {
            Lod *warm = NULL;
            CHECK(lod_create(&config, &warm));
            lod_request_window(warm, centres[w][0], centres[w][1]);
            for (int i = 0; i < 100000; ++i)
                if (!lod_stream_step(warm)) break;
            CHECK(lod_pending_chunks(warm) == 0);

            for (int i = 0; i < SAMPLE_COUNT; ++i) {
                int cx, cy, cz;
                sample_cell(i, &cx, &cy, &cz);
                const uint8_t value = lod1_cell(warm, cx, cy, cz);
                if (value == LOD1_UNKNOWN) continue;   /* outside this window */
                /* Resident: must equal the pure derivation exactly. */
                CHECK(value == lod1_derive_cell(SEED, VERSION, cx * LOD1_CELL,
                                                cy * LOD1_CELL,
                                                cz * LOD1_CELL));
                /* And the probe must agree with the accessor. */
                int empty = 1;
                CHECK(lod1_probe(warm, cx, cy, cz, &empty) == value);
            }
            lod_destroy(warm);
        }
    }

    /* --- an unsupported generator version is refused, not guessed --------- */
    {
        LodConfig config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = 999u;
        Lod *lod = NULL;
        CHECK(lod_create(&config, &lod));
        lod_request_window(lod, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(lod)) break;
        /* The derivation itself reports air for a version it does not know, so
           the cache must too — never a stale or invented block. */
        for (int cy = 0; cy < LOD1_CHUNK_CELLS_Y; cy += 7) {
            const uint8_t value = lod1_cell(lod, 200, cy, 200);
            CHECK(value == LOD1_UNKNOWN || value == BLOCK_AIR);
        }
        lod_destroy(lod);
    }

    (void)puts("all LOD1 worldgen contract checks passed");
    return 0;
}
