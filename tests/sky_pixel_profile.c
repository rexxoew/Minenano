/* SKY PIXEL profile (FASE sky-pixel, MEASUREMENT ONLY).
 *
 * No optimisation is implemented here. The harness measures what fraction of
 * the renderer a sky pixel path costs:
 *
 *   draw level: wall draw time + ns_cast + ns_shade + ns_sky (a timed
 *     sub-region of the shade path around all three voxel_sky_sample()
 *     call sites) + sky_samples + SkyStats sub-path counters + provenance
 *     map (miss/haze/hit split) — 13 scenes x 4 day phases x 9 reps.
 *   fan level: voxel_sky_sample() called directly over fixed direction fans
 *     (up / level / down) x 4 phases — pure ns/call per hemisphere, which is
 *     what separates the gradient-only down path from the cloud/celestial/
 *     star up path without touching behaviour.
 *
 * Shipping frames are untouched: with lod_stats off the timers fold away,
 * and the SkyStats increments compile out of non-testing builds entirely.
 *
 * Usage: sky_pixel_profile atlas [scene] [res]
 * Artifacts: build/sky_pixel_raw.csv, build/sky_pixel_agg.csv,
 *            build/sky_pixel_fan.csv (all written to CWD).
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
#include <math.h>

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
        fprintf(stderr, "usage: sky_pixel_profile atlas [scene] [res]\n");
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

    /* Shipping configuration: the profile prices the path the device runs. */
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);
    voxel_renderer_set_source_map(1);

    FILE *raw = fopen("build/sky_pixel_raw.csv", "w");
    FILE *agg = fopen("build/sky_pixel_agg.csv", "w");
    FILE *fan = fopen("build/sky_pixel_fan.csv", "w");
    if (!raw || !agg || !fan) return 5;
    fprintf(raw, "scene,phase,rep,draw_ms,ns_cast,ns_shade,ns_sky,sky_samples,"
                 "sky_up,sky_down,cloud_eval,cloud_hit,sun_hit,moon_hit,"
                 "star_eval,star_hit,src_miss,src_lod0,src_lod1,src_haze,"
                 "src_water,rays,lod0_cells,lod1_cells\n");
    fprintf(agg, "scene,phase,draw_med,draw_p95,draw_p99,draw_max,"
                 "sky_med,sky_p95,sky_max,sky_pct_med,sky_pct_max,"
                 "ns_per_sample_med,samples_med,up_frac,down_frac,"
                 "cloud_eval_frac,cloud_hit_frac,sun_hit_frac,moon_hit_frac,"
                 "star_eval_frac,star_hit_frac,miss_frac,haze_frac\n");
    fprintf(fan, "phase,fan,calls,ns_med,ns_p95,ns_max,ns_per_call_med\n");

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
                voxel_renderer_draw(&fb, &game);
            }
            uint64_t draw_ns[REPS], sky_ns[REPS];
            uint64_t pct[REPS];
            LodStats last;
            SkyStats sk;
            memset(&last, 0, sizeof(last));
            memset(&sk, 0, sizeof(sk));
            uint64_t src_tot[5] = {0, 0, 0, 0, 0};
            for (int r = 0; r < REPS; ++r) {
                voxel_renderer_reset_lod_stats();
                voxel_sky_reset_stats();
                voxel_renderer_set_lod_stats(1);
                uint64_t t0 = now_ns();
                voxel_renderer_draw(&fb, &game);
                uint64_t t1 = now_ns();
                voxel_renderer_set_lod_stats(0);
                LodStats s;
                voxel_renderer_get_lod_stats(&s);
                voxel_sky_get_stats(&sk);
                voxel_renderer_get_source_map(srcmap, count);
                uint64_t src[5] = {0, 0, 0, 0, 0};
                for (size_t i = 0; i < count; ++i)
                    if (srcmap[i] < 5) ++src[srcmap[i]];
                for (int k = 0; k < 5; ++k) src_tot[k] += src[k];
                draw_ns[r] = t1 - t0;
                sky_ns[r] = s.ns_sky;
                /* sky% of this rep's draw, in 0.01% units. */
                pct[r] = draw_ns[r] ? (10000u * s.ns_sky) / draw_ns[r] : 0;
                last = s;
                fprintf(raw, "%s,%.2f,%d,%.3f,%llu,%llu,%llu,%llu,%llu,%llu,"
                             "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                             "%llu,%llu,%llu,%llu,%llu\n",
                        sc, phases[pi], r, (double)draw_ns[r] / 1e6,
                        (unsigned long long)s.ns_cast,
                        (unsigned long long)s.ns_shade,
                        (unsigned long long)s.ns_sky,
                        (unsigned long long)s.sky_samples,
                        (unsigned long long)sk.up,
                        (unsigned long long)sk.down,
                        (unsigned long long)sk.cloud_eval,
                        (unsigned long long)sk.cloud_hit,
                        (unsigned long long)sk.sun_hit,
                        (unsigned long long)sk.moon_hit,
                        (unsigned long long)sk.star_eval,
                        (unsigned long long)sk.star_hit,
                        (unsigned long long)src[0],
                        (unsigned long long)src[1],
                        (unsigned long long)src[2],
                        (unsigned long long)src[3],
                        (unsigned long long)src[4],
                        (unsigned long long)s.rays,
                        (unsigned long long)s.cells[0],
                        (unsigned long long)s.cells[1]);
            }
            /* Medians over reps for times; sums/mean for counters. */
            uint64_t d_med = pick_pct(draw_ns, REPS, 50);
            uint64_t d_p95 = pick_pct(draw_ns, REPS, 95);
            uint64_t d_p99 = pick_pct(draw_ns, REPS, 99);
            uint64_t d_max = pick_pct(draw_ns, REPS, 100);
            uint64_t s_med = pick_pct(sky_ns, REPS, 50);
            uint64_t s_p95 = pick_pct(sky_ns, REPS, 95);
            uint64_t s_max = pick_pct(sky_ns, REPS, 100);
            uint64_t p_med = pick_pct(pct, REPS, 50);
            uint64_t p_max = pick_pct(pct, REPS, 100);
            double ns_per = last.sky_samples
                                ? (double)s_med / (double)last.sky_samples
                                : 0.0;
            double samp = (double)last.sky_samples;
            double up_f = samp ? (double)sk.up / samp : 0.0;
            double dn_f = samp ? (double)sk.down / samp : 0.0;
            double ce_f = samp ? (double)sk.cloud_eval / samp : 0.0;
            double ch_f = samp ? (double)sk.cloud_hit / samp : 0.0;
            double su_f = samp ? (double)sk.sun_hit / samp : 0.0;
            double mo_f = samp ? (double)sk.moon_hit / samp : 0.0;
            double se_f = samp ? (double)sk.star_eval / samp : 0.0;
            double sh_f = samp ? (double)sk.star_hit / samp : 0.0;
            double px = (double)count * (double)REPS;
            double mi_f = (double)src_tot[0] / px;
            double hz_f = (double)src_tot[3] / px;
            fprintf(agg, "%s,%.2f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.2f,"
                         "%.2f,%.1f,%.0f,%.3f,%.3f,%.3f,%.3f,%.4f,%.4f,"
                         "%.3f,%.4f,%.3f,%.3f\n",
                    sc, phases[pi], (double)d_med / 1e6, (double)d_p95 / 1e6,
                    (double)d_p99 / 1e6, (double)d_max / 1e6,
                    (double)s_med / 1e6, (double)s_p95 / 1e6,
                    (double)s_max / 1e6, (double)p_med / 100.0,
                    (double)p_max / 100.0, ns_per, samp, up_f, dn_f, ce_f,
                    ch_f, su_f, mo_f, se_f, sh_f, mi_f, hz_f);
            printf("%-11s ph %.2f draw_med %7.3f sky_med %6.3f (%5.2f%%) "
                   "ns/samp %6.1f samples %6.0f up %.2f cloud_ev %.2f "
                   "sun %.4f moon %.4f star_ev %.2f miss %.2f haze %.2f\n",
                   sc, phases[pi], (double)d_med / 1e6, (double)s_med / 1e6,
                   (double)p_med / 100.0, ns_per, samp, up_f, ce_f, su_f,
                   mo_f, se_f, mi_f, hz_f);
            fflush(stdout);
        }
    }

    /* Fan micro-bench: pure voxel_sky_sample() cost per hemisphere. Fixed
       camera above the terrain, 64 yaw x 32 pitch fans, 16 passes each. */
    {
        VoxelSkyFrame frame;
        const float camx = 432.0f, camy = 90.0f, camz = 444.0f;
        static const struct { const char *n; float p0, p1; } fans[] = {
            {"up", 0.08f, 1.40f}, {"level", -0.08f, 0.08f}, {"down", -1.40f, -0.08f},
        };
        for (int pi = 0; pi < nph; ++pi) {
            voxel_sky_prepare(phases[pi], &frame);
            for (size_t fi = 0; fi < sizeof(fans) / sizeof(fans[0]); ++fi) {
                uint64_t t[REPS];
                uint64_t calls = 0;
                for (int r = 0; r < REPS; ++r) {
                    uint64_t t0 = now_ns();
                    uint32_t sink = 0;
                    for (int pass = 0; pass < 16; ++pass) {
                        for (int yi = 0; yi < 64; ++yi) {
                            float yaw = (float)yi * 0.09817477f;
                            float cy = cosf(yaw), sy = sinf(yaw);
                            for (int pj = 0; pj < 32; ++pj) {
                                float pitch = fans[fi].p0 +
                                              (fans[fi].p1 - fans[fi].p0) *
                                                  (float)pj / 31.0f;
                                float cp = cosf(pitch), sp = sinf(pitch);
                                sink += voxel_sky_sample(
                                    &frame, SEED, camx, camy, camz,
                                    sy * cp, sp, cy * cp);
                            }
                        }
                    }
                    uint64_t t1 = now_ns();
                    t[r] = t1 - t0;
                    calls = (uint64_t)16 * 64 * 32;
                    if (sink == 0xdeadbeefu) printf("unreachable\n");
                }
                uint64_t m = pick_pct(t, REPS, 50);
                uint64_t p95 = pick_pct(t, REPS, 95);
                uint64_t mx = pick_pct(t, REPS, 100);
                fprintf(fan, "%.2f,%s,%llu,%.1f,%.1f,%.1f,%.1f\n", phases[pi],
                        fans[fi].n, (unsigned long long)calls,
                        (double)m, (double)p95, (double)mx,
                        (double)m / (double)calls);
                printf("fan ph %.2f %-5s calls %llu ns/call_med %.1f\n",
                       phases[pi], fans[fi].n, (unsigned long long)calls,
                       (double)m / (double)calls);
                fflush(stdout);
            }
        }
    }

    fclose(raw);
    fclose(agg);
    fclose(fan);
    free(srcmap);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    if (failed) {
        fputs("sky_pixel_profile FAILED\n", stderr);
        return 1;
    }
    puts("sky_pixel_profile passed");
    return 0;
}
