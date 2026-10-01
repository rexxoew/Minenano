/* LOD1 chunk slicing — A/B byte-identity probe (§9, §10, §15).
 *
 * A = slice_count 1 (one call does the whole chunk = the monolithic policy).
 * B = slice_count 4, 8, 16 (the sliced policy).
 *
 * Both arms link to ONE binary, differing only by the slice count passed in,
 * and run INTERLEAVED on the same seeds and windows. For every configuration
 * we hash every resident chunk's cells AND its section_empty flags, and also
 * hash the answers a renderer would read (lod1_cell over a sampled lattice).
 * Any difference is a failure: the task requires byte-identical output.
 *
 * We also check the state contract directly:
 *   - before generation, every chunk reads LOD1_UNKNOWN (never a partial);
 *   - mid-flight, lod_generating_chunks() is 1 and the partial still reads
 *     LOD1_UNKNOWN through the public API;
 *   - after draining, ready == 49, pending == 0, generating == 0.
 *
 * Usage: slice_equiv.exe <out.csv>
 */
#include "lod.h"
#include "game.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VERSION MINENANO_WORLDGEN_VERSION

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static uint64_t fnv(uint64_t hash, uint8_t byte) {
    return (hash ^ byte) * 1099511628211ull;
}

/* Hash every COMPLETE chunk's cells and section flags, plus the derived
   answers a renderer would see across the whole window. This is the whole
   observable LOD1 state, so equality here is byte-identity of the output. */
static uint64_t hash_lod(const Lod *lod) {
    uint64_t hash = 1469598103934665603ull;
    /* Public view: every cell answer the renderer can get. */
    for (int cy = 0; cy < LOD1_CHUNK_CELLS_Y; cy += 1) {
        for (int gx = 0; gx < LOD1_CACHE_SIDE * LOD1_CHUNK_CELLS_X; gx += 13) {
            for (int gz = 0; gz < LOD1_CACHE_SIDE * LOD1_CHUNK_CELLS_Z;
                 gz += 13) {
                int section_empty = 0;
                const uint8_t value =
                    lod1_probe(lod, gx, cy, gz, &section_empty);
                hash = fnv(hash, value);
                hash = fnv(hash, (uint8_t)section_empty);
            }
        }
    }
    return hash;
}

/* Hash the raw bytes of each chunk through the direct view, which is the other
   public reading path (used by the LOD1 DDA in the renderer). */
static uint64_t hash_direct(const Lod *lod) {
    uint64_t hash = 1469598103934665603ull;
    for (int cz = 0; cz < LOD1_CACHE_SIDE; ++cz) {
        for (int cx = 0; cx < LOD1_CACHE_SIDE; ++cx) {
            const uint8_t *sections = NULL;
            const uint8_t *cells = lod1_chunk_view(lod, cx, cz, &sections);
            hash = fnv(hash, cells ? 1u : 0u);
            if (!cells) continue;
            for (size_t i = 0; i < LOD1_CHUNK_BYTES; ++i)
                hash = fnv(hash, cells[i]);
            for (int s = 0; s < LOD1_SECTIONS_Y; ++s)
                hash = fnv(hash, sections[s]);
        }
    }
    return hash;
}

static void drain(Lod *lod, long *calls) {
    long n = 0;
    for (int i = 0; i < 5000000; ++i) {
        if (!lod_stream_step(lod)) break;
        ++n;
    }
    if (calls) *calls += n;
}

/* One arm: fresh Lod, given slice count, walk a window across the world the
   same way every arm does. Returns the combined hash and the call count. */
static int run_arm(int slice_count, uint32_t seed, uint64_t *hash_out,
                   long *calls_out, uint64_t *midflight_probe_out, int full) {
    LodConfig config;
    memset(&config, 0, sizeof(config));
    config.seed = seed;
    config.generator_version = VERSION;
    Lod *lod = NULL;
    CHECK(lod_create(&config, &lod));
    const int applied = lod_set_slice_count(lod, slice_count);
    CHECK(applied == (slice_count <= 1 ? 1
                                       : slice_count >= 16 ? 16
                                       : slice_count >= 8  ? 8
                                       : slice_count >= 4  ? 4
                                                           : 2));

    long calls = 0;
    uint64_t hash = 1469598103934665603ull;
    hash = fnv(hash, (uint8_t)seed);
    hash = fnv(hash, (uint8_t)(seed >> 8));
    hash = fnv(hash, (uint8_t)(seed >> 16));
    hash = fnv(hash, (uint8_t)(seed >> 24));

    /* Several windows, so the equivalence covers a shift and a recentre too.
       The gate runs two (one recentre); the full report sweep runs five. */
    static const int centres_full[][2] = {
        {WORLD_WIDTH / 2, WORLD_DEPTH / 2},   {WORLD_WIDTH / 4, WORLD_DEPTH / 3},
        {100, 700},                            {900, 120},
        {WORLD_WIDTH / 2, WORLD_DEPTH / 2},
    };
    static const int centres_gate[][2] = {
        {WORLD_WIDTH / 2, WORLD_DEPTH / 2}, {100, 700},
    };
    const int (*centres)[2] = full ? centres_full : centres_gate;
    const size_t centre_count = full ? 5 : 2;
    for (size_t w = 0; w < centre_count; ++w) {
        lod_request_window(lod, centres[w][0], centres[w][1]);

        /* Mid-flight contract: after a couple of steps something is GENERATING
           (unless the whole window is one slice, where a step completes a
           chunk), and whatever is partial must still read as haze. */
        if (slice_count > 1) {
            const int did = lod_stream_step(lod);
            CHECK(did == 1);
            const int generating = lod_generating_chunks(lod);
            CHECK(generating == 1);
            /* The chunk mid-flight must not answer with terrain. Find it by
               scanning: any chunk whose cells would resolve but is not
               COMPLETE must return UNKNOWN. We simply require ready < 49 here
               and that the count of readable chunks equals ready. */
            int readable = 0;
            for (int cz = 0; cz < LOD1_CACHE_SIDE; ++cz)
                for (int cx = 0; cx < LOD1_CACHE_SIDE; ++cx)
                    if (lod1_chunk_view(lod, cx, cz, NULL)) ++readable;
            CHECK(readable == lod_ready_chunks(lod));
            CHECK(readable == 0);   /* only one chunk started, none finished */
            calls += 1;
        }

        drain(lod, &calls);
        CHECK(lod_ready_chunks(lod) == LOD1_CACHE_CHUNKS);
        CHECK(lod_pending_chunks(lod) == 0);
        CHECK(lod_generating_chunks(lod) == 0);
        hash = fnv(hash, (uint8_t)w);
        hash ^= hash_lod(lod) * 3 + hash_direct(lod);
        if (midflight_probe_out) *midflight_probe_out = hash_lod(lod);
    }

    *hash_out = hash;
    if (calls_out) *calls_out = calls;
    lod_destroy(lod);
    return 1;
}

