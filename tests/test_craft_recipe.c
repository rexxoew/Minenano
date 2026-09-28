/* Crafting by recipe: select, confirm, consume, produce.
 *
 * The contract this file exists to pin down is that the player never assembles
 * anything. `CraftRecipe.pattern` is a *picture*: `game_can_craft_recipe` and
 * `game_craft_recipe` read `ingredients[]` and never look at `pattern[]`, so
 * there is no grid state to fill in and no way for a recipe to require one.
 * Every case below drives the recipe index and the two inventory arrays and
 * nothing else.
 *
 * Covered, in the order the phase asked for them:
 *   1. every recipe in the catalog is well formed;
 *   2. every recipe is reachable from a stocked inventory;
 *   3. a valid craft consumes exactly the ingredients and produces the output;
 *   4. a missing ingredient refuses and consumes nothing;
 *   5. multi-unit output produces exactly output_count;
 *   6. a repeated craft works until the ingredients run out;
 *   7. a full inventory refuses and consumes nothing;
 *   8. tool recipes equip, upgrade, and refuse a downgrade;
 *   9. recipe selection and the tab cycle, through game_update, wrap circularly;
 *  10. the crafted result survives save and load, and the consumed ingredients
 *      stay consumed;
 *  11. a craft marks the state dirty, which is what the autosave watches.
 */
#include "game.h"
#include "worldgen.h"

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

/* Stock one ingredient of a recipe. The kind decides which array holds it,
   exactly as game_can_craft_recipe does. */
static void stock(Game *game, const RecipeIngredient *ingredient,
                  unsigned amount) {
    if (ingredient->kind == RECIPE_BLOCK)
        game->inventory[ingredient->id] = (uint8_t)amount;
    else
        game->material_inventory[ingredient->id] = (uint8_t)amount;
}

static unsigned held(const Game *game, const RecipeIngredient *ingredient) {
    return ingredient->kind == RECIPE_BLOCK
               ? game->inventory[ingredient->id]
               : game->material_inventory[ingredient->id];
}

/* Give the player everything the recipe needs, and nothing else. */
static void stock_recipe(Game *game, const CraftRecipe *recipe,
                         unsigned amount) {
    memset(game->inventory, 0, sizeof(game->inventory));
    memset(game->material_inventory, 0, sizeof(game->material_inventory));
    for (uint8_t i = 0; i < recipe->ingredient_count; ++i)
        stock(game, &recipe->ingredients[i], amount);
}

