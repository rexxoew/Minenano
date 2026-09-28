/* Internal cost decomposition of the worldgen oracle used by LOD1.
 *
 * Diagnostic only. The instrumentation lives in src/game/worldgen.c behind
 * `#ifdef MINENANO_WG_PROBE` and is compiled out of every shipping build; this
 * harness is the only thing that defines it. The probe counts and times, it
 * never reads or writes generator state, so the generated world is identical
 * with the probe on and off — which `neutral` mode proves by hashing.
 *
 * Measurement unit: ONE LOD1 chunk, derived exactly as lod.c's generate_chunk
 * does — 16,384 `lod1_derive_cell` calls. The probe's scope guard attributes
 * only the work done inside `worldgen_block_at`, so the 4 direct
 * `worldgen_surface_height` calls the derivation makes per cell are excluded
 * and the numbers describe the oracle itself.
 *
 * Modes:
 *   neutral     hash the oracle + a generated section (run in both builds)
 *   component   per-component table for a sample of chunks
 *   chunks      20 cheap + 20 median + 20 expensive chunks, per chunk
 *   y           the same columns at several offsets from the surface
 *   worst       cheap vs expensive autopsy for chunks with similar straddles
 *   all         everything, writing the CSVs
 *
 * Usage: wg_oracle_probe <mode> [outdir] [seed]
 */

#include "game.h"
#include "lod.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VERSION MINENANO_WORLDGEN_VERSION

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    if (!freq.QuadPart && !QueryPerformanceFrequency(&freq)) return 0;
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)freq.QuadPart);
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec v;
    clock_gettime(CLOCK_MONOTONIC, &v);
    return (uint64_t)v.tv_sec * 1000000000ull + (uint64_t)v.tv_nsec;
}
#endif

#ifdef MINENANO_WG_PROBE
void wg_probe_reset(void);
void wg_probe_set_timing(int on);
void wg_probe_set_mask(unsigned long long mask);
unsigned long long wg_probe_bit(int c);
unsigned long long wg_probe_ffc_get(int which);
unsigned long long wg_probe_ctx_bytes(void);
void wg_probe_set_cache_mode(int mode);
unsigned long long wg_probe_oracle_count(void);
unsigned long long wg_probe_oracle_total_ns(void);
unsigned long long wg_probe_oracle_timed(void);
int wg_probe_count(void);
int wg_probe_index(const char *name);
unsigned long long wg_probe_calls(int c);
unsigned long long wg_probe_early(int c);
unsigned long long wg_probe_total_ns(int c);
unsigned long long wg_probe_max_ns(int c);
double wg_probe_pct(int c, double p);
const char *wg_probe_name(int c);
#else
#define wg_probe_reset() ((void)0)
#define wg_probe_set_timing(x) ((void)0)
#define wg_probe_set_mask(m) ((void)0)
#define wg_probe_bit(c) 0ull
#define wg_probe_ffc_get(w) 0ull
#define wg_probe_ctx_bytes() 0ull
#define wg_probe_set_cache_mode(m) ((void)0)
#define wg_probe_oracle_count() 0ull
#define wg_probe_oracle_total_ns() 0ull
#define wg_probe_oracle_timed() 0ull
#define wg_probe_count() 0
#define wg_probe_index(n) (-1)
#define wg_probe_calls(c) 0ull
#define wg_probe_early(c) 0ull
#define wg_probe_total_ns(c) 0ull
#define wg_probe_max_ns(c) 0ull
#define wg_probe_pct(c, p) 0.0
#define wg_probe_name(c) "?"
#endif

#define LOD_CHUNKS_X (WORLD_WIDTH / LOD1_CHUNK_BLOCKS)
#define LOD_CHUNKS_Z (WORLD_DEPTH / LOD1_CHUNK_BLOCKS)

/* ------------------------------------------------------------------------- */
/* Derive one whole LOD1 chunk the way generate_chunk does. Returns ms, and
   optionally the straddle-cell count (the cells that call the oracle). */
static double derive_chunk(uint32_t seed, int cx, int cz,
                           long long *straddle_out) {
    const int base_x = cx * LOD1_CHUNK_BLOCKS;
    const int base_z = cz * LOD1_CHUNK_BLOCKS;
    long long straddle = 0;
    const uint64_t t0 = now_ns();
    for (int cy = 0; cy < LOD1_CHUNK_CELLS_Y; ++cy) {
        const int by = cy * LOD1_CELL;
        for (int lz = 0; lz < LOD1_CHUNK_CELLS_Z; ++lz) {
            const int bz = base_z + lz * LOD1_CELL;
            for (int lx = 0; lx < LOD1_CHUNK_CELLS_X; ++lx) {
                const int bx = base_x + lx * LOD1_CELL;
                if (straddle_out) {
                    const int h00 =
                        worldgen_surface_height(seed, VERSION, bx, bz);
                    const int h10 =
                        worldgen_surface_height(seed, VERSION, bx + 1, bz);
                    const int h01 =
                        worldgen_surface_height(seed, VERSION, bx, bz + 1);
                    const int h11 =
                        worldgen_surface_height(seed, VERSION, bx + 1, bz + 1);
                    int hmin = h00, hmax = h00;
                    if (h10 < hmin) hmin = h10;
                    if (h10 > hmax) hmax = h10;
                    if (h01 < hmin) hmin = h01;
                    if (h01 > hmax) hmax = h01;
                    if (h11 < hmin) hmin = h11;
                    if (h11 > hmax) hmax = h11;
                    if (!(by + LOD1_CELL - 1 < hmin) && !(by > hmax))
                        ++straddle;
                }
                lod1_derive_cell(seed, VERSION, bx, by, bz);
            }
        }
    }
    const double ms = (double)(now_ns() - t0) / 1e6;
    if (straddle_out) *straddle_out = straddle;
    return ms;
}

/* ------------------------------------------------------------------------- */
static int mode_neutral(uint32_t seed, int cache_mode) {
    wg_probe_set_cache_mode(cache_mode);
    /* Hash the oracle over a deterministic sample and a generated section. */
    uint64_t h = 1469598103934665603ull;
    for (int z = 16; z < 240; z += 7) {
        for (int x = 16; x < 240; x += 5) {
            const int height = worldgen_surface_height(seed, VERSION, x, z);
            for (int y = 0; y < WORLD_HEIGHT; y += 3) {
                uint8_t b = 0;
                if (worldgen_block_at(seed, VERSION, x, y, z, &b) !=
                    WORLDGEN_OK)
                    b = 0;
                h ^= (uint64_t)b + (uint64_t)(x * 31 + y * 17 + z * 7);
                h *= 1099511628211ull;
            }
            h ^= (uint64_t)height;
            h *= 1099511628211ull;
        }
    }
    static uint8_t blocks[WORLD_SECTION_BLOCKS];
    static uint8_t meta[WORLD_SECTION_BLOCKS];
    for (int cz = 4; cz < 20; ++cz) {
        for (int cx = 4; cx < 20; ++cx) {
            for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy) {
                if (worldgen_generate_section(seed, VERSION, cx, sy, cz, blocks,
                                              meta) != WORLDGEN_OK)
                    continue;
                for (size_t i = 0; i < WORLD_SECTION_BLOCKS; i += 13) {
                    h ^= blocks[i];
                    h *= 1099511628211ull;
                }
            }
        }
    }
    printf("neutral_hash %016llx (cache mode %d)\n",
           (unsigned long long)h, cache_mode);
    return 0;
}

/* ------------------------------------------------------------------------- */
typedef struct {
    int cx, cz;
    double ms;
    long long straddle;
    long long oracle_calls;
    long long ffc_calls;      /* feature_for_cell evaluations */
    long long ffc_early;      /* ... that rejected on the rarity roll  */
    long long footprint_calls;/* worldgen_surface_height inside a footprint */
    long long tfc_calls;      /* tree_for_chunk evaluations */
    double oracle_ns;         /* whole-oracle time for the chunk */
} ChunkRec;

static int cmp_rec(const void *a, const void *b) {
    const ChunkRec x = *(const ChunkRec *)a, y = *(const ChunkRec *)b;
    return x.ms < y.ms ? -1 : (x.ms > y.ms ? 1 : 0);
}

/* Full probe decomposition of one chunk. `timing` on fills the per-component
   nanoseconds; off only counts. */
