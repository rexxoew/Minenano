/* Shipping frame benchmark (FASE cast-overhead audit, measurement only).
 * Compiles WITHOUT -DMINENANO_TESTING: pure shipping path (counters,
 * testing branches and flag variables folded away). Times N frames/scene;
 * prints median/mean/p95/min/max/stdev. No image output, no gates.
 * Usage: ship_frame_bench atlas [res] [scene] [frames] */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static unsigned long long now_ns(void) {
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if (!f.QuadPart && !QueryPerformanceFrequency(&f)) return 0;
    if (!QueryPerformanceCounter(&c)) return 0;
    return (unsigned long long)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
}
#else
#include <time.h>
static unsigned long long now_ns(void) {
    struct timespec v;
    if (clock_gettime(CLOCK_MONOTONIC, &v)) return 0;
    return (unsigned long long)v.tv_sec * 1000000000ull + (unsigned long long)v.tv_nsec;
}
#endif
static int cmpu64(const void *a, const void *b) {
    unsigned long long l = *(const unsigned long long *)a;
    unsigned long long r = *(const unsigned long long *)b;
    return l < r ? -1 : l > r ? 1 : 0;
}
static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_world_stream_step(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (g->lod) {
        lod_request_window(g->lod, (int)g->x, (int)g->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(g->lod)) break;
    }
}
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const int res = argc > 2 ? atoi(argv[2]) : 240;
    const char *only = argc > 3 ? argv[3] : "all";
    const int frames = argc > 4 ? atoi(argv[4]) : 60;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    static const char *scenes[] = {"down", "sky", "flat", "low", "far",
        "high", "water", "seam", "region", "worldgen", "border", "descending"};
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) return 7;
    game.day_phase = 0.35f;
    game.settings.render_dist = 2;
    voxel_renderer_set_size(res, res);
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    unsigned long long *s = malloc((size_t)frames * sizeof(*s));
    if (!s) return 4;
    for (int si = 0; si < 12; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only, "all") != 0 && strcmp(only, sc) != 0) continue;
        if (!preview_setup_scene(&game, sc)) return 8;
        recenter(&game);
        for (int i = 0; i < 10; ++i) voxel_renderer_draw(&fb, &game);
        for (int i = 0; i < frames; ++i) {
            unsigned long long t0 = now_ns();
            voxel_renderer_draw(&fb, &game);
            unsigned long long t1 = now_ns();
            s[i] = t1 > t0 ? t1 - t0 : 1;
        }
        qsort(s, (size_t)frames, sizeof(*s), cmpu64);
        double tot = 0;
        for (int i = 0; i < frames; ++i) tot += (double)s[i];
        double mean = tot / (double)frames / 1e6;
        double med = frames % 2 ? (double)s[frames / 2] / 1e6
                                : ((double)s[frames / 2 - 1] +
                                   (double)s[frames / 2]) / 2e6;
        int p95i = (int)((double)(frames - 1) * 0.95 + 0.5);
        double p95 = (double)s[p95i] / 1e6, mn = (double)s[0] / 1e6,
               mx = (double)s[frames - 1] / 1e6, va = 0;
        for (int i = 0; i < frames; ++i) {
            double dd = (double)s[i] / 1e6 - mean;
            va += dd * dd;
        }
        va = sqrt(va / (double)frames);
        printf("%-11s med %7.3f mean %7.3f p95 %7.3f min %7.3f max %7.3f sd %.3f (%d frames)\n",
               sc, med, mean, p95, mn, mx, va, frames);
    }
    free(s);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    return 0;
}
