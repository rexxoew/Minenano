#ifndef MINENANO_AUTODEBUG_H
#define MINENANO_AUTODEBUG_H

/* MineNano Auto Debug Version — the autonomous hardware-diagnostics build.
 *
 * This module is compiled into the diagnostic executable ONLY: every caller
 * sits behind `#ifdef MINENANO_AUTO_DEBUG`, and the shipping OPK is built with
 * the macro undefined (scripts/build-opk.sh vs scripts/build-opk-autodebug.sh).
 *
 * Two independent mechanisms, which is the point of the build:
 *
 *   1. TEST AUTOPILOT — a finite state machine that drives the *real* game by
 *      producing the same `held`/`pressed` input words the platform input layer
 *      produces, so every automated step runs through game_update, the real
 *      collision, the real streaming gate, the real inventory verbs and the
 *      real persistence. It never writes player coordinates, never marks a
 *      section ready and never disables the safety gate. The single non-input
 *      world write it is allowed is `ad_fixture_edit`, a registered checkpoint
 *      logged to events.csv with its coordinates.
 *
 *   2. EVIDENCE COLLECTOR — bounded incremental writers for REPORT.txt and the
 *      structured sidecars (summary.json, environment.json, scenarios.csv,
 *      frames.csv, streaming.csv, memory.csv, events.csv, traversals.csv,
 *      MANIFEST.txt, SUMMARY.txt, progress.txt) plus PNG screenshots taken from
 *      the renderer's own framebuffer. Nothing is held in RAM until the end:
 *      each scenario writes its row when it finishes and progress.txt is
 *      rewritten, so an interrupted run can still name its last scenario.
 *
 * Save-data safety: autodebug_prepare() creates a per-run sandbox and points
 * MINENANO_SAVE_DIR at it *before* the persistence layer resolves its
 * directory, and every scenario that precedes a destructive test re-checks that
 * the active directory is still inside the sandbox. When isolation cannot be
 * proven the engine refuses to write anything at all.
 */

#include "adapt_resolution.h"

#include <stddef.h>
#include <stdint.h>

#include "game.h"

/* fbdev.h is a platform header; the engine only needs a pointer to read the
   rendered pixels, so the type stays opaque here. */
struct Fbdev;

#define AUTODEBUG_NAMESPACE "MINENANO_AUTO_DEBUG"
/* Override used by the host test and by anyone who wants the artifacts on
   another partition. */
#define AUTODEBUG_DIR_ENV "MINENANO_AUTO_DEBUG_DIR"
/* Fixed, documented seed: one battery must be comparable to the next. */
#define AUTODEBUG_SEED 0x51ed2701u

#define AUTODEBUG_PATH 512
#define AUTODEBUG_NAME 48
#define AUTODEBUG_NOTE 160
#define AUTODEBUG_TAG 40
#define AUTODEBUG_SCENARIO_LIMIT 13
/* Bounded evidence: at 240x240 a stored-deflate PNG is ~173 KiB, so 24 scene
   shots plus 6 anomaly shots is ~5.2 MiB per run. The engine never captures
   per frame. See docs/AUTO_DEBUG_VERSION.md. */
#define AUTODEBUG_SHOT_SCENE_LIMIT 24
#define AUTODEBUG_SHOT_EVENT_LIMIT 6
/* Ceiling per scenario, and one capture per distinct tag (see
   ad_request_shot): without them a scenario that returns every frame spends the
   whole allowance on copies of one scene. Six fits the traversal scenario, which
   captures each of its six legs. */
#define AUTODEBUG_SHOTS_PER_SCENARIO 6
#define AUTODEBUG_SHOT_TAGS 8
/* Percentiles are ranked over a fixed ring, so they are exact as long as a
   scenario stays under the ring; every budget below does. */
#define AUTODEBUG_FRAME_RING 1024
#define AUTODEBUG_LEG_LIMIT 8
#define AUTODEBUG_WAIT_CLASSES 9

typedef enum {
    AUTODEBUG_PASS = 0,
    AUTODEBUG_FAIL,
    AUTODEBUG_WARNING,
    AUTODEBUG_NOT_VERIFIED,
    AUTODEBUG_NOT_IMPLEMENTED,
    AUTODEBUG_INCOMPLETE,
    AUTODEBUG_ABORTED,
    AUTODEBUG_RUNNING,
    AUTODEBUG_STATUS_COUNT
} AutoDebugStatus;

