#include "game.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>

static size_t index_of(int x, int y, int z) {
    return ((size_t)y * WORLD_Z + (size_t)z) * WORLD_X + (size_t)x;
}

uint8_t game_block(const Game *game, int x, int y, int z) {
    if (x < 0 || x >= WORLD_X || y < 0 || y >= WORLD_Y ||
        z < 0 || z >= WORLD_Z) return BLOCK_BEDROCK;
    return game->blocks[index_of(x, y, z)];
}

static int surface_y(const Game *game, float x, float z) {
    const int bx = (int)floorf(x), bz = (int)floorf(z);
    for (int y = WORLD_Y - 2; y >= 0; --y)
        if (game_block(game, bx, y, bz) != BLOCK_AIR) return y;
    return 0;
}

static int clear_player(const Game *game, float x, float z, int floor_y) {
    if (floor_y < 0 || floor_y + 2 >= WORLD_Y) return 0;
    const float offsets[4][2] = {{-0.22f, -0.22f}, {-0.22f, 0.22f},
                                 {0.22f, -0.22f}, {0.22f, 0.22f}};
    for (int i = 0; i < 4; ++i) {
        const int bx = (int)floorf(x + offsets[i][0]);
        const int bz = (int)floorf(z + offsets[i][1]);
        if (game_block(game, bx, floor_y + 1, bz) != BLOCK_AIR ||
            game_block(game, bx, floor_y + 2, bz) != BLOCK_AIR) return 0;
    }
    return 1;
}

static void generate_world(Game *game) {
    for (int z = 0; z < WORLD_Z; ++z) {
        for (int x = 0; x < WORLD_X; ++x) {
            const float relief = sinf((float)x * 0.18f) * 1.4f +
                                 cosf((float)z * 0.16f) * 1.4f;
            const int height = 5 + (int)roundf(relief);
            for (int y = 0; y <= height; ++y) {
                const size_t i = index_of(x, y, z);
                if (y == 0) game->blocks[i] = BLOCK_BEDROCK;
                else if (y == height) game->blocks[i] = BLOCK_GRASS;
                else if (y >= height - 2) game->blocks[i] = BLOCK_DIRT;
                else game->blocks[i] = BLOCK_STONE;
            }
        }
    }

    /* A few small trees provide visible landmarks in the local terrain. */
    for (int tz = 10; tz < WORLD_Z - 5; tz += 13) {
        for (int tx = 9; tx < WORLD_X - 5; tx += 15) {
            if (tx > 27 && tx < 38 && tz > 27 && tz < 38) continue;
            const int ground = surface_y(game, (float)tx + 0.5f,
                                         (float)tz + 0.5f);
            if (ground + 6 >= WORLD_Y) continue;
            for (int y = ground + 1; y <= ground + 3; ++y)
                game->blocks[index_of(tx, y, tz)] = BLOCK_WOOD;
            for (int z = tz - 2; z <= tz + 2; ++z)
                for (int x = tx - 2; x <= tx + 2; ++x)
                    for (int y = ground + 3; y <= ground + 5; ++y) {
                        const int radius = (x == tx ? 1 : 2) + (z == tz ? 0 : 1);
                        if (radius > 2 || (x == tx && z == tz && y <= ground + 3)) continue;
                        if (game->blocks[index_of(x, y, z)] == BLOCK_AIR)
                            game->blocks[index_of(x, y, z)] = BLOCK_LEAVES;
            }
        }
    }

    /* A small exposed stone outcrop gives the starting valley a rocky landmark. */
    for (int dz = -2; dz <= 2; ++dz) {
        for (int dx = -2; dx <= 2; ++dx) {
            const int radius = dx * dx + dz * dz;
            const int levels = radius <= 1 ? 3 : (radius <= 5 ? 2 :
                                (radius <= 8 ? 1 : 0));
            const int x = 33 + dx, z = 41 + dz;
            const int base = surface_y(game, (float)x + 0.5f,
                                       (float)z + 0.5f);
            for (int level = 1; level <= levels; ++level) {
                const int y = base + level;
                if (y < WORLD_Y - 1)
                    game->blocks[index_of(x, y, z)] = BLOCK_STONE;
            }
        }
    }
}

static int ray_target(const Game *game, int *hit_x, int *hit_y, int *hit_z,
                      int *last_x, int *last_y, int *last_z) {
    const float dx = sinf(game->yaw) * cosf(game->pitch);
    const float dy = sinf(game->pitch);
    const float dz = cosf(game->yaw) * cosf(game->pitch);
    int x = (int)floorf(game->x), y = (int)floorf(game->y);
    int z = (int)floorf(game->z);
    const int sx = dx < 0.0f ? -1 : 1;
    const int sy = dy < 0.0f ? -1 : 1;
    const int sz = dz < 0.0f ? -1 : 1;
    const float ddx = dx == 0.0f ? 1.0e30f : fabsf(1.0f / dx);
    const float ddy = dy == 0.0f ? 1.0e30f : fabsf(1.0f / dy);
    const float ddz = dz == 0.0f ? 1.0e30f : fabsf(1.0f / dz);
    float tx = dx < 0.0f ? (game->x - x) * ddx : (x + 1.0f - game->x) * ddx;
    float ty = dy < 0.0f ? (game->y - y) * ddy : (y + 1.0f - game->y) * ddy;
    float tz = dz < 0.0f ? (game->z - z) * ddz : (z + 1.0f - game->z) * ddz;
    *last_x = x; *last_y = y; *last_z = z;
    for (int step = 0; step < 14; ++step) {
        if (game_block(game, x, y, z) != BLOCK_AIR) {
            *hit_x = x; *hit_y = y; *hit_z = z;
            return 1;
        }
        *last_x = x; *last_y = y; *last_z = z;
        if (tx < ty && tx < tz) { x += sx; tx += ddx; }
        else if (ty < tz) { y += sy; ty += ddy; }
        else { z += sz; tz += ddz; }
    }
    return 0;
}

