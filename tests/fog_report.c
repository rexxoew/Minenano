#include "fbdev.h"
#include "game.h"
#include "preview_scenes.h"
#include "sky.h"
#include "voxel_renderer.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* BETA173 fog metrics.
 *
 * The fog question is "where does the terrain stop being terrain and become
 * the horizon colour", and the answer is a number per scene, not an impression.
 * This program reads the landing map the renderer already publishes (which
 * carries the distance each pixel stopped at) and the source map (which says
 * whether the pixel is terrain, sky, haze or water), and reports:
 *
 *   - the fog law's own start and end, from the published configuration;
 *   - the share of terrain pixels that have been washed into the horizon
 *     colour, banded by how far each pixel's colour still is from it. This is
 *     measured off the *frame*, not off the fog law, so the same instrument
 *     reports both sides of a law change: a version that classified by
 *     `distance / fog_end` would be reporting the law it was written with and
 *     would show identical bands for two different laws;
 *   - the distance at which the silhouette stops being distinguishable from
 *     the fog colour — the largest terrain distance whose colour still differs
 *     from the horizon colour by more than SILHOUETTE_DELTA;
 *   - the mean luminance of the near field against the far field, which is the
 *     "foreground keeps its colour, distance washes out" claim as a ratio.
 *
 * Only terrain pixels count. Sky (MISS) is the fog colour's own source, HAZE
 * is by construction the fog colour, and WATER is a composite of two surfaces,
 * so including any of them would measure the thing being explained.
 *
 * usage: fog_report <atlas.ppm> [size] [legacy 0|1] [fog_distance]
 *
 * `fog_distance` > 0 pins the ray budget to that fog distance (and to the same
 * texture cutoff, as the presets do) instead of using the preset, and runs the
 * five scene list only. It is the NORMAL-distance experiment: the shipping
 * value is not changed, only measured against hypothetical ones. The steps are
 * pinned high so the walk budget is not the limiter — the question is what the
 * fog *distance* does to the picture, not what the step budget does.
 */
#define MAX_PIXELS (240 * 240)
#define SILHOUETTE_DELTA 12.0
/* Colour distance (L1, RGB) from the horizon colour. At or below WASHED_DELTA
   a pixel is the horizon colour for any purpose the eye has; at or above
   CLEAR_DELTA it still carries its own material colour. */
#define WASHED_DELTA 12.0
#define CLEAR_DELTA 60.0

static uint8_t blocks[MAX_PIXELS];
static float distances[MAX_PIXELS];
static uint32_t cells[MAX_PIXELS];
static uint8_t sources[MAX_PIXELS];
static uint32_t frame[MAX_PIXELS];

typedef struct {
    const char *name;
    uint8_t render_dist;
    const char *scene;
} Pose;

static const Pose poses[] = {
    {"forest-normal",   RENDER_DIST_NORMAL, "forest"},
    {"mountain-normal", RENDER_DIST_NORMAL, "overlook"},
    {"beach-normal",    RENDER_DIST_NORMAL, "beach"},
    {"village-normal",  RENDER_DIST_NORMAL, "village"},
    {"border-normal",   RENDER_DIST_NORMAL, "border"},
    {"sunset-normal",   RENDER_DIST_NORMAL, "overlook"},
    {"forest-far",      RENDER_DIST_FAR,    "forest"},
    {"mountain-far",    RENDER_DIST_FAR,    "overlook"},
    {"village-far",     RENDER_DIST_FAR,    "village"},
};
#define POSE_COUNT ((int)(sizeof(poses) / sizeof(poses[0])))

/* The NORMAL-distance experiment: one pose per scene the user named, all at
   the shipping preset, so only the pinned fog distance varies between runs. */
static const Pose fog_experiment_poses[] = {
    {"forest",  RENDER_DIST_NORMAL, "forest"},
    {"mountain", RENDER_DIST_NORMAL, "overlook"},
    {"village", RENDER_DIST_NORMAL, "village"},
    {"beach",   RENDER_DIST_NORMAL, "beach"},
    {"water-land", RENDER_DIST_NORMAL, "border"},
};
#define FOG_EXPERIMENT_COUNT \
    ((int)(sizeof(fog_experiment_poses) / sizeof(fog_experiment_poses[0])))

static double luma(uint32_t rgb) {
    return 0.2126 * (double)((rgb >> 16) & 0xffu) +
           0.7152 * (double)((rgb >> 8) & 0xffu) +
           0.0722 * (double)(rgb & 0xffu);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        (void)fprintf(stderr, "usage: %s <atlas.ppm> [size]\n", argv[0]);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    int size = 240;
    if (argc > 2) {
        const int requested = atoi(argv[2]);
        if (requested >= 96 && requested <= 240) size = requested;
    }
    int legacy = 0;
    if (argc > 3) legacy = atoi(argv[3]) != 0;
    float fog_override = 0.0f;
    if (argc > 4) fog_override = strtof(argv[4], NULL);
    voxel_renderer_set_size(size, size);

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = size;
    fb.height = size;
    fb.pixels = (uint32_t *)calloc((size_t)size * (size_t)size,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) { free(fb.pixels); return 5; }
    /* Shipping defaults, as `game_load_settings` sets them. */
    game.settings.lighting = 1;
    game.settings.render_dist = RENDER_DIST_NORMAL;
    game_apply_lighting(&game);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod)
        for (int i = 0; i < 10000; ++i)
            if (!lod_stream_step(game.lod)) break;

    voxel_renderer_set_landing_map(1);
    voxel_renderer_set_source_map(1);
    voxel_renderer_set_hud_enabled(0);
