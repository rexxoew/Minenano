/* Inventory + hotbar + crafting as ONE experience: the phase-17 usage script
 * driven through the real input path (game_update), plus the edge cases the
 * phase names by hand (full inventory, partial stacks, overflow, drop, empty
 * shortcut, save/load of a fragmented pool).
 *
 * This file is the scripted half of docs/INVENTORY_CRAFT_UI.md: it presses the
 * same bits the RG Nano produces, so a button that stops doing its job fails
 * here rather than in a playthrough. Every state it asserts is read back from
 * the pool, the hotbar or the equipped tool — never from a shadow copy.
 *
 * Script (docs §17):
 *   1. open the inventory;        2. identify what was collected;
 *   3. move it to the hotbar;     4. select it by button;
 *   5. open crafting;             6. locate a tool;
 *   7. verify the ingredients;    8. craft;
 *   9. ingredients reduced;      10. result in the inventory;
 *  11. equip the result;         12-14. save, reload, identical state.
 *
 * Then the edge cases: a full inventory drops the result instead of eating it,
 * a stack splits in two, one item drops into the world, and a fragmented pool
 * plus a fragmented hotbar survives a save/load byte for byte.
 */
#include "game.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_SEED 0x51ed2701u

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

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
    drain_window(game);
}

/* One pressed edge, the way the input layer delivers it. */
static void press(Game *game, uint32_t pressed) {
    game_update(game, 0, pressed, 0.02f);
}

static void stock_recipe(Game *game, const CraftRecipe *recipe) {
    memset(game->slots, 0, sizeof(game->slots));
    for (uint8_t i = 0; i < recipe->ingredient_count; ++i) {
        const RecipeIngredient *ingredient = &recipe->ingredients[i];
        (void)game_inv_add(game, ingredient->kind, ingredient->id,
                           ingredient->count);
    }
}

static unsigned held(const Game *game, const RecipeIngredient *ingredient) {
    return game_inv_count(game, ingredient->kind, ingredient->id);
}

/* Put the craft browser's cursor on a recipe, the way UP/DOWN and the
   category tabs would. craft_browser_sync then resolves it. */
static int focus_recipe(Game *game, uint8_t recipe_id) {
    for (int c = 0; c < game_craft_category_count(); ++c) {
        for (int g = 0; g < game_craft_category_group_count(c); ++g) {
            for (int v = 0; v < game_craft_group_variant_count(c, g); ++v) {
                if (game_craft_group_recipe(c, g, v) == recipe_id) {
                    game->craft_category = (uint8_t)c;
                    game->craft_group = (uint8_t)g;
                    game->craft_variant = (uint8_t)v;
                    game_update(game, 0, 0, 0.02f);   /* resolve the index */
                    return game->crafting_selection == recipe_id;
                }
            }
        }
    }
    return 0;
}

static int live_entity_count(const Game *game, uint8_t kind, uint8_t id) {
    int found = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        const ItemEntity *entity = &game->items[i];
        if (entity->alive && entity->kind == kind && entity->id == id) ++found;
    }
    return found;
}

