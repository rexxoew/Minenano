/* Integrity of the recipe catalog: 105 enums, 105 table entries, 105 identities.
 *
 * The relation the phase asked to prove is
 *
 *     CRAFT_RECIPE_X -> index -> MINENANO_CRAFT_RECIPES[index] -> identity
 *
 * and it is proved in two layers, because only one of them can be independent.
 *
 * LAYER 1 — independent checks. These compare the table against something that
 * is not the table:
 *
 *   1. `docs/CRAFTING_RECIPES.md`, written before this phase, documents the
 *      first thirteen recipes with their patterns, ingredients and outputs. It
 *      is transcribed here letter for letter and compared cell by cell. This is
 *      the only artefact in the tree that says what a recipe is *supposed* to
 *      be, so it is the check that can actually find a swapped output.
 *   2. Tool recipes carry their identity in their name: "IRON AXE" must decode
 *      to TOOL_AXE at the iron tier, and its ingredient must be the iron-tier
 *      ingredient with the documented count for that kind. A swapped output or
 *      an ingredient from the neighbouring row fails here without the table
 *      being consulted for the expectation.
 *   3. A block recipe whose name carries " xN" must produce N.
 *   4. No duplicate names; no duplicate (output, ingredients) pair.
 *   5. Every output block must be placeable, or the recipe cannot be used.
 *
 * LAYER 2 — the snapshot. A hand-written row for all 105 entries, compared field
 * by field. This is not independent — it was written by reading the table — and
 * it is not claimed to be. Its job is the one the phase actually asked for:
 * **no recipe may change without this file changing too.** Any edit to the
 * catalog that is not mirrored here fails the build, which is what "nenhuma
 * receita antiga foi alterada sem intenção" means in practice.
 *
 * A row that fails Layer 2 but passes Layer 1 is a change that needs a decision,
 * not a bug: read the diff, decide, then update the snapshot deliberately.
 *
 * Run with no arguments. Usage: test_recipe_catalog
 */
#include "game.h"

#include <stdio.h>
#include <stdlib.h>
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

#define B(id, count) {RECIPE_BLOCK, (id), (count)}
#define M(id, count) {RECIPE_MATERIAL, (id), (count)}

/* ------------------------------------------------------------------------- */
/* Layer 2: the snapshot                                                     */
/* ------------------------------------------------------------------------- */

/* `enum_name` is the enum symbol as text, captured by EV() so the audit matrix
   can print the real name instead of a generated index. */
#define EV(value) value, #value

typedef struct {
    int enum_value;
    const char *enum_name;
    const char *name;
    uint8_t output_kind;
    uint8_t output_id;
    uint8_t output_count;
    uint8_t ingredient_count;
    RecipeIngredient ingredients[4];
    uint8_t pattern[9];
} Snapshot;

