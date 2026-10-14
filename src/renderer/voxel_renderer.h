#ifndef MINENANO_VOXEL_RENDERER_H
#define MINENANO_VOXEL_RENDERER_H

#include <stdint.h>

#include "fbdev.h"
#include "game.h"

int voxel_renderer_load_atlas(const char *path);
/* Optional original visual catalog. Disabled by default; callers opt in only
   after measuring the additional RG Nano memory and frame cost. Sheets load
   on demand and invalid/missing sheets leave the existing renderer in place. */
int voxel_renderer_enable_visual_catalog(const char *directory);
void voxel_renderer_disable_visual_catalog(void);
uint32_t voxel_renderer_visual_catalog_bytes(void);
void voxel_renderer_draw(Fbdev *fb, const Game *game);
/* Internal render resolution, clamped to the supported range. */
void voxel_renderer_set_size(int width, int height);
int voxel_renderer_width(void);
int voxel_renderer_height(void);
void voxel_renderer_draw_boot(Fbdev *fb, const char *title, const char *subtitle);
/* Profiling hook: pins the ray budget so a harness can sweep step / fog / LOD
   values without rebuilding. Pass steps <= 0 to hand control back to the
   render-distance presets. The game never calls this. */
void voxel_renderer_set_ray_budget(int steps, float fog, float lod);
/* Correctness guard for the empty-section skip: disabling it must produce a
   byte-identical frame. The game never calls this. */
void voxel_renderer_set_section_skip(int enabled);
/* LOD1 occupancy skip. On in every shipping build. Off exists so a test can
   render the same view both ways and require byte-identical frames, which is
   the correctness argument for the flag it reads. The game never calls this. */
void voxel_renderer_set_lod1_section_skip(int enabled);
/* LOD1 chunk-resolution cache. On in every shipping build; the off path runs
   the plain lod1_probe so a test can require a byte-identical frame. The game
   never calls this. */
void voxel_renderer_set_lod1_probe_cache(int enabled);
/* LOD1 post-fog cap. DEFAULT ON (adopted: 0 differing pixels over the twelve
   preview scenes, work removed in every terrain scene). Stops a LEVEL OR
   DESCENDING distant ray once its distance
   has reached the point where shade_hit clamps the fog to MAX_FOG — from
   there on any solid hit paints exactly the fog colour, which is what the
   stopped ray reports instead. Climbing rays (ry > 0) are never capped: for
   them BLOCK_UNLOADED samples the sky, and a distant terrain hit would have
   painted the fog colour, so exempting them is the difference between "same
   colour" and "sky instead of horizon". The game never calls this. */
void voxel_renderer_set_lod1_post_fog_cap(int enabled);
/* Distant-traversal switch. The game leaves it on; a benchmark flips it to
   compare the horizon with and without LOD1. Off reproduces the pre-LOD
   behaviour exactly: a ray that leaves the detailed window stops in haze,
   never in sky — otherwise the A/B would compare two different questions. */
void voxel_renderer_set_lod_enabled(int enabled);
/* Biome-border tint blending (default ON). Off restores the single-column
   tint so a test can prove interiors identical and count border pixels. */
void voxel_renderer_set_biome_blend(int enabled);
/* LOD2 gap fallback (shipping, DEFAULT ON). Off, the frame is bit-identical
   to the frozen LOD1 baseline: the flag is checked only on the LOD1 haze
   path. On, LOD1 cache gaps get a second chance in LOD2 space (sliced
   streaming, window suppression, idle-time fill — see lod2.h). Past the
   LOD2 window the ray accepts the haze unless the harness-only LOD34 switch
   continues it in pure derivation space. The game enables the cache when
   this is on (main.c); harnesses that never create one render exactly as
   before. */
void voxel_renderer_set_lod2_enabled(int enabled);
int voxel_renderer_lod2_enabled(void);
/* Prototype counters (not part of LodStats, so the frozen LOD1 accounting is
   untouched): rays that entered cast_lod2, cells walked, terrain hits
   returned, and LOD2 cache gaps. */
typedef struct {
    uint64_t rays;
    uint64_t cells;
    uint64_t hits;
    uint64_t unknowns;
} Lod2Stats;
void voxel_renderer_reset_lod2_stats(void);
void voxel_renderer_get_lod2_stats(Lod2Stats *out);
/* LOD3/LOD4 counters (same shape, separate struct so the frozen LOD1/LOD2
   accounting is untouched): entries, pure cells derived, and terrain hits
   per level. Expect single digits on real scenes — the fog cap admits only
   climbing rays past the LOD2 window. */
