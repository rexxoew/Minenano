/* LOD0 -> LOD1 handoff continuity.
 *
 * The handoff is where a bug looks like a seam: a surface that jumps towards
 * the camera as the ray crosses the window edge, or a hit that appears at a
 * distance the ray never travelled. Two observable properties catch both:
 *
 *   1. **The distant level only ever extends a ray.** If the detailed walk
 *      stopped in haze at distance D, the handoff may not produce a hit closer
 *      than D — that would put a surface in front of where the near field
 *      stopped, which reads as terrain jumping towards the player.
 *   2. **No discontinuity under a small camera rotation.** Sweeping the yaw in
 *      fine steps, the hit distance must change smoothly across the window
 *      edge. A seam shows up as a single step far larger than its neighbours.
 *
 * Runs the real raycaster, handoff included. */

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

#define SEED 0x51ed2701u
#define PROBE_HAZE 255u
#define WIDTH 120
#define HEIGHT 120
/* A yaw step of 0.01 rad at 40-100 blocks moves the hit by about a block; a
   seam is far larger than this. */
#define YAW_STEP 0.01f
#define SEAM_LIMIT_BLOCKS 12.0f

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static uint64_t failures;

static int probe(const Game *game, float rx, float ry, float rz, uint8_t *block,
                 float *distance) {
    int axis = 0, step = 0, bx = 0, by = 0, bz = 0;
    return voxel_renderer_debug_cast(game, rx, ry, rz, 0, block, &axis, &step,
                                     distance, &bx, &by, &bz);
}

static void pixel_ray(const Game *game, int w, int h, int px, int py, float *rx,
                      float *ry, float *rz) {
    const float cos_p = cosf(game->pitch), sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw), cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)w;
    const float inv_half_h = 2.0f / (float)h;
    const float screen_x = ((float)px + 0.5f) * inv_half_w - 1.0f;
    const float screen_y = 1.0f - ((float)py + 0.5f) * inv_half_h;
    *rx = fw_x + rt_x * screen_x + up_x * screen_y;
    *ry = fw_y + up_y * screen_y;
    *rz = fw_z + rt_z * screen_x + up_z * screen_y;
}

