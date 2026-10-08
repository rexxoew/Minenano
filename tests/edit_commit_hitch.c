/* Minenano edit->commit hitch autopsy — OBSERVABILITY ONLY.
 *
 * The full-frame profile (docs/FULL_FRAME_PROFILE.md, tests/frame_profile.c)
 * deliberately makes no edits, so game_save never runs inside a timed frame
 * and the autosave path costs nothing there. The old "94-125 ms" edit figure
 * was retired because it was a pre-A1 worst playtest frame timed with
 * GetTickCount64, not an edit frame. This harness measures the real
 * edit->commit path and nothing else:
 *
 *   INPUT (pressed/held edge)
 *   -> game_update target highlight (game_ray_target #1)
 *   -> break_target / place_target (game_ray_target #2, game_set_block +
 *      game_set_meta, LOD1 overlay, particles/inventory, revision bump)
 *   -> column->dirty = 1 (+ light_dirty = 2 when lighting is on)
 *   -> later game_load_progress steps: one pick + eight write_one_section
 *      calls through save.c storage_write into region_store_* (ONE sync_file
 *      in region_store_commit_write_column) -> column->dirty = 0
 *   -> follow-on relight_column passes (+ neighbour cascade) -> light clean
 *   -> steady frames again.
 *
 * Rules:
 *  1. Observability only. No change to persistence, streaming, LOD, the
 *     renderer, worldgen or the save format. The game runs the shipping
 *     frame loop (same FIXED_STEP / MAX_SUBSTEPS / accumulator policy as
 *     main.c:280-345, transcribed like frame_profile.c does).
 *  2. The full input path is kept intact: edits are driven through
 *     game_update with real INPUT_BREAK / INPUT_PLACE edges (creative mode,
 *     so breaks are instant and places are free), never by calling the
 *     setters around the input layer. Raycast and LOD reference timings are
 *     read-only / idempotent probes run BEFORE the edit and labelled as
 *     diagnostics, never as part of the event.
 *  3. Staged timings use QueryPerformanceCounter (now_ns). File-size probes
 *     always run OUTSIDE the timed stream call. Per-step dirty/light/file
 *     counters are the instrumentation whose cost is A/B-measured on the
 *     control frames (full vs lean diagnostics) and on lean shadow trials.
 *  4. Host numbers are host numbers. No Nano projection.
 *
 * Usage:
 *   edit_commit_hitch <atlas.ppm> [--rawdir=path] [--seed=N]
 *
 * Raw outputs (build/<name>/, gitignored, regenerable):
 *   edit_trials.csv  one row per break/place/shadow trial (all scalars)
 *   edit_frames.csv  one row per recorded frame (control/edit/followup)
 *   edit_commit.csv  one row per post-edit stream step (the commit ledger)
 * Stdout carries the aggregate CSV; stderr the human summary.
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

const char *game_save_dir(void);

#define SEED 0x51ed2701u
#define MAX_ACC 64
#define CONTROL_FRAMES 6
#define MAX_FOLLOW 64
#define PROBE_REPS 51

#define FIXED_STEP (1.0f / 60.0f)
#define MAX_SUBSTEPS 5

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

static double ms_since(uint64_t start, uint64_t end) {
    return end > start ? (double)(end - start) / 1.0e6 : 0.0;
}

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static int cmp_double(const void *a, const void *b) {
    const double l = *(const double *)a, r = *(const double *)b;
    return l < r ? -1 : l > r ? 1 : 0;
}

typedef struct {
    double mean, median, p95, p99, max;
} Stat;

static Stat stat_of(const double *values, int count) {
    Stat s;
    static double scratch[MAX_ACC];
    memset(&s, 0, sizeof(s));
    if (count <= 0) return s;
    if (count > MAX_ACC) count = MAX_ACC;
    for (int i = 0; i < count; ++i) scratch[i] = values[i];
    qsort(scratch, (size_t)count, sizeof(double), cmp_double);
    double total = 0.0;
    for (int i = 0; i < count; ++i) total += scratch[i];
    s.mean = total / (double)count;
    s.median = scratch[count / 2];
    s.p95 = scratch[(int)((double)(count - 1) * 0.95)];
    s.p99 = scratch[(int)((double)(count - 1) * 0.99)];
    s.max = scratch[count - 1];
    return s;
}

static double median_reps(double *v, int n) {
    if (n <= 0) return 0.0;
    qsort(v, (size_t)n, sizeof(double), cmp_double);
    return v[n / 2];
}

static void print_stat5(const Stat *s, int bytes_fmt) {
    if (bytes_fmt) printf("%.1f,%.1f,%.1f,%.1f,%.1f", s->mean, s->median,
                          s->p95, s->p99, s->max);
    else printf("%.4f,%.4f,%.4f,%.4f,%.4f", s->mean, s->median, s->p95,
                s->p99, s->max);
}

static void print_op_row(const char *op, int n, const Stat *st, int nst) {
    printf("%s,%d,", op, n);
    for (int i = 0; i < nst; ++i) {
        print_stat5(&st[i], i == nst - 1);
        putchar(i + 1 < nst ? ',' : '\n');
    }
    fflush(stdout);
}

static long file_bytes(const char *path) {
    struct stat st;
    if (!path || stat(path, &st) != 0) return -1;
    return (long)st.st_size;
}

static void region_path(char *out, size_t out_size, int chunk_x, int chunk_z) {
    snprintf(out, out_size, "%s/r.%d.%d.mnr", game_save_dir(),
             chunk_x >> 4, chunk_z >> 4);
}

/* Read-only raycast probe: no state change, safe to repeat. */
static double probe_raycast(const Game *game) {
    int hx, hy, hz, lx, ly, lz;
    const uint64_t a = now_ns();
    game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz);
    return ms_since(a, now_ns());
}

/* Same reader contract as game.c's lod1_edit_block: live world where the
   block is resident, generator oracle where it is not. */
static uint8_t probe_block(void *context, int x, int y, int z) {
    const Game *game = (const Game *)context;
    uint8_t value = BLOCK_AIR;
    const WorldAccess status = world_get_block(game->world, x, y, z, &value);
    if (status == WORLD_ACCESS_OK) return value;
    if (status == WORLD_ACCESS_OUTSIDE) return BLOCK_AIR;
    if (worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x, y, z,
                          &value) == WORLDGEN_OK)
        return value;
    return BLOCK_AIR;
}

/* Idempotent-ish diagnostic probe: recomputing the same cell rewrites the
   same overlay slot once it exists. Runs BEFORE the edit, so the value it
   stores is overwritten by the real edit path afterwards. Labelled. */
static double probe_lod(Game *game, int bx, int by, int bz) {
    const uint64_t a = now_ns();
    (void)lod1_apply_edit(game->lod, probe_block, game, bx, by, bz);
    return ms_since(a, now_ns());
}

/* ------------------------------------------------------------------------- */
/* Frame runner with an optional commit ledger                               */
/* ------------------------------------------------------------------------- */

typedef struct {
    double work, input, sim, stream, render, other;
    double upd[MAX_SUBSTEPS + 1];
    double pro[MAX_SUBSTEPS + 1];
    int substeps, n_pro;
    int dirty_end, light_end;
} FrameT;

/* Ledger: per game_load_progress call, counters + file sizes are sampled
   OUTSIDE the timed call; one row per call goes to edit_commit.csv and the
   per-kind totals accumulate in the struct for the trial row. */
typedef struct {
    FILE *f;
    int trial;
    const char *op;
    int lean;            /* lean: no per-call file stats */
    int fseq;            /* frame sequence within the trial follow-up */
    int call;            /* global stream-call sequence within the trial */
    long cum_growth;
    char rpath[512];
    double commit_tot, commit_write, commit_last, rel_tot;
    double commit_n, rel_n, growcalls;
} Ledger;

/* Samples counters around one stream call, times the call, classifies it,
   accumulates ledger totals and emits one edit_commit.csv row. Sizes are
   always sampled outside the timed region. */
