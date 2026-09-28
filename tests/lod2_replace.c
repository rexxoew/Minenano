/* LOD2 replacement analysis (Fase 6-7).
 *
 * A = fallback (lod2 ON, early ON, replacement OFF): the adopted path.
 * C = replacement ON at start distance R (32/48/64): LOD1 hands level and
 * descending rays to LOD2 continuation at R instead of walking on.
 *
 * Replacement is a DIFFERENT representation, so 0 px is NOT required in
 * the replaced band. What is required:
 *  - in-band (A terrain nearer than R): bit-exact (LOD1 still walks it);
 *  - misses stay misses (no invented world);
 *  - holes counted, not hidden: A-terrain -> C-miss/haze is the price of
 *    4-block cells, reported per scene and distance R;
 *  - kept terrain reported with block/dist deltas;
 *  - frame diff stats (count, max/mean channel delta) per scene/R.
 *
 * Links the full game + renderer like lod2_image.c. */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "lod2.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define WIDTH 240
#define HEIGHT 240
#define PROBE_HAZE 255u

static const char *kScenes[] = {
    "far", "high", "sky", "water", "region", "border", "descending"
};
#define SCENE_COUNT (int)(sizeof(kScenes) / sizeof(kScenes[0]))

static const float kStarts[] = {32.0f, 48.0f, 64.0f};
#define START_COUNT (int)(sizeof(kStarts) / sizeof(kStarts[0]))

static void recenter_full(Game *game) {
    world_request_window(game->world, ((int)game->x) >> 4,
                         ((int)game->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod) {
        lod_request_window(game->lod, (int)game->x, (int)game->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
    }
    if (game->lod2) {
        lod2_request_window(game->lod2, (int)game->x, (int)game->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod2_stream_step(game->lod2)) break;
    }
}

static void shipping_config(void) {
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_lod2_enabled(1);
    voxel_renderer_set_lod2_early_handoff(1);
}

/* mode 0 = A (fallback), 1 = C (replacement at current start). */
static void set_mode(int mode) {
    voxel_renderer_set_lod2_enabled(1);
    voxel_renderer_set_lod2_early_handoff(1);
    voxel_renderer_set_lod2_replacement(mode != 0);
}

static void pixel_ray(const Game *game, int px, int py, float *rx, float *ry,
                      float *rz) {
    const float cos_p = cosf(game->pitch), sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw), cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)WIDTH;
    const float inv_half_h = 2.0f / (float)HEIGHT;
    const float screen_x = ((float)px + 0.5f) * inv_half_w - 1.0f;
    const float screen_y = 1.0f - ((float)py + 0.5f) * inv_half_h;
    *rx = fw_x + rt_x * screen_x + up_x * screen_y;
    *ry = fw_y + up_y * screen_y;
    *rz = fw_z + rt_z * screen_x + up_z * screen_y;
}

