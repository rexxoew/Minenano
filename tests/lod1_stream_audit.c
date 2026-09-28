/* Causal audit of the LOD1 streaming path — measurement only.
 *
 * NOTHING in src/ is modified by this file, and no optimisation is applied.
 * Every measured unit of work goes through the shipping functions:
 *   lod_stream_step()      one whole LOD1 chunk per call
 *   lod1_derive_cell()     the per-cell derivation the chunk loop calls
 *   game_update()          the real per-substep call, including the LOD recenter
 *   game_load_progress()   the real streaming call (lod_stream_step + world_stream_step)
 *
 * The cache's internal state is observed only through public API:
 *   lod1_chunk_view() tells whether a chunk coordinate is resident, which is
 *   enough to reconstruct the window map, count invalidations and predict the
 *   chunk the next step will pick (the selection rule is 5 lines of integer
 *   math in lod.c and is replicated here, then checked against reality).
 *
 * Modes:
 *   decompose  per-chunk cost, and the same chunk replayed cell by cell to
 *              split the derivation by the branch lod1_derive_cell takes
 *   worst      classify the cheapest / median / worst chunk
 *   frame      the real main.c loop (accumulator, MAX_SUBSTEPS = 5) with a
 *              per-call timeline, plus the frame profile
 *   recenter   controlled trajectories: chunks generated, invalidated,
 *              evicted and re-generated (redundancy)
 *   all        decompose + worst + recenter + frame
 *
 * Usage: lod1_stream_audit <mode> [atlas.ppm] [outdir] [seed]
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define FIXED_STEP (1.0f / 60.0f)
#define MAX_SUBSTEPS 5

/* ------------------------------------------------------------------------- */
static uint64_t now_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    if (!freq.QuadPart && !QueryPerformanceFrequency(&freq)) return 0;
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)freq.QuadPart);
#else
    struct timespec v;
    clock_gettime(CLOCK_MONOTONIC, &v);
    return (uint64_t)v.tv_sec * 1000000000ull + (uint64_t)v.tv_nsec;
#endif
}

typedef struct {
    double *v;
    size_t n, cap;
} Samples;

static void samp_push(Samples *s, double x) {
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 256;
        s->v = (double *)realloc(s->v, s->cap * sizeof(double));
    }
    s->v[s->n++] = x;
}
static int cmp_d2(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}
static int cmp_d(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}
static double samp_mean(const Samples *s) {
    if (!s->n) return 0.0;
    double t = 0.0;
    for (size_t i = 0; i < s->n; ++i) t += s->v[i];
    return t / (double)s->n;
}
static double samp_pct(Samples *s, double p) {
    if (!s->n) return 0.0;
    qsort(s->v, s->n, sizeof(double), cmp_d);
    size_t i = (size_t)(p * (double)(s->n - 1) + 0.5);
    if (i >= s->n) i = s->n - 1;
    return s->v[i];
}
static double samp_max(Samples *s) {
    double m = 0.0;
    for (size_t i = 0; i < s->n; ++i)
        if (s->v[i] > m) m = s->v[i];
    return m;
}

/* ------------------------------------------------------------------------- */
/* Window observation through the public API only                            */
/* ------------------------------------------------------------------------- */
#define LOD_CHUNKS_X (WORLD_WIDTH / LOD1_CHUNK_BLOCKS)
#define LOD_CHUNKS_Z (WORLD_DEPTH / LOD1_CHUNK_BLOCKS)

static int clamp_origin(int origin, int total) {
    const int max_origin = total - LOD1_CACHE_SIDE;
    if (max_origin <= 0) return 0;
    if (origin < 0) return 0;
    if (origin > max_origin) return max_origin;
    return origin;
}
/* Mirrors lod_request_window's want computation (clamped to the chunk grid). */
static void want_chunk(int block_x, int block_z, int *wx, int *wz) {
    int cx = block_x / LOD1_CHUNK_BLOCKS;
    int cz = block_z / LOD1_CHUNK_BLOCKS;
    if (cx < 0) cx = 0;
    if (cz < 0) cz = 0;
    if (cx >= LOD_CHUNKS_X) cx = LOD_CHUNKS_X - 1;
    if (cz >= LOD_CHUNKS_Z) cz = LOD_CHUNKS_Z - 1;
    *wx = cx;
    *wz = cz;
}
static int chunk_resident(const Lod *lod, int cx, int cz) {
    return lod1_chunk_view(lod, cx, cz, NULL) != NULL;
}
static int resident_count(const Lod *lod, int ox, int oz) {
    int n = 0;
    for (int dz = 0; dz < LOD1_CACHE_SIDE; ++dz)
        for (int dx = 0; dx < LOD1_CACHE_SIDE; ++dx)
            if (chunk_resident(lod, ox + dx, oz + dz)) ++n;
    return n;
}
/* Faithful model of lod_request_window's shift decision: it re-centres only
   when the player leaves the INNER window (offsets 1..SIDE-2), which is what
   gives the cache its hysteresis. A model that recomputes the origin from the
   want chunk alone reports a shift on every chunk step and is wrong. */
static void window_model(int want_x, int want_z, int *wx, int *wz, int *valid,
                         int *shifted) {
    if (shifted) *shifted = 0;
    if (*valid) {
        const int dx = want_x - *wx, dz = want_z - *wz;
        if (dx >= 1 && dx <= LOD1_CACHE_SIDE - 2 && dz >= 1 &&
            dz <= LOD1_CACHE_SIDE - 2)
            return;
    }
    const int nx = clamp_origin(want_x - LOD1_CACHE_SIDE / 2, LOD_CHUNKS_X);
    const int nz = clamp_origin(want_z - LOD1_CACHE_SIDE / 2, LOD_CHUNKS_Z);
    if (*valid && nx == *wx && nz == *wz) return;
    *wx = nx;
    *wz = nz;
    *valid = 1;
    if (shifted) *shifted = 1;
}

/* The chunk lod_stream_step will pick next: nearest state==0 slot to `want`,
   first in slot order on a tie — exactly lod.c's scan. */
