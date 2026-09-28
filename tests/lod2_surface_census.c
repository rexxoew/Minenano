/* Surface/Horizon LOD2 census — investigation only, NOT registered in the
 * suite. No src/ file is modified, nothing is optimised, nothing is
 * implemented beyond the measurement itself.
 *
 * QUESTION
 *   Would a per-column "surface_y + material + flags" representation (a
 *   heightfield / horizon LOD2) reproduce what the voxel renderer actually
 *   sees, and would it remove real work from the frozen LOD1 walk?
 *
 * SOURCES OF TRUTH (all existing, none duplicated)
 *   - worldgen_block_at()        complete voxel oracle (terrain, caves, trees,
 *                                ground cover, structures); pure function of
 *                                (seed, version, x, y, z) -> order independent.
 *   - worldgen_surface_height()  the terrain surface a heightfield would store.
 *   - worldgen_biome_at()        terrain-type classification.
 *   - lod1_derive_cell()         the FROZEN distant representation (2x2x2
 *                                aggregated cell), used to model the LOD1 walk.
 *
 *   No renderer, world cache, streaming or persistence is linked. The ray
 *   marches re-derive the DDA geometry of cast_impl / cast_lod1_impl (1-block
 *   cells; 2-block cells with the same 384-step budget and MAX_FOG cap) but
 *   read the pure oracle instead of a resident cache, which is what makes the
 *   census independent of load order and of the detailed window's contents.
 *
 * OUTPUTS (build/lod2_census/)
 *   raw.csv            one row per test ray
 *   by_slope.csv       aggregated by |dy| band
 *   by_category.csv    aggregated by mismatch category
 *   depth_hist.csv     useful-depth histogram
 *   macrocell.csv      per-macro-cell column-geometry census (two samples)
 *   summary.txt        the printed summary
 *
 * Usage: lod2_surface_census [outdir] [--seeds N]
 */

#include "game.h"
#include "lod.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Census self-cost instrumentation (the census is allowed to be slow; this
   only reports where its own time goes). */
static long long g_oracle_calls;
static long long g_lod1_calls;
static double g_t_march, g_t_hf, g_t_lod1, g_t_macro_rand, g_t_macro_ray;
static double g_t_biome_scan;
static double now_s(void) { return (double)clock() / (double)CLOCKS_PER_SEC; }

#define VERSION MINENANO_WORLDGEN_VERSION
#define WIDTH WORLD_WIDTH
#define HEIGHT WORLD_HEIGHT
#define DEPTH WORLD_DEPTH

#define MACRO 4                 /* LOD2 horizontal macro-cell, in blocks */
#define LOD1C 2                 /* LOD1 cell, in blocks */
#define FOG_BLOCKS 96.0f        /* FAR preset fog / LOD distance */
#define LOD0_CAP 96             /* detailed march cap, in blocks travelled */
#define LOD1_MAX_STEPS 384      /* from lod.h */
#define MAX_SEEDS 128
#define YAW_COUNT 6
#define ORIGIN_MAX 8
#define MACRO_RAND_TOTAL 1500
#define MACRO_RAY_PER_SEED 15

/* ------------------------------------------------------------------------- */
/* Deterministic hash (splitmix64). No RNG, no time, no global state.        */
/* ------------------------------------------------------------------------- */
static uint64_t mix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

/* Instrumented oracle wrappers: identical semantics, plus self-cost counters. */
static int ora(uint32_t seed, int x, int y, int z, uint8_t *b) {
    ++g_oracle_calls;
    return worldgen_block_at(seed, VERSION, x, y, z, b);
}
static uint8_t lod1c(uint32_t seed, int x, int y, int z) {
    ++g_lod1_calls;
    return lod1_derive_cell(seed, VERSION, x, y, z);
}

/* ------------------------------------------------------------------------- */
/* Block classification. Object-vs-terrain is decided by position (above the  */
/* terrain surface) plus id, so the sandstone-as-desert-surface /              */
/* sandstone-in-pyramid ambiguity never enters the counts.                    */
/* ------------------------------------------------------------------------- */
static int is_water(uint8_t id) {
    return id == BLOCK_WATER || id == BLOCK_FLOWING_WATER ||
           id == BLOCK_STATIONARY_LAVA || id == BLOCK_FLOWING_LAVA;
}
static int is_tree(uint8_t id) {
    switch (id) {
        case BLOCK_WOOD:
        case BLOCK_LEAVES:
        case BLOCK_BIRCH_WOOD:
        case BLOCK_BIRCH_LEAVES:
        case BLOCK_SPRUCE_WOOD:
        case BLOCK_SPRUCE_LEAVES:
            return 1;
        default:
            return 0;
    }
}
static int is_plant(uint8_t id) {
    switch (id) {
        case BLOCK_TALL_GRASS:
        case BLOCK_DEAD_BUSH:
        case BLOCK_DANDELION:
        case BLOCK_ROSE:
        case BLOCK_BROWN_MUSHROOM:
        case BLOCK_RED_MUSHROOM:
        case BLOCK_SUGAR_CANE:
        case BLOCK_CACTUS:
        case BLOCK_SAPLING:
        case BLOCK_SNOW_LAYER:
        case BLOCK_CROPS:
            return 1;
        default:
            return 0;
    }
}

enum {
    CAT_AIR = 0,
    CAT_TERRAIN,
    CAT_WATER,
    CAT_TREE,
    CAT_PLANT,
    CAT_STRUCT,
    CAT_OTHER,
    CAT_COUNT
};
static const char *const cat_name[CAT_COUNT] = {"air",  "terrain", "water",
                                                "tree", "plant",   "struct",
                                                "other"};

static int above_category(uint8_t id) {
    if (id == BLOCK_AIR) return CAT_AIR;
    if (is_water(id)) return CAT_WATER;
    if (is_tree(id)) return CAT_TREE;
    if (is_plant(id)) return CAT_PLANT;
    return CAT_STRUCT;
}

/* ------------------------------------------------------------------------- */
/* Column profile: one full vertical scan of a (x,z) column (128 oracle       */
/* calls). Only ever run for sampled macro-cells, never per ray.              */
/* ------------------------------------------------------------------------- */
typedef struct {
    int16_t top_y;          /* highest non-air (water included), -1 if empty */
    uint8_t top_id;
    int16_t terr_y;
    uint8_t terr_id;
    int16_t water_top, water_bot;
    int16_t solid_top;      /* highest non-air, non-water */
    uint8_t runs;           /* solid runs, top-down */
    int16_t run2_top;       /* top of the 2nd solid run, -1 */
    int16_t run1_bottom;    /* bottom of the topmost solid run, -1 */
    int16_t gap_lo, gap_hi; /* air gap between run 1 and run 2 */
    uint8_t below_surface_air; /* any air strictly below solid_top */
    /* A second solid body whose ceiling is within 4 blocks of the top: a
       thin crust / overhang a grazing ray can actually see under. */
    uint8_t shallow_second;
    uint8_t above_any;
    int16_t above_y;
    int above_cat;
    uint8_t isolated_above;
    uint8_t biome;
} Col;