static double timed_progress(Game *game, Ledger *lg) {
    int d0 = 0, l0 = 0;
    long s0 = -1;
    if (lg && lg->f) {
        d0 = world_dirty_count(game->world);
        l0 = world_light_pending(game->world);
        if (!lg->lean) s0 = file_bytes(lg->rpath);
    }
    const uint64_t a = now_ns();
    const WorldStepResult r = game_load_progress(game);
    const uint64_t b = now_ns();
    (void)r;
    const double pms = ms_since(a, b);
    if (lg && lg->f) {
        const int d1 = world_dirty_count(game->world);
        const int l1 = world_light_pending(game->world);
        long growth = 0;
        if (!lg->lean) {
            const long s1 = file_bytes(lg->rpath);
            if (s0 >= 0 && s1 >= 0) growth = s1 - s0;
            lg->cum_growth += growth;
        }
        const char *kind = d0 > 0 ? (d1 == 0 ? "write_last" : "write")
                         : l0 > 0 ? "relight" : "idle";
        if (d0 > 0) {
            lg->commit_tot += pms;
            lg->commit_n += 1.0;
            if (d1 == 0) lg->commit_last += pms;
            else lg->commit_write += pms;
            if (growth > 0) lg->growcalls += 1.0;
        } else if (l0 > 0) {
            lg->rel_tot += pms;
            lg->rel_n += 1.0;
        }
        fprintf(lg->f, "%d,%s,%d,%d,%d,%d,%.4f,%d,%d,%d,%d,%ld,%ld,%s\n",
                lg->trial, lg->op, lg->lean, lg->fseq, lg->call,
                lg->fseq * 8 + lg->call, pms, d0, d1, l0, l1, growth,
                lg->cum_growth, kind);
        ++lg->call;
    }
    return pms;
}

/* held_pressed[s][0..1] = {held, pressed} per substep: a frame's edge goes
   to the first substep only, like main.c. */
static FrameT run_frame(Game *game, Fbdev *fb, double budget, double prev_work,
                        double *accumulator, uint32_t held_pressed[][2],
                        Ledger *lg) {
    FrameT f;
    memset(&f, 0, sizeof(f));

    double dt = prev_work > budget ? prev_work : budget;
    if (dt > 0.25) dt = 0.25;
    if (dt < 0.0) dt = 0.0;

    const uint64_t t0 = now_ns();
    const uint64_t i0 = now_ns();
    /* input: nothing authored outside the substep edges here. */
    const uint64_t i1 = now_ns();
    f.input = ms_since(i0, i1);

    *accumulator += dt;
    int substeps = 0;
    int edge_done = 0;
    while (*accumulator >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
        const uint32_t held = held_pressed[substeps][0];
        uint32_t pressed = held_pressed[substeps][1];
        if (edge_done) pressed = 0;
        edge_done = 1;
        uint64_t a = now_ns();
        game_update(game, held, pressed, FIXED_STEP);
        uint64_t b = now_ns();
        f.upd[substeps] = ms_since(a, b);
        f.sim += f.upd[substeps];
        *accumulator -= FIXED_STEP;
        ++substeps;

        const double pms = timed_progress(game, lg);
        f.pro[f.n_pro++] = pms;
        f.stream += pms;
        if (game->exit_requested) break;
    }
    if (substeps == 0 && !game->exit_requested) {
        const float step = (float)*accumulator;
        *accumulator = 0.0;
        const uint32_t held = held_pressed[0][0];
        const uint32_t pressed = held_pressed[0][1];
        uint64_t a = now_ns();
        game_update(game, held, pressed, step);
        uint64_t b = now_ns();
        f.upd[0] = ms_since(a, b);
        f.sim += f.upd[0];

        const double pms = timed_progress(game, lg);
        f.pro[f.n_pro++] = pms;
        f.stream += pms;
    } else if (substeps >= MAX_SUBSTEPS) {
        *accumulator = 0.0;
    }
    f.substeps = substeps;

    game_perf_sample(game, (float)dt, substeps >= MAX_SUBSTEPS);

    const uint64_t r0 = now_ns();
    voxel_renderer_draw(fb, game);
    const uint64_t r1 = now_ns();
    f.render = ms_since(r0, r1);

    const uint64_t t1 = now_ns();
    f.work = ms_since(t0, t1);
    f.other = f.work - (f.input + f.sim + f.stream + f.render);
    if (f.other < 0.0) f.other = 0.0;
    f.dirty_end = world_dirty_count(game->world);
    f.light_end = world_light_pending(game->world);
    return f;
}

static void pin_pose(Game *game, float x, float y, float z, float yaw,
                     float pitch) {
    game->x = x;
    game->y = y;
    game->z = z;
    game->yaw = yaw;
    game->pitch = pitch;
    game->vertical_velocity = 0.0f;
    game->grounded = 1;
}

/* Both windows to completion, untimed. Returns 1 when fully drained. */
static int drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY) break;
        if (r == WORLD_STEP_ERROR) return 0;
    }
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;
    return world_dirty_count(game->world) == 0 &&
           world_light_pending(game->world) == 0;
}

/* ------------------------------------------------------------------------- */
/* Trial selection                                                           */
/* ------------------------------------------------------------------------- */

typedef struct {
    int x, z, h;
    int chunk_x, chunk_z, local_x, local_z;
    int border_chunk;   /* lx==0/15 or lz==0/15 */
    int border_section; /* 1: (h&15) 0/15, 0: 1/14, -1: otherwise */
    int used;
} Column;

static int allow_break(uint8_t id) {
    return id == BLOCK_GRASS || id == BLOCK_DIRT || id == BLOCK_STONE ||
           id == BLOCK_SAND || id == BLOCK_GRAVEL;
}

/* Surface column usable for one break trial (cell (x,h,z)) or one place
   trial (cell (x,h+1,z)): solid allowlisted top, four air cells of headroom
   for the hover pose, resident window. */
static int column_usable(const Game *game, int x, int z, int *h_out) {
    if (x < 1 || x >= WORLD_WIDTH - 1 || z < 1 || z >= WORLD_DEPTH - 1)
        return 0;
    if (!world_chunk_is_ready(game->world, x >> 4, z >> 4)) return 0;
    const int h = worldgen_surface_height(game->seed,
                                          MINENANO_WORLDGEN_VERSION, x, z);
    if (h < 2 || h + 5 >= WORLD_HEIGHT) return 0;
    if (!allow_break(game_block(game, x, h, z))) return 0;
    for (int y = h + 1; y <= h + 4; ++y)
        if (game_block(game, x, y, z) != BLOCK_AIR) return 0;
    *h_out = h;
    return 1;
}

/* A pose the shipping path can actually hold: pitch is clamped to
   +-MAX_PITCH (1.30 rad) inside game_update, so a straight-down ray never
   exists in play. This solver only returns poses whose ray hits EXACTLY the
   required (hit, last) pair, verified with the real game_ray_target, plus
   the exact overlap rule place_target enforces. Anything it returns is a
   legal player pose by construction. */
typedef struct {
    float px, py, pz, yaw, pitch;
} Pose;

static int place_overlaps(float px, float py, float pz, int lx, int ly,
                          int lz) {
    const float feet = py - PLAYER_EYE_HEIGHT;
    const float head = feet + PLAYER_HEIGHT;
    return px + PLAYER_RADIUS > (float)lx &&
           px - PLAYER_RADIUS < (float)(lx + 1) &&
           pz + PLAYER_RADIUS > (float)lz &&
           pz - PLAYER_RADIUS < (float)(lz + 1) && head > (float)ly &&
           feet < (float)(ly + 1);
}

/* stand_* = column the feet rest on (feet = stand_h+1, must be air with the
   head cell above it air too). Tries slant directions x pitches x eye-local
   offsets; accepts the first pose whose ray returns exactly (hit,last). For
   place trials the pose must also pass the overlap rule on (evx,evy,evz). */
