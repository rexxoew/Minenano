#include "game.h"

#include <stdio.h>
#include <string.h>

/* Host check for the furnace slot labels — the regression this pins.
 *
 * **The bug.** `draw_furnace()` resolved a slot id through a short list of
 * block ids and then a chain of ternaries whose final `else` was "GOLD". Sand,
 * cobblestone, glass and stone are all legal furnace ids that were not in that
 * list, so all four displayed as `GOLD`: the player put sand in the input slot
 * and the panel told them it was gold.
 *
 * **Why the slot is part of the contract.** The id space is shared between
 * blocks and materials, so `BLOCK_PLANKS` and `ITEM_STICK` are both 6, and
 * `BLOCK_WOOD` and `ITEM_IRON_INGOT` are both 4. The same number is a
 * different item in a different slot, and a label that ignored the slot could
 * not be right for both. That is also why the expected strings below are
 * grouped by slot rather than by id.
 *
 * **Where the vocabulary comes from.** Each slot's accepted ids are the ones
 * its own logic in `game.c` accepts: `furnace_input_valid` for the input,
 * `furnace_fuel_ticks` for the fuel, and the smelt switch in `furnace_tick`
 * for the output. The expected names come from the game's own tables —
 * `game_block_name()` for blocks, `game_item_name()` for materials. Nothing
 * here is a second copy of a name that lives somewhere else.
 *
 * **What it refuses.** An id a slot cannot hold must have *no* label, not a
 * catch-all one. A fall-through name is exactly what produced the bug, so the
 * last block asserts that unknown ids come back empty. */

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define SLOT_INPUT 0
#define SLOT_FUEL 1
#define SLOT_OUTPUT 2

/* Same string, and never NULL. A NULL would crash the panel; an empty string
   is the honest "this slot cannot hold this id". */
static int label_is(int slot, uint8_t id, const char *want) {
    const char *got = game_furnace_slot_label(slot, id);
    return got != NULL && strcmp(got, want) == 0;
}

