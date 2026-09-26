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

#endif