static void probe_chunk(uint32_t seed, int cx, int cz, int timing,
                        ChunkRec *out) {
    (void)timing;
    long long straddle = 0;
    wg_probe_reset();
    wg_probe_set_timing(timing);
    const double ms = derive_chunk(seed, cx, cz, &straddle);
    wg_probe_set_timing(0);
    out->cx = cx;
    out->cz = cz;
    out->ms = ms;
    out->straddle = straddle;
    out->oracle_calls = (long long)wg_probe_oracle_count();
    out->ffc_calls = (long long)wg_probe_calls(wg_probe_index("feature_for_cell"));
    out->ffc_early = (long long)wg_probe_early(wg_probe_index("feature_for_cell"));
    out->footprint_calls =
        (long long)wg_probe_calls(wg_probe_index("footprint_surface_height"));
    out->tfc_calls = (long long)wg_probe_calls(wg_probe_index("tree_for_chunk"));
    out->oracle_ns = (double)wg_probe_oracle_total_ns();
}

/* ------------------------------------------------------------------------- */
/* One masked pass over `nchunks` chunks: only the components whose bits are in
   `mask` are timed, so the instrument's own cost stays bounded and measurable.
   Returns the whole-oracle ns, fills the per-component totals. */
static double masked_pass(uint32_t seed, int nchunks, unsigned long long mask,
                          int timing, double *tot, unsigned long long *calls,
                          unsigned long long *early, double *wall_ms) {
    const int ncomp = wg_probe_count();
    (void)timing;
    (void)mask;
    for (int c = 0; c < ncomp; ++c) {
        tot[c] = 0.0;
        calls[c] = 0;
        early[c] = 0;
    }
    double oracle_ns = 0.0;
    *wall_ms = 0.0;
    for (int i = 0; i < nchunks; ++i) {
        const int cx = 3 + (i * 5) % (LOD_CHUNKS_X - 6);
        const int cz = 3 + (i * 11) % (LOD_CHUNKS_Z - 6);
        long long straddle = 0;
        wg_probe_reset();
        wg_probe_set_mask(mask);
        wg_probe_set_timing(timing);
        const double ms = derive_chunk(seed, cx, cz, &straddle);
        wg_probe_set_timing(0);
        oracle_ns += (double)wg_probe_oracle_total_ns();
        *wall_ms += ms;
        for (int c = 0; c < ncomp; ++c) {
            tot[c] += (double)wg_probe_total_ns(c);
            calls[c] += wg_probe_calls(c);
            early[c] += wg_probe_early(c);
        }
    }
    return oracle_ns;
}

static void print_pass(FILE *f, const char *label, uint32_t seed, int nchunks,
                       const char *pass, unsigned long long mask, int timing,
                       int verbose) {
    const int ncomp = wg_probe_count();
    double *tot = (double *)calloc((size_t)ncomp, sizeof(double));
    double *base = (double *)calloc((size_t)ncomp, sizeof(double));
    unsigned long long *calls = (unsigned long long *)calloc((size_t)ncomp,
                                                             sizeof(*calls));
    unsigned long long *early = (unsigned long long *)calloc((size_t)ncomp,
                                                             sizeof(*early));
    unsigned long long *bcalls = (unsigned long long *)calloc((size_t)ncomp,
                                                              sizeof(*bcalls));
    double wall = 0.0, base_wall = 0.0;
    const double oracle_ns = masked_pass(seed, nchunks, mask, timing, tot, calls,
                                         early, &wall);
    masked_pass(seed, nchunks, 0, 0, base, bcalls, early, &base_wall);
    if (f)
        fprintf(f, "pass,%s,seed,0x%08x,component,scope,calls_per_chunk,"
                   "early_per_chunk,ms_per_chunk,us_per_call,pct_of_oracle\n",
                pass, seed);
    if (verbose)
        printf("  pass %-10s wall %.1f ms vs %.1f ms untimed (+%.1f%% "
               "instrument cost)\n",
               pass, wall, base_wall,
               base_wall > 0.0 ? 100.0 * (wall / base_wall - 1.0) : 0.0);
    const int TOP_LEVEL = 8;
    for (int c = 0; c < ncomp; ++c) {
        if (calls[c] == 0) continue;
        const double ms = tot[c] / (double)nchunks / 1e6;
        const double us = tot[c] / (double)calls[c] / 1e3;
        const double pct = oracle_ns > 0.0 ? 100.0 * tot[c] / oracle_ns : 0.0;
        const char *scope = c < TOP_LEVEL ? "top" : "nested";
        if (f)
            fprintf(f, "%s,%s,0x%08x,%s,%s,%.1f,%.1f,%.4f,%.3f,%.2f\n", label,
                    pass, seed, wg_probe_name(c), scope,
                    (double)calls[c] / (double)nchunks,
                    (double)early[c] / (double)nchunks, ms, us, pct);
        if (verbose)
            printf("    %-26s %-6s calls/chunk %9.1f | reject %9.1f | "
                   "%8.3f ms/chunk | %7.3f us/call | %5.1f%%\n",
                   wg_probe_name(c), scope,
                   (double)calls[c] / (double)nchunks,
                   (double)early[c] / (double)nchunks, ms, us, pct);
    }
    if (verbose)
        printf("    whole oracle: %.3f ms/chunk over %d chunks\n",
               oracle_ns / (double)nchunks / 1e6, nchunks);
    free(tot); free(base); free(calls); free(early); free(bcalls);
}

static void write_component_table(FILE *f, const char *label, uint32_t seed,
                                  int nchunks) {
    /* Pass A: the eight top-level stages (cheap: 16 clock reads per call). */
    unsigned long long top = 0;
    for (int c = 0; c < 8; ++c) top |= wg_probe_bit(c);
    print_pass(f, label, seed, nchunks, "top_level", top, 1, 1);
    /* Pass B: the nested enumeration chain. */
    unsigned long long nested = wg_probe_bit(wg_probe_index("tree_for_chunk")) |
                                wg_probe_bit(wg_probe_index("tree_blocked")) |
                                wg_probe_bit(wg_probe_index("feature_for_cell"));
    print_pass(f, label, seed, nchunks, "nested_chain", nested, 1, 1);
    /* Pass C: the footprint sampling inside feature_for_cell. */
    print_pass(f, label, seed, nchunks, "footprint",
               wg_probe_bit(wg_probe_index("footprint_surface_height")), 1, 1);
    /* Pass D: the raw noise kernel, counted in every pass, timed here. */
    print_pass(f, label, seed, nchunks, "noise_kernel",
               wg_probe_bit(wg_probe_index("fbm2")) |
                   wg_probe_bit(wg_probe_index("noise3")),
               1, 1);
    /* Counts for everything, no timers at all. */
    print_pass(f, label, seed, nchunks, "counts_only", 0, 0, 1);
}

static int mode_component(uint32_t seed, const char *outdir, int nchunks) {
    char path[512];
    snprintf(path, sizeof(path), "%s/component.csv", outdir);
    FILE *f = fopen(path, "w");
    printf("== component decomposition, seed 0x%08x, %d chunks ==\n", seed,
           nchunks);
    /* Probe overhead: the same chunk derived with the timers off and on. Every
       timed site costs two clock reads, so the difference is the price of the
       instrument and bounds how much of the split can be believed. */
    {
        ChunkRec r0, r1;
        probe_chunk(seed, 7, 7, 0, &r0);
        probe_chunk(seed, 7, 7, 1, &r1);
        printf("  probe overhead: timing off %.2f ms, on %.2f ms -> %.1f%% "
               "inflation\n",
               r0.ms, r1.ms, r0.ms > 0.0 ? 100.0 * (r1.ms / r0.ms - 1.0) : 0.0);
    }
    write_component_table(f, "sample", seed, nchunks);
    if (f) fclose(f);
    return 0;
}

