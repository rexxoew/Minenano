/* Crafting by recipe: select, confirm, consume, produce.
 *
 * The contract this file exists to pin down is that the player never assembles
 * anything. `CraftRecipe.pattern` is a *picture*: `game_can_craft_recipe` and
 * `game_craft_recipe` read `ingredients[]` and never look at `pattern[]`, so
 * there is no grid state to fill in and no way for a recipe to require one.
 * Every case below drives the recipe index and the slot pool totals and
 * nothing else.
 *
 * Covered, in the order the phase asked for them:
 *   1. every recipe in the catalog is well formed;
 *   2. every recipe is reachable from a stocked inventory;
 *   3. a valid craft consumes exactly the ingredients and produces the output;
 *   4. a missing ingredient refuses and consumes nothing;
 *   5. multi-unit output produces exactly output_count;
 *   6. a repeated craft works until the ingredients run out;
 *   7. a full inventory drops the result on the floor instead of destroying
 *      it, and only a full pool AND a full entity pool refuse;
 *   8. tool recipes stock the pool, coexist, and overflow to ground;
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

/* Stock an exact amount of one ingredient: clear whatever the pool holds
   first, then store. Totals span stacks; the pool is small enough that 99 of
   anything always fits from empty. */
static void stock(Game *game, const RecipeIngredient *ingredient,
                  unsigned amount) {
    (void)game_inv_remove(game, ingredient->kind, ingredient->id, 1000000u);
    (void)game_inv_add(game, ingredient->kind, ingredient->id, amount);
}

static unsigned held(const Game *game, const RecipeIngredient *ingredient) {
    return game_inv_count(game, ingredient->kind, ingredient->id);
}

/* Give the player everything the recipe needs, and nothing else. */
static void stock_recipe(Game *game, const CraftRecipe *recipe,
                         unsigned amount) {
    memset(game->slots, 0, sizeof(game->slots));
    for (uint8_t i = 0; i < recipe->ingredient_count; ++i)
        stock(game, &recipe->ingredients[i], amount);
}

/* Set an exact pool total for one kind+id (test shorthand). */
static void set_exact(Game *game, uint8_t kind, uint8_t id, unsigned amount) {
    (void)game_inv_remove(game, kind, id, 1000000u);
    (void)game_inv_add(game, kind, id, amount);
}

static int conservation(void);
static int select_opens_browser(void);

