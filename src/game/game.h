#ifndef MINENANO_GAME_H
#define MINENANO_GAME_H

#include <stddef.h>
#include <stdint.h>

#include "lod.h"
#include "lod2.h"
#include "mobs.h"
#include "world.h"

/* The legacy 128x48x128 aliases (WORLD_X/WORLD_Y/WORLD_Z/WORLD_VOLUME) were
   removed on 2026-09-24. Nothing referenced them any more, and the stale
   WORLD_Y=48 had already caused one real bug: clear_player_at clamped the
   player body to the old 48-block ceiling instead of WORLD_HEIGHT, which
   froze movement and jumping at every normal spawn. Use the WORLD_WIDTH /
   WORLD_HEIGHT / WORLD_DEPTH geometry from world.h. */

/* Version 5 introduced chunked RLE, version 6 world time, version 7 the
   expanded stable block registry, version 8 materials, version 9 pickaxes,
   version 10 sparse furnaces, version 11 flint, and version 12 adds parallel
   block metadata, player health/food, and dropped-item entities. */
#define SAVE_FORMAT_VERSION 12
#define SAVE_FORMAT_LEGACY_VERSION 5
#define SAVE_FORMAT_PREVIOUS_VERSION 6
#define SAVE_FORMAT_BLOCK_CATALOG_VERSION 7
#define SAVE_FORMAT_MATERIALS_VERSION 8
#define SAVE_FORMAT_PICKAXE_VERSION 9
#define SAVE_FORMAT_FURNACE_VERSION 10
#define SAVE_FORMAT_FLINT_VERSION 11
#define SAVE_FORMAT_V12_VERSION 12
#define SAVE_FORMAT_LEGACY_BLOCK_COUNT 12
#define SAVE_FORMAT_V8_MATERIAL_COUNT 6
#define SAVE_FORMAT_V9_MATERIAL_COUNT 7

/* Dropped block/material entities. Fixed pool so a full inventory never loses
   a break and the RG Nano never allocates per-pickup. */
#define ITEM_ENTITY_LIMIT 64
#define ITEM_ENTITY_PICKUP_RADIUS 1.5f
#define ITEM_ENTITY_MAGNET_RADIUS 3.0f
#define ITEM_ENTITY_PICKUP_DELAY 0.4f
#define ITEM_ENTITY_LIFETIME 300.0f
#define MAX_PLAYER_HEALTH 20
#define MAX_PLAYER_FOOD 20
#define DROWNING_AIR_SECONDS 15.0f
#define FALL_DAMAGE_THRESHOLD 3.0f
/* Beta 1.7.3 has no hunger bar: food is the healing item. An apple restores
   APPLE_HEAL health points when eaten from the items pane. The `food` field
   is kept (and serialized) for save compatibility, but nothing consumes it. */
#define APPLE_HEAL 4
#define BREAD_HEAL 8
#define PORK_HEAL 6

/* Bed sleeping heals a little on waking, as the era did. */
#define BED_SLEEP_HEAL 4
/* Milk is a drink: Beta's only use for it was cake, which this game does not
   have, so the cup does what every other consumable here does. Documented as
   a Minenano substitution in docs/LIMITATIONS.md. */
#define MILK_HEAL 2
/* One chicken lays an egg this often, in the world, near the player. */
#define EGG_LAY_INTERVAL 45.0f

/* Stable non-placeable survival items. Keep IDs append-only for save files. */
enum {
    ITEM_COAL = 0,
    ITEM_DIAMOND,
    ITEM_REDSTONE_DUST,
    ITEM_LAPIS_LAZULI,
    ITEM_IRON_INGOT,
    ITEM_GOLD_INGOT,
    ITEM_STICK,
    ITEM_FLINT,
    /* Food. Appended after the tool/materials block so every earlier id keeps
       its meaning in existing save files. */
    ITEM_APPLE,
    /* Farming chain (save v4): seeds plant into wheat, wheat bakes into
       bread, pigs/sheep drop pork. Appended after apple so every earlier id
       keeps its meaning in existing save files. */
    ITEM_SEEDS,
    ITEM_WHEAT,
    ITEM_BREAD,
    ITEM_PORK,
    /* Beta survival expansion items */
    ITEM_FEATHER,
    ITEM_LEATHER,
    ITEM_BONE,
    ITEM_ARROW,
    ITEM_SULPHUR,
    ITEM_STRING,
    ITEM_BOW,
    ITEM_BUCKET,
    ITEM_WATER_BUCKET,
    ITEM_LAVA_BUCKET,
    ITEM_LEATHER_HELMET,
    ITEM_LEATHER_CHESTPLATE,
    ITEM_LEATHER_LEGGINGS,
    ITEM_LEATHER_BOOTS,
    ITEM_IRON_HELMET,
    ITEM_IRON_CHESTPLATE,
    ITEM_IRON_LEGGINGS,
    ITEM_IRON_BOOTS,
    ITEM_DIAMOND_HELMET,
    ITEM_DIAMOND_CHESTPLATE,
    ITEM_DIAMOND_LEGGINGS,
    ITEM_DIAMOND_BOOTS,
    /* Beta survival expansion: the two animal products the roster had no way
       to produce. Appended, so every earlier id keeps its meaning. */
    ITEM_EGG,
    ITEM_MILK_BUCKET,
    ITEM_COUNT
};

enum { RECIPE_BLOCK = 0, RECIPE_MATERIAL = 1, RECIPE_TOOL = 2 };
/* Names for the rows of MINENANO_CRAFT_RECIPES, **in table order**. They are
   indices, so a name that drifts out of step with the table silently selects
   the wrong recipe — which is exactly what had happened: the list stopped
   matching at index 13, so CRAFT_RECIPE_DIAMOND_BLOCK (15) named a row that
   the table fills with IRON AXE. It went unnoticed because nothing but a test
   used a name past 12.
   The order below is the table's; game.c carries `_Static_assert`s that check
   the count and a few rows, so the next insertion that forgets this list fails
   the build instead of the player. */