int main(void) {
    Game game;
    new_game(&game, TEST_SEED);
    game.game_mode = GAME_MODE_SURVIVAL;

    /* --- 1-4: open, identify, equip (quick transfer), select by button --- */
    press(&game, INPUT_INVENTORY);
    CHECK(game.inventory_open);
    CHECK(game.inventory_tab == INVENTORY_TAB_INVENTORY);
    CHECK(game.inv_source == INV_SOURCE_NONE);
    /* 2. the cursor opens on the first stocked slot: what the player just
       collected is what the detail line describes. */
    CHECK(game.inv_cursor < INV_SLOT_LIMIT);
    CHECK(game.slots[game.inv_cursor].count > 0);
    CHECK(game.slots[game.inv_cursor].kind == RECIPE_BLOCK);
    CHECK(game.slots[game.inv_cursor].id == BLOCK_DIRT);
    {
        const int dirt_slot = game.inv_cursor;
        const unsigned dirt_total =
            game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT);

        /* 3. R points the focused shortcut at that very slot. */
        press(&game, INPUT_BREAK);
        CHECK(game.status_message == STATUS_EQUIPPED);
        CHECK(game_hotbar_slot(&game, game.hotbar_index) == dirt_slot);
        CHECK(game_hotbar_block(&game, game.hotbar_index) == BLOCK_DIRT);
        CHECK(game.selected_block == BLOCK_DIRT);

        /* 4. the selection follows the bar: next, then back to the binding. */
        {
            const uint8_t focus = game.hotbar_index;
            press(&game, INPUT_HOTBAR_NEXT);
            CHECK(game.hotbar_index == (uint8_t)((focus + 1) % 9));
            press(&game, INPUT_HOTBAR_PREV);
            CHECK(game.hotbar_index == focus);
            CHECK(game_hotbar_block(&game, game.hotbar_index) == BLOCK_DIRT);
            CHECK(game.selected_block == BLOCK_DIRT);
        }

        /* The bar references the slot, so it reads the pool live: consume
           most of the stack and the count changes with it. */
        CHECK(game_inv_remove(&game, RECIPE_BLOCK, BLOCK_DIRT, 15) == 15);
        CHECK(game_hotbar_count(&game, game.hotbar_index) == dirt_total - 15);
        CHECK(game.slots[dirt_slot].count == dirt_total - 15);
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_DIRT, 15) == 0);
        CHECK(game_hotbar_count(&game, game.hotbar_index) == dirt_total);
    }

    /* --- the six verbs: mark, move, split, drop, equip, use -------------- */
    {
        const int dirt_slot = game_find_block_slot(&game, BLOCK_DIRT);
        CHECK(dirt_slot >= 0);
        game.inv_cursor = (uint8_t)dirt_slot;
        unsigned total = 0;
        for (int i = 0; i < INV_SLOT_LIMIT; ++i)
            total += game.slots[i].count;
        CHECK(total > 0);

        /* A marks; A on an empty slot moves the whole stack there. */
        press(&game, INPUT_MENU_CONFIRM);
        CHECK(game.status_message == STATUS_SELECTED);
        CHECK(game.inv_source == (uint8_t)dirt_slot);
        press(&game, INPUT_BACK);            /* cursor +9 rows */
        CHECK(game.inv_cursor != (uint8_t)dirt_slot);
        {
            const int target = game.inv_cursor;
            CHECK(game.slots[target].count == 0);
            press(&game, INPUT_MENU_CONFIRM);
            CHECK(game.status_message == STATUS_MOVED);
            CHECK(game.inv_source == INV_SOURCE_NONE);
            CHECK(game.slots[target].count > 0);
            CHECK(game.slots[dirt_slot].count == 0);
            CHECK(game.slots[target].kind == RECIPE_BLOCK);
            CHECK(game.slots[target].id == BLOCK_DIRT);

            /* L+X splits half of the marked stack into the pointed slot. */
            press(&game, INPUT_MENU_CONFIRM);        /* mark it again */
            CHECK(game.inv_source == (uint8_t)target);
            {
                const unsigned whole = game.slots[target].count;
                press(&game, INPUT_FORWARD);         /* cursor back to -9 */
                CHECK(game.inv_cursor == (uint8_t)dirt_slot);
                press(&game, INPUT_PLACE);           /* L+X = split */
                CHECK(game.status_message == STATUS_SPLIT);
                CHECK(game.slots[dirt_slot].count == (whole + 1u) / 2u);
                CHECK(game.slots[target].count ==
                      whole - (whole + 1u) / 2u);
                CHECK(game.slots[dirt_slot].count > 0);
                CHECK(game.slots[target].count > 0);
                /* Nothing appeared or vanished while splitting. */
                {
                    unsigned now = 0;
                    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
                        now += game.slots[i].count;
                    CHECK(now == total);
                }
            }

            /* L+A drops one from the pointed slot into the world. */
            {
                const unsigned before =
                    game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT);
                const int entities_before =
                    live_entity_count(&game, RECIPE_BLOCK, BLOCK_DIRT);
                /* L held is `held`, not `pressed`: the chord state the game
                   reads comes from the held mask, exactly as the input layer
                   delivers it. */
                game_update(&game, INPUT_MODIFIER, INPUT_MENU_CONFIRM, 0.02f);
                CHECK(game.status_message == STATUS_DROPPED);
                CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIRT) ==
                      before - 1);
                CHECK(live_entity_count(&game, RECIPE_BLOCK, BLOCK_DIRT) ==
                      entities_before + 1);
            }
        }

        /* Y on a non-food slot refuses with a toast rather than silence. */
        press(&game, INPUT_TOGGLE_INVERT);
        CHECK(game.status_message == STATUS_NOTHING_TO_EAT);

        /* B closes with no mark left behind. */
        press(&game, INPUT_MENU_CANCEL);
        CHECK(!game.inventory_open);
        CHECK(game.inv_source == INV_SOURCE_NONE);
    }

    /* --- 5-11: locate a tool, check the ingredients, craft, hold it ---- */
    {
        press(&game, INPUT_CRAFT);           /* no table in front: the browser */
        CHECK(game.inventory_open);
        CHECK(game.inventory_tab == INVENTORY_TAB_CRAFT);
        {
            const CraftRecipe *pick =
                &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_PICK];
            CHECK(focus_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
            /* 7. without the materials the craft refuses and spends nothing.
               The bar is cleared first: stale bindings from the verb steps
               would otherwise track whatever the fresh craft lands on. */
            memset(game.slots, 0, sizeof(game.slots));
            memset(game.hotbar, HOTBAR_EMPTY, sizeof(game.hotbar));
            game.hotbar_index = 0;
            game_sync_hand(&game);
            CHECK(!game_can_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
            press(&game, INPUT_MENU_CONFIRM);
            CHECK(game.status_message == STATUS_NEED_MATERIALS);
            for (uint8_t i = 0; i < pick->ingredient_count; ++i)
                CHECK(held(&game, &pick->ingredients[i]) == 0);
            /* 8-9. stock it exactly: the craft consumes exactly that. */
            stock_recipe(&game, pick);
            CHECK(game_can_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
            press(&game, INPUT_MENU_CONFIRM);
            CHECK(game.status_message == STATUS_CRAFTED);
            for (uint8_t i = 0; i < pick->ingredient_count; ++i)
                CHECK(held(&game, &pick->ingredients[i]) == 0);
            /* A tool's result lands in the pool at full wear — nothing
               equips by itself. */
            const uint8_t wood_pick =
                TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD);
            CHECK(game_inv_count(&game, RECIPE_TOOL, wood_pick) == 1);
            CHECK(game.tool_kind == TOOL_NONE);
            int tool_slot = -1;
            for (int i = 0; i < INV_SLOT_LIMIT; ++i)
                if (game.slots[i].count > 0 &&
                    game.slots[i].kind == RECIPE_TOOL &&
                    game.slots[i].id == wood_pick) {
                    tool_slot = i;
                    CHECK(game.slots[i].durability ==
                          (unsigned)PICKAXE_WOOD_DURABILITY);
                }
            CHECK(tool_slot >= 0);
            /* 11. back on the INVENTORY pane, R binds a shortcut to the
               tool: the hand IS the tool now (placement id cleared, so the
               pick cannot place dirt). */
            press(&game, INPUT_CRAFT);
            CHECK(game.inventory_tab == INVENTORY_TAB_INVENTORY);
            memset(game.hotbar, HOTBAR_EMPTY, sizeof(game.hotbar));
            CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_PLANKS, 12) == 0);
            game.inv_cursor = (uint8_t)tool_slot;
            game.hotbar_index = 3;
            press(&game, INPUT_BREAK);
            CHECK(game.status_message == STATUS_EQUIPPED);
            CHECK(game_hotbar_slot(&game, 3) == tool_slot);
            CHECK(game.tool_kind == TOOL_PICKAXE);
            CHECK(game.pickaxe_tier == PICKAXE_WOOD);
            CHECK(game.selected_block == BLOCK_AIR);
            /* A block shortcut beside it hands the block back on cycle. */
            CHECK(game_hotbar_bind(&game, 4, game_find_block_slot(
                                                &game, BLOCK_PLANKS)) == 1);
            press(&game, INPUT_HOTBAR_PREV);
            CHECK(game.tool_kind == TOOL_PICKAXE);
            CHECK(game.selected_block == BLOCK_AIR);
            press(&game, INPUT_HOTBAR_NEXT);
            CHECK(game.tool_kind == TOOL_NONE);
            CHECK(game.selected_block == BLOCK_PLANKS);
            /* Back to the recipe pane for the block result below. */
            press(&game, INPUT_CRAFT);
            CHECK(game.inventory_tab == INVENTORY_TAB_CATALOG);
            press(&game, INPUT_CRAFT);
            CHECK(game.inventory_tab == INVENTORY_TAB_CRAFT);
        }
        /* 10. a block result goes into the pool. */
        {
            const CraftRecipe *table =
                &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_CRAFTING_TABLE];
            CHECK(focus_recipe(&game, CRAFT_RECIPE_CRAFTING_TABLE));
            stock_recipe(&game, table);
            CHECK(game_can_craft_recipe(&game, CRAFT_RECIPE_CRAFTING_TABLE));
            press(&game, INPUT_MENU_CONFIRM);
            CHECK(game.status_message == STATUS_CRAFTED);
            CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_CRAFTING_TABLE) ==
                  table->output_count);
            for (uint8_t i = 0; i < table->ingredient_count; ++i)
                CHECK(held(&game, &table->ingredients[i]) == 0);
        }
        press(&game, INPUT_MENU_CANCEL);
        CHECK(!game.inventory_open);
    }

    /* --- full inventory: the result drops, it is never destroyed --------- */
    {
        const CraftRecipe *furnace =
            &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_FURNACE];
        memset(game.slots, 0, sizeof(game.slots));
        /* Fill every slot: the furnace stack at cap and 34 other full stacks
           (the furnace ingredient has to stay stocked, so it is excluded). */
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_FURNACE, 99) == 0);
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE, 99) == 0);
        {
            int filler = 0;
            for (int id = 1; id < BLOCK_COUNT && filler < 34; ++id) {
                if (id == BLOCK_FURNACE || id == BLOCK_COBBLESTONE) continue;
                CHECK(game_inv_add(&game, RECIPE_BLOCK, (uint8_t)id, 99) == 0);
                ++filler;
            }
            CHECK(filler == 34);
        }
        CHECK(inv_empty_slots(game.slots) == 0);
        {
            const unsigned cobble =
                game_inv_count(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE);
            const int drops_before =
                live_entity_count(&game, RECIPE_BLOCK, BLOCK_FURNACE);
            CHECK(game_can_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
            press(&game, INPUT_CRAFT);        /* reopen on the recipe pane */
            CHECK(game.inventory_open &&
                  game.inventory_tab == INVENTORY_TAB_CRAFT);
            CHECK(focus_recipe(&game, CRAFT_RECIPE_FURNACE));
            press(&game, INPUT_MENU_CONFIRM);
            CHECK(game.status_message == STATUS_CRAFTED);
            CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_FURNACE) == 99);
            CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE) ==
                  cobble - furnace->ingredients[0].count);
            CHECK(live_entity_count(&game, RECIPE_BLOCK, BLOCK_FURNACE) ==
                  drops_before + 1);
            press(&game, INPUT_MENU_CANCEL);
        }
    }

    /* --- save/load: a fragmented pool and a fragmented hotbar ------------- */
    {
        InvSlot before_slots[INV_SLOT_LIMIT];
        uint8_t before_hotbar[9];
        uint8_t before_focus, before_selected;
        uint8_t before_tool, before_tier;
        uint16_t before_durability;
        unsigned before_total = 0;

        memset(game.slots, 0, sizeof(game.slots));
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_DIRT, 7) == 0);
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE, 50) == 0);
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_STICK, 20) == 0);
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_PLANKS, 99) == 0);
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_COAL, 64) == 0);
        CHECK(game_inv_add(&game, RECIPE_TOOL,
                           TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD), 1) == 0);
        int pick_slot = -1;
        for (int i = 0; i < INV_SLOT_LIMIT; ++i)
            if (game.slots[i].count > 0 &&
                game.slots[i].kind == RECIPE_TOOL) {
                pick_slot = i;
                game.slots[i].durability = 41;
            }
        CHECK(pick_slot >= 0);
        /* Two shortcuts bound, the rest deliberately empty, and the focus on
           a bound one — the shape a real session ends up in. */
        memset(game.hotbar, HOTBAR_EMPTY, sizeof(game.hotbar));
        CHECK(game_hotbar_bind(&game, 0, game_find_block_slot(&game,
                                                             BLOCK_DIRT)) == 1);
        CHECK(game_hotbar_bind(&game, 4,
                               game_find_block_slot(&game,
                                                    BLOCK_COBBLESTONE)) == 1);
        /* A shortcut on the worn pick: the hand is the tool. */
        CHECK(game_hotbar_bind(&game, 6, pick_slot) == 1);
        CHECK(game.tool_kind == TOOL_PICKAXE);
        CHECK(game.pickaxe_durability == 41);
        CHECK(game.selected_block == BLOCK_AIR);
        /* Slot 8 stays unbound: a material stack cannot back a shortcut (the
           bar renders blocks), so the bind refuses and the shortcut keeps
           reading as empty rather than pointing at something it cannot draw.*/
        {
            int stick_slot = -1;
            for (int i = 0; i < INV_SLOT_LIMIT; ++i)
                if (game.slots[i].kind == RECIPE_MATERIAL &&
                    game.slots[i].id == ITEM_STICK) {
                    stick_slot = i;
                    break;
                }
            CHECK(stick_slot >= 0);
            CHECK(game_hotbar_bind(&game, 8, stick_slot) == 0);
            CHECK(game_hotbar_slot(&game, 8) == HOTBAR_EMPTY);
        }
        game.hotbar_index = 6;
        for (int i = 0; i < INV_SLOT_LIMIT; ++i)
            before_total += game.slots[i].count;
        CHECK(before_total > 0);
        memcpy(before_slots, game.slots, sizeof(before_slots));
        memcpy(before_hotbar, game.hotbar, sizeof(before_hotbar));
        before_focus = game.hotbar_index;
        before_selected = game.selected_block;
        before_tool = game.tool_kind;
        before_tier = game.pickaxe_tier;
        before_durability = game.pickaxe_durability;

        CHECK(game_save(&game));
        CHECK(game_save_progress(&game) == SAVE_COMPLETE);
        game_free(&game);

        Game reloaded;
        new_game(&reloaded, 1u);
        CHECK(game_load(&reloaded));
        CHECK(memcmp(reloaded.slots, before_slots, sizeof(before_slots)) == 0);
        CHECK(memcmp(reloaded.hotbar, before_hotbar, sizeof(before_hotbar)) ==
              0);
        CHECK(reloaded.hotbar_index == before_focus);
        CHECK(reloaded.selected_block == before_selected);
        CHECK(reloaded.tool_kind == before_tool);
        CHECK(reloaded.pickaxe_tier == before_tier);
        CHECK(reloaded.pickaxe_durability == before_durability);
        CHECK(reloaded.inv_source == INV_SOURCE_NONE);
        /* The bindings still resolve to the stacks they named. */
        CHECK(game_hotbar_block(&reloaded, 0) == BLOCK_DIRT);
        CHECK(game_hotbar_count(&reloaded, 0) == 7);
        CHECK(game_hotbar_block(&reloaded, 4) == BLOCK_COBBLESTONE);
        CHECK(game_hotbar_count(&reloaded, 4) == 50);
        CHECK(game_hotbar_slot(&reloaded, 8) == HOTBAR_EMPTY);
        CHECK(game_inv_count(&reloaded, RECIPE_MATERIAL, ITEM_STICK) == 20);
        CHECK(game_inv_count(&reloaded, RECIPE_MATERIAL, ITEM_COAL) == 64);
        game_free(&reloaded);
    }

    (void)puts("inventory/hotbar/crafting flow checks passed successfully!");
    return 0;
}
