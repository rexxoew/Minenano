#include "game.h"

#include <stdio.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

int main(void) {
    Game game;
    game_init(&game);
    CHECK(game.inventory[BLOCK_DIRT] == 20);
    CHECK(game.x > 0.0f && game.x < WORLD_X);
    CHECK(game.z > 0.0f && game.z < WORLD_Z);
    CHECK(game.y > 1.0f && game.y < WORLD_Y);
    for (int z = 0; z < WORLD_Z; ++z)
        for (int x = 0; x < WORLD_X; ++x)
    CHECK(game_block(&game, x, 0, z) == BLOCK_BEDROCK);

    const float start_z = game.z;
    for (int i = 0; i < 20; ++i) game_update(&game, INPUT_FORWARD, 0, 0.05f);
    CHECK(game.z > start_z + 1.0f);

    const float start_yaw = game.yaw;
    game_update(&game, INPUT_RIGHT, 0, 0.05f);
    CHECK(game.yaw > start_yaw);

    game_init(&game);
    game_update(&game, 0, INPUT_BREAK, 0.016f);
    CHECK(game.changed_blocks > 0);
    const unsigned long after_break = game.changed_blocks;
    game_update(&game, 0, INPUT_PLACE, 0.016f);
    CHECK(game.changed_blocks > after_break);
    CHECK(game.inventory[BLOCK_DIRT] < 20);
    game_update(&game, 0, INPUT_NEXT_BLOCK, 0.016f);
    CHECK(game.selected_block != BLOCK_AIR && game.selected_block != BLOCK_BEDROCK);
    game.inventory[BLOCK_WOOD] = 1;
    CHECK(game_craft(&game));
    CHECK(game.inventory[BLOCK_WOOD] == 0 && game.inventory[BLOCK_PLANKS] == 4);
    const float saved_x = game.x, saved_yaw = game.yaw;
    const uint32_t saved_changes = game.changed_blocks;
    const uint8_t saved_block = game_block(&game, 32, 0, 32);
    const uint8_t saved_planks = game.inventory[BLOCK_PLANKS];
    CHECK(game_save(&game));
    game.x = 10.0f;
    game.yaw = 2.0f;
    game.blocks[0] = BLOCK_AIR;
    CHECK(game_load(&game));
    CHECK(game.x == saved_x && game.yaw == saved_yaw);
    CHECK(game.changed_blocks == saved_changes);
    CHECK(game.blocks[0] == BLOCK_BEDROCK);
    CHECK(game.inventory[BLOCK_PLANKS] == saved_planks);
    CHECK(game_block(&game, 32, 0, 32) == saved_block);
    puts("game logic checks passed");
    return 0;
}