enum {
    CRAFT_RECIPE_FURNACE = 0,
    CRAFT_RECIPE_CHEST,
    CRAFT_RECIPE_TORCH,
    CRAFT_RECIPE_WOOD_STAIRS,
    CRAFT_RECIPE_COBBLE_STAIRS,
    CRAFT_RECIPE_FENCE,
    CRAFT_RECIPE_LADDER,
    CRAFT_RECIPE_TRAPDOOR,
    CRAFT_RECIPE_WOOD_DOOR,
    CRAFT_RECIPE_WOOD_PICK,
    CRAFT_RECIPE_STONE_PICK,
    CRAFT_RECIPE_IRON_PICK,
    CRAFT_RECIPE_DIAMOND_PICK,
    CRAFT_RECIPE_WOOD_AXE,
    CRAFT_RECIPE_STONE_AXE,
    CRAFT_RECIPE_IRON_AXE,
    CRAFT_RECIPE_DIAMOND_AXE,
    CRAFT_RECIPE_WOOD_SHOVEL,
    CRAFT_RECIPE_STONE_SHOVEL,
    CRAFT_RECIPE_IRON_SHOVEL,
    CRAFT_RECIPE_DIAMOND_SHOVEL,
    CRAFT_RECIPE_WOOD_SWORD,
    CRAFT_RECIPE_STONE_SWORD,
    CRAFT_RECIPE_IRON_SWORD,
    CRAFT_RECIPE_DIAMOND_SWORD,
    CRAFT_RECIPE_SHEARS,
    CRAFT_RECIPE_IRON_BLOCK,
    CRAFT_RECIPE_GOLD_BLOCK,
    CRAFT_RECIPE_DIAMOND_BLOCK,
    CRAFT_RECIPE_LAPIS_BLOCK,
    CRAFT_RECIPE_JUKEBOX,
    CRAFT_RECIPE_NOTE_BLOCK,
    CRAFT_RECIPE_SANDSTONE,
    CRAFT_RECIPE_WOOD_SLAB,
    CRAFT_RECIPE_COBBLE_SLAB,
    CRAFT_RECIPE_STONE_SLAB,
    CRAFT_RECIPE_SANDSTONE_SLAB,
    CRAFT_RECIPE_IRON_DOOR,
    CRAFT_RECIPE_SIGN,
    CRAFT_RECIPE_LEVER,
    CRAFT_RECIPE_STONE_BUTTON,
    CRAFT_RECIPE_WOOD_PLATE,
    CRAFT_RECIPE_STONE_PLATE,
    CRAFT_RECIPE_REDSTONE_TORCH,
    CRAFT_RECIPE_RAIL,
    CRAFT_RECIPE_POWERED_RAIL,
    /* 2x2 essentials, rescued from the retired Select quick-craft so the
       first-hour chain (wood -> planks -> sticks/table -> tools) stays
       reachable through the recipe browser. Appended last, never inserted. */
    CRAFT_RECIPE_PLANKS,
    CRAFT_RECIPE_STICK,
    CRAFT_RECIPE_CRAFTING_TABLE,
    /* Farming set, appended last and never inserted (see the note above):
       bread bakes from wheat, and each hoe tier tills soil. */
    CRAFT_RECIPE_BREAD,
    CRAFT_RECIPE_WOOD_HOE,
    CRAFT_RECIPE_STONE_HOE,
    CRAFT_RECIPE_IRON_HOE,
    CRAFT_RECIPE_DIAMOND_HOE,
    CRAFT_RECIPE_BED,
    CRAFT_RECIPE_BUCKET,
    CRAFT_RECIPE_BOW,
    CRAFT_RECIPE_ARROW,
    CRAFT_RECIPE_LEATHER_CHEST,
    CRAFT_RECIPE_IRON_CHEST,
    CRAFT_RECIPE_DIAMOND_CHEST,
    CRAFT_RECIPE_IRON_HELMET,
    CRAFT_RECIPE_IRON_LEGS,
    CRAFT_RECIPE_IRON_BOOTS,
    CRAFT_RECIPE_COUNT
};
typedef struct {
    uint8_t kind;
    uint8_t id;
    uint8_t count;
} RecipeIngredient;
typedef struct {
    const char *name;
    uint8_t output_kind;
    uint8_t output_id;
    uint8_t output_count;
    uint8_t ingredient_count;
    RecipeIngredient ingredients[3];
    uint8_t pattern[9]; /* 1-based indices into ingredients; zero is empty. */
} CraftRecipe;
extern const CraftRecipe MINENANO_CRAFT_RECIPES[];
extern const int MINENANO_CRAFT_RECIPE_COUNT;
#define MATERIAL_STACK_LIMIT 64

/* Real inventory: fixed pool of slot structs, the unit the audit's P0 works
   toward. A slot is empty when count == 0 (kind/id ignored); a live slot
   holds one kind+id stack capped at the caller's max_stack. Blocks and
   materials share the pool but never a slot, so BLOCK_WOOD (id 4) and
   ITEM_IRON_INGOT (id 4) stay distinct. INV_SLOT_LIMIT matches the Beta main
   inventory size; the hotbar will reference these slots instead of ids. */
#define INV_SLOT_LIMIT 36
/* Per-kind stack caps: materials follow MATERIAL_STACK_LIMIT; blocks keep
   the historical 99. */
#define INV_BLOCK_STACK 99u
/* Hotbar entries hold slot indices into Game.slots; HOTBAR_EMPTY means the
   shortcut is unbound (no stock, or its stack was consumed). */
#define HOTBAR_EMPTY 0xffu
/* The INVENTORY pane's move mark: no slot is marked for MOVE/SPLIT.
   The mark is an index, never a detached stack — nothing is held outside the
   pool, so a save that lands mid-move cannot lose an item. */
#define INV_SOURCE_NONE 0xffu
typedef struct {
    uint8_t kind;  /* RECIPE_BLOCK, RECIPE_MATERIAL or RECIPE_TOOL. */
    uint8_t id;    /* Block id, ITEM_* id, or TOOL_OUTPUT-packed tool. */
    uint8_t count; /* 0 = empty slot. Tools never stack: always 1. */
    /* Remaining uses of the tool in this slot. Full on craft/pickup, ticked
       down by use; a tool at zero breaks and the slot empties. Meaningless
       for blocks and materials (always 0 there). */
    uint16_t durability;
} InvSlot;
/* Pool helpers: pure slot logic, no Game state, so unit tests pin them
   without a world. inv_add returns the leftover that did not fit (0 = fully
   stored); inv_remove returns what was actually taken. */
int inv_slot_is_empty(const InvSlot *slot);
unsigned inv_empty_slots(const InvSlot *slots);
unsigned inv_count(const InvSlot *slots, uint8_t kind, uint8_t id);
unsigned inv_add(InvSlot *slots, uint8_t kind, uint8_t id, unsigned count,
                 unsigned max_stack);
unsigned inv_remove(InvSlot *slots, uint8_t kind, uint8_t id,
                    unsigned count);
void inv_clear_slot(InvSlot *slots, int index);
/* Total that could still be added for kind+id without storing anything: the
   merge room in live stacks plus max_stack per empty slot. Lets craft/furnace
   availability checks stay read-only. */
unsigned inv_room(const InvSlot *slots, uint8_t kind, uint8_t id,
                  unsigned max_stack);
/* Stack cap for a kind: blocks keep 99, materials 64, anything else 0 (an
   id space the pool refuses). One place, so a UI label and inv_add can never
   disagree about what a full stack is. */
unsigned inv_stack_limit(uint8_t kind);
/* Move up to `amount` out of slot `from` and into slot `to`. An empty target
   takes the whole stack; a matching stack merges up to its cap; a different
   kind refuses (0) — the caller swaps instead. Returns what actually moved
   (0 = nothing). Pure slot logic: no Game state, no world, no toasts, so the
   inventory pane's MOVE and SPLIT verbs are testable without a UI. */
unsigned inv_transfer(InvSlot *slots, int from, int to, unsigned amount,
                      unsigned max_stack);
/* Exchange two slots (invalid index or the same slot: no-op). */
void inv_swap_slots(InvSlot *slots, int a, int b);

enum {
    PICKAXE_NONE = 0,
    PICKAXE_WOOD = 1,
    PICKAXE_STONE = 2,
    PICKAXE_IRON = 3,
    PICKAXE_DIAMOND = 4,
    PICKAXE_TIER_COUNT = 5
};

/* Which tool occupies the single equipped slot. The material tier lives in the
   enum above, so an iron axe and an iron pickaxe differ here and share a
   durability table with every other iron tool, exactly as the era did. */
enum {
    TOOL_NONE = 0,
    TOOL_PICKAXE,
    TOOL_AXE,
    TOOL_SHOVEL,
    TOOL_SWORD,
    TOOL_SHEARS,
    /* The hoe tills soil and plants nothing by itself; planting is a context
       use of seeds on farmland. Appended last so every earlier kind keeps
       its switch value everywhere tools are decoded. */
    TOOL_HOE,
    TOOL_COUNT
};

#define PICKAXE_WOOD_DURABILITY 60
#define PICKAXE_STONE_DURABILITY 132
#define PICKAXE_IRON_DURABILITY 251
#define PICKAXE_DIAMOND_DURABILITY 1562
/* Beta gave shears their own number; they have no tier. */
#define SHEARS_DURABILITY 238
/* Shears have no material tier, but the equipped slot still needs a non-zero
   tier for the "no tool" test to mean one thing. They use one past the tier
   table, and every tier-indexed lookup guards on `< PICKAXE_TIER_COUNT`. */
#define TIER_SHEARS 5

/* Durability a freshly crafted tool starts with. `tier` is a PICKAXE_* value;
   for TOOL_SHEARS the tier is ignored. Returns 0 for no tool. */
