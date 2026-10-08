/* Assignable hotbar over the slot pool: defaults, cycling, pinning,
 * persistence.
 *
 * Shortcuts hold slot indices (HOTBAR_EMPTY = unbound), never bare block
 * ids: cycling, pinning and the save tail all go through the pool. Covers
 * the Minecraft-style assignment without a mouse: the BLOCKS pane browses
 * the catalog with up/down, walks the nine slots with left/right, and A
 * pins the cursor's block into the focused slot (creative mints the
 * backing stack; survival requires stock). Gameplay cycling (L+left/right)
 * skips consumed/unbound slots in both modes.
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
    /* --- 1: defaults bind what a fresh spawn holds --------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        /* Fresh stock is dirt x20 (slot 0) and planks x8 (slot 1): only the
           dirt and planks preferences bind, everything else is unbound. */
        CHECK(game_hotbar_block(&game, 1) == BLOCK_DIRT);
        CHECK(game_hotbar_block(&game, 5) == BLOCK_PLANKS);
        for (int i = 0; i < 9; ++i)
            if (i != 1 && i != 5) CHECK(game_hotbar_block(&game, i) == -1);
        CHECK(game.hotbar_index == 1);
        CHECK(game.selected_block == BLOCK_DIRT);
        CHECK(game_hotbar_count(&game, 1) == 20);
        game_free(&game);
    }

    /* --- 2: cycling moves focus and selection, skipping unbounds ------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.game_mode = GAME_MODE_SURVIVAL;
        memset(game.slots, 0, sizeof(game.slots));
        (void)game_inv_add(&game, RECIPE_BLOCK, BLOCK_DIRT, 5);
        (void)game_inv_add(&game, RECIPE_BLOCK, BLOCK_STONE, 5);
        game_hotbar_reset_default(&game);
        game.selected_block = BLOCK_DIRT;
        game.hotbar_index = 1; /* dirt's default slot */
        CHECK(game_hotbar_block(&game, 1) == BLOCK_DIRT);
        CHECK(game_hotbar_block(&game, 2) == BLOCK_STONE);
        game_hotbar_cycle(&game, 1);
        /* Forward from dirt: stone is at default slot 2. */
        CHECK(game.selected_block == BLOCK_STONE);
        CHECK(game.hotbar_index == 2);
        game_hotbar_cycle(&game, 1);
        /* Nothing else bound: wraps back to dirt, never strands. */
        CHECK(game.selected_block == BLOCK_DIRT);
        CHECK(game.hotbar_index == 1);
        game_hotbar_cycle(&game, -1);
        CHECK(game.selected_block == BLOCK_STONE);
        CHECK(game.hotbar_index == 2);
        game_free(&game);
    }

    /* --- 3: cycling stops at bound slots and skips unbounds ------------ */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.game_mode = GAME_MODE_CREATIVE;
        memset(game.slots, 0, sizeof(game.slots));
        game_hotbar_reset_default(&game); /* drop pre-clear bindings */
        /* Creative pins mint their backing stack. */
        CHECK(game_hotbar_assign(&game, 3, BLOCK_TORCH) == 1);
        CHECK(game_hotbar_assign(&game, 5, BLOCK_GLASS) == 1);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_TORCH) == 1);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_GLASS) == 1);
        CHECK(game.hotbar_index == 5);
        game_hotbar_cycle(&game, 1);
        CHECK(game.hotbar_index == 3);
        CHECK(game.selected_block == BLOCK_TORCH);
        game_hotbar_cycle(&game, 1);
        CHECK(game.hotbar_index == 5);
        CHECK(game.selected_block == BLOCK_GLASS);
        game_hotbar_cycle(&game, -1);
        CHECK(game.hotbar_index == 3);
        game_free(&game);
    }

    /* --- 4: equipping through game_update on the INVENTORY pane ---------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        drain_window(&game);
        game.game_mode = GAME_MODE_CREATIVE;
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_INVENTORY;
        /* L-held left/right (HOTBAR bits) walks the nine shortcuts; plain
           arrows move the pool cursor instead. */
        const uint8_t focus_before = game.hotbar_index;
        game_update(&game, 0, INPUT_HOTBAR_NEXT, 0.02f);
        CHECK(game.hotbar_index == (uint8_t)((focus_before + 1) % 9));
        /* Point at the planks stack and press R: the focused shortcut now
           references THAT slot, so it tracks the stack from here on. */
        const int planks_slot = game_find_block_slot(&game, BLOCK_PLANKS);
        CHECK(planks_slot >= 0);
        game.inv_cursor = (uint8_t)planks_slot;
        game_update(&game, 0, INPUT_BREAK, 0.02f);
        CHECK(game.status_message == STATUS_EQUIPPED);
        CHECK(game_hotbar_slot(&game, game.hotbar_index) == planks_slot);
        CHECK(game_hotbar_block(&game, game.hotbar_index) == BLOCK_PLANKS);
        CHECK(game.selected_block == BLOCK_PLANKS);
        CHECK(game.inventory_open == 1);
        /* R on an empty slot clears the focused shortcut again. */
        int empty_slot = -1;
        for (int i = 0; i < INV_SLOT_LIMIT; ++i)
            if (game.slots[i].count == 0) { empty_slot = i; break; }
        CHECK(empty_slot >= 0);
        game.inv_cursor = (uint8_t)empty_slot;
        game_update(&game, 0, INPUT_BREAK, 0.02f);
        CHECK(game.status_message == STATUS_UNBOUND);
        CHECK(game_hotbar_slot(&game, game.hotbar_index) == HOTBAR_EMPTY);
        /* The catalog pane is read-only: A changes nothing and says so. */
        game.inventory_tab = INVENTORY_TAB_CATALOG;
        {
            const unsigned before = game_inv_count(&game, RECIPE_BLOCK,
                                                   BLOCK_PLANKS);
            game_update(&game, 0, INPUT_MENU_CONFIRM, 0.02f);
            CHECK(game.status_message == STATUS_READ_ONLY);
            CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_PLANKS) == before);
        }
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
        memset(game.slots, 0, sizeof(game.slots));
        (void)game_inv_add(&game, RECIPE_BLOCK, BLOCK_DIRT, 3);
        game_hotbar_reset_default(&game);
        const int slot_before = game_hotbar_block(&game, 4);
        CHECK(game_hotbar_assign(&game, 4, BLOCK_DIAMOND_BLOCK) == 0);
        CHECK(game_hotbar_block(&game, 4) == slot_before);
        CHECK(game_hotbar_assign(&game, 4, BLOCK_DIRT) == 1);
        CHECK(game_hotbar_block(&game, 4) == BLOCK_DIRT);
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
        CHECK(game_hotbar_block(&reloaded, 0) == BLOCK_TORCH);
        CHECK(game_hotbar_block(&reloaded, 8) == BLOCK_GLASS);
        CHECK(reloaded.hotbar_index == 8);
        CHECK(reloaded.selected_block == BLOCK_GLASS);
        CHECK(game_inv_count(&reloaded, RECIPE_BLOCK, BLOCK_TORCH) == 1);
        CHECK(game_inv_count(&reloaded, RECIPE_BLOCK, BLOCK_GLASS) == 1);
        game_free(&reloaded);
    }

    /* --- 7: a consumed binding shows empty and cycling skips it -------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.game_mode = GAME_MODE_SURVIVAL;
        memset(game.slots, 0, sizeof(game.slots));
        (void)game_inv_add(&game, RECIPE_BLOCK, BLOCK_DIRT, 2);
        (void)game_inv_add(&game, RECIPE_BLOCK, BLOCK_STONE, 2);
        game_hotbar_reset_default(&game);
        game.selected_block = BLOCK_DIRT;
        game.hotbar_index = 1;
        /* Spend the whole dirt stack through the pool: the shortcut goes
           dark instead of dangling. */
        CHECK(game_inv_remove(&game, RECIPE_BLOCK, BLOCK_DIRT, 2) == 2);
        CHECK(game_hotbar_block(&game, 1) == -1);
        CHECK(game_hotbar_count(&game, 1) == 0);
        game_hotbar_cycle(&game, 1);
        CHECK(game.selected_block == BLOCK_STONE);
        CHECK(game.hotbar_index == 2);
        game_free(&game);
    }

    /* --- 8: tools ride shortcuts; the hand follows ---------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.game_mode = GAME_MODE_SURVIVAL;
        memset(game.slots, 0, sizeof(game.slots));
        memset(game.hotbar, HOTBAR_EMPTY, sizeof(game.hotbar));
        (void)game_inv_add(&game, RECIPE_BLOCK, BLOCK_DIRT, 5);
        (void)game_inv_add(&game, RECIPE_TOOL,
                           TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD), 1);
        (void)game_inv_add(&game, RECIPE_MATERIAL, ITEM_STICK, 3);
        int tool_slot = -1, stick_slot = -1;
        for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
            if (game.slots[i].count == 0) continue;
            if (game.slots[i].kind == RECIPE_TOOL) tool_slot = i;
            if (game.slots[i].kind == RECIPE_MATERIAL) stick_slot = i;
        }
        CHECK(tool_slot >= 0 && stick_slot >= 0);
        /* Food/material has no shortcut; a tool binds like a block. */
        CHECK(game_hotbar_bind(&game, 2, stick_slot) == 0);
        CHECK(game_hotbar_bind(&game, 0, tool_slot) == 1);
        CHECK(game.tool_kind == TOOL_PICKAXE);
        CHECK(game.pickaxe_tier == PICKAXE_WOOD);
        CHECK(game.pickaxe_durability ==
              (unsigned)PICKAXE_WOOD_DURABILITY);
        CHECK(game.selected_block == BLOCK_AIR);
        CHECK(game_hotbar_bind(&game, 1, game_find_block_slot(&game,
                                                              BLOCK_DIRT))
              == 1);
        CHECK(game.tool_kind == TOOL_NONE);
        CHECK(game.selected_block == BLOCK_DIRT);
        /* Cycling stops at the tool: each slot keeps its usability. */
        game_hotbar_cycle(&game, -1);
        CHECK(game.hotbar_index == 0);
        CHECK(game.tool_kind == TOOL_PICKAXE);
        CHECK(game.selected_block == BLOCK_AIR);
        game_hotbar_cycle(&game, 1);
        CHECK(game.hotbar_index == 1);
        CHECK(game.selected_block == BLOCK_DIRT);
        game_free(&game);
    }

    (void)puts("all hotbar checks passed successfully!");
    return 0;
}
