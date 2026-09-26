#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    if (!voxel_renderer_load_atlas(argv[2])) return 3;

    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height, sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) { free(fb.pixels); return 6; }
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }

    /* Build the showcase around the streamed spawn window. */
    const int cx = (int)game.x, cz = (int)game.z;

    /* Clear a wide showcase arena so the generated terrain cannot occlude it. */
    for (int z = cz - 20; z <= cz + 24; ++z) {
        for (int x = cx - 20; x <= cx + 20; ++x) {
            for (int y = 1; y < 60; ++y) {
                (void)game_set_block(&game, x, y, z, BLOCK_AIR);
            }
        }
    }

    /* Base ground at Y=3 */
    for (int z = cz - 8; z <= cz + 16; ++z) {
        for (int x = cx - 8; x <= cx + 8; ++x) {
            (void)game_set_block(&game, x, 2, z, BLOCK_STONE);
        }
    }

    /* 1. Water pool in foreground */
    for (int z = cz + 4; z <= cz + 8; ++z) {
        for (int x = cx - 5; x <= cx + 1; ++x) {
            (void)game_set_block(&game, x, 2, z, BLOCK_SAND);
            (void)game_set_block(&game, x, 3, z, BLOCK_WATER);
        }
    }

    /* 2. Sand beach bordering the water */
    for (int x = cx - 6; x <= cx + 2; ++x) {
        (void)game_set_block(&game, x, 3, cz + 3, BLOCK_SAND);
        (void)game_set_block(&game, x, 3, cz + 9, BLOCK_SAND);
    }
    (void)game_set_block(&game, cx - 6, 3, cz + 5, BLOCK_SAND);
    (void)game_set_block(&game, cx - 6, 3, cz + 6, BLOCK_SAND);
    (void)game_set_block(&game, cx - 6, 3, cz + 7, BLOCK_SAND);

    /* 3. Dirt and Grass terrace on the right / midground */
    for (int z = cz + 2; z <= cz + 12; ++z) {
        for (int x = cx + 2; x <= cx + 7; ++x) {
            (void)game_set_block(&game, x, 3, z, BLOCK_DIRT);
            (void)game_set_block(&game, x, 4, z, BLOCK_GRASS);
        }
    }

    /* 4. Stone cliff on the far right */
    for (int z = cz + 5; z <= cz + 11; ++z) {
        for (int x = cx + 5; x <= cx + 7; ++x) {
            (void)game_set_block(&game, x, 5, z, BLOCK_STONE);
            (void)game_set_block(&game, x, 6, z, BLOCK_STONE);
        }
    }

    /* 5. Tree (Wood trunk + Leaves) on grass terrace */
    const int tx = cx + 3, tz = cz + 6;
    for (int y = 5; y <= 8; ++y) (void)game_set_block(&game, tx, y, tz, BLOCK_WOOD);
    for (int lz = tz - 2; lz <= tz + 2; ++lz) {
        for (int lx = tx - 2; lx <= tx + 2; ++lx) {
            for (int ly = 7; ly <= 9; ++ly) {
                if (abs(lx - tx) + abs(lz - tz) > 2) continue;
                if (game_block(&game, lx, ly, lz) == BLOCK_AIR)
                    (void)game_set_block(&game, lx, ly, lz, BLOCK_LEAVES);
            }
        }
    }

    /* 6. Wooden Planks structure */
    (void)game_set_block(&game, cx - 3, 3, cz + 2, BLOCK_PLANKS);
    (void)game_set_block(&game, cx - 2, 3, cz + 2, BLOCK_PLANKS);
    (void)game_set_block(&game, cx - 2, 4, cz + 2, BLOCK_PLANKS);

    /* Player viewpoint */
    game.x = (float)cx - 1.5f;
    game.z = (float)cz + 1.0f;
    game.y = 3.0f + PLAYER_EYE_HEIGHT;
    game.yaw = 0.45f;
    game.pitch = -0.16f;

    voxel_renderer_draw(&fb, &game);

    FILE *output = fopen(argv[1], "wb");
    if (!output) { free(fb.pixels); return 5; }
    (void)fprintf(output, "P6\n%d %d\n255\n", fb.width, fb.height);
    for (size_t i = 0; i < (size_t)fb.width * fb.height; ++i) {
        const unsigned char rgb[3] = {
            (unsigned char)(fb.pixels[i] >> 16),
            (unsigned char)(fb.pixels[i] >> 8),
            (unsigned char)fb.pixels[i]
        };
        (void)fwrite(rgb, sizeof(rgb), 1, output);
    }
    fclose(output);
    game_free(&game);
    free(fb.pixels);
    puts("demo scene rendered");
    return 0;
}
