#include "game.h"
#include "shapes.h"
#include "worldgen.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__linux__)
#include <unistd.h>   /* sysconf(_SC_PAGESIZE) for the performance overlay */
#endif

/* Hotbar order also drives the inventory overlay and the hotbar strip. */
const uint8_t MINENANO_HOTBAR[] = {
    BLOCK_GRASS, BLOCK_DIRT, BLOCK_STONE, BLOCK_COBBLESTONE, BLOCK_WOOD,
    BLOCK_PLANKS, BLOCK_LEAVES, BLOCK_SAND, BLOCK_COAL_ORE
};
const int MINENANO_HOTBAR_SLOTS =
    (int)(sizeof(MINENANO_HOTBAR) / sizeof(MINENANO_HOTBAR[0]));

const uint8_t MINENANO_BLOCK_LIST[] = {
    BLOCK_GRASS, BLOCK_DIRT, BLOCK_STONE, BLOCK_WOOD, BLOCK_LEAVES,
    BLOCK_BIRCH_WOOD, BLOCK_BIRCH_LEAVES, BLOCK_SPRUCE_WOOD,
    BLOCK_SPRUCE_LEAVES,
    BLOCK_PLANKS, BLOCK_SAND, BLOCK_COBBLESTONE, BLOCK_COAL_ORE,
    BLOCK_SAPLING, BLOCK_GRAVEL, BLOCK_GOLD_ORE, BLOCK_IRON_ORE, BLOCK_SPONGE,
    BLOCK_GLASS, BLOCK_LAPIS_ORE, BLOCK_LAPIS_BLOCK, BLOCK_DISPENSER,
    BLOCK_SANDSTONE, BLOCK_NOTE_BLOCK, BLOCK_BED, BLOCK_POWERED_RAIL,
    BLOCK_DETECTOR_RAIL, BLOCK_STICKY_PISTON, BLOCK_COBWEB, BLOCK_TALL_GRASS,
    BLOCK_DEAD_BUSH, BLOCK_PISTON, BLOCK_WOOL, BLOCK_DANDELION, BLOCK_ROSE,
    BLOCK_BROWN_MUSHROOM, BLOCK_RED_MUSHROOM, BLOCK_GOLD_BLOCK, BLOCK_IRON_BLOCK,
    BLOCK_DOUBLE_SLAB, BLOCK_SLAB, BLOCK_BRICKS, BLOCK_TNT, BLOCK_BOOKSHELF,
    BLOCK_MOSSY_COBBLESTONE, BLOCK_OBSIDIAN, BLOCK_TORCH,
    BLOCK_WOOD_STAIRS, BLOCK_CHEST, BLOCK_REDSTONE_WIRE, BLOCK_DIAMOND_ORE,
    BLOCK_DIAMOND_BLOCK, BLOCK_CRAFTING_TABLE, BLOCK_CROPS, BLOCK_FARMLAND,
    BLOCK_FURNACE, BLOCK_STANDING_SIGN, BLOCK_WOOD_DOOR, BLOCK_LADDER,
    BLOCK_RAIL, BLOCK_COBBLESTONE_STAIRS, BLOCK_LEVER,
    BLOCK_STONE_PRESSURE_PLATE, BLOCK_IRON_DOOR, BLOCK_WOOD_PRESSURE_PLATE,
    BLOCK_REDSTONE_ORE, BLOCK_REDSTONE_TORCH_ON, BLOCK_STONE_BUTTON,
    BLOCK_SNOW_LAYER, BLOCK_ICE, BLOCK_SNOW_BLOCK, BLOCK_CACTUS, BLOCK_CLAY,
    BLOCK_SUGAR_CANE, BLOCK_JUKEBOX, BLOCK_FENCE, BLOCK_PUMPKIN,
    BLOCK_NETHERRACK, BLOCK_SOUL_SAND, BLOCK_GLOWSTONE, BLOCK_JACK_O_LANTERN,
    BLOCK_CAKE, BLOCK_REDSTONE_REPEATER_OFF, BLOCK_TRAPDOOR
};
const int MINENANO_BLOCK_COUNT =
    (int)(sizeof(MINENANO_BLOCK_LIST) / sizeof(MINENANO_BLOCK_LIST[0]));

#define RB(id, count) {RECIPE_BLOCK, (id), (count)}
#define RM(id, count) {RECIPE_MATERIAL, (id), (count)}
/* There was a third macro here, RPICK, expanding to `{RECIPE_PICKAXE, ...}`.
   RECIPE_PICKAXE has never existed — the kinds are RECIPE_BLOCK,
   RECIPE_MATERIAL and RECIPE_TOOL — and the macro was never expanded, so it
   compiled and sat there looking like a supported ingredient kind. Removed
   rather than corrected: no recipe needs a fourth kind. */
