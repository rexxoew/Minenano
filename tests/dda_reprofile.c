/* DDA POST-COLUMN-RANGE reprofile (MEASUREMENT ONLY).
 *
 * Re-baselines the renderer on the current shipping code (occupancy ON,
 * column-range ON) and attributes the remaining walk by class, scene and
 * direction. No optimisation is implemented here.
 *
 * Measured per draw (existing timers): draw wall, ns_cast, ns_cast_lod1,
 * ns_shade, ns_sky, ns_water_recast. Derived (documented formulas):
 *   walk_lod0 = ns_cast - ns_cast_lod1 (primary detailed walk)
 *   shade_rest = ns_shade - ns_sky - ns_water_recast (hit shading+texture)
 *   walk time per class ~= class_cells * walk_lod0 / cells[0] (first-order;
 *     classes with extra work — water recast, sky, shade — are timed, not
 *     inferred).
 * New test-only counters (no behaviour change): lod0_cells_near/far
 * (travelled <= 24 blocks or beyond), lod0_air_inband/outband/edge,
 * colrange_singles.
 *
 * Usage: dda_reprofile atlas [scene] [res]
 * Artifacts (CWD): build/dda_repro_raw.csv, build/dda_repro_agg.csv,
 *                  build/dda_repro_class.csv
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "sky.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart && !QueryPerformanceFrequency(&f)) return 0;
    if (!QueryPerformanceCounter(&c)) return 0;
    uint64_t s = (uint64_t)(c.QuadPart / f.QuadPart);
    uint64_t r = (uint64_t)(c.QuadPart % f.QuadPart);
    return s * 1000000000u + r * 1000000000u / (uint64_t)f.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec v;
    if (clock_gettime(CLOCK_MONOTONIC, &v) != 0) return 0;
    return (uint64_t)v.tv_sec * 1000000000u + (uint64_t)v.tv_nsec;
}
#endif

#define SEED 0x51ed2701u
#define REPS 9
#define WARMUP 2

static const char *scenes[] = {"down",  "sky",   "flat", "low",
                               "far",   "high",  "water", "seam",
                               "region", "worldgen", "border", "descending",
                               "forest"};
static const float phases[] = {0.00f, 0.25f, 0.50f, 0.75f};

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

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static uint64_t pick_pct(uint64_t *v, int n, int pct) {
    qsort(v, (size_t)n, sizeof(uint64_t), cmp_u64);
    int idx = (pct * n + 99) / 100 - 1;
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    return v[idx];
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: dda_reprofile atlas [scene] [res]\n");
        return 2;
    }
    const char *only = argc > 2 ? argv[2] : "all";
    const int res = argc > 3 ? atoi(argv[3]) : 240;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.settings.render_dist = 2;
    voxel_renderer_set_size(res, res);
    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    const size_t count = (size_t)fb.width * (size_t)fb.height;
    fb.pixels = calloc(count, sizeof(uint32_t));
    uint8_t *srcmap = malloc(count);
    if (!fb.pixels || !srcmap) return 4;

    /* Current shipping configuration. */
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);
    voxel_renderer_set_source_map(1);

    FILE *raw = fopen("build/dda_repro_raw.csv", "w");
    FILE *agg = fopen("build/dda_repro_agg.csv", "w");
    FILE *cls = fopen("build/dda_repro_class.csv", "w");
    if (!raw || !agg || !cls) return 5;
    fprintf(raw, "scene,phase,rep,draw_ms,ns_cast,ns_cast_lod1,ns_shade,"
                 "ns_sky,ns_water_recast,cells0,cells1\n");
    fprintf(agg, "scene,phase,yaw,pitch,draw_med,draw_p95,draw_p99,draw_max,"
                 "cast_med,lod1walk_med,walk0_med,shade_med,sky_med,"
                 "recast_med,shade_rest_med,walk0_pct_med,shade_pct_med,"
                 "sky_pct_med,recast_pct_med\n");
    fprintf(cls, "scene,phase,solid,water,air_inband,air_outband,air_edge,"
                 "near,far,singles,colrange_skips,colrange_saved,"
                 "section_skips,lod1_cells,lod1_fog,lod0_hits,lod1_hits,"
                 "miss_budget,recast_cells,src_miss,src_lod0,src_lod1,"
                 "src_haze,src_water\n");

    const int nsc = (int)(sizeof(scenes) / sizeof(scenes[0]));
    const int nph = (int)(sizeof(phases) / sizeof(phases[0]));
    int failed = 0;

    for (int si = 0; si < nsc; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only, "all") && strcmp(only, sc)) continue;
        if (!preview_setup_scene(&game, sc)) {
            fprintf(stderr, "unknown scene %s\n", sc);
            failed = 1;
            continue;
        }
        recenter(&game);
        float yaw = game.yaw, pitch = game.pitch;
        for (int pi = 0; pi < nph; ++pi) {
            game.day_phase = phases[pi];
            for (int w = 0; w < WARMUP; ++w) {
                voxel_renderer_set_lod_stats(0);
                voxel_renderer_draw(&fb, &game);
            }
            uint64_t draw_ns[REPS], cast_ns[REPS], l1_ns[REPS], sh_ns[REPS],
                sky_ns[REPS], rc_ns[REPS];
            uint64_t w0_pct[REPS], sh_pct[REPS];
            LodStats last;
            memset(&last, 0, sizeof(last));
            for (int r = 0; r < REPS; ++r) {
                voxel_renderer_reset_lod_stats();
                voxel_sky_reset_stats();
                voxel_renderer_set_lod_stats(1);
                uint64_t t0 = now_ns();
                voxel_renderer_draw(&fb, &game);
                uint64_t t1 = now_ns();
                voxel_renderer_set_lod_stats(0);
                voxel_renderer_get_lod_stats(&last);
                draw_ns[r] = t1 - t0;
                cast_ns[r] = last.ns_cast;
                l1_ns[r] = last.ns_cast_lod1;
                sh_ns[r] = last.ns_shade;
                sky_ns[r] = last.ns_sky;
                rc_ns[r] = last.ns_water_recast;
                uint64_t w0 = cast_ns[r] > l1_ns[r] ? cast_ns[r] - l1_ns[r]
                                                    : 0;
                w0_pct[r] = draw_ns[r] ? (10000u * w0) / draw_ns[r] : 0;
                sh_pct[r] = draw_ns[r] ? (10000u * sh_ns[r]) / draw_ns[r]
                                       : 0;
                fprintf(raw, "%s,%.2f,%d,%.3f,%llu,%llu,%llu,%llu,%llu,"
                             "%llu,%llu\n",
                        sc, phases[pi], r, (double)draw_ns[r] / 1e6,
                        (unsigned long long)last.ns_cast,
                        (unsigned long long)last.ns_cast_lod1,
                        (unsigned long long)last.ns_shade,
                        (unsigned long long)last.ns_sky,
                        (unsigned long long)last.ns_water_recast,
                        (unsigned long long)last.cells[0],
                        (unsigned long long)last.cells[1]);
            }
            /* Counts are deterministic per scene; the last rep carries them. */
            voxel_renderer_get_source_map(srcmap, count);
            uint64_t src[5] = {0, 0, 0, 0, 0};
            for (size_t i = 0; i < count; ++i)
                if (srcmap[i] < 5) ++src[srcmap[i]];
            fprintf(cls, "%s,%.2f,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                         "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                         "%llu,%llu,%llu,%llu,%llu\n",
                    sc, phases[pi],
                    (unsigned long long)last.lod0_cells_solid,
                    (unsigned long long)last.lod0_cells_water,
                    (unsigned long long)last.lod0_air_inband,
                    (unsigned long long)last.lod0_air_outband,
                    (unsigned long long)last.lod0_air_edge,
                    (unsigned long long)last.lod0_cells_near,
                    (unsigned long long)last.lod0_cells_far,
                    (unsigned long long)last.colrange_singles,
                    (unsigned long long)last.colrange_skips,
                    (unsigned long long)last.colrange_cells_saved,
                    (unsigned long long)last.section_skips,
                    (unsigned long long)last.cells[1],
                    (unsigned long long)last.lod1_fog_steps,
                    (unsigned long long)last.lod0_hit_pixels,
                    (unsigned long long)last.lod1_hit_pixels,
                    (unsigned long long)last.miss_budget,
                    (unsigned long long)last.water_recast_cells,
                    (unsigned long long)src[0], (unsigned long long)src[1],
                    (unsigned long long)src[2], (unsigned long long)src[3],
                    (unsigned long long)src[4]);
            uint64_t d_med = pick_pct(draw_ns, REPS, 50);
            uint64_t c_med = pick_pct(cast_ns, REPS, 50);
            uint64_t l_med = pick_pct(l1_ns, REPS, 50);
            uint64_t w_med = c_med > l_med ? c_med - l_med : 0;
            uint64_t h_med = pick_pct(sh_ns, REPS, 50);
            uint64_t s_med = pick_pct(sky_ns, REPS, 50);
            uint64_t r_med = pick_pct(rc_ns, REPS, 50);
            uint64_t rest = (h_med > s_med + r_med) ? h_med - s_med - r_med
                                                    : 0;
            fprintf(agg, "%s,%.2f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
                         "%.3f,%.3f,%.3f,%.3f,%.2f,%.2f,%.2f,%.2f,%.2f\n",
                    sc, phases[pi], yaw, pitch, (double)d_med / 1e6,
                    (double)pick_pct(draw_ns, REPS, 95) / 1e6,
                    (double)pick_pct(draw_ns, REPS, 99) / 1e6,
                    (double)pick_pct(draw_ns, REPS, 100) / 1e6,
                    (double)c_med / 1e6, (double)l_med / 1e6,
                    (double)w_med / 1e6, (double)h_med / 1e6,
                    (double)s_med / 1e6, (double)r_med / 1e6,
                    (double)rest / 1e6, (double)pick_pct(w0_pct, REPS, 50) /
                                            100.0,
                    (double)pick_pct(sh_pct, REPS, 50) / 100.0,
                    d_med ? (double)(10000u * s_med / d_med) / 100.0 : 0.0,
                    d_med ? (double)(10000u * r_med / d_med) / 100.0 : 0.0);
            printf("%-11s ph %.2f yaw %6.2f pitch %6.2f draw %7.3f "
                   "walk0 %6.3f (%5.2f%%) shade %6.3f (%5.2f%%) "
                   "sky %5.3f recast %5.3f rest %6.3f\n",
                   sc, phases[pi], yaw, pitch, (double)d_med / 1e6,
                   (double)w_med / 1e6,
                   (double)pick_pct(w0_pct, REPS, 50) / 100.0,
                   (double)h_med / 1e6,
                   (double)pick_pct(sh_pct, REPS, 50) / 100.0,
                   (double)s_med / 1e6, (double)r_med / 1e6,
                   (double)rest / 1e6);
            fflush(stdout);
        }
    }

    fclose(raw);
    fclose(agg);
    fclose(cls);
    free(srcmap);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    if (failed) {
        fputs("dda_reprofile FAILED\n", stderr);
        return 1;
    }
    puts("dda_reprofile passed");
    return 0;
}
