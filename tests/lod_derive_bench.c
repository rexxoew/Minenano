/* LOD1 derivation cost + byte-identity bench.
 *
 * Derives whole LOD1 chunks (16x16 columns of 64 stacked 2^3 cells, the
 * exact column walk generate_column does: four memoized surface heights per
 * column, then lod1_derive_cell_from_heights per cell) over a 7x7 window for
 * several seeds, and hashes every cell. The hash is the A/B gate for oracle
 * optimisations: the same hash means the same distant world.
 *
 * Usage: lod_derive_bench.exe [side=7] [reps=2] [seed...]
 */
#include "lod.h"
#include "worldgen.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static double now_ms(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
#else
#include <time.h>
static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
#endif

int main(int argc, char **argv) {
    const int side = argc > 1 ? atoi(argv[1]) : 7;
    const int reps = argc > 2 ? atoi(argv[2]) : 2;
    uint32_t seeds[16] = {0x51ed2701u, 2798201826u, 12345u};
    int seed_count = 3;
    if (argc > 3) {
        seed_count = 0;
        for (int i = 3; i < argc && seed_count < 16; ++i)
            seeds[seed_count++] = (uint32_t)strtoul(argv[i], NULL, 0);
    }
    const uint32_t version = MINENANO_WORLDGEN_VERSION;
    const int chunks_x = WORLD_WIDTH / LOD1_CHUNK_BLOCKS;
    uint64_t first = 0;
    double best = 1e30, worst_chunk = 0.0;
    for (int rep = 0; rep < reps; ++rep) {
        uint64_t h = 1469598103934665603ull;
        double total = 0.0;
        for (int s = 0; s < seed_count; ++s) {
            const int c0 = chunks_x / 2 - side / 2;
            for (int kz = c0; kz < c0 + side; ++kz) {
                for (int kx = c0; kx < c0 + side; ++kx) {
                    const double t0 = now_ms();
                    for (int cz = 0; cz < LOD1_CHUNK_CELLS_Z; ++cz) {
                        for (int cx = 0; cx < LOD1_CHUNK_CELLS_X; ++cx) {
                            const int bx = kx * LOD1_CHUNK_BLOCKS + cx * LOD1_CELL;
                            const int bz = kz * LOD1_CHUNK_BLOCKS + cz * LOD1_CELL;
                            const int h00 = worldgen_surface_height(seeds[s], version, bx, bz);
                            const int h10 = worldgen_surface_height(seeds[s], version, bx + 1, bz);
                            const int h01 = worldgen_surface_height(seeds[s], version, bx, bz + 1);
                            const int h11 = worldgen_surface_height(seeds[s], version, bx + 1, bz + 1);
                            for (int cy = 0; cy < LOD1_CHUNK_CELLS_Y; ++cy) {
                                const uint8_t v = lod1_derive_cell_from_heights(
                                    seeds[s], version, bx, cy * LOD1_CELL, bz,
                                    h00, h10, h01, h11);
                                h = (h ^ v) * 1099511628211ull;
                            }
                        }
                    }
                    const double dt = now_ms() - t0;
                    total += dt;
                    if (dt > worst_chunk) worst_chunk = dt;
                }
            }
        }
        if (rep == 0) first = h;
        else if (h != first) {
            fprintf(stderr, "non-deterministic\n");
            return 1;
        }
        if (total < best) best = total;
    }
    const int chunks = seed_count * side * side;
    printf("lod_derive_bench side=%d seeds=%d reps=%d chunks/rep=%d\n", side,
           seed_count, reps, chunks);
    printf("hash %016llx\n", (unsigned long long)first);
    printf("best rep %.1f ms = %.2f ms/chunk (%.3f ms/slice of 16), worst chunk %.2f ms\n",
           best, best / chunks, best / chunks / 16.0, worst_chunk);
    return 0;
}