const CraftRecipe MINENANO_CRAFT_RECIPES[] = {
    {"FURNACE", RECIPE_BLOCK, BLOCK_FURNACE, 1, 1,
     {RB(BLOCK_COBBLESTONE, 8)}, {1,1,1, 1,0,1, 1,1,1}},
    {"CHEST", RECIPE_BLOCK, BLOCK_CHEST, 1, 1,
     {RB(BLOCK_PLANKS, 8)}, {1,1,1, 1,0,1, 1,1,1}},
    /* The pattern is the picture only — the craft reads `ingredients` — but it
       still has to be the recipe's own picture. This one drew the coal and the
       stick in rows 0 and 1 while docs/CRAFTING_RECIPES.md specifies
       "... /.K. /.S.", rows 1 and 2; every other documented recipe matched
       exactly, which is what made this the odd one out rather than a change of
       convention. Corrected to the documented shape. */
    {"TORCH x4", RECIPE_BLOCK, BLOCK_TORCH, 4, 2,
     {RM(ITEM_COAL, 1), RM(ITEM_STICK, 1)}, {0,0,0, 0,1,0, 0,2,0}},
    {"WOOD STAIRS x4", RECIPE_BLOCK, BLOCK_WOOD_STAIRS, 4, 1,
     {RB(BLOCK_PLANKS, 6)}, {1,0,0, 1,1,0, 1,1,1}},
    {"COBBLE STAIRS x4", RECIPE_BLOCK, BLOCK_COBBLESTONE_STAIRS, 4, 1,
     {RB(BLOCK_COBBLESTONE, 6)}, {1,0,0, 1,1,0, 1,1,1}},
    {"FENCE x2", RECIPE_BLOCK, BLOCK_FENCE, 2, 1,
     {RM(ITEM_STICK, 6)}, {0,0,0, 1,1,1, 1,1,1}},
    {"LADDER x3", RECIPE_BLOCK, BLOCK_LADDER, 3, 1,
     {RM(ITEM_STICK, 7)}, {1,0,1, 1,1,1, 1,0,1}},
    {"TRAPDOOR x2", RECIPE_BLOCK, BLOCK_TRAPDOOR, 2, 1,
     {RB(BLOCK_PLANKS, 6)}, {1,1,1, 1,1,1, 0,0,0}},
    {"WOOD DOOR x3", RECIPE_BLOCK, BLOCK_WOOD_DOOR, 3, 1,
     {RB(BLOCK_PLANKS, 6)}, {1,1,0, 1,1,0, 1,1,0}},
    {"WOOD PICKAXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD), 1, 2,
     {RB(BLOCK_PLANKS, 3), RM(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    {"STONE PICKAXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_STONE), 1, 2,
     {RB(BLOCK_COBBLESTONE, 3), RM(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    {"IRON PICKAXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_IRON), 1, 2,
     {RM(ITEM_IRON_INGOT, 3), RM(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    {"DIAMOND PICKAXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_DIAMOND), 1, 2,
     {RM(ITEM_DIAMOND, 3), RM(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    /* B4: the rest of the classic tool set. Every tool shares the tier
       durability table and the tier speed curve; what differs is which blocks
       it is the right tool for (mining_best_tool) and the recipe shape. */
    {"WOOD AXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_AXE, PICKAXE_WOOD), 1, 2,
     {RB(BLOCK_PLANKS, 3), RM(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {"STONE AXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_AXE, PICKAXE_STONE), 1, 2,
     {RB(BLOCK_COBBLESTONE, 3), RM(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {"IRON AXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_AXE, PICKAXE_IRON), 1, 2,
     {RM(ITEM_IRON_INGOT, 3), RM(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {"DIAMOND AXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_AXE, PICKAXE_DIAMOND), 1, 2,
     {RM(ITEM_DIAMOND, 3), RM(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {"WOOD SHOVEL", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_WOOD), 1, 2,
     {RB(BLOCK_PLANKS, 1), RM(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {"STONE SHOVEL", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_STONE), 1, 2,
     {RB(BLOCK_COBBLESTONE, 1), RM(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {"IRON SHOVEL", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_IRON), 1, 2,
     {RM(ITEM_IRON_INGOT, 1), RM(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {"DIAMOND SHOVEL", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_DIAMOND), 1, 2,
     {RM(ITEM_DIAMOND, 1), RM(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {"WOOD SWORD", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SWORD, PICKAXE_WOOD), 1, 2,
     {RB(BLOCK_PLANKS, 2), RM(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {"STONE SWORD", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SWORD, PICKAXE_STONE), 1, 2,
     {RB(BLOCK_COBBLESTONE, 2), RM(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {"IRON SWORD", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SWORD, PICKAXE_IRON), 1, 2,
     {RM(ITEM_IRON_INGOT, 2), RM(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {"DIAMOND SWORD", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SWORD, PICKAXE_DIAMOND), 1, 2,
     {RM(ITEM_DIAMOND, 2), RM(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {"SHEARS", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SHEARS, TIER_SHEARS), 1, 1,
     {RM(ITEM_IRON_INGOT, 2)}, {0,1,0, 1,0,0, 0,0,0}},
    {"IRON BLOCK", RECIPE_BLOCK, BLOCK_IRON_BLOCK, 1, 1,
     {RM(ITEM_IRON_INGOT, 9)}, {1,1,1, 1,1,1, 1,1,1}},
    {"GOLD BLOCK", RECIPE_BLOCK, BLOCK_GOLD_BLOCK, 1, 1,
     {RM(ITEM_GOLD_INGOT, 9)}, {1,1,1, 1,1,1, 1,1,1}},
    {"DIAMOND BLOCK", RECIPE_BLOCK, BLOCK_DIAMOND_BLOCK, 1, 1,
     {RM(ITEM_DIAMOND, 9)}, {1,1,1, 1,1,1, 1,1,1}},
    {"LAPIS BLOCK", RECIPE_BLOCK, BLOCK_LAPIS_BLOCK, 1, 1,
     {RM(ITEM_LAPIS_LAZULI, 9)}, {1,1,1, 1,1,1, 1,1,1}},
    {"JUKEBOX", RECIPE_BLOCK, BLOCK_JUKEBOX, 1, 2,
     {RB(BLOCK_PLANKS, 8), RM(ITEM_DIAMOND, 1)}, {1,1,1, 1,2,1, 1,1,1}},
    {"NOTE BLOCK", RECIPE_BLOCK, BLOCK_NOTE_BLOCK, 1, 2,
     {RB(BLOCK_PLANKS, 8), RM(ITEM_REDSTONE_DUST, 1)}, {1,1,1, 1,2,1, 1,1,1}},
    /* --- B7 expansion -----------------------------------------------------
       The device is too small for a manual 3x3 grid, so crafting stays
       recipe-first: every entry below is browsable and made with A. Each one
       uses only ingredients that exist in the 97-id catalog and only materials
       the world can actually yield, so nothing here is a dead end. Three
       ingredients is the panel's limit (draw_crafting prints one line per
       ingredient inside a 142 px panel). */
    {"SANDSTONE", RECIPE_BLOCK, BLOCK_SANDSTONE, 1, 1,
     {RB(BLOCK_SAND, 4)}, {1,1,0, 1,1,0, 0,0,0}},
    {"WOOD SLAB x6", RECIPE_BLOCK, BLOCK_SLAB, 6, 1,
     {RB(BLOCK_PLANKS, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {"COBBLE SLAB x6", RECIPE_BLOCK, BLOCK_SLAB, 6, 1,
     {RB(BLOCK_COBBLESTONE, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {"STONE SLAB x6", RECIPE_BLOCK, BLOCK_SLAB, 6, 1,
     {RB(BLOCK_STONE, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {"SANDSTONE SLAB x6", RECIPE_BLOCK, BLOCK_SLAB, 6, 1,
     {RB(BLOCK_SANDSTONE, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {"IRON DOOR x3", RECIPE_BLOCK, BLOCK_IRON_DOOR, 3, 1,
     {RM(ITEM_IRON_INGOT, 6)}, {1,1,0, 1,1,0, 1,1,0}},
    {"SIGN x3", RECIPE_BLOCK, BLOCK_STANDING_SIGN, 3, 2,
     {RB(BLOCK_PLANKS, 6), RM(ITEM_STICK, 1)}, {1,1,1, 1,1,1, 0,2,0}},
    {"LEVER", RECIPE_BLOCK, BLOCK_LEVER, 1, 2,
     {RM(ITEM_STICK, 1), RB(BLOCK_COBBLESTONE, 1)}, {0,0,0, 0,1,0, 0,2,0}},
    {"STONE BUTTON", RECIPE_BLOCK, BLOCK_STONE_BUTTON, 1, 1,
     {RB(BLOCK_STONE, 1)}, {0,0,0, 0,1,0, 0,0,0}},
    {"WOOD PLATE", RECIPE_BLOCK, BLOCK_WOOD_PRESSURE_PLATE, 1, 1,
     {RB(BLOCK_PLANKS, 2)}, {0,0,0, 1,1,0, 0,0,0}},
    {"STONE PLATE", RECIPE_BLOCK, BLOCK_STONE_PRESSURE_PLATE, 1, 1,
     {RB(BLOCK_STONE, 2)}, {0,0,0, 1,1,0, 0,0,0}},
    {"REDSTONE TORCH", RECIPE_BLOCK, BLOCK_REDSTONE_TORCH_ON, 1, 2,
     {RM(ITEM_STICK, 1), RM(ITEM_REDSTONE_DUST, 1)}, {0,1,0, 0,2,0, 0,0,0}},
    {"RAIL x16", RECIPE_BLOCK, BLOCK_RAIL, 16, 2,
     {RM(ITEM_IRON_INGOT, 6), RM(ITEM_STICK, 1)}, {1,1,1, 0,2,0, 1,1,1}},
    {"POWERED RAIL x6", RECIPE_BLOCK, BLOCK_POWERED_RAIL, 6, 3,
     {RM(ITEM_GOLD_INGOT, 6), RM(ITEM_STICK, 1), RM(ITEM_REDSTONE_DUST, 1)},
     {1,1,1, 0,2,0, 0,3,0}},
    /* --- 2x2 essentials (ex-quick-craft) ----------------------------------
       Select no longer auto-fires these, so they live in the browser like
       every other recipe. Same yields as the retired chain: 1 wood -> 4
       planks, 2 planks -> 4 sticks, 4 planks -> 1 table. STICK is the first
       recipe whose output is a material, not a block or a tool. */
    {"PLANKS x4", RECIPE_BLOCK, BLOCK_PLANKS, 4, 1,
     {RB(BLOCK_WOOD, 1)}, {1,0,0, 0,0,0, 0,0,0}},
    {"STICK x4", RECIPE_MATERIAL, ITEM_STICK, 4, 1,
     {RB(BLOCK_PLANKS, 2)}, {0,1,0, 0,1,0, 0,0,0}},
    {"CRAFTING TABLE", RECIPE_BLOCK, BLOCK_CRAFTING_TABLE, 1, 1,
     {RB(BLOCK_PLANKS, 4)}, {1,1,0, 1,1,0, 0,0,0}}
};
const int MINENANO_CRAFT_RECIPE_COUNT =
    (int)(sizeof(MINENANO_CRAFT_RECIPES) / sizeof(MINENANO_CRAFT_RECIPES[0]));

/* The CRAFT_RECIPE_* names in game.h are indices into the table above, so a
   name that drifts out of step with the table silently selects the wrong
   recipe. That had already happened: the list stopped matching at index 13 and
   CRAFT_RECIPE_DIAMOND_BLOCK named a row the table fills with IRON AXE. It
   survived because only two tests used a name, both below the break.
   These asserts are the guard: adding a row without updating the list fails
   the build. The count check catches insertions and removals; the row checks
   catch a reorder, which the count cannot see. */
_Static_assert(CRAFT_RECIPE_COUNT ==
                   (int)(sizeof(MINENANO_CRAFT_RECIPES) /
                         sizeof(MINENANO_CRAFT_RECIPES[0])),
               "CRAFT_RECIPE_* must name every row of MINENANO_CRAFT_RECIPES");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_STAIRS].output_id ==
                   BLOCK_WOOD_STAIRS,
               "CRAFT_RECIPE_WOOD_STAIRS is not the wood-stairs row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_PICK].output_id ==
                   TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_DIAMOND),
               "CRAFT_RECIPE_DIAMOND_PICK is not the diamond-pickaxe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_BLOCK].output_id ==
                   BLOCK_IRON_BLOCK,
               "CRAFT_RECIPE_IRON_BLOCK is not the iron-block row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_BLOCK].output_id ==
                   BLOCK_DIAMOND_BLOCK,
               "CRAFT_RECIPE_DIAMOND_BLOCK is not the diamond-block row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_POWERED_RAIL].output_id ==
                   BLOCK_POWERED_RAIL,
                "CRAFT_RECIPE_POWERED_RAIL is not the last row");
/* Full-row guard: every CRAFT_RECIPE_* name is pinned to its table row's
   output, so any insertion, removal or reorder that forgets game.h fails the
   build (the count check above only sees insertions/removals, and the five
   spot checks below it could not see a swap between unchecked rows). */
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_FURNACE].output_id ==
                   BLOCK_FURNACE,
                "CRAFT_RECIPE_FURNACE is not the furnace row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_CHEST].output_id ==
                   BLOCK_CHEST,
                "CRAFT_RECIPE_CHEST is not the chest row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_TORCH].output_id ==
                   BLOCK_TORCH,
                "CRAFT_RECIPE_TORCH is not the torch row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_COBBLE_STAIRS].output_id ==
                   BLOCK_COBBLESTONE_STAIRS,
                "CRAFT_RECIPE_COBBLE_STAIRS is not the cobble-stairs row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_FENCE].output_id ==
                   BLOCK_FENCE,
                "CRAFT_RECIPE_FENCE is not the fence row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_LADDER].output_id ==
                   BLOCK_LADDER,
                "CRAFT_RECIPE_LADDER is not the ladder row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_TRAPDOOR].output_id ==
                   BLOCK_TRAPDOOR,
                "CRAFT_RECIPE_TRAPDOOR is not the trapdoor row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_DOOR].output_id ==
                   BLOCK_WOOD_DOOR,
                "CRAFT_RECIPE_WOOD_DOOR is not the wood-door row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_PICK].output_id ==
                   TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD),
                "CRAFT_RECIPE_WOOD_PICK is not the wood-pickaxe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_PICK].output_id ==
                   TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_STONE),
                "CRAFT_RECIPE_STONE_PICK is not the stone-pickaxe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_PICK].output_id ==
                   TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_IRON),
                "CRAFT_RECIPE_IRON_PICK is not the iron-pickaxe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_AXE].output_id ==
                   TOOL_OUTPUT(TOOL_AXE, PICKAXE_WOOD),
                "CRAFT_RECIPE_WOOD_AXE is not the wood-axe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_AXE].output_id ==
                   TOOL_OUTPUT(TOOL_AXE, PICKAXE_STONE),
                "CRAFT_RECIPE_STONE_AXE is not the stone-axe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_AXE].output_id ==
                   TOOL_OUTPUT(TOOL_AXE, PICKAXE_IRON),
                "CRAFT_RECIPE_IRON_AXE is not the iron-axe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_AXE].output_id ==
                   TOOL_OUTPUT(TOOL_AXE, PICKAXE_DIAMOND),
                "CRAFT_RECIPE_DIAMOND_AXE is not the diamond-axe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_SHOVEL].output_id ==
                   TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_WOOD),
                "CRAFT_RECIPE_WOOD_SHOVEL is not the wood-shovel row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_SHOVEL].output_id ==
                   TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_STONE),
                "CRAFT_RECIPE_STONE_SHOVEL is not the stone-shovel row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_SHOVEL].output_id ==
                   TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_IRON),
                "CRAFT_RECIPE_IRON_SHOVEL is not the iron-shovel row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_SHOVEL].output_id ==
                   TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_DIAMOND),
                "CRAFT_RECIPE_DIAMOND_SHOVEL is not the diamond-shovel row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_SWORD].output_id ==
                   TOOL_OUTPUT(TOOL_SWORD, PICKAXE_WOOD),
                "CRAFT_RECIPE_WOOD_SWORD is not the wood-sword row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_SWORD].output_id ==
                   TOOL_OUTPUT(TOOL_SWORD, PICKAXE_STONE),
                "CRAFT_RECIPE_STONE_SWORD is not the stone-sword row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_SWORD].output_id ==
                   TOOL_OUTPUT(TOOL_SWORD, PICKAXE_IRON),
                "CRAFT_RECIPE_IRON_SWORD is not the iron-sword row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_SWORD].output_id ==
                   TOOL_OUTPUT(TOOL_SWORD, PICKAXE_DIAMOND),
                "CRAFT_RECIPE_DIAMOND_SWORD is not the diamond-sword row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_SHEARS].output_id ==
                   TOOL_OUTPUT(TOOL_SHEARS, TIER_SHEARS),
                "CRAFT_RECIPE_SHEARS is not the shears row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_GOLD_BLOCK].output_id ==
                   BLOCK_GOLD_BLOCK,
                "CRAFT_RECIPE_GOLD_BLOCK is not the gold-block row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_LAPIS_BLOCK].output_id ==
                   BLOCK_LAPIS_BLOCK,
                "CRAFT_RECIPE_LAPIS_BLOCK is not the lapis-block row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_JUKEBOX].output_id ==
                   BLOCK_JUKEBOX,
                "CRAFT_RECIPE_JUKEBOX is not the jukebox row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_NOTE_BLOCK].output_id ==
                   BLOCK_NOTE_BLOCK,
                "CRAFT_RECIPE_NOTE_BLOCK is not the note-block row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_SANDSTONE].output_id ==
                   BLOCK_SANDSTONE,
                "CRAFT_RECIPE_SANDSTONE is not the sandstone row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_SLAB].output_id ==
                   BLOCK_SLAB,
                "CRAFT_RECIPE_WOOD_SLAB is not the wood-slab row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_COBBLE_SLAB].output_id ==
                   BLOCK_SLAB,
                "CRAFT_RECIPE_COBBLE_SLAB is not the cobble-slab row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_SLAB].output_id ==
                   BLOCK_SLAB,
                "CRAFT_RECIPE_STONE_SLAB is not the stone-slab row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_SANDSTONE_SLAB].output_id ==
                   BLOCK_SLAB,
                "CRAFT_RECIPE_SANDSTONE_SLAB is not the sandstone-slab row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_DOOR].output_id ==
                   BLOCK_IRON_DOOR,
                "CRAFT_RECIPE_IRON_DOOR is not the iron-door row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_SIGN].output_id ==
                   BLOCK_STANDING_SIGN,
                "CRAFT_RECIPE_SIGN is not the sign row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_LEVER].output_id ==
                   BLOCK_LEVER,
                "CRAFT_RECIPE_LEVER is not the lever row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_BUTTON].output_id ==
                   BLOCK_STONE_BUTTON,
                "CRAFT_RECIPE_STONE_BUTTON is not the stone-button row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_PLATE].output_id ==
                   BLOCK_WOOD_PRESSURE_PLATE,
                "CRAFT_RECIPE_WOOD_PLATE is not the wood-plate row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_PLATE].output_id ==
                   BLOCK_STONE_PRESSURE_PLATE,
                "CRAFT_RECIPE_STONE_PLATE is not the stone-plate row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_REDSTONE_TORCH].output_id ==
                   BLOCK_REDSTONE_TORCH_ON,
                "CRAFT_RECIPE_REDSTONE_TORCH is not the redstone-torch row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_RAIL].output_id ==
                   BLOCK_RAIL,
                "CRAFT_RECIPE_RAIL is not the rail row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_PLANKS].output_id ==
                   BLOCK_PLANKS,
                "CRAFT_RECIPE_PLANKS is not the planks row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STICK].output_id ==
                   ITEM_STICK,
                "CRAFT_RECIPE_STICK is not the stick row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_CRAFTING_TABLE].output_id ==
                   BLOCK_CRAFTING_TABLE,
                "CRAFT_RECIPE_CRAFTING_TABLE is not the table row");
#undef RB
#undef RM

#define WATER_LEVEL 14
#define DAY_CYCLE_SECONDS 1200.0f
#define AUTOSAVE_SECONDS 90.0f
#define STATUS_SECONDS 2.0f
/* Holding an instant-break button repeats roughly five times a second; solid
   blocks instead accumulate game_mining_progress against their hardness. */
#define BREAK_REPEAT 0.18f
#define PLACE_REPEAT 0.22f
/* Recipes browsed per left/right press in the crafting table. */
#define CRAFT_PAGE_STEP 5
#define MAX_PITCH 1.30f
/* Item entities pop slightly upward and scatter like classic voxel drops. */
#define ITEM_SPAWN_VY 2.2f
#define ITEM_SPAWN_VXZ 1.4f
#define ITEM_GRAVITY 16.0f
#define ITEM_TERMINAL_VY -12.0f
/* Cosmetic break debris: a burst is a few fragments with a sub-second life. */
#define BREAK_PARTICLE_LIFETIME 0.65f
#define BREAK_PARTICLE_GRAVITY 14.0f
#define BREAK_PARTICLES_PER_BREAK 8
/* Torch/lava smoke: cosmetic puffs sampled around the player. The scan runs
   every TORCH_SMOKE_INTERVAL seconds over a 7x5x7 window (245 cells) and
   emits at most TORCH_SMOKE_LIMIT puffs with upward velocity. */
#define TORCH_SMOKE_INTERVAL 0.5f
#define TORCH_SMOKE_LIMIT 2
#define TORCH_SMOKE_LIFETIME 1.0f
#define TORCH_SMOKE_VY 1.2f

static int mining_required_tier(uint8_t block);
static uint8_t ore_material_amount(const Game *game, uint8_t ore, int x, int y,
                                   int z);
static void find_spawn(const Game *game, float *out_x, float *out_z, int *out_y);
static void find_spawn_near(const Game *game, float origin_x, float origin_z,
                            float *out_x, float *out_z, int *out_feet_y);
static int player_pose_is_safe(const Game *game, float x, float y, float z);
static void emit_break_particles(Game *game, uint8_t block_id, int x, int y,
                                 int z, int count);
static void mark_persistent_change(Game *game);

static const int render_size_table[RENDER_SIZE_COUNT] = {0, 240, 200, 176, 160,
                                                         144, 120};
static const float frame_seconds_table[FPS_LIMIT_COUNT] = {1.0f / 30.0f,
                                                           1.0f / 60.0f,
                                                           0.0f};
static const float sensitivity_table[SENS_COUNT] = {0.6f, 1.0f, 1.55f};

int game_render_size_pixels(uint8_t mode) {
    return mode < RENDER_SIZE_COUNT ? render_size_table[mode] : 0;
}

float game_frame_seconds(uint8_t mode) {
    return mode < FPS_LIMIT_COUNT ? frame_seconds_table[mode] : 0.0f;
}

float game_sensitivity_scale(uint8_t mode) {
    return mode < SENS_COUNT ? sensitivity_table[mode] : 1.0f;
}

enum { BLOCK_FLAG_SOLID = 1u, BLOCK_FLAG_PLACEABLE = 2u };
typedef struct {
    const char *name;
    uint8_t beta_id;
    uint8_t flags;
} BlockInfo;

/* The beta_id column is the conversion boundary for future Beta-world import.
   Old internal IDs deliberately keep their historical Minenano meanings. */
static const BlockInfo block_info[BLOCK_COUNT] = {
    [BLOCK_AIR] = {"AIR", 0, 0},
    [BLOCK_GRASS] = {"GRASS", 2, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_DIRT] = {"DIRT", 3, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_STONE] = {"STONE", 1, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_WOOD] = {"WOOD", 17, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_LEAVES] = {"LEAVES", 18, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_PLANKS] = {"PLANKS", 5, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SAND] = {"SAND", 12, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_WATER] = {"WATER", 9, 0},
    [BLOCK_BEDROCK] = {"BEDROCK", 7, BLOCK_FLAG_SOLID},
    [BLOCK_COBBLESTONE] = {"COBBLESTONE", 4, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_COAL_ORE] = {"COAL ORE", 16, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SAPLING] = {"SAPLING", 6, BLOCK_FLAG_PLACEABLE},
    [BLOCK_FLOWING_WATER] = {"FLOWING WATER", 8, 0},
    [BLOCK_FLOWING_LAVA] = {"FLOWING LAVA", 10, 0},
    [BLOCK_STATIONARY_LAVA] = {"STATIONARY LAVA", 11, 0},
    [BLOCK_GRAVEL] = {"GRAVEL", 13, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_GOLD_ORE] = {"GOLD ORE", 14, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_IRON_ORE] = {"IRON ORE", 15, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SPONGE] = {"SPONGE", 19, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_GLASS] = {"GLASS", 20, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_LAPIS_ORE] = {"LAPIS ORE", 21, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_LAPIS_BLOCK] = {"LAPIS BLOCK", 22, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_DISPENSER] = {"DISPENSER", 23, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SANDSTONE] = {"SANDSTONE", 24, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_NOTE_BLOCK] = {"NOTE BLOCK", 25, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_BED] = {"BED", 26, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_POWERED_RAIL] = {"POWERED RAIL", 27, BLOCK_FLAG_PLACEABLE},
    [BLOCK_DETECTOR_RAIL] = {"DETECTOR RAIL", 28, BLOCK_FLAG_PLACEABLE},
    [BLOCK_STICKY_PISTON] = {"STICKY PISTON", 29, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_COBWEB] = {"COBWEB", 30, BLOCK_FLAG_PLACEABLE},
    [BLOCK_TALL_GRASS] = {"TALL GRASS", 31, BLOCK_FLAG_PLACEABLE},
    [BLOCK_DEAD_BUSH] = {"DEAD BUSH", 32, BLOCK_FLAG_PLACEABLE},
    [BLOCK_PISTON] = {"PISTON", 33, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_PISTON_HEAD] = {"PISTON HEAD", 34, BLOCK_FLAG_SOLID},
    [BLOCK_WOOL] = {"WOOL", 35, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_MOVING_BLOCK] = {"MOVING BLOCK", 36, 0},
    [BLOCK_DANDELION] = {"DANDELION", 37, BLOCK_FLAG_PLACEABLE},
    [BLOCK_ROSE] = {"ROSE", 38, BLOCK_FLAG_PLACEABLE},
    [BLOCK_BROWN_MUSHROOM] = {"BROWN MUSHROOM", 39, BLOCK_FLAG_PLACEABLE},
    [BLOCK_RED_MUSHROOM] = {"RED MUSHROOM", 40, BLOCK_FLAG_PLACEABLE},
    [BLOCK_GOLD_BLOCK] = {"GOLD BLOCK", 41, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_IRON_BLOCK] = {"IRON BLOCK", 42, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_DOUBLE_SLAB] = {"DOUBLE SLAB", 43, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SLAB] = {"SLAB", 44, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_BRICKS] = {"BRICKS", 45, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_TNT] = {"TNT", 46, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_BOOKSHELF] = {"BOOKSHELF", 47, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_MOSSY_COBBLESTONE] = {"MOSSY COBBLESTONE", 48, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_OBSIDIAN] = {"OBSIDIAN", 49, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_TORCH] = {"TORCH", 50, BLOCK_FLAG_PLACEABLE},
    [BLOCK_FIRE] = {"FIRE", 51, 0},
    [BLOCK_MONSTER_SPAWNER] = {"MONSTER SPAWNER", 52, BLOCK_FLAG_SOLID},
    [BLOCK_WOOD_STAIRS] = {"WOOD STAIRS", 53, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_CHEST] = {"CHEST", 54, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_REDSTONE_WIRE] = {"REDSTONE WIRE", 55, BLOCK_FLAG_PLACEABLE},
    [BLOCK_DIAMOND_ORE] = {"DIAMOND ORE", 56, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_DIAMOND_BLOCK] = {"DIAMOND BLOCK", 57, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_CRAFTING_TABLE] = {"CRAFTING TABLE", 58, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_CROPS] = {"CROPS", 59, BLOCK_FLAG_PLACEABLE},
    [BLOCK_FARMLAND] = {"FARMLAND", 60, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_FURNACE] = {"FURNACE", 61, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_LIT_FURNACE] = {"LIT FURNACE", 62, BLOCK_FLAG_SOLID},
    [BLOCK_STANDING_SIGN] = {"STANDING SIGN", 63, BLOCK_FLAG_PLACEABLE},
    [BLOCK_WOOD_DOOR] = {"WOOD DOOR", 64, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_LADDER] = {"LADDER", 65, BLOCK_FLAG_PLACEABLE},
    [BLOCK_RAIL] = {"RAIL", 66, BLOCK_FLAG_PLACEABLE},
    [BLOCK_COBBLESTONE_STAIRS] = {"COBBLESTONE STAIRS", 67, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_WALL_SIGN] = {"WALL SIGN", 68, 0},
    [BLOCK_LEVER] = {"LEVER", 69, BLOCK_FLAG_PLACEABLE},
    [BLOCK_STONE_PRESSURE_PLATE] = {"STONE PRESSURE PLATE", 70, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_IRON_DOOR] = {"IRON DOOR", 71, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_WOOD_PRESSURE_PLATE] = {"WOOD PRESSURE PLATE", 72, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_REDSTONE_ORE] = {"REDSTONE ORE", 73, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_LIT_REDSTONE_ORE] = {"LIT REDSTONE ORE", 74, BLOCK_FLAG_SOLID},
    [BLOCK_REDSTONE_TORCH_OFF] = {"REDSTONE TORCH OFF", 75, 0},
    [BLOCK_REDSTONE_TORCH_ON] = {"REDSTONE TORCH ON", 76, BLOCK_FLAG_PLACEABLE},
    [BLOCK_STONE_BUTTON] = {"STONE BUTTON", 77, BLOCK_FLAG_PLACEABLE},
    [BLOCK_SNOW_LAYER] = {"SNOW LAYER", 78, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_ICE] = {"ICE", 79, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SNOW_BLOCK] = {"SNOW BLOCK", 80, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_CACTUS] = {"CACTUS", 81, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_CLAY] = {"CLAY", 82, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SUGAR_CANE] = {"SUGAR CANE", 83, BLOCK_FLAG_PLACEABLE},
    [BLOCK_JUKEBOX] = {"JUKEBOX", 84, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_FENCE] = {"FENCE", 85, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_PUMPKIN] = {"PUMPKIN", 86, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_NETHERRACK] = {"NETHERRACK", 87, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SOUL_SAND] = {"SOUL SAND", 88, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_GLOWSTONE] = {"GLOWSTONE", 89, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_NETHER_PORTAL] = {"NETHER PORTAL", 90, 0},
    [BLOCK_JACK_O_LANTERN] = {"JACK O LANTERN", 91, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_CAKE] = {"CAKE", 92, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_REDSTONE_REPEATER_OFF] = {"REDSTONE REPEATER OFF", 93, BLOCK_FLAG_PLACEABLE},
    [BLOCK_REDSTONE_REPEATER_ON] = {"REDSTONE REPEATER ON", 94, 0},
    [BLOCK_LOCKED_CHEST] = {"LOCKED CHEST", 95, BLOCK_FLAG_SOLID},
    [BLOCK_TRAPDOOR] = {"TRAPDOOR", 96, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    /* Generator version 2 species. Beta kept these in block metadata; here
       they are their own ids, so the atlas lookup stays one table read. */
    [BLOCK_BIRCH_WOOD] = {"BIRCH WOOD", 17, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_BIRCH_LEAVES] = {"BIRCH LEAVES", 18, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SPRUCE_WOOD] = {"SPRUCE WOOD", 17, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_SPRUCE_LEAVES] = {"SPRUCE LEAVES", 18, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE}
};

int game_block_beta_id(uint8_t id) {
    return id < BLOCK_COUNT ? block_info[id].beta_id : -1;
}

/* Beta-era hardness in seconds of bare-hand work on the non-harvest path.
   -1 marks unbreakable (bedrock, fluids); 0 breaks on the first frame. */
float game_block_hardness(uint8_t id) {
    switch (id) {
    case BLOCK_BEDROCK:
    case BLOCK_AIR:
    case BLOCK_WATER:
    case BLOCK_FLOWING_WATER:
    case BLOCK_FLOWING_LAVA:
    case BLOCK_STATIONARY_LAVA:
    case BLOCK_FIRE:
    case BLOCK_MOVING_BLOCK:
    case BLOCK_PISTON_HEAD:
    case BLOCK_NETHER_PORTAL:
    case BLOCK_LOCKED_CHEST:
        return -1.0f;
    case BLOCK_SAPLING:
    case BLOCK_TALL_GRASS:
    case BLOCK_DEAD_BUSH:
    case BLOCK_DANDELION:
    case BLOCK_ROSE:
    case BLOCK_BROWN_MUSHROOM:
    case BLOCK_RED_MUSHROOM:
    case BLOCK_TORCH:
    case BLOCK_REDSTONE_WIRE:
    case BLOCK_REDSTONE_TORCH_OFF:
    case BLOCK_REDSTONE_TORCH_ON:
    case BLOCK_LADDER:
    case BLOCK_RAIL:
    case BLOCK_POWERED_RAIL:
    case BLOCK_DETECTOR_RAIL:
    case BLOCK_CROPS:
    case BLOCK_SUGAR_CANE:
    case BLOCK_COBWEB:
    case BLOCK_LEVER:
    case BLOCK_STONE_BUTTON:
    case BLOCK_SNOW_LAYER:
    case BLOCK_REDSTONE_REPEATER_OFF:
    case BLOCK_REDSTONE_REPEATER_ON:
        return 0.0f;
    case BLOCK_LEAVES:
    case BLOCK_BIRCH_LEAVES:
    case BLOCK_SPRUCE_LEAVES: return 0.2f;
    case BLOCK_GLASS:
    case BLOCK_ICE: return 0.3f;
    case BLOCK_GRASS:
    case BLOCK_DIRT:
    case BLOCK_SAND:
    case BLOCK_GRAVEL:
    case BLOCK_FARMLAND:
    case BLOCK_SOUL_SAND: return 0.5f;
    case BLOCK_SPONGE:
    case BLOCK_CLAY: return 0.6f;
    case BLOCK_STONE: return 1.5f;
    case BLOCK_WOOD:
    case BLOCK_BIRCH_WOOD:
    case BLOCK_SPRUCE_WOOD:
    case BLOCK_PLANKS:
    case BLOCK_BOOKSHELF:
    case BLOCK_CHEST:
    case BLOCK_CRAFTING_TABLE:
    case BLOCK_JUKEBOX:
    case BLOCK_PUMPKIN:
    case BLOCK_JACK_O_LANTERN:
    case BLOCK_FENCE:
    case BLOCK_WOOD_STAIRS:
    case BLOCK_TRAPDOOR:
    case BLOCK_WOOD_DOOR:
    case BLOCK_WOOD_PRESSURE_PLATE:
    case BLOCK_NOTE_BLOCK:
    case BLOCK_BED: return 2.0f;
    case BLOCK_COBBLESTONE:
    case BLOCK_MOSSY_COBBLESTONE:
    case BLOCK_BRICKS:
    case BLOCK_SANDSTONE:
    case BLOCK_SNOW_BLOCK:
    case BLOCK_NETHERRACK:
    case BLOCK_TNT:
    case BLOCK_DISPENSER:
    case BLOCK_STONE_PRESSURE_PLATE:
    case BLOCK_GOLD_BLOCK:
    case BLOCK_IRON_BLOCK:
    case BLOCK_LAPIS_BLOCK:
    case BLOCK_DIAMOND_BLOCK:
    case BLOCK_DOUBLE_SLAB:
    case BLOCK_SLAB:
    case BLOCK_GLOWSTONE:
    case BLOCK_STANDING_SIGN:
    case BLOCK_WALL_SIGN:
    case BLOCK_CAKE:
    case BLOCK_IRON_DOOR:
        return 2.5f;
    case BLOCK_COAL_ORE:
    case BLOCK_GOLD_ORE:
    case BLOCK_IRON_ORE:
    case BLOCK_LAPIS_ORE:
    case BLOCK_DIAMOND_ORE:
    case BLOCK_REDSTONE_ORE:
    case BLOCK_LIT_REDSTONE_ORE:
    case BLOCK_FURNACE:
    case BLOCK_LIT_FURNACE:
    case BLOCK_MONSTER_SPAWNER:
    case BLOCK_WOOL: return 3.5f;
    case BLOCK_OBSIDIAN: return 10.0f;
    default: return 1.0f;
    }
}

int tool_durability_for(uint8_t tool_kind, uint8_t tier) {
    if (tool_kind == TOOL_SHEARS) return SHEARS_DURABILITY;
    if (tool_kind == TOOL_NONE) return 0;
    switch (tier) {
        case PICKAXE_WOOD: return PICKAXE_WOOD_DURABILITY;
        case PICKAXE_STONE: return PICKAXE_STONE_DURABILITY;
        case PICKAXE_IRON: return PICKAXE_IRON_DURABILITY;
        case PICKAXE_DIAMOND: return PICKAXE_DIAMOND_DURABILITY;
        default: return 0;
    }
}

const char *game_tool_name(uint8_t tool_kind) {
    switch (tool_kind) {
        case TOOL_PICKAXE: return "PICK";
        case TOOL_AXE: return "AXE";
        case TOOL_SHOVEL: return "SHOVEL";
        case TOOL_SWORD: return "SWORD";
        case TOOL_SHEARS: return "SHEARS";
        default: return "";
    }
}

const char *game_tier_name(uint8_t tier) {
    switch (tier) {
        case PICKAXE_WOOD: return "WOOD";
        case PICKAXE_STONE: return "STONE";
        case PICKAXE_IRON: return "IRON";
        case PICKAXE_DIAMOND: return "DIAMOND";
        default: return "";
    }
}

/* Which tool actually speeds this block up. The stone family is handled by the
   tier rules instead, because it is the one class a wrong tool cannot harvest
   at all. Returns TOOL_NONE for blocks no tool helps with. */
static uint8_t mining_best_tool(uint8_t block) {
    switch (block) {
        case BLOCK_WOOD:
        case BLOCK_BIRCH_WOOD:
        case BLOCK_SPRUCE_WOOD:
        case BLOCK_PLANKS:
        case BLOCK_FENCE:
        case BLOCK_CHEST:
        case BLOCK_BOOKSHELF:
        case BLOCK_CRAFTING_TABLE:
        case BLOCK_LADDER:
        case BLOCK_WOOD_DOOR:
        case BLOCK_TRAPDOOR:
        case BLOCK_JUKEBOX:
        case BLOCK_NOTE_BLOCK:
            return TOOL_AXE;
        case BLOCK_DIRT:
        case BLOCK_GRASS:
        case BLOCK_SAND:
        case BLOCK_SANDSTONE:
        case BLOCK_GRAVEL:
        case BLOCK_CLAY:
        case BLOCK_FARMLAND:
        case BLOCK_SNOW_LAYER:
        case BLOCK_SNOW_BLOCK:
            return TOOL_SHOVEL;
        case BLOCK_LEAVES:
        case BLOCK_BIRCH_LEAVES:
        case BLOCK_SPRUCE_LEAVES:
            return TOOL_SHEARS;
        case BLOCK_COBWEB:
            return TOOL_SWORD;
        default:
            return TOOL_NONE;
    }
}

/* Seconds to break `id` with the equipped tool, following the classic
   hardness * 1.5 / speed (harvest) or hardness * 5 (no tool) split. */
float game_mining_seconds(const Game *game, uint8_t id) {
    const float hardness = game_block_hardness(id);
    if (hardness < 0.0f) return -1.0f;
    /* Creative breaks any breakable block in a single hit, regardless of the
       required tool tier. */
    if (game && game->game_mode == GAME_MODE_CREATIVE) return 0.0f;
    if (hardness == 0.0f) return 0.0f;
    const int equipped =
        game->tool_kind != TOOL_NONE && game->pickaxe_tier != PICKAXE_NONE;
    const int required = mining_required_tier(id);
    if (required > PICKAXE_NONE) {
        /* The stone family is pickaxe-only. The tier check used to be the whole
           rule, which worked while the pickaxe was the only tool; an iron axe
           must not inherit it. */
        if (!equipped || game->tool_kind != TOOL_PICKAXE)
            return hardness * 5.0f;
        static const float pick_speed[PICKAXE_TIER_COUNT] = {
            1.0f, 2.0f, 4.0f, 6.0f, 8.0f};
        return hardness * 1.5f / pick_speed[game->pickaxe_tier];
    }
    if (equipped) {
        /* Shears have no tier: they are simply fast on the foliage they cut. */
        if (game->tool_kind == TOOL_SHEARS &&
            mining_best_tool(id) == TOOL_SHEARS)
            return hardness * 0.25f;
        if (game->pickaxe_tier < PICKAXE_TIER_COUNT &&
            mining_best_tool(id) == game->tool_kind) {
            static const float tool_speed[PICKAXE_TIER_COUNT] = {
                1.0f, 2.0f, 4.0f, 6.0f, 8.0f};
            return hardness * 1.5f / tool_speed[game->pickaxe_tier];
        }
    }
    return hardness * 1.5f;
}

float game_mining_target_seconds(const Game *game) {
    if (game->target_x < 0) return -1.0f;
    return game_mining_seconds(game, game_block(game, game->target_x,
                                                game->target_y, game->target_z));
}

const char *game_block_name(uint8_t id) {
    return id < BLOCK_COUNT ? block_info[id].name : "?";
}

/* Material item names, in ITEM_* order. Unsized on purpose: the static assert
   below is what makes "a new ITEM_* without a name" a build failure instead of
   a silently empty label. */
static const char *const item_names[] = {
    "COAL", "DIAMOND", "REDSTONE", "LAPIS", "IRON", "GOLD", "STICK", "FLINT"
};
_Static_assert(sizeof(item_names) / sizeof(item_names[0]) == ITEM_COUNT,
               "item_names must name every ITEM_* in declaration order");

const char *game_item_name(uint8_t item_id) {
    return item_id < ITEM_COUNT ? item_names[item_id] : "";
}

/* The furnace slot label. `slot` is not a convenience: the three slots read
   their ids from different vocabularies that overlap numerically, so the same
   byte is a different item in a different slot —
     BLOCK_PLANKS(6) vs ITEM_STICK(6), and BLOCK_WOOD(4) vs ITEM_IRON_INGOT(4).
   The version this replaces resolved the id without the slot and ended in a
   chain of ternaries whose final `else` was "GOLD"; sand, cobblestone, glass
   and stone were not in the short list of names ahead of it, so all four
   displayed as GOLD. Here an id a slot cannot hold has no label at all, which
   is what stops the next such omission from being silently wrong.
   tests/test_furnace_labels.c pins every id and the no-catch-all property. */
const char *game_furnace_slot_label(int slot, uint8_t id) {
    switch (slot) {
        case 0:   /* INPUT: the block ids furnace_input_valid() accepts. */
            switch (id) {
                case BLOCK_IRON_ORE:
                case BLOCK_GOLD_ORE:
                case BLOCK_SAND:
                case BLOCK_COBBLESTONE:
                    return game_block_name(id);
                default:
                    return "";
            }
        case 1:   /* FUEL: the ids furnace_fuel_ticks() pays for. That function
                     tests BLOCK_PLANKS before ITEM_STICK and the two share the
                     value 6, so the fuel slot's 6 is planks; the label follows
                     the logic that actually consumed the fuel. */
            if (id == ITEM_COAL) return game_item_name(ITEM_COAL);
            if (id == BLOCK_PLANKS) return game_block_name(BLOCK_PLANKS);
            if (id == BLOCK_WOOD) return game_block_name(BLOCK_WOOD);
            return "";
        case 2:   /* OUTPUT: the ids the smelt switch in furnace_tick produces. */
            if (id == ITEM_IRON_INGOT) return game_item_name(ITEM_IRON_INGOT);
            if (id == ITEM_GOLD_INGOT) return game_item_name(ITEM_GOLD_INGOT);
            if (id == BLOCK_GLASS || id == BLOCK_STONE)
                return game_block_name(id);
            return "";
        default:
            return "";
    }
}

static const char *const status_texts[STATUS_COUNT] = {
    "", "SAVED", "SAVE FAILED", "LOADED", "NO SAVE FOUND", "NEW WORLD",
    "CRAFTED", "NEED MATERIALS", "INVENTORY FULL", "NO WORLD",
    "OLD SAVE KEPT", "LOADING", "SAVING", "SURVIVAL MODE", "CREATIVE MODE",
    "NOTHING TO BUILD ON", "NO BLOCKS LEFT", "TOO CLOSE", "CANNOT PLACE",
    "NEEDS A PICKAXE", "RESPAWNED"
};

const char *game_status_text(uint8_t message) {
    return message < STATUS_COUNT ? status_texts[message] : "";
}

/* One list, two readers (the in-game HUD and the title screen), so a new
   refusal message cannot end up painted as success on one of them. */
int game_status_is_bad(uint8_t message) {
    switch (message) {
        case STATUS_SAVE_FAILED:
        case STATUS_LOAD_FAILED:
        case STATUS_NO_WORLD:
        case STATUS_INVENTORY_FULL:
        case STATUS_NEED_MATERIALS:
        case STATUS_NOTHING_TO_BUILD_ON:
        case STATUS_NO_BLOCKS_LEFT:
        case STATUS_TOO_CLOSE:
        case STATUS_CANNOT_PLACE:
        case STATUS_NEEDS_PICKAXE:
            return 1;
        default:
            return 0;
    }
}

void game_notify_for(Game *game, uint8_t message, float seconds) {
    if (!game) return;
    game->status_message = message < STATUS_COUNT ? message : STATUS_NONE;
    game->status_timer = seconds;
}

void game_notify(Game *game, uint8_t message) {
    game_notify_for(game, message, STATUS_SECONDS);
}

/* Settings page of the startup menu, in display order. */
const uint8_t MAIN_SETTINGS_ITEMS[] = {
    MENU_INVERT_Y, MENU_INVERT_X, MENU_SENSITIVITY, MENU_RENDER_SIZE,
    MENU_FPS_LIMIT, MENU_RENDER_DIST, MENU_LIGHTING
};
const int MAIN_SETTINGS_ITEM_COUNT =
    (int)(sizeof(MAIN_SETTINGS_ITEMS) / sizeof(MAIN_SETTINGS_ITEMS[0]));

int game_is_creative(const Game *game) {
    return game && game->game_mode == GAME_MODE_CREATIVE;
}

void game_set_game_mode(Game *game, uint8_t mode) {
    if (!game || mode >= GAME_MODE_COUNT) return;
    if (game->game_mode == mode) return;
    game->game_mode = mode;
    game_notify(game, mode == GAME_MODE_CREATIVE ? STATUS_CREATIVE_MODE
                                                 : STATUS_SURVIVAL_MODE);
    mark_persistent_change(game);
}

int game_main_menu_active(const Game *game) {
    return game && game->main_menu != 0;
}

static void mark_persistent_change(Game *game) {
    ++game->state_revision;
}

/* ------------------------------------------------------------------------- */
/* Item entities (ground drops)                                              */
/* ------------------------------------------------------------------------- */

static uint32_t entity_spawn_salt(const Game *game, int x, int y, int z) {
    return game->seed ^ (uint32_t)(x * 73856093) ^ (uint32_t)(y * 19349663) ^
           (uint32_t)(z * 83492791) ^ game->changed_blocks ^ 0xa5a5u;
}

int game_spawn_item(Game *game, uint8_t kind, uint8_t id, uint8_t count,
                    float x, float y, float z) {
    if (!count) return 1;
    int slot = -1;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        if (!game->items[i].alive) { slot = i; break; }
    }
    if (slot < 0) return 0;
    const int bx = minenano_floorf(x);
    const int by = minenano_floorf(y);
    const int bz = minenano_floorf(z);
    const uint32_t salt = entity_spawn_salt(game, bx, by, bz);
    ItemEntity *item = &game->items[slot];
    memset(item, 0, sizeof(*item));
    item->x = x;
    item->y = y;
    item->z = z;
    /* Deterministic pop so drops scatter without a runtime RNG. */
    item->vx = (float)((int)(salt & 0xffu) - 128) * (ITEM_SPAWN_VXZ / 256.0f);
    item->vz = (float)((int)((salt >> 8) & 0xffu) - 128) *
               (ITEM_SPAWN_VXZ / 256.0f);
    item->vy = ITEM_SPAWN_VY;
    item->age = 0.0f;
    item->pickup_delay = ITEM_ENTITY_PICKUP_DELAY;
    item->kind = kind;
    item->id = id;
    item->count = count;
    item->alive = 1;
    if (game->item_count <= slot) game->item_count = (uint8_t)(slot + 1);
    mark_persistent_change(game);
    return 1;
}

static int item_try_store(Game *game, const ItemEntity *item) {
    if (item->kind == RECIPE_MATERIAL) {
        if (item->id >= ITEM_COUNT) return 0;
        const unsigned room = MATERIAL_STACK_LIMIT - game->material_inventory[item->id];
        if (room == 0) return 0;
        const unsigned take = item->count < room ? item->count : room;
        game->material_inventory[item->id] += (uint8_t)take;
        return take == item->count;
    }
    if (item->id >= BLOCK_COUNT || !game_block_is_placeable(item->id)) return 0;
    const unsigned room = 99u - game->inventory[item->id];
    if (room == 0) return 0;
    const unsigned take = item->count < room ? item->count : room;
    game->inventory[item->id] += (uint8_t)take;
    return take == item->count;
}

/* Declared here because the surface helper below needs it and the collision
   helpers that own it live further down the file. */
static int block_volume_y(const Game *game, int bx, int y, int bz, float *lo,
                          float *hi);

/* Top of the collision volume supporting (x, z) at or below y, in world
   coordinates. A full cube reports the cell top; a partial shape reports its
   own, so an item dropped on a slab comes to rest at y+0.5 instead of floating
   at y+1. The candidate is the first cell whose volume starts at or below y,
   which is the same rule the player's own support uses. */
static float ground_support_surface(const Game *game, float x, float y, float z) {
    const int bx = minenano_floorf(x);
    const int bz = minenano_floorf(z);
    int by = minenano_floorf(y - 0.05f);
    if (by < 0) by = 0;
    if (by >= WORLD_HEIGHT) by = WORLD_HEIGHT - 1;
    for (int cy = by; cy >= 0; --cy) {
        float lo, hi;
        if (!block_volume_y(game, bx, cy, bz, &lo, &hi)) continue;
        if (lo <= y + 0.05f) return hi;
    }
    return 1.0f;
}

/* A door is two cells tall, so breaking either half takes the other with it:
   without this a broken door leaves its upper panel hanging in the air. It
   returns untouched when the cell is not a door, so both break paths can call
   it unconditionally. */
static void remove_door_pair(Game *game, int x, int y, int z) {
    if (shape_kind(game_block(game, x, y, z)) != SHAPE_KIND_DOOR) return;
    uint8_t meta = 0;
    if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
        meta = 0;
    const int other = (meta & SHAPE_META_DOOR_UPPER) ? y - 1 : y + 1;
    (void)game_set_block(game, x, y, z, BLOCK_AIR);
    (void)game_set_meta(game, x, y, z, 0);
    if (other < 0 || other >= WORLD_HEIGHT) return;
    if (shape_kind(game_block(game, x, other, z)) != SHAPE_KIND_DOOR) return;
    (void)game_set_block(game, x, other, z, BLOCK_AIR);
    (void)game_set_meta(game, x, other, z, 0);
}

static void item_entities_update(Game *game, float dt) {
    const float px = game->x;
    const float py = game->y - PLAYER_EYE_HEIGHT + 0.5f;
    const float pz = game->z;
    int alive = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        ItemEntity *item = &game->items[i];
        if (!item->alive) continue;
        item->age += dt;
        item->pickup_delay -= dt;
        if (item->age >= ITEM_ENTITY_LIFETIME) {
            item->alive = 0;
            continue;
        }
        item->vy -= ITEM_GRAVITY * dt;
        if (item->vy < ITEM_TERMINAL_VY) item->vy = ITEM_TERMINAL_VY;
        float next_y = item->y + item->vy * dt;
        const float ground =
            ground_support_surface(game, item->x, next_y, item->z);
        if (next_y < ground + 0.05f && item->vy < 0.0f) {
            next_y = ground + 0.05f;
            item->vy = 0.0f;
            item->vx *= 0.55f;
            item->vz *= 0.55f;
        }
        item->y = next_y;
        item->x += item->vx * dt;
        item->z += item->vz * dt;
        if (item->x < 0.2f) { item->x = 0.2f; item->vx = 0.0f; }
        if (item->z < 0.2f) { item->z = 0.2f; item->vz = 0.0f; }
        if (item->x > (float)WORLD_WIDTH - 0.2f) {
            item->x = (float)WORLD_WIDTH - 0.2f;
            item->vx = 0.0f;
        }
        if (item->z > (float)WORLD_DEPTH - 0.2f) {
            item->z = (float)WORLD_DEPTH - 0.2f;
            item->vz = 0.0f;
        }
        if (item->pickup_delay <= 0.0f) {
            const float dx = item->x - px;
            const float dy = item->y - py;
            const float dz = item->z - pz;
            const float radius = ITEM_ENTITY_PICKUP_RADIUS;
            if (dx * dx + dy * dy + dz * dz <= radius * radius &&
                item_try_store(game, item)) {
                item->alive = 0;
                mark_persistent_change(game);
                continue;
            }
        }
        ++alive;
    }
    game->item_count = (uint8_t)alive;
    /* Keep the live count as a compact upper bound for save loops. */
    int highest = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        if (game->items[i].alive) highest = i + 1;
    game->item_count = (uint8_t)highest;
}

/* ------------------------------------------------------------------------- */
/* Health, food and respawn                                                  */
/* ------------------------------------------------------------------------- */

void game_damage(Game *game, int amount) {
    if (amount <= 0 || game->health == 0) return;
    /* Creative players take no damage: falls, drowning and respawn are all
       routed through here. */
    if (game->game_mode == GAME_MODE_CREATIVE) return;
    if (game->health > amount) game->health = (uint8_t)(game->health - amount);
    else game->health = 0;
    mark_persistent_change(game);
    if (game->health == 0) {
        /* Respawn reuses the shared recovery path so a spawn point that the
           terrain has since swallowed cannot embed the player again. */
        game->health = MAX_PLAYER_HEALTH;
        game->food = MAX_PLAYER_FOOD;
        game->air_timer = 0.0f;
        game->grounded = 1;
        game_recover_player_pose(game);
        /* A death toast must describe a death: "NEW WORLD" here read as if the
           world had just been created. */
        game_notify(game, STATUS_RESPAWNED);
    }
}

static void survival_tick(Game *game, float dt) {
    if (game->head_in_water) {
        game->air_timer += dt;
        if (game->air_timer >= DROWNING_AIR_SECONDS) {
            game->air_timer = DROWNING_AIR_SECONDS - 1.0f;
            game_damage(game, 1);
        }
    } else if (game->air_timer > 0.0f) {
        game->air_timer = 0.0f;
    }

    if (game->grounded) {
        if (game->fall_start_y > 0.0f) {
            const float fall = game->fall_start_y - game->y;
            if (fall > FALL_DAMAGE_THRESHOLD && !game->in_water)
                game_damage(game, (int)(fall - FALL_DAMAGE_THRESHOLD));
            game->fall_start_y = 0.0f;
        }
    } else if (game->fall_start_y <= 0.0f && game->vertical_velocity <= 0.0f) {
        game->fall_start_y = game->y;
    }

    /* Beta 1.7 has no hunger bar; food only matters when eaten. A slow
       well-fed regen keeps exploration playable before food items land. */
    if (game->health < MAX_PLAYER_HEALTH && game->food >= 18) {
        game->regen_timer += dt;
        if (game->regen_timer >= 4.0f) {
            game->regen_timer = 0.0f;
            game->health = (uint8_t)(game->health + 1);
            mark_persistent_change(game);
        }
    } else {
        game->regen_timer = 0.0f;
    }
}

/* Block reads over the chunk window. OUTSIDE and UNLOADED both read as
   bedrock so collision, ray targets and the renderer treat missing chunks as
   opaque walls, never as air the player could fall through. */
uint8_t game_block(const Game *game, int x, int y, int z) {
    uint8_t value = BLOCK_AIR;
    if (!game || !game->world) return BLOCK_BEDROCK;
    if (world_get_block(game->world, x, y, z, &value) != WORLD_ACCESS_OK)
        return BLOCK_BEDROCK;
    return value;
}

/* Block reader for the LOD1 edit overlay: the live world where the block is
   resident (so an edit is seen), the generator oracle where it is not. An edit
   is only possible within reach, which is inside the detailed window, so a cell
   outside it was never edited and the oracle is exact there. */
static uint8_t lod1_edit_block(void *context, int x, int y, int z) {
    const Game *game = (const Game *)context;
    uint8_t value = BLOCK_AIR;
    const WorldAccess status = world_get_block(game->world, x, y, z, &value);
    if (status == WORLD_ACCESS_OK) return value;
    if (status == WORLD_ACCESS_OUTSIDE) return BLOCK_AIR;
    if (worldgen_block_at(game->seed, MINENANO_WORLDGEN_VERSION, x, y, z,
                          &value) == WORLDGEN_OK)
        return value;
    return BLOCK_AIR;
}

WorldAccess game_set_block(Game *game, int x, int y, int z, uint8_t id) {
    if (!game || !game->world) return WORLD_ACCESS_ERROR;
    const WorldAccess result = world_set_block(game->world, x, y, z, id);
    /* Keep the distant representation honest. LOD1 is derived from the seed, so
       without this an edit would never reach it — and the cell that straddles
       the window edge is the first one the raycast enters after the handoff. */
    if (result == WORLD_ACCESS_OK && game->lod)
        (void)lod1_apply_edit(game->lod, lod1_edit_block, game, x, y, z);
    return result;
}

WorldAccess game_set_meta(Game *game, int x, int y, int z, uint8_t value) {
    if (!game || !game->world) return WORLD_ACCESS_ERROR;
    return world_set_meta(game->world, x, y, z, value);
}

/* Advances the distant LOD queue by one bounded unit. Deliberately separate
   from the world result: a slow horizon fill must never gate gameplay, it just
   fills in over the following frames.
   Slices (not chunks) are the unit: one lod_stream_step advances a single
   16-column slice (LOD1_SLICE_DEFAULT 16 per chunk). game_load_progress calls
   this at most once per streaming call — world-first once gameplay is live,
   and not at all while the player is translating (`game->moving`), because a
   walking player outruns the fill and motion frames must not pay derivation. */
static void game_step_lod(Game *game) {
    if (game && game->lod) {
        (void)lod_stream_step(game->lod);
    }
    if (game && game->lod2) {
        (void)lod2_stream_step(game->lod2);
    }
}

/* Resident set size in KiB, or 0 where the platform cannot say. On Linux the
   kernel already maintains it, so reading /proc costs nothing and needs no
   allocator instrumentation — which matters because the question on the device
   is "how much RAM is this process actually holding", not "how many bytes did
   our own structs add up to". */
static uint32_t platform_resident_kib(void) {
#if defined(__linux__)
    FILE *file = fopen("/proc/self/statm", "r");
    if (!file) return 0;
    unsigned long total_pages = 0, resident_pages = 0;
    const int matched = fscanf(file, "%lu %lu", &total_pages, &resident_pages);
    fclose(file);
    (void)total_pages;
    if (matched != 2) return 0;
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) page = 4096;
    return (uint32_t)((resident_pages * (unsigned long)page) / 1024ul);
#else
    return 0;
#endif
}

void game_perf_sample(Game *game, float dt, int stalled) {
    if (!game) return;
    if (dt < 0.0f) dt = 0.0f;
    if (stalled) ++game->perf_stall_frames;
    game->perf_accum_seconds += dt;
    ++game->perf_accum_frames;
    /* Refresh about four times a second: fast enough to read while walking,
       slow enough that the numbers are legible at 240x240. */
    if (game->perf_accum_seconds < 0.25f) return;
    const float frames = (float)game->perf_accum_frames;
    game->perf_frame_ms = game->perf_accum_seconds * 1000.0f / frames;
    game->perf_fps = frames / game->perf_accum_seconds;
    game->perf_rss_kib = platform_resident_kib();
    /* I/O window rates over the same interval, from session totals. */
    {
        GameIoStats io;
        game_io_stats(game, &io);
        game->perf_io_read_ms =
            (float)((double)(io.read_ns - game->perf_io_last_read_ns) /
                    1000000.0);
        game->perf_io_write_ms =
            (float)((double)(io.write_ns - game->perf_io_last_write_ns) /
                    1000000.0);
        game->perf_io_fsync_ms =
            (float)((double)(io.fsync_ns - game->perf_io_last_fsync_ns) /
                    1000000.0);
        game->perf_io_reads = (int)(io.reads - game->perf_io_last_reads);
        game->perf_io_writes = (int)(io.writes - game->perf_io_last_writes);
        game->perf_io_fsyncs = (int)(io.fsyncs - game->perf_io_last_fsyncs);
        game->perf_io_last_read_ns = io.read_ns;
        game->perf_io_last_write_ns = io.write_ns;
        game->perf_io_last_fsync_ns = io.fsync_ns;
        game->perf_io_last_reads = io.reads;
        game->perf_io_last_writes = io.writes;
        game->perf_io_last_fsyncs = io.fsyncs;
        game->perf_io_max_ms = (float)((double)io.max_stall_ns / 1000000.0);
        game->perf_io_max_kind = io.max_stall_kind;
    }
    game->perf_accum_seconds = 0.0f;
    game->perf_accum_frames = 0;
}

/* Both deferred pose decisions need resident terrain, and both are made here:
   a fresh world searches for a spawn, a loaded world repairs an embedded or
   unsupported pose. Keeping them in one function is what makes "the window is
   up, finish the pose" a single rule rather than one per entry point. */
static void settle_pose_after_window(Game *game) {
    if (game->needs_spawn_search) {
        float spawn_x = 0.0f, spawn_z = 0.0f;
        int spawn_y = WORLD_SEA_LEVEL + 2;
        find_spawn(game, &spawn_x, &spawn_z, &spawn_y);
        game->x = spawn_x;
        game->z = spawn_z;
        game->y = (float)spawn_y + PLAYER_EYE_HEIGHT;
        game->vertical_velocity = 0.0f;
        game->grounded = 1;
        game->needs_spawn_search = 0;
        game_recover_player_pose(game);   /* embedded-spawn safety net */
    }
    if (game->needs_pose_recovery) {
        game_recover_player_pose(game);
        game->needs_pose_recovery = 0;
    }
}

/* Gameplay may resume only when the requested window is resident and the
   deferred pose decision has run against real terrain.
   Streaming priority: the detailed world is load-bearing (movement blocks on
   it, unloaded reads as bedrock), the distant LOD is visual-only (a missing
   chunk reads as haze). So the world always goes first and the LOD only steps
   when the world had nothing to do this call — at most one heavy unit per
   call instead of two. During exploration this halves the per-call streaming
   hitch; when standing still the world is idle and the LOD fills at the same
   rate as before. */
WorldStepResult game_load_progress(Game *game) {
    if (!game || !game->world) return WORLD_STEP_ERROR;
    /* While the window is still loading (!world_ready) the loading screen owns
       the frame, so fill both caches aggressively like before (one world unit
       plus one distant slice per call): the hitch is invisible and the horizon
       is already partly up when gameplay resumes. Once live, the world goes
       first and the LOD only steps when the world was idle — at most one heavy
       unit per call, so walking into new chunks never pays world + LOD burst
       in the same frame. */
    if (!game->world_ready) {
        game_step_lod(game);
        WorldStepResult result = world_stream_step(game->world);
        if (result == WORLD_STEP_PENDING) return WORLD_STEP_PENDING;
        if (result == WORLD_STEP_ERROR) return WORLD_STEP_ERROR;
        if (game->needs_spawn_search || game->needs_pose_recovery)
            settle_pose_after_window(game);
        game->world_ready = 1;   /* gameplay may resume */
        game->moving = 0;        /* drains never travel: fill from a clean flag */
        return WORLD_STEP_READY;
    }
    /* Discretionary work is skipped when only it remains, and only on late
       frames (stream_conserve): relights are visual-only and a lone distant
       slice fills a haze horizon, so both wait for budget. Loads and dirty
       flushes always take the normal path below — on a perpetually late
       device, skipping load-bearing work would starve forward progress
       instead of saving the frame. Translation (moving) gates only the LOD
       slice further down: relights keep draining on time, otherwise a moving
       player with a queued backlog would freeze both the distant fill and
       the lighting forever (dark, hazy frontier that never converges). */
    if (game->stream_conserve &&
        world_dirty_count(game->world) == 0 &&
        world_ready_count(game->world) == WORLD_CACHE_COLUMNS)
        return WORLD_STEP_READY;
    WorldStepResult result = world_stream_step(game->world);
    if (result == WORLD_STEP_PENDING) return WORLD_STEP_PENDING;
    if (result == WORLD_STEP_ERROR) return WORLD_STEP_ERROR;
    /* World idle: spend this call's budget on one distant slice — unless the
       player is translating or the frame is over budget. A walking player
       outruns the fill (a slice costs up to ~21 ms host, far more on the
       handheld), so motion frames skip it and it resumes when they stop.
       Camera rotation never sets `moving`. */
    if (!game->moving && !game->stream_conserve) game_step_lod(game);
    if (game->needs_spawn_search || game->needs_pose_recovery)
        settle_pose_after_window(game);
    return WORLD_STEP_READY;
}

int game_block_is_solid(uint8_t id) {
    return id < BLOCK_COUNT &&
           (block_info[id].flags & BLOCK_FLAG_SOLID) != 0;
}

int game_block_is_placeable(uint8_t id) {
    return id < BLOCK_COUNT &&
           (block_info[id].flags & BLOCK_FLAG_PLACEABLE) != 0;
}

/* ------------------------------------------------------------------------- */
/* Deterministic value noise (no libm randomness, identical on every device)  */
/* ------------------------------------------------------------------------- */

static uint32_t hash_u32(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

/* ------------------------------------------------------------------------- */
/* Collision helpers                                                         */
/* ------------------------------------------------------------------------- */

/* Vertical extent of the collision volume at (bx, y, bz), in world
   coordinates. A full cube spans its whole cell; a partial shape spans its own
   boxes, so a bottom slab runs y..y+0.5 rather than y..y+1. Returns 0 for a
   block with no collision volume. Metadata is read only for blocks that
   actually have a partial shape, which is a handful of cells per frame. */
static int block_volume_y(const Game *game, int bx, int y, int bz, float *lo,
                          float *hi) {
    const uint8_t id = game_block(game, bx, y, bz);
    if (!game_block_is_solid(id)) return 0;
    if (shape_is_full(id)) {
        *lo = (float)y;
        *hi = (float)(y + 1);
        return 1;
    }
    uint8_t meta = 0;
    if (world_get_meta(game->world, bx, y, bz, &meta) != WORLD_ACCESS_OK)
        meta = 0;
    ShapeBox boxes[SHAPE_MAX_BOXES];
    const int count = shape_boxes(id, meta, boxes, SHAPE_MAX_BOXES);
    if (count <= 0) return 0;
    float lowest = boxes[0].y0, highest = boxes[0].y1;
    for (int i = 1; i < count; ++i) {
        if (boxes[i].y0 < lowest) lowest = boxes[i].y0;
        if (boxes[i].y1 > highest) highest = boxes[i].y1;
    }
    *lo = (float)y + lowest;
    *hi = (float)y + highest;
    return 1;
}

/* Returns the top surface Y of the solid ground beneath (x, z).
   The candidate is the first cell whose collision volume STARTS at or below
   the feet, and the surface is that volume's top. Testing the bottom rather
   than the top is what makes both edge cases come out right: a player standing
   in the empty lower half of an upper slab's cell is not caught by it and
   falls to the floor underneath, while a player who overshot a landing (up to
   a full step's fall, which is far larger than any tolerance) is inside the
   volume he is falling onto and is caught by it. */
static float ground_surface_at(const Game *game, float x, float z, float feet_y) {
    const int bx = minenano_floorf(x);
    const int bz = minenano_floorf(z);
    int start_y = minenano_floorf(feet_y - 0.01f);
    if (start_y >= WORLD_HEIGHT - 1) start_y = WORLD_HEIGHT - 2;
    if (start_y < 0) start_y = 0;
    for (int y = start_y; y >= 0; --y) {
        float lo, hi;
        if (!block_volume_y(game, bx, y, bz, &lo, &hi)) continue;
        if (lo <= feet_y + 0.05f) return hi;
    }
    return 1.0f;   /* no support found: the world floor, as before the shapes */
}

/* Evaluates the highest solid support surface beneath the player's base */
static float player_support_surface(const Game *game, float x, float z, float feet_y) {
    const float offsets[4][2] = {{-PLAYER_RADIUS, -PLAYER_RADIUS},
                                 {-PLAYER_RADIUS,  PLAYER_RADIUS},
                                 { PLAYER_RADIUS, -PLAYER_RADIUS},
                                 { PLAYER_RADIUS,  PLAYER_RADIUS}};
    float highest = 1.0f;
    for (int i = 0; i < 4; ++i) {
        const float s = ground_surface_at(game, x + offsets[i][0],
                                          z + offsets[i][1], feet_y);
        if (s > highest) highest = s;
    }
    return highest;
}

/* Checks clearance for 2-block tall player body (feet to head) at the given feet level.
   A full cube blocks its whole cell; a partial shape blocks only its own
   boxes, so a body can stand in the empty half of a slab's cell and the corner
   of a fence's. The solidity gate stays game_block_is_solid(), which is what
   keeps the torch passable: it carries no SOLID flag and so never reaches the
   geometry test. */
static int clear_player_at(const Game *game, float x, float z, float feet_y) {
    const float lo_x = x - PLAYER_RADIUS, hi_x = x + PLAYER_RADIUS;
    const float lo_z = z - PLAYER_RADIUS, hi_z = z + PLAYER_RADIUS;
    const float lo_y = feet_y + 0.02f;
    const float hi_y = feet_y + PLAYER_HEIGHT - 0.02f;
    /* Must use the live world height (128), not the legacy 48-block alias:
       clamping to the old ceiling rejected every pose above y~46 and froze
       movement and jumping at any normal spawn. */
    const int bottom = minenano_floorf(lo_y);
    const int top = minenano_floorf(hi_y);
    if (bottom < 0 || top >= WORLD_HEIGHT) return 0;
    const int bx0 = minenano_floorf(lo_x), bx1 = minenano_floorf(hi_x);
    const int bz0 = minenano_floorf(lo_z), bz1 = minenano_floorf(hi_z);
    for (int bx = bx0; bx <= bx1; ++bx) {
        for (int bz = bz0; bz <= bz1; ++bz) {
            for (int y = bottom; y <= top; ++y) {
                const uint8_t id = game_block(game, bx, y, bz);
                if (!game_block_is_solid(id)) continue;
                if (shape_is_full(id)) return 0;
                uint8_t meta = 0;
                if (world_get_meta(game->world, bx, y, bz, &meta) !=
                    WORLD_ACCESS_OK)
                    meta = 0;
                ShapeBox boxes[SHAPE_MAX_BOXES];
                const int count =
                    shape_boxes(id, meta, boxes, SHAPE_MAX_BOXES);
                for (int i = 0; i < count; ++i) {
                    const ShapeBox *b = &boxes[i];
                    if (hi_x > (float)bx + b->x0 && lo_x < (float)bx + b->x1 &&
                        hi_y > (float)y + b->y0 && lo_y < (float)y + b->y1 &&
                        hi_z > (float)bz + b->z0 && lo_z < (float)bz + b->z1)
                        return 0;
                }
            }
        }
    }
    return 1;
}

/* A saved pose is playable only when the whole body fits and a grounded pose
   actually stands on something. Airborne saves are accepted as-is so boats
   mid-jump and fall saves restore where the player left them. */
static int player_pose_is_safe(const Game *game, float x, float y, float z) {
    const float feet_y = y - PLAYER_EYE_HEIGHT;
    if (!clear_player_at(game, x, z, feet_y)) return 0;
    if (!game->grounded) return 1;
    const float support = player_support_surface(game, x, z, feet_y);
    return feet_y - support > -0.35f && feet_y - support < 1.05f;
}

/* Spiral search around a failed saved position. Picks the closest dry, clear,
   supported surface so recovery moves the player the minimum distance. */
static void find_spawn_near(const Game *game, float origin_x, float origin_z,
                            float *out_x, float *out_z, int *out_feet_y) {
    int best_x = -1, best_z = -1, best_y = -1;
    int best_distance = WORLD_WIDTH * WORLD_WIDTH + WORLD_DEPTH * WORLD_DEPTH;
    const int ox = minenano_floorf(origin_x), oz = minenano_floorf(origin_z);
    for (int radius = 0; radius <= 24 && best_x < 0; ++radius) {
        for (int dz = -radius; dz <= radius && best_x < 0; ++dz) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (radius > 0 && dx > -radius && dx < radius &&
                    dz > -radius && dz < radius) continue;
                const int x = ox + dx, z = oz + dz;
                if (x < 1 || x >= WORLD_WIDTH - 1 || z < 1 ||
                    z >= WORLD_DEPTH - 1)
                    continue;
                int ground = WORLD_HEIGHT - 2;
                while (ground > 0 &&
                       !game_block_is_solid(game_block(game, x, ground, z)))
                    --ground;
                if (ground <= WORLD_SEA_LEVEL) continue;
                if (!clear_player_at(game, (float)x + 0.5f, (float)z + 0.5f,
                                     (float)ground + 1.0f))
                    continue;
                const int distance = dx * dx + dz * dz;
                if (distance < best_distance) {
                    best_distance = distance;
                    best_x = x;
                    best_z = z;
                    best_y = ground + 1;
                }
            }
        }
    }
    if (best_x >= 0) {
        *out_x = (float)best_x + 0.5f;
        *out_z = (float)best_z + 0.5f;
        *out_feet_y = best_y;
        return;
    }
    /* No column within the recovery radius: fall back to the centre spawn. */
    find_spawn(game, out_x, out_z, out_feet_y);
}

/* Load-time and respawn recovery. `grounded` selects the support check, and
   landing the player 0.05 blocks above the surface keeps the first frames
   stable without re-triggering a fall. Never touches inventory/seed/blocks. */
void game_recover_player_pose(Game *game) {
    if (!game->world) return;
    if (player_pose_is_safe(game, game->x, game->y, game->z)) return;
    float new_x = game->x, new_z = game->z;
    int feet_y = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    find_spawn_near(game, game->x, game->z, &new_x, &new_z, &feet_y);
    game->x = new_x;
    game->z = new_z;
    game->y = (float)feet_y + 0.05f + PLAYER_EYE_HEIGHT;
    game->vertical_velocity = 0.0f;
    game->grounded = 1;
    game->fall_start_y = 0.0f;
    game->mining_progress = 0.0f;
    game->mining_x = game->mining_y = game->mining_z = -1;
    game->mining_block = BLOCK_AIR;
}

/* ------------------------------------------------------------------------- */
/* World generation                                                          */
/* ------------------------------------------------------------------------- */

/* Full-map generation is gone: terrain comes from worldgen.c through the
   streaming queue, one 16^3 section per world_stream_step call. */

/* Walks outwards from the map centre until it finds a dry, open column so the
   player never spawns inside water, leaves or a tree trunk. */
/* Walks outwards from the world centre until it finds a dry, open column so
   the player never spawns inside water, leaves or a tree trunk. Reads via
   game_block, so unloaded chunks read as bedrock and are skipped. */
static void find_spawn(const Game *game, float *out_x, float *out_z, int *out_y) {
    const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
    for (int radius = 0; radius < WORLD_WIDTH / 2; ++radius) {
        for (int dz = -radius; dz <= radius; ++dz) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (radius > 0 && dx > -radius && dx < radius &&
                    dz > -radius && dz < radius) continue;
                const int x = cx + dx, z = cz + dz;
                if (x < 3 || x >= WORLD_WIDTH - 3 || z < 3 ||
                    z >= WORLD_DEPTH - 3)
                    continue;
                int ground = WORLD_HEIGHT - 1;
                while (ground > 0 &&
                       !game_block_is_solid(game_block(game, x, ground, z)))
                    --ground;
                const uint8_t top = game_block(game, x, ground, z);
                if (top != BLOCK_GRASS && top != BLOCK_SAND) continue;
                if (ground <= WORLD_SEA_LEVEL) continue;
                if (ground + 3 >= WORLD_HEIGHT) continue;
                if (game_block_is_solid(game_block(game, x, ground + 1, z)) ||
                    game_block_is_solid(game_block(game, x, ground + 2, z)))
                    continue;
                *out_x = (float)x + 0.5f;
                *out_z = (float)z + 0.5f;
                *out_y = ground + 1;
                return;
            }
        }
    }
    *out_x = (float)cx + 0.5f;
    *out_z = (float)cz + 0.5f;
    *out_y = WORLD_SEA_LEVEL + 2;
}

/* Light properties of the block registry, handed to the world layer so it
   never has to know a block id. Attenuation is how much light one block eats
   on the way through it: air and thin props cost nothing, foliage a little,
   water more, and anything solid five, so three solid blocks in a row bring
   daylight to zero and a cave goes dark a couple of blocks inside its mouth. */
static int game_light_attenuation(uint8_t id) {
    switch (id) {
    case BLOCK_AIR:
    case BLOCK_GLASS:
    case BLOCK_TORCH:
    case BLOCK_REDSTONE_TORCH_OFF:
    case BLOCK_REDSTONE_TORCH_ON:
    case BLOCK_REDSTONE_WIRE:
    case BLOCK_RAIL:
    case BLOCK_POWERED_RAIL:
    case BLOCK_DETECTOR_RAIL:
    case BLOCK_LADDER:
    case BLOCK_SAPLING:
    case BLOCK_TALL_GRASS:
    case BLOCK_DEAD_BUSH:
    case BLOCK_DANDELION:
    case BLOCK_ROSE:
    case BLOCK_BROWN_MUSHROOM:
    case BLOCK_RED_MUSHROOM:
    case BLOCK_CROPS:
    case BLOCK_SUGAR_CANE:
    case BLOCK_FIRE:
    case BLOCK_COBWEB:
    case BLOCK_STANDING_SIGN:
    case BLOCK_WALL_SIGN:
    case BLOCK_LEVER:
    case BLOCK_STONE_BUTTON:
    case BLOCK_STONE_PRESSURE_PLATE:
    case BLOCK_WOOD_PRESSURE_PLATE:
    case BLOCK_REDSTONE_REPEATER_OFF:
    case BLOCK_REDSTONE_REPEATER_ON:
    case BLOCK_MOVING_BLOCK:
    case BLOCK_NETHER_PORTAL:
        return 0;
    case BLOCK_SNOW_LAYER:
        return 2;
    case BLOCK_LEAVES:
    case BLOCK_BIRCH_LEAVES:
    case BLOCK_SPRUCE_LEAVES:
        return 1;
    case BLOCK_WATER:
    case BLOCK_FLOWING_WATER:
        return 3;
    default:
        return 5;   /* opaque */
    }
}

/* Emissive blocks: the light sources a cave, a furnace or a village torch
   actually glows with. */
static int game_light_emission(uint8_t id) {
    switch (id) {
    case BLOCK_TORCH: return 14;
    case BLOCK_LIT_FURNACE: return 13;
    case BLOCK_STATIONARY_LAVA:
    case BLOCK_FLOWING_LAVA:
    case BLOCK_FIRE:
    case BLOCK_GLOWSTONE:
    case BLOCK_JACK_O_LANTERN:
        return 15;
    case BLOCK_NETHER_PORTAL: return 11;
    case BLOCK_LIT_REDSTONE_ORE:
    case BLOCK_REDSTONE_TORCH_ON:
        return 7;
    default:
        return 0;
    }
}

/* Applies the lighting setting to the resident world. Turning it on allocates
   the light volumes and relights every ready column through the stream queue;
   turning it off frees 800 KiB and returns to flat ambient shading. */
void game_apply_lighting(Game *game) {
    if (!game || !game->world) return;
    (void)world_set_lighting_enabled(game->world, game->settings.lighting != 0);
}

int game_alloc(Game *game) {
    /* The world layer replaces the full-map arrays; nothing large is
       allocated here beyond the 25-column pool (~1.6 MiB), plus the light
       volumes (800 KiB) when the lighting setting is on. */
    if (game->world) return 1;   /* already allocated */
    WorldConfig config;
    memset(&config, 0, sizeof(config));
    config.save_root = game_save_dir();
    config.seed = 0;
    config.generator_version = MINENANO_WORLDGEN_VERSION;
    config.generate_section = worldgen_generate_section_callback;
    config.generate_context = NULL;
    config.biome_at = worldgen_biome_at;
    config.light_attenuation = game_light_attenuation;
    config.light_emission = game_light_emission;
    if (!world_create(&config, &game->world)) return 0;
    game_apply_lighting(game);
    /* The distant LOD is a separate, independently keyed cache: it is what
       lets the horizon reach past the 5x5 detailed window without another
       resident column. */
    LodConfig lod_config;
    memset(&lod_config, 0, sizeof(lod_config));
    lod_config.seed = 0;
    lod_config.generator_version = MINENANO_WORLDGEN_VERSION;
    if (!lod_create(&lod_config, &game->lod)) {
        world_destroy(game->world);
        game->world = NULL;
        return 0;
    }
    /* The interior chunk prune measures itself against the detailed world's
       resident window; attaching the world lets every stream step and window
       request re-sync from it, so suppression always tracks the window the
       renderer walks — including harness paths that move the windows without
       going through the update sync. */
    lod_attach_world(game->lod, game->world);
    /* The LOD2 cache is deliberately NOT created here. It is a prototype the
       renderer leaves off by default, and creating it unconditionally made the
       frame loop generate it for a cache nothing samples: `game_step_lod` runs
       once per simulation substep, and one `lod2_generate_chunk` is
       16x32x16 = 8192 cells x 8 `lod1_derive_cell` calls each = 65,536
       worldgen derivations, up to five times per frame. The program turns it on
       through game_set_lod2_enabled() when the renderer actually wants it. */
    game->lod2 = NULL;
    game_attach_storage(game);
    game->seed = 0;
    game->day_phase = 0.25f;
    game->x = (float)WORLD_WIDTH * 0.5f;
    game->y = (float)WORLD_HEIGHT * 0.5f;
    game->z = (float)WORLD_DEPTH * 0.5f;
    game->yaw = 0.0f;
    game->pitch = -0.18f;
    for (size_t i = 0; i < BLOCK_COUNT; ++i) game->inventory[i] = 0;
    memset(game->material_inventory, 0, sizeof(game->material_inventory));
    game->tool_kind = TOOL_NONE;
    game->pickaxe_tier = PICKAXE_NONE;
    game->pickaxe_durability = 0;
    memset(game->furnaces, 0, sizeof(game->furnaces));
    game->furnace_count = 0;
    game->furnace_open = 0;
    game->furnace_tick_fraction = 0.0f;
    game->furnace_selection = 0;
    game->crafting_open = 0;
    game->crafting_selection = 0;
    game->vertical_velocity = 0.0f;
    game->break_cooldown = 0.0f;
    game->place_cooldown = 0.0f;
    game->walk_phase = 0.0f;
    game->held_swing = 0.0f;
    game->nav_repeat_timer = -1.0f;
    game->grounded = 1;
    game->paused = 0;
    game->inventory_open = 0;
    game->exit_requested = 0;
    game->modifier_held = 0;
    game->head_in_water = 0;
    game->in_water = 0;
    game->menu_index = MENU_RESUME;
    game->menu_confirm = 0;
    game->settings.render_dist = RENDER_DIST_NORMAL;
    game->status_message = STATUS_NONE;
    game->status_timer = 0.0f;
    game->autosave_timer = AUTOSAVE_SECONDS;
    game->anim_time = 0.0f;
    game->tick_div = 0;
    game->smoke_timer = 0.0f;
    /* Every world starts under a clear sky: the first weather roll comes
       after this stretch, so short harness runs never see a cloudburst. */
    game->weather = WEATHER_CLEAR;
    game->weather_timer = 20.0f;
    game->target_x = -1;
    game->target_y = -1;
    game->target_z = -1;
    game->mining_progress = 0.0f;
    game->mining_x = -1;
    game->mining_y = -1;
    game->mining_z = -1;
    game->mining_block = BLOCK_AIR;
    game->health = MAX_PLAYER_HEALTH;
    game->food = MAX_PLAYER_FOOD;
    game->fall_start_y = 0.0f;
    game->air_timer = 0.0f;
    game->regen_timer = 0.0f;
    memset(game->items, 0, sizeof(game->items));
    game->item_count = 0;
    memset(game->break_particles, 0, sizeof(game->break_particles));
    game->changed_blocks = 0;
    game->saved_changed_blocks = 0;
    game->state_revision = 0;
    game->saved_state_revision = 0;
    return 1;
}

/* LOD2 cache policy. The renderer is what decides whether anything samples
   LOD2 (`voxel_renderer_lod2_enabled`), and the program hands that decision
   here rather than the game layer guessing it.
    Why it matters: running the cache is expensive. `game_step_lod` runs once
    per streaming call — up to five times per frame behind the loading screen,
    exactly once per frame once gameplay is live (see main.c) — and one
    `lod2_generate_chunk` is 16x32x16 = 8192 cells, each costing eight
   `lod1_derive_cell` calls, i.e. 65,536 worldgen derivations per chunk. With
   the renderer's LOD2 off, all of it was generated for a cache no ray reads.
   With the flag off the cache is not created, so `game->lod2` stays NULL and
   `game_step_lod`'s existing NULL check skips the stream step entirely.
   Returns the state now in effect, so the caller can report a failed
   allocation instead of assuming it worked. */
int game_set_lod2_enabled(Game *game, int enabled) {
    if (!game) return 0;
    if (!enabled) {
        if (game->lod2) {
            lod2_destroy(game->lod2);
            game->lod2 = NULL;
        }
        return 0;
    }
    if (game->lod2) return 1;
    Lod2Config lod2_config;
    memset(&lod2_config, 0, sizeof(lod2_config));
    lod2_config.seed = game->seed;
    lod2_config.generator_version = MINENANO_WORLDGEN_VERSION;
    if (!lod2_create(&lod2_config, &game->lod2)) game->lod2 = NULL;
    return game->lod2 != NULL;
}

int game_init(Game *game, uint32_t seed) {
    if (!game_alloc(game)) return 0;
    if (!game_new_world(game, seed)) {
        game_free(game);
        return 0;
    }
    /* Drains through game_load_progress, not through a second streaming loop:
       the caller gets the world the frame loop would eventually have reached,
       with the pose already settled. Bounded like every other drain here. */
    for (int i = 0; i < 100000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY) return 1;
        if (result == WORLD_STEP_ERROR) break;
    }
    game_free(game);
    return 0;
}

void game_free(Game *game) {
    if (game->world) {
        world_destroy(game->world);
        game->world = NULL;
    }
    if (game->lod) {
        lod_destroy(game->lod);
        game->lod = NULL;
    }
    if (game->lod2) {
        lod2_destroy(game->lod2);
        game->lod2 = NULL;
    }
}

int game_new_world(Game *game, uint32_t seed) {
    if (!game || !game->world) return 0;
    /* Key the region layer to the new seed: columns stamped by a previous
       world read back as missing and regenerate instead of rendering
       foreign terrain. Stale records stay inert on disk (only edited
       columns are ever written, so the dead weight is small) and are
       overwritten with a new sequence wherever the new world is edited.
       Files are deliberately NOT deleted here: a later load in the same
       session must still find the previous world's edits. */
    game_note_region_key(seed, MINENANO_WORLDGEN_VERSION);
    world_set_seed(game->world, seed);
    world_request_window(game->world, WORLD_CHUNKS_X / 2, WORLD_CHUNKS_Z / 2);
    if (game->lod) {
        lod_set_seed(game->lod, seed);
        lod_request_window(game->lod, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
    }
    if (game->lod2) {
        lod2_set_seed(game->lod2, seed);
        lod2_request_window(game->lod2, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
    }
    /* Spawn selection reads terrain, so it cannot run yet: it waits for the
       window, exactly like a load's pose recovery. The frame loop streams the
       window one unit per step and game_load_progress runs the search when the
       terrain lands. Draining here instead would block the frame loop for the
       whole 5x5 window, which is the one thing the streaming design exists to
       avoid. */
    game->world_ready = 0;
    game->moving = 0;
    game->needs_spawn_search = 1;
    game->needs_pose_recovery = 0;
    game->seed = seed;
    game->day_phase = 0.25f;
    for (size_t i = 0; i < BLOCK_COUNT; ++i) game->inventory[i] = 0;
    memset(game->material_inventory, 0, sizeof(game->material_inventory));
    game->tool_kind = TOOL_NONE;
    game->pickaxe_tier = PICKAXE_NONE;
    game->pickaxe_durability = 0;
    memset(game->furnaces, 0, sizeof(game->furnaces));
    game->furnace_count = 0;
    game->furnace_open = 0;
    game->furnace_tick_fraction = 0.0f;
    game->crafting_open = 0;
    game->crafting_selection = 0;
    game->inventory[BLOCK_DIRT] = 20;
    game->inventory[BLOCK_PLANKS] = 8;
    game_hotbar_reset_default(game);
    game->selected_block = BLOCK_DIRT;
    /* Provisional pose: physics does not run until the window is resident and
       the spawn search has moved the player onto real terrain, so this value
       is never simulated or shown. */
    game->x = (float)WORLD_WIDTH * 0.5f;
    game->z = (float)WORLD_DEPTH * 0.5f;
    game->y = (float)WORLD_HEIGHT * 0.5f;
    game->vertical_velocity = 0.0f;
    game->grounded = 1;
    game->changed_blocks = 0;
    game->saved_changed_blocks = 0;
    game->state_revision = 1;
    game->saved_state_revision = 0;
    game->paused = 0;
    game->inventory_open = 0;
    game->break_cooldown = 0.0f;
    game->place_cooldown = 0.0f;
    game->walk_phase = 0.0f;
    game->held_swing = 0.0f;
    game->nav_repeat_timer = -1.0f;
    game->autosave_timer = AUTOSAVE_SECONDS;
    game->anim_time = 0.0f;
    game->tick_div = 0;
    game->smoke_timer = 0.0f;
    game->weather = WEATHER_CLEAR;
    game->weather_timer = 20.0f;
    game->menu_confirm = 0;
    game->target_x = -1;
    game->target_y = -1;
    game->target_z = -1;
    game->mining_progress = 0.0f;
    game->mining_x = -1;
    game->mining_y = -1;
    game->mining_z = -1;
    game->mining_block = BLOCK_AIR;
    game->health = MAX_PLAYER_HEALTH;
    game->food = MAX_PLAYER_FOOD;
    game->fall_start_y = 0.0f;
    game->air_timer = 0.0f;
    game->regen_timer = 0.0f;
    memset(game->items, 0, sizeof(game->items));
    game->item_count = 0;
    memset(game->break_particles, 0, sizeof(game->break_particles));
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Break particles (cosmetic, never persisted)                               */
/* ------------------------------------------------------------------------- */

static uint32_t particle_spawn_salt(const Game *game, int x, int y, int z,
                                    int slot) {
    return game->seed ^ (uint32_t)(x * 73856093) ^ (uint32_t)(y * 19349663) ^
           (uint32_t)(z * 83492791) ^ (game->changed_blocks * 0x9e3779b1u) ^
           (uint32_t)(slot * 0x85ebca77u);
}

/* Emits `count` texture-matched fragments at a block cell. Velocities and
   atlas sample points derive from a deterministic hash, so the same break
   always looks identical and the path never calls malloc. A successful break
   asks for a burst (BREAK_PARTICLES_PER_BREAK); holding the mine button on a
   hardness block asks for one flake per interval, so the block comes apart on
   screen while it is being worked. */
static void emit_break_particles(Game *game, uint8_t block_id, int x, int y,
                                 int z, int count) {
    /* Call sites are only the two successful-removal paths and the mining
       loop, so every break (including instant flora and hand-broken stone)
       emits here and no rejected attempt can reach this function. */
    for (int i = 0; i < count; ++i) {
        int slot = -1;
        float oldest = -1.0f;
        for (int p = 0; p < BREAK_PARTICLE_LIMIT; ++p) {
            if (!game->break_particles[p].alive) {
                slot = p;
                break;
            }
            if (oldest < 0.0f || game->break_particles[p].age > oldest) {
                oldest = game->break_particles[p].age;
                slot = p;
            }
        }
        if (slot < 0) return;
        BreakParticle *particle = &game->break_particles[slot];
        const uint32_t salt = particle_spawn_salt(game, x, y, z, slot);
        memset(particle, 0, sizeof(*particle));
        particle->x = (float)x + 0.2f + (float)(salt & 15u) * (0.06f / 1.0f);
        particle->y = (float)y + 0.2f + (float)((salt >> 4) & 15u) * 0.06f;
        particle->z = (float)z + 0.2f + (float)((salt >> 8) & 15u) * 0.06f;
        particle->vx = (float)((int)((salt >> 12) & 7u) - 3) * 0.9f;
        particle->vy = 1.6f + (float)((salt >> 15) & 3u) * 0.45f;
        particle->vz = (float)((int)((salt >> 17) & 7u) - 3) * 0.9f;
        particle->age = 0.0f;
        particle->lifetime = BREAK_PARTICLE_LIFETIME *
                             (0.75f + (float)((salt >> 20) & 3u) * 0.125f);
        particle->block_id = block_id;
        particle->alive = 1;
    }
}

static void break_particles_update(Game *game, float dt) {
    /* Tolerates dt*3 from the deferred tick: debris uses semi-implicit Euler
       (age/vy/pos all linear in dt, no stability limit at these steps) and
       smoke is buoyant with no gravity, so a 3x step only coarsens the arc,
       which is cosmetic. */
    for (int i = 0; i < BREAK_PARTICLE_LIMIT; ++i) {
        BreakParticle *particle = &game->break_particles[i];
        if (!particle->alive) continue;
        particle->age += dt;
        if (particle->age >= particle->lifetime) {
            particle->alive = 0;
            continue;
        }
        if (particle->smoke) {
            /* Smoke puff: buoyant rise, slight drag, no gravity. */
            particle->vy += 0.6f * dt;
            if (particle->vy > 2.0f) particle->vy = 2.0f;
            particle->vx *= (1.0f - 0.4f * dt);
            particle->vz *= (1.0f - 0.4f * dt);
            particle->x += particle->vx * dt;
            particle->y += particle->vy * dt;
            particle->z += particle->vz * dt;
            continue;
        }
        particle->vy -= BREAK_PARTICLE_GRAVITY * dt;
        particle->x += particle->vx * dt;
        particle->y += particle->vy * dt;
        particle->z += particle->vz * dt;
    }
}

/* Emits one smoke puff above an emitter cell. block_id carries the source
   (torch/lava) for tinting; smoke=1 tells the renderer to draw grey
   translucent instead of atlas-tinted debris. */
static void emit_smoke_puff(Game *game, uint8_t source_id, int x, int y, int z) {
    int slot = -1;
    float oldest = -1.0f;
    for (int p = 0; p < BREAK_PARTICLE_LIMIT; ++p) {
        if (!game->break_particles[p].alive) {
            slot = p;
            break;
        }
        if (oldest < 0.0f || game->break_particles[p].age > oldest) {
            oldest = game->break_particles[p].age;
            slot = p;
        }
    }
    if (slot < 0) return;
    BreakParticle *particle = &game->break_particles[slot];
    const uint32_t salt = particle_spawn_salt(game, x, y, z, slot + 77);
    memset(particle, 0, sizeof(*particle));
    particle->x = (float)x + 0.35f + (float)(salt & 7u) * 0.04f;
    particle->y = (float)y + 0.85f + (float)((salt >> 3) & 7u) * 0.03f;
    particle->z = (float)z + 0.35f + (float)((salt >> 6) & 7u) * 0.04f;
    particle->vx = (float)((int)((salt >> 9) & 7u) - 3) * 0.12f;
    particle->vy = TORCH_SMOKE_VY + (float)((salt >> 12) & 3u) * 0.2f;
    particle->vz = (float)((int)((salt >> 14) & 7u) - 3) * 0.12f;
    particle->age = 0.0f;
    particle->lifetime = TORCH_SMOKE_LIFETIME *
                         (0.8f + (float)((salt >> 17) & 3u) * 0.15f);
    particle->block_id = source_id;
    particle->alive = 1;
    particle->smoke = 1;
}

/* 1 when the block is a smoke emitter: torches and burning lava/furnace. */
static int smoke_emitter_id(uint8_t id) {
    return id == BLOCK_TORCH || id == BLOCK_REDSTONE_TORCH_ON ||
           id == BLOCK_FLOWING_LAVA || id == BLOCK_STATIONARY_LAVA ||
           id == BLOCK_LIT_FURNACE || id == BLOCK_FIRE;
}

/* Scans up to 7x5x7 cells around the player for emitters and spawns at most
   TORCH_SMOKE_LIMIT puffs. Bounded (245 game_block reads, no allocation),
   cosmetic only. Unloaded cells read as bedrock and never match. */
static void torch_smoke_update(Game *game) {
    const int px = minenano_floorf(game->x);
    const int py = minenano_floorf(game->y);
    const int pz = minenano_floorf(game->z);
    int spawned = 0;
    for (int dy = -2; dy <= 2 && spawned < TORCH_SMOKE_LIMIT; ++dy) {
        for (int dx = -3; dx <= 3 && spawned < TORCH_SMOKE_LIMIT; ++dx) {
            for (int dz = -3; dz <= 3 && spawned < TORCH_SMOKE_LIMIT; ++dz) {
                const uint8_t id =
                    game_block(game, px + dx, py + dy, pz + dz);
                if (!smoke_emitter_id(id)) continue;
                emit_smoke_puff(game, id, px + dx, py + dy, pz + dz);
                ++spawned;
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Targeting and interaction                                                 */
/* ------------------------------------------------------------------------- */

#define REACH 5.0f

static int ore_material_drop(uint8_t ore, int pickaxe_tier, uint8_t *item,
                             uint8_t *amount) {
    int required_tier = 0;
    uint8_t drop_item = 0, drop_amount = 1;
    switch (ore) {
    case BLOCK_COAL_ORE:
        required_tier = PICKAXE_WOOD;
        drop_item = ITEM_COAL;
        break;
    case BLOCK_DIAMOND_ORE:
        required_tier = PICKAXE_IRON;
        drop_item = ITEM_DIAMOND;
        break;
    case BLOCK_REDSTONE_ORE:
    case BLOCK_LIT_REDSTONE_ORE:
        required_tier = PICKAXE_IRON;
        drop_item = ITEM_REDSTONE_DUST;
        drop_amount = 4;
        break;
    case BLOCK_LAPIS_ORE:
        required_tier = PICKAXE_STONE;
        drop_item = ITEM_LAPIS_LAZULI;
        /* Beta drops four to eight lapis; derive the roll from world and
           position so the lightweight game loop needs no RNG allocation. */
        drop_amount = 4;
        break;
    default:
        return 0;
    }
    if (pickaxe_tier < required_tier) return 0;
    *item = drop_item;
    *amount = drop_amount;
    return 1;
}

static int mining_required_tier(uint8_t block) {
    switch (block) {
    /* Bare hands break stone but do not produce cobblestone; a wooden
       pickaxe is the first tier that harvests it in Beta survival. */
    case BLOCK_STONE: return PICKAXE_WOOD;
    case BLOCK_COAL_ORE: return PICKAXE_WOOD;
    case BLOCK_IRON_ORE:
    case BLOCK_LAPIS_ORE: return PICKAXE_STONE;
    case BLOCK_GOLD_ORE:
    case BLOCK_DIAMOND_ORE:
    case BLOCK_REDSTONE_ORE:
    case BLOCK_LIT_REDSTONE_ORE: return PICKAXE_IRON;
    case BLOCK_OBSIDIAN: return PICKAXE_DIAMOND;
    default: return PICKAXE_NONE;
    }
}

static uint8_t ore_material_amount(const Game *game, uint8_t ore, int x, int y,
                                  int z) {
    const uint32_t mix = game->seed ^ (uint32_t)(x * 73856093) ^
                         (uint32_t)(y * 19349663) ^
                         (uint32_t)(z * 83492791) ^ game->changed_blocks;
    if (ore == BLOCK_LAPIS_ORE) return (uint8_t)(4u + mix % 5u);
    if (ore == BLOCK_REDSTONE_ORE || ore == BLOCK_LIT_REDSTONE_ORE)
        return (uint8_t)(4u + mix % 2u);
    return 1;
}

static uint32_t block_drop_roll(const Game *game, int x, int y, int z) {
    return game->seed ^ (uint32_t)(x * 73856093) ^
           (uint32_t)(y * 19349663) ^ (uint32_t)(z * 83492791) ^
           game->changed_blocks;
}

static void wear_tool(Game *game) {
    if (game->game_mode == GAME_MODE_CREATIVE) return;   /* no durability cost */
    if (game->tool_kind == TOOL_NONE || game->pickaxe_durability == 0) return;
    game->pickaxe_durability--;
    /* A worn-out tool is gone. Clearing the tier as well as the kind is what
       lets the HUD and the mining rules read one condition ("no tool") instead
       of two. */
    if (game->pickaxe_durability == 0) {
        game->tool_kind = TOOL_NONE;
        game->pickaxe_tier = PICKAXE_NONE;
    }
}

static FurnaceEntity *furnace_at(Game *game, int x, int y, int z, int create) {
    for (uint8_t i = 0; i < game->furnace_count; ++i)
        if (game->furnaces[i].x == x && game->furnaces[i].y == y &&
            game->furnaces[i].z == z)
            return &game->furnaces[i];
    if (!create || game->furnace_count >= FURNACE_ENTITY_LIMIT) return NULL;
    FurnaceEntity *f = &game->furnaces[game->furnace_count++];
    memset(f, 0, sizeof(*f));
    f->x = (int16_t)x;
    f->y = (int16_t)y;
    f->z = (int16_t)z;
    return f;
}

const FurnaceEntity *game_furnace_at(const Game *game, int x, int y, int z) {
    if (!game) return NULL;
    for (uint8_t i = 0; i < game->furnace_count; ++i)
        if (game->furnaces[i].x == x && game->furnaces[i].y == y &&
            game->furnaces[i].z == z)
            return &game->furnaces[i];
    return NULL;
}

static void furnace_remove(Game *game, int x, int y, int z) {
    for (uint8_t i = 0; i < game->furnace_count; ++i) {
        if (game->furnaces[i].x != x || game->furnaces[i].y != y ||
            game->furnaces[i].z != z)
            continue;
        game->furnaces[i] = game->furnaces[--game->furnace_count];
        memset(&game->furnaces[game->furnace_count], 0, sizeof(FurnaceEntity));
        return;
    }
}

static int furnace_contents_fit(const Game *game, const FurnaceEntity *f) {
    if (!f) return 1;
    if (f->input_count && (unsigned)game->inventory[f->input_id] + f->input_count > 99u)
        return 0;
    if (f->fuel_count) {
        if (f->fuel_id == ITEM_COAL || f->fuel_id == ITEM_STICK) {
            if ((unsigned)game->material_inventory[f->fuel_id] + f->fuel_count > MATERIAL_STACK_LIMIT)
                return 0;
        } else if ((unsigned)game->inventory[f->fuel_id] + f->fuel_count > 99u) return 0;
    }
    if (f->output_count) {
        if (f->output_id == BLOCK_GLASS || f->output_id == BLOCK_STONE) {
            if ((unsigned)game->inventory[f->output_id] + f->output_count > 99u)
                return 0;
        } else if ((unsigned)game->material_inventory[f->output_id] +
                   f->output_count > MATERIAL_STACK_LIMIT)
            return 0;
    }
    return 1;
}

static void furnace_collect(Game *game, const FurnaceEntity *f) {
    if (!f) return;
    if (f->input_count) game->inventory[f->input_id] += f->input_count;
    if (f->fuel_count) {
        if (f->fuel_id == ITEM_COAL || f->fuel_id == ITEM_STICK)
            game->material_inventory[f->fuel_id] += f->fuel_count;
        else game->inventory[f->fuel_id] += f->fuel_count;
    }
    if (f->output_count) {
        if (f->output_id == BLOCK_GLASS || f->output_id == BLOCK_STONE)
            game->inventory[f->output_id] += f->output_count;
        else
            game->material_inventory[f->output_id] += f->output_count;
    }
}

static int furnace_has_room(const FurnaceEntity *f) {
    uint8_t expected = ITEM_IRON_INGOT;
    if (f->input_id == BLOCK_GOLD_ORE) expected = ITEM_GOLD_INGOT;
    else if (f->input_id == BLOCK_SAND) expected = BLOCK_GLASS;
    else if (f->input_id == BLOCK_COBBLESTONE) expected = BLOCK_STONE;
    return f->output_count == 0 ||
           (f->output_id == expected && f->output_count < MATERIAL_STACK_LIMIT);
}

static int furnace_input_valid(const FurnaceEntity *f) {
    return (f->input_id == BLOCK_IRON_ORE || f->input_id == BLOCK_GOLD_ORE ||
            f->input_id == BLOCK_SAND || f->input_id == BLOCK_COBBLESTONE) &&
           f->input_count > 0;
}

static uint16_t furnace_fuel_ticks(uint8_t id) {
    if (id == ITEM_COAL) return 1600;
    if (id == BLOCK_PLANKS || id == BLOCK_WOOD) return 300;
    if (id == ITEM_STICK) return 100;
    return 0;
}

static void furnace_tick(Game *game, float dt) {
    game->furnace_tick_fraction += dt * 20.0f;
    while (game->furnace_tick_fraction >= 1.0f) {
        game->furnace_tick_fraction -= 1.0f;
        for (uint8_t i = 0; i < game->furnace_count; ++i) {
            FurnaceEntity *f = &game->furnaces[i];
            if (f->y < 0 || f->y >= WORLD_HEIGHT) continue;
            const uint16_t old_burn = f->burn_ticks, old_cook = f->cook_ticks;
            const uint8_t old_input = f->input_count, old_fuel = f->fuel_count;
            const uint8_t old_output = f->output_count;
            const int smeltable = furnace_input_valid(f) && furnace_has_room(f);
            if (smeltable && f->burn_ticks == 0 && f->fuel_count > 0) {
                const uint16_t fuel = furnace_fuel_ticks(f->fuel_id);
                if (fuel) {
                    f->burn_ticks = fuel;
                    if (--f->fuel_count == 0) f->fuel_id = 0;
                }
            }
            if (f->burn_ticks > 0) {
                if (smeltable && ++f->cook_ticks >= 200) {
                    f->cook_ticks = 0;
                    --f->input_count;
                    uint8_t result = ITEM_IRON_INGOT;
                    if (f->input_id == BLOCK_GOLD_ORE) result = ITEM_GOLD_INGOT;
                    else if (f->input_id == BLOCK_SAND) result = BLOCK_GLASS;
                    else if (f->input_id == BLOCK_COBBLESTONE)
                        result = BLOCK_STONE;
                    if (f->output_count == 0) f->output_id = result;
                    ++f->output_count;
                    if (!f->input_count) f->input_id = 0;
                }
                --f->burn_ticks;
            } else if (f->cook_ticks > 0) {
                --f->cook_ticks;
            }
            uint8_t block = game_block(game, f->x, f->y, f->z);
            if (block == BLOCK_FURNACE && f->burn_ticks) {
                (void)game_set_block(game, f->x, f->y, f->z, BLOCK_LIT_FURNACE);
                ++game->changed_blocks;
                mark_persistent_change(game);
            } else if (block == BLOCK_LIT_FURNACE && !f->burn_ticks) {
                (void)game_set_block(game, f->x, f->y, f->z, BLOCK_FURNACE);
                ++game->changed_blocks;
                mark_persistent_change(game);
            }
            if (f->burn_ticks != old_burn || f->cook_ticks != old_cook ||
                f->input_count != old_input || f->fuel_count != old_fuel ||
                f->output_count != old_output)
                mark_persistent_change(game);
        }
    }
}

static void autosave_update(Game *game, float dt) {
    game->autosave_timer -= dt;
    if (game->autosave_timer > 0.0f) return;
    game->autosave_timer = AUTOSAVE_SECONDS;
    if (game->state_revision != game->saved_state_revision && game_save(game))
        game_notify(game, STATUS_SAVED);
}

static int furnace_transfer(Game *game, FurnaceEntity *f, int slot) {
    if (slot == 0) {
        if (f->input_count) {
            const uint8_t id = f->input_id;
            const uint8_t amount = f->input_count < 99 - game->inventory[id]
                                       ? f->input_count
                                       : (uint8_t)(99 - game->inventory[id]);
            if (!amount) return 0;
            f->input_count -= amount;
            game->inventory[id] += amount;
            if (!f->input_count) f->input_id = 0;
            return 1;
        }
        const uint8_t id = game->inventory[BLOCK_IRON_ORE]
                               ? BLOCK_IRON_ORE
                               : game->inventory[BLOCK_GOLD_ORE]
                                     ? BLOCK_GOLD_ORE
                                     : game->inventory[BLOCK_SAND]
                                           ? BLOCK_SAND
                                           : BLOCK_COBBLESTONE;
        if (!game->inventory[id]) return 0;
        f->input_count = game->inventory[id] < 64 ? game->inventory[id] : 64;
        game->inventory[id] -= f->input_count;
        f->input_id = id;
        return 1;
    }
    if (slot == 1) {
        if (f->fuel_count) {
            const uint8_t id = f->fuel_id;
            if (id == ITEM_COAL || id == ITEM_STICK) {
                const uint8_t amount = f->fuel_count < MATERIAL_STACK_LIMIT - game->material_inventory[id]
                                           ? f->fuel_count
                                           : (uint8_t)(MATERIAL_STACK_LIMIT - game->material_inventory[id]);
                if (!amount) return 0;
                f->fuel_count -= amount;
                game->material_inventory[id] += amount;
            } else {
                const uint8_t amount = f->fuel_count < 99 - game->inventory[id]
                                           ? f->fuel_count
                                           : (uint8_t)(99 - game->inventory[id]);
                if (!amount) return 0;
                f->fuel_count -= amount;
                game->inventory[id] += amount;
            }
            if (!f->fuel_count) f->fuel_id = 0;
            return 1;
        }
        uint8_t id = game->material_inventory[ITEM_COAL] ? ITEM_COAL
                   : game->material_inventory[ITEM_STICK] ? ITEM_STICK
                   : game->inventory[BLOCK_PLANKS] ? BLOCK_PLANKS : BLOCK_WOOD;
        if (id == ITEM_COAL || id == ITEM_STICK) {
            f->fuel_count = game->material_inventory[id] < 64
                                ? game->material_inventory[id] : 64;
            if (!f->fuel_count) return 0;
            game->material_inventory[id] -= f->fuel_count;
        } else {
            f->fuel_count = game->inventory[id] < 64 ? game->inventory[id] : 64;
            if (!f->fuel_count) return 0;
            game->inventory[id] -= f->fuel_count;
        }
        f->fuel_id = id;
        return 1;
    }
    if (slot == 2 && f->output_count) {
        const int is_block =
            f->output_id == BLOCK_GLASS || f->output_id == BLOCK_STONE;
        const unsigned have = is_block ? game->inventory[f->output_id]
                                       : game->material_inventory[f->output_id];
        const unsigned limit = is_block ? 99u : MATERIAL_STACK_LIMIT;
        const unsigned room = limit - have;
        const unsigned take =
            f->output_count < room ? f->output_count : room;
        if (!take) return 0;
        if (is_block) game->inventory[f->output_id] += (uint8_t)take;
        else game->material_inventory[f->output_id] += (uint8_t)take;
        f->output_count = (uint8_t)(f->output_count - take);
        if (!f->output_count) f->output_id = 0;
        return 1;
    }
    return 0;
}

/* 1 when a cell ends a targeting ray. Water, lava, fire and the portal are
   looked through so the ray reaches whatever is behind them; a plant or a pane
   is not, which is what makes tall grass snag the crosshair the way it does in
   the era. */
static int ray_stops_at(uint8_t id) {
    switch (id) {
        case BLOCK_AIR:
        case BLOCK_WATER:
        case BLOCK_FLOWING_WATER:
        case BLOCK_FLOWING_LAVA:
        case BLOCK_STATIONARY_LAVA:
        case BLOCK_FIRE:
        case BLOCK_MOVING_BLOCK:
        case BLOCK_NETHER_PORTAL:
            return 0;
        default:
            return 1;
    }
}

int game_ray_target(const Game *game, int *hit_x, int *hit_y, int *hit_z,
                    int *last_x, int *last_y, int *last_z) {
    const float dx = sinf(game->yaw) * cosf(game->pitch);
    const float dy = sinf(game->pitch);
    const float dz = cosf(game->yaw) * cosf(game->pitch);
    int x = minenano_floorf(game->x), y = minenano_floorf(game->y);
    int z = minenano_floorf(game->z);
    const int sx = dx < 0.0f ? -1 : 1;
    const int sy = dy < 0.0f ? -1 : 1;
    const int sz = dz < 0.0f ? -1 : 1;
    const float ddx = dx == 0.0f ? 1.0e30f : fabsf(1.0f / dx);
    const float ddy = dy == 0.0f ? 1.0e30f : fabsf(1.0f / dy);
    const float ddz = dz == 0.0f ? 1.0e30f : fabsf(1.0f / dz);
    float tx = dx < 0.0f ? (game->x - (float)x) * ddx : ((float)x + 1.0f - game->x) * ddx;
    float ty = dy < 0.0f ? (game->y - (float)y) * ddy : ((float)y + 1.0f - game->y) * ddy;
    float tz = dz < 0.0f ? (game->z - (float)z) * ddz : ((float)z + 1.0f - game->z) * ddz;
    *last_x = x; *last_y = y; *last_z = z;
    /* Distance at which the ray entered the current cell, so a partial shape
       can be tested against the cell's own passage rather than the whole ray. */
    float travelled = 0.0f;
    for (int step = 0; step < 32; ++step) {
        if (tx > REACH && ty > REACH && tz > REACH) break;
        const uint8_t id = game_block(game, x, y, z);
        if (ray_stops_at(id)) {
            int stops = 1;
            /* A block that does not fill its cell only stops the ray when the
               ray actually meets its geometry, so a slab is not targetable
               through the half of the cell it leaves empty. Blocks with no
               collision volume at all (plants, fluids excluded above) keep
               the pre-shapes behavior: the cell itself is the target, since
               there is no geometry to test against. */
            if (!shape_is_full(id) &&
                shape_kind(id) != SHAPE_KIND_NONE) {
                uint8_t meta = 0;
                if (world_get_meta(game->world, x, y, z, &meta) !=
                    WORLD_ACCESS_OK)
                    meta = 0;
                const float cell_exit =
                    tx < ty ? (tx < tz ? tx : tz) : (ty < tz ? ty : tz);
                stops = shape_ray_hits(id, meta, (float)x, (float)y, (float)z,
                                       game->x, game->y, game->z, dx, dy, dz,
                                       travelled, cell_exit);
            }
            if (stops) {
                *hit_x = x; *hit_y = y; *hit_z = z;
                return 1;
            }
        }
        *last_x = x; *last_y = y; *last_z = z;
        if (tx < ty && tx < tz) { x += sx; travelled = tx; tx += ddx; }
        else if (ty < tz) { y += sy; travelled = ty; ty += ddy; }
        else { z += sz; travelled = tz; tz += ddz; }
    }
    return 0;
}

/* Why an action did not happen.

   Breaking explains itself: the block disappears, or its crack overlay makes
   the wait visible. Placement does not — the block simply never appears — so
   the refusal has to travel back to the caller, which is the only place that
   knows whether the player just pressed or is still holding. */
typedef enum {
    INTERACT_OK = 0,
    INTERACT_NO_TARGET,     /* nothing in reach */
    INTERACT_BLOCKED,       /* the player's own body is in the way */
    INTERACT_NO_STOCK,      /* survival, and the selected stack is empty */
    INTERACT_REFUSED        /* occupied, outside the world, not placeable */
} InteractResult;

/* The tool-tier rule, in one place. Returns 1 when the action removes the
   block: everything in creative, anything whose required tier the pickaxe
   meets, and stone by hand (Beta breaks it and yields nothing). Returns 0 for
   a block this tool cannot remove at all, which is the case the player has to
   be told about — holding the button for the full 15 seconds otherwise ends
   exactly where it started, with no drop and no explanation. */
static int break_will_remove(const Game *game, uint8_t block) {
    if (game->game_mode == GAME_MODE_CREATIVE) return 1;
    const int required = mining_required_tier(block);
    if (required <= PICKAXE_NONE) return 1;
    /* The tier now belongs to a tool kind. Without this an iron axe would
       inherit the pickaxe's tier rule and harvest ore it cannot harvest. */
    if (game->tool_kind != TOOL_PICKAXE) return block == BLOCK_STONE;
    if (required <= game->pickaxe_tier) return 1;
    return block == BLOCK_STONE;
}

/* Chooses the toast for a refused placement. One place decides, so the two
   call sites cannot disagree about what "no target" reads as. */
static uint8_t placement_status(InteractResult result) {
    switch (result) {
        case INTERACT_NO_TARGET: return STATUS_NOTHING_TO_BUILD_ON;
        case INTERACT_BLOCKED: return STATUS_TOO_CLOSE;
        case INTERACT_NO_STOCK: return STATUS_NO_BLOCKS_LEFT;
        default: return STATUS_CANNOT_PLACE;
    }
}

static void break_target(Game *game) {
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) return;
    {
        const uint8_t harvested = game_block(game, hx, hy, hz);
        if (harvested == BLOCK_BEDROCK || harvested == BLOCK_AIR ||
            harvested == BLOCK_PISTON_HEAD || harvested == BLOCK_MOVING_BLOCK ||
            harvested == BLOCK_LOCKED_CHEST) return;
        if (game_block_hardness(harvested) < 0.0f) return;
        const FurnaceEntity *furnace =
            (harvested == BLOCK_FURNACE || harvested == BLOCK_LIT_FURNACE)
                ? game_furnace_at(game, hx, hy, hz) : NULL;
        /* Stone crumbles into cobblestone, like the genre standard. */
        uint8_t drop = harvested;
        int drops_block = 1;
        if (harvested == BLOCK_STONE) drop = BLOCK_COBBLESTONE;
        else if (harvested == BLOCK_GRASS) drop = BLOCK_DIRT;
        else if (harvested == BLOCK_LIT_FURNACE) drop = BLOCK_FURNACE;
        else if (harvested == BLOCK_LIT_REDSTONE_ORE) drop = BLOCK_REDSTONE_ORE;
        else if (harvested == BLOCK_REDSTONE_TORCH_OFF)
            drop = BLOCK_REDSTONE_TORCH_ON;
        else if (harvested == BLOCK_REDSTONE_REPEATER_ON)
            drop = BLOCK_REDSTONE_REPEATER_OFF;
        else if (harvested == BLOCK_WALL_SIGN) drop = BLOCK_STANDING_SIGN;
        else if (harvested == BLOCK_GLASS) drops_block = 0;
        else if (harvested == BLOCK_LEAVES || harvested == BLOCK_BIRCH_LEAVES ||
                 harvested == BLOCK_SPRUCE_LEAVES) {
            /* Shears cut the foliage itself; by hand the era's rule is a
               1-in-16 sapling and nothing else. */
            if (game->tool_kind == TOOL_SHEARS) drop = harvested;
            else if ((block_drop_roll(game, hx, hy, hz) & 15u) == 0u)
                drop = BLOCK_SAPLING;
            else drops_block = 0;
        }
        const int creative = game->game_mode == GAME_MODE_CREATIVE;
        if (!break_will_remove(game, harvested)) return;
        if (!creative && mining_required_tier(harvested) > game->pickaxe_tier) {
            /* Stone by hand: it still breaks (and wears the tool), but the
               drop rules say nothing comes out. Gated ores and obsidian stay
               intact — break_will_remove already sent those back above. */
            remove_door_pair(game, hx, hy, hz);
            (void)game_set_block(game, hx, hy, hz, BLOCK_AIR);
            (void)game_set_meta(game, hx, hy, hz, 0);
            emit_break_particles(game, harvested, hx, hy, hz,
                                 BREAK_PARTICLES_PER_BREAK);
            game->held_swing = 1.0f;   /* view-model pulse */
            wear_tool(game);
            game->changed_blocks++;
            mark_persistent_change(game);
            return;
        }
        uint8_t material = 0, material_amount = 0;
        int drops_material =
            ore_material_drop(harvested, game->pickaxe_tier, &material,
                              &material_amount);
        if (!drops_material && harvested == BLOCK_GRAVEL &&
            block_drop_roll(game, hx, hy, hz) % 10u == 0u) {
            material = ITEM_FLINT;
            material_amount = 1;
            drops_material = 1;
            drops_block = 0;
        }
        if (furnace && !furnace_contents_fit(game, furnace)) {
            game_notify(game, STATUS_INVENTORY_FULL);
            return;
        }
        /* The block always breaks; drops land as item entities so a full
           inventory never erases the harvest. */
        remove_door_pair(game, hx, hy, hz);
        (void)game_set_block(game, hx, hy, hz, BLOCK_AIR);
        (void)game_set_meta(game, hx, hy, hz, 0);
        emit_break_particles(game, harvested, hx, hy, hz,
                             BREAK_PARTICLES_PER_BREAK);
        game->held_swing = 1.0f;   /* view-model pulse */
        const float drop_x = (float)hx + 0.5f;
        const float drop_y = (float)hy + 0.5f;
        const float drop_z = (float)hz + 0.5f;
        /* Creative has unlimited blocks, so a break leaves no drop behind. */
        if (!creative && drops_material) {
            material_amount = ore_material_amount(game, harvested, hx, hy, hz);
            (void)game_spawn_item(game, RECIPE_MATERIAL, material,
                                  material_amount, drop_x, drop_y, drop_z);
        } else if (!creative && drops_block &&
                   game_block_is_placeable(drop)) {
            (void)game_spawn_item(game, RECIPE_BLOCK, drop, 1, drop_x, drop_y,
                                  drop_z);
        }
        if (furnace) {
            furnace_collect(game, furnace);
            furnace_remove(game, hx, hy, hz);
        }
        wear_tool(game);
        game->changed_blocks++;
        mark_persistent_change(game);
        return;
    }
}

/* Metadata contract for newly placed blocks (renderer reads these bits via
   shapes.c; this is the single writer).
     - SLAB (44): bit 0x8 = top half, 0 = bottom half (Beta). Top iff the
       clicked face is the bottom face (placed cell below hit cell, dy=-1);
       every other face (top/side) yields the bottom slab.
     - STAIRS (53 wood, 67 cobble): bits 0..1 = facing, counter-clockwise
       seen from above: 0 = -Z, 1 = +X, 2 = +Z, 3 = -X (SHAPE_META_STAIRS_FACING).
       From the player yaw: the half of the cell looked INTO. The step lands on
       the far side so it can be walked up from where the player stands.
     - TORCH (50) and REDSTONE_TORCH_ON (76): wall/floor code from the face
       normal N = placed - hit: N=(0,+1,0) -> 5 (floor post); N=(-1,0,0) -> 1;
       N=(+1,0,0) -> 2; N=(0,0,-1) -> 3; N=(0,0,+1) -> 4; anything else
       (ceiling N=(0,-1,0)) falls back to 5. shapes.c draws the same post for
       every value today; the bits are for the renderer agent.
     - SNOW_LAYER (78): fresh cell stores 0 (one 1/8 layer). Placing snow onto
       an existing snow cell stacks instead (see place_target): hit meta+1,
       capped at 7 (full-block height (meta&7)+1 eighths).
     - DOOR (64 wood, 71 iron): bits 2..3 = facing (same 0..3 as stairs,
       SHAPE_META_DOOR_FACING), bit 0x1 = open (always 0 at placement),
       bit 0x2 = upper half (SHAPE_META_DOOR_UPPER, set only on the y+1 cell).
       The lower cell stores (facing<<2), the upper (facing<<2)|0x2.
     - Everything else (wool, sugar cane, cake, ...) stores 0. */
static int placement_facing(const Game *game) {
    const float dx = sinf(game->yaw);
    const float dz = cosf(game->yaw);
    return fabsf(dx) > fabsf(dz) ? (dx > 0.0f ? 1 : 3)
                                 : (dz > 0.0f ? 2 : 0);
}

static uint8_t placement_meta_for(const Game *game, int hx, int hy, int hz,
                                   int lx, int ly, int lz) {
    const uint8_t id = game->selected_block;
    if (id == BLOCK_SLAB) {
        /* Top half only when fastened under a block (clicked its underside). */
        return (ly < hy) ? SHAPE_META_SLAB_TOP : 0;
    }
    if (shape_kind(id) == SHAPE_KIND_STAIRS) {
        return (uint8_t)(placement_facing(game) & (int)SHAPE_META_STAIRS_FACING);
    }
    if (id == BLOCK_TORCH || id == BLOCK_REDSTONE_TORCH_ON) {
        const int dx = lx - hx, dy = ly - hy, dz = lz - hz;
        if (dy == 1 && dx == 0 && dz == 0) return 5;
        if (dx == -1 && dy == 0 && dz == 0) return 1;
        if (dx == 1 && dy == 0 && dz == 0) return 2;
        if (dz == -1 && dx == 0 && dy == 0) return 3;
        if (dz == 1 && dx == 0 && dy == 0) return 4;
        return 5;
    }
    if (shape_kind(id) == SHAPE_KIND_DOOR) {
        return (uint8_t)((placement_facing(game) << 2) & (int)SHAPE_META_DOOR_FACING);
    }
    return 0;
}

/* Returns why the block did not appear, so the caller can say so. */
static InteractResult place_target(Game *game) {
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz))
        return INTERACT_NO_TARGET;
    const int creative_place = game->game_mode == GAME_MODE_CREATIVE;
    /* Snow stacking: snow onto snow thickens the hit cell instead of filling
       the cell above. Capped at 7; a full cell falls through to a fresh layer
       on top. */
    if (game->selected_block == BLOCK_SNOW_LAYER &&
        game_block(game, hx, hy, hz) == BLOCK_SNOW_LAYER) {
        uint8_t hit_meta = 0;
        if (world_get_meta(game->world, hx, hy, hz, &hit_meta) !=
            WORLD_ACCESS_OK)
            hit_meta = 0;
        if ((hit_meta & SHAPE_META_SNOW_MASK) < 7) {
            if (!creative_place && game->inventory[BLOCK_SNOW_LAYER] == 0)
                return INTERACT_NO_STOCK;
            const uint8_t next =
                (uint8_t)((hit_meta & (uint8_t)~SHAPE_META_SNOW_MASK) |
                          (((hit_meta & SHAPE_META_SNOW_MASK) + 1u) &
                           SHAPE_META_SNOW_MASK));
            if (game_set_meta(game, hx, hy, hz, next) != WORLD_ACCESS_OK)
                return INTERACT_REFUSED;
            if (!creative_place && game->inventory[game->selected_block] > 0)
                game->inventory[game->selected_block]--;
            game->held_swing = 1.0f;
            game->changed_blocks++;
            mark_persistent_change(game);
            return INTERACT_OK;
        }
    }
    const float feet = game->y - PLAYER_EYE_HEIGHT;
    const float head = feet + PLAYER_HEIGHT;
    const int overlaps_player = game->x + PLAYER_RADIUS > (float)lx &&
                                game->x - PLAYER_RADIUS < (float)(lx + 1) &&
                                game->z + PLAYER_RADIUS > (float)lz &&
                                game->z - PLAYER_RADIUS < (float)(lz + 1) &&
                                head > (float)ly && feet < (float)(ly + 1);
    if (overlaps_player) return INTERACT_BLOCKED;
    if (!game_block_is_placeable(game->selected_block))
        return INTERACT_REFUSED;
    if (!creative_place && game->inventory[game->selected_block] == 0)
        return INTERACT_NO_STOCK;
    if (game_block_is_solid(game_block(game, lx, ly, lz)))
        return INTERACT_REFUSED;
    if (lx < 0 || lx >= WORLD_WIDTH || ly < 1 || ly >= WORLD_HEIGHT - 1 ||
        lz < 0 || lz >= WORLD_DEPTH)
        return INTERACT_REFUSED;
    /* UNLOADED must reject placement: outside bounds already filtered. */
    const uint8_t meta = placement_meta_for(game, hx, hy, hz, lx, ly, lz);
    if (game_set_block(game, lx, ly, lz, game->selected_block) !=
        WORLD_ACCESS_OK)
        return INTERACT_REFUSED;
    (void)game_set_meta(game, lx, ly, lz, meta);
    /* A door is two cells tall: the upper half is the same block with the upper
       bit set, so the panel spans both and the doorway is a body high. It goes
       in only when there is room — a door with a block above stays one cell,
       which is exactly what it was before this existed. */
    if (shape_kind(game->selected_block) == SHAPE_KIND_DOOR &&
        ly + 1 < WORLD_HEIGHT && game_block(game, lx, ly + 1, lz) == BLOCK_AIR) {
        if (game_set_block(game, lx, ly + 1, lz, game->selected_block) ==
            WORLD_ACCESS_OK)
            (void)game_set_meta(game, lx, ly + 1, lz,
                                (uint8_t)(meta | SHAPE_META_DOOR_UPPER));
    }
    /* Creative has unlimited blocks; survival consumes one from the stack. */
    if (!creative_place && game->inventory[game->selected_block] > 0)
        game->inventory[game->selected_block]--;
    game->held_swing = 1.0f;   /* view-model pulse */
    game->changed_blocks++;
    mark_persistent_change(game);
    return INTERACT_OK;
}

/* ------------------------------------------------------------------------- */
/* Pause menu                                                                */
/* ------------------------------------------------------------------------- */

static void settings_changed(Game *game) { (void)game_save_settings(game); }

static uint32_t fresh_seed(void) {
    const time_t seconds = time(NULL);
    return hash_u32((uint32_t)seconds) ^ hash_u32((uint32_t)(seconds >> 7));
}

static void menu_activate(Game *game) {
    switch (game->menu_index) {
        case MENU_RESUME:
            game->paused = 0;
            break;
        case MENU_SAVE:
            game_notify(game, game_save(game) ? STATUS_SAVED : STATUS_SAVE_FAILED);
            break;
        case MENU_LOAD:
            game_notify(game, game_load(game) ? STATUS_LOADED : STATUS_LOAD_FAILED);
            break;
        case MENU_NEW_WORLD:
            if (!game->menu_confirm) {
                game->menu_confirm = 1;
                return;
            }
            game->menu_confirm = 0;
            game_notify(game, game_new_world(game, fresh_seed()) ? STATUS_NEW_WORLD
                                                                 : STATUS_NO_WORLD);
            break;
        case MENU_INVERT_Y:
            game->settings.invert_pitch = !game->settings.invert_pitch;
            settings_changed(game);
            break;
        case MENU_INVERT_X:
            game->settings.invert_x = !game->settings.invert_x;
            settings_changed(game);
            break;
        case MENU_SENSITIVITY:
            game->settings.sensitivity =
                (uint8_t)((game->settings.sensitivity + 1) % SENS_COUNT);
            settings_changed(game);
            break;
        case MENU_RENDER_SIZE:
            game->settings.render_size =
                (uint8_t)((game->settings.render_size + 1) % RENDER_SIZE_COUNT);
            settings_changed(game);
            break;
        case MENU_FPS_LIMIT:
            game->settings.fps_limit =
                (uint8_t)((game->settings.fps_limit + 1) % FPS_LIMIT_COUNT);
            settings_changed(game);
            break;
        case MENU_RENDER_DIST:
            game->settings.render_dist =
                (uint8_t)((game->settings.render_dist + 1) % RENDER_DIST_COUNT);
            settings_changed(game);
            break;
        case MENU_LIGHTING:
            game->settings.lighting = !game->settings.lighting;
            game_apply_lighting(game);
            settings_changed(game);
            break;
        case MENU_GAME_MODE:
            game_set_game_mode(game, (uint8_t)((game->game_mode + 1) %
                                               GAME_MODE_COUNT));
            break;
        case MENU_PERF_OVERLAY:
            /* Runtime only: the counters describe this session, not the world,
               so they are deliberately not written to the settings file. */
            game->perf_overlay = !game->perf_overlay;
            game->perf_accum_seconds = 0.0f;
            game->perf_accum_frames = 0;
            game->perf_stall_frames = 0;
            break;
        case MENU_QUIT:
            if (!game->menu_confirm) {
                game->menu_confirm = 1;
                return;
            }
            game->exit_requested = 1;
            break;
        default:
            break;
    }
    game->menu_confirm = 0;
}

static void menu_update(Game *game, uint32_t pressed) {
    if (pressed & INPUT_FORWARD) {
        game->menu_index = (uint8_t)((game->menu_index + MENU_COUNT - 1) % MENU_COUNT);
        game->menu_confirm = 0;
    }
    if (pressed & INPUT_BACK) {
        game->menu_index = (uint8_t)((game->menu_index + 1) % MENU_COUNT);
        game->menu_confirm = 0;
    }
    if (pressed & (INPUT_MENU_CONFIRM | INPUT_JUMP | INPUT_PLACE))
        menu_activate(game);
    /* Y remains a direct shortcut for the vertical camera axis. */
    if (pressed & INPUT_TOGGLE_INVERT) {
        game->settings.invert_pitch = !game->settings.invert_pitch;
        settings_changed(game);
    }
    if (pressed & INPUT_MENU_CANCEL) {
        if (game->menu_confirm) game->menu_confirm = 0;
        else game->paused = 0;
    }
}

/* ------------------------------------------------------------------------- */
/* Startup menu                                                              */
/* ------------------------------------------------------------------------- */

/* Applies one settings row from the startup menu (row 0 is BACK). */
static void main_menu_settings_activate(Game *game, int index) {
    const int slot = index - 1;
    if (slot < 0 || slot >= MAIN_SETTINGS_ITEM_COUNT) {
        game->main_menu_settings = 0;
        game->main_menu_index = MAIN_SETTINGS;
        return;
    }
    switch (MAIN_SETTINGS_ITEMS[slot]) {
        case MENU_INVERT_Y:
            game->settings.invert_pitch = !game->settings.invert_pitch;
            break;
        case MENU_INVERT_X:
            game->settings.invert_x = !game->settings.invert_x;
            break;
        case MENU_SENSITIVITY:
            game->settings.sensitivity =
                (uint8_t)((game->settings.sensitivity + 1) % SENS_COUNT);
            break;
        case MENU_RENDER_SIZE:
            game->settings.render_size =
                (uint8_t)((game->settings.render_size + 1) % RENDER_SIZE_COUNT);
            break;
        case MENU_FPS_LIMIT:
            game->settings.fps_limit =
                (uint8_t)((game->settings.fps_limit + 1) % FPS_LIMIT_COUNT);
            break;
        case MENU_RENDER_DIST:
            game->settings.render_dist =
                (uint8_t)((game->settings.render_dist + 1) % RENDER_DIST_COUNT);
            break;
        case MENU_LIGHTING:
            game->settings.lighting = !game->settings.lighting;
            game_apply_lighting(game);
            break;
        default:
            break;
    }
    settings_changed(game);
}

static void main_menu_activate(Game *game) {
    if (game->main_menu_settings) {
        main_menu_settings_activate(game, game->main_menu_index);
        return;
    }
    switch (game->main_menu_index) {
        case MAIN_CONTINUE:
            if (!game->main_menu_has_save) {
                game_notify(game, STATUS_NO_WORLD);
                return;
            }
            if (!game_load(game)) {
                game_notify(game, STATUS_LOAD_FAILED);
                game->main_menu_has_save = 0;
                return;
            }
            game->main_menu = 0;   /* stream the window from the frame loop */
            break;
        case MAIN_NEW_WORLD:
            if (!game_new_world(game, fresh_seed())) {
                game_notify(game, STATUS_NO_WORLD);
                return;
            }
            game->main_menu = 0;
            break;
        case MAIN_GAME_MODE:
            game_set_game_mode(game, (uint8_t)((game->game_mode + 1) %
                                               GAME_MODE_COUNT));
            break;
        case MAIN_SETTINGS:
            game->main_menu_settings = 1;
            game->main_menu_index = 0;
            break;
        case MAIN_QUIT:
            game->exit_requested = 1;
            break;
        default:
            break;
    }
}

static void main_menu_update(Game *game, uint32_t pressed) {
    const int count = game->main_menu_settings ? MAIN_SETTINGS_ITEM_COUNT + 1
                                               : MAIN_COUNT;
    if (pressed & INPUT_FORWARD)
        game->main_menu_index =
            (uint8_t)((game->main_menu_index + count - 1) % count);
    if (pressed & INPUT_BACK)
        game->main_menu_index = (uint8_t)((game->main_menu_index + 1) % count);
    if (pressed & (INPUT_MENU_CONFIRM | INPUT_JUMP | INPUT_PLACE))
        main_menu_activate(game);
    if ((pressed & INPUT_MENU_CANCEL) && game->main_menu_settings) {
        game->main_menu_settings = 0;
        game->main_menu_index = MAIN_SETTINGS;
    }
}

static uint32_t navigation_repeat(Game *game, uint32_t held, uint32_t pressed,
                                  float dt) {
    const uint32_t directions = INPUT_FORWARD | INPUT_BACK |
                                INPUT_STRAFE_LEFT | INPUT_STRAFE_RIGHT;
    const uint32_t edges = pressed & directions;
    if (edges) {
        game->nav_repeat_timer = 0.32f;
        return edges;
    }
    const uint32_t active = held & directions;
    if (!active) {
        game->nav_repeat_timer = -1.0f;
        return 0;
    }
    if (game->nav_repeat_timer < 0.0f) {
        game->nav_repeat_timer = 0.32f;
        return 0;
    }
    game->nav_repeat_timer -= dt;
    if (game->nav_repeat_timer > 0.0f) return 0;
    game->nav_repeat_timer = 0.12f;
    if (active & INPUT_FORWARD) return INPUT_FORWARD;
    if (active & INPUT_BACK) return INPUT_BACK;
    if (active & INPUT_STRAFE_LEFT) return INPUT_STRAFE_LEFT;
    return INPUT_STRAFE_RIGHT;
}

void game_hotbar_reset_default(Game *game) {
    if (!game) return;
    int slots = MINENANO_HOTBAR_SLOTS;
    if (slots > 9) slots = 9;
    for (int i = 0; i < slots; ++i) game->hotbar[i] = MINENANO_HOTBAR[i];
    for (int i = slots; i < 9; ++i) game->hotbar[i] = BLOCK_DIRT;
    /* Focus starts where a fresh spawn's selection is. */
    game->hotbar_index = 0;
    for (int i = 0; i < 9; ++i) {
        if (game->hotbar[i] == BLOCK_DIRT) {
            game->hotbar_index = (uint8_t)i;
            break;
        }
    }
}

int game_hotbar_assign(Game *game, int slot, uint8_t block) {
    if (!game || slot < 0 || slot >= 9 || block >= BLOCK_COUNT) return 0;
    if (game->game_mode != GAME_MODE_CREATIVE &&
        game->inventory[block] == 0)
        return 0;
    game->hotbar[slot] = block;
    game->hotbar_index = (uint8_t)slot;
    game->selected_block = block;
    return 1;
}

void game_hotbar_cycle(Game *game, int direction) {
    if (!game) return;
    int index = game->hotbar_index < 9 ? game->hotbar_index : 0;
    int in_hotbar = 0;
    for (int i = 0; i < 9; ++i) {
        if (game->hotbar[i] == game->selected_block) {
            index = i;
            in_hotbar = 1;
            break;
        }
    }
    /* The focused slot temporarily shows an inventory selection that is not
       one of the nine shortcuts. Continue cycling from that visible slot. */
    if (!in_hotbar) index = direction > 0 ? 9 - 1 : 0;
    const int creative = game->game_mode == GAME_MODE_CREATIVE;
    for (int attempt = 0; attempt < 9; ++attempt) {
        index = (index + direction + 9) % 9;
        if (creative || game->inventory[game->hotbar[index]] > 0) break;
    }
    game->hotbar_index = (uint8_t)index;
    game->selected_block = game->hotbar[index];
}

static void inventory_move_selection(Game *game, int delta) {
    int index = 0;
    for (int i = 0; i < MINENANO_BLOCK_COUNT; ++i) {
        if (MINENANO_BLOCK_LIST[i] == game->selected_block) {
            index = i;
            break;
        }
    }
    const int direction = delta < 0 ? -1 : 1;
    /* Creative can reach every catalog entry; survival only stocked blocks. */
    const int creative = game->game_mode == GAME_MODE_CREATIVE;
    index = (index + delta + MINENANO_BLOCK_COUNT) % MINENANO_BLOCK_COUNT;
    for (int attempt = 0; attempt < MINENANO_BLOCK_COUNT; ++attempt) {
        const uint8_t candidate = MINENANO_BLOCK_LIST[index];
        /* Wrapping past the old position must not select the same stocked
           block before reaching another item later in the list. */
        if (candidate != game->selected_block &&
            (creative || game->inventory[candidate] > 0)) {
            game->selected_block = candidate;
            return;
        }
        index = (index + direction + MINENANO_BLOCK_COUNT) % MINENANO_BLOCK_COUNT;
    }
}

static void inventory_ensure_selection(Game *game) {
    if (game->game_mode == GAME_MODE_CREATIVE) return;   /* any block is fine */
    if (game->inventory[game->selected_block] > 0) return;
    for (int i = 0; i < MINENANO_BLOCK_COUNT; ++i) {
        const uint8_t candidate = MINENANO_BLOCK_LIST[i];
        if (game->inventory[candidate] > 0) {
            game->selected_block = candidate;
            return;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Frame update                                                              */
/* ------------------------------------------------------------------------- */

/* Ages the transient on-screen timers and re-arms the held-item name popup.
   Runs on every update, menus included, so a toast or label cannot stall open
   while a screen owns the frame. */
static void game_update_frame_timers(Game *game, float dt) {
    if (game->status_timer > 0.0f) {
        game->status_timer -= dt;
        if (game->status_timer <= 0.0f) game->status_message = STATUS_NONE;
    }
    if (game->break_cooldown > 0.0f) game->break_cooldown -= dt;
    if (game->place_cooldown > 0.0f) game->place_cooldown -= dt;
    /* Beta item-name popup: any selection change re-arms a short label window. */
    if (game->selected_block != game->label_block) {
        game->label_block = game->selected_block;
        game->label_timer = 2.5f;
    } else if (game->label_timer > 0.0f) {
        game->label_timer -= dt;
    }
}

/* Beta weather (visual only): clear spells and rain/snow spells picked by
   hash, never RNG, so every harness replays them bit for bit. The type comes
   from the player's own column biome: deserts stay dry, cold highlands snow,
   everything else gets rain. Play frames only (callers returned earlier for
   menus/pause/streaming drains), so drains can never diverge on it. */
static void game_update_weather(Game *game, float dt) {
    game->weather_timer -= dt;
    if (game->weather_timer > 0.0f) return;
    const uint32_t epoch = (uint32_t)(game->anim_time / 300.0f);
    uint32_t wh = game->seed + epoch * 0x9e3779b9u + 0x51ed2701u;
    wh ^= wh >> 16;
    wh *= 0x7feb352du;
    wh ^= wh >> 15;
    if (game->weather == WEATHER_CLEAR) {
        const int bx = minenano_floorf(game->x);
        const int bz = minenano_floorf(game->z);
        uint8_t biome = BIOME_PLAINS;
        if (bx >= 0 && bx < WORLD_WIDTH && bz >= 0 && bz < WORLD_DEPTH)
            biome = worldgen_biome_at(game->seed,
                                      MINENANO_WORLDGEN_VERSION, bx, bz);
        if (biome != BIOME_DESERT && (wh % 100u) < 35u) {
            game->weather =
                (biome == BIOME_TAIGA || biome == BIOME_TUNDRA ||
                 biome == BIOME_ICE_PLAINS || biome == BIOME_MOUNTAINS)
                    ? WEATHER_SNOW
                    : WEATHER_RAIN;
            game->weather_timer = 45.0f + (float)(wh % 80u);
        } else {
            game->weather_timer = 60.0f + (float)(wh % 120u);
        }
    } else {
        game->weather = WEATHER_CLEAR;
        game->weather_timer = 90.0f + (float)(wh % 150u);
    }
}

/* Re-centres the streaming window toward the movement direction before the
   player reaches an unloaded column. The window only re-centers once the
   player leaves the inner 3x3, so edits and arena fixtures never churn
   resident chunks. */
static void game_update_prefetch_window(Game *game, uint32_t held) {
    if (!game->world) return;
    const int pcx = minenano_floorf(game->x) >> 4;
    const int pcz = minenano_floorf(game->z) >> 4;
    int wx = 0, wz = 0;
    world_window_origin(game->world, &wx, &wz);
    const int inner_min_x = wx + 1, inner_max_x = wx + WORLD_CACHE_SIDE - 2;
    const int inner_min_z = wz + 1, inner_max_z = wz + WORLD_CACHE_SIDE - 2;
    if (pcx < inner_min_x || pcx > inner_max_x || pcz < inner_min_z ||
        pcz > inner_max_z) {
        int lead_x = pcx, lead_z = pcz;
        if (held & INPUT_FORWARD) {
            lead_x += (int)(sinf(game->yaw) * 1.9f);
            lead_z += (int)(cosf(game->yaw) * 1.9f);
        } else if (held & INPUT_BACK) {
            lead_x -= (int)(sinf(game->yaw) * 1.9f);
            lead_z -= (int)(cosf(game->yaw) * 1.9f);
        }
        if (held & INPUT_STRAFE_LEFT) --lead_x;
        if (held & INPUT_STRAFE_RIGHT) ++lead_x;
        world_request_window(game->world, lead_x, lead_z);
    }
}

/* Camera rotation from the look input, clamped to the pitch range. */
static void game_update_camera(Game *game, uint32_t held, float dt) {
    const float speed_scale = game_sensitivity_scale(game->settings.sensitivity);
    const float yaw_sign = game->settings.invert_x ? -1.0f : 1.0f;
    const float pitch_sign = game->settings.invert_pitch ? -1.0f : 1.0f;
    if (held & INPUT_LOOK_LEFT) game->yaw -= 1.8f * speed_scale * dt * yaw_sign;
    if (held & INPUT_LOOK_RIGHT) game->yaw += 1.8f * speed_scale * dt * yaw_sign;
    if (held & INPUT_LOOK_UP) game->pitch += 1.2f * speed_scale * dt * pitch_sign;
    if (held & INPUT_LOOK_DOWN) game->pitch -= 1.2f * speed_scale * dt * pitch_sign;
    if (game->pitch > MAX_PITCH) game->pitch = MAX_PITCH;
    if (game->pitch < -MAX_PITCH) game->pitch = -MAX_PITCH;
}

/* Water state detection at feet, waist and eye level. */
static void game_update_water_state(Game *game) {
    const float feet_y = game->y - PLAYER_EYE_HEIGHT;
    const uint8_t feet_block = game_block(game, minenano_floorf(game->x),
                                          minenano_floorf(feet_y + 0.1f),
                                          minenano_floorf(game->z));
    const uint8_t waist_block = game_block(game, minenano_floorf(game->x),
                                           minenano_floorf(feet_y + 0.8f),
                                           minenano_floorf(game->z));
    const uint8_t eye_block = game_block(game, minenano_floorf(game->x),
                                         minenano_floorf(game->y),
                                         minenano_floorf(game->z));
    game->in_water = (feet_block == BLOCK_WATER ||
                      feet_block == BLOCK_FLOWING_WATER ||
                      waist_block == BLOCK_WATER ||
                      waist_block == BLOCK_FLOWING_WATER);
    game->head_in_water = (eye_block == BLOCK_WATER ||
                           eye_block == BLOCK_FLOWING_WATER);
}

/* Horizontal movement with collision-aware step-up / ledge descent, plus the
   first-person bob phase. Raises game->moving while translation input is
   live, which is what pauses the distant LOD fill (see game_load_progress):
   the fill cannot keep up with a walking player on this hardware, so motion
   frames skip it and it resumes when the player stops. */
static void game_update_movement(Game *game, uint32_t held, float dt) {
    float forward = 0.0f, side = 0.0f;
    if (held & INPUT_FORWARD) forward += 1.0f;
    if (held & INPUT_BACK) forward -= 1.0f;
    if (held & INPUT_STRAFE_LEFT) side -= 1.0f;
    if (held & INPUT_STRAFE_RIGHT) side += 1.0f;
    if (forward != 0.0f || side != 0.0f) game->moving = 1;
    /* The loaded boundary is solid: hold horizontal motion while the lead
       column streams so a pending window can never be walked through. */
    if (game->world && (forward != 0.0f || side != 0.0f)) {
        const int lead_x =
            minenano_floorf(game->x + sinf(game->yaw) * forward * 1.6f +
                            cosf(game->yaw) * side * 1.6f) >>
            4;
        const int lead_z =
            minenano_floorf(game->z + cosf(game->yaw) * forward * 1.6f -
                            sinf(game->yaw) * side * 1.6f) >>
            4;
        if (!world_chunk_is_ready(game->world, lead_x, lead_z)) {
            forward = 0.0f;
            side = 0.0f;
            game->loading_window = 1;
        } else {
            game->loading_window = 0;
        }
    } else if (game->world) {
        game->loading_window = 0;
    }
    if (forward != 0.0f || side != 0.0f) {
        const float magnitude = sqrtf(forward * forward + side * side);
        if (magnitude > 1.0f) {
            forward /= magnitude;
            side /= magnitude;
        }
        float base_speed = (held & INPUT_SPRINT) ? 5.2f : 3.2f;
        if (game->in_water) base_speed *= 0.62f;
        const float speed = base_speed * dt;
        const float dx = (sinf(game->yaw) * forward + cosf(game->yaw) * side) * speed;
        const float dz = (cosf(game->yaw) * forward - sinf(game->yaw) * side) * speed;
        const float nx = game->x + dx, nz = game->z + dz;
        const float current_feet_y = game->y - PLAYER_EYE_HEIGHT;

        /* Test X movement */
        if (game->grounded) {
            const float cur_floor = player_support_surface(game, game->x, game->z, current_feet_y);
            const float lead_x = nx + (dx > 0.0f ? PLAYER_RADIUS : -PLAYER_RADIUS);
            const float ahead_floor = ground_surface_at(game, lead_x, game->z, current_feet_y + 1.2f);
            const float step_up_diff = ahead_floor - cur_floor;

            if (clear_player_at(game, nx, game->z, current_feet_y)) {
                game->x = nx;
                const float new_floor = player_support_surface(game, nx, game->z, current_feet_y);
                if (new_floor >= cur_floor - 0.05f) {
                    game->y = new_floor + PLAYER_EYE_HEIGHT;
                } else if (new_floor >= cur_floor - 1.05f &&
                           clear_player_at(game, nx, game->z, new_floor)) {
                    game->y = new_floor + PLAYER_EYE_HEIGHT;
                } else {
                    game->grounded = 0; /* Stepped off ledge / cliff */
                }
            } else if (step_up_diff > 0.05f && step_up_diff <= 1.05f &&
                       clear_player_at(game, nx, game->z, ahead_floor)) {
                game->x = nx;
                game->y = ahead_floor + PLAYER_EYE_HEIGHT;
            }
        } else if (clear_player_at(game, nx, game->z, current_feet_y)) {
            game->x = nx;
        }

        /* Test Z movement */
        const float updated_feet_y = game->y - PLAYER_EYE_HEIGHT;
        if (game->grounded) {
            const float cur_floor = player_support_surface(game, game->x, game->z, updated_feet_y);
            const float lead_z = nz + (dz > 0.0f ? PLAYER_RADIUS : -PLAYER_RADIUS);
            const float ahead_floor = ground_surface_at(game, game->x, lead_z, updated_feet_y + 1.2f);
            const float step_up_diff = ahead_floor - cur_floor;

            if (clear_player_at(game, game->x, nz, updated_feet_y)) {
                game->z = nz;
                const float new_floor = player_support_surface(game, game->x, nz, updated_feet_y);
                if (new_floor >= cur_floor - 0.05f) {
                    game->y = new_floor + PLAYER_EYE_HEIGHT;
                } else if (new_floor >= cur_floor - 1.05f &&
                           clear_player_at(game, game->x, nz, new_floor)) {
                    game->y = new_floor + PLAYER_EYE_HEIGHT;
                } else {
                    game->grounded = 0; /* Stepped off ledge / cliff */
                }
            } else if (step_up_diff > 0.05f && step_up_diff <= 1.05f &&
                       clear_player_at(game, game->x, nz, ahead_floor)) {
                game->z = nz;
                game->y = ahead_floor + PLAYER_EYE_HEIGHT;
            }
        } else if (clear_player_at(game, game->x, nz, updated_feet_y)) {
            game->z = nz;
        }
    }

    /* View-model bob: the phase only advances while actually walking on the
       ground, so the hand is still while standing, falling or swimming. */
    if (game->grounded && (forward != 0.0f || side != 0.0f))
        game->walk_phase += (game->in_water ? 6.0f : 9.5f) * dt;
    if (game->walk_phase > 6.2831853f) game->walk_phase -= 6.2831853f;
}

/* Jump impulse and gravity integration, with the ceiling and floor contacts. */
static void game_update_jump_gravity(Game *game, uint32_t pressed, float dt) {
    if ((pressed & INPUT_JUMP) && (game->grounded || game->in_water)) {
        game->vertical_velocity = game->in_water ? 3.0f : 5.6f;
        game->grounded = 0;
    }
    if (!game->grounded) {
        const float next_y = game->y + game->vertical_velocity * dt;
        if (game->vertical_velocity > 0.0f &&
            !clear_player_at(game, game->x, game->z, next_y - PLAYER_EYE_HEIGHT)) {
            game->vertical_velocity = 0.0f; /* Hit ceiling */
        } else {
            game->y = next_y;
        }
        const float gravity = game->in_water ? 4.5f : 13.0f;
        game->vertical_velocity -= gravity * dt;
        const float floor_feet = player_support_surface(game, game->x, game->z,
                                                         game->y - PLAYER_EYE_HEIGHT);
        const float floor_eye = floor_feet + PLAYER_EYE_HEIGHT;
        if (game->y <= floor_eye) {
            game->y = floor_eye;
            game->vertical_velocity = 0.0f;
            game->grounded = 1;
        }
    }
}

/* Targeted block detection for the highlight and all interaction. */
static void game_update_target(Game *game) {
    int hx, hy, hz, lx, ly, lz;
    if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) {
        game->target_x = (int16_t)hx;
        game->target_y = (int16_t)hy;
        game->target_z = (int16_t)hz;
    } else {
        game->target_x = -1;
        game->target_y = -1;
        game->target_z = -1;
    }
}

/* Progressive mining, placement, hotbar cycling and the first-person swing. */
static void game_update_actions(Game *game, uint32_t held, uint32_t pressed,
                                float dt) {
    /* Progressive mining: hold to accumulate hardness-based progress. An
       instant block still uses the short auto-repeat so soft plants feel
       snappy without deleting a whole tree in one held press. */
    const uint32_t action_bits = held | pressed;
    /* A block this tool cannot remove at all gets one sentence on the press:
       a 15-second hold that changes nothing must not be a mystery. Said once
       per press, not on every frame of the hold. */
    if ((pressed & INPUT_BREAK) && game->target_x >= 0 &&
        !break_will_remove(game, game_block(game, game->target_x,
                                            game->target_y, game->target_z)))
        game_notify(game, STATUS_NEEDS_PICKAXE);
    if (action_bits & INPUT_BREAK) {
        const int has_target = game->target_x >= 0;
        if (!has_target) {
            game->mining_progress = 0.0f;
            game->mining_x = game->mining_y = game->mining_z = -1;
            game->mining_block = BLOCK_AIR;
        } else {
            const uint8_t target_block =
                game_block(game, game->target_x, game->target_y, game->target_z);
            if (game->mining_x != game->target_x ||
                game->mining_y != game->target_y ||
                game->mining_z != game->target_z ||
                game->mining_block != target_block) {
                game->mining_x = game->target_x;
                game->mining_y = game->target_y;
                game->mining_z = game->target_z;
                game->mining_block = target_block;
                game->mining_progress = 0.0f;
                game->mining_particle_timer = 0.0f;
            }
            const float seconds = game_mining_seconds(game, target_block);
            if (seconds == 0.0f) {
                if (game->break_cooldown <= 0.0f) {
                    break_target(game);
                    game->break_cooldown = BREAK_REPEAT;
                    game->mining_progress = 0.0f;
                    game->mining_x = game->mining_y = game->mining_z = -1;
                    game->mining_block = BLOCK_AIR;
                }
            } else if (seconds > 0.0f) {
                game->mining_progress += dt / seconds;
                /* One flake per interval from the targeted cell, so the block
                   is visibly being worked before the crack overlay is dense. */
                game->mining_particle_timer -= dt;
                if (game->mining_particle_timer <= 0.0f) {
                    emit_break_particles(game, target_block, game->target_x,
                                         game->target_y, game->target_z, 1);
                    game->mining_particle_timer = MINING_PARTICLE_INTERVAL;
                }
                if (game->mining_progress >= 1.0f) {
                    break_target(game);
                    game->mining_progress = 0.0f;
                    game->mining_x = game->mining_y = game->mining_z = -1;
                    game->mining_block = BLOCK_AIR;
                }
            } else {
                game->mining_progress = 0.0f;
            }
        }
    } else {
        game->mining_progress = 0.0f;
        game->mining_x = game->mining_y = game->mining_z = -1;
        game->mining_block = BLOCK_AIR;
        game->mining_particle_timer = 0.0f;
    }
    if ((action_bits & INPUT_PLACE) && game->place_cooldown <= 0.0f) {
        const InteractResult placed = place_target(game);
        /* Announce a refusal once per press: the held button repeats every
           0.22 s and must not repeat the same sentence on the panel. */
        if (placed != INTERACT_OK && (pressed & INPUT_PLACE))
            game_notify(game, placement_status(placed));
        game->place_cooldown = PLACE_REPEAT;
    }
    if (pressed & INPUT_HOTBAR_NEXT) game_hotbar_cycle(game, 1);
    if (pressed & INPUT_HOTBAR_PREV) game_hotbar_cycle(game, -1);

    /* First-person swing: a sawtooth while the mine button is held on a
       target, one pulse per placement (set in place_target), and an ease back
       to rest otherwise. Cosmetic only — never saved or serialized. */
    if ((action_bits & INPUT_BREAK) && game->target_x >= 0) {
        game->held_swing += dt * 5.5f;
        if (game->held_swing >= 1.0f) game->held_swing -= 1.0f;
    } else if (game->held_swing > 0.0f) {
        game->held_swing -= dt * 4.5f;
        if (game->held_swing < 0.0f) game->held_swing = 0.0f;
    }
}

/* The inventory screen. Returns 1 while it owns the frame. */
static int game_update_inventory_input(Game *game, uint32_t held,
                                       uint32_t pressed, float dt) {
    if (!game->inventory_open) return 0;
    const uint32_t nav_pressed =
        pressed | navigation_repeat(game, held, pressed, dt);
    if (nav_pressed & (INPUT_INVENTORY | INPUT_MENU_CANCEL)) {
        game->inventory_open = 0;
        game->nav_repeat_timer = -1.0f;
        return 1;
    }
    /* SELECT walks the three panes. It used to be the crafting key, which
       meant one button both summoned a screen and acted inside it; now the
       screen has panes and the button that used to summon crafting is the
       one that moves between them. */
    if (pressed & INPUT_CRAFT) {
        game->inventory_tab =
            (uint8_t)((game->inventory_tab + 1) % INVENTORY_TAB_COUNT);
        game->nav_repeat_timer = -1.0f;
        return 1;
    }
    if (game->inventory_tab == INVENTORY_TAB_CRAFT) {
        /* The recipe list owns up/down, and left/right jumps a page: the
           catalog is past thirty entries and walking it one at a time on a
           240x240 panel is not navigation, it is a chore. */
        if (nav_pressed & INPUT_FORWARD)
            game->crafting_selection =
                (uint8_t)((game->crafting_selection +
                           MINENANO_CRAFT_RECIPE_COUNT - 1) %
                          MINENANO_CRAFT_RECIPE_COUNT);
        else if (nav_pressed & INPUT_BACK)
            game->crafting_selection =
                (uint8_t)((game->crafting_selection + 1) %
                          MINENANO_CRAFT_RECIPE_COUNT);
        else if (nav_pressed & INPUT_STRAFE_LEFT)
            game->crafting_selection =
                (uint8_t)((game->crafting_selection +
                           MINENANO_CRAFT_RECIPE_COUNT - CRAFT_PAGE_STEP) %
                          MINENANO_CRAFT_RECIPE_COUNT);
        else if (nav_pressed & INPUT_STRAFE_RIGHT)
            game->crafting_selection =
                (uint8_t)((game->crafting_selection + CRAFT_PAGE_STEP) %
                          MINENANO_CRAFT_RECIPE_COUNT);
        if (pressed & INPUT_MENU_CONFIRM)
            game_notify(game,
                        game_craft_recipe(game, game->crafting_selection)
                            ? STATUS_CRAFTED
                            : STATUS_NEED_MATERIALS);
        return 1;
    }
    if (nav_pressed & INPUT_FORWARD) inventory_move_selection(game, -8);
    else if (nav_pressed & INPUT_BACK) inventory_move_selection(game, 8);
    /* Plain left/right keeps the legacy catalog step (±1, the playtest
       walks the whole list this way). L-held arrows arrive as HOTBAR
       bits (mirroring play, where L+arrows cycle the bar) and walk the
       nine hotbar slots WITHOUT skipping empties: the focus is the
       assignment target, so an empty slot must be reachable to be
       filled. The selection follows onto stocked slots (always in
       creative); A pins the catalog cursor's block into the focused
       slot, Minecraft-style assignment without a mouse. HOTBAR bits
       are checked first because a held-L press raises both. */
    else if (nav_pressed & INPUT_HOTBAR_PREV) {
        game->hotbar_index = (uint8_t)((game->hotbar_index + 9 - 1) % 9);
        if (game->game_mode == GAME_MODE_CREATIVE ||
            game->inventory[game->hotbar[game->hotbar_index]] > 0)
            game->selected_block = game->hotbar[game->hotbar_index];
    } else if (nav_pressed & INPUT_HOTBAR_NEXT) {
        game->hotbar_index = (uint8_t)((game->hotbar_index + 1) % 9);
        if (game->game_mode == GAME_MODE_CREATIVE ||
            game->inventory[game->hotbar[game->hotbar_index]] > 0)
            game->selected_block = game->hotbar[game->hotbar_index];
    } else if (nav_pressed & INPUT_STRAFE_LEFT)
        inventory_move_selection(game, -1);
    else if (nav_pressed & INPUT_STRAFE_RIGHT)
        inventory_move_selection(game, 1);
    if (pressed & INPUT_MENU_CONFIRM) {
        if (!game_hotbar_assign(game, game->hotbar_index,
                                game->selected_block))
            game_notify(game, STATUS_NO_BLOCKS_LEFT);
    }
    return 1;
}

/* The furnace screen. Returns 1 while it owns the frame. */
static int game_update_furnace_input(Game *game, uint32_t held,
                                     uint32_t pressed, float dt) {
    if (!game->furnace_open) return 0;
    const uint32_t nav_pressed =
        pressed | navigation_repeat(game, held, pressed, dt);
    if (nav_pressed & INPUT_MENU_CANCEL) {
        game->furnace_open = 0;
        game->nav_repeat_timer = -1.0f;
        return 1;
    }
    if (nav_pressed & (INPUT_FORWARD | INPUT_BACK))
        game->furnace_selection = (uint8_t)((game->furnace_selection +
            ((nav_pressed & INPUT_BACK) ? 1 : 2)) % 3);
    if (nav_pressed & INPUT_MENU_CONFIRM) {
        int hx, hy, hz, lx, ly, lz;
        FurnaceEntity *f = NULL;
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz))
            f = furnace_at(game, hx, hy, hz, 0);
        if (f && furnace_transfer(game, f, game->furnace_selection)) {
            ++game->changed_blocks;
            mark_persistent_change(game);
        } else {
            game_notify(game, STATUS_NEED_MATERIALS);
        }
    }
    return 1;
}

/* The crafting-table screen. Returns 1 while it owns the frame. */
static int game_update_crafting_input(Game *game, uint32_t held,
                                      uint32_t pressed, float dt) {
    if (!game->crafting_open) return 0;
    const uint32_t nav_pressed =
        pressed | navigation_repeat(game, held, pressed, dt);
    if (nav_pressed & (INPUT_MENU_CANCEL | INPUT_CRAFT)) {
        game->crafting_open = 0;
        game->nav_repeat_timer = -1.0f;
        return 1;
    }
    if (nav_pressed & INPUT_FORWARD)
        game->crafting_selection = (uint8_t)((game->crafting_selection +
            MINENANO_CRAFT_RECIPE_COUNT - 1) % MINENANO_CRAFT_RECIPE_COUNT);
    else if (nav_pressed & INPUT_BACK)
        game->crafting_selection = (uint8_t)((game->crafting_selection + 1) %
                                              MINENANO_CRAFT_RECIPE_COUNT);
    /* The catalog passed thirty selectable recipes, which is far too many
       to walk one at a time on a 240x240 panel: left/right jumps a page. */
    else if (nav_pressed & INPUT_STRAFE_LEFT)
        game->crafting_selection = (uint8_t)((game->crafting_selection +
            MINENANO_CRAFT_RECIPE_COUNT - CRAFT_PAGE_STEP) %
            MINENANO_CRAFT_RECIPE_COUNT);
    else if (nav_pressed & INPUT_STRAFE_RIGHT)
        game->crafting_selection = (uint8_t)((game->crafting_selection +
            CRAFT_PAGE_STEP) % MINENANO_CRAFT_RECIPE_COUNT);
    if (pressed & INPUT_MENU_CONFIRM)
        game_notify(game, game_craft_recipe(game, game->crafting_selection)
                             ? STATUS_CRAFTED
                             : STATUS_NEED_MATERIALS);
    return 1;
}

void game_update(Game *game, uint32_t held, uint32_t pressed, float dt) {
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;

    game_update_frame_timers(game, dt);
    game->modifier_held = (held & INPUT_MODIFIER) != 0;
    /* Default to still every update: menus, pause, inventory and the frozen
       window all return early below, and still is what lets the distant fill
       run. The movement block sets it when translation input is live. */
    game->moving = 0;

    /* There is no calibration screen and no `Game` state for one. The runtime
       self-calibration module (src/game/calib.c) and its host self-test remain
       as harness code for re-measuring the device, but nothing in the game
       links or calls them, and the ARM sources leave calib.c out. Gameplay is
       never interrupted by an instrument; the only one the game exposes is the
       PERF overlay in the pause menu. */

    /* The startup menu owns all input until a world is chosen; the world
       simulation does not run behind it. The status toast above still ages. */
    if (game->main_menu) {
        main_menu_update(game, pressed);
        return;
    }

    if (pressed & INPUT_MENU) {
        game->inventory_open = 0;
        game->furnace_open = 0;
        game->crafting_open = 0;
        game->paused = !game->paused;
        game->menu_confirm = 0;
        game->nav_repeat_timer = -1.0f;
        return;
    }
    if (game->paused) {
        menu_update(game, pressed |
                    navigation_repeat(game, held, pressed, dt));
        return;
    }

    /* Freeze the simulation while the requested window is still streaming:
       unloaded cells read as bedrock, so running physics here would stand the
       player on nothing and could apply spurious fall damage. */
    if (!game->world_ready) return;

    game->day_phase += dt / DAY_CYCLE_SECONDS;
    if (game->day_phase >= 1.0f) game->day_phase -= 1.0f;
    /* Animation clock: play frames only (menus/pause/loading returned above). */
    game->anim_time += dt;
    /* Deferred batch every 3rd play frame with dt*3. furnace_tick accumulates
       dt*20 ticks through a while loop so a 3x step runs up to 3x smelt ticks;
       autosave_update is a linear countdown so 3x is exact; break particles are
       cosmetic Euler so 3x only coarsens the arc. Survival, item entities,
       movement and collision below stay per-frame. The batch runs when
       tick_div==0 BEFORE advancing, so the first play frame after a load runs
       it and the long-run average is ceil(n/3)*3*dt ~= n*dt (at most one batch
       fast, never one batch slow, which is what keeps the 100x0.1s furnace
       gate green). */
    if (game->tick_div == 0) {
        furnace_tick(game, dt * 3.0f);
        autosave_update(game, dt * 3.0f);
        /* Debris only ages during play: pause and inventory frames already
           returned above, matching the item-entity behavior. */
        break_particles_update(game, dt * 3.0f);
    }
    game->tick_div = (uint8_t)((game->tick_div + 1) % 3);
    survival_tick(game, dt);
    item_entities_update(game, dt);
    /* Torch/lava smoke: cosmetic, ~0.5 s cadence, bounded 7x5x7 scan. */
    game->smoke_timer -= dt;
    if (game->smoke_timer <= 0.0f) {
        game->smoke_timer = TORCH_SMOKE_INTERVAL;
        torch_smoke_update(game);
    }
    /* Beta weather (visual only): see game_update_weather. Runs on play
       frames only (menus, pause and streaming drains returned above), so
       drains can never diverge on it. */
    game_update_weather(game, dt);

    /* Prefetch the window toward the movement direction before the player
       reaches an unloaded column (see game_update_prefetch_window). */
    game_update_prefetch_window(game, held);

    /* Keep the distant LOD centred on the player. Cheap and idempotent: it
       only re-centres once the player leaves its inner window, so walking does
       not churn the horizon cache. The interior prune follows the world on
       its own (the cache is attached to it, see game_alloc), so no sync is
       needed here. */
    if (game->lod)
        lod_request_window(game->lod, minenano_floorf(game->x),
                           minenano_floorf(game->z));
    if (game->lod2)
        lod2_request_window(game->lod2, minenano_floorf(game->x),
                            minenano_floorf(game->z));

    if (game_update_inventory_input(game, held, pressed, dt)) return;
    if (game_update_furnace_input(game, held, pressed, dt)) return;
    if (game_update_crafting_input(game, held, pressed, dt)) return;
    if (pressed & INPUT_INVENTORY) {
        inventory_ensure_selection(game);
        game->inventory_open = 1;
        game->nav_repeat_timer = -1.0f;
        return;
    }
    if (pressed & INPUT_CRAFT) {
        int hx, hy, hz, lx, ly, lz;
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            game_block(game, hx, hy, hz) == BLOCK_CRAFTING_TABLE) {
            game->crafting_open = 1;
            game->crafting_selection = 0;
            game->nav_repeat_timer = -1.0f;
            return;
        }
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            (game_block(game, hx, hy, hz) == BLOCK_FURNACE ||
             game_block(game, hx, hy, hz) == BLOCK_LIT_FURNACE)) {
            if (furnace_at(game, hx, hy, hz, 1)) {
                game->furnace_open = 1;
                game->furnace_selection = 0;
                game->nav_repeat_timer = -1.0f;
            } else game_notify(game, STATUS_INVENTORY_FULL);
            return;
        }
        /* Not at a table and not at a furnace: Select opens the inventory on
           the recipe pane for browsing. It never auto-crafts: the old 2x2
           quick-craft fired from a button whose job is opening screens, which
           meant one press could both summon and spend materials. The recipe
           browser stays table-gated for crafting; L+Y still opens the
           inventory on its current pane. */
        inventory_ensure_selection(game);
        game->inventory_open = 1;
        game->inventory_tab = INVENTORY_TAB_CRAFT;
        game->nav_repeat_timer = -1.0f;
        return;
    }

    /* Camera rotation */
    game_update_camera(game, held, dt);

    /* Water state detection (see game_update_water_state). */
    game_update_water_state(game);

    /* Movement, collision and the view-model bob (see game_update_movement). */
    game_update_movement(game, held, dt);

    /* Jump and Gravity */
    game_update_jump_gravity(game, pressed, dt);

    /* Targeted block detection for highlight and interaction */
    game_update_target(game);

    /* Progressive mining, placement, hotbar cycling and the swing. */
    game_update_actions(game, held, pressed, dt);
}

int game_can_craft_recipe(const Game *game, uint8_t recipe_id) {
    if (!game || recipe_id >= MINENANO_CRAFT_RECIPE_COUNT) return 0;
    const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[recipe_id];
    if (recipe->output_kind == RECIPE_TOOL) {
        const uint8_t kind = TOOL_OUTPUT_KIND(recipe->output_id);
        const uint8_t tier = TOOL_OUTPUT_TIER(recipe->output_id);
        if (kind <= TOOL_NONE || kind >= TOOL_COUNT || tier > TIER_SHEARS)
            return 0;
        /* Refuse a tool the player already has at the same or better tier:
           there is one equipped slot, so re-making a worse copy of it would
           only throw the better one away. A different tool is always allowed
           and replaces what is equipped (see docs/LIMITATIONS.md). */
        if (game->tool_kind == kind && game->pickaxe_tier >= tier) return 0;
    } else if (recipe->output_kind == RECIPE_BLOCK) {
        if (recipe->output_id >= BLOCK_COUNT ||
            !game_block_is_placeable(recipe->output_id) ||
            (unsigned)game->inventory[recipe->output_id] + recipe->output_count > 99u)
            return 0;
    } else if (recipe->output_kind == RECIPE_MATERIAL) {
        if (recipe->output_id >= ITEM_COUNT ||
            (unsigned)game->material_inventory[recipe->output_id] +
                    recipe->output_count >
                (unsigned)MATERIAL_STACK_LIMIT)
            return 0;
    } else return 0;

    for (uint8_t i = 0; i < recipe->ingredient_count; ++i) {
        const RecipeIngredient *ingredient = &recipe->ingredients[i];
        unsigned amount = 0;
        if (ingredient->kind == RECIPE_BLOCK && ingredient->id < BLOCK_COUNT)
            amount = game->inventory[ingredient->id];
        else if (ingredient->kind == RECIPE_MATERIAL && ingredient->id < ITEM_COUNT)
            amount = game->material_inventory[ingredient->id];
        if (amount < ingredient->count) return 0;
    }
    return 1;
}

int game_craft_recipe(Game *game, uint8_t recipe_id) {
    if (!game_can_craft_recipe(game, recipe_id)) return 0;
    const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[recipe_id];
    for (uint8_t i = 0; i < recipe->ingredient_count; ++i) {
        const RecipeIngredient *ingredient = &recipe->ingredients[i];
        uint8_t *stock = ingredient->kind == RECIPE_BLOCK
                             ? &game->inventory[ingredient->id]
                             : &game->material_inventory[ingredient->id];
        *stock -= ingredient->count;
    }
    if (recipe->output_kind == RECIPE_TOOL) {
        const uint8_t kind = TOOL_OUTPUT_KIND(recipe->output_id);
        const uint8_t tier = TOOL_OUTPUT_TIER(recipe->output_id);
        game->tool_kind = kind;
        game->pickaxe_tier = tier;
        game->pickaxe_durability = (uint16_t)tool_durability_for(kind, tier);
    } else if (recipe->output_kind == RECIPE_MATERIAL) {
        game->material_inventory[recipe->output_id] += recipe->output_count;
    } else {
        game->inventory[recipe->output_id] += recipe->output_count;
    }
    mark_persistent_change(game);
    return 1;
}