typedef struct {
    uint64_t rays3;
    uint64_t cells3;
    uint64_t hits3;
    uint64_t rays4;
    uint64_t cells4;
    uint64_t hits4;
} Lod34Stats;
void voxel_renderer_reset_lod34_stats(void);
void voxel_renderer_get_lod34_stats(Lod34Stats *out);
/* LOD3/LOD4 sampling switch (harness only, DEFAULT OFF). On, rays past the
   LOD2 window continue in pure-derivation space; off, they accept the haze
   exactly as before the levels existed (one integer check). Shipping leaves
   it off: measured 79.5k pure cells (~350 ms host) on the `far` scene for
   pixels the fog saturates anyway — the derivation stays as tested reserve
   for a future fog extension. The game never calls this. */
void voxel_renderer_set_lod34_enabled(int enabled);
int voxel_renderer_lod34_enabled(void);
/* LOD2 early handoff (FASE 2, ADOPTED as the LOD2 path, DEFAULT ON).
   OFF (A) = restart fallback: LOD2 re-walks from the camera. ON (B) =
   continuation from the LOD1 giveup cell (entry rewind + fresh per-cell
   evaluation, remaining budget = LOD2_MAX_STEPS minus camera-to-giveup
   Manhattan distance). Proven: 0 px over 12 scenes, 777,600-ray
   equivalence (0 structural, entry-estimate ulp <= 34), 3-28x fewer LOD2
   cells, -5..-8 ms host vs restart. lod2_enabled (default OFF) still
   gates everything, so shipping frames are unchanged. The game never
   calls this; OFF exists only for A/B reruns. */
void voxel_renderer_set_lod2_early_handoff(int enabled);
int voxel_renderer_lod2_early_handoff_enabled(void);
/* LOD2 replacement (FASE 3, test-only, DEFAULT OFF). ON: a level or
   descending LOD1 ray hands to LOD2 continuation once its camera distance
   reaches lod2_replacement_start blocks — the rest of the LOD1 walk in
   that range never runs (SUBSTITUI, not after). Climbing rays are exempt
   (skyline sensitivity, same reason as the fog cap). The LOD1 algorithm
   itself is untouched: one flag-gated exit reusing the early-handoff
   continuation with the live travelled distance. OFF (default) is the
   adopted fallback behavior. The game never calls these. */
void voxel_renderer_set_lod2_replacement(int enabled);
int voxel_renderer_lod2_replacement_enabled(void);
void voxel_renderer_set_lod2_replacement_start(float blocks);
float voxel_renderer_lod2_replacement_start(void);

/* ------------------------------------------------------------------------- */
/* Runtime self-calibration — HARNESS ONLY                                   */
/* ------------------------------------------------------------------------- */

/* These measure the device's own cost per unit of work. They are NOT a game
   feature: there is no calibration screen, menu entry, `Game` field or user
   flow, and the game never calls any of them. The only callers are
   `src/game/calib.c` (driven by a debug build or a benchmark tool) and the
   host audit tools. One call runs one bounded chunk of `stage` and writes how
   many units it completed to `units_done`; it returns 0 when the stage cannot
   run here (no world, no atlas, no LOD cache), which the caller reports as
   unavailable instead of as a free primitive. The results go into
   nano_profile.txt as DEVICE nanoseconds per unit; the automated benchmark's
   --target=nano mode multiplies them by a host run's work counters, which is
   a calibrated model and not a measurement. See docs/NANO_PERFORMANCE_PROFILE.md. */
/* The per-unit stages compose into the model terms:

       pixels x (pixel + shade)  +  cells x dda  +  texels x texture

   which is why they are measured separately and in this order: the three
   per-pixel terms are what a shaded pixel costs, the per-cell term is what
   the traversal costs, and the frame stages at the end are the end-to-end
   check on all of them together. src/game/calib.h mirrors this list, and the
   static assert there is what keeps the two the same length. */