static void col_scan(uint32_t seed, int x, int z, Col *c) {
    memset(c, 0, sizeof(*c));
    c->top_y = -1;
    c->water_top = -1;
    c->water_bot = -1;
    c->solid_top = -1;
    c->run2_top = -1;
    c->gap_lo = -1;
    c->gap_hi = -1;
    c->above_y = -1;
    c->terr_y = (int16_t)worldgen_surface_height(seed, VERSION, x, z);
    c->biome = worldgen_biome_at(seed, VERSION, x, z);

    int runs = 0, in_run = 0;
    int run_bottom = -1, run1_bottom = -1;
    for (int y = HEIGHT - 1; y >= 0; --y) {
        uint8_t b = BLOCK_AIR;
        if (ora(seed, x, y, z, &b) != WORLDGEN_OK)
            b = BLOCK_AIR;
        const int solid = (b != BLOCK_AIR) && !is_water(b);
        if (b != BLOCK_AIR && c->top_y < 0) {
            c->top_y = (int16_t)y;
            c->top_id = b;
        }
        if (is_water(b)) {
            if (c->water_top < 0) c->water_top = (int16_t)y;
            c->water_bot = (int16_t)y;
        }
        if (solid) {
            if (c->solid_top < 0) c->solid_top = (int16_t)y;
            if (!in_run) {
                in_run = 1;
                ++runs;
                if (runs == 2) c->run2_top = (int16_t)y;
            }
            run_bottom = y;
        } else if (in_run) {
            in_run = 0;
            if (runs == 1) run1_bottom = run_bottom;
        }
        if (c->solid_top >= 0 && b == BLOCK_AIR) c->below_surface_air = 1;
    }
    if (in_run && runs == 1) run1_bottom = run_bottom;
    c->run1_bottom = (int16_t)run1_bottom;
    c->runs = (uint8_t)(runs > 255 ? 255 : runs);
    if (runs >= 2 && run1_bottom >= 0 && c->run2_top >= 0) {
        c->gap_lo = c->run2_top;
        c->gap_hi = (int16_t)run1_bottom;
        if (c->solid_top - run1_bottom <= 3) c->shallow_second = 1;
    }

    /* The highest non-air block is already known from the single top-down
       scan (top_y), so the above-terrain question costs two extra probes
       instead of a second full sweep. */
    if (c->terr_y >= 0 && c->top_y > c->terr_y) {
        c->above_any = 1;
        c->above_y = c->top_y;
        c->above_cat = above_category(c->top_id);
        uint8_t up = BLOCK_AIR, dn = BLOCK_AIR;
        if (c->top_y + 1 < HEIGHT) ora(seed, x, c->top_y + 1, z, &up);
        if (c->top_y - 1 >= 0) ora(seed, x, c->top_y - 1, z, &dn);
        if (up == BLOCK_AIR && dn == BLOCK_AIR) c->isolated_above = 1;
    }
    if (c->terr_y >= 0 && c->terr_y < HEIGHT)
        ora(seed, x, c->terr_y, z, &c->terr_id);
}

static int col_single_surface_ok(const Col *c) {
    return c->runs <= 1 && !c->above_any && c->water_top < 0;
}

/* ------------------------------------------------------------------------- */
/* Ray march over the oracle (1-block cells). Mirrors cast_impl's DDA shape.  */
/* ------------------------------------------------------------------------- */
typedef struct {
    int hit;
    int water;
    int x, y, z;
    uint8_t id;
    float dist;
    long cells;
    long ax, ay, az;
    long macro_cells;
    int left_window;
    int hx, hy, hz;      /* handoff cell when the walk left the window */
    float handoff_t;
} March;

static int in_window(int x, int z, int cx0, int cz0) {
    const int wx0 = (cx0 - 2) * 16, wx1 = (cx0 + 3) * 16;
    const int wz0 = (cz0 - 2) * 16, wz1 = (cz0 + 3) * 16;
    return x >= wx0 && x < wx1 && z >= wz0 && z < wz1;
}

static void march(uint32_t seed, float ox, float oy, float oz, float rx,
                  float ry, float rz, March *m, uint64_t *macro_keys,
                  int *macro_count, int macro_cap) {
    memset(m, 0, sizeof(*m));
    const int cx0 = minenano_floorf(ox) >> 4, cz0 = minenano_floorf(oz) >> 4;
    int x = minenano_floorf(ox), y = minenano_floorf(oy),
        z = minenano_floorf(oz);
    if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT || z < 0 || z >= DEPTH)
        return;
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx = rx < 0.0f ? (ox - (float)x) * ddx : ((float)x + 1.0f - ox) * ddx;
    float ty = ry < 0.0f ? (oy - (float)y) * ddy : ((float)y + 1.0f - oy) * ddy;
    float tz = rz < 0.0f ? (oz - (float)z) * ddz : ((float)z + 1.0f - oz) * ddz;
    float travelled = 0.0f;
    int prev_mx = -100000, prev_mz = -100000;
    for (int step = 0; step < 4096; ++step) {
        if (!in_window(x, z, cx0, cz0)) {
            m->left_window = 1;
            m->hx = x;
            m->hy = y;
            m->hz = z;
            m->handoff_t = travelled;
            return;
        }
        uint8_t b = BLOCK_AIR;
        if (ora(seed, x, y, z, &b) != WORLDGEN_OK)
            b = BLOCK_AIR;
        ++m->cells;
        const int mx = x >> 2, mz = z >> 2;
        if (mx != prev_mx || mz != prev_mz) {
            ++m->macro_cells;
            if (macro_keys && *macro_count < macro_cap) {
                macro_keys[*macro_count] =
                    ((uint64_t)(uint32_t)mx << 32) | (uint32_t)mz;
                ++*macro_count;
            }
            prev_mx = mx;
            prev_mz = mz;
        }
        if (b != BLOCK_AIR) {
            m->hit = 1;
            m->water = is_water(b);
            m->x = x;
            m->y = y;
            m->z = z;
            m->id = b;
            m->dist = travelled;
            return;
        }
        if (tx < ty && tx < tz) {
            travelled = tx;
            x += sx;
            tx += ddx;
            ++m->ax;
        } else if (ty < tz) {
            travelled = ty;
            y += sy;
            ty += ddy;
            ++m->ay;
        } else {
            travelled = tz;
            z += sz;
            tz += ddz;
            ++m->az;
        }
        if (travelled > LOD0_CAP) return;
        if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT || z < 0 || z >= DEPTH)
            return;
    }
}

/* First opaque solid behind the first non-air cell (the re-cast the renderer
 * performs on translucent water). Only run for water hits. */
static int opaque_behind(uint32_t seed, float ox, float oy, float oz, float rx,
                         float ry, float rz, int *hx, int *hy, int *hz,
                         uint8_t *id, float *dist) {
    int x = minenano_floorf(ox), y = minenano_floorf(oy),
        z = minenano_floorf(oz);
    if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT || z < 0 || z >= DEPTH)
        return 0;
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx = rx < 0.0f ? (ox - (float)x) * ddx : ((float)x + 1.0f - ox) * ddx;
    float ty = ry < 0.0f ? (oy - (float)y) * ddy : ((float)y + 1.0f - oy) * ddy;
    float tz = rz < 0.0f ? (oz - (float)z) * ddz : ((float)z + 1.0f - oz) * ddz;
    float travelled = 0.0f;
    for (int step = 0; step < 4096; ++step) {
        uint8_t b = BLOCK_AIR;
        if (ora(seed, x, y, z, &b) != WORLDGEN_OK)
            b = BLOCK_AIR;
        if (b != BLOCK_AIR && !is_water(b)) {
            *hx = x;
            *hy = y;
            *hz = z;
            *id = b;
            *dist = travelled;
            return 1;
        }
        if (tx < ty && tx < tz) {
            travelled = tx;
            x += sx;
            tx += ddx;
        } else if (ty < tz) {
            travelled = ty;
            y += sy;
            ty += ddy;
        } else {
            travelled = tz;
            z += sz;
            tz += ddz;
        }
        if (travelled > LOD0_CAP) return 0;
        if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT || z < 0 || z >= DEPTH)
            return 0;
    }
    return 0;
}

/* Topmost non-air block of a column, bounded to `limit` blocks above `from`.
   Scans DOWN from the bound, so the first non-air is the top and the common
   case costs one or two probes. This is what a silhouette heightfield would
   store, as opposed to the terrain surface a heightfield of surface_y stores. */
static int column_top_from(uint32_t seed, int x, int z, int from, int limit) {
    int y = from + limit;
    if (y > HEIGHT - 1) y = HEIGHT - 1;
    for (; y >= from; --y) {
        uint8_t b = BLOCK_AIR;
        if (ora(seed, x, y, z, &b) != WORLDGEN_OK) b = BLOCK_AIR;
        if (b != BLOCK_AIR) return y;
    }
    return -1;
}

/* ------------------------------------------------------------------------- */
/* Heightfield raycast: the terrain surface as a per-column step function.    */
/* No oracle calls — worldgen_surface_height only.                           */
/* ------------------------------------------------------------------------- */
typedef struct {
    int hit;
    int x, z, y;
    long cells;
} HfHit;

