/* FASE shapes — image gate and interleaved cost A/B.
 *
 * Two questions in one harness, because both need the same frame pair:
 *
 *   1. IMAGE GATE. The shape layer is supposed to CHANGE the picture, and to
 *      change it correctly — a slab is half a block tall, so the pixels behind
 *      its empty half must show what is behind it. So the gate is not "0 px";
 *      it is "a documented, explained difference", and the harness writes
 *      BEFORE / AFTER / DIFF so the difference can be looked at rather than
 *      trusted. The control is the same scene with no partial blocks in it:
 *      there the two frames must be byte-identical, and that is the 0 px claim.
 *
 *   2. COST. The shape layer reads block metadata on a hit and inside the body
 *      sweep. That cost has never been measured. A B A B ... interleaved, as
 *      the project requires, so host drift cancels.
 *
 * Usage: shapes_image_gate atlas [res] [reps] [block]
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "shapes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define DAY_PHASE 0.35f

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
    return seconds * 1000000000u +
           remainder * 1000000000u / (uint64_t)frequency.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}
#endif

static int compare_u64(const void *left, const void *right) {
    const uint64_t a = *(const uint64_t *)left;
    const uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

static void write_ppm(const char *path, const uint32_t *pixels, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; ++i) {
        fputc((int)((pixels[i] >> 16) & 255u), f);
        fputc((int)((pixels[i] >> 8) & 255u), f);
        fputc((int)(pixels[i] & 255u), f);
    }
    fclose(f);
}

/* A scene made of nothing but partial blocks, framed so the row fills a band
   of the screen, plus the same camera over a scene with none. */
static void build_scene(Game *game, int with_shapes, int *out_ty) {
    const int cx = (int)game->x, cz = (int)game->z;
    const int fy = (int)(game->y - PLAYER_EYE_HEIGHT) - 1;
    for (int dx = -6; dx <= 8; ++dx)
        for (int dz = -4; dz <= 4; ++dz) {
            game_set_block(game, cx + dx, fy, cz + dz, BLOCK_STONE);
            for (int dy = 1; dy <= 6; ++dy)
                game_set_block(game, cx + dx, fy + dy, cz + dz, BLOCK_AIR);
        }
    const int ty = fy + 1;
    if (with_shapes) {
        /* A bottom slab, an upper slab, a fence, stairs and a torch, twice,
           so both the geometry and the metadata path are exercised. */
        game_set_block(game, cx + 2, ty, cz, BLOCK_SLAB);
        game_set_meta(game, cx + 2, ty, cz, 0);
        game_set_block(game, cx + 3, ty, cz, BLOCK_SLAB);
        game_set_meta(game, cx + 3, ty, cz, SHAPE_META_SLAB_TOP);
        game_set_block(game, cx + 4, ty, cz, BLOCK_FENCE);
        game_set_meta(game, cx + 4, ty, cz, 0);
        game_set_block(game, cx + 5, ty, cz, BLOCK_WOOD_STAIRS);
        game_set_meta(game, cx + 5, ty, cz, 0);
        game_set_block(game, cx + 6, ty, cz, BLOCK_TORCH);
        game_set_meta(game, cx + 6, ty, cz, 0);
        game_set_block(game, cx + 2, ty, cz + 2, BLOCK_SLAB);
        game_set_meta(game, cx + 2, ty, cz + 2, 0);
        game_set_block(game, cx + 4, ty, cz + 2, BLOCK_FENCE);
        game_set_meta(game, cx + 4, ty, cz + 2, 0);
        game_set_block(game, cx + 6, ty, cz + 2, BLOCK_SNOW_LAYER);
        game_set_meta(game, cx + 6, ty, cz + 2, 3);
    }
    *out_ty = ty;
}