int tool_durability_for(uint8_t tool_kind, uint8_t tier);
const char *game_tool_name(uint8_t tool_kind);
const char *game_tier_name(uint8_t tier);
/* Full noun for a tool kind ("PICKAXE", "SHEARS", ...): the slot detail line
   names tools tier + noun ("IRON PICKAXE"), never the short group label. */
const char *game_tool_noun(uint8_t tool_kind);

/* A RECIPE_TOOL output packs which tool and which tier into the existing
   uint8_t output_id field, so the compile-time recipe table needs no new
   members and nothing about the save layout changes. */
#define TOOL_OUTPUT(kind, tier) ((uint8_t)(((kind) << 4) | (tier)))
#define TOOL_OUTPUT_KIND(id) ((uint8_t)((id) >> 4))
#define TOOL_OUTPUT_TIER(id) ((uint8_t)((id) & 0x0fu))

#define FURNACE_ENTITY_LIMIT 16

/* Standard Minecraft Beta 1.7.3 player dimensions:
   Height is 1.80 blocks, eyes are at 1.62 blocks above the feet,
   and horizontal collision half-width is 0.22 blocks. */
#define PLAYER_HEIGHT 1.80f
#define PLAYER_EYE_HEIGHT 1.62f
#define PLAYER_RADIUS 0.22f

/* floorf() stays an out-of-line libm call on ARMv7 unless fast-math is enabled,
   and the raycaster needs three of them per ray. An explicit conversion keeps
   the whole hot path in hardware instructions and is bit-exact for the small
   coordinate values used here. */
static inline int minenano_floorf(float value) {
    const int truncated = (int)value;
    return value < (float)truncated ? truncated - 1 : truncated;
}

enum {
    BLOCK_AIR = 0,
    BLOCK_GRASS = 1,
    BLOCK_DIRT = 2,
    BLOCK_STONE = 3,
    BLOCK_WOOD = 4,
    BLOCK_LEAVES = 5,
    BLOCK_PLANKS = 6,
    BLOCK_SAND = 7,
    BLOCK_WATER = 8, /* Existing internal water maps to Beta stationary water. */
    BLOCK_BEDROCK = 9,
    BLOCK_COBBLESTONE = 10,
    BLOCK_COAL_ORE = 11,

    /* Remaining Beta 1.7.3 block types, appended without renumbering saves. */
    BLOCK_SAPLING = 12,
    BLOCK_FLOWING_WATER = 13,
    BLOCK_FLOWING_LAVA = 14,
    BLOCK_STATIONARY_LAVA = 15,
    BLOCK_GRAVEL = 16,
    BLOCK_GOLD_ORE = 17,
    BLOCK_IRON_ORE = 18,
    BLOCK_SPONGE = 19,
    BLOCK_GLASS = 20,
    BLOCK_LAPIS_ORE = 21,
    BLOCK_LAPIS_BLOCK = 22,
    BLOCK_DISPENSER = 23,
    BLOCK_SANDSTONE = 24,
    BLOCK_NOTE_BLOCK = 25,
    BLOCK_BED = 26,
    BLOCK_POWERED_RAIL = 27,
    BLOCK_DETECTOR_RAIL = 28,
    BLOCK_STICKY_PISTON = 29,
    BLOCK_COBWEB = 30,
    BLOCK_TALL_GRASS = 31,
    BLOCK_DEAD_BUSH = 32,
    BLOCK_PISTON = 33,
    BLOCK_PISTON_HEAD = 34,
    BLOCK_WOOL = 35,
    BLOCK_MOVING_BLOCK = 36,
    BLOCK_DANDELION = 37,
    BLOCK_ROSE = 38,
    BLOCK_BROWN_MUSHROOM = 39,
    BLOCK_RED_MUSHROOM = 40,
    BLOCK_GOLD_BLOCK = 41,
    BLOCK_IRON_BLOCK = 42,
    BLOCK_DOUBLE_SLAB = 43,
    BLOCK_SLAB = 44,
    BLOCK_BRICKS = 45,
    BLOCK_TNT = 46,
    BLOCK_BOOKSHELF = 47,
    BLOCK_MOSSY_COBBLESTONE = 48,
    BLOCK_OBSIDIAN = 49,
    BLOCK_TORCH = 50,
    BLOCK_FIRE = 51,
    BLOCK_MONSTER_SPAWNER = 52,
    BLOCK_WOOD_STAIRS = 53,
    BLOCK_CHEST = 54,
    BLOCK_REDSTONE_WIRE = 55,
    BLOCK_DIAMOND_ORE = 56,
    BLOCK_DIAMOND_BLOCK = 57,
    BLOCK_CRAFTING_TABLE = 58,
    BLOCK_CROPS = 59,
    BLOCK_FARMLAND = 60,
    BLOCK_FURNACE = 61,
    BLOCK_LIT_FURNACE = 62,
    BLOCK_STANDING_SIGN = 63,
    BLOCK_WOOD_DOOR = 64,
    BLOCK_LADDER = 65,
    BLOCK_RAIL = 66,
    BLOCK_COBBLESTONE_STAIRS = 67,
    BLOCK_WALL_SIGN = 68,
    BLOCK_LEVER = 69,
    BLOCK_STONE_PRESSURE_PLATE = 70,
    BLOCK_IRON_DOOR = 71,
    BLOCK_WOOD_PRESSURE_PLATE = 72,
    BLOCK_REDSTONE_ORE = 73,
    BLOCK_LIT_REDSTONE_ORE = 74,
    BLOCK_REDSTONE_TORCH_OFF = 75,
    BLOCK_REDSTONE_TORCH_ON = 76,
    BLOCK_STONE_BUTTON = 77,
    BLOCK_SNOW_LAYER = 78,
    BLOCK_ICE = 79,
    BLOCK_SNOW_BLOCK = 80,
    BLOCK_CACTUS = 81,
    BLOCK_CLAY = 82,
    BLOCK_SUGAR_CANE = 83,
    BLOCK_JUKEBOX = 84,
    BLOCK_FENCE = 85,
    BLOCK_PUMPKIN = 86,
    BLOCK_NETHERRACK = 87,
    BLOCK_SOUL_SAND = 88,
    BLOCK_GLOWSTONE = 89,
    BLOCK_NETHER_PORTAL = 90,
    BLOCK_JACK_O_LANTERN = 91,
    BLOCK_CAKE = 92,
    BLOCK_REDSTONE_REPEATER_OFF = 93,
    BLOCK_REDSTONE_REPEATER_ON = 94,
    BLOCK_LOCKED_CHEST = 95,
    BLOCK_TRAPDOOR = 96,

    /* Generator version 2 species. Beta carried these in block metadata; the
       raycaster maps an id straight to an atlas tile, so each species gets
       its own stable id instead. */
    BLOCK_BIRCH_WOOD = 97,
    BLOCK_BIRCH_LEAVES = 98,
    BLOCK_SPRUCE_WOOD = 99,
    BLOCK_SPRUCE_LEAVES = 100,
    BLOCK_COUNT = 101
};

/* Block-class predicates. Inline in the header because they are pure id tests
   with no state, and because both game.c (the break rules, the bucket's fluid
   probe) and world_sim.c (the deferred fluid/fire walk) ask the same question:
   one definition, so "what counts as water" cannot differ between the rules
   that pour it and the rules that flow it. */
static inline int block_is_leaf(uint8_t id) {
    return id == BLOCK_LEAVES || id == BLOCK_BIRCH_LEAVES ||
           id == BLOCK_SPRUCE_LEAVES;
}

static inline int block_is_wood(uint8_t id) {
    return id == BLOCK_WOOD || id == BLOCK_BIRCH_WOOD ||
           id == BLOCK_SPRUCE_WOOD;
}

static inline int block_is_fluid(uint8_t id) {
    return id == BLOCK_WATER || id == BLOCK_FLOWING_WATER ||
           id == BLOCK_STATIONARY_LAVA || id == BLOCK_FLOWING_LAVA;
}