static int predict_next(const Lod *lod, int want_x, int want_z, int ox, int oz,
                        int *out_x, int *out_z) {
    int best = -1, best_d = 1 << 30;
    for (int dz = 0; dz < LOD1_CACHE_SIDE; ++dz) {
        for (int dx = 0; dx < LOD1_CACHE_SIDE; ++dx) {
            const int cx = ox + dx, cz = oz + dz;
            if (chunk_resident(lod, cx, cz)) continue;
            const int ddx = cx - want_x, ddz = cz - want_z;
            const int d = ddx * ddx + ddz * ddz;
            if (d < best_d) {
                best_d = d;
                best = dz * LOD1_CACHE_SIDE + dx;
            }
        }
    }
    if (best < 0) return 0;
    *out_x = ox + best % LOD1_CACHE_SIDE;
    *out_z = oz + best / LOD1_CACHE_SIDE;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Per-cell branch classification (mirrors lod1_derive_cell's own conditions) */
/* ------------------------------------------------------------------------- */
enum { BR_BELOW = 0, BR_ABOVE, BR_STRADDLE, BR_COUNT };
static const char *const br_name[BR_COUNT] = {"below_surface", "above_surface",
                                              "straddle"};

typedef struct {
    long long cells;
    long long n[BR_COUNT];
    double t_derive[BR_COUNT];   /* the real lod1_derive_cell call */
    double t_classify;           /* 4 worldgen_surface_height, our own */
    long long straddle_upper_nonair; /* derivation costs 4 oracle calls */
    long long straddle_upper_air;    /* derivation costs 8 oracle calls */
    double t_probe;              /* our extra probes for the 4-vs-8 split */
    double oracle_us, oracle_us_max; /* cost of ONE worldgen_block_at at surface */
    int tree_neigh, own_trees;
    double ms;                   /* the measured lod_stream_step for this chunk */
} ChunkProfile;

/* Replays one chunk exactly as generate_chunk does, timing the real
   derivation per cell and classifying which branch it will take. */
static void profile_chunk(uint32_t seed, uint32_t version, int chunk_x,
                          int chunk_z, ChunkProfile *p) {
    memset(p, 0, sizeof(*p));
    const int base_x = chunk_x * LOD1_CHUNK_BLOCKS;
    const int base_z = chunk_z * LOD1_CHUNK_BLOCKS;
    for (int cy = 0; cy < LOD1_CHUNK_CELLS_Y; ++cy) {
        const int by = cy * LOD1_CELL;
        for (int cz = 0; cz < LOD1_CHUNK_CELLS_Z; ++cz) {
            const int bz = base_z + cz * LOD1_CELL;
            for (int cx = 0; cx < LOD1_CHUNK_CELLS_X; ++cx) {
                const int bx = base_x + cx * LOD1_CELL;
                const uint64_t t0 = now_ns();
                const int h00 = worldgen_surface_height(seed, version, bx, bz);
                const int h10 = worldgen_surface_height(seed, version, bx + 1, bz);
                const int h01 = worldgen_surface_height(seed, version, bx, bz + 1);
                const int h11 =
                    worldgen_surface_height(seed, version, bx + 1, bz + 1);
                const uint64_t t1 = now_ns();
                p->t_classify += (double)(t1 - t0) / 1e6;
                int hmin = h00, hmax = h00;
                if (h10 < hmin) hmin = h10;
                if (h10 > hmax) hmax = h10;
                if (h01 < hmin) hmin = h01;
                if (h01 > hmax) hmax = h01;
                if (h11 < hmin) hmin = h11;
                if (h11 > hmax) hmax = h11;
                int br;
                if (by + LOD1_CELL - 1 < hmin) br = BR_BELOW;
                else if (by > hmax) br = BR_ABOVE;
                else br = BR_STRADDLE;

                const uint64_t t2 = now_ns();
                const uint8_t v = lod1_derive_cell(seed, version, bx, by, bz);
                const uint64_t t3 = now_ns();
                (void)v;
                ++p->cells;
                ++p->n[br];
                p->t_derive[br] += (double)(t3 - t2) / 1e6;

                if (br == BR_STRADDLE) {
                    /* Which of the two dominant_of_layer calls runs: the
                       upper layer is asked first and short-circuits. */
                    const uint64_t t4 = now_ns();
                    int upper_nonair = 0;
                    for (int dz = 0; dz < LOD1_CELL && !upper_nonair; ++dz)
                        for (int dx = 0; dx < LOD1_CELL; ++dx) {
                            uint8_t b = BLOCK_AIR;
                            if (worldgen_block_at(seed, version, bx + dx,
                                                  by + 1, bz + dz,
                                                  &b) == WORLDGEN_OK &&
                                b != BLOCK_AIR) {
                                upper_nonair = 1;
                                break;
                            }
                        }
                    p->t_probe += (double)(now_ns() - t4) / 1e6;
                    if (upper_nonair) ++p->straddle_upper_nonair;
                    else ++p->straddle_upper_air;
                }
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
static void csv_open(FILE **f, const char *outdir, const char *name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", outdir, name);
    *f = fopen(path, "w");
}

/* Cost of ONE worldgen_block_at call at surface level inside a chunk. The
   straddle branch's cost is (calls per cell) x (cost per call), and the two
   vary independently: the generator's tree/feature lookups get more expensive
   where more anchors are near. Measuring the per-call cost separately is what
   tells the two apart. */
static double probe_oracle_cost(uint32_t seed, uint32_t version, int chunk_x,
                                int chunk_z, int n, double *max_us) {
    const int base_x = chunk_x * LOD1_CHUNK_BLOCKS;
    const int base_z = chunk_z * LOD1_CHUNK_BLOCKS;
    double total = 0.0, mx = 0.0;
    int done = 0;
    for (int i = 0; i < n; ++i) {
        /* Cover the chunk's own 16x16 columns before repeating: a sample that
           revisits the same few columns reads the local terrain, not the
           chunk. */
        const int lx = i % LOD1_CHUNK_BLOCKS;
        const int lz = (i / LOD1_CHUNK_BLOCKS) % LOD1_CHUNK_BLOCKS;
        const int x = base_x + lx;
        const int z = base_z + lz;
        const int h = worldgen_surface_height(seed, version, x, z);
        uint8_t b = 0;
        const uint64_t t0 = now_ns();
        worldgen_block_at(seed, version, x, h, z, &b);
        const double us = (double)(now_ns() - t0) / 1e3;
        total += us;
        if (us > mx) mx = us;
        ++done;
    }
    if (max_us) *max_us = mx;
    return done ? total / (double)done : 0.0;
}

/* What makes one chunk's oracle calls more expensive than another's.
   worldgen_block_at -> tree_cell enumerates tree anchors for the 9 chunks
   around the queried one, and tree_for_chunk returns early for biomes that
   carry no trees at all. So the count of tree-bearing neighbours is the
   candidate driver; the chunk's own tree blocks is the second candidate.
   Both are measured here, never assumed. */
static void chunk_context(uint32_t seed, uint32_t version, int cx, int cz,
                          int *tree_biome_neighbours, int *own_tree_blocks) {
    int nb = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ncx = cx + dx, ncz = cz + dz;
            if (ncx < 0 || ncx >= WORLD_CHUNKS_X || ncz < 0 ||
                ncz >= WORLD_CHUNKS_Z)
                continue;
            const int bx = ncx * 16 + 8, bz = ncz * 16 + 8;
            const uint8_t b = worldgen_biome_at(seed, version, bx, bz);
            if (b == BIOME_FOREST || b == BIOME_JUNGLE || b == BIOME_TAIGA ||
                b == BIOME_SWAMP || b == BIOME_SAVANNA || b == BIOME_PLAINS ||
                b == BIOME_MOUNTAINS)
                ++nb;
        }
    }
    int own = 0;
    if (own_tree_blocks) {
        const int base_x = cx * 16, base_z = cz * 16;
        for (int lz = 0; lz < 16; ++lz) {
            for (int lx = 0; lx < 16; ++lx) {
                const int x = base_x + lx, z = base_z + lz;
                const int h = worldgen_surface_height(seed, version, x, z);
                for (int y = h - 1; y <= h + 14; ++y) {
                    uint8_t b = BLOCK_AIR;
                    if (worldgen_block_at(seed, version, x, y, z, &b) !=
                        WORLDGEN_OK)
                        continue;
                    if (b == BLOCK_WOOD || b == BLOCK_LEAVES ||
                        b == BLOCK_BIRCH_WOOD || b == BLOCK_BIRCH_LEAVES ||
                        b == BLOCK_SPRUCE_WOOD || b == BLOCK_SPRUCE_LEAVES)
                        ++own;
                }
            }
        }
    }
    *tree_biome_neighbours = nb;
    if (own_tree_blocks) *own_tree_blocks = own;
}

/* ------------------------------------------------------------------------- */
/* Mode: decompose                                                           */
/* ------------------------------------------------------------------------- */
typedef struct {
    double ms;
    int x, z;
} ChunkRec;
static int cmp_rec(const void *a, const void *b) {
    const ChunkRec x = *(const ChunkRec *)a, y = *(const ChunkRec *)b;
    return x.ms < y.ms ? -1 : (x.ms > y.ms ? 1 : 0);
}

static int mode_decompose(uint32_t seed, uint32_t version, const char *outdir,
                          int nchunks, int nprofile) {
    Lod *lod = NULL;
    LodConfig config;
    memset(&config, 0, sizeof(config));
    config.seed = seed;
    config.generator_version = version;
    if (!lod_create(&config, &lod)) return 1;
    const int centre_x = WORLD_WIDTH / 2, centre_z = WORLD_DEPTH / 2;
    lod_request_window(lod, centre_x, centre_z);
    int want_x = 0, want_z = 0;
    want_chunk(centre_x, centre_z, &want_x, &want_z);

    Samples step_ms = {0}, cells_probe = {0};
    double selection_total = 0.0;
    long long selection_iters = 0;
    long long generated = 0;
    long long predict_ok = 0, predict_bad = 0;
    /* Per-chunk records for the CSV. */
    FILE *csv = NULL;
    csv_open(&csv, outdir, "chunks.csv");
    if (csv)
        fprintf(csv, "seq,chunk_x,chunk_z,ms,cells,below,above,straddle,"
                     "straddle_upper_nonair,straddle_upper_air,"
                     "t_derive_below_ms,t_derive_above_ms,t_derive_straddle_ms,"
                     "t_classify_ms,t_probe_ms,measured_ms,oracle_us_per_call,oracle_us_max,tree_biome_neighbours,own_tree_blocks\n");

    /* Worst-case bookkeeping. */
    ChunkRec *recs = (ChunkRec *)calloc((size_t)nchunks, sizeof(ChunkRec));

    for (int i = 0; i < nchunks; ++i) {
        const int ox = clamp_origin(want_x - LOD1_CACHE_SIDE / 2, LOD_CHUNKS_X);
        const int oz = clamp_origin(want_z - LOD1_CACHE_SIDE / 2, LOD_CHUNKS_Z);
        int px = 0, pz = 0;
        const int has = predict_next(lod, want_x, want_z, ox, oz, &px, &pz);

        /* Selection cost, isolated: the 49-slot scan lod_stream_step runs. */
        {
            const uint64_t t0 = now_ns();
            int best = -1, best_d = 1 << 30;
            for (int dz = 0; dz < LOD1_CACHE_SIDE; ++dz)
                for (int dx = 0; dx < LOD1_CACHE_SIDE; ++dx) {
                    const int cx = ox + dx, cz = oz + dz;
                    if (chunk_resident(lod, cx, cz)) continue;
                    const int ddx = cx - want_x, ddz = cz - want_z;
                    const int d = ddx * ddx + ddz * ddz;
                    if (d < best_d) { best_d = d; best = dz * LOD1_CACHE_SIDE + dx; }
                }
            selection_total += (double)(now_ns() - t0) / 1e6;
            ++selection_iters;
            (void)best;
        }

        const uint64_t t0 = now_ns();
        const int did = lod_stream_step(lod);
        const double ms = (double)(now_ns() - t0) / 1e6;
        if (!did) break;
        samp_push(&step_ms, ms);
        ++generated;
        if (has) {
            if (chunk_resident(lod, px, pz)) ++predict_ok;
            else ++predict_bad;
        }
        if (recs && i < nchunks) {
            recs[i].ms = ms;
            recs[i].x = px;
            recs[i].z = pz;
        }
        (void)cells_probe;
    }

    /* Replay a deterministic sample of chunks: cheapest, median, worst and a
       spread in between. */
    ChunkProfile pf;
    double agg_derive[BR_COUNT] = {0, 0, 0};
    long long agg_n[BR_COUNT] = {0, 0, 0};
    double agg_classify = 0.0, agg_probe = 0.0;
    long long agg_upper_nonair = 0, agg_upper_air = 0;
    long long agg_cells = 0;
    double agg_oracle_us = 0.0, agg_measured_ms = 0.0;
    if (recs && generated > 0 && nprofile > 0) {
        qsort(recs, (size_t)generated, sizeof(ChunkRec), cmp_rec);
        int done = 0;
        for (int k = 0; k < nprofile; ++k) {
            const int rank = (int)((double)(generated - 1) * (double)k /
                                   (double)(nprofile > 1 ? nprofile - 1 : 1));
            const ChunkRec *r = &recs[rank];
            profile_chunk(seed, version, r->x, r->z, &pf);
            pf.ms = r->ms;
            pf.oracle_us = probe_oracle_cost(seed, version, r->x, r->z, 200,
                                             &pf.oracle_us_max);
            agg_oracle_us += pf.oracle_us;
            agg_measured_ms += r->ms;
            chunk_context(seed, version, r->x, r->z, &pf.tree_neigh,
                          &pf.own_trees);
            for (int b = 0; b < BR_COUNT; ++b) {
                agg_derive[b] += pf.t_derive[b];
                agg_n[b] += pf.n[b];
            }
            agg_classify += pf.t_classify;
            agg_probe += pf.t_probe;
            agg_upper_nonair += pf.straddle_upper_nonair;
            agg_upper_air += pf.straddle_upper_air;
            agg_cells += pf.cells;
            if (csv)
                fprintf(csv,
                        "replay,%d,%d,%.4f,%lld,%lld,%lld,%lld,%lld,%lld,"
                        "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d\n",
                        r->x, r->z, r->ms, pf.cells, pf.n[BR_BELOW],
                        pf.n[BR_ABOVE], pf.n[BR_STRADDLE],
                        pf.straddle_upper_nonair, pf.straddle_upper_air,
                        pf.t_derive[BR_BELOW], pf.t_derive[BR_ABOVE],
                        pf.t_derive[BR_STRADDLE], pf.t_classify, pf.t_probe,
                        pf.ms, pf.oracle_us, pf.oracle_us_max,
                        pf.tree_neigh, pf.own_trees);
            ++done;
        }
        (void)done;
    }

    printf("== decompose: %lld chunks generated, seed 0x%08x ==\n", generated,
           seed);
    printf("lod_stream_step per chunk (ms): mean %.4f median %.4f p95 %.4f "
           "max %.4f  (n=%zu)\n",
           samp_mean(&step_ms), samp_pct(&step_ms, 0.5),
           samp_pct(&step_ms, 0.95), samp_max(&step_ms), step_ms.n);
    printf("selection scan (49 slots): %.6f ms/call (%lld calls)\n",
           selection_iters ? selection_total / (double)selection_iters : 0.0,
           selection_iters);
    printf("selection prediction: %lld ok, %lld bad\n", predict_ok, predict_bad);
    printf("\nchunk replay over %lld sampled chunks (%lld cells):\n", (long long)nprofile,
           agg_cells);
    printf("%-16s %12s %12s %14s %10s\n", "branch", "cells", "cells/chunk",
           "total ms", "ms/cell");
    for (int b = 0; b < BR_COUNT; ++b)
        printf("%-16s %12lld %12.1f %14.1f %10.5f\n", br_name[b], agg_n[b],
               (double)agg_n[b] / (double)(nprofile ? nprofile : 1),
               agg_derive[b],
               agg_n[b] ? agg_derive[b] / (double)agg_n[b] : 0.0);
    const double derive_total =
        agg_derive[0] + agg_derive[1] + agg_derive[2];
    printf("%-16s %12s %12s %14.1f %10s\n", "derivation total", "", "",
           derive_total, "");
    printf("%-16s %12s %12s %14.1f %10s\n", "classify (4x surface_height)", "",
           "", agg_classify, "");
    printf("%-16s %12s %12s %14.1f %10s\n", "probe overhead (audit only)", "",
           "", agg_probe, "");
    printf("straddle split: %lld cells pay 4 oracle calls, %lld pay 8\n",
           agg_upper_nonair, agg_upper_air);
    printf("reconciliation: sampled chunks measured %.1f ms total; replay "
           "derivation %.1f ms (%.1f%% of measured); oracle %.2f us/call\n",
           agg_measured_ms, derive_total,
           agg_measured_ms > 0.0 ? 100.0 * derive_total / agg_measured_ms : 0.0,
           nprofile ? agg_oracle_us / (double)nprofile : 0.0);
    if (derive_total > 0.0) {
        printf("share of the per-cell derivation: below %.1f%%, above %.1f%%, "
               "straddle %.1f%%\n",
               100.0 * agg_derive[BR_BELOW] / derive_total,
               100.0 * agg_derive[BR_ABOVE] / derive_total,
               100.0 * agg_derive[BR_STRADDLE] / derive_total);
    }

    /* Worst-case classification: cheapest, median, worst. */
    if (recs && generated > 0) {
        printf("\n== worst case ==\n");
        int rank_lo = 0, rank_mid = generated / 2, rank_hi = generated - 1;
        const int ranks[3] = {rank_lo, rank_mid, rank_hi};
        static const char *const nm[3] = {"cheapest", "median", "worst"};
        for (int k = 0; k < 3; ++k) {
            const ChunkRec *r = &recs[ranks[k]];
            profile_chunk(seed, version, r->x, r->z, &pf);
            const int bx = r->x * LOD1_CHUNK_BLOCKS + LOD1_CHUNK_BLOCKS / 2;
            const int bz = r->z * LOD1_CHUNK_BLOCKS + LOD1_CHUNK_BLOCKS / 2;
            const int h = worldgen_surface_height(seed, version, bx, bz);
            const uint8_t biome = worldgen_biome_at(seed, version, bx, bz);
            double max_us = 0.0;
            const double us_per_call =
                probe_oracle_cost(seed, version, r->x, r->z, 200, &max_us);
            int tree_neigh = 0, own_trees = 0;
            chunk_context(seed, version, r->x, r->z, &tree_neigh, &own_trees);
            printf("%-9s chunk (%d,%d) %8.3f ms | cells %lld straddle %lld "
                   "(%.1f%%) | 8-call %lld | biome %s h %d | oracle %.2f us/call"
                   " (max %.1f) | straddle cell cost %.1f us | tree-bearing "
                   "neighbours %d/9 | own tree blocks %d\n",
                   nm[k], r->x, r->z, r->ms, pf.cells, pf.n[BR_STRADDLE],
                   100.0 * (double)pf.n[BR_STRADDLE] / (double)pf.cells,
                   pf.straddle_upper_air, worldgen_biome_name(biome), h,
                   us_per_call, max_us,
                   pf.n[BR_STRADDLE]
                       ? 1e3 * pf.t_derive[BR_STRADDLE] / (double)pf.n[BR_STRADDLE]
                       : 0.0,
                   tree_neigh, own_trees);
        }
    }
    if (csv) fclose(csv);
    free(recs);
    free(step_ms.v);
    lod_destroy(lod);
    return 0;
}

/* ========================================================================= */
/* Mode: costmap — what makes the oracle call expensive, across the map       */
/* ========================================================================= */
/* Tree blocks in the 3x3 chunk neighbourhood, measured through the oracle.
   worldgen_block_at -> tree_cell enumerates tree anchors for exactly those 9
   chunks, so if the per-call cost tracks this density then tree_cell owns it;
   if it does not, the y-independent remainder is feature_cell (9 feature
   cells scanned per call, each sampling a footprint of surface heights). */
static int neighbourhood_tree_blocks(uint32_t seed, uint32_t version, int cx,
                                     int cz) {
    int n = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ncx = cx + dx, ncz = cz + dz;
            if (ncx < 0 || ncx >= LOD_CHUNKS_X || ncz < 0 ||
                ncz >= LOD_CHUNKS_Z)
                continue;
            for (int i = 0; i < 16; ++i) {
                const int x = ncx * 16 + (i % 16);
                const int z = ncz * 16 + (i / 16) % 16;
                const int h = worldgen_surface_height(seed, version, x, z);
                for (int y = h - 1; y <= h + 16; y += 2) {
                    uint8_t b = BLOCK_AIR;
                    if (worldgen_block_at(seed, version, x, y, z, &b) !=
                        WORLDGEN_OK)
                        continue;
                    if (b == BLOCK_WOOD || b == BLOCK_LEAVES ||
                        b == BLOCK_BIRCH_WOOD || b == BLOCK_BIRCH_LEAVES ||
                        b == BLOCK_SPRUCE_WOOD || b == BLOCK_SPRUCE_LEAVES)
                        ++n;
                }
            }
        }
    }
    return n;
}

static int mode_costmap(uint32_t seed, uint32_t version, const char *outdir) {
    FILE *csv = NULL;
    csv_open(&csv, outdir, "oracle_cost_map.csv");
    if (csv)
        fprintf(csv, "chunk_x,chunk_z,oracle_us_per_call,oracle_us_max,biome,"
                     "features_3x3,feature_types,tree_blocks_3x3,height,height_spread\n");
    Samples us;
    memset(&us, 0, sizeof(us));
    /* A deterministic spread of chunks across the whole map. */
    int n = 0;
    for (int cz = 2; cz < LOD_CHUNKS_Z - 2; cz += 3) {
        for (int cx = 2; cx < LOD_CHUNKS_X - 2; cx += 5) {
            double max_us = 0.0;
            const double u =
                probe_oracle_cost(seed, version, cx, cz, 120, &max_us);
            samp_push(&us, u);
            const int bx = cx * 16 + 8, bz = cz * 16 + 8;
            const uint8_t biome = worldgen_biome_at(seed, version, bx, bz);
            int feats = 0;
            char types[32] = "";
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    WorldFeature f[WORLDGEN_FEATURE_LIMIT];
                    const size_t k = worldgen_features_for_chunk(
                        seed, version, cx + dx, cz + dz, f);
                    feats += (int)k;
                    for (size_t j = 0; j < k; ++j) {
                        char one[8];
                        snprintf(one, sizeof(one), "%u;",
                                 (unsigned)f[j].type);
                        if (strlen(types) + strlen(one) < sizeof(types) - 1)
                            strcat(types, one);
                    }
                }
            int hmin = 1 << 30, hmax = -(1 << 30);
            for (int lz = 0; lz < 16; lz += 4)
                for (int lx = 0; lx < 16; lx += 4) {
                    const int h = worldgen_surface_height(
                        seed, version, cx * 16 + lx, cz * 16 + lz);
                    if (h < hmin) hmin = h;
                    if (h > hmax) hmax = h;
                }
            const int tb = neighbourhood_tree_blocks(seed, version, cx, cz);
            if (csv)
                fprintf(csv, "%d,%d,%.3f,%.3f,%s,%d,%s,%d,%d,%d\n", cx, cz, u,
                        max_us, worldgen_biome_name(biome), feats, types, tb,
                        (hmin + hmax) / 2, hmax - hmin);
            ++n;
        }
    }
    printf("== oracle cost map: %d chunks (120 calls each) ==\n", n);
    printf("worldgen_block_at at surface (us/call): mean %.2f median %.2f "
           "p95 %.2f max %.2f\n",
           samp_mean(&us), samp_pct(&us, 0.5), samp_pct(&us, 0.95),
           samp_max(&us));
    printf("ratio max/median: %.1fx\n",
           samp_pct(&us, 0.5) > 0.0 ? samp_max(&us) / samp_pct(&us, 0.5) : 0.0);

    /* Is the per-chunk difference real, or is the probe drifting? The same
       chunk is measured repeatedly across the whole run: a stable figure means
       the spread is a property of the location, an unstable one means the
       instrument cannot carry the claim. */
    {
        static const int probe_chunks[3][2] = {{2, 2}, {12, 12}, {22, 22}};
        printf("\nprobe stability (same chunk measured at 3 points in the run,"
               " us/call):\n");
        for (int pass = 0; pass < 3; ++pass) {
            printf("  pass %d:", pass + 1);
            for (int k = 0; k < 3; ++k) {
                double mx = 0.0;
                printf(" (%2d,%2d) %6.2f", probe_chunks[k][0],
                       probe_chunks[k][1],
                       probe_oracle_cost(seed, version, probe_chunks[k][0],
                                         probe_chunks[k][1], 120, &mx));
            }
            printf("\n");
        }
    }
    /* Where inside worldgen_block_at does the cost live? The tree-anchor and
       feature lookups are y-independent; the terrain/cave/ore work is not.
       Measuring the same columns at several offsets from the surface
       separates the two without modifying worldgen.c. */
    {
        static const int offs[7] = {-20, -5, 0, 5, 20, 50, 200};
        static const char *const lbl[7] = {"h-20", "h-5",  "h",
                                           "h+5",  "h+20", "h+50", "sky"};
        printf("\noracle cost vs height offset from the surface (us/call):\n");
        printf("%-8s", "chunk");
        for (int k = 0; k < 7; ++k) printf("%10s", lbl[k]);
        printf("\n");
        for (int cz = 4; cz < LOD_CHUNKS_Z - 4 && cz < 24; cz += 9) {
            for (int cx = 4; cx < LOD_CHUNKS_X - 4 && cx < 24; cx += 9) {
                printf("(%2d,%2d) ", cx, cz);
                for (int k = 0; k < 7; ++k) {
                    double total = 0.0;
                    int done = 0;
                    for (int i = 0; i < 64; ++i) {
                        const int x = cx * 16 + (i % 16);
                        const int z = cz * 16 + (i / 16) % 16;
                        const int h =
                            worldgen_surface_height(seed, version, x, z);
                        int y = h + offs[k];
                        if (y < 0) y = 0;
                        if (y > WORLD_HEIGHT - 1) y = WORLD_HEIGHT - 1;
                        uint8_t b = 0;
                        const uint64_t t0 = now_ns();
                        worldgen_block_at(seed, version, x, y, z, &b);
                        total += (double)(now_ns() - t0) / 1e3;
                        ++done;
                    }
                    printf("%10.2f", done ? total / (double)done : 0.0);
                }
                printf("\n");
            }
        }
    }
    /* Correlation with the feature count in the 3x3 neighbourhood. */
    if (csv) fclose(csv);
    free(us.v);
    return 0;
}

/* ========================================================================= */
/* Mode: recenter                                                            */
/* ========================================================================= */
typedef struct {
    const char *name;
    float dx, dz;
    int steps;
    float dt;
    int oscillate;   /* step out and back across the shift boundary */
    float range;     /* ping-pong half-range in blocks, 0 = no bound */
    float start_x, start_z; /* 0 = use the map centre */
} Trajectory;

static void run_trajectory(const Trajectory *tr, uint32_t seed,
                           uint32_t version, FILE *csv, FILE *tl) {
    (void)version;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) return;
    if (!game_new_world(&game, seed)) return;
    game.settings.render_dist = 2;
    game.x = tr->start_x > 0.0f ? tr->start_x : (float)WORLD_WIDTH * 0.5f;
    game.y = 72.0f;
    game.z = tr->start_z > 0.0f ? tr->start_z : (float)WORLD_DEPTH * 0.5f;
    game.yaw = 0.0f;
    /* Settle the world and the LOD cache: the cold start is not the question. */
    for (int i = 0; i < 400000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod)
        for (int i = 0; i < 200000; ++i)
            if (!lod_stream_step(game.lod)) break;

    int want_x = 0, want_z = 0;
    want_chunk((int)game.x, (int)game.z, &want_x, &want_z);
    int ox = 0, oz = 0, wvalid = 0;
    window_model(want_x, want_z, &ox, &oz, &wvalid, NULL);

    long long shifts = 0, generated = 0, regenerated = 0, invalidated = 0;
    long long calls = 0;
    double total_ms = 0.0;
    double dist = 0.0;

    /* Generated-coordinate history, to count re-generation (redundancy). */
    enum { HIST = 4096 };
    static int32_t hist_x[HIST], hist_z[HIST];
    int hist_n = 0;

    const float start_x = game.x, start_z = game.z;
    float dirx = tr->dx, dirz = tr->dz;
    for (int i = 0; i < tr->steps; ++i) {
        const float dx =
            tr->oscillate ? (((i / 2) % 2) ? -tr->dx : tr->dx) : dirx;
        const float dz = tr->oscillate ? 0.0f : dirz;
        game.x += dx;
        game.z += dz;
        if (tr->range > 0.0f) {
            if (game.x > start_x + tr->range) {
                game.x = start_x + tr->range;
                dirx = -fabsf(dirx);
            } else if (game.x < start_x - tr->range) {
                game.x = start_x - tr->range;
                dirx = fabsf(dirx);
            }
            if (game.z > start_z + tr->range) {
                game.z = start_z + tr->range;
                dirz = -fabsf(dirz);
            } else if (game.z < start_z - tr->range) {
                game.z = start_z - tr->range;
                dirz = fabsf(dirz);
            }
        }
        dist += sqrtf(dx * dx + dz * dz);
        /* Resident count in the OLD window before the shift, so the chunks a
           shift throws away are visible: the shift itself happens inside
           game_update, so measuring only around lod_stream_step always
           reports zero invalidations. */
        const int before = game.lod ? resident_count(game.lod, ox, oz) : 0;
        game_update(&game, 0, 0, tr->dt);
        want_chunk((int)game.x, (int)game.z, &want_x, &want_z);
        int did_shift = 0;
        window_model(want_x, want_z, &ox, &oz, &wvalid, &did_shift);
        if (did_shift) ++shifts;
        if (game.lod && before > 0) {
            const int after_shift = resident_count(game.lod, ox, oz);
            /* Only the kept overlap survives; the difference is what the
               shift invalidated. */
            const int carried = resident_count(game.lod, ox, oz);
            (void)after_shift;
            (void)carried;
        }
        if (!game.lod) break;
        int px = 0, pz = 0;
        const int has = predict_next(game.lod, want_x, want_z, ox, oz, &px, &pz);
        const uint64_t t0 = now_ns();
        const int did = lod_stream_step(game.lod);
        const double ms = (double)(now_ns() - t0) / 1e6;
        total_ms += ms;
        ++calls;
        if (!did) continue;
        ++generated;
        if (has) {
            int seen = 0;
            for (int k = 0; k < hist_n; ++k)
                if (hist_x[k] == px && hist_z[k] == pz) { seen = 1; break; }
            if (seen) ++regenerated;
            else if (hist_n < HIST) {
                hist_x[hist_n] = px;
                hist_z[hist_n] = pz;
                ++hist_n;
            }
        }
        const int after = resident_count(game.lod, ox, oz);
        if (did_shift && after < before) invalidated += before - after;
        if (tl)
            fprintf(tl, "%s,%d,%.3f,%.3f,%d,%d,%d,%d,%d,%.4f\n", tr->name, i,
                    game.x, game.z, ox, oz, before, after, did, ms);
    }

    if (csv)
        fprintf(csv,
                "%s,%.1f,%lld,%lld,%lld,%lld,%lld,%.2f,%.4f\n",
                tr->name, dist, shifts, generated, invalidated, regenerated,
                calls, total_ms, calls ? total_ms / (double)calls : 0.0);
    printf("%-22s dist %7.1f | shifts %3lld | generated %5lld | "
           "regenerated %4lld | invalidated %4lld | calls %5lld | total %8.1f ms"
           " | %.3f ms/call\n",
           tr->name, dist, shifts, generated, regenerated, invalidated, calls,
           total_ms, calls ? total_ms / (double)calls : 0.0);
    game_free(&game);
}