int main(void) {
    /* --- 1 and 2: the catalog is well formed and every row is reachable --- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        CHECK(MINENANO_CRAFT_RECIPE_COUNT == CRAFT_RECIPE_COUNT);
        for (int r = 0; r < MINENANO_CRAFT_RECIPE_COUNT; ++r) {
            const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[r];
            CHECK(recipe->name != NULL && recipe->name[0] != '\0');
            CHECK(recipe->ingredient_count >= 1 &&
                  recipe->ingredient_count <= 3);
            CHECK(recipe->output_count >= 1);
            CHECK(recipe->output_kind == RECIPE_BLOCK ||
                  recipe->output_kind == RECIPE_TOOL);
            for (uint8_t i = 0; i < recipe->ingredient_count; ++i) {
                const RecipeIngredient *ingredient = &recipe->ingredients[i];
                CHECK(ingredient->count >= 1);
                if (ingredient->kind == RECIPE_BLOCK)
                    CHECK(ingredient->id < BLOCK_COUNT);
                else
                    CHECK(ingredient->kind == RECIPE_MATERIAL &&
                          ingredient->id < ITEM_COUNT);
            }
            /* The grid is a picture: a non-zero cell has to name an ingredient
               that exists, or the pane would draw a slot the recipe does not
               have. This is the only constraint the pattern carries. */
            for (int slot = 0; slot < 9; ++slot)
                CHECK(recipe->pattern[slot] <= recipe->ingredient_count);

            /* Reachable: stocked, with the tool slot empty so the "no
               downgrade" rule cannot refuse a tool recipe. */
            stock_recipe(&game, recipe, 99);
            game.tool_kind = TOOL_NONE;
            game.pickaxe_tier = PICKAXE_NONE;
            CHECK(game_can_craft_recipe(&game, (uint8_t)r));
            const unsigned revision = game.state_revision;
            CHECK(game_craft_recipe(&game, (uint8_t)r));
            CHECK(game.state_revision == revision + 1);
            if (recipe->output_kind == RECIPE_BLOCK) {
                CHECK(game.inventory[recipe->output_id] ==
                      recipe->output_count);
            } else {
                CHECK(game.tool_kind == TOOL_OUTPUT_KIND(recipe->output_id));
                CHECK(game.pickaxe_tier == TOOL_OUTPUT_TIER(recipe->output_id));
                CHECK(game.pickaxe_durability > 0);
            }
        }
        game_free(&game);
        (void)puts("catalog: 46 recipes well formed and craftable");
    }

    /* --- 3: consume exactly, produce exactly ----------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_STAIRS];
        stock_recipe(&game, recipe, 20);
        const unsigned before = held(&game, &recipe->ingredients[0]);
        CHECK(game_can_craft_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS));
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS));
        CHECK(held(&game, &recipe->ingredients[0]) ==
              before - recipe->ingredients[0].count);
        CHECK(game.inventory[BLOCK_WOOD_STAIRS] == recipe->output_count);
        game_free(&game);
    }

    /* --- 4: a missing ingredient refuses and consumes nothing ------------ */
    {
        Game game;
        new_game(&game, TEST_SEED);
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_FURNACE];
        stock_recipe(&game, recipe, recipe->ingredients[0].count - 1);
        const unsigned have = held(&game, &recipe->ingredients[0]);
        CHECK(!game_can_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
        CHECK(!game_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
        /* The refusal must not have eaten a partial stack. */
        CHECK(held(&game, &recipe->ingredients[0]) == have);
        CHECK(game.inventory[BLOCK_FURNACE] == 0);
        /* One more ingredient is the whole difference. */
        stock(&game, &recipe->ingredients[0], recipe->ingredients[0].count);
        CHECK(game_can_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
        game_free(&game);
    }

    /* --- 5: multi-unit output -------------------------------------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        static const uint8_t multi[] = {CRAFT_RECIPE_TORCH, CRAFT_RECIPE_RAIL,
                                        CRAFT_RECIPE_LADDER,
                                        CRAFT_RECIPE_WOOD_DOOR};
        for (size_t i = 0; i < sizeof(multi) / sizeof(multi[0]); ++i) {
            const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[multi[i]];
            CHECK(recipe->output_count > 1);
            stock_recipe(&game, recipe, 99);
            CHECK(game_craft_recipe(&game, multi[i]));
            CHECK(game.inventory[recipe->output_id] == recipe->output_count);
        }
        game_free(&game);
    }

    /* --- 6: repeated craft, then refusal when the stock runs out --------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_STAIRS];
        const unsigned per = recipe->ingredients[0].count;
        const unsigned crafts = 5;
        stock_recipe(&game, recipe, per * crafts);
        for (unsigned i = 0; i < crafts; ++i)
            CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS));
        CHECK(game.inventory[BLOCK_WOOD_STAIRS] ==
              recipe->output_count * crafts);
        CHECK(held(&game, &recipe->ingredients[0]) == 0);
        CHECK(!game_can_craft_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS));
        CHECK(!game_craft_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS));
        game_free(&game);
    }

    /* --- 7: a full inventory refuses and consumes nothing ---------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_FURNACE];
        stock_recipe(&game, recipe, 99);
        game.inventory[BLOCK_FURNACE] = 99;
        const unsigned have = held(&game, &recipe->ingredients[0]);
        CHECK(!game_can_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
        CHECK(!game_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
        CHECK(game.inventory[BLOCK_FURNACE] == 99);
        CHECK(held(&game, &recipe->ingredients[0]) == have);
        /* One below the limit is fine. */
        game.inventory[BLOCK_FURNACE] = 99 - recipe->output_count;
        CHECK(game_can_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
        game_free(&game);
    }

    /* --- 8: tools equip, upgrade, and refuse a downgrade ----------------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.tool_kind = TOOL_NONE;
        game.pickaxe_tier = PICKAXE_NONE;
        stock_recipe(&game, &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_PICK], 99);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
        CHECK(game.tool_kind == TOOL_PICKAXE);
        CHECK(game.pickaxe_tier == PICKAXE_WOOD);
        /* The same tier again is refused: there is one equipped slot. */
        CHECK(!game_can_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
        stock_recipe(&game, &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_PICK], 99);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_STONE_PICK));
        CHECK(game.pickaxe_tier == PICKAXE_STONE);
        /* A lower tier is refused; a higher one is not. */
        stock_recipe(&game, &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_PICK], 99);
        CHECK(!game_can_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
        stock_recipe(&game, &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_PICK], 99);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_DIAMOND_PICK));
        CHECK(game.pickaxe_tier == PICKAXE_DIAMOND);
        /* A different tool is always allowed and replaces what is equipped. */
        stock_recipe(&game, &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_AXE], 99);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_AXE));
        CHECK(game.tool_kind == TOOL_AXE);
        CHECK(game.pickaxe_tier == PICKAXE_WOOD);
        game_free(&game);
    }

    /* --- 9: selection and the tab cycle, driven through game_update ------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        const int count = MINENANO_CRAFT_RECIPE_COUNT;
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        game.crafting_selection = 0;
        /* One frame per press; the nav repeat timer is reset by each press. */
        const uint32_t down = INPUT_BACK, up = INPUT_FORWARD;
        const uint32_t left = INPUT_STRAFE_LEFT, right = INPUT_STRAFE_RIGHT;

        game_update(&game, 0, down, 0.02f);
        CHECK(game.crafting_selection == 1);
        game_update(&game, 0, down, 0.02f);
        CHECK(game.crafting_selection == 2);
        game_update(&game, 0, up, 0.02f);
        CHECK(game.crafting_selection == 1);
        /* Circular backwards past zero. */
        game.crafting_selection = 0;
        game_update(&game, 0, up, 0.02f);
        CHECK(game.crafting_selection == count - 1);
        /* Circular forwards past the end. */
        game_update(&game, 0, down, 0.02f);
        CHECK(game.crafting_selection == 0);
        /* Left and right move a page and wrap. */
        game_update(&game, 0, left, 0.02f);
        CHECK(game.crafting_selection == count - 5);
        game_update(&game, 0, right, 0.02f);
        CHECK(game.crafting_selection == 0);
        game.crafting_selection = count - 1;
        game_update(&game, 0, right, 0.02f);
        CHECK(game.crafting_selection == 4);

        /* The pane stays put while the recipe moves: left/right must not leak
           out of the craft pane as a tab change. */
        CHECK(game.inventory_open == 1);
        CHECK(game.inventory_tab == INVENTORY_TAB_CRAFT);

        /* SELECT walks the panes and wraps. */
        game.inventory_tab = INVENTORY_TAB_BLOCKS;
        game_update(&game, 0, INPUT_CRAFT, 0.02f);
        CHECK(game.inventory_tab == INVENTORY_TAB_ITEMS);
        game_update(&game, 0, INPUT_CRAFT, 0.02f);
        CHECK(game.inventory_tab == INVENTORY_TAB_CRAFT);
        game_update(&game, 0, INPUT_CRAFT, 0.02f);
        CHECK(game.inventory_tab == INVENTORY_TAB_BLOCKS);

        /* Confirming on the craft pane crafts the selected recipe, and the
           selection is what decides which one. */
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        game.crafting_selection = CRAFT_RECIPE_TORCH;
        memset(game.inventory, 0, sizeof(game.inventory));
        memset(game.material_inventory, 0, sizeof(game.material_inventory));
        const CraftRecipe *torch = &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_TORCH];
        for (uint8_t i = 0; i < torch->ingredient_count; ++i)
            stock(&game, &torch->ingredients[i], 4);
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.02f);
        CHECK(game.inventory[BLOCK_TORCH] == torch->output_count);

        /* ... and with the ingredients gone, the same press produces nothing
           and leaves the count alone. */
        memset(game.material_inventory, 0, sizeof(game.material_inventory));
        const uint8_t held_torches = game.inventory[BLOCK_TORCH];
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.02f);
        CHECK(game.inventory[BLOCK_TORCH] == held_torches);
        CHECK(game.status_message == STATUS_NEED_MATERIALS);
        game_free(&game);
    }

    /* --- 11: a craft marks the state dirty ------------------------------ */
    {
        Game game;
        new_game(&game, TEST_SEED);
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_CHEST];
        stock_recipe(&game, recipe, 99);
        const unsigned revision = game.state_revision;
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_CHEST));
        CHECK(game.state_revision != revision);
        game_free(&game);
    }

    /* --- 10: the result and the consumption survive save and load -------- */
    {
        const char *home = getenv("HOME");
        CHECK(home && home[0]);
        Game game;
        new_game(&game, TEST_SEED);
        const CraftRecipe *recipe =
            &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_BLOCK];
        stock_recipe(&game, recipe, 12);
        const unsigned per = recipe->ingredients[0].count;
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_DIAMOND_BLOCK));
        CHECK(game.inventory[BLOCK_DIAMOND_BLOCK] == 1);
        CHECK(held(&game, &recipe->ingredients[0]) == 12 - per);
        CHECK(game_save(&game));
        CHECK(game_save_progress(&game) == SAVE_COMPLETE);
        game_free(&game);

        Game reloaded;
        new_game(&reloaded, 1u);   /* a different seed first */
        CHECK(game_load(&reloaded));
        CHECK(reloaded.seed == TEST_SEED);
        drain_window(&reloaded);
        CHECK(reloaded.inventory[BLOCK_DIAMOND_BLOCK] == 1);
        CHECK(reloaded.material_inventory[recipe->ingredients[0].id] == 12 - per);
        game_free(&reloaded);
    }

    (void)puts("all craft-by-recipe checks passed successfully!");
    return 0;
}