static inline int block_is_lava(uint8_t id) {
    return id == BLOCK_STATIONARY_LAVA || id == BLOCK_FLOWING_LAVA;
}

static inline int block_is_water(uint8_t id) {
    return id == BLOCK_WATER || id == BLOCK_FLOWING_WATER;
}

/* Beta registry IDs are separate from the stable internal IDs above. */
int game_block_beta_id(uint8_t id);

/* Single source of truth for the hotbar: simulation cycling, inventory
   overlay and on-screen hotbar all read this list. */
extern const uint8_t MINENANO_HOTBAR[];
extern const int MINENANO_HOTBAR_SLOTS;
extern const uint8_t MINENANO_BLOCK_LIST[];
extern const int MINENANO_BLOCK_COUNT;

enum {
    INPUT_FORWARD = 1u << 0,
    INPUT_BACK = 1u << 1,
    INPUT_STRAFE_LEFT = 1u << 2,
    INPUT_STRAFE_RIGHT = 1u << 3,
    INPUT_BREAK = 1u << 4,
    INPUT_PLACE = 1u << 5,
    INPUT_HOTBAR_PREV = 1u << 6,
    INPUT_HOTBAR_NEXT = 1u << 7,
    INPUT_SAVE = 1u << 8,
    INPUT_LOAD = 1u << 9,
    INPUT_CRAFT = 1u << 10,
    INPUT_EXIT = 1u << 11,
    INPUT_LOOK_UP = 1u << 12,
    INPUT_LOOK_DOWN = 1u << 13,
    INPUT_LOOK_LEFT = 1u << 14,
    INPUT_LOOK_RIGHT = 1u << 15,
    INPUT_JUMP = 1u << 16,
    INPUT_SPRINT = 1u << 17,
    INPUT_INVENTORY = 1u << 18,
    INPUT_MENU = 1u << 19,
    INPUT_MENU_CANCEL = 1u << 20,
    INPUT_MENU_CONFIRM = 1u << 21,
    INPUT_MODIFIER = 1u << 22,
    INPUT_TOGGLE_INVERT = 1u << 23
};

/* Internal render resolution. AUTO lets main.c adapt to the measured frame
   time so a slower device still holds its frame budget. */
enum {
    RENDER_AUTO = 0,
    RENDER_240,
    RENDER_200,
    RENDER_176,
    RENDER_160,
    /* Appended for the device pass. The calibrated model puts 160x160 at
       ~27 ms, which is already over the 30 FPS budget (33.3 ms) once any
       frame work is added, so the ladder and the menu both need one rung
       below it. Appending keeps every persisted render_size value meaning
       exactly what it meant before. */
    RENDER_144,
    /* Exact 2x integer scale to the 240x240 panel (unlike 144/160/176/200,
       which shimmer on non-integer mapping), and 30% fewer pixels than 144.
       Same append-only rule as above. */
    RENDER_120,
    RENDER_SIZE_COUNT
};

enum {
    FPS_30 = 0,
    FPS_60,
    FPS_UNCAPPED,
    FPS_LIMIT_COUNT
};

/* The three panes of the inventory screen, in the order they are shown.
   INVENTORY is the player's real state (the 36-slot pool plus the hotbar
   references), CATALOG the read-only library of everything the game has
   (blocks, then materials), CRAFT the result-oriented recipe browser.
   The split is the point: the old BLOCKS pane doubled as both the thing you
   own and the thing you could own, so a slot you had never picked up looked
   like an inventory entry. INVENTORY answers "what do I actually have",
   CATALOG answers "what exists" and can never change either. */
enum {
    INVENTORY_TAB_INVENTORY = 0,
    INVENTORY_TAB_CATALOG,
    INVENTORY_TAB_CRAFT,
    INVENTORY_TAB_COUNT
};

enum {
    SENS_LOW = 0,
    SENS_NORMAL,
    SENS_HIGH,
    SENS_COUNT
};

/* Ray budget / fog / LOD presets shared by the renderer. */
enum {
    RENDER_DIST_SHORT = 0,
    RENDER_DIST_NORMAL,
    RENDER_DIST_FAR,
    RENDER_DIST_TINY,
    RENDER_DIST_COUNT
};

/* Pause-menu entries. Order matters: the renderer walks it top to bottom and
   game_update maps the cursor to these values. */
enum {
    MENU_RESUME = 0,
    MENU_SAVE,
    MENU_LOAD,
    MENU_NEW_WORLD,
    MENU_INVERT_Y,
    MENU_INVERT_X,
    MENU_SENSITIVITY,
    MENU_RENDER_SIZE,
    MENU_FPS_LIMIT,
    MENU_RENDER_DIST,
    MENU_LIGHTING,
    /* Sound effects on/off. Kept beside lighting (both are output
       settings), before the game-mode switch. */
    MENU_SOUND,
    MENU_GAME_MODE,
    /* Runtime-only: FPS, frame time and resident memory on the panel, so a
       physical RG Nano session can be measured without a shell. Not persisted
       (it is a measuring instrument, not a preference). */
    MENU_PERF_OVERLAY,
    MENU_QUIT,
    MENU_COUNT
};

/* Startup menu. CONTINUE is shown even with no save so the player can see why
   it is unavailable; selecting it then reports the probe result. */
enum {
    MAIN_CONTINUE = 0,
    MAIN_NEW_WORLD,
    MAIN_GAME_MODE,
    MAIN_SETTINGS,
    MAIN_QUIT,
    MAIN_COUNT
};

/* Survival is the default: damage, drops, tool wear and finite stock.
   Creative makes the player invincible, breaks any block instantly and places
   without consuming inventory. */
enum {
    GAME_MODE_SURVIVAL = 0,
    GAME_MODE_CREATIVE,
    GAME_MODE_COUNT
};

/* Beta weather states. RAIN falls everywhere but the desert; SNOW falls on
   the cold highlands. Deserts stay dry. */
enum {
    WEATHER_CLEAR = 0,
    WEATHER_RAIN,
    WEATHER_SNOW,
    WEATHER_COUNT
};

/* Settings entries shown by the startup menu's SETTINGS page, in menu order. */
extern const uint8_t MAIN_SETTINGS_ITEMS[];
extern const int MAIN_SETTINGS_ITEM_COUNT;

/* Transient on-screen feedback. Text must stay within the bitmap font, which
   is a 3 px wide by 5 px tall glyph in a 4 px advance — not "5x7", which is
   how earlier notes described the cell rather than the glyph
   (src/renderer/voxel_renderer.c, glyph_for/draw_text). Glyphs exist for
   A-Z, 0-9, space and a few symbols.

   Every refused player action gets an entry: a block that does not appear and
   a pickaxe that takes 15 seconds to do nothing are both invisible without
   one, and "nothing happened" is the one message a 240x240 screen cannot
   give. */
