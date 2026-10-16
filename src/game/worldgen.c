#include "worldgen.h"
#include "game.h"

#include <string.h>
#include <stdlib.h>

/* =========================================================================
   TEMPORARY ORACLE COST PROBE — diagnostic only.

   Compiled ONLY when MINENANO_WG_PROBE is defined. No build script defines
   it, so the shipping host and ARM builds contain none of this and the OPK is
   unaffected. The block only COUNTS and TIMES: it reads no generator state,
   writes no generator state, changes no value, no order, no decision and no
   early-out. Everything else in this file is byte-identical with the probe on
   and off, which tests/wg_oracle_probe.c checks by hashing generated sections
   both ways.

   Harness: tests/wg_oracle_probe.c
   Report:  docs/WORLDGEN_ORACLE_COST_REPORT.md
   ========================================================================= */
#ifdef MINENANO_WG_PROBE

#include <stdint.h>

/* The platform clock, used only to calibrate the cheap one below. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static unsigned long long wg_platform_ns(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    if (!freq.QuadPart && !QueryPerformanceFrequency(&freq)) return 0;
    QueryPerformanceCounter(&c);
    return (unsigned long long)((double)c.QuadPart * 1e9 /
                                (double)freq.QuadPart);
}
#else
#include <time.h>
static unsigned long long wg_platform_ns(void) {
    struct timespec v;
    clock_gettime(CLOCK_MONOTONIC, &v);
    return (unsigned long long)v.tv_sec * 1000000000ull +
           (unsigned long long)v.tv_nsec;
}
#endif

/* A probe that reads QueryPerformanceCounter at ~64 sites per oracle call
   costs more than the thing it measures: measured, it inflated a chunk from
   48 ms to 119 ms. The TSC is a few nanoseconds, so calibrate it once against
   the platform clock and use it from then on. */
#if defined(__x86_64__) || defined(_M_X64)
static double wg_ns_per_tick = 0.0;
static unsigned long long wg_ticks(void) { return __builtin_ia32_rdtsc(); }
static unsigned long long wg_probe_now(void) {
    if (wg_ns_per_tick == 0.0) {
        const unsigned long long q0 = wg_platform_ns();
        const unsigned long long t0 = wg_ticks();
        for (volatile int spin = 0; spin < 2000000; ++spin) {
        }
        const unsigned long long q1 = wg_platform_ns();
        const unsigned long long t1 = wg_ticks();
        wg_ns_per_tick = (t1 > t0 && q1 > q0)
                             ? (double)(q1 - q0) / (double)(t1 - t0)
                             : 1.0;
        if (wg_ns_per_tick <= 0.0 || wg_ns_per_tick > 100.0) wg_ns_per_tick = 1.0;
    }
    return (unsigned long long)((double)wg_ticks() * wg_ns_per_tick);
}
#else
static unsigned long long wg_probe_now(void) { return wg_platform_ns(); }
#endif

enum {
    WG_SURFACE_HEIGHT = 0,   /* worldgen_surface_height                    */
    WG_BIOME,                /* worldgen_biome_at                          */
    WG_SURFACE_BLOCK,        /* column_surface_block (+ snow_covered)       */
    WG_FROZEN,               /* column_frozen                              */
    WG_TERRAIN,              /* terrain_cell (cave noise, ore, bedrock)     */
    WG_TREE,                 /* tree_cell                                  */
    WG_PLANT,                /* plant_for_column (ground cover)             */
    WG_FEATURE,              /* feature_cell (structures)                   */
    WG_TREE_FOR_CHUNK,       /* tree_for_chunk, 9x per tree_cell            */
    WG_TREE_BLOCKED,         /* tree_blocked_by_feature                     */
    WG_FEATURE_FOR_CELL,     /* feature_for_cell, nested 9x per caller      */
    WG_ORE,                  /* ore_at                                     */
    WG_NOISE3,               /* noise3                                     */
    WG_FBM2,                 /* fbm2                                       */
    WG_NOISE2,               /* noise2 (count only)                        */
    WG_HASH3,                /* hash3 (count only)                         */
    WG_FOOTPRINT_SH,         /* worldgen_surface_height inside a footprint  */
    WG_PLANT_SH,             /* worldgen_surface_height inside plant rule   */
    WG_COMPONENT_COUNT
};

typedef struct {
    unsigned long long calls;
    unsigned long long early;   /* calls that returned "nothing found" */
    unsigned long long total_ns;
    unsigned long long max_ns;
} WgProbeComp;

static WgProbeComp wg_probe_comp[WG_COMPONENT_COUNT];
static int wg_probe_timing = 0;
static unsigned long long wg_probe_oracle_calls = 0;
/* Scope guard: only work done INSIDE worldgen_block_at is attributed. Without
   it the direct worldgen_surface_height calls the LOD1 derivation makes for
   every one of its 16,384 cells would land in the same bucket as the oracle's
   own, and the section generator would pollute the counts too. */
static int wg_probe_depth = 0;
/* Whole-oracle timing, so a component table has a denominator that is the
   real cost of the call and not the sum of its parts. */
static unsigned long long wg_oracle_total_ns = 0;
static unsigned long long wg_oracle_timed = 0;
static unsigned long long wg_oracle_t0 = 0;
/* feature_for_cell duplication within one oracle call, and the outcome of its
   footprint test. Only counts: nothing here feeds back into the generator. */
#define WG_FFC_KEYS 160
static uint64_t wg_ffc_key[WG_FFC_KEYS];
static int wg_ffc_n;
static unsigned long long wg_ffc_total, wg_ffc_dupe, wg_ffc_max_rep;
static unsigned long long wg_ffc_from_tree, wg_ffc_from_feature;
static unsigned long long wg_ffc_entered, wg_ffc_water, wg_ffc_slope,
    wg_ffc_ok, wg_ffc_samples;
/* Samples taken before the water rejection fired. Tells whether the existing
   scan order already finds a rejecting sample early. */
static unsigned long long wg_ffc_water_samples, wg_ffc_this_eval;
/* Cache operation counters. Incremented, never timed individually: a clock
   read per operation would cost more than the operation. */
static unsigned long long wg_ffc_lookups, wg_ffc_comparisons, wg_ffc_hits,
    wg_ffc_misses, wg_ffc_stores;
/* Diagnostic cache modes. 0 = shipping behaviour; 1 = lookup but never store
   (so it can never hit: isolates the scan); 2 = store but never look up
   (isolates the store); 3 = neither (a faithful no-cache baseline inside the
   probe build, so every mode carries the same probe overhead). */
static int wg_cache_mode = 0;
void wg_probe_set_cache_mode(int mode) { wg_cache_mode = mode; }
/* Timing mask. Timing every site costs more than the oracle itself (measured:
   +147% with the platform clock, +84% with the TSC), because the hottest
   leaves are called a million times per chunk. A pass therefore times only
   the components whose bits are set, and the harness reports the overhead of
   each pass next to its numbers. */
static unsigned long long wg_probe_mask = ~0ull;

/* 1024 buckets of 125 ns, i.e. 0..128 us, plus an overflow bucket. */
#define WG_HIST_BUCKETS 1024
#define WG_HIST_NS 125ull
static uint32_t wg_probe_hist[WG_COMPONENT_COUNT][WG_HIST_BUCKETS];

static int wg_probe_bucket(unsigned long long ns) {
    const unsigned long long b = ns / WG_HIST_NS;
    return b < (WG_HIST_BUCKETS - 1) ? (int)b : (WG_HIST_BUCKETS - 1);
}

void wg_probe_ffc(int tag, int ax, int az) {
    if (!wg_probe_depth) return;
    const uint64_t key = ((uint64_t)(uint32_t)ax << 32) | (uint32_t)az;
    ++wg_ffc_total;
    if (tag == 0) ++wg_ffc_from_tree;
    else ++wg_ffc_from_feature;
    int reps = 0;
    for (int i = 0; i < wg_ffc_n; ++i)
        if (wg_ffc_key[i] == key) ++reps;
    if (reps) ++wg_ffc_dupe;
    if ((unsigned long long)reps + 1ull > wg_ffc_max_rep)
        wg_ffc_max_rep = (unsigned long long)reps + 1ull;
    if (wg_ffc_n < WG_FFC_KEYS) wg_ffc_key[wg_ffc_n++] = key;
}
void wg_probe_ffc_event(int which) {
    if (!wg_probe_depth) return;
    if (which == 0) { ++wg_ffc_entered; wg_ffc_this_eval = 0; }
    else if (which == 1) {
        ++wg_ffc_water;
        wg_ffc_water_samples += wg_ffc_this_eval;
    } else if (which == 2) ++wg_ffc_slope;
    else if (which == 3) ++wg_ffc_ok;
    else { ++wg_ffc_samples; ++wg_ffc_this_eval; }
}
unsigned long long wg_probe_ffc_get(int which) {
    switch (which) {
    case 0: return wg_ffc_total;
    case 1: return wg_ffc_dupe;
    case 2: return wg_ffc_max_rep;
    case 3: return wg_ffc_from_tree;
    case 4: return wg_ffc_from_feature;
    case 5: return wg_ffc_entered;
    case 6: return wg_ffc_water;
    case 7: return wg_ffc_slope;
    case 8: return wg_ffc_ok;
    case 9: return wg_ffc_samples;
    case 10: return wg_ffc_water_samples;
    case 11: return wg_ffc_lookups;
    case 12: return wg_ffc_comparisons;
    case 13: return wg_ffc_hits;
    case 14: return wg_ffc_misses;
    case 15: return wg_ffc_stores;
    default: return 0;
    }
}
void wg_probe_reset(void) {
    memset(wg_probe_comp, 0, sizeof(wg_probe_comp));
    memset(wg_probe_hist, 0, sizeof(wg_probe_hist));
    wg_probe_oracle_calls = 0;
    wg_probe_depth = 0;
    wg_oracle_total_ns = 0;
    wg_oracle_timed = 0;
    wg_ffc_n = 0;
    wg_ffc_total = wg_ffc_dupe = wg_ffc_max_rep = 0;
    wg_ffc_from_tree = wg_ffc_from_feature = 0;
    wg_ffc_entered = wg_ffc_water = wg_ffc_slope = wg_ffc_ok = 0;
    wg_ffc_samples = 0;
    wg_ffc_water_samples = 0;
    wg_ffc_this_eval = 0;
    wg_ffc_lookups = wg_ffc_comparisons = wg_ffc_hits = 0;
    wg_ffc_misses = wg_ffc_stores = 0;
}
unsigned long long wg_probe_oracle_total_ns(void) { return wg_oracle_total_ns; }
unsigned long long wg_probe_oracle_timed(void) { return wg_oracle_timed; }
void wg_probe_set_timing(int on) { wg_probe_timing = on != 0; }
void wg_probe_set_mask(unsigned long long mask) { wg_probe_mask = mask; }
unsigned long long wg_probe_bit(int c) {
    return (c >= 0 && c < WG_COMPONENT_COUNT) ? (1ull << c) : 0ull;
}
unsigned long long wg_probe_oracle_count(void) { return wg_probe_oracle_calls; }
int wg_probe_count(void) { return (int)WG_COMPONENT_COUNT; }
unsigned long long wg_probe_calls(int c) {
    return (c >= 0 && c < WG_COMPONENT_COUNT) ? wg_probe_comp[c].calls : 0;
}
unsigned long long wg_probe_early(int c) {
    return (c >= 0 && c < WG_COMPONENT_COUNT) ? wg_probe_comp[c].early : 0;
}
unsigned long long wg_probe_total_ns(int c) {
    return (c >= 0 && c < WG_COMPONENT_COUNT) ? wg_probe_comp[c].total_ns : 0;
}
unsigned long long wg_probe_max_ns(int c) {
    return (c >= 0 && c < WG_COMPONENT_COUNT) ? wg_probe_comp[c].max_ns : 0;
}
/* Percentile from the histogram. Resolution 125 ns; the top bucket is "or
   more", so p100 reports the true max, not the bucket edge. */
double wg_probe_pct(int c, double p) {
    if (c < 0 || c >= WG_COMPONENT_COUNT) return 0.0;
    unsigned long long n = 0;
    for (int i = 0; i < WG_HIST_BUCKETS; ++i) n += wg_probe_hist[c][i];
    if (!n) return 0.0;
    const unsigned long long want = (unsigned long long)(p * (double)n);
    unsigned long long acc = 0;
    for (int i = 0; i < WG_HIST_BUCKETS; ++i) {
        acc += wg_probe_hist[c][i];
        if (acc > want) {
            if (i == WG_HIST_BUCKETS - 1) return (double)wg_probe_comp[c].max_ns;
            return (double)i * (double)WG_HIST_NS + (double)WG_HIST_NS * 0.5;
        }
    }
    return 0.0;
}
const char *wg_probe_name(int c) {
    static const char *const names[WG_COMPONENT_COUNT] = {
        "surface_height", "biome",       "surface_block",  "column_frozen",
        "terrain",        "tree",        "ground_cover",   "feature",
        "tree_for_chunk", "tree_blocked", "feature_for_cell", "ore",
        "noise3",         "fbm2",        "noise2",         "hash3",
        "footprint_surface_height", "plant_surface_height"};
    return (c >= 0 && c < WG_COMPONENT_COUNT) ? names[c] : "?";
}

/* Look up a component by its name, so a harness never has to duplicate the
   enum. Returns -1 when the name is unknown. */
int wg_probe_index(const char *name) {
    for (int c = 0; c < WG_COMPONENT_COUNT; ++c)
        if (strcmp(wg_probe_name(c), name) == 0) return c;
    return -1;
}

#define WG_TIMED(c)                                                        \
    (wg_probe_timing && ((wg_probe_mask >> (c)) & 1ull) != 0ull)
#define WG_BEGIN(c)                                                        \
    unsigned long long wg_t0_ = 0;                                         \
    do {                                                                   \
        if (wg_probe_depth) {                                              \
            ++wg_probe_comp[(c)].calls;                                    \
            if (WG_TIMED(c)) wg_t0_ = wg_probe_now();                      \
        }                                                                  \
    } while (0)
#define WG_END(c)                                                          \
    do {                                                                   \
        if (wg_probe_depth && WG_TIMED(c)) {                               \
            const unsigned long long d_ = wg_probe_now() - wg_t0_;         \
            wg_probe_comp[(c)].total_ns += d_;                             \
            if (d_ > wg_probe_comp[(c)].max_ns)                            \
                wg_probe_comp[(c)].max_ns = d_;                            \
            ++wg_probe_hist[(c)][wg_probe_bucket(d_)];                     \
        }                                                                  \
    } while (0)
#define WG_COUNT(c)                                                        \
    do {                                                                   \
        if (wg_probe_depth) ++wg_probe_comp[(c)].calls;                    \
    } while (0)
#define WG_EARLY(c)                                                        \
    do {                                                                   \
        if (wg_probe_depth) ++wg_probe_comp[(c)].early;                    \
    } while (0)
#define WG_ORACLE()                                                        \
    do {                                                                   \
        ++wg_probe_oracle_calls;                                           \
        ++wg_probe_depth;                                                  \
        wg_ffc_n = 0;                                                      \
        if (wg_probe_timing) wg_oracle_t0 = wg_probe_now();                \
    } while (0)
#define WG_FFC(tag, ax, az) wg_probe_ffc((tag), (ax), (az))
#define WG_FFC_EVENT(w) wg_probe_ffc_event(w)
#define WG_ORACLE_END()                                                    \
    do {                                                                   \
        if (wg_probe_timing) {                                             \
            wg_oracle_total_ns += wg_probe_now() - wg_oracle_t0;           \
            ++wg_oracle_timed;                                             \
        }                                                                  \
        --wg_probe_depth;                                                  \
    } while (0)

#else /* !MINENANO_WG_PROBE */

#define WG_BEGIN(c) ((void)0)
#define WG_END(c) ((void)0)
#define WG_COUNT(c) ((void)0)
#define WG_EARLY(c) ((void)0)
#define WG_ORACLE() ((void)0)
#define WG_ORACLE_END() ((void)0)
#define WG_FFC(tag, ax, az) ((void)0)
#define WG_FFC_EVENT(w) ((void)0)

#endif /* MINENANO_WG_PROBE */

/* Deterministic terrain generation for the finite 864x864x128 world. Every
   output cell derives from global coordinates, so chunk borders are seams by
   construction: neighboring sections independently compute the same field
   values. No allocation happens during generation.

   Version 3 ("living world") keeps that property and adds, in stamping order:
   ten biomes, five tree species, ground cover (tall grass, flowers,
   mushrooms, sugar cane, cactus, dead bush, snow) and five structure types
   (tower, village with farm and lamps, cabin, desert pyramid, ruin), with
   dwellings in the Beta village look. The single-cell oracle
   worldgen_block_at walks the same rules in the same order, which is what
   tests/test_worldgen_integrity.c verifies cell by cell. */

#define WORLDGEN_WG(v) ((v) == MINENANO_WORLDGEN_VERSION)

/* Layout freeze: tree and structure placement hashes ignore the generator
   version and always roll as version 6 did, so a terrain-rule bump never
   relocates a single tower, tree or pyramid (the v6 bonus-layer comment
   promises exactly this, but version-in-hash broke it on every bump: v7
   silently moved every structure and zeroed pyramids on typical seeds).
   Rules may evolve (clay, rims); positions do not, unless this constant
   moves deliberately with a documented reason. Record/save invalidation
   still keys on the real version, so old stored terrain regenerates. */
#define WORLDGEN_LAYOUT_VERSION 6u

/* ------------------------------------------------------------------------- */
/* Hash / noise helpers (integers only, deterministic across devices)         */
/* ------------------------------------------------------------------------- */