/* States in execution order. AD_CREATE_SANDBOX carries no scenario row: it is
   the world-creation step of scenario 01, kept separate because it is where the
   world's own game_new_world is invoked and must not be charged to the startup
   measurement. */
typedef enum {
    AUTODEBUG_OFF = 0,
    AD_PREFLIGHT,
    AD_CREATE_SANDBOX,
    AD_BOOT_BASELINE,
    AD_WORLD_GENERATION,
    AD_TRAVERSAL_TESTS,
    AD_REVISIT_TESTS,
    AD_STREAM_PRESSURE,
    AD_ENTITY_TESTS,
    AD_INVENTORY_TESTS,
    AD_STORAGE_TESTS,
    AD_COMBINED_LOAD,
    AD_SOAK_TESTS,
    AD_FINALIZE,
    AD_COMPLETE,
    AD_FAILED,
    AD_STATE_COUNT
} AutoDebugState;

/* Classified wait causes. Only causes the engine can point at evidence for are
   counted; a gate that works correctly is not a defect and is reported as
   SAFETY_GATE with its duration. */
enum {
    AD_WAIT_QUEUE_THROUGHPUT = 0,
    AD_WAIT_SAFETY_GATE,
    AD_WAIT_GENERATION,
    AD_WAIT_PUBLICATION,
    AD_WAIT_RELIGHT,
    AD_WAIT_LOD,
    AD_WAIT_STORAGE,
    AD_WAIT_RENDER,
    AD_WAIT_UNKNOWN
};

typedef struct {
    const char *id;          /* "00" .. "12" */
    const char *name;
    uint8_t state;           /* the state that owns this scenario */
    uint8_t status;
    uint32_t frames;
    uint32_t steps;          /* streaming units consumed */
    char note[AUTODEBUG_NOTE];
} AutoDebugScenario;

typedef struct {
    uint32_t frames;
    double mean_ms, p50_ms, p90_ms, p95_ms, p99_ms, max_ms;
    double sim_mean_ms, stream_mean_ms, render_mean_ms;
    uint32_t slow_frames;
    uint32_t holds, gate_blocks;
    uint32_t oldest_age_steps, queue_max;
    uint32_t steps, sections, publishes, relights, err_events;
    uint32_t req_ready_worst;
    double req_ready_mean;
    uint32_t resident_bytes, resident_bytes_peak;
    uint32_t rss_start_kib, rss_peak_kib, rss_end_kib;
    int mobs, items, mobs_max;
    int hp_min;
    /* Displacement between the end points, and the path actually walked: a lap
       that returns to its start has a small `walked` and a large `path`, so the
       two together are what says "it moved", and only `walked` can be compared
       across scenarios of different shapes. */
    double walked, path_blocks;
    uint32_t dirty_start, dirty_end;
    uint32_t waits[AUTODEBUG_WAIT_CLASSES];
    /* Effective internal resolution observed in this scenario (pixels, square).
       out_* is the physical/output framebuffer (normally 240x240); res_* is
       the renderer's internal size that AUTO steps along the shared ladder.
       Screenshots stay at output size; these fields say what was rendered. */
    int res_init, res_final, res_min, res_max;
    uint32_t res_changes;
} AutoDebugMetrics;

typedef struct {
    char id[AUTODEBUG_NAME];
    char base[AUTODEBUG_PATH];    /* persistent storage root */
    char run[AUTODEBUG_PATH];     /* <base>/MINENANO_AUTO_DEBUG/runs/<id> */
    char world[AUTODEBUG_PATH];   /* the isolated world/save directory */
    char shots[AUTODEBUG_PATH];
    char fixtures[AUTODEBUG_PATH];
} AutoDebugPaths;

struct AutoDebug {
    /* Resolved once by autodebug_prepare() and never re-derived: every writer
       builds its path from these, so an interrupted run cannot scatter files
       outside its run directory. */
    AutoDebugPaths path;

