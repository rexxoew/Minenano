/* Assignable hotbar: defaults, cycling, pinning, persistence.
 *
 * Covers the Minecraft-style assignment without a mouse: the BLOCKS pane
 * browses the catalog with up/down, walks the nine slots with left/right,
 * and A pins the cursor's block into the focused slot. Gameplay cycling
 * (L+left/right) keeps skipping unstocked slots in survival.
 */
#include "game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define TEST_SEED 0x51ed2701u

static void new_game(Game *game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    if (!game_alloc(game)) {
        (void)fputs("could not allocate the world layer\n", stderr);
        exit(2);
    }
    if (!game_new_world(game, seed)) {
        (void)fputs("could not start a new world\n", stderr);
        exit(2);
    }
}

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

int main(void) {
    /* --- 1: defaults on a new world ------------------------------------ */
    {
        Game game;
        new_game(&game, TEST_SEED);
        for (int i = 0; i < 9; ++i)
            CHECK(game.hotbar[i] == MINENANO_HOTBAR[i]);
        CHECK(game.hotbar_index < 9);
        CHECK(game.hotbar[game.hotbar_index] == BLOCK_DIRT);
        CHECK(game.selected_block == BLOCK_DIRT);
        game_free(&game);
    }

    /* --- 2: cycling moves focus and selection, skipping empties --------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.game_mode = GAME_MODE_SURVIVAL;
        memset(game.inventory, 0, sizeof(game.inventory));
        game.inventory[BLOCK_DIRT] = 5;
        game.inventory[BLOCK_STONE] = 5;
        game.selected_block = BLOCK_DIRT;
        game.hotbar_index = 1; /* dirt's default slot */
        game_hotbar_cycle(&game, 1);
        /* Forward from dirt: stone is at default slot 2. */
        CHECK(game.selected_block == BLOCK_STONE);
        CHECK(game.hotbar_index == 2);
        game_hotbar_cycle(&game, 1);
        /* Nothing else stocked: wraps back to dirt, never strands. */
        CHECK(game.selected_block == BLOCK_DIRT);
        game_hotbar_cycle(&game, -1);
        CHECK(game.selected_block == BLOCK_STONE);
        game_free(&game);
    }

    /* --- 3: creative stops at every slot -------------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.game_mode = GAME_MODE_CREATIVE;
        memset(game.inventory, 0, sizeof(game.inventory));
        game.selected_block = game.hotbar[0];
        game.hotbar_index = 0;
        game_hotbar_cycle(&game, 1);
        CHECK(game.hotbar_index == 1);
        CHECK(game.selected_block == game.hotbar[1]);
        game_free(&game);
    }

    /* --- 4: pinning, through game_update on the BLOCKS pane ------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        drain_window(&game);
        game.game_mode = GAME_MODE_CREATIVE;
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_BLOCKS;
        const uint8_t first = game.selected_block;
        (void)first;
        /* L-held left/right (HOTBAR bits) walks slots; plain arrows keep
           the legacy catalog step. */
        const uint8_t focus_before = game.hotbar_index;
        game_update(&game, 0, INPUT_HOTBAR_NEXT, 0.02f);
        CHECK(game.hotbar_index == (uint8_t)((focus_before + 1) % 9));
        /* Browse the catalog with up/down, then pin with A. */
        game_update(&game, 0, INPUT_BACK, 0.02f);
        const uint8_t picked = game.selected_block;
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.02f);
        CHECK(game.hotbar[game.hotbar_index] == picked);
        CHECK(game.inventory_open == 1);
        /* B closes. */
        game_update(&game, 0, INPUT_MENU_CANCEL, 0.02f);
        CHECK(game.inventory_open == 0);
        game_free(&game);
    }

    /* --- 5: survival refuses unstocked pins and changes nothing --------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        drain_window(&game);
        game.game_mode = GAME_MODE_SURVIVAL;
        memset(game.inventory, 0, sizeof(game.inventory));
        game.inventory[BLOCK_DIRT] = 3;
        const uint8_t slot_before = game.hotbar[4];
        CHECK(game_hotbar_assign(&game, 4, BLOCK_DIAMOND_BLOCK) == 0);
        CHECK(game.hotbar[4] == slot_before);
        CHECK(game_hotbar_assign(&game, 4, BLOCK_DIRT) == 1);
        CHECK(game.hotbar[4] == BLOCK_DIRT);
        CHECK(game.hotbar_index == 4);
        CHECK(game.selected_block == BLOCK_DIRT);
        CHECK(game_hotbar_assign(&game, 9, BLOCK_DIRT) == 0);
        CHECK(game_hotbar_assign(&game, -1, BLOCK_DIRT) == 0);
        CHECK(game_hotbar_assign(&game, 0, BLOCK_COUNT) == 0);
        game_free(&game);
    }

    /* --- 6: custom hotbar survives save and load ------------------------ */
    {
        const char *home = getenv("HOME");
        CHECK(home && home[0]);
        Game game;
        new_game(&game, TEST_SEED);
        drain_window(&game);
        game.game_mode = GAME_MODE_CREATIVE;
        CHECK(game_hotbar_assign(&game, 0, BLOCK_TORCH) == 1);
        CHECK(game_hotbar_assign(&game, 8, BLOCK_GLASS) == 1);
        CHECK(game_save(&game));
        CHECK(game_save_progress(&game) == SAVE_COMPLETE);
        game_free(&game);

        Game reloaded;
        new_game(&reloaded, 1u);
        CHECK(game_load(&reloaded));
        CHECK(reloaded.hotbar[0] == BLOCK_TORCH);
        CHECK(reloaded.hotbar[8] == BLOCK_GLASS);
        CHECK(reloaded.hotbar_index == 8);
        CHECK(reloaded.selected_block == BLOCK_GLASS);
        game_free(&reloaded);
    }

    (void)puts("all hotbar checks passed successfully!");
    return 0;
}
