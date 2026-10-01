/* LOD1 chunk slicing — hitch measurement (§7, §12, §13).
 *
 * Replicates main.c's frame loop (accumulator + FIXED_STEP + MAX_SUBSTEPS=5),
 * times simulation separately from game_load_progress (world + LOD1 + LOD2
 * streaming), walks the player, and measures per-frame simulation, streaming,
 * renderer, other and total, plus per-call streaming distribution. The harness
 * frame is a host work-frame (no input-device wait or framebuffer presentation);
 * it is not a claim about physical RG Nano frame time. Runs A/B through the SAME
 * binary and writes aggregate percentiles plus a raw per-frame timeline.
 *
 * Usage: slice_hitch.exe <atlas> <slices> <seconds> <out.csv>
 */
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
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
    return (uint64_t)c.QuadPart * 1000000000ull / (uint64_t)f.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec v;
    if (clock_gettime(CLOCK_MONOTONIC, &v) != 0) return 0;
    return (uint64_t)v.tv_sec * 1000000000ull + (uint64_t)v.tv_nsec;
}
#endif

#define FIXED_STEP 0.016666667f
#define MAX_SUBSTEPS 5

static int cmp_u64(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}
static uint64_t pct(const uint64_t *sorted, size_t n, double p) {
    if (n == 0) return 0;
    size_t i = (size_t)(p * (double)(n - 1) + 0.5);
    if (i >= n) i = n - 1;
    return sorted[i];
}

static void print_stats(const char *label, const uint64_t *sorted, size_t n) {
    const double ms = 1e6;
    (void)printf("  %-8s ms: p50 %.3f p95 %.3f p99 %.3f max %.3f\n", label,
                 (double)pct(sorted, n, 0.50) / ms,
                 (double)pct(sorted, n, 0.95) / ms,
                 (double)pct(sorted, n, 0.99) / ms,
                 (double)pct(sorted, n, 1.00) / ms);
}

static void write_stats(FILE *out, const char *label, int slices,
                        const uint64_t *sorted, size_t n) {
    const double ms = 1e6;
    (void)fprintf(out, "%s,%d,%.4f,%.4f,%.4f,%.4f\n", label, slices,
                  (double)pct(sorted, n, 0.50) / ms,
                  (double)pct(sorted, n, 0.95) / ms,
                  (double)pct(sorted, n, 0.99) / ms,
                  (double)pct(sorted, n, 1.00) / ms);
}

/* Cost to complete the exact same 7x7 LOD1 cache in A and B. This is separate
   from the fixed-frame hitch sample: at the same 480-frame cutoff a sliced arm
   may correctly have fewer COMPLETE chunks, so comparing only its accumulated
   frame streaming time would compare different amounts of work. */
