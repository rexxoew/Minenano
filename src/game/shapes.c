#include "shapes.h"

#include "game.h"

/* One entry per registered block id. Designated initialisers leave every
   unlisted block at index 0 == SHAPE_KIND_FULL, which is exactly the
   "full cube by default" rule, so the table stays small and a newly added
   block is a cube until it is given a shape here. */
static const uint8_t shape_table[BLOCK_COUNT] = {
    [BLOCK_AIR] = SHAPE_KIND_NONE,
    [BLOCK_WATER] = SHAPE_KIND_NONE,
    [BLOCK_FLOWING_WATER] = SHAPE_KIND_NONE,
    [BLOCK_FLOWING_LAVA] = SHAPE_KIND_NONE,
    [BLOCK_STATIONARY_LAVA] = SHAPE_KIND_NONE,
    [BLOCK_SAPLING] = SHAPE_KIND_NONE,
    [BLOCK_BED] = SHAPE_KIND_BED,
    [BLOCK_POWERED_RAIL] = SHAPE_KIND_NONE,
    [BLOCK_DETECTOR_RAIL] = SHAPE_KIND_NONE,
    [BLOCK_COBWEB] = SHAPE_KIND_NONE,
    [BLOCK_TALL_GRASS] = SHAPE_KIND_NONE,
    [BLOCK_DEAD_BUSH] = SHAPE_KIND_NONE,
    [BLOCK_DANDELION] = SHAPE_KIND_NONE,
    [BLOCK_ROSE] = SHAPE_KIND_NONE,
    [BLOCK_BROWN_MUSHROOM] = SHAPE_KIND_NONE,
    [BLOCK_RED_MUSHROOM] = SHAPE_KIND_NONE,
    [BLOCK_SLAB] = SHAPE_KIND_SLAB,
    [BLOCK_TORCH] = SHAPE_KIND_TORCH,
    [BLOCK_WOOD_STAIRS] = SHAPE_KIND_STAIRS,
    [BLOCK_REDSTONE_WIRE] = SHAPE_KIND_NONE,
    [BLOCK_CROPS] = SHAPE_KIND_NONE,
    [BLOCK_STANDING_SIGN] = SHAPE_KIND_NONE,
    [BLOCK_WOOD_DOOR] = SHAPE_KIND_DOOR,
    [BLOCK_LADDER] = SHAPE_KIND_NONE,
    [BLOCK_RAIL] = SHAPE_KIND_NONE,
    [BLOCK_COBBLESTONE_STAIRS] = SHAPE_KIND_STAIRS,
    [BLOCK_WALL_SIGN] = SHAPE_KIND_NONE,
    [BLOCK_LEVER] = SHAPE_KIND_NONE,
    [BLOCK_STONE_PRESSURE_PLATE] = SHAPE_KIND_NONE,
    [BLOCK_IRON_DOOR] = SHAPE_KIND_DOOR,
    [BLOCK_WOOD_PRESSURE_PLATE] = SHAPE_KIND_NONE,
    [BLOCK_STONE_BUTTON] = SHAPE_KIND_NONE,
    [BLOCK_SNOW_LAYER] = SHAPE_KIND_SNOW_LAYER,
    [BLOCK_SUGAR_CANE] = SHAPE_KIND_NONE,
    [BLOCK_FENCE] = SHAPE_KIND_FENCE,
    [BLOCK_CAKE] = SHAPE_KIND_CAKE
};

/* Shared literal fractions kept in one place so the geometry reads as the
   Minecraft Beta 1.7.3 proportions it is copied from. */
#define SHAPE_HALF          0.5f
#define SHAPE_THICK_16      0.1875f  /* 3/16: door panel */
#define SHAPE_POST_MIN      0.375f   /* 6/16: fence post / bar */
#define SHAPE_POST_MAX      0.625f   /* 10/16 */
#define SHAPE_RAIL_Y0       0.375f   /* 6/16: fence bar bottom */
#define SHAPE_RAIL_Y1       0.5625f  /* 9/16: fence bar top */
#define SHAPE_BED_Y1        0.5625f  /* 9/16: bed height */
#define SHAPE_CAKE_Y1       0.5f
#define SHAPE_TORCH_MIN     0.4375f  /* 7/16 */
#define SHAPE_TORCH_MAX     0.5625f  /* 9/16 */
#define SHAPE_TORCH_Y1      0.625f   /* 10/16 */
#define SHAPE_SNOW_STEP     0.125f   /* one 1/8 layer */

int shape_kind(uint8_t block_id) {
    if (block_id >= (uint8_t)BLOCK_COUNT) return SHAPE_KIND_FULL;
    return (int)shape_table[block_id];
}

int shape_is_full(uint8_t block_id) {
    return shape_kind(block_id) == SHAPE_KIND_FULL;
}

