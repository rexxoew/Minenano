#ifndef MINENANO_LOD_H
#define MINENANO_LOD_H

#include <stddef.h>
#include <stdint.h>

/* Forward declaration only (the cache never dereferences it except through
   world.h, which lod.c includes): avoids pulling the whole world header
   into every lod.h consumer for one pointer. */
struct World;

/* LOD1 — the coarsest representation that still keeps 3D shape. One cell
   covers 2x2x2 blocks.
 *
 * The defining rule: cells are generated from the world seed and global
 * coordinates ALONE, never by downsampling a resident detailed chunk. The
 * detailed 5x5 window is exactly the thing that cannot grow (about 1.6 MiB for
 * 80x80 blocks), so an LOD derived from it would add nothing and could never
 * extend the horizon. Keeping the generator independent is what lets the
 * distant view reach past the window at a fraction of the memory. */

#define LOD1_CELL 2                     /* blocks per cell, per axis */
#define LOD1_CHUNK_CELLS_X 16           /* 32 blocks horizontally */
#define LOD1_CHUNK_CELLS_Z 16
#define LOD1_CHUNK_CELLS_Y 64           /* the full 128-block column */
#define LOD1_CHUNK_BLOCKS (LOD1_CHUNK_CELLS_X * LOD1_CELL)  /* 32 */
#define LOD1_CHUNK_CELLS (LOD1_CHUNK_CELLS_X * LOD1_CHUNK_CELLS_Y * \
                          LOD1_CHUNK_CELLS_Z)                /* 16384 */
#define LOD1_CHUNK_BYTES LOD1_CHUNK_CELLS                    /* 1 byte/cell */

/* Occupancy granularity, in cells. A LOD1 chunk is 16x64x16 cells, so it holds
   exactly 4 stacked 16^3-cell sections. A section whose every cell is air can
   never stop a ray, so the distant DDA may jump straight to its exit — the
   same rule the detailed walk already applies to 16^3 block sections, one
   level up. Chunks are generated once and never edited in place (a LOD1 cell
   is a pure function of the seed), so the flag can never go stale the way a
   resident block section can; it is still derived conservatively, only ever
   set when the whole section is air. */
#define LOD1_SECTION_CELLS 16
#define LOD1_SECTIONS_Y (LOD1_CHUNK_CELLS_Y / LOD1_SECTION_CELLS)   /* 4 */

/* "Not generated yet". Must render as haze — never as air, or the horizon
   would open a hole wherever the cache has not caught up. */
#define LOD1_UNKNOWN 255u

/* Cache side in LOD chunks. 7x7 covers 224x224 blocks, comfortably past the
   FAR preset's 96-block fog while staying well inside the RAM budget. */
#define LOD1_CACHE_SIDE 7
#define LOD1_CACHE_CHUNKS (LOD1_CACHE_SIDE * LOD1_CACHE_SIDE)

/* ------------------------------------------------------------------------- */
/* Incremental generation (chunk slicing)                                    */
/* ------------------------------------------------------------------------- */
/* A whole LOD1 chunk is one unit of work today, and one unit is expensive:
 * the straddle branch (1.8% of the cells) calls the generator oracle and eats
 * 98% of the cost, so a single chunk measures 16-70 ms host and 4-13x that on
 * the Nano (docs/LOD1_STREAM_AUDIT.md). Delivered up to 5 chunks per frame
 * (MAX_SUBSTEPS), that is the periodic freeze felt while walking.
 *
 * Slicing divides a chunk into SLICE_COUNT fixed, equal groups of (cx, cz)
 * columns, one group per call. The unit is chosen from measurement, not taste:
 * per-column straddle counts are 5-6 in every chunk sampled across four
 * terrain types (max/mean 1.16-1.18x), and the four `worldgen_surface_height`
 * calls the derivation hoists per column are already charged once per column -
 * so a contiguous column group divides the real cost evenly (4 slices 1.03x,
 * 8 slices 1.04x, 16 slices 1.09x worst/mean) and re-processes nothing.
 *
 * The work is FIXED per slice, never a time budget: a slice always covers the
 * same 256/SLICE_COUNT columns regardless of the clock, so the result is
 * deterministic and reproducible (§8 of the task: start fixed, do not adapt).
 *
 * Memory: the cells array is already preallocated per slot in lod_create, and
 * a slice writes into it in place; the only added state is one cursor in the
 * chunk. No allocation, no copy, no growth with the slice count.
 *
 * Contract: a partially generated chunk is NEVER visible. State goes
 * REQUESTED -> GENERATING -> COMPLETE, and only COMPLETE (state 1) is
 * published - lod1_probe / lod1_cell / lod1_chunk_view answer LOD1_UNKNOWN
 * (haze, never air) for a chunk that is merely GENERATING. */
