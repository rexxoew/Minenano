#include "lod.h"
#include "game.h"
#include "world.h"
#include "worldgen.h"

#include <stdlib.h>
#include <string.h>

/* One resident LOD1 chunk: 16x16 cells horizontally (32x32 blocks) and the
   full 128-block column, so a chunk never needs vertical neighbours. */
typedef struct {
    int32_t chunk_x, chunk_z;   /* LOD1 chunk coordinates (32-block units) */
    uint8_t state;              /* 0 = needs generation, 1 = resident */
    uint8_t *cells;             /* [cell_y][cell_z][cell_x] */
    uint8_t section_empty[LOD1_SECTIONS_Y];   /* 1 = the whole 16^3-cell
                                   section is air, so a ray may jump across */
} LodChunk;

/* One recorded correction: the cell's low corner and the value the live world
   says it holds. */
typedef struct {
    int32_t cell_x, cell_y, cell_z;
    uint8_t value;
} LodEdit;

struct Lod {
    LodConfig config;
    LodChunk chunks[LOD1_CACHE_CHUNKS];
    int window_x, window_z;     /* window origin in LOD1 chunk coordinates */
    int want_x, want_z;         /* requested centre, for nearest-first order */
    int window_valid;
    LodEdit edits[LOD1_EDIT_LIMIT];
    int edit_count;
    int edit_ring;              /* replacement cursor once the table is full */
};

/* ------------------------------------------------------------------------- */
/* Derivation: seed + coordinates only                                       */
/* ------------------------------------------------------------------------- */

/* Visible-surface priority for tie-breaks. Counting alone picks the smallest
   block id on ties (grass 1 beats everything), which paints distant snowy
   biomes green (snow 80 loses to grass 1), beaches green (sand 7 loses),
   trees as bare trunks (wood 4 beats leaves 5) and shorelines as sand
   (sand 7 beats water 8). Beta 1.7.3's horizon reads by cover: snow, grass,
   sand, canopy, timber, water, then rock/soil. Count still decides (3 dirt
   beats 1 grass), priority only breaks ties. */
static int lod_visible_priority(uint8_t id) {
    switch (id) {
    case BLOCK_SNOW_BLOCK:
    case BLOCK_SNOW_LAYER:
    case BLOCK_ICE: return 100;
    case BLOCK_GRASS: return 90;
    case BLOCK_SAND: return 85;
    case BLOCK_LEAVES:
    case BLOCK_BIRCH_LEAVES:
    case BLOCK_SPRUCE_LEAVES: return 80;
    case BLOCK_WOOD:
    case BLOCK_BIRCH_WOOD:
    case BLOCK_SPRUCE_WOOD: return 75;
    case BLOCK_WATER:
    case BLOCK_FLOWING_WATER: return 70;
    case BLOCK_SANDSTONE:
    case BLOCK_GRAVEL:
    case BLOCK_CLAY: return 60;
    case BLOCK_STONE:
    case BLOCK_COBBLESTONE:
    case BLOCK_MOSSY_COBBLESTONE: return 50;
    case BLOCK_DIRT:
    case BLOCK_FARMLAND: return 40;
    case BLOCK_TALL_GRASS:
    case BLOCK_DANDELION:
    case BLOCK_ROSE:
    case BLOCK_SUGAR_CANE:
    case BLOCK_CACTUS:
    case BLOCK_PUMPKIN: return 30;
    default: return 10;   /* ores, technical, underground: never win ties */
    }
}

/* The cell's visible top layer, which is what a distant viewer actually sees.
   Counting every block equally would let four dirt blocks under two grass
   blocks paint the surface as dirt, so the upper layer is consulted first and
   the lower layer is only a fallback when the upper one is entirely air. */
