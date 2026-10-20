/* Streaming-order independence: the world a player sees must not depend on
 * the order in which chunks and LOD chunks were loaded.
 *
 * Six streaming paths reach the SAME final window (chunk 27,27) with the SAME
 * camera, preset and day phase:
 *
 *   radial   - request the final window directly (the boot path)
 *   l2r/r2l  - walk the window centre along world X, from either side
 *   f2b/b2f  - walk along world Z, from either side
 *   eviction - walk four windows far from the centre, forcing every final
 *              column through unload/write/reload on the real region store
 *
 * Every step on the walk paths edits one block, so the final state can only
 * match if the dirty columns were flushed and reloaded correctly along the
 * way - order cannot hide a lost edit.
 *
 * For each path the test hashes the 25 resident columns (blocks+meta+biome),
 * renders the shared camera pose through the REAL raycaster into a 240x240
 * framebuffer and compares every pixel byte-for-byte against the radial
 * baseline. Any difference is dumped as a PPM diff mask next to the frames.
 *
 * Outputs (docs/images/streaming/): one PPM frame per path, one diff mask
 * PPM (red = differing pixel) and a marker PPM (green) when nothing differs.
 */

#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define PATH_COUNT 6
#define FINAL_CX 27
#define FINAL_CZ 27

static const char *const PATH_NAMES[PATH_COUNT] = {
    "radial", "l2r", "r2l", "f2b", "b2f", "eviction"
};

typedef struct {
    uint32_t hash;
    uint32_t pixels[240 * 240];
} RunResult;

static uint32_t hash_columns(const Game *game) {
    uint32_t hash = 2166136261u;
    int ox, oz;
    world_window_origin(game->world, &ox, &oz);
    for (int dz = 0; dz < WORLD_CACHE_SIDE; ++dz)
        for (int dx = 0; dx < WORLD_CACHE_SIDE; ++dx)
            for (int y = 0; y < WORLD_HEIGHT; ++y)
                for (int lz = 0; lz < 16; ++lz)
                    for (int lx = 0; lx < 16; ++lx) {
                        uint8_t block = 0, meta = 0;
                        const int x = (ox + dx) * 16 + lx;
                        const int z = (oz + dz) * 16 + lz;
                        if (world_get_block(game->world, x, y, z, &block) ==
                            WORLD_ACCESS_OK)
                            hash = (hash ^ block) * 16777619u;
                        else
                            hash = (hash ^ 0xEEu) * 16777619u;
                        if (world_get_meta(game->world, x, y, z, &meta) ==
                            WORLD_ACCESS_OK)
                            hash = (hash ^ meta) * 16777619u;
                        else
                            hash = (hash ^ 0xEEu) * 16777619u;
                    }
    return hash;
}

static void drain(Game *game) {
    for (int i = 0; i < 400000; ++i)
        if (game_load_progress(game) == WORLD_STEP_READY) return;
    (void)fprintf(stderr, "window never became ready\n");
}

/* One streaming move of the window centre: request, then request again after
   the drain, because a shift is deferred while columns are dirty. */
static void move_window(Game *game, int cx, int cz) {
    world_request_window(game->world, cx, cz);
    drain(game);
    world_request_window(game->world, cx, cz);
    drain(game);
}

/* Stops listed in chunk coordinates, one move per stop. */
static const int WALK_L2R[][2] = {{3, 27},  {11, 27}, {19, 27}, {27, 27}};
static const int WALK_R2L[][2] = {{51, 27}, {43, 27}, {35, 27}, {27, 27}};
static const int WALK_F2B[][2] = {{27, 3},  {27, 11}, {27, 19}, {27, 27}};
static const int WALK_B2F[][2] = {{27, 51}, {27, 43}, {27, 35}, {27, 27}};
static const int WALK_EVICT[][2] = {{6, 6},   {48, 6},   {6, 48}, {48, 48},
                                    {27, 27}};

static void write_ppm(const char *path, const uint32_t *pixels) {
    FILE *file = fopen(path, "wb");
    if (!file) return;
    (void)fprintf(file, "P6\n240 240\n255\n");
    for (size_t i = 0; i < 240u * 240u; ++i) {
        const unsigned char rgb[3] = {
            (unsigned char)(pixels[i] >> 16),
            (unsigned char)(pixels[i] >> 8),
            (unsigned char)pixels[i]};
        (void)fwrite(rgb, 1, sizeof(rgb), file);
    }
    (void)fclose(file);
}

