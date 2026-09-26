/* Cast-body stage microbench (FASE cast-overhead audit, measurement only).
 * Replicates the cast_impl hot-loop body in stages over a synthetic resident
 * walk, fixed iteration count for every variant, so per-iteration deltas
 * attribute the body cost without touching shipping code. No image output.
 * Stages mirror cast_impl in order: DDA step, index rebuild, block fetch,
 * material/hit tests, section tests (empty + entry-valid branch), chunk
 * tracking + periodic real column resolve. Usage: cast_body_audit [iters] */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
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
/* 64K synthetic blocks: mostly air with sparse solid/water/cutout, so fetch
   hits cache like the resident window and branches stay as predictable as on
   an open walk (air-dominant, like sky: 100% air in the primary). */
#define SYN 65536
static uint8_t syn[SYN];
static uint8_t sec_empty[8] = {0, 0, 1, 0, 0, 0, 0, 0};
static uint8_t sec_min[8] = {0, 0, 0, 2, 0, 0, 0, 0};
static uint8_t sec_max[8] = {15, 15, 15, 9, 15, 15, 15, 15};
static int is_cutout(uint8_t id) { return id == 5; }
static int is_water(uint8_t id) { return id == 8; }
static volatile uint64_t sink;
#define REPS 5
static double bench(const char *name, uint64_t iters,
                    uint64_t (*fn)(uint64_t)) {
    double best = 1e30;
    for (int r = 0; r < REPS; ++r) {
        uint64_t t0 = now_ns();
        sink += fn(iters);
        uint64_t t1 = now_ns();
        double ns = (double)(t1 > t0 ? t1 - t0 : 1) / (double)iters;
        if (ns < best) best = ns;
    }
    printf("%-28s %8.3f ns/iter\n", name, best);
    return best;
}
/* Shared walk state, advanced identically in every variant. */
static int X, Y, Z;
static float TX, TY, TZ;
static int SX = 1, SY = -1, SZ = 1;
static float DDX = 1.7f, DDY = 9.3f, DDZ = 1.05f;
static void walk_reset(uint64_t seed) {
    X = 700 + (int)(seed % 64); Y = 66; Z = 540 + (int)((seed / 64) % 64);
    TX = 0.5f; TY = 6.0f; TZ = 0.9f;
}
static uint64_t v_dda(uint64_t iters) {
    uint64_t acc = 0;
    walk_reset(iters);
    for (uint64_t i = 0; i < iters; ++i) {
        if (TX < TY && TX < TZ) { TX += DDX; X += SX; }
        else if (TY < TZ) { TY += DDY; Y += SY; }
        else { TZ += DDZ; Z += SZ; }
        if ((unsigned)X >= 864u || (unsigned)Y >= 128u ||
            (unsigned)Z >= 864u) { walk_reset(i); continue; }
        acc += (uint64_t)(X + Y + Z);
    }
    return acc;
}
static uint64_t v_index(uint64_t iters) {
    uint64_t acc = 0;
    walk_reset(iters);
    for (uint64_t i = 0; i < iters; ++i) {
        if (TX < TY && TX < TZ) { TX += DDX; X += SX; }
        else if (TY < TZ) { TY += DDY; Y += SY; }
        else { TZ += DDZ; Z += SZ; }
        if ((unsigned)X >= 864u || (unsigned)Y >= 128u ||
            (unsigned)Z >= 864u) { walk_reset(i); continue; }
        acc += (size_t)(Y & 15) * 256 + (size_t)(Z & 15) * 16 +
               (size_t)(X & 15) + (size_t)(Y >> 4) * 4096u;
    }
    return acc;
}
static uint64_t v_fetch(uint64_t iters) {
    uint64_t acc = 0;
    walk_reset(iters);
    for (uint64_t i = 0; i < iters; ++i) {
        if (TX < TY && TX < TZ) { TX += DDX; X += SX; }
        else if (TY < TZ) { TY += DDY; Y += SY; }
        else { TZ += DDZ; Z += SZ; }
        if ((unsigned)X >= 864u || (unsigned)Y >= 128u ||
            (unsigned)Z >= 864u) { walk_reset(i); continue; }
        size_t idx = (size_t)(Y & 15) * 256 + (size_t)(Z & 15) * 16 +
                     (size_t)(X & 15) + (size_t)(Y >> 4) * 4096u;
        acc += syn[idx & (SYN - 1)];
    }
    return acc;
}
static uint64_t v_hit(uint64_t iters) {
    uint64_t acc = 0, hits = 0;
    walk_reset(iters);
    for (uint64_t i = 0; i < iters; ++i) {
        if (TX < TY && TX < TZ) { TX += DDX; X += SX; }
        else if (TY < TZ) { TY += DDY; Y += SY; }
        else { TZ += DDZ; Z += SZ; }
        if ((unsigned)X >= 864u || (unsigned)Y >= 128u ||
            (unsigned)Z >= 864u) { walk_reset(i); continue; }
        size_t idx = (size_t)(Y & 15) * 256 + (size_t)(Z & 15) * 16 +
                     (size_t)(X & 15) + (size_t)(Y >> 4) * 4096u;
        uint8_t id = syn[idx & (SYN - 1)];
        int solid = (id != 0);
        if (solid && is_water(id)) solid = 0;
        if (solid && is_cutout(id)) solid = (int)(acc & 1u);
        if (solid) { ++hits; walk_reset(i + hits); continue; }
        acc += id;
    }
    return acc + hits;
}
static uint64_t v_section(uint64_t iters) {
    uint64_t acc = 0, hits = 0;
    int ent_valid = 0;
    int esec_min = 0, esec_max = -1, esec_empty = 0;
    walk_reset(iters);
    for (uint64_t i = 0; i < iters; ++i) {
        /* Entry test, once per section traversal (models shipping: loads +
           band compares only when the section changes; here keyed on the
           same Y-boundary/chunk events via ent_valid). */
        if (!ent_valid) {
            int sec = Y >> 4;
            esec_empty = (sec < 0 || sec >= 8) ? 1 : sec_empty[sec];
            if (!esec_empty && sec >= 0 && sec < 8) {
                esec_min = sec * 16 + sec_min[sec];
                esec_max = sec * 16 + sec_max[sec];
            }
            ent_valid = 1;
        }
        /* Per-voxel shipping checks: occupancy flag + entry-valid branch. */
        acc += (uint64_t)(uint8_t)sec_empty[(Y >> 4) & 7];
        if (!esec_empty && Y >= esec_min && Y <= esec_max) acc += 1;
        if (TX < TY && TX < TZ) { TX += DDX; X += SX; }
        else if (TY < TZ) {
            TY += DDY; Y += SY;
            if (((Y & 15) == 0 && SY > 0) || ((Y & 15) == 15 && SY < 0))
                ent_valid = 0;
        }
        else { TZ += DDZ; Z += SZ; }
        if ((unsigned)X >= 864u || (unsigned)Y >= 128u ||
            (unsigned)Z >= 864u) { walk_reset(i); ent_valid = 0; continue; }
        size_t idx = (size_t)(Y & 15) * 256 + (size_t)(Z & 15) * 16 +
                     (size_t)(X & 15) + (size_t)(Y >> 4) * 4096u;
        uint8_t id = syn[idx & (SYN - 1)];
        int solid = (id != 0);
        if (solid && is_water(id)) solid = 0;
        if (solid && is_cutout(id)) solid = (int)(acc & 1u);
        if (solid) { ++hits; walk_reset(i + hits); ent_valid = 0; continue; }
        acc += id;
    }
    return acc + hits + (uint64_t)ent_valid;
}
int main(int argc, char **argv) {
    uint64_t iters = argc > 1 ? strtoull(argv[1], NULL, 10) : 2000000ull;
    for (int i = 0; i < SYN; ++i) {
        syn[i] = 0;
        if (i % 977 == 0) syn[i] = 3;
        else if (i % 641 == 0) syn[i] = 8;
        else if (i % 1237 == 0) syn[i] = 5;
    }
    printf("iters %llu\n", (unsigned long long)iters);
    (void)SEED;
    bench("A dda-only", iters, v_dda);
    bench("B +index rebuild", iters, v_index);
    bench("C +block fetch", iters, v_fetch);
    bench("D +hit classify", iters, v_hit);
    bench("E +section tests", iters, v_section);
    if (sink == 0xdeadbeefu) printf("sink\n");
    return 0;
}
