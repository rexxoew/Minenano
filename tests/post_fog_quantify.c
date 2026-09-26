/* Quantifies what `lod1_post_fog_cap_enabled = 1` saves in the shipping
 * path. Nothing here changes the renderer: cap off (A) and cap on (B) are
 * interleaved pair by pair â€” A B A B ... â€” under identical configuration
 * (seed, pose, day phase, ray budget, fog, skip, LOD), so host clock drift
 * cancels out of the difference instead of being averaged into it.
 *
 * For every (resolution, scene) block the tool records:
 *   - per-pair frame times for both states -> mean/median/p95/min/max;
 *   - per-frame stage counters from LodStats (LOD0/LOD1 cells, probes,
 *     section skips, cast/cast_lod1/shade ns, cap stops) summed over the
 *     measured pairs;
 *   - an identity check: the ON frame is compared pixel by pixel against
 *     the OFF frame of the same pair, at every resolution. A non-zero
 *     difference anywhere fails the run â€” the benchmark must measure the
 *     same picture that was visually validated.
 *
 * Usage: post_fog_quantify atlas [pairs] [csv_out]
 *        pairs: measured A/B pairs per block, 10..200 (default 60).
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
#define WARMUP_PAIRS 6
#define MAX_PAIRS 200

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

typedef struct {
    double mean;
    double median;
    double p95;
    double min;
    double max;
} Summary;

static Summary summarize(const uint64_t *samples, int count) {
    uint64_t *sorted = (uint64_t *)malloc((size_t)count * sizeof(uint64_t));
    Summary out;
    memset(&out, 0, sizeof(out));
    if (!sorted) return out;
    memcpy(sorted, samples, (size_t)count * sizeof(uint64_t));
    qsort(sorted, (size_t)count, sizeof(uint64_t), compare_u64);
    double total = 0.0;
    for (int i = 0; i < count; ++i) total += (double)samples[i];
    out.mean = total / (double)count / 1e6;
    out.min = (double)sorted[0] / 1e6;
    out.max = (double)sorted[count - 1] / 1e6;
    out.median = count % 2
        ? (double)sorted[count / 2] / 1e6
        : ((double)sorted[count / 2 - 1] + (double)sorted[count / 2]) / 2e6;
    {
        const int idx = (int)((double)(count - 1) * 0.95 + 0.5);
        out.p95 = (double)sorted[idx] / 1e6;
    }
    free(sorted);
    return out;
}

/* Same recentring tests/lod_benchmark.c does, so both caches are warm and
   centred on the camera before anything is timed. */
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

/* Sum of per-frame counter means for one state of a block. */
typedef struct {
    double cells_lod0, cells_lod1, probes, skips, rays;
    double ns_cast, ns_cast_lod1, ns_shade;
    double cap_stops, fog_steps_up, fog_steps_down;
} CounterMean;

static void accumulate(CounterMean *acc, const LodStats *s) {
    acc->cells_lod0 += (double)s->cells[0];
    acc->cells_lod1 += (double)s->cells[1];
    acc->probes += (double)s->lod_lookups;
    acc->skips += (double)s->section_skips;
    acc->rays += (double)s->rays;
    acc->ns_cast += (double)s->ns_cast;
    acc->ns_cast_lod1 += (double)s->ns_cast_lod1;
    acc->ns_shade += (double)s->ns_shade;
    acc->cap_stops += (double)s->lod1_cap_stops;
    acc->fog_steps_up += (double)s->lod1_fog_steps_up;
    acc->fog_steps_down += (double)s->lod1_fog_steps_down;
}

