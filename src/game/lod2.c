#include "lod2.h"
#include "game.h"
#include "lod.h"
#include "world.h"
#include "worldgen.h"

#include <stdlib.h>
#include <string.h>

/* One resident LOD2 chunk: 16x16 cells horizontally (64x64 blocks) and the
   full 128-block column, so a chunk never needs vertical neighbours.
   The 864-block world is 13.5 chunks wide; the trailing 32-block strip is
   covered by the edge chunk with out-of-world cells deriving AIR (the
   traversal bounds check still ends the ray at the finite-world border). */
typedef struct {
    int32_t chunk_x, chunk_z;   /* LOD2 chunk coordinates (64-block units) */
    uint8_t state;              /* REQUESTED / GENERATING / COMPLETE */
    uint16_t slice_next;        /* next slice ordinal while GENERATING */
    uint8_t *cells;             /* [cell_y][cell_z][cell_x], NULL when the
                                   prune released it */
    /* Hoisted heightfield: worldgen surface heights on the chunk's 64x64
       (x, z) footprint, filled once in begin and freed at COMPLETE. One
       LOD2 cell aggregates 8 LOD1 cells needing 32 height evals; the grid
       shares them (each interior height serves four neighbours), so a
       slice costs ~512 classifications plus amortised grid instead of
       4096 full derivations. Same heights, same classify function — the
       oracle test proves the bytes never move. Transient: at most one
       mid-flight chunk holds one (resume priority), freed on every other
       path out of GENERATING. */
    int *heights;               /* 64x64, NULL unless GENERATING */
    uint8_t section_empty[LOD2_SECTIONS_Y];   /* 1 = whole 16^3-cell section
                                     is air, so a ray may jump across */
} Lod2Chunk;

/* Frees the transient height grid, if any. Every path out of GENERATING
   (complete, demote, drop, re-key, destroy) funnels here so a grid can
   never outlive its chunk's flight. */
static void lod2_free_grid(Lod2Chunk *chunk);

struct Lod2 {
    Lod2Config config;
    Lod2Chunk chunks[LOD2_CACHE_CHUNKS];
    int window_x, window_z;
    int want_x, want_z;
    int window_valid;
    /* Window suppression: the attached world's detailed-window origin, so
       chunks it covers are never generated (never read either — the ray
       cannot get past LOD0/LOD1 there). prune_enabled defaults on. */
    struct World *world;
    int world_ox, world_oz;
    int world_window_valid;
    int prune_enabled;
};

/* ------------------------------------------------------------------------- */
/* Derivation: LOD2 <- LOD1 (Fase 3, option A)                               */
/* ------------------------------------------------------------------------- */

uint8_t lod2_derive_from_lod1(const uint8_t cells[8]) {
    uint16_t counts[BLOCK_COUNT];
    memset(counts, 0, sizeof(counts));
    int solid = 0, water = 0;
    for (int i = 0; i < 8; ++i) {
        const uint8_t id = cells[i];
        if (id == BLOCK_AIR || id == LOD2_UNKNOWN) continue;
        if (id < BLOCK_COUNT) {
            ++counts[id];
            if (id == BLOCK_WATER || id == BLOCK_FLOWING_WATER) ++water;
            else ++solid;
        }
    }
    if (solid == 0 && water == 0) return BLOCK_AIR;
    /* Solids beat water: a shoreline 4x4 cell with rock and sea reads as
       shore, while open-sea cells (all water) still read WATER. */
    uint8_t best = BLOCK_AIR;
    uint16_t best_count = 0;
    if (solid > 0) {
        for (int id = 1; id < BLOCK_COUNT; ++id) {
            if (id == BLOCK_WATER || id == BLOCK_FLOWING_WATER) continue;
            if (counts[id] > best_count) {
                best_count = counts[id];
                best = (uint8_t)id;
            }
        }
        return best;
    }
    return BLOCK_WATER;
}

/* Fast classification for one LOD2 cell from caller-supplied surface
   heights (worldgen heights at the cell's four (x, z) corners): byte-
   identical to lod2_derive_cell for the same heights. Height rules only —
   stone below, air above, water when submerged, solid stone through the
   surface band — with no per-block oracle. The oracle (trees, structures,
   beaches) costs ~20 ms per 512-cell slice and buys pixels the fog
   saturates anyway: at 224+ blocks every one of these cells shades to fog,
   so only the solid/air silhouette (identical here) can ever show. */
