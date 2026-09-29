/* L shoulder place/chord machine.
 *
 * The RG Nano cannot afford L as a pure modifier: every action would need a
 * two-button chord. The rule under test is that releasing L places the selected
 * block unless a chord partner was pressed *while L was down*, in which case
 * the press is the chord's modified action and the release adds nothing. The
 * decision is partner-driven, not time-based, so a real 250 ms shoulder tap
 * still places; and a partner already held when L goes down (the camera on
 * A/B/X/Y, the strafe on D-pad left/right) is NOT a chord — it must not swallow
 * the placement.
 *
 * Every case drives the real event parser and the real mapper, so what is
 * checked is the whole path from evdev codes to the game's input bits. */

#include "input_events.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "place/chord check failed at %s:%d: %s\n", \
                __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define FRAME_DT (1.0f / 60.0f)

static void event(RgNanoInputState *state, unsigned code, int value) {
    (void)rg_nano_input_event(state, 0, RG_EV_KEY, code, value);
}

/* One frame: optional key change, then the machine and the mapper. */
static void frame(RgNanoInputState *state, unsigned code, int value,
                  uint32_t *held, uint32_t *pressed) {
    rg_nano_input_begin_frame(state);
    if (code) event(state, code, value);
    rg_nano_input_map(state, FRAME_DT, held, pressed);
}

/* Holds L for `seconds` in whole frames. Reports whether any frame during the
   hold produced a placement (it must not) or brought the modifier up (a plain
   hold must not). No sleeps: the machine is fed frames. */
static void hold_l(RgNanoInputState *state, float seconds, uint32_t *saw_place,
                   int *saw_modifier) {
    uint32_t held = 0, pressed = 0;
    frame(state, RG_BTN_TL, 1, &held, &pressed);
    if (pressed & INPUT_PLACE) *saw_place = 1;
    if (held & INPUT_MODIFIER) *saw_modifier = 1;
    const int frames = (int)(seconds / FRAME_DT);
    for (int i = 0; i < frames; ++i) {
        frame(state, 0, 0, &held, &pressed);
        if (pressed & INPUT_PLACE) *saw_place = 1;
        if (held & INPUT_MODIFIER) *saw_modifier = 1;
    }
}

