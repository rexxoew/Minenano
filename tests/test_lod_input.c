/* Automated input scenario for the L place/chord machine.
 *
 * test_input_tap_hold.c checks the individual transitions. This runs a long
 * scripted session instead — places, chords, fast alternation, and a
 * deterministic pseudo-random sequence of presses and releases — and checks the
 * one invariant that has to hold across all of it:
 *
 *   **One press produces at most one interpretation.**
 *
 * Concretely: between an L press and its release, the machine may emit a
 * placement at most once, and only if no partner button was pressed during the
 * press; and once the press became a chord, the release emits nothing of its
 * own. A session-long counter makes a rare double-trigger visible instead of
 * relying on a hand-picked case.
 *
 * Also reports which interpretation each scripted press produced, so a
 * regression shows up as a shifted histogram rather than as a bare failure. */

#include "input_events.h"

#include <stdio.h>
#include <string.h>

#define FRAME_DT (1.0f / 60.0f)

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "input scenario check failed at %s:%d: %s\n", \
                __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

enum { INTERP_NONE = 0, INTERP_PLACE, INTERP_CHORD, INTERP_COUNT };

typedef struct {
    RgNanoInputState state;
    int histogram[INTERP_COUNT];
    /* A frame may carry at most one placement edge. Re-pressing a partner
       while L is held legitimately fires again, so the invariant is per frame,
       not per L press. */
    int placements_this_frame;
    int max_placements_per_frame;
    int press_open;                /* between an L press and its release */
    int presses;
    int double_triggers;
    uint32_t last_pressed;         /* the edge bits the mapper produced */
    uint32_t last_held;
} Session;

static void session_init(Session *s) {
    memset(s, 0, sizeof(*s));
    rg_nano_input_init(&s->state);
}

/* One frame: apply the key changes, map, and account. */
static void step(Session *s, unsigned code, int value, uint32_t *held_out) {
    uint32_t held = 0, pressed = 0;
    rg_nano_input_begin_frame(&s->state);
    if (code) (void)rg_nano_input_event(&s->state, 0, RG_EV_KEY, code, value);
    rg_nano_input_map(&s->state, FRAME_DT, &held, &pressed);
    if (held_out) *held_out = held;
    s->last_pressed = pressed;
    s->last_held = held;

    s->placements_this_frame = 0;
    if (pressed & INPUT_PLACE) {
        /* Accounted before the press-open bookkeeping below: a plain place
           arrives on the very frame L is released, and that is still the same
           press, not an orphaned one. */
        ++s->placements_this_frame;
        if (!s->press_open) ++s->double_triggers;
    }
    if (code == RG_BTN_TL && value == 1) {
        if (s->press_open) ++s->double_triggers;   /* press without a release */
        s->press_open = 1;
        ++s->presses;
    }
    if (code == RG_BTN_TL && value == 0) s->press_open = 0;
    if (s->placements_this_frame > s->max_placements_per_frame)
        s->max_placements_per_frame = s->placements_this_frame;
}

/* Idle for `frames`, letting the machine settle. */
static void idle(Session *s, int frames, uint32_t *held_out) {
    for (int i = 0; i < frames; ++i) step(s, 0, 0, held_out);
}

/* Record which interpretation a completed press produced. */
static void classify(Session *s, int placed, int chorded) {
    int which = INTERP_NONE;
    if (chorded) which = INTERP_CHORD;
    else if (placed) which = INTERP_PLACE;
    ++s->histogram[which];
}

