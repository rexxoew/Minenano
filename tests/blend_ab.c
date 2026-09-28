/* Ad-hoc: biome-blend A/B (count + ms). Not in suite. */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SEED 0x51ed2701u

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    static const char *scenes[] = {"grass", "low", "flat", "region"};
    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc((size_t)240 * 240, sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    const size_t count = (size_t)240 * 240;
    uint32_t *a = malloc(count * sizeof(uint32_t));
    uint32_t *b = malloc(count * sizeof(uint32_t));
    if (!a || !b) return 5;
    for (int s = 0; s < 4; ++s) {
        if (!preview_setup_scene(&game, scenes[s])) {
            printf("no scene %s\n", scenes[s]);
            continue;
        }
        world_request_window(game.world, ((int)game.x) >> 4,
                             ((int)game.z) >> 4);
        for (int i = 0; i < 300000; ++i) {
            const WorldStepResult r = game_load_progress(&game);
            if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
        }
        voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
        voxel_renderer_set_biome_blend(0);
        clock_t t0 = clock();
        voxel_renderer_draw(&fb, &game);
        clock_t t1 = clock();
        memcpy(a, fb.pixels, count * sizeof(uint32_t));
        voxel_renderer_set_biome_blend(1);
        voxel_renderer_draw(&fb, &game);
        clock_t t2 = clock();
        memcpy(b, fb.pixels, count * sizeof(uint32_t));
        size_t diff = 0;
        int maxd = 0;
        for (size_t p = 0; p < count; ++p) {
            if (a[p] == b[p]) continue;
            ++diff;
            int dr = (int)(a[p] & 0xffu) - (int)(b[p] & 0xffu);
            int dg = (int)((a[p] >> 8) & 0xffu) - (int)((b[p] >> 8) & 0xffu);
            int db =
                (int)((a[p] >> 16) & 0xffu) - (int)((b[p] >> 16) & 0xffu);
            int m = dr < 0 ? -dr : dr;
            if ((dg < 0 ? -dg : dg) > m) m = dg < 0 ? -dg : dg;
            if ((db < 0 ? -db : db) > m) m = db < 0 ? -db : db;
            if (m > maxd) maxd = m;
        }
        printf("%-7s blend diff %5zu maxdelta %3d | off %.1fms on %.1fms\n",
               scenes[s], diff, maxd,
               1000.0 * (t1 - t0) / CLOCKS_PER_SEC,
               1000.0 * (t2 - t1) / CLOCKS_PER_SEC);
    }
    game_free(&game);
    return 0;
}
