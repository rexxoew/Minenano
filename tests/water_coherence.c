/* Water spatial-coherence census (FASE water transparency, measurement only).
 * Casts every pixel ray of the water scene twice (pass 0 = primary, pass 1 =
 * through-water walk from the origin — same back cell the resumed re-cast
 * finds, minus the prefix) and reports sharing between neighboring rays:
 * distinct water-entry cells, distinct back cells, entry->back determinism,
 * right/down neighbor back agreement. No renderer code is exercised beyond
 * debug_cast; nothing is changed. Usage: water_coherence atlas */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SEED 0x51ed2701u
#define W 240
#define H 240
static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_world_stream_step(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (g->lod) {
        lod_request_window(g->lod, (int)g->x, (int)g->z);
        for (int i = 0; i < 100000; ++i) if (!lod_stream_step(g->lod)) break;
    }
}
static uint32_t cellkey(int x, int y, int z) {
    return ((uint32_t)(x & 1023) << 20) | ((uint32_t)(y & 255) << 12) |
           (uint32_t)(z & 1023);
}
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    Game game; memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = 0.35f; game.settings.render_dist = 2;
    if (!preview_setup_scene(&game, "water")) return 8;
    recenter(&game);
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    const float cos_p = cosf(game.pitch), sin_p = sinf(game.pitch);
    const float sin_y = sinf(game.yaw), cos_y = cosf(game.yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f,
                up_z = -cos_y * sin_p * 0.68f;
    const float inv_hw = 2.0f / (float)W, inv_hh = 2.0f / (float)H;
    const float base_sx = -((float)W * 0.5f - 0.5f) * inv_hw;
    const float rt_step_x = rt_x * inv_hw, rt_step_z = rt_z * inv_hw;
    static uint8_t isw[H][W];
    static int entx[H][W], enty[H][W], entz[H][W];
    static int backx[H][W], backy[H][W], backz[H][W];
    static uint8_t backsky[H][W];
    long nwater = 0;
    for (int y = 0; y < H; ++y) {
        const float sy = ((float)H * 0.5f - ((float)y + 0.5f)) * inv_hh;
        const float ry = fw_y + up_y * sy;
        float rx = fw_x + rt_x * base_sx + up_x * sy;
        float rz = fw_z + rt_z * base_sx + up_z * sy;
        for (int x = 0; x < W; ++x) {
            uint8_t b = 0; int ax = 0, st = 0; float d = 0;
            int hx = 0, hy = 0, hz = 0;
            int r = voxel_renderer_debug_cast(&game, rx, ry, rz, 0, &b, &ax,
                                              &st, &d, &hx, &hy, &hz);
            if (r && b == 8) {
                isw[y][x] = 1; ++nwater;
                entx[y][x] = hx; enty[y][x] = hy; entz[y][x] = hz;
                uint8_t b2 = 0; int a2 = 0, s2 = 0; float d2 = 0;
                int qx = 0, qy = 0, qz = 0;
                int r2 = voxel_renderer_debug_cast(&game, rx, ry, rz, 1, &b2,
                                                   &a2, &s2, &d2, &qx, &qy,
                                                   &qz);
                if (r2) {
                    backx[y][x] = qx; backy[y][x] = qy; backz[y][x] = qz;
                } else backsky[y][x] = 1;
            }
            rx += rt_step_x; rz += rt_step_z;
        }
    }
    /* Distinct sets via simple open hash on cellkey. */
    enum { HSZ = 131072 };
    static uint32_t hk[HSZ]; static uint8_t hu[HSZ];
    long distinct_entry = 0, distinct_back = 0;
    for (int pass = 0; pass < 2; ++pass) {
        memset(hu, 0, sizeof hu);
        long nd = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                if (!isw[y][x]) continue;
                if (pass == 1 && backsky[y][x]) continue;
                uint32_t k = pass == 0
                    ? cellkey(entx[y][x], enty[y][x], entz[y][x])
                    : cellkey(backx[y][x], backy[y][x], backz[y][x]);
                uint32_t h = (k * 2654435761u) & (HSZ - 1);
                while (hu[h] && hk[h] != k) h = (h + 1) & (HSZ - 1);
                if (!hu[h]) { hu[h] = 1; hk[h] = k; ++nd; }
            }
        if (pass == 0) distinct_entry = nd; else distinct_back = nd;
    }
    /* Entry->back determinism: same entry key, different back key. */
    static uint32_t ek[HSZ]; static uint32_t eb[HSZ]; static uint8_t eu[HSZ];
    memset(eu, 0, sizeof eu);
    long conflicts = 0, ekeys = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            if (!isw[y][x] || backsky[y][x]) continue;
            uint32_t k = cellkey(entx[y][x], enty[y][x], entz[y][x]);
            uint32_t v = cellkey(backx[y][x], backy[y][x], backz[y][x]);
            uint32_t h = (k * 2654435761u) & (HSZ - 1);
            while (eu[h] && ek[h] != k) h = (h + 1) & (HSZ - 1);
            if (!eu[h]) { eu[h] = 1; ek[h] = k; eb[h] = v; ++ekeys; }
            else if (eb[h] != v) ++conflicts;
        }
    /* Neighbor agreement among water pixels. */
    long nagree_r = 0, npair_r = 0, nagree_d = 0, npair_d = 0, nsky = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            if (!isw[y][x]) continue;
            if (backsky[y][x]) { ++nsky; continue; }
            if (x + 1 < W && isw[y][x + 1] && !backsky[y][x + 1]) {
                ++npair_r;
                if (backx[y][x] == backx[y][x + 1] &&
                    backy[y][x] == backy[y][x + 1] &&
                    backz[y][x] == backz[y][x + 1])
                    ++nagree_r;
            }
            if (y + 1 < H && isw[y + 1][x] && !backsky[y + 1][x]) {
                ++npair_d;
                if (backx[y][x] == backx[y + 1][x] &&
                    backy[y][x] == backy[y + 1][x] &&
                    backz[y][x] == backz[y + 1][x])
                    ++nagree_d;
            }
        }
    printf("water pixels: %ld\n", nwater);
    printf("distinct entry cells: %ld (%.3f px/cell)\n", distinct_entry,
           distinct_entry ? (double)nwater / (double)distinct_entry : 0.0);
    printf("distinct back cells: %ld (%.3f px/cell)\n", distinct_back,
           distinct_back ? (double)nwater / (double)distinct_back : 0.0);
    printf("entry keys: %ld conflicts(same entry,different back): %ld\n",
           ekeys, conflicts);
    printf("neighbor right: %ld/%ld agree (%.1f%%)\n", nagree_r, npair_r,
           npair_r ? 100.0 * (double)nagree_r / (double)npair_r : 0.0);
    printf("neighbor down: %ld/%ld agree (%.1f%%)\n", nagree_d, npair_d,
           npair_d ? 100.0 * (double)nagree_d / (double)npair_d : 0.0);
    printf("back-sky pixels: %ld\n", nsky);
    return 0;
}
