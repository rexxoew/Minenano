/* Worldgen section cost + byte-identity bench.
 *
 * Generates every section of an NxN block of chunk columns (default 5x5, the
 * resident window) for several seeds, timing worldgen_generate_section per
 * section and hashing every byte it writes (blocks and meta). The hash is the
 * A/B gate for generator optimisations: an optimisation that keeps the hash
 * keeps the world. Also times the column-at-a-time order the world streamer
 * uses (sections 0..7 of one column back to back) and reports the per-section
 * height-band split so the cost of sky sections is visible.
 *
 * Usage: worldgen_bench.exe [side=5] [reps=3] [seed...]
 */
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

static uint64_t fnv_buf(uint64_t h, const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

int main(int argc, char **argv) {
    int side = argc > 1 ? atoi(argv[1]) : 5;
    int reps = argc > 2 ? atoi(argv[2]) : 3;
    uint32_t seeds[16] = {0x51ed2701u, 2798201826u, 12345u, 0xdeadbeefu};
    int seed_count = 4;
    if (argc > 3) {
        seed_count = 0;
        for (int i = 3; i < argc && seed_count < 16; ++i)
            seeds[seed_count++] = (uint32_t)strtoul(argv[i], NULL, 0);
    }
    static uint8_t blocks[WORLD_SECTION_BLOCKS], meta[WORLD_SECTION_BLOCKS];
    double band_ms[WORLD_SECTIONS_PER_COLUMN] = {0};
    double band_max[WORLD_SECTIONS_PER_COLUMN] = {0};
    double best_total = 1e30, worst_section = 0.0;
    uint64_t hash = 1469598103934665603ull;
    long sections = 0;
    for (int rep = 0; rep < reps; ++rep) {
        double total = 0.0;
        uint64_t h = 1469598103934665603ull;
        for (int s = 0; s < seed_count; ++s) {
            /* Window centred on the map so every border case is interior. */
            const int c0 = WORLD_CHUNKS_X / 2 - side / 2;
            for (int cz = c0; cz < c0 + side; ++cz) {
                for (int cx = c0; cx < c0 + side; ++cx) {
                    for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy) {
                        const double t0 = now_ms();
                        const int rc = worldgen_generate_section(
                            seeds[s], MINENANO_WORLDGEN_VERSION, cx, sy, cz,
                            blocks, meta);
                        const double dt = now_ms() - t0;
                        if (rc != WORLDGEN_OK) {
                            fprintf(stderr, "generate failed %d\n", rc);
                            return 1;
                        }
                        total += dt;
                        if (rep == reps - 1) {
                            band_ms[sy] += dt;
                            if (dt > band_max[sy]) band_max[sy] = dt;
                            if (dt > worst_section) worst_section = dt;
                            ++sections;
                        }
                        h = fnv_buf(h, blocks, sizeof blocks);
                        h = fnv_buf(h, meta, sizeof meta);
                    }
                }
            }
        }
        if (rep == 0) hash = h;
        else if (h != hash) {
            fprintf(stderr, "non-deterministic: rep %d hash differs\n", rep);
            return 1;
        }
        if (total < best_total) best_total = total;
    }
    const long per_rep = (long)seed_count * side * side * WORLD_SECTIONS_PER_COLUMN;
    printf("worldgen_bench side=%d seeds=%d reps=%d sections/rep=%ld\n", side,
           seed_count, reps, per_rep);
    printf("hash %016llx\n", (unsigned long long)hash);
    printf("best rep total %.2f ms  = %.3f ms/section  %.2f ms/column\n",
           best_total, best_total / (double)per_rep,
           best_total / (double)per_rep * WORLD_SECTIONS_PER_COLUMN);
    printf("worst single section %.3f ms\n", worst_section);
    for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy)
        printf("  sy=%d mean %.3f ms  max %.3f ms\n", sy,
               band_ms[sy] / (double)(sections / WORLD_SECTIONS_PER_COLUMN),
               band_max[sy]);
    return 0;
}