static uint8_t lod2_classify_fast(uint32_t seed, uint32_t version,
                                  int block_x, int block_y, int block_z,
                                  int h00, int h10, int h01, int h11) {
    (void)seed;
    if (version != MINENANO_WORLDGEN_VERSION) return BLOCK_AIR;
    if (block_x < 0 || block_x + LOD2_CELL > WORLD_WIDTH || block_z < 0 ||
        block_z + LOD2_CELL > WORLD_DEPTH || block_y < 0 ||
        block_y + LOD2_CELL > WORLD_HEIGHT)
        return BLOCK_AIR;
    if (h00 < 0 || h10 < 0 || h01 < 0 || h11 < 0) return BLOCK_AIR;
    int hmin = h00, hmax = h00;
    if (h10 < hmin) hmin = h10;
    if (h10 > hmax) hmax = h10;
    if (h01 < hmin) hmin = h01;
    if (h01 > hmax) hmax = h01;
    if (h11 < hmin) hmin = h11;
    if (h11 > hmax) hmax = h11;

    /* Entirely below the surface: stone. */
    if (block_y + LOD2_CELL - 1 < hmin) return BLOCK_STONE;

    /* Entirely above the surface: check for water, else air. The canopy
       band (up to hmax + 8) reads solid stone instead of asking the oracle
       about leaves: the silhouette stays solid either way, and the fog
       owns every pixel out here. */
    if (block_y > hmax + 8) return BLOCK_AIR;

    /* Fully submerged water above the sea bed. */
    if (block_y > hmax && block_y + LOD2_CELL - 1 <= WORLD_SEA_LEVEL)
        return BLOCK_WATER;

    /* Surface band: solid. */
    return BLOCK_STONE;
}

uint8_t lod2_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z) {
    if (version != MINENANO_WORLDGEN_VERSION) return BLOCK_AIR;
    if (block_x < 0 || block_x + LOD2_CELL > WORLD_WIDTH || block_z < 0 ||
        block_z + LOD2_CELL > WORLD_DEPTH || block_y < 0 ||
        block_y + LOD2_CELL > WORLD_HEIGHT)
        return BLOCK_AIR;
    const int h00 =
        worldgen_surface_height(seed, version, block_x, block_z);
    const int h10 =
        worldgen_surface_height(seed, version, block_x + LOD2_CELL - 1,
                                block_z);
    const int h01 =
        worldgen_surface_height(seed, version, block_x,
                                block_z + LOD2_CELL - 1);
    const int h11 =
        worldgen_surface_height(seed, version, block_x + LOD2_CELL - 1,
                                block_z + LOD2_CELL - 1);
    return lod2_classify_fast(seed, version, block_x, block_y, block_z,
                              h00, h10, h01, h11);
}

uint8_t lod3_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z) {
    /* Like LOD2: a cell hanging off the finite world reads AIR, never a
       partial guess — the renderer only ever samples aligned in-world
       cells, so this is the conservative edge, not the common path. */
    if (version != MINENANO_WORLDGEN_VERSION) return BLOCK_AIR;
    if (block_x < 0 || block_x + LOD3_CELL > WORLD_WIDTH || block_z < 0 ||
        block_z + LOD3_CELL > WORLD_DEPTH || block_y < 0 ||
        block_y + LOD3_CELL > WORLD_HEIGHT)
        return BLOCK_AIR;
    /* Dense majority: 8 LOD2 cells (4-block units) via the pure LOD2
       derivation, aggregated by the same unit rule. */
    uint8_t sub[8];
    int k = 0;
    for (int dy = 0; dy < 2; ++dy) {
        for (int dz = 0; dz < 2; ++dz) {
            for (int dx = 0; dx < 2; ++dx) {
                sub[k++] = lod2_derive_cell(
                    seed, version, block_x + dx * LOD2_CELL,
                    block_y + dy * LOD2_CELL, block_z + dz * LOD2_CELL);
            }
        }
    }
    return lod2_derive_from_lod1(sub);
}

