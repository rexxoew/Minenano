/* LOD2 benchmark + census (Fase 12-16).
 *
 * Interleaved OFF/ON (A B A B...) in one binary so machine drift cancels:
 * per scene, per pair, one OFF draw and one ON draw back to back. Reports
 * medians of wall frame time, LOD0/LOD1 cells and LOD2 cells/hits, then a
 * resolution ladder (240/176/160) and a preset sweep (SHORT/NORMAL/FAR).
 *
 * The question is Fase 15's: work removed vs work added. The prototype uses
 * gap-fallback chaining, so removed LOD1 work is expected to be ~0 by
 * design; the census reports it measured (not assumed) alongside the added
 * LOD2 work and the per-ray coarseness leverage for a future early
 * handoff. No ARM claim: host regression numbers only. */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "lod2.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SEED 0x51ed2701u
#define PAIRS 64
#define PAIRS_SMALL 16

typedef struct {
    double wall_ms;
    unsigned long long cells0;
    unsigned long long cells1;
    unsigned long long lod1_rays;
    unsigned long long l2_cells;
    unsigned long long l2_hits;
    unsigned long long l2_rays;
    long hitmax;
} Sample;

static int cmp_double(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double median_of(double *values, int n) {
    qsort(values, (size_t)n, sizeof(double), cmp_double);
    if (n % 2) return values[n / 2];
    return 0.5 * (values[n / 2 - 1] + values[n / 2]);
}

static void recenter_full(Game *game) {
    world_request_window(game->world, ((int)game->x) >> 4,
                         ((int)game->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod) {
        lod_request_window(game->lod, (int)game->x, (int)game->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
    }
    if (game->lod2) {
        lod2_request_window(game->lod2, (int)game->x, (int)game->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod2_stream_step(game->lod2)) break;
    }
}

static void shipping_far(void) {
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
}

/* mode: 0 = OFF (A), 1 = fallback early (B), 2 = replacement (C) at the
   currently configured start distance. */
static Sample draw_sample(Fbdev *fb, Game *game, int mode) {
    Sample s;
    memset(&s, 0, sizeof(s));
    voxel_renderer_set_lod2_enabled(mode != 0);
    voxel_renderer_set_lod2_early_handoff(1);
    voxel_renderer_set_lod2_replacement(mode == 2);
    voxel_renderer_reset_lod_stats();
    voxel_renderer_reset_lod2_stats();
    voxel_renderer_set_lod_stats(1);
    const clock_t t0 = clock();
    voxel_renderer_draw(fb, game);
    const clock_t t1 = clock();
    voxel_renderer_set_lod_stats(0);
    LodStats st;
    Lod2Stats l2;
    voxel_renderer_get_lod_stats(&st);
    voxel_renderer_get_lod2_stats(&l2);
    s.wall_ms = 1000.0 * (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    s.cells0 = st.cells[0];
    s.cells1 = st.cells[1];
    s.lod1_rays = st.lod1_rays;
    s.l2_cells = l2.cells;
    s.l2_hits = l2.hits;
    s.l2_rays = l2.rays;
    s.hitmax = st.lod1_hit_max_blocks;
    return s;
}

static void bench_scene(Fbdev *fb, Game *game, const char *scene, int pairs,
                        float R) {
    if (!preview_setup_scene(game, scene)) {
        fprintf(stderr, "scene '%s' does not exist\n", scene);
        return;
    }
    recenter_full(game);
    shipping_far();
    voxel_renderer_set_lod2_replacement_start(R);
    static double c_ms[PAIRS], a_ms[PAIRS], b_ms[PAIRS];
    static double c_c0[PAIRS], a_c0[PAIRS], b_c0[PAIRS];
    static double c_c1[PAIRS], a_c1[PAIRS], b_c1[PAIRS];
    static double a_l2[PAIRS], b_l2[PAIRS];
    unsigned long long a_hits = 0, b_hits = 0;
    unsigned long long a_rays = 0, b_rays = 0;
    long hitmax_c = 0, hitmax_a = 0, hitmax_b = 0;
    for (int p = 0; p < pairs; ++p) {
        /* Round-robin OFF/fallback/replacement: drift cancels across all. */
        const Sample c = draw_sample(fb, game, 0);
        const Sample a = draw_sample(fb, game, 1);
        const Sample b = draw_sample(fb, game, 2);
        c_ms[p] = c.wall_ms;
        a_ms[p] = a.wall_ms;
        b_ms[p] = b.wall_ms;
        c_c0[p] = (double)c.cells0;
        a_c0[p] = (double)a.cells0;
        b_c0[p] = (double)b.cells0;
        c_c1[p] = (double)c.cells1;
        a_c1[p] = (double)a.cells1;
        b_c1[p] = (double)b.cells1;
        a_l2[p] = (double)a.l2_cells;
        b_l2[p] = (double)b.l2_cells;
        a_hits += a.l2_hits;
        b_hits += b.l2_hits;
        a_rays += a.l2_rays;
        b_rays += b.l2_rays;
        if (c.hitmax > hitmax_c) hitmax_c = c.hitmax;
        if (a.hitmax > hitmax_a) hitmax_a = a.hitmax;
        if (b.hitmax > hitmax_b) hitmax_b = b.hitmax;
    }
    const double m_c = median_of(c_ms, pairs);
    const double m_a = median_of(a_ms, pairs);
    const double m_b = median_of(b_ms, pairs);
    const double m_c_c0 = median_of(c_c0, pairs);
    const double m_a_c0 = median_of(a_c0, pairs);
    const double m_b_c0 = median_of(b_c0, pairs);
    const double m_c_c1 = median_of(c_c1, pairs);
    const double m_a_c1 = median_of(a_c1, pairs);
    const double m_b_c1 = median_of(b_c1, pairs);
    const double m_a_l2 = median_of(a_l2, pairs);
    const double m_b_l2 = median_of(b_l2, pairs);
    printf("R=%2.0f %-9s frame OFF=%7.3f FB=%7.3f RP=%7.3f (RP-FB=%+.3f "
           "RP-OFF=%+.3f) | LOD0 %9.0f/%9.0f/%9.0f | LOD1 %9.0f/%9.0f/%9.0f | "
           "LOD2 cells FB=%9.0f RP=%9.0f hits %5llu/%5llu rays %5llu/%5llu | "
           "hitmax %ld/%ld/%ld\n",
           (double)R, scene, m_c, m_a, m_b, m_b - m_a, m_b - m_c, m_c_c0,
           m_a_c0, m_b_c0, m_c_c1, m_a_c1, m_b_c1, m_a_l2, m_b_l2,
           a_hits / (unsigned long long)pairs,
           b_hits / (unsigned long long)pairs,
           a_rays / (unsigned long long)pairs,
           b_rays / (unsigned long long)pairs, hitmax_c, hitmax_a,
           hitmax_b);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc((size_t)240 * 240, sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        free(fb.pixels);
        return 7;
    }
    /* LOD2 is lazy since the prototype gate: enable it the way main.c does
       instead of expecting game_init to carry one. */
    if (!game_set_lod2_enabled(&game, 1) || !game.lod2) {
        fputs("LOD2 cache could not be enabled\n", stderr);
        free(fb.pixels);
        return 7;
    }
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (!game.lod || !game.lod2) {
        fputs("LOD1/LOD2 cache missing\n", stderr);
        free(fb.pixels);
        return 7;
    }

    printf("== LOD2 replacement R-sweep, OFF/FB/RP triples, 240x240 ==\n");
    {
        static const char *scenes[] = {"far",   "high", "sky",  "water",
                                       "region", "border", "descending"};
        static const float starts[] = {32.0f, 48.0f, 64.0f};
        for (int r = 0; r < 3; ++r)
            for (int s = 0; s < 7; ++s)
                bench_scene(&fb, &game, scenes[s], PAIRS_SMALL, starts[r]);
    }

    printf("== full 64-triple at each R, 240x240 ==\n");
    for (int r = 0; r < 3; ++r) {
        const float R = r == 0 ? 32.0f : (r == 1 ? 48.0f : 64.0f);
        bench_scene(&fb, &game, "far", PAIRS, R);
        bench_scene(&fb, &game, "high", PAIRS, R);
        bench_scene(&fb, &game, "water", PAIRS, R);
        bench_scene(&fb, &game, "region", PAIRS, R);
    }

    printf("== resolution ladder, scene far, R=48, %d triples ==\n",
           PAIRS_SMALL);
    for (int pass = 0; pass < 3; ++pass) {
        const int size = pass == 0 ? 240 : (pass == 1 ? 176 : 160);
        voxel_renderer_set_size(size, size);
        fb.width = size;
        fb.height = size;
        bench_scene(&fb, &game, "far", PAIRS_SMALL, 48.0f);
    }
    voxel_renderer_set_size(240, 240);
    fb.width = 240;
    fb.height = 240;

    printf("== preset sweep, scene far, R=48, %d triples ==\n",
           PAIRS_SMALL);
    {
        static const char *names[] = {"SHORT", "NORMAL", "FAR"};
        for (int m = 0; m < 3; ++m) {
            if (!preview_setup_scene(&game, "far")) break;
            recenter_full(&game);
            voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
            game.settings.render_dist =
                (uint8_t)(m == 0 ? RENDER_DIST_SHORT
                                 : (m == 1 ? RENDER_DIST_NORMAL
                                           : RENDER_DIST_FAR));
            voxel_renderer_set_lod2_replacement_start(48.0f);
            unsigned long long h0 = 0, h1 = 0, h2 = 0;
            unsigned long long r1 = 0, r2 = 0;
            for (int p = 0; p < PAIRS_SMALL; ++p) {
                const Sample a = draw_sample(&fb, &game, 1);
                const Sample b = draw_sample(&fb, &game, 2);
                h1 += a.l2_hits;
                h2 += b.l2_hits;
                r1 += a.l2_rays;
                r2 += b.l2_rays;
            }
            (void)h0;
            printf("%-7s fallback hits/pair %5llu rays %5llu | replacement "
                   "hits/pair %5llu rays %5llu\n",
                   names[m], h1 / PAIRS_SMALL, r1 / PAIRS_SMALL,
                   h2 / PAIRS_SMALL, r2 / PAIRS_SMALL);
        }
    }

    printf("== census: coarseness leverage (starved LOD1, scene far) ==\n");
    {
        /* Starve LOD1 so every distant ray pays the full walk on one level
           or the other: compares steps-per-ray at 2-block vs 4-block cells
           on the same pose. Upper bound for what an early handoff could
           remove per ray passed over. */
        if (preview_setup_scene(&game, "far")) {
            recenter_full(&game);
            shipping_far();
            voxel_renderer_set_lod2_enabled(0);
            voxel_renderer_reset_lod_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            LodStats st;
            voxel_renderer_get_lod_stats(&st);
            const double lod1_per_ray =
                st.lod1_rays ? (double)st.cells[1] / (double)st.lod1_rays
                             : 0.0;
            printf("LOD1: %llu cells over %llu rays = %.1f cells/ray "
                   "(2-block)\n",
                   (unsigned long long)st.cells[1],
                   (unsigned long long)st.lod1_rays, lod1_per_ray);
        }
    }

    printf("== memory ==\n");
    printf("lod_bytes %zu lod2_bytes %zu total distant %zu\n",
           lod_bytes(game.lod), lod2_bytes(game.lod2),
           lod_bytes(game.lod) + lod2_bytes(game.lod2));

    voxel_renderer_set_lod2_enabled(0);
    voxel_renderer_set_lod2_early_handoff(1);
    voxel_renderer_set_lod2_replacement(0);
    voxel_renderer_set_lod_stats(0);
    voxel_renderer_set_size(240, 240);
    free(fb.pixels);
    game_free(&game);
    puts("lod2 benchmark done");
    return 0;
}
