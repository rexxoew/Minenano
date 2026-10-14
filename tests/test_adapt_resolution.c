/* Controller tests for the shared RENDER SIZE: AUTO policy.
 *
 * Drives src/game/adapt_resolution.h with controlled render-time samples --
 * never waits for a specific machine to be slow -- and proves the diagnostic
 * battery reuses the same policy the playable build ships:
 *   - the ladder, thresholds, hysteresis, interval and budget scaling match
 *     the documented shipping values;
 *   - sustained high cost steps down one rung per interval, stabilises, and
 *     sustained low cost steps back up;
 *   - the controller does not oscillate (one step per interval max, holds
 *     inside hysteresis);
 *   - resolution changes never touch game logic (only the renderer size).
 *
 * Build (mirrors tests/run.ps1 fast gate):
 *   zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -I src/game \
 *     tests/test_adapt_resolution.c -o build/tests/test_adapt_resolution.exe
 */

#include <stdio.h>
#include <string.h>

#include "adapt_resolution.h"

static int failures = 0;
static int checks = 0;

static double up_default(void) { return ADAPT_UP_SECONDS; }
static double down_default(void) { return ADAPT_DOWN_SECONDS; }

static void expect(int condition, const char *what) {
    ++checks;
    if (condition) {
        (void)printf("  ok   %s\n", what);
    } else {
        ++failures;
        (void)printf("  FAIL %s\n", what);
    }
}

/* Feeds `frames` samples of `seconds` each through the controller; returns
   the number of steps taken and leaves the last decision in the out params. */
static int feed(AdaptState *adapt, int frames, double seconds, double up,
                double down, int *old_size, int *new_size, double *avg_ms,
                const char **reason) {
    int steps = 0;
    for (int i = 0; i < frames; ++i) {
        int o = 0, n = 0;
        double avg = 0.0;
        const char *r = NULL;
        if (adapt_update(adapt, seconds, up, down, &o, &n, &avg, &r))
            ++steps;
        if (old_size) *old_size = o;
        if (new_size) *new_size = n;
        if (avg_ms) *avg_ms = avg;
        if (reason) *reason = r;
    }
    return steps;
}