int main(void) {
    /* --- INPUT: the ids furnace_input_valid() accepts ------------------- */
    CHECK(label_is(SLOT_INPUT, BLOCK_IRON_ORE, "IRON ORE"));
    CHECK(label_is(SLOT_INPUT, BLOCK_GOLD_ORE, "GOLD ORE"));
    CHECK(label_is(SLOT_INPUT, BLOCK_SAND, "SAND"));
    CHECK(label_is(SLOT_INPUT, BLOCK_COBBLESTONE, "COBBLESTONE"));
    CHECK(label_is(SLOT_INPUT, BLOCK_CACTUS, "CACTUS"));
    CHECK(label_is(SLOT_INPUT, BLOCK_WOOD, "WOOD"));
    CHECK(label_is(SLOT_INPUT, ITEM_PORK, "PORK"));
    CHECK(label_is(SLOT_INPUT, ITEM_CLAY_BALL, "CLAY BALL"));

    /* --- FUEL: the ids furnace_fuel_ticks() pays for --------------------
       Note 6: `furnace_fuel_ticks` tests BLOCK_PLANKS before ITEM_STICK and
       they are the same number, so the fuel slot's 6 is planks. The label has
       to agree with the logic that consumed the fuel, not with the enum that
       happens to share the value. */
    CHECK(label_is(SLOT_FUEL, ITEM_COAL, "COAL"));
    CHECK(label_is(SLOT_FUEL, ITEM_CHARCOAL, "CHARCOAL"));
    CHECK(label_is(SLOT_FUEL, BLOCK_PLANKS, "PLANKS"));
    CHECK(label_is(SLOT_FUEL, BLOCK_WOOD, "WOOD"));
    CHECK(label_is(SLOT_FUEL, ITEM_LAVA_BUCKET, "LAVA BKT"));

    /* --- OUTPUT: the ids the smelt switch produces --------------------- */
    CHECK(label_is(SLOT_OUTPUT, ITEM_IRON_INGOT, "IRON"));
    CHECK(label_is(SLOT_OUTPUT, ITEM_GOLD_INGOT, "GOLD"));
    CHECK(label_is(SLOT_OUTPUT, BLOCK_GLASS, "GLASS"));
    CHECK(label_is(SLOT_OUTPUT, BLOCK_STONE, "STONE"));
    CHECK(label_is(SLOT_OUTPUT, ITEM_COOKED_PORK, "COOKED PK"));
    CHECK(label_is(SLOT_OUTPUT, ITEM_BRICK, "BRICK"));
    CHECK(label_is(SLOT_OUTPUT, ITEM_CHARCOAL, "CHARCOAL"));
    CHECK(label_is(SLOT_OUTPUT, ITEM_CACTUS_GREEN, "CACTUS GRN"));

    /* --- The four ids that used to collide, stated on their own --------
       The bug was precisely that these four shared one label. Asserting the
       exact names above already catches it; this block states the property
       directly, so the failure reads as the defect rather than as four
       unrelated string mismatches. */
    {
        const char *sand = game_furnace_slot_label(SLOT_INPUT, BLOCK_SAND);
        const char *cobble =
            game_furnace_slot_label(SLOT_INPUT, BLOCK_COBBLESTONE);
        const char *glass = game_furnace_slot_label(SLOT_OUTPUT, BLOCK_GLASS);
        const char *stone = game_furnace_slot_label(SLOT_OUTPUT, BLOCK_STONE);
        CHECK(sand && cobble && glass && stone);
        CHECK(sand[0] && cobble[0] && glass[0] && stone[0]);
        CHECK(strcmp(sand, "GOLD") != 0);
        CHECK(strcmp(cobble, "GOLD") != 0);
        CHECK(strcmp(glass, "GOLD") != 0);
        CHECK(strcmp(stone, "GOLD") != 0);
        CHECK(strcmp(sand, cobble) != 0);
        CHECK(strcmp(sand, glass) != 0);
        CHECK(strcmp(sand, stone) != 0);
        CHECK(strcmp(cobble, glass) != 0);
        CHECK(strcmp(cobble, stone) != 0);
        CHECK(strcmp(glass, stone) != 0);
    }

    /* --- The slot is load-bearing: 4 and 6 mean different items --------- */
    CHECK(label_is(SLOT_FUEL, 4, "WOOD"));
    CHECK(label_is(SLOT_OUTPUT, 4, "IRON"));
    CHECK(label_is(SLOT_FUEL, 6, "PLANKS"));
    CHECK(strcmp(game_furnace_slot_label(SLOT_FUEL, 4),
                 game_furnace_slot_label(SLOT_OUTPUT, 4)) != 0);

    /* --- No catch-all: an id a slot cannot hold has no label -----------
       250 is past every block and material id; 1 is a block id (grass) that
       no furnace slot accepts. Both must come back empty rather than named.
       Cobblestone is a legal INPUT and a legal fuel for nothing, which is the
       case the panel used to answer with "GOLD". */
    CHECK(label_is(SLOT_INPUT, 250, ""));
    CHECK(label_is(SLOT_FUEL, 250, ""));
    CHECK(label_is(SLOT_OUTPUT, 250, ""));
    CHECK(label_is(SLOT_INPUT, BLOCK_GRASS, ""));
    CHECK(label_is(SLOT_OUTPUT, BLOCK_DIRT, ""));
    CHECK(label_is(SLOT_FUEL, BLOCK_COBBLESTONE, ""));
    CHECK(label_is(SLOT_FUEL, BLOCK_SAND, ""));
    CHECK(label_is(SLOT_OUTPUT, BLOCK_SAND, ""));
    /* A slot index outside 0..2 is not a slot; it must not name anything. */
    CHECK(label_is(3, BLOCK_SAND, ""));
    CHECK(label_is(-1, BLOCK_SAND, ""));

    /* --- game_item_name is the material half of the label --------------
       It is keyed on the material vocabulary, so it names every ITEM_* and
       nothing past ITEM_COUNT. Note it deliberately does NOT try to answer
       for a block id: `ITEM_FLINT` and `BLOCK_SAND` are both 7, which is the
       whole reason the slot has to be part of the label contract. */
    CHECK(strcmp(game_item_name(ITEM_COAL), "COAL") == 0);
    CHECK(strcmp(game_item_name(ITEM_IRON_INGOT), "IRON") == 0);
    CHECK(strcmp(game_item_name(ITEM_FLINT), "FLINT") == 0);
    CHECK(game_item_name(ITEM_COUNT)[0] == '\0');
    CHECK(game_item_name(250)[0] == '\0');

    (void)printf("all furnace label checks passed successfully!\n");
    return 0;
}
