/* Final preset calibration (MEASUREMENT ONLY).
 *
 * Compares 6 configurations with the current shipping renderer, interleaved,
 * on the 12 canonical scenes x 2 phases:
 *   0: 240 / FAR(240,96,96,skip1) / LOD ON   (reference)
 *   1: 240 / NORMAL(30,15,15,skip0) / LOD OFF
 *   2: 200 / NORMAL / LOD OFF
 *   3: 176 / NORMAL / LOD OFF
 *   4: 160 / NORMAL / LOD OFF
 *   5: 144 / NORMAL / LOD OFF
 * AUTO is derived, not run: the ship ladder (main.c: start 240, every 30
 * frames avg>32ms step down / avg<17ms step up over {240,200,176,160,144})
 * is simulated on the measured rung medians per scene to its fixed point.
 * Render-only model: the real loop adds present+sleep dynamics.
 *
 * Frame times are PLAIN (stats off = shipping truth); DDA/cells come from
 * interleaved STATS reps. Visuals: key scenes (flat, far, water) dumped per
 * config + diff vs reference (pixels + max channel delta).
 *
 * No src/ changes; no Nano projections.
 *
 * Usage: preset_calibration atlas [scene]
 * Artifacts (CWD): build/preset_raw.csv, build/preset_agg.csv,
 *   build/preset_ladder.csv, build/preset_visual.csv,
 *   build/preset-<scene>-<cfg>.ppm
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
#define WARMUP 2
#define PLAIN_REPS 6
#define STAT_REPS 2

static const char *scenes[] = {"down",  "sky",   "flat", "low",
                               "far",   "high",  "water", "seam",
                               "region", "worldgen", "border", "descending"};
static const float phases[] = {0.00f, 0.50f};

typedef struct {
    const char *name;
    int res;
    int steps;
    float fog, lod;
    int skip, distant;
} Preset;

static const Preset cfgs[] = {
    {"240_FAR_ON", 240, 240, 96.0f, 96.0f, 1, 1},
    {"240_NORM_OFF", 240, 30, 15.0f, 15.0f, 0, 1},
    {"200_NORM_OFF", 200, 30, 15.0f, 15.0f, 0, 1},
    {"176_NORM_OFF", 176, 30, 15.0f, 15.0f, 0, 1},
    {"160_NORM_OFF", 160, 30, 15.0f, 15.0f, 0, 1},
    {"144_NORM_OFF", 144, 30, 15.0f, 15.0f, 0, 1},
};
#define NCFG ((int)(sizeof(cfgs) / sizeof(cfgs[0])))

static const int ladder[] = {240, 200, 176, 160, 144};

static void apply_preset(const Preset *p, Fbdev *fb) {
    voxel_renderer_set_size(p->res, p->res);
    fb->width = p->res;
    fb->height = p->res;
    voxel_renderer_set_ray_budget(p->steps, p->fog, p->lod);
    voxel_renderer_set_section_skip(p->skip);
    /* Shipping NORMAL also drops section-entry vertical with the skip
       (apply_render_dist is bypassed by the pinned budget, so pin this too;
       FAR keeps both, exactly as shipped). */
    voxel_renderer_set_section_entry_vertical(p->skip);
    voxel_renderer_set_lod1_section_skip(p->distant);
    voxel_renderer_set_lod_enabled(p == cfgs ? 1 : 0); /* cfg0 = LOD ON */
}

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

