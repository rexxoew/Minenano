#include "sky.h"

#include "game.h"

#include <math.h>
#include <stddef.h>

#define SKY_PI 3.14159265358979323846f
/* Above the tallest terrain (peaks reach 121, trees ~127) so clouds never
   slice through mountains. The legacy 48-block alias put them at y=66, which
   is inside the new world's hills. */
#define CLOUD_ALTITUDE ((float)WORLD_HEIGHT + 8.0f)
/* Beta slabs, not wisps: 7-block cells make each cloud quad 1.75x wider on
   screen, matching the chunky rectangles of the era's sky. The tile stays
   seamless (64x64 cells) and the per-ray cost is unchanged. */
#define CLOUD_CELL_SIZE 7.0f
#define CLOUD_TILE_CELLS 64
#define CLOUD_PATCH_CELLS 8
#define CLOUD_TILE_BLOCKS (CLOUD_TILE_CELLS * CLOUD_CELL_SIZE)
#define CLOUD_MAX_DISTANCE 220.0f

#ifdef MINENANO_TESTING
/* SKY PIXEL profile counters (see sky.h). Plain integer increments, test
   builds only — fully compiled out of shipping builds. Gated by the
   harness: PLAIN baseline draws run with zero counter cost. */
static SkyStats sky_stats;
static int sky_stats_enabled = 0;
void voxel_sky_set_stats(int enabled) {
    sky_stats_enabled = enabled != 0;
}
void voxel_sky_reset_stats(void) {
    sky_stats.samples = 0;
    sky_stats.up = 0;
    sky_stats.down = 0;
    sky_stats.cloud_eval = 0;
    sky_stats.cloud_hit = 0;
    sky_stats.sun_hit = 0;
    sky_stats.moon_hit = 0;
    sky_stats.star_eval = 0;
    sky_stats.star_hit = 0;
}
void voxel_sky_get_stats(SkyStats *out) {
    if (out) *out = sky_stats;
}
#define SKY_COUNT(name) \
    do { \
        if (sky_stats_enabled) ++sky_stats.name; \
    } while (0)
#else
#define SKY_COUNT(name) ((void)0)
#endif

static uint8_t cloud_field[CLOUD_TILE_CELLS * CLOUD_TILE_CELLS];
static uint32_t cloud_field_seed;
static int cloud_field_ready;
/* See sky.h: storm dimmer for Beta weather. Plain float, default clear. */
static float sky_overcast;

/* Nether palette switch (see sky.h): when set, prepare() paints the bloody
   dark instead of the day cycle. Plain int, default 0, so every existing
   capture is bit-identical. */
static int sky_nether;

void voxel_sky_set_nether(int nether) {
    sky_nether = nether ? 1 : 0;
}

/* See sky.h: lightning flash, 0 = none. Plain float, default 0. */
static float sky_flash;

void voxel_sky_set_flash(float amount) {
    if (!(amount > 0.0f)) amount = 0.0f;
    if (amount > 1.0f) amount = 1.0f;
    sky_flash = amount;
}

void voxel_sky_set_overcast(float amount) {
    if (!(amount > 0.0f)) amount = 0.0f;
    if (amount > 1.0f) amount = 1.0f;
    sky_overcast = amount;
}
static const uint8_t *catalog_environment_rgba;
static int catalog_environment_width;
static int catalog_environment_height;

void voxel_sky_set_catalog_environment(const uint8_t *rgba, int width,
                                       int height) {
    if (!rgba || width != 128 || height != 48) {
        catalog_environment_rgba = NULL;
        catalog_environment_width = 0;
        catalog_environment_height = 0;
        return;
    }
    catalog_environment_rgba = rgba;
    catalog_environment_width = width;
    catalog_environment_height = height;
}