enum {
    STATUS_NONE = 0,
    STATUS_SAVED,
    STATUS_SAVE_FAILED,
    STATUS_LOADED,
    STATUS_LOAD_FAILED,
    STATUS_NEW_WORLD,
    STATUS_CRAFTED,
    STATUS_NEED_MATERIALS,
    STATUS_INVENTORY_FULL,
    STATUS_NO_WORLD,
    STATUS_LEGACY_KEPT,
    STATUS_LOADING,
    STATUS_SAVING,
    STATUS_SURVIVAL_MODE,
    STATUS_CREATIVE_MODE,
    STATUS_NOTHING_TO_BUILD_ON,
    STATUS_NO_BLOCKS_LEFT,
    STATUS_TOO_CLOSE,
    STATUS_CANNOT_PLACE,
    STATUS_NEEDS_PICKAXE,
    STATUS_RESPAWNED,
    STATUS_ATE,
    STATUS_NOTHING_TO_EAT,
    STATUS_DROPPED,
    /* Inventory-pane verbs (docs/CONTROLS.md). Every one of these is the
       answer to a press that would otherwise look like nothing happened —
       the one thing a 240x240 panel cannot leave implicit. */
    STATUS_SELECTED,
    STATUS_MOVED,
    STATUS_SPLIT,
    STATUS_EQUIPPED,
    STATUS_UNBOUND,
    STATUS_SELECT_SLOT,
    STATUS_CANNOT_MOVE,
    STATUS_READ_ONLY,
    /* Pressed place with no block in hand (tool, food or empty): the hand
       rule, not a missing stack. */
    STATUS_NO_BLOCK_IN_HAND,
    /* A tool slot hit zero durability through use. */
    STATUS_TOOL_BROKE,
    /* Bed: the spawn point moved, the night sleep began, and the daytime
       refusal. Each is the answer to a press that would otherwise look dead. */
    STATUS_BED_SET,
    STATUS_SLEEPING,
    STATUS_NOT_NIGHT,
    /* A bucket filled from, or poured into, a fluid cell. */
    STATUS_BUCKET_FILLED,
    STATUS_BUCKET_POURED,
    /* Ranged combat: an arrow left the bow, and the empty-quiver refusal. */
    STATUS_ARROW_FIRED,
    STATUS_NO_ARROWS,
    /* An egg in hand that could not leave it (the shared projectile pool is
       full), and the drink that empties a milk bucket (the inventory's ATE is
       for food; this is a cup). */
    STATUS_CANNOT_THROW,
    STATUS_DRANK,
    /* Armor worn into one of the four slots, and the not-wearable refusal. */
    STATUS_ARMOR_EQUIPPED,
    STATUS_NOT_ARMOR,
    /* The chest pane has no room for the stack being stored. */
    STATUS_CHEST_FULL,
    /* A lever or button flipped. */
    STATUS_SWITCHED,
    STATUS_COUNT
};

typedef struct {
    uint8_t invert_pitch;
    uint8_t invert_x;
    uint8_t sensitivity;
    uint8_t render_size;
    uint8_t fps_limit;
    uint8_t render_dist;
    /* Functional lighting: sky occlusion (caves go dark) plus propagated
       torch/lava light. Off restores the flat ambient shading of earlier
       builds, which is also the escape hatch if the device cannot afford
       the light volume. */
    uint8_t lighting;
    /* Sound effects: 0 ships silent (the synthesized beeper stays shut) and
       the settings menu can opt into it. Never serialized as anything but
       this bit; the driver treats it as opaque. */
    uint8_t sound;
} Settings;

/* Furnaces hang off global block coordinates instead of a flat index into
   the old full-map array; region records persist them beside their blocks. */
typedef struct {
    int16_t x, y, z;
    uint16_t burn_ticks;
    uint16_t cook_ticks;
    uint8_t input_id, input_count;
    uint8_t fuel_id, fuel_count;
    uint8_t output_id, output_count;
} FurnaceEntity;

#define CHEST_SLOT_COUNT 18
#define CHEST_ENTITY_LIMIT 16

typedef struct {
    int16_t x, y, z;
    InvSlot slots[CHEST_SLOT_COUNT];
} ChestEntity;

/* kind: RECIPE_BLOCK-style 0 for placeable blocks, 1 for material items,
   2 for tools. A tool drop carries its remaining uses in `durability`
   (full for fresh crafts); blocks and materials ignore the field. */
typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float age;
    float pickup_delay;
    uint8_t kind;
    uint8_t id;
    uint8_t count;
    uint8_t alive;
    uint16_t durability;
} ItemEntity;

/* Fired arrows: a fixed pool of ballistics, no heap traffic. Each one is a
   light body under gravity that stops on terrain or a mob, then the arrow is
   gone (a stuck arrow drops back as an item). Session state, never saved. */
#define ARROW_LIMIT 24
#define ARROW_LIFETIME 8.0f
typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float age;
    uint8_t alive;
    /* 0 = the player's arrow (hits mobs, drops as an item); 1 = a skeleton's
       (hits the player, spent without a drop, as a mob's shot should be);
       2 = a thrown egg (hatches on impact, never drops back). Never
       serialized — like the rest of this pool. */
    uint8_t hostile;
    uint8_t projectile;
} ArrowEntity;

enum { PROJECTILE_ARROW = 0, PROJECTILE_MOB_ARROW = 1, PROJECTILE_EGG = 2 };

/* Cosmetic break debris. A fixed pool with no heap traffic: successful block
   removal emits fragments whose color the renderer samples from the block's
   own atlas tile. Particles never collide, drop, or persist in saves. */
#define BREAK_PARTICLE_LIMIT 16
/* A held mine button also sheds one flake this often, so a hardness block
   visibly comes apart while it is worked, before the break burst lands. */
#define MINING_PARTICLE_INTERVAL 0.11f
typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float age;
    float lifetime;
    uint8_t block_id;
    uint8_t alive;
    /* 0 = break debris (gravity, atlas-tinted), 1 = torch/lava smoke puff
       (buoyant rise, grey, longer life). Cosmetic only, never serialized:
       save.c writes explicit manifest fields and never touches this pool. */
    uint8_t smoke;
} BreakParticle;