uint8_t lod4_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z) {
    /* Same conservative edge as LOD2/LOD3. */
    if (version != MINENANO_WORLDGEN_VERSION) return BLOCK_AIR;
    if (block_x < 0 || block_x + LOD4_CELL > WORLD_WIDTH || block_z < 0 ||
        block_z + LOD4_CELL > WORLD_DEPTH || block_y < 0 ||
        block_y + LOD4_CELL > WORLD_HEIGHT)
        return BLOCK_AIR;
    /* Sparse corners: 8 LOD2 cells at the 16-block cell's corners
       (offsets 0 and 12 = 16 - LOD2_CELL), aggregated by the same unit
       rule. One LOD3 cell's worth of work for sixteen blocks of range. */
    uint8_t sub[8];
    int k = 0;
    for (int dy = 0; dy < 2; ++dy) {
        for (int dz = 0; dz < 2; ++dz) {
            for (int dx = 0; dx < 2; ++dx) {
                sub[k++] = lod2_derive_cell(
                    seed, version, block_x + dx * (LOD4_CELL - LOD2_CELL),
                    block_y + dy * (LOD4_CELL - LOD2_CELL),
                    block_z + dz * (LOD4_CELL - LOD2_CELL));
            }
        }
    }
    return lod2_derive_from_lod1(sub);
}

/* ------------------------------------------------------------------------- */
/* Cache                                                                     */
/* ------------------------------------------------------------------------- */

int lod2_create(const Lod2Config *config, Lod2 **out) {
    if (!config || !out) return 0;
    Lod2 *lod2 = (Lod2 *)calloc(1, sizeof(Lod2));
    if (!lod2) return 0;
    lod2->config = *config;
    lod2->window_x = -1;
    lod2->window_z = -1;
    lod2->world_ox = -1;
    lod2->world_oz = -1;
    lod2->prune_enabled = 1;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        lod2->chunks[i].cells = (uint8_t *)malloc(LOD2_CHUNK_BYTES);
        if (!lod2->chunks[i].cells) {
            lod2_destroy(lod2);
            return 0;
        }
        lod2->chunks[i].chunk_x = -1;
        lod2->chunks[i].chunk_z = -1;
        lod2->chunks[i].state = LOD2_CHUNK_REQUESTED;
    }
    *out = lod2;
    return 1;
}

void lod2_destroy(Lod2 *lod2) {
    if (!lod2) return;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        free(lod2->chunks[i].cells);
        lod2_free_grid(&lod2->chunks[i]);
    }
    free(lod2);
}

/* A 64-block chunk fully inside the detailed window is covered by LOD0/LOD1:
   no ray the fallback answers can read it, so it is never generated and its
   cells are released. Same rule as LOD1's prune, one level up. */
static int lod2_chunk_pruned(const Lod2 *lod2, int32_t chunk_x,
                             int32_t chunk_z) {
    if (!lod2 || !lod2->prune_enabled || !lod2->world_window_valid) return 0;
    const int x0 = chunk_x * LOD2_CHUNK_BLOCKS;
    const int z0 = chunk_z * LOD2_CHUNK_BLOCKS;
    const int x1 = x0 + LOD2_CHUNK_BLOCKS - 1;
    const int z1 = z0 + LOD2_CHUNK_BLOCKS - 1;
    const int rx0 = lod2->world_ox * WORLD_CHUNK_SIZE;
    const int rz0 = lod2->world_oz * WORLD_CHUNK_SIZE;
    const int rx1 = rx0 + WORLD_CACHE_SIDE * WORLD_CHUNK_SIZE - 1;
    const int rz1 = rz0 + WORLD_CACHE_SIDE * WORLD_CHUNK_SIZE - 1;
    return x0 >= rx0 && x1 <= rx1 && z0 >= rz0 && z1 <= rz1;
}

/* Drops every non-pending chunk the current windows suppress back to
   REQUESTED and releases its cells. Regeneration is on demand: the next
   stream step re-queues whatever is exterior again. */
static void lod2_demote_pruned_chunks(Lod2 *lod2) {
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        Lod2Chunk *chunk = &lod2->chunks[i];
        if (chunk->state != LOD2_CHUNK_REQUESTED &&
            lod2_chunk_pruned(lod2, chunk->chunk_x, chunk->chunk_z)) {
            chunk->state = LOD2_CHUNK_REQUESTED;
            chunk->slice_next = 0;
            free(chunk->cells);
            chunk->cells = NULL;
            lod2_free_grid(chunk);
        }
    }
}