    uint8_t prepared;             /* sandbox established */
    uint8_t active;               /* state machine running */
    uint8_t finished;
    uint8_t failed;               /* hard abort: stop the battery */
    uint8_t capture;              /* framebuffer captures are possible */
    uint8_t banner;               /* on-panel progress strip is on */
    uint8_t anomaly_shot;         /* this scenario already took its slow-frame */
    /* Pending-capture contract: the request site snapshots the owning state,
       scenario row and device frame id. The filename, the SHOT event's state
       and the banner baked into the PNG all come from the snapshot — never
       from whatever state the machine has advanced to by capture time. */
    uint8_t shot_pending;
    uint8_t shot_banner;
    uint8_t shot_event;
    uint8_t shot_state;           /* autodebug state at request time */
    int16_t shot_scen;            /* scenario row at request time, or -1 */
    uint32_t shot_frame;          /* frame_id at request time */
    uint8_t shot_need;            /* AD_SHOT_NEED_* readiness predicate */
    uint16_t shot_wait;           /* frames left in the readiness window */
    uint8_t shot_phase_scoped;    /* miss as soon as ad->sub leaves shot_phase */
    uint8_t shot_phase;           /* ad->sub at arming, when scoped */
    uint8_t shot_predraw;         /* capture fb as-is: no draw precedes it */
    uint32_t shots_missed;        /* gated captures that timed out (honest
                                     absence: loading was never valid evidence) */
    uint32_t frame_id;            /* device frames through autodebug_frame */
    uint32_t rendered_frames;     /* device frames that drew (tick or not) */
    uint32_t ticked_frames;       /* device frames with >=1 tick */
    uint32_t nontick_rendered;    /* ... with no ad_tick that frame (preflight,
                                     create, transitions, finalize, waits) */
    uint8_t adapt_suspended;      /* AUTO frozen: transient, see adapt header */
    uint32_t adapt_suspended_frames;
    uint32_t adapt_resumes;
    uint32_t events_functional;   /* events before terminal SUMMARY+VALIDATION */
    uint8_t frame_accounted;      /* terminal frame pre-accounted itself */
    char abort_reason[AUTODEBUG_NOTE];

    uint8_t state;
    /* Step counters, one meaning each: `sub` selects the step inside the
       current state, `step` counts frames spent on that step, `leg_phase` is
       the leg runner's 0=steer / 1=walk / 2=done. `state_frames` counts frames
       in the state and is only a watchdog. */
    uint8_t sub;
    uint8_t leg_phase;
    uint8_t steer_state;          /* 0 idle, 1 calibrating, 2 turning */
    uint8_t steer_dir;            /* 0 = LOOK_LEFT, 1 = LOOK_RIGHT */

    uint64_t frame_prev_ns;       /* previous frame entry, for the interval */
    uint64_t render_pending_ns;   /* render cost accrued in the current frame */
    float last_x, last_z;         /* previous position, for path length */
    uint32_t seed;
    uint32_t frames_total;
    uint32_t state_frames;
    /* Frame ceiling of the current state, counted at the frame boundary rather
       than in ad_tick: a state that waits for the world (a READY window, a
       resident column) yields without ticking, and counting only ticks would
       let such a state spin forever with its budget unspent. This is the
       counter every `budget exhausted` verdict is measured against. */
    uint32_t state_watchdog;
    uint32_t frame_us;            /* measured interval for the current frame */
    uint32_t telemetry_resets;    /* counters that went backwards on a reload */
    uint32_t step;
    uint32_t event_seq;
    uint32_t events;              /* every logged event, including fixtures */
    uint32_t errors;              /* ERROR lines only: what "unexpected" means */
    uint32_t findings;            /* scenario-specific verdict bits */
    uint32_t shot_index, shots_scene, shots_event;
    uint32_t boot_frames;
    uint32_t ready_frames;        /* frames from world request to READY */
    uint64_t startup_ns;          /* create-world -> first ready window */
    double started_s, finished_s;

    float steer_ref;              /* yaw at the calibration frame */
    float leg_x0, leg_z0;
    uint32_t leg_holds0, leg_gate0;
    uint32_t leg_frames, leg_steer_frames;
    uint32_t leg_frontiers;       /* chunk-column boundaries crossed */
    int leg_last_cx, leg_last_cz;
    int marker_x, marker_y, marker_z;
    /* Entities end-of-leg round-trip stash: the verdict is computed from the
       post-load moment but the battery only finishes the scenario once the
       reloaded window streams back, so the numbers wait here across frames. */
    uint8_t stash_saved, stash_loaded;
    int stash_before, stash_after;

    AutoDebugMetrics metrics;
    uint32_t ring_us[AUTODEBUG_FRAME_RING];
    uint32_t ring_count;

    /* Scenario baseline, captured outside every timed region: the report's
       deltas come from these snapshots, never from an after-the-fact guess. */
    WorldTelemetry t_before;
    uint32_t holds_before, gate_before, dirty_before;
    float start_x, start_z;
    int hp_before;
    double scenario_start_s;

