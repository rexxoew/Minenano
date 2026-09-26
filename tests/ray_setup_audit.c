/* Per-ray setup/exit microbench (FASE per-ray audit, measurement only).
 * Same ray count/directions for every variant (camera fan like the calibrator,
 * 57600 rays = one frame). Stages replicate cast_impl setup in order; deltas
 * isolate each part's ns/ray. A final anchor times the real cast() per ray
 * (debug_cast, pass-through water to avoid shading; NOT same work as A-F,
 * cross-check only). Usage: ray_setup_audit [rays] */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if (!f.QuadPart && !QueryPerformanceFrequency(&f)) return 0;
    if (!QueryPerformanceCounter(&c)) return 0;
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec v;
    if (clock_gettime(CLOCK_MONOTONIC, &v)) return 0;
    return (uint64_t)v.tv_sec * 1000000000ull + (uint64_t)v.tv_nsec;
}
#endif
#define SEED 0x51ed2701u
#define NDIRS 64
static float dirs[NDIRS][3];
static volatile uint64_t sink;
#define REPS 7
static double run(const char *name, uint64_t rays,
                  uint64_t (*fn)(uint64_t)) {
    double best = 1e30;
    for (int r = 0; r < REPS; ++r) {
        uint64_t t0 = now_ns();
        sink += fn(rays);
        uint64_t t1 = now_ns();
        double ns = (double)(t1 > t0 ? t1 - t0 : 1) / (double)rays;
        if (ns < best) best = ns;
    }
    printf("%-34s %8.2f ns/ray\n", name, best);
    return best;
}
static int minenano_floorf_l(float v) {
    int t = (int)v;
    return v < (float)t ? t - 1 : t;
}
/* A: direction + minimal prep (fan already built; per-ray atan-free basis
  elu... actually per-ray yaw/pitch spread like draw loop affine adds). */
static uint64_t s_dir(uint64_t rays) {
    uint64_t acc = 0;
    float rx = -0.4f, rz = 1.0f;
    for (uint64_t i = 0; i < rays; ++i) {
        const float *d = dirs[i % NDIRS];
        rx += d[0] * 0.001f; rz += d[2] * 0.001f;
        acc += (uint64_t)(rx * 1000.0f) + (uint64_t)(rz * 1000.0f);
    }
    return acc;
}
/* B: A + floor x3 + bounds. */
static float PX = 696.5f, PY = 66.4f, PZ = 544.5f;
static uint64_t s_floor(uint64_t rays) {
    uint64_t acc = 0;
    float rx = -0.4f, rz = 1.0f;
    for (uint64_t i = 0; i < rays; ++i) {
        const float *d = dirs[i % NDIRS];
        rx += d[0] * 0.001f; rz += d[2] * 0.001f;
        int x = minenano_floorf_l(PX), y = minenano_floorf_l(PY),
            z = minenano_floorf_l(PZ);
        if (x < 0 || x >= 864 || y < 0 || y >= 128 || z < 0 || z >= 864)
            acc += 1;
        acc += (uint64_t)(x + y + z) + (uint64_t)(rx * 1000.0f);
    }
    return acc;
}
/* C: B + ddd x3 (3 divs, fabsf). */
static uint64_t s_ddd(uint64_t rays) {
    uint64_t acc = 0;
    float rx = -0.4f, rz = 1.0f;
    for (uint64_t i = 0; i < rays; ++i) {
        const float *d = dirs[i % NDIRS];
        rx += d[0] * 0.001f; rz += d[2] * 0.001f;
        float ry = d[1];
        int x = minenano_floorf_l(PX), y = minenano_floorf_l(PY),
            z = minenano_floorf_l(PZ);
        if (x < 0 || x >= 864 || y < 0 || y >= 128 || z < 0 || z >= 864)
            acc += 1;
        float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
        float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
        float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
        acc += (uint64_t)(ddx + ddy + ddz) + (uint64_t)(x + y + z);
    }
    return acc;
}
/* D: C + tx init x3 (mults, branches). */
static uint64_t s_tx(uint64_t rays) {
    uint64_t acc = 0;
    float rx = -0.4f, rz = 1.0f;
    for (uint64_t i = 0; i < rays; ++i) {
        const float *d = dirs[i % NDIRS];
        rx += d[0] * 0.001f; rz += d[2] * 0.001f;
        float ry = d[1];
        int x = minenano_floorf_l(PX), y = minenano_floorf_l(PY),
            z = minenano_floorf_l(PZ);
        if (x < 0 || x >= 864 || y < 0 || y >= 128 || z < 0 || z >= 864)
            acc += 1;
        float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
        float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
        float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
        float tx = rx < 0.0f ? (PX - (float)x) * ddx
                             : ((float)x + 1.0f - PX) * ddx;
        float ty = ry < 0.0f ? (PY - (float)y) * ddy
                             : ((float)y + 1.0f - PY) * ddy;
        float tz = rz < 0.0f ? (PZ - (float)z) * ddz
                             : ((float)z + 1.0f - PZ) * ddz;
        acc += (uint64_t)(tx + ty + tz) + (uint64_t)(x + y + z);
    }
    return acc;
}
/* E: D + duplicate ddd x3 (the second computation sites). Delta E-D prices
   the redundancy this phase targets. */
