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

static int shape_box_none(ShapeBox *scratch) {
    (void)scratch;
    /* Air, decorative plants and fluids have no collision volume. */
    return 0;
}

static int shape_box_torch(ShapeBox *scratch) {
    scratch[0] = (ShapeBox){SHAPE_TORCH_MIN, 0.0f, SHAPE_TORCH_MIN,
                            SHAPE_TORCH_MAX, SHAPE_TORCH_Y1, SHAPE_TORCH_MAX};
    return 1;
}

static int shape_box_slab(ShapeBox *scratch, uint8_t meta) {
    /* Bottom half by default; metadata bit 0x8 selects the top half. */
    if (meta & SHAPE_META_SLAB_TOP) {
        scratch[0] = (ShapeBox){0.0f, SHAPE_HALF, 0.0f, 1.0f, 1.0f, 1.0f};
    } else {
        scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, SHAPE_HALF, 1.0f};
    }
    return 1;
}

static int shape_box_stairs(ShapeBox *scratch, uint8_t meta) {
    /* Two boxes: a full lower slab, and a half-height quarter step that
       occupies ONE half of the footprint. Which half is the metadata's
       facing (bits 0..1), read counter-clockwise seen from above:
         0 = -Z, 1 = +X, 2 = +Z, 3 = -X.
       Collision, the gameplay crosshair and the renderer all read these
       same boxes, so honouring the bits here is what makes a turned
       staircase correct in all three at once.
       NOTE: nothing writes these bits yet — placement stores metadata 0 and
       worldgen places no stairs — so every staircase in the world today is
       facing 0. This is the model being right, not a visible fix. */
    scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, SHAPE_HALF, 1.0f};
    switch (meta & SHAPE_META_STAIRS_FACING) {
    case 1:   /* step on the +X half */
        scratch[1] = (ShapeBox){SHAPE_HALF, SHAPE_HALF, 0.0f,
                                1.0f, 1.0f, 1.0f};
        break;
    case 2:   /* step on the +Z half */
        scratch[1] = (ShapeBox){0.0f, SHAPE_HALF, SHAPE_HALF,
                                1.0f, 1.0f, 1.0f};
        break;
    case 3:   /* step on the -X half */
        scratch[1] = (ShapeBox){0.0f, SHAPE_HALF, 0.0f,
                                SHAPE_HALF, 1.0f, 1.0f};
        break;
    default:  /* 0: step on the -Z half */
        scratch[1] = (ShapeBox){0.0f, SHAPE_HALF, 0.0f,
                                1.0f, 1.0f, SHAPE_HALF};
        break;
    }
    return 2;
}

static int shape_box_fence(ShapeBox *scratch) {
    /* Centre post spanning the full height, plus a bar along x and a bar
       along z that cross at the post. Three boxes total. */
    scratch[0] = (ShapeBox){SHAPE_POST_MIN, 0.0f, SHAPE_POST_MIN,
                            SHAPE_POST_MAX, 1.0f, SHAPE_POST_MAX};
    scratch[1] = (ShapeBox){0.0f, SHAPE_RAIL_Y0, SHAPE_POST_MIN,
                            1.0f, SHAPE_RAIL_Y1, SHAPE_POST_MAX};
    scratch[2] = (ShapeBox){SHAPE_POST_MIN, SHAPE_RAIL_Y0, 0.0f,
                            SHAPE_POST_MAX, SHAPE_RAIL_Y1, 1.0f};
    return 3;
}

static int shape_box_door(ShapeBox *scratch, uint8_t meta) {
    /* Thin panel against one edge of the cell. The facing (bits 2..3)
       selects the edge the CLOSED panel sits on, counter-clockwise seen
       from above: 0 = -Z, 1 = +X, 2 = +Z, 3 = -X. Open (bit 0) swings the
       panel onto the perpendicular edge on the same side, which is what
       leaves a doorway a body can walk through.
       Metadata 0 is the pre-facing behaviour: the closed panel on -Z. */
    const int facing = (int)((meta & SHAPE_META_DOOR_FACING) >> 2);
    const int panel_along_x =
        (meta & SHAPE_META_DOOR_OPEN) ? (facing == 0 || facing == 2)
                                      : (facing == 1 || facing == 3);
    const int far_edge = (facing == 1 || facing == 2);
    if (panel_along_x) {
        scratch[0] = far_edge
            ? (ShapeBox){1.0f - SHAPE_THICK_16, 0.0f, 0.0f,
                         1.0f, 1.0f, 1.0f}
            : (ShapeBox){0.0f, 0.0f, 0.0f, SHAPE_THICK_16, 1.0f, 1.0f};
    } else {
        scratch[0] = far_edge
            ? (ShapeBox){0.0f, 0.0f, 1.0f - SHAPE_THICK_16,
                         1.0f, 1.0f, 1.0f}
            : (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, 1.0f, SHAPE_THICK_16};
    }
    return 1;
}

