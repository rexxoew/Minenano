/* Interleaved A/B for LOD0 vertical skip: A=OFF, B=ON (section skip stays ON).
 * 64 pairs + 6 warmup, median per arm, same binary, per scene. Measures frame,
 * cast, cells, skips, lookups. Usage: vskip_bench atlas [csv] [res] [scene] */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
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
    struct timespec v; if (clock_gettime(CLOCK_MONOTONIC, &v)) return 0;
    return (unsigned long long)v.tv_sec * 1000000000ull + (unsigned long long)v.tv_nsec;
}
#endif
static int cmpu64(const void *a, const void *b) {
    unsigned long long l = *(unsigned long long *)a, r = *(unsigned long long *)b;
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
        for (int i = 0; i < 100000; ++i) if (!lod_stream_step(g->lod)) break;
    }
}
#define PAIRS 64
#define WARMUP 6
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *csv = argc > 2 ? argv[2] : "build/vskip-bench.csv";
    const int res = argc > 3 ? atoi(argv[3]) : 240;
    const char *only = argc > 4 ? argv[4] : "all";
    /* argv[5]: stats 1 (audit, counters on, cells valid, frame inflated) or
       0 (lean, shipping-equivalent frame, cells read 0). Mirrors indexab vs
       indexlean: adoption rests on lean. */
    const int use_stats = argc > 5 ? atoi(argv[5]) != 0 : 1;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    static const char *scenes[] = {"down","sky","flat","low","far","high","water","seam","region","worldgen","border","descending"};
    int nsc = 12;
    Game game; memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) return 7;
    game.day_phase = 0.35f; game.settings.render_dist = 2;
    voxel_renderer_set_size(res, res);
    Fbdev fb = {0}; fb.width = voxel_renderer_width(); fb.height = voxel_renderer_height();
    size_t count = (size_t)fb.width * fb.height;
    fb.pixels = calloc(count, sizeof(uint32_t));
    uint32_t *fa = malloc(count * sizeof(uint32_t));
    unsigned long long *ta = malloc(PAIRS * sizeof(*ta)), *tb = malloc(PAIRS * sizeof(*tb));
    FILE *f = fopen(csv, "w");
    if (!fb.pixels || !fa || !ta || !tb || !f) return 4;
    fputs("scene,pairs,med_a_ms,med_b_ms,delta_ms,pct,mean_a,mean_b,px_diff,cells_a,cells_b,dcells,vskips,pool,hits,sskips_a,sskips_b,lookups_a,lookups_b,cast_a,cast_b,rays\n", f);
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_lod_stats(use_stats);
    printf("bench mode: stats=%d (%s)\n", use_stats,
           use_stats ? "audit, frame inflated" : "lean, shipping-equivalent");
    for (int si = 0; si < nsc; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only, "all") && strcmp(only, sc)) continue;
        if (!preview_setup_scene(&game, sc)) return 8;
        recenter(&game);
        double ca = 0, cb = 0, cella = 0, cellb = 0, vs = 0, pool = 0, hits = 0;
        double ssa = 0, ssb = 0, lka = 0, lkb = 0, csta = 0, cstb = 0, rays = 0;
        long long pxdiff = 0;
        int total = PAIRS + WARMUP;
        for (int i = 0; i < total; ++i) {
            int meas = i >= WARMUP;
            LodStats s; unsigned long long t0, t1;
            voxel_renderer_set_vertical_skip(0);
            voxel_renderer_reset_lod_stats();
            t0 = now_ns(); voxel_renderer_draw(&fb, &game); t1 = now_ns();
            unsigned long long na = t1 > t0 ? t1 - t0 : 1;
            voxel_renderer_get_lod_stats(&s);
            if (meas) { cella += (double)s.cells[0]; ssa += (double)s.section_skips; lka += (double)s.world_lookups; csta += (double)s.ns_cast/1e6; rays += (double)s.rays; }
            memcpy(fa, fb.pixels, count*sizeof(uint32_t));
            voxel_renderer_set_vertical_skip(1);
            voxel_renderer_reset_lod_stats();
            t0 = now_ns(); voxel_renderer_draw(&fb, &game); t1 = now_ns();
            unsigned long long nb = t1 > t0 ? t1 - t0 : 1;
            voxel_renderer_get_lod_stats(&s);
            if (meas) { cellb += (double)s.cells[0]; vs += (double)s.vertical_skips; pool += (double)s.vertical_pool; hits += (double)s.vertical_hits; ssb += (double)s.section_skips; lkb += (double)s.world_lookups; cstb += (double)s.ns_cast/1e6; }
            for (size_t p = 0; p < count; ++p) if (fa[p] != fb.pixels[p]) ++pxdiff;
            if (!meas) continue;
            ta[i-WARMUP] = na; tb[i-WARMUP] = nb;
        }
        voxel_renderer_set_vertical_skip(0);
        qsort(ta, PAIRS, sizeof(*ta), cmpu64); qsort(tb, PAIRS, sizeof(*tb), cmpu64);
        double tota = 0, totb = 0; for (int i = 0; i < PAIRS; ++i) { tota += (double)ta[i]; totb += (double)tb[i]; }
        double meana = tota/PAIRS/1e6, meanb = totb/PAIRS/1e6;
        double meda = PAIRS%2 ? (double)ta[PAIRS/2]/1e6 : ((double)ta[PAIRS/2-1]+(double)ta[PAIRS/2])/2e6;
        double medb = PAIRS%2 ? (double)tb[PAIRS/2]/1e6 : ((double)tb[PAIRS/2-1]+(double)tb[PAIRS/2])/2e6;
        double delta = medb - meda, pct = meda>0?100*delta/meda:0;
        double n = (double)PAIRS;
        fprintf(f, "%s,%d,%.4f,%.4f,%.4f,%.2f,%.4f,%.4f,%lld,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.4f,%.4f,%.0f\n",
            sc, PAIRS, meda, medb, delta, pct, meana, meanb, pxdiff, cella/n, cellb/n, (cellb-cella)/n, vs/n, pool/n, hits/n, ssa/n, ssb/n, lka/n, lkb/n, csta/n, cstb/n, rays/n);
        fflush(f);
        printf("%-11s A %7.3f B %7.3f d %+7.3f (%+5.1f%%) | cells %.0f->%.0f (%+.0f) vsk %.0f | cast %.3f->%.3f | px %lld\n",
            sc, meda, medb, delta, pct, cella/n, cellb/n, (cellb-cella)/n, vs/n, csta/n, cstb/n, pxdiff);
        if (pxdiff) { fclose(f); return 1; }
    }
    fclose(f);
    free(fa); free(ta); free(tb); free(fb.pixels);
    game_free(&game); voxel_renderer_shutdown();
    puts("bench ok");
    return 0;
}