void lod2_set_world_window(Lod2 *lod2, int origin_chunk_x, int origin_chunk_z) {
    if (!lod2) return;
    /* A negative origin is "no window": it invalidates the prune frame
       instead of suppressing against it, mirroring LOD1. */
    if (origin_chunk_x < 0 || origin_chunk_z < 0) {
        lod2->world_window_valid = 0;
        return;
    }
    if (lod2->world_window_valid && lod2->world_ox == origin_chunk_x &&
        lod2->world_oz == origin_chunk_z)
        return;
    lod2->world_ox = origin_chunk_x;
    lod2->world_oz = origin_chunk_z;
    lod2->world_window_valid = 1;
    if (lod2->prune_enabled) lod2_demote_pruned_chunks(lod2);
}

void lod2_attach_world(Lod2 *lod2, struct World *world) {
    if (!lod2) return;
    lod2->world = world;
    /* Sync immediately so the very next step already suppresses against the
       live window instead of waiting for it to move first. */
    if (world) {
        int ox = 0, oz = 0;
        world_window_origin(world, &ox, &oz);
        lod2_set_world_window(lod2, ox, oz);
    }
}

/* Re-reads the attached world's window origin (no-op until it moves). */
static void lod2_sync_world_window(Lod2 *lod2) {
    if (!lod2 || !lod2->world) return;
    int ox = 0, oz = 0;
    world_window_origin(lod2->world, &ox, &oz);
    lod2_set_world_window(lod2, ox, oz);
}

void lod2_set_prune_enabled(Lod2 *lod2, int enabled) {
    if (!lod2) return;
    lod2->prune_enabled = enabled != 0;
    if (lod2->prune_enabled) lod2_demote_pruned_chunks(lod2);
}

int lod2_prune_enabled(const Lod2 *lod2) {
    return lod2 ? lod2->prune_enabled != 0 : 0;
}

int lod2_pruned_chunks(const Lod2 *lod2) {
    if (!lod2) return 0;
    int pruned = 0;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        if (lod2->chunks[i].chunk_x >= 0 &&
            lod2_chunk_pruned(lod2, lod2->chunks[i].chunk_x,
                              lod2->chunks[i].chunk_z))
            ++pruned;
    }
    return pruned;
}

int lod2_cell_in_window(const Lod2 *lod2, int cell_x, int cell_z) {
    if (!lod2 || !lod2->window_valid) return 0;
    const int dx = cell_x / LOD2_CHUNK_CELLS_X - lod2->window_x;
    const int dz = cell_z / LOD2_CHUNK_CELLS_Z - lod2->window_z;
    if (dx < 0 || dx >= LOD2_CACHE_SIDE || dz < 0 || dz >= LOD2_CACHE_SIDE)
        return 0;
    return 1;
}

void lod2_set_seed(Lod2 *lod2, uint32_t seed) {
    if (!lod2) return;
    lod2->config.seed = seed;
    lod2->window_valid = 0;
    lod2->window_x = -1;
    lod2->window_z = -1;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        lod2->chunks[i].chunk_x = -1;
        lod2->chunks[i].chunk_z = -1;
        lod2->chunks[i].state = LOD2_CHUNK_REQUESTED;
        lod2->chunks[i].slice_next = 0;
        lod2_free_grid(&lod2->chunks[i]);
    }
}

static int lod2_clamp_origin(int origin, int chunks_total) {
    const int max_origin = chunks_total - LOD2_CACHE_SIDE;
    if (max_origin <= 0) return 0;
    if (origin < 0) return 0;
    if (origin > max_origin) return max_origin;
    return origin;
}