static uint32_t hash_u32(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

static uint32_t hash3(int x, int y, int z, uint32_t salt) {
    WG_COUNT(WG_HASH3);
    return hash_u32((uint32_t)x * 0x9e3779b1u ^ (uint32_t)y * 0x85ebca77u ^
                    (uint32_t)z * 0xc2b2ae3du ^ salt);
}

static uint32_t hash4(int x, int y, int z, uint32_t w, uint32_t salt) {
    return hash_u32((uint32_t)x * 0x9e3779b1u ^ (uint32_t)y * 0x85ebca77u ^
                    (uint32_t)z * 0xc2b2ae3du ^ (uint32_t)w * 0x27d4eb2fu ^
                    salt);
}

static float grid3(int x, int y, int z, uint32_t salt) {
    return (float)(hash3(x, y, z, salt) >> 8) * (1.0f / 16777216.0f);
}

static float smooth_curve(float t) { return t * t * (3.0f - 2.0f * t); }

/* floor without libm; terrain coordinates are small so this is bit-exact. */
static int wg_floorf(float value) {
    const int truncated = (int)value;
    return value < (float)truncated ? truncated - 1 : truncated;
}

static float noise2(float x, float z, uint32_t salt) {
    WG_COUNT(WG_NOISE2);
    const int ix = wg_floorf(x), iz = wg_floorf(z);
    const float fx = smooth_curve(x - (float)ix);
    const float fz = smooth_curve(z - (float)iz);
    const float v00 = grid3(ix, 0, iz, salt), v10 = grid3(ix + 1, 0, iz, salt);
    const float v01 = grid3(ix, 0, iz + 1, salt);
    const float v11 = grid3(ix + 1, 0, iz + 1, salt);
    const float top = v00 + (v10 - v00) * fx;
    const float bottom = v01 + (v11 - v01) * fx;
    return top + (bottom - top) * fz;
}

static float fbm2(float x, float z, uint32_t salt) {
    WG_BEGIN(WG_FBM2);
    const float wg_r_ = noise2(x, z, salt) * 0.62f +
                        noise2(x * 2.03f, z * 2.03f, salt + 1u) * 0.26f +
                        noise2(x * 4.11f, z * 4.11f, salt + 2u) * 0.12f;
    WG_END(WG_FBM2);
    return wg_r_;
}

static float noise3(float x, float y, float z, uint32_t salt) {
    WG_BEGIN(WG_NOISE3);
    const int ix = wg_floorf(x), iy = wg_floorf(y), iz = wg_floorf(z);
    const float fx = smooth_curve(x - (float)ix);
    const float fy = smooth_curve(y - (float)iy);
    const float fz = smooth_curve(z - (float)iz);
    const float c000 = grid3(ix, iy, iz, salt);
    const float c100 = grid3(ix + 1, iy, iz, salt);
    const float c010 = grid3(ix, iy + 1, iz, salt);
    const float c110 = grid3(ix + 1, iy + 1, iz, salt);
    const float c001 = grid3(ix, iy, iz + 1, salt);
    const float c101 = grid3(ix + 1, iy, iz + 1, salt);
    const float c011 = grid3(ix, iy + 1, iz + 1, salt);
    const float c111 = grid3(ix + 1, iy + 1, iz + 1, salt);
    const float x00 = c000 + (c100 - c000) * fx;
    const float x10 = c010 + (c110 - c010) * fx;
    const float x01 = c001 + (c101 - c001) * fx;
    const float x11 = c011 + (c111 - c011) * fx;
    const float y0 = x00 + (x10 - x00) * fy;
    const float y1 = x01 + (x11 - x01) * fy;
    const float wg_r_ = y0 + (y1 - y0) * fz;
    WG_END(WG_NOISE3);
    return wg_r_;
}

/* ------------------------------------------------------------------------- */
/* Height, climate and biome                                                 */
/* ------------------------------------------------------------------------- */

#define SHORE_LEVEL 0.36f
#define SHORE_SLOPE 46.0f
/* Height budget: sea 64, peaks up to 121, floor down to ~10. */
#define HEIGHT_MIN 1
#define HEIGHT_MAX 121
/* Rock and snow lines. Above MOUNTAIN_LEVEL the biome is MOUNTAINS and the
   surface turns to stone; above SNOW_LEVEL it turns white. TREE_LINE keeps
   the peaks bare. */
#define MOUNTAIN_LEVEL 96
/* Climate cut points. The fields are smooth low-frequency noise whose values
   fill roughly 0.2..0.85 across the map (measured with the histogram in
   tests/), so the cuts sit where each class actually gets a share of terrain
   instead of a thin tail: taiga a quarter, warm climates a quarter, and
   desert/jungle/swamp a few percent each. */
#define TAIGA_LEVEL 0.34f      /* below this it is cold */
#define WARM_LEVEL 0.55f       /* above this the hot classes apply */
#define DRY_LEVEL 0.36f        /* hot and this dry: desert */
#define SAVANNA_LEVEL 0.50f    /* hot and dry-ish: savanna */
#define WET_LEVEL 0.56f        /* wet: the warm band's swamp/lowland cut */
#define SWAMP_LEVEL 0.53f      /* wet and warm enough for a temperate swamp */
#define JUNGLE_LEVEL 0.66f     /* hot and this wet: jungle */
#define FOREST_LEVEL 0.54f     /* temperate and this wet: forest */
#define SNOW_LEVEL 104
#define TREE_LINE 106

/* ------------------------------------------------------------------------- */
/* FASE-1 surface-height memo                                              */
/* ------------------------------------------------------------------------- */
/* Baseline (tests/lod_memo_probe.c, docs/LOD_DERIVATION_OPTIMIZATION.md):
   a whole LOD1 window drain issues 46-111M height calls for only ~4-10k
   distinct coords (99.99% repeat). The derivation level itself is disjoint
   (2-wide cells tile without overlap: exactly 1024 unique per chunk), so the
   repeats come from INSIDE the oracle — feature/tree/plant footprint checks
   re-querying the same handful of coords hundreds of thousands of times.
   An exact-key memo inside this function captures all of it transparently:
   a hit returns the identical int for the identical key, so the generated
   world, the LOD cells and every frame are unchanged by construction.
   Pure function of (seed, version, x, z): entries need no invalidation, a
   seed/version switch simply misses on the tag. The zero-init tag carries
   version 0, which never passes the WORLDGEN_WG guard below, so it can never
   false-hit. Cost: 512 x 20 B = 10 KiB static. */
#ifndef SH_MEMO_BITS
#define SH_MEMO_BITS 9
#endif
#define SH_MEMO_SIZE (1u << SH_MEMO_BITS)
#define SH_MEMO_MASK (SH_MEMO_SIZE - 1u)

typedef struct {
    uint32_t seed;
    uint32_t version;
    int32_t x;
    int32_t z;
    int32_t value;
} ShMemoEntry;

static ShMemoEntry sh_memo[SH_MEMO_SIZE];
static int sh_memo_enabled = 1; /* adopted FASE-1 (2.17x derivation, 0px) */
static uint64_t sh_memo_calls = 0;
static uint64_t sh_memo_hits = 0;
static uint64_t sh_memo_misses = 0;

static uint32_t sh_memo_index(uint32_t seed, uint32_t version, int x, int z) {
    uint32_t h = (uint32_t)x * 0x9E3779B1u ^ (uint32_t)z * 0x85EBCA77u ^
                 seed * 0xC2B2AE35u ^ version * 0x27D4EB2Fu;
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    return h & SH_MEMO_MASK;
}

void worldgen_memo_enable(int enabled) { sh_memo_enabled = enabled != 0; }

void worldgen_memo_stats(uint64_t *calls, uint64_t *hits, uint64_t *misses) {
    if (calls) *calls = sh_memo_calls;
    if (hits) *hits = sh_memo_hits;
    if (misses) *misses = sh_memo_misses;
}

void worldgen_memo_reset_stats(void) {
    sh_memo_calls = 0;
    sh_memo_hits = 0;
    sh_memo_misses = 0;
}

int worldgen_surface_height(uint32_t seed, uint32_t version, int global_x,
                            int global_z) {
    if (!WORLDGEN_WG(version)) return WORLDGEN_UNSUPPORTED_VERSION;
    if (global_x < 0 || global_x >= WORLD_WIDTH || global_z < 0 ||
        global_z >= WORLD_DEPTH)
        return WORLDGEN_INVALID_COORD;
    ++sh_memo_calls;
    if (sh_memo_enabled) {
        ShMemoEntry *entry =
            &sh_memo[sh_memo_index(seed, version, global_x, global_z)];
        if (entry->seed == seed && entry->version == version &&
            entry->x == global_x && entry->z == global_z) {
            ++sh_memo_hits;
            return entry->value;
        }
        ++sh_memo_misses;
    }
    const float fx = (float)global_x, fz = (float)global_z;
    const float continent = fbm2(fx * 0.0068f, fz * 0.0068f, seed);
    const float detail = fbm2(fx * 0.031f, fz * 0.031f, seed ^ 0x51ed2701u);
    const float ridge = fbm2(fx * 0.0115f + 37.0f, fz * 0.0115f + 91.0f,
                             seed ^ 0x2545f491u);
    float height;
    if (continent < SHORE_LEVEL) {
        /* Ocean floor slopes down gently without abrupt ledges */
        const float depth = (SHORE_LEVEL - continent) * 28.0f;
        height = (float)WORLD_SEA_LEVEL - depth + detail * 2.0f;
    } else {
        /* Coast and inland (v5 smooth coast): Beta 1.7.3 beaches rise 1-3
           blocks over a wide sand band, then grass takes over on gentle
           hills. v4's 0.07 band + linear ridge blend cut the full hill
           relief in over ~10 blocks, drawing the 5-block cliff at the sand
           line. v5 doubles the band to 0.14 (~20 blocks), caps the sand
           ramp at 2.0 with a gentler 16x slope, and delays the ridge with
           a quadratic blend*blend so the first blocks past the waterline
           stay almost flat. Detail breathes 2.0 -> 5.0 instead of 2.0 ->
           6.0 to keep the dune line from bumping into a wall. */
        const float dist = continent - SHORE_LEVEL;
        float inland = dist / 0.14f;
        if (inland > 1.0f) inland = 1.0f;
        const float blend = inland * inland * (3.0f - 2.0f * inland); /* smoothstep */
        const float ridge_gate = blend * blend; /* hills wait for dry sand */
        float beach_ramp = dist * 16.0f;
        if (beach_ramp > 2.0f) beach_ramp = 2.0f;

        /* v8 crags: jagged high country in the era's stepped profile. Two
           parts, both gated on high ridge under the hill gate so beaches,
           plains and the spawn countryside keep their v7 bytes bit for
           bit — only the high country changes:
           - a ridged noise at ~9-block wavelength whose V valleys fall
             2-3 blocks per column where the smooth terms never exceed
             one;
           - terracing to 3-block strata on the same gate, which stacks
             those gradients into the era's staircase faces.
           Those faces are what the slope rule turns to stone and what the
           springs pour over. Amplitudes fit under the old maximum (no new
           pressure on the 121 clamp). No libm in this unit: the absolute
           value and the stratum floor are by hand (wg_floorf). */
        float crag = 0.0f;
        float ridge_weight = 1.0f;
        float crag_w = 0.0f;
        if (ridge_gate > 0.0f && ridge > 0.5f) {
            float w = (ridge - 0.5f) * 3.0f;
            float cn, ax;
            if (w > 1.0f) w = 1.0f;
            cn = noise2(fx * 0.11f + 11.0f, fz * 0.11f + 7.0f,
                        seed ^ 0xc9a6u);
            ax = 2.0f * cn - 1.0f;
            if (ax < 0.0f) ax = -ax;
            crag = (1.0f - ax - 0.55f) * 22.0f * w;
            ridge_weight = 1.0f - 0.4f * w;
            crag_w = w;
        }
        height = (float)WORLD_SEA_LEVEL + beach_ramp + detail * (2.0f + 3.0f * blend) +
                 ridge_gate * (ridge * ridge * 22.0f * ridge_weight + crag) +
                 blend * dist * (SHORE_SLOPE - 16.0f);
        if (crag_w > 0.0f && height > (float)(WORLD_SEA_LEVEL + 4)) {
            /* Stratum snap: pull the column down to its 3-block ledge when
               it sits in the lower part of one, leaving the risers sharp. */
            float q = (height - (float)WORLD_SEA_LEVEL) / 3.0f;
            float qi = (float)wg_floorf(q);
            if (q - qi < 0.45f)
                height = (float)WORLD_SEA_LEVEL + qi * 3.0f;
        }
    }
    int result = (int)(height + 0.5f);
    if (result < HEIGHT_MIN) result = HEIGHT_MIN;
    if (result > HEIGHT_MAX) result = HEIGHT_MAX;
    if (sh_memo_enabled) {
        ShMemoEntry *entry =
            &sh_memo[sh_memo_index(seed, version, global_x, global_z)];
        entry->seed = seed;
        entry->version = version;
        entry->x = global_x;
        entry->z = global_z;
        entry->value = result;
    }
    return result;
}

/* Height decides the coastal and alpine classes, the two climate fields the
   inland ones. Order counts: a cold shallow shore is a frozen taiga shore,
   not a warm beach. */
static uint8_t biome_classify(float temperature, float moisture, int height) {
    if (height <= WORLD_SEA_LEVEL - 2) return (uint8_t)BIOME_OCEAN;
    /* v5: beach band widened SEA+2 -> SEA+3 so the sand has room to feather
       into grass instead of ending in a one-block stripe at a cliff foot.
       Cold shores stay frozen taiga, as before. */
    if (height <= WORLD_SEA_LEVEL + 3)
        return temperature < TAIGA_LEVEL ? (uint8_t)BIOME_TAIGA
                                         : (uint8_t)BIOME_BEACH;
    if (height >= MOUNTAIN_LEVEL) return (uint8_t)BIOME_MOUNTAINS;
    if (temperature < TAIGA_LEVEL) {
        /* Deep-cold dry corner: Beta ice desert — flat, treeless, frozen.
           Kept wide on purpose: the fields cluster, so a tight corner
           would barely exist on most seeds. */
        if (temperature < 0.31f && moisture < 0.47f)
            return (uint8_t)BIOME_ICE_PLAINS;
        /* Cold climates: snowy taiga with spruce forests vs vast frozen tundra */
        return moisture > 0.45f ? (uint8_t)BIOME_TAIGA : (uint8_t)BIOME_TUNDRA;
    }
    if (temperature > WARM_LEVEL) {
        if (moisture < DRY_LEVEL) return (uint8_t)BIOME_DESERT;
        if (moisture < SAVANNA_LEVEL) return (uint8_t)BIOME_SAVANNA;
        if (moisture > JUNGLE_LEVEL) return (uint8_t)BIOME_JUNGLE;
        if (moisture > WET_LEVEL && height <= WORLD_SEA_LEVEL + 6)
            return (uint8_t)BIOME_SWAMP;
        return (uint8_t)BIOME_PLAINS;
    }
    if (temperature > 0.42f && moisture > SWAMP_LEVEL &&
        height <= WORLD_SEA_LEVEL + 6)
        return (uint8_t)BIOME_SWAMP;
    /* Warm-wet temperate pocket: Beta seasonal forest, oak and birch under a
       warmer green. Sits above the swamp line so marshes keep their rules. */
    if (temperature >= 0.48f && moisture > FOREST_LEVEL && moisture <= 0.62f)
        return (uint8_t)BIOME_SEASONAL;
    if (moisture > FOREST_LEVEL) return (uint8_t)BIOME_FOREST;
    /* Dry temperate steppe: Beta shrubland between meadow and waste. */
    if (moisture >= 0.36f && moisture < 0.46f)
        return (uint8_t)BIOME_SHRUBLAND;
    return (uint8_t)BIOME_PLAINS;
}

/* Biome memo: the same exact-key scheme as sh_memo above, for the same
   reason. Tree candidates, feature centres, plant rules and the section
   field all ask for the biome of columns they already asked about, and each
   miss is two fbm2 (six noise2) plus a height lookup. Pure function of
   (seed, version, x, z): a hit returns the identical byte. Version 0 in the
   zero-init tag never passes WORLDGEN_WG, so it cannot false-hit. Follows
   worldgen_memo_enable so the A/B arm turns every memo off at once.
   Cost: 512 x 20 B = 10 KiB static. */
typedef struct {
    uint32_t seed;
    uint32_t version;
    int32_t x;
    int32_t z;
    uint8_t value;
} BiomeMemoEntry;

static BiomeMemoEntry biome_memo[SH_MEMO_SIZE];

static uint8_t biome_compute(uint32_t seed, uint32_t version, int global_x,
                             int global_z);

uint8_t worldgen_biome_at(uint32_t seed, uint32_t version, int global_x,
                          int global_z) {
    if (!WORLDGEN_WG(version)) return (uint8_t)BIOME_PLAINS;
    if (!sh_memo_enabled)
        return biome_compute(seed, version, global_x, global_z);
    BiomeMemoEntry *entry =
        &biome_memo[sh_memo_index(seed ^ 0xb10e5u, version, global_x,
                                  global_z)];
    if (entry->seed == seed && entry->version == version &&
        entry->x == global_x && entry->z == global_z)
        return entry->value;
    const uint8_t value = biome_compute(seed, version, global_x, global_z);
    entry->seed = seed;
    entry->version = version;
    entry->x = global_x;
    entry->z = global_z;
    entry->value = value;
    return value;
}

static uint8_t biome_compute(uint32_t seed, uint32_t version, int global_x,
                             int global_z) {
    const float fx = (float)global_x, fz = (float)global_z;
    /* Separate climate fields so inland biome borders ignore height borders. */
    const float temperature = fbm2(fx * 0.0052f + 511.0f, fz * 0.0052f + 97.0f,
                                   seed ^ 0x2f9e44c9u);
    const float moisture = fbm2(fx * 0.0068f - 313.0f, fz * 0.0068f + 41.0f,
                                seed ^ 0x77a1b3d0u);
    const int height = worldgen_surface_height(seed, version, global_x,
                                               global_z);
    if (height < 0) return (uint8_t)BIOME_PLAINS;
    return biome_classify(temperature, moisture, height);
}

const char *worldgen_biome_name(uint8_t biome) {
    switch (biome) {
    case BIOME_FOREST: return "FOREST";
    case BIOME_DESERT: return "DESERT";
    case BIOME_TAIGA: return "TAIGA";
    case BIOME_TUNDRA: return "TUNDRA";
    case BIOME_SWAMP: return "SWAMP";
    case BIOME_JUNGLE: return "JUNGLE";
    case BIOME_SAVANNA: return "SAVANNA";
    case BIOME_MOUNTAINS: return "MOUNTAINS";
    case BIOME_OCEAN: return "OCEAN";
    case BIOME_BEACH: return "BEACH";
    case BIOME_SHRUBLAND: return "SHRUBLAND";
    case BIOME_SEASONAL: return "SEASONAL";
    case BIOME_ICE_PLAINS: return "ICE PLAINS";
    default: return "PLAINS";
    }
}

/* Packed 0xRRGGBB tints. The raycaster looks these up from the cached biome
   mask, so no noise is evaluated in the per-pixel loop.

   These are the era's own colormap values for its biome grid — the colour set a
   grass block's texture was multiplied by, and the set a leaf block's was. They
   are colours of a *neutral* detail layer's multiply, not colours to blend an
   already-green texture toward (see tint_neutral in the renderer), which is why
   they read as olive rather than as the vivid green a texture is drawn in. The
   plains pair is the anchor: 0x91bd59 grass, 0x77ab2f foliage. */
uint32_t worldgen_grass_tint(uint8_t biome) {
    switch (biome) {
    case BIOME_FOREST: return 0x79c05au;
    case BIOME_DESERT: return 0xbfb755u;
    case BIOME_TAIGA:  return 0x86b783u;
    case BIOME_TUNDRA: return 0x80b497u;
    case BIOME_SWAMP:  return 0x6a7039u;
    case BIOME_JUNGLE: return 0x59c93cu;
    case BIOME_SAVANNA: return 0xbfb755u;
    case BIOME_MOUNTAINS: return 0x8ab689u;
    case BIOME_OCEAN: return 0x8eb971u;
    case BIOME_BEACH: return 0x91bd59u;
    case BIOME_SHRUBLAND: return 0xa3b154u;
    case BIOME_SEASONAL: return 0x86c447u;
    case BIOME_ICE_PLAINS: return 0x9fc3a8u;
    default:           return 0x91bd59u;   /* plains */
    }
}

uint32_t worldgen_leaf_tint(uint8_t biome) {
    switch (biome) {
    case BIOME_FOREST: return 0x59ae30u;
    case BIOME_DESERT: return 0xaea42au;
    case BIOME_TAIGA:  return 0x68a464u;
    case BIOME_TUNDRA: return 0x609e70u;
    case BIOME_SWAMP:  return 0x6a7039u;
    case BIOME_JUNGLE: return 0x30bb0bu;
    case BIOME_SAVANNA: return 0xaea42au;
    case BIOME_MOUNTAINS: return 0x6da36bu;
    case BIOME_OCEAN: return 0x71a74du;
    case BIOME_BEACH: return 0x77ab2fu;
    case BIOME_SHRUBLAND: return 0x87a132u;
    case BIOME_SEASONAL: return 0x6fa02cu;
    case BIOME_ICE_PLAINS: return 0x7fae8eu;
    default:           return 0x77ab2fu;   /* plains */
    }
}

/* ------------------------------------------------------------------------- */
/* Terrain cell                                                              */
/* ------------------------------------------------------------------------- */

/* Classic ore veins as deterministic 3x2x3 patches, each thinned to about
   half its cells by a per-cell hash so a vein reads as a blob (~9 blocks)
   rather than a box. v10 matches Beta 1.7.3's populate pass by height range
   and by the measured mean count per 16x16 chunk column (tests/
   terrain_census.c; Beta references in docs/PERF_WORLDGEN_PASS.md):
   coal any depth ~140, iron y<=63 ~77, gold y<=31 ~8, redstone y<=15 ~25,
   diamond y<=15 ~3, lapis y<=30 ~3.4. v9 capped iron at y 32 and drew a
   tenth of Beta's iron, a fifth of its redstone and a third of its
   diamonds. The scarce ores are tested first, so a patch two rolls claim
   keeps the scarce one; coal moved into the same vein scheme (v9 scattered
   it as single cells). */
static uint8_t ore_at(int x, int y, int z, uint32_t salt) {
    const int gx = x / 3, gy = y / 2, gz = z / 3;
    if (hash3(x, y, z, salt ^ 0x0e1au) & 1u) return BLOCK_AIR;
    if (y <= 15 && hash3(gx, gy, gz, salt ^ 0x31u) % 430u == 0u)
        return BLOCK_DIAMOND_ORE;
    if (y <= 30 && hash3(gx, gy, gz, salt ^ 0x79u) % 870u == 0u)
        return BLOCK_LAPIS_ORE;
    if (y <= 31 && hash3(gx, gy, gz, salt ^ 0x97u) % 375u == 0u)
        return BLOCK_GOLD_ORE;
    if (y <= 15 && hash3(gx, gy, gz, salt ^ 0x53u) % 54u == 0u)
        return BLOCK_REDSTONE_ORE;
    if (y <= 63 && hash3(gx, gy, gz, salt ^ 0xb5u) % 81u == 0u)
        return BLOCK_IRON_ORE;
    if (hash3(gx, gy, gz, salt) % 52u == 0u) return BLOCK_COAL_ORE;
    return BLOCK_AIR;
}

/* Snow cover turns the surface block white in taiga patches and above the
   snow line on mountains, nowhere else. Ground cover consults the same rule,
   so no blade of grass grows out of the snow. The mountain line is feathered
   (102-105 by hash) so the white cap dissolves into rock instead of drawing
   a contour. */
/* Snow cover turns the surface block white across all cold biomes (taiga,
   tundra) and above the snow line on mountains. Ground cover consults the same rule,
   so no blade of grass grows out of the snow. The mountain line is feathered
   (102-105 by hash) so the white cap dissolves into rock instead of drawing
   a contour. */
static int snow_covered(int gx, int gz, int height, uint8_t biome,
                        uint32_t seed) {
    if (biome == BIOME_MOUNTAINS) {
        if (height >= SNOW_LEVEL + 2) return 1;
        if (height >= SNOW_LEVEL - 2)
            return (int)(hash3(gx, 0, gz, seed ^ 0x2d1f7a55u) % 100u) <
                   (height - (SNOW_LEVEL - 3)) * 25;
        return 0;
    }
    if (biome == BIOME_TAIGA || biome == BIOME_TUNDRA ||
        biome == BIOME_ICE_PLAINS)
        return height > WORLD_SEA_LEVEL;
    return 0;
}

/* Surface block of a column: one rule shared by every cell of that column and
   by the ground-cover pass, so the two can never disagree. Shores feather:
   the beach band is patchy (sand holds ~3 in 4 columns at the waterline and
   thins upward into grass), and sand/gravel dabs spill a few blocks above
   the waterline on any biome, so coasts read as patches rather than as a
   painted stripe. All of it is one hash per column. */
/* Steepest height step to the four neighbours, in blocks. Reads through the
   memoized surface function, so repeated columns cost nothing and the oracle
   and the section stamp always agree. */
static int column_slope(uint32_t seed, uint32_t version, int gx, int gz,
                        int height) {
    static const int DX[4] = {1, -1, 0, 0};
    static const int DZ[4] = {0, 0, 1, -1};
    int slope = 0;
    for (int n = 0; n < 4; ++n) {
        const int hx = gx + DX[n], hz = gz + DZ[n];
        int h, d;
        if (hx < 0 || hx >= WORLD_WIDTH || hz < 0 || hz >= WORLD_DEPTH)
            continue;
        h = worldgen_surface_height(seed, version, hx, hz);
        if (h < 0) continue;
        d = height - h;
        if (d < 0) d = -d;
        if (d > slope) slope = d;
    }
    return slope;
}

static uint8_t column_surface_block(int gx, int gz, int height, uint8_t biome,
                                    uint32_t seed, uint32_t version) {
    if (height <= WORLD_SEA_LEVEL)
        return (biome == BIOME_TAIGA || biome == BIOME_TUNDRA ||
                biome == BIOME_ICE_PLAINS)
                   ? BLOCK_GRAVEL
                   : BLOCK_SAND;   /* sea floor */
    if (biome == BIOME_DESERT) return BLOCK_SAND;
    if (biome == BIOME_BEACH) {
        /* Patchy upper beach (v5): the waterline holds sand, +2 is mostly
           sand with grass bleeding in, +3 is mostly grass with sand
           lingering — a Beta-style feather, never a painted stripe. */
        if (height == WORLD_SEA_LEVEL + 1)
            return (hash3(gx, 0, gz, seed ^ 0xbeac4u) % 100u) < 82u
                       ? BLOCK_SAND
                       : BLOCK_GRASS;
        if (height == WORLD_SEA_LEVEL + 2)
            return (hash3(gx, 0, gz, seed ^ 0xbeac4u) % 100u) < 55u
                       ? BLOCK_SAND
                       : BLOCK_GRASS;
        if (height == WORLD_SEA_LEVEL + 3)
            return (hash3(gx, 0, gz, seed ^ 0xbeac4u) % 100u) < 25u
                       ? BLOCK_SAND
                       : BLOCK_GRASS;
        return BLOCK_SAND;
    }
    /* v8 crags: a steep face sheds grass and snow and shows rock, the way the
       era's cliffs band grey across green hills. Gated above the shore so
       beaches and the sea floor never pay the four neighbour reads. The
       measured high-country face distribution peaks at steps of 1-2, so 3
       catches the steepest hundredth while 4 would catch almost nothing. */
    if (height > WORLD_SEA_LEVEL + 1 &&
        column_slope(seed, version, gx, gz, height) >= 3)
        return BLOCK_STONE;
    if (snow_covered(gx, gz, height, biome, seed)) return BLOCK_SNOW_BLOCK;
    if (biome == BIOME_MOUNTAINS && height >= MOUNTAIN_LEVEL) return BLOCK_STONE;
    if (height >= WORLD_SEA_LEVEL + 2 && height <= WORLD_SEA_LEVEL + 5) {
        const uint32_t shore = hash3(gx, 0, gz, seed ^ 0x5a0au);
        if (shore % 97u < 3u) return BLOCK_SAND;
        if (shore % 101u < 2u) return BLOCK_GRAVEL;
    }
    return BLOCK_GRASS;
}

/* Frozen shallows: a cold column whose floor is under water grows an ice
   sheet on the sea-level cell. */
static int column_frozen(int height, uint8_t biome) {
    return (biome == BIOME_TAIGA || biome == BIOME_TUNDRA ||
            biome == BIOME_ICE_PLAINS) &&
           height <= WORLD_SEA_LEVEL;
}

/* Terrain-only classification for one cell. Trees, ground cover and
   structures are applied afterwards by both the oracle and the section
   generator using the same rules. `sandy` follows the column's surface block
   so an ocean floor keeps its sand/sandstone column. */
static void terrain_cell(int gx, int gy, int gz, int height, uint8_t biome,
                         uint8_t surface_block, int frozen, uint32_t cave_salt,
                         uint32_t ore_salt, uint8_t *out) {
    if (gy == 0) {
        *out = BLOCK_BEDROCK;
        return;
    }
    /* Bedrock floor tapers 1-4 like the era's (y=0 always holds, so the
       y=0-everywhere test still passes); the flat slab is gone. */
    if (gy <= 4 &&
        hash3(gx, gy, gz, cave_salt ^ 0xbed0u) % 5u < (unsigned)(5 - gy)) {
        *out = BLOCK_BEDROCK;
        return;
    }
    /* Clay blobs: one 4x4-block cell in eight, on sandy shallows, top two
       cells. The era drops clay discs where water meets sand, always
       submerged — never capping an exposed shore, or a plant anchored on
       the computed sand would stand on stamped clay. This is the
       oracle-pure version — no neighbour reads, one hash per candidate
       cell, and it runs before the carve/ore rules it cannot overlap. */
    if ((surface_block == BLOCK_SAND || surface_block == BLOCK_SANDSTONE) &&
        gy >= height - 1 && gy <= height &&
        height >= WORLD_SEA_LEVEL - 3 && height <= WORLD_SEA_LEVEL) {
        const int bx = gx / 4, bz = gz / 4;
        if (hash3(bx, 0, bz, ore_salt ^ 0xc1au) % 8u == 0u) {
            *out = BLOCK_CLAY;
            return;
        }
    }
    if (gy > height) {
        if (gy > WORLD_SEA_LEVEL) {
            *out = BLOCK_AIR;
        } else if (frozen && gy == WORLD_SEA_LEVEL) {
            *out = BLOCK_ICE;
        } else {
            *out = BLOCK_WATER;
        }
        return;
    }
    const int sandy = surface_block == BLOCK_SAND ||
                      surface_block == BLOCK_SANDSTONE;
    if (gy < height - 3 && gy > 1) {
        const float cave = noise3((float)gx * 0.075f, (float)gy * 0.11f,
                                  (float)gz * 0.075f, cave_salt) * 0.68f +
                           noise3((float)gx * 0.16f, (float)gy * 0.24f,
                                  (float)gz * 0.16f, cave_salt + 1u) * 0.32f;
        if (cave > 0.63f) {
            /* v10: Beta's carver floods every cave cell at y <= 10 with
               lava, the era's deep-cave lava lakes and the reason diamond
               runs sit at y 11-12. */
            *out = gy <= 10 ? BLOCK_STATIONARY_LAVA : BLOCK_AIR;
            return;
        }
        WG_BEGIN(WG_ORE);
        const uint8_t ore = ore_at(gx, gy, gz, ore_salt);
        WG_END(WG_ORE);
        if (ore != BLOCK_AIR) {
            *out = ore;
            return;
        }
    }
    if (gy == height) {
        *out = surface_block;
        return;
    }
    /* Topsoil depth breathes 3-5 dirt-equivalents under the surface by column
       (the era varies it with its stone noise); sand caps keep sand over
       sandstone. The +0 case is byte-identical to the old fixed rule. */
    const int dirt_extra = (int)(hash3(gx, 0, gz, ore_salt ^ 0xd1au) % 3u);
    if (gy >= height - 3 - dirt_extra) {
        *out = sandy ? BLOCK_SAND : BLOCK_DIRT;
        return;
    }
    if (sandy && gy >= height - 6 - dirt_extra) {
        *out = BLOCK_SANDSTONE;
        return;
    }
    (void)biome;
    *out = BLOCK_STONE;
}

/* ------------------------------------------------------------------------- */
/* Lakes                                                                   */
/* ------------------------------------------------------------------------- */

/* Water and lava pools in the era's style: a squashed ellipsoid bowl with a
   dressed rim, only where banks hold it. One candidate per chunk (water on
   2 of 8 chunk hashes, lava on 1 of 8), sunk 2-4 below the local surface so
   shorelines form instead of craters. Everything is a pure function of
   (seed, version, coordinates): the oracle scans the 3x3 chunk neighbourhood
   per cell, the section stamp walks each candidate's clamped box, and both
   run the same core below. Never touches bedrock, never builds above the
   local terrain surface, never fills where a bank is missing. */
typedef struct {
    int ox, oz, cy, wy, rx, rz, ry;
    uint8_t lava;
} LakeDisc;

/* Forward: ground-cover anchor, defined with the other cover rules below.
   The lake rim consults it so a stone/gravel lip never stamps over the
   ground a plant was anchored on (same call both paths make later). */
typedef struct {
    uint8_t block;   /* BLOCK_* of the plant, or BLOCK_AIR for "nothing". */
    uint8_t count;   /* Stacked blocks above the surface (1..3). */
} PlantAnchor;

static int plant_for_column(uint32_t seed, uint32_t version, int gx, int gz,
                            int surface, uint8_t surface_block, uint8_t biome,
                            PlantAnchor *out);

static int lake_for_chunk(uint32_t seed, uint32_t version, int cx, int cz,
                          LakeDisc *out) {
    if (!out || cx < 0 || cx >= WORLD_CHUNKS_X || cz < 0 || cz >= WORLD_CHUNKS_Z)
        return 0;
    const uint32_t h = hash3(cx, 0, cz, seed ^ 0x1a4e5u);
    const unsigned kind = h % 8u;
    uint8_t lava;
    if (kind <= 1u) lava = 0;
    else if (kind == 2u) lava = 1;
    else return 0;
    const int ox = cx * 16 + (int)((h >> 8) % 16u);
    const int oz = cz * 16 + (int)((h >> 16) % 16u);
    const int ground = worldgen_surface_height(seed, version, ox, oz);
    if (ground < 0) return 0;
    if (!lava && ground <= WORLD_SEA_LEVEL + 1) return 0;  /* water on land */
    int cy = ground - 2 - (int)((h >> 20) % 3u);
    if (lava) {
        /* v10: Beta keeps lava lakes underground - its depth roll lands
           under the terrain almost always and a lake above sea level is
           allowed one time in ten - so a lava pool on open grass is a rare
           find, not one chunk in eight. The other nine sink into a buried
           pocket (lava floor, air above) that caves and mines run into. */
        const uint32_t d = hash3(cx, 1, cz, seed ^ 0x1a4e5u);
        if (d % 10u != 0u) {
            const int deepest = ground - 10 < 60 ? ground - 10 : 60;
            if (deepest < 8) return 0;
            cy = 8 + (int)((d >> 8) % (uint32_t)(deepest - 7));
        }
    }
    if (cy < 6) return 0;
    out->ox = ox;
    out->oz = oz;
    out->cy = cy;
    out->wy = cy + 1;
    out->rx = 2 + (int)((h >> 24) % 3u);
    out->rz = 2 + (int)((h >> 28) % 3u);
    out->ry = 2;
    out->lava = lava;
    return 1;
}

/* The shared core: 1 + filled cell, 0 = untouched. `height` is this column's
   terrain surface, `cur` what the earlier layers left here. The stone/gravel
   rim ring consults the ground-cover anchor first: stamping rock over the
   ground a plant was anchored on would strand it on incompatible material,
   so a claimed column keeps its computed surface instead. */
static int lake_disc_cell(uint32_t seed, uint32_t version, const LakeDisc *d,
                          int gx, int gy, int gz, int height,
                          uint8_t surface_block, uint8_t biome, uint8_t cur,
                          uint8_t *out) {
    const int dx = gx - d->ox, dz = gz - d->oz, dy = gy - d->cy;
    if (dx < -d->rx - 1 || dx > d->rx + 1 || dz < -d->rz - 1 ||
        dz > d->rz + 1 || dy < -d->ry - 1 || dy > d->ry + 1)
        return 0;
    if (gy > height || cur == BLOCK_BEDROCK) return 0;
    const float q = (float)(dx * dx) / (float)(d->rx * d->rx) +
                    (float)(dy * dy) / (float)(d->ry * d->ry) +
                    (float)(dz * dz) / (float)(d->rz * d->rz);
    if (q < 1.0f) {
        /* Still water needs banks: every lateral neighbour must stand above
           the waterline, or the whole bowl is refused (no waterfalls). */
        static const int NX[4] = {1, -1, 0, 0};
        static const int NZ[4] = {0, 0, 1, -1};
        for (int n = 0; n < 4; ++n) {
            const int hx = gx + NX[n], hz = gz + NZ[n];
            int nh;
            if (hx < 0 || hx >= WORLD_WIDTH || hz < 0 || hz >= WORLD_DEPTH)
                return 0;
            nh = worldgen_surface_height(seed, version, hx, hz);
            if (nh <= d->wy) return 0;
        }
        *out = gy <= d->wy ? (d->lava ? BLOCK_STATIONARY_LAVA : BLOCK_WATER)
                           : BLOCK_AIR;
        return 1;
    }
    if (q < 1.44f && gy == height && height > WORLD_SEA_LEVEL) {
        PlantAnchor claimed;
        if (plant_for_column(seed, version, gx, gz, height, surface_block,
                             biome, &claimed))
            return 0;
        if (d->lava) {
            *out = BLOCK_STONE;
            return 1;
        }
        *out = (hash3(gx, 0, gz, seed ^ 0x917u) & 1u) ? BLOCK_GRAVEL
                                                      : BLOCK_SAND;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Waterfalls                                                                */
/* ------------------------------------------------------------------------- */

/* Mountain springs in the era's style: a rare chunk candidate pours a
   one-wide column of flowing water down a cliff face, from the lip to the
   base. The lakes above refuse bank-less bowls ("no waterfalls"); this is
   the complementary feature that puts falling water on cliffs instead.
   Pure (seed, version, coordinates): the oracle scans the 3x3 chunk
   neighbourhood per cell, the section stamp walks the candidate's clamped
   column, both through fall_cell below. Only air and leaves are replaced,
   so a fall carves through a canopy the way the era's do without ever
   erasing a trunk, a build or another water body. */
typedef struct {
    int x, z;       /* fall column */
    int top;        /* lip level (inclusive) */
    int bottom;     /* base level (inclusive) */
} FallLine;

/* Column-anchored springs: the lip column itself rolls the dice (1 in 32),
   so steep lips anywhere on the map can pour without a chunk scan. Measured
   on the release seed, drops of 5+ over three columns exist on a few hundred
   high-country columns — rare enough to stay special, common enough to find.
   Downhill is measured three out so the lip stands back from the edge
   instead of pouring onto its own slope; the water hugs the face one step
   down from the lip. */
static int fall_for_column(uint32_t seed, uint32_t version, int gx, int gz,
                           FallLine *out) {
    static const int DX[4] = {1, -1, 0, 0};
    static const int DZ[4] = {0, 0, 1, -1};
    int lip, best = -1, best_drop = 0, n;
    int fx, fz, surf, floor;
    if (!out || gx < 0 || gx >= WORLD_WIDTH || gz < 0 || gz >= WORLD_DEPTH)
        return 0;
    if (hash3(gx, 0, gz, seed ^ 0xfa11u) % 32u != 0u) return 0;
    lip = worldgen_surface_height(seed, version, gx, gz);
    if (lip <= WORLD_SEA_LEVEL + 8 || lip > HEIGHT_MAX - 3) return 0;
    for (n = 0; n < 4; ++n) {
        const int hx = gx + 3 * DX[n], hz = gz + 3 * DZ[n];
        int hh, drop;
        if (hx < 0 || hx >= WORLD_WIDTH || hz < 0 || hz >= WORLD_DEPTH)
            continue;
        hh = worldgen_surface_height(seed, version, hx, hz);
        if (hh < 0) continue;
        drop = lip - hh;
        if (drop > best_drop) {
            best_drop = drop;
            best = n;
        }
    }
    if (best < 0 || best_drop < 5) return 0;
    fx = gx + DX[best];
    fz = gz + DZ[best];
    surf = worldgen_surface_height(seed, version, fx, fz);
    if (surf < 0) return 0;
    /* Visible length above the base (or above the sea, when the cliff meets
       the ocean): stubs under four blocks read as leaks, not falls. */
    floor = surf > WORLD_SEA_LEVEL ? surf : WORLD_SEA_LEVEL;
    if (lip - floor < 4) return 0;
    out->x = fx;
    out->z = fz;
    out->top = lip;
    out->bottom = surf + 1;
    return 1;
}

/* 1 + claims the cell (writes *out), 0 = untouched. */
static int fall_cell(const FallLine *fall, int gx, int gy, int gz,
                     uint8_t cur, uint8_t *out) {
    if (gx != fall->x || gz != fall->z || gy < fall->bottom ||
        gy > fall->top)
        return 0;
    if (cur != BLOCK_AIR && cur != BLOCK_LEAVES &&
        cur != BLOCK_BIRCH_LEAVES && cur != BLOCK_SPRUCE_LEAVES)
        return 0;
    *out = BLOCK_FLOWING_WATER;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Dungeons                                                                  */
/* ------------------------------------------------------------------------- */

/* The era's monster dungeons: a cobblestone room dug into solid rock beside a
   cave, with a monster spawner in the middle and one or two chests against
   the walls. Eight tries per chunk, like the era's populator; a try is
   kept only when the room fits the rock the way the era demands:
     - the floor and ceiling layers are solid rock under every column of the
       footprint (walls included), and no water or lava touches the room;
     - 1..5 wall cells at floor level open into a cave (that is what makes a
       dungeon something you find from a cave and not a sealed vault);
     - no earlier try (lower chunk/try index) that is itself valid overlaps
       it, so two rooms never share a cell.
   The interior is 5x5 to 7x7 (half-extent 2..3) and 3 high; the shell makes
   the whole room 7x7 to 9x9. The floor is cobblestone with ~25% mossy; walls
   and ceiling are plain cobblestone, except that wall cells that were cave air
   stay air (the openings). Pure function of (seed, version, coordinates):
   the validity of a try reads only the terrain function, so a section
   assembled in any order, and the per-cell oracle, agree. Candidates come
   from the 3x3 chunk neighbourhood (a room reaches 4 blocks from its centre,
   which always lies inside its own chunk). */
#define DUNGEON_TRIES 8

typedef struct {
    int cx, cy, cz;     /* Centre of the interior at floor-level (spawner). */
    int ex, ez;         /* Interior half-extents (2..3). */
    int chests;         /* 0..2 */
    int chest_x[2], chest_z[2];
    uint32_t id;
} DungeonBox;

static int dungeon_natural(uint8_t cur) {
    switch (cur) {
    case BLOCK_AIR:
    case BLOCK_WATER:
    case BLOCK_FLOWING_WATER:
    case BLOCK_FLOWING_LAVA:
    case BLOCK_STATIONARY_LAVA:
    case BLOCK_BEDROCK: return 0;
    default: return 1;
    }
}

static int dungeon_liquid(uint8_t cur) {
    return cur == BLOCK_WATER || cur == BLOCK_FLOWING_WATER ||
           cur == BLOCK_FLOWING_LAVA || cur == BLOCK_STATIONARY_LAVA;
}

/* Raw candidate: only hashes, no terrain. 0 when the try cannot fit in the
   world. The centre always lies inside chunk (ccx, ccz). */
static int dungeon_candidate(uint32_t seed, int ccx, int ccz, int which,
                             DungeonBox *out) {
    if (ccx < 0 || ccx >= WORLD_CHUNKS_X || ccz < 0 || ccz >= WORLD_CHUNKS_Z ||
        which < 0 || which >= DUNGEON_TRIES)
        return 0;
    const uint32_t h = hash3(ccx, which, ccz, seed ^ 0xd96e0u);
    const uint32_t h2 = hash_u32(h ^ 0x5bd1e995u);
    out->cx = ccx * 16 + (int)(h % 16u);
    out->cz = ccz * 16 + (int)((h >> 8) % 16u);
    out->cy = 6 + (int)((h >> 16) % 60u);
    out->ex = 2 + (int)((h2 >> 4) % 2u);
    out->ez = 2 + (int)((h2 >> 8) % 2u);
    out->chests = 0;
    out->id = h;
    if (out->cx - out->ex - 1 < 0 || out->cx + out->ex + 1 >= WORLD_WIDTH ||
        out->cz - out->ez - 1 < 0 || out->cz + out->ez + 1 >= WORLD_DEPTH)
        return 0;
    return 1;
}

static int dungeon_boxes_overlap(const DungeonBox *a, const DungeonBox *b) {
    return a->cx - a->ex - 1 <= b->cx + b->ex + 1 &&
           b->cx - b->ex - 1 <= a->cx + a->ex + 1 &&
           a->cz - a->ez - 1 <= b->cz + b->ez + 1 &&
           b->cz - b->ez - 1 <= a->cz + a->ez + 1 &&
           a->cy - 1 <= b->cy + 3 && b->cy - 1 <= a->cy + 3;
}

/* Terrain-only fit test (see the rules above); fills the chests on success. */
static int dungeon_fits_terrain(uint32_t seed, uint32_t version,
                                DungeonBox *b) {
    const uint32_t cave_salt = seed ^ 0x6f4f2311u;
    const uint32_t ore_salt = seed ^ 0x1b873593u;
    const int x0 = b->cx - b->ex - 1, x1 = b->cx + b->ex + 1;
    const int z0 = b->cz - b->ez - 1, z1 = b->cz + b->ez + 1;
    int openings = 0;
    for (int pass = 0; pass < 2; ++pass) {
        /* Pass 0 visits the centre column alone (a cheap early reject),
           pass 1 the rest of the footprint. */
        for (int gz = z0; gz <= z1; ++gz) {
            for (int gx = x0; gx <= x1; ++gx) {
                const int centre = gx == b->cx && gz == b->cz;
                if ((pass == 0) != centre) continue;
                const int height = worldgen_surface_height(seed, version, gx, gz);
                if (height < 0 || b->cy + 3 > height - 3) return 0;
                const uint8_t biome = worldgen_biome_at(seed, version, gx, gz);
                const uint8_t surf =
                    column_surface_block(gx, gz, height, biome, seed, version);
                const int frozen = column_frozen(height, biome);
                uint8_t cell[5];
                for (int k = 0; k < 5; ++k)
                    terrain_cell(gx, b->cy - 1 + k, gz, height, biome, surf,
                                 frozen, cave_salt, ore_salt, &cell[k]);
                if (!dungeon_natural(cell[0]) || !dungeon_natural(cell[4]))
                    return 0;
                for (int k = 1; k < 4; ++k)
                    if (dungeon_liquid(cell[k])) return 0;
                const int ring = gx == x0 || gx == x1 || gz == z0 || gz == z1;
                if (ring && cell[1] == BLOCK_AIR && cell[2] == BLOCK_AIR)
                    ++openings;
            }
        }
    }
    if (openings < 1 || openings > 5) return 0;
    /* Chests: up to two, three tries each, on interior wall-side cells (not
       corners, not centre) whose outward wall cell is solid rock. */
    b->chests = 0;
    for (int c = 0; c < 2; ++c) {
        for (int t = 0; t < 3; ++t) {
            const uint32_t h = hash3(c, t, (int)(b->id & 0xffffu),
                                     seed ^ 0xc4e57u);
            const int side = (int)(h % 4u);
            const int span = (int)((h >> 4) % 7u) - 3;   /* -3..3 */
            int dx, dz, wx, wz;
            if (side < 2) {
                const int sgn = side == 0 ? 1 : -1;
                if (span < -(b->ez - 1) || span > b->ez - 1) continue;
                dx = sgn * b->ex;
                dz = span;
                wx = b->cx + sgn * (b->ex + 1);
                wz = b->cz + dz;
            } else {
                const int sgn = side == 2 ? 1 : -1;
                if (span < -(b->ex - 1) || span > b->ex - 1) continue;
                dz = sgn * b->ez;
                dx = span;
                wx = b->cx + dx;
                wz = b->cz + sgn * (b->ez + 1);
            }
            const int px = b->cx + dx, pz = b->cz + dz;
            if (b->chests == 1 && b->chest_x[0] == px && b->chest_z[0] == pz)
                continue;
            const int height = worldgen_surface_height(seed, version, wx, wz);
            if (height < 0) continue;
            const uint8_t biome = worldgen_biome_at(seed, version, wx, wz);
            uint8_t wall = BLOCK_AIR;
            terrain_cell(wx, b->cy, wz, height, biome,
                         column_surface_block(wx, wz, height, biome, seed,
                                              version),
                         column_frozen(height, biome), cave_salt, ore_salt,
                         &wall);
            if (!dungeon_natural(wall)) continue;
            b->chest_x[b->chests] = px;
            b->chest_z[b->chests] = pz;
            ++b->chests;
            break;
        }
    }
    return 1;
}

/* Memo of one try's verdict: pure in (seed, version, chunk, try), so a hit
   returns what recomputation returns. Direct-mapped by position. */
typedef struct {
    uint32_t seed, version;
    int16_t ccx, ccz;
    uint8_t which, state;   /* 0 = empty, 1 = no, 2 = terrain-valid */
    DungeonBox box;
} DungeonMemo;
#define DUNGEON_MEMO_SLOTS 256
static DungeonMemo dungeon_memo[DUNGEON_MEMO_SLOTS];

/* Terrain-valid (before the overlap rule). */
static int dungeon_terrain_valid(uint32_t seed, uint32_t version, int ccx,
                                 int ccz, int which, DungeonBox *out) {
    DungeonMemo *m = &dungeon_memo[(unsigned)(ccx * 7 + ccz * 131 + which) %
                                   DUNGEON_MEMO_SLOTS];
    if (m->state && m->seed == seed && m->version == version &&
        m->ccx == ccx && m->ccz == ccz && m->which == which) {
        if (m->state == 2) *out = m->box;
        return m->state == 2;
    }
    DungeonBox b;
    const int ok = dungeon_candidate(seed, ccx, ccz, which, &b) &&
                   dungeon_fits_terrain(seed, version, &b);
    m->seed = seed;
    m->version = version;
    m->ccx = (int16_t)ccx;
    m->ccz = (int16_t)ccz;
    m->which = (uint8_t)which;
    m->state = ok ? 2 : 1;
    if (ok) {
        m->box = b;
        *out = b;
    }
    return ok;
}

/* The final verdict: terrain-valid and not overlapped by an earlier valid
   try (lower (chunk z, chunk x, try) order) in the 3x3 neighbourhood. */
static int dungeon_for_chunk(uint32_t seed, uint32_t version, int ccx, int ccz,
                             int which, DungeonBox *out) {
    DungeonBox b;
    if (!dungeon_candidate(seed, ccx, ccz, which, &b)) return 0;
    const int mine = (ccz * WORLD_CHUNKS_X + ccx) * DUNGEON_TRIES + which;
    /* Earlier candidates whose raw boxes overlap this one are checked for
       terrain validity; a valid one wins the cells. */
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int w = 0; w < DUNGEON_TRIES; ++w) {
                const int ox = ccx + dx, oz = ccz + dz;
                if (ox < 0 || ox >= WORLD_CHUNKS_X || oz < 0 ||
                    oz >= WORLD_CHUNKS_Z)
                    continue;
                if ((oz * WORLD_CHUNKS_X + ox) * DUNGEON_TRIES + w >= mine)
                    continue;
                DungeonBox o;
                if (!dungeon_candidate(seed, ox, oz, w, &o) ||
                    !dungeon_boxes_overlap(&b, &o))
                    continue;
                if (dungeon_terrain_valid(seed, version, ox, oz, w, &o))
                    return 0;
            }
        }
    }
    return dungeon_terrain_valid(seed, version, ccx, ccz, which, out);
}

/* 1 + claims the cell (writes *out), 0 = untouched. `cur` is the terrain
   block (boxes never overlap, so nothing else has touched the cell). */
static int dungeon_box_cell(const DungeonBox *b, int gx, int gy, int gz,
                            uint8_t cur, uint8_t *out) {
    if (gx < b->cx - b->ex - 1 || gx > b->cx + b->ex + 1 ||
        gz < b->cz - b->ez - 1 || gz > b->cz + b->ez + 1 ||
        gy < b->cy - 1 || gy > b->cy + 3)
        return 0;
    const int shell = gx == b->cx - b->ex - 1 || gx == b->cx + b->ex + 1 ||
                      gz == b->cz - b->ez - 1 || gz == b->cz + b->ez + 1 ||
                      gy == b->cy - 1 || gy == b->cy + 3;
    if (shell) {
        if (!dungeon_natural(cur)) return 0;   /* an opening stays open */
        if (gy == b->cy - 1 &&
            hash3(gx, gy, gz, b->id ^ 0x9e3779b9u) % 4u == 0u)
            *out = BLOCK_MOSSY_COBBLESTONE;
        else
            *out = BLOCK_COBBLESTONE;
        return 1;
    }
    if (gy == b->cy) {
        if (gx == b->cx && gz == b->cz) {
            *out = BLOCK_MONSTER_SPAWNER;
            return 1;
        }
        for (int c = 0; c < b->chests; ++c) {
            if (gx == b->chest_x[c] && gz == b->chest_z[c]) {
                *out = BLOCK_CHEST;
                return 1;
            }
        }
    }
    if (dungeon_natural(cur)) {
        *out = BLOCK_AIR;
        return 1;
    }
    return 0;
}

int worldgen_dungeon_spawners_in_chunk(uint32_t seed, uint32_t version,
                                       int chunk_x, int chunk_z,
                                       int out[][3], int max) {
    if (!WORLDGEN_WG(version) || !out || max <= 0) return 0;
    int n = 0;
    for (int w = 0; w < DUNGEON_TRIES && n < max; ++w) {
        DungeonBox b;
        if (!dungeon_for_chunk(seed, version, chunk_x, chunk_z, w, &b))
            continue;
        out[n][0] = b.cx;
        out[n][1] = b.cy;
        out[n][2] = b.cz;
        ++n;
    }
    return n;
}

int worldgen_dungeon_chest_at(uint32_t seed, uint32_t version, int x, int y,
                              int z) {
    if (!WORLDGEN_WG(version) || x < 0 || x >= WORLD_WIDTH || z < 0 ||
        z >= WORLD_DEPTH)
        return 0;
    const int ccx = x >> 4, ccz = z >> 4;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int w = 0; w < DUNGEON_TRIES; ++w) {
                DungeonBox c;
                if (!dungeon_candidate(seed, ccx + dx, ccz + dz, w, &c) ||
                    y != c.cy || x < c.cx - c.ex || x > c.cx + c.ex ||
                    z < c.cz - c.ez || z > c.cz + c.ez)
                    continue;
                DungeonBox b;
                if (!dungeon_for_chunk(seed, version, ccx + dx, ccz + dz, w,
                                       &b))
                    continue;
                for (int k = 0; k < b.chests; ++k)
                    if (b.chest_x[k] == x && b.chest_z[k] == z) return 1;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Deterministic trees                                                       */
/* ------------------------------------------------------------------------- */

/* One candidate per 16x16 chunk cell, offset inside the cell so a crown can
   cross into a neighbour: generating a section therefore inspects the 3x3
   neighbourhood of chunk anchors. */
enum {
    TREE_NONE = 0,
    TREE_OAK,
    TREE_BIRCH,
    TREE_SPRUCE,
    TREE_JUNGLE,
    TREE_ACACIA,
    TREE_BUSH
};

typedef struct {
    int x, z;      /* Global base column. */
    int ground;    /* Surface height at (x,z). */
    int trunk;     /* Trunk height above the ground surface. */
    int8_t lean_x, lean_z;   /* Acacia crown offset; 0 for other species. */
    uint8_t kind;  /* TREE_* */
} TreeAnchor;

#define TREE_TRUNK_MIN 4
#define TREE_TRUNK_SPAN 3

/* True when the cell lies under a tree trunk. */
static int tree_trunk_cell(const TreeAnchor *tree, int gx, int gy, int gz) {
    return gx == tree->x && gz == tree->z &&
           gy >= tree->ground + 1 && gy <= tree->ground + tree->trunk;
}

/* True when the cell lies inside a species' canopy. Both the oracle and the
   section stamping call this one predicate, so a crown can never be described
   two different ways. */
static int tree_leaf_cell(const TreeAnchor *tree, int gx, int gy, int gz) {
    const int top = tree->ground + tree->trunk;
    const int dx = gx - tree->x, dz = gz - tree->z;
    int radius;
    switch (tree->kind) {
    case TREE_BIRCH:
        if (gy < top - 2 || gy > top + 1) return 0;
        return dx >= -1 && dx <= 1 && dz >= -1 && dz <= 1;
    case TREE_SPRUCE: {
        /* Authentic Beta 1.7.3 spruce silhouette (SwedenMC WorldGenTaiga1/Taiga2):
           Conical tiered profile with alternating radius and needle-pointed top */
        if (gy < top - 6 || gy > top + 1) return 0;
        if (gy == top + 1) {
            /* Single leaf block cap above the trunk */
            return dx == 0 && dz == 0;
        }
        const int layer = top - gy; /* 0..6 */
        if (layer == 0) {
            /* Cross 3x3 at top of trunk */
            return abs(dx) + abs(dz) <= 1;
        }
        if (layer == 1 || layer == 3 || layer == 5) {
            /* Narrow tier (radius 1) */
            return abs(dx) <= 1 && abs(dz) <= 1 && (abs(dx) != 1 || abs(dz) != 1 || ((dx + dz) & 1) == 0);
        }
        /* Wide tier (radius 2 with corners trimmed) */
        if (abs(dx) > 2 || abs(dz) > 2) return 0;
        return !(abs(dx) == 2 && abs(dz) == 2);
    }
    case TREE_JUNGLE: {
        if (gy < top - 3 || gy > top + 1) return 0;
        radius = gy <= top - 1 ? 3 : 1;
        break;
    }
    case TREE_ACACIA: {
        /* Flat, leaning umbrella crown. */
        if (gy < top - 1 || gy > top + 1) return 0;
        const int ox = dx - tree->lean_x, oz = dz - tree->lean_z;
        radius = gy == top + 1 ? 1 : 3;
        if (ox < -radius || ox > radius || oz < -radius || oz > radius)
            return 0;
        return !(radius == 3 && (ox == 3 || ox == -3) &&
                 (oz == 3 || oz == -3));
    }
    case TREE_BUSH: {
        if (gy < tree->ground + 1 || gy > tree->ground + 2) return 0;
        radius = gy <= tree->ground + 1 ? 2 : 1;
        break;
    }
    default:   /* oak */
        if (gy < top - 2 || gy > top + 1) return 0;
        radius = gy <= top - 1 ? 2 : 1;
        break;
    }
    if (dx < -radius || dx > radius || dz < -radius || dz > radius) return 0;
    /* Trim the four corners of the wide layers for a rounded crown. */
    if (radius == 2 && dx != 0 && dz != 0 && (dx == 2 || dx == -2) &&
        (dz == 2 || dz == -2))
        return 0;
    return 1;
}

static uint8_t tree_wood_block(uint8_t kind) {
    if (kind == TREE_BIRCH) return BLOCK_BIRCH_WOOD;
    if (kind == TREE_SPRUCE) return BLOCK_SPRUCE_WOOD;
    return BLOCK_WOOD;
}

static uint8_t tree_leaf_block(uint8_t kind) {
    if (kind == TREE_BIRCH) return BLOCK_BIRCH_LEAVES;
    if (kind == TREE_SPRUCE) return BLOCK_SPRUCE_LEAVES;
    return BLOCK_LEAVES;
}

/* -------------------------------------------------------------------------
   Per-call feature-cell cache.

   `feature_for_cell` is a pure function of (seed, version, ax, az): it reads
   only static tables and other pure functions, writes only its out parameter,
   and touches no state. Measured, 68.1% of the evaluations issued inside one
   `worldgen_block_at` call are repeats of a key already evaluated in that same
   call (the tree path and the feature path both enumerate the same 96-block
   cells), with up to 9 repeats of a single key.

   The cache therefore lives on the stack of `worldgen_block_at` and dies with
   it. It is passed explicitly down the call chain, so the section generator —
   which also calls these functions — passes NULL and keeps its own path. No
   global state, no persistence, no change to any decision: a hit returns the
   same struct a recomputation would have returned.
   ------------------------------------------------------------------------- */
#define WG_FEATURE_CTX_SLOTS 40

typedef struct {
    int32_t ax, az;
    uint8_t ok;
    uint8_t type, rotation;
    int16_t anchor_x, anchor_z;
    uint32_t id;
} WgFeatureCtxEntry;

typedef struct {
    WgFeatureCtxEntry e[WG_FEATURE_CTX_SLOTS];
    int used;
} WgFeatureCtx;

/* Diagnostic-only size report for the end-to-end report. Compiled out with the
   rest of the probe. */
#ifdef MINENANO_WG_PROBE
unsigned long long wg_probe_ctx_bytes(void) {
    return (unsigned long long)sizeof(WgFeatureCtx);
}
#endif


/* Rejects anchors inside structure footprints; defined with the structures
   below, which only read height and biome. */
static int tree_blocked_by_feature(uint32_t seed, uint32_t version, int gx,
                                   int gz, WgFeatureCtx *ctx);
static int feature_for_cell(uint32_t seed, uint32_t version, int ax, int az,
                            WorldFeature *out);

/* Linear scan: one oracle call evaluates ~30 keys of which ~10 are unique, so
   scanning the used prefix beats clearing a larger table. A miss recomputes;
   a key is compared in full, so a collision can only cost work, never a wrong
   answer. */
static int feature_for_cell_ctx(uint32_t seed, uint32_t version, int ax,
                                int az, WorldFeature *out, WgFeatureCtx *ctx) {
#ifdef MINENANO_WG_PROBE
    const int wg_mode = wg_cache_mode;
#else
    const int wg_mode = 0;
#endif
    if (ctx && wg_mode != 2 && wg_mode != 3) {
#ifdef MINENANO_WG_PROBE
        ++wg_ffc_lookups;
#endif
        for (int i = 0; i < ctx->used; ++i) {
            const WgFeatureCtxEntry *c = &ctx->e[i];
#ifdef MINENANO_WG_PROBE
            ++wg_ffc_comparisons;
#endif
            if (c->ax != ax || c->az != az) continue;
#ifdef MINENANO_WG_PROBE
            ++wg_ffc_hits;
#endif
            if (!c->ok) return 0;
            out->type = c->type;
            out->rotation = c->rotation;
            out->anchor_x = c->anchor_x;
            out->anchor_z = c->anchor_z;
            out->id = c->id;
            return 1;
        }
#ifdef MINENANO_WG_PROBE
        ++wg_ffc_misses;
#endif
    }
    WorldFeature f;
    const int ok = feature_for_cell(seed, version, ax, az, &f);
    if (ctx && wg_mode != 1 && wg_mode != 3 &&
        ctx->used < WG_FEATURE_CTX_SLOTS) {
#ifdef MINENANO_WG_PROBE
        ++wg_ffc_stores;
#endif
        WgFeatureCtxEntry *c = &ctx->e[ctx->used++];
        c->ax = ax;
        c->az = az;
        c->ok = (uint8_t)(ok != 0);
        if (ok) {
            c->type = f.type;
            c->rotation = f.rotation;
            c->anchor_x = f.anchor_x;
            c->anchor_z = f.anchor_z;
            c->id = f.id;
        }
    }
    if (ok) *out = f;
    return ok;
}


static int trees_for_chunk_compute(uint32_t seed, uint32_t version, int cx,
                                   int cz, TreeAnchor *out, int max_out,
                                   WgFeatureCtx *ctx);

/* Cross-call tree-list memo. Every oracle call gathers the anchors of the
   3x3 chunks around its cell, and every section does the same, so one
   chunk's list is rebuilt for each of the ~9,400 straddling cells of a LOD1
   chunk (each rebuild a biome, a height and a feature-footprint scan per
   candidate). The list is a pure function of (seed, version, cx, cz) - the
   ctx argument is only a dedup cache and never changes a decision - so an
   exact-key memo of the full list (at most 4 anchors) is byte-identical. A
   caller asking for fewer anchors gets the same prefix the generator would
   have stopped at. Follows worldgen_memo_enable. Positional 8x8 index for
   the same reason as feature_memo: no two chunks of one 3x3 neighbourhood
   (or of a LOD1 chunk's 4x4 reach) can share a slot.
   Cost: 64 x ~104 B ~ 6.5 KiB static. */

typedef struct {
    uint32_t seed;
    uint32_t version;
    int32_t cx, cz;
    int32_t count;
    TreeAnchor trees[4];
} TreeMemoEntry;

static TreeMemoEntry tree_memo[64];

static int trees_for_chunk(uint32_t seed, uint32_t version, int cx, int cz,
                           TreeAnchor *out, int max_out, WgFeatureCtx *ctx) {
    if (!out || max_out <= 0) return 0;
    if (!sh_memo_enabled)
        return trees_for_chunk_compute(seed, version, cx, cz, out, max_out,
                                       ctx);
    TreeMemoEntry *entry =
        &tree_memo[((unsigned)cx & 7u) | (((unsigned)cz & 7u) << 3)];
    if (!(entry->version == version && entry->seed == seed &&
          entry->cx == cx && entry->cz == cz)) {
        entry->count = trees_for_chunk_compute(seed, version, cx, cz,
                                               entry->trees, 4, ctx);
        entry->seed = seed;
        entry->version = version;
        entry->cx = cx;
        entry->cz = cz;
    }
    const int n = entry->count < max_out ? entry->count : max_out;
    for (int i = 0; i < n; ++i) out[i] = entry->trees[i];
    return n;
}

static int trees_for_chunk_compute(uint32_t seed, uint32_t version, int cx,
                                   int cz, TreeAnchor *out, int max_out,
                                   WgFeatureCtx *ctx) {
    if (!out || max_out <= 0) return 0;
    int produced = 0;
    for (int s_idx = 0; s_idx < 4 && produced < max_out; ++s_idx) {
        const int qx = s_idx & 1;
        const int qz = (s_idx >> 1) & 1;
        const uint32_t h = hash4(cx * 4 + s_idx, 0, cz * 4 + s_idx, WORLDGEN_LAYOUT_VERSION, seed ^ 0x7f4a7c15u);
        const int gx = cx * 16 + qx * 8 + 2 + (int)((h >> 8) % 5u);
        const int gz = cz * 16 + qz * 8 + 2 + (int)((h >> 16) % 5u);
        if (gx < 0 || gx >= WORLD_WIDTH || gz < 0 || gz >= WORLD_DEPTH) continue;
        const uint8_t biome = worldgen_biome_at(seed, version, gx, gz);
        unsigned presence = 0;
        switch (biome) {
        /* v10, Beta 1.7.3's per-chunk tree count: forest, rainforest
           (jungle here) and taiga get base + 5 (5-8 trees, capped by the
           four candidates a chunk has), seasonal forest base + 2; plains,
           desert and tundra subtract 20, so they hold no tree at all; every
           other biome (savanna, shrubland, swamp) only keeps the one-in-ten
           bonus tree. v9's lone plains oaks, tundra pines and the denser
           savanna/swamp/shrubland stands were not the era's. Presence only
           rolls against the frozen layout hash, so every tree that stays
           keeps its exact position. */
        case BIOME_FOREST: presence = 96; break;
        case BIOME_SEASONAL: presence = 72; break;
        case BIOME_TAIGA:  presence = 92; break;
        case BIOME_JUNGLE: presence = 94; break;
        case BIOME_SHRUBLAND:
        case BIOME_SWAMP:
        case BIOME_SAVANNA: presence = s_idx == 0 ? 10 : 0; break;
        case BIOME_MOUNTAINS: presence = s_idx == 0 ? 20 : 0; break;
        default: presence = 0; break;   /* plains, tundra, desert, coast */
        }
        if ((h % 100u) >= presence) continue;
        const int ground = worldgen_surface_height(seed, version, gx, gz);
        if (ground <= WORLD_SEA_LEVEL + 1 || ground > TREE_LINE) continue;
        int wg_blk_;
        WG_BEGIN(WG_TREE_BLOCKED);
        wg_blk_ = tree_blocked_by_feature(seed, version, gx, gz, ctx);
        WG_END(WG_TREE_BLOCKED);
        if (wg_blk_) { WG_EARLY(WG_TREE_BLOCKED); continue; }

        const uint32_t s = hash4(cx * 4 + s_idx, 7, cz * 4 + s_idx, WORLDGEN_LAYOUT_VERSION, seed ^ 0x2c9277b5u);
        const unsigned pick = s % 100u;
        /* v10 species, Beta 1.7.3's getRandomWorldGenForTrees: the forest
           is one birch in five and a third of the rest big oaks; the
           rainforest a third big oaks; the taiga all spruce; every other
           biome the default oak with one big oak in ten. The tall TREE_JUNGLE
           crown stands in for the big oak (same oak wood and leaves). The
           era had no acacia and no bush trees: v9's savanna umbrellas and
           shrub/swamp/forest bushes are gone. */
        uint8_t kind;
        switch (biome) {
        case BIOME_FOREST:
            kind = pick < 20 ? TREE_BIRCH : (pick < 47 ? TREE_JUNGLE : TREE_OAK);
            break;
        case BIOME_TAIGA:
        case BIOME_TUNDRA:
            kind = TREE_SPRUCE; /* Authentic 100% spruce in cold biomes */
            break;
        case BIOME_JUNGLE:
            kind = pick < 33 ? TREE_JUNGLE : TREE_OAK;
            break;
        case BIOME_MOUNTAINS:
            kind = pick < 80 ? TREE_SPRUCE : TREE_OAK;
            break;
        default:
            kind = pick < 10 ? TREE_JUNGLE : TREE_OAK;
            break;
        }

        int trunk;
        switch (kind) {
        case TREE_BIRCH:  trunk = 5 + (int)((s >> 8) % 3u); break;    /* 5..7 */
        case TREE_SPRUCE: trunk = 7 + (int)((s >> 10) % 4u); break;   /* 7..10 */
        case TREE_JUNGLE: trunk = 7 + (int)((s >> 12) % 5u); break;   /* 7..11 */
        case TREE_ACACIA: trunk = 4 + (int)((s >> 14) % 3u); break;   /* 4..6 */
        case TREE_BUSH:   trunk = 1; break;
        default:          trunk = TREE_TRUNK_MIN + (int)((s >> 16) % (uint32_t)TREE_TRUNK_SPAN); break;
        }
        if (ground + trunk + 3 >= WORLD_HEIGHT) continue;

        TreeAnchor *t = &out[produced++];
        t->x = gx;
        t->z = gz;
        t->ground = ground;
        t->trunk = trunk;
        t->kind = kind;
        t->lean_x = 0;
        t->lean_z = 0;
        if (kind == TREE_ACACIA) {
            t->lean_x = (int8_t)(((s >> 20) & 1u) ? 1 : -1);
            t->lean_z = (int8_t)(((s >> 21) & 1u) ? 1 : -1);
        }
    }
    return produced;
}

/* Full oracle for one cell, including trees. Anchors are collected once in
   the same (dz, dx) order as worldgen_generate_section, so trunks and canopies
   resolve identically. */
static int tree_cell(uint32_t seed, uint32_t version, int gx, int gy, int gz,
                     uint8_t *out, WgFeatureCtx *ctx) {
    const int cx = gx >> 4, cz = gz >> 4;
    TreeAnchor trees[36];
    int count = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ncx = cx + dx, ncz = cz + dz;
            if (ncx < 0 || ncx >= WORLD_CHUNKS_X || ncz < 0 ||
                ncz >= WORLD_CHUNKS_Z)
                continue;
            int wg_tok_;
            WG_BEGIN(WG_TREE_FOR_CHUNK);
            wg_tok_ = trees_for_chunk(seed, version, ncx, ncz, &trees[count],
                                      36 - count, ctx);
            WG_END(WG_TREE_FOR_CHUNK);
            count += wg_tok_;
        }
    }
    for (int i = 0; i < count; ++i) {
        if (tree_trunk_cell(&trees[i], gx, gy, gz)) {
            *out = tree_wood_block(trees[i].kind);
            return 1;
        }
    }
    for (int i = 0; i < count; ++i) {
        if (tree_leaf_cell(&trees[i], gx, gy, gz)) {
            *out = tree_leaf_block(trees[i].kind);
            return 1;
        }
    }
    return 0;
}

