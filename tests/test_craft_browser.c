#include "game.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;
static int checks = 0;

#define CHECK(condition) do { \
    ++checks; \
    if (!(condition)) { \
        (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, \
                      #condition); \
        ++failures; \
    } \
} while (0)

#define CHECK_MSG(condition, ...) do { \
    ++checks; \
    if (!(condition)) { \
        (void)fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
        (void)fprintf(stderr, __VA_ARGS__); \
        (void)fputc('\n', stderr); \
        ++failures; \
    } \
} while (0)

int main(void) {
    const int count = MINENANO_CRAFT_RECIPE_COUNT;
    const int categories = game_craft_category_count();

    CHECK_MSG(categories == 5,
              "game_craft_category_count() is %d, expected 5", categories);
    CHECK_MSG(categories == CRAFT_CAT_COUNT,
              "game_craft_category_count() is %d, CRAFT_CAT_COUNT is %d",
              categories, CRAFT_CAT_COUNT);

    static const char *const category_names[] = {
        "TOOLS", "WEAPONS", "BUILDING", "UTILITY", "MATERIALS"
    };
    const int expected_categories =
        (int)(sizeof(category_names) / sizeof(category_names[0]));
    for (int c = 0; c < categories && c < expected_categories; ++c) {
        CHECK_MSG(strcmp(game_craft_category_name(c), category_names[c]) == 0,
                  "category %d is \"%s\", expected \"%s\"", c,
                  game_craft_category_name(c), category_names[c]);
    }

    CHECK_MSG(count > 0, "MINENANO_CRAFT_RECIPE_COUNT is %d", count);
    if (count <= 0) return 1;

    int hits[MINENANO_CRAFT_RECIPE_COUNT];
    for (int i = 0; i < count; ++i) hits[i] = 0;

    int walked = 0;
    for (int c = 0; c < categories; ++c) {
        const int groups = game_craft_category_group_count(c);
        CHECK_MSG(groups >= 1, "category %d (\"%s\") has %d groups", c,
                  game_craft_category_name(c), groups);
        for (int g = 0; g < groups; ++g) {
            const char *group_name = game_craft_group_name(c, g);
            CHECK_MSG(group_name != NULL && group_name[0] != '\0',
                      "category %d group %d has an empty name", c, g);
            const int variants = game_craft_group_variant_count(c, g);
            CHECK_MSG(variants >= 1,
                      "category %d group %d (\"%s\") has %d variants", c, g,
                      group_name != NULL ? group_name : "", variants);
            for (int v = 0; v < variants; ++v) {
                const int index = game_craft_group_recipe(c, g, v);
                CHECK_MSG(index >= 0 && index < count,
                          "category %d group %d (\"%s\") variant %d maps to "
                          "recipe %d, outside [0,%d)", c, g,
                          group_name != NULL ? group_name : "", v, index,
                          count);
                if (index >= 0 && index < count) ++hits[index];
                if (variants >= 2) {
                    const char *label = game_craft_variant_label(c, g, v);
                    CHECK_MSG(label != NULL && label[0] != '\0',
                              "category %d group %d (\"%s\") variant %d has an "
                              "empty label", c, g,
                              group_name != NULL ? group_name : "", v);
                }
                ++walked;
            }
        }
    }

    for (int i = 0; i < count; ++i) {
        CHECK_MSG(hits[i] == 1, "recipe %d (\"%s\") is reachable %d times", i,
                  MINENANO_CRAFT_RECIPES[i].name, hits[i]);
    }
    CHECK_MSG(walked == count,
              "the browser walk exposed %d positions for %d recipes", walked,
              count);

    CHECK_MSG(game_craft_group_recipe(CRAFT_CAT_COUNT, 0, 0) == -1,
              "a category past the end returned a recipe");
    CHECK_MSG(game_craft_group_recipe(0, -1, 0) == -1,
              "a negative group returned a recipe");
    CHECK_MSG(game_craft_group_recipe(0, 0, -1) == -1,
              "a negative variant returned a recipe");
    CHECK_MSG(game_craft_group_recipe(0, 1000000, 0) == -1,
              "a group past the end returned a recipe");

    {
        const int tools_groups =
            game_craft_category_group_count(CRAFT_CAT_TOOLS);
        int pick_group = -1;
        for (int g = 0; g < tools_groups; ++g) {
            if (strcmp(game_craft_group_name(CRAFT_CAT_TOOLS, g),
                       game_tool_name(TOOL_PICKAXE)) == 0) {
                pick_group = g;
                break;
            }
        }
        CHECK_MSG(pick_group >= 0, "TOOLS has no \"%s\" group",
                  game_tool_name(TOOL_PICKAXE));
        if (pick_group >= 0) {
            const int variants = game_craft_group_variant_count(
                CRAFT_CAT_TOOLS, pick_group);
            CHECK_MSG(variants == 4, "the pickaxe group has %d variants, "
                      "expected 4", variants);
            uint8_t tiers[4];
            int tier_count = 0;
            for (int v = 0; v < variants; ++v) {
                const int index = game_craft_group_recipe(CRAFT_CAT_TOOLS,
                                                          pick_group, v);
                CHECK_MSG(index >= 0 && index < count,
                          "pickaxe variant %d maps to recipe %d", v, index);
                if (index < 0 || index >= count) continue;
                const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[index];
                CHECK_MSG(recipe->output_kind == RECIPE_TOOL,
                          "pickaxe variant %d (\"%s\") output_kind is %u, "
                          "expected RECIPE_TOOL", v, recipe->name,
                          (unsigned)recipe->output_kind);
                CHECK_MSG(TOOL_OUTPUT_KIND(recipe->output_id) == TOOL_PICKAXE,
                          "pickaxe variant %d (\"%s\") decodes to kind %u, "
                          "expected TOOL_PICKAXE (%d)", v, recipe->name,
                          (unsigned)TOOL_OUTPUT_KIND(recipe->output_id),
                          TOOL_PICKAXE);
                if (tier_count < 4)
                    tiers[tier_count++] = TOOL_OUTPUT_TIER(recipe->output_id);
            }
            for (int i = 0; i < tier_count; ++i) {
                for (int j = i + 1; j < tier_count; ++j) {
                    CHECK_MSG(tiers[i] != tiers[j],
                              "pickaxe variants %d and %d share tier %u",
                              i, j, (unsigned)tiers[i]);
                }
            }
        }
    }

    {
        const int building_groups =
            game_craft_category_group_count(CRAFT_CAT_BUILDING);
        int slab_group = -1;
        int slab_groups = 0;
        for (int g = 0; g < building_groups; ++g) {
            if (strcmp(game_craft_group_name(CRAFT_CAT_BUILDING, g),
                       game_block_name(BLOCK_SLAB)) == 0) {
                if (slab_group < 0) slab_group = g;
                ++slab_groups;
            }
        }
        CHECK_MSG(slab_groups == 1, "BUILDING has %d \"%s\" groups, expected 1",
                  slab_groups, game_block_name(BLOCK_SLAB));
        if (slab_group >= 0) {
            const int variants = game_craft_group_variant_count(
                CRAFT_CAT_BUILDING, slab_group);
            CHECK_MSG(variants == 4, "the slab group has %d variants, "
                      "expected 4", variants);
            static const uint8_t expected[4] = {
                BLOCK_PLANKS, BLOCK_COBBLESTONE, BLOCK_STONE, BLOCK_SANDSTONE
            };
            int seen[4] = {0, 0, 0, 0};
            for (int v = 0; v < variants; ++v) {
                const int index = game_craft_group_recipe(CRAFT_CAT_BUILDING,
                                                          slab_group, v);
                CHECK_MSG(index >= 0 && index < count,
                          "slab variant %d maps to recipe %d", v, index);
                if (index < 0 || index >= count) continue;
                const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[index];
                CHECK_MSG(recipe->output_kind == RECIPE_BLOCK &&
                              recipe->output_id == BLOCK_SLAB,
                          "slab variant %d (\"%s\") outputs kind %u id %u, "
                          "expected RECIPE_BLOCK BLOCK_SLAB", v, recipe->name,
                          (unsigned)recipe->output_kind,
                          (unsigned)recipe->output_id);
                CHECK_MSG(recipe->ingredient_count >= 1,
                          "slab variant %d (\"%s\") lists no ingredient", v,
                          recipe->name);
                if (recipe->ingredient_count < 1) continue;
                for (int k = 0; k < 4; ++k) {
                    if (recipe->ingredients[0].kind == RECIPE_BLOCK &&
                        recipe->ingredients[0].id == expected[k])
                        seen[k] = 1;
                }
            }
            for (int k = 0; k < 4; ++k) {
                CHECK_MSG(seen[k], "the slab group has no variant made of "
                          "\"%s\"", game_block_name(expected[k]));
            }
        }
    }

    if (failures != 0) {
        (void)fprintf(stderr, "craft browser: %d checks, %d failures\n",
                      checks, failures);
        return 1;
    }
    (void)puts("all craft-browser checks passed");
    return 0;
}
