#ifndef MINENANO_SKY_H
#define MINENANO_SKY_H

#include <stdint.h>

typedef struct {
    float day_phase;
    float daylight;
    float night;
    float cloud_opacity;
    float star_visibility;
    float sun_direction[3];
    float moon_direction[3];
    float sun_right[3];
    float sun_up[3];
    float moon_right[3];
    float moon_up[3];
    float face_light[3][3];
    uint32_t sky_zenith;
    uint32_t sky_horizon;
    uint32_t ground_horizon;
    uint32_t fog_color;
} VoxelSkyFrame;

void voxel_sky_prepare(float day_phase, VoxelSkyFrame *frame);
uint32_t voxel_sky_sample(const VoxelSkyFrame *frame, uint32_t world_seed,
                           float camera_x, float camera_y, float camera_z,
                           float ray_x, float ray_y, float ray_z);
/* Optional, caller-owned 128x48 RGBA environment sheet. NULL restores the
   built-in procedural celestial sprites. The sky renderer never frees it. */
void voxel_sky_set_catalog_environment(const uint8_t *rgba, int width,
                                       int height);
/* Beta weather overcast, 0 = clear, 1 = full storm. Scales the frame's
   daylight once in voxel_sky_prepare, so sky colours, clouds, stars and
   face light all follow together. Defaults to 0; harnesses never set it,
   so every existing capture and gate is untouched. */
void voxel_sky_set_overcast(float amount);
/* Storm lightning flash, 0 = none, 1 = the strike's first frame. Lifts the
   frame's daylight toward full day after the overcast scale, so a strike
   lights the sky and the land together. Defaults to 0 (captures untouched). */
void voxel_sky_set_flash(float amount);
/* Nether palette: when set, voxel_sky_prepare paints the bloody dark
   instead of the day cycle (sky, fog, dim light, no clouds or stars).
   Defaults to 0; the renderer sets it from the dimension every frame. */
void voxel_sky_set_nether(int nether);

#ifdef MINENANO_TESTING
#include <stdint.h>
/* SKY PIXEL profile audit (FASE sky-pixel, measurement only). Per-sample
   path counters for voxel_sky_sample: which sub-paths a sky pixel actually
   exercises. `samples` counts calls; `up`/`down` split by ray_y sign (the
   down path is one gradient lerp — no cloud, celestial or star work);
   `cloud_eval` reached the cloud table lookup (past all early-outs),
   `cloud_hit` blended a cloud texel; `sun_hit`/`moon_hit` drew a sprite
   pixel; `star_eval` evaluated the star hash, `star_hit` drew a star.
   Test builds only; the increments compile away in shipping builds, and
   nothing here changes a colour. Appended-last rule does not apply: this
   is a standalone struct, not LodStats. */
typedef struct {
    uint64_t samples;
    uint64_t up;
    uint64_t down;
    uint64_t cloud_eval;
    uint64_t cloud_hit;
    uint64_t sun_hit;
    uint64_t moon_hit;
    uint64_t star_eval;
    uint64_t star_hit;
} SkyStats;
void voxel_sky_reset_stats(void);
void voxel_sky_get_stats(SkyStats *out);
/* Gate the counters: PLAIN baseline draws run with zero counter cost, so
   PLAIN equals the shipping path (modulo one predictable branch). */
void voxel_sky_set_stats(int enabled);
#endif

#endif