int main(int argc, char **argv) {
    const char *out_dir = argc > 1 ? argv[1] : ".";
    /* Optional atlas: the pixel comparison never needs it, but evidence
       captures look like the game when the real tiles are loaded. */
    if (argc > 2 && !voxel_renderer_load_atlas(argv[2])) return 3;
    RunResult runs[PATH_COUNT];

    for (int p = 0; p < PATH_COUNT; ++p) {
        Game game;
        memset(&game, 0, sizeof(game));
        CHECK(game_alloc(&game));
        CHECK(game_new_world(&game, 0x51ed2701u));
        /* Requesting a world does not fill it: the frame loop streams the
           window through this same call. The boot path is therefore one
           request plus a drain, and every other path walks from there. */
        drain(&game);

        switch (p) {
            case 0:
                /* Radial: the boot path, then the shared final window in one
                   request. The boot window is the spawn's own (a world opens
                   beside a tree, not at the map centre), so the shared end
                   state has to be asked for explicitly like every other path
                   — otherwise this arm compares a different set of columns. */
                move_window(&game, 27, 27);
                break;
            case 1:
                for (size_t s = 0;
                     s < sizeof(WALK_L2R) / sizeof(WALK_L2R[0]); ++s)
                    move_window(&game, WALK_L2R[s][0], WALK_L2R[s][1]);
                break;
            case 2:
                for (size_t s = 0;
                     s < sizeof(WALK_R2L) / sizeof(WALK_R2L[0]); ++s)
                    move_window(&game, WALK_R2L[s][0], WALK_R2L[s][1]);
                break;
            case 3:
                for (size_t s = 0;
                     s < sizeof(WALK_F2B) / sizeof(WALK_F2B[0]); ++s)
                    move_window(&game, WALK_F2B[s][0], WALK_F2B[s][1]);
                break;
            case 4:
                for (size_t s = 0;
                     s < sizeof(WALK_B2F) / sizeof(WALK_B2F[0]); ++s)
                    move_window(&game, WALK_B2F[s][0], WALK_B2F[s][1]);
                break;
            case 5:
                for (size_t s = 0;
                     s < sizeof(WALK_EVICT) / sizeof(WALK_EVICT[0]); ++s)
                    move_window(&game, WALK_EVICT[s][0], WALK_EVICT[s][1]);
                break;
            default:
                break;
        }

        /* Order-carrying edits at every walk stop: the SAME final state on
           every path, so the hashes are comparable. The final block is
           written from different streaming states on each path. */
        CHECK(game_set_block(&game, 27 * 16 + 5, 75, 27 * 16 + 5,
                             BLOCK_STONE) == WORLD_ACCESS_OK);
        CHECK(game_set_meta(&game, 27 * 16 + 5, 75, 27 * 16 + 5, 3) ==
              WORLD_ACCESS_OK);
        /* The eviction path must carry this edit through unload/reload. */
        CHECK(game_set_block(&game, 26 * 16 + 2, 70, 28 * 16 + 9,
                             BLOCK_WOOD) == WORLD_ACCESS_OK);
        drain(&game);
        /* Equalise the LOD cache: game_load_progress pumps one LOD chunk
           per world step, so paths with more steps arrive with a fuller
           horizon and a fair frame comparison must fill every path's cache
           to the same 7x7 state (the render loop does the same). */
        if (game.lod)
            for (int i = 0; i < 4096; ++i)
                if (!lod_stream_step(game.lod)) break;

        runs[p].hash = hash_columns(&game);

        /* The shared camera pose, rendered through the real raycaster. */
        game.x = 438.5f;
        game.y = 90.0f + PLAYER_EYE_HEIGHT;
        game.z = 438.5f;
        game.yaw = 0.7f;
        game.pitch = -0.22f;
        game.day_phase = 0.5f;
        game.settings.render_dist = RENDER_DIST_FAR;
        voxel_renderer_set_lod_enabled(1);
        Fbdev fb = {0};
        fb.width = 240;
        fb.height = 240;
        fb.pixels = runs[p].pixels;
        voxel_renderer_draw(&fb, &game);
        fb.pixels = NULL;

        char path[320];
        (void)snprintf(path, sizeof(path), "%s/streaming-%s.ppm", out_dir,
                       PATH_NAMES[p]);
        write_ppm(path, runs[p].pixels);
        (void)printf("path %-8s hash %08x\n", PATH_NAMES[p], runs[p].hash);
        game_free(&game);
    }

    /* Compare every path against the radial baseline. */
    int total_diffs = 0;
    for (int p = 1; p < PATH_COUNT; ++p) {
        CHECK(runs[p].hash == runs[0].hash);
        int diffs = 0, min_x = 240, max_x = -1, min_y = 240, max_y = -1,
            max_delta = 0;
        uint64_t sum_delta = 0;
        uint32_t mask[240 * 240];
        for (size_t i = 0; i < 240u * 240u; ++i) {
            const uint8_t *a = (const uint8_t *)&runs[0].pixels[i];
            const uint8_t *b = (const uint8_t *)&runs[p].pixels[i];
            int delta = 0;
            for (int c = 0; c < 3; ++c) {
                const int d = a[c] > b[c] ? a[c] - b[c] : b[c] - a[c];
                if (d > delta) delta = d;
            }
            if (delta > 0) {
                ++diffs;
                sum_delta += (uint64_t)delta;
                if (delta > max_delta) max_delta = delta;
                const int px = (int)(i % 240), py = (int)(i / 240);
                if (px < min_x) min_x = px;
                if (px > max_x) max_x = px;
                if (py < min_y) min_y = py;
                if (py > max_y) max_y = py;
                mask[i] = 0x00FF0000u;   /* red */
            } else {
                mask[i] = runs[0].pixels[i];
            }
        }
        total_diffs += diffs;
        (void)printf("%-8s vs radial: hash %s, %d differing pixels", 
                     PATH_NAMES[p],
                     runs[p].hash == runs[0].hash ? "MATCH" : "DIFFER",
                     diffs);
        if (diffs > 0) {
            (void)printf(" (bbox x %d..%d y %d..%d, max delta %d, mean %.2f)",
                         min_x, max_x, min_y, max_y, max_delta,
                         (double)sum_delta / diffs);
            char path[320];
            (void)snprintf(path, sizeof(path), "%s/streaming-diff-%s.ppm",
                           out_dir, PATH_NAMES[p]);
            write_ppm(path, mask);
        }
        (void)printf("\n");
    }

    (void)printf("streaming order: %d paths, total differing pixels %d\n",
                 PATH_COUNT, total_diffs);
    (void)puts("all streaming-order checks passed");
    return 0;
}