int shape_is_solid(uint8_t block_id, uint8_t meta) {
    /* Every current shape is solid at every metadata value; the parameter is
       part of the interface so a future shape (for example an open trapdoor)
       can make solidity depend on metadata without an API break. */
    (void)meta;
    const int kind = shape_kind(block_id);
    return kind != SHAPE_KIND_NONE && kind != SHAPE_KIND_TORCH;
}

int shape_is_passable(uint8_t block_id) {
    const int kind = shape_kind(block_id);
    return kind == SHAPE_KIND_NONE || kind == SHAPE_KIND_TORCH;
}

/* Fills scratch with the block's boxes and returns the count. Scratch must
   hold at least SHAPE_MAX_BOXES entries; block_id is validated by
   shape_kind(), so an unknown id takes the full-cube default. */
static int shape_fill_boxes(uint8_t block_id, uint8_t meta, ShapeBox *scratch) {
    switch (shape_kind(block_id)) {
    case SHAPE_KIND_NONE:
        /* Air, decorative plants and fluids have no collision volume. */
        return 0;

    case SHAPE_KIND_TORCH:
        scratch[0] = (ShapeBox){SHAPE_TORCH_MIN, 0.0f, SHAPE_TORCH_MIN,
                                SHAPE_TORCH_MAX, SHAPE_TORCH_Y1, SHAPE_TORCH_MAX};
        return 1;

    case SHAPE_KIND_SLAB:
        /* Bottom half by default; metadata bit 0x8 selects the top half. */
        if (meta & SHAPE_META_SLAB_TOP) {
            scratch[0] = (ShapeBox){0.0f, SHAPE_HALF, 0.0f, 1.0f, 1.0f, 1.0f};
        } else {
            scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, SHAPE_HALF, 1.0f};
        }
        return 1;

    case SHAPE_KIND_STAIRS:
        /* Exactly two boxes: a full lower slab under a half upper slab.
           Collision is orientation independent, so every facing (metadata
           bits 0..3) returns this same pair; the renderer is free to read the
           facing bits to choose the staircase's visual orientation. */
        scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, SHAPE_HALF, 1.0f};
        scratch[1] = (ShapeBox){0.0f, SHAPE_HALF, 0.0f, 1.0f, 1.0f, SHAPE_HALF};
        return 2;

    case SHAPE_KIND_FENCE:
        /* Centre post spanning the full height, plus a bar along x and a bar
           along z that cross at the post. Three boxes total. */
        scratch[0] = (ShapeBox){SHAPE_POST_MIN, 0.0f, SHAPE_POST_MIN,
                                SHAPE_POST_MAX, 1.0f, SHAPE_POST_MAX};
        scratch[1] = (ShapeBox){0.0f, SHAPE_RAIL_Y0, SHAPE_POST_MIN,
                                1.0f, SHAPE_RAIL_Y1, SHAPE_POST_MAX};
        scratch[2] = (ShapeBox){SHAPE_POST_MIN, SHAPE_RAIL_Y0, 0.0f,
                                SHAPE_POST_MAX, SHAPE_RAIL_Y1, 1.0f};
        return 3;

    case SHAPE_KIND_DOOR:
        /* Thin panel on the closed side by default; metadata bit 0x1 opens it,
           which moves the panel to the perpendicular side. Metadata bit 0x2
           marks the upper half cell: both halves share the same box, and
           targeting is expected to use the lower half (the bit is documented
           here rather than encoded in the geometry). */
        if (meta & SHAPE_META_DOOR_OPEN) {
            scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f,
                                    SHAPE_THICK_16, 1.0f, 1.0f};
        } else {
            scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f,
                                    1.0f, 1.0f, SHAPE_THICK_16};
        }
        return 1;

    case SHAPE_KIND_BED:
        scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, SHAPE_BED_Y1, 1.0f};
        return 1;

    case SHAPE_KIND_SNOW_LAYER: {
        /* Layer count is (metadata & 7) + 1, each 1/8 high, so metadata 0 is
           0.125 and metadata 7 reaches the full block height. */
        const float height =
            (float)((meta & SHAPE_META_SNOW_MASK) + 1u) * SHAPE_SNOW_STEP;
        scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, height, 1.0f};
        return 1;
    }

    case SHAPE_KIND_CAKE:
        scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, SHAPE_CAKE_Y1, 1.0f};
        return 1;

    case SHAPE_KIND_FULL:
    default:
        scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
        return 1;
    }
}

int shape_boxes(uint8_t block_id, uint8_t meta, ShapeBox *out, int capacity) {
    ShapeBox scratch[SHAPE_MAX_BOXES];
    const int count = shape_fill_boxes(block_id, meta, scratch);
    if (out == NULL) return count;   /* size query: capacity is ignored */
    if (capacity <= 0) return 0;
    if (capacity > count) capacity = count;
    for (int i = 0; i < capacity; ++i) out[i] = scratch[i];
    return capacity;
}

