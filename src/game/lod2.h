#ifndef MINENANO_LOD2_H
#define MINENANO_LOD2_H

#include <stddef.h>
#include <stdint.h>

/* Forward declaration only (the cache never dereferences it except through
   world.h, which lod2.c includes): avoids pulling the whole world header
   into every lod2.h consumer for one pointer. */
struct World;

/* LOD2 — distant visual-only aggregation. One cell covers 4x4x4 blocks
 * (= 2x2x2 LOD1 cells = 64 LOD0 voxels).
 *
 * Representation (shipping): a single dominant-material byte per cell.
 * Occupancy is implicit (AIR = empty, skippable); height/silhouette falls
 * out of where solid cells sit in the column (no per-cell height field);
 * water is a material value (WATER), not a side flag.
 *
 * Derivation: LOD2 <- LOD1. Generation aggregates 8 LOD1 cells obtained
 * through the pure lod1_derive_cell(seed, version, coords), never through
 * the resident LOD0 window and never through per-cell LOD0 lookups during
 * traversal. Traversal reads cached LOD2 bytes only.
 *
 * LOD1 is FROZEN (docs/LOD1_FINAL_BASELINE.md): this module never modifies
 * LOD1 state, LOD1 derivation, or any LOD1 renderer mechanism.
 */

#define LOD2_CELL 4                      /* blocks per cell, per axis */
#define LOD2_CELLS_PER_LOD1 2            /* LOD1 cells per axis in one LOD2 */
#define LOD2_CHUNK_CELLS_X 16            /* 64 blocks horizontally */
#define LOD2_CHUNK_CELLS_Z 16
#define LOD2_CHUNK_CELLS_Y 32            /* the full 128-block column */
#define LOD2_CHUNK_BLOCKS (LOD2_CHUNK_CELLS_X * LOD2_CELL)  /* 64 */
#define LOD2_CHUNK_CELLS (LOD2_CHUNK_CELLS_X * LOD2_CHUNK_CELLS_Y * \
                          LOD2_CHUNK_CELLS_Z)               /* 8192 */
#define LOD2_CHUNK_BYTES LOD2_CHUNK_CELLS                   /* 1 byte/cell */

/* Occupancy granularity, in cells. A LOD2 chunk is 16x32x16 cells, so it
   holds exactly 2 stacked 16^3-cell sections. Same jump rule as LOD1, one
   level up: a section whose every cell is air can never stop a ray. */
#define LOD2_SECTION_CELLS 16
#define LOD2_SECTIONS_Y (LOD2_CHUNK_CELLS_Y / LOD2_SECTION_CELLS)   /* 2 */

/* "Not generated yet". Renders as haze — never as air. */
#define LOD2_UNKNOWN 255u

/* Incremental generation (chunk slicing, shipping). One LOD2 chunk is 8192
 * cells x 8 derivations = 65,536 worldgen derivations — a full-frame hitch
 * delivered whole. Sixteen slices of 512 cells bound one step to ~4096
 * derivations, the same unit as an LOD1 slice, so the distant fill never
 * costs more than the frame already pays. The work is FIXED per slice,
 * never a time budget: a slice always covers the same cell range regardless
 * of the clock, so the result is deterministic and reproducible.
 *
 * Contract (mirrors LOD1): a partially generated chunk is NEVER visible.
 * State goes REQUESTED -> GENERATING -> COMPLETE, and only COMPLETE
 * (state 1) is published - lod2_probe / lod2_cell answer LOD2_UNKNOWN
 * (haze, never air) for a chunk that is merely GENERATING. */
#define LOD2_CHUNK_REQUESTED 0u    /* window wants it, no work done yet */
#define LOD2_CHUNK_GENERATING 2u   /* mid-flight: cursor in 1..slice count */
#define LOD2_CHUNK_COMPLETE 1u     /* resident; the only publishable state */

/* Sixteen slices of 512 cells cover the 8192-cell chunk exactly, so every
   slice carries the same work. */
#define LOD2_SLICE_COUNT 16
#define LOD2_SLICE_CELLS (LOD2_CHUNK_CELLS / LOD2_SLICE_COUNT)  /* 512 */

/* Cache side in LOD2 chunks. 7x7 of 64-block chunks covers 448x448 blocks,
   past the LOD1 224x224 box, for 49 x 8192 = 401,408 bytes (~392 KiB). */
#define LOD2_CACHE_SIDE 7
#define LOD2_CACHE_CHUNKS (LOD2_CACHE_SIDE * LOD2_CACHE_SIDE)

