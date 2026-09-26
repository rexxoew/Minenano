/* Coarse feature A/B (release-profile phase, measurement only). Lean:
 * stats OFF, 64 interleaved pairs, FAR pinned unless the feature is the
 * preset itself. One feature toggled per run; everything else shipping.
 * features: skip | entry | water | lod
 *   skip:  section skip 1 vs 0 (known rasante 1px possible: reported, no fail)
 *   entry: section-entry 1 vs 0 (must be 0px: fail otherwise)
 *   water: normal vs primary-passthrough (different question by design:
 *          reported, no fail)
 *   lod:   LOD1 on vs off (different horizon by design: reported, no fail)
 * Usage: feature_gross_ab atlas csv res scene feature */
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
#define PAIRS 64
#define WARMUP 6
int main(int argc, char **argv) {
    if (argc < 6) return 2;
    const char *csv = argv[2];
    const int res = atoi(argv[3]);
    const char *only = argv[4];
    const char *feat = argv[5];
    int is_skip = strcmp(feat, "skip") == 0;
    int is_entry = strcmp(feat, "entry") == 0;
    int is_water = strcmp(feat, "water") == 0;
    int is_lod = strcmp(feat, "lod") == 0;
    if (!is_skip && !is_entry && !is_water && !is_lod) return 2;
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
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);
    voxel_renderer_set_lod_stats(0);
    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    size_t count = (size_t)fb.width * fb.height;
    fb.pixels = (uint32_t *)calloc(count, sizeof(uint32_t));
    uint32_t *fa = (uint32_t *)malloc(count * sizeof(uint32_t));
    unsigned long long *ta = malloc(PAIRS * sizeof(*ta));
    unsigned long long *tb = malloc(PAIRS * sizeof(*tb));
    FILE *f = fopen(csv, "w");
    if (!fb.pixels || !fa || !ta || !tb || !f) return 4;
    fputs("scene,feature,pairs,med_a,med_b,delta,pct,mean_a,mean_b,p95_a,p95_b,min_a,min_b,max_a,max_b,sd_a,sd_b,px\n", f);
    for (int si = 0; si < 12; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only, "all") != 0 && strcmp(only, sc) != 0) continue;
        if (!preview_setup_scene(&game, sc)) return 8;
        recenter(&game);
        long long pxd = 0;
        for (int i = 0; i < PAIRS + WARMUP; ++i) {
            int m = i >= WARMUP;
            unsigned long long t0, t1, na, nb;
            if (is_skip) voxel_renderer_set_section_skip(1);
            else if (is_entry) voxel_renderer_set_section_entry_vertical(1);
            else if (is_water) voxel_renderer_set_water_passthrough(0);
            else voxel_renderer_set_lod_enabled(1);
            t0 = now_ns();
            voxel_renderer_draw(&fb, &game);
            t1 = now_ns();
            na = t1 > t0 ? t1 - t0 : 1;
            memcpy(fa, fb.pixels, count * sizeof(uint32_t));
            if (is_skip) voxel_renderer_set_section_skip(0);
            else if (is_entry) voxel_renderer_set_section_entry_vertical(0);
            else if (is_water) voxel_renderer_set_water_passthrough(1);
            else voxel_renderer_set_lod_enabled(0);
            t0 = now_ns();
            voxel_renderer_draw(&fb, &game);
            t1 = now_ns();
            nb = t1 > t0 ? t1 - t0 : 1;
            for (size_t p = 0; p < count; ++p)
                if (fa[p] != fb.pixels[p]) ++pxd;
            if (!m) continue;
            ta[i - WARMUP] = na;
            tb[i - WARMUP] = nb;
        }
        if (is_skip) voxel_renderer_set_section_skip(1);
        else if (is_entry) voxel_renderer_set_section_entry_vertical(1);
        else if (is_water) voxel_renderer_set_water_passthrough(0);
        else voxel_renderer_set_lod_enabled(1);
        qsort(ta, PAIRS, sizeof(*ta), cmpu64);
        qsort(tb, PAIRS, sizeof(*tb), cmpu64);
        double sa = 0, sb = 0;
        for (int i = 0; i < PAIRS; ++i) {
            sa += (double)ta[i];
            sb += (double)tb[i];
        }
        double meana = sa / (double)PAIRS / 1e6;
        double meanb = sb / (double)PAIRS / 1e6;
        double meda = (double)ta[PAIRS / 2] / 1e6;
        double medb = (double)tb[PAIRS / 2] / 1e6;
        int p95i = (int)((double)(PAIRS - 1) * 0.95 + 0.5);
        double p95a = (double)ta[p95i] / 1e6, p95b = (double)tb[p95i] / 1e6;
        double mina = (double)ta[0] / 1e6, minb = (double)tb[0] / 1e6;
        double maxa = (double)ta[PAIRS - 1] / 1e6,
               maxb = (double)tb[PAIRS - 1] / 1e6, va = 0, vb = 0;
        for (int i = 0; i < PAIRS; ++i) {
            double da = (double)ta[i] / 1e6 - meana, db = (double)tb[i] / 1e6 - meanb;
            va += da * da;
            vb += db * db;
        }
        va = sqrt(va / (double)PAIRS);
        vb = sqrt(vb / (double)PAIRS);
        /* A = shipping state (feature ON, except water where A = normal);
           B = feature off/passthrough. delta = B - A. */
        double d = medb - meda, pct = meda > 0.0 ? 100.0 * d / meda : 0.0;
        fprintf(f, "%s,%s,%d,%.4f,%.4f,%.4f,%.2f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%lld\n",
                sc, feat, PAIRS, meda, medb, d, pct, meana, meanb, p95a, p95b,
                mina, minb, maxa, maxb, va, vb, pxd);
        printf("%-11s A %7.3f B %7.3f d %+7.3f (%+5.1f%%) px %lld\n",
               sc, meda, medb, d, pct, pxd);
        if (is_entry && pxd) {
            fclose(f);
            return 1;
        }
    }
    fclose(f);
    free(fa);
    free(ta);
    free(tb);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    puts("gross ok");
    return 0;
}
