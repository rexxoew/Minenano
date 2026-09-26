#ifndef MINENANO_CALIB_H
#define MINENANO_CALIB_H

/* Minenano runtime self-calibration.
 *
 * The RG Nano has no shell, so the only way to learn how expensive a primitive
 * actually is on the Cortex-A7 is to measure it inside the game. This module
 * runs a fixed list of microbenchmarks on the device, in a fixed order, for a
 * fixed wall-clock budget each, and writes the results to `nano_profile.txt`
 * as **device nanoseconds per unit of work** — not as ratios, and never as
 * host numbers relabelled.
 *
 * What that buys: `tests/automated_benchmark.c --target=nano` multiplies the
 * work counters of a host run (cells, texels, pixels, rays) by those measured
 * device costs. The result is a CALIBRATED MODEL. It is not a cycle-accurate
 * simulation, it does not reproduce the V3s memory system, and it does not
 * replace a device measurement — the screen measures the device, the model
 * only extrapolates from it. `docs/NANO_PERFORMANCE_PROFILE.md` keeps the two
 * separate on purpose.
 *
 * Neither this header nor calib.c is linked into anything that does not run
 * the calibration: the frame loop in main.c owns the state machine, and
 * game.c only sets a flag. That keeps the renderer's correctness suites free
 * of it. */

#include <stdint.h>

/* Forward declarations rather than includes: this header is pulled in by
   game.h, and game.h is compiled by every test in the suite. Including
   fbdev.h here would put `-I include` on all of them for a pointer. */
struct Game;
struct Fbdev;

/* Stages, in the order the screen runs them. The first four need nothing but
   the CPU; the rest measure the renderer and are reported as unavailable when
   the world or the atlas they need is not there. */
enum {
    CALIB_INT_MATH = 0,      /* integer chain */
    CALIB_FLOAT_MATH,        /* float chain, the shape of a DDA step */
    CALIB_MEMCPY,            /* byte copy */
    CALIB_MEM_SCAN,          /* byte sum */
    CALIB_PURE_COUNT,
    /* Renderer stages, mirroring voxel_renderer.h's VOXEL_CALIB_* order. The
       assert in calib.c is what keeps the two lists the same length. */
    CALIB_PIXEL = CALIB_PURE_COUNT,
    CALIB_SHADE,
    CALIB_TEXTURE,
    CALIB_WORLD_LOOKUP,
    CALIB_LOD_PROBE,
    CALIB_DDA,
    CALIB_CAST,
    CALIB_SECTION_SKIP,
    CALIB_ENTRY_TEST,  /* one section-entry vertical interval test */
    CALIB_WATER_BLEND, /* one water back-surface blend */
    CALIB_FRAME_LOD0,
    CALIB_FRAME_LOD1,
    CALIB_STAGE_COUNT
};
#define CALIB_RENDERER_STAGES (CALIB_STAGE_COUNT - CALIB_PURE_COUNT)

/* Longest save-directory path the profile writer will build. */
#define CALIB_PATH_LIMIT 512

/* Default wall-clock budget per stage. Long enough that one scheduling hiccup
   cannot dominate, short enough that the whole run is about ten seconds on the
   device. */
#define CALIB_STAGE_TARGET_NS_DEFAULT 400000000ull

/* Small deterministic index mix, shared by the calibration stages. It is what
   turns a counter into a scattered-but-repeatable index without a division,
   which matters on a CPU with no integer divide instruction to spare. */
static inline uint32_t calib_mix32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

/* One measured stage. `unavailable` means the stage could not run here (no
   world, no atlas, no LOD cache) — reported as such rather than as a zero,
   because a zero would silently become a free primitive in the model. */
typedef struct {
    uint64_t units;
    uint64_t ns;
    uint8_t done;
    uint8_t unavailable;
    /* Carried in the struct rather than looked up, so the panel can be drawn
       by the renderer without linking this module. */
    const char *name;
    const char *unit;
} CalibStage;

typedef struct {
    uint8_t active;          /* the calibration owns the frame */
    uint8_t finished;
    uint8_t aborted;         /* the player left before it finished */
    uint8_t wrote_profile;
    uint8_t stage;           /* in progress; CALIB_STAGE_COUNT when finished */
    uint32_t seed;           /* fixed at begin, so the work is reproducible */
    int frame_width, frame_height;  /* resolution the frame stages ran at */
    CalibStage stages[CALIB_STAGE_COUNT];
    double ns_per_unit[CALIB_STAGE_COUNT];
    /* Progress reporting, refreshed by calib_service. The panel reads these
       fields and nothing else from this module. */
    float progress;
    double elapsed_seconds;
    const char *profile_path;
    uint64_t stage_target_ns;
    /* The configuration the frame stages ran under. A frame time without it is
       uninterpretable: the same renderer at SHORT and at FAR differs by more
       than a factor of two on the device. */
    uint8_t render_dist;
    /* The concrete renderer configuration as well as the preset, so a
       comparison never rests on an enum's ordering, and so a harness that
       overrides the ray budget is recorded as having done so. */
    int render_steps;
    float render_fog;
    float render_lod_distance;
    uint8_t render_section_skip;
    float pose_x, pose_y, pose_z, pose_yaw, pose_pitch;
    /* Resident set size the frame loop last sampled, in KiB (0 when the
       platform cannot say). Written into the profile so the device's memory
       figure travels with its timings instead of being reconstructed from
       array sizes. */
    uint32_t resident_kib;
} Calib;

/* Nanoseconds per unit for a finished stage; 0 when it did not finish or could
   not run. */
double calib_ns_per_unit(const Calib *calib, int stage);
const char *calib_stage_name(int stage);
const char *calib_unit_name(int stage);
/* Key the stage is written under in the profile, e.g. "texture_ns". */
const char *calib_stage_key(int stage);
/* 0..1 across the whole run, for the progress bar. */
float calib_progress(const Calib *calib);
/* Seconds of wall clock the run has spent so far, for the panel. */
double calib_elapsed_seconds(const Calib *calib);

void calib_begin(Calib *calib, uint32_t seed);
/* Overrides the per-stage budget. Exists so a test can run the whole list in a
   fraction of a second; the game never calls it, and the profile records the
   budget it was measured with. */
void calib_set_stage_target(Calib *calib, uint64_t ns);
/* Runs work until `budget_ns` of this frame is spent or the run finishes.
   Called once per frame by the frame loop, which is what keeps the screen
   redrawing while a stage is being measured. */
void calib_service(Calib *calib, struct Game *game, struct Fbdev *fb,
                   uint64_t budget_ns);
/* Writes nano_profile.txt into the save directory. Returns 1 on success. */
int calib_write_profile(const Calib *calib);
/* Absolute path the profile is written to, for the panel and for docs. */
const char *calib_profile_path(void);

/* The single monotonic clock this module uses, in nanoseconds. */
uint64_t minenano_now_ns(void);

#endif
