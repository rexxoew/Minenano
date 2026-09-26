/* How much of a walk stage's `ns/unit` is the camera pose, and how much is the
 * machine?
 *
 * This exists because two RG Nano calibration sessions disagreed about the
 * section-skip stage by 2.37x (569 -> 240 ns/jump) while the cast stage moved by
 * 1.3% — and the setup that had just been moved out of the timed region is a
 * direction fan amortised over a whole chunk, which cannot account for either.
 * The other variable between the sessions was the pose, and that is what this
 * sweeps: the three walk stages at 4 heights x 6 yaws x 4 pitches, reporting
 * ns/unit for each.
 *
 * What it found, on the build machine, is in `docs/NANO_PERFORMANCE_PROFILE.md`
 * §2.5: DDA STEP 1.57x, CAST RAY 8.05x, SECTION SKIP 2.23x across the sweep. The
 * numbers here are HOST numbers; the point of the tool is the ratio, which is a
 * property of the stage's code and not of the machine it ran on.
 *
 * The stages' unit counts are loop counts, not work counts: a DDA cell step costs
 * more when a ray leaves the world early and less when it crosses empty space,
 * and a cast costs what the ray it was handed costs. So `ns/unit` for these three
 * stages answers "what did this operation cost from here", and a profile that
 * records one pose records one point of a 1.6-8x range.
 *
 * Build and run (a couple of minutes, which is why it is not in `tests/run.sh`):
 *
 *   zig cc -O2 -Iinclude -Isrc/game -Isrc/renderer tests/pose_sweep.c \
 *     src/game/game.c src/game/save.c src/game/world.c src/game/region_store.c \
 *     src/game/worldgen.c src/game/lod.c src/game/calib.c src/renderer/sky.c \
 *     src/renderer/voxel_renderer.c -lm -o build/pose_sweep
 *   ./build/pose_sweep assets/minenano-atlas.ppm
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

#define SEED 0x51ed2701u
#define WIDTH 240

static uint64_t now_ns(void) {
#ifdef _WIN32
    static double per = 0.0;
    LARGE_INTEGER c;
    if (per == 0.0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        per = 1.0e9 / (double)f.QuadPart;
    }
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * per);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

/* One stage at one pose: `chunks` timed chunks, ns per unit. */
static double measure(int stage, Game *game, Fbdev *fb, int chunks) {
    voxel_renderer_calibrate_prepare(stage, game, fb);
    (void)voxel_renderer_calibrate(stage, game, fb, (uint32_t[]){0});
    uint64_t units = 0, ns = 0;
    for (int i = 0; i < chunks; ++i) {
        uint32_t done = 0;
        voxel_renderer_calibrate_prepare(stage, game, fb);
        const uint64_t a = now_ns();
        const int ran = voxel_renderer_calibrate(stage, game, fb, &done);
        const uint64_t b = now_ns();
        if (!ran || done == 0) return -1.0;
        units += done;
        ns += b > a ? b - a : 0;
    }
    return units ? (double)ns / (double)units : -1.0;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    voxel_renderer_set_size(WIDTH, WIDTH);
    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height, 4);
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 5;
    game.world_ready = 1;
    game.day_phase = 0.35f;
    game.settings.render_dist = RENDER_DIST_FAR;
    const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
    game.x = (float)cx + 0.5f;
    game.z = (float)cz + 0.5f;
    world_request_window(game.world, cx >> 4, cz >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod) {
        lod_request_window(game.lod, cx, cz);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game.lod)) break;
    }
    const int ground = worldgen_surface_height(SEED, MINENANO_WORLDGEN_VERSION,
                                               cx, cz);

    printf("%-6s %-6s %-6s | %10s %10s %10s\n", "y", "yaw", "pitch", "dda",
           "cast", "section");
    /* Above WORLD_HEIGHT the caster returns on its first bounds check and the
       stage measures nothing; 30 blocks over the ground is comfortably inside. */
    static const float heights[] = {2.0f, 8.0f, 20.0f, 30.0f};
    static const float yaws[] = {0.0f, 0.8f, 1.6f, 2.4f, 3.2f, 4.5f};
    static const float pitches[] = {-0.6f, -0.1f, 0.05f, 0.5f};
    double sec_min = 1e30, sec_max = 0.0, dda_min = 1e30, dda_max = 0.0;
    double cast_min = 1e30, cast_max = 0.0;
    for (unsigned hi = 0; hi < sizeof(heights) / sizeof(heights[0]); ++hi) {
        for (unsigned yi = 0; yi < sizeof(yaws) / sizeof(yaws[0]); ++yi) {
            for (unsigned pi = 0; pi < sizeof(pitches) / sizeof(pitches[0]);
                 ++pi) {
                game.y = (float)ground + heights[hi] + PLAYER_EYE_HEIGHT;
                game.yaw = yaws[yi];
                game.pitch = pitches[pi];
                const double dda = measure(VOXEL_CALIB_DDA, &game, &fb, 40);
                const double cast = measure(VOXEL_CALIB_CAST, &game, &fb, 10);
                const double sec =
                    measure(VOXEL_CALIB_SECTION_SKIP, &game, &fb, 20);
                if (sec > 0.0) {
                    if (sec < sec_min) sec_min = sec;
                    if (sec > sec_max) sec_max = sec;
                }
                if (dda > 0.0) {
                    if (dda < dda_min) dda_min = dda;
                    if (dda > dda_max) dda_max = dda;
                }
                if (cast > 20.0) {
                    if (cast < cast_min) cast_min = cast;
                    if (cast > cast_max) cast_max = cast;
                }
                printf("%-6.1f %-6.2f %-6.2f | %10.3f %10.1f %10.1f\n",
                       (double)heights[hi], (double)yaws[yi], (double)pitches[pi],
                       dda, cast, sec);
            }
        }
    }
    printf("\ndda     %.3f .. %.3f ns/cell   (%.2fx)\n", dda_min, dda_max,
           dda_max / dda_min);
    printf("cast    %.1f .. %.1f ns/ray   (%.2fx)\n", cast_min, cast_max,
           cast_max / cast_min);
    printf("section %.1f .. %.1f ns/jump  (%.2fx)\n", sec_min, sec_max,
           sec_max / sec_min);
    return 0;
}