static void interact(Game *game, int place) {
    int hx, hy, hz, lx, ly, lz;
    if (!ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) return;
    if (!place) {
        const uint8_t harvested = game_block(game, hx, hy, hz);
        if (harvested == BLOCK_BEDROCK) return;
        game->blocks[index_of(hx, hy, hz)] = BLOCK_AIR;
        if (game->inventory[harvested] < 99) game->inventory[harvested]++;
        game->changed_blocks++;
        return;
    }
    const float feet = game->y - 1.65f;
    const float head = feet + 1.8f;
    const int overlaps_player = game->x + 0.22f > (float)lx &&
                                game->x - 0.22f < (float)(lx + 1) &&
                                game->z + 0.22f > (float)lz &&
                                game->z - 0.22f < (float)(lz + 1) &&
                                head > (float)ly && feet < (float)(ly + 1);
    if (overlaps_player || game_block(game, lx, ly, lz) != BLOCK_AIR ||
        lx < 0 || lx >= WORLD_X || ly < 1 || ly >= WORLD_Y - 1 ||
        lz < 0 || lz >= WORLD_Z || game->inventory[game->selected_block] == 0) return;
    game->blocks[index_of(lx, ly, lz)] = game->selected_block;
    game->inventory[game->selected_block]--;
    game->changed_blocks++;
}

void game_init(Game *game) {
    for (size_t i = 0; i < sizeof(game->blocks); ++i) game->blocks[i] = BLOCK_AIR;
    game->yaw = 0.0f;
    game->pitch = -0.18f;
    for (size_t i = 0; i < BLOCK_COUNT; ++i) game->inventory[i] = 0;
    game->inventory[BLOCK_DIRT] = 20;
    game->selected_block = BLOCK_DIRT;
    game->changed_blocks = 0;
    generate_world(game);
    game->x = 32.5f;
    game->z = 32.5f;
    game->y = (float)surface_y(game, game->x, game->z) + 1.65f;
}

void game_update(Game *game, uint32_t held, uint32_t pressed, float dt) {
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;
    if (held & INPUT_LEFT) game->yaw -= 1.8f * dt;
    if (held & INPUT_RIGHT) game->yaw += 1.8f * dt;
    if (held & INPUT_LOOK_UP) game->pitch += 1.2f * dt;
    if (held & INPUT_LOOK_DOWN) game->pitch -= 1.2f * dt;
    if (game->pitch > 0.9f) game->pitch = 0.9f;
    if (game->pitch < -0.9f) game->pitch = -0.9f;

    float forward = 0.0f, side = 0.0f;
    if (held & INPUT_FORWARD) forward += 1.0f;
    if (held & INPUT_BACK) forward -= 1.0f;
    if (forward != 0.0f || side != 0.0f) {
        const float speed = 2.8f * dt;
        const float dx = (sinf(game->yaw) * forward + cosf(game->yaw) * side) * speed;
        const float dz = (cosf(game->yaw) * forward - sinf(game->yaw) * side) * speed;
        const float nx = game->x + dx, nz = game->z + dz;
        const int next_x_y = surface_y(game, nx, game->z);
        if (abs(next_x_y - (int)floorf(game->y - 1.65f)) <= 1 &&
            clear_player(game, nx, game->z, next_x_y)) {
            game->x = nx;
            game->y = (float)next_x_y + 1.65f;
        }
        const int next_z_y = surface_y(game, game->x, nz);
        if (abs(next_z_y - (int)floorf(game->y - 1.65f)) <= 1 &&
            clear_player(game, game->x, nz, next_z_y)) {
            game->z = nz;
            game->y = (float)next_z_y + 1.65f;
        }
    }
    if (pressed & INPUT_BREAK) interact(game, 0);
    if (pressed & INPUT_PLACE) interact(game, 1);
    if (pressed & INPUT_CRAFT) (void)game_craft(game);
    if (pressed & INPUT_NEXT_BLOCK) {
        for (int i = 0; i < BLOCK_COUNT; ++i) {
            game->selected_block++;
            if (game->selected_block >= BLOCK_BEDROCK)
                game->selected_block = BLOCK_GRASS;
            if (game->inventory[game->selected_block] > 0) break;
        }
    }
}

int game_craft(Game *game) {
    if (game->inventory[BLOCK_WOOD] == 0 ||
        game->inventory[BLOCK_PLANKS] > 95) return 0;
    game->inventory[BLOCK_WOOD]--;
    game->inventory[BLOCK_PLANKS] += 4;
    return 1;
}
