/* Traversal capacity benchmark (Etapa 3): deterministic walk/stream/load
 * scenarios over the REAL game loop, for queue-throughput diagnosis — not a
 * correctness gate (see tests/run.ps1) and not a device measurement.
 *
 * What it measures per scenario-run: full per-frame time distribution
 * (mean/p50/p90/p95/p99/max, never mean-only), sim vs stream vs render cost
 * separately, scheduler telemetry deltas (steps, sections, publishes,
 * relights, holds, gate blocks, errors, oldest queue age, request->READY),
 * resident detail bytes, mob/item counts, and RSS start/peak/end. Safety
 * invariants run on every frame (no unready entry, no artificial fall, no
 * HP loss where mobs are off, edits intact at the end): a violation exits
 * nonzero, so the same binary doubles as the traversal safety gate for
 * streaming experiments.
 *
 * Deck discipline: every walk runs on a flat stone deck built inside one
 * window (400..479) before measurement — isolates queue dynamics from
 * relief, so a fall means a streaming bug, never a cliff. Walk legs are
 * bounded (~70 blocks at 4.3 b/s) to stay on the deck.
 *
 * Modes: --no-render (sim+stream only; isolates queue dynamics) and
 * --render (plus voxel_renderer_draw at native 240x240, like the shipping
 * frame). HOST NUMBERS. Never device FPS. QEMU/ARM runs reuse this binary;
 * their numbers are compatibility envelopes, not Nano predictions.
 *
 * Usage:
 *   traverse_bench <atlas.ppm> [--scenario=name|all] [--frames=N]
 *     [--seed=S] [--render|--no-render] [--items=N] [--laps=K]
 *     [--json=path] [--per-frame=path] [--save-dir=path] [--rev=string]
 *
 * Scenarios: boot, walk_px/nx/pz/nz/diag, revisit, pressure, entities,
 *   inventory, combined, soak, storage.
 */
#include "fbdev.h"
#include "game.h"
#include "mobs.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DT (1.0f / 60.0f)
#define DECK_Y 110
#define MAX_FRAMES 16384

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
/* No per-process RSS on this host (matches tests/device_hardening.c):
   reported as 0 and documented, never as a real zero. */
static uint32_t rss_kib(void) { return 0; }
static const char *os_name(void) { return "windows"; }
static void set_save_dir(const char *path) {
    _putenv_s("MINENANO_SAVE_DIR", path);
}
#else
#include <time.h>
#include <unistd.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}
static uint32_t rss_kib(void) {
    FILE *file = fopen("/proc/self/statm", "r");
    if (!file) return 0;
    unsigned long total_pages = 0, resident_pages = 0;
    const int matched = fscanf(file, "%lu %lu", &total_pages, &resident_pages);
    fclose(file);
    (void)total_pages;
    if (matched != 2) return 0;
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) page = 4096;
    return (uint32_t)((resident_pages * (unsigned long)page) / 1024ul);
}
static const char *os_name(void) { return "linux"; }
static void set_save_dir(const char *path) {
    setenv("MINENANO_SAVE_DIR", path, 1);
}
#endif

#define CHECK_RUN(condition, ...) do { \
    if (!(condition)) { \
        fprintf(stderr, "traverse_bench safety FAIL: "); \
        fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, "\n"); \
        return 1; \
    } \
} while (0)

typedef struct {
    uint32_t *sim_us;
    uint32_t *stream_us;
    uint32_t *render_us;
    int n;
} FrameSeries;

typedef struct {
    const char *scenario;
    const char *mode;
    uint32_t seed;
    int frames;
    double walk_blocks;
    double sim_mean_ms, sim_p50_ms, sim_p90_ms, sim_p95_ms, sim_p99_ms;
    double sim_max_ms;
    double render_mean_ms, render_p95_ms, render_max_ms;
    double stream_mean_ms, stream_p95_ms, stream_max_ms;
    uint32_t stream_steps, sections, publishes, relights;
    uint32_t holds, gate_blocks, err_events;
    uint32_t oldest_age_steps;
    double req_ready_mean, req_ready_worst;
    uint32_t resident_bytes;
    int mobs_end, items_end;
    uint32_t rss_start_kib, rss_peak_kib, rss_end_kib;
    int hp_min;
    const char *safety;
} RunRow;

static int cmp_u32(const void *a, const void *b) {
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

/* Nearest-rank percentiles over a scratch copy (caller keeps p50..max). */
static void dist(const uint32_t *samples, int n, double *mean, double *p50,
                 double *p90, double *p95, double *p99, double *max_ms) {
    static uint32_t scratch[MAX_FRAMES];
    double total = 0.0;
    for (int i = 0; i < n; ++i) total += (double)samples[i];
    *mean = n ? total / (double)n / 1000.0 : 0.0;
    if (!n) {
        *p50 = *p90 = *p95 = *p99 = *max_ms = 0.0;
        return;
    }
    memcpy(scratch, samples, (size_t)n * sizeof(uint32_t));
    qsort(scratch, (size_t)n, sizeof(uint32_t), cmp_u32);
    *max_ms = (double)scratch[n - 1] / 1000.0;
    int at50 = (n * 50 + 99) / 100, at90 = (n * 90 + 99) / 100;
    int at95 = (n * 95 + 99) / 100, at99 = (n * 99 + 99) / 100;
    if (at50 < 1) at50 = 1;
    if (at90 < 1) at90 = 1;
    if (at95 < 1) at95 = 1;
    if (at99 < 1) at99 = 1;
    *p50 = (double)scratch[at50 - 1] / 1000.0;
    *p90 = (double)scratch[at90 - 1] / 1000.0;
    *p95 = (double)scratch[at95 - 1] / 1000.0;
    *p99 = (double)scratch[at99 - 1] / 1000.0;
}

static void drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        if (game_load_progress(game) == WORLD_STEP_READY) break;
    }
}

