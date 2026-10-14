#include "input_map.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "input map check failed at %s:%d: %s\n", \
                __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void map(const uint8_t *down, const uint8_t *edges,
                uint8_t *chorded, int released,
                uint32_t *held, uint32_t *pressed) {
    /* The pure mapper takes the modifier as a decision, not as a key: on the
       device the L shoulder only becomes the modifier once a chord partner is
       pressed during the press (see test_input_tap_hold.c). These checks are
       about the mapping itself, so they pass the raw key state, which is what
       the keyboard alias does. */
    rg_nano_map_input(down, edges, rg_nano_modifier_key_down(down), chorded,
                      released, held, pressed);
}

int main(void) {
    uint8_t down[RG_NANO_INPUT_KEY_MAX + 1];
    uint8_t edges[RG_NANO_INPUT_KEY_MAX + 1];
    uint8_t chorded = 0;
    uint32_t held = 0, pressed = 0;

    memset(down, 0, sizeof(down));
    memset(edges, 0, sizeof(edges));
    down[RG_KEY_U] = edges[RG_KEY_U] = 1;
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK((held & INPUT_FORWARD) != 0);
    CHECK((pressed & INPUT_FORWARD) != 0);

    /* A held key has movement but no second edge; BTN alias works too. */
    memset(edges, 0, sizeof(edges));
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK((held & INPUT_FORWARD) != 0);
    CHECK((pressed & INPUT_FORWARD) == 0);
    memset(down, 0, sizeof(down));
    down[RG_BTN_DPAD_UP] = edges[RG_BTN_DPAD_UP] = 1;
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK((held & INPUT_FORWARD) != 0 && (pressed & INPUT_FORWARD) != 0);

    /* Face buttons keep Nintendo orientation; L changes A from look to jump. */
    memset(down, 0, sizeof(down));
    memset(edges, 0, sizeof(edges));
    down[RG_KEY_A] = edges[RG_KEY_A] = 1;
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK((held & INPUT_LOOK_RIGHT) != 0);
    CHECK((pressed & INPUT_MENU_CONFIRM) != 0);
    down[RG_KEY_M] = edges[RG_KEY_M] = 1;
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK((held & INPUT_MODIFIER) != 0);
    CHECK((pressed & INPUT_JUMP) != 0);

    /* Sneak is modifier + up or down: slow prowl with edge refusal. Plain
       steps stay plain walking. */
    memset(down, 0, sizeof(down));
    memset(edges, 0, sizeof(edges));
    down[RG_KEY_M] = 1;
    down[RG_KEY_D] = edges[RG_KEY_D] = 1;
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK((held & INPUT_SNEAK) != 0);
    CHECK((held & INPUT_BACK) != 0);
    memset(down, 0, sizeof(down));
    memset(edges, 0, sizeof(edges));
    down[RG_KEY_M] = 1;
    down[RG_KEY_U] = edges[RG_KEY_U] = 1;
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK((held & INPUT_SNEAK) != 0);
    CHECK((held & INPUT_FORWARD) != 0);
    memset(down, 0, sizeof(down));
    memset(edges, 0, sizeof(edges));
    down[RG_KEY_D] = edges[RG_KEY_D] = 1;
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK((held & INPUT_SNEAK) == 0);
    CHECK((held & INPUT_BACK) != 0);

    /* Select triggers only after release, and system chords suppress it. */
    memset(down, 0, sizeof(down));
    memset(edges, 0, sizeof(edges));
    map(down, edges, &chorded, 1, &held, &pressed);
    CHECK((pressed & INPUT_CRAFT) != 0);
    chorded = 1;
    down[RG_BTN_TR] = 1;
    map(down, edges, &chorded, 1, &held, &pressed);
    CHECK((pressed & INPUT_CRAFT) == 0);
    CHECK(held == 0 && pressed == 0);
    memset(down, 0, sizeof(down));
    map(down, edges, &chorded, 0, &held, &pressed);
    CHECK(chorded == 0);

    puts("RG Nano physical input mapping checks passed");
    return 0;
}
