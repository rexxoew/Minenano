/* LOD1 chunk slicing — exact A/B framebuffer gate (§16).
 *
 * Uses one binary and the same seed, final camera, atlas, lighting, render
 * distance and fully settled 7x7 LOD1 cache. A is the monolithic policy
 * (slice_count=1); B is the shipping candidate (LOD1_SLICE_DEFAULT, currently
 * 16). Every pixel is compared byte-for-byte, not visually sampled.
 *
 * Usage: slice_visual.exe <atlas>
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH 240
#define HEIGHT 240
#define SEED 0x51ed2701u

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static uint64_t hash_pixels(const uint32_t *pixels) {
    uint64_t hash = 1469598103934665603ull;
    const unsigned char *bytes = (const unsigned char *)pixels;
    for (size_t i = 0; i < (size_t)WIDTH * HEIGHT * sizeof(*pixels); ++i)
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    return hash;
}

static int render_arm(int slices, uint32_t *pixels) {
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) return 0;
    game.settings.lighting = 1;
    game.settings.render_dist = RENDER_DIST_FAR;
    if (!game_new_world(&game, SEED)) {
        game_free(&game);
        return 0;
    }
    /* Set the mode before the first streaming step; game_init would drain the
       world internally, giving the two arms different partial LOD progress. */
    if (!game.lod || lod_set_slice_count(game.lod, slices) != slices) {
        game_free(&game);
        return 0;
    }

    int world_ready = 0;
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(&game);
        if (result == WORLD_STEP_READY) {
            world_ready = 1;
            break;
        }
        if (result == WORLD_STEP_ERROR) break;
    }
    if (!world_ready) {
        game_free(&game);
        return 0;
    }

    int steps = 0;
    while (lod_pending_chunks(game.lod) > 0 && steps < 200000) {
        if (!lod_stream_step(game.lod)) {
            game_free(&game);
            return 0;
        }
        ++steps;
    }
    if (lod_pending_chunks(game.lod) != 0 ||
        lod_ready_chunks(game.lod) != LOD1_CACHE_CHUNKS ||
        lod_generating_chunks(game.lod) != 0) {
        game_free(&game);
        return 0;
    }

    /* Identical renderer inputs for both arms. */
    game.x = 438.5f;
    game.y = 90.0f + PLAYER_EYE_HEIGHT;
    game.z = 438.5f;
    game.yaw = 0.7f;
    game.pitch = -0.22f;
    game.day_phase = 0.5f;
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_size(WIDTH, HEIGHT);
    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels = pixels;
    voxel_renderer_draw(&fb, &game);
    fb.pixels = NULL;
    game_free(&game);
    return 1;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    CHECK(voxel_renderer_load_atlas(argv[1]));
    uint32_t *a = (uint32_t *)calloc((size_t)WIDTH * HEIGHT, sizeof(*a));
    uint32_t *b = (uint32_t *)calloc((size_t)WIDTH * HEIGHT, sizeof(*b));
    CHECK(a && b);

    /* Interleave the arms in one executable, with a repeat of A around B. */
    CHECK(render_arm(1, a));
    const uint64_t a_hash = hash_pixels(a);
    uint32_t *a_repeat = (uint32_t *)calloc((size_t)WIDTH * HEIGHT,
                                            sizeof(*a_repeat));
    CHECK(a_repeat != NULL);
    CHECK(render_arm(1, a_repeat));
    CHECK(hash_pixels(a_repeat) == a_hash);
    CHECK(render_arm(LOD1_SLICE_DEFAULT, b));
    const uint64_t b_hash = hash_pixels(b);

    int differing_pixels = 0;
    for (size_t i = 0; i < (size_t)WIDTH * HEIGHT; ++i)
        if (a[i] != b[i]) ++differing_pixels;

    (void)printf("A slices=1 hash=%016llx\n", (unsigned long long)a_hash);
    (void)printf("B slices=%d hash=%016llx\n", LOD1_SLICE_DEFAULT,
                 (unsigned long long)b_hash);
    (void)printf("differing pixels: %d / %d\n", differing_pixels,
                 WIDTH * HEIGHT);

    free(a_repeat);
    free(a);
    free(b);
    voxel_renderer_shutdown();
    CHECK(differing_pixels == 0);
    (void)puts("LOD1 slicing framebuffer A/B: 0 divergent pixels");
    return 0;
}