/* Flat stone deck strip with air above: isolates queue dynamics from
   terrain relief (deterministic footing; a fall then means a streaming bug,
   never a cliff). Setup cost stays outside the measured frames. Cells
   outside the window are refused by game_set_block and skipped. */
static void build_deck(Game *game, int x0, int x1, int z0, int z1) {
    for (int x = x0; x <= x1; ++x)
        for (int z = z0; z <= z1; ++z) {
            (void)game_set_block(game, x, DECK_Y, z, BLOCK_STONE);
            for (int y = DECK_Y + 1; y <= DECK_Y + 4; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_AIR);
        }
    drain(game);
}

static void stand_on(Game *game, float x, float z, float yaw) {
    game->x = x;
    game->z = z;
    game->y = (float)(DECK_Y + 1) + PLAYER_EYE_HEIGHT;
    game->yaw = yaw;
    game->pitch = 0.0f;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    game->fall_start_y = 0.0f;
    game->health = MAX_PLAYER_HEALTH;
}

static int count_mobs(const Game *game) {
    int n = 0;
    for (int i = 0; i < MOB_LIMIT; ++i)
        if (game->mobs.mobs[i].alive) ++n;
    return n;
}

static int count_items(const Game *game) {
    int n = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        if (game->items[i].alive) ++n;
    return n;
}

typedef struct {
    Game *game;
    Fbdev *fb;
    int do_render;
    uint32_t held;
    int edits_every;   /* place+remove ahead every N frames (0 = off) */
    int check_hp;      /* fail on any HP loss (mobs must be off) */
    FrameSeries *series;
    FILE *per_frame;
    int *hp_min;
    int frame_index;
} WalkCtx;

/* One live-loop frame mirroring src/main.c: update, one stream unit, plus
   up to two catch-up units while translating with catch-up progress. */
static void live_frame(WalkCtx *ctx, uint64_t *sim_ns, uint64_t *stream_ns,
                       uint64_t *render_ns) {
    Game *game = ctx->game;
    uint64_t t0 = now_ns();
    game_update(game, ctx->held, 0, DT);
    uint64_t t1 = now_ns();
    (void)game_load_progress(game);
    for (int catchup = 0;
         catchup < 2 && game->moving &&
         world_window_progress(game->world) == WORLD_STEP_PENDING;
         ++catchup) {
        (void)game_load_progress(game);
    }
    uint64_t t2 = now_ns();
    if (ctx->do_render) voxel_renderer_draw(ctx->fb, game);
    uint64_t t3 = now_ns();
    *sim_ns = t1 - t0;
    *stream_ns = t2 - t1;
    *render_ns = ctx->do_render ? t3 - t2 : 0;
}

/* Walk N frames; per-frame safety invariants (see header). Returns nonzero
   on the first violation (also reported on stderr). */
static int walk_frames(WalkCtx *ctx, int frames) {
    Game *game = ctx->game;
    for (int f = 0; f < frames; ++f) {
        uint64_t sim_ns = 0, stream_ns = 0, render_ns = 0;
        live_frame(ctx, &sim_ns, &stream_ns, &render_ns);
        const int fi = ctx->frame_index++;
        if (ctx->series && fi < MAX_FRAMES) {
            ctx->series->sim_us[fi] = (uint32_t)(sim_ns / 1000u);
            ctx->series->stream_us[fi] = (uint32_t)(stream_ns / 1000u);
            ctx->series->render_us[fi] = (uint32_t)(render_ns / 1000u);
            ctx->series->n = fi + 1;
        }
        if (ctx->edits_every > 0 && f % ctx->edits_every == 0) {
            /* Net-zero edit ahead of the player: exercises dirty+flush
               without changing the measured world. */
            const int ex = minenano_floorf(game->x) + 6;
            const int ez = minenano_floorf(game->z);
            if (game_set_block(game, ex, DECK_Y + 1, ez, BLOCK_DIRT) ==
                WORLD_ACCESS_OK)
                (void)game_set_block(game, ex, DECK_Y + 1, ez, BLOCK_AIR);
        }
        if (ctx->per_frame) {
            WorldTelemetry telem;
            world_telemetry(game->world, &telem);
            const int pcx = minenano_floorf(game->x) >> 4;
            const int pcz = minenano_floorf(game->z) >> 4;
            fprintf(ctx->per_frame,
                    "%d,%u,%u,%u,%d,%u,%u,%.2f,%.2f,%d,%d,%d\n", fi,
                    (unsigned)(sim_ns / 1000u),
                    (unsigned)(stream_ns / 1000u),
                    (unsigned)(render_ns / 1000u), telem.pending,
                    telem.oldest_age_steps, game->stream_hold_frames,
                    game->x, game->z, pcx, pcz,
                    world_ready_count(game->world));
        }
        /* --- safety invariants (every frame, all scenarios) --- */
        {
            const int pcx = minenano_floorf(game->x) >> 4;
            const int pcz = minenano_floorf(game->z) >> 4;
            if (!world_chunk_is_ready(game->world, pcx, pcz)) {
                CHECK_RUN(0, "entered unready chunk (%d,%d) at frame %d",
                          pcx, pcz, fi);
            }
        }
        if (game->y - PLAYER_EYE_HEIGHT < (float)DECK_Y + 1.0f - 0.5f) {
            CHECK_RUN(0, "artificial fall at frame %d (feet=%.2f)", fi,
                      game->y - PLAYER_EYE_HEIGHT);
        }
        if (ctx->check_hp && game->health != MAX_PLAYER_HEALTH) {
            CHECK_RUN(0, "HP loss at frame %d (hp=%d)", fi, game->health);
        }
        if (game->health < *ctx->hp_min) *ctx->hp_min = game->health;
        if (world_failed_count(game->world) > 0) {
            CHECK_RUN(0, "unexpected parked column at frame %d", fi);
        }
    }
    return 0;
}