enum {
    VOXEL_CALIB_PIXEL = 0,    /* one pixel stored */
    VOXEL_CALIB_SHADE,        /* one pixel shaded (light, fog, clamps) */
    VOXEL_CALIB_TEXTURE,      /* one atlas texel sampled, cutout alpha included */
    VOXEL_CALIB_WORLD_LOOKUP, /* one detailed block read */
    VOXEL_CALIB_LOD_PROBE,    /* one distant cell probe */
    VOXEL_CALIB_DDA,          /* one detailed DDA cell step */
    VOXEL_CALIB_CAST,         /* one real cast() call, traversal only */
    VOXEL_CALIB_SECTION_SKIP, /* one empty-section jump's arithmetic */
    VOXEL_CALIB_ENTRY_TEST,  /* one section-entry vertical interval test */
    VOXEL_CALIB_WATER_BLEND, /* one water back-surface blend (lerp) */
    VOXEL_CALIB_FRAME_LOD0,   /* one whole frame, distant level off */
    VOXEL_CALIB_FRAME_LOD1,   /* one whole frame, distant level on */
    VOXEL_CALIB_RENDERER_COUNT
};
/* Runs the setup `stage` needs — the direction fan for the walk stages, the
   frame probe for the frame stages — and the CALLER must invoke it BEFORE it
   reads its clock. `voxel_renderer_calibrate` refuses to measure a stage that
   was not prepared for it, so "no setup inside the timed region" is enforced
   by the call graph rather than by a comment. The first real device profile
   was produced without that enforcement and its per-jump figure was wrong by
   an order of magnitude. */
void voxel_renderer_calibrate_prepare(int stage, const Game *game, Fbdev *fb);
int voxel_renderer_calibrate(int stage, const Game *game, Fbdev *fb,
                             uint32_t *units_done);
/* The renderer configuration the frame stages are measuring under: ray budget,
   fog distance, distant distance, empty-section skip. Recorded in the profile,
   because a frame time without it cannot be compared to anything. */
/* The fog law's reciprocal, for the invariant test: both writers of the fog
   distance have to keep it in step (see voxel_renderer.c). */
float voxel_renderer_get_inv_fog_distance(void);

void voxel_renderer_calibrate_config(int *steps, float *fog,
                                     float *lod_distance, int *section_skip);
const char *voxel_renderer_calibrate_name(int stage);
const char *voxel_renderer_calibrate_unit(int stage);
/* Key the profile writer uses for the stage, e.g. "texture_ns". */
const char *voxel_renderer_calibrate_key(int stage);

#ifdef MINENANO_AUTO_DEBUG
/* One line of the autonomous build's on-panel progress strip, on the same dark
   backing bar as the HUD labels. Declared and defined only when the diagnostic
   macro is defined, so the shipping build's renderer is unchanged (see
   build-autodebug.ps1); the only caller is src/game/autodebug.c. */
void voxel_renderer_draw_diagnostic_bar(Fbdev *fb, int x, int y,
                                        const char *text, uint32_t color,
                                        int scale);
#endif

#ifdef MINENANO_TESTING
#include <stdint.h>
/* Cell-by-cell accounting plus a direct line to the caster. Test builds only:
   build.ps1 and scripts/build.sh never define MINENANO_TESTING, so none of
   this reaches the device binary or the OPK. */