static int is_key_scene(const char *sc) {
    return !strcmp(sc, "flat") || !strcmp(sc, "far") || !strcmp(sc, "water");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: preset_calibration atlas [scene]\n");
        return 2;
    }
    const char *only = argc > 2 ? argv[2] : "all";
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.settings.render_dist = 2;
    Fbdev fb = {0};
    fb.pixels = calloc((size_t)240 * 240, sizeof(uint32_t));
    uint32_t *refpx = malloc((size_t)240 * 240 * sizeof(uint32_t));
    if (!fb.pixels || !refpx) return 4;

    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);

    FILE *raw = fopen("build/preset_raw.csv", "w");
    FILE *agg = fopen("build/preset_agg.csv", "w");
    FILE *lad = fopen("build/preset_ladder.csv", "w");
    FILE *vis = fopen("build/preset_visual.csv", "w");
    if (!raw || !agg || !lad || !vis) return 5;
    fprintf(raw, "scene,phase,preset,rep,mode,draw_ms,cells0,cells1\n");
    fprintf(agg, "scene,phase,preset,draw_med,draw_p95,draw_p99,draw_max,"
                 "fps_med,cells_med\n");
    fprintf(lad, "scene,phase,settled_rung,settled_med\n");
    fprintf(vis, "scene,phase,preset,diff_px,diff_frac,max_delta\n");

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
            double rung_med[5] = {0, 0, 0, 0, 0}; /* 240..144 */
            for (int ci = 0; ci < NCFG; ++ci) {
                apply_preset(&cfgs[ci], &fb);
                for (int w = 0; w < WARMUP; ++w) {
                    voxel_renderer_set_lod_stats(0);
                    voxel_renderer_draw(&fb, &game);
                }
                /* Interleave PLAIN timing reps across configs by rotation
                   is per-(scene,phase) here; drift across configs inside one
                   row is bounded by the short row time. */
                uint64_t draws[PLAIN_REPS];
                for (int r = 0; r < PLAIN_REPS; ++r) {
                    voxel_renderer_set_lod_stats(0);
                    uint64_t t0 = now_ns();
                    voxel_renderer_draw(&fb, &game);
                    uint64_t t1 = now_ns();
                    draws[r] = t1 - t0;
                    fprintf(raw, "%s,%.2f,%s,%d,PLAIN,%.3f,0,0\n", sc,
                            phases[pi], cfgs[ci].name, r,
                            (double)draws[r] / 1e6);
                }
                uint64_t c0 = 0, c1 = 0;
                for (int r = 0; r < STAT_REPS; ++r) {
                    voxel_renderer_reset_lod_stats();
                    voxel_renderer_set_lod_stats(1);
                    uint64_t t0 = now_ns();
                    voxel_renderer_draw(&fb, &game);
                    uint64_t t1 = now_ns();
                    voxel_renderer_set_lod_stats(0);
                    LodStats s;
                    voxel_renderer_get_lod_stats(&s);
                    c0 = s.cells[0];
                    c1 = s.cells[1];
                    fprintf(raw, "%s,%.2f,%s,%d,STATS,%.3f,%llu,%llu\n", sc,
                            phases[pi], cfgs[ci].name, r,
                            (double)(t1 - t0) / 1e6,
                            (unsigned long long)c0,
                            (unsigned long long)c1);
                }
                double med = (double)pick_pct(draws, PLAIN_REPS, 50) / 1e6;
                double p95 = (double)pick_pct(draws, PLAIN_REPS, 95) / 1e6;
                double p99 = (double)pick_pct(draws, PLAIN_REPS, 99) / 1e6;
                double mx = (double)pick_pct(draws, PLAIN_REPS, 100) / 1e6;
                fprintf(agg, "%s,%.2f,%s,%.3f,%.3f,%.3f,%.3f,%.1f,%llu\n", sc,
                        phases[pi], cfgs[ci].name, med, p95, p99, mx,
                        1000.0 / med, (unsigned long long)c0);
                if (ci >= 1) rung_med[ci - 1] = med;
                printf("%-11s ph %.2f %-13s med %7.3f p95 %7.3f max %7.3f "
                       "fps %5.1f cells %8llu+%llu\n",
                       sc, phases[pi], cfgs[ci].name, med, p95, mx,
                       1000.0 / med, (unsigned long long)c0,
                       (unsigned long long)c1);
                fflush(stdout);
                if (is_key_scene(sc) && fabs(phases[pi] - 0.50f) < 0.01f) {
                    size_t npx = (size_t)cfgs[ci].res * cfgs[ci].res;
                    char path[256];
                    snprintf(path, sizeof(path), "build/preset-%s-%s.ppm",
                             sc, cfgs[ci].name);
                    dump_ppm(path, fb.pixels, cfgs[ci].res, cfgs[ci].res);
                    if (ci == 0) {
                        memcpy(refpx, fb.pixels, npx * sizeof(uint32_t));
                    } else {
                        /* Diff vs reference only where sizes match (240). */
                        size_t diff = 0;
                        unsigned maxd = 0;
                        if (cfgs[ci].res == 240) {
                            for (size_t i = 0; i < npx; ++i) {
                                if (fb.pixels[i] != refpx[i]) {
                                    ++diff;
                                    unsigned dr = (unsigned)abs(
                                        (int)((fb.pixels[i] >> 16) & 255u) -
                                        (int)((refpx[i] >> 16) & 255u));
                                    unsigned dg = (unsigned)abs(
                                        (int)((fb.pixels[i] >> 8) & 255u) -
                                        (int)((refpx[i] >> 8) & 255u));
                                    unsigned db = (unsigned)abs(
                                        (int)(fb.pixels[i] & 255u) -
                                        (int)(refpx[i] & 255u));
                                    unsigned m = dr > dg ? dr : dg;
                                    if (db > m) m = db;
                                    if (m > maxd) maxd = m;
                                }
                            }
                        }
                        fprintf(vis, "%s,%.2f,%s,%llu,%.4f,%u\n", sc,
                                phases[pi], cfgs[ci].name,
                                (unsigned long long)diff,
                                (double)diff / (double)npx, maxd);
                    }
                }
            }
            /* Ladder fixed point from rung medians (render-only model). */
            int idx = 0;
            for (int step = 0; step < 8; ++step) {
                double avg = rung_med[idx];
                if (avg > 32.0 && idx < 4) ++idx;
                else if (avg < 17.0 && idx > 0) --idx;
                else break;
            }
            fprintf(lad, "%s,%.2f,%d,%.3f\n", sc, phases[pi], ladder[idx],
                    rung_med[idx]);
            printf("%-11s ph %.2f AUTO settles %d (%.3f ms)\n", sc, phases[pi],
                   ladder[idx], rung_med[idx]);
            fflush(stdout);
        }
    }

    fclose(raw);
    fclose(agg);
    fclose(lad);
    fclose(vis);
    free(refpx);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    if (failed) {
        fputs("preset_calibration FAILED\n", stderr);
        return 1;
    }
    puts("preset_calibration passed");
    return 0;
}