void lod2_request_window(Lod2 *lod2, int center_block_x, int center_block_z) {
    if (!lod2) return;
    /* Include a partial final chunk: the world is 864 blocks wide, so the
       last 32-block strip occupies chunk coordinate 13 even though it is
       not a full 64-block chunk. Its out-of-world cells derive AIR. */
    const int chunks_x =
        (WORLD_WIDTH + LOD2_CHUNK_BLOCKS - 1) / LOD2_CHUNK_BLOCKS;
    const int chunks_z =
        (WORLD_DEPTH + LOD2_CHUNK_BLOCKS - 1) / LOD2_CHUNK_BLOCKS;
    int cx = center_block_x / LOD2_CHUNK_BLOCKS;
    int cz = center_block_z / LOD2_CHUNK_BLOCKS;
    if (cx < 0) cx = 0;
    if (cz < 0) cz = 0;
    if (cx >= chunks_x) cx = chunks_x - 1;
    if (cz >= chunks_z) cz = chunks_z - 1;
    if (lod2->window_valid) {
        const int inner_min = 1;
        const int inner_max = LOD2_CACHE_SIDE - 2;
        if (cx - lod2->window_x >= inner_min &&
            cx - lod2->window_x <= inner_max &&
            cz - lod2->window_z >= inner_min &&
            cz - lod2->window_z <= inner_max) {
            lod2->want_x = cx;
            lod2->want_z = cz;
            return;
        }
    }
    lod2->want_x = cx;
    lod2->want_z = cz;
    const int wx = lod2_clamp_origin(cx - LOD2_CACHE_SIDE / 2, chunks_x);
    const int wz = lod2_clamp_origin(cz - LOD2_CACHE_SIDE / 2, chunks_z);
    if (lod2->window_valid && wx == lod2->window_x && wz == lod2->window_z)
        return;
    lod2->window_x = wx;
    lod2->window_z = wz;
    lod2->window_valid = 1;
    /* Sliding window, same positional-slot rule as LOD1: kept chunks move
       to their new slot, uncovered coordinates go stale. No edit overlay
       exists at this level (visual-only distant), so nothing re-applies. */
    for (int dz = 0; dz < LOD2_CACHE_SIDE; ++dz) {
        for (int dx = 0; dx < LOD2_CACHE_SIDE; ++dx) {
            const int target = dz * LOD2_CACHE_SIDE + dx;
            const int want_x = wx + dx, want_z = wz + dz;
            int found = -1;
            for (int s = 0; s < LOD2_CACHE_CHUNKS; ++s) {
                if (lod2->chunks[s].state == LOD2_CHUNK_COMPLETE &&
                    lod2->chunks[s].chunk_x == want_x &&
                    lod2->chunks[s].chunk_z == want_z) {
                    found = s;
                    break;
                }
            }
            if (found >= 0) {
                if (found != target) {
                    Lod2Chunk tmp = lod2->chunks[target];
                    lod2->chunks[target] = lod2->chunks[found];
                    lod2->chunks[found] = tmp;
                }
            } else {
                lod2->chunks[target].chunk_x = want_x;
                lod2->chunks[target].chunk_z = want_z;
                lod2->chunks[target].state = LOD2_CHUNK_REQUESTED;
            }
        }
    }
    for (int dz = 0; dz < LOD2_CACHE_SIDE; ++dz) {
        for (int dx = 0; dx < LOD2_CACHE_SIDE; ++dx) {
            const int slot = dz * LOD2_CACHE_SIDE + dx;
            Lod2Chunk *chunk = &lod2->chunks[slot];
            if (chunk->state == LOD2_CHUNK_COMPLETE &&
                (chunk->chunk_x != wx + dx || chunk->chunk_z != wz + dz)) {
                chunk->chunk_x = wx + dx;
                chunk->chunk_z = wz + dz;
                chunk->state = LOD2_CHUNK_REQUESTED;
            }
        }
    }
}

#define LOD2_HEIGHT_GRID 64   /* chunk footprint in blocks per axis */

/* Frees the transient height grid, if any. Every path out of GENERATING
   (complete, demote, drop, re-key, destroy) funnels here so a grid can
   never outlive its chunk's flight. */
static void lod2_free_grid(Lod2Chunk *chunk) {
    free(chunk->heights);
    chunk->heights = NULL;
}

/* Starts generating a chunk: clears the occupancy flags and the cursor,
   hoists the chunk's 64x64 heightfield once, and moves it to GENERATING.
   No cell is touched here - the first slice is cheap. section_empty starts
   all-air and each cell only ever clears a bit, so the flags are correct
   the moment the last slice has run; a chunk is never published before
   that.
   Re-allocates the cell array when the prune released it. On allocation
   failure the chunk stays REQUESTED and a later step retries: probes read
   it as haze meanwhile, exactly like any other ungenerated chunk. */
static int lod2_begin_chunk(Lod2 *lod2, Lod2Chunk *chunk) {
    const int base_x = chunk->chunk_x * LOD2_CHUNK_BLOCKS;
    const int base_z = chunk->chunk_z * LOD2_CHUNK_BLOCKS;
    if (!chunk->cells) {
        chunk->cells = (uint8_t *)malloc(LOD2_CHUNK_BYTES);
        if (!chunk->cells) return 0;
    }
    lod2_free_grid(chunk);
    chunk->heights =
        (int *)malloc((size_t)LOD2_HEIGHT_GRID * LOD2_HEIGHT_GRID *
                      sizeof(int));
    if (!chunk->heights) return 0;
    for (int gz = 0; gz < LOD2_HEIGHT_GRID; ++gz) {
        for (int gx = 0; gx < LOD2_HEIGHT_GRID; ++gx) {
            chunk->heights[(size_t)gz * LOD2_HEIGHT_GRID + (size_t)gx] =
                worldgen_surface_height(lod2->config.seed,
                                        lod2->config.generator_version,
                                        base_x + gx, base_z + gz);
        }
    }
    memset(chunk->section_empty, 1, sizeof(chunk->section_empty));
    chunk->slice_next = 0;
    chunk->state = LOD2_CHUNK_GENERATING;
    return 1;
}