typedef struct {
    uint64_t rays;         /* cast() calls — denominator for cells per ray */
    uint64_t cells[2];     /* [0] LOD0 block steps, [1] LOD1 cell steps */
    uint64_t lod1_rays;    /* rays handed off into LOD1 space */
    uint64_t lod1_unknown; /* rays stopped by an ungenerated cell (haze) */
    uint64_t lod1_budget;  /* rays stopped by the per-ray cell budget (haze) */
    /* Cost accounting for the distant walk. `lod1_fog_steps` counts steps
       taken after fog had already saturated the pixel — pure waste, because
       nothing past that point can change the colour. `lod1_hit_max_blocks`
       is the farthest real terrain hit the LOD1 walk resolved, which is what
       the horizon figure in the benchmark is supposed to describe. */
    uint64_t lod1_fog_steps;
    uint64_t lod1_hit_pixels;   /* pixels shaded from an LOD1 (non-resident) hit */
    uint64_t lod0_hit_pixels;   /* pixels shaded from a resident detailed hit */
    int32_t lod1_hit_max_blocks;
    /* Access and skip accounting, so a scenario can be attributed to a
       mechanism rather than to "the raycast". `world_lookups` counts every
       world-layer access the renderer makes (column resolves, block reads and
       biome reads); `lod_lookups` every distant cell probe. `section_skips`
       counts jumps actually taken, at both levels, and `lod_cache_hits` /
       `lod_cache_misses` split the distant probes into resident and
       not-yet-generated. */
    uint64_t world_lookups;
    uint64_t lod_lookups;
    uint64_t section_skips;
    uint64_t lod_cache_hits;
    uint64_t lod_cache_misses;
    /* Wall-clock split, so the regression can be attributed to a stage
       instead of inferred from the frame total. Nanoseconds, host only. */
    uint64_t ns_cast;      /* whole cast() incl. the LOD1 handoff */
    uint64_t ns_cast_lod1; /* the cast_lod1() part of it */
    uint64_t ns_shade;     /* shade_hit() + sky sampling for every pixel */
    /* Which end-of-ray path produced "no hit": the three detailed-walk exits
       and the LOD1 walk leaving the finite world. Sky must only ever come
       from the last of those (or the first two, on a world border). */
    uint64_t miss_init;   /* camera cell outside the world */
    uint64_t miss_world;  /* detailed walk crossed the world border */
    uint64_t miss_budget; /* detailed walk ran out of steps */
    uint64_t miss_lod1;   /* LOD1 walk crossed the world border */
    /* Cell the detailed walk was standing in when it exhausted its budget —
       a budget stop should be impossible, so this says where it happened. */
    int32_t budget_x, budget_y, budget_z;
    /* The distant walk's share of section_skips, so a cost audit can split
       the jump arithmetic between the two levels instead of guessing from
       the combined counter. Appended last: existing CSV consumers read the
       columns by position and the earlier ones never move. */
    uint64_t section_skips_lod1;
    /* Post-fog accounting. The two `lod1_fog_steps_*` counters split the
       beyond-saturation iterations by ray direction, which is exactly the
       pool a post-fog cap could remove and the reason the cap exempts
       climbing rays (for those the stopped pixel is sky, not fog).
       `lod1_cap_stops` counts rays the experimental cap stopped. Appended
       last for the same CSV-column reason as section_skips_lod1. */
    uint64_t lod1_fog_steps_up;
    uint64_t lod1_fog_steps_down;
    uint64_t lod1_cap_stops;
    /* LOD0 audit. `lod0_cutout_tests` counts detailed-walk iterations that
       entered the cutout/alpha path (the only per-cell work beyond the
       fetch-and-classify). Testing builds only; the macro compiles away
       everywhere else. Appended last. */
    uint64_t lod0_cutout_tests;
    /* Water re-cast audit. Every primary hit on translucent water issues one
       re-cast (unless the diagnostic passthrough is on). `water_recast_cells`
       counts detailed-walk iterations inside that re-cast,
       `water_recast_prefix_cells` the iterations before the first water cell
       is reached — the part a resume from the water surface would skip —
       `water_recast_skips` the section skips it took, and `water_back_sky`
       the re-casts that found no solid behind (they sample the sky).
       `ns_water_recast` is the wall time for the whole water re-cast block,
       which is also counted inside `ns_cast`/`ns_shade`. Appended last, for
       the same CSV-column reason as the counters above. */
    uint64_t water_pixels;
    uint64_t water_recast_cells;
    uint64_t water_recast_prefix_cells;
    uint64_t water_recast_skips;
    uint64_t water_back_sky;
    uint64_t ns_water_recast;
    /* Appended after the first water audit. `water_recast_empty_cells` counts
       re-cast iterations whose cell sat in a section flagged all-air — the
       pool the occupancy skip reads. Zero skips over a zero pool is a fact
       about the scene; zero skips over a large pool would be a bug.
       `water_back_near`/`water_back_deep` classify each re-cast by how many
       cells past the water surface the back hit sat (<=2: solid immediately
       behind the surface; >=16: deep water), because "the cost of water" is
       only actionable once it is known which kind of water pays it. */
    uint64_t water_recast_empty_cells;
    uint64_t water_back_near;
    uint64_t water_back_deep;
    /* Primary LOD0 cast audit. `ray_steps_hist` is an exact histogram of the
       detailed-walk iterations each cast used: index 0..63 is the exact
       iteration count, index 64 collects 64 or more. Re-casts are excluded,
       so the shape describes the primary cast the pixels come from (the ray
       population still includes the few casts that are not pixels: the debug
       and particulate-occluder rays, same as `rays`). `ray_steps_max` is the
       longest single walk seen.
       `skip_pool` counts iterations where the occupancy skip had a resolved
       section table and the skip enabled — the iterations that paid for the
       test — and `skip_empty_pool` those whose section was actually flagged
       all-air, which is the pool the jump can remove work from. Zero skips
       over a large pool and zero skips over an empty pool are very different
       findings. Appended last for the usual CSV-column reason. */
    uint32_t ray_steps_hist[65];
    uint32_t ray_steps_max;
    uint64_t skip_pool;
    uint64_t skip_empty_pool;
    /* What the primary walk actually visited, by material. The walk's cost is
       a function of how long it stays in air (nothing to hit) versus how often
       it meets something it must inspect — and "air" is where a structural
       skip could still remove work. Water counts separately because the water
       path both stops on it (primary) and walks through it (re-cast); re-casts
       are excluded from all three, like the step histogram. Appended last. */
    uint64_t lod0_cells_air;
    uint64_t lod0_cells_water;
    uint64_t lod0_cells_solid;
    /* Vertical skip audit (FASE vertical skip). `vertical_skips` counts jumps
       the new mechanism took; `vertical_pool` counts iterations where the
       vertical test ran (table resolved, section non-empty); `vertical_hits`
       counts iterations where y was outside [min,max] (the skippable band).
       Appended last for the usual CSV-column reason. */
    uint64_t vertical_skips;
    uint64_t vertical_pool;
    uint64_t vertical_hits;
    /* Section-entry vertical audit (FASE section-entry). `section_entries`
       counts section entries where the entry test ran (one decision per
       traversal, not per voxel); `entry_fallbacks` those that fell back to
       normal DDA (in-band or interval intersects); `entry_cells_saved` sums
       (simmed-1) over entry skips (work removed). `vertical_pool` is reused
       for entry tests and `vertical_skips` for entry skips (the per-voxel
       prototype is OFF and leaves them 0 otherwise); `vertical_hits` is
       deprecated here (stays 0). Appended last. */
    uint64_t section_entries;
    uint64_t entry_fallbacks;
    uint64_t entry_cells_saved;
    /* Water re-cast decomposition (FASE water transparency). Per re-cast
       iteration after the prefix (i.e. from the first water cell on):
       `water_recast_inside_cells` counts cells whose block is water (the
       through-water column); `water_recast_behind_cells` counts non-water
       cells after the first water (air gap + back solid search, including
       the solid hit iteration). prefix + inside + behind == water_recast_cells
       when no fallback prefix is pending. Appended last. */
    uint64_t water_recast_inside_cells;
    uint64_t water_recast_behind_cells;
    /* Conditional occupancy cache audit (FASE conditional occupancy).
       `occ_stale` counts detailed-walk iterations where the cached "section is
       all air" flag disagreed with a fresh read of the section table for the
       cell the walk was standing on. It is only ever incremented while
       `voxel_renderer_set_occ_check(1)` is on. Zero over a long sweep of poses
       is the correctness argument for the cache; a non-zero value means an
       OCC_REFRESH() site in cast_impl is missing. Appended last for the usual
       CSV-column reason. */
    uint64_t occ_stale;
    /* Column-range air skip audit (FASE column-range). `colrange_pool` counts
       iterations where the test ran (table resolved, flag on);
       `colrange_hits` iterations where the current (x,z) band proved the
       current layer outside (skippable); `colrange_skips` jumps taken with
       simmed>1 (real work removed); `colrange_cells_saved` sums (simmed-1);
       `colrange_len_hist[i]` counts skips with simmed==i (i=0..63) and
       [64] collects >=64; `colrange_len_total` sums simmed over skips;
       `colrange_len_max` is the longest skip seen. Appended last. */
    uint64_t colrange_skips;
    uint64_t colrange_pool;
    uint64_t colrange_cells_saved;
    uint64_t colrange_hits;
    uint32_t colrange_len_hist[65];
    uint64_t colrange_len_total;
    uint32_t colrange_len_max;
    /* SKY PIXEL profile (FASE sky-pixel, measurement only). `ns_sky` is the
       wall time inside voxel_sky_sample() over a draw (all three draw-path
       call sites: miss pixels, water-back sky, haze sky) — a timed sub-region
       of ns_shade, so sky-vs-shade is composition, not inference.
       `sky_samples` counts the calls. The which-sub-path split lives in
       SkyStats (sky.h); both are test builds only. Appended last. */
    uint64_t ns_sky;
    uint64_t sky_samples;
    /* DDA post-column-range reprofile (measurement only). Near/far splits
       the primary LOD0 walk by distance travelled (<=24 blocks vs beyond;
       24 = legacy FAR fog, documented threshold, not a mechanism boundary).
       Air is split three ways: inband (y inside the current (x,z)
       [col_min,col_max] = genuinely unknown, must be inspected), outband
       (outside the band yet walked singly = 1-cell tails and section/edge
       leftovers, the pool a finer skip could still take), edge (band not
       readable here: chunk change pending, out of bounds, or NULL tables).
       colrange_singles counts colrange runs of exactly 1 (fall through to
       the single-cell path by design). Test builds only. Appended last. */
    uint64_t lod0_cells_near;
    uint64_t lod0_cells_far;
    uint64_t lod0_air_inband;
    uint64_t lod0_air_outband;
    uint64_t lod0_air_edge;
    uint64_t colrange_singles;
    /* SHADE_REST + overhead profile (measurement only). Classes count every
       shade_hit() call by branch: textured / flat / haze (UNLOADED) / water,
       near (distance <= 24 blocks) vs far, resident vs distant. `sh_resolves`
       counts the per-hit column resolve; `sh_ao` the face_ao calls and
       `sh_probes` each ao_probe; `sh_tint_eval` the biome_tint calls,
       `sh_tint_applied` the applied tints and `sh_blend` the border-blend
       path; `sh_crack`/`sh_outline` the taken overlays. Timed detail runs on
       1 pixel in 64 (`shade_detail_active`, set by the draw loop): ns_sh_ao
       (resolve+AO+light level), ns_sh_tex (UV+sample+cracks),
       ns_sh_tint (tint block), ns_sh_core (fog+final shade+outline),
       ns_sh_haze (haze shade); sh_detail_n/tex/tint/haze count the sampled
       calls per region. Test builds only. Appended last. */
    uint64_t sh_tex;
    uint64_t sh_flat;
    uint64_t sh_haze;
    uint64_t sh_water;
    uint64_t sh_near;
    uint64_t sh_far;
    uint64_t sh_resident;
    uint64_t sh_distant;
    uint64_t sh_ao;
    uint64_t sh_probes;
    uint64_t sh_tint_eval;
    uint64_t sh_tint_applied;
    uint64_t sh_blend;
    uint64_t sh_crack;
    uint64_t sh_outline;
    uint64_t sh_resolves;
    uint64_t sh_detail_n;
    uint64_t sh_detail_tex;
    uint64_t sh_detail_tint;
    uint64_t sh_detail_haze;
    uint64_t ns_sh_ao;
    uint64_t ns_sh_tex;
    uint64_t ns_sh_tint;
    uint64_t ns_sh_core;
    uint64_t ns_sh_haze;
    /* FASE tint/AO attribution. `colreuse_ao` counts `face_ao` calls that read
       the hit's already-resolved column instead of resolving the face-adjacent
       one; `colreuse_biome` counts `biome_read` calls that read the resolved
       column's mask instead of calling `world_get_biome`. Their sum is exactly
       the number of `world_lookups` the reuse removes, which is what lets the
       counter drop be attributed rather than assumed. Test builds only.
       Appended last. */
    uint64_t colreuse_ao;
    uint64_t colreuse_biome;
    /* LOD1 cell steps taken while a water back-re-cast was running: the
       LOD1-space counterpart of `water_recast_cells` (which counts only the
       detailed loop). Attribution for the lod2_image work gate: with the
       distant level ON a gap fill that resolves to water legitimately re-runs
       the blend walk, and this counter is what proves cells[1] moved only
       inside those re-casts. Test builds only. Appended last. */
    uint64_t water_recast_lod1_cells;
} LodStats;
void voxel_renderer_reset_lod_stats(void);
void voxel_renderer_get_lod_stats(LodStats *out);
void voxel_renderer_set_lod_stats(int enabled);
/* Runs the real raycaster — including the detailed→LOD1 handoff — outside the
   draw loop, so a test can assert on the landing cell of a single ray. */
