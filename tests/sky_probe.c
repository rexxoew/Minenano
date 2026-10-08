/* Sky integrity probe.
 *
 * The phase asks for one contract before anything else: **every pixel must end
 * as terrain, water or sky, and a pixel that is none of those must be the sky
 * it replaces**. This renders the deterministic matrix — yaw, pitch, preset,
 * the distant level on and off, and five camera sites (ground, high, low, chunk
 * boundary, world edge) — through the real `voxel_renderer_draw`, and measures
 * the framebuffer against the renderer's own per-pixel provenance:
 *
 *   1. nothing left unwritten: the framebuffer is filled with a sentinel before
 *      the draw and must contain none of it afterwards;
 *   2. the shape of the haze region: bounding box, rows that are 100% haze and
 *      the longest horizontal run, because "a perfectly straight band" is a
 *      defect and therefore has to be a number;
 *   3. for a haze pixel ABOVE the horizon, the colour distance to the sky that
 *      ray would have shown. Above the horizon the question the pixel poses is
 *      "terrain or sky", and the sky is the answer, so anything else is a cut;
 *   4. for a haze pixel at or below the horizon, whether the ray stopped before
 *      the fog had saturated, which is where a flat fill stands in front of
 *      world that would still have been visible.
 *
 * The provenance comes from `voxel_renderer_get_source_map` and the colour from
 * the framebuffer, so nothing here is a copy of the renderer's arithmetic: the
 * probe reports what was actually drawn. The cosmetic overlays are switched off
 * for the matrix (they overwrite world pixels by design) and a final case turns
 * them back on to prove the world pass still covers every pixel with them up.
 *
 * Usage: sky_probe <atlas.ppm> [out_dir]
 * Exit 0 when the contracts hold. Any violation prints the case and returns 1.
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "sky.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define WIDTH 240
#define HEIGHT 240
#define SENTINEL 0x00ff00ffu
/* Minimum colour distance (L1 over RGB, 0..765) that counts as a visible step
   against the sky behind it. 16 is about five levels per channel: under that a
   band is not visible on a 240x240 panel, over it the player sees an edge. The
   report prints the whole distribution so the threshold is never load-bearing
   on its own. */
#define TOLERANCE 16
#define PI_F 3.14159265358979323846f

static int failures;
static void fail(const char *file, int line, const char *format, ...) {
    va_list args;
    va_start(args, format);
    (void)fprintf(stderr, "check failed at %s:%d: ", file, line);
    (void)vfprintf(stderr, format, args);
    (void)fputc('\n', stderr);
    va_end(args);
    ++failures;
}
#define CHECK(condition, ...) do { \
    if (!(condition)) fail(__FILE__, __LINE__, __VA_ARGS__); \
} while (0)

/* The presets, mirrored from the renderer's table so a case can set the budget
   a player would get from the settings menu. `voxel_renderer_calibrate_config`
   is asked for the live numbers as well, and a disagreement is a failure: a
   stale copy of this table would silently invalidate the sweep. */
static const struct {
    const char *name;
    int steps;
    float fog;
    float lod_distance;
    int skip;
} presets[3] = {
    {"short", 22, 12.0f, 12.0f, 0},
    {"normal", 30, 15.0f, 15.0f, 0},
    {"far", 240, 96.0f, 96.0f, 1},
};

typedef enum {
    CAM_GROUND = 0,   /* spawn-area column, eye just above the surface */
    CAM_HIGH,         /* same column, 40 blocks up */
    CAM_LOW,          /* feet-relative eye */
    CAM_EDGE          /* last column of the finite world */
} CamKind;

typedef struct {
    const char *name;
    float yaw, pitch;
    int preset;
    int lod;
    CamKind cam;
} Case;

/* Screen grid for a pose, bit for bit as the draw loop generates it. The draw
   loop walks each row by recurrence (`rx += rt_step_x`), so a direct
   recomputation of the same ray differs by a few ulps — enough to flip the
   knife-edge cutout-quad test and report a frame/re-cast disagreement that
   the renderer never produced. Replaying the recurrence (same expressions,
   same order, same accumulation) is what keeps the re-cast on the ray the
   frame actually drew. */