/* Blocks a tree's crown can reach, clipped by the caller to the section. */
static void tree_bounds(const TreeAnchor *tree, int *min_x, int *max_x,
                        int *min_y, int *max_y, int *min_z, int *max_z) {
    int radius;
    switch (tree->kind) {
    case TREE_JUNGLE: radius = 3; break;
    case TREE_ACACIA: radius = 4; break;
    case TREE_BIRCH:  radius = 1; break;
    default:          radius = 2; break;   /* oak, spruce, bush */
    }
    *min_x = tree->x - radius;
    *max_x = tree->x + radius;
    *min_z = tree->z - radius;
    *max_z = tree->z + radius;
    *min_y = tree->ground - 1;
    *max_y = tree->ground + tree->trunk + 2;
}

/* ------------------------------------------------------------------------- */
/* Ground cover                                                              */
/* ------------------------------------------------------------------------- */

/* Per-biome cover weights out of 1000 columns. Tall grass dominates; flowers,
   mushrooms and dead bushes tint the biome without hiding the ground. */
static int plant_weights(uint8_t biome, unsigned *grass, unsigned *dandelion,
                         unsigned *rose, unsigned *brown, unsigned *red,
                         unsigned *dead) {
    switch (biome) {
    case BIOME_JUNGLE:
        *grass = 160; *dandelion = 8; *rose = 6; *brown = 4; *red = 2;
        *dead = 0; return 1;
    case BIOME_FOREST:
        *grass = 80; *dandelion = 8; *rose = 6; *brown = 6; *red = 4;
        *dead = 0; return 1;
    case BIOME_PLAINS:
        *grass = 90; *dandelion = 16; *rose = 12; *brown = 1; *red = 1;
        *dead = 0; return 1;
    case BIOME_SAVANNA:
        *grass = 95; *dandelion = 4; *rose = 2; *brown = 0; *red = 0;
        *dead = 0; return 1;
    case BIOME_SWAMP:
        *grass = 70; *dandelion = 4; *rose = 2; *brown = 16; *red = 10;
        *dead = 0; return 1;
    case BIOME_TAIGA:
        *grass = 45; *dandelion = 2; *rose = 1; *brown = 4; *red = 2;
        *dead = 0; return 1;
    case BIOME_TUNDRA:
        *grass = 0; *dandelion = 0; *rose = 0; *brown = 0; *red = 0;
        *dead = 0; return 0;   /* pure snow cover */
    case BIOME_ICE_PLAINS:
        *grass = 0; *dandelion = 0; *rose = 0; *brown = 0; *red = 0;
        *dead = 0; return 0;   /* wind-swept ice, nothing grows */
    case BIOME_SHRUBLAND:
        *grass = 65; *dandelion = 4; *rose = 3; *brown = 2; *red = 1;
        *dead = 0; return 1;
    case BIOME_SEASONAL:
        *grass = 85; *dandelion = 10; *rose = 8; *brown = 4; *red = 2;
        *dead = 0; return 1;
    case BIOME_MOUNTAINS:
        *grass = 35; *dandelion = 3; *rose = 2; *brown = 1; *red = 1;
        *dead = 0; return 1;
    default:
        return 0;   /* desert, beach and ocean have their own rules */
    }
}

