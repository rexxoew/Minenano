/* Temporal LOD transition: the spatial A/B proves what the boundary looks
 * like; it does NOT prove what a player experiences walking across it. This
 * test measures the transition over time with a FIXED camera and a MOVING
 * boundary, which isolates the representation switch from camera parallax.
 *
 * Part 1 - transition magnitude. Two settled states of one pose:
 *   state A: window centred on chunk 26 -> detailed window ends x=464, ahead
 *            of the camera at x=438.5, so the look-ahead hand-off picks LOD1
 *   state B: window centred on chunk 27 -> detailed window ends x=480, so the
 *            same ray is drawn detailed
 * The settled frames are compared pixel by pixel: changed pixels, bbox, max
 * and mean delta. That is the "pop" a player sees when the boundary crosses.
 *
 * Part 2 - temporal determinism. The boundary is flipped A->B->A->B repeatedly
 * and the frame is captured after every step. Each transient frame must equal
 * reference A or reference B byte for byte: a fixed camera plus a deterministic
 * representation has no third image, and any third image is a real temporal
 * artefact (stale cache, torn hand-off, wrong edit ring state).
 *
 * Part 3 - fill latency. A fresh LOD cache is filled at the real device pace
 * (one fixed 16-column slice per frame; a chunk takes lod_slice_count() frames)
 * and every frame is compared against the all-haze and all-terrain references.
 * Pixels outside {haze, filled} are reported; the frame where the last haze
 * pixel disappears is the horizon fill latency in frames.
 *
 * Usage: test_lod_temporal [out_dir] [atlas]
 * Writes: lodtemp-refA.ppm, lodtemp-refB.ppm, lodtemp-fill-<n>.ppm (every 4th
 * frame of the fill ramp).
 */

#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition, ...) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: ", __FILE__, __LINE__); \
        (void)fprintf(stderr, __VA_ARGS__); \
        (void)fputc('\n', stderr); \
        return 1; \
    } \
} while (0)

#define FRAME_PIXELS (240u * 240u)

static Fbdev g_fb;
static uint32_t g_pixels[FRAME_PIXELS];
static char g_out_dir[300];

static void write_ppm(const char *path, const uint32_t *pixels) {
    FILE *file = fopen(path, "wb");
    if (!file) return;
    (void)fprintf(file, "P6\n240 240\n255\n");
    for (size_t i = 0; i < FRAME_PIXELS; ++i) {
        const unsigned char rgb[3] = {
            (unsigned char)(pixels[i] >> 16),
            (unsigned char)(pixels[i] >> 8),
            (unsigned char)pixels[i]};
        (void)fwrite(rgb, 1, sizeof(rgb), file);
    }
    (void)fclose(file);
}

typedef struct {
    int changed;
    int min_x, max_x, min_y, max_y;
    int max_delta;
    double mean_delta;
} FrameDiff;

static FrameDiff diff_frames(const uint32_t *a, const uint32_t *b) {
    FrameDiff d = {0, 240, -1, 240, -1, 0, 0.0};
    uint64_t sum = 0;
    for (size_t i = 0; i < FRAME_PIXELS; ++i) {
        const uint8_t *pa = (const uint8_t *)&a[i];
        const uint8_t *pb = (const uint8_t *)&b[i];
        int delta = 0;
        for (int c = 0; c < 3; ++c) {
            const int v = pa[c] > pb[c] ? pa[c] - pb[c] : pb[c] - pa[c];
            if (v > delta) delta = v;
        }
        if (delta > 0) {
            ++d.changed;
            sum += (uint64_t)delta;
            if (delta > d.max_delta) d.max_delta = delta;
            const int px = (int)(i % 240), py = (int)(i / 240);
            if (px < d.min_x) d.min_x = px;
            if (px > d.max_x) d.max_x = px;
            if (py < d.min_y) d.min_y = py;
            if (py > d.max_y) d.max_y = py;
        }
    }
    if (d.changed > 0) d.mean_delta = (double)sum / d.changed;
    return d;
}

static int frames_equal(const uint32_t *a, const uint32_t *b) {
    return memcmp(a, b, FRAME_PIXELS * sizeof(uint32_t)) == 0;
}

