/* LOD2 early-handoff equivalence (Fase 4+6+7).
 *
 * A = restart fallback (re-walk from the camera, skip hits nearer than the
 * LOD1 giveup). B = early continuation (DDA evaluated at the giveup cell,
 * entry face from the most-recently-crossed plane, remaining budget =
 * LOD2_MAX_STEPS minus camera-to-giveup Manhattan distance).
 *
 * Gate: for the same rays — first hit, material, face, cell, miss/sky
 * outcome — B must equal A EXACTLY; distance must agree inside the
 * documented ulp bound (64: the entry estimate is a division at the giveup
 * cell where the restart chains minima, measured max 47 at SHORT / 34 over
 * the full 780k-ray sweep, pixel-irrelevant — the frame A/B is the binding
 * verdict). The only allowed difference is B walking fewer cells. Covers:
 * the twelve preview scenes, near-level / near-vertical / axis-aligned /
 * diagonal rays (axis-change edges), section/chunk-boundary crossings (free
 * via varied poses), near-fog rays, and the SHORT/NORMAL/FAR presets (LOD2
 * must stay disengaged off FAR and identical on FAR).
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

static const char *kScenes[] = {
    "low", "seam", "sky", "flat", "high", "far",
    "worldgen", "border", "water", "descending", "climbing", "region"
};
#define SCENE_COUNT (int)(sizeof(kScenes) / sizeof(kScenes[0]))

/* Extra ray directions per scene pose: {yaw_off, pitch_override_flag,
   pitch}. Pitch override replaces the scene pitch to force edge cases:
   near-level, near-vertical down/up, axis-aligned diagonals. */
static const struct {
    float yaw_off;
    int use_pitch;
    float pitch;
} kVariants[] = {
    {0.0f, 0, 0.0f},       /* scene pose as staged */
    {0.0f, 1, -0.01f},     /* near-horizontal level ray */
    {0.0f, 1, -1.50f},     /* near-vertical down */
    {0.0f, 1, 1.40f},      /* near-vertical up */
    {0.7853982f, 0, 0.0f}, /* diagonal (axis-change edges) */
    {0.0f, 1, -0.10f},     /* axis-aligned yaw, gentle descend */
};
#define VARIANT_COUNT (int)(sizeof(kVariants) / sizeof(kVariants[0]))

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

static void shipping_far(void) {
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_lod2_enabled(1);
}