static void hf_cast(uint32_t seed, float ox, float oy, float oz, float rx,
                    float ry, float rz, HfHit *out) {
    memset(out, 0, sizeof(*out));
    int x = minenano_floorf(ox), z = minenano_floorf(oz);
    if (x < 0 || x >= WIDTH || z < 0 || z >= DEPTH) return;
    if (rx == 0.0f && rz == 0.0f) {
        const int h = worldgen_surface_height(seed, VERSION, x, z);
        ++out->cells;
        if (h >= 0 && oy < (float)(h + 1)) {
            out->hit = 1;
            out->x = x;
            out->z = z;
            out->y = h;
        }
        return;
    }
    const int sx = rx < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx = rx < 0.0f ? (ox - (float)x) * ddx : ((float)x + 1.0f - ox) * ddx;
    float tz = rz < 0.0f ? (oz - (float)z) * ddz : ((float)z + 1.0f - oz) * ddz;
    float t_prev = 0.0f;
    for (int step = 0; step < 4096; ++step) {
        const int h = worldgen_surface_height(seed, VERSION, x, z);
        ++out->cells;
        if (h >= 0) {
            const float t_next = tx < tz ? tx : tz;
            const float y0 = oy + ry * t_prev;
            const float y1 = oy + ry * t_next;
            const float ymin = y0 < y1 ? y0 : y1;
            /* The surface block at height h occupies [h, h+1), so a ray that
               descends into the block is a hit as soon as its y drops below
               h+1 — not h. Testing `<= h` puts the surface one block too low
               and reports a different landing cell for every ray that enters
               the top block from the side. */
            if (ymin < (float)(h + 1)) {
                out->hit = 1;
                out->x = x;
                out->z = z;
                out->y = h;
                return;
            }
            t_prev = t_next;
        }
        if (tx < tz) {
            x += sx;
            tx += ddx;
        } else {
            z += sz;
            tz += ddz;
        }
        if (t_prev > LOD0_CAP) return;
        if (x < 0 || x >= WIDTH || z < 0 || z >= DEPTH) return;
    }
}

/* ------------------------------------------------------------------------- */
/* LOD1 walk (2-block cells) from the handoff point. Mirrors cast_lod1_impl:  */
/* camera-relative t values, 384-step budget, MAX_FOG cap. The occupancy skip */
/* is NOT modelled, so these are the unsimplified DDA steps — an upper bound  */
/* on LOD1 work, not a measurement of the shipped walk.                       */
/* ------------------------------------------------------------------------- */
typedef struct {
    long cells;
    long ax, ay, az;
    long macro_cells;   /* distinct 4x4 horizontal cells entered */
    int hit;
    uint8_t id;
    float dist;
} Lod1Walk;

static void lod1_walk(uint32_t seed, float ox, float oy, float oz, float rx,
                      float ry, float rz, int bx, int by, int bz,
                      float base_t, Lod1Walk *w) {
    memset(w, 0, sizeof(*w));
    const float oxc = ox * 0.5f, oyc = oy * 0.5f, ozc = oz * 0.5f;
    int cx = bx >> 1, cy = by >> 1, cz = bz >> 1;
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx = rx < 0.0f ? (oxc - (float)cx) * ddx
                         : ((float)cx + 1.0f - oxc) * ddx;
    float ty = ry < 0.0f ? (oyc - (float)cy) * ddy
                         : ((float)cy + 1.0f - oyc) * ddy;
    float tz = rz < 0.0f ? (ozc - (float)cz) * ddz
                         : ((float)cz + 1.0f - ozc) * ddz;
    float travelled = base_t;
    int prev_mx = -100000, prev_mz = -100000;
    const int max_cx = WIDTH / LOD1C, max_cy = HEIGHT / LOD1C,
              max_cz = DEPTH / LOD1C;
    for (int step = 0; step < LOD1_MAX_STEPS; ++step) {
        if (travelled * (float)LOD1C >= FOG_BLOCKS && ry <= 0.0f) return;
        ++w->cells;
        /* A Surface/Horizon LOD2 would do one surface lookup per 4x4
           horizontal cell instead of one 3D step per 2x2x2 cell. Counting
           the 4-block cells this ray enters is therefore the step count the
           surface model would pay — the number the 3D walk is compared to. */
        {
            const int mx = cx >> 1, mz = cz >> 1;
            if (mx != prev_mx || mz != prev_mz) {
                ++w->macro_cells;
                prev_mx = mx;
                prev_mz = mz;
            }
        }
        const uint8_t v = lod1c(seed, cx * LOD1C, cy * LOD1C, cz * LOD1C);
        if (v != BLOCK_AIR) {
            w->hit = 1;
            w->id = v;
            w->dist = travelled * (float)LOD1C;
            return;
        }
        if (tx < ty && tx < tz) {
            travelled = tx;
            cx += sx;
            tx += ddx;
            ++w->ax;
        } else if (ty < tz) {
            travelled = ty;
            cy += sy;
            ty += ddy;
            ++w->ay;
        } else {
            travelled = tz;
            cz += sz;
            tz += ddz;
            ++w->az;
        }
        if (cx < 0 || cx >= max_cx || cy < 0 || cy >= max_cy || cz < 0 ||
            cz >= max_cz)
            return;
    }
}

/* ------------------------------------------------------------------------- */
enum {
    BAND_VERTICAL = 0,
    BAND_STEEP,
    BAND_MEDIUM,
    BAND_LOW,
    BAND_NEAR,
    BAND_HORIZONTAL,
    BAND_COUNT
};
static const char *const band_name[BAND_COUNT] = {
    "vertical", "steep", "medium", "low", "near-horizontal", "horizontal"};
static int band_of(float ry) {
    const float a = fabsf(ry);
    if (a >= 0.90f) return BAND_VERTICAL;
    if (a >= 0.65f) return BAND_STEEP;
    if (a >= 0.35f) return BAND_MEDIUM;
    if (a >= 0.12f) return BAND_LOW;
    if (a >= 0.02f) return BAND_NEAR;
    return BAND_HORIZONTAL;
}

enum {
    MM_SAME = 0,
    MM_CELL_DIFF,
    MM_ABOVE_SURFACE,
    MM_BELOW_SURFACE,
    MM_WATER,
    MM_VOX_HIT_HF_MISS,
    MM_VOX_MISS_HF_HIT,
    MM_BOTH_MISS,
    MM_COUNT
};
static const char *const mm_name[MM_COUNT] = {
    "same", "cell_diff", "above_surface", "below_surface", "water",
    "vox_hit_hf_miss", "vox_miss_hf_hit", "both_miss"};

/* Climbing rays sample the sky, descending rays sample the ground; the two
   answer different questions, so they are never pooled. */
static const char *const dir_name[3] = {"up", "level", "down"};
static int dir_of(float ry) {
    if (ry > 0.02f) return 0;
    if (ry < -0.02f) return 2;
    return 1;
}

/* ------------------------------------------------------------------------- */
typedef struct {
    long long rays, hits, miss;
    long long same_cell;    /* heightfield lands in the hit's own (x,z) */
    long long sil_compat;   /* same cell AND hit y == column top (silhouette) */
    long long mm[MM_COUNT];
    long long water_hit, water_deep_n;
    double water_depth_sum;
    long long above_tree, above_plant, above_struct, above_water, isolated;
    long long rays_up, rays_down, rays_level;
    long long lod1_rays, lod1_hits;
    long long lod1_cells, lod1_ax, lod1_ay, lod1_az, lod1_macro;
    long long lod0_cells, lod0_ax, lod0_ay, lod0_az;
    long long macro_cells;
    long long hf_hit;
    long long depth_n;
    double depth_sum;
    long long depth_hist[8];
    long long dist_n;
    double dist_sum;
} Agg;

typedef struct {
    long long cells, cols;
    long long single_ok, single_terrain_ok, needs_second, shallow_second;
    long long below_surface_air, above_any;
    long long above_tree, above_plant, above_struct, above_water, isolated;
    long long water_macros, water_cols;
    long long height_spread_sum, height_spread_max;
    long long second_gap_n;
    double second_gap_sum;
    long long water_depth_n;
    double water_depth_sum;
    long long reached_by_ray;
    long long biome[BIOME_COUNT];
} MacroAgg;

