/* FASE tint/AO — 0-px gate + interleaved cost A/B for the column reuse.
 *
 * A = the pre-change renderer: `face_ao` resolves the face-adjacent column and
 *     `biome_tint` resolves the hit's column (plus its four +/-2 neighbours)
 *     even though `shade_hit` has already resolved the hit's column.
 * B = both read the column `shade_hit` already resolved, guarded by the same
 *     `(x >> 4) == view.chunk_x` test the neighbouring accessors already use.
 *
 * Gate (13 scenes, FAR, 240x240, HUD off):
 *   - 0 differing pixels, max channel delta 0;
 *   - identical landing map (block, distance, cell) per pixel;
 *   - identical source map (MISS / LOD0 / LOD1 / HAZE / WATER) per pixel.
 *
 * Cost: interleaved A/B, mean / median / p95 / p99 / max of the draw, the
 * shade-rest region split into its AO / tint / tex / core parts, and the
 * `world_lookups` counter (which is what the reuse removes).
 *
 * Usage: tint_ao_gate <atlas> [reps]
 * Writes build/tint_ao_gate.csv and build/tint_ao_cost.csv.
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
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

#define SEED_MAIN 0x51ed2701u
#define RES 240
#define COUNT ((size_t)RES * RES)

/* The 12-scene set of the earlier gates, plus `forest` for biome variety:
   grass (tint-heavy), water, sky, mountain (high/far), flat, beach and forest
   (different biomes), overlook, low, and the seam/region/border stress poses. */
static const char *const SCENES[] = {
    "grass", "water", "sky", "high", "far", "flat",
    "beach", "forest", "overlook", "low", "seam", "region", "border"
};
#define SCENE_COUNT ((int)(sizeof(SCENES) / sizeof(SCENES[0])))

static uint64_t g_reuse_ao = 0, g_reuse_biome = 0;

static Fbdev fb;
static uint32_t frame_a[COUNT], frame_b[COUNT];
static uint8_t src_a[COUNT], src_b[COUNT];
static uint8_t blk_a[COUNT], blk_b[COUNT];
static uint32_t cell_a[COUNT], cell_b[COUNT];
static float dist_a[COUNT], dist_b[COUNT];

static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_load_progress(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (g->lod) {
        lod_request_window(g->lod, (int)g->x, (int)g->z);
        for (int i = 0; i < 100000; ++i) if (!lod_stream_step(g->lod)) break;
    }
}

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}static uint64_t pick(uint64_t *v, int n, double p) {
    if (n <= 0) return 0;
    qsort(v, (size_t)n, sizeof(uint64_t), cmp_u64);
    int i = (int)ceil(p * (double)n) - 1;
    if (i < 0) i = 0;
    if (i >= n) i = n - 1;
    return v[i];
}
static uint64_t mean_u64(const uint64_t *v, int n) {
    uint64_t s = 0;
    for (int i = 0; i < n; ++i) s += v[i];
    return n ? s / (uint64_t)n : 0;
}

/* One arm: draw and capture frame + provenance + landing. */
static void render_arm(Game *game, int reuse, uint32_t *frame, uint8_t *src,
                       uint8_t *blk, uint32_t *cell, float *dist,
                       uint64_t *lookups, uint64_t *resolves,
                       uint64_t *resident_px, uint64_t *tint_eval) {
    voxel_renderer_set_column_reuse(reuse);
    voxel_renderer_set_lod_stats(1);
    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_landing_map(1);
    voxel_renderer_set_source_map(1);
    voxel_renderer_draw(&fb, game);
    memcpy(frame, fb.pixels, COUNT * sizeof(uint32_t));
    voxel_renderer_get_source_map(src, COUNT);
    voxel_renderer_get_landing_map(blk, dist, cell, COUNT);
    LodStats st;
    voxel_renderer_get_lod_stats(&st);
    *lookups = st.world_lookups;
    *resolves = st.sh_resolves;
    *resident_px = st.sh_resident;
    *tint_eval = st.sh_tint_eval;
    g_reuse_ao = st.colreuse_ao;
    g_reuse_biome = st.colreuse_biome;
    voxel_renderer_set_landing_map(0);
    voxel_renderer_set_source_map(0);
    voxel_renderer_set_lod_stats(0);
}

/* Writes a P6 PPM of a frame, and an amplified |A-B| diff: a nonzero delta of
   1 becomes 16, so a single differing channel is visible by eye. The gate
   requires the diff to be all black; the pair documents it. */