/* One plant per column at most, deterministic in (seed, version, gx, gz).
   Sugar cane lines every shoreline; cacti and dead bushes own the desert;
   everything else grows on grass. */
static int plant_for_column(uint32_t seed, uint32_t version, int gx, int gz,
                            int surface, uint8_t surface_block, uint8_t biome,
                            PlantAnchor *out) {
    if (surface <= WORLD_SEA_LEVEL) return 0;
    const uint32_t h = hash3(gx, 0, gz, seed ^ 0x51c2f7a3u);
    /* Sugar cane: the era's rule — a sand shore one block above the water.
       The ground must be sand and a neighbouring column must lie under the
       sea surface, so cane never drifts inland onto dirt or grass. */
    if (surface == WORLD_SEA_LEVEL + 1 && surface_block == BLOCK_SAND &&
        (h % 1000u) < 420u) {
        static const int DX[4] = {1, -1, 0, 0};
        static const int DZ[4] = {0, 0, 1, -1};
        for (int d = 0; d < 4; ++d) {
            WG_BEGIN(WG_PLANT_SH);
            const int nh = worldgen_surface_height(seed, version, gx + DX[d],
                                                   gz + DZ[d]);
            WG_END(WG_PLANT_SH);
            if (nh >= 0 && nh <= WORLD_SEA_LEVEL) {
                out->block = BLOCK_SUGAR_CANE;
                out->count = (uint8_t)(1u + (h >> 10) % 3u);
                return 1;
            }
        }
    }
    if (biome == BIOME_DESERT) {
        const unsigned roll = h % 1000u;
        if (roll < 26u) {
            out->block = BLOCK_CACTUS;
            out->count = (uint8_t)(1u + (h >> 12) % 3u);
            return 1;
        }
        /* v10: Beta seeds two dead bushes per desert chunk and none in
           any other biome; v9 drew ~16 per chunk here (60 in 1000). */
        if (roll < 36u) {
            out->block = BLOCK_DEAD_BUSH;
            out->count = 1;
            return 1;
        }
        return 0;
    }
    if (biome == BIOME_OCEAN || biome == BIOME_BEACH) return 0;
    if (surface_block != BLOCK_GRASS && surface_block != BLOCK_DIRT) return 0;
    /* Pumpkin: one anchor per chunk, kept by one chunk in four, like the
       era's 1-in-32 chunk attempts but tuned so a map actually shows them.
       Only on grass outside snow, clear of structure footprints by the
       caller's own rule (the section stamp and the oracle share this). */
    {
        const int ccx = gx / 16, ccz = gz / 16;
        const uint32_t ch = hash3(ccx, 0, ccz, seed ^ 0x9a7a11u);
        if ((ch % 4u) == 0u) {
            const int ax = ccx * 16 + (int)((ch >> 8) % 16u);
            const int az = ccz * 16 + (int)((ch >> 16) % 16u);
            if (gx == ax && gz == az && surface_block == BLOCK_GRASS &&
                !snow_covered(gx, gz, surface, biome, seed)) {
                out->block = BLOCK_PUMPKIN;
                out->count = 1;
                return 1;
            }
        }
    }
    /* Fairy ring: a rare circle of mushrooms on grass, one ring cell in
       thirty-seven holding it. Angle picks brown vs red; the normal roll below
       fills every column the ring does not claim. */
    {
        const int rcx = gx / 8, rcz = gz / 8;
        const uint32_t rh = hash3(rcx, 0, rcz, seed ^ 0xf41au);
        if ((rh % 37u) == 0u && surface_block == BLOCK_GRASS &&
            !snow_covered(gx, gz, surface, biome, seed)) {
            const int r = 2 + (int)((rh >> 8) % 2u);
            const int cx = rcx * 8 + (int)((rh >> 12) % 8u);
            const int cz = rcz * 8 + (int)((rh >> 15) % 8u);
            const int dx = gx - cx, dz = gz - cz;
            const int d2 = dx * dx + dz * dz;
            if (d2 >= r * r - 1 && d2 <= r * r + 1) {
                out->block = ((dx + dz) & 1) ? BLOCK_BROWN_MUSHROOM
                                             : BLOCK_RED_MUSHROOM;
                out->count = 1;
                return 1;
            }
        }
    }
    if (snow_covered(gx, gz, surface, biome, seed)) return 0;
    unsigned grass, dandelion, rose, brown, red, dead;
    if (!plant_weights(biome, &grass, &dandelion, &rose, &brown, &red, &dead))
        return 0;
    const unsigned roll = h % 1000u;
    unsigned cursor = grass;
    if (roll < cursor) { out->block = BLOCK_TALL_GRASS; out->count = 1; return 1; }
    cursor += dandelion;
    if (roll < cursor) { out->block = BLOCK_DANDELION; out->count = 1; return 1; }
    cursor += rose;
    if (roll < cursor) { out->block = BLOCK_ROSE; out->count = 1; return 1; }
    cursor += brown;
    if (roll < cursor) { out->block = BLOCK_BROWN_MUSHROOM; out->count = 1; return 1; }
    cursor += red;
    if (roll < cursor) { out->block = BLOCK_RED_MUSHROOM; out->count = 1; return 1; }
    cursor += dead;
    if (roll < cursor) { out->block = BLOCK_DEAD_BUSH; out->count = 1; return 1; }
    return 0;
}