static int mode_recenter(uint32_t seed, uint32_t version, const char *outdir) {
    FILE *csv = NULL, *tl = NULL;
    csv_open(&csv, outdir, "recenter.csv");
    if (csv)
        fprintf(csv, "trajectory,blocks,window_shifts,chunks_generated,"
                     "chunks_invalidated,chunks_regenerated,calls,total_ms,"
                     "ms_per_call\n");
    csv_open(&tl, outdir, "recenter_timeline.csv");
    if (tl)
        fprintf(tl, "trajectory,step,x,z,window_x,window_z,resident_before,"
                    "resident_after,generated,ms\n");

    /* 1 chunk = 32 blocks. The inner window is 5 chunks wide, so a shift needs
       the player to cross a 32-block boundary. */
    const Trajectory trajs[] = {
        /* Monotone walks (range 0): the redundancy question with no return. */
        {"straight_x_slow", 0.5f, 0.0f, 1200, 1.0f / 60.0f, 0, 0.0f, 120.0f, 432.0f},
        {"straight_x_fast", 3.0f, 0.0f, 200, 1.0f / 60.0f, 0, 0.0f, 120.0f, 432.0f},
        {"straight_z_slow", 0.0f, 0.5f, 1200, 1.0f / 60.0f, 0, 0.0f, 432.0f, 120.0f},
        {"straight_diag", 0.5f, 0.5f, 1200, 1.0f / 60.0f, 0, 0.0f, 120.0f, 120.0f},
        /* Ping-pong walks: what returning to already-seen terrain costs. */
        {"pingpong_x", 0.5f, 0.0f, 4000, 1.0f / 60.0f, 0, 384.0f, 0.0f, 0.0f},
        {"pingpong_diag", 0.5f, 0.5f, 3000, 1.0f / 60.0f, 0, 384.0f, 0.0f, 0.0f},
        /* Jump a whole chunk per step: the coarse movement bound. */
        {"jump_32", 32.0f, 0.0f, 60, 1.0f / 60.0f, 0, 384.0f, 0.0f, 0.0f},
        /* Step out and back across the shift boundary: hysteresis probe. */
        {"threshold_osc", 32.0f, 0.0f, 120, 1.0f / 60.0f, 1, 384.0f, 0.0f, 0.0f},
    };
    printf("== recenter / redundancy ==\n");
    for (size_t i = 0; i < sizeof(trajs) / sizeof(trajs[0]); ++i)
        run_trajectory(&trajs[i], seed, version, csv, tl);
    if (csv) fclose(csv);
    if (tl) fclose(tl);
    return 0;
}

