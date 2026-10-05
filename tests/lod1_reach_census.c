/* LOD1 reach census — the prune's permanent regression guard.
 *
 * Of the 7x7 LOD1 cache chunks, the ones lying entirely inside the resident
 * 80-block window must never be probed: the distant walk starts where the
 * detailed walk leaves the window and never re-enters it. The E.1 prune
 * relies on exactly this, so this census re-measures it on every Deep run:
 * it stands the camera at ordered positions across the map (interior grid +
 * clamped edges + chunk phases), drains both windows to full residency, and
 * fires a dense yaw x pitch ray fan through the real raycaster under the FAR
 * shipping preset, recording every LOD1 chunk lookup via the renderer's
 * testing hook. Every conclusion is drawn PER POSITION in ABSOLUTE chunk
 * coordinates; window-relative unions across positions are never formed.
 *
 * Fails on: a window that does not drain fully, an interior set that is not
 * exactly the expected 2x2, or a single probe in a fully-inside chunk.
 *
 * Usage: lod1_reach_census <atlas.ppm> [--cap=0|1] [--yaw=N] [--pitch=M]
 *        [--offsets=a,b] [--sets=all|grid|edge|phase] [--seed=N]
 */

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

#define SEED 0x51ed2701u
#define SIDE 7
#define SLOTS (SIDE * SIDE)
#define ABS_SIDE (WORLD_WIDTH / LOD1_CHUNK_BLOCKS) /* 27 */

/* Player pitch range is MAX_PITCH 1.30; the fan goes slightly past it so
   off-axis corner pixels are covered too. A superset of directions can only
   touch more chunks, never fewer. */
#define PITCH_LO -1.55f
#define PITCH_HI 1.55f

/* Walking eye plus the views from a hill, a tower or flight: height sees
   over the local relief, so horizon rays leave the resident window instead
   of dying on the next hill. A buried eye (canopy, overhang) is detected and
   skipped: it hands off nothing and proves nothing. */
static const float EYE_HEIGHTS[] = {3.0f, 20.0f, 60.0f};
#define EYE_COUNT ((int)(sizeof(EYE_HEIGHTS) / sizeof(EYE_HEIGHTS[0])))

typedef struct {
    int cx, cz; /* LOD1 chunk indices, 32-block units */
} ChunkPos;

static const ChunkPos GRID_POS[] = {
    {3, 3},   {3, 8},   {3, 13},  {3, 18},  {3, 23},
    {8, 3},   {8, 8},   {8, 13},  {8, 18},  {8, 23},
    {13, 3},  {13, 8},  {13, 13}, {13, 18}, {13, 23},
    {18, 3},  {18, 8},  {18, 13}, {18, 18}, {18, 23},
    {23, 3},  {23, 8},  {23, 13}, {23, 18}, {23, 23},
};
static const ChunkPos EDGE_POS[] = {
    {0, 0},  {0, 13}, {0, 26}, {13, 0},
    {13, 26}, {26, 0}, {26, 13}, {26, 26},
};
static const ChunkPos PHASE_POS[] = {
    {7, 7}, {13, 13}, {20, 20}, {0, 0}, {26, 26},
};

static unsigned char g_abs_touch[ABS_SIDE][ABS_SIDE];

static void drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
}

/* The game's own window wiring (game.c): request both windows, then sync the
   world origin into the LOD cache so the prune sees the same window the
   renderer walks. */
static void sync_windows(Game *game, int bx, int bz) {
    world_request_window(game->world, bx >> 4, bz >> 4);
    if (game->lod) lod_request_window(game->lod, bx, bz);
    if (game->lod && game->world) {
        int ox = 0, oz = 0;
        world_window_origin(game->world, &ox, &oz);
        lod_set_world_window(game->lod, ox, oz);
    }
}

/* Absolute chunks whose whole footprint lies inside the resident window.
   Both origins come from the code under audit, so the set cannot disagree
   with the renderer about where either window is. */