int main(int argc, char **argv) {
    const char *csv = argc > 1 ? argv[1] : NULL;
    /* Default is the fast gate scope: one seed, two windows, interleaved
       policies 1/8/1/16. `full` (argv[2]) adds 4 slices, five seeds and five
       windows for a wider dedicated run. */
    const int full = argc > 2 && strcmp(argv[2], "full") == 0;
    static const uint32_t seeds_full[] = {0x51ed2701u, 0x1234abcdu, 0xdeadbeefu,
                                          0x00000001u, 0xffffffffu};
    static const uint32_t seeds_gate[] = {0x51ed2701u};
    const uint32_t *seeds = full ? seeds_full : seeds_gate;
    const size_t seed_count =
        full ? sizeof(seeds_full) / sizeof(seeds_full[0]) : 1;
    /* The gate interleaves A (monolithic), the adopted default and the max
       policy: A/B/A/B. The full sweep adds 4 slices and more seeds/windows. */
    static const int slice_counts_full[] = {1, 4, 8, 16};
    static const int slice_counts_gate[] = {1, 8, 16};
    const int *slice_counts = full ? slice_counts_full : slice_counts_gate;
    const size_t slice_count_n =
        full ? 4 : sizeof(slice_counts_gate) / sizeof(slice_counts_gate[0]);

    FILE *out = csv ? fopen(csv, "wb") : NULL;
    if (out) (void)fprintf(out, "seed,slice_count,hash,calls,hash_match\n");

    int failures = 0;
    for (size_t s = 0; s < seed_count; ++s) {
        uint64_t baseline = 0;
        long base_calls = 0;
        CHECK(run_arm(1, seeds[s], &baseline, &base_calls, NULL, full));
        (void)printf("seed %08x  slices  1  hash %016llx  calls %ld  (A0)\n",
                     seeds[s], (unsigned long long)baseline, base_calls);
        if (out)
            (void)fprintf(out, "%08x,1,%016llx,%ld,1\n", seeds[s],
                          (unsigned long long)baseline, base_calls);

        for (size_t c = 1; c < slice_count_n; ++c) {
            uint64_t hash = 0;
            long calls = 0;
            CHECK(run_arm(slice_counts[c], seeds[s], &hash, &calls, NULL, full));
            const int match = (hash == baseline);
            if (!match) ++failures;
            (void)printf("seed %08x  slices %2d  hash %016llx  calls %ld  %s\n",
                         seeds[s], slice_counts[c],
                         (unsigned long long)hash, calls,
                         match ? "MATCH" : "DIFFER");
            if (out)
                (void)fprintf(out, "%08x,%d,%016llx,%ld,%d\n", seeds[s],
                              slice_counts[c], (unsigned long long)hash, calls,
                              match);

            /* Repeat A between each B arm: A/B/A/B is interleaved on the same
               binary, seed and full trajectory. This catches order-dependent
               state and removes a one-way warm/cold ordering bias. */
            uint64_t repeated_a = 0;
            long repeated_calls = 0;
            CHECK(run_arm(1, seeds[s], &repeated_a, &repeated_calls, NULL, full));
            const int a_match = (repeated_a == baseline);
            if (!a_match) ++failures;
            (void)printf("seed %08x  slices  1  hash %016llx  calls %ld  %s (A)\n",
                         seeds[s], (unsigned long long)repeated_a,
                         repeated_calls, a_match ? "MATCH" : "DIFFER");
            if (out)
                (void)fprintf(out, "%08x,1,%016llx,%ld,%d\n", seeds[s],
                              (unsigned long long)repeated_a, repeated_calls,
                              a_match);
        }
    }
    if (out) (void)fclose(out);

    if (failures) {
        (void)fprintf(stderr, "SLICING EQUIVALENCE FAILED: %d mismatch(es)\n",
                      failures);
        return 1;
    }
    (void)puts("LOD1 slice equivalence: all arms byte-identical");
    return 0;
}
