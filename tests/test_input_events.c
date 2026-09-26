#include "input_events.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "input event check failed at %s:%d: %s\n", \
                __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void key(RgNanoInputState *state, int device, unsigned code, int value) {
    (void)rg_nano_input_event(state, device, RG_EV_KEY, code, value);
}

static void mapped(RgNanoInputState *state, uint32_t *held,
                   uint32_t *pressed) {
    /* One frame step, so these checks exercise the event/edge machinery rather
       than the L place/chord machine. That machine is covered by
       test_input_tap_hold.c. */
    rg_nano_input_map(state, 1.0f / 60.0f, held, pressed);
}

int main(void) {
    RgNanoInputState state;
    uint32_t held, pressed;

    rg_nano_input_init(&state);
    rg_nano_input_begin_frame(&state);
    key(&state, 0, RG_BTN_SELECT, 1);
    key(&state, 0, RG_BTN_SELECT, 0);
    mapped(&state, &held, &pressed);
    CHECK((pressed & INPUT_CRAFT) != 0);

    /* A Select + shoulder system chord never leaks a craft or gameplay key. */
    rg_nano_input_begin_frame(&state);
    key(&state, 0, RG_BTN_SELECT, 1);
    key(&state, 0, RG_BTN_TL, 1);
    key(&state, 0, RG_BTN_TL, 0);
    key(&state, 0, RG_BTN_SELECT, 0);
    mapped(&state, &held, &pressed);
    CHECK((pressed & INPUT_CRAFT) == 0);
    CHECK(held == 0 && pressed == 0);
    CHECK(state.select_chorded == 0);

    /* Both firmware shoulders are chords even when pressed before Select. */
    const unsigned shoulders[] = {RG_BTN_TL, RG_BTN_TR};
    for (unsigned i = 0; i < sizeof(shoulders) / sizeof(shoulders[0]); ++i) {
        rg_nano_input_begin_frame(&state);
        key(&state, 0, shoulders[i], 1);
        key(&state, 0, RG_BTN_SELECT, 1);
        key(&state, 0, shoulders[i], 0);
        key(&state, 0, RG_BTN_SELECT, 0);
        mapped(&state, &held, &pressed);
        CHECK(held == 0 && pressed == 0);
        CHECK(state.select_chorded == 0);
    }

    /* BTN_SELECT and the FunKey K alias form one logical Select button. */
    rg_nano_input_begin_frame(&state);
    key(&state, 0, RG_BTN_SELECT, 1);
    key(&state, 1, RG_KEY_K, 1);
    key(&state, 0, RG_BTN_SELECT, 0);
    mapped(&state, &held, &pressed);
    CHECK((pressed & INPUT_CRAFT) == 0);
    key(&state, 1, RG_KEY_K, 0);
    mapped(&state, &held, &pressed);
    CHECK((pressed & INPUT_CRAFT) != 0);

    /* Duplicate physical keys remain down until every device releases them. */
    rg_nano_input_begin_frame(&state);
    key(&state, 0, RG_BTN_SELECT, 1);
    key(&state, 1, RG_BTN_SELECT, 1);
    key(&state, 0, RG_BTN_SELECT, 0);
    mapped(&state, &held, &pressed);
    CHECK((pressed & INPUT_CRAFT) == 0);
    key(&state, 1, RG_BTN_SELECT, 0);
    mapped(&state, &held, &pressed);
    CHECK((pressed & INPUT_CRAFT) != 0);

    /* Disconnecting one source must not release a key held by another. */
    rg_nano_input_begin_frame(&state);
    key(&state, 0, RG_KEY_U, 1);
    key(&state, 1, RG_KEY_U, 1);
    rg_nano_input_disconnect(&state, 0);
    mapped(&state, &held, &pressed);
    CHECK((held & INPUT_FORWARD) != 0);
    rg_nano_input_disconnect(&state, 1);
    mapped(&state, &held, &pressed);
    CHECK((held & INPUT_FORWARD) == 0);

    /* Repeated key values do not create repeated just-pressed edges. */
    rg_nano_input_begin_frame(&state);
    key(&state, 0, RG_KEY_U, 1);
    key(&state, 0, RG_KEY_U, 2);
    mapped(&state, &held, &pressed);
    CHECK((held & INPUT_FORWARD) != 0);
    CHECK((pressed & INPUT_FORWARD) != 0);
    rg_nano_input_begin_frame(&state);
    key(&state, 0, RG_KEY_U, 2);
    mapped(&state, &held, &pressed);
    CHECK((held & INPUT_FORWARD) != 0);
    CHECK((pressed & INPUT_FORWARD) == 0);

    /* SYN_DROPPED clears stale state and asks the platform to resync on report. */
    rg_nano_input_begin_frame(&state);
    key(&state, 0, RG_KEY_U, 1);
    CHECK(rg_nano_input_event(&state, 0, RG_EV_SYN, RG_SYN_DROPPED, 0) == 0);
    CHECK(state.down[RG_KEY_U] == 0 && state.sync_lost[0] != 0);
    mapped(&state, &held, &pressed);
    CHECK(held == 0 && pressed == 0);
    key(&state, 0, RG_KEY_D, 1);
    CHECK(state.down[RG_KEY_D] == 0);
    CHECK(rg_nano_input_event(&state, 0, RG_EV_SYN, RG_SYN_REPORT, 0) == 1);
    uint8_t snapshot[RG_NANO_INPUT_KEY_MAX + 1];
    memset(snapshot, 0, sizeof(snapshot));
    snapshot[RG_KEY_D] = 1;
    rg_nano_input_resync(&state, 0, snapshot);
    CHECK(state.down[RG_KEY_U] == 0 && state.down[RG_KEY_D] != 0);
    rg_nano_input_begin_frame(&state);
    mapped(&state, &held, &pressed);
    CHECK((held & INPUT_BACK) != 0);
    CHECK((pressed & INPUT_BACK) == 0);

    /* If the platform snapshot fails, input stays ignored until it retries. */
    rg_nano_input_begin_frame(&state);
    CHECK(rg_nano_input_event(&state, 0, RG_EV_SYN, RG_SYN_DROPPED, 0) == 0);
    CHECK(rg_nano_input_event(&state, 0, RG_EV_SYN, RG_SYN_REPORT, 0) == 1);
    key(&state, 0, RG_KEY_U, 1); /* still desynchronized */
    CHECK(state.down[RG_KEY_U] == 0);
    CHECK(rg_nano_input_event(&state, 0, RG_EV_SYN, RG_SYN_REPORT, 0) == 1);

    puts("RG Nano evdev event processing checks passed");
    return 0;
}