static void write_ppm(const char *path, const uint32_t *px) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", RES, RES);
    for (size_t i = 0; i < COUNT; ++i) {
        const uint32_t c = px[i];
        const unsigned char rgb[3] = {(unsigned char)((c >> 16) & 0xff),
                                      (unsigned char)((c >> 8) & 0xff),
                                      (unsigned char)(c & 0xff)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void write_diff_ppm(const char *path, const uint32_t *a,
                           const uint32_t *b) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", RES, RES);
    for (size_t i = 0; i < COUNT; ++i) {
        unsigned char rgb[3];
        for (int k = 0; k < 3; ++k) {
            const int sh = 16 - k * 8;
            const int ca = (int)((a[i] >> sh) & 0xffu);
            const int cb = (int)((b[i] >> sh) & 0xffu);
            int d = ca > cb ? ca - cb : cb - ca;
            d *= 16;
            rgb[k] = (unsigned char)(d > 255 ? 255 : d);
        }
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv) {
    const char *atlas = argc > 1 ? argv[1] : "assets/minenano-atlas.ppm";
    const int reps = argc > 2 ? atoi(argv[2]) : 15;
    if (!voxel_renderer_load_atlas(atlas)) return 3;
    fb.width = RES; fb.height = RES; fb.pixels = frame_a;
    voxel_renderer_set_size(RES, RES);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_occ_cache(1);
    voxel_renderer_set_section_entry_vertical(1);

    FILE *gate = fopen("build/tint_ao_gate.csv", "w");
    if (gate) fprintf(gate, "scene,px_diff,max_channel_delta,land_diff,"
                            "src_diff,resident_px,tint_eval,lookups_off,"
                            "lookups_on,resolves_off,resolves_on\n");
    FILE *cost = fopen("build/tint_ao_cost.csv", "w");
    if (cost) fprintf(cost, "scene,arm,rep,ms\n");

    int failed = 0;
    printf("scene      px_diff  max_ch  land_diff  src_diff  resident_px  "
           "tint_eval  lookups_off  lookups_on  resolves_off  resolves_on  "
           "ao_reuse  bio_reuse  residual\n");

    for (int s = 0; s < SCENE_COUNT; ++s) {
        Game game;
        memset(&game, 0, sizeof(game));
        if (!game_init(&game, SEED_MAIN)) return 7;
        game.day_phase = 0.35f;
        game.settings.render_dist = 2;   /* FAR: the LOD1 horizon is in play */
        if (!preview_setup_scene(&game, SCENES[s])) {
            fprintf(stderr, "gate: scene %s missing\n", SCENES[s]);
            game_free(&game);
            failed = 1;
            continue;
        }
        recenter(&game);

        uint64_t la = 0, lb = 0, ra = 0, rb = 0, res_a = 0, res_b = 0,
                 te_a = 0, te_b = 0, ao_reuse = 0, bio_reuse = 0;
        render_arm(&game, 0, frame_a, src_a, blk_a, cell_a, dist_a, &la, &ra,
                   &res_a, &te_a);
        render_arm(&game, 1, frame_b, src_b, blk_b, cell_b, dist_b, &lb, &rb,
                   &res_b, &te_b);
        ao_reuse = g_reuse_ao;
        bio_reuse = g_reuse_biome;

        size_t px_diff = 0, land_diff = 0, src_diff = 0;
        int max_ch = 0;
        for (size_t i = 0; i < COUNT; ++i) {
            if (frame_a[i] != frame_b[i]) {
                ++px_diff;
                for (int sh = 0; sh < 24; sh += 8) {
                    const int ca = (int)((frame_a[i] >> sh) & 0xffu);
                    const int cb = (int)((frame_b[i] >> sh) & 0xffu);
                    const int d = ca > cb ? ca - cb : cb - ca;
                    if (d > max_ch) max_ch = d;
                }
            }
            if (blk_a[i] != blk_b[i] || cell_a[i] != cell_b[i] ||
                dist_a[i] != dist_b[i])
                ++land_diff;
            if (src_a[i] != src_b[i]) ++src_diff;
        }
        printf("%-10s %8llu %7d %10llu %9llu %12llu %10llu %12llu %11llu "
               "%13llu %12llu %10llu %10llu %10lld\n",
               SCENES[s], (unsigned long long)px_diff, max_ch,
               (unsigned long long)land_diff, (unsigned long long)src_diff,
               (unsigned long long)res_a, (unsigned long long)te_a,
               (unsigned long long)la, (unsigned long long)lb,
               (unsigned long long)ra, (unsigned long long)rb,
               (unsigned long long)ao_reuse, (unsigned long long)bio_reuse,
               (long long)((long long)la - (long long)lb) -
                   (long long)(ao_reuse + bio_reuse));
        if (gate)
            fprintf(gate, "%s,%llu,%d,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
                    SCENES[s], (unsigned long long)px_diff, max_ch,
                    (unsigned long long)land_diff,
                    (unsigned long long)src_diff,
                    (unsigned long long)res_a, (unsigned long long)te_a,
                    (unsigned long long)la, (unsigned long long)lb,
                    (unsigned long long)ra, (unsigned long long)rb);
        if (px_diff || land_diff || src_diff) failed = 1;
        /* Visual artifact: the A/B pair and the amplified diff, for the two
           tint-heaviest poses. All-black diff == the gate's 0-px result. */
        if (strcmp(SCENES[s], "grass") == 0 ||
            strcmp(SCENES[s], "forest") == 0) {
            char pa[64], pb[64], pd[64];
            snprintf(pa, sizeof(pa), "build/tint_ao_%s_A.ppm", SCENES[s]);
            snprintf(pb, sizeof(pb), "build/tint_ao_%s_B.ppm", SCENES[s]);
            snprintf(pd, sizeof(pd), "build/tint_ao_%s_diff.ppm", SCENES[s]);
            write_ppm(pa, frame_a);
            write_ppm(pb, frame_b);
            write_diff_ppm(pd, frame_a, frame_b);
        }

        /* Interleaved cost A/B on the same pose. */
        uint64_t ta[256], tb[256];
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_set_column_reuse(0);
        voxel_renderer_draw(&fb, &game);   /* warm */
        for (int r = 0; r < reps; ++r) {
            uint64_t a, b;
            if ((r & 1) == 0) {
                voxel_renderer_set_column_reuse(0);
                uint64_t t0 = now_ns(); voxel_renderer_draw(&fb, &game);
                a = now_ns() - t0;
                voxel_renderer_set_column_reuse(1);
                t0 = now_ns(); voxel_renderer_draw(&fb, &game);
                b = now_ns() - t0;
            } else {
                voxel_renderer_set_column_reuse(1);
                uint64_t t0 = now_ns(); voxel_renderer_draw(&fb, &game);
                b = now_ns() - t0;
                voxel_renderer_set_column_reuse(0);
                t0 = now_ns(); voxel_renderer_draw(&fb, &game);
                a = now_ns() - t0;
            }
            ta[r] = a; tb[r] = b;
            if (cost) {
                fprintf(cost, "%s,A,%d,%.4f\n", SCENES[s], r,
                        (double)a / 1e6);
                fprintf(cost, "%s,B,%d,%.4f\n", SCENES[s], r,
                        (double)b / 1e6);
            }
        }
        voxel_renderer_set_column_reuse(1);
        {
            uint64_t m_a = mean_u64(ta, reps), m_b = mean_u64(tb, reps);
            uint64_t q_a = pick(ta, reps, 0.5), q_b = pick(tb, reps, 0.5);
            printf("  cost %-9s A mean %.3f med %.3f p95 %.3f p99 %.3f max "
                   "%.3f | B mean %.3f med %.3f p95 %.3f p99 %.3f max %.3f "
                   "| dmed %+.2f%%\n",
                   SCENES[s], (double)m_a / 1e6, (double)q_a / 1e6,
                   (double)pick(ta, reps, 0.95) / 1e6,
                   (double)pick(ta, reps, 0.99) / 1e6,
                   (double)pick(ta, reps, 1.0) / 1e6, (double)m_b / 1e6,
                   (double)q_b / 1e6, (double)pick(tb, reps, 0.95) / 1e6,
                   (double)pick(tb, reps, 0.99) / 1e6,
                   (double)pick(tb, reps, 1.0) / 1e6,
                   m_a ? 100.0 * ((double)m_b - (double)m_a) / (double)m_a
                       : 0.0);
        }
        fflush(stdout);
        game_free(&game);
    }

    /* Shade-region split on the two tint-heavy poses, stats on, detail armed.
       The detail timers run for 1 pixel in 64, so the printed values are the
       per-sample accumulation; the x64 estimate is in the report. */
    printf("\n== shade regions (grass / overlook / forest), detail x64 ==\n");
    printf("scene,arm,draw_ms,shade_ms,ao_x64_ms,tint_x64_ms,tex_x64_ms,"
           "core_x64_ms,world_lookups,sh_resolves\n");
    static const char *const DET[] = {"grass", "overlook", "forest"};
    for (int s = 0; s < 3; ++s) {
        Game game;
        memset(&game, 0, sizeof(game));
        if (!game_init(&game, SEED_MAIN)) return 7;
        game.day_phase = 0.35f;
        game.settings.render_dist = 2;
        if (!preview_setup_scene(&game, DET[s])) { game_free(&game); continue; }
        recenter(&game);
        for (int arm = 0; arm < 2; ++arm) {
            voxel_renderer_set_column_reuse(arm);
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_set_shade_detail(1);
            voxel_renderer_reset_lod_stats();
            uint64_t t0 = now_ns();
            voxel_renderer_draw(&fb, &game);
            uint64_t t1 = now_ns();
            LodStats st;
            voxel_renderer_get_lod_stats(&st);
            printf("%s,%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%llu,%llu\n", DET[s],
                   arm ? "B" : "A", (double)(t1 - t0) / 1e6,
                   (double)st.ns_shade / 1e6, (double)st.ns_sh_ao / 1e6 * 64.0,
                   (double)st.ns_sh_tint / 1e6 * 64.0,
                   (double)st.ns_sh_tex / 1e6 * 64.0,
                   (double)st.ns_sh_core / 1e6 * 64.0,
                   (unsigned long long)st.world_lookups,
                   (unsigned long long)st.sh_resolves);
            voxel_renderer_set_shade_detail(0);
            voxel_renderer_set_lod_stats(0);
        }
        voxel_renderer_set_column_reuse(1);
        game_free(&game);
    }

    if (gate) fclose(gate);
    if (cost) fclose(cost);
    printf("\n%s\n", failed ? "GATE FAILED" : "GATE PASSED");
    return failed ? 1 : 0;
}