static int depth_bucket(float d) {
    if (d < 1.0f) return 0;
    if (d < 2.0f) return 1;
    if (d < 4.0f) return 2;
    if (d < 8.0f) return 3;
    if (d < 16.0f) return 4;
    if (d < 32.0f) return 5;
    if (d < 64.0f) return 6;
    return 7;
}

static void macro_scan(uint32_t seed, int mx, int mz, MacroAgg *a,
                       int reached, MacroAgg *by_biome) {
    Col c;
    int hmin = 1 << 30, hmax = -(1 << 30);
    int single = 1, single_terr = 1, second = 0, shallow = 0, below = 0;
    int above = 0, water = 0, iso = 0;
    int water_cols = 0;
    for (int dz = 0; dz < MACRO; ++dz) {
        for (int dx = 0; dx < MACRO; ++dx) {
            const int x = mx * MACRO + dx, z = mz * MACRO + dz;
            if (x < 0 || x >= WIDTH || z < 0 || z >= DEPTH) continue;
            col_scan(seed, x, z, &c);
            ++a->cols;
            ++a->biome[c.biome < BIOME_COUNT ? c.biome : 0];
            if (by_biome) {
                MacroAgg *bb = &by_biome[c.biome < BIOME_COUNT ? c.biome : 0];
                ++bb->cols;
                if (col_single_surface_ok(&c)) ++bb->single_ok;
                if (c.runs <= 1 && c.water_top < 0 &&
                    (!c.above_any || c.above_cat == CAT_PLANT))
                    ++bb->single_terrain_ok;
                if (c.runs >= 2) ++bb->needs_second;
                if (c.shallow_second) ++bb->shallow_second;
                if (c.below_surface_air) ++bb->below_surface_air;
                if (c.above_any) ++bb->above_any;
                if (c.water_top >= 0) ++bb->water_cols;
            }
            if (c.solid_top >= 0) {
                if (c.solid_top < hmin) hmin = c.solid_top;
                if (c.solid_top > hmax) hmax = c.solid_top;
            }
            if (!col_single_surface_ok(&c)) single = 0;
            /* Ignore ground cover: does the terrain itself need one surface? */
            if (!(c.runs <= 1 && c.water_top < 0) ||
                (c.above_any && c.above_cat != CAT_PLANT))
                single_terr = 0;
            if (c.runs >= 2) {
                second = 1;
                ++a->second_gap_n;
                if (c.gap_lo >= 0 && c.gap_hi >= 0)
                    a->second_gap_sum += (double)(c.gap_hi - c.gap_lo + 1);
                if (c.shallow_second) shallow = 1;
            }
            if (c.below_surface_air) below = 1;
            if (c.above_any) {
                above = 1;
                switch (c.above_cat) {
                    case CAT_TREE: ++a->above_tree; break;
                    case CAT_PLANT: ++a->above_plant; break;
                    case CAT_STRUCT: ++a->above_struct; break;
                    case CAT_WATER: ++a->above_water; break;
                    default: break;
                }
                if (c.isolated_above) iso = 1;
            }
            if (c.water_top >= 0) {
                water = 1;
                ++water_cols;
                if (c.solid_top >= 0) {
                    a->water_depth_sum +=
                        (double)(c.water_top - c.solid_top);
                    ++a->water_depth_n;
                }
            }
        }
    }
    ++a->cells;
    if (single) ++a->single_ok;
    if (single_terr) ++a->single_terrain_ok;
    if (second) ++a->needs_second;
    if (shallow) ++a->shallow_second;
    if (below) ++a->below_surface_air;
    if (above) ++a->above_any;
    if (iso) ++a->isolated;
    if (water) ++a->water_macros;
    a->water_cols += water_cols;
    if (hmax >= hmin) {
        const int spread = hmax - hmin;
        a->height_spread_sum += spread;
        if (spread > a->height_spread_max) a->height_spread_max = spread;
    }
    if (reached) ++a->reached_by_ray;
}

/* ------------------------------------------------------------------------- */
/* Visited-macro-cell set (open addressing, deterministic).                  */
/* ------------------------------------------------------------------------- */
#define VMS_BITS 20
#define VMS_SIZE (1u << VMS_BITS)
static uint64_t *vms_keys;
static uint8_t *vms_used;
static uint64_t *vms_list;
static size_t vms_count, vms_cap;

