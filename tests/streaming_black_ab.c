/*
 * Transient black-region streaming gate. Build only with MINENANO_TESTING; the
 * magenta marker and unloaded void-fog switch are absent from release builds.
 *
 * Usage: streaming_black_ab <atlas.ppm> <output-dir> [frames-per-leg]
 * Runs the same fixed-seed sprint route with scheduler OFF and ON. It renders
 * every route frame, captures a three-frame ring around the first frame with
 * at least eight exact-black pixels, then renders that same game state as
 * BLOCK_UNLOADED magenta and as normal haze without void darkening.
 *
 * Exit code 0 only when neither arm rendered an exact-black pixel: this is the
 * permanent regression gate for the LOD1 cutout-alpha fix (the route's frame
 * 272 reproduced the artifact before it), wired into run.ps1 -Deep and
 * run.sh. A failing run still prints every capture and per-pixel detail it
 * collected so the cause stays diagnosable.
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <direct.h>
#define DIAG_MKDIR(path) _mkdir(path)
#define DIAG_SETENV(name, value) _putenv_s(name, value)
#else
#include <sys/stat.h>
#define DIAG_MKDIR(path) mkdir(path, 0755)
#define DIAG_SETENV(name, value) setenv(name, value, 1)
#endif

#define DIAG_W 120
#define DIAG_H 120
#define DIAG_PIXELS ((size_t)DIAG_W * DIAG_H)
#define RING_COUNT 3
#define LEG_FRAMES_DEFAULT 1300
#define BLACK_EVENT_MIN 8

typedef struct {
    int frame;
    uint32_t *pixels;
} RingFrame;

typedef struct {
    int first_event;
    int event_frame;
    int event_black_pixels;
    int event_haze_black_pixels;
    int marker_hits;
    int no_void_lifted;
    int max_black_pixels;
    int black_frames;
    int black_streak;
    int max_black_streak;
    int loading_frames;
    int frame_count;
    int crossings;
    double walked;
} ArmStats;

static int make_dir(const char *path) {
    if (DIAG_MKDIR(path) == 0) return 1;
#if defined(_WIN32)
    return errno == EEXIST;
#else
    return errno == EEXIST;
#endif
}

static int write_ppm(const char *path, const uint32_t *pixels) {
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    (void)fprintf(file, "P6\n%d %d\n255\n", DIAG_W, DIAG_H);
    for (size_t i = 0; i < DIAG_PIXELS; ++i) {
        const unsigned char rgb[3] = {
            (unsigned char)(pixels[i] >> 16),
            (unsigned char)(pixels[i] >> 8),
            (unsigned char)pixels[i]};
        if (fwrite(rgb, sizeof(rgb), 1, file) != 1) {
            fclose(file);
            return 0;
        }
    }
    return fclose(file) == 0;
}

static int write_named_frame(const char *dir, const char *tag, int frame,
                             const uint32_t *pixels) {
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/%s-f%05d.ppm", dir, tag, frame);
    return write_ppm(path, pixels);
}

static const char *column_state_name(int state) {
    switch (state) {
    case WORLD_CHUNK_EMPTY: return "EMPTY";
    case WORLD_CHUNK_LOADING: return "LOADING";
    case WORLD_CHUNK_READY: return "READY";
    default: return "OUTSIDE";
    }
}

static const char *lod_state_name(int state) {
    switch (state) {
    case LOD1_CHUNK_REQUESTED: return "REQUESTED";
    case LOD1_CHUNK_GENERATING: return "GENERATING";
    case LOD1_CHUNK_COMPLETE: return "COMPLETE";
    default: return "OUTSIDE";
    }
}

static int rgb_is_black(uint32_t color) { return (color & 0xFFFFFFu) == 0; }

static int rgb_is_near_black(uint32_t color) {
    const unsigned r = (color >> 16) & 255u;
    const unsigned g = (color >> 8) & 255u;
    const unsigned b = color & 255u;
    return r <= 8u && g <= 8u && b <= 8u;
}

static void print_pixel_details(const Game *game, int frame,
                                const uint32_t *normal,
                                const uint32_t *magenta,
                                const uint32_t *no_void,
                                const uint8_t *source,
                                const uint8_t *blocks,
                                const float *distance,
                                const uint32_t *cells,
                                const float *ray_ry,
                                int limit) {
    int printed = 0;
    for (int y = 0; y < DIAG_H && printed < limit; ++y) {
        for (int x = 0; x < DIAG_W && printed < limit; ++x) {
            const size_t i = (size_t)y * DIAG_W + (size_t)x;
            if (!rgb_is_black(normal[i])) continue;
            const int cell_x = (int)(cells[i] & 0x1ffu) * 2;
            const int cell_y = (int)((cells[i] >> 9) & 0x3fu) * 2;
            const int cell_z = (int)((cells[i] >> 15) & 0x1ffu) * 2;
            int sections_ready = 0, lod_next = 0, lod_count = 0;
            const int world_state = game->world
                ? world_debug_column_state(game->world, cell_x >> 4,
                                           cell_z >> 4, &sections_ready)
                : -1;
            const int lod_state = game->lod
                ? lod1_debug_chunk_state(game->lod, cell_x >> 5,
                                         cell_z >> 5, &lod_next, &lod_count)
                : -1;
            (void)printf("black pixel frame=%d xy=(%d,%d) world=(%d,%d,%d) "
                         "chunk=(%d,%d) section=%d source=%u block=%u "
                         "distance=%.3f ry=%.5f world_column=%s sections=%d "
                         "lod=%s cursor=%d/%d magenta=%s normal=#%06x "
                         "no_void=#%06x\n",
                         frame, x, y, cell_x, cell_y, cell_z,
                         cell_x >> 4, cell_z >> 4, cell_y >> 4,
                         (unsigned)source[i], (unsigned)blocks[i],
                         (double)distance[i], (double)ray_ry[i],
                         column_state_name(world_state), sections_ready,
                         lod_state_name(lod_state), lod_next, lod_count,
                         magenta[i] == 0xFF00FFu ? "YES" : "NO",
                         (unsigned)(normal[i] & 0xFFFFFFu),
                         (unsigned)(no_void[i] & 0xFFFFFFu));
            ++printed;
        }
    }
}

static void run_arm(int phased, const char *arm_name, const char *out_root,
                    int leg_frames, uint32_t *frame_pixels,
                    uint32_t *normal_pixels,
                    uint32_t *magenta_pixels, uint32_t *no_void_pixels,
                    uint8_t *source, uint8_t *blocks, float *distance,
                    uint32_t *cells, float *ray_ry, RingFrame ring[RING_COUNT],
                    ArmStats *stats) {
    char out_dir[512], save_dir[512];
    (void)snprintf(out_dir, sizeof(out_dir), "%s/%s", out_root, arm_name);
    (void)snprintf(save_dir, sizeof(save_dir), "%s/save-%s", out_root,
                   arm_name);
    if (!make_dir(out_dir) || !make_dir(save_dir)) {
        (void)fprintf(stderr, "could not create %s or %s\n", out_dir,
                      save_dir);
        exit(20);
    }
    if (DIAG_SETENV("MINENANO_SAVE_DIR", save_dir) != 0) {
        (void)fprintf(stderr, "could not set MINENANO_SAVE_DIR\n");
        exit(21);
    }

    world_set_scheduler_phased(phased);
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) {
        (void)fprintf(stderr, "arm %s could not create game\n", arm_name);
        exit(22);
    }
    (void)game_set_lod2_enabled(&game, 0);
    if (!game_new_world(&game, 0x51ed2701u)) {
        (void)fprintf(stderr, "arm %s could not create world\n", arm_name);
        exit(22);
    }
    game_set_game_mode(&game, GAME_MODE_CREATIVE);
    game.settings.render_dist = RENDER_DIST_FAR;
    game.day_phase = 0.5f;

    int boot_steps = 0;
    while (!game.world_ready && boot_steps < 20000) {
        const WorldStepResult result = game_load_progress(&game);
        if (result == WORLD_STEP_ERROR) break;
        ++boot_steps;
    }
    if (!game.world_ready) {
        (void)fprintf(stderr, "arm %s failed to finish boot after %d steps\n",
                      arm_name, boot_steps);
        exit(23);
    }
    (void)printf("arm=%s scheduler=%s boot_steps=%d start=(%.2f,%.2f,%.2f) "
                 "yaw=%.4f pitch=%.4f\n",
                 arm_name, phased ? "ON" : "OFF", boot_steps,
                 (double)game.x, (double)game.y, (double)game.z,
                 (double)game.yaw, (double)game.pitch);

    Fbdev fb = {0};
    fb.width = DIAG_W;
    fb.height = DIAG_H;
    fb.pixels = frame_pixels;
    voxel_renderer_set_size(DIAG_W, DIAG_H);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_source_map(1);
    voxel_renderer_set_landing_map(1);
    voxel_renderer_set_unloaded_diagnostic(VOXEL_UNLOADED_DIAG_OFF);

    memset(stats, 0, sizeof(*stats));
    stats->first_event = -1;
    GameIoStats io_start = {0}, io_end = {0};
    game_io_stats(&game, &io_start);
    int old_ox = -1, old_oz = -1;
    world_window_origin(game.world, &old_ox, &old_oz);
    for (int i = 0; i < RING_COUNT; ++i) ring[i].frame = -1;
    int post_capture_left = 0;
    for (int frame = 0; frame < leg_frames * 4; ++frame) {
        int leg = frame / leg_frames;
        if (leg > 3) leg = 3;
        static const float yaws[4] = {
            1.570796327f, -1.570796327f, 0.0f, 3.141592654f};
        game.yaw = yaws[leg];
        const float before_x = game.x, before_z = game.z;
        const uint32_t held = INPUT_FORWARD | INPUT_SPRINT;
        game_update(&game, held, 0, 1.0f / 60.0f);
        (void)game_load_progress(&game);
        const double moved = hypot((double)(game.x - before_x),
                                   (double)(game.z - before_z));
        stats->walked += moved;
        if (game.loading_window) ++stats->loading_frames;
        int ox = -1, oz = -1;
        world_window_origin(game.world, &ox, &oz);
        if (ox != old_ox || oz != old_oz) {
            ++stats->crossings;
            old_ox = ox;
            old_oz = oz;
        }

        voxel_renderer_draw(&fb, &game);
        memcpy(normal_pixels, fb.pixels, DIAG_PIXELS * sizeof(uint32_t));
        memcpy(ring[frame % RING_COUNT].pixels, normal_pixels,
               DIAG_PIXELS * sizeof(uint32_t));
        ring[frame % RING_COUNT].frame = frame;
        ++stats->frame_count;
        int black = 0, near_black = 0, haze_black = 0;
        for (size_t i = 0; i < DIAG_PIXELS; ++i) {
            if (rgb_is_black(normal_pixels[i])) {
                ++black;
                if (source[i] == LOD_SOURCE_HAZE) ++haze_black;
            }
            if (rgb_is_near_black(normal_pixels[i])) ++near_black;
        }
        if (black > stats->max_black_pixels)
            stats->max_black_pixels = black;
        if (black > 0) {
            ++stats->black_frames;
            ++stats->black_streak;
            if (stats->black_streak > stats->max_black_streak)
                stats->max_black_streak = stats->black_streak;
        } else {
            stats->black_streak = 0;
        }

        if (stats->first_event < 0 && black >= BLACK_EVENT_MIN) {
            stats->first_event = frame;
            stats->event_frame = frame;
            stats->event_black_pixels = black;
            stats->event_haze_black_pixels = haze_black;
            (void)write_named_frame(out_dir, "normal", frame, normal_pixels);
            for (int back = RING_COUNT; back >= 1; --back) {
                const int prior = frame - back;
                if (prior < 0) continue;
                RingFrame *saved = &ring[prior % RING_COUNT];
                if (saved->frame == prior)
                    (void)write_named_frame(out_dir, "before", prior,
                                            saved->pixels);
            }

            voxel_renderer_set_unloaded_diagnostic(
                VOXEL_UNLOADED_DIAG_MAGENTA);
            voxel_renderer_draw(&fb, &game);
            memcpy(magenta_pixels, fb.pixels, DIAG_PIXELS * sizeof(uint32_t));
            for (size_t i = 0; i < DIAG_PIXELS; ++i)
                if (rgb_is_black(normal_pixels[i]) &&
                    magenta_pixels[i] == 0xFF00FFu)
                    ++stats->marker_hits;
            (void)write_named_frame(out_dir, "unloaded-magenta", frame,
                                    magenta_pixels);

            voxel_renderer_set_unloaded_diagnostic(
                VOXEL_UNLOADED_DIAG_NO_VOID_DARKENING);
            voxel_renderer_draw(&fb, &game);
            memcpy(no_void_pixels, fb.pixels, DIAG_PIXELS * sizeof(uint32_t));
            for (size_t i = 0; i < DIAG_PIXELS; ++i)
                if (rgb_is_black(normal_pixels[i]) && no_void_pixels[i] != 0)
                    ++stats->no_void_lifted;
            (void)write_named_frame(out_dir, "unloaded-no-void", frame,
                                    no_void_pixels);

            voxel_renderer_get_source_map(source, DIAG_PIXELS);
            voxel_renderer_get_landing_map(blocks, distance, cells,
                                           DIAG_PIXELS);
            voxel_renderer_get_ray_ry_map(ray_ry, DIAG_PIXELS);
            (void)printf("EVENT arm=%s frame=%d black=%d near_black=%d "
                         "haze_black=%d magenta_same_pixel=%d "
                         "no_void_lifted=%d bbox=",
                         arm_name, frame, black, near_black, haze_black,
                         stats->marker_hits, stats->no_void_lifted);
            int min_x = DIAG_W, min_y = DIAG_H, max_x = -1, max_y = -1;
            for (int y = 0; y < DIAG_H; ++y)
                for (int x = 0; x < DIAG_W; ++x)
                         if (rgb_is_black(normal_pixels[(size_t)y * DIAG_W + x])) {
                        if (x < min_x) min_x = x;
                        if (x > max_x) max_x = x;
                        if (y < min_y) min_y = y;
                        if (y > max_y) max_y = y;
                    }
            (void)printf("%d,%d..%d,%d\n", min_x, min_y, max_x, max_y);
            print_pixel_details(&game, frame, normal_pixels, magenta_pixels,
                                no_void_pixels, source, blocks, distance,
                                cells, ray_ry, 16);
            post_capture_left = RING_COUNT;
            voxel_renderer_set_unloaded_diagnostic(
                VOXEL_UNLOADED_DIAG_OFF);
        } else if (post_capture_left > 0) {
            (void)write_named_frame(out_dir, "after", frame, frame_pixels);
            --post_capture_left;
        }
    }
    game_io_stats(&game, &io_end);
    (void)printf("SUMMARY arm=%s scheduler=%s frames=%d walked=%.2f "
                 "window_shifts=%d loading_frames=%d black_frames=%d "
                 "max_black_pixels=%d max_black_streak=%d first_black=%d "
                 "event_black=%d event_haze_black=%d event_magenta=%d "
                 "event_no_void_lifted=%d io_read=%llu io_write=%llu "
                 "io_fsync=%llu io_session_max_ms_including_boot=%.3f\n",
                 arm_name, phased ? "ON" : "OFF", stats->frame_count,
                 stats->walked, stats->crossings, stats->loading_frames,
                 stats->black_frames, stats->max_black_pixels,
                 stats->max_black_streak, stats->first_event,
                 stats->event_black_pixels, stats->event_haze_black_pixels,
                 stats->marker_hits, stats->no_void_lifted,
                 (unsigned long long)(io_end.reads - io_start.reads),
                 (unsigned long long)(io_end.writes - io_start.writes),
                 (unsigned long long)(io_end.fsyncs - io_start.fsyncs),
                 (double)io_end.max_stall_ns / 1000000.0);
    game_free(&game);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        (void)fprintf(stderr,
                      "usage: %s <atlas.ppm> <output-dir> [frames-per-leg]\n",
                      argv[0]);
        return 2;
    }
    int leg_frames = argc > 3 ? atoi(argv[3]) : LEG_FRAMES_DEFAULT;
    if (leg_frames < 10) leg_frames = 10;
    if (leg_frames > 10000) leg_frames = 10000;
    if (!make_dir(argv[2])) {
        (void)fprintf(stderr, "could not create output root %s\n", argv[2]);
        return 3;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        (void)fprintf(stderr, "could not load atlas %s\n", argv[1]);
        return 4;
    }
    uint32_t *frame_pixels = (uint32_t *)calloc(DIAG_PIXELS, sizeof(uint32_t));
    uint32_t *magenta_pixels =
        (uint32_t *)calloc(DIAG_PIXELS, sizeof(uint32_t));
    uint32_t *normal_pixels =
        (uint32_t *)calloc(DIAG_PIXELS, sizeof(uint32_t));
    uint32_t *no_void_pixels =
        (uint32_t *)calloc(DIAG_PIXELS, sizeof(uint32_t));
    uint8_t *source = (uint8_t *)calloc(DIAG_PIXELS, sizeof(uint8_t));
    uint8_t *blocks = (uint8_t *)calloc(DIAG_PIXELS, sizeof(uint8_t));
    float *distance = (float *)calloc(DIAG_PIXELS, sizeof(float));
    uint32_t *cells = (uint32_t *)calloc(DIAG_PIXELS, sizeof(uint32_t));
    float *ray_ry = (float *)calloc(DIAG_PIXELS, sizeof(float));
    RingFrame ring[RING_COUNT] = {{0}};
    for (int i = 0; i < RING_COUNT; ++i)
        ring[i].pixels = (uint32_t *)calloc(DIAG_PIXELS, sizeof(uint32_t));
    if (!frame_pixels || !normal_pixels || !magenta_pixels ||
        !no_void_pixels || !source ||
        !blocks || !distance || !cells || !ray_ry || !ring[0].pixels ||
        !ring[1].pixels || !ring[2].pixels)
        return 5;

    (void)printf("streaming black A/B; route seed=0x51ed2701; resolution=%dx%d; "
                 "legs=%d frames\n",
                 DIAG_W, DIAG_H, leg_frames);
    ArmStats off, on;
    run_arm(0, "scheduler-off", argv[2], leg_frames, frame_pixels,
            normal_pixels,
            magenta_pixels, no_void_pixels, source, blocks, distance, cells,
            ray_ry, ring, &off);
    run_arm(1, "scheduler-on", argv[2], leg_frames, frame_pixels,
            normal_pixels,
            magenta_pixels, no_void_pixels, source, blocks, distance, cells,
            ray_ry, ring, &on);
    voxel_renderer_shutdown();
    for (int i = 0; i < RING_COUNT; ++i) free(ring[i].pixels);
    free(ray_ry);
    free(cells);
    free(distance);
    free(blocks);
    free(source);
    free(no_void_pixels);
    free(magenta_pixels);
    free(normal_pixels);
    free(frame_pixels);
    const int black_seen = off.black_frames != 0 || on.black_frames != 0 ||
                           off.max_black_pixels != 0 ||
                           on.max_black_pixels != 0;
    (void)printf("streaming black gate: %s (black_frames off=%d on=%d)\n",
                 black_seen ? "FAIL" : "PASS", off.black_frames,
                 on.black_frames);
    return black_seen ? 1 : 0;
}