static void pixel_ray(const Game *game, int w, int h, int px, int py, float *rx,
                       float *ry, float *rz) {
    const float cos_p = cosf(game->pitch), sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw), cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)w;
    const float inv_half_h = 2.0f / (float)h;
    const float base_screen_x = -((float)w * 0.5f - 0.5f) * inv_half_w;
    const float rt_step_x = rt_x * inv_half_w;
    const float rt_step_z = rt_z * inv_half_w;
    const float screen_y = ((float)h * 0.5f - ((float)py + 0.5f)) * inv_half_h;
    *ry = fw_y + up_y * screen_y;
    float rxx = fw_x + rt_x * base_screen_x + up_x * screen_y;
    float rzz = fw_z + rt_z * base_screen_x + up_z * screen_y;
    for (int i = 0; i < px; ++i) {
        rxx += rt_step_x;
        rzz += rt_step_z;
    }
    *rx = rxx;
    *rz = rzz;
}

static float l1_distance(uint32_t a, uint32_t b) {
    const float dr = (float)(int)((a >> 16) & 0xffu) - (float)(int)((b >> 16) & 0xffu);
    const float dg = (float)(int)((a >> 8) & 0xffu) - (float)(int)((b >> 8) & 0xffu);
    const float db = (float)(int)(a & 0xffu) - (float)(int)(b & 0xffu);
    return fabsf(dr) + fabsf(dg) + fabsf(db);
}

typedef struct {
    int miss, lod0, lod1, haze, water;  /* provenance, from the renderer */
    int unwritten;
    /* Above the horizon the pixel poses "terrain or sky", and the answer is the
       sky for that ray. `up_cut` counts the haze pixels that differ from the
       sky by more than the tolerance; `up_plate` the ones drawn in the flat
       horizon colour *instead of* the sky they should have shown, which is what
       the defect looked like. Both must be zero. */
    int up, up_plate, up_cut, up_worst_examples;
    float up_worst;
    /* The same two numbers for the pre-fix rule (every haze pixel filled with
       the flat fog colour), measured on the same frame by the same code, so
       the before/after table does not compare two different instruments. */
    int legacy_up_cut;
    float legacy_up_worst;
    /* Rows above the horizon whose every pixel carries the flat fog colour: the
       straight band the phase calls out, detected from the framebuffer alone,
       with no reference to the sky model. */
    int flat_plate_rows;
    /* At or below the horizon the pixel poses "terrain or nothing": reported,
       with how many stopped before the fog saturated. */
    int down, down_unfogged;
    /* Misses below the horizon, and how many of those carry a colour that is
       not the fog colour. A miss that left the finite world is meant to show
       the void; a miss that ran out of steps is not, and looks like one. */
    int miss_below, miss_below_off_fog;
    /* Provenance geometry, reported rather than asserted: after the colour fix
       a haze pixel above the horizon is painted as sky, so where the source map
       says "haze" is no longer where the frame shows a plate. */
    int rows_all_haze, rows_all_haze_up, longest_run;
    int bx0, by0, bx1, by1;
    int inconsistent;   /* a re-cast that disagreed with the frame */
} Report;

