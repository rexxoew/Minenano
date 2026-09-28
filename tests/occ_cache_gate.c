/* Conditional occupancy cache (FASE conditional occupancy): occcachegate.
 *
 * A = cache OFF. The detailed walk reads `view.section_empty[y >> 4]` on every
 *     iteration. That expression is copied verbatim from the pre-change
 *     renderer, so the A arm *is* the old renderer and this A/B is a
 *     byte-identity test rather than an approximation of one.
 * B = cache ON (ADOPTED, default). The flag is kept in a register and
 *     refreshed only where the cell's section can change: the loop entry, a Y
 *     step crossing a 16-block boundary, a column re-resolve, and the two live
 *     jumps (section skip, section-entry simulation). The rejected per-voxel
 *     vertical skip also refreshes on both of its adoption sites.
 *
 * Three gates, in order of what they can catch:
 *
 *   1. synthetic rays (`voxel_renderer_debug_cast`, A vs B) over eight scenes.
 *      Catches a wrong hit, face, distance or landing cell on the rays that
 *      exercise section transitions directly.
 *   2. the twelve preview scenes, whole frames: 0 differing pixels AND
 *      identical `cells[0]` and `section_skips`. The counter comparison matters
 *      on its own — a stale flag could remove a skip without changing the
 *      frame on one pose and change it on the next, and equal counters say the
 *      mechanism, not just the picture, is unchanged.
 *   3. the invariant. With `voxel_renderer_set_occ_check(1)` the walk
 *      re-derives the flag from the section table every iteration and counts a
 *      disagreement in `LodStats.occ_stale`. A stale 1 is a hole in the image
 *      (the ray passes through solid blocks), so zero over a yaw/pitch sweep is
 *      the real correctness argument for the refresh sites; gates 1 and 2 only
 *      sample poses where the staleness happens not to show.
 *
 * Usage: occ_cache_gate atlas [scene] [res] [sweep]
 *        sweep = 0 disables the pose sweep (fast), 1 is the default.
 */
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

#define SEED 0x51ed2701u
#define DAY_PHASE 0.35f

static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_load_progress(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (g->lod) {
        lod_request_window(g->lod, (int)g->x, (int)g->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(g->lod)) break;
    }
}

/* Rays chosen to sit on the transitions the cache is keyed on: crossing a
   section boundary in Y, walking the length of a section, grazing a face, and
   the near-vertical cases where y>>4 changes on almost every step. */
typedef struct { const char *n; float rx, ry, rz; } SR;
static const SR rays[] = {
    {"above-desc", 0.5f, -0.25f, 0.7f}, {"above-asc", 0.4f, 0.3f, 0.6f},
    {"below-asc", -0.5f, 0.28f, 0.6f},  {"below-desc", 0.3f, -0.35f, -0.6f},
    {"level", 1.0f, 0.0f, 0.15f},       {"tang-max", 1.0f, -0.001f, 0.0f},
    {"tang-min", 1.0f, 0.001f, 0.0f},   {"near-vert-dn", 0.03f, -1.0f, 0.02f},
    {"near-vert-up", -0.02f, 1.0f, 0.03f}, {"vert-dn", 0.0f, -1.0f, 0.0f},
    {"vert-up", 0.0f, 1.0f, 0.0f},      {"diag-neg", -0.6f, -0.4f, -0.5f},
    {"graze-x", 1.0f, 0.002f, 0.003f},  {"graze-z", 0.002f, -0.002f, 1.0f},
    {"sec-face-x", 1.0f, 0.0f, 0.0f},   {"sec-face-z", 0.0f, 0.0f, 1.0f},
    {"y-cross-up", 0.35f, 0.5f, 0.35f}, {"y-cross-dn", 0.35f, -0.5f, 0.35f},
};