static void vms_init(size_t cap) {
    vms_keys = calloc(VMS_SIZE, sizeof(uint64_t));
    vms_used = calloc(VMS_SIZE, 1);
    vms_list = malloc(cap * sizeof(uint64_t));
    vms_cap = cap;
    vms_count = 0;
}
static void vms_clear(void) {
    memset(vms_used, 0, VMS_SIZE);
    vms_count = 0;
}
static void vms_add(uint64_t key) {
    uint32_t h = (uint32_t)(mix64(key) & (VMS_SIZE - 1));
    for (;;) {
        if (!vms_used[h]) {
            vms_used[h] = 1;
            vms_keys[h] = key;
            if (vms_count < vms_cap) vms_list[vms_count++] = key;
            return;
        }
        if (vms_keys[h] == key) return;
        h = (h + 1) & (VMS_SIZE - 1);
    }
}
static int vms_has(uint64_t key) {
    uint32_t h = (uint32_t)(mix64(key) & (VMS_SIZE - 1));
    for (;;) {
        if (!vms_used[h]) return 0;
        if (vms_keys[h] == key) return 1;
        h = (h + 1) & (VMS_SIZE - 1);
    }
}
static int cmp_u64(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* ------------------------------------------------------------------------- */
typedef struct {
    int x, z;
    const char *kind;
} Origin;

static int find_biome_rep(uint32_t seed, int target, int *ox, int *oz) {
    for (int z = 24; z < DEPTH - 24; z += 13)
        for (int x = 24; x < WIDTH - 24; x += 13)
            if (worldgen_biome_at(seed, VERSION, x, z) == (uint8_t)target) {
                *ox = x;
                *oz = z;
                return 1;
            }
    return 0;
}

static int build_origins(uint32_t seed, Origin *out) {
    int n = 0;
    out[n].x = 432; out[n].z = 432; out[n].kind = "center"; ++n;
    for (int i = 0; i < 2; ++i) {
        const uint64_t h = mix64(((uint64_t)seed << 8) | (uint64_t)i);
        out[n].x = 16 + (int)(h % (uint64_t)(WIDTH - 32));
        out[n].z = 16 + (int)((h >> 32) % (uint64_t)(DEPTH - 32));
        out[n].kind = "scatter";
        ++n;
    }
    int bx = 0, bz = 0;
    static const int targets[3] = {BIOME_OCEAN, BIOME_MOUNTAINS, BIOME_DESERT};
    static const char *const names[3] = {"ocean", "mountains", "desert"};
    for (int i = 0; i < 3; ++i)
        if (find_biome_rep(seed, targets[i], &bx, &bz)) {
            out[n].x = bx; out[n].z = bz; out[n].kind = names[i]; ++n;
        }
    out[n].x = 8; out[n].z = 8; out[n].kind = "edge"; ++n;
    return n;
}

/* ------------------------------------------------------------------------- */
typedef struct {
    uint32_t seed;
    const char *origin;
    float ox, oy, oz, ry;
    int band;
    int vox_hit, vox_water;
    int vx, vy, vz;
    uint8_t vid;
    int terr_y;
    int hf_hit, hfx, hfz, hfy;
    int mm;
    long macro_cells, lod0_cells, lod0_ax, lod0_ay, lod0_az;
    int lod1_reached, lod1_hit;
    long lod1_cells, lod1_ay, lod1_macro;
    int above_cat;
    int sil_y;        /* topmost non-air at the hit column */
    float depth;
    float dist;
    float water_depth;
} RayRec;

static FILE *g_raw;
static uint64_t g_checksum;
static long long g_records;

static void rec_write(const RayRec *r) {
    char line[512];
    snprintf(line, sizeof(line),
             "%u,%s,%.2f,%.2f,%.2f,%.4f,%s,%s,%d,%d,%d,%d,%d,%u,%d,%d,%d,%d,"
             "%d,%s,%ld,%ld,%ld,%ld,%ld,%d,%d,%ld,%ld,%ld,%s,%d,%.2f,%.2f,%.2f\n",
             r->seed, r->origin, r->ox, r->oy, r->oz, r->ry,
             band_name[r->band], dir_name[dir_of(r->ry)], r->vox_hit,
             r->vox_water, r->vx, r->vy, r->vz, r->vid, r->terr_y, r->hf_hit,
             r->hfx, r->hfz, r->hfy, mm_name[r->mm], r->macro_cells,
             r->lod0_cells, r->lod0_ax, r->lod0_ay, r->lod0_az,
             r->lod1_reached, r->lod1_hit, r->lod1_cells, r->lod1_ay,
             r->lod1_macro, r->above_cat >= 0 ? cat_name[r->above_cat] : "none", r->sil_y,
             r->depth, r->dist, r->water_depth);
    fputs(line, g_raw);
    /* FNV-1a over the exact text written, so the repeatability check compares
       the same bytes a reader would audit (never the struct's pointer). */
    uint64_t h = 1469598103934665603ull;
    for (const unsigned char *p = (const unsigned char *)line; *p; ++p) {
        h ^= *p;
        h *= 1099511628211ull;
    }
    g_checksum ^= h;
    ++g_records;
}

/* ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    const char *outdir =
        argc > 1 && argv[1][0] != '-' ? argv[1] : "build/lod2_census";
    int nseeds = MAX_SEEDS;
    for (int i = 1; i < argc; ++i)
        if (strcmp(argv[i], "--seeds") == 0 && i + 1 < argc)
            nseeds = atoi(argv[++i]);
    if (nseeds < 1) nseeds = 1;
    if (nseeds > MAX_SEEDS) nseeds = MAX_SEEDS;

    char path[512];
    snprintf(path, sizeof(path), "%s/raw.csv", outdir);
    g_raw = fopen(path, "w");
    if (!g_raw) {
        fprintf(stderr, "cannot write %s\n", path);
        return 1;
    }
    fprintf(g_raw,
            "seed,origin,ox,oy,oz,ry,band,dir,vox_hit,vox_water,vx,vy,vz,"
            "vox_id,terr_y,hf_hit,hf_x,hf_z,hf_y,mm,macro_cells,lod0_cells,"
            "lod0_ax,lod0_ay,lod0_az,lod1_reached,lod1_hit,lod1_cells,"
            "lod1_ay,lod1_macro,above_cat,sil_y,depth,dist,water_depth\n");

    static const float pitches[13] = {0.99f,  0.80f,  0.50f,  0.20f, 0.06f,
                                      0.02f,  0.0f,   -0.02f, -0.06f, -0.20f,
                                      -0.50f, -0.80f, -0.99f};
    const int npitch = 13;

    Agg total;
    memset(&total, 0, sizeof(total));
    Agg by_band[BAND_COUNT];
    memset(by_band, 0, sizeof(by_band));
    Agg by_cell[BAND_COUNT][3];
    memset(by_cell, 0, sizeof(by_cell));
    enum { ORIGIN_KINDS = 6 };
    static const char *const origin_names[ORIGIN_KINDS] = {
        "center", "scatter", "ocean", "mountains", "desert", "edge"};
    Agg by_origin[ORIGIN_KINDS];
    memset(by_origin, 0, sizeof(by_origin));
    MacroAgg macro_rand, macro_ray;
    memset(&macro_rand, 0, sizeof(macro_rand));
    memset(&macro_ray, 0, sizeof(macro_ray));
    MacroAgg macro_by_biome[BIOME_COUNT];
    memset(macro_by_biome, 0, sizeof(macro_by_biome));

    vms_init(400000);
    const int rand_per_seed = MACRO_RAND_TOTAL / nseeds + 1;

    for (int si = 0; si < nseeds; ++si) {
        const uint32_t seed = (uint32_t)mix64(0x51ed2701ull + (uint64_t)si);
        Origin origins[ORIGIN_MAX];
        const int norig = build_origins(seed, origins);
        vms_clear();

        for (int oi = 0; oi < norig; ++oi) {
            const int ox = origins[oi].x, oz = origins[oi].z;
            const int terr = worldgen_surface_height(seed, VERSION, ox, oz);
            int eye = terr < WORLD_SEA_LEVEL ? WORLD_SEA_LEVEL : terr;
            eye += 2;
            if (eye > HEIGHT - 2) eye = HEIGHT - 2;
            if (eye < 1) eye = 1;

            for (int pi = 0; pi < npitch; ++pi) {
                const float ry = pitches[pi];
                const float horiz = sqrtf(fmaxf(0.0f, 1.0f - ry * ry));
                for (int yi = 0; yi < YAW_COUNT; ++yi) {
                    const float yaw = 6.2831853f * (float)yi /
                                      (float)YAW_COUNT;
                    const float rx = cosf(yaw) * horiz;
                    const float rz = sinf(yaw) * horiz;
                    RayRec rec;
                    memset(&rec, 0, sizeof(rec));
                    rec.seed = seed;
                    rec.origin = origins[oi].kind;
                    rec.ox = (float)ox;
                    rec.oy = (float)eye;
                    rec.oz = (float)oz;
                    rec.ry = ry;
                    rec.band = band_of(ry);
                    rec.above_cat = -1;

                    March m;
                    uint64_t keys[96];
                    int nkeys = 0;
                    double tp = now_s();
                    march(seed, (float)ox, (float)eye, (float)oz, rx, ry, rz, &m,
                          keys, &nkeys, 96);
                    g_t_march += now_s() - tp;
                    for (int k = 0; k < nkeys; ++k) vms_add(keys[k]);

                    rec.vox_hit = m.hit;
                    rec.vox_water = m.water;
                    rec.vx = m.x;
                    rec.vy = m.y;
                    rec.vz = m.z;
                    rec.vid = m.id;
                    rec.macro_cells = m.macro_cells;
                    rec.lod0_cells = m.cells;
                    rec.lod0_ax = m.ax;
                    rec.lod0_ay = m.ay;
                    rec.lod0_az = m.az;
                    rec.dist = m.dist;

                    HfHit hf;
                    tp = now_s();
                    hf_cast(seed, (float)ox, (float)eye, (float)oz, rx, ry, rz,
                            &hf);
                    g_t_hf += now_s() - tp;
                    rec.hf_hit = hf.hit;
                    rec.hfx = hf.x;
                    rec.hfz = hf.z;
                    rec.hfy = hf.y;

                    const int htx = m.hit ? m.x : ox;
                    const int htz = m.hit ? m.z : oz;
                    rec.terr_y =
                        worldgen_surface_height(seed, VERSION, htx, htz);

                    if (m.hit && m.water) {
                        rec.mm = MM_WATER;
                    } else if (m.hit && hf.hit) {
                        if (m.x == hf.x && m.z == hf.z) {
                            if (m.y == hf.y) rec.mm = MM_SAME;
                            else if (m.y > hf.y) rec.mm = MM_ABOVE_SURFACE;
                            else rec.mm = MM_BELOW_SURFACE;
                        } else {
                            rec.mm = MM_CELL_DIFF;
                        }
                    } else if (m.hit) {
                        rec.mm = MM_VOX_HIT_HF_MISS;
                    } else if (hf.hit) {
                        rec.mm = MM_VOX_MISS_HF_HIT;
                    } else {
                        rec.mm = MM_BOTH_MISS;
                    }

                    if (m.hit && !m.water && rec.terr_y >= 0 && m.y > rec.terr_y)
                        rec.above_cat = above_category(m.id);

                    /* Silhouette model: what a heightfield storing the column
                       TOP (trees and ground cover included) would place here. */
                    rec.sil_y = (m.hit && !m.water)
                                    ? column_top_from(seed, m.x, m.z, m.y, 16)
                                    : -1;

                    if (m.hit && !m.water && rec.terr_y >= 0 &&
                        m.y != rec.terr_y)
                        rec.depth = fabsf((float)(m.y - rec.terr_y));

                    if (m.hit && m.water) {
                        int wx, wy, wz;
                        uint8_t wid = 0;
                        float wd = 0.0f;
                        if (opaque_behind(seed, (float)ox, (float)eye,
                                          (float)oz, rx, ry, rz, &wx, &wy, &wz,
                                          &wid, &wd)) {
                            rec.water_depth = wd;
                        }
                    }

                    if (m.left_window && !m.hit) {
                        Lod1Walk w;
                        tp = now_s();
                        lod1_walk(seed, (float)ox, (float)eye, (float)oz, rx, ry,
                                  rz, m.hx, m.hy, m.hz, m.handoff_t, &w);
                        g_t_lod1 += now_s() - tp;
                        rec.lod1_reached = 1;
                        rec.lod1_hit = w.hit;
                        rec.lod1_cells = w.cells;
                        rec.lod1_ay = w.ay;
                        rec.lod1_macro = w.macro_cells;
                    }

                    rec_write(&rec);

                    /* Every aggregate this record belongs to gets the same
                       update, so the pooled and split views can never
                       disagree. */
                    Agg *tg[3];
                    int ntg = 0;
                    tg[ntg++] = &by_band[rec.band];
                    tg[ntg++] = &by_cell[rec.band][dir_of(ry)];
                    {
                        int ok = 0;
                        for (int k = 0; k < ORIGIN_KINDS; ++k)
                            if (strcmp(origins[oi].kind, origin_names[k]) == 0)
                                ok = k;
                        tg[ntg++] = &by_origin[ok];
                    }
                    const int same_cell = m.hit && hf.hit && m.x == hf.x &&
                                          m.z == hf.z;
                    const int sil_ok = same_cell && rec.sil_y == m.y;
                    for (int ti = 0; ti < ntg; ++ti) {
                        Agg *a = tg[ti];
                        a->rays++;
                        switch (dir_of(ry)) {
                            case 0: a->rays_up++; break;
                            case 2: a->rays_down++; break;
                            default: a->rays_level++; break;
                        }
                        if (m.hit) a->hits++;
                        else a->miss++;
                        if (same_cell) a->same_cell++;
                        if (sil_ok) a->sil_compat++;
                        a->mm[rec.mm]++;
                        if (rec.mm == MM_WATER) a->water_hit++;
                        if (rec.water_depth > 0.0f) {
                            a->water_deep_n++;
                            a->water_depth_sum += rec.water_depth;
                        }
                        switch (rec.above_cat) {
                            case CAT_TREE: a->above_tree++; break;
                            case CAT_PLANT: a->above_plant++; break;
                            case CAT_STRUCT: a->above_struct++; break;
                            case CAT_WATER: a->above_water++; break;
                            default: break;
                        }
                        if (hf.hit) a->hf_hit++;
                        a->lod0_cells += m.cells;
                        a->lod0_ax += m.ax;
                        a->lod0_ay += m.ay;
                        a->lod0_az += m.az;
                        a->macro_cells += m.macro_cells;
                        if (rec.lod1_reached) {
                            a->lod1_rays++;
                            a->lod1_cells += rec.lod1_cells;
                            a->lod1_ay += rec.lod1_ay;
                            a->lod1_macro += rec.lod1_macro;
                            if (rec.lod1_hit) a->lod1_hits++;
                        }
                        if (rec.depth > 0.0f) {
                            const int b = depth_bucket(rec.depth);
                            a->depth_n++;
                            a->depth_sum += rec.depth;
                            a->depth_hist[b]++;
                        }
                        a->dist_n++;
                        a->dist_sum += m.dist;
                    }
                    total.rays++;
                    if (m.hit) total.hits++; else total.miss++;
                    if (same_cell) total.same_cell++;
                    if (sil_ok) total.sil_compat++;
                    switch (dir_of(ry)) {
                        case 0: total.rays_up++; break;
                        case 2: total.rays_down++; break;
                        default: total.rays_level++; break;
                    }
                    total.mm[rec.mm]++;
                    if (rec.mm == MM_WATER) total.water_hit++;
                    if (rec.water_depth > 0.0f) {
                        total.water_deep_n++;
                        total.water_depth_sum += rec.water_depth;
                    }
                    switch (rec.above_cat) {
                        case CAT_TREE: total.above_tree++; break;
                        case CAT_PLANT: total.above_plant++; break;
                        case CAT_STRUCT: total.above_struct++; break;
                        case CAT_WATER: total.above_water++; break;
                        default: break;
                    }
                    if (hf.hit) total.hf_hit++;
                    total.lod0_cells += m.cells;
                    total.lod0_ax += m.ax;
                    total.lod0_ay += m.ay;
                    total.lod0_az += m.az;
                    total.macro_cells += m.macro_cells;
                    if (rec.lod1_reached) {
                        total.lod1_rays++;
                        total.lod1_cells += rec.lod1_cells;
                        total.lod1_ay += rec.lod1_ay;
                        total.lod1_macro += rec.lod1_macro;
                        if (rec.lod1_hit) total.lod1_hits++;
                    }
                    if (rec.depth > 0.0f) {
                        const int b = depth_bucket(rec.depth);
                        total.depth_n++;
                        total.depth_sum += rec.depth;
                        total.depth_hist[b]++;
                    }
                    total.dist_n++;
                    total.dist_sum += m.dist;
                }
            }
        }

        /* Random macro-cell sample (seeded by hash), cross-referenced against
           the macro-cells this seed's rays actually visited. */
        for (int i = 0; i < rand_per_seed; ++i) {
            const uint64_t h =
                mix64(((uint64_t)seed << 20) ^ (uint64_t)i ^ 0xabcdeull);
            const int mx = (int)(h % (uint64_t)(WIDTH / MACRO));
            const int mz = (int)((h >> 32) % (uint64_t)(DEPTH / MACRO));
            const uint64_t key =
                ((uint64_t)(uint32_t)mx << 32) | (uint32_t)mz;
            const double t0 = now_s();
            macro_scan(seed, mx, mz, &macro_rand, vms_has(key), macro_by_biome);
            g_t_macro_rand += now_s() - t0;
        }
        /* Ray-visited macro-cell sample: sorted for order independence, then
           a fixed stride. These are by construction reached by a test ray. */
        qsort(vms_list, vms_count, sizeof(uint64_t), cmp_u64);
        if (vms_count > 0) {
            const size_t stride =
                vms_count > (size_t)MACRO_RAY_PER_SEED
                    ? vms_count / (size_t)MACRO_RAY_PER_SEED
                    : 1;
            for (size_t i = 0; i < vms_count; i += stride) {
                const uint64_t key = vms_list[i];
                const int mx = (int)(int32_t)(uint32_t)(key >> 32);
                const int mz = (int)(int32_t)(uint32_t)(key & 0xffffffffu);
                const double t0 = now_s();
                macro_scan(seed, mx, mz, &macro_ray, 1, NULL);
                g_t_macro_ray += now_s() - t0;
            }
        }

        if ((si + 1) % 10 == 0)
            fprintf(stderr, "seed %d/%d done\n", si + 1, nseeds);
    }

    fclose(g_raw);

    /* --- by_slope.csv / by_slope_dir.csv / by_origin.csv ---------------- */
    FILE *f = NULL;
    static const char *const agg_header =
        "label,rays,rays_up,rays_level,rays_down,rays_hit,pct_hit,pct_same,"
        "pct_same_of_hits,pct_same_cell,pct_same_cell_of_hits,pct_sil_compat,"
        "pct_cell_diff,"
        "pct_above_surface,pct_below_surface,pct_water,pct_vox_hit_hf_miss,"
        "pct_vox_miss_hf_hit,pct_both_miss,pct_above_tree,pct_above_plant,"
        "pct_above_struct,mean_macro_cells,mean_lod0_cells,lod1_rays,"
        "mean_lod1_cells_per_lod1_ray,mean_lod1_macro_per_lod1_ray,"
        "lod1_vertical_share,pct_lod1_steps_removable,mean_useful_depth,"
        "mean_dist\n";
