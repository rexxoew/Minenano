#include "fbdev.h"
#include "game.h"
#include "world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The substep-streaming A/B (task §8) and its decision gate.
 *
 * The gate at the end of `main` exits non-zero if either premise the §8
 * refusal rests on stops holding: the one-unit-per-frame policy must not block
 * the player less than the shipping one during the walk, and the shipping
 * policy must make the window resident in strictly fewer frames. A failure
 * means the decision recorded in docs/UX_GAMEPLAY_REVIEW_APPLIED.md §8 has to
 * be re-opened; the numbers above the verdict are the evidence for it.
 *
 * `src/main.c` runs a fixed-step loop of up to MAX_SUBSTEPS simulation steps
 * per frame and calls `game_load_progress()` once per step. Each call advances
 * at most one 16^3 world section and one LOD unit, and one LOD unit generates
 * a whole LOD1 chunk (16,384 worldgen cells) whenever a chunk is pending. So
 * the streaming work a frame does is proportional to how many substeps that
 * frame ran — and the number of substeps is proportional to how long the
 * PREVIOUS frame took. A slow device therefore asks for more streaming work
 * than a fast one.
 *
 * The question is not "is that more work" (it is, by construction) but whether
 * throttling it to one unit per frame would actually reduce stalls or merely
 * spread the same work over more frames and leave the player waiting at the
 * window edge longer. This program answers that by running the two policies
 * side by side over the same world and the same walk:
 *
 *   A — the shipping policy: one streaming unit per simulation substep.
 *   B — one streaming unit per frame, simulation unchanged.
 *
 * src/main.c is NOT modified. This file replicates the loop's shape.
 *
 * What is measured and what is simulated — the distinction matters:
 *
 *   MEASURED  every `game_load_progress()` call is timed for real, and the
 *             world, the generator and the caches are the shipping ones.
 *   SIMULATED the render cost per frame. Rendering for real would put the host
 *             in a regime the device never sees, so the frame is charged the
 *             device's own measured FRAME LOD OFF figure from
 *             docs/nano_profile-rg_nano-2026-09-25-v2.txt (67.04 ms) by
 *             default, which is what makes the loop run in the device's
 *             substep regime. Pass a different value to explore others.
 *
 * So the frame times below are "device render cost + measured streaming cost",
 * which is the quantity the hypothesis is about. They are not a device
 * measurement and must not be reported as one.
 */

#define FIXED_STEP (1.0 / 60.0)
#define MAX_SUBSTEPS 5
#define DEVICE_RENDER_NS 67040000ull   /* the profile's FRAME LOD OFF, 67.04 ms */

typedef struct {
    uint64_t units;          /* game_load_progress calls */
    uint64_t frames;
    uint64_t stall_frames;   /* the substep cap was hit */
    uint64_t blocked_frames; /* the player was stopped at an unready column */
    double streaming_ns;
    double *frame_ns;        /* per frame, for the percentiles */
    size_t frame_capacity;
    size_t frame_count;
    int reached_ready;
    uint64_t ready_frame;
    double ready_seconds;
} Run;

/* The clock, split the same way src/game/calib.c splits it: the host suite
   builds for x86_64-windows-gnu, where clock_gettime is not declared. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static double ns_per_count = 0.0;
    LARGE_INTEGER count;
    if (ns_per_count == 0.0) {
        LARGE_INTEGER frequency;
        if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart == 0)
            return 0;
        ns_per_count = 1.0e9 / (double)frequency.QuadPart;
    }
    if (!QueryPerformanceCounter(&count)) return 0;
    return (uint64_t)((double)count.QuadPart * ns_per_count);
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull + (uint64_t)value.tv_nsec;
}
#endif

static int compare_double(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static double percentile(const Run *run, double fraction) {
    if (run->frame_count == 0) return 0.0;
    size_t index = (size_t)(fraction * (double)(run->frame_count - 1) + 0.5);
    if (index >= run->frame_count) index = run->frame_count - 1;
    return run->frame_ns[index];
}

static void run_record(Run *run, double frame_ns) {
    if (run->frame_count < run->frame_capacity)
        run->frame_ns[run->frame_count++] = frame_ns;
}

/* One frame of the loop, in the shape src/main.c uses it.
 *
 * `per_substep` is the only difference between the two arms. The accumulator,
 * the substep cap and the "faster than the fixed step" remainder path are
 * copied from main.c so the simulation advances identically either way: this
 * A/B changes when streaming happens, never how much the world simulates.
 *
 * `previous_seconds` is the PREVIOUS frame's total duration, which is what
 * main.c's `frame_dt = now - previous` measures: the substep count of frame N
 * is decided by how long frame N-1 took. Returns this frame's total duration.
 */