int main(void) {
    /* --- 1 and 2: the catalog is well formed and every row is reachable --- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        CHECK(MINENANO_CRAFT_RECIPE_COUNT == CRAFT_RECIPE_COUNT);
        for (int r = 0; r < MINENANO_CRAFT_RECIPE_COUNT; ++r) {
            const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[r];
            CHECK(recipe->name != NULL && recipe->name[0] != '\0');
            /* Four slots because cake folds milk, sugar, egg and wheat into
               one recipe; every older row uses three or fewer. */
            CHECK(recipe->ingredient_count >= 1 &&
                  recipe->ingredient_count <= 4);
            CHECK(recipe->output_count >= 1);
            CHECK(recipe->output_kind == RECIPE_BLOCK ||
                  recipe->output_kind == RECIPE_TOOL ||
                  recipe->output_kind == RECIPE_MATERIAL);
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

            /* Reachable: stocked. Tools land in the pool like everything
               else, so no equipped-slot setup is needed. */
            stock_recipe(&game, recipe, 99);
            CHECK(game_can_craft_recipe(&game, (uint8_t)r));
            const unsigned revision = game.state_revision;
            CHECK(game_craft_recipe(&game, (uint8_t)r));
            CHECK(game.state_revision == revision + 1);
            if (recipe->output_kind == RECIPE_BLOCK) {
                CHECK(game_inv_count(&game, RECIPE_BLOCK, recipe->output_id) ==
                      recipe->output_count);
            } else if (recipe->output_kind == RECIPE_MATERIAL) {
                CHECK(game_inv_count(&game, RECIPE_MATERIAL,
                                     recipe->output_id) ==
                      recipe->output_count);
            } else {
                const uint8_t kind = TOOL_OUTPUT_KIND(recipe->output_id);
                const uint8_t tier = TOOL_OUTPUT_TIER(recipe->output_id);
                CHECK(game_inv_count(&game, RECIPE_TOOL,
                                     recipe->output_id) == 1);
                /* Full wear on a fresh craft, in its own slot. */
                int found = 0;
                for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
                    if (game.slots[i].count > 0 &&
                        game.slots[i].kind == RECIPE_TOOL &&
                        game.slots[i].id == recipe->output_id) {
                        found = 1;
                        CHECK(game.slots[i].durability ==
                              (unsigned)tool_durability_for(kind, tier));
                    }
                }
                CHECK(found);
            }
        }
        game_free(&game);
        (void)printf("catalog: %d recipes well formed and craftable\n",
                       MINENANO_CRAFT_RECIPE_COUNT);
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
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_WOOD_STAIRS) ==
              recipe->output_count);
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
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_FURNACE) == 0);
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
            CHECK(game_inv_count(&game, RECIPE_BLOCK, recipe->output_id) ==
                  recipe->output_count);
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
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_WOOD_STAIRS) ==
              recipe->output_count * crafts);
        CHECK(held(&game, &recipe->ingredients[0]) == 0);
        CHECK(!game_can_craft_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS));
        CHECK(!game_craft_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS));
        game_free(&game);
    }

    /* --- 7: a full pool sends the result to the floor; only a world with
           nowhere left to put it refuses, and then it consumes nothing ---- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_FURNACE];
        stock_recipe(&game, recipe, 99);
        /* Fill the pool: the output stack at cap plus full filler stacks in
           every other slot, so the furnace output has nowhere to go. */
        set_exact(&game, RECIPE_BLOCK, BLOCK_FURNACE, 99);
        int filler = 0;
        for (int id = 1; id < BLOCK_COUNT && filler < 34; ++id) {
            if (id == BLOCK_FURNACE || id == BLOCK_COBBLESTONE) continue;
            set_exact(&game, RECIPE_BLOCK, (uint8_t)id, 99);
            ++filler;
        }
        CHECK(filler == 34);
        CHECK(inv_empty_slots(game.slots) == 0);
        const unsigned cobble_before = held(&game, &recipe->ingredients[0]);
        /* The pool has no room but the world does: the craft proceeds and the
           result becomes an entity. Nothing is ever destroyed by a full
           inventory — it is either stored or dropped (docs §13). */
        CHECK(game_can_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_FURNACE) == 99);
        CHECK(held(&game, &recipe->ingredients[0]) ==
              cobble_before - recipe->ingredients[0].count);
        {
            int dropped = 0;
            for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
                const ItemEntity *entity = &game.items[i];
                if (entity->alive && entity->kind == RECIPE_BLOCK &&
                    entity->id == BLOCK_FURNACE &&
                    entity->count == recipe->output_count)
                    ++dropped;
            }
            CHECK(dropped == 1);
        }
        /* Fill the entity pool too: with nowhere at all to put the result the
           craft refuses, and the refusal spends nothing. */
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
            (void)game_spawn_item(&game, RECIPE_BLOCK, BLOCK_DIRT, 1,
                                  (float)i, 64.0f, 0.0f);
        {
            const unsigned cobble_after = held(&game, &recipe->ingredients[0]);
            CHECK(!game_can_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
            CHECK(!game_craft_recipe(&game, CRAFT_RECIPE_FURNACE));
            CHECK(held(&game, &recipe->ingredients[0]) == cobble_after);
        }
        game_free(&game);
    }

    /* --- 8: tools land in the pool, each with its own wear ----------- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        stock_recipe(&game, &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_PICK], 99);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
        const uint8_t wood_pick = TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD);
        CHECK(game_inv_count(&game, RECIPE_TOOL, wood_pick) == 1);
        /* Crafting the same tool again is allowed: the pool holds as many
           as fit, and nothing equipped is thrown away. */
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_PLANKS, 99) == 0);
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_STICK, 99) == 0);
        CHECK(game_can_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
        CHECK(game_inv_count(&game, RECIPE_TOOL, wood_pick) == 2);
        /* A better tier coexists beside them (pool untouched between the
           crafts, so all three assertions read the same pool). */
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE, 99) == 0);
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_STICK, 99) == 0);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_STONE_PICK));
        CHECK(game_inv_count(&game, RECIPE_TOOL,
                             TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_STONE)) == 1);
        CHECK(game_inv_count(&game, RECIPE_TOOL, wood_pick) == 2);
        /* A different tool joins the pool; nothing equips by itself. */
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_PLANKS, 99) == 0);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_AXE));
        CHECK(game_inv_count(&game, RECIPE_TOOL,
                             TOOL_OUTPUT(TOOL_AXE, PICKAXE_WOOD)) == 1);
        CHECK(game.tool_kind == TOOL_NONE);
        /* A full pool sends the tool to the ground instead of refusing.
           Ingredients go straight into the last two slots (stock_recipe
           would wipe the dirt fill). */
        memset(game.slots, 0, sizeof(game.slots));
        for (int i = 0; i < 34; ++i) {
            game.slots[i].kind = RECIPE_BLOCK;
            game.slots[i].id = BLOCK_DIRT;
            game.slots[i].count = 99;
        }
        CHECK(game_inv_add(&game, RECIPE_BLOCK, BLOCK_PLANKS, 99) == 0);
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_STICK, 64) == 0);
        CHECK(game_craft_recipe(&game, CRAFT_RECIPE_WOOD_PICK));
        CHECK(game_inv_count(&game, RECIPE_TOOL, wood_pick) == 0);
        int dropped = 0;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
            if (game.items[i].alive &&
                game.items[i].kind == RECIPE_TOOL &&
                game.items[i].id == wood_pick)
                dropped = 1;
        CHECK(dropped);
        game_free(&game);
    }

    /* --- 9: categorized browser navigation, driven through game_update --- */
    {
        Game game;
        new_game(&game, TEST_SEED);
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        game.craft_category = CRAFT_CAT_TOOLS;
        game.craft_group = 0;
        game.craft_variant = 0;
        /* One frame per press; the nav repeat timer is reset by each press. */
        const uint32_t down = INPUT_BACK, up = INPUT_FORWARD;
        const uint32_t left = INPUT_STRAFE_LEFT, right = INPUT_STRAFE_RIGHT;
        const uint32_t next_variant = INPUT_HOTBAR_NEXT,
                       prev_variant = INPUT_HOTBAR_PREV;

        /* The first frame resolves the selection from the cursor: the first
           TOOLS item is the pickaxe, not recipe 0. */
        game_update(&game, 0, 0, 0.02f);
        CHECK(game.crafting_selection ==
              game_craft_group_recipe(CRAFT_CAT_TOOLS, 0, 0));
        /* UP/DOWN move the item within the category, wrapping. */
        const int tool_groups = game_craft_category_group_count(CRAFT_CAT_TOOLS);
        CHECK(tool_groups > 1);
        game_update(&game, 0, down, 0.02f);
        CHECK(game.craft_group == 1);
        game_update(&game, 0, down, 0.02f);
        CHECK(game.craft_group == 2);
        game_update(&game, 0, up, 0.02f);
        CHECK(game.craft_group == 1);
        game.craft_group = 0;
        game_update(&game, 0, up, 0.02f);
        CHECK(game.craft_group == tool_groups - 1);
        game_update(&game, 0, down, 0.02f);
        CHECK(game.craft_group == 0);
        /* L+LEFT/RIGHT walk the variants of the item. */
        CHECK(game_craft_group_variant_count(CRAFT_CAT_TOOLS, 0) >= 2);
        game.craft_group = 0;
        game.craft_variant = 0;
        game_update(&game, 0, next_variant, 0.02f);
        CHECK(game.craft_variant == 1);
        CHECK(game.crafting_selection ==
              game_craft_group_recipe(CRAFT_CAT_TOOLS, 0, 1));
        game_update(&game, 0, prev_variant, 0.02f);
        CHECK(game.craft_variant == 0);
        /* LEFT/RIGHT change the category and reset item and variant. */
        game.craft_category = CRAFT_CAT_TOOLS;
        game.craft_group = 2;
        game.craft_variant = 1;
        game_update(&game, 0, right, 0.02f);
        CHECK(game.craft_category != CRAFT_CAT_TOOLS);
        CHECK(game.craft_group == 0 && game.craft_variant == 0);
        game_update(&game, 0, left, 0.02f);
        CHECK(game.craft_category == CRAFT_CAT_TOOLS);

        /* The pane stays put while the browser moves: left/right must not leak
           out of the craft pane as a tab change. */
        CHECK(game.inventory_open == 1);
        CHECK(game.inventory_tab == INVENTORY_TAB_CRAFT);

        /* SELECT walks the panes and wraps. */
        game.inventory_tab = INVENTORY_TAB_INVENTORY;
        game_update(&game, 0, INPUT_CRAFT, 0.02f);
        CHECK(game.inventory_tab == INVENTORY_TAB_CATALOG);
        game_update(&game, 0, INPUT_CRAFT, 0.02f);
        CHECK(game.inventory_tab == INVENTORY_TAB_CRAFT);
        game_update(&game, 0, INPUT_CRAFT, 0.02f);
        CHECK(game.inventory_tab == INVENTORY_TAB_INVENTORY);

        /* Confirming on the craft pane crafts the recipe under the cursor. */
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        memset(game.slots, 0, sizeof(game.slots));
        const CraftRecipe *torch = &MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_TORCH];
        for (uint8_t i = 0; i < torch->ingredient_count; ++i)
            stock(&game, &torch->ingredients[i], 4);
        /* Put the cursor on the torch recipe: the categorized browser keeps
           the resolved index in step with (category, item, variant). */
        for (int c = 0; c < game_craft_category_count(); ++c)
            for (int g = 0; g < game_craft_category_group_count(c); ++g)
                for (int v = 0; v < game_craft_group_variant_count(c, g); ++v)
                    if (game_craft_group_recipe(c, g, v) == CRAFT_RECIPE_TORCH) {
                        game.craft_category = (uint8_t)c;
                        game.craft_group = (uint8_t)g;
                        game.craft_variant = (uint8_t)v;
                    }
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.02f);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_TORCH) ==
              torch->output_count);

        /* ... and with the ingredients gone, the same press produces nothing
           and leaves the count alone. */
        for (uint8_t i = 0; i < torch->ingredient_count; ++i)
            (void)game_inv_remove(&game, torch->ingredients[i].kind,
                                   torch->ingredients[i].id, 1000000u);
        const unsigned held_torches =
            game_inv_count(&game, RECIPE_BLOCK, BLOCK_TORCH);
        game_update(&game, 0, INPUT_MENU_CONFIRM, 0.02f);
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_TORCH) == held_torches);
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
        CHECK(game_inv_count(&game, RECIPE_BLOCK, BLOCK_DIAMOND_BLOCK) == 1);
        CHECK(held(&game, &recipe->ingredients[0]) == 12 - per);
        CHECK(game_save(&game));
        CHECK(game_save_progress(&game) == SAVE_COMPLETE);
        game_free(&game);

        Game reloaded;
        new_game(&reloaded, 1u);   /* a different seed first */
        CHECK(game_load(&reloaded));
        CHECK(reloaded.seed == TEST_SEED);
        drain_window(&reloaded);
        CHECK(game_inv_count(&reloaded, RECIPE_BLOCK, BLOCK_DIAMOND_BLOCK) ==
              1);
        CHECK(game_inv_count(&reloaded, recipe->ingredients[0].kind,
                             recipe->ingredients[0].id) == 12 - per);
        game_free(&reloaded);
    }

    (void)puts("all craft-by-recipe checks passed successfully!");
    return conservation() + select_opens_browser();
}

