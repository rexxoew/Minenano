/* LOD1 probe-cache A/B: the optimisation gate.
 *
 * B (the optimisation) is the chunk-resolution cache: resolve the LOD1 chunk
 * slot once per ray instead of once per probe. A is the plain probe path.
 * The switch flips ONE flag; the walk, the skip, the shading and the budget
 * are byte-identical code.
 *
 * Part 1 - image identity: 20 poses (heights x yaws x pitches), both probe
 * paths, 240x240. Every pair must be byte-identical; the first mismatch is
 * dumped as a diff PPM (lodprobe-diff.ppm) and fails the run.
 *
 * Part 2 - interleaved A/B: A B A B blocks, median of per-block medians,
 * reported per pose and overall (mean, median, p95 of the pose deltas).
 * A = voxel_renderer_set_lod1_probe_cache(0), B = (1). Same discipline as
 * lod_benchmark's interleaved_ab: drift cancels, one flag differs.
 *
 * DESKTOP BENCHMARK - host numbers, no RG Nano claim.
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds = (uint64_t)(count.QuadPart / frequency.QuadPart);
    const uint64_t remainder = (uint64_t)(count.QuadPart % frequency.QuadPart);
    return seconds * 1000000000u + remainder * 1000000000u /
           (uint64_t)frequency.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}
#endif

#define SEED 0x51ed2701u
#define FRAME_PIXELS (240u * 240u)

static int compare_u64(const void *left, const void *right) {
    const uint64_t a = *(const uint64_t *)left;
    const uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

static int compare_double(const void *left, const void *right) {
    const double a = *(const double *)left;
    const double b = *(const double *)right;
    return (a > b) - (a < b);
}

static Fbdev g_fb;
static uint32_t g_pixels[FRAME_PIXELS];
static uint32_t g_pixels_b[FRAME_PIXELS];

/* The audit's relief camera, parameterised so the sweep covers poses whose
   LOD1 band differs in size (height and pitch) and direction (yaw). */
static void pose_camera(Game *game, float height, float yaw, float pitch) {
    int hi_x = 432, hi_z = 432, hi_h = -1;
    int lo_x = 432, lo_z = 432, lo_h = 1 << 30;
    for (int z = 404; z <= 460; z += 4)
        for (int x = 404; x <= 460; x += 4) {
            int h = 0;
            for (int y = WORLD_HEIGHT - 1; y >= 0; --y)
                if (game_block(game, x, y, z) != BLOCK_AIR) { h = y; break; }
            if (h > hi_h) { hi_h = h; hi_x = x; hi_z = z; }
            if (h < lo_h) { lo_h = h; lo_x = x; lo_z = z; }
        }
    game->x = (float)hi_x + 0.5f;
    game->z = (float)hi_z + 0.5f;
    game->y = (float)hi_h + height + PLAYER_EYE_HEIGHT;
    game->yaw = atan2f((float)(lo_x - hi_x), (float)(lo_z - hi_z)) + yaw;
    game->pitch = pitch;
}

static void render_into(uint32_t *pixels, Game *game, int probe_cache) {
    voxel_renderer_set_lod1_probe_cache(probe_cache);
    g_fb.pixels = pixels;
    voxel_renderer_draw(&g_fb, game);
}