static double run_frame(Game *game, int per_substep, uint32_t held,
                        double render_ns, double *accumulator,
                        double previous_seconds, Run *run) {
    double streaming_ns = 0.0;
    int substeps = 0;
    *accumulator += previous_seconds;
    while (*accumulator >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
        game_update(game, held, 0, (float)FIXED_STEP);
        if (per_substep) {
            const uint64_t t0 = now_ns();
            (void)game_load_progress(game);
            streaming_ns += (double)(now_ns() - t0);
            ++run->units;
        }
        *accumulator -= FIXED_STEP;
        ++substeps;
    }
    if (substeps == 0) {
        const float step = (float)*accumulator;
        *accumulator = 0.0;
        game_update(game, held, 0, step);
        if (per_substep) {
            const uint64_t t0 = now_ns();
            (void)game_load_progress(game);
            streaming_ns += (double)(now_ns() - t0);
            ++run->units;
        }
    } else if (substeps >= MAX_SUBSTEPS) {
        *accumulator = 0.0;
        ++run->stall_frames;
    }
    if (!per_substep) {
        const uint64_t t0 = now_ns();
        (void)game_load_progress(game);
        streaming_ns += (double)(now_ns() - t0);
        ++run->units;
    }
    if (game->loading_window) ++run->blocked_frames;
    run->streaming_ns += streaming_ns;
    ++run->frames;
    const double frame_ns = render_ns + streaming_ns;
    run_record(run, frame_ns);
    return frame_ns / 1e9;
}

/* The boot: stream the requested window until `world_ready`, then keep going a
 * little so the LOD cache fills too. `limit` bounds the frames either way. */
static void run_boot(Game *game, int per_substep, double render_ns, Run *run,
                     int limit) {
    double accumulator = 0.0;
    double previous = render_ns / 1e9;
    double simulated = 0.0;
    for (int i = 0; i < limit; ++i) {
        previous = run_frame(game, per_substep, 0, render_ns, &accumulator,
                             previous, run);
        simulated += previous;
        if (!run->reached_ready && game->world_ready) {
            run->reached_ready = 1;
            run->ready_frame = run->frames;
            run->ready_seconds = simulated;
        }
        if (run->reached_ready && run->frames > run->ready_frame + 30) break;
    }
}

/* The walk: hold forward and keep walking, so the window has to shift. The
 * quantity that matters is `blocked_frames` — frames where game_update found
 * the leading column unready and refused to move the player, which is the
 * LOADING banner the player actually sees. */
static void run_walk(Game *game, int per_substep, double render_ns, Run *run,
                     int frames) {
    double accumulator = 0.0;
    double previous = render_ns / 1e9;
    run->blocked_frames = 0;
    run->stall_frames = 0;
    run->units = 0;
    run->streaming_ns = 0.0;
    run->frames = 0;
    run->frame_count = 0;
    game->yaw = 0.0f;
    for (int i = 0; i < frames; ++i)
        previous = run_frame(game, per_substep, INPUT_FORWARD, render_ns,
                             &accumulator, previous, run);
}

static void run_init(Run *run, size_t capacity) {
    memset(run, 0, sizeof(*run));
    run->frame_ns = (double *)calloc(capacity, sizeof(double));
    run->frame_capacity = capacity;
}

static void run_free(Run *run) {
    free(run->frame_ns);
    run->frame_ns = NULL;
}

static void report(const char *label, const Run *run) {
    qsort(run->frame_ns, run->frame_count, sizeof(double), compare_double);
    double total = 0.0;
    for (size_t i = 0; i < run->frame_count; ++i) total += run->frame_ns[i];
    const double mean = run->frame_count ? total / (double)run->frame_count : 0;
    (void)printf("%-28s units %8llu  frames %6llu  stall %5llu  blocked %5llu"
                 "  stream %8.1f ms  frame mean %7.2f p50 %7.2f p95 %7.2f "
                 "p99 %7.2f ms\n",
                 label, (unsigned long long)run->units,
                 (unsigned long long)run->frames,
                 (unsigned long long)run->stall_frames,
                 (unsigned long long)run->blocked_frames,
                 run->streaming_ns / 1e6, mean / 1e6,
                 percentile(run, 0.50) / 1e6, percentile(run, 0.95) / 1e6,
                 percentile(run, 0.99) / 1e6);
}

