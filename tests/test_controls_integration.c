#include "game.h"
#include "input_events.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "control integration check failed at %s:%d: %s\n", \
                __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void frame(RgNanoInputState *input, Game *game, float dt) {
    uint32_t held = 0, pressed = 0;
    rg_nano_input_map(input, dt, &held, &pressed);
    game_update(game, held, pressed, dt);
}

static void event(RgNanoInputState *input, unsigned code, int value) {
    (void)rg_nano_input_event(input, 0, RG_EV_KEY, code, value);
}

int main(void) {
    Game game;
    memset(&game, 0, sizeof(game));
    CHECK(game_init(&game, 0x51ed2701u));
    RgNanoInputState input;
    rg_nano_input_init(&input);

    /* Physical Start opens the pause menu; D-pad and A navigate/activate it. */
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_START, 1);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(game.paused && game.menu_index == MENU_RESUME);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_START, 0);
    frame(&input, &game, 1.0f / 60.0f);

    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_DPAD_DOWN, 1);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(game.paused && game.menu_index == MENU_SAVE);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_DPAD_DOWN, 0);
    frame(&input, &game, 1.0f / 60.0f);

    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_DPAD_UP, 1);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(game.paused && game.menu_index == MENU_RESUME);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_DPAD_UP, 0);
    event(&input, RG_BTN_EAST, 1);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(!game.paused);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_EAST, 0);
    frame(&input, &game, 1.0f / 60.0f);

    /* L+Y opens the inventory on its main INVENTORY pane. SELECT then walks
       the panes — released with no shoulder down, because SELECT while a
       shoulder is held is read as a system chord and deliberately suppressed
       — and twice lands on the read-only CATALOG, where the D-pad moves the
       catalog cursor without touching the hand: browsing never selects. */
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_TL, 1);
    event(&input, RG_BTN_WEST, 1);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(game.inventory_open);
    CHECK(game.modifier_held);
    CHECK(game.inventory_tab == INVENTORY_TAB_INVENTORY);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_WEST, 0);
    event(&input, RG_BTN_TL, 0);
    frame(&input, &game, 1.0f / 60.0f);
    /* One SELECT: INVENTORY -> CATALOG. */
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_SELECT, 1);
    frame(&input, &game, 1.0f / 60.0f);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_SELECT, 0);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(game.inventory_tab == INVENTORY_TAB_CATALOG);
    {
        const uint8_t selected_before = game.selected_block;
        const uint8_t cursor_before = game.catalog_index;
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_DPAD_DOWN, 1);
        frame(&input, &game, 1.0f / 60.0f);
        /* The cursor moved a row but the hand did not: the catalog
           consults. */
        CHECK(game.inventory_open &&
              game.catalog_index ==
                  (uint8_t)((cursor_before + 8) % game_catalog_count()));
        CHECK(game.selected_block == selected_before);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, game.selected_block) > 0);
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_DPAD_DOWN, 0);
        event(&input, RG_BTN_SOUTH, 1);
        frame(&input, &game, 1.0f / 60.0f);
        CHECK(!game.inventory_open);
    }

    /* A single stocked block remains selected when cycling the inventory. */
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_SOUTH, 0);
    frame(&input, &game, 1.0f / 60.0f);
    (void)game_inv_remove(&game, RECIPE_BLOCK, BLOCK_PLANKS, 1000000u);
    game.selected_block = BLOCK_DIRT;
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_TL, 1);
    event(&input, RG_BTN_WEST, 1);
    frame(&input, &game, 1.0f / 60.0f);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_WEST, 0);
    event(&input, RG_BTN_TL, 0);
    frame(&input, &game, 1.0f / 60.0f);
    /* One SELECT: INVENTORY -> CATALOG. */
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_SELECT, 1);
    frame(&input, &game, 1.0f / 60.0f);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_SELECT, 0);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(game.inventory_tab == INVENTORY_TAB_CATALOG);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_DPAD_DOWN, 1);
    frame(&input, &game, 1.0f / 60.0f);
    /* The entry under the cursor (planks) is now unstocked, and it never
       mattered: the catalog does not arm the hand in any stock state. */
    CHECK(game.inventory_open && game.selected_block == BLOCK_DIRT);
    CHECK(game_inv_count(&game, RECIPE_BLOCK, game.selected_block) > 0);
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_DPAD_DOWN, 0);
    event(&input, RG_BTN_SOUTH, 1);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(!game.inventory_open);

    /* L+Y retains its modified action in the paused menu without toggling aim. */
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_SOUTH, 0);
    event(&input, RG_BTN_TL, 0);
    event(&input, RG_BTN_START, 1);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(game.paused);
    const int invert_pitch = game.settings.invert_pitch;
    rg_nano_input_begin_frame(&input);
    event(&input, RG_BTN_TL, 1);
    event(&input, RG_BTN_WEST, 1);
    frame(&input, &game, 1.0f / 60.0f);
    CHECK(game.paused && !game.inventory_open);
    CHECK(game.settings.invert_pitch == invert_pitch);

    /* --- End to end: L places the block on release, a chord does not ------ */
    {
        /* Start from a clean input state: the block above leaves L and Y held
           on purpose, and this check wants a fresh L press. */
        rg_nano_input_init(&input);
        /* A wall three blocks in front of the player at eye height, looking
           straight at it. Three, not two: the cell the ray would place into is
           then two blocks away, which is clear of the player's body box
           whatever fractional position the spawn left them at — placing into a
           cell that overlaps the player is rejected by design, and that would
           make this check depend on the spawn. Creative so the placement is not
           stock-gated; the tap itself is what is under test. */
        const int bx = (int)game.x;
        const int bz = (int)game.z;
        const int by = (int)game.y;
        CHECK(game_set_block(&game, bx, by, bz + 3, BLOCK_STONE) ==
              WORLD_ACCESS_OK);
        CHECK(game_set_block(&game, bx, by + 1, bz + 3, BLOCK_STONE) ==
              WORLD_ACCESS_OK);
        const int target_x = bx, target_y = by, target_z = bz + 2;
        CHECK(game_block(&game, target_x, target_y, target_z) == BLOCK_AIR);

        game.yaw = 0.0f;              /* forward is +z */
        game.pitch = 0.0f;
        game.paused = 0;
        game.inventory_open = 0;
        game.game_mode = GAME_MODE_CREATIVE;
        game.selected_block = BLOCK_DIRT;
        game.place_cooldown = 0.0f;

        /* Tap: press, then release. Chord-first, so this places. */
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_TL, 1);
        frame(&input, &game, 1.0f / 60.0f);
        CHECK(game_block(&game, target_x, target_y, target_z) == BLOCK_AIR);
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_TL, 0);
        frame(&input, &game, 1.0f / 60.0f);
        if (game_block(&game, target_x, target_y, target_z) != BLOCK_DIRT) {
            fprintf(stderr,
                    "tap did not place: target (%d,%d,%d) is %u, ray target "
                    "(%d,%d,%d)\n",
                    target_x, target_y, target_z,
                    (unsigned)game_block(&game, target_x, target_y, target_z),
                    (int)game.target_x, (int)game.target_y,
                    (int)game.target_z);
            return 1;
        }

        /* Hold with no partner: chord-first, so a hold is not the modifier and
           the release places the block, however long L was down. */
        CHECK(game_set_block(&game, target_x, target_y, target_z, BLOCK_AIR) ==
              WORLD_ACCESS_OK);
        game.place_cooldown = 0.0f;
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_TL, 1);
        frame(&input, &game, 1.0f / 60.0f);
        for (int i = 0; i < 30; ++i) frame(&input, &game, 1.0f / 60.0f);
        CHECK(!game.modifier_held);
        CHECK(game_block(&game, target_x, target_y, target_z) == BLOCK_AIR);
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_TL, 0);
        frame(&input, &game, 1.0f / 60.0f);
        if (game_block(&game, target_x, target_y, target_z) != BLOCK_DIRT) {
            fprintf(stderr, "holding L did not place on release\n");
            return 1;
        }

        /* Chord: L held, then X pressed during the press. That is the modifier
           path — it places once, and the release adds nothing. */
        CHECK(game_set_block(&game, target_x, target_y, target_z, BLOCK_AIR) ==
              WORLD_ACCESS_OK);
        game.place_cooldown = 0.0f;
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_TL, 1);
        frame(&input, &game, 1.0f / 60.0f);
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_NORTH, 1);
        frame(&input, &game, 1.0f / 60.0f);
        CHECK(game.modifier_held);
        CHECK(game_block(&game, target_x, target_y, target_z) == BLOCK_DIRT);
        CHECK(game_set_block(&game, target_x, target_y, target_z, BLOCK_AIR) ==
              WORLD_ACCESS_OK);
        game.place_cooldown = 0.0f;
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_TL, 0);
        frame(&input, &game, 1.0f / 60.0f);
        CHECK(game_block(&game, target_x, target_y, target_z) == BLOCK_AIR);
        rg_nano_input_begin_frame(&input);
        event(&input, RG_BTN_NORTH, 0);
        frame(&input, &game, 1.0f / 60.0f);
    }

    game_free(&game);
    puts("RG Nano menu and inventory input integration checks passed");
    return 0;
}