static int synthetic(Game *g, const char *const *scenes, int nsc) {
    int fail = 0, tot = 0;
    for (int si = 0; si < nsc; ++si) {
        if (!preview_setup_scene(g, scenes[si])) continue;
        recenter(g);
        for (size_t ri = 0; ri < sizeof(rays) / sizeof(rays[0]); ++ri) {
            uint8_t b0 = 0, b1 = 0;
            int a0 = 0, a1 = 0, s0 = 0, s1 = 0;
            float d0 = 0, d1 = 0;
            int x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
            voxel_renderer_set_occ_cache(0);
            const int r0 = voxel_renderer_debug_cast(
                g, rays[ri].rx, rays[ri].ry, rays[ri].rz, 0, &b0, &a0, &s0, &d0,
                &x0, &y0, &z0);
            voxel_renderer_set_occ_cache(1);
            const int r1 = voxel_renderer_debug_cast(
                g, rays[ri].rx, rays[ri].ry, rays[ri].rz, 0, &b1, &a1, &s1, &d1,
                &x1, &y1, &z1);
            ++tot;
            if (r0 != r1 || b0 != b1 || a0 != a1 || s0 != s1 || x0 != x1 ||
                y0 != y1 || z0 != z1 || (r0 && fabsf(d0 - d1) > 1e-3f)) {
                fprintf(stderr,
                        "FAIL synthetic %s/%s off(%d %u %d %d %.4f %d,%d,%d) "
                        "on(%d %u %d %d %.4f %d,%d,%d)\n",
                        scenes[si], rays[ri].n, r0, b0, a0, s0, d0, x0, y0, z0,
                        r1, b1, a1, s1, d1, x1, y1, z1);
                ++fail;
            }
        }
    }
    printf("synthetic: %d rays, %d failures\n", tot, fail);
    return fail;
}