/* --- 12: conservation across all 80 (no loss, no dupe) ------------------
    Exact stock, one craft through the gameplay path, then every cell of both
    stock arrays must match before-minus-listed-plus-produced. Tool recipes
    land their tool in the pool at full wear. */
static int conservation(void) {
    int failures = 0;
    for (int r = 0; r < MINENANO_CRAFT_RECIPE_COUNT; ++r) {
        Game game;
        new_game(&game, TEST_SEED);
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[r];
        for (uint8_t i = 0; i < recipe->ingredient_count; ++i)
            stock(&game, &recipe->ingredients[i],
                  recipe->ingredients[i].count);
        unsigned inv_before[BLOCK_COUNT], mat_before[ITEM_COUNT];
        for (int id = 0; id < BLOCK_COUNT; ++id)
            inv_before[id] = game_inv_count(&game, RECIPE_BLOCK, (uint8_t)id);
        for (int id = 0; id < ITEM_COUNT; ++id)
            mat_before[id] =
                game_inv_count(&game, RECIPE_MATERIAL, (uint8_t)id);
        if (!game_craft_recipe(&game, (uint8_t)r)) {
            (void)fprintf(stderr, "FAIL conservation setup: recipe %d (%s) "
                                  "refused exact stock\n",
                          r, recipe->name);
            ++failures;
            game_free(&game);
            continue;
        }
        for (int id = 0; id < BLOCK_COUNT; ++id) {
            unsigned want = inv_before[id];
            for (uint8_t i = 0; i < recipe->ingredient_count; ++i)
                if (recipe->ingredients[i].kind == RECIPE_BLOCK &&
                    recipe->ingredients[i].id == (uint8_t)id)
                    want -= recipe->ingredients[i].count;
            if (recipe->output_kind == RECIPE_BLOCK &&
                recipe->output_id == (uint8_t)id)
                want += recipe->output_count;
            if (game_inv_count(&game, RECIPE_BLOCK, (uint8_t)id) != want) {
                (void)fprintf(stderr, "FAIL conservation: recipe %d (%s) "
                                      "block %d has %u, want %u\n",
                              r, recipe->name, id,
                              game_inv_count(&game, RECIPE_BLOCK,
                                             (uint8_t)id),
                              want);
                ++failures;
            }
        }
        for (int id = 0; id < ITEM_COUNT; ++id) {
            unsigned want = mat_before[id];
            for (uint8_t i = 0; i < recipe->ingredient_count; ++i)
                if (recipe->ingredients[i].kind == RECIPE_MATERIAL &&
                    recipe->ingredients[i].id == (uint8_t)id)
                    want -= recipe->ingredients[i].count;
            if (recipe->output_kind == RECIPE_MATERIAL &&
                recipe->output_id == (uint8_t)id)
                want += recipe->output_count;
            if (game_inv_count(&game, RECIPE_MATERIAL, (uint8_t)id) != want) {
                (void)fprintf(stderr, "FAIL conservation: recipe %d (%s) "
                                      "material %d has %u, want %u\n",
                              r, recipe->name, id,
                              game_inv_count(&game, RECIPE_MATERIAL,
                                             (uint8_t)id),
                              want);
                ++failures;
            }
        }
        if (recipe->output_kind == RECIPE_TOOL) {
            const uint8_t kind = TOOL_OUTPUT_KIND(recipe->output_id);
            const uint8_t tier = TOOL_OUTPUT_TIER(recipe->output_id);
            if (game_inv_count(&game, RECIPE_TOOL, recipe->output_id) != 1) {
                (void)fprintf(stderr, "FAIL conservation: recipe %d (%s) did "
                                      "not stock its tool\n",
                              r, recipe->name);
                ++failures;
            }
            for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
                if (game.slots[i].count > 0 &&
                    game.slots[i].kind == RECIPE_TOOL &&
                    game.slots[i].id == recipe->output_id &&
                    game.slots[i].durability !=
                        (unsigned)tool_durability_for(kind, tier)) {
                    (void)fprintf(stderr, "FAIL conservation: recipe %d (%s) "
                                          "tool not at full wear\n",
                                  r, recipe->name);
                    ++failures;
                }
            }
        }
        game_free(&game);
    }
    if (failures == 0)
        (void)printf("conservation: %d recipes, nothing lost, nothing duped\n",
                     MINENANO_CRAFT_RECIPE_COUNT);
    return failures;
}

