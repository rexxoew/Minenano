#include "input_events.h"

#include <string.h>

static void recompute_key(RgNanoInputState *state, unsigned code) {
    uint8_t down = 0;
    for (int device = 0; device < RG_NANO_MAX_INPUTS; ++device)
        down |= state->device_down[device][code];
    state->down[code] = down;
}

static void recompute_all(RgNanoInputState *state) {
    memset(state->down, 0, sizeof(state->down));
    for (int device = 0; device < RG_NANO_MAX_INPUTS; ++device)
        for (int code = 0; code <= RG_NANO_INPUT_KEY_MAX; ++code)
            state->down[code] |= state->device_down[device][code];
}

static void update_chord(RgNanoInputState *state) {
    const int fn_down = state->down[RG_BTN_SELECT] || state->down[RG_KEY_K];
    const int shoulder_down = state->down[RG_BTN_TL] || state->down[RG_BTN_TR] ||
                              state->down[RG_KEY_M] || state->down[RG_KEY_N];
    if (fn_down && shoulder_down) state->select_chorded = 1;
}

/* The L place/chord decision depends on the edges around the L press, so it
   cannot survive a dropped-event window or a device disconnect: the edges it
   was watching may never have existed. Re-decide from whatever is held. */
static void reset_modifier(RgNanoInputState *state) {
    state->l_state = RG_L_IDLE;
}

void rg_nano_input_init(RgNanoInputState *state) {
    memset(state, 0, sizeof(*state));
}

void rg_nano_input_begin_frame(RgNanoInputState *state) {
    memset(state->pressed, 0, sizeof(state->pressed));
    state->select_released = 0;
}

int rg_nano_input_event(RgNanoInputState *state, int device, unsigned type,
                        unsigned code, int value) {
    if (device < 0 || device >= RG_NANO_MAX_INPUTS) return 0;
    if (type == RG_EV_SYN) {
        if (code == RG_SYN_DROPPED) {
            state->sync_lost[device] = 1;
            memset(state->device_down[device], 0,
                   sizeof(state->device_down[device]));
            recompute_all(state);
            update_chord(state);
            reset_modifier(state);
            memset(state->pressed, 0, sizeof(state->pressed));
            state->select_released = 0;
        } else if (code == RG_SYN_REPORT && state->sync_lost[device]) {
            return 1;
        }
        return 0;
    }
    if (type != RG_EV_KEY || code > RG_NANO_INPUT_KEY_MAX ||
        state->sync_lost[device]) return 0;

    const int was_down = state->down[code] != 0;
    if (value == 0) state->device_down[device][code] = 0;
    else state->device_down[device][code] = 1;
    recompute_key(state, code);
    if (value == 1 && !was_down) state->pressed[code] = 1;
    if (value == 0 && was_down && !state->down[code] &&
        (code == RG_BTN_SELECT || code == RG_KEY_K) &&
        !state->down[RG_BTN_SELECT] && !state->down[RG_KEY_K])
        state->select_released = 1;
    update_chord(state);
    return 0;
}

void rg_nano_input_resync(RgNanoInputState *state, int device,
                          const uint8_t *down_snapshot) {
    if (device < 0 || device >= RG_NANO_MAX_INPUTS || !down_snapshot) return;
    memcpy(state->device_down[device], down_snapshot,
           sizeof(state->device_down[device]));
    state->sync_lost[device] = 0;
    recompute_all(state);
    update_chord(state);
    reset_modifier(state);
}

void rg_nano_input_disconnect(RgNanoInputState *state, int device) {
    if (device < 0 || device >= RG_NANO_MAX_INPUTS) return;
    memset(state->device_down[device], 0, sizeof(state->device_down[device]));
    state->sync_lost[device] = 0;
    recompute_all(state);
    update_chord(state);
    reset_modifier(state);
}

/* ------------------------------------------------------------------------- */
/* L place/chord                                                             */
/* ------------------------------------------------------------------------- */

/* The buttons that carry a modified action. It is their *press edge* that
   commits the chord, and only while L is down: a partner already held when L
   goes down (the camera on A/B/X/Y, the strafe on D-pad left/right) was a
   decision made before L, so it must not turn the press into a chord — that is
   exactly the case that used to swallow a placement while the player was
   looking or strafing. */
