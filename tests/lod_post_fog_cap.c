/* Identity and win regression for the experimental LOD1 post-fog cap.
 *
 * The cap claims: stop a level or descending ray the moment its distance
 * reaches the point where shade_hit clamps the fog to MAX_FOG, because the
 * pixel the walk would have produced and the pixel the stop produces are the
 * same arithmetic. Two things can break that claim, and both are cheap to
 * catch here:
 *
 *   1. an image change (any differing pixel at all) — the cap then removed
 *      work by removing picture, which the phase's rules reject outright;
 *   2. a cap that never fires, where a 0-pixel difference would prove
 *      nothing. The scenes below are split by expectation for that reason:
 *      the relief-box scenes must have rays stopped and cells removed, and
 *      the climbing-ray scenes must have none stopped and no cell removed
 *      (the rule exempts ry > 0, whose stopped pixel would be sky).
 *
 * Frames come from the shared scenes in tests/preview_scenes.c, so the PNG
 * captures in build/postfog and this test describe the same poses. */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u

typedef struct {
    const char *name;
    int expect_stops; /* 1: the cap must engage; 0: it must not */
} SceneCase;

/* Same recentring tests/lod_benchmark.c does: a camera moved without its
   caches would compare a warm frame against a cold one, and the scenes that
   stand far from the spawn window would report no distant cells at all. */
