#include "voxel_renderer.h"

#include <math.h>
#include <stddef.h>

typedef struct { uint8_t r, g, b; } Color;

#define RENDER_WIDTH 160
#define RENDER_HEIGHT 160
static uint32_t internal_pixels[RENDER_WIDTH * RENDER_HEIGHT];

static Color block_color(uint8_t id) {
    switch (id) {
        case BLOCK_GRASS: return (Color){92, 169, 67};
        case BLOCK_DIRT: return (Color){132, 91, 53};
        case BLOCK_STONE: return (Color){126, 128, 126};
        case BLOCK_WOOD: return (Color){133, 96, 54};
        case BLOCK_LEAVES: return (Color){58, 127, 54};
        case BLOCK_PLANKS: return (Color){190, 150, 91};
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

static void rectangle(Fbdev *fb, int x, int y, int width, int height,
                      uint32_t color) {
    for (int py = y < 0 ? 0 : y; py < y + height && py < fb->height; ++py)
        for (int px = x < 0 ? 0 : x; px < x + width && px < fb->width; ++px)
            fb->pixels[(size_t)py * fb->width + px] = color;
}

static void draw_digit(Fbdev *fb, int x, int y, int digit, uint32_t color) {
    static const uint8_t glyphs[10][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7},
        {5,5,7,1,1}, {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1},
        {7,5,7,5,7}, {7,5,7,1,7}
    };
    if (digit < 0 || digit > 9) return;
    for (int row = 0; row < 5; ++row)
        for (int col = 0; col < 3; ++col)
            if (glyphs[digit][row] & (1u << (2 - col)))
                rectangle(fb, x + col, y + row, 1, 1, color);
}

static void draw_hotbar(Fbdev *fb, const Game *game) {
    static const uint8_t item_ids[] = {BLOCK_GRASS, BLOCK_DIRT, BLOCK_STONE,
                                       BLOCK_WOOD, BLOCK_LEAVES, BLOCK_PLANKS};
    const int slot_width = 18, gap = 2;
    const int total_width = (int)(sizeof(item_ids)) * slot_width +
                            ((int)sizeof(item_ids) - 1) * gap;
    const int left = (fb->width - total_width) / 2;
    const int top = fb->height - 22;
    for (int i = 0; i < (int)sizeof(item_ids); ++i) {
        const int x = left + i * (slot_width + gap);
        const uint8_t id = item_ids[i];
        rectangle(fb, x, top, slot_width, 20, 0x15202a);
        const uint32_t border = id == game->selected_block ? 0xffd875 : 0x6c7981;
        rectangle(fb, x, top, slot_width, 1, border);
        rectangle(fb, x, top + 19, slot_width, 1, border);
        rectangle(fb, x, top, 1, 20, border);
        rectangle(fb, x + slot_width - 1, top, 1, 20, border);
        rectangle(fb, x + 3, top + 3, 8, 7, pack(block_color(id)));
        const int count = game->inventory[id];
        if (count >= 10) draw_digit(fb, x + 4, top + 12, count / 10, 0xf2f2df);
        draw_digit(fb, x + (count >= 10 ? 9 : 7), top + 12,
                   count % 10, 0xf2f2df);
    }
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
    const int w = RENDER_WIDTH, h = RENDER_HEIGHT;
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
            internal_pixels[(size_t)y * w + x] = color;
        }
    }

    for (int y = 0; y < fb->height; ++y) {
        const int source_y = y * RENDER_HEIGHT / fb->height;
        for (int x = 0; x < fb->width; ++x) {
            const int source_x = x * RENDER_WIDTH / fb->width;
            fb->pixels[(size_t)y * fb->width + x] =
                internal_pixels[(size_t)source_y * RENDER_WIDTH + source_x];
        }
    }

    const uint32_t white = pack((Color){238, 236, 216});
    for (int i = -3; i <= 3; ++i) {
        const int cross_x = fb->width / 2;
        const int cross_y = fb->height / 2;
        fb->pixels[(size_t)cross_y * fb->width + cross_x + i] = white;
        fb->pixels[(size_t)(cross_y + i) * fb->width + cross_x] = white;
    }
    draw_hotbar(fb, game);
}
