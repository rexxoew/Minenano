/* LOD0 cast audit: decomposes one shipping frame per scene into the stages
 * the renderer already instruments, and records the counters that say where
 * the walk goes. No renderer code is changed; the cap stays ON (default), so
 * this is the shipping path.
 *
 * Each row answers: frame total | cast | cast_lod1 | shade | (cast + shade
 * vs frame â€” an excess over the frame proves two clocks cover the same
 * work, i.e. NON-ADDITIVE) plus rays, LOD0 cells, hits, lookups, skips,
 * misses. Scenes: the shared preview set plus "down" (shade-dominated:
 * every ray hits ground within a few cells).
 *
 * Usage: lod0_audit atlas [csv_out] [hud 0/1] [wateroff 0/1] [mode] [res]
 *        [scene] [resume_off 0/1] [steps] [fog] [skip]
 *
 * Modes: `audit` (single-state decomposition, default), `hudab`
 * (interleaved HUD on/off), `waterab` (interleaved water on/off), `cacheab`
 * (interleaved frame-column cache on/off), `resumeab` (water re-cast
 * continuation on/off), `skipab` (LOD0 occupancy skip on/off: what the jump
 * buys against what its per-iteration test costs — the skip's plane-crossing
 * t is a division while the plain DDA accumulates adds, so the two arms are
 * NOT bit-identical at grazing corners: measured 1 differing pixel in ~half
 * the pairs of one scene), `statsab` (counters on/off: what the measurement
 * itself costs), `indexab` (incremental block index on/off: bookkeeping only,
 * so this one is bit-identical and the run gates it) and `indexlean` (the same
 * switch with the counters off: an audit frame is inflated by its counters and
 * an adoption decision has to rest on the shipping-equivalent one). `cacheab`,
 * `resumeab`, `indexab` and `statsab` fail on any differing pixel, because all
 * four switches claim to be pixel-identical by construction.
 * `all` in the scene slot keeps the whole twelve-scene sweep, which is how a
 * preset-preserving run reaches the budget arguments in argv[9..11].
 * The A/B modes interleave because sequential runs drifted with temperature.
 * `res` overrides the 240 render resolution (a 1x1 audit run isolates the
 * truly fixed per-frame cost: sky prepare, HUD, loop prologue).
 * `hud 0` suppresses the cosmetic overlays (diagnostic: isolates the ~3 ms
 * fixed per-frame remainder); `wateroff 1` flips the primary cast into
 * water-passthrough (diagnostic: WATER ON vs WATER OFF pair measures what
 * the water surface, the re-cast and the blend really add). Both default to
 * the shipping configuration. The water scene frame is dumped as
 * <csv-dir>/lod0-water-h<h>w<w>.ppm for the OFF/ON/DIFF evidence.
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define DAY_PHASE 0.35f
#define WARMUP 10
#define FRAMES 60
#define RES 240

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    return (uint64_t)((double)count.QuadPart * 1e9 /
                      (double)frequency.QuadPart);
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull + (uint64_t)value.tv_nsec;
}
#endif

static int compare_u64(const void *a, const void *b) {
    const uint64_t left = *(const uint64_t *)a;
    const uint64_t right = *(const uint64_t *)b;
    return left < right ? -1 : left > right ? 1 : 0;
}

/* Micro-cost of the world-layer primitives the walk uses, timed on the
 * host over the resident spawn window. This separates (E) world/block
 * lookup from (C) DDA stepping: a resolve that costs X ns times the
 * resolves/frame count is either the dominant cost or it is not. */