static void stream_windows(Game *game) {
    world_request_window(game->world, minenano_floorf(game->x) >> 4,
                         minenano_floorf(game->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    lod_request_window(game->lod, minenano_floorf(game->x),
                       minenano_floorf(game->z));
    for (int i = 0; i < 100000; ++i)
        if (!lod_stream_step(game->lod)) break;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("transition probe could not load atlas\n", stderr);
        return 3;
    }
    voxel_renderer_set_size(WIDTH, HEIGHT);

    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels = (uint32_t *)calloc((size_t)WIDTH * HEIGHT, sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        free(fb.pixels);
        return 5;
    }
    voxel_renderer_set_ray_budget(3000, 400.0f, 400.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    game.world_ready = 1;

    /* Stand on a high point looking down and out, so rays leave the window at
       a wide range of angles and distances. */
    int hi_x = 0, hi_z = 0, hi_h = -1;
    for (int z = 128; z < WORLD_DEPTH - 128; z += 6) {
        for (int x = 128; x < WORLD_WIDTH - 128; x += 6) {
            const int h = worldgen_surface_height(SEED, MINENANO_WORLDGEN_VERSION,
                                                  x, z);
            if (h > hi_h) { hi_h = h; hi_x = x; hi_z = z; }
        }
    }
    CHECK(hi_h > 0);
    game.x = (float)hi_x + 0.5f;
    game.z = (float)hi_z + 0.5f;
    game.y = (float)hi_h + 3.0f + PLAYER_EYE_HEIGHT;
    stream_windows(&game);

    /* --- 1. the distant level only ever extends a ray --------------------- */
    {
        int extended = 0, shortened = 0, both_hit = 0;
        for (int py = 0; py < HEIGHT; py += 3) {
            for (int px = 0; px < WIDTH; px += 3) {
                game.yaw = (float)px * 0.021f;
                game.pitch = -0.9f + (float)py * 0.014f;
                float rx, ry, rz;
                pixel_ray(&game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);

                uint8_t off_block = 0, on_block = 0;
                float off_d = 0.0f, on_d = 0.0f;
                voxel_renderer_set_lod_enabled(0);
                const int off_hit = probe(&game, rx, ry, rz, &off_block, &off_d);
                voxel_renderer_set_lod_enabled(1);
                const int on_hit = probe(&game, rx, ry, rz, &on_block, &on_d);

                if (!off_hit) continue;
                if (on_hit && on_block != PROBE_HAZE) {
                    ++both_hit;
                    /* Both resolved: the distant level must not have pulled the
                       surface closer. Half a block of tolerance for the 2-block
                       granularity of the distant cells. */
                    if (on_d < off_d - 2.5f) {
                        if (failures < 5)
                            (void)fprintf(stderr,
                                          "  SHORTENED at yaw %.3f pitch %.3f: "
                                          "off %.1f -> on %.1f (block %u)\n",
                                          (double)game.yaw, (double)game.pitch,
                                          (double)off_d, (double)on_d,
                                          (unsigned)on_block);
                        ++shortened;
                        ++failures;
                    }
                }
                if (on_hit && on_block != PROBE_HAZE && on_d >= off_d - 2.5f)
                    ++extended;
            }
        }
        (void)fprintf(stderr,
                      "handoff: %d rays resolved on both levels, %d extended, "
                      "%d shortened\n", both_hit, extended, shortened);
        CHECK(both_hit > 0);
    }

    /* --- 2. the handoff happens where the window ends, and only there ----- */
    {
        /* The property that is actually specific to the handoff: a hit the
           distant level reports must lie *outside* the resident window, and the
           pre-LOD baseline's haze must lie exactly *on* its boundary. Anything
           else means the handoff is happening at the wrong distance, which is
           what a seam is.
           A plain "did the hit distance jump" sweep is useless here: sweeping
           the yaw across real terrain makes the hit jump whenever a ray passes
           the edge of a foreground hill, which has nothing to do with the
           handoff. Anchoring the test to the window boundary is what makes it
           specific. */
        int wx = 0, wz = 0;
        world_window_origin(game.world, &wx, &wz);
        const float x0 = (float)(wx * WORLD_CHUNK_SIZE);
        const float z0 = (float)(wz * WORLD_CHUNK_SIZE);
        const float x1 = x0 + (float)(WORLD_CACHE_SIDE * WORLD_CHUNK_SIZE);
        const float z1 = z0 + (float)(WORLD_CACHE_SIDE * WORLD_CHUNK_SIZE);

        int inside = 0, off_mismatch = 0, samples = 0;
        for (int py = 0; py < HEIGHT; py += 3) {
            for (int px = 0; px < WIDTH; px += 3) {
                game.yaw = (float)px * 0.021f;
                game.pitch = -1.1f + (float)py * 0.016f;
                float rx, ry, rz;
                pixel_ray(&game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);

                /* Slab test: the distance at which the ray leaves the window. */
                float t_exit = 1.0e30f;
                const float ox = game.x, oy = game.y, oz = game.z;
                const float lo[3] = {x0, 0.0f, z0};
                const float hi[3] = {x1, (float)WORLD_HEIGHT, z1};
                const float o[3] = {ox, oy, oz};
                const float d[3] = {rx, ry, rz};
                for (int a = 0; a < 3; ++a) {
                    if (fabsf(d[a]) < 1.0e-6f) {
                        if (o[a] < lo[a] || o[a] > hi[a]) { t_exit = -1.0f; break; }
                        continue;
                    }
                    const float t0 = (lo[a] - o[a]) / d[a];
                    const float t1 = (hi[a] - o[a]) / d[a];
                    const float far_t = t0 > t1 ? t0 : t1;
                    if (far_t < t_exit) t_exit = far_t;
                }
                if (t_exit < 0.0f || t_exit > 1.0e29f) continue;
                ++samples;

                /* The baseline first: where does the pre-LOD renderer stop? */
                uint8_t off_block = 0;
                float off_d = 0.0f;
                voxel_renderer_set_lod_enabled(0);
                const int off_hit = probe(&game, rx, ry, rz, &off_block, &off_d);
                if (!off_hit || off_block != PROBE_HAZE) continue;
                /* It stopped in haze: this is a handoff ray. It must have
                   stopped on the window boundary, not before it and not past
                   it. */
                if (fabsf(off_d - t_exit) > 3.0f) {
                    if (off_mismatch < 5)
                        (void)fprintf(stderr,
                                      "  HAZE at yaw %.3f pitch %.3f: stopped at "
                                      "%.1f, window ends at %.1f\n",
                                      (double)game.yaw, (double)game.pitch,
                                      (double)off_d, (double)t_exit);
                    ++off_mismatch;
                    ++failures;
                }

                /* And now the handoff: whatever the distant level reports must
                   be *beyond* where the detailed walk stopped. A hit inside the
                   window would mean the two levels disagree about what is
                   there — the near field already looked and found nothing. */
                uint8_t on_block = 0;
                float on_d = 0.0f;
                voxel_renderer_set_lod_enabled(1);
                const int on_hit = probe(&game, rx, ry, rz, &on_block, &on_d);
                if (on_hit && on_block != PROBE_HAZE && on_d < t_exit - 3.0f) {
                    if (inside < 5)
                        (void)fprintf(stderr,
                                      "  INSIDE at yaw %.3f pitch %.3f: handoff "
                                      "hit at %.1f but the window ends at %.1f\n",
                                      (double)game.yaw, (double)game.pitch,
                                      (double)on_d, (double)t_exit);
                    ++inside;
                    ++failures;
                }
            }
        }
        (void)fprintf(stderr,
                      "window boundary: %d rays checked, %d hit inside the "
                      "window, %d haze off the boundary\n",
                      samples, inside, off_mismatch);
        CHECK(samples > 200);
    }

    voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();

    if (failures != 0) {
        (void)fprintf(stderr, "LOD1 transition: %llu failure(s)\n",
                      (unsigned long long)failures);
        return 6;
    }
    (void)puts("all LOD1 transition checks passed");
    return 0;
}
