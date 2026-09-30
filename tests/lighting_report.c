#include "fbdev.h"
#include "game.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* BETA173 lighting pass 1: what the per-orientation factors actually do to a
 * frame, per face orientation.
 *
 * The claim under test is a claim about *received* luminance, and the eye
 * cannot read it off a PNG: the terrain poses are mixed, so "the sides look
 * darker" is an impression, not a datum. This program turns it into four
 * numbers per pose.
 *
 * It needs no new renderer instrumentation. The landing map's `cells` word
 * already carries the face the ray entered on — bits 24..25 are the axis and
 * bits 26..27 are `face_step + 1`, put there by the draw loop precisely
 * because "the face the ray entered on decides the lighting" — so a pixel can
 * be attributed to an orientation from data the renderer already publishes.
 *
 *   TOP      axis 1, step -1  (index 0)   the brightest face
 *   BOTTOM   axis 1, step +1  (index 2)   the darkest face
 *   SIDE_X   axis 0                       east/west
 *   SIDE_Z   axis 2                       north/south
 *
 * Fog is pinned off (`voxel_renderer_set_ray_budget` with a fog distance past
 * the ray budget) so the blend cannot mask the shading being measured. That is
 * a diagnostic override, the same one `-Fog` uses in the preview harness; the
 * gate captures keep the shipping fog.
 *
 * Only pixels that hit opaque terrain count: MISS is sky, HAZE is the fog
 * colour by construction, and WATER is a *composite* — the water surface
 * blended with whatever the re-cast found behind it, which is a different face
 * with a different orientation. Attributing a water pixel to the water
 * surface's orientation is wrong, and doing it silently is how a legitimate
 * change gets reported as a violation. Water is therefore its own bucket and
 * is excluded from the per-face means.
 *
 * Usage: lighting_report <atlas.ppm> [size] [pass1 0|1] [diff]
 *
 * With `diff`, each pose is drawn twice in the same process — once with each
 * factor set — and the two frames are compared per pixel and per face class.
 * That is what answers "did anything except the orientation factor move?": a
 * pixel whose class is TOP must be byte-identical, because the TOP factor is
 * 1.00 in both tables, and any TOP pixel that moved is a bug in the change
 * rather than a consequence of it.
 */

#define MAX_PIXELS (240 * 240)

static uint8_t blocks[MAX_PIXELS];
static float distances[MAX_PIXELS];
static uint32_t cells[MAX_PIXELS];
static uint8_t sources[MAX_PIXELS];
static uint32_t frame[MAX_PIXELS];

enum { FACE_TOP = 0, FACE_BOTTOM = 1, FACE_SIDE_X = 2, FACE_SIDE_Z = 3,
       FACE_COUNT = 4 };

typedef struct {
    const char *name;
    float yaw;
    float pitch;
    float day_phase;
    uint8_t render_dist;
    const char *scene;
} Pose;

/* The gate's terrain poses, plus a night and a dusk reading of the same
   viewpoint so the contrast claim is measured at three sun heights. The
   staged scenes place their own camera, which is what makes "the sides" mean
   something specific. */
static const Pose poses[] = {
    {"forest-day",   0.00f, -0.18f, 0.50f, RENDER_DIST_NORMAL, "forest"},
    {"mountain",     0.00f, -0.20f, 0.50f, RENDER_DIST_NORMAL, "overlook"},
    {"beach",        0.00f, -0.15f, 0.50f, RENDER_DIST_NORMAL, "beach"},
    {"grass-close",  0.00f, -0.30f, 0.50f, RENDER_DIST_NORMAL, "grass"},
    {"border",       0.00f, -0.15f, 0.50f, RENDER_DIST_NORMAL, "border"},
    {"water-sea",    0.00f, -0.15f, 0.50f, RENDER_DIST_NORMAL, "water"},
    {"sunset",       0.00f, -0.10f, 0.75f, RENDER_DIST_NORMAL, "overlook"},
    {"night",        0.00f, -0.10f, 0.00f, RENDER_DIST_NORMAL, "overlook"},
    {"terrain-spawn",0.00f, -0.18f, 0.35f, RENDER_DIST_NORMAL, NULL},
    {"terrain-far",  0.00f, -0.18f, 0.35f, RENDER_DIST_FAR,    NULL},
};
#define POSE_COUNT ((int)(sizeof(poses) / sizeof(poses[0])))