    AutoDebugScenario scenario[AUTODEBUG_SCENARIO_LIMIT];
    int scenario_count;
    AutoDebugMetrics records[AUTODEBUG_SCENARIO_LIMIT];
    float lap_p95[AUTODEBUG_LEG_LIMIT];
    uint32_t lap_rss[AUTODEBUG_LEG_LIMIT];
    uint32_t lap_holds[AUTODEBUG_LEG_LIMIT];

    /* Bounded "worst frames" table for frames.csv: context, not a trace. */
    uint32_t worst_us[8];
    uint32_t worst_frame[8];
    int worst_count;

    /* --- Resolution profile + adaptive tracking (shared policy) --------- */
    /* 0 = AUTO (default, adaptive ladder active the whole battery);
       1 = NATIVE_240 (fixed 240x240 stress profile, opt-in only). */
    uint8_t res_profile;
    uint8_t adapt_enabled;          /* 0 in NATIVE_240 or headless */
    AdaptState adapt;               /* the shared AUTO controller state */
    double adapt_up_s, adapt_down_s, frame_budget_s;
    int out_width, out_height;      /* physical/output framebuffer */
    int res_min_all, res_max_all;   /* internal min/max over the whole run */
    uint32_t res_changes_total;
    /* Frames spent at each ladder rung (index into adapt_ladder). */
    uint32_t res_frames[ADAPT_STEPS];
    /* Per-scenario live tracking (flushed into records[] at finish). */
    int res_scen_init, res_scen_min, res_scen_max;
    uint32_t res_scen_changes;
    double last_frame_ms;           /* frame interval before the current one */

    /* --- Event accounting: fixtures vs expected vs unexpected ------------ */
    uint32_t fixture_events;        /* FIXTURE kind in events.csv */
    uint32_t negative_total;        /* negative probes executed (storage) */
    uint32_t negative_expected;     /* ... that behaved as specified */

    /* --- Wall-clock quality -------------------------------------------- */
    uint8_t wall_trusted;           /* 0 when the device date disagrees */
    char wall_note[96];

    /* --- Consistency validation ---------------------------------------- */
    uint8_t validated;
    char validation_note[192];

    char shot_tag[AUTODEBUG_TAG];
    char shot_tags[AUTODEBUG_SHOT_TAGS][AUTODEBUG_TAG];
    int shot_tag_count;
    uint32_t shots_this_scenario;

    /* Evidence collectors, held open for the run and flushed at every scenario
       boundary; never written from inside a timed region. */
    void *report;
    void *scenarios_csv;
    void *frames_csv;
    void *streaming_csv;
    void *memory_csv;
    void *events_csv;
    void *traversals_csv;
    void *resolution_csv;
};

/* --- Lifecycle ---------------------------------------------------------- */

/* Discovers persistent storage, creates <base>/MINENANO_AUTO_DEBUG/runs/<id>/,
 * points MINENANO_SAVE_DIR at its world/ subdirectory, proves the isolation and
 * opens the collectors. Must be called before the persistence layer resolves
 * its directory (in practice before the first game_load_settings).
 * Returns 1 when the sandbox is ready, 0 when no persistent writable storage
 * could be proven — the caller then must NOT start the battery. */
int autodebug_prepare(struct AutoDebug *ad, const char *program_path);

/* Enters the state machine: takes the title screen out of the loop and arms
 * the scenario table. Returns 0 when the sandbox is missing. */
int autodebug_begin(struct AutoDebug *ad, Game *game);

/* One frame of the autonomous loop: run the current state (which produces its
 * own input words and runs the real update), draw, capture, account. Returns 1
 * when the battery is over (COMPLETE or FAILED). `fb` may be NULL in a headless
 * harness, in which case rendering and screenshots are skipped and the
 * capability is reported as NOT VERIFIED. */
int autodebug_frame(struct AutoDebug *ad, Game *game, struct Fbdev *fb,
                    float dt);

/* Writes the partial report when the launcher asks the process to stop, so an
 * interrupted run closes as INCOMPLETE instead of vanishing. */
void autodebug_abort_external(struct AutoDebug *ad, Game *game);

/* What the launcher-visible failure screen says when prepare() failed. */
const char *autodebug_failure_text(const struct AutoDebug *ad);

/* --- Queries used by the report, the panel strip and the host test ------ */

const char *autodebug_state_name(uint8_t state);
const char *autodebug_status_name(uint8_t status);
const char *autodebug_run_dir(const struct AutoDebug *ad);
const char *autodebug_world_dir(const struct AutoDebug *ad);
const char *autodebug_shot_dir(const struct AutoDebug *ad);
void autodebug_progress_text(const struct AutoDebug *ad, char *line1,
                             size_t line1_size, char *line2, size_t line2_size);
