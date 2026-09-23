#include "voxel_renderer.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>

typedef struct { uint8_t r, g, b; } Color;

#ifndef RENDER_WIDTH
#define RENDER_WIDTH 160
#endif
#ifndef RENDER_HEIGHT
#define RENDER_HEIGHT 160
#endif
#define TILE_SIZE 16
#define ATLAS_COLUMNS 4
#define ATLAS_WIDTH (TILE_SIZE * ATLAS_COLUMNS)
#define ATLAS_HEIGHT (TILE_SIZE * 2)
#define ATLAS_BYTES (ATLAS_WIDTH * ATLAS_HEIGHT * 3)

static uint32_t internal_pixels[RENDER_WIDTH * RENDER_HEIGHT];
static uint8_t texture_atlas[ATLAS_BYTES];
static int atlas_loaded;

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
    char magic[8], width[8], height[8], maximum[8];
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    const int header_ok = ppm_token(file, magic, sizeof(magic)) &&
        ppm_token(file, width, sizeof(width)) &&
        ppm_token(file, height, sizeof(height)) &&
        ppm_token(file, maximum, sizeof(maximum)) &&
        magic[0] == 'P' && magic[1] == '6' && magic[2] == '\0' &&
        width[0] == '6' && width[1] == '4' && width[2] == '\0' &&
        height[0] == '3' && height[1] == '2' && height[2] == '\0' &&
        maximum[0] == '2' && maximum[1] == '5' && maximum[2] == '5' &&
        maximum[3] == '\0';
    const size_t read = header_ok ? fread(texture_atlas, 1, sizeof(texture_atlas), file) : 0;
    const int has_extra = fgetc(file);
    fclose(file);
    atlas_loaded = header_ok && read == sizeof(texture_atlas) && has_extra == EOF;
    return atlas_loaded;
}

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

static Color sample_texture(uint8_t id, int axis, int step,
                            float world_x, float world_y, float world_z) {
    unsigned tile = 3;
    switch (id) {
        case BLOCK_GRASS:
            tile = axis == 0 ? (step < 0 ? 0u : 2u) : 1u;
            break;
        case BLOCK_DIRT: tile = 2; break;
        case BLOCK_STONE: case BLOCK_BEDROCK: tile = 3; break;
        case BLOCK_WOOD: tile = axis == 0 ? 5u : 4u; break;
        case BLOCK_LEAVES: tile = 6; break;
        case BLOCK_PLANKS: tile = 7; break;
        default: tile = 3; break;
    }

    float u, v;
    if (axis == 0) { u = world_x; v = world_z; }
    else if (axis == 1) { u = world_z; v = world_y; }
    else { u = world_x; v = world_y; }
    u -= floorf(u);
    v -= floorf(v);
    int tx = (int)(u * TILE_SIZE);
    int ty = (int)((1.0f - v) * TILE_SIZE);
    if (tx >= TILE_SIZE) tx = TILE_SIZE - 1;
    if (ty >= TILE_SIZE) ty = TILE_SIZE - 1;
    const size_t offset =
        ((size_t)(tile / ATLAS_COLUMNS * TILE_SIZE + (unsigned)ty) * ATLAS_WIDTH +
         (size_t)(tile % ATLAS_COLUMNS * TILE_SIZE + (unsigned)tx)) * 3;
    return (Color){texture_atlas[offset], texture_atlas[offset + 1],
                   texture_atlas[offset + 2]};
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
                uint8_t *block, int *face_axis, int *face_step,
                float *distance) {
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
    int entered_axis = 0, entered_step = 0;
    float travelled = 0.0f;
    for (int step = 0; step < 40; ++step) {
        if (y >= WORLD_Y) { *block = BLOCK_AIR; return 0; }
        if (y < 0 || x < 0 || x >= WORLD_X || z < 0 || z >= WORLD_Z) {
            *block = BLOCK_BEDROCK;
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled;
            return 1;
        }
        const uint8_t id = game_block(game, x, y, z);
        if (id != BLOCK_AIR) {
            *block = id;
            *face_axis = entered_axis;
            *face_step = entered_step;
            *distance = travelled;
            return 1;
        }
        if (tx < ty && tx < tz) {
            travelled = tx; x += sx; tx += ddx;
            entered_axis = 1; entered_step = sx;
        } else if (ty < tz) {
            travelled = ty; y += sy; ty += ddy;
            entered_axis = 0; entered_step = sy;
        } else {
            travelled = tz; z += sz; tz += ddz;
            entered_axis = 2; entered_step = sz;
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
            int face_axis, face_step;
            float distance = 0.0f;
            uint32_t color;
            const int hit = cast(game, rx, ry, rz, &id, &face_axis, &face_step,
                                 &distance);
            if (hit) {
                const float hit_x = game->x + rx * distance;
                const float hit_y = game->y + ry * distance;
                const float hit_z = game->z + rz * distance;
                const Color base = atlas_loaded ?
                    sample_texture(id, face_axis, face_step, hit_x, hit_y, hit_z) :
                    block_color(id);
                const float light = face_axis == 0 ?
                    (face_step < 0 ? 1.12f : 0.62f) :
                    (face_axis == 1 ? (face_step > 0 ? 0.88f : 0.79f) :
                                      (face_step < 0 ? 0.74f : 0.83f));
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