static uint8_t dominant_of_layer(uint32_t seed, uint32_t version, int bx,
                                  int by, int bz) {
    uint8_t counts[BLOCK_COUNT];
    memset(counts, 0, sizeof(counts));
    for (int dz = 0; dz < LOD1_CELL; ++dz) {
        for (int dx = 0; dx < LOD1_CELL; ++dx) {
            uint8_t block = BLOCK_AIR;
            if (worldgen_block_at(seed, version, bx + dx, by, bz + dz,
                                   &block) == WORLDGEN_OK &&
                 block < BLOCK_COUNT)
                 ++counts[block];
        }
    }
    uint8_t best = BLOCK_AIR;
    uint8_t best_count = 0;
    int best_prio = -1;
    for (int id = 1; id < BLOCK_COUNT; ++id) {
        if (counts[id] > best_count ||
            (counts[id] == best_count && counts[id] > 0 &&
             lod_visible_priority((uint8_t)id) > best_prio)) {
            best_count = counts[id];
            best = (uint8_t)id;
            best_prio = lod_visible_priority((uint8_t)id);
        }
    }
    return best;
}

/* The body of the derivation once the four surface heights are known. Split
   out so `generate_chunk` can hoist the heights out of its y loop: the heights
   are a function of (x, z) alone, and a chunk stacks 64 cells on each (x, z),
   so the naive call pattern recomputed every one of them 64 times. The
   arithmetic, the branches and the writes below are exactly the ones the
   single-cell entry point always used — the same integers feed the same
   comparisons, so the output is byte-identical by construction. */
static uint8_t derive_cell_from_heights(uint32_t seed, uint32_t version,
                                        int block_x, int block_y, int block_z,
                                        int h00, int h10, int h01, int h11) {
    if (version != MINENANO_WORLDGEN_VERSION) return BLOCK_AIR;
    if (block_x < 0 || block_x + LOD1_CELL > WORLD_WIDTH || block_z < 0 ||
        block_z + LOD1_CELL > WORLD_DEPTH || block_y < 0 ||
        block_y + LOD1_CELL > WORLD_HEIGHT)
        return BLOCK_AIR;
    if (h00 < 0 || h10 < 0 || h01 < 0 || h11 < 0) return BLOCK_AIR;
    int hmin = h00, hmax = h00;
    if (h10 < hmin) hmin = h10;
    if (h10 > hmax) hmax = h10;
    if (h01 < hmin) hmin = h01;
    if (h01 > hmax) hmax = h01;
    if (h11 < hmin) hmin = h11;
    if (h11 > hmax) hmax = h11;

    /* Entirely below the surface: stone. Caves are deliberately not resolved
       at this level — they are invisible from outside and resolving them
       would cost the full oracle on every underground cell, which is most of
       the world. */
    if (block_y + LOD1_CELL - 1 < hmin) return BLOCK_STONE;

    /* Entirely above the surface: check for canopy or water.
       Trees can reach up to hmax + 8. Above that, it is always air. */
    if (block_y > hmax + 8) return BLOCK_AIR;

    /* Fully submerged water above the sea bed. */
    if (block_y > hmax && block_y + LOD1_CELL - 1 <= WORLD_SEA_LEVEL)
        return BLOCK_WATER;

    /* Straddles the surface or falls within the tree canopy range: ask the
       real generator, so trees, structures, beaches and biome surfaces all
       survive into the distant silhouette. */
    const uint8_t upper =
        dominant_of_layer(seed, version, block_x, block_y + 1, block_z);
    if (upper != BLOCK_AIR) return upper;
    return dominant_of_layer(seed, version, block_x, block_y, block_z);
}

uint8_t lod1_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z) {
    if (version != MINENANO_WORLDGEN_VERSION) return BLOCK_AIR;

    /* Four surface heights settle the two cases that cover almost every cell
       without paying for the per-block oracle at all. */
    const int h00 = worldgen_surface_height(seed, version, block_x, block_z);
    const int h10 =
        worldgen_surface_height(seed, version, block_x + 1, block_z);
    const int h01 =
        worldgen_surface_height(seed, version, block_x, block_z + 1);
    const int h11 =
        worldgen_surface_height(seed, version, block_x + 1, block_z + 1);
    return derive_cell_from_heights(seed, version, block_x, block_y, block_z,
                                    h00, h10, h01, h11);
}