static const Snapshot SNAPSHOT[] = {
    {EV(CRAFT_RECIPE_FURNACE), "FURNACE", RECIPE_BLOCK, BLOCK_FURNACE, 1, 1,
     {B(BLOCK_COBBLESTONE, 8)}, {1,1,1, 1,0,1, 1,1,1}},
    {EV(CRAFT_RECIPE_CHEST), "CHEST", RECIPE_BLOCK, BLOCK_CHEST, 1, 1,
     {B(BLOCK_PLANKS, 8)}, {1,1,1, 1,0,1, 1,1,1}},
    {EV(CRAFT_RECIPE_TORCH), "TORCH x4", RECIPE_BLOCK, BLOCK_TORCH, 4, 2,
     {M(ITEM_COAL, 1), M(ITEM_STICK, 1)}, {0,0,0, 0,1,0, 0,2,0}},
    {EV(CRAFT_RECIPE_WOOD_STAIRS), "WOOD STAIRS x4", RECIPE_BLOCK,
     BLOCK_WOOD_STAIRS, 4, 1,
     {B(BLOCK_PLANKS, 6)}, {1,0,0, 1,1,0, 1,1,1}},
    {EV(CRAFT_RECIPE_COBBLE_STAIRS), "COBBLE STAIRS x4", RECIPE_BLOCK,
     BLOCK_COBBLESTONE_STAIRS, 4, 1,
     {B(BLOCK_COBBLESTONE, 6)}, {1,0,0, 1,1,0, 1,1,1}},
    {EV(CRAFT_RECIPE_FENCE), "FENCE x2", RECIPE_BLOCK, BLOCK_FENCE, 2, 1,
     {M(ITEM_STICK, 6)}, {0,0,0, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_LADDER), "LADDER x3", RECIPE_BLOCK, BLOCK_LADDER, 3, 1,
     {M(ITEM_STICK, 7)}, {1,0,1, 1,1,1, 1,0,1}},
    {EV(CRAFT_RECIPE_TRAPDOOR), "TRAPDOOR x2", RECIPE_BLOCK, BLOCK_TRAPDOOR, 2, 1,
     {B(BLOCK_PLANKS, 6)}, {1,1,1, 1,1,1, 0,0,0}},
    {EV(CRAFT_RECIPE_WOOD_DOOR), "WOOD DOOR x3", RECIPE_BLOCK, BLOCK_WOOD_DOOR, 3,
     1, {B(BLOCK_PLANKS, 6)}, {1,1,0, 1,1,0, 1,1,0}},
    {EV(CRAFT_RECIPE_WOOD_PICK), "WOOD PICKAXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD), 1, 2,
     {B(BLOCK_PLANKS, 3), M(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_STONE_PICK), "STONE PICKAXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_STONE), 1, 2,
     {B(BLOCK_COBBLESTONE, 3), M(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_IRON_PICK), "IRON PICKAXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_IRON), 1, 2,
     {M(ITEM_IRON_INGOT, 3), M(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_DIAMOND_PICK), "DIAMOND PICKAXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_DIAMOND), 1, 2,
     {M(ITEM_DIAMOND, 3), M(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_WOOD_AXE), "WOOD AXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_AXE, PICKAXE_WOOD), 1, 2,
     {B(BLOCK_PLANKS, 3), M(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_STONE_AXE), "STONE AXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_AXE, PICKAXE_STONE), 1, 2,
     {B(BLOCK_COBBLESTONE, 3), M(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_IRON_AXE), "IRON AXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_AXE, PICKAXE_IRON), 1, 2,
     {M(ITEM_IRON_INGOT, 3), M(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_DIAMOND_AXE), "DIAMOND AXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_AXE, PICKAXE_DIAMOND), 1, 2,
     {M(ITEM_DIAMOND, 3), M(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_WOOD_SHOVEL), "WOOD SHOVEL", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_WOOD), 1, 2,
     {B(BLOCK_PLANKS, 1), M(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_STONE_SHOVEL), "STONE SHOVEL", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_STONE), 1, 2,
     {B(BLOCK_COBBLESTONE, 1), M(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_IRON_SHOVEL), "IRON SHOVEL", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_IRON), 1, 2,
     {M(ITEM_IRON_INGOT, 1), M(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_DIAMOND_SHOVEL), "DIAMOND SHOVEL", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_DIAMOND), 1, 2,
     {M(ITEM_DIAMOND, 1), M(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_WOOD_SWORD), "WOOD SWORD", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SWORD, PICKAXE_WOOD), 1, 2,
     {B(BLOCK_PLANKS, 2), M(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {EV(CRAFT_RECIPE_STONE_SWORD), "STONE SWORD", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SWORD, PICKAXE_STONE), 1, 2,
     {B(BLOCK_COBBLESTONE, 2), M(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {EV(CRAFT_RECIPE_IRON_SWORD), "IRON SWORD", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SWORD, PICKAXE_IRON), 1, 2,
     {M(ITEM_IRON_INGOT, 2), M(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {EV(CRAFT_RECIPE_DIAMOND_SWORD), "DIAMOND SWORD", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SWORD, PICKAXE_DIAMOND), 1, 2,
     {M(ITEM_DIAMOND, 2), M(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {EV(CRAFT_RECIPE_SHEARS), "SHEARS", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SHEARS, TIER_SHEARS), 1, 1,
     {M(ITEM_IRON_INGOT, 2)}, {0,1,0, 1,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_IRON_BLOCK), "IRON BLOCK", RECIPE_BLOCK, BLOCK_IRON_BLOCK, 1,
     1, {M(ITEM_IRON_INGOT, 9)}, {1,1,1, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_GOLD_BLOCK), "GOLD BLOCK", RECIPE_BLOCK, BLOCK_GOLD_BLOCK, 1,
     1, {M(ITEM_GOLD_INGOT, 9)}, {1,1,1, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_DIAMOND_BLOCK), "DIAMOND BLOCK", RECIPE_BLOCK,
     BLOCK_DIAMOND_BLOCK, 1, 1,
     {M(ITEM_DIAMOND, 9)}, {1,1,1, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_LAPIS_BLOCK), "LAPIS BLOCK", RECIPE_BLOCK, BLOCK_LAPIS_BLOCK,
     1, 1, {M(ITEM_LAPIS_LAZULI, 9)}, {1,1,1, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_JUKEBOX), "JUKEBOX", RECIPE_BLOCK, BLOCK_JUKEBOX, 1, 2,
     {B(BLOCK_PLANKS, 8), M(ITEM_DIAMOND, 1)}, {1,1,1, 1,2,1, 1,1,1}},
    {EV(CRAFT_RECIPE_NOTE_BLOCK), "NOTE BLOCK", RECIPE_BLOCK, BLOCK_NOTE_BLOCK, 1,
     2, {B(BLOCK_PLANKS, 8), M(ITEM_REDSTONE_DUST, 1)},
     {1,1,1, 1,2,1, 1,1,1}},
    {EV(CRAFT_RECIPE_SANDSTONE), "SANDSTONE", RECIPE_BLOCK, BLOCK_SANDSTONE, 1, 1,
     {B(BLOCK_SAND, 4)}, {1,1,0, 1,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_WOOD_SLAB), "WOOD SLAB x6", RECIPE_BLOCK, BLOCK_SLAB, 6, 1,
     {B(BLOCK_PLANKS, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_COBBLE_SLAB), "COBBLE SLAB x6", RECIPE_BLOCK, BLOCK_SLAB, 6, 1,
     {B(BLOCK_COBBLESTONE, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_STONE_SLAB), "STONE SLAB x6", RECIPE_BLOCK, BLOCK_SLAB, 6, 1,
     {B(BLOCK_STONE, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_SANDSTONE_SLAB), "SANDSTONE SLAB x6", RECIPE_BLOCK,
     BLOCK_SLAB, 6, 1,
     {B(BLOCK_SANDSTONE, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_IRON_DOOR), "IRON DOOR x3", RECIPE_BLOCK, BLOCK_IRON_DOOR, 3,
     1, {M(ITEM_IRON_INGOT, 6)}, {1,1,0, 1,1,0, 1,1,0}},
    {EV(CRAFT_RECIPE_SIGN), "SIGN x3", RECIPE_BLOCK, BLOCK_STANDING_SIGN, 3, 2,
     {B(BLOCK_PLANKS, 6), M(ITEM_STICK, 1)}, {1,1,1, 1,1,1, 0,2,0}},
    {EV(CRAFT_RECIPE_LEVER), "LEVER", RECIPE_BLOCK, BLOCK_LEVER, 1, 2,
     {M(ITEM_STICK, 1), B(BLOCK_COBBLESTONE, 1)}, {0,0,0, 0,1,0, 0,2,0}},
    {EV(CRAFT_RECIPE_STONE_BUTTON), "STONE BUTTON", RECIPE_BLOCK,
     BLOCK_STONE_BUTTON, 1, 1,
     {B(BLOCK_STONE, 1)}, {0,0,0, 0,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_WOOD_PLATE), "WOOD PLATE", RECIPE_BLOCK,
     BLOCK_WOOD_PRESSURE_PLATE, 1, 1,
     {B(BLOCK_PLANKS, 2)}, {0,0,0, 1,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_STONE_PLATE), "STONE PLATE", RECIPE_BLOCK,
     BLOCK_STONE_PRESSURE_PLATE, 1, 1,
     {B(BLOCK_STONE, 2)}, {0,0,0, 1,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_REDSTONE_TORCH), "REDSTONE TORCH", RECIPE_BLOCK,
     BLOCK_REDSTONE_TORCH_ON, 1, 2,
     {M(ITEM_STICK, 1), M(ITEM_REDSTONE_DUST, 1)}, {0,1,0, 0,2,0, 0,0,0}},
    {EV(CRAFT_RECIPE_RAIL), "RAIL x16", RECIPE_BLOCK, BLOCK_RAIL, 16, 2,
     {M(ITEM_IRON_INGOT, 6), M(ITEM_STICK, 1)}, {1,1,1, 0,2,0, 1,1,1}},
    {EV(CRAFT_RECIPE_POWERED_RAIL), "POWERED RAIL x6", RECIPE_BLOCK,
     BLOCK_POWERED_RAIL, 6, 3,
     {M(ITEM_GOLD_INGOT, 6), M(ITEM_STICK, 1), M(ITEM_REDSTONE_DUST, 1)},
     {1,1,1, 0,2,0, 0,3,0}},
    {EV(CRAFT_RECIPE_PLANKS), "PLANKS x4", RECIPE_BLOCK, BLOCK_PLANKS, 4, 1,
     {B(BLOCK_WOOD, 1)}, {1,0,0, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_STICK), "STICK x4", RECIPE_MATERIAL, ITEM_STICK, 4, 1,
     {B(BLOCK_PLANKS, 2)}, {0,1,0, 0,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_CRAFTING_TABLE), "CRAFTING TABLE", RECIPE_BLOCK,
     BLOCK_CRAFTING_TABLE, 1, 1,
     {B(BLOCK_PLANKS, 4)}, {1,1,0, 1,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_BREAD), "BREAD", RECIPE_MATERIAL, ITEM_BREAD, 1, 1,
     {M(ITEM_WHEAT, 3)}, {0,0,0, 1,1,1, 0,0,0}},
    {EV(CRAFT_RECIPE_WOOD_HOE), "WOOD HOE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_HOE, PICKAXE_WOOD), 1, 2,
     {B(BLOCK_PLANKS, 2), M(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_STONE_HOE), "STONE HOE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_HOE, PICKAXE_STONE), 1, 2,
     {B(BLOCK_COBBLESTONE, 2), M(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_IRON_HOE), "IRON HOE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_HOE, PICKAXE_IRON), 1, 2,
     {M(ITEM_IRON_INGOT, 2), M(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_DIAMOND_HOE), "DIAMOND HOE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_HOE, PICKAXE_DIAMOND), 1, 2,
     {M(ITEM_DIAMOND, 2), M(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
    /* The survival expansion (bed, bucket, bow and arrows, armor) appended
       after the farming set, in the same append-only order as the enum and
       the table. */
    {EV(CRAFT_RECIPE_BED), "BED", RECIPE_BLOCK, BLOCK_BED, 1, 2,
     {B(BLOCK_WOOL, 3), B(BLOCK_PLANKS, 3)}, {0,0,0, 1,1,1, 2,2,2}},
    {EV(CRAFT_RECIPE_BUCKET), "BUCKET", RECIPE_MATERIAL, ITEM_BUCKET, 1, 1,
     {M(ITEM_IRON_INGOT, 3)}, {0,0,0, 1,0,1, 0,1,0}},
    {EV(CRAFT_RECIPE_BOW), "BOW", RECIPE_MATERIAL, ITEM_BOW, 1, 2,
     {M(ITEM_STICK, 3), M(ITEM_STRING, 3)}, {0,1,2, 1,0,2, 0,1,2}},
    {EV(CRAFT_RECIPE_ARROW), "ARROW x4", RECIPE_MATERIAL, ITEM_ARROW, 4, 3,
     {M(ITEM_FLINT, 1), M(ITEM_STICK, 1), M(ITEM_FEATHER, 1)},
     {0,1,0, 0,2,0, 0,3,0}},
    {EV(CRAFT_RECIPE_LEATHER_CHEST), "LEATHER CHEST", RECIPE_MATERIAL,
     ITEM_LEATHER_CHESTPLATE, 1, 1,
     {M(ITEM_LEATHER, 8)}, {1,0,1, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_IRON_CHEST), "IRON CHEST", RECIPE_MATERIAL,
     ITEM_IRON_CHESTPLATE, 1, 1,
     {M(ITEM_IRON_INGOT, 8)}, {1,0,1, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_DIAMOND_CHEST), "DIAMOND CHEST", RECIPE_MATERIAL,
     ITEM_DIAMOND_CHESTPLATE, 1, 1,
     {M(ITEM_DIAMOND, 8)}, {1,0,1, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_IRON_HELMET), "IRON HELMET", RECIPE_MATERIAL,
     ITEM_IRON_HELMET, 1, 1,
     {M(ITEM_IRON_INGOT, 5)}, {1,1,1, 1,0,1, 0,0,0}},
    {EV(CRAFT_RECIPE_IRON_LEGS), "IRON LEGS", RECIPE_MATERIAL,
     ITEM_IRON_LEGGINGS, 1, 1,
     {M(ITEM_IRON_INGOT, 7)}, {1,1,1, 1,0,1, 1,0,1}},
    {EV(CRAFT_RECIPE_IRON_BOOTS), "IRON BOOTS", RECIPE_MATERIAL,
     ITEM_IRON_BOOTS, 1, 1,
     {M(ITEM_IRON_INGOT, 4)}, {0,0,0, 1,0,1, 1,0,1}},
    /* Flint and steel, appended after the survival set in enum+table order. */
    {EV(CRAFT_RECIPE_FLINTSTEEL), "FLINT STEEL", RECIPE_MATERIAL,
     ITEM_FLINT_AND_STEEL, 1, 2,
     {M(ITEM_FLINT, 1), M(ITEM_IRON_INGOT, 1)}, {1,2,0, 0,0,0, 0,0,0}},
    /* Beta survival completion, in enum+table order: the leather and diamond
       armor pieces (iron was already complete), the redstone devices and the
       pumpkin light. */
    {EV(CRAFT_RECIPE_LEATHER_HELMET), "LEATHER HELMET", RECIPE_MATERIAL,
     ITEM_LEATHER_HELMET, 1, 1,
     {M(ITEM_LEATHER, 5)}, {1,1,1, 1,0,1, 0,0,0}},
    {EV(CRAFT_RECIPE_LEATHER_LEGS), "LEATHER LEGS", RECIPE_MATERIAL,
     ITEM_LEATHER_LEGGINGS, 1, 1,
     {M(ITEM_LEATHER, 7)}, {1,1,1, 1,0,1, 1,0,1}},
    {EV(CRAFT_RECIPE_LEATHER_BOOTS), "LEATHER BOOTS", RECIPE_MATERIAL,
     ITEM_LEATHER_BOOTS, 1, 1,
     {M(ITEM_LEATHER, 4)}, {0,0,0, 1,0,1, 1,0,1}},
    {EV(CRAFT_RECIPE_DIAMOND_HELMET), "DIAMOND HELMET", RECIPE_MATERIAL,
     ITEM_DIAMOND_HELMET, 1, 1,
     {M(ITEM_DIAMOND, 5)}, {1,1,1, 1,0,1, 0,0,0}},
    {EV(CRAFT_RECIPE_DIAMOND_LEGS), "DIAMOND LEGS", RECIPE_MATERIAL,
     ITEM_DIAMOND_LEGGINGS, 1, 1,
     {M(ITEM_DIAMOND, 7)}, {1,1,1, 1,0,1, 1,0,1}},
    {EV(CRAFT_RECIPE_DIAMOND_BOOTS), "DIAMOND BOOTS", RECIPE_MATERIAL,
     ITEM_DIAMOND_BOOTS, 1, 1,
     {M(ITEM_DIAMOND, 4)}, {0,0,0, 1,0,1, 1,0,1}},
    {EV(CRAFT_RECIPE_DISPENSER), "DISPENSER", RECIPE_BLOCK, BLOCK_DISPENSER,
     1, 3, {B(BLOCK_COBBLESTONE, 7), M(ITEM_BOW, 1), M(ITEM_REDSTONE_DUST, 1)},
     {1,1,1, 1,2,1, 1,3,1}},
    {EV(CRAFT_RECIPE_REPEATER), "REDSTONE REPEATER", RECIPE_BLOCK,
     BLOCK_REDSTONE_REPEATER_OFF, 1, 3,
     {B(BLOCK_STONE, 3), B(BLOCK_REDSTONE_TORCH_ON, 2),
      M(ITEM_REDSTONE_DUST, 1)},
     {0,0,0, 2,3,2, 1,1,1}},
    {EV(CRAFT_RECIPE_DETECTOR_RAIL), "DETECTOR RAIL x6", RECIPE_BLOCK,
     BLOCK_DETECTOR_RAIL, 6, 3,
     {M(ITEM_IRON_INGOT, 6), B(BLOCK_STONE_PRESSURE_PLATE, 1),
      M(ITEM_REDSTONE_DUST, 1)},
     {1,0,1, 1,2,1, 1,3,1}},
    {EV(CRAFT_RECIPE_JACK_O_LANTERN), "JACK O LANTERN", RECIPE_BLOCK,
     BLOCK_JACK_O_LANTERN, 1, 2,
     {B(BLOCK_PUMPKIN, 1), B(BLOCK_TORCH, 1)}, {0,1,0, 0,2,0, 0,0,0}},
    /* Gold armor closes the four Beta armor materials; TNT gives the once-inert
       block its era recipe and its fuse. In enum+table order. */
    {EV(CRAFT_RECIPE_GOLD_HELMET), "GOLD HELMET", RECIPE_MATERIAL,
     ITEM_GOLD_HELMET, 1, 1,
     {M(ITEM_GOLD_INGOT, 5)}, {1,1,1, 1,0,1, 0,0,0}},
    {EV(CRAFT_RECIPE_GOLD_CHEST), "GOLD CHEST", RECIPE_MATERIAL,
     ITEM_GOLD_CHESTPLATE, 1, 1,
     {M(ITEM_GOLD_INGOT, 8)}, {1,0,1, 1,1,1, 1,1,1}},
    {EV(CRAFT_RECIPE_GOLD_LEGS), "GOLD LEGS", RECIPE_MATERIAL,
     ITEM_GOLD_LEGGINGS, 1, 1,
     {M(ITEM_GOLD_INGOT, 7)}, {1,1,1, 1,0,1, 1,0,1}},
    {EV(CRAFT_RECIPE_GOLD_BOOTS), "GOLD BOOTS", RECIPE_MATERIAL,
     ITEM_GOLD_BOOTS, 1, 1,
     {M(ITEM_GOLD_INGOT, 4)}, {0,0,0, 1,0,1, 1,0,1}},
    {EV(CRAFT_RECIPE_TNT), "TNT", RECIPE_BLOCK, BLOCK_TNT, 1, 2,
     {M(ITEM_SULPHUR, 5), B(BLOCK_SAND, 4)}, {1,2,1, 2,1,2, 1,2,1}},
    /* Gold tools and the Beta food/material chain. In enum+table order. */
    {EV(CRAFT_RECIPE_GOLD_PICK), "GOLD PICKAXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_GOLD), 1, 2,
     {M(ITEM_GOLD_INGOT, 3), M(ITEM_STICK, 2)}, {1,1,1, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_GOLD_AXE), "GOLD AXE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_AXE, PICKAXE_GOLD), 1, 2,
     {M(ITEM_GOLD_INGOT, 3), M(ITEM_STICK, 2)}, {1,1,0, 1,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_GOLD_SHOVEL), "GOLD SHOVEL", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SHOVEL, PICKAXE_GOLD), 1, 2,
     {M(ITEM_GOLD_INGOT, 1), M(ITEM_STICK, 2)}, {0,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_GOLD_SWORD), "GOLD SWORD", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_SWORD, PICKAXE_GOLD), 1, 2,
     {M(ITEM_GOLD_INGOT, 2), M(ITEM_STICK, 1)}, {0,1,0, 0,1,0, 0,2,0}},
    {EV(CRAFT_RECIPE_GOLD_HOE), "GOLD HOE", RECIPE_TOOL,
     TOOL_OUTPUT(TOOL_HOE, PICKAXE_GOLD), 1, 2,
     {M(ITEM_GOLD_INGOT, 2), M(ITEM_STICK, 2)}, {1,1,0, 0,2,0, 0,2,0}},
    {EV(CRAFT_RECIPE_BRICK_BLOCK), "BRICK BLOCK", RECIPE_BLOCK, BLOCK_BRICKS,
     1, 1, {M(ITEM_BRICK, 4)}, {1,1,0, 1,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_SNOW_BLOCK), "SNOW BLOCK", RECIPE_BLOCK, BLOCK_SNOW_BLOCK,
     1, 1, {M(ITEM_SNOWBALL, 4)}, {1,1,0, 1,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_PAPER), "PAPER x3", RECIPE_MATERIAL, ITEM_PAPER, 3, 1,
     {B(BLOCK_SUGAR_CANE, 3)}, {1,1,1, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_SUGAR), "SUGAR", RECIPE_MATERIAL, ITEM_SUGAR, 1, 1,
     {B(BLOCK_SUGAR_CANE, 1)}, {1,0,0, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_BOOK), "BOOK", RECIPE_MATERIAL, ITEM_BOOK, 1, 2,
     {M(ITEM_PAPER, 3), M(ITEM_LEATHER, 1)}, {0,0,0, 1,1,1, 0,2,0}},
    {EV(CRAFT_RECIPE_BOWL), "BOWL", RECIPE_MATERIAL, ITEM_BOWL, 1, 1,
     {B(BLOCK_PLANKS, 3)}, {0,0,0, 1,0,1, 0,1,0}},
    {EV(CRAFT_RECIPE_STEW), "STEW", RECIPE_MATERIAL, ITEM_STEW, 1, 3,
     {M(ITEM_BOWL, 1), B(BLOCK_BROWN_MUSHROOM, 1),
      B(BLOCK_RED_MUSHROOM, 1)},
     {0,0,0, 1,2,3, 0,0,0}},
    {EV(CRAFT_RECIPE_CAKE), "CAKE", RECIPE_BLOCK, BLOCK_CAKE, 1, 4,
     {M(ITEM_MILK_BUCKET, 3), M(ITEM_SUGAR, 2), M(ITEM_EGG, 1),
      M(ITEM_WHEAT, 3)},
     {1,1,1, 2,3,2, 4,4,4}},
    {EV(CRAFT_RECIPE_GOLDEN_APPLE), "GOLDEN APPLE", RECIPE_MATERIAL,
     ITEM_GOLDEN_APPLE, 1, 2,
     {M(ITEM_APPLE, 1), B(BLOCK_GOLD_BLOCK, 8)},
     {2,2,2, 2,1,2, 2,2,2}},
    {EV(CRAFT_RECIPE_ROSE_RED), "ROSE RED", RECIPE_MATERIAL, ITEM_ROSE_RED, 1,
     1, {B(BLOCK_ROSE, 1)}, {0,1,0, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_DANDELION_YELLOW), "DANDELION YELLOW", RECIPE_MATERIAL,
     ITEM_DANDELION_YELLOW, 1, 1,
     {B(BLOCK_DANDELION, 1)}, {0,1,0, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_BONEMEAL), "BONEMEAL x3", RECIPE_MATERIAL, ITEM_BONEMEAL,
     3, 1, {M(ITEM_BONE, 1)}, {0,1,0, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_WOOL), "WOOL", RECIPE_BLOCK, BLOCK_WOOL, 1, 1,
     {M(ITEM_STRING, 4)}, {1,1,0, 1,1,0, 0,0,0}},
    {EV(CRAFT_RECIPE_BOOKSHELF), "BOOKSHELF", RECIPE_BLOCK, BLOCK_BOOKSHELF, 1,
     2, {B(BLOCK_PLANKS, 6), M(ITEM_BOOK, 3)}, {1,1,1, 2,2,2, 1,1,1}},
    {EV(CRAFT_RECIPE_BIRCH_PLANKS), "BIRCH PLANKS x4", RECIPE_BLOCK,
     BLOCK_PLANKS, 4, 1,
     {B(BLOCK_BIRCH_WOOD, 1)}, {1,0,0, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_SPRUCE_PLANKS), "SPRUCE PLANKS x4", RECIPE_BLOCK,
     BLOCK_PLANKS, 4, 1,
     {B(BLOCK_SPRUCE_WOOD, 1)}, {1,0,0, 0,0,0, 0,0,0}},
    {EV(CRAFT_RECIPE_PISTON), "PISTON", RECIPE_BLOCK, BLOCK_PISTON, 1, 4,
     {B(BLOCK_PLANKS, 3), B(BLOCK_COBBLESTONE, 4), M(ITEM_IRON_INGOT, 1),
      M(ITEM_REDSTONE_DUST, 1)},
     {1,1,1, 3,2,3, 3,4,3}},
    {EV(CRAFT_RECIPE_STICKY_PISTON), "STICKY PISTON", RECIPE_BLOCK,
     BLOCK_STICKY_PISTON, 1, 2,
     {B(BLOCK_PISTON, 1), M(ITEM_SLIMEBALL, 1)}, {1,0,0, 0,2,0, 0,0,0}},
    {EV(CRAFT_RECIPE_MINECART), "MINECART", RECIPE_MATERIAL, ITEM_MINECART, 1,
     1, {M(ITEM_IRON_INGOT, 5)}, {1,0,1, 1,1,1, 0,0,0}},
    {EV(CRAFT_RECIPE_BOAT), "BOAT", RECIPE_MATERIAL, ITEM_BOAT, 1, 1,
     {B(BLOCK_PLANKS, 5)}, {1,0,1, 1,1,1, 0,0,0}}
};
#define SNAPSHOT_COUNT ((int)(sizeof(SNAPSHOT) / sizeof(SNAPSHOT[0])))

/* ------------------------------------------------------------------------- */
/* Layer 1: the design document                                              */
/* ------------------------------------------------------------------------- */

/* docs/CRAFTING_RECIPES.md, transcribed. One letter per grid cell, top row
   first. '.' is empty; the letters are the document's own legend. */
typedef struct {
    const char *name;      /* the document's name for the recipe */
    const char *pattern;   /* 9 characters */
    uint8_t output_count;
} Documented;

static const Documented DOCUMENTED[] = {
    {"FURNACE", "CCC" "C.C" "CCC", 1},
    {"CHEST", "PPP" "P.P" "PPP", 1},
    {"TORCH", "..." ".K." ".S.", 4},
    {"WOOD STAIRS", "P.." "PP." "PPP", 4},
    {"COBBLE STAIRS", "C.." "CC." "CCC", 4},
    {"FENCE", "..." "SSS" "SSS", 2},
    {"LADDER", "S.S" "SSS" "S.S", 3},
    {"TRAPDOOR", "PPP" "PPP" "...", 2},
    {"WOOD DOOR", "PP." "PP." "PP.", 3},
    {"WOOD PICKAXE", "PPP" ".S." ".S.", 1},
    {"STONE PICKAXE", "CCC" ".S." ".S.", 1},
    {"IRON PICKAXE", "III" ".S." ".S.", 1},
    {"DIAMOND PICKAXE", "DDD" ".S." ".S.", 1},
};
#define DOCUMENTED_COUNT \
    ((int)(sizeof(DOCUMENTED) / sizeof(DOCUMENTED[0])))

/* The document's legend. A letter names the ingredient, not its position, so
   the comparison below is independent of the order the table stores them in. */
static uint8_t letter_id(char letter, uint8_t *kind) {
    switch (letter) {
    case 'P': *kind = RECIPE_BLOCK; return BLOCK_PLANKS;
    case 'C': *kind = RECIPE_BLOCK; return BLOCK_COBBLESTONE;
    case 'S': *kind = RECIPE_MATERIAL; return ITEM_STICK;
    case 'K': *kind = RECIPE_MATERIAL; return ITEM_COAL;
    case 'I': *kind = RECIPE_MATERIAL; return ITEM_IRON_INGOT;
    case 'D': *kind = RECIPE_MATERIAL; return ITEM_DIAMOND;
    default: *kind = 0xff; return 0xff;
    }
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */

static int same_ingredient(const RecipeIngredient *a,
                           const RecipeIngredient *b) {
    return a->kind == b->kind && a->id == b->id && a->count == b->count;
}

/* Display name for a non-placeable ingredient, for the matrix only. */
static const char *material_name(uint8_t id) {
    switch (id) {
    case ITEM_COAL: return "COAL";
    case ITEM_DIAMOND: return "DIAMOND";
    case ITEM_REDSTONE_DUST: return "REDSTONE";
    case ITEM_LAPIS_LAZULI: return "LAPIS";
    case ITEM_IRON_INGOT: return "IRON INGOT";
    case ITEM_GOLD_INGOT: return "GOLD INGOT";
    case ITEM_STICK: return "STICK";
    case ITEM_FLINT: return "FLINT";
    default: return "?";
    }
}

/* A recipe's ingredient multiset, order-insensitive, for the duplicate scan. */
static void ingredient_key(const CraftRecipe *recipe, char *out, size_t size) {
    RecipeIngredient sorted[4];
    const uint8_t n = recipe->ingredient_count;
    for (uint8_t i = 0; i < n; ++i) sorted[i] = recipe->ingredients[i];
    for (uint8_t i = 0; i + 1 < n; ++i)
        for (uint8_t j = 0; j + 1 < n - i; ++j)
            if (sorted[j].id > sorted[j + 1].id ||
                (sorted[j].id == sorted[j + 1].id &&
                 sorted[j].kind > sorted[j + 1].kind)) {
                const RecipeIngredient t = sorted[j];
                sorted[j] = sorted[j + 1];
                sorted[j + 1] = t;
            }
    int written = 0;
    out[0] = '\0';
    for (uint8_t i = 0; i < n; ++i)
        written += snprintf(out + written, size - (size_t)written, "%u:%u:%u;",
                            (unsigned)sorted[i].kind, (unsigned)sorted[i].id,
                            (unsigned)sorted[i].count);
}

/* The tier a tool's name claims, and the ingredient that tier is made of. */
static uint8_t name_tier(const char *name) {
    if (strncmp(name, "WOOD ", 5) == 0) return PICKAXE_WOOD;
    if (strncmp(name, "STONE ", 6) == 0) return PICKAXE_STONE;
    if (strncmp(name, "IRON ", 5) == 0) return PICKAXE_IRON;
    if (strncmp(name, "DIAMOND ", 8) == 0) return PICKAXE_DIAMOND;
    if (strncmp(name, "GOLD ", 5) == 0) return PICKAXE_GOLD;
    return PICKAXE_NONE;
}

static uint8_t name_kind(const char *name) {
    if (strstr(name, "PICKAXE") != NULL) return TOOL_PICKAXE;
    if (strstr(name, "AXE") != NULL) return TOOL_AXE;
    if (strstr(name, "SHOVEL") != NULL) return TOOL_SHOVEL;
    if (strstr(name, "SWORD") != NULL) return TOOL_SWORD;
    if (strstr(name, "HOE") != NULL) return TOOL_HOE;
    return TOOL_NONE;
}

/* The documented count for a tool kind: the head of the tool plus the sticks. */
static int tool_recipe_shape(uint8_t kind, unsigned *head, unsigned *sticks) {
    switch (kind) {
    case TOOL_PICKAXE: *head = 3; *sticks = 2; return 1;
    case TOOL_AXE: *head = 3; *sticks = 2; return 1;
    case TOOL_SHOVEL: *head = 1; *sticks = 2; return 1;
    case TOOL_SWORD: *head = 2; *sticks = 1; return 1;
    case TOOL_HOE: *head = 2; *sticks = 2; return 1;
    default: return 0;
    }
}

/* ------------------------------------------------------------------------- */

/* The audit matrix, printed from the same data the checks use, so the table in
   the report is a product of the executable proof and not a transcription of
   it. `--matrix` prints it and exits without running the checks. */
static void print_matrix(void) {
    (void)printf("| # | enum | idx | expected identity | real identity | "
                 "ingredients | output | result |\n");
    (void)printf("|---|---|---:|---|---|---|---|---|\n");
    for (int i = 0; i < MINENANO_CRAFT_RECIPE_COUNT; ++i) {
        const CraftRecipe *r = &MINENANO_CRAFT_RECIPES[i];
        const int in_snapshot = i < SNAPSHOT_COUNT;
        const Snapshot *s = in_snapshot ? &SNAPSHOT[i] : NULL;
        int ok = in_snapshot && s->enum_value == i &&
                 s->output_kind == r->output_kind && s->output_id == r->output_id &&
                 s->output_count == r->output_count &&
                 s->ingredient_count == r->ingredient_count &&
                 strcmp(s->name, r->name) == 0;
        for (int k = 0; ok && k < 4; ++k)
            if (!same_ingredient(&r->ingredients[k], &s->ingredients[k])) ok = 0;
        char ingredients[96];
        int w = 0;
        for (uint8_t k = 0; k < r->ingredient_count; ++k) {
            const RecipeIngredient *ing = &r->ingredients[k];
            w += snprintf(ingredients + w, sizeof(ingredients) - (size_t)w,
                          "%s%s x%u", k ? " + " : "",
                          ing->kind == RECIPE_BLOCK ? game_block_name(ing->id)
                                                    : material_name(ing->id),
                          (unsigned)ing->count);
        }
        char output[64];
        if (r->output_kind == RECIPE_TOOL)
            (void)snprintf(output, sizeof(output), "TOOL kind %u tier %u",
                           (unsigned)TOOL_OUTPUT_KIND(r->output_id),
                           (unsigned)TOOL_OUTPUT_TIER(r->output_id));
        else if (r->output_kind == RECIPE_MATERIAL)
            (void)snprintf(output, sizeof(output), "%s x%u",
                           material_name(r->output_id),
                           (unsigned)r->output_count);
        else
            (void)snprintf(output, sizeof(output), "%s x%u",
                           game_block_name(r->output_id),
                           (unsigned)r->output_count);
        (void)printf("| %d | %s | %d | %s | %s | %s | %s | %s |\n", i,
                     in_snapshot ? s->enum_name : "(none)", i,
                     in_snapshot ? s->name : "(no snapshot row)", r->name,
                     ingredients, output, ok ? "PASS" : "FAIL");
    }
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--matrix") == 0) {
        print_matrix();
        return 0;
    }
    const int count = MINENANO_CRAFT_RECIPE_COUNT;

    /* --- the two counts agree, and the enum is the table's index list ----- */
    CHECK_MSG(count == CRAFT_RECIPE_COUNT,
              "MINENANO_CRAFT_RECIPE_COUNT is %d, CRAFT_RECIPE_COUNT is %d",
              count, CRAFT_RECIPE_COUNT);
    CHECK_MSG(count == SNAPSHOT_COUNT,
              "the catalog has %d entries and the snapshot has %d: one of them "
              "is missing a recipe",
              count, SNAPSHOT_COUNT);

    /* --- enum -> index, for all 105 -------------------------------------- */
    for (int i = 0; i < count && i < SNAPSHOT_COUNT; ++i) {
        CHECK_MSG(SNAPSHOT[i].enum_value == i,
                  "row %d: CRAFT_RECIPE_* value is %d, the table index is %d "
                  "(the enum has drifted from the table)",
                  i, SNAPSHOT[i].enum_value, i);
    }

    /* --- Layer 2: field-by-field against the snapshot -------------------- */
    int layer2_failures = 0;
    for (int i = 0; i < count && i < SNAPSHOT_COUNT; ++i) {
        const CraftRecipe *real = &MINENANO_CRAFT_RECIPES[i];
        const Snapshot *want = &SNAPSHOT[i];
        const int before = failures;
        CHECK_MSG(real->name != NULL && strcmp(real->name, want->name) == 0,
                  "row %d: name is \"%s\", snapshot says \"%s\"", i,
                  real->name ? real->name : "(null)", want->name);
        CHECK_MSG(real->output_kind == want->output_kind,
                  "row %d (%s): output_kind is %u, snapshot says %u", i,
                  want->name, (unsigned)real->output_kind,
                  (unsigned)want->output_kind);
        CHECK_MSG(real->output_id == want->output_id,
                  "row %d (%s): output_id is %u, snapshot says %u", i,
                  want->name, (unsigned)real->output_id,
                  (unsigned)want->output_id);
        CHECK_MSG(real->output_count == want->output_count,
                  "row %d (%s): output_count is %u, snapshot says %u", i,
                  want->name, (unsigned)real->output_count,
                  (unsigned)want->output_count);
        CHECK_MSG(real->ingredient_count == want->ingredient_count,
                  "row %d (%s): ingredient_count is %u, snapshot says %u", i,
                  want->name, (unsigned)real->ingredient_count,
                  (unsigned)want->ingredient_count);
        for (int k = 0; k < 4; ++k) {
            CHECK_MSG(same_ingredient(&real->ingredients[k],
                                      &want->ingredients[k]),
                      "row %d (%s): ingredient %d is {%u,%u,%u}, snapshot says "
                      "{%u,%u,%u}",
                      i, want->name, k, (unsigned)real->ingredients[k].kind,
                      (unsigned)real->ingredients[k].id,
                      (unsigned)real->ingredients[k].count,
                      (unsigned)want->ingredients[k].kind,
                      (unsigned)want->ingredients[k].id,
                      (unsigned)want->ingredients[k].count);
        }
        for (int k = 0; k < 9; ++k) {
            CHECK_MSG(real->pattern[k] == want->pattern[k],
                      "row %d (%s): pattern[%d] is %u, snapshot says %u", i,
                      want->name, k, (unsigned)real->pattern[k],
                      (unsigned)want->pattern[k]);
        }
        if (failures != before) ++layer2_failures;
    }

    /* --- Layer 1a: the design document, cell by cell ---------------------- */
    int documented_matched = 0;
    for (int d = 0; d < DOCUMENTED_COUNT; ++d) {
        int found = -1;
        for (int i = 0; i < count; ++i) {
            if (strncmp(MINENANO_CRAFT_RECIPES[i].name, DOCUMENTED[d].name,
                        strlen(DOCUMENTED[d].name)) == 0) {
                found = i;
                break;
            }
        }
        CHECK_MSG(found >= 0,
                  "docs/CRAFTING_RECIPES.md documents \"%s\" and the table has "
                  "no recipe whose name starts with it",
                  DOCUMENTED[d].name);
        if (found < 0) continue;
        ++documented_matched;
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[found];

        /* Every grid cell: the letter must name an ingredient the recipe
           actually lists, and the pattern must point at that ingredient. */
        for (int cell = 0; cell < 9; ++cell) {
            const char letter = DOCUMENTED[d].pattern[cell];
            if (letter == '.') {
                CHECK_MSG(recipe->pattern[cell] == 0,
                          "doc \"%s\" cell %d is empty, the table draws "
                          "ingredient %u there",
                          DOCUMENTED[d].name, cell,
                          (unsigned)recipe->pattern[cell]);
                continue;
            }
            uint8_t kind = 0, id = letter_id(letter, &kind);
            CHECK_MSG(id != 0xff, "doc \"%s\" uses unknown letter '%c'",
                      DOCUMENTED[d].name, letter);
            if (id == 0xff) continue;
            /* Find which slot of the recipe that letter is. */
            int slot = -1;
            for (uint8_t k = 0; k < recipe->ingredient_count; ++k)
                if (recipe->ingredients[k].kind == kind &&
                    recipe->ingredients[k].id == id)
                    slot = (int)k;
            CHECK_MSG(slot >= 0,
                      "doc \"%s\" cell %d wants '%c' (%u:%u) and the recipe "
                      "does not list that ingredient at all",
                      DOCUMENTED[d].name, cell, letter, (unsigned)kind,
                      (unsigned)id);
            if (slot < 0) continue;
            CHECK_MSG(recipe->pattern[cell] == (uint8_t)(slot + 1),
                      "doc \"%s\" cell %d wants '%c' (slot %d), the table "
                      "draws %u there",
                      DOCUMENTED[d].name, cell, letter, slot,
                      (unsigned)recipe->pattern[cell]);
        }
        /* The document's output count. */
        CHECK_MSG(recipe->output_count == DOCUMENTED[d].output_count,
                  "doc \"%s\" says the output is %u, the table produces %u",
                  DOCUMENTED[d].name, (unsigned)DOCUMENTED[d].output_count,
                  (unsigned)recipe->output_count);
        /* ... and the ingredient counts the document lists. */
        unsigned total = 0;
        for (uint8_t k = 0; k < recipe->ingredient_count; ++k)
            total += recipe->ingredients[k].count;
        int expected_total = 0;
        for (int cell = 0; cell < 9; ++cell)
            if (DOCUMENTED[d].pattern[cell] != '.') ++expected_total;
        /* The document's counts are the number of cells per letter, times the
           per-cell cost it states. Rather than encode its prose, check the one
           invariant that prose and table must share: the total of the listed
           ingredient counts equals the number of filled cells times the
           per-cell cost, which for every documented recipe is 1. */
        CHECK_MSG((int)total == expected_total,
                  "doc \"%s\" fills %d cells and the table lists %u items in "
                  "total",
                  DOCUMENTED[d].name, expected_total, total);
    }

    /* --- Layer 1b: tool identity, from the name ------------------------- */
    for (int i = 0; i < count; ++i) {
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[i];
        if (recipe->output_kind != RECIPE_TOOL) continue;
        if (strcmp(recipe->name, "SHEARS") == 0) continue;   /* no tier word */
        const uint8_t kind = name_kind(recipe->name);
        const uint8_t tier = name_tier(recipe->name);
        CHECK_MSG(kind != TOOL_NONE,
                  "row %d: \"%s\" is a tool whose name names no tool kind",
                  i, recipe->name);
        CHECK_MSG(tier != PICKAXE_NONE,
                  "row %d: \"%s\" is a tool whose name names no tier", i,
                  recipe->name);
        if (kind == TOOL_NONE || tier == PICKAXE_NONE) continue;
        CHECK_MSG(TOOL_OUTPUT_KIND(recipe->output_id) == kind,
                  "row %d: \"%s\" says %u and its output decodes to kind %u", i,
                  recipe->name, (unsigned)kind,
                  (unsigned)TOOL_OUTPUT_KIND(recipe->output_id));
        CHECK_MSG(TOOL_OUTPUT_TIER(recipe->output_id) == tier,
                  "row %d: \"%s\" says tier %u and its output decodes to tier "
                  "%u",
                  i, recipe->name, (unsigned)tier,
                  (unsigned)TOOL_OUTPUT_TIER(recipe->output_id));
        /* The head ingredient must be the one that tier is made of. */
        static const uint8_t tier_block[] = {BLOCK_PLANKS, BLOCK_COBBLESTONE,
                                             BLOCK_IRON_BLOCK, BLOCK_DIAMOND_BLOCK,
                                             BLOCK_GOLD_BLOCK};
        static const uint8_t tier_material[] = {ITEM_STICK, ITEM_STICK,
                                                ITEM_IRON_INGOT, ITEM_DIAMOND,
                                                ITEM_GOLD_INGOT};
        const int t = (int)tier - 1;
        CHECK_MSG(t >= 0 && t <= 4, "row %d: \"%s\" has an out-of-range tier",
                  i, recipe->name);
        if (t < 0 || t > 4) continue;
        unsigned head = 0, sticks = 0;
        CHECK_MSG(tool_recipe_shape(kind, &head, &sticks),
                  "row %d: \"%s\" has an unknown tool kind", i, recipe->name);
        const uint8_t head_id =
            tier == PICKAXE_WOOD ? tier_block[0]
            : tier == PICKAXE_STONE ? tier_block[1]
                                    : tier_material[t];
        const uint8_t head_kind =
            tier == PICKAXE_WOOD || tier == PICKAXE_STONE ? RECIPE_BLOCK
                                                          : RECIPE_MATERIAL;
        CHECK_MSG(recipe->ingredient_count == 2,
                  "row %d: \"%s\" should list a head and sticks", i,
                  recipe->name);
        if (recipe->ingredient_count == 2) {
            CHECK_MSG(recipe->ingredients[0].kind == head_kind &&
                          recipe->ingredients[0].id == head_id &&
                          recipe->ingredients[0].count == head,
                      "row %d: \"%s\" head is {%u,%u,%u}, expected {%u,%u,%u}",
                      i, recipe->name, (unsigned)recipe->ingredients[0].kind,
                      (unsigned)recipe->ingredients[0].id,
                      (unsigned)recipe->ingredients[0].count,
                      (unsigned)head_kind, (unsigned)head_id, head);
            CHECK_MSG(recipe->ingredients[1].kind == RECIPE_MATERIAL &&
                          recipe->ingredients[1].id == ITEM_STICK &&
                          recipe->ingredients[1].count == sticks,
                      "row %d: \"%s\" sticks are {%u,%u,%u}, expected {%u,%u,%u}",
                      i, recipe->name, (unsigned)recipe->ingredients[1].kind,
                      (unsigned)recipe->ingredients[1].id,
                      (unsigned)recipe->ingredients[1].count,
                      (unsigned)RECIPE_MATERIAL, (unsigned)ITEM_STICK, sticks);
        }
    }

    /* --- Layer 1c: the " xN" in a block recipe's name is the output count - */
    for (int i = 0; i < count; ++i) {
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[i];
        if (recipe->output_kind != RECIPE_BLOCK) continue;
        const char *marker = strstr(recipe->name, " x");
        if (!marker) continue;
        const int claimed = atoi(marker + 2);
        CHECK_MSG(claimed > 0 && (unsigned)claimed == recipe->output_count,
                  "row %d: \"%s\" claims x%d and produces %u", i, recipe->name,
                  claimed, (unsigned)recipe->output_count);
    }

    /* --- Layer 1d: no duplicate names, no duplicate recipes --------------- */
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            CHECK_MSG(strcmp(MINENANO_CRAFT_RECIPES[i].name,
                             MINENANO_CRAFT_RECIPES[j].name) != 0,
                      "rows %d and %d share the name \"%s\"", i, j,
                      MINENANO_CRAFT_RECIPES[i].name);
            char a[64], b[64];
            ingredient_key(&MINENANO_CRAFT_RECIPES[i], a, sizeof(a));
            ingredient_key(&MINENANO_CRAFT_RECIPES[j], b, sizeof(b));
            const CraftRecipe *ra = &MINENANO_CRAFT_RECIPES[i];
            const CraftRecipe *rb = &MINENANO_CRAFT_RECIPES[j];
            CHECK_MSG(!(ra->output_kind == rb->output_kind &&
                        ra->output_id == rb->output_id &&
                        ra->output_count == rb->output_count &&
                        strcmp(a, b) == 0),
                      "rows %d (\"%s\") and %d (\"%s\") are the same recipe",
                      i, ra->name, j, rb->name);
        }
    }

    /* --- Layer 1e: every output block is placeable ------------------------ */
    for (int i = 0; i < count; ++i) {
        const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[i];
        if (recipe->output_kind != RECIPE_BLOCK) continue;
        CHECK_MSG(recipe->output_id < BLOCK_COUNT,
                  "row %d (%s): output id %u is outside the block catalog", i,
                  recipe->name, (unsigned)recipe->output_id);
        if (recipe->output_id >= BLOCK_COUNT) continue;
        CHECK_MSG(game_block_is_placeable(recipe->output_id),
                  "row %d (%s): output \"%s\" is not placeable, so the recipe "
                  "produces something the player cannot use",
                  i, recipe->name, game_block_name(recipe->output_id));
    }

    /* --- Layer 1f: an out-of-range index is refused ----------------------- */
    {
        Game game;
        memset(&game, 0, sizeof(game));
        for (int r = 0; r < 8; ++r) {
            const int probe = count + r;
            CHECK_MSG(!game_can_craft_recipe(&game, (uint8_t)probe),
                      "index %d (past the end) is accepted by "
                      "game_can_craft_recipe",
                      probe);
            CHECK_MSG(!game_craft_recipe(&game, (uint8_t)probe),
                      "index %d (past the end) is accepted by "
                      "game_craft_recipe",
                      probe);
        }
        CHECK(!game_can_craft_recipe(NULL, 0));
        CHECK(!game_craft_recipe(NULL, 0));
    }

    (void)printf("recipe catalog: %d recipes, %d documented, %d checks, "
                 "%d failures\n",
                 count, documented_matched, checks, failures);
    if (layer2_failures > 0)
        (void)printf("  (%d rows differ from the snapshot)\n",
                     layer2_failures);
    if (failures != 0) {
        (void)fputs("recipe catalog integrity FAILED\n", stderr);
        return 1;
    }
    (void)puts("all recipe catalog integrity checks passed successfully!");
    return 0;
}
