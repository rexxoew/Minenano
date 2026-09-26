/* LOD1 cost audit — stage attribution for the ~5 ms the distant level adds.
 *
 * Rule of the phase: do not mix costs. Every figure below comes from a
 * mechanism with its own counter or its own timed region:
 *
 *   1. Work counters per frame (one counting frame per mode): rays, cells by
 *      level, probes, occupancy jumps split per level, pixels shaded from
 *      each level. These describe the image that was timed.
 *   2. Frame time for the six orthogonal modes (detailed skip / LOD1 skip),
 *      median over N frames, interleaved-checked by lod_benchmark.
 *   3. The wall-clock split ns_cast (whole cast), ns_cast_lod1 (the distant
 *      walk only), ns_shade (shading), from LodStats.
 *   4. Per-unit stage costs from the renderer's calibration stages, whose
 *      setup is enforced outside the timed region by the call graph
 *      (voxel_renderer_calibrate_prepare before the clock):
 *        PIXEL FILL, SHADE, WORLD LOOKUP, LOD PROBE, DDA STEP, CAST,
 *        SECTION SKIP, plus the FRAME_LOD0/FRAME_LOD1 end-to-end checks.
 *   5. The additive check: does LOD0 frame + LOD1 work x unit costs
 *      reconstruct the measured LOD1 frame? How much of the delta is
 *      unattributed?
 *
 * DESKTOP BENCHMARK - host nanoseconds, no RG Nano number is implied.
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds = (uint64_t)(count.QuadPart / frequency.QuadPart);
    const uint64_t remainder = (uint64_t)(count.QuadPart % frequency.QuadPart);
    return seconds * 1000000000u + remainder * 1000000000u /
           (uint64_t)frequency.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}
#endif

#define SEED 0x51ed2701u

/* Same pseudo-block the renderer uses for "nothing loaded here". */
#define PROBE_HAZE 255u

static int compare_u64(const void *left, const void *right) {
    const uint64_t a = *(const uint64_t *)left;
    const uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

typedef struct {
    int rays;
    int terrain;
    int haze;
    int sky;
    float max_terrain_distance;
} Horizon;

static void probe_horizon(const Game *game, Horizon *out) {
    const int w = voxel_renderer_width();
    const int h = voxel_renderer_height();
    const float cos_p = cosf(game->pitch), sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw), cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)w;
    const float inv_half_h = 2.0f / (float)h;
    memset(out, 0, sizeof(*out));
    for (int y = 0; y < h; y += 3)
        for (int x = 0; x < w; x += 3) {
            /* The renderer's own pixel-to-ray basis, screen_x AND screen_y:
               a horizontal-only fan never sees the sky, which is half of
               what a horizon measurement has to classify. */
            const float screen_x = ((float)x + 0.5f - (float)w * 0.5f) *
                                   inv_half_w;
            const float screen_y = ((float)h * 0.5f - ((float)y + 0.5f)) *
                                   inv_half_h;
            const float rx = fw_x + rt_x * screen_x + up_x * screen_y;
            const float ry = fw_y + up_y * screen_y;
            const float rz = fw_z + rt_z * screen_x + up_z * screen_y;
            uint8_t block = 0;
            int face_axis, face_step, hit_bx, hit_by, hit_bz;
            float distance;
            if (!voxel_renderer_debug_cast(game, rx, ry, rz, 0, &block,
                                           &face_axis, &face_step, &distance,
                                           &hit_bx, &hit_by, &hit_bz))
                continue;
            ++out->rays;
            if (block == PROBE_HAZE) {
                ++out->haze;
                continue;
            }
            ++out->terrain;
            if (distance > out->max_terrain_distance)
                out->max_terrain_distance = distance;
        }
    out->sky = out->rays - out->terrain - out->haze;
}

typedef struct {
    double median_ms;
    double average_ms;
    LodStats stats;
    Horizon horizon;
} ModeResult;

static const char *const MODE_NAMES[6] = {
    "lod_off_dskip_off_lskip_off", "lod_off_dskip_on_lskip_on",
    "lod_on_dskip_off_lskip_off", "lod_on_dskip_off_lskip_on",
    "lod_on_dskip_on_lskip_off", "lod_on_dskip_on_lskip_on"
};