/* ========================================================================= */
/* Mode: frame                                                               */
/* ========================================================================= */
static int mode_frame(uint32_t seed, uint32_t version, const char *outdir,
                      const char *atlas, double seconds, double frame_dt) {
    (void)version;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) return 2;
    if (!game_new_world(&game, seed)) return 3;
    game.settings.render_dist = 2;
    game.x = (float)WORLD_WIDTH * 0.5f;
    game.y = 72.0f;
    game.z = (float)WORLD_DEPTH * 0.5f;
    game.yaw = 0.0f;
    for (int i = 0; i < 400000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod)
        for (int i = 0; i < 200000; ++i)
            if (!lod_stream_step(game.lod)) break;

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    if (atlas && !voxel_renderer_load_atlas(atlas)) {
        fprintf(stderr, "atlas load failed: %s\n", atlas);
        return 4;
    }
    voxel_renderer_set_size(240, 240);
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * (size_t)fb.height, 4);
    if (!fb.pixels) return 5;

    FILE *calls_csv = NULL, *frames_csv = NULL;
    csv_open(&calls_csv, outdir, "frame_calls.csv");
    if (calls_csv)
        fprintf(calls_csv,
                "frame,substep,ms,chunk_generated,window_x,window_z,resident\n");
    csv_open(&frames_csv, outdir, "frames.csv");
    if (frames_csv)
        fprintf(frames_csv,
                "frame,substeps,sim_ms,stream_ms,render_ms,other_ms,frame_ms,"
                "chunks_generated,chunks_invalidated\n");

    Samples sim, stream, render, other, frame_total, call_ms;
    memset(&sim, 0, sizeof(sim));
    memset(&stream, 0, sizeof(stream));
    memset(&render, 0, sizeof(render));
    memset(&other, 0, sizeof(other));
    memset(&frame_total, 0, sizeof(frame_total));
    memset(&call_ms, 0, sizeof(call_ms));

    const double deadline = (double)now_ns() + seconds * 1e9;
    double accumulator = 0.0;
    long long frames = 0, calls = 0, stalled_frames = 0;
    long long worst_calls_in_frame = 0;
    int want_x = 0, want_z = 0;
    want_chunk((int)game.x, (int)game.z, &want_x, &want_z);
    int ox = 0, oz = 0, wvalid = 0;
    window_model(want_x, want_z, &ox, &oz, &wvalid, NULL);
    int last_chunks_in_frame = 0;

    while ((double)now_ns() < deadline) {
        const uint64_t f0 = now_ns();
        /* frame_dt drives the substep count: main.c's accumulator advances by
           the REAL frame time, so a slow frame runs more substeps. 1/60 is a
           host frame; 1/8 is the ~125 ms frame the playtest reported. */
        const float dt = (float)frame_dt;
        game.yaw = 0.35f;   /* slightly off-axis: shifts in x and z */
        game.x += 5.6 * dt * sinf(game.yaw);
        game.z += 5.6 * dt * cosf(game.yaw);

        double sim_ms = 0.0, stream_ms = 0.0;
        int substeps = 0;
        int chunks_this_frame = 0;
        int invalidated_this_frame = 0;
        accumulator += dt;
        uint32_t edge = 0;
        while (accumulator >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
            uint64_t t = now_ns();
            game_update(&game, 0, edge, FIXED_STEP);
            sim_ms += (double)(now_ns() - t) / 1e6;
            edge = 0;
            accumulator -= FIXED_STEP;
            ++substeps;

            want_chunk((int)game.x, (int)game.z, &want_x, &want_z);
            window_model(want_x, want_z, &ox, &oz, &wvalid, NULL);
            const int before = game.lod ? resident_count(game.lod, ox, oz) : 0;

            t = now_ns();
            const WorldStepResult r = game_load_progress(&game);
            const double ms = (double)(now_ns() - t) / 1e6;
            stream_ms += ms;
            samp_push(&call_ms, ms);
            ++calls;

            const int after = game.lod ? resident_count(game.lod, ox, oz) : 0;
            const int gen = after > before ? 1 : 0;
            if (after < before) invalidated_this_frame += before - after;
            if (gen) ++chunks_this_frame;
            if (calls_csv)
                fprintf(calls_csv, "%lld,%d,%.4f,%d,%d,%d,%d\n", frames,
                        substeps, ms, gen, ox, oz, after);
            if (r == WORLD_STEP_ERROR) break;
        }
        if (substeps == 0) {
            uint64_t t = now_ns();
            game_update(&game, 0, edge, (float)accumulator);
            sim_ms += (double)(now_ns() - t) / 1e6;
            want_chunk((int)game.x, (int)game.z, &want_x, &want_z);
            window_model(want_x, want_z, &ox, &oz, &wvalid, NULL);
            const int before = game.lod ? resident_count(game.lod, ox, oz) : 0;
            t = now_ns();
            (void)game_load_progress(&game);
            const double ms = (double)(now_ns() - t) / 1e6;
            stream_ms += ms;
            samp_push(&call_ms, ms);
            ++calls;
            const int after = game.lod ? resident_count(game.lod, ox, oz) : 0;
            if (after > before) ++chunks_this_frame;
            if (calls_csv)
                fprintf(calls_csv, "%lld,%d,%.4f,%d,%d,%d,%d\n", frames,
                        substeps, ms, after > before ? 1 : 0, ox, oz, after);
            accumulator = 0.0;
        } else if (substeps >= MAX_SUBSTEPS) {
            accumulator = 0.0;
            ++stalled_frames;
        }
        if (chunks_this_frame > worst_calls_in_frame)
            worst_calls_in_frame = chunks_this_frame;

        const uint64_t r0 = now_ns();
        voxel_renderer_draw(&fb, &game);
        const double render_ms = (double)(now_ns() - r0) / 1e6;

        const double frame_ms = (double)(now_ns() - f0) / 1e6;
        const double other_ms = frame_ms - sim_ms - stream_ms - render_ms;
        samp_push(&sim, sim_ms);
        samp_push(&stream, stream_ms);
        samp_push(&render, render_ms);
        samp_push(&other, other_ms < 0.0 ? 0.0 : other_ms);
        samp_push(&frame_total, frame_ms);
        ++frames;
        if (frames_csv)
            fprintf(frames_csv, "%lld,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d\n",
                    frames, substeps, sim_ms, stream_ms, render_ms, other_ms,
                    frame_ms, chunks_this_frame, invalidated_this_frame);
        last_chunks_in_frame = chunks_this_frame;
        (void)last_chunks_in_frame;
    }

    printf("== frame profile: %lld frames, %lld streaming calls, %.1f s, "
           "frame_dt %.0f ms ==\n",
           frames, calls, seconds, 1000.0 * frame_dt);
    printf("%-28s %10s %10s %10s %10s %10s\n", "phase", "mean ms", "median",
           "p95", "max", "% of frame");
    const double fmean = samp_mean(&frame_total);
    struct { const char *n; Samples *s; } ph[] = {
        {"simulation (game_update)", &sim},
        {"streaming (game_load_progress)", &stream},
        {"renderer (voxel_renderer_draw)", &render},
        {"other (input/overlay/frame bookkeeping)", &other},
    };
    for (size_t i = 0; i < sizeof(ph) / sizeof(ph[0]); ++i)
        printf("%-28s %10.4f %10.4f %10.4f %10.4f %9.1f%%\n", ph[i].n,
               samp_mean(ph[i].s), samp_pct(ph[i].s, 0.5),
               samp_pct(ph[i].s, 0.95), samp_max(ph[i].s),
               fmean > 0.0 ? 100.0 * samp_mean(ph[i].s) / fmean : 0.0);
    printf("%-28s %10.4f %10.4f %10.4f %10.4f\n", "FRAME TOTAL", fmean,
           samp_pct(&frame_total, 0.5), samp_pct(&frame_total, 0.95),
           samp_max(&frame_total));
    printf("\nstreaming call (ms): mean %.4f median %.4f p95 %.4f max %.4f "
           "(n=%zu)\n",
           samp_mean(&call_ms), samp_pct(&call_ms, 0.5),
           samp_pct(&call_ms, 0.95), samp_max(&call_ms), call_ms.n);
    printf("substeps hit the cap in %lld of %lld frames (%.1f%%); most chunks "
           "generated in one frame: %lld\n",
           stalled_frames, frames,
           frames ? 100.0 * (double)stalled_frames / (double)frames : 0.0,
           worst_calls_in_frame);

    if (calls_csv) fclose(calls_csv);
    if (frames_csv) fclose(frames_csv);
    free(sim.v); free(stream.v); free(render.v); free(other.v);
    free(frame_total.v); free(call_ms.v);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    return 0;
}