#define LOD1_CHUNK_REQUESTED 0u    /* window wants it, no work done yet */
#define LOD1_CHUNK_GENERATING 2u   /* mid-flight: cursor in 1..slice_count */
#define LOD1_CHUNK_COMPLETE 1u     /* resident; the only publishable state */

/* Columns per chunk (16 x 16), and the slice count the default policy uses.
   SLICE_COUNT must divide the column count evenly so every slice carries the
   same number of columns. Sixteen is the exploration-smoothness choice: each
   slice covers 16 columns (~1/16 of the oracle cost), so walking never pays a
   full-chunk hitch; a chunk takes twice as many calls to publish as with 8,
   at ~1.09x total work (measured worst/mean), which the window prefetch
   hides while the per-frame hitch is what the player feels. */
#define LOD1_CHUNK_COLUMNS (LOD1_CHUNK_CELLS_X * LOD1_CHUNK_CELLS_Z)  /* 256 */
#define LOD1_SLICE_DEFAULT 16
#define LOD1_SLICE_MAX 16
#define LOD1_SLICE_MIN 1

/* Bounded work per distant ray, in 2-block cells. A DDA step crosses one cell
   face, so a ray that cuts straight through the 112-cell cache box can need up
   to 3*112 = 336 steps; 384 therefore lets every ray that stays inside the
   cache finish naturally (hit or UNKNOWN cell) while still capping the walk
   for rays that, for whatever reason, find neither. They end in haze rather
   than in an unbounded traversal. */
#define LOD1_MAX_STEPS 384

typedef struct Lod Lod;

typedef struct {
    uint32_t seed;
    uint32_t generator_version;
} LodConfig;

int lod_create(const LodConfig *config, Lod **out);
void lod_destroy(Lod *lod);
/* Re-keys generation and drops every resident cell (a new seed means new
   terrain). The caller re-requests the window afterwards. */
void lod_set_seed(Lod *lod, uint32_t seed);

/* Centres the LOD cache window on a world position and queues the missing
   chunks nearest-first. */
void lod_request_window(Lod *lod, int center_block_x, int center_block_z);

/* Tells the LOD cache where the detailed world's resident window is, as a
 * chunk-column origin in 16-block units (exactly what world_window_origin
 * reports, read after world_request_window). A LOD1 chunk whose whole
 * 32x32-block footprint lies inside that 80x80-block window can never be
 * probed — the distant walk starts where the detailed walk leaves the
 * window and never re-enters it (docs/LOD1_REACH_CENSUS.md: 0 probes in
 * fully-inside chunks over ~2.56 M rays) — so the streamer neither
 * generates nor holds it: it stays REQUESTED, its cells are released, and
 * probes there answer LOD1_UNKNOWN (haze) exactly like any other ungenerated
 * chunk. A later window that makes the chunk exterior re-queues it and it
 * regenerates on demand, edits included (the overlay table is independent
 * of residency).
 *
 * Prefer lod_attach_world (below): the game attaches once and every stream
 * step and window request re-syncs from the world itself, so the prune frame
 * can never go stale — including on harness paths that move the windows
 * without going through the game's update sync. This setter stays as the
 * explicit override (the prune gate and the reach census drive it directly
 * to control exactly which frame is under test). Until either is used the
 * prune is inactive and every chunk behaves as before, so unit harnesses
 * that drive Lod directly see no change. */
