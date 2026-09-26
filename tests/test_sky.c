#include "sky.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "sky check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static unsigned color_luma(uint32_t color) {
    return ((color >> 16) & 0xffu) + ((color >> 8) & 0xffu) + (color & 0xffu);
}

int main(void) {
    VoxelSkyFrame dawn, noon, dusk, midnight;
    voxel_sky_prepare(0.25f, &dawn);
    voxel_sky_prepare(0.50f, &noon);
    voxel_sky_prepare(0.75f, &dusk);
    voxel_sky_prepare(0.00f, &midnight);

    CHECK(fabsf(dawn.day_phase - 0.25f) < 0.000001f);
    CHECK(noon.daylight > 0.95f);
    CHECK(midnight.daylight < 0.01f);
    CHECK(dusk.star_visibility < 0.01f);
    CHECK(midnight.star_visibility > 0.95f);
    CHECK(fabsf(dawn.sun_direction[1]) < 0.001f);
    CHECK(dawn.sun_direction[0] > 0.95f);
    CHECK(fabsf(dawn.sun_direction[2]) < 0.001f);
    CHECK(noon.sun_direction[1] > 0.95f);
    CHECK(fabsf(noon.sun_direction[0]) < 0.001f);
    CHECK(fabsf(noon.sun_direction[2]) < 0.001f);
    CHECK(dusk.sun_direction[0] < -0.95f);
    CHECK(fabsf(dusk.sun_direction[1]) < 0.001f);
    CHECK(fabsf(dusk.sun_direction[2]) < 0.001f);
    CHECK(midnight.sun_direction[1] < -0.95f);
    CHECK(midnight.moon_direction[1] > 0.95f);
    CHECK(fabsf(midnight.moon_direction[0]) < 0.001f);
    CHECK(fabsf(midnight.moon_direction[2]) < 0.001f);
    CHECK(color_luma(voxel_sky_sample(&noon, 0x51ed2701u,
        64.5f, 20.0f, 64.5f, noon.sun_direction[0],
        noon.sun_direction[1], noon.sun_direction[2])) > 580u);
    CHECK(color_luma(voxel_sky_sample(&midnight, 0x51ed2701u,
        64.5f, 20.0f, 64.5f, midnight.moon_direction[0],
        midnight.moon_direction[1], midnight.moon_direction[2])) > 500u);
    CHECK(noon.face_light[1][0] > midnight.face_light[1][0]);
    CHECK(noon.face_light[1][0] > noon.face_light[1][2]);
    CHECK(color_luma(noon.sky_zenith) > color_luma(midnight.sky_zenith));
    CHECK(noon.fog_color != midnight.fog_color);

    const uint32_t day_sample = voxel_sky_sample(&noon, 0x51ed2701u,
        64.5f, 20.0f, 64.5f, 0.13f, 0.92f, 0.21f);
    const uint32_t night_sample = voxel_sky_sample(&midnight, 0x51ed2701u,
        64.5f, 20.0f, 64.5f, 0.13f, 0.92f, 0.21f);
    CHECK(color_luma(day_sample) > color_luma(night_sample));

    unsigned night_sparkles = 0;
    for (int y = 1; y <= 28; ++y) {
        for (int x = -28; x <= 28; ++x) {
            const float rx = (float)x / 28.0f;
            const float ry = (float)y / 28.0f;
            const uint32_t color = voxel_sky_sample(&midnight, 0x51ed2701u,
                64.5f, 20.0f, 64.5f, rx, ry, 0.8f);
            if (color_luma(color) > 420u) ++night_sparkles;
        }
    }
    CHECK(night_sparkles > 0);

    unsigned cloud_pixels = 0;
    for (int z = -12; z <= 12; ++z) {
        for (int x = -12; x <= 12; ++x) {
            const float rx = (float)x / 16.0f;
            const float rz = (float)z / 16.0f;
            const uint32_t with_clouds = voxel_sky_sample(&noon, 0x51ed2701u,
                64.5f, 20.0f, 64.5f, rx, 0.8f, rz);
            const uint32_t above_clouds = voxel_sky_sample(&noon, 0x51ed2701u,
                64.5f, 70.0f, 64.5f, rx, 0.8f, rz);
            const int dr = (int)((with_clouds >> 16) & 0xffu) -
                           (int)((above_clouds >> 16) & 0xffu);
            const int dg = (int)((with_clouds >> 8) & 0xffu) -
                           (int)((above_clouds >> 8) & 0xffu);
            const int db = (int)(with_clouds & 0xffu) -
                           (int)(above_clouds & 0xffu);
            if (dr * dr + dg * dg + db * db > 2500) ++cloud_pixels;
        }
    }
    CHECK(cloud_pixels > 0);
    CHECK(voxel_sky_sample(&noon, 0x51ed2701u,
        64.5f, 20.0f, 64.5f, 0.0f, 0.18f, 0.0f) ==
          voxel_sky_sample(&noon, 0x51ed2701u,
        64.5f, 70.0f, 64.5f, 0.0f, 0.18f, 0.0f));

    uint32_t first_seed_samples[25 * 25];
    uint32_t other_seed_samples[25 * 25];
    unsigned seed_variants = 0;
    int sample_index = 0;
    for (int z = -12; z <= 12; ++z) {
        for (int x = -12; x <= 12; ++x) {
            const float rx = (float)x / 16.0f;
            const float rz = (float)z / 16.0f;
            const uint32_t first = voxel_sky_sample(&noon, 0x51ed2701u,
                64.5f, 20.0f, 64.5f, rx, 0.8f, rz);
            const uint32_t repeat = voxel_sky_sample(&noon, 0x51ed2701u,
                64.5f, 20.0f, 64.5f, rx, 0.8f, rz);
            CHECK(first == repeat);
            first_seed_samples[sample_index++] = first;
        }
    }
    sample_index = 0;
    for (int z = -12; z <= 12; ++z) {
        for (int x = -12; x <= 12; ++x) {
            const uint32_t other_seed = voxel_sky_sample(&noon, 0x12345678u,
                64.5f, 20.0f, 64.5f, (float)x / 16.0f, 0.8f,
                (float)z / 16.0f);
            other_seed_samples[sample_index++] = other_seed;
        }
    }
    for (sample_index = 0; sample_index < 25 * 25; ++sample_index)
        if (first_seed_samples[sample_index] != other_seed_samples[sample_index])
            ++seed_variants;
    CHECK(seed_variants > 10);

    (void)puts("sky phase, lighting and night-star checks passed");
    return 0;
}