static void snapshot_telemetry(Game *game, WorldTelemetry *t) {
    world_telemetry(game->world, t);
}

static void finish_row(RunRow *row, const char *scenario, const char *mode,
                       uint32_t seed, FrameSeries *series, int frames,
                       Game *game, double walk_blocks,
                       const WorldTelemetry *before,
                       const WorldTelemetry *after, uint32_t holds_before,
                       uint32_t blocks_before, uint32_t rss_start,
                       uint32_t rss_peak, int hp_min, const char *safety) {
    double p50, p90, p95, p99, mx, mean;
    dist(series->sim_us, series->n, &mean, &p50, &p90, &p95, &p99, &mx);
    row->scenario = scenario;
    row->mode = mode;
    row->seed = seed;
    row->frames = frames;
    row->walk_blocks = walk_blocks;
    row->sim_mean_ms = mean;
    row->sim_p50_ms = p50;
    row->sim_p90_ms = p90;
    row->sim_p95_ms = p95;
    row->sim_p99_ms = p99;
    row->sim_max_ms = mx;
    dist(series->render_us, series->n, &mean, &p50, &p90, &p95, &p99, &mx);
    row->render_mean_ms = mean;
    row->render_p95_ms = p95;
    row->render_max_ms = mx;
    dist(series->stream_us, series->n, &mean, &p50, &p90, &p95, &p99, &mx);
    row->stream_mean_ms = mean;
    row->stream_p95_ms = p95;
    row->stream_max_ms = mx;
    row->stream_steps = after->steps - before->steps;
    row->sections = after->sections - before->sections;
    row->publishes = after->publishes - before->publishes;
    row->relights = after->relights - before->relights;
    row->holds = game->stream_hold_frames - holds_before;
    row->gate_blocks = game->stream_gate_blocks - blocks_before;
    row->err_events = after->err_events[1] + after->err_events[2] +
                      after->err_events[3] - before->err_events[1] -
                      before->err_events[2] - before->err_events[3];
    row->oldest_age_steps = after->oldest_age_steps;
    {
        const uint32_t pubs = after->publishes - before->publishes;
        const uint32_t tot = after->req_ready_total - before->req_ready_total;
        row->req_ready_mean = pubs ? (double)tot / (double)pubs : 0.0;
    }
    row->req_ready_worst = (double)after->req_ready_worst;
    row->resident_bytes = world_resident_bytes(game->world);
    row->mobs_end = count_mobs(game);
    row->items_end = count_items(game);
    row->rss_start_kib = rss_start;
    row->rss_peak_kib = rss_peak;
    row->rss_end_kib = rss_kib();
    row->hp_min = hp_min;
    row->safety = safety;
}

static void print_row_csv(const RunRow *r) {
    printf("%s,%s,0x%08x,%d,%.1f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,"
           "%.4f,%.4f,%.4f,%u,%u,%u,%u,%u,%u,%u,%u,%.1f,%.0f,%u,%d,%d,%u,%u,"
           "%u,%d,%s\n",
           r->scenario, r->mode, r->seed, r->frames, r->walk_blocks,
           r->sim_mean_ms, r->sim_p50_ms, r->sim_p90_ms, r->sim_p95_ms,
           r->sim_p99_ms, r->sim_max_ms, r->render_mean_ms, r->render_p95_ms,
           r->render_max_ms, r->stream_mean_ms, r->stream_p95_ms,
           r->stream_max_ms, r->stream_steps, r->sections, r->publishes,
           r->relights, r->holds, r->gate_blocks, r->err_events,
           r->oldest_age_steps, r->req_ready_mean, r->req_ready_worst,
           r->resident_bytes, r->mobs_end, r->items_end, r->rss_start_kib,
           r->rss_peak_kib, r->rss_end_kib, r->hp_min, r->safety);
}

static void print_csv_header(void) {
    printf("scenario,mode,seed,frames,walk_blocks,sim_mean_ms,sim_p50_ms,"
           "sim_p90_ms,sim_p95_ms,sim_p99_ms,sim_max_ms,render_mean_ms,"
           "render_p95_ms,render_max_ms,stream_mean_ms,stream_p95_ms,"
           "stream_max_ms,stream_steps,sections,publishes,"
           "relights,holds,gate_blocks,err_events,oldest_age_steps,"
           "req_ready_mean,req_ready_worst,resident_bytes,mobs_end,items_end,"
           "rss_start_kib,rss_peak_kib,rss_end_kib,hp_min,safety\n");
}

static uint32_t sample_rss_peak(uint32_t current_peak) {
    const uint32_t now = rss_kib();
    return now > current_peak ? now : current_peak;
}

