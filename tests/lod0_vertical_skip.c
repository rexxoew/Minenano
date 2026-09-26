/* LOD0 vertical empty-space skip: equivalence + trajectory + metadata.
 *
 * Compares A = current (section skip ON, vertical OFF) vs B = section +
 * vertical ON, same binary, same seed/camera/LOD/resolution. Gate: 0 px.
 * Also checks hit equivalence (block, face, distance, cell) for synthetic
 * rays and validates min/max maintenance (expand on place, never shrink).
 *
 * Usage: lod0_vertical_skip atlas [scene] [res]
 *   scene: one of the 12 audit scenes or "all" (default all).
 *   res: 240 (default), 176, 160.
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define DAY_PHASE 0.35f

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

/* Metadata unit: min/max vs brute-force oracle scan of resident columns. */
static int test_metadata(Game *game) {
    int checked = 0, failed = 0;
    /* Scan the resident window columns. */
    int ox, oz;
    world_window_origin(game->world, &ox, &oz);
    for (int dz = 0; dz < 5; ++dz) {
        for (int dx = 0; dx < 5; ++dx) {
            WorldColumnView view;
            if (world_resolve_column(game->world, ox + dx, oz + dz, &view) !=
                WORLD_ACCESS_OK)
                continue;
            if (!view.section_min || !view.section_max) {
                fprintf(stderr, "FAIL meta: NULL min/max pointers\n");
                return 1;
            }
            for (int s = 0; s < 8; ++s) {
                const uint8_t *blk =
                    view.blocks + (size_t)s * 4096u;
                int any = 0, lo = 15, hi = 0;
                for (int i = 0; i < 4096; ++i) {
                    if (blk[i] != 0) {
                        int ly = (i >> 8) & 15;
                        if (!any) {
                            lo = hi = ly;
                            any = 1;
                        } else {
                            if (ly < lo) lo = ly;
                            if (ly > hi) hi = ly;
                        }
                    }
                }
                ++checked;
                int empty = view.section_empty[s] != 0;
                if (!any && !empty) {
                    fprintf(stderr,
                            "FAIL meta col(%d,%d) sec %d: empty but flag 0\n",
                            ox + dx, oz + dz, s);
                    ++failed;
                }
                if (any && empty) {
                    fprintf(stderr,
                            "FAIL meta col(%d,%d) sec %d: non-empty but flag 1\n",
                            ox + dx, oz + dz, s);
                    ++failed;
                }
                if (any &&
                    ((int)view.section_min[s] != lo ||
                     (int)view.section_max[s] != hi)) {
                    fprintf(stderr,
                            "FAIL meta col(%d,%d) sec %d: min/max %d/%d want "
                            "%d/%d\n",
                            ox + dx, oz + dz, s, (int)view.section_min[s],
                            (int)view.section_max[s], lo, hi);
                    ++failed;
                }
            }
        }
    }
    printf("metadata: %d sections checked, %d failures\n", checked, failed);
    if (failed) return 1;

    /* Block-edit rule: place expands, removal never shrinks. Find a resident
       column and a section with room to expand. */
    {
        WorldColumnView view;
        int found = 0, tcx = 0, tcz = 0, tsec = -1;
        for (int dz = 0; dz < 5 && !found; ++dz) {
            for (int dx = 0; dx < 5 && !found; ++dx) {
                if (world_resolve_column(game->world, ox + dx, oz + dz,
                                         &view) != WORLD_ACCESS_OK)
                    continue;
                for (int s = 0; s < 8 && !found; ++s) {
                    if (!view.section_empty[s]) {
                        found = 1;
                        tcx = ox + dx;
                        tcz = oz + dz;
                        tsec = s;
                    }
                }
            }
        }
        if (found) {
            int bx = tcx * 16 + 3, bz = tcz * 16 + 5;
            int old_min, old_max;
            if (world_resolve_column(game->world, tcx, tcz, &view) ==
                WORLD_ACCESS_OK) {
                old_min = view.section_min[tsec];
                old_max = view.section_max[tsec];
                /* Place at local y=15 (top) and y=0 (bottom) to force expand. */
                int ytop = tsec * 16 + 15, ybot = tsec * 16 + 0;
                uint8_t prev = 0;
                (void)world_get_block(game->world, bx, ytop, bz, &prev);
                (void)world_set_block(game->world, bx, ytop, bz, 4);
                (void)world_set_block(game->world, bx, ybot, bz, 4);
                if (world_resolve_column(game->world, tcx, tcz, &view) ==
                    WORLD_ACCESS_OK) {
                    if (view.section_min[tsec] != 0 ||
                        view.section_max[tsec] != 15) {
                        fprintf(stderr,
                                "FAIL edit: expand want 0/15 got %d/%d\n",
                                (int)view.section_min[tsec],
                                (int)view.section_max[tsec]);
                        return 1;
                    }
                    /* Remove both: stale range must stay 0/15 (superset). */
                    (void)world_set_block(game->world, bx, ytop, bz, 0);
                    (void)world_set_block(game->world, bx, ybot, bz, 0);
                    if (world_resolve_column(game->world, tcx, tcz, &view) ==
                        WORLD_ACCESS_OK) {
                        if (view.section_min[tsec] != 0 ||
                            view.section_max[tsec] != 15) {
                            fprintf(stderr, "FAIL edit: shrink on removal\n");
                            return 1;
                        }
                    }
                }
                printf("edit rule: expand+no-shrink OK (sec %d was %d/%d)\n",
                       tsec, old_min, old_max);
                /* Restore: re-derive by reload? Conservative stale is fine;
                   force window re-stream to restore exact metadata. */
                world_request_window(game->world, ((int)game->x) >> 4,
                                     ((int)game->z) >> 4);
                for (int i = 0; i < 300000; ++i) {
                    const WorldStepResult r = game_world_stream_step(game);
                    if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
                }
            }
        }
    }
    return 0;
}

