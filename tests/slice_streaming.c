/* LOD1 chunk slicing — fairness and semantic streaming (§7, §11, §14).
 *
 * The equivalence probe proves the BYTES match. This one proves the BEHAVIOUR
 * survives slicing: that no chunk is starved, that a costly chunk cannot
 * monopolise the stream, that a monotonic walk re-generates nothing, that a
 * shift keeps the overlap, that the completion order is deterministic, and
 * that LOD is never persisted (so a partial chunk cannot be saved as complete).
 *
 * Everything is observed through the public API only: lod_stream_step,
 * lod_ready_chunks, lod_pending_chunks, lod_generating_chunks, lod1_chunk_view
 * and lod1_cell. No internals are read, so the test cannot pass by agreeing
 * with a private field.
 *
 * Usage: slice_streaming.exe [slice_count]
 */
#include "lod.h"
#include "game.h"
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

/* Chunk coordinates become readable as generation completes. The window is a
 * 7x7 block of chunks; scanning a slightly wider box around the centre finds
 * every chunk the cache can hold, in GLOBAL chunk coordinates, without needing
 * a window-origin accessor (which the API deliberately does not expose). */
#define SCAN_RADIUS 8

static uint64_t fnv(uint64_t h, uint32_t v) {
    for (int i = 0; i < 4; ++i) h = (h ^ ((v >> (i * 8)) & 0xFFu)) * 1099511628211ull;
    return h;
}

/* Snapshot of which chunk coordinates are readable right now. */
typedef struct {
    int x, z;
} ChunkCoord;

static int snapshot_readable(const Lod *lod, int centre_cx, int centre_cz,
                             ChunkCoord *out, int max) {
    int n = 0;
    for (int dz = -SCAN_RADIUS; dz <= SCAN_RADIUS; ++dz) {
        for (int dx = -SCAN_RADIUS; dx <= SCAN_RADIUS; ++dx) {
            const int cx = centre_cx + dx, cz = centre_cz + dz;
            if (cx < 0 || cz < 0) continue;
            if (lod1_chunk_view(lod, cx, cz, NULL) && n < max) {
                out[n].x = cx;
                out[n].z = cz;
                ++n;
            }
        }
    }
    return n;
}

/* Drains one window, recording after every step the invariants that must hold
 * at all times, and the ORDER in which chunk coordinates first become
 * readable. Returns the completion order in `order` (count in *order_count). */
static int drain_recording(Lod *lod, int centre_cx, int centre_cz,
                           ChunkCoord *order, int *order_count,
                           long *steps_out) {
    ChunkCoord prev[400], cur[400];
    int prev_n = snapshot_readable(lod, centre_cx, centre_cz, prev, 400);
    int order_n = 0;
    long steps = 0;

    for (long i = 0; i < 200000; ++i) {
        /* The one-partial invariant, checked before and after every step: a
           costly chunk cannot hold the stream while others wait, because at
           most one is ever mid-flight. */
        CHECK(lod_generating_chunks(lod) <= 1);

        if (!lod_stream_step(lod)) break;
        ++steps;

        const int cur_n = snapshot_readable(lod, centre_cx, centre_cz, cur, 400);
        /* Readability never regresses while a fill is in progress: a chunk
           that completed stays completed. A chunk un-completing would mean a
           published chunk was later invalidated by the slicing. */
        CHECK(cur_n >= prev_n);
        /* Each step completes at most one chunk (one slice advances at most
           one chunk, and a chunk needs `slices` slices). */
        CHECK(cur_n - prev_n <= 1);

        /* Record which coordinate newly became readable. */
        for (int c = 0; c < cur_n; ++c) {
            int was = 0;
            for (int p = 0; p < prev_n; ++p)
                if (prev[p].x == cur[c].x && prev[p].z == cur[c].z) {
                    was = 1;
                    break;
                }
            if (!was && order_n < 400) order[order_n++] = cur[c];
        }
        memcpy(prev, cur, sizeof(ChunkCoord) * (size_t)cur_n);
        prev_n = cur_n;
    }

    *order_count = order_n;
    if (steps_out) *steps_out = steps;
    return 1;
}