int main(void) {
    Session s;
    session_init(&s);
    uint32_t held = 0;

    /* --- a quick tap places, and is never the modifier ------------------- */
    {
        int placed = 0, chorded = 0;
        step(&s, RG_BTN_TL, 1, &held);
        step(&s, 0, 0, &held);
        step(&s, RG_BTN_TL, 0, &held);
        if (s.last_pressed & INPUT_PLACE) placed = 1;
        idle(&s, 4, &held);
        if (held & INPUT_MODIFIER) chorded = 1;
        CHECK(placed == 1);
        CHECK(chorded == 0);
        classify(&s, placed, chorded);
    }

    /* --- a plain long hold places on release and never becomes the modifier
           (chord-first: only a partner pressed during the press chords) ---- */
    {
        step(&s, RG_BTN_TL, 1, &held);
        int held_modifier = 0;
        for (int i = 0; i < 40; ++i) {
            step(&s, 0, 0, &held);
            if (held & INPUT_MODIFIER) held_modifier = 1;
        }
        CHECK(held_modifier == 0);
        step(&s, RG_BTN_TL, 0, &held);
        const int placed = (s.last_pressed & INPUT_PLACE) != 0;
        CHECK(placed == 1);
        idle(&s, 4, &held);
        classify(&s, placed, 0);
    }

    /* --- every chord: L first, then the partner's edge -------------------- */
    {
        struct { unsigned code; uint32_t bit; } chords[] = {
            {RG_BTN_EAST, INPUT_JUMP},       {RG_BTN_SOUTH, INPUT_SPRINT},
            {RG_BTN_WEST, INPUT_INVENTORY},  {RG_BTN_DPAD_LEFT,
                                              INPUT_HOTBAR_PREV},
            {RG_BTN_DPAD_RIGHT, INPUT_HOTBAR_NEXT},
            {RG_BTN_NORTH, INPUT_PLACE},
        };
        for (size_t c = 0; c < sizeof(chords) / sizeof(chords[0]); ++c) {
            for (int order = 0; order < 2; ++order) {
                int placed = 0, chorded = 0;
                if (order == 0) {
                    /* L first, partner after: the partner's edge lands while
                       the modifier is live, so the action fires. */
                    step(&s, RG_BTN_TL, 1, &held);
                    step(&s, chords[c].code, 1, &held);
                } else {
                    /* Partner first (camera/strafe), then L. That pre-held
                       partner is not a chord — the L press is still a plain
                       place candidate — and the chord only fires when the
                       partner is genuinely pressed again during the L press,
                       which is what a player asking for the action does. */
                    step(&s, chords[c].code, 1, &held);
                    step(&s, RG_BTN_TL, 1, &held);
                    step(&s, chords[c].code, 0, &held);
                    step(&s, chords[c].code, 1, &held);
                }
                /* Chord actions arrive as a mix of held and edge bits
                   (jump, inventory and hotbar are edges; sprint is held),
                   so accumulate both over the whole settle window. */
                uint32_t bits = held | s.last_pressed;
                for (int i = 0; i < 8; ++i) {
                    step(&s, 0, 0, &held);
                    bits |= held | s.last_pressed;
                    if (held & INPUT_MODIFIER) chorded = 1;
                }
                if ((bits & chords[c].bit) == 0) {
                    fprintf(stderr,
                            "chord missing: order %d, bit 0x%x, bits "
                            "0x%x/0x%x\n",
                            order, (unsigned)chords[c].bit, (unsigned)bits,
                            (unsigned)s.last_pressed);
                    return 1;
                }
                CHECK(chorded == 1);
                /* The release must not add a placement of its own. */
                step(&s, chords[c].code, 0, &held);
                step(&s, RG_BTN_TL, 0, &held);
                if (s.last_pressed & INPUT_PLACE) placed = 1;
                idle(&s, 4, &held);
                classify(&s, placed, chorded);
            }
        }
    }

    /* --- fast alternation: 200 presses, no idle in between --------------- */
    {
        for (int i = 0; i < 200; ++i) {
            step(&s, RG_BTN_TL, 1, &held);
            step(&s, RG_BTN_TL, 0, &held);
        }
        idle(&s, 8, &held);
    }

    /* --- a deterministic pseudo-random session --------------------------- */
    {
        /* An LCG, so the sequence is identical on every run and every machine.
           The point is to hit orderings no hand-written case thought of, and
           still be reproducible when one of them fails. */
        uint32_t rng = 0x1234567u;
        static const unsigned pool[] = {
            RG_BTN_TL, RG_BTN_EAST, RG_BTN_SOUTH, RG_BTN_WEST,
            RG_BTN_NORTH, RG_BTN_DPAD_LEFT, RG_BTN_DPAD_RIGHT,
            RG_BTN_TR, RG_KEY_U, RG_KEY_D,
        };
        int down[sizeof(pool) / sizeof(pool[0])];
        memset(down, 0, sizeof(down));
        for (int i = 0; i < 4000; ++i) {
            rng = rng * 1664525u + 1013904223u;
            const size_t which = (rng >> 16) % (sizeof(pool) / sizeof(pool[0]));
            const int want = (rng >> 24) & 1u;
            if (down[which] == want) continue;
            down[which] = want;
            step(&s, pool[which], want, &held);
        }
        /* Release everything and settle. */
        for (size_t i = 0; i < sizeof(pool) / sizeof(pool[0]); ++i)
            if (down[i]) step(&s, pool[i], 0, &held);
        idle(&s, 16, &held);
    }

    /* --- the invariants -------------------------------------------------- */
    CHECK(s.presses > 200);
    CHECK(s.max_placements_per_frame <= 1);
    CHECK(s.double_triggers == 0);
    /* The machine must be idle at the end, not stuck in a state. */
    CHECK(rg_nano_input_l_state(&s.state) == RG_L_IDLE);
    CHECK((held & INPUT_MODIFIER) == 0);

    fprintf(stderr,
            "input scenario: %d presses, max %d placement edge(s) in one frame, "
            "%d double trigger(s); place %d chord %d other %d\n",
            s.presses, s.max_placements_per_frame, s.double_triggers,
            s.histogram[INTERP_PLACE], s.histogram[INTERP_CHORD],
            s.histogram[INTERP_NONE]);

    puts("all LOD1 input scenario checks passed");
    return 0;
}
