/* New-world load cost: how much CPU the loading screen spends, and on what.
 *
 * Replays the loading path of game_load_progress while !world_ready (one LOD
 * step, then one world unit, per call) with the two halves timed apart, and
 * counts the calls the window needs. The shipping loop runs one call per
 * fixed 1/60 s substep, so the call count is also the wall-clock floor of the
 * loading screen on a fast host (calls / 60 s); the CPU columns say what the
 * device pays per call on top of that.
 *
 * DESKTOP BENCHMARK. No RG Nano number is implied by anything here.
 *
 * Usage: load_time_bench [seed]
 */
#include "game.h"
#include "lod.h"
#include "lod2.h"
#include "world.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static double now_ms(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
#else
#include <time.h>
static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
#endif

int main(int argc, char **argv) {
    const uint32_t seed =
        argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 0) : 0x51ed2701u;
    Game game;
    memset(&game, 0, sizeof game);
    if (!game_alloc(&game)) return 2;
    if (!game_new_world(&game, seed)) return 3;

    double world_ms = 0.0, lod_ms = 0.0, world_max = 0.0, lod_max = 0.0;
    double call_max = 0.0;
    int calls = 0, world_work = 0, lod_work = 0;
    const double t_start = now_ms();
    for (; calls < 100000; ++calls) {
        double t0 = now_ms();
        int lod_busy = 0;
        if (game.lod) lod_busy = lod_stream_step(game.lod);
        if (game.lod2 && !lod_busy) (void)lod2_stream_step(game.lod2);
        const double t1 = now_ms();
        const WorldStepResult r = world_stream_step(game.world);
        const double t2 = now_ms();
        lod_ms += t1 - t0;
        world_ms += t2 - t1;
        if (t1 - t0 > lod_max) lod_max = t1 - t0;
        if (t2 - t1 > world_max) world_max = t2 - t1;
        if (t2 - t0 > call_max) call_max = t2 - t0;
        if (lod_busy) ++lod_work;
        if (r == WORLD_STEP_PENDING) ++world_work;
        if (r == WORLD_STEP_ERROR) {
            fprintf(stderr, "stream error\n");
            return 4;
        }
        if (r != WORLD_STEP_PENDING) {
            ++calls;
            break;
        }
    }
    const double wall = now_ms() - t_start;
    printf("load_time_bench seed=0x%08x\n", seed);
    printf("calls to world ready %d (%.2f s at one call per 1/60 s substep)\n",
           calls, (double)calls / 60.0);
    printf("world units %d: total %.1f ms, mean %.3f, max %.2f ms\n",
           world_work, world_ms, world_work ? world_ms / world_work : 0.0,
           world_max);
    printf("lod steps   %d: total %.1f ms, mean %.3f, max %.2f ms\n", lod_work,
           lod_ms, lod_work ? lod_ms / lod_work : 0.0, lod_max);
    printf("cpu total %.1f ms (wall %.1f ms), worst call %.2f ms\n",
           world_ms + lod_ms, wall, call_max);
    printf("lod ready chunks at world ready: %d\n",
           game.lod ? lod_ready_chunks(game.lod) : -1);
    game_free(&game);

    /* The shipping entry point: how many game_load_progress calls (one per
       1/60 s substep in src/main.c) the loading screen lasts. A different
       seed so the region files the replay above wrote are not reused. */
    Game live;
    memset(&live, 0, sizeof live);
    if (!game_alloc(&live)) return 2;
    if (!game_new_world(&live, seed ^ 0x9e3779b9u)) return 3;
    int live_calls = 0;
    double live_max = 0.0;
    const double l0 = now_ms();
    while (live_calls < 100000) {
        const double c0 = now_ms();
        const WorldStepResult r = game_load_progress(&live);
        const double dc = now_ms() - c0;
        if (dc > live_max) live_max = dc;
        ++live_calls;
        if (r == WORLD_STEP_ERROR) return 4;
        if (r == WORLD_STEP_READY && live.world_ready) break;
    }
    const double live_wall = now_ms() - l0;
    printf("game_load_progress: %d calls to ready (>= %.2f s of substeps), "
           "%.1f ms cpu, worst call %.2f ms, lod ready %d\n",
           live_calls, (double)live_calls / 60.0, live_wall, live_max,
           live.lod ? lod_ready_chunks(live.lod) : -1);
    game_free(&live);
    return 0;
}