/* ------------------------------------------------------------------------- */
/* Cache                                                                     */
/* ------------------------------------------------------------------------- */

int lod_create(const LodConfig *config, Lod **out) {
    if (!config || !out) return 0;
    Lod *lod = (Lod *)calloc(1, sizeof(Lod));
    if (!lod) return 0;
    lod->config = *config;
    lod->window_x = -1;
    lod->window_z = -1;
    for (int i = 0; i < LOD1_CACHE_CHUNKS; ++i) {
        lod->chunks[i].cells = (uint8_t *)malloc(LOD1_CHUNK_BYTES);
        if (!lod->chunks[i].cells) {
            lod_destroy(lod);
            return 0;
        }
        lod->chunks[i].chunk_x = -1;
        lod->chunks[i].chunk_z = -1;
        lod->chunks[i].state = 0;
    }
    *out = lod;
    return 1;
}

void lod_destroy(Lod *lod) {
    if (!lod) return;
    for (int i = 0; i < LOD1_CACHE_CHUNKS; ++i) free(lod->chunks[i].cells);
    free(lod);
}

void lod_set_seed(Lod *lod, uint32_t seed) {
    if (!lod) return;
    lod->config.seed = seed;
    lod->window_valid = 0;
    lod->window_x = -1;
    lod->window_z = -1;
    /* A new seed means new terrain: corrections to the old terrain are void. */
    lod->edit_count = 0;
    lod->edit_ring = 0;
    for (int i = 0; i < LOD1_CACHE_CHUNKS; ++i) {
        lod->chunks[i].chunk_x = -1;
        lod->chunks[i].chunk_z = -1;
        lod->chunks[i].state = 0;
    }
}

static int clamp_origin(int origin, int chunks_total) {
    const int max_origin = chunks_total - LOD1_CACHE_SIDE;
    if (max_origin <= 0) return 0;
    if (origin < 0) return 0;
    if (origin > max_origin) return max_origin;
    return origin;
}

void lod_request_window(Lod *lod, int center_block_x, int center_block_z) {
    if (!lod) return;
    const int chunks_x = WORLD_WIDTH / LOD1_CHUNK_BLOCKS;
    const int chunks_z = WORLD_DEPTH / LOD1_CHUNK_BLOCKS;
    int cx = center_block_x / LOD1_CHUNK_BLOCKS;
    int cz = center_block_z / LOD1_CHUNK_BLOCKS;
    if (cx < 0) cx = 0;
    if (cz < 0) cz = 0;
    if (cx >= chunks_x) cx = chunks_x - 1;
    if (cz >= chunks_z) cz = chunks_z - 1;
    /* Re-centre only once the player leaves the inner window. Shifting the
       origin invalidates every slot, so doing it on a one-chunk step would
       throw away the whole horizon for nothing. */
    if (lod->window_valid) {
        const int inner_min = 1;
        const int inner_max = LOD1_CACHE_SIDE - 2;
        if (cx - lod->window_x >= inner_min && cx - lod->window_x <= inner_max &&
            cz - lod->window_z >= inner_min &&
            cz - lod->window_z <= inner_max) {
            lod->want_x = cx;
            lod->want_z = cz;
            return;
        }
    }
    lod->want_x = cx;
    lod->want_z = cz;
    const int wx = clamp_origin(cx - LOD1_CACHE_SIDE / 2, chunks_x);
    const int wz = clamp_origin(cz - LOD1_CACHE_SIDE / 2, chunks_z);
    if (lod->window_valid && wx == lod->window_x && wz == lod->window_z)
        return;
    lod->window_x = wx;
    lod->window_z = wz;
    lod->window_valid = 1;
    /* Sliding window: probes index slots positionally (chunk minus
       origin), so kept chunks move to their new positional slot and only
       uncovered coordinates go stale. A shift re-generates the entering
       edge instead of all 49 chunks. The edit overlay is keyed by global
       cell coordinates and re-applies on generation either way. */
    for (int dz = 0; dz < LOD1_CACHE_SIDE; ++dz) {
        for (int dx = 0; dx < LOD1_CACHE_SIDE; ++dx) {
            const int target = dz * LOD1_CACHE_SIDE + dx;
            const int want_x = wx + dx, want_z = wz + dz;
            int found = -1;
            for (int s = 0; s < LOD1_CACHE_CHUNKS; ++s) {
                if (lod->chunks[s].state == 1 &&
                    lod->chunks[s].chunk_x == want_x &&
                    lod->chunks[s].chunk_z == want_z) {
                    found = s;
                    break;
                }
            }
            if (found >= 0) {
                if (found != target) {
                    LodChunk tmp = lod->chunks[target];
                    lod->chunks[target] = lod->chunks[found];
                    lod->chunks[found] = tmp;
                }
            } else {
                lod->chunks[target].chunk_x = want_x;
                lod->chunks[target].chunk_z = want_z;
                lod->chunks[target].state = 0;
            }
        }
    }
    for (int dz = 0; dz < LOD1_CACHE_SIDE; ++dz) {
        for (int dx = 0; dx < LOD1_CACHE_SIDE; ++dx) {
            const int slot = dz * LOD1_CACHE_SIDE + dx;
            LodChunk *chunk = &lod->chunks[slot];
            if (chunk->state == 1 &&
                (chunk->chunk_x != wx + dx || chunk->chunk_z != wz + dz)) {
                chunk->chunk_x = wx + dx;
                chunk->chunk_z = wz + dz;
                chunk->state = 0;
            }
        }
    }
}