int voxel_renderer_debug_cast(const Game *game, float rx, float ry, float rz,
                              int pass_water, uint8_t *block, int *face_axis,
                              int *face_step, float *distance, int *hit_bx,
                              int *hit_by, int *hit_bz);
/* LOD1 chunk-touch census (harness only, test builds). While armed (between
   reset and stop), every LOD1 cell lookup records its chunk in absolute
   32-block units into a 27x27 mask (WORLD_WIDTH / LOD1_CHUNK_BLOCKS per
   side), so a census can map exactly which cache chunks a ray population
   reaches. Records attempts, including UNKNOWN answers; the caller filters
   by the LOD window origin. Compiled out of every shipping build. */
void voxel_renderer_debug_lod1_touch_reset(void);
void voxel_renderer_debug_lod1_touch_stop(void);
const unsigned char *voxel_renderer_debug_lod1_touch_mask(void);
/* Independent alpha oracle for a coarse LOD1 cell at its ray-entry face.
   Returns whether that cell occludes the ray; used by the geometry sweep. */
int voxel_renderer_debug_lod1_cell_opaque(const Game *game, uint8_t block,
                                          float rx, float ry, float rz,
                                          int block_x, int block_y,
                                          int block_z);
/* Dumps the next `iterations` DDA steps of the following cast to stderr:
   t, cell, section, which branch ran and whether t advanced. Debug aid for
   walk-progress bugs; costs nothing when left at zero. */