static void run_mode(Game *game, Fbdev *fb, int mode, int frames,
                     uint64_t *samples, ModeResult *out) {
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_lod_enabled(mode >= 2);
    voxel_renderer_set_section_skip((mode == 1 || mode >= 4) ? 1 : 0);
    voxel_renderer_set_lod1_section_skip((mode % 2) == 1 ? 1 : 0);

    voxel_renderer_set_lod_stats(0);
    for (int i = 0; i < 3; ++i) voxel_renderer_draw(fb, game);
    uint64_t total = 0;
    for (int i = 0; i < frames; ++i) {
        const uint64_t start = now_ns();
        voxel_renderer_draw(fb, game);
        const uint64_t end = now_ns();
        samples[i] = end > start ? end - start : 1;
        total += samples[i];
    }
    qsort(samples, (size_t)frames, sizeof(uint64_t), compare_u64);
    out->average_ms = (double)total / frames / 1e6;
    out->median_ms = frames % 2
        ? (double)samples[frames / 2] / 1e6
        : ((double)samples[frames / 2 - 1] + (double)samples[frames / 2]) /
              2e6;

    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_lod_stats(1);
    voxel_renderer_draw(fb, game);
    voxel_renderer_set_lod_stats(0);
    voxel_renderer_get_lod_stats(&out->stats);
    probe_horizon(game, &out->horizon);
}