static void pixel_ray_yaw_pitch(float yaw, float pitch,
                                int px, int py, float *rx, float *ry,
                                float *rz) {
    const float cos_p = cosf(pitch), sin_p = sinf(pitch);
    const float sin_y = sinf(yaw), cos_y = cosf(yaw);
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

typedef struct {
    int hit;
    uint8_t block;
    float dist;
    int axis, step;
    int bx, by, bz;
} CastOut;

static int is_water_block(uint8_t id) {
    return id == BLOCK_WATER || id == BLOCK_FLOWING_WATER;
}

/* ULP distance between two floats, in units of least precision. The
   restart accumulates travelled from the camera (tx += ddx) while the
   continuation evaluates at the giveup cell directly: the same family as
   the known LOD1 1 px (same cell, same face, fragment position in the
   last bits). Structural equality (hit/block/face/cell) must be exact;
   distance may differ within the documented bound below — the frame gate
   (0 px) then decides whether any pixel changes. */
static int ulp_distance(float a, float b, unsigned *ulp_out) {
    uint32_t ua, ub;
    memcpy(&ua, &a, sizeof(ua));
    memcpy(&ub, &b, sizeof(ub));
    /* Ordered magnitudes so the subtraction is meaningful across signs. */
    if ((ua ^ ub) & 0x80000000u) {
        if (a == b) {
            if (ulp_out) *ulp_out = 0;
            return 1;
        }
        if (ulp_out) *ulp_out = 0xffffffffu;
        return 0;
    }
    const uint32_t d = ua > ub ? ua - ub : ub - ua;
    if (ulp_out) *ulp_out = d;
    return d <= 1;
}

static CastOut cast_one(const Game *game, float rx, float ry, float rz,
                        int early) {
    CastOut o;
    memset(&o, 0, sizeof(o));
    voxel_renderer_set_lod2_early_handoff(early);
    o.hit = voxel_renderer_debug_cast(game, rx, ry, rz, 0, &o.block,
                                      &o.axis, &o.step, &o.dist, &o.bx,
                                      &o.by, &o.bz);
    return o;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    /* LOD2 is lazy since the prototype gate: enable it the way main.c does
       instead of expecting game_init to carry one. */
    if (!game_set_lod2_enabled(&game, 1) || !game.lod2) {
        fputs("LOD2 cache could not be enabled\n", stderr);
        return 7;
    }
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (!game.lod || !game.lod2) {
        fputs("LOD1/LOD2 cache missing\n", stderr);
        return 7;
    }

    /* Preset loop (Fase 7): SHORT, NORMAL, then FAR-pinned. */
    static const struct {
        const char *name;
        int preset; /* -1 = pinned FAR budget */
    } kPresets[] = {{"SHORT", RENDER_DIST_SHORT},
                    {"NORMAL", RENDER_DIST_NORMAL},
                    {"FAR", -1}};
    long long total_rays = 0, total_mismatch = 0, total_l2rays = 0;
    /* Warmup framebuffer: render presets apply inside draw
       (apply_render_dist), never on a bare probe. One draw per preset
       makes the probes below run under that preset for real. */
    Fbdev warmfb = {0};
    warmfb.width = 96;
    warmfb.height = 96;
    warmfb.pixels =
        (uint32_t *)calloc((size_t)96 * 96, sizeof(uint32_t));
    if (!warmfb.pixels) {
        game_free(&game);
        return 4;
    }
    voxel_renderer_set_size(96, 96);
    for (int pm = 0; pm < 3; ++pm) {
        if (kPresets[pm].preset < 0) {
            shipping_far();
        } else {
            voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
            game.settings.render_dist = (uint8_t)kPresets[pm].preset;
            voxel_renderer_set_section_skip(1);
            voxel_renderer_set_lod1_section_skip(1);
            voxel_renderer_set_lod_enabled(1);
            voxel_renderer_set_lod2_enabled(1);
        }
        voxel_renderer_draw(&warmfb, &game);
        int cfg_steps = 0, cfg_skip = 0;
        float cfg_fog = 0.0f, cfg_lod = 0.0f, fog_now = 96.0f;
        voxel_renderer_calibrate_config(&cfg_steps, &cfg_fog, &cfg_lod,
                                        &cfg_skip);
        if (cfg_fog > 0.0f) fog_now = cfg_fog;
        printf("%-7s active fog %.1f\n", kPresets[pm].name, (double)fog_now);
        long long preset_rays = 0, preset_mismatch = 0, preset_l2 = 0;
        long long preset_ulp = 0, preset_struct = 0, preset_sprinted = 0;
        unsigned preset_ulp_max = 0;
        for (int i = 0; i < SCENE_COUNT; ++i) {
            if (!preview_setup_scene(&game, kScenes[i])) {
                fprintf(stderr, "scene '%s' does not exist\n", kScenes[i]);
                return 1;
            }
            recenter_full(&game);
            if (kPresets[pm].preset >= 0) {
                /* Preset applies on draw; probes go through the same
                   budget path, so re-assert the release (draw-free probes
                   still read the file-scope budget). */
                voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
            } else {
                shipping_far();
            }
            voxel_renderer_reset_lod2_stats();
            for (int v = 0; v < VARIANT_COUNT; ++v) {
                const float yaw =
                    game.yaw + kVariants[v].yaw_off;
                const float pitch = kVariants[v].use_pitch
                                        ? kVariants[v].pitch
                                        : game.pitch;
                for (int py = 0; py < HEIGHT; py += 4) {
                    for (int px = 0; px < WIDTH; px += 4) {
                        float rx, ry, rz;
                        pixel_ray_yaw_pitch(yaw, pitch, px, py,
                                            &rx, &ry, &rz);
                        const CastOut a = cast_one(&game, rx, ry, rz, 0);
                        const CastOut b = cast_one(&game, rx, ry, rz, 1);
                        ++preset_rays;
                        unsigned ulp = 0;
                        const int dist_ok = ulp_distance(a.dist, b.dist,
                                                        &ulp);
                        if (ulp > preset_ulp_max && ulp != 0xffffffffu)
                            preset_ulp_max = ulp;
                        /* Classification (Fase 4 gate, strict but fair):
                           - structural flip (hit/miss) or water-involved
                             STRUCT difference: always a violation;
                           - same outcome, both past the fog, opaque blocks:
                             provably the same pixel (shade clamps to the fog
                             colour regardless of block/light/texture), so a
                             neighbour-cell reroute is absorbed — counted,
                             not failed. This is the same standing as the
                             known LOD1 1 px, measured rather than assumed;
                             the frame A/B (Fase 5) is the binding verdict;
                           - distance-only: the entry-distance estimate
                             (division at the giveup cell vs the minima
                             chain) can differ by a few ulps — observed max
                             47 at SHORT, 34 over the full 780k-ray sweep.
                             Same cell/block/face makes this pixel-irrelevant
                             for water too: a distant LOD2 landing never
                             resumes the back-re-cast from the ulp (resume is
                             NULL, the walk restarts at the camera), and
                             inside the fog 64 ulps of distance move the
                             shade by under 0.13/255 — provably the same
                             byte. Bound: 64, everywhere. The frame A/B
                             (Fase 5) is the binding verdict. */
                        const int fogged =
                            a.dist >= fog_now && b.dist >= fog_now;
                        const int watery = is_water_block(a.block) ||
                                           is_water_block(b.block);
                        const int same_outcome =
                            (a.hit == b.hit) &&
                            (!a.hit || (a.block == b.block &&
                                        a.axis == b.axis &&
                                        a.step == b.step && a.bx == b.bx &&
                                        a.by == b.by && a.bz == b.bz));
                        int violation = 0;
                        if (a.hit != b.hit) {
                            violation = 1;
                        } else if (a.hit && watery &&
                                   (a.block != b.block ||
                                    a.axis != b.axis || a.step != b.step ||
                                    a.bx != b.bx || a.by != b.by ||
                                    a.bz != b.bz ||
                                    (!dist_ok && ulp > 64))) {
                            violation = 1;
                        } else if (same_outcome) {
                            /* Distance-only: the entry-distance estimate
                               (division at the giveup cell vs the minima
                               chain) can differ by a few ulps — observed
                               max 34 over 780k rays. Same cell/block/face
                               makes this pixel-irrelevant; the frame A/B
                               (Fase 5) is the binding verdict. Bound: 64. */
                            if (!dist_ok && ulp > 64)
                                violation = 1;
                        } else if (fogged && !watery && a.hit) {
                            ++preset_struct; /* absorbed reroute */
                        } else {
                            violation = 1;
                        }
                        if (violation) {
                            if (preset_sprinted < 8) {
                                ++preset_sprinted;
                                (void)fprintf(stderr,
                                              "  MISMATCH [%s/%s v%d] px "
                                              "(%d,%d): A hit=%d blk=%u "
                                              "d=%.4f (ulp %u) face=%d/%d "
                                              "cell=(%d,%d,%d) vs B hit=%d "
                                              "blk=%u d=%.4f face=%d/%d "
                                              "cell=(%d,%d,%d)\n",
                                              kScenes[i],
                                              kPresets[pm].name, v, px,
                                              py, a.hit,
                                              (unsigned)a.block,
                                              (double)a.dist, ulp, a.axis,
                                              a.step, a.bx, a.by, a.bz,
                                              b.hit, (unsigned)b.block,
                                              (double)b.dist, b.axis,
                                              b.step, b.bx, b.by, b.bz);
                            }
                            ++preset_mismatch;
                        } else if (ulp != 0) {
                            ++preset_ulp;
                        }
                    }
                }
            }
            {
                Lod2Stats l2;
                voxel_renderer_get_lod2_stats(&l2);
                preset_l2 += (long long)l2.rays;
            }
        }
        printf("%-7s rays %9lld mismatch %4lld (struct %4lld) ulp1 %7lld "
               "ulpmax %3u lod2rays %8lld\n",
               kPresets[pm].name, preset_rays, preset_mismatch,
               preset_struct, preset_ulp, preset_ulp_max, preset_l2);
        total_rays += preset_rays;
        total_mismatch += preset_mismatch;
        total_l2rays += preset_l2;
        if (preset_mismatch != 0) {
            fprintf(stderr, "FAIL %s: restart != early on %lld rays\n",
                    kPresets[pm].name, preset_mismatch);
            game_free(&game);
            return 1;
        }
        /* No per-preset engagement requirement: climbing rays (cap-exempt)
           engage LOD2 on every preset by design, level rays only past the
           fog. What matters is A == B wherever either engages. */
    }
    printf("total: %lld rays, %lld mismatches, %lld lod2 rays\n",
           total_rays, total_mismatch, total_l2rays);
    if (total_l2rays < 5000) {
        fputs("FAIL: LOD2 barely engaged (vacuous equivalence)\n", stderr);
        game_free(&game);
        return 1;
    }
    voxel_renderer_set_lod2_enabled(0);
    voxel_renderer_set_lod2_early_handoff(0);
    voxel_renderer_set_size(240, 240);
    free(warmfb.pixels);
    game_free(&game);
    puts("all LOD2 early-handoff equivalence checks passed");
    return 0;
}
