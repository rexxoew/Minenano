/* LOD1 window residency — host microbenchmark, measurement only.
 *
 * `lod_stream_step` generates one whole LOD1 chunk per call (16x64x16 =
 * 16,384 cells) and is called from inside the fixed-step substep loop, so
 * filling the 7x7 cache window is a burst of 49 chunk generations that
 * reappears every time the player walks far enough to shift the window.
 *
 * This bench times that burst and nothing else: create a Lod, request the
 * window, call lod_stream_step until it reports idle, repeat with a fresh seed
 * and centre. It also prints an FNV-1a over every resident cell of the cache,
 * so two builds can be compared byte for byte — a change to the derivation is
 * only acceptable when the hash does not move.
 *
 * It deliberately touches nothing but the public Lod API, and it does NOT
 * instrument worldgen. To count `worldgen_surface_height` calls per chunk,
 * add a counter to that function in a scratch copy; the counts quoted in
 * docs/REVIEW_3_2026-09-29.md §3.2 came from exactly that.
 *
 * DESKTOP BENCHMARK. No RG Nano number is implied by anything here.
 *
 * Usage: bench_lod [reps]
 */
#include "lod.h"
#include "world.h"
#include "worldgen.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    if (!QueryPerformanceCounter(&count)) return 0;
    return (uint64_t)((double)count.QuadPart * 1e9 /
                      (double)frequency.QuadPart);
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    clock_gettime(CLOCK_MONOTONIC, &value);
    return (uint64_t)value.tv_sec * 1000000000ull + (uint64_t)value.tv_nsec;
}
#endif

/* Hash every resident LOD1 cell of the whole cache window. A change to the
   derivation must leave this unchanged; that is the point of printing it.

   The coordinates matter. `lod1_cell` / `lod1_probe` / `lod1_chunk_view` take
   GLOBAL chunk and cell coordinates — they subtract the window origin
   themselves — so hashing a window-local 0..15 / 0..63 / 0..15 box resolves
   every cell to a chunk far outside the window and reads LOD1_UNKNOWN (255)
   for all of them. The hash was then a constant that could not move whatever
   the derivation did, which silently voided the byte-identity half of this
   bench (and of the review that quoted its output). Walk the world's chunk
   grid instead and hash the chunks that are actually resident. */
static uint64_t hash_cache(const Lod *lod) {
    uint64_t hash = 1469598103934665603ull;
    const int chunks_x = WORLD_WIDTH / LOD1_CHUNK_BLOCKS;
    const int chunks_z = WORLD_DEPTH / LOD1_CHUNK_BLOCKS;
    for (int cz = 0; cz < chunks_z; ++cz) {
        for (int cx = 0; cx < chunks_x; ++cx) {
            const uint8_t *sections = NULL;
            const uint8_t *view = lod1_chunk_view(lod, cx, cz, &sections);
            if (!view) continue;
            for (int i = 0; i < LOD1_CHUNK_CELLS; ++i) {
                hash ^= view[i];
                hash *= 1099511628211ull;
            }
            for (int i = 0; i < LOD1_SECTIONS_Y; ++i) {
                hash ^= sections[i];
                hash *= 1099511628211ull;
            }
        }
    }
    return hash;
}

int main(int argc, char **argv) {
    const int reps = argc > 1 ? atoi(argv[1]) : 12;
    if (reps < 1) {
        (void)fprintf(stderr, "usage: bench_lod [reps]\n");
        return 2;
    }

    LodConfig config;
    config.seed = 1;
    config.generator_version = MINENANO_WORLDGEN_VERSION;
    Lod *lod = NULL;
    if (!lod_create(&config, &lod)) {
        (void)fprintf(stderr, "bench_lod: lod_create failed\n");
        return 1;
    }

    uint64_t best = UINT64_MAX;
    uint64_t total = 0;
    long chunks_total = 0;
    uint64_t hash = 0;
    for (int rep = 0; rep < reps; ++rep) {
        /* A fresh seed and centre per repetition, so the timing is not one
           lucky chunk and the hash covers more than one terrain. */
        lod_set_seed(lod, 4242u + (uint32_t)rep);
        lod_request_window(lod, WORLD_WIDTH / 2 + rep * 11,
                           WORLD_DEPTH / 2 + rep * 7);
        const uint64_t start = now_ns();
        long chunks = 0;
        while (lod_stream_step(lod)) ++chunks;
        const uint64_t elapsed = now_ns() - start;
        total += elapsed;
        chunks_total += chunks;
        if (elapsed < best) best = elapsed;
        if (rep == reps - 1) hash = hash_cache(lod);
    }

    const double per_rep = (double)chunks_total / (double)reps;
    (void)printf("reps=%d  chunks/rep=%.0f\n", reps, per_rep);
    (void)printf("window total : best %.2f ms   mean %.2f ms\n",
                 (double)best / 1e6, (double)total / (double)reps / 1e6);
    (void)printf("per chunk    : best %.2f ms   mean %.2f ms\n",
                 (double)best / per_rep / 1e6, (double)total / (double)chunks_total / 1e6);
    (void)printf("cache hash   : %016llx\n", (unsigned long long)hash);
    (void)printf("(best-of-N is the estimator: the mean is polluted by the first\n"
                 " repetition's cold allocation and by the host's documented\n"
                 " +/-20%% run-to-run variance. Interleave builds when comparing.)\n");

    lod_destroy(lod);
    return 0;
}