static int catalog_environment_pixel(unsigned tile, int x, int y,
                                     uint32_t *color, float *opacity) {
    if (!catalog_environment_rgba || catalog_environment_width != 128 ||
        catalog_environment_height != 48 || tile >= 24u || x < 0 || x >= 16 ||
        y < 0 || y >= 16)
        return 0;
    const size_t sx = (size_t)(tile % 8u) * 16u + (size_t)x;
    const size_t sy = (size_t)(tile / 8u) * 16u + (size_t)y;
    const uint8_t *const pixel = catalog_environment_rgba +
        (sy * 128u + sx) * 4u;
    if (pixel[3] < 128) return 0;
    *color = ((uint32_t)pixel[0] << 16) | ((uint32_t)pixel[1] << 8) |
             (uint32_t)pixel[2];
    *opacity = (float)pixel[3] * (1.0f / 255.0f);
    return 1;
}

static uint32_t lerp_rgb(uint32_t from, uint32_t to, float weight) {
    if (weight < 0.0f) weight = 0.0f;
    if (weight > 1.0f) weight = 1.0f;
    const float back = 1.0f - weight;
    const unsigned r = (unsigned)(((from >> 16) & 0xffu) * back +
                                  ((to >> 16) & 0xffu) * weight);
    const unsigned g = (unsigned)(((from >> 8) & 0xffu) * back +
                                  ((to >> 8) & 0xffu) * weight);
    const unsigned b = (unsigned)((from & 0xffu) * back +
                                  (to & 0xffu) * weight);
    return (r << 16) | (g << 8) | b;
}

