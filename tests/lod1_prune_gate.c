/* LOD1 interior prune (E.1) equivalence gate.
 *
 * The prune suppresses the 2x2 LOD1 chunks fully inside the resident window:
 * they are never generated and their cells are released. The census
 * (docs/LOD1_REACH_CENSUS.md) proves no ray can probe them, so pruning must
 * be a pure win: byte-identical rays, fewer resident bytes, and regeneration
 * on demand when a window shift makes a suppressed chunk exterior again.
 *
 * This gate requires all three, off-vs-on in one process:
 *   A (prune OFF): drain to 49/49, sweep a yaw x pitch ray fan through the
 *      real raycaster, record every outcome;
 *   B (prune ON):  same pose, drain (4 demoted), same fan, outcomes identical;
 *      ready 45, pruned 4, pending 0, lod_bytes exactly 4 chunks lighter;
 *   C (shift +64 blocks, prune ON): drain, ready back to 45 with pending 0,
 *      and every chunk suppressed in B that is still inside the window must
 *      be COMPLETE again (regeneration on un-suppress).
 *
 * Usage: lod1_prune_gate <atlas.ppm>
 */

#include "fbdev.h"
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
#define SIDE LOD1_CACHE_SIDE
#define YAW_STEPS 64
#define PITCH_STEPS 11
#define PITCH_LO -1.30f
#define PITCH_HI 1.30f

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

typedef struct {
    int hit;
    uint8_t block;
    float distance;
    int hx, hy, hz;
} RayOutcome;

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

static float eye_for(const Game *game, int bx, int bz) {
    const int h = worldgen_surface_height(game->seed,
                                          MINENANO_WORLDGEN_VERSION, bx, bz);
    const int ground = h < 0 ? WORLD_SEA_LEVEL : h;
    int dh = 20;
    if (ground + dh > WORLD_HEIGHT - 2) dh = 3;
    return (float)ground + (float)dh + 0.5f;
}

static size_t sweep(Game *game, RayOutcome *out, size_t cap) {
    size_t n = 0;
    for (int yi = 0; yi < YAW_STEPS; ++yi) {
        const float yaw =
            -3.14159265f + 6.28318531f * (float)yi / (float)YAW_STEPS;
        const float sy = sinf(yaw), cy = cosf(yaw);
        for (int pi = 0; pi < PITCH_STEPS; ++pi) {
            const float pitch =
                PITCH_LO + (PITCH_HI - PITCH_LO) * (float)pi /
                               (float)(PITCH_STEPS - 1);
            const float cp = cosf(pitch), sp = sinf(pitch);
            const float rx = cp * sy, ry = sp, rz = cp * cy;
            for (int pw = 0; pw < 2 && n < cap; ++pw, ++n) {
                RayOutcome *o = &out[n];
                int axis = 0, step = 0;
                float dist = 0.0f;
                o->block = 0;
                o->distance = 0.0f;
                o->hx = o->hy = o->hz = 0;
                o->hit = voxel_renderer_debug_cast(game, rx, ry, rz, pw,
                                                   &o->block, &axis, &step,
                                                   &dist, &o->hx, &o->hy,
                                                   &o->hz);
                o->distance = dist;
            }
        }
    }
    return n;
}