int main(int argc, char **argv) {
    /* lod_cost_audit atlas [frames] [width] [scene] [post_fog_cap] */
    if (argc < 2 || argc > 6) return 2;
    const int frames = argc > 2 ? atoi(argv[2]) : 60;
    if (frames < 5 || frames > 10000) return 2;
    if (argc > 3) {
        const int pixels = atoi(argv[3]);
        if (pixels > 0) voxel_renderer_set_size(pixels, pixels);
    }
    const char *scene = argc > 4 ? argv[4] : "relief";
    const int post_fog_cap = argc > 5 ? atoi(argv[5]) : 0;
    if (post_fog_cap != 0 && post_fog_cap != 1) return 2;
    voxel_renderer_set_lod1_post_fog_cap(post_fog_cap);
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) { free(fb.pixels); return 7; }

    /* The same deterministic relief camera lod_benchmark uses when no named
       scene overrides it: high on the spawn-side hill, looking at the low
       side, so the LOD1 band is fully visible. */
    if (strcmp(scene, "relief") != 0) {
        fprintf(stderr, "scene '%s' not supported here; use 'relief'\n", scene);
        game_free(&game);
        free(fb.pixels);
        return 8;
    }
    game.settings.render_dist = RENDER_DIST_FAR;
    int hi_x = 432, hi_z = 432, hi_h = -1;
    int lo_x = 432, lo_z = 432, lo_h = 1 << 30;
    for (int z = 404; z <= 460; z += 4)
        for (int x = 404; x <= 460; x += 4) {
            int h = 0;
            for (int y = WORLD_HEIGHT - 1; y >= 0; --y)
                if (game_block(&game, x, y, z) != BLOCK_AIR) { h = y; break; }
            if (h > hi_h) { hi_h = h; hi_x = x; hi_z = z; }
            if (h < lo_h) { lo_h = h; lo_x = x; lo_z = z; }
        }
    game.x = (float)hi_x + 0.5f;
    game.z = (float)hi_z + 0.5f;
    game.y = (float)hi_h + 1.05f + PLAYER_EYE_HEIGHT;
    game.yaw = atan2f((float)(lo_x - hi_x), (float)(lo_z - hi_z));
    game.pitch = -0.38f;

    world_request_window(game.world, ((int)game.x) >> 4, ((int)game.z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod) {
        lod_request_window(game.lod, (int)game.x, (int)game.z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game.lod)) break;
    }
    voxel_renderer_set_lod_enabled(1);

    printf("=== LOD1 cost audit: scene=%s %dx%d, %d frames timed per mode, "
           "budget pinned to FAR shipping (240/96/96), post-fog cap %s ===\n",
           scene, voxel_renderer_width(), voxel_renderer_height(), frames,
           post_fog_cap ? "ON" : "OFF");

    /* ---- 1+2+3: the six-mode matrix with per-frame counters ----------- */
    uint64_t *samples = (uint64_t *)malloc((size_t)frames * sizeof(uint64_t));
    if (!samples) { game_free(&game); free(fb.pixels); return 5; }
    ModeResult modes[6];
    for (int m = 0; m < 6; ++m) {
        run_mode(&game, &fb, m, frames, samples, &modes[m]);
        const LodStats *s = &modes[m].stats;
        printf("\n[%d] %s\n", m, MODE_NAMES[m]);
        printf("  median %.3f ms  average %.3f ms\n", modes[m].median_ms,
               modes[m].average_ms);
        printf("  rays %llu | LOD0 cells %llu | LOD1 cells %llu "
               "(beyond fog %llu = climbing %llu + level/descending %llu) | "
               "probes %llu (hits %llu / misses %llu)\n",
               (unsigned long long)s->rays,
               (unsigned long long)s->cells[0],
               (unsigned long long)s->cells[1],
               (unsigned long long)s->lod1_fog_steps,
               (unsigned long long)s->lod1_fog_steps_up,
               (unsigned long long)s->lod1_fog_steps_down,
               (unsigned long long)s->lod_lookups,
               (unsigned long long)s->lod_cache_hits,
               (unsigned long long)s->lod_cache_misses);
        printf("  post-fog cap: %llu rays stopped by the switch\n",
               (unsigned long long)s->lod1_cap_stops);
        printf("  section skips total %llu = detailed %llu + distant %llu\n",
               (unsigned long long)s->section_skips,
               (unsigned long long)(s->section_skips - s->section_skips_lod1),
               (unsigned long long)s->section_skips_lod1);
        printf("  world lookups %llu | pixels: LOD0-hit %llu, LOD1-hit %llu, "
               "max LOD1 hit %.0f blocks\n",
               (unsigned long long)s->world_lookups,
               (unsigned long long)s->lod0_hit_pixels,
               (unsigned long long)s->lod1_hit_pixels,
               (double)s->lod1_hit_max_blocks);
        printf("  wall clock: cast %.3f ms (of which LOD1 walk %.3f ms), "
               "shade %.3f ms\n",
               (double)s->ns_cast / 1e6, (double)s->ns_cast_lod1 / 1e6,
               (double)s->ns_shade / 1e6);
        printf("  horizon probe: %d rays -> terrain %d, haze %d, sky %d, "
               "max terrain %.1f blocks\n",
               modes[m].horizon.rays, modes[m].horizon.terrain,
               modes[m].horizon.haze, modes[m].horizon.sky,
               (double)modes[m].horizon.max_terrain_distance);
    }

    /* ---- Attribution from the matrix ---------------------------------- */
    const double lod_cost_matrix = modes[5].median_ms - modes[1].median_ms;
    const double dskip_cost = modes[5].median_ms - modes[4].median_ms;
    const double lskip_saving = modes[4].median_ms - modes[5].median_ms;
    const double lod_cost_bare = modes[2].median_ms - modes[0].median_ms;
    printf("\n--- attribution (medians, same image per pair) ---\n");
    printf("LOD1 total (shipping config, m5-m1):      %+.3f ms\n",
           lod_cost_matrix);
    printf("LOD1 total (no skips, m2-m0):             %+.3f ms\n",
           lod_cost_bare);
    printf("detailed empty-section skip (m5-m4):      %+.3f ms\n",
           dskip_cost);
    printf("distant empty-section skip (m4-m5):       %+.3f ms\n",
           lskip_saving);
    const LodStats *s5 = &modes[5].stats;
    const double lod1_wall = (double)s5->ns_cast_lod1 / 1e6;
    const double cast_total = (double)s5->ns_cast / 1e6;
    const double shade_wall = (double)s5->ns_shade / 1e6;
    printf("LOD1 wall clock inside the frame (ns_cast_lod1): %.3f ms of "
           "%.3f ms cast, %.3f ms shade\n",
           lod1_wall, cast_total, shade_wall);

    /* ---- 4: per-unit stage costs, setup outside the timed region ------ */
    printf("\n--- per-unit stage costs (host ns/unit, real work loops) ---\n");
    typedef struct { int stage; const char *name; const char *unit; } Stage;
    static const Stage stages[] = {
        {VOXEL_CALIB_PIXEL, "PIXEL FILL", "px"},
        {VOXEL_CALIB_SHADE, "SHADE", "px"},
        {VOXEL_CALIB_TEXTURE, "TEXTURE", "texel"},
        {VOXEL_CALIB_WORLD_LOOKUP, "WORLD LOOKUP", "read"},
        {VOXEL_CALIB_LOD_PROBE, "LOD PROBE", "probe"},
        {VOXEL_CALIB_DDA, "DDA STEP", "cell"},
        {VOXEL_CALIB_CAST, "CAST RAY", "ray"},
        {VOXEL_CALIB_SECTION_SKIP, "SECTION SKIP", "jump"},
        {VOXEL_CALIB_FRAME_LOD0, "FRAME LOD OFF", "frame"},
        {VOXEL_CALIB_FRAME_LOD1, "FRAME LOD ON", "frame"},
    };
    double unit[10] = {0};
    for (size_t i = 0; i < sizeof(stages) / sizeof(stages[0]); ++i) {
        const int chunks = stages[i].stage >= VOXEL_CALIB_FRAME_LOD0 ? 6 : 40;
        uint64_t units = 0, ns = 0;
        (void)voxel_renderer_calibrate_prepare(stages[i].stage, &game, &fb);
        (void)voxel_renderer_calibrate(stages[i].stage, &game, &fb,
                                       (uint32_t[]){0});
        for (int c = 0; c < chunks; ++c) {
            uint32_t done = 0;
            voxel_renderer_calibrate_prepare(stages[i].stage, &game, &fb);
            const uint64_t a = now_ns();
            const int ran = voxel_renderer_calibrate(stages[i].stage, &game,
                                                     &fb, &done);
            const uint64_t b = now_ns();
            if (!ran || done == 0) break;
            units += done;
            ns += b > a ? b - a : 0;
        }
        unit[i] = units ? (double)ns / (double)units : -1.0;
        printf("  %-14s %8.3f ns/%s\n", stages[i].name, unit[i],
               stages[i].unit);
    }

    /* ---- 5: the additive check ---------------------------------------- */
    printf("\n--- additive check: does the model reconstruct the frame? ---\n");
    const double frame_lod1 = modes[5].median_ms;
    const double model_ms =
        unit[8] / 1e6 +                                  /* FRAME LOD OFF  */
        (double)s5->cells[1] * unit[5] / 1e6 +           /* LOD1 DDA cells */
        (double)s5->lod_lookups * unit[4] / 1e6 +        /* LOD1 probes    */
        (double)s5->section_skips_lod1 * unit[7] / 1e6;  /* LOD1 jumps     */
    const double unattributed = frame_lod1 - model_ms;
    printf("FRAME LOD OFF %.3f ms + LOD1 cells %.0f x %.3f ns + probes %.0f x "
           "%.3f ns + jumps %.0f x %.3f ns = %.3f ms\n",
           unit[8] / 1e6, (double)s5->cells[1], unit[5],
           (double)s5->lod_lookups, unit[4],
           (double)s5->section_skips_lod1, unit[7], model_ms);
    printf("measured FRAME LOD ON %.3f ms -> unattributed %+.3f ms\n",
           frame_lod1, unattributed);

    /* ---- verdict ------------------------------------------------------- */
    const double probes_ms = (double)s5->lod_lookups * unit[4] / 1e6;
    const double cells_ms = (double)s5->cells[1] * unit[5] / 1e6;
    const double jumps_ms = (double)s5->section_skips_lod1 * unit[7] / 1e6;
    printf("\n--- verdict: the LOD1 delta is dominated by ---\n");
    printf("  LOD1 DDA cells: %.3f ms\n", cells_ms);
    printf("  LOD1 probes:    %.3f ms\n", probes_ms);
    printf("  LOD1 jumps:     %.3f ms\n", jumps_ms);
    printf("  (largest of the three is the mechanism to optimise first; the "
           "additive check's %+.3f ms is what the per-unit model misses)\n",
           unattributed);

    free(samples);
    game_free(&game);
    free(fb.pixels);
    return 0;
}