int main(void) {
    RgNanoInputState state;
    uint32_t held = 0, pressed = 0;

    /* --- A quick tap places exactly once and never opens the modifier ----- */
    {
        rg_nano_input_init(&state);
        frame(&state, RG_BTN_TL, 1, &held, &pressed);
        CHECK((held & INPUT_MODIFIER) == 0);
        CHECK((pressed & INPUT_PLACE) == 0);      /* not decided yet */
        CHECK(rg_nano_input_l_state(&state) == RG_L_PENDING_TAP);
        frame(&state, RG_BTN_TL, 0, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) != 0);      /* the place action */
        CHECK((held & INPUT_MODIFIER) == 0);
        CHECK(rg_nano_input_l_state(&state) == RG_L_IDLE);
        /* And nothing more on the following frames: one press, one action. */
        for (int i = 0; i < 5; ++i) {
            frame(&state, 0, 0, &held, &pressed);
            CHECK((pressed & INPUT_PLACE) == 0);
            CHECK((held & INPUT_MODIFIER) == 0);
        }
    }

    /* --- Down and up inside a single frame is still one tap -------------- */
    {
        rg_nano_input_init(&state);
        rg_nano_input_begin_frame(&state);
        event(&state, RG_BTN_TL, 1);
        event(&state, RG_BTN_TL, 0);
        rg_nano_input_map(&state, FRAME_DT, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) != 0);
        CHECK((held & INPUT_MODIFIER) == 0);
        CHECK(rg_nano_input_l_state(&state) == RG_L_IDLE);
    }

    /* --- A long hold with no partner still places and never becomes the
           modifier: holding L means "place", not "open a chord" ----------- */
    {
        rg_nano_input_init(&state);
        uint32_t saw_place = 0;
        int saw_modifier = 0;
        hold_l(&state, 0.6f, &saw_place, &saw_modifier);
        CHECK(saw_place == 0);                    /* nothing while down */
        CHECK(saw_modifier == 0);                 /* a plain hold is not the modifier */
        CHECK(rg_nano_input_l_state(&state) == RG_L_PENDING_TAP);
        frame(&state, RG_BTN_TL, 0, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) != 0);      /* the release places, once */
        CHECK(rg_nano_input_l_state(&state) == RG_L_IDLE);
        for (int i = 0; i < 5; ++i) {
            frame(&state, 0, 0, &held, &pressed);
            CHECK((pressed & INPUT_PLACE) == 0);
        }
    }

    /* --- A camera/strafe button already held is NOT a chord: tapping L still
           places, and that button keeps its unmodified meaning ------------- */
    {
        static const struct { unsigned code; uint32_t held_bit; } pre[] = {
            {RG_BTN_EAST, INPUT_LOOK_RIGHT},
            {RG_BTN_WEST, INPUT_LOOK_LEFT},
            {RG_BTN_DPAD_LEFT, INPUT_STRAFE_LEFT},
            {RG_BTN_DPAD_RIGHT, INPUT_STRAFE_RIGHT},
        };
        for (size_t i = 0; i < sizeof(pre) / sizeof(pre[0]); ++i) {
            rg_nano_input_init(&state);
            frame(&state, pre[i].code, 1, &held, &pressed);
            frame(&state, RG_BTN_TL, 1, &held, &pressed);
            /* While L is down and no partner was pressed, the held button is
               still its camera/strafe self, not a chord action. */
            CHECK((held & pre[i].held_bit) != 0);
            CHECK((held & INPUT_MODIFIER) == 0);
            CHECK(rg_nano_input_l_state(&state) == RG_L_PENDING_TAP);
            frame(&state, RG_BTN_TL, 0, &held, &pressed);
            CHECK((pressed & INPUT_PLACE) != 0);
            CHECK(rg_nano_input_l_state(&state) == RG_L_IDLE);
        }
    }

    /* --- A partner pressed while L is down is the chord: the modified action
           fires and the release adds nothing ----------------------------- */
    {
        rg_nano_input_init(&state);
        frame(&state, RG_BTN_TL, 1, &held, &pressed);
        for (int i = 0; i < 20; ++i) frame(&state, 0, 0, &held, &pressed);
        frame(&state, RG_BTN_NORTH, 1, &held, &pressed);   /* L + X places */
        CHECK(rg_nano_input_l_state(&state) == RG_L_CHORD);
        CHECK((held | pressed) & INPUT_PLACE);
        CHECK((held & INPUT_MODIFIER) != 0);
        frame(&state, RG_BTN_NORTH, 0, &held, &pressed);
        frame(&state, RG_BTN_TL, 0, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) == 0);      /* the release adds nothing */
        CHECK(rg_nano_input_l_state(&state) == RG_L_IDLE);
    }

    /* --- Every documented chord reaches its modified action, and none of
           the ones that are not place produce a placement ----------------- */
    {
        struct { unsigned code; uint32_t bit; } chords[] = {
            {RG_BTN_EAST, INPUT_JUMP},
            {RG_BTN_SOUTH, INPUT_SPRINT},
            {RG_BTN_WEST, INPUT_INVENTORY},
            {RG_BTN_DPAD_LEFT, INPUT_HOTBAR_PREV},
            {RG_BTN_DPAD_RIGHT, INPUT_HOTBAR_NEXT},
        };
        for (size_t i = 0; i < sizeof(chords) / sizeof(chords[0]); ++i) {
            rg_nano_input_init(&state);
            frame(&state, RG_BTN_TL, 1, &held, &pressed);
            frame(&state, chords[i].code, 1, &held, &pressed);
            const uint32_t bits = held | pressed;
            CHECK((bits & chords[i].bit) != 0);
            CHECK((bits & INPUT_PLACE) == 0);
            CHECK((held & INPUT_MODIFIER) != 0);
            CHECK(rg_nano_input_l_state(&state) == RG_L_CHORD);
            frame(&state, chords[i].code, 0, &held, &pressed);
            frame(&state, RG_BTN_TL, 0, &held, &pressed);
            CHECK((pressed & INPUT_PLACE) == 0);
        }
        /* Without L the same buttons stay on the camera, not on an action. */
        rg_nano_input_init(&state);
        frame(&state, RG_BTN_EAST, 1, &held, &pressed);
        CHECK((held & INPUT_LOOK_RIGHT) != 0);
        CHECK((held & INPUT_JUMP) == 0);
    }

    /* --- Two deliberate taps are two placements -------------------------- */
    {
        rg_nano_input_init(&state);
        for (int tap = 0; tap < 2; ++tap) {
            uint32_t place_count = 0;
            frame(&state, RG_BTN_TL, 1, &held, &pressed);
            if (pressed & INPUT_PLACE) ++place_count;
            frame(&state, RG_BTN_TL, 0, &held, &pressed);
            if (pressed & INPUT_PLACE) ++place_count;
            /* Let the machine settle before the next press. */
            for (int i = 0; i < 3; ++i) {
                frame(&state, 0, 0, &held, &pressed);
                if (pressed & INPUT_PLACE) ++place_count;
            }
            CHECK(place_count == 1);
        }
    }

    /* --- Spam: 40 presses as fast as the machine allows, one action each -- */
    {
        rg_nano_input_init(&state);
        int places = 0;
        for (int press = 0; press < 40; ++press) {
            frame(&state, RG_BTN_TL, 1, &held, &pressed);
            if (pressed & INPUT_PLACE) ++places;
            frame(&state, RG_BTN_TL, 0, &held, &pressed);
            if (pressed & INPUT_PLACE) ++places;
        }
        CHECK(places == 40);
        CHECK(rg_nano_input_l_state(&state) == RG_L_IDLE);
    }

    /* --- A system chord (SELECT+L) suppresses the release placement ------ */
    {
        rg_nano_input_init(&state);
        rg_nano_input_begin_frame(&state);
        event(&state, RG_BTN_SELECT, 1);
        event(&state, RG_BTN_TL, 1);
        rg_nano_input_map(&state, FRAME_DT, &held, &pressed);
        rg_nano_input_begin_frame(&state);
        event(&state, RG_BTN_TL, 0);
        rg_nano_input_map(&state, FRAME_DT, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) == 0);
    }

    /* --- M is the desktop alias for the L shoulder: tap-M places once --- */
    {
        rg_nano_input_init(&state);
        frame(&state, RG_KEY_M, 1, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) == 0);      /* not decided yet */
        CHECK(rg_nano_input_l_state(&state) == RG_L_PENDING_TAP);
        frame(&state, RG_KEY_M, 0, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) != 0);      /* the place action */
        CHECK(rg_nano_input_l_state(&state) == RG_L_IDLE);
        frame(&state, 0, 0, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) == 0);
    }

    /* --- M+partner chords like L+partner: modified action, clean release - */
    {
        rg_nano_input_init(&state);
        frame(&state, RG_KEY_M, 1, &held, &pressed);
        frame(&state, RG_KEY_X, 1, &held, &pressed);   /* M + X places */
        CHECK(rg_nano_input_l_state(&state) == RG_L_CHORD);
        CHECK((held | pressed) & INPUT_PLACE);
        frame(&state, RG_KEY_X, 0, &held, &pressed);
        frame(&state, RG_KEY_M, 0, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) == 0);
        CHECK(rg_nano_input_l_state(&state) == RG_L_IDLE);
    }

    /* --- A plain M hold never places while down, places once on release - */
    {
        rg_nano_input_init(&state);
        uint32_t saw_place = 0;
        frame(&state, RG_KEY_M, 1, &held, &pressed);
        if (pressed & INPUT_PLACE) saw_place = 1;
        for (int i = 0; i < 36; ++i) {
            frame(&state, 0, 0, &held, &pressed);
            if (pressed & INPUT_PLACE) saw_place = 1;
        }
        CHECK(saw_place == 0);
        CHECK(rg_nano_input_l_state(&state) == RG_L_PENDING_TAP);
        frame(&state, RG_KEY_M, 0, &held, &pressed);
        CHECK((pressed & INPUT_PLACE) != 0);
    }

    puts("RG Nano L place/chord control checks passed");
    return 0;
}
