/* SHADE_REST + overhead profile (MEASUREMENT ONLY).
 *
 * Decomposes shade_rest (hit shading + texture + tint + haze, i.e. ns_shade
 * minus sky minus water recast) by material class with counters, and by
 * sub-region with 1-in-64 sampled timers; reconciles draw against cast +
 * shade + loop overhead; and quantifies the instrumentation itself with four
 * interleaved modes:
 *   PLAIN: stats off, srcmap off, detail off (true baseline totals)
 *   STATS: stats on, srcmap off, detail off (counter overhead)
 *   DETAIL: stats on, srcmap off, detail on (sub-timer shares)
 *   SRC: stats on, srcmap on, detail off (provenance-map overhead)
 *
 * No optimisation is implemented here; colours are identical in all modes.
 *
 * Usage: shade_overhead_profile atlas [scene] [res]
 * Artifacts (CWD): build/shade_ovh_raw.csv, build/shade_ovh_mode.csv,
 *                  build/shade_ovh_class.csv, build/shade_ovh_detail.csv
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
#define WARMUP 2
#define REPS 16

static const char *scenes[] = {"down",  "sky",   "flat", "low",
                               "far",   "high",  "water", "seam",
                               "region", "worldgen", "border", "descending"};
static const float phases[] = {0.00f, 0.25f, 0.50f, 0.75f};
/* Rotated per rep so drift never lands on one mode. */
static const int order[4] = {0, 1, 2, 3}; /* PLAIN STATS DETAIL SRC */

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
        fprintf(stderr, "usage: shade_overhead_profile atlas [scene] [res]\n");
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
    if (!fb.pixels) return 4;

    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);

    FILE *raw = fopen("build/shade_ovh_raw.csv", "w");
    FILE *mode = fopen("build/shade_ovh_mode.csv", "w");
    FILE *cls = fopen("build/shade_ovh_class.csv", "w");
    FILE *det = fopen("build/shade_ovh_detail.csv", "w");
    if (!raw || !mode || !cls || !det) return 5;
    fprintf(raw, "scene,phase,rep,mode,draw_ms,ns_cast,ns_shade,ns_sky,"
                 "ns_recast\n");
    fprintf(mode, "scene,phase,mode,draw_med,draw_p95,draw_max\n");
    fprintf(cls, "scene,phase,tex,flat,haze,water,near,far,resident,distant,"
                 "ao,probes,tint_eval,tint_applied,blend,crack,outline,"
                 "resolves\n");
    fprintf(det, "scene,phase,detail_n,d_tex,d_tint,d_haze,ns_ao,ns_tex,"
                 "ns_tint,ns_core,ns_haze\n");

    static const char *mname[4] = {"PLAIN", "STATS", "DETAIL", "SRC"};
    /* Clock-read cost: every PROF/SH timer pair pays two of these. */
    {
        uint64_t t0 = now_ns();
        uint32_t sink = 0;
        for (int i = 0; i < 200000; ++i) {
            uint64_t a = now_ns();
            sink += (uint32_t)a + (uint32_t)(a >> 32);
        }
        uint64_t t1 = now_ns();
        FILE *ck = fopen("build/shade_ovh_clock.csv", "w");
        if (ck) {
            fprintf(ck, "reads,total_ns,ns_per_read\n200000,%llu,%.2f\n",
                    (unsigned long long)(t1 - t0),
                    (double)(t1 - t0) / 200000.0);
            fclose(ck);
        }
        printf("clock: 200000 reads in %.3f ms = %.2f ns/read (sink %u)\n",
               (double)(t1 - t0) / 1e6, (double)(t1 - t0) / 200000.0, sink);
        fflush(stdout);
    }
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
        for (int pi = 0; pi < nph; ++pi) {
            game.day_phase = phases[pi];
            for (int w = 0; w < WARMUP; ++w) {
                voxel_renderer_set_lod_stats(0);
                voxel_renderer_set_source_map(0);
                voxel_renderer_set_shade_detail(0);
                voxel_renderer_draw(&fb, &game);
            }
            uint64_t draws[4][REPS / 4 + 1];
            int nmode[4] = {0, 0, 0, 0};
            LodStats last, last_stats;
            memset(&last, 0, sizeof(last));
            memset(&last_stats, 0, sizeof(last_stats));
            uint64_t d_ao = 0, d_tex = 0, d_tint = 0, d_core = 0, d_haze = 0;
            uint64_t d_n = 0, d_ntex = 0, d_ntint = 0, d_nhaze = 0;
            for (int r = 0; r < REPS; ++r) {
                int m = order[(r + si + pi) % 4];
                int stats = m != 0;
                voxel_renderer_set_lod_stats(stats);
                voxel_renderer_set_source_map(m == 3);
                voxel_renderer_set_shade_detail(m == 2);
                if (stats) voxel_renderer_reset_lod_stats();
                voxel_sky_reset_stats();
                voxel_sky_set_stats(stats);
                uint64_t t0 = now_ns();
                voxel_renderer_draw(&fb, &game);
                uint64_t t1 = now_ns();
                voxel_renderer_set_lod_stats(0);
                voxel_renderer_set_source_map(0);
                voxel_renderer_set_shade_detail(0);
                if (stats) {
                    voxel_renderer_get_lod_stats(&last);
                    if (m == 1) last_stats = last;
                    if (m == 2) {
                        d_ao += last.ns_sh_ao;
                        d_tex += last.ns_sh_tex;
                        d_tint += last.ns_sh_tint;
                        d_core += last.ns_sh_core;
                        d_haze += last.ns_sh_haze;
                        d_n += last.sh_detail_n;
                        d_ntex += last.sh_detail_tex;
                        d_ntint += last.sh_detail_tint;
                        d_nhaze += last.sh_detail_haze;
                    }
                }
                draws[m][nmode[m]++] = t1 - t0;
                fprintf(raw, "%s,%.2f,%d,%s,%.3f,%llu,%llu,%llu,%llu\n", sc,
                        phases[pi], r, mname[m], (double)(t1 - t0) / 1e6,
                        (unsigned long long)(stats ? last.ns_cast : 0),
                        (unsigned long long)(stats ? last.ns_shade : 0),
                        (unsigned long long)(stats ? last.ns_sky : 0),
                        (unsigned long long)(stats ? last.ns_water_recast
                                                   : 0));
            }
            for (int m = 0; m < 4; ++m) {
                fprintf(mode, "%s,%.2f,%s,%.3f,%.3f,%.3f\n", sc, phases[pi],
                        mname[m], (double)pick_pct(draws[m], nmode[m], 50) /
                                      1e6,
                        (double)pick_pct(draws[m], nmode[m], 95) / 1e6,
                        (double)pick_pct(draws[m], nmode[m], 100) / 1e6);
                if (nmode[m] != REPS / 4) {
                    fprintf(stderr, "mode count %s %s: %d\n", sc, mname[m],
                            nmode[m]);
                    failed = 1;
                }
            }
            /* Class counts: deterministic per scene; last STATS rep holds. */
            last = last_stats;
            fprintf(cls, "%s,%.2f,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                         "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
                    sc, phases[pi], (unsigned long long)last.sh_tex,
                    (unsigned long long)last.sh_flat,
                    (unsigned long long)last.sh_haze,
                    (unsigned long long)last.sh_water,
                    (unsigned long long)last.sh_near,
                    (unsigned long long)last.sh_far,
                    (unsigned long long)last.sh_resident,
                    (unsigned long long)last.sh_distant,
                    (unsigned long long)last.sh_ao,
                    (unsigned long long)last.sh_probes,
                    (unsigned long long)last.sh_tint_eval,
                    (unsigned long long)last.sh_tint_applied,
                    (unsigned long long)last.sh_blend,
                    (unsigned long long)last.sh_crack,
                    (unsigned long long)last.sh_outline,
                    (unsigned long long)last.sh_resolves);
            fprintf(det, "%s,%.2f,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                         "%llu\n",
                    sc, phases[pi], (unsigned long long)d_n,
                    (unsigned long long)d_ntex, (unsigned long long)d_ntint,
                    (unsigned long long)d_nhaze, (unsigned long long)d_ao,
                    (unsigned long long)d_tex, (unsigned long long)d_tint,
                    (unsigned long long)d_core, (unsigned long long)d_haze);
            printf("%-11s ph %.2f modes med", sc, phases[pi]);
            for (int m = 0; m < 4; ++m)
                printf(" %s %.3f", mname[m],
                       (double)pick_pct(draws[m], nmode[m], 50) / 1e6);
            printf(" | tex %llu flat %llu haze %llu water %llu ao %llu "
                   "probes %llu tint %llu/%llu blend %llu\n",
                   (unsigned long long)last.sh_tex,
                   (unsigned long long)last.sh_flat,
                   (unsigned long long)last.sh_haze,
                   (unsigned long long)last.sh_water,
                   (unsigned long long)last.sh_ao,
                   (unsigned long long)last.sh_probes,
                   (unsigned long long)last.sh_tint_eval,
                   (unsigned long long)last.sh_tint_applied,
                   (unsigned long long)last.sh_blend);
            fflush(stdout);
        }
    }

    fclose(raw);
    fclose(mode);
    fclose(cls);
    fclose(det);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    if (failed) {
        fputs("shade_overhead_profile FAILED\n", stderr);
        return 1;
    }
    puts("shade_overhead_profile passed");
    return 0;
}
