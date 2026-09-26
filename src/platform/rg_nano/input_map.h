#ifndef MINENANO_RG_NANO_INPUT_MAP_H
#define MINENANO_RG_NANO_INPUT_MAP_H

#include "game.h"

#include <stdint.h>

/* Stable Linux input-event-codes values, mirrored here so the mapper has a
   small host-testable interface without depending on Linux headers. */
enum {
    RG_NANO_INPUT_KEY_MAX = 767,
    RG_KEY_A = 30, RG_KEY_B = 48, RG_KEY_C = 46, RG_KEY_D = 32,
    RG_KEY_E = 18, RG_KEY_K = 37, RG_KEY_L = 38, RG_KEY_M = 50,
    RG_KEY_N = 49, RG_KEY_P = 25, RG_KEY_R = 19, RG_KEY_S = 31,
    RG_KEY_U = 22, RG_KEY_X = 45, RG_KEY_Y = 21, RG_KEY_Z = 44,
    RG_KEY_UP = 103, RG_KEY_LEFT = 105, RG_KEY_RIGHT = 106,
    RG_KEY_DOWN = 108, RG_KEY_PAGEUP = 104, RG_KEY_PAGEDOWN = 109,
    RG_KEY_HOME = 102, RG_KEY_END = 107, RG_KEY_MINUS = 12,
    RG_KEY_EQUAL = 13, RG_KEY_ENTER = 28, RG_KEY_BACKSPACE = 14,
    RG_KEY_SPACE = 57, RG_KEY_LEFTSHIFT = 42, RG_KEY_ESC = 1,
    RG_KEY_F5 = 63, RG_KEY_F9 = 67, RG_KEY_F10 = 68,
    RG_BTN_SOUTH = 304, RG_BTN_EAST = 305, RG_BTN_NORTH = 307,
    RG_BTN_WEST = 308, RG_BTN_TL = 310, RG_BTN_TR = 311,
    RG_BTN_SELECT = 314, RG_BTN_START = 315, RG_BTN_MODE = 316,
    RG_BTN_DPAD_UP = 544, RG_BTN_DPAD_DOWN = 545,
    RG_BTN_DPAD_LEFT = 546, RG_BTN_DPAD_RIGHT = 547
};

/* `modifier_active` is decided by the caller, not read from the key bitmap:
   the L shoulder is only a modifier once a chord partner is pressed during the
   L press, and that decision needs edge history (see input_events.h). The raw
   key test below stays available for the keyboard alias and for tests. */
static inline int rg_nano_modifier_key_down(const uint8_t *down) {
    return down[RG_BTN_TL] != 0 || down[RG_KEY_M] != 0;
}

void rg_nano_map_input(const uint8_t *down, const uint8_t *edges,
                       int modifier_active, uint8_t *select_chorded,
                       int select_released, uint32_t *held, uint32_t *pressed);

#endif
