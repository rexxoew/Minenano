/* Moonlight/night readability probe (FASE: night model, measurement only).
 *
 * Renders terrain scenes across day/night phases and reports per-provenance
 * mean luminance plus a whole-frame hash. The day rows are the 0px gate for
 * any night-model change; the night rows quantify readability (terrain mean
 * vs sky mean). Kept unwired like other instruments; build line:
 *   zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
 *     -I include -I src/game -I src/renderer -I tests \
 *     tests/moon_probe.c tests/preview_scenes.c \
 *     -L build/tests -lminenano_testing -lm -o build/tests/moon_probe.exe
 * Usage: moon_probe <atlas> [seed_hex]
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u

static double luminance(uint32_t px) {
    const double r = (double)((px >> 16) & 255u);
    const double g = (double)((px >> 8) & 255u);
    const double b = (double)(px & 255u);
    return 0.299 * r + 0.587 * g + 0.114 * b;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: moon_probe <atlas> [seed_hex]\n", stderr);
        return 2;
    }
    const uint32_t seed =
        argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 16) : SEED;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, seed)) return 7;
    game.settings.render_dist = RENDER_DIST_FAR;
    voxel_renderer_set_size(240, 240);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_source_map(1);
    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    const size_t npx = (size_t)240 * 240;
    fb.pixels = calloc(npx, sizeof(uint32_t));
    uint8_t *srcmap = malloc(npx);
    if (!fb.pixels || !srcmap) return 4;

    static const char *scenes[] = {"flat", "forest", "water", "grass"};
    static const float phases[] = {0.00f, 0.05f, 0.10f, 0.90f, 0.95f,
                                   0.25f, 0.50f, 0.75f};
    puts("scene,phase,cls,n,mean_lum,frame_hash");
    for (int si = 0; si < 4; ++si) {
        if (!preview_setup_scene(&game, scenes[si])) {
            printf("scene setup failed: %s\n", scenes[si]);
            return 8;
        }
        world_request_window(game.world, ((int)game.x) >> 4,
                             ((int)game.z) >> 4);
        for (int i = 0; i < 300000; ++i) {
            WorldStepResult r = world_stream_step(game.world);
            if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
        }
        if (game.lod) {
            lod_request_window(game.lod, (int)game.x, (int)game.z);
            for (int i = 0; i < 100000; ++i)
                if (!lod_stream_step(game.lod)) break;
        }
        for (int pi = 0; pi < 8; ++pi) {
            game.day_phase = phases[pi];
            for (int w = 0; w < 2; ++w) {
                voxel_renderer_set_lod_stats(0);
                voxel_renderer_draw(&fb, &game);
            }
            voxel_renderer_get_source_map(srcmap, npx);
            uint64_t hash = 1469598103934665603ull;
            double sum[5] = {0, 0, 0, 0, 0};
            uint64_t cnt[5] = {0, 0, 0, 0, 0};
            for (size_t i = 0; i < npx; ++i) {
                const uint32_t px = fb.pixels[i];
                hash ^= px + 0x9E3779B9u + (hash << 6) + (hash >> 2);
                const int c = srcmap[i] < 5 ? srcmap[i] : 4;
                sum[c] += luminance(px);
                ++cnt[c];
            }
            static const char *cls[] = {"miss", "lod0", "lod1", "haze",
                                        "water"};
            for (int c = 0; c < 5; ++c)
                printf("%s,%.2f,%s,%llu,%.2f,%llx\n", scenes[si], phases[pi],
                       cls[c], (unsigned long long)cnt[c],
                       cnt[c] ? sum[c] / (double)cnt[c] : 0.0, hash);
        }
    }
    free(srcmap);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    puts("moon_probe done");
    return 0;
}