void lod_set_world_window(Lod *lod, int origin_chunk_x, int origin_chunk_z);
/* Attaches the detailed world the prune measures itself against. From then
 * on every lod_stream_step and lod_request_window reads the world's own
 * window origin first (a no-op until it actually moves), so suppression is
 * always computed against the window the renderer is walking — no caller
 * has to remember to sync. The attached world must outlive the cache (true
 * for the game's pair, created and destroyed together); pass NULL to
 * detach. Without an attached world (and without the setter above) the
 * prune stays inactive. */
void lod_attach_world(Lod *lod, struct World *world);
/* The LOD window origin in 32-block chunk units (mirrors world_window_origin;
 * -1 while no window was ever requested). */
void lod_window_origin(const Lod *lod, int *origin_x, int *origin_z);

/* Interior-chunk prune switch. ON in every shipping build (the census above
 * is the safety case); OFF restores the pre-prune behaviour exactly — every
 * chunk generates — so a harness can require byte-identical frames. The game
 * never calls this. */
void lod_set_prune_enabled(Lod *lod, int enabled);
int lod_prune_enabled(const Lod *lod);
/* Chunks currently suppressed by the prune (fully inside the resident
 * window). At most 2x2 = 4 with the current constants, in every alignment. */
int lod_pruned_chunks(const Lod *lod);

/* One bounded unit of work: advances one slice of the nearest pending chunk,
   and generates at most one whole chunk across the calls it takes to finish
   it. Never sleeps, never blocks on I/O. Returns 1 when it did work, 0 when
   idle (nothing wanted and nothing mid-flight). A caller that wants the whole
   window filled simply loops until this returns 0 - it just takes
   SLICE_COUNT times as many calls as before, at 1/SLICE_COUNT the cost each. */
int lod_stream_step(Lod *lod);

/* Slice count used by the next chunks: how many equal column groups a chunk is
   cut into. Values outside [1, 16] are clamped. A change applies to chunks
   that start generating afterwards; a chunk already mid-flight finishes on the
   plan it started with, so a torn slice plan can never leave a chunk with
   part of its columns unwritten. Returns the count actually stored. */
int lod_set_slice_count(Lod *lod, int slice_count);
/* The slice count in force; for the report and the A/B harness. */
int lod_slice_count(const Lod *lod);
/* Chunks currently mid-flight (GENERATING). At most one with the default
   one-chunk-at-a-time policy, but reported rather than assumed so a future
   policy cannot silently multiply the memory cost of partials. */
int lod_generating_chunks(const Lod *lod);

/* Aggregated block id of a 2x2x2 cell, or LOD1_UNKNOWN when the containing
   chunk is not resident yet. */
uint8_t lod1_cell(const Lod *lod, int cell_x, int cell_y, int cell_z);

/* Cell value plus the occupancy of its 16^3-cell section, resolved with a
   single chunk lookup. `*section_empty` is 1 only when the section is resident
   and entirely air, and in that case the returned value is BLOCK_AIR by
   construction — so the DDA can treat the cell as air and jump to the section
   exit without a second lookup. Asking the two questions separately cost a
   second full chunk resolution on every distant step, which is most of the
   cost of the skip. Returns LOD1_UNKNOWN when the chunk is not resident. */
uint8_t lod1_probe(const Lod *lod, int cell_x, int cell_y, int cell_z,
                   int *section_empty);