static void generate_chunk(Lod *lod, LodChunk *chunk) {
    const int base_x = chunk->chunk_x * LOD1_CHUNK_BLOCKS;
    const int base_z = chunk->chunk_z * LOD1_CHUNK_BLOCKS;
    const uint32_t seed = lod->config.seed;
    const uint32_t version = lod->config.generator_version;
    memset(chunk->section_empty, 1, sizeof(chunk->section_empty));
    /* (x, z) outside, y inside. The four surface heights the derivation needs
       depend only on (x, z), so with y on the outside of the loop they were
       recomputed for all 64 stacked cells of every column: 16 x 16 x 64 x 4 =
       65,536 worldgen_surface_height calls per chunk where the derivation
       actually needs 16 x 16 x 4 = 1,024. Hoisting them to the (x, z) loop
       removes 64,512 calls per chunk — measured at roughly half the cost of a
       whole LOD1 window fill, and a window fill is the burst that stalls the
       frame every time the player walks far enough to shift the horizon.
       Every cell still lands in the same slot with the same value, so the
       chunk bytes are unchanged; only the order the slots are written moves. */
    for (int cz = 0; cz < LOD1_CHUNK_CELLS_Z; ++cz) {
        for (int cx = 0; cx < LOD1_CHUNK_CELLS_X; ++cx) {
            const int block_x = base_x + cx * LOD1_CELL;
            const int block_z = base_z + cz * LOD1_CELL;
            const int h00 =
                worldgen_surface_height(seed, version, block_x, block_z);
            const int h10 =
                worldgen_surface_height(seed, version, block_x + 1, block_z);
            const int h01 =
                worldgen_surface_height(seed, version, block_x, block_z + 1);
            const int h11 =
                worldgen_surface_height(seed, version, block_x + 1,
                                        block_z + 1);
            for (int cy = 0; cy < LOD1_CHUNK_CELLS_Y; ++cy) {
                const int block_y = cy * LOD1_CELL;
                const size_t index =
                    (size_t)cy * (LOD1_CHUNK_CELLS_X * LOD1_CHUNK_CELLS_Z) +
                    (size_t)cz * LOD1_CHUNK_CELLS_X + (size_t)cx;
                const uint8_t value = derive_cell_from_heights(
                    seed, version, block_x, block_y, block_z, h00, h10, h01,
                    h11);
                chunk->cells[index] = value;
                if (value != BLOCK_AIR)
                    chunk->section_empty[cy / LOD1_SECTION_CELLS] = 0;
            }
        }
    }
    /* Re-apply recorded corrections. A window shift regenerates every slot from
       the seed, so without this a player's edit near the window edge would be
       silently reverted the next time the window moved. */
    for (int i = 0; i < lod->edit_count; ++i) {
        const LodEdit *edit = &lod->edits[i];
        if (edit->cell_x / LOD1_CHUNK_CELLS_X != chunk->chunk_x ||
            edit->cell_z / LOD1_CHUNK_CELLS_Z != chunk->chunk_z)
            continue;
        const int ly = edit->cell_y % LOD1_CHUNK_CELLS_Y;
        const int lz = edit->cell_z % LOD1_CHUNK_CELLS_Z;
        const int lx = edit->cell_x % LOD1_CHUNK_CELLS_X;
        chunk->cells[(size_t)ly * (LOD1_CHUNK_CELLS_X * LOD1_CHUNK_CELLS_Z) +
                     (size_t)lz * LOD1_CHUNK_CELLS_X + (size_t)lx] =
            edit->value;
        if (edit->value != BLOCK_AIR)
            chunk->section_empty[edit->cell_y / LOD1_SECTION_CELLS] = 0;
    }
    chunk->state = 1;
}