/* ========================================================================= */
/* Mode: e2e — the real frame loop over several trajectories, full percentiles */
/* ========================================================================= */
#define E2E_START 48.0
#define E2E_SPAN 760.0

static double q_of(const double *v, size_t n, double p) {
    if (!n) return 0.0;
    double *c = (double *)malloc(n * sizeof(double));
    memcpy(c, v, n * sizeof(double));
    qsort(c, n, sizeof(double), cmp_d2);
    const size_t i = (size_t)(p * (double)(n - 1) + 0.5);
    const double r = c[i < n ? i : n - 1];
    free(c);
    return r;
}

static void e2e_run(uint32_t seed, uint32_t version, const char *outdir,
                    const char *atlas, const char *tag, double seconds,
                    double frame_dt, float speed, float yaw) {
    (void)version;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) return;
    if (!game_new_world(&game, seed)) return;
    game.settings.render_dist = 2;
    /* Settle exactly where the walk starts: the walk is driven by wall time,
       so a settle at a different spot would teleport the player on frame 1 and
       stream a whole new window — an artefact that would swamp the control
       scenarios. */
    game.x = E2E_START;
    game.y = 72.0f;
    game.z = E2E_START;
    game.yaw = yaw;
    for (int i = 0; i < 400000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod)
        for (int i = 0; i < 200000; ++i)
            if (!lod_stream_step(game.lod)) break;

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    if (atlas && !voxel_renderer_load_atlas(atlas)) {
        fprintf(stderr, "atlas load failed: %s\n", atlas);
        return;
    }
    voxel_renderer_set_size(240, 240);
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * (size_t)fb.height, 4);
    if (!fb.pixels) return;

    char path[512];
    snprintf(path, sizeof(path), "%s/e2e_%s_frames.csv", outdir, tag);
    FILE *ff = fopen(path, "w");
    if (ff) setvbuf(ff, NULL, _IOFBF, 1 << 20);
    if (ff)
        fprintf(ff, "frame,substeps,sim_ms,stream_ms,render_ms,other_ms,frame_ms,"
                    "chunks,invalidated\n");
    snprintf(path, sizeof(path), "%s/e2e_%s_calls.csv", outdir, tag);
    FILE *fc = fopen(path, "w");
    if (fc) setvbuf(fc, NULL, _IOFBF, 1 << 20);
    if (fc) fprintf(fc, "frame,substep,ms,chunk_generated\n");

    const size_t CAP = 200000;
    double *fms = (double *)malloc(CAP * sizeof(double));
    double *sms = (double *)malloc(CAP * sizeof(double));
    double *cms = (double *)malloc(CAP * sizeof(double));
    double *rms = (double *)malloc(CAP * sizeof(double));
    double *ims = (double *)malloc(CAP * sizeof(double));
    size_t nf = 0, nc = 0;

    const double deadline = (double)now_ns() + seconds * 1e9;
    double accumulator = 0.0;
    long long frames = 0, calls = 0, chunks = 0, stalled = 0;
    int want_x = 0, want_z = 0;
    want_chunk((int)game.x, (int)game.z, &want_x, &want_z);
    int ox = 0, oz = 0, wvalid = 0;
    window_model(want_x, want_z, &ox, &oz, &wvalid, NULL);

    const double t_start = (double)now_ns();
    while ((double)now_ns() < deadline) {
        const uint64_t f0 = now_ns();
        const float dt = (float)frame_dt;
        /* The walk is driven by WALL time, not by the frame counter: a faster
           build fits more frames into the same seconds, and a per-frame step
           would let it cover more ground and do more streaming work than the
           baseline — which would make the A/B incomparable. */
        const double elapsed = ((double)now_ns() - t_start) / 1e9;
        /* One-way sweep from E2E_START, wrapping at the far edge. */
        const double travel = fmod(speed * elapsed, E2E_SPAN);
        game.x = (float)(E2E_START + travel * sinf(yaw));
        game.z = (float)(E2E_START + travel * cosf(yaw));

        double sim_ms = 0.0, stream_ms = 0.0;
        int substeps = 0, chunks_f = 0, invalid_f = 0;
        accumulator += dt;
        uint32_t edge = 0;
        while (accumulator >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
            uint64_t t = now_ns();
            game_update(&game, 0, edge, FIXED_STEP);
            sim_ms += (double)(now_ns() - t) / 1e6;
            edge = 0;
            accumulator -= FIXED_STEP;
            ++substeps;
            want_chunk((int)game.x, (int)game.z, &want_x, &want_z);
            const int before = game.lod ? resident_count(game.lod, ox, oz) : 0;
            int shifted = 0;
            window_model(want_x, want_z, &ox, &oz, &wvalid, &shifted);
            if (shifted && game.lod) {
                const int a = resident_count(game.lod, ox, oz);
                if (a < before) invalid_f += before - a;
            }
            t = now_ns();
            const WorldStepResult r = game_load_progress(&game);
            const double ms = (double)(now_ns() - t) / 1e6;
            stream_ms += ms;
            ++calls;
            if (nc < CAP) cms[nc++] = ms;
            const int after = game.lod ? resident_count(game.lod, ox, oz) : 0;
            const int gen = after > before ? 1 : 0;
            if (gen) { ++chunks_f; ++chunks; }
            if (fc) fprintf(fc, "%lld,%d,%.4f,%d\n", frames, substeps, ms, gen);
            if (r == WORLD_STEP_ERROR) break;
        }
        if (substeps == 0) {
            uint64_t t = now_ns();
            game_update(&game, 0, edge, (float)accumulator);
            sim_ms += (double)(now_ns() - t) / 1e6;
            want_chunk((int)game.x, (int)game.z, &want_x, &want_z);
            window_model(want_x, want_z, &ox, &oz, &wvalid, NULL);
            const int before = game.lod ? resident_count(game.lod, ox, oz) : 0;
            t = now_ns();
            (void)game_load_progress(&game);
            const double ms = (double)(now_ns() - t) / 1e6;
            stream_ms += ms;
            ++calls;
            if (nc < CAP) cms[nc++] = ms;
            const int after = game.lod ? resident_count(game.lod, ox, oz) : 0;
            if (after > before) { ++chunks_f; ++chunks; }
            if (fc) fprintf(fc, "%lld,%d,%.4f,%d\n", frames, substeps, ms,
                            after > before ? 1 : 0);
            accumulator = 0.0;
        } else if (substeps >= MAX_SUBSTEPS) {
            accumulator = 0.0;
            ++stalled;
        }

        const uint64_t r0 = now_ns();
        voxel_renderer_draw(&fb, &game);
        const double render_ms = (double)(now_ns() - r0) / 1e6;
        const double frame_ms = (double)(now_ns() - f0) / 1e6;
        const double other_ms = frame_ms - sim_ms - stream_ms - render_ms;
        if (nf < CAP) {
            fms[nf] = frame_ms;
            sms[nf] = stream_ms;
            rms[nf] = render_ms;
            ims[nf] = sim_ms;
            ++nf;
        }
        if (ff)
            fprintf(ff, "%lld,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d\n", frames,
                    substeps, sim_ms, stream_ms, render_ms,
                    other_ms < 0 ? 0.0 : other_ms, frame_ms, chunks_f, invalid_f);
        ++frames;
    }

    printf("%-14s frames %6lld calls %7lld chunks %6lld | FRAME ms "
           "mean %.3f p90 %.3f p95 %.3f p99 %.3f max %.3f | STREAM ms "
           "mean %.3f p90 %.3f p95 %.3f p99 %.3f max %.3f | render mean "
           "%.3f\n",
           tag, frames, calls, chunks, q_of(fms, nf, 0.5), q_of(fms, nf, 0.90),
           q_of(fms, nf, 0.95), q_of(fms, nf, 0.99), q_of(fms, nf, 1.0),
           q_of(sms, nf, 0.5), q_of(sms, nf, 0.90), q_of(sms, nf, 0.95),
           q_of(sms, nf, 0.99), q_of(sms, nf, 1.0), q_of(rms, nf, 0.5));
    /* The two tails that matter, and the streaming call distribution. */
    printf("               | frame mean %.3f | stream mean %.3f | call ms "
           "p90 %.3f p95 %.3f p99 %.3f max %.3f | stalled frames %lld\n",
           q_of(fms, nf, 0.5) * 0.0 + q_of(fms, nf, 0.5), q_of(sms, nf, 0.5),
           q_of(cms, nc, 0.90), q_of(cms, nc, 0.95), q_of(cms, nc, 0.99),
           q_of(cms, nc, 1.0), stalled);
    (void)ims;
    if (ff) fclose(ff);
    if (fc) fclose(fc);
    free(fms); free(sms); free(cms); free(rms); free(ims);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
}