void voxel_renderer_trace_cast(int iterations);
/* Icon contract (audit §4): 1 when this tool kind draws visible ink — the
   atlas sprite where one exists, the provisional glyph otherwise — so the
   recipe browser never shows a text-only result. Test builds only. */
int voxel_renderer_tool_icon_has_ink(uint8_t tool_kind);

/* Per-pixel provenance of the last frame: which path produced each world
   pixel. This is what makes "the detailed band is identical with the distant
   level on and off" a measured claim rather than an eyeball one — the test
   compares colours only where the distant-level frame says the pixel came
   from the detailed walk. See docs/LOD1_DEBUG.md. */
enum {
    LOD_SOURCE_MISS = 0,   /* no hit: sky */
    LOD_SOURCE_LOD0 = 1,   /* resident detailed hit, opaque */
    LOD_SOURCE_LOD1 = 2,   /* distant (LOD1) hit */
    LOD_SOURCE_HAZE = 3,   /* BLOCK_UNLOADED, from either level */
    /* A resident hit on translucent water. Excluded from the equivalence
       claim: the pixel is a blend with whatever is behind the water, and the
       distant level legitimately changes what is behind it. */
    LOD_SOURCE_WATER = 4
};
/* Fills the map on the next draw. Off by default so an ordinary frame pays
   nothing for it. */