static int probe_mode(const Game *game, float rx, float ry, float rz,
                      int mode, uint8_t *block, float *distance, int *bx,
                      int *by, int *bz, int *axis, int *step) {
    set_mode(mode);
    int ax = 0, st = 0;
    const int hit = voxel_renderer_debug_cast(game, rx, ry, rz, 0, block,
                                              &ax, &st, distance, bx, by,
                                              bz);
    if (axis) *axis = ax;
    if (step) *step = st;
    return hit;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels = (uint32_t *)calloc((size_t)WIDTH * HEIGHT,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        free(fb.pixels);
        return 7;
    }
    /* LOD2 is lazy since the prototype gate: enable it the way main.c does
       instead of expecting game_init to carry one. */
    if (!game_set_lod2_enabled(&game, 1) || !game.lod2) {
        fputs("LOD2 cache could not be enabled\n", stderr);
        free(fb.pixels);
        return 7;
    }
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (!game.lod || !game.lod2) {
        fputs("LOD1/LOD2 cache missing\n", stderr);
        free(fb.pixels);
        return 7;
    }
    const size_t count = (size_t)WIDTH * HEIGHT;
    uint32_t *frame_a = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *frame_c = (uint32_t *)malloc(count * sizeof(uint32_t));
    if (!frame_a || !frame_c) {
        free(frame_a);
        free(frame_c);
        free(fb.pixels);
        return 5;
    }

    int failed = 0;
    for (int s = 0; s < START_COUNT; ++s) {
        const float R = kStarts[s];
        voxel_renderer_set_lod2_replacement_start(R);
        printf("== replacement start R=%.0f ==\n", (double)R);
        for (int i = 0; i < SCENE_COUNT; ++i) {
            if (!preview_setup_scene(&game, kScenes[i])) {
                fprintf(stderr, "scene '%s' does not exist\n", kScenes[i]);
                failed = 1;
                continue;
            }
            recenter_full(&game);
            shipping_config();

            LodStats sa, sc;
            Lod2Stats la, lc;
            set_mode(0);
            voxel_renderer_reset_lod_stats();
            voxel_renderer_reset_lod2_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            voxel_renderer_get_lod_stats(&sa);
            voxel_renderer_get_lod2_stats(&la);
            memcpy(frame_a, fb.pixels, count * sizeof(uint32_t));

            set_mode(1);
            voxel_renderer_reset_lod_stats();
            voxel_renderer_reset_lod2_stats();
            voxel_renderer_set_lod_stats(1);
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_set_lod_stats(0);
            voxel_renderer_get_lod_stats(&sc);
            voxel_renderer_get_lod2_stats(&lc);
            memcpy(frame_c, fb.pixels, count * sizeof(uint32_t));

            size_t differ = 0;
            long long delta_sum = 0;
            int delta_max = 0;
            for (size_t p = 0; p < count; ++p) {
                if (frame_a[p] == frame_c[p]) continue;
                ++differ;
                const int dr = (int)(frame_a[p] & 0xffu) -
                               (int)(frame_c[p] & 0xffu);
                const int dg =
                    (int)((frame_a[p] >> 8) & 0xffu) -
                    (int)((frame_c[p] >> 8) & 0xffu);
                const int db =
                    (int)((frame_a[p] >> 16) & 0xffu) -
                    (int)((frame_c[p] >> 16) & 0xffu);
                int m = dr < 0 ? -dr : dr;
                if ((dg < 0 ? -dg : dg) > m) m = dg < 0 ? -dg : dg;
                if ((db < 0 ? -db : db) > m) m = db < 0 ? -db : db;
                delta_sum += m;
                if (m > delta_max) delta_max = m;
            }

            /* Per-ray classification over a sampled grid. */
            long long inband = 0, kept = 0, holes = 0, fills = 0;
            long long miss_viol = 0, inband_viol = 0;
            long long kept_same_block = 0;
            double kept_dist_sum = 0.0;
            for (int py = 0; py < HEIGHT; py += 4) {
                for (int px = 0; px < WIDTH; px += 4) {
                    float rx, ry, rz;
                    pixel_ray(&game, px, py, &rx, &ry, &rz);
                    uint8_t ab = 0, cb = 0;
                    float ad = 0.0f, cd = 0.0f;
                    int abx = 0, aby = 0, abz = 0, nbx = 0, nby = 0,
                        nbz = 0;
                    int aax = 0, aas = 0, cax = 0, css = 0;
                    const int ah = probe_mode(&game, rx, ry, rz, 0, &ab,
                                              &ad, &abx, &aby, &abz, &aax,
                                              &aas);
                    const int ch = probe_mode(&game, rx, ry, rz, 1, &cb,
                                              &cd, &nbx, &nby, &nbz, &cax,
                                              &css);
                    (void)aax;
                    (void)aas;
                    (void)cax;
                    (void)css;
                    const int a_terr = ah && ab != PROBE_HAZE;
                    const int c_terr = ch && cb != PROBE_HAZE;
                    if (!ah) {
                        if (ch) {
                            ++miss_viol;
                            if (miss_viol < 4)
                                (void)fprintf(stderr,
                                              "  MISS-FLIP [%s R=%.0f] px "
                                              "(%d,%d)\n",
                                              kScenes[i], (double)R, px,
                                              py);
                        }
                    } else if (!a_terr) {
                        if (c_terr) ++fills;
                    } else if (ad < R - 0.01f) {
                        ++inband;
                        if (!ch || cb != ab || cd != ad || nbx != abx ||
                            nby != aby || nbz != abz) {
                            ++inband_viol;
                            if (inband_viol < 4)
                                (void)fprintf(stderr,
                                              "  INBAND-MOVED [%s R=%.0f] "
                                              "px (%d,%d): A %u at %.2f "
                                              "vs C %s %u at %.2f\n",
                                              kScenes[i], (double)R, px,
                                              py, (unsigned)ab,
                                              (double)ad,
                                              ch ? "terr" : "miss",
                                              (unsigned)cb, (double)cd);
                        }
                    } else if (c_terr) {
                        ++kept;
                        if (cb == ab) ++kept_same_block;
                        kept_dist_sum += ch && ah ? (double)(cd - ad) : 0.0;
                    } else {
                        ++holes;
                        if (holes < 4)
                            (void)fprintf(stderr,
                                          "  HOLE [%s R=%.0f] px (%d,%d): "
                                          "A %u at %.1f -> C %s\n",
                                          kScenes[i], (double)R, px, py,
                                          (unsigned)ab, (double)ad,
                                          ch ? "haze" : "miss");
                    }
                }
            }
            set_mode(0);
            printf("%-9s R=%2.0f framediff %5zu maxd %3d meand %5.2f | "
                   "LOD1 %8llu -> %8llu (%+lld) | LOD2 %7llu -> %7llu | "
                   "inband %5lld viol %lld | kept %5lld sameblk %5lld "
                   "meandd %+.2f | holes %4lld fills %4lld missviol %lld\n",
                   kScenes[i], (double)R, differ, delta_max,
                   differ ? (double)delta_sum / (double)differ : 0.0,
                   (unsigned long long)sa.cells[1],
                   (unsigned long long)sc.cells[1],
                   (long long)sc.cells[1] - (long long)sa.cells[1],
                   (unsigned long long)la.cells,
                   (unsigned long long)lc.cells, inband, inband_viol,
                   kept, kept_same_block,
                   kept ? kept_dist_sum / (double)kept : 0.0, holes,
                   fills, miss_viol);
            if (miss_viol != 0 || inband_viol != 0) {
                fprintf(stderr, "FAIL %s R=%.0f: %lld miss, %lld inband\n",
                        kScenes[i], (double)R, miss_viol, inband_viol);
                failed = 1;
            }
        }
    }

    set_mode(0);
    voxel_renderer_set_lod2_replacement(0);
    voxel_renderer_set_lod_stats(0);
    free(frame_a);
    free(frame_c);
    free(fb.pixels);
    game_free(&game);
    if (failed) {
        fputs("LOD2 replacement analysis FAILED\n", stderr);
        return 1;
    }
    puts("all LOD2 replacement analysis checks passed");
    return 0;
}