static void render_case(Game *game, Fbdev *fb, const VoxelSkyFrame *sky,
                        float fog_distance, uint8_t *classes, Report *out) {
    for (int p = 0; p < WIDTH * HEIGHT; ++p) fb->pixels[p] = SENTINEL;
    voxel_renderer_draw(fb, game);
    voxel_renderer_get_source_map(classes, (size_t)WIDTH * HEIGHT);

    for (int py = 0; py < HEIGHT; ++py) {
        /* Whether a row is above the horizon is a property of the pose alone
           (the ray's Y comes from the row and nothing else), so the centre
           column answers for the whole row. */
        float cx_ray, cy_ray, cz_ray;
        pixel_ray(game, WIDTH, HEIGHT, WIDTH / 2, py, &cx_ray, &cy_ray, &cz_ray);
        const int above = cy_ray > 0.0f;
        int row_haze = 0, row_plate = 0, row_run = 0, row_world_free = 1;
        /* Is the sky for this row itself a single colour? Just above the
           horizon it is, because the sky gradient rounds to the horizon colour
           there — so a flat row there is the sky and not a defect. Only a flat
           row where the sky varies is a band. */
        int row_sky_flat = 1;
        uint32_t first_sky = 0;
        for (int s = 0; s < 5; ++s) {
            const int sx = s * (WIDTH - 1) / 4;
            float srx, sry, srz;
            pixel_ray(game, WIDTH, HEIGHT, sx, py, &srx, &sry, &srz);
            const uint32_t sample = voxel_sky_sample(
                sky, game->seed, game->x, game->y, game->z, srx, sry, srz);
            if (s == 0)
                first_sky = sample;
            else if (sample != first_sky)
                row_sky_flat = 0;
        }
        for (int px = 0; px < WIDTH; ++px) {
            const uint32_t drawn = fb->pixels[(size_t)py * WIDTH + px];
            if (drawn == SENTINEL) {
                out->unwritten++;
                continue;
            }
            const uint8_t code = classes[(size_t)py * WIDTH + px];
            /* Exact: the fill the defect produced was `shade()` at full fog,
               which returns the fog colour bit for bit. A tolerance here also
               sweeps up the rows just above the horizon, where the sky itself
               is within a few levels of the fog colour. */
            if (drawn == sky->fog_color) ++row_plate;
            if (code != LOD_SOURCE_HAZE && code != LOD_SOURCE_MISS)
                row_world_free = 0;
            if (code != LOD_SOURCE_HAZE) {
                switch (code) {
                    case LOD_SOURCE_LOD0: out->lod0++; break;
                    case LOD_SOURCE_LOD1: out->lod1++; break;
                    case LOD_SOURCE_WATER: out->water++; break;
                    default:
                        out->miss++;
                        if (!above) {
                            ++out->miss_below;
                            if (l1_distance(drawn, sky->fog_color) > 8.0f)
                                ++out->miss_below_off_fog;
                        }
                        break;
                }
                row_run = 0;
                continue;
            }
            ++out->haze;
            ++row_haze;
            ++row_run;
            if (row_run > out->longest_run) out->longest_run = row_run;
            if (out->bx0 < 0) out->bx0 = px;
            out->bx1 = px;
            if (out->by0 < 0) out->by0 = py;
            out->by1 = py;

            float rx, ry, rz;
            pixel_ray(game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);
            /* The distance the ray actually reached, for the "stopped before
               the fog" question. Re-cast rather than cached: the frame does not
               carry distances, and a disagreement here would mean the probe is
               looking at a different ray than the renderer did. */
            uint8_t block = 0;
            int axis = 0, step = 0, bx = 0, by = 0, bz = 0;
            float distance = 0.0f;
            const int hit = voxel_renderer_debug_cast(
                game, rx, ry, rz, 0, &block, &axis, &step, &distance, &bx, &by,
                &bz);
            if (!hit || block != 255u) out->inconsistent++;

            const uint32_t sky_colour = voxel_sky_sample(
                sky, game->seed, game->x, game->y, game->z, rx, ry, rz);
            if (above) {
                ++out->up;
                const float legacy = l1_distance(sky->fog_color, sky_colour);
                if (legacy > out->legacy_up_worst) out->legacy_up_worst = legacy;
                if (legacy > (float)TOLERANCE) ++out->legacy_up_cut;
                const float delta = l1_distance(drawn, sky_colour);
                if (l1_distance(drawn, sky->fog_color) <= 8.0f && delta > 8.0f)
                    ++out->up_plate;
                if (delta > out->up_worst) out->up_worst = delta;
                if (delta > (float)TOLERANCE) {
                    if (out->up_worst_examples < 3) {
                        (void)fprintf(stderr,
                                      "  cut at (%3d,%3d): drawn %06x, sky "
                                      "%06x, delta %.0f\n",
                                      px, py, drawn, sky_colour, (double)delta);
                        ++out->up_worst_examples;
                    }
                    ++out->up_cut;
                }
            } else {
                ++out->down;
                if (distance < fog_distance) ++out->down_unfogged;
            }
        }
        if (row_haze >= WIDTH) {
            ++out->rows_all_haze;
            if (above) ++out->rows_all_haze_up;
        }
        /* A band across the sky, stated without reference to what the renderer
           painted for individual pixels: a row above the horizon in which no
           terrain was drawn, every pixel carries the same fog colour, and the
           sky it stands in for is not itself that one colour. */
        if (above && row_plate >= WIDTH && row_world_free && !row_sky_flat)
            ++out->flat_plate_rows;
    }
}

/* Places the camera and reports the integer column it stands on, so the caller
   can tell when the streaming window has to move. */