static void micro_world_costs(Game *game) {
    world_request_window(game->world, ((int)game->x) >> 4,
                         ((int)game->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    enum { N = 1000000 };
    const int cx = ((int)game->x) >> 4, cz = ((int)game->z) >> 4;
    WorldColumnView view;
    uint8_t block = 0;
    volatile uint64_t sink = 0;

    uint64_t start = now_ns();
    for (int i = 0; i < N; ++i) {
        const int qx = cx - 2 + (i % 5), qz = cz - 2 + ((i / 5) % 5);
        if (world_resolve_column(game->world, qx, qz, &view) ==
            WORLD_ACCESS_OK)
            sink += (uint64_t)(view.blocks[0] + view.section_empty[0]);
    }
    uint64_t end = now_ns();
    printf("micro: world_resolve_column %.2f ns/op over %d calls\n",
           (double)(end - start) / (double)N, N);

    start = now_ns();
    for (int i = 0; i < N; ++i) {
        const int bx = (cx - 2) * 16 + (i % 80);
        const int bz = (cz - 2) * 16 + ((i / 80) % 80);
        if (world_get_block(game->world, bx, 64, bz, &block) ==
            WORLD_ACCESS_OK)
            sink += block;
    }
    end = now_ns();
    printf("micro: world_get_block     %.2f ns/op over %d calls\n",
           (double)(end - start) / (double)N, N);

    /* Raw indexed read, the floor of what a per-cell fetch can cost. */
    if (world_resolve_column(game->world, cx, cz, &view) == WORLD_ACCESS_OK) {
        const uint8_t *blocks = view.blocks;
        uint64_t acc = 0;
        start = now_ns();
        for (int i = 0; i < N; ++i)
            acc += blocks[(size_t)(i & 4095)];
        end = now_ns();
        sink += acc;
        printf("micro: blocks[index]       %.2f ns/op over %d calls\n",
               (double)(end - start) / (double)N, N);
    }
    if (sink == 0xdeadbeefu) printf("sink %llu\n", (unsigned long long)sink);
}

/* Per-unit cost of each mechanism the detailed walk is built from, measured
 * with the renderer's own calibration stages: busy loops of real work whose
 * setup is enforced outside the timed region by the call graph. These are host
 * nanoseconds and exist so the frame's cast time can be attributed to units
 * (steps, jumps, lookups, rays) instead of guessed at. */
static double stage_ns[VOXEL_CALIB_RENDERER_COUNT];

static void measure_stage_costs(Game *game, Fbdev *fb) {
    printf("--- per-unit stage costs (host ns/unit, setup outside the clock) ---\n");
    for (int stage = 0; stage < VOXEL_CALIB_RENDERER_COUNT; ++stage) {
        stage_ns[stage] = -1.0;
        const int chunks = stage >= VOXEL_CALIB_FRAME_LOD0 ? 8 : 60;
        (void)voxel_renderer_calibrate_prepare(stage, game, fb);
        (void)voxel_renderer_calibrate(stage, game, fb, (uint32_t[]){0});
        uint64_t units = 0, ns = 0;
        for (int c = 0; c < chunks; ++c) {
            uint32_t done = 0;
            voxel_renderer_calibrate_prepare(stage, game, fb);
            const uint64_t a = now_ns();
            const int ran = voxel_renderer_calibrate(stage, game, fb, &done);
            const uint64_t b = now_ns();
            if (!ran || done == 0) break;
            units += done;
            ns += b > a ? b - a : 0;
        }
        if (units) stage_ns[stage] = (double)ns / (double)units;
        printf("  %-18s %9.4f ns/%s\n", voxel_renderer_calibrate_name(stage),
               stage_ns[stage], voxel_renderer_calibrate_unit(stage));
    }
    /* The FRAME stages draw into the framebuffer; the caller renders after
       this, so clear it to keep the first comparison frame honest. */
    if (fb && fb->pixels) memset(fb->pixels, 0, (size_t)fb->width * fb->height * sizeof(uint32_t));
}

/* Percentile of the per-ray step histogram: indexes 0..63 are exact step
 * counts and 64 collects "64 or more", so a percentile landing there is a
 * lower bound and `capped` says so. */
static double hist_percentile(const uint64_t *hist, double q, int *capped) {
    uint64_t total = 0;
    for (int i = 0; i <= 64; ++i) total += hist[i];
    if (total == 0) {
        *capped = 0;
        return 0.0;
    }
    const uint64_t target = (uint64_t)(q * (double)total);
    uint64_t acc = 0;
    for (int i = 0; i <= 64; ++i) {
        acc += hist[i];
        if (acc > target) {
            *capped = i == 64;
            return (double)i;
        }
    }
    *capped = 1;
    return 64.0;
}

/* P6 dump of one frame next to the CSV, for the OFF/ON/DIFF evidence. */
static void dump_ppm_next_to(const char *csv_path, const char *stem, int hud,
                             int wateroff, const uint32_t *px, int w, int h) {
    char path[512];
    const char *slash = strrchr(csv_path, '/');
    const char *back = strrchr(csv_path, '\\');
    if (back && (!slash || back > slash)) slash = back;
    size_t dirlen = slash ? (size_t)(slash - csv_path) + 1 : 0;
    if (dirlen + 64 >= sizeof(path)) return;
    memcpy(path, csv_path, dirlen);
    snprintf(path + dirlen, sizeof(path) - dirlen, "%s-h%dw%d.ppm", stem,
             hud != 0, wateroff != 0);
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; ++i) {
        const uint32_t p = px[i];
        fputc((int)((p >> 16) & 0xffu), f);
        fputc((int)((p >> 8) & 0xffu), f);
        fputc((int)(p & 0xffu), f);
    }
    fclose(f);
    printf("dumped %s\n", path);
}

/* Shared by the single-state audit and the interleaved A/B diagnostics. */
static void recenter_caches(Game *game);
static const char *const audit_scenes[] = {
    "down",  "sky",   "flat", "low",   "far",    "high",
    "water", "seam",  "region", "worldgen", "border", "descending"
};
static const int audit_nscenes =
    (int)(sizeof(audit_scenes) / sizeof(audit_scenes[0]));

/* Optional single-scene filter (last argv). Sweeping all twelve scenes costs
 * minutes, and an optimization pass needs the water scene alone many times;
 * NULL keeps the full sweep, which is what the report tables are built from. */
static const char *scene_only = NULL;

/* Ray budget the run uses. The defaults are the FAR preset, which is what the
 * earlier phases measured; the short and normal render distances are what the
 * product ships by default, and a water optimization has to be gated there too
 * — the budget, not the geometry, decides what lies behind deep water under
 * those presets. `audit_skip` follows the same presets: short and normal run
 * with the empty-section skip off. */
static int audit_steps = 240;
static float audit_fog = 96.0f;
static int audit_skip = 1;

/* Interleaved A/B for the two diagnostic switches (hudab: A = HUD on,
 * B = HUD off; waterab: A = water on, B = primary-cast passthrough).
 * Sequential runs drifted with temperature (+15-20% across runs), so the
 * states alternate pair by pair like the post-fog quantification. */
#define AB_PAIRS 64
#define AB_WARMUP 6
static int run_ab(Game *game, Fbdev *fb, int ab_kind,
                  const char *csv_path) {
    const size_t count = (size_t)fb->width * (size_t)fb->height;
    uint32_t *fa = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint64_t *ta =
        (uint64_t *)malloc((size_t)AB_PAIRS * sizeof(uint64_t));
    uint64_t *tb =
        (uint64_t *)malloc((size_t)AB_PAIRS * sizeof(uint64_t));
    FILE *csv = fopen(csv_path, "w");
    if (!fa || !ta || !tb || !csv) {
        fprintf(stderr, "cannot open %s\n", csv_path);
        free(fa);
        free(ta);
        free(tb);
        if (csv) fclose(csv);
        return 5;
    }
    fputs("scene,pairs,med_a_ms,med_b_ms,p95_a_ms,p95_b_ms,mean_a_ms,"
          "mean_b_ms,delta_ms,pct,rays_a,rays_b,cells0_a,cells0_b,"
          "cells1_a,cells1_b,cap_a,cap_b,px_diff,skips_lod0_a,skips_lod0_b,"
          "lookups_a,lookups_b,cast_a_ms,cast_b_ms,water_px_a,water_px_b,"
          "wrecast_a,wrecast_b,wprefix_a,wprefix_b,winside_a,winside_b,"
          "wbehind_a,wbehind_b,wbacksky_a,wbacksky_b,wnear_a,wnear_b,"
          "wblock_a_ms,wblock_b_ms\n",
          csv);

    for (int si = 0; si < audit_nscenes; ++si) {
        const char *scene = audit_scenes[si];
        if (scene_only && strcmp(scene_only, scene) != 0) continue;
        if (preview_setup_scene(game, scene) <= 0) {
            fprintf(stderr, "scene '%s' could not be set up\n", scene);
            fclose(csv);
            free(fa);
            free(ta);
            free(tb);
            return 8;
        }
        recenter_caches(game);
        voxel_renderer_set_ray_budget(audit_steps, audit_fog, audit_fog);
        voxel_renderer_set_section_skip(audit_skip);
        voxel_renderer_set_lod1_section_skip(1);
        voxel_renderer_set_lod_enabled(1);
        /* The counters are what inflate an audit frame, and the decision that
           an optimization is worth keeping has to rest on the shipping-
           equivalent frame, so mode 7 runs the same index switch with them
           off (the walk counters then read 0 by construction, in both arms). */
        voxel_renderer_set_lod_stats(ab_kind == 7 ? 0 : 1);

        double rays_a = 0.0, rays_b = 0.0, c0a = 0.0, c0b = 0.0, c1a = 0.0,
               c1b = 0.0, sa = 0.0, sb = 0.0;
        /* LOD0 occupancy jumps and world lookups, split per arm: the quantities
           a skip A/B is supposed to move, recorded next to the frame time so
           "fewer steps" and "faster" can be checked against each other. */
        double ska = 0.0, skb = 0.0, lka = 0.0, lkb = 0.0;
        /* The cast stage clock rides the counters, so its two columns are
           only meaningful when the counters are on; they are here for the
           mandatory per-scene table, next to the frame time that decides. */
        double csta = 0.0, cstb = 0.0;
        /* Water decomposition per arm (FASE water transparency): pixels,
           re-cast cells split into prefix (pre-surface, resume removes),
           inside-water and behind-water (post-surface), back-sky misses,
           and the water-block wall time (inclusive: also inside ns_cast and
           overlapping ns_shade — never sum the three). */
        double wpa = 0.0, wpb = 0.0, wrca = 0.0, wrcb = 0.0;
        double wrpa = 0.0, wrpb = 0.0, wina = 0.0, winb = 0.0;
        double wba = 0.0, wbb = 0.0, wska = 0.0, wskb = 0.0;
        double wna = 0.0, wnb = 0.0, wrnsa = 0.0, wrnsb = 0.0;
        long px_diff = 0;
        const int total = AB_PAIRS + AB_WARMUP;
        for (int i = 0; i < total; ++i) {
            const int measured = i >= AB_WARMUP;
            LodStats stats;
            uint64_t start, end;

            if (ab_kind == 1) voxel_renderer_set_water_passthrough(0);
            else if (ab_kind == 2) voxel_renderer_set_frame_column_cache(1);
            else if (ab_kind == 3) voxel_renderer_set_water_resume(1);
            else if (ab_kind == 4) voxel_renderer_set_section_skip(1);
            else if (ab_kind == 5) voxel_renderer_set_lod_stats(1);
            else if (ab_kind == 6 || ab_kind == 7)
                voxel_renderer_set_index_incremental(1);
            else voxel_renderer_set_hud_enabled(1);
            voxel_renderer_reset_lod_stats();
            start = now_ns();
            voxel_renderer_draw(fb, game);
            end = now_ns();
            const uint64_t na = end > start ? end - start : 1;
            voxel_renderer_get_lod_stats(&stats);
            if (measured) {
                rays_a += (double)stats.rays;
                c0a += (double)stats.cells[0];
                c1a += (double)stats.cells[1];
                sa += (double)stats.lod1_cap_stops;
                ska += (double)(stats.section_skips - stats.section_skips_lod1);
                lka += (double)stats.world_lookups;
                csta += (double)stats.ns_cast / 1e6;
                wpa += (double)stats.water_pixels;
                wrca += (double)stats.water_recast_cells;
                wrpa += (double)stats.water_recast_prefix_cells;
                wina += (double)stats.water_recast_inside_cells;
                wba += (double)stats.water_recast_behind_cells;
                wska += (double)stats.water_back_sky;
                wna += (double)stats.water_back_near;
                wrnsa += (double)stats.ns_water_recast / 1e6;
            }
            memcpy(fa, fb->pixels, count * sizeof(uint32_t));

            if (ab_kind == 1) voxel_renderer_set_water_passthrough(1);
            else if (ab_kind == 2) voxel_renderer_set_frame_column_cache(0);
            else if (ab_kind == 3) voxel_renderer_set_water_resume(0);
            else if (ab_kind == 4) voxel_renderer_set_section_skip(0);
            else if (ab_kind == 5) voxel_renderer_set_lod_stats(0);
            else if (ab_kind == 6 || ab_kind == 7)
                voxel_renderer_set_index_incremental(0);
            else voxel_renderer_set_hud_enabled(0);
            voxel_renderer_reset_lod_stats();
            start = now_ns();
            voxel_renderer_draw(fb, game);
            end = now_ns();
            const uint64_t nb = end > start ? end - start : 1;
            voxel_renderer_get_lod_stats(&stats);
            if (measured) {
                rays_b += (double)stats.rays;
                c0b += (double)stats.cells[0];
                c1b += (double)stats.cells[1];
                sb += (double)stats.lod1_cap_stops;
                skb += (double)(stats.section_skips - stats.section_skips_lod1);
                lkb += (double)stats.world_lookups;
                cstb += (double)stats.ns_cast / 1e6;
                wpb += (double)stats.water_pixels;
                wrcb += (double)stats.water_recast_cells;
                wrpb += (double)stats.water_recast_prefix_cells;
                winb += (double)stats.water_recast_inside_cells;
                wbb += (double)stats.water_recast_behind_cells;
                wskb += (double)stats.water_back_sky;
                wnb += (double)stats.water_back_near;
                wrnsb += (double)stats.ns_water_recast / 1e6;
            }
            for (size_t p = 0; p < count; ++p)
                if (fa[p] != fb->pixels[p]) ++px_diff;

            if (!measured) continue;
            ta[i - AB_WARMUP] = na;
            tb[i - AB_WARMUP] = nb;
        }
        voxel_renderer_set_lod_stats(0);

        qsort(ta, (size_t)AB_PAIRS, sizeof(uint64_t), compare_u64);
        qsort(tb, (size_t)AB_PAIRS, sizeof(uint64_t), compare_u64);
        double tota = 0.0, totb = 0.0;
        for (int i = 0; i < AB_PAIRS; ++i) {
            tota += (double)ta[i];
            totb += (double)tb[i];
        }
        const double meana = tota / (double)AB_PAIRS / 1e6;
        const double meanb = totb / (double)AB_PAIRS / 1e6;
        const double meda = AB_PAIRS % 2
            ? (double)ta[AB_PAIRS / 2] / 1e6
            : ((double)ta[AB_PAIRS / 2 - 1] +
               (double)ta[AB_PAIRS / 2]) / 2e6;
        const double medb = AB_PAIRS % 2
            ? (double)tb[AB_PAIRS / 2] / 1e6
            : ((double)tb[AB_PAIRS / 2 - 1] +
               (double)tb[AB_PAIRS / 2]) / 2e6;
        const int p95i = (int)((double)(AB_PAIRS - 1) * 0.95 + 0.5);
        const double p95a = (double)ta[p95i] / 1e6;
        const double p95b = (double)tb[p95i] / 1e6;
        const double delta = meda - medb;
        const double pct = meda > 0.0 ? 100.0 * delta / meda : 0.0;
        const double n = (double)AB_PAIRS;
        fprintf(csv,
                "%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.0f,%.0f,"
                "%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%ld,%.0f,%.0f,%.0f,%.0f,"
                "%.4f,%.4f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,"
                "%.0f,%.0f,%.0f,%.0f,%.4f,%.4f\n",
                scene, AB_PAIRS, meda, medb, p95a, p95b, meana, meanb,
                delta, pct, rays_a / n, rays_b / n, c0a / n, c0b / n,
                c1a / n, c1b / n, sa / n, sb / n, px_diff, ska / n, skb / n,
                lka / n, lkb / n, csta / n, cstb / n, wpa / n, wpb / n,
                wrca / n, wrcb / n, wrpa / n, wrpb / n, wina / n, winb / n,
                wba / n, wbb / n, wska / n, wskb / n, wna / n, wnb / n,
                wrnsa / n, wrnsb / n);
        fflush(csv);
        printf("%-11s A %7.3f B %7.3f delta %+7.3f ms (%+6.1f%%) | rays "
               "%.0f -> %.0f | cells0 %.0f -> %.0f | skips0 %.0f -> %.0f | "
               "cast %.3f -> %.3f | px diff %ld\n",
               scene, meda, medb, delta, pct, rays_a / n, rays_b / n,
               c0a / n, c0b / n, ska / n, skb / n, csta / n, cstb / n,
               px_diff);
        printf("            water px %.0f -> %.0f | recast %.0f -> %.0f "
               "(prefix %.0f -> %.0f, inside %.0f -> %.0f, behind %.0f -> "
               "%.0f) | backsky %.0f -> %.0f near %.0f -> %.0f | waterblk "
               "%.3f -> %.3f ms\n",
               wpa / n, wpb / n, wrca / n, wrcb / n, wrpa / n, wrpb / n,
               wina / n, winb / n, wba / n, wbb / n, wska / n, wskb / n,
               wna / n, wnb / n, wrnsa / n, wrnsb / n);
        if (strcmp(scene, "water") == 0 && ab_kind != 2) {
            /* Both frames for the OFF/ON/DIFF evidence (B is still in the
               framebuffer; A was copied before the B draw). The cache A/B
               must be pixel-identical, so it dumps nothing on success. The
               resume A/B is the image gate for the water optimization, so
               its pair is the BEFORE/AFTER evidence. */
            const char *const stem_a =
                ab_kind == 1 ? "lod0-water-ab-a"
                             : ab_kind == 3 ? "lod0-water-resume-on"
                                            : ab_kind == 4 ? "lod0-skipab-a"
                                                           : ab_kind == 6 || ab_kind == 7
                                                                 ? "lod0-index-ab-a"
                                                                 : "lod0-hud-ab-a";
            const char *const stem_b =
                ab_kind == 1 ? "lod0-water-ab-b"
                             : ab_kind == 3 ? "lod0-water-resume-off"
                                            : ab_kind == 4 ? "lod0-skipab-b"
                                                           : ab_kind == 6 || ab_kind == 7
                                                                 ? "lod0-index-ab-b"
                                                                 : "lod0-hud-ab-b";
            /* The filename suffix names the arm's settings, so the two arms of
               the water A/B are labelled water-on and water-off, while both
               arms of the resume A/B run the shipping configuration. */
            dump_ppm_next_to(csv_path, stem_a, 1, 0, fa, fb->width,
                             fb->height);
            dump_ppm_next_to(csv_path, stem_b, ab_kind >= 3 ? 1 : 0,
                             ab_kind >= 3 ? 0 : 1, fb->pixels, fb->width,
                             fb->height);
        }
        if (px_diff != 0 && ab_kind >= 2) {
            const char *const what =
                ab_kind == 2 ? "frame-column cache"
                             : ab_kind == 3 ? "water re-cast continuation"
                                            : ab_kind == 4
                                                  ? "empty-section skip"
                                                  : ab_kind == 6 || ab_kind == 7
                                                        ? "the incremental index"
                                                        : "the counters";
            const char *const fail_stem =
                ab_kind == 2 ? "lod0-cache-fail"
                             : ab_kind == 3 ? "lod0-resume-fail"
                                            : ab_kind == 4 ? "lod0-skip-fail"
                                                           : ab_kind == 6 || ab_kind == 7
                                                                 ? "lod0-index-fail"
                                                                 : "lod0-stats-fail";
            fprintf(stderr, "FAIL %s: %s changed %ld pixels\n", scene, what,
                    px_diff);
            {
                char path_a[128];
                char path_b[128];
                snprintf(path_a, sizeof(path_a), "%s-a", fail_stem);
                snprintf(path_b, sizeof(path_b), "%s-b", fail_stem);
                dump_ppm_next_to(csv_path, path_a, 1, 0, fa, fb->width,
                                 fb->height);
                dump_ppm_next_to(csv_path, path_b, 0, 1, fb->pixels, fb->width,
                                 fb->height);
            }
            fclose(csv);
            free(fa);
            free(ta);
            free(tb);
            return 1;
        }
    }
    /* Back to shipping whatever was measured. */
    voxel_renderer_set_hud_enabled(1);
    voxel_renderer_set_water_passthrough(0);
    voxel_renderer_set_frame_column_cache(1);
    voxel_renderer_set_index_incremental(1);
    fclose(csv);
    free(fa);
    free(ta);
    free(tb);
    return 0;
}

static void recenter_caches(Game *game) {
    world_request_window(game->world, ((int)game->x) >> 4,
                         ((int)game->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod) {
        lod_request_window(game->lod, (int)game->x, (int)game->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
    }
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 12) return 2;
    const char *csv_path = argc > 2 ? argv[2] : "lod0-audit.csv";
    const int hud = argc > 3 ? atoi(argv[3]) : 1;
    const int wateroff = argc > 4 ? atoi(argv[4]) : 0;
    const char *mode = argc > 5 ? argv[5] : "audit";
    /* 'all' means the full sweep with a custom budget: the preset-preserving
       runs (SHORT/NORMAL) need argv[9..11], which cannot be reached without
       filling argv[7], and re-initialising the world once per scene would
       make a twelve-scene preset sweep needlessly slow. */
    scene_only = argc > 7 && strcmp(argv[7], "all") != 0 ? argv[7] : NULL;
    /* Single-state arm for the re-cast continuation: 0 keeps the shipping
       path (the re-cast resumes at the water surface), 1 restores the walk
       from the camera origin. Same binary, same counters, so the two audit
       rows differ only by the switch. The A/B modes set it per arm. */
    const int resume_off = argc > 8 ? atoi(argv[8]) : 0;
    if (argc > 9 && atoi(argv[9]) > 0) audit_steps = atoi(argv[9]);
    if (argc > 10 && strtof(argv[10], NULL) > 0.0f)
        audit_fog = strtof(argv[10], NULL);
    if (argc > 11 && atoi(argv[11]) >= 0) audit_skip = atoi(argv[11]) != 0;
    printf("budget: steps=%d fog=%.1f skip=%d\n", audit_steps, (double)audit_fog,
           audit_skip);
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }

    static const char *const scenes[] = {
        "down",  "sky",   "flat", "low",   "far",    "high",
        "water", "seam",  "region", "worldgen", "border", "descending"
    };
    const int nscenes = (int)(sizeof(scenes) / sizeof(scenes[0]));

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = DAY_PHASE;
    game.settings.render_dist = 2;

    /* Diagnostic switches; both default to the shipping configuration. */
    voxel_renderer_set_hud_enabled(hud != 0);
    voxel_renderer_set_water_passthrough(wateroff != 0);
    voxel_renderer_set_water_resume(resume_off == 0);
    printf("config: hud=%d wateroff=%d resume=%d\n", hud != 0, wateroff != 0,
           resume_off == 0);

    micro_world_costs(&game);

    const int res = argc > 6 ? atoi(argv[6]) : RES;
    if (res < 1 || res > RES) return 2;
    voxel_renderer_set_size(res, res);
    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    const size_t count = (size_t)fb.width * (size_t)fb.height;
    fb.pixels = (uint32_t *)calloc(count, sizeof(uint32_t));
    if (!fb.pixels) {
        game_free(&game);
        return 5;
    }
    /* The calibration stages (including the whole-frame ones) must run under
       the budget this audit is going to measure, not under a default that no
       scene will use. */
    voxel_renderer_set_ray_budget(audit_steps, audit_fog, audit_fog);
    voxel_renderer_set_section_skip(audit_skip);
    measure_stage_costs(&game, &fb);

    if (strcmp(mode, "hudab") == 0 || strcmp(mode, "waterab") == 0 ||
        strcmp(mode, "cacheab") == 0 || strcmp(mode, "resumeab") == 0 ||
        strcmp(mode, "skipab") == 0 || strcmp(mode, "statsab") == 0 ||
        strcmp(mode, "indexab") == 0 || strcmp(mode, "indexlean") == 0) {
        const int ab_kind = strcmp(mode, "waterab") == 0
            ? 1
            : strcmp(mode, "cacheab") == 0
                  ? 2
                  : strcmp(mode, "resumeab") == 0
                        ? 3
                        : strcmp(mode, "skipab") == 0
                              ? 4
                              : strcmp(mode, "statsab") == 0
                                    ? 5
                                    : strcmp(mode, "indexab") == 0
                                          ? 6
                                          : strcmp(mode, "indexlean") == 0 ? 7 : 0;
        printf("ab mode: %s\n", mode);
        const int rc = run_ab(&game, &fb, ab_kind, csv_path);
        free(fb.pixels);
        game_free(&game);
        voxel_renderer_shutdown();
        return rc;
    }
    if (strcmp(mode, "audit") != 0) {
        fprintf(stderr,
                "unknown mode '%s' (audit, hudab, waterab, cacheab, "
                "resumeab, skipab, statsab)\n",
                mode);
        free(fb.pixels);
        game_free(&game);
        return 2;
    }

    FILE *csv = fopen(csv_path, "w");
    if (!csv) {
        fprintf(stderr, "cannot write %s\n", csv_path);
        free(fb.pixels);
        game_free(&game);
        return 5;
    }
    fputs("scene,frames,median_ms,p95_ms,mean_ms,cast_ms,cast_lod1_ms,"
          "shade_ms,additive_sum_ms,rays,cells_lod0,cells_lod1,lod1_rays,"
          "lod0_hits,lod1_hits,world_lookups,lod_lookups,section_skips,"
          "miss_init,miss_world,miss_budget,miss_lod1,cap_stops,"
          "fog_steps_up,fog_steps_down,cutout_tests,water_pixels,"
          "water_recast_cells,water_recast_prefix_cells,water_recast_skips,"
          "water_back_sky,ns_water_recast,water_recast_empty_cells,"
          "water_back_near,water_back_deep,skips_lod0,skips_lod1,skip_pool,"
          "skip_empty_pool,steps_mean,steps_p50,steps_p90,steps_p99,"
          "steps_max,cast_lod0_ms,model_lod0_ms,cells_air,cells_water,"
          "cells_solid\n",
          csv);

    uint64_t *samples = (uint64_t *)malloc((size_t)FRAMES * sizeof(uint64_t));
    if (!samples) {
        fclose(csv);
        free(fb.pixels);
        game_free(&game);
        return 5;
    }

    for (int si = 0; si < nscenes; ++si) {
        const char *scene = scenes[si];
        if (scene_only && strcmp(scene_only, scene) != 0) continue;
        if (preview_setup_scene(&game, scene) <= 0) {
            fprintf(stderr, "scene '%s' could not be set up\n", scene);
            fclose(csv);
            free(samples);
            free(fb.pixels);
            game_free(&game);
            return 8;
        }
        recenter_caches(&game);

        voxel_renderer_set_ray_budget(audit_steps, audit_fog, audit_fog);
        voxel_renderer_set_section_skip(audit_skip);
        voxel_renderer_set_lod1_section_skip(1);
        voxel_renderer_set_lod_enabled(1);
        voxel_renderer_set_lod_stats(1);

        for (int i = 0; i < WARMUP; ++i) voxel_renderer_draw(&fb, &game);

        double rays = 0.0, c0 = 0.0, c1 = 0.0, lod1r = 0.0, h0 = 0.0, cut = 0.0,
               h1 = 0.0, wl = 0.0, ll = 0.0, sk = 0.0, mi = 0.0, mw = 0.0,
               mb = 0.0, ml = 0.0, cs = 0.0, csl = 0.0, sh = 0.0,
               stops = 0.0, up = 0.0, down = 0.0;
        double wp = 0.0, wrc = 0.0, wrp = 0.0, wrs = 0.0, wbs = 0.0,
               wrns = 0.0, wrec = 0.0, wbn = 0.0, wbd = 0.0;
        double skl1 = 0.0, skpool = 0.0, skempty = 0.0;
        double cair = 0.0, cwater = 0.0, csolid = 0.0;
        uint64_t hist[65] = {0};
        uint32_t steps_max_seen = 0;
        for (int i = 0; i < FRAMES; ++i) {
            voxel_renderer_reset_lod_stats();
            const uint64_t start = now_ns();
            voxel_renderer_draw(&fb, &game);
            const uint64_t end = now_ns();
            samples[i] = end > start ? end - start : 1;
            LodStats s;
            voxel_renderer_get_lod_stats(&s);
            rays += (double)s.rays;
            c0 += (double)s.cells[0];
            c1 += (double)s.cells[1];
            lod1r += (double)s.lod1_rays;
            h0 += (double)s.lod0_hit_pixels;
            h1 += (double)s.lod1_hit_pixels;
            wl += (double)s.world_lookups;
            ll += (double)s.lod_lookups;
            sk += (double)s.section_skips;
            mi += (double)s.miss_init;
            mw += (double)s.miss_world;
            mb += (double)s.miss_budget;
            ml += (double)s.miss_lod1;
            cs += (double)s.ns_cast;
            csl += (double)s.ns_cast_lod1;
            sh += (double)s.ns_shade;
            stops += (double)s.lod1_cap_stops;
            cut += (double)s.lod0_cutout_tests;
            up += (double)s.lod1_fog_steps_up;
            down += (double)s.lod1_fog_steps_down;
            wp += (double)s.water_pixels;
            wrc += (double)s.water_recast_cells;
            wrp += (double)s.water_recast_prefix_cells;
            wrs += (double)s.water_recast_skips;
            wbs += (double)s.water_back_sky;
            wrns += (double)s.ns_water_recast;
            wrec += (double)s.water_recast_empty_cells;
            wbn += (double)s.water_back_near;
            wbd += (double)s.water_back_deep;
            skl1 += (double)s.section_skips_lod1;
            skpool += (double)s.skip_pool;
            skempty += (double)s.skip_empty_pool;
            cair += (double)s.lod0_cells_air;
            cwater += (double)s.lod0_cells_water;
            csolid += (double)s.lod0_cells_solid;
            for (int b = 0; b < 65; ++b) hist[b] += (uint64_t)s.ray_steps_hist[b];
            if (s.ray_steps_max > steps_max_seen)
                steps_max_seen = s.ray_steps_max;
        }
        voxel_renderer_set_lod_stats(0);

        const double n = (double)FRAMES;
        qsort(samples, (size_t)FRAMES, sizeof(uint64_t), compare_u64);
        double total = 0.0;
        for (int i = 0; i < FRAMES; ++i) total += (double)samples[i];
        const double mean = total / n / 1e6;
        const double median = FRAMES % 2
            ? (double)samples[FRAMES / 2] / 1e6
            : ((double)samples[FRAMES / 2 - 1] +
               (double)samples[FRAMES / 2]) / 2e6;
        const double p95 =
            (double)samples[(int)((double)(FRAMES - 1) * 0.95 + 0.5)] / 1e6;
        const double cast_ms = cs / n / 1e6, lod1_ms = csl / n / 1e6,
                     shade_ms = sh / n / 1e6;

        fprintf(csv,
                "%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.0f,%.0f,%.0f,"
                "%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,"
                "%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.4f,"
                "%.0f,%.0f,%.0f,",
                scene, FRAMES, median, p95, mean, cast_ms, lod1_ms, shade_ms,
                cast_ms + shade_ms, rays / n, c0 / n, c1 / n, lod1r / n,
                h0 / n, h1 / n, wl / n, ll / n, sk / n, mi / n, mw / n,
                mb / n, ml / n, stops / n, up / n, down / n, cut / n,
                wp / n, wrc / n, wrp / n, wrs / n, wbs / n, wrns / n / 1e6,
                wrec / n, wbn / n, wbd / n);
        fflush(csv);
        printf("%-11s frame med %7.3f p95 %7.3f | cast %7.3f (lod1 %6.3f) "
               "shade %7.3f | cast+shade %7.3f %s | rays %.0f cells0 %.0f "
               "hits L0/L1 %.0f/%.0f skips %.0f\n",
               scene, median, p95, cast_ms, lod1_ms, shade_ms,
               cast_ms + shade_ms,
               cast_ms + shade_ms > median ? "OVERLAP" : "additive?",
               rays / n, c0 / n, h0 / n, h1 / n, sk / n);
        if (wp > 0.0)
            printf("            water px %.0f cells-in-recast %.0f (prefix "
                   "%.0f) skips %.0f (empty pool %.0f) backsky %.0f near "
                   "%.0f deep %.0f | water block %7.3f ms\n",
                   wp / n, wrc / n, wrp / n, wrs / n, wrec / n, wbs / n,
                   wbn / n, wbd / n, wrns / n / 1e6);
        /* Steps per ray: mean from the counters, percentiles from the exact
           histogram, and the frame's cast time attributed to units with the
           measured per-unit costs (the residual is per-ray setup, hit
           handling and loop overhead). */
        const double steps_mean = rays > 0.0 ? c0 / rays : 0.0;
        int cap50 = 0, cap90 = 0, cap99 = 0;
        const double p50 = hist_percentile(hist, 0.50, &cap50);
        const double p90 = hist_percentile(hist, 0.90, &cap90);
        const double p99 = hist_percentile(hist, 0.99, &cap99);
        /* Per-frame quantities: the accumulators above are sums over FRAMES
           counting frames, and mixing the two is how a model ends up 60x
           larger than the frame it is supposed to explain. */
        const double c0f = c0 / n, skl0f = (sk - skl1) / n;
        const double cast_lod0_ms = cast_ms - lod1_ms;
        const double model_lod0_ms =
            (c0f * stage_ns[VOXEL_CALIB_DDA] +
             skl0f * stage_ns[VOXEL_CALIB_SECTION_SKIP]) / 1e6;
        printf("            steps/ray %6.2f | p50 %3.0f%s p90 %3.0f%s p99 %3.0f%s "
               "max %u | jumps0 %.0f (pool %.0f, empty %.0f) | lookups %.0f\n",
               steps_mean, p50, cap50 ? "+" : "", p90, cap90 ? "+" : "", p99,
               cap99 ? "+" : "", steps_max_seen, skl0f, skpool / n, skempty / n,
               wl / n);
        printf("            cells: air %.0f water %.0f solid %.0f (%.0f%% air)\n",
               cair / n, cwater / n, csolid / n,
               c0f > 0.0 ? 100.0 * (cair / n) / c0f : 0.0);
        printf("            LOD0 cast %7.3f ms | model steps+jumps %7.3f ms "
               "(steps %.3f + jumps %.3f) | unattributed %+7.3f ms\n",
               cast_lod0_ms, model_lod0_ms,
               c0f * stage_ns[VOXEL_CALIB_DDA] / 1e6,
               skl0f * stage_ns[VOXEL_CALIB_SECTION_SKIP] / 1e6,
               cast_lod0_ms - model_lod0_ms);
        fprintf(csv,
                "%.0f,%.0f,%.0f,%.0f,%.4f,%.2f,%.2f,%.2f,%u,%.4f,%.4f,"
                "%.0f,%.0f,%.0f\n",
                skl0f, skl1 / n, skpool / n, skempty / n, steps_mean, p50, p90,
                p99, steps_max_seen, cast_lod0_ms, model_lod0_ms, cair / n,
                cwater / n, csolid / n);
        if (strcmp(scene, "water") == 0)
            dump_ppm_next_to(csv_path,
                             resume_off ? "lod0-water-resume-off"
                                        : "lod0-water-resume-on",
                             hud, wateroff, fb.pixels, fb.width, fb.height);
    }

    free(samples);
    free(fb.pixels);
    fclose(csv);
    game_free(&game);
    voxel_renderer_shutdown();
    return 0;
}