typedef struct Game {
    float x, y, z;
    float yaw;
    float pitch;
    float vertical_velocity;
    float break_cooldown;
    float place_cooldown;
    /* First-person view model: `walk_phase` advances while walking on the
       ground (drives the hand bob) and `held_swing` decays from 1 to 0 after a
       break or a placement. Purely cosmetic, never serialized. */
    float walk_phase;
    float held_swing;
    /* Footstep edge detector: which half of the bob cycle the last footstep
       sound used. Transient, never serialized. */
    uint8_t step_pip;
    /* Delay/repeat timing for held D-pad navigation in small-screen menus. */
    float nav_repeat_timer;
    uint32_t seed;
    /* Normalized day/night phase: 0 = midnight, 0.25 = sunrise,
       0.5 = noon, 0.75 = sunset. A full cycle takes 1200 seconds. */
    float day_phase;
    /* Chunked world: a bounded 5x5 column window lives in RAM and region
       files hold the rest. The full map is never allocated. */
    World *world;
    /* Distant LOD1 representation, generated from the seed and global
       coordinates alone so it can show terrain far outside `world`'s window
       without adding a single detailed column. May be NULL when disabled. */
    Lod *lod;
    /* Distant LOD2 visual-only aggregation (PROTOTYPE, default off in the
       renderer). Rebuilt from the seed like LOD1; never saved, never gameplay.
       May be NULL when disabled. */
    struct Lod2 *lod2;
    /* Streaming state for the boot overlay / pause HUD. */
    uint8_t loading_window;
    uint8_t saving_window;
    /* Set by game_load: run game_recover_player_pose once the requested
       window finishes streaming. Cleared by game_load_progress. */
    uint8_t needs_pose_recovery;
    /* Set by game_new_world: choose the spawn once the spawn-centred window is
       resident. Both flags are settled by game_load_progress, which is the
       single owner of "the window is up, finish the pose". */
    uint8_t needs_spawn_search;
    /* Real inventory (P0): the fixed slot pool. Totals that used to live in
       per-id counter arrays now sum across these stacks; an id can span
       several slots and a slot is empty when count == 0. */
    InvSlot slots[INV_SLOT_LIMIT];
    /* Progressive mining: progress is 0..1 against the hardness table. */
    float mining_progress;
    int16_t mining_x, mining_y, mining_z;
    uint8_t mining_block;
    uint8_t health;
    uint8_t food;
    float fall_start_y;
    float air_timer;
    float regen_timer;
    ItemEntity items[ITEM_ENTITY_LIMIT];
    uint8_t item_count;
    /* Fired arrows (see ArrowEntity). Transient like the particles: a load or
       a new world clears them, and nothing about them is serialized. */
    ArrowEntity arrows[ARROW_LIMIT];
    BreakParticle break_particles[BREAK_PARTICLE_LIMIT];
    /* Counts down while a hardness block is being mined so the mining loop
       emits one flake per MINING_PARTICLE_INTERVAL. Never serialized. */
    float mining_particle_timer;
    /* Mob pool: pigs and sheep by day, zombies by night. Pure session state —
       dead mobs stay dead and live ones respawn — so save.c never touches
       this pool (explicitly reset at alloc, new world and load). */
    MobPool mobs;
    /* The tool in hand: a DERIVED CACHE of the focused hotbar slot, exactly
       like selected_block is for blocks. game_sync_hand() rebuilds all four
       fields from hotbar[hotbar_index]; every path that changes the hand
       (bind, cycle, verbs, wear, craft, load, mode switch) calls it, so no
       reader can see a stale tool. A tool lives in its pool slot (with per-
       slot durability) and is only ever "equipped" by pointing a shortcut at
       that slot — there is no second inventory for the bar to drift from. */
    uint8_t tool_kind;
    uint8_t pickaxe_tier;
    uint16_t pickaxe_durability;
    FurnaceEntity furnaces[FURNACE_ENTITY_LIMIT];
    uint8_t furnace_count;
    uint8_t furnace_open;
    uint8_t furnace_selection;
    float furnace_tick_fraction;
    ChestEntity chests[CHEST_ENTITY_LIMIT];
    uint8_t chest_count;
    uint8_t chest_open;
    uint8_t chest_selection;
    int16_t bed_x, bed_y, bed_z;
    uint8_t has_bed_spawn;
    uint8_t armor[4];
    uint8_t crafting_open;
    uint8_t crafting_selection;
    /* Crafting browser cursor: category tab, variant group within it, and the
       variant within the group. `crafting_selection` is kept in step (the
       resolved global recipe index) so the existing draw and craft paths keep
       working. Never serialized. */
    uint8_t craft_category;
    uint8_t craft_group;
    uint8_t craft_variant;
    uint8_t selected_block;
    /* Assignable hotbar: 9 shortcuts holding slot indices into `slots`
       (HOTBAR_EMPTY = unbound), persisted in the world.dat tail alongside
       the pool (a manifest without the tail gets defaults). MINENANO_HOTBAR
       (game.c) is only the default preference list, not state. */
    uint8_t hotbar[9];
    uint8_t hotbar_index;
    /* Which pane of the inventory screen is showing. The screen is one panel
       with three panes rather than three screens: at 240x240 a separate
       crafting screen spent a whole panel on a title bar and a recipe count,
       and the material counters had to be squeezed into four lines of 1x text
       under the block grid. CRAFT is reachable from the block grid, so
       crafting no longer depends on standing at a table. */
    uint8_t inventory_tab;
    /* INVENTORY-pane cursor: the focused slot of the 36, and the slot marked
       for a move (INV_SOURCE_NONE = none). CATALOG-pane cursor: the entry of
       the read-only library the detail line describes. All three are screen
       state, never serialized (save.c writes explicit manifest fields and
       never touches them): the mark is an index into the pool, so closing the
       screen with a mark set drops nothing. */
    uint8_t inv_cursor;
    uint8_t inv_source;
    uint8_t catalog_index;
    Settings settings;
    uint8_t grounded;
    /* Game mode, plus the startup menu state. `world_ready` is 0 while the
       requested window is still streaming, so physics is frozen instead of
       running against unloaded cells (which read as bedrock). */
    uint8_t game_mode;
    uint8_t world_ready;
    uint8_t main_menu;
    uint8_t main_menu_index;
    uint8_t main_menu_settings;
    uint8_t main_menu_has_save;
    uint8_t paused;
    uint8_t inventory_open;
    uint8_t exit_requested;
    uint8_t modifier_held;
    /* Transient travel flag, set every game_update from translation input and
       never serialized: while it is set the player is walking/sprinting, so
       the distant LOD fill pauses (the horizon stays haze, which the fog
       already converges to) and motion frames pay no derivation cost. Loads,
       menus and drains leave it clear, so boot and harnesses fill normally. */
    uint8_t moving;
    /* Transient budget flag, driven per frame by main.c from the previous
       render time and never serialized: while set, discretionary work (the
       distant LOD slice and column relights) is skipped and only
       load-bearing world sections stream. Unset (0) is full streaming, so
       every memset-constructed harness and drain fills normally without
       opting in. */
    uint8_t stream_conserve;
    uint8_t head_in_water;
    uint8_t in_water;
    uint8_t menu_index;
    uint8_t menu_confirm;
    uint8_t status_message;
    float status_timer;
    /* Beta-style held-item popup: the tool/block name shows for a couple of
       seconds after the selection changes, then hides so the world view stays
       clean. Transient, never serialized: save.c writes explicit manifest
       fields and never touches it (memset-zeroed at alloc like the rest). */
    float label_timer;
    uint8_t label_block;
    /* Beta weather (visual only): clear spells and rain/snow spells picked
       by hash in game_update, never RNG. Transient, never serialized: a load
       starts clear, like a fresh morning. */
    uint8_t weather;
    float weather_timer;
    float autosave_timer;
    /* Animation clock (seconds since world creation). Transient, never
       serialized: save.c writes explicit manifest fields and never touches it.
       Advances += dt on every play frame (not while paused/in menus/loading),
       so the renderer can phase water, foliage and smoke from one float. */
    float anim_time;
    /* Deferred-tick divider: cycles 0,1,2,0,... one step per play frame.
       When 0 the frame runs the deferred batch with dt*3 (furnace_tick,
       autosave_update, break_particles_update); survival_tick, item entities,
       movement and collision stay per-frame. Transient, never serialized. */
    uint8_t tick_div;
    /* Countdown to the next torch-smoke scan (seconds). Transient, never
       serialized. */
    float smoke_timer;
    /* Damage feedback flash: red border pulses while > 0. Transient, never serialized. */
    float hurt_flash_timer;
    /* Countdown to the next chicken egg (seconds). Transient, never
       serialized: the mob pool it reads is session state too. Starts full so
       the first egg arrives after a lap of the pasture, not on spawn. */
    float egg_lay_timer;
    /* Performance overlay (pause menu, MENU_PERF_OVERLAY). Never serialized:
       the numbers describe the session, not the world. `perf_rss_kib` is 0
       when the platform cannot report it, which the HUD shows as "--". This is
       the only device instrument the game exposes. There is no CALIBRATE
       screen, button, enum or state: the runtime self-calibration module
       (`src/game/calib.c`) is harness code that the game never links, and the
       ARM sources in build.ps1 / scripts/build.sh leave it out. */
    uint8_t perf_overlay;
    float perf_fps;
    float perf_frame_ms;
    uint32_t perf_rss_kib;
    float perf_accum_seconds;
    int perf_accum_frames;
    /* Frames dropped by the fixed-step loop because one overran
       MAX_SUBSTEPS: a stall counter the average FPS hides. */
    uint32_t perf_stall_frames;
    /* I/O window for the overlay (see game_io_stats): milliseconds and op
       counts of microSD traffic since the last refresh, plus the session's
       worst single operation. Same lifetime rules as the rest of perf_. */
    float perf_io_read_ms;
    float perf_io_write_ms;
    float perf_io_fsync_ms;
    int perf_io_reads;
    int perf_io_writes;
    int perf_io_fsyncs;
    float perf_io_max_ms;
    int perf_io_max_kind;
    uint64_t perf_io_last_read_ns;
    uint64_t perf_io_last_write_ns;
    uint64_t perf_io_last_fsync_ns;
    uint64_t perf_io_last_reads;
    uint64_t perf_io_last_writes;
    uint64_t perf_io_last_fsyncs;
    /* int16_t: a 128-wide world would overflow the old int8_t and wrap the
       block highlight onto the wrong cell. */
    int16_t target_x, target_y, target_z;
    uint32_t changed_blocks;
    uint32_t saved_changed_blocks;
    uint32_t state_revision;
    uint32_t saved_state_revision;
} Game;