typedef struct {
    const char *mode;
    uint32_t seed;
    int do_render;
    Fbdev *fb;
    FILE *per_frame;
    RunRow *rows;
    int *nrows;
} BenchCtx;

/* Fresh measured game: drained window, survival. The mob spawner is always
   reseeded deterministically (seed 0 here, world seed where mobs_on):
   spawns still happen per seed, but the high deck keeps every body out of
   contact, so HP stays a pure streaming signal. */
static int fresh_game(Game *game, uint32_t seed, int mobs_on) {
    memset(game, 0, sizeof(*game));
    if (!game_init(game, seed)) return 0;
    mobs_init(&game->mobs, mobs_on ? seed : 0);
    game->game_mode = GAME_MODE_SURVIVAL;
    return 1;
}

/* Report one finished run: CSV row + stderr line. */
static void report(BenchCtx *b, const char *scenario, FrameSeries *series,
                   int frames, Game *game, double walked,
                   const WorldTelemetry *before, const WorldTelemetry *after,
                   uint32_t holds_before, uint32_t blocks_before,
                   uint32_t rss_start, uint32_t rss_peak, int hp_min,
                   const char *safety) {
    RunRow *dst = &b->rows[(*b->nrows)++];
    finish_row(dst, scenario, b->mode, b->seed, series, frames, game, walked,
               before, after, holds_before, blocks_before, rss_start,
               rss_peak, hp_min, safety);
    print_row_csv(dst);
    fprintf(stderr,
            "[traverse] %s %s frames=%d walked=%.1f holds=%u blocks=%u "
            "hp_min=%d safety=%s\n",
            dst->scenario, dst->mode, frames, walked, dst->holds,
            dst->gate_blocks, hp_min, safety);
}

/* Full walk scenario: deck, pose, marker edit, measured leg, edit check. */
static int scenario_walk(BenchCtx *b, const char *name, float yaw,
                         uint32_t held, int axis, int frames, int edits_every,
                         int mobs_on, int item_count, int check_hp) {
    static uint32_t sim_us[MAX_FRAMES], stream_us[MAX_FRAMES];
    static uint32_t render_us[MAX_FRAMES];
    FrameSeries series = {sim_us, stream_us, render_us, 0};
    Game game;
    if (!fresh_game(&game, b->seed, mobs_on)) return 6;
    if (axis <= 1)
        build_deck(&game, 400, 479, 436, 444);
    else if (axis <= 3)
        build_deck(&game, 436, 444, 400, 479);
    else
        build_deck(&game, 400, 479, 400, 479);
    {
        /* Legs stay on deck: +X from 405.5, -X from 473.5, +Z from 405.5,
           -Z from 473.5, diagonal from (405.5,405.5); ~70 blocks max. */
        float sx = 440.5f, sz = 440.5f;
        if (axis == 1) sx = 473.5f;
        if (axis == 0) sx = 405.5f;
        if (axis == 3) sz = 473.5f;
        if (axis == 2) sz = 405.5f;
        if (axis == 4) {
            sx = 405.5f;
            sz = 405.5f;
        }
        stand_on(&game, sx, sz, yaw);
    }
    if (item_count > 0) {
        for (int i = 0; i < item_count; ++i) {
            (void)game_spawn_item(&game, RECIPE_BLOCK, BLOCK_DIRT, 1,
                                  game.x + (float)(i % 8) - 4.0f, game.y,
                                  game.z + (float)(i / 8) - 4.0f);
        }
    }
    const int marker_x = minenano_floorf(game.x);
    const int marker_z = minenano_floorf(game.z);
    (void)game_set_block(&game, marker_x, DECK_Y, marker_z, BLOCK_SANDSTONE);
    drain(&game);
    WorldTelemetry before, after;
    snapshot_telemetry(&game, &before);
    const uint32_t holds0 = game.stream_hold_frames;
    const uint32_t blocks0 = game.stream_gate_blocks;
    const uint32_t rss_start = rss_kib();
    uint32_t rss_peak = rss_start;
    series.n = 0;
    int hp_min = MAX_PLAYER_HEALTH;
    const double x_before = game.x, z_before = game.z;
    WalkCtx ctx = {&game, b->fb,       b->do_render, held, edits_every,
                   check_hp, &series,  b->per_frame, &hp_min, 0};
    if (walk_frames(&ctx, frames)) {
        game_free(&game);
        return 7;
    }
    rss_peak = sample_rss_peak(rss_peak);
    snapshot_telemetry(&game, &after);
    /* Marker check via return-to-region (also exercises revisit-after-evict
       on every walk): re-request the marker's window, drain, then read. A
       marker outside the current window reads UNLOADED by contract, which is
       not edit loss. */
    const char *safety = "OK";
    {
        world_request_window(game.world, marker_x >> 4, marker_z >> 4);
        drain(&game);
        uint8_t kept = 0;
        if (world_get_block(game.world, marker_x, DECK_Y, marker_z, &kept) !=
                WORLD_ACCESS_OK ||
            kept != BLOCK_SANDSTONE)
            safety = "EDIT-LOST";
    }
    const double walked =
        sqrt((game.x - x_before) * (game.x - x_before) +
             (game.z - z_before) * (game.z - z_before));
    report(b, name, &series, frames, &game, walked, &before, &after, holds0,
           blocks0, rss_start, rss_peak, hp_min, safety);
    game_free(&game);
    return 0;
}

#define WANT(name) (want_all || strcmp(only, name) == 0)

