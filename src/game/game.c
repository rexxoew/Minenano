#include "farming.h"
#include "game.h"
#include "shapes.h"
#include "world_sim.h"
#include "worldgen.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>   /* sysconf(_SC_PAGESIZE) for the performance overlay */
#endif

/* Crafting browser helpers (defined at the end of the file): the craft input
   handlers and the open paths above need them. */
static void craft_browser_reset(Game *game);
static void craft_browser_input(Game *game, uint32_t nav_pressed,
                                uint32_t pressed);
/* Best-effort sound effects (defined beside game_damage): event sites above
   need it before its definition. */
static void game_audio(int sound);
/* The inventory pane's mark validator, defined with the pane verbs below; the
   cursor walker above it needs it first. */
static void inventory_sync_mark(Game *game);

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
    BLOCK_CAKE, BLOCK_REDSTONE_REPEATER_OFF, BLOCK_TRAPDOOR,
    BLOCK_NETHER_BRICK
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
      {RB(BLOCK_PLANKS, 4)}, {1,1,0, 1,1,0, 0,0,0}},
    /* --- Farming set (appended last, never inserted). Bread bakes from wheat
       with no furnace; each hoe tier tills soil. The hoe pattern is the era's:
       two material across the top row plus two sticks down the middle. */
     {"BREAD", RECIPE_MATERIAL, ITEM_BREAD, 1, 1,
      {RM(ITEM_WHEAT, 3)}, {0,0,0, 1,1,1, 0,0,0}},
     {"WOOD HOE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_HOE, PICKAXE_WOOD), 1, 2,
      {RB(BLOCK_PLANKS, 2), RM(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
     {"STONE HOE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_HOE, PICKAXE_STONE), 1, 2,
      {RB(BLOCK_COBBLESTONE, 2), RM(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
     {"IRON HOE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_HOE, PICKAXE_IRON), 1, 2,
      {RM(ITEM_IRON_INGOT, 2), RM(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
     {"DIAMOND HOE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_HOE, PICKAXE_DIAMOND), 1, 2,
      {RM(ITEM_DIAMOND, 2), RM(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
     {"BED", RECIPE_BLOCK, BLOCK_BED, 1, 2,
      {RB(BLOCK_WOOL, 3), RB(BLOCK_PLANKS, 3)}, {0,0,0, 1,1,1, 2,2,2}},
     {"BUCKET", RECIPE_MATERIAL, ITEM_BUCKET, 1, 1,
      {RM(ITEM_IRON_INGOT, 3)}, {0,0,0, 1,0,1, 0,1,0}},
     {"BOW", RECIPE_MATERIAL, ITEM_BOW, 1, 2,
      {RM(ITEM_STICK, 3), RM(ITEM_STRING, 3)}, {0,1,2, 1,0,2, 0,1,2}},
     {"ARROW x4", RECIPE_MATERIAL, ITEM_ARROW, 4, 3,
      {RM(ITEM_FLINT, 1), RM(ITEM_STICK, 1), RM(ITEM_FEATHER, 1)}, {0,1,0, 0,2,0, 0,3,0}},
     {"LEATHER CHEST", RECIPE_MATERIAL, ITEM_LEATHER_CHESTPLATE, 1, 1,
      {RM(ITEM_LEATHER, 8)}, {1,0,1, 1,1,1, 1,1,1}},
     {"IRON CHEST", RECIPE_MATERIAL, ITEM_IRON_CHESTPLATE, 1, 1,
      {RM(ITEM_IRON_INGOT, 8)}, {1,0,1, 1,1,1, 1,1,1}},
     {"DIAMOND CHEST", RECIPE_MATERIAL, ITEM_DIAMOND_CHESTPLATE, 1, 1,
      {RM(ITEM_DIAMOND, 8)}, {1,0,1, 1,1,1, 1,1,1}},
     {"IRON HELMET", RECIPE_MATERIAL, ITEM_IRON_HELMET, 1, 1,
      {RM(ITEM_IRON_INGOT, 5)}, {1,1,1, 1,0,1, 0,0,0}},
     {"IRON LEGS", RECIPE_MATERIAL, ITEM_IRON_LEGGINGS, 1, 1,
      {RM(ITEM_IRON_INGOT, 7)}, {1,1,1, 1,0,1, 1,0,1}},
     {"IRON BOOTS", RECIPE_MATERIAL, ITEM_IRON_BOOTS, 1, 1,
      {RM(ITEM_IRON_INGOT, 4)}, {0,0,0, 1,0,1, 1,0,1}},
     /* Flint and steel: one flint beside one ingot, the era's shapeless pair
        drawn in the top row. Appended last, never inserted. */
     {"FLINT STEEL", RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL, 1, 2,
      {RM(ITEM_FLINT, 1), RM(ITEM_IRON_INGOT, 1)}, {1,2,0, 0,0,0, 0,0,0}},
     /* --- Beta survival completion (appended last, never inserted) ---------
        Two rules picked this batch. Every ingredient is something the world
        already yields: leather from cows, diamonds from deep ore, redstone dust
        from redstone ore, a bow from the string/feather chain, pumpkins from
        the surface. Every output is a behaviour the program already
        implements — the leather and diamond pieces carry the same defense and
        durability tables the iron pieces do, the dispenser has its firing
        behaviour, the repeater its delay, the detector rail its shape, the
        jack o'lantern its light — so nothing here is an inert new block.
        Patterns are the era's, checked against the published Beta recipes:
        helmet 111/101, leggings 111/101/101, boots 101/101 (the same shapes
        the iron pieces already use), the detector rail as the rail's iron
        H with the plate and the dust down the middle column (6 + 1 + 1), the
        repeater's stone row under torch-dust-torch, the dispenser's cobble
        ring around bow and dust, and the pumpkin over the torch. */
     {"LEATHER HELMET", RECIPE_MATERIAL, ITEM_LEATHER_HELMET, 1, 1,
      {RM(ITEM_LEATHER, 5)}, {1,1,1, 1,0,1, 0,0,0}},
     {"LEATHER LEGS", RECIPE_MATERIAL, ITEM_LEATHER_LEGGINGS, 1, 1,
      {RM(ITEM_LEATHER, 7)}, {1,1,1, 1,0,1, 1,0,1}},
     {"LEATHER BOOTS", RECIPE_MATERIAL, ITEM_LEATHER_BOOTS, 1, 1,
      {RM(ITEM_LEATHER, 4)}, {0,0,0, 1,0,1, 1,0,1}},
     {"DIAMOND HELMET", RECIPE_MATERIAL, ITEM_DIAMOND_HELMET, 1, 1,
      {RM(ITEM_DIAMOND, 5)}, {1,1,1, 1,0,1, 0,0,0}},
     {"DIAMOND LEGS", RECIPE_MATERIAL, ITEM_DIAMOND_LEGGINGS, 1, 1,
      {RM(ITEM_DIAMOND, 7)}, {1,1,1, 1,0,1, 1,0,1}},
     {"DIAMOND BOOTS", RECIPE_MATERIAL, ITEM_DIAMOND_BOOTS, 1, 1,
      {RM(ITEM_DIAMOND, 4)}, {0,0,0, 1,0,1, 1,0,1}},
     {"DISPENSER", RECIPE_BLOCK, BLOCK_DISPENSER, 1, 3,
      {RB(BLOCK_COBBLESTONE, 7), RM(ITEM_BOW, 1), RM(ITEM_REDSTONE_DUST, 1)},
      {1,1,1, 1,2,1, 1,3,1}},
     {"REDSTONE REPEATER", RECIPE_BLOCK, BLOCK_REDSTONE_REPEATER_OFF, 1, 3,
      {RB(BLOCK_STONE, 3), RB(BLOCK_REDSTONE_TORCH_ON, 2),
       RM(ITEM_REDSTONE_DUST, 1)},
      {0,0,0, 2,3,2, 1,1,1}},
     {"DETECTOR RAIL x6", RECIPE_BLOCK, BLOCK_DETECTOR_RAIL, 6, 3,
      {RM(ITEM_IRON_INGOT, 6), RB(BLOCK_STONE_PRESSURE_PLATE, 1),
       RM(ITEM_REDSTONE_DUST, 1)},
      {1,0,1, 1,2,1, 1,3,1}},
     {"JACK O LANTERN", RECIPE_BLOCK, BLOCK_JACK_O_LANTERN, 1, 2,
      {RB(BLOCK_PUMPKIN, 1), RB(BLOCK_TORCH, 1)}, {0,1,0, 0,2,0, 0,0,0}},
     /* --- Gold armor and TNT (appended last, never inserted) ---------------
        Gold closes the four Beta armor materials: the pieces carry the era's
        defense (2/5/3/1) and durability (77/112/105/91), between leather and
        iron the way the era had it. TNT brings the block that had been
        placeable-but-inert since the catalog landed: flint and steel lights it
        now, the fuse runs four seconds and the blast tears like the creeper's.
        The recipe is the era's checkerboard (5 sulphur + 4 sand), the first of
        the two orientations the recipe pages print. */
     {"GOLD HELMET", RECIPE_MATERIAL, ITEM_GOLD_HELMET, 1, 1,
      {RM(ITEM_GOLD_INGOT, 5)}, {1,1,1, 1,0,1, 0,0,0}},
     {"GOLD CHEST", RECIPE_MATERIAL, ITEM_GOLD_CHESTPLATE, 1, 1,
      {RM(ITEM_GOLD_INGOT, 8)}, {1,0,1, 1,1,1, 1,1,1}},
     {"GOLD LEGS", RECIPE_MATERIAL, ITEM_GOLD_LEGGINGS, 1, 1,
      {RM(ITEM_GOLD_INGOT, 7)}, {1,1,1, 1,0,1, 1,0,1}},
     {"GOLD BOOTS", RECIPE_MATERIAL, ITEM_GOLD_BOOTS, 1, 1,
      {RM(ITEM_GOLD_INGOT, 4)}, {0,0,0, 1,0,1, 1,0,1}},
     {"TNT", RECIPE_BLOCK, BLOCK_TNT, 1, 2,
      {RM(ITEM_SULPHUR, 5), RB(BLOCK_SAND, 4)}, {1,2,1, 2,1,2, 1,2,1}},
     /* --- Gold tools and the Beta food/material chain (appended last) -----
        Gold tools are the era's fast, frail tier (12x, 33 uses). The rest
        closes obtainability gaps the audit named: brick and snow blocks from
        their drops, paper/sugar/book/bowl/stew/cake/golden apple from farm
        and mine, flower and bone dyes, and wool from string. Cake is the one
        four-ingredient recipe in the catalog; the cost pane already clips
        ingredient lines safely, so the fourth line fits. */
     {"GOLD PICKAXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_GOLD), 1, 2,
      {RM(ITEM_GOLD_INGOT, 3), RM(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
     {"GOLD AXE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_AXE, PICKAXE_GOLD), 1, 2,
      {RM(ITEM_GOLD_INGOT, 3), RM(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
     {"GOLD SHOVEL", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_GOLD), 1, 2,
      {RM(ITEM_GOLD_INGOT, 1), RM(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
     {"GOLD SWORD", RECIPE_TOOL, TOOL_OUTPUT(TOOL_SWORD, PICKAXE_GOLD), 1, 2,
      {RM(ITEM_GOLD_INGOT, 2), RM(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
     {"GOLD HOE", RECIPE_TOOL, TOOL_OUTPUT(TOOL_HOE, PICKAXE_GOLD), 1, 2,
      {RM(ITEM_GOLD_INGOT, 2), RM(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
     {"BRICK BLOCK", RECIPE_BLOCK, BLOCK_BRICKS, 1, 1,
      {RM(ITEM_BRICK, 4)}, {1,1,0, 1,1,0, 0,0,0}},
     {"SNOW BLOCK", RECIPE_BLOCK, BLOCK_SNOW_BLOCK, 1, 1,
      {RM(ITEM_SNOWBALL, 4)}, {1,1,0, 1,1,0, 0,0,0}},
     {"PAPER x3", RECIPE_MATERIAL, ITEM_PAPER, 3, 1,
      {RB(BLOCK_SUGAR_CANE, 3)}, {1,1,1, 0,0,0, 0,0,0}},
     {"SUGAR", RECIPE_MATERIAL, ITEM_SUGAR, 1, 1,
      {RB(BLOCK_SUGAR_CANE, 1)}, {1,0,0, 0,0,0, 0,0,0}},
     {"BOOK", RECIPE_MATERIAL, ITEM_BOOK, 1, 2,
      {RM(ITEM_PAPER, 3), RM(ITEM_LEATHER, 1)}, {0,0,0, 1,1,1, 0,2,0}},
     {"BOWL", RECIPE_MATERIAL, ITEM_BOWL, 1, 1,
      {RB(BLOCK_PLANKS, 3)}, {0,0,0, 1,0,1, 0,1,0}},
     {"STEW", RECIPE_MATERIAL, ITEM_STEW, 1, 3,
      {RM(ITEM_BOWL, 1), RB(BLOCK_BROWN_MUSHROOM, 1),
       RB(BLOCK_RED_MUSHROOM, 1)},
      {0,0,0, 1,2,3, 0,0,0}},
     {"CAKE", RECIPE_BLOCK, BLOCK_CAKE, 1, 4,
      {RM(ITEM_MILK_BUCKET, 3), RM(ITEM_SUGAR, 2), RM(ITEM_EGG, 1),
       RM(ITEM_WHEAT, 3)},
      {1,1,1, 2,3,2, 4,4,4}},
     {"GOLDEN APPLE", RECIPE_MATERIAL, ITEM_GOLDEN_APPLE, 1, 2,
      {RM(ITEM_APPLE, 1), RB(BLOCK_GOLD_BLOCK, 8)},
      {2,2,2, 2,1,2, 2,2,2}},
     {"ROSE RED", RECIPE_MATERIAL, ITEM_ROSE_RED, 1, 1,
      {RB(BLOCK_ROSE, 1)}, {0,1,0, 0,0,0, 0,0,0}},
     {"DANDELION YELLOW", RECIPE_MATERIAL, ITEM_DANDELION_YELLOW, 1, 1,
      {RB(BLOCK_DANDELION, 1)}, {0,1,0, 0,0,0, 0,0,0}},
     {"BONEMEAL x3", RECIPE_MATERIAL, ITEM_BONEMEAL, 3, 1,
      {RM(ITEM_BONE, 1)}, {0,1,0, 0,0,0, 0,0,0}},
     {"WOOL", RECIPE_BLOCK, BLOCK_WOOL, 1, 1,
      {RM(ITEM_STRING, 4)}, {1,1,0, 1,1,0, 0,0,0}},
     {"BOOKSHELF", RECIPE_BLOCK, BLOCK_BOOKSHELF, 1, 2,
      {RB(BLOCK_PLANKS, 6), RM(ITEM_BOOK, 3)}, {1,1,1, 2,2,2, 1,1,1}},
     /* Species timber planes into the one plank id: the era kept a stack
        per species, but every plank here is the same block, so birch and
        spruce join oak at the bench instead of rotting in the pool. */
     {"BIRCH PLANKS x4", RECIPE_BLOCK, BLOCK_PLANKS, 4, 1,
      {RB(BLOCK_BIRCH_WOOD, 1)}, {1,0,0, 0,0,0, 0,0,0}},
     {"SPRUCE PLANKS x4", RECIPE_BLOCK, BLOCK_PLANKS, 4, 1,
      {RB(BLOCK_SPRUCE_WOOD, 1)}, {1,0,0, 0,0,0, 0,0,0}},
     /* Pistons were placeable but never obtainable: the era's bench joins
        them now, and slimeballs finally have a job — the sticky variant. */
     {"PISTON", RECIPE_BLOCK, BLOCK_PISTON, 1, 4,
      {RB(BLOCK_PLANKS, 3), RB(BLOCK_COBBLESTONE, 4),
       RM(ITEM_IRON_INGOT, 1), RM(ITEM_REDSTONE_DUST, 1)},
      {1,1,1, 3,2,3, 3,4,3}},
     {"STICKY PISTON", RECIPE_BLOCK, BLOCK_STICKY_PISTON, 1, 2,
      {RB(BLOCK_PISTON, 1), RM(ITEM_SLIMEBALL, 1)}, {1,0,0, 0,2,0, 0,0,0}},
     /* Rideables: a cart wants five ingots in a U, a boat five planks. */
     {"MINECART", RECIPE_MATERIAL, ITEM_MINECART, 1, 1,
      {RM(ITEM_IRON_INGOT, 5)}, {1,0,1, 1,1,1, 0,0,0}},
     {"BOAT", RECIPE_MATERIAL, ITEM_BOAT, 1, 1,
      {RB(BLOCK_PLANKS, 5)}, {1,0,1, 1,1,1, 0,0,0}}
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
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DETECTOR_RAIL].output_id ==
                   BLOCK_DETECTOR_RAIL,
               "CRAFT_RECIPE_DETECTOR_RAIL is not the detector-rail row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_LEATHER_HELMET].output_id ==
                   ITEM_LEATHER_HELMET,
               "CRAFT_RECIPE_LEATHER_HELMET is not the leather-helmet row");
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
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_BREAD].output_id ==
                   ITEM_BREAD,
                "CRAFT_RECIPE_BREAD is not the bread row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_WOOD_HOE].output_id ==
                   TOOL_OUTPUT(TOOL_HOE, PICKAXE_WOOD),
                "CRAFT_RECIPE_WOOD_HOE is not the wood-hoe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_STONE_HOE].output_id ==
                   TOOL_OUTPUT(TOOL_HOE, PICKAXE_STONE),
                "CRAFT_RECIPE_STONE_HOE is not the stone-hoe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_HOE].output_id ==
                   TOOL_OUTPUT(TOOL_HOE, PICKAXE_IRON),
                "CRAFT_RECIPE_IRON_HOE is not the iron-hoe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_HOE].output_id ==
                   TOOL_OUTPUT(TOOL_HOE, PICKAXE_DIAMOND),
                "CRAFT_RECIPE_DIAMOND_HOE is not the diamond-hoe row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_BED].output_id ==
                   BLOCK_BED,
                "CRAFT_RECIPE_BED is not the bed row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_BUCKET].output_id ==
                   ITEM_BUCKET,
                "CRAFT_RECIPE_BUCKET is not the bucket row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_BOW].output_id ==
                   ITEM_BOW,
                "CRAFT_RECIPE_BOW is not the bow row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_ARROW].output_id ==
                   ITEM_ARROW,
                "CRAFT_RECIPE_ARROW is not the arrow row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_LEATHER_CHEST].output_id ==
                   ITEM_LEATHER_CHESTPLATE,
                "CRAFT_RECIPE_LEATHER_CHEST is not the leather-chest row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_CHEST].output_id ==
                   ITEM_IRON_CHESTPLATE,
                "CRAFT_RECIPE_IRON_CHEST is not the iron-chest row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_DIAMOND_CHEST].output_id ==
                   ITEM_DIAMOND_CHESTPLATE,
                "CRAFT_RECIPE_DIAMOND_CHEST is not the diamond-chest row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_HELMET].output_id ==
                   ITEM_IRON_HELMET,
                "CRAFT_RECIPE_IRON_HELMET is not the iron-helmet row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_LEGS].output_id ==
                   ITEM_IRON_LEGGINGS,
                "CRAFT_RECIPE_IRON_LEGS is not the iron-legs row");
_Static_assert(MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_IRON_BOOTS].output_id ==
                   ITEM_IRON_BOOTS,
                "CRAFT_RECIPE_IRON_BOOTS is not the iron-boots row");
#undef RB
#undef RM

#define DAY_CYCLE_SECONDS 1200.0f
#define AUTOSAVE_SECONDS 90.0f
#define STATUS_SECONDS 2.0f
/* First-60s hint tour. Four hints, the first at 3 s and then one per 15 s
   (5 s on screen plus a 10 s gap): 3/18/33/48 s. Each rides the ordinary
   toast bar and is skipped once its verb has been performed, so the tour has
   finished (or run out) long before the first night. */
#define HINT_WINDOW_SECONDS 60.0f
#define HINT_FIRST_DELAY 3.0f
#define HINT_GAP_SECONDS 10.0f
#define HINT_SHOW_SECONDS 5.0f
/* Spawn bias (F-11): a new world opens beside a tree on grass. The walk is
   bounded to this many rings: a forest is worth a few seconds of search, not
   a sweep of the whole map. Inside the bound the order is tree, then grass,
   then the era's original grass-or-sand answer. */
#define SPAWN_SCAN_RINGS 32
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
static void egg_lay_tick(Game *game, float dt);
/* World follow-ups owned by the block-write path (defined with the break
   rules): sand and gravel above a removed support fall, and a felled trunk
   lets its orphaned canopy decay. Declared here because game_set_block is the
   single place that calls them, and it is defined long before them. */
static void trigger_sand_gravel_fall(Game *game, int x, int start_y, int z);
static void trigger_leaf_decay_around(Game *game, int x, int y, int z);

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
    [BLOCK_SPRUCE_LEAVES] = {"SPRUCE LEAVES", 18, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE},
    [BLOCK_NETHER_BRICK] = {"NETHER BRICK", 112, BLOCK_FLAG_SOLID | BLOCK_FLAG_PLACEABLE}
};

int game_block_beta_id(uint8_t id) {
    return id < BLOCK_COUNT ? block_info[id].beta_id : -1;
}

/* Beta 1.7.3 block hardness (Block.setHardness), the number every dig time
   is derived from: x1.5 seconds when the hand can harvest, x5 when it
   cannot, divided by the tool's speed when the tool is the right one.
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
    case BLOCK_CROPS:
    case BLOCK_SUGAR_CANE:
    case BLOCK_COBWEB:
    case BLOCK_REDSTONE_REPEATER_OFF:
    case BLOCK_REDSTONE_REPEATER_ON:
    case BLOCK_TNT:
        return 0.0f;
    case BLOCK_SNOW_LAYER: return 0.1f;
    case BLOCK_LEAVES:
    case BLOCK_BIRCH_LEAVES:
    case BLOCK_SPRUCE_LEAVES:
    case BLOCK_SNOW_BLOCK:
    case BLOCK_BED: return 0.2f;
    case BLOCK_GLASS:
    case BLOCK_GLOWSTONE: return 0.3f;
    case BLOCK_LADDER:
    case BLOCK_CACTUS:
    case BLOCK_NETHERRACK: return 0.4f;
    case BLOCK_DIRT:
    case BLOCK_SAND:
    case BLOCK_SOUL_SAND:
    case BLOCK_ICE:
    case BLOCK_CAKE:
    case BLOCK_LEVER:
    case BLOCK_STONE_BUTTON:
    case BLOCK_STONE_PRESSURE_PLATE:
    case BLOCK_WOOD_PRESSURE_PLATE:
    case BLOCK_PISTON:
    case BLOCK_STICKY_PISTON: return 0.5f;
    case BLOCK_GRASS:
    case BLOCK_GRAVEL:
    case BLOCK_FARMLAND:
    case BLOCK_SPONGE:
    case BLOCK_CLAY: return 0.6f;
    case BLOCK_SANDSTONE:
    case BLOCK_WOOL:
    case BLOCK_NOTE_BLOCK: return 0.8f;
    case BLOCK_PUMPKIN:
    case BLOCK_JACK_O_LANTERN:
    case BLOCK_STANDING_SIGN:
    case BLOCK_WALL_SIGN: return 1.0f;
    case BLOCK_STONE:
    case BLOCK_BOOKSHELF: return 1.5f;
    case BLOCK_WOOD:
    case BLOCK_BIRCH_WOOD:
    case BLOCK_SPRUCE_WOOD:
    case BLOCK_PLANKS:
    case BLOCK_JUKEBOX:
    case BLOCK_FENCE:
    case BLOCK_WOOD_STAIRS:
    case BLOCK_COBBLESTONE:
    case BLOCK_MOSSY_COBBLESTONE:
    case BLOCK_COBBLESTONE_STAIRS:
    case BLOCK_BRICKS:
    case BLOCK_DOUBLE_SLAB:
    case BLOCK_SLAB:
    case BLOCK_NETHER_BRICK: return 2.0f;
    case BLOCK_CHEST:
    case BLOCK_CRAFTING_TABLE: return 2.5f;
    case BLOCK_TRAPDOOR:
    case BLOCK_WOOD_DOOR:
    case BLOCK_COAL_ORE:
    case BLOCK_GOLD_ORE:
    case BLOCK_IRON_ORE:
    case BLOCK_LAPIS_ORE:
    case BLOCK_DIAMOND_ORE:
    case BLOCK_REDSTONE_ORE:
    case BLOCK_LIT_REDSTONE_ORE:
    case BLOCK_GOLD_BLOCK:
    case BLOCK_LAPIS_BLOCK: return 3.0f;
    case BLOCK_FURNACE:
    case BLOCK_LIT_FURNACE:
    case BLOCK_DISPENSER: return 3.5f;
    case BLOCK_IRON_BLOCK:
    case BLOCK_DIAMOND_BLOCK:
    case BLOCK_IRON_DOOR:
    case BLOCK_MONSTER_SPAWNER: return 5.0f;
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
        case PICKAXE_GOLD: return PICKAXE_GOLD_DURABILITY;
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
        case TOOL_HOE: return "HOE";
        default: return "";
    }
}

const char *game_tier_name(uint8_t tier) {
    switch (tier) {
        case PICKAXE_WOOD: return "WOOD";
        case PICKAXE_STONE: return "STONE";
        case PICKAXE_IRON: return "IRON";
        case PICKAXE_DIAMOND: return "DIAMOND";
        /* Shears share the number but never reach a tier label: every tier
           label site checks TOOL_SHEARS first (see game_craft_variant_label
           and the inventory panes). */
        case PICKAXE_GOLD: return "GOLD";
        default: return "";
    }
}

const char *game_tool_noun(uint8_t kind) {
    switch (kind) {
        case TOOL_PICKAXE: return "PICKAXE";
        case TOOL_AXE: return "AXE";
        case TOOL_SHOVEL: return "SHOVEL";
        case TOOL_SWORD: return "SWORD";
        case TOOL_SHEARS: return "SHEARS";
        case TOOL_HOE: return "HOE";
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
        case BLOCK_GRAVEL:
        case BLOCK_CLAY:
        case BLOCK_SOUL_SAND:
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

/* Blocks the era's pickaxe is actually fast on (ItemPickaxe's effective
   list). Everything else in the stone family — redstone ore, obsidian — the
   pickaxe may harvest but digs at bare-hand speed, which is why obsidian is
   the era's 15-second block even under diamond. */
static int pickaxe_effective(uint8_t block) {
    switch (block) {
        case BLOCK_STONE:
        case BLOCK_COBBLESTONE:
        case BLOCK_MOSSY_COBBLESTONE:
        case BLOCK_SLAB:
        case BLOCK_DOUBLE_SLAB:
        case BLOCK_SANDSTONE:
        case BLOCK_NETHER_BRICK:
        case BLOCK_COAL_ORE:
        case BLOCK_IRON_ORE:
        case BLOCK_GOLD_ORE:
        case BLOCK_DIAMOND_ORE:
        case BLOCK_LAPIS_ORE:
        case BLOCK_IRON_BLOCK:
        case BLOCK_GOLD_BLOCK:
        case BLOCK_DIAMOND_BLOCK:
        case BLOCK_LAPIS_BLOCK:
        case BLOCK_ICE:
        case BLOCK_NETHERRACK:
            return 1;
        default:
            return 0;
    }
}

/* The harvest level the hand actually carries: only a pickaxe has one, and
   gold harvests like wood (the era's gold tools are fast, not strong). The
   raw tier number cannot be compared directly — PICKAXE_GOLD is 5, above
   diamond — and doing so let a gold pickaxe take obsidian and diamond. */
static int pickaxe_harvest_level(const Game *game) {
    if (!game || game->tool_kind != TOOL_PICKAXE) return PICKAXE_NONE;
    if (game->pickaxe_tier == PICKAXE_GOLD) return PICKAXE_WOOD;
    if (game->pickaxe_tier >= PICKAXE_TIER_COUNT) return PICKAXE_NONE;
    return game->pickaxe_tier;
}

/* Seconds to break `id` with the equipped tool, following the classic
   hardness * 1.5 / speed (harvest) or hardness * 5 (cannot harvest) split. */
float game_mining_seconds(const Game *game, uint8_t id) {
    static const float tool_speed[PICKAXE_TIER_COUNT] = {
        1.0f, 2.0f, 4.0f, 6.0f, 8.0f, 12.0f};
    const float hardness = game_block_hardness(id);
    if (hardness < 0.0f) return -1.0f;
    /* Creative breaks any breakable block in a single hit, regardless of the
       required tool tier. */
    if (game && game->game_mode == GAME_MODE_CREATIVE) return 0.0f;
    if (hardness == 0.0f) return 0.0f;
    const int equipped = game->tool_kind != TOOL_NONE &&
                         game->pickaxe_tier != PICKAXE_NONE &&
                         game->pickaxe_tier < PICKAXE_TIER_COUNT;
    const int fast_pick = game->tool_kind == TOOL_PICKAXE && equipped &&
                          pickaxe_effective(id);
    const int required = mining_required_tier(id);
    if (required > PICKAXE_NONE) {
        /* The stone family is pickaxe-only and tier-gated: below the tier
           (or with an axe) the era digs at the no-harvest rate. */
        if (pickaxe_harvest_level(game) < required) return hardness * 5.0f;
        return fast_pick ? hardness * 1.5f / tool_speed[game->pickaxe_tier]
                         : hardness * 1.5f;
    }
    if (fast_pick) return hardness * 1.5f / tool_speed[game->pickaxe_tier];
    if (equipped) {
        /* Shears have no tier: they are simply fast on the foliage they cut. */
        if (game->tool_kind == TOOL_SHEARS &&
            mining_best_tool(id) == TOOL_SHEARS)
            return hardness * 0.25f;
        if (mining_best_tool(id) == game->tool_kind)
            return hardness * 1.5f / tool_speed[game->pickaxe_tier];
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
    "COAL", "DIAMOND", "REDSTONE", "LAPIS", "IRON", "GOLD", "STICK", "FLINT",
    "APPLE", "SEEDS", "WHEAT", "BREAD", "PORK",
    "FEATHER", "LEATHER", "BONE", "ARROW", "SULPHUR", "STRING", "BOW",
    "BUCKET", "WATER BKT", "LAVA BKT",
    "L.HELMET", "L.CHEST", "L.LEGS", "L.BOOTS",
    "I.HELMET", "I.CHEST", "I.LEGS", "I.BOOTS",
    "D.HELMET", "D.CHEST", "D.LEGS", "D.BOOTS",
    "EGG", "MILK BKT", "FLINT STEEL", "GHAST TEAR",
    "G.HELMET", "G.CHEST", "G.LEGS", "G.BOOTS",
    "COOKED PK", "CLAY BALL", "BRICK", "SNOWBALL", "SUGAR", "PAPER", "BOOK",
    "BOWL", "STEW", "SLIMEBALL", "ROSE RED", "DAND YLW", "CACTUS GRN",
    "BONEMEAL", "GOLD APPLE", "CHARCOAL", "MINECART", "BOAT"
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
        case 0:   /* INPUT: the ids furnace_input_valid() accepts: blocks by
                     name, materials by name (pork and clay arrive as items). */
            switch (id) {
                case BLOCK_IRON_ORE:
                case BLOCK_GOLD_ORE:
                case BLOCK_SAND:
                case BLOCK_COBBLESTONE:
                case BLOCK_CACTUS:
                case BLOCK_WOOD:
                    return game_block_name(id);
                default:
                    break;
            }
            if (id == ITEM_PORK) return game_item_name(ITEM_PORK);
            if (id == ITEM_CLAY_BALL) return game_item_name(ITEM_CLAY_BALL);
            return "";
        case 1:   /* FUEL: the ids furnace_fuel_ticks() pays for. That function
                     tests BLOCK_PLANKS before ITEM_STICK and the two share the
                     value 6, so the fuel slot's 6 is planks; the label follows
                     the logic that actually consumed the fuel. */
            if (id == ITEM_COAL) return game_item_name(ITEM_COAL);
            if (id == ITEM_CHARCOAL) return game_item_name(ITEM_CHARCOAL);
            if (id == ITEM_LAVA_BUCKET)
                return game_item_name(ITEM_LAVA_BUCKET);
            if (id == BLOCK_PLANKS) return game_block_name(BLOCK_PLANKS);
            if (id == BLOCK_WOOD) return game_block_name(BLOCK_WOOD);
            return "";
        case 2:   /* OUTPUT: the ids the smelt switch in furnace_tick produces. */
            if (id == ITEM_IRON_INGOT) return game_item_name(ITEM_IRON_INGOT);
            if (id == ITEM_GOLD_INGOT) return game_item_name(ITEM_GOLD_INGOT);
            if (id == ITEM_COOKED_PORK)
                return game_item_name(ITEM_COOKED_PORK);
            if (id == ITEM_BRICK) return game_item_name(ITEM_BRICK);
            if (id == ITEM_CHARCOAL) return game_item_name(ITEM_CHARCOAL);
            if (id == ITEM_CACTUS_GREEN)
                return game_item_name(ITEM_CACTUS_GREEN);
            if (id == BLOCK_GLASS || id == BLOCK_STONE)
                return game_block_name(id);
            return "";
        default:
            return "";
    }
}

/* Unsized on purpose, exactly like item_names: the assert below turns "a new
   STATUS_* without a string" into a build failure. A sized array would
   zero-fill and paint a NULL into the panel instead. */
static const char *const status_texts[] = {
    "", "SAVED", "SAVE FAILED", "LOADED", "NO SAVE FOUND", "NEW WORLD",
    "CRAFTED", "NEED MATERIALS", "INVENTORY FULL", "NO WORLD",
    "OLD SAVE KEPT", "LOADING", "SAVING", "SURVIVAL MODE", "CREATIVE MODE",
    "NOTHING TO BUILD ON", "NO BLOCKS LEFT", "TOO CLOSE", "CANNOT PLACE",
    "NEEDS A PICKAXE", "RESPAWNED", "ATE", "NOTHING TO EAT", "DROPPED",
    "SELECTED", "MOVED", "SPLIT", "EQUIPPED", "HOTBAR CLEARED",
    "SELECT A SLOT", "CANNOT MOVE", "READ ONLY", "NO BLOCK IN HAND",
    "TOOL BROKE", "BED SPAWN SET", "SLEEPING", "NOT NIGHT YET",
    "BUCKET FILLED", "BUCKET POURED", "ARROW FIRED", "NO ARROWS",
    "CANNOT THROW", "DRANK",
    "ARMOR EQUIPPED", "NOT ARMOR", "ARMOR BROKE", "CHEST FULL", "SWITCHED",
    "FIRE LIT", "PORTAL LIT", "BARTERED", "TNT LIT", "SHEARED",
    "ALREADY SHEARED",
    "WORLD DELETED", "DELETE FAILED", "OLD WORLD IN SLOT",
    "MONSTERS NEARBY", "BED OBSTRUCTED",
    /* Frente 1 hints: the toast bar is the whole UI surface they get — no new
       panel, no new position, no layout change while the device gate is open. */
    "HOLD R: MINE", "TAP L: PLACE", "SELECT: CRAFT", "L+A: JUMP"
};
_Static_assert(sizeof(status_texts) / sizeof(status_texts[0]) == STATUS_COUNT,
               "status_texts must name every STATUS_* in declaration order");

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
        case STATUS_SELECT_SLOT:
        case STATUS_CANNOT_MOVE:
        case STATUS_NO_BLOCK_IN_HAND:
        case STATUS_TOOL_BROKE:
        case STATUS_NOT_NIGHT:
        case STATUS_MONSTERS_NEARBY:
        case STATUS_BED_OBSTRUCTED:
        case STATUS_NO_ARROWS:
        case STATUS_NOT_ARMOR:
        case STATUS_ARMOR_BROKE:
        case STATUS_CHEST_FULL:
        case STATUS_DELETE_FAILED:
        case STATUS_ALREADY_SHEARED:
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
    MENU_FPS_LIMIT, MENU_RENDER_DIST, MENU_LIGHTING, MENU_SOUND,
    MENU_DIFFICULTY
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
    /* Leaving creative mid-flight drops the body: the fall starts here. */
    game->flying = 0;
    /* Survival cannot keep a creative virtual selection: re-derive the hand
       under the new mode's rules before anything reads it. */
    game_sync_hand(game);
    game_notify(game, mode == GAME_MODE_CREATIVE ? STATUS_CREATIVE_MODE
                                                  : STATUS_SURVIVAL_MODE);
    game_mark_persistent_change(game);
}

int game_main_menu_active(const Game *game) {
    return game && game->main_menu != 0;
}

void game_mark_persistent_change(Game *game) {
    ++game->state_revision;
}

/* ------------------------------------------------------------------------- */
/* Item entities (ground drops)                                              */
/* ------------------------------------------------------------------------- */

static uint32_t entity_spawn_salt(const Game *game, int x, int y, int z) {
    return game->seed ^ (uint32_t)(x * 73856093) ^ (uint32_t)(y * 19349663) ^
           (uint32_t)(z * 83492791) ^ game->changed_blocks ^ 0xa5a5u;
}

static int spawn_item_at(Game *game, int slot, uint8_t kind, uint8_t id,
                         uint8_t count, float x, float y, float z,
                         uint16_t durability);
static int inv_kind_id_valid(uint8_t kind, uint8_t id);

int game_spawn_item(Game *game, uint8_t kind, uint8_t id, uint8_t count,
                    float x, float y, float z) {
    if (!count) return 1;
    int slot = -1;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        if (!game->items[i].alive) { slot = i; break; }
    }
    if (slot < 0) return 0;
    if (!spawn_item_at(game, slot, kind, id, count, x, y, z, 0)) return 0;
    return 1;
}

/* The shared body behind both spawn entry points: fills a known-free cell
   so the worn variant can stamp durability on exactly the cell it created. */
static int spawn_item_at(Game *game, int slot, uint8_t kind, uint8_t id,
                         uint8_t count, float x, float y, float z,
                         uint16_t durability) {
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
    item->durability = durability;
    if (game->item_count <= slot) game->item_count = (uint8_t)(slot + 1);
    game_mark_persistent_change(game);
    return 1;
}

/* A worn tool leaving the pool: same as a fresh drop, but the remaining uses
   travel with the entity so picking it back up does not repair it. */
int game_spawn_item_worn(Game *game, uint8_t kind, uint8_t id, uint8_t count,
                         float x, float y, float z, uint16_t durability) {
    if (!count) return 1;
    int slot = -1;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        if (!game->items[i].alive) { slot = i; break; }
    }
    if (slot < 0) return 0;
    if (!spawn_item_at(game, slot, kind, id, count, x, y, z, durability))
        return 0;
    return 1;
}

/* 1 while the world can still receive a dropped stack: one free cell in the
   entity pool. Scanned rather than derived from `item_count`, which is a
   compact upper bound and counts holes as live. This is the pre-flight the
   craft path and the inventory pane's throw-away run before spending
   anything — a refusal here must happen before the first item moves. */
static int item_entity_slot_free(const Game *game) {
    if (!game) return 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        if (!game->items[i].alive) return 1;
    return 0;
}

/* Stores what fits and reports the leftover: a pickup is partial, never
   all-or-nothing — the caller shrinks the entity to the leftover so nothing
   is duplicated and nothing vanishes when the pool is nearly full. */
static unsigned item_try_store(Game *game, const ItemEntity *item) {
    if (!game || !item) return item ? item->count : 0;
    if (item->kind == RECIPE_TOOL) {
        /* Tools never merge: one live tool fills its slot at cap 1, so a
           pickup always means the first empty slot — stamped with the
           entity's remaining uses, never repaired to full. A zero-use
           entity is refused rather than stocked as a dead tool. */
        if (!inv_kind_id_valid(item->kind, item->id) || item->count == 0 ||
            item->durability == 0)
            return item->count;
        for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
            if (game->slots[i].count != 0) continue;
            game->slots[i].kind = item->kind;
            game->slots[i].id = item->id;
            game->slots[i].count = 1;
            game->slots[i].durability = item->durability;
            return item->count > 0 ? item->count - 1 : 0;
        }
        return item->count;
    }
    if (item->kind == RECIPE_MATERIAL) {
        if (item->id >= ITEM_COUNT) return item->count;
        return inv_add(game->slots, item->kind, item->id, item->count,
                       MATERIAL_STACK_LIMIT);
    }
    if (item->id >= BLOCK_COUNT || !game_block_is_placeable(item->id))
        return item->count;
    return inv_add(game->slots, item->kind, item->id, item->count,
                   INV_BLOCK_STACK);
}

/* ------------------------------------------------------------------------- */
/* Real-inventory slot pool (P0). Pure helpers over InvSlot[INV_SLOT_LIMIT];  */
/* the Game migration (slots field, hotbar-by-index, save v5) follows.       */
/* ------------------------------------------------------------------------- */

/* kind must be a storable vocabulary and id inside it: blocks live in the
   block catalog, materials in the ITEM_* enum, tools in the TOOL_OUTPUT
   packing (kind 1..TOOL_COUNT-1, tier below PICKAXE_TIER_COUNT; shears use
   TIER_SHEARS, which the durability table treats tier-blind). Anything else
   stores nothing and counts as nothing, so a bad caller cannot corrupt
   the pool. */
static int inv_kind_id_valid(uint8_t kind, uint8_t id) {
    if (kind == RECIPE_BLOCK) return id < BLOCK_COUNT;
    if (kind == RECIPE_MATERIAL) return id < ITEM_COUNT;
    if (kind == RECIPE_TOOL) {
        const uint8_t tool = TOOL_OUTPUT_KIND(id);
        const uint8_t tier = TOOL_OUTPUT_TIER(id);
        if (tool <= TOOL_NONE || tool >= TOOL_COUNT) return 0;
        if (tool == TOOL_SHEARS) return tier == TIER_SHEARS;
        return tier > PICKAXE_NONE && tier < PICKAXE_TIER_COUNT;
    }
    return 0;
}

int inv_slot_is_empty(const InvSlot *slot) {
    return !slot || slot->count == 0;
}

unsigned inv_empty_slots(const InvSlot *slots) {
    if (!slots) return 0;
    unsigned empty = 0;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (slots[i].count == 0) ++empty;
    return empty;
}

unsigned inv_count(const InvSlot *slots, uint8_t kind, uint8_t id) {
    if (!slots || !inv_kind_id_valid(kind, id)) return 0;
    unsigned total = 0;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (slots[i].count > 0 && slots[i].kind == kind && slots[i].id == id)
            total += slots[i].count;
    return total;
}

unsigned inv_add(InvSlot *slots, uint8_t kind, uint8_t id, unsigned count,
                 unsigned max_stack) {
    if (!slots || count == 0) return count;
    if (!inv_kind_id_valid(kind, id) || max_stack == 0) return count;
    /* A uint8_t count cannot hold more than 255 per slot; cap the caller's
       limit so the cast below never truncates. */
    if (max_stack > 255u) max_stack = 255u;
    unsigned left = count;
    /* Merge first: top up existing partial stacks of the same kind+id, in
       slot order, so one pickup never fragments when room exists. */
    for (int i = 0; i < INV_SLOT_LIMIT && left > 0; ++i) {
        if (slots[i].count == 0 || slots[i].kind != kind || slots[i].id != id)
            continue;
        const unsigned room = max_stack - slots[i].count;
        if (room == 0) continue;
        const unsigned take = left < room ? left : room;
        slots[i].count = (uint8_t)(slots[i].count + take);
        left -= take;
    }
    /* Then occupy empty slots, up to max_stack each. A fresh tool slot
       starts at full durability; worn tools never merge (a live tool stack
       is always full at cap 1), so restored wear travels by direct slot
       write in the pickup path, never through here. */
    for (int i = 0; i < INV_SLOT_LIMIT && left > 0; ++i) {
        if (slots[i].count != 0) continue;
        const unsigned take = left < max_stack ? left : max_stack;
        slots[i].kind = kind;
        slots[i].id = id;
        slots[i].count = (uint8_t)take;
        slots[i].durability =
            kind == RECIPE_TOOL
                ? (uint16_t)tool_durability_for(TOOL_OUTPUT_KIND(id),
                                                TOOL_OUTPUT_TIER(id))
                : 0;
        left -= take;
    }
    return left;
}

unsigned inv_remove(InvSlot *slots, uint8_t kind, uint8_t id,
                    unsigned count) {
    if (!slots || count == 0) return 0;
    if (!inv_kind_id_valid(kind, id)) return 0;
    unsigned taken = 0;
    for (int i = 0; i < INV_SLOT_LIMIT && taken < count; ++i) {
        if (slots[i].count == 0 || slots[i].kind != kind || slots[i].id != id)
            continue;
        const unsigned want = count - taken;
        const unsigned take =
            want < slots[i].count ? want : slots[i].count;
        slots[i].count = (uint8_t)(slots[i].count - take);
        taken += take;
    }
    return taken;
}

void inv_clear_slot(InvSlot *slots, int index) {
    if (!slots || index < 0 || index >= INV_SLOT_LIMIT) return;
    memset(&slots[index], 0, sizeof(slots[index]));
}

unsigned inv_room(const InvSlot *slots, uint8_t kind, uint8_t id,
                  unsigned max_stack) {
    if (!slots || max_stack == 0) return 0;
    if (!inv_kind_id_valid(kind, id)) return 0;
    if (max_stack > 255u) max_stack = 255u;
    unsigned room = 0;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
        if (slots[i].count == 0) room += max_stack;
        else if (slots[i].kind == kind && slots[i].id == id)
            room += max_stack - slots[i].count;
    }
    return room;
}

/* Per-kind stack cap, the one number a UI label and inv_add must agree on:
   blocks keep 99, materials 64, tools never stack (1), any other vocabulary
   stores nothing. */
unsigned inv_stack_limit(uint8_t kind) {
    if (kind == RECIPE_BLOCK) return INV_BLOCK_STACK;
    if (kind == RECIPE_MATERIAL) return (unsigned)MATERIAL_STACK_LIMIT;
    if (kind == RECIPE_TOOL) return 1u;
    return 0;
}

unsigned inv_transfer(InvSlot *slots, int from, int to, unsigned amount,
                      unsigned max_stack) {
    if (!slots || from < 0 || to < 0 || from >= INV_SLOT_LIMIT ||
        to >= INV_SLOT_LIMIT || from == to || amount == 0 || max_stack == 0)
        return 0;
    InvSlot *src = &slots[from];
    InvSlot *dst = &slots[to];
    if (src->count == 0) return 0;
    if (max_stack > 255u) max_stack = 255u;
    unsigned moved = src->count < amount ? src->count : amount;
    if (dst->count == 0) {
        /* An empty target takes what was asked for, capped at one full
           stack: a transfer moves, it never merges two half-stacks into an
           over-cap slot. Durability rides along, so moving a worn tool
           never repairs it. */
        if (moved > max_stack) moved = max_stack;
        dst->kind = src->kind;
        dst->id = src->id;
        dst->count = (uint8_t)moved;
        dst->durability = src->durability;
    } else if (dst->kind == src->kind && dst->id == src->id) {
        const unsigned room = max_stack - dst->count;
        if (moved > room) moved = room;
        dst->count = (uint8_t)(dst->count + moved);
    } else {
        /* A different stack in the way is not a merge: the caller swaps. */
        return 0;
    }
    src->count = (uint8_t)(src->count - moved);
    return moved;
}

void inv_swap_slots(InvSlot *slots, int a, int b) {
    if (!slots || a < 0 || b < 0 || a >= INV_SLOT_LIMIT ||
        b >= INV_SLOT_LIMIT || a == b)
        return;
    const InvSlot tmp = slots[a];
    slots[a] = slots[b];
    slots[b] = tmp;
}

/* Game-level pool access with the per-kind stack cap, so call sites never
   name a limit. Pure otherwise: callers own persistence marks and sounds. */
static unsigned inv_cap_for(uint8_t kind) {
    return inv_stack_limit(kind);
}

unsigned game_inv_count(const Game *game, uint8_t kind, uint8_t id) {
    if (!game) return 0;
    return inv_count(game->slots, kind, id);
}

unsigned game_inv_room(const Game *game, uint8_t kind, uint8_t id) {
    if (!game) return 0;
    return inv_room(game->slots, kind, id, inv_cap_for(kind));
}

unsigned game_inv_add(Game *game, uint8_t kind, uint8_t id, unsigned count) {
    if (!game) return count;
    return inv_add(game->slots, kind, id, count, inv_cap_for(kind));
}

unsigned game_inv_remove(Game *game, uint8_t kind, uint8_t id,
                         unsigned count) {
    if (!game) return 0;
    return inv_remove(game->slots, kind, id, count);
}

int game_find_block_slot(const Game *game, uint8_t block) {
    if (!game || block >= BLOCK_COUNT) return -1;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (game->slots[i].count > 0 &&
            game->slots[i].kind == RECIPE_BLOCK &&
            game->slots[i].id == block)
            return i;
    return -1;
}

/* A hotbar shortcut is live only while its slot holds a block stack; a
   consumed stack leaves an empty well rather than a dangling id. */
int game_hotbar_block(const Game *game, int hotbar_slot) {
    if (!game || hotbar_slot < 0 || hotbar_slot >= 9) return -1;
    const uint8_t bound = game->hotbar[hotbar_slot];
    if (bound >= INV_SLOT_LIMIT) return -1;
    const InvSlot *slot = &game->slots[bound];
    if (slot->count == 0 || slot->kind != RECIPE_BLOCK) return -1;
    return slot->id;
}

unsigned game_hotbar_count(const Game *game, int hotbar_slot) {
    if (!game || hotbar_slot < 0 || hotbar_slot >= 9) return 0;
    const uint8_t bound = game->hotbar[hotbar_slot];
    if (bound >= INV_SLOT_LIMIT) return 0;
    const InvSlot *slot = &game->slots[bound];
    if (slot->count == 0 || slot->kind != RECIPE_BLOCK) return 0;
    return slot->count;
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

/* Door halves: resolves either aimed half to the lower cell. Returns the
   door block id, or 0 when the cell is not a door. */
static uint8_t door_lower_at(Game *game, int x, int y, int z, int *lx, int *ly,
                             int *lz) {
    const uint8_t id = game_block(game, x, y, z);
    if (shape_kind(id) != SHAPE_KIND_DOOR) return 0;
    uint8_t meta = 0;
    if (game->world &&
        world_get_meta(game->world, x, y, z, &meta) == WORLD_ACCESS_OK &&
        (meta & SHAPE_META_DOOR_UPPER)) {
        if (y - 1 < 0) return 0;
        if (shape_kind(game_block(game, x, y - 1, z)) != SHAPE_KIND_DOOR)
            return 0;
        *lx = x;
        *ly = y - 1;
        *lz = z;
        return game_block(game, x, y - 1, z);
    }
    *lx = x;
    *ly = y;
    *lz = z;
    return id;
}

/* Sets the OPEN bit on both halves, preserving facing and upper marks. */
static void door_set_open(Game *game, int lx, int ly, int lz, int open) {
    for (int half = 0; half < 2; ++half) {
        const int y = ly + half;
        if (y < 0 || y >= WORLD_HEIGHT) continue;
        if (shape_kind(game_block(game, lx, y, lz)) != SHAPE_KIND_DOOR)
            continue;
        uint8_t meta = 0;
        if (game->world &&
            world_get_meta(game->world, lx, y, lz, &meta) != WORLD_ACCESS_OK)
            continue;
        const uint8_t next =
            open ? (uint8_t)(meta | SHAPE_META_DOOR_OPEN)
                 : (uint8_t)(meta & (uint8_t)~SHAPE_META_DOOR_OPEN);
        if (next != meta) {
            (void)game_set_meta(game, lx, y, lz, next);
            game->changed_blocks++;
        }
    }
    game_mark_persistent_change(game);
}

/* Signal level 0-15 at a cell: always-on sources and toggled inputs drive
   15, wire carries the level the sweep maintains in its low four bits, and
   a pressed plate drives 15. Exported because the deferred redstone rule
   (world_sim.c) attenuates through it; game_cell_is_powered is level > 0
   for the binary devices (doors, pistons, dispensers). */
static int game_vehicle_on_cell(const Game *game, int x, int y, int z);
int game_cell_power_level(const Game *game, int x, int y, int z) {
    if (!game) return 0;
    const uint8_t id = game_block(game, x, y, z);
    if (id == BLOCK_REDSTONE_TORCH_ON || id == BLOCK_REDSTONE_REPEATER_ON)
        return 15;
    /* Detector rails read their cart live: a hull standing on the cell
       drives 15, so no sweep state and nothing to persist. */
    if (id == BLOCK_DETECTOR_RAIL)
        return game_vehicle_on_cell(game, x, y, z) ? 15 : 0;
    if (id == BLOCK_LEVER || id == BLOCK_STONE_BUTTON ||
        id == BLOCK_REDSTONE_WIRE || id == BLOCK_WOOD_PRESSURE_PLATE ||
        id == BLOCK_STONE_PRESSURE_PLATE) {
        uint8_t meta = 0;
        if (!game->world ||
            world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
            return 0;
        if (id == BLOCK_REDSTONE_WIRE) return meta & 0xFu;
        return (meta & 0x1u) != 0 ? 15 : 0;
    }
    return 0;
}

/* 1 when the cell is currently delivering power: an always-on source, a
   toggled lever/button, a pressed plate, or a wire carrying any level.
   Exported because the deferred redstone rule (world_sim.c) and the door
   edge share the one definition of "powered". */
int game_cell_is_powered(const Game *game, int x, int y, int z) {
    return game_cell_power_level(game, x, y, z) > 0;
}

/* Redstone edge for doors, owned here because the OPEN bit helpers are
   static: a powered door opens and an unpowered one closes (either half's
   neighbours count), the era's rule for both wood and iron — wire does what
   the hand cannot on iron. */
void game_door_power_update(Game *game, int x, int y, int z) {
    if (!game || !game->world) return;
    int lx = x, ly = y, lz = z;
    if (door_lower_at(game, x, y, z, &lx, &ly, &lz) == 0) return;
    if (ly != y) return; /* upper half: the lower cell runs the pair once */
    static const int nd[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1},
                                 {0, 0, -1}, {0, 1, 0}, {0, -1, 0}};
    int powered = 0;
    for (int half = 0; half < 2 && !powered; ++half) {
        const int cy = ly + half;
        if (cy < 0 || cy >= WORLD_HEIGHT) continue;
        for (int d = 0; d < 6 && !powered; ++d)
            powered = game_cell_is_powered(game, lx + nd[d][0], cy + nd[d][1],
                                           lz + nd[d][2]);
    }
    uint8_t meta = 0;
    if (world_get_meta(game->world, lx, ly, lz, &meta) != WORLD_ACCESS_OK)
        return;
    const int open = (meta & SHAPE_META_DOOR_OPEN) != 0;
    if (powered && !open) door_set_open(game, lx, ly, lz, 1);
    else if (!powered && open) door_set_open(game, lx, ly, lz, 0);
}

/* Piston arm protocol, in the base meta: bits 0..1 face (0:-z, 1:+x, 2:+z,
   3:-x, the placement_facing order), bit 0x4 marks the arm out. */
#define PISTON_META_EXTENDED 0x4u
#define PISTON_PUSH_LIMIT 12

static void piston_face_dir(int facing, int *dx, int *dz) {
    *dx = facing == 1 ? 1 : (facing == 3 ? -1 : 0);
    *dz = facing == 2 ? 1 : (facing == 0 ? -1 : 0);
}

/* What an arm may shove: solid single-cell blocks only. Tile entities
   (chest, furnace, dispenser, spawner), two-cell doors and beds, the
   unbreakables and an arm that is out stay put. A retracted piston body may
   ride in a chain, like the era's (an extended one is anchored by its head). */
static int piston_pushable(uint8_t id) {
    if (!game_block_is_solid(id)) return 0;
    switch (id) {
    case BLOCK_BEDROCK:
    case BLOCK_OBSIDIAN:
    case BLOCK_CHEST:
    case BLOCK_FURNACE:
    case BLOCK_LIT_FURNACE:
    case BLOCK_DISPENSER:
    case BLOCK_MONSTER_SPAWNER:
    case BLOCK_PISTON_HEAD:
    case BLOCK_MOVING_BLOCK:
    case BLOCK_LOCKED_CHEST:
    case BLOCK_BED:
    case BLOCK_WOOD_DOOR:
    case BLOCK_IRON_DOOR:
        return 0;
    default:
        return 1;
    }
}

/* A piston body in a chain is movable only while its arm is in. */
static int piston_cell_pushable(Game *game, int x, int y, int z) {
    const uint8_t id = game_block(game, x, y, z);
    if (id == BLOCK_PISTON || id == BLOCK_STICKY_PISTON) {
        uint8_t meta = 0;
        if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
            return 0;
        return (meta & PISTON_META_EXTENDED) == 0;
    }
    return piston_pushable(id);
}

/* Breaking an extended base takes its arm with it (the head is unbreakable
   on its own, so the arm can never strand). */
static void remove_piston_head(Game *game, int x, int y, int z) {
    const uint8_t id = game_block(game, x, y, z);
    if (id != BLOCK_PISTON && id != BLOCK_STICKY_PISTON) return;
    uint8_t meta = 0;
    if (!game->world ||
        world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
        return;
    if ((meta & PISTON_META_EXTENDED) == 0) return;
    int dx = 0, dz = 0;
    piston_face_dir((int)(meta & 0x3u), &dx, &dz);
    if (game_block(game, x + dx, y, z + dz) == BLOCK_PISTON_HEAD) {
        (void)game_set_block(game, x + dx, y, z + dz, BLOCK_AIR);
        (void)game_set_meta(game, x + dx, y, z + dz, 0);
    }
}

/* Redstone edge for pistons: power extends the arm (shoving one pushable
   block when the path is air), silence retracts it (sticky drags the block
   back). Called by the redstone sweep; the tick marks the frame dirty. */
void game_piston_power_update(Game *game, int x, int y, int z) {
    if (!game || !game->world) return;
    const uint8_t id = game_block(game, x, y, z);
    if (id != BLOCK_PISTON && id != BLOCK_STICKY_PISTON) return;
    const int sticky = id == BLOCK_STICKY_PISTON;
    uint8_t meta = 0;
    if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
        return;
    int dx = 0, dz = 0;
    piston_face_dir((int)(meta & 0x3u), &dx, &dz);
    const int extended = (meta & PISTON_META_EXTENDED) != 0;
    static const int nd[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1},
                                 {0, 0, -1}, {0, 1, 0}, {0, -1, 0}};
    int powered = 0;
    for (int d = 0; d < 6 && !powered; ++d)
        powered = game_cell_is_powered(game, x + nd[d][0], y + nd[d][1],
                                       z + nd[d][2]);
    if (powered == extended) return;
    const int hx = x + dx, hz = z + dz;
    if (hx < 0 || hx >= WORLD_WIDTH || hz < 0 || hz >= WORLD_DEPTH) return;
    if (powered) {
        /* The era's chain: up to PISTON_PUSH_LIMIT blocks in a line move
           one cell together; a thirteenth block, an immovable one or the
           world edge in the line refuses the whole extension. */
        int n = 0;
        while (n <= PISTON_PUSH_LIMIT) {
            const int cx = hx + n * dx, cz = hz + n * dz;
            if (cx < 0 || cx >= WORLD_WIDTH || cz < 0 || cz >= WORLD_DEPTH)
                return;
            if (game_block(game, cx, y, cz) == BLOCK_AIR) break;
            if (!piston_cell_pushable(game, cx, y, cz)) return;
            ++n;
        }
        if (n > PISTON_PUSH_LIMIT) return;
        for (int i = n - 1; i >= 0; --i) {
            const int sx = hx + i * dx, sz = hz + i * dz;
            uint8_t cell_meta = 0;
            const uint8_t cell = game_block(game, sx, y, sz);
            if (world_get_meta(game->world, sx, y, sz, &cell_meta) !=
                WORLD_ACCESS_OK)
                cell_meta = 0;
            if (game_set_block(game, sx + dx, y, sz + dz, cell) !=
                WORLD_ACCESS_OK)
                return;
            (void)game_set_meta(game, sx + dx, y, sz + dz, cell_meta);
        }
        if (game_set_block(game, hx, y, hz, BLOCK_PISTON_HEAD) !=
            WORLD_ACCESS_OK)
            return;
        (void)game_set_meta(game, hx, y, hz, 0);
        (void)game_set_meta(game, x, y, z, (uint8_t)(meta | PISTON_META_EXTENDED));
    } else {
        (void)game_set_meta(game, x, y, z, (uint8_t)(meta & (uint8_t)~PISTON_META_EXTENDED));
        if (game_block(game, hx, y, hz) == BLOCK_PISTON_HEAD) {
            (void)game_set_block(game, hx, y, hz, BLOCK_AIR);
            (void)game_set_meta(game, hx, y, hz, 0);
            if (sticky) {
                const int px = hx + dx, pz = hz + dz;
                if (px >= 0 && px < WORLD_WIDTH && pz >= 0 &&
                    pz < WORLD_DEPTH) {
                    const uint8_t pulled = game_block(game, px, y, pz);
                    if (piston_cell_pushable(game, px, y, pz)) {
                        uint8_t pulled_meta = 0;
                        if (world_get_meta(game->world, px, y, pz,
                                           &pulled_meta) != WORLD_ACCESS_OK)
                            pulled_meta = 0;
                        if (game_set_block(game, hx, y, hz, pulled) ==
                            WORLD_ACCESS_OK) {
                            (void)game_set_meta(game, hx, y, hz, pulled_meta);
                            (void)game_set_block(game, px, y, pz, BLOCK_AIR);
                            (void)game_set_meta(game, px, y, pz, 0);
                        }
                    }
                }
            }
        }
    }
    game->changed_blocks++;
    game_mark_persistent_change(game);
}

/* Dispenser storage lives further below (beside the chest pane); the break
   path above needs it first, so the three helpers are prototyped here. */
static DispenserEntity *dispenser_at(Game *game, int x, int y, int z,
                                     int create);
static void dispenser_remove(Game *game, int x, int y, int z);
static void dispenser_spill(Game *game, const DispenserEntity *d);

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
            /* Magnet: inside twice the pickup radius a drop drifts toward
               the player instead of waiting to be stepped on, the way the
               era's drops do. Bounded acceleration and a per-component speed
               cap keep a far drop from slingshotting through the floor. */
            const float magnet = ITEM_ENTITY_MAGNET_RADIUS;
            const float mdist2 = dx * dx + dy * dy + dz * dz;
            if (mdist2 <= magnet * magnet && mdist2 > 0.0001f) {
                const float mdist = sqrtf(mdist2);
                const float pull = 14.0f * dt / mdist;
                /* Toward the player: dx points from the player to the drop,
                   so the acceleration takes the minus sign. */
                item->vx -= dx * pull;
                item->vy -= dy * pull;
                item->vz -= dz * pull;
                if (item->vx > 6.0f) item->vx = 6.0f;
                if (item->vx < -6.0f) item->vx = -6.0f;
                if (item->vy > 6.0f) item->vy = 6.0f;
                if (item->vy < -6.0f) item->vy = -6.0f;
                if (item->vz > 6.0f) item->vz = 6.0f;
                if (item->vz < -6.0f) item->vz = -6.0f;
            }
            const float radius = ITEM_ENTITY_PICKUP_RADIUS;
            if (dx * dx + dy * dy + dz * dz <= radius * radius) {
                const uint8_t before = item->count;
                const unsigned left = item_try_store(game, item);
                if (left >= before) continue; /* nothing fit: keep waiting */
                game_mark_persistent_change(game);
                game_audio(MINENANO_SOUND_PICKUP);
                if (left == 0) {
                    item->alive = 0;
                    continue;
                }
                item->count = (uint8_t)left;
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

/* Knockback feel: about half a block of travel (v^2/k style, v=5.4 and a
   drag of 11) plus a small hop when grounded. Beta 1.7.3 pushes the body on
   every mob hit; without it a fight reads as a health bar dropping in place. */
#define PLAYER_KNOCKBACK_SPEED 5.4f
#define PLAYER_KNOCKBACK_DRAG 11.0f
#define PLAYER_KNOCKBACK_HOP 3.2f

/* Difficulty scaling shared by both damage entry points. 0 = no damage
   (PEACEFUL, or a non-positive amount). */
static int damage_after_difficulty(const Game *game, int amount) {
    if (!game || amount <= 0) return 0;
    switch (game->settings.difficulty) {
        case DIFFICULTY_PEACEFUL:
            return 0;
        case DIFFICULTY_EASY:
            return amount / 3 + 1;
        case DIFFICULTY_HARD:
            return amount * 3 / 2;
        default:
            return amount;
    }
}

void game_damage_from_mob(Game *game, int amount) {
    const int scaled = damage_after_difficulty(game, amount);
    if (scaled > 0) (void)game_damage(game, scaled);
}

void game_damage_from_mob_at(Game *game, int amount, float sx, float sz) {
    if (!game) return;
    const int scaled = damage_after_difficulty(game, amount);
    if (scaled <= 0) return;
    /* A lethal hit respawns the body at the world spawn/bed, so there is no
       knockback to apply (the teleport owns the pose). */
    if (game_damage(game, scaled)) return;
    if (game->game_mode == GAME_MODE_CREATIVE) return;
    float dx = game->x - sx, dz = game->z - sz;
    float d = sqrtf(dx * dx + dz * dz);
    if (d < 0.0001f) {
        /* A hit from inside the body still has a direction: backwards along
           the look line, which is where the blow came from. */
        dx = -sinf(game->yaw);
        dz = -cosf(game->yaw);
        d = 1.0f;
    }
    game->knockback_x = dx / d * PLAYER_KNOCKBACK_SPEED;
    game->knockback_z = dz / d * PLAYER_KNOCKBACK_SPEED;
    if (game->grounded && !game->in_water) {
        game->vertical_velocity = PLAYER_KNOCKBACK_HOP;
        game->grounded = 0;
        game->fall_start_y = 0.0f;
    }
}

void game_apply_difficulty(Game *game) {
    if (!game) return;
    if (game->settings.difficulty >= DIFFICULTY_COUNT)
        game->settings.difficulty = DIFFICULTY_NORMAL;
    game->mobs.peaceful =
        game->settings.difficulty == DIFFICULTY_PEACEFUL ? 1 : 0;
}

/* Returns 1 when the hit killed and respawned the body. Callers that only
   care about the health change ignore the value; the mob path uses it to
   skip knockback on a respawn. */
int game_damage(Game *game, int amount) {
    if (amount <= 0 || game->health == 0) return 0;
    /* Creative players take no damage: falls, drowning and respawn are all
       routed through here. */
    if (game->game_mode == GAME_MODE_CREATIVE) return 0;
    /* Worn armor absorbs a fraction of the hit: the era scaled defense points
       into a percentage of the incoming damage, and every hit kept at least
       one point, so even a full diamond set never makes damage free. */
    {
        const int defense = game_armor_defense_total(game);
        if (defense > 0) {
            int reduced = amount - (amount * defense) / 25;
            if (reduced < 1) reduced = 1;
            amount = reduced;
        }
        /* Every damaging hit wears every worn piece by one; at zero the
           piece breaks off (defense drops with it, before the flash, so a
           hit that breaks the last piece still shows). */
        for (int i = 0; i < 4; ++i) {
            if (game->armor[i] == 0 || game->armor_durability[i] == 0)
                continue;
            if (game->armor_durability[i] > 1) {
                game->armor_durability[i]--;
            } else {
                game->armor_durability[i] = 0;
                game->armor[i] = 0;
                game_notify(game, STATUS_ARMOR_BROKE);
            }
        }
    }
    if (game->health > amount) game->health = (uint8_t)(game->health - amount);
    else game->health = 0;
    game->hurt_flash_timer = 0.35f;
    game_audio(MINENANO_SOUND_HURT);
    game_mark_persistent_change(game);
    if (game->health == 0) {
        /* Drop items on death in Survival mode */
        if (game->game_mode == GAME_MODE_SURVIVAL) {
            for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
                InvSlot *s = &game->slots[i];
                if (s->count > 0) {
                    if (s->kind == RECIPE_TOOL) {
                        (void)game_spawn_item_worn(game, s->kind, s->id, s->count,
                                                   game->x, game->y, game->z, s->durability);
                    } else {
                        (void)game_spawn_item(game, s->kind, s->id, s->count,
                                              game->x, game->y, game->z);
                    }
                    inv_clear_slot(game->slots, i);
                }
            }
            game_sync_hand(game);
        }
        /* Respawn reuses the shared recovery path so a spawn point that the
           terrain has since swallowed cannot embed the player again. */
        game->health = MAX_PLAYER_HEALTH;
        game->food = MAX_PLAYER_FOOD;
        game->air_timer = 0.0f;
        game->burn_timer = 0.0f;
        game->burn_acc = 0.0f;
        game->hazard_acc = 0.0f;
        game->grounded = 1;
        game->vertical_velocity = 0.0f;
        game->fall_start_y = 0.0f;
        /* A respawn owns the pose: a push still in flight from the fatal blow
           must not drag the fresh body away from the bed. */
        game->knockback_x = 0.0f;
        game->knockback_z = 0.0f;
        /* Death unseats the rider: the hull stays where it was, the body
           wakes on foot. */
        game->riding = 0;
        /* A bed is the respawn anchor: wake at the bed, not wherever the body
           fell, if the player ever slept in one. Without a bed the era
           returns to the world spawn, never to the corpse. Either way the
           destination window streams like a load first: the body may have
           died an ocean away from where it wakes. */
        if (game->has_bed_spawn) {
            game->x = (float)game->bed_x + 0.5f;
            game->z = (float)game->bed_z + 0.5f;
            game->y = (float)game->bed_y + 1.5f;
            world_request_window(game->world,
                                 game->bed_x >> 4, game->bed_z >> 4);
        } else {
            world_request_window(game->world, WORLD_CHUNKS_X / 2,
                                 WORLD_CHUNKS_Z / 2);
            game->needs_spawn_search = 1;
        }
        game->needs_pose_recovery = 1;
        game->world_ready = 0;
        /* A death toast must describe a death: "NEW WORLD" here read as if the
           world had just been created. */
        game_notify(game, STATUS_RESPAWNED);
        return 1;
    }
    return 0;
}

/* Best-effort sound effects: main.c hands the game the platform beeper at
   boot (see platform/rg_nano/audio.h); every harness leaves it NULL and stays
   silent. One call site per event so a sound can never double-fire. */
static void (*game_audio_cb)(int) = NULL;
static void (*game_audio_vol_cb)(int, unsigned) = NULL;

void game_set_audio(void (*cb)(int)) {
    game_audio_cb = cb;
}

void game_set_audio_vol(void (*cb)(int, unsigned)) {
    game_audio_vol_cb = cb;
}

static void game_audio(int sound) {
    if (game_audio_cb && sound >= 0 && sound < MINENANO_SOUND_COUNT)
        game_audio_cb(sound);
}

/* Positional sound: full volume inside 8 blocks, linear falloff to silence
   at 24, mute beyond. The driver has no mixer, so distance is volume steps
   on one voice, never panning. Melee-range events use game_audio (full):
   this is for blasts, shots and struck mobs. Without a volume callback
   (every harness) it degrades to the full-volume call, which is itself a
   no-op there. */
static void game_audio_at(Game *game, int sound, float x, float y, float z) {
    if (!game) return;
    if (sound < 0 || sound >= MINENANO_SOUND_COUNT) return;
    const float dx = x - game->x, dy = y - game->y, dz = z - game->z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 >= 24.0f * 24.0f) return;
    if (d2 <= 8.0f * 8.0f || !game_audio_vol_cb) {
        game_audio(sound);
        return;
    }
    const float d = sqrtf(d2);
    const unsigned vol = (unsigned)(255.0f * (24.0f - d) / 16.0f);
    game_audio_vol_cb(sound, vol > 255u ? 255u : vol);
}

void game_play_sound_at(Game *game, int sound, float x, float y, float z) {
    game_audio_at(game, sound, x, y, z);
}

/* Break and step read differently by material: timber thuds, sand hisses,
   foliage rustles, stone cracks. One classifier, so every call site agrees
   about which class a block belongs to; the driver owns what each class
   actually sounds like. */
enum { SFX_CLASS_STONE = 0, SFX_CLASS_WOOD, SFX_CLASS_SAND, SFX_CLASS_GRASS };

static int block_sound_class(uint8_t id) {
    if (id == BLOCK_WOOD || id == BLOCK_BIRCH_WOOD || id == BLOCK_SPRUCE_WOOD ||
        id == BLOCK_PLANKS || id == BLOCK_FENCE || id == BLOCK_WOOD_STAIRS ||
        id == BLOCK_CHEST || id == BLOCK_CRAFTING_TABLE ||
        id == BLOCK_BOOKSHELF || id == BLOCK_LADDER || id == BLOCK_WOOD_DOOR ||
        id == BLOCK_TRAPDOOR || id == BLOCK_STANDING_SIGN ||
        id == BLOCK_WALL_SIGN || id == BLOCK_WOOD_PRESSURE_PLATE ||
        id == BLOCK_JUKEBOX || id == BLOCK_NOTE_BLOCK)
        return SFX_CLASS_WOOD;
    if (id == BLOCK_SAND || id == BLOCK_GRAVEL || id == BLOCK_SOUL_SAND ||
        id == BLOCK_CLAY)
        return SFX_CLASS_SAND;
    if (id == BLOCK_GRASS || id == BLOCK_LEAVES || id == BLOCK_BIRCH_LEAVES ||
        id == BLOCK_SPRUCE_LEAVES || id == BLOCK_TALL_GRASS ||
        id == BLOCK_DANDELION || id == BLOCK_ROSE || id == BLOCK_CROPS ||
        id == BLOCK_FARMLAND || id == BLOCK_SAPLING || id == BLOCK_DEAD_BUSH ||
        id == BLOCK_WOOL || id == BLOCK_CACTUS || id == BLOCK_SUGAR_CANE)
        return SFX_CLASS_GRASS;
    return SFX_CLASS_STONE;
}

static int material_break_sound(uint8_t block) {
    switch (block_sound_class(block)) {
        case SFX_CLASS_WOOD: return MINENANO_SOUND_BREAK_WOOD;
        case SFX_CLASS_SAND: return MINENANO_SOUND_BREAK_SAND;
        case SFX_CLASS_GRASS: return MINENANO_SOUND_BREAK_GRASS;
        default: return MINENANO_SOUND_BREAK_STONE;
    }
}

static int material_step_sound(uint8_t block) {
    switch (block_sound_class(block)) {
        case SFX_CLASS_WOOD: return MINENANO_SOUND_STEP_WOOD;
        case SFX_CLASS_SAND: return MINENANO_SOUND_STEP_SAND;
        case SFX_CLASS_GRASS: return MINENANO_SOUND_STEP_GRASS;
        default: return MINENANO_SOUND_STEP_STONE;
    }
}

/* Mob terrain queries against the live window. UNLOADED and OUTSIDE both read
   as "not ground, blocks movement", mirroring the rule the player lives by:
   mobs never walk into a chunk that is not there. */
static int mob_world_solid(void *ctx, int x, int y, int z) {
    const Game *game = (const Game *)ctx;
    uint8_t id = BLOCK_AIR;
    if (!game || !game->world) return 2;
    const WorldAccess access = world_get_block(game->world, x, y, z, &id);
    if (access != WORLD_ACCESS_OK) return 2;
    return game_block_is_solid(id) ? 1 : 0;
}

/* Water test for the mob pool: bodies float and land soft in the drink. */
static int game_mob_water(void *ctx, int x, int y, int z) {
    const Game *game = (const Game *)ctx;
    uint8_t id = BLOCK_AIR;
    if (!game || !game->world) return 0;
    if (world_get_block(game->world, x, y, z, &id) != WORLD_ACCESS_OK)
        return 0;
    return id == BLOCK_WATER || id == BLOCK_FLOWING_WATER;
}

/* Exact clearance for one mobile body box: a full cube blocks its whole cell,
   a partial shape only its own boxes, so a mob walks into the open half of a
   slab's cell, is stopped by a fence post rather than by its cell, and can be
   settled onto a slab by the caller's landing search. Same rule as the
   player's own clear_player_at, with the body's vertical span shrunk by the
   same 0.02 so a body resting exactly on a surface reads clear rather than
   marginally inside it. Unloaded and outside cells block: mobs never enter a
   chunk that is not there. */
static int game_mob_box_free(void *ctx, float min_x, float min_y, float min_z,
                             float max_x, float max_y, float max_z) {
    const Game *game = (const Game *)ctx;
    if (!game || !game->world) return 0;
    const float lo_y = min_y + 0.02f;
    const float hi_y = max_y - 0.02f;
    const int bottom = minenano_floorf(lo_y);
    const int top = minenano_floorf(hi_y);
    if (bottom < 0 || top >= WORLD_HEIGHT) return 0;
    const int bx0 = minenano_floorf(min_x), bx1 = minenano_floorf(max_x);
    const int bz0 = minenano_floorf(min_z), bz1 = minenano_floorf(max_z);
    for (int bx = bx0; bx <= bx1; ++bx) {
        for (int bz = bz0; bz <= bz1; ++bz) {
            for (int y = bottom; y <= top; ++y) {
                uint8_t id = BLOCK_AIR;
                if (world_get_block(game->world, bx, y, bz, &id) !=
                    WORLD_ACCESS_OK)
                    return 0;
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
                    if (max_x > (float)bx + b->x0 &&
                        min_x < (float)bx + b->x1 &&
                        hi_y > (float)y + b->y0 &&
                        lo_y < (float)y + b->y1 &&
                        max_z > (float)bz + b->z0 &&
                        min_z < (float)bz + b->z1)
                        return 0;
                }
            }
        }
    }
    return 1;
}

/* Defined with the break/drop path below; mob loot rolls on it. */
static uint32_t block_drop_roll(const Game *game, int x, int y, int z);

/* Mob line-of-sight against the live window: the segment is sampled every
   quarter block and only opaque full cubes block it, so mobs see through
   water, leaves, glass gaps and plants but never through walls or terrain.
   Unloaded cells read as blocked (no confirmed sight). Endpoints are
   excluded: the mob's eye and the player's eye are passable by
   construction. */
static int game_mob_los(void *ctx, float x0, float y0, float z0, float x1,
                        float y1, float z1) {
    const Game *game = (const Game *)ctx;
    if (!game || !game->world) return 0;
    const float dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!(dist > 0.001f)) return 1;
    const int steps = (int)(dist / 0.25f) + 1;
    for (int i = 1; i < steps; ++i) {
        const float t = (float)i / (float)steps;
        uint8_t id = BLOCK_AIR;
        if (world_get_block(game->world,
                            minenano_floorf(x0 + dx * t),
                            minenano_floorf(y0 + dy * t),
                            minenano_floorf(z0 + dz * t),
                            &id) != WORLD_ACCESS_OK)
            return 0;
        if (id != BLOCK_AIR && game_block_is_solid(id) && shape_is_full(id))
            return 0;
    }
    return 1;
}

/* Mob loot lives here, not in mobs.c: the module reports which kind died
   and where, and the game maps that onto the item vocabulary. */
static void game_mob_drop(void *ctx, uint8_t mob_kind, float x, float y,
                          float z) {
    Game *game = (Game *)ctx;
    if (!game) return;
    const uint32_t roll = block_drop_roll(game, (int)x, (int)y, (int)z);
    if (mob_kind == MOB_KIND_PIG) {
        game_spawn_item(game, RECIPE_MATERIAL, ITEM_PORK,
                        (uint8_t)(1u + ((roll >> 8) & 1u)), x, y, z);
    } else if (mob_kind == MOB_KIND_SHEEP) {
        game_spawn_item(game, RECIPE_BLOCK, BLOCK_WOOL, 1, x, y, z);
    } else if (mob_kind == MOB_KIND_ZOMBIE) {
        const uint8_t count = (uint8_t)((roll >> 8) % 3u);
        if (count > 0)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_FEATHER, count, x, y, z);
    } else if (mob_kind == MOB_KIND_SKELETON) {
        const uint8_t arrows = (uint8_t)((roll >> 8) % 3u);
        const uint8_t bones = (uint8_t)((roll >> 16) % 3u);
        if (arrows > 0)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_ARROW, arrows, x, y, z);
        if (bones > 0)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_BONE, bones, x, y, z);
    } else if (mob_kind == MOB_KIND_CREEPER) {
        const uint8_t count = (uint8_t)((roll >> 8) % 3u);
        if (count > 0)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_SULPHUR, count, x, y, z);
    } else if (mob_kind == MOB_KIND_COW) {
        const uint8_t count = (uint8_t)(1u + ((roll >> 8) % 3u));
        game_spawn_item(game, RECIPE_MATERIAL, ITEM_LEATHER, count, x, y, z);
    } else if (mob_kind == MOB_KIND_CHICKEN) {
        const uint8_t count = (uint8_t)(1u + ((roll >> 8) % 2u));
        game_spawn_item(game, RECIPE_MATERIAL, ITEM_FEATHER, count, x, y, z);
    } else if (mob_kind == MOB_KIND_SPIDER) {
        const uint8_t count = (uint8_t)((roll >> 8) % 3u);
        if (count > 0)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_STRING, count, x, y, z);
    } else if (mob_kind == MOB_KIND_GHAST) {
        /* Gunpowder plus the tear itself: sulphur flies 0-2 like the
           creeper's share, and a tear falls 0-1 beside it. */
        const uint8_t powder = (uint8_t)((roll >> 8) % 3u);
        if (powder > 0)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_SULPHUR, powder, x, y,
                            z);
        if (((roll >> 16) % 2u) == 0u)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_GHAST_TEAR, 1, x, y,
                            z);
    } else if (mob_kind == MOB_KIND_ZOMBIE_PIGMAN) {
        /* Gold, rarely: one ingot in eight kills, deterministic per spot. */
        if (((roll >> 8) % 8u) == 0u)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_GOLD_INGOT, 1, x, y,
                            z);
    } else if (mob_kind == MOB_KIND_SLIME_SMALL) {
        const uint8_t count = (uint8_t)((roll >> 8) % 3u);
        if (count > 0)
            game_spawn_item(game, RECIPE_MATERIAL, ITEM_SLIMEBALL, count, x,
                            y, z);
    } else if (mob_kind == MOB_KIND_SLIME_BIG) {
        /* Big slimes split instead of dropping; the small ones pay. */
    }
}

/* A ghast's fireball: straight, slow and burning. It leaves the mouth
   toward where the player stood, flies level (no drop — it is not an
   arrow), and bursts on terrain, flesh or the player: the terrain half
   reuses the creeper's tear, the flesh half is game_damage in blast
   radius, and the voice is the blast at distance. */
static void game_mob_fireball(void *ctx, float x, float y, float z, float tx,
                              float ty, float tz) {
    Game *game = (Game *)ctx;
    if (!game) return;
    for (int i = 0; i < ARROW_LIMIT; ++i) {
        if (game->arrows[i].alive) continue;
        ArrowEntity *a = &game->arrows[i];
        float dx = tx - x, dy = ty - y, dz = tz - z;
        const float len = sqrtf(dx * dx + dy * dy + dz * dz);
        if (!(len > 0.1f)) return;
        dx /= len;
        dy /= len;
        dz /= len;
        const float speed = 10.0f;
        a->x = x;
        a->y = y;
        a->z = z;
        a->vx = dx * speed;
        a->vy = dy * speed;
        a->vz = dz * speed;
        a->age = 0.0f;
        a->hostile = 1;
        a->projectile = PROJECTILE_FIREBALL;
        a->alive = 1;
        game_audio_at(game, MINENANO_SOUND_SHOOT, x, y, z);
        return;
    }
}
/* A skeleton’s arrow: the projectile lives here because the arrow pool, the
   flight and the player hit-test do. It leaves from the skeleton’s eye toward
   the player’s feet-box centre, with the same ballistics as the player’s own
   shots (14 m/s² drop, substepped collision), so a shot over a cliff lands
   short and a shot at the floor hits the floor. */
static void game_mob_shot(void *ctx, float x, float y, float z, float tx,
                          float ty, float tz) {
    Game *game = (Game *)ctx;
    if (!game) return;
    for (int i = 0; i < ARROW_LIMIT; ++i) {
        if (game->arrows[i].alive) continue;
        ArrowEntity *a = &game->arrows[i];
        float dx = tx - x, dy = (ty - y) + 0.9f, dz = tz - z;
        const float len = sqrtf(dx * dx + dy * dy + dz * dz);
        if (!(len > 0.1f)) return;
        dx /= len;
        dy /= len;
        dz /= len;
        /* Lead the shot upward: the muzzle is horizontal at the eye, and the
           drop over a real cross-map distance is what separates a hit from a
           shaft in the dirt. One shot of lead, not a solver. */
        const float speed = 20.0f;
        a->x = x;
        a->y = y;
        a->z = z;
        a->vx = dx * speed;
        a->vy = dy * speed + 0.10f * len;
        a->vz = dz * speed;
        a->age = 0.0f;
        a->hostile = 1;
        a->projectile = PROJECTILE_MOB_ARROW;
        a->alive = 1;
        game_audio_at(game, MINENANO_SOUND_SHOOT, x, y, z);
        return;
    }
}

/* A creeper's fuse lighting: hissed positionally so a close creeper warns
   before it tears the terrain out. The blast itself still plays through
   game_mob_explode. */
static void game_mob_fuse(void *ctx, float x, float y, float z) {
    Game *game = (Game *)ctx;
    if (!game) return;
    game_audio_at(game, MINENANO_SOUND_FUSE, x, y, z);
}

/* Lights a TNT block: the fuse starts and the block is left standing where it
   is. Refused (0) when the cell is not TNT, when it is already lit, or when
   every fuse slot is taken — the caller reports the refusal and the flint is
   not spent. */
static int tnt_prime(Game *game, int x, int y, int z) {
    if (!game || !game->world) return 0;
    if (game_block(game, x, y, z) != BLOCK_TNT) return 0;
    for (int i = 0; i < PRIMED_TNT_LIMIT; ++i) {
        PrimedTnt *p = &game->primed_tnt[i];
        if (p->fuse <= 0.0f) continue;
        if (p->x == x && p->y == y && p->z == z) return 0;   /* already lit */
    }
    for (int i = 0; i < PRIMED_TNT_LIMIT; ++i) {
        PrimedTnt *p = &game->primed_tnt[i];
        if (p->fuse > 0.0f) continue;
        p->x = x;
        p->y = y;
        p->z = z;
        p->fuse = TNT_FUSE_SECONDS;
        return 1;
    }
    return 0;   /* fuse pool full: nothing lit, nothing spent */
}

/* Fire reaching a TNT block lights its fuse (world_sim.c's burn rolls). */
int game_ignite_tnt(Game *game, int x, int y, int z) {
    return tnt_prime(game, x, y, z);
}

/* A creeper's blast tears the terrain out. The hole is a sphere around the
   detonation point, hollowed through game_set_block so sand falls, leaves
   decay and a trunk's canopy follows the trunk — the same follow-ups as a
   pickaxe. Blocks with no drop value are removed without a drop (air, liquids
   and the fluid that the explosion itself pushed); the rest breaks like a
   break, minus the tool, because the blast is not a harvest. */
static void game_mob_explode(void *ctx, float x, float y, float z,
                             float radius) {
    Game *game = (Game *)ctx;
    if (!game || !game->world || !(radius > 0.0f)) return;
    const int cx = minenano_floorf(x), cy = minenano_floorf(y),
              cz = minenano_floorf(z);
    const int r = (int)(radius + 1.0f);
    const float r2 = radius * radius;
    int touched = 0;
    for (int dx = -r; dx <= r; ++dx) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dz = -r; dz <= r; ++dz) {
                const float fx = (float)dx + 0.5f, fz = (float)dz + 0.5f;
                const float fy = (float)dy + 0.5f;
                if (fx * fx + fy * fy + fz * fz > r2) continue;
                const int bx = cx + dx, by = cy + dy, bz = cz + dz;
                if (by < 0 || by >= WORLD_HEIGHT) continue;
                const uint8_t id = game_block(game, bx, by, bz);
                /* A blast lights TNT instead of erasing it: a chain is one
                   fuse per block and Beta's behaviour, and it costs nothing
                   more than the ordinary tear below. */
                if (id == BLOCK_TNT) {
                    (void)tnt_prime(game, bx, by, bz);
                    continue;
                }
                if (id == BLOCK_AIR || id == BLOCK_BEDROCK ||
                    !game_block_is_solid(id))
                    continue;
                /* The blast tears, it does not mine: no tier check, no tool
                   wear, no harvest. Anything that falls out of the hole is a
                   consequence of the hole, not a reward for it. */
                if (game_set_block(game, bx, by, bz, BLOCK_AIR) !=
                    WORLD_ACCESS_OK)
                    continue;
                (void)game_set_meta(game, bx, by, bz, 0);
                emit_break_particles(game, id, bx, by, bz,
                                     BREAK_PARTICLES_PER_BREAK / 2);
                touched = 1;
            }
        }
    }
    if (touched) {
        game_audio_at(game, MINENANO_SOUND_EXPLODE, x, y, z);
        game->changed_blocks++;
        game_mark_persistent_change(game);
    }
}

/* Ages the lit fuses and lets each blast go when its four seconds are up. The
   block is still there to blow up unless it was mined meanwhile, in which case
   the block that vanished cancels its own blast instead of detonating air. */
static void tnt_tick(Game *game, float dt) {
    if (!game || !game->world || dt <= 0.0f) return;
    for (int i = 0; i < PRIMED_TNT_LIMIT; ++i) {
        PrimedTnt *p = &game->primed_tnt[i];
        if (p->fuse <= 0.0f) continue;
        p->fuse -= dt;
        if (p->fuse > 0.0f) continue;
        p->fuse = 0.0f;
        if (game_block(game, p->x, p->y, p->z) != BLOCK_TNT) continue;
        const float cx = (float)p->x + 0.5f;
        const float cy = (float)p->y + 0.5f;
        const float cz = (float)p->z + 0.5f;
        /* Remove the charge first: the blast below re-lights any TNT it
           touches (the chain), so leaving the detonating block in place
           would re-prime itself and never clear. */
        if (game_set_block(game, p->x, p->y, p->z, BLOCK_AIR) ==
            WORLD_ACCESS_OK) {
            (void)game_set_meta(game, p->x, p->y, p->z, 0);
            game->changed_blocks++;
            game_mark_persistent_change(game);
        }
        game_mob_explode(game, cx, cy, cz, TNT_BLAST_RADIUS);
        /* TNT, unlike a creeper, is the player's own device: standing next to
           it hurts. Same falloff shape as the ghast's burst, with TNT's own
           radius and cap — point blank hits for 14. */
        const float pdx = cx - game->x;
        const float pdy = cy - (game->y - 1.0f);
        const float pdz = cz - game->z;
        const float pd = sqrtf(pdx * pdx + pdy * pdy + pdz * pdz);
        const float blast = TNT_BLAST_RADIUS + 2.5f;
        if (pd < blast) {
            int dmg = (int)(14.0f * (1.0f - pd / blast)) + 1;
            if (dmg > 14) dmg = 14;
            game_damage(game, dmg);
        }
    }
}

/* The kind's own voice, or 0 for the silent ones (creepers speak only with
   the fuse). */
static int mob_voice_sound(uint8_t kind) {
    switch (kind) {
    case MOB_KIND_PIG: return MINENANO_SOUND_PIG;
    case MOB_KIND_COW: return MINENANO_SOUND_COW;
    case MOB_KIND_SHEEP: return MINENANO_SOUND_SHEEP;
    case MOB_KIND_CHICKEN: return MINENANO_SOUND_CHICKEN;
    case MOB_KIND_ZOMBIE: return MINENANO_SOUND_ZOMBIE;
    case MOB_KIND_SKELETON: return MINENANO_SOUND_SKELETON;
    case MOB_KIND_SPIDER: return MINENANO_SOUND_SPIDER;
    case MOB_KIND_GHAST: return MINENANO_SOUND_GHAST;
    case MOB_KIND_ZOMBIE_PIGMAN: return MINENANO_SOUND_PIGMAN;
    case MOB_KIND_SLIME_SMALL:
    case MOB_KIND_SLIME_BIG: return MINENANO_SOUND_SLIME;
    default: return -1;
    }
}

static uint32_t particle_spawn_salt(const Game *game, int x, int y, int z,
                                    int slot);

/* Death puff: a few grey wisps where the body stood, the era's poof. */
static void emit_death_puff(Game *game, float x, float y, float z) {
    for (int i = 0; i < 6; ++i) {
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
        const uint32_t salt = particle_spawn_salt(game, (int)x, (int)y, (int)z,
                                                  slot + 131 + i * 17);
        memset(particle, 0, sizeof(*particle));
        const float angle = (float)i * 1.0471976f + (float)(salt & 7u) * 0.1f;
        particle->x = x + sinf(angle) * 0.25f;
        particle->y = y + (float)((salt >> 3) & 7u) * 0.08f;
        particle->z = z + cosf(angle) * 0.25f;
        particle->vx = sinf(angle) * 0.9f;
        particle->vy = 0.5f + (float)((salt >> 6) & 3u) * 0.2f;
        particle->vz = cosf(angle) * 0.9f;
        particle->lifetime = 0.7f + (float)((salt >> 9) & 3u) * 0.1f;
        particle->smoke = 1;
        particle->alive = 1;
    }
}

/* A mob speaking: idle calls and hurt cries use the kind's voice; the
   voiceless (creepers) fall back to the plain struck-mob thud when hurt.
   Deaths add the puff. All positional, so a far cow is a far moo. */
static void game_mob_voice(void *ctx, uint8_t mob_kind, uint8_t event,
                           float x, float y, float z) {
    Game *game = (Game *)ctx;
    if (!game) return;
    int sound = mob_voice_sound(mob_kind);
    if (sound < 0) {
        if (event == MOB_VOICE_IDLE) return;
        sound = MINENANO_SOUND_MOB_HURT;
    }
    game_audio_at(game, sound, x, y, z);
    if (event == MOB_VOICE_DEATH) emit_death_puff(game, x, y - 0.2f, z);
}

/* A sheared sheep finishing its graze eats the grass under it (the cell
   becomes dirt) and regrows its fleece. */
static int game_mob_graze(void *ctx, int x, int y, int z) {
    Game *game = (Game *)ctx;
    if (!game || game_block(game, x, y, z) != BLOCK_GRASS) return 0;
    if (game_set_block(game, x, y, z, BLOCK_DIRT) != WORLD_ACCESS_OK) return 0;
    game->changed_blocks++;
    game_mark_persistent_change(game);
    return 1;
}

static MobObserver game_mob_observer(Game *game) {
    MobObserver obs;
    obs.los = game_mob_los;
    obs.los_ctx = game;
    obs.drop = game_mob_drop;
    obs.drop_ctx = game;
    obs.shot = game_mob_shot;
    obs.shot_ctx = game;
    obs.explode = game_mob_explode;
    obs.explode_ctx = game;
    obs.fireball = game_mob_fireball;
    obs.fireball_ctx = game;
    obs.fuse = game_mob_fuse;
    obs.fuse_ctx = game;
    obs.voice = game_mob_voice;
    obs.voice_ctx = game;
    obs.graze = game_mob_graze;
    obs.graze_ctx = game;
    return obs;
}
/* Night follows the renderer's sun exactly: sky.c builds the sun direction
   from angle = (day_phase - 0.25) * 2*pi and calls "below the horizon" night
   (smoothstep(-0.18, 0.12) on the height). A mob gate needs a boolean, so it
   uses the same angle and treats sun_height < -0.05 as night — the sky is
   already within a few percent of full dark there. */
static int game_is_night(const Game *game) {
    const float angle = (game->day_phase - 0.25f) * 6.2831853f;
    return sinf(angle) < -0.05f;
}

/* Light byte for the spawn rules and sunburn ((sky << 4) | block, -1 when
   the column is not resident: an unreadable cell never refuses). */
static int game_mob_light(void *ctx, int x, int y, int z) {
    const Game *game = (const Game *)ctx;
    uint8_t byte = 0;
    if (!game || !game->world ||
        world_get_light(game->world, x, y, z, &byte) != WORLD_ACCESS_OK)
        return -1;
    return (int)byte;
}

/* Biome id for the pasture rule (-1 when the column is not resident). */
static int game_mob_biome(void *ctx, int x, int z) {
    const Game *game = (const Game *)ctx;
    uint8_t biome = 0;
    if (!game || !game->world ||
        world_get_biome(game->world, x, z, &biome) != WORLD_ACCESS_OK)
        return -1;
    return (int)biome;
}

/* --- The Nether: portal frames, ignition and travel ------------------ */

/* Nether generation identity: the overworld seed xored (stable, distinct)
   under its own generator version, so region records stamped by one
   dimension read back as missing in the other. */
#define NETHER_PORTAL_TIME 4.0f

static uint32_t nether_seed(const Game *game) {
    return game->seed ^ NETHER_SEED_XOR;
}

/* Is (x, y, z) inside the 2x3 interior of a valid 4x5 obsidian frame?
   Orientation 0: the interior spans x (portal faces +-z); 2: it spans z
   (faces +-x). The full 14-cell ring must be obsidian; the interior must
   be air or portal already. Six placements cover every cell of the 2x3. */
static int portal_frame_origin(Game *game, int x, int y, int z, int *ox,
                               int *oy, int *oz, int *axis) {
    static const int QX[6] = {-1, -1, -1, 0, 0, 0};
    static const int QY[6] = {-2, -1, 0, -2, -1, 0};
    for (int a = 0; a < 2; ++a) {
        const int along_x = a == 0;
        for (int c = 0; c < 6; ++c) {
            const int px = x + (along_x ? QX[c] : 0);
            const int py = y + QY[c];
            const int pz = z + (along_x ? 0 : QX[c]);
            int ok = 1;
            for (int iy = 0; iy < 3 && ok; ++iy) {
                for (int ix = 0; ix < 2 && ok; ++ix) {
                    const int cx = px + (along_x ? ix : 0);
                    const int cz = pz + (along_x ? 0 : ix);
                    const uint8_t id = game_block(game, cx, py + iy, cz);
                    if (id != BLOCK_AIR && id != BLOCK_NETHER_PORTAL)
                        ok = 0;
                }
            }
            if (!ok) continue;
            for (int ry = -1; ry <= 3 && ok; ++ry) {
                for (int rx = -1; rx <= 2 && ok; ++rx) {
                    const int edge =
                        ry == -1 || ry == 3 || rx == -1 || rx == 2;
                    if (!edge) continue;
                    const int cx = px + (along_x ? rx : 0);
                    const int cz = pz + (along_x ? 0 : rx);
                    if (game_block(game, cx, py + ry, cz) != BLOCK_OBSIDIAN)
                        ok = 0;
                }
            }
            if (!ok) continue;
            *ox = px;
            *oy = py;
            *oz = pz;
            *axis = along_x ? 0 : 2;
            return 1;
        }
    }
    return 0;
}

/* Flint struck inside a valid frame lights the crossing: the 2x3 fills
   with portal. Returns 1 on ignition (the steel spends). */
static int portal_ignite(Game *game, int x, int y, int z) {
    int ox = 0, oy = 0, oz = 0, axis = 0;
    if (!portal_frame_origin(game, x, y, z, &ox, &oy, &oz, &axis))
        return 0;
    const int along_x = axis == 0;
    for (int iy = 0; iy < 3; ++iy) {
        for (int ix = 0; ix < 2; ++ix) {
            const int cx = ox + (along_x ? ix : 0);
            const int cz = oz + (along_x ? 0 : ix);
            if (game_set_block(game, cx, oy + iy, cz, BLOCK_NETHER_PORTAL) ==
                WORLD_ACCESS_OK)
                (void)game_set_meta(game, cx, oy + iy, cz, 0);
        }
    }
    game->changed_blocks++;
    game_mark_persistent_change(game);
    game_notify(game, STATUS_PORTAL_LIT);
    return 1;
}

/* The flint hook: a strike inside obsidian lights the crossing instead of
   a fire. Called before the fire rule in use_flint. */
static int try_portal_ignite(Game *game, int x, int y, int z) {
    return portal_ignite(game, x, y, z);
}

/* --- Dimension travel ------------------------------------------------- */

/* The linked portal network: every crossing records where it left and where
   it landed, and the next crossing reuses a recorded twin (or a standing
   frame near the mapped point) instead of building a fresh arrival ring.
   Links are waypoints, not blocks: mining a frame out leaves its record,
   and the next crossing then builds again at the mapped point. */
static int portal_link_find_ow(const Game *game, int ox, int oz) {
    if (!game) return -1;
    for (int i = 0; i < game->portal_link_count; ++i) {
        if (game->portal_links[i].ox == ox && game->portal_links[i].oz == oz)
            return i;
    }
    return -1;
}

static int portal_link_find_ne(const Game *game, int nx, int nz) {
    if (!game) return -1;
    for (int i = 0; i < game->portal_link_count; ++i) {
        if (game->portal_links[i].nx == nx && game->portal_links[i].nz == nz)
            return i;
    }
    return -1;
}

static void portal_link_record(Game *game, int ox, int oy, int oz, int nx,
                               int ny, int nz) {
    if (!game) return;
    const int by_ow = portal_link_find_ow(game, ox, oz);
    if (by_ow >= 0) {
        game->portal_links[by_ow].nx = (int16_t)nx;
        game->portal_links[by_ow].ny = (int16_t)ny;
        game->portal_links[by_ow].nz = (int16_t)nz;
        return;
    }
    const int by_ne = portal_link_find_ne(game, nx, nz);
    if (by_ne >= 0) {
        game->portal_links[by_ne].ox = (int16_t)ox;
        game->portal_links[by_ne].oy = (int16_t)oy;
        game->portal_links[by_ne].oz = (int16_t)oz;
        return;
    }
    if (game->portal_link_count < PORTAL_LINK_LIMIT) {
        PortalLink *link = &game->portal_links[game->portal_link_count++];
        link->ox = (int16_t)ox;
        link->oy = (int16_t)oy;
        link->oz = (int16_t)oz;
        link->nx = (int16_t)nx;
        link->ny = (int16_t)ny;
        link->nz = (int16_t)nz;
        return;
    }
    /* Full: evict the link whose overworld end is farthest from the new
       one. Deterministic, and the active region keeps its twins. */
    int victim = 0, best = -1;
    for (int i = 0; i < PORTAL_LINK_LIMIT; ++i) {
        const int dx = (int)game->portal_links[i].ox - ox;
        const int dz = (int)game->portal_links[i].oz - oz;
        const int d2 = dx * dx + dz * dz;
        if (d2 > best) {
            best = d2;
            victim = i;
        }
    }
    game->portal_links[victim].ox = (int16_t)ox;
    game->portal_links[victim].oy = (int16_t)oy;
    game->portal_links[victim].oz = (int16_t)oz;
    game->portal_links[victim].nx = (int16_t)nx;
    game->portal_links[victim].ny = (int16_t)ny;
    game->portal_links[victim].nz = (int16_t)nz;
}

/* Finds a lit portal frame near (cx, cy, cz): sweeps a cube for a portal
   cell and validates the frame it belongs to. Reports the 2x3 interior
   origin (feet cell). One crossing per trip, never per frame. */
static int portal_find_frame(Game *game, int cx, int cy, int cz,
                             int *ox, int *oy, int *oz) {
    if (!game || !game->world) return 0;
    for (int dy = 0; dy <= WORLD_HEIGHT; ++dy) {
        for (int side = -1; side <= 1; side += 2) {
            const int y = cy + side * dy;
            if (side < 0 && dy == 0) continue;
            if (y < 1 || y >= WORLD_HEIGHT - 3) continue;
            for (int dx = -PORTAL_LINK_RANGE; dx <= PORTAL_LINK_RANGE; ++dx) {
                for (int dz = -PORTAL_LINK_RANGE; dz <= PORTAL_LINK_RANGE;
                     ++dz) {
                    const int x = cx + dx, z = cz + dz;
                    if (x < 1 || x >= WORLD_WIDTH - 1 || z < 1 ||
                        z >= WORLD_DEPTH - 1)
                        continue;
                    if (game_block(game, x, y, z) != BLOCK_NETHER_PORTAL)
                        continue;
                    int fx = 0, fy = 0, fz = 0, axis = 0;
                    if (portal_frame_origin(game, x, y, z, &fx, &fy, &fz,
                                            &axis)) {
                        *ox = fx;
                        *oy = fy;
                        *oz = fz;
                        return 1;
                    }
                }
            }
        }
    }
    return 0;
}

/* Streams the destination window around a chunk and drains it, like every
   crossing and load does. Factored out so both directions share the exact
   same wait. ERROR is a failure event, not a halt: the drain only stops on
   READY (parked holes stay gate-held; the live loop keeps streaming). */
static void portal_drain_window(Game *game, int tx, int tz) {
    world_request_window(game->world, tx >> 4, tz >> 4);
    for (int i = 0; i < 100000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY)
            break;
    }
}

/* Portal rock is passable: a crossing that lands in a standing frame stops
   inside it instead of climbing onto the roof. Anything else solid still
   pushes the arrival up to the first breathable pair. */
static int portal_breathable(uint8_t id) {
    return id == BLOCK_AIR || id == BLOCK_NETHER_PORTAL;
}

/* Rises (tx, ty, tz) to the first breathable pair instead of
   materializing inside rock. A standing frame keeps its traveller. */
static void portal_land_above_rock(Game *game, int *ty, int tx, int tz) {
    while (*ty < WORLD_HEIGHT - 3 &&
           (!portal_breathable(game_block(game, tx, *ty, tz)) ||
            !portal_breathable(game_block(game, tx, *ty + 1, tz))))
        ++(*ty);
}

/* Integer floor division by 8 for the 8:1 overworld:nether map (C truncation
   rounds the wrong way below zero). */
static int div8_floor(int v) {
    return v >= 0 ? v / 8 : -((-v + 7) / 8);
}

/* Nether arrival ground: topmost solid cell with room, scanning 120..8.
   Below 40 (lava lakes) or nothing found, the crossing builds a floating
   obsidian pad at 64 instead of diving (*pad_needed set). Returns the
   ground cell y the ring bottom row overwrites. */
static int nether_ground_y(Game *game, int tx, int tz, int *pad_needed) {
    for (int y = 120; y >= 8; --y) {
        if (!game_block_is_solid(game_block(game, tx, y, tz))) continue;
        if (game_block(game, tx, y + 1, tz) != BLOCK_AIR) continue;
        if (game_block(game, tx, y + 2, tz) != BLOCK_AIR) continue;
        if (y >= 40) {
            *pad_needed = 0;
            return y;
        }
        break;
    }
    *pad_needed = 1;
    return 63;
}

/* Builds the arrival: 4x5 obsidian ring (interior 2 wide in x, 3 tall),
   interior forced air, plus a 5x5 pad under a floating ring. gy is the
   ground cell (ring bottom row overwrites it into an obsidian floor). */
static void nether_build_arrival(Game *game, int tx, int gy, int tz,
                                 int pad_needed) {
    if (pad_needed) {
        for (int dx = -2; dx <= 2; ++dx)
            for (int dz = -2; dz <= 2; ++dz) {
                if (game_set_block(game, tx + dx, 63, tz + dz,
                                   BLOCK_OBSIDIAN) == WORLD_ACCESS_OK)
                    (void)game_set_meta(game, tx + dx, 63, tz + dz, 0);
            }
    }
    for (int ry = 0; ry <= 4; ++ry) {
        for (int rx = -1; rx <= 2; ++rx) {
            const int edge = ry == 0 || ry == 4 || rx == -1 || rx == 2;
            if (!edge) continue;
            if (game_set_block(game, tx + rx, gy + ry, tz, BLOCK_OBSIDIAN) ==
                WORLD_ACCESS_OK)
                (void)game_set_meta(game, tx + rx, gy + ry, tz, 0);
        }
    }
    for (int iy = 1; iy <= 3; ++iy)
        for (int ix = 0; ix <= 1; ++ix)
            if (game_block(game, tx + ix, gy + iy, tz) != BLOCK_BEDROCK) {
                if (game_set_block(game, tx + ix, gy + iy, tz,
                                   BLOCK_NETHER_PORTAL) == WORLD_ACCESS_OK)
                    (void)game_set_meta(game, tx + ix, gy + iy, tz, 0);
            }
    game->changed_blocks++;
    game_mark_persistent_change(game);
}

/* Crosses to the other dimension. Saves first (the checkpoint and the
   column flush the swap would otherwise drop), re-keys regions, retargets
   generation, re-streams, places the body, saves again under the new
   identity. Mobs do not cross: both sides unload on travel. */
static void game_travel_dimension(Game *game) {
    if (!game || !game->world) return;
    if (!game_save(game)) return;
    if (game->dimension == 0) {
        const int rx = minenano_floorf(game->x);
        const int ry = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
        const int rz = minenano_floorf(game->z);
        /* The legacy return cell is always refreshed: a manifest without
           links still finds its way back. */
        game->return_x = (int16_t)rx;
        game->return_y = (int16_t)ry;
        game->return_z = (int16_t)rz;
        int tx, ty, tz;
        const int known = portal_link_find_ow(game, rx, rz);
        if (known >= 0) {
            /* A recorded twin: cross straight into it, no scan, no build. */
            tx = game->portal_links[known].nx;
            ty = game->portal_links[known].ny;
            tz = game->portal_links[known].nz;
        } else {
            tx = div8_floor(rx);
            tz = div8_floor(rz);
        }
        if (tx < 8) tx = 8;
        if (tz < 8) tz = 8;
        if (tx > WORLD_WIDTH - 8) tx = WORLD_WIDTH - 8;
        if (tz > WORLD_DEPTH - 8) tz = WORLD_DEPTH - 8;
        const uint32_t seed = nether_seed(game);
        game_note_region_key(seed, MINENANO_NETHER_VERSION);
        world_retarget(game->world, seed, MINENANO_NETHER_VERSION,
                       worldgen_nether_callback, NULL, worldgen_biome_at);
        game->dimension = -1;
        portal_drain_window(game, tx, tz);
        if (known < 0) {
            /* No twin: adopt a standing frame near the mapped point, and
               only build a fresh arrival ring when none stands. */
            int fx = 0, fy = 0, fz = 0;
            if (portal_find_frame(game, tx, 64, tz, &fx, &fy, &fz)) {
                tx = fx;
                ty = fy;
                tz = fz;
            } else {
                int pad_needed = 0;
                const int gy = nether_ground_y(game, tx, tz, &pad_needed);
                nether_build_arrival(game, tx, gy, tz, pad_needed);
                ty = gy + 1;
            }
        }
        portal_land_above_rock(game, &ty, tx, tz);
        portal_link_record(game, rx, ry, rz, tx, ty, tz);
        game->x = (float)tx + 0.5f;
        game->y = (float)ty + PLAYER_EYE_HEIGHT;
        game->z = (float)tz + 0.5f;
    } else {
        const int rx = minenano_floorf(game->x);
        const int ry = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
        const int rz = minenano_floorf(game->z);
        int tx, ty, tz;
        const int known = portal_link_find_ne(game, rx, rz);
        if (known >= 0) {
            tx = game->portal_links[known].ox;
            ty = game->portal_links[known].oy;
            tz = game->portal_links[known].oz;
        } else {
            tx = rx * 8;
            ty = ry;
            tz = rz * 8;
        }
        if (tx < 1) tx = 1;
        if (tz < 1) tz = 1;
        if (tx > WORLD_WIDTH - 2) tx = WORLD_WIDTH - 2;
        if (tz > WORLD_DEPTH - 2) tz = WORLD_DEPTH - 2;
        if (ty < 1) ty = 1;
        if (ty > WORLD_HEIGHT - 4) ty = WORLD_HEIGHT - 4;
        game_note_region_key(game->seed, MINENANO_WORLDGEN_VERSION);
        world_retarget(game->world, game->seed, MINENANO_WORLDGEN_VERSION,
                       worldgen_generate_section_callback, NULL,
                       worldgen_biome_at);
        game->dimension = 0;
        portal_drain_window(game, tx, tz);
        if (known < 0) {
            /* Adopt a standing frame near the mapped point; the recorded
               return cell is the last resort, never the first answer. */
            int fx = 0, fy = 0, fz = 0;
            if (portal_find_frame(game, tx, ty, tz, &fx, &fy, &fz)) {
                tx = fx;
                ty = fy;
                tz = fz;
            } else {
                tx = (int)game->return_x;
                ty = (int)game->return_y;
                tz = (int)game->return_z;
                if (tx < 1) tx = 1;
                if (tz < 1) tz = 1;
                if (tx > WORLD_WIDTH - 2) tx = WORLD_WIDTH - 2;
                if (tz > WORLD_DEPTH - 2) tz = WORLD_DEPTH - 2;
                if (ty < 1) ty = 1;
                if (ty > WORLD_HEIGHT - 4) ty = WORLD_HEIGHT - 4;
            }
        }
        /* The exit frame may be mined out: rise to the first breathable
           pair instead of materializing inside rock. Portal rock counts as
           breathable, so a standing frame keeps its traveller instead of
           climbing him onto the roof. */
        portal_land_above_rock(game, &ty, tx, tz);
        portal_link_record(game, tx, ty, tz, rx, ry, rz);
        game->x = (float)tx + 0.5f;
        game->y = (float)ty + PLAYER_EYE_HEIGHT;
        game->z = (float)tz + 0.5f;
    }
    game->portal_timer = 0.0f;
    game->vertical_velocity = 0.0f;
    game->grounded = 1;
    mobs_init(&game->mobs, game->seed);
    game->mobs.nether = game->dimension == -1 ? 1 : 0;
    game_recover_player_pose(game);
    /* The crossing lands with a whoosh on arrival, not while charging:
       the 4-second charge itself stays silent. */
    game_audio(MINENANO_SOUND_PORTAL);
    (void)game_save(game);
}

/* Standing inside portal rock charges the crossing: 4 continuous seconds.
   Anything else (or a hop between frames) restarts it. */
static void game_update_portal(Game *game, float dt) {
    if (!game || !game->world) return;
    const int fx = minenano_floorf(game->x);
    const int fy = minenano_floorf(game->y - PLAYER_EYE_HEIGHT + 0.2f);
    const int fz = minenano_floorf(game->z);
    if (game_block(game, fx, fy, fz) == BLOCK_NETHER_PORTAL) {
        game->portal_timer += dt;
        if (game->portal_timer >= NETHER_PORTAL_TIME) {
            game->portal_timer = 0.0f;
            game_travel_dimension(game);
        }
        return;
    }
    game->portal_timer = 0.0f;
}

/* Dungeon spawners (generator v11): the 3x3 chunks around the player are
   scanned for spawner positions when the player changes chunk; each one that
   is still a BLOCK_MONSTER_SPAWNER (an unloaded or mined-out one is skipped)
   ticks its own timer in the mob pool. Overworld only. */
static void game_update_dungeon_spawners(Game *game, float dt,
                                         const MobTerrain *terrain) {
    if (game->dimension != 0 || !game->world) return;
    MobPool *pool = &game->mobs;
    const int cx = (int)floorf(game->x) >> 4, cz = (int)floorf(game->z) >> 4;
    if (!pool->dungeon_scan_valid || pool->dungeon_scan_cx != cx ||
        pool->dungeon_scan_cz != cz) {
        pool->dungeon_scan_valid = 1;
        pool->dungeon_scan_cx = cx;
        pool->dungeon_scan_cz = cz;
        pool->dungeon_n = 0;
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                int found[8][3];
                const int n = worldgen_dungeon_spawners_in_chunk(
                    game->seed, MINENANO_WORLDGEN_VERSION, cx + dx, cz + dz,
                    found, 8);
                for (int i = 0; i < n && pool->dungeon_n < MOB_DUNGEON_SLOTS;
                     ++i) {
                    memcpy(pool->dungeon_pos[pool->dungeon_n++], found[i],
                           sizeof(found[i]));
                }
            }
        }
    }
    for (int i = 0; i < pool->dungeon_n; ++i) {
        const int *p = pool->dungeon_pos[i];
        if (game_block(game, p[0], p[1], p[2]) != BLOCK_MONSTER_SPAWNER)
            continue;
        (void)mob_dungeon_tick(pool, game->seed, p[0], p[1], p[2], dt, game->x,
                               game->y, game->z, terrain);
    }
}

/* One mob step per play frame: hostile contact damage routes through
   game_damage (so creative stays invincible and death respawns), and nothing
   else about the player changes here. */
static void game_update_mobs(Game *game, float dt) {
    const MobObserver obs = game_mob_observer(game);
    /* The cell test serves the spawn surface and the fallback; the exact box
       test is what makes partial shapes collide as their own volume. */
    const MobTerrain terrain = {mob_world_solid, game, game_mob_box_free,
                                game, game_mob_light, game, game_mob_biome,
                                game, game_mob_water, game};
    /* The pool mirrors the dimension (nether roster) and the Nether has no
       day: down there it is always night for spawning and despawn. */
    game->mobs.nether = game->dimension == -1 ? 1 : 0;
    game_apply_difficulty(game);
    const int hurt = mobs_update(&game->mobs, dt, game->x, game->y, game->z,
                                 game->dimension == -1 ? 1
                                                       : game_is_night(game),
                                 &terrain, &obs);
    if (hurt > 0) {
        /* The hit's source is the nearest hostile body: contact, creeper
           blast and every other mob blow arrive through this return, so the
           knockback direction is the attacker's side of the player. */
        float sx = game->x, sz = game->z;
        if (mobs_nearest_hostile(&game->mobs, game->x, game->z, 8.0f, &sx, &sz))
            game_damage_from_mob_at(game, hurt, sx, sz);
        else
            game_damage_from_mob(game, hurt);
    }
    game_update_dungeon_spawners(game, dt, &terrain);
    /* The flock's second product: laid into the world as an ordinary drop, on
       its own slow clock so a pen does not fill up in a minute. */
    egg_lay_tick(game, dt);
}

/* Falling sand and gravel: blocks that lost support fall as entities and
   land back into the world, so a collapse reads as motion instead of a
   teleport. Gravity and terminal speed match the item drops' feel; support
   is the same shape-aware surface drops rest on, so a fall onto a slab
   behaves like a drop onto one. */
#define FALL_GRAVITY 22.0f
#define FALL_TERMINAL_VY -22.0f

/* Parks a falling cube; returns 0 when the pool is full (the caller falls
   back to the old teleport so a block is never lost to congestion). */
static int falling_spawn(Game *game, uint8_t id, int x, int y, int z) {
    if (!game || (id != BLOCK_SAND && id != BLOCK_GRAVEL)) return 0;
    for (int i = 0; i < FALLING_LIMIT; ++i) {
        FallingBlock *f = &game->falling[i];
        if (f->alive) continue;
        f->x = (float)x + 0.5f;
        f->y = (float)y + 0.5f;
        f->z = (float)z + 0.5f;
        f->vy = 0.0f;
        f->start_y = f->y;
        f->id = id;
        f->alive = 1;
        return 1;
    }
    return 0;
}

/* Lands one faller: into its cell when the support top leaves it air, else
   out as an item (a slab top leaves no full cell to take). Either way the
   block survives. */
static void falling_land(Game *game, FallingBlock *f) {
    const int bx = minenano_floorf(f->x);
    const int bz = minenano_floorf(f->z);
    const float support =
        ground_support_surface(game, f->x, f->y, f->z);
    int by = minenano_floorf(support);
    if (by < 0) by = 0;
    if (by >= WORLD_HEIGHT) by = WORLD_HEIGHT - 1;
    f->alive = 0;
    if (game_block(game, bx, by, bz) == BLOCK_AIR &&
        game_set_block(game, bx, by, bz, f->id) == WORLD_ACCESS_OK) {
        (void)game_set_meta(game, bx, by, bz, 0);
        trigger_sand_gravel_fall(game, bx, by, bz);
    } else {
        (void)game_spawn_item(game, RECIPE_BLOCK, f->id, 1, f->x,
                              support + 0.2f, f->z);
    }
    game->changed_blocks++;
    game_mark_persistent_change(game);
}

/* Crush rule (documented in docs/MECHANICS_PASS.md). The era's exact falling
   block damage could not be confirmed from the sources available here, so
   this is a MineNano design choice, not a verified Beta 1.7.3 behaviour: when
   the faller's floor sweeps through the head of the player or of a mob, it
   hits for ceil(blocks fallen) half-hearts (1..FALL_CRUSH_MAX) and shatters
   into its item at the victim's feet. */

/* Returns 1 when the faller crushed something (and is spent). */
static int falling_crush(Game *game, FallingBlock *f, float next_y) {
    const float prev_bottom = f->y - 0.5f;
    const float next_bottom = next_y - 0.5f;
    float d = f->start_y - next_y;
    int dmg = (int)ceilf(d);
    if (dmg < 1) dmg = 1;
    if (dmg > FALL_CRUSH_MAX) dmg = FALL_CRUSH_MAX;
    const float feet = game->y - PLAYER_EYE_HEIGHT;
    const float head = feet + PLAYER_HEIGHT;
    int hit = 0;
    float drop_y = feet;
    if (fabsf(f->x - game->x) < 0.5f + PLAYER_RADIUS &&
        fabsf(f->z - game->z) < 0.5f + PLAYER_RADIUS &&
        prev_bottom >= head - 0.05f && next_bottom < head) {
        game_damage(game, dmg);
        hit = 1;
    } else {
        const MobObserver obs = game_mob_observer(game);
        /* The mob box is probed at head height of a typical body (1 block
           up): the sweep passes through it between prev and next bottoms. */
        const float probe = next_bottom < prev_bottom ? next_bottom : prev_bottom;
        if (mobs_damage_at(&game->mobs, f->x, probe + 0.2f, f->z, 0.6f, dmg,
                           &obs) > 0) {
            hit = 1;
            drop_y = probe;
        }
    }
    if (!hit) return 0;
    f->alive = 0;
    (void)game_spawn_item(game, RECIPE_BLOCK, f->id, 1, f->x, drop_y + 0.2f,
                          f->z);
    game->changed_blocks++;
    game_mark_persistent_change(game);
    return 1;
}

static void falling_update(Game *game, float dt) {
    if (!(dt > 0.0f)) return;
    for (int i = 0; i < FALLING_LIMIT; ++i) {
        FallingBlock *f = &game->falling[i];
        if (!f->alive) continue;
        f->vy -= FALL_GRAVITY * dt;
        if (f->vy < FALL_TERMINAL_VY) f->vy = FALL_TERMINAL_VY;
        const float next_y = f->y + f->vy * dt;
        if (falling_crush(game, f, next_y)) continue;
        const float ground =
            ground_support_surface(game, f->x, next_y, f->z);
        if (next_y - 0.5f <= ground) {
            f->y = ground + 0.5f;
            falling_land(game, f);
            continue;
        }
        f->y = next_y;
        if (f->y < -8.0f) {
            /* Fell out of the world (bridged over the void edge): drop it
               as an item at the rim rather than deleting it. */
            f->alive = 0;
            (void)game_spawn_item(game, RECIPE_BLOCK, f->id, 1, f->x, 2.0f,
                                  f->z);
        }
    }
}

/* Settles every live faller before a save writes: land-or-drop through the
   same path a landing takes, so the manifest never has to name mid-air. */
void game_falling_settle(Game *game) {
    if (!game) return;
    for (int i = 0; i < FALLING_LIMIT; ++i) {
        FallingBlock *f = &game->falling[i];
        if (!f->alive) continue;
        f->y = ground_support_surface(game, f->x, f->y, f->z) + 0.5f;
        falling_land(game, f);
    }
}

/* Vehicles park as items before a save: the pool is session state, so a live
   cart or boat becomes its item at its feet and the rider steps off. */
void game_vehicles_park(Game *game) {
    if (!game) return;
    game->riding = 0;
    for (int i = 0; i < VEHICLE_LIMIT; ++i) {
        Vehicle *v = &game->vehicles[i];
        if (!v->alive) continue;
        v->alive = 0;
        (void)game_spawn_item(game, RECIPE_MATERIAL,
                              v->kind == VEHICLE_BOAT ? ITEM_BOAT
                                                      : ITEM_MINECART,
                              1, v->x, v->y + 0.5f, v->z);
    }
}
/* Lava, fire, cactus and suffocation hurt the body the way the era did.
   Lava burns 2 per half-second beat and sets 30 s of fire; standing in fire
   bites once and sets 15 s; the burn itself bites 1 per second until water
   or rain puts it out. Cactus pricks and a solid head suffocates, both on
   the same half-second beat. Play frames only, via survival_tick. */
static void game_hazard_tick(Game *game, float dt) {
    if (dt <= 0.0f || game->game_mode != GAME_MODE_SURVIVAL) return;
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    const float feet_y = game->y - PLAYER_EYE_HEIGHT;
    const int fy = minenano_floorf(feet_y + 0.1f);
    /* Waist is a full cell above the feet (+1.2 clears float error at exact
       rests); +0.8 would re-read the feet cell itself. */
    const int wy = minenano_floorf(feet_y + 1.2f);
    const int ey = minenano_floorf(game->y);
    const uint8_t feet = game_block(game, px, fy, pz);
    const uint8_t waist = game_block(game, px, wy, pz);
    const int in_lava = (feet == BLOCK_STATIONARY_LAVA ||
                         feet == BLOCK_FLOWING_LAVA ||
                         waist == BLOCK_STATIONARY_LAVA ||
                         waist == BLOCK_FLOWING_LAVA);
    const int in_fire = (feet == BLOCK_FIRE || waist == BLOCK_FIRE);
    if (in_lava && game->burn_timer <= 0.0f) game->burn_timer = 30.0f;
    if (in_fire && game->burn_timer <= 0.0f) {
        game->burn_timer = 15.0f;
        game_damage(game, 1);
    }
    if (game->in_water || game->weather == WEATHER_RAIN) {
        game->burn_timer = 0.0f;
        game->burn_acc = 0.0f;
    } else if (game->burn_timer > 0.0f) {
        game->burn_timer -= dt;
        game->burn_acc += dt;
        if (game->burn_acc >= 1.0f) {
            game->burn_acc = 0.0f;
            game_damage(game, 1);
        }
        if (game->burn_timer <= 0.0f) {
            game->burn_timer = 0.0f;
            game->burn_acc = 0.0f;
        }
    }
    game->hazard_acc += dt;
    if (game->hazard_acc < 0.5f) return;
    game->hazard_acc = 0.0f;
    if (in_lava) game_damage(game, 2);
    /* Cactus pricks on touch: any of the eight neighbours at feet or waist. */
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dz == 0) continue;
            if (game_block(game, px + dx, fy, pz + dz) == BLOCK_CACTUS ||
                game_block(game, px + dx, wy, pz + dz) == BLOCK_CACTUS) {
                game_damage(game, 1);
                dx = 2;
                break;
            }
        }
    }
    /* A solid eye cell suffocates (a fallen block landing on the head).
       Unknown is not solid: an unready chunk reads as phantom bedrock
       through game_block, and billing the player for a wall that was never
       there is exactly the transition damage the streaming contract
       forbids. Only a resident solid cell suffocates. */
    {
        uint8_t eye_id = BLOCK_AIR;
        const WorldAccess eye_access =
            game->world ? world_get_block(game->world, px, ey, pz, &eye_id)
                        : WORLD_ACCESS_ERROR;
        if (eye_access == WORLD_ACCESS_OK && game_block_is_solid(eye_id))
            game_damage(game, 1);
    }
    (void)in_fire;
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
    game_hazard_tick(game, dt);

    if (game->grounded) {
        if (game->fall_start_y > 0.0f) {
            const float fall = game->fall_start_y - game->y;
            /* The era rounds the excess up: 3.1 blocks already cost 1. */
            if (fall > FALL_DAMAGE_THRESHOLD && !game->in_water)
                game_damage(game, (int)ceilf(fall - FALL_DAMAGE_THRESHOLD));
            /* Landing hard on tilled soil tramples it back to dirt: the
               block below the boots, which at rest sit exactly on its top. */
            if (fall > 0.5f) {
                const int tx = minenano_floorf(game->x);
                const int tz = minenano_floorf(game->z);
                const int ty = minenano_floorf(game->y - PLAYER_EYE_HEIGHT -
                                               0.1f);
                if (game_block(game, tx, ty, tz) == BLOCK_FARMLAND &&
                    game_set_block(game, tx, ty, tz, BLOCK_DIRT) ==
                        WORLD_ACCESS_OK) {
                    (void)game_set_meta(game, tx, ty, tz, 0);
                    game->changed_blocks++;
                    game_mark_persistent_change(game);
                }
            }
            game->fall_start_y = 0.0f;
        }
    } else if (game->fall_start_y <= 0.0f && game->vertical_velocity <= 0.0f) {
        game->fall_start_y = game->y;
    }

    /* Peaceful regenerates 1 point a second, the era's peaceful rule; every
       other difficulty heals only through food and sleep. */
    if (game->settings.difficulty == DIFFICULTY_PEACEFUL &&
        game->health > 0 && game->health < MAX_PLAYER_HEALTH) {
        game->regen_timer += dt;
        if (game->regen_timer >= 1.0f) {
            game->regen_timer -= 1.0f;
            game->health = (uint8_t)(game->health + 1);
        }
    } else {
        game->regen_timer = 0.0f;
    }

    /* Beta 1.7.3 has no hunger and no passive regeneration in survival: the
       healing item is food. Eating an apple (items pane) restores APPLE_HEAL
       health directly, which is why foraging leaves matters. `game->food` is
       kept in the save for compatibility but is not consumed. */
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

/* Re-entrancy guard for the settle pass: a falling column writes through
   game_set_block again, and the column loop already walks the whole stack, so
   the nested write must not start a second settle. */
static int world_settle_active = 0;

/* What a write to a cell implies for the cells around it. Everything that
   removes a block — the hand, fire, decay, a fluid, another fall — arrives
   here, so sand cannot be left floating by any path, not just the one the
   player used. */
static void world_settle_after_write(Game *game, int x, int y, int z,
                                     uint8_t old_id, uint8_t new_id) {
    if (world_settle_active) return;
    world_settle_active = 1;
    if (!game_block_is_solid(new_id) && y + 1 < WORLD_HEIGHT) {
        const uint8_t above = game_block(game, x, y + 1, z);
        if (above == BLOCK_SAND || above == BLOCK_GRAVEL)
            trigger_sand_gravel_fall(game, x, y + 1, z);
    }
    if (block_is_wood(old_id) && !block_is_wood(new_id))
        trigger_leaf_decay_around(game, x, y, z);
    world_settle_active = 0;
}

WorldAccess game_set_block(Game *game, int x, int y, int z, uint8_t id) {
    if (!game || !game->world) return WORLD_ACCESS_ERROR;
    uint8_t old_id = BLOCK_AIR;
    (void)world_get_block(game->world, x, y, z, &old_id);
    const WorldAccess result = world_set_block(game->world, x, y, z, id);
    /* Keep the distant representation honest. LOD1 is derived from the seed, so
       without this an edit would never reach it — and the cell that straddles
       the window edge is the first one the raycast enters after the handoff. */
    if (result == WORLD_ACCESS_OK) {
        if (game->lod)
            (void)lod1_apply_edit(game->lod, lod1_edit_block, game, x, y, z);
        world_settle_after_write(game, x, y, z, old_id, id);
    }
    return result;
}

WorldAccess game_set_meta(Game *game, int x, int y, int z, uint8_t value) {
    if (!game || !game->world) return WORLD_ACCESS_ERROR;
    return world_set_meta(game->world, x, y, z, value);
}

/* Wall-clock for the streaming budget: monotonic nanoseconds, QPC on
   Windows and clock_gettime elsewhere (same split as the region store's
   I/O timers). One call per game_load_progress when a budget is set, none
   otherwise. */
static uint64_t stream_now_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER count;
    if (!freq.QuadPart && !QueryPerformanceFrequency(&freq)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds = (uint64_t)(count.QuadPart / freq.QuadPart);
    const uint64_t remainder = (uint64_t)(count.QuadPart % freq.QuadPart);
    return seconds * 1000000000u + remainder * 1000000000u /
           (uint64_t)freq.QuadPart;
#else
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull +
           (uint64_t)value.tv_nsec;
#endif
}

#ifdef MINENANO_TESTING
static uint64_t (*stream_clock_override)(void) = NULL;

void game_set_stream_clock(uint64_t (*fn)(void)) {
    stream_clock_override = fn;
}
#endif

/* Wall clock one loading-screen game_load_progress call may spend on
   streaming pairs (see the !world_ready branch). Under a 1/60 s substep, so
   the loading screen keeps animating and input stays live. */
#define GAME_LOAD_BUDGET_NS (10u * 1000000u)

static uint64_t stream_clock(void) {
#ifdef MINENANO_TESTING
    if (stream_clock_override) return stream_clock_override();
#endif
    return stream_now_ns();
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
    int lod_busy = 0;
    if (game && game->lod) {
        lod_busy = lod_stream_step(game->lod);
    }
    /* LOD2 streams on LOD1's idle time only: the distant fill never costs
       more than the one slice the frame already pays, so the fallback cache
       cannot regress stationary streaming by construction.

       It also waits for the opening pose: a new world's search can move the
       body a couple of chunks after the load has begun, and LOD2 prunes
       against the detailed window — filling it around the provisional centre
       would build a cache the settled pose then disagrees with. LOD1 (the
       visible horizon) still fills during the loading screen; only the far
       fallback waits, so nothing the player sees is lost. */
    if (game && game->lod2 && !lod_busy && !game->needs_spawn_search &&
        !game->needs_pose_recovery) {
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
    /* p95 ring: every frame's dt in microseconds, ranked at refresh. */
    game->perf_ring_us[game->perf_ring_idx] = (uint32_t)(dt * 1000000.0f);
    if (++game->perf_ring_idx >= 128) {
        game->perf_ring_idx = 0;
        game->perf_ring_full = 1;
    }
    game->perf_accum_seconds += dt;
    ++game->perf_accum_frames;
    /* Refresh about four times a second: fast enough to read while walking,
       slow enough that the numbers are legible at 240x240. */
    if (game->perf_accum_seconds < 0.25f) return;
    const float frames = (float)game->perf_accum_frames;
    game->perf_frame_ms = game->perf_accum_seconds * 1000.0f / frames;
    game->perf_fps = frames / game->perf_accum_seconds;
    game->perf_rss_kib = platform_resident_kib();
    /* Rank the ring (insertion sort on a 128-entry stack copy, ~8k ops at
       4 Hz — never in the hot path) for the overlay's p95 line. */
    {
        const int n = game->perf_ring_full ? 128 : (int)game->perf_ring_idx;
        if (n > 0) {
            uint32_t sorted[128];
            for (int i = 0; i < n; ++i) sorted[i] = game->perf_ring_us[i];
            for (int i = 1; i < n; ++i) {
                const uint32_t key = sorted[i];
                int j = i - 1;
                while (j >= 0 && sorted[j] > key) {
                    sorted[j + 1] = sorted[j];
                    --j;
                }
                sorted[j + 1] = key;
            }
            int at = (n * 95 + 99) / 100;   /* ceil(0.95*n), 1-based */
            if (at < 1) at = 1;
            if (at > n) at = n;
            game->perf_p95_ms = (float)sorted[at - 1] / 1000.0f;
        }
    }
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
   up, finish the pose" a single rule rather than one per entry point.

   Returns 1 when the settled pose moved the streaming window. That answer is
   load-bearing for a new world: the spawn search can put the body a couple of
   chunks from the provisional centre the first window was built around, and
   declaring the world ready there would let one frame read unloaded cells as
   bedrock — the pose bug the deferred search exists to prevent. The caller
   keeps streaming instead. */
static int settle_pose_after_window(Game *game) {
    int window_x_before = 0, window_z_before = 0;
    const int searching_spawn = game->needs_spawn_search;
    world_window_origin(game->world, &window_x_before, &window_z_before);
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
        /* The body was just teleported: move the resident window with it now,
           not on the next frame's prefetch. */
        world_request_window(game->world, (int)game->x >> 4, (int)game->z >> 4);
        game_recover_player_pose(game);   /* embedded-spawn safety net */
    }
    if (game->needs_pose_recovery) {
        game_recover_player_pose(game);
        game->needs_pose_recovery = 0;
    }
    int window_x_after = 0, window_z_after = 0;
    world_window_origin(game->world, &window_x_after, &window_z_after);
    const int moved = window_x_after != window_x_before ||
                      window_z_after != window_z_before;
    /* The distant fallback was requested around the provisional centre, and a
       spawn search can settle the body a chunk or two away. LOD2 prunes
       against the detailed window and only re-centres when its request leaves
       an inner band, so an off-centre cache would settle in place — visually
       harmless, but it makes the far cache depend on load history. A new
       window is the honest state: the cache is derived, never saved, and the
       next request (the frame after this one) rebuilds it around the body. */
    if (searching_spawn && moved && game->lod2)
        lod2_set_seed(game->lod2, game->seed);
    return moved;
}

static void game_note_stream_outcome(Game *game);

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
        /* Behind the loading screen one pair (distant slice + world unit)
           per call used to pace the load at one pair per 1/60 s substep:
           226 pairs = 3.8 s of loading screen on a host that spends ~0.5 ms
           on each. Pairs now repeat until GAME_LOAD_BUDGET_NS of wall clock
           is spent, so a fast device loads at CPU speed and a slow one still
           gets one pair per call (the loop always runs once). Same pairs in
           the same order, so the world, the horizon fill at ready and every
           byte are unchanged; only how many land per call moves. */
        const uint64_t load_start = stream_clock();
        WorldStepResult result;
        do {
            game_step_lod(game);
            result = world_stream_step(game->world);
        } while (result == WORLD_STEP_PENDING &&
                 stream_clock() - load_start < GAME_LOAD_BUDGET_NS);
        if (result == WORLD_STEP_PENDING) return WORLD_STEP_PENDING;
        if (result == WORLD_STEP_ERROR) return WORLD_STEP_ERROR;
        if ((game->needs_spawn_search || game->needs_pose_recovery) &&
            settle_pose_after_window(game))
            return WORLD_STEP_PENDING;   /* the pose moved: stream its window */
        game->world_ready = 1;   /* gameplay may resume */
        game->moving = 0;        /* drains never travel: fill from a clean flag */
        game_note_stream_outcome(game);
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
    const uint64_t call_start =
        game->stream_budget_ms > 0 ? stream_clock() : 0;
    WorldStepResult result = world_stream_step(game->world);
    if (result == WORLD_STEP_PENDING) return WORLD_STEP_PENDING;
    if (result == WORLD_STEP_ERROR) return WORLD_STEP_ERROR;
    /* World idle: spend this call's budget on one distant slice — unless the
       player is translating or the frame is over budget. A walking player
       outruns the fill (a slice costs up to ~21 ms host, far more on the
       handheld), so motion frames skip it and it resumes when they stop.
       Camera rotation never sets `moving`. The wall-clock budget (when set)
       skips the slice once the world unit already spent it: mid-unit
       preemption stays out by design (it would tax the hot path for a
       number only the device can supply). */
    int over_budget = 0;
    if (game->stream_budget_ms > 0) {
        over_budget = stream_clock() - call_start >
                      (uint64_t)game->stream_budget_ms * 1000000u;
    }
    if (!game->moving && !game->stream_conserve && !over_budget)
        game_step_lod(game);
    if (game->needs_spawn_search || game->needs_pose_recovery)
        (void)settle_pose_after_window(game);
    game_note_stream_outcome(game);
    return WORLD_STEP_READY;
}

/* One-shot definitive-failure toast for a completed window: parked columns
   (world_failed_count) are failure, not slowness, so the HUD must not show
   the plain LOADING hold for them. Latched per completion storm, cleared as
   soon as nothing is failed — evict-and-return and world_clear_error both
   flow back through here. */
static void game_note_stream_outcome(Game *game) {
    if (!game || !game->world) return;
    if (world_failed_count(game->world) > 0) {
        if (!game->stream_fail_notified) {
            game->stream_fail_notified = 1;
            game_notify(game, STATUS_LOAD_FAILED);
        }
    } else {
        game->stream_fail_notified = 0;
    }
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
    /* A recovery is a teleport: the resident window follows the body, or the
       next frames stand on cells that read as bedrock. */
    world_request_window(game->world, (int)game->x >> 4, (int)game->z >> 4);
}

/* ------------------------------------------------------------------------- */
/* World generation                                                          */
/* ------------------------------------------------------------------------- */

/* Full-map generation is gone: terrain comes from worldgen.c through the
   streaming queue, one 16^3 section per world_stream_step call. */

/* The highest solid block of a column, or -1 when the column is open to the
   sky all the way down (water, air). The 1-block scan is what every spawn
   decision starts from. */
static int column_ground(const Game *game, int x, int z) {
    int ground = WORLD_HEIGHT - 1;
    while (ground > 0 &&
           !game_block_is_solid(game_block(game, x, ground, z)))
        --ground;
    return game_block_is_solid(game_block(game, x, ground, z)) ? ground : -1;
}

/* A column the body can stand on: dry, above the waterline, with the two cells
   of headroom the old spawn check required. */
static int column_stands(const Game *game, int x, int z, int ground) {
    if (ground <= WORLD_SEA_LEVEL) return 0;
    if (ground + 3 >= WORLD_HEIGHT) return 0;
    if (game_block_is_solid(game_block(game, x, ground + 1, z))) return 0;
    if (game_block_is_solid(game_block(game, x, ground + 2, z))) return 0;
    return 1;
}

/* A trunk in the column's top few cells. Measuring the log, not the canopy,
   keeps a lone leaf cluster from counting as a tree; six cells is enough for
   a trunk under its own leaves and cheap enough for the ring walk. */
static int column_has_trunk(const Game *game, int x, int z, int ground) {
    for (int d = 0; d < 6 && ground - d >= 0; ++d)
        if (block_is_wood(game_block(game, x, ground - d, z))) return 1;
    return 0;
}

/* The spot beside a trunk: dry, open, 2 to 5 blocks out, never under the
   canopy (leaves are solid here, so the headroom test covers them). Grass
   first, because the opening tree->table->pickaxe chain wants a workable
   surface; a lone tree on a beach is still worth standing beside, so sand is
   the second pass. */
static int spawn_beside_tree(const Game *game, int tx, int tz,
                             float *out_x, float *out_z, int *out_y) {
    for (int pass = 0; pass < 2; ++pass) {
        for (int radius = 2; radius <= 5; ++radius) {
            for (int dz = -radius; dz <= radius; ++dz) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    if (dx > -radius && dx < radius && dz > -radius &&
                        dz < radius)
                        continue;
                    const int x = tx + dx, z = tz + dz;
                    if (x < 3 || x >= WORLD_WIDTH - 3 || z < 3 ||
                        z >= WORLD_DEPTH - 3)
                        continue;
                    const int ground = column_ground(game, x, z);
                    if (ground < 0) continue;
                    const uint8_t top = game_block(game, x, ground, z);
                    if (pass == 0 && top != BLOCK_GRASS) continue;
                    if (pass == 1 && top != BLOCK_GRASS && top != BLOCK_SAND)
                        continue;
                    if (!column_stands(game, x, z, ground)) continue;
                    *out_x = (float)x + 0.5f;
                    *out_z = (float)z + 0.5f;
                    *out_y = ground + 1;
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* Walks outwards from the world centre until it finds the opening pose. The
   search splits into three answers, in order of preference:

   1. beside a trunk, so the first frame has a tree in view and the opening
      craft chain starts within walking distance (F-11);
   2. the closest standable **grass** column, so a beach or a desert does not
      become the tutorial;
   3. the closest standable grass **or sand** column — the old behavior, kept
      as the fallback for a world whose coast is all the generator offers.

   Trunk hunting is bounded (SPAWN_SCAN_RINGS): past that the walk settles for
   the grass fallback instead of searching the whole map for a forest. Reads
   go through game_block, so unloaded chunks read as bedrock and are skipped;
   the whole decision is one-time, at world creation.

   Returns the picked cell so the pose code (and the host census) can share
   one rule. */
static void find_spawn(const Game *game, float *out_x, float *out_z, int *out_y) {
    const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
    /* First grass and first grass-or-sand, kept until the tree hunt ends. */
    int grass_x = -1, grass_z = -1, grass_y = -1;
    int any_x = -1, any_z = -1, any_y = -1;
    for (int radius = 0; radius < WORLD_WIDTH / 2; ++radius) {
        for (int dz = -radius; dz <= radius; ++dz) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (radius > 0 && dx > -radius && dx < radius &&
                    dz > -radius && dz < radius) continue;
                const int x = cx + dx, z = cz + dz;
                if (x < 3 || x >= WORLD_WIDTH - 3 || z < 3 ||
                    z >= WORLD_DEPTH - 3)
                    continue;
                const int ground = column_ground(game, x, z);
                if (ground < 0) continue;
                if (radius <= SPAWN_SCAN_RINGS &&
                    column_has_trunk(game, x, z, ground) &&
                    spawn_beside_tree(game, x, z, out_x, out_z, out_y))
                    return;
                const uint8_t top = game_block(game, x, ground, z);
                if (top != BLOCK_GRASS && top != BLOCK_SAND) continue;
                if (!column_stands(game, x, z, ground)) continue;
                if (top == BLOCK_GRASS) {
                    if (grass_x < 0) {
                        grass_x = x;
                        grass_z = z;
                        grass_y = ground + 1;
                    }
                } else if (any_x < 0) {
                    any_x = x;
                    any_z = z;
                    any_y = ground + 1;
                }
            }
        }
        /* Past the scan bound: grass beats sand, and the first one found is the
           closest to the centre, so the walk can stop. A world with no grass
           inside the bound keeps the era's answer (the closest sand). */
        if (radius >= SPAWN_SCAN_RINGS) {
            if (grass_x >= 0) break;
            if (any_x >= 0) break;
        }
    }
    if (grass_x >= 0) {
        *out_x = (float)grass_x + 0.5f;
        *out_z = (float)grass_z + 0.5f;
        *out_y = grass_y;
        return;
    }
    if (any_x >= 0) {
        *out_x = (float)any_x + 0.5f;
        *out_z = (float)any_z + 0.5f;
        *out_y = any_y;
        return;
    }
    *out_x = (float)cx + 0.5f;
    *out_z = (float)cz + 0.5f;
    *out_y = WORLD_SEA_LEVEL + 2;
}

#ifdef MINENANO_TESTING
void game_test_pick_spawn(const Game *game, float *out_x, float *out_z,
                          int *out_feet_y) {
    if (!game || !out_x || !out_z || !out_feet_y) return;
    find_spawn(game, out_x, out_z, out_feet_y);
}
#endif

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
    /* The LOD2 cache is deliberately NOT created here: it streams on LOD1's
       idle time (one bounded slice per step) only when the renderer samples
       it, so creating it unconditionally would stream a cache nothing reads.
       The program turns it on through game_set_lod2_enabled() when the
       renderer actually wants it. */
    game->lod2 = NULL;
    game_attach_storage(game);
    game->seed = 0;
    game->day_phase = 0.25f;
    game->x = (float)WORLD_WIDTH * 0.5f;
    game->y = (float)WORLD_HEIGHT * 0.5f;
    game->z = (float)WORLD_DEPTH * 0.5f;
    game->yaw = 0.0f;
    game->pitch = -0.18f;
    memset(game->slots, 0, sizeof(game->slots));
    game->tool_kind = TOOL_NONE;
    game->pickaxe_tier = PICKAXE_NONE;
    game->pickaxe_durability = 0;
    memset(game->furnaces, 0, sizeof(game->furnaces));
    game->furnace_count = 0;
    game->furnace_open = 0;
    game->furnace_tick_fraction = 0.0f;
    game->furnace_selection = 0;
    memset(game->chests, 0, sizeof(game->chests));
    game->chest_count = 0;
    game->chest_open = 0;
    game->chest_open_second = 0;
    game->chest_selection = 0;
    memset(game->armor, 0, sizeof(game->armor));
    memset(game->armor_durability, 0, sizeof(game->armor_durability));
    memset(game->dispensers, 0, sizeof(game->dispensers));
    game->dispenser_count = 0;
    game->dispenser_open = 0;
    game->dispenser_selection = 0;
    game->has_bed_spawn = 0;
    game->bed_x = game->bed_y = game->bed_z = 0;
    game->dimension = 0;
    game->return_x = game->return_y = game->return_z = 0;
    game->portal_timer = 0.0f;
    memset(game->portal_links, 0, sizeof(game->portal_links));
    game->portal_link_count = 0;
    game->stream_budget_ms = 0;
    game->hurt_flash_timer = 0.0f;
    game->egg_lay_timer = EGG_LAY_INTERVAL;
    game->crafting_open = 0;
    craft_browser_reset(game);
    game->vertical_velocity = 0.0f;
    game->break_cooldown = 0.0f;
    game->place_cooldown = 0.0f;
    game->walk_phase = 0.0f;
    game->held_swing = 0.0f;
    game->step_pip = 0;
    game->nav_repeat_timer = -1.0f;
    game->grounded = 1;
    game->paused = 0;
    game->inventory_open = 0;
    game->inv_cursor = 0;
    game->inv_source = INV_SOURCE_NONE;
    game->catalog_index = 0;
    game->exit_requested = 0;
    game->modifier_held = 0;
    game->head_in_water = 0;
    game->in_water = 0;
    game->menu_index = MENU_RESUME;
    game->menu_confirm = 0;
    game->settings.render_dist = RENDER_DIST_NORMAL;
    /* Zero is PEACEFUL, so a zeroed Game must be told NORMAL explicitly;
       game_load_settings overrides it from the file afterwards. */
    game->settings.difficulty = DIFFICULTY_NORMAL;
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
    game->ambient_rain_timer = 0.9f;
    game->ambient_thunder_timer = 13.0f;
    game->ambient_mob_timer = 7.0f;
    game->target_x = -1;
    game->target_y = -1;
    game->target_z = -1;
    game->mining_progress = 0.0f;
    game->mining_x = -1;
    game->mining_y = -1;
    game->mining_z = -1;
    game->mining_block = BLOCK_AIR;
    game->dig_tick_step = 0;
    game->health = MAX_PLAYER_HEALTH;
    game->food = MAX_PLAYER_FOOD;
    game->fall_start_y = 0.0f;
    game->air_timer = 0.0f;
    game->regen_timer = 0.0f;
    game->flying = 0;
    game->jump_tap_timer = 0.0f;
    game->look_hold_yaw = 0.0f;
    game->look_hold_pitch = 0.0f;
    game->burn_timer = 0.0f;
    game->burn_acc = 0.0f;
    game->hazard_acc = 0.0f;
    memset(game->items, 0, sizeof(game->items));
    game->item_count = 0;
    memset(game->arrows, 0, sizeof(game->arrows));
    memset(game->falling, 0, sizeof(game->falling));
    memset(game->vehicles, 0, sizeof(game->vehicles));
    game->riding = 0;
    memset(game->break_particles, 0, sizeof(game->break_particles));
    /* A fresh session starts mob-free; the first world or load re-seeds. */
    mobs_init(&game->mobs, 0);
    game->step_pip = 0;
    game->changed_blocks = 0;
    game->saved_changed_blocks = 0;
    game->state_revision = 0;
    game->saved_state_revision = 0;
    return 1;
}

/* LOD2 cache policy. The renderer is what decides whether anything samples
   LOD2 (`voxel_renderer_lod2_enabled`), and the program hands that decision
   here rather than the game layer guessing it.
    Why it matters: running the cache costs streaming slices. `game_step_lod`
   runs the LOD2 step only on LOD1's idle time — up to five times per frame
   behind the loading screen, exactly once per frame once gameplay is live
   (see main.c) — and one slice is 512 fast height-rule classifications
   (see lod2.h), so the distant fill never costs more than the frame already
   pays. With the flag off the cache is not created, so `game->lod2` stays
   NULL and `game_step_lod`'s existing NULL check skips the stream step
   entirely.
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
    /* Suppression needs the live window: without the attach the prune never
       fires and the centre chunks generate for nothing. */
    if (game->lod2 && game->world)
        lod2_attach_world(game->lod2, game->world);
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
       with the pose already settled. Bounded like every other drain here.
       ERROR is a failure event, not a halt: retries continue inside, so the
       drain only stops on READY (a window with parked columns still
       completes; the holes stay gate-held and the toast latches). */
    for (int i = 0; i < 100000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY) return 1;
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
    /* Fresh world, fresh telemetry epoch (world counters reset in
       world_set_seed above; the gate counters restart here). */
    game->stream_hold_frames = 0;
    game->stream_gate_blocks = 0;
    game->seed = seed;
    game->day_phase = 0.25f;
    memset(game->slots, 0, sizeof(game->slots));
    game->tool_kind = TOOL_NONE;
    game->pickaxe_tier = PICKAXE_NONE;
    game->pickaxe_durability = 0;
    memset(game->furnaces, 0, sizeof(game->furnaces));
    game->furnace_count = 0;
    game->furnace_open = 0;
    game->furnace_tick_fraction = 0.0f;
    memset(game->chests, 0, sizeof(game->chests));
    game->chest_count = 0;
    game->chest_open = 0;
    game->chest_open_second = 0;
    game->chest_selection = 0;
    memset(game->armor, 0, sizeof(game->armor));
    memset(game->armor_durability, 0, sizeof(game->armor_durability));
    memset(game->dispensers, 0, sizeof(game->dispensers));
    game->dispenser_count = 0;
    game->dispenser_open = 0;
    game->dispenser_selection = 0;
    game->has_bed_spawn = 0;
    game->bed_x = game->bed_y = game->bed_z = 0;
    game->dimension = 0;
    game->return_x = game->return_y = game->return_z = 0;
    game->portal_timer = 0.0f;
    memset(game->portal_links, 0, sizeof(game->portal_links));
    game->portal_link_count = 0;
    game->stream_budget_ms = 0;
    game->egg_lay_timer = EGG_LAY_INTERVAL;
    game->crafting_open = 0;
    craft_browser_reset(game);
    (void)game_inv_add(game, RECIPE_BLOCK, BLOCK_DIRT, 20);
    /* Nine, not eight: a crafting table (4) + sticks (2) + wooden pickaxe (3)
       is exactly nine planks, so the first tree is a choice about where to
       build instead of a forced tutorial step. */
    (void)game_inv_add(game, RECIPE_BLOCK, BLOCK_PLANKS, 9);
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
    game->inv_cursor = 0;
    /* INV_SOURCE_NONE, not zero: zero is a live slot index, and a fresh world
       must not open with slot 0 already marked for a move. */
    game->inv_source = INV_SOURCE_NONE;
    game->catalog_index = 0;
    game->break_cooldown = 0.0f;
    game->place_cooldown = 0.0f;
    game->walk_phase = 0.0f;
    game->held_swing = 0.0f;
    game->step_pip = 0;
    game->nav_repeat_timer = -1.0f;
    game->autosave_timer = AUTOSAVE_SECONDS;
    game->anim_time = 0.0f;
    game->tick_div = 0;
    game->smoke_timer = 0.0f;
    game->weather = WEATHER_CLEAR;
    game->weather_timer = 20.0f;
    game->ambient_rain_timer = 0.9f;
    game->ambient_thunder_timer = 13.0f;
    game->ambient_mob_timer = 7.0f;
    game->menu_confirm = 0;
    game->target_x = -1;
    game->target_y = -1;
    game->target_z = -1;
    game->mining_progress = 0.0f;
    game->mining_x = -1;
    game->mining_y = -1;
    game->mining_z = -1;
    game->mining_block = BLOCK_AIR;
    game->dig_tick_step = 0;
    game->health = MAX_PLAYER_HEALTH;
    game->food = MAX_PLAYER_FOOD;
    game->fall_start_y = 0.0f;
    game->air_timer = 0.0f;
    game->regen_timer = 0.0f;
    game->flying = 0;
    game->jump_tap_timer = 0.0f;
    game->look_hold_yaw = 0.0f;
    game->look_hold_pitch = 0.0f;
    game->burn_timer = 0.0f;
    game->burn_acc = 0.0f;
    game->hazard_acc = 0.0f;
    memset(game->items, 0, sizeof(game->items));
    game->item_count = 0;
    memset(game->arrows, 0, sizeof(game->arrows));
    memset(game->falling, 0, sizeof(game->falling));
    memset(game->vehicles, 0, sizeof(game->vehicles));
    game->riding = 0;
    memset(game->break_particles, 0, sizeof(game->break_particles));
    /* A new world starts mob-free, seeded by the world so every witness run
       replays the same encounters. */
    mobs_init(&game->mobs, seed);
    game->step_pip = 0;
    /* A fresh world arms the first-60s hint tour and clears any stale push;
       a loaded world disables the tour at the end of game_load. */
    game->hints_elapsed = 0.0f;
    game->hint_timer = HINT_FIRST_DELAY;
    game->hint_index = 0;
    game->hint_bits = 0;
    game->knockback_x = 0.0f;
    game->knockback_z = 0.0f;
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
    case BLOCK_SANDSTONE: return PICKAXE_WOOD;
    case BLOCK_NETHER_BRICK: return PICKAXE_WOOD;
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
    /* The wear lands on the hand's own slot, never on a detached counter:
       the pool stays the single source of every number the screen shows. */
    const uint8_t focus = game->hotbar_index < 9
                              ? game->hotbar[game->hotbar_index]
                              : HOTBAR_EMPTY;
    if (focus < INV_SLOT_LIMIT && game->slots[focus].count > 0 &&
        game->slots[focus].kind == RECIPE_TOOL &&
        game->slots[focus].durability > 0)
        game->slots[focus].durability--;
    /* A worn-out tool is gone: the slot empties (with a sentence, not
       silence) and the hand re-derives to empty. */
    if (focus < INV_SLOT_LIMIT && game->slots[focus].count > 0 &&
        game->slots[focus].kind == RECIPE_TOOL &&
        game->slots[focus].durability == 0) {
        inv_clear_slot(game->slots, focus);
        game_notify(game, STATUS_TOOL_BROKE);
    }
    game_sync_hand(game);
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

/* Furnace input ids carry their pool kind in the high bit: block ids pass
   through, material ids (raw pork, clay balls) are stored ORed with
   FURNACE_INPUT_MATERIAL. The record layout never changes, so v6 saves —
   blocks only, high bit clear — keep their meaning with no migration. */
#define FURNACE_INPUT_MATERIAL 0x80u
static uint8_t furnace_input_kind(uint8_t stored) {
    return (stored & FURNACE_INPUT_MATERIAL) ? RECIPE_MATERIAL : RECIPE_BLOCK;
}
static uint8_t furnace_input_id(uint8_t stored) {
    return (uint8_t)(stored & (uint8_t)~FURNACE_INPUT_MATERIAL);
}
static uint8_t furnace_input_store(uint8_t kind, uint8_t id) {
    return kind == RECIPE_MATERIAL ? (uint8_t)(id | FURNACE_INPUT_MATERIAL)
                                   : id;
}

static int furnace_contents_fit(const Game *game, const FurnaceEntity *f) {
    if (!f) return 1;
    if (f->input_count &&
        game_inv_room(game, furnace_input_kind(f->input_id),
                      furnace_input_id(f->input_id)) < f->input_count)
        return 0;
    if (f->fuel_count) {
        if (f->fuel_id == ITEM_COAL || f->fuel_id == ITEM_CHARCOAL ||
            f->fuel_id == ITEM_STICK || f->fuel_id == ITEM_LAVA_BUCKET) {
            if (game_inv_room(game, RECIPE_MATERIAL, f->fuel_id) <
                f->fuel_count)
                return 0;
        } else if (game_inv_room(game, RECIPE_BLOCK, f->fuel_id) <
                   f->fuel_count)
            return 0;
    }
    if (f->output_count) {
        if (f->output_id == BLOCK_GLASS || f->output_id == BLOCK_STONE) {
            if (game_inv_room(game, RECIPE_BLOCK, f->output_id) <
                f->output_count)
                return 0;
        } else if (game_inv_room(game, RECIPE_MATERIAL, f->output_id) <
                   f->output_count)
            return 0;
    }
    return 1;
}

static void furnace_collect(Game *game, const FurnaceEntity *f) {
    if (!f) return;
    /* Whatever the pool cannot hold drops at the furnace feet instead of
       vanishing: a full inventory must never delete smelted goods. */
    const float x = (float)f->x + 0.5f, y = (float)f->y + 1.0f,
                z = (float)f->z + 0.5f;
    if (f->input_count) {
        const uint8_t kind = furnace_input_kind(f->input_id);
        const uint8_t id = furnace_input_id(f->input_id);
        const unsigned left =
            game_inv_add(game, kind, id, f->input_count);
        /* A corrupt manifest can name an id outside the catalog; the pool
           refuses it, and the leftover must not become an invalid entity. */
        if (left && inv_kind_id_valid(kind, id))
            game_spawn_item(game, kind, id, (uint8_t)left,
                            x, y, z);
    }
    if (f->fuel_count) {
        const uint8_t kind = (f->fuel_id == ITEM_COAL || f->fuel_id == ITEM_CHARCOAL ||
                              f->fuel_id == ITEM_STICK ||
                              f->fuel_id == ITEM_LAVA_BUCKET)
                                 ? RECIPE_MATERIAL
                                 : RECIPE_BLOCK;
        const unsigned left = game_inv_add(game, kind, f->fuel_id, f->fuel_count);
        if (left && inv_kind_id_valid(kind, f->fuel_id))
            game_spawn_item(game, kind, f->fuel_id, (uint8_t)left, x, y, z);
    }
    if (f->output_count) {
        const uint8_t kind =
            (f->output_id == BLOCK_GLASS || f->output_id == BLOCK_STONE)
                ? RECIPE_BLOCK
                : RECIPE_MATERIAL;
        const unsigned left =
            game_inv_add(game, kind, f->output_id, f->output_count);
        if (left && inv_kind_id_valid(kind, f->output_id))
            game_spawn_item(game, kind, f->output_id, (uint8_t)left, x, y, z);
    }
}

/* The smelt the current input wants: 1 when the output slot can take it. */
static int furnace_has_room(const FurnaceEntity *f) {
    const uint8_t id = furnace_input_id(f->input_id);
    uint8_t expected = ITEM_IRON_INGOT;
    if (id == BLOCK_GOLD_ORE) expected = ITEM_GOLD_INGOT;
    else if (id == BLOCK_SAND) expected = BLOCK_GLASS;
    else if (id == BLOCK_COBBLESTONE) expected = BLOCK_STONE;
    else if (id == ITEM_PORK) expected = ITEM_COOKED_PORK;
    else if (id == ITEM_CLAY_BALL) expected = ITEM_BRICK;
    else if (id == BLOCK_WOOD) expected = ITEM_CHARCOAL;
    else if (id == BLOCK_CACTUS) expected = ITEM_CACTUS_GREEN;
    return f->output_count == 0 ||
           (f->output_id == expected && f->output_count < MATERIAL_STACK_LIMIT);
}

static int furnace_input_valid(const FurnaceEntity *f) {
    const uint8_t id = furnace_input_id(f->input_id);
    return (id == BLOCK_IRON_ORE || id == BLOCK_GOLD_ORE ||
            id == BLOCK_SAND || id == BLOCK_COBBLESTONE ||
            id == ITEM_PORK || id == ITEM_CLAY_BALL || id == BLOCK_WOOD ||
            id == BLOCK_CACTUS) &&
           f->input_count > 0;
}

static uint16_t furnace_fuel_ticks(uint8_t id) {
    if (id == ITEM_COAL || id == ITEM_CHARCOAL) return 1600;
    if (id == ITEM_LAVA_BUCKET) return 20000;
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
                    /* A lava bucket leaves its pail behind: to the pool when
                       it fits, at the furnace feet when it does not. The era
                       parks it in the fuel slot; a pail there would clog the
                       next bucket, so the pail travels instead. */
                    const int was_lava = f->fuel_id == ITEM_LAVA_BUCKET;
                    if (--f->fuel_count == 0) f->fuel_id = 0;
                    if (was_lava) {
                        const float px = (float)f->x + 0.5f,
                                    py = (float)f->y + 0.5f,
                                    pz = (float)f->z + 0.5f;
                        if (game_inv_add(game, RECIPE_MATERIAL, ITEM_BUCKET,
                                         1) != 0)
                            (void)game_spawn_item(game, RECIPE_MATERIAL,
                                                  ITEM_BUCKET, 1, px, py,
                                                  pz);
                    }
                }
            }
            if (f->burn_ticks > 0) {
                if (smeltable && ++f->cook_ticks >= 200) {
                    f->cook_ticks = 0;
                    --f->input_count;
                    const uint8_t in_id = furnace_input_id(f->input_id);
                    uint8_t result = ITEM_IRON_INGOT;
                    if (in_id == BLOCK_GOLD_ORE) result = ITEM_GOLD_INGOT;
                    else if (in_id == BLOCK_SAND) result = BLOCK_GLASS;
                    else if (in_id == BLOCK_COBBLESTONE)
                        result = BLOCK_STONE;
                    else if (in_id == ITEM_PORK) result = ITEM_COOKED_PORK;
                    else if (in_id == ITEM_CLAY_BALL) result = ITEM_BRICK;
                    else if (in_id == BLOCK_WOOD) result = ITEM_CHARCOAL;
                    else if (in_id == BLOCK_CACTUS)
                        result = ITEM_CACTUS_GREEN;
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
                game_mark_persistent_change(game);
            } else if (block == BLOCK_LIT_FURNACE && !f->burn_ticks) {
                (void)game_set_block(game, f->x, f->y, f->z, BLOCK_FURNACE);
                ++game->changed_blocks;
                game_mark_persistent_change(game);
            }
            if (f->burn_ticks != old_burn || f->cook_ticks != old_cook ||
                f->input_count != old_input || f->fuel_count != old_fuel ||
                f->output_count != old_output)
                game_mark_persistent_change(game);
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
            const uint8_t kind = furnace_input_kind(f->input_id);
            const uint8_t id = furnace_input_id(f->input_id);
            const unsigned left =
                game_inv_add(game, kind, id, f->input_count);
            const unsigned moved = (unsigned)f->input_count - left;
            if (!moved) return 0;
            f->input_count = (uint8_t)left;
            if (!f->input_count) f->input_id = 0;
            return 1;
        }
        /* First smeltable found, blocks before materials: the era has no
           priority here, but a furnace that eats pork before ore would read
           as broken, so ore stays first. */
        static const uint8_t block_inputs[] = {
            BLOCK_IRON_ORE, BLOCK_GOLD_ORE, BLOCK_SAND, BLOCK_COBBLESTONE,
            BLOCK_CACTUS, BLOCK_WOOD};
        static const uint8_t material_inputs[] = {ITEM_PORK, ITEM_CLAY_BALL};
        uint8_t id = 0, kind = RECIPE_BLOCK;
        for (size_t i = 0; i < sizeof(block_inputs); ++i) {
            if (game_inv_count(game, RECIPE_BLOCK, block_inputs[i])) {
                id = block_inputs[i];
                kind = RECIPE_BLOCK;
                break;
            }
        }
        if (!id) {
            for (size_t i = 0; i < sizeof(material_inputs); ++i) {
                if (game_inv_count(game, RECIPE_MATERIAL,
                                   material_inputs[i])) {
                    id = material_inputs[i];
                    kind = RECIPE_MATERIAL;
                    break;
                }
            }
        }
        if (!id) return 0;
        const unsigned have = game_inv_count(game, kind, id);
        if (!have) return 0;
        const unsigned take = have < 64u ? have : 64u;
        f->input_count = (uint8_t)game_inv_remove(game, kind, id, take);
        if (!f->input_count) return 0;
        f->input_id = furnace_input_store(kind, id);
        return 1;
    }
    if (slot == 1) {
        if (f->fuel_count) {
            const uint8_t id = f->fuel_id;
            const uint8_t kind =
                (id == ITEM_COAL || id == ITEM_CHARCOAL || id == ITEM_STICK ||
                 id == ITEM_LAVA_BUCKET)
                    ? RECIPE_MATERIAL
                    : RECIPE_BLOCK;
            const unsigned left = game_inv_add(game, kind, id, f->fuel_count);
            const unsigned moved = (unsigned)f->fuel_count - left;
            if (!moved) return 0;
            f->fuel_count = (uint8_t)left;
            if (!f->fuel_count) f->fuel_id = 0;
            return 1;
        }
        uint8_t id = game_inv_count(game, RECIPE_MATERIAL, ITEM_COAL) ? ITEM_COAL
                    : game_inv_count(game, RECIPE_MATERIAL, ITEM_CHARCOAL) ? ITEM_CHARCOAL
                    : game_inv_count(game, RECIPE_MATERIAL, ITEM_STICK) ? ITEM_STICK
                    : game_inv_count(game, RECIPE_BLOCK, BLOCK_PLANKS) ? BLOCK_PLANKS
                    : game_inv_count(game, RECIPE_BLOCK, BLOCK_WOOD) ? BLOCK_WOOD
                    : ITEM_LAVA_BUCKET;
        uint8_t kind = (id == ITEM_COAL || id == ITEM_CHARCOAL || id == ITEM_STICK ||
                        id == ITEM_LAVA_BUCKET)
                           ? RECIPE_MATERIAL
                           : RECIPE_BLOCK;
        const unsigned have = game_inv_count(game, kind, id);
        if (!have) return 0;
        const unsigned take = have < 64u ? have : 64u;
        f->fuel_count = (uint8_t)game_inv_remove(game, kind, id, take);
        if (!f->fuel_count) return 0;
        f->fuel_id = id;
        return 1;
    }
    if (slot == 2 && f->output_count) {
        const int is_block =
            f->output_id == BLOCK_GLASS || f->output_id == BLOCK_STONE;
        const uint8_t kind = is_block ? RECIPE_BLOCK : RECIPE_MATERIAL;
        const unsigned left =
            game_inv_add(game, kind, f->output_id, f->output_count);
        const unsigned moved = (unsigned)f->output_count - left;
        if (!moved) return 0;
        f->output_count = (uint8_t)left;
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
       can be tested against the cell's own passage rather than the whole ray.
       It is also the reach gate: a cell entered within reach is always
       tested, even when the far boundary already lies past it (diagonal rays
       used to go blind a block early because the gate read the exit). */
    float travelled = 0.0f;
    for (int step = 0; step < 32; ++step) {
        if (travelled > REACH) break;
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
    INTERACT_NOT_BLOCK,     /* the hand holds a tool, food or nothing */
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
    if (required <= pickaxe_harvest_level(game)) return 1;
    return block == BLOCK_STONE;
}

/* Chooses the toast for a refused placement. One place decides, so the two
   call sites cannot disagree about what "no target" reads as. */
static uint8_t placement_status(InteractResult result) {
    switch (result) {
        case INTERACT_NO_TARGET: return STATUS_NOTHING_TO_BUILD_ON;
        case INTERACT_BLOCKED: return STATUS_TOO_CLOSE;
        case INTERACT_NO_STOCK: return STATUS_NO_BLOCKS_LEFT;
        case INTERACT_NOT_BLOCK: return STATUS_NO_BLOCK_IN_HAND;
        default: return STATUS_CANNOT_PLACE;
    }
}

static void trigger_sand_gravel_fall(Game *game, int x, int start_y, int z) {
    if (!game || !game->world) return;
    for (int y = start_y; y < WORLD_HEIGHT; ++y) {
        const uint8_t id = game_block(game, x, y, z);
        if (id != BLOCK_SAND && id != BLOCK_GRAVEL) break;
        if (y <= 0) break;
        const uint8_t below = game_block(game, x, y - 1, z);
        if (below != BLOCK_AIR && below != BLOCK_WATER &&
            below != BLOCK_FLOWING_WATER && below != BLOCK_STATIONARY_LAVA &&
            below != BLOCK_FLOWING_LAVA && below != BLOCK_TALL_GRASS &&
            below != BLOCK_DANDELION && below != BLOCK_ROSE)
            continue;
        /* Unsupported: become a falling entity and animate down. When the
           pool is full, fall back to the old teleport (same target scan)
           so a block is never lost to congestion. */
        if (falling_spawn(game, id, x, y, z)) {
            (void)game_set_block(game, x, y, z, BLOCK_AIR);
            (void)game_set_meta(game, x, y, z, 0);
            game->changed_blocks++;
            game_mark_persistent_change(game);
            continue;
        }
        int target_y = y;
        while (target_y > 0) {
            const uint8_t under = game_block(game, x, target_y - 1, z);
            if (under == BLOCK_AIR || under == BLOCK_WATER ||
                under == BLOCK_FLOWING_WATER ||
                under == BLOCK_STATIONARY_LAVA ||
                under == BLOCK_FLOWING_LAVA ||
                under == BLOCK_TALL_GRASS || under == BLOCK_DANDELION ||
                under == BLOCK_ROSE) {
                target_y--;
            } else {
                break;
            }
        }
        if (target_y != y) {
            (void)game_set_block(game, x, y, z, BLOCK_AIR);
            (void)game_set_meta(game, x, y, z, 0);
            (void)game_set_block(game, x, target_y, z, id);
            (void)game_set_meta(game, x, target_y, z, 0);
            game->changed_blocks++;
            game_mark_persistent_change(game);
        }
    }
}

/* block_is_leaf() and block_is_wood() live in game.h: the deferred world
   simulation asks the same question, and one definition is the only way
   "what counts as a trunk" cannot drift between the rules that fell a tree
   and the rules that let its canopy rot. */

static int leaf_has_wood_near(const Game *game, int x, int y, int z, int r) {
    for (int dx = -r; dx <= r; ++dx) {
        for (int dz = -r; dz <= r; ++dz) {
            for (int dy = -r; dy <= r; ++dy) {
                const uint8_t b = game_block(game, x + dx, y + dy, z + dz);
                if (block_is_wood(b)) return 1;
            }
        }
    }
    return 0;
}

static void trigger_leaf_decay_around(Game *game, int x, int y, int z) {
    if (!game || !game->world) return;
    for (int dx = -4; dx <= 4; ++dx) {
        for (int dz = -4; dz <= 4; ++dz) {
            for (int dy = -3; dy <= 4; ++dy) {
                const int lx = x + dx;
                const int ly = y + dy;
                const int lz = z + dz;
                if (ly < 0 || ly >= WORLD_HEIGHT) continue;
                const uint8_t b = game_block(game, lx, ly, lz);
                if (block_is_leaf(b) && !leaf_has_wood_near(game, lx, ly, lz, 4)) {
                    (void)game_set_block(game, lx, ly, lz, BLOCK_AIR);
                    (void)game_set_meta(game, lx, ly, lz, 0);
                    const uint32_t roll = block_drop_roll(game, lx, ly, lz);
                    if (game->game_mode == GAME_MODE_SURVIVAL) {
                        /* The era's 1-in-16 sapling; apples fall from oak. */
                        if ((roll & 15u) == 0u) {
                            (void)game_spawn_item(game, RECIPE_BLOCK, BLOCK_SAPLING, 1,
                                                  (float)lx + 0.5f, (float)ly + 0.5f, (float)lz + 0.5f);
                        } else if (b == BLOCK_LEAVES &&
                                   ((roll >> 8) % 200u) == 0u) {
                            (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_APPLE, 1,
                                                  (float)lx + 0.5f, (float)ly + 0.5f, (float)lz + 0.5f);
                        }
                    }
                    game->changed_blocks++;
                    game_mark_persistent_change(game);
                }
            }
        }
    }
}

static ChestEntity *game_chest_at(Game *game, int x, int y, int z, int create) {
    if (!game) return NULL;
    for (uint8_t i = 0; i < game->chest_count; ++i) {
        if (game->chests[i].x == (int16_t)x &&
            game->chests[i].y == (int16_t)y &&
            game->chests[i].z == (int16_t)z) {
            return &game->chests[i];
        }
    }
    if (!create || game->chest_count >= CHEST_ENTITY_LIMIT) return NULL;
    ChestEntity *c = &game->chests[game->chest_count++];
    memset(c, 0, sizeof(*c));
    c->x = (int16_t)x;
    c->y = (int16_t)y;
    c->z = (int16_t)z;
    /* A chest the generator placed in a dungeon is stocked the first time a
       record exists for it; the record then persists like any other chest. */
    if (game->dimension == 0 &&
        worldgen_dungeon_chest_at(game->seed, MINENANO_WORLDGEN_VERSION, x, y,
                                  z))
        game_dungeon_loot(game->seed, x, y, z, c->slots);
    return c;
}

/* Dungeon chest loot: the era's pool minus what this game lacks (no saddle,
   no music disc), 8 rolls, weight-picked. */
static const struct {
    uint8_t item, min, max, weight;
} DUNGEON_LOOT[] = {
    {ITEM_BREAD, 1, 1, 10},      {ITEM_WHEAT, 1, 4, 10},
    {ITEM_IRON_INGOT, 1, 4, 10}, {ITEM_REDSTONE_DUST, 1, 4, 10},
    {ITEM_SULPHUR, 1, 4, 10},    {ITEM_STRING, 1, 4, 10},
    {ITEM_BONE, 1, 4, 10},       {ITEM_BUCKET, 1, 1, 10},
    {ITEM_SEEDS, 1, 4, 10},      {ITEM_GOLD_INGOT, 1, 4, 5},
    {ITEM_EGG, 1, 2, 5},         {ITEM_COAL, 1, 4, 5},
    {ITEM_GOLDEN_APPLE, 1, 1, 1},
};
#define DUNGEON_LOOT_COUNT     ((int)(sizeof(DUNGEON_LOOT) / sizeof(DUNGEON_LOOT[0])))

void game_dungeon_loot(uint32_t seed, int x, int y, int z,
                       InvSlot out[CHEST_SLOT_COUNT]) {
    if (!out) return;
    memset(out, 0, sizeof(InvSlot) * CHEST_SLOT_COUNT);
    uint32_t total = 0;
    for (int i = 0; i < DUNGEON_LOOT_COUNT; ++i) total += DUNGEON_LOOT[i].weight;
    uint32_t rng = seed * 2654435761u ^ (uint32_t)x * 73856093u ^
                   (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u ^
                   0xd0c1e5u;
    for (int roll = 0; roll < 8; ++roll) {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        uint32_t pick = (rng >> 3) % total;
        int e = 0;
        while (pick >= DUNGEON_LOOT[e].weight) pick -= DUNGEON_LOOT[e++].weight;
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        const unsigned span = (unsigned)DUNGEON_LOOT[e].max -
                              DUNGEON_LOOT[e].min + 1u;
        const uint8_t count =
            (uint8_t)(DUNGEON_LOOT[e].min + (rng >> 3) % span);
        /* Random slot; a taken one probes forward, so no roll is lost. */
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        int slot = (int)((rng >> 3) % CHEST_SLOT_COUNT);
        while (out[slot].count != 0) slot = (slot + 1) % CHEST_SLOT_COUNT;
        out[slot].kind = RECIPE_MATERIAL;
        out[slot].id = DUNGEON_LOOT[e].item;
        out[slot].count = count;
    }
}

const ChestEntity *game_get_chest_at(const Game *game, int x, int y, int z) {
    if (!game) return NULL;
    for (uint8_t i = 0; i < game->chest_count; ++i) {
        if (game->chests[i].x == (int16_t)x &&
            game->chests[i].y == (int16_t)y &&
            game->chests[i].z == (int16_t)z) {
            return &game->chests[i];
        }
    }
    return NULL;
}

static uint8_t game_held_material(const Game *game) {
    if (!game || game->hotbar_index >= 9) return 0xff;
    const uint8_t focus = game->hotbar[game->hotbar_index];
    if (focus < INV_SLOT_LIMIT && game->slots[focus].count > 0 &&
        game->slots[focus].kind == RECIPE_MATERIAL) {
        return game->slots[focus].id;
    }
    return 0xff;
}

/* A list, not a range: gold armor was appended after the Nether items, so the
   armor ids stopped being contiguous. Keeping the range test here would have
   made every gold piece unwearable (and silently reported NOT ARMOR). */
static int item_is_armor(uint8_t item_id) {
    switch (item_id) {
    case ITEM_LEATHER_HELMET:
    case ITEM_LEATHER_CHESTPLATE:
    case ITEM_LEATHER_LEGGINGS:
    case ITEM_LEATHER_BOOTS:
    case ITEM_IRON_HELMET:
    case ITEM_IRON_CHESTPLATE:
    case ITEM_IRON_LEGGINGS:
    case ITEM_IRON_BOOTS:
    case ITEM_DIAMOND_HELMET:
    case ITEM_DIAMOND_CHESTPLATE:
    case ITEM_DIAMOND_LEGGINGS:
    case ITEM_DIAMOND_BOOTS:
    case ITEM_GOLD_HELMET:
    case ITEM_GOLD_CHESTPLATE:
    case ITEM_GOLD_LEGGINGS:
    case ITEM_GOLD_BOOTS:
        return 1;
    default:
        return 0;
    }
}

static int armor_slot_for(uint8_t item_id) {
    if (item_id == ITEM_LEATHER_HELMET || item_id == ITEM_IRON_HELMET || item_id == ITEM_DIAMOND_HELMET ||
        item_id == ITEM_GOLD_HELMET) return 0;
    if (item_id == ITEM_LEATHER_CHESTPLATE || item_id == ITEM_IRON_CHESTPLATE || item_id == ITEM_DIAMOND_CHESTPLATE ||
        item_id == ITEM_GOLD_CHESTPLATE) return 1;
    if (item_id == ITEM_LEATHER_LEGGINGS || item_id == ITEM_IRON_LEGGINGS || item_id == ITEM_DIAMOND_LEGGINGS ||
        item_id == ITEM_GOLD_LEGGINGS) return 2;
    if (item_id == ITEM_LEATHER_BOOTS || item_id == ITEM_IRON_BOOTS || item_id == ITEM_DIAMOND_BOOTS ||
        item_id == ITEM_GOLD_BOOTS) return 3;
    return -1;
}

/* Materials the hand can hold and USE: a bow or a bucket is not a placeable
   block, so the place button means "use the item" while one is focused. These
   are the only material ids a hotbar shortcut may reference (game_hotbar_bind),
   the only ones game_held_material returns for an action, and — exported — the
   one rule the save loader and the hotbar renderer use to decide whether a
   shortcut is live. Three copies of this list used to exist; they drift the
   moment a fourth item is added, so there is one now. */
int game_item_is_hand_item(uint8_t item_id) {
    return item_id == ITEM_BOW || item_id == ITEM_BUCKET ||
           item_id == ITEM_WATER_BUCKET || item_id == ITEM_LAVA_BUCKET ||
           /* An egg or a snowball is thrown and a milk bucket is drunk: all
              are "use the item", none places a block. Flint and steel lights
              what is aimed at instead of placing. */
           item_id == ITEM_EGG || item_id == ITEM_SNOWBALL ||
           item_id == ITEM_MILK_BUCKET || item_id == ITEM_FLINT_AND_STEEL ||
           /* A cart or a boat places onto rail or water, never as a block. */
           item_id == ITEM_MINECART || item_id == ITEM_BOAT ||
           /* Dyes recolor wool in hand; lapis doubles as blue dye. */
           item_id == ITEM_ROSE_RED || item_id == ITEM_DANDELION_YELLOW ||
           item_id == ITEM_CACTUS_GREEN || item_id == ITEM_BONEMEAL ||
           item_id == ITEM_LAPIS_LAZULI ||
           /* A gold ingot is offered to a calm pigman in reach: barter, not
              placement. */
           item_id == ITEM_GOLD_INGOT;
}

static int armor_defense_points(uint8_t item_id) {
    switch (item_id) {
    case ITEM_LEATHER_HELMET: return 1;
    case ITEM_LEATHER_CHESTPLATE: return 3;
    case ITEM_LEATHER_LEGGINGS: return 2;
    case ITEM_LEATHER_BOOTS: return 1;
    case ITEM_IRON_HELMET: return 2;
    case ITEM_IRON_CHESTPLATE: return 6;
    case ITEM_IRON_LEGGINGS: return 5;
    case ITEM_IRON_BOOTS: return 2;
    case ITEM_DIAMOND_HELMET: return 3;
    case ITEM_DIAMOND_CHESTPLATE: return 8;
    case ITEM_DIAMOND_LEGGINGS: return 6;
    case ITEM_DIAMOND_BOOTS: return 3;
    /* Gold sits below iron in defense but above leather, the era's table. */
    case ITEM_GOLD_HELMET: return 2;
    case ITEM_GOLD_CHESTPLATE: return 5;
    case ITEM_GOLD_LEGGINGS: return 3;
    case ITEM_GOLD_BOOTS: return 1;
    default: return 0;
    }
}

int game_armor_defense_total(const Game *game) {
    if (!game) return 0;
    int total = 0;
    for (int i = 0; i < 4; ++i) {
        if (game->armor[i] == 0 || game->armor_durability[i] == 0) continue;
        total += armor_defense_points(game->armor[i]);
    }
    return total;
}

/* Era hits-to-break per piece: leather wears fast, diamond lasts. A broken
   piece (0 hits left) gives no defense even before it is cleared. */
uint16_t armor_max_durability(uint8_t item_id) {
    switch (item_id) {
    case ITEM_LEATHER_HELMET: return 55;
    case ITEM_LEATHER_CHESTPLATE: return 80;
    case ITEM_LEATHER_LEGGINGS: return 75;
    case ITEM_LEATHER_BOOTS: return 65;
    case ITEM_IRON_HELMET: return 165;
    case ITEM_IRON_CHESTPLATE: return 240;
    case ITEM_IRON_LEGGINGS: return 225;
    case ITEM_IRON_BOOTS: return 195;
    case ITEM_DIAMOND_HELMET: return 363;
    case ITEM_DIAMOND_CHESTPLATE: return 528;
    case ITEM_DIAMOND_LEGGINGS: return 495;
    case ITEM_DIAMOND_BOOTS: return 429;
    /* Gold frays fast: the era's 77/112/105/91, just above leather. */
    case ITEM_GOLD_HELMET: return 77;
    case ITEM_GOLD_CHESTPLATE: return 112;
    case ITEM_GOLD_LEGGINGS: return 105;
    case ITEM_GOLD_BOOTS: return 91;
    default: return 0;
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
        game->hint_bits |= (uint8_t)(1u << HINT_MINE);
        const FurnaceEntity *furnace =
            (harvested == BLOCK_FURNACE || harvested == BLOCK_LIT_FURNACE)
                ? game_furnace_at(game, hx, hy, hz) : NULL;
        const DispenserEntity *dispenser = harvested == BLOCK_DISPENSER
                                               ? dispenser_at(game, hx, hy, hz,
                                                              0)
                                               : NULL;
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
        /* Ice never drops: it melts back into water where it stood. */
        if (!creative && harvested == BLOCK_ICE) {
            (void)game_set_block(game, hx, hy, hz, BLOCK_WATER);
            (void)game_set_meta(game, hx, hy, hz, 0);
            emit_break_particles(game, harvested, hx, hy, hz,
                                 BREAK_PARTICLES_PER_BREAK);
            game->held_swing = 1.0f;
            game_audio(material_break_sound(harvested));
            game->changed_blocks++;
            game_mark_persistent_change(game);
            return;
        }
        if (!break_will_remove(game, harvested)) return;
        if (!creative &&
            mining_required_tier(harvested) > pickaxe_harvest_level(game)) {
            /* Stone by hand: it still breaks (and wears the tool), but the
               drop rules say nothing comes out. Gated ores and obsidian stay
               intact — break_will_remove already sent those back above. */
            remove_door_pair(game, hx, hy, hz);
            remove_piston_head(game, hx, hy, hz);
            if (harvested == BLOCK_DISPENSER) {
                const DispenserEntity *early =
                    dispenser_at(game, hx, hy, hz, 0);
                dispenser_spill(game, early);
                dispenser_remove(game, hx, hy, hz);
            }
            /* The write itself owns the follow-ups: sand above falls and a
               felled trunk's canopy decays inside game_set_block. */
            (void)game_set_block(game, hx, hy, hz, BLOCK_AIR);
            (void)game_set_meta(game, hx, hy, hz, 0);
            emit_break_particles(game, harvested, hx, hy, hz,
                                 BREAK_PARTICLES_PER_BREAK);
            game->held_swing = 1.0f;   /* view-model pulse */
            game_audio(material_break_sound(harvested));
            wear_tool(game);
            game->changed_blocks++;
            game_mark_persistent_change(game);
            return;
        }
        uint8_t material = 0, material_amount = 0;
        int drops_material =
            ore_material_drop(harvested, pickaxe_harvest_level(game), &material,
                              &material_amount);
        if (!drops_material && harvested == BLOCK_GRAVEL &&
            block_drop_roll(game, hx, hy, hz) % 10u == 0u) {
            material = ITEM_FLINT;
            material_amount = 1;
            drops_material = 1;
            drops_block = 0;
        }
        /* Clay fires into brick: the block breaks into four balls. */
        if (!drops_material && harvested == BLOCK_CLAY) {
            material = ITEM_CLAY_BALL;
            material_amount = 4;
            drops_material = 1;
            drops_block = 0;
        }
        /* Snow packs into balls: one per layer, four per block. */
        if (!drops_material && harvested == BLOCK_SNOW_LAYER) {
            material = ITEM_SNOWBALL;
            material_amount = 1;
            drops_material = 1;
            drops_block = 0;
        }
        if (!drops_material && harvested == BLOCK_SNOW_BLOCK) {
            material = ITEM_SNOWBALL;
            material_amount = 4;
            drops_material = 1;
            drops_block = 0;
        }
        /* Webs give string to the sword and nothing to the hand. */
        if (!drops_material && harvested == BLOCK_COBWEB) {
            if (game->tool_kind == TOOL_SWORD) {
                material = ITEM_STRING;
                material_amount = 1;
                drops_material = 1;
            }
            drops_block = 0;
        }
        /* Grass seeds and dead sticks: the renewable start of farming. */
        if (!drops_material && harvested == BLOCK_TALL_GRASS &&
            (block_drop_roll(game, hx, hy, hz) & 7u) == 0u) {
            material = ITEM_SEEDS;
            material_amount = 1;
            drops_material = 1;
            drops_block = 0;
        } else if (harvested == BLOCK_TALL_GRASS) {
            drops_block = 0;
        }
        if (!drops_material && harvested == BLOCK_DEAD_BUSH) {
            const unsigned sticks =
                block_drop_roll(game, hx, hy, hz) % 3u;
            if (sticks > 0) {
                material = ITEM_STICK;
                material_amount = (uint8_t)sticks;
                drops_material = 1;
            }
            drops_block = 0;
        }
        /* Apples: the other leaf drop, oak only the way the era grew them.
           A leaf block that yielded neither a sapling nor itself
           (drops_block is already 0) occasionally carries one. */
        if (!drops_material && !drops_block && harvested == BLOCK_LEAVES &&
            (block_drop_roll(game, hx, hy, hz) >> 8) % 24u == 0u) {
            material = ITEM_APPLE;
            material_amount = 1;
            drops_material = 1;
        }
        /* Wheat harvest: a mature crop (stage 7) drops a wheat head plus
           0-3 seeds; anything younger drops at most one seed. A harvested
           crop never drops the crop block itself, so `drops_block` is cleared
           and the seeds ride in the spare slot below. */
        uint8_t bonus_id = 0, bonus_amount = 0;
        if (!drops_material && harvested == BLOCK_CROPS) {
            uint8_t meta = 0;
            if (world_get_meta(game->world, hx, hy, hz, &meta) !=
                WORLD_ACCESS_OK)
                meta = 0;
            uint8_t wheat = 0, seeds = 0;
            farm_drops(meta, block_drop_roll(game, hx, hy, hz), &wheat,
                       &seeds);
            if (wheat > 0) {
                material = ITEM_WHEAT;
                material_amount = wheat;
                drops_material = 1;
            }
            if (seeds > 0) {
                bonus_id = ITEM_SEEDS;
                bonus_amount = seeds;
            }
            drops_block = 0;
        }
        if (furnace && !furnace_contents_fit(game, furnace)) {
            game_notify(game, STATUS_INVENTORY_FULL);
            return;
        }
        /* The block always breaks; drops land as item entities so a full
           inventory never erases the harvest. */
        remove_door_pair(game, hx, hy, hz);
        remove_piston_head(game, hx, hy, hz);
        (void)game_set_block(game, hx, hy, hz, BLOCK_AIR);
        (void)game_set_meta(game, hx, hy, hz, 0);
        /* game_set_block owns the follow-ups: sand and gravel above a mined
           cell lose their support and fall, and a felled trunk lets its
           orphaned canopy decay. Centralised there so every way a block
           leaves the world (hand, tier-gated, decay, fire) gets the rules. */
        emit_break_particles(game, harvested, hx, hy, hz,
                             BREAK_PARTICLES_PER_BREAK);
        game->held_swing = 1.0f;   /* view-model pulse */
        game_audio(material_break_sound(harvested));
        const float drop_x = (float)hx + 0.5f;
        const float drop_y = (float)hy + 0.5f;
        const float drop_z = (float)hz + 0.5f;
        /* Creative has unlimited blocks, so a break leaves no drop behind. */
        if (!creative && drops_material) {
            material_amount = ore_material_amount(game, harvested, hx, hy, hz);
            (void)game_spawn_item(game, RECIPE_MATERIAL, material,
                                  material_amount, drop_x, drop_y, drop_z);
            if (bonus_amount > 0)
                (void)game_spawn_item(game, RECIPE_MATERIAL, bonus_id,
                                      bonus_amount, drop_x, drop_y, drop_z);
        } else if (!creative && drops_block &&
                   game_block_is_placeable(drop)) {
            (void)game_spawn_item(game, RECIPE_BLOCK, drop, 1, drop_x, drop_y,
                                  drop_z);
        }
        if (furnace) {
            furnace_collect(game, furnace);
            furnace_remove(game, hx, hy, hz);
        }
        if (dispenser) {
            dispenser_spill(game, dispenser);
            dispenser_remove(game, hx, hy, hz);
        }
        wear_tool(game);
        game->changed_blocks++;
        game_mark_persistent_change(game);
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
    /* Pistons push away from the placer: the yaw facing goes into meta
       bits 0..1 (bit 2 is the extended flag, set only by the redstone
       edge). No vertical pistons: placement has no pitch facing to store,
       which the power edge documents as its limit. */
    if (id == BLOCK_PISTON || id == BLOCK_STICKY_PISTON) {
        return (uint8_t)(placement_facing(game) & 0x3);
    }
    /* Dispensers fire away from the placer: same yaw facing in bits 0..1
       (bit 0x4 is the wired latch, set only by the redstone edge). */
    if (id == BLOCK_DISPENSER) {
        return (uint8_t)(placement_facing(game) & 0x3);
    }
    return 0;
}

/* Returns why the block did not appear, so the caller can say so. */
static InteractResult place_target(Game *game) {
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz))
        return INTERACT_NO_TARGET;
    const int creative_place = game->game_mode == GAME_MODE_CREATIVE;
    /* Hoe and seeds are used on the world, not placed into it. With a hoe
       equipped, a top-face click on grass or dirt tills it into farmland
       (open sky above required); otherwise, a top-face click on farmland
       plants one seed from stock. Both use the placement repeat, swing and
       sound, and never consume the selected block. */
    const int face_top = (lx == hx && lz == hz && ly == hy + 1);
    const uint8_t hit_id = game_block(game, hx, hy, hz);
    if (face_top && game->tool_kind == TOOL_HOE &&
        farm_can_till(hit_id) &&
        game_block(game, lx, ly, lz) == BLOCK_AIR) {
        if (ly < 1 || ly >= WORLD_HEIGHT - 1) return INTERACT_REFUSED;
        if (game_set_block(game, hx, hy, hz, farm_till_block(hit_id)) !=
            WORLD_ACCESS_OK)
            return INTERACT_REFUSED;
        (void)game_set_meta(game, hx, hy, hz, 0);
        /* Tilling sometimes turns up a seed, the way breaking tall grass
           does: survival's first seeds come from the hoe, not from luck. */
        if (!creative_place &&
            (block_drop_roll(game, hx, hy, hz) >> 16) % 8u == 0u) {
            if (game_inv_add(game, RECIPE_MATERIAL, ITEM_SEEDS, 1))
                (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_SEEDS, 1,
                                      (float)hx + 0.5f, (float)hy + 1.5f,
                                      (float)hz + 0.5f);
        }
        wear_tool(game);
        game->held_swing = 1.0f;
        game->changed_blocks++;
        game_audio(MINENANO_SOUND_PLACE);
        game_mark_persistent_change(game);
        return INTERACT_OK;
    }
    if (face_top && hit_id == BLOCK_FARMLAND &&
        game_block(game, lx, ly, lz) == BLOCK_AIR) {
        if (ly < 1 || ly >= WORLD_HEIGHT - 1) return INTERACT_REFUSED;
        if (!creative_place &&
            game_inv_count(game, RECIPE_MATERIAL, ITEM_SEEDS) == 0)
            return INTERACT_NO_STOCK;
        if (game_set_block(game, lx, ly, lz, BLOCK_CROPS) != WORLD_ACCESS_OK)
            return INTERACT_REFUSED;
        (void)game_set_meta(game, lx, ly, lz, 0);
        if (!creative_place)
            (void)game_inv_remove(game, RECIPE_MATERIAL, ITEM_SEEDS, 1);
        game->held_swing = 1.0f;
        game->changed_blocks++;
        game_audio(MINENANO_SOUND_PLACE);
        game_mark_persistent_change(game);
        return INTERACT_OK;
    }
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
            if (!creative_place &&
                game_inv_count(game, RECIPE_BLOCK, BLOCK_SNOW_LAYER) == 0)
                return INTERACT_NO_STOCK;
            const uint8_t next =
                (uint8_t)((hit_meta & (uint8_t)~SHAPE_META_SNOW_MASK) |
                          (((hit_meta & SHAPE_META_SNOW_MASK) + 1u) &
                           SHAPE_META_SNOW_MASK));
            if (game_set_meta(game, hx, hy, hz, next) != WORLD_ACCESS_OK)
                return INTERACT_REFUSED;
            if (!creative_place)
                (void)game_inv_remove(game, RECIPE_BLOCK,
                                       game->selected_block, 1);
            game->held_swing = 1.0f;
            game->changed_blocks++;
            game_mark_persistent_change(game);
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
    /* The hand rule: only a held block stack places. Hoe tilling and seed
       planting above already ran on their own rules; everything below spends
       the selection, so a tool, food or empty hand stops here with its own
       sentence instead of spending a stale block. */
    if (game->selected_block == BLOCK_AIR) return INTERACT_NOT_BLOCK;
    if (!game_block_is_placeable(game->selected_block))
        return INTERACT_REFUSED;
    if (!creative_place &&
        game_inv_count(game, RECIPE_BLOCK, game->selected_block) == 0)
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
    /* Sand and gravel obey gravity the moment they are placed: a falling block
       set into mid-air drops to its support on the same press. */
    if (game->selected_block == BLOCK_SAND ||
        game->selected_block == BLOCK_GRAVEL)
        trigger_sand_gravel_fall(game, lx, ly, lz);
    /* Creative has unlimited blocks; survival consumes one from the hand's
       own slot, so the stack the bar shows is the stack that shrinks. The
       pool-wide fallback only runs when the hand desynced (never through
       the verbs, which all sync) and keeps the spend honest regardless. */
    if (!creative_place) {
        const uint8_t focus = game->hotbar_index < 9
                                  ? game->hotbar[game->hotbar_index]
                                  : HOTBAR_EMPTY;
        if (focus < INV_SLOT_LIMIT && game->slots[focus].count > 0 &&
            game->slots[focus].kind == RECIPE_BLOCK &&
            game->slots[focus].id == game->selected_block)
            game->slots[focus].count--;
        else
            (void)game_inv_remove(game, RECIPE_BLOCK, game->selected_block,
                                   1);
        game_sync_hand(game);
    }
    game->held_swing = 1.0f;   /* view-model pulse */
    game->changed_blocks++;
    game_mark_persistent_change(game);
    return INTERACT_OK;
}

/* ------------------------------------------------------------------------- */
/* Pause menu                                                                */
/* ------------------------------------------------------------------------- */

static void settings_changed(Game *game) { (void)game_save_settings(game); }

static uint32_t fresh_seed(void) {
    /* A pinned seed makes "new world" reproducible for the scripted session
       and any harness that needs a stable world (MINENANO_SEED, decimal or
       0x-prefixed hex). Without it the seed is time-based, as a player
       expects a new world to differ each time. */
    const char *pin = getenv("MINENANO_SEED");
    if (pin && pin[0]) {
        char *end = NULL;
        const unsigned long long value = strtoull(pin, &end, 0);
        if (end && end != pin && *end == '\0') return (uint32_t)value;
    }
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
        case MENU_SOUND:
            /* The platform driver applies this (main.c polls the setting);
               the game layer only stores and persists it. */
            game->settings.sound = !game->settings.sound;
            settings_changed(game);
            break;
        case MENU_DIFFICULTY:
            game->settings.difficulty = (uint8_t)(
                (game->settings.difficulty + 1) % DIFFICULTY_COUNT);
            game_apply_difficulty(game);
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
        case MENU_SOUND:
            game->settings.sound = !game->settings.sound;
            break;
        case MENU_DIFFICULTY:
            game->settings.difficulty = (uint8_t)(
                (game->settings.difficulty + 1) % DIFFICULTY_COUNT);
            game_apply_difficulty(game);
            break;
        default:
            break;
    }
    settings_changed(game);
}

/* ------------------------------------------------------------------------- */
/* SELECT WORLD                                                              */
/* ------------------------------------------------------------------------- */

/* Suggested names for a new world, cycled with left/right on the NAME row.
   Every entry fits WORLD_NAME_LIMIT and the font's alphabet. */
static const char *const world_name_suggestions[] = {
    "NEW WORLD", "OAK HILLS", "STONE VALLEY", "DEEP CAVES", "SNOW PEAKS",
    "SAND DUNES", "IRON RIDGE", "MOSSY GLEN", "BIRCH WOODS", "CLAY RIVER",
    "LAVA LAKE", "SKY ISLAND"
};
#define WORLD_NAME_SUGGESTION_COUNT \
    ((int)(sizeof(world_name_suggestions) / sizeof(world_name_suggestions[0])))

/* Letter picker alphabet: up/down walks it at the cursor. */
static const char world_name_alphabet[] =
    " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";

static void world_menu_refresh(Game *game) {
    (void)game_world_slots_list(game->world_menu.slots);
}

/* CONTINUE follows the active slot: a saved world loads, a created-but-never-
   saved one regenerates from its seed. Without a slot it is the root world. */
static void title_probe_continue(Game *game) {
    WorldMenu *wm = &game->world_menu;
    const int active = game_world_slot_active();
    wm->continue_slot = (int8_t)active;
    if (active >= 0) {
        WorldSlotInfo info;
        game_world_slot_read(active, &info);
        game->main_menu_has_save = info.state == WORLD_SLOT_READY ||
                                   info.state == WORLD_SLOT_FRESH;
    } else {
        game->main_menu_has_save = game_probe_save() == SAVE_PROBE_VALID;
    }
}

void game_open_title(Game *game, int use_slots) {
    if (!game) return;
    memset(&game->world_menu, 0, sizeof(game->world_menu));
    int moved = -1;
    if (use_slots) {
        moved = game_world_slots_migrate();
        const int last = game_world_slot_last_played();
        if (last >= 0) (void)game_world_slot_select(last);
    }
    const GameSaveProbe probe = game_probe_save();
    game->game_mode = GAME_MODE_SURVIVAL;
    game->main_menu_index = MAIN_CONTINUE;
    game->main_menu_settings = 0;
    game->main_menu = 1;
    game->world_ready = 0;
    title_probe_continue(game);
    if (probe == SAVE_PROBE_CORRUPT || probe == SAVE_PROBE_IO_ERROR) {
        game_notify_for(game, STATUS_LOAD_FAILED, 4.0f);
    } else if (moved >= 0) {
        game_notify_for(game, STATUS_WORLD_MOVED, 4.0f);
    } else if (probe == SAVE_PROBE_MISSING && game_legacy_save_exists()) {
        game_notify_for(game, STATUS_LEGACY_KEPT, 4.0f);
    }
}

/* Starts the world of an already-selected slot. A saved world loads (its
   manifest restores the mode); a fresh one regenerates from the seed in
   slot.txt, so any edits it flushed before a crash read back. */
static int world_start_selected(Game *game, const WorldSlotInfo *info) {
    if (info && info->state == WORLD_SLOT_FRESH) {
        game->game_mode = info->game_mode;
        if (!game_new_world(game, info->seed)) {
            game_notify(game, STATUS_NO_WORLD);
            return 0;
        }
        game_sync_hand(game);
        return 1;
    }
    if (!game_load(game)) {
        game_notify(game, STATUS_LOAD_FAILED);
        return 0;
    }
    return 1;
}

static void world_leave_title(Game *game) {
    game->world_menu.screen = WORLD_SCREEN_NONE;
    game->main_menu = 0;   /* stream the window from the frame loop */
}

static void world_list_open(Game *game, int index) {
    WorldMenu *wm = &game->world_menu;
    world_menu_refresh(game);
    wm->screen = WORLD_SCREEN_LIST;
    wm->editing = 0;
    wm->list_index = (uint8_t)(index >= 0 && index < WORLD_SLOT_COUNT ? index : 0);
}

static void world_back_to_title(Game *game) {
    /* The list may have deleted or created worlds: CONTINUE follows the
       most recently played one that is still there. */
    (void)game_world_slot_select(game_world_slot_last_played());
    title_probe_continue(game);
    game->world_menu.screen = WORLD_SCREEN_NONE;
    game->main_menu_index = MAIN_SELECT_WORLD;
}

static int world_name_taken(const Game *game, const char *name) {
    for (int i = 0; i < WORLD_SLOT_COUNT; ++i) {
        const WorldSlotInfo *slot = &game->world_menu.slots[i];
        if (slot->state != WORLD_SLOT_EMPTY && strcmp(slot->name, name) == 0)
            return 1;
    }
    return 0;
}

static void world_create_open(Game *game, int slot) {
    WorldMenu *wm = &game->world_menu;
    wm->screen = WORLD_SCREEN_CREATE;
    wm->slot = (uint8_t)slot;
    wm->row = CREATE_ROW_CREATE;
    wm->editing = 0;
    wm->cursor = 0;
    wm->game_mode = GAME_MODE_SURVIVAL;
    wm->seed = fresh_seed();
    wm->name_pick = 0;
    for (int i = 0; i < WORLD_NAME_SUGGESTION_COUNT; ++i) {
        if (!world_name_taken(game, world_name_suggestions[i])) {
            wm->name_pick = (uint8_t)i;
            break;
        }
    }
    snprintf(wm->name, sizeof(wm->name), "%s",
             world_name_suggestions[wm->name_pick]);
}

static void world_create_commit(Game *game) {
    WorldMenu *wm = &game->world_menu;
    game_world_name_sanitize(wm->name, wm->slot);
    if (!game_world_slot_create(wm->slot, wm->name, wm->seed, wm->game_mode) ||
        !game_world_slot_select(wm->slot)) {
        game_notify(game, STATUS_SAVE_FAILED);
        world_list_open(game, wm->slot);
        return;
    }
    game->game_mode = wm->game_mode;
    if (!game_new_world(game, wm->seed)) {
        game_notify(game, STATUS_NO_WORLD);
        world_list_open(game, wm->slot);
        return;
    }
    game_sync_hand(game);
    world_leave_title(game);
}

static void world_name_edit_begin(WorldMenu *wm) {
    /* The picker edits a fixed-width field; the pad is trimmed on exit. */
    size_t length = strlen(wm->name);
    wm->cursor = (uint8_t)(length < WORLD_NAME_LIMIT ? length
                                                     : WORLD_NAME_LIMIT - 1);
    while (length < WORLD_NAME_LIMIT) wm->name[length++] = ' ';
    wm->name[WORLD_NAME_LIMIT] = '\0';
    wm->editing = 1;
}

static void world_name_edit_update(WorldMenu *wm, uint32_t pressed) {
    const int letters = (int)sizeof(world_name_alphabet) - 1;
    if (pressed & (INPUT_FORWARD | INPUT_BACK)) {
        const char current = wm->name[wm->cursor];
        const char *at = current ? strchr(world_name_alphabet, current) : NULL;
        int index = at ? (int)(at - world_name_alphabet) : 0;
        index += (pressed & INPUT_FORWARD) ? 1 : letters - 1;
        wm->name[wm->cursor] = world_name_alphabet[index % letters];
    }
    if ((pressed & INPUT_STRAFE_LEFT) && wm->cursor > 0) --wm->cursor;
    if ((pressed & INPUT_STRAFE_RIGHT) && wm->cursor < WORLD_NAME_LIMIT - 1)
        ++wm->cursor;
    if (pressed & (INPUT_MENU_CONFIRM | INPUT_JUMP | INPUT_PLACE |
                   INPUT_MENU_CANCEL)) {
        game_world_name_sanitize(wm->name, wm->slot);
        wm->editing = 0;
    }
}

static void world_create_update(Game *game, uint32_t pressed) {
    WorldMenu *wm = &game->world_menu;
    if (wm->editing) {
        world_name_edit_update(wm, pressed);
        return;
    }
    if (pressed & INPUT_MENU_CANCEL) {
        world_list_open(game, wm->slot);
        return;
    }
    if (pressed & INPUT_FORWARD)
        wm->row = (uint8_t)((wm->row + CREATE_ROW_COUNT - 1) % CREATE_ROW_COUNT);
    if (pressed & INPUT_BACK)
        wm->row = (uint8_t)((wm->row + 1) % CREATE_ROW_COUNT);
    const int confirm =
        (pressed & (INPUT_MENU_CONFIRM | INPUT_JUMP | INPUT_PLACE)) != 0;
    const int side = (pressed & INPUT_STRAFE_RIGHT)  ? 1
                     : (pressed & INPUT_STRAFE_LEFT) ? -1
                                                     : 0;
    switch (wm->row) {
        case CREATE_ROW_NAME:
            if (side) {
                wm->name_pick =
                    (uint8_t)((wm->name_pick + WORLD_NAME_SUGGESTION_COUNT + side) %
                              WORLD_NAME_SUGGESTION_COUNT);
                snprintf(wm->name, sizeof(wm->name), "%s",
                         world_name_suggestions[wm->name_pick]);
            }
            if (confirm) world_name_edit_begin(wm);
            break;
        case CREATE_ROW_SEED:
            /* A new seed derived from the shown one, so a pinned
               MINENANO_SEED run stays reproducible through rerolls. */
            if (side || confirm) wm->seed = hash_u32(wm->seed ^ 0x9e3779b9u) + 1u;
            break;
        case CREATE_ROW_MODE:
            if (side || confirm)
                wm->game_mode = (uint8_t)((wm->game_mode + 1) % GAME_MODE_COUNT);
            break;
        case CREATE_ROW_CREATE:
            if (confirm) world_create_commit(game);
            break;
        case CREATE_ROW_CANCEL:
            if (confirm) world_list_open(game, wm->slot);
            break;
        default:
            break;
    }
}

static void world_delete_update(Game *game, uint32_t pressed) {
    WorldMenu *wm = &game->world_menu;
    if (pressed & (INPUT_FORWARD | INPUT_BACK)) wm->row = (uint8_t)(wm->row ^ 1u);
    const int confirm =
        (pressed & (INPUT_MENU_CONFIRM | INPUT_JUMP | INPUT_PLACE)) != 0;
    if ((pressed & INPUT_MENU_CANCEL) || (confirm && wm->row != 0)) {
        world_list_open(game, wm->slot);
        return;
    }
    if (!confirm) return;
    game_notify(game, game_world_slot_delete(wm->slot) ? STATUS_WORLD_DELETED
                                                       : STATUS_DELETE_FAILED);
    world_list_open(game, wm->slot);
}

static void world_list_update(Game *game, uint32_t pressed) {
    WorldMenu *wm = &game->world_menu;
    if (pressed & INPUT_MENU_CANCEL) {
        world_back_to_title(game);
        return;
    }
    if (pressed & INPUT_FORWARD)
        wm->list_index =
            (uint8_t)((wm->list_index + WORLD_SLOT_COUNT - 1) % WORLD_SLOT_COUNT);
    if (pressed & INPUT_BACK)
        wm->list_index = (uint8_t)((wm->list_index + 1) % WORLD_SLOT_COUNT);
    const WorldSlotInfo chosen = wm->slots[wm->list_index];
    if ((pressed & INPUT_TOGGLE_INVERT) && chosen.state != WORLD_SLOT_EMPTY) {
        wm->screen = WORLD_SCREEN_DELETE;
        wm->slot = wm->list_index;
        wm->row = 1;   /* CANCEL first: deleting takes a deliberate move */
        return;
    }
    if (!(pressed & (INPUT_MENU_CONFIRM | INPUT_JUMP | INPUT_PLACE))) return;
    if (chosen.state == WORLD_SLOT_EMPTY) {
        world_create_open(game, wm->list_index);
        return;
    }
    if (chosen.state == WORLD_SLOT_DAMAGED ||
        !game_world_slot_select(wm->list_index)) {
        game_notify(game, STATUS_LOAD_FAILED);
        return;
    }
    (void)game_world_slot_touch(wm->list_index);
    if (!world_start_selected(game, &chosen)) {
        world_menu_refresh(game);
        return;
    }
    world_leave_title(game);
}

static void main_menu_activate(Game *game) {
    if (game->main_menu_settings) {
        main_menu_settings_activate(game, game->main_menu_index);
        return;
    }
    switch (game->main_menu_index) {
        case MAIN_CONTINUE: {
            if (!game->main_menu_has_save) {
                game_notify(game, STATUS_NO_WORLD);
                return;
            }
            const int slot = game_world_slot_active();
            WorldSlotInfo info;
            game_world_slot_read(slot, &info);
            if (slot >= 0) (void)game_world_slot_touch(slot);
            if (!world_start_selected(game, slot >= 0 ? &info : NULL)) {
                game->main_menu_has_save = 0;
                return;
            }
            world_leave_title(game);
            break;
        }
        case MAIN_SELECT_WORLD: {
            const int active = game_world_slot_active();
            world_list_open(game, active >= 0 ? active : 0);
            break;
        }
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
    switch (game->world_menu.screen) {
        case WORLD_SCREEN_LIST: world_list_update(game, pressed); return;
        case WORLD_SCREEN_CREATE: world_create_update(game, pressed); return;
        case WORLD_SCREEN_DELETE: world_delete_update(game, pressed); return;
        default: break;
    }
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

/* Defined with the inventory screen below; the cycler repairs a consumed
   focus through it. */
static void inventory_cursor_move(Game *game, int delta);

/* The hand, derived. The focused hotbar shortcut names one pool slot and
   that slot's content is the hand: a tool slot means the tool (cache synced
   from the slot, placement id cleared so a pickaxe can never place dirt), a
   block stack means the block (tool cache cleared), anything else — food,
   empty, unbound — means neither. Creative keeps a virtual selection made
   from the catalog (placement without stock), so there an empty hand leaves
   selected_block alone; survival has no thin-air placement, so it clears.
   Callers: every path that changes the hand instead of touching the cache. */
void game_sync_hand(Game *game) {
    if (!game) return;
    const uint8_t old_tool = game->tool_kind;
    const uint8_t old_tier = game->pickaxe_tier;
    const uint8_t old_selected = game->selected_block;
    const uint8_t focus =
        game->hotbar_index < 9 ? game->hotbar[game->hotbar_index] : HOTBAR_EMPTY;
    const int live = focus < INV_SLOT_LIMIT && game->slots[focus].count > 0;
    if (live && game->slots[focus].kind == RECIPE_TOOL) {
        const InvSlot *slot = &game->slots[focus];
        game->tool_kind = TOOL_OUTPUT_KIND(slot->id);
        game->pickaxe_tier = TOOL_OUTPUT_TIER(slot->id);
        game->pickaxe_durability = slot->durability;
        game->selected_block = BLOCK_AIR;
    } else {
        game->tool_kind = TOOL_NONE;
        game->pickaxe_tier = PICKAXE_NONE;
        game->pickaxe_durability = 0;
        if (live && game->slots[focus].kind == RECIPE_BLOCK)
            game->selected_block = game->slots[focus].id;
        else if (game->game_mode != GAME_MODE_CREATIVE)
            game->selected_block = BLOCK_AIR;
    }
    /* Beta item-name popup: any hand change re-arms a short label window.
       The frame timer still watches selected_block for the catalog's virtual
       selections, which never pass through here. */
    if (game->tool_kind != old_tool || game->pickaxe_tier != old_tier ||
        game->selected_block != old_selected) {
        game->label_block = game->selected_block;
        game->label_timer = 2.5f;
    }
}

void game_hotbar_reset_default(Game *game) {    if (!game) return;
    int slots = MINENANO_HOTBAR_SLOTS;
    if (slots > 9) slots = 9;
    /* Bind each preferred block to its first stocked pool slot; unstocked
       preferences stay unbound instead of pretending. */
    for (int i = 0; i < slots; ++i) {
        const int found = game_find_block_slot(game, MINENANO_HOTBAR[i]);
        game->hotbar[i] = found < 0 ? HOTBAR_EMPTY : (uint8_t)found;
    }
    for (int i = slots; i < 9; ++i) game->hotbar[i] = HOTBAR_EMPTY;
    /* Focus starts where a fresh spawn's selection is: the dirt binding,
       else the first live shortcut. */
    game->hotbar_index = 0;
    int first_live = -1;
    for (int i = 0; i < 9; ++i) {
        if (game_hotbar_block(game, i) < 0) continue;
        if (first_live < 0) first_live = i;
        if (game_hotbar_block(game, i) == BLOCK_DIRT) {
            game->hotbar_index = (uint8_t)i;
            return;
        }
    }
    if (first_live >= 0) game->hotbar_index = (uint8_t)first_live;
    game_sync_hand(game);
}

int game_hotbar_assign(Game *game, int slot, uint8_t block) {
    if (!game || slot < 0 || slot >= 9 || block >= BLOCK_COUNT) return 0;
    int found = game_find_block_slot(game, block);
    if (found < 0) {
        if (game->game_mode != GAME_MODE_CREATIVE) return 0;
        /* Creative mints the shortcut's backing stack: placement never
           consumes there, so one item backs the shortcut indefinitely. A
           full pool refuses instead of evicting survival stock. */
        if (game_inv_add(game, RECIPE_BLOCK, block, 1)) return 0;
        found = game_find_block_slot(game, block);
        if (found < 0) return 0;
    }
    game->hotbar[slot] = (uint8_t)found;
    game->hotbar_index = (uint8_t)slot;
    game->selected_block = block;
    game_sync_hand(game);
    return 1;
}

/* Bind a shortcut straight to a pool slot: the inventory pane's QUICK
   TRANSFER / EQUIP. Unlike game_hotbar_assign this takes the slot itself, so
   pointing the bar at "the cobblestone stack I am looking at" needs no search
   and can never pick a different stack than the player selected. An empty
   slot clears the binding (the other direction of the same transfer). The
   shortcut then tracks that slot for the rest of the session: every pickup,
   consume and craft that changes it shows up in the bar immediately, which
   is the whole point of referencing rather than copying. */
int game_hotbar_bind(Game *game, int hotbar_slot, int inv_slot) {
    if (!game || hotbar_slot < 0 || hotbar_slot >= 9) return 0;
    if (inv_slot < 0 || inv_slot >= INV_SLOT_LIMIT) return 0;
    const InvSlot *slot = &game->slots[inv_slot];
    /* The bar holds whatever the pool holds: blocks place, tools work, and
       only food stays out (it is used from its slot, never held). An empty
       slot clears the binding (the other direction of the same transfer).
       The shortcut then tracks that slot for the rest of the session. */
    if (slot->count == 0) {
        game->hotbar[hotbar_slot] = HOTBAR_EMPTY;
        game->hotbar_index = (uint8_t)hotbar_slot;
        game_sync_hand(game);
        return 1;
    }
    if (slot->kind != RECIPE_BLOCK && slot->kind != RECIPE_TOOL &&
        !(slot->kind == RECIPE_MATERIAL && game_item_is_hand_item(slot->id)))
        return 0;
    game->hotbar[hotbar_slot] = (uint8_t)inv_slot;
    game->hotbar_index = (uint8_t)hotbar_slot;
    game_sync_hand(game);
    return 1;
}

int game_hotbar_slot(const Game *game, int hotbar_slot) {
    if (!game || hotbar_slot < 0 || hotbar_slot >= 9) return HOTBAR_EMPTY;
    return game->hotbar[hotbar_slot];
}

void game_hotbar_cycle(Game *game, int direction) {
    if (!game) return;
    /* Cycle the focus across live shortcuts: any stocked slot (block or
       tool) is a stop, because each slot has its usability and the hand
       follows the focus. An empty well is never a stop. */
    int index = game->hotbar_index < 9 ? game->hotbar_index : 0;
    for (int attempt = 0; attempt < 9; ++attempt) {
        index = (index + direction + 9) % 9;
        const uint8_t bound = game->hotbar[index];
        if (bound < INV_SLOT_LIMIT && game->slots[bound].count > 0) break;
    }
    game->hotbar_index = (uint8_t)index;
    game_sync_hand(game);
}

/* Cursor motion on the CATALOG pane: linear over the whole library, wrapping
   at both ends, because consultation must reach everything — including what
   the player does not own. The placement selection follows only when the
   entry can actually back it (creative: anything; survival: a stocked
   stack), so browsing never arms an empty hand. */
static void catalog_move(Game *game, int delta) {
    const int count = game_catalog_count();
    if (count <= 0) return;
    int index = (int)game->catalog_index + delta;
    index = ((index % count) + count) % count;
    game->catalog_index = (uint8_t)index;
    /* Creative alone selects from the catalog: the virtual selection places
       without stock. Survival never arms from here — the catalog is
       consultation only, and the hand follows hotbar slots, not browsing. */
    if (game->game_mode != GAME_MODE_CREATIVE) return;
    if (game_catalog_kind(index) != RECIPE_BLOCK) return;
    const uint8_t id = (uint8_t)game_catalog_id(index);
    game->selected_block = id;
}

/* Cursor motion on the INVENTORY pane: a 9-wide grid of the 36 slots,
   wrapping at both ends so every slot is reachable from every other. */
static void inventory_cursor_move(Game *game, int delta) {
    int index = (int)game->inv_cursor + delta;
    index = ((index % INV_SLOT_LIMIT) + INV_SLOT_LIMIT) % INV_SLOT_LIMIT;
    game->inv_cursor = (uint8_t)index;
    inventory_sync_mark(game);
}

/* ------------------------------------------------------------------------- */
/* Inventory pane: the six verbs                                             */
/* ------------------------------------------------------------------------- */
/*
   One screen, one cursor, one mark. `inv_cursor` is where the player is
   pointing, `inv_source` is what they picked up (an index into the pool, never
   a stack held outside it — so a save, a crash or closing the screen mid-move
   cannot drop an item). Every verb is "intent -> selection -> result": press
   A once to mark, move, press A again to place. No drag, no cursor to park,
   and every refusal says why.

   A       mark / unmark / move-merge-swap
   L+A     drop one (the whole stack when the mark is on that slot)
   L+X     split half of the mark into the pointed slot
   R       quick-transfer: bind the focused hotbar shortcut to the pointed
           slot, or clear it when the slot is empty
   Y       use: eat the food in the pointed slot
*/

/* Keep the mark meaningful: a slot index the pool no longer backs is a stale
   mark, and a stale mark would move something the player did not pick. */
static void inventory_sync_mark(Game *game) {
    if (game->inv_cursor >= INV_SLOT_LIMIT) game->inv_cursor = 0;
    if (game->inv_source == INV_SOURCE_NONE) return;
    if (game->inv_source >= INV_SLOT_LIMIT ||
        game->slots[game->inv_source].count == 0)
        game->inv_source = INV_SOURCE_NONE;
}

/* Where the screen opens: the first slot with something in it, so the detail
   line describes an item instead of an empty well on the first press. */
void game_inv_cursor_default(Game *game) {
    if (!game) return;
    if (game->inv_cursor < INV_SLOT_LIMIT &&
        game->slots[game->inv_cursor].count > 0)
        return;
    for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
        if (game->slots[i].count > 0) {
            game->inv_cursor = (uint8_t)i;
            return;
        }
    }
    game->inv_cursor = 0;
}

int game_inv_mark(Game *game, int slot) {
    if (!game || slot < 0 || slot >= INV_SLOT_LIMIT) return 0;
    inventory_sync_mark(game);
    game->inv_cursor = (uint8_t)slot;
    InvSlot *dst = &game->slots[slot];

    if (game->inv_source == INV_SOURCE_NONE) {
        if (dst->count == 0) {
            game_notify(game, STATUS_SELECT_SLOT);
            return 0;
        }
        game->inv_source = (uint8_t)slot;
        game_notify(game, STATUS_SELECTED);
        return 0;            /* nothing in the pool changed */
    }
    if (game->inv_source == (uint8_t)slot) {
        game->inv_source = INV_SOURCE_NONE;   /* second press: cancel */
        return 0;
    }

    const int source = game->inv_source;
    InvSlot *src = &game->slots[source];
    const uint8_t cap = (uint8_t)(dst->count == 0
                                      ? inv_stack_limit(src->kind)
                                      : inv_stack_limit(dst->kind));
    const int same = dst->count > 0 && dst->kind == src->kind &&
                     dst->id == src->id;
    if (dst->count > 0 && !same) {
        /* Something else is in the way: MOVE means the two exchange places. */
        inv_swap_slots(game->slots, source, slot);
        game->inv_source = INV_SOURCE_NONE;
        game_notify(game, STATUS_MOVED);
        game_mark_persistent_change(game);
        game_sync_hand(game);
        return 1;
    }
    if (same && src->kind == RECIPE_TOOL) {
        /* Two identical tools never merge (cap 1): MOVE exchanges their wear
           instead of refusing, so sorting tools feels like sorting blocks. */
        inv_swap_slots(game->slots, source, slot);
        game->inv_source = INV_SOURCE_NONE;
        game_notify(game, STATUS_MOVED);
        game_mark_persistent_change(game);
        game_sync_hand(game);
        return 1;
    }
    const unsigned want = src->count;
    const unsigned moved = inv_transfer(game->slots, source, slot, want, cap);
    if (moved == 0) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    if (game->slots[source].count == 0) game->inv_source = INV_SOURCE_NONE;
    game_notify(game, STATUS_MOVED);
    game_mark_persistent_change(game);
    game_sync_hand(game);
    return 1;
}

int game_inv_split(Game *game, int slot) {
    if (!game || slot < 0 || slot >= INV_SLOT_LIMIT) return 0;
    inventory_sync_mark(game);
    game->inv_cursor = (uint8_t)slot;
    if (game->inv_source == INV_SOURCE_NONE ||
        game->inv_source == (uint8_t)slot) {
        game_notify(game, STATUS_SELECT_SLOT);
        return 0;
    }
    const int source = game->inv_source;
    InvSlot *src = &game->slots[source];
    InvSlot *dst = &game->slots[slot];
    /* Tools do not split: half of an unstackable tool is not a thing, and
       silently moving the whole tool would lie about what SPLIT does. */
    if (src->kind == RECIPE_TOOL) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    if (dst->count > 0 &&
        (dst->kind != src->kind || dst->id != src->id)) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    const unsigned cap = inv_stack_limit(dst->count ? dst->kind : src->kind);
    const unsigned half = (unsigned)((src->count + 1u) / 2u);
    const unsigned moved = inv_transfer(game->slots, source, slot, half, cap);
    if (moved == 0) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    game_notify(game, STATUS_SPLIT);
    game_mark_persistent_change(game);
    game_sync_hand(game);
    return 1;
}

int game_inv_drop(Game *game, int slot) {
    if (!game || slot < 0 || slot >= INV_SLOT_LIMIT) return 0;
    inventory_sync_mark(game);
    game->inv_cursor = (uint8_t)slot;
    InvSlot *s = &game->slots[slot];
    if (s->count == 0) {
        game_notify(game, STATUS_NO_BLOCKS_LEFT);
        return 0;
    }
    /* Pointed at the marked slot: the whole stack goes. Anywhere else: one
       item, so the common case (shedding a surplus) is one press and the
       destructive one (emptying a stack) is deliberate. Tools go whole or
       not at all — one press, one tool — and a worn tool drops worn. */
    const int whole = game->inv_source == (uint8_t)slot;
    const uint8_t kind = s->kind, id = s->id;
    const uint8_t take = (uint8_t)(whole || kind == RECIPE_TOOL ? s->count : 1);
    const uint16_t worn = s->durability;
    const float fx = sinf(game->yaw), fz = cosf(game->yaw);
    s->count = (uint8_t)(s->count - take);
    if (s->count == 0) {
        game->inv_source = INV_SOURCE_NONE;
        s->durability = 0;
    }
    const float drop_x = game->x + fx * 1.5f;
    const float drop_y = game->y - PLAYER_EYE_HEIGHT + 1.2f;
    const float drop_z = game->z + fz * 1.5f;
    const int spawned =
        kind == RECIPE_TOOL
            ? game_spawn_item_worn(game, kind, id, take, drop_x, drop_y,
                                   drop_z, worn)
            : game_spawn_item(game, kind, id, take, drop_x, drop_y, drop_z);
    if (!spawned) {
        /* The world has no entity slot for it: put it back. A drop that
           fails must never destroy the stack. */
        s->count = (uint8_t)(s->count + take);
        s->durability = worn;
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    game_mark_persistent_change(game);
    game_sync_hand(game);
    game_notify(game, STATUS_DROPPED);
    return 1;
}

int game_inv_equip(Game *game, int slot) {
    if (!game || slot < 0 || slot >= INV_SLOT_LIMIT) return 0;
    inventory_sync_mark(game);
    game->inv_cursor = (uint8_t)slot;
    const int target = game->hotbar_index < 9 ? game->hotbar_index : 0;
    if (game->slots[slot].count == 0) {
        if (game->hotbar[target] == HOTBAR_EMPTY) {
            game_notify(game, STATUS_UNBOUND);
            return 0;
        }
        (void)game_hotbar_bind(game, target, slot);
        game_notify(game, STATUS_UNBOUND);
        return 0;
    }
    if (game->slots[slot].kind != RECIPE_BLOCK &&
        game->slots[slot].kind != RECIPE_TOOL) {
        /* Food stays out: it is used from its slot, never held. The bar
           holds what the hand can work — blocks to place, tools to work. */
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    if (!game_hotbar_bind(game, target, slot)) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    game_notify(game, STATUS_EQUIPPED);
    return 1;
}

int game_inv_use(Game *game, int slot) {
    if (!game || slot < 0 || slot >= INV_SLOT_LIMIT) return 0;
    inventory_sync_mark(game);
    game->inv_cursor = (uint8_t)slot;
    InvSlot *s = &game->slots[slot];
    /* Armor is worn from its slot: Y equips the pointed piece into its body
       slot, swapping whatever was already there back into the pool (or the
       ground if the pool is full, so a piece is never lost). This is the one
       use verb armor has; food below is the other. */
    if (s->count > 0 && s->kind == RECIPE_MATERIAL && item_is_armor(s->id)) {
        const int body = armor_slot_for(s->id);
        const uint8_t old = game->armor[body];
        const uint16_t old_worn = game->armor_durability[body];
        /* The incoming piece keeps its pool wear when the slot names one
           (a swapped-out piece round-trips below), otherwise it is fresh
           at full: equipping can never repair. */
        const uint16_t fresh =
            s->durability != 0 ? s->durability : armor_max_durability(s->id);
        game->armor[body] = s->id;
        game->armor_durability[body] = fresh;
        if (old != 0) {
            /* The displaced piece keeps its remainder: a worn piece takes
               its own empty slot (it must never merge into a fresh stack),
               an unworn one rejoins the pool normally, and with nowhere to
               go it drops worn at the feet rather than vanishing. */
            const uint16_t old_max = armor_max_durability(old);
            int kept = 0;
            if (old_worn > 0 && old_worn < old_max) {
                for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
                    if (game->slots[i].count != 0) continue;
                    game->slots[i].kind = RECIPE_MATERIAL;
                    game->slots[i].id = old;
                    game->slots[i].count = 1;
                    game->slots[i].durability = old_worn;
                    kept = 1;
                    break;
                }
            } else {
                kept = game_inv_add(game, RECIPE_MATERIAL, old, 1) == 0;
            }
            if (!kept)
                (void)game_spawn_item_worn(game, RECIPE_MATERIAL, old, 1,
                                           game->x,
                                           game->y - PLAYER_EYE_HEIGHT + 1.2f,
                                           game->z, old_worn);
        }
        s->count = (uint8_t)(s->count - 1);
        if (s->count == 0) {
            s->durability = 0;
            inventory_sync_mark(game);
        }
        game_mark_persistent_change(game);
        game_sync_hand(game);
        game_notify(game, STATUS_ARMOR_EQUIPPED);
        return 1;
    }
    uint8_t heal = 0;
    if (s->count > 0 && s->kind == RECIPE_MATERIAL) {
        if (s->id == ITEM_APPLE) heal = APPLE_HEAL;
        else if (s->id == ITEM_BREAD) heal = BREAD_HEAL;
        else if (s->id == ITEM_PORK) heal = RAW_PORK_HEAL;
        else if (s->id == ITEM_COOKED_PORK) heal = COOKED_PORK_HEAL;
        else if (s->id == ITEM_STEW) heal = STEW_HEAL;
        else if (s->id == ITEM_GOLDEN_APPLE) heal = GOLDEN_APPLE_HEAL;
        else if (s->id == ITEM_MILK_BUCKET) heal = MILK_HEAL;
        else if (s->id == ITEM_GHAST_TEAR) heal = GHAST_TEAR_HEAL;
    }
    if (heal == 0 || game->health >= MAX_PLAYER_HEALTH) {
        game_notify(game, STATUS_NOTHING_TO_EAT);
        return 0;
    }
    /* Consumed from this slot only: eating the apple you are pointing at must
       not quietly take one from a stack across the panel. */
    const int ate_stew = (s->id == ITEM_STEW);
    /* Read the id before the stack empties: an emptied slot can be cleared,
       and the voice is chosen from what was swallowed, not what is left. */
    const int drank = (s->id == ITEM_MILK_BUCKET);
    s->count = (uint8_t)(s->count - 1);
    if (s->count == 0) inventory_sync_mark(game);
    {
        unsigned healed = (unsigned)game->health + heal;
        if (healed > MAX_PLAYER_HEALTH) healed = MAX_PLAYER_HEALTH;
        game->health = (uint8_t)healed;
    }
    /* The bowl comes back, the way the era's stew never ate the dish. */
    if (ate_stew) {
        if (game_inv_add(game, RECIPE_MATERIAL, ITEM_BOWL, 1) != 0)
            (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_BOWL, 1,
                                  game->x, game->y, game->z);
    }
    game_mark_persistent_change(game);
    game_sync_hand(game);
    /* A bite is its own voice: eating used to be silent while every other
       verb clicked. Milk goes down the drink path even when the panel, not
       the hand, is where it was swallowed. */
    game_audio(drank ? MINENANO_SOUND_DRINK : MINENANO_SOUND_EAT);
    game_notify(game, STATUS_ATE);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Chest storage                                                             */
/* ------------------------------------------------------------------------- */
/*
   A chest is the classic two-grid screen: the 18 chest slots on top, the
   player's own 36-slot pool underneath, and ONE cursor that walks all 54
   positions of the combined view. That is what makes a chest usable with the
   same three verbs the inventory pane already taught — A to mark and move (the
   direction falls out of where the mark and the cursor are), L+X to split,
   L+A to drop — instead of a whole second vocabulary. The chest slots live in
   the ChestEntity pool, the pool slots in Game.slots, so a two-slot transfer
   helper works across the two arrays without copying either.

   `chest_open` stores which chest is open as index+1 (0 = closed); the pool
   index space is derived, never stored, so a chest can never point at a pool
   slot that moved. A chest record is created lazily when one is first opened
   or a stack is stored in it, and lives in the M16-sized ChestEntity pool that
   region files persist beside the blocks. */
#define CHEST_VIEW_SLOTS (CHEST_SLOT_COUNT + INV_SLOT_LIMIT)
#define DOUBLE_CHEST_VIEW_SLOTS (DOUBLE_CHEST_SLOT_COUNT + INV_SLOT_LIMIT)

const ChestEntity *game_open_chest(const Game *game) {
    if (!game || game->chest_open == 0) return NULL;
    const int index = (int)game->chest_open - 1;
    if (index < 0 || index >= game->chest_count) return NULL;
    return &game->chests[index];
}

const ChestEntity *game_open_chest_second(const Game *game) {
    if (!game || game->chest_open == 0 || game->chest_open_second == 0)
        return NULL;
    const int index = (int)game->chest_open_second - 1;
    if (index < 0 || index >= game->chest_count) return NULL;
    if (index == (int)game->chest_open - 1) return NULL;
    return &game->chests[index];
}

int game_chest_is_double(const Game *game) {
    return game_open_chest_second(game) != NULL;
}

/* Cursor-space size follows the pairing: 54 for a single chest, 72 for a
   double. Every cursor bound in this section goes through here so a double
   chest can never address a pool slot that moved. */
static int chest_view_count(const Game *game) {
    return game_chest_is_double(game) ? DOUBLE_CHEST_VIEW_SLOTS
                                      : CHEST_VIEW_SLOTS;
}

int game_chest_view_slots(const Game *game) {
    if (!game || game->chest_open == 0) return CHEST_VIEW_SLOTS;
    return chest_view_count(game);
}

static InvSlot *chest_view_slot(Game *game, int index) {
    if (!game) return NULL;
    const int count = chest_view_count(game);
    if (index < 0 || index >= count) return NULL;
    if (game->chest_open == 0) return NULL;
    const int ci = (int)game->chest_open - 1;
    if (ci < 0 || ci >= game->chest_count) return NULL;
    if (index < CHEST_SLOT_COUNT) return &game->chests[ci].slots[index];
    if (game_chest_is_double(game)) {
        if (index < DOUBLE_CHEST_SLOT_COUNT) {
            const int si = (int)game->chest_open_second - 1;
            return &game->chests[si].slots[index - CHEST_SLOT_COUNT];
        }
        return &game->slots[index - DOUBLE_CHEST_SLOT_COUNT];
    }
    return &game->slots[index - CHEST_SLOT_COUNT];
}

const InvSlot *game_chest_view_slot_at(const Game *game, int index) {
    /* The renderer only reads; route through the same mapping the verbs
       write so the screen can never show a slot the cursor cannot reach. */
    return chest_view_slot((Game *)game, index);
}

/* Move up to `amount` from src to dst across the two arrays. Empty takes the
   stack (capped at one full stack), a matching stack merges up to the cap, a
   different stack refuses (the caller swaps). Durability rides along so a
   worn tool stored in a chest is not repaired. Mirrors inv_transfer, which it
   cannot call because the two slots are not in the same array. */
static unsigned chest_transfer_slots(InvSlot *src, InvSlot *dst,
                                     unsigned amount) {
    if (!src || !dst || src == dst || src->count == 0 || amount == 0)
        return 0;
    const uint8_t kind = src->count ? src->kind : dst->kind;
    unsigned cap = inv_stack_limit(kind);
    if (cap == 0) return 0;
    unsigned moved = src->count < amount ? src->count : amount;
    if (dst->count == 0) {
        if (moved > cap) moved = cap;
        dst->kind = src->kind;
        dst->id = src->id;
        dst->count = (uint8_t)moved;
        dst->durability = src->durability;
    } else if (dst->kind == src->kind && dst->id == src->id) {
        const unsigned room = cap - dst->count;
        if (moved > room) moved = room;
        dst->count = (uint8_t)(dst->count + moved);
    } else {
        return 0;
    }
    src->count = (uint8_t)(src->count - moved);
    if (src->count == 0) src->durability = 0;
    return moved;
}

static void chest_swap(InvSlot *a, InvSlot *b) {
    const InvSlot tmp = *a;
    *a = *b;
    *b = tmp;
}

/* A stale mark (the chest slot emptied underneath it) would move something the
   player did not pick, so the mark is dropped exactly as the inventory pane's
   is. */
static void chest_sync_mark(Game *game) {
    if (game->chest_selection >= chest_view_count(game))
        game->chest_selection = 0;
    if (game->inv_source == INV_SOURCE_NONE) return;
    const InvSlot *s = chest_view_slot(game, game->inv_source);
    if (!s || s->count == 0) game->inv_source = INV_SOURCE_NONE;
}

static void chest_view_move(Game *game, int delta) {
    const int count = chest_view_count(game);
    int index = (int)game->chest_selection + delta;
    index = ((index % count) + count) % count;
    game->chest_selection = (uint8_t)index;
    chest_sync_mark(game);
}

static int chest_view_mark(Game *game, int index) {
    InvSlot *dst = chest_view_slot(game, index);
    if (!dst) return 0;
    game->chest_selection = (uint8_t)index;
    chest_sync_mark(game);
    if (game->inv_source == INV_SOURCE_NONE) {
        if (dst->count == 0) {
            game_notify(game, STATUS_SELECT_SLOT);
            return 0;
        }
        game->inv_source = (uint8_t)index;
        game_notify(game, STATUS_SELECTED);
        return 0;
    }
    if (game->inv_source == (uint8_t)index) {
        game->inv_source = INV_SOURCE_NONE;
        return 0;
    }
    InvSlot *src = chest_view_slot(game, game->inv_source);
    if (!src) {
        game->inv_source = INV_SOURCE_NONE;
        return 0;
    }
    const int same =
        dst->count > 0 && dst->kind == src->kind && dst->id == src->id;
    if (dst->count > 0 && (!same || src->kind == RECIPE_TOOL)) {
        chest_swap(src, dst);
        game->inv_source = INV_SOURCE_NONE;
        game_notify(game, STATUS_MOVED);
        game_mark_persistent_change(game);
        game_sync_hand(game);
        return 1;
    }
    const unsigned moved = chest_transfer_slots(src, dst, src->count);
    if (moved == 0) {
        /* A full destination: name the chest when that is what is full, so
           "the chest is full" reads differently from a generic refusal.
           Either half of a double chest counts as the chest. */
        const int chest_slots = game_chest_is_double(game)
                                    ? DOUBLE_CHEST_SLOT_COUNT
                                    : CHEST_SLOT_COUNT;
        game_notify(game, index < chest_slots ? STATUS_CHEST_FULL
                                              : STATUS_CANNOT_MOVE);
        return 0;
    }
    if (src->count == 0) game->inv_source = INV_SOURCE_NONE;
    game_notify(game, STATUS_MOVED);
    game_mark_persistent_change(game);
    game_sync_hand(game);
    return 1;
}

static int chest_view_split(Game *game, int index) {
    InvSlot *dst = chest_view_slot(game, index);
    if (!dst) return 0;
    game->chest_selection = (uint8_t)index;
    chest_sync_mark(game);
    if (game->inv_source == INV_SOURCE_NONE ||
        game->inv_source == (uint8_t)index) {
        game_notify(game, STATUS_SELECT_SLOT);
        return 0;
    }
    InvSlot *src = chest_view_slot(game, game->inv_source);
    if (!src || src->kind == RECIPE_TOOL) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    if (dst->count > 0 &&
        (dst->kind != src->kind || dst->id != src->id)) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    const unsigned half = (unsigned)((src->count + 1u) / 2u);
    const unsigned moved = chest_transfer_slots(src, dst, half);
    if (moved == 0) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    game_notify(game, STATUS_SPLIT);
    game_mark_persistent_change(game);
    game_sync_hand(game);
    return 1;
}

static int chest_view_drop(Game *game, int index) {
    InvSlot *s = chest_view_slot(game, index);
    if (!s || s->count == 0) {
        game_notify(game, STATUS_NO_BLOCKS_LEFT);
        return 0;
    }
    game->chest_selection = (uint8_t)index;
    const int whole = game->inv_source == (uint8_t)index;
    const uint8_t kind = s->kind, id = s->id;
    const uint8_t take =
        (uint8_t)(whole || kind == RECIPE_TOOL ? s->count : 1);
    const uint16_t worn = s->durability;
    const float fx = sinf(game->yaw), fz = cosf(game->yaw);
    s->count = (uint8_t)(s->count - take);
    if (s->count == 0) {
        s->durability = 0;
        if (game->inv_source == (uint8_t)index) game->inv_source = INV_SOURCE_NONE;
    }
    const int spawned =
        kind == RECIPE_TOOL
            ? game_spawn_item_worn(game, kind, id, take, game->x + fx * 1.5f,
                                   game->y - PLAYER_EYE_HEIGHT + 1.2f,
                                   game->z + fz * 1.5f, worn)
            : game_spawn_item(game, kind, id, take, game->x + fx * 1.5f,
                              game->y - PLAYER_EYE_HEIGHT + 1.2f,
                              game->z + fz * 1.5f);
    if (!spawned) {
        s->count = (uint8_t)(s->count + take);
        s->durability = worn;
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    game_mark_persistent_change(game);
    game_sync_hand(game);
    game_notify(game, STATUS_DROPPED);
    return 1;
}

/* Opens the chest at the ray target, creating its record on first use. An
   adjacent chest block joins as the second half (double chest): the neighbour
   is the first of +x/-x/+z/-z holding BLOCK_CHEST, and only one neighbour
   ever joins, so three in a row open as a double plus a single. */
static void chest_open_target(Game *game) {
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) return;
    if (game_block(game, hx, hy, hz) != BLOCK_CHEST) return;
    ChestEntity *c = game_chest_at(game, hx, hy, hz, 1);
    if (!c) {
        game_notify(game, STATUS_INVENTORY_FULL);
        return;
    }
    game->chest_open = (uint8_t)((c - game->chests) + 1);
    game->chest_open_second = 0;
    static const int DX[4] = {1, -1, 0, 0};
    static const int DZ[4] = {0, 0, 1, -1};
    for (int n = 0; n < 4; ++n) {
        const int nx = hx + DX[n], nz = hz + DZ[n];
        if (game_block(game, nx, hy, nz) != BLOCK_CHEST) continue;
        ChestEntity *second = game_chest_at(game, nx, hy, nz, 1);
        if (!second || second == c) continue;
        game->chest_open_second = (uint8_t)((second - game->chests) + 1);
        break;
    }
    game->chest_selection = 0;
    game_inv_cursor_default(game);
    game->inv_source = INV_SOURCE_NONE;
    game->nav_repeat_timer = -1.0f;
    game_audio_at(game, MINENANO_SOUND_CHEST, (float)hx + 0.5f,
                  (float)hy + 0.5f, (float)hz + 0.5f);
    game_mark_persistent_change(game);
}

/* The chest screen. Returns 1 while it owns the frame. */
static void chest_close(Game *game) {
    game->chest_open = 0;
    game->chest_open_second = 0;
}

static int game_update_chest_input(Game *game, uint32_t held,
                                   uint32_t pressed, float dt) {
    if (!game->chest_open) return 0;
    if (!game_open_chest(game)) {
        /* The open chest record vanished (a new world, a load): close. */
        chest_close(game);
        return 0;
    }
    const uint32_t nav_pressed =
        pressed | navigation_repeat(game, held, pressed, dt);
    if (nav_pressed & (INPUT_INVENTORY | INPUT_MENU_CANCEL)) {
        chest_close(game);
        game_audio(MINENANO_SOUND_CHEST);
        game->inv_source = INV_SOURCE_NONE;
        game->nav_repeat_timer = -1.0f;
        return 1;
    }
    if (nav_pressed & INPUT_FORWARD)
        chest_view_move(game, -9);
    else if (nav_pressed & INPUT_BACK)
        chest_view_move(game, 9);
    else if (nav_pressed & INPUT_STRAFE_LEFT)
        chest_view_move(game, -1);
    else if (nav_pressed & INPUT_STRAFE_RIGHT)
        chest_view_move(game, 1);
    if (pressed & INPUT_PLACE) {
        (void)chest_view_split(game, game->chest_selection);
        return 1;
    }
    if (pressed & INPUT_TOGGLE_INVERT) {
        (void)chest_view_drop(game, game->chest_selection);
        return 1;
    }
    if (pressed & INPUT_MENU_CONFIRM) {
        (void)chest_view_mark(game, game->chest_selection);
        return 1;
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Dispenser storage and firing                                              */
/* ------------------------------------------------------------------------- */
/*
   A dispenser is a 9-slot box that fires one stack unit per rising edge
   toward its facing. Arrows fly (the same pool the bow uses), full buckets
   pour ahead when the front cell is air (the empty pail stays inside),
   anything else drops as an item entity. The pane reuses the chest verbs'
   shape — one cursor over dispenser + pool, mark/move/split/drop — through
   the same two-array helpers (chest_transfer_slots/chest_swap), because a
   second vocabulary for the same moves would be learned wrong.
   Contents persist beside the blocks and spill on break, exactly like
   furnace contents. */

#define DISPENSER_VIEW_SLOTS (DISPENSER_SLOT_COUNT + INV_SLOT_LIMIT)

static DispenserEntity *dispenser_at(Game *game, int x, int y, int z,
                                     int create) {
    if (!game) return NULL;
    for (uint8_t i = 0; i < game->dispenser_count; ++i) {
        if (game->dispensers[i].x == (int16_t)x &&
            game->dispensers[i].y == (int16_t)y &&
            game->dispensers[i].z == (int16_t)z) {
            return &game->dispensers[i];
        }
    }
    if (!create || game->dispenser_count >= DISPENSER_ENTITY_LIMIT)
        return NULL;
    DispenserEntity *d = &game->dispensers[game->dispenser_count++];
    memset(d, 0, sizeof(*d));
    d->x = (int16_t)x;
    d->y = (int16_t)y;
    d->z = (int16_t)z;
    return d;
}

static void dispenser_remove(Game *game, int x, int y, int z) {
    for (uint8_t i = 0; i < game->dispenser_count; ++i) {
        if (game->dispensers[i].x != x || game->dispensers[i].y != y ||
            game->dispensers[i].z != z)
            continue;
        game->dispensers[i] = game->dispensers[--game->dispenser_count];
        memset(&game->dispensers[game->dispenser_count], 0,
               sizeof(DispenserEntity));
        return;
    }
}

/* Whatever the pool cannot hold drops at the dispenser feet instead of
   vanishing: a full inventory must never delete dispensed goods. */
static void dispenser_spill(Game *game, const DispenserEntity *d) {
    if (!d) return;
    const float x = (float)d->x + 0.5f, y = (float)d->y + 0.5f,
                z = (float)d->z + 0.5f;
    for (int i = 0; i < DISPENSER_SLOT_COUNT; ++i) {
        const InvSlot *s = &d->slots[i];
        if (s->count == 0) continue;
        if (s->kind == RECIPE_TOOL)
            (void)game_spawn_item_worn(game, s->kind, s->id, s->count, x, y,
                                       z, s->durability);
        else
            (void)game_spawn_item(game, s->kind, s->id, s->count, x, y, z);
    }
}

const DispenserEntity *game_open_dispenser(const Game *game) {
    if (!game || game->dispenser_open == 0) return NULL;
    const int index = (int)game->dispenser_open - 1;
    if (index < 0 || index >= game->dispenser_count) return NULL;
    return &game->dispensers[index];
}

int game_dispenser_view_slots(const Game *game) {
    (void)game;
    return DISPENSER_VIEW_SLOTS;
}

static InvSlot *dispenser_view_slot(Game *game, int index) {
    if (!game) return NULL;
    if (index < 0 || index >= DISPENSER_VIEW_SLOTS) return NULL;
    if (game->dispenser_open == 0) return NULL;
    const int di = (int)game->dispenser_open - 1;
    if (di < 0 || di >= game->dispenser_count) return NULL;
    if (index < DISPENSER_SLOT_COUNT)
        return &game->dispensers[di].slots[index];
    return &game->slots[index - DISPENSER_SLOT_COUNT];
}

const InvSlot *game_dispenser_view_slot_at(const Game *game, int index) {
    return dispenser_view_slot((Game *)game, index);
}

static void dispenser_sync_mark(Game *game) {
    if (game->dispenser_selection >= DISPENSER_VIEW_SLOTS)
        game->dispenser_selection = 0;
    if (game->inv_source == INV_SOURCE_NONE) return;
    const InvSlot *s = dispenser_view_slot(game, game->inv_source);
    if (!s || s->count == 0) game->inv_source = INV_SOURCE_NONE;
}

static void dispenser_view_move(Game *game, int delta) {
    int index = (int)game->dispenser_selection + delta;
    index = ((index % DISPENSER_VIEW_SLOTS) + DISPENSER_VIEW_SLOTS) %
            DISPENSER_VIEW_SLOTS;
    game->dispenser_selection = (uint8_t)index;
    dispenser_sync_mark(game);
}

static int dispenser_view_mark(Game *game, int index) {
    InvSlot *dst = dispenser_view_slot(game, index);
    if (!dst) return 0;
    game->dispenser_selection = (uint8_t)index;
    dispenser_sync_mark(game);
    if (game->inv_source == INV_SOURCE_NONE) {
        if (dst->count == 0) {
            game_notify(game, STATUS_SELECT_SLOT);
            return 0;
        }
        game->inv_source = (uint8_t)index;
        game_notify(game, STATUS_SELECTED);
        return 0;
    }
    if (game->inv_source == (uint8_t)index) {
        game->inv_source = INV_SOURCE_NONE;
        return 0;
    }
    InvSlot *src = dispenser_view_slot(game, game->inv_source);
    if (!src) {
        game->inv_source = INV_SOURCE_NONE;
        return 0;
    }
    const int same =
        dst->count > 0 && dst->kind == src->kind && dst->id == src->id;
    if (dst->count > 0 && (!same || src->kind == RECIPE_TOOL)) {
        chest_swap(src, dst);
        game->inv_source = INV_SOURCE_NONE;
        game_notify(game, STATUS_MOVED);
        game_mark_persistent_change(game);
        game_sync_hand(game);
        return 1;
    }
    const unsigned moved = chest_transfer_slots(src, dst, src->count);
    if (moved == 0) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    if (src->count == 0) game->inv_source = INV_SOURCE_NONE;
    game_notify(game, STATUS_MOVED);
    game_mark_persistent_change(game);
    game_sync_hand(game);
    return 1;
}

static int dispenser_view_split(Game *game, int index) {
    InvSlot *dst = dispenser_view_slot(game, index);
    if (!dst) return 0;
    game->dispenser_selection = (uint8_t)index;
    dispenser_sync_mark(game);
    if (game->inv_source == INV_SOURCE_NONE ||
        game->inv_source == (uint8_t)index) {
        game_notify(game, STATUS_SELECT_SLOT);
        return 0;
    }
    InvSlot *src = dispenser_view_slot(game, game->inv_source);
    if (!src || src->kind == RECIPE_TOOL) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    if (dst->count > 0 &&
        (dst->kind != src->kind || dst->id != src->id)) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    const unsigned half = (unsigned)((src->count + 1u) / 2u);
    const unsigned moved = chest_transfer_slots(src, dst, half);
    if (moved == 0) {
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    game_notify(game, STATUS_SPLIT);
    game_mark_persistent_change(game);
    game_sync_hand(game);
    return 1;
}

static int dispenser_view_drop(Game *game, int index) {
    InvSlot *s = dispenser_view_slot(game, index);
    if (!s || s->count == 0) {
        game_notify(game, STATUS_NO_BLOCKS_LEFT);
        return 0;
    }
    game->dispenser_selection = (uint8_t)index;
    const int whole = game->inv_source == (uint8_t)index;
    const uint8_t kind = s->kind, id = s->id;
    const uint8_t take =
        (uint8_t)(whole || kind == RECIPE_TOOL ? s->count : 1);
    const uint16_t worn = s->durability;
    const float fx = sinf(game->yaw), fz = cosf(game->yaw);
    s->count = (uint8_t)(s->count - take);
    if (s->count == 0) {
        s->durability = 0;
        if (game->inv_source == (uint8_t)index)
            game->inv_source = INV_SOURCE_NONE;
    }
    const int spawned =
        kind == RECIPE_TOOL
            ? game_spawn_item_worn(game, kind, id, take,
                                   game->x + fx * 1.5f,
                                   game->y - PLAYER_EYE_HEIGHT + 1.2f,
                                   game->z + fz * 1.5f, worn)
            : game_spawn_item(game, kind, id, take, game->x + fx * 1.5f,
                              game->y - PLAYER_EYE_HEIGHT + 1.2f,
                              game->z + fz * 1.5f);
    if (!spawned) {
        s->count = (uint8_t)(s->count + take);
        s->durability = worn;
        game_notify(game, STATUS_CANNOT_MOVE);
        return 0;
    }
    game_mark_persistent_change(game);
    game_sync_hand(game);
    game_notify(game, STATUS_DROPPED);
    return 1;
}

/* Opens the dispenser at the ray target, creating its record on first use. */
static void dispenser_open_target(Game *game) {
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) return;
    if (game_block(game, hx, hy, hz) != BLOCK_DISPENSER) return;
    DispenserEntity *d = dispenser_at(game, hx, hy, hz, 1);
    if (!d) {
        game_notify(game, STATUS_INVENTORY_FULL);
        return;
    }
    game->dispenser_open = (uint8_t)((d - game->dispensers) + 1);
    game->dispenser_selection = 0;
    game_inv_cursor_default(game);
    game->inv_source = INV_SOURCE_NONE;
    game->nav_repeat_timer = -1.0f;
    game_mark_persistent_change(game);
}

static void dispenser_close(Game *game) {
    game->dispenser_open = 0;
}

/* The dispenser screen. Returns 1 while it owns the frame. */
static int game_update_dispenser_input(Game *game, uint32_t held,
                                       uint32_t pressed, float dt) {
    if (!game->dispenser_open) return 0;
    if (!game_open_dispenser(game)) {
        dispenser_close(game);
        return 0;
    }
    const uint32_t nav_pressed =
        pressed | navigation_repeat(game, held, pressed, dt);
    if (nav_pressed & (INPUT_INVENTORY | INPUT_MENU_CANCEL)) {
        dispenser_close(game);
        game->inv_source = INV_SOURCE_NONE;
        game->nav_repeat_timer = -1.0f;
        return 1;
    }
    if (nav_pressed & INPUT_FORWARD)
        dispenser_view_move(game, -9);
    else if (nav_pressed & INPUT_BACK)
        dispenser_view_move(game, 9);
    else if (nav_pressed & INPUT_STRAFE_LEFT)
        dispenser_view_move(game, -1);
    else if (nav_pressed & INPUT_STRAFE_RIGHT)
        dispenser_view_move(game, 1);
    if (pressed & INPUT_PLACE) {
        (void)dispenser_view_split(game, game->dispenser_selection);
        return 1;
    }
    if (pressed & INPUT_TOGGLE_INVERT) {
        (void)dispenser_view_drop(game, game->dispenser_selection);
        return 1;
    }
    if (pressed & INPUT_MENU_CONFIRM) {
        (void)dispenser_view_mark(game, game->dispenser_selection);
        return 1;
    }
    return 1;
}

/* One arrow out of the dispenser's mouth, along its facing, level. The same
   pool and the same allegiance as the player's own shots (they bite mobs,
   not the body). */
static void dispenser_spawn_arrow(Game *game, float x, float y, float z,
                                  float dx, float dz) {
    for (int i = 0; i < ARROW_LIMIT; ++i) {
        if (game->arrows[i].alive) continue;
        ArrowEntity *a = &game->arrows[i];
        a->x = x;
        a->y = y;
        a->z = z;
        const float speed = 20.0f;
        a->vx = dx * speed;
        a->vy = 0.0f;
        a->vz = dz * speed;
        a->age = 0.0f;
        a->hostile = 0;
        a->projectile = PROJECTILE_ARROW;
        a->alive = 1;
        return;
    }
}

/* Fires the first stocked slot toward the facing: arrows fly, full buckets
   pour into an air mouth (the pail stays), anything else drops. One unit per
   call; the edge detector decides when a call happens. */
static void dispenser_dispense(Game *game, DispenserEntity *d, int dx,
                               int dz) {
    if (!game || !d) return;
    const float fx = (float)d->x + 0.5f + (float)dx;
    const float fy = (float)d->y + 0.5f;
    const float fz = (float)d->z + 0.5f + (float)dz;
    for (int i = 0; i < DISPENSER_SLOT_COUNT; ++i) {
        InvSlot *s = &d->slots[i];
        if (s->count == 0) continue;
        if (s->kind == RECIPE_MATERIAL && s->id == ITEM_ARROW) {
            dispenser_spawn_arrow(game, fx, fy, fz, (float)dx, (float)dz);
            game_audio_at(game, MINENANO_SOUND_SHOOT, (float)d->x + 0.5f,
                          (float)d->y + 0.5f, (float)d->z + 0.5f);
            s->count = (uint8_t)(s->count - 1);
            if (s->count == 0) memset(s, 0, sizeof(*s));
        } else if (s->kind == RECIPE_MATERIAL &&
                   (s->id == ITEM_WATER_BUCKET ||
                    s->id == ITEM_LAVA_BUCKET)) {
            const int bx = (int)minenano_floorf(fx), by = (int)minenano_floorf(fy),
                      bz = (int)minenano_floorf(fz);
            if (by < 1 || by >= WORLD_HEIGHT - 1 ||
                game_block(game, bx, by, bz) != BLOCK_AIR)
                return;
            const uint8_t fluid = s->id == ITEM_LAVA_BUCKET
                                      ? BLOCK_STATIONARY_LAVA
                                      : BLOCK_WATER;
            if (game_set_block(game, bx, by, bz, fluid) != WORLD_ACCESS_OK)
                return;
            (void)game_set_meta(game, bx, by, bz, 0);
            s->count = (uint8_t)(s->count - 1);
            if (s->count == 0) memset(s, 0, sizeof(*s));
            /* The pail stays: park the empty back in the box when it fits,
               spill it at the feet when it does not. */
            {
                int parked = 0;
                for (int k = 0; k < DISPENSER_SLOT_COUNT; ++k) {
                    InvSlot *t = &d->slots[k];
                    if (t->count == 0) {
                        t->kind = RECIPE_MATERIAL;
                        t->id = ITEM_BUCKET;
                        t->count = 1;
                        t->durability = 0;
                        parked = 1;
                        break;
                    }
                    if (t->kind == RECIPE_MATERIAL && t->id == ITEM_BUCKET &&
                        t->count < MATERIAL_STACK_LIMIT) {
                        t->count = (uint8_t)(t->count + 1);
                        parked = 1;
                        break;
                    }
                }
                if (!parked)
                    (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_BUCKET,
                                          1, fx, fy, fz);
            }
            game_audio(MINENANO_SOUND_PLACE);
        } else {
            if (s->kind == RECIPE_TOOL) {
                (void)game_spawn_item_worn(game, s->kind, s->id, s->count,
                                           fx, fy, fz, s->durability);
            } else {
                (void)game_spawn_item(game, s->kind, s->id, s->count, fx,
                                      fy, fz);
            }
            memset(s, 0, sizeof(*s));
            game_audio(MINENANO_SOUND_PLACE);
        }
        game->changed_blocks++;
        game_mark_persistent_change(game);
        return;
    }
}

/* Rising edge for dispensers: power with a clear latch fires once and sets
   it; silence clears it. The facing and the latch share the block meta
   (bits 0..1 face, 0x4 wired), so no record state is needed. */
void game_dispenser_fire_update(Game *game, int x, int y, int z) {
    if (!game || !game->world) return;
    if (game_block(game, x, y, z) != BLOCK_DISPENSER) return;
    DispenserEntity *d = dispenser_at(game, x, y, z, 0);
    if (!d) return;
    uint8_t meta = 0;
    if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
        meta = 0;
    static const int nd[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1},
                                 {0, 0, -1}, {0, 1, 0}, {0, -1, 0}};
    int powered = 0;
    for (int k = 0; k < 6 && !powered; ++k)
        powered = game_cell_is_powered(game, x + nd[k][0], y + nd[k][1],
                                       z + nd[k][2]);
    const int latched = (meta & DISPENSER_META_LATCH) != 0;
    if (powered && !latched) {
        int dx = 0, dz = 0;
        piston_face_dir((int)(meta & 0x3u), &dx, &dz);
        dispenser_dispense(game, d, dx, dz);
        (void)game_set_meta(game, x, y, z, (uint8_t)(meta | DISPENSER_META_LATCH));
        game->changed_blocks++;
        game_mark_persistent_change(game);
    } else if (!powered && latched) {
        (void)game_set_meta(game, x, y, z,
                            (uint8_t)(meta & (uint8_t)~DISPENSER_META_LATCH));
        game->changed_blocks++;
        game_mark_persistent_change(game);
    }
}

/* ------------------------------------------------------------------------- */
/* Read-only catalog: blocks in placement order, then materials              */
/* ------------------------------------------------------------------------- */
/* The library behind the CATALOG pane. It answers "what exists" and can never
   change the pool — the pane that used to double as catalog and inventory is
   split precisely so a browsing press cannot be mistaken for a pickup. */

int game_catalog_count(void) { return MINENANO_BLOCK_COUNT + ITEM_COUNT; }

int game_catalog_kind(int index) {
    if (index < 0 || index >= game_catalog_count()) return -1;
    return index < MINENANO_BLOCK_COUNT ? RECIPE_BLOCK : RECIPE_MATERIAL;
}

int game_catalog_id(int index) {
    if (index < 0 || index >= game_catalog_count()) return -1;
    return index < MINENANO_BLOCK_COUNT ? (int)MINENANO_BLOCK_LIST[index]
                                        : index - MINENANO_BLOCK_COUNT;
}

const char *game_catalog_name(int index) {
    const int kind = game_catalog_kind(index);
    if (kind < 0) return "";
    const int id = game_catalog_id(index);
    if (kind == RECIPE_BLOCK) return game_block_name((uint8_t)id);
    return game_item_name((uint8_t)id);
}

int game_catalog_index_of_block(uint8_t block) {
    for (int i = 0; i < MINENANO_BLOCK_COUNT; ++i)
        if (MINENANO_BLOCK_LIST[i] == block) return i;
    return 0;
}

/* The one open path: every entry point lands here so the three cursors cannot
   come up inconsistent (a mark from last time, a catalog cursor pointing at a
   different block than the selection, a pool cursor on an empty well). The
   pane is the caller's choice — INVENTORY from the inventory key, CRAFT from
   the recipe key — but the state around it is not. */
static void inventory_open_at(Game *game, uint8_t tab) {
    game->hint_bits |= (uint8_t)(1u << HINT_CRAFT);
    /* Re-derive the hand from the focused shortcut: pool edits since the
       screen last closed (crafting, furnace, drops) may have emptied it. */
    game_sync_hand(game);
    game->inv_source = INV_SOURCE_NONE;
    game_inv_cursor_default(game);
    game->catalog_index =
        (uint8_t)game_catalog_index_of_block(game->selected_block);
    game->inventory_open = 1;
    game->inventory_tab = tab;
    game->nav_repeat_timer = -1.0f;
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
    if (game->hurt_flash_timer > 0.0f) {
        game->hurt_flash_timer -= dt;
        if (game->hurt_flash_timer < 0.0f) game->hurt_flash_timer = 0.0f;
    }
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
            /* About one rain spell in three is a thunderstorm, the era's
               separate thunder state riding on the rain. Snow never is. */
            uint32_t sh = wh ^ 0x68e31da4u;
            sh *= 0x846ca68bu;
            sh ^= sh >> 16;
            game->storm = game->weather == WEATHER_RAIN && (sh % 100u) < 30u;
        } else {
            game->weather_timer = 60.0f + (float)(wh % 120u);
        }
    } else {
        game->weather = WEATHER_CLEAR;
        game->storm = 0;
        game->weather_timer = 90.0f + (float)(wh % 150u);
    }
}

/* Quiet background ambience: rain patter, storm lightning and mob idle
   calls. Every voice already exists and plays attenuated by distance, so a
   storm rumbles and the dark mutters without a single new sample or enum.
   Plain rain only patters; thunder belongs to the storm, where every rumble
   is a real strike (world_sim_lightning) with its flash.
   Deterministic in cadence (fixed intervals, nearest-body choice), silent
   when the driver is off, and inaudible past a few blocks — a harness that
   never stands in rain near mobs hears nothing new. Play frames only, next
   to the weather update. */
static void game_update_ambience(Game *game, float dt) {
    if (dt <= 0.0f) return;
    if (game->weather == WEATHER_RAIN) {
        game->ambient_rain_timer -= dt;
        if (game->ambient_rain_timer <= 0.0f) {
            game->ambient_rain_timer = 0.9f;
            /* Patter overhead, far enough to arrive soft through the
               distance falloff (full to 8 blocks, silent past 24). */
            game_audio_at(game, MINENANO_SOUND_SPLASH, game->x + 12.0f,
                          game->y, game->z);
        }
    } else {
        game->ambient_rain_timer = 0.9f;
    }
    if (game->lightning_flash > 0.0f) {
        game->lightning_flash -= dt;
        if (game->lightning_flash < 0.0f) game->lightning_flash = 0.0f;
    }
    if (game->weather == WEATHER_RAIN && game->storm) {
        /* The thunder clock doubles as the lightning clock: a strike every
           6-21 s somewhere in the 49x49 ring, never a steady drizzle of
           them. */
        game->ambient_thunder_timer -= dt;
        if (game->ambient_thunder_timer <= 0.0f) {
            const uint32_t h = game->seed ^
                               ((uint32_t)(game->anim_time * 20.0f) *
                                2654435761u) ^ 0x5bd1e995u;
            game->ambient_thunder_timer = 6.0f + (float)((h >> 20) % 16u);
            int sx, sy, sz;
            if (world_sim_lightning(game, h, &sx, &sy, &sz)) {
                game->lightning_flash = LIGHTNING_FLASH_SECONDS;
                /* Thunder carries: the rumble rolls from the strike's
                   bearing but never from past 16 blocks, so the falloff
                   that hushes a distant cow cannot silence the sky. */
                float tx = (float)sx + 0.5f - game->x;
                float tz = (float)sz + 0.5f - game->z;
                const float d = sqrtf(tx * tx + tz * tz);
                if (d > 16.0f) {
                    tx *= 16.0f / d;
                    tz *= 16.0f / d;
                }
                game_audio_at(game, MINENANO_SOUND_EXPLODE, game->x + tx,
                              game->y, game->z + tz);
            }
        }
    } else {
        game->ambient_thunder_timer = 13.0f;
    }
    /* Mob calls are each body's own now (idle voices through the mob
       observer), so the old "nearest body growls every 7 s" stand-in is
       retired; the timer field stays for layout stability. */
    game->ambient_mob_timer = 7.0f;
    return;
    /* The nearest body within earshot idly calls: a quiet hurt voice reads
       as a growl/oink at this size, and silence past 12 blocks keeps the
       night from narrating itself. */
    const Mob *nearest = NULL;
    float nearest_d2 = 12.0f * 12.0f;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *mob = mobs_at(&game->mobs, i);
        if (!mob) continue;
        const float dx = mob->x - game->x, dz = mob->z - game->z;
        const float d2 = dx * dx + dz * dz;
        if (d2 < nearest_d2) {
            nearest_d2 = d2;
            nearest = mob;
        }
    }
    if (nearest)
        game_audio_at(game, MINENANO_SOUND_MOB_HURT, nearest->x, nearest->y,
                      nearest->z);
}

/* Re-centres the streaming window when the player leaves its inner 3x3, so
   edits and arena fixtures never churn resident chunks. Centres on the
   PLAYER chunk, not on a movement lead: a lead-biased centre over-shifts
   (multi-column jumps from a 1.9-block lookahead plus a yaw-blind strafe
   term) and can evict the chunk the player's own tail still overlaps while
   the footprint gate waits for it — a permanent hold with a full window
   (traverse_bench walk_diag proved it: 183 held frames at ready=25). The
   destination is always inside a player-centred window anyway (the 1.6-block
   gate lookahead never leaves the neighbouring chunk), and nearest-first
   order still serves it early; trunk stability (the inner 3x3) is unchanged.
   The window therefore always contains the whole body footprint, which is
   what keeps the footprint gate deadlock-free. */
static void game_update_prefetch_window(Game *game, uint32_t held) {
    if (!game->world) return;
    (void)held;
    const int pcx = minenano_floorf(game->x) >> 4;
    const int pcz = minenano_floorf(game->z) >> 4;
    int wx = 0, wz = 0;
    world_window_origin(game->world, &wx, &wz);
    const int inner_min_x = wx + 1, inner_max_x = wx + WORLD_CACHE_SIDE - 2;
    const int inner_min_z = wz + 1, inner_max_z = wz + WORLD_CACHE_SIDE - 2;
    if (pcx < inner_min_x || pcx > inner_max_x || pcz < inner_min_z ||
        pcz > inner_max_z) {
        world_request_window(game->world, pcx, pcz);
    }
}

/* Look acceleration. The camera lives on four face buttons, so it is all or
   nothing per axis: one fixed rate is either too slow to turn around or too
   coarse to put the crosshair on a block. A press starts at
   LOOK_ACCEL_START of the axis rate (a one-frame tap nudges ~1.5 degrees)
   and eases up to LOOK_ACCEL_PEAK over LOOK_ACCEL_RAMP seconds of holding;
   reversing or releasing starts over. The ramp's average over its first
   half-second is about the old constant rate, so a medium hold feels
   unchanged and only the two ends move. */
#define LOOK_ACCEL_START 0.45f
#define LOOK_ACCEL_PEAK 1.45f
#define LOOK_ACCEL_RAMP 0.45f

static float look_axis_scale(float *hold, int dir, float dt) {
    if (dir == 0) {
        *hold = 0.0f;
        return 0.0f;
    }
    if ((dir > 0 && *hold < 0.0f) || (dir < 0 && *hold > 0.0f)) *hold = 0.0f;
    *hold += dir > 0 ? dt : -dt;
    float t = fabsf(*hold) / LOOK_ACCEL_RAMP;
    if (t > 1.0f) t = 1.0f;
    t = t * t * (3.0f - 2.0f * t);
    return (float)dir *
           (LOOK_ACCEL_START + (LOOK_ACCEL_PEAK - LOOK_ACCEL_START) * t);
}

/* Camera rotation from the look input, clamped to the pitch range. */
static void game_update_camera(Game *game, uint32_t held, float dt) {
    const float speed_scale = game_sensitivity_scale(game->settings.sensitivity);
    const float yaw_sign = game->settings.invert_x ? -1.0f : 1.0f;
    const float pitch_sign = game->settings.invert_pitch ? -1.0f : 1.0f;
    const int yaw_dir = ((held & INPUT_LOOK_RIGHT) ? 1 : 0) -
                        ((held & INPUT_LOOK_LEFT) ? 1 : 0);
    const int pitch_dir = ((held & INPUT_LOOK_UP) ? 1 : 0) -
                          ((held & INPUT_LOOK_DOWN) ? 1 : 0);
    game->yaw += 1.8f * speed_scale * dt * yaw_sign *
                 look_axis_scale(&game->look_hold_yaw, yaw_dir, dt);
    game->pitch += 1.2f * speed_scale * dt * pitch_sign *
                   look_axis_scale(&game->look_hold_pitch, pitch_dir, dt);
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
    /* Entering or leaving the water is audible: the bucket pour already had
       its splash, but the body itself crossed silently. One edge-triggered
       voice each way, at the body, so wading in and climbing out both land. */
    const int was_in_water = game->in_water != 0;
    game->in_water = (feet_block == BLOCK_WATER ||
                      feet_block == BLOCK_FLOWING_WATER ||
                      waist_block == BLOCK_WATER ||
                      waist_block == BLOCK_FLOWING_WATER);
    if (game->in_water != was_in_water && game->world_ready)
        game_audio_at(game, MINENANO_SOUND_SPLASH, game->x, game->y, game->z);
    game->head_in_water = (eye_block == BLOCK_WATER ||
                           eye_block == BLOCK_FLOWING_WATER);
}

/* Horizontal movement with collision-aware step-up / ledge descent, plus the
    first-person bob phase. Raises game->moving while translation input is
    live, which is what pauses the distant LOD fill (see game_load_progress):
    the fill cannot keep up with a walking player on this hardware, so motion
    frames skip it and it resumes when the player stops. */
static void vehicle_ride_step(Game *game, uint32_t held, float dt);
static void game_update_movement(Game *game, uint32_t held, float dt) {
    /* Riding owns locomotion: the inputs drive the hull and the body rides
       it, so the walking below never runs. */
    if (game->riding) {
        vehicle_ride_step(game, held, dt);
        return;
    }
    /* Knockback from the last mob hit rides ahead of walking input: the push
       is the same physics as a step, tested axis by axis, so it can never
       tunnel through a wall. Exponential decay, about half a block total. */
    if (game->knockback_x != 0.0f || game->knockback_z != 0.0f) {
        const float kb_feet = game->y - PLAYER_EYE_HEIGHT;
        const float kdx = game->knockback_x * dt;
        const float kdz = game->knockback_z * dt;
        if (clear_player_at(game, game->x + kdx, game->z, kb_feet))
            game->x += kdx;
        if (clear_player_at(game, game->x, game->z + kdz, kb_feet))
            game->z += kdz;
        const float decay = expf(-PLAYER_KNOCKBACK_DRAG * dt);
        game->knockback_x *= decay;
        game->knockback_z *= decay;
        if (fabsf(game->knockback_x) < 0.05f) game->knockback_x = 0.0f;
        if (fabsf(game->knockback_z) < 0.05f) game->knockback_z = 0.0f;
    }
    float forward = 0.0f, side = 0.0f;
    if (held & INPUT_FORWARD) forward += 1.0f;
    if (held & INPUT_BACK) forward -= 1.0f;
    if (held & INPUT_STRAFE_LEFT) side -= 1.0f;
    if (held & INPUT_STRAFE_RIGHT) side += 1.0f;
    if (forward != 0.0f || side != 0.0f) game->moving = 1;
    /* Sneak's edge refusal compares destination support against the feet
       the step started from. */
    const float sneak_feet = game->y - PLAYER_EYE_HEIGHT;
    int sneaking = 0;
    /* The loaded boundary is solid: hold horizontal motion while the
       footprint streams, so a pending window can never be walked through.
       Both the current body corners and the lead corners (1.6 blocks ahead
       plus the body radius) must be resident: a diagonal step whose centre
       still reads ready must not drag a corner into an unready chunk, where
       reads turn to phantom bedrock (blocking walls out of thin air) or —
       through the dismount path — a hull the physics never gated. Checking
       the standing footprint too keeps the answer safe if a window ever
       shifted under a standing player: holding is always the safe verdict. */
    if (game->world && (forward != 0.0f || side != 0.0f)) {
        const float dir_x = sinf(game->yaw) * forward + cosf(game->yaw) * side;
        const float dir_z = cosf(game->yaw) * forward - sinf(game->yaw) * side;
        const float lead_x = game->x + dir_x * 1.6f;
        const float lead_z = game->z + dir_z * 1.6f;
        static const float CORNER[4][2] = {{-PLAYER_RADIUS, -PLAYER_RADIUS},
                                           {-PLAYER_RADIUS, PLAYER_RADIUS},
                                           {PLAYER_RADIUS, -PLAYER_RADIUS},
                                           {PLAYER_RADIUS, PLAYER_RADIUS}};
        int footprint_ready = 1;
        for (int corner = 0; corner < 4 && footprint_ready; ++corner) {
            const int cur_cx =
                minenano_floorf(game->x + CORNER[corner][0]) >> 4;
            const int cur_cz =
                minenano_floorf(game->z + CORNER[corner][1]) >> 4;
            const int lead_cx =
                minenano_floorf(lead_x + CORNER[corner][0]) >> 4;
            const int lead_cz =
                minenano_floorf(lead_z + CORNER[corner][1]) >> 4;
            if (!world_chunk_is_ready(game->world, cur_cx, cur_cz) ||
                !world_chunk_is_ready(game->world, lead_cx, lead_cz))
                footprint_ready = 0;
        }
        if (!footprint_ready) {
            forward = 0.0f;
            side = 0.0f;
            if (!game->loading_window) ++game->stream_gate_blocks;
            game->loading_window = 1;
            ++game->stream_hold_frames;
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
        /* Era walk is 4.3 blocks/s; the sprint chord stays as the Nano's
           stand-in for double-tap (documented divergence). Sneak crawls at
           the era's 1.3. */
        float base_speed = (held & INPUT_SPRINT) ? 5.2f : 4.3f;
        sneaking =
            (held & INPUT_SNEAK) && game->grounded && !game->in_water;
        if (sneaking) base_speed = 1.3f;
        /* Creative flight cruises faster than a walk but below the era's
           10.9: the 5x5 window streams one section per frame, and a faster
           body would spend the flight parked at the loading border. */
        if (game->flying) base_speed = (held & INPUT_SPRINT) ? 9.0f : 7.0f;
        if (game->in_water) base_speed *= 0.62f;
        const float speed = base_speed * dt;
        const float dx = (sinf(game->yaw) * forward + cosf(game->yaw) * side) * speed;
        const float dz = (cosf(game->yaw) * forward - sinf(game->yaw) * side) * speed;
        /* Sneak refuses edges up front: when the destination footing falls
           away, the step never starts — no snap-down to undo, no ledge to
           leave. Borders never refuse (unknown reads must not trap the body
           at a loading edge). Recomputed after the verdict so a refused
           step truly stands still. */
        float mx = dx, mz = dz;
        if (sneaking && !game->loading_window) {
            const float here =
                player_support_surface(game, game->x, game->z, sneak_feet);
            const float there = player_support_surface(
                game, game->x + dx, game->z + dz, sneak_feet);
            if (there < here - 0.05f) {
                mx = 0.0f;
                mz = 0.0f;
            }
        }
        const float nx = game->x + mx, nz = game->z + mz;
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
    if (game->grounded && (forward != 0.0f || side != 0.0f)) {
        game->walk_phase += (game->in_water ? 6.0f : 9.5f) * dt;
        /* One footstep per half bob cycle: the pip flips each time the phase
           crosses a pi boundary. */
        const uint8_t half = (uint8_t)(game->walk_phase / 3.14159265f);
        if (half != game->step_pip) {
            game->step_pip = half;
            /* The footstep reads what is actually underfoot, so sand hisses
               and planks knock instead of one generic beep for the world. */
            const uint8_t ground = game_block(
                game, minenano_floorf(game->x),
                minenano_floorf(game->y - PLAYER_EYE_HEIGHT) - 1,
                minenano_floorf(game->z));
            game_audio(material_step_sound(ground));
        }
    }
    if (game->walk_phase > 6.2831853f) game->walk_phase -= 6.2831853f;
}

/* Jump impulse and gravity integration, with the ceiling and floor contacts.
   Water is swum, not jumped: holding jump rises toward 2 blocks/s and
   letting go sinks toward 2 blocks/s, the era's rates. Ladders climb at
   2 blocks/s while jump is held against them. */
/* Beta pacing. The era integrates 0.08 blocks/tick^2 with a 2%-per-tick
   drag and jumps at 0.42 blocks/tick: a 1.25-block apex, 0.6 s in the air
   and a 10-block drop in 0.9 s. These continuous constants reproduce all
   three at the 60 Hz fixed step (the earlier 13 / 5.6 pair hung in the air
   for 0.88 s and took 1.25 s to fall ten blocks: floaty). */
#define PLAYER_GRAVITY 29.0f
#define PLAYER_AIR_DRAG 0.4f
#define PLAYER_JUMP_VELOCITY 8.6f
/* Creative flight: vertical rate while jump/sneak is held, and the window
   for the double tap that toggles it. */
#define FLY_VERTICAL_SPEED 6.0f
#define FLY_DOUBLE_TAP_SECONDS 0.30f

/* Creative flight step: no gravity, jump rises, sneak sinks, the ground
   lands. Returns 1 while the body is flying (the walking gravity below must
   not run). */
static int game_update_flight(Game *game, uint32_t held, uint32_t pressed,
                              float dt) {
    if (game->jump_tap_timer > 0.0f) game->jump_tap_timer -= dt;
    if (game->game_mode != GAME_MODE_CREATIVE) {
        game->flying = 0;
        game->jump_tap_timer = 0.0f;
        return 0;
    }
    if (pressed & INPUT_JUMP) {
        if (game->jump_tap_timer > 0.0f && !game->in_water) {
            game->flying = !game->flying;
            game->jump_tap_timer = 0.0f;
            game->vertical_velocity = 0.0f;
            if (game->flying) game->grounded = 0;
            if (game->flying) return 1;
        } else {
            game->jump_tap_timer = FLY_DOUBLE_TAP_SECONDS;
        }
    }
    if (!game->flying) return 0;
    float vy = 0.0f;
    if (held & INPUT_JUMP) vy += FLY_VERTICAL_SPEED;
    if (held & INPUT_SNEAK) vy -= FLY_VERTICAL_SPEED;
    game->vertical_velocity = 0.0f;
    game->fall_start_y = 0.0f;
    game->grounded = 0;
    if (vy == 0.0f) return 1;
    const float old_feet = game->y - PLAYER_EYE_HEIGHT;
    const float next_y = game->y + vy * dt;
    if (vy > 0.0f) {
        if (next_y + 0.2f < (float)WORLD_HEIGHT &&
            clear_player_at(game, game->x, game->z,
                            next_y - PLAYER_EYE_HEIGHT))
            game->y = next_y;
        return 1;
    }
    const float floor_feet =
        player_support_surface(game, game->x, game->z, old_feet);
    if (next_y - PLAYER_EYE_HEIGHT <= floor_feet) {
        /* Sinking onto the ground ends the flight, as in the era. */
        game->y = floor_feet + PLAYER_EYE_HEIGHT;
        game->flying = 0;
        game->grounded = 1;
        return 0;
    }
    game->y = next_y;
    return 1;
}

static void game_update_jump_gravity(Game *game, uint32_t held,
                                     uint32_t pressed, float dt) {
    /* Riding sets the pose: gravity never touches a seated body. Jump steps
       off instead (handled with the dismount input below). */
    if (game->riding) return;
    if (game_update_flight(game, held, pressed, dt)) return;
    const int fpx = minenano_floorf(game->x);
    const int fpz = minenano_floorf(game->z);
    const float feet_y = game->y - PLAYER_EYE_HEIGHT;
    const uint8_t feet_id = game_block(game, fpx, minenano_floorf(feet_y + 0.1f), fpz);
    const uint8_t waist_id =
        game_block(game, fpx, minenano_floorf(feet_y + 0.8f), fpz);
    const int on_ladder = (feet_id == BLOCK_LADDER || waist_id == BLOCK_LADDER);
    if (on_ladder && (held & INPUT_JUMP)) {
        game->vertical_velocity = 2.0f;
        game->grounded = 0;
        game->fall_start_y = 0.0f;
    } else if ((pressed & INPUT_JUMP) && (game->grounded || game->in_water)) {
        game->hint_bits |= (uint8_t)(1u << HINT_JUMP);
        game->vertical_velocity =
            game->in_water ? 3.0f : PLAYER_JUMP_VELOCITY;
        game->grounded = 0;
    } else if (game->in_water && (held & INPUT_JUMP)) {
        if (game->vertical_velocity < 2.0f)
            game->vertical_velocity = 2.0f;
        game->grounded = 0;
    }
    if (!game->grounded) {
        const float old_feet = game->y - PLAYER_EYE_HEIGHT;
        const float next_y = game->y + game->vertical_velocity * dt;
        if (game->vertical_velocity > 0.0f &&
            !clear_player_at(game, game->x, game->z, next_y - PLAYER_EYE_HEIGHT)) {
            game->vertical_velocity = 0.0f; /* Hit ceiling */
        } else {
            game->y = next_y;
        }
        if (game->in_water) {
            game->vertical_velocity -= 4.5f * dt;
        } else {
            game->vertical_velocity -= PLAYER_GRAVITY * dt;
            game->vertical_velocity -=
                game->vertical_velocity * PLAYER_AIR_DRAG * dt;
        }
        /* Swimmers sink feet-first at the era rate instead of accelerating. */
        if (game->in_water && game->vertical_velocity < -2.0f)
            game->vertical_velocity = -2.0f;
        /* The floor is searched from the higher of the two feet: a fast fall
           (up to ~1 block per step near terminal speed) must still meet the
           slab or ledge it crossed this step, not the floor below it. */
        const float new_feet = game->y - PLAYER_EYE_HEIGHT;
        const float floor_feet = player_support_surface(
            game, game->x, game->z, old_feet > new_feet ? old_feet : new_feet);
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

/* ------------------------------------------------------------------------- */
/* Held items: buckets and the bow                                            */
/* ------------------------------------------------------------------------- */
/*
   A bow or a bucket is a material, not a block, so the place button cannot
   mean "place a block" while one is focused. These two use paths hang off the
   same press and consume the same cooldown, which is why the hand rule reads
   as "the hand does what the hand can do" rather than "nothing happened".
*/

/* Replaces one item in the focused shortcut's slot with another state of the
   same item: used by the bucket, whose empty and filled forms are two ids in
   one stack. The new item goes back into the pool, or the ground if the pool
   is full, so the swap never destroys anything. */
static int hand_item_swap(Game *game, uint8_t from_id, uint8_t to_id) {
    const uint8_t focus = game->hotbar_index < 9
                              ? game->hotbar[game->hotbar_index]
                              : HOTBAR_EMPTY;
    if (focus >= INV_SLOT_LIMIT) return 0;
    InvSlot *slot = &game->slots[focus];
    if (slot->count == 0 || slot->kind != RECIPE_MATERIAL ||
        slot->id != from_id)
        return 0;
    slot->count = (uint8_t)(slot->count - 1);
    if (slot->count == 0) memset(slot, 0, sizeof(*slot));
    if (game_inv_add(game, RECIPE_MATERIAL, to_id, 1) != 0)
        (void)game_spawn_item(game, RECIPE_MATERIAL, to_id, 1, game->x,
                              game->y - PLAYER_EYE_HEIGHT + 1.2f, game->z);
    game_sync_hand(game);
    return 1;
}

/* Drinking from the hand: the same consumption and heal the inventory pane's
   use verb performs, for the one item the place button owns as a drink (a milk
   bucket). It takes from the focused shortcut only, so a stack parked in the
   pool is never quietly opened instead of the cup in hand. */
static int game_drink(Game *game, uint8_t item_id, uint8_t heal) {
    const uint8_t focus = game->hotbar_index < 9
                              ? game->hotbar[game->hotbar_index]
                              : HOTBAR_EMPTY;
    if (focus >= INV_SLOT_LIMIT) return 0;
    InvSlot *slot = &game->slots[focus];
    if (slot->count == 0 || slot->kind != RECIPE_MATERIAL ||
        slot->id != item_id)
        return 0;
    if (game->health >= MAX_PLAYER_HEALTH) {
        game_notify(game, STATUS_NOTHING_TO_EAT);
        return 0;
    }
    slot->count = (uint8_t)(slot->count - 1);
    if (slot->count == 0) memset(slot, 0, sizeof(*slot));
    {
        unsigned healed = (unsigned)game->health + heal;
        if (healed > MAX_PLAYER_HEALTH) healed = MAX_PLAYER_HEALTH;
        game->health = (uint8_t)healed;
    }
    game_mark_persistent_change(game);
    game_sync_hand(game);
    game_audio(MINENANO_SOUND_DRINK);
    game_notify(game, STATUS_DRANK);
    return 1;
}

/* Fluid probe for the bucket: the targeting ray deliberately walks THROUGH
   fluids (they are not targetable blocks), so a bucket needs its own march
   that stops on one. Quarter-block steps up to the same reach; a solid cell
   ends the search, so a bucket cannot fill through a wall. */
static int fluid_ray_probe(const Game *game, int *out_x, int *out_y,
                           int *out_z) {
    const float dx = sinf(game->yaw) * cosf(game->pitch);
    const float dy = sinf(game->pitch);
    const float dz = cosf(game->yaw) * cosf(game->pitch);
    for (float t = 0.3f; t <= REACH; t += 0.25f) {
        const int x = minenano_floorf(game->x + dx * t);
        const int y = minenano_floorf(game->y + dy * t);
        const int z = minenano_floorf(game->z + dz * t);
        if (y < 0 || y >= WORLD_HEIGHT) return 0;
        const uint8_t id = game_block(game, x, y, z);
        if (block_is_fluid(id)) {
            *out_x = x;
            *out_y = y;
            *out_z = z;
            return 1;
        }
        if (game_block_is_solid(id)) return 0;
    }
    return 0;
}

/* Whether a live cow stands in the crosshair within reach: the bucket's other
   source. The test is the same forward-cone rule the swing uses (the mob has
   to be what the player is looking at), on the cow's body centre rather than
   its feet. */
static int cow_in_reach(const Game *game) {
    const float fx = sinf(game->yaw) * cosf(game->pitch);
    const float fy = sinf(game->pitch);
    const float fz = cosf(game->yaw) * cosf(game->pitch);
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *mob = mobs_at(&game->mobs, i);
        if (!mob || mob->kind != MOB_KIND_COW) continue;
        const float dx = mob->x - game->x;
        const float dy = (mob->y + mob->height * 0.5f) - game->y;
        const float dz = mob->z - game->z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > REACH * REACH) continue;
        const float len = sqrtf(d2);
        if (len < 1.0e-4f) return 1;
        if ((dx * fx + dy * fy + dz * fz) / len < 0.6f) continue;
        return 1;
    }
    return 0;
}

/* Shears on a sheep in the crosshair: one to three wool at the sheep, the
   fleece gone until it grazes grass again, one point of shear wear. Same
   forward-cone pick as the cow's bucket. Returns 1 when a sheep was in
   reach (sheared now or already bare). */
static int shear_sheep(Game *game) {
    if (game->tool_kind != TOOL_SHEARS) return 0;
    const float fx = sinf(game->yaw) * cosf(game->pitch);
    const float fy = sinf(game->pitch);
    const float fz = cosf(game->yaw) * cosf(game->pitch);
    for (int i = 0; i < MOB_LIMIT; ++i) {
        Mob *mob = &game->mobs.mobs[i];
        if (!mob->alive || mob->kind != MOB_KIND_SHEEP) continue;
        const float dx = mob->x - game->x;
        const float dy = (mob->y + mob->height * 0.5f) - game->y;
        const float dz = mob->z - game->z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > REACH * REACH) continue;
        const float len = sqrtf(d2);
        if (len >= 1.0e-4f && (dx * fx + dy * fy + dz * fz) / len < 0.6f)
            continue;
        if (mob->sheared) {
            game_notify(game, STATUS_ALREADY_SHEARED);
            return 1;
        }
        mob->sheared = 1;
        const uint32_t roll =
            block_drop_roll(game, (int)mob->x, (int)mob->y, (int)mob->z);
        game_spawn_item(game, RECIPE_BLOCK, BLOCK_WOOL,
                        (uint8_t)(1u + (roll >> 8) % 3u), mob->x,
                        mob->y + mob->height, mob->z);
        /* The era's little hop as the fleece comes off. */
        if (mob->on_ground) {
            mob->vy = 3.0f;
            mob->on_ground = 0;
        }
        game_audio_at(game, MINENANO_SOUND_SHEEP, mob->x, mob->y, mob->z);
        wear_tool(game);
        game_notify(game, STATUS_SHEARED);
        return 1;
    }
    return 0;
}

/* Whether a calm (unprovoked) pigman stands in the crosshair within reach:
   the barter partner. Angry bodies do not trade — they chase. Same
   forward-cone rule as the bucket's cow. */
static const Mob *pigman_in_reach(const Game *game) {
    const float fx = sinf(game->yaw) * cosf(game->pitch);
    const float fy = sinf(game->pitch);
    const float fz = cosf(game->yaw) * cosf(game->pitch);
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *mob = mobs_at(&game->mobs, i);
        if (!mob || mob->kind != MOB_KIND_ZOMBIE_PIGMAN || mob->angry)
            continue;
        const float dx = mob->x - game->x;
        const float dy = (mob->y + mob->height * 0.5f) - game->y;
        const float dz = mob->z - game->z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > REACH * REACH) continue;
        const float len = sqrtf(d2);
        if (len < 1.0e-4f) return mob;
        if ((dx * fx + dy * fy + dz * fz) / len < 0.6f) continue;
        return mob;
    }
    return NULL;
}

/* Bartering: a gold ingot in hand, offered to a calm pigman in reach, comes
   back as Nether goods. The table pays in blocks and dust the Nether owns —
   never gold, so the trade cannot fund itself. A full pool drops the gift
   at the player's feet like every other overflow. Returns 1 on a trade. */
static int trade_with_pigman(Game *game) {
    const uint8_t focus = game->hotbar_index < 9
                              ? game->hotbar[game->hotbar_index]
                              : HOTBAR_EMPTY;
    if (focus >= INV_SLOT_LIMIT) return 0;
    InvSlot *slot = &game->slots[focus];
    if (slot->count == 0 || slot->kind != RECIPE_MATERIAL ||
        slot->id != ITEM_GOLD_INGOT)
        return 0;
    if (!pigman_in_reach(game)) return 0;
    slot->count = (uint8_t)(slot->count - 1);
    if (slot->count == 0) memset(slot, 0, sizeof(*slot));
    const uint32_t roll =
        block_drop_roll(game, minenano_floorf(game->x),
                        minenano_floorf(game->y), minenano_floorf(game->z));
    uint8_t kind = RECIPE_MATERIAL, id = ITEM_SULPHUR;
    unsigned count = 2;
    switch (roll % 6u) {
        case 0: kind = RECIPE_MATERIAL; id = ITEM_SULPHUR; count = 2; break;
        case 1: kind = RECIPE_BLOCK; id = BLOCK_GLOWSTONE; count = 1; break;
        case 2: kind = RECIPE_BLOCK; id = BLOCK_SOUL_SAND; count = 4; break;
        case 3: kind = RECIPE_BLOCK; id = BLOCK_OBSIDIAN; count = 1; break;
        case 4: kind = RECIPE_MATERIAL; id = ITEM_FLINT; count = 3; break;
        default: kind = RECIPE_BLOCK; id = BLOCK_NETHERRACK; count = 8; break;
    }
    const unsigned leftover = game_inv_add(game, kind, id, count);
    if (leftover != 0)
        (void)game_spawn_item(game, kind, id, (uint8_t)leftover, game->x,
                              game->y - PLAYER_EYE_HEIGHT + 1.2f, game->z);
    game_mark_persistent_change(game);
    game_sync_hand(game);
    game_notify(game, STATUS_BARTERED);
    return 1;
}

/* An empty bucket fills from the fluid the crosshair is on; a full one pours
   its fluid into the last empty cell before the hit. Both directions consume
   the source cell, exactly like the era's bucket, and both leave the other
   form in the hand. */
static void use_bucket(Game *game) {
    const uint8_t focus = game->hotbar_index < 9
                              ? game->hotbar[game->hotbar_index]
                              : HOTBAR_EMPTY;
    if (focus >= INV_SLOT_LIMIT) return;
    const InvSlot *held_slot = &game->slots[focus];
    if (held_slot->count == 0 || held_slot->kind != RECIPE_MATERIAL) return;
    const uint8_t item = held_slot->id;
    int hx, hy, hz, lx, ly, lz;
    const int has_target = game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz);
    if (item == ITEM_BUCKET) {
        /* The cow is the bucket's third source: aim at one in reach and the
           pail comes back with milk, before any fluid is looked for. */
        if (cow_in_reach(game)) {
            if (hand_item_swap(game, ITEM_BUCKET, ITEM_MILK_BUCKET))
                game_notify(game, STATUS_BUCKET_FILLED);
            return;
        }
        /* The fluid march, not the targeting ray: a bucket targets what it can
           see into, and fluids are invisible to the block ray. */
        if (!fluid_ray_probe(game, &hx, &hy, &hz)) {
            game_notify(game, STATUS_NOTHING_TO_BUILD_ON);
            return;
        }
        const uint8_t hit = game_block(game, hx, hy, hz);
        uint8_t filled = 0;
        if (hit == BLOCK_WATER || hit == BLOCK_FLOWING_WATER)
            filled = ITEM_WATER_BUCKET;
        else if (hit == BLOCK_STATIONARY_LAVA || hit == BLOCK_FLOWING_LAVA)
            filled = ITEM_LAVA_BUCKET;
        if (!filled) {
            game_notify(game, STATUS_CANNOT_PLACE);
            return;
        }
        if (game_set_block(game, hx, hy, hz, BLOCK_AIR) != WORLD_ACCESS_OK) {
            game_notify(game, STATUS_CANNOT_PLACE);
            return;
        }
        (void)game_set_meta(game, hx, hy, hz, 0);
        game->changed_blocks++;
        game_mark_persistent_change(game);
        if (hand_item_swap(game, ITEM_BUCKET, filled)) {
            game_notify(game, STATUS_BUCKET_FILLED);
            /* Scooping water splashes; lava comes up silent and heavy. */
            if (filled == ITEM_WATER_BUCKET)
                game_audio(MINENANO_SOUND_SPLASH);
        }
        return;
    }
    if (item == ITEM_WATER_BUCKET || item == ITEM_LAVA_BUCKET) {
        if (!has_target || lx < 0 || lx >= WORLD_WIDTH || ly < 1 ||
            ly >= WORLD_HEIGHT - 1 || lz < 0 || lz >= WORLD_DEPTH ||
            game_block(game, lx, ly, lz) != BLOCK_AIR) {
            game_notify(game, STATUS_CANNOT_PLACE);
            return;
        }
        const uint8_t fluid =
            item == ITEM_LAVA_BUCKET ? BLOCK_STATIONARY_LAVA : BLOCK_WATER;
        if (game_set_block(game, lx, ly, lz, fluid) != WORLD_ACCESS_OK) {
            game_notify(game, STATUS_CANNOT_PLACE);
            return;
        }
        (void)game_set_meta(game, lx, ly, lz, 0);
        game->changed_blocks++;
        game_mark_persistent_change(game);
        if (hand_item_swap(game, item, ITEM_BUCKET)) {
            game_notify(game, STATUS_BUCKET_POURED);
            /* Water lands with a splash; poured lava hisses through the
               world sim instead (fire and obsidian announce it). */
            if (fluid == BLOCK_WATER)
                game_audio(MINENANO_SOUND_SPLASH);
        }
        return;
    }
}

/* Cake eats by the slice: six bites to the block, each healing a little.
   Returns 1 when the target was cake (eaten or refused full). */
static int use_cake(Game *game) {
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) return 0;
    if (game_block(game, hx, hy, hz) != BLOCK_CAKE) return 0;
    uint8_t meta = 0;
    if (world_get_meta(game->world, hx, hy, hz, &meta) != WORLD_ACCESS_OK)
        meta = 0;
    if (meta >= 6) meta = 5;
    if (game->health >= MAX_PLAYER_HEALTH) {
        game_notify(game, STATUS_NOTHING_TO_EAT);
        return 1;
    }
    {
        unsigned healed = (unsigned)game->health + CAKE_SLICE_HEAL;
        if (healed > MAX_PLAYER_HEALTH) healed = MAX_PLAYER_HEALTH;
        game->health = (uint8_t)healed;
    }
    if (meta >= 5) {
        (void)game_set_block(game, hx, hy, hz, BLOCK_AIR);
        (void)game_set_meta(game, hx, hy, hz, 0);
    } else {
        (void)game_set_meta(game, hx, hy, hz, (uint8_t)(meta + 1u));
    }
    game->changed_blocks++;
    game_mark_persistent_change(game);
    game_audio(MINENANO_SOUND_PLACE);
    game_notify(game, STATUS_ATE);
    return 1;
}

/* Dye in hand on a wool block recolors it: rose red, dandelion yellow,
   cactus green and lapis map to their Beta wool metas, bonemeal washes back
   to white. Returns 1 when the target was wool (dyed or already that color,
   which spends nothing). */
static int dye_wool_target(Game *game, uint8_t hand_item) {
    uint8_t want_meta;
    switch (hand_item) {
        case ITEM_ROSE_RED: want_meta = 14; break;
        case ITEM_DANDELION_YELLOW: want_meta = 4; break;
        case ITEM_CACTUS_GREEN: want_meta = 13; break;
        case ITEM_LAPIS_LAZULI: want_meta = 11; break;
        case ITEM_BONEMEAL: want_meta = 0; break;
        default: return 0;
    }
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) return 0;
    if (game_block(game, hx, hy, hz) != BLOCK_WOOL) return 0;
    uint8_t meta = 0;
    if (world_get_meta(game->world, hx, hy, hz, &meta) != WORLD_ACCESS_OK)
        meta = 0;
    if ((meta & 0xFu) == want_meta) return 1;
    (void)game_set_meta(game, hx, hy, hz, want_meta);
    /* Creative never spends: dye, like placement, is free there. */
    if (game->game_mode == GAME_MODE_SURVIVAL)
        (void)game_inv_remove(game, RECIPE_MATERIAL, hand_item, 1);
    game->changed_blocks++;
    game_mark_persistent_change(game);
    game_sync_hand(game);
    game_audio(MINENANO_SOUND_PLACE);
    return 1;
}

/* Bonemeal in hand on a sapling, a crop or a lawn: the era's fertilizer
   (world_sim_fertilize owns what each target does). One dose per press. */
static int use_bonemeal(Game *game, uint8_t hand_item) {
    if (hand_item != ITEM_BONEMEAL) return 0;
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) return 0;
    if (!world_sim_fertilize(game, hx, hy, hz,
                             block_drop_roll(game, hx, hy, hz)))
        return 0;
    if (game->game_mode == GAME_MODE_SURVIVAL)
        (void)game_inv_remove(game, RECIPE_MATERIAL, hand_item, 1);
    game_sync_hand(game);
    emit_break_particles(game, BLOCK_LEAVES, hx, hy, hz, 4);
    game_audio(MINENANO_SOUND_PLACE);
    return 1;
}

/* Flint and steel: lights the aimed cell on fire, or the portal when
   the strike lands inside obsidian (try_portal_ignite runs first).
   One spark per press; the spark spends one steel. */
static int use_flint(Game *game) {
    const uint8_t focus = game->hotbar_index < 9
                              ? game->hotbar[game->hotbar_index]
                              : HOTBAR_EMPTY;
    if (focus >= INV_SLOT_LIMIT) return 0;
    InvSlot *held_slot = &game->slots[focus];
    if (held_slot->count == 0 || held_slot->kind != RECIPE_MATERIAL ||
        held_slot->id != ITEM_FLINT_AND_STEEL)
        return 0;
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) {
        game_notify(game, STATUS_CANNOT_PLACE);
        return 0;
    }
    if (try_portal_ignite(game, lx, ly, lz)) {
        held_slot->count = (uint8_t)(held_slot->count - 1);
        if (held_slot->count == 0) memset(held_slot, 0, sizeof(*held_slot));
        game_sync_hand(game);
        return 1;
    }
    /* A spark on TNT lights the fuse instead of placing fire: the flame that
       would have gone in the neighbouring air cell becomes the lit block. The
       struck cell is hx/hy/hz — lx/ly/lz is the empty cell in front of it, the
       one the fire path below fills. */
    if (game_block(game, hx, hy, hz) == BLOCK_TNT) {
        if (!tnt_prime(game, hx, hy, hz)) {
            game_notify(game, STATUS_CANNOT_PLACE);
            return 0;
        }
        held_slot->count = (uint8_t)(held_slot->count - 1);
        if (held_slot->count == 0) memset(held_slot, 0, sizeof(*held_slot));
        game_sync_hand(game);
        game_audio_at(game, MINENANO_SOUND_FUSE, (float)hx, (float)hy,
                      (float)hz);
        game_notify(game, STATUS_TNT_LIT);
        return 1;
    }
    if (lx < 0 || lx >= WORLD_WIDTH || ly < 1 || ly >= WORLD_HEIGHT - 1 ||
        lz < 0 || lz >= WORLD_DEPTH ||
        game_block(game, lx, ly, lz) != BLOCK_AIR) {
        game_notify(game, STATUS_CANNOT_PLACE);
        return 0;
    }
    if (game_set_block(game, lx, ly, lz, BLOCK_FIRE) != WORLD_ACCESS_OK) {
        game_notify(game, STATUS_CANNOT_PLACE);
        return 0;
    }
    (void)game_set_meta(game, lx, ly, lz, 0);
    world_sim_note_fire(lx, ly, lz);
    held_slot->count = (uint8_t)(held_slot->count - 1);
    if (held_slot->count == 0) memset(held_slot, 0, sizeof(*held_slot));
    game->changed_blocks++;
    game_mark_persistent_change(game);
    game_sync_hand(game);
    game_notify(game, STATUS_FIRE_LIT);
    return 1;
}

/* --- Bow and arrows ------------------------------------------------------- */

static void game_spawn_arrow(Game *game) {
    for (int i = 0; i < ARROW_LIMIT; ++i) {
        if (game->arrows[i].alive) continue;
        ArrowEntity *a = &game->arrows[i];
        const float cos_p = cosf(game->pitch);
        const float dx = sinf(game->yaw) * cos_p;
        const float dy = sinf(game->pitch);
        const float dz = cosf(game->yaw) * cos_p;
        a->x = game->x + dx * 0.45f;
        a->y = game->y - 0.12f + dy * 0.45f;
        a->z = game->z + dz * 0.45f;
        const float speed = 20.0f;
        a->vx = dx * speed;
        a->vy = dy * speed;
        a->vz = dz * speed;
        a->age = 0.0f;
        a->hostile = 0;   /* the player's arrow: ends on a mob, not the body */
        a->projectile = PROJECTILE_ARROW;
        a->alive = 1;
        return;
    }
}

/* Fires one arrow from the quiver the pool holds. Returns 0 with no arrows,
   which the caller reports. */
static int game_bow_fire(Game *game) {
    if (game_inv_count(game, RECIPE_MATERIAL, ITEM_ARROW) == 0) return 0;
    (void)game_inv_remove(game, RECIPE_MATERIAL, ITEM_ARROW, 1);
    game_spawn_arrow(game);
    game_sync_hand(game);
    return 1;
}

/* One egg, thrown. The same ballistics as an arrow but lighter and slower,
   which is what makes it arc short and land somewhere the player can see. It
   never drops back as an item: the pool is the quiver, and an egg that came
   out of the hand goes back into the world as a chance of a chick. */
/* A thrown egg or snowball: the same light ballistics, different payloads.
   Eggs hatch, snowballs shove. Returns 0 with no free shaft or no ammo. */
static int game_lob_throw(Game *game, uint8_t item, uint8_t projectile) {
    if (game_inv_count(game, RECIPE_MATERIAL, item) == 0) return 0;
    for (int i = 0; i < ARROW_LIMIT; ++i) {
        if (game->arrows[i].alive) continue;
        ArrowEntity *a = &game->arrows[i];
        const float cos_p = cosf(game->pitch);
        const float dx = sinf(game->yaw) * cos_p;
        const float dy = sinf(game->pitch);
        const float dz = cosf(game->yaw) * cos_p;
        const float speed = 14.0f;
        a->x = game->x + dx * 0.45f;
        a->y = game->y - 0.12f + dy * 0.45f;
        a->z = game->z + dz * 0.45f;
        a->vx = dx * speed;
        a->vy = dy * speed;
        a->vz = dz * speed;
        a->age = 0.0f;
        a->hostile = 0;
        a->projectile = projectile;
        a->alive = 1;
        (void)game_inv_remove(game, RECIPE_MATERIAL, item, 1);
        game_sync_hand(game);
        return 1;
    }
    return 0;
}

static int game_egg_throw(Game *game) {
    return game_lob_throw(game, ITEM_EGG, PROJECTILE_EGG);
}

static int game_snowball_throw(Game *game) {
    return game_lob_throw(game, ITEM_SNOWBALL, PROJECTILE_SNOWBALL);
}

/* Beta's egg: one in eight hatches a chick where it lands. The mob pool is
   the only thing that can hold a mob, so a hatch takes a free slot exactly
   the way the spawner does — no new entity type, no allocation, and nothing
   serialized (the pool is session state). */
static void egg_hatch(Game *game, float x, float y, float z) {
    const uint32_t roll = block_drop_roll(game, minenano_floorf(x),
                                          minenano_floorf(y),
                                          minenano_floorf(z));
    if (((roll >> 8) & 7u) != 0u) return;   /* 1 in 8 */
    for (int i = 0; i < MOB_LIMIT; ++i) {
        if (game->mobs.mobs[i].alive) continue;
        mob_setup(&game->mobs.mobs[i], MOB_KIND_CHICKEN, x, y, z);
        return;
    }
}

/* A chicken near the player lays an egg into the world: the roster's second
   product and the only way a player ever gets one. One roll per interval, so
   a flock does not flood the pool; the egg itself is an ordinary item entity
   and is picked up like any other drop. */
static void egg_lay_tick(Game *game, float dt) {
    if (game->egg_lay_timer > 0.0f) {
        game->egg_lay_timer -= dt;
        return;
    }
    game->egg_lay_timer = EGG_LAY_INTERVAL;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *mob = mobs_at(&game->mobs, i);
        if (!mob || mob->kind != MOB_KIND_CHICKEN) continue;
        const float dx = mob->x - game->x, dz = mob->z - game->z;
        if (dx * dx + dz * dz > 16.0f * 16.0f) continue;
        (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_EGG, 1,
                              mob->x, mob->y + 0.3f, mob->z);
        return;
    }
}

/* A player's arrow meeting a ghast's burst turns it: the fireball takes the
   arrow's line back the way it came and stops being the ghast's. Returns 1
   when a burst was turned (the arrow is spent). */
static int deflect_fireball_at(Game *game, float nx, float ny, float nz,
                               float dx, float dy, float dz) {
    for (int j = 0; j < ARROW_LIMIT; ++j) {
        ArrowEntity *f = &game->arrows[j];
        if (!f->alive || f->projectile != PROJECTILE_FIREBALL || !f->hostile)
            continue;
        const float ox = f->x - nx, oy = f->y - ny, oz = f->z - nz;
        if (ox * ox + oy * oy + oz * oz > 0.64f) continue;
        const float speed = 10.0f;
        f->vx = dx * speed;
        f->vy = dy * speed;
        f->vz = dz * speed;
        f->hostile = 0;
        f->age = 0.0f;
        game_audio_at(game, MINENANO_SOUND_EXPLODE, nx, ny, nz);
        return 1;
    }
    return 0;
}

/* A swing meeting a ghast's burst turns it onto the look line: the era's
   melee deflection. Runs even when the swing hit no mob, and never blocks
   the mining below. */
static void deflect_fireballs_melee(Game *game) {
    const float cos_p = cosf(game->pitch);
    const float dx = sinf(game->yaw) * cos_p;
    const float dy = sinf(game->pitch);
    const float dz = cosf(game->yaw) * cos_p;
    for (int j = 0; j < ARROW_LIMIT; ++j) {
        ArrowEntity *f = &game->arrows[j];
        if (!f->alive || f->projectile != PROJECTILE_FIREBALL || !f->hostile)
            continue;
        const float ox = f->x - game->x, oy = f->y - game->y,
                    oz = f->z - game->z;
        const float d2 = ox * ox + oy * oy + oz * oz;
        if (d2 > 3.5f * 3.5f || d2 < 0.0001f) continue;
        const float d = sqrtf(d2);
        if ((ox * dx + oy * dy + oz * dz) / d <= 0.5f) continue;
        const float speed = 10.0f;
        f->vx = dx * speed;
        f->vy = dy * speed;
        f->vz = dz * speed;
        f->hostile = 0;
        f->age = 0.0f;
        game->held_swing = 1.0f;
        game_audio_at(game, MINENANO_SOUND_EXPLODE, f->x, f->y, f->z);
    }
}

/* --- Vehicles: minecarts and boats --------------------------------------
   Carts run flat rails (no slopes on this grid), boats float their water
   cell. Both stop at solid cells instead of clipping; boats shatter on a
   fast wall hit into planks and sticks. Board and alight with Select while
   looking at the hull (3.5 blocks, sighted); Jump also steps off. */

static int vehicle_is_rail(uint8_t id) {
    return id == BLOCK_RAIL || id == BLOCK_POWERED_RAIL ||
           id == BLOCK_DETECTOR_RAIL;
}

static int vehicle_is_water(uint8_t id) {
    return id == BLOCK_WATER || id == BLOCK_FLOWING_WATER;
}

/* 1 when a live vehicle stands on the cell: detector rails read this live,
   so no sweep state and no meta to persist. */
static int game_vehicle_on_cell(const Game *game, int x, int y, int z) {
    if (!game) return 0;
    for (int i = 0; i < VEHICLE_LIMIT; ++i) {
        const Vehicle *v = &game->vehicles[i];
        if (!v->alive) continue;
        if (minenano_floorf(v->x) == x && minenano_floorf(v->y + 0.1f) == y &&
            minenano_floorf(v->z) == z)
            return 1;
    }
    return 0;
}

static Vehicle *vehicle_free_slot(Game *game) {
    for (int i = 0; i < VEHICLE_LIMIT; ++i)
        if (!game->vehicles[i].alive) return &game->vehicles[i];
    return NULL;
}

/* Placing a cart wants a rail under it with headroom; a boat wants water
   with air above. Returns 1 on placement (one item spent). */
static int place_vehicle(Game *game, uint8_t item) {
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz)) {
        game_notify(game, STATUS_CANNOT_PLACE);
        return 0;
    }
    const uint8_t target = game_block(game, hx, hy, hz);
    Vehicle *v = vehicle_free_slot(game);
    if (!v) {
        game_notify(game, STATUS_CANNOT_PLACE);
        return 0;
    }
    if (item == ITEM_MINECART) {
        if (!vehicle_is_rail(target)) return 0;
        if (game_block_is_solid(game_block(game, hx, hy + 1, hz))) {
            game_notify(game, STATUS_CANNOT_PLACE);
            return 0;
        }
        v->x = (float)hx + 0.5f;
        v->y = (float)hy;
        v->z = (float)hz + 0.5f;
    } else {
        /* Boats want water, and the block ray walks straight through fluids
           to the floor below: probe for the water itself like a bucket. */
        int wx = hx, wy = hy, wz = hz;
        if (!vehicle_is_water(target)) {
            if (!fluid_ray_probe(game, &wx, &wy, &wz)) {
                game_notify(game, STATUS_CANNOT_PLACE);
                return 0;
            }
        }
        if (wy + 1 >= WORLD_HEIGHT ||
            game_block_is_solid(game_block(game, wx, wy + 1, wz))) {
            game_notify(game, STATUS_CANNOT_PLACE);
            return 0;
        }
        hx = wx;
        hy = wy;
        hz = wz;
        v->x = (float)hx + 0.5f;
        v->y = (float)hy + 1.0f;
        v->z = (float)hz + 0.5f;
    }
    v->vx = 0.0f;
    v->vz = 0.0f;
    v->kind = item == ITEM_BOAT ? VEHICLE_BOAT : VEHICLE_CART;
    v->alive = 1;
    (void)game_inv_remove(game, RECIPE_MATERIAL, item, 1);
    game_sync_hand(game);
    game->held_swing = 1.0f;
    game_audio(MINENANO_SOUND_PLACE);
    return 1;
}

/* Steps off beside the hull: the hull's own cell when free, else the first
   free neighbour, else the hull's cell anyway (collision sorts it out). */
static void vehicle_alight(Game *game) {
    if (!game || !game->riding) return;
    Vehicle *v = &game->vehicles[game->riding - 1];
    game->riding = 0;
    float nx = v->alive ? v->x : game->x;
    float nz = v->alive ? v->z : game->z;
    float ny = v->alive ? v->y : game->y - PLAYER_EYE_HEIGHT;
    static const int no[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    if (!clear_player_at(game, nx, nz, ny)) {
        for (int d = 0; d < 4; ++d) {
            const float cx = nx + (float)no[d][0];
            const float cz = nz + (float)no[d][1];
            if (clear_player_at(game, cx, cz, ny)) {
                nx = cx;
                nz = cz;
                break;
            }
        }
    }
    game->x = nx;
    game->z = nz;
    game->y = ny + PLAYER_EYE_HEIGHT;
    game->vertical_velocity = 0.0f;
    game->grounded = 1;
    game->fall_start_y = 0.0f;
}

/* Select on a sighted hull within 3.5 blocks boards it (or steps off when
   already riding). Returns 1 when a hull owned the press. */
static int vehicle_use(Game *game) {
    if (!game) return 0;
    if (game->riding) {
        vehicle_alight(game);
        game_audio(MINENANO_SOUND_PLACE);
        return 1;
    }
    const float cos_p = cosf(game->pitch);
    const float dx = sinf(game->yaw) * cos_p;
    const float dy = sinf(game->pitch);
    const float dz = cosf(game->yaw) * cos_p;
    for (int i = 0; i < VEHICLE_LIMIT; ++i) {
        Vehicle *v = &game->vehicles[i];
        if (!v->alive) continue;
        const float ox = v->x - game->x, oy = v->y + 0.5f - game->y,
                    oz = v->z - game->z;
        const float d2 = ox * ox + oy * oy + oz * oz;
        if (d2 > 3.5f * 3.5f || d2 < 0.0001f) continue;
        const float d = sqrtf(d2);
        if ((ox * dx + oy * dy + oz * dz) / d <= 0.5f) continue;
        if (!game_mob_los(game, game->x, game->y, game->z, v->x, v->y + 0.5f,
                          v->z))
            continue;
        game->riding = (uint8_t)(i + 1);
        game->vertical_velocity = 0.0f;
        game->fall_start_y = 0.0f;
        game_audio(MINENANO_SOUND_PLACE);
        return 1;
    }
    return 0;
}

/* One riding step: the inputs drive the hull and the body rides it. Carts
   accelerate toward the held direction on rails (boosted on powered
   track), boats on water; both bleed speed with friction and stop at solid
   cells. A fast boat meeting a wall shatters into planks and sticks. */
static void vehicle_ride_step(Game *game, uint32_t held, float dt) {
    if (!game || !game->riding) return;
    Vehicle *v = &game->vehicles[game->riding - 1];
    if (!v->alive) {
        game->riding = 0;
        return;
    }
    float forward = 0.0f, side = 0.0f;
    if (held & INPUT_FORWARD) forward += 1.0f;
    if (held & INPUT_BACK) forward -= 1.0f;
    if (held & INPUT_STRAFE_LEFT) side -= 1.0f;
    if (held & INPUT_STRAFE_RIGHT) side += 1.0f;
    const float magnitude = sqrtf(forward * forward + side * side);
    if (magnitude > 1.0f) {
        forward /= magnitude;
        side /= magnitude;
    }
    const float dir_x = sinf(game->yaw) * forward + cosf(game->yaw) * side;
    const float dir_z = cosf(game->yaw) * forward - sinf(game->yaw) * side;
    if (v->kind == VEHICLE_CART) {
        const int cx = minenano_floorf(v->x);
        const int cy = minenano_floorf(v->y + 0.1f);
        const int cz = minenano_floorf(v->z);
        const uint8_t rail = game_block(game, cx, cy, cz);
        if (game->world &&
            !world_chunk_is_ready(game->world, cx >> 4, cz >> 4)) {
            /* Hull over cells whose physics is unknown: hold, same contract
               as the border below. */
            v->vx = 0.0f;
            v->vz = 0.0f;
        } else if (!vehicle_is_rail(rail)) {
            /* Derailed (track broken under it): roll out and stop. */
            const float grip = 1.0f - 6.0f * dt;
            const float keep = grip < 0.0f ? 0.0f : grip;
            v->vx *= keep;
            v->vz *= keep;
        } else {
            const float target =
                (rail == BLOCK_POWERED_RAIL &&
                 game_cell_is_powered(game, cx, cy, cz))
                    ? CART_BOOST_SPEED
                    : ((forward != 0.0f || side != 0.0f) ? CART_MAX_SPEED
                                                        : 0.0f);
            v->vx += (dir_x * target - v->vx) *
                     (target > 0.0f ? 2.0f * dt : 5.0f * dt);
            v->vz += (dir_z * target - v->vz) *
                     (target > 0.0f ? 2.0f * dt : 5.0f * dt);
            const float speed = sqrtf(v->vx * v->vx + v->vz * v->vz);
            if (speed > target && target > 0.0f) {
                v->vx *= target / speed;
                v->vz *= target / speed;
            }
        }
        const float nx = v->x + v->vx * dt, nz = v->z + v->vz * dt;
        const int ncx = minenano_floorf(nx), ncz = minenano_floorf(nz);
        const int ncy = minenano_floorf(v->y + 0.1f);
        const uint8_t ahead = game_block(game, ncx, ncy, ncz);
        const uint8_t headroom = game_block(game, ncx, ncy + 1, ncz);
        /* Loading border: an unready chunk reads as phantom bedrock, which
           the rail check below would already refuse — but only by accident
           of the bedrock mapping, and the boat arm has no such luck (it
           shatters on phantom walls). Hold explicitly: stop the hull without
           destroying it, and resume when the chunk lands. */
        if (game->world &&
            !world_chunk_is_ready(game->world, ncx >> 4, ncz >> 4)) {
            v->vx = 0.0f;
            v->vz = 0.0f;
        } else if ((ncx != cx || ncz != cz) && !vehicle_is_rail(ahead)) {
            v->vx = 0.0f;
            v->vz = 0.0f;
        } else if (game_block_is_solid(ahead) ||
                   game_block_is_solid(headroom)) {
            v->vx = 0.0f;
            v->vz = 0.0f;
        } else {
            v->x = nx;
            v->z = nz;
            v->y = (float)ncy;
        }
    } else {
        const int cx = minenano_floorf(v->x);
        const int cy = minenano_floorf(v->y);
        const int cz = minenano_floorf(v->z);
        const uint8_t under = game_block(game, cx, cy - 1, cz);
        if (game->world &&
            !world_chunk_is_ready(game->world, cx >> 4, cz >> 4)) {
            /* Hull over cells whose physics is unknown: hold, same contract
               as the border below. */
            const float grip = 1.0f - 6.0f * dt;
            const float keep = grip < 0.0f ? 0.0f : grip;
            v->vx *= keep;
            v->vz *= keep;
        } else if (!vehicle_is_water(under) && !vehicle_is_water(game_block(
                                                game, cx, cy, cz))) {
            /* Beached: hard stop until broken out (a swing breaks the hull
               back into items) or refloated. */
            const float grip = 1.0f - 6.0f * dt;
            const float keep = grip < 0.0f ? 0.0f : grip;
            v->vx *= keep;
            v->vz *= keep;
        } else {
            /* Ride the surface: feet seek the top of the water column. From
               air above the drink, look down for it first; with no water
               below, the hull is beached and stops hard. */
            int s = cy;
            while (s > 0 &&
                   game_block(game, cx, s, cz) == BLOCK_AIR)
                --s;
            if (!vehicle_is_water(game_block(game, cx, s, cz))) {
                const float grip = 1.0f - 6.0f * dt;
                const float keep = grip < 0.0f ? 0.0f : grip;
                v->vx *= keep;
                v->vz *= keep;
            } else {
                while (s + 1 < WORLD_HEIGHT &&
                       vehicle_is_water(game_block(game, cx, s + 1, cz)))
                    ++s;
                v->y = (float)s + 1.0f;
                const float target =
                    (forward != 0.0f || side != 0.0f) ? BOAT_MAX_SPEED : 0.0f;
                v->vx += (dir_x * target - v->vx) *
                         (target > 0.0f ? 1.5f * dt : 3.0f * dt);
                v->vz += (dir_z * target - v->vz) *
                         (target > 0.0f ? 1.5f * dt : 3.0f * dt);
            }
        }
        const float speed = sqrtf(v->vx * v->vx + v->vz * v->vz);
        const float nx = v->x + v->vx * dt, nz = v->z + v->vz * dt;
        const int ncy = minenano_floorf(v->y);
        const uint8_t ahead =
            game_block(game, minenano_floorf(nx), ncy, minenano_floorf(nz));
        const uint8_t ahead_up =
            game_block(game, minenano_floorf(nx), ncy + 1, minenano_floorf(nz));
        /* Loading border (same contract as the cart arm above): an unready
           chunk reads as phantom bedrock, which below — at speed — shatters
           the hull on a wall that was never there. Hold instead: no advance,
           no shatter, resume when the chunk lands. */
        if (game->world &&
            !world_chunk_is_ready(game->world, minenano_floorf(nx) >> 4,
                                  minenano_floorf(nz) >> 4)) {
            v->vx = 0.0f;
            v->vz = 0.0f;
        } else if (game_block_is_solid(ahead) || game_block_is_solid(ahead_up)) {
            if (speed > 4.0f) {
                /* Hull shattered on the rocks: planks and sticks wash up. */
                v->alive = 0;
                game->riding = 0;
                (void)game_spawn_item(game, RECIPE_BLOCK, BLOCK_PLANKS, 3,
                                      v->x, v->y + 0.5f, v->z);
                (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_STICK, 2,
                                      v->x, v->y + 0.5f, v->z);
                game_audio(MINENANO_SOUND_BREAK_WOOD);
                vehicle_alight(game);
                return;
            }
            v->vx = 0.0f;
            v->vz = 0.0f;
        } else {
            v->x = nx;
            v->z = nz;
        }
    }
    game->x = v->x;
    game->z = v->z;
    game->y = v->y + PLAYER_EYE_HEIGHT;
    game->vertical_velocity = 0.0f;
    game->grounded = 1;
    game->fall_start_y = 0.0f;
    game->moving =
        (sqrtf(v->vx * v->vx + v->vz * v->vz) > 0.5f) ? 1 : game->moving;
}

/* A swing meeting a hull breaks it back into items: carts drop whole, boats
   break into planks and sticks. Runs when the swing hit no mob, and never
   blocks the mining below. */
static void break_vehicle_swing(Game *game) {
    if (!game) return;
    const float cos_p = cosf(game->pitch);
    const float dx = sinf(game->yaw) * cos_p;
    const float dy = sinf(game->pitch);
    const float dz = cosf(game->yaw) * cos_p;
    for (int i = 0; i < VEHICLE_LIMIT; ++i) {
        Vehicle *v = &game->vehicles[i];
        if (!v->alive) continue;
        const float ox = v->x - game->x, oy = v->y + 0.5f - game->y,
                    oz = v->z - game->z;
        const float d2 = ox * ox + oy * oy + oz * oz;
        if (d2 > 3.5f * 3.5f || d2 < 0.0001f) continue;
        const float d = sqrtf(d2);
        if ((ox * dx + oy * dy + oz * dz) / d <= 0.5f) continue;
        if (!game_mob_los(game, game->x, game->y, game->z, v->x, v->y + 0.5f,
                          v->z))
            continue;
        v->alive = 0;
        if (game->riding == (uint8_t)(i + 1)) vehicle_alight(game);
        if (v->kind == VEHICLE_BOAT) {
            (void)game_spawn_item(game, RECIPE_BLOCK, BLOCK_PLANKS, 3, v->x,
                                  v->y + 0.5f, v->z);
            (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_STICK, 2, v->x,
                                  v->y + 0.5f, v->z);
            game_audio(MINENANO_SOUND_BREAK_WOOD);
        } else {
            (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_MINECART, 1,
                                  v->x, v->y + 0.5f, v->z);
            game_audio(MINENANO_SOUND_PLACE);
        }
        game->held_swing = 1.0f;
        return;
    }
}

/* Fired arrows: light ballistics with a per-substep collision test, so a fast
   arrow cannot tunnel through a wall or a body. A solid cell of any shape
   stops it; a mob's own box takes the hit; either way the arrow is spent and
   drops back as an item, which is what keeps a quiver finite. An egg stops on
   the same terrain but never drops: its payload is the hatch above. */
static void arrows_update(Game *game, float dt) {
    if (!(dt > 0.0f)) return;
    const MobObserver obs = game_mob_observer(game);
    for (int i = 0; i < ARROW_LIMIT; ++i) {
        ArrowEntity *a = &game->arrows[i];
        if (!a->alive) continue;
        a->age += dt;
        if (a->age >= ARROW_LIFETIME) {
            a->alive = 0;
            continue;
        }
        /* Fireballs fly straight and level: no drop, ever. */
        if (a->projectile != PROJECTILE_FIREBALL)
            a->vy -= 14.0f * dt;
        const float mx = a->vx * dt, my = a->vy * dt, mz = a->vz * dt;
        const float len = sqrtf(mx * mx + my * my + mz * mz);
        int steps = (int)(len / 0.25f) + 1;
        if (steps > 64) steps = 64;
        float px = a->x, py = a->y, pz = a->z;
        int hit = 0;
        for (int s = 0; s < steps; ++s) {
            const float t = (float)(s + 1) / (float)steps;
            const float nx = a->x + mx * t;
            const float ny = a->y + my * t;
            const float nz = a->z + mz * t;
            const int by = minenano_floorf(ny);
            if (by < 0 || by >= WORLD_HEIGHT) {
                hit = 2;
                break;
            }
            if (game_block_is_solid(game_block(game, minenano_floorf(nx), by,
                                               minenano_floorf(nz)))) {
                hit = 1;
                break;
            }
            if (a->hostile) {
                /* A skeleton's shot ends on the player: the same box the body
                   occupies, tested at the substep so it cannot tunnel. The
                   arrow is spent and never drops — a mob's shot is not the
                   player's ammunition. */
                const float bw = 0.35f, bh = 1.8f;
                const float lx = nx - game->x;
                const float ly = ny - (game->y - 1.0f);
                const float lz = nz - game->z;
                if (lx > -bw && lx < bw && lz > -bw && lz < bw &&
                    ly > -bh && ly < 0.3f) {
                    hit = 4;
                    break;
                }
            }
            if (!a->hostile && a->projectile != PROJECTILE_EGG &&
                a->projectile != PROJECTILE_SNOWBALL &&
                a->projectile != PROJECTILE_FIREBALL &&
                mobs_damage_at(&game->mobs, nx, ny, nz, 0.35f, 4, &obs) > 0) {
                /* The struck body cries through its own voice (observer). */
                hit = 3;
                break;
            }
            /* A turned fireball hunts flesh again: deflected shots come home
               to roost, and a ghast meeting its own burst dies of it. */
            if (!a->hostile && a->projectile == PROJECTILE_FIREBALL &&
                mobs_damage_at(&game->mobs, nx, ny, nz, 1.0f, 1000, &obs) >
                    0) {
                hit = 3;
                break;
            }
            /* Snowballs feel their way to flesh without wounding it: a hit
               on a mob ends the flight here, and the impact below shoves. */
            if (!a->hostile && a->projectile == PROJECTILE_SNOWBALL &&
                mobs_nudge_at(&game->mobs, nx, ny, nz, 0.35f, 0.0f) > 0) {
                hit = 3;
                break;
            }
            /* Arrows turn bursts: a player's shaft meeting a ghast fireball
               sends it home. The arrow is spent with no refund (hit 5). */
            if (!a->hostile && a->projectile == PROJECTILE_ARROW) {
                const float vlen =
                    sqrtf(a->vx * a->vx + a->vy * a->vy + a->vz * a->vz);
                if (vlen > 0.001f &&
                    deflect_fireball_at(game, nx, ny, nz, a->vx / vlen,
                                        a->vy / vlen, a->vz / vlen)) {
                    hit = 5;
                    break;
                }
            }
            px = nx;
            py = ny;
            pz = nz;
        }
        a->x = px;
        a->y = py;
        a->z = pz;
        if (hit) {
            a->alive = 0;
            if (a->projectile == PROJECTILE_FIREBALL) {
                /* Burst: tear the terrain, hurt the player in radius, sing.
                   Mob flesh is spared (no shooter to exclude from its own
                   blast); terrain and the player are the payload. */
                game_mob_explode(game, px, py, pz, MOB_GHAST_BLAST_RADIUS);
                {
                    const float pdx = px - game->x;
                    const float pdy = py - (game->y - 1.0f);
                    const float pdz = pz - game->z;
                    const float pd = sqrtf(pdx * pdx + pdy * pdy + pdz * pdz);
                    const float blast = MOB_GHAST_BLAST_RADIUS + 1.5f;
                    if (pd < blast)
                        game_damage_from_mob_at(
                            game, (int)(6.0f * (1.0f - pd / blast)) + 1, px,
                            pz);
                }
                game_audio_at(game, MINENANO_SOUND_EXPLODE, px, py, pz);
            } else if (a->projectile == PROJECTILE_EGG) {
                /* Never drops back: the egg's whole payload is the chance of
                   a chick where it came to rest. */
                egg_hatch(game, px, py, pz);
            } else if (a->projectile == PROJECTILE_SNOWBALL) {
                /* Snow wounds nothing but shoves flesh: the era's snow fight.
                   Never drops back, like the egg. */
                (void)mobs_nudge_at(&game->mobs, px, py, pz, 0.6f, 0.45f);
            } else if (hit == 4) {
                game_damage_from_mob_at(game, 3, px, pz);
            } else if (!a->hostile && hit != 2 && hit != 5) {
                /* A skeleton's spent shaft stays on the ground where it fell:
                   a mob's ammunition is not the player's quiver top-up. */
                (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_ARROW, 1, px,
                                      py, pz);
            }
        }
    }
}

/* Progressive mining, placement, hotbar cycling and the first-person swing. */
static void game_update_actions(Game *game, uint32_t held, uint32_t pressed,
                                float dt) {
    /* Progressive mining: hold to accumulate hardness-based progress. An
       instant block still uses the short auto-repeat so soft plants feel
       snappy without deleting a whole tree in one held press. */
    const uint32_t action_bits = held | pressed;
    /* Jump steps off a hull: the riding pose belongs to the vehicle. */
    if ((pressed & INPUT_JUMP) && game->riding) vehicle_alight(game);
    /* A swing hits a mob before it works a block, exactly as the click does:
       the closest live mob in front within reach takes the hit, and a miss
       falls through to mining below. Swords add their tier; creative one-shots
       everything, matching one-hit block breaking. */
    if (pressed & INPUT_BREAK) {
        /* Era melee damage by hand and sword tier: a fist hits for 2, wood
           and gold for 5, stone for 7, iron for 9 and diamond for 11. */
        int damage = 2;
        if (game->game_mode == GAME_MODE_CREATIVE) damage = 1000;
        else if (game->tool_kind == TOOL_SWORD) {
            static const int sword_damage[PICKAXE_TIER_COUNT] = {
                0, 5, 7, 9, 11, 5};
            damage = (game->pickaxe_tier < PICKAXE_TIER_COUNT)
                         ? sword_damage[game->pickaxe_tier]
                         : 5;
        }
        const MobObserver attack_obs = game_mob_observer(game);
        if (mobs_player_attack(&game->mobs, game->x, game->y - 1.0f, game->z,
                               game->yaw, 4.0f, damage, &attack_obs) > 0) {
            /* The cry comes from the struck body's own voice. */
            wear_tool(game);
        }
        /* A swing that found no mob still meets a ghast's burst: melee
           deflection never blocks the mining below. A hull breaks back
           into items the same way. */
        deflect_fireballs_melee(game);
        break_vehicle_swing(game);
    }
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
            game->dig_tick_step = 0;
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
                game->dig_tick_step = 0;
            }
            const float seconds = game_mining_seconds(game, target_block);
            if (seconds == 0.0f) {
                if (game->break_cooldown <= 0.0f) {
                    break_target(game);
                    game->break_cooldown = BREAK_REPEAT;
                    game->mining_progress = 0.0f;
                    game->mining_x = game->mining_y = game->mining_z = -1;
                    game->mining_block = BLOCK_AIR;
                    game->dig_tick_step = 0;
                }
            } else if (seconds > 0.0f) {
                game->mining_progress += dt / seconds;
                /* One flake per interval from the targeted cell, so the block
                   is visibly being worked before the crack overlay is dense.
                   Every fourth flake also plays the material's dig sound at
                   the cell: holding mine on hardness is audible the way the
                   era's repeated punch was, not just visible. */
                game->mining_particle_timer -= dt;
                if (game->mining_particle_timer <= 0.0f) {
                    emit_break_particles(game, target_block, game->target_x,
                                         game->target_y, game->target_z, 1);
                    game->mining_particle_timer = MINING_PARTICLE_INTERVAL;
                    game->dig_tick_step++;
                    if (game->dig_tick_step >= 4) {
                        game->dig_tick_step = 0;
                        game_audio_at(game,
                                      material_break_sound(target_block),
                                      (float)game->target_x + 0.5f,
                                      (float)game->target_y + 0.5f,
                                      (float)game->target_z + 0.5f);
                    }
                }
                if (game->mining_progress >= 1.0f) {
                    break_target(game);
                    game->mining_progress = 0.0f;
                    game->mining_x = game->mining_y = game->mining_z = -1;
                    game->mining_block = BLOCK_AIR;
                    game->dig_tick_step = 0;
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
        game->dig_tick_step = 0;
    }
    if ((action_bits & INPUT_PLACE) && game->place_cooldown <= 0.0f) {
        /* Cake first: a targeted cake eats by the slice whatever the hand
           holds, the era's right-click — one bite per press, not per repeat.
           Dye second: dye in hand on a wool block recolors it instead of
           placing. */
        if ((pressed & INPUT_PLACE) && use_cake(game)) {
            game->held_swing = 1.0f;
            game->place_cooldown = PLACE_REPEAT;
        } else if ((pressed & INPUT_PLACE) &&
                   dye_wool_target(game, game_held_material(game))) {
            game->held_swing = 1.0f;
            game->place_cooldown = PLACE_REPEAT;
        } else if ((pressed & INPUT_PLACE) && shear_sheep(game)) {
            game->held_swing = 1.0f;
            game->place_cooldown = PLACE_REPEAT;
        } else if ((pressed & INPUT_PLACE) &&
                   use_bonemeal(game, game_held_material(game))) {
            game->held_swing = 1.0f;
            game->place_cooldown = PLACE_REPEAT;
        } else {
        /* A bow or a bucket in the hand owns this button: a material cannot
           place a block, so the press is the item's own use. */
        const uint8_t hand_item = game_held_material(game);
        if (hand_item == ITEM_BOW) {
            if (game_bow_fire(game)) {
                game->held_swing = 1.0f;
                game_audio(MINENANO_SOUND_SHOOT);
                game->place_cooldown = PLACE_REPEAT * 3.0f;
            } else {
                if (pressed & INPUT_PLACE) game_notify(game, STATUS_NO_ARROWS);
                game->place_cooldown = PLACE_REPEAT;
            }
        } else if (hand_item == ITEM_EGG) {
            if (game_egg_throw(game)) {
                game->held_swing = 1.0f;
                game_audio(MINENANO_SOUND_PLACE);
            } else {
                if (pressed & INPUT_PLACE)
                    game_notify(game, STATUS_CANNOT_THROW);
            }
            game->place_cooldown = PLACE_REPEAT * 3.0f;
        } else if (hand_item == ITEM_SNOWBALL) {
            if (game_snowball_throw(game)) {
                game->held_swing = 1.0f;
                game_audio(MINENANO_SOUND_PLACE);
            } else {
                if (pressed & INPUT_PLACE)
                    game_notify(game, STATUS_CANNOT_THROW);
            }
            game->place_cooldown = PLACE_REPEAT * 3.0f;
        } else if (hand_item == ITEM_MILK_BUCKET) {
            if (game_drink(game, ITEM_MILK_BUCKET, MILK_HEAL)) {
                game->held_swing = 1.0f;   /* game_drink plays DRINK */
            }
            game->place_cooldown = PLACE_REPEAT;
        } else if (hand_item == ITEM_BUCKET ||
                   hand_item == ITEM_WATER_BUCKET ||
                   hand_item == ITEM_LAVA_BUCKET) {
            use_bucket(game);
            game->held_swing = 1.0f;
            game->place_cooldown = PLACE_REPEAT;
        } else if (hand_item == ITEM_FLINT_AND_STEEL) {
            if (use_flint(game)) {
                game->held_swing = 1.0f;
                game_audio(MINENANO_SOUND_PLACE);
            }
            game->place_cooldown = PLACE_REPEAT;
        } else if (hand_item == ITEM_MINECART || hand_item == ITEM_BOAT) {
            if (place_vehicle(game, hand_item)) {
                game->held_swing = 1.0f;
            }
            game->place_cooldown = PLACE_REPEAT;
        } else if (hand_item == ITEM_GOLD_INGOT) {
            /* A calm pigman in reach takes the ingot; otherwise the ingot
               falls through to placement like any unplaceable in hand. */
            if (trade_with_pigman(game)) {
                game->held_swing = 1.0f;
                game_audio(MINENANO_SOUND_PICKUP);
            } else {
                const InteractResult placed = place_target(game);
                if (placed != INTERACT_OK && (pressed & INPUT_PLACE))
                    game_notify(game, placement_status(placed));
                if (placed == INTERACT_OK) {
                    game->hint_bits |= (uint8_t)(1u << HINT_PLACE);
                    game_audio(MINENANO_SOUND_PLACE);
                }
            }
            game->place_cooldown = PLACE_REPEAT;
        } else {
            const InteractResult placed = place_target(game);
            /* Announce a refusal once per press: the held button repeats every
               0.22 s and must not repeat the same sentence on the panel. */
            if (placed != INTERACT_OK && (pressed & INPUT_PLACE))
                game_notify(game, placement_status(placed));
            if (placed == INTERACT_OK) {
                game->hint_bits |= (uint8_t)(1u << HINT_PLACE);
                game_audio(MINENANO_SOUND_PLACE);
            }
            game->place_cooldown = PLACE_REPEAT;
        }
        } /* end target-first cake/dye dispatch */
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
        /* The mark is an index, never a held stack, so nothing is lost here —
           but a stale one must not survive into the next opening. */
        game->inv_source = INV_SOURCE_NONE;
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
        game->inv_source = INV_SOURCE_NONE;
        game->nav_repeat_timer = -1.0f;
        return 1;
    }
    if (game->inventory_tab == INVENTORY_TAB_CRAFT) {
        /* Categorized, result-oriented browser: LEFT/RIGHT change category,
           UP/DOWN the item, L+LEFT/RIGHT the variant, A crafts. Every recipe
           is listed from the start; only availability changes. */
        craft_browser_input(game, nav_pressed, pressed);
        return 1;
    }
    if (game->inventory_tab == INVENTORY_TAB_CATALOG) {
        /* The read-only library. Movement is linear over the whole catalog —
           blocks in placement order, then materials — because a catalog that
           hides what you do not own is a catalog you cannot consult. Browsing
           never touches the hand; stepping the focus with L+arrows steps all
           nine shortcuts raw and re-derives it. */
        if (nav_pressed & INPUT_FORWARD)
            catalog_move(game, -8);
        else if (nav_pressed & INPUT_BACK)
            catalog_move(game, 8);
        else if (nav_pressed & INPUT_STRAFE_LEFT)
            catalog_move(game, -1);
        else if (nav_pressed & INPUT_STRAFE_RIGHT)
            catalog_move(game, 1);
        else if (nav_pressed & INPUT_HOTBAR_PREV) {
            game->hotbar_index = (uint8_t)((game->hotbar_index + 8) % 9);
            game_sync_hand(game);
        } else if (nav_pressed & INPUT_HOTBAR_NEXT) {
            game->hotbar_index = (uint8_t)((game->hotbar_index + 1) % 9);
            game_sync_hand(game);
        }
        if (pressed & (INPUT_MENU_CONFIRM | INPUT_PLACE | INPUT_BREAK)) {
            /* Consultation only: no press here may move, drop or pin
               anything, so the pane says so instead of looking broken. */
            game_notify(game, STATUS_READ_ONLY);
        }
        return 1;
    }
    /* --- INVENTORY pane: the player's real state ------------------------- */
    inventory_sync_mark(game);
    /* D-pad walks the 9x4 pool. L-held arrows arrive as HOTBAR bits (they
       are suppressed as strafe while L is down) and step the focus across
       all nine shortcuts — empties included, because planting a binding
       with R needs to reach an empty well — re-deriving the hand on every
       step, so focusing a tool here holds the tool exactly as out in the
       world. (World cycling instead skips dead wells; see the cycler.) */
    if (nav_pressed & INPUT_HOTBAR_PREV) {
        game->hotbar_index = (uint8_t)((game->hotbar_index + 8) % 9);
        game_sync_hand(game);
    } else if (nav_pressed & INPUT_HOTBAR_NEXT) {
        game->hotbar_index = (uint8_t)((game->hotbar_index + 1) % 9);
        game_sync_hand(game);
    } else if (nav_pressed & INPUT_FORWARD) {
        inventory_cursor_move(game, -9);
    } else if (nav_pressed & INPUT_BACK) {
        inventory_cursor_move(game, 9);
    } else if (nav_pressed & INPUT_STRAFE_LEFT) {
        inventory_cursor_move(game, -1);
    } else if (nav_pressed & INPUT_STRAFE_RIGHT) {
        inventory_cursor_move(game, 1);
    }
    /* L+X splits half of the mark into the pointed slot. It is checked before
       A because a chorded press raises both and the player asked for half. */
    if (pressed & INPUT_PLACE) {
        (void)game_inv_split(game, game->inv_cursor);
        return 1;
    }
    if (pressed & INPUT_BREAK) {
        (void)game_inv_equip(game, game->inv_cursor);
        return 1;
    }
    if (pressed & INPUT_TOGGLE_INVERT) {
        (void)game_inv_use(game, game->inv_cursor);
        return 1;
    }
    if (pressed & INPUT_MENU_CONFIRM) {
        /* L+A is the throw-away, exactly as it was on the old panes. */
        if (game->modifier_held)
            (void)game_inv_drop(game, game->inv_cursor);
        else
            (void)game_inv_mark(game, game->inv_cursor);
        return 1;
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
            game_mark_persistent_change(game);
            game_sync_hand(game);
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
    craft_browser_input(game, nav_pressed, pressed);
    return 1;
}

/* Crop growth: a few deterministic attempts per deferred batch around the
   player, the random-tick model at 240x240 scale. Each attempt scans one
   column top-down for the first non-air cell; when that cell is a crop, it
   either grows (farmland below) or pops off into seeds (soil gone). Crops
   need light 9 and up like the era's; hydrated soil (water within four)
   rolls twice, roughly doubling the pace. Six columns per batch is bounded
   like the torch-smoke scan and far cheaper than a frame of rays, so
   farmland never costs the frame budget. */
static void farm_tick(Game *game) {
    if (!game || !game->world) return;
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    const uint32_t frame = (uint32_t)(game->anim_time * 20.0f);
    for (int k = 0; k < 6; ++k) {
        uint32_t h = game->seed ^ (uint32_t)(k * 2654435761u) ^
                     (frame * 97u) ^ game->changed_blocks;
        h ^= h >> 15;
        h *= 0x85ebca6bu;
        h ^= h >> 13;
        const int x = px - 24 + (int)(h % 49u);
        const int z = pz - 24 + (int)((h >> 8) % 49u);
        for (int y = WORLD_HEIGHT - 1; y >= 0; --y) {
            const uint8_t id = game_block(game, x, y, z);
            if (id == BLOCK_AIR) continue;
            if (id != BLOCK_CROPS) break;
            if (y == 0 || game_block(game, x, y - 1, z) != BLOCK_FARMLAND) {
                /* Trampled or orphaned: the crop pops and drops its seeds. */
                uint8_t wheat = 0, seeds = 0;
                uint8_t meta = 0;
                if (world_get_meta(game->world, x, y, z, &meta) !=
                    WORLD_ACCESS_OK)
                    meta = 0;
                farm_drops(meta, h >> 16, &wheat, &seeds);
                (void)game_set_block(game, x, y, z, BLOCK_AIR);
                (void)game_set_meta(game, x, y, z, 0);
                if (game->game_mode == GAME_MODE_SURVIVAL && seeds > 0)
                    (void)game_spawn_item(game, RECIPE_MATERIAL, ITEM_SEEDS,
                                          seeds, (float)x + 0.5f,
                                          (float)y + 0.5f, (float)z + 0.5f);
                game->changed_blocks++;
                game_mark_persistent_change(game);
            } else {
                uint8_t meta = 0;
                if (world_get_meta(game->world, x, y, z, &meta) !=
                    WORLD_ACCESS_OK)
                    break;
                /* No growth in the dark: the era wants light 9 and up. With
                   the LIGHTING option off there is no volume to read, and a
                   render setting must not freeze the field: count it lit. */
                uint8_t lamp = 0xF0u;
                if (world_lighting_enabled(game->world) &&
                    world_get_light(game->world, x, y, z, &lamp) !=
                        WORLD_ACCESS_OK)
                    break;
                const int sky = (lamp >> 4) & 15;
                const int blk = lamp & 15;
                if ((sky > blk ? sky : blk) < 9) break;
                /* Hydrated soil rolls twice: water within four cells, same
                   level or one below, like the era's damp field. */
                int wet = 0;
                for (int dz = -4; dz <= 4 && !wet; ++dz) {
                    for (int dx = -4; dx <= 4 && !wet; ++dx) {
                        for (int dy = -1; dy <= 0 && !wet; ++dy) {
                            const uint8_t n =
                                game_block(game, x + dx, y - 1 + dy, z + dz);
                            if (n == BLOCK_WATER ||
                                n == BLOCK_FLOWING_WATER)
                                wet = 1;
                        }
                    }
                }
                uint8_t grown = farm_grow(meta, h >> 16);
                if (wet) grown = farm_grow(grown, (h >> 16) ^ 0x5bd1e995u);
                if (grown != farm_stage(meta)) {
                    (void)game_set_meta(game, x, y, z, grown);
                    game->changed_blocks++;
                    game_mark_persistent_change(game);
                }
            }
            break;
        }
    }
}


/* Using a bed: the spawn point moves there and, at night, the player sleeps
   through to sunrise and wakes a little healed. During the day the bed still
   sets the spawn, which is the only answer a press deserves on a 240x240
   panel. As in the era, a hostile within 8 blocks (5 up or down) refuses the
   sleep: skipping the night must not be an escape from a zombie at the door.
   One function so every branch agrees about the spawn coordinates. */
static void use_bed(Game *game, int x, int y, int z) {
    game->bed_x = (int16_t)x;
    game->bed_y = (int16_t)y;
    game->bed_z = (int16_t)z;
    game->has_bed_spawn = 1;
    /* The era's "bed is obstructed": sleeping needs the two cells above the
       bed free of anything solid (a roof an inch above the pillow refuses). */
    const int obstructed = game_block_is_solid(game_block(game, x, y + 1, z)) ||
                           game_block_is_solid(game_block(game, x, y + 2, z));
    if (game_is_night(game) && obstructed) {
        game_notify(game, STATUS_BED_OBSTRUCTED);
    } else if (game_is_night(game) &&
        mobs_hostile_near(&game->mobs, game->x, game->y - 1.0f, game->z,
                          BED_MONSTER_RADIUS, BED_MONSTER_HEIGHT)) {
        game_notify(game, STATUS_MONSTERS_NEARBY);
    } else if (game_is_night(game)) {
        game->day_phase = 0.25f;   /* sunrise */
        if (game->health + BED_SLEEP_HEAL > MAX_PLAYER_HEALTH)
            game->health = MAX_PLAYER_HEALTH;
        else
            game->health = (uint8_t)(game->health + BED_SLEEP_HEAL);
        game_notify(game, STATUS_SLEEPING);
    } else {
        game_notify(game, STATUS_BED_SET);
    }
    game_mark_persistent_change(game);
}

/* The first-60s hint tour. It reuses the toast bar the HUD already paints:
   when that bar is free it raises the next hint whose verb the player has not
   performed, then waits HINT_GAP_SECONDS. A panel owns the frame and a real
   toast owns the bar, so a refusal message always wins over a hint. */
static const uint8_t hint_statuses[HINT_COUNT] = {
    STATUS_HINT_MINE, STATUS_HINT_PLACE, STATUS_HINT_CRAFT, STATUS_HINT_JUMP
};

static void game_update_hints(Game *game, float dt) {
    if (!game || game->hint_index >= HINT_COUNT) return;
    if (game->hints_elapsed >= HINT_WINDOW_SECONDS) {
        game->hint_index = HINT_COUNT;
        return;
    }
    game->hints_elapsed += dt;
    if (game->hints_elapsed >= HINT_WINDOW_SECONDS) {
        game->hint_index = HINT_COUNT;
        return;
    }
    if (game->inventory_open || game->chest_open || game->crafting_open ||
        game->furnace_open || game->dispenser_open)
        return;
    if (game->status_timer > 0.0f) return;
    game->hint_timer -= dt;
    if (game->hint_timer > 0.0f) return;
    /* Skip every verb already performed: the tour lists what is still
       unknown, it does not read a fixed script. */
    while (game->hint_index < HINT_COUNT &&
           (game->hint_bits & (uint8_t)(1u << game->hint_index)))
        ++game->hint_index;
    if (game->hint_index >= HINT_COUNT) return;
    game_notify_for(game, hint_statuses[game->hint_index], HINT_SHOW_SECONDS);
    ++game->hint_index;
    game->hint_timer = HINT_GAP_SECONDS;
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
        /* Held D-pad repeats like the pause menu, so the letter picker and
           the world list do not need one tap per step. */
        main_menu_update(game, pressed |
                         navigation_repeat(game, held, pressed, dt));
        return;
    }

    if (pressed & INPUT_MENU) {
        game->inventory_open = 0;
        game->inv_source = INV_SOURCE_NONE;
        game->furnace_open = 0;
        chest_close(game);
        dispenser_close(game);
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
        farm_tick(game);
        /* Grass creep, fluids, fire and redstone live in world_sim.c: the
           world's own slow rules, split out of this file. */
        world_sim_tick(game);
        autosave_update(game, dt * 3.0f);
        /* Debris only ages during play: pause and inventory frames already
           returned above, matching the item-entity behavior. */
        break_particles_update(game, dt * 3.0f);
    }
    game->tick_div = (uint8_t)((game->tick_div + 1) % 3);
    survival_tick(game, dt);
    item_entities_update(game, dt);
    arrows_update(game, dt);
    tnt_tick(game, dt);
    falling_update(game, dt);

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
    /* Background ambience on the same play-frames-only rule. */
    game_update_ambience(game, dt);
    /* First-60s hints, on the ordinary toast bar (see game_update_hints). */
    game_update_hints(game, dt);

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

    if (game_update_chest_input(game, held, pressed, dt)) return;
    if (game_update_inventory_input(game, held, pressed, dt)) return;
    if (game_update_furnace_input(game, held, pressed, dt)) return;
    if (game_update_dispenser_input(game, held, pressed, dt)) return;
    if (game_update_crafting_input(game, held, pressed, dt)) return;
    if (pressed & INPUT_INVENTORY) {
        inventory_open_at(game, INVENTORY_TAB_INVENTORY);
        return;
    }
    if (pressed & INPUT_CRAFT) {
        int hx, hy, hz, lx, ly, lz;
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            game_block(game, hx, hy, hz) == BLOCK_BED) {
            use_bed(game, hx, hy, hz);
            return;
        }
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            game_block(game, hx, hy, hz) == BLOCK_CHEST) {
            chest_open_target(game);
            return;
        }
        /* Lever and button: Select flips the powered bit the wire sweep
           reads, which is the whole player-facing surface of the circuit. */
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            (game_block(game, hx, hy, hz) == BLOCK_LEVER ||
             game_block(game, hx, hy, hz) == BLOCK_STONE_BUTTON)) {            uint8_t meta = 0;
            if (game->world &&
                world_get_meta(game->world, hx, hy, hz, &meta) ==
                    WORLD_ACCESS_OK) {
                (void)game_set_meta(game, hx, hy, hz, (uint8_t)(meta ^ 0x1u));
                game->changed_blocks++;
                game_mark_persistent_change(game);
                game_notify(game, STATUS_SWITCHED);
            }
            return;
        }
        /* Repeater: Select cycles the click setting 1-4 batches (meta bits
           0-1), the era's right-click. The countdown clears so the new
           delay re-arms on the next sweep. */
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            (game_block(game, hx, hy, hz) == BLOCK_REDSTONE_REPEATER_ON ||
             game_block(game, hx, hy, hz) == BLOCK_REDSTONE_REPEATER_OFF)) {
            uint8_t meta = 0;
            if (game->world &&
                world_get_meta(game->world, hx, hy, hz, &meta) ==
                    WORLD_ACCESS_OK) {
                const uint8_t setting = (uint8_t)(((meta & 0x3u) + 1u) & 0x3u);
                (void)game_set_meta(game, hx, hy, hz, setting);
                game->changed_blocks++;
                game_mark_persistent_change(game);
                game_notify(game, STATUS_SWITCHED);
            }
            return;
        }
        /* Wooden doors swing by hand: Select flips the OPEN bit on both
           halves (collision follows through shapes.c). Iron doors ignore
           the hand, exactly as the era did — wire them instead. */
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            shape_kind(game_block(game, hx, hy, hz)) == SHAPE_KIND_DOOR) {
            int dlx = hx, dly = hy, dlz = hz;
            const uint8_t door =
                door_lower_at(game, hx, hy, hz, &dlx, &dly, &dlz);
            if (door == BLOCK_WOOD_DOOR) {
                uint8_t meta = 0;
                if (game->world &&
                    world_get_meta(game->world, dlx, dly, dlz, &meta) ==
                        WORLD_ACCESS_OK) {
                    door_set_open(game, dlx, dly, dlz,
                                  !(meta & SHAPE_META_DOOR_OPEN));
                    game_audio_at(game, MINENANO_SOUND_DOOR,
                                  (float)dlx + 0.5f, (float)dly + 0.5f,
                                  (float)dlz + 0.5f);
                    game_notify(game, STATUS_SWITCHED);
                }
            }
            return;
        }
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            game_block(game, hx, hy, hz) == BLOCK_CRAFTING_TABLE) {
            game->crafting_open = 1;
            game->hint_bits |= (uint8_t)(1u << HINT_CRAFT);
            craft_browser_reset(game);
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
        if (game_ray_target(game, &hx, &hy, &hz, &lx, &ly, &lz) &&
            game_block(game, hx, hy, hz) == BLOCK_DISPENSER) {
            dispenser_open_target(game);
            return;
        }
        /* A sighted hull boards on Select (or steps off when riding). */
        if (vehicle_use(game)) {
            game->held_swing = 1.0f;
            game->place_cooldown = PLACE_REPEAT;
            return;
        }
        /* Not at a table and not at a furnace: Select opens the inventory on
           the recipe pane for browsing. It never auto-crafts: the old 2x2
           quick-craft fired from a button whose job is opening screens, which
           meant one press could both summon and spend materials. The recipe
           browser stays table-gated for crafting; L+Y still opens the
           inventory on its current pane. */
        inventory_open_at(game, INVENTORY_TAB_CRAFT);
        craft_browser_reset(game);
        return;
    }

    /* Camera rotation */
    game_update_camera(game, held, dt);

    /* Water state detection (see game_update_water_state). */
    game_update_water_state(game);

    /* Movement, collision and the view-model bob (see game_update_movement). */
    game_update_movement(game, held, dt);

    /* Jump and Gravity */
    game_update_jump_gravity(game, held, pressed, dt);

    /* Mobs walk the settled terrain (player physics already ran this frame),
       so contact and support use this frame's pose on both sides. */
    game_update_mobs(game, dt);

    /* Portal transit charges while the body stands in portal rock. */
    game_update_portal(game, dt);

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
        /* Tools are pool items like everything else: the craft needs a free
           slot (or a free entity cell for the overflow), and re-making a
           tool you already own is allowed — the pool holds as many as fit,
           each with its own wear. */
        if (game_inv_room(game, RECIPE_TOOL, recipe->output_id) == 0 &&
            !item_entity_slot_free(game))
            return 0;
    } else if (recipe->output_kind == RECIPE_BLOCK) {
        if (recipe->output_id >= BLOCK_COUNT ||
            !game_block_is_placeable(recipe->output_id))
            return 0;
    } else if (recipe->output_kind == RECIPE_MATERIAL) {
        if (recipe->output_id >= ITEM_COUNT) return 0;
    } else return 0;

    /* Where the result goes. The pool is tried first; what does not fit falls
       into the world rather than into nowhere (docs/INVENTORY_CRAFT_UI.md
       §13), so a full inventory no longer blocks crafting — it just means the
       result lands at the player's feet. A refusal still consumes nothing:
       this runs before any ingredient is spent, and the only way to fail is
       a pool with no room AND an entity pool with no cell. */
    if (recipe->output_kind != RECIPE_TOOL &&
        recipe->output_count >
            game_inv_room(game, recipe->output_kind, recipe->output_id) &&
        !item_entity_slot_free(game))
        return 0;

    for (uint8_t i = 0; i < recipe->ingredient_count; ++i) {
        const RecipeIngredient *ingredient = &recipe->ingredients[i];
        unsigned amount = 0;
        if (ingredient->kind == RECIPE_BLOCK && ingredient->id < BLOCK_COUNT)
            amount = game_inv_count(game, RECIPE_BLOCK, ingredient->id);
        else if (ingredient->kind == RECIPE_MATERIAL && ingredient->id < ITEM_COUNT)
            amount = game_inv_count(game, RECIPE_MATERIAL, ingredient->id);
        if (amount < ingredient->count) return 0;
    }
    return 1;
}

int game_craft_recipe(Game *game, uint8_t recipe_id) {
    if (!game_can_craft_recipe(game, recipe_id)) return 0;
    const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[recipe_id];
    for (uint8_t i = 0; i < recipe->ingredient_count; ++i) {
        const RecipeIngredient *ingredient = &recipe->ingredients[i];
        /* Availability was proven above, so the full amount comes out. */
        (void)game_inv_remove(game, ingredient->kind, ingredient->id,
                              ingredient->count);
    }
    if (recipe->output_kind == RECIPE_TOOL) {
        /* A fresh tool lands in the pool at full durability — it never
           auto-equips over whatever is in hand. The overflow rule is the
           same as for blocks: a full pool drops it at the player's feet
           (full wear, so the pickup restores exactly what was made). */
        const unsigned stored =
            game_inv_add(game, RECIPE_TOOL, recipe->output_id,
                         recipe->output_count);
        if (stored > 0) {
            const float fx = sinf(game->yaw), fz = cosf(game->yaw);
            (void)game_spawn_item(game, RECIPE_TOOL, recipe->output_id,
                                   (uint8_t)stored,
                                   game->x + fx * 1.5f,
                                   game->y - PLAYER_EYE_HEIGHT + 1.2f,
                                   game->z + fz * 1.5f);
        }
        game_sync_hand(game);
    } else {
        const unsigned stored =
            game_inv_add(game, recipe->output_kind, recipe->output_id,
                         recipe->output_count);
        if (stored > 0) {
            /* Full inventory: the result drops at the player's feet instead of
               being destroyed. game_can_craft_recipe proved a free entity cell
               before spending anything, and nothing runs between here and the
               spawn, so the remainder cannot be lost. */
            const float fx = sinf(game->yaw), fz = cosf(game->yaw);
            (void)game_spawn_item(game, recipe->output_kind, recipe->output_id,
                                   (uint8_t)stored,
                                   game->x + fx * 1.5f,
                                   game->y - PLAYER_EYE_HEIGHT + 1.2f,
                                   game->z + fz * 1.5f);
        }
    }
    /* Ingredients just left the pool — the focused shortcut may have emptied. */
    game_sync_hand(game);
    game_audio(MINENANO_SOUND_CRAFT);
    game_mark_persistent_change(game);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Crafting browser: categories, variant groups and availability             */
/* ------------------------------------------------------------------------- */

/* Which tab a recipe belongs to. Derived from the output so the table stays
   the single source of truth and adding a recipe never means editing the UI. */
static int craft_recipe_category(const CraftRecipe *recipe) {
    if (recipe->output_kind == RECIPE_TOOL) {
        return TOOL_OUTPUT_KIND(recipe->output_id) == TOOL_SWORD
                   ? CRAFT_CAT_WEAPONS
                   : CRAFT_CAT_TOOLS;
    }
    if (recipe->output_kind == RECIPE_MATERIAL) return CRAFT_CAT_MATERIALS;
    switch (recipe->output_id) {
        case BLOCK_FURNACE:
        case BLOCK_CHEST:
        case BLOCK_CRAFTING_TABLE:
        case BLOCK_TORCH:
        case BLOCK_LEVER:
        case BLOCK_STONE_BUTTON:
        case BLOCK_WOOD_PRESSURE_PLATE:
        case BLOCK_STONE_PRESSURE_PLATE:
        case BLOCK_REDSTONE_TORCH_ON:
        case BLOCK_RAIL:
        case BLOCK_POWERED_RAIL:
        case BLOCK_DETECTOR_RAIL:
        case BLOCK_DISPENSER:
        case BLOCK_REDSTONE_REPEATER_OFF:
        case BLOCK_JACK_O_LANTERN:
        case BLOCK_TNT:
        case BLOCK_PISTON:
        case BLOCK_STICKY_PISTON:
        case BLOCK_JUKEBOX:
        case BLOCK_NOTE_BLOCK:
        case BLOCK_STANDING_SIGN:
        case BLOCK_LADDER:
        case BLOCK_IRON_DOOR:
        case BLOCK_TRAPDOOR:
            return CRAFT_CAT_UTILITY;
        default:
            return CRAFT_CAT_BUILDING;
    }
}

/* The family the variants belong to: a tool kind (all pickaxe tiers share
   one), an output block (the four slab materials share one) or an output
   material. The offsets keep the three id spaces apart. */
static int craft_recipe_group(const CraftRecipe *recipe) {
    if (recipe->output_kind == RECIPE_TOOL)
        return TOOL_OUTPUT_KIND(recipe->output_id);
    if (recipe->output_kind == RECIPE_MATERIAL) return 100 + recipe->output_id;
    return 200 + recipe->output_id;
}

static const char *craft_group_name_from_id(int group) {
    if (group < 100) return game_tool_name((uint8_t)group);
    if (group < 200) return game_item_name((uint8_t)(group - 100));
    return game_block_name((uint8_t)(group - 200));
}

/* Distinct group ids of a category, in table order (stable across calls). */
static int craft_category_groups(int category, int *out, int capacity) {
    int count = 0;
    for (int i = 0; i < MINENANO_CRAFT_RECIPE_COUNT; ++i) {
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[i];
        if (craft_recipe_category(recipe) != category) continue;
        const int group = craft_recipe_group(recipe);
        int seen = 0;
        for (int k = 0; k < count; ++k) {
            if (out[k] == group) {
                seen = 1;
                break;
            }
        }
        if (seen) continue;
        if (count >= capacity) break;
        out[count++] = group;
    }
    return count;
}

int game_craft_category_count(void) { return CRAFT_CAT_COUNT; }

const char *game_craft_category_name(int category) {
    static const char *const names[CRAFT_CAT_COUNT] = {
        "TOOLS", "WEAPONS", "BUILDING", "UTILITY", "MATERIALS"
    };
    return category >= 0 && category < CRAFT_CAT_COUNT ? names[category] : "";
}

int game_craft_category_group_count(int category) {
    int groups[MINENANO_CRAFT_RECIPE_COUNT];
    return craft_category_groups(category, groups, MINENANO_CRAFT_RECIPE_COUNT);
}

const char *game_craft_group_name(int category, int group_index) {
    int groups[MINENANO_CRAFT_RECIPE_COUNT];
    const int count =
        craft_category_groups(category, groups, MINENANO_CRAFT_RECIPE_COUNT);
    if (group_index < 0 || group_index >= count) return "";
    return craft_group_name_from_id(groups[group_index]);
}

int game_craft_group_variant_count(int category, int group_index) {
    int groups[MINENANO_CRAFT_RECIPE_COUNT];
    const int count =
        craft_category_groups(category, groups, MINENANO_CRAFT_RECIPE_COUNT);
    if (group_index < 0 || group_index >= count) return 0;
    const int group = groups[group_index];
    int variants = 0;
    for (int i = 0; i < MINENANO_CRAFT_RECIPE_COUNT; ++i) {
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[i];
        if (craft_recipe_category(recipe) == category &&
            craft_recipe_group(recipe) == group)
            ++variants;
    }
    return variants;
}

int game_craft_group_recipe(int category, int group_index, int variant) {
    int groups[MINENANO_CRAFT_RECIPE_COUNT];
    const int count =
        craft_category_groups(category, groups, MINENANO_CRAFT_RECIPE_COUNT);
    if (group_index < 0 || group_index >= count) return -1;
    const int group = groups[group_index];
    int v = 0;
    for (int i = 0; i < MINENANO_CRAFT_RECIPE_COUNT; ++i) {
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[i];
        if (craft_recipe_category(recipe) != category) continue;
        if (craft_recipe_group(recipe) != group) continue;
        if (v == variant) return i;
        ++v;
    }
    return -1;
}

const char *game_craft_variant_label(int category, int group_index, int variant) {
    const int index = game_craft_group_recipe(category, group_index, variant);
    if (index < 0) return "";
    const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[index];
    if (recipe->output_kind == RECIPE_TOOL) {
        if (TOOL_OUTPUT_KIND(recipe->output_id) == TOOL_SHEARS)
            return recipe->name;   /* shears have no tier */
        const char *tier = game_tier_name(TOOL_OUTPUT_TIER(recipe->output_id));
        return tier[0] ? tier : recipe->name;
    }
    /* A block or material variant is distinguished by its first ingredient,
       which is what changes between the slab/stair/block materials. */
    const RecipeIngredient *first = &recipe->ingredients[0];
    return first->kind == RECIPE_BLOCK ? game_block_name(first->id)
                                       : game_item_name(first->id);
}

/* Keeps the resolved recipe index in step with the cursor, so the shared
   draw/craft paths keep reading `crafting_selection`. */
static void craft_browser_sync(Game *game) {
    const int index = game_craft_group_recipe(game->craft_category,
                                              game->craft_group,
                                              game->craft_variant);
    game->crafting_selection = (uint8_t)(index < 0 ? 0 : index);
}

static void craft_browser_reset(Game *game) {
    game->craft_category = CRAFT_CAT_TOOLS;
    game->craft_group = 0;
    game->craft_variant = 0;
    craft_browser_sync(game);
}

/* Walks the browser and crafts on A. Shared by the inventory CRAFT pane and
   the contextual crafting-table screen. LEFT/RIGHT change category, UP/DOWN
   the item, L+LEFT/RIGHT the variant, A crafts (or refuses). */
static void craft_browser_input(Game *game, uint32_t nav_pressed,
                                uint32_t pressed) {
    const int categories = game_craft_category_count();
    if (nav_pressed & INPUT_STRAFE_LEFT) {
        do {
            game->craft_category =
                (uint8_t)((game->craft_category + categories - 1) % categories);
        } while (game_craft_category_group_count(game->craft_category) == 0);
        game->craft_group = 0;
        game->craft_variant = 0;
    } else if (nav_pressed & INPUT_STRAFE_RIGHT) {
        do {
            game->craft_category =
                (uint8_t)((game->craft_category + 1) % categories);
        } while (game_craft_category_group_count(game->craft_category) == 0);
        game->craft_group = 0;
        game->craft_variant = 0;
    }
    const int groups = game_craft_category_group_count(game->craft_category);
    if (groups > 0) {
        if (game->craft_group >= groups)
            game->craft_group = (uint8_t)(groups - 1);
        if (nav_pressed & INPUT_FORWARD) {
            game->craft_group = (uint8_t)((game->craft_group + groups - 1) % groups);
            game->craft_variant = 0;
        } else if (nav_pressed & INPUT_BACK) {
            game->craft_group = (uint8_t)((game->craft_group + 1) % groups);
            game->craft_variant = 0;
        }
        const int variants = game_craft_group_variant_count(
            game->craft_category, game->craft_group);
        if (variants > 0) {
            if (game->craft_variant >= variants)
                game->craft_variant = (uint8_t)(variants - 1);
            if (nav_pressed & INPUT_HOTBAR_PREV)
                game->craft_variant =
                    (uint8_t)((game->craft_variant + variants - 1) % variants);
            else if (nav_pressed & INPUT_HOTBAR_NEXT)
                game->craft_variant =
                    (uint8_t)((game->craft_variant + 1) % variants);
        }
        craft_browser_sync(game);
    }
    if (pressed & INPUT_MENU_CONFIRM)
        game_notify(game, game_craft_recipe(game, game->crafting_selection)
                             ? STATUS_CRAFTED
                             : STATUS_NEED_MATERIALS);
}