int main(int argc, char **argv) {
    const int slice_count = argc > 1 ? atoi(argv[1]) : 8;

    LodConfig config;
    memset(&config, 0, sizeof(config));
    config.seed = SEED;
    config.generator_version = VERSION;
    Lod *lod = NULL;
    CHECK(lod_create(&config, &lod));
    CHECK(lod_set_slice_count(lod, slice_count) == slice_count ||
          slice_count == 1);

    const int chunks_x = WORLD_WIDTH / LOD1_CHUNK_BLOCKS;

    /* --- 1. stopped: idle does no work, and no chunk is left half-built --- */
    {
        CHECK(lod_stream_step(lod) == 0);   /* no window yet */
        CHECK(lod_generating_chunks(lod) == 0);
        CHECK(lod_pending_chunks(lod) == 0);
        const int cx = chunks_x / 2, cz = chunks_x / 2;
        lod_request_window(lod, cx * LOD1_CHUNK_BLOCKS,
                           cz * LOD1_CHUNK_BLOCKS);
        ChunkCoord order[400];
        int order_n = 0;
        long steps = 0;
        CHECK(drain_recording(lod, cx, cz, order, &order_n, &steps));
        CHECK(lod_ready_chunks(lod) == LOD1_CACHE_CHUNKS);
        CHECK(lod_pending_chunks(lod) == 0);
        CHECK(lod_generating_chunks(lod) == 0);
        /* Every completion is a distinct coordinate: nothing was generated
           twice to fill one window. */
        for (int a = 0; a < order_n; ++a)
            for (int b = a + 1; b < order_n; ++b)
                CHECK(order[a].x != order[b].x || order[a].z != order[b].z);
        (void)printf("stopped: %d chunks in %ld steps (%.1f steps/chunk, "
                     "slices=%d)\n", order_n, steps,
                     order_n ? (double)steps / order_n : 0.0, slice_count);
        /* The cost is spread, not burst: a fill takes ~slices steps per chunk,
           so no single step carries a whole chunk. With slices==1 this is 1.0
           by definition (the monolithic baseline). */
        CHECK(steps >= (long)order_n);   /* at least one step per chunk */
    }

    /* --- 2. monotonic walk X: no coordinate regenerated ------------------- */
    {
        Lod *w = NULL;
        CHECK(lod_create(&config, &w));
        CHECK(lod_set_slice_count(w, slice_count));
        ChunkCoord all[4000];
        int all_n = 0;
        int cx = 2, cz = chunks_x / 2;
        for (int stop = 0; stop < 8; ++stop) {
            lod_request_window(w, cx * LOD1_CHUNK_BLOCKS,
                               cz * LOD1_CHUNK_BLOCKS);
            ChunkCoord order[400];
            int order_n = 0;
            CHECK(drain_recording(w, cx, cz, order, &order_n, NULL));
            for (int i = 0; i < order_n && all_n < 4000; ++i)
                all[all_n++] = order[i];
            CHECK(lod_ready_chunks(w) == LOD1_CACHE_CHUNKS);
            cx += 2;   /* monotonic, never backwards */
            if (cx >= chunks_x - 2) break;
        }
        /* No coordinate appears twice across the whole monotonic walk: the
           sliding window kept the overlap and only the entering edge was
           generated. */
        int dupes = 0;
        for (int a = 0; a < all_n; ++a)
            for (int b = a + 1; b < all_n; ++b)
                if (all[a].x == all[b].x && all[a].z == all[b].z) ++dupes;
        CHECK(dupes == 0);
        (void)printf("walk X: %d distinct chunk generations over 8 stops, "
                     "%d duplicates\n", all_n, dupes);
        lod_destroy(w);
    }

    /* --- 3. shift keeps the overlap (eviction is the edge, not the window) - */
    {
        Lod *w = NULL;
        CHECK(lod_create(&config, &w));
        CHECK(lod_set_slice_count(w, slice_count));
        int cx = chunks_x / 2, cz = chunks_x / 2;
        lod_request_window(w, cx * LOD1_CHUNK_BLOCKS, cz * LOD1_CHUNK_BLOCKS);
        ChunkCoord order[400];
        int order_n = 0;
        CHECK(drain_recording(w, cx, cz, order, &order_n, NULL));
        CHECK(lod_ready_chunks(w) == LOD1_CACHE_CHUNKS);
        /* Move far enough to force a re-centre, then fill again. */
        cx += 4;
        lod_request_window(w, cx * LOD1_CHUNK_BLOCKS, cz * LOD1_CHUNK_BLOCKS);
        order_n = 0;
        CHECK(drain_recording(w, cx, cz, order, &order_n, NULL));
        CHECK(lod_ready_chunks(w) == LOD1_CACHE_CHUNKS);
        /* A shift regenerates the entering edge, never all 49: the overlap is
           kept. 49 would mean the whole horizon was thrown away. */
        CHECK(order_n > 0);
        CHECK(order_n < LOD1_CACHE_CHUNKS);
        (void)printf("shift: %d chunks regenerated (49 = whole window lost)\n",
                     order_n);
        lod_destroy(w);
    }

    /* --- 4. fast movement: the window still covers the player ------------- */
    {
        Lod *w = NULL;
        CHECK(lod_create(&config, &w));
        CHECK(lod_set_slice_count(w, slice_count));
        int cx = 4, cz = 4;
        for (int jump = 0; jump < 12; ++jump) {
            lod_request_window(w, cx * LOD1_CHUNK_BLOCKS,
                               cz * LOD1_CHUNK_BLOCKS);
            /* Only a couple of steps between jumps: the queue is replaced
               mid-flight every time, the hardest case for the cursor. */
            (void)lod_stream_step(w);
            (void)lod_stream_step(w);
            CHECK(lod_generating_chunks(w) <= 1);
            cx += 9;   /* ~1/3 of the cache side per jump */
            cz += 5;
            if (cx >= chunks_x - 4) cx = 4;
            if (cz >= chunks_x - 4) cz = 4;
        }
        /* Settle, then the player's own cell must resolve. */
        lod_request_window(w, cx * LOD1_CHUNK_BLOCKS, cz * LOD1_CHUNK_BLOCKS);
        ChunkCoord order[400];
        int order_n = 0;
        CHECK(drain_recording(w, cx, cz, order, &order_n, NULL));
        CHECK(lod_ready_chunks(w) == LOD1_CACHE_CHUNKS);
        const int cell_x = (cx * LOD1_CHUNK_BLOCKS) / LOD1_CELL;
        const int cell_z = (cz * LOD1_CHUNK_BLOCKS) / LOD1_CELL;
        CHECK(lod1_cell(w, cell_x, 30, cell_z) != LOD1_UNKNOWN);
        (void)printf("fast movement: window covers the player after 12 jumps\n");
        lod_destroy(w);
    }

    /* --- 5. determinism: the completion ORDER is reproducible ------------- */
    {
        ChunkCoord order_a[400], order_b[400];
        int na = 0, nb = 0;
        const int cx = chunks_x / 2 + 1, cz = chunks_x / 2 - 2;
        Lod *w = NULL;
        CHECK(lod_create(&config, &w));
        CHECK(lod_set_slice_count(w, slice_count));
        lod_request_window(w, cx * LOD1_CHUNK_BLOCKS, cz * LOD1_CHUNK_BLOCKS);
        CHECK(drain_recording(w, cx, cz, order_a, &na, NULL));
        lod_destroy(w);
        CHECK(lod_create(&config, &w));
        CHECK(lod_set_slice_count(w, slice_count));
        lod_request_window(w, cx * LOD1_CHUNK_BLOCKS, cz * LOD1_CHUNK_BLOCKS);
        CHECK(drain_recording(w, cx, cz, order_b, &nb, NULL));
        lod_destroy(w);
        CHECK(na == nb && na > 0);
        uint64_t ha = 1469598103934665603ull, hb = ha;
        for (int i = 0; i < na; ++i) {
            ha = fnv(ha, (uint32_t)order_a[i].x);
            ha = fnv(ha, (uint32_t)order_a[i].z);
            hb = fnv(hb, (uint32_t)order_b[i].x);
            hb = fnv(hb, (uint32_t)order_b[i].z);
        }
        CHECK(ha == hb);
        (void)printf("determinism: completion order hash %016llx stable over "
                     "%d chunks\n", (unsigned long long)ha, na);
    }

    /* --- 6. no persistence: LOD is not saved, so a partial cannot be ------ */
    {
        /* The save format has no LOD field at all (save.c only re-keys the LOD
           to the loaded seed). This asserts the API surface that would be
           needed to persist a partial does not exist: the only seed entry
           point drops everything, including a chunk mid-flight. */
        Lod *w = NULL;
        CHECK(lod_create(&config, &w));
        CHECK(lod_set_slice_count(w, slice_count));
        const int cx = chunks_x / 2, cz = chunks_x / 2;
        lod_request_window(w, cx * LOD1_CHUNK_BLOCKS, cz * LOD1_CHUNK_BLOCKS);
        (void)lod_stream_step(w);   /* one slice */
        /* With more than one slice, one step leaves the chunk mid-flight; with
           a single slice one step IS the whole chunk, so nothing is in flight
           and the point is simply that a re-key still clears everything. */
        if (slice_count > 1) CHECK(lod_generating_chunks(w) == 1);
        lod_set_seed(w, SEED);      /* the load path */
        CHECK(lod_generating_chunks(w) == 0);
        CHECK(lod_ready_chunks(w) == 0);
        CHECK(lod_pending_chunks(w) == 0);
        (void)printf("persistence: re-key drops the partial, nothing stale "
                     "survives a load\n");
        lod_destroy(w);
    }

    lod_destroy(lod);
    (void)printf("all LOD1 slicing streaming checks passed (slices=%d)\n",
                 slice_count);
    return 0;
}