static int interior_abs(const Game *game, int *out_cx, int *out_cz) {
    int ox = 0, oz = 0;
    world_window_origin(game->world, &ox, &oz);
    const int rx0 = ox * WORLD_CHUNK_SIZE;
    const int rz0 = oz * WORLD_CHUNK_SIZE;
    const int rx1 = rx0 + WORLD_CACHE_SIDE * WORLD_CHUNK_SIZE - 1;
    const int rz1 = rz0 + WORLD_CACHE_SIDE * WORLD_CHUNK_SIZE - 1;
    int wx = 0, wz = 0;
    lod_window_origin(game->lod, &wx, &wz);
    int n = 0;
    for (int dz = 0; dz < SIDE; ++dz) {
        for (int dx = 0; dx < SIDE; ++dx) {
            const int x0 = (wx + dx) * LOD1_CHUNK_BLOCKS;
            const int z0 = (wz + dz) * LOD1_CHUNK_BLOCKS;
            const int x1 = x0 + LOD1_CHUNK_BLOCKS - 1;
            const int z1 = z0 + LOD1_CHUNK_BLOCKS - 1;
            if (x0 >= rx0 && x1 <= rx1 && z0 >= rz0 && z1 <= rz1) {
                out_cx[n] = wx + dx;
                out_cz[n] = wz + dz;
                ++n;
            }
        }
    }
    return n;
}

static int run_position(Game *game, int bx, int bz, int yaw_steps,
                        int pitch_steps) {
    const int surf = worldgen_surface_height(game->seed,
                                             MINENANO_WORLDGEN_VERSION, bx,
                                             bz);
    const int ground = surf < 0 ? WORLD_SEA_LEVEL : surf;
    game->x = (float)bx + 0.5f;
    game->z = (float)bz + 0.5f;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    sync_windows(game, bx, bz);
    drain(game);

    int ox = -1, oz = -1, wx = -2, wz = -2;
    world_window_origin(game->world, &ox, &oz);
    lod_window_origin(game->lod, &wx, &wz);
    const int world_ready = world_ready_count(game->world);
    const int lod_ready = lod_ready_chunks(game->lod);
    const int lod_pending = lod_pending_chunks(game->lod);
    const int lod_pruned = lod_pruned_chunks(game->lod);
    /* Full residency with the prune armed: 45 resident, 4 suppressed, 0
       pending. Anything else and the sweep below proves nothing. */
    if (world_ready != WORLD_CACHE_COLUMNS || lod_ready != SLOTS - 4 ||
        lod_pending != 0 || lod_pruned != 4) {
        (void)fprintf(stderr,
                      "pos %d,%d: NOT FULLY RESIDENT (world %d/25 lod "
                      "ready %d pruned %d pending %d)\n",
                      bx, bz, world_ready, lod_ready, lod_pruned,
                      lod_pending);
        return -1;
    }

    unsigned char before[ABS_SIDE * ABS_SIDE];
    memcpy(before, voxel_renderer_debug_lod1_touch_mask(),
           sizeof(before));
    voxel_renderer_debug_lod1_touch_reset();

    const int rx0 = ox * WORLD_CHUNK_SIZE;
    const int rz0 = oz * WORLD_CHUNK_SIZE;
    const int rx1 = rx0 + WORLD_CACHE_SIDE * WORLD_CHUNK_SIZE - 1;
    const int rz1 = rz0 + WORLD_CACHE_SIDE * WORLD_CHUNK_SIZE - 1;
    long hits_lod0 = 0, hits_lod1 = 0, haze = 0, miss = 0;
    int heights_ok = 0;
    for (int hi = 0; hi < EYE_COUNT; ++hi) {
        const float ey = (float)ground + EYE_HEIGHTS[hi];
        if (ey > (float)(WORLD_HEIGHT - 2)) continue;
        int buried = 0;
        for (int k = 0; k < 3; ++k) {
            uint8_t id = 1;
            if (world_get_block(game->world, bx, (int)ey + k, bz, &id) !=
                    WORLD_ACCESS_OK ||
                id != WORLD_BLOCK_AIR) {
                buried = 1;
                break;
            }
        }
        if (buried) continue;
        game->y = ey + 0.5f;
        ++heights_ok;
        for (int yi = 0; yi < yaw_steps; ++yi) {
            const float yaw =
                -3.14159265f + 6.28318531f * (float)yi / (float)yaw_steps;
            const float sy = sinf(yaw), cy = cosf(yaw);
            for (int pi = 0; pi < pitch_steps; ++pi) {
                const float pitch =
                    PITCH_LO + (PITCH_HI - PITCH_LO) * (float)pi /
                                   (float)(pitch_steps - 1);
                const float cp = cosf(pitch), sp = sinf(pitch);
                const float rx = cp * sy, ry = sp, rz = cp * cy;
                for (int pw = 0; pw < 2; ++pw) {
                    uint8_t block = 0;
                    int axis = 0, step = 0, hx = 0, hy = 0, hz = 0;
                    float dist = 0.0f;
                    const int hit = voxel_renderer_debug_cast(
                        game, rx, ry, rz, pw, &block, &axis, &step, &dist,
                        &hx, &hy, &hz);
                    if (!hit) {
                        ++miss;
                        continue;
                    }
                    if (block == 255u) {
                        ++haze;
                        continue;
                    }
                    if (hx >= rx0 && hx <= rx1 && hz >= rz0 && hz <= rz1 &&
                        hy >= 0 && hy < WORLD_HEIGHT)
                        ++hits_lod0;
                    else
                        ++hits_lod1;
                }
            }
        }
    }
    voxel_renderer_debug_lod1_touch_stop();
    if (!heights_ok) {
        (void)fprintf(stderr, "pos %d,%d: no usable camera height\n", bx,
                      bz);
        return -1;
    }

    const unsigned char *touched = voxel_renderer_debug_lod1_touch_mask();
    int touched_here = 0;
    for (int i = 0; i < ABS_SIDE * ABS_SIDE; ++i) {
        if (touched[i] && !before[i]) {
            ++touched_here;
            g_abs_touch[i / ABS_SIDE][i % ABS_SIDE] = 1;
        }
    }

    int interior_cx[SLOTS], interior_cz[SLOTS];
    const int interior_here = interior_abs(game, interior_cx, interior_cz);
    int intersect = 0;
    for (int k = 0; k < interior_here; ++k) {
        if (touched[(size_t)interior_cz[k] * ABS_SIDE +
                    (size_t)interior_cx[k]] &&
            !before[(size_t)interior_cz[k] * ABS_SIDE +
                     (size_t)interior_cx[k]])
            ++intersect;
    }
    (void)fprintf(stderr,
                  "pos %4d,%4d: lod0 %ld lod1 %ld haze %ld miss %ld | "
                  "chunks touched %d interior %d intersect %d heights %d%s\n",
                  bx, bz, hits_lod0, hits_lod1, haze, miss, touched_here,
                  interior_here, intersect, heights_ok,
                  intersect ? "  <-- INTERIOR PROBED" : "");
    if (interior_here != 4) {
        (void)fprintf(stderr, "pos %d,%d: interior set is %d chunks, want 4\n",
                      bx, bz, interior_here);
        return -2;
    }
    return intersect;
}