/* ------------------------------------------------------------------------- */
static int mode_chunks(uint32_t seed, const char *outdir, int scan) {
    char path[512];
    /* 1. scan: time the derivation of many chunks. */
    ChunkRec *all = (ChunkRec *)calloc((size_t)scan, sizeof(ChunkRec));
    int n = 0;
    for (int i = 0; i < scan; ++i) {
        const int cx = 2 + (i * 7) % (LOD_CHUNKS_X - 4);
        const int cz = 2 + (i * 13) % (LOD_CHUNKS_Z - 4);
        ChunkRec r;
        probe_chunk(seed, cx, cz, 0, &r);
        all[n++] = r;
    }
    qsort(all, (size_t)n, sizeof(ChunkRec), cmp_rec);
    printf("== chunk scan, seed 0x%08x, %d chunks: min %.1f median %.1f "
           "max %.1f ms ==\n",
           seed, n, all[0].ms, all[n / 2].ms, all[n - 1].ms);

    snprintf(path, sizeof(path), "%s/per_chunk.csv", outdir);
    FILE *f = fopen(path, "w");
    if (f)
        fprintf(f, "group,seed,chunk_x,chunk_z,ms,straddle_cells,oracle_calls,"
                   "us_per_oracle_call,oracle_ms,ffc_calls,ffc_early,"
                   "ffc_passing,footprint_calls,tree_for_chunk_calls,biome\n");
    snprintf(path, sizeof(path), "%s/per_component_group.csv", outdir);
    FILE *g = fopen(path, "w");
    if (g)
        fprintf(g, "group,seed,component,calls_per_chunk,early_per_chunk,"
                   "total_ns_per_chunk,us_per_call,pct_of_oracle\n");

    /* 2. probe the cheapest 20, the middle 20 and the dearest 20. */
    static const char *const group[3] = {"cheap", "median", "expensive"};
    for (int gi = 0; gi < 3; ++gi) {
        int lo;
        if (gi == 0) lo = 0;
        else if (gi == 1) lo = n / 2 - 10;
        else lo = n - 20;
        if (lo < 0) lo = 0;
        /* Aggregate the components over this group. */
        const int ncomp = wg_probe_count();
        double *tot = (double *)calloc((size_t)ncomp, sizeof(double));
        unsigned long long *calls = (unsigned long long *)calloc((size_t)ncomp,
                                                                 sizeof(*calls));
        unsigned long long *early = (unsigned long long *)calloc((size_t)ncomp,
                                                                 sizeof(*early));
        for (int k = 0; k < 20 && lo + k < n; ++k) {
            const ChunkRec *src = &all[lo + k];
            ChunkRec r;
            probe_chunk(seed, src->cx, src->cz, 1, &r);
            const int bx = r.cx * LOD1_CHUNK_BLOCKS + 8;
            const int bz = r.cz * LOD1_CHUNK_BLOCKS + 8;
            const uint8_t biome = worldgen_biome_at(seed, VERSION, bx, bz);
            if (f)
                fprintf(f, "%s,0x%08x,%d,%d,%.3f,%lld,%lld,%.3f,%.3f,%lld,%lld,"
                           "%lld,%lld,%lld,%s\n",
                        group[gi], seed, r.cx, r.cz, r.ms, r.straddle,
                        r.oracle_calls,
                        r.oracle_calls ? 1e3 * r.ms / (double)r.oracle_calls
                                       : 0.0,
                        r.oracle_ns / 1e6, r.ffc_calls, r.ffc_early,
                        r.ffc_calls - r.ffc_early, r.footprint_calls,
                        r.tfc_calls, worldgen_biome_name(biome));
            for (int c = 0; c < ncomp; ++c) {
                tot[c] += (double)wg_probe_total_ns(c);
                calls[c] += wg_probe_calls(c);
                early[c] += wg_probe_early(c);
            }
        }
        double sum = 0.0;
        for (int c = 0; c < ncomp; ++c) sum += tot[c];
        if (g)
            for (int c = 0; c < ncomp; ++c)
                fprintf(g, "%s,0x%08x,%s,%.1f,%.1f,%.1f,%.3f,%.2f\n",
                        group[gi], seed, wg_probe_name(c),
                        (double)calls[c] / 20.0, (double)early[c] / 20.0,
                        tot[c] / 20.0,
                        calls[c] ? tot[c] / (double)calls[c] : 0.0,
                        sum > 0.0 ? 100.0 * tot[c] / sum : 0.0);
        printf("  %-9s group aggregated in per_component_group.csv\n", group[gi]);
        free(tot);
        free(calls);
        free(early);
    }
    if (f) fclose(f);
    if (g) fclose(g);
    free(all);
    return 0;
}

/* ------------------------------------------------------------------------- */
static int mode_y(uint32_t seed, const char *outdir) {
    char path[512];
    snprintf(path, sizeof(path), "%s/by_y.csv", outdir);
    FILE *f = fopen(path, "w");
    if (f)
        fprintf(f, "chunk_x,chunk_z,offset,us_per_oracle_call,oracle_calls,"
                   "biome\n");
    static const int offs[6] = {-40, -10, -3, 0, 10, 40};
    static const char *const lbl[6] = {"deep", "shallow", "near", "surface",
                                       "above", "high"};
    printf("== oracle cost by height offset (us/call) ==\n");
    printf("%-10s", "chunk");
    for (int k = 0; k < 6; ++k) printf("%10s", lbl[k]);
    printf("\n");
    for (int i = 0; i < 6; ++i) {
        const int cx = 4 + i * 3, cz = 4 + i * 3;
        printf("(%2d,%2d)  ", cx, cz);
        for (int k = 0; k < 6; ++k) {
            /* The same 256 columns of the chunk, all at one height. */
            const uint64_t t0 = now_ns();
            long long calls = 0;
            for (int c = 0; c < 256; ++c) {
                const int x = cx * 16 + (c % 16);
                const int z = cz * 16 + (c / 16) % 16;
                const int h = worldgen_surface_height(seed, VERSION, x, z);
                int y = h + offs[k];
                if (y < 0) y = 0;
                if (y > WORLD_HEIGHT - 1) y = WORLD_HEIGHT - 1;
                uint8_t b = 0;
                worldgen_block_at(seed, VERSION, x, y, z, &b);
                ++calls;
            }
            const double us =
                (double)(now_ns() - t0) / 1e3 / (double)calls;
            printf("%10.2f", us);
            const uint8_t biome = worldgen_biome_at(
                seed, VERSION, cx * 16 + 8, cz * 16 + 8);
            if (f)
                fprintf(f, "%d,%d,%s,%.3f,%lld,%s\n", cx, cz, lbl[k], us, calls,
                        worldgen_biome_name(biome));
        }
        printf("\n");
    }
    if (f) fclose(f);
    return 0;
}

