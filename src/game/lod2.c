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
    uint8_t state;              /* 0 = needs generation, 1 = resident */
    uint8_t *cells;             /* [cell_y][cell_z][cell_x] */
    uint8_t section_empty[LOD2_SECTIONS_Y];   /* 1 = whole 16^3-cell section
                                    is air, so a ray may jump across */
} Lod2Chunk;

struct Lod2 {
    Lod2Config config;
    Lod2Chunk chunks[LOD2_CACHE_CHUNKS];
    int window_x, window_z;
    int want_x, want_z;
    int window_valid;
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

uint8_t lod2_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z) {
    if (version != MINENANO_WORLDGEN_VERSION) return BLOCK_AIR;
    if (block_x < 0 || block_x + LOD2_CELL > WORLD_WIDTH || block_z < 0 ||
        block_z + LOD2_CELL > WORLD_DEPTH || block_y < 0 ||
        block_y + LOD2_CELL > WORLD_HEIGHT)
        return BLOCK_AIR;
    /* Eight underlying LOD1 cells (2-block units) via the pure LOD1
       derivation: no resident window, no LOD0 lookup, no disk. Order is
       y*4 + z*2 + x so the mapping is fixed and order-independent. */
    uint8_t sub[8];
    int k = 0;
    for (int dy = 0; dy < LOD2_CELLS_PER_LOD1; ++dy) {
        for (int dz = 0; dz < LOD2_CELLS_PER_LOD1; ++dz) {
            for (int dx = 0; dx < LOD2_CELLS_PER_LOD1; ++dx) {
                sub[k++] = lod1_derive_cell(
                    seed, version, block_x + dx * LOD1_CELL,
                    block_y + dy * LOD1_CELL, block_z + dz * LOD1_CELL);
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
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        lod2->chunks[i].cells = (uint8_t *)malloc(LOD2_CHUNK_BYTES);
        if (!lod2->chunks[i].cells) {
            lod2_destroy(lod2);
            return 0;
        }
        lod2->chunks[i].chunk_x = -1;
        lod2->chunks[i].chunk_z = -1;
        lod2->chunks[i].state = 0;
    }
    *out = lod2;
    return 1;
}

void lod2_destroy(Lod2 *lod2) {
    if (!lod2) return;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) free(lod2->chunks[i].cells);
    free(lod2);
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
        lod2->chunks[i].state = 0;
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
                if (lod2->chunks[s].state == 1 &&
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
                lod2->chunks[target].state = 0;
            }
        }
    }
    for (int dz = 0; dz < LOD2_CACHE_SIDE; ++dz) {
        for (int dx = 0; dx < LOD2_CACHE_SIDE; ++dx) {
            const int slot = dz * LOD2_CACHE_SIDE + dx;
            Lod2Chunk *chunk = &lod2->chunks[slot];
            if (chunk->state == 1 &&
                (chunk->chunk_x != wx + dx || chunk->chunk_z != wz + dz)) {
                chunk->chunk_x = wx + dx;
                chunk->chunk_z = wz + dz;
                chunk->state = 0;
            }
        }
    }
}

static void lod2_generate_chunk(Lod2 *lod2, Lod2Chunk *chunk) {
    const int base_x = chunk->chunk_x * LOD2_CHUNK_BLOCKS;
    const int base_z = chunk->chunk_z * LOD2_CHUNK_BLOCKS;
    memset(chunk->section_empty, 1, sizeof(chunk->section_empty));
    for (int cy = 0; cy < LOD2_CHUNK_CELLS_Y; ++cy) {
        const int block_y = cy * LOD2_CELL;
        for (int cz = 0; cz < LOD2_CHUNK_CELLS_Z; ++cz) {
            const int block_z = base_z + cz * LOD2_CELL;
            for (int cx = 0; cx < LOD2_CHUNK_CELLS_X; ++cx) {
                const int block_x = base_x + cx * LOD2_CELL;
                const size_t index =
                    (size_t)cy * (LOD2_CHUNK_CELLS_X * LOD2_CHUNK_CELLS_Z) +
                    (size_t)cz * LOD2_CHUNK_CELLS_X + (size_t)cx;
                const uint8_t value = lod2_derive_cell(
                    lod2->config.seed, lod2->config.generator_version,
                    block_x, block_y, block_z);
                chunk->cells[index] = value;
                if (value != BLOCK_AIR)
                    chunk->section_empty[cy / LOD2_SECTION_CELLS] = 0;
            }
        }
    }
    /* No edit overlay in the prototype (visual-only, distant): player edits
       happen inside the LOD0 window, far from LOD2 range; the LOD1 overlay
       already covers the near edge. Documented limitation, not gameplay. */
    chunk->state = 1;
}

int lod2_stream_step(Lod2 *lod2) {
    if (!lod2 || !lod2->window_valid) return 0;
    int best = -1;
    int best_distance = 1 << 30;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i) {
        const Lod2Chunk *chunk = &lod2->chunks[i];
        if (chunk->state != 0) continue;
        const int dx = chunk->chunk_x - lod2->want_x;
        const int dz = chunk->chunk_z - lod2->want_z;
        const int distance = dx * dx + dz * dz;
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    if (best < 0) return 0;
    lod2_generate_chunk(lod2, &lod2->chunks[best]);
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
    if (chunk->state != 1) return LOD2_UNKNOWN;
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
        if (lod2->chunks[i].state == 1) ++ready;
    return ready;
}

int lod2_pending_chunks(const Lod2 *lod2) {
    if (!lod2) return 0;
    if (!lod2->window_valid) return 0;
    int pending = 0;
    for (int i = 0; i < LOD2_CACHE_CHUNKS; ++i)
        if (lod2->chunks[i].state == 0) ++pending;
    return pending;
}