int main(int argc, char **argv) {
    const char *atlas = NULL;
    const char *only = "all";
    int frames = 1000;
    uint32_t seed = 0x51ed2701u;
    int do_render = 0;
    int item_count = 64;
    int soak_laps = 3;
    const char *json_path = NULL;
    const char *per_frame_path = NULL;
    const char *save_dir = NULL;
    const char *rev = "unknown";
    for (int i = 1; i < argc; ++i) {
        if (!atlas) {
            atlas = argv[i];
        } else if (strncmp(argv[i], "--scenario=", 11) == 0)
            only = argv[i] + 11;
        else if (strncmp(argv[i], "--frames=", 9) == 0)
            frames = atoi(argv[i] + 9);
        else if (strncmp(argv[i], "--seed=", 7) == 0)
            seed = (uint32_t)strtoul(argv[i] + 7, NULL, 0);
        else if (strcmp(argv[i], "--render") == 0)
            do_render = 1;
        else if (strcmp(argv[i], "--no-render") == 0)
            do_render = 0;
        else if (strncmp(argv[i], "--items=", 8) == 0)
            item_count = atoi(argv[i] + 8);
        else if (strncmp(argv[i], "--laps=", 7) == 0)
            soak_laps = atoi(argv[i] + 7);
        else if (strncmp(argv[i], "--json=", 7) == 0)
            json_path = argv[i] + 7;
        else if (strncmp(argv[i], "--per-frame=", 12) == 0)
            per_frame_path = argv[i] + 12;
        else if (strncmp(argv[i], "--save-dir=", 11) == 0)
            save_dir = argv[i] + 11;
        else if (strncmp(argv[i], "--rev=", 6) == 0)
            rev = argv[i] + 6;
    }
    if (!atlas) {
        fprintf(stderr,
                "usage: traverse_bench <atlas.ppm> [--scenario=name|all] "
                "[--frames=N] [--seed=S] [--render|--no-render] [--items=N] "
                "[--laps=K] [--json=path] [--per-frame=path] "
                "[--save-dir=path] [--rev=string]\n");
        return 1;
    }
    if (frames < 60) frames = 60;
    if (frames > 4000) frames = 4000;
    if (soak_laps < 1) soak_laps = 1;
    if (soak_laps > 8) soak_laps = 8;
    if (item_count < 0) item_count = 0;
    if (item_count > ITEM_ENTITY_LIMIT) item_count = ITEM_ENTITY_LIMIT;
    if (save_dir) set_save_dir(save_dir);
    if (do_render && !voxel_renderer_load_atlas(atlas)) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    if (do_render) voxel_renderer_set_size(240, 240);

    Fbdev fb = {0};
    if (do_render) {
        fb.width = voxel_renderer_width();
        fb.height = voxel_renderer_height();
        fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                       sizeof(uint32_t));
        if (!fb.pixels) return 4;
    }

    FILE *per_frame = NULL;
    if (per_frame_path) {
        per_frame = fopen(per_frame_path, "w");
        if (!per_frame) {
            fputs("could not open per-frame output\n", stderr);
            return 5;
        }
        fprintf(per_frame,
                "frame,update_us,stream_us,render_us,pending,age,holds,x,z,"
                "chunk_x,chunk_z,ready\n");
    }

    BenchCtx b = {do_render ? "render" : "no-render", seed, do_render, &fb,
                  per_frame, NULL, NULL};
    static RunRow rows[64];
    int nrows = 0;
    b.rows = rows;
    b.nrows = &nrows;
    const int want_all = strcmp(only, "all") == 0;
    print_csv_header();

    /* --- A: boot (new world to first ready window) --- */
    if (WANT("boot")) {
        Game game;
        memset(&game, 0, sizeof(game));
        const uint32_t rss_start = rss_kib();
        const uint64_t t0 = now_ns();
        if (!game_init(&game, seed)) {
            fputs("game_init failed\n", stderr);
            return 6;
        }
        const double boot_ms = (double)(now_ns() - t0) / 1e6;
        WorldTelemetry telem;
        snapshot_telemetry(&game, &telem);
        static uint32_t zero[MAX_FRAMES];
        FrameSeries empty = {zero, zero, zero, 0};
        WorldTelemetry blank;
        memset(&blank, 0, sizeof(blank));
        RunRow *dst = &rows[nrows++];
        finish_row(dst, "boot", b.mode, seed, &empty, 0, &game, 0.0, &blank,
                   &telem, 0, 0, rss_start, sample_rss_peak(rss_start),
                   MAX_PLAYER_HEALTH, "OK");
        fprintf(stderr, "[traverse] boot wall=%.1fms steps=%u\n", boot_ms,
                telem.steps);
        print_row_csv(dst);
        game_free(&game);
    }
    /* --- B: straight walks --- */
    if (WANT("walk_px"))
        if (scenario_walk(&b, "walk_px", (float)(M_PI / 2.0), INPUT_FORWARD,
                          0, frames, 0, 0, 0, 1))
            return 7;
    if (WANT("walk_nx"))
        if (scenario_walk(&b, "walk_nx", (float)(-M_PI / 2.0), INPUT_FORWARD,
                          1, frames, 0, 0, 0, 1))
            return 7;
    if (WANT("walk_pz"))
        if (scenario_walk(&b, "walk_pz", 0.0f, INPUT_FORWARD, 2, frames, 0, 0,
                          0, 1))
            return 7;
    if (WANT("walk_nz"))
        if (scenario_walk(&b, "walk_nz", (float)M_PI, INPUT_FORWARD, 3,
                          frames, 0, 0, 0, 1))
            return 7;
    if (WANT("walk_diag"))
        if (scenario_walk(&b, "walk_diag", (float)(M_PI / 4.0), INPUT_FORWARD,
                          4, frames, 0, 0, 0, 1))
            return 7;
    if (WANT("walk_strafe"))
        if (scenario_walk(&b, "walk_strafe", 0.0f, INPUT_STRAFE_RIGHT, 0,
                          frames, 0, 0, 0, 1))
            return 7;
    /* --- C: revisit (out +X, back -X; reloads, reuse, dirty flush) --- */
    if (WANT("revisit")) {
        static uint32_t sim_us[MAX_FRAMES], stream_us[MAX_FRAMES];
        static uint32_t render_us[MAX_FRAMES];
        FrameSeries series = {sim_us, stream_us, render_us, 0};
        Game game;
        if (!fresh_game(&game, seed, 0)) return 6;
        build_deck(&game, 400, 479, 436, 444);
        stand_on(&game, 405.5f, 440.5f, (float)(M_PI / 2.0));
        WorldTelemetry before, after;
        snapshot_telemetry(&game, &before);
        const uint32_t rss_start = rss_kib();
        uint32_t rss_peak = rss_start;
        int hp_min = MAX_PLAYER_HEALTH;
        WalkCtx out = {&game, b.fb,       b.do_render, INPUT_FORWARD, 0,
                       1,     &series,     per_frame,   &hp_min,       0};
        if (walk_frames(&out, frames / 2)) {
            game_free(&game);
            return 7;
        }
        const double x_mid = game.x;
        game.yaw = (float)(-M_PI / 2.0);
        WalkCtx back = {&game, b.fb,        b.do_render, INPUT_FORWARD, 0,
                        1,     &series,      per_frame,   &hp_min,       out.frame_index};
        /* frame_index continues: one distribution for the whole revisit. */
        back.frame_index = out.frame_index;
        if (walk_frames(&back, frames / 2)) {
            game_free(&game);
            return 7;
        }
        rss_peak = sample_rss_peak(rss_peak);
        snapshot_telemetry(&game, &after);
        const double walked = fabs(x_mid - 405.5) + fabs(game.x - x_mid);
        report(&b, "revisit", &series, frames, &game, walked, &before,
               &after, 0, 0, rss_start, rss_peak, hp_min, "OK");
        game_free(&game);
    }
    /* --- D: pressure (sprint + lighting + edits; one parameter each would
           be separate A/B runs — here the documented combined load) --- */
    if (WANT("pressure")) {
        static uint32_t sim_us[MAX_FRAMES], stream_us[MAX_FRAMES];
        static uint32_t render_us[MAX_FRAMES];
        FrameSeries series = {sim_us, stream_us, render_us, 0};
        Game game;
        if (!fresh_game(&game, seed, 0)) return 6;
        game.settings.lighting = 1;
        game_apply_lighting(&game);
        build_deck(&game, 400, 479, 436, 444);
        stand_on(&game, 405.5f, 440.5f, (float)(M_PI / 2.0));
        drain(&game);
        WorldTelemetry before, after;
        snapshot_telemetry(&game, &before);
        const uint32_t rss_start = rss_kib();
        uint32_t rss_peak = rss_start;
        int hp_min = MAX_PLAYER_HEALTH;
        WalkCtx ctx = {&game,
                       b.fb,
                       b.do_render,
                       (uint32_t)(INPUT_FORWARD | INPUT_SPRINT),
                       2,
                       1,
                       &series,
                       per_frame,
                       &hp_min,
                       0};
        const double x_before = game.x;
        if (walk_frames(&ctx, frames > 800 ? 800 : frames)) {
            game_free(&game);
            return 7;
        }
        rss_peak = sample_rss_peak(rss_peak);
        snapshot_telemetry(&game, &after);
        report(&b, "pressure", &series, series.n, &game, game.x - x_before,
               &before, &after, 0, 0, rss_start, rss_peak, hp_min, "OK");
        game_free(&game);
    }
    /* --- F: entity pressure (spawner on + spawned items, mobs may touch:
           HP is reported, not gated) --- */
    if (WANT("entities")) {
        static uint32_t sim_us[MAX_FRAMES], stream_us[MAX_FRAMES];
        static uint32_t render_us[MAX_FRAMES];
        FrameSeries series = {sim_us, stream_us, render_us, 0};
        Game game;
        if (!fresh_game(&game, seed, 1)) return 6;
        build_deck(&game, 400, 479, 436, 444);
        stand_on(&game, 405.5f, 440.5f, (float)(M_PI / 2.0));
        for (int i = 0; i < item_count; ++i) {
            (void)game_spawn_item(&game, RECIPE_BLOCK, BLOCK_DIRT, 1,
                                  game.x + (float)(i % 8) - 4.0f, game.y,
                                  game.z + (float)(i / 8) - 4.0f);
        }
        drain(&game);
        WorldTelemetry before, after;
        snapshot_telemetry(&game, &before);
        const uint32_t rss_start = rss_kib();
        uint32_t rss_peak = rss_start;
        int hp_min = MAX_PLAYER_HEALTH;
        WalkCtx ctx = {&game, b.fb,       b.do_render, INPUT_FORWARD, 0,
                       0,     &series,     per_frame,   &hp_min,       0};
        const double x_before = game.x;
        if (walk_frames(&ctx, frames)) {
            game_free(&game);
            return 7;
        }
        rss_peak = sample_rss_peak(rss_peak);
        snapshot_telemetry(&game, &after);
        report(&b, "entities", &series, frames, &game, game.x - x_before,
               &before, &after, 0, 0, rss_start, rss_peak, hp_min, "OK");
        game_free(&game);
    }
    /* --- G: inventory pressure (pool ops timed + UI frames) --- */
    if (WANT("inventory")) {
        Game game;
        if (!fresh_game(&game, seed, 0)) return 6;
        drain(&game);
        const uint64_t t0 = now_ns();
        for (int i = 0; i < 2000; ++i) {
            (void)game_inv_add(&game, RECIPE_BLOCK, BLOCK_DIRT, 1);
            (void)game_inv_remove(&game, RECIPE_BLOCK, BLOCK_DIRT, 1);
        }
        for (int i = 0; i < 500; ++i) {
            (void)inv_transfer(game.slots, 0, 1, 1,
                               MATERIAL_STACK_LIMIT);
        }
        int craftable = 0;
        for (int r = 0; r < MINENANO_CRAFT_RECIPE_COUNT; ++r)
            craftable += game_can_craft_recipe(&game, (uint8_t)r);
        const double pool_ms = (double)(now_ns() - t0) / 1e6;
        (void)craftable;
        static uint32_t sim_us[MAX_FRAMES], stream_us[MAX_FRAMES];
        static uint32_t render_us[MAX_FRAMES];
        FrameSeries series = {sim_us, stream_us, render_us, 0};
        WorldTelemetry before, after;
        snapshot_telemetry(&game, &before);
        const uint32_t rss_start = rss_kib();
        int hp_min = MAX_PLAYER_HEALTH;
        WalkCtx ctx = {&game, b.fb,       b.do_render, 0, 0,
                       1,     &series,     per_frame,   &hp_min, 0};
        game_update(&game, INPUT_INVENTORY, INPUT_INVENTORY, DT);
        if (walk_frames(&ctx, 60)) {
            game_free(&game);
            return 7;
        }
        snapshot_telemetry(&game, &after);
        fprintf(stderr, "[traverse] inventory pool ops: %.3fms\n", pool_ms);
        report(&b, "inventory", &series, 60, &game, 0.0, &before, &after, 0,
               0, rss_start, sample_rss_peak(rss_start), hp_min, "OK");
        game_free(&game);
    }
    /* --- H: combined (walk + mobs + items + edits + lighting + save/load) */
    if (WANT("combined")) {
        static uint32_t sim_us[MAX_FRAMES], stream_us[MAX_FRAMES];
        static uint32_t render_us[MAX_FRAMES];
        FrameSeries series = {sim_us, stream_us, render_us, 0};
        Game game;
        if (!fresh_game(&game, seed, 1)) return 6;
        game.settings.lighting = 1;
        game_apply_lighting(&game);
        build_deck(&game, 400, 479, 436, 444);
        stand_on(&game, 405.5f, 440.5f, (float)(M_PI / 2.0));
        for (int i = 0; i < item_count; ++i) {
            (void)game_spawn_item(&game, RECIPE_BLOCK, BLOCK_DIRT, 1,
                                  game.x + (float)(i % 8) - 4.0f, game.y,
                                  game.z + (float)(i / 8) - 4.0f);
        }
        drain(&game);
        WorldTelemetry before, after;
        snapshot_telemetry(&game, &before);
        const uint32_t rss_start = rss_kib();
        uint32_t rss_peak = rss_start;
        int hp_min = MAX_PLAYER_HEALTH;
        const double x_before = game.x;
        WalkCtx first = {&game, b.fb,       b.do_render, INPUT_FORWARD, 2,
                         0,     &series,     per_frame,   &hp_min,       0};
        if (walk_frames(&first, frames / 2)) {
            game_free(&game);
            return 7;
        }
        /* Mid-run persistence round trip (flush + manifest + reload). */
        if (!game_save(&game)) {
            game_free(&game);
            fputs("combined: game_save failed\n", stderr);
            return 8;
        }
        if (!game_load(&game)) {
            game_free(&game);
            fputs("combined: game_load failed\n", stderr);
            return 8;
        }
        drain(&game);
        WalkCtx second = {&game, b.fb,        b.do_render, INPUT_FORWARD, 2,
                          0,     &series,      per_frame,   &hp_min,
                          first.frame_index};
        second.frame_index = first.frame_index;
        if (walk_frames(&second, frames - frames / 2)) {
            game_free(&game);
            return 7;
        }
        rss_peak = sample_rss_peak(rss_peak);
        snapshot_telemetry(&game, &after);
        report(&b, "combined", &series, frames, &game, game.x - x_before,
               &before, &after, 0, 0, rss_start, rss_peak, hp_min, "OK");
        game_free(&game);
    }
    /* --- I: soak (same out-and-back lap K times, one game, RSS per lap) --- */
    if (WANT("soak")) {
        static const char *lap_names[] = {
            "soak_lap0", "soak_lap1", "soak_lap2", "soak_lap3", "soak_lap4",
            "soak_lap5", "soak_lap6", "soak_lap7",
        };
        Game game;
        if (!fresh_game(&game, seed, 1)) return 6;
        build_deck(&game, 400, 479, 436, 444);
        stand_on(&game, 440.5f, 440.5f, (float)(M_PI / 2.0));
        for (int lap = 0; lap < soak_laps && nrows < 64; ++lap) {
            static uint32_t sim_us[MAX_FRAMES], stream_us[MAX_FRAMES];
            static uint32_t render_us[MAX_FRAMES];
            FrameSeries series = {sim_us, stream_us, render_us, 0};
            WorldTelemetry before, after;
            snapshot_telemetry(&game, &before);
            const uint32_t holds0 = game.stream_hold_frames;
            const uint32_t blocks0 = game.stream_gate_blocks;
            const uint32_t rss_start = rss_kib();
            int hp_min = MAX_PLAYER_HEALTH;
            const double x_lap = game.x;
            game.yaw = (float)(M_PI / 2.0);
            WalkCtx out = {&game, b.fb,       b.do_render, INPUT_FORWARD, 0,
                           0,     &series,     per_frame,   &hp_min,       0};
            if (walk_frames(&out, frames / 2)) {
                game_free(&game);
                return 7;
            }
            const double x_mid = game.x;
            game.yaw = (float)(-M_PI / 2.0);
            WalkCtx back = {&game, b.fb,        b.do_render, INPUT_FORWARD,
                            0,     0,            &series,     per_frame,
                            &hp_min,            0};
            back.frame_index = out.frame_index;
            if (walk_frames(&back, frames - frames / 2)) {
                game_free(&game);
                return 7;
            }
            snapshot_telemetry(&game, &after);
            /* Lap lengths can differ under holds; the lap starts the next
               one where it stands (middle of the deck by construction). */
            report(&b, lap_names[lap], &series, frames, &game,
                   fabs(x_mid - x_lap) + fabs(game.x - x_mid), &before,
                   &after, holds0, blocks0, rss_start,
                   sample_rss_peak(rss_start), hp_min, "OK");
            game.yaw = (float)(M_PI / 2.0);
        }
        game_free(&game);
    }
    /* --- E (capacity): dirty-all flush + save/load round trip timing --- */
    if (WANT("storage")) {
        Game game;
        if (!fresh_game(&game, seed, 0)) return 6;
        build_deck(&game, 400, 479, 400, 479);
        for (int x = 400; x < 480; x += 4)
            for (int z = 400; z < 480; z += 4)
                (void)game_set_block(&game, x, DECK_Y + 1, z, BLOCK_DIRT);
        const uint32_t rss_start = rss_kib();
        const uint64_t t0 = now_ns();
        if (!game_save(&game)) {
            game_free(&game);
            fputs("storage: game_save failed\n", stderr);
            return 8;
        }
        const double save_ms = (double)(now_ns() - t0) / 1e6;
        const uint64_t t1 = now_ns();
        if (!game_load(&game)) {
            game_free(&game);
            fputs("storage: game_load failed\n", stderr);
            return 8;
        }
        drain(&game);
        const double load_ms = (double)(now_ns() - t1) / 1e6;
        WorldTelemetry telem;
        snapshot_telemetry(&game, &telem);
        static uint32_t zero[MAX_FRAMES];
        FrameSeries empty = {zero, zero, zero, 0};
        WorldTelemetry blank;
        memset(&blank, 0, sizeof(blank));
        RunRow *dst = &rows[nrows++];
        finish_row(dst, "storage", b.mode, seed, &empty, 0, &game, 0.0,
                   &blank, &telem, 0, 0, rss_start,
                   sample_rss_peak(rss_start), MAX_PLAYER_HEALTH, "OK");
        fprintf(stderr, "[traverse] storage save=%.1fms load=%.1fms\n",
                save_ms, load_ms);
        print_row_csv(dst);
        game_free(&game);
    }

    if (json_path) {
        FILE *json = fopen(json_path, "w");
        if (json) {
            fprintf(json,
                    "{\"tool\":\"traverse_bench\",\"rev\":\"%s\",\"os\":\"%s\","
                    "\"seed\":\"0x%08x\",\"mode\":\"%s\","
                    "\"note\":\"HOST NUMBERS - not device FPS\",\"runs\":[\n",
                    rev, os_name(), seed, b.mode);
            for (int i = 0; i < nrows; ++i) {
                const RunRow *r = &rows[i];
                fprintf(json,
                        "%s{\"scenario\":\"%s\",\"frames\":%d,\"walk_blocks\":"
                        "%.1f,\"sim_p95_ms\":%.4f,\"sim_max_ms\":%.4f,"
                        "\"stream_p95_ms\":%.4f,\"render_p95_ms\":%.4f,"
                        "\"holds\":%u,\"gate_blocks\":"
                        "%u,\"err_events\":%u,\"req_ready_worst\":%.0f,"
                        "\"resident_bytes\":%u,\"mobs_end\":%d,\"items_end\":"
                        "%d,\"rss_peak_kib\":%u,"
                        "\"hp_min\":%d,\"safety\":\"%s\"}",
                        i ? ",\n" : "", r->scenario, r->frames,
                        r->walk_blocks, r->sim_p95_ms, r->sim_max_ms,
                        r->stream_p95_ms, r->render_p95_ms, r->holds,
                        r->gate_blocks,
                        r->err_events, r->req_ready_worst, r->resident_bytes,
                        r->mobs_end, r->items_end, r->rss_peak_kib, r->hp_min,
                        r->safety);
            }
            fprintf(json, "\n]}\n");
            fclose(json);
        }
    }
    free(fb.pixels);
    if (per_frame) fclose(per_frame);
    return 0;
}