/* Bounded work per distant ray, in 4-block cells. Straight through the
   112-cell cache box needs up to 3*112 = 336 steps; 384 finishes every ray
   that stays inside naturally while capping the rest into haze. */
#define LOD2_MAX_STEPS 384

typedef struct Lod2 Lod2;

typedef struct {
    uint32_t seed;
    uint32_t generator_version;
} Lod2Config;

int lod2_create(const Lod2Config *config, Lod2 **out);
void lod2_destroy(Lod2 *lod2);
/* Re-keys generation and drops every resident cell. Caller re-requests. */
void lod2_set_seed(Lod2 *lod2, uint32_t seed);

/* Centres the LOD2 cache window on a world position, nearest-first queue. */
void lod2_request_window(Lod2 *lod2, int center_block_x, int center_block_z);

/* One bounded unit of work: advances one slice of the nearest pending chunk,
   or resumes the mid-flight one. Returns 1 when it did work, 0 when idle.
   Never sleeps, never blocks on I/O. */
int lod2_stream_step(Lod2 *lod2);

/* Window suppression (shipping): a chunk fully inside the detailed window is
   covered by LOD0/LOD1 and is never generated — the same rule as LOD1's
   prune, one level up (a 64-block chunk inside the 80-block window). Needs
   the attached world window; without it nothing is suppressed. */
void lod2_attach_world(Lod2 *lod2, struct World *world);
void lod2_set_world_window(Lod2 *lod2, int origin_chunk_x, int origin_chunk_z);
void lod2_set_prune_enabled(Lod2 *lod2, int enabled);
int lod2_prune_enabled(const Lod2 *lod2);
int lod2_pruned_chunks(const Lod2 *lod2);

/* 1 when (cell_x, cell_z) sits inside the cache window (regardless of
   residency): the renderer tells a streaming gap (haze, fills soon) from
   open water past the window (LOD3 takes over) with this. */
int lod2_cell_in_window(const Lod2 *lod2, int cell_x, int cell_z);

/* Aggregated block id of a 4x4x4 cell, or LOD2_UNKNOWN when not resident. */
uint8_t lod2_cell(const Lod2 *lod2, int cell_x, int cell_y, int cell_z);

/* Cell value plus section occupancy from a single chunk lookup.
   `*section_empty` is 1 only when resident and entirely air (returned value
   is then BLOCK_AIR by construction). LOD2_UNKNOWN when not resident. */
uint8_t lod2_probe(const Lod2 *lod2, int cell_x, int cell_y, int cell_z,
                   int *section_empty);

/* Pure aggregation of 8 LOD1 cell values (order: y*4 + z*2 + x) into one
   LOD2 value. Deterministic tie-break: lowest id wins. No RNG, no time. */
uint8_t lod2_derive_from_lod1(const uint8_t cells[8]);

/* Pure, deterministic derivation for one cell, keyed by the block coordinate
   of the cell's low corner. No cache, no disk, no per-block oracle: height
   rules only (stone/air/water/solid band), so one cell costs four surface
   heights and a classify instead of 64 oracle derivations. The oracle
   fidelity (trees, structures) buys pixels the fog saturates anyway; only
   the solid/air silhouette can ever show, and it is identical. */
uint8_t lod2_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z);

/* LOD3/LOD4 — pure derivation only, no cache. One LOD3 cell covers 8x8x8
 * blocks (= 2x2x2 LOD2 cells, dense majority); one LOD4 cell covers
 * 16x16x16 (= 8 sparse LOD2 corners — at that range every pixel is fog
 * anyway, so corners carry the vote and the cost stays one LOD3 cell's).
 *
 * Why no cache: a cached level needs its own streaming, and LOD3-from-LOD1
 * costs 64 derivations per cell (8x LOD2's chunk price) — unstreamable in
 * bounded slices. Pure sampling pays per ray instead, and the fog cap
 * admits only climbing rays past the LOD2 window, so the traffic is
 * measured in single rays (see Lod34Stats), never in frames. Same
 * aggregation contract as LOD2 (solids beat water, lowest id breaks ties,
 * gaps ignored, all-gap reads AIR), so a level never invents terrain. */
#define LOD3_CELL 8
#define LOD4_CELL 16
#define LOD3_MAX_STEPS 64   /* 64 x 8-block cells past the LOD2 window */
#define LOD4_MAX_STEPS 16   /* 16 x 16-block cells past LOD3, then haze */
uint8_t lod3_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z);
uint8_t lod4_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z);

/* Accounting for the memory budget. */
size_t lod2_bytes(const Lod2 *lod2);
int lod2_ready_chunks(const Lod2 *lod2);
int lod2_pending_chunks(const Lod2 *lod2);

#endif