/* True when the global column stands inside a structure footprint, so a trunk
   never grows through planks or a doorway. */
static int tree_blocked_by_feature(uint32_t seed, uint32_t version, int gx,
                                   int gz, WgFeatureCtx *ctx) {
    const int cell_x = gx / FEATURE_CELL_SIZE;
    const int cell_z = gz / FEATURE_CELL_SIZE;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ax = cell_x + dx, az = cell_z + dz;
            if (ax < 0 || az < 0) continue;
            WorldFeature feature;
            int wg_fok_;
            WG_FFC(0, ax, az);
            WG_BEGIN(WG_FEATURE_FOR_CELL);
            wg_fok_ = feature_for_cell_ctx(seed, version, ax, az, &feature, ctx);
            WG_END(WG_FEATURE_FOR_CELL);
            if (!wg_fok_) { WG_EARLY(WG_FEATURE_FOR_CELL); continue; }
            const int span = worldgen_feature_span(feature.type);
            if (gx >= feature.anchor_x && gx < feature.anchor_x + span &&
                gz >= feature.anchor_z && gz < feature.anchor_z + span)
                return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Small deterministic structures                                            */
/* ------------------------------------------------------------------------- */

#define FEATURE_HOUSE_WALL 3
#define FEATURE_VILLAGE_SPAN 16   /* Four 5x5 houses on an 11-block pitch. */
#define FEATURE_HOUSE_PITCH 11
#define FEATURE_FARM_ORIGIN 5
#define FEATURE_FARM_SIZE 6

int worldgen_feature_span(uint8_t type) {
    switch (type) {
    case FEATURE_TOWER: return 3;
    case FEATURE_VILLAGE: return FEATURE_VILLAGE_SPAN;
    case FEATURE_CABIN: return 5;
    case FEATURE_PYRAMID: return 7;
    case FEATURE_RUIN: return 5;
    case FEATURE_WELL: return 5;
    case FEATURE_DOCK: return 9;
    case FEATURE_CAIRN: return 3;
    case FEATURE_CAMP: return 7;
    case FEATURE_SWAMP_HUT: return 7;
    case FEATURE_ARCH: return 5;
    case FEATURE_STALL: return 5;
    case FEATURE_LIGHTHOUSE: return 5;
    case FEATURE_OASIS: return 9;
    case FEATURE_STONE_CIRCLE: return 5;
    case FEATURE_DEAD_TREE: return 3;
    case FEATURE_ICE_SPIKE: return 5;
    default: return 3;
    }
}

typedef struct {
    uint8_t type;
    uint8_t weight;
} FeaturePick;

/* Which structures a biome offers, with the weight that doubles as its
   percentage chance inside one FEATURE_CELL_SIZE cell. Rare-biome tables
   run hotter totals on purpose: a desert or beach centre shows up on only a
   few cells per map, so a low total would silence the whole table most
   seeds. */
static const FeaturePick FEATURES_PLAINS[] = {
    {FEATURE_VILLAGE, 15}, {FEATURE_TOWER, 8}, {FEATURE_RUIN, 9},
    {FEATURE_WELL, 6}, {FEATURE_CAMP, 5}, {FEATURE_STALL, 7},
    {FEATURE_ARCH, 5}, {FEATURE_SWAMP_HUT, 5}};
static const FeaturePick FEATURES_FOREST[] = {
    {FEATURE_CABIN, 18}, {FEATURE_TOWER, 7}, {FEATURE_RUIN, 8},
    {FEATURE_CAMP, 6}, {FEATURE_ARCH, 5}};
static const FeaturePick FEATURES_TAIGA[] = {
    {FEATURE_CABIN, 18}, {FEATURE_TOWER, 7}, {FEATURE_CAMP, 5},
    {FEATURE_CAIRN, 8}};
static const FeaturePick FEATURES_TUNDRA[] = {
    {FEATURE_CABIN, 16}, {FEATURE_CAIRN, 14}, {FEATURE_CAMP, 10},
    {FEATURE_TOWER, 6}};
static const FeaturePick FEATURES_MOUNTAINS[] = {
    {FEATURE_CABIN, 12}, {FEATURE_TOWER, 8}, {FEATURE_CAIRN, 12},
    {FEATURE_ARCH, 4}};
static const FeaturePick FEATURES_DESERT[] = {
    {FEATURE_PYRAMID, 40}, {FEATURE_RUIN, 18}, {FEATURE_WELL, 12},
    {FEATURE_OASIS, 10}};
static const FeaturePick FEATURES_SHRUBLAND[] = {
    {FEATURE_RUIN, 12}, {FEATURE_CAIRN, 8}, {FEATURE_CAMP, 6},
    {FEATURE_STONE_CIRCLE, 14}};
static const FeaturePick FEATURES_SEASONAL[] = {
    {FEATURE_CABIN, 16}, {FEATURE_RUIN, 8}, {FEATURE_STONE_CIRCLE, 12},
    {FEATURE_CAMP, 5}};
static const FeaturePick FEATURES_ICE_PLAINS[] = {
    {FEATURE_CAIRN, 14}, {FEATURE_CAMP, 8}, {FEATURE_ICE_SPIKE, 20}};
static const FeaturePick FEATURES_SAVANNA[] = {
    {FEATURE_VILLAGE, 14}, {FEATURE_RUIN, 9}, {FEATURE_WELL, 6},
    {FEATURE_CAMP, 4}, {FEATURE_STALL, 5}, {FEATURE_SWAMP_HUT, 4}};
static const FeaturePick FEATURES_JUNGLE[] = {
    {FEATURE_RUIN, 11}, {FEATURE_TOWER, 7}, {FEATURE_CAMP, 5}};
static const FeaturePick FEATURES_SWAMP[] = {
    {FEATURE_RUIN, 11}, {FEATURE_CABIN, 10}, {FEATURE_SWAMP_HUT, 14}};
static const FeaturePick FEATURES_BEACH[] = {
    {FEATURE_DOCK, 30}, {FEATURE_LIGHTHOUSE, 14}, {FEATURE_WELL, 10}};

static const FeaturePick *feature_table(uint8_t biome, int *count) {
    switch (biome) {
    case BIOME_PLAINS:
        *count = (int)(sizeof FEATURES_PLAINS / sizeof FEATURES_PLAINS[0]);
        return FEATURES_PLAINS;
    case BIOME_FOREST:
        *count = (int)(sizeof FEATURES_FOREST / sizeof FEATURES_FOREST[0]);
        return FEATURES_FOREST;
    case BIOME_TAIGA:
        *count = (int)(sizeof FEATURES_TAIGA / sizeof FEATURES_TAIGA[0]);
        return FEATURES_TAIGA;
    case BIOME_TUNDRA:
        *count = (int)(sizeof FEATURES_TUNDRA / sizeof FEATURES_TUNDRA[0]);
        return FEATURES_TUNDRA;
    case BIOME_SHRUBLAND:
        *count = (int)(sizeof FEATURES_SHRUBLAND /
                       sizeof FEATURES_SHRUBLAND[0]);
        return FEATURES_SHRUBLAND;
    case BIOME_SEASONAL:
        *count = (int)(sizeof FEATURES_SEASONAL /
                       sizeof FEATURES_SEASONAL[0]);
        return FEATURES_SEASONAL;
    case BIOME_ICE_PLAINS:
        *count = (int)(sizeof FEATURES_ICE_PLAINS /
                       sizeof FEATURES_ICE_PLAINS[0]);
        return FEATURES_ICE_PLAINS;
    case BIOME_MOUNTAINS:
        *count = (int)(sizeof FEATURES_MOUNTAINS / sizeof FEATURES_MOUNTAINS[0]);
        return FEATURES_MOUNTAINS;
    case BIOME_DESERT:
        *count = (int)(sizeof FEATURES_DESERT / sizeof FEATURES_DESERT[0]);
        return FEATURES_DESERT;
    case BIOME_SAVANNA:
        *count = (int)(sizeof FEATURES_SAVANNA / sizeof FEATURES_SAVANNA[0]);
        return FEATURES_SAVANNA;
    case BIOME_JUNGLE:
        *count = (int)(sizeof FEATURES_JUNGLE / sizeof FEATURES_JUNGLE[0]);
        return FEATURES_JUNGLE;
    case BIOME_SWAMP:
        *count = (int)(sizeof FEATURES_SWAMP / sizeof FEATURES_SWAMP[0]);
        return FEATURES_SWAMP;
    case BIOME_BEACH:
        *count = (int)(sizeof FEATURES_BEACH / sizeof FEATURES_BEACH[0]);
        return FEATURES_BEACH;
    default:
        *count = 0;
        return NULL;
    }
}

/* v6 bonus layer: structures added after version 5 roll on their own cell
   hash BEFORE the legacy table runs, so extending the game never reshuffles
   the old picks (same table, same hash, same total). Only legacy biomes
   that needed new content use it; the v6 biomes carry their new structures
   in their own tables. */
static int bonus_structure(uint8_t biome, uint8_t *type, unsigned *chance) {
    switch (biome) {
    case BIOME_PLAINS: *type = FEATURE_STONE_CIRCLE; *chance = 10; return 1;
    case BIOME_DESERT: *type = FEATURE_DEAD_TREE; *chance = 35; return 1;
    case BIOME_SAVANNA: *type = FEATURE_DEAD_TREE; *chance = 15; return 1;
    case BIOME_TUNDRA: *type = FEATURE_ICE_SPIKE; *chance = 12; return 1;
    default: return 0;
    }
}

/* One candidate per FEATURE_CELL_SIZE x FEATURE_CELL_SIZE block cell. The
   biome at the cell centre picks the table; rarity, type, rotation and the
   in-cell anchor all come from the same hash, so the result is a pure
   function of (seed, version, cell) and never depends on load order. */
static int feature_for_cell_compute(uint32_t seed, uint32_t version, int ax,
                                    int az, WorldFeature *out);

/* Cross-call feature-cell memo. The per-call WgFeatureCtx above only dedups
   inside one oracle call; across calls the same handful of 96-block cells is
   re-evaluated for every cell of a LOD1 chunk (~1.15 M evaluations per chunk,
   each a footprint of up to 25 height samples). feature_for_cell is a pure
   function of (seed, version, ax, az), so a direct-mapped exact-key memo
   returns the same struct a recomputation would. Negative results are cached
   too (most cells hold no structure). Follows worldgen_memo_enable.
   Indexed by position, not by hash: every query comes from a 3x3 cell
   neighbourhood, and an 8x8 positional table can never put two keys of one
   neighbourhood in the same slot (a hashed index did, and the pair then
   evicted each other on every call). Cost: 64 x 28 B ~ 1.8 KiB static. */

typedef struct {
    uint32_t seed;
    uint32_t version;
    int32_t ax, az;
    uint8_t ok;
    WorldFeature value;
} FeatureMemoEntry;

static FeatureMemoEntry feature_memo[64];

static int feature_for_cell(uint32_t seed, uint32_t version, int ax, int az,
                            WorldFeature *out) {
    if (!sh_memo_enabled)
        return feature_for_cell_compute(seed, version, ax, az, out);
    FeatureMemoEntry *entry =
        &feature_memo[((unsigned)ax & 7u) | (((unsigned)az & 7u) << 3)];
    if (entry->version == version && entry->seed == seed &&
        entry->ax == ax && entry->az == az) {
        if (entry->ok) *out = entry->value;
        return entry->ok;
    }
    WorldFeature f;
    memset(&f, 0, sizeof f);
    const int ok = feature_for_cell_compute(seed, version, ax, az, &f);
    entry->seed = seed;
    entry->version = version;
    entry->ax = ax;
    entry->az = az;
    entry->ok = (uint8_t)(ok != 0);
    entry->value = f;
    if (ok) *out = f;
    return ok;
}

static int feature_for_cell_compute(uint32_t seed, uint32_t version, int ax,
                                    int az, WorldFeature *out) {
    const uint32_t h = hash4(ax, 0, az, WORLDGEN_LAYOUT_VERSION, seed ^ 0x5a17c0deu);
    const int centre_x = ax * FEATURE_CELL_SIZE + FEATURE_CELL_SIZE / 2;
    const int centre_z = az * FEATURE_CELL_SIZE + FEATURE_CELL_SIZE / 2;
    if (centre_x < 0 || centre_x >= WORLD_WIDTH || centre_z < 0 ||
        centre_z >= WORLD_DEPTH)
        return 0;
    const uint8_t biome = worldgen_biome_at(seed, version, centre_x, centre_z);
    uint8_t type = FEATURE_NONE;
    uint32_t hh = h;
    {
        uint8_t bonus = FEATURE_NONE;
        unsigned chance = 0;
        const uint32_t hb = hash4(ax, 7, az, WORLDGEN_LAYOUT_VERSION, seed ^ 0xb06a5u);
        if (bonus_structure(biome, &bonus, &chance) &&
            (hb % 100u) < chance) {
            type = bonus;
            hh = hb;
        }
    }
    if (type == FEATURE_NONE) {
        int pick_count = 0;
        const FeaturePick *table = feature_table(biome, &pick_count);
        if (!table || pick_count <= 0) return 0;
        unsigned total = 0;
        for (int i = 0; i < pick_count; ++i) total += table[i].weight;
        if (total == 0u || (h % 100u) >= total) return 0;
        unsigned want = (h >> 8) % total;
        type = table[pick_count - 1].type;
        for (int i = 0; i < pick_count; ++i) {
            if (want < table[i].weight) {
                type = table[i].type;
                break;
            }
            want -= table[i].weight;
        }
    }
    const int span = worldgen_feature_span(type);
    const int room = FEATURE_CELL_SIZE - span - 4;
    const int x = ax * FEATURE_CELL_SIZE + 2 +
                  (int)((hh >> 12) % (uint32_t)(room > 0 ? room : 1));
    const int z = az * FEATURE_CELL_SIZE + 2 +
                  (int)((hh >> 20) % (uint32_t)(room > 0 ? room : 1));
    if (x < 0 || x + span >= WORLD_WIDTH || z < 0 || z + span >= WORLD_DEPTH)
        return 0;
    /* Sample the footprint: reject water and steep village sites. Cabins
       take hillsides (6, like a dead tree): v8 crags would otherwise refuse
       every cabin site on a mountain seed, and a log cabin on a slope is
       exactly the Beta-mountain postcard. */
    const int max_slope = type == FEATURE_VILLAGE ? 3
                          : type == FEATURE_PYRAMID ? 3
                          : type == FEATURE_RUIN ? 5
                          : type == FEATURE_CABIN ? 6
                          : type == FEATURE_DEAD_TREE ? 6
                          : type == FEATURE_ICE_SPIKE ? 5 : 4;
    const int step = span > 4 ? span / 4 : 1;
    /* Waterfront types sample the shoreline instead of dry land: the dock
       needs water inside the footprint and dry ground beside it, the swamp
       hut tolerates shallows, the lighthouse wants low dry coast. The oasis
       digs its own pond, so it takes the dry rule like everything else.
       Everything non-waterfront keeps the dry rule. */
    const int waterfront = type == FEATURE_DOCK ||
                           type == FEATURE_SWAMP_HUT ||
                           type == FEATURE_LIGHTHOUSE;
    int min_h = 1 << 30, max_h = -(1 << 30);
    WG_FFC_EVENT(0);
    for (int dz = 0; dz < span; dz += step) {
        for (int dx = 0; dx < span; dx += step) {
            WG_FFC_EVENT(4);
            WG_BEGIN(WG_FOOTPRINT_SH);
            const int cell_h = worldgen_surface_height(seed, version, x + dx,
                                                       z + dz);
            WG_END(WG_FOOTPRINT_SH);
            if (cell_h < 0) return 0;
            if (cell_h < min_h) min_h = cell_h;
            if (cell_h > max_h) max_h = cell_h;
            if (!waterfront && cell_h <= WORLD_SEA_LEVEL + 1) {
                WG_FFC_EVENT(1);
                return 0;
            }
        }
    }
    if (type == FEATURE_DOCK) {
        /* Piers straddle the waterline. */
        if (min_h > WORLD_SEA_LEVEL || max_h < WORLD_SEA_LEVEL + 1) {
            WG_FFC_EVENT(1);
            return 0;
        }
    } else if (type == FEATURE_SWAMP_HUT) {
        if (min_h < WORLD_SEA_LEVEL - 3) {
            WG_FFC_EVENT(1);
            return 0;
        }
        if (max_h - min_h > 4) { WG_FFC_EVENT(2); return 0; }
    } else if (type == FEATURE_LIGHTHOUSE) {
        if (min_h < WORLD_SEA_LEVEL + 1 || min_h > WORLD_SEA_LEVEL + 4) {
            WG_FFC_EVENT(1);
            return 0;
        }
        if (max_h - min_h > 4) { WG_FFC_EVENT(2); return 0; }
    } else if (type == FEATURE_ICE_SPIKE) {
        /* Frozen-shore tolerant: a needle on sea ice is the postcard, so
           one block under the waterline is allowed and the slope gets one
           extra block over the default. */
        if (min_h < WORLD_SEA_LEVEL - 1) {
            WG_FFC_EVENT(1);
            return 0;
        }
        if (max_h - min_h > max_slope) { WG_FFC_EVENT(2); return 0; }
    } else if (max_h - min_h > max_slope) {
        WG_FFC_EVENT(2);
        return 0;
    }
    WG_FFC_EVENT(3);
    out->type = type;
    out->rotation = (uint8_t)((hh >> 26) & 3u);
    out->anchor_x = (int16_t)x;
    out->anchor_z = (int16_t)z;
    out->id = hh;
    return 1;
}


/* Doorway mask shared by houses and cabins: one open cell per wall side. */
static int template_door(uint8_t rotation, int dx, int dz, int size) {
    switch (rotation & 3u) {
    case 0: return dz == 0 && dx == size / 2;
    case 1: return dx == size - 1 && dz == size / 2;
    case 2: return dz == size - 1 && dx == size / 2;
    default: return dx == 0 && dz == size / 2;
    }
}

/* One 5x5 dwelling in the Beta village look: cobblestone foundation, log
   corner pillars, plank (or timber) walls, a glass window per free wall, a
   closed wooden door on the rotation side, a torch inside, and a stepped
   pyramid roof that reads as pitched from every angle, including above.
   Used by villages and cabins; the roof material contrasts the walls. */
static int dwelling_cell(int gx, int gy, int gz, int hx, int hz, int ground,
                         uint8_t rotation, uint8_t wall_block,
                         uint8_t roof_block, int with_glass, uint8_t *out) {
    const int dx = gx - hx, dz = gz - hz;
    if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
    const int ly = gy - ground;
    if (ly == 0) {
        *out = BLOCK_COBBLESTONE;
        return 1;
    }
    if (ly >= 1 && ly <= FEATURE_HOUSE_WALL) {
        const int edge = dx == 0 || dx == 4 || dz == 0 || dz == 4;
        if (!edge) {
            /* Interior: a torch on the floor, otherwise open air. */
            if (ly == 1 && dx == 2 && dz == 2) {
                *out = BLOCK_TORCH;
                return 1;
            }
            return 0;
        }
        /* Log pillars on the four corners, full height. */
        if ((dx == 0 || dx == 4) && (dz == 0 || dz == 4)) {
            *out = BLOCK_WOOD;
            return 1;
        }
        /* Closed wooden door, two high, on the rotation side. */
        if (template_door(rotation, dx, dz, 5)) {
            if (ly <= 2) {
                *out = BLOCK_WOOD_DOOR;
                return 1;
            }
        } else if (with_glass && ly == 2 &&
                   ((dx == 2 && (dz == 0 || dz == 4)) ||
                    (dz == 2 && (dx == 0 || dx == 4)))) {
            *out = BLOCK_GLASS;
            return 1;
        }
        *out = wall_block;
        return 1;
    }
    /* Stepped pyramid roof: 5x5, then 3x3, then the cap. */
    if (ly == FEATURE_HOUSE_WALL + 1) {
        *out = roof_block;
        return 1;
    }
    if (ly == FEATURE_HOUSE_WALL + 2) {
        if (dx >= 1 && dx <= 3 && dz >= 1 && dz <= 3) {
            *out = roof_block;
            return 1;
        }
        return 0;
    }
    if (ly == FEATURE_HOUSE_WALL + 3) {
        if (dx == 2 && dz == 2) {
            *out = roof_block;
            return 1;
        }
        return 0;
    }
    return 0;
}

/* The village farm: farmland rows with crops around a water channel, ringed
   by a fence. 6x6 at anchor + FEATURE_FARM_ORIGIN. */
static int farm_cell(int gx, int gy, int gz, int fx, int fz, int ground,
                     uint8_t *out) {
    const int dx = gx - fx, dz = gz - fz;
    if (dx < 0 || dx >= FEATURE_FARM_SIZE || dz < 0 || dz >= FEATURE_FARM_SIZE)
        return 0;
    const int ly = gy - ground;
    const int ring = dx == 0 || dx == FEATURE_FARM_SIZE - 1 || dz == 0 ||
                     dz == FEATURE_FARM_SIZE - 1;
    if (ly == 0) {
        *out = ring ? BLOCK_COBBLESTONE : BLOCK_FARMLAND;
        return 1;
    }
    if (ly == 1) {
        if (ring) {
            *out = BLOCK_FENCE;
            return 1;
        }
        if (dx == 2 || dx == 3) return 0;   /* open water channel */
        *out = BLOCK_CROPS;
        return 1;
    }
    if (ly == 2) {
        /* Lamp posts on the four fence corners: a torch over each corner
           post, so the farm glows at night. */
        const int last = FEATURE_FARM_SIZE - 1;
        if ((dx == 0 || dx == last) && (dz == 0 || dz == last)) {
            *out = BLOCK_TORCH;
            return 1;
        }
        return 0;
    }
    return 0;
}

/* Whether the RUIN template places a block at (gx,gy,gz), given its centre
   ground height. Mirrors the stamping below; used to require that a wall
   stone rests on a present stone, so the floor's random gaps can never leave
   a single stone floating above a sloped site's surface. */
static int ruin_cell_present(const WorldFeature *f, int gx, int gy, int gz,
                             int ground) {
    const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
    if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
    const int ly = gy - ground;
    const uint32_t h = hash3(gx, gy, gz, f->id ^ 0x9e3779b9u);
    if (ly == 0) return (h % 100u) >= 18u;
    if (ly < 1 || ly > 3) return 0;
    const int wall = dz == 0 || (dx == 4 && dz <= 2);
    if (!wall) return 0;
    const int height_limit = 1 + (int)((f->id >> 8) % 3u);
    if (ly > height_limit) return 0;
    return (h % 100u) >= 22u;
}

/* True when the template defines a block for the cell (including deliberate
   air such as a doorway). Mirrors the stamping in worldgen_generate_section. */
static int feature_template_cell(const WorldFeature *f, uint32_t seed,
                                 uint32_t version, int gx, int gy, int gz,
                                 uint8_t *out) {
    if (f->type == FEATURE_TOWER) {
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 2 || dz < 0 || dz > 2) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 1,
                                                   f->anchor_z + 1);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        if (ly == 0) {
            *out = BLOCK_COBBLESTONE;
            return 1;
        }
        if (ly >= 1 && ly <= 8) {
            if ((dx == 0 || dx == 2) && (dz == 0 || dz == 2)) {
                *out = BLOCK_WOOD;   /* corner posts; interior stays open */
                return 1;
            }
            return 0;
        }
        if (ly == 9 || ly == 10) {
            *out = BLOCK_PLANKS;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_VILLAGE) {
        for (int house = 0; house < 4; ++house) {
            const int hx = f->anchor_x + (house & 1) * FEATURE_HOUSE_PITCH;
            const int hz = f->anchor_z + (house >> 1) * FEATURE_HOUSE_PITCH;
            if (gx < hx || gx > hx + 4 || gz < hz || gz > hz + 4) continue;
            const int ground = worldgen_surface_height(seed, version, hx + 2,
                                                       hz + 2);
            if (ground < 0) continue;
            /* Doors face different sides so a village reads as a settlement;
               roofs alternate timber and cobblestone for the same reason. */
            const uint8_t rotation =
                (uint8_t)((f->rotation + (unsigned)house) & 3u);
            const uint8_t roof = ((unsigned)house + (f->id & 1u)) & 1u
                                     ? BLOCK_WOOD
                                     : BLOCK_COBBLESTONE;
            if (dwelling_cell(gx, gy, gz, hx, hz, ground, rotation,
                              BLOCK_PLANKS, roof, 1, out))
                return 1;
        }
        const int fx = f->anchor_x + FEATURE_FARM_ORIGIN;
        const int fz = f->anchor_z + FEATURE_FARM_ORIGIN;
        if (gx >= fx && gx < fx + FEATURE_FARM_SIZE && gz >= fz &&
            gz < fz + FEATURE_FARM_SIZE) {
            const int ground = worldgen_surface_height(seed, version,
                                                       fx + FEATURE_FARM_SIZE / 2,
                                                       fz + FEATURE_FARM_SIZE / 2);
            if (ground >= 0 && farm_cell(gx, gy, gz, fx, fz, ground, out))
                return 1;
        }
        /* Gravel lanes in the gaps between houses and farm, draped over the
           terrain's own surface so they read as paths from above. Bounded
           to the footprint: without the span guard the lanes leak across
           the whole feature cell. */
        {
            const int lx = gx - f->anchor_x, lz = gz - f->anchor_z;
            if (lx < 0 || lx >= FEATURE_VILLAGE_SPAN || lz < 0 ||
                lz >= FEATURE_VILLAGE_SPAN)
                return 0;
            const int lane_x = lx >= 5 && lx <= 10 && (lz <= 4 || lz >= 11);
            const int lane_z = lz >= 5 && lz <= 10 && (lx <= 4 || lx >= 11);
            if (lane_x || lane_z) {
                const int ground = worldgen_surface_height(seed, version, gx,
                                                           gz);
                if (ground >= 0 && gy == ground) {
                    *out = BLOCK_GRAVEL;
                    return 1;
                }
            }
        }
        return 0;
    }
    if (f->type == FEATURE_CABIN) {
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        /* Alternate timber each cell so neighbouring cabins differ. */
        const uint8_t wall = (f->id & 1u) ? BLOCK_SPRUCE_WOOD : BLOCK_WOOD;
        return dwelling_cell(gx, gy, gz, f->anchor_x, f->anchor_z, ground,
                             f->rotation, wall, BLOCK_PLANKS, 1, out);
    }
    if (f->type == FEATURE_PYRAMID) {
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 6 || dz < 0 || dz > 6) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 3,
                                                   f->anchor_z + 3);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        if (ly == 0) {
            *out = BLOCK_SANDSTONE;
            return 1;
        }
        if (ly < 0 || ly > 3) return 0;
        if (ly >= 2) {
            /* Solid stepped top, which is also the chamber's ceiling: the
               burial room below stays dark until the player brings light. */
            const int inset = ly;
            if (dx < inset || dx > 6 - inset || dz < inset || dz > 6 - inset)
                return 0;
            *out = BLOCK_SANDSTONE;
            return 1;
        }
        /* Level 1: a 5x5 sandstone ring around a 3x3 chamber, with one
           doorway on the rotation side. */
        const int on_ring = dx == 1 || dx == 5 || dz == 1 || dz == 5;
        if (!on_ring) {
            if (dx == 3 && dz == 3) {
                *out = BLOCK_TORCH;
                return 1;
            }
            return 0;   /* hollow chamber */
        }
        if (dx >= 1 && dx <= 5 && dz >= 1 && dz <= 5 &&
            template_door(f->rotation, dx - 1, dz - 1, 5)) {
            *out = BLOCK_AIR;   /* entrance */
            return 1;
        }
        *out = BLOCK_SANDSTONE;
        return 1;
    }
    if (f->type == FEATURE_RUIN) {
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        const uint32_t h = hash3(gx, gy, gz, f->id ^ 0x9e3779b9u);
        if (ly == 0) {
            if ((h % 100u) < 18u) return 0;   /* gaps in the old floor */
            *out = (h % 5u) == 0u ? BLOCK_MOSSY_COBBLESTONE
                                  : BLOCK_COBBLESTONE;
            return 1;
        }
        if (ly < 1 || ly > 3) return 0;
        /* Two collapsed walls: a full run along one edge and a stub beside it. */
        const int wall = dz == 0 || (dx == 4 && dz <= 2);
        if (!wall) return 0;
        const int height_limit = 1 + (int)((f->id >> 8) % 3u);
        if (ly > height_limit) return 0;
        if ((h % 100u) < 22u) return 0;   /* missing stones */
        /* Never leave a stone without the stone below it: the ruin's ground is
           the centre-column surface, so on a sloped site the floor can have an
           18% gap under a wall stone, which would strut a single block into
           the sky. Requiring the support keeps every wall anchored. */
        if (!ruin_cell_present(f, gx, gy - 1, gz, ground)) return 0;
        *out = (h % 5u) == 0u ? BLOCK_MOSSY_COBBLESTONE : BLOCK_COBBLESTONE;
        return 1;
    }
    if (f->type == FEATURE_WELL) {
        /* Cobble ring, water heart, four fence posts and a slab lid with a
           lamp corner. */
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        const int ring = dx == 0 || dx == 4 || dz == 0 || dz == 4;
        if (ly == 0) {
            if (ring) {
                *out = BLOCK_COBBLESTONE;
                return 1;
            }
            if (dx == 2 && dz == 2) {
                *out = BLOCK_WATER;
                return 1;
            }
            return 0;
        }
        if (ly == 1 || ly == 2) {
            if ((dx == 1 || dx == 3) && (dz == 1 || dz == 3)) {
                *out = BLOCK_FENCE;
                return 1;
            }
            return 0;
        }
        if (ly == 3) {
            *out = BLOCK_SLAB;
            return 1;
        }
        if (ly == 4 && dx == 0 && dz == 0) {
            *out = BLOCK_TORCH;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_DOCK) {
        /* Single-file pier from the anchor toward open water, axis by
           rotation. Deck only where pilings reach the seabed (cap 5), so a
           deep end reads as a broken pier, never as floating planks. */
        const int along_x = (f->rotation & 1u) == 0;
        const int t = along_x ? gx - f->anchor_x : gz - f->anchor_z;
        const int side = along_x ? gz - f->anchor_z : gx - f->anchor_x;
        if (t < 0 || t > 8 || side != 0) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x, f->anchor_z);
        if (ground < 0) return 0;
        const int deck = ground > WORLD_SEA_LEVEL + 1 ? ground + 1
                                                      : WORLD_SEA_LEVEL + 2;
        const int px = along_x ? f->anchor_x + t : f->anchor_x;
        const int pz = along_x ? f->anchor_z : f->anchor_z + t;
        const int seabed = worldgen_surface_height(seed, version, px, pz);
        if (seabed < 0) return 0;
        const int depth = deck - seabed;
        if (depth < 1 || depth > 5) return 0;
        if (gy == deck) {
            *out = BLOCK_PLANKS;
            return 1;
        }
        if (gy > seabed && gy < deck) {
            *out = BLOCK_FENCE;
            return 1;
        }
        if (gy == deck + 1 && t == 8) {
            *out = BLOCK_TORCH;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_CAIRN) {
        /* Trail marker: cobble floor, a stacked pillar, torch or snow cap. */
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 2 || dz < 0 || dz > 2) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 1,
                                                   f->anchor_z + 1);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        const int height = 3 + (int)((f->id >> 4) % 3u);
        if (ly == 0) {
            *out = BLOCK_COBBLESTONE;
            return 1;
        }
        if (dx == 1 && dz == 1) {
            if (ly >= 1 && ly <= height) {
                *out = (ly & 1) ? BLOCK_STONE : BLOCK_COBBLESTONE;
                return 1;
            }
            if (ly == height + 1) {
                *out = ground >= SNOW_LEVEL - 2 ? BLOCK_SNOW_BLOCK
                                                : BLOCK_TORCH;
                return 1;
            }
        }
        return 0;
    }
    if (f->type == FEATURE_CAMP) {
        /* Wool tent on fence poles, a cobble fire ring with a torch heart
           and a lying-log pile. */
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 6 || dz < 0 || dz > 6) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 3,
                                                   f->anchor_z + 3);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        if (ly == 1 && dz >= 2 && dz <= 4 && dx >= 1 && dx <= 5) {
            *out = BLOCK_WOOL;
            return 1;
        }
        if (ly == 2 && dz == 3 && dx >= 1 && dx <= 5) {
            *out = BLOCK_WOOL;
            return 1;
        }
        if ((ly == 1 || ly == 2) &&
            ((dx == 0 && dz == 3) || (dx == 6 && dz == 3))) {
            *out = BLOCK_FENCE;
            return 1;
        }
        if (ly == 0 && ((dx == 5 && dz == 0) || (dx == 5 && dz == 2) ||
                        (dx == 4 && dz == 1) || (dx == 6 && dz == 1))) {
            *out = BLOCK_COBBLESTONE;
            return 1;
        }
        if (ly == 1 && dx == 5 && dz == 1) {
            *out = BLOCK_TORCH;
            return 1;
        }
        if (ly == 1 && dx == 1 && (dz == 1 || dz == 2)) {
            *out = BLOCK_WOOD;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_SWAMP_HUT) {
        /* Stilt hut over shallows: plank deck on fence pilings, plank walls
           with a rotation door, slab roof and a lamp inside. Deck cells over
           deep spots are left out (holes, not floaters). */
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 6 || dz < 0 || dz > 6) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 3,
                                                   f->anchor_z + 3);
        if (ground < 0) return 0;
        const int deck = ground > WORLD_SEA_LEVEL + 1 ? ground + 1
                                                      : WORLD_SEA_LEVEL + 2;
        const int on_deck = dx >= 1 && dx <= 5 && dz >= 1 && dz <= 5;
        const int ring = on_deck && (dx == 1 || dx == 5 || dz == 1 || dz == 5);
        if (gy == deck) {
            if (on_deck) {
                *out = BLOCK_PLANKS;
                return 1;
            }
            return 0;
        }
        if (ring && gy < deck) {
            const int seabed = worldgen_surface_height(seed, version, gx, gz);
            if (seabed >= 0 && deck - seabed >= 1 && deck - seabed <= 5 &&
                gy > seabed) {
                *out = BLOCK_FENCE;
                return 1;
            }
            return 0;
        }
        const int in_hut = dx >= 2 && dx <= 4 && dz >= 2 && dz <= 4;
        if (in_hut && (gy == deck + 1 || gy == deck + 2)) {
            if (template_door(f->rotation, dx - 2, dz - 2, 3)) return 0;
            if (dx == 3 && dz == 3 && gy == deck + 1) {
                *out = BLOCK_TORCH;
                return 1;
            }
            *out = BLOCK_PLANKS;
            return 1;
        }
        if (dx >= 1 && dx <= 5 && dz >= 1 && dz <= 5 && gy == deck + 3) {
            *out = BLOCK_SLAB;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_ARCH) {
        /* Two pillars and a lintel, mossy by hash; every third arch fell
           (stubs and ground stones, no floating lintel). */
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        const uint32_t h = hash3(gx, gy, gz, f->id ^ 0xa9c4u);
        const uint8_t stone =
            (h % 5u) == 0u ? BLOCK_MOSSY_COBBLESTONE : BLOCK_COBBLESTONE;
        if ((f->id % 3u) == 0u) {
            if (ly == 0 && ((dx == 1 && dz == 2) || (dx == 3 && dz == 2))) {
                *out = stone;
                return 1;
            }
            if (ly <= 1 && ((dx == 0 && dz == 2) || (dx == 4 && dz == 2))) {
                *out = stone;
                return 1;
            }
            return 0;
        }
        if ((dx == 0 || dx == 4) && dz == 2 && ly >= 0 && ly <= 2) {
            *out = stone;
            return 1;
        }
        if (dz == 2 && dx >= 0 && dx <= 4 && ly == 3) {
            *out = stone;
            return 1;
        }
        if (dz == 2 && dx >= 1 && dx <= 3 && ly == 4) {
            *out = BLOCK_SLAB;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_STALL) {
        /* Market stall: fence posts, a tattered wool awning, a plank
           counter, an (inert) chest and a lamp on the counter. */
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        if ((ly == 1 || ly == 2) &&
            ((dx == 1 || dx == 3) && (dz == 1 || dz == 3))) {
            *out = BLOCK_FENCE;
            return 1;
        }
        if (ly == 3) {
            const uint32_t h = hash3(gx, gy, gz, f->id ^ 0x5a11u);
            if ((h % 7u) == 0u) return 0;   /* tattered hole */
            *out = BLOCK_WOOL;
            return 1;
        }
        if (ly == 1) {
            if (dx >= 1 && dx <= 3 && dz == 2) {
                *out = BLOCK_PLANKS;
                return 1;
            }
            if (dx == 2 && dz == 1) {
                *out = BLOCK_CHEST;
                return 1;
            }
        }
        if (ly == 2 && dx == 2 && dz == 2) {
            *out = BLOCK_TORCH;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_LIGHTHOUSE) {
        /* Tapered coastal tower: cobble base, white wool band, glass lamp
           room, slab cap and beacon torch. */
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        const int core = dx >= 1 && dx <= 3 && dz >= 1 && dz <= 3;
        if (ly == 0) {
            *out = BLOCK_COBBLESTONE;
            return 1;
        }
        if (!core) return 0;
        if (ly == 1 || ly == 2) {
            *out = BLOCK_COBBLESTONE;
            return 1;
        }
        if (ly == 3) {
            *out = BLOCK_WOOL;
            return 1;
        }
        if (ly == 4) {
            const int edge = dx == 1 || dx == 3 || dz == 1 || dz == 3;
            if (edge) {
                *out = BLOCK_GLASS;
                return 1;
            }
            return 0;
        }
        if (ly == 5) {
            *out = BLOCK_SLAB;
            return 1;
        }
        if (ly == 6 && dx == 2 && dz == 2) {
            *out = BLOCK_TORCH;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_OASIS) {
        /* Dug pond on dry land: a 3x3 water heart (the sampler keeps it dry,
           so this is always a dig, never a flood), a draped sandstone ring
           and cane tufts on dry sand nearby. */
        const int dx = gx - f->anchor_x - 4, dz = gz - f->anchor_z - 4;
        if (dx < -4 || dx > 4 || dz < -4 || dz > 4) return 0;
        const int ground = worldgen_surface_height(seed, version, gx, gz);
        if (ground < 0) return 0;
        const int d2 = dx * dx + dz * dz;
        if (dx >= -1 && dx <= 1 && dz >= -1 && dz <= 1) {
            if (gy == ground) {
                *out = BLOCK_WATER;
                return 1;
            }
            return 0;
        }
        if (d2 >= 6 && d2 <= 12) {
            if (gy == ground) {
                *out = BLOCK_SANDSTONE;
                return 1;
            }
            return 0;
        }
        /* Outer tufts: dry sand only, a third of the ring cells. */
        if (d2 > 12 && d2 <= 20 &&
            (gy == ground + 1 || gy == ground + 2) &&
            ground > WORLD_SEA_LEVEL &&
            (hash3(gx, 0, gz, f->id ^ 0x0a515u) % 3u) == 0u) {
            const uint8_t biome = worldgen_biome_at(seed, version, gx, gz);
            if (column_surface_block(gx, gz, ground, biome, seed, version) ==
                BLOCK_SAND) {
                *out = BLOCK_SUGAR_CANE;
                return 1;
            }
        }
        return 0;
    }
    if (f->type == FEATURE_STONE_CIRCLE) {
        /* Mossy ring on a cobble plaza: a full ly0 foundation (every cell
           side-supports its neighbours, so no slope can float it), eight
           pillar slots around a cobble heart, six of them raised (two stay
           stumps by hash), so every circle reads old without ever
           floating. */
        const int dx = gx - f->anchor_x - 2, dz = gz - f->anchor_z - 2;
        if (dx < -2 || dx > 2 || dz < -2 || dz > 2) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        const int ring = ((dx == 2 || dx == -2) && (dz == 1 || dz == -1)) ||
                         ((dx == 1 || dx == -1) && (dz == 2 || dz == -2));
        if (ly == 0) {
            *out = BLOCK_COBBLESTONE;
            return 1;
        }
        if (!ring && !(dx == 0 && dz == 0)) return 0;
        const int tall =
            (int)((hash3(f->anchor_x + dx, 0, f->anchor_z + dz,
                         f->id ^ 0xc1c1eu) % 4u) != 0u);
        if (dx == 0 && dz == 0) {
            if (ly == 1) {
                *out = BLOCK_MOSSY_COBBLESTONE;
                return 1;
            }
            return 0;
        }
        if (ly == 1 || (tall && ly == 2)) {
            *out = (ly & 1) ? BLOCK_MOSSY_COBBLESTONE : BLOCK_COBBLESTONE;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_DEAD_TREE) {
        /* Desert snag: one bare wood trunk, no canopy, on the sand. */
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 2 || dz < 0 || dz > 2) return 0;
        if (dx != 1 || dz != 1) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 1,
                                                   f->anchor_z + 1);
        if (ground < 0) return 0;
        const int trunk = 3 + (int)((f->id >> 6) % 3u);
        const int ly = gy - ground;
        if (ly >= 1 && ly <= trunk) {
            *out = BLOCK_WOOD;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_ICE_SPIKE) {
        /* Frozen fountain: a tall ice needle with four short stubs on a
           snow pad. Only tables in freezing biomes offer it, and the dry
           sampler keeps it out of open water. */
        const int dx = gx - f->anchor_x - 2, dz = gz - f->anchor_z - 2;
        if (dx < -2 || dx > 2 || dz < -2 || dz > 2) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        /* Packed-snow pad under the whole footprint: side-connected, so
           the needle and its stubs can never float on a slope. */
        if (ly == 0) {
            *out = BLOCK_SNOW_BLOCK;
            return 1;
        }
        if (dx == 0 && dz == 0) {
            const int height = 4 + (int)((f->id >> 6) % 4u);
            if (ly >= 1 && ly <= height) {
                *out = BLOCK_ICE;
                return 1;
            }
            return 0;
        }
        const int stub = (dx == 1 || dx == -1) && (dz == 1 || dz == -1);
        if (!stub) return 0;
        if (ly == 1 || ly == 2) {
            *out = BLOCK_ICE;
            return 1;
        }
        return 0;
    }
    return 0;
}

size_t worldgen_features_for_chunk(uint32_t seed, uint32_t version,
                                   int chunk_x, int chunk_z,
                                   WorldFeature out[WORLDGEN_FEATURE_LIMIT]) {
    if (!WORLDGEN_WG(version) || !out) return 0;
    if (chunk_x < 0 || chunk_x >= WORLD_CHUNKS_X || chunk_z < 0 ||
        chunk_z >= WORLD_CHUNKS_Z)
        return 0;
    const int block_x0 = chunk_x * 16, block_z0 = chunk_z * 16;
    const int cell_x = block_x0 / FEATURE_CELL_SIZE;
    const int cell_z = block_z0 / FEATURE_CELL_SIZE;
    size_t count = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ax = cell_x + dx, az = cell_z + dz;
            if (ax < 0 || az < 0) continue;
            WorldFeature feature;
            if (!feature_for_cell(seed, version, ax, az, &feature)) continue;
            const int span = worldgen_feature_span(feature.type);
            if (feature.anchor_x + span < block_x0 ||
                feature.anchor_x > block_x0 + 15 ||
                feature.anchor_z + span < block_z0 ||
                feature.anchor_z > block_z0 + 15)
                continue;
            if (count < WORLDGEN_FEATURE_LIMIT) out[count++] = feature;
        }
    }
    /* Insertion sort by id: query order must not change the result. */
    for (size_t i = 1; i < count; ++i) {
        const WorldFeature key = out[i];
        size_t j = i;
        while (j > 0 && out[j - 1].id > key.id) {
            out[j] = out[j - 1];
            --j;
        }
        out[j] = key;
    }
    return count;
}