static double luma(uint32_t rgb) {
    const double r = (double)((rgb >> 16) & 0xffu);
    const double g = (double)((rgb >> 8) & 0xffu);
    const double b = (double)(rgb & 0xffu);
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        (void)fprintf(stderr, "usage: %s <atlas.ppm> [size] [pass1 0|1]\n",
                      argv[0]);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    int size = 240;
    if (argc > 2) {
        const int requested = atoi(argv[2]);
        if (requested >= 96 && requested <= 240) size = requested;
    }
    int pass1 = 1;
    if (argc > 3) pass1 = atoi(argv[3]) != 0;
    int diff_mode = 0;
    if (argc > 4 && strcmp(argv[4], "diff") == 0) diff_mode = 1;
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
    /* Shipping defaults, as `game_load_settings` sets them: functional lighting
       is on for a player, and a report that measured it off would describe a
       configuration nobody runs. */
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
    /* World pixels only: a HUD pixel is not a shaded world pixel. */
    voxel_renderer_set_hud_enabled(0);
    /* Pin the ray budget with the fog past the ray budget, so `fog` stays 0
       for every pixel the measurement keeps and the orientation factor is
       read directly. The texture cutoff follows the fog, as it does in the
       shipping presets, so the frame stays a real frame. */
    voxel_renderer_set_ray_budget(240, 1000.0f, 750.0f);
#ifdef MINENANO_TESTING
    voxel_renderer_set_face_shade_pass1(pass1);
#endif

    const size_t count = (size_t)size * (size_t)size;
    (void)printf("# lighting report: %dx%d, seed 0x51ed2701, fog pinned off, "
                 "hud off\n", size, size);
    if (diff_mode) {
        (void)printf("# diff mode: pass1 vs legacy in one process, same "
                     "camera per pose\n");
        (void)printf("# TOP factor is 1.00 in both sets, so TOP must not "
                     "move at all\n");
    } else {
        (void)printf("# factors: %s\n",
                     pass1 ? "pass1 top 1.00 / N-S 0.74 / E-W 0.58 / bottom 0.42"
                           : "legacy top 1.00 / N-S 0.84 / E-W 0.68 / bottom 0.52");
        (void)printf("# %-14s %7s %8s %8s %8s %8s %9s\n",
                     "pose", "pixels", "TOP", "SIDE_Z", "SIDE_X", "BOTTOM",
                     "TOP/BOT");
    }

    for (int i = 0; i < POSE_COUNT; ++i) {
        const Pose *pose = &poses[i];
        if (pose->scene) {
            if (preview_setup_scene(&game, pose->scene) < 0) {
                (void)fprintf(stderr, "scene %s unavailable\n", pose->scene);
                continue;
            }
        } else {
            game.yaw = pose->yaw;
            game.pitch = pose->pitch;
        }
        game.day_phase = pose->day_phase;
        game.settings.render_dist = pose->render_dist;
        voxel_renderer_set_lod_enabled(1);

        /* Measurement honours the command line; the diff forces both sets. */
#ifdef MINENANO_TESTING
        voxel_renderer_set_face_shade_pass1(diff_mode ? 1 : pass1);
#endif
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_get_landing_map(blocks, distances, cells, count);
        voxel_renderer_get_source_map(sources, count);
        memcpy(frame, fb.pixels, count * sizeof(uint32_t));

        double sum[FACE_COUNT];
        size_t n[FACE_COUNT];
        memset(sum, 0, sizeof(sum));
        memset(n, 0, sizeof(n));
        size_t shaded = 0;
        size_t water = 0;
        for (size_t p = 0; p < count; ++p) {
            const uint8_t src = sources[p];
            /* Sky, haze and water are not shaded by the orientation factor
               alone: see the note at the top of the file. */
            if (src == LOD_SOURCE_MISS || src == LOD_SOURCE_HAZE) continue;
            if (src == LOD_SOURCE_WATER) { ++water; continue; }
            ++shaded;
            const uint32_t cell = cells[p];
            const int axis = (int)((cell >> 24) & 0x3u);
            const int step1 = (int)((cell >> 26) & 0x3u);
            int face;
            if (axis == 1) face = step1 == 0 ? FACE_TOP : FACE_BOTTOM;
            else if (axis == 0) face = FACE_SIDE_X;
            else face = FACE_SIDE_Z;
            sum[face] += luma(frame[p]);
            ++n[face];
        }

        if (!diff_mode) {
            const double top = n[FACE_TOP] ? sum[FACE_TOP] / (double)n[FACE_TOP] : 0.0;
            const double bot = n[FACE_BOTTOM]
                                   ? sum[FACE_BOTTOM] / (double)n[FACE_BOTTOM]
                                   : 0.0;
            const double sz = n[FACE_SIDE_Z] ? sum[FACE_SIDE_Z] / (double)n[FACE_SIDE_Z] : 0.0;
            const double sx = n[FACE_SIDE_X] ? sum[FACE_SIDE_X] / (double)n[FACE_SIDE_X] : 0.0;
            (void)printf("  %-14s %7zu %8.2f %8.2f %8.2f %8.2f %9.2f\n",
                         pose->name, shaded, top, sz, sx, bot,
                         (top > 0.0 && bot > 0.0) ? top / bot : 0.0);
            (void)printf("  %-14s %7s %8s %8s %8s %8s %9s\n", "", "", "", "",
                         "", "", "(pixels per face)");
            (void)printf("  %-14s %7s %8zu %8zu %8zu %8zu   water %zu\n", "",
                         "", n[FACE_TOP], n[FACE_SIDE_Z], n[FACE_SIDE_X],
                         n[FACE_BOTTOM], water);
            continue;
        }

        /* Diff mode: draw the legacy frame over the same camera and compare. */
#ifdef MINENANO_TESTING
        voxel_renderer_set_face_shade_pass1(0);
#endif
        voxel_renderer_draw(&fb, &game);
        size_t moved[FACE_COUNT];
        size_t moved_sky = 0;
        size_t moved_water = 0;
        int worst[FACE_COUNT];
        int shown = 0;
        memset(moved, 0, sizeof(moved));
        memset(worst, 0, sizeof(worst));
        for (size_t p = 0; p < count; ++p) {
            const uint32_t a = frame[p];
            const uint32_t b = fb.pixels[p];
            if (a == b) continue;
            const uint8_t src = sources[p];
            if (src == LOD_SOURCE_MISS || src == LOD_SOURCE_HAZE) {
                ++moved_sky;
                continue;
            }
            /* Water is a composite of two surfaces, so it is allowed to move
               and is counted on its own line rather than as an orientation. */
            if (src == LOD_SOURCE_WATER) {
                ++moved_water;
                continue;
            }
            const uint32_t cell = cells[p];
            const int axis = (int)((cell >> 24) & 0x3u);
            const int step1 = (int)((cell >> 26) & 0x3u);
            int face;
            if (axis == 1) face = step1 == 0 ? FACE_TOP : FACE_BOTTOM;
            else if (axis == 0) face = FACE_SIDE_X;
            else face = FACE_SIDE_Z;
            ++moved[face];
            const int dr = abs((int)((a >> 16) & 0xffu) - (int)((b >> 16) & 0xffu));
            const int dg = abs((int)((a >> 8) & 0xffu) - (int)((b >> 8) & 0xffu));
            const int db = abs((int)(a & 0xffu) - (int)(b & 0xffu));
            const int d = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
            if (d > worst[face]) worst[face] = d;
            /* A TOP pixel must not move: the TOP factor is 1.00 in both sets.
               Print the first few so a movement has an identity instead of a
               hypothesis. */
            if (face == FACE_TOP && shown < 5) {
                ++shown;
                (void)printf("    TOP moved: px %zu block %u dist %.2f "
                             "axis %d step1 %d src %u pass1 %06x legacy %06x\n",
                             p, (unsigned)blocks[p], (double)distances[p],
                             axis, step1, (unsigned)src, a, b);
            }
        }
        (void)printf("  %-14s sky/haze moved %zu | water moved %zu | "
                     "TOP %zu (max %d) | SIDE_Z %zu (max %d) | "
                     "SIDE_X %zu (max %d) | BOTTOM %zu (max %d)\n",
                     pose->name, moved_sky, moved_water,
                     moved[FACE_TOP], worst[FACE_TOP],
                     moved[FACE_SIDE_Z], worst[FACE_SIDE_Z],
                     moved[FACE_SIDE_X], worst[FACE_SIDE_X],
                     moved[FACE_BOTTOM], worst[FACE_BOTTOM]);
#ifdef MINENANO_TESTING
        voxel_renderer_set_face_shade_pass1(1);
#endif
    }
    voxel_renderer_set_landing_map(0);
    voxel_renderer_set_source_map(0);
    game_free(&game);
    free(fb.pixels);
    return 0;
}
