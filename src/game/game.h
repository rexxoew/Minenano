#ifndef MINENANO_GAME_H
#define MINENANO_GAME_H

#include <stdint.h>

#define WORLD_X 64
#define WORLD_Y 16
#define WORLD_Z 64

enum {
    BLOCK_AIR = 0,
    BLOCK_GRASS,
    BLOCK_DIRT,
    BLOCK_STONE,
    BLOCK_WOOD,
    BLOCK_LEAVES,
    BLOCK_PLANKS,
    BLOCK_BEDROCK,
    BLOCK_COUNT
};

enum {
    INPUT_FORWARD = 1u << 0,
    INPUT_BACK = 1u << 1,
    INPUT_LEFT = 1u << 2,
    INPUT_RIGHT = 1u << 3,
    INPUT_BREAK = 1u << 4,
    INPUT_PLACE = 1u << 5,
    INPUT_NEXT_BLOCK = 1u << 6,
    INPUT_SAVE = 1u << 7,
    INPUT_LOAD = 1u << 8,
    INPUT_CRAFT = 1u << 9,
    INPUT_EXIT = 1u << 10,
    INPUT_LOOK_UP = 1u << 11,
    INPUT_LOOK_DOWN = 1u << 12
};

typedef struct {
    float x, y, z;
    float yaw;
    float pitch;
    uint8_t blocks[WORLD_X * WORLD_Y * WORLD_Z];
    uint8_t inventory[BLOCK_COUNT];
    uint8_t selected_block;
    uint32_t changed_blocks;
} Game;

void game_init(Game *game);
void game_update(Game *game, uint32_t held, uint32_t pressed, float dt);
uint8_t game_block(const Game *game, int x, int y, int z);
int game_save(const Game *game);
int game_load(Game *game);
int game_craft(Game *game);

#endif
