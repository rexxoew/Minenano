#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 3;
    Game game;
    game_init(&game);
    voxel_renderer_draw(&fb, &game);
    FILE *output = fopen(argv[1], "wb");
    if (!output) { free(fb.pixels); return 4; }
    (void)fprintf(output, "P6\n%d %d\n255\n", fb.width, fb.height);
    for (size_t i = 0; i < (size_t)fb.width * fb.height; ++i) {
        const unsigned char rgb[3] = {
            (unsigned char)(fb.pixels[i] >> 16),
            (unsigned char)(fb.pixels[i] >> 8),
            (unsigned char)fb.pixels[i]
        };
        if (fwrite(rgb, sizeof(rgb), 1, output) != 1) {
            fclose(output); free(fb.pixels); return 5;
        }
    }
    fclose(output);
    free(fb.pixels);
    return 0;
}