/* Turns the accumulated sums into per-frame means. */
static void mean_out(CounterMean *acc, int pairs) {
    const double n = (double)pairs;
    acc->cells_lod0 /= n;
    acc->cells_lod1 /= n;
    acc->probes /= n;
    acc->skips /= n;
    acc->rays /= n;
    acc->ns_cast /= n;
    acc->ns_cast_lod1 /= n;
    acc->ns_shade /= n;
    acc->cap_stops /= n;
    acc->fog_steps_up /= n;
    acc->fog_steps_down /= n;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 4) return 2;
    int pairs = argc > 2 ? atoi(argv[2]) : 60;
    if (pairs < 10) pairs = 10;
    if (pairs > MAX_PAIRS) pairs = MAX_PAIRS;
    const char *csv_path = argc > 3 ? argv[3] : "post-fog-quantify.csv";

    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }

    static const char *const scenes[12] = {
        "flat", "low", "high", "far",  "worldgen", "border",
        "water", "seam", "region", "sky", "climbing", "descending"
    };
    static const int resolutions[3] = {240, 176, 160};

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = DAY_PHASE;
    game.settings.render_dist = 2;

    Fbdev fb = {0};
    uint32_t *off_frame = NULL;

    FILE *csv = fopen(csv_path, "w");
    if (!csv) {
        fprintf(stderr, "cannot write %s\n", csv_path);
        game_free(&game);
        return 5;
    }
    fputs("resolution,scene,pairs,median_off_ms,median_on_ms,p95_off_ms,"
          "p95_on_ms,mean_off_ms,mean_on_ms,min_off_ms,min_on_ms,max_off_ms,"
          "max_on_ms,delta_ms,pct_gain,fps_off,fps_on,cells_lod0,cells_lod1_"
          "off,cells_lod1_on,cells_removed,probes_off,probes_on,"
          "probes_removed,skips_off,skips_on,cast_off_ms,cast_on_ms,"
          "cast_lod1_off_ms,cast_lod1_on_ms,shade_off_ms,shade_on_ms,"
          "cap_stops,fog_steps_up,fog_steps_down,px_diff\n",
          csv);

    uint64_t *t_off = (uint64_t *)malloc((size_t)pairs * sizeof(uint64_t));
    uint64_t *t_on = (uint64_t *)malloc((size_t)pairs * sizeof(uint64_t));
    if (!t_off || !t_on) {
        free(t_off);
        free(t_on);
        fclose(csv);
        game_free(&game);
        return 5;
    }

    /* Per-resolution summary across scenes: median of the per-scene
       medians, and the spread of the deltas (consistency evidence). */
    double res_deltas[3][12];
    int res_faster[3];

    long total_px_diff = 0;

    for (int si = 0; si < 12; ++si) {
        const char *scene = scenes[si];
        if (preview_setup_scene(&game, scene) <= 0) {
            fprintf(stderr, "scene '%s' could not be set up\n", scene);
            fclose(csv);
            free(t_off);
            free(t_on);
            game_free(&game);
            return 8;
        }
        recenter_caches(&game);

        for (int ri = 0; ri < 3; ++ri) {
            const int res = resolutions[ri];
            voxel_renderer_set_size(res, res);
            fb.width = voxel_renderer_width();
            fb.height = voxel_renderer_height();
            const size_t count = (size_t)fb.width * (size_t)fb.height;
            fb.pixels = (uint32_t *)realloc(fb.pixels,
                                            count * sizeof(uint32_t));
            if (!fb.pixels) {
                fputs("framebuffer allocation failed\n", stderr);
                fclose(csv);
                free(t_off);
                free(t_on);
                game_free(&game);
                return 5;
            }
            /* Identity buffer for this block's OFF frame. */
            free(off_frame);
            off_frame = (uint32_t *)malloc(count * sizeof(uint32_t));
            if (!off_frame) {
                fputs("identity buffer allocation failed\n", stderr);
                free(fb.pixels);
                fclose(csv);
                free(t_off);
                free(t_on);
                game_free(&game);
                return 5;
            }

            /* Shipping configuration, pinned for both states; the flag under
               test is the ONLY difference between A and B. */
            voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
            voxel_renderer_set_section_skip(1);
            voxel_renderer_set_lod1_section_skip(1);
            voxel_renderer_set_lod_enabled(1);
            voxel_renderer_set_lod_stats(1);

            const int total_pairs = pairs + WARMUP_PAIRS;
            long block_px_diff = 0;
            CounterMean off_counters, on_counters;
            memset(&off_counters, 0, sizeof(off_counters));
            memset(&on_counters, 0, sizeof(on_counters));
            for (int i = 0; i < total_pairs; ++i) {
                const int measured = i >= WARMUP_PAIRS;
                LodStats stats;

                voxel_renderer_set_lod1_post_fog_cap(0);
                voxel_renderer_reset_lod_stats();
                uint64_t start = now_ns();
                voxel_renderer_draw(&fb, &game);
                uint64_t end = now_ns();
                const uint64_t off_ns = end > start ? end - start : 1;
                if (measured) {
                    voxel_renderer_get_lod_stats(&stats);
                    accumulate(&off_counters, &stats);
                }
                memcpy(off_frame, fb.pixels, count * sizeof(uint32_t));

                voxel_renderer_set_lod1_post_fog_cap(1);
                voxel_renderer_reset_lod_stats();
                start = now_ns();
                voxel_renderer_draw(&fb, &game);
                end = now_ns();
                const uint64_t on_ns = end > start ? end - start : 1;
                if (measured) {
                    voxel_renderer_get_lod_stats(&stats);
                    accumulate(&on_counters, &stats);
                }

                /* Identity, every pair, every resolution. */
                size_t first = (size_t)-1;
                for (size_t p = 0; p < count; ++p) {
                    if (off_frame[p] == fb.pixels[p]) continue;
                    if (first == (size_t)-1) first = p;
                    ++block_px_diff;
                }
                if (first != (size_t)-1 && first < 4) {
                    printf("px diff %s %dpx: off #%06x on #%06x\n", scene,
                            res, (unsigned)(off_frame[first] & 0xffffffu),
                            (unsigned)(fb.pixels[first] & 0xffffffu));
                }

                if (!measured) continue;
                t_off[i - WARMUP_PAIRS] = off_ns;
                t_on[i - WARMUP_PAIRS] = on_ns;
            }
            voxel_renderer_set_lod_stats(0);

            /* Per-frame counter means over the measured pairs: the fetch
               above happens outside the timed window, so the counters cost
               the comparison nothing. */
            mean_out(&off_counters, pairs);
            mean_out(&on_counters, pairs);

            const Summary off = summarize(t_off, pairs);
            const Summary on = summarize(t_on, pairs);
            const double delta = off.median - on.median;
            const double pct = off.median > 0.0
                ? 100.0 * delta / off.median
                : 0.0;

            fprintf(csv,
                    "%d,%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,"
                    "%.4f,%.4f,%.4f,%.2f,%.2f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,"
                    "%.0f,%.0f,%.0f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.0f,%.0f,"
                    "%.0f,%ld\n",
                    res, scene, pairs, off.median, on.median, off.p95,
                    on.p95, off.mean, on.mean, off.min, on.min, off.max,
                    on.max, delta, pct, 1000.0 / off.median,
                    1000.0 / on.median, off_counters.cells_lod0,
                    off_counters.cells_lod1, on_counters.cells_lod1,
                    off_counters.cells_lod1 - on_counters.cells_lod1,
                    off_counters.probes, on_counters.probes,
                    off_counters.probes - on_counters.probes,
                    off_counters.skips, on_counters.skips,
                    off_counters.ns_cast / 1e6, on_counters.ns_cast / 1e6,
                    off_counters.ns_cast_lod1 / 1e6,
                    on_counters.ns_cast_lod1 / 1e6,
                    off_counters.ns_shade / 1e6, on_counters.ns_shade / 1e6,
                    on_counters.cap_stops, on_counters.fog_steps_up,
                    on_counters.fog_steps_down, block_px_diff);
            fflush(csv);

            printf("%4dx%-4d %-11s median OFF %7.3f ON %7.3f delta %+7.3f "
                    "ms (%+6.1f%%) | LOD1 cells %.0f -> %.0f (-%.0f) | "
                    "probes %.0f -> %.0f | cap stops %.0f | px diff %ld\n",
                    res, res, scene, off.median, on.median, delta, pct,
                    off_counters.cells_lod1, on_counters.cells_lod1,
                    off_counters.cells_lod1 - on_counters.cells_lod1,
                    off_counters.probes, on_counters.probes,
                    on_counters.cap_stops, block_px_diff);

            res_deltas[ri][si] = delta;
            if (si == 0) res_faster[ri] = 0;
            if (delta > 0.0) ++res_faster[ri];

            total_px_diff += block_px_diff;
            free(fb.pixels);
            fb.pixels = NULL;
        }
    }
    free(off_frame);
    free(t_off);
    free(t_on);
    fclose(csv);

    /* Per-resolution roll-up: median across the twelve scenes' deltas. */
    for (int ri = 0; ri < 3; ++ri) {
        double sorted[12];
        memcpy(sorted, res_deltas[ri], sizeof(sorted));
        for (int i = 1; i < 12; ++i) {
            const double v = sorted[i];
            int j = i - 1;
            while (j >= 0 && sorted[j] > v) {
                sorted[j + 1] = sorted[j];
                --j;
            }
            sorted[j + 1] = v;
        }
        const double med_delta = (sorted[5] + sorted[6]) / 2.0;
        printf("SUMMARY %dx%d: median delta %+0.3f ms across 12 scenes "
                "(range %+0.3f..%+0.3f), %d/12 scenes faster with the cap\n",
                resolutions[ri], resolutions[ri], med_delta, sorted[0],
                sorted[11], res_faster[ri]);
    }

    voxel_renderer_set_lod1_post_fog_cap(1);
    if (total_px_diff != 0) {
        fprintf(stderr,
                "FAIL: %ld pixels differ between cap off and cap on - the "
                "benchmark measured a different picture; stop and "
                "investigate\n",
                total_px_diff);
        game_free(&game);
        return 1;
    }
    printf("identity: 0 pixels differ over %d scenes x 3 resolutions x %d "
            "pairs; CSV: %s\n",
            12, pairs, csv_path);
    game_free(&game);
    voxel_renderer_shutdown();
    return 0;
}