int main(int argc, char **argv) {
    (void)snprintf(g_out_dir, sizeof(g_out_dir), "%s", argc > 1 ? argv[1] : ".");
    if (argc > 2 && !voxel_renderer_load_atlas(argv[2])) return 3;
    g_fb.width = 240;
    g_fb.height = 240;
    g_fb.pixels = g_pixels;

    Game game;
    memset(&game, 0, sizeof(game));
    CHECK(game_alloc(&game), "game_alloc failed");
    CHECK(game_new_world(&game, 0x51ed2701u), "game_new_world failed");
    /* Creating a world requests the spawn window; the frame loop is what fills
       it. Pump it here (the one call that also settles the spawn and lets the
       renderer draw the world instead of the loading screen) before scanning
       the terrain below for a vantage point. */
    for (int i = 0; i < 400000; ++i)
        if (game_load_progress(&game) == WORLD_STEP_READY) break;
    /* A world opens beside a tree, not at the map centre, so the spawn window
       does not necessarily cover the scan box below. Request the window this
       test works in (chunk centre 26, the same one parts 1 and 2 use) and let
       it fill before reading terrain — an unloaded column reads as bedrock at
       the world ceiling and would fake a highest point. */
    world_request_window(game.world, 26, 26);
    for (int i = 0; i < 400000; ++i)
        if (world_stream_step(game.world) == WORLD_STEP_READY) break;

    /* Vantage pose, found from real terrain (same idea as render_preview's
       "worldgen" scene): stand on the highest column of the box and look at
       the lowest, so 40-100 blocks of relief are in view and the detailed/
       LOD1 edges of both window states (46 and 62 blocks ahead) cross visible
       slopes instead of a neighbouring hill's backside. */
    {
        int hi_x = 432, hi_z = 432, hi_h = -1;
        int lo_x = 432, lo_z = 432, lo_h = 1 << 30;
        for (int z = 404; z <= 460; z += 4)
            for (int x = 404; x <= 460; x += 4) {
                int h = 0;
                for (int y = WORLD_HEIGHT - 1; y >= 0; --y)
                    if (game_block(&game, x, y, z) != BLOCK_AIR) {
                        h = y;
                        break;
                    }
                if (h > hi_h) { hi_h = h; hi_x = x; hi_z = z; }
                if (h < lo_h) { lo_h = h; lo_x = x; lo_z = z; }
            }
        game.x = (float)hi_x + 0.5f;
        game.z = (float)hi_z + 0.5f;
        game.y = (float)hi_h + 1.05f + PLAYER_EYE_HEIGHT;
        game.yaw = atan2f((float)(lo_x - hi_x), (float)(lo_z - hi_z));
        game.pitch = -0.30f;
        game.day_phase = 0.5f;
        game.settings.render_dist = RENDER_DIST_FAR;
        (void)printf("vantage: (%.1f, %.1f) y=%.1f yaw=%.2f pitch=%.2f "
                     "(hi h=%d, lo at (%d,%d) h=%d)\n",
                     game.x, game.z, game.y, game.yaw, game.pitch, hi_h,
                     lo_x, lo_z, lo_h);
        /* Every render from here on shares this one LOD window, centred on
           the camera: ref_a, ref_b and the fill ramp must differ ONLY in the
           variable under test (the world window / the cache contents). */
        voxel_renderer_set_lod_enabled(1);
        if (game.lod) {
            lod_request_window(game.lod, (int)game.x, (int)game.z);
            for (int i = 0; i < 4096; ++i)
                if (!lod_stream_step(game.lod)) break;
        }
    }

    /* --------------------------------------------------------------- */
    /* Part 1: settled states A and B of one pose                       */
    /* --------------------------------------------------------------- */
    voxel_renderer_set_lod_enabled(1);
    static uint32_t ref_a[FRAME_PIXELS], ref_b[FRAME_PIXELS];

    world_request_window(game.world, 26, 26);
    for (int i = 0; i < 400000; ++i)
        if (world_stream_step(game.world) == WORLD_STEP_READY) break;
    world_request_window(game.world, 26, 26);
    for (int i = 0; i < 400000; ++i)
        if (world_stream_step(game.world) == WORLD_STEP_READY) break;
    voxel_renderer_draw(&g_fb, &game);
    memcpy(ref_a, g_pixels, sizeof(ref_a));
    {
        int ox, oz;
        world_window_origin(game.world, &ox, &oz);
        (void)printf("state A: window origin (%d,%d)\n", ox, oz);
    }
    char path[400];
    (void)snprintf(path, sizeof(path), "%s/lodtemp-refA.ppm", g_out_dir);
    write_ppm(path, ref_a);

    world_request_window(game.world, 27, 27);
    for (int i = 0; i < 400000; ++i)
        if (world_stream_step(game.world) == WORLD_STEP_READY) break;
    world_request_window(game.world, 27, 27);
    for (int i = 0; i < 400000; ++i)
        if (world_stream_step(game.world) == WORLD_STEP_READY) break;
    voxel_renderer_draw(&g_fb, &game);
    memcpy(ref_b, g_pixels, sizeof(ref_b));
    {
        int ox, oz;
        world_window_origin(game.world, &ox, &oz);
        (void)printf("state B: window origin (%d,%d)\n", ox, oz);
    }
    (void)snprintf(path, sizeof(path), "%s/lodtemp-refB.ppm", g_out_dir);
    write_ppm(path, ref_b);

    const FrameDiff magnitude = diff_frames(ref_a, ref_b);
    (void)printf("transition magnitude: %d changed pixels, bbox x %d..%d "
                 "y %d..%d, max delta %d, mean %.2f\n",
                 magnitude.changed, magnitude.min_x, magnitude.max_x,
                 magnitude.min_y, magnitude.max_y, magnitude.max_delta,
                 magnitude.mean_delta);

    /* --------------------------------------------------------------- */
    /* Part 2: temporal determinism across repeated boundary crossings  */
    /* --------------------------------------------------------------- */
    static const int sequence[8] = {27, 26, 27, 26, 27, 26, 27, 26};
    int third_image_frames = 0;
    for (int s = 0; s < 8; ++s) {
        const int centre = sequence[s];
        world_request_window(game.world, centre, centre);
        for (int i = 0; i < 400000; ++i)
            if (world_stream_step(game.world) == WORLD_STEP_READY) break;
        world_request_window(game.world, centre, centre);
        for (int i = 0; i < 400000; ++i)
            if (world_stream_step(game.world) == WORLD_STEP_READY) break;
        voxel_renderer_draw(&g_fb, &game);
        const uint32_t *reference =
            centre == 27 ? ref_b : ref_a;
        if (!frames_equal(g_pixels, reference)) {
            ++third_image_frames;
            (void)fprintf(stderr,
                          "  frame %d (centre %d) matches neither reference\n",
                          s, centre);
        }
    }
    (void)printf("temporal determinism: %d of 8 transient frames matched a "
                 "reference exactly\n", 8 - third_image_frames);
    CHECK(third_image_frames == 0,
          "%d transient frame(s) matched neither settled state: a third image "
          "exists in the transition", third_image_frames);

    /* --------------------------------------------------------------- */
    /* Part 3: horizon fill latency at the real one-chunk-per-frame pace */
    /* --------------------------------------------------------------- */
    lod_set_seed(game.lod, 0x51ed2701u);   /* drops every LOD chunk */
    voxel_renderer_set_lod_enabled(1);
    /* Part 2 left the world window on centre 26; ref_b is the centre-27
       state. Restore the window, refill the LOD cache completely, and only
       then re-render the settled reference. */
    world_request_window(game.world, 27, 27);
    for (int i = 0; i < 400000; ++i)
        if (world_stream_step(game.world) == WORLD_STEP_READY) break;
    world_request_window(game.world, 27, 27);
    for (int i = 0; i < 400000; ++i)
        if (world_stream_step(game.world) == WORLD_STEP_READY) break;
    lod_request_window(game.lod, (int)game.x, (int)game.z);
    for (int i = 0; i < 4096; ++i)
        if (!lod_stream_step(game.lod)) break;
    voxel_renderer_draw(&g_fb, &game);
    memcpy(ref_b, g_pixels, sizeof(ref_b));
    /* Now the timed ramp: drop the cache again and refill it at the real
       one-chunk-per-frame pace. */
    lod_set_seed(game.lod, 0x51ed2701u);
    lod_request_window(game.lod, (int)game.x, (int)game.z);
    voxel_renderer_draw(&g_fb, &game);
    static uint32_t fill_ref[FRAME_PIXELS];
    static uint32_t prev[FRAME_PIXELS];
    memcpy(fill_ref, g_pixels, sizeof(fill_ref));   /* the haze-ring state */
    memcpy(prev, g_pixels, sizeof(prev));
    int band_done_frame = -1, filled_max = 0, last_haze_frame = -1;
    int worst_step_pixels = 0, haze_final = 0;
    voxel_renderer_set_lod_enabled(1);
    const int fill_budget_frames =
        LOD1_CACHE_CHUNKS * lod_slice_count(game.lod) + 64;
    for (int frame = 0; frame < fill_budget_frames; ++frame) {
        /* The frame loop re-centres the LOD window every game_update; the
           fill is driven one chunk at a time from here. */
        lod_request_window(game.lod, (int)game.x, (int)game.z);
        (void)lod_stream_step(game.lod);   /* the frame loop's real pace */
        voxel_renderer_draw(&g_fb, &game);
        int haze = 0, filled = 0, neither = 0;
        for (size_t i = 0; i < FRAME_PIXELS; ++i) {
            if (g_pixels[i] == fill_ref[i]) ++haze;
            else if (g_pixels[i] == ref_b[i]) ++filled;
            else ++neither;
        }
        const FrameDiff step = diff_frames(prev, g_pixels);
        if (step.changed > worst_step_pixels)
            worst_step_pixels = step.changed;
        if (haze > 0) last_haze_frame = frame;
        haze_final = haze;
        if (frame % 16 == 0)
            (void)printf("  fill frame %2d: haze %5d, filled %5d, "
                         "neither %5d\n", frame, haze, filled, neither);
        if (frame % 4 == 0) {
            (void)snprintf(path, sizeof(path), "%s/lodtemp-fill-%02d.ppm",
                           g_out_dir, frame);
            write_ppm(path, g_pixels);
        }
        /* Band completion: every visible pixel matches either the empty or
           the filled reference (neither == 0) and at least one pixel has
           switched to the filled state. From here on the horizon can only
           match the settled state, which the final CHECK verifies. */
        if (filled > filled_max) filled_max = filled;
        if (band_done_frame < 0 && neither == 0 && filled > 0)
            band_done_frame = frame;
        memcpy(prev, g_pixels, sizeof(prev));
    }
    /* Like-for-like classification: the biggest single fill step measured
       against the settled boundary switch, the pop a walking player already
       gets. Under a quarter of it = smooth, at or under it = acceptable (the
       fill never flashes harder than the boundary itself), over = excessive. */
    const char *ramp_class;
    if (magnitude.changed <= 0) ramp_class = "flat";
    else if (100.0 * worst_step_pixels / magnitude.changed <= 25.0)
        ramp_class = "smooth";
    else if (worst_step_pixels <= magnitude.changed)
        ramp_class = "acceptable";
    else
        ramp_class = "excessive";
    (void)printf("horizon fill: band complete at frame %d (worst step %d px, "
                 "%.0f%% of the %d-px switch; %d px never left the empty "
                 "state: sky and beyond-cache) -> %s ramp\n",
                 band_done_frame, worst_step_pixels,
                 magnitude.changed > 0
                     ? 100.0 * worst_step_pixels / magnitude.changed
                     : 0.0,
                 magnitude.changed, last_haze_frame >= 0 ? haze_final : 0,
                 ramp_class);
    CHECK(band_done_frame >= 0 && band_done_frame <= fill_budget_frames,
          "the horizon band did not resolve within the complete-cache slice "
          "budget (%d frames): band_done_frame=%d",
          fill_budget_frames, band_done_frame);
    CHECK(memcmp(prev, ref_b, sizeof(prev)) == 0,
          "the filled horizon differs from the settled LOD1 reference: the "
          "cache fill did not reproduce the stable state");

    (void)printf("temporal LOD: magnitude %d px, determinism %d/8, band "
                 "complete at frame %d (%s ramp)\n", magnitude.changed,
                 8 - third_image_frames, band_done_frame, ramp_class);
    (void)puts("all temporal LOD checks passed");
    return 0;
}