uint8_t autodebug_overall_status(const struct AutoDebug *ad);
/* Functional vs performance split: the functional status is the game
   correctness verdict (scenario PASS/FAIL, safety invariants); the
   performance status grades the frame-time tail against the documented
   250 ms anomaly threshold and never claims playability. */
uint8_t autodebug_functional_status(const struct AutoDebug *ad);
uint8_t autodebug_performance_status(const struct AutoDebug *ad);
const char *autodebug_res_profile_name(const struct AutoDebug *ad);

/* --- Sizing constants shared with the report and the host test ---------- */

/* Frame budgets per scenario: the step ceiling of the state machine, not a wall
   clock, so a slow device runs the same sequence and only takes longer. A
   scenario that exhausts its budget is FAILed with `reason=budget`, never left
   spinning. The budgets are frames, not seconds, because one frame advances the
   stream by a bounded number of sections whatever the machine: a window shift
   therefore costs a comparable number of frames on the host and on the RG Nano.
   They were sized from measured host runs with margin (the traversal, pressure
   and soak scenarios in docs/AUTO_DEBUG_VERSION.md), and a saturated budget is
   a real finding — the machine could not finish the sequence in the frames it
   was given — not a nuisance to be raised away. */
#define AUTODEBUG_BUDGET_PREFLIGHT 8u
#define AUTODEBUG_BUDGET_BOOT 9000u
#define AUTODEBUG_BUDGET_WORLDGEN 9000u
#define AUTODEBUG_BUDGET_TRAVERSAL 6000u
#define AUTODEBUG_BUDGET_REVISIT 1800u
#define AUTODEBUG_BUDGET_PRESSURE 4000u
/* Entities walks 600 measured frames plus steering, then re-streams the
   round-trip window before handing a READY world to inventory (the wait
   drains ~3 units/frame stationary; ~1200 covers walk + steer + ~90 wait
   with margin). */
#define AUTODEBUG_BUDGET_ENTITIES 1200u
#define AUTODEBUG_BUDGET_INVENTORY 600u
#define AUTODEBUG_BUDGET_STORAGE 9000u
#define AUTODEBUG_BUDGET_COMBINED 2500u
#define AUTODEBUG_BUDGET_SOAK 7200u
#define AUTODEBUG_BUDGET_FINALIZE 16u
/* A traversal leg is AUTODEBUG_LEG_FRAMES of walking plus AUTODEBUG_SETTLE_FRAMES
   of standing still, and the steering frames the closed loop needs on top. */
#define AUTODEBUG_LEG_FRAMES 240u
#define AUTODEBUG_SETTLE_FRAMES 30u
#define AUTODEBUG_STEER_FRAMES 300u
#define AUTODEBUG_SOAK_LAPS 3
/* A whole frame this slow is an anomaly worth one screenshot. */
#define AUTODEBUG_CRITICAL_MS 250.0
/* Gated-capture readiness windows, in device frames. Gameplay shots expect
   the world ready at once (the window only covers freak reload tails);
   UI shots (inventory/craft panes) are additionally phase-scoped: if the
   pane script moves on before the world is ready, the shot is recorded
   MISSED rather than capturing a loading screen as interface evidence. */
#define AUTODEBUG_SHOT_WAIT_GAMEPLAY 120u
#define AUTODEBUG_SHOT_WAIT_UI 60u
/* Readiness predicates for ad_request_shot_need. WORLD = streaming window
   ready (excludes the cheap loading screen); INVENTORY/CRAFT add the open
   pane and tab so the PNG shows the requested interface, not gameplay. */
enum {
    AD_SHOT_NEED_WORLD = 0,
    AD_SHOT_NEED_INVENTORY,
    AD_SHOT_NEED_CRAFT
};
/* Resolution profiles. AUTO is the default for the whole battery; NATIVE_240
   is the opt-in fixed-240 stress profile (env MINENANO_AUTO_DEBUG_RES). */
#define AUTODEBUG_RES_AUTO 0u
#define AUTODEBUG_RES_NATIVE_240 1u
#define AUTODEBUG_RES_ENV "MINENANO_AUTO_DEBUG_RES"
#define AUTODEBUG_RES_PROFILE_NATIVE_NAME "NATIVE_240"
#define AUTODEBUG_RES_PROFILE_AUTO_NAME "AUTO"

#endif