/* --- 13: Select outside a table/furnace browses, never auto-crafts -----
   INPUT_CRAFT with no crafting table or furnace in reach must open the
   inventory on the recipe pane and leave every stock untouched (the old
   2x2 quick-craft fired from a screen-opening button). */
static int select_opens_browser(void) {
    Game game;
    new_game(&game, TEST_SEED);
    /* Stock wood the retired quick-craft would have spent on planks. */
    memset(game.slots, 0, sizeof(game.slots));
    (void)game_inv_add(&game, RECIPE_BLOCK, BLOCK_WOOD, 4);
    game_update(&game, 0, INPUT_CRAFT, 0.02f);
    int failures = 0;
    if (!game.inventory_open) {
        (void)fputs("FAIL select: inventory did not open\n", stderr);
        ++failures;
    }
    if (game.inventory_tab != INVENTORY_TAB_CRAFT) {
        (void)fputs("FAIL select: inventory did not open on the craft pane\n",
                    stderr);
        ++failures;
    }
    if (game_inv_count(&game, RECIPE_BLOCK, BLOCK_WOOD) != 4 ||
        game_inv_count(&game, RECIPE_BLOCK, BLOCK_PLANKS) != 0 ||
        game_inv_count(&game, RECIPE_MATERIAL, ITEM_STICK) != 0) {
        (void)fputs("FAIL select: stocks moved without a recipe confirm\n",
                    stderr);
        ++failures;
    }
    game_free(&game);
    if (failures == 0)
        (void)puts("select: opens the recipe browser, crafts nothing");
    return failures;
}