static uint64_t s_dup(uint64_t rays) {
    uint64_t acc = 0;
    float rx = -0.4f, rz = 1.0f;
    for (uint64_t i = 0; i < rays; ++i) {
        const float *d = dirs[i % NDIRS];
        rx += d[0] * 0.001f; rz += d[2] * 0.001f;
        float ry = d[1];
        int x = minenano_floorf_l(PX), y = minenano_floorf_l(PY),
            z = minenano_floorf_l(PZ);
        if (x < 0 || x >= 864 || y < 0 || y >= 128 || z < 0 || z >= 864)
            acc += 1;
        float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
        float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
        float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
        float tx = rx < 0.0f ? (PX - (float)x) * ddx
                             : ((float)x + 1.0f - PX) * ddx;
        float ty = ry < 0.0f ? (PY - (float)y) * ddy
                             : ((float)y + 1.0f - PY) * ddy;
        float tz = rz < 0.0f ? (PZ - (float)z) * ddz
                             : ((float)z + 1.0f - PZ) * ddz;
        float e1 = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
        float e2 = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
        float e3 = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
        acc += (uint64_t)(tx + ty + tz + e1 + e2 + e3);
    }
    return acc;
}
/* F: E + column resolve (cache-hit path: call world_resolve_column on the
   camera chunk, always resident) + index rebuild + sx/budget. */
static Game *G;
static uint64_t s_full(uint64_t rays) {
    uint64_t acc = 0;
    float rx = -0.4f, rz = 1.0f;
    for (uint64_t i = 0; i < rays; ++i) {
        const float *d = dirs[i % NDIRS];
        rx += d[0] * 0.001f; rz += d[2] * 0.001f;
        float ry = d[1];
        int x = minenano_floorf_l(PX), y = minenano_floorf_l(PY),
            z = minenano_floorf_l(PZ);
        if (x < 0 || x >= 864 || y < 0 || y >= 128 || z < 0 || z >= 864)
            acc += 1;
        float ddx = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
        float ddy = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
        float ddz = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
        float tx = rx < 0.0f ? (PX - (float)x) * ddx
                             : ((float)x + 1.0f - PX) * ddx;
        float ty = ry < 0.0f ? (PY - (float)y) * ddy
                             : ((float)y + 1.0f - PY) * ddy;
        float tz = rz < 0.0f ? (PZ - (float)z) * ddz
                             : ((float)z + 1.0f - PZ) * ddz;
        float e1 = rx == 0.0f ? 1.0e30f : fabsf(1.0f / rx);
        float e2 = ry == 0.0f ? 1.0e30f : fabsf(1.0f / ry);
        float e3 = rz == 0.0f ? 1.0e30f : fabsf(1.0f / rz);
        WorldColumnView view;
        if (world_resolve_column(G->world, x >> 4, z >> 4, &view) ==
            WORLD_ACCESS_OK)
            acc += (uint64_t)view.blocks[0];
        size_t index = (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                       (size_t)(x & 15) + (size_t)(y >> 4) * 4096u;
        int sx = rx < 0.0f ? -1 : 1;
        acc += (uint64_t)(tx + ty + tz + e1 + e2 + e3) + index +
               (uint64_t)(sx + 240);
    }
    return acc;
}
static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_world_stream_step(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
}
int main(int argc, char **argv) {
    /* No atlas on purpose: the anchor measures traversal/setup, and unloaded
       atlas skips only the cutout-alpha path (documented, rare). */
    uint64_t rays = argc > 1 ? strtoull(argv[1], NULL, 10) : 57600ull;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = 0.35f;
    game.settings.render_dist = 2;
    if (!preview_setup_scene(&game, "water")) return 8;
    recenter(&game);
    G = &game;
    PX = game.x; PY = game.y; PZ = game.z;
    for (int i = 0; i < NDIRS; ++i) {
        float spread = ((float)i - 31.5f) * 0.02f;
        float pitch = game.pitch + (float)((i * 5) % 7 - 3) * 0.03f;
        float cp = cosf(pitch);
        dirs[i][0] = sinf(game.yaw + spread) * cp;
        dirs[i][1] = sinf(pitch);
        dirs[i][2] = cosf(game.yaw + spread) * cp;
    }
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    printf("rays %llu\n", (unsigned long long)rays);
    run("A dir only", rays, s_dir);
    run("B +floor+bounds", rays, s_floor);
    run("C +ddd x3", rays, s_ddd);
    run("D +tx init x3", rays, s_tx);
    run("E +dup ddd x3", rays, s_dup);
    run("F +resolve+index+sx", rays, s_full);
    /* Anchor: real cast() per ray (pass-through water, no shade). */
    {
        double best = 1e30;
        for (int r = 0; r < REPS; ++r) {
            uint64_t t0 = now_ns();
            uint64_t hits = 0;
            for (uint64_t i = 0; i < rays; ++i) {
                const float *d = dirs[i % NDIRS];
                uint8_t b = 0; int ax = 0, st = 0; float dist = 0;
                int hx = 0, hy = 0, hz = 0;
                hits += (uint64_t)voxel_renderer_debug_cast(
                    &game, d[0], d[1], d[2], 1, &b, &ax, &st, &dist, &hx,
                    &hy, &hz);
            }
            uint64_t t1 = now_ns();
            double ns = (double)(t1 > t0 ? t1 - t0 : 1) / (double)rays;
            sink += hits;
            if (ns < best) best = ns;
        }
        printf("%-34s %8.2f ns/ray\n", "G real cast() anchor", best);
    }
    if (sink == 0xdeadbeefu) printf("sink\n");
    game_free(&game);
    voxel_renderer_shutdown();
    return 0;
}