int lod_stream_step(Lod *lod) {
    if (!lod || !lod->window_valid) return 0;
    int best = -1;
    int best_distance = 1 << 30;
    for (int i = 0; i < LOD1_CACHE_CHUNKS; ++i) {
        const LodChunk *chunk = &lod->chunks[i];
        if (chunk->state != 0) continue;
        const int dx = chunk->chunk_x - lod->want_x;
        const int dz = chunk->chunk_z - lod->want_z;
        const int distance = dx * dx + dz * dz;
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    if (best < 0) return 0;
    generate_chunk(lod, &lod->chunks[best]);
    return 1;
}

uint8_t lod1_probe(const Lod *lod, int cell_x, int cell_y, int cell_z,
                   int *section_empty) {
    if (section_empty) *section_empty = 0;
    if (!lod || !lod->window_valid) return LOD1_UNKNOWN;
    if (cell_x < 0 || cell_y < 0 || cell_z < 0) return LOD1_UNKNOWN;
    const int chunk_x = cell_x / LOD1_CHUNK_CELLS_X;
    const int chunk_z = cell_z / LOD1_CHUNK_CELLS_Z;
    if (cell_y / LOD1_CHUNK_CELLS_Y != 0) return LOD1_UNKNOWN;
    const int dx = chunk_x - lod->window_x;
    const int dz = chunk_z - lod->window_z;
    if (dx < 0 || dx >= LOD1_CACHE_SIDE || dz < 0 || dz >= LOD1_CACHE_SIDE)
        return LOD1_UNKNOWN;
    const LodChunk *chunk = &lod->chunks[dz * LOD1_CACHE_SIDE + dx];
    if (chunk->state != 1) return LOD1_UNKNOWN;
    if (section_empty) {
        const int section = cell_y / LOD1_SECTION_CELLS;
        *section_empty = section < LOD1_SECTIONS_Y
                             ? chunk->section_empty[section] != 0
                             : 0;
    }
    const int lx = cell_x % LOD1_CHUNK_CELLS_X;
    const int lz = cell_z % LOD1_CHUNK_CELLS_Z;
    const int ly = cell_y % LOD1_CHUNK_CELLS_Y;
    return chunk->cells[(size_t)ly * (LOD1_CHUNK_CELLS_X * LOD1_CHUNK_CELLS_Z) +
                        (size_t)lz * LOD1_CHUNK_CELLS_X + (size_t)lx];
}

uint8_t lod1_cell(const Lod *lod, int cell_x, int cell_y, int cell_z) {
    return lod1_probe(lod, cell_x, cell_y, cell_z, NULL);
}

/* ---- Direct chunk view ------------------------------------------------- */

const uint8_t *lod1_chunk_view(const Lod *lod, int chunk_x, int chunk_z,
                               const uint8_t **sections_out) {
    if (sections_out) *sections_out = NULL;
    if (!lod || !lod->window_valid) return NULL;
    const int dx = chunk_x - lod->window_x;
    const int dz = chunk_z - lod->window_z;
    if (dx < 0 || dx >= LOD1_CACHE_SIDE || dz < 0 || dz >= LOD1_CACHE_SIDE)
        return NULL;
    const LodChunk *chunk = &lod->chunks[dz * LOD1_CACHE_SIDE + dx];
    if (chunk->state != 1) return NULL;
    if (sections_out) *sections_out = chunk->section_empty;
    return chunk->cells;
}

/* ------------------------------------------------------------------------- */
/* Player edits                                                              */
/* ------------------------------------------------------------------------- */

/* The layer-priority dominance rule, reading blocks from a caller-supplied
   source instead of the generator. It mirrors the straddling branch of
   lod1_derive_cell exactly, so a corrected cell and its unedited neighbours are
   aggregated the same way and cannot disagree about how a cell is summarised.
   The seed path's "entirely below the surface -> stone" shortcut is *not*
   reproduced here: it is a speed optimisation that assumes unedited terrain,
   and the whole point of this path is that the terrain was edited. Cells where
   the two differ are below the surface and hidden behind it; the visible cells
   straddle the surface and take this same rule on both paths. */
static uint8_t dominant_layer_from(Lod1BlockFn read, void *context, int bx,
                                    int by, int bz) {
    uint8_t counts[BLOCK_COUNT];
    memset(counts, 0, sizeof(counts));
    for (int dz = 0; dz < LOD1_CELL; ++dz) {
        for (int dx = 0; dx < LOD1_CELL; ++dx) {
            const uint8_t block = read(context, bx + dx, by, bz + dz);
            if (block < BLOCK_COUNT) ++counts[block];
        }
    }
    uint8_t best = BLOCK_AIR;
    uint8_t best_count = 0;
    int best_prio = -1;
    for (int id = 1; id < BLOCK_COUNT; ++id) {
        if (counts[id] > best_count ||
            (counts[id] == best_count && counts[id] > 0 &&
             lod_visible_priority((uint8_t)id) > best_prio)) {
            best_count = counts[id];
            best = (uint8_t)id;
            best_prio = lod_visible_priority((uint8_t)id);
        }
    }
    return best;
}

static uint8_t cell_from_reader(Lod1BlockFn read, void *context, int block_x,
                                int block_y, int block_z) {
    /* Same order as the straddling branch of lod1_derive_cell: the cell spans
       block_y and block_y + 1, so the upper layer is one block up, not one cell
       up. Reading the wrong layer summarises a cell the caller never asked
       about. */
    const uint8_t upper = dominant_layer_from(read, context, block_x,
                                              block_y + 1, block_z);
    if (upper != BLOCK_AIR) return upper;
    return dominant_layer_from(read, context, block_x, block_y, block_z);
}

/* Writes one cell into the resident chunk, if there is one. A cell becoming air
   only ever clears nothing: the section flag is set from a full scan at
   generation and cleared on the first non-air write, and re-deriving it here
   would cost a full section scan per edit for a case that cannot arise (an
   edited cell is at most two blocks, so the section it sits in was not all air
   unless it already was). */
static void store_cell(Lod *lod, int cell_x, int cell_y, int cell_z,
                       uint8_t value) {
    if (!lod->window_valid) return;
    if (cell_y < 0 || cell_y / LOD1_CHUNK_CELLS_Y != 0) return;
    const int chunk_x = cell_x / LOD1_CHUNK_CELLS_X;
    const int chunk_z = cell_z / LOD1_CHUNK_CELLS_Z;
    const int dx = chunk_x - lod->window_x;
    const int dz = chunk_z - lod->window_z;
    if (dx < 0 || dx >= LOD1_CACHE_SIDE || dz < 0 || dz >= LOD1_CACHE_SIDE)
        return;
    LodChunk *chunk = &lod->chunks[dz * LOD1_CACHE_SIDE + dx];
    if (chunk->state != 1) return;
    const int lx = cell_x % LOD1_CHUNK_CELLS_X;
    const int lz = cell_z % LOD1_CHUNK_CELLS_Z;
    const int ly = cell_y % LOD1_CHUNK_CELLS_Y;
    chunk->cells[(size_t)ly * (LOD1_CHUNK_CELLS_X * LOD1_CHUNK_CELLS_Z) +
                 (size_t)lz * LOD1_CHUNK_CELLS_X + (size_t)lx] = value;
    if (value != BLOCK_AIR)
        chunk->section_empty[cell_y / LOD1_SECTION_CELLS] = 0;
}

int lod1_apply_edit(Lod *lod, Lod1BlockFn read, void *context, int block_x,
                    int block_y, int block_z) {
    if (!lod || !read) return 0;
    if (block_x < 0 || block_y < 0 || block_z < 0) return 0;
    if (block_x >= WORLD_WIDTH || block_z >= WORLD_DEPTH ||
        block_y >= WORLD_HEIGHT)
        return 0;
    /* Cell coordinates, not block coordinates. Everything downstream — the
       overlay table, the chunk lookup, the local indices — is in cells, so the
       conversion happens once, here. Mixing the two silently indexes the wrong
       chunk and the correction lands nowhere. */
    const int cell_x = block_x / LOD1_CELL;
    const int cell_y = block_y / LOD1_CELL;
    const int cell_z = block_z / LOD1_CELL;
    const uint8_t value = cell_from_reader(read, context, cell_x * LOD1_CELL,
                                           cell_y * LOD1_CELL,
                                           cell_z * LOD1_CELL);

    int slot = -1;
    for (int i = 0; i < lod->edit_count; ++i) {
        if (lod->edits[i].cell_x == cell_x && lod->edits[i].cell_y == cell_y &&
            lod->edits[i].cell_z == cell_z) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        if (lod->edit_count < LOD1_EDIT_LIMIT) {
            slot = lod->edit_count++;
        } else {
            /* Full: drop the oldest correction, not the newest edit. */
            slot = lod->edit_ring;
            lod->edit_ring = (lod->edit_ring + 1) % LOD1_EDIT_LIMIT;
        }
    }
    lod->edits[slot].cell_x = cell_x;
    lod->edits[slot].cell_y = cell_y;
    lod->edits[slot].cell_z = cell_z;
    lod->edits[slot].value = value;
    store_cell(lod, cell_x, cell_y, cell_z, value);
    return 1;
}

int lod1_edit_count(const Lod *lod) { return lod ? lod->edit_count : 0; }

size_t lod_bytes(const Lod *lod) {
    if (!lod) return 0;
    return (size_t)LOD1_CACHE_CHUNKS * LOD1_CHUNK_BYTES +
           sizeof(Lod) + (size_t)LOD1_CACHE_CHUNKS * sizeof(LodChunk);
}

int lod_ready_chunks(const Lod *lod) {
    if (!lod) return 0;
    int ready = 0;
    for (int i = 0; i < LOD1_CACHE_CHUNKS; ++i)
        if (lod->chunks[i].state == 1) ++ready;
    return ready;
}

int lod_pending_chunks(const Lod *lod) {
    if (!lod) return 0;
    /* "Wanted but not generated". Before the first window request nothing is
       wanted, so this is 0 even though every slot is ungenerated — otherwise it
       would report 49 pending chunks while `lod_stream_step` correctly did
       nothing, and the two would disagree about the same state. */
    if (!lod->window_valid) return 0;
    int pending = 0;
    for (int i = 0; i < LOD1_CACHE_CHUNKS; ++i)
        if (lod->chunks[i].state == 0) ++pending;
    return pending;
}