static int shape_box_bed(ShapeBox *scratch) {
    scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, SHAPE_BED_Y1, 1.0f};
    return 1;
}

static int shape_box_snow_layer(ShapeBox *scratch, uint8_t meta) {
    /* Layer count is (metadata & 7) + 1, each 1/8 high, so metadata 0 is
       0.125 and metadata 7 reaches the full block height. */
    const float height =
        (float)((meta & SHAPE_META_SNOW_MASK) + 1u) * SHAPE_SNOW_STEP;
    scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, height, 1.0f};
    return 1;
}

static int shape_box_cake(ShapeBox *scratch) {
    scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, SHAPE_CAKE_Y1, 1.0f};
    return 1;
}

static int shape_box_full(ShapeBox *scratch) {
    scratch[0] = (ShapeBox){0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
    return 1;
}

/* Fills scratch with the block's boxes and returns the count. Scratch must
   hold at least SHAPE_MAX_BOXES entries; block_id is validated by
   shape_kind(), so an unknown id takes the full-cube default. */
static int shape_fill_boxes(uint8_t block_id, uint8_t meta, ShapeBox *scratch) {
    switch (shape_kind(block_id)) {
    case SHAPE_KIND_NONE:       return shape_box_none(scratch);
    case SHAPE_KIND_TORCH:      return shape_box_torch(scratch);
    case SHAPE_KIND_SLAB:       return shape_box_slab(scratch, meta);
    case SHAPE_KIND_STAIRS:     return shape_box_stairs(scratch, meta);
    case SHAPE_KIND_FENCE:      return shape_box_fence(scratch);
    case SHAPE_KIND_DOOR:       return shape_box_door(scratch, meta);
    case SHAPE_KIND_BED:        return shape_box_bed(scratch);
    case SHAPE_KIND_SNOW_LAYER: return shape_box_snow_layer(scratch, meta);
    case SHAPE_KIND_CAKE:       return shape_box_cake(scratch);
    case SHAPE_KIND_FULL:
    default:                    return shape_box_full(scratch);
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

float shape_box_entry(const ShapeBox *box, float ox, float oy, float oz,
                      float px, float py, float pz, float dx, float dy,
                      float dz, float t_from, float t_to) {
    const float lo[3] = {ox + box->x0, oy + box->y0, oz + box->z0};
    const float hi[3] = {ox + box->x1, oy + box->y1, oz + box->z1};
    const float o[3] = {px, py, pz};
    const float d[3] = {dx, dy, dz};
    float tmin = -1.0e30f, tmax = 1.0e30f;
    for (int axis = 0; axis < 3; ++axis) {
        if (d[axis] == 0.0f) {
            /* Parallel to this slab: inside it for the whole ray, or never. */
            if (o[axis] < lo[axis] || o[axis] > hi[axis]) return -1.0f;
            continue;
        }
        float near_t = (lo[axis] - o[axis]) / d[axis];
        float far_t = (hi[axis] - o[axis]) / d[axis];
        if (near_t > far_t) {
            const float swap = near_t;
            near_t = far_t;
            far_t = swap;
        }
        if (near_t > tmin) tmin = near_t;
        if (far_t < tmax) tmax = far_t;
        if (tmin > tmax) return -1.0f;
    }
    if (tmin < t_from || tmin > t_to) return -1.0f;
    return tmin;
}

int shape_ray_hits(uint8_t block_id, uint8_t meta, float ox, float oy, float oz,
                   float px, float py, float pz, float dx, float dy, float dz,
                   float t_from, float t_to) {
    ShapeBox boxes[SHAPE_MAX_BOXES];
    const int count = shape_boxes(block_id, meta, boxes, SHAPE_MAX_BOXES);
    for (int i = 0; i < count; ++i)
        if (shape_box_entry(&boxes[i], ox, oy, oz, px, py, pz, dx, dy, dz,
                            t_from, t_to) >= 0.0f)
            return 1;
    return 0;
}

