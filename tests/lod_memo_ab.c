/* FASE-1 A/B: surface_height memo OFF (A) vs ON (B), interleaved.
 *
 * Same seed/pose/preset/resolution on both arms. The memo is an exact-key
 * cache inside a pure function, so B must produce byte-identical cells,
 * frames and oracle behavior; this harness proves it while measuring:
 *   1. derivation A/B: per-chunk shipping-path derivation time + memo
 *      counters (calls/hits/misses), order-swapped rounds, warmup discarded.
 *   2. refill-frame A/B: alternating OFF/ON frames of (1 lod slice + 1 full
 *      240p FAR render) on a warming table, median frame_ms per arm.
 *   3. exactness gates: full-window memcmp of every resident chunk OFF vs
 *      ON, plus frame hashes across preview scenes x phases x seeds.
 *      Requires ZERO differences.
 *   4. fuzz: seed/version/coordinate switches (incl. negatives, borders,
 *      invalid versions) must read back identical values both arms.
 *
 * Usage: lod_memo_ab <atlas> [seed_hex]
 * Exit 0 = all green (any nonzero diff fails).
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart && !QueryPerformanceFrequency(&f)) return 0;
    if (!QueryPerformanceCounter(&c)) return 0;
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec v;
    if (clock_gettime(CLOCK_MONOTONIC, &v) != 0) return 0;
    return (uint64_t)v.tv_sec * 1000000000ull + (uint64_t)v.tv_nsec;
}
#endif

#define VERSION MINENANO_WORLDGEN_VERSION

static int failures = 0;
#define REQUIRE(cond, ...) do { \
    if (!(cond)) { \
        printf("FAIL: "); \
        printf(__VA_ARGS__); \
        putchar('\n'); \
        ++failures; \
    } \
} while (0)

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static double med_u64(uint64_t *v, int n) {
    qsort(v, (size_t)n, sizeof(uint64_t), cmp_u64);
    return (double)v[n / 2] / 1e6;
}

/* Derive exactly the centered chunk through the shipping sliced path and
   time it: the centered chunk is distance 0 so it is picked first, and the
   one-chunk-at-a-time policy keeps resuming it; stop the moment its view
   publishes. Returns ms, -1 on failure. */
static double derive_one_chunk(uint32_t seed, int ccx, int ccz) {
    Lod *lod = NULL;
    LodConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.seed = seed;
    cfg.generator_version = VERSION;
    if (!lod_create(&cfg, &lod)) return -1.0;
    lod_request_window(lod, ccx * LOD1_CHUNK_BLOCKS + 16,
                       ccz * LOD1_CHUNK_BLOCKS + 16);
    const uint64_t t0 = now_ns();
    int steps = 0;
    for (;;) {
        const uint8_t *secs = NULL;
        if (lod1_chunk_view(lod, ccx, ccz, &secs) != NULL) break;
        if (!lod_stream_step(lod) || ++steps > 1000) {
            lod_destroy(lod);
            return -1.0;
        }
    }
    const uint64_t t1 = now_ns();
    lod_destroy(lod);
    return (double)(t1 - t0) / 1e6;
}