static int chord_partner_pressed(const RgNanoInputState *state) {
    return state->pressed[RG_KEY_A] || state->pressed[RG_BTN_EAST] ||
           state->pressed[RG_KEY_B] || state->pressed[RG_BTN_SOUTH] ||
           state->pressed[RG_KEY_X] || state->pressed[RG_BTN_NORTH] ||
           state->pressed[RG_KEY_Y] || state->pressed[RG_BTN_WEST] ||
           state->pressed[RG_KEY_L] || state->pressed[RG_BTN_DPAD_LEFT] ||
           state->pressed[RG_KEY_LEFT] ||
           state->pressed[RG_KEY_R] || state->pressed[RG_BTN_DPAD_RIGHT] ||
           state->pressed[RG_KEY_RIGHT];
}

/* Runs one frame of the machine. `tap_place` is set when this frame finishes an
   L press without a chord, which is the only way the machine ever places. */
static void resolve_modifier(RgNanoInputState *state, float dt,
                             uint32_t *tap_place) {
    (void)dt;   /* the decision is partner-driven, not time-based */
    /* RG_KEY_M is the desktop alias for the L shoulder (see
       rg_nano_modifier_key_down): a PC session has no TL button, so M drives
       the same machine — tap-M places on release, M+partner chords. N stays
       out: it aliases the BREAK shoulder TR, which must never place. */
    const int l_down = state->down[RG_BTN_TL] != 0 ||
                       state->down[RG_KEY_M] != 0;
    const int l_edge = state->pressed[RG_BTN_TL] != 0 ||
                       state->pressed[RG_KEY_M] != 0;
    switch (state->l_state) {
        case RG_L_PENDING_TAP:
            if (chord_partner_pressed(state)) {
                /* A partner went down while L was held: the player wants the
                   chord, not a placement. */
                state->l_state = RG_L_CHORD;
                break;
            }
            if (!l_down) {
                /* Released without ever using a partner: one placement,
                   however long the press lasted. */
                *tap_place |= INPUT_PLACE;
                state->l_state = RG_L_IDLE;
            }
            break;
        case RG_L_CHORD:
            /* Stays a chord until L is released: one press, one meaning. */
            if (!l_down) state->l_state = RG_L_IDLE;
            break;
        case RG_L_IDLE:
        default:
            if (l_down) {
                state->l_state = RG_L_PENDING_TAP;
                /* A partner pressed in the same frame L went down is the same
                   chord, just simultaneous. A partner already held is not. */
                if (chord_partner_pressed(state)) state->l_state = RG_L_CHORD;
            } else if (l_edge) {
                /* Down and up inside one frame. A chord is impossible in that
                   window (the partner edge would need the same frame), so the
                   intent is an unambiguous placement. */
                *tap_place |= INPUT_PLACE;
            }
            break;
    }
}

void rg_nano_input_map(RgNanoInputState *state, float dt, uint32_t *held,
                       uint32_t *pressed) {
    uint32_t tap_place = 0;
    resolve_modifier(state, dt, &tap_place);
    /* Read the chord state before the mapper runs: the mapper clears
       select_chorded as soon as the chord is released, so judging the tap
       afterwards would let a SELECT+L release leak a placement. */
    const int chord_owns_frame = state->select_chorded != 0;
    rg_nano_map_input(state->down, state->pressed,
                      rg_nano_input_modifier_active(state), &state->select_chorded,
                      state->select_released, held, pressed);
    /* The mapper clears `pressed` first, so the tap action is folded in after
       it. A system chord owns the frame: the mapper already suppressed
       everything, and the tap must not leak through it. */
    if (tap_place && !chord_owns_frame) *pressed |= tap_place;
}

int rg_nano_input_modifier_active(const RgNanoInputState *state) {
    if (!state) return 0;
    return state->l_state == RG_L_CHORD;
}

int rg_nano_input_l_state(const RgNanoInputState *state) {
    return state ? (int)state->l_state : RG_L_IDLE;
}
