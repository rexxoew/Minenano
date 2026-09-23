#include "game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t checksum(const uint8_t *data, size_t length) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; ++i) hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

static int save_paths(char *path, size_t path_size, char *temp, size_t temp_size) {
    const char *home = getenv("HOME");
#ifdef _WIN32
    const char *separator = "\\";
    if (!home || !home[0]) home = getenv("USERPROFILE");
#else
    const char *separator = "/";
#endif
    if (!home || !home[0]) home = ".";
    const int written = snprintf(path, path_size, "%s%s.minenano-save", home,
                                 home[strlen(home) - 1] == '/' ||
                                 home[strlen(home) - 1] == '\\' ? "" : separator);
    if (written < 0 || (size_t)written >= path_size) return 0;
    const int temp_written = snprintf(temp, temp_size, "%s.tmp", path);
    return temp_written >= 0 && (size_t)temp_written < temp_size;
}

static int write_value(FILE *file, const void *value, size_t size) {
    return fwrite(value, 1, size, file) == size;
}

int game_save(const Game *game) {
    char path[512], temp[520];
    if (!save_paths(path, sizeof(path), temp, sizeof(temp))) return 0;
    FILE *file = fopen(temp, "wb");
    if (!file) return 0;
    const char magic[8] = {'M','I','N','E','N','A','N','O'};
    const uint32_t version = 2, width = WORLD_X, height = WORLD_Y, depth = WORLD_Z;
    const uint32_t hash = checksum(game->blocks, sizeof(game->blocks));
    const int ok = write_value(file, magic, sizeof(magic)) &&
        write_value(file, &version, sizeof(version)) &&
        write_value(file, &width, sizeof(width)) &&
        write_value(file, &height, sizeof(height)) &&
        write_value(file, &depth, sizeof(depth)) &&
        write_value(file, &hash, sizeof(hash)) &&
        write_value(file, &game->x, sizeof(game->x)) &&
        write_value(file, &game->y, sizeof(game->y)) &&
        write_value(file, &game->z, sizeof(game->z)) &&
        write_value(file, &game->yaw, sizeof(game->yaw)) &&
        write_value(file, &game->pitch, sizeof(game->pitch)) &&
        write_value(file, &game->selected_block, sizeof(game->selected_block)) &&
        write_value(file, game->inventory, sizeof(game->inventory)) &&
        write_value(file, game->blocks, sizeof(game->blocks)) &&
        write_value(file, &game->changed_blocks, sizeof(game->changed_blocks)) &&
        fflush(file) == 0;
    if (fclose(file) != 0) return 0;
    if (!ok) { (void)remove(temp); return 0; }
    if (rename(temp, path) != 0) {
        (void)remove(path);
        if (rename(temp, path) != 0) { (void)remove(temp); return 0; }
    }
    return 1;
}

int game_load(Game *game) {
    char path[512], temp[520];
    if (!save_paths(path, sizeof(path), temp, sizeof(temp))) return 0;
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    char magic[8];
    uint32_t version, width, height, depth, hash;
    float x, y, z, yaw, pitch;
    uint8_t selected;
    uint8_t inventory[BLOCK_COUNT];
    uint32_t changed_blocks;
    uint8_t *blocks = (uint8_t *)malloc(sizeof(game->blocks));
    if (!blocks) { fclose(file); return 0; }
    const int ok = fread(magic, 1, sizeof(magic), file) == sizeof(magic) &&
        fread(&version, sizeof(version), 1, file) == 1 &&
        fread(&width, sizeof(width), 1, file) == 1 &&
        fread(&height, sizeof(height), 1, file) == 1 &&
        fread(&depth, sizeof(depth), 1, file) == 1 &&
        fread(&hash, sizeof(hash), 1, file) == 1 &&
        fread(&x, sizeof(x), 1, file) == 1 && fread(&y, sizeof(y), 1, file) == 1 &&
        fread(&z, sizeof(z), 1, file) == 1 && fread(&yaw, sizeof(yaw), 1, file) == 1 &&
        fread(&pitch, sizeof(pitch), 1, file) == 1 &&
        fread(&selected, sizeof(selected), 1, file) == 1 &&
        fread(inventory, 1, sizeof(inventory), file) == sizeof(inventory) &&
        fread(blocks, 1, sizeof(game->blocks), file) == sizeof(game->blocks) &&
        fread(&changed_blocks, sizeof(changed_blocks), 1, file) == 1;
    fclose(file);
    const char expected[8] = {'M','I','N','E','N','A','N','O'};
    if (!ok || memcmp(magic, expected, sizeof(magic)) != 0 || version != 2 ||
        width != WORLD_X || height != WORLD_Y || depth != WORLD_Z ||
        checksum(blocks, sizeof(game->blocks)) != hash ||
        !isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(yaw) ||
        !isfinite(pitch) || x < 1.0f || x >= WORLD_X - 1.0f ||
        z < 1.0f || z >= WORLD_Z - 1.0f || y < 1.0f || y >= WORLD_Y ||
        selected == BLOCK_AIR || selected >= BLOCK_BEDROCK) {
        free(blocks);
        return 0;
    }
    for (size_t i = 0; i < sizeof(game->blocks); ++i) {
        if (blocks[i] >= BLOCK_COUNT) { free(blocks); return 0; }
    }
    for (size_t i = 0; i < sizeof(inventory); ++i) {
        if (inventory[i] > 99) { free(blocks); return 0; }
    }
    memcpy(game->blocks, blocks, sizeof(game->blocks));
    memcpy(game->inventory, inventory, sizeof(game->inventory));
    free(blocks);
    game->x = x; game->y = y; game->z = z;
    game->yaw = yaw; game->pitch = pitch;
    game->selected_block = selected;
    game->changed_blocks = changed_blocks;
    return 1;
}