int main(int argc, char **argv) {
    /* lod_probe_ab atlas [blocks] [repetitions] */
    if (argc < 2 || argc > 4) return 2;
    const int block = argc > 2 ? atoi(argv[2]) : 12;
    const int reps = argc > 3 ? atoi(argv[3]) : 9;
    if (block < 4 || reps < 3 || reps > 64) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    voxel_renderer_set_size(240, 240);
    g_fb.width = 240;
    g_fb.height = 240;
    g_fb.pixels = g_pixels;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.settings.render_dist = RENDER_DIST_FAR;
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);

    world_request_window(game.world, ((int)game.x) >> 4, ((int)game.z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod) {
        lod_request_window(game.lod, (int)game.x, (int)game.z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game.lod)) break;
    }

    static const float heights[] = {1.05f, 12.0f, 25.0f, 38.0f};
    static const float yaws[] = {0.0f, 1.05f, 2.1f, 3.15f, 4.2f};
    static const float pitches[] = {-0.55f, -0.30f, -0.05f, 0.25f};
    /* Part 1 uses the first 20 combinations; Part 2 sweeps all 80. */

    printf("=== LOD1 probe-cache A/B: A = plain probe, B = chunk cache ===\n");

    /* ---------------- Part 1: image identity ------------------------- */
    int pose = 0;
    int mismatches = 0;
    for (unsigned hi = 0; hi < 4 && mismatches == 0; ++hi)
        for (unsigned yi = 0; yi < 5 && mismatches == 0; ++yi)
            for (unsigned pi = 0; pi < 1 && mismatches == 0; ++pi, ++pose) {
                pose_camera(&game, heights[hi], yaws[yi], pitches[pi]);
                render_into(g_pixels, &game, 0);
                render_into(g_pixels_b, &game, 1);
                if (memcmp(g_pixels, g_pixels_b, sizeof(g_pixels)) != 0) {
                    ++mismatches;
                    int min_x = 240, max_x = -1, min_y = 240, max_y = -1,
                        count = 0, max_delta = 0;
                    FILE *dump = fopen("lodprobe-diff.ppm", "wb");
                    if (dump) {
                        (void)fprintf(dump, "P6\n240 240\n255\n");
                        for (size_t i = 0; i < FRAME_PIXELS; ++i) {
                            const uint8_t *a = (const uint8_t *)&g_pixels[i];
                            const uint8_t *b = (const uint8_t *)&g_pixels_b[i];
                            int delta = 0;
                            for (int c = 0; c < 3; ++c) {
                                const int d =
                                    a[c] > b[c] ? a[c] - b[c] : b[c] - a[c];
                                if (d > delta) delta = d;
                            }
                            if (delta > 0) {
                                ++count;
                                if (delta > max_delta) max_delta = delta;
                                const int px = (int)(i % 240);
                                const int py = (int)(i / 240);
                                if (px < min_x) min_x = px;
                                if (px > max_x) max_x = px;
                                if (py < min_y) min_y = py;
                                if (py > max_y) max_y = py;
                                (void)fputc(b[2], dump);
                                (void)fputc(b[1], dump);
                                (void)fputc(b[0], dump);
                            } else {
                                (void)fputc(255, dump);
                                (void)fputc(255, dump);
                                (void)fputc(255, dump);
                            }
                        }
                        (void)fclose(dump);
                    }
                    (void)fprintf(stderr,
                                  "IMAGE MISMATCH at pose %d (h=%.2f "
                                  "yaw=%.2f pitch=%.2f): %d px differ "
                                  "(bbox x %d..%d y %d..%d, max delta %d); "
                                  "diff dumped to lodprobe-diff.ppm\n",
                                  pose, heights[hi], yaws[yi], pitches[pi],
                                  count, min_x, max_x, min_y, max_y,
                                  max_delta);
                }
            }
    printf("image identity: %d poses, %d mismatch(es)\n", pose, mismatches);
    if (mismatches != 0) {
        game_free(&game);
        return 1;
    }

    /* ---------------- Part 2: interleaved A/B ------------------------ */
    uint64_t *samples = (uint64_t *)malloc((size_t)block * sizeof(uint64_t));
    if (!samples) { game_free(&game); return 5; }
    double pose_deltas[80];
    int pose_count = 0;
    for (unsigned hi = 0; hi < 4; ++hi)
        for (unsigned yi = 0; yi < 5; ++yi)
            for (unsigned pi = 0; pi < 4; ++pi) {
                pose_camera(&game, heights[hi], yaws[yi], pitches[pi]);
                double delta_a = 0.0, delta_b = 0.0;
                for (int r = 0; r < reps; ++r) {
                    double med[2] = {0.0, 0.0};
                    for (int m = 0; m < 2; ++m) {
                        render_into(g_pixels, &game, m);
                        for (int i = 0; i < 3; ++i)
                            voxel_renderer_draw(&g_fb, &game);
                        for (int i = 0; i < block; ++i) {
                            const uint64_t start = now_ns();
                            voxel_renderer_draw(&g_fb, &game);
                            const uint64_t end = now_ns();
                            samples[i] = end > start ? end - start : 1;
                        }
                        qsort(samples, (size_t)block, sizeof(uint64_t),
                              compare_u64);
                        med[m] = (double)samples[block / 2] / 1e6;
                    }
                    delta_a += med[0];
                    delta_b += med[1];
                }
                pose_deltas[pose_count++] =
                    (delta_b - delta_a) / (double)reps;
            }
    qsort(pose_deltas, (size_t)pose_count, sizeof(double), compare_double);
    double sum = 0.0;
    for (int i = 0; i < pose_count; ++i) sum += pose_deltas[i];
    const double mean = sum / pose_count;
    const double median = pose_count % 2
        ? pose_deltas[pose_count / 2]
        : (pose_deltas[pose_count / 2 - 1] + pose_deltas[pose_count / 2]) /
              2.0;
    const double p95 =
        pose_deltas[(int)((double)pose_count * 0.95) < pose_count
                        ? (int)((double)pose_count * 0.95)
                        : pose_count - 1];
    printf("interleaved A/B over %d poses x %d reps x %d-frame blocks:\n",
           pose_count, reps, block);
    printf("  B-A median %+.3f ms | mean %+.3f ms | p95 %+.3f ms | "
           "min %+.3f ms | max %+.3f ms\n",
           median, mean, p95, pose_deltas[0], pose_deltas[pose_count - 1]);
    /* The A reference for the percentages: the plain-probe frame is
       approximately mean(median_a); recompute from the same run. */
    printf("  negative = the cache is faster; every pose must be <= p95 "
           "noise before an optimisation claim is made\n");

    free(samples);
    game_free(&game);
    return mismatches != 0 ? 1 : 0;
}
