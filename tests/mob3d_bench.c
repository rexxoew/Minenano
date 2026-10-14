/* Mob 3D cost: full frames with 0/1/4/8/16/24 visible mobs on a flat arena.
 *
 * Reports per case: ms/frame, the delta vs the empty frame (mob visibility
 * rays + model cost, HOST-NOISY: whole-frame deltas swing milliseconds with
 * machine load, so the delta column is reported, never gated), boxes/faces/
 * pixels per frame from the module counters, and the stage split
 * (transform/project/raster ns per mob) from the runtime profiler.
 *
 * Gates (host, deterministic): the 8-mob per-mob stage total stays under
 * 60 us (the frame delta cannot gate anything: on a loaded host it swings
 * +-5 ms run to run with identical pixels, while the stage split repeats
 * to ~1 us), and no mob ever emits more than its boxes x 6 faces (72 for
 * the 11-box pig). No wall-clock assertion tighter than that: CI hosts
 * vary, the report carries the numbers.
 */
#include "fbdev.h"
#include "game.h"
#include "mob_model.h"
#include "mobs.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                       __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define WIDTH 240
#define HEIGHT 240
#define ARENA 16
#define FLOOR 3
#define CLEAR_TOP 32
#define FRAMES 30
#define WARMUP 3

static unsigned long long now_ns(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (unsigned long long)ts.tv_sec * 1000000000ull +
           (unsigned long long)ts.tv_nsec;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("mob3d-bench could not load atlas\n", stderr);
        return 3;
    }
    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels =
        (uint32_t *)calloc((size_t)WIDTH * HEIGHT, sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) {
        free(fb.pixels);
        return 5;
    }
    voxel_renderer_set_ray_budget(2000, 64.0f, 32.0f);
    game.x = 8.5f;
    game.y = (float)FLOOR + PLAYER_EYE_HEIGHT;
    game.z = 8.5f;
    game.yaw = 1.5707963f;
    game.pitch = 0.0f;
    world_request_window(game.world, 0, 0);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(&game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) break;
    }
    for (int z = 0; z < ARENA; ++z) {
        for (int x = 0; x < ARENA; ++x) {
            (void)game_set_block(&game, x, 0, z, BLOCK_BEDROCK);
            for (int y = 1; y <= FLOOR - 1; ++y)
                (void)game_set_block(&game, x, y, z, BLOCK_STONE);
            for (int y = FLOOR; y <= CLEAR_TOP; ++y)
                (void)game_set_block(&game, x, y, z, BLOCK_AIR);
        }
    }
    static const int counts[6] = {0, 1, 4, 8, 16, 24};
    static const uint8_t kinds[3] = {MOB_KIND_PIG, MOB_KIND_SHEEP,
                                     MOB_KIND_ZOMBIE};
    double base_ms = 0.0;
    (void)printf("mobs  ms_frame  mob_ms  boxes  faces  pixels  "
                 "xform_us  proj_us  rast_us\n");
    for (int c = 0; c < 6; ++c) {
        memset(&game.mobs, 0, sizeof(game.mobs));
        for (int i = 0; i < counts[c]; ++i) {
            /* Grid the bench actually draws: depths 3..8, lateral spread
               within the 0.68 half-tangent at every depth, so the strict
               mc == counts*FRAMES gate below measures N visible mobs, not
               N placed minus frustum culls. (The old grid reached ±2.7
               lateral at depth 2; that only stayed on screen while the
               projection bug pulled every mob toward the frame centre.) */
            const float x = 11.5f + (float)(i % 6);
            const float z = 8.5f + (float)(((i / 6) % 4) - 1) * 0.8f +
                            (float)(i % 2) * 0.2f;
            mob_setup(&game.mobs.mobs[i], kinds[i % 3], x, (float)FLOOR,
                      z);
            game.mobs.mobs[i].ai_state = MOB_AI_WANDER;
            game.mobs.mobs[i].state_timer = (float)i * 0.23f;
            game.mobs.mobs[i].yaw = (float)i * 1.1f;
        }
        mob_model_profile_enable(1);
        for (int f = 0; f < WARMUP; ++f) {
            memset(fb.pixels, 0,
                   (size_t)WIDTH * HEIGHT * sizeof(uint32_t));
            voxel_renderer_draw(&fb, &game);
        }
        mob_model_stats_reset();
        mob_model_profile_reset();
        const unsigned long long t0 = now_ns();
        for (int f = 0; f < FRAMES; ++f) {
            memset(fb.pixels, 0,
                   (size_t)WIDTH * HEIGHT * sizeof(uint32_t));
            voxel_renderer_draw(&fb, &game);
        }
        const unsigned long long t1 = now_ns();
        int boxes = 0, faces = 0, pixels = 0;
        unsigned long long xt = 0, pt = 0, rt = 0, mc = 0;
        mob_model_stats_get(&boxes, &faces, &pixels);
        mob_model_profile_get(&xt, &pt, &rt, &mc);
        const double ms = (double)(t1 - t0) / 1000000.0 / (double)FRAMES;
        if (counts[c] == 0) base_ms = ms;
        const double delta = ms - base_ms;
        const double per = counts[c] > 0 ? delta / (double)counts[c] : 0.0;
        (void)per;
        (void)printf("%4d  %8.3f  %7.3f  %5d  %5d  %6d  %7.2f  %7.2f  %7.2f\n",
                     counts[c], ms, delta, boxes / FRAMES, faces / FRAMES,
                     pixels / FRAMES,
                     mc > 0 ? (double)xt / 1000.0 / (double)mc : 0.0,
                     mc > 0 ? (double)pt / 1000.0 / (double)mc : 0.0,
                     mc > 0 ? (double)rt / 1000.0 / (double)mc : 0.0);
        if (counts[c] > 0) {
            CHECK(faces / FRAMES <= counts[c] * 72);
            CHECK(mc == (unsigned long long)counts[c] * FRAMES);
        }
        /* Stage tripwire at the 8-mob row: per-mob transform + project +
           raster under 60 us. Deterministic (repeats to ~1 us); the frame
           delta above is the reporter, not the gate. */
        if (counts[c] == 8 && mc > 0) {
            const double stage_us =
                ((double)xt + (double)pt + (double)rt) / 1000.0 /
                (double)mc;
            CHECK(stage_us < 60.0);
        }
    }
    voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    (void)printf("mob3d-bench gates passed\n");
    return 0;
}
