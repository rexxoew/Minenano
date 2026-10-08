#include "farming.h"

#include "game.h"

#define FARM_GROW_CHANCE 35

int farm_can_till(uint8_t block_id) {
    return block_id == BLOCK_GRASS || block_id == BLOCK_DIRT;
}

uint8_t farm_till_block(uint8_t block_id) {
    return farm_can_till(block_id) ? (uint8_t)BLOCK_FARMLAND : block_id;
}

uint8_t farm_stage(uint8_t meta) {
    return (uint8_t)(meta & (FARM_STAGE_COUNT - 1));
}

int farm_is_mature(uint8_t meta) {
    return farm_stage(meta) == (FARM_STAGE_COUNT - 1);
}

uint8_t farm_grow(uint8_t meta, uint32_t roll) {
    if (meta >= FARM_STAGE_COUNT) return meta;
    if (meta < FARM_STAGE_COUNT - 1 && (roll % 100u) < FARM_GROW_CHANCE) {
        return (uint8_t)(meta + 1u);
    }
    return meta;
}

void farm_drops(uint8_t meta, uint32_t roll, uint8_t *wheat, uint8_t *seeds) {
    if (!wheat || !seeds) return;
    if (farm_is_mature(meta)) {
        *wheat = 1;
        *seeds = (uint8_t)(roll % 4u);
    } else {
        *wheat = 0;
        *seeds = (roll % 100u) < 50u ? 1u : 0u;
    }
}