static void dump_ppm(const char *path, const uint32_t *px, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (size_t i = 0; i < (size_t)w * (size_t)h; ++i) {
        fputc((int)((px[i] >> 16) & 255u), f);
        fputc((int)((px[i] >> 8) & 255u), f);
        fputc((int)(px[i] & 255u), f);
    }
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *only = argc > 2 ? argv[2] : "all";
    const int res = argc > 3 ? atoi(argv[3]) : 240;
    const int sweep = argc > 4 ? atoi(argv[4]) : 1;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    static const char *scenes[] = {"down",  "sky",   "flat", "low",
                                   "far",   "high",  "water", "seam",
                                   "region", "worldgen", "border", "descending"};
    const int nsc = (int)(sizeof(scenes) / sizeof(scenes[0]));

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = DAY_PHASE;
    game.settings.render_dist = 2;
    voxel_renderer_set_size(res, res);
    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    const size_t count = (size_t)fb.width * (size_t)fb.height;
    fb.pixels = calloc(count, sizeof(uint32_t));
    uint32_t *fa = malloc(count * sizeof(uint32_t));
    uint32_t *fbb = malloc(count * sizeof(uint32_t));
    if (!fb.pixels || !fa || !fbb) return 4;

    /* The shipping configuration, so the gate exercises the same path the
       device runs. */
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);
    voxel_renderer_set_occ_cache(1);

    if (synthetic(&game, scenes, nsc)) return 1;

    int failed = 0;
    unsigned long long stale_total = 0;
    unsigned long long draws = 0;

    for (int si = 0; si < nsc; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only, "all") && strcmp(only, sc)) continue;
        if (!preview_setup_scene(&game, sc)) return 8;
        recenter(&game);
        LodStats sa, sb;
        voxel_renderer_set_occ_cache(0);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&sa);
        memcpy(fa, fb.pixels, count * sizeof(uint32_t));

        voxel_renderer_set_occ_cache(1);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_occ_check(1);
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&sb);
        voxel_renderer_set_occ_check(0);
        memcpy(fbb, fb.pixels, count * sizeof(uint32_t));
        stale_total += sb.occ_stale;
        ++draws;

        size_t diff = 0;
        for (size_t i = 0; i < count; ++i)
            if (fa[i] != fbb[i]) ++diff;
        const long long dc = (long long)sb.cells[0] - (long long)sa.cells[0];
        const long long ds =
            (long long)sb.section_skips - (long long)sa.section_skips;
        printf("%-11s px %5llu | cells %8llu (cache off) -> %8llu (on) %+8lld "
               "| skips %8llu -> %8llu %+8lld | stale %llu | %s\n",
               sc, (unsigned long long)diff, (unsigned long long)sa.cells[0],
               (unsigned long long)sb.cells[0], dc,
               (unsigned long long)sa.section_skips,
               (unsigned long long)sb.section_skips, ds,
               (unsigned long long)sb.occ_stale, diff == 0 ? "identical" : "DIFFERS");
        if (diff) {
            char pa[256], pb[256];
            snprintf(pa, sizeof(pa), "build/occcache-%s-%d-off.ppm", sc, res);
            snprintf(pb, sizeof(pb), "build/occcache-%s-%d-on.ppm", sc, res);
            dump_ppm(pa, fa, fb.width, fb.height);
            dump_ppm(pb, fbb, fb.width, fb.height);
            failed = 1;
        }
        /* A removed or added skip is a mechanism change even when the picture
           happens to agree on this pose. */
        if (dc != 0 || ds != 0) {
            fprintf(stderr,
                    "FAIL %s: cache changed the mechanism (cells %+lld, "
                    "section_skips %+lld)\n",
                    sc, dc, ds);
            failed = 1;
        }
    }

    /* The invariant sweep. The twelve scenes above are twelve poses; the cache
       is keyed on section transitions, and a pose that crosses one in a way the
       scenes do not exercise is exactly where a missing refresh would hide.
       Yaw/pitch are swept with the scene's camera position untouched. */
    if (sweep) {
        static const float yaws[] = {0.0f, 0.79f, 1.57f, 2.36f, 3.14f, 3.93f,
                                     4.71f, 5.50f};
        static const float pitches[] = {-0.90f, -0.30f, 0.0f, 0.30f, 0.90f};
        unsigned long long sweep_draws = 0, sweep_stale = 0;
        for (int si = 0; si < nsc; ++si) {
            const char *sc = scenes[si];
            if (strcmp(only, "all") && strcmp(only, sc)) continue;
            if (!preview_setup_scene(&game, sc)) return 8;
            recenter(&game);
            for (size_t yi = 0; yi < sizeof(yaws) / sizeof(yaws[0]); ++yi) {
                for (size_t pi = 0; pi < sizeof(pitches) / sizeof(pitches[0]);
                     ++pi) {
                    game.yaw = yaws[yi];
                    game.pitch = pitches[pi];
                    voxel_renderer_reset_lod_stats();
                    voxel_renderer_set_occ_check(1);
                    voxel_renderer_set_lod_stats(1);
                    voxel_renderer_draw(&fb, &game);
                    voxel_renderer_set_lod_stats(0);
                    LodStats s;
                    voxel_renderer_get_lod_stats(&s);
                    voxel_renderer_set_occ_check(0);
                    sweep_stale += s.occ_stale;
                    ++sweep_draws;
                }
            }
        }
        printf("sweep: %llu draws, %llu stale\n", sweep_draws, sweep_stale);
        stale_total += sweep_stale;
        draws += sweep_draws;
    }

    free(fa);
    free(fbb);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    if (stale_total != 0) {
        fprintf(stderr,
                "FAIL: %llu stale occupancy flags over %llu draws — an "
                "OCC_REFRESH() site is missing\n",
                stale_total, draws);
        failed = 1;
    }
    if (failed) {
        fputs("occcachegate FAILED\n", stderr);
        return 1;
    }
    printf("occcachegate passed (%llu draws, 0 stale)\n", draws);
    return 0;
}