int main(void) {
    (void)printf("adapt_resolution controller gate\n");

    /* 1. Documented policy values. */
    expect(ADAPT_STEPS == 6, "ladder has 6 rungs");
    expect(adapt_ladder_size(0) == 240, "rung 0 is 240");
    expect(adapt_ladder_size(1) == 200, "rung 1 is 200");
    expect(adapt_ladder_size(2) == 176, "rung 2 is 176");
    expect(adapt_ladder_size(3) == 160, "rung 3 is 160");
    expect(adapt_ladder_size(4) == 144, "rung 4 is 144");
    expect(adapt_ladder_size(5) == 120, "rung 5 is 120");
    expect(ADAPT_INTERVAL == 30, "evaluation interval is 30 frames");
    expect(ADAPT_UP_SECONDS > 0.031 && ADAPT_UP_SECONDS < 0.033,
           "up threshold is 32 ms");
    expect(ADAPT_DOWN_SECONDS > 0.016 && ADAPT_DOWN_SECONDS < 0.018,
           "down threshold is 17 ms");

    /* 2. Budget scaling: 30 FPS keeps thresholds, 60 FPS halves them,
       uncapped keeps the 30 FPS reference. */
    {
        const double up30 = adapt_up_for_budget(1.0 / 30.0);
        const double down30 = adapt_down_for_budget(1.0 / 30.0);
        const double up60 = adapt_up_for_budget(1.0 / 60.0);
        const double down60 = adapt_down_for_budget(1.0 / 60.0);
        const double up_free = adapt_up_for_budget(0.0);
        expect(up30 > 0.031 && up30 < 0.033, "30 FPS up stays 32 ms");
        expect(down30 > 0.016 && down30 < 0.018, "30 FPS down stays 17 ms");
        expect(up60 > 0.015 && up60 < 0.017, "60 FPS up scales to ~16 ms");
        expect(down60 > 0.008 && down60 < 0.009, "60 FPS down scales to ~8.5 ms");
        expect(up_free > 0.031 && up_free < 0.033,
               "uncapped keeps the 30 FPS reference");
    }

    /* 3. Init maps the live width onto the ladder (240 boot default). */
    {
        AdaptState adapt;
        adapt_init(&adapt, 240);
        expect(adapt.index == 0, "240 starts at rung 0");
        adapt_init(&adapt, 200);
        expect(adapt.index == 1, "200 starts at rung 1");
        adapt_init(&adapt, 999);
        expect(adapt.index == 0, "oversize clamps to rung 0");
        adapt_init(&adapt, 100);
        expect(adapt.index == 5, "undersize clamps to rung 5");
    }

    /* 4. Sustained high cost steps down one rung per interval. */
    {
        AdaptState adapt;
        const double up = ADAPT_UP_SECONDS, down = ADAPT_DOWN_SECONDS;
        adapt_init(&adapt, 240);
        /* 29 frames: still accumulating, no step. */
        expect(feed(&adapt, 29, 0.250, up, down, NULL, NULL, NULL, NULL) == 0,
               "no step before the 30-frame evaluation");
        /* 30th frame evaluates the 250 ms average and steps 240 -> 200. */
        {
            int o = 0, n = 0;
            double avg = 0.0;
            const char *reason = NULL;
            const int stepped =
                adapt_update(&adapt, 0.250, up, down, &o, &n, &avg, &reason);
            expect(stepped == 1, "30th slow frame steps the ladder");
            expect(o == 240 && n == 200, "first down-step is 240 -> 200");
            expect(reason && strcmp(reason, "avg>up") == 0,
                   "down-step reason is avg>up");
            expect(avg > 249.0 && avg < 251.0, "reported average is ~250 ms");
        }
        /* Two more slow intervals walk down exactly one rung each. */
        expect(feed(&adapt, 30, 0.250, up, down, NULL, NULL, NULL, NULL) == 1,
               "second slow interval steps exactly once");
        expect(adapt_ladder_size(adapt.index) == 176,
               "second down-step lands on 176");
        expect(feed(&adapt, 30, 0.250, up, down, NULL, NULL, NULL, NULL) == 1,
               "third slow interval steps exactly once");
        expect(adapt_ladder_size(adapt.index) == 160,
               "third down-step lands on 160");
    }

    /* 5. Hold inside hysteresis: no oscillation. */
    {
        AdaptState adapt;
        const double up = ADAPT_UP_SECONDS, down = ADAPT_DOWN_SECONDS;
        adapt_init(&adapt, 200);
        /* 24 ms sits between 17 ms and 32 ms: three full intervals hold. */
        expect(feed(&adapt, 90, 0.024, up, down, NULL, NULL, NULL, NULL) == 0,
               "mid-hysteresis cost never steps (no oscillation)");
        expect(adapt_ladder_size(adapt.index) == 200, "still on 200");
    }

    /* 6. Sustained low cost steps back up one rung per interval. */
    {
        AdaptState adapt;
        const double up = ADAPT_UP_SECONDS, down = ADAPT_DOWN_SECONDS;
        adapt_init(&adapt, 240);
        (void)feed(&adapt, 60, 0.250, up, down, NULL, NULL, NULL, NULL);
        expect(adapt_ladder_size(adapt.index) == 176,
               "precondition: two slow intervals reach 176");
        expect(feed(&adapt, 30, 0.005, up, down, NULL, NULL, NULL, NULL) == 1,
               "fast interval steps exactly once upward");
        expect(adapt_ladder_size(adapt.index) == 200,
               "up-step returns 176 -> 200");
        {
            int o = 0, n = 0;
            double avg = 0.0;
            const char *reason = NULL;
            AdaptState probe;
            adapt_init(&probe, 200);
            /* Prime 29 fast frames, then evaluate on the 30th. */
            (void)feed(&probe, 29, 0.005, up, down, NULL, NULL, NULL, NULL);
            expect(adapt_update(&probe, 0.005, up, down, &o, &n, &avg,
                                &reason) == 1,
                   "fast average steps up");
            expect(reason && strcmp(reason, "avg<down") == 0,
                   "up-step reason is avg<down");
        }
    }

    /* 7. Clamp at both ends: no wrap, no overrun. */
    {
        AdaptState adapt;
        const double up = ADAPT_UP_SECONDS, down = ADAPT_DOWN_SECONDS;
        adapt_init(&adapt, 120);
        (void)feed(&adapt, 90, 0.500, up, down, NULL, NULL, NULL, NULL);
        expect(adapt_ladder_size(adapt.index) == 120,
               "bottom rung clamps under sustained load");
        adapt_init(&adapt, 240);
        (void)feed(&adapt, 90, 0.001, up, down, NULL, NULL, NULL, NULL);
        expect(adapt_ladder_size(adapt.index) == 240,
               "top rung clamps under sustained headroom");
    }

    /* 8. Resync follows the live width (coming back from a fixed size). */
    {
        AdaptState adapt;
        adapt_init(&adapt, 240);
        (void)feed(&adapt, 30, 0.250, up_default(), down_default(), NULL,
                   NULL, NULL, NULL);
        adapt_resync(&adapt, 160);
        expect(adapt_ladder_size(adapt.index) == 160,
               "resync adopts the live 160 instead of snapping");
    }

    /* 9. Representativeness gate: loading screens and menus never feed the
       average (run_0002's 120->240 sawtooth across save/load windows). UI
       panes still count — the world raycasts behind them. */
    {
        expect(adapt_frame_representative(1, 1, 0) == 1,
               "ready gameplay is representative");
        expect(adapt_frame_representative(1, 0, 0) == 0,
               "streaming window (loading screen) is not representative");
        expect(adapt_frame_representative(0, 0, 0) == 0,
                "no world is not representative");
        expect(adapt_frame_representative(1, 1, 1) == 0,
                "startup menu is not representative");
        expect(adapt_frame_representative(0, 1, 0) == 0,
                "ready flag without a world is not representative");
    }

    /* 10. Cycle-2 experimental sub-120 ladder: same controller, longer table.
       Shipping adapt_update is untouched (proved by sections 1-8 above); the
       harness drives adapt_update_on_ladder with the 9-rung table. */
    {
        expect(ADAPT_EXPERIMENTAL_STEPS == 9, "experimental table has 9 rungs");
        expect(adapt_experimental_ladder_size(5) == 120, "rung 5 stays 120");
        expect(adapt_experimental_ladder_size(6) == 96, "rung 6 is 96");
        expect(adapt_experimental_ladder_size(7) == 88, "rung 7 is 88");
        expect(adapt_experimental_ladder_size(8) == 80, "rung 8 is 80");
        expect(adapt_experimental_index_for_width(120) == 5,
               "120 maps to rung 5");
        expect(adapt_experimental_index_for_width(80) == 8,
               "80 maps to rung 8");
        expect(adapt_experimental_index_for_width(70) == 8,
               "below-floor clamps to rung 8");
        {
            /* Heavy scene: 68 ms every frame must walk 120 -> 80 one rung
               per 30-frame window and then hold (no oscillation). */
            AdaptState adapt;
            const double up = ADAPT_UP_SECONDS, down = ADAPT_DOWN_SECONDS;
            memset(&adapt, 0, sizeof(adapt));
            adapt.index = 5;
            int holds = 0;
            for (int w = 0; w < 4; ++w) {
                int o = 0, n = 0;
                double avg = 0.0;
                const char *reason = NULL;
                int stepped = 0;
                for (int i = 0; i < 30; ++i)
                    stepped = adapt_update_on_ladder(
                        &adapt, 0.068, up, down, &o, &n, &avg, &reason,
                        adapt_experimental_ladder, ADAPT_EXPERIMENTAL_STEPS);
                if (w < 3) {
                    expect(stepped == 1, "heavy window steps down one rung");
                    expect(n == o - (o == 120 ? 24
                                     : o == 96   ? 8
                                                 : 8),
                           "down-step follows the experimental table");
                } else {
                    expect(stepped == 0, "80 holds under sustained load");
                }
                (void)holds;
            }
            expect(adapt_experimental_ladder_size(adapt.index) == 80,
                   "three heavy windows reach 80");
            /* Light scene at 80 (10 ms) climbs back exactly one rung. */
            {
                int o = 0, n = 0;
                double avg = 0.0;
                const char *reason = NULL;
                int stepped = 0;
                for (int i = 0; i < 30; ++i)
                    stepped = adapt_update_on_ladder(
                        &adapt, 0.010, up, down, &o, &n, &avg, &reason,
                        adapt_experimental_ladder, ADAPT_EXPERIMENTAL_STEPS);
                expect(stepped == 1 && n == 88,
                       "light window climbs 80 -> 88");
            }
            /* Bottom clamp: sustained load at 80 never wraps. */
            {
                int o = 0, n = 0;
                double avg = 0.0;
                const char *reason = NULL;
                adapt.index = 8;
                adapt.total = 0.0;
                adapt.samples = 0;
                int stepped = 0;
                for (int i = 0; i < 30; ++i)
                    stepped = adapt_update_on_ladder(
                        &adapt, 0.500, up, down, &o, &n, &avg, &reason,
                        adapt_experimental_ladder, ADAPT_EXPERIMENTAL_STEPS);
                expect(stepped == 0 &&
                           adapt_experimental_ladder_size(adapt.index) == 80,
                       "rung 8 clamps under sustained load");
            }
        }
    }

    (void)printf("\n%d checks, %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