int main(int argc, char **argv) {
    int cap = 1;
    int yaw_steps = 96;
    int pitch_steps = 19;
    const char *offsets_arg = "0,8,16,24";
    const char *sets_arg = "all";
    unsigned seed = SEED;
    const char *atlas = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strncmp(argv[i], "--cap=", 6) == 0)
            cap = atoi(argv[i] + 6) != 0;
        else if (strncmp(argv[i], "--yaw=", 6) == 0)
            yaw_steps = atoi(argv[i] + 6);
        else if (strncmp(argv[i], "--pitch=", 8) == 0)
            pitch_steps = atoi(argv[i] + 8);
        else if (strncmp(argv[i], "--offsets=", 10) == 0)
            offsets_arg = argv[i] + 10;
        else if (strncmp(argv[i], "--sets=", 7) == 0)
            sets_arg = argv[i] + 7;
        else if (strncmp(argv[i], "--seed=", 7) == 0)
            seed = (unsigned)strtoul(argv[i] + 7, NULL, 0);
        else if (atlas == NULL)
            atlas = argv[i];
        else {
            (void)fprintf(stderr, "unknown option '%s'\n", argv[i]);
            return 2;
        }
    }
    if (atlas == NULL) {
        (void)fputs("usage: lod1_reach_census <atlas.ppm> [--cap=0|1] "
                    "[--yaw=N] [--pitch=M] [--offsets=a,b] "
                    "[--sets=all|grid|edge|phase] [--seed=N]\n",
                    stderr);
        return 2;
    }
    if (yaw_steps < 4) yaw_steps = 4;
    if (pitch_steps < 2) pitch_steps = 2;

    if (!voxel_renderer_load_atlas(atlas)) {
        (void)fputs("could not load the texture atlas\n", stderr);
        return 3;
    }

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, seed)) {
        (void)fputs("game_init failed\n", stderr);
        return 5;
    }
    game.main_menu = 0;
    game.world_ready = 1;
    game.day_phase = 0.35f;

    /* Shipping FAR configuration; only the post-fog cap varies. */
    voxel_renderer_set_ray_budget(160, 96.0f, 38.0f);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_column_range_skip(1);
    voxel_renderer_set_lod1_probe_cache(0);
    voxel_renderer_set_lod2_enabled(0);
    voxel_renderer_set_lod2_replacement(0);
    voxel_renderer_set_lod1_post_fog_cap(cap);

    (void)fprintf(stderr,
                  "lod1_reach_census: seed 0x%08x, post-fog cap %s, %d yaw x "
                  "%d pitch x 2 pass_water, offsets %s, sets %s\n",
                  seed, cap ? "ON (shipping)" : "OFF", yaw_steps,
                  pitch_steps, offsets_arg, sets_arg);

    int offsets[8];
    int offset_count = 0;
    {
        const char *p = offsets_arg;
        while (*p && offset_count < 8) {
            offsets[offset_count++] = atoi(p);
            while (*p && *p != ',') ++p;
            if (*p == ',') ++p;
        }
    }

    const ChunkPos *sets[3] = {GRID_POS, EDGE_POS, PHASE_POS};
    const int counts[3] = {(int)(sizeof(GRID_POS) / sizeof(GRID_POS[0])),
                           (int)(sizeof(EDGE_POS) / sizeof(EDGE_POS[0])),
                           (int)(sizeof(PHASE_POS) / sizeof(PHASE_POS[0]))};
    const char *names[3] = {"grid", "edge", "phase"};
    int position_count = 0, bad_positions = 0, total_intersect = 0;
    for (int s = 0; s < 3; ++s) {
        if (strcmp(sets_arg, "all") != 0 && strcmp(sets_arg, names[s]) != 0)
            continue;
        for (int i = 0; i < counts[s]; ++i) {
            for (int oi = 0; oi < offset_count; ++oi) {
                const int bx = sets[s][i].cx * LOD1_CHUNK_BLOCKS + offsets[oi];
                const int bz = sets[s][i].cz * LOD1_CHUNK_BLOCKS + offsets[oi];
                if (bx >= WORLD_WIDTH - 1 || bz >= WORLD_DEPTH - 1) continue;
                const int rc =
                    run_position(&game, bx, bz, yaw_steps, pitch_steps);
                if (rc < 0) {
                    ++bad_positions;
                    continue;
                }
                ++position_count;
                total_intersect += rc;
            }
        }
    }

    int abs_touched = 0;
    (void)fprintf(stderr, "\nabsolute-chunk union over %d positions "
                          "(27x27, # = touched):\n",
                  position_count);
    for (int cz = 0; cz < ABS_SIDE; ++cz) {
        for (int cx = 0; cx < ABS_SIDE; ++cx) {
            const int t = g_abs_touch[cz][cx] != 0;
            if (t) ++abs_touched;
            (void)fputc(t ? '#' : '.', stderr);
        }
        (void)fputc('\n', stderr);
    }
    (void)fprintf(stderr,
                  "\npositions: %d ok, %d bad; interior-probed events: %d; "
                  "absolute chunks ever touched: %d/%d\n",
                  position_count, bad_positions, total_intersect,
                  abs_touched, ABS_SIDE * ABS_SIDE);
    game_free(&game);
    game_close_storage();
    if (bad_positions || total_intersect) {
        (void)fputs("LOD1 reach census: FAILED\n", stderr);
        return 1;
    }
    (void)fputs("LOD1 reach census: interior never probed\n", stderr);
    return 0;
}