#define EMIT_AGG(f, label, a)                                                  \
    do {                                                                       \
        const double n_ = (double)((a)->rays ? (a)->rays : 1);                 \
        const double hn_ = (double)((a)->hits ? (a)->hits : 1);                \
        const double l1n_ = (double)((a)->lod1_rays ? (a)->lod1_rays : 1);     \
        const double l1t_ = (double)((a)->lod1_cells ? (a)->lod1_cells : 1);   \
        fprintf(f,                                                             \
                "%s,%lld,%lld,%lld,%lld,%lld,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,"  \
                "%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%lld," \
                "%.2f,%.2f," \
                "%.2f,%.2f,%.3f,%.2f\n",                                       \
                (label), (a)->rays, (a)->rays_up, (a)->rays_level,             \
                (a)->rays_down, (a)->hits, 100.0 * (double)(a)->hits / n_,     \
                100.0 * (double)(a)->mm[MM_SAME] / n_,                         \
                100.0 * (double)(a)->mm[MM_SAME] / hn_,                        \
                100.0 * (double)(a)->same_cell / n_,                           \
                100.0 * (double)(a)->same_cell / hn_,                          \
                100.0 * (double)(a)->sil_compat / n_,                          \
                100.0 * (double)(a)->mm[MM_CELL_DIFF] / n_,                    \
                100.0 * (double)(a)->mm[MM_ABOVE_SURFACE] / n_,                \
                100.0 * (double)(a)->mm[MM_BELOW_SURFACE] / n_,                \
                100.0 * (double)(a)->mm[MM_WATER] / n_,                        \
                100.0 * (double)(a)->mm[MM_VOX_HIT_HF_MISS] / n_,              \
                100.0 * (double)(a)->mm[MM_VOX_MISS_HF_HIT] / n_,              \
                100.0 * (double)(a)->mm[MM_BOTH_MISS] / n_,                    \
                100.0 * (double)(a)->above_tree / n_,                          \
                100.0 * (double)(a)->above_plant / n_,                         \
                100.0 * (double)(a)->above_struct / n_,                        \
                (double)(a)->macro_cells / n_, (double)(a)->lod0_cells / n_,   \
                (a)->lod1_rays, (double)(a)->lod1_cells / l1n_,                \
                (double)(a)->lod1_macro / l1n_,                                \
                100.0 * (double)(a)->lod1_ay / l1t_,                           \
                (a)->lod1_cells                                                  \
                    ? 100.0 * (1.0 - (double)(a)->lod1_macro / l1t_)             \
                    : 0.0,                                                       \
                (a)->depth_n ? (a)->depth_sum / (double)(a)->depth_n : 0.0,    \
                (a)->dist_n ? (a)->dist_sum / (double)(a)->dist_n : 0.0);      \
    } while (0)

    snprintf(path, sizeof(path), "%s/by_slope.csv", outdir);
    f = fopen(path, "w");
    if (f) {
        fputs(agg_header, f);
        for (int b = 0; b < BAND_COUNT; ++b)
            EMIT_AGG(f, band_name[b], &by_band[b]);
        fclose(f);
    }

    snprintf(path, sizeof(path), "%s/by_slope_dir.csv", outdir);
    f = fopen(path, "w");
    if (f) {
        fputs(agg_header, f);
        static const char *const dn[3] = {"up", "level", "down"};
        char lbl[64];
        for (int b = 0; b < BAND_COUNT; ++b)
            for (int d = 0; d < 3; ++d) {
                snprintf(lbl, sizeof(lbl), "%s/%s", band_name[b], dn[d]);
                EMIT_AGG(f, lbl, &by_cell[b][d]);
            }
        fclose(f);
    }

    snprintf(path, sizeof(path), "%s/by_origin.csv", outdir);
    f = fopen(path, "w");
    if (f) {
        fputs(agg_header, f);
        for (int i = 0; i < ORIGIN_KINDS; ++i)
            EMIT_AGG(f, origin_names[i], &by_origin[i]);
        fclose(f);
    }

    /* --- by_biome.csv (column-level, from the random macro-cell sample) -- */
    snprintf(path, sizeof(path), "%s/by_biome.csv", outdir);
    f = fopen(path, "w");
    if (f) {
        fprintf(f,
                "biome,columns,pct_single_terrain_ok,pct_needs_second_surface,"
                "pct_shallow_second,pct_below_surface_air,pct_above_any,"
                "pct_water_cols\n");
        for (int b = 0; b < BIOME_COUNT; ++b) {
            const MacroAgg *a = &macro_by_biome[b];
            if (!a->cols) continue;
            const double c = (double)a->cols;
            fprintf(f, "%s,%lld,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n",
                    worldgen_biome_name((uint8_t)b), a->cols,
                    100.0 * (double)a->single_terrain_ok / c,
                    100.0 * (double)a->needs_second / c,
                    100.0 * (double)a->shallow_second / c,
                    100.0 * (double)a->below_surface_air / c,
                    100.0 * (double)a->above_any / c,
                    100.0 * (double)a->water_cols / c);
        }
        fclose(f);
    }

    /* --- depth_hist.csv ------------------------------------------------- */
    snprintf(path, sizeof(path), "%s/depth_hist.csv", outdir);
    f = fopen(path, "w");
    if (f) {
        static const char *const lbl[8] = {"<1", "1-2", "2-4", "4-8",
                                           "8-16", "16-32", "32-64", "64+"};
        fprintf(f, "bucket,count,pct\n");
        for (int i = 0; i < 8; ++i)
            fprintf(f, "%s,%lld,%.2f\n", lbl[i], total.depth_hist[i],
                    total.depth_n
                        ? 100.0 * (double)total.depth_hist[i] /
                              (double)total.depth_n
                        : 0.0);
        fclose(f);
    }

    /* --- by_category.csv ------------------------------------------------ */
    snprintf(path, sizeof(path), "%s/by_category.csv", outdir);
    f = fopen(path, "w");
    if (f) {
        fprintf(f, "category,count,pct_of_rays\n");
        const double n = (double)(total.rays ? total.rays : 1);
        for (int i = 0; i < MM_COUNT; ++i)
            fprintf(f, "%s,%lld,%.2f\n", mm_name[i], total.mm[i],
                    100.0 * (double)total.mm[i] / n);
        fprintf(f, "above_tree,%lld,%.2f\n", total.above_tree,
                100.0 * (double)total.above_tree / n);
        fprintf(f, "above_plant,%lld,%.2f\n", total.above_plant,
                100.0 * (double)total.above_plant / n);
        fprintf(f, "above_struct,%lld,%.2f\n", total.above_struct,
                100.0 * (double)total.above_struct / n);
        fprintf(f, "above_water,%lld,%.2f\n", total.above_water,
                100.0 * (double)total.above_water / n);
        fclose(f);
    }

    /* --- macrocell.csv -------------------------------------------------- */
    snprintf(path, sizeof(path), "%s/macrocell.csv", outdir);
    f = fopen(path, "w");
    if (f) {
        fprintf(f,
                "sample,cells,columns,pct_single_surface_ok,"
                "pct_single_terrain_ok,pct_needs_second_surface,"
                "pct_shallow_second,pct_below_surface_air,pct_above_any,"
                "pct_water_macros,pct_water_cols,mean_height_spread,"
                "max_height_spread,mean_second_gap,mean_water_depth,"
                "pct_reached_by_ray,cols_above_tree,cols_above_plant,"
                "cols_above_struct,cols_isolated\n");
        const MacroAgg *ms[2] = {&macro_rand, &macro_ray};
        static const char *const sn[2] = {"random", "ray_visited"};
        for (int i = 0; i < 2; ++i) {
            const MacroAgg *a = ms[i];
            const double c = (double)(a->cells ? a->cells : 1);
            const double cc = (double)(a->cols ? a->cols : 1);
            fprintf(f,
                    "%s,%lld,%lld,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,"
                    "%.2f,%lld,%.2f,%.2f,%.2f,%lld,%lld,%lld,%lld\n",
                    sn[i], a->cells, a->cols,
                    100.0 * (double)a->single_ok / c,
                    100.0 * (double)a->single_terrain_ok / c,
                    100.0 * (double)a->needs_second / c,
                    100.0 * (double)a->shallow_second / c,
                    100.0 * (double)a->below_surface_air / c,
                    100.0 * (double)a->above_any / c,
                    100.0 * (double)a->water_macros / c,
                    100.0 * (double)a->water_cols / cc,
                    (double)a->height_spread_sum / c, a->height_spread_max,
                    a->second_gap_n
                        ? a->second_gap_sum / (double)a->second_gap_n
                        : 0.0,
                    a->water_depth_n
                        ? a->water_depth_sum / (double)a->water_depth_n
                        : 0.0,
                    100.0 * (double)a->reached_by_ray / c, a->above_tree,
                    a->above_plant, a->above_struct, a->isolated);
        }
        fclose(f);
    }

    /* --- summary.txt ---------------------------------------------------- */
    snprintf(path, sizeof(path), "%s/summary.txt", outdir);
    FILE *s = fopen(path, "w");
    FILE *out = s ? s : stdout;
    const double n = (double)(total.rays ? total.rays : 1);
    fprintf(out, "LOD2 surface/horizon census — %d seeds, %lld rays\n", nseeds,
            total.rays);
    fprintf(out, "rays: up %lld | level %lld | down %lld\n", total.rays_up,
            total.rays_level, total.rays_down);
    fprintf(out,
            "voxel hits %lld (%.1f%%) | horizon/miss %lld (%.1f%%) | "
            "terrain heightfield hits %lld (%.1f%%)\n",
            total.hits, 100.0 * (double)total.hits / n, total.miss,
            100.0 * (double)total.miss / n, total.hf_hit,
            100.0 * (double)total.hf_hit / n);
    fprintf(out, "\nmismatch vs terrain heightfield:\n");
    for (int i = 0; i < MM_COUNT; ++i)
        fprintf(out, "  %-18s %9lld %7.2f%%\n", mm_name[i], total.mm[i],
                100.0 * (double)total.mm[i] / n);
    fprintf(out, "\nabove-surface objects on the hit ray:\n");
    fprintf(out, "  tree   %9lld %7.2f%%\n", total.above_tree,
            100.0 * (double)total.above_tree / n);
    fprintf(out, "  plant  %9lld %7.2f%%\n", total.above_plant,
            100.0 * (double)total.above_plant / n);
    fprintf(out, "  struct %9lld %7.2f%%\n", total.above_struct,
            100.0 * (double)total.above_struct / n);
    fprintf(out, "  water  %9lld %7.2f%%\n", total.above_water,
            100.0 * (double)total.above_water / n);
    fprintf(out, "\nLOD0 detailed march: cells %lld (x %lld y %lld z %lld)\n",
            total.lod0_cells, total.lod0_ax, total.lod0_ay, total.lod0_az);
    fprintf(out,
            "LOD1 stage: rays %lld (%.1f%% of all) | cells %lld | 4x4 macro-cells "
            "%lld | Y-axis share %.1f%% | LOD1 hits %lld\n",
            total.lod1_rays, 100.0 * (double)total.lod1_rays / n,
            total.lod1_cells,
            total.lod1_macro,
            total.lod1_cells
                ? 100.0 * (double)total.lod1_ay / (double)total.lod1_cells
                : 0.0,
            total.lod1_hits);
    fprintf(out,
            "  theoretical LOD1 step reduction if a surface model replaced the "
            "3D walk: %.1f%% (POTENTIAL ONLY, no performance measured)\n",
            total.lod1_cells
                ? 100.0 * (1.0 - (double)total.lod1_macro /
                                     (double)total.lod1_cells)
                : 0.0);
    /* Where the LOD1 work actually lives: the bands that carry most of the
       distant steps are the ones a single surface represents worst. */
    {
        long long work[BAND_COUNT];
        long long wsum = 0;
        for (int b = 0; b < BAND_COUNT; ++b) {
            work[b] = by_band[b].lod1_cells;
            wsum += work[b];
        }
        fprintf(out, "  LOD1 step share by band:");
        for (int b = 0; b < BAND_COUNT; ++b)
            fprintf(out, " %s %.1f%%", band_name[b],
                    wsum ? 100.0 * (double)work[b] / (double)wsum : 0.0);
        fprintf(out, "\n");
    }
    fprintf(out,
            "\nuseful depth below the column surface (mismatched rays): "
            "n %lld mean %.3f\n",
            total.depth_n,
            total.depth_n ? total.depth_sum / (double)total.depth_n : 0.0);
    fprintf(out, "water: rays hitting water %lld | re-cast depth n %lld mean "
                 "%.3f\n",
            total.water_hit, total.water_deep_n,
            total.water_deep_n
                ? total.water_depth_sum / (double)total.water_deep_n
                : 0.0);
    fprintf(out, "\nmacro-cell sample (random, %lld cells):\n", macro_rand.cells);
    fprintf(out,
            "  single-surface OK (incl. ground cover) %.2f%% | "
            "single-surface OK (terrain only) %.2f%% | needs 2nd solid body "
            "%.2f%% | shallow 2nd (ceiling <=4 below top) %.2f%% | "
            "below-surface air %.2f%% | above-any %.2f%% | water %.2f%% | "
            "reached by a ray %.2f%%\n",
            macro_rand.cells
                ? 100.0 * (double)macro_rand.single_ok / (double)macro_rand.cells
                : 0.0,
            macro_rand.cells
                ? 100.0 * (double)macro_rand.single_terrain_ok /
                      (double)macro_rand.cells
                : 0.0,
            macro_rand.cells
                ? 100.0 * (double)macro_rand.needs_second /
                      (double)macro_rand.cells
                : 0.0,
            macro_rand.cells
                ? 100.0 * (double)macro_rand.shallow_second /
                      (double)macro_rand.cells
                : 0.0,
            macro_rand.cells
                ? 100.0 * (double)macro_rand.below_surface_air /
                      (double)macro_rand.cells
                : 0.0,
            macro_rand.cells
                ? 100.0 * (double)macro_rand.above_any /
                      (double)macro_rand.cells
                : 0.0,
            macro_rand.cells
                ? 100.0 * (double)macro_rand.water_macros /
                      (double)macro_rand.cells
                : 0.0,
            macro_rand.cells
                ? 100.0 * (double)macro_rand.reached_by_ray /
                      (double)macro_rand.cells
                : 0.0);
    fprintf(out, "macro-cell sample (ray-visited, %lld cells):\n",
            macro_ray.cells);
    fprintf(out,
            "  single-surface OK (incl. ground cover) %.2f%% | "
            "single-surface OK (terrain only) %.2f%% | needs 2nd solid body "
            "%.2f%% | shallow 2nd %.2f%% | below-surface air %.2f%% | "
            "above-any %.2f%% | water %.2f%%\n",
            macro_ray.cells
                ? 100.0 * (double)macro_ray.single_ok / (double)macro_ray.cells
                : 0.0,
            macro_ray.cells
                ? 100.0 * (double)macro_ray.single_terrain_ok /
                      (double)macro_ray.cells
                : 0.0,
            macro_ray.cells
                ? 100.0 * (double)macro_ray.needs_second /
                      (double)macro_ray.cells
                : 0.0,
            macro_ray.cells
                ? 100.0 * (double)macro_ray.shallow_second /
                      (double)macro_ray.cells
                : 0.0,
            macro_ray.cells
                ? 100.0 * (double)macro_ray.below_surface_air /
                      (double)macro_ray.cells
                : 0.0,
            macro_ray.cells
                ? 100.0 * (double)macro_ray.above_any /
                      (double)macro_ray.cells
                : 0.0,
            macro_ray.cells
                ? 100.0 * (double)macro_ray.water_macros /
                      (double)macro_ray.cells
                : 0.0);
    fprintf(out, "\nchecksum %016llx over %lld records\n",
            (unsigned long long)g_checksum, g_records);
    if (s) fclose(s);

    printf("census done: %lld rays, checksum %016llx\n", total.rays,
           (unsigned long long)g_checksum);
    printf("self-cost: oracle %lld calls, lod1 %lld calls\n", g_oracle_calls,
           g_lod1_calls);
    printf("  march %.1fs  hf %.1fs  lod1 %.1fs  macro_rand %.1fs  "
           "macro_ray %.1fs  biome_scan %.1fs\n",
           g_t_march, g_t_hf, g_t_lod1, g_t_macro_rand, g_t_macro_ray,
           g_t_biome_scan);
    free(vms_keys);
    free(vms_used);
    free(vms_list);
    return 0;
}