/* Lowest-id feature covering the cell wins, matching the section stamp. */
static int feature_cell(uint32_t seed, uint32_t version, int gx, int gy,
                        int gz, uint8_t *out, WgFeatureCtx *ctx) {
    const int cell_x = gx / FEATURE_CELL_SIZE;
    const int cell_z = gz / FEATURE_CELL_SIZE;
    int found = 0;
    uint32_t best_id = 0;
    uint8_t best_block = BLOCK_AIR;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ax = cell_x + dx, az = cell_z + dz;
            if (ax < 0 || az < 0) continue;
            WorldFeature feature;
            int wg_fok_;
            WG_FFC(1, ax, az);
            WG_BEGIN(WG_FEATURE_FOR_CELL);
            wg_fok_ = feature_for_cell_ctx(seed, version, ax, az, &feature, ctx);
            WG_END(WG_FEATURE_FOR_CELL);
            if (!wg_fok_) { WG_EARLY(WG_FEATURE_FOR_CELL); continue; }
            uint8_t value = BLOCK_AIR;
            if (!feature_template_cell(&feature, seed, version, gx, gy, gz,
                                       &value))
                continue;
            if (!found || feature.id < best_id) {
                found = 1;
                best_id = feature.id;
                best_block = value;
            }
        }
    }
    if (found) {
        *out = best_block;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Single-cell oracle (terrain, trees, ground cover and structures)          */
/* ------------------------------------------------------------------------- */

int worldgen_block_at(uint32_t seed, uint32_t version, int x, int y, int z,
                      uint8_t *out) {
    if (!WORLDGEN_WG(version)) return WORLDGEN_UNSUPPORTED_VERSION;
    if (!out || x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH ||
        y < 0 || y >= WORLD_HEIGHT)
        return WORLDGEN_INVALID_COORD;
    WG_ORACLE();
    const uint32_t cave_salt = seed ^ 0x6f4f2311u;
    const uint32_t ore_salt = seed ^ 0x1b873593u;
    int height;
    { WG_BEGIN(WG_SURFACE_HEIGHT);
      height = worldgen_surface_height(seed, version, x, z);
      WG_END(WG_SURFACE_HEIGHT); }
    if (height < 0) { WG_ORACLE_END(); return height; }
    uint8_t biome;
    { WG_BEGIN(WG_BIOME);
      biome = worldgen_biome_at(seed, version, x, z);
      WG_END(WG_BIOME); }
    uint8_t surface_block;
    { WG_BEGIN(WG_SURFACE_BLOCK);
      surface_block = column_surface_block(x, z, height, biome, seed, version);
      WG_END(WG_SURFACE_BLOCK); }
    int frozen;
    { WG_BEGIN(WG_FROZEN);
      frozen = column_frozen(height, biome);
      WG_END(WG_FROZEN); }
    uint8_t value = BLOCK_AIR;
    { WG_BEGIN(WG_TERRAIN);
      terrain_cell(x, y, z, height, biome, surface_block, frozen, cave_salt,
                   ore_salt, &value);
      WG_END(WG_TERRAIN); }
    /* Dungeons carve and shell right after terrain (their `cur` is pure
       terrain in both paths: valid boxes never overlap); lakes run next and
       see dungeon-modified cells in both paths too. */
    if (y >= 5) {
        const int ccx = x >> 4, ccz = z >> 4;
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                for (int w = 0; w < DUNGEON_TRIES; ++w) {
                    DungeonBox box;
                    if (!dungeon_candidate(seed, ccx + dx, ccz + dz, w, &box))
                        continue;
                    if (x < box.cx - box.ex - 1 || x > box.cx + box.ex + 1 ||
                        z < box.cz - box.ez - 1 || z > box.cz + box.ez + 1 ||
                        y < box.cy - 1 || y > box.cy + 3)
                        continue;
                    if (!dungeon_for_chunk(seed, version, ccx + dx, ccz + dz,
                                           w, &box))
                        continue;
                    uint8_t dug = BLOCK_AIR;
                    if (dungeon_box_cell(&box, x, y, z, value, &dug))
                        value = dug;
                }
            }
        }
    }
    {
        const int ccx = x >> 4, ccz = z >> 4;
        if (y <= height) {
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    LakeDisc lake;
                    if (!lake_for_chunk(seed, version, ccx + dx, ccz + dz,
                                        &lake))
                        continue;
                    uint8_t fill = BLOCK_AIR;
                    if (lake_disc_cell(seed, version, &lake, x, y, z, height,
                                       surface_block, biome, value, &fill))
                        value = fill;
                }
            }
        }
    }
    /* Waterfalls pour after lakes and before trees: trunks still win over a
       fall and leaves only fill air, exactly like the section stamp below.
       A fall column sits one step downhill of its lip, so the oracle checks
       the four neighbours as candidate lips. */
    {
        static const int DX[4] = {1, -1, 0, 0};
        static const int DZ[4] = {0, 0, 1, -1};
        int n;
        for (n = 0; n < 4; ++n) {
            FallLine fall;
            uint8_t wf = BLOCK_AIR;
            if (!fall_for_column(seed, version, x - DX[n], z - DZ[n],
                                 &fall))
                continue;
            if (fall_cell(&fall, x, y, z, value, &wf)) value = wf;
        }
    }
    WgFeatureCtx wg_ctx;
    wg_ctx.used = 0;
    uint8_t tree = BLOCK_AIR;
    int wg_tree_hit_;
    { WG_BEGIN(WG_TREE);
      wg_tree_hit_ = tree_cell(seed, version, x, y, z, &tree, &wg_ctx);
      WG_END(WG_TREE); }
    if (!wg_tree_hit_) WG_EARLY(WG_TREE);
    if (wg_tree_hit_) {
        if (tree == BLOCK_WOOD || tree == BLOCK_BIRCH_WOOD ||
            tree == BLOCK_SPRUCE_WOOD)
            value = tree;   /* trunks always win */
        else if (value == BLOCK_AIR)
            value = tree;
    }
    /* Ground cover grows into open air only, exactly like the section stamp.
       Structure footprints stay clear: no flowers on house floors. */
    PlantAnchor plant;
    int wg_plant_hit_ = 0, wg_blocked_ = 0;
    { WG_BEGIN(WG_PLANT);
      wg_plant_hit_ = plant_for_column(seed, version, x, z, height,
                                       surface_block, biome, &plant);
      WG_END(WG_PLANT); }
    if (!wg_plant_hit_) WG_EARLY(WG_PLANT);
    if (wg_plant_hit_) {
        { WG_BEGIN(WG_TREE_BLOCKED);
          wg_blocked_ = tree_blocked_by_feature(seed, version, x, z, &wg_ctx);
          WG_END(WG_TREE_BLOCKED); }
        if (wg_blocked_) WG_EARLY(WG_TREE_BLOCKED);
    }
    if (wg_plant_hit_ && !wg_blocked_ && y > height &&
        y <= height + (int)plant.count && value == BLOCK_AIR)
        value = plant.block;
    /* Structures are stamped last and always win, including deliberate air. */
    uint8_t feature = BLOCK_AIR;
    int wg_feat_hit_;
    { WG_BEGIN(WG_FEATURE);
      wg_feat_hit_ = feature_cell(seed, version, x, y, z, &feature, &wg_ctx);
      WG_END(WG_FEATURE); }
    if (!wg_feat_hit_) WG_EARLY(WG_FEATURE);
    if (wg_feat_hit_) value = feature;
    *out = value;
    WG_ORACLE_END();
    return WORLDGEN_OK;
}