/* Resolves the LOD1 chunk containing cell coordinates (chunk indices, in
 * LOD1_CHUNK_CELLS units) once, so a caller walking many cells in the same
 * chunk can load cell values DIRECTLY from the returned array instead of
 * paying a function call per cell. Returns NULL when the chunk is outside
 * the cache window or not resident yet; *sections_out then receives NULL
 * and the caller must treat the cell as LOD1_UNKNOWN (haze, never air).
 *
 * The pointers stay valid until the next lod_set_seed / lod_request_window /
 * lod_stream_step - in the renderer that is exactly "until the frame ends",
 * so a ray can hold them for its whole walk. Cell values are read through
 * the pointer fresh on every load, so edits and regeneration are always
 * seen; only the chunk RESOLUTION is amortised.
 *
 * Status: NOT enabled in shipping. The interleaved A/B in
 * tests/lod_probe_ab.c measured no frame-time gain (median +0.03 ms), so the
 * renderer keeps the plain lod1_probe path by default; the switch
 * (voxel_renderer_set_lod1_probe_cache) exists to re-run the experiment. */
const uint8_t *lod1_chunk_view(const Lod *lod, int chunk_x, int chunk_z,
                               const uint8_t **sections_out);
/* Diagnostic lookup for a chunk in LOD1 chunk coordinates (32-block units).
   Returns -1 outside the cache, else REQUESTED/GENERATING/COMPLETE and its
   slice cursor/count when requested. */
int lod1_debug_chunk_state(const Lod *lod, int chunk_x, int chunk_z,
                           int *slice_next, int *slice_count);

/* Pure, deterministic derivation for one cell, keyed by the block coordinate
   of the cell's low corner. No cache, no disk, no chunk lookup — this is the
   function that makes the distant view independent of the detailed window. */
uint8_t lod1_derive_cell(uint32_t seed, uint32_t version, int block_x,
                         int block_y, int block_z);

/* The same derivation with caller-supplied surface heights (worldgen heights
   at the cell's four (x, z) corners): byte-identical to lod1_derive_cell for
   the same heights, exposed so LOD2 can hoist the heightfield once per chunk
   instead of recomputing it per sub-cell. LOD1's own paths are untouched. */
uint8_t lod1_derive_cell_from_heights(uint32_t seed, uint32_t version,
                                      int block_x, int block_y, int block_z,
                                      int h00, int h10, int h01, int h11);

/* Accounting for the memory budget. Counts only allocated cell arrays, so a
 * pruned window reports less than the full 49 chunks (each released chunk is
 * one LOD1_CHUNK_BYTES the process is not holding). */
size_t lod_bytes(const Lod *lod);
int lod_ready_chunks(const Lod *lod);
int lod_pending_chunks(const Lod *lod);

/* ------------------------------------------------------------------------- */
/* Player edits                                                              */
/* ------------------------------------------------------------------------- */

/* LOD1 cells are derived from the seed, so an edit inside the detailed window
   would otherwise leave the distant representation stale — most visibly for
   the cell that straddles the window edge, which the raycast enters the moment
   it hands off. The edit overlay recomputes those cells from the *actual*
   blocks and re-applies them after a chunk is regenerated or the window
   shifts, so a correction cannot be silently reverted.

   The table is a fixed ring: the limit is generous against any plausible
   session, and when it wraps the oldest correction is dropped rather than the
   newest being refused. */
#define LOD1_EDIT_LIMIT 256

/* One world block, for recomputing a cell from live data. The caller answers
   from the resident world where it can and from the generator oracle where it
   cannot — an edit is only possible within reach, which is inside the window,
   so a cell outside it was never edited. */
typedef uint8_t (*Lod1BlockFn)(void *context, int x, int y, int z);

/* Recomputes the cell containing (block_x, block_y, block_z) and records it.
   Returns 1 when the cell was updated. */
int lod1_apply_edit(Lod *lod, Lod1BlockFn read, void *context, int block_x,
                    int block_y, int block_z);
/* How many cells the overlay currently corrects; for tests and the report. */
int lod1_edit_count(const Lod *lod);

#endif