static uint64_t frame_hash(const uint32_t *px, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= px[i] + 0x9E3779B9u + (h << 6) + (h >> 2);
    }
    return h;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: lod_memo_ab <atlas> [seed_hex]\n", stderr);
        return 2;
    }
    uint32_t seeds[2] = {0x51ed2701u, 0xABCDEF01u};
    if (argc > 2) {
        seeds[0] = (uint32_t)strtoul(argv[2], NULL, 16);
        seeds[1] = seeds[0] ^ 0x9E3779B9u;
    }
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    /* ---- 1. derivation A/B ------------------------------------------ */
    /* LOD-chunk coords spanning normal + structure-hot (from baseline). */
    int chunks[][2] = {{13, 13}, {10, 10}, {12, 13}, {20, 14},
                       {21, 17}, {18, 12}, {7, 7}, {4, 10}};
    const int nchunks = 8;
    printf("%-14s %10s %10s %10s %10s %12s %12s\n", "chunk", "off_ms",
           "on_ms", "delta_ms", "speedup", "hits", "misses");
    double off_total = 0.0, on_total = 0.0;
    for (int s = 0; s < 2; ++s) {
        for (int ci = 0; ci < nchunks; ++ci) {
            char name[32];
            snprintf(name, sizeof(name), "s%x:(%d,%d)", seeds[s],
                     chunks[ci][0], chunks[ci][1]);
            /* Warmup discarded: one OFF + one ON before timing. */
            worldgen_memo_enable(0);
            double w0 = derive_one_chunk(seeds[s], chunks[ci][0], chunks[ci][1]);
            worldgen_memo_enable(1);
            double w1 = derive_one_chunk(seeds[s], chunks[ci][0], chunks[ci][1]);
            REQUIRE(w0 >= 0.0 && w1 >= 0.0, "%s: warmup failed", name);
            /* Timed rounds, order swapped per round to cancel drift. */
            double off = 0.0, on = 0.0;
            uint64_t h = 0, m = 0;
            for (int r = 0; r < 3; ++r) {
                uint64_t cc, hh, mm;
                if (r % 2 == 0) {
                    worldgen_memo_enable(0);
                    off += derive_one_chunk(seeds[s], chunks[ci][0],
                                            chunks[ci][1]);
                    worldgen_memo_enable(1);
                    worldgen_memo_reset_stats();
                    on += derive_one_chunk(seeds[s], chunks[ci][0],
                                           chunks[ci][1]);
                } else {
                    worldgen_memo_enable(1);
                    worldgen_memo_reset_stats();
                    on += derive_one_chunk(seeds[s], chunks[ci][0],
                                           chunks[ci][1]);
                    worldgen_memo_enable(0);
                    off += derive_one_chunk(seeds[s], chunks[ci][0],
                                            chunks[ci][1]);
                }
                worldgen_memo_stats(&cc, &hh, &mm);
                /* Stats accumulate across the round's ON derivation only
                   when reset right before it; the OFF arm leaves them
                   untouched except `calls`. Read hits/misses after ON. */
                if (r % 2 == 0) {
                    /* ON ran last in this round. */
                }
                h += hh;
                m += mm;
                (void)cc;
            }
            /* NOTE: hits/misses above mix arms (stats are cumulative and the
               OFF arm still bumps `calls`). The per-arm split is measured
               exactly in section 2; here hits/misses are informational. */
            off /= 3.0;
            on /= 3.0;
            off_total += off;
            on_total += on;
            printf("%-14s %10.2f %10.2f %+10.2f %10.2fx %12llu %12llu\n", name,
                   off, on, on - off, (off > 0 && on > 0) ? off / on : 0.0,
                   (unsigned long long)h / 3, (unsigned long long)m / 3);
        }
    }
    printf("derivation total: off=%.1fms on=%.1fms delta=%+.1fms (%.2fx)\n",
           off_total, on_total, on_total - off_total,
           (off_total > 0 && on_total > 0) ? off_total / on_total : 0.0);

    /* ---- 2. refill-frame A/B (1 slice + 1 FAR render per frame) ------ */
    {
        Game game;
        memset(&game, 0, sizeof(game));
        if (!game_init(&game, seeds[0])) return 7;
        game.settings.render_dist = RENDER_DIST_FAR;
        voxel_renderer_set_size(240, 240);
        voxel_renderer_set_hud_enabled(0);
        Fbdev fb = {0};
        fb.width = 240;
        fb.height = 240;
        fb.pixels = calloc((size_t)240 * 240, sizeof(uint32_t));
        if (!fb.pixels) return 4;
        /* Fresh distant cache so every frame below refills. */
        lod_set_seed(game.lod, seeds[0]);
        lod_request_window(game.lod, (int)game.x, (int)game.z);
        /* Warm the memo table like shipping would (ON frames keep it warm). */
        worldgen_memo_enable(1);
        for (int i = 0; i < 16; ++i) lod_stream_step(game.lod);
        worldgen_memo_reset_stats();
        uint64_t toff[64], ton[64];
        for (int i = 0; i < 64; ++i) {
            int arm = i % 2; /* even OFF, odd ON */
            worldgen_memo_enable(arm);
            /* Drain the world window first so the frame below measures the
               LOD slice + render, not world streaming. */
            for (int k = 0; k < 100000; ++k) {
                WorldStepResult r = world_stream_step(game.world);
                if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
            }
            const uint64_t t0 = now_ns();
            (void)lod_stream_step(game.lod);
            voxel_renderer_set_lod_stats(0);
            voxel_renderer_draw(&fb, &game);
            const uint64_t t1 = now_ns();
            if (arm == 0) toff[i / 2] = t1 - t0;
            else ton[i / 2] = t1 - t0;
        }
        uint64_t cc, hh, mm;
        worldgen_memo_stats(&cc, &hh, &mm);
        printf("refill-frame: off med %.2fms on med %.2fms "
               "(memo calls=%llu hits=%llu misses=%llu)\n",
               med_u64(toff, 32), med_u64(ton, 32), cc, hh, mm);
        free(fb.pixels);
        game_free(&game);
        voxel_renderer_shutdown();
    }

    /* ---- 3. exactness: full-window memcmp + scene frame hashes ------- */
    {
        static const char *scenes[] = {"flat", "far", "high", "water",
                                       "region", "worldgen"};
        static const float phases[] = {0.35f, 0.02f};
        for (int s = 0; s < 2; ++s) {
            /* Full-window cell memcmp OFF vs ON. */
            static uint8_t snap[LOD1_CACHE_CHUNKS][LOD1_CHUNK_BYTES];
            static uint8_t snap_sec[LOD1_CACHE_CHUNKS][LOD1_SECTIONS_Y];
            for (int arm = 0; arm < 2; ++arm) {
                Lod *lod = NULL;
                LodConfig cfg;
                memset(&cfg, 0, sizeof(cfg));
                cfg.seed = seeds[s];
                cfg.generator_version = VERSION;
                if (!lod_create(&cfg, &lod)) return 3;
                worldgen_memo_enable(arm);
                lod_request_window(lod, 432, 432);
                int steps = 0;
                while (lod_stream_step(lod)) {
                    if (++steps > 100000) break;
                }
                const int expect = LOD1_CACHE_CHUNKS * lod_slice_count(lod);
                REQUIRE(steps == expect,
                        "seed %08x arm %d: expected %d steps, got %d",
                        seeds[s], arm, expect, steps);
                REQUIRE(lod_pending_chunks(lod) == 0,
                        "seed %08x arm %d: window not complete", seeds[s],
                        arm);
                const int wx =
                    432 / LOD1_CHUNK_BLOCKS - LOD1_CACHE_SIDE / 2;
                const int wz =
                    432 / LOD1_CHUNK_BLOCKS - LOD1_CACHE_SIDE / 2;
                for (int i = 0; i < LOD1_CACHE_CHUNKS; ++i) {
                    const uint8_t *secs = NULL;
                    const uint8_t *cc = lod1_chunk_view(
                        lod, wx + (i % LOD1_CACHE_SIDE),
                        wz + (i / LOD1_CACHE_SIDE), &secs);
                    REQUIRE(cc != NULL && secs != NULL,
                            "seed %08x arm %d: chunk view missing", seeds[s],
                            arm);
                    if (cc && secs) {
                        if (arm == 0) {
                            memcpy(snap[i], cc, LOD1_CHUNK_BYTES);
                            memcpy(snap_sec[i], secs, LOD1_SECTIONS_Y);
                        } else {
                            REQUIRE(memcmp(snap[i], cc, LOD1_CHUNK_BYTES) == 0,
                                    "seed %08x chunk %d: CELL bytes differ",
                                    seeds[s], i);
                            REQUIRE(memcmp(snap_sec[i], secs,
                                           LOD1_SECTIONS_Y) == 0,
                                    "seed %08x chunk %d: SECTION flags differ",
                                    seeds[s], i);
                        }
                    }
                }
                lod_destroy(lod);
            }
            /* Scene frame hashes OFF vs ON (drained per arm). */
            Game game;
            memset(&game, 0, sizeof(game));
            if (!game_init(&game, seeds[s])) return 7;
            game.settings.render_dist = RENDER_DIST_FAR;
            voxel_renderer_set_size(240, 240);
            voxel_renderer_set_hud_enabled(0);
            Fbdev fb = {0};
            fb.width = 240;
            fb.height = 240;
            fb.pixels = calloc((size_t)240 * 240, sizeof(uint32_t));
            if (!fb.pixels) return 4;
            for (int si = 0; si < 6; ++si) {
                if (!preview_setup_scene(&game, scenes[si])) {
                    REQUIRE(0, "scene setup failed: %s", scenes[si]);
                    continue;
                }
                for (int pi = 0; pi < 2; ++pi) {
                    game.day_phase = phases[pi];
                    uint64_t hashes[2] = {0, 0};
                    for (int arm = 0; arm < 2; ++arm) {
                        worldgen_memo_enable(arm);
                        /* World only; distant filled per arm below. */
                        world_request_window(game.world, ((int)game.x) >> 4,
                                             ((int)game.z) >> 4);
                        for (int k = 0; k < 300000; ++k) {
                            WorldStepResult r =
                                world_stream_step(game.world);
                            if (r == WORLD_STEP_READY ||
                                r == WORLD_STEP_ERROR)
                                break;
                        }
                        lod_set_seed(game.lod, seeds[s]);
                        lod_request_window(game.lod, (int)game.x, (int)game.z);
                        for (int k = 0; k < 100000; ++k)
                            if (!lod_stream_step(game.lod)) break;
                        for (int w = 0; w < 2; ++w) {
                            voxel_renderer_set_lod_stats(0);
                            voxel_renderer_draw(&fb, &game);
                        }
                        hashes[arm] =
                            frame_hash(fb.pixels, (size_t)240 * 240);
                    }
                    REQUIRE(hashes[0] == hashes[1],
                            "seed %08x %s ph %.2f: frame hash differs "
                            "%llx vs %llx",
                            seeds[s], scenes[si], phases[pi], hashes[0],
                            hashes[1]);
                }
            }
            printf("seed %08x: visual gate done\n", seeds[s]);
            free(fb.pixels);
            game_free(&game);
            voxel_renderer_shutdown();
        }
    }

    /* ---- 4. fuzz: seed/version/coordinate switches ------------------- */
    {
        /* NOTE: MINENANO_WORLDGEN_VERSION is the only valid version; other
           versions error before reaching the memo. The fuzz covers valid
           space plus seed switches and out-of-range coords. */
        uint32_t vseed = 0x51ed2701u;
        const uint32_t seedset[4] = {0x51ed2701u, 0xABCDEF01u, 0x12345678u,
                                     0u};
        for (int i = 0; i < 40000; ++i) {
            vseed ^= vseed << 13;
            vseed ^= vseed >> 17;
            vseed ^= vseed << 5;
            const uint32_t seed = seedset[vseed & 3];
            /* x,z span valid, borders, and out-of-range in both signs. */
            const int x = (int)(vseed % 941) - 40;
            const int z = (int)((vseed >> 9) % 941) - 40;
            const int a = worldgen_surface_height(seed, VERSION, x, z);
            worldgen_memo_enable(1);
            const int b = worldgen_surface_height(seed, VERSION, x, z);
            const int c = worldgen_surface_height(seed, VERSION, x, z);
            worldgen_memo_enable(0);
            const int d = worldgen_surface_height(seed, VERSION, x, z);
            if (a != b || b != c || c != d) {
                REQUIRE(0,
                        "fuzz %d: seed=%08x (%d,%d): off=%d on1=%d on2=%d",
                        i, seed, x, z, a, b, c);
                break;
            }
        }
        /* Invalid versions must behave identically both arms (error path,
           never cached). */
        for (int i = 0; i < 1000; ++i) {
            const int x = (i * 37) % WORLD_WIDTH;
            const int z = (i * 53) % WORLD_DEPTH;
            worldgen_memo_enable(0);
            const int a = worldgen_surface_height(7u, 5u, x, z);
            worldgen_memo_enable(1);
            const int b = worldgen_surface_height(7u, 5u, x, z);
            if (a != b || a >= 0) {
                REQUIRE(0, "fuzz invalid version: got %d vs %d", a, b);
                break;
            }
        }
        puts("fuzz done");
    }

    worldgen_memo_enable(0);
    if (failures) {
        printf("lod_memo_ab FAILED (%d)\n", failures);
        return 1;
    }
    puts("lod_memo_ab passed");
    return 0;
}