/* ------------------------------------------------------------------------- */
static int mode_worst(uint32_t seed, const char *outdir, int scan) {
    ChunkRec *all = (ChunkRec *)calloc((size_t)scan, sizeof(ChunkRec));
    int n = 0;
    for (int i = 0; i < scan; ++i) {
        const int cx = 2 + (i * 7) % (LOD_CHUNKS_X - 4);
        const int cz = 2 + (i * 13) % (LOD_CHUNKS_Z - 4);
        ChunkRec r;
        probe_chunk(seed, cx, cz, 0, &r);
        all[n++] = r;
    }
    qsort(all, (size_t)n, sizeof(ChunkRec), cmp_rec);

    /* The dearest chunk, and the cheapest one with a comparable straddle
       count — that is the pair that answers "why do two chunks with similar
       straddles cost so differently". */
    const ChunkRec *worst = &all[n - 1];
    const ChunkRec *cheap = NULL;
    for (int i = 0; i < n; ++i) {
        long long d = all[i].straddle - worst->straddle;
        if (d < 0) d = -d;
        if (d * 100 <= worst->straddle * 10) {   /* within 10% */
            cheap = &all[i];
            break;
        }
    }
    if (!cheap) cheap = &all[0];

    char path[512];
    snprintf(path, sizeof(path), "%s/cheap_vs_expensive.csv", outdir);
    FILE *f = fopen(path, "w");
    if (f)
        fprintf(f, "metric,cheap,expensive,ratio\n");

    const int ncomp = wg_probe_count();
    printf("== autopsy: cheap (%d,%d) vs expensive (%d,%d), seed 0x%08x ==\n",
           cheap->cx, cheap->cz, worst->cx, worst->cz, seed);
    printf("%-26s %14s %14s %10s\n", "metric", "cheap", "expensive", "ratio");

    ChunkRec cr, wr;
    probe_chunk(seed, cheap->cx, cheap->cz, 1, &cr);
    double *ctot = (double *)calloc((size_t)ncomp, sizeof(double));
    unsigned long long *ccalls = (unsigned long long *)calloc((size_t)ncomp,
                                                              sizeof(*ccalls));
    for (int c = 0; c < ncomp; ++c) {
        ctot[c] = (double)wg_probe_total_ns(c);
        ccalls[c] = wg_probe_calls(c);
    }
    probe_chunk(seed, worst->cx, worst->cz, 1, &wr);
    double *wtot = (double *)calloc((size_t)ncomp, sizeof(double));
    unsigned long long *wcalls = (unsigned long long *)calloc((size_t)ncomp,
                                                              sizeof(*wcalls));
    for (int c = 0; c < ncomp; ++c) {
        wtot[c] = (double)wg_probe_total_ns(c);
        wcalls[c] = wg_probe_calls(c);
    }

    const struct { const char *name; double a, b; } rows[] = {
        {"straddle_cells", (double)cr.straddle, (double)wr.straddle},
        {"oracle_calls", (double)cr.oracle_calls, (double)wr.oracle_calls},
        {"chunk_ms", cr.ms, wr.ms},
        {"us_per_oracle_call",
         cr.oracle_calls ? 1e3 * cr.ms / (double)cr.oracle_calls : 0.0,
         wr.oracle_calls ? 1e3 * wr.ms / (double)wr.oracle_calls : 0.0},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        const double ratio = rows[i].a > 0.0 ? rows[i].b / rows[i].a : 0.0;
        printf("%-26s %14.2f %14.2f %10.2fx\n", rows[i].name, rows[i].a,
               rows[i].b, ratio);
        if (f)
            fprintf(f, "%s,%.2f,%.2f,%.2fx\n", rows[i].name, rows[i].a,
                    rows[i].b, ratio);
    }
    for (int c = 0; c < ncomp; ++c) {
        const double ca = ccalls[c] ? ctot[c] / (double)ccalls[c] : 0.0;
        const double wa = wcalls[c] ? wtot[c] / (double)wcalls[c] : 0.0;
        if (ccalls[c] == 0 && wcalls[c] == 0) continue;
        printf("%-26s %9llu/%7.3f %9llu/%7.3f %10s\n", wg_probe_name(c),
               ccalls[c], ca, wcalls[c], wa,
               ca > 0.0 ? "" : "");
        if (f)
            fprintf(f, "%s_calls,%llu,%llu,%s\n", wg_probe_name(c), ccalls[c],
                    wcalls[c], "-");
        if (f)
            fprintf(f, "%s_us_per_call,%.3f,%.3f,%.2fx\n", wg_probe_name(c),
                    ca, wa, ca > 0.0 ? wa / ca : 0.0);
    }
    if (f) fclose(f);
    free(all);
    free(ctot); free(ccalls); free(wtot); free(wcalls);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Cache-overhead autopsy (diagnostic only, NENHUMA OTIMIZAÇÃO APLICADA).
 *
 * Question: why are cheap chunks ~+11.6% slower with the WgFeatureCtx cache
 * while expensive chunks are ~-54.4% faster (FEATURE_DEDUP_REPORT.md)?
 *
 * Method: four cache modes over the SAME 30 chunks (10 cheap / 10 medium /
 * 10 expensive, classified by no-cache baseline cost), all with the timers
 * off so every mode carries identical probe-counting overhead and the
 * differences isolate the cache's own parts:
 *   mode 3 = off    (neither lookup nor store: faithful no-cache baseline)
 *   mode 1 = scan   (lookup but never store: can never hit, isolates scan)
 *   mode 2 = store  (store but never lookup: isolates store)
 *   mode 0 = ship   (shipping behaviour: lookup + store)
 * Init (`used = 0`, one stack-pointer bump for 804 bytes) is common to all
 * four modes, so it is differenced out by construction; its absolute value
 * is bounded analytically in the report instead of measured.
 *
 * Drift control: host per-chunk timing drifts +-35%, far above the effect.
 * Modes are interleaved per chunk with the order rotated every repetition
 * (drift then hits every mode equally), REPS repetitions per chunk/mode,
 * median taken. Demand equality (same evaluations in every mode) is
 * asserted per chunk from the counters.
 */
static int cmp_dbl(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}
/* `s` must already be sorted ascending. */
static double dbl_pct(const double *s, int n, double p) {
    if (n <= 0) return 0.0;
    int i = (int)(p * (double)(n - 1) + 0.5);
    if (i < 0) i = 0;
    if (i >= n) i = n - 1;
    return s[i];
}

typedef struct {
    int cx, cz;
    const char *tier;
    long long straddle;
    long long oracle_calls;
    double t[4];                /* median ms per mode: 3=off,1=scan,2=store,0=ship */
    unsigned long long evals[4];/* demand per mode (must agree) */
    unsigned long long dupe;    /* mode-0 duplicates eliminated (= hits, approx) */
    unsigned long long hits, misses, lookups, cmps, stores;
    unsigned long long cmps_scan;   /* mode-1 comparisons (full-prefix scans) */
    unsigned long long stores_store;/* mode-2 stores */
} AutopsyRec;

static int mode_autopsy(uint32_t seed, const char *outdir) {
    enum { NSCAN = 150, PICK = 10, NSEL = 30, REPS = 5, NMODE = 4,
           CLASS_REPS = 3 };
    static const int modes[NMODE] = {3, 1, 2, 0};
    static const char *const mname[NMODE] = {"off", "scan", "store", "ship"};
    int i, k, rep;

    /* 1. Classify NSCAN chunks by no-cache baseline cost (mode 3). */
    ChunkRec *all = (ChunkRec *)calloc(NSCAN, sizeof(ChunkRec));
    wg_probe_set_cache_mode(3);
    int n = 0;
    for (i = 0; i < NSCAN; ++i) {
        const int cx = 2 + (i * 7) % (LOD_CHUNKS_X - 4);
        const int cz = 2 + (i * 13) % (LOD_CHUNKS_Z - 4);
        double reps[CLASS_REPS];
        long long straddle = 0;
        long long oracle = 0;
        for (rep = 0; rep < CLASS_REPS; ++rep) {
            ChunkRec r;
            probe_chunk(seed, cx, cz, 0, &r);
            reps[rep] = r.ms;
            straddle = r.straddle;
            oracle = r.oracle_calls;
        }
        qsort(reps, CLASS_REPS, sizeof(double), cmp_dbl);
        all[n].cx = cx;
        all[n].cz = cz;
        all[n].ms = reps[CLASS_REPS / 2];
        all[n].straddle = straddle;
        all[n].oracle_calls = oracle;
        ++n;
    }
    qsort(all, (size_t)n, sizeof(ChunkRec), cmp_rec);

    /* 2. Pick 10 cheap / 10 medium / 10 expensive. */
    AutopsyRec *sel = (AutopsyRec *)calloc(NSEL, sizeof(AutopsyRec));
    for (k = 0; k < NSEL; ++k) {
        int src;
        const char *tier;
        if (k < PICK) { src = k; tier = "cheap"; }
        else if (k < 2 * PICK) { src = n / 2 - PICK / 2 + (k - PICK); tier = "medium"; }
        else { src = n - PICK + (k - 2 * PICK); tier = "expensive"; }
        sel[k].cx = all[src].cx;
        sel[k].cz = all[src].cz;
        sel[k].tier = tier;
        sel[k].straddle = all[src].straddle;
        sel[k].oracle_calls = all[src].oracle_calls;
    }

    /* 3. Measure: every chunk x every mode x REPS, interleaved + rotated. */
    printf("== cache overhead autopsy, seed 0x%08x: %d chunks (10/10/10) x "
           "4 modes x %d reps, interleaved+rotated, timing OFF ==\n",
           seed, NSEL, REPS);
    for (k = 0; k < NSEL; ++k) {
        double rep_ms[NMODE][REPS];
        for (rep = 0; rep < REPS; ++rep) {
            for (i = 0; i < NMODE; ++i) {
                const int mi = (i + rep) & 3;   /* rotate the order */
                const int cmode = modes[mi];
                wg_probe_reset();
                wg_probe_set_timing(0);
                wg_probe_set_cache_mode(cmode);
                rep_ms[mi][rep] =
                    derive_chunk(seed, sel[k].cx, sel[k].cz, NULL);
                if (rep == REPS - 1) {
                    sel[k].evals[mi] = wg_probe_ffc_get(0);
                    if (cmode == 0) {
                        sel[k].dupe = wg_probe_ffc_get(1);
                        sel[k].hits = wg_probe_ffc_get(13);
                        sel[k].misses = wg_probe_ffc_get(14);
                        sel[k].lookups = wg_probe_ffc_get(11);
                        sel[k].cmps = wg_probe_ffc_get(12);
                        sel[k].stores = wg_probe_ffc_get(15);
                    } else if (cmode == 1) {
                        sel[k].cmps_scan = wg_probe_ffc_get(12);
                    } else if (cmode == 2) {
                        sel[k].stores_store = wg_probe_ffc_get(15);
                    }
                }
            }
        }
        for (i = 0; i < NMODE; ++i) {
            double v[REPS];
            for (rep = 0; rep < REPS; ++rep) v[rep] = rep_ms[i][rep];
            qsort(v, REPS, sizeof(double), cmp_dbl);
            sel[k].t[i] = v[REPS / 2];
        }
    }
    wg_probe_set_cache_mode(0);

    /* 4. Per-chunk CSV. */
    char path[512];
    snprintf(path, sizeof(path), "%s/overhead_per_chunk_%08x.csv", outdir,
             seed);
    FILE *f = fopen(path, "w");
    if (f) setvbuf(f, NULL, _IOFBF, 1 << 20);
    if (f)
        fprintf(f, "tier,chunk_x,chunk_z,straddle,oracle_calls,ms_off,ms_scan,"
                   "ms_store,ms_ship,scan_cost_ms,store_cost_ms,net_ms,"
                   "benefit_ms,evals,evals_off,evals_agree,unique,duplicates,"
                   "hits,misses,lookups,comparisons,comparisons_scanonly,"
                   "stores,hit_rate_pct\n");
    double sum_off = 0.0, sum_scan = 0.0, sum_store = 0.0, sum_net = 0.0;
    unsigned long long T_cmp1 = 0, T_sto2 = 0, T_hits = 0;
    unsigned long long T_evals = 0, T_dupe = 0, T_look = 0, T_cmp = 0,
                       T_sto = 0;
    int demand_warn = 0;
    for (k = 0; k < NSEL; ++k) {
        const double scan_c = sel[k].t[1] - sel[k].t[0];
        const double store_c = sel[k].t[2] - sel[k].t[0];
        const double net = sel[k].t[3] - sel[k].t[0];
        unsigned long long mx = sel[k].evals[0], mn = sel[k].evals[0];
        for (i = 1; i < NMODE; ++i) {
            if (sel[k].evals[i] > mx) mx = sel[k].evals[i];
            if (sel[k].evals[i] < mn) mn = sel[k].evals[i];
        }
        const int agree = (mx == mn);
        if (!agree) ++demand_warn;
        const unsigned long long ev = sel[k].evals[3];
        const unsigned long long uq =
            ev >= sel[k].dupe ? ev - sel[k].dupe : 0;
        const double hr = sel[k].lookups
                              ? 100.0 * (double)sel[k].hits /
                                    (double)sel[k].lookups
                              : 0.0;
        sum_off += sel[k].t[0];
        sum_scan += scan_c;
        sum_store += store_c;
        sum_net += net;
        T_cmp1 += sel[k].cmps_scan;
        T_sto2 += sel[k].stores_store;
        T_hits += sel[k].hits;
        T_evals += ev;
        T_dupe += sel[k].dupe;
        T_look += sel[k].lookups;
        T_cmp += sel[k].cmps;
        T_sto += sel[k].stores;
        if (f)
            fprintf(f, "%s,%d,%d,%lld,%lld,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,"
                       "%.4f,%llu,%llu,%d,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                       "%llu,%.2f\n",
                    sel[k].tier, sel[k].cx, sel[k].cz, sel[k].straddle,
                    sel[k].oracle_calls, sel[k].t[0], sel[k].t[1], sel[k].t[2],
                    sel[k].t[3], scan_c, store_c, net, -net, ev,
                    sel[k].evals[0], agree, uq, sel[k].dupe, sel[k].hits,
                    sel[k].misses, sel[k].lookups, sel[k].cmps,
                    sel[k].cmps_scan, sel[k].stores, hr);
    }
    if (f) fclose(f);
    printf("wrote %s (demand equality across modes: %s)\n", path,
           demand_warn ? "VIOLATED (see evals_agree)" : "holds on all 30");

    /* 5. Distributions + per-op decomposition on stdout. */
    {
        double v[4][NSEL];
        static const char *const dl[4] = {"off", "scan_cost", "store_cost",
                                          "net"};
        for (k = 0; k < NSEL; ++k) {
            v[0][k] = sel[k].t[0];
            v[1][k] = sel[k].t[1] - sel[k].t[0];
            v[2][k] = sel[k].t[2] - sel[k].t[0];
            v[3][k] = sel[k].t[3] - sel[k].t[0];
        }
        printf("%-10s %9s %9s %9s %9s %9s %9s %9s\n", "dist(ms)", "mean",
               "median", "p90", "p95", "p99", "max", "min");
        for (i = 0; i < 4; ++i) {
            double s[NSEL];
            for (k = 0; k < NSEL; ++k) s[k] = v[i][k];
            qsort(s, NSEL, sizeof(double), cmp_dbl);
            double mean = 0.0;
            for (k = 0; k < NSEL; ++k) mean += s[k];
            mean /= (double)NSEL;
            printf("%-10s %9.4f %9.4f %9.4f %9.4f %9.4f %9.4f %9.4f\n", dl[i],
                   mean, dbl_pct(s, NSEL, 0.50), dbl_pct(s, NSEL, 0.90),
                   dbl_pct(s, NSEL, 0.95), dbl_pct(s, NSEL, 0.99), s[NSEL - 1],
                   s[0]);
        }
    }
    printf("totals over 30 chunks: off %.1f ms, scan %+.1f ms, store %+.1f "
           "ms, net %+.1f ms (= benefit %+.1f ms)\n",
           sum_off, sum_scan, sum_store, sum_net, -sum_net);
    printf("counters (shipping mode): evaluations %llu, unique %llu, "
           "duplicates %llu, lookups %llu, hits %llu, misses %llu, "
           "comparisons %llu, stores %llu\n",
           T_evals, T_evals - T_dupe, T_dupe, T_look, T_hits,
           T_evals - T_hits, T_cmp, T_sto);
    printf("hits/duplicates = %.3f (every eliminated duplicate ≈ one hit)\n",
           T_dupe ? (double)T_hits / (double)T_dupe : 0.0);
    const double ns_cmp =
        T_cmp1 ? 1e6 * sum_scan / (double)T_cmp1 : 0.0;
    const double ns_sto = T_sto2 ? 1e6 * sum_store / (double)T_sto2 : 0.0;
    printf("per-operation (real path, aggregate): one key comparison %.2f "
           "ns, one store %.2f ns\n",
           ns_cmp, ns_sto);
    /* Hit value: shipping pays scan+store (proxied by the isolated modes)
       and collects hit savings; net = cost - savings. */
    const double gross = sum_scan + sum_store;
    const double savings = gross - sum_net;
    printf("gross cache cost (scan+store) %+.4f ms/chunk | net %+.4f "
           "ms/chunk | implied savings %.1f ms for %llu hits = %.1f us/hit\n",
           gross / NSEL, sum_net / NSEL, savings, T_hits,
           T_hits ? 1e3 * savings / (double)T_hits : 0.0);
    printf("global break-even ≈ %.1f duplicates/chunk "
           "(fixed %.4f ms/chunk ÷ %.4f ms saved per hit)\n",
           (T_hits && savings > 0.0) ? (gross / (double)NSEL) /
                                           (savings / (double)T_hits)
                                     : 0.0,
           gross / NSEL, T_hits ? savings / (double)T_hits : 0.0);

    /* 6. Tier CSV + break-even CSV (buckets of duplicates/chunk). */
    snprintf(path, sizeof(path), "%s/overhead_tiers_%08x.csv", outdir, seed);
    f = fopen(path, "w");
    if (f)
        fprintf(f, "tier,n,mean_off,median_off,mean_net,median_net,mean_scan,"
                   "mean_store,mean_benefit,sum_evals,sum_dupes,sum_hits,"
                   "mean_hit_rate_pct\n");
    for (i = 0; i < 3; ++i) {
        double off[PICK], net[PICK], sc[PICK], st[PICK], hr[PICK];
        double me_off = 0.0, me_net = 0.0, me_sc = 0.0, me_st = 0.0,
               me_hr = 0.0;
        unsigned long long se = 0, sd = 0, sh = 0;
        for (k = 0; k < PICK; ++k) {
            const AutopsyRec *r = &sel[i * PICK + k];
            off[k] = r->t[0];
            net[k] = r->t[3] - r->t[0];
            sc[k] = r->t[1] - r->t[0];
            st[k] = r->t[2] - r->t[0];
            hr[k] = r->lookups ? 100.0 * (double)r->hits / (double)r->lookups
                               : 0.0;
            me_off += off[k];
            me_net += net[k];
            me_sc += sc[k];
            me_st += st[k];
            me_hr += hr[k];
            se += r->evals[3];
            sd += r->dupe;
            sh += r->hits;
        }
        qsort(off, PICK, sizeof(double), cmp_dbl);
        qsort(net, PICK, sizeof(double), cmp_dbl);
        static const char *const tn[3] = {"cheap", "medium", "expensive"};
        printf("tier %-9s off mean %7.2f median %7.2f | net mean %+8.4f "
               "median %+8.4f | scan %+7.4f store %+7.4f | hitrate %.1f%% "
               "(evals %llu dupes %llu hits %llu)\n",
               tn[i], me_off / PICK, dbl_pct(off, PICK, 0.50),
               me_net / PICK, dbl_pct(net, PICK, 0.50), me_sc / PICK,
               me_st / PICK, me_hr / PICK, se, sd, sh);
        if (f)
            fprintf(f, "%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%llu,%llu,"
                       "%llu,%.2f\n",
                    tn[i], PICK, me_off / PICK, dbl_pct(off, PICK, 0.50),
                    me_net / PICK, dbl_pct(net, PICK, 0.50), me_sc / PICK,
                    me_st / PICK, -me_net / PICK, se, sd, sh, me_hr / PICK);
    }
    if (f) fclose(f);

    snprintf(path, sizeof(path), "%s/overhead_breakeven_%08x.csv", outdir,
             seed);
    f = fopen(path, "w");
    if (f)
        fprintf(f, "dupes_lo,dupes_hi,n,mean_dupes,mean_net_ms,"
                   "mean_benefit_ms,mean_scan_ms,mean_store_ms\n");
    /* Duplicates live in the thousands per chunk (seed 1: ~1k cheap,
       ~30k medium, ~53k expensive), not in units: scale the buckets to
       the data. The precise threshold comes from the per-chunk CSV. */
    static const long long blo[6] = {0, 1, 100, 1000, 10000, 40000};
    static const long long bhi[6] = {0, 99, 999, 9999, 39999, 1LL << 60};
    for (i = 0; i < 6; ++i) {
        double mn = 0.0, ms = 0.0, mt = 0.0, md = 0.0;
        int cnt = 0;
        for (k = 0; k < NSEL; ++k) {
            /* duplicates are counted per 30-chunk dedup run scale; here the
               per-chunk counter over one derivation is the bucket key. */
            const long long d = (long long)sel[k].dupe;
            if (d < blo[i] || d > bhi[i]) continue;
            mn += sel[k].t[3] - sel[k].t[0];
            ms += sel[k].t[1] - sel[k].t[0];
            mt += sel[k].t[2] - sel[k].t[0];
            md += (double)d;
            ++cnt;
        }
        if (f)
            fprintf(f, "%lld,%lld,%d,%.1f,%.4f,%.4f,%.4f,%.4f\n", blo[i],
                    bhi[i] > 1000000 ? -1 : bhi[i], cnt,
                    cnt ? md / cnt : 0.0, cnt ? mn / cnt : 0.0,
                    cnt ? -mn / cnt : 0.0, cnt ? ms / cnt : 0.0,
                    cnt ? mt / cnt : 0.0);
        char hibuf[32];
        if (bhi[i] > 1000000) snprintf(hibuf, sizeof hibuf, "inf");
        else snprintf(hibuf, sizeof hibuf, "%lld", bhi[i]);
        printf("bucket dupes [%lld..%s]: n=%d mean_dupes=%.0f "
               "mean_net=%+.4f ms\n",
               blo[i], hibuf, cnt, cnt ? md / cnt : 0.0,
               cnt ? mn / cnt : 0.0);
    }
    if (f) fclose(f);

    free(all);
    free(sel);
    return 0;
}

/* ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "all";
    const char *outdir = argc > 2 ? argv[2] : "build/wg_audit";
    uint32_t seed = 0x51ed2701u;
    if (argc > 3) seed = (uint32_t)strtoul(argv[3], NULL, 0);

#ifndef MINENANO_WG_PROBE
    if (strcmp(mode, "neutral") != 0 && strcmp(mode, "bench") != 0 &&
        strcmp(mode, "mem") != 0 && strcmp(mode, "overhead") != 0) {
        fprintf(stderr,
                "this build has no probe (compile with -DMINENANO_WG_PROBE)\n");
        return 2;
    }
#endif

    if (strcmp(mode, "debug") == 0) {
        /* Every counter for one chunk, so a suspicious ratio can be checked. */
        const int cx = argc > 4 ? atoi(argv[4]) : 23;
        const int cz = argc > 5 ? atoi(argv[5]) : 18;
        ChunkRec r;
        probe_chunk(seed, cx, cz, 0, &r);
        printf("chunk (%d,%d) ms %.2f straddle %lld oracle_calls %lld\n", cx, cz,
               r.ms, r.straddle, r.oracle_calls);
        for (int c = 0; c < wg_probe_count(); ++c)
            printf("  %-26s calls %10llu early %10llu\n", wg_probe_name(c),
                   wg_probe_calls(c), wg_probe_early(c));
        return 0;
    }
    if (strcmp(mode, "dedup") == 0) {
        /* How many feature_for_cell evaluations inside one oracle call are
           repeats of a key already evaluated in that same call, and what the
           footprint test does when it runs. */
        char path[512];
        snprintf(path, sizeof(path), "%s/dedup.csv", outdir);
        FILE *f = fopen(path, "w");
        if (f)
            fprintf(f, "chunk_x,chunk_z,ms,oracle_calls,ffc_total,ffc_unique,"
                       "ffc_dupe,pct_dupe,max_rep,from_tree,from_feature,"
                       "fp_entered,fp_water,fp_slope,fp_ok,fp_samples\n");
        printf("== feature_for_cell duplication within one oracle call ==\n");
        printf("%-11s %8s %8s %8s %8s %8s %8s %8s %8s\n", "chunk", "ms",
               "ffc", "unique", "dupe", "dupe%", "maxrep", "fpen", "samples");
        long long T[10] = {0}, TU = 0, TD = 0, TE = 0, TS = 0, WS = 0;
        double sum_ms = 0.0;
        for (int i = 0; i < 30; ++i) {
            const int cx = 3 + (i * 7) % (LOD_CHUNKS_X - 6);
            const int cz = 3 + (i * 13) % (LOD_CHUNKS_Z - 6);
            long long straddle = 0;
            wg_probe_reset();
            wg_probe_set_timing(0);
            const double ms = derive_chunk(seed, cx, cz, &straddle);
            const unsigned long long total = wg_probe_ffc_get(0);
            const unsigned long long dupe = wg_probe_ffc_get(1);
            const unsigned long long maxrep = wg_probe_ffc_get(2);
            const unsigned long long ftree = wg_probe_ffc_get(3);
            const unsigned long long ffeat = wg_probe_ffc_get(4);
            const unsigned long long entered = wg_probe_ffc_get(5);
            const unsigned long long water = wg_probe_ffc_get(6);
            const unsigned long long slope = wg_probe_ffc_get(7);
            const unsigned long long ok = wg_probe_ffc_get(8);
            const unsigned long long samples = wg_probe_ffc_get(9);
            const unsigned long long unique = total - dupe;
            sum_ms += ms;
            T[0] += (long long)total;
            TU += (long long)unique;
            TD += (long long)dupe;
            T[3] += (long long)ftree;
            T[4] += (long long)ffeat;
            TE += (long long)entered;
            T[5] += (long long)water;
            T[6] += (long long)slope;
            T[7] += (long long)ok;
            TS += (long long)samples;
            WS += (long long)wg_probe_ffc_get(10);
            printf("(%2d,%2d)%s %8.2f %8llu %8llu %8llu %7.1f%% %8llu %8llu "
                   "%8llu\n",
                   cx, cz, "  ", ms, total, unique, dupe,
                   total ? 100.0 * (double)dupe / (double)total : 0.0, maxrep,
                   entered, samples);
            if (f)
                fprintf(f, "%d,%d,%.3f,%llu,%llu,%llu,%llu,%.2f,%llu,%llu,%llu,"
                           "%llu,%llu,%llu,%llu,%llu\n",
                        cx, cz, ms, wg_probe_oracle_count(), total, unique, dupe,
                        total ? 100.0 * (double)dupe / (double)total : 0.0,
                        maxrep, ftree, ffeat, entered, water, slope, ok,
                        samples);
        }
        const long long TT = T[0] ? T[0] : 1;
        printf("\nTOTAL over 30 chunks: ffc %lld, unique %lld, dupe %lld "
               "(%.1f%%), from_tree %lld (%.1f%%), from_feature %lld (%.1f%%)\n",
               T[0], TU, TD, 100.0 * (double)TD / (double)TT,
               T[3], 100.0 * (double)T[3] / (double)TT,
               T[4], 100.0 * (double)T[4] / (double)TT);
        printf("footprint: entered %lld, water-reject %lld, slope-reject %lld, "
               "ok %lld, samples %lld (%.2f per entering eval), mean chunk "
               "%.1f ms\n",
               TE, T[5], T[6], T[7], TS,
               TE ? (double)TS / (double)TE : 0.0, sum_ms / 30.0);
        printf("water rejections take %.1f samples before firing; the full "
               "grid is 9 (tower) / 25 (cabin, ruin) / 49 (pyramid) / 16 "
               "(village)\n",
               T[5] ? (double)WS / (double)T[5] : 0.0);
        printf("=> duplicate evaluations removed by a per-call cache: %lld of "
               "%lld (%.1f%%)\n",
               TD, T[0], 100.0 * (double)TD / (double)TT);
        if (f) fclose(f);
        return 0;
    }
    if (strcmp(mode, "bench") == 0) {
        /* A fixed list of chunks, timed end to end (the whole LOD1 derivation
            for the chunk). Runs in both builds, so it is the A/B instrument.
            WG_MODE env override (probe build only): forces the cache mode for
            structural comparisons (orig binary vs probe-build mode 3). */
        const char *wg_env = getenv("WG_MODE");
        wg_probe_set_cache_mode(wg_env ? atoi(wg_env) : 0);
        char path[512];
        snprintf(path, sizeof(path), "%s/bench_%08x.csv", outdir, seed);
        FILE *f = fopen(path, "w");
        if (f) fprintf(f, "chunk_x,chunk_z,ms\n");
        static const int coords[][2] = {
            {23, 18}, {23, 20}, {21, 19}, {10, 4},  {17, 17}, {3, 9},
            {10, 22}, {17, 14}, {3, 6},  {10, 19}, {17, 11}, {3, 3},
            {10, 16}, {17, 8},  {3, 21}, {10, 13}, {17, 5},  {3, 18},
            {10, 10}, {17, 23}, {12, 15}, {8, 12},  {15, 20}, {6, 7},
        };
        const int n = (int)(sizeof(coords) / sizeof(coords[0]));
        double ms[64];
        for (int rep = 0; rep < 3; ++rep)
            for (int i = 0; i < n; ++i) {
                long long straddle = 0;
                wg_probe_reset();
                wg_probe_set_timing(0);
                const double t = derive_chunk(seed, coords[i][0], coords[i][1],
                                              &straddle);
                if (rep == 2) {
                    ms[i] = t;
                    if (f)
                        fprintf(f, "%d,%d,%.4f\n", coords[i][0], coords[i][1],
                                t);
                }
            }
        double sorted[64];
        for (int i = 0; i < n; ++i) sorted[i] = ms[i];
        for (int i = 0; i < n; ++i)
            for (int j = i + 1; j < n; ++j)
                if (sorted[j] < sorted[i]) {
                    const double t = sorted[i];
                    sorted[i] = sorted[j];
                    sorted[j] = t;
                }
        double sum = 0.0;
        for (int i = 0; i < n; ++i) sum += ms[i];
        printf("bench seed 0x%08x, %d chunks: mean %.2f median %.2f p95 %.2f "
               "max %.2f min %.2f ms\n",
               seed, n, sum / (double)n, sorted[n / 2],
               sorted[(int)(0.95 * (double)(n - 1) + 0.5)], sorted[n - 1],
               sorted[0]);
        if (f) fclose(f);
        return 0;
    }
    if (strcmp(mode, "mem") == 0) {
        printf("WgFeatureCtx: %llu bytes on the stack of worldgen_block_at "
               "(%llu bytes per entry x 40 entries + the used counter)\n",
               wg_probe_ctx_bytes(),
               wg_probe_ctx_bytes() >= 40 ? (wg_probe_ctx_bytes() - 4) / 40 : 0);
        printf("no heap allocation, no global state, no recursion: the "
               "context is created and destroyed once per oracle call\n");
        return 0;
    }
    if (strcmp(mode, "neutral") == 0) {
        const int cm = argc > 5 ? atoi(argv[5]) : 0;
        return mode_neutral(seed, cm);
    }
    if (strcmp(mode, "autopsy") == 0) return mode_autopsy(seed, outdir);
    if (strcmp(mode, "overhead") == 0) {
        /* Autopsy of the cache's own cost.
           Per-chunk timing on this host carries +-35% drift, far above the
           effect being measured, so the numbers come from AGGREGATES over many
           chunks with the four modes interleaved and the order rotated each
           repetition: drift then hits every mode equally and cancels in the
           differences. Modes: 3 = off (no-cache baseline inside the probe
           build), 1 = scan only, 2 = store only, 0 = shipping. All four
           produce the same world (verified by the neutral hash). */
        enum { NSCAN = 150, REPS = 5 };
        ChunkRec *all = (ChunkRec *)calloc(NSCAN, sizeof(ChunkRec));
        int n = 0;
        for (int i = 0; i < NSCAN; ++i) {
            const int cx = 2 + (i * 7) % (LOD_CHUNKS_X - 4);
            const int cz = 2 + (i * 13) % (LOD_CHUNKS_Z - 4);
            ChunkRec r;
            probe_chunk(seed, cx, cz, 0, &r);
            all[n++] = r;
        }
        qsort(all, (size_t)n, sizeof(ChunkRec), cmp_rec);

        static const int modes[4] = {3, 1, 2, 0};
        double total[4] = {0, 0, 0, 0};
        unsigned long long acc[6] = {0};   /* evals, uniq, dupes, hits, cmps, stores */
        double *per_chunk_off = (double *)calloc((size_t)n, sizeof(double));
        double *per_chunk_norm = (double *)calloc((size_t)n, sizeof(double));
        for (int rep = 0; rep < REPS; ++rep) {
            for (int k = 0; k < 4; ++k) {
                const int mi = (k + rep) & 3;      /* rotate the order */
                const int cmode = modes[mi];
                for (int i = 0; i < n; ++i) {
                    long long straddle = 0;
                    wg_probe_reset();
                    wg_probe_set_timing(0);
                    wg_probe_set_cache_mode(cmode);
                    const double ms = derive_chunk(seed, all[i].cx, all[i].cz,
                                                   &straddle);
                    total[mi] += ms;
                    if (i < n) {
                        if (cmode == 3) per_chunk_off[i] = ms;
                        if (cmode == 0) per_chunk_norm[i] = ms;
                    }
                    if (cmode == 0) {
                        acc[0] += wg_probe_ffc_get(0);
                        acc[1] += wg_probe_ffc_get(0) - wg_probe_ffc_get(1);
                        acc[2] += wg_probe_ffc_get(1);
                        acc[3] += wg_probe_ffc_get(13);
                        acc[4] += wg_probe_ffc_get(12);
                        acc[5] += wg_probe_ffc_get(15);
                    }
                }
            }
        }
        wg_probe_set_cache_mode(0);
        const double off = total[0], scan = total[1], store = total[2],
                     norm = total[3];
        printf("== cache overhead autopsy, seed 0x%08x ==\n", seed);
        printf("   %d chunks x %d repetitions, modes interleaved and rotated\n",
               n, REPS);
        printf("   mode 3 off      total %10.1f ms  (%.4f ms/chunk)\n", off,
               off / (double)(n * REPS));
        printf("   mode 1 scan     total %10.1f ms  (%+.4f ms/chunk vs off)\n",
               scan, (scan - off) / (double)(n * REPS));
        printf("   mode 2 store    total %10.1f ms  (%+.4f ms/chunk vs off)\n",
               store, (store - off) / (double)(n * REPS));
        printf("   mode 0 shipping total %10.1f ms  (%+.4f ms/chunk vs off)\n",
               norm, (norm - off) / (double)(n * REPS));
        printf("   gross cache cost (scan+store) %+.4f ms/chunk | net %+.4f "
               "ms/chunk | benefit %.4f ms/chunk\n",
               (scan + store - 2.0 * off) / (double)(n * REPS),
               (norm - off) / (double)(n * REPS),
               (off - norm) / (double)(n * REPS));
        printf("   over the run: evaluations %llu, unique %llu, duplicates "
               "%llu, hits %llu, comparisons %llu, stores %llu\n",
               acc[0], acc[1], acc[2], acc[3], acc[4], acc[5]);
        printf("   per operation (real path): comparison %.4f ns, hit %.4f ns, "
               "store %.4f ns\n",
               acc[4] ? 1e6 * (scan - off) / (double)acc[4] : 0.0,
               acc[3] ? 1e6 * (off - norm) / (double)acc[3] : 0.0,
               acc[5] ? 1e6 * (store - off) / (double)acc[5] : 0.0);
        printf("   break-even: %.1f duplicates per chunk to pay for the scan\n",
               (n * REPS) > 0 && acc[2]
                   ? (double)acc[2] / (double)(n * REPS) *
                         ((acc[4] ? (scan - off) / (double)acc[4] : 0.0) /
                          ((acc[3] ? (off - norm) / (double)acc[3] : 0.0) + 1e-12))
                   : 0.0);

        char path[512];
        snprintf(path, sizeof(path), "%s/overhead.csv", outdir);
        FILE *f = fopen(path, "w");
        if (f) setvbuf(f, NULL, _IOFBF, 1 << 20);
        if (f)
            fprintf(f, "tier,chunk_x,chunk_z,ms_off,ms_normal,net_ms,"
                       "duplicates,evaluations,unique_keys,hit_rate_pct\n");
        for (int i = 0; i < n; ++i) {
            const char *tier = i < n / 3 ? "cheap"
                               : (i < 2 * n / 3 ? "medium" : "expensive");
            const double net = per_chunk_norm[i] - per_chunk_off[i];
            if (f)
                fprintf(f, "%s,%d,%d,%.4f,%.4f,%.4f,%lld,%lld,%lld,%.2f\n",
                        tier, all[i].cx, all[i].cz, per_chunk_off[i],
                        per_chunk_norm[i], net, all[i].ffc_calls,
                        all[i].ffc_calls, all[i].ffc_calls - all[i].ffc_early,
                        0.0);
        }
        if (f) fclose(f);
        free(all);
        free(per_chunk_off);
        free(per_chunk_norm);
        return 0;
    }
    if (strcmp(mode, "neutral") == 0) {
        const int cm = argc > 5 ? atoi(argv[5]) : 0;
        return mode_neutral(seed, cm);
    }
    if (strcmp(mode, "overhead") == 0) {
        /* Autopsy of the cache's own cost. Four modes over the same chunks:
           3 = off (a no-cache baseline inside the probe build), 1 = scan only,
           2 = store only, 0 = shipping. Every mode carries the same probe
           overhead, so the differences isolate the cache's parts. */
        char path[512];
        snprintf(path, sizeof(path), "%s/overhead.csv", outdir);
        FILE *f = fopen(path, "w");
        if (f) setvbuf(f, NULL, _IOFBF, 1 << 20);
        if (f)
            fprintf(f, "tier,chunk_x,chunk_z,ms_off,ms_scan,ms_store,ms_normal,"
                       "scan_cost_ms,store_cost_ms,net_ms,evaluations,"
                       "unique_keys,duplicates,hits,misses,lookups,"
                       "comparisons,stores,hit_rate_pct,straddles\n");
        /* Scan for a spread of chunk costs. */
        enum { NSCAN = 150, PICK = 10 };
        ChunkRec *all = (ChunkRec *)calloc(NSCAN, sizeof(ChunkRec));
        int n = 0;
        for (int i = 0; i < NSCAN; ++i) {
            const int cx = 2 + (i * 7) % (LOD_CHUNKS_X - 4);
            const int cz = 2 + (i * 13) % (LOD_CHUNKS_Z - 4);
            ChunkRec r;
            probe_chunk(seed, cx, cz, 0, &r);
            all[n++] = r;
        }
        qsort(all, (size_t)n, sizeof(ChunkRec), cmp_rec);
        printf("== cache overhead autopsy, seed 0x%08x, %d chunks x 4 modes "
               "==\n", seed, PICK * 3);
        printf("%-8s %-11s %8s %8s %8s %8s | %9s %10s %9s | %6s %6s %6s %6s\n",
               "tier", "chunk", "off", "scan", "store", "normal", "scan_cost",
               "store_cost", "net", "evals", "uniq", "dupes", "hitrate");
        for (int gi = 0; gi < 3; ++gi) {
            static const char *const tier[3] = {"cheap", "medium", "expensive"};
            const int lo = gi == 0 ? 0 : (gi == 1 ? n / 2 - PICK / 2 : n - PICK);
            for (int k = 0; k < PICK && lo + k < n; ++k) {
                const ChunkRec *src = &all[lo + k];
                double t[4];
                unsigned long long c[10] = {0};
                for (int m = 0; m < 4; ++m) {
                    const int cmode = (m == 0) ? 3 : (m == 1) ? 1 : (m == 2) ? 2 : 0;
                    double best = 1e30;
                    for (int rep = 0; rep < 3; ++rep) {
                        long long straddle = 0;
                        wg_probe_reset();
                        wg_probe_set_timing(0);
                        wg_probe_set_cache_mode(cmode);
                        const double ms = derive_chunk(seed, src->cx, src->cz,
                                                       &straddle);
                        if (ms < best) best = ms;
                        if (cmode == 0 && rep == 2) {
                            c[0] = wg_probe_ffc_get(0);
                            c[1] = wg_probe_ffc_get(13);   /* hits */
                            c[2] = wg_probe_ffc_get(14);   /* misses */
                            c[3] = wg_probe_ffc_get(11);   /* lookups */
                            c[4] = wg_probe_ffc_get(12);   /* comparisons */
                            c[5] = wg_probe_ffc_get(15);   /* stores */
                            c[6] = (unsigned long long)straddle;
                            c[7] = c[0] - wg_probe_ffc_get(1); /* unique */
                            c[8] = wg_probe_ffc_get(1);        /* duplicates */
                        }
                    }
                    t[m] = best;
                }
                wg_probe_set_cache_mode(0);
                const double scan_cost = t[1] - t[0];
                const double store_cost = t[2] - t[0];
                const double net = t[3] - t[0];
                const double hit_rate = c[3] ? 100.0 * (double)c[1] / (double)c[3] : 0.0;
                if (f)
                    fprintf(f, "%s,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,"
                               "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%.2f,"
                               "%llu\n",
                            tier[gi], src->cx, src->cz, t[0], t[1], t[2], t[3],
                            scan_cost, store_cost, net, c[0], c[7], c[8], c[1],
                            c[2], c[3], c[4], c[5], hit_rate, c[6]);
                printf("%-8s (%2d,%2d)   %8.2f %8.2f %8.2f %8.2f | %+9.4f "
                       "%+10.4f %+9.4f | %6llu %6llu %6llu %5.1f%%\n",
                       tier[gi], src->cx, src->cz, t[0], t[1], t[2], t[3],
                       scan_cost, store_cost, net, c[0], c[7], c[8], hit_rate);
            }
        }
        if (f) fclose(f);
        free(all);
        return 0;
    }
    if (strcmp(mode, "component") == 0)
        return mode_component(seed, outdir, 20);
    if (strcmp(mode, "chunks") == 0 || strcmp(mode, "all") == 0)
        mode_chunks(seed, outdir, 120);
    if (strcmp(mode, "y") == 0 || strcmp(mode, "all") == 0)
        mode_y(seed, outdir);
    if (strcmp(mode, "worst") == 0 || strcmp(mode, "all") == 0)
        mode_worst(seed, outdir, 120);
    return 0;
}