void voxel_renderer_set_source_map(int enabled);
/* Copies the last frame's map. `count` must be width*height. */
void voxel_renderer_get_source_map(uint8_t *out, size_t count);

/* Per-pixel landing of the cast (block, distance in blocks, cell packed as
   9+6+9 bits), for the A/B that has to explain a single differing pixel.
   Test builds only; the arrays are filled only while the switch is on. */
void voxel_renderer_set_landing_map(int enabled);
void voxel_renderer_get_landing_map(uint8_t *blocks, float *distances,
                                    uint32_t *cells, size_t count);
/* MINENANO_TESTING-only renderer diagnostic. Mode 1 paints every
   BLOCK_UNLOADED result magenta; mode 2 keeps normal haze shading but skips
   void darkening for BLOCK_UNLOADED. Mode 0 is the shipping-equivalent path.
   The ray-Y map corresponds to the most recent draw while diagnostics are on. */
enum {
    VOXEL_UNLOADED_DIAG_OFF = 0,
    VOXEL_UNLOADED_DIAG_MAGENTA,
    VOXEL_UNLOADED_DIAG_NO_VOID_DARKENING
};
void voxel_renderer_set_unloaded_diagnostic(int mode);
void voxel_renderer_get_ray_ry_map(float *out, size_t count);
/* Suppresses the cosmetic overlays (debris, view model, HUD, panels) so a
   frame can be compared pixel by pixel against the colour it should have had.
   On by default: only a harness calls this, and only a test build has it. */
void voxel_renderer_set_hud_enabled(int enabled);
/* Cycle-2 sub-120 experiment floor (default OFF = shipping 96 floor). Only a
   test build has it; the game and the diagnostics battery never call it. */
void voxel_renderer_set_low_res_floor(int enabled);
/* Water passthrough for the primary cast (diagnostic only): when set, the
   first cast of each pixel walks through water as if it were air, exactly
   like the transparency re-cast does — so a WATER ON vs WATER OFF frame
   pair measures what the water surface, the re-cast and the blend really
   add to the frame. Off by default; only a test build has it, and the
   shipping path never enables it. */
void voxel_renderer_set_water_passthrough(int enabled);
/* Water re-cast continuation (default on; the shipping path). Off restores the
   re-cast's walk from the camera origin, so a test can require the frame with
   and without the continuation to match byte for byte. Only a test build has
   it, and the shipping path never turns it off. */
void voxel_renderer_set_water_resume(int enabled);
/* Frame camera-column cache for the detailed walk's initial resolve
   (diagnostic switch for the A/B; default on). Off restores one resolve per
   ray. Only a test build has it. */