#ifdef MINENANO_TESTING
    voxel_renderer_set_fog_legacy(legacy);
#endif

    const size_t count = (size_t)size * (size_t)size;
    (void)printf("# fog report: %dx%d, seed 0x51ed2701, hud off, lighting on\n",
                 size, size);
    (void)printf("# fog law: %s\n",
                 legacy ? "PRE-PASS  fog = clamp(distance / fogEnd, 0, 1)"
                        : "SHIPPING  fog = 0 below 35% of fogEnd, then t*t "
                          "to 1 at fogEnd");
    if (fog_override > 0.0f) {
        (void)printf("# FOG DISTANCE EXPERIMENT: budget pinned to fog %.0f "
                     "(lod %.0f), steps 240; the shipping preset is NOT "
                     "changed\n", (double)fog_override, (double)fog_override);
    }
    (void)printf("# terrain pixels only; bands are colour distance (L1) from the "
                 "horizon colour:\n");
    (void)printf("#   washed <= %.0f  (the fog owns it)   clear >= %.0f  "
                 "(still its own material)\n", WASHED_DELTA, CLEAR_DELTA);
    (void)printf("# %-16s %7s %7s %7s %7s %7s %8s %8s %8s\n", "pose",
                 "fogEnd", "px", "washed", "mid", "clear", "silh", "near",
                 "far");

    const Pose *list = fog_override > 0.0f ? fog_experiment_poses : poses;
    const int list_count = fog_override > 0.0f ? FOG_EXPERIMENT_COUNT
                                               : POSE_COUNT;
    for (int i = 0; i < list_count; ++i) {
        const Pose *pose = &list[i];
        if (pose->scene && preview_setup_scene(&game, pose->scene) < 0) {
            (void)fprintf(stderr, "scene %s unavailable\n", pose->scene);
            continue;
        }
        game.settings.render_dist = pose->render_dist;
        if (fog_override > 0.0f) {
            /* Pin the budget so the preset cannot fight the experiment, with
               the texture cutoff tracking the fog exactly as the presets have
               it. Steps are high on purpose: the question is the fog distance,
               not the step budget. */
            voxel_renderer_set_ray_budget(240, fog_override, fog_override);
        }
        voxel_renderer_set_lod_enabled(1);
        voxel_renderer_draw(&fb, &game);

        int steps = 0;
        float fog_end = 0.0f, lod_distance = 0.0f;
        int skip = 0;
        voxel_renderer_calibrate_config(&steps, &fog_end, &lod_distance, &skip);

        voxel_renderer_get_landing_map(blocks, distances, cells, count);
        voxel_renderer_get_source_map(sources, count);
        memcpy(frame, fb.pixels, count * sizeof(uint32_t));

        /* The fog colour is the sky's horizon colour, and `voxel_sky_prepare`
           computes exactly that value for this day phase. Reading it from the
           frame instead — the first version sampled MISS pixels near the
           vertical middle — silently returned black on every pose that looks
           down, because those rows hold terrain and not sky, and a black
           "horizon colour" then classified the whole frame as unaffected. */
        VoxelSkyFrame sky;
        voxel_sky_prepare(game.day_phase, &sky);
        const double fog_r = (double)((sky.fog_color >> 16) & 0xffu);
        const double fog_g = (double)((sky.fog_color >> 8) & 0xffu);
        const double fog_b = (double)(sky.fog_color & 0xffu);

        size_t terrain = 0, washed = 0, mid = 0, clear = 0;
        double near_sum = 0.0, far_sum = 0.0;
        size_t near_n = 0, far_n = 0;
        double silhouette = 0.0;
        for (size_t p = 0; p < count; ++p) {
            const uint8_t src = sources[p];
            if (src != LOD_SOURCE_LOD0 && src != LOD_SOURCE_LOD1) continue;
            if (blocks[p] == BLOCK_AIR || !(distances[p] > 0.0f)) continue;
            const float d = distances[p];
            ++terrain;
            const double pr = (double)((frame[p] >> 16) & 0xffu);
            const double pg = (double)((frame[p] >> 8) & 0xffu);
            const double pb = (double)(frame[p] & 0xffu);
            const double colour_distance = fabs(pr - fog_r) + fabs(pg - fog_g) +
                                           fabs(pb - fog_b);
            if (colour_distance <= WASHED_DELTA) ++washed;
            else if (colour_distance >= CLEAR_DELTA) ++clear;
            else ++mid;
            const double l = luma(frame[p]);
            if (d <= fog_end * 0.25f) { near_sum += l; ++near_n; }
            else if (d >= fog_end * 0.75f) { far_sum += l; ++far_n; }
            /* Still distinguishable from the horizon colour? */
            if (colour_distance > SILHOUETTE_DELTA && (double)d > silhouette)
                silhouette = (double)d;
        }
        if (terrain == 0) {
            (void)printf("  %-16s %7.1f %7s\n", pose->name, (double)fog_end,
                         "no terrain");
            continue;
        }
        (void)printf("  %-16s %7.1f %7zu %6.1f%% %6.1f%% %6.1f%% %8.1f %8.1f "
                     "%8.1f\n",
                     pose->name, (double)fog_end, terrain,
                     100.0 * (double)washed / (double)terrain,
                     100.0 * (double)mid / (double)terrain,
                     100.0 * (double)clear / (double)terrain,
                     silhouette,
                     near_n ? near_sum / (double)near_n : 0.0,
                     far_n ? far_sum / (double)far_n : 0.0);
    }

    voxel_renderer_set_landing_map(0);
    voxel_renderer_set_source_map(0);
    game_free(&game);
    free(fb.pixels);
    return 0;
}