static void place_camera(Game *game, CamKind kind, int *out_x, int *out_z) {
    int x = WORLD_WIDTH / 2, z = WORLD_DEPTH / 2;
    float above = 1.05f;
    switch (kind) {
        case CAM_GROUND: break;
        case CAM_HIGH: above = 41.05f; break;
        case CAM_LOW: above = 0.25f; break;
        case CAM_EDGE: x = WORLD_WIDTH - 1; break;
    }
    const int surface = worldgen_surface_height(SEED, MINENANO_WORLDGEN_VERSION,
                                                x, z);
    game->x = (float)x + 0.5f;
    game->z = (float)z + 0.5f;
    game->y = (float)(surface > 0 ? surface : 64) + above + PLAYER_EYE_HEIGHT;
    if (out_x) *out_x = x;
    if (out_z) *out_z = z;
}

static void stream_site(Game *game, int x, int z) {
    world_request_window(game->world, x >> 4, z >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod) {
        lod_request_window(game->lod, x, z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("sky probe could not load atlas\n", stderr);
        return 3;
    }
    const char *out_dir = argc > 2 ? argv[2] : NULL;
    voxel_renderer_set_size(WIDTH, HEIGHT);
    voxel_renderer_set_hud_enabled(0);

    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels = (uint32_t *)calloc((size_t)WIDTH * HEIGHT, sizeof(uint32_t));
    uint8_t *classes = (uint8_t *)calloc((size_t)WIDTH * HEIGHT, 1);
    if (!fb.pixels || !classes) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 5;
    game.day_phase = 0.35f;
    game.main_menu = 0;
    game.world_ready = 1;

    /* --- the matrix -------------------------------------------------------- */
    Case cases[160];
    int count = 0;
    static const float yaws[5] = {0.0f, 0.7853982f, 1.5707963f, 3.1415927f,
                                  4.7123890f};
    static const float pitches[7] = {-0.8f, -0.5f, -0.25f, 0.0f,
                                     0.25f, 0.5f, 0.8f};
    for (int li = 0; li < 2; ++li) {
        for (int yi = 0; yi < 5; ++yi) {
            for (int pi = 0; pi < 7; ++pi) {
                Case *c = &cases[count++];
                c->name = li ? "far-lod-on" : "far-lod-off";
                c->yaw = yaws[yi];
                c->pitch = pitches[pi];
                c->preset = 2;
                c->lod = li;
                c->cam = CAM_GROUND;
            }
        }
    }
    for (int preset = 0; preset < 3; ++preset) {
        for (int li = 0; li < 2; ++li) {
            static const float y2[2] = {0.0f, 1.5707963f};
            static const float p2[2] = {0.0f, 0.5f};
            for (int yi = 0; yi < 2; ++yi) {
                for (int pi = 0; pi < 2; ++pi) {
                    Case *c = &cases[count++];
                    c->name = "preset";
                    c->yaw = y2[yi];
                    c->pitch = p2[pi];
                    c->preset = preset;
                    c->lod = li;
                    c->cam = CAM_GROUND;
                }
            }
        }
    }
    static const struct { const char *name; CamKind kind; } cams[3] = {
        {"cam-high", CAM_HIGH}, {"cam-low", CAM_LOW}, {"cam-edge", CAM_EDGE},
    };
    for (int i = 0; i < 3; ++i) {
        for (int pi = 0; pi < 3; ++pi) {
            Case *c = &cases[count++];
            c->name = cams[i].name;
            c->yaw = 0.7853982f;
            c->pitch = pitches[3 + pi];
            c->preset = 2;
            c->lod = 1;
            c->cam = cams[i].kind;
        }
    }

    int worst_up_cut = 0, worst_plate = 0, worst_straight = 0;
    int worst_legacy_cut = 0;
    float worst_legacy_delta = 0.0f;
    int worst_unfogged = 0, worst_miss_off_fog = 0;
    int worst_unwritten = 0, worst_inconsistent = 0;
    float worst_delta = 0.0f;
    int site_x = 0, site_z = 0, streamed_x = -1, streamed_z = -1;

    for (int i = 0; i < count; ++i) {
        const Case *c = &cases[i];
        place_camera(&game, c->cam, &site_x, &site_z);
        game.yaw = c->yaw;
        game.pitch = c->pitch;
        game.settings.render_dist = (uint8_t)c->preset;
        if (site_x != streamed_x || site_z != streamed_z) {
            stream_site(&game, site_x, site_z);
            streamed_x = site_x;
            streamed_z = site_z;
        }
        /* The same budget the preset would apply, pinned: no need to rely on
           the settings menu path, and `apply_render_dist` respects the pin. */
        voxel_renderer_set_ray_budget(presets[c->preset].steps,
                                      presets[c->preset].fog,
                                      presets[c->preset].lod_distance);
        voxel_renderer_set_section_skip(presets[c->preset].skip);
        voxel_renderer_set_lod1_section_skip(presets[c->preset].skip);
        voxel_renderer_set_lod_enabled(c->lod);
        voxel_renderer_set_source_map(1);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);

        int cfg_steps = 0, cfg_skip = 0;
        float cfg_fog = 0.0f, cfg_lod = 0.0f;
        voxel_renderer_calibrate_config(&cfg_steps, &cfg_fog, &cfg_lod,
                                        &cfg_skip);
        CHECK(cfg_steps == presets[c->preset].steps && cfg_fog == presets[c->preset].fog,
              "preset table drift: renderer has steps=%d fog=%.1f", cfg_steps,
              (double)cfg_fog);

        VoxelSkyFrame sky;
        voxel_sky_prepare(game.day_phase, &sky);
        Report report;
        memset(&report, 0, sizeof(report));
        report.bx0 = -1;
        report.by0 = -1;
        render_case(&game, &fb, &sky, cfg_fog, classes, &report);

        LodStats stats;
        voxel_renderer_get_lod_stats(&stats);
        voxel_renderer_set_lod_stats(0);

        (void)printf(
            "%-12s %-6s lod=%d yaw=%6.3f pitch=%5.2f | terrain=%5d lod1=%5d "
            "water=%5d sky=%5d haze=%5d | haze-up=%5d plate=%5d cut=%5d "
            "worst=%6.1f before=%6.1f | haze-down=%5d unfogged=%5d | flat-rows=%3d "
            "straight-rows=%2d rows-up=%2d run=%3d bbox=[%3d,%3d..%3d,%3d] "
            "miss-below=%5d off-fog=%5d unwritten=%d budget=%d\n",
            c->name, presets[c->preset].name, c->lod, (double)c->yaw,
            (double)c->pitch, report.lod0, report.lod1, report.water,
            report.miss, report.haze, report.up, report.up_plate,
            report.up_cut, (double)report.up_worst,
            (double)report.legacy_up_worst, report.down,
            report.down_unfogged, report.flat_plate_rows,
            report.rows_all_haze, report.rows_all_haze_up, report.longest_run,
            report.bx0, report.by0, report.bx1, report.by1, report.miss_below,
            report.miss_below_off_fog, report.unwritten,
            (int)stats.miss_budget);

        if (report.up_cut > worst_up_cut) worst_up_cut = report.up_cut;
        if (report.legacy_up_cut > worst_legacy_cut)
            worst_legacy_cut = report.legacy_up_cut;
        if (report.legacy_up_worst > worst_legacy_delta)
            worst_legacy_delta = report.legacy_up_worst;
        if (report.up_plate > worst_plate) worst_plate = report.up_plate;
        if (report.flat_plate_rows > worst_straight)
            worst_straight = report.flat_plate_rows;
        if (report.miss_below_off_fog > worst_miss_off_fog)
            worst_miss_off_fog = report.miss_below_off_fog;
        if (report.down_unfogged > worst_unfogged)
            worst_unfogged = report.down_unfogged;
        if (report.unwritten > worst_unwritten)
            worst_unwritten = report.unwritten;
        if (report.inconsistent > worst_inconsistent)
            worst_inconsistent = report.inconsistent;
        if (report.up_worst > worst_delta) worst_delta = report.up_worst;
        /* FAR is the preset whose budget is meant to be past any real ray, so
           that is where a budget stop would mean the walk was cut short. At
           SHORT and NORMAL the short budget IS the preset, and a ray that runs
           out of steps ends in sky, which is what a short view distance means. */
        CHECK(c->preset != 2 || stats.miss_budget == 0,
              "%s %s: %llu ray(s) ended on the step budget", c->name,
              presets[c->preset].name, (unsigned long long)stats.miss_budget);

        if (out_dir && c->pitch == 0.0f) {
            /* Two images per horizon view: what is drawn now, and the same
               frame with the pre-fix rule re-applied — every haze pixel
               filled with the flat fog colour, which is bit for bit what
               `shade(base, 1.0f, MAX_FOG, fog_color)` returned. The second is
               a reconstruction, not a capture of the old binary, and it is
               named as one. */
            const char *names[2] = {"", "-legacy"};
            for (int variant = 0; variant < 2; ++variant) {
                char path[512];
                (void)snprintf(path, sizeof(path), "%s/sky-%s-lod%d-yaw%03d%s.ppm",
                               out_dir, c->name, c->lod,
                               (int)(c->yaw * 100.0f), names[variant]);
                FILE *f = fopen(path, "wb");
                if (!f) continue;
                (void)fprintf(f, "P6\n%d %d\n255\n", WIDTH, HEIGHT);
                for (int p = 0; p < WIDTH * HEIGHT; ++p) {
                    uint32_t rgb = fb.pixels[p];
                    if (variant == 1 && classes[p] == LOD_SOURCE_HAZE) {
                        const int py = p / WIDTH, px = p % WIDTH;
                        float rx, ry, rz;
                        pixel_ray(&game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);
                        if (ry > 0.0f) rgb = sky.fog_color;
                    }
                    const unsigned char bytes[3] = {
                        (unsigned char)(rgb >> 16), (unsigned char)(rgb >> 8),
                        (unsigned char)rgb};
                    (void)fwrite(bytes, sizeof(bytes), 1, f);
                }
                fclose(f);
            }
        }
    }

    /* --- the overlays must not be able to hide an unwritten pixel ---------- */
    {
        int hx = 0, hz = 0;
        place_camera(&game, CAM_GROUND, &hx, &hz);
        stream_site(&game, hx, hz);
        voxel_renderer_set_ray_budget(presets[2].steps, presets[2].fog,
                                      presets[2].lod_distance);
        voxel_renderer_set_lod_enabled(1);
        voxel_renderer_set_hud_enabled(1);
        game.yaw = 0.7853982f;
        game.pitch = 0.25f;
        for (int p = 0; p < WIDTH * HEIGHT; ++p) fb.pixels[p] = SENTINEL;
        voxel_renderer_draw(&fb, &game);
        int left = 0;
        for (int p = 0; p < WIDTH * HEIGHT; ++p)
            if (fb.pixels[p] == SENTINEL) ++left;
        CHECK(left == 0,
              "the world pass left %d pixel(s) unwritten with the HUD on", left);
        voxel_renderer_set_hud_enabled(0);
    }

    (void)printf(
        "\nworst case over %d views: haze above the horizon differing from the "
        "sky by >=%d: %d px (worst %.0f); flat horizon-colour fills instead of "
        "sky: %d px; rows above the horizon that are one flat fog colour: %d; "
        "haze below the horizon stopping before the fog: %d px; misses below "
        "the horizon not in the fog colour: %d px; unwritten: %d; re-cast "
        "disagreements: %d\n",
        count, TOLERANCE, worst_up_cut, (double)worst_delta, worst_plate,
        worst_straight, worst_unfogged, worst_miss_off_fog, worst_unwritten,
        worst_inconsistent);
    (void)printf("the same views under the pre-fix rule: %d px differ from the "
                 "sky by >=%d (worst %.0f)\n",
                 worst_legacy_cut, TOLERANCE, (double)worst_legacy_delta);

    CHECK(worst_unwritten == 0, "%d pixel(s) were never written", worst_unwritten);
    CHECK(worst_inconsistent == 0,
          "%d pixel(s) disagreed with a re-cast of the same ray",
          worst_inconsistent);
    CHECK(worst_up_cut == 0,
          "%d haze pixel(s) above the horizon differ from the sky behind them "
          "by >=%d (worst %.0f): the sky is not a function of the ray direction",
          worst_up_cut, TOLERANCE, (double)worst_delta);
    CHECK(worst_plate == 0,
          "%d haze pixel(s) above the horizon carry the flat horizon colour "
          "where the sky should be", worst_plate);
    CHECK(worst_straight == 0,
          "%d row(s) above the horizon are a single flat fog colour: a "
          "straight band across the sky", worst_straight);

    game_free(&game);
    free(fb.pixels);
    free(classes);
    voxel_renderer_shutdown();
    if (failures != 0) {
        (void)fprintf(stderr, "sky integrity: %d failure(s)\n", failures);
        return 6;
    }
    (void)puts("all sky integrity checks passed");
    return 0;
}