/* `game` must be zeroed before the first game_init (e.g. memset). */
int game_alloc(Game *game);
/* Headless entry point: allocates and streams the spawn window to completion
   before returning, so the caller starts with a playable world. The
   interactive path must NOT use it — see game_new_world. */
int game_init(Game *game, uint32_t seed);
void game_free(Game *game);
/* LOD2 cache policy. Creating the cache is not free to *run*: one
   lod2_generate_chunk derives 65,536 worldgen cells, and the frame loop
   streams it once per simulation substep. The renderer is what decides whether
   anything samples LOD2 (voxel_renderer_lod2_enabled), so the program hands
   that decision here; with it off the cache is never created and
   `game->lod2` stays NULL. Returns the state now in effect (0 when disabled
   or when the allocation failed). */
int game_set_lod2_enabled(Game *game, int enabled);
/* Requests a brand-new world and returns immediately: the window streams
   through game_load_progress, one unit per call, exactly like a load. The
   spawn is chosen once the terrain is resident (game->needs_spawn_search), so
   creating a world never blocks the frame loop. */
int game_new_world(Game *game, uint32_t seed);
void game_update(Game *game, uint32_t held, uint32_t pressed, float dt);
/* Block reads return BLOCK_BEDROCK for UNLOADED cells so an unstreamed
   chunk can never behave like air; setters reject writes there. */
uint8_t game_block(const Game *game, int x, int y, int z);
WorldAccess game_set_block(Game *game, int x, int y, int z, uint8_t id);
WorldAccess game_set_meta(Game *game, int x, int y, int z, uint8_t value);
/* Bumps the state revision, which is what marks the world as worth saving.
   Public because the deferred world simulation (world_sim.c) edits cells
   through the same write path game.c uses, and a world that changed without
   the revision moving would not be saved. */
void game_mark_persistent_change(Game *game);
int game_block_is_solid(uint8_t id);
int game_block_is_placeable(uint8_t id);
int game_ray_target(const Game *game, int *hit_x, int *hit_y, int *hit_z,
                    int *last_x, int *last_y, int *last_z);

/* Accumulates one frame into the performance overlay. Called from the frame
   loop for every frame, including menus, so the numbers describe the frame
   rate the player actually sees. `dt` is the measured frame time. */
void game_perf_sample(Game *game, float dt, int stalled);
/* The one place that raises a transient status toast: message, duration and
   expiry policy live here instead of at every call site. */
void game_notify(Game *game, uint8_t message);
void game_notify_for(Game *game, uint8_t message, float seconds);
/* 1 for the messages that report a failure, which the HUD paints in the
   error colour. One list, shared by the in-game HUD and the title screen. */
int game_status_is_bad(uint8_t message);
/* One bounded streaming unit: the single entry point for every drain in the
   tree — the frame loop, the boot/continue overlay, the save/exit drains and
   the tests. It advances exactly one unit of world work (plus one of distant
   work), and once the requested window is resident it settles the deferred
   pose decision (a new world's spawn search or a load's safe-pose recovery)
   and lets gameplay resume. There is no second, "raw" variant: a caller that
   pumped the world without this step would leave the player standing at an
   unresolved pose, which is a bug the split API used to hide. */
WorldStepResult game_load_progress(Game *game);

/* MNR2 persistence: world.dat plus region files in the save directory. */
typedef enum {
    SAVE_PROBE_MISSING = 0,
    SAVE_PROBE_VALID,
    SAVE_PROBE_CORRUPT,
    SAVE_PROBE_IO_ERROR
} GameSaveProbe;
typedef enum {
    SAVE_IDLE = 0,
    SAVE_PENDING,
    SAVE_COMPLETE,
    SAVE_ERROR
} SaveProgress;
GameSaveProbe game_probe_save(void);
/* 1 when a legacy v12 minenano-save.dat is present (never imported). */
int game_legacy_save_exists(void);
int game_save(Game *game);
/* Session microSD I/O totals for the SD scheduler phase
   (docs/SD_IO_SCHEDULER). Queue depths are sampled at poll time.
   `max_stall_kind`: 0=read, 1=write, 2=fsync, 3=open. */
typedef struct {
    uint64_t read_ns;
    uint64_t write_ns;
    uint64_t fsync_ns;
    uint64_t open_ns;
    uint64_t reads;
    uint64_t writes;
    uint64_t fsyncs;
    uint64_t opens;
    uint64_t max_stall_ns;
    int max_stall_kind;
    int queue_read;
    int queue_write;
} GameIoStats;
void game_io_stats(Game *game, GameIoStats *out);
const char *game_io_op_name(int kind);
int game_load(Game *game);
SaveProgress game_save_progress(const Game *game);
int game_save_settings(const Game *game);
int game_load_settings(Game *game);
/* Applies the lighting setting to the resident world: enabling allocates the
   per-column light volumes (32 KiB per column) and queues a relight of every
   ready column, disabling frees them. Called on world creation, after reading
   the settings file and whenever the setting is toggled. */
void game_apply_lighting(Game *game);

/* Game mode. Creative makes the player invincible, breaks any block in one
   hit and places blocks without consuming inventory. */
int game_is_creative(const Game *game);
void game_set_game_mode(Game *game, uint8_t mode);
/* 1 while the startup menu owns input; the renderer draws the title screen. */
int game_main_menu_active(const Game *game);

int game_can_craft_recipe(const Game *game, uint8_t recipe_id);
int game_craft_recipe(Game *game, uint8_t recipe_id);

/* Result-oriented crafting browser (Legacy Console-style): every recipe is
   listed from the start under a category and a variant group; only the
   availability changes. The renderer draws the tabs and the variant row from
   these queries, and the input handling walks them, so the recipe table stays
   the single source of truth (no recipe list is duplicated in the UI). */
enum {
    CRAFT_CAT_TOOLS = 0,
    CRAFT_CAT_WEAPONS,
    CRAFT_CAT_BUILDING,
    CRAFT_CAT_UTILITY,
    CRAFT_CAT_MATERIALS,
    CRAFT_CAT_COUNT
};
int game_craft_category_count(void);
const char *game_craft_category_name(int category);
int game_craft_category_group_count(int category);
const char *game_craft_group_name(int category, int group_index);
int game_craft_group_variant_count(int category, int group_index);
const char *game_craft_variant_label(int category, int group_index, int variant);
/* Global recipe index for a (category, group, variant) position, or -1. */
int game_craft_group_recipe(int category, int group_index, int variant);
/* Assignable hotbar: reset to the default list (focus on dirt), cycle the
   focus across live shortcuts (blocks and tools), pin a block into a slot
   (survival requires stock; creative mints one; returns 0 and changes
   nothing otherwise). Entries reference inventory slots, never bare ids. */
void game_hotbar_reset_default(Game *game);
void game_hotbar_cycle(Game *game, int direction);
/* Rebuild the hand (tool cache + selected_block) from the focused hotbar
   slot. The one writer of the derived hand state; every hand-changing path
   calls it instead of touching tool_kind/selected_block directly. */
void game_sync_hand(Game *game);
int game_hotbar_assign(Game *game, int slot, uint8_t block);
/* Bind a hotbar shortcut straight to a live pool slot: the inventory pane's
   QUICK TRANSFER / EQUIP. A block or tool stack backs the shortcut (and
   becomes the hand); an empty slot clears the binding. Returns 0 when
   the slot cannot back a shortcut (out of range, food, or empty). */
int game_hotbar_bind(Game *game, int hotbar_slot, int inv_slot);
/* Materials the hand can hold and USE (bow, buckets, egg, milk). One rule for
   the bind guard, the save loader's hotbar sanitizer and the hotbar renderer,
   so a new hand item cannot be accepted by one and dropped by another. */
int game_item_is_hand_item(uint8_t item_id);
/* The pool slot a shortcut references, or HOTBAR_EMPTY. */
int game_hotbar_slot(const Game *game, int hotbar_slot);
/* What the hotbar shortcut shows: the bound block id, or -1 when unbound or
   consumed. game_hotbar_count is the bound stack's count (0 when empty). */
