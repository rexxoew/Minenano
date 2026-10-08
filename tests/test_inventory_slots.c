/* Real-inventory slot pool: boundaries, merge/split, overflow.
 *
 * Pins the InvSlot[INV_SLOT_LIMIT] helpers before the Game migration uses
 * them: add 0/1/MAX-1/MAX/MAX+1, merge-then-fill order, removal across
 * slots, full-pool overflow, kind separation (BLOCK_WOOD vs ITEM_IRON_INGOT
 * share id 4), invalid kind/id no-ops, and NULL safety. Pure pool logic, no
 * world state.
 */
#include "game.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define BLOCK_STACK 99u
#define MATERIAL_STACK ((unsigned)MATERIAL_STACK_LIMIT)

static void clear_pool(InvSlot *slots) {
    memset(slots, 0, sizeof(InvSlot) * (size_t)INV_SLOT_LIMIT);
}

int main(void) {
    /* --- 1: empty pool ------------------------------------------------ */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_empty_slots(slots) == (unsigned)INV_SLOT_LIMIT);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_DIRT) == 0);
        CHECK(inv_slot_is_empty(&slots[0]) != 0);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 0, BLOCK_STACK) == 0);
        CHECK(inv_empty_slots(slots) == (unsigned)INV_SLOT_LIMIT);
        CHECK(inv_remove(slots, RECIPE_BLOCK, BLOCK_DIRT, 5) == 0);
    }

    /* --- 2: add 1 lands in the first slot ------------------------------ */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 1, BLOCK_STACK) == 0);
        CHECK(slots[0].kind == RECIPE_BLOCK);
        CHECK(slots[0].id == BLOCK_DIRT);
        CHECK(slots[0].count == 1);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_DIRT) == 1);
        CHECK(inv_empty_slots(slots) == (unsigned)(INV_SLOT_LIMIT - 1));
    }

    /* --- 3: MAX fills one slot, MAX+1 splits --------------------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 99, BLOCK_STACK) == 0);
        CHECK(slots[0].count == 99);
        CHECK(inv_empty_slots(slots) == (unsigned)(INV_SLOT_LIMIT - 1));
        /* MAX-1 more of nothing... the slot is full, so one extra splits. */
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 1, BLOCK_STACK) == 0);
        CHECK(slots[0].count == 99);
        CHECK(slots[1].kind == RECIPE_BLOCK);
        CHECK(slots[1].id == BLOCK_DIRT);
        CHECK(slots[1].count == 1);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_DIRT) == 100);
    }
    {
        /* MAX+1 in a single call splits the same way. */
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_STONE, 100, BLOCK_STACK) == 0);
        CHECK(slots[0].count == 99);
        CHECK(slots[1].count == 1);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_STONE) == 100);
    }
    {
        /* A large single add spreads over whole stacks: 300 = 99+99+99+3. */
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 300, BLOCK_STACK) == 0);
        CHECK(slots[0].count == 99);
        CHECK(slots[1].count == 99);
        CHECK(slots[2].count == 99);
        CHECK(slots[3].count == 3);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_DIRT) == 300);
    }

    /* --- 4: merge tops up before occupying ------------------------------ */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 30, BLOCK_STACK) == 0);
        /* Force a second partial stack by capping the first via removal. */
        CHECK(inv_remove(slots, RECIPE_BLOCK, BLOCK_DIRT, 10) == 10);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 50, BLOCK_STACK) == 0);
        /* 20 + 50 merged into slot 0 (70), no second slot used. */
        CHECK(slots[0].count == 70);
        CHECK(inv_slot_is_empty(&slots[1]) != 0);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 40, BLOCK_STACK) == 0);
        /* 70 + 29 fills slot 0 to 99, 11 spills into slot 1. */
        CHECK(slots[0].count == 99);
        CHECK(slots[1].count == 11);
    }

    /* --- 5: removal walks slots in order -------------------------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 100, BLOCK_STACK) == 0);
        CHECK(inv_remove(slots, RECIPE_BLOCK, BLOCK_DIRT, 40) == 40);
        CHECK(slots[0].count == 59);
        CHECK(slots[1].count == 1);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_DIRT) == 60);
        /* Removing more than held takes all and reports what it took. */
        CHECK(inv_remove(slots, RECIPE_BLOCK, BLOCK_DIRT, 1000) == 60);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_DIRT) == 0);
        CHECK(inv_empty_slots(slots) == (unsigned)INV_SLOT_LIMIT);
    }

    /* --- 6: material cap is 64, not 99 ----------------------------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_MATERIAL, ITEM_STICK, 64,
                      MATERIAL_STACK) == 0);
        CHECK(slots[0].count == 64);
        CHECK(inv_add(slots, RECIPE_MATERIAL, ITEM_STICK, 1,
                      MATERIAL_STACK) == 0);
        CHECK(slots[0].count == 64);
        CHECK(slots[1].count == 1);
        CHECK(inv_count(slots, RECIPE_MATERIAL, ITEM_STICK) == 65);
    }

    /* --- 7: full pool overflows without touching anything ---------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        for (int i = 0; i < INV_SLOT_LIMIT; ++i)
            CHECK(inv_add(slots, RECIPE_BLOCK, (uint8_t)(i + 1), 1,
                          BLOCK_STACK) == 0);
        CHECK(inv_empty_slots(slots) == 0);
        /* A new id has nowhere to go: the whole add comes back. */
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIAMOND_BLOCK, 7,
                      BLOCK_STACK) == 7);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_DIAMOND_BLOCK) == 0);
        /* An id already present still merges into its own slot. */
        CHECK(inv_add(slots, RECIPE_BLOCK, 1, 5, BLOCK_STACK) == 0);
        CHECK(slots[0].count == 6);
        CHECK(inv_count(slots, RECIPE_BLOCK, 1) == 6);
    }
    {
        /* Full of 99-stacks: even a matching id overflows. */
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        for (int i = 0; i < INV_SLOT_LIMIT; ++i)
            CHECK(inv_add(slots, RECIPE_MATERIAL, ITEM_STICK, 64,
                          MATERIAL_STACK) == 0);
        CHECK(inv_add(slots, RECIPE_MATERIAL, ITEM_STICK, 1,
                      MATERIAL_STACK) == 1);
        CHECK(inv_count(slots, RECIPE_MATERIAL, ITEM_STICK) ==
              (unsigned)INV_SLOT_LIMIT * 64u);
    }

    /* --- 8: kind separates shared ids ------------------------------------ */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        /* BLOCK_WOOD and ITEM_IRON_INGOT are both id 4. */
        CHECK(BLOCK_WOOD == ITEM_IRON_INGOT);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_WOOD, 10, BLOCK_STACK) == 0);
        CHECK(inv_add(slots, RECIPE_MATERIAL, ITEM_IRON_INGOT, 5,
                      MATERIAL_STACK) == 0);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_WOOD) == 10);
        CHECK(inv_count(slots, RECIPE_MATERIAL, ITEM_IRON_INGOT) == 5);
        CHECK(slots[0].kind == RECIPE_BLOCK);
        CHECK(slots[1].kind == RECIPE_MATERIAL);
        CHECK(inv_remove(slots, RECIPE_BLOCK, BLOCK_WOOD, 10) == 10);
        CHECK(inv_count(slots, RECIPE_MATERIAL, ITEM_IRON_INGOT) == 5);
    }

    /* --- 9: invalid kind/id/max_stack are no-ops -------------------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_TOOL, BLOCK_DIRT, 4, BLOCK_STACK) == 4);
        CHECK(inv_add(slots, 9, BLOCK_DIRT, 4, BLOCK_STACK) == 4);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_COUNT, 4, BLOCK_STACK) == 4);
        CHECK(inv_add(slots, RECIPE_MATERIAL, ITEM_COUNT, 4,
                      MATERIAL_STACK) == 4);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 4, 0) == 4);
        CHECK(inv_empty_slots(slots) == (unsigned)INV_SLOT_LIMIT);
        CHECK(inv_count(slots, RECIPE_TOOL, BLOCK_DIRT) == 0);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_COUNT) == 0);
        CHECK(inv_remove(slots, RECIPE_TOOL, BLOCK_DIRT, 4) == 0);
        CHECK(inv_remove(slots, RECIPE_BLOCK, BLOCK_COUNT, 4) == 0);
    }

    /* --- 10: clear_slot and NULL safety ----------------------------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 10, BLOCK_STACK) == 0);
        inv_clear_slot(slots, 0);
        CHECK(inv_slot_is_empty(&slots[0]) != 0);
        CHECK(inv_count(slots, RECIPE_BLOCK, BLOCK_DIRT) == 0);
        CHECK(inv_empty_slots(slots) == (unsigned)INV_SLOT_LIMIT);
        /* Out-of-range clears do nothing. */
        inv_clear_slot(slots, -1);
        inv_clear_slot(slots, INV_SLOT_LIMIT);
        inv_clear_slot(NULL, 0);
        CHECK(inv_slot_is_empty(NULL) != 0);
        CHECK(inv_empty_slots(NULL) == 0);
        CHECK(inv_count(NULL, RECIPE_BLOCK, BLOCK_DIRT) == 0);
        CHECK(inv_add(NULL, RECIPE_BLOCK, BLOCK_DIRT, 3, BLOCK_STACK) == 3);
        CHECK(inv_remove(NULL, RECIPE_BLOCK, BLOCK_DIRT, 3) == 0);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 0, BLOCK_STACK) == 0);
        CHECK(inv_remove(slots, RECIPE_BLOCK, BLOCK_DIRT, 0) == 0);
    }

    /* --- 11: room is merge space plus empty slots -------------------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_room(slots, RECIPE_BLOCK, BLOCK_DIRT, BLOCK_STACK) ==
              (unsigned)INV_SLOT_LIMIT * BLOCK_STACK);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 100, BLOCK_STACK) == 0);
        /* One 99-stack, one 1-stack, 34 empties: 98 + 34x99. */
        CHECK(inv_room(slots, RECIPE_BLOCK, BLOCK_DIRT, BLOCK_STACK) ==
              98u + 34u * BLOCK_STACK);
        /* Another id sees only the empty slots. */
        CHECK(inv_room(slots, RECIPE_BLOCK, BLOCK_STONE, BLOCK_STACK) ==
              34u * BLOCK_STACK);
        CHECK(inv_room(slots, RECIPE_MATERIAL, ITEM_STICK, MATERIAL_STACK) ==
              34u * MATERIAL_STACK);
        CHECK(inv_room(NULL, RECIPE_BLOCK, BLOCK_DIRT, BLOCK_STACK) == 0);
        CHECK(inv_room(slots, RECIPE_TOOL, BLOCK_DIRT, BLOCK_STACK) == 0);
        CHECK(inv_room(slots, RECIPE_BLOCK, BLOCK_COUNT, BLOCK_STACK) == 0);
        CHECK(inv_room(slots, RECIPE_BLOCK, BLOCK_DIRT, 0) == 0);
    }

    /* --- 12: transfer moves, merges, stops at the cap, refuses a foreign
           stack; swap exchanges exactly ------------------------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        CHECK(inv_stack_limit(RECIPE_BLOCK) == BLOCK_STACK);
        CHECK(inv_stack_limit(RECIPE_MATERIAL) == MATERIAL_STACK);
        CHECK(inv_stack_limit(RECIPE_TOOL) == 1);

        /* Move a whole stack into an empty slot. */
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 40, BLOCK_STACK) == 0);
        CHECK(inv_transfer(slots, 0, 5, 40, BLOCK_STACK) == 40);
        CHECK(slots[0].count == 0);
        CHECK(slots[5].kind == RECIPE_BLOCK && slots[5].id == BLOCK_DIRT);
        CHECK(slots[5].count == 40);
        /* Move less than the stack: the source keeps the remainder. */
        CHECK(inv_transfer(slots, 5, 6, 15, BLOCK_STACK) == 15);
        CHECK(slots[5].count == 25 && slots[6].count == 15);

        /* Two full-ish stacks of one id: 90 + 95 = 99 + 86. */
        clear_pool(slots);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 90, BLOCK_STACK) == 0);
        CHECK(inv_add(slots, RECIPE_BLOCK, BLOCK_DIRT, 95, BLOCK_STACK) == 0);
        CHECK(slots[0].count == BLOCK_STACK && slots[1].count == 86);
        /* A full target takes nothing. */
        CHECK(inv_transfer(slots, 1, 0, 10, BLOCK_STACK) == 0);
        CHECK(slots[0].count == BLOCK_STACK && slots[1].count == 86);
        /* A partial target takes only what fits: 99 - 86 = 13. */
        CHECK(inv_transfer(slots, 0, 1, BLOCK_STACK, BLOCK_STACK) == 13);
        CHECK(slots[0].count == 86 && slots[1].count == BLOCK_STACK);
        /* A different kind in the way refuses: the caller swaps instead. */
        CHECK(inv_add(slots, RECIPE_MATERIAL, ITEM_STICK, 3,
                      MATERIAL_STACK) == 0);
        CHECK(slots[2].kind == RECIPE_MATERIAL && slots[2].id == ITEM_STICK);
        CHECK(inv_transfer(slots, 0, 2, 1, BLOCK_STACK) == 0);
        CHECK(slots[2].count == 3 && slots[0].count == 86);
        /* Swap exchanges the two slots exactly. */
        {
            const uint8_t kind = slots[0].kind;
            const uint8_t id = slots[0].id;
            const uint8_t count = slots[0].count;
            inv_swap_slots(slots, 0, 2);
            CHECK(slots[2].kind == kind && slots[2].id == id);
            CHECK(slots[2].count == count);
            CHECK(slots[0].kind == RECIPE_MATERIAL);
            CHECK(slots[0].id == ITEM_STICK && slots[0].count == 3);
            inv_swap_slots(slots, 0, 2);       /* swapping back is exact too */
            CHECK(slots[0].count == count && slots[2].count == 3);
        }
        /* Invalid calls are all no-ops returning 0. */
        CHECK(inv_transfer(slots, -1, 0, 1, BLOCK_STACK) == 0);
        CHECK(inv_transfer(slots, 0, INV_SLOT_LIMIT, 1, BLOCK_STACK) == 0);
        CHECK(inv_transfer(slots, 3, 3, 1, BLOCK_STACK) == 0);
        CHECK(inv_transfer(slots, 0, 1, 0, BLOCK_STACK) == 0);
        CHECK(inv_transfer(slots, 0, 1, 1, 0) == 0);
        CHECK(inv_transfer(slots, 5, 3, 1, BLOCK_STACK) == 0);  /* src empty */
        CHECK(inv_transfer(NULL, 0, 1, 1, BLOCK_STACK) == 0);
        inv_swap_slots(NULL, 0, 1);
        inv_swap_slots(slots, -1, 2);
        inv_swap_slots(slots, 0, INV_SLOT_LIMIT);
        inv_swap_slots(slots, 2, 2);
    }

    /* --- 13: tools live in slots with per-slot wear ---------------------- */
    {
        InvSlot slots[INV_SLOT_LIMIT];
        clear_pool(slots);
        const uint8_t wood_pick =
            TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD);
        const uint8_t iron_pick =
            TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_IRON);
        /* A fresh tool stocks at full durability, count 1, never merging. */
        CHECK(inv_add(slots, RECIPE_TOOL, wood_pick, 1, 1) == 0);
        CHECK(slots[0].count == 1);
        CHECK(slots[0].durability == (unsigned)PICKAXE_WOOD_DURABILITY);
        CHECK(inv_add(slots, RECIPE_TOOL, wood_pick, 1, 1) == 0);
        CHECK(slots[1].count == 1);   /* second tool: its own slot */
        CHECK(slots[1].durability == (unsigned)PICKAXE_WOOD_DURABILITY);
        CHECK(inv_count(slots, RECIPE_TOOL, wood_pick) == 2);
        /* Bad packings store nothing. */
        CHECK(inv_add(slots, RECIPE_TOOL, TOOL_OUTPUT(TOOL_NONE, 1), 1, 1)
              == 1);
        CHECK(inv_add(slots, RECIPE_TOOL,
                      TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_TIER_COUNT), 1,
                      1) == 1);
        CHECK(inv_empty_slots(slots) == (unsigned)(INV_SLOT_LIMIT - 2));
        /* MOVE carries the wear along; two identical tools refuse to merge. */
        slots[0].durability = 17;
        CHECK(inv_transfer(slots, 0, 5, 1, 1) == 1);
        CHECK(slots[5].durability == 17 && slots[0].count == 0);
        CHECK(inv_transfer(slots, 5, 1, 1, 1) == 0);
        CHECK(slots[5].count == 1 && slots[1].count == 1);
        /* Swap exchanges wear exactly (the verb layer swaps twins on MOVE). */
        inv_swap_slots(slots, 5, 1);
        CHECK(slots[1].durability == 17);
        CHECK(slots[5].durability == (unsigned)PICKAXE_WOOD_DURABILITY);
        /* Removal takes whole tools; room counts empty slots for tools. */
        CHECK(inv_remove(slots, RECIPE_TOOL, wood_pick, 1) == 1);
        CHECK(inv_count(slots, RECIPE_TOOL, wood_pick) == 1);
        CHECK(inv_room(slots, RECIPE_TOOL, iron_pick, 1) ==
              (unsigned)(INV_SLOT_LIMIT - 1));
        inv_clear_slot(slots, 1);
        CHECK(slots[1].durability == 0);
    }

    (void)puts("all inventory-slot checks passed successfully!");
    return 0;
}