/* Advances one chunk by exactly one slice, and returns it to COMPLETE when
   the last slice has run. Deterministic: the slice owns the contiguous cell
   range [slice_next, slice_next + LOD2_SLICE_CELLS) in chunk order
   (cy * 256 + cz * 16 + cx) regardless of the clock, so the same seed and
   the same request order always produce the same bytes. Each cell
   classifies from the hoisted grid (same heights the direct derivation
   evaluates itself), so one slice is 512 fast classifications, not 4096
   oracle derivations. */
static void lod2_advance_chunk(Lod2 *lod2, Lod2Chunk *chunk) {
    const int base_x = chunk->chunk_x * LOD2_CHUNK_BLOCKS;
    const int base_z = chunk->chunk_z * LOD2_CHUNK_BLOCKS;
    const uint32_t seed = lod2->config.seed;
    const uint32_t version = lod2->config.generator_version;
    const int end = chunk->slice_next + LOD2_SLICE_CELLS;
    for (int ordinal = chunk->slice_next; ordinal < end; ++ordinal) {
        const int cy = ordinal / (LOD2_CHUNK_CELLS_X * LOD2_CHUNK_CELLS_Z);
        const int cz =
            (ordinal / LOD2_CHUNK_CELLS_X) % LOD2_CHUNK_CELLS_Z;
        const int cx = ordinal % LOD2_CHUNK_CELLS_X;
        const size_t index = (size_t)ordinal;
        /* Fast corners at the LOD2 cell origin + {0, 3}: the same points
           the direct derivation evaluates, read off the hoisted grid. */
        const int ox0 = cx * LOD2_CELL;
        const int oz0 = cz * LOD2_CELL;
        const int h00 = chunk->heights[(size_t)oz0 * LOD2_HEIGHT_GRID +
                                       (size_t)ox0];
        const int h10 = chunk->heights[(size_t)oz0 * LOD2_HEIGHT_GRID +
                                       (size_t)(ox0 + LOD2_CELL - 1)];
        const int h01 =
            chunk->heights[(size_t)(oz0 + LOD2_CELL - 1) * LOD2_HEIGHT_GRID +
                           (size_t)ox0];
        const int h11 =
            chunk->heights[(size_t)(oz0 + LOD2_CELL - 1) * LOD2_HEIGHT_GRID +
                           (size_t)(ox0 + LOD2_CELL - 1)];
        const uint8_t value = lod2_classify_fast(
            seed, version, base_x + ox0, cy * LOD2_CELL, base_z + oz0, h00,
            h10, h01, h11);
        chunk->cells[index] = value;
        if (value != BLOCK_AIR)
            chunk->section_empty[cy / LOD2_SECTION_CELLS] = 0;
    }
    chunk->slice_next = (uint16_t)end;
    if (chunk->slice_next >= LOD2_CHUNK_CELLS) {
        /* No edit overlay at this level (visual-only, distant): player edits
           happen inside the LOD0 window, far from LOD2 range; the LOD1
           overlay already covers the near edge. Documented limitation, not
           gameplay. */
        lod2_free_grid(chunk);
        chunk->state = LOD2_CHUNK_COMPLETE;
    }
}