int game_hotbar_block(const Game *game, int hotbar_slot);
unsigned game_hotbar_count(const Game *game, int hotbar_slot);
/* Slot-pool totals behind the legacy counter reads: sum across stacks. */
unsigned game_inv_count(const Game *game, uint8_t kind, uint8_t id);
unsigned game_inv_room(const Game *game, uint8_t kind, uint8_t id);
/* Store/take through the pool with the per-kind stack cap (blocks 99,
   materials 64). add returns the leftover that did not fit; remove returns
   what was taken. */
unsigned game_inv_add(Game *game, uint8_t kind, uint8_t id, unsigned count);
unsigned game_inv_remove(Game *game, uint8_t kind, uint8_t id,
                         unsigned count);
/* First stocked slot holding a block, or -1. Placement/consumption resolve
   through this, so a consumed hotbar binding never strands gameplay. */
int game_find_block_slot(const Game *game, uint8_t block);

/* --- Inventory-pane verbs ---------------------------------------------- */
/* The INVENTORY pane's whole vocabulary, one function per button. Each drives
   `game->inv_cursor` (where the player is pointing) and `game->inv_source`
   (what they marked), changes the pool only through the inv_* helpers, raises
   exactly one status toast and returns 1 when the pool actually changed. All
   are no-ops with a refusal toast when the press cannot apply, so no button
   ever looks dead on a 240x240 panel. */
/* Point the cursor at the first stocked slot (where the screen should open). */
void game_inv_cursor_default(Game *game);
/* A: nothing marked -> mark this slot; the marked slot again -> unmark;
   anything else -> move the marked stack here (empty takes it whole, a
   matching stack merges up to the cap, a different one swaps). */
int game_inv_mark(Game *game, int slot);
/* L+X: move half of the marked stack into `slot` (SPLIT). Needs a mark. */
int game_inv_split(Game *game, int slot);
/* L+A: drop one item from `slot`; when `slot` is the marked slot, the whole
   marked stack goes and the mark clears. Turns the stack into a world entity. */
int game_inv_drop(Game *game, int slot);
/* R: point the focused hotbar shortcut at `slot` (or clear it when `slot` is
   empty). The shortcut references the slot, so it tracks every later change. */
int game_inv_equip(Game *game, int slot);
/* Y: consume the food in `slot` (apple, then bread, then pork by heal per
   item is decided here: the named slot's food goes first). */
int game_inv_use(Game *game, int slot);

/* --- Read-only catalog -------------------------------------------------- */
/* The library the CATALOG pane browses: every placeable block in placement
   order, then every material in ITEM_* order. Consultation only — nothing in
   the game mutates the pool through these. */
int game_catalog_count(void);
/* RECIPE_BLOCK / RECIPE_MATERIAL for a valid entry; -1 otherwise. The id is
   the one to ask names and counts about. */
int game_catalog_kind(int index);
int game_catalog_id(int index);
const char *game_catalog_name(int index);
/* Catalog position of a block id, or 0 (the first entry). */
int game_catalog_index_of_block(uint8_t block);
const FurnaceEntity *game_furnace_at(const Game *game, int x, int y, int z);
const ChestEntity *game_get_chest_at(const Game *game, int x, int y, int z);
/* The chest currently open for storage (NULL when none). `chest_open` stores
   the chest's index+1; this is the one accessor the renderer reads. */
const ChestEntity *game_open_chest(const Game *game);
/* Size of the combined chest+inventory cursor space (18 chest + 36 pool). */
int game_chest_view_slots(void);
int game_armor_defense_total(const Game *game);

/* Progressive mining helpers shared with the HUD. */
float game_block_hardness(uint8_t id);
float game_mining_seconds(const Game *game, uint8_t id);
/* Seconds needed to break the currently targeted block, or < 0 if none. */
float game_mining_target_seconds(const Game *game);
/* Drops a stack into the world as an item entity; returns 0 when full. */
int game_spawn_item(Game *game, uint8_t kind, uint8_t id, uint8_t count,
                    float x, float y, float z);
/* Same, but the entity keeps the tool's remaining uses (drops of worn
   tools must not come back repaired). */
int game_spawn_item_worn(Game *game, uint8_t kind, uint8_t id, uint8_t count,
                         float x, float y, float z, uint16_t durability);
void game_damage(Game *game, int amount);
/* Gameplay sound vocabulary, owned here so the game layer, the platform
   driver and the tests share one definition: the driver treats these values
   as opaque ints (see platform/rg_nano/audio.h). The setter is how main.c
   hands the game its beeper without the tests having to link it: a NULL
   callback is silent. */
enum {
    MINENANO_SOUND_BREAK = 0,
    MINENANO_SOUND_PLACE,
    MINENANO_SOUND_STEP,
    MINENANO_SOUND_HURT,
    MINENANO_SOUND_CRAFT,
    MINENANO_SOUND_PICKUP,
    /* Material variants of break and step: the era's sounds differ by what was
       struck, and the driver maps these to their own tone fills. Appended
       after the base set so every previously defined id keeps its number; the
       base BREAK/STEP remain the fallback for anything unclassified. */
    MINENANO_SOUND_BREAK_STONE,
    MINENANO_SOUND_BREAK_WOOD,
    MINENANO_SOUND_BREAK_SAND,
    MINENANO_SOUND_BREAK_GRASS,
    MINENANO_SOUND_STEP_STONE,
    MINENANO_SOUND_STEP_WOOD,
    MINENANO_SOUND_STEP_SAND,
    MINENANO_SOUND_STEP_GRASS,
    MINENANO_SOUND_COUNT
};
void game_set_audio(void (*cb)(int));

/* Validates the full player body against the world and relocates an embedded
   or unsupported pose to the nearest safe surface. Used after loading a save
   and by respawn; seed, blocks, inventory, drops and time are untouched. */
void game_recover_player_pose(Game *game);

/* Presentational helpers shared by the renderer and the frame loop. */
int game_render_size_pixels(uint8_t mode);
float game_frame_seconds(uint8_t fps_mode);
float game_sensitivity_scale(uint8_t mode);
const char *game_block_name(uint8_t id);
const char *game_status_text(uint8_t message);
/* Display name of a survival material item (ITEM_*), or "" for an id that is
   not a material. Keyed on the material vocabulary only: it does not answer
   for a block id, because the two id spaces overlap (ITEM_FLINT and
   BLOCK_SAND are both 7). */
const char *game_item_name(uint8_t item_id);
/* Display name of whatever sits in a furnace slot, or "" when that slot
   cannot hold that id. `slot` is 0 = input, 1 = fuel, 2 = output, and it is
   part of the contract rather than a convenience: the id spaces of the three
   slots overlap (BLOCK_PLANKS and ITEM_STICK are both 6; BLOCK_WOOD and
   ITEM_IRON_INGOT are both 4), so the same number is a different item in a
   different slot. The previous version resolved this without the slot and
   ended in a catch-all "GOLD", which is why sand, cobblestone, glass and
   stone all displayed as GOLD. tests/test_furnace_labels.c pins this. */
const char *game_furnace_slot_label(int slot, uint8_t id);

/* Lets save.c look next to the executable before falling back to $HOME. */
void game_set_program_path(const char *program_path);
/* Resolved save directory (world.dat, r.*.mnr, minenano.cfg); empty string
   before the first resolve. Used as the region-store root. */
const char *game_save_dir(void);
/* Connects the world layer's section read/write hooks to the region files
   under the resolved save directory. Called by game_alloc once. */
int game_attach_storage(Game *game);
/* Closes the cached open region handle (used before process exit). */
void game_close_storage(void);
/* Tells the region layer which (seed, generator version) the resident world
   belongs to; records stamped with another key read back as missing so they
   regenerate instead of rendering another world's terrain. Called on load
   and on new world. */
void game_note_region_key(uint32_t seed, uint32_t version);

#endif
