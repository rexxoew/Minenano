#include "input_map.h"

static int is_down(const uint8_t *keys, int code) { return keys[code] != 0; }
static int is_edge(const uint8_t *keys, int code) { return keys[code] != 0; }

void rg_nano_map_input(const uint8_t *down, const uint8_t *edges,
                       int modifier_active, uint8_t *select_chorded,
                       int select_released, uint32_t *held, uint32_t *pressed) {
    *held = 0;
    *pressed = 0;
    /* The modifier is decided upstream (L place/chord state machine) and passed
       in; the keyboard's M key remains a plain modifier so a PC session can
       still reach every chord without waiting for a threshold. */
    const int modifier = modifier_active || is_down(down, RG_KEY_M);
    const int dpad_up = is_down(down, RG_KEY_U) ||
                        is_down(down, RG_BTN_DPAD_UP) ||
                        is_down(down, RG_KEY_UP);
    const int dpad_down = is_down(down, RG_KEY_D) ||
                          is_down(down, RG_BTN_DPAD_DOWN) ||
                          is_down(down, RG_KEY_DOWN);
    const int dpad_left = is_down(down, RG_KEY_L) ||
                          is_down(down, RG_BTN_DPAD_LEFT) ||
                          is_down(down, RG_KEY_LEFT);
    const int dpad_right = is_down(down, RG_KEY_R) ||
                           is_down(down, RG_BTN_DPAD_RIGHT) ||
                           is_down(down, RG_KEY_RIGHT);
    const int face_a = is_down(down, RG_KEY_A) || is_down(down, RG_BTN_EAST);
    const int face_b = is_down(down, RG_KEY_B) || is_down(down, RG_BTN_SOUTH);
    const int face_x = is_down(down, RG_KEY_X) || is_down(down, RG_BTN_NORTH);
    const int face_y = is_down(down, RG_KEY_Y) || is_down(down, RG_BTN_WEST);
    const int shoulder_r = is_down(down, RG_BTN_TR) || is_down(down, RG_KEY_N);

    if (modifier) *held |= INPUT_MODIFIER;
    if (dpad_up) *held |= INPUT_FORWARD;
    if (dpad_down) *held |= INPUT_BACK;
    if (dpad_left && !modifier) *held |= INPUT_STRAFE_LEFT;
    if (dpad_right && !modifier) *held |= INPUT_STRAFE_RIGHT;
    if (is_edge(edges, RG_KEY_U) || is_edge(edges, RG_BTN_DPAD_UP) ||
        is_edge(edges, RG_KEY_UP)) *pressed |= INPUT_FORWARD;
    if (is_edge(edges, RG_KEY_D) || is_edge(edges, RG_BTN_DPAD_DOWN) ||
        is_edge(edges, RG_KEY_DOWN)) *pressed |= INPUT_BACK;
    if (is_edge(edges, RG_KEY_L) || is_edge(edges, RG_BTN_DPAD_LEFT) ||
        is_edge(edges, RG_KEY_LEFT)) *pressed |= INPUT_STRAFE_LEFT;
    if (is_edge(edges, RG_KEY_R) || is_edge(edges, RG_BTN_DPAD_RIGHT) ||
        is_edge(edges, RG_KEY_RIGHT)) *pressed |= INPUT_STRAFE_RIGHT;
    if ((!modifier && is_down(down, RG_KEY_LEFTSHIFT)) ||
        (modifier && face_b)) *held |= INPUT_SPRINT;
    /* Sneak is modifier + up or down: slow prowl that refuses edges. Plain
       steps stay plain walking. Left/right keep their hotbar chords. */
    if (modifier && (dpad_up || dpad_down)) *held |= INPUT_SNEAK;
    if (shoulder_r || is_down(down, RG_KEY_Z)) *held |= INPUT_BREAK;
    if ((modifier && face_x) || is_down(down, RG_KEY_P)) *held |= INPUT_PLACE;
    if ((modifier && (is_edge(edges, RG_KEY_L) ||
                      is_edge(edges, RG_BTN_DPAD_LEFT) ||
                      is_edge(edges, RG_KEY_LEFT))) ||
        is_edge(edges, RG_KEY_MINUS)) *pressed |= INPUT_HOTBAR_PREV;
    if ((modifier && (is_edge(edges, RG_KEY_R) ||
                      is_edge(edges, RG_BTN_DPAD_RIGHT) ||
                      is_edge(edges, RG_KEY_RIGHT))) ||
        is_edge(edges, RG_KEY_EQUAL)) *pressed |= INPUT_HOTBAR_NEXT;

    if (!modifier) {
        if (face_x || is_down(down, RG_KEY_PAGEUP)) *held |= INPUT_LOOK_UP;
        if (face_b || is_down(down, RG_KEY_PAGEDOWN)) *held |= INPUT_LOOK_DOWN;
        if (face_y || is_down(down, RG_KEY_HOME)) *held |= INPUT_LOOK_LEFT;
        if (face_a || is_down(down, RG_KEY_END)) *held |= INPUT_LOOK_RIGHT;
    } else {
        if (is_edge(edges, RG_KEY_A) || is_edge(edges, RG_BTN_EAST))
            *pressed |= INPUT_JUMP;
        if (is_edge(edges, RG_KEY_X) || is_edge(edges, RG_BTN_NORTH) ||
            is_edge(edges, RG_KEY_P)) *pressed |= INPUT_PLACE;
        if (is_edge(edges, RG_KEY_Y) || is_edge(edges, RG_BTN_WEST))
            *pressed |= INPUT_INVENTORY;
    }
    if (is_edge(edges, RG_KEY_E)) *pressed |= INPUT_INVENTORY;
    if (is_edge(edges, RG_KEY_P)) *pressed |= INPUT_PLACE;
    if (is_edge(edges, RG_KEY_SPACE)) *pressed |= INPUT_JUMP;
    if (is_edge(edges, RG_BTN_TR) || is_edge(edges, RG_KEY_N) ||
        is_edge(edges, RG_KEY_Z)) *pressed |= INPUT_BREAK;
    if (is_edge(edges, RG_BTN_MODE) || is_edge(edges, RG_KEY_F5))
        *pressed |= INPUT_SAVE;
    if (is_edge(edges, RG_KEY_F9)) *pressed |= INPUT_LOAD;
    if (is_edge(edges, RG_KEY_C)) *pressed |= INPUT_CRAFT;
    if (is_edge(edges, RG_BTN_START) || is_edge(edges, RG_KEY_S) ||
        is_edge(edges, RG_KEY_ESC)) *pressed |= INPUT_MENU;
    if (is_edge(edges, RG_KEY_F10)) *pressed |= INPUT_EXIT;
    if (is_edge(edges, RG_KEY_A) || is_edge(edges, RG_BTN_EAST) ||
        is_edge(edges, RG_KEY_ENTER)) *pressed |= INPUT_MENU_CONFIRM;
    if (is_edge(edges, RG_KEY_B) || is_edge(edges, RG_BTN_SOUTH) ||
        is_edge(edges, RG_KEY_BACKSPACE)) *pressed |= INPUT_MENU_CANCEL;
    if (!modifier && (is_edge(edges, RG_KEY_Y) || is_edge(edges, RG_BTN_WEST)))
        *pressed |= INPUT_TOGGLE_INVERT;
    if (select_released && !*select_chorded) *pressed |= INPUT_CRAFT;

    if (*select_chorded) {
        *held = 0;
        *pressed = 0;
        if (!is_down(down, RG_BTN_SELECT) && !is_down(down, RG_BTN_TL) &&
            !is_down(down, RG_BTN_TR) && !is_down(down, RG_KEY_K) &&
            !is_down(down, RG_KEY_M) && !is_down(down, RG_KEY_N))
            *select_chorded = 0;
    }
}
