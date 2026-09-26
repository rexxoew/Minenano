#ifndef MINENANO_RG_NANO_INPUT_EVENTS_H
#define MINENANO_RG_NANO_INPUT_EVENTS_H

#include "input_map.h"

#define RG_NANO_MAX_INPUTS 8

enum { RG_EV_SYN = 0, RG_EV_KEY = 1, RG_SYN_REPORT = 0, RG_SYN_DROPPED = 3 };

/* L shoulder interpretation.
 *
 * The RG Nano has too few buttons for L to be a pure modifier: every action
 * would cost a two-button chord. So L places the selected block when it is
 * released, and only becomes the modifier when a partner button (A/B/X/Y or
 * D-pad left/right) is pressed *while L is down*. The decision is
 * partner-driven, not time-based: however long L is held, releasing it without
 * ever using a partner places the block. Two consequences matter in play:
 *
 *   - a real shoulder tap of 250 ms still places (a time threshold rejected
 *     those and silently opened the modifier instead);
 *   - a camera or strafe button already held when L goes down does NOT swallow
 *     the placement, because only a partner *pressed during* the L press turns
 *     it into a chord.
 *
 * The states are explicit because the failure mode of a heuristic here is a
 * double action from one press — a tap that also opens the modifier, or a
 * chord that also places a block.
 *
 *   IDLE --L down--> PENDING_TAP --released, no partner--> IDLE + PLACE
 *                          |
 *                          +--partner PRESSED while L is down--> CHORD (modifier)
 *
 * Once a press becomes CHORD it stays there until L is released, so a single
 * press can never produce two interpretations. */
enum {
    RG_L_IDLE = 0,
    RG_L_PENDING_TAP,
    RG_L_CHORD
};

typedef struct {
    uint8_t device_down[RG_NANO_MAX_INPUTS][RG_NANO_INPUT_KEY_MAX + 1];
    uint8_t down[RG_NANO_INPUT_KEY_MAX + 1];
    uint8_t pressed[RG_NANO_INPUT_KEY_MAX + 1];
    uint8_t sync_lost[RG_NANO_MAX_INPUTS];
    uint8_t select_chorded;
    uint8_t select_released;
    /* L place/chord machine. */
    uint8_t l_state;
} RgNanoInputState;

void rg_nano_input_init(RgNanoInputState *state);
void rg_nano_input_begin_frame(RgNanoInputState *state);
/* Returns 1 when SYN_REPORT requires a key snapshot from the platform. */
int rg_nano_input_event(RgNanoInputState *state, int device, unsigned type,
                        unsigned code, int value);
void rg_nano_input_resync(RgNanoInputState *state, int device,
                          const uint8_t *down_snapshot);
void rg_nano_input_disconnect(RgNanoInputState *state, int device);
/* Advances the L machine and maps the frame's key state. `dt` is kept in the
   signature for the caller's frame cadence but the L decision no longer depends
   on time; nothing here polls or sleeps. */
void rg_nano_input_map(RgNanoInputState *state, float dt, uint32_t *held,
                       uint32_t *pressed);
/* 1 while L is acting as the modifier (a partner was pressed during this L
   press). This is what the HUD shows as [L]. */
int rg_nano_input_modifier_active(const RgNanoInputState *state);
/* Current L machine state, for tests and for HUD feedback. */
int rg_nano_input_l_state(const RgNanoInputState *state);

#endif
