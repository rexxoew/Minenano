#include "voxel_renderer.h"
#include "lod2.h"
#include "mob_model.h"
#include "shapes.h"
#include "sky.h"
#include "worldgen.h"
/* For `calib_mix32`, the small index mix the harness-only measurement stages
   below share with src/game/calib.c. calib.h is header-only from the
   renderer's point of view � the mix is a `static inline` and none of the
   module's functions is called from here � so this pulls in no link
   dependency, which is why the ARM build can leave calib.c out entirely. */
#include "calib.h"
#include "item_sprites.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t r, g, b; } Color;

/* Forward: fence connectivity helper defined with the Beta helpers below,
   used by the early shape path. */
static int fence_filter_boxes(const Game *game, int bx, int by, int bz,
                              ShapeBox *boxes, int n);

#define MAX_RENDER 240
#define DEFAULT_RENDER 240
#define MIN_RENDER 96
#define TILE_SIZE 16
#define ATLAS_COLUMNS 8
#define ATLAS_ROWS 16
#define ATLAS_WIDTH (TILE_SIZE * ATLAS_COLUMNS)
#define ATLAS_HEIGHT (TILE_SIZE * ATLAS_ROWS)
#define ATLAS_BYTES (ATLAS_WIDTH * ATLAS_HEIGHT * 4)
#define CRACK_TILE_BASE 112u
/* A grass block's top and side tiles, and the alpha mask tile that says which
of the side's texels are the grass overhang. Every path that tints grass reads
the mask, so the shape of the overhang is stated exactly once, in the atlas: a
side face in the world, a fragment of soil knocked off one, and the block held
in the hand all get the same fringe and the same untouched soil under it. */
#define GRASS_TOP_TILE 0u
#define GRASS_SIDE_TILE 1u
#define GRASS_FRINGE_TILE 126u

/* Distances in blocks per render-distance preset, refreshed each frame from
   settings. Fog reaches the far limit exactly at the preset distance so the
   distance view converges to the sky colour instead of stopping at a slab of
   10%-lit terrain: the horizon then has no edge to show, and the haze that
   stands in for unloaded data is the same colour by construction. Textures
   run to the same distance, because a cutoff before the fog has swallowed the
   detail is itself a straight horizontal line on level ground. Both were
   measured, see PERFORMANCE.md "Iteration 18". */
static int ray_max_steps = 30;
static float ray_fog_distance = 28.0f;
static float ray_lod_distance = 28.0f;
/* The fog law's own reciprocal, kept beside the distance it belongs to. Both
   consumers are per pixel or per cell (shade_hit's two expressions and the
   distant walk's cap), so `1.0f / ray_fog_distance` written at the use site is
   a division bought once per pixel: ~57,600 per frame here and ~800,000 per
   frame in the distant walk, and on the target's VFP an unpipelined one. The
   value is the same division, taken when the distance is set, so every
   expression that reads it is bit-identical to the one it replaces. Two
   writers only - keep them together, or the two can disagree. */
static float ray_inv_fog = 1.0f / 28.0f;

/* BETA173 fog pass: where the haze begins, as a fraction of where it ends.
   The law used to be `fog = distance / ray_fog_distance`, which is 0 at the
   camera: a surface three blocks away was already 20% horizon colour and one
   nine blocks away 60%. Measured on the gate at NORMAL, that left 96% of the
   terrain pixels more than half fogged, and the far field (mean luminance 149)
   brighter than the near field (60) � the "washed out" reading, as a number.

   The end is deliberately NOT moved. `MAX_FOG` saturating at exactly
   `ray_fog_distance` is what makes the cache edge invisible by construction:
   the walk-stop tests (`d_blocks * inv_fog >= MAX_FOG`), the LOD1 post-fog
   cap, the texture cutoff and the haze path all classify against that one
   distance, so moving it would be a change to reach, not to appearance. Only
   the shape of the approach changes here: nothing before `FOG_START_FRACTION`
   of the way out, then a smoothstep to full at the same distance as before.
   Every one of those other sites keeps working untouched. */
#define FOG_START_FRACTION 0.35f
static float ray_fog_start = 0.35f * 28.0f;
/* Reciprocal of the span the ramp actually covers, so the per-pixel work stays
   one multiply and a smoothstep. Kept beside `ray_inv_fog` and written by the
   same two setters: they must not be able to disagree. */
static float ray_inv_fog_span = 1.0f / (28.0f - 0.35f * 28.0f);

#ifdef MINENANO_TESTING
/* BETA173 fog pass A/B: on is the pre-pass linear law. Test-only, so shipping
   has no variable and no branch here. */
static int fog_legacy_enabled = 0;
void voxel_renderer_set_fog_legacy(int enabled) {
    fog_legacy_enabled = enabled != 0;
}
/* Visual-cycle curve sweep: compile-time selection, test builds only.
   0 is the shipping law; the build system passes -DFOG_CURVE_VARIANT=N for
   the experimental captures. Shipping never defines MINENANO_TESTING, so the
   sweep compiles out entirely there. */
#ifndef FOG_CURVE_VARIANT
#define FOG_CURVE_VARIANT 0
#endif
#endif

/* Fully fogged at the far limit. Anything less leaves the last band of terrain
   as one flat colour, which on level ground reads as a wall rather than as
   distance. */
#define MAX_FOG 1.00f

/* How much of the horizon colour a surface at `distance` wears.
   A quadratic rather than a straight line, and deliberately *below* the line
   everywhere it is not 0 or 1. Two candidate curves were measured with
   `tests/fog_report.c` before this one was kept:
     - a straight ramp from the start offset has a harder knee than the law it
       replaces (the slope is 1/(1-start) instead of 1), so it clears the
       foreground and then snaps;
     - a smoothstep is flat at both ends, which sounds ideal, but a symmetric
       S-curve sits *above* the line for the upper half, so it fogged the far
       field harder than before: at FAR the distance at which a mountain is
       still distinguishable from the horizon fell from 92 blocks to 42, which
       is exactly the "mountain silhouette is lost" the pass is supposed to
       avoid.
   `t*t` is flat at the start (no knee, and the near field is untouched) and
   stays below the line all the way, so terrain at 90% of the fog distance is
   ~69% fogged instead of 90% � it keeps its own colour further out. It does
   reach MAX_FOG exactly at `ray_fog_distance`, which is what keeps the cache
   edge invisible; the last stretch is steeper than the old line, and that is
   the trade this curve makes. One multiply more than the old law cost. */
static inline float fog_amount(float distance) {
#ifdef MINENANO_TESTING
    /* The pre-pass law, so the fog report and the A/B captures can put both
       laws in one process. Test builds only; shipping compiles this out. */
    if (fog_legacy_enabled) {
        const float f = distance * ray_inv_fog;
        return f > MAX_FOG ? MAX_FOG : f;
    }
#if FOG_CURVE_VARIANT != 0
    /* Visual-cycle experiment: same fog end, same ray budget, same walk-stop
       cutoffs (those read ray_inv_fog, untouched here) — only the colour-ramp
       shape changes, so traversal work is identical by construction. Test
       builds only; FOG_CURVE_VARIANT defaults to 0 (the shipping law above).
       1 = cubic ramp from the shipping start; 2 = shipping quadratic from a
       later start (half the fog distance); 3 = cubic from the later start. */
    {
        const float start =
#if FOG_CURVE_VARIANT >= 2
            0.5f * ray_fog_distance;
#else
            ray_fog_start;
#endif
        const float span_inv =
#if FOG_CURVE_VARIANT >= 2
            2.0f * ray_inv_fog;
#else
            ray_inv_fog_span;
#endif
        if (distance <= start) return 0.0f;
        const float t = (distance - start) * span_inv;
        if (t >= 1.0f) return MAX_FOG;
#if FOG_CURVE_VARIANT == 1 || FOG_CURVE_VARIANT == 3
        return t * t * t;
#else
        return t * t;
#endif
    }
#endif
#endif
    if (distance <= ray_fog_start) return 0.0f;
    const float t = (distance - ray_fog_start) * ray_inv_fog_span;
    if (t >= 1.0f) return MAX_FOG;
    return t * t;
}

/* Empty-section skipping. Correctness rule: the world layer only ever sets an
   occupancy flag when the whole 16^3 section is air, and any non-air write
   clears it, so a set flag can never hide a real block. This switch exists so
   a test can prove the optimised and unoptimised paths produce identical
   frames. */
static int section_skip_enabled = 1;

#ifdef MINENANO_TESTING
/* Cycle-2 experiment floor override (default 0 = shipping 96 floor). Set only
   by tests/res_scale_ab.c; the game and the diagnostics battery never call it,
   and non-test builds do not compile it. */
static int low_res_floor_enabled = 0;

void voxel_renderer_set_low_res_floor(int enabled) {
    low_res_floor_enabled = enabled != 0;
}
#endif

/* Conditional occupancy cache (FASE conditional occupancy). ADOPTED.
   The detailed walk used to read `view.section_empty[y >> 4]` on every
   iteration. The answer can only change when the cell's section changes, and
   the loop already visits every such event (loop entry, a Y step crossing a
   16-block boundary, a column re-resolve, and each of the two live jumps), so
   the flag is kept in a register and refreshed there instead. Same cells, same
   skips, so the frame is unchanged by construction; `occ_stale` in LodStats is
   the counter that proves the refresh sites are complete.
   This switch exists so a test can require a byte-identical frame with the
   cache on and off. Off restores the per-iteration table read exactly, which
   also makes the off arm a byte-for-byte reproduction of the pre-change
   renderer. Declared outside the testing guard because the shipping loop reads
   it, as a constant 1 the compiler folds away. */
static int occ_cache_enabled = 1;

/* Distant traversal. On, a ray that leaves the resident window continues in
   LOD1 space; off, it stops in haze exactly as it did before the LOD existed.
   This is both the benchmark's A/B switch and the fallback the plan requires:
   if a level ever stops paying for itself it can be turned off at runtime
   without a rebuild. */
static int lod_enabled = 1;

void voxel_renderer_set_lod_enabled(int enabled) {
    lod_enabled = enabled != 0;
}

/* LOD2 distant fallback (shipping, default ON). When on, a ray whose LOD1
   walk ends in a cache gap (BLOCK_UNLOADED: the chunk is outside the LOD1
   window or not resident yet) gets a second chance in LOD2 space before the
   haze is accepted; past the LOD2 window it continues in pure LOD3/LOD4
   derivation space. Every other LOD1 outcome — terrain hit, fog-cap stop,
   finite-world miss, budget haze — is returned untouched, so with this flag
   off the frame is bit-identical to the frozen LOD1 baseline by construction
   (one integer check on the haze path only). LOD2 never runs inside the
   LOD0/LOD1 traversal: it starts its own coarse walk from the camera and
   ignores hits nearer than where LOD1 gave up, so it cannot invent terrain
   the detail levels already walked past. */
static int lod2_enabled = 1;
static uint64_t lod2_stat_rays = 0;
static uint64_t lod2_stat_cells = 0;
static uint64_t lod2_stat_hits = 0;
static uint64_t lod2_stat_unknowns = 0;

void voxel_renderer_set_lod2_enabled(int enabled) {
    lod2_enabled = enabled != 0;
}

int voxel_renderer_lod2_enabled(void) {
    return lod2_enabled;
}

void voxel_renderer_reset_lod2_stats(void) {
    lod2_stat_rays = 0;
    lod2_stat_cells = 0;
    lod2_stat_hits = 0;
    lod2_stat_unknowns = 0;
}

void voxel_renderer_get_lod2_stats(Lod2Stats *out) {
    if (!out) return;
    out->rays = lod2_stat_rays;
    out->cells = lod2_stat_cells;
    out->hits = lod2_stat_hits;
    out->unknowns = lod2_stat_unknowns;
}

static uint64_t lod34_stat_rays3 = 0;
static uint64_t lod34_stat_cells3 = 0;
static uint64_t lod34_stat_hits3 = 0;
static uint64_t lod34_stat_rays4 = 0;
static uint64_t lod34_stat_cells4 = 0;
static uint64_t lod34_stat_hits4 = 0;

void voxel_renderer_reset_lod34_stats(void) {
    lod34_stat_rays3 = 0;
    lod34_stat_cells3 = 0;
    lod34_stat_hits3 = 0;
    lod34_stat_rays4 = 0;
    lod34_stat_cells4 = 0;
    lod34_stat_hits4 = 0;
}

void voxel_renderer_get_lod34_stats(Lod34Stats *out) {
    if (!out) return;
    out->rays3 = lod34_stat_rays3;
    out->cells3 = lod34_stat_cells3;
    out->hits3 = lod34_stat_hits3;
    out->rays4 = lod34_stat_rays4;
    out->cells4 = lod34_stat_cells4;
    out->hits4 = lod34_stat_hits4;
}

/* LOD3/LOD4 sampling: harness-only, default off (see the header for the
   measured reason). */
static int lod34_enabled = 0;

void voxel_renderer_set_lod34_enabled(int enabled) {
    lod34_enabled = enabled != 0;
}

int voxel_renderer_lod34_enabled(void) {
    return lod34_enabled;
}

/* LOD2 early handoff (ADOPTED as the LOD2 path). ON =
   continuation from the LOD1 giveup (0 px vs restart over 12 scenes,
   777k-ray equivalence, 3-28x fewer LOD2 cells). OFF keeps the restart
   for A/B reruns. lod2_enabled still gates everything, so with the
   fallback off this changes no frame. */
static int lod2_early_handoff_enabled = 1;

void voxel_renderer_set_lod2_early_handoff(int enabled) {
    lod2_early_handoff_enabled = enabled != 0;
}

int voxel_renderer_lod2_early_handoff_enabled(void) {
    return lod2_early_handoff_enabled;
}

/* LOD2 replacement (FASE 3 prototype, default OFF). See the header. */
static int lod2_replacement_enabled = 0;
static float lod2_replacement_start = 48.0f;

void voxel_renderer_set_lod2_replacement(int enabled) {
    lod2_replacement_enabled = enabled != 0;
}

int voxel_renderer_lod2_replacement_enabled(void) {
    return lod2_replacement_enabled;
}

void voxel_renderer_set_lod2_replacement_start(float blocks) {
    if (blocks > 0.0f) lod2_replacement_start = blocks;
}

float voxel_renderer_lod2_replacement_start(void) {
    return lod2_replacement_start;
}

/* Forward: the LOD1 walk below can hand a live ray to the LOD2
   continuation (defined after cast_lod1_impl). */
static int cast_lod2_early(const Game *game, float rx, float ry, float rz,
                           int pass_water, float giveup_blocks,
                           uint8_t *block, int *face_axis, int *face_step,
                           float *distance, int *hit_bx, int *hit_by,
                           int *hit_bz);

/* NOTE: a distant fog cap was implemented and measured here � stop a level or
   descending LOD1 ray once the pixel has already reached MAX_FOG. It removed
   22% more of the distant walk than the occupancy skip, but changed 5.3% of
   the pixels in the horizon band (max channel delta 20) by pulling the horizon
   in from 166 to 86 blocks, and once the occupancy skip existed it bought no
   measurable time at all: the steps it removed were the air steps the skip had
   already made cheap. It was removed rather than shipped. Numbers and the
   A/B are in PERFORMANCE.md, "Iteration 18". */


/* Suppresses the cosmetic overlays � debris, the view model, the HUD and the
   panels � so a test can assert on the world pass alone. The overlays are drawn
   over the world by design and would otherwise overwrite the very pixels a test
   wants to compare. Defined in every build because the draw path reads it in
   every build, and read as a constant 1 in release, where the branch folds away
   and nothing reaches the device. */
static int hud_enabled = 1;

/* Frame camera-column cache (LOD0 audit): every ray of a frame starts in the
   camera's chunk, so resolving it 57,600+ times per frame re-derives the
   same pointers. voxel_renderer_draw resolves it once; cast_impl reuses the
   cached view when the world and the chunk match, and resolves fresh
   otherwise (calibration/debug/particle rays, a moved camera, an unresident
   column). The world is never streamed mid-frame, so a view cached at frame
   start is what a fresh resolve would return. Test builds can switch the
   cache off for the A/B; the lookup counter still counts the logical lookup
   either way. */
static int frame_col_cache_enabled = 1;
static int frame_col_valid = 0;
static const World *frame_col_world = NULL;
static int frame_col_cx = 0, frame_col_cz = 0;
static WorldColumnView frame_col_view;

#ifndef AO_CACHE_CAP
#define AO_CACHE_CAP 4096
#endif
#define AO_CACHE_MASK (AO_CACHE_CAP - 1)
static uint64_t ao_cache_keys[AO_CACHE_CAP];
static float ao_cache_vals[AO_CACHE_CAP];
static unsigned char ao_cache_valid[AO_CACHE_CAP];

/* Water re-cast continuation: ON is the shipping path � the re-cast resumes at
   the water cell the primary cast stopped in instead of re-walking the cells
   before the surface. OFF restores the walk from the camera origin, so a test
   can require the two to produce a byte-identical frame; that equality is the
   correctness argument for the continuation. Outside the testing guard (the
   setter below is not) because the shipping code reads it, as a constant 1
   that the compiler folds away. */
static int water_resume_enabled = 1;

/* Incremental block index in the detailed walk (NOT ADOPTED � default OFF,
   measured and kept only so the A/B can be re-run; see
   docs/LOD0_PRIMARY_CAST_REPORT.md). ON carries the index across a plain
   single-axis step instead of rebuilding it from the coordinates every
   iteration: the within-section layout moves by exactly one cell along x, one
   row (16) along z or one layer (256) along y, and the 256 holds across a
   section crossing too ((y>>4)*4096 + (y&15)*256 advances by 256 when y goes
   15 -> 16). A jump or a chunk re-resolve still rebuilds it absolutely, so
   the walk is untouched and the two arms of the A/B are bit-identical � but
   the absolute rebuild turned out to be straight-line ALU work that fills
   idle ports behind the DDA's branches, while the carried form adds a branch
   and a select per iteration and measured a small, consistent LOSS wherever
   the walk is dense (water +1.4%, region +1.6% at the FAR preset). OFF is the
   shipping path. Declared outside the testing guard because the shipping
   loop reads it, as a constant 0 the compiler folds away. */
static int index_incremental_enabled = 0;

/* LOD0 vertical empty-space skip (FASE vertical skip, prototype default OFF).
   Problem: section_empty only skips fully-air 16^3 sections, but sky/far/high
   rays walk millions of AIR cells inside NON-empty sections (terrain at low Y,
   ray at high Y of the same section). Metadata: per-section min/max occupied
   local Y (world.c, conservative, never shrunk). Safety: if y > global_max,
   no block exists at any X/Z of this section above max; if y < global_min,
   none below min. The jump still respects the 3D ray: target is
   min(section_exit_t, y_plane_t), with the same origin-based division and the
   same tie-break order as the section skip, plus a tie guard (near-corner
   rays fall back to stepwise) so the new jump cannot introduce the 1px
   grazing divergence the section skip already has. DDA state (cell, tx/ty/tz,
   travelled, entry face, index, view) is rebuilt exactly like the section
   jump; trajectory unchanged, only step count changes. Outside the testing
   guard because the shipping loop reads it (constant 0 folds away); the
   setter is test-only. */
static int lod0_vertical_skip_enabled = 0;

/* Conditional section-entry vertical occupancy (FASE section-entry, ADOPTED
   default ON in FAR only, via the preset below). Previous phase proved min/max
   correct and simulation bit-exact (0 px) but per-voxel testing/simulation cost
   +0,40�+1,16 ms in 6 scenes (NOT ADOPTED). This phase keeps the same metadata
   and bit-exact simulation for execution, but decides ONCE per section entry
   instead of per voxel: on entry, if the ray's Y-interval through the section
   cannot intersect [gmin,gmax], skip the whole section via simulation (no loads
   inside); else run normal DDA with zero vertical checks until the next section
   (ent_valid). Outside the testing guard (folds when the preset makes it a
   constant); setter test-only. */
static int lod0_section_entry_vertical_enabled = 1;

/* Column-range air skip (FASE column-range).
   Certificate per (x,z): [col_min,col_max] from world.c (any non-air counts
   as occupied). OUTSIDE = certified air, INSIDE = UNKNOWN (normal DDA).
   Execution is stepwise simulation BIT-EXACT to the single-cell path below
   (same ops and tie-break tx<ty&&tx<tz / ty<tz / else, no loads/hit-tests),
   stopping at the first cell needing inspection (y inside the (x,z) band,
   chunk change, 16^3-section exit, world border). Never crosses an unknown
   interval; never uses division/floor for the jump. Adoption invalidates
   ent_valid and refreshes the occupancy cache (like vsim). Outside the
   testing guard so the shipping loop reads a folded constant; setter is
   test-only.

   PRESET-GATED, and it must stay that way. The skip only pays where the ray
   budget is long enough that the unskipped walk would have covered the same
   ground anyway. A skipped cell is not free: the simulation walks it, one
   DDA step per cell, and it keeps walking while the cell is outside the band
   � past the fog, where the pixel is already the fog colour. On the FAR
   preset (240 steps / 96-block fog) that trade wins; on SHORT (18/9) and
   NORMAL (30/15) the walk covers a few cells before it stops, so the
   simulation is pure added work. Measured interleaved on the host, five
   scenes, median of 15 repetitions, ship flags:

     SHORT   +58% to +125% frame time   NORMAL  +16% to +49%
     FAR     -0.1% to -11%

   So it rides the same `skip_empty` gate the section skip rides: FAR only.
   `tests/column_range_gate.c` keeps `voxel_renderer_set_section_skip(1)` in
   its shipping_config, so the mechanism is still reachable for the 0-px
   gate and the A/B cost runs. */
static int lod0_column_range_skip_enabled = 1;

/* Partial-shape hit (FASE shapes). Outside the testing guard because the
   shipping loop reads it as a folded constant 1; the setter is test-only.
   Off is the pre-shape renderer, which is what the before/after image pair and
   the interleaved cost A/B compare against. */
static int shape_hit_enabled = 1;

/* Column reuse for the contact shading and the biome tint (FASE tint/AO).
   On in every shipping build: both callers read the column `shade_hit` has
   already resolved instead of resolving it a second time, and the reuse is
   guarded by the same `(x >> 4) == view.chunk_x` test the neighbouring
   accessors already use, so it is byte-identical rather than approximately
   so. Off is the pre-change renderer � two extra `world_resolve_column` /
   `world_get_biome` calls per shaded pixel � and is what the 0-px gate and
   the interleaved cost A/B compare against. Outside the testing guard so the
   shipping path reads a folded constant; the setter is test-only. */
static int column_reuse_enabled = 1;

#ifdef MINENANO_TESTING
static LodStats lod_stats;
/* Counting is a flag, not a compile-time choice, so the harness can time a
   frame with the counters off and then count cells in a second pass. */
static int lod_stats_enabled = 0;
/* Occupancy-cache invariant check (FASE conditional occupancy). On, every
   iteration of the detailed walk re-derives the occupancy flag from the
   section table itself and counts a disagreement in `occ_stale`. A stale
   "all air" is not a slow frame but a hole in the image, so this counter �
   not the byte-identity comparison � is what proves the OCC_REFRESH() call
   sites in cast_impl are complete. Off in every shipping build. */
static int occ_check_enabled = 0;
void voxel_renderer_set_occ_check(int enabled) { occ_check_enabled = enabled; }
void voxel_renderer_set_occ_cache(int enabled) { occ_cache_enabled = enabled; }
void voxel_renderer_reset_lod_stats(void) { memset(&lod_stats, 0, sizeof lod_stats); }
void voxel_renderer_get_lod_stats(LodStats *out) {
    if (out) *out = lod_stats;
}
void voxel_renderer_set_lod_stats(int enabled) {
    lod_stats_enabled = enabled != 0;
}
void voxel_renderer_set_hud_enabled(int enabled) {
    hud_enabled = enabled != 0;
}
/* See the header: diagnostic only, test builds only, default off. */
static int water_passthrough = 0;
void voxel_renderer_set_water_passthrough(int enabled) {
    water_passthrough = enabled != 0;
}
void voxel_renderer_set_water_resume(int enabled) {
    water_resume_enabled = enabled != 0;
}
/* Water re-cast attribution: cast_impl's loop counters need to know they are
   inside the re-cast, and the prefix flag stops counting once the first water
   cell is reached. Test builds only; the loop code that reads them is under
   the same guard. */
static int water_recast_active = 0;
static int water_recast_prefix = 0;
/* Cells this one re-cast walked before it reached the water surface. Subtracted
   per re-cast, because the depth buckets ask how far the back surface sat
   behind the water and a walk that starts at the camera pays for the prefix
   too � without this the two arms of the A/B would bucket different
   quantities and a resumed walk would look shallower than it is. */
static uint64_t water_recast_prefix_run = 0;
void voxel_renderer_set_frame_column_cache(int enabled) {
    frame_col_cache_enabled = enabled != 0;
}
void voxel_renderer_set_index_incremental(int enabled) {
    index_incremental_enabled = enabled != 0;
}
void voxel_renderer_set_vertical_skip(int enabled) {
    lod0_vertical_skip_enabled = enabled != 0;
}
void voxel_renderer_set_section_entry_vertical(int enabled) {
    lod0_section_entry_vertical_enabled = enabled != 0;
}
void voxel_renderer_set_column_range_skip(int enabled) {
    lod0_column_range_skip_enabled = enabled != 0;
}
#ifdef MINENANO_TESTING
void voxel_renderer_set_column_reuse(int enabled) {
    column_reuse_enabled = enabled != 0;
}
/* BETA173 lighting pass 1: on is the shipping factor set, off is the
   pre-pass one. Test-only, so the shipping build has no variable and no
   branch here at all. */
static int face_shade_pass1_enabled = 1;
void voxel_renderer_set_face_shade_pass1(int enabled) {
    face_shade_pass1_enabled = enabled != 0;
}
#endif
/* SHADE_REST profile: detail timers run for 1 pixel in 64 while this master
   switch is on (diagnostic only: every increment and clock read compiles
   away outside test builds, and the colours never change). */
static int lod_shade_detail = 0;
static int shade_detail_active = 0;
void voxel_renderer_set_shade_detail(int enabled) {
    lod_shade_detail = enabled != 0;
}
/* Air-cell census hook (FASE column skip). The renderer knows nothing about
   the classification: it hands each air cell and the ray direction to
   whatever the harness installed, and a NULL pointer costs one predictable
   branch inside a block that only a test build compiles. */
static VoxelCellCensusFn cell_census_fn = NULL;
static void *cell_census_ctx = NULL;
void voxel_renderer_set_cell_census(VoxelCellCensusFn fn, void *ctx) {
    cell_census_fn = fn;
    cell_census_ctx = ctx;
}
void voxel_renderer_set_shape_hit(int enabled) {
    shape_hit_enabled = enabled != 0;
}static int trace_left;
void voxel_renderer_trace_cast(int iterations) { trace_left = iterations; }

/* Per-pixel provenance, filled only while the switch is on. The equivalence
   test compares the distant level on against off and requires the colours to
   match exactly wherever the on-frame says the pixel came from the detailed
   walk; without this map that claim could only be eyeballed. */
static uint8_t lod_source_map[MAX_RENDER * MAX_RENDER];
static int lod_source_enabled = 0;
void voxel_renderer_set_source_map(int enabled) {
    lod_source_enabled = enabled != 0;
}
void voxel_renderer_get_source_map(uint8_t *out, size_t count) {
    if (!out) return;
    /* The map is a fixed MAX_RENDER square; the caller asks for the active
       width*height. Anything beyond what was filled reads as sky, so a caller
       that over-asks gets a defined answer instead of stale bytes. */
    const size_t available = (size_t)MAX_RENDER * (size_t)MAX_RENDER;
    const size_t copy = count < available ? count : available;
    memcpy(out, lod_source_map, copy);
    if (count > copy) memset(out + copy, LOD_SOURCE_MISS, count - copy);
}

/* Per-pixel landing of the cast, for the A/B that has to explain *why* two
   configurations disagree: the provenance map says which level produced a
   pixel, this says from what - the block, the distance, and the cell the walk
   stopped in. Without it a single differing distant pixel is a colour and a
   guess. Test builds only, off unless a test asks. */
static uint8_t lod_land_block[MAX_RENDER * MAX_RENDER];
static float lod_land_distance[MAX_RENDER * MAX_RENDER];
static uint32_t lod_land_cell[MAX_RENDER * MAX_RENDER];
static int lod_land_enabled = 0;
#ifdef MINENANO_TESTING
static int unloaded_diagnostic_mode = VOXEL_UNLOADED_DIAG_OFF;
static float unloaded_ray_ry[MAX_RENDER * MAX_RENDER];
void voxel_renderer_set_unloaded_diagnostic(int mode) {
    if (mode < VOXEL_UNLOADED_DIAG_OFF ||
        mode > VOXEL_UNLOADED_DIAG_NO_VOID_DARKENING)
        mode = VOXEL_UNLOADED_DIAG_OFF;
    unloaded_diagnostic_mode = mode;
}
void voxel_renderer_get_ray_ry_map(float *out, size_t count) {
    if (!out) return;
    if (count > MAX_RENDER * MAX_RENDER) count = MAX_RENDER * MAX_RENDER;
    memcpy(out, unloaded_ray_ry, count * sizeof(*out));
}
#endif
void voxel_renderer_set_landing_map(int enabled) {
    lod_land_enabled = enabled != 0;
}
void voxel_renderer_get_landing_map(uint8_t *blocks, float *distances,
                                    uint32_t *cells, size_t count) {
    const size_t available = (size_t)MAX_RENDER * (size_t)MAX_RENDER;
    const size_t copy = count < available ? count : available;
    if (blocks) {
        memcpy(blocks, lod_land_block, copy);
        /* 255 is BLOCK_UNLOADED, the haze this file uses for "no data"; the
           macro is defined further down because the block table needs it. */
        if (count > copy) memset(blocks + copy, 255, count - copy);
    }
    if (distances) {
        memcpy(distances, lod_land_distance, copy * sizeof(float));
        if (count > copy)
            memset(distances + copy, 0, (count - copy) * sizeof(float));
    }
    if (cells) {
        memcpy(cells, lod_land_cell, copy * sizeof(uint32_t));
        if (count > copy)
            memset(cells + copy, 0, (count - copy) * sizeof(uint32_t));
    }
}

#define LOD_STAT(which, add) \
    do { \
        if (lod_stats_enabled) \
            lod_stats.cells[(which)] += (uint64_t)(add); \
    } while (0)
#define LOD_STAT_RAY(name) \
    do { if (lod_stats_enabled) ++lod_stats.name; } while (0)
#define LOD_STAT_WORLD_LOOKUP() LOD_STAT_RAY(world_lookups)
/* One sample in the per-ray step histogram: how many detailed-walk iterations
   a cast used before it stopped, whichever way it stopped. Called at every
   exit of cast_impl, and only for the primary cast � a water re-cast continues
   somebody else's ray and would skew the shape. */
static void lod_stat_steps_record(int steps) {
    if (!lod_stats_enabled || water_recast_active) return;
    if (steps < 0) steps = 0;
    ++lod_stats.ray_steps_hist[steps > 64 ? 64 : steps];
    if ((uint32_t)steps > lod_stats.ray_steps_max)
        lod_stats.ray_steps_max = (uint32_t)steps;
}
#define LOD_STAT_STEPS(n) lod_stat_steps_record(n)

/* Host-only wall clock for the stage split. Never compiled into the device
   binary: MINENANO_TESTING is not defined by build.ps1 or scripts/build.sh. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t prof_now_ns(void) {
    static double ns_per_count = 0.0;
    LARGE_INTEGER count;
    if (ns_per_count == 0.0) {
        LARGE_INTEGER frequency;
        if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart == 0)
            return 0;
        ns_per_count = 1.0e9 / (double)frequency.QuadPart;
    }
    if (!QueryPerformanceCounter(&count)) return 0;
    /* A multiply, not a division: the read sits inside the per-ray loop, so
       a 64-bit divide here would show up in the measurement it is taking. */
    return (uint64_t)((double)count.QuadPart * ns_per_count);
}
#else
#include <time.h>
static uint64_t prof_now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull + (uint64_t)value.tv_nsec;
}
#endif
/* Only touched while the counters are on, so a harness that leaves
   lod_stats_enabled off never pays for the clock reads. */
static uint64_t prof_cast_start, prof_lod1_start, prof_shade_start,
    prof_sky_start;
#define PROF_ENTER_CAST() \
    do { if (lod_stats_enabled) prof_cast_start = prof_now_ns(); } while (0)
#define PROF_LEAVE_CAST() \
    do { \
        if (lod_stats_enabled && prof_cast_start) \
            lod_stats.ns_cast += prof_now_ns() - prof_cast_start; \
    } while (0)
#define PROF_ENTER_LOD1() \
    do { if (lod_stats_enabled) prof_lod1_start = prof_now_ns(); } while (0)
#define PROF_LEAVE_LOD1() \
    do { \
        if (lod_stats_enabled && prof_lod1_start) \
            lod_stats.ns_cast_lod1 += prof_now_ns() - prof_lod1_start; \
    } while (0)
#define PROF_ENTER_SHADE() \
    do { if (lod_stats_enabled) prof_shade_start = prof_now_ns(); } while (0)
#define PROF_LEAVE_SHADE() \
    do { \
        if (lod_stats_enabled && prof_shade_start) \
            lod_stats.ns_shade += prof_now_ns() - prof_shade_start; \
    } while (0)
/* SKY PIXEL profile: timed sub-region of the shade path around every
   voxel_sky_sample() call in the draw path. Only touched while the counters
   are on; a harness that leaves lod_stats_enabled off never pays for it. */
#define PROF_ENTER_SKY() \
    do { if (lod_stats_enabled) prof_sky_start = prof_now_ns(); } while (0)
#define PROF_LEAVE_SKY() \
    do { \
        if (lod_stats_enabled && prof_sky_start) \
            lod_stats.ns_sky += prof_now_ns() - prof_sky_start; \
    } while (0)
/* SHADE_REST detail timers: each region stamps the shared start and
   accumulates into its own counter, but only for the sampled pixel
   (shade_detail_active) with counters on. One QPC pair per region. */
static uint64_t sh_detail_t0;
#define SH_T0() \
    do { \
        if (shade_detail_active && lod_stats_enabled) \
            sh_detail_t0 = prof_now_ns(); \
    } while (0)
#define SH_TACC(field) \
    do { \
        if (shade_detail_active && lod_stats_enabled && sh_detail_t0) \
            lod_stats.field += prof_now_ns() - sh_detail_t0; \
    } while (0)
#else
#define LOD_STAT(which, add) ((void)0)
#define LOD_STAT_RAY(name) ((void)0)
#define LOD_STAT_WORLD_LOOKUP() ((void)0)
#define LOD_STAT_STEPS(n) ((void)0)
#define PROF_ENTER_CAST() ((void)0)
#define PROF_LEAVE_CAST() ((void)0)
#define PROF_ENTER_LOD1() ((void)0)
#define PROF_LEAVE_LOD1() ((void)0)
#define PROF_ENTER_SHADE() ((void)0)
#define PROF_LEAVE_SHADE() ((void)0)
#define PROF_ENTER_SKY() ((void)0)
#define PROF_LEAVE_SKY() ((void)0)
#define SH_T0() ((void)0)
#define SH_TACC(field) ((void)0)
#endif

/* Re-cast provenance for the shallow-water tint (shipping): set while a
   water re-cast runs, latched when its walk leaves the resident window.
   A back found through distant space is coarse 2-block geometry under a
   fog-cap-sensitive walk, so it must never drive a proximity tint � the
   tint would then differ between cap OFF and ON and break the post-fog
   identity. Detailed backs are exact and cap-independent. One
   well-predicted branch per window exit; water pixels pay two stores. Lives
   outside the testing guard above: the tint is shipping behaviour. */
static int recast_active = 0;
static int recast_entered_distant = 0;

/* SKY PIXEL profile: voxel_sky_sample() with a timed sub-region and a call
   count. Colours are identical in every build: in shipping builds both
   macros fold away and LOD_STAT_RAY is a no-op, so this is a plain call. */
static uint32_t sky_sample_timed(const VoxelSkyFrame *frame, uint32_t seed,
                                 float cx, float cy, float cz,
                                 float rx, float ry, float rz) {
    uint32_t color;
    PROF_ENTER_SKY();
    color = voxel_sky_sample(frame, seed, cx, cy, cz, rx, ry, rz);
    PROF_LEAVE_SKY();
    LOD_STAT_RAY(sky_samples);
    return color;
}

static const struct {
    int steps;
    float fog;
    float lod;
    int skip_empty;
} render_dist_presets[RENDER_DIST_COUNT] = {
    /* Empty-section skipping on the RG Nano (Cortex-A7): one jump costs ~240 ns
       against ~28 ns per DDA cell, so any skip longer than ~9 cells wins � and
       an empty 16^3 section skips up to 16+ cells at once. The old "net loss
       below 45 steps" was a host-only measurement (out-of-order desktop core);
       on the device the skip saves ~19 ms (27% of the frame) even on the idle
       scene (docs/NANO_PERFORMANCE_PROFILE.md 2.4), which is exactly the
       NORMAL/SHORT exploration hitch. The frame is byte-identical either way
       (tests/test_renderer.c), so it ships on everywhere. */
    /* Short. Fog 9 -> 12 and the step budget 18 -> 22 in step with it: nine
       blocks of fog was close enough that the terrain silhouette dissolved
       into haze before the player could read the relief (audit 5.10), which
       makes the battery-saving preset useless for navigation rather than
       merely plainer. 12 keeps the same >= 1 block per step coverage (22 >
       12) and costs ~22% more traversal than the old 18-step budget — the
       price of being able to see where you are going. */
    {22, 12.0f, 12.0f, 1},    /* short */
    /* Normal. Fog 24 -> 28, steps 30 -> 34, measured with the
       tests/fog_distance_ab.c pair ship24_vs_n28: identical traversal
       counts on all nine gate scenes, frame deltas inside the harness's
       own noise on 8 of 9 (village +1.2 ms on one 5-rep run with byte-
       identical cells — noise, not signal). The margin reasoning of the
       24 decision still holds: 28 keeps 5 blocks to the measured 33-block
       resident window edge (24 had 9, the rejected 30 had 3), and 34 steps
       still cover 28 blocks at >= 1 block per step, so the fog keeps
       hiding the budget stop by the same construction. The 2x convention
       this entry used to follow came from a 15-block fog and is not a
       requirement. */
    {34, 28.0f, 28.0f, 1},  /* normal: skip ON (device win, 0 px diff) */
    /* With the empty-section skip on, the ray budget is no longer the cost
       driver: 160 steps covers the 5x5 resident window plus empty sections
       comfortably. ray_lod_distance is set to 38.0f (the resident window border)
       so LOD0 retains full crisp 16x16 textures while distant 2x2x2 LOD1 cells
       render with smooth, clean material colors and biome tints under fog,
       eliminating high-frequency texture sparkling and heavy memory bandwidth. */
    {160, 96.0f, 38.0f, 1},  /* far: 96-block fog horizon with smooth, performant distant LOD1 */
    {12, 6.0f, 6.0f, 1}  /* tiny: 12 steps, 6-block fog/lod for the weakest rung */
};

/* Profiling hook: when set, the presets stop overwriting the ray budget so a
   harness can sweep step/fog/LOD values without rebuilding. Never set by the
   game itself. */
static int ray_budget_override = 0;

void voxel_renderer_set_ray_budget(int steps, float fog, float lod) {
    if (steps <= 0) {
        ray_budget_override = 0;
        return;
    }
    ray_max_steps = steps;
    ray_fog_distance = fog;
    ray_inv_fog = 1.0f / fog;
    ray_fog_start = FOG_START_FRACTION * fog;
    ray_inv_fog_span = 1.0f / (fog - ray_fog_start);
    ray_lod_distance = lod;
    ray_budget_override = 1;
}

void voxel_renderer_set_section_skip(int enabled) {
    section_skip_enabled = enabled != 0;
}

/* LOD1 occupancy skip. On in every shipping build: the flag it reads is only
   ever set when a whole 16^3-cell LOD1 section is air, so the cell it stands in
   for is air too and the frame is unchanged. The switch exists so a test can
   prove that by rendering the same view both ways and comparing bytes. */
static int lod1_section_skip_enabled = 1;
/* The LOD1 chunk-view fast path. DEFAULT OFF: the interleaved A/B
   (tests/lod_probe_ab.c) measured no frame-time gain - the in-frame probe is
   cache-hot and the isolated LOD PROBE stage overestimates its marginal cost
   - so the shipping path stays the plain lod1_probe. The switch remains so
   the A/B and any future tuning can flip it without a rebuild. The game
   never calls the setter. */
static int lod1_probe_cache_enabled = 0;

#ifdef MINENANO_TESTING
/* LOD1 chunk-touch census (harness only). While armed, every LOD1 cell lookup
   the distant walk issues records its chunk in absolute 32-block units, so a
   census can map exactly which of the 7x7 cache chunks any ray population
   reaches. Records attempts, including ones the cache answers as UNKNOWN
   (outside the window or not resident yet); the harness filters by the LOD
   window origin, replicating the probe's own window check. Costs one guarded
   store per distant lookup and is compiled out of every shipping build. */
#define LOD_TOUCH_SIDE (WORLD_WIDTH / LOD1_CHUNK_BLOCKS)
static unsigned char lod_touch_mask[LOD_TOUCH_SIDE * LOD_TOUCH_SIDE];
static int lod_touch_armed = 0;

void voxel_renderer_debug_lod1_touch_reset(void) {
    memset(lod_touch_mask, 0, sizeof(lod_touch_mask));
    lod_touch_armed = 1;
}

void voxel_renderer_debug_lod1_touch_stop(void) { lod_touch_armed = 0; }

const unsigned char *voxel_renderer_debug_lod1_touch_mask(void) {
    return lod_touch_mask;
}

static void debug_lod1_note_chunk(int chunk_x, int chunk_z) {
    if (!lod_touch_armed) return;
    if (chunk_x < 0 || chunk_z < 0 || chunk_x >= LOD_TOUCH_SIDE ||
        chunk_z >= LOD_TOUCH_SIDE)
        return;
    lod_touch_mask[(size_t)chunk_z * LOD_TOUCH_SIDE + (size_t)chunk_x] = 1;
}
#endif

/* LOD1 post-fog cap. DEFAULT ON � adopted after the phase's 12-scene A/B:
   0 differing pixels everywhere, work removed in every terrain scene
   (interleaved median -2.5 ms far/high on the host, about -12.7 ms projected
   on the RG Nano model). ON stops a level or descending
   LOD1 ray at the distance where shade_hit clamps the fog to MAX_FOG.

   Why that point and only that point: fog = distance * (1/ray_fog_distance)
   is clamped to MAX_FOG (1.00) at exactly distance = ray_fog_distance, and
   shade() then returns the fog colour regardless of the block, the light or
   the texture � so every outcome a continued walk could produce for a
   DESCENDING ray (terrain hit, UNKNOWN haze, budget haze) is the same colour
   the stopped ray reports. Two outcomes are not, which is why the rules are
   what they are:

     - climbing rays (ry > 0) never cap: BLOCK_UNLOADED samples the sky for
       them, so a distant terrain hit (fog colour) and the stop (sky) differ;
     - a descending ray that leaves the finite world paints sky in the
       uncapped path and fog colour when capped, and a water hit past the
       fog blends with what is behind it. Neither is assumed away: the A/B
       in tests/lod_post_fog_cap.c (and tests/post-fog-cap.ps1 for the PNGs)
       measures the pixels over sea and world-border views directly.

   The cap is checked BEFORE the probe, which is the entire point: from that
   distance on the probe cannot change the colour of this ray. The setter
   exists for those A/Bs and for tests/lod_benchmark.c. */
static int lod1_post_fog_cap_enabled = 1;

void voxel_renderer_set_lod1_post_fog_cap(int enabled) {
    lod1_post_fog_cap_enabled = enabled != 0;
}

void voxel_renderer_set_lod1_section_skip(int enabled) {
    lod1_section_skip_enabled = enabled != 0;
}
void voxel_renderer_set_lod1_probe_cache(int enabled) {
    lod1_probe_cache_enabled = enabled != 0;
}

static void apply_render_dist(uint8_t mode) {
    if (ray_budget_override) return;
    if (mode >= RENDER_DIST_COUNT) mode = RENDER_DIST_NORMAL;
    ray_max_steps = render_dist_presets[mode].steps;
    ray_fog_distance = render_dist_presets[mode].fog;
    ray_inv_fog = 1.0f / render_dist_presets[mode].fog;
    ray_fog_start = FOG_START_FRACTION * render_dist_presets[mode].fog;
    ray_inv_fog_span = 1.0f / (render_dist_presets[mode].fog - ray_fog_start);
    ray_lod_distance = render_dist_presets[mode].lod;
    section_skip_enabled = render_dist_presets[mode].skip_empty;
    /* Entry-vertical follows the same preset: FAR only (skip_empty=1). SHORT /
       NORMAL keep both OFF, preserving step-budget reach (a skip covers many
       cells in 1 budget step) and avoiding entry-test cost on short budgets �
       the same reason the section skip is preset-gated (PERFORMANCE.md
       Iteration 15). */
    lod0_section_entry_vertical_enabled = render_dist_presets[mode].skip_empty;
    /* Column-range rides FAR only. The skip simulates every skipped cell (one
       DDA step per cell), so on SHORT (18/9) and NORMAL (30/24) it is pure
       added work (+58..+125% / +16..+49% host, interleaved median), while on
       FAR (160/96) it wins (-0.1..-11%). Bit-exact simulation => 0px, proven
       by tests/column_range_gate.c (ON vs OFF identical). TINY likewise OFF. */
    lod0_column_range_skip_enabled = (mode == RENDER_DIST_FAR) ? 1 : 0;
}

static uint32_t render_buffer[MAX_RENDER * MAX_RENDER];
static uint8_t texture_atlas[ATLAS_BYTES];
static int atlas_loaded = 0;
static int atlas_is_rgba = 0;
#ifdef MINENANO_TESTING
static int testing_shade_pixel_probe = 0;
static int testing_renderer_draw_serial = 0;
#endif

typedef struct {
    uint8_t *pixels;
    int width;
    int height;
    size_t bytes;
    int status; /* 0 not requested, 1 loaded, -1 failed (log once). */
} VisualSheet;

static VisualSheet visual_ui_sheet;
static VisualSheet visual_item_sheet;
static VisualSheet visual_font_sheet;
static VisualSheet visual_environment_sheet;
static VisualSheet visual_particle_sheet;
static int visual_catalog_enabled = 0;
static char visual_catalog_directory[512];

static int render_width = DEFAULT_RENDER;
static int render_height = DEFAULT_RENDER;

static uint16_t *scale_lut_x = NULL;
static uint16_t *scale_lut_y = NULL;
static int scale_lut_width = 0;
static int scale_lut_height = 0;
static int scale_lut_source_width = 0;
static int scale_lut_source_height = 0;

int voxel_renderer_width(void) { return render_width; }
int voxel_renderer_height(void) { return render_height; }

void voxel_renderer_set_size(int width, int height) {
    int floor = MIN_RENDER;
#ifdef MINENANO_TESTING
    /* Cycle-2 experiment: sub-120 AUTO rungs (96/88/80). Test builds only;
       shipping compiles the branch out and keeps the 96 floor. The harness
       enables this explicitly; the game and the diagnostics battery never do. */
    if (low_res_floor_enabled) floor = 80;
#endif
    if (width < floor) width = floor;
    if (width > MAX_RENDER) width = MAX_RENDER;
    if (height < floor) height = floor;
    if (height > MAX_RENDER) height = MAX_RENDER;
    render_width = width;
    render_height = height;
}

void voxel_renderer_shutdown(void) {
    voxel_renderer_disable_visual_catalog();
    free(scale_lut_x);
    free(scale_lut_y);
    scale_lut_x = NULL;
    scale_lut_y = NULL;
    scale_lut_width = 0;
    scale_lut_height = 0;
}

/* Grows the scaling lookup tables with the framebuffer, so any display
   geometry works instead of the previous fixed 240-entry arrays. */
static void ensure_scale_lut(int fb_width, int fb_height) {
    if (scale_lut_x && scale_lut_width == fb_width &&
        scale_lut_height == fb_height &&
        scale_lut_source_width == render_width &&
        scale_lut_source_height == render_height) return;
    uint16_t *new_x = (uint16_t *)malloc((size_t)fb_width * sizeof(uint16_t));
    uint16_t *new_y = (uint16_t *)malloc((size_t)fb_height * sizeof(uint16_t));
    if (!new_x || !new_y) {
        free(new_x);
        free(new_y);
        return;
    }
    for (int x = 0; x < fb_width; ++x) {
        int source = x * render_width / fb_width;
        if (source >= render_width) source = render_width - 1;
        new_x[x] = (uint16_t)source;
    }
    for (int y = 0; y < fb_height; ++y) {
        int source = y * render_height / fb_height;
        if (source >= render_height) source = render_height - 1;
        new_y[y] = (uint16_t)source;
    }
    free(scale_lut_x);
    free(scale_lut_y);
    scale_lut_x = new_x;
    scale_lut_y = new_y;
    scale_lut_width = fb_width;
    scale_lut_height = fb_height;
    scale_lut_source_width = render_width;
    scale_lut_source_height = render_height;
}

static int ppm_token(FILE *file, char *token, size_t capacity) {
    int ch;
    do {
        ch = fgetc(file);
        if (ch == '#') {
            do { ch = fgetc(file); } while (ch != '\n' && ch != EOF);
        }
    } while (ch != EOF && (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'));
    if (ch == EOF || capacity < 2) return 0;
    size_t length = 0;
    do {
        if (length + 1 >= capacity) return 0;
        token[length++] = (char)ch;
        ch = fgetc(file);
    } while (ch != EOF && ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n');
    token[length] = '\0';
    return 1;
}

int voxel_renderer_load_atlas(const char *path) {
    char token[32];
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    /* Accept legacy binary PPM (P6, RGB) and PAM (P7, RGB_ALPHA). */
    if (!ppm_token(file, token, sizeof(token))) {
        fclose(file);
        return 0;
    }
    int width = 0, height = 0, depth = 3;
    if (token[0] == 'P' && token[1] == '6' && token[2] == '\0') {
        char width_str[16], height_str[16], max_str[8];
        const int header_ok =
            ppm_token(file, width_str, sizeof(width_str)) &&
            ppm_token(file, height_str, sizeof(height_str)) &&
            ppm_token(file, max_str, sizeof(max_str));
        if (!header_ok) { fclose(file); return 0; }
        width = atoi(width_str);
        height = atoi(height_str);
        depth = 3;
        /* Single whitespace byte separates the P6 header from pixels. */
    } else if (token[0] == 'P' && token[1] == '7' && token[2] == '\0') {
        int saw_end = 0;
        while (ppm_token(file, token, sizeof(token))) {
            if (strcmp(token, "ENDHDR") == 0) {
                saw_end = 1;
                break;
            }
            if (strcmp(token, "WIDTH") == 0) {
                if (!ppm_token(file, token, sizeof(token))) break;
                width = atoi(token);
            } else if (strcmp(token, "HEIGHT") == 0) {
                if (!ppm_token(file, token, sizeof(token))) break;
                height = atoi(token);
            } else if (strcmp(token, "DEPTH") == 0) {
                if (!ppm_token(file, token, sizeof(token))) break;
                depth = atoi(token);
            }
        }
        if (!saw_end) { fclose(file); return 0; }
    } else {
        fclose(file);
        return 0;
    }
    if (width != ATLAS_WIDTH || height != ATLAS_HEIGHT ||
        (depth != 3 && depth != 4)) {
        fclose(file);
        return 0;
    }
    atlas_is_rgba = (depth == 4);
    const size_t expected = (size_t)ATLAS_WIDTH * ATLAS_HEIGHT * (size_t)depth;
    if (expected > sizeof(texture_atlas)) {
        fclose(file);
        return 0;
    }
    const size_t read = fread(texture_atlas, 1, expected, file);
    const int has_extra = fgetc(file);
    fclose(file);
    atlas_loaded = (read == expected && has_extra == EOF);
    if (!atlas_loaded) atlas_is_rgba = 0;
    return atlas_loaded;
}

static int visual_sheet_load(VisualSheet *sheet, const char *name,
                             int expected_width, int expected_height) {
    if (sheet->status != 0) return sheet->status > 0;
    sheet->status = -1;
    char path[768];
    const int path_len = snprintf(path, sizeof(path), "%s/%s",
                                  visual_catalog_directory, name);
    if (path_len < 0 || (size_t)path_len >= sizeof(path)) {
        (void)fprintf(stderr, "visual catalog: path too long for %s\n", name);
        return 0;
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
        (void)fprintf(stderr,
                      "visual catalog: cannot open %s; using existing renderer\n",
                      path);
        return 0;
    }
    char token[32];
    if (!ppm_token(file, token, sizeof(token)) || strcmp(token, "P7") != 0) {
        (void)fprintf(stderr,
                      "visual catalog: invalid PAM header in %s; using existing renderer\n",
                      path);
        fclose(file);
        return 0;
    }
    int width = 0, height = 0, depth = 0, maxval = 0, end_header = 0;
    while (ppm_token(file, token, sizeof(token))) {
        if (strcmp(token, "ENDHDR") == 0) { end_header = 1; break; }
        if (strcmp(token, "WIDTH") == 0) {
            if (!ppm_token(file, token, sizeof(token))) break;
            width = atoi(token);
        } else if (strcmp(token, "HEIGHT") == 0) {
            if (!ppm_token(file, token, sizeof(token))) break;
            height = atoi(token);
        } else if (strcmp(token, "DEPTH") == 0) {
            if (!ppm_token(file, token, sizeof(token))) break;
            depth = atoi(token);
        } else if (strcmp(token, "MAXVAL") == 0) {
            if (!ppm_token(file, token, sizeof(token))) break;
            maxval = atoi(token);
        }
    }
    if (!end_header || width != expected_width || height != expected_height ||
        depth != 4 || maxval != 255) {
        (void)fprintf(stderr,
                      "visual catalog: bad dimensions/format in %s; using existing renderer\n",
                      path);
        fclose(file);
        return 0;
    }
    const size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *pixels = (uint8_t *)malloc(bytes);
    if (!pixels) {
        (void)fprintf(stderr,
                      "visual catalog: out of memory for %s; using existing renderer\n",
                      path);
        fclose(file);
        return 0;
    }
    const size_t read = fread(pixels, 1, bytes, file);
    const int has_extra = fgetc(file);
    fclose(file);
    if (read != bytes || has_extra != EOF) {
        (void)fprintf(stderr,
                      "visual catalog: truncated/extra data in %s; using existing renderer\n",
                      path);
        free(pixels);
        return 0;
    }
    sheet->pixels = pixels;
    sheet->width = width;
    sheet->height = height;
    sheet->bytes = bytes;
    sheet->status = 1;
    return 1;
}

int voxel_renderer_enable_visual_catalog(const char *directory) {
    if (!directory || !directory[0] || strlen(directory) >=
        sizeof(visual_catalog_directory)) return 0;
    voxel_renderer_disable_visual_catalog();
    (void)snprintf(visual_catalog_directory, sizeof(visual_catalog_directory),
                   "%s", directory);
    visual_catalog_enabled = 1;
    return 1;
}

void voxel_renderer_disable_visual_catalog(void) {
    free(visual_ui_sheet.pixels);
    free(visual_item_sheet.pixels);
    free(visual_font_sheet.pixels);
    free(visual_environment_sheet.pixels);
    free(visual_particle_sheet.pixels);
    memset(&visual_ui_sheet, 0, sizeof(visual_ui_sheet));
    memset(&visual_item_sheet, 0, sizeof(visual_item_sheet));
    memset(&visual_font_sheet, 0, sizeof(visual_font_sheet));
    memset(&visual_environment_sheet, 0, sizeof(visual_environment_sheet));
    memset(&visual_particle_sheet, 0, sizeof(visual_particle_sheet));
    voxel_sky_set_catalog_environment(NULL, 0, 0);
    visual_catalog_enabled = 0;
    visual_catalog_directory[0] = '\0';
}

uint32_t voxel_renderer_visual_catalog_bytes(void) {
    const size_t bytes = visual_ui_sheet.bytes + visual_item_sheet.bytes +
                         visual_font_sheet.bytes +
                         visual_environment_sheet.bytes +
                         visual_particle_sheet.bytes;
    return bytes > UINT32_MAX ? UINT32_MAX : (uint32_t)bytes;
}

static int visual_ensure_ui(void) {
    return visual_catalog_enabled &&
           visual_sheet_load(&visual_ui_sheet, "minenano-ui.pam", 128, 64);
}

static int visual_ensure_items(void) {
    return visual_catalog_enabled &&
           visual_sheet_load(&visual_item_sheet, "minenano-items.pam", 256, 96);
}

static int visual_ensure_font(void) {
    return visual_catalog_enabled &&
           visual_sheet_load(&visual_font_sheet, "minenano-font.pam", 128, 48);
}

static int visual_ensure_environment(void) {
    return visual_catalog_enabled &&
           visual_sheet_load(&visual_environment_sheet,
                             "minenano-environment.pam", 128, 48);
}

static int visual_ensure_particles(void) {
    return visual_catalog_enabled &&
           visual_sheet_load(&visual_particle_sheet,
                             "minenano-particles.pam", 128, 48);
}

static uint32_t visual_pixel(const VisualSheet *sheet, unsigned tile,
                             int columns, int cell, int sx, int sy,
                             uint32_t tint) {
    const int x = (int)(tile % (unsigned)columns) * cell + sx;
    const int y = (int)(tile / (unsigned)columns) * cell + sy;
    const size_t offset = ((size_t)y * (size_t)sheet->width + (size_t)x) * 4u;
    const uint8_t *const p = sheet->pixels + offset;
    if (p[3] < 128) return UINT32_MAX;
    if (tint != 0u) {
        return ((((uint32_t)p[0] * ((tint >> 16) & 255u) / 255u) << 16) |
                (((uint32_t)p[1] * ((tint >> 8) & 255u) / 255u) << 8) |
                ((uint32_t)p[2] * (tint & 255u) / 255u));
    }
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

static void visual_draw_tile(Fbdev *fb, const VisualSheet *sheet,
                             unsigned tile, int columns, int cell,
                             int x, int y, int width, int height,
                             uint32_t tint) {
    if (!sheet->pixels || width <= 0 || height <= 0) return;
    for (int dy = 0; dy < height; ++dy) {
        const int py = y + dy;
        if (py < 0 || py >= fb->height) continue;
        uint32_t *const row = fb->pixels + (size_t)py * (size_t)fb->width;
        const int sy = dy * cell / height;
        for (int dx = 0; dx < width; ++dx) {
            const int px = x + dx;
            if (px < 0 || px >= fb->width) continue;
            const uint32_t color = visual_pixel(sheet, tile, columns, cell,
                                               dx * cell / width, sy, tint);
            if (color != UINT32_MAX) row[px] = color;
        }
    }
}

static int visual_draw_panel(Fbdev *fb, int x, int y, int width, int height) {
    if (!visual_ensure_ui()) return 0;
    for (int dy = 0; dy < height; dy += 16)
        for (int dx = 0; dx < width; dx += 16)
            visual_draw_tile(fb, &visual_ui_sheet, 0, 8, 16, x + dx, y + dy,
                             width - dx < 16 ? width - dx : 16,
                             height - dy < 16 ? height - dy : 16, 0u);
    return 1;
}

static int visual_draw_ui_asset(Fbdev *fb, unsigned tile, int x, int y,
                                int width, int height) {
    if (!visual_ensure_ui()) return 0;
    visual_draw_tile(fb, &visual_ui_sheet, tile, 8, 16, x, y, width, height,
                     0u);
    return 1;
}

static int visual_draw_font_character(Fbdev *fb, int x, int y, char character,
                                      uint32_t color, int scale) {
    if (!visual_ensure_font()) return 0;
    if (character >= 'a' && character <= 'z')
        character = (char)(character - 'a' + 'A');
    if (character < ' ' || character > '~') return 0;
    const unsigned tile = (unsigned)(character - ' ');
    /* The generated source sheet mirrors the embedded 3x5 HUD metrics. */
    for (int row = 0; row < 5; ++row)
        for (int col = 0; col < 3; ++col) {
            const int sx = 2 + col;
            const int sy = 1 + row;
            if (visual_pixel(&visual_font_sheet, tile, 16, 8, sx, sy, 0u) ==
                UINT32_MAX) continue;
            for (int oy = 0; oy < scale; ++oy) {
                const int py = y + row * scale + oy;
                if (py < 0 || py >= fb->height) continue;
                uint32_t *const pixels =
                    fb->pixels + (size_t)py * (size_t)fb->width;
                for (int ox = 0; ox < scale; ++ox) {
                    const int px = x + col * scale + ox;
                    if (px >= 0 && px < fb->width) pixels[px] = color;
                }
            }
        }
    return 1;
}

/* Materials whose atlas detail layer is neutral � grass and foliage, the two
   families the era tinted. Kept in one place because the same list has to
   answer three questions: whether a world face multiplies its tint, whether
   the held cube does, and whether a hotbar icon does. */
static int material_is_neutral(uint8_t id) {
    return id == BLOCK_GRASS || id == BLOCK_LEAVES ||
           id == BLOCK_BIRCH_LEAVES || id == BLOCK_SPRUCE_LEAVES;
}

/* Wears the biome tint the way the era's colormap did: the atlas tile is a
   neutral detail layer, so the tint *multiplies* it and the mottle survives at
   full contrast. A fixed-weight blend � the honest model for a face that has no
   texels to preserve � pulls every texel a third of the way toward one green,
   which is how a mottled tile turns into a flat one. */
static Color tint_neutral(Color base, uint32_t tint) {
    const int tr = (int)((tint >> 16) & 0xffu);
    const int tg = (int)((tint >> 8) & 0xffu);
    const int tb = (int)(tint & 0xffu);
    Color out;
    out.r = (uint8_t)(((int)base.r * tr) / 255);
    out.g = (uint8_t)(((int)base.g * tg) / 255);
    out.b = (uint8_t)(((int)base.b * tb) / 255);
    return out;
}

/* The biome tint for a pixel that has no position: a hotbar icon and the held
   cube stand at the player, not at a column, so they wear the colour of the
   default biome. Nothing in the world path calls this � a world face knows
   where it is and asks biome_tint instead. */
static uint32_t item_tint(uint8_t id) {
    if (id == BLOCK_GRASS) return worldgen_grass_tint((uint8_t)BIOME_PLAINS);
    if (id == BLOCK_LEAVES || id == BLOCK_BIRCH_LEAVES ||
        id == BLOCK_SPRUCE_LEAVES)
        return worldgen_leaf_tint((uint8_t)BIOME_PLAINS);
    return 0u;
}

/* Flat material colours, which an untextured distant face is drawn in. The two
   tinted families are stored as the base apply_tint's blend has to start from
   to end on the colour their texture lands on after the colormap multiply, so
   the flat fill and the textured field it meets at the texture cutoff agree
   instead of stepping.

   Every value here is now the measured mean albedo of its tile over the opaque
   texels (`scripts/generate_texture_atlas.py` output), with the biome tint
   applied for the two neutral families. The table used to be hand-tuned and had
   drifted: the flat grass was 0.68 of the plains tint where the textured grass
   averaged 0.80, so the two disagreed by 18% at the cutoff. Note that the
   visible effect of this table is nil in the shipping presets � the texture
   cutoff equals the fog end, so the face that would wear a flat colour is
   already the fog colour � which is exactly why it was worth keeping honest
   rather than hand-tuned. */
static Color block_color(uint8_t id) {
    switch (id) {
        case BLOCK_GRASS: return (Color){94, 122, 58};
        case BLOCK_DIRT: return (Color){130, 93, 60};
        case BLOCK_STONE: return (Color){125, 125, 125};
        case BLOCK_WOOD: return (Color){144, 104, 64};
        case BLOCK_LEAVES: return (Color){79, 114, 31};
        case BLOCK_PLANKS: return (Color){178, 138, 84};
        case BLOCK_SAND: return (Color){223, 211, 159};
        case BLOCK_WATER:
        case BLOCK_FLOWING_WATER: return (Color){33, 76, 187};
        case BLOCK_STATIONARY_LAVA:
        case BLOCK_FLOWING_LAVA: return (Color){235, 100, 30};
        case BLOCK_BEDROCK: return (Color){52, 56, 62};
        case BLOCK_CACTUS: return (Color){66, 144, 52};
        case BLOCK_COBBLESTONE: return (Color){118, 118, 120};
        case BLOCK_COAL_ORE: return (Color){107, 107, 109};
        case BLOCK_IRON_ORE: return (Color){145, 138, 132};
        case BLOCK_GOLD_ORE: return (Color){155, 145, 110};
        case BLOCK_DIAMOND_ORE: return (Color){128, 148, 152};
        case BLOCK_REDSTONE_ORE:
        case BLOCK_LIT_REDSTONE_ORE: return (Color){160, 110, 110};
        case BLOCK_LAPIS_ORE: return (Color){115, 120, 150};
        case BLOCK_SNOW_LAYER:
        case BLOCK_SNOW_BLOCK: return (Color){240, 244, 248};
        case BLOCK_ICE: return (Color){148, 196, 222};
        case BLOCK_SANDSTONE: return (Color){216, 204, 156};
        case BLOCK_GRAVEL: return (Color){136, 128, 126};
        case BLOCK_CLAY: return (Color){160, 166, 178};
        case BLOCK_SPRUCE_WOOD: return (Color){75, 54, 33};
        case BLOCK_BIRCH_WOOD: return (Color){215, 212, 198};
        case BLOCK_GLASS: return (Color){196, 226, 234};
        case BLOCK_BRICKS: return (Color){156, 92, 74};
        case BLOCK_MOSSY_COBBLESTONE: return (Color){105, 122, 105};
        case BLOCK_OBSIDIAN: return (Color){32, 24, 48};
        case BLOCK_BOOKSHELF: return (Color){152, 118, 76};
        case BLOCK_WOOL: return (Color){220, 220, 220};
        case BLOCK_TNT: return (Color){180, 60, 50};
        case BLOCK_TORCH: return (Color){255, 210, 80};
        case BLOCK_FIRE: return (Color){245, 120, 30};
        case BLOCK_PUMPKIN:
        case BLOCK_JACK_O_LANTERN: return (Color){216, 128, 40};
        case BLOCK_NETHERRACK: return (Color){120, 50, 50};
        case BLOCK_NETHER_BRICK: return (Color){110, 42, 44};
        case BLOCK_SOUL_SAND: return (Color){100, 75, 60};
        case BLOCK_GLOWSTONE: return (Color){210, 180, 110};
        case BLOCK_NETHER_PORTAL: return (Color){140, 60, 200};
        case BLOCK_FARMLAND: return (Color){90, 60, 40};
        case BLOCK_CROPS: return (Color){130, 180, 60};
        case BLOCK_SUGAR_CANE: return (Color){110, 180, 75};
        case BLOCK_DANDELION: return (Color){255, 230, 50};
        case BLOCK_ROSE: return (Color){230, 45, 45};
        case BLOCK_BROWN_MUSHROOM: return (Color){160, 120, 80};
        case BLOCK_RED_MUSHROOM: return (Color){220, 50, 50};
        case BLOCK_TALL_GRASS: return (Color){100, 145, 60};
        case BLOCK_DEAD_BUSH: return (Color){145, 110, 65};
        case BLOCK_GOLD_BLOCK: return (Color){245, 215, 60};
        case BLOCK_IRON_BLOCK: return (Color){215, 215, 215};
        case BLOCK_DIAMOND_BLOCK: return (Color){120, 235, 235};
        case BLOCK_LAPIS_BLOCK: return (Color){45, 75, 180};
        default: {
            /* Readable palette fallback for launches where the external PPM
               is missing; the atlas path supplies the per-block texture. */
            static const Color fallback[] = {
                {75, 145, 58}, {143, 105, 67}, {134, 131, 122},
                {186, 163, 119}, {184, 68, 53}, {62, 119, 169},
                {208, 169, 66}, {188, 188, 185}, {54, 56, 83},
                {116, 51, 36}, {206, 215, 222}, {64, 161, 179},
                {91, 126, 71}, {159, 119, 78}, {219, 130, 46},
                {207, 78, 52}
            };
            return fallback[id % (sizeof(fallback) / sizeof(fallback[0]))];
        }
    }
}

static unsigned tile_for_block(uint8_t id, int axis, int step) {
    switch (id) {
        case BLOCK_GRASS:
            return axis == 1 ? (step < 0 ? 0u : 2u) : 1u;
        case BLOCK_DIRT: return 2u;
        case BLOCK_STONE: return 3u;
        case BLOCK_WOOD: return axis == 1 ? 5u : 4u;
        case BLOCK_LEAVES: return 6u;
        case BLOCK_PLANKS: return 7u;
        case BLOCK_SAND: return 8u;
        case BLOCK_WATER: return 9u;
        case BLOCK_COBBLESTONE: return 10u;
        case BLOCK_COAL_ORE: return 11u;
        /* Appended face tiles keep the original block-ID tile coordinates
           stable while giving Beta blocks their characteristic top/front. */
        case BLOCK_SANDSTONE:
            return axis == 1 ? (step < 0 ? 97u : 98u) : 24u;
        case BLOCK_BOOKSHELF:
            return axis == 1 ? 7u : 47u;
        case BLOCK_CRAFTING_TABLE:
            return axis == 1 ? 99u : 100u;
        case BLOCK_FURNACE:
            return axis == 1 ? 101u : (axis == 2 && step > 0 ? 103u : 102u);
        case BLOCK_LIT_FURNACE:
            return axis == 1 ? 101u : (axis == 2 && step > 0 ? 105u : 104u);
        case BLOCK_PUMPKIN:
            return axis == 1 ? 106u : 107u;
        case BLOCK_JACK_O_LANTERN:
            return axis == 1 ? 106u : (axis == 2 && step > 0 ? 108u : 107u);
        case BLOCK_DISPENSER:
            return axis == 2 && step > 0 ? 109u : 23u;
        /* The cactus wears its ribbed column on the sides and the fleshy
           crown (tile 127) on the top and bottom faces. */
        case BLOCK_CACTUS:
            return axis == 1 ? 127u : 81u;
        /* Bedrock has its own blotched tile in the cell of the technical
           moving block, which is never drawn. */
        case BLOCK_BEDROCK: return 36u;
        /* Species timber and foliage. These live in the atlas' free tiles
           (110, 111, 122..125) because every block id below 110 already owns
           a tile and 112..121 are the mining crack stages. */
        case BLOCK_BIRCH_WOOD:
            return axis == 1 ? (step < 0 ? 111u : 110u) : 110u;
        case BLOCK_BIRCH_LEAVES: return 124u;
        case BLOCK_SPRUCE_WOOD:
            return axis == 1 ? (step < 0 ? 123u : 122u) : 122u;
        case BLOCK_SPRUCE_LEAVES: return 125u;
        /* Nether brick wears the bricks tile: the atlas needs no new art,
           so no capture moves when fortresses arrive. */
        case BLOCK_NETHER_BRICK: return 45u;
        /* New stable IDs map to their own original procedural atlas tile. */
        default: return id < BLOCK_COUNT ? (unsigned)id : 3u;
    }
}

static uint32_t pack(Color c) {
    return ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b;
}

static Color atlas_sample(unsigned tile, int tx, int ty) {
    const int stride = atlas_is_rgba ? 4 : 3;
    const size_t offset =
        ((size_t)(tile / ATLAS_COLUMNS * TILE_SIZE + (unsigned)ty) * ATLAS_WIDTH +
         (size_t)(tile % ATLAS_COLUMNS * TILE_SIZE + (unsigned)tx)) * (size_t)stride;
    return (Color){texture_atlas[offset], texture_atlas[offset + 1],
                   texture_atlas[offset + 2]};
}

static int atlas_alpha(unsigned tile, int tx, int ty) {
    if (!atlas_is_rgba) return 255;
    const size_t offset =
        ((size_t)(tile / ATLAS_COLUMNS * TILE_SIZE + (unsigned)ty) * ATLAS_WIDTH +
         (size_t)(tile % ATLAS_COLUMNS * TILE_SIZE + (unsigned)tx)) * 4u + 3u;
    return texture_atlas[offset];
}

/* The tile an icon or the held cube shows for a block. Neither is
   tile_for_block(id, 1, 1) for grass, because that names the bottom face and a
   grass block's bottom is bare soil: the 8x8 icon shows the top and reads as
   grass, and the held cube, which has the room, shows the side and reads as a
   block � soil wearing the overhang. */
static unsigned item_tile(uint8_t id, int held_cube) {
    if (id == BLOCK_GRASS)
        return held_cube ? GRASS_SIDE_TILE : GRASS_TOP_TILE;
    /* Inventory, hand, break and drop icons show a log's bark side rather
       than its growth-ring top. World faces still use tile_for_block. */
    if (id == BLOCK_WOOD || id == BLOCK_BIRCH_WOOD || id == BLOCK_SPRUCE_WOOD)
        return tile_for_block(id, 0, 1);
    return tile_for_block(id, 1, 1);
}

/* Which atlas texels are a neutral detail layer, and so the only ones a biome
   tint is allowed to multiply: a grass top, the overhang of a grass side (the
   same mask the world path asks), and the three leaf tiles. Soil, stone and the
   plants the era never tinted carry their own colour and are in no list. */
static int texel_is_neutral(unsigned tile, int tx, int ty) {
    if (tile == GRASS_TOP_TILE) return 1;
    if (tile == GRASS_SIDE_TILE)
        return atlas_alpha(GRASS_FRINGE_TILE, tx, ty) >= 128;
    return tile == 6u || tile == 124u || tile == 125u;
}

/* One texel, as an icon, the held cube or a break fragment draws it: the
   colormap multiply where the texel is neutral, untouched everywhere else. */
static Color tinted_texel(uint8_t id, unsigned tile, int tx, int ty) {
    const Color sample = atlas_sample(tile, tx, ty);
    const uint32_t tint = item_tint(id);
    if (tint == 0u || !texel_is_neutral(tile, tx, ty)) return sample;
    return tint_neutral(sample, tint);
}

static int block_is_cutout(uint8_t id) {
    switch (id) {
        case BLOCK_LEAVES:
        case BLOCK_BIRCH_LEAVES:
        case BLOCK_SPRUCE_LEAVES:
        case BLOCK_SAPLING:
        case BLOCK_GLASS:
        case BLOCK_POWERED_RAIL:
        case BLOCK_DETECTOR_RAIL:
        case BLOCK_COBWEB:
        case BLOCK_TALL_GRASS:
        case BLOCK_DEAD_BUSH:
        case BLOCK_DANDELION:
        case BLOCK_ROSE:
        case BLOCK_BROWN_MUSHROOM:
        case BLOCK_RED_MUSHROOM:
        case BLOCK_TORCH:
        case BLOCK_REDSTONE_WIRE:
        case BLOCK_CROPS:
        case BLOCK_REDSTONE_TORCH_OFF:
        case BLOCK_REDSTONE_TORCH_ON:
        case BLOCK_LADDER:
        case BLOCK_RAIL:
        case BLOCK_SUGAR_CANE:
        case BLOCK_FIRE:
            return 1;
        default:
            return 0;
    }
}

/* Thin props rendered as diagonal/centre quads instead of cube faces. */
static int block_is_cross(uint8_t id) {
    switch (id) {
        case BLOCK_SAPLING:
        case BLOCK_TALL_GRASS:
        case BLOCK_DEAD_BUSH:
        case BLOCK_DANDELION:
        case BLOCK_ROSE:
        case BLOCK_BROWN_MUSHROOM:
        case BLOCK_RED_MUSHROOM:
        case BLOCK_CROPS:
        case BLOCK_SUGAR_CANE:
        case BLOCK_COBWEB:
        case BLOCK_FIRE:
            return 1;
        default:
            return 0;
    }
}

static int block_is_torch(uint8_t id) {
    return id == BLOCK_TORCH || id == BLOCK_REDSTONE_TORCH_OFF ||
           id == BLOCK_REDSTONE_TORCH_ON;
}

static int block_is_flat(uint8_t id) {
    return id == BLOCK_RAIL || id == BLOCK_POWERED_RAIL ||
           id == BLOCK_DETECTOR_RAIL || id == BLOCK_REDSTONE_WIRE;
}

/* block_is_water() comes from game.h, so the renderer's idea of water and
   the simulation's idea of water can never disagree. */

static uint32_t shade(Color c, float light, float fog, uint32_t fog_color) {
    const float fog_r = (float)((fog_color >> 16) & 0xffu);
    const float fog_g = (float)((fog_color >> 8) & 0xffu);
    const float fog_b = (float)(fog_color & 0xffu);
    const float r = (float)c.r * light * (1.0f - fog) + fog_r * fog;
    const float g = (float)c.g * light * (1.0f - fog) + fog_g * fog;
    const float b = (float)c.b * light * (1.0f - fog) + fog_b * fog;
    const int ri = r > 255.0f ? 255 : (r < 0.0f ? 0 : (int)r);
    const int gi = g > 255.0f ? 255 : (g < 0.0f ? 0 : (int)g);
    const int bi = b > 255.0f ? 255 : (b < 0.0f ? 0 : (int)b);
    return ((uint32_t)ri << 16) | ((uint32_t)gi << 8) | (uint32_t)bi;
}

/* Weight is 0..256 so the whole blend is multiplies and a shift; the previous
   per-channel integer division cost more than the rest of the sky pass. */
static uint32_t lerp_rgb(uint32_t from, uint32_t to, int weight) {
    const int back = 256 - weight;
    const int r = (((int)((from >> 16) & 0xffu) * back) +
                   ((int)((to >> 16) & 0xffu) * weight)) >> 8;
    const int g = (((int)((from >> 8) & 0xffu) * back) +
                   ((int)((to >> 8) & 0xffu) * weight)) >> 8;
    const int b = (((int)(from & 0xffu) * back) +
                   ((int)(to & 0xffu) * weight)) >> 8;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

#define UNDERWATER 0x18407cu
#define OUTLINE 0x101010u
/* 0..256 weight of the background sample blended behind translucent water.
   Beta 1.7.3's still water reads as a strong, nearly opaque blue from above
   (reference deep band #162297); 96/256 washed the surface toward whatever
   was behind it until open water rendered almost sky-coloured (audit 5.9).
   48/256 keeps the floor visible in the shallows while the surface stays
   blue to the horizon instead of milky cyan (beach/water captures). Each
   step (96->64->48) moved water pixels only. Zero FPS impact. */
#define WATER_BLEND 48

/* ------------------------------------------------------------------------- */
/* HUD primitives                                                            */
/* ------------------------------------------------------------------------- */

static void rectangle(Fbdev *fb, int x, int y, int width, int height,
                      uint32_t color) {
    if (y + height <= 0 || x + width <= 0) return;
    const int y0 = y < 0 ? 0 : y;
    const int x0 = x < 0 ? 0 : x;
    const int y1 = y + height < fb->height ? y + height : fb->height;
    const int x1 = x + width < fb->width ? x + width : fb->width;
    for (int py = y0; py < y1; ++py) {
        uint32_t *row = &fb->pixels[(size_t)py * fb->width];
        for (int px = x0; px < x1; ++px) row[px] = color;
    }
}

static const uint8_t *glyph_for(char character) {
    static const uint8_t glyphs[44][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7},
        {5,5,7,1,1}, {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1},
        {7,5,7,5,7}, {7,5,7,1,7},
        {2,5,7,5,5}, {6,5,6,5,6}, {3,4,4,4,3}, {6,5,5,5,6},
        {7,4,6,4,7}, {7,4,6,4,4}, {3,4,5,5,3}, {5,5,7,5,5},
        {7,2,2,2,7}, {1,1,1,5,2}, {5,5,6,5,5}, {4,4,4,4,7},
        {5,7,7,5,5}, {5,7,7,7,5}, {2,5,5,5,2}, {6,5,6,4,4},
        {2,5,5,7,3}, {6,5,6,5,5}, {3,4,2,1,6}, {7,2,2,2,2},
        {5,5,5,5,7}, {5,5,5,5,2}, {5,5,7,7,5}, {5,5,2,5,5},
        {5,5,2,2,2}, {7,1,2,4,7},
        {3,2,2,2,3}, {6,2,2,2,6}, /* '[' and ']' */
        {4,2,1,2,4}, {1,2,4,2,1}, /* '>' and '<' */
        {0,0,7,0,0}, {0,0,0,0,2}, /* '-' and '.' */
        {1,1,2,4,4}, {0,2,7,2,0}  /* '/' and '+' */
    };
    /* Lowercase folds to uppercase. The font has no lowercase glyphs, and a
       character with no glyph draws NOTHING while still advancing the cursor,
       so a stray lowercase letter in a UI string used to leave a silent
       4-px hole instead of an error. Folding removes the whole class. */
    if (character >= 'a' && character <= 'z')
        character = (char)(character - 'a' + 'A');
    if (character >= '0' && character <= '9') return glyphs[character - '0'];
    if (character >= 'A' && character <= 'Z')
        return glyphs[10 + character - 'A'];
    switch (character) {
        case '[': return glyphs[36];
        case ']': return glyphs[37];
        case '>': return glyphs[38];
        case '<': return glyphs[39];
        case '-': return glyphs[40];
        case '.': return glyphs[41];
        /* '/' and '+' are load-bearing: the equipped-tool label is
           "DIA PICK 1562/1562", the craft pane reads "PLANKS 02/03" and the
           loading screen "12/25 COLUMNS", and the inventory hint is
           "UPDN ITEMS L+R SLOT A PIN B CLOSE". Without the two glyphs every
           one of those drew a hole where the separator should be. */
        case '/': return glyphs[42];
        case '+': return glyphs[43];
        default: return NULL;
    }
}

static void draw_text(Fbdev *fb, int x, int y, const char *text,
                      uint32_t color, int scale) {
    for (const char *cursor = text; *cursor; ++cursor) {
        if (*cursor == ' ') { x += 4 * scale; continue; }
        if (*cursor == ':') {
            rectangle(fb, x + scale, y + scale, scale, scale, color);
            rectangle(fb, x + scale, y + 3 * scale, scale, scale, color);
            x += 3 * scale;
            continue;
        }
        if (*cursor == '*') {
            rectangle(fb, x + scale, y + scale, 2 * scale, 2 * scale, color);
            x += 4 * scale;
            continue;
        }
        if (visual_draw_font_character(fb, x, y, *cursor, color, scale)) {
            x += 4 * scale;
            continue;
        }
        const uint8_t *glyph = glyph_for(*cursor);
        if (glyph) {
            for (int row = 0; row < 5; ++row)
                for (int col = 0; col < 3; ++col)
                    if (glyph[row] & (1u << (2 - col)))
                        rectangle(fb, x + col * scale, y + row * scale,
                                  scale, scale, color);
        }
        x += 4 * scale;
    }
}

static int text_width(const char *text, int scale) {
    int width = 0;
    for (const char *cursor = text; *cursor; ++cursor)
        /* Match draw_text's advance: ':' is a 3-wide glyph, everything else
           (including the space and '*') advances 4. */
        width += (*cursor == ':') ? 3 * scale : 4 * scale;
    return width;
}

static void draw_text_centered(Fbdev *fb, int y, const char *text,
                               uint32_t color, int scale) {
    draw_text(fb, (fb->width - text_width(text, scale)) / 2, y, text, color,
              scale);
}

/* Draws a run of text on a dark backing bar. Every HUD label that is not
   already inside a panel goes through this: at 240x240 the terrain behind the
   text can be any brightness, and unbacked scale-1 text (a 3x5 glyph, under a
   millimetre wide on the handheld) disappeared against grass or snow. */
static void draw_text_bar(Fbdev *fb, int x, int y, const char *text,
                          uint32_t color, int scale) {
    const int width = text_width(text, scale);
    const int height = 5 * scale;
    if (width <= 0) return;
    rectangle(fb, x - 2, y - 2, width + 3, height + 4, 0x0d151d);
    draw_text(fb, x, y, text, color, scale);
}

static void draw_text_bar_centered(Fbdev *fb, int y, const char *text,
                                   uint32_t color, int scale) {
    draw_text_bar(fb, (fb->width - text_width(text, scale)) / 2, y, text, color,
                  scale);
}

#ifdef MINENANO_AUTO_DEBUG
/* One line of the autonomous build's on-panel progress strip
   (src/game/autodebug.c). Same dark backing bar as every other HUD label, so
   it stays readable over grass, sand or snow: the RG Nano has no shell, so
   this is the only way an operator standing at the device can tell a running
   battery from a hung one. Gated on the diagnostic macro so the shipping
   renderer keeps exactly its previous symbol table and code. */
void voxel_renderer_draw_diagnostic_bar(Fbdev *fb, int x, int y,
                                        const char *text, uint32_t color,
                                        int scale) {
    if (!fb || !text || !fb->pixels) return;
    draw_text_bar(fb, x, y, text, color, scale);
}
#endif

static void draw_number(Fbdev *fb, int x, int y, int value, uint32_t color) {
    static const uint8_t glyphs[10][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7},
        {5,5,7,1,1}, {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1},
        {7,5,7,5,7}, {7,5,7,1,7}
    };
    if (value < 0) value = 0;
    if (value > 99) value = 99;
    const int digit = value < 10 ? 0 : value / 10;
    if (value >= 10) {
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < 3; ++col)
                if (glyphs[digit][row] & (1u << (2 - col)))
                    rectangle(fb, x + col, y + row, 1, 1, color);
    }
    const int ones = value % 10;
    const int offset = value >= 10 ? 4 : 0;
    for (int row = 0; row < 5; ++row)
        for (int col = 0; col < 3; ++col)
            if (glyphs[ones][row] & (1u << (2 - col)))
                rectangle(fb, x + offset + col, y + row, 1, 1, color);
}

/* Tool sprites live in atlas cells the world never samples (8x16 grid
   intact): pickaxe 58, axe 61, shovel 62, sword 86. No scissors sprite, so
   shears keep the cube fallback. Drawn flat (no cube shading), scaled like
   the cube, with the same bob/swing. */
#define TOOL_PICKAXE_TILE 58u
#define TOOL_AXE_TILE 61u
#define TOOL_SHOVEL_TILE 62u
#define TOOL_SWORD_TILE 86u

/* 8x8 tool icon for UI panels: the same sprite the hand draws, subsampled
   16x16 -> 8x8 like draw_item_icon. Kinds without a sprite (shears, hoe —
   the atlas grid is full, see scripts/generate_texture_atlas.py) get a flat
   provisional glyph from the table below instead of nothing, so the UI
   never branches on "has art": every craftable tool draws [ICON] + name. */
static unsigned tool_icon_tile(uint8_t tool_kind) {
    switch (tool_kind) {
        case TOOL_PICKAXE: return TOOL_PICKAXE_TILE;
        case TOOL_AXE: return TOOL_AXE_TILE;
        case TOOL_SHOVEL: return TOOL_SHOVEL_TILE;
        case TOOL_SWORD: return TOOL_SWORD_TILE;
        default: return 0;
    }
}

/* Provisional steel glyphs (same palette as the atlas sprites): shears read
   as crossed blades, the hoe as a shaft with an L blade. Deliberately flat
   and simple — placeholders until the coordinated atlas growth the generator
   comments describe, not final art. */
#define TOOL_GLYPH_STEEL 0xaaaaadu
#define TOOL_GLYPH_LIGHT 0xe0e0e3u
#define TOOL_GLYPH_DARK 0x4c4c50u
#define TOOL_GLYPH_HANDLE 0x8b5a2bu

static uint32_t tool_glyph_pixel(uint8_t tool_kind, int px, int py) {
    if (tool_kind == TOOL_SHEARS) {
        if (px == py) return TOOL_GLYPH_LIGHT;
        if (px + py == 7) return TOOL_GLYPH_STEEL;
        return 0;
    }
    if (tool_kind == TOOL_HOE) {
        if (py >= 1 && py <= 2 && px >= 4 && px <= 7) {
            if (px == 7) return TOOL_GLYPH_DARK;
            return py == 1 ? TOOL_GLYPH_LIGHT : TOOL_GLYPH_STEEL;
        }
        if (py >= 3 && py <= 7 && (px + py == 8 || px + py == 9))
            return TOOL_GLYPH_HANDLE;
        return 0;
    }
    /* The fishing rod: a shaft with the line hanging off its tip. Provisional
       like the shears and the hoe — the atlas grid is full, so it is a glyph
       until the coordinated atlas growth. */
    if (tool_kind == TOOL_ROD) {
        if (py >= 1 && py <= 7 && (px + py == 7 || px + py == 8))
            return TOOL_GLYPH_HANDLE;
        if (px >= 1 && px <= 3 && py == 1 && (px + py) % 2 == 1)
            return TOOL_GLYPH_LIGHT;
        return 0;
    }
    return 0;
}

#ifdef MINENANO_TESTING
/* Icon contract (audit §4): a craftable tool draws an icon — the atlas
   sprite where one exists, the provisional glyph otherwise — so no recipe
   result ever falls back to text-only. The gate walks every tool kind and
   every tool recipe in the catalog against this, and it is the reason the
   draw site needs no "has art" branch. Test builds only. */
int voxel_renderer_tool_icon_has_ink(uint8_t tool_kind) {
    if (tool_icon_tile(tool_kind) != 0) return 1;
    for (int py = 0; py < 8; ++py)
        for (int px = 0; px < 8; ++px)
            if (tool_glyph_pixel(tool_kind, px, py) != 0) return 1;
    return 0;
}
#endif

static const uint32_t PANEL_BG = 0xc6c6c6;
static const uint32_t PANEL_EDGE_LIGHT = 0xffffff;
static const uint32_t PANEL_EDGE = 0x555555;
static const uint32_t PANEL_SLOT_BG = 0x8b8b8b;
static const uint32_t PANEL_SLOT_DARK = 0x373737;
static const uint32_t PANEL_SLOT_LIGHT = 0xffffff;
static const uint32_t PANEL_SLOT_SEL = 0xa5a5a5;
static const uint32_t TEXT_WHITE = 0xf0eedc;
static const uint32_t TEXT_GOLD = 0xffd875;
static const uint32_t TEXT_GOOD = 0x75ff88;
static const uint32_t TEXT_BAD = 0xff8080;
/* Panel-ink pair for the era light panels (audit 5.22): dark labels and
   faint secondary text. Only bare text sitting directly on the panel
   background uses these; text inside dark wells, pills and bars keeps the
   light inks, and HUD-over-world text is untouched. Deepened 2026-10-08:
   0x404040 on 0xc6c6c6 was ~3:1 and washed out at arm's length. */
static const uint32_t TEXT_DARK = 0x1f1f1f;
static const uint32_t TEXT_FAINT = 0x3d3d3d;
/* Verdict inks for light backgrounds: the HUD greens/reds above disappear
   on the panel grey, so pane verdicts, have/need lines and toasts use
   these dark variants instead. Dark bars keep TEXT_GOOD/TEXT_BAD. */
static const uint32_t PANEL_GOOD = 0x1d6b2f;
static const uint32_t PANEL_BAD = 0x9c1f1f;

static void draw_slot_well(Fbdev *fb, int x, int y, int width, int height, int selected) {
    rectangle(fb, x, y, width, height, selected ? PANEL_SLOT_SEL : PANEL_SLOT_BG);
    const uint32_t top_edge = selected ? TEXT_GOLD : PANEL_SLOT_DARK;
    const uint32_t bot_edge = selected ? TEXT_GOLD : PANEL_SLOT_LIGHT;
    rectangle(fb, x, y, width, 1, top_edge);
    rectangle(fb, x, y, 1, height, top_edge);
    rectangle(fb, x, y + height - 1, width, 1, bot_edge);
    rectangle(fb, x + width - 1, y, 1, height, bot_edge);
}

static void draw_panel(Fbdev *fb, int left, int top, int width, int height) {
    if (!visual_draw_panel(fb, left, top, width, height))
        rectangle(fb, left, top, width, height, PANEL_BG);
    /* Era bevel on the same 2 px structure: light top/left, dark
       bottom/right � no gradient, no rounding, no shadow. */
    rectangle(fb, left, top, width, 2, PANEL_EDGE_LIGHT);
    rectangle(fb, left, top + height - 2, width, 2, PANEL_EDGE);
    rectangle(fb, left, top, 2, height, PANEL_EDGE_LIGHT);
    rectangle(fb, left + width - 2, top, 2, height, PANEL_EDGE);
}

/* ------------------------------------------------------------------------- */
/* Button prompts                                                            */
/* ------------------------------------------------------------------------- */

/* Every control hint in the game is a string such as "A SELECT   B BACK":
   items separated by two or more spaces, each item a key and its action. The
   console editions draw the key as the button itself — a coloured face
   button, a grey shoulder or a D-pad — because a glyph is read at a glance
   and a letter in a run of capitals is not. draw_prompts_centered keeps the
   strings as they are and draws the key part as that glyph; an item whose
   first word is not a known key is drawn as plain text. */
#define PROMPT_A 0x2f9e44u
#define PROMPT_B 0xc92a2au
#define PROMPT_X 0x1c6fd1u
#define PROMPT_Y 0xf2c12eu
#define PROMPT_GREY 0x4a4a4au
#define PROMPT_GREY_EDGE 0x262626u
#define PROMPT_INK 0xffffffu
#define PROMPT_HEIGHT 9

/* A round face button: 9x9 with the corners cut, letter centred. */
static int prompt_face(Fbdev *fb, int x, int y, char letter, uint32_t face,
                       uint32_t ink, int draw) {
    if (draw) {
        rectangle(fb, x + 1, y, 7, 9, face);
        rectangle(fb, x, y + 1, 9, 7, face);
        rectangle(fb, x + 1, y + 8, 7, 1, PROMPT_GREY_EDGE);
        const char text[2] = {letter, '\0'};
        draw_text(fb, x + 3, y + 2, text, ink, 1);
    }
    return 9;
}

/* A grey pill: shoulders (L, R) and the system keys (SEL, START). */
static int prompt_pill(Fbdev *fb, int x, int y, const char *label, int draw) {
    const int width = text_width(label, 1) + 5;
    if (draw) {
        rectangle(fb, x, y, width, 9, PROMPT_GREY);
        rectangle(fb, x, y + 8, width, 1, PROMPT_GREY_EDGE);
        draw_text(fb, x + 3, y + 2, label, PROMPT_INK, 1);
    }
    return width;
}

/* The D-pad with the arms that act lit: 'h' left/right, 'v' up/down,
   'a' all four. */
static int prompt_dpad(Fbdev *fb, int x, int y, char arms, int draw) {
    if (draw) {
        rectangle(fb, x + 3, y, 3, 9, PROMPT_GREY);
        rectangle(fb, x, y + 3, 9, 3, PROMPT_GREY);
        /* The acting arms carry a white arrowhead pointing outward, the idle
           ones stay plain grey: left/right and up/down read as different
           shapes on a light panel and on a dark menu alike. */
        const uint32_t lit = PROMPT_INK;
        if (arms == 'h' || arms == 'a') {
            rectangle(fb, x, y + 4, 1, 1, lit);
            rectangle(fb, x + 1, y + 3, 1, 3, lit);
            rectangle(fb, x + 8, y + 4, 1, 1, lit);
            rectangle(fb, x + 7, y + 3, 1, 3, lit);
        }
        if (arms == 'v' || arms == 'a') {
            rectangle(fb, x + 4, y, 1, 1, lit);
            rectangle(fb, x + 3, y + 1, 3, 1, lit);
            rectangle(fb, x + 4, y + 8, 1, 1, lit);
            rectangle(fb, x + 3, y + 7, 3, 1, lit);
        }
    }
    return 9;
}

/* One key (no '+'). Returns its width, or -1 when the word is not a key. */
static int prompt_key(Fbdev *fb, int x, int y, const char *key, int length,
                      int draw) {
    char word[8];
    if (length <= 0 || length >= (int)sizeof(word)) return -1;
    memcpy(word, key, (size_t)length);
    word[length] = '\0';
    if (length == 1) {
        switch (word[0]) {
            case 'A': return prompt_face(fb, x, y, 'A', PROMPT_A, PROMPT_INK, draw);
            case 'B': return prompt_face(fb, x, y, 'B', PROMPT_B, PROMPT_INK, draw);
            case 'X': return prompt_face(fb, x, y, 'X', PROMPT_X, PROMPT_INK, draw);
            case 'Y': return prompt_face(fb, x, y, 'Y', PROMPT_Y, 0x1f1f1fu, draw);
            case 'L': return prompt_pill(fb, x, y, "L", draw);
            case 'R': return prompt_pill(fb, x, y, "R", draw);
            default: return -1;
        }
    }
    if (strcmp(word, "SEL") == 0 || strcmp(word, "START") == 0)
        return prompt_pill(fb, x, y, word, draw);
    if (strcmp(word, "LR") == 0) return prompt_dpad(fb, x, y, 'h', draw);
    if (strcmp(word, "UD") == 0) return prompt_dpad(fb, x, y, 'v', draw);
    if (strcmp(word, "DPAD") == 0) return prompt_dpad(fb, x, y, 'a', draw);
    return -1;
}

/* A chord such as "L+A": keys joined by '+'. -1 if any part is not a key. */
static int prompt_chord(Fbdev *fb, int x, int y, const char *key, int length,
                        int draw) {
    int width = 0;
    int start = 0;
    for (int i = 0; i <= length; ++i) {
        if (i < length && key[i] != '+') continue;
        if (start > 0) {
            if (draw) draw_text(fb, x + width + 1, y + 2, "+", 0x7a7a7au, 1);
            width += 5;
        }
        const int part = prompt_key(fb, x + width, y, key + start, i - start,
                                    draw);
        if (part < 0) return -1;
        width += part;
        start = i + 1;
    }
    return width;
}

/* Lays out (draw = 0 measures) one hint string; `y` is the text row, the
   glyphs sit two pixels above it so text and glyph share a centre line. */
static int prompts_layout(Fbdev *fb, int x, int y, const char *hint,
                          uint32_t color, int draw) {
    int width = 0;
    const char *p = hint;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        const char *end = p;
        while (*end && !(end[0] == ' ' && end[1] == ' ')) ++end;
        const char *space = p;
        while (space < end && *space != ' ') ++space;
        char label[48];
        int label_length = (int)(end - space);
        if (width > 0) width += 8;
        const int key = prompt_chord(fb, x + width, y - 2, p, (int)(space - p),
                                     draw);
        const char *text = space;
        if (key < 0) {
            text = p;
            label_length = (int)(end - p);
        } else {
            width += key;
        }
        while (label_length > 0 && *text == ' ') { ++text; --label_length; }
        if (label_length >= (int)sizeof(label)) label_length = (int)sizeof(label) - 1;
        if (label_length > 0) {
            memcpy(label, text, (size_t)label_length);
            label[label_length] = '\0';
            if (key >= 0) width += 3;
            if (draw) draw_text(fb, x + width, y, label, color, 1);
            width += text_width(label, 1);
        }
        p = end;
    }
    return width;
}

static void draw_prompts(Fbdev *fb, int x, int y, const char *hint,
                         uint32_t color) {
    (void)prompts_layout(fb, x, y, hint, color, 1);
}

static void draw_prompts_centered(Fbdev *fb, int y, const char *hint,
                                  uint32_t color) {
    const int width = prompts_layout(fb, 0, y, hint, color, 0);
    draw_prompts(fb, (fb->width - width) / 2, y, hint, color);
}

/* Compact names for the equipped-slot label. The label is drawn at scale 2 on
   a 240 px screen, so the widest case ("DIA SHOV 1562/1562") has to stay under
   about nineteen characters. */
static const char *tool_short_name(uint8_t kind) {
    switch (kind) {
        case TOOL_PICKAXE: return "PICK";
        case TOOL_AXE: return "AXE";
        case TOOL_SHOVEL: return "SHOV";
        case TOOL_SWORD: return "SWRD";
        case TOOL_SHEARS: return "SHEAR";
        case TOOL_ROD: return "ROD";
        default: return "TOOL";
    }
}

static const char *tier_short_name(uint8_t tier) {
    switch (tier) {
        case PICKAXE_WOOD: return "WD";
        case PICKAXE_STONE: return "ST";
        case PICKAXE_IRON: return "IR";
        case PICKAXE_DIAMOND: return "DIA";
        case PICKAXE_GOLD: return "G";
        default: return "--";
    }
}

/* The two tools that carry no material tier: their name is the whole label,
   there is no tier word in front of it. */
static int tool_is_tierless(uint8_t tool) {
    return tool == TOOL_SHEARS || tool == TOOL_ROD;
}

/* One label for the equipped slot, whatever it holds. */
static void tool_label(const Game *game, char *out, size_t out_size) {
    if (game->tool_kind == TOOL_NONE || game->pickaxe_durability == 0) {
        snprintf(out, out_size, "NO TOOL");
        return;
    }
    if (tool_is_tierless(game->tool_kind)) {
        snprintf(out, out_size, "%s %03u/%u",
                 game->tool_kind == TOOL_ROD ? "ROD" : "SHEAR",
                 (unsigned)game->pickaxe_durability,
                 (unsigned)tool_durability_for(game->tool_kind,
                                               game->pickaxe_tier));
        return;
    }
    snprintf(out, out_size, "%s %s %u/%u", tier_short_name(game->pickaxe_tier),
             tool_short_name(game->tool_kind),
             (unsigned)game->pickaxe_durability,
             (unsigned)tool_durability_for(game->tool_kind,
                                           game->pickaxe_tier));
}

/* Survival health, drawn above the hotbar in the Beta style: ten hearts, each
   standing for two of the twenty points the player has. Beta 1.7.3 has no
   hunger bar — food is the healing item, spent from the inventory's items
   pane — so there is only the one row.

   The row is 7x6 hearts with a one-pixel gap, on a dark backing bar for the
   same reason every other HUD label has one: the terrain behind it can be any
   brightness. A half heart is the left half of the glyph filled. */
#define HEALTH_HEARTS 10
#define HEART_W 7
#define HEART_H 6

static void draw_heart(Fbdev *fb, int x, int y, int points) {
    /* Rows are 7 bits wide, bit 6 leftmost: two lobes, then the body tapering
       to a point. */
    static const uint8_t shape[HEART_H] = {0x36, 0x7f, 0x7f, 0x3e, 0x1c, 0x08};
    const uint32_t full = 0xd42a2a;
    const uint32_t empty = 0x40222a;
    for (int row = 0; row < HEART_H; ++row) {
        uint32_t *line = &fb->pixels[(size_t)(y + row) * fb->width];
        for (int col = 0; col < HEART_W; ++col) {
            if (!(shape[row] & (1u << (HEART_W - 1 - col)))) continue;
            /* `points` is what this heart still has of the two it stands for:
               2 = full, 1 = the left half filled, 0 = the empty outline. */
            const int lit = points >= 2 || (points == 1 && col < 4);
            line[x + col] = lit ? full : empty;
        }
    }
    /* One highlight pixel, so a full row reads as hearts rather than as red
       blobs at this size. */
    if (points >= 2) fb->pixels[(size_t)(y + 1) * fb->width + x + 1] = 0xff8a8a;
}

static void draw_health(Fbdev *fb, const Game *game) {
    const int gap = 1;
    const int width = HEALTH_HEARTS * (HEART_W + gap) - gap;
    const int left = (fb->width - width) / 2;
    const int top = fb->height - 22 - 12;   /* just above the hotbar */
    int value = game->health;
    if (value > MAX_PLAYER_HEALTH) value = MAX_PLAYER_HEALTH;
    if (value < 0) value = 0;
    rectangle(fb, left - 2, top - 2, width + 4, HEART_H + 4, 0x0d151d);
    for (int i = 0; i < HEALTH_HEARTS; ++i)
        draw_heart(fb, left + i * (HEART_W + gap), top, value - i * 2);
    /* Air bubbles while the head is under: ten pips draining with air_timer,
       so drowning is a readable clock, not a surprise. Drawn only while
       submerged, so every existing capture is untouched. */
    if (game->head_in_water) {
        float air = game->air_timer / DROWNING_AIR_SECONDS;
        if (air < 0.0f) air = 0.0f;
        if (air > 1.0f) air = 1.0f;
        const int left_air = (int)((1.0f - air) * 10.0f + 0.5f);
        const int bw = HEALTH_HEARTS * 4 - 1;
        const int bl = (fb->width - bw) / 2;
        const int bt = top - 7;
        rectangle(fb, bl - 2, bt - 2, bw + 4, 3 + 4, 0x0d151d);
        for (int i = 0; i < 10; ++i)
            rectangle(fb, bl + i * 4, bt, 3, 3,
                      i < left_air ? 0x9fd4e8 : 0x274b5c);
    }
    /* Armor pips while anything is worn: four plates above the hearts, gold
       when the slot holds a piece, dark when empty. Drawn only with armor
       equipped, so bare-body captures are untouched. */
    if (game_armor_defense_total(game) > 0) {
        const int aw = 4 * 7 - 2;
        const int al = (fb->width - aw) / 2;
        const int at = top - (game->head_in_water ? 17 : 10);
        rectangle(fb, al - 2, at - 2, aw + 4, 5 + 4, 0x0d151d);
        for (int i = 0; i < 4; ++i)
            rectangle(fb, al + i * 7, at, 5, 5,
                      game->armor[i] ? 0xd8a83c : 0x3a4550);
    }
}

/* The aiming reticle. It is the one HUD element drawn straight over the world
   with no backing bar, and at 240 px a 1-px light cross disappears against
   snow, sand or a bright sky � the exact failure the dark bars exist to
   prevent for every label. Each arm therefore gets a 1-px dark border first
   (13 reticle pixels, 117 dark ones), so the cross reads on any terrain. The
   colour still carries the targeting state (gold = a block is in reach,
   white = nothing to act on). */
static void draw_reticle(Fbdev *fb, uint32_t color) {
    const int cx = fb->width / 2;
    const int cy = fb->height / 2;
    int px[13], py[13];
    int count = 0;
    for (int i = -3; i <= 3; ++i) {
        if (i == 0) continue;
        px[count] = cx + i;
        py[count] = cy;
        ++count;
        px[count] = cx;
        py[count] = cy + i;
        ++count;
    }
    px[count] = cx;
    py[count] = cy;
    ++count;
    for (int k = 0; k < count; ++k)
        rectangle(fb, px[k] - 1, py[k] - 1, 3, 3, 0x0d151d);
    for (int k = 0; k < count; ++k)
        rectangle(fb, px[k], py[k], 1, 1, color);
}

/* Defined with the inventory pane below; the hotbar draws a held material
   (bow, bucket) through the same icon path as a pool slot. */

/* Large-icon helpers, defined with the panel icons further down. */
static void draw_icon_sized(Fbdev *fb, int x, int y, int size, uint8_t kind,
                            uint8_t id);
static void draw_stack_count(Fbdev *fb, int right, int bottom, int value);
static void draw_wear_bar(Fbdev *fb, int x, int y, int width, int left,
                          int max);

static void draw_hotbar(Fbdev *fb, const Game *game) {
    const int slot_width = 18, gap = 2;
    const int slots = MINENANO_HOTBAR_SLOTS;
    const int total_width = slots * slot_width + (slots - 1) * gap;
    const int left = (fb->width - total_width) / 2;
    const int top = fb->height - 22;
    int selected_in_bar = 0;
    for (int i = 0; i < slots; ++i)
        if (game_hotbar_block(game, i) == game->selected_block)
            selected_in_bar = 1;
    for (int i = 0; i < slots; ++i) {
        const int x = left + i * (slot_width + gap);
        /* A block picked from the full catalog remains visible in the quick
           bar even when it is outside the nine assigned shortcuts. A
           consumed shortcut shows as an empty well, never a stale icon. */
        const int override_slot = !selected_in_bar && i == slots - 1;
        const int focused = i == game->hotbar_index;
        if (override_slot) {
            const int shown = game->selected_block;
            const unsigned count =
                game_inv_count(game, RECIPE_BLOCK, game->selected_block);
            if (!visual_draw_ui_asset(fb, 3u, x, top, slot_width, 20))
                rectangle(fb, x, top, slot_width, 20, 0x15202a);
            const uint32_t border = TEXT_GOLD;
            rectangle(fb, x, top, slot_width, 1, border);
            rectangle(fb, x, top + 19, slot_width, 1, border);
            rectangle(fb, x, top, 1, 20, border);
            rectangle(fb, x + slot_width - 1, top, 1, 20, border);
            draw_icon_sized(fb, x + 1, top + 2, 16, RECIPE_BLOCK,
                            (uint8_t)shown);
            draw_stack_count(fb, x + slot_width - 2, top + 18, (int)count);
            continue;
        }
        const uint8_t bound = game->hotbar[i];
        /* Blocks and tools ride shortcuts, and so do the materials the hand
           can actually use (the game's own predicate, so a new hand item
           lights its well without a fourth copy of the list here). Food still
           never binds. */
        const int live =
            bound < INV_SLOT_LIMIT && game->slots[bound].count > 0 &&
            (game->slots[bound].kind == RECIPE_BLOCK ||
             game->slots[bound].kind == RECIPE_TOOL ||
             (game->slots[bound].kind == RECIPE_MATERIAL &&
              game_item_is_hand_item(game->slots[bound].id)));
        if (!live) {
            rectangle(fb, x, top, slot_width, 20, 0x15202a);
            continue;
        }
        const InvSlot *bound_slot = &game->slots[bound];
        if (!visual_draw_ui_asset(
                fb,
                focused || (bound_slot->kind == RECIPE_BLOCK &&
                            bound_slot->id == game->selected_block)
                    ? 3u
                    : 2u,
                x, top, slot_width, 20))
            rectangle(fb, x, top, slot_width, 20, 0x15202a);
        /* The gold frame marks the focused shortcut — the hand — whatever it
           holds, block or tool. */
        const uint32_t border = focused ? TEXT_GOLD : 0x6c7981;
        rectangle(fb, x, top, slot_width, 1, border);
        rectangle(fb, x, top + 19, slot_width, 1, border);
        rectangle(fb, x, top, 1, 20, border);
        rectangle(fb, x + slot_width - 1, top, 1, 20, border);
        /* 16 px icons (cubes for full blocks) as the console bar draws
           them; a tool shows its wear bar, a stack its white corner count. */
        draw_icon_sized(fb, x + 1, top + 2, 16, bound_slot->kind,
                        bound_slot->id);
        if (bound_slot->kind == RECIPE_TOOL)
            draw_wear_bar(fb, x + 2, top + 16, slot_width - 4,
                          bound_slot->durability,
                          tool_durability_for(TOOL_OUTPUT_KIND(bound_slot->id),
                                              TOOL_OUTPUT_TIER(bound_slot->id)));
        else
            draw_stack_count(fb, x + slot_width - 2, top + 18,
                             bound_slot->count);
    }
    /* The equipped tool and the selected block are a Beta-style popup: they
       show for a couple of seconds after the selection changes (game.c arms
       label_timer) and then hide, so the world view stays clean exactly like
       the era's item-name flash. They sit above the health row rather than
       just above the hotbar: the three labels are stacked, and at 240 px the
       strip between the hotbar (top) and the tool label is the only place
       the hearts can go without covering the world view. */
    if (game->label_timer > 0.0f) {
        /* Left-aligned: the lower right corner belongs to the view model. The
           popup names the hand — the tool with its wear, or the block — and
           stays silent for food and empty hands, which have no world use. */
        if (game->tool_kind != TOOL_NONE) {
            char tool[32];
            tool_label(game, tool, sizeof(tool));
            draw_text_bar(fb, 6, top - 46, tool, 0x9fb0ba, 2);
        } else if (game->selected_block != BLOCK_AIR &&
                   game_block_is_placeable(game->selected_block)) {
            draw_text_bar(fb, 6, top - 30,
                          game_block_name(game->selected_block), TEXT_WHITE,
                          2);
        }
    }
    /* Health is part of the bottom strip's layout, so it is drawn here rather
       than from the HUD dispatch: the two must not be able to disagree about
       where the strip starts. */
    draw_health(fb, game);
}

static const char *const menu_labels[MENU_COUNT] = {
    "RESUME", "SAVE GAME", "LOAD GAME", "NEW WORLD", "INVERT Y", "INVERT X",
    "SENSITIVITY", "RENDER SIZE", "FPS LIMIT", "RENDER DIST", "LIGHTING",
    "SOUND", "DIFFICULTY", "GAME MODE", "PERF OVERLAY", "QUIT"
};

static const char *game_mode_name(uint8_t mode) {
    return mode == GAME_MODE_CREATIVE ? "CREATIVE" : "SURVIVAL";
}

static const char *const sensitivity_names[SENS_COUNT] = {"LOW", "NORMAL", "HIGH"};
static const char *const render_size_names[RENDER_SIZE_COUNT] = {
    "AUTO", "240", "200", "176", "160", "144", "120"};
static const char *const fps_names[FPS_LIMIT_COUNT] = {"30", "60", "OFF"};
static const char *const render_dist_names[RENDER_DIST_COUNT] = {
    "SHORT", "NORMAL", "FAR", "TINY"};
static const char *const difficulty_names[DIFFICULTY_COUNT] = {
    "PEACEFUL", "EASY", "NORMAL", "HARD"};

static void menu_value_text(const Game *game, int index, char *out,
                            size_t out_size) {
    if (game->menu_confirm && (index == MENU_NEW_WORLD || index == MENU_QUIT)) {
        snprintf(out, out_size, "%s", "PRESS A");
        return;
    }
    switch (index) {
        case MENU_INVERT_Y:
            snprintf(out, out_size, "%s", game->settings.invert_pitch ? "ON" : "OFF");
            break;
        case MENU_INVERT_X:
            snprintf(out, out_size, "%s", game->settings.invert_x ? "ON" : "OFF");
            break;
        case MENU_SENSITIVITY:
            snprintf(out, out_size, "%s",
                     sensitivity_names[game->settings.sensitivity]);
            break;
        case MENU_RENDER_SIZE:
            snprintf(out, out_size, "%s",
                     render_size_names[game->settings.render_size]);
            break;
        case MENU_FPS_LIMIT:
            snprintf(out, out_size, "%s", fps_names[game->settings.fps_limit]);
            break;
        case MENU_RENDER_DIST:
            snprintf(out, out_size, "%s",
                     render_dist_names[game->settings.render_dist <
                                       RENDER_DIST_COUNT
                                           ? game->settings.render_dist
                                           : RENDER_DIST_NORMAL]);
            break;
        case MENU_LIGHTING:
            snprintf(out, out_size, "%s",
                     game->settings.lighting ? "ON" : "OFF");
            break;
        case MENU_SOUND:
            snprintf(out, out_size, "%s",
                     game->settings.sound ? "ON" : "OFF");
            break;
        case MENU_DIFFICULTY:
            snprintf(out, out_size, "%s",
                     difficulty_names[game->settings.difficulty <
                                      DIFFICULTY_COUNT
                                          ? game->settings.difficulty
                                          : DIFFICULTY_NORMAL]);
            break;
        case MENU_GAME_MODE:
            snprintf(out, out_size, "%s", game_mode_name(game->game_mode));
            break;
        case MENU_PERF_OVERLAY:
            snprintf(out, out_size, "%s", game->perf_overlay ? "ON" : "OFF");
            break;
        default:
            out[0] = '\0';
            break;
    }
}

/* Performance overlay: the numbers a physical RG Nano session has to be
   measured with, on the panel, because the device has no shell. Drawn on dark
   bars like every other HUD label so it stays readable over any terrain.
   `perf_rss_kib` is 0 where the platform cannot report it, shown as "--"
   rather than as a misleading zero. */
static void draw_perf_overlay(Fbdev *fb, const Game *game) {
    if (!game->perf_overlay) return;
    char line[40];
    snprintf(line, sizeof(line), "FPS %d  %dMS",
             (int)(game->perf_fps + 0.5f), (int)(game->perf_frame_ms + 0.5f));
    draw_text_bar(fb, 6, 32, line, TEXT_GOOD, 1);
    if (game->perf_rss_kib)
        snprintf(line, sizeof(line), "RAM %uK", (unsigned)game->perf_rss_kib);
    else
        snprintf(line, sizeof(line), "RAM --");
    draw_text_bar(fb, 6, 46, line, TEXT_GOOD, 1);
    /* Frames the fixed-step loop had to drop because one overran MAX_SUBSTEPS.
       An average hides these; the player feels them. */
    if (game->perf_stall_frames) {
        snprintf(line, sizeof(line), "STALL %u",
                 (unsigned)game->perf_stall_frames);
        draw_text_bar(fb, 6, 60, line, TEXT_BAD, 1);
    }
    /* microSD traffic since the last refresh, plus the session's worst
       single operation and what it was: the answer to "was it the card?". */
    snprintf(line, sizeof(line), "IO R%.1f W%.1f F%.1fMS",
             (double)game->perf_io_read_ms, (double)game->perf_io_write_ms,
             (double)game->perf_io_fsync_ms);
    draw_text_bar(fb, 6, 74, line, TEXT_GOOD, 1);
    snprintf(line, sizeof(line), "N%u/%u/%u MAX %s %.0fMS",
             (unsigned)(game->perf_io_reads < 0 ? 0 : game->perf_io_reads),
             (unsigned)(game->perf_io_writes < 0 ? 0 : game->perf_io_writes),
             (unsigned)(game->perf_io_fsyncs < 0 ? 0 : game->perf_io_fsyncs),
             game_io_op_name(game->perf_io_max_kind),
             (double)game->perf_io_max_ms);
    draw_text_bar(fb, 6, 88, line,
                 game->perf_io_max_ms > 33.0f ? TEXT_BAD : TEXT_GOOD, 1);
    /* Tail of the frame-time distribution over the last 128 frames ("--"
       until the ring fills), and the streaming queue the holds come from:
       load work still owed, oldest unfinished assignment in scheduler
       steps, and parked columns with their cause (RD/WR/GEN) — the answer
       to "is it still loading, or did it fail?". Both read fixed counters;
       no allocation, no file reads, no printf per frame beyond these. */
    if (game->perf_ring_full)
        snprintf(line, sizeof(line), "P95 %dMS",
                 (int)(game->perf_p95_ms + 0.5f));
    else
        snprintf(line, sizeof(line), "P95 --");
    draw_text_bar(fb, 6, 102, line, TEXT_GOOD, 1);
    if (game->world) {
        WorldTelemetry telem;
        world_telemetry(game->world, &telem);
        if (telem.failed > 0) {
            const char *cause = "-";
            const WorldStreamError err = world_stream_error(game->world);
            if (err == WORLD_STREAM_STORAGE_READ_FAILED) cause = "RD";
            else if (err == WORLD_STREAM_STORAGE_WRITE_FAILED) cause = "WR";
            else if (err == WORLD_STREAM_GENERATE_FAILED) cause = "GEN";
            snprintf(line, sizeof(line), "LD %u F%u %s", telem.pending,
                     telem.failed, cause);
            draw_text_bar(fb, 6, 116, line, TEXT_BAD, 1);
        } else {
            snprintf(line, sizeof(line), "LD %u AGE %u", telem.pending,
                     telem.oldest_age_steps);
            draw_text_bar(fb, 6, 116, line, TEXT_GOOD, 1);
        }
    }
}

static void draw_menu(Fbdev *fb, const Game *game) {
    const int scale = 2;
    const int glyph_height = 5 * scale;   /* 10 px */
    const int header_height = 26;         /* the PAUSED row */
    const int footer_height = 14;         /* the hint line */
    const int panel_width = fb->width < 224 ? fb->width - 8 : 224;
    /* The row pitch is derived from the screen rather than fixed at 15 px.
       Fourteen rows at 15 px made the panel 250 px tall on a 240 px display,
       so `top` came out negative and the top and bottom borders were drawn
       off-screen and clipped away: the tallest panel in the game had no
       frame. Deriving the pitch keeps the panel inside the display at any
       size, and the cap keeps the previous, looser spacing on a taller screen.
       The glyph size is unchanged � only the padding between rows moves. */
    const int margin = 8;                 /* 4 px above and below */
    int row_height = (fb->height - margin - header_height - footer_height) /
                     MENU_COUNT;
    if (row_height > glyph_height + 5) row_height = glyph_height + 5;
    if (row_height < glyph_height + 1) row_height = glyph_height + 1;
    const int panel_height = header_height + MENU_COUNT * row_height +
                             footer_height;
    const int left = (fb->width - panel_width) / 2;
    const int top = (fb->height - panel_height) / 2;
    draw_panel(fb, left, top, panel_width, panel_height);
    draw_text(fb, left + 10, top + 8, "PAUSED", TEXT_DARK, scale);
    if (game->status_message != STATUS_NONE) {
        /* game_status_is_bad, not a private list: this header used to carry
           its own shorter copy, so a refusal added to the shared table would
           have painted as success here. */
        const uint32_t color = game_status_is_bad(game->status_message)
                                   ? TEXT_BAD : TEXT_GOOD;
        draw_text(fb, left + 10 + text_width("PAUSED", scale) + 8, top + 8,
                  game_status_text(game->status_message), color, scale);
    }
    for (int i = 0; i < MENU_COUNT; ++i) {
        const int row_top = top + 26 + i * row_height;
        const int selected = i == game->menu_index;
        if (selected) {
            /* The console highlight: a dark bar under gold text (~8:1),
               not gold on the light grey (~1.6:1), which vanished at arm's
               length. */
            rectangle(fb, left + 6, row_top - 2, panel_width - 12,
                      row_height, 0x3a3a3a);
            rectangle(fb, left + 6, row_top - 2, 2, row_height, TEXT_GOLD);
            draw_text(fb, left + 9, row_top, ">", TEXT_GOLD, scale);
        }
        draw_text(fb, left + 18, row_top, menu_labels[i],
                  selected ? TEXT_GOLD : TEXT_DARK, scale);
        char value[16];
        menu_value_text(game, i, value, sizeof(value));
        if (value[0]) {
            const int width = text_width(value, scale);
            draw_text(fb, left + panel_width - 12 - width, row_top, value,
                      selected ? TEXT_GOLD : TEXT_DARK, scale);
        }
    }
    draw_prompts_centered(fb, top + panel_height - 11,
                          game->menu_confirm ? "A CONFIRM  B CANCEL"
                                             : "A SELECT  B RESUME  Y INVERT Y",
                          TEXT_DARK);
    /* Also over the menu, so toggling it gives immediate feedback instead of
       requiring a resume to find out whether it worked. */
    draw_perf_overlay(fb, game);
}

static const char *const main_labels[MAIN_COUNT] = {
    "CONTINUE", "SELECT WORLD", "SETTINGS", "QUIT"
};

/* Startup menu: a full-screen title, so no world is rendered behind it. Rows
   reuse the pause menu's labels and value formatting. */
/* Beta title backdrop: darkened dirt panorama instead of flat black. Samples
   the dirt tile (2) at 2x and darkens to ~55%, the way the era dims its
   panorama behind the logo. Menu-only cost; the world path never calls it. */
static void draw_dirt_backdrop(Fbdev *fb) {
    if (!atlas_loaded) {
        rectangle(fb, 0, 0, fb->width, fb->height, 0x0b1218);
        return;
    }
    for (int y = 0; y < fb->height; ++y) {
        uint32_t *const row = fb->pixels + (size_t)y * fb->width;
        const int ty = (y >> 1) & 15;
        for (int x = 0; x < fb->width; ++x) {
            const Color c = atlas_sample(2u, (x >> 1) & 15, ty);
            row[x] = ((uint32_t)(c.r * 9u / 16u) << 16) |
                     ((uint32_t)(c.g * 9u / 16u) << 8) |
                     (uint32_t)(c.b * 9u / 16u);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* SELECT WORLD screens (startup menu)                                       */
/*                                                                           */
/* Everything a player must read is scale-2 text; scale 1 is kept for the    */
/* button hints, exactly like the title screen. The screens only read the    */
/* fixed WorldMenu cache, so drawing them touches no storage and allocates   */
/* nothing.                                                                  */
/* ------------------------------------------------------------------------- */

static const uint32_t WORLD_TEXT_LIGHT = 0xf0f0f0;
static const uint32_t WORLD_TEXT_DIM = 0xa8a8a8;
static const uint32_t WORLD_HINT = 0x9fb0ba;

/* The title screen's stone button: raised grey face, highlight when chosen. */
/* Button inks for the title screens: light stone text, yellow on hover. */
#define MENU_INK 0xe0e0e0u
#define MENU_HOVER_INK 0xffff90u

/* The era's menu button: raised stone grey; under the cursor it turns the
   hover blue with a white frame, and its text turns yellow. Every title
   screen draws its buttons here so the main menu, the world list and the
   create/delete screens cannot drift apart. */
static void draw_stone_button(Fbdev *fb, int left, int top, int width,
                              int height, int selected) {
    rectangle(fb, left, top, width, height, selected ? 0x6a74b0u : 0x6f6f6fu);
    rectangle(fb, left, top, width, 1, selected ? 0xffffffu : 0x9a9a9au);
    rectangle(fb, left, top + height - 1, width, 1,
              selected ? 0xffffffu : 0x3f3f3fu);
    if (selected) {
        rectangle(fb, left, top, 1, height, 0xffffffu);
        rectangle(fb, left + width - 1, top, 1, height, 0xffffffu);
    }
}

static void draw_text_shadow(Fbdev *fb, int x, int y, const char *text,
                             uint32_t color, int scale) {
    draw_text(fb, x + 1, y + 1, text, 0x2a2a2au, scale);
    draw_text(fb, x, y, text, color, scale);
}

static void draw_title_status(Fbdev *fb, const Game *game) {
    if (game->status_message == STATUS_NONE) return;
    draw_text_bar_centered(
        fb, fb->height - 30, game_status_text(game->status_message),
        game_status_is_bad(game->status_message) ? TEXT_BAD : TEXT_GOOD, 1);
}

static void draw_world_list(Fbdev *fb, const Game *game) {
    const WorldMenu *wm = &game->world_menu;
    draw_text_centered(fb, 9, "SELECT WORLD", WORLD_TEXT_LIGHT, 2);
    const int left = 8;
    const int width = fb->width - 16;
    const int row_height = 32;
    const int top = 28;
    for (int i = 0; i < WORLD_SLOT_COUNT; ++i) {
        const WorldSlotInfo *slot = &wm->slots[i];
        const int row_top = top + i * row_height;
        const int selected = i == wm->list_index;
        /* The era's list: a dark well per entry, a light frame on the
           chosen one. */
        rectangle(fb, left, row_top, width, row_height - 3, 0x101418);
        if (selected) {
            rectangle(fb, left, row_top, width, 1, 0xe0e0e0);
            rectangle(fb, left, row_top + row_height - 4, width, 1, 0xe0e0e0);
            rectangle(fb, left, row_top, 1, row_height - 3, 0xe0e0e0);
            rectangle(fb, left + width - 1, row_top, 1, row_height - 3,
                      0xe0e0e0);
        }
        char line[32];
        snprintf(line, sizeof(line), "%d", i + 1);
        draw_text(fb, left + 4, row_top + 3, line, WORLD_TEXT_DIM, 2);
        const int text_left = left + 18;
        const uint32_t name_color = selected ? TEXT_GOLD : WORLD_TEXT_LIGHT;
        switch (slot->state) {
            case WORLD_SLOT_EMPTY:
                draw_text(fb, text_left, row_top + 3, "EMPTY SLOT",
                          WORLD_TEXT_DIM, 2);
                draw_text(fb, text_left, row_top + 16, "CREATE NEW",
                          selected ? WORLD_TEXT_LIGHT : 0x707070, 2);
                break;
            case WORLD_SLOT_DAMAGED:
                draw_text(fb, text_left, row_top + 3, slot->name, name_color, 2);
                draw_text(fb, text_left, row_top + 16, "DAMAGED", TEXT_BAD, 2);
                break;
            default:
                draw_text(fb, text_left, row_top + 3, slot->name, name_color, 2);
                snprintf(line, sizeof(line), "SEED %lu",
                         (unsigned long)slot->seed);
                draw_text(fb, text_left, row_top + 16, line, WORLD_TEXT_DIM, 2);
                if (slot->state == WORLD_SLOT_FRESH)
                    draw_text(fb, left + width - 4 - text_width("NEW", 2),
                              row_top + 16, "NEW", TEXT_GOOD, 2);
                break;
        }
    }
    draw_title_status(fb, game);
    const int empty = wm->slots[wm->list_index].state == WORLD_SLOT_EMPTY;
    draw_prompts_centered(fb, fb->height - 15,
                          empty ? "A CREATE   B BACK"
                                : "A PLAY   Y DELETE   B BACK",
                          WORLD_HINT);
}

static void draw_world_create(Fbdev *fb, const Game *game) {
    const WorldMenu *wm = &game->world_menu;
    draw_text_centered(fb, 9, "CREATE WORLD", WORLD_TEXT_LIGHT, 2);
    char line[40];
    snprintf(line, sizeof(line), "SLOT %d OF %d", wm->slot + 1,
             WORLD_SLOT_COUNT);
    draw_text_centered(fb, 28, line, WORLD_HINT, 1);
    const int left = 12;
    const int width = fb->width - 24;
    const int row_height = 26;
    const int top = 42;
    static const char *const labels[CREATE_ROW_COUNT] = {
        "NAME", "SEED", "MODE", "CREATE", "CANCEL"
    };
    for (int i = 0; i < CREATE_ROW_COUNT; ++i) {
        const int row_top = top + i * row_height + (i >= CREATE_ROW_CREATE ? 6 : 0);
        const int selected = i == wm->row;
        draw_stone_button(fb, left, row_top, width, row_height - 4, selected);
        const uint32_t color = selected ? MENU_HOVER_INK : MENU_INK;
        const int text_top = row_top + 6;
        if (i >= CREATE_ROW_CREATE) {
            draw_text_shadow(fb, left + (width - text_width(labels[i], 2)) / 2,
                             text_top, labels[i], color, 2);
            continue;
        }
        draw_text_shadow(fb, left + 6, text_top, labels[i], color, 2);
        const char *value = line;
        if (i == CREATE_ROW_NAME) value = wm->name;
        else if (i == CREATE_ROW_SEED)
            snprintf(line, sizeof(line), "%lu", (unsigned long)wm->seed);
        else value = game_mode_name(wm->game_mode);
        const int value_left = left + width - 6 - text_width(value, 2);
        if (i == CREATE_ROW_NAME && wm->editing) {
            /* Letter picker: the cell under the cursor is lit, the field
               keeps its full fixed width so nothing shifts while typing. */
            rectangle(fb, value_left - 2, text_top - 3,
                      text_width(value, 2) + 3, 16, 0x101418);
            rectangle(fb, value_left + wm->cursor * 8 - 1, text_top - 2, 8, 14,
                      TEXT_GOLD);
            for (int c = 0; value[c]; ++c) {
                const char glyph[2] = {value[c], '\0'};
                draw_text(fb, value_left + c * 8, text_top, glyph,
                          c == wm->cursor ? TEXT_DARK : WORLD_TEXT_LIGHT, 2);
            }
        } else {
            draw_text_shadow(fb, value_left, text_top, value, color, 2);
        }
    }
    draw_title_status(fb, game);
    const char *hint = "A CREATE   B BACK";
    if (wm->editing) hint = "UD LETTER  LR MOVE  A DONE";
    else if (wm->row == CREATE_ROW_NAME) hint = "LR NAME   A TYPE   B BACK";
    else if (wm->row == CREATE_ROW_SEED) hint = "A NEW SEED   B BACK";
    else if (wm->row == CREATE_ROW_MODE) hint = "A CHANGE MODE   B BACK";
    else if (wm->row == CREATE_ROW_CANCEL) hint = "A CANCEL   B BACK";
    draw_prompts_centered(fb, fb->height - 15, hint, WORLD_HINT);
}

static void draw_world_delete(Fbdev *fb, const Game *game) {
    const WorldMenu *wm = &game->world_menu;
    const WorldSlotInfo *slot = &wm->slots[wm->slot % WORLD_SLOT_COUNT];
    draw_text_centered(fb, 44, "DELETE WORLD", WORLD_TEXT_LIGHT, 2);
    draw_text_centered(fb, 72, slot->name, TEXT_GOLD, 2);
    draw_text_centered(fb, 92, "WILL BE LOST", WORLD_TEXT_LIGHT, 2);
    draw_text_centered(fb, 106, "FOREVER", WORLD_TEXT_LIGHT, 2);
    const int left = 40;
    const int width = fb->width - 80;
    static const char *const labels[2] = {"DELETE", "CANCEL"};
    for (int i = 0; i < 2; ++i) {
        const int row_top = 132 + i * 26;
        const int selected = i == wm->row;
        draw_stone_button(fb, left, row_top, width, 22, selected);
        draw_text_shadow(fb, left + (width - text_width(labels[i], 2)) / 2,
                         row_top + 6, labels[i],
                         selected ? (i == 0 ? 0xffa0a0u : MENU_HOVER_INK)
                                  : MENU_INK, 2);
    }
    draw_title_status(fb, game);
    draw_prompts_centered(fb, fb->height - 15, "A CONFIRM   B CANCEL",
                          WORLD_HINT);
}

static void draw_main_menu(Fbdev *fb, const Game *game) {
    draw_dirt_backdrop(fb);
    switch (game->world_menu.screen) {
        case WORLD_SCREEN_LIST: draw_world_list(fb, game); return;
        case WORLD_SCREEN_CREATE: draw_world_create(fb, game); return;
        case WORLD_SCREEN_DELETE: draw_world_delete(fb, game); return;
        default: break;
    }
    const int scale = 2;
    const int settings_open = game->main_menu_settings != 0;
    const int count = settings_open ? MAIN_SETTINGS_ITEM_COUNT + 1 : MAIN_COUNT;
    const int panel_width = fb->width < 200 ? fb->width - 16 : 196;
    /* The settings page has twice the rows of the title page: it trades the
       big logo for a small heading and tighter rows, so the panel never
       climbs over the heading or the hint line at the bottom. */
    int row_height = 5 * scale + 6;
    int top;
    if (settings_open) {
        draw_text_centered(fb, 10, "SETTINGS", TEXT_GOLD, 2);
        const int avail = fb->height - 34 - 32;
        if (count * row_height + 10 > avail)
            row_height = (avail - 10) / count;
        if (row_height < 5 * scale + 3) row_height = 5 * scale + 3;
        top = 34 + (avail - (count * row_height + 10)) / 2 + 5;
    } else {
        draw_text_centered(fb, 28, "MINENANO", TEXT_GOLD, 3);
        draw_text_centered(fb, 56, "ORIGINAL VOXEL SANDBOX", 0x9fb0ba, 1);
        const int panel_height = count * row_height + 10;
        top = (fb->height - panel_height) / 2 + 14;
    }
    const int panel_height = count * row_height + 10;
    const int left = (fb->width - panel_width) / 2;
    draw_panel(fb, left - 4, top - 5, panel_width + 8, panel_height);
    for (int i = 0; i < count; ++i) {
        const int row_top = top + i * row_height;
        const int selected = i == game->main_menu_index;
        /* Stone buttons like the era's: every row gets a raised grey button,
           the cursor row keeps its highlight on top of it. */
        /* The cursor button turns the era's hover blue with a white frame
           and yellow text; the rest stay stone grey with light text. Both
           inks carry a one-pixel drop shadow, as the console draws them. */
        draw_stone_button(fb, left, row_top - 2, panel_width, row_height - 3,
                          selected);
        if (selected)
            draw_text_shadow(fb, left + 3, row_top, ">", MENU_HOVER_INK, scale);
        const char *label = "";
        char value[16];
        value[0] = '\0';
        if (settings_open) {
            if (i == 0) {
                label = "BACK";
            } else {
                const uint8_t item = MAIN_SETTINGS_ITEMS[i - 1];
                label = item < MENU_COUNT ? menu_labels[item] : "";
                menu_value_text(game, item, value, sizeof(value));
            }
        } else {
            label = main_labels[i];
            if (i == MAIN_CONTINUE) {
                snprintf(value, sizeof(value), "%s",
                         game->main_menu_has_save ? "SAVED" : "NO SAVE");
            }
        }
        draw_text_shadow(fb, left + 14, row_top, label,
                         selected ? MENU_HOVER_INK : MENU_INK, scale);
        if (value[0]) {
            const int width = text_width(value, scale);
            draw_text_shadow(fb, left + panel_width - 4 - width, row_top, value,
                             selected ? MENU_HOVER_INK : MENU_INK, scale);
        }
    }
    /* Notifications can arrive before a world is visible (including save
       probe failures). Keep the transient line on a backing bar just like
       the in-game toast, so it reads as deliberate feedback rather than
       stray letters over the title screen. */
    draw_title_status(fb, game);
    draw_prompts_centered(fb, fb->height - 15, "A SELECT   B BACK", 0x9fb0ba);
}

/* ------------------------------------------------------------------------- */
/* Inventory screen: one panel, three panes                                  */
/* ------------------------------------------------------------------------- */

/* The material counters used to be four lines of 1x text squeezed under the
   block grid, two per line with abbreviated names ("RED", "LAP", "DIA"). At
   240x240 that is where the panel height went and the abbreviations were the
   only thing that fitted. They get their own pane instead, one entry each,
   with the icon the recipe browser already uses for them. */
/* The block whose icon stands in for a non-placeable material. One switch,
   shared by the recipe cost list and the items pane, so a material cannot be
   drawn as one block in the recipe and another in the inventory. */
static uint8_t material_icon_block(uint8_t item_id) {
    switch (item_id) {
    case ITEM_COAL: return BLOCK_COAL_ORE;
    case ITEM_DIAMOND: return BLOCK_DIAMOND_ORE;
    case ITEM_REDSTONE_DUST: return BLOCK_REDSTONE_ORE;
    case ITEM_LAPIS_LAZULI: return BLOCK_LAPIS_ORE;
    case ITEM_IRON_INGOT: return BLOCK_IRON_ORE;
    case ITEM_GOLD_INGOT: return BLOCK_GOLD_ORE;
    case ITEM_STICK: return BLOCK_WOOD;
    case ITEM_FEATHER: return BLOCK_WOOL;
    case ITEM_LEATHER: return BLOCK_DIRT;
    case ITEM_BONE: return BLOCK_SNOW_BLOCK;
    case ITEM_ARROW: return BLOCK_DISPENSER;
    case ITEM_SULPHUR: return BLOCK_TNT;
    case ITEM_STRING: return BLOCK_COBWEB;
    case ITEM_BOW: return BLOCK_DISPENSER;
    case ITEM_BUCKET: return BLOCK_IRON_BLOCK;
    case ITEM_WATER_BUCKET: return BLOCK_WATER;
    case ITEM_LAVA_BUCKET: return BLOCK_FLOWING_LAVA;
    case ITEM_LEATHER_HELMET: case ITEM_LEATHER_CHESTPLATE:
    case ITEM_LEATHER_LEGGINGS: case ITEM_LEATHER_BOOTS:
        return BLOCK_DIRT;
    case ITEM_IRON_HELMET: case ITEM_IRON_CHESTPLATE:
    case ITEM_IRON_LEGGINGS: case ITEM_IRON_BOOTS:
        return BLOCK_IRON_BLOCK;
    case ITEM_DIAMOND_HELMET: case ITEM_DIAMOND_CHESTPLATE:
    case ITEM_DIAMOND_LEGGINGS: case ITEM_DIAMOND_BOOTS:
        return BLOCK_DIAMOND_BLOCK;
    case ITEM_EGG: return BLOCK_SNOW_BLOCK;
    case ITEM_MILK_BUCKET: return BLOCK_IRON_BLOCK;
    case ITEM_FLINT_AND_STEEL: return BLOCK_IRON_BLOCK;
    case ITEM_GOLD_HELMET: case ITEM_GOLD_CHESTPLATE:
    case ITEM_GOLD_LEGGINGS: case ITEM_GOLD_BOOTS:
        return BLOCK_GOLD_BLOCK;
    case ITEM_APPLE: return BLOCK_LEAVES;
    case ITEM_SEEDS: return BLOCK_TALL_GRASS;
    case ITEM_WHEAT: return BLOCK_CROPS;
    case ITEM_BREAD: return BLOCK_SANDSTONE;
    case ITEM_PORK: return BLOCK_SAND;
    case ITEM_COOKED_PORK: return BLOCK_WOOD;
    case ITEM_CLAY_BALL: return BLOCK_CLAY;
    case ITEM_BRICK: return BLOCK_BRICKS;
    case ITEM_SNOWBALL: return BLOCK_SNOW_BLOCK;
    case ITEM_SUGAR: return BLOCK_SAND;
    case ITEM_PAPER: return BLOCK_WOOL;
    case ITEM_BOOK: return BLOCK_BOOKSHELF;
    case ITEM_BOWL: return BLOCK_WOOD;
    case ITEM_STEW: return BLOCK_PUMPKIN;
    case ITEM_SLIMEBALL: return BLOCK_LEAVES;
    case ITEM_ROSE_RED: return BLOCK_ROSE;
    case ITEM_DANDELION_YELLOW: return BLOCK_DANDELION;
    case ITEM_CACTUS_GREEN: return BLOCK_CACTUS;
    case ITEM_BONEMEAL: return BLOCK_SNOW_BLOCK;
    case ITEM_GOLDEN_APPLE: return BLOCK_GOLD_BLOCK;
    case ITEM_CHARCOAL: return BLOCK_COAL_ORE;
    case ITEM_FLINT: return BLOCK_GRAVEL;
    case ITEM_GHAST_TEAR: return BLOCK_GLOWSTONE;
    case ITEM_MINECART: return BLOCK_IRON_BLOCK;
    case ITEM_BOAT: return BLOCK_WOOD;
    default: return BLOCK_STONE;
    }
}

static unsigned material_catalog_icon(uint8_t item_id) {
    switch (item_id) {
    case ITEM_COAL: return 27;
    case ITEM_DIAMOND: return 31;
    case ITEM_REDSTONE_DUST: return 32;
    case ITEM_LAPIS_LAZULI: return 33;
    case ITEM_IRON_INGOT: return 29;
    case ITEM_GOLD_INGOT: return 30;
    case ITEM_STICK: return 26;
    case ITEM_APPLE: return 36;
    case ITEM_FLINT: return 34;
    default: return UINT32_MAX;
    }
}

static int sprite_on_segment(int x, int y, int x0, int y0, int x1, int y1) {
    const int dx = x1 - x0, dy = y1 - y0;
    if ((x - x0) * dy != (y - y0) * dx) return 0;
    if ((x < x0 && x < x1) || (x > x0 && x > x1)) return 0;
    if ((y < y0 && y < y1) || (y > y0 && y > y1)) return 0;
    return 1;
}

/* Original 16x16 stick and apple sprites. These intentionally duplicate the
   visual-catalog shapes so the default shipping path does not depend on the
   optional item sheet: the renderer otherwise falls back to a whole wood or
   leaf block for these thin/round items. */
static uint32_t stick_sprite_pixel(int x, int y) {
    if (sprite_on_segment(x, y, 5, 10, 10, 5)) return 0xc48f52u;
    if (sprite_on_segment(x, y, 4, 11, 10, 5)) return 0x8b5a2bu;
    if (sprite_on_segment(x, y, 3, 12, 10, 5) ||
        sprite_on_segment(x, y, 4, 12, 11, 5) ||
        ((x == 4 && y == 12) || (x == 11 && y == 5)))
        return 0x4a3119u;
    return 0;
}

static uint32_t apple_sprite_pixel(int x, int y) {
    if (x == 8 && y >= 4 && y <= 6) return 0x654321u;
    if ((x == 9 && y == 4) || (x == 10 && y == 5)) return 0x489834u;
    if (x >= 5 && x <= 7 && y >= 6 && y <= 7) return 0xf5b2a4u;
    if (x >= 5 && x <= 10 && y >= 10 && y <= 11) return 0x801818u;
    if (((x == 4 || x == 11) && y >= 7 && y <= 10)) return 0x801818u;
    if (x >= 5 && x <= 10 && y >= 6 && y <= 11) return 0xc82d2du;
    return 0;
}

static uint32_t material_sprite_pixel(uint8_t item_id, int x, int y) {
    if (x < 0 || x >= 16 || y < 0 || y >= 16) return 0;
    if (item_id == ITEM_STICK) return stick_sprite_pixel(x, y);
    if (item_id == ITEM_APPLE) return apple_sprite_pixel(x, y);
    return 0;
}

static void draw_material_sprite(Fbdev *fb, int x, int y, uint8_t item_id,
                                 int size) {
    if (size <= 0) return;
    for (int py = 0; py < size; ++py) {
        const int dst_y = y + py;
        if (dst_y < 0 || dst_y >= fb->height) continue;
        uint32_t *row = &fb->pixels[(size_t)dst_y * fb->width];
        for (int px = 0; px < size; ++px) {
            const int dst_x = x + px;
            if (dst_x < 0 || dst_x >= fb->width) continue;
            const uint32_t color = material_sprite_pixel(
                item_id, px * 16 / size, py * 16 / size);
            if (color != 0) row[dst_x] = color;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Large icons                                                               */
/* ------------------------------------------------------------------------- */

/* A full block drawn as the console inventories draw it: a small isometric
   cube, top face lit, the two visible sides shaded 80% and 60%. Every pixel
   of the box is mapped back onto its face's 16x16 tile (nearest, no blur), so
   a 16 px cube is exactly as crisp as the flat icon it replaces. Cutouts,
   liquids and partial shapes keep the flat tile: a torch or a flower is a
   sprite, not a cube. */
static int icon_is_cube(uint8_t id) {
    if (id == BLOCK_AIR || id == BLOCK_WATER || id == BLOCK_STATIONARY_LAVA ||
        id == BLOCK_FLOWING_LAVA)
        return 0;
    if (block_is_cutout(id)) return 0;
    return shape_is_full(id);
}

static uint32_t shade_rgb(Color c, int percent) {
    return ((uint32_t)(c.r * percent / 100) << 16) |
           ((uint32_t)(c.g * percent / 100) << 8) |
           (uint32_t)(c.b * percent / 100);
}

static void draw_block_cube(Fbdev *fb, int x, int y, int size, uint8_t id) {
    /* The faces the world draws: a downward ray strikes the top (step -1),
       so a log shows its rings above and its bark around. */
    const unsigned top = tile_for_block(id, 1, -1);
    const unsigned side = tile_for_block(id, 0, 1);
    const float s = (float)size / 16.0f;
    for (int py = 0; py < size; ++py) {
        const int dy = y + py;
        if (dy < 0 || dy >= fb->height) continue;
        uint32_t *row = &fb->pixels[(size_t)dy * fb->width];
        for (int px = 0; px < size; ++px) {
            const int dx = x + px;
            if (dx < 0 || dx >= fb->width) continue;
            /* Work in the 16-unit cube space. */
            const float cx = ((float)px + 0.5f) / s;
            const float cy = ((float)py + 0.5f) / s;
            unsigned tile;
            float u, v;
            int shade;
            const float a = ((cx - 8.0f) / 8.0f + cy / 4.0f) * 0.5f;
            const float b = (cy / 4.0f - (cx - 8.0f) / 8.0f) * 0.5f;
            if (a >= 0.0f && a < 1.0f && b >= 0.0f && b < 1.0f) {
                tile = top; u = a; v = b; shade = 100;
            } else if (cx < 8.0f) {
                const float fa = cx / 8.0f;
                const float fc = (cy - 4.0f - 4.0f * fa) / 8.0f;
                if (fc < 0.0f || fc >= 1.0f) continue;
                tile = side; u = fa; v = fc; shade = 80;
            } else {
                const float fa = (cx - 8.0f) / 8.0f;
                const float fc = (cy - 8.0f + 4.0f * fa) / 8.0f;
                if (fa >= 1.0f || fc < 0.0f || fc >= 1.0f) continue;
                tile = side; u = fa; v = fc; shade = 60;
            }
            int tx = (int)(u * 16.0f), ty = (int)(v * 16.0f);
            if (tx > 15) tx = 15;
            if (ty > 15) ty = 15;
            if (atlas_alpha(tile, tx, ty) < 128) continue;
            row[dx] = shade_rgb(tinted_texel(id, tile, tx, ty), shade);
        }
    }
}

/* The flat tile at any size (nearest). */
static void draw_block_flat(Fbdev *fb, int x, int y, int size, uint8_t id) {
    const unsigned tile = item_tile(id, 0);
    for (int py = 0; py < size; ++py) {
        const int dy = y + py;
        if (dy < 0 || dy >= fb->height) continue;
        uint32_t *row = &fb->pixels[(size_t)dy * fb->width];
        for (int px = 0; px < size; ++px) {
            const int dx = x + px;
            if (dx < 0 || dx >= fb->width) continue;
            const int tx = px * 16 / size, ty = py * 16 / size;
            if (atlas_alpha(tile, tx, ty) < 128) continue;
            row[dx] = pack(tinted_texel(id, tile, tx, ty));
        }
    }
}

static void draw_tool_sized(Fbdev *fb, int x, int y, int size,
                            uint8_t tool_kind) {
    const unsigned tile = tool_icon_tile(tool_kind);
    for (int py = 0; py < size; ++py) {
        const int dy = y + py;
        if (dy < 0 || dy >= fb->height) continue;
        uint32_t *row = &fb->pixels[(size_t)dy * fb->width];
        for (int px = 0; px < size; ++px) {
            const int dx = x + px;
            if (dx < 0 || dx >= fb->width) continue;
            if (tile == 0) {
                const uint32_t c = tool_glyph_pixel(tool_kind, px * 8 / size,
                                                    py * 8 / size);
                if (c) row[dx] = c;
                continue;
            }
            const int tx = px * 16 / size, ty = py * 16 / size;
            if (atlas_alpha(tile, tx, ty) < 128) continue;
            row[dx] = pack(atlas_sample(tile, tx, ty));
        }
    }
}

/* The hand-drawn item sprites (src/renderer/item_sprites.h, generated by
   scripts/generate_item_sprites.py): outlined classic-style silhouettes for
   the common materials, drawn at any size, nearest. Returns 0 when the item
   has none, so the catalog sheet still covers everything else. */
static int draw_item_sprite(Fbdev *fb, int x, int y, int size, uint8_t id) {
    const size_t count = sizeof(ITEM_SPRITES) / sizeof(ITEM_SPRITES[0]);
    for (size_t i = 0; i < count; ++i) {
        if (ITEM_SPRITES[i].item != (int)id) continue;
        const ItemSprite *sprite = &ITEM_SPRITES[i];
        const char *const *rows = ITEM_SPRITE_SHAPES[sprite->shape];
        for (int py = 0; py < size; ++py) {
            const int dy = y + py;
            if (dy < 0 || dy >= fb->height) continue;
            const char *row = rows[py * 16 / size];
            uint32_t *out = &fb->pixels[(size_t)dy * fb->width];
            for (int px = 0; px < size; ++px) {
                const int dx = x + px;
                if (dx < 0 || dx >= fb->width) continue;
                const char key = row[px * 16 / size];
                if (key == '.') continue;
                for (int k = 0; k < 8 && sprite->inks[k].key; ++k) {
                    if (sprite->inks[k].key == key) {
                        out[dx] = sprite->inks[k].rgb;
                        break;
                    }
                }
            }
        }
        return 1;
    }
    return 0;
}

/* One icon for any stack (block, material or tool) at any size. Below 12 px
   the cube would be a smudge, so small icons stay flat. */
static void draw_icon_sized(Fbdev *fb, int x, int y, int size, uint8_t kind,
                            uint8_t id) {
    if (kind == RECIPE_TOOL) {
        draw_tool_sized(fb, x, y, size, TOOL_OUTPUT_KIND(id));
        return;
    }
    if (kind == RECIPE_MATERIAL) {
        if (draw_item_sprite(fb, x, y, size, id)) return;
        const unsigned tile = material_catalog_icon(id);
        if (tile != UINT32_MAX && visual_ensure_items()) {
            visual_draw_tile(fb, &visual_item_sheet, tile, 16, 16, x, y, size,
                             size, 0u);
            return;
        }
        if (id == ITEM_STICK || id == ITEM_APPLE) {
            draw_material_sprite(fb, x, y, id, size);
            return;
        }
        id = material_icon_block(id);
    }
    if (!atlas_loaded) {
        rectangle(fb, x + size / 8, y + size / 8, size - size / 4,
                  size - size / 4, pack(block_color(id)));
        return;
    }
    if (size >= 12 && icon_is_cube(id))
        draw_block_cube(fb, x, y, size, id);
    else
        draw_block_flat(fb, x, y, size, id);
}

/* A stack count the way the console draws it: white digits with a dark drop
   shadow in the slot's bottom-right corner, so it reads over any icon. */
static void draw_count_shadowed(Fbdev *fb, int right, int bottom, int value) {
    const int width = value >= 10 ? 7 : 3;
    draw_number(fb, right - width + 1, bottom - 4, value, 0x1a1a1au);
    draw_number(fb, right - width, bottom - 5, value, 0xffffffu);
}

static void draw_stack_count(Fbdev *fb, int right, int bottom, int value) {
    if (value <= 1) return;
    draw_count_shadowed(fb, right, bottom, value);
}

/* A tool's remaining uses as the console's two-pixel bar: a black track and
   a fill that runs green -> yellow -> red as the tool wears. A fresh tool
   draws no bar, exactly as the era does. */
static void draw_wear_bar(Fbdev *fb, int x, int y, int width, int left,
                          int max) {
    if (max <= 0 || left >= max) return;
    if (left < 0) left = 0;
    const int fill = (left * width + max - 1) / max;
    const int ratio = left * 255 / max;
    const uint32_t color = ((uint32_t)(255 - ratio) << 16) |
                           ((uint32_t)ratio << 8);
    rectangle(fb, x, y, width, 2, 0x000000u);
    rectangle(fb, x, y, fill, 1, color);
}

/* Material names come from the game's own table so there is one list, not two
   that can drift. The "ITEM" fallback is kept for an id the material
   vocabulary does not cover. */
static const char *recipe_material_name(uint8_t id) {
    const char *name = game_item_name(id);
    return name[0] ? name : "ITEM";
}

static unsigned recipe_inventory_count(const Game *game,
                                       const RecipeIngredient *ingredient) {
    return ingredient->kind == RECIPE_BLOCK
               ? game_inv_count(game, RECIPE_BLOCK, ingredient->id)
               : game_inv_count(game, RECIPE_MATERIAL, ingredient->id);
}

static const char *const inventory_tab_names[INVENTORY_TAB_COUNT] = {
    "INVENTORY", "CATALOG", "CRAFT"};

/* Tab bar. It replaces the old "INVENTORY" title rather than sitting under it:
   a title line costs a whole row of content on this screen, and the tab that
   is lit already says which pane the player is looking at. */
static void draw_inventory_tabs(Fbdev *fb, int left, int top, int width,
                                int active) {
    const int tab_width = width / INVENTORY_TAB_COUNT;
    for (int i = 0; i < INVENTORY_TAB_COUNT; ++i) {
        const int x = left + i * tab_width;
        const int w = i == INVENTORY_TAB_COUNT - 1 ? width - i * tab_width
                                                   : tab_width;
        const int on = i == active;
        rectangle(fb, x, top, w - 2, 15, on ? PANEL_BG : 0xb0b0b0);
        rectangle(fb, x, top, w - 2, 1, PANEL_EDGE_LIGHT);
        rectangle(fb, x, top, 1, 15, PANEL_EDGE_LIGHT);
        rectangle(fb, x, top + 14, w - 2, 1, on ? PANEL_BG : PANEL_EDGE);
        rectangle(fb, x + w - 3, top, 1, 15, PANEL_EDGE);
        if (on) rectangle(fb, x, top + 13, w - 2, 2, TEXT_GOLD);
        const int tw = text_width(inventory_tab_names[i], 1);
        draw_text(fb, x + (w - 2 - tw) / 2, top + 4, inventory_tab_names[i],
                  on ? TEXT_DARK : TEXT_FAINT, 1);
    }
}

/* The INVENTORY pane: the 36-slot pool the player actually owns, laid out as
   a 9x4 grid, with the focused slot described underneath and the nine hotbar
   shortcuts below that. This is the pane that answers "what do I really
   have" — every count drawn here is read straight from the InvSlot it
   belongs to, so the screen cannot show a number the pool does not have. */
static void draw_inventory_pane(Fbdev *fb, const Game *game, int left,
                                int top, int width) {
    enum {
        GRID_COLUMNS = 9,
        GRID_ROWS = 4
    };
    const int cell_width = (width - 4) / GRID_COLUMNS;
    const int cell_height = 26;
    const int grid_x = left + 2;
    const int grid_y = top + 6;
    const int cursor = game->inv_cursor < INV_SLOT_LIMIT ? game->inv_cursor : 0;
    const int marked = game->inv_source;

    for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
        const int col = i % GRID_COLUMNS;
        const int row = i / GRID_COLUMNS;
        const int x = grid_x + col * cell_width;
        const int y = grid_y + row * cell_height;
        const InvSlot *slot = &game->slots[i];
        draw_slot_well(fb, x, y, cell_width - 2, cell_height - 2,
                       i == cursor);
        /* The mark is an underline, not a second border: the gold border
           already means "where you are pointing" and the two must stay
           readable at the same time (point here, move that). */
        if (marked == i)
            rectangle(fb, x + 2, y + cell_height - 4, cell_width - 6, 1,
                      TEXT_GOLD);
        if (slot->count == 0) continue;
        draw_icon_sized(fb, x + (cell_width - 2 - 16) / 2, y + 3, 16,
                        slot->kind, slot->id);
        /* Tools show no corner count: one tool fills its slot. Their wear is
           the console's bar under the icon, green to red; blocks and
           materials keep the white corner count. */
        if (slot->kind == RECIPE_TOOL)
            draw_wear_bar(fb, x + 3, y + cell_height - 6, cell_width - 8,
                          slot->durability,
                          tool_durability_for(TOOL_OUTPUT_KIND(slot->id),
                                              TOOL_OUTPUT_TIER(slot->id)));
        else
            draw_stack_count(fb, x + cell_width - 4, y + cell_height - 4,
                             slot->count);
    }

    /* What is under the cursor, in the largest type the panel fits: name,
       quantity, the stack ratio (the honest FULL/PARTIAL reading) — or, for
       a tool, its remaining uses — plus the hand line, which names exactly
       what the focused shortcut holds so every slot's usability is visible
       without guessing. */
    const int detail_y = grid_y + GRID_ROWS * cell_height + 4;
    const InvSlot *cur = &game->slots[cursor];
    rectangle(fb, left + 2, detail_y - 3, width - 4, 1, PANEL_EDGE);
    if (cur->count > 0) {
        char name[24];
        if (cur->kind == RECIPE_TOOL) {
            const uint8_t tool = TOOL_OUTPUT_KIND(cur->id);
            const uint8_t tier = TOOL_OUTPUT_TIER(cur->id);
            if (tool == TOOL_SHEARS)
                snprintf(name, sizeof(name), "SHEARS");
            else if (tool == TOOL_ROD)
                snprintf(name, sizeof(name), "FISHING ROD");
            else
                snprintf(name, sizeof(name), "%s %s", game_tier_name(tier),
                         game_tool_noun(tool));
        } else if (cur->kind == RECIPE_BLOCK)
            snprintf(name, sizeof(name), "%s", game_block_name(cur->id));
        else
            snprintf(name, sizeof(name), "%s", game_item_name(cur->id));
        const int scale = text_width(name, 2) <= width - 40 ? 2 : 1;
        if (cur->kind != RECIPE_TOOL) {
            char quantity[16];
            snprintf(quantity, sizeof(quantity), "X%u",
                     (unsigned)cur->count);
            draw_text(fb, left + width - 2 - text_width(quantity, 2),
                      detail_y + (scale == 2 ? 2 : 0), quantity, TEXT_DARK,
                      2);
        }
        draw_text(fb, left + 2, detail_y, name, TEXT_DARK, scale);
        if (cur->kind == RECIPE_TOOL) {
            char durability[20];
            snprintf(durability, sizeof(durability), "DUR %u/%d",
                     (unsigned)cur->durability,
                     tool_durability_for(TOOL_OUTPUT_KIND(cur->id),
                                         TOOL_OUTPUT_TIER(cur->id)));
            draw_text(fb, left + 2, detail_y + 14, durability, TEXT_DARK, 1);
        } else {
            char ratio[20];
            snprintf(ratio, sizeof(ratio), "%u/%u", (unsigned)cur->count,
                     inv_stack_limit(cur->kind));
            draw_text(fb, left + 2, detail_y + 14, ratio, TEXT_FAINT, 1);
        }
    } else {
        draw_text(fb, left + 2, detail_y, "EMPTY SLOT", TEXT_FAINT, 2);
    }
    if (marked >= 0 && marked < INV_SLOT_LIMIT && marked != cursor)
        draw_text(fb, left + width - text_width("MARKED", 1) - 2,
                  detail_y + 14, "MARKED", TEXT_DARK, 1);
    {
        /* The hand: what the focused shortcut actually holds. A tool shows
           its short label with wear, a block its name, anything else reads
           EMPTY — the slot's usability, stated, not implied. */
        const uint8_t focus =
            game->hotbar_index < 9 ? game->hotbar[game->hotbar_index]
                                   : HOTBAR_EMPTY;
        char hand[40];
        if (focus < INV_SLOT_LIMIT && game->slots[focus].count > 0) {
            const InvSlot *hand_slot = &game->slots[focus];
            if (hand_slot->kind == RECIPE_TOOL) {
                char tool[32];
                tool_label(game, tool, sizeof(tool));
                snprintf(hand, sizeof(hand), "HAND %s", tool);
            } else if (hand_slot->kind == RECIPE_BLOCK)
                snprintf(hand, sizeof(hand), "HAND %s",
                         game_block_name(hand_slot->id));
            else
                snprintf(hand, sizeof(hand), "HAND EMPTY");
        } else
            snprintf(hand, sizeof(hand), "HAND EMPTY");
        draw_text(fb, left + 2, detail_y + 24, hand, TEXT_DARK, 1);
    }

    /* The nine shortcuts, which are references into the pool above — the same
       stack, drawn twice, never a copy. A change in the grid shows here in the
       same frame. */
    {
        const int strip_y = detail_y + 32;
        const int strip_w = (width - 8 - 8 * 2) / 9;
        const int strip_x = left + 4;
        for (int i = 0; i < 9; ++i) {
            const int x = strip_x + i * (strip_w + 2);
            const uint8_t bound = game->hotbar[i];
            const int live = bound < INV_SLOT_LIMIT &&
                             game->slots[bound].count > 0;
            const int focused = i == game->hotbar_index;
            draw_slot_well(fb, x, strip_y, strip_w, 18, focused);
            if (!live) continue;
            const InvSlot *bound_slot = &game->slots[bound];
            draw_icon_sized(fb, x + (strip_w - 16) / 2, strip_y + 1, 16,
                            bound_slot->kind, bound_slot->id);
            if (bound_slot->kind != RECIPE_TOOL)
                draw_stack_count(fb, x + strip_w - 2, strip_y + 17,
                                 (int)bound_slot->count);
        }
    }
}/* The CATALOG pane: the whole library, paged 8x6, read-only. It lists every
   placeable block in placement order and then every material, so the two
   things the old BLOCKS and ITEMS panes mixed together are one consultable
   list again — and nothing this pane draws can be acted on. The HAVE count is
   the pool total for the entry, shown for reference only. */
static void draw_inventory_catalog(Fbdev *fb, const Game *game, int left,
                                   int top, int width) {
    enum {
        GRID_COLUMNS = 8,
        GRID_ROWS = 6,
        PAGE_SIZE = GRID_COLUMNS * GRID_ROWS
    };
    const int cell_width = (width - 4) / GRID_COLUMNS;
    const int cell_height = 22;
    const int count = game_catalog_count();
    const int cursor = game->catalog_index < count ? game->catalog_index : 0;
    const int pages = (count + PAGE_SIZE - 1) / PAGE_SIZE;
    const int page = cursor / PAGE_SIZE;
    char page_label[16];
    snprintf(page_label, sizeof(page_label), "%d/%d", page + 1, pages);
    draw_text(fb, left + width - text_width(page_label, 1) - 4, top, page_label,
              TEXT_FAINT, 1);
    const int first = page * PAGE_SIZE;
    const int visible = count - first < PAGE_SIZE ? count - first : PAGE_SIZE;
    const int grid_x = left + 2, grid_y = top + 10;
    for (int slot = 0; slot < visible; ++slot) {
        const int index = first + slot;
        const int col = slot % GRID_COLUMNS;
        const int row = slot / GRID_COLUMNS;
        const int x = grid_x + col * cell_width;
        const int y = grid_y + row * cell_height;
        const uint8_t kind = (uint8_t)game_catalog_kind(index);
        const uint8_t id = (uint8_t)game_catalog_id(index);
        const unsigned owned = game_inv_count(game, kind, id);
        draw_slot_well(fb, x, y, cell_width - 2, cell_height - 3,
                       index == cursor);
        draw_icon_sized(fb, x + (cell_width - 2 - 16) / 2, y + 1, 16, kind,
                        id);
        /* Owned stock as the white corner count; nothing for zero, so the
           entries the player actually has stand out from the library. */
        if (owned > 0)
            draw_count_shadowed(fb, x + cell_width - 4, y + cell_height - 5,
                                (int)owned);
    }
    /* The entry the cursor is on: name in the large font when it is stocked
       (or in creative, where everything is reachable), dimmed otherwise — the
       catalog always names the entry, it just does not promise you own it. */
    const int detail_y = grid_y + GRID_ROWS * cell_height + 6;
    const int owned = (int)game_inv_count(
        game, (uint8_t)game_catalog_kind(cursor), (uint8_t)game_catalog_id(cursor));
    rectangle(fb, left + 2, detail_y - 4, width - 4, 1, PANEL_EDGE);
    {
        const char *name = game_catalog_name(cursor);
        const int scale = text_width(name, 2) <= width - 40 ? 2 : 1;
        draw_text(fb, left + 2, detail_y, name,
                  owned > 0 ? TEXT_DARK : TEXT_FAINT, scale);
    }
    {
        const char *entry = game_catalog_name(cursor);
        char have[24];
        snprintf(have, sizeof(have), "HAVE %d", owned);
        /* Larger only when both fit side by side: a long entry name keeps
           its scale-2 row and HAVE drops to scale 1 rather than collide. */
        const int have_scale =
            text_width(entry, 2) + text_width(have, 2) <= width - 4 ? 2 : 1;
        draw_text(fb, left + width - text_width(have, have_scale) - 2,
                  detail_y, have, owned > 0 ? TEXT_DARK : TEXT_FAINT,
                  have_scale);
        draw_text(fb, left + 2, detail_y + 14,
                  game_catalog_kind(cursor) == RECIPE_BLOCK ? "BLOCK" : "ITEM",
                  TEXT_FAINT, 1);
    }
}

/* Availability marks beside each requirement. The bitmap font has neither a
   tick nor a cross — a character with no glyph draws a silent hole while
   still advancing — so both are drawn as pixels, 6x6, the smallest size that
   still reads at arm's length on a 240x240 panel. */
static void draw_mark_tick(Fbdev *fb, int x, int y, uint32_t color) {
    rectangle(fb, x, y + 3, 2, 2, color);
    rectangle(fb, x + 2, y + 2, 2, 2, color);
    rectangle(fb, x + 4, y + 0, 2, 2, color);
}

static void draw_mark_cross(Fbdev *fb, int x, int y, uint32_t color) {
    for (int i = 0; i < 6; ++i) {
        rectangle(fb, x + i, y + i, 1, 1, color);
        rectangle(fb, x + 5 - i, y + i, 1, 1, color);
    }
}

/* Copies `text` into `out`, cut to `max_width` pixels at scale 1 with a
   trailing '.' when anything was cut, so a long name never runs under the
   next column. */
static const char *fit_text(char *out, size_t size, const char *text,
                            int max_width) {
    snprintf(out, size, "%s", text);
    if (text_width(out, 1) <= max_width) return out;
    size_t length = strlen(out);
    while (length > 1 && text_width(out, 1) + 4 > max_width)
        out[--length] = '\0';
    while (length > 1 && out[length - 1] == ' ') out[--length] = '\0';
    if (length + 1 < size) {
        out[length] = '.';
        out[length + 1] = '\0';
    }
    return out;
}

/* A list row: lighter than a slot well so dark text keeps ~7:1 contrast,
   the selected row brighter still with the gold frame. */
static void draw_list_row(Fbdev *fb, int x, int y, int width, int height,
                          int selected) {
    rectangle(fb, x, y, width, height, selected ? 0xe6e6e6u : 0xb4b4b4u);
    rectangle(fb, x, y + height - 1, width, 1, 0x7a7a7au);
    if (selected) {
        rectangle(fb, x, y, width, 1, TEXT_GOLD);
        rectangle(fb, x, y + height - 1, width, 1, 0xc99a2eu);
        rectangle(fb, x, y, 1, height, TEXT_GOLD);
        rectangle(fb, x + width - 1, y, 1, height, 0xc99a2eu);
    }
}

/* The output a recipe makes, as an icon of any size. */
static void draw_recipe_output(Fbdev *fb, int x, int y, int size,
                               const CraftRecipe *recipe) {
    draw_icon_sized(fb, x, y, size, recipe->output_kind, recipe->output_id);
}

/* Small solid triangles for scroll hints: up when dir < 0, down otherwise. */
static void draw_scroll_mark(Fbdev *fb, int x, int y, int dir, uint32_t color) {
    for (int i = 0; i < 3; ++i) {
        const int row = dir < 0 ? y + i : y + 2 - i;
        rectangle(fb, x + 2 - i, row, 1 + 2 * i, 1, color);
    }
}

/* The era's crafting arrow, drawn: a shaft and a head, 13x9. */
static void draw_craft_arrow(Fbdev *fb, int x, int y, uint32_t color) {
    rectangle(fb, x, y + 3, 8, 3, color);
    for (int i = 0; i < 5; ++i)
        rectangle(fb, x + 8 + i, y + i, 1, 9 - 2 * i, color);
}

/* Any variant of a group affordable right now. */
static int craft_group_ready(const Game *game, int category, int group) {
    const int variants = game_craft_group_variant_count(category, group);
    for (int v = 0; v < variants; ++v) {
        const int recipe = game_craft_group_recipe(category, group, v);
        if (recipe >= 0 && game_can_craft_recipe(game, (uint8_t)recipe))
            return 1;
    }
    return 0;
}

/* The CRAFT pane, laid out like the console editions' crafting screen:
   a row of icon tabs for the categories (LEFT/RIGHT), a scrolling list of the
   category's items with their icons (UP/DOWN), and a detail card for the
   selected one - name, variant (L+LEFT/RIGHT), the 3x3 picture, the result
   slot and one have/need line per ingredient - ending in the button the
   confirm key presses. Every affordable item carries a drawn tick, so
   "can I make it" is a shape and not only a colour. The input map is
   unchanged; only the picture is new. */
static void draw_inventory_craft(Fbdev *fb, const Game *game, int left, int top,
                                 int width, int height) {
    const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[game->crafting_selection];
    const int ready = game_can_craft_recipe(game, game->crafting_selection);
    const int category = game->craft_category;

    /* --- Category tabs ---------------------------------------------- */
    const int categories = game_craft_category_count();
    const int tab_h = 20;
    for (int c = 0; c < categories; ++c) {
        const int tx = left + c * width / categories;
        const int tw = (c + 1) * width / categories - c * width / categories - 2;
        const int on = c == category;
        rectangle(fb, tx, top, tw, tab_h, on ? 0xdcdcdc : 0x9a9a9a);
        rectangle(fb, tx, top, tw, 1, PANEL_EDGE_LIGHT);
        rectangle(fb, tx, top, 1, tab_h, PANEL_EDGE_LIGHT);
        rectangle(fb, tx + tw - 1, top, 1, tab_h, PANEL_EDGE);
        if (on)
            rectangle(fb, tx, top + tab_h - 2, tw, 2, TEXT_GOLD);
        else
            rectangle(fb, tx, top + tab_h - 1, tw, 1, PANEL_EDGE);
        const int first = game_craft_group_recipe(c, 0, 0);
        if (first >= 0)
            draw_recipe_output(fb, tx + (tw - 16) / 2, top + 2, 16,
                               &MINENANO_CRAFT_RECIPES[first]);
    }

    /* --- Item list ---------------------------------------------------- */
    const int list_x = left, list_w = 104;
    const int header_y = top + tab_h + 4;
    const int groups = game_craft_category_group_count(category);
    draw_text(fb, list_x + 1, header_y, game_craft_category_name(category),
              TEXT_DARK, 1);
    if (groups > 0) {
        char position[16];
        snprintf(position, sizeof(position), "%d/%d", game->craft_group + 1,
                 groups);
        draw_text(fb, list_x + list_w - text_width(position, 1) - 2, header_y,
                  position, TEXT_FAINT, 1);
    }
    const int row_h = 17;
    const int list_y = header_y + 9;
    const int visible = (top + height - list_y) / row_h;
    int first_row = game->craft_group - visible / 2;
    if (first_row > groups - visible) first_row = groups - visible;
    if (first_row < 0) first_row = 0;
    for (int r = 0; r < visible && first_row + r < groups; ++r) {
        const int g = first_row + r;
        const int ry = list_y + r * row_h;
        const int selected = g == game->craft_group;
        const int can = craft_group_ready(game, category, g);
        draw_list_row(fb, list_x, ry, list_w, row_h - 1, selected);
        const int shown = game_craft_group_recipe(
            category, g, selected ? game->craft_variant : 0);
        if (shown >= 0)
            draw_recipe_output(fb, list_x + 1, ry, 16,
                               &MINENANO_CRAFT_RECIPES[shown]);
        char name[32];
        draw_text(fb, list_x + 19, ry + 6,
                  fit_text(name, sizeof(name),
                           game_craft_group_name(category, g), list_w - 30),
                  can ? TEXT_DARK : 0x555555u, 1);
        if (can) draw_mark_tick(fb, list_x + list_w - 9, ry + 5, PANEL_GOOD);
    }
    if (first_row > 0)
        draw_scroll_mark(fb, list_x + list_w / 2 - 2, list_y - 4, -1, TEXT_DARK);
    if (first_row + visible < groups)
        draw_scroll_mark(fb, list_x + list_w / 2 - 2,
                         list_y + visible * row_h, 1, TEXT_DARK);

    /* --- Detail card -------------------------------------------------- */
    const int dx = left + list_w + 4;
    const int dw = width - list_w - 4;
    int y = header_y;
    {
        const int scale = text_width(recipe->name, 2) <= dw ? 2 : 1;
        draw_text(fb, dx + (dw - text_width(recipe->name, scale)) / 2, y,
                  recipe->name, TEXT_DARK, scale);
        y += scale == 2 ? 13 : 9;
    }
    const int variants = game_craft_group_variant_count(category,
                                                        game->craft_group);
    if (variants > 1) {
        const char *label = game_craft_variant_label(category, game->craft_group,
                                                     game->craft_variant);
        char line[32];
        snprintf(line, sizeof(line), "< %s >", label);
        char index[12];
        snprintf(index, sizeof(index), "%d/%d", game->craft_variant + 1,
                 variants);
        const int lw = text_width(line, 1);
        draw_slot_well(fb, dx + (dw - lw) / 2 - 4, y - 2, lw + 8, 9, 0);
        draw_text(fb, dx + (dw - lw) / 2, y, line, TEXT_DARK, 1);
        draw_text(fb, dx + dw - text_width(index, 1), y, index, TEXT_FAINT, 1);
        y += 10;
    } else {
        y += 2;
    }

    /* The 3x3 picture, the arrow and the result slot. */
    const int cell = 18;
    const int grid_x = dx + 1;
    const int grid_y = y;
    for (int slot = 0; slot < 9; ++slot) {
        const int cx = grid_x + (slot % 3) * (cell + 1);
        const int cy = grid_y + (slot / 3) * (cell + 1);
        draw_slot_well(fb, cx, cy, cell, cell, 0);
        if (recipe->pattern[slot]) {
            const RecipeIngredient *ingredient =
                &recipe->ingredients[recipe->pattern[slot] - 1];
            draw_icon_sized(fb, cx + 1, cy + 1, 16, ingredient->kind,
                            ingredient->id);
        }
    }
    const int grid_size = 3 * cell + 2;
    const int out_size = 28;
    const int out_x = dx + dw - out_size - 1;
    const int out_y = grid_y + (grid_size - out_size) / 2;
    draw_craft_arrow(fb,
                     grid_x + grid_size + (out_x - grid_x - grid_size - 13) / 2,
                     grid_y + grid_size / 2 - 4, ready ? PANEL_GOOD : 0x6f6f6f);
    draw_slot_well(fb, out_x, out_y, out_size, out_size, ready);
    draw_recipe_output(fb, out_x + 2, out_y + 2, 24, recipe);
    if (recipe->output_kind != RECIPE_TOOL)
        draw_stack_count(fb, out_x + out_size - 2, out_y + out_size - 2,
                         recipe->output_count);
    y = grid_y + grid_size + 4;

    /* One line per ingredient: icon, name, have/need, tick or cross. */
    const int button_h = 14;
    const int button_y = top + height - button_h - 1;
    for (uint8_t i = 0; i < recipe->ingredient_count; ++i) {
        if (y + 9 > button_y - 2) break;
        const RecipeIngredient *ingredient = &recipe->ingredients[i];
        const char *name = ingredient->kind == RECIPE_BLOCK
                               ? game_block_name(ingredient->id)
                               : recipe_material_name(ingredient->id);
        const unsigned have = recipe_inventory_count(game, ingredient);
        const int line_ok = have >= ingredient->count;
        char count[16];
        snprintf(count, sizeof(count), "%u/%u", have > 99 ? 99u : have,
                 (unsigned)ingredient->count);
        draw_icon_sized(fb, dx, y, 8, ingredient->kind, ingredient->id);
        const int count_x = dx + dw - 9 - text_width(count, 1);
        char clipped[24];
        snprintf(clipped, sizeof(clipped), "%s", name);
        while (clipped[0] && dx + 10 + text_width(clipped, 1) > count_x - 3)
            clipped[strlen(clipped) - 1] = '\0';
        draw_text(fb, dx + 10, y + 2, clipped, TEXT_DARK, 1);
        draw_text(fb, count_x, y + 2, count, line_ok ? PANEL_GOOD : PANEL_BAD,
                  1);
        if (line_ok)
            draw_mark_tick(fb, dx + dw - 6, y + 1, PANEL_GOOD);
        else
            draw_mark_cross(fb, dx + dw - 6, y + 1, PANEL_BAD);
        y += 10;
    }

    /* The confirm button: a lit "A CRAFT" when it can be made, otherwise
       the reason, in the panel's dark red. */
    if (ready) {
        rectangle(fb, dx, button_y, dw, button_h, 0x5fae5f);
        rectangle(fb, dx, button_y, dw, 1, 0x9fdc9f);
        rectangle(fb, dx, button_y + button_h - 1, dw, 1, 0x2d6b2d);
        const char *hint = "A CRAFT";
        const int w = prompts_layout(fb, 0, 0, hint, TEXT_DARK, 0);
        draw_prompts(fb, dx + (dw - w) / 2, button_y + 5, hint, 0x0f2a0f);
    } else {
        draw_slot_well(fb, dx, button_y, dw, button_h, 0);
        const char *text = "NEED ITEMS";
        draw_text(fb, dx + (dw - text_width(text, 1)) / 2, button_y + 5, text,
                  PANEL_BAD, 1);
    }
}

/* The shared frame: panel, tab bar, the active pane, the control hint. Both
   entry points draw through here, so the crafting-table screen and the
   inventory's craft pane cannot drift apart. */
static void draw_inventory_screen(Fbdev *fb, const Game *game, int tab) {
    if (tab < 0 || tab >= INVENTORY_TAB_COUNT) tab = INVENTORY_TAB_INVENTORY;
    const int width = fb->width < 240 ? fb->width - 8 : 232;
    const int height = fb->height < 240 ? fb->height - 12 : 228;
    const int left = (fb->width - width) / 2;
    const int top = (fb->height - height) / 2;
    draw_panel(fb, left, top, width, height);
    draw_inventory_tabs(fb, left + 4, top + 6, width - 8, tab);
    const int content_top = top + 26;
    const int content_height = height - 26 - 18;
    switch (tab) {
        case INVENTORY_TAB_CATALOG:
            draw_inventory_catalog(fb, game, left + 4, content_top, width - 8);
            break;
        case INVENTORY_TAB_CRAFT:
            draw_inventory_craft(fb, game, left + 4, content_top, width - 8,
                                 content_height);
            break;
        default:
            draw_inventory_pane(fb, game, left + 4, content_top, width - 8);
            break;
    }
    /* The hint has to name the keys that exist on THIS pane. The craft pane is
       the one screen in the game where up/down and left/right do different
       things (one recipe vs a page of them), and it was the only pane whose
       hint did not mention navigation at all � a player who opened it from a
       table had no way to learn that the recipe could be changed. */
    const int hint_y = top + height - 15;
    if (game->status_message != STATUS_NONE) {
        /* A refusal takes this line while it is live. The message used to be
           drawn only by the world HUD, so one raised from inside a panel � a
           hotbar pin with no stock, a recipe with no materials � expired
           unseen: the timer ran down while the panel covered the only place
           the message could appear, and the player's action looked like
           nothing had happened. This band is the panel's own reserved line, so
           showing the message here cannot cover any content. */
        draw_text_centered(fb, hint_y, game_status_text(game->status_message),
                           game_status_is_bad(game->status_message)
                               ? PANEL_BAD
                               : PANEL_GOOD,
                           2);
    } else {
        draw_prompts_centered(fb, hint_y + 2,
                              tab == INVENTORY_TAB_CRAFT
                                  ? "LR TYPE  UD ITEM  L+LR VARIANT  SEL TAB  B BACK"
                                  : tab == INVENTORY_TAB_CATALOG
                                        ? "DPAD BROWSE  SEL TAB  B BACK"
                                        : "A MOVE  L+A DROP  L+X HALF  R EQUIP  Y USE",
                              TEXT_DARK);
    }
}

static void draw_inventory(Fbdev *fb, const Game *game) {
    draw_inventory_screen(fb, game, game->inventory_tab);
}

/* Standing at a crafting table opens the same screen on its craft pane. There
   is one recipe browser in the program, not two that can drift apart: this
   entry point differs from the inventory's only in which tab it starts on. */
static void draw_crafting(Fbdev *fb, const Game *game) {
    draw_inventory_screen(fb, game, INVENTORY_TAB_CRAFT);
}

static void draw_furnace(Fbdev *fb, const Game *game) {
    const FurnaceEntity *f = game_furnace_at(game, game->target_x,
                                              game->target_y, game->target_z);
    const int width = fb->width < 210 ? fb->width - 8 : 210;
    const int height = 118;
    const int left = (fb->width - width) / 2;
    const int top = (fb->height - height) / 2;
    draw_panel(fb, left, top, width, height);
    draw_text_centered(fb, top + 9, "FURNACE", TEXT_DARK, 2);
    const char *labels[3] = {"INPUT", "FUEL", "OUTPUT"};
    char value[32];
    const int row_y[3] = {top + 31, top + 50, top + 69};
    for (int i = 0; i < 3; ++i) {
        const int sel = game->furnace_selection == i;
        draw_slot_well(fb, left + 10, row_y[i] - 2, width - 20, 16, sel);
        draw_text(fb, left + 16, row_y[i], labels[i],
                  sel ? TEXT_DARK : TEXT_FAINT, 2);
        /* The stocked item as an icon between the label and its count. The
           slot stores a bare id that block and material vocabularies share
           (planks and sticks are both 6), so the kind is whichever
           vocabulary the slot's own label came from. */
        uint8_t shown_id = 0, shown_count = 0;
        if (f) {
            if (i == 0) { shown_id = f->input_id; shown_count = f->input_count; }
            if (i == 1) { shown_id = f->fuel_id; shown_count = f->fuel_count; }
            if (i == 2) { shown_id = f->output_id; shown_count = f->output_count; }
        }
        if (shown_count) {
            const char *slot_label = game_furnace_slot_label(i, shown_id);
            if (slot_label[0]) {
                const uint8_t kind =
                    strcmp(slot_label, game_block_name(shown_id)) == 0
                        ? RECIPE_BLOCK : RECIPE_MATERIAL;
                draw_icon_sized(fb, left + 80, row_y[i] - 2, 16, kind,
                                shown_id);
            }
        }
        uint8_t id = 0, count = 0;
        if (f) {
            if (i == 0) { id = f->input_id; count = f->input_count; }
            if (i == 1) { id = f->fuel_id; count = f->fuel_count; }
            if (i == 2) { id = f->output_id; count = f->output_count; }
        }
        if (count) {
            const char *label = game_furnace_slot_label(i, id);
            if (label[0])
                snprintf(value, sizeof(value), "%s %02u", label, count);
            else
                snprintf(value, sizeof(value), "%02u", count);
        } else snprintf(value, sizeof(value), "EMPTY");
        draw_text(fb, left + width - text_width(value, 2) - 16, row_y[i],
                  value, TEXT_DARK, 2);
    }
    if (f && f->cook_ticks) {
        const int bar_width = (width - 24) * f->cook_ticks / 200;
        rectangle(fb, left + 12, top + 91, width - 24, 4, PANEL_SLOT_DARK);
        rectangle(fb, left + 12, top + 91, bar_width, 4, TEXT_GOLD);
    }
    /* Same rule as the inventory panes: a live refusal takes the hint line, so
       "press A with no ore and no fuel" is answered on the screen that asked
       the question instead of only in a world HUD the panel is covering. */
    if (game->status_message != STATUS_NONE) {
        draw_text_centered(fb, top + 101, game_status_text(game->status_message),
                           game_status_is_bad(game->status_message) ? PANEL_BAD
                                                                    : PANEL_GOOD,
                           2);
    } else {
        draw_prompts_centered(fb, top + 102, "UD SELECT  A MOVE  B CLOSE",
                              TEXT_DARK);
    }
}

/* The chest screen: the classic two grids in one panel. The chest slots sit
   on top (2 rows single, 4 rows double), the player's own 36 pool slots
   underneath, and ONE cursor walks all positions (game_chest_view_slots()).
   Slots come from game_chest_view_slot_at so the screen shows exactly what
   the cursor can reach. The same slot wells, item icons and corner counts
   the inventory pane uses are drawn here from the same helpers, so the two
   screens cannot drift apart about how an item looks. */
static void draw_chest(Fbdev *fb, const Game *game) {
    const int is_double = game_chest_is_double(game);
    const int chest_rows = is_double ? 4 : 2;
    const ChestEntity *chest = game_open_chest(game);
    (void)chest;
    const int width = fb->width < 240 ? fb->width - 8 : 232;
    const int height = fb->height < 240 ? fb->height - 12 : 228;
    const int left = (fb->width - width) / 2;
    const int top = (fb->height - height) / 2;
    draw_panel(fb, left, top, width, height);
    draw_text_centered(fb, top + 5, is_double ? "DOUBLE CHEST" : "CHEST",
                       TEXT_DARK, 2);

    enum { COLS = 9 };
    const int cell_w = (width - 8) / COLS;
    /* Eight rows must still leave room for the divider, the detail line and
       the status line: the double grid runs tighter cells, same icons. */
    const int cell_h = is_double ? 18 : 22;
    const int grid_x = left + 4;
    const int grid_y = top + 20;
    const int count = game_chest_view_slots(game);
    const int cursor = game->chest_selection < count ? game->chest_selection : 0;
    const int marked = game->inv_source;

    for (int i = 0; i < count; ++i) {
        const int col = i % COLS;
        const int row = i / COLS;
        const int x = grid_x + col * cell_w;
        const int y = grid_y + row * cell_h;
        const InvSlot *slot = game_chest_view_slot_at(game, i);
        draw_slot_well(fb, x, y, cell_w - 2, cell_h - 2, i == cursor);
        if (marked == i)
            rectangle(fb, x + 2, y + cell_h - 4, cell_w - 6, 1, TEXT_GOLD);
        if (!slot || slot->count == 0) continue;
        /* Same slot language as the inventory: a large icon (16 px when
           the cell has the room), the white corner count, the wear bar. */
        int icon = cell_h - 4 < cell_w - 4 ? cell_h - 4 : cell_w - 4;
        if (icon > 16) icon = 16;
        draw_icon_sized(fb, x + (cell_w - 2 - icon) / 2,
                        y + (cell_h - 2 - icon) / 2, icon, slot->kind,
                        slot->id);
        if (slot->kind == RECIPE_TOOL)
            draw_wear_bar(fb, x + 2, y + cell_h - 5, cell_w - 6,
                          slot->durability,
                          tool_durability_for(TOOL_OUTPUT_KIND(slot->id),
                                              TOOL_OUTPUT_TIER(slot->id)));
        else
            draw_stack_count(fb, x + cell_w - 4, y + cell_h - 3, slot->count);
    }
    /* A divider names the two halves: the chest's own rows above it, the
       player's pool below. Without it, identical rows read as one grid and
       the direction of a move is guesswork. */
    {
        const int divider_y = grid_y + chest_rows * cell_h - 2;
        rectangle(fb, left + 4, divider_y, width - 8, 1, PANEL_EDGE);
        draw_text(fb, left + 6, divider_y + 2, "YOUR ITEMS", TEXT_FAINT, 1);
    }

    const int detail_y = grid_y + (chest_rows + 4) * cell_h + 6;
    const InvSlot *cur = game_chest_view_slot_at(game, cursor);
    if (cur && cur->count > 0) {
        char name[24];
        if (cur->kind == RECIPE_TOOL && tool_is_tierless(TOOL_OUTPUT_KIND(cur->id)))
            snprintf(name, sizeof(name), "%s",
                     game_tool_noun(TOOL_OUTPUT_KIND(cur->id)));
        else if (cur->kind == RECIPE_TOOL)
            snprintf(name, sizeof(name), "%s %s",
                     game_tier_name(TOOL_OUTPUT_TIER(cur->id)),
                     game_tool_noun(TOOL_OUTPUT_KIND(cur->id)));
        else if (cur->kind == RECIPE_BLOCK)
            snprintf(name, sizeof(name), "%s", game_block_name(cur->id));
        else
            snprintf(name, sizeof(name), "%s", game_item_name(cur->id));
        char quantity[16];
        snprintf(quantity, sizeof(quantity), "X%u", (unsigned)cur->count);
        draw_text(fb, left + 6, detail_y, name, TEXT_DARK, 2);
        draw_text(fb, left + width - text_width(quantity, 2) - 6,
                  detail_y, quantity, TEXT_DARK, 2);
    } else {
        draw_text(fb, left + 6, detail_y, "EMPTY SLOT", TEXT_FAINT, 2);
    }
    if (game->status_message != STATUS_NONE) {
        draw_text_centered(fb, top + height - 13,
                           game_status_text(game->status_message),
                           game_status_is_bad(game->status_message) ? PANEL_BAD
                                                                    : PANEL_GOOD,
                           2);
    } else {
        draw_prompts_centered(fb, top + height - 12,
                              "A MOVE  L+X HALF  Y DROP  B CLOSE", TEXT_DARK);
    }
}

/* The dispenser screen: 9 box slots on top in one row, the 36 pool slots
   underneath, one cursor over all 45 (game_dispenser_view_slots()). Slots
   come from game_dispenser_view_slot_at so the screen shows exactly what
   the cursor can reach. */
static void draw_dispenser(Fbdev *fb, const Game *game) {
    const int width = fb->width < 240 ? fb->width - 8 : 232;
    const int height = fb->height < 240 ? fb->height - 12 : 228;
    const int left = (fb->width - width) / 2;
    const int top = (fb->height - height) / 2;
    draw_panel(fb, left, top, width, height);
    draw_text_centered(fb, top + 5, "DISPENSER", TEXT_DARK, 2);

    enum { COLS = 9 };
    const int cell_w = (width - 8) / COLS;
    const int cell_h = 22;
    const int grid_x = left + 4;
    const int grid_y = top + 20;
    const int count = game_dispenser_view_slots(game);
    const int cursor = game->dispenser_selection < count ? game->dispenser_selection : 0;
    const int marked = game->inv_source;

    for (int i = 0; i < count; ++i) {
        const int col = i % COLS;
        const int row = i / COLS;
        const int x = grid_x + col * cell_w;
        const int y = grid_y + row * cell_h;
        const InvSlot *slot = game_dispenser_view_slot_at(game, i);
        draw_slot_well(fb, x, y, cell_w - 2, cell_h - 2, i == cursor);
        if (marked == i)
            rectangle(fb, x + 2, y + cell_h - 4, cell_w - 6, 1, TEXT_GOLD);
        if (!slot || slot->count == 0) continue;
        /* Same slot language as the inventory: a large icon (16 px when
           the cell has the room), the white corner count, the wear bar. */
        int icon = cell_h - 4 < cell_w - 4 ? cell_h - 4 : cell_w - 4;
        if (icon > 16) icon = 16;
        draw_icon_sized(fb, x + (cell_w - 2 - icon) / 2,
                        y + (cell_h - 2 - icon) / 2, icon, slot->kind,
                        slot->id);
        if (slot->kind == RECIPE_TOOL)
            draw_wear_bar(fb, x + 2, y + cell_h - 5, cell_w - 6,
                          slot->durability,
                          tool_durability_for(TOOL_OUTPUT_KIND(slot->id),
                                              TOOL_OUTPUT_TIER(slot->id)));
        else
            draw_stack_count(fb, x + cell_w - 4, y + cell_h - 3, slot->count);
    }
    {
        const int divider_y = grid_y + cell_h - 2;
        rectangle(fb, left + 4, divider_y, width - 8, 1, PANEL_EDGE);
        draw_text(fb, left + 6, divider_y + 2, "YOUR ITEMS", TEXT_FAINT, 1);
    }

    const int detail_y = grid_y + 5 * cell_h + 6;
    const InvSlot *cur = game_dispenser_view_slot_at(game, cursor);
    if (cur && cur->count > 0) {
        char name[24];
        if (cur->kind == RECIPE_TOOL && tool_is_tierless(TOOL_OUTPUT_KIND(cur->id)))
            snprintf(name, sizeof(name), "%s",
                     game_tool_noun(TOOL_OUTPUT_KIND(cur->id)));
        else if (cur->kind == RECIPE_TOOL)
            snprintf(name, sizeof(name), "%s %s",
                     game_tier_name(TOOL_OUTPUT_TIER(cur->id)),
                     game_tool_noun(TOOL_OUTPUT_KIND(cur->id)));
        else if (cur->kind == RECIPE_BLOCK)
            snprintf(name, sizeof(name), "%s", game_block_name(cur->id));
        else
            snprintf(name, sizeof(name), "%s", game_item_name(cur->id));
        char quantity[16];
        snprintf(quantity, sizeof(quantity), "X%u", (unsigned)cur->count);
        draw_text(fb, left + 6, detail_y, name, TEXT_DARK, 2);
        draw_text(fb, left + width - text_width(quantity, 2) - 6,
                  detail_y, quantity, TEXT_DARK, 2);
    } else {
        draw_text(fb, left + 6, detail_y, "EMPTY SLOT", TEXT_FAINT, 2);
    }
    if (game->status_message != STATUS_NONE) {
        draw_text_centered(fb, top + height - 13,
                           game_status_text(game->status_message),
                           game_status_is_bad(game->status_message) ? PANEL_BAD
                                                                    : PANEL_GOOD,
                           2);
    } else {
        draw_prompts_centered(fb, top + height - 12,
                              "A MOVE  L+X HALF  Y DROP  B CLOSE", TEXT_DARK);
    }
}

/* ------------------------------------------------------------------------- */
/* Ray casting                                                               */
/* ------------------------------------------------------------------------- */

static void uv_from_frac(float u, float v, int *tx, int *ty) {
    u -= (float)minenano_floorf(u);
    v -= (float)minenano_floorf(v);
    *tx = (int)(u * (float)TILE_SIZE);
    *ty = (int)((1.0f - v) * (float)TILE_SIZE);
    if (*tx < 0) *tx = 0;
    if (*tx >= TILE_SIZE) *tx = TILE_SIZE - 1;
    if (*ty < 0) *ty = 0;
    if (*ty >= TILE_SIZE) *ty = TILE_SIZE - 1;
}

/* Sample the face UV of an entry hit without a second DDA; used by cutout. */
static int face_uv(const Game *game, float rx, float ry, float rz,
                   int face_axis, float distance, int *tx, int *ty) {
    const float hit_x = game->x + rx * distance;
    const float hit_y = game->y + ry * distance;
    const float hit_z = game->z + rz * distance;
    float u, v;
    if (face_axis == 0) { u = hit_z; v = hit_y; }
    else if (face_axis == 1) { u = hit_x; v = hit_z; }
    else { u = hit_x; v = hit_y; }
    uv_from_frac(u, v, tx, ty);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Partial shapes (FASE shapes)                                              */
/* ------------------------------------------------------------------------- */

/* Entry of a ray into one cell-local box, by the slab method. The caller has
   already established that the ray is inside the cell, so only the entry
   matters. Returns 1 and fills the entry t, the axis crossed and the step
   sign when the box is struck ahead of `t_from` and no later than `t_to`;
   returns 0 when the ray misses the box or is already inside it. Requiring
   `t_in >= t_from` is the same contract the cutout branch uses for its quads
   and is what keeps a ray from re-entering a box it is standing in. */
static int ray_box_entry(float px, float py, float pz, float rx, float ry,
                         float rz, float ox, float oy, float oz,
                         const ShapeBox *box, float t_from, float t_to,
                         float *t_in, int *axis, int *step) {
    const float lo[3] = {ox + box->x0, oy + box->y0, oz + box->z0};
    const float hi[3] = {ox + box->x1, oy + box->y1, oz + box->z1};
    const float o[3] = {px, py, pz};
    const float d[3] = {rx, ry, rz};
    float tmin = -1.0e30f, tmax = 1.0e30f;
    int hit_axis = -1;
    for (int a = 0; a < 3; ++a) {
        if (d[a] == 0.0f) {
            /* Parallel to this slab: inside it for the whole ray, or never. */
            if (o[a] < lo[a] || o[a] > hi[a]) return 0;
            continue;
        }
        float t1 = (lo[a] - o[a]) / d[a];
        float t2 = (hi[a] - o[a]) / d[a];
        if (t1 > t2) {
            const float swap = t1;
            t1 = t2;
            t2 = swap;
        }
        if (t1 > tmin) {
            tmin = t1;
            hit_axis = a;
        }
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return 0;
    }
    if (hit_axis < 0) return 0;              /* ray inside the box: no entry */
    if (tmin < t_from || tmin > t_to) return 0;
    *t_in = tmin;
    *axis = hit_axis;
    *step = d[hit_axis] > 0.0f ? 1 : -1;
    return 1;
}

/* Texel of a hit on a box face, with the tile stretched across the face's own
   extent. A full cube is the [0,1] box, so this is the general form of
   face_uv: a bottom slab's side shows the whole tile compressed into half a
   block, which is what the era did, rather than the top half of the tile. */
static void face_uv_box(const Game *game, int bx, int by, int bz, int face_axis,
                        float distance, float rx, float ry, float rz,
                        const ShapeBox *box, int *tx, int *ty) {
    const float hx = game->x + rx * distance - (float)bx;
    const float hy = game->y + ry * distance - (float)by;
    const float hz = game->z + rz * distance - (float)bz;
    float u, v, u0, u1, v0, v1;
    if (face_axis == 0) {
        u = hz; u0 = box->z0; u1 = box->z1;
        v = hy; v0 = box->y0; v1 = box->y1;
    } else if (face_axis == 1) {
        u = hx; u0 = box->x0; u1 = box->x1;
        v = hz; v0 = box->z0; v1 = box->z1;
    } else {
        u = hx; u0 = box->x0; u1 = box->x1;
        v = hy; v0 = box->y0; v1 = box->y1;
    }
    const float du = u1 - u0, dv = v1 - v0;
    float un = du > 0.0f ? (u - u0) / du : 0.0f;
    float vn = dv > 0.0f ? (v - v0) / dv : 0.0f;
    if (un < 0.0f) un = 0.0f;
    if (un > 1.0f) un = 1.0f;
    if (vn < 0.0f) vn = 0.0f;
    if (vn > 1.0f) vn = 1.0f;
    int t_x = (int)(un * (float)TILE_SIZE);
    int t_y = (int)((1.0f - vn) * (float)TILE_SIZE);
    if (t_x < 0) t_x = 0;
    if (t_x >= TILE_SIZE) t_x = TILE_SIZE - 1;
    if (t_y < 0) t_y = 0;
    if (t_y >= TILE_SIZE) t_y = TILE_SIZE - 1;
    *tx = t_x;
    *ty = t_y;
}

/* The metadata of the last cell the detailed walk hit AS A SHAPE, carried out
   of cast_impl so the shading does not re-resolve the column once per pixel.
   The cell travels with it and is checked, so a hit that did not come through
   the shape branch � a cutout sprite, a water re-cast � falls back to a lookup
   instead of inheriting a stale value. */
static uint8_t last_shape_meta = 0;
static int last_shape_cx = -1, last_shape_cy = -1, last_shape_cz = -1;

/* The shape box a hit actually struck, so the shading can normalize to it.
   Returns 0 for a full cube (the caller then uses the plain cell fraction),
   for a shape with no boxes, and when the hit does not land on any box face. */
static int hit_shape_box(const Game *game, uint8_t id, int bx, int by, int bz,
                         int face_axis, float distance, float rx, float ry,
                         float rz, ShapeBox *out) {
    if (!shape_hit_enabled) return 0;
    /* A cutout sprite is drawn as its own quad, which already carries the whole
       tile; normalizing that to the collision box would shrink the sprite into
       the box's corner. The torch is the case that matters. */
    if (block_is_cutout(id)) return 0;
    if (shape_is_full(id)) return 0;
    uint8_t meta = 0;
    if (bx == last_shape_cx && by == last_shape_cy && bz == last_shape_cz) {
        meta = last_shape_meta;
    } else if (world_get_meta(game->world, bx, by, bz, &meta) !=
               WORLD_ACCESS_OK) {
        meta = 0;
    }
    ShapeBox boxes[SHAPE_MAX_BOXES];
    int n = (int)shape_boxes(id, meta, boxes, SHAPE_MAX_BOXES);
    /* Fence connectivity: side bars only with a fence neighbour. Filtered
       here too so the UV normalization matches the ray hit (2-4 reads, only
       on fence hits). */
    if (id == BLOCK_FENCE && n > 1 && game && game->world)
        n = fence_filter_boxes(game, bx, by, bz, boxes, n);
    if (n <= 0) return 0;
    const float lx = game->x + rx * distance - (float)bx;
    const float ly = game->y + ry * distance - (float)by;
    const float lz = game->z + rz * distance - (float)bz;
    const float eps = 0.002f;
    for (int i = 0; i < n; ++i) {
        const ShapeBox *b = &boxes[i];
        int on_face;
        if (face_axis == 0)
            on_face = ly >= b->y0 - eps && ly <= b->y1 + eps &&
                      lz >= b->z0 - eps && lz <= b->z1 + eps;
        else if (face_axis == 1)
            on_face = lx >= b->x0 - eps && lx <= b->x1 + eps &&
                      lz >= b->z0 - eps && lz <= b->z1 + eps;
        else
            on_face = lx >= b->x0 - eps && lx <= b->x1 + eps &&
                      ly >= b->y0 - eps && ly <= b->y1 + eps;
        if (on_face) {
            *out = *b;
            return 1;
        }
    }
    return 0;
}

/* Cheap AO: count solid cells ringing the face the ray entered through (the
   cell just outside the hit face, offset along the two tangent axes), then
   bias downward faces. Four accessor lookups per hit pixel approximate
   smooth lighting without per-corner work. UNLOADED neighbors count as
   solid so streaming borders carry contact shadow, not a light seam. */
/* AO probe. The four probes ring one face and stay within +/-1 of the hit, so
   they almost always share the already-resolved column; reading it directly
   avoids four out-of-line world_get_block calls per hit pixel. Probes that
   cross into a neighbouring chunk fall back to the accessor.
   `unloaded` says the column holding the face is known not to be resident �
   every probe inside the world then reads UNLOADED, which this function counts
   as solid, so the four lookups can only reproduce a constant. That is the
   LOD1 horizon case, and it was the single largest avoidable per-pixel cost
   the distant level added: about seven world lookups per distant pixel for a
   value that never varied. See PERFORMANCE.md, "Iteration 18". */
static int ao_probe(const Game *game, const WorldColumnView *view,
                    int have_view, int unloaded, int x, int y, int z) {
    LOD_STAT_RAY(sh_probes);
    if (y < 0 || y >= WORLD_HEIGHT) return 0;
    if (!world_in_x(x) || !world_in_z(z)) return 0;
    if (unloaded) return 1;   /* UNLOADED counts as solid */
    if (have_view && (x >> 4) == view->chunk_x && (z >> 4) == view->chunk_z) {
        const size_t idx = (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                           (size_t)(x & 15) +
                           (size_t)(y >> 4) * (size_t)WORLD_SECTION_BLOCKS;
        return view->blocks[idx] != BLOCK_AIR;
    }
    uint8_t value = BLOCK_AIR;
    LOD_STAT_WORLD_LOOKUP();
    const WorldAccess status = world_get_block(game->world, x, y, z, &value);
    if (status == WORLD_ACCESS_OUTSIDE) return 0;
    if (status != WORLD_ACCESS_OK) return 1;   /* UNLOADED counts as solid */
    return value != BLOCK_AIR;
}

#ifdef MINENANO_AO_REUSE_AUDIT
#define AO_AUDIT_MAX_KEYS (1 << 17)
static uint64_t g_ao_keys[AO_AUDIT_MAX_KEYS];
static size_t g_ao_n = 0;
static int cmp_u64_audit(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}
void minenano_ao_audit_reset(void) { g_ao_n = 0; }
void minenano_ao_audit_report(void) {
    static uint64_t tmp[AO_AUDIT_MAX_KEYS];
    size_t n = g_ao_n;
    if (n > AO_AUDIT_MAX_KEYS) n = AO_AUDIT_MAX_KEYS;
    memcpy(tmp, g_ao_keys, n * sizeof(uint64_t));
    qsort(tmp, n, sizeof(uint64_t), cmp_u64_audit);
    size_t uniq = 0;
    for (size_t i = 0; i < n; ++i) {
        if (i == 0 || tmp[i] != tmp[i-1]) ++uniq;
    }
    fprintf(stderr, "AO_AUDIT total=%zu unique=%zu reuse=%.3f\n",
            n, uniq, n ? 1.0 - (double)uniq / (double)n : 0.0);
}
#endif

static float face_ao_uncached(const Game *game, const WorldColumnView *hit_view,
                     int resident, int axis, int step, int bx, int by,
                     int bz) {
    int px = bx, py = by, pz = bz;
    if (axis == 0) px -= step;
    else if (axis == 1) py -= step;
    else pz -= step;
    /* The face-adjacent cell is within +/-1 of the hit, so it shares the
       column `shade_hit` already resolved except when it crosses a chunk
       border. Reuse that view there instead of resolving the same column a
       second time. The guard is exact, not approximate: a resident view IS the
       column `world_resolve_column` would hand back for those coordinates, and
       the same `(px >> 4, pz >> 4)` test is what `ao_probe` and
       `face_light_level` already use to read a view directly. Only the border
       case resolves, and it resolves exactly as before. */
    WorldColumnView fresh;
    const WorldColumnView *view;
    int have_view, unloaded;
    if (column_reuse_enabled && resident && hit_view != NULL &&
        (px >> 4) == hit_view->chunk_x && (pz >> 4) == hit_view->chunk_z) {
        LOD_STAT_RAY(colreuse_ao);
        view = hit_view;
        have_view = 1;
        unloaded = 0;
    } else {
        LOD_STAT_WORLD_LOOKUP();
        const WorldAccess access =
            world_resolve_column(game->world, px >> 4, pz >> 4, &fresh);
        have_view = access == WORLD_ACCESS_OK;
        unloaded = access == WORLD_ACCESS_UNLOADED;
        view = &fresh;
    }
    int n;
    if (axis == 0)
        n = ao_probe(game, view, have_view, unloaded, px, py + 1, pz) +
            ao_probe(game, view, have_view, unloaded, px, py - 1, pz) +
            ao_probe(game, view, have_view, unloaded, px, py, pz + 1) +
            ao_probe(game, view, have_view, unloaded, px, py, pz - 1);
    else if (axis == 1)
        n = ao_probe(game, view, have_view, unloaded, px + 1, py, pz) +
            ao_probe(game, view, have_view, unloaded, px - 1, py, pz) +
            ao_probe(game, view, have_view, unloaded, px, py, pz + 1) +
            ao_probe(game, view, have_view, unloaded, px, py, pz - 1);
    else
        n = ao_probe(game, view, have_view, unloaded, px + 1, py, pz) +
            ao_probe(game, view, have_view, unloaded, px - 1, py, pz) +
            ao_probe(game, view, have_view, unloaded, px, py + 1, pz) +
            ao_probe(game, view, have_view, unloaded, px, py - 1, pz);
    float ao = 1.0f - 0.07f * (float)n;
    if (axis == 1 && step > 0) ao *= 0.88f; /* Y- faces sit in extra shade */
    if (ao < 0.55f) ao = 0.55f;
#ifdef MINENANO_AO_REUSE_AUDIT
    {
        uint64_t key = (uint64_t)(bx & 0x7ff) |
                       ((uint64_t)(by & 0x7ff) << 11) |
                       ((uint64_t)(bz & 0x7ff) << 22) |
                       ((uint64_t)(axis & 3) << 33) |
                       ((uint64_t)((step + 2) & 7) << 35);
        if (g_ao_n < AO_AUDIT_MAX_KEYS)
            g_ao_keys[g_ao_n++] = key;
    }
#endif
    return ao;
}

static float face_ao(const Game *game, const WorldColumnView *hit_view,
                     int resident, int axis, int step, int bx, int by,
                     int bz) {
#ifdef MINENANO_AO_CACHE_DISABLED
    return face_ao_uncached(game, hit_view, resident, axis, step, bx, by, bz);
#endif
    uint64_t key = (uint64_t)(bx & 0x7ff) |
                   ((uint64_t)(by & 0x7ff) << 11) |
                   ((uint64_t)(bz & 0x7ff) << 22) |
                   ((uint64_t)(axis & 3) << 33) |
                   ((uint64_t)((step + 2) & 7) << 35);
    uint32_t idx = (uint32_t)(key ^ (key >> 32) ^ (key >> 16)) & AO_CACHE_MASK;
    for (int i = 0; i < 64; ++i) {
        if (!ao_cache_valid[idx]) break;
        if (ao_cache_keys[idx] == key) return ao_cache_vals[idx];
        idx = (idx + 1) & AO_CACHE_MASK;
    }
    if (!ao_cache_valid[idx]) {
        float v = face_ao_uncached(game, hit_view, resident, axis, step, bx, by,
                                    bz);
        ao_cache_keys[idx] = key;
        ao_cache_vals[idx] = v;
        ao_cache_valid[idx] = 1;
        return v;
    }
    return face_ao_uncached(game, hit_view, resident, axis, step, bx, by, bz);
}

/* Streaming sentinel: a ray that reaches an unloaded column returns this
   pseudo-block so the pixel shades as fog/haze instead of sampling the
   atlas at a bogus tile. */
#define BLOCK_UNLOADED 255u

/* The pre-LOD behaviour, kept as a function so the A/B switch and the
   "no LOD cache yet" case both land on it: the ray stops in haze at the point
   where it left the resident window. Returning "no hit" here would turn the
   horizon into sky and make every comparison meaningless. */
static int handoff_haze(float travelled, int entered_axis, int entered_step,
                        int block_x, int block_y, int block_z, uint8_t *block,
                        int *face_axis, int *face_step, float *distance,
                        int *hit_bx, int *hit_by, int *hit_bz) {
    *block = BLOCK_UNLOADED;
    *face_axis = entered_axis;
    *face_step = entered_step;
    *distance = travelled;
    *hit_bx = block_x;
    *hit_by = block_y;
    *hit_bz = block_z;
    return 1;
}

/* Where a cast() stopped. A detailed hit reports the live state of the walk:
   the cell it was standing in, the crossing t values it held, the distance and
   face it entered that cell by, the iterations it had spent, the cell's index
   into the resolved column, and the column itself. The water re-cast continues
   from exactly this state, so the continuation visits the cells the original
   ray would have visited next, with the same arithmetic and the same rounding:
   the equality is structural rather than something that has to survive a
   different float contraction on the device. Rebuilding the state from the
   cell and the entry distance would be mathematically equivalent but would
   also lose the budget bookkeeping `steps_used` carries.
   A hit the distant level produced reports LOD1 cell coordinates instead and
   carries no detailed state at all, which is what `distant` says; the re-cast
   then walks from the camera origin exactly as it did before the continuation
   existed. */
typedef struct {
    int x, y, z;          /* cell the walk stopped in */
    float tx, ty, tz;     /* next crossing per axis, as the walk held it */
    float travelled;      /* distance at which the ray entered the cell */
    int axis, step;       /* face the ray entered that cell through */
    int steps_used;       /* walk iterations spent reaching that cell */
    size_t index;         /* cell index into the resolved column */
    WorldColumnView view; /* the column the cell was read from */
    int distant;          /* 1: not a detailed-walk landing */
} CastLanding;

/* Distant traversal in LOD1 space, entered where the detailed window ends.
 *
 * A LOD1 cell covers 2x2x2 blocks and is generated from the seed, so this can
 * show terrain far outside the resident window without a single extra
 * detailed column. The DDA runs in LOD units � the origin is halved, the
 * direction is unchanged, so a t of 1 is 2 blocks � and starts from the exact
 * cell the ray already occupies rather than re-walking from the origin.
 *
 * An ungenerated cell returns haze, never air: a hole in the horizon cache
 * must not read as sky. */
static int cast_lod1_impl(const Game *game, float rx, float ry, float rz,
                          int pass_water, float base_t, int base_axis,
                          int base_step, int block_x, int block_y, int block_z,
                          uint8_t *block, int *face_axis, int *face_step,
                          float *distance, int *hit_bx, int *hit_by,
                          int *hit_bz) {
    const Lod *lod = game->lod;
    if (!lod) return 0;
    LOD_STAT_RAY(lod1_rays);
    /* Direct chunk view: instead of a probe call per step, hold the current
       LOD1 chunk's cell array and index it inline. A ray crosses a chunk
       boundary every ~16 cells, so the resolution cost amortises over the
       walk and the per-step work drops to a bounds check and a load. The
       pointers are valid until the next stream/window call, which cannot
       happen mid-frame. view_chunk == -1 forces the first resolve. */
    const uint8_t *view_cells = NULL;
    const uint8_t *view_sections = NULL;
    int view_chunk_x = -1, view_chunk_z = -1;
    const int use_probe_cache = lod1_probe_cache_enabled;
    /* Loop invariants, lifted by hand because the walk calls out of itself
       (lod1_probe, lod1_chunk_view, minenano_floorf) and a C compiler must
       assume any of those may write a file-scope variable: without these
       locals the hot loop reloads ray_fog_distance twice per cell and runs
       `1.0f / ray_fog_distance` afresh on every step, a float division per
       distant cell. Every expression below is the same operand arithmetic
       the loop used to recompute, so the values - and therefore the frame -
       are unchanged; only the repetition is gone. */
    const int post_fog_cap = lod1_post_fog_cap_enabled;
    const int section_skip = lod1_section_skip_enabled;
    const float inv_fog = ray_inv_fog;
    const float fog_cap_blocks = MAX_FOG * ray_fog_distance;
    const float lod1_cell_f = (float)LOD1_CELL;
    const float ox = game->x * 0.5f, oy = game->y * 0.5f, oz = game->z * 0.5f;
    int cx = block_x >> 1, cy = block_y >> 1, cz = block_z >> 1;
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx =
        rx < 0.0f ? (ox - (float)cx) * ddx : ((float)cx + 1.0f - ox) * ddx;
    float ty =
        ry < 0.0f ? (oy - (float)cy) * ddy : ((float)cy + 1.0f - oy) * ddy;
    float tz =
        rz < 0.0f ? (oz - (float)cz) * ddz : ((float)cz + 1.0f - oz) * ddz;
    int entered_axis = base_axis, entered_step = base_step;
    /* Distance from the camera to the cell the detailed walk handed over, in
       LOD1 cell units: the walk already measured it in blocks, so a ray that
       hits on the very first LOD1 cell reports the handoff distance instead
       of zero (which would place the surface behind where LOD0 stopped). */
    float travelled = base_t;
    const int max_cell_x = WORLD_COORD_LIMIT / LOD1_CELL;
    const int max_cell_y = WORLD_HEIGHT / LOD1_CELL;
    const int max_cell_z = WORLD_COORD_LIMIT / LOD1_CELL;
    for (int step = 0; step < LOD1_MAX_STEPS; ++step) {
        /* Post-fog cap (default ON, adopted): stop a level or descending
           ray the moment its distance reaches the fog clamp. Checked before
           the probe, so a capped step never probes. The predicate is the same
           expression shade_hit evaluates, not `distance >= fog`: that is what
           makes "the stopped pixel equals the colour the walk would have
           reached" arithmetic instead of an approximation. */
        if (post_fog_cap && ry <= 0.0f) {
            const float d_blocks = travelled * lod1_cell_f;
            if (d_blocks * inv_fog >= MAX_FOG) {
                LOD_STAT_RAY(lod1_cap_stops);
                return handoff_haze(d_blocks, entered_axis, entered_step,
                                    cx * LOD1_CELL, cy * LOD1_CELL,
                                    cz * LOD1_CELL, block, face_axis,
                                    face_step, distance, hit_bx, hit_by,
                                    hit_bz);
            }
        }
        /* LOD2 replacement (FASE 3, default OFF): hand a level/descending
           ray to the LOD2 continuation once past the configured start
           distance, instead of walking the rest of LOD1. Checked after the
           fog cap (past the fog both paint haze; replacing there would add
           walk for nothing) and before the probe (a replaced step never
           probes LOD1). Climbing rays exempt. The LOD1 algorithm is
           otherwise untouched; with the flag off this branch costs one
           integer check. */
        if (lod2_replacement_enabled && ry <= 0.0f && lod2_enabled &&
            game->lod2) {
            const float d_repl = travelled * lod1_cell_f;
            if (d_repl >= lod2_replacement_start) {
                return cast_lod2_early(game, rx, ry, rz, pass_water,
                                       d_repl, block, face_axis, face_step,
                                       distance, hit_bx, hit_by, hit_bz);
            }
        }
        LOD_STAT(1, 1);
#ifdef MINENANO_TESTING
        if (water_recast_active) LOD_STAT_RAY(water_recast_lod1_cells);
#endif
        /* Past this distance the shading has already clamped to MAX_FOG. The
           step is still counted: with the cap OFF these counters are the pool
           the cap could remove (lod1_fog_steps_down is 0 with the cap ON by
           construction � those steps are stopped above), and lod1_fog_steps_up
           is the climbing pool the cap must never touch. */
        if (travelled * lod1_cell_f >= fog_cap_blocks) {
            LOD_STAT_RAY(lod1_fog_steps);
            if (ry > 0.0f) LOD_STAT_RAY(lod1_fog_steps_up);
            else LOD_STAT_RAY(lod1_fog_steps_down);
        }
        /* Occupancy skip, one level up from the detailed walk's: a section
           whose every cell is air cannot stop this ray, so treat the cell as
           air and advance to the plane where the ray leaves the section. The
           flag is only ever set when the whole section is air, and the probe
           returns the cell value from the same chunk lookup, so a skipping
           step is byte-identical to the plain one � proven by the A/B in
           tests/lod_benchmark.c. Most of the distant walk is the open sky
           above the terrain, which is where its length actually was. */
        int section_empty = 0;
        LOD_STAT_RAY(lod_lookups);
        uint8_t cell;
        const int chunk_x = world_floor_div(cx, LOD1_CHUNK_CELLS_X);
        const int chunk_z = world_floor_div(cz, LOD1_CHUNK_CELLS_Z);
#ifdef MINENANO_TESTING
        debug_lod1_note_chunk(chunk_x, chunk_z);
#endif
        if (use_probe_cache && chunk_x == view_chunk_x &&
            chunk_z == view_chunk_z && view_cells != NULL) {
            /* Fast path: same chunk as the last step - index the array
               directly, no call. */
            const int lx = cx & (LOD1_CHUNK_CELLS_X - 1);
            const int lz = cz & (LOD1_CHUNK_CELLS_Z - 1);
            cell = view_cells[(size_t)cy * (LOD1_CHUNK_CELLS_X *
                                            LOD1_CHUNK_CELLS_Z) +
                              (size_t)lz * LOD1_CHUNK_CELLS_X +
                              (size_t)lx];
            const int section = cy / LOD1_SECTION_CELLS;
            section_empty =
                section < LOD1_SECTIONS_Y ? view_sections[section] != 0 : 0;
        } else if (use_probe_cache) {
            /* Chunk boundary crossed (or first step): resolve once. */
            view_cells = lod1_chunk_view(lod, chunk_x, chunk_z,
                                         &view_sections);
            view_chunk_x = chunk_x;
            view_chunk_z = chunk_z;
            if (view_cells == NULL) {
                cell = LOD1_UNKNOWN;
            } else {
                const int lx = cx & (LOD1_CHUNK_CELLS_X - 1);
                const int lz = cz & (LOD1_CHUNK_CELLS_Z - 1);
                cell = view_cells[(size_t)cy * (LOD1_CHUNK_CELLS_X *
                                                LOD1_CHUNK_CELLS_Z) +
                                  (size_t)lz * LOD1_CHUNK_CELLS_X +
                                  (size_t)lx];
                const int section = cy / LOD1_SECTION_CELLS;
                section_empty =
                    section < LOD1_SECTIONS_Y ? view_sections[section] != 0
                                              : 0;
            }
        } else {
            cell = lod1_probe(lod, cx, cy, cz, &section_empty);
        }
        if (cell == LOD1_UNKNOWN) LOD_STAT_RAY(lod_cache_misses);
        else LOD_STAT_RAY(lod_cache_hits);
        const int skipping = section_skip && section_empty;
        if (cell == LOD1_UNKNOWN) {
            LOD_STAT_RAY(lod1_unknown);
            *block = BLOCK_UNLOADED;   /* haze, never air */
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled * lod1_cell_f;
            *hit_bx = cx * LOD1_CELL;
            *hit_by = cy * LOD1_CELL;
            *hit_bz = cz * LOD1_CELL;
            return 1;
        }
        int solid_cell =
            cell != BLOCK_AIR && !(pass_water && block_is_water(cell));
        /* LOD1 normally stops on the first non-air block ID, while LOD0 also
           tests cutout texel alpha and keeps marching through transparent
           texels. Match that contract here: otherwise an alpha-zero texel
           (whose stored RGB is black) is shaded as an opaque black surface
           at the streaming boundary. Use the actual coarse-cell entry point
           and face so the atlas sample agrees with shade_hit(). */
        if (solid_cell && atlas_loaded && atlas_is_rgba &&
            block_is_cutout(cell)) {
            int tex_x = 0, tex_y = 0;
            face_uv(game, rx, ry, rz, entered_axis,
                    travelled * lod1_cell_f, &tex_x, &tex_y);
            if (atlas_alpha(tile_for_block(cell, entered_axis, entered_step),
                            tex_x, tex_y) < 128)
                solid_cell = 0;
        }
        if (solid_cell) {
            *block = cell;
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled * lod1_cell_f;
            *hit_bx = cx * LOD1_CELL;
            *hit_by = cy * LOD1_CELL;
            *hit_bz = cz * LOD1_CELL;
#ifdef MINENANO_TESTING
            if (lod_stats_enabled &&
                *distance > (float)lod_stats.lod1_hit_max_blocks)
                lod_stats.lod1_hit_max_blocks = (int32_t)*distance;
#endif
            return 1;
        }
        int jumped = 0;
        if (skipping) {
            /* Jump to the plane where the ray leaves the current 16^3-cell
               section: the smallest t at which it crosses one of the box
               faces, in cell units, measured from the same origin the tx/ty/tz
               walk uses. Same tie-break order as the one-cell path below, and
               the same guard against a graze that would compute the exit we
               already sit on � jumping only on strict progress means the
               fallback one-cell step always advances, so the walk can never
               stall or cycle. */
            const int sec_x = cx & ~(LOD1_SECTION_CELLS - 1);
            const int sec_y = cy & ~(LOD1_SECTION_CELLS - 1);
            const int sec_z = cz & ~(LOD1_SECTION_CELLS - 1);
            float bx = 1.0e30f, by = 1.0e30f, bz = 1.0e30f;
            if (rx > 0.0f)
                bx = ((float)(sec_x + LOD1_SECTION_CELLS) - ox) / rx;
            else if (rx < 0.0f)
                bx = ((float)sec_x - ox) / rx;
            if (ry > 0.0f)
                by = ((float)(sec_y + LOD1_SECTION_CELLS) - oy) / ry;
            else if (ry < 0.0f)
                by = ((float)sec_y - oy) / ry;
            if (rz > 0.0f)
                bz = ((float)(sec_z + LOD1_SECTION_CELLS) - oz) / rz;
            else if (rz < 0.0f)
                bz = ((float)sec_z - oz) / rz;
            int axis;
            if (bx < by && bx < bz) axis = 0;
            else if (by < bz) axis = 1;
            else axis = 2;
            const float exit_t = axis == 0 ? bx : (axis == 1 ? by : bz);
            if (exit_t > travelled) {
                LOD_STAT_RAY(section_skips_lod1);
                /* Where the stepped walk would be when it leaves the section:
                   the crossed axis one cell past its face, the other two from
                   the exit position, because a ray drifts sideways while it
                   climbs across the section. That position is evaluated in
                   double - ox and ry * exit_t are both floats, so their double
                   sum is exact and the floor names the cell the stepped walk
                   would have entered. In single precision the sum rounded
                   once, and a crossing within an ulp of a plane put the ray in
                   the neighbouring cell. */
                travelled = exit_t;
                /* The crossed axis lands exactly one cell past its face; the
                   other two come from the exit position, because a ray climbs
                   up to 16 cells inside the section and drifts sideways while
                   it does.

                   Known residual (diagnosed 2026-09-27, not fixed - see
                   docs/LOD1_PERFORMANCE.md 10.6): the stepped walk reaches
                   this plane as `tx += ddx` accumulation, this jump reaches it
                   by division, and the two disagree in the last bits. On the
                   `far` view that moves the entry point inside the block it
                   finally hits enough to sample a neighbouring texel: one
                   pixel, 3/255, same cell and same distance. Replaying the
                   accumulation here was tried and MEASURED WORSE (12,235 px,
                   because the landing cells and the replayed planes no longer
                   describe the same crossing), so it was not adopted: an
                   unverified rewrite is not worth a known 1 px. */
                if (axis == 0) {
                    cx = rx > 0.0f ? sec_x + LOD1_SECTION_CELLS : sec_x - 1;
                    cy = minenano_floorf(oy + ry * travelled);
                    cz = minenano_floorf(oz + rz * travelled);
                } else if (axis == 1) {
                    cy = ry > 0.0f ? sec_y + LOD1_SECTION_CELLS : sec_y - 1;
                    cx = minenano_floorf(ox + rx * travelled);
                    cz = minenano_floorf(oz + rz * travelled);
                } else {
                    cz = rz > 0.0f ? sec_z + LOD1_SECTION_CELLS : sec_z - 1;
                    cx = minenano_floorf(ox + rx * travelled);
                    cy = minenano_floorf(oy + ry * travelled);
                }
                entered_axis = axis;
                entered_step = axis == 0 ? sx : (axis == 1 ? sy : sz);
                /* The incremental tx/ty/tz updates assume a one-cell move, so
                   the jump rebuilds them for the new cell. */
                tx = rx < 0.0f ? (ox - (float)cx) * ddx
                               : ((float)cx + 1.0f - ox) * ddx;
                ty = ry < 0.0f ? (oy - (float)cy) * ddy
                               : ((float)cy + 1.0f - oy) * ddy;
                tz = rz < 0.0f ? (oz - (float)cz) * ddz
                               : ((float)cz + 1.0f - oz) * ddz;
                LOD_STAT_RAY(section_skips);
                jumped = 1;
            }
        }
        if (!jumped) {
            if (tx < ty && tx < tz) {
                travelled = tx; cx += sx; tx += ddx;
                entered_axis = 0; entered_step = sx;
            } else if (ty < tz) {
                travelled = ty; cy += sy; ty += ddy;
                entered_axis = 1; entered_step = sy;
            } else {
                travelled = tz; cz += sz; tz += ddz;
                entered_axis = 2; entered_step = sz;
            }
        }
        if (cx < -max_cell_x || cx >= max_cell_x || cy < 0 ||
            cy >= max_cell_y || cz < -max_cell_z || cz >= max_cell_z) {
            /* Left the finite world: no hit, but still report where, so a
               caller can tell "the world ended" from "there was no data". */
            LOD_STAT_RAY(miss_lod1);
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled * lod1_cell_f;
            *hit_bx = cx * LOD1_CELL;
            *hit_by = cy * LOD1_CELL;
            *hit_bz = cz * LOD1_CELL;
            *block = BLOCK_AIR;
            return 0;
        }
    }
    /* Step budget exhausted: haze, never sky. Sky would open a hole wherever
       the budget runs out, which is exactly what the horizon must not do. */
    LOD_STAT_RAY(lod1_budget);
    return handoff_haze(travelled * lod1_cell_f, entered_axis,
                        entered_step, cx * LOD1_CELL, cy * LOD1_CELL,
                        cz * LOD1_CELL, block, face_axis, face_step, distance,
                        hit_bx, hit_by, hit_bz);
}

/* LOD3/LOD4 pure continuation: same DDA shape as the LOD2 walks, one or two
   levels up, sampling pure derivation instead of a cache. A streaming gap
   never arrives here (the caller reports haze for those — they fill soon);
   only open range past the LOD2 window does, which no cache will ever hold.
   Returns 1 on a hit, 0 on a finite-world miss (block=AIR, like the LOD2
   walks), and -1 when the budget runs out (the caller chains the next level
   from the recorded end instead of accepting haze yet). travelled and the
   DDA state are in cell units of the walked level; the hit test, the fog-cap
   predicate and the water rule mirror the LOD2 walks exactly. */
typedef uint8_t (*LodPureDeriveFn)(uint32_t seed, uint32_t version, int bx,
                                   int by, int bz);

static int cast_lod_pure(const Game *game, float rx, float ry, float rz,
                         int pass_water, float giveup_blocks,
                         float start_bx, float start_by, float start_bz,
                         float start_travelled_cells, int rewind,
                         int cell_size, LodPureDeriveFn derive, int max_steps,
                         uint64_t *stat_cells, uint64_t *stat_hits,
                         float *out_end_blocks,
                         uint8_t *block, int *face_axis, int *face_step,
                         float *distance, int *hit_bx, int *hit_by,
                         int *hit_bz) {
    const float inv_fog = ray_inv_fog;
    const float cell_f = (float)cell_size;
    const float ox = game->x / cell_f, oy = game->y / cell_f,
                oz = game->z / cell_f;
    int cx = minenano_floorf(start_bx / cell_f);
    int cy = minenano_floorf(start_by / cell_f);
    int cz = minenano_floorf(start_bz / cell_f);
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx =
        rx < 0.0f ? (ox - (float)cx) * ddx : ((float)cx + 1.0f - ox) * ddx;
    float ty =
        ry < 0.0f ? (oy - (float)cy) * ddy : ((float)cy + 1.0f - oy) * ddy;
    float tz =
        rz < 0.0f ? (oz - (float)cz) * ddz : ((float)cz + 1.0f - oz) * ddz;
    int entered_axis = 0, entered_step = 1;
    float travelled = start_travelled_cells;
    if (rewind) {
        /* Back up to the start cell's entry plane so the first probe runs
           the exact giveup test (same argMIN construction as the LOD2 early
           continuation, one level up). */
        const float gbx = (float)(cx * cell_size),
                    gby = (float)(cy * cell_size),
                    gbz = (float)(cz * cell_size);
        const float adx = rx < 0.0f ? -rx : rx;
        const float ady = ry < 0.0f ? -ry : ry;
        const float adz = rz < 0.0f ? -rz : rz;
        const float tbx = rx > 0.0f ? (start_bx - gbx) / rx
                                    : (rx < 0.0f ? (gbx + cell_f - start_bx) /
                                                       adx
                                                 : 1.0e30f);
        const float tby = ry > 0.0f ? (start_by - gby) / ry
                                    : (ry < 0.0f ? (gby + cell_f - start_by) /
                                                       ady
                                                 : 1.0e30f);
        const float tbz = rz > 0.0f ? (start_bz - gbz) / rz
                                    : (rz < 0.0f ? (gbz + cell_f - start_bz) /
                                                       adz
                                                 : 1.0e30f);
        if (tbx < tby && tbx < tbz) {
            entered_axis = 0;
            entered_step = sx;
        } else if (tby < tbz) {
            entered_axis = 1;
            entered_step = sy;
        } else {
            entered_axis = 2;
            entered_step = sz;
        }
        const float tback =
            entered_axis == 0 ? tbx : (entered_axis == 1 ? tby : tbz);
        travelled = start_travelled_cells - tback / cell_f;
    }
    const int max_cell_x = WORLD_COORD_LIMIT / cell_size;
    const int max_cell_y = WORLD_HEIGHT / cell_size;
    const int max_cell_z = WORLD_COORD_LIMIT / cell_size;
    const uint32_t seed = game->seed;
    for (int step = 0; step < max_steps; ++step) {
        if (ry <= 0.0f) {
            const float d_blocks = travelled * cell_f;
            if (d_blocks * inv_fog >= MAX_FOG) {
                return handoff_haze(d_blocks, entered_axis, entered_step,
                                    cx * cell_size, cy * cell_size,
                                    cz * cell_size, block, face_axis,
                                    face_step, distance, hit_bx, hit_by,
                                    hit_bz);
            }
        }
        if (cx < -max_cell_x || cx >= max_cell_x || cy < 0 ||
            cy >= max_cell_y || cz < -max_cell_z || cz >= max_cell_z) {
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled * cell_f;
            *hit_bx = cx * cell_size;
            *hit_by = cy * cell_size;
            *hit_bz = cz * cell_size;
            *block = BLOCK_AIR;
            return 0;
        }
        ++(*stat_cells);
        const uint8_t cell = derive(seed, MINENANO_WORLDGEN_VERSION,
                                    cx * cell_size, cy * cell_size,
                                    cz * cell_size);
        if (cell != BLOCK_AIR && !(pass_water && block_is_water(cell))) {
            const float d_blocks = travelled * cell_f;
            if (d_blocks + 0.001f >= giveup_blocks) {
                ++(*stat_hits);
                *block = cell;
                *face_axis = entered_axis;
                *face_step = entered_step;
                *distance = d_blocks;
                *hit_bx = cx * cell_size;
                *hit_by = cy * cell_size;
                *hit_bz = cz * cell_size;
                return 1;
            }
        }
        /* Fresh per-cell evaluation (no tx += ddx accumulation): tx is a
           pure function of (cell, origin, direction), so continuation and
           restart agree bit-for-bit by construction. */
        if (tx < ty && tx < tz) {
            travelled = tx;
            cx += sx;
            entered_axis = 0;
            entered_step = sx;
        } else if (ty < tz) {
            travelled = ty;
            cy += sy;
            entered_axis = 1;
            entered_step = sy;
        } else {
            travelled = tz;
            cz += sz;
            entered_axis = 2;
            entered_step = sz;
        }
        tx = rx < 0.0f ? (ox - (float)cx) * ddx
                       : ((float)cx + 1.0f - ox) * ddx;
        ty = ry < 0.0f ? (oy - (float)cy) * ddy
                       : ((float)cy + 1.0f - oy) * ddy;
        tz = rz < 0.0f ? (oz - (float)cz) * ddz
                       : ((float)cz + 1.0f - oz) * ddz;
    }
    if (out_end_blocks) *out_end_blocks = travelled * cell_f;
    return -1;
}

/* Chains LOD3 then LOD4 from an LOD2 window exit. The LOD3 walk rewinds to
   the giveup cell's entry (exact); the LOD4 walk continues from wherever
   LOD3 ran out of budget (no rewind — it starts hundreds of blocks out,
   where the giveup test is vacuous). A finite-world miss propagates as a
   miss; only a double budget exhaust accepts the haze. */
static int cast_lod34_pure(const Game *game, float rx, float ry, float rz,
                           int pass_water, float giveup_blocks,
                           uint8_t *block, int *face_axis, int *face_step,
                           float *distance, int *hit_bx, int *hit_by,
                           int *hit_bz) {
    ++lod34_stat_rays3;
    const float px = game->x + rx * giveup_blocks;
    const float py = game->y + ry * giveup_blocks;
    const float pz = game->z + rz * giveup_blocks;
    float end_blocks = giveup_blocks;
    const int r3 = cast_lod_pure(
        game, rx, ry, rz, pass_water, giveup_blocks, px, py, pz,
        giveup_blocks / (float)LOD3_CELL, 1, LOD3_CELL, lod3_derive_cell,
        LOD3_MAX_STEPS, &lod34_stat_cells3, &lod34_stat_hits3, &end_blocks,
        block, face_axis, face_step, distance, hit_bx, hit_by, hit_bz);
    if (r3 != -1) return r3;
    ++lod34_stat_rays4;
    const int r4 = cast_lod_pure(
        game, rx, ry, rz, pass_water, giveup_blocks,
        game->x + rx * end_blocks, game->y + ry * end_blocks,
        game->z + rz * end_blocks, end_blocks / (float)LOD4_CELL, 0,
        LOD4_CELL, lod4_derive_cell, LOD4_MAX_STEPS, &lod34_stat_cells4,
        &lod34_stat_hits4, NULL, block, face_axis, face_step, distance,
        hit_bx, hit_by, hit_bz);
    if (r4 != -1) return r4;
    /* Double budget exhaust: the haze, at the recorded end point. */
    const float ex = game->x + rx * end_blocks;
    const float ey = game->y + ry * end_blocks;
    const float ez = game->z + rz * end_blocks;
    return handoff_haze(end_blocks, 0, 1,
                        minenano_floorf(ex / (float)LOD4_CELL) * LOD4_CELL,
                        minenano_floorf(ey / (float)LOD4_CELL) * LOD4_CELL,
                        minenano_floorf(ez / (float)LOD4_CELL) * LOD4_CELL,
                        block, face_axis, face_step, distance, hit_bx, hit_by,
                        hit_bz);
}

/* LOD2 coarse walk (shipping): same DDA shape as cast_lod1_impl, one level
   up � 4-block cells, 2 stacked 16^3-cell occupancy sections, same fog-cap
   predicate (level/descending only; climbing rays sample sky on UNLOADED and
   must never be capped). Reads cached LOD2 bytes only: generation (which may
   derive via lod1_derive_cell, a pure function) never runs here, and no LOD0
   or resident-window lookup happens per cell. Hits nearer than min_blocks
   (where LOD1 already walked and gave up) are walked through, never
   returned, so the fallback cannot invent near-field terrain. */
static int cast_lod2_impl(const Game *game, float rx, float ry, float rz,
                          int pass_water, float min_blocks, uint8_t *block,
                          int *face_axis, int *face_step, float *distance,
                          int *hit_bx, int *hit_by, int *hit_bz) {
    const struct Lod2 *lod2 = game->lod2;
    if (!lod2) return 0;
    ++lod2_stat_rays;
    const float inv_fog = ray_inv_fog;
    const float fog_cap_blocks = MAX_FOG * ray_fog_distance;
    const float lod2_cell_f = (float)LOD2_CELL;
    const float ox = game->x * 0.25f, oy = game->y * 0.25f,
                oz = game->z * 0.25f;
    int cx = ((int)game->x) >> 2, cy = ((int)game->y) >> 2,
        cz = ((int)game->z) >> 2;
    /* Camera block from floor (negative-safe): the shift above truncates
       toward zero, so recompute with the shared floor helper. */
    cx = minenano_floorf(game->x * 0.25f);
    cy = minenano_floorf(game->y * 0.25f);
    cz = minenano_floorf(game->z * 0.25f);
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx =
        rx < 0.0f ? (ox - (float)cx) * ddx : ((float)cx + 1.0f - ox) * ddx;
    float ty =
        ry < 0.0f ? (oy - (float)cy) * ddy : ((float)cy + 1.0f - oy) * ddy;
    float tz =
        rz < 0.0f ? (oz - (float)cz) * ddz : ((float)cz + 1.0f - oz) * ddz;
    int entered_axis = 0, entered_step = 1;
    float travelled = 0.0f;
    const int max_cell_x = WORLD_COORD_LIMIT / LOD2_CELL;
    const int max_cell_y = WORLD_HEIGHT / LOD2_CELL;
    const int max_cell_z = WORLD_COORD_LIMIT / LOD2_CELL;
    for (int step = 0; step < LOD2_MAX_STEPS; ++step) {
        if (ry <= 0.0f) {
            const float d_blocks = travelled * lod2_cell_f;
            if (d_blocks * inv_fog >= MAX_FOG) {
                return handoff_haze(d_blocks, entered_axis, entered_step,
                                    cx * LOD2_CELL, cy * LOD2_CELL,
                                    cz * LOD2_CELL, block, face_axis,
                                    face_step, distance, hit_bx, hit_by,
                                    hit_bz);
            }
        }
        ++lod2_stat_cells;
        (void)fog_cap_blocks;
        int section_empty = 0;
        const uint8_t cell = lod2_probe(lod2, cx, cy, cz, &section_empty);
        if (cell == LOD2_UNKNOWN) {
            ++lod2_stat_unknowns;
            /* Nearer than the LOD1 giveup, a finer level already answered:
               the centre chunks the prune suppresses read UNKNOWN here, and
               stopping would invent a haze wall inside resolved range. Walk
               through exactly like a near hit below. */
            if (travelled * lod2_cell_f + 0.001f < min_blocks) {
                /* fall through to the step below */
            } else {
                /* Past the cache window the ray may continue in pure
                   LOD3/LOD4 derivation space (harness-only, default off — a
                   streaming gap inside the window still reports haze, it
                   fills soon). min_blocks is the LOD1 giveup: the
                   continuation never returns nearer than that. */
                if (lod34_enabled && !lod2_cell_in_window(lod2, cx, cz)) {
                    return cast_lod34_pure(game, rx, ry, rz, pass_water,
                                           min_blocks, block, face_axis,
                                           face_step, distance, hit_bx, hit_by,
                                           hit_bz);
                }
                *block = BLOCK_UNLOADED;
                *face_axis = entered_axis;
                *face_step = entered_step;
                *distance = travelled * lod2_cell_f;
                *hit_bx = cx * LOD2_CELL;
                *hit_by = cy * LOD2_CELL;
                *hit_bz = cz * LOD2_CELL;
                return 1;
            }
        } else if (cell != BLOCK_AIR &&
                   !(pass_water && block_is_water(cell))) {
            const float d_blocks = travelled * lod2_cell_f;
            if (d_blocks + 0.001f < min_blocks) {
                /* Inside the range LOD1 already resolved: walk through. */
            } else {
                ++lod2_stat_hits;
                *block = cell;
                *face_axis = entered_axis;
                *face_step = entered_step;
                *distance = d_blocks;
                *hit_bx = cx * LOD2_CELL;
                *hit_by = cy * LOD2_CELL;
                *hit_bz = cz * LOD2_CELL;
                return 1;
            }
        }
        int jumped = 0;
        if (section_empty) {
            const int sec_x = cx & ~(LOD2_SECTION_CELLS - 1);
            const int sec_y = cy & ~(LOD2_SECTION_CELLS - 1);
            const int sec_z = cz & ~(LOD2_SECTION_CELLS - 1);
            float bx = 1.0e30f, by = 1.0e30f, bz = 1.0e30f;
            if (rx > 0.0f)
                bx = ((float)(sec_x + LOD2_SECTION_CELLS) - ox) / rx;
            else if (rx < 0.0f)
                bx = ((float)sec_x - ox) / rx;
            if (ry > 0.0f)
                by = ((float)(sec_y + LOD2_SECTION_CELLS) - oy) / ry;
            else if (ry < 0.0f)
                by = ((float)sec_y - oy) / ry;
            if (rz > 0.0f)
                bz = ((float)(sec_z + LOD2_SECTION_CELLS) - oz) / rz;
            else if (rz < 0.0f)
                bz = ((float)sec_z - oz) / rz;
            int axis;
            if (bx < by && bx < bz) axis = 0;
            else if (by < bz) axis = 1;
            else axis = 2;
            const float exit_t = axis == 0 ? bx : (axis == 1 ? by : bz);
            if (exit_t > travelled) {
                travelled = exit_t;
                if (axis == 0) {
                    cx = rx > 0.0f ? sec_x + LOD2_SECTION_CELLS : sec_x - 1;
                    cy = minenano_floorf(oy + ry * travelled);
                    cz = minenano_floorf(oz + rz * travelled);
                } else if (axis == 1) {
                    cy = ry > 0.0f ? sec_y + LOD2_SECTION_CELLS : sec_y - 1;
                    cx = minenano_floorf(ox + rx * travelled);
                    cz = minenano_floorf(oz + rz * travelled);
                } else {
                    cz = rz > 0.0f ? sec_z + LOD2_SECTION_CELLS : sec_z - 1;
                    cx = minenano_floorf(ox + rx * travelled);
                    cy = minenano_floorf(oy + ry * travelled);
                }
                entered_axis = axis;
                entered_step = axis == 0 ? sx : (axis == 1 ? sy : sz);
                tx = rx < 0.0f ? (ox - (float)cx) * ddx
                               : ((float)cx + 1.0f - ox) * ddx;
                ty = ry < 0.0f ? (oy - (float)cy) * ddy
                               : ((float)cy + 1.0f - oy) * ddy;
                tz = rz < 0.0f ? (oz - (float)cz) * ddz
                               : ((float)cz + 1.0f - oz) * ddz;
                jumped = 1;
            }
        }
        if (!jumped) {
            /* Fresh per-cell evaluation (no tx += ddx accumulation): tx is
               a pure function of (cell, origin, direction), so the restart
               and the early continuation agree bit-for-bit on every shared
               cell and break ties identically. Costs a few multiplies per
               step against the probe-dominated cell cost; buys exact
               restart/continuation equivalence by construction. */
            if (tx < ty && tx < tz) {
                travelled = tx; cx += sx;
                entered_axis = 0; entered_step = sx;
            } else if (ty < tz) {
                travelled = ty; cy += sy;
                entered_axis = 1; entered_step = sy;
            } else {
                travelled = tz; cz += sz;
                entered_axis = 2; entered_step = sz;
            }
            tx = rx < 0.0f ? (ox - (float)cx) * ddx
                           : ((float)cx + 1.0f - ox) * ddx;
            ty = ry < 0.0f ? (oy - (float)cy) * ddy
                           : ((float)cy + 1.0f - oy) * ddy;
            tz = rz < 0.0f ? (oz - (float)cz) * ddz
                           : ((float)cz + 1.0f - oz) * ddz;
        }
        if (cx < -max_cell_x || cx >= max_cell_x || cy < 0 ||
            cy >= max_cell_y || cz < -max_cell_z || cz >= max_cell_z) {
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled * lod2_cell_f;
            *hit_bx = cx * LOD2_CELL;
            *hit_by = cy * LOD2_CELL;
            *hit_bz = cz * LOD2_CELL;
            *block = BLOCK_AIR;
            return 0;
        }
    }
    return handoff_haze(travelled * lod2_cell_f, entered_axis,
                        entered_step, cx * LOD2_CELL, cy * LOD2_CELL,
                        cz * LOD2_CELL, block, face_axis, face_step, distance,
                        hit_bx, hit_by, hit_bz);
}

/* LOD2 early-handoff continuation (FASE 2 prototype): starts the coarse DDA
   in the LOD2 cell containing the LOD1 giveup point instead of re-walking
   from the camera. The live ray state carried over is exactly what survives
   the giveup return: camera origin, direction, giveup distance (blocks
   convention), pass_water. travelled rewinds to the cell's entry plane
   (giveup minus the most-recently-crossed back distance), so the first
   probe runs the restart's own hit test; tx/ty/tz use fresh per-cell
   evaluation exactly like the restart (same expressions, same cells), so
   both walks agree bit-for-bit past the entry up to last-ulp rounding in
   the entry distance itself (measured by the equivalence gate). Entry face
   is the argmax back plane (mirror tie-break). Budget: LOD2_MAX_STEPS
   minus the camera-to-giveup Manhattan distance in LOD2 cells (exact DDA
   step count between the cells), clamped at zero � conservative vs the
   restart's jump-shortened iteration count (documented, gated). */
static int cast_lod2_early(const Game *game, float rx, float ry, float rz,
                           int pass_water, float giveup_blocks,
                           uint8_t *block, int *face_axis, int *face_step,
                           float *distance, int *hit_bx, int *hit_by,
                           int *hit_bz) {
    const struct Lod2 *lod2 = game->lod2;
    if (!lod2) return 0;
    ++lod2_stat_rays;
    const float inv_fog = ray_inv_fog;
    const float fog_cap_blocks = MAX_FOG * ray_fog_distance;
    const float lod2_cell_f = (float)LOD2_CELL;
    const float ox = game->x * 0.25f, oy = game->y * 0.25f,
                oz = game->z * 0.25f;
    /* Giveup point in blocks, then its LOD2 cell. P is strictly the LOD1
       giveup position: origin + dir * giveup, in the codebase's distance
       convention (same units travelled * cell_f reports). */
    const float px = game->x + rx * giveup_blocks;
    const float py = game->y + ry * giveup_blocks;
    const float pz = game->z + rz * giveup_blocks;
    int cx = minenano_floorf(px * 0.25f);
    int cy = minenano_floorf(py * 0.25f);
    int cz = minenano_floorf(pz * 0.25f);
    const int ccx = minenano_floorf(game->x * 0.25f);
    const int ccy = minenano_floorf(game->y * 0.25f);
    const int ccz = minenano_floorf(game->z * 0.25f);
    int manhattan = abs(cx - ccx) + abs(cy - ccy) + abs(cz - ccz);
    int remaining = LOD2_MAX_STEPS - manhattan;
    if (remaining < 0) remaining = 0;
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx =
        rx < 0.0f ? (ox - (float)cx) * ddx : ((float)cx + 1.0f - ox) * ddx;
    float ty =
        ry < 0.0f ? (oy - (float)cy) * ddy : ((float)cy + 1.0f - oy) * ddy;
    float tz =
        rz < 0.0f ? (oz - (float)cz) * ddz : ((float)cz + 1.0f - oz) * ddz;
    /* Most-recently-crossed plane behind P, in travelled units: the entry
       face of the continuation cell. Back-distances are positive by
       construction (division by |dir|, +inf for a dead axis so it can
       never win); the argMIN mirrors the forward DDA tie-break.
       travelled rewinds to the entry point, so the first probe runs the
       restart's own hit test (d + 0.001 >= giveup) with the entry
       distance � no special starting-cell rule needed. */
    const float gbx = (float)(cx * LOD2_CELL), gby = (float)(cy * LOD2_CELL),
                gbz = (float)(cz * LOD2_CELL);
    const float adx = rx < 0.0f ? -rx : rx;
    const float ady = ry < 0.0f ? -ry : ry;
    const float adz = rz < 0.0f ? -rz : rz;
    float tbx = rx > 0.0f ? (px - gbx) / rx
                          : (rx < 0.0f ? (gbx + lod2_cell_f - px) / adx
                                       : 1.0e30f);
    float tby = ry > 0.0f ? (py - gby) / ry
                          : (ry < 0.0f ? (gby + lod2_cell_f - py) / ady
                                       : 1.0e30f);
    float tbz = rz > 0.0f ? (pz - gbz) / rz
                          : (rz < 0.0f ? (gbz + lod2_cell_f - pz) / adz
                                       : 1.0e30f);
    int entered_axis;
    int entered_step;
    if (tbx < tby && tbx < tbz) {
        entered_axis = 0;
        entered_step = sx;
    } else if (tby < tbz) {
        entered_axis = 1;
        entered_step = sy;
    } else {
        entered_axis = 2;
        entered_step = sz;
    }
    const float tback =
        entered_axis == 0 ? tbx : (entered_axis == 1 ? tby : tbz);
    /* Rewind to the entry plane: the first probe then runs the restart's
       own hit test (entered within 0.001 blocks of the giveup point hits,
       deeper entries were walked through). tback >= 0 by construction. */
    float travelled = giveup_blocks * 0.25f - tback;
    const int max_cell_x = WORLD_COORD_LIMIT / LOD2_CELL;
    const int max_cell_y = WORLD_HEIGHT / LOD2_CELL;
    const int max_cell_z = WORLD_COORD_LIMIT / LOD2_CELL;
    if (remaining == 0) {
        return handoff_haze(travelled * lod2_cell_f, entered_axis,
                            entered_step, cx * LOD2_CELL, cy * LOD2_CELL,
                            cz * LOD2_CELL, block, face_axis, face_step,
                            distance, hit_bx, hit_by, hit_bz);
    }
    for (int step = 0; step < remaining; ++step) {
        if (ry <= 0.0f) {
            const float d_blocks = travelled * lod2_cell_f;
            if (d_blocks * inv_fog >= MAX_FOG) {
                return handoff_haze(d_blocks, entered_axis, entered_step,
                                    cx * LOD2_CELL, cy * LOD2_CELL,
                                    cz * LOD2_CELL, block, face_axis,
                                    face_step, distance, hit_bx, hit_by,
                                    hit_bz);
            }
        }
        ++lod2_stat_cells;
        (void)fog_cap_blocks;
        int section_empty = 0;
        const uint8_t cell = lod2_probe(lod2, cx, cy, cz, &section_empty);
        if (cell == LOD2_UNKNOWN) {
            ++lod2_stat_unknowns;
            /* Nearer than the giveup, a finer level already answered (the
               rewind can back the first probe marginally inside): walk
               through exactly like the restart walk does. */
            if (travelled * lod2_cell_f + 0.001f < giveup_blocks) {
                /* fall through to the step below */
            } else {
                /* Past the cache window the ray may continue in pure
                   LOD3/LOD4 derivation space (harness-only, default off —
                   see the restart walk); a streaming gap reports haze. */
                if (lod34_enabled && !lod2_cell_in_window(lod2, cx, cz)) {
                    return cast_lod34_pure(game, rx, ry, rz, pass_water,
                                           giveup_blocks, block, face_axis,
                                           face_step, distance, hit_bx, hit_by,
                                           hit_bz);
                }
                *block = BLOCK_UNLOADED;
                *face_axis = entered_axis;
                *face_step = entered_step;
                *distance = travelled * lod2_cell_f;
                *hit_bx = cx * LOD2_CELL;
                *hit_by = cy * LOD2_CELL;
                *hit_bz = cz * LOD2_CELL;
                return 1;
            }
        } else if (cell != BLOCK_AIR &&
                   !(pass_water && block_is_water(cell))) {
            /* Same test as the restart (which the rewind makes exact):
               entered within 0.001 blocks of the giveup point hits,
               deeper entries were already walked through. */
            const float d_blocks = travelled * lod2_cell_f;
            if (d_blocks + 0.001f >= giveup_blocks) {
                ++lod2_stat_hits;
                *block = cell;
                *face_axis = entered_axis;
                *face_step = entered_step;
                *distance = d_blocks;
                *hit_bx = cx * LOD2_CELL;
                *hit_by = cy * LOD2_CELL;
                *hit_bz = cz * LOD2_CELL;
                return 1;
            }
        }
        int jumped = 0;
        if (section_empty) {
            const int sec_x = cx & ~(LOD2_SECTION_CELLS - 1);
            const int sec_y = cy & ~(LOD2_SECTION_CELLS - 1);
            const int sec_z = cz & ~(LOD2_SECTION_CELLS - 1);
            float bx = 1.0e30f, by = 1.0e30f, bz = 1.0e30f;
            if (rx > 0.0f)
                bx = ((float)(sec_x + LOD2_SECTION_CELLS) - ox) / rx;
            else if (rx < 0.0f)
                bx = ((float)sec_x - ox) / rx;
            if (ry > 0.0f)
                by = ((float)(sec_y + LOD2_SECTION_CELLS) - oy) / ry;
            else if (ry < 0.0f)
                by = ((float)sec_y - oy) / ry;
            if (rz > 0.0f)
                bz = ((float)(sec_z + LOD2_SECTION_CELLS) - oz) / rz;
            else if (rz < 0.0f)
                bz = ((float)sec_z - oz) / rz;
            int axis;
            if (bx < by && bx < bz) axis = 0;
            else if (by < bz) axis = 1;
            else axis = 2;
            const float exit_t = axis == 0 ? bx : (axis == 1 ? by : bz);
            if (exit_t > travelled) {
                travelled = exit_t;
                if (axis == 0) {
                    cx = rx > 0.0f ? sec_x + LOD2_SECTION_CELLS : sec_x - 1;
                    cy = minenano_floorf(oy + ry * travelled);
                    cz = minenano_floorf(oz + rz * travelled);
                } else if (axis == 1) {
                    cy = ry > 0.0f ? sec_y + LOD2_SECTION_CELLS : sec_y - 1;
                    cx = minenano_floorf(ox + rx * travelled);
                    cz = minenano_floorf(oz + rz * travelled);
                } else {
                    cz = rz > 0.0f ? sec_z + LOD2_SECTION_CELLS : sec_z - 1;
                    cx = minenano_floorf(ox + rx * travelled);
                    cy = minenano_floorf(oy + ry * travelled);
                }
                entered_axis = axis;
                entered_step = axis == 0 ? sx : (axis == 1 ? sy : sz);
                tx = rx < 0.0f ? (ox - (float)cx) * ddx
                               : ((float)cx + 1.0f - ox) * ddx;
                ty = ry < 0.0f ? (oy - (float)cy) * ddy
                               : ((float)cy + 1.0f - oy) * ddy;
                tz = rz < 0.0f ? (oz - (float)cz) * ddz
                               : ((float)cz + 1.0f - oz) * ddz;
                jumped = 1;
            }
        }
        if (!jumped) {
            /* Fresh per-cell evaluation (no tx += ddx accumulation): tx is
               a pure function of (cell, origin, direction), so the restart
               and the early continuation agree bit-for-bit on every shared
               cell and break ties identically. Costs a few multiplies per
               step against the probe-dominated cell cost; buys exact
               restart/continuation equivalence by construction. */
            if (tx < ty && tx < tz) {
                travelled = tx; cx += sx;
                entered_axis = 0; entered_step = sx;
            } else if (ty < tz) {
                travelled = ty; cy += sy;
                entered_axis = 1; entered_step = sy;
            } else {
                travelled = tz; cz += sz;
                entered_axis = 2; entered_step = sz;
            }
            tx = rx < 0.0f ? (ox - (float)cx) * ddx
                           : ((float)cx + 1.0f - ox) * ddx;
            ty = ry < 0.0f ? (oy - (float)cy) * ddy
                           : ((float)cy + 1.0f - oy) * ddy;
            tz = rz < 0.0f ? (oz - (float)cz) * ddz
                           : ((float)cz + 1.0f - oz) * ddz;
        }
        if (cx < -max_cell_x || cx >= max_cell_x || cy < 0 ||
            cy >= max_cell_y || cz < -max_cell_z || cz >= max_cell_z) {
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled * lod2_cell_f;
            *hit_bx = cx * LOD2_CELL;
            *hit_by = cy * LOD2_CELL;
            *hit_bz = cz * LOD2_CELL;
            *block = BLOCK_AIR;
            return 0;
        }
    }
    return handoff_haze(travelled * lod2_cell_f, entered_axis,
                        entered_step, cx * LOD2_CELL, cy * LOD2_CELL,
                        cz * LOD2_CELL, block, face_axis, face_step, distance,
                        hit_bx, hit_by, hit_bz);
}

/* Single exit point for "the detailed window ended here": continues the ray in
   LOD1 when the distant level is enabled, otherwise stops it in haze exactly
   where the pre-LOD renderer did. */
static int handoff_distant(const Game *game, float rx, float ry, float rz,
                           int pass_water, float travelled, int entered_axis,
                           int entered_step, int block_x, int block_y,
                           int block_z, CastLanding *landing, uint8_t *block,
                           int *face_axis, int *face_step, float *distance,
                           int *hit_bx, int *hit_by, int *hit_bz) {
    /* Nothing that comes back from here is a detailed-walk landing: the ray
       left the resident window, so what stops it is distant-level cell data or
       the haze standing in for "no data there". A re-cast must not resume
       from coordinates the detailed walk never stood in. */
    if (landing != NULL) landing->distant = 1;
    if (recast_active) recast_entered_distant = 1;
    if (lod_enabled && game->lod) {
        PROF_ENTER_LOD1();
        const int result = cast_lod1_impl(
            game, rx, ry, rz, pass_water, travelled * 0.5f, entered_axis,
            entered_step, block_x, block_y, block_z, block, face_axis,
            face_step, distance, hit_bx, hit_by, hit_bz);
        PROF_LEAVE_LOD1();
        /* A real LOD1 terrain hit is a pixel the distant level actually
           produced; BLOCK_UNLOADED is the haze that stands in for "no data
           here", and must not be counted as horizon. */
        if (result && *block != BLOCK_UNLOADED) LOD_STAT_RAY(lod1_hit_pixels);
        /* LOD2 gap fallback (prototype): only when LOD1 reports a cache gap
           does LOD2 get to answer. Everything else returns exactly as the
           frozen LOD1 path produced it. */
        if (result && *block == BLOCK_UNLOADED && lod2_enabled &&
            game->lod2) {
            const uint8_t gap_block = *block;
            const int gap_axis = *face_axis, gap_step = *face_step;
            const float gap_dist = *distance;
            const int gap_bx = *hit_bx, gap_by = *hit_by, gap_bz = *hit_bz;
            uint8_t b2 = BLOCK_AIR;
            int fa2 = 0, fs2 = 0, hx2 = 0, hy2 = 0, hz2 = 0;
            float d2 = 0.0f;
            int r2;
            if (lod2_early_handoff_enabled)
                r2 = cast_lod2_early(game, rx, ry, rz, pass_water,
                                    gap_dist, &b2, &fa2, &fs2, &d2, &hx2,
                                    &hy2, &hz2);
            else
                r2 = cast_lod2_impl(game, rx, ry, rz, pass_water,
                                    gap_dist, &b2, &fa2, &fs2, &d2, &hx2,
                                    &hy2, &hz2);
            if (r2 && b2 != BLOCK_UNLOADED && b2 != BLOCK_AIR) {
                *block = b2;
                *face_axis = fa2;
                *face_step = fs2;
                *distance = d2;
                *hit_bx = hx2;
                *hit_by = hy2;
                *hit_bz = hz2;
                return 1;
            }
            *block = gap_block;
            *face_axis = gap_axis;
            *face_step = gap_step;
            *distance = gap_dist;
            *hit_bx = gap_bx;
            *hit_by = gap_by;
            *hit_bz = gap_bz;
        }
        return result;
    }
    return handoff_haze(travelled, entered_axis, entered_step, block_x,
                        block_y, block_z, block, face_axis, face_step, distance,
                        hit_bx, hit_by, hit_bz);
}

static int cast_impl(const Game *game, float rx, float ry, float rz,
                     int pass_water, const CastLanding *resume,
                     CastLanding *landing, uint8_t *block, int *face_axis,
                     int *face_step, float *distance, int *hit_bx, int *hit_by,
                     int *hit_bz) {
    LOD_STAT_RAY(rays);
    const float px = game->x, py = game->y, pz = game->z;
    int x, y, z;
    float tx, ty, tz;
    float travelled;
    int entered_axis, entered_step;
    WorldColumnView view;
    const uint8_t *blocks;
    size_t index;
    if (resume != NULL) {
        /* Continuation: adopt the position, the crossing t values and the
           resolved column the earlier cast stopped with, so the loop below
           carries on rather than restarts. Nothing here is recomputed, which
           is what keeps the two walks bit-identical. */
        x = resume->x;
        y = resume->y;
        z = resume->z;
        tx = resume->tx;
        ty = resume->ty;
        tz = resume->tz;
        travelled = resume->travelled;
        entered_axis = resume->axis;
        entered_step = resume->step;
        view = resume->view;
        blocks = view.blocks;
        index = resume->index;
        if (landing != NULL) landing->distant = 0;
    } else {
        x = minenano_floorf(px);
        y = minenano_floorf(py);
        z = minenano_floorf(pz);
        const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
        const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
        const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
        tx = rx < 0.0f ? (px - (float)x) * ddx : ((float)x + 1.0f - px) * ddx;
        ty = ry < 0.0f ? (py - (float)y) * ddy : ((float)y + 1.0f - py) * ddy;
        tz = rz < 0.0f ? (pz - (float)z) * ddz : ((float)z + 1.0f - pz) * ddz;
        if (!world_in_x(x) || y < 0 || y >= WORLD_HEIGHT ||
            !world_in_z(z)) {
            LOD_STAT_RAY(miss_init);
            LOD_STAT_STEPS(0);
            *block = BLOCK_AIR;
            return 0;
        }
        travelled = 0.0f;
        entered_axis = 0;
        entered_step = 0;
        /* The DDA resolves the resident column once per horizontal chunk and
           indexes cells with local coordinates; crossing a chunk boundary
           swaps the cached pointer. UNLOADED stops the ray in haze, OUTSIDE
           stops at the finite world border. */
        const int chunk_x = x >> 4, chunk_z = z >> 4;
        LOD_STAT_WORLD_LOOKUP();
        if (frame_col_cache_enabled && frame_col_valid &&
            game->world == frame_col_world && chunk_x == frame_col_cx &&
            chunk_z == frame_col_cz) {
            /* Same world, same chunk, same frame: the cached view is what the
               resolve below would return (nothing streams mid-frame). */
            view = frame_col_view;
        } else if (world_resolve_column(game->world, chunk_x, chunk_z,
                                        &view) != WORLD_ACCESS_OK) {
            /* The detailed window ends here: continue the same ray in LOD1
               instead of stopping in haze. */
            LOD_STAT_STEPS(0);
            return handoff_distant(game, rx, ry, rz, pass_water, travelled,
                                   entered_axis, entered_step, x, y, z, landing,
                                   block, face_axis, face_step, distance,
                                   hit_bx, hit_by, hit_bz);
        }
        blocks = view.blocks;
        index = (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                (size_t)(x & 15) +
                (size_t)(y >> 4) * (size_t)WORLD_SECTION_BLOCKS;
    }
    /* The loop tracks the resolved column's chunk to know when to re-resolve.
       Both entries arrive holding the column the current cell was read from,
       so the tracker starts there. */
    int chunk_x = view.chunk_x, chunk_z = view.chunk_z;
    /* The loop's stepping arithmetic does not depend on where the walk began,
       so both entries share it. */
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    /* A continuation inherits the primary's REMAINING budget instead of a
       fresh one. The cells before the water would have consumed iterations in
       the walk-from-origin path, so a fresh budget would let the re-cast reach
       a back surface the old path never had steps for � a different image
       under the short and normal render-distance presets, where the budget
       rather than the geometry decides what lies behind the water (measured:
       1992 differing pixels at SHORT, 6255 at NORMAL, 0 at FAR before this
       line existed). Budget equality is what makes the continuation a pure
       work removal in every configuration. */
    const int step_budget =
        resume != NULL ? ray_max_steps - resume->steps_used : ray_max_steps;
    /* Per-ray vertical bounds cache (FASE9: evaluate metadata on section
       entry, not per voxel). Reloads min/max/empty only when the section or
       column changes; inner iterations reuse registers. (Previous per-voxel
       prototype, flag OFF, below.) */
    /* The switch the per-voxel occupancy test reads, lifted by hand: the loop
       re-resolves streaming columns (world_resolve_column), and a C compiler
       must assume a call may write the file-scope flag. Same value it would
       have reloaded, so the walk is unchanged - one global load per voxel
       less. */
    const int section_skip = section_skip_enabled;
    int vcache_sec = -100;
    const uint8_t *vcache_blocks = NULL;
    int vcache_empty = 0, vcache_gmin = 0, vcache_gmax = -1;
    /* Section-entry decision state (FASE section-entry): 0 = ray just entered
       a new 16^3 section (or started/resumed), run the one-time vertical
       interval test below; 1 = inside a section already decided (fallback),
       no vertical work this voxel (single predictable branch). Invalidated on
       Y-section crossing (Y-step branch), chunk change (new-column block) and
       any jump landing (section-skip or entry-simulation). */
    int ent_valid = 0;
    /* Conditional occupancy cache (FASE conditional occupancy). The section a
       cell belongs to is the pair (column, y>>4). The column only changes on a
       chunk re-resolve and y>>4 only changes on a Y step, a jump or the loop
       entry � and the loop already visits every one of those. Holding the flag
       in a register therefore removes a shift, a pointer dereference and an L1
       byte load from every DDA iteration, without removing any jump: the walk
       still skips exactly the same sections, in exactly the same cells, so the
       frame is unchanged by construction.
       OCC_REFRESH() is the only writer. Its call sites are the loop entry, the
       Y-section crossing, the column re-resolve and every jump that moves the
       walk to a different cell � the same events the entry-test state
       (`ent_valid`) is invalidated on, plus the vertical-skip adoption below,
       which historically adopted a simulated position without invalidating
       anything. A stale flag is not a slow frame but a hole in the image (an
       "all air" section that is not all air lets the ray pass through solid
       blocks), which is why a testing build re-derives the flag every
       iteration and counts disagreements in `occ_stale`. */
    int occ_empty = 0;
#define OCC_REFRESH()                                                     \
    do {                                                                  \
        occ_empty = view.section_empty != NULL &&                         \
                    view.section_empty[y >> 4] != 0;                      \
    } while (0)
    OCC_REFRESH();
    for (int step = 0; step < step_budget; ++step) {
        LOD_STAT(0, 1);
#ifdef MINENANO_TESTING
        const int tracing = trace_left > 0;
        const float prev_t = travelled;
        const int prev_x = x, prev_y = y, prev_z = z;
        const char *branch = "none";
#endif
        /* Occupancy skip: a section flagged "all air" contains nothing a ray
           can hit, so treat the cell as air (the hit tests below then fall
           through untouched) and advance straight to the section exit. The
           flag is the cached one; OCC_REFRESH() keeps it in step with the
           section the walk is standing on. With the cache off the original
           per-iteration read is restored verbatim, which is what makes the
           A/B a byte-identity test and the off arm a reproduction of the
           pre-change renderer. */
        const int skipping =
            occ_cache_enabled
                ? (section_skip && occ_empty)
                : (section_skip && view.section_empty != NULL &&
                   view.section_empty[y >> 4] != 0);
#ifdef MINENANO_TESTING
        /* Invariant check (see the cache comment above): the cached flag must
           equal a fresh read of the section table for the cell the walk is
           standing on. A stale 1 lets a ray pass through solid blocks, so this
           counter � not the frame comparison � is what proves the refresh
           sites are complete. Off in every shipping build. */
        if (occ_check_enabled) {
            const int fresh = view.section_empty != NULL &&
                              view.section_empty[y >> 4] != 0;
            if (fresh != occ_empty) ++lod_stats.occ_stale;
        }
        /* What the occupancy test had to read, and what it found: every
           iteration pays the load when the table is resolved, and only the
           all-air ones can turn into a jump. */
        if (section_skip && view.section_empty != NULL) {
            LOD_STAT_RAY(skip_pool);
            if (view.section_empty[y >> 4] != 0) LOD_STAT_RAY(skip_empty_pool);
        }
#endif
        const uint8_t id = skipping ? (uint8_t)BLOCK_AIR : blocks[index];
#ifdef MINENANO_TESTING
        /* Material mix of the primary walk: air is the fraction a structural
           skip could still remove, water and solid are what the walk must
           inspect. Re-casts are excluded, like the step histogram. */
        if (lod_stats_enabled && !water_recast_active) {
            if (id == BLOCK_AIR) {
                ++lod_stats.lod0_cells_air;
                /* Census hook (FASE column skip): the harness classifies the
                   air cell. NULL unless a census asked for it. */
                if (cell_census_fn)
                    cell_census_fn(cell_census_ctx, x, y, z, rx, ry, rz);
            } else if (block_is_water(id)) ++lod_stats.lod0_cells_water;
            else ++lod_stats.lod0_cells_solid;
            /* DDA reprofile: near/far by distance travelled (24 blocks =
               legacy FAR fog; a documented reporting threshold, and the
               report carries a sensitivity note). Air is split into
               inband (inside the current (x,z) certificate = unknown),
               outband (outside yet walked singly = tails/leftovers) and
               edge (certificate unreadable at this point). */
            if (travelled <= 24.0f) ++lod_stats.lod0_cells_near;
            else ++lod_stats.lod0_cells_far;
            if (id == BLOCK_AIR) {
                if ((x >> 4) == chunk_x && (z >> 4) == chunk_z && world_in_x(x) && y >= 0 && y < WORLD_HEIGHT && world_in_z(z) && view.col_min != NULL &&
                    view.col_max != NULL) {
                    const int bidx = ((z & 15) * 16) + (x & 15);
                    const int bmin = (int)view.col_min[bidx];
                    const int bmax = (int)view.col_max[bidx];
                    if (bmin <= bmax && y >= bmin && y <= bmax)
                        ++lod_stats.lod0_air_inband;
                    else
                        ++lod_stats.lod0_air_outband;
                } else {
                    ++lod_stats.lod0_air_edge;
                }
            }
        }
        if (water_recast_active) {
            LOD_STAT_RAY(water_recast_cells);
            if (water_recast_prefix) {
                if (block_is_water(id)) {
                    water_recast_prefix = 0;
                } else {
                    LOD_STAT_RAY(water_recast_prefix_cells);
                    ++water_recast_prefix_run;
                }
            }
            /* Through-water vs behind-water split (FASE water): counted from
               the first water cell on (prefix excluded). Water cells are
               traversed (pass_water makes them non-solid); non-water cells
               after that are the air gap + back-solid search, including the
               solid hit iteration itself. */
            if (!water_recast_prefix) {
                if (block_is_water(id))
                    LOD_STAT_RAY(water_recast_inside_cells);
                else
                    LOD_STAT_RAY(water_recast_behind_cells);
            }
            /* The pool the occupancy skip could have removed: a cell that sits
               in a section flagged all-air. Counting it separates "no skip was
               possible" from "the skip was possible and did not fire". */
            if (skipping) LOD_STAT_RAY(water_recast_empty_cells);
        }
#endif
        int solid = (id != BLOCK_AIR);
        if (solid && pass_water && block_is_water(id)) solid = 0;
        if (solid && atlas_loaded && atlas_is_rgba && block_is_cutout(id)) {
            LOD_STAT_RAY(lod0_cutout_tests);            const int thin = block_is_cross(id) || block_is_torch(id) ||
                             block_is_flat(id);
            if (thin) {
                const float exit_t = tx < ty ? (tx < tz ? tx : tz)
                                              : (ty < tz ? ty : tz);
                float best_t = -1.0f;
                int best_axis = 0, best_step = 1;
                /* Sample alpha at a quad hit and keep the nearest pass. */
                #define QUAD_TRY(T, U, V, AXIS, STEP) do { \
                    if ((T) >= travelled && (T) <= exit_t) { \
                        int utx = 0, uty = 0; \
                        uv_from_frac((U), (V), &utx, &uty); \
                        if (atlas_alpha(tile_for_block(id, AXIS, STEP), \
                                         utx, uty) >= 128 && \
                            (best_t < 0.0f || (T) < best_t)) { \
                            best_t = (T); best_axis = AXIS; best_step = STEP; \
                        } \
                    } \
                } while (0)
                if (block_is_flat(id)) {
                    if (ry != 0.0f) {
                        const float t = ((float)y - py) / ry;
                        const float hx = px + rx * t;
                        const float hy = py + ry * t;
                        const float hz = pz + rz * t;
                        if (hx >= (float)x - 0.001f &&
                            hx <= (float)x + 1.001f &&
                            hz >= (float)z - 0.001f &&
                            hz <= (float)z + 1.001f &&
                            hy >= (float)y - 0.011f && hy <= (float)y + 0.011f)
                            QUAD_TRY(t, hx, hz, 1, ry < 0.0f ? -1 : 1);
                    }
                } else if (block_is_torch(id)) {
                    /* Wall torch lean by meta (Beta wall/floor code): 5 (and
                       legacy 0) vertical; 1-4 incline the quad toward the
                       supporting wall. Floor is bit-identical to before.
                       Lean is a shear of the centre quad with height:
                       X-walls (1/2) shear X, Z-walls (3/4) shear Z, zero at
                       the base so the foot stays planted. */
                    const uint8_t tmeta =
                        (view.meta != NULL) ? view.meta[index] : 0u;
                    float lean_x = 0.0f, lean_z = 0.0f;
                    if (id == BLOCK_TORCH ||
                        id == BLOCK_REDSTONE_TORCH_OFF ||
                        id == BLOCK_REDSTONE_TORCH_ON) {
                        if (tmeta == 1) lean_x = 0.30f;
                        else if (tmeta == 2) lean_x = -0.30f;
                        else if (tmeta == 3) lean_z = 0.30f;
                        else if (tmeta == 4) lean_z = -0.30f;
                    }
                    /* One centre quad, oriented to whichever axis faces the ray. */
                    if (fabsf(rz) >= fabsf(rx)) {
                        if (rz != 0.0f) {
                            const float t = ((float)z + 0.5f - pz) / rz;
                            float hx = px + rx * t;
                            const float hy = py + ry * t;
                            float hz = pz + rz * t;
                            hx += lean_x * (hy - (float)y);
                            hz += lean_z * (hy - (float)y);
                            if (hx >= (float)x - 0.001f &&
                                hx <= (float)x + 1.001f &&
                                hy >= (float)y - 0.001f &&
                                hy <= (float)y + 1.001f &&
                                hz >= (float)z - 0.001f &&
                                hz <= (float)z + 1.001f)
                                QUAD_TRY(t, hx, hy, 2, rz < 0.0f ? -1 : 1);
                        }
                    } else if (rx != 0.0f) {
                        const float t = ((float)x + 0.5f - px) / rx;
                        float hx = px + rx * t;
                        const float hy = py + ry * t;
                        float hz = pz + rz * t;
                        hx += lean_x * (hy - (float)y);
                        hz += lean_z * (hy - (float)y);
                        if (hx >= (float)x - 0.001f &&
                            hx <= (float)x + 1.001f &&
                            hy >= (float)y - 0.001f &&
                            hy <= (float)y + 1.001f &&
                            hz >= (float)z - 0.001f &&
                            hz <= (float)z + 1.001f)
                            QUAD_TRY(t, hz, hy, 0, rx < 0.0f ? -1 : 1);
                    }
                } else {
                    /* Two corner-to-corner diagonals spanning the full cell. */
                    const float denom_a = rx - rz;
                    if (denom_a != 0.0f) {
                        const float t =
                            ((float)x - (float)z - px + pz) / denom_a;
                        const float hx = px + rx * t;
                        const float hy = py + ry * t;
                        const float hz = pz + rz * t;
                        const float lx = hx - (float)x;
                        const float lz = hz - (float)z;
                        if (lx >= -0.001f && lx <= 1.001f && lz >= -0.001f &&
                            lz <= 1.001f && hy >= (float)y - 0.001f &&
                            hy <= (float)y + 1.001f)
                            QUAD_TRY(t, hz, hy, 0, rx < 0.0f ? -1 : 1);
                    }
                    const float denom_b = rx + rz;
                    if (denom_b != 0.0f) {
                        const float t =
                            ((float)x + (float)z + 1.0f - px - pz) / denom_b;
                        const float hx = px + rx * t;
                        const float hy = py + ry * t;
                        const float hz = pz + rz * t;
                        const float lx = hx - (float)x;
                        const float lz = hz - (float)z;
                        if (lx >= -0.001f && lx <= 1.001f && lz >= -0.001f &&
                            lz <= 1.001f && hy >= (float)y - 0.001f &&
                            hy <= (float)y + 1.001f)
                            QUAD_TRY(t, hz, hy, 0, rx < 0.0f ? -1 : 1);
                    }
                }
                #undef QUAD_TRY
                if (best_t >= 0.0f) {
                    *block = id;
                    *face_axis = best_axis;
                    *face_step = best_step;
                    *distance = best_t;
                    *hit_bx = x; *hit_by = y; *hit_bz = z;
                    LOD_STAT_STEPS(step + 1);
                    return 1;
                }
                solid = 0; /* missed thin geometry: keep marching */
            } else {
                int utx = 0, uty = 0;
                face_uv(game, rx, ry, rz, entered_axis, travelled, &utx, &uty);
                if (atlas_alpha(tile_for_block(id, entered_axis, entered_step),
                                utx, uty) < 128)
                    solid = 0;
            }
        }
        /* Partial shapes (FASE shapes). A cell whose block does not fill it can
           be missed by the ray, and a miss has to keep marching � the same
           contract the cutout branch above already implements for sprites.
           The torch never arrives here: it is a cutout and was settled above,
           and it is non-solid, so it neither stops a ray nor blocks a body.
           SHAPE_KIND_NONE blocks (fluids, and plants when the cutout path is
           off) have no geometry to test: the cell itself stops the ray, which
           is the pre-shapes behavior and the same contract game_ray_target
           implements. Without this guard water reports zero boxes and the ray
           marches straight through the sea to the seabed. */
        if (solid && shape_hit_enabled && !shape_is_full(id) &&
            shape_kind(id) != SHAPE_KIND_NONE) {
            ShapeBox boxes[SHAPE_MAX_BOXES];
            const uint8_t smeta = (view.meta != NULL) ? view.meta[index] : 0u;
            int nboxes = (int)shape_boxes(id, smeta, boxes, SHAPE_MAX_BOXES);
            /* Fence: side bars only with a fence neighbour (2-4 reads, only
               on fence hits). Post always stays. */
            if (id == BLOCK_FENCE && nboxes > 1)
                nboxes = fence_filter_boxes(game, x, y, z, boxes, nboxes);
            const float shape_exit = tx < ty ? (tx < tz ? tx : tz)
                                             : (ty < tz ? ty : tz);
            float best_t = -1.0f;
            int best_axis = 0, best_step = 1;
            for (int b = 0; b < nboxes; ++b) {
                float t_in;
                int ax, st;
                if (ray_box_entry(px, py, pz, rx, ry, rz, (float)x, (float)y,
                                  (float)z, &boxes[b], travelled, shape_exit,
                                  &t_in, &ax, &st) &&
                    (best_t < 0.0f || t_in < best_t)) {
                    best_t = t_in;
                    best_axis = ax;
                    best_step = st;
                }
            }
            if (best_t >= 0.0f) {
                *block = id;
                *face_axis = best_axis;
                *face_step = best_step;
                *distance = best_t;
                *hit_bx = x;
                *hit_by = y;
                *hit_bz = z;
                /* Carry the metadata out with the hit so the shading does not
                   re-resolve the column for every pixel of the shape. */
                last_shape_meta = smeta;
                last_shape_cx = x;
                last_shape_cy = y;
                last_shape_cz = z;
                LOD_STAT_STEPS(step + 1);
                return 1;
            }
            solid = 0; /* missed the shape: keep marching */
        }
        if (solid) {
            *block = id;
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled;
            *hit_bx = x; *hit_by = y; *hit_bz = z;
            /* Hand the live walk state back for water, the only surface whose
               shading continues the ray. Every other hit would pay twelve
               stores for a record nothing reads. */
            if (landing != NULL && block_is_water(id)) {
                landing->x = x;
                landing->y = y;
                landing->z = z;
                landing->tx = tx;
                landing->ty = ty;
                landing->tz = tz;
                landing->travelled = travelled;
                landing->axis = entered_axis;
                landing->step = entered_step;
                landing->steps_used = step;
                landing->index = index;
                landing->view = view;
                landing->distant = 0;
            }
            LOD_STAT_RAY(lod0_hit_pixels);
            LOD_STAT_STEPS(step + 1);
            return 1;
        }
        /* Conditional section-entry vertical occupancy (FASE section-entry).
           Runs ONCE per 16^3-section traversal, never per voxel: on entry,
           if the ray's Y-interval through the section cannot intersect the
           section's occupied band [gmin,gmax], the whole passage is air for
           any X/Z, so simulate (bit-exact, no loads) straight to the section
           exit; else fall back to normal DDA with zero further vertical work
           until the next section (ent_valid). No divisions (only precomputed
           ddx/ddy/ddz via mults/adds + 2 float compares for the Y interval);
           live DDA state preserved (copies for the exit computation, adoption
           only of bit-exact simulated steps); no ray rebuild, no floor, no
           column resolve (landing handled by the existing outer code). Empty
           sections fall back immediately (section skip owns them). */
        int entry_jumped = 0;
        if (!ent_valid && lod0_section_entry_vertical_enabled &&
            view.section_empty != NULL && view.section_min != NULL &&
            view.section_max != NULL) {
            const int esec = y >> 4;
            if (esec >= 0 && esec < WORLD_SECTIONS_PER_COLUMN) {
#ifdef MINENANO_TESTING
                if (lod_stats_enabled) {
                    ++lod_stats.section_entries;
                    ++lod_stats.vertical_pool;
                }
#endif
                const int eempty = view.section_empty[esec] != 0;
                if (eempty) {
                    /* Owned by the section skip (per-voxel divisions,
                       pre-existing). Count test+fallback, no vertical skip. */
#ifdef MINENANO_TESTING
                    if (lod_stats_enabled) ++lod_stats.entry_fallbacks;
#endif
                    ent_valid = 1;
                } else {
                    const int ebase = esec * 16;
                    const int egmin =
                        ebase + (int)view.section_min[esec];
                    const int egmax =
                        ebase + (int)view.section_max[esec];
                    if (y >= egmin && y <= egmax) {
                        /* Entry inside the occupied band: interval intersects
                           by construction. Normal DDA, no more vertical work
                           in this section. */
#ifdef MINENANO_TESTING
                        if (lod_stats_enabled) ++lod_stats.entry_fallbacks;
#endif
                        ent_valid = 1;
                    } else {
                        const int eabove = y > egmax;
                        /* Away/level: Y monotonic away (or constant) from an
                           outside entry can never re-enter the band. No exit
                           computation needed (no floats beyond the sign). */
                        const int eaway =
                            (ry == 0.0f) || (eabove && ry > 0.0f) ||
                            (!eabove && ry < 0.0f);
                        int eskip = 0;
                        if (eaway) {
                            eskip = 1;
                        } else {
                            /* Toward the band: compute Y at the section exit
                               with adds/mults only (copies, live preserved).
                               t to each face via precomputed ddx/ddy/ddz;
                               Y_exit = py + ry*t_exit. Skip only if Y_exit is
                               still outside on the SAME side with margin
                               (1e-4 covers the mult rounding ~2e-06); else
                               the segment enters (or grazes) the band. */
                            const int esx0 = x & ~15, esy0 = y & ~15,
                                      esz0 = z & ~15;
                            const int enx =
                                sx > 0 ? (esx0 + 16 - x) : (x - esx0 + 1);
                            const int eny =
                                sy > 0 ? (esy0 + 16 - y) : (y - esy0 + 1);
                            const int enz =
                                sz > 0 ? (esz0 + 16 - z) : (z - esz0 + 1);
                            float etx = 1.0e30f, ety = 1.0e30f,
                                  etz = 1.0e30f;
                            if (rx != 0.0f && enx > 0)
                                etx = tx + (float)(enx - 1) * ddx;
                            if (ry != 0.0f && eny > 0)
                                ety = ty + (float)(eny - 1) * ddy;
                            if (rz != 0.0f && enz > 0)
                                etz = tz + (float)(enz - 1) * ddz;
                            float texit = etx;
                            if (ety < texit) texit = ety;
                            if (etz < texit) texit = etz;
                            if (texit > travelled) {
                                const float yexit = py + ry * texit;
                                if (eabove) {
                                    const float above =
                                        (float)(egmax + 1);
                                    if (yexit >= above + 1.0e-4f) eskip = 1;
                                } else {
                                    const float below = (float)egmin;
                                    if (yexit <= below - 1.0e-4f) eskip = 1;
                                }
                            }
                        }
                        if (!eskip) {
#ifdef MINENANO_TESTING
                            if (lod_stats_enabled)
                                ++lod_stats.entry_fallbacks;
#endif
                            ent_valid = 1;
                        } else {
                            /* Whole-section passage proven outside: simulate
                               (bit-exact DDA, section-bounds stops only, no
                               loads, no band checks) to the exit. */
                            const int esx0 = x & ~15, esy0 = y & ~15,
                                      esz0 = z & ~15;
                            int nx = x, ny = y, nz = z;
                            float ntx = tx, nty = ty, ntz = tz,
                                  ntrav = travelled;
                            int naxis = entered_axis, nstep = entered_step;
#ifdef MINENANO_TESTING
                            int simmed = 0;
#endif
                            for (int vi = 0; vi < 64; ++vi) {
                                if (ntx < nty && ntx < ntz) {
                                    ntrav = ntx;
                                    nx += sx;
                                    ntx += ddx;
                                    naxis = 0;
                                    nstep = sx;
                                } else if (nty < ntz) {
                                    ntrav = nty;
                                    ny += sy;
                                    nty += ddy;
                                    naxis = 1;
                                    nstep = sy;
                                } else {
                                    ntrav = ntz;
                                    nz += sz;
                                    ntz += ddz;
                                    naxis = 2;
                                    nstep = sz;
                                }
#ifdef MINENANO_TESTING
                                ++simmed;
#endif
                                if (nx < esx0 || nx >= esx0 + 16 ||
                                    ny < esy0 || ny >= esy0 + 16 ||
                                    nz < esz0 || nz >= esz0 + 16)
                                    break;
                            }
                            x = nx;
                            y = ny;
                            z = nz;
                            tx = ntx;
                            ty = nty;
                            tz = ntz;
                            travelled = ntrav;
                            entered_axis = naxis;
                            entered_step = nstep;
                            entry_jumped = 1;
                            ent_valid = 0;
                            OCC_REFRESH();
#ifdef MINENANO_TESTING
                            if (lod_stats_enabled) {
                                if (simmed > 1) {
                                    ++lod_stats.vertical_skips;
                                    lod_stats.entry_cells_saved +=
                                        (uint64_t)(simmed - 1);
                                }
                            }
                            branch = simmed > 1 ? "esection" : "esection1";
#endif
                        }
                    }
                }
            } else {
                /* y outside [0,128)? Bounds check below ends the ray; mark
                   valid to avoid re-testing a dying walk. */
                ent_valid = 1;
            }
        }
        int jumped = entry_jumped;
        if (skipping) {
            /* Jump to the plane where the ray leaves the current 16^3 section:
               the smallest t at which it crosses one of the box faces. This is
               the real section boundary, not a fixed count of steps. */
            const int sec_x = x & ~15, sec_y = y & ~15, sec_z = z & ~15;
            float bx = 1.0e30f, by = 1.0e30f, bz = 1.0e30f;
            if (rx > 0.0f) bx = ((float)(sec_x + 16) - px) / rx;
            else if (rx < 0.0f) bx = ((float)sec_x - px) / rx;
            if (ry > 0.0f) by = ((float)(sec_y + 16) - py) / ry;
            else if (ry < 0.0f) by = ((float)sec_y - py) / ry;
            if (rz > 0.0f) bz = ((float)(sec_z + 16) - pz) / rz;
            else if (rz < 0.0f) bz = ((float)sec_z - pz) / rz;
            /* Same tie-break order as the single-cell path below, so a ray
               that grazes two faces at once picks the same one in both. */
            int axis;
            if (bx < by && bx < bz) axis = 0;
            else if (by < bz) axis = 1;
            else axis = 2;
            const float exit_t = axis == 0 ? bx : (axis == 1 ? by : bz);
            /* The exit t is measured from the camera origin, not from where
               the ray currently stands. When the origin sits exactly on a
               section face (x or z a multiple of 16) the exit of the box the
               ray merely grazes computes to the t we already have � often
               -0.0 � and the jump lands back inside the box it just left: the
               skip then fires again at the same t and the walk cycles forever
               between two cells. Jump only when the exit is strictly ahead;
               otherwise fall through to the one-cell step, which always moves
               and never skips anything (the section is all air anyway). */
            if (exit_t > travelled) {
                travelled = exit_t;
                /* The crossed axis lands exactly one cell past its face � computed
                   directly, because adding an epsilon to t and re-flooring is not
                   robust: at world-scale coordinates the epsilon falls below the
                   float resolution and the ray would never leave the section.
                   The other two axes are taken from the exit position, because a
                   ray climbs up to 16 blocks inside the section and its cells
                   drift sideways while it does. */
                if (axis == 0) {
                    x = rx > 0.0f ? sec_x + 16 : sec_x - 1;
                    y = minenano_floorf(py + ry * travelled);
                    z = minenano_floorf(pz + rz * travelled);
                } else if (axis == 1) {
                    y = ry > 0.0f ? sec_y + 16 : sec_y - 1;
                    x = minenano_floorf(px + rx * travelled);
                    z = minenano_floorf(pz + rz * travelled);
                } else {
                    z = rz > 0.0f ? sec_z + 16 : sec_z - 1;
                    x = minenano_floorf(px + rx * travelled);
                    y = minenano_floorf(py + ry * travelled);
                }
                entered_axis = axis;
                entered_step = axis == 0 ? sx : (axis == 1 ? sy : sz);
                /* The incremental tx/ty/tz updates assume a one-cell move, so the
                   jump rebuilds them for the new cell instead. */
                tx = rx < 0.0f ? (px - (float)x) * ddx
                               : ((float)x + 1.0f - px) * ddx;
                ty = ry < 0.0f ? (py - (float)y) * ddy
                               : ((float)y + 1.0f - py) * ddy;
                tz = rz < 0.0f ? (pz - (float)z) * ddz
                               : ((float)z + 1.0f - pz) * ddz;
                LOD_STAT_RAY(section_skips);
#ifdef MINENANO_TESTING
                if (water_recast_active) LOD_STAT_RAY(water_recast_skips);
#endif
                jumped = 1;
                /* Section-skip jump lands one cell past the section face: the
                   next voxel starts a new section traversal. */
                ent_valid = 0;
                OCC_REFRESH();
#ifdef MINENANO_TESTING
                branch = "skip";
#endif
            }
        } else if (lod0_vertical_skip_enabled && view.section_min != NULL &&
                   view.section_max != NULL) {
            /* Vertical empty-band skip, BIT-EXACT simulation (FASE vertical).
               Safety: min/max are global extremes over ALL X/Z of the 16^3
               section (world.c, conservative). Hence y above max / below min
               is air for any X/Z. Execution: advance the DDA with the EXACT
               same operations and tie-break as the single-cell path below
               (tx<ty&&tx<tz / ty<tz / else, travelled=tx/ty/tz, cell+=step,
               t+=dd), but without block loads/hit tests, until the first
               cell that needs inspection (y inside [gmin,gmax] or outside
               the section box). Intermediate cells are proven air, so skipping
               their hit tests is safe; the DDA state after the loop is
               bit-identical to N single steps (same floats, same order), so
               travelled/tx/ty/tz/cell/face match the unskipped walk exactly
               � no division, no floor, no tie guard, 0px by construction.
               The outer bounds/chunk/index handling below runs unchanged. */
#ifdef MINENANO_TESTING
            if (lod_stats_enabled) ++lod_stats.vertical_pool;
#endif
            const int vsec = y >> 4;
            if (vsec >= 0 && vsec < WORLD_SECTIONS_PER_COLUMN &&
                view.section_empty != NULL && view.section_min != NULL &&
                view.section_max != NULL) {
                /* Entry-cached bounds: loads only on section/column change. */
                if (vsec != vcache_sec || view.blocks != vcache_blocks) {
                    vcache_sec = vsec;
                    vcache_blocks = view.blocks;
                    vcache_empty = view.section_empty[vsec] != 0;
                    if (!vcache_empty) {
                        const int vbase = vsec * 16;
                        vcache_gmin =
                            vbase + (int)view.section_min[vsec];
                        vcache_gmax =
                            vbase + (int)view.section_max[vsec];
                    } else {
                        vcache_gmin = 0;
                        vcache_gmax = -1;
                    }
                }
                const int vempty = vcache_empty;
                const int vgmin = vcache_gmin, vgmax = vcache_gmax;
                const int in_band =
                    !vempty && y >= vgmin && y <= vgmax;
                if (vempty || !in_band) {
                    /* Current cell already tested air (hit would have
                       returned); y outside the occupied band (or section
                       empty) proves the Y layer empty for any X/Z. */
                    const int sx0 = x & ~15, sy0 = y & ~15, sz0 = z & ~15;
                    int nx = x, ny = y, nz = z;
                    float ntx = tx, nty = ty, ntz = tz, ntrav = travelled;
                    int naxis = entered_axis, nstep = entered_step;
                    int simmed = 0;
                    for (int vi = 0; vi < 64; ++vi) {
                        /* One DDA step, identical to the single-cell path. */
                        if (ntx < nty && ntx < ntz) {
                            ntrav = ntx;
                            nx += sx;
                            ntx += ddx;
                            naxis = 0;
                            nstep = sx;
                        } else if (nty < ntz) {
                            ntrav = nty;
                            ny += sy;
                            nty += ddy;
                            naxis = 1;
                            nstep = sy;
                        } else {
                            ntrav = ntz;
                            nz += sz;
                            ntz += ddz;
                            naxis = 2;
                            nstep = sz;
                        }
                        ++simmed;
                        /* Stop at the first cell needing inspection. */
                        if (nx < sx0 || nx >= sx0 + 16 || ny < sy0 ||
                            ny >= sy0 + 16 || nz < sz0 || nz >= sz0 + 16)
                            break;
                        if (!vempty && ny >= vgmin && ny <= vgmax) break;
                    }
                    if (simmed > 1) {
                        /* >=2 cells in 1 outer iteration: real work removed
                           (hit tests, block loads for simmed-1 air cells). */
                        x = nx;
                        y = ny;
                        z = nz;
                        tx = ntx;
                        ty = nty;
                        tz = ntz;
                        travelled = ntrav;
                        entered_axis = naxis;
                        entered_step = nstep;
#ifdef MINENANO_TESTING
                        if (lod_stats_enabled) {
                            ++lod_stats.vertical_skips;
                            ++lod_stats.vertical_hits;
                        }
                        branch = "vsim";
#endif
                        jumped = 1;
                        /* The simulated position can sit in a different section
                           � or a different column � than the one the entry-test
                           state and the occupancy cache were taken from. Both
                           are invalidated here. This path historically adopted
                           the position without clearing `ent_valid`, which was
                           harmless while that flag only suppressed an
                           optimisation; a stale occupancy flag is not, so the
                           refresh is mandatory even though this prototype is
                           off by default. */
                        ent_valid = 0;
                        OCC_REFRESH();
                    } else {
                        /* simmed==1: adopt the single simulated step (identical
                           to what the single-cell path below would do) so the
                           outer step is skipped � no duplicate work, no skip
                           counted (nothing saved, but nothing wasted either
                           beyond the stop checks, which are a few integer
                           compares). */
                        x = nx;
                        y = ny;
                        z = nz;
                        tx = ntx;
                        ty = nty;
                        tz = ntz;
                        travelled = ntrav;
                        entered_axis = naxis;
                        entered_step = nstep;
#ifdef MINENANO_TESTING
                        if (lod_stats_enabled) ++lod_stats.vertical_hits;
                        branch = "vsim1";
#endif
                        jumped = 1;
                        ent_valid = 0;
                        OCC_REFRESH();
                    }
                }
            }
        } else if (section_skip && lod0_column_range_skip_enabled &&
                   view.col_min != NULL && view.col_max != NULL) {
            /* Column-range air skip, BIT-EXACT stepwise simulation.
               Safety: col_min/max are per-(x,z) global extremes over ALL Y
               of this chunk column (world.c, conservative: any non-air id
               counts as occupied, expanded on placement, never shrunk on
               removal). Hence y outside [cmin,cmax] of the CURRENT (x,z) is
               air for that cell, and only for that cell � never a heightfield.
               Execution: advance the DDA with the EXACT same operations and
               tie-break as the single-cell path below (tx<ty&&tx<tz / ty<tz /
               else, travelled=tx/ty/tz, cell+=step, t+=dd), but without block
               loads/hit tests, stopping at the first cell needing inspection
               (y inside the (nx,nz) band, chunk change, 16^3-section exit, or
               world border). Intermediate cells are proven air, so skipping
               their hit tests is safe; the DDA state after the loop is
               bit-identical to N single steps (same floats, same order), so
               travelled/tx/ty/tz/cell/face match the unskipped walk exactly
               � no division, no floor, no plane jump, 0px by construction.
               The outer bounds/chunk/index handling below runs unchanged.
               Adoption invalidates ent_valid and refreshes the occupancy
               cache (a simulated landing can sit in another section). */
#ifdef MINENANO_TESTING
            if (lod_stats_enabled) ++lod_stats.colrange_pool;
#endif
            /* Stale-view guard: an entry jump in this same iteration may
               have landed in a new chunk while view/chunk_x still track the
               old one (outer re-resolve runs at the bottom). Never read the
               old column's band for the new chunk's (x,z). */
            if ((x >> 4) == chunk_x && (z >> 4) == chunk_z && world_in_x(x) && y >= 0 && y < WORLD_HEIGHT && world_in_z(z)) {
                const int cur_idx = ((z & 15) * 16) + (x & 15);
                const int cur_min = (int)view.col_min[cur_idx];
                const int cur_max = (int)view.col_max[cur_idx];
                const int cur_empty = cur_min > cur_max;
                const int cur_outside =
                    cur_empty || y < cur_min || y > cur_max;
                if (cur_outside) {
#ifdef MINENANO_TESTING
                    if (lod_stats_enabled) ++lod_stats.colrange_hits;
#endif
                    const int csx0 = x & ~15, csy0 = y & ~15,
                              csz0 = z & ~15;
                    int nx = x, ny = y, nz = z;
                    float ntx = tx, nty = ty, ntz = tz, ntrav = travelled;
                    int naxis = entered_axis, nstep = entered_step;
                    int simmed = 0;
                    for (int vi = 0; vi < 64; ++vi) {
                        /* One DDA step, identical to the single-cell path. */
                        if (ntx < nty && ntx < ntz) {
                            ntrav = ntx;
                            nx += sx;
                            ntx += ddx;
                            naxis = 0;
                            nstep = sx;
                        } else if (nty < ntz) {
                            ntrav = nty;
                            ny += sy;
                            nty += ddy;
                            naxis = 1;
                            nstep = sy;
                        } else {
                            ntrav = ntz;
                            nz += sz;
                            ntz += ddz;
                            naxis = 2;
                            nstep = sz;
                        }
                        ++simmed;
                        /* Stop at the first cell needing inspection. Order:
                           bounds first (no tables outside), then chunk change
                           (next column needs a re-resolve � never read its
                           band from this view), then section exit, then the
                           landing cell's own certificate. */
                        if (!world_in_x(nx) || ny < 0 ||
                            ny >= WORLD_HEIGHT || !world_in_z(nz))
                            break;
                        if ((nx >> 4) != chunk_x || (nz >> 4) != chunk_z)
                            break;
                        if (nx < csx0 || nx >= csx0 + 16 || ny < csy0 ||
                            ny >= csy0 + 16 || nz < csz0 || nz >= csz0 + 16)
                            break;
                        {
                            const int nidx = ((nz & 15) * 16) + (nx & 15);
                            const int nmin = (int)view.col_min[nidx];
                            const int nmax = (int)view.col_max[nidx];
                            const int nempty = nmin > nmax;
                            if (!nempty && ny >= nmin && ny <= nmax) break;
                        }
                    }
                    if (simmed > 1) {
                        x = nx;
                        y = ny;
                        z = nz;
                        tx = ntx;
                        ty = nty;
                        tz = ntz;
                        travelled = ntrav;
                        entered_axis = naxis;
                        entered_step = nstep;
#ifdef MINENANO_TESTING
                        if (lod_stats_enabled) {
                            ++lod_stats.colrange_skips;
                            lod_stats.colrange_cells_saved +=
                                (uint64_t)(simmed - 1);
                            lod_stats.colrange_len_total +=
                                (uint64_t)simmed;
                            if ((uint32_t)simmed >
                                lod_stats.colrange_len_max)
                                lod_stats.colrange_len_max =
                                    (uint32_t)simmed;
                            lod_stats.colrange_len_hist[simmed >= 64
                                                            ? 64
                                                            : simmed]++;
                        }
                        branch = "colrange";
#endif
                        jumped = 1;
                        ent_valid = 0;
                        OCC_REFRESH();
                    }
#ifdef MINENANO_TESTING
                    /* DDA reprofile: runs of exactly 1 fall through to the
                       single-cell path by design (no adoption, no state
                       churn). Counting them sizes the tail the skip leaves. */
                    else if (lod_stats_enabled) ++lod_stats.colrange_singles;
#endif
                    /* simmed==1: intentionally no adoption. The single step
                       falls through to the single-cell path below (identical
                       DDA, preserved ent_valid/OCC), so a 1-cell run costs
                       nothing extra and cannot perturb the entry/occupancy
                       state. Adopting it (like vsim does) would force an
                       entry re-test + OCC refresh on every touching step. */
                }
            }
        } else if (0 && lod0_vertical_skip_enabled &&
                   view.section_min != NULL && view.section_max != NULL) {
            /* DIVISION PROTOTYPE DISABLED (1px texel-boundary flip in water:
               exit_t/plane_t via origin division differs by 1 ulp from the
               stepwise accumulation, flipping atlas texel 6->7 at frac
               0.4375). Kept for the record; the bit-exact simulation above
               is the tested path.
               RE-ENABLING THIS REQUIRES BOOKKEEPING: the whole block is dead
               behind `0 &&`, and none of its four adoption sites (the
               `jumped = 1` lines below) invalidates `ent_valid` or refreshes
               the occupancy cache. A stale occupancy flag is not a slow frame
               but a hole in the image, so each adoption must set
               `ent_valid = 0;` and call OCC_REFRESH() like the two live
               vertical-skip adoptions above do. */
            /* Vertical empty-band skip (FASE vertical skip).
               Safety proof: section_min/max are the global extremes over ALL
               X/Z of this 16^3 section (world.c, conservative: expanded on
               placement, never shrunk on removal). Hence:
                 y > global_max  =>  every cell (x',y',z') with y' > max in
                                      this section is air, for ANY x'/z';
                 y < global_min  =>  every cell below min is air.
               The ray is 3D, so the jump target is min(section_exit_t,
               y_plane_t):
                 - level/ascending above max, or level/descending below min:
                   the whole rest of the section passage is empty -> section
                   exit (same arithmetic as the section skip);
                 - descending above max: plane y=gmax+1 (entry to the max
                   cell) vs section exit;
                 - ascending below min: plane y=gmin vs section exit.
               Tie guard: a ray grazing two faces (or the Y plane and a
               section face) within 1e-4 picks its entry face by ulps, and the
               jump's division-based t differs from the stepwise accumulation
               by ulps (the pre-existing 1px section-skip divergence). Near
               ties fall back to the one-cell step, which always moves and
               keeps the walk bit-identical. Far ties jump, which is the
               common case and where the gain lives. */
#ifdef MINENANO_TESTING
            if (lod_stats_enabled) ++lod_stats.vertical_pool;
#endif
            const int sec = y >> 4;
            if (sec >= 0 && sec < WORLD_SECTIONS_PER_COLUMN) {
                const int is_empty =
                    view.section_empty != NULL && view.section_empty[sec] != 0;
                if (is_empty) {
                    /* Isolated mode (section skip off): same exit jump the
                       section skip would have taken. In B mode (both on) this
                       branch never fires (empty sections go via `skipping`). */
                    const int sec_x = x & ~15, sec_y = y & ~15,
                              sec_z = z & ~15;
                    float bx = 1.0e30f, by = 1.0e30f, bz = 1.0e30f;
                    if (rx > 0.0f) bx = ((float)(sec_x + 16) - px) / rx;
                    else if (rx < 0.0f) bx = ((float)sec_x - px) / rx;
                    if (ry > 0.0f) by = ((float)(sec_y + 16) - py) / ry;
                    else if (ry < 0.0f) by = ((float)sec_y - py) / ry;
                    if (rz > 0.0f) bz = ((float)(sec_z + 16) - pz) / rz;
                    else if (rz < 0.0f) bz = ((float)sec_z - pz) / rz;
                    int axis;
                    if (bx < by && bx < bz) axis = 0;
                    else if (by < bz) axis = 1;
                    else axis = 2;
                    const float exit_t =
                        axis == 0 ? bx : (axis == 1 ? by : bz);
                    const float second =
                        axis == 0 ? (by < bz ? by : bz)
                                  : (axis == 1 ? (bx < bz ? bx : bz)
                                               : (bx < by ? bx : by));
                    if (exit_t > travelled && (second - exit_t) > 1.0e-4f) {
                        travelled = exit_t;
                        if (axis == 0) {
                            x = rx > 0.0f ? sec_x + 16 : sec_x - 1;
                            y = minenano_floorf(py + ry * travelled);
                            z = minenano_floorf(pz + rz * travelled);
                        } else if (axis == 1) {
                            y = ry > 0.0f ? sec_y + 16 : sec_y - 1;
                            x = minenano_floorf(px + rx * travelled);
                            z = minenano_floorf(pz + rz * travelled);
                        } else {
                            z = rz > 0.0f ? sec_z + 16 : sec_z - 1;
                            x = minenano_floorf(px + rx * travelled);
                            y = minenano_floorf(py + ry * travelled);
                        }
                        entered_axis = axis;
                        entered_step =
                            axis == 0 ? sx : (axis == 1 ? sy : sz);
                        tx = rx < 0.0f ? (px - (float)x) * ddx
                                       : ((float)x + 1.0f - px) * ddx;
                        ty = ry < 0.0f ? (py - (float)y) * ddy
                                       : ((float)y + 1.0f - py) * ddy;
                        tz = rz < 0.0f ? (pz - (float)z) * ddz
                                       : ((float)z + 1.0f - pz) * ddz;
#ifdef MINENANO_TESTING
                        if (lod_stats_enabled) ++lod_stats.vertical_skips;
                        branch = "vskip-empty";
#endif
                        jumped = 1;
                    }
                } else {
                    const int sec_base = sec * 16;
                    const int gmin =
                        sec_base + (int)view.section_min[sec];
                    const int gmax =
                        sec_base + (int)view.section_max[sec];
                    if (y > gmax || y < gmin) {
#ifdef MINENANO_TESTING
                        if (lod_stats_enabled) ++lod_stats.vertical_hits;
#endif
                        const int sec_x = x & ~15, sec_y = y & ~15,
                                  sec_z = z & ~15;
                        float bx = 1.0e30f, by = 1.0e30f, bz = 1.0e30f;
                        if (rx > 0.0f) bx = ((float)(sec_x + 16) - px) / rx;
                        else if (rx < 0.0f) bx = ((float)sec_x - px) / rx;
                        if (ry > 0.0f) by = ((float)(sec_y + 16) - py) / ry;
                        else if (ry < 0.0f) by = ((float)sec_y - py) / ry;
                        if (rz > 0.0f) bz = ((float)(sec_z + 16) - pz) / rz;
                        else if (rz < 0.0f) bz = ((float)sec_z - pz) / rz;
                        int exit_axis;
                        if (bx < by && bx < bz) exit_axis = 0;
                        else if (by < bz) exit_axis = 1;
                        else exit_axis = 2;
                        const float exit_t = exit_axis == 0
                                                 ? bx
                                                 : (exit_axis == 1 ? by : bz);
                        const float exit_second =
                            exit_axis == 0
                                ? (by < bz ? by : bz)
                                : (exit_axis == 1 ? (bx < bz ? bx : bz)
                                                  : (bx < by ? bx : by));
                        const int above = y > gmax;
                        /* Whole rest empty: level, or climbing away above,
                           or sinking away below. */
                        const int whole =
                            above ? (ry >= 0.0f) : (ry <= 0.0f);
                        if (whole) {
                            if (exit_t > travelled &&
                                (exit_second - exit_t) > 1.0e-4f) {
                                travelled = exit_t;
                                if (exit_axis == 0) {
                                    x = rx > 0.0f ? sec_x + 16 : sec_x - 1;
                                    y = minenano_floorf(py + ry * travelled);
                                    z = minenano_floorf(pz + rz * travelled);
                                } else if (exit_axis == 1) {
                                    y = ry > 0.0f ? sec_y + 16 : sec_y - 1;
                                    x = minenano_floorf(px + rx * travelled);
                                    z = minenano_floorf(pz + rz * travelled);
                                } else {
                                    z = rz > 0.0f ? sec_z + 16 : sec_z - 1;
                                    x = minenano_floorf(px + rx * travelled);
                                    y = minenano_floorf(py + ry * travelled);
                                }
                                entered_axis = exit_axis;
                                entered_step = exit_axis == 0
                                                   ? sx
                                                   : (exit_axis == 1 ? sy
                                                                     : sz);
                                tx = rx < 0.0f ? (px - (float)x) * ddx
                                               : ((float)x + 1.0f - px) * ddx;
                                ty = ry < 0.0f ? (py - (float)y) * ddy
                                               : ((float)y + 1.0f - py) * ddy;
                                tz = rz < 0.0f ? (pz - (float)z) * ddz
                                               : ((float)z + 1.0f - pz) * ddz;
#ifdef MINENANO_TESTING
                                if (lod_stats_enabled)
                                    ++lod_stats.vertical_skips;
                                branch = "vskip-exit";
#endif
                                jumped = 1;
                            }
                        } else {
                            /* Descending toward max, or ascending toward min:
                               plane vs section exit, nearer wins. */
                            float plane_t = 1.0e30f;
                            int plane_y = y;
                            if (above) {
                                /* ry < 0 here. */
                                plane_t = ((float)(gmax + 1) - py) / ry;
                                plane_y = gmax;
                            } else {
                                /* ry > 0 here. */
                                plane_t = ((float)gmin - py) / ry;
                                plane_y = gmin;
                            }
                            if (plane_t > travelled && exit_t > travelled) {
                                const float gap =
                                    exit_t < plane_t
                                        ? plane_t - exit_t
                                        : exit_t - plane_t;
                                if (gap > 1.0e-4f) {
                                    if (plane_t < exit_t) {
                                        const int nx = minenano_floorf(
                                            px + rx * plane_t);
                                        const int nz = minenano_floorf(
                                            pz + rz * plane_t);
                                        if (nx >= sec_x && nx < sec_x + 16 &&
                                            nz >= sec_z && nz < sec_z + 16) {
                                            travelled = plane_t;
                                            x = nx;
                                            y = plane_y;
                                            z = nz;
                                            entered_axis = 1;
                                            entered_step = sy;
                                            tx = rx < 0.0f
                                                     ? (px - (float)x) * ddx
                                                     : ((float)x + 1.0f - px) *
                                                           ddx;
                                            ty = ry < 0.0f
                                                     ? (py - (float)y) * ddy
                                                     : ((float)y + 1.0f - py) *
                                                           ddy;
                                            tz = rz < 0.0f
                                                     ? (pz - (float)z) * ddz
                                                     : ((float)z + 1.0f - pz) *
                                                           ddz;
#ifdef MINENANO_TESTING
                                            if (lod_stats_enabled)
                                                ++lod_stats.vertical_skips;
                                            branch = "vskip-plane";
#endif
                                            jumped = 1;
                                        }
                                    } else if ((exit_second - exit_t) >
                                               1.0e-4f) {
                                        travelled = exit_t;
                                        if (exit_axis == 0) {
                                            x = rx > 0.0f ? sec_x + 16
                                                          : sec_x - 1;
                                            y = minenano_floorf(py +
                                                                ry *
                                                                    travelled);
                                            z = minenano_floorf(pz +
                                                                rz *
                                                                    travelled);
                                        } else if (exit_axis == 1) {
                                            y = ry > 0.0f ? sec_y + 16
                                                          : sec_y - 1;
                                            x = minenano_floorf(px +
                                                                rx *
                                                                    travelled);
                                            z = minenano_floorf(pz +
                                                                rz *
                                                                    travelled);
                                        } else {
                                            z = rz > 0.0f ? sec_z + 16
                                                          : sec_z - 1;
                                            x = minenano_floorf(px +
                                                                rx *
                                                                    travelled);
                                            y = minenano_floorf(py +
                                                                ry *
                                                                    travelled);
                                        }
                                        entered_axis = exit_axis;
                                        entered_step =
                                            exit_axis == 0
                                                ? sx
                                                : (exit_axis == 1 ? sy : sz);
                                        tx = rx < 0.0f
                                                 ? (px - (float)x) * ddx
                                                 : ((float)x + 1.0f - px) *
                                                       ddx;
                                        ty = ry < 0.0f
                                                 ? (py - (float)y) * ddy
                                                 : ((float)y + 1.0f - py) *
                                                       ddy;
                                        tz = rz < 0.0f
                                                 ? (pz - (float)z) * ddz
                                                 : ((float)z + 1.0f - pz) *
                                                       ddz;
#ifdef MINENANO_TESTING
                                        if (lod_stats_enabled)
                                            ++lod_stats.vertical_skips;
                                        branch = "vskip-exit2";
#endif
                                        jumped = 1;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        /* The absolute rebuild is off the hot path only for the plain
           single-axis step inside one chunk column; a jump (three axes at
           once) and a chunk re-resolve (new base pointer) force it below. */
        int rebuild = jumped;
        if (!jumped) {
            if (tx < ty && tx < tz) {
#ifdef MINENANO_TESTING
                branch = "x";
#endif
                travelled = tx; x += sx; tx += ddx;
                entered_axis = 0; entered_step = sx;
            } else if (ty < tz) {
#ifdef MINENANO_TESTING
                branch = "y";
#endif
                travelled = ty; y += sy; ty += ddy;
                entered_axis = 1; entered_step = sy;
                /* Y-section crossing (16-block boundary) starts a new 16^3
                   section traversal: force the one-time entry test. X/Z steps
                   cannot change the Y section, and X/Z-section changes ride
                   on the chunk check below (section X/Z == chunk). One
                   mask+compare, Y steps only. */
                if (((y & 15) == 0 && sy > 0) ||
                    ((y & 15) == 15 && sy < 0)) {
                    ent_valid = 0;
                    /* y>>4 changed, and a Y step is the only ordinary step
                       that can move the walk into another section. */
                    OCC_REFRESH();
                }
            } else {
#ifdef MINENANO_TESTING
                branch = "z";
#endif
                travelled = tz; z += sz; tz += ddz;
                entered_axis = 2; entered_step = sz;
            }
            /* One cell along x, one row along z, one layer along y. The
               subtraction wraps in size_t and lands on the right cell for a
               negative step; the index is never read once the bounds test
               below ends the ray. */
            if (index_incremental_enabled)
                index += entered_axis == 0
                             ? (size_t)sx
                             : (entered_axis == 1 ? (size_t)(sy * 256)
                                                  : (size_t)(sz * 16));
        }
#ifdef MINENANO_TESTING
        if (tracing) {
            --trace_left;
            fprintf(stderr,
                    "  step %-3d t %.4f -> %.4f  cell (%d,%d,%d)->(%d,%d,%d)"
                    "  sec (%d,%d,%d)  branch=%s  tmax=(%.3f,%.3f,%.3f)%s\n",
                    step, prev_t, travelled, prev_x, prev_y, prev_z, x, y, z,
                    x & ~15, y & ~15, z & ~15, branch, tx, ty, tz,
                    travelled < prev_t ? "  !! BACKWARDS"
                                       : (travelled == prev_t ? "  !! STALLED"
                                                              : ""));
        }
#endif
        if (!world_in_x(x) || y < 0 || y >= WORLD_HEIGHT ||
            !world_in_z(z)) {
            LOD_STAT_RAY(miss_world);
            LOD_STAT_STEPS(step + 1);
            *block = BLOCK_AIR;
            return 0;
        }
        const int new_chunk_x = x >> 4, new_chunk_z = z >> 4;
        if (new_chunk_x != chunk_x || new_chunk_z != chunk_z) {
            chunk_x = new_chunk_x;
            chunk_z = new_chunk_z;
            /* New column == new X/Z section (16x16 X/Z == chunk): the next
               voxel starts a new section traversal. Reuses this flag, zero
               extra detection cost. */
            ent_valid = 0;
            LOD_STAT_WORLD_LOOKUP();
            if (world_resolve_column(game->world, chunk_x, chunk_z, &view) !=
                WORLD_ACCESS_OK) {
                /* Walked out of the detailed window: hand the ray to LOD1
                   from this exact cell rather than stopping in haze. */
                LOD_STAT_STEPS(step + 1);
                return handoff_distant(game, rx, ry, rz, pass_water, travelled,
                                       entered_axis, entered_step, x, y, z,
                                       landing, block, face_axis, face_step,
                                       distance, hit_bx, hit_by, hit_bz);
            }
            blocks = view.blocks;
            /* The cached flag belonged to the previous column's occupancy
               table, so the refresh has to follow the resolve � which is why
               it is not next to the `ent_valid = 0` above. */
            OCC_REFRESH();
            rebuild = 1;
        }
        if (rebuild || !index_incremental_enabled)
            index = (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                    (size_t)(x & 15) +
                    (size_t)(y >> 4) * (size_t)WORLD_SECTION_BLOCKS;
    }
#undef OCC_REFRESH
    LOD_STAT_RAY(miss_budget);
    LOD_STAT_STEPS(step_budget);
#ifdef MINENANO_TESTING
    lod_stats.budget_x = x;
    lod_stats.budget_y = y;
    lod_stats.budget_z = z;
#endif
    *block = BLOCK_AIR;
    return 0;
}

/* Timing wrapper: the body above has several exits, and a single funnel keeps
   the per-stage wall-clock honest without touching the hot path's structure.
   In a release build both macros are empty and the compiler removes it. */
static int cast(const Game *game, float rx, float ry, float rz, int pass_water,
                CastLanding *landing, uint8_t *block, int *face_axis,
                int *face_step, float *distance, int *hit_bx, int *hit_by,
                int *hit_bz) {
    PROF_ENTER_CAST();
    const int result = cast_impl(game, rx, ry, rz, pass_water, NULL, landing,
                                 block, face_axis, face_step, distance, hit_bx,
                                 hit_by, hit_bz);
    PROF_LEAVE_CAST();
    return result;
}

/* Continue a ray from where a detailed cast stopped, at no cost for the cells
   already walked. Only the water re-cast does this: every other caller wants a
   fresh ray from the camera, and a distant-level landing has no detailed cell
   to resume from. pass_water is fixed for the same reason � the whole point of
   the continuation is to look past the water surface the primary stopped on. */
static int cast_resume(const Game *game, float rx, float ry, float rz,
                       const CastLanding *start, uint8_t *block,
                       int *face_axis, int *face_step, float *distance,
                       int *hit_bx, int *hit_by, int *hit_bz) {
    PROF_ENTER_CAST();
    const int result = cast_impl(game, rx, ry, rz, 1, start, NULL, block,
                                 face_axis, face_step, distance, hit_bx, hit_by,
                                 hit_bz);
    PROF_LEAVE_CAST();
    return result;
}

/* Shade one solid hit: face light, cheap AO, fog, texture with mining cracks
   Beta 1.7.3 fidelity helpers (wave 2, renderer-only). */
static Color wool_color_for(uint8_t meta) {
    /* Classic Beta 16 wool/dye palette, indexed by meta & 0xF. White (0) is
       the flat white the untextured path already used, so distant white wool
       is unchanged. */
    static const Color table[16] = {
        {222, 222, 222}, {219, 125, 62}, {180, 81, 189}, {107, 138, 201},
        {177, 166, 39}, {65, 174, 56}, {208, 132, 153}, {64, 64, 64},
        {154, 161, 161}, {46, 110, 137}, {126, 61, 181}, {46, 56, 141},
        {79, 50, 31}, {53, 70, 27}, {150, 52, 48}, {25, 22, 22}
    };
    return table[meta & 0xFu];
}

/* Void fog: darken toward black below y=16, quadratic. Returns 0..1 weight
   toward black. y>=16 => 0 (no change). */
static float void_factor(int y) {
    if (y >= 16) return 0.0f;
    if (y < 0) y = 0;
    const float t = (16.0f - (float)y) / 16.0f;
    return t * t;
}

/* Animated UV scroll for water/lava/fire/portal, indexed by game->anim_time
   quantized (never a frame counter, so two draws at the same anim_time are
   bit-identical as the gates require). At anim_time==0 the offset is 0, so
   frozen harnesses (memset 0) render the pre-animation frame exactly. */
static int anim_uv_offset(const Game *game, uint8_t id) {
    const float t = game ? game->anim_time : 0.0f;
    if (!(t > 0.0f) && !(t < 0.0f)) return 0;
    float rate = 0.0f;
    if (id == BLOCK_WATER || id == BLOCK_FLOWING_WATER) rate = 2.0f;
    else if (id == BLOCK_FLOWING_LAVA || id == BLOCK_STATIONARY_LAVA) rate = 1.0f;
    else if (id == BLOCK_FIRE) rate = 4.0f;
    else if (id == BLOCK_NETHER_PORTAL) rate = 1.5f;
    else return 0;
    /* Quantize to whole texels; wrap to 0..15. Negative time floors toward
       zero via truncation guard: anim_time never goes negative in play. */
    const int q = (int)(t * rate);
    int o = q % TILE_SIZE;
    if (o < 0) o += TILE_SIZE;
    return o;
}

/* Fence connectivity: centre post always, X bar only with fence at +-X,
   Z bar only with fence at +-Z. 2-4 world reads, only on fence hits. */
static int fence_filter_boxes(const Game *game, int bx, int by, int bz,
                              ShapeBox *boxes, int n) {
    if (n <= 1) return n;
    if (!game || !game->world) return 1;
    /* Short-circuit per axis: + side first, - side only if + misses.
       Isolated post => 4 reads; connected on both + sides => 2 reads. */
    uint8_t nb = 0;
    int has_x = 0, has_z = 0;
    if (world_get_block(game->world, bx + 1, by, bz, &nb) == WORLD_ACCESS_OK &&
        nb == BLOCK_FENCE) {
        has_x = 1;
    } else if (world_get_block(game->world, bx - 1, by, bz, &nb) ==
                   WORLD_ACCESS_OK &&
               nb == BLOCK_FENCE) {
        has_x = 1;
    }
    if (world_get_block(game->world, bx, by, bz + 1, &nb) == WORLD_ACCESS_OK &&
        nb == BLOCK_FENCE) {
        has_z = 1;
    } else if (world_get_block(game->world, bx, by, bz - 1, &nb) ==
                   WORLD_ACCESS_OK &&
               nb == BLOCK_FENCE) {
        has_z = 1;
    }
    /* boxes[0]=post, [1]=X bar, [2]=Z bar per shapes.c. Compact in place. */
    int out = 1;
    if (has_x && n >= 2) boxes[out++] = boxes[1];
    if (has_z && n >= 3) boxes[out++] = boxes[2];
    /* If neither bar connects, post only. If only one connects, post+that. */
    if (!has_x && !has_z) return 1;
    if (has_x && has_z) return n >= 3 ? 3 : n;
    return 2;
}
/* Shade one solid hit: face light, cheap AO, fog, texture with mining cracks
   and the target outline. `distance` is measured from the camera origin. */
/* Biome-border tint blending. DEFAULT ON (adopted provisionally in the
   exploration pass: interiors byte-identical with it on/off, borders blend
   over a plus-shaped �2 sample). The setter exists for the A/B that proves
   the fast path and measures the border cost. The game never calls this. */
static int biome_blend_enabled = 1;

void voxel_renderer_set_biome_blend(int enabled) {
    biome_blend_enabled = enabled != 0;
}

/* One biome read. `world_get_biome` resolves the column � bounds, slot,
   READY state, coordinate match � and then reads ONE byte of the same mask the
   view points at, so reading the view directly is the same byte under the same
   guard, and the guard is exactly the case where that resolve would have
   succeeded. Returns 0 without writing `out` when the cell is not in the view
   and the accessor refuses, which is what keeps the caller's own fallback (the
   centre's biome for a neighbour, plains for the centre) intact.
   The hit's own column is always the view (shade_hit resolved it for the same
   coordinates), so the centre never resolves; the four +/-2 neighbours resolve
   only when they cross a chunk border. */
static int biome_read(const Game *game, const WorldColumnView *view,
                      int resident, int x, int z, uint8_t *out) {
    if (column_reuse_enabled && resident && view != NULL &&
        (x >> 4) == view->chunk_x && (z >> 4) == view->chunk_z) {
        LOD_STAT_RAY(colreuse_biome);
        *out = view->biome[(z & 15) * WORLD_CHUNK_SIZE + (x & 15)];
        return 1;
    }
    if (resident && game->world) LOD_STAT_WORLD_LOOKUP();
    if (resident && game->world &&
        world_get_biome(game->world, x, z, out) == WORLD_ACCESS_OK)
        return 1;
    return 0;
}

/* Biome tint for grass and leaves only. Reads the column's cached biome mask
   with an O(1) lookup; no noise runs in the per-pixel loop. `resident` says
   the hit is inside the detailed window: when it is not (the LOD1 horizon)
   there is no mask to read and the answer is the plains tint, which is what
   the accessor would have fallen back to � so the lookup is skipped rather
   than repeated.
   Border blending: hard one-column biome borders paint a visible tint line
   across meadows. A plus-shaped sample (�2 blocks) averages the tint where
   neighbours disagree; interiors take a fast path with exactly the old
   single lookup, so flatland pays nothing. Unloaded/outside neighbours
   read as the centre column (never the plains default), so window borders
   do not smear inward. Pure function of resident world state. */
static uint32_t biome_tint(const Game *game, const WorldColumnView *hit_view,
                           int resident, uint8_t id, int bx, int bz) {
    const int is_leaf = id == BLOCK_LEAVES || id == BLOCK_BIRCH_LEAVES ||
                        id == BLOCK_SPRUCE_LEAVES;
    if (id != BLOCK_GRASS && !is_leaf) return 0u;
    uint8_t biome = (uint8_t)BIOME_PLAINS;
    (void)biome_read(game, hit_view, resident, bx, bz, &biome);
    if (!resident || !game->world) {
        return is_leaf ? worldgen_leaf_tint(biome)
                       : worldgen_grass_tint(biome);
    }
    if (!biome_blend_enabled) {
        return is_leaf ? worldgen_leaf_tint(biome)
                       : worldgen_grass_tint(biome);
    }
    uint8_t n[4];
    static const int DX[4] = {2, -2, 0, 0};
    static const int DZ[4] = {0, 0, 2, -2};
    int blended = 0;
    for (int i = 0; i < 4; ++i) {
        n[i] = biome;
        (void)biome_read(game, hit_view, resident, bx + DX[i], bz + DZ[i],
                         &n[i]);
        if (n[i] != biome) blended = 1;
    }
    if (!blended) {
        return is_leaf ? worldgen_leaf_tint(biome)
                       : worldgen_grass_tint(biome);
    }
    LOD_STAT_RAY(sh_blend);
    /* Average the packed tints (centre counts twice: the pixel's own column
       wins ties and single-column enclaves keep their colour). */
    unsigned r = 0, g = 0, b = 0;
    for (int i = 0; i < 4; ++i) {
        const uint32_t t = is_leaf ? worldgen_leaf_tint(n[i])
                                   : worldgen_grass_tint(n[i]);
        r += (t >> 16) & 0xffu;
        g += (t >> 8) & 0xffu;
        b += t & 0xffu;
    }
    {
        const uint32_t t = is_leaf ? worldgen_leaf_tint(biome)
                                   : worldgen_grass_tint(biome);
        r += 2 * ((t >> 16) & 0xffu);
        g += 2 * ((t >> 8) & 0xffu);
        b += 2 * (t & 0xffu);
    }
    r /= 6;
    g /= 6;
    b /= 6;
    return (r << 16) | (g << 8) | b;
}

/* Functional lighting, per face: the level of the cell the ray came through.
   Sampling the space in front of the face (not the solid cell itself) is what
   makes a wall seen from a lit room lit, and the same wall seen from inside
   solid rock black. Returns -1 when lighting is off or the cell is not
   resident, which the caller reads as "flat ambient, as before". */
static int face_light_level(const Game *game, const WorldColumnView *view,
                            int resident, int axis, int step, int bx, int by,
                            int bz) {
    if (!game->world || !world_lighting_enabled(game->world)) return -1;
    int px = bx, py = by, pz = bz;
    if (axis == 0) px -= step;
    else if (axis == 1) py -= step;
    else pz -= step;
    if (py < 0 || py >= WORLD_HEIGHT) return -1;
    if (resident && view && view->light && (px >> 4) == view->chunk_x &&
        (pz >> 4) == view->chunk_z) {
        const size_t index = (size_t)(py & 15) * 256 +
                             (size_t)(pz & 15) * 16 + (size_t)(px & 15) +
                             (size_t)(py >> 4) * (size_t)WORLD_SECTION_BLOCKS;
        return (int)view->light[index];
    }
    uint8_t value = 0;
    if (world_get_light(game->world, px, py, pz, &value) != WORLD_ACCESS_OK)
        return -1;
    return (int)value;
}

/* How much of a face's own brightness survives the light level in front of
   it. Sky light and block light are separate sources combined with a max,
   not a multiply: a torch is absolute (it lights a cave at noon and at
   midnight alike), while daylight only counts where the sky reaches and
   never drops to zero, so a night surface stays walkable on a 240x240
   panel. The old single-scale form multiplied everything by the night
   ambient, which flattened a torch-lit wall to 40% grey at midnight. */
#define LIGHT_AMBIENT_MIN 0.10f
/* Moonlight readability: the level scale clamped here only when daylight is
   below it (night and deep twilight), so noon/sunrise/sunset frames cannot
   move. 0.26 left night terrain near-black on the handheld; 0.32 keeps it
   clearly night while restoring shape readability. */
#define LIGHT_NIGHT_FLOOR 0.32f

static float sky_light_scale(int sky, float daylight) {
    if (daylight < LIGHT_NIGHT_FLOOR) daylight = LIGHT_NIGHT_FLOOR;
    const float sky_lit =
        (float)sky * (1.0f / 15.0f) * daylight;
    return LIGHT_AMBIENT_MIN + (1.0f - LIGHT_AMBIENT_MIN) * sky_lit;
}

static float block_light_scale(int block) {
    const float glow = (float)block * (1.0f / 15.0f);
    return LIGHT_AMBIENT_MIN + (1.0f - LIGHT_AMBIENT_MIN) * glow;
}

/* Shifts a sampled colour toward the biome tint without losing texture
   detail: a fixed-weight blend, no division-heavy per-channel scaling.

   This is the path for a face that has no texels to preserve � the flat
   material colour an untextured distant face is drawn in. Everything whose
   atlas detail is neutral takes tint_neutral instead. */
static Color apply_tint(Color base, uint32_t tint) {
    const int w = 96;   /* 0..255 blend weight toward the tint. */
    const int tr = (int)((tint >> 16) & 0xffu);
    const int tg = (int)((tint >> 8) & 0xffu);
    const int tb = (int)(tint & 0xffu);
    Color out;
    out.r = (uint8_t)(((int)base.r * (255 - w) + tr * w) / 255);
    out.g = (uint8_t)(((int)base.g * (255 - w) + tg * w) / 255);
    out.b = (uint8_t)(((int)base.b * (255 - w) + tb * w) / 255);
    return out;
}

/* Which texels a biome tint is allowed to touch. Leaves wear it everywhere;
grass wears it on its top face and on the overhang of its side faces, and
nowhere else � a grass block's side was ordinary dirt with a grass overlay, and
the soil under the fringe never took the biome's colour. The overhang's shape is
the atlas's own (GRASS_FRINGE_TILE), not a second copy of it here. A face far
enough away to be untextured has no texels to ask about, so it is tinted whole,
which is what keeps the distant hills green instead of brown. */
static int tint_covers(uint8_t id, int axis, int step, int tx, int ty,
                       int textured) {
    if (id != BLOCK_GRASS) return 1;
    if (axis == 1) return step < 0;   /* the top face, and only the top */
    if (!textured) return 1;
    return atlas_alpha(GRASS_FRINGE_TILE, tx, ty) >= 128;
}

static uint32_t shade_hit(const Game *game, const VoxelSkyFrame *sky,
                          int use_texture, uint8_t id, int face_axis,
                          int face_step, float distance, int hit_bx, int hit_by,
                          int hit_bz, float rx, float ry, float rz) {
#ifdef MINENANO_TESTING
    if (id == BLOCK_UNLOADED &&
        unloaded_diagnostic_mode == VOXEL_UNLOADED_DIAG_MAGENTA)
        return 0xFF00FFu;
#endif
    /* SHADE_REST profile classes (counts only; colours untouched). */
    if (id == BLOCK_UNLOADED) LOD_STAT_RAY(sh_haze);
    else if (block_is_water(id)) LOD_STAT_RAY(sh_water);
    else if (use_texture && distance < ray_lod_distance) LOD_STAT_RAY(sh_tex);
    else LOD_STAT_RAY(sh_flat);
    if (distance <= 24.0f) LOD_STAT_RAY(sh_near);
    else LOD_STAT_RAY(sh_far);
#ifdef MINENANO_TESTING
    if (lod_stats_enabled && shade_detail_active) ++lod_stats.sh_detail_n;
#endif
    /* A4: fog-saturated early-out. shade(base,light,1,fog)==fog for every
       base/light (and haze with haze==1 likewise), so AO/tint/fetch cannot
       change the pixel. Skips resolve/AO/light/tint/texture. 0px by
       construction; proven by tests/shade_gate.c. Sky (UNLOADED+ry>0) is not
       fog and must still sample the sky. Void darkens fog below y=16, so it
       applies on top of the fog colour there. */
    {
        const float fog_early = fog_amount(distance);
        if (fog_early >= 1.0f) {
            if (id == BLOCK_UNLOADED && ry > 0.0f) {
                return sky_sample_timed(sky, game->seed, game->x, game->y,
                                        game->z, rx, ry, rz);
            }
            {
                uint32_t fc = sky->fog_color;
                const float vf = void_factor(hit_by);
                if (vf > 0.0f
#ifdef MINENANO_TESTING
                    && (id != BLOCK_UNLOADED ||
                        unloaded_diagnostic_mode !=
                            VOXEL_UNLOADED_DIAG_NO_VOID_DARKENING)
#endif
                ) {
                    int wgt = (int)(vf * 256.0f);
                    if (wgt < 0) wgt = 0;
                    if (wgt > 256) wgt = 256;
                    fc = lerp_rgb(fc, 0x000000u, wgt);
                }
                return fc;
            }
        }
    }
    /* Fixed per-orientation contrast, applied here rather than baked into the
       per-frame table so that nothing about the sky changes: `face_light`
       carries the sun/moon angle and is the only per-frame lighting value the
       world shading reads, and this adds the part that must NOT move with the
       sun. Without it the ambient term is the same number for a top face and
       for an underside that faces nothing � 0.82 at noon � so a block's bottom
       was exactly as bright as an unlit side, and the only thing giving a
       block its shape was where the sun happened to be. At noon the sun term
       also blows the top face past 1.0 (0.82 + 0.34), which `shade()` clamps,
       so the top read as flat white while the sides carried all the texture.

       The ratios are the classic voxel ones, gentled only at the bottom so a
       ceiling does not go to black: top 1.00, north/south 0.84, east/west
       0.68, bottom 0.52. That is a top-to-bottom spread of 1.92x, close to the
       reference 2x, and a side-to-side spread wide enough to read as shape
       rather than as noise. Indexed [axis][face_step + 1], the same way the
       table itself is; `face_step < 0` on the Y axis is the top face (the same
       convention `tint_covers` uses), and a step of 0 � which the DDA does not
       produce � falls in the neutral middle column.

       Cost: one table lookup and one multiply per shaded pixel, from a 3x3
       constant table indexed by the face the DDA already produced. No
       geometry, hit, UV, DDA or sky change.

       BETA173 lighting pass 1. The first set (top 1.00, N-S 0.84, E-W 0.68,
       bottom 0.52) was measured on the gate captures and read flat: at noon
       `face_light` is 1.16 on a top face and 0.82 on every other face, so the
       spread the eye actually receives is top 1.16, N-S 0.689, E-W 0.558,
       bottom 0.426 � only 2.7x from the brightest face to the darkest, and
       that is before the fog blend flattens it further. The era's look needs
       a wider spread than that, and the honest lever is the table, not the
       ambient: the ambient lives in `sky.c` and moving it would move the sky.

       So the top is left exactly where it was � nothing about the sun's
       response, the zenith or the clamp on a bright top face changes � and
       the two side groups and the underside are pulled down around it:
       top 1.00, N-S 0.74, E-W 0.58, bottom 0.42. The factor product becomes
       top 1.16, N-S 0.607, E-W 0.476, bottom 0.344, i.e. 3.4x top to bottom
       instead of 2.7x, with the side-to-side gap widened from 1.24x to 1.28x.
       Caves and interiors darken with the sides, because `sky_light_scale`
       multiplies this factor rather than replacing it, and night contrast
       widens for the same reason. The bottom stops short of the era's
       0.5-of-top on purpose: at this ambient a 0.5 factor would put a midnight
       underside under 4% and lose it entirely.

       What that does to a real frame is measured, not asserted: see
       `tests/lighting_report.c` and docs/BETA173_LIGHTING_PASS.md, where the
       mean luminance received per orientation is reported per pose (sides
       -10..-15%, underside -19%, top bit-identical). */
    static const float face_shade[3][3] = {
        {0.58f, 0.58f, 0.58f},   /* axis 0 (X): both faces are sides */
        {1.00f, 0.74f, 0.42f},   /* axis 1 (Y): -1 top, 0 neutral, +1 bottom */
        {0.74f, 0.74f, 0.74f}    /* axis 2 (Z): both faces are sides */
    };
#ifdef MINENANO_TESTING
    /* The pre-pass-1 set, for the lighting report and the interleaved cost
       A/B only. Shipping never reads this table and never branches here. */
    static const float face_shade_legacy[3][3] = {
        {0.68f, 0.68f, 0.68f},
        {1.00f, 0.84f, 0.52f},
        {0.84f, 0.84f, 0.84f}
    };
    const float factor = (face_shade_pass1_enabled ? face_shade
                                                   : face_shade_legacy)
                             [face_axis][face_step + 1];
#else
    const float factor = face_shade[face_axis][face_step + 1];
#endif
    float light = sky->face_light[face_axis][face_step + 1] * factor;
    if (id == BLOCK_BEDROCK) light *= 0.55f;
    if (id == BLOCK_UNLOADED) light = 1.0f;
    SH_T0();
    /* Resolve the hit's own column once. A hit the detailed walk produced is
       always inside the resident window, so it always resolves; a hit the LOD1
       level produced never does. That one fact decides whether contact shading
       and the biome tint can be consulted at all.
       It also settles a visual bug the captures exposed: probing an aggregated
       distant cell reports every neighbour as UNLOADED, and the probe counts
       UNLOADED as solid, so the whole horizon came out 28% darker than the
       field in front of it � a flat, uniformly dark band with a straight edge,
       which is exactly the "rectangular barrier" the device photo shows. With
       no neighbours to consult, the honest answer is no contact shading, which
       is also what a surface standing in the open has. Measured on the FAR
       relief view, the distant pixels were 47 luminance units below the field
       in front of them before this and within a couple of units after. */
    WorldColumnView hit_view;
    if (game->world) LOD_STAT_WORLD_LOOKUP();
    LOD_STAT_RAY(sh_resolves);
    const int resident =
        game->world != NULL &&
        world_resolve_column(game->world, hit_bx >> 4, hit_bz >> 4, &hit_view) ==
            WORLD_ACCESS_OK;
    if (resident) {
        LOD_STAT_RAY(sh_resident);
        LOD_STAT_RAY(sh_ao);
#ifdef MINENANO_EXP_NO_AO
        /* CYCLE-4 CEILING PROBE (temporary, device measurement only, never
           shipping): AO factor forced to 1. The 4 ao_probes per hit do not
           run; the column resolve above, the light level below, tint and
           texture all run unchanged. Crevices read flat by design. */
#else
        light *= face_ao(game, &hit_view, resident, face_axis, face_step,
                         hit_bx, hit_by, hit_bz);
#endif
    } else {
        LOD_STAT_RAY(sh_distant);
    }
    /* Beta noon-top cap: a sun-facing top reaches 1.16 at full daylight
       (0.82 ambient + 0.34 direct, top factor 1.00) and shade() then clamps
       per channel, so noon sand beached at 254 white and noon water glared
       pale instead of Beta blue. The era's tops sit at ~1.0. Capping the
       sky-driven light here (before both consumers below: the functional
       sky_term, which is light times a <=1 scale, and the direct distant
       path when face_level < 0) calms resident and LOD1 tops together,
       while torch glow (block_term, assigned below and able to exceed 1)
       and night ambient (always < 1) pass through untouched. */
    if (light > 1.0f) light = 1.0f;
    /* Functional lighting: darken by the space the face looks into. One table
       lookup per pixel, and exactly zero per pixel when the setting is off.
       The sky term carries the directional face light (sun by day, moon by
       night); the block term is the torch's own glow, independent of the
       time of day. Whichever source is stronger wins, so a torch-lit wall
       at midnight reads lit instead of drowning in the night ambient. */
    const int face_level =
#ifdef MINENANO_EXP_FLAT_LIGHT
        /* CYCLE-4 CEILING PROBE (temporary, device measurement only, never
           shipping): fixed full skylight, zero block light. The light-array
           read / world_get_light fallback does not run; AO above still runs.
           Torch glow is gone by design. */
        ((15 << WORLD_LIGHT_SKY_SHIFT) | 0);
#else
        face_light_level(game, &hit_view, resident, face_axis, face_step,
                         hit_bx, hit_by, hit_bz);
#endif
    float block_warm = 0.0f;
    if (face_level >= 0) {
        const int sky_lv = (face_level & (int)WORLD_LIGHT_SKY_MASK) >>
            WORLD_LIGHT_SKY_SHIFT;
        const int block_lv = face_level & (int)WORLD_LIGHT_BLOCK_MASK;
        const float sky_term = light * sky_light_scale(sky_lv, sky->daylight);
        const float block_term = block_light_scale(block_lv);
        if (block_term > sky_term) {
            light = block_term;
            /* How torch-like the winning light is: the margin of the win,
               scaled by the emitter strength, so a redstone torch tints less
               than a coal torch and a sun-lit wall not at all. */
            float margin = (block_term - sky_term) * 1.5f;
            if (margin > 1.0f) margin = 1.0f;
            block_warm = margin * (float)block_lv * (1.0f / 15.0f);
        } else {
            light = sky_term;
        }
    }
    SH_TACC(ns_sh_ao);
    float fog = fog_amount(distance);
    Color base;
    int tx = 0, ty = 0;
#ifdef MINENANO_TESTING
    unsigned debug_tile = UINT32_MAX;
    int debug_alpha = 255;
    Color debug_texel = {0, 0, 0};
#endif
    if (id == BLOCK_UNLOADED) {
        /* The ray ran out of data before it ran out of world: the detailed
           window ended, or the distant cache has not reached this cell. What
           stands there is unknown, and the two hypotheses are not equally
           cheap to get wrong.

           ABOVE the horizon the question is "terrain or sky", and the answer
           must be the sky for this ray. A flat fill in the horizon colour is a
           full-width, perfectly straight band where the sky should be a
           gradient: measured on the host over the phase matrix, the old fill
           produced bands 240 px wide and up to 229 (L1, RGB) away from the sky
           behind them, with their top edge exactly at the elevation where
           "climb to the world ceiling" stops fitting inside the data radius.
           Painting the fog colour for every such pixel also contradicts the
           rule the sky is supposed to obey: it must be a function of the ray
           direction, not of where the cache ends. Above the horizon there is
           no seam at the change-over either, because the sky at the horizon IS
           the fog colour, so both branches meet at the same value.

           AT OR BELOW the horizon the question is "terrain or nothing", and
           there the haze stays: a fill in the fog colour reads as distance
           instead of as a hole in the ground. It is faded by the fog law at
           the distance the ray actually reached, so a stop before the fog has
           saturated still shows how far the ray got instead of pretending to
           be at the fog limit. */
        const uint32_t would_be = sky_sample_timed(
            sky, game->seed, game->x, game->y, game->z, rx, ry, rz);
        if (ry > 0.0f) return would_be;
        base.r = (uint8_t)((would_be >> 16) & 0xffu);
        base.g = (uint8_t)((would_be >> 8) & 0xffu);
        base.b = (uint8_t)(would_be & 0xffu);
        float haze = fog_amount(distance);
        SH_T0();
        uint32_t haze_color = shade(base, 1.0f, haze, sky->fog_color);
        SH_TACC(ns_sh_haze);
#ifdef MINENANO_TESTING
        if (lod_stats_enabled && shade_detail_active)
            ++lod_stats.sh_detail_haze;
#endif
        {
            const float vf = void_factor(hit_by);
            if (vf > 0.0f
#ifdef MINENANO_TESTING
                && (id != BLOCK_UNLOADED ||
                    unloaded_diagnostic_mode !=
                        VOXEL_UNLOADED_DIAG_NO_VOID_DARKENING)
#endif
            ) {
                int wgt = (int)(vf * 256.0f);
                if (wgt < 0) wgt = 0;
                if (wgt > 256) wgt = 256;
                haze_color = lerp_rgb(haze_color, 0x000000u, wgt);
            }
        }
        return haze_color;
    }
    const int textured = use_texture && distance < ray_lod_distance;
    if (textured) {
        SH_T0();
#ifdef MINENANO_TESTING
        if (lod_stats_enabled && shade_detail_active)
            ++lod_stats.sh_detail_tex;
#endif
        /* A partial shape's struck face belongs to one box, and the tile has
           to be normalized to that box's own extent: a bottom slab's side
           shows the whole tile compressed into half a block. A full cube is
           the [0,1] box, so the else branch is the same rule. */
        ShapeBox hit_box;
        if (hit_shape_box(game, id, hit_bx, hit_by, hit_bz, face_axis, distance,
                          rx, ry, rz, &hit_box))
            face_uv_box(game, hit_bx, hit_by, hit_bz, face_axis, distance, rx,
                        ry, rz, &hit_box, &tx, &ty);
        else
            face_uv(game, rx, ry, rz, face_axis, distance, &tx, &ty);
        /* Beta water/lava/fire/portal animation: quantized scroll of the UV
           by anim_time (deterministic between draws; 0 at t==0 so frozen
           harnesses are identical). */
        {
            const int aoff = anim_uv_offset(game, id);
            if (aoff != 0) {
                tx += aoff;
                if (tx >= TILE_SIZE) tx -= TILE_SIZE;
                /* Lava/fire scroll vertically too for a rising read. */
                if (id == BLOCK_FLOWING_LAVA ||
                    id == BLOCK_STATIONARY_LAVA || id == BLOCK_FIRE) {
                    ty -= aoff % TILE_SIZE;
                    if (ty < 0) ty += TILE_SIZE;
                }
            }
        }
        const unsigned face_tile = tile_for_block(id, face_axis, face_step);
        base = atlas_sample(face_tile, tx, ty);
#ifdef MINENANO_TESTING
        if (testing_shade_pixel_probe) {
            debug_tile = face_tile;
            debug_alpha = atlas_alpha(face_tile, tx, ty);
            debug_texel = base;
        }
#endif
        /* Progressive mining cracks: one extra atlas lookup on the
           targeted face, blended as a dark overlay. */
        if (game->mining_progress > 0.0f &&
            hit_bx == game->mining_x && hit_by == game->mining_y &&
            hit_bz == game->mining_z && id == game->mining_block) {
            int stage = (int)(game->mining_progress * 10.0f);
            if (stage < 0) stage = 0;
            if (stage > 9) stage = 9;
            const unsigned crack_tile = CRACK_TILE_BASE + (unsigned)stage;
            if (atlas_alpha(crack_tile, tx, ty) >= 128) {
                const Color crack = atlas_sample(crack_tile, tx, ty);
                const int avg = ((int)crack.r + (int)crack.g +
                                 (int)crack.b) / 3;
                base.r = (uint8_t)(((int)base.r * avg) / 255);
                base.g = (uint8_t)(((int)base.g * avg) / 255);
                base.b = (uint8_t)(((int)base.b * avg) / 255);
            }
            LOD_STAT_RAY(sh_crack);
        }
        SH_TACC(ns_sh_tex);
    } else {
        base = block_color(id);
        /* Flat wool below the texture cutoff wears its dye colour directly,
           so distant wool matches the near field. White (meta 0) is the
           existing flat white. */
        if (id == BLOCK_WOOL) {
            uint8_t wmeta = 0;
            if (game->world &&
                world_get_meta(game->world, hit_bx, hit_by, hit_bz, &wmeta) ==
                    WORLD_ACCESS_OK) {
                base = wool_color_for(wmeta);
            }
        }
    }
    /* Textured wool: the tile is a near-white weave, so multiply it by the
       dye colour (same colormap rule as grass/leaves). One meta lookup, only
       on wool hits. */
    if (id == BLOCK_WOOL && textured) {
        uint8_t wmeta = 0;
        if (game->world &&
            world_get_meta(game->world, hit_bx, hit_by, hit_bz, &wmeta) ==
                WORLD_ACCESS_OK) {
            const Color wc = wool_color_for(wmeta);
            const uint32_t wtint =
                ((uint32_t)wc.r << 16) | ((uint32_t)wc.g << 8) | wc.b;
            base = tint_neutral(base, wtint);
        }
    }
    LOD_STAT_RAY(sh_tint_eval);
    SH_T0();
    const uint32_t tint =
        biome_tint(game, &hit_view, resident, id, hit_bx, hit_bz);
    if (tint != 0u && tint_covers(id, face_axis, face_step, tx, ty, textured)) {
        LOD_STAT_RAY(sh_tint_applied);
        /* Textured grass and foliage carry a neutral detail layer and get the
           colormap multiply; an untextured face is a flat material colour with
           nothing to preserve, and blending it is what keeps the distant hills
           the green of their biome instead of the tint of it. */
        base = textured && material_is_neutral(id) ? tint_neutral(base, tint)
                                                   : apply_tint(base, tint);
    }
    SH_TACC(ns_sh_tint);
#ifdef MINENANO_TESTING
    if (lod_stats_enabled && shade_detail_active)
        ++lod_stats.sh_detail_tint;
#endif
    /* Torch warmth: where block light wins, the illumination is a flame and
       reads warmer than daylight. A gentle blue-channel pull (plus a touch
       of green) sells the torch without repainting the texture. */
    if (block_warm > 0.0f) {
        base.g = (uint8_t)((float)base.g * (1.0f - 0.06f * block_warm));
        base.b = (uint8_t)((float)base.b * (1.0f - 0.18f * block_warm));
    }
    SH_T0();
    uint32_t color = shade(base, light, fog, sky->fog_color);
#ifdef MINENANO_TESTING
    const uint32_t debug_pre_void = color;
    float debug_void_factor = 0.0f;
#endif
    /* Target block outline: darken the sampled border pixels. */
    if (game->target_x >= 0 && hit_bx == game->target_x &&
        hit_by == game->target_y && hit_bz == game->target_z && textured &&
        (tx <= 0 || tx >= TILE_SIZE - 1 || ty <= 0 || ty >= TILE_SIZE - 1)) {
        LOD_STAT_RAY(sh_outline);
        color = lerp_rgb(color, OUTLINE, 141);
    }
    /* Void fog: quadratic darkening to black below y=16. Applied last so it
       darkens fog, tint and outline alike. y>=16 is a no-op (0px above). */
    {
        const float vf = void_factor(hit_by);
#ifdef MINENANO_TESTING
        debug_void_factor = vf;
#endif
        if (vf > 0.0f) {
            int wgt = (int)(vf * 256.0f);
            if (wgt < 0) wgt = 0;
            if (wgt > 256) wgt = 256;
            color = lerp_rgb(color, 0x000000u, wgt);
        }
    }
#ifdef MINENANO_TESTING
    if (testing_shade_pixel_probe) {
        (void)fprintf(stderr,
                      "  shade: block=%u world=(%d,%d,%d) face=%d/%d "
                      "textured=%d tile=%u uv=(%d,%d) alpha=%d "
                      "texel=#%02x%02x%02x base=#%02x%02x%02x "
                      "light=%.5f fog=%.5f void=%.5f pre=#%06x final=#%06x\n",
                      (unsigned)id, hit_bx, hit_by, hit_bz, face_axis, face_step,
                      textured, debug_tile, tx, ty, debug_alpha,
                      debug_texel.r, debug_texel.g, debug_texel.b,
                      base.r, base.g, base.b, (double)light, (double)fog,
                      (double)debug_void_factor,
                      (unsigned)(debug_pre_void & 0xFFFFFFu),
                      (unsigned)(color & 0xFFFFFFu));
    }
#endif
    SH_TACC(ns_sh_core);
    return color;
}

static unsigned visual_particle_tile(uint8_t block_id) {
    switch (block_id) {
        case BLOCK_STONE:
        case BLOCK_COBBLESTONE:
        case BLOCK_COAL_ORE:
        case BLOCK_IRON_ORE:
        case BLOCK_GOLD_ORE:
        case BLOCK_DIAMOND_ORE:
            return 0u; /* stone_chip */
        case BLOCK_DIRT:
        case BLOCK_GRASS:
            return 1u; /* dirt_chip */
        case BLOCK_WOOD:
        case BLOCK_PLANKS:
            return 2u; /* wood_chip */
        case BLOCK_LEAVES:
        case BLOCK_BIRCH_LEAVES:
        case BLOCK_SPRUCE_LEAVES:
            return 3u; /* leaf_chip */
        case BLOCK_SAND:
            return 4u; /* sand_grain */
        case BLOCK_GRAVEL:
            return 5u; /* gravel_chip */
        default:
            return UINT32_MAX;
    }
}

/* Projects one cosmetic fragment through the same camera basis as the world,
   casts a single occlusion ray, and stamps a 1-2 px square sampled from the
   source block's tile. Hidden behind geometry, not blended. */
static void draw_break_particles(uint32_t *target, int w, int h,
                                 const Game *game) {
    const float cos_p = cosf(game->pitch);
    const float sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw);
    const float cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p;
    const float fw_y = sin_p;
    const float fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f;
    const float rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f;
    const float up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float half_w = (float)w * 0.5f;
    const float half_h = (float)h * 0.5f;
    /* px per unit of the rt/up basis below — that basis carries the 0.68, so
       the tangent is divided out twice (see MOB_FOV_TAN in mob_model.c). */
    const float focal_w = half_w / (0.68f * 0.68f);
    const float focal_h = half_h / (0.68f * 0.68f);

    for (int i = 0; i < BREAK_PARTICLE_LIMIT; ++i) {
        const BreakParticle *const p = &game->break_particles[i];
        if (!p->alive) continue;
        const float dx = p->x - game->x;
        const float dy = p->y - game->y;
        const float dz = p->z - game->z;
        /* Camera-space depth along the view direction; positive means ahead. */
        const float depth = dx * fw_x + dy * fw_y + dz * fw_z;
        if (depth <= 0.05f || depth > ray_fog_distance) continue;
        const float right = dx * rt_x + dz * rt_z;
        const float up = dx * up_x + dy * up_y + dz * up_z;
        /* Project at the same focal scale as the world ray grid. rt/up carry
           the 0.68 already, so the tangent comes out twice: half_w/0.68 alone
           drew the debris at 0.46 of its true size and pulled it toward the
           frame centre, so chips flew from a point that is not the block being
           mined — the same defect mob_model.c had. */
        const int sx = (int)(half_w + (right / depth) * focal_w);
        const int sy = (int)(half_h - (up / depth) * focal_h);
        if (sx < 0 || sx >= w || sy < 0 || sy >= h) continue;

        /* One visibility ray: hide the fragment when solid geometry is hit
           before reaching the particle distance. */
        const float inv_depth = 1.0f / depth;
        const float rx = dx * inv_depth;
        const float ry = dy * inv_depth;
        const float rz = dz * inv_depth;
        uint8_t occluder;
        int axis = 0, step = 0;
        float distance = 0.0f;
        int bx = 0, by = 0, bz = 0;
        if (cast(game, rx, ry, rz, 1, NULL, &occluder, &axis, &step, &distance,
                 &bx, &by, &bz) &&
            distance < depth - 0.05f)
            continue;

        /* Smoke puffs (BreakParticle.smoke==1): buoyant grey puff rising
           with fade, NOT an atlas sample. Cosmetic only. */
        if (p->smoke) {
            const float life =
                p->age / (p->lifetime > 0.0f ? p->lifetime : 1.0f);
            float lf = life;
            if (lf < 0.0f) lf = 0.0f;
            if (lf > 1.0f) lf = 1.0f;
            /* Grey puff: mid grey, fade out with age (opaque birth). */
            const Color puff = {170, 170, 172};
            int wgt = (int)(lf * 256.0f);
            if (wgt < 0) wgt = 0;
            if (wgt > 256) wgt = 256;
            const uint32_t background = target[(size_t)sy * w + sx];
            const uint32_t color = lerp_rgb(pack(puff), background, wgt);
            const int size = lf > 0.5f ? 3 : 2;
            for (int oy = 0; oy < size; ++oy) {
                const int py = sy + oy - (size / 2);
                if (py < 0 || py >= h) continue;
                for (int ox = 0; ox < size; ++ox) {
                    const int px = sx + ox - (size / 2);
                    if (px < 0 || px >= w) continue;
                    target[(size_t)py * w + px] = color;
                }
            }
            continue;
        }

        /* Deterministic texel from the break-time hash so the fragment color
           belongs to the block it came from. */
        const unsigned tile = tile_for_block(p->block_id, 2, 1);
        const uint32_t salt = game->seed ^ (uint32_t)(i * 0x9e3779b1u);
        int tx = (int)((salt >> 8) & 15u);
        int ty = (int)((salt >> 12) & 15u);
        /* A fragment of a tinted material wears the same colormap multiply the
           face it came off wore, overhang and all: it has no biome of its own �
           it is one or two pixels of debris � so it wears the default one,
           exactly as the held cube and the icons do. */
        Color sample;
        unsigned particle_tile = visual_particle_tile(p->block_id);
        int sampled_catalog_particle = 0;
        if (particle_tile != UINT32_MAX && visual_ensure_particles()) {
            uint32_t rgba = UINT32_MAX;
            uint32_t probe_salt = salt;
            for (int attempt = 0; attempt < 16 && rgba == UINT32_MAX;
                 ++attempt) {
                tx = (int)((probe_salt >> 8) & 15u);
                ty = (int)((probe_salt >> 12) & 15u);
                rgba = visual_pixel(&visual_particle_sheet, particle_tile, 8,
                                    16, tx, ty, 0u);
                probe_salt = probe_salt * 1664525u + 1013904223u;
            }
            if (rgba != UINT32_MAX) {
                sample = (Color){(uint8_t)(rgba >> 16),
                                 (uint8_t)(rgba >> 8), (uint8_t)rgba};
                sampled_catalog_particle = 1;
            }
        }
        if (!sampled_catalog_particle)
            sample = tinted_texel(p->block_id, tile, tx, ty);
        /* Fade the fragment over the last third of its life. */
        const float life = p->age / (p->lifetime > 0.0f ? p->lifetime : 1.0f);
        int weight = 256;
        if (life > 0.66f)
            weight = (int)(256.0f * (1.0f - (life - 0.66f) / 0.34f));
        const uint32_t background = target[(size_t)sy * w + sx];
        const uint32_t color = lerp_rgb(pack(sample), background, weight);
        const int size = ((salt >> 20) & 1u) ? 2 : 1;
        for (int oy = 0; oy < size; ++oy) {
            const int py = sy + oy;
            if (py < 0 || py >= h) continue;
            for (int ox = 0; ox < size; ++ox) {
                const int px = sx + ox;
                if (px < 0 || px >= w) continue;
                target[(size_t)py * w + px] = color;
            }
        }
    }
}

/* Mob models: articulated low-poly cuboids (mob_model.h), projected through
   the same camera basis as the world and hidden behind geometry by visibility
   rays, exactly like the break debris above. Sizes come from the collision
   volumes in mobs.h, so what collides is what is shown, scaled with 1/depth
   so a zombie fills the screen up close and shrinks into the haze far away.
   Shading is flat era-style per-face brightness over the kind's base colours
   (no lighting pass): pigs read pink, sheep off-white, zombies swamp green.
    At most 5*MOB_LIMIT rays, and only for mobs inside the fog distance.
    Mob-vs-world occlusion uses the five samples below; depth *within* a mob is a
   local painter sort inside mob_model_draw, never a global depth buffer. */
static void draw_mobs(uint32_t *target, int w, int h, const Game *game) {
    const float cos_p = cosf(game->pitch);
    const float sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw);
    const float cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p;
    const float fw_y = sin_p;
    const float fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f;
    const float rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f;
    const float up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float half_w = (float)w * 0.5f;
    const float half_h = (float)h * 0.5f;

    /* Painter's algorithm, far to near: overlapping billboards resolve by
       depth instead of pool order, so the nearer mob wins the shared
       pixels the way the world behind them does. 24 entries, insertion
       sort, measured in the noise next to one scanline of rays. */
    const Mob *ordered[MOB_LIMIT];
    float ordered_depth[MOB_LIMIT];
    int ordered_count = 0;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *const m = mobs_at(&game->mobs, i);
        if (!m) continue;
        const float dx = m->x - game->x;
        const float dy = m->y - game->y;
        const float dz = m->z - game->z;
        const float depth = dx * fw_x + dy * fw_y + dz * fw_z;
        if (depth <= 0.5f || depth > ray_fog_distance) continue;
        int at = ordered_count;
        while (at > 0 && ordered_depth[at - 1] < depth) {
            ordered[at] = ordered[at - 1];
            ordered_depth[at] = ordered_depth[at - 1];
            --at;
        }
        ordered[at] = m;
        ordered_depth[at] = depth;
        ++ordered_count;
    }

    for (int oi = 0; oi < ordered_count; ++oi) {
        const Mob *const m = ordered[oi];
        /* Feet-anchored projection lives inside mob_model_draw; here only
           the world-occlusion verdict: a vote over five body samples (feet,
           mid and head at the centre, plus one at each shoulder). A body
           sticking out above a low wall stays visible through the samples
           that clear it; a mob fully behind terrain fails all five. This is
           the five-case rule from the audit: behind one block or a wall
           hides, under terrain hides, inside a cave shows through air, and
           a partially occluded mob shows because one sample passes. */
        /* Visibility is a vote over five body samples, not one column: the
           feet, the mid and the head at the mob's centre, plus one at each
           shoulder. The centre pair alone hid a mob whose head was behind a
           corner while its body stood in the open, and a wide body (a spider
           is 1.4 blocks across) needs the shoulder samples to be judged at
           all. Any sample that passes draws the mob, so a body peeking over
           a low wall still shows — the trade the audit chose, and the honest
           one without a depth buffer. What it costs is the old failure mode
           in reverse: a mob half behind a wall draws whole, which is why the
           model is anchored where it stands (see MOB_FOV_TAN) rather than
           being allowed to drift onto the wall's pixels. */
        float minx, miny, minz, maxx, maxy, maxz;
        mob_model_bounds(m->kind, &minx, &miny, &minz, &maxx, &maxy, &maxz);
        /* Named for what it is, never `half_w`: that name is the frame's half
           width a few lines above, and shadowing it here handed MobCam a
           half-pixel-wide camera (the model then rasterized 0 pixels and the
           mobs vanished outright). */
        const float body_half_w = (maxx - minx) * 0.5f;
        const float ldx = cosf(m->yaw) * body_half_w;
        const float ldz = -sinf(m->yaw) * body_half_w;
        /* Height is a fraction of the body, never a fixed offset: a chicken
           is 0.7 blocks tall and a zombie 1.8, and a fixed +-0.1 around the
           middle samples the same narrow band on both, which hid the head of
           a mob peeking over a wall. The feet and head samples sit on the
           body's own extremes, the way the two-ray rule always did. */
        static const float FRAC[3] = {0.06f, 0.5f, 0.94f};
        static const float SIDE[5] = {0.0f, 0.0f, 0.0f, -1.0f, 1.0f};
        int visible = 0;
        for (int s = 0; s < 5 && !visible; ++s) {
            const float sy =
                m->y + FRAC[s < 3 ? s : 1] * m->height;
            const float sx = m->x + SIDE[s] * ldx;
            const float sz = m->z + SIDE[s] * ldz;
            const float sdx = sx - game->x;
            const float sdy = sy - game->y;
            const float sdz = sz - game->z;
            const float sdist = sqrtf(sdx * sdx + sdy * sdy + sdz * sdz);
            if (!(sdist > 0.001f)) {
                visible = 1;
                break;
            }
            const float rx = sdx / sdist;
            const float ry = sdy / sdist;
            const float rz = sdz / sdist;
            uint8_t occluder;
            int axis = 0, step = 0;
            float distance = 0.0f;
            int bx = 0, by = 0, bz = 0;
            if (!cast(game, rx, ry, rz, 1, NULL, &occluder, &axis, &step,
                      &distance, &bx, &by, &bz) ||
                distance >= sdist - 0.3f)
                visible = 1;
        }
        if (!visible) continue;
        MobCam mcam;
        mcam.fw_x = fw_x;
        mcam.fw_y = fw_y;
        mcam.fw_z = fw_z;
        mcam.rt_x = rt_x;
        mcam.rt_z = rt_z;
        mcam.up_x = up_x;
        mcam.up_y = up_y;
        mcam.up_z = up_z;
        mcam.half_w = half_w;
        mcam.half_h = half_h;
        mob_model_draw(target, w, h, &mcam, game->x, game->y, game->z, m,
                       ray_fog_distance);
    }
}

/* Fired arrows: a small quad projected through the same camera basis as every
   other world-space overlay and hidden behind geometry by one cast, so a shot
   in flight is visible in the world instead of being an invisible hit. */
static void draw_arrows(uint32_t *target, int w, int h, const Game *game) {
    const float cos_p = cosf(game->pitch);
    const float sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw);
    const float cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f,
                up_z = -cos_y * sin_p * 0.68f;
    const float half_w = (float)w * 0.5f;
    const float half_h = (float)h * 0.5f;
    const uint32_t shaft = 0xd8c9a3u;
    const uint32_t head = 0xf0f0f0u;
    const uint32_t egg_body = 0xf4efe2u;
    const uint32_t egg_shade = 0xd8cfa8u;
    for (int i = 0; i < ARROW_LIMIT; ++i) {
        const ArrowEntity *const a = &game->arrows[i];
        if (!a->alive) continue;
        const float dx = a->x - game->x;
        const float dy = a->y - game->y;
        const float dz = a->z - game->z;
        const float depth = dx * fw_x + dy * fw_y + dz * fw_z;
        if (depth <= 0.4f || depth > ray_fog_distance) continue;
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        uint8_t occluder;
        int axis = 0, step = 0, bx = 0, by = 0, bz = 0;
        float hit_distance = 0.0f;
        if (dist > 0.001f &&
            cast(game, dx / dist, dy / dist, dz / dist, 1, NULL, &occluder,
                 &axis, &step, &hit_distance, &bx, &by, &bz) &&
            hit_distance < dist - 0.25f)
            continue;
        const float px =
            half_w + ((dx * rt_x + dz * rt_z) / depth) * half_w;
        const float py =
            half_h - ((dx * up_x + dy * up_y + dz * up_z) / depth) * half_h;
        const int size = depth < 6.0f ? 3 : 2;
        /* An egg is a pale speck, not a shaft: same projection, different
           paint, so a thrown egg cannot be mistaken for an arrow in flight.
           Snowballs read the same white; a fireball is a burning coal:
           orange face, yellow heart. */
        const int is_egg = a->projectile == PROJECTILE_EGG ||
                           a->projectile == PROJECTILE_SNOWBALL;
        const int is_fire = a->projectile == PROJECTILE_FIREBALL;
        const uint32_t shaft_col = is_fire ? 0xff7a1au
                                   : is_egg ? egg_body
                                            : shaft;
        const uint32_t head_col = is_fire ? 0xffd23eu
                                  : is_egg ? egg_shade
                                           : head;
        const int x0 = (int)px - size / 2;
        const int y0 = (int)py - size / 2;
        for (int yy = 0; yy < size; ++yy) {
            const int sy = y0 + yy;
            if (sy < 0 || sy >= h) continue;
            uint32_t *row = &target[(size_t)sy * (size_t)w];
            for (int xx = 0; xx < size; ++xx) {
                const int sx = x0 + xx;
                if (sx < 0 || sx >= w) continue;
                row[sx] = (yy == 0 && xx == 0) ? head_col : shaft_col;
            }
        }
    }
}

/* Falling sand and gravel: one shaded mini-cube per live faller, projected
   through the same camera basis as the mobs (focal-correct, not the
   half-size the arrows use) and hidden behind geometry by a single cast.
   Size is the block's apparent size (focal/depth), clamped to readability:
   a fall reads as a tumbling block at any distance, and landing snaps it
   into the world grid it came from. */
static void draw_held_cube(uint32_t *target, int w, int h, int x, int y,
                           int size, uint8_t id);
static void draw_falling_blocks(uint32_t *target, int w, int h,
                                const Game *game) {
    const float cos_p = cosf(game->pitch);
    const float sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw);
    const float cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f,
                up_z = -cos_y * sin_p * 0.68f;
    const float half_w = (float)w * 0.5f;
    const float half_h = (float)h * 0.5f;
    const float focal_w = half_w / (0.68f * 0.68f);
    const float focal_h = half_h / (0.68f * 0.68f);
    for (int i = 0; i < FALLING_LIMIT; ++i) {
        const FallingBlock *const f = &game->falling[i];
        if (!f->alive) continue;
        const float dx = f->x - game->x;
        const float dy = f->y - game->y;
        const float dz = f->z - game->z;
        const float depth = dx * fw_x + dy * fw_y + dz * fw_z;
        if (depth <= 0.4f || depth > ray_fog_distance) continue;
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        uint8_t occluder;
        int axis = 0, step = 0, bx = 0, by = 0, bz = 0;
        float hit_distance = 0.0f;
        if (dist > 0.001f &&
            cast(game, dx / dist, dy / dist, dz / dist, 1, NULL, &occluder,
                 &axis, &step, &hit_distance, &bx, &by, &bz) &&
            hit_distance < dist - 0.25f)
            continue;
        const float right = dx * rt_x + dz * rt_z;
        const float up = dx * up_x + dy * up_y + dz * up_z;
        const int cx =
            (int)(half_w + (right / depth) * focal_w);
        const int cy =
            (int)(half_h - (up / depth) * focal_h);
        int size = (int)(focal_w / depth);
        if (size < 3) size = 3;
        if (size > 64) size = 64;
        draw_held_cube(target, w, h, cx - size / 2, cy - size / 2, size,
                       f->id);
    }
}

/* Ground drops: one billboard sprite per live item entity, projected through
   the same camera basis as mobs and debris and hidden behind geometry by a
   single cast. The sprite wears the same tile the inventory and hotbar icons
   use (whole tile subsampled when the cross-sprite centre is empty, the
   centre crop otherwise), so a drop on the ground reads as the item it is.
   Bob is cosmetic — pickup reads the simulated rest position, never the
   bobbed one, so what you see is what you walk into. Expiring drops blink
   their last seconds instead of vanishing mid-look. */
static void draw_item_entities(uint32_t *target, int w, int h,
                               const Game *game) {
    const float cos_p = cosf(game->pitch);
    const float sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw);
    const float cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p;
    const float fw_y = sin_p;
    const float fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f;
    const float rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f;
    const float up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float half_w = (float)w * 0.5f;
    const float half_h = (float)h * 0.5f;

    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        const ItemEntity *const it = &game->items[i];
        if (!it->alive) continue;
        uint8_t look_id;
        uint8_t drop_tool = TOOL_NONE;
        unsigned tile = UINT32_MAX;
        if (it->kind == RECIPE_MATERIAL) {
            tile = material_catalog_icon(it->id);
            if (tile != UINT32_MAX && visual_ensure_items()) {
                look_id = 0xffu;   /* catalog path below */
            } else if (it->id == ITEM_STICK || it->id == ITEM_APPLE) {
                look_id = 0xfcu;
            } else {
                look_id = material_icon_block(it->id);
                tile = item_tile(look_id, 0);
            }
        } else if (it->kind == RECIPE_TOOL) {
            /* A dropped tool reads as the tool it is: the atlas sprite
               where one exists, the provisional glyph otherwise. No block
               tint — a pickaxe is not grass. */
            drop_tool = TOOL_OUTPUT_KIND(it->id);
            tile = tool_icon_tile(drop_tool);
            look_id = tile == 0 ? 0xfeu : 0xfdu;
        } else {
            if (it->id >= BLOCK_COUNT) continue;
            look_id = it->id;
            tile = item_tile(look_id, 0);
        }
        const float bob =
            0.15f + 0.1f * sinf(game->anim_time * 3.0f + (float)i * 1.7f);
        const float dx = it->x - game->x;
        const float dy = it->y + bob - game->y;
        const float dz = it->z - game->z;
        const float depth = dx * fw_x + dy * fw_y + dz * fw_z;
        if (depth <= 0.5f || depth > ray_fog_distance) continue;
        const float right = dx * rt_x + dz * rt_z;
        const float up = dx * up_x + dy * up_y + dz * up_z;
        const int sx = (int)(half_w + (right / depth) * half_w);
        const int sy = (int)(half_h - (up / depth) * half_h);
        const int size = depth < 6.0f ? 8 : depth < 12.0f ? 6 : 4;
        if (sx < -size || sx >= w + size || sy < -size || sy >= h + size)
            continue;
        /* One visibility ray: hide the drop when solid geometry is hit before
           reaching it. */
        const float inv_depth = 1.0f / depth;
        const float rx = dx * inv_depth;
        const float ry = dy * inv_depth;
        const float rz = dz * inv_depth;
        uint8_t occluder;
        int axis = 0, step = 0;
        float distance = 0.0f;
        int bx = 0, by = 0, bz = 0;
        if (cast(game, rx, ry, rz, 1, NULL, &occluder, &axis, &step, &distance,
                 &bx, &by, &bz) &&
            distance < depth - 0.3f)
            continue;
        /* A drop winks out instead of popping: blink the last ten seconds. */
        if (it->age > ITEM_ENTITY_LIFETIME - 10.0f &&
            fmodf(game->anim_time * 4.0f, 1.0f) < 0.5f)
            continue;
        for (int oy = 0; oy < size; ++oy) {
            const int py = sy - size / 2 + oy;
            if (py < 0 || py >= h) continue;
            for (int ox = 0; ox < size; ++ox) {
                const int px = sx - size / 2 + ox;
                if (px < 0 || px >= w) continue;
                uint32_t color;
                if (look_id == 0xfcu) {
                    color = material_sprite_pixel(it->id, ox * 16 / size,
                                                  oy * 16 / size);
                    if (color == 0) continue;
                } else if (look_id == 0xffu) {
                    /* Preserve the catalog sprite geometry instead of sampling
                       random texels: the drop is the same icon, scaled. */
                    const int tx = ox * 16 / size;
                    const int ty = oy * 16 / size;
                    const uint32_t rgba = visual_pixel(&visual_item_sheet, tile,
                                                       16, 16, tx, ty, 0u);
                    if (rgba == UINT32_MAX) continue;
                    color = ((uint32_t)(uint8_t)(rgba >> 16) << 16) |
                            ((uint32_t)(uint8_t)(rgba >> 8) << 8) |
                            (uint32_t)(uint8_t)rgba;
                } else if (look_id == 0xfdu) {
                    /* Tool sprite, untinted: the whole 16x16 tile reduced to
                       the drop size, transparent texels skipped. */
                    const int tx = ox * 16 / size;
                    const int ty = oy * 16 / size;
                    if (atlas_alpha(tile, tx, ty) < 128) continue;
                    color = pack(atlas_sample(tile, tx, ty));
                } else if (look_id == 0xfeu) {
                    /* No sprite for this tool: the provisional 8x8 glyph,
                       scaled to the drop the same way. */
                    const int gx = ox * 8 / size;
                    const int gy = oy * 8 / size;
                    color = tool_glyph_pixel(drop_tool, gx, gy);
                    if (color == 0) continue;
                } else {
                    int centre_ink = 0;
                    for (int qy = 0; qy < 8; ++qy)
                        for (int qx = 0; qx < 8; ++qx)
                            if (atlas_alpha(tile, 4 + qx, 4 + qy) >= 128)
                                ++centre_ink;
                    const int stride = centre_ink < 16 ? 2 : 0;
                    const int tx = stride ? ox * 16 / size
                                          : 4 + ox * 8 / size;
                    const int ty = stride ? oy * 16 / size
                                          : 4 + oy * 8 / size;
                    if (atlas_alpha(tile, tx, ty) < 128) continue;
                    color = pack(tinted_texel(look_id, tile, tx, ty));
                }
                target[(size_t)py * w + px] = color;
            }
        }
    }
}

/* Vehicle hulls: one billboard glyph per live cart or boat, projected
   through the same camera basis as drops and hidden by the same single
   cast. Carts read as a dark tub on wheels, boats as a brown hull; both
   are procedural 8x8 like the tool glyphs (the atlas has no free tile and
   the catalog is optional), scaled to the range the drops use. */
static uint32_t vehicle_glyph_pixel(uint8_t kind, int px, int py) {
    if (kind == VEHICLE_CART) {
        /* Tub: pale rim on row 1, dark body rows 2-5, wheels at row 6. */
        if (py == 1 && px >= 1 && px <= 6) return 0x8a8f96u;
        if (py >= 2 && py <= 5 && px >= 1 && px <= 6) {
            if (px == 1 || px == 6) return 0x3c4046u;
            return 0x565b62u;
        }
        if (py == 6 && (px == 1 || px == 2 || px == 5 || px == 6))
            return 0x222428u;
        return 0;
    }
    /* Hull: brown shell rows 3-6, rim on row 2. */
    if (py == 2 && px >= 1 && px <= 6) return 0x8a6238u;
    if (py >= 3 && py <= 6 && px >= 1 && px <= 6) {
        if (px == 1 || px == 6) return 0x5a3d22u;
        return 0x75532eu;
    }
    return 0;
}

static void draw_vehicles(uint32_t *target, int w, int h, const Game *game) {
    const float cos_p = cosf(game->pitch);
    const float sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw);
    const float cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p;
    const float fw_y = sin_p;
    const float fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f;
    const float rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f;
    const float up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float half_w = (float)w * 0.5f;
    const float half_h = (float)h * 0.5f;
    for (int i = 0; i < VEHICLE_LIMIT; ++i) {
        const Vehicle *v = &game->vehicles[i];
        if (!v->alive) continue;
        const float dx = v->x - game->x;
        const float dy = v->y + 0.5f - game->y;
        const float dz = v->z - game->z;
        const float depth = dx * fw_x + dy * fw_y + dz * fw_z;
        if (depth <= 0.5f || depth > ray_fog_distance) continue;
        const float right = dx * rt_x + dz * rt_z;
        const float up = dx * up_x + dy * up_y + dz * up_z;
        const int sx = (int)(half_w + (right / depth) * half_w);
        const int sy = (int)(half_h - (up / depth) * half_h);
        const int size = depth < 6.0f ? 8 : depth < 12.0f ? 6 : 4;
        if (sx < -size || sx >= w + size || sy < -size || sy >= h + size)
            continue;
        const float inv_depth = 1.0f / depth;
        const float rx = dx * inv_depth;
        const float ry = dy * inv_depth;
        const float rz = dz * inv_depth;
        uint8_t occluder;
        int axis = 0, step = 0;
        float distance = 0.0f;
        int bx = 0, by = 0, bz = 0;
        if (cast(game, rx, ry, rz, 1, NULL, &occluder, &axis, &step, &distance,
                 &bx, &by, &bz) &&
            distance < depth - 0.3f)
            continue;
        for (int oy = 0; oy < size; ++oy) {
            const int py = sy - size / 2 + oy;
            if (py < 0 || py >= h) continue;
            for (int ox = 0; ox < size; ++ox) {
                const int px = sx - size / 2 + ox;
                if (px < 0 || px >= w) continue;
                const uint32_t color = vehicle_glyph_pixel(
                    v->kind, ox * 8 / size, oy * 8 / size);
                if (color == 0) continue;
                target[(size_t)py * w + px] = color;
            }
        }
    }
}

/* Draws the held block as a scaled tile with a lit top edge and a shaded
   right face. The shading is applied per texel, so the world behind the
   transparent cutout texels is never touched. Takes the block, not its tile:
   a held grass block wears the same colormap multiply it wears in the world,
   and its atlas top is neutral grey until it does. */
static void draw_held_cube(uint32_t *target, int w, int h, int x, int y,
                           int size, uint8_t id) {
    if (size <= 0 || !atlas_loaded) return;
    const unsigned tile = item_tile(id, 1);
    for (int py = 0; py < size; ++py) {
        const int dy = y + py;
        if (dy < 0 || dy >= h) continue;
        const int sy = py * TILE_SIZE / size;
        uint32_t *const row = target + (size_t)dy * w;
        const int lit = py < size / 6;
        for (int px = 0; px < size; ++px) {
            const int dx = x + px;
            if (dx < 0 || dx >= w) continue;
            const int sx = px * TILE_SIZE / size;
            if (atlas_alpha(tile, sx, sy) < 128) continue;
            const Color sample = tinted_texel(id, tile, sx, sy);
            int r = sample.r, g = sample.g, b = sample.b;
            if (lit) {
                r = r * 118 / 100;
                g = g * 118 / 100;
                b = b * 118 / 100;
            }
            if (px >= size - size / 3) {
                r = r * 72 / 100;
                g = g * 72 / 100;
                b = b * 72 / 100;
            }
            Color shaded;
            shaded.r = (uint8_t)(r > 255 ? 255 : r);
            shaded.g = (uint8_t)(g > 255 ? 255 : g);
            shaded.b = (uint8_t)(b > 255 ? 255 : b);
            row[dx] = pack(shaded);
        }
    }
}

/* First-person view model: the selected block drawn large in the lower right,
   offset by a walk bob and a mining/placing swing. This is what makes the
   camera feel attached to a body instead of floating through the world. */
/* The held block in the player's hand � a fixed-size view model authored in
   DISPLAY pixels.

   It used to be authored in render pixels (`size = 44`, offsets `-2` and
   `-24` against the render buffer), and the render buffer is the internal
   resolution, which the player can drop below 240. Two things followed from
   that, both wrong: the cube was 44/240 of the frame at 240 but 44/144 of it at
   144, so it grew to ~73 panel pixels as the resolution went down; and its
   corner offset was measured from a smaller origin, so at 144 it landed at
   (98, 76) � the middle of the screen rather than the corner. The hand is part
   of the presentation, not of the world, so it is now specified in the panel's
   own pixels and converted once: `w / dw` is how many render pixels one panel
   pixel is worth at this internal resolution. */
#define HELD_ITEM_PIXELS 26     /* panel pixels; the era's hand is modest, and
                                    32 px covered the hotbar's neighbour slot */
#define HELD_ITEM_MARGIN_X 4    /* panel pixels from the right edge */
#define HELD_ITEM_MARGIN_Y 26   /* panel pixels: clears the hotbar strip, whose
                                   top border sits at height - 22 */

/* Held-item sprites (drawn flat, no cube shading). Tile defines live with
   draw_tool_icon near draw_item_icon. */
static void draw_held_tool(uint32_t *target, int w, int h, int x, int y,
                           int size, unsigned tile) {
    if (size <= 0 || !atlas_loaded) return;
    for (int py = 0; py < size; ++py) {
        const int dy = y + py;
        if (dy < 0 || dy >= h) continue;
        const int sy = py * TILE_SIZE / size;
        uint32_t *const row = target + (size_t)dy * w;
        for (int px = 0; px < size; ++px) {
            const int dx = x + px;
            if (dx < 0 || dx >= w) continue;
            const int sx = px * TILE_SIZE / size;
            if (atlas_alpha(tile, sx, sy) < 128) continue;
            row[dx] = pack(atlas_sample(tile, sx, sy));
        }
    }
}

/* Beta precipitation: 3D particles in the world, projected through the same
   camera basis the raycaster uses, so look direction and pitch change where
   the drops appear and near drops are larger than far ones. The old version
   was a screen-space filter: fixed vertical streaks that ignored the camera
   entirely (looking up or down did not move them), which read as a dirty
   overlay rather than weather.

   Positions are a pure function of (seed, index, anim_time): a periodic
   field is tiled around the camera (so it never follows the player) and each
   drop falls at a fixed speed, wrapped in a band around the eye. A per-column
   cull draws a drop only where it is above that column's top solid block, so
   caves, houses and overhangs stay dry without a per-particle ray. Snow falls
   slowly and sways; rain falls fast and straight. ~70 particles, one column
   resolve each: a handful of microseconds, the same class as the old filter. */
#define PRECIP_COUNT 70u
#define PRECIP_TILE 32.0f        /* horizontal tiling period, blocks */
#define PRECIP_TOP 14.0f         /* band above the eye */
#define PRECIP_BOTTOM 10.0f      /* band below the eye */
static void draw_precip(Fbdev *fb, const Game *game) {
    if (game->weather == WEATHER_CLEAR || !game->world_ready) return;
    const int px = minenano_floorf(game->x);
    const int py = minenano_floorf(game->y);
    const int pz = minenano_floorf(game->z);
    /* Solid cover directly overhead keeps the camera dry (leaves included). */
    for (int k = 1; k <= 12; ++k) {
        if (game_block_is_solid(game_block(game, px, py + k, pz))) return;
    }

    const int snow = game->weather == WEATHER_SNOW;
    const uint32_t color = snow ? 0xe6edf4u : 0x9fb9cbu;
    const float fall_speed = snow ? 3.5f : 22.0f;
    const float span_y = PRECIP_TOP + PRECIP_BOTTOM;

    /* Camera basis matching voxel_renderer_draw's ray setup: a pixel's ray is
       fw + right*0.68*Sx + up*0.68*Sy with Sx,Sy in [-1,1]. fw is unit; right
       and up are unit; the three are orthogonal. */
    const float cp = cosf(game->pitch), sp = sinf(game->pitch);
    const float syaw = sinf(game->yaw), cyaw = cosf(game->yaw);
    const float fx = syaw * cp, fy = sp, fz = cyaw * cp;
    const float rx_ = cyaw, rz_ = -syaw;
    const float ux = -syaw * sp, uy = cp, uz = -cyaw * sp;
    const float focal = (float)fb->width * 0.5f / 0.68f;   /* px per tan unit */
    const float screen_cx = (float)(fb->width - 1) * 0.5f;
    const float screen_cy = (float)(fb->height - 1) * 0.5f;

    for (uint32_t i = 0; i < PRECIP_COUNT; ++i) {
        uint32_t h = (i + 1u) * 0x9e3779b1u ^ game->seed;
        h ^= h >> 15;
        h *= 0x85ebca6bu;
        h ^= h >> 13;
        uint32_t h2 = h * 0x2545f491u;
        h2 ^= h2 >> 15;

        float ox = (float)(h & 1023u) * (PRECIP_TILE / 1024.0f);
        float oz = (float)((h >> 10) & 1023u) * (PRECIP_TILE / 1024.0f);
        float wx = ox + PRECIP_TILE *
                          floorf((game->x - ox) / PRECIP_TILE + 0.5f);
        float wz = oz + PRECIP_TILE *
                          floorf((game->z - oz) / PRECIP_TILE + 0.5f);
        if (snow)
            wx += sinf(game->anim_time * 1.3f +
                       (float)(h & 255u) * 0.0245f) * 0.5f;
        const float phase = (float)((h2 >> 8) & 1023u);
        const float y = game->y + PRECIP_TOP -
                        fmodf(phase + fall_speed * game->anim_time, span_y);

        const int cell_x = minenano_floorf(wx);
        const int cell_z = minenano_floorf(wz);
        const int cell_y = minenano_floorf(y);
        if (cell_y < 0 || cell_y >= WORLD_HEIGHT) continue;
        if (!world_in_x(cell_x) || !world_in_z(cell_z))
            continue;
        /* Occlusion without a ray: a drop below its column's top solid block
           is under terrain, a roof or inside a block, so it is not in open
           sky and must not draw. Outside the resident window there is no
           honest answer, so the drop is skipped. */
        WorldColumnView view;
        if (world_resolve_column(game->world, cell_x >> 4, cell_z >> 4,
                                 &view) != WORLD_ACCESS_OK)
            continue;
        const int col = (cell_z & 15) * WORLD_CHUNK_SIZE + (cell_x & 15);
        if (cell_y <= view.col_max[col]) continue;

        const float rel_x = wx - game->x, rel_y = y - game->y,
                    rel_z = wz - game->z;
        const float depth = rel_x * fx + rel_y * fy + rel_z * fz;
        if (depth < 0.5f) continue;
        const float tan_x = (rel_x * rx_ + rel_z * rz_) / depth;
        const float tan_y = (rel_x * ux + rel_y * uy + rel_z * uz) / depth;
        const int screen_x = (int)(screen_cx + tan_x * focal);
        const int screen_y = (int)(screen_cy - tan_y * focal);
        if (screen_x < 0 || screen_x >= fb->width) continue;
        if (snow) {
            const int size = depth < 7.0f ? 2 : 1;
            if (screen_y < 0 || screen_y >= fb->height) continue;
            rectangle(fb, screen_x, screen_y, size, size, color);
        } else {
            int len = (int)(0.75f * focal / depth);
            if (len < 1) len = 1;
            if (len > 24) len = 24;
            if (screen_y + len <= 0 || screen_y >= fb->height) continue;
            rectangle(fb, screen_x, screen_y, 1, len, color);
        }
    }
}

static void draw_held_item(uint32_t *target, int w, int h, int dw, int dh,
                           const Game *game) {
    if (!atlas_loaded) return;
    if (dw <= 0 || dh <= 0) return;
    const int size = HELD_ITEM_PIXELS * w / dw;
    if (size < 8) return;
    /* The idle bob and the swing pulse are in panel pixels too, so the
       animation keeps its amplitude instead of growing with the cube. */
    const int bob_x = (int)(sinf(game->walk_phase) * 3.0f) * w / dw;
    const int bob_y = (int)(fabsf(cosf(game->walk_phase)) * 3.0f) * h / dh;
    /* One swing pulse pushes the hand down and forward, then eases back. */
    const int swing_x = (int)(game->held_swing * 12.0f) * w / dw;
    const int swing_y = (int)(game->held_swing * 9.0f) * h / dh;
    /* While hardness is being worked the hand chops with the progress: a
       deeper crack drives a deeper stroke, so the held block visibly works
       the rock. Zero whenever nothing is mined, so idle captures match. */
    const float chop = (game->target_x >= 0) ? game->mining_progress : 0.0f;
    const int chop_x = (int)(chop * 6.0f) * w / dw;
    const int chop_y = (int)(chop * 8.0f) * h / dh;
    const int x = w - size - HELD_ITEM_MARGIN_X * w / dw + bob_x - swing_x -
                  chop_x;
    const int y = h - size - HELD_ITEM_MARGIN_Y * h / dh + bob_y + swing_y +
                  chop_y;
    /* Equipped tool sprite instead of the cube when a tool is held. Shears
       have no sprite (SEM tesoura) and keep the cube fallback. */
    if (game->tool_kind != TOOL_NONE && game->pickaxe_durability > 0) {
        const unsigned tool_tile = tool_icon_tile(game->tool_kind);
        if (tool_tile != 0) {
            draw_held_tool(target, w, h, x, y, size, tool_tile);
            return;
        }
    }
    const uint8_t id = game->selected_block;
    if (id == BLOCK_AIR) return;
    draw_held_cube(target, w, h, x, y, size, id);
}

/* Shown while the requested window streams (game->world_ready == 0). The
   counter is the real progress � resident columns out of the window the
   camera needs � because a spinner on a 240x240 panel cannot tell a player
   whether the microSD is slow or the process is wedged. */
static void draw_loading_screen(Fbdev *fb, const Game *game) {
    rectangle(fb, 0, 0, fb->width, fb->height, 0x0b1218);
    draw_text_centered(fb, fb->height / 2 - 40, "MINENANO", TEXT_GOLD, 3);
    draw_text_centered(fb, fb->height / 2 - 10,
                       game->needs_spawn_search ? "GENERATING WORLD"
                                                : "LOADING WORLD",
                       TEXT_WHITE, 1);
    const int ready = game->world ? world_ready_count(game->world) : 0;
    const int columns = WORLD_CACHE_COLUMNS;
    const int bar_width = fb->width * 3 / 5;
    const int left = (fb->width - bar_width) / 2;
    const int top = fb->height / 2 + 6;
    const int filled =
        ready >= columns ? bar_width : bar_width * ready / columns;
    rectangle(fb, left, top, bar_width, 4, 0x24313d);
    if (filled > 0) rectangle(fb, left, top, filled, 4, TEXT_GOLD);
    char label[24];
    const int written =
        snprintf(label, sizeof(label), "%d/%d COLUMNS", ready, columns);
    if (written > 0 && (size_t)written < sizeof(label))
        draw_text_centered(fb, top + 14, label, 0x9fb0ba, 1);
    /* A load that fails leaves the game on this screen; the reason has to be
       on it, or the player is looking at a progress bar that never moves. */
    if (game->status_message != STATUS_NONE)
        draw_text_centered(fb, top + 30, game_status_text(game->status_message),
                           game_status_is_bad(game->status_message) ? TEXT_BAD
                                                                    : TEXT_GOOD,
                           1);
}

/* Copies the internal-resolution backbuffer into the framebuffer with nearest
   -neighbour scaling, using the precomputed LUTs when available. No-op when the
   render already happened at native size (the caller checks that). */
static void present_scaled(Fbdev *fb, int w, int h) {
    ensure_scale_lut(fb->width, fb->height);
    for (int y = 0; y < fb->height; ++y) {
        const int source_y = scale_lut_y ? scale_lut_y[y] : y * h / fb->height;
        const uint32_t *const source = render_buffer + (size_t)source_y * w;
        uint32_t *const row = fb->pixels + (size_t)y * fb->width;
        for (int x = 0; x < fb->width; ++x) {
            int source_x = scale_lut_x ? scale_lut_x[x] : x * w / fb->width;
            if (source_x >= w) source_x = w - 1;
            row[x] = source[source_x];
        }
    }
}

/* The in-game HUD, plus the pause / inventory / furnace / crafting screens.
   `tgt_x` is the targeted block's X (-1 when none), which colours the reticle. */
static void draw_hud(Fbdev *fb, const Game *game, int16_t tgt_x) {
    if (!game->paused && !game->inventory_open && !game->furnace_open &&
        !game->chest_open && !game->crafting_open &&
        !game->dispenser_open) {
        const uint32_t reticle_color = tgt_x >= 0 ? TEXT_GOLD : TEXT_WHITE;
        draw_reticle(fb, reticle_color);
        /* Every HUD label sits on a dark bar: at 240x240 the sky and terrain
           behind it can be any brightness, and unbacked scale-1 text vanished
           against grass, sand or snow. */
        /* Modifier feedback. L is only the modifier once a chord partner has
           been pressed during the L press, so the hint changes with it: while
           the chord is live the panel shows the [L] marker and the chord
           list. At rest nothing is shown � the era's screen has no permanent
           control strip, and the full bindings live in the pause menu and the
           inventory screen, which is where a lost player looks. */
        if (game->modifier_held) {
            const char *const chord = "A JUMP  B RUN  X PLACE  Y ITEMS";
            draw_text_bar(fb, 8, 8, "[L]", TEXT_GOLD, 2);
            draw_text_bar(fb, fb->width - text_width(chord, 1) - 6, 8, chord,
                          0xc7d0d5, 1);
        }
        /* Weather streaks sit over the world but under every label, so the
           hotbar, hearts and toasts stay readable in a storm. */
        draw_precip(fb, game);
        /* Status feedback is the one line the player must not miss, so it is
           drawn a size up from the reference hints. */
        if (game->loading_window) {
            draw_text_bar_centered(fb, 20, "LOADING", TEXT_WHITE, 2);
        } else if (game->status_message != STATUS_NONE) {
            /* The failure list lives in game.c, so the HUD and the title
               screen cannot disagree about which messages are bad news. */
            const uint32_t color = game_status_is_bad(game->status_message)
                                       ? TEXT_BAD : TEXT_GOOD;
            draw_text_bar_centered(fb, 20, game_status_text(game->status_message),
                                   color, 2);
        }
        draw_perf_overlay(fb, game);
        draw_hotbar(fb, game);
    } else if (game->chest_open) {
        draw_chest(fb, game);
    } else if (game->furnace_open) {
        draw_furnace(fb, game);
    } else if (game->dispenser_open) {
        draw_dispenser(fb, game);
    } else if (game->crafting_open) {
        draw_crafting(fb, game);
    } else if (game->inventory_open) {
        draw_inventory(fb, game);
    } else {
        draw_menu(fb, game);
    }
    if (game->hurt_flash_timer > 0.0f) {
        const uint32_t red = 0xcc2020u;
        const int thick = 4;
        rectangle(fb, 0, 0, fb->width, thick, red);
        rectangle(fb, 0, fb->height - thick, fb->width, thick, red);
        rectangle(fb, 0, 0, thick, fb->height, red);
        rectangle(fb, fb->width - thick, 0, thick, fb->height, red);
    }
}

void voxel_renderer_draw(Fbdev *fb, const Game *game) {
#ifdef MINENANO_TESTING
    const int testing_draw_frame = testing_renderer_draw_serial++;
#endif
    /* The startup menu is a full-screen title: no world is resident yet, so
       rendering it would only show haze and waste a frame. */
    if (game->main_menu) {
        draw_main_menu(fb, game);
        return;
    }
    /* Creating or loading a world streams a whole 5x5 window before gameplay
       resumes. Every unloaded cell reads as bedrock, so a frame drawn during
       that window is mostly haze and says nothing about progress � the player
       cannot tell loading from a hang. The window streams one unit per frame,
       so the honest thing to draw is the load. */
    if (!game->world_ready) {
        draw_loading_screen(fb, game);
        return;
    }
    const int w = render_width, h = render_height;
    memset(ao_cache_valid, 0, sizeof(ao_cache_valid));
    apply_render_dist(game->settings.render_dist);
    /* Prime the camera-column cache for this frame: one resolve serves the
       initial column of every ray (primary and water re-cast alike). */
    frame_col_valid = 0;
    frame_col_world = game->world;
    if (game->world) {
        const int ccx = minenano_floorf(game->x) >> 4;
        const int ccz = minenano_floorf(game->z) >> 4;
        if (world_resolve_column(game->world, ccx, ccz, &frame_col_view) ==
            WORLD_ACCESS_OK) {
            frame_col_cx = ccx;
            frame_col_cz = ccz;
            frame_col_valid = 1;
        }
    }
    /* Native resolution renders straight into the framebuffer, which removes
       one full-screen copy per frame. */
    const int native = (w == fb->width && h == fb->height);
    uint32_t *const target = native ? fb->pixels : render_buffer;
    VoxelSkyFrame sky;
    voxel_sky_set_overcast(game->weather == WEATHER_CLEAR ? 0.0f : 1.0f);
    voxel_sky_set_flash(game->lightning_flash / LIGHTNING_FLASH_SECONDS);
    voxel_sky_set_nether(game->dimension == -1);
    voxel_sky_prepare(game->day_phase, &sky);
    if (visual_catalog_enabled && visual_ensure_environment())
        voxel_sky_set_catalog_environment(visual_environment_sheet.pixels,
                                          visual_environment_sheet.width,
                                          visual_environment_sheet.height);
    else
        voxel_sky_set_catalog_environment(NULL, 0, 0);

    const float cos_p = cosf(game->pitch);
    const float sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw);
    const float cos_y = cosf(game->yaw);

    const float fw_x = sin_y * cos_p;
    const float fw_y = sin_p;
    const float fw_z = cos_y * cos_p;

    const float rt_x = cos_y * 0.68f;
    const float rt_z = -sin_y * 0.68f;

    const float up_x = -sin_y * sin_p * 0.68f;
    const float up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;

    /* Ray direction is affine in the screen coordinate, so the per-pixel cost
       drops to one add per axis instead of two multiplies. */
    const float inv_half_w = 2.0f / (float)w;
    const float inv_half_h = 2.0f / (float)h;
    const float base_screen_x = -((float)w * 0.5f - 0.5f) * inv_half_w;
    const float rt_step_x = rt_x * inv_half_w;
    const float rt_step_z = rt_z * inv_half_w;

    const int16_t tgt_x = game->target_x;
    const int underwater = game->head_in_water != 0;
    const int use_texture = atlas_loaded;

    for (int y = 0; y < h; ++y) {
        const float screen_y = ((float)h * 0.5f - ((float)y + 0.5f)) * inv_half_h;
        const float ry = fw_y + up_y * screen_y;
        float rx = fw_x + rt_x * base_screen_x + up_x * screen_y;
        float rz = fw_z + rt_z * base_screen_x + up_z * screen_y;
        uint32_t *const row = target + (size_t)y * w;
        for (int x = 0; x < w; ++x) {
            uint8_t id;
            int face_axis = 0, face_step = 0;
            int hit_bx = 0, hit_by = 0, hit_bz = 0;
            float distance = 0.0f;
            /* Where this ray stopped in the detailed world, if it did: the
               water branch below continues from it rather than re-walking the
               ray from the camera. */
            CastLanding landing;
            uint32_t color;
            /* Diagnostic only: in release builds this is a constant 0 and the
               call below is exactly the old one; only a test build can flip
               the primary cast into water-passthrough. */
            int primary_pass_water = 0;
#ifdef MINENANO_TESTING
            primary_pass_water = water_passthrough;
#endif
            const int hit = cast(game, rx, ry, rz, primary_pass_water,
                                 &landing, &id, &face_axis, &face_step,
                                 &distance, &hit_bx, &hit_by, &hit_bz);
#ifdef MINENANO_TESTING
            if (lod_source_enabled) {
                uint8_t code = LOD_SOURCE_MISS;
                if (hit) {
                    if (id == BLOCK_UNLOADED) {
                        code = LOD_SOURCE_HAZE;
                    } else if (block_is_water(id)) {
                        code = LOD_SOURCE_WATER;
                    } else {
                        /* A hit the detailed walk produced is always inside the
                           resident window; a hit the distant level produced
                           never is. Same test `shade_hit` uses. */
                        WorldColumnView src_view;
                        LOD_STAT_WORLD_LOOKUP();
                        code = (game->world &&
                                world_resolve_column(game->world,
                                                     hit_bx >> 4,
                                                     hit_bz >> 4,
                                                     &src_view) ==
                                    WORLD_ACCESS_OK)
                                   ? LOD_SOURCE_LOD0
                                   : LOD_SOURCE_LOD1;
                    }
                }
                lod_source_map[(size_t)y * (size_t)w + (size_t)x] = code;
            }
            if (lod_land_enabled) {
                const size_t li = (size_t)y * (size_t)w + (size_t)x;
                lod_land_block[li] = hit ? id : BLOCK_AIR;
                lod_land_distance[li] = hit ? distance : -1.0f;
                /* Cell units, 9 bits per horizontal axis and 6 for the
                   vertical: the world is 432x64x432 cells. */
                lod_land_cell[li] =
                    hit ? (uint32_t)((hit_bx >> 1) & 0x1ff) |
                              ((uint32_t)((hit_by >> 1) & 0x3f) << 9) |
                              ((uint32_t)((hit_bz >> 1) & 0x1ff) << 15) |
                              /* The face the ray entered on decides the
                                 lighting, so it belongs in the datum: two
                                 walks can stop in the same cell at the same
                                 distance and still shade differently. */
                              ((uint32_t)(face_axis & 0x3) << 24) |
                              ((uint32_t)((face_step + 1) & 0x3) << 26)
                        : 0u;
            }
#endif
#ifdef MINENANO_TESTING
            /* Temporary pixel probe: MINENANO_DEBUG_PIXEL=x,y prints every
               input of the shading for that pixel, so an A/B that disagrees on
               one pixel can be explained instead of guessed at. */
            static int dbg_px = -2, dbg_py = -2;
            if (dbg_px == -2) {
                dbg_px = dbg_py = -1;
                const char *spec = getenv("MINENANO_DEBUG_PIXEL");
                if (spec) (void)sscanf(spec, "%d,%d", &dbg_px, &dbg_py);
            }
            static int dbg_frame = -2;
            if (dbg_frame == -2) {
                dbg_frame = -1;
                const char *frame_spec = getenv("MINENANO_DEBUG_RENDER_FRAME");
                if (frame_spec) dbg_frame = atoi(frame_spec);
            }
            const int dbg_here = (x == dbg_px && y == dbg_py &&
                                  (dbg_frame < 0 ||
                                   dbg_frame == testing_draw_frame));
            if (dbg_here) {
                WorldColumnView dbg_view;
                const int dbg_resident =
                    game->world &&
                    world_resolve_column(game->world, hit_bx >> 4,
                                         hit_bz >> 4, &dbg_view) ==
                        WORLD_ACCESS_OK;
                (void)fprintf(stderr,
                              "  pixel(%d,%d): hit %d id %u dist %.4f cell "
                              "(%d,%d,%d) face %d/%d resident %d textured %d "
                              "daylight %.5f face_light %.5f fog %.3f\n",
                              x, y, hit, (unsigned)id, (double)distance,
                              hit_bx, hit_by, hit_bz, face_axis, face_step,
                              dbg_resident,
                              use_texture && distance < ray_lod_distance,
                              (double)sky.daylight,
                              (double)sky.face_light[face_axis][face_step + 1],
                              (double)ray_fog_distance);
            }
#endif
            PROF_ENTER_SHADE();
#ifdef MINENANO_TESTING
            /* SHADE_REST detail: arm timed shade regions for 1 pixel in 64
               while the master switch is on. Colours untouched. */
            shade_detail_active =
                lod_shade_detail && (((x + y * w) & 63) == 0);
#endif
            if (hit) {
#ifdef MINENANO_TESTING
                testing_shade_pixel_probe = dbg_here;
#endif
                color = shade_hit(game, &sky, use_texture, id, face_axis,
                                  face_step, distance, hit_bx, hit_by, hit_bz,
                                  rx, ry, rz);
#ifdef MINENANO_TESTING
                testing_shade_pixel_probe = 0;
                if (dbg_here)
                    (void)fprintf(stderr, "  pixel(%d,%d): colour #%06x\n", x,
                                  y, (unsigned)(color & 0xffffffu));
#endif
                /* Exactly one re-cast behind translucent water; pass_water
                   walks through any further water from the same camera origin
                   so deep pools still show the floor/sky, without recursing. */
                if (block_is_water(id)) {
                    uint8_t back_id;
                    int back_axis = 0, back_step = 0;
                    int bx = 0, by = 0, bz = 0;
                    float back_dist = 0.0f;
                    uint32_t back;
                    int have_back = 0;
#ifdef MINENANO_TESTING
                    LOD_STAT_RAY(water_pixels);
                    water_recast_active = 1;
                    water_recast_prefix = 1;
                    uint64_t wr_start = 0;
                    uint64_t wr_cells_before = 0;
                    int back_found = 0;
                    if (lod_stats_enabled) {
                        wr_start = prof_now_ns();
                        wr_cells_before = lod_stats.water_recast_cells;
                        water_recast_prefix_run = 0;
                    }
#endif
                    /* Resume at the water cell the primary cast stopped in:
                       the cells before the surface were already walked, and
                       re-walking them is exactly the prefix the audit
                       measured. A water hit the distant level produced has no
                       detailed cell to resume from � its coordinates are LOD1
                       cells � so those pixels keep the walk from the camera
                       origin, byte for byte as before. */
                    const CastLanding *const resume =
                        (landing.distant || !water_resume_enabled) ? NULL
                                                                   : &landing;
                    /* A5: if the back surface sits past the fog, its shade is
                       the fog colour by construction (A4), so skip the second
                       shade (AO/resolve/tint/fetch) and compose with haze
                       directly. Climbing UNLOADED is sky, not fog, and must
                       still shade. 0px; derrubar se blend_ab diferir. */
                    recast_active = 1;
                    recast_entered_distant = 0;
                    if (cast_resume(game, rx, ry, rz, resume, &back_id,
                                    &back_axis, &back_step, &back_dist, &bx, &by,
                                    &bz)) {
                        if (fog_amount(back_dist) >= 1.0f &&
                            !(back_id == BLOCK_UNLOADED && ry > 0.0f)) {
                            back = sky.fog_color;
                            {
                                const float vf = void_factor(by);
                                if (vf > 0.0f) {
                                    int wgt = (int)(vf * 256.0f);
                                    if (wgt < 0) wgt = 0;
                                    if (wgt > 256) wgt = 256;
                                    back = lerp_rgb(back, 0x000000u, wgt);
                                }
                            }
                    } else {
                        back = shade_hit(game, &sky, use_texture, back_id,
                                             back_axis, back_step, back_dist,
                                             bx, by, bz, rx, ry, rz);
                    }
                    have_back = 1;
#ifdef MINENANO_TESTING
                        back_found = 1;
#endif
                    } else {
#ifdef MINENANO_TESTING
                        LOD_STAT_RAY(water_back_sky);
#endif
                        back = sky_sample_timed(&sky, game->seed, game->x,
                                                game->y, game->z, rx, ry, rz);
                    }
#ifdef MINENANO_TESTING
                    water_recast_active = 0;
                    if (lod_stats_enabled && wr_start) {
                        lod_stats.ns_water_recast += prof_now_ns() - wr_start;
                        /* Depth class of this re-cast: how many cells the back
                           walk stepped from the water surface inclusive, with
                           the prefix subtracted so a walk that started at the
                           camera and one that resumed at the surface are
                           classified by the same quantity. Only a re-cast
                           that found a back surface is classified; the ones
                           that sampled the sky are counted separately. */
                        const uint64_t back_cells =
                            lod_stats.water_recast_cells - wr_cells_before -
                            water_recast_prefix_run;
                        if (back_found) {
                            if (back_cells <= 2) LOD_STAT_RAY(water_back_near);
                            else if (back_cells >= 16)
                                LOD_STAT_RAY(water_back_deep);
                        }
                    }
#endif
                    recast_active = 0;
                    color = lerp_rgb(color, back, WATER_BLEND);
                    /* Beta shallows: water standing over a near floor reads
                       pale aqua instead of deep blue. Four gates, all
                       load-bearing:
                       - the surface is not fog-saturated (the cap only ever
                         stops past-fog rays, so it cannot have touched this
                         pixel's primary);
                       - the back came from the detailed walk (distant backs
                         are approximate and fog-cap-sensitive);
                       - the back cell sits within 3 cells of the surface
                         cell (true shallows; a same-level shore a hundred
                         blocks out is not one);
                       - daylight (no aqua glow at midnight).
                       Then the tint fires identically with the cap off and
                       on, or not at all. Landing and provenance are
                       untouched — colour only. The tint stays blue-saturated
                       (less milky than the first pass) so shallows read as
                       Beta water over visible sand, not cyan wash. */
                    if (have_back && back_id != BLOCK_UNLOADED &&
                        !recast_entered_distant && fog_amount(distance) < 1.0f &&
                        sky.daylight > 0.35f &&
                        abs(hit_bx - bx) + abs(hit_by - by) + abs(hit_bz - bz) <= 3)
                        color = lerp_rgb(color, 0x63bce4u, 72);
                }
            } else {
                color = sky_sample_timed(&sky, game->seed, game->x, game->y,
                                         game->z, rx, ry, rz);
            }
            PROF_LEAVE_SHADE();
            if (underwater) color = lerp_rgb(color, UNDERWATER, 107);
            row[x] = color;
#ifdef MINENANO_TESTING
            if (lod_source_enabled || lod_land_enabled ||
                unloaded_diagnostic_mode != VOXEL_UNLOADED_DIAG_OFF)
                unloaded_ray_ry[(size_t)y * (size_t)w + (size_t)x] = ry;
#endif
            rx += rt_step_x;
            rz += rt_step_z;
        }
    }

    /* Debris sits between the world and the HUD overlays. */
    if (hud_enabled) draw_break_particles(target, w, h, game);

    /* Mobs ride the same layer: world-space billboards, occluded by terrain,
       drawn before the view model and the HUD. An empty pool draws nothing. */
    if (hud_enabled) draw_mobs(target, w, h, game);

    /* Ground drops sit on the same layer: they bob where the simulation left
       them, and a pool with no live items costs one loop of skips. */
    if (hud_enabled) draw_item_entities(target, w, h, game);

    /* Fired arrows ride the same layer, above the drops so a shot in flight
       is never hidden by the loot under it. */
    if (hud_enabled) draw_arrows(target, w, h, game);

    /* Falling blocks ride above the arrows: a collapse in flight is never
       hidden by what it is about to land on. */
    if (hud_enabled) draw_falling_blocks(target, w, h, game);

    /* Vehicles ride above the debris: a hull is bigger than anything under
       it, and an empty pool costs one loop of skips. */
    if (hud_enabled) draw_vehicles(target, w, h, game);

    /* The first-person view model sits above the world and the debris but
       below the panels, so an open menu never shows a hand behind it. */
    if (hud_enabled && !game->paused && !game->inventory_open &&
        !game->furnace_open && !game->chest_open && !game->crafting_open &&
        !game->dispenser_open)
        draw_held_item(target, w, h, fb->width, fb->height, game);

    if (!native) present_scaled(fb, w, h);

    /* In-game HUD or the open screen. */
    if (hud_enabled) draw_hud(fb, game, tgt_x);
}

void voxel_renderer_draw_boot(Fbdev *fb, const char *title, const char *subtitle) {
    rectangle(fb, 0, 0, fb->width, fb->height, 0x0b1218);
    draw_text_centered(fb, fb->height / 2 - 14, title, TEXT_GOLD, 3);
    draw_text_centered(fb, fb->height / 2 + 14, subtitle, TEXT_WHITE, 1);
}


/* ------------------------------------------------------------------------- */
/* Runtime self-calibration � HARNESS ONLY                                   */
/* ------------------------------------------------------------------------- */

/* Nothing below this line is part of the game. There is no calibration screen,
   button or `Game` field: the only caller of these functions is a benchmark
   tool or a debug harness that links `src/game/calib.c` and drives the stages
   itself, and the docs that quote a device profile
   (docs/NANO_PERFORMANCE_PROFILE.md) say so. The code stays in the renderer
   because the host tools that re-measure the device use it, not because the
   game does. */

/* Chunk sizes: the work one `voxel_renderer_calibrate` call does before the
   caller gets to look at the clock, redraw and decide whether to keep going.
   Sized so a chunk stays well below a frame on the slowest target � a chunk
   that overran the budget would make the caller stop responding, which is the
   one thing a self-measuring harness must not do. */
#define CALIB_PIXEL_CHUNK 8192u
#define CALIB_SHADE_CHUNK 8192u
#define CALIB_TEXEL_CHUNK 4096u
#define CALIB_LOOKUP_CHUNK 4096u
#define CALIB_PROBE_CHUNK 2048u
#define CALIB_DDA_CHUNK 2048u
#define CALIB_DDA_RAY_STEPS 64u
#define CALIB_CAST_CHUNK 32u
#define CALIB_SECTION_CHUNK 512u
#define CALIB_ENTRY_CHUNK 1024u
#define CALIB_BLEND_CHUNK 8192u

/* Advances the direction used by the walk stages, one chunk at a time. It is
   never reset: what matters is that the mean is taken over many directions,
   not which one a given chunk happened to start on. */
static uint32_t calib_cursor;
/* Keeps the measured computations observable so the compiler cannot delete
   them, which is how a microbenchmark reports an impossible number. */
static volatile uint32_t calib_hud_sink;
/* The stage whose setup has been run, or -1. `voxel_renderer_calibrate`
   refuses to measure a stage that was not prepared for it, so "no setup inside
   the timed region" is enforced by the call graph and not by a comment. */
static int calib_prepared = -1;
/* Resident column the entry-test stage reads its tables from, resolved once
   in prepare (outside the clock) rather than per chunk. Invalid without a
   world, which is what makes the stage unavailable instead of free. */
static WorldColumnView calib_entry_view;
static int calib_entry_view_ok = 0;

static const char *const calib_renderer_names[VOXEL_CALIB_RENDERER_COUNT] = {
    "PIXEL FILL", "SHADE PIXEL", "TEXTURE", "WORLD LOOKUP", "LOD PROBE",
    "DDA STEP", "CAST RAY", "SECTION SKIP", "ENTRY TEST", "WATER BLEND",
    "FRAME LOD OFF", "FRAME LOD ON"
};
static const char *const calib_renderer_units[VOXEL_CALIB_RENDERER_COUNT] = {
    "PIXEL", "PIXEL", "TEXEL", "LOOKUP", "PROBE", "CELL", "RAY", "JUMP",
    "TEST", "BLEND", "FRAME", "FRAME"
};
static const char *const calib_renderer_keys[VOXEL_CALIB_RENDERER_COUNT] = {
    "pixel_ns", "shade_ns", "texture_ns", "world_lookup_ns", "lod_probe_ns",
    "dda_ns", "cast_ns", "section_skip_ns", "entry_test_ns", "water_blend_ns",
    "frame_lod0_ns", "frame_lod1_ns"
};

const char *voxel_renderer_calibrate_name(int stage) {
    if (stage < 0 || stage >= VOXEL_CALIB_RENDERER_COUNT) return "?";
    return calib_renderer_names[stage];
}

const char *voxel_renderer_calibrate_unit(int stage) {
    if (stage < 0 || stage >= VOXEL_CALIB_RENDERER_COUNT) return "";
    return calib_renderer_units[stage];
}

const char *voxel_renderer_calibrate_key(int stage) {
    if (stage < 0 || stage >= VOXEL_CALIB_RENDERER_COUNT) return "unknown_ns";
    return calib_renderer_keys[stage];
}

/* One pixel written through the buffer the frame pass writes to. */
static int calib_pixel_chunk(Fbdev *fb, uint32_t *units) {
    if (!fb || !fb->pixels || fb->width <= 0 || fb->height <= 0) return 0;
    const uint32_t total = (uint32_t)(fb->width * fb->height);
    uint32_t index = calib_cursor % total;
    for (uint32_t i = 0; i < CALIB_PIXEL_CHUNK; ++i) {
        fb->pixels[index] = calib_mix32(index + 0x9e37u) & 0x00ffffffu;
        if (++index == total) index = 0;
    }
    calib_cursor = index;
    *units = CALIB_PIXEL_CHUNK;
    return 1;
}

/* One shaded pixel: the light/fog/clamp arithmetic `shade()` performs on every
   pixel of every frame, textured or not. Measured on its own because it is
   hidden inside `shade_hit` and cannot be seen from the cell counts � and
   because leaving it out is what made the first version of the calibrated
   model land 40% under the frame it was predicting. */
static int calib_shade_chunk(uint32_t *units) {
    uint32_t acc = 0;
    for (uint32_t i = 0; i < CALIB_SHADE_CHUNK; ++i) {
        const uint32_t r = calib_mix32(calib_cursor + i);
        const Color base = {(uint8_t)r, (uint8_t)(r >> 8), (uint8_t)(r >> 16)};
        const float light = 0.55f + (float)(r & 63u) * 0.007f;
        const float fog = (float)((r >> 6) & 127u) * 0.0078f;
        acc += shade(base, light, fog, 0x93b4d6u);
    }
    calib_cursor += CALIB_SHADE_CHUNK;
    calib_hud_sink = acc;
    *units = CALIB_SHADE_CHUNK;
    return 1;
}

/* One atlas fetch plus the cutout alpha read that every cutout face pays.
   Tile, texel and alpha all come from the mix, so the sample cannot be hoisted
   out of the loop and the cache does not see one hot tile. */
_Static_assert(((ATLAS_COLUMNS * ATLAS_ROWS) & (ATLAS_COLUMNS * ATLAS_ROWS - 1)) == 0,
               "the calibration texture walk masks the tile index, so the tile "
               "count must be a power of two");

static int calib_texture_chunk(uint32_t *units) {
    if (!atlas_loaded) return 0;
    /* The tile index is masked rather than divided, which only holds while the
       atlas grid is a power of two. The assert above this function is what
       keeps that a checked fact instead of a comment. */
    const unsigned tiles = (unsigned)(ATLAS_COLUMNS * ATLAS_ROWS);
    uint32_t acc = 0;
    for (uint32_t i = 0; i < CALIB_TEXEL_CHUNK; ++i) {
        const uint32_t r = calib_mix32(calib_cursor + i);
        const unsigned tile = r & (tiles - 1u);
        const int tx = (int)((r >> 9) & 15u);
        const int ty = (int)((r >> 17) & 15u);
        const Color sample = atlas_sample(tile, tx, ty);
        acc += (uint32_t)sample.r + (uint32_t)atlas_alpha(tile, tx, ty);
    }
    calib_cursor += CALIB_TEXEL_CHUNK;
    calib_hud_sink = acc;
    *units = CALIB_TEXEL_CHUNK;
    return 1;
}

/* One block read through the world layer. The coordinates stay inside the
   resident window so the number describes the hit path and not the miss path,
   which costs a different amount and only happens at the border. */
static int calib_lookup_chunk(const Game *game, uint32_t *units) {
    if (!game->world) return 0;
    const int base_x = minenano_floorf(game->x);
    const int base_z = minenano_floorf(game->z);
    uint32_t acc = 0;
    for (uint32_t i = 0; i < CALIB_LOOKUP_CHUNK; ++i) {
        const uint32_t r = calib_mix32(calib_cursor + i);
        const int x = base_x + (int)(r & 31u) - 16;
        const int z = base_z + (int)((r >> 8) & 31u) - 16;
        const int y = (int)((r >> 16) & 127u);
        uint8_t block = BLOCK_AIR;
        if (world_get_block(game->world, x, y, z, &block) == WORLD_ACCESS_OK)
            acc += block;
    }
    calib_cursor += CALIB_LOOKUP_CHUNK;
    calib_hud_sink = acc;
    *units = CALIB_LOOKUP_CHUNK;
    return 1;
}

/* One distant probe, resolved with the same single chunk lookup the LOD1 walk
   uses so the occupancy flag is part of the measured cost. */
static int calib_probe_chunk(const Game *game, uint32_t *units) {
    if (!game->lod) return 0;
    const int base_x =
        world_floor_div(minenano_floorf(game->x), LOD1_CELL);
    const int base_z =
        world_floor_div(minenano_floorf(game->z), LOD1_CELL);
    uint32_t acc = 0;
    for (uint32_t i = 0; i < CALIB_PROBE_CHUNK; ++i) {
        const uint32_t r = calib_mix32(calib_cursor + i);
        const int cx = base_x + (int)(r & 31u) - 16;
        const int cz = base_z + (int)((r >> 8) & 31u) - 16;
        const int cy = (int)((r >> 16) & 63u);
        int section_empty = 0;
        const uint8_t cell = lod1_probe(game->lod, cx, cy, cz, &section_empty);
        acc += (uint32_t)cell + (uint32_t)section_empty;
    }
    calib_cursor += CALIB_PROBE_CHUNK;
    calib_hud_sink = acc;
    *units = CALIB_PROBE_CHUNK;
    return 1;
}

/* Advances `steps` cells of the detailed DDA and returns how many steps stayed
   inside the finite world. The arithmetic is the inner loop of `cast_impl`
   step for step � incremental t, the same axis tie-break, the same
   section-local index rebuild � because the unit being measured is the
   per-cell cost of that loop. It is a standalone walk rather than a call into
   `cast_impl` because a chunk has to be a fixed number of steps; the cast
   stage beside it measures the real entry point, and the two together are the
   cross-check that this loop has not drifted away from it. */
static uint32_t calib_dda_walk(int x, int y, int z, float px, float py, float pz,
                               float rx, float ry, float rz, uint32_t steps,
                               uint32_t *index_sink) {
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx = rx < 0.0f ? (px - (float)x) * ddx : ((float)x + 1.0f - px) * ddx;
    float ty = ry < 0.0f ? (py - (float)y) * ddy : ((float)y + 1.0f - py) * ddy;
    float tz = rz < 0.0f ? (pz - (float)z) * ddz : ((float)z + 1.0f - pz) * ddz;
    uint32_t advanced = 0;
    for (uint32_t step = 0; step < steps; ++step) {
        if (tx < ty && tx < tz) {
            x += sx; tx += ddx;
        } else if (ty < tz) {
            y += sy; ty += ddy;
        } else {
            z += sz; tz += ddz;
        }
        if (!world_in_x(x) || y < 0 || y >= WORLD_HEIGHT ||
            !world_in_z(z))
            break;
        *index_sink += (uint32_t)((size_t)(y & 15) * 256 +
                                  (size_t)(z & 15) * 16 + (size_t)(x & 15) +
                                  (size_t)(y >> 4) *
                                      (size_t)WORLD_SECTION_BLOCKS);
        ++advanced;
    }
    return advanced;
}

/* A small fan of directions around the camera's forward axis, so all three
   axes and both signs are exercised instead of one axis taking every step.

   **The fan is built in `voxel_renderer_calibrate_prepare`, and this file
   refuses to measure a stage that was not prepared.** That rule took two
   attempts, and the first real device profile is what exposed the need for the
   second: it reported 569 ns for one empty-section jump on a Cortex-A7, which
   is not the cost of the handful of multiplies and divides the jump performs.
   The original harness called `sinf`/`cosf` four times per measured *ray* � and
   once per measured *jump* � inside the timed region. Moving the fan to the top
   of the chunk only narrowed it to once per 32 rays, because the timer belongs
   to the caller: whatever a stage does first is counted as the stage. The frame
   loop computes four transcendentals per *frame*. */
#define CALIB_DIRECTIONS 8
static float calib_dirs[CALIB_DIRECTIONS][3];

/* The Game the frame stages draw. Built by prepare, untimed, so that neither
   the calibration panel nor the copy that suppresses it is part of the frame
   being measured. It is 4,208 bytes � about 2.9 us on the RG Nano, which is
   0.005% of a 57.8 ms frame. Small, but small is not the same as outside the
   clock, and the rule has to hold without an argument about magnitude. */
static Game calib_frame_probe;

void voxel_renderer_calibrate_prepare(int stage, const Game *game, Fbdev *fb) {
    (void)fb;
    calib_prepared = stage;
    if (!game) return;
    if (stage == VOXEL_CALIB_DDA || stage == VOXEL_CALIB_CAST ||
        stage == VOXEL_CALIB_SECTION_SKIP || stage == VOXEL_CALIB_ENTRY_TEST) {
        for (int i = 0; i < CALIB_DIRECTIONS; ++i) {
            const float spread = ((float)i - 3.5f) * 0.09f;
            const float pitch = game->pitch + (float)((i * 5) % 7 - 3) * 0.05f;
            const float cos_p = cosf(pitch);
            calib_dirs[i][0] = sinf(game->yaw + spread) * cos_p;
            calib_dirs[i][1] = sinf(pitch);
            calib_dirs[i][2] = cosf(game->yaw + spread) * cos_p;
        }
        /* The entry-test stage reads live section tables, so its column is
           resolved here � outside the clock � and the chunk refuses to run
           when there is no resident world rather than timing lookups. */
        calib_entry_view_ok = 0;
        if (stage == VOXEL_CALIB_ENTRY_TEST && game->world) {
            if (world_resolve_column(game->world,
                                     minenano_floorf(game->x) >> 4,
                                     minenano_floorf(game->z) >> 4,
                                     &calib_entry_view) == WORLD_ACCESS_OK)
                calib_entry_view_ok = 1;
        }
        return;
    }
    if (stage == VOXEL_CALIB_FRAME_LOD0 || stage == VOXEL_CALIB_FRAME_LOD1) {
        /* A whole-frame stage has to measure a plain world frame, so the probe
           copy clears every overlay state a menu or panel would otherwise draw
           into the timed region. */
        calib_frame_probe = *game;
        calib_frame_probe.main_menu = 0;
        calib_frame_probe.paused = 0;
        calib_frame_probe.inventory_open = 0;
        calib_frame_probe.furnace_open = 0;
        calib_frame_probe.crafting_open = 0;
        voxel_renderer_set_lod_enabled(stage == VOXEL_CALIB_FRAME_LOD1);
    }
}

/* The renderer configuration the frame stages are measuring under. Published so
   the profile can record it: a frame time without the ray budget, the fog, the
   distant distance and the skip setting is not interpretable, and on the device
   SHORT and FAR differ by more than a factor of two. */
/* The fog law's reciprocal, published for the invariant test: ray_fog_distance
   has exactly two writers and both must move it, or the pixels are shaded
   under one fog while the distant walk's cap classifies against another. */
float voxel_renderer_get_inv_fog_distance(void) {
    return ray_inv_fog;
}

void voxel_renderer_calibrate_config(int *steps, float *fog,
                                     float *lod_distance, int *section_skip) {
    if (steps) *steps = ray_max_steps;
    if (fog) *fog = ray_fog_distance;
    if (lod_distance) *lod_distance = ray_lod_distance;
    if (section_skip) *section_skip = section_skip_enabled ? 1 : 0;
}

static const float *calib_next_direction(void) {
    return calib_dirs[calib_cursor++ % CALIB_DIRECTIONS];
}

static int calib_dda_chunk(const Game *game, uint32_t *units) {
    const float px = game->x, py = game->y, pz = game->z;
    const int start_x = minenano_floorf(px);
    const int start_y = minenano_floorf(py);
    const int start_z = minenano_floorf(pz);
    if (!world_in_x(start_x) || start_y < 0 ||
        start_y >= WORLD_HEIGHT || !world_in_z(start_z))
        return 0;
    uint32_t index_sink = 0;
    uint32_t done = 0;
    /* A ray that leaves the finite world contributes nothing, so the walk is
       retried from the camera with the next direction rather than reported as
       an unavailable stage: standing on a border is a position, not a fault. */
    for (uint32_t attempt = 0; attempt < 256 && done < CALIB_DDA_CHUNK;
         ++attempt) {
        const float *dir = calib_next_direction();
        done += calib_dda_walk(start_x, start_y, start_z, px, py, pz, dir[0],
                               dir[1], dir[2], CALIB_DDA_RAY_STEPS,
                               &index_sink);
    }
    calib_hud_sink = index_sink;
    if (done == 0) return 0;
    *units = done;
    return 1;
}

/* One real cast(): the detailed walk, the LOD1 handoff and the distant walk,
   exactly as the frame runs them, without the shading. Measured per ray, so
   it is a cross-check on the per-cell figure and not a model input. */
static int calib_cast_chunk(const Game *game, uint32_t *units) {
    uint32_t hits = 0;
    for (uint32_t i = 0; i < CALIB_CAST_CHUNK; ++i) {
        const float *direction = calib_next_direction();
        uint8_t block = BLOCK_AIR;
        int axis = 0, dir = 1, bx = 0, by = 0, bz = 0;
        float distance = 0.0f;
        hits += (uint32_t)cast(game, direction[0], direction[1], direction[2], 1,
                               NULL, &block, &axis, &dir, &distance, &bx, &by,
                               &bz);
    }
    calib_hud_sink = hits;
    *units = CALIB_CAST_CHUNK;
    return 1;
}

/* One empty-section jump, which is the arithmetic the detailed walk runs when
   it lands in a section flagged all-air: three exit-plane solves, the
   tie-break, the strict-progress guard, the three re-floors and the
   incremental-t rebuild. The host measured the whole optimisation as worth
   -3.46 ms on `relief`; whether it is worth its own cost on a Cortex-A7 is a
   question only this figure can answer. */
static int calib_section_chunk(const Game *game, uint32_t *units) {
    const float px = game->x, py = game->y, pz = game->z;
    float acc = 0.0f;
    for (uint32_t i = 0; i < CALIB_SECTION_CHUNK; ++i) {
        const float *direction = calib_next_direction();
        const float rx = direction[0], ry = direction[1], rz = direction[2];
        const int x = minenano_floorf(px) & ~15;
        const int y = minenano_floorf(py) & ~15;
        const int z = minenano_floorf(pz) & ~15;
        float bx = 1.0e30f, by = 1.0e30f, bz = 1.0e30f;
        if (rx > 0.0f) bx = ((float)(x + 16) - px) / rx;
        else if (rx < 0.0f) bx = ((float)x - px) / rx;
        if (ry > 0.0f) by = ((float)(y + 16) - py) / ry;
        else if (ry < 0.0f) by = ((float)y - py) / ry;
        if (rz > 0.0f) bz = ((float)(z + 16) - pz) / rz;
        else if (rz < 0.0f) bz = ((float)z - pz) / rz;
        int axis;
        if (bx < by && bx < bz) axis = 0;
        else if (by < bz) axis = 1;
        else axis = 2;
        const float exit_t = axis == 0 ? bx : (axis == 1 ? by : bz);
        if (!(exit_t > 0.0f)) continue;
        int nx, ny, nz;
        if (axis == 0) {
            nx = rx > 0.0f ? x + 16 : x - 1;
            ny = minenano_floorf(py + ry * exit_t);
            nz = minenano_floorf(pz + rz * exit_t);
        } else if (axis == 1) {
            ny = ry > 0.0f ? y + 16 : y - 1;
            nx = minenano_floorf(px + rx * exit_t);
            nz = minenano_floorf(pz + rz * exit_t);
        } else {
            nz = rz > 0.0f ? z + 16 : z - 1;
            nx = minenano_floorf(px + rx * exit_t);
            ny = minenano_floorf(py + ry * exit_t);
        }
        const float ttx = rx < 0.0f ? (px - (float)nx) / rx
                                    : ((float)nx + 1.0f - px) / rx;
        const float tty = ry < 0.0f ? (py - (float)ny) / ry
                                    : ((float)ny + 1.0f - py) / ry;
        const float ttz = rz < 0.0f ? (pz - (float)nz) / rz
                                    : ((float)nz + 1.0f - pz) / rz;
        acc += exit_t + ttx + tty + ttz + (float)(nx + ny + nz);
    }
        calib_hud_sink = (uint32_t)acc;
    *units = CALIB_SECTION_CHUNK;
    return 1;
}

/* One section-entry vertical interval test, mirroring the decision in
   `cast_impl`: the three occupancy loads, the band compares, the away/level
   fast path, and � on the toward path only � the exit-time mults off the
   precomputed step reciprocals plus the Y-at-exit margin check. No divisions,
   no floors, no column resolve (the column was resolved in prepare); what is
   timed is the decision the walk runs once per section traversal. The
   simulation that follows a skip is priced by the DDA stage instead, and
   `entry_cells_saved` in the host counters says how many steps it covered. */
static int calib_entry_chunk(const Game *game, uint32_t *units) {
    if (!calib_entry_view_ok || !game) return 0;
    const WorldColumnView *view = &calib_entry_view;
    if (!view->section_empty || !view->section_min || !view->section_max)
        return 0;
    const float py = game->y;
    uint32_t acc = 0;
    for (uint32_t i = 0; i < CALIB_ENTRY_CHUNK; ++i) {
        const float *direction = calib_next_direction();
        const float rx = direction[0], ry = direction[1],
                    rz = direction[2];
        const uint32_t m = calib_mix32(calib_cursor + i * 3u);
        const int sec = (int)(m & 7u);
        const int y = sec * 16 + (int)((m >> 8) & 15u);
        const int empty = view->section_empty[sec] != 0;
        int skip = 0;
        float yexit = (float)y;
        if (!empty) {
            const int gmin = sec * 16 + (int)view->section_min[sec];
            const int gmax = sec * 16 + (int)view->section_max[sec];
            if (y < gmin || y > gmax) {
                const int above = y > gmax;
                if (ry == 0.0f || (above && ry > 0.0f) ||
                    (!above && ry < 0.0f)) {
                    skip = 1;
                } else {
                    /* Representative live DDA state: normal-range floats, so
                       the mults cost what the walk's mults cost (no
                       denormals, no zeros that would skip lanes). */
                    const float tx = 12.5f, ty = 3.25f, tz = 7.75f;
                    const float ddx = 0.8f, ddy = 2.1f, ddz = 1.2f;
                    const int x = view->chunk_x * 16 + (int)(m & 15u);
                    const int z = view->chunk_z * 16 +
                                  (int)((m >> 16) & 15u);
                    const int sx0 = x & ~15, sy0 = y & ~15, sz0 = z & ~15;
                    const int enx = rx > 0.0f ? (sx0 + 16 - x) : (x - sx0 + 1);
                    const int eny = ry > 0.0f ? (sy0 + 16 - y) : (y - sy0 + 1);
                    const int enz = rz > 0.0f ? (sz0 + 16 - z) : (z - sz0 + 1);
                    float etx = 1.0e30f, ety = 1.0e30f, etz = 1.0e30f;
                    if (rx != 0.0f && enx > 0)
                        etx = tx + (float)(enx - 1) * ddx;
                    if (ry != 0.0f && eny > 0)
                        ety = ty + (float)(eny - 1) * ddy;
                    if (rz != 0.0f && enz > 0)
                        etz = tz + (float)(enz - 1) * ddz;
                    float texit = etx;
                    if (ety < texit) texit = ety;
                    if (etz < texit) texit = etz;
                    yexit = py + ry * texit;
                    if (above) {
                        if (yexit >= (float)(gmax + 1) + 1.0e-4f) skip = 1;
                    } else {
                        if (yexit <= (float)gmin - 1.0e-4f) skip = 1;
                    }
                }
            }
        }
        acc += (uint32_t)skip + (uint32_t)(yexit * 8.0f) + (uint32_t)m;
    }
    calib_hud_sink = acc;
    *units = CALIB_ENTRY_CHUNK;
    return 1;
}

/* One water back-surface blend: the `lerp_rgb` body with the shipping
   `WATER_BLEND` weight, over scattered color pairs. Pure CPU (no world), so
   this stage runs on a bare machine where the walk stages report
   unavailable. Priced against the host's `water_pixels` counter. */
static int calib_blend_chunk(uint32_t *units) {
    uint32_t acc = 0;
    for (uint32_t i = 0; i < CALIB_BLEND_CHUNK; ++i) {
        const uint32_t r0 = calib_mix32(calib_cursor + i);
        const uint32_t r1 = calib_mix32(calib_cursor + i * 5u + 1u);
        const int back = 256 - WATER_BLEND;
        const int rr = ((((int)((r0 >> 16) & 0xffu)) * back) +
                        (((int)((r1 >> 16) & 0xffu)) * WATER_BLEND)) >> 8;
        const int gg = ((((int)((r0 >> 8) & 0xffu)) * back) +
                        (((int)((r1 >> 8) & 0xffu)) * WATER_BLEND)) >> 8;
        const int bb = ((((int)(r0 & 0xffu)) * back) +
                        (((int)(r1 & 0xffu)) * WATER_BLEND)) >> 8;
        acc += (uint32_t)(rr + gg + bb);
    }
    calib_cursor += CALIB_BLEND_CHUNK;
    calib_hud_sink = acc;
    *units = CALIB_BLEND_CHUNK;
    return 1;
}

/* One whole frame through the real draw path, at the shipping render
   distance, with the distant level forced off or on.

   Nothing in here is setup. The probe Game, the panel suppression and the LOD
   switch are all built by `voxel_renderer_calibrate_prepare` before the caller
   starts its clock, so the number this returns is the draw path and not the
   draw path plus the bookkeeping around it. */
static int calib_frame_chunk(const Game *game, Fbdev *fb, int lod_on,
                             uint32_t *units) {
    if (!fb || !fb->pixels) return 0;
    /* The frame being measured is the frame the game draws, and that needs a
       resident world; without one there is nothing to report but a shrug. */
    if (!game->world) return 0;
    if (lod_on && !game->lod) return 0;
    voxel_renderer_draw(fb, &calib_frame_probe);
    *units = 1;
    return 1;
}

int voxel_renderer_calibrate(int stage, const Game *game, Fbdev *fb,
                             uint32_t *units_done) {
    if (!game || !units_done) return 0;
    *units_done = 0;
    /* The caller must have run this stage's setup before it started its clock,
       or the per-unit figure would include that setup. Returning 0 marks the
       stage unavailable, which the profile writes as a named gap � a visible
       failure instead of a quiet one. */
    if (stage != calib_prepared) return 0;
    switch (stage) {
        case VOXEL_CALIB_PIXEL:
            return calib_pixel_chunk(fb, units_done);
        case VOXEL_CALIB_SHADE:
            return calib_shade_chunk(units_done);
        case VOXEL_CALIB_TEXTURE:
            return calib_texture_chunk(units_done);
        case VOXEL_CALIB_WORLD_LOOKUP:
            return calib_lookup_chunk(game, units_done);
        case VOXEL_CALIB_LOD_PROBE:
            return calib_probe_chunk(game, units_done);
        case VOXEL_CALIB_DDA:
            return calib_dda_chunk(game, units_done);
        case VOXEL_CALIB_CAST:
            return calib_cast_chunk(game, units_done);
        case VOXEL_CALIB_SECTION_SKIP:
            return calib_section_chunk(game, units_done);
        case VOXEL_CALIB_ENTRY_TEST:
            return calib_entry_chunk(game, units_done);
        case VOXEL_CALIB_WATER_BLEND:
            return calib_blend_chunk(units_done);
        case VOXEL_CALIB_FRAME_LOD0:
            return calib_frame_chunk(game, fb, 0, units_done);
        case VOXEL_CALIB_FRAME_LOD1:
            return calib_frame_chunk(game, fb, 1, units_done);
        default:
            return 0;
    }
}

#ifdef MINENANO_TESTING
/* One real ray � detailed window, handoff, LOD1 traversal, all of it � without
   rendering a frame, so a test can assert on the exact landing cell. */
int voxel_renderer_debug_cast(const Game *game, float rx, float ry, float rz,
                              int pass_water, uint8_t *block, int *face_axis,
                              int *face_step, float *distance, int *hit_bx,
                              int *hit_by, int *hit_bz) {
    return cast(game, rx, ry, rz, pass_water, NULL, block, face_axis, face_step,
                distance, hit_bx, hit_by, hit_bz);
}

int voxel_renderer_debug_lod1_cell_opaque(const Game *game, uint8_t block,
                                          float rx, float ry, float rz,
                                          int block_x, int block_y,
                                          int block_z) {
    if (!game || !atlas_loaded || !atlas_is_rgba || !block_is_cutout(block))
        return 1;
    const float origin[3] = {game->x, game->y, game->z};
    const float direction[3] = {rx, ry, rz};
    const float low[3] = {(float)block_x, (float)block_y, (float)block_z};
    const float high[3] = {low[0] + (float)LOD1_CELL,
                           low[1] + (float)LOD1_CELL,
                           low[2] + (float)LOD1_CELL};
    float enter = -1.0e30f, leave = 1.0e30f;
    int axis = -1;
    for (int a = 0; a < 3; ++a) {
        if (direction[a] == 0.0f) {
            if (origin[a] < low[a] || origin[a] > high[a]) return 0;
            continue;
        }
        float near_t = (low[a] - origin[a]) / direction[a];
        float far_t = (high[a] - origin[a]) / direction[a];
        if (near_t > far_t) {
            const float swap = near_t;
            near_t = far_t;
            far_t = swap;
        }
        /* The production DDA resolves exact corner ties in Z, then Y, then X. */
        if (near_t >= enter) {
            enter = near_t;
            axis = a;
        }
        if (far_t < leave) leave = far_t;
    }
    if (axis < 0 || leave < fmaxf(enter, 0.0f)) return 0;
    if (enter < 0.0f) return 1;
    const int step = direction[axis] > 0.0f ? 1 : -1;
    int tx = 0, ty = 0;
    face_uv(game, rx, ry, rz, axis, enter, &tx, &ty);
    return atlas_alpha(tile_for_block(block, axis, step), tx, ty) >= 128;
}
#endif