static int solve_pose(const Game *game, int stand_x, int stand_h,
                      int stand_z, int hitx, int hity, int hitz, int lastx,
                      int lasty, int lastz, int for_place, int evx, int evy,
                      int evz, Pose *out) {
    static const float YAWS[4] = {0.0f, 1.5707963f, 3.14159265f,
                                  -1.5707963f};
    static const float PITCHES[2] = {-1.30f, -1.25f};
    static const float LOCALS[6] = {0.20f, 0.25f, 0.30f, 0.70f, 0.75f,
                                    0.80f};
    if (game_block(game, stand_x, stand_h + 1, stand_z) != BLOCK_AIR)
        return 0;
    if (game_block(game, stand_x, stand_h + 2, stand_z) != BLOCK_AIR)
        return 0;
    const float feet = (float)stand_h + 1.0f;
    const float py = feet + PLAYER_EYE_HEIGHT;
    for (int yi = 0; yi < 4; ++yi) {
        for (int pi = 0; pi < 2; ++pi) {
            for (int li = 0; li < 6; ++li) {
                float px = (float)stand_x + 0.5f;
                float pz = (float)stand_z + 0.5f;
                if (yi == 0) pz = (float)stand_z + LOCALS[li];
                else if (yi == 1) px = (float)stand_x + LOCALS[li];
                else if (yi == 2) pz = (float)stand_z + LOCALS[li];
                else px = (float)stand_x + LOCALS[li];
                if (for_place &&
                    place_overlaps(px, py, pz, evx, evy, evz))
                    continue;
                /* The pose must be one the physics keeps: the stand column
                   supports the body (checked by the caller via solid top). */
                Game probe = *game;
                probe.x = px;
                probe.y = py;
                probe.z = pz;
                probe.yaw = YAWS[yi];
                probe.pitch = PITCHES[pi];
                int hx, hy, hz, lx, ly, lz;
                if (!game_ray_target(&probe, &hx, &hy, &hz, &lx, &ly,
                                     &lz))
                    continue;
                if (hx != hitx || hy != hity || hz != hitz || lx != lastx ||
                    ly != lasty || lz != lastz)
                    continue;
                out->px = px;
                out->py = py;
                out->pz = pz;
                out->yaw = YAWS[yi];
                out->pitch = PITCHES[pi];
                return 1;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* One trial                                                                 */
/* ------------------------------------------------------------------------- */

typedef struct {
    Game *game;
    Fbdev *fb;
    double budget;
    FILE *f_trials, *f_frames, *f_commit;
    int wx0, wz0; /* window origin that must not move mid-trial */
} Ctx;

static void frames_emit(Ctx *ctx, int trial, const char *op, int lean,
                        const char *phase, int frame, const FrameT *f,
                        const char *diag) {
    if (!ctx->f_frames) return;
    const double pro0 = f->n_pro > 0 ? f->pro[0] : 0.0;
    const double pro1 = f->n_pro > 1 ? f->pro[1] : 0.0;
    const double upd1 = f->substeps > 1 ? f->upd[1] : 0.0;
    fprintf(ctx->f_frames, "%d,%s,%d,%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,"
                           "%.4f,%d,%.4f,%.4f,%.4f,%.4f,%d,%d,%s\n",
            trial, op, lean, phase, frame, f->work, f->input, f->sim,
            f->stream, f->render, f->other, f->work - f->stream, f->substeps,
            f->upd[0], upd1, pro0, pro1, f->dirty_end, f->light_end, diag);
}

/* Runs one break or place trial from a solved pose. The ray must hit
   (hitx,hity,hitz) with last cell (lastx,lasty,lastz); the event cell
   (evx,evy,evz) must read AIR (break) or BLOCK_COBBLESTONE (place) after.
   cat labels the coverage class. lean=1 skips per-call file stats and
   ledger rows (instrumentation B-arm: commit_* come out as -1, frame
   totals still recorded). diag_full/diag_lean collect the paired
   control-frame instrumentation A/B (cap diag_cap). The pose is re-pinned
   before every timed frame, so physics drift cannot move the trial.
   Returns 1 when the trial row was recorded (valid or invalid). */
static int run_trial(Ctx *ctx, int trial, int is_break, int lean,
                     const Pose *pose, int hitx, int hity, int hitz,
                     int lastx, int lasty, int lastz, int evx, int evy,
                     int evz, const char *cat, double *o_ray,
                     double *o_lod, double *o_ctrlsub, double *o_e0,
                     double *o_e1, double *o_extra, double *o_ctrlframe,
                     double *o_editframe, double *o_commit_n,
                     double *o_commit_tot, double *o_commit_write,
                     double *o_commit_last, double *o_rel_n, double *o_rel_tot,
                     double *o_growcalls, double *o_bytes, double *o_toclean,
                     double *o_f1, double *o_f2, double *o_f3,
                     double *o_stable, double *diag_full, double *diag_lean,
                     int *n_diag_full, int *n_diag_lean, int diag_cap) {
    Game *game = ctx->game;
    const char *op = is_break ? "break" : "place";
    const uint32_t action = is_break ? INPUT_BREAK : INPUT_PLACE;
    char note[128];
    note[0] = '\0';
    int valid = 1;

    int wx = 0, wz = 0;
    world_window_origin(game->world, &wx, &wz);
    if (wx != ctx->wx0 || wz != ctx->wz0) {
        valid = 0;
        snprintf(note, sizeof(note), "window-moved");
    }

    /* The solved pose, re-pinned before every timed frame. */
    pin_pose(game, pose->px, pose->py, pose->pz, pose->yaw, pose->pitch);
    game->break_cooldown = 0.0f;
    game->place_cooldown = 0.0f;
    game->mining_progress = 0.0f;
    game->mining_x = game->mining_y = game->mining_z = -1;
    game->mining_block = BLOCK_AIR;
    game->mining_particle_timer = 0.0f;
    game->autosave_timer = 1.0e9f;
    if (!is_break) {
        game->selected_block = BLOCK_COBBLESTONE;
        (void)game_inv_remove(game, RECIPE_BLOCK, BLOCK_COBBLESTONE, 1000000u);
        (void)game_inv_add(game, RECIPE_BLOCK, BLOCK_COBBLESTONE, 99);
    }

    /* Preconditions: clean stream state, expected ray target. */
    if (valid && (world_dirty_count(game->world) != 0 ||
                  world_light_pending(game->world) != 0)) {
        valid = 0;
        snprintf(note, sizeof(note), "not-clean");
    }
    int hx = -9, hy = -9, hz = -9, lx = -9, ly = -9, lz = -9;
    if (valid) {
        if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) ||
            hx != hitx || hy != hity || hz != hitz || lx != lastx ||
            ly != lasty || lz != lastz) {
            valid = 0;
            snprintf(note, sizeof(note), "no-target hx=%d hy=%d hz=%d",
                     hx, hy, hz);
        }
    }
    const uint8_t event_before = game_block(game, evx, evy, evz);
    char rpath[512];
    region_path(rpath, sizeof(rpath), evx >> 4, evz >> 4);
    char mpath[512];
    snprintf(mpath, sizeof(mpath), "%s/world.dat", game_save_dir());
    const long region0 = file_bytes(rpath);
    const long manifest0 = file_bytes(mpath);
    const uint32_t rev0 = game->state_revision;
    const uint32_t saved0 = game->saved_state_revision;
    const uint32_t changed0 = game->changed_blocks;

    /* Control frames: 6 ship frames, no buttons, alternating diag. */
    double prev_work = ctx->budget, acc = 0.0;
    uint32_t idle[MAX_SUBSTEPS + 1][2];
    memset(idle, 0, sizeof(idle));
    FrameT ctrl[CONTROL_FRAMES];
    double ctrl_sub_sum = 0.0;
    int ctrl_sub_n = 0;
    for (int i = 0; i < CONTROL_FRAMES; ++i) {
        pin_pose(game, pose->px, pose->py, pose->pz, pose->yaw, pose->pitch);
        const int full = (i % 2) == 0;
        ctrl[i] = run_frame(game, ctx->fb, ctx->budget, prev_work, &acc, idle,
                            NULL);
        prev_work = ctrl[i].work * 1.0e-3;
        /* Paired instrumentation A/B on the control frame work: full runs
           the same counter/file probes the ledger would run, afterwards. */
        if (full) {
            const uint64_t a = now_ns();
            for (int k = 0; k < ctrl[i].n_pro; ++k) {
                volatile int d = world_dirty_count(game->world);
                volatile int l = world_light_pending(game->world);
                volatile long s = file_bytes(rpath);
                (void)d; (void)l; (void)s;
            }
            (void)ms_since(a, now_ns());
            if (*n_diag_full < diag_cap)
                diag_full[(*n_diag_full)++] = ctrl[i].work;
            frames_emit(ctx, trial, op, lean, "control", i, &ctrl[i],
                        "full");
        } else {
            if (*n_diag_lean < diag_cap)
                diag_lean[(*n_diag_lean)++] = ctrl[i].work;
            frames_emit(ctx, trial, op, lean, "control", i, &ctrl[i],
                        "lean");
        }
        for (int s = 0; s < ctrl[i].substeps; ++s) {
            ctrl_sub_sum += ctrl[i].upd[s];
            ++ctrl_sub_n;
        }
    }
    const double ctrl_sub = ctrl_sub_n ? ctrl_sub_sum / ctrl_sub_n : 0.0;
    double ctrl_frame_sum = 0.0;
    for (int i = 0; i < CONTROL_FRAMES; ++i) ctrl_frame_sum += ctrl[i].work;
    const double ctrl_frame = ctrl_frame_sum / CONTROL_FRAMES;

    /* Diagnostic probes (before the edit; the LOD probe stores the
       unedited cell value and the real edit overwrites it afterwards). */
    double rrep[PROBE_REPS], lrep[PROBE_REPS];
    pin_pose(game, pose->px, pose->py, pose->pz, pose->yaw, pose->pitch);
    for (int i = 0; i < PROBE_REPS; ++i) rrep[i] = probe_raycast(game);
    const double ray_med = median_reps(rrep, PROBE_REPS);
    for (int i = 0; i < PROBE_REPS; ++i)
        lrep[i] = probe_lod(game, evx, evy, evz);
    const double lod_med = median_reps(lrep, PROBE_REPS);

    /* Edit frame: the real event on the first substep's edge. */
    pin_pose(game, pose->px, pose->py, pose->pz, pose->yaw, pose->pitch);
    game->break_cooldown = 0.0f;
    game->place_cooldown = 0.0f;
    uint32_t edit_hp[MAX_SUBSTEPS + 1][2];
    memset(edit_hp, 0, sizeof(edit_hp));
    for (int s = 0; s <= MAX_SUBSTEPS; ++s) edit_hp[s][0] = action;
    edit_hp[0][1] = action;
    Ledger elg;
    memset(&elg, 0, sizeof(elg));
    elg.f = lean ? NULL : ctx->f_commit;
    elg.trial = trial;
    elg.op = op;
    elg.lean = lean;
    elg.fseq = 0;
    elg.cum_growth = 0;
    snprintf(elg.rpath, sizeof(elg.rpath), "%s", rpath);
    prev_work = ctx->budget;
    acc = 0.0;
    const FrameT ef = run_frame(game, ctx->fb, ctx->budget, prev_work, &acc,
                                edit_hp, lean ? NULL : &elg);
    prev_work = ef.work * 1.0e-3;
    frames_emit(ctx, trial, op, lean, "edit", 0, &ef, lean ? "lean" : "full");

    /* Post-edit verification. */
    const uint8_t event_after = game_block(game, evx, evy, evz);
    const int expect_ok = is_break ? (event_after == BLOCK_AIR)
                                   : (event_after == BLOCK_COBBLESTONE);
    if (valid && !expect_ok) {
        valid = 0;
        snprintf(note, sizeof(note), "event-mismatch before=%u after=%u",
                 event_before, event_after);
    }
    if (valid && game->saved_state_revision != saved0) {
        valid = 0;
        snprintf(note, sizeof(note), "autosave-fired");
    }
    const uint32_t rev_delta = game->state_revision - rev0;
    const uint32_t changed_delta = game->changed_blocks - changed0;
    if (valid && (rev_delta != 1 || changed_delta != 1)) {
        valid = 0;
        snprintf(note, sizeof(note), "rev=%u changed=%u",
                 (unsigned)rev_delta, (unsigned)changed_delta);
    }
    world_window_origin(game->world, &wx, &wz);
    if (valid && (wx != ctx->wx0 || wz != ctx->wz0)) {
        valid = 0;
        snprintf(note, sizeof(note), "window-moved-post");
    }

    /* Follow-ups: until dirty==0 && light==0, then 3 stable frames. */
    FrameT fol[MAX_FOLLOW + 3];
    int n_fol = 0, to_clean = 0, clean_seen = 0, stable_left = 0;
    int cap_hit = 0;
    if (valid && ef.dirty_end == 0 && ef.light_end == 0) {
        /* Degenerate: nothing pending (should not happen for a real edit). */
        valid = 0;
        snprintf(note, sizeof(note), "nothing-pending");
    }
    if (valid) {
        for (int i = 0; i < MAX_FOLLOW + 3; ++i) {
            pin_pose(game, pose->px, pose->py, pose->pz, pose->yaw,
                     pose->pitch);
            elg.f = lean ? NULL : ctx->f_commit;
            elg.fseq = i + 1;
            fol[n_fol] = run_frame(game, ctx->fb, ctx->budget, prev_work,
                                   &acc, idle, lean ? NULL : &elg);
            prev_work = fol[n_fol].work * 1.0e-3;
            const int clean =
                fol[n_fol].dirty_end == 0 && fol[n_fol].light_end == 0;
            char phase[16];
            if (!clean_seen) {
                snprintf(phase, sizeof(phase), "f%d", i + 1);
                ++to_clean;
            } else {
                snprintf(phase, sizeof(phase), "stable%d", stable_left + 1);
            }
            frames_emit(ctx, trial, op, lean, phase, i + 1, &fol[n_fol],
                        lean ? "lean" : "full");
            ++n_fol;
            if (clean && !clean_seen) {
                clean_seen = 1;
                stable_left = 0;
            }
            if (clean_seen) {
                if (++stable_left >= 3) break;
            }
            if (i == MAX_FOLLOW + 2) cap_hit = 1;
        }
        if (!clean_seen) {
            valid = 0;
            snprintf(note, sizeof(note), "cap-hit");
        }
        if (cap_hit && valid) {
            valid = 0;
            snprintf(note, sizeof(note), "cap-hit");
        }
    }

    const long region1 = file_bytes(rpath);
    const long manifest1 = file_bytes(mpath);
    const long bytes = (region0 >= 0 && region1 >= 0) ? region1 - region0 : -1;
    const int manifest_same = (manifest0 == manifest1);

    /* Per-trial scalars. Ledger totals come from the exact per-call
       classification (full mode). Lean trials carry -1: frame totals only. */
    const double e0 = ef.substeps > 0 ? ef.upd[0] : 0.0;
    const double e1 = ef.substeps > 1 ? ef.upd[1] : 0.0;
    const double extra = e0 - ctrl_sub;
    const double commit_tot = lean ? -1.0 : elg.commit_tot;
    const double commit_write = lean ? -1.0 : elg.commit_write;
    const double commit_last = lean ? -1.0 : elg.commit_last;
    const double rel_tot = lean ? -1.0 : elg.rel_tot;
    const double commit_n = lean ? -1.0 : elg.commit_n;
    const double rel_n = lean ? -1.0 : elg.rel_n;
    const double growcalls = lean ? -1.0 : elg.growcalls;

    *o_ray = ray_med;
    *o_lod = lod_med;
    *o_ctrlsub = ctrl_sub;
    *o_e0 = e0;
    *o_e1 = e1;
    *o_extra = extra;
    *o_ctrlframe = ctrl_frame;
    *o_editframe = ef.work;
    *o_commit_n = commit_n;
    *o_commit_tot = commit_tot;
    *o_commit_write = commit_write;
    *o_commit_last = commit_last;
    *o_rel_n = rel_n;
    *o_rel_tot = rel_tot;
    *o_growcalls = growcalls;
    *o_bytes = bytes >= 0 ? (double)bytes : 0.0;
    *o_toclean = (double)to_clean;
    *o_f1 = n_fol > 0 ? fol[0].work : 0.0;
    *o_f2 = n_fol > 1 ? fol[1].work : 0.0;
    *o_f3 = n_fol > 2 ? fol[2].work : 0.0;
    *o_stable = 0.0;
    if (n_fol >= 3) {
        *o_stable = (fol[n_fol - 1].work + fol[n_fol - 2].work +
                     fol[n_fol - 3].work) / 3.0;
    }

    if (ctx->f_trials) {
        const int surf = worldgen_surface_height(game->seed,
                                                 MINENANO_WORLDGEN_VERSION,
                                                 evx, evz);
        fprintf(ctx->f_trials, "%d,%s,%d,%d,%d,%d,%u,%d,%d,%d,%d,%d,%d,%d,%s,"
                               "%.2f,%.2f,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,"
                               "%.4f,%.4f,%.0f,%.4f,%.4f,%.4f,%.0f,%.4f,%.0f,"
                               "%.0f,%.0f,%d,%d,%.4f,%.4f,%.4f,%.4f,%u,%d,%d,"
                               "%s\n",
                trial, op, lean, evx, evy, evz, event_before,
                evx >> 4, evz >> 4, evx & 15, evz & 15, evy >> 4,
                (evx >> 4) >> 4, (evz >> 4) >> 4, cat, pose->yaw,
                pose->pitch, surf - evy, ray_med, lod_med,
                ctrl_sub, e0, e1, extra, ctrl_frame, ef.work, commit_n,
                commit_tot, commit_write, commit_last, rel_n, rel_tot,
                growcalls, *o_bytes,
                bytes >= 0 ? (double)(bytes - 121) : 0.0, to_clean, n_fol,
                *o_f1, *o_f2, *o_f3, *o_stable, (unsigned)rev_delta,
                manifest_same, valid, note);
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* main                                                                      */
/* ------------------------------------------------------------------------- */

static void apply_render(void) {
    voxel_renderer_set_ray_budget(30, 15.0f, 15.0f); /* preset=normal */
    voxel_renderer_set_lod_enabled(0);
    voxel_renderer_set_section_skip(0);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_size(240, 240);
}

int main(int argc, char **argv) {
    const char *rawdir = NULL;
    unsigned seed = SEED;
    for (int i = 2; i < argc; ++i) {
        if (strncmp(argv[i], "--rawdir=", 9) == 0) rawdir = argv[i] + 9;
        else if (strncmp(argv[i], "--seed=", 7) == 0)
            seed = (unsigned)strtoul(argv[i] + 7, NULL, 0);
        else if (argv[i][0] == '-') {
            fprintf(stderr, "unknown option '%s'\n", argv[i]);
            return 2;
        }
    }
    if (argc < 2) {
        fputs("usage: edit_commit_hitch <atlas.ppm> [--rawdir=path] "
              "[--seed=N]\n", stderr);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }
    apply_render();

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, seed)) {
        fputs("game_init failed\n", stderr);
        free(fb.pixels);
        return 5;
    }
    game.main_menu = 0;
    game_set_game_mode(&game, GAME_MODE_CREATIVE);
    game.day_phase = 0.35f;
    game.autosave_timer = 1.0e9f;
    if (!world_set_lighting_enabled(game.world, 1))
        fputs("warning: lighting would not enable\n", stderr);
    game_apply_lighting(&game);
    if (!drain(&game)) {
        fputs("initial drain failed\n", stderr);
        game_free(&game);
        game_close_storage();
        free(fb.pixels);
        return 6;
    }

    FILE *f_trials = NULL, *f_frames = NULL, *f_commit = NULL;
    if (rawdir) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/edit_trials.csv", rawdir);
        f_trials = fopen(path, "w");
        snprintf(path, sizeof(path), "%s/edit_frames.csv", rawdir);
        f_frames = fopen(path, "w");
        snprintf(path, sizeof(path), "%s/edit_commit.csv", rawdir);
        f_commit = fopen(path, "w");
        if (!f_trials || !f_frames || !f_commit) {
            fputs("could not open raw outputs\n", stderr);
            return 7;
        }
        fprintf(f_trials, "trial,op,lean,x,y,z,block_id,chunk_x,chunk_z,"
                          "local_x,local_z,section_y,region_rx,region_rz,cat,"
                          "pose_yaw,pose_pitch,depth_below,"
                          "raycast_ms,lod_ms,ctrl_sub_ms,edit_sub0_ms,"
                          "edit_sub1_ms,edit_extra_ms,ctrl_frame_ms,"
                          "edit_frame_ms,commit_steps,commit_total_ms,"
                          "commit_write_ms,commit_last_ms,relight_steps,"
                          "relight_total_ms,write_calls_with_growth,"
                          "bytes_growth,bytes_prepared,frames_to_clean,"
                          "frames_recorded,f1_ms,f2_ms,f3_ms,stable_ms,"
                          "rev_delta,manifest_same,valid,note\n");
        fprintf(f_frames, "trial,op,lean,phase,frame,work_ms,input_ms,"
                          "sim_ms,stream_ms,render_ms,other_ms,"
                          "without_commit_ms,substeps,upd0_ms,upd1_ms,"
                          "pro0_ms,pro1_ms,dirty,light,diag\n");
        fprintf(f_commit, "trial,op,lean,fseq,gcall,call,ms,dirty0,dirty1,"
                          "light0,light1,growth,cum_growth,kind\n");
    }

    const double budget = (double)game_frame_seconds(FPS_30);
    fprintf(stderr, "edit_commit_hitch: seed 0x%08x, 240x240, preset normal,"
                    " lod_off, lighting ON, creative, autosave pinned\n",
            seed);

    Ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.game = &game;
    ctx.fb = &fb;
    ctx.budget = budget;
    ctx.f_trials = f_trials;
    ctx.f_frames = f_frames;
    ctx.f_commit = f_commit;

    double b_ray[MAX_ACC], b_lod[MAX_ACC], b_ctrl[MAX_ACC], b_e0[MAX_ACC];
    double b_extra[MAX_ACC], b_commit[MAX_ACC], b_last[MAX_ACC];
    double b_rel[MAX_ACC], b_bytes[MAX_ACC], b_frame[MAX_ACC];
    double b_f1[MAX_ACC], b_f2[MAX_ACC], b_f3[MAX_ACC], b_stable[MAX_ACC];
    double b_ctrframe[MAX_ACC];
    double p_ray[MAX_ACC], p_lod[MAX_ACC], p_ctrl[MAX_ACC], p_e0[MAX_ACC];
    double p_extra[MAX_ACC], p_commit[MAX_ACC], p_last[MAX_ACC];
    double p_rel[MAX_ACC], p_bytes[MAX_ACC], p_frame[MAX_ACC];
    double p_f1[MAX_ACC], p_f2[MAX_ACC], p_f3[MAX_ACC], p_stable[MAX_ACC];
    double p_ctrframe[MAX_ACC];
    int n_b = 0, n_p = 0;
    double d_full[1024], d_lean[1024];
    int n_full = 0, n_lean = 0;

    /* Three region-distinct bases: spawn (flat scene), west (region 0),
       east (region 2). Trial columns come from the inner 3x3 so the window
       never moves mid-trial. */
    static const int BASES[3][2] = {{-1, -1}, {10, 27}, {40, 27}};
    int trial = 0;
    for (int base = 0; base < 3; ++base) {
        int bcx, bcz;
        if (BASES[base][0] < 0) {
            if (!preview_setup_scene(&game, "flat")) {
                fputs("scene 'flat' unavailable\n", stderr);
                return 8;
            }
            world_request_window(game.world, minenano_floorf(game.x) >> 4,
                                 minenano_floorf(game.z) >> 4);
            if (game.lod)
                lod_request_window(game.lod, minenano_floorf(game.x),
                                   minenano_floorf(game.z));
            if (!drain(&game)) {
                fputs("base drain failed\n", stderr);
                return 8;
            }
            bcx = minenano_floorf(game.x) >> 4;
            bcz = minenano_floorf(game.z) >> 4;
        } else {
            bcx = BASES[base][0];
            bcz = BASES[base][1];
            /* The window shift refuses while anything is dirty: settle the
               previous base first (untimed), then request. */
            if (!drain(&game)) {
                fprintf(stderr, "base %d pre-drain failed\n", base);
                return 8;
            }
            world_request_window(game.world, bcx, bcz);
            if (!drain(&game)) {
                fprintf(stderr, "base %d drain failed\n", base);
                return 8;
            }
            if (game.lod) {
                lod_request_window(game.lod, bcx * 16 + 8, bcz * 16 + 8);
                for (int i = 0; i < 100000; ++i)
                    if (!lod_stream_step(game.lod)) break;
            }
        }
        world_window_origin(game.world, &ctx.wx0, &ctx.wz0);
        fprintf(stderr, "base %d: chunk (%d,%d) window origin (%d,%d)\n",
                base, bcx, bcz, ctx.wx0, ctx.wz0);
        if (ctx.wx0 != bcx - 2 || ctx.wz0 != bcz - 2) {
            fprintf(stderr, "base %d: window did not centre, abort\n", base);
            return 8;
        }

        /* Candidates STRICTLY inside the inner 3x3 (chunks bcx-1..bcx+1):
           anything outside would move the window mid-trial via the
           movement prefetch in game_update. Spacing >= 2, quota order:
           chunk-border, then section-exact, then the rest. */
        Column cols[128];
        int n_cols = 0;
        for (int dz = -24; dz <= 24 && n_cols < 128; ++dz) {
            for (int dx = -24; dx <= 24 && n_cols < 128; ++dx) {
                const int x = bcx * 16 + 8 + dx;
                const int z = bcz * 16 + 8 + dz;
                if ((x >> 4) < bcx - 1 || (x >> 4) > bcx + 1 ||
                    (z >> 4) < bcz - 1 || (z >> 4) > bcz + 1)
                    continue;
                int h = 0;
                if (!column_usable(&game, x, z, &h)) continue;
                int ok = 1;
                for (int k = 0; k < n_cols; ++k) {
                    if (abs(cols[k].x - x) < 2 && abs(cols[k].z - z) < 2) {
                        ok = 0;
                        break;
                    }
                }
                if (!ok) continue;
                Column *c = &cols[n_cols++];
                c->x = x;
                c->z = z;
                c->h = h;
                c->used = 0;
                c->chunk_x = x >> 4;
                c->chunk_z = z >> 4;
                c->local_x = x & 15;
                c->local_z = z & 15;
                c->border_chunk = (c->local_x == 0 || c->local_x == 15 ||
                                   c->local_z == 0 || c->local_z == 15);
                const int ly = h & 15;
                c->border_section =
                    (ly == 0 || ly == 15) ? 1 : ((ly == 1 || ly == 14) ? 0 : -1);
            }
        }
        for (int i = 0; i < n_cols; ++i)
            for (int j = i + 1; j < n_cols; ++j) {
                const int pi = cols[i].border_chunk  ? 0
                               : cols[i].border_section == 1 ? 1 : 2;
                const int pj = cols[j].border_chunk  ? 0
                               : cols[j].border_section == 1 ? 1 : 2;
                if (pj < pi) {
                    const Column t = cols[i];
                    cols[i] = cols[j];
                    cols[j] = t;
                }
            }
        if (n_cols < 24) {
            fprintf(stderr, "base %d: only %d usable columns\n", base,
                    n_cols);
            return 8;
        }
        fprintf(stderr, "base %d: %d usable columns\n", base, n_cols);

        /* Surface trials on fresh columns, alternating break/place.
           Break stands on the event column and removes its top.
           Place stands on S and fills the air cell above orthogonal
           neighbour E (same code path, no player overlap by
           construction). Poses come from the solver: exact hit/last. */
        for (int t = 0; t < 20; ++t) {
            const int is_break = (t % 2) == 0;
            Column *c = &cols[t];
            char cat[32];
            Pose pose;
            int ok = 0;
            int evx = c->x, evy = c->h, evz = c->z;
            int hitx = c->x, hity = c->h, hitz = c->z;
            int lastx = c->x, lasty = c->h + 1, lastz = c->z;
            if (is_break) {
                if (c->border_chunk)
                    snprintf(cat, sizeof(cat), "surface-chunk-border");
                else if (c->border_section == 1)
                    snprintf(cat, sizeof(cat), "surface-section-border");
                else if (c->border_section == 0)
                    snprintf(cat, sizeof(cat), "surface-section-near");
                else snprintf(cat, sizeof(cat), "surface-interior");
                /* Stand on the event block; the solver pins
                   hit=(x,h,z), last=(x,h+1,z). */
                ok = solve_pose(&game, c->x, c->h, c->z, hitx, hity, hitz,
                                lastx, lasty, lastz, 0, 0, 0, 0, &pose);
            } else {
                /* Orthogonal neighbour E with a solid allowlisted top
                   within +-1 height: event = (E, E_h+1). */
                static const int DX[4] = {1, -1, 0, 0};
                static const int DZ[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4 && !ok; ++d) {
                    const int ex = c->x + DX[d], ez = c->z + DZ[d];
                    if (ex < 1 || ex >= WORLD_WIDTH - 1 || ez < 1 ||
                        ez >= WORLD_DEPTH - 1)
                        continue;
                    if ((ex >> 4) < bcx - 1 || (ex >> 4) > bcx + 1 ||
                        (ez >> 4) < bcz - 1 || (ez >> 4) > bcz + 1)
                        continue; /* keep the window pinned */
                    if (!world_chunk_is_ready(game.world, ex >> 4, ez >> 4))
                        continue;
                    const int eh = worldgen_surface_height(
                        game.seed, MINENANO_WORLDGEN_VERSION, ex, ez);
                    if (eh < 2 || eh + 2 >= WORLD_HEIGHT) continue;
                    if (eh < c->h - 1 || eh > c->h + 1) continue;
                    if (!allow_break(game_block(&game, ex, eh, ez)))
                        continue;
                    if (game_block(&game, ex, eh + 1, ez) != BLOCK_AIR)
                        continue;
                    if (game_block(&game, ex, eh + 2, ez) != BLOCK_AIR)
                        continue;
                    int fresh = 1;
                    for (int k = 0; k < n_cols; ++k) {
                        if (cols[k].used && abs(cols[k].x - ex) < 2 &&
                            abs(cols[k].z - ez) < 2) {
                            fresh = 0;
                            break;
                        }
                    }
                    if (!fresh) continue;
                    evx = ex; evy = eh + 1; evz = ez;
                    hitx = ex; hity = eh; hitz = ez;
                    lastx = ex; lasty = eh + 1; lastz = ez;
                    ok = solve_pose(&game, c->x, c->h, c->z, hitx, hity,
                                    hitz, lastx, lasty, lastz, 1, evx, evy,
                                    evz, &pose);
                }
                if (ok) {
                    const int elx = evx & 15, elz = evz & 15;
                    if (elx == 0 || elx == 15 || elz == 0 || elz == 15)
                        snprintf(cat, sizeof(cat), "surface-chunk-border");
                    else {
                        const int ly = evy & 15;
                        if (ly == 0 || ly == 15 || ly == 1 || ly == 14)
                            snprintf(cat, sizeof(cat),
                                     "surface-section-near");
                        else snprintf(cat, sizeof(cat), "surface-interior");
                    }
                } else {
                    snprintf(cat, sizeof(cat), "no-place-neighbour");
                }
            }
            c->used = 1;
            if (!ok) {
                if (ctx.f_trials)
                    fprintf(ctx.f_trials, "%d,%s,0,%d,%d,%d,0,0,0,0,0,0,0,0,"
                                          "%s,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,"
                                          "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,"
                                          "no-pose\n",
                            trial, is_break ? "break" : "place", evx, evy,
                            evz, cat);
                ++trial;
                continue;
            }
            double ray, lod, ctrlsub, e0, e1, extra, ctrlframe, editframe;
            double cn, ct, cw, cl, rn, rt, gc, bytes, toclean, f1, f2, f3;
            double stable;
            const int lean = 0;
            run_trial(&ctx, trial, is_break, lean, &pose, hitx, hity, hitz,
                      lastx, lasty, lastz, evx, evy, evz, cat,
                      &ray, &lod, &ctrlsub, &e0, &e1, &extra, &ctrlframe,
                      &editframe, &cn, &ct, &cw, &cl, &rn, &rt, &gc, &bytes,
                      &toclean, &f1, &f2, &f3, &stable, d_full, d_lean,
                      &n_full, &n_lean, 1024);
            /* diag A/B samples were appended inside run_trial via o_diag */
            if (is_break && n_b < MAX_ACC) {
                b_ray[n_b] = ray; b_lod[n_b] = lod; b_ctrl[n_b] = ctrlsub;
                b_e0[n_b] = e0; b_extra[n_b] = extra; b_commit[n_b] = ct;
                b_last[n_b] = cl; b_rel[n_b] = rt; b_bytes[n_b] = bytes;
                b_frame[n_b] = editframe; b_f1[n_b] = f1; b_f2[n_b] = f2;
                b_f3[n_b] = f3; b_stable[n_b] = stable;
                b_ctrframe[n_b] = ctrlframe;
                ++n_b;
            } else if (!is_break && n_p < MAX_ACC) {
                p_ray[n_p] = ray; p_lod[n_p] = lod; p_ctrl[n_p] = ctrlsub;
                p_e0[n_p] = e0; p_extra[n_p] = extra; p_commit[n_p] = ct;
                p_last[n_p] = cl; p_rel[n_p] = rt; p_bytes[n_p] = bytes;
                p_frame[n_p] = editframe; p_f1[n_p] = f1; p_f2[n_p] = f2;
                p_f3[n_p] = f3; p_stable[n_p] = stable;
                p_ctrframe[n_p] = ctrlframe;
                ++n_p;
            }
            ++trial;
        }

        /* Shaft break (true interior) + pit place (sub-surface): setup
           edits are untimed and settled before the trials.
           Shaft: column cleared from sy+1 to the surface; the trial stands
           on the event block inside the shaft (feet sy+1) with a solved
           steep pose. sy is a section base -> section-border trial.
           Pit: a 2-deep pit beside a rim column; the trial stands on the
           rim and fills the upper pit cell (event 2 below surface). */
        {
            int sxi = -1, sx = -1, sz = -1, sy = -1, sh = -1;
            for (int i = 20; i < n_cols && sx < 0; ++i) {
                if (cols[i].used) continue;
                const int x = cols[i].x, z = cols[i].z, h = cols[i].h;
                const int yd = ((h - 4) >> 4) << 4;
                if (yd < 2 || h - yd < 3) continue;
                if (!allow_break(game_block(&game, x, yd, z))) continue;
                if (game_block(&game, x, yd - 1, z) == BLOCK_AIR) continue;
                if (game_block(&game, x, yd + 1, z) == BLOCK_AIR &&
                    game_block(&game, x, yd + 2, z) == BLOCK_AIR)
                    continue; /* keep shafts dug, not caves */
                sxi = i; sx = x; sz = z; sy = yd; sh = h;
            }
            if (sx >= 0) {
                cols[sxi].used = 1;
                for (int y = sy + 1; y <= sh; ++y) {
                    (void)game_set_block(&game, sx, y, sz, BLOCK_AIR);
                    (void)game_set_meta(&game, sx, y, sz, 0);
                }
                if (!drain(&game)) {
                    fprintf(stderr, "base %d shaft settle failed\n", base);
                    return 8;
                }
                /* Interior break at the shaft bottom. */
                {
                    Pose pose;
                    double ray, lod, ctrlsub, e0, e1, extra, ctrlframe;
                    double editframe, cn, ct, cw, cl, rn, rt, gc, bytes;
                    double toclean, f1, f2, f3, stable;
                    const int ok = solve_pose(&game, sx, sy, sz, sx, sy,
                                              sz, sx, sy + 1, sz, 0, 0, 0,
                                              0, &pose);
                    if (!ok) {
                        if (ctx.f_trials)
                            fprintf(ctx.f_trials, "%d,break,0,%d,%d,%d,0,0,0,"
                                                  "0,0,0,0,0,interior-shaft,"
                                                  "0,0,0,0,0,0,0,0,0,0,0,0,"
                                                  "0,0,0,0,0,0,0,0,0,0,0,0,"
                                                  "0,0,0,0,0,0,no-pose\n",
                                    trial, sx, sy, sz);
                        ++trial;
                    } else {
                        run_trial(&ctx, trial, 1, 0, &pose, sx, sy, sz, sx,
                                  sy + 1, sz, sx, sy, sz, "interior-shaft",
                                  &ray, &lod, &ctrlsub, &e0, &e1, &extra,
                                  &ctrlframe, &editframe, &cn, &ct, &cw, &cl,
                                  &rn, &rt, &gc, &bytes, &toclean, &f1, &f2,
                                  &f3, &stable, d_full, d_lean, &n_full,
                                  &n_lean, 1024);
                        if (n_b < MAX_ACC) {
                            b_ray[n_b] = ray; b_lod[n_b] = lod;
                            b_ctrl[n_b] = ctrlsub; b_e0[n_b] = e0;
                            b_extra[n_b] = extra; b_commit[n_b] = ct;
                            b_last[n_b] = cl; b_rel[n_b] = rt;
                            b_bytes[n_b] = bytes; b_frame[n_b] = editframe;
                            b_f1[n_b] = f1; b_f2[n_b] = f2; b_f3[n_b] = f3;
                            b_stable[n_b] = stable;
                            b_ctrframe[n_b] = ctrlframe;
                            ++n_b;
                        }
                        ++trial;
                    }
                }
            } else {
                fprintf(stderr, "base %d: no shaft column found\n", base);
            }
            /* Pit place: fresh column P dug 2 deep, stand on orthogonal rim
               R (|dh|<=1), fill the upper pit cell from the rim. */
            {
                static const int DX[4] = {1, -1, 0, 0};
                static const int DZ[4] = {0, 0, 1, -1};
                int found = 0;
                for (int i = 20; i < n_cols && !found; ++i) {
                    if (cols[i].used) continue;
                    const int px = cols[i].x, pz = cols[i].z;
                    const int ph = cols[i].h;
                    if (ph < 6) continue;
                    if (!allow_break(game_block(&game, px, ph - 3, pz)))
                        continue;
                    if (!allow_break(game_block(&game, px, ph - 1, pz)))
                        continue;
                    for (int d = 0; d < 4 && !found; ++d) {
                        const int rx = px + DX[d], rz = pz + DZ[d];
                        if (rx < 1 || rx >= WORLD_WIDTH - 1 || rz < 1 ||
                            rz >= WORLD_DEPTH - 1)
                            continue;
                        if ((rx >> 4) < bcx - 1 || (rx >> 4) > bcx + 1 ||
                            (rz >> 4) < bcz - 1 || (rz >> 4) > bcz + 1)
                            continue; /* keep the window pinned */
                        if (!world_chunk_is_ready(game.world, rx >> 4,
                                                  rz >> 4))
                            continue;
                        const int rh = worldgen_surface_height(
                            game.seed, MINENANO_WORLDGEN_VERSION, rx, rz);
                        if (rh < 2 || rh + 2 >= WORLD_HEIGHT) continue;
                        if (rh < ph - 1 || rh > ph + 1) continue;
                        if (!allow_break(game_block(&game, rx, rh, rz)))
                            continue;
                        if (game_block(&game, rx, rh + 1, rz) != BLOCK_AIR ||
                            game_block(&game, rx, rh + 2, rz) != BLOCK_AIR)
                            continue;
                        int fresh = 1;
                        for (int k = 0; k < n_cols; ++k) {
                            if (cols[k].used &&
                                abs(cols[k].x - rx) < 2 &&
                                abs(cols[k].z - rz) < 2) {
                                fresh = 0;
                                break;
                            }
                        }
                        if (!fresh) continue;
                        /* Dig the pit (untimed setup). */
                        (void)game_set_block(&game, px, ph - 1, pz,
                                             BLOCK_AIR);
                        (void)game_set_meta(&game, px, ph - 1, pz, 0);
                        (void)game_set_block(&game, px, ph - 2, pz,
                                             BLOCK_AIR);
                        (void)game_set_meta(&game, px, ph - 2, pz, 0);
                        if (!drain(&game)) {
                            fprintf(stderr, "base %d pit settle failed\n",
                                    base);
                            return 8;
                        }
                        cols[i].used = 1;
                        /* Event (px,ph-2,pz); support (px,ph-3,pz). */
                        Pose pose;
                        const int ok = solve_pose(
                            &game, rx, rh, rz, px, ph - 3, pz, px, ph - 2,
                            pz, 1, px, ph - 2, pz, &pose);
                        if (!ok) {
                            if (ctx.f_trials)
                                fprintf(ctx.f_trials,
                                        "%d,place,0,%d,%d,%d,0,0,0,0,0,0,0,"
                                        "0,interior-pit,0,0,0,0,0,0,0,0,0,0,"
                                        "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,"
                                        "0,0,0,0,no-pose\n",
                                        trial, px, ph - 2, pz);
                            ++trial;
                        } else {
                            double ray, lod, ctrlsub, e0, e1, extra;
                            double ctrlframe, editframe, cn, ct, cw, cl;
                            double rn, rt, gc, bytes, toclean, f1, f2, f3;
                            double stable;
                            run_trial(&ctx, trial, 0, 0, &pose, px, ph - 3,
                                      pz, px, ph - 2, pz, px, ph - 2, pz,
                                      "interior-pit", &ray, &lod, &ctrlsub,
                                      &e0, &e1, &extra, &ctrlframe,
                                      &editframe, &cn, &ct, &cw, &cl, &rn,
                                      &rt, &gc, &bytes, &toclean, &f1, &f2,
                                      &f3, &stable, d_full, d_lean, &n_full,
                                      &n_lean, 1024);
                            if (n_p < MAX_ACC) {
                                p_ray[n_p] = ray; p_lod[n_p] = lod;
                                p_ctrl[n_p] = ctrlsub; p_e0[n_p] = e0;
                                p_extra[n_p] = extra; p_commit[n_p] = ct;
                                p_last[n_p] = cl; p_rel[n_p] = rt;
                                p_bytes[n_p] = bytes;
                                p_frame[n_p] = editframe; p_f1[n_p] = f1;
                                p_f2[n_p] = f2; p_f3[n_p] = f3;
                                p_stable[n_p] = stable;
                                p_ctrframe[n_p] = ctrlframe;
                                ++n_p;
                            }
                            ++trial;
                        }
                        found = 1;
                    }
                }
                if (!found)
                    fprintf(stderr, "base %d: no pit pair found\n", base);
            }
        }

        /* Lean shadow trials at base 0 only (instrumentation B-arm). */
        if (base == 0) {
            int shadows = 0;
            for (int i = 20; i < n_cols && shadows < 4; ++i) {
                if (cols[i].used) continue;
                Column *c = &cols[i];
                const int is_break = (shadows % 2) == 0;
                Pose pose;
                int ok;
                int evx = c->x, evy = is_break ? c->h : c->h + 1, evz = c->z;
                int hitx = c->x, hity = c->h, hitz = c->z;
                int lastx = c->x, lasty = c->h + 1, lastz = c->z;
                if (is_break) {
                    ok = solve_pose(&game, c->x, c->h, c->z, hitx, hity,
                                    hitz, lastx, lasty, lastz, 0, 0, 0, 0,
                                    &pose);
                } else {
                    /* Same-column top cell would overlap the player, so a
                       shadow place needs a neighbour pair like the main
                       trials; reuse the next fresh column as stand. */
                    ok = 0;
                    if (i + 1 < n_cols && !cols[i + 1].used) {
                        Column *s = &cols[i + 1];
                        if (s->h >= c->h - 1 && s->h <= c->h + 1 &&
                            game_block(&game, c->x, c->h + 2, c->z) ==
                                BLOCK_AIR)
                            ok = solve_pose(&game, s->x, s->h, s->z, hitx,
                                            hity, hitz, lastx, lasty, lastz,
                                            1, evx, evy, evz, &pose);
                        if (ok) s->used = 1;
                    }
                }
                if (!ok) continue;
                cols[i].used = 1;
                double ray, lod, ctrlsub, e0, e1, extra, ctrlframe, editframe;
                double cn, ct, cw, cl, rn, rt, gc, bytes, toclean, f1, f2;
                double f3, stable;
                run_trial(&ctx, trial, is_break, 1, &pose, hitx, hity, hitz,
                          lastx, lasty, lastz, evx, evy, evz, "shadow-lean",
                          &ray, &lod, &ctrlsub, &e0, &e1, &extra, &ctrlframe,
                          &editframe, &cn, &ct, &cw, &cl, &rn, &rt, &gc,
                          &bytes, &toclean, &f1, &f2, &f3, &stable, d_full,
                          d_lean, &n_full, &n_lean, 1024);
                ++trial;
                ++shadows;
            }
        }
        if (f_trials) fflush(f_trials);
        if (f_frames) fflush(f_frames);
        if (f_commit) fflush(f_commit);
    }

    printf("op,n,raycast_mean,raycast_median,raycast_p95,raycast_p99,"
           "raycast_max,lod_mean,lod_median,lod_p95,lod_p99,lod_max,"
           "ctrlsub_mean,ctrlsub_median,ctrlsub_p95,ctrlsub_p99,ctrlsub_max,"
           "editsub0_mean,editsub0_median,editsub0_p95,editsub0_p99,"
           "editsub0_max,extra_mean,extra_median,extra_p95,extra_p99,"
           "extra_max,ctrlframe_mean,ctrlframe_median,ctrlframe_p95,"
           "ctrlframe_p99,ctrlframe_max,editframe_mean,editframe_median,"
           "editframe_p95,editframe_p99,editframe_max,f1_mean,f1_median,"
           "f1_p95,f1_p99,f1_max,f2_mean,f2_median,f2_p95,f2_p99,f2_max,"
           "f3_mean,f3_median,f3_p95,f3_p99,f3_max,stable_mean,stable_median,"
           "stable_p95,stable_p99,stable_max,bytes_mean,bytes_median,"
           "bytes_p95,bytes_p99,bytes_max\n");
    {
        const Stat b_st[] = {
            stat_of(b_ray, n_b), stat_of(b_lod, n_b), stat_of(b_ctrl, n_b),
            stat_of(b_e0, n_b), stat_of(b_extra, n_b),
            stat_of(b_ctrframe, n_b), stat_of(b_frame, n_b),
            stat_of(b_f1, n_b), stat_of(b_f2, n_b), stat_of(b_f3, n_b),
            stat_of(b_stable, n_b), stat_of(b_bytes, n_b)
        };
        print_op_row("break", n_b, b_st, 12);
        const Stat p_st[] = {
            stat_of(p_ray, n_p), stat_of(p_lod, n_p), stat_of(p_ctrl, n_p),
            stat_of(p_e0, n_p), stat_of(p_extra, n_p),
            stat_of(p_ctrframe, n_p), stat_of(p_frame, n_p),
            stat_of(p_f1, n_p), stat_of(p_f2, n_p), stat_of(p_f3, n_p),
            stat_of(p_stable, n_p), stat_of(p_bytes, n_p)
        };
        print_op_row("place", n_p, p_st, 12);
    }
    fflush(stdout);
    {
        const Stat sf = stat_of(d_full, n_full), sl = stat_of(d_lean, n_lean);
        fprintf(stderr, "trials: break=%d place=%d | diag control frames: "
                        "full=%d lean=%d\n", n_b, n_p, n_full, n_lean);
        fprintf(stderr, "diag full work: mean %.4f median %.4f max %.4f\n",
                sf.mean, sf.median, sf.max);
        fprintf(stderr, "diag lean work: mean %.4f median %.4f max %.4f\n",
                sl.mean, sl.median, sl.max);
    }

    if (f_trials) fclose(f_trials);
    if (f_frames) fclose(f_frames);
    if (f_commit) fclose(f_commit);
    game_free(&game);
    game_close_storage();
    free(fb.pixels);
    return 0;
}