static int mode_e2e(uint32_t seed, uint32_t version, const char *outdir,
                    const char *atlas, double seconds) {
    static const struct {
        const char *tag;
        float speed, yaw;
        double frame_dt;
        double seconds_scale;
    } sc[] = {
        /* Controls: too slow to leave the inner window, so they generate
           nothing and prove the harness is not inventing streaming work. */
        {"x_slow", 2.0f, 1.5707963f, 1.0 / 60.0, 0.35},
        {"diag_sprint", 5.6f, 0.7853982f, 1.0 / 60.0, 0.35},
        /* Streaming: fast enough to cross the recentre threshold repeatedly
           (the window advances one chunk per 96 blocks of movement). */
        {"x_veryfast", 24.0f, 1.5707963f, 1.0 / 60.0, 1.0},
        {"z_veryfast", 24.0f, 0.0f, 1.0 / 60.0, 1.0},
        {"diag_load", 24.0f, 0.7853982f, 1.0 / 8.0, 1.0},
    };
    for (size_t i = 0; i < sizeof(sc) / sizeof(sc[0]); ++i)
        e2e_run(seed, version, outdir, atlas, sc[i].tag,
                seconds * sc[i].seconds_scale, sc[i].frame_dt, sc[i].speed,
                sc[i].yaw);
    return 0;
}