static int measure_full_lod_fill(int slices, uint64_t *elapsed_out,
                                 int *steps_out, int *ready_out) {
    LodConfig config;
    memset(&config, 0, sizeof(config));
    config.seed = 0x51ed2701u;
    config.generator_version = MINENANO_WORLDGEN_VERSION;
    Lod *lod = NULL;
    if (!lod_create(&config, &lod)) return 0;
    if (lod_set_slice_count(lod, slices) != slices) {
        lod_destroy(lod);
        return 0;
    }
    lod_request_window(lod, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
    const uint64_t start = now_ns();
    int steps = 0;
    for (int i = 0; i < 2000000 && lod_pending_chunks(lod) > 0; ++i) {
        if (!lod_stream_step(lod)) {
            lod_destroy(lod);
            return 0;
        }
        ++steps;
    }
    const uint64_t end = now_ns();
    const int ready = lod_ready_chunks(lod);
    const int pending = lod_pending_chunks(lod);
    lod_destroy(lod);
    if (pending != 0 || ready != LOD1_CACHE_CHUNKS) return 0;
    *elapsed_out = end - start;
    *steps_out = steps;
    *ready_out = ready;
    return 1;
}

static int run_interleaved_fill_ab(int repetitions, const char *csv_path) {
    FILE *csv = csv_path ? fopen(csv_path, "wb") : NULL;
    if (csv)
        (void)fprintf(csv, "order,arm,slices,chunks,steps,fill_ms\n");
    uint64_t times[2][64];
    int count[2] = {0, 0};
    int order = 0;
    for (int rep = 0; rep < repetitions; ++rep) {
        /* Alternate A and B order by pair: A/B then B/A, keeping both policies
           in one process and reducing warm-cache/order bias. */
        for (int pass = 0; pass < 2; ++pass) {
            const int arm = ((rep & 1) == 0) ? pass : 1 - pass;
            const int slices = arm ? LOD1_SLICE_DEFAULT : 1;
            uint64_t elapsed = 0;
            int steps = 0, ready = 0;
            if (!measure_full_lod_fill(slices, &elapsed, &steps, &ready)) {
                if (csv) (void)fclose(csv);
                return 0;
            }
            if (count[arm] < 64) times[arm][count[arm]++] = elapsed;
            (void)printf("order %d arm %c slices %d chunks %d steps %d fill %.3f ms\n",
                         order, arm ? 'B' : 'A', slices, ready, steps,
                         (double)elapsed / 1e6);
            if (csv)
                (void)fprintf(csv, "%d,%c,%d,%d,%d,%.4f\n", order,
                              arm ? 'B' : 'A', slices, ready, steps,
                              (double)elapsed / 1e6);
            ++order;
        }
    }
    if (csv) (void)fclose(csv);
    if (count[0] == 0 || count[1] == 0) return 0;
    qsort(times[0], (size_t)count[0], sizeof(uint64_t), cmp_u64);
    qsort(times[1], (size_t)count[1], sizeof(uint64_t), cmp_u64);
    const double a_ms = (double)pct(times[0], (size_t)count[0], 0.50) / 1e6;
    const double b_ms = (double)pct(times[1], (size_t)count[1], 0.50) / 1e6;
    (void)printf("fixed-set fill medians: A(1) %.3f ms; B(%d) %.3f ms; delta %.2f%%; n=%d pairs\n",
                 a_ms, LOD1_SLICE_DEFAULT, b_ms,
                 a_ms > 0.0 ? 100.0 * (b_ms - a_ms) / a_ms : 0.0,
                 count[0] < count[1] ? count[0] : count[1]);
    return 1;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "fill-ab") == 0) {
        const int repetitions = argc > 2 ? atoi(argv[2]) : 3;
        const char *csv_path = argc > 3 ? argv[3] : NULL;
        if (repetitions <= 0 || repetitions > 32) return 2;
        return run_interleaved_fill_ab(repetitions, csv_path) ? 0 : 1;
    }
    if (argc < 4) return 2;
    const char *atlas = argv[1];
    const int slices = atoi(argv[2]);
    const double seconds = atof(argv[3]);
    const char *csv = argc > 4 ? argv[4] : NULL;

    if (!voxel_renderer_load_atlas(atlas)) return 3;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) return 4;
    /* Shipping defaults: lighting on, render distance NORMAL. Set them, then
       create the world and choose the slice count BEFORE the first stream step.
       game_init drains the world internally, which would otherwise let its
       default-slice policy partially generate chunks before this harness could
       set A/B and would invalidate the comparison. */
    game.settings.lighting = 1;
    game.settings.render_dist = RENDER_DIST_NORMAL;
    if (!game_new_world(&game, 0x51ed2701u)) {
        game_free(&game);
        return 4;
    }
    if (game.lod && lod_set_slice_count(game.lod, slices) != slices) {
        game_free(&game);
        return 4;
    }
    int world_ready = 0;
    for (int i = 0; i < 200000; ++i) {
        const WorldStepResult result = game_load_progress(&game);
        if (result == WORLD_STEP_READY) {
            world_ready = 1;
            break;
        }
        if (result == WORLD_STEP_ERROR) break;
    }
    if (!world_ready) {
        game_free(&game);
        return 4;
    }
    /* Start the measured trajectory with an EMPTY LOD1 cache for every arm.
       Initialization had to stream the detailed window, and therefore made a
       policy-dependent amount of LOD1 progress; throw that away identically. */
    lod_set_seed(game.lod, game.seed);
    game.x = WORLD_WIDTH * 0.5f;
    game.z = WORLD_DEPTH * 0.5f;
    lod_request_window(game.lod, (int)game.x, (int)game.z);
    voxel_renderer_set_lod_enabled(1);

    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc(240u * 240u, sizeof(uint32_t));
    if (!fb.pixels) return 5;

    uint64_t *frame_ns = (uint64_t *)malloc(sizeof(uint64_t) * 200000);
    uint64_t *sim_ns = (uint64_t *)malloc(sizeof(uint64_t) * 200000);
    uint64_t *request_ns = (uint64_t *)malloc(sizeof(uint64_t) * 200000);
    uint64_t *stream_ns = (uint64_t *)malloc(sizeof(uint64_t) * 200000);
    uint64_t *renderer_ns = (uint64_t *)malloc(sizeof(uint64_t) * 200000);
    uint64_t *other_ns = (uint64_t *)malloc(sizeof(uint64_t) * 200000);
    float *frame_x = (float *)malloc(sizeof(float) * 200000);
    float *frame_z = (float *)malloc(sizeof(float) * 200000);
    int *lod_ready = (int *)malloc(sizeof(int) * 200000);
    int *lod_pending = (int *)malloc(sizeof(int) * 200000);
    int *lod_generating = (int *)malloc(sizeof(int) * 200000);
    uint64_t *call_ns = (uint64_t *)malloc(sizeof(uint64_t) * 2000000);
    if (!frame_ns || !sim_ns || !request_ns || !stream_ns || !renderer_ns ||
        !other_ns || !frame_x || !frame_z || !lod_ready || !lod_pending ||
        !lod_generating || !call_ns)
        return 6;
    size_t frames = 0, calls = 0;
    uint64_t worst_frame = 0, worst_stream = 0, worst_call = 0;
    uint64_t total_stream = 0, total_frame = 0;
    double worst_frame_x = 0, worst_frame_z = 0;

    /* A FIXED frame count, not a wall-clock deadline: every arm must walk the
       same distance and generate the same set of chunks, or the totals would
       not be comparable (the task's interleaved same-trajectory requirement).
       `seconds` is now the frame budget converted at 60 FPS. */
    const size_t frame_budget = (size_t)(seconds * 60.0);
    double walked_blocks = 0.0;
    float accumulator = 0.0f;
    game.x = WORLD_WIDTH * 0.5f;
    game.z = WORLD_DEPTH * 0.5f;

    while (frames < frame_budget && frames < 200000) {
        const uint64_t f0 = now_ns();
        /* Walk diagonally at ~5.6 blocks/s, wrapping inside the world. */
        game.x += 3.9f * FIXED_STEP;
        game.z += 3.9f * FIXED_STEP;
        walked_blocks += 3.9f * FIXED_STEP * 1.41421356f;
        if (game.x > WORLD_WIDTH - 40.0f) game.x = 40.0f;
        if (game.z > WORLD_DEPTH - 40.0f) game.z = 40.0f;
        const uint64_t request0 = now_ns();
        world_request_window(game.world, (int)game.x >> 4, (int)game.z >> 4);
        lod_request_window(game.lod, (int)game.x, (int)game.z);
        const uint64_t request1 = now_ns();

        accumulator += FIXED_STEP;
        int substeps = 0;
        uint64_t sim_total = 0, stream_total = 0;
        while (accumulator >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
            accumulator -= FIXED_STEP;
            ++substeps;
            uint64_t c0 = now_ns();
            game_update(&game, 0, 0, FIXED_STEP);
            uint64_t c1 = now_ns();
            sim_total += c1 - c0;
            c0 = now_ns();
            (void)game_load_progress(&game);
            c1 = now_ns();
            stream_total += c1 - c0;
            if (calls < 2000000) call_ns[calls++] = c1 - c0;
        }
        const uint64_t render0 = now_ns();
        voxel_renderer_draw(&fb, &game);
        const uint64_t render1 = now_ns();
        const uint64_t f1 = now_ns();
        const uint64_t frame_elapsed = f1 - f0;
        const uint64_t request_elapsed = request1 - request0;
        const uint64_t render_elapsed = render1 - render0;
        uint64_t measured = request_elapsed + sim_total + stream_total +
                            render_elapsed;
        const uint64_t other = frame_elapsed > measured ? frame_elapsed - measured : 0;
        total_stream += stream_total;
        total_frame += frame_elapsed;
        if (frames < 200000) {
            frame_ns[frames] = frame_elapsed;
            sim_ns[frames] = sim_total;
            request_ns[frames] = request_elapsed;
            stream_ns[frames] = stream_total;
            renderer_ns[frames] = render_elapsed;
            other_ns[frames] = other;
            frame_x[frames] = game.x;
            frame_z[frames] = game.z;
            lod_ready[frames] = lod_ready_chunks(game.lod);
            lod_pending[frames] = lod_pending_chunks(game.lod);
            lod_generating[frames] = lod_generating_chunks(game.lod);
            ++frames;
        }
        if (stream_total > worst_stream) worst_stream = stream_total;
        if (f1 - f0 > worst_frame) {
            worst_frame = f1 - f0;
            worst_frame_x = game.x;
            worst_frame_z = game.z;
        }
    }

    /* Recompute worst single call. */
    for (size_t i = 0; i < calls; ++i)
        if (call_ns[i] > worst_call) worst_call = call_ns[i];

    /* Preserve frame order before sorting the percentile samples. */
    if (csv) {
        char timeline_path[512];
        (void)snprintf(timeline_path, sizeof(timeline_path), "%s.frames.csv", csv);
        FILE *timeline = fopen(timeline_path, "wb");
        if (timeline) {
            (void)fprintf(timeline,
                          "frame,slices,x,z,frame_ms,sim_ms,request_ms,stream_ms,renderer_ms,other_ms,lod_ready,lod_pending,lod_generating\n");
            for (size_t i = 0; i < frames; ++i)
                (void)fprintf(timeline,
                              "%zu,%d,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d,%d\n",
                              i, slices, (double)frame_x[i], (double)frame_z[i],
                              (double)frame_ns[i] / 1e6,
                              (double)sim_ns[i] / 1e6,
                              (double)request_ns[i] / 1e6,
                              (double)stream_ns[i] / 1e6,
                              (double)renderer_ns[i] / 1e6,
                              (double)other_ns[i] / 1e6,
                              lod_ready[i], lod_pending[i], lod_generating[i]);
            (void)fclose(timeline);
        }
    }

    qsort(frame_ns, frames, sizeof(uint64_t), cmp_u64);
    qsort(sim_ns, frames, sizeof(uint64_t), cmp_u64);
    qsort(request_ns, frames, sizeof(uint64_t), cmp_u64);
    qsort(stream_ns, frames, sizeof(uint64_t), cmp_u64);
    qsort(renderer_ns, frames, sizeof(uint64_t), cmp_u64);
    qsort(other_ns, frames, sizeof(uint64_t), cmp_u64);
    qsort(call_ns, calls, sizeof(uint64_t), cmp_u64);

    uint64_t lod_fill_ns = 0;
    int lod_fill_steps = 0, lod_fill_ready = 0;
    if (!measure_full_lod_fill(slices, &lod_fill_ns, &lod_fill_steps,
                               &lod_fill_ready))
        return 7;

    const double ms = 1e6;
    (void)printf("slices=%2d frames=%zu calls=%zu  worst_frame_pos=(%.0f,%.0f)\n",
                 slices, frames, calls, (double)worst_frame_x,
                 (double)worst_frame_z);
    print_stats("frame", frame_ns, frames);
    print_stats("sim", sim_ns, frames);
    print_stats("request", request_ns, frames);
    print_stats("stream", stream_ns, frames);
    print_stats("renderer", renderer_ns, frames);
    print_stats("other", other_ns, frames);
    print_stats("call", call_ns, calls);
    (void)printf("  worst frame %.3f ms  worst stream-in-frame %.3f ms  "
                 "worst call %.3f ms\n",
                 (double)worst_frame / ms, (double)worst_stream / ms,
                 (double)worst_call / ms);
    (void)printf("  TOTAL over %zu frames: stream %.2f ms (%.1f%% of frame)  "
                 "frame %.2f ms  walked %.1f blocks\n",
                 frames, (double)total_stream / ms,
                 total_frame ? 100.0 * (double)total_stream /
                                   (double)total_frame : 0.0,
                 (double)total_frame / ms, walked_blocks);
    (void)printf("  fixed-set LOD1 fill: %d/%d chunks, %d steps, %.2f ms\n",
                 lod_fill_ready, LOD1_CACHE_CHUNKS, lod_fill_steps,
                 (double)lod_fill_ns / ms);

    if (csv) {
        FILE *out = fopen(csv, "wb");
        if (out) {
            (void)fprintf(out,
                          "metric,slices,p50_ms,p95_ms,p99_ms,max_ms\n");
            write_stats(out, "frame", slices, frame_ns, frames);
            write_stats(out, "sim", slices, sim_ns, frames);
            write_stats(out, "request", slices, request_ns, frames);
            write_stats(out, "stream", slices, stream_ns, frames);
            write_stats(out, "renderer", slices, renderer_ns, frames);
            write_stats(out, "other", slices, other_ns, frames);
            write_stats(out, "call", slices, call_ns, calls);
            (void)fclose(out);
        }
        char fill_path[512];
        (void)snprintf(fill_path, sizeof(fill_path), "%s.fill.csv", csv);
        FILE *fill = fopen(fill_path, "wb");
        if (fill) {
            (void)fprintf(fill, "slices,chunks,steps,total_lod_ms\n%d,%d,%d,%.4f\n",
                          slices, lod_fill_ready, lod_fill_steps,
                          (double)lod_fill_ns / ms);
            (void)fclose(fill);
        }
    }

    free(fb.pixels);
    free(frame_ns);
    free(sim_ns);
    free(request_ns);
    free(stream_ns);
    free(renderer_ns);
    free(other_ns);
    free(frame_x);
    free(frame_z);
    free(lod_ready);
    free(lod_pending);
    free(lod_generating);
    free(call_ns);
    game_free(&game);
    voxel_renderer_shutdown();
    return 0;
}