int lod2_stream_step(Lod2 *lod2) {
    if (!lod2 || !lod2->window_valid) return 0;
    /* Same self-sync as the window request: suppression always tracks the
       window the renderer walks, on every path that streams. */
    lod2_sync_world_window(lod2);

    /* Priority 1: finish the chunk that is already mid-flight. A mid-flight
       chunk the prune now suppresses is dropped instead: no ray can read
       it, so finishing it would be pure waste. */
    int best = -1;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        if (lod2->chunks[i].state != LOD2_CHUNK_GENERATING) continue;
        if (lod2_chunk_pruned(lod2, lod2->chunks[i].chunk_x,
                              lod2->chunks[i].chunk_z)) {
            lod2->chunks[i].state = LOD2_CHUNK_REQUESTED;
            lod2->chunks[i].slice_next = 0;
            free(lod2->chunks[i].cells);
            lod2->chunks[i].cells = NULL;
            lod2_free_grid(&lod2->chunks[i]);
            continue;
        }
        best = i;
        break;
    }
    if (best >= 0) {
        lod2_advance_chunk(lod2, &lod2->chunks[best]);
        return 1;
    }

    /* Priority 2: start the nearest chunk that has not begun. Suppressed
       (fully-inside-the-resident-window) chunks are never started. */
    int best_distance = 1 << 30;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        const Lod2Chunk *chunk = &lod2->chunks[i];
        if (chunk->state != LOD2_CHUNK_REQUESTED) continue;
        if (lod2_chunk_pruned(lod2, chunk->chunk_x, chunk->chunk_z)) continue;
        const int dx = chunk->chunk_x - lod2->want_x;
        const int dz = chunk->chunk_z - lod2->want_z;
        const int distance = dx * dx + dz * dz;
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    if (best < 0) return 0;
    if (!lod2_begin_chunk(lod2, &lod2->chunks[best])) return 0;
    lod2_advance_chunk(lod2, &lod2->chunks[best]);
    return 1;
}

uint8_t lod2_probe(const Lod2 *lod2, int cell_x, int cell_y, int cell_z,
                   int *section_empty) {
    if (section_empty) *section_empty = 0;
    if (!lod2 || !lod2->window_valid) return LOD2_UNKNOWN;
    if (cell_x < 0 || cell_y < 0 || cell_z < 0) return LOD2_UNKNOWN;
    const int chunk_x = cell_x / LOD2_CHUNK_CELLS_X;
    const int chunk_z = cell_z / LOD2_CHUNK_CELLS_Z;
    if (cell_y / LOD2_CHUNK_CELLS_Y != 0) return LOD2_UNKNOWN;
    const int dx = chunk_x - lod2->window_x;
    const int dz = chunk_z - lod2->window_z;
    if (dx < 0 || dx >= LOD2_CACHE_SIDE || dz < 0 || dz >= LOD2_CACHE_SIDE)
        return LOD2_UNKNOWN;
    const Lod2Chunk *chunk = &lod2->chunks[dz * LOD2_CACHE_SIDE + dx];
    if (chunk->state != LOD2_CHUNK_COMPLETE) return LOD2_UNKNOWN;
    if (section_empty) {
        const int section = cell_y / LOD2_SECTION_CELLS;
        *section_empty = section < LOD2_SECTIONS_Y
                             ? chunk->section_empty[section] != 0
                             : 0;
    }
    const int lx = cell_x % LOD2_CHUNK_CELLS_X;
    const int lz = cell_z % LOD2_CHUNK_CELLS_Z;
    const int ly = cell_y % LOD2_CHUNK_CELLS_Y;
    return chunk->cells[(size_t)ly * (LOD2_CHUNK_CELLS_X * LOD2_CHUNK_CELLS_Z) +
                        (size_t)lz * LOD2_CHUNK_CELLS_X + (size_t)lx];
}

uint8_t lod2_cell(const Lod2 *lod2, int cell_x, int cell_y, int cell_z) {
    return lod2_probe(lod2, cell_x, cell_y, cell_z, NULL);
}

size_t lod2_bytes(const Lod2 *lod2) {
    if (!lod2) return 0;
    return (size_t)LOD2_CACHE_CHUNKS * LOD2_CHUNK_BYTES +
           sizeof(Lod2) + (size_t)LOD2_CACHE_CHUNKS * sizeof(Lod2Chunk);
}

int lod2_ready_chunks(const Lod2 *lod2) {
    if (!lod2) return 0;
    int ready = 0;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i)
        if (lod2->chunks[i].state == LOD2_CHUNK_COMPLETE) ++ready;
    return ready;
}

int lod2_pending_chunks(const Lod2 *lod2) {
    if (!lod2) return 0;
    if (!lod2->window_valid) return 0;
    int pending = 0;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i)
        if (lod2->chunks[i].state == LOD2_CHUNK_REQUESTED &&
            !lod2_chunk_pruned(lod2, lod2->chunks[i].chunk_x,
                               lod2->chunks[i].chunk_z))
            ++pending;
    return pending;
}