typedef struct {
    const char *name;
    float rx, ry, rz;
} SynthRay;

static int test_trajectory(Game *game) {
    /* Camera-dependent synthetic rays: place at a fixed scene, then cast. */
    static const SynthRay rays[] = {
        {"vertical-down", 0.0f, -1.0f, 0.0f},
        {"vertical-up", 0.0f, 1.0f, 0.0f},
        {"near-vertical-down", 0.05f, -1.0f, 0.03f},
        {"near-vertical-up", -0.04f, 1.0f, 0.02f},
        {"horizontal-x", 1.0f, 0.0f, 0.0f},
        {"horizontal-z", 0.0f, 0.0f, 1.0f},
        {"horizontal-neg", -1.0f, 0.0f, -0.001f},
        {"diag-3d-pos", 0.5f, -0.3f, 0.7f},
        {"diag-3d-neg", -0.6f, 0.4f, -0.5f},
        {"grazing-x", 1.0f, 0.001f, 0.001f},
        {"grazing-y", 0.001f, -1.0f, 0.001f},
        {"grazing-z", 0.001f, 0.001f, 1.0f},
    };
    static const char *scenes[] = {"far", "high", "sky", "border",
                                   "descending", "water"};
    int failed = 0, total = 0;
    for (size_t si = 0; si < sizeof(scenes) / sizeof(scenes[0]); ++si) {
        if (!preview_setup_scene(game, scenes[si])) continue;
        recenter_caches(game);
        for (size_t ri = 0; ri < sizeof(rays) / sizeof(rays[0]); ++ri) {
            uint8_t b0 = 0, b1 = 0;
            int ax0 = 0, ax1 = 0, st0 = 0, st1 = 0;
            float d0 = 0, d1 = 0;
            int hx0 = 0, hy0 = 0, hz0 = 0, hx1 = 0, hy1 = 0, hz1 = 0;
            voxel_renderer_set_vertical_skip(0);
            int r0 = voxel_renderer_debug_cast(
                game, rays[ri].rx, rays[ri].ry, rays[ri].rz, 0, &b0, &ax0,
                &st0, &d0, &hx0, &hy0, &hz0);
            voxel_renderer_set_vertical_skip(1);
            int r1 = voxel_renderer_debug_cast(
                game, rays[ri].rx, rays[ri].ry, rays[ri].rz, 0, &b1, &ax1,
                &st1, &d1, &hx1, &hy1, &hz1);
            voxel_renderer_set_vertical_skip(0);
            ++total;
            if (r0 != r1 || b0 != b1 || ax0 != ax1 || st0 != st1 ||
                hx0 != hx1 || hy0 != hy1 || hz0 != hz1 ||
                (r0 && fabsf(d0 - d1) > 1e-3f)) {
                fprintf(stderr,
                        "FAIL traj %s/%s: off(%d blk %u ax %d st %d d %.5f "
                        "(%d,%d,%d)) vs on(%d blk %u ax %d st %d d %.5f "
                        "(%d,%d,%d))\n",
                        scenes[si], rays[ri].name, r0, b0, ax0, st0, d0,
                        hx0, hy0, hz0, r1, b1, ax1, st1, d1, hx1, hy1, hz1);
                ++failed;
            }
        }
    }
    printf("trajectory: %d rays, %d failures\n", total, failed);
    return failed != 0;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *only = argc > 2 ? argv[2] : "all";
    const int res = argc > 3 ? atoi(argv[3]) : 240;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    static const char *const scenes[] = {
        "down", "sky", "flat", "low", "far", "high",
        "water", "seam", "region", "worldgen", "border", "descending"
    };
    const int nscenes = (int)(sizeof(scenes) / sizeof(scenes[0]));

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = DAY_PHASE;
    game.settings.render_dist = 2;

    Fbdev fb = {0};
    voxel_renderer_set_size(res, res);
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    const size_t count = (size_t)fb.width * (size_t)fb.height;
    fb.pixels = (uint32_t *)calloc(count, sizeof(uint32_t));
    uint32_t *fa = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *fbb = (uint32_t *)malloc(count * sizeof(uint32_t));
    if (!fb.pixels || !fa || !fbb) return 4;

    /* Shipping config for the A/B, vertical is the only switch. */
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);

    recenter_caches(&game);
    if (test_metadata(&game)) {
        fprintf(stderr, "metadata checks FAILED\n");
        return 1;
    }
    if (test_trajectory(&game)) {
        fprintf(stderr, "trajectory checks FAILED\n");
        return 1;
    }

    int failed = 0;
    for (int si = 0; si < nscenes; ++si) {
        const char *scene = scenes[si];
        if (strcmp(only, "all") != 0 && strcmp(only, scene) != 0) continue;
        if (!preview_setup_scene(&game, scene)) {
            fprintf(stderr, "scene '%s' missing\n", scene);
            return 8;
        }
        recenter_caches(&game);
        LodStats sa, sb;

        voxel_renderer_set_vertical_skip(0);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&sa);
        memcpy(fa, fb.pixels, count * sizeof(uint32_t));

        voxel_renderer_set_vertical_skip(1);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&sb);
        memcpy(fbb, fb.pixels, count * sizeof(uint32_t));

        voxel_renderer_set_vertical_skip(0);

        size_t differ = 0, first = (size_t)-1;
        for (size_t i = 0; i < count; ++i) {
            if (fa[i] != fbb[i]) {
                if (first == (size_t)-1) first = i;
                ++differ;
            }
        }
        const long long dcells =
            (long long)sb.cells[0] - (long long)sa.cells[0];
        printf("%-11s pxdiff %5llu | cells %8llu -> %8llu (%+8lld) | "
               "vskips %6llu (pool %llu hits %llu) | sskips %llu -> %llu | "
               "rays %llu | %s\n",
               scene, (unsigned long long)differ,
               (unsigned long long)sa.cells[0],
               (unsigned long long)sb.cells[0], dcells,
               (unsigned long long)sb.vertical_skips,
               (unsigned long long)sb.vertical_pool,
               (unsigned long long)sb.vertical_hits,
               (unsigned long long)sa.section_skips,
               (unsigned long long)sb.section_skips,
               (unsigned long long)sb.rays,
               differ == 0 ? "identical" : "DIFFERS");
        if (differ != 0) {
            fprintf(stderr,
                    "FAIL %s: %llu pixels differ (first x=%llu y=%llu "
                    "off #%06x on #%06x)\n",
                    scene, (unsigned long long)differ,
                    (unsigned long long)(first % (size_t)fb.width),
                    (unsigned long long)(first / (size_t)fb.width),
                    (unsigned)(fa[first] & 0xffffffu),
                    (unsigned)(fbb[first] & 0xffffffu));
            /* Dump pair for visual evidence. */
            char pa[256], pb[256];
            snprintf(pa, sizeof(pa), "build/vskip-%s-%d-a.ppm", scene, res);
            snprintf(pb, sizeof(pb), "build/vskip-%s-%d-b.ppm", scene, res);
            FILE *f = fopen(pa, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    fputc((int)((fa[i] >> 16) & 0xffu), f);
                    fputc((int)((fa[i] >> 8) & 0xffu), f);
                    fputc((int)(fa[i] & 0xffu), f);
                }
                fclose(f);
            }
            f = fopen(pb, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    fputc((int)((fbb[i] >> 16) & 0xffu), f);
                    fputc((int)((fbb[i] >> 8) & 0xffu), f);
                    fputc((int)(fbb[i] & 0xffu), f);
                }
                fclose(f);
            }
            failed = 1;
        }
        /* Visual evidence for the report (BEFORE/AFTER/DIFF), even when
           identical: far/high/sky/descending/water are the phase's scenes. */
        if (strcmp(scene, "far") == 0 || strcmp(scene, "high") == 0 ||
            strcmp(scene, "sky") == 0 || strcmp(scene, "descending") == 0 ||
            strcmp(scene, "water") == 0) {
            char pa[256], pb[256], pd[256];
            snprintf(pa, sizeof(pa), "build/vskip-ev-%s-%d-before.ppm", scene,
                     res);
            snprintf(pb, sizeof(pb), "build/vskip-ev-%s-%d-after.ppm", scene,
                     res);
            snprintf(pd, sizeof(pd), "build/vskip-ev-%s-%d-diff.ppm", scene,
                     res);
            FILE *f = fopen(pa, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    fputc((int)((fa[i] >> 16) & 0xffu), f);
                    fputc((int)((fa[i] >> 8) & 0xffu), f);
                    fputc((int)(fa[i] & 0xffu), f);
                }
                fclose(f);
            }
            f = fopen(pb, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    fputc((int)((fbb[i] >> 16) & 0xffu), f);
                    fputc((int)((fbb[i] >> 8) & 0xffu), f);
                    fputc((int)(fbb[i] & 0xffu), f);
                }
                fclose(f);
            }
            f = fopen(pd, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    if (fa[i] != fbb[i]) {
                        fputc(255, f);
                        fputc(0, f);
                        fputc(255, f);
                    } else {
                        fputc(0, f);
                        fputc(0, f);
                        fputc(0, f);
                    }
                }
                fclose(f);
                printf("evidence: %s %s %s (%llu diff)\n", pa, pb, pd,
                       (unsigned long long)differ);
            }
        }
        /* Vacuity guard: open scenes must actually skip. Far is excluded:
           its rays already ride empty sections (311k section skips, pool 2),
           so vertical has legitimately nothing to add there. */
        if (!failed && (strcmp(scene, "sky") == 0 ||
                        strcmp(scene, "high") == 0 ||
                        strcmp(scene, "border") == 0)) {
            if (sb.vertical_skips == 0) {
                fprintf(stderr, "FAIL %s: vertical never fired\n", scene);
                failed = 1;
            }
            if (sb.cells[0] >= sa.cells[0]) {
                fprintf(stderr,
                        "FAIL %s: no cells removed (%llu -> %llu)\n", scene,
                        (unsigned long long)sa.cells[0],
                        (unsigned long long)sb.cells[0]);
                failed = 1;
            }
        }
    }
    free(fa);
    free(fbb);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    if (failed) {
        fputs("vertical skip checks FAILED\n", stderr);
        return 1;
    }
    puts("all vertical skip checks passed");
    return 0;
}