static void aim(Game *game, int ty) {
    game->x = (float)(int)game->x - 2.0f;
    game->z = (float)(int)game->z + 1.0f;
    game->y = (float)ty + PLAYER_EYE_HEIGHT;
    game->yaw = 1.5707964f;   /* looking +X */
    game->pitch = -0.12f;
    game->grounded = 1;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const int res = argc > 2 ? atoi(argv[2]) : 240;
    const int reps = argc > 3 ? atoi(argv[3]) : 9;
    const int block = argc > 4 ? atoi(argv[4]) : 8;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    Game game;
    memset(&game, 0, sizeof game);
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = DAY_PHASE;
    game.settings.render_dist = 2;
    voxel_renderer_set_size(res, res);

    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    const size_t count = (size_t)fb.width * (size_t)fb.height;
    fb.pixels = calloc(count, sizeof(uint32_t));
    uint32_t *before = malloc(count * sizeof(uint32_t));
    uint32_t *after = malloc(count * sizeof(uint32_t));
    if (!fb.pixels || !before || !after) return 4;

    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);

    int failures = 0;

    /* --- The 0 px control: a scene with no partial blocks ------------------ */
    for (int pass = 0; pass < 2; ++pass) {
        const int with_shapes = pass;
        int ty = 0;
        build_scene(&game, with_shapes, &ty);
        aim(&game, ty);

        voxel_renderer_set_shape_hit(0);
        voxel_renderer_draw(&fb, &game);
        memcpy(before, fb.pixels, count * sizeof(uint32_t));
        voxel_renderer_set_shape_hit(1);
        voxel_renderer_draw(&fb, &game);
        memcpy(after, fb.pixels, count * sizeof(uint32_t));

        size_t diff = 0, first = 0;
        int have_first = 0;
        for (size_t i = 0; i < count; ++i) {
            if (before[i] != after[i]) {
                ++diff;
                if (!have_first) { first = i; have_first = 1; }
            }
        }
        const char *label = with_shapes ? "shapes" : "control";
        printf("%-8s px %6llu / %llu (%5.2f%%)", label,
               (unsigned long long)diff, (unsigned long long)count,
               100.0 * (double)diff / (double)count);
        if (have_first)
            printf(" | first (%d,%d) before #%06x after #%06x",
                   (int)(first % (size_t)fb.width),
                   (int)(first / (size_t)fb.width),
                   before[first] & 0xffffffu, after[first] & 0xffffffu);
        printf("\n");

        if (with_shapes) {
            /* The scene is made of partial blocks, so the picture MUST change:
               a slab is half a block tall and the pixels behind its empty half
               have to show what is behind it. What is not acceptable is a
               change of zero (the shapes never took effect) or a change so
               large the scene stopped being the scene. */
            if (diff == 0) {
                fputs("FAIL: the shape scene rendered identically with the "
                      "shape layer off — it never took effect\n", stderr);
                ++failures;
            }
            write_ppm("build/shapes-gate-before.ppm", before, fb.width, fb.height);
            write_ppm("build/shapes-gate-after.ppm", after, fb.width, fb.height);
            uint32_t *heat = malloc(count * sizeof(uint32_t));
            if (heat) {
                for (size_t i = 0; i < count; ++i)
                    heat[i] = before[i] != after[i] ? 0xff00ffu : 0x000000u;
                write_ppm("build/shapes-gate-diff.ppm", heat, fb.width, fb.height);
                free(heat);
            }
        } else if (diff != 0) {
            fprintf(stderr,
                    "FAIL: a scene with no partial blocks changed by %llu px — "
                    "the shape layer must be a no-op where there are no "
                    "shapes\n", (unsigned long long)diff);
            ++failures;
        }
    }

    /* --- Interleaved cost A/B on the shape scene --------------------------- */
    {
        int ty = 0;
        build_scene(&game, 1, &ty);
        aim(&game, ty);
        uint64_t *base = malloc((size_t)reps * sizeof(uint64_t));
        uint64_t *delta = malloc((size_t)reps * sizeof(uint64_t));
        if (!base || !delta) return 4;
        for (int r = 0; r < reps; ++r) {
            uint64_t median[2];
            for (int state = 0; state < 2; ++state) {
                voxel_renderer_set_shape_hit(state);
                for (int i = 0; i < 3; ++i) voxel_renderer_draw(&fb, &game);
                uint64_t samples[64];
                if (block > 64) return 5;
                for (int i = 0; i < block; ++i) {
                    const uint64_t t0 = now_ns();
                    voxel_renderer_draw(&fb, &game);
                    samples[i] = now_ns() - t0;
                }
                qsort(samples, (size_t)block, sizeof(uint64_t), compare_u64);
                median[state] = samples[block / 2];
            }
            base[r] = median[0];
            delta[r] = (int64_t)median[1] - (int64_t)median[0] < 0
                           ? 0u
                           : (uint64_t)((int64_t)median[1] - (int64_t)median[0]);
        }
        voxel_renderer_set_shape_hit(1);
        qsort(delta, (size_t)reps, sizeof(uint64_t), compare_u64);
        qsort(base, (size_t)reps, sizeof(uint64_t), compare_u64);
        const uint64_t base_med = base[reps / 2];
        const uint64_t delta_med = delta[reps / 2];
        printf("\ncost, interleaved, %d reps x %d frames, res %d:\n", reps, block,
               res);
        printf("  shapes OFF  median %8.3f ms\n", (double)base_med / 1.0e6);
        printf("  delta ON-OFF median %8.3f ms (%+.1f%%)\n",
               (double)delta_med / 1.0e6,
               base_med ? 100.0 * (double)delta_med / (double)base_med : 0.0);
        printf("  HOST numbers only; no RG Nano claim.\n");
        free(base);
        free(delta);
    }

    free(before);
    free(after);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    printf("\nshapes_image_gate: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
