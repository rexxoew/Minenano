/* Which streaming step owns the slow frame: streamcostprobe.
 *
 * The device's calibration screen measures whole `voxel_renderer_draw` calls
 * and nothing else, so the cost of keeping the world and the distant cache
 * resident is invisible in every performance number the project has. This probe
 * times the two steps that do that work, separately, while the camera walks:
 *
 *   world_stream_step  one bounded unit of world work: a section read, a
 *                      section generate, a column write, or a column relight
 *   lod_stream_step    one whole LOD1 chunk (16x64x16 = 16,384 cells, each
 *                      eight worldgen derivations)
 *
 * They are called from the same place in the shipping frame loop
 * (`game_load_progress` -> `game_step_lod` + `world_stream_step`, once per
 * fixed-step substep, up to five per rendered frame), so separating them is
 * what turns "the frame was slow" into "the frame was slow because of X".
 *
 * DESKTOP BENCHMARK. No RG Nano number is implied by anything here.
 *
 * Usage: stream_cost_probe [seconds] [render_dist]
 */
#include "game.h"
#include "lod.h"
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
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds = (uint64_t)(count.QuadPart / frequency.QuadPart);
    const uint64_t remainder = (uint64_t)(count.QuadPart % frequency.QuadPart);
    return seconds * 1000000000u + remainder * 1000000000u /
           (uint64_t)frequency.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}
#endif

#define TEST_SEED 0x51ed2701u

typedef struct {
    const char *name;
    unsigned long long calls;
    unsigned long long work;      /* calls that did something */
    double total_ms;
    double worst_ms;
} Probe;

static void note(Probe *p, uint64_t ns, int did_work) {
    const double ms = (double)ns / 1e6;
    ++p->calls;
    if (did_work) ++p->work;
    p->total_ms += ms;
    if (ms > p->worst_ms) p->worst_ms = ms;
}

int main(int argc, char **argv) {
    const double seconds = argc > 1 ? atof(argv[1]) : 20.0;
    const int dist = argc > 2 ? atoi(argv[2]) : 2;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) return 2;
    if (!game_new_world(&game, TEST_SEED)) return 3;
    game.settings.render_dist = (uint8_t)dist;
    game.x = (float)WORLD_WIDTH * 0.5f;
    game.y = 72.0f;
    game.z = (float)WORLD_DEPTH * 0.5f;
    game.yaw = 0.0f;
    game.pitch = -0.18f;

    /* Settle: the first window and the first LOD1 cache are the cold case and
       would swamp the steady-state figures the frame loop actually pays. */
    for (int i = 0; i < 400000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod) {
        for (int i = 0; i < 200000; ++i)
            if (!lod_stream_step(game.lod)) break;
    }

    Probe world = {"world_stream_step", 0, 0, 0.0, 0.0};
    Probe lod = {"lod_stream_step", 0, 0, 0.0, 0.0};
    Probe game_frame = {"game_update", 0, 0, 0.0, 0.0};

    const uint64_t deadline = now_ns() + (uint64_t)(seconds * 1e9);
    unsigned long long frames = 0;
    int step = 0;
    double walked = 0.0;
    while (now_ns() < deadline) {
        /* Walk forward. The step is deliberately small and the distance is
           tracked, because the interesting figure is per *block walked*: a
           window only re-centres every 96 blocks, so a probe that sprints
           measures a re-centre rate no player can reach. The view is swept
           slowly too — the LOD window follows the position, not the yaw. */
        game.yaw = (float)step * 0.004f;
        game.x += 0.002f;
        game.z += 0.0008f;
        walked += 0.002f;
        if (game.x > 500.0f) game.x = 340.0f;

        uint64_t start = now_ns();
        game_update(&game, INPUT_FORWARD, 0, 1.0f / 60.0f);
        note(&game_frame, now_ns() - start, 1);

        start = now_ns();
        const WorldStepResult r = world_stream_step(game.world);
        note(&world, now_ns() - start, r == WORLD_STEP_PENDING);

        if (game.lod) {
            start = now_ns();
            const int did = lod_stream_step(game.lod);
            note(&lod, now_ns() - start, did);
        }
        ++frames;
        ++step;
    }

    printf("frames %llu, %.1f s wall\n", frames, seconds);
    printf("%-20s %10s %10s %10s %10s %10s\n", "step", "calls", "worked",
           "total ms", "mean ms", "worst ms");
    const Probe *all[] = {&game_frame, &world, &lod};
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); ++i) {
        const Probe *p = all[i];
        printf("%-20s %10llu %10llu %10.1f %10.4f %10.1f\n", p->name, p->calls,
               p->work, p->total_ms,
               p->calls ? p->total_ms / (double)p->calls : 0.0, p->worst_ms);
    }
    /* The number that matters: how often a single step would blow a 33 ms
       frame on its own, and how much of the wall clock the two steps took
       together. */
    const double combined = world.total_ms + lod.total_ms;
    printf("combined streaming %.1f ms of %.1f ms wall (%.1f%%), worst single "
           "step %.1f ms\n",
           combined, seconds * 1000.0, 100.0 * combined / (seconds * 1000.0),
           world.worst_ms > lod.worst_ms ? world.worst_ms : lod.worst_ms);

    /* Rate-independent figures. A player sprints at about 5.6 blocks/s, so
       these are the ones to carry into a device estimate; the wall-clock share
       above depends on how fast this probe happens to run. */
    printf("walked %.0f blocks (%.1f blocks/s); LOD1 chunks per 100 blocks "
           "walked: %.1f; streaming ms per 100 blocks: %.1f\n",
           walked, seconds > 0.0 ? walked / seconds : 0.0,
           walked > 0.0 ? 100.0 * (double)lod.work / walked : 0.0,
           walked > 0.0 ? 100.0 * (world.total_ms + lod.total_ms) / walked : 0.0);
    printf("per window shift (7 chunks): mean %.1f ms, worst case if every "
           "chunk is the worst seen %.1f ms\n",
           7.0 * (lod.work ? lod.total_ms / (double)lod.work : 0.0),
           7.0 * lod.worst_ms);

    game_free(&game);
    return 0;
}