static int run_pose(Game *game, int bx, int bz, int prune_on,
                    RayOutcome *outcomes, size_t cap, size_t *n_out,
                    int *ready_out, int *pruned_out, size_t *bytes_out) {
    game->x = (float)bx + 0.5f;
    game->z = (float)bz + 0.5f;
    game->y = eye_for(game, bx, bz);
    lod_set_prune_enabled(game->lod, prune_on);
    sync_windows(game, bx, bz);
    drain(game);
    *ready_out = lod_ready_chunks(game->lod);
    *pruned_out = lod_pruned_chunks(game->lod);
    *bytes_out = lod_bytes(game->lod);
    if (lod_pending_chunks(game->lod) != 0) {
        (void)fprintf(stderr, "pose %d,%d prune %d: drain left %d pending\n",
                      bx, bz, prune_on, lod_pending_chunks(game->lod));
        return 0;
    }
    *n_out = sweep(game, outcomes, cap);
    return 1;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("usage: lod1_prune_gate <atlas.ppm>\n", stderr);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        fputs("game_init failed\n", stderr);
        return 5;
    }
    game.main_menu = 0;
    game.world_ready = 1;
    game.day_phase = 0.35f;

    /* Shipping FAR configuration. */
    voxel_renderer_set_ray_budget(160, 96.0f, 38.0f);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_column_range_skip(1);
    voxel_renderer_set_lod1_probe_cache(0);
    voxel_renderer_set_lod2_enabled(0);
    voxel_renderer_set_lod2_replacement(0);
    voxel_renderer_set_lod1_post_fog_cap(1);

    static const int poses[][2] = {{432, 432}, {240, 240}, {16, 16}};
    const size_t fan_cap = (size_t)YAW_STEPS * PITCH_STEPS * 2;
    RayOutcome *off = (RayOutcome *)calloc(fan_cap, sizeof(RayOutcome));
    RayOutcome *on = (RayOutcome *)calloc(fan_cap, sizeof(RayOutcome));
    if (!off || !on) return 4;

    int failures = 0;
    for (int p = 0; p < 3; ++p) {
        const int bx = poses[p][0], bz = poses[p][1];
        size_t na = 0, nb = 0;
        int ready_a = -1, pruned_a = -1, ready_b = -1, pruned_b = -1;
        size_t bytes_a = 0, bytes_b = 0;
        if (!run_pose(&game, bx, bz, 0, off, fan_cap, &na, &ready_a,
                      &pruned_a, &bytes_a))
            return 6;
        /* Snapshot the suppressed set while the prune is off is empty; take
           it after turning the prune on below. */
        if (!run_pose(&game, bx, bz, 1, on, fan_cap, &nb, &ready_b,
                      &pruned_b, &bytes_b))
            return 6;
        if (na != nb || na != fan_cap) {
            (void)fprintf(stderr, "pose %d,%d: fan short (%lu vs %lu)\n", bx,
                          bz, (unsigned long)na, (unsigned long)nb);
            return 6;
        }
        int diff = 0;
        for (size_t i = 0; i < na; ++i) {
            if (off[i].hit != on[i].hit || off[i].block != on[i].block ||
                off[i].distance != on[i].distance || off[i].hx != on[i].hx ||
                off[i].hy != on[i].hy || off[i].hz != on[i].hz) {
                if (diff < 3)
                    (void)fprintf(stderr,
                                  "pose %d,%d ray %lu differs: off(%d,%u,%.2f,"
                                  "%d,%d,%d) on(%d,%u,%.2f,%d,%d,%d)\n",
                                  bx, bz, (unsigned long)i, off[i].hit,
                                  off[i].block, (double)off[i].distance,
                                  off[i].hx, off[i].hy, off[i].hz, on[i].hit,
                                  on[i].block, (double)on[i].distance,
                                  on[i].hx, on[i].hy, on[i].hz);
                ++diff;
            }
        }
        const size_t expect_drop = (size_t)4 * LOD1_CHUNK_BYTES;
        (void)printf("pose %d,%d: rays %lu, differ %d | off ready %d pruned "
                     "%d bytes %lu | on ready %d pruned %d bytes %lu\n",
                     bx, bz, (unsigned long)na, diff, ready_a, pruned_a,
                     (unsigned long)bytes_a, ready_b, pruned_b,
                     (unsigned long)bytes_b);
        if (diff != 0) ++failures;
        if (ready_a != LOD1_CACHE_CHUNKS || pruned_a != 0) {
            (void)fprintf(stderr, "pose %d,%d: prune-OFF arm not full "
                                  "(ready %d pruned %d)\n",
                          bx, bz, ready_a, pruned_a);
            ++failures;
        }
        if (ready_b != LOD1_CACHE_CHUNKS - 4 || pruned_b != 4) {
            (void)fprintf(stderr, "pose %d,%d: prune-ON arm wrong shape "
                                  "(ready %d pruned %d)\n",
                          bx, bz, ready_b, pruned_b);
            ++failures;
        }
        if (bytes_a < bytes_b || bytes_a - bytes_b != expect_drop) {
            (void)fprintf(stderr, "pose %d,%d: byte drop wrong (%lu -> %lu, "
                                  "want %lu)\n",
                          bx, bz, (unsigned long)bytes_a,
                          (unsigned long)bytes_b, (unsigned long)expect_drop);
            ++failures;
        }

        if (p == 0) {
            /* Shift phase: +64 blocks east. Chunks suppressed above that are
               still inside the new window must be COMPLETE again. */
            int wx = 0, wz = 0;
            lod_window_origin(game.lod, &wx, &wz);
            int sup_x[4], sup_z[4], sup_n = 0;
            for (int dz = 0; dz < SIDE && sup_n < 4; ++dz) {
                for (int dx = 0; dx < SIDE && sup_n < 4; ++dx) {
                    const int st = lod1_debug_chunk_state(game.lod, wx + dx,
                                                          wz + dz, NULL,
                                                          NULL);
                    if (st == (int)LOD1_CHUNK_REQUESTED) {
                        sup_x[sup_n] = wx + dx;
                        sup_z[sup_n] = wz + dz;
                        ++sup_n;
                    }
                }
            }
            if (sup_n != 4) {
                (void)fprintf(stderr, "shift: found %d suppressed, want 4\n",
                              sup_n);
                ++failures;
            }
            game.x = (float)(bx + 64) + 0.5f;
            game.z = (float)bz + 0.5f;
            game.y = eye_for(&game, bx + 64, bz);
            sync_windows(&game, bx + 64, bz);
            drain(&game);
            if (lod_ready_chunks(game.lod) != LOD1_CACHE_CHUNKS - 4 ||
                lod_pruned_chunks(game.lod) != 4 ||
                lod_pending_chunks(game.lod) != 0) {
                (void)fprintf(stderr, "shift: bad shape (ready %d pruned %d "
                                      "pending %d)\n",
                              lod_ready_chunks(game.lod),
                              lod_pruned_chunks(game.lod),
                              lod_pending_chunks(game.lod));
                ++failures;
            }
            int nwx = 0, nwz = 0;
            lod_window_origin(game.lod, &nwx, &nwz);
            for (int k = 0; k < sup_n; ++k) {
                const int dx = sup_x[k] - nwx, dz = sup_z[k] - nwz;
                if (dx < 0 || dx >= SIDE || dz < 0 || dz >= SIDE) continue;
                const int st = lod1_debug_chunk_state(game.lod, sup_x[k],
                                                      sup_z[k], NULL, NULL);
                if (st != (int)LOD1_CHUNK_COMPLETE) {
                    (void)fprintf(stderr, "shift: chunk (%d,%d) not "
                                          "regenerated (state %d)\n",
                                  sup_x[k], sup_z[k], st);
                    ++failures;
                }
            }
            (void)printf("shift +64: window (%d,%d)->(%d,%d), suppressed set "
                         "regenerated\n",
                         wx, wz, nwx, nwz);
        }
    }

    free(off);
    free(on);
    game_free(&game);
    game_close_storage();
    if (failures) {
        (void)fprintf(stderr, "LOD1 prune gate: %d failure(s)\n", failures);
        return 7;
    }
    (void)puts("all LOD1 prune gate checks passed");
    return 0;
}