/* ------------------------------------------------------------------------- */
/* Section generation                                                        */
/* ------------------------------------------------------------------------- */

/* Stamps every block of one tree that falls inside this section. Canopies
   only fill air, trunks always win, and both come from the same predicates
   the oracle uses. */
static void stamp_tree(const TreeAnchor *tree, int base_x, int base_y,
                       int base_z, uint8_t *blocks, int trunk_pass) {
    int min_x, max_x, min_y, max_y, min_z, max_z;
    tree_bounds(tree, &min_x, &max_x, &min_y, &max_y, &min_z, &max_z);
    if (max_x < base_x || min_x > base_x + 15) return;
    if (max_z < base_z || min_z > base_z + 15) return;
    if (max_y < base_y || min_y > base_y + 15) return;
    const int x0 = min_x < base_x ? base_x : min_x;
    const int x1 = max_x > base_x + 15 ? base_x + 15 : max_x;
    const int z0 = min_z < base_z ? base_z : min_z;
    const int z1 = max_z > base_z + 15 ? base_z + 15 : max_z;
    const int y0 = min_y < base_y ? base_y : min_y;
    const int y1 = max_y > base_y + 15 ? base_y + 15 : max_y;
    for (int gy = y0; gy <= y1; ++gy) {
        const int ly = gy - base_y;
        for (int gz = z0; gz <= z1; ++gz) {
            const int lz = gz - base_z;
            for (int gx = x0; gx <= x1; ++gx) {
                const int lx = gx - base_x;
                const size_t i =
                    (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                if (trunk_pass) {
                    if (tree_trunk_cell(tree, gx, gy, gz))
                        blocks[i] = tree_wood_block(tree->kind);
                } else if (tree_leaf_cell(tree, gx, gy, gz) &&
                           blocks[i] == BLOCK_AIR) {
                    blocks[i] = tree_leaf_block(tree->kind);
                }
            }
        }
    }
}

int worldgen_generate_section(uint32_t seed, uint32_t version, int chunk_x,
                              int section_y, int chunk_z, uint8_t *blocks,
                              uint8_t *meta) {
    if (!WORLDGEN_WG(version)) return WORLDGEN_UNSUPPORTED_VERSION;
    if (!blocks || !meta || chunk_x < 0 || chunk_x >= WORLD_CHUNKS_X ||
        chunk_z < 0 || chunk_z >= WORLD_CHUNKS_Z || section_y < 0 ||
        section_y >= WORLD_SECTIONS_PER_COLUMN)
        return WORLDGEN_INVALID_COORD;
    const uint32_t cave_salt = seed ^ 0x6f4f2311u;
    const uint32_t ore_salt = seed ^ 0x1b873593u;
    const int base_x = chunk_x * 16;
    const int base_y = section_y * 16;
    const int base_z = chunk_z * 16;
    memset(meta, 0, (size_t)WORLD_SECTION_BLOCKS);
    /* Heights, biomes and surface blocks depend only on (gx, gz): compute the
       16x16 fields once per section instead of once per cell. */
    int heights[16][16];
    uint8_t biomes[16][16];
    uint8_t surfaces[16][16];
    for (int lz = 0; lz < 16; ++lz) {
        for (int lx = 0; lx < 16; ++lx) {
            const int gx = base_x + lx, gz = base_z + lz;
            const int h = worldgen_surface_height(seed, version, gx, gz);
            const uint8_t biome = worldgen_biome_at(seed, version, gx, gz);
            heights[lz][lx] = h;
            biomes[lz][lx] = biome;
            surfaces[lz][lx] = h < 0 ? BLOCK_GRASS
                                     : column_surface_block(gx, gz, h, biome,
                                                            seed, version);
        }
    }
    for (int ly = 0; ly < 16; ++ly) {
        const int gy = base_y + ly;
        for (int lz = 0; lz < 16; ++lz) {
            for (int lx = 0; lx < 16; ++lx) {
                const size_t i =
                    (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                if (gy > HEIGHT_MAX + 1) {
                    blocks[i] = BLOCK_AIR;
                    continue;
                }
                terrain_cell(base_x + lx, gy, base_z + lz, heights[lz][lx],
                             biomes[lz][lx], surfaces[lz][lx],
                             column_frozen(heights[lz][lx], biomes[lz][lx]),
                             cave_salt, ore_salt, &blocks[i]);
            }
        }
    }
    /* Dungeons: candidates from the 3x3 chunk neighbourhood, each stamped
       over its box clamped to this section. Valid boxes never overlap, so
       `cur` is always pure terrain, exactly like the oracle's. */
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int w = 0; w < DUNGEON_TRIES; ++w) {
                DungeonBox box;
                if (!dungeon_candidate(seed, chunk_x + dx, chunk_z + dz, w,
                                       &box))
                    continue;
                const int x0 = box.cx - box.ex - 1 < base_x
                                   ? base_x : box.cx - box.ex - 1;
                const int x1 = box.cx + box.ex + 1 > base_x + 15
                                   ? base_x + 15 : box.cx + box.ex + 1;
                const int z0 = box.cz - box.ez - 1 < base_z
                                   ? base_z : box.cz - box.ez - 1;
                const int z1 = box.cz + box.ez + 1 > base_z + 15
                                   ? base_z + 15 : box.cz + box.ez + 1;
                const int y0 = box.cy - 1 < base_y ? base_y : box.cy - 1;
                const int y1 = box.cy + 3 > base_y + 15 ? base_y + 15
                                                        : box.cy + 3;
                if (x0 > x1 || z0 > z1 || y0 > y1) continue;
                if (!dungeon_for_chunk(seed, version, chunk_x + dx,
                                       chunk_z + dz, w, &box))
                    continue;
                for (int gy = y0; gy <= y1; ++gy) {
                    for (int gz = z0; gz <= z1; ++gz) {
                        for (int gx = x0; gx <= x1; ++gx) {
                            const size_t i = (size_t)(gy - base_y) * 256 +
                                             (size_t)(gz - base_z) * 16 +
                                             (size_t)(gx - base_x);
                            uint8_t dug = BLOCK_AIR;
                            if (dungeon_box_cell(&box, gx, gy, gz, blocks[i],
                                                 &dug))
                                blocks[i] = dug;
                        }
                    }
                }
            }
        }
    }
    /* Lakes: same candidates, same core, clamped to the section. Cells see
       dungeon-modified blocks exactly like the oracle does. */
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            LakeDisc lake;
            if (!lake_for_chunk(seed, version, chunk_x + dx, chunk_z + dz,
                                &lake))
                continue;
            const int x0 = lake.ox - lake.rx - 1 < base_x
                               ? base_x
                               : lake.ox - lake.rx - 1;
            const int x1 = lake.ox + lake.rx + 1 > base_x + 15 ? base_x + 15
                                                              : lake.ox + lake.rx + 1;
            const int z0 = lake.oz - lake.rz - 1 < base_z
                               ? base_z
                               : lake.oz - lake.rz - 1;
            const int z1 = lake.oz + lake.rz + 1 > base_z + 15 ? base_z + 15
                                                              : lake.oz + lake.rz + 1;
            const int y0 = lake.cy - lake.ry - 1 < base_y
                               ? base_y
                               : lake.cy - lake.ry - 1;
            const int y1 = lake.cy + lake.ry + 1 > base_y + 15 ? base_y + 15
                                                              : lake.cy + lake.ry + 1;
            for (int gy = y0; gy <= y1; ++gy) {
                for (int gz = z0; gz <= z1; ++gz) {
                    for (int gx = x0; gx <= x1; ++gx) {
                        const int h = heights[gz - base_z][gx - base_x];
                        if (gy > h) continue;
                        const size_t i = (size_t)(gy - base_y) * 256 +
                                         (size_t)(gz - base_z) * 16 +
                                         (size_t)(gx - base_x);
                        uint8_t fill = BLOCK_AIR;
                        if (lake_disc_cell(seed, version, &lake, gx, gy, gz,
                                           h, surfaces[gz - base_z][gx - base_x],
                                           biomes[gz - base_z][gx - base_x],
                                           blocks[i], &fill))
                            blocks[i] = fill;
                    }
                }
            }
        }
    }
    /* Stamp waterfalls: every column of the section plus a one-cell border
       is a candidate lip (a lip just outside can still pour into the
       section), mirroring the oracle's neighbour check above. Each lip is
       evaluated once; falls landing outside this section are skipped. */
    for (int olz = -1; olz <= 16; ++olz) {
        for (int olx = -1; olx <= 16; ++olx) {
            FallLine fall;
            int gy0, gy1, gy;
            size_t i;
            if (!fall_for_column(seed, version, base_x + olx, base_z + olz,
                                 &fall))
                continue;
            if (fall.x < base_x || fall.x > base_x + 15 ||
                fall.z < base_z || fall.z > base_z + 15)
                continue;
            gy0 = fall.bottom < base_y ? base_y : fall.bottom;
            gy1 = fall.top > base_y + 15 ? base_y + 15 : fall.top;
            for (gy = gy0; gy <= gy1; ++gy) {
                uint8_t wf = BLOCK_AIR;
                i = (size_t)(gy - base_y) * 256 +
                    (size_t)(fall.z - base_z) * 16 +
                    (size_t)(fall.x - base_x);
                if (fall_cell(&fall, fall.x, gy, fall.z, blocks[i], &wf))
                    blocks[i] = wf;
            }
        }
    }
    /* Stamp trees from the 3x3 chunk neighbourhood: canopies first, then
       trunks, so overlapping crowns agree with the single-cell oracle. */
    TreeAnchor trees[36];
    int tree_count = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ncx = chunk_x + dx, ncz = chunk_z + dz;
            if (ncx < 0 || ncx >= WORLD_CHUNKS_X || ncz < 0 ||
                ncz >= WORLD_CHUNKS_Z)
                continue;
            tree_count += trees_for_chunk(seed, version, ncx, ncz,
                                          &trees[tree_count],
                                          36 - tree_count, NULL);
        }
    }
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < tree_count; ++i)
            stamp_tree(&trees[i], base_x, base_y, base_z, blocks, pass);
    /* Structures are fetched before ground cover so one footprint mask
       serves both: plants stay out of houses (like the oracle), and the
       stamp below reuses the same feature list. */
    WorldFeature features[WORLDGEN_FEATURE_LIMIT];
    const size_t feature_count = worldgen_features_for_chunk(
        seed, version, chunk_x, chunk_z, features);
    uint8_t footprint[16][16];
    memset(footprint, 0, sizeof footprint);
    for (size_t fi = 0; fi < feature_count; ++fi) {
        const int span = worldgen_feature_span(features[fi].type);
        const int x0 = features[fi].anchor_x < base_x
                           ? base_x
                           : features[fi].anchor_x;
        const int x1 = features[fi].anchor_x + span > base_x + 16
                           ? base_x + 16
                           : features[fi].anchor_x + span;
        const int z0 = features[fi].anchor_z < base_z
                           ? base_z
                           : features[fi].anchor_z;
        const int z1 = features[fi].anchor_z + span > base_z + 16
                           ? base_z + 16
                           : features[fi].anchor_z + span;
        for (int gz = z0; gz < z1; ++gz)
            for (int gx = x0; gx < x1; ++gx)
                footprint[gz - base_z][gx - base_x] = 1;
    }
    /* Ground cover: one plant per column at most, into open air only and
       never inside a structure footprint. */
    for (int lz = 0; lz < 16; ++lz) {
        for (int lx = 0; lx < 16; ++lx) {
            PlantAnchor plant;
            if (footprint[lz][lx]) continue;
            if (!plant_for_column(seed, version, base_x + lx, base_z + lz,
                                  heights[lz][lx], surfaces[lz][lx],
                                  biomes[lz][lx], &plant))
                continue;
            for (int step = 0; step < (int)plant.count; ++step) {
                const int gy = heights[lz][lx] + 1 + step;
                const int ly = gy - base_y;
                if (ly < 0 || ly > 15) continue;
                const size_t i =
                    (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                if (blocks[i] == BLOCK_AIR) blocks[i] = plant.block;
            }
        }
    }
    /* Structures are stamped last. Ascending-id order with a claim map makes
       the lowest-id feature win each cell, matching feature_cell(). The
       feature list was fetched above for the footprint mask. */
    if (feature_count > 0) {
        uint8_t claimed[WORLD_SECTION_BLOCKS];
        memset(claimed, 0, sizeof claimed);
        for (size_t fi = 0; fi < feature_count; ++fi) {
            for (int ly = 0; ly < 16; ++ly) {
                const int gy = base_y + ly;
                for (int lz = 0; lz < 16; ++lz) {
                    for (int lx = 0; lx < 16; ++lx) {
                        const size_t i =
                            (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                        if (claimed[i]) continue;
                        uint8_t value = BLOCK_AIR;
                        if (!feature_template_cell(&features[fi], seed, version,
                                                   base_x + lx, gy,
                                                   base_z + lz, &value))
                            continue;
                        blocks[i] = value;
                        claimed[i] = 1;
                    }
                }
            }
        }
    }
    return WORLDGEN_OK;
}

/* Nether section generation: one cavernous mass, fortress ruins, no ores,
   no carving pass. A noise heightfield sets the netherrack top (52..96);
   basins at 32 and under drown in stationary lava with soul-sand shores;
   a netherrack roof band closes the world at 122..126 under the y=127
   bedrock shell; glowstone blobs hang at 100..118. Caverns stay tens of
   blocks tall so a 4-wide ghast fits anywhere above the field. */
int worldgen_nether_section(uint32_t seed, int chunk_x, int section_y,
                            int chunk_z, uint8_t *blocks, uint8_t *meta) {
    if (!blocks || !meta || chunk_x < 0 || chunk_x >= WORLD_CHUNKS_X ||
        chunk_z < 0 || chunk_z >= WORLD_DEPTH / WORLD_CHUNK_SIZE ||
        section_y < 0 || section_y >= WORLD_SECTIONS_PER_COLUMN)
        return WORLDGEN_INVALID_COORD;
    const uint32_t field_salt = seed ^ 0x4e457468u;
    const uint32_t glow_salt = seed ^ 0x6c6f7721u;
    const int base_x = chunk_x * 16;
    const int base_y = section_y * 16;
    const int base_z = chunk_z * 16;
    memset(meta, 0, (size_t)WORLD_SECTION_BLOCKS);
    int heights[16][16];
    for (int lz = 0; lz < 16; ++lz) {
        for (int lx = 0; lx < 16; ++lx) {
            const float n = fbm2((float)(base_x + lx) * 0.013f,
                                 (float)(base_z + lz) * 0.013f, field_salt);
            heights[lz][lx] = 52 + (int)(n * 44.0f);
        }
    }
    for (int ly = 0; ly < 16; ++ly) {
        const int gy = base_y + ly;
        for (int lz = 0; lz < 16; ++lz) {
            for (int lx = 0; lx < 16; ++lx) {
                const size_t i =
                    (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                const int h = heights[lz][lx];
                uint8_t cell = BLOCK_AIR;
                if (gy == 0 || gy == WORLD_HEIGHT - 1) {
                    cell = BLOCK_BEDROCK;
                } else if (gy >= 122) {
                    cell = BLOCK_NETHERRACK;
                } else if (gy > h) {
                    if (gy >= 100 && gy <= 118 &&
                        noise3((float)(base_x + lx), (float)gy,
                               (float)(base_z + lz), glow_salt) > 0.80f)
                        cell = BLOCK_GLOWSTONE;
                    else
                        cell = BLOCK_AIR;
                } else if (gy <= 30 && h <= 32) {
                    cell = BLOCK_STATIONARY_LAVA;
                } else if (gy >= h - 2 && h <= 35) {
                    cell = BLOCK_SOUL_SAND;
                } else {
                    cell = BLOCK_NETHERRACK;
                }
                blocks[i] = cell;
            }
        }
    }
    /* Fortress ruins (v110): one chunk in eight carries a bridge-and-court
       ruin at y 66..70 — a 3-wide deck spanning x, side walls, glowstone
       lamps, support pillars down through the air, and a walled 7x7 court
       with glowstone corners. Air-only overwrite: terrain, lava and
       glowstone blobs win every tie, so a ruin never floods a lake and a
       lake never needs the ruin to exist. Section-gated like everything
       else: each 16-slice writes only its own rows. */
    {
        const uint32_t fort_salt = seed ^ 0xf072355u;
        if (hash3(chunk_x, 0, chunk_z, fort_salt) % 8u == 0u) {
            for (int ly = 0; ly < 16; ++ly) {
                const int gy = base_y + ly;
                if (gy < 56 || gy > 70) continue;
                for (int lz = 0; lz < 16; ++lz) {
                    for (int lx = 0; lx < 16; ++lx) {
                        const size_t i =
                            (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                        if (blocks[i] != BLOCK_AIR) continue;
                        uint8_t ruin = BLOCK_AIR;
                        /* Gates are two tall (feet 69, head 70): where the
                           bridge crosses the court ring, and north/south
                           doors on the z ring. */
                        const int gate_ew =
                            (gy == 69 || gy == 70) && lz >= 7 && lz <= 9;
                        const int gate_ns =
                            (gy == 69 || gy == 70) && lx >= 7 && lx <= 8;
                        /* Deck y=68, z 7..9, full x span. */
                        if (gy == 68 && lz >= 7 && lz <= 9)
                            ruin = BLOCK_NETHER_BRICK;
                        /* Side walls y=69, z 6/10. */
                        else if (gy == 69 && (lz == 6 || lz == 10))
                            ruin = BLOCK_NETHER_BRICK;
                        /* Lamps y=70 above the walls at x 3/12. */
                        else if (gy == 70 && (lz == 6 || lz == 10) &&
                                 (lx == 3 || lx == 12))
                            ruin = BLOCK_GLOWSTONE;
                        /* Support pillars x 2/7/12, z 8, y 56..67. */
                        else if (gy <= 67 && lz == 8 &&
                                 (lx == 2 || lx == 7 || lx == 12))
                            ruin = BLOCK_NETHER_BRICK;
                        /* Court: 7x7 deck x 4..10, z 4..11 at y=68... */
                        else if (gy == 68 && lx >= 4 && lx <= 10 && lz >= 4 &&
                                 lz <= 11)
                            ruin = BLOCK_NETHER_BRICK;
                        /* ...glowstone corners y=70... */
                        else if (gy == 70 &&
                                 (lx == 4 || lx == 10) &&
                                 (lz == 4 || lz == 11))
                            ruin = BLOCK_GLOWSTONE;
                        /* ...with walls y 69..70 on its ring, gated. */
                        else if ((gy == 69 || gy == 70) &&
                                 (lx == 4 || lx == 10) && lz >= 4 &&
                                 lz <= 11 && !gate_ew)
                            ruin = BLOCK_NETHER_BRICK;
                        else if ((gy == 69 || gy == 70) &&
                                 (lz == 4 || lz == 11) && lx >= 4 &&
                                 lx <= 10 && !gate_ns)
                            ruin = BLOCK_NETHER_BRICK;
                        if (ruin != BLOCK_AIR) blocks[i] = ruin;
                    }
                }
            }
        }
    }
    return WORLDGEN_OK;
}

int worldgen_generate_section_callback(void *context, uint32_t seed,
                                       uint32_t version, int chunk_x,
                                       int section_y, int chunk_z,
                                       uint8_t *blocks, uint8_t *meta) {
    (void)context;
    return worldgen_generate_section(seed, version, chunk_x, section_y,
                                     chunk_z, blocks, meta);
}

/* Nether streaming adapter: only the nether lineage comes through here, so
   a wrong version is a caller bug, not a fallback. */
int worldgen_nether_callback(void *context, uint32_t seed, uint32_t version,
                             int chunk_x, int section_y, int chunk_z,
                             uint8_t *blocks, uint8_t *meta) {
    (void)context;
    if (version != MINENANO_NETHER_VERSION)
        return WORLDGEN_UNSUPPORTED_VERSION;
    return worldgen_nether_section(seed, chunk_x, section_y, chunk_z, blocks,
                                   meta);
}