static void recenter_caches(Game *game) {
    world_request_window(game->world, ((int)game->x) >> 4,
                         ((int)game->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod) {
        lod_request_window(game->lod, (int)game->x, (int)game->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
    }
}

static int run_case(Game *game, Fbdev *fb, const SceneCase *c,
                    uint32_t *frame_off, uint32_t *frame_on) {
    const size_t count = (size_t)fb->width * (size_t)fb->height;
    if (!preview_setup_scene(game, c->name)) {
        fprintf(stderr, "scene '%s' does not exist\n", c->name);
        return 1;
    }
    recenter_caches(game);

    /* Shipping configuration, so the frames under test are the real ones. */
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);

    LodStats off, on;
    voxel_renderer_set_lod1_post_fog_cap(0);
    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_lod_stats(1);
    voxel_renderer_draw(fb, game);
    voxel_renderer_set_lod_stats(0);
    voxel_renderer_get_lod_stats(&off);
    memcpy(frame_off, fb->pixels, count * sizeof(uint32_t));

    voxel_renderer_set_lod1_post_fog_cap(1);
    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_lod_stats(1);
    voxel_renderer_draw(fb, game);
    voxel_renderer_set_lod_stats(0);
    voxel_renderer_get_lod_stats(&on);
    memcpy(frame_on, fb->pixels, count * sizeof(uint32_t));

    size_t differ = 0;
    size_t first = (size_t)-1;
    for (size_t i = 0; i < count; ++i) {
        if (frame_off[i] == frame_on[i]) continue;
        if (first == (size_t)-1) first = i;
        ++differ;
    }

    int failed = 0;
    if (differ != 0) {
        fprintf(stderr,
                "FAIL %s: %zu/%zu pixels changed by the cap (first at x=%zu "
                "y=%zu, cap off #%06x, cap on #%06x)\n",
                c->name, differ, count, first % (size_t)fb->width,
                first / (size_t)fb->width,
                (unsigned)(frame_off[first] & 0xffffffu),
                (unsigned)(frame_on[first] & 0xffffffu));
        failed = 1;
    }
    if (c->expect_stops) {
        if (on.lod1_cap_stops == 0) {
            fprintf(stderr, "FAIL %s: cap never fired (vacuous identity)\n",
                    c->name);
            failed = 1;
        }
        if (on.cells[1] >= off.cells[1]) {
            fprintf(stderr,
                    "FAIL %s: no work removed (LOD1 cells %llu -> %llu)\n",
                    c->name, (unsigned long long)off.cells[1],
                    (unsigned long long)on.cells[1]);
            failed = 1;
        }
        /* Every level/descending step past the fog must have been stopped,
           which is what makes the removed cells the whole post-fog pool. */
        if (on.lod1_fog_steps_down != 0) {
            fprintf(stderr,
                    "FAIL %s: %llu post-fog level/descending steps survived "
                    "the cap\n",
                    c->name,
                    (unsigned long long)on.lod1_fog_steps_down);
            failed = 1;
        }
    } else {
        if (on.lod1_cap_stops != 0) {
            fprintf(stderr, "FAIL %s: cap stopped %llu climbing rays\n",
                    c->name, (unsigned long long)on.lod1_cap_stops);
            failed = 1;
        }
        if (on.cells[1] != off.cells[1]) {
            fprintf(stderr,
                    "FAIL %s: cells moved with the cap exempt (%llu -> %llu)\n",
                    c->name, (unsigned long long)off.cells[1],
                    (unsigned long long)on.cells[1]);
            failed = 1;
        }
        /* A scene that proves the exemption must actually reach the fog with
           climbing rays; a frame with no exempt ray at all would pass both
           checks above while proving nothing. */
        if (on.lod1_fog_steps_up == 0) {
            fprintf(stderr,
                    "FAIL %s: no climbing ray reached the fog (vacuous "
                    "exemption)\n",
                    c->name);
            failed = 1;
        }
    }
    printf("%-11s cells %7llu -> %7llu (%+lld) | cap stops %5llu | "
           "climbing survivors %llu | detail cells %llu | lod rays %llu | "
           "lod chunks %d | world cols %d | %s\n",
           c->name, (unsigned long long)off.cells[1],
           (unsigned long long)on.cells[1],
           (long long)on.cells[1] - (long long)off.cells[1],
           (unsigned long long)on.lod1_cap_stops,
           (unsigned long long)on.lod1_fog_steps_up,
           (unsigned long long)on.cells[0],
           (unsigned long long)on.lod1_rays,
           lod_ready_chunks(game->lod), world_ready_count(game->world),
           differ == 0 ? "identical" : "DIFFERS");
    printf("           rays off=%llu on=%llu | cast off=%.3f ms | "
           "px[0] off #%06x on #%06x\n",
           (unsigned long long)off.rays, (unsigned long long)on.rays,
           (double)off.ns_cast / 1e6,
           (unsigned)(frame_off[0] & 0xffffffu),
           (unsigned)(frame_on[0] & 0xffffffu));
    {
        WorldColumnView view;
        const int resident =
            world_resolve_column(game->world, ((int)game->x) >> 4,
                                 ((int)game->z) >> 4, &view) == WORLD_ACCESS_OK;
        printf("           camera (%.1f, %.1f, %.1f) yaw %.2f pitch %.2f | "
               "cam column %s | lod %s | miss: init %llu world %llu budget %llu "
               "lod1 %llu\n",
               (double)game->x, (double)game->y, (double)game->z,
               (double)game->yaw, (double)game->pitch,
               resident ? "resident" : "NOT resident",
               game->lod ? "present" : "ABSENT",
               (unsigned long long)on.miss_init,
               (unsigned long long)on.miss_world,
               (unsigned long long)on.miss_budget,
               (unsigned long long)on.miss_lod1);
    }
    return failed;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    static const SceneCase cases[] = {
        {"low", 1},       {"seam", 1},       {"sky", 0},
        {"flat", 1},      {"high", 1},       {"far", 1},
        {"worldgen", 1},  {"border", 1},     {"water", 1},
        {"descending", 1},{"climbing", 0},   {"region", 1}
    };
    const int total = (int)(sizeof(cases) / sizeof(cases[0]));

    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) { free(fb.pixels); return 7; }
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game.lod)) break;

    const size_t count = (size_t)fb.width * fb.height;
    uint32_t *frame_off = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *frame_on = (uint32_t *)malloc(count * sizeof(uint32_t));
    if (!frame_off || !frame_on) {
        free(frame_off); free(frame_on); free(fb.pixels);
        return 5;
    }

    int failed = 0;
    for (int i = 0; i < total; ++i)
        failed |= run_case(&game, &fb, &cases[i], frame_off, frame_on);

    voxel_renderer_set_lod1_post_fog_cap(0);
    free(frame_off);
    free(frame_on);
    free(fb.pixels);
    game_free(&game);
    if (failed) {
        fputs("LOD1 post-fog cap checks FAILED\n", stderr);
        return 1;
    }
    puts("all LOD1 post-fog cap checks passed");
    return 0;
}