static float smoothstep(float low, float high, float value) {
    float t = (value - low) / (high - low);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static uint32_t hash32(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

static uint32_t hash_cloud_patch(uint32_t seed, int x, int z) {
    uint32_t value = seed ^ ((uint32_t)x * 0x9e3779b9u) ^
                     ((uint32_t)z * 0x85ebca6bu);
    return hash32(value);
}

static void prepare_celestial_basis(const float direction[3], float right[3],
                                    float up[3]) {
    /* Celestial bodies rotate in the vertical X-Y plane (around Z axis).
       The orthonormal basis is continuous and non-degenerate everywhere. */
    right[0] = 0.0f;
    right[1] = 0.0f;
    right[2] = 1.0f;

    /* up = cross(right, direction) */
    up[0] = -direction[1];
    up[1] =  direction[0];
    up[2] =  0.0f;
}

static int wrap_cell(int value) {
    value %= CLOUD_TILE_CELLS;
    return value < 0 ? value + CLOUD_TILE_CELLS : value;
}

void voxel_sky_prepare(float day_phase, VoxelSkyFrame *frame) {
    if (!frame) return;
    if (!isfinite(day_phase)) day_phase = 0.25f;
    day_phase -= floorf(day_phase);
    frame->day_phase = day_phase;

    /* Sunrise is phase 0.25, noon 0.5, sunset 0.75 and midnight 0.0.
       In Minecraft Beta 1.7.3, the sun rises from the eastern horizon (+X),
       climbs overhead to zenith at noon (+Y), and sets in the west (-X). */
    const float angle = (day_phase - 0.25f) * (2.0f * SKY_PI);
    frame->sun_direction[0] = cosf(angle);
    frame->sun_direction[1] = sinf(angle);
    frame->sun_direction[2] = 0.0f;
    for (int axis = 0; axis < 3; ++axis)
        frame->moon_direction[axis] = -frame->sun_direction[axis];
    prepare_celestial_basis(frame->sun_direction, frame->sun_right,
                            frame->sun_up);
    prepare_celestial_basis(frame->moon_direction, frame->moon_right,
                            frame->moon_up);

    const float sun_height = frame->sun_direction[1];
    frame->daylight = smoothstep(-0.14f, 0.18f, sun_height);
    /* Storm dimmer: one scale on daylight carries the whole frame (sky,
       clouds, stars, face light) into overcast together. Zero when clear,
       so every existing capture is bit-identical. */
    frame->daylight *= 1.0f - 0.45f * sky_overcast;
    /* Lightning: the strike throws the frame most of the way to full day
       for a few frames, night or noon. Zero outside a strike. */
    frame->daylight += (1.0f - frame->daylight) * 0.85f * sky_flash;
    frame->night = 1.0f - smoothstep(-0.18f, 0.12f, sun_height);
    /* Beta 1.7.3 clouds read as hard white quads at ~0.80 in daylight; at
       the old 0.90 the layer piled into a soft mass (BETA173 visual audit
       item 5.16, "reduce the max daytime opacity"). The night floor stays
       0.32 so the night-readability pass does not move. */
    frame->cloud_opacity = 0.32f + 0.48f * frame->daylight;
    frame->star_visibility = smoothstep(0.52f, 0.90f, frame->night);
    const float twilight = 1.0f - smoothstep(0.035f, 0.62f,
                                             fabsf(sun_height));

    const uint32_t night_zenith = 0x111b36u;
    const uint32_t day_zenith = 0x4a83c4u;
    const uint32_t twilight_zenith = 0x71578bu;
    const uint32_t night_horizon = 0x304363u;
    const uint32_t day_horizon = 0x9bc9e1u;
    const uint32_t twilight_horizon = 0xf0a05bu;
    const uint32_t night_ground = 0x18271fu;
    const uint32_t day_ground = 0x304d32u;

    frame->sky_zenith = lerp_rgb(night_zenith, day_zenith, frame->daylight);
    frame->sky_zenith = lerp_rgb(frame->sky_zenith, twilight_zenith,
                                 twilight * 0.48f);
    frame->sky_horizon = lerp_rgb(night_horizon, day_horizon, frame->daylight);
    frame->sky_horizon = lerp_rgb(frame->sky_horizon, twilight_horizon,
                                  twilight * 0.82f);
    frame->ground_horizon = lerp_rgb(night_ground, day_ground, frame->daylight);
    frame->fog_color = frame->sky_horizon;

    /* Nether override: no day cycle down here — a fixed bloody dark. The
       fog color rides along (haze is fog-colored), the light stays dim and
       directionless enough that lava emission carries the scene. */
    if (sky_nether) {
        frame->sky_zenith = 0x1a0505u;
        frame->sky_horizon = 0x4a0f0fu;
        frame->ground_horizon = 0x330a0au;
        frame->fog_color = 0x4a0f0fu;
        frame->daylight = 0.12f;
        frame->night = 1.0f;
        frame->cloud_opacity = 0.0f;
        frame->star_visibility = 0.0f;
    }

    /* Prepare directional lighting for all six face normals once per frame.
       Daylight models the faces from the sun; at night the moon takes over
       as a weaker source, so an upward face stays visibly brighter than a
       side face instead of every face flattening to the same ambient. */
    const float ambient = 0.42f + 0.40f * frame->daylight;
    const float moon_weight =
        frame->night * fmaxf(0.0f, frame->moon_direction[1]);
    for (int axis = 0; axis < 3; ++axis) {
        for (int step = -1; step <= 1; ++step) {
            const float normal_component = (float)-step;
            const float direct = fmaxf(0.0f,
                frame->sun_direction[axis] * normal_component);
            const float direct_moon = fmaxf(0.0f,
                frame->moon_direction[axis] * normal_component);
            /* Moonlight readability (night model): the moon is the only
               directional source once the sun is down, and at 0.30 a
               moonlit top face read as flat black on the handheld panel.
               0.50 keeps the shape (tops gain, sides keep ambient) and is
               multiplied by moon_weight, which is 0 whenever the sun is up,
               so daylight frames cannot move. */
            frame->face_light[axis][step + 1] =
                ambient + direct * 0.34f * frame->daylight +
                direct_moon * 0.50f * moon_weight;
        }
    }
}

static int cloud_pixel(uint32_t seed, int cell_x, int cell_z,
                       int *lower_layer) {
    const int tile_x = wrap_cell(cell_x);
    const int tile_z = wrap_cell(cell_z);
    const int patch_x = tile_x / CLOUD_PATCH_CELLS;
    const int patch_z = tile_z / CLOUD_PATCH_CELLS;
    const int local_x = tile_x % CLOUD_PATCH_CELLS;
    const int local_z = tile_z % CLOUD_PATCH_CELLS;
    const uint32_t hash = hash_cloud_patch(seed, patch_x, patch_z);
    /* Six of eight patches carry clouds: the era's sky is busy, and the
       shapes below already leave enough holes that no mass ever closes up. */
    if ((hash & 7u) < 2u) return 0;

    /* Beta 1.7.3 silhouettes: rectangles and held staircases, not diagonals.
       The old set changed width on every single row, so the outline marched a
       fine 1-cell diagonal and the patch read as a rounded blob; in this set
       each width holds for two consecutive rows, so the outline steps once
       per two rows and reads as a hard-edged block cluster — the edge the
       BETA173 visual audit (item 5.16) asks for. */
    static const uint8_t shapes[8][8] = {
        {0x00, 0x3c, 0x3c, 0xff, 0xff, 0x3c, 0x3c, 0x00},
        {0x18, 0x18, 0x7e, 0x7e, 0xff, 0xff, 0x3c, 0x00},
        {0x00, 0x00, 0x3c, 0x3c, 0x7e, 0x7e, 0x18, 0x00},
        {0x3c, 0x3c, 0xff, 0xff, 0xff, 0xff, 0x3c, 0x3c},
        {0x18, 0x18, 0x18, 0x7e, 0x7e, 0xff, 0xff, 0x00},
        {0x00, 0x7e, 0x7e, 0xff, 0xff, 0x3c, 0x3c, 0x00},
        {0x3c, 0x3c, 0x3c, 0xff, 0x7e, 0x7e, 0x18, 0x00},
        {0x18, 0x18, 0xff, 0xff, 0x7e, 0x7e, 0x3c, 0x3c}
    };
    int x = local_x, z = local_z;
    if (hash & 0x100u) x = 7 - x;
    if (hash & 0x200u) z = 7 - z;
    switch ((hash >> 10) & 3u) {
        case 1: { const int old_x = x; x = z; z = 7 - old_x; break; }
        case 2: x = 7 - x; z = 7 - z; break;
        case 3: { const int old_x = x; x = 7 - z; z = old_x; break; }
        default: break;
    }
    const unsigned shape = (hash >> 4) & 7u;
    const uint8_t row = shapes[shape][z];
    if ((row & (uint8_t)(1u << (7 - x))) == 0) return 0;
    *lower_layer = z >= 5 || x == 0 || x == 7;
    return 1;
}

static void ensure_cloud_field(uint32_t seed) {
    if (cloud_field_ready && cloud_field_seed == seed) return;
    for (int z = 0; z < CLOUD_TILE_CELLS; ++z) {
        for (int x = 0; x < CLOUD_TILE_CELLS; ++x) {
            int lower_layer = 0;
            cloud_field[z * CLOUD_TILE_CELLS + x] =
                cloud_pixel(seed, x, z, &lower_layer)
                    ? (uint8_t)(lower_layer ? 2u : 1u) : 0u;
        }
    }
    cloud_field_seed = seed;
    cloud_field_ready = 1;
}

static uint32_t sample_cloud(const VoxelSkyFrame *frame, uint32_t seed,
                             float camera_x, float camera_y, float camera_z,
                             float ray_x, float ray_y, float ray_z,
                             uint32_t background) {
    if (ray_y <= 0.025f || camera_y >= CLOUD_ALTITUDE) return background;
    const float distance = (CLOUD_ALTITUDE - camera_y) / ray_y;
    if (distance <= 0.0f || distance > CLOUD_MAX_DISTANCE)
        return background;

    /* A 256-block tiled cloud field lets drift wrap seamlessly every day. */
    const float drift = frame->day_phase * CLOUD_TILE_BLOCKS;
    const float cloud_x = camera_x + ray_x * distance - drift;
    const float cloud_z = camera_z + ray_z * distance;
    const int cell_x = minenano_floorf(cloud_x / CLOUD_CELL_SIZE);
    const int cell_z = minenano_floorf(cloud_z / CLOUD_CELL_SIZE);
    ensure_cloud_field(seed);
    const int wrapped_x = wrap_cell(cell_x);
    const int wrapped_z = wrap_cell(cell_z);
    SKY_COUNT(cloud_eval);
    const uint8_t pixel = cloud_field[wrapped_z * CLOUD_TILE_CELLS + wrapped_x];
    if (pixel == 0u) return background;
    SKY_COUNT(cloud_hit);

    /* Clouds wear the daylight: white puffs by day, dark blue-grey masses by
       night. A fixed day-white cloud at 32% opacity over a near-black sky
       reads as scattered white shards — the "shattered moon" look — so the
       tint follows the same daylight curve as the sky itself. */
    const uint32_t cloud_light =
        lerp_rgb(0x3a445eu, 0xf3f5f3u, frame->daylight);
    const uint32_t cloud_shade =
        lerp_rgb(0x2b3348u, 0xdce4e9u, frame->daylight);
    const uint32_t cloud = pixel == 2u ? cloud_shade : cloud_light;
    return lerp_rgb(background, cloud, frame->cloud_opacity);
}

static int celestial_coordinates(const float direction[3],
                                 const float right[3], const float up[3],
                                 float ray_x, float ray_y, float ray_z,
                                 float *u, float *v) {
    const float forward = ray_x * direction[0] + ray_y * direction[1] +
                          ray_z * direction[2];
    if (forward <= 0.001f) return 0;
    const float right_offset = ray_x * right[0] + ray_y * right[1] +
                               ray_z * right[2];
    const float up_offset = ray_x * up[0] + ray_y * up[1] + ray_z * up[2];
    const float sprite_radius = forward * 0.052f;
    if (right_offset < -sprite_radius || right_offset > sprite_radius ||
        up_offset < -sprite_radius || up_offset > sprite_radius) return 0;
    *u = right_offset / sprite_radius;
    *v = up_offset / sprite_radius;
    return 1;
}

static int sprite_pixel(float u, float v, int moon, int *highlight) {
    int x = (int)((u + 1.0f) * 8.0f);
    int y = (int)((1.0f - v) * 8.0f);
    if (x < 0 || x >= 16 || y < 0 || y >= 16) return 0;
    if (x < 2 || x > 13 || y < 2 || y > 13) return 0;
    if (moon) {
        /* A blocky crescent cut from an original square moon sprite. The
           shadow is deepest at the equator and retreats toward the poles in
           steps, so the lit limb rounds off instead of ending in a straight
           vertical wall with fully-lit tips. */
        int cut;
        if (y <= 3 || y >= 12) cut = 4;
        else if (y == 4 || y == 11) cut = 5;
        else if (y <= 9) cut = 7;
        else cut = 6;
        if (x < cut) return 0;
        *highlight = (x >= 9 && y >= 5 && y <= 7) ||
                     (x == 11 && y >= 9 && y <= 10);
    } else {
        *highlight = (x >= 4 && x <= 10 && y >= 4 && y <= 10);
    }
    return 1;
}

static uint32_t sample_celestial(const VoxelSkyFrame *frame,
                                 float ray_x, float ray_y, float ray_z,
                                 uint32_t background) {
    float u, v;
    int highlight = 0;
    if (celestial_coordinates(frame->sun_direction, frame->sun_right,
                               frame->sun_up, ray_x, ray_y, ray_z, &u, &v)) {
        if (catalog_environment_rgba) {
            const int x = (int)((u + 1.0f) * 8.0f);
            const int y = (int)((1.0f - v) * 8.0f);
            uint32_t sun = 0;
            float opacity = 0.0f;
            if (catalog_environment_pixel(4u, x, y, &sun, &opacity)) {
                SKY_COUNT(sun_hit);
                return lerp_rgb(background, sun, 0.92f * opacity);
            }
        } else if (sprite_pixel(u, v, 0, &highlight)) {
            SKY_COUNT(sun_hit);
            const uint32_t sun = highlight ? 0xfff39au : 0xffb95du;
            return lerp_rgb(background, sun, 0.92f);
        }
    }
    if (frame->night > 0.10f &&
        celestial_coordinates(frame->moon_direction, frame->moon_right,
                              frame->moon_up, ray_x, ray_y, ray_z, &u, &v) &&
        sprite_pixel(u, v, 1, &highlight)) {
        SKY_COUNT(moon_hit);
        const uint32_t moon = highlight ? 0xe5edffu : 0xb9c9e5u;
        return lerp_rgb(background, moon, frame->night * 0.94f);
    }
    return background;
}

/* A star is a point, and on a 240 px display a point is one pixel. The sky is
   therefore cut into a cube-map-like grid: the dominant axis of the ray picks
   a face, and the other two L1-normalised components are the face
   coordinates. `STAR_CELLS` cells per unit of face coordinate makes a cell
   about 0.29 degrees across — one pixel at 240 px and a 68-degree field of
   view — so lighting a whole cell lights a single pixel.

   The version this replaces keyed the hash on the raw direction components
   scaled independently. A cell then spanned 6-10 px near the view centre, and
   because the vertical component stops changing as a ray approaches the
   zenith, the cells stretched without bound there: the night sky filled with
   white shards the size of the moon. The face grid keeps the cell size within
   a factor of about two everywhere, so every star is a point. */
#define STAR_CELLS 200.0f

static uint32_t sample_star(const VoxelSkyFrame *frame, uint32_t seed,
                            float ray_x, float ray_y, float ray_z,
                            uint32_t background) {
    const float visibility = frame->star_visibility;
    if (visibility < 0.01f || ray_y <= 0.0f) return background;
    const float norm = fabsf(ray_x) + fabsf(ray_y) + fabsf(ray_z);
    if (norm <= 0.0001f) return background;
    const float inv_norm = 1.0f / norm;
    const float nx = ray_x * inv_norm, ny = ray_y * inv_norm,
                nz = ray_z * inv_norm;
    const float ax = fabsf(nx), ay = fabsf(ny), az = fabsf(nz);
    int face;
    float u, v;
    if (ax >= ay && ax >= az) {
        face = 0;
        u = ny;
        v = nz;
    } else if (ay >= az) {
        face = 1;
        u = nx;
        v = nz;
    } else {
        face = 2;
        u = nx;
        v = ny;
    }
    const int cell_u = (int)((u + 1.0f) * STAR_CELLS);
    const int cell_v = (int)((v + 1.0f) * STAR_CELLS);
    const uint32_t hash = hash32(seed ^ ((uint32_t)face * 0x9e3779b9u) ^
                                 ((uint32_t)cell_u * 0x85ebca6bu) ^
                                 ((uint32_t)cell_v * 0xc2b2ae35u));
    SKY_COUNT(star_eval);
    if ((hash & 0x1ffu) != 0u) return background;
    SKY_COUNT(star_hit);
    const uint32_t star = (hash & 0x100u) ? 0xe2eaffu : 0xb8c8e8u;
    return lerp_rgb(background, star, visibility * 0.96f);
}

uint32_t voxel_sky_sample(const VoxelSkyFrame *frame, uint32_t world_seed,
                          float camera_x, float camera_y, float camera_z,
                          float ray_x, float ray_y, float ray_z) {
    if (!frame) return 0;
    SKY_COUNT(samples);
    const float norm = fabsf(ray_x) + fabsf(ray_y) + fabsf(ray_z);
    if (norm <= 0.0001f) return frame->ground_horizon;

    uint32_t color;
    if (ray_y >= 0.0f) {
        SKY_COUNT(up);
        float height = ray_y / norm * 3.0f;
        if (height > 1.0f) height = 1.0f;
        color = lerp_rgb(frame->sky_horizon, frame->sky_zenith, height);
        color = sample_cloud(frame, world_seed, camera_x, camera_y, camera_z,
                             ray_x, ray_y, ray_z, color);
        /* Stars first, bodies on top: a star is arc-minutes wide and must
           never punch a hole through the moon's disc. */
        color = sample_star(frame, world_seed, ray_x, ray_y, ray_z, color);
        return sample_celestial(frame, ray_x, ray_y, ray_z, color);
    }

    float depth = -ray_y / norm * 1.8f;
    if (depth > 1.0f) depth = 1.0f;
    SKY_COUNT(down);
    return lerp_rgb(frame->sky_horizon, frame->ground_horizon, depth);
}
