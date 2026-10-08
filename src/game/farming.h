#ifndef MINENANO_FARMING_H
#define MINENANO_FARMING_H

/*
 * Pure wheat-farming rules, independent of Game state and of the renderer.
 * Everything here is a side-effect-free function over plain integers, so the
 * rules can be exercised on the host without a world.
 *
 * Block ids passed to farm_can_till()/farm_till_block() are the BLOCK_*
 * constants from game.h (BLOCK_GRASS = 1, BLOCK_DIRT = 2, BLOCK_CROPS = 59,
 * BLOCK_FARMLAND = 60). farming.c includes game.h only to read those names;
 * it never calls game or renderer functions.
 *
 * A crop stores its growth stage in the block metadata byte. This module
 * treats the whole byte as the crop stage: callers must only pass BLOCK_CROPS
 * metadata in and must write back exactly what farm_grow() returns
 * (meta = farm_grow(meta, roll)). High bits are NOT preserved on purpose.
 * Values with no stage (>= FARM_STAGE_COUNT) belong to some other block, so
 * farm_grow() returns them untouched.
 */

#include <stdint.h>

#define FARM_STAGE_COUNT 8

/* 1 when the block can be turned into farmland with a hoe, 0 otherwise. */
int farm_can_till(uint8_t block_id);

/* BLOCK_FARMLAND when farm_can_till() holds, otherwise the input block id. */
uint8_t farm_till_block(uint8_t block_id);

/* Growth stage of a crop metadata byte, always 0..FARM_STAGE_COUNT-1. */
uint8_t farm_stage(uint8_t meta);

/* 1 when the crop is fully grown (stage 7), 0 otherwise. */
int farm_is_mature(uint8_t meta);

/* Advances the crop by one stage when roll % 100 < 35, never past stage 7.
   Deterministic: the same (meta, roll) always yields the same result. A meta
   that is not a crop stage (>= FARM_STAGE_COUNT) is returned unchanged. */
uint8_t farm_grow(uint8_t meta, uint32_t roll);

/* Harvest yields, deterministic in roll.
   Mature (stage 7): wheat is always 1 (mature wheat never fails its roll),
   seeds = roll % 4 (0..3).
   Immature: wheat = 0, seeds = (roll % 100 < 50) ? 1 : 0. */
void farm_drops(uint8_t meta, uint32_t roll, uint8_t *wheat, uint8_t *seeds);

#endif
