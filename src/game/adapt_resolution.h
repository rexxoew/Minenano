#ifndef MINENANO_ADAPT_RESOLUTION_H
#define MINENANO_ADAPT_RESOLUTION_H

/* Shared adaptive-resolution policy for RENDER SIZE: AUTO.
 *
 * Single source of truth for the ladder, the thresholds, the evaluation
 * interval and the frame-budget scaling. Both the interactive loop
 * (src/main.c) and the autonomous diagnostics battery
 * (src/game/autodebug.c) include this header and call the same inline
 * helpers, so the diagnostic run measures the same AUTO behaviour the
 * player approved instead of a second independent copy that could drift.
 *
 * Policy (unchanged from the shipping build):
 *   ladder    240 / 200 / 176 / 160 / 144 / 120 (sharpest to lightest)
 *   interval  average over ADAPT_INTERVAL frames
 *   step down one rung when average render > up_seconds
 *   step up   one rung when average render < down_seconds
 *   thresholds scale with the active frame budget so 60 FPS keeps the same
 *   hysteresis shape against its shorter budget; uncapped keeps the 30 FPS
 *   reference so AUTO does not thrash upward.
 */

#ifdef __cplusplus
extern "C" {
#endif

#define ADAPT_UP_SECONDS 0.032
#define ADAPT_DOWN_SECONDS 0.017
#define ADAPT_INTERVAL 30
#define ADAPT_REFERENCE_FPS (1.0 / 30.0)
#define ADAPT_STEPS 6

static const int adapt_ladder[ADAPT_STEPS] = {240, 200, 176, 160, 144, 120};

/* Cross-frame state for the RENDER_AUTO ladder. `index` walks adapt_ladder;
   `total`/`samples` average the render cost over ADAPT_INTERVAL frames. */
typedef struct {
    int index;
    double total;
    int samples;
} AdaptState;

/* Pixel size for a ladder rung (clamped to the table). */
static inline int adapt_ladder_size(int index) {
    if (index < 0) index = 0;
    if (index >= ADAPT_STEPS) index = ADAPT_STEPS - 1;
    return adapt_ladder[index];
}

/* Ladder rung for an observed internal width. Picks the first rung at or
   below the width so an out-of-ladder size (e.g. a fixed 240 boot default)
   maps onto the ladder instead of snapping. */
static inline int adapt_index_for_width(int width) {
    int index = 0;
    while (index < ADAPT_STEPS - 1 && adapt_ladder[index] > width) ++index;
    while (index > 0 && adapt_ladder[index] < width) --index;
    return index;
}

/* Initialise from the currently active internal width. */
static inline void adapt_init(AdaptState *adapt, int current_width) {
    if (!adapt) return;
    adapt->index = adapt_index_for_width(current_width);
    adapt->total = 0.0;
    adapt->samples = 0;
}

/* Re-sync after a fixed size was active: AUTO adapts from the live width
   instead of snapping back to the stored rung. */
static inline void adapt_resync(AdaptState *adapt, int current_width) {
    if (!adapt) return;
    adapt->index = adapt_index_for_width(current_width);
}

/* Budget scaling: 30 FPS keeps the 32/17 ms thresholds, 60 FPS scales the
   same hysteresis to its shorter budget, uncapped keeps the 30 FPS
   reference. */
static inline double adapt_budget_scale(double frame_budget) {
    return frame_budget > 0.0 ? frame_budget / ADAPT_REFERENCE_FPS : 1.0;
}

static inline double adapt_up_for_budget(double frame_budget) {
    return ADAPT_UP_SECONDS * adapt_budget_scale(frame_budget);
}

static inline double adapt_down_for_budget(double frame_budget) {
    return ADAPT_DOWN_SECONDS * adapt_budget_scale(frame_budget);
}

/* Feed one frame's render cost. Returns 1 when the ladder stepped, 0
 * otherwise. On an evaluation frame (every ADAPT_INTERVAL samples) the
 * out parameters always describe the decision:
 *   old_size/new_size are the ladder sizes before/after,
 *   average_ms is the interval mean in milliseconds,
 *   reason is one of "avg>up" (stepped down one rung = fewer pixels),
 *   "avg<down" (stepped up one rung), or "hold" (inside hysteresis).
 * On non-evaluation frames returns 0 with reason "accumulating".
 * The caller owns applying the size (voxel_renderer_set_size); this
 * helper never touches the renderer so host unit tests can drive it with
 * controlled samples and the device loop can log before/after timings. *//* Whether this frame's render cost is representative gameplay the AUTO
 * controller may learn from. Frames outside gameplay — no world yet, the
 * window still streaming (the renderer shows its cheap loading screen, not
 * the raycaster), or the startup menu — must neither feed the 30-frame
 * average nor dilute it: the caller freezes the accumulator while suspended
 * and resets it on resume, so the first window after a load contains only
 * real scene samples. Pure predicate over caller-provided flags (no game or
 * renderer dependency) so host unit tests can exhaust it without a device.
 * Deliberately NOT gated on open UI panes (inventory/crafting/chest): the
 * world still raycasts behind them, so their cost is representative menu
 * gameplay, not a transient. Thresholds, ladder and policy are untouched. */
static inline int adapt_frame_representative(int has_world, int world_ready,
                                             int main_menu) {
    if (main_menu) return 0;
    if (!has_world) return 0;
    if (!world_ready) return 0;
    return 1;
}

/* Pixel size for a rung of an explicit ladder table (clamped). */
static inline int ladder_size_on(int index, const int *ladder, int steps) {
    if (!ladder || steps <= 0) return 0;
    if (index < 0) index = 0;
    if (index >= steps) index = steps - 1;
    return ladder[index];
}

static inline int adapt_update_on_ladder(AdaptState *adapt,
                                           double render_seconds,
                                           double up_seconds,
                                           double down_seconds,
                                           int *old_size, int *new_size,
                                           double *average_ms,
                                           const char **reason,
                                           const int *ladder, int steps) {
    static const char k_acc[] = "accumulating";
    static const char k_up[] = "avg>up";
    static const char k_down[] = "avg<down";
    static const char k_hold[] = "hold";
    const int top = (steps > 0) ? steps - 1 : 0;
    if (old_size) *old_size = adapt ? ladder_size_on(adapt->index, ladder,
                                                     steps) : 0;
    if (new_size) *new_size = old_size ? *old_size : 0;
    if (average_ms) *average_ms = 0.0;
    if (reason) *reason = k_acc;
    if (!adapt || !ladder || steps <= 0) return 0;
    if (adapt->index < 0) adapt->index = 0;
    if (adapt->index > top) adapt->index = top;
    adapt->total += render_seconds;
    ++adapt->samples;
    if (adapt->samples < ADAPT_INTERVAL) return 0;
    {
        const double average = adapt->total / (double)adapt->samples;
        const int before = ladder_size_on(adapt->index, ladder, steps);
        int stepped = 0;
        if (average > up_seconds && adapt->index < top) {
            ++adapt->index;
            stepped = 1;
            if (reason) *reason = k_up;
        } else if (average < down_seconds && adapt->index > 0) {
            --adapt->index;
            stepped = 1;
            if (reason) *reason = k_down;
        } else {
            if (reason) *reason = k_hold;
        }
        if (old_size) *old_size = before;
        if (new_size) *new_size = ladder_size_on(adapt->index, ladder, steps);
        if (average_ms) *average_ms = average * 1000.0;
        adapt->total = 0.0;
        adapt->samples = 0;
        return stepped;
    }
}

static inline int adapt_update(AdaptState *adapt, double render_seconds,
                               double up_seconds, double down_seconds,
                               int *old_size, int *new_size,
                               double *average_ms, const char **reason) {
    return adapt_update_on_ladder(adapt, render_seconds, up_seconds,
                                  down_seconds, old_size, new_size,
                                  average_ms, reason, adapt_ladder,
                                  ADAPT_STEPS);
}

/* Experimental sub-120 rungs (Cycle 2, harness-only, default OFF).
 *
 * The shipping ladder above is untouched: `adapt_update` still drives exactly
 * the six rungs, so the playable build and the diagnostics battery behave as
 * before. The harness (`tests/res_scale_ab.c`) drives the SAME controller
 * (`adapt_update_on_ladder`) with this table to measure 96/88/80 without
 * duplicating the policy. 80 is an exact 3x integer scale to the 240 panel
 * (like 120 is an exact 2x); 96 (2.5x) and 88 (2.727x) are not, which the
 * visual comparison must weigh. Nothing below the shipping floor is adopted
 * by this header: adoption needs the A/B plus a product decision. */
#define ADAPT_EXPERIMENTAL_STEPS 9

static const int adapt_experimental_ladder[ADAPT_EXPERIMENTAL_STEPS] = {
    240, 200, 176, 160, 144, 120, 96, 88, 80
};

static inline int adapt_experimental_ladder_size(int index) {
    return ladder_size_on(index, adapt_experimental_ladder,
                           ADAPT_EXPERIMENTAL_STEPS);
}

static inline int adapt_experimental_index_for_width(int width) {
    int index = 0;
    while (index < ADAPT_EXPERIMENTAL_STEPS - 1 &&
           adapt_experimental_ladder[index] > width)
        ++index;
    while (index > 0 && adapt_experimental_ladder[index] < width) --index;
    return index;
}

#ifdef __cplusplus
}
#endif

#endif