int main(int argc, char **argv) {
    double render_ns = (double)DEVICE_RENDER_NS;
    if (argc > 1) render_ns = strtod(argv[1], NULL);
    if (render_ns <= 0.0) render_ns = (double)DEVICE_RENDER_NS;

    (void)printf("substep streaming A/B — diagnostic, src/main.c untouched\n");
    (void)printf("frame render cost charged: %.2f ms per frame "
                 "(the device's FRAME LOD OFF figure by default)\n\n",
                 render_ns / 1e6);

    const size_t capacity = 200000;
    Run a, b;
    run_init(&a, capacity);
    run_init(&b, capacity);

    /* --- Boot, both policies, each on its own fresh world ----------------- */
    Game ga, gb;
    memset(&ga, 0, sizeof(ga));
    memset(&gb, 0, sizeof(gb));
    if (!game_alloc(&ga) || !game_alloc(&gb)) return 1;
    (void)game_set_lod2_enabled(&ga, 0);
    (void)game_set_lod2_enabled(&gb, 0);
    if (!game_new_world(&ga, 0x51ed2701u)) return 2;
    if (!game_new_world(&gb, 0x51ed2701u)) return 2;

    run_boot(&ga, 1, render_ns, &a, 4000);
    run_boot(&gb, 0, render_ns, &b, 4000);

    (void)printf("BOOT (until the window is resident)\n");
    report("A  one unit per substep", &a);
    report("B  one unit per frame", &b);
    (void)printf("%-28s ready after %llu frames / %.2f s\n",
                 "A  one unit per substep",
                 (unsigned long long)a.ready_frame, a.ready_seconds);
    (void)printf("%-28s ready after %llu frames / %.2f s\n",
                 "B  one unit per frame",
                 (unsigned long long)b.ready_frame, b.ready_seconds);
    (void)printf("\n");

    /* --- Walk, both policies, from their own freshly booted world --------- */
    const int walk_frames = 3000;
    run_walk(&ga, 1, render_ns, &a, walk_frames);
    run_walk(&gb, 0, render_ns, &b, walk_frames);

    (void)printf("WALK (%d frames holding forward, the window has to shift)\n",
                 walk_frames);
    report("A  one unit per substep", &a);
    report("B  one unit per frame", &b);
    (void)printf("\nA blocked (player refused movement): %.2f s of %.2f s "
                 "(%.1f%%)\n",
                 (double)a.blocked_frames * render_ns / 1e9,
                 (double)a.frames * render_ns / 1e9,
                 100.0 * (double)a.blocked_frames / (double)a.frames);
    (void)printf("B blocked (player refused movement): %.2f s of %.2f s "
                 "(%.1f%%)\n",
                 (double)b.blocked_frames * render_ns / 1e9,
                 (double)b.frames * render_ns / 1e9,
                 100.0 * (double)b.blocked_frames / (double)b.frames);

    /* --- The §8 decision gate ---------------------------------------------
     * docs/UX_GAMEPLAY_REVIEW_APPLIED.md §8 kept `game_load_progress()` inside
     * the substep loop and refused the one-unit-per-frame policy on two
     * measured grounds. This pins both, so a change that invalidates either
     * premise fails the suite and forces the decision to be re-opened:
     *
     *   1. the alternative removes no gameplay stall — during the walk it
     *      must not block the player less often than the shipping policy;
     *   2. it costs boot time — the shipping policy must make the window
     *      resident in strictly fewer frames than the alternative.
     *
     * Both arms also have to have reached readiness at all, so a boot that
     * never finishes cannot pass by comparing two zeroes. Exit 1 on failure.
     */
    const int ready_both = a.reached_ready && b.reached_ready;
    const int a_resident_faster = ready_both && a.ready_frame < b.ready_frame;
    const int b_no_stall_win = b.blocked_frames >= a.blocked_frames;
    const int gate_ok = ready_both && a_resident_faster && b_no_stall_win;
    (void)printf("\nsubstep streaming gate: %s (ready A=%llu B=%llu frames; "
                 "walk blocked A=%llu B=%llu frames)\n",
                 gate_ok ? "PASS" : "FAIL",
                 (unsigned long long)a.ready_frame,
                 (unsigned long long)b.ready_frame,
                 (unsigned long long)a.blocked_frames,
                 (unsigned long long)b.blocked_frames);
    if (!ready_both) {
        (void)printf("  FAIL: an arm never made the window resident "
                     "(A=%llu B=%llu frames); the harness cannot decide, "
                     "re-open §8.\n",
                     (unsigned long long)a.ready_frame,
                     (unsigned long long)b.ready_frame);
    } else if (!a_resident_faster) {
        (void)printf("  FAIL: the one-unit-per-frame policy is no longer "
                     "slower to become resident (A=%llu B=%llu frames); "
                     "re-open §8.\n",
                     (unsigned long long)a.ready_frame,
                     (unsigned long long)b.ready_frame);
    } else if (!b_no_stall_win) {
        (void)printf("  FAIL: the one-unit-per-frame policy blocked the "
                     "player less than the shipping policy (A=%llu B=%llu "
                     "frames); re-open §8.\n",
                     (unsigned long long)a.blocked_frames,
                     (unsigned long long)b.blocked_frames);
    }

    run_free(&a);
    run_free(&b);
    game_free(&ga);
    game_free(&gb);
    return gate_ok ? 0 : 1;
}