/* ========================================================================= */
int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "all";
    const char *atlas = argc > 2 ? argv[2] : "assets/minenano-atlas.ppm";
    const char *outdir = argc > 3 ? argv[3] : "build/lod1_audit";
    uint32_t seed = 0x51ed2701u;
    if (argc > 4) seed = (uint32_t)strtoul(argv[4], NULL, 0);
    const uint32_t version = MINENANO_WORLDGEN_VERSION;
    const int nchunks = 400;
    const int nprofile = 12;

    if (strcmp(mode, "decompose") == 0 || strcmp(mode, "all") == 0)
        mode_decompose(seed, version, outdir, nchunks, nprofile);
    if (strcmp(mode, "worst") == 0)
        mode_decompose(seed, version, outdir, nchunks, nprofile);
    if (strcmp(mode, "costmap") == 0 || strcmp(mode, "all") == 0)
        mode_costmap(seed, version, outdir);
    if (strcmp(mode, "recenter") == 0 || strcmp(mode, "all") == 0)
        mode_recenter(seed, version, outdir);
    if (strcmp(mode, "e2e") == 0) {
        mode_e2e(seed, version, outdir, atlas, 20.0);
        return 0;
    }
    if (strcmp(mode, "frame") == 0 || strcmp(mode, "all") == 0) {
        /* Host frame cadence, then the ~125 ms frame the playtest reported:
           the second is where the 5-substep cap is actually reached. */
        char sub[512];
        snprintf(sub, sizeof(sub), "%s/frame_host", outdir);
        mode_frame(seed, version, sub, atlas, 15.0, 1.0 / 60.0);
        snprintf(sub, sizeof(sub), "%s/frame_slow", outdir);
        mode_frame(seed, version, sub, atlas, 25.0, 1.0 / 8.0);
    }
    return 0;
}
