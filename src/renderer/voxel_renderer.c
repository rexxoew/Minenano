#include "voxel_renderer.h"

#include <math.h>
#include <stddef.h>

typedef struct { uint8_t r, g, b; } Color;

static Color block_color(uint8_t id) {
    switch (id) {
        case BLOCK_GRASS: return (Color){92, 169, 67};
        case BLOCK_DIRT: return (Color){132, 91, 53};
        case BLOCK_STONE: return (Color){126, 128, 126};
        case BLOCK_WOOD: return (Color){133, 96, 54};
        case BLOCK_LEAVES: return (Color){58, 127, 54};
        case BLOCK_BEDROCK: return (Color){53, 57, 62};
        default: return (Color){0, 0, 0};
    }
}

static uint32_t pack(Color c) {
    return ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b;
}

static uint32_t shade(Color c, float light, float fog) {
    const float r = (float)c.r * light * (1.0f - fog) + 76.0f * fog;
    const float g = (float)c.g * light * (1.0f - fog) + 124.0f * fog;
    const float b = (float)c.b * light * (1.0f - fog) + 164.0f * fog;
    const int ri = r > 255.0f ? 255 : (int)r;
    const int gi = g > 255.0f ? 255 : (int)g;
    const int bi = b > 255.0f ? 255 : (int)b;
    return ((uint32_t)ri << 16) | ((uint32_t)gi << 8) | (uint32_t)bi;
}

static int cast(const Game *game, float rx, float ry, float rz,
                uint8_t *block, int *face, float *distance) {
    const float px = game->x, py = game->y, pz = game->z;
    int x = (int)floorf(px), y = (int)floorf(py), z = (int)floorf(pz);
    const int sx = rx < 0.0f ? -1 : 1;
    const int sy = ry < 0.0f ? -1 : 1;
    const int sz = rz < 0.0f ? -1 : 1;
    const float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
    const float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
    const float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
    float tx = rx < 0.0f ? (px - x) * ddx : (x + 1.0f - px) * ddx;
    float ty = ry < 0.0f ? (py - y) * ddy : (y + 1.0f - py) * ddy;
    float tz = rz < 0.0f ? (pz - z) * ddz : (z + 1.0f - pz) * ddz;
    int last_face = 0;
    for (int step = 0; step < 40; ++step) {
        if (y >= WORLD_Y) { *block = BLOCK_AIR; return 0; }
        if (y < 0 || x < 0 || x >= WORLD_X || z < 0 || z >= WORLD_Z) {
            *block = BLOCK_BEDROCK;
            *face = last_face;
            return 1;
        }
        const uint8_t id = game_block(game, x, y, z);
        if (id != BLOCK_AIR) {
            *block = id;
            *face = last_face;
            *distance = (tx < ty ? (tx < tz ? tx : tz) : (ty < tz ? ty : tz));
            return 1;
        }
        if (tx < ty && tx < tz) {
            *distance = tx; x += sx; tx += ddx; last_face = 1;
        } else if (ty < tz) {
            *distance = ty; y += sy; ty += ddy; last_face = 0;
        } else {
            *distance = tz; z += sz; tz += ddz; last_face = 2;
        }
        if (x < 0 || x >= WORLD_X || y < 0 || z < 0 || z >= WORLD_Z) {
            *block = BLOCK_AIR;
            return 0;
        }
    }
    *block = BLOCK_AIR;
    return 0;
}

void voxel_renderer_draw(Fbdev *fb, const Game *game) {
    const int w = fb->width, h = fb->height;
    const float dx = sinf(game->yaw), dz = cosf(game->yaw);
    const float plane_x = cosf(game->yaw) * 0.68f;
    const float plane_z = -sinf(game->yaw) * 0.68f;
    for (int y = 0; y < h; ++y) {
        const float screen_y = ((float)h * 0.5f - ((float)y + 0.5f)) /
                               ((float)h * 0.5f);
        const float ry = screen_y * 0.68f + game->pitch;
        for (int x = 0; x < w; ++x) {
            const float screen_x = (((float)x + 0.5f) - (float)w * 0.5f) /
                                  ((float)w * 0.5f);
            const float rx = dx + plane_x * screen_x;
            const float rz = dz + plane_z * screen_x;
            uint8_t id;
            int face;
            float distance = 0.0f;
            uint32_t color;
            const int hit = cast(game, rx, ry, rz, &id, &face, &distance);
            if (hit) {
                Color base = block_color(id);
                const float light = face == 0 ? 1.12f : (face == 1 ? 0.83f : 0.69f);
                const float fog = distance > 17.0f ? 0.78f : distance / 22.0f;
                color = shade(base, light, fog);
            } else {
                const float horizon = (float)h * 0.53f;
                if ((float)y < horizon) color = 0x4c7ca8;
                else {
                    const int g = 83 + (int)((float)(y - (int)horizon) * 25.0f / (float)h);
                    color = (uint32_t)(g << 16) | (uint32_t)((g + 24) << 8) | 36u;
                }
            }
            fb->pixels[(size_t)y * w + x] = color;
        }
    }

    const int cx = w / 2, cy = h / 2;
    const uint32_t white = pack((Color){238, 236, 216});
    for (int i = -3; i <= 3; ++i) {
        fb->pixels[(size_t)cy * w + cx + i] = white;
        fb->pixels[(size_t)(cy + i) * w + cx] = white;
    }
}