void voxel_renderer_set_frame_column_cache(int enabled);
/* Incremental block index in the detailed walk (NOT ADOPTED: default off — the
   shipping path rebuilds the index every iteration). On is bit-identical by
   construction (index bookkeeping only: same cells, same crossing t values,
   same hit decisions) and exists so the A/B that rejected it can be re-run.
   Only a test build has it. */
void voxel_renderer_set_index_incremental(int enabled);
/* LOD0 vertical empty-space skip (FASE vertical skip, prototype default OFF).
   Test-only setter; the flag itself lives outside the guard so the shipping
   loop can read it as a folded constant. */
void voxel_renderer_set_vertical_skip(int enabled);
/* Occupancy-cache invariant check (FASE conditional occupancy). On, the
   detailed walk re-derives the "section is all air" flag from the section
   table on every iteration and counts a disagreement in
   `LodStats.occ_stale`. Zero over a sweep of poses is the proof that the
   cache's refresh sites are complete; a non-zero value means a stale flag,
   which would let a ray pass through solid blocks. Off by default and only
   reachable from a test build. */
void voxel_renderer_set_occ_check(int enabled);
/* Conditional occupancy cache (FASE conditional occupancy, ADOPTED, default
   ON). Off restores the per-iteration `view.section_empty[y >> 4]` read, which
   is byte-for-byte the pre-change renderer, so a test can require identical
   frames. Only a test build has the setter; the shipping path never turns it
   off. */
void voxel_renderer_set_occ_cache(int enabled);
/* Conditional section-entry vertical occupancy (FASE section-entry, prototype
   default OFF). Test-only setter; flag outside the guard (folds away). */
void voxel_renderer_set_section_entry_vertical(int enabled);
/* Column-range air skip (FASE column-range, PROTOTYPE default OFF). Test-only
   setter; flag outside the guard (folds away). */
void voxel_renderer_set_column_range_skip(int enabled);
/* Column reuse for contact shading and biome tint (FASE tint/AO, default ON).
   The two callers read the column `shade_hit` already resolved instead of
   resolving it again; off restores the two extra resolves per shaded pixel, so
   the 0-px gate and the interleaved cost A/B differ in this flag only.
   Test-only setter; the flag itself is outside the guard (folds away). */
#ifdef MINENANO_TESTING
void voxel_renderer_set_column_reuse(int enabled);
#endif
/* BETA173 lighting pass 1: the per-orientation factors (default ON, the
   shipping behaviour). Off restores the pre-pass factor set exactly — top
   1.00 / N-S 0.84 / E-W 0.68 / bottom 0.52 — so the lighting report and the
   interleaved cost A/B can put both sets in one process. Only a test build
   has the setter; shipping compiles the branch out and reads the new table
   as a constant. */
#ifdef MINENANO_TESTING
void voxel_renderer_set_face_shade_pass1(int enabled);
#endif
/* BETA173 fog pass: the fog curve (default ON, the shipping behaviour). Off
   restores the pre-pass linear law — `fog = distance / fog_distance` with no
   start offset — so the fog report and the A/B captures can put both laws in
   one process. The fog *distance* is not part of this switch: the end of the
   fog is what hides the cache edge by construction, and it does not move.
   Only a test build has the setter. */
#ifdef MINENANO_TESTING
void voxel_renderer_set_fog_legacy(int enabled);
#endif
/* SHADE_REST profile detail timers (measurement only): while on, the draw
   loop arms 1 pixel in 64 for timed shade regions. Test builds only. */
void voxel_renderer_set_shade_detail(int enabled);
/* Partial-shape hit (FASE shapes). DEFAULT ON: a block that does not fill its
   cell is hit on its own geometry, and a ray that misses the geometry keeps
   marching. Off restores the pre-shape behaviour exactly (every solid block is
   its whole cell), which is what makes the before/after image pair and the
   interleaved cost A/B possible. Only a test build has the setter. */
void voxel_renderer_set_shape_hit(int enabled);
/* Air-cell census hook (FASE column skip, diagnostic). Called once for every
   AIR cell the primary detailed walk visits, with the world coordinates and
   the ray direction, so a harness can classify the air pool without the
   renderer knowing anything about the question being asked. Fires only while
   the LOD stats are enabled and outside the water re-cast, exactly like
   `lod0_cells_air`. Never set in a shipping build; the call site is inside
   the same testing guard as the counters. */
typedef void (*VoxelCellCensusFn)(void *ctx, int x, int y, int z, float rx,
                                  float ry, float rz);
void voxel_renderer_set_cell_census(VoxelCellCensusFn fn, void *ctx);
#endif

void voxel_renderer_shutdown(void);

#endif
