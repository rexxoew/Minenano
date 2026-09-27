#include "shapes.h"

#include "game.h"

#include <stdio.h>

/* Host check for the block-shape module. Mirrors the CHECK(condition) style of
   tests/test_world.c: the first failure prints file:line and returns 1, so a
   broken geometry or classification rule fails the build script. Links only
   shapes.c, so the module stays independent of the world/game layers. */

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* Exact float literals are used by the shape table, so a tight epsilon is
   enough; this avoids pulling in libm (fabsf) for the no -lm build line. */
#define SHAPE_EPSILON 1.0e-6f

static int nearf(float a, float b) {
    const float delta = a - b;
    return delta <= SHAPE_EPSILON && delta >= -SHAPE_EPSILON;
}

/* A box is well formed when it sits inside the unit cell and its low corner is
   strictly below its high corner on every axis. */
static int box_valid(const ShapeBox *box) {
    return box->x0 >= 0.0f && box->x1 <= 1.0f && box->x0 < box->x1 &&
           box->y0 >= 0.0f && box->y1 <= 1.0f && box->y0 < box->y1 &&
           box->z0 >= 0.0f && box->z1 <= 1.0f && box->z0 < box->z1;
}

int main(void) {
    /* --- Full cube by default, and the double slab -------------------- */
    {
        ShapeBox box;
        CHECK(shape_kind(BLOCK_STONE) == SHAPE_KIND_FULL);
        CHECK(shape_is_full(BLOCK_STONE) == 1);
        CHECK(shape_is_solid(BLOCK_STONE, 0) == 1);
        CHECK(shape_is_passable(BLOCK_STONE) == 0);
        CHECK(shape_boxes(BLOCK_STONE, 0, &box, 1) == 1);
        CHECK(nearf(box.x0, 0.0f) && nearf(box.y0, 0.0f) && nearf(box.z0, 0.0f));
        CHECK(nearf(box.x1, 1.0f) && nearf(box.y1, 1.0f) && nearf(box.z1, 1.0f));
        CHECK(shape_kind(BLOCK_DOUBLE_SLAB) == SHAPE_KIND_FULL);
        CHECK(shape_is_full(BLOCK_DOUBLE_SLAB) == 1);
        CHECK(shape_boxes(BLOCK_DOUBLE_SLAB, 0, &box, 1) == 1);
        CHECK(nearf(box.y1, 1.0f));
    }

    /* --- Slab: bottom half, metadata 0x8 selects the top half --------- */
    {
        ShapeBox boxes[SHAPE_MAX_BOXES];
        CHECK(shape_kind(BLOCK_SLAB) == SHAPE_KIND_SLAB);
        CHECK(shape_is_full(BLOCK_SLAB) == 0);
        CHECK(shape_is_solid(BLOCK_SLAB, 0) == 1);
        CHECK(shape_is_passable(BLOCK_SLAB) == 0);
        CHECK(shape_boxes(BLOCK_SLAB, 0x0, boxes, SHAPE_MAX_BOXES) == 1);
        CHECK(nearf(boxes[0].y0, 0.0f) && nearf(boxes[0].y1, 0.5f));
        CHECK(nearf(boxes[0].x1, 1.0f) && nearf(boxes[0].z1, 1.0f));
        CHECK(shape_boxes(BLOCK_SLAB, 0x8, boxes, SHAPE_MAX_BOXES) == 1);
        CHECK(nearf(boxes[0].y0, 0.5f) && nearf(boxes[0].y1, 1.0f));
        /* Bits below 0x8 do not move the slab. */
        CHECK(shape_boxes(BLOCK_SLAB, 0x7, boxes, SHAPE_MAX_BOXES) == 1);
        CHECK(nearf(boxes[0].y0, 0.0f) && nearf(boxes[0].y1, 0.5f));
    }

    /* --- Stairs: two boxes, collision independent of facing ----------- */
    {
        ShapeBox boxes[SHAPE_MAX_BOXES];
        CHECK(shape_kind(BLOCK_WOOD_STAIRS) == SHAPE_KIND_STAIRS);
        CHECK(shape_kind(BLOCK_COBBLESTONE_STAIRS) == SHAPE_KIND_STAIRS);
        CHECK(shape_is_full(BLOCK_WOOD_STAIRS) == 0);
        CHECK(shape_is_solid(BLOCK_WOOD_STAIRS, 0) == 1);
        CHECK(shape_is_passable(BLOCK_WOOD_STAIRS) == 0);
        CHECK(shape_boxes(BLOCK_WOOD_STAIRS, 0, boxes, SHAPE_MAX_BOXES) == 2);
        CHECK(nearf(boxes[0].y0, 0.0f) && nearf(boxes[0].y1, 0.5f));
        CHECK(nearf(boxes[0].z1, 1.0f));
        CHECK(nearf(boxes[1].y0, 0.5f) && nearf(boxes[1].y1, 1.0f));
        CHECK(nearf(boxes[1].z1, 0.5f));
        CHECK(shape_boxes(BLOCK_COBBLESTONE_STAIRS, 0, boxes, SHAPE_MAX_BOXES) == 2);
        /* The facing picks which half of the footprint the quarter step sits
           on: 0 = -Z, 1 = +X, 2 = +Z, 3 = -X. All four keep the same lower
           slab and the same step height; only the half moves. */
        for (uint8_t facing = 0; facing < 4; ++facing) {
            ShapeBox turned[SHAPE_MAX_BOXES];
            CHECK(shape_boxes(BLOCK_WOOD_STAIRS, facing, turned,
                              SHAPE_MAX_BOXES) == 2);
            CHECK(nearf(turned[0].y0, 0.0f) && nearf(turned[0].y1, 0.5f));
            CHECK(nearf(turned[0].x1, 1.0f) && nearf(turned[0].z1, 1.0f));
            CHECK(nearf(turned[1].y0, 0.5f) && nearf(turned[1].y1, 1.0f));
            /* The step covers exactly half the footprint. */
            CHECK(nearf((turned[1].x1 - turned[1].x0) *
                            (turned[1].z1 - turned[1].z0),
                        0.5f));
            if (facing == 0) CHECK(nearf(turned[1].z1, 0.5f));
            if (facing == 1) CHECK(nearf(turned[1].x0, 0.5f));
            if (facing == 2) CHECK(nearf(turned[1].z0, 0.5f));
            if (facing == 3) CHECK(nearf(turned[1].x1, 0.5f));
        }
        /* Two different facings must give two different steps, or the bits do
           nothing and this whole branch is decoration. */
        {
            ShapeBox straight[SHAPE_MAX_BOXES], turned[SHAPE_MAX_BOXES];
            shape_boxes(BLOCK_WOOD_STAIRS, 0, straight, SHAPE_MAX_BOXES);
            shape_boxes(BLOCK_WOOD_STAIRS, 1, turned, SHAPE_MAX_BOXES);
            CHECK(!nearf(straight[1].z1, turned[1].z1) ||
                  !nearf(straight[1].x0, turned[1].x0));
        }
    }

    /* --- Fence: centre post plus two crossing bars -------------------- */
    {
        ShapeBox boxes[SHAPE_MAX_BOXES];
        CHECK(shape_kind(BLOCK_FENCE) == SHAPE_KIND_FENCE);
        CHECK(shape_is_full(BLOCK_FENCE) == 0);
        CHECK(shape_is_solid(BLOCK_FENCE, 0) == 1);
        CHECK(shape_is_passable(BLOCK_FENCE) == 0);
        CHECK(shape_boxes(BLOCK_FENCE, 0, boxes, SHAPE_MAX_BOXES) >= 3);
        CHECK(shape_boxes(BLOCK_FENCE, 0, boxes, SHAPE_MAX_BOXES) == 3);
        CHECK(nearf(boxes[0].x0, 0.375f) && nearf(boxes[0].x1, 0.625f));
        CHECK(nearf(boxes[0].z0, 0.375f) && nearf(boxes[0].z1, 0.625f));
        CHECK(nearf(boxes[0].y0, 0.0f) && nearf(boxes[0].y1, 1.0f));
        CHECK(nearf(boxes[1].y0, 0.375f) && nearf(boxes[1].y1, 0.5625f));
        CHECK(nearf(boxes[2].y0, 0.375f) && nearf(boxes[2].y1, 0.5625f));
        CHECK(nearf(boxes[1].x0, 0.0f) && nearf(boxes[1].x1, 1.0f));
        CHECK(nearf(boxes[2].z0, 0.0f) && nearf(boxes[2].z1, 1.0f));
    }

    /* --- Door: 3/16 panel, open bit swings it, upper bit is geometry-free - */
    {
        ShapeBox closed[SHAPE_MAX_BOXES];
        ShapeBox swung[SHAPE_MAX_BOXES];
        CHECK(shape_kind(BLOCK_WOOD_DOOR) == SHAPE_KIND_DOOR);
        CHECK(shape_kind(BLOCK_IRON_DOOR) == SHAPE_KIND_DOOR);
        CHECK(shape_is_full(BLOCK_WOOD_DOOR) == 0);
        CHECK(shape_is_solid(BLOCK_WOOD_DOOR, 0) == 1);
        CHECK(shape_is_solid(BLOCK_WOOD_DOOR, SHAPE_META_DOOR_OPEN) == 1);
        CHECK(shape_is_passable(BLOCK_WOOD_DOOR) == 0);
        /* Closed: thin along z, full along x and y. */
        CHECK(shape_boxes(BLOCK_WOOD_DOOR, 0, closed, SHAPE_MAX_BOXES) == 1);
        /* The facing moves the closed panel to one of the four edges; metadata
           0 keeps the pre-facing edge (-Z), and the panel stays 3/16 thick. */
        for (uint8_t facing = 0; facing < 4; ++facing) {
            ShapeBox panel;
            shape_boxes(BLOCK_WOOD_DOOR, (uint8_t)(facing << 2), &panel, 1);
            CHECK(nearf((panel.x1 - panel.x0) * (panel.z1 - panel.z0), 0.1875f));
            if (facing == 0) CHECK(nearf(panel.z0, 0.0f));
            if (facing == 1) CHECK(nearf(panel.x1, 1.0f));
            if (facing == 2) CHECK(nearf(panel.z1, 1.0f));
            if (facing == 3) CHECK(nearf(panel.x0, 0.0f));
        }
        {
            ShapeBox a, b;
            shape_boxes(BLOCK_WOOD_DOOR, 0, &a, 1);
            shape_boxes(BLOCK_WOOD_DOOR, (uint8_t)(1u << 2), &b, 1);
            CHECK(!nearf(a.z1, b.z1) || !nearf(a.x0, b.x0));
        }        CHECK(nearf(closed[0].x0, 0.0f) && nearf(closed[0].x1, 1.0f));
        CHECK(nearf(closed[0].z0, 0.0f) && nearf(closed[0].z1, 0.1875f));
        CHECK(nearf(closed[0].z1 - closed[0].z0, 0.1875f));
        /* Open (bit 0): thin along x, full along z. */
        CHECK(shape_boxes(BLOCK_IRON_DOOR, SHAPE_META_DOOR_OPEN, swung,
                          SHAPE_MAX_BOXES) == 1);
        CHECK(nearf(swung[0].z0, 0.0f) && nearf(swung[0].z1, 1.0f));
        CHECK(nearf(swung[0].x0, 0.0f) && nearf(swung[0].x1, 0.1875f));
        CHECK(nearf(swung[0].x1 - swung[0].x0, 0.1875f));
        /* Upper-half bit (bit 1) does not alter the collision box. */
        CHECK(shape_boxes(BLOCK_WOOD_DOOR, SHAPE_META_DOOR_UPPER, swung,
                          SHAPE_MAX_BOXES) == 1);
        CHECK(nearf(swung[0].z1, closed[0].z1));
        CHECK(shape_boxes(BLOCK_WOOD_DOOR,
                          SHAPE_META_DOOR_OPEN | SHAPE_META_DOOR_UPPER, swung,
                          SHAPE_MAX_BOXES) == 1);
        CHECK(nearf(swung[0].x1, 0.1875f));
    }

    /* --- Bed and cake low boxes --------------------------------------- */
    {
        ShapeBox box;
        CHECK(shape_kind(BLOCK_BED) == SHAPE_KIND_BED);
        CHECK(shape_boxes(BLOCK_BED, 0, &box, 1) == 1);
        CHECK(nearf(box.y0, 0.0f) && nearf(box.y1, 0.5625f));
        CHECK(nearf(box.x1, 1.0f) && nearf(box.z1, 1.0f));
        CHECK(shape_is_solid(BLOCK_BED, 0) == 1);
        CHECK(shape_kind(BLOCK_CAKE) == SHAPE_KIND_CAKE);
        CHECK(shape_boxes(BLOCK_CAKE, 0, &box, 1) == 1);
        CHECK(nearf(box.y0, 0.0f) && nearf(box.y1, 0.5f));
        CHECK(nearf(box.x1, 1.0f) && nearf(box.z1, 1.0f));
    }

    /* --- Snow layer height is monotonic in metadata ------------------- */
    {
        float previous = 0.0f;
        for (int meta = 0; meta < 8; ++meta) {
            ShapeBox box;
            CHECK(shape_boxes(BLOCK_SNOW_LAYER, (uint8_t)meta, &box, 1) == 1);
            CHECK(nearf(box.y0, 0.0f));
            CHECK(box.y1 > previous);
            previous = box.y1;
        }
        ShapeBox box;
        CHECK(shape_boxes(BLOCK_SNOW_LAYER, 0, &box, 1) == 1);
        CHECK(nearf(box.y1, 0.125f));
        CHECK(shape_boxes(BLOCK_SNOW_LAYER, 7, &box, 1) == 1);
        CHECK(nearf(box.y1, 1.0f));
        CHECK(shape_is_solid(BLOCK_SNOW_LAYER, 0) == 1);
        CHECK(shape_is_passable(BLOCK_SNOW_LAYER) == 0);
    }

    /* --- Torch: thin post, explicitly not solid ----------------------- */
    {
        ShapeBox box;
        CHECK(shape_kind(BLOCK_TORCH) == SHAPE_KIND_TORCH);
        CHECK(shape_is_full(BLOCK_TORCH) == 0);
        CHECK(shape_is_solid(BLOCK_TORCH, 0) == 0);
        CHECK(shape_is_passable(BLOCK_TORCH) == 1);
        CHECK(shape_boxes(BLOCK_TORCH, 0, &box, 1) == 1);
        CHECK(nearf(box.x0, 0.4375f) && nearf(box.x1, 0.5625f));
        CHECK(nearf(box.z0, 0.4375f) && nearf(box.z1, 0.5625f));
        CHECK(nearf(box.y0, 0.0f) && nearf(box.y1, 0.625f));
    }

    /* --- Passability table -------------------------------------------- */
    {
        static const uint8_t passable[] = {
            BLOCK_AIR, BLOCK_TALL_GRASS, BLOCK_DANDELION, BLOCK_ROSE,
            BLOCK_SAPLING, BLOCK_DEAD_BUSH, BLOCK_CROPS, BLOCK_SUGAR_CANE,
            BLOCK_BROWN_MUSHROOM, BLOCK_RED_MUSHROOM, BLOCK_COBWEB,
            BLOCK_REDSTONE_WIRE, BLOCK_RAIL, BLOCK_POWERED_RAIL,
            BLOCK_DETECTOR_RAIL, BLOCK_STONE_PRESSURE_PLATE,
            BLOCK_WOOD_PRESSURE_PLATE, BLOCK_STONE_BUTTON, BLOCK_LEVER,
            BLOCK_LADDER, BLOCK_STANDING_SIGN, BLOCK_WALL_SIGN,
            BLOCK_WATER, BLOCK_FLOWING_WATER, BLOCK_STATIONARY_LAVA,
            BLOCK_FLOWING_LAVA
        };
        for (size_t i = 0; i < sizeof(passable) / sizeof(passable[0]); ++i) {
            CHECK(shape_is_passable(passable[i]) == 1);
            CHECK(shape_is_solid(passable[i], 0) == 0);
            CHECK(shape_is_full(passable[i]) == 0);
            CHECK(shape_boxes(passable[i], 0, NULL, 0) == 0);
        }
        static const uint8_t blocking[] = {
            BLOCK_STONE, BLOCK_SLAB, BLOCK_WOOD_STAIRS,
            BLOCK_COBBLESTONE_STAIRS, BLOCK_FENCE, BLOCK_WOOD_DOOR,
            BLOCK_IRON_DOOR, BLOCK_BED, BLOCK_SNOW_LAYER, BLOCK_CAKE
        };
        for (size_t i = 0; i < sizeof(blocking) / sizeof(blocking[0]); ++i) {
            CHECK(shape_is_passable(blocking[i]) == 0);
            CHECK(shape_is_solid(blocking[i], 0) == 1);
        }
    }

    /* --- Every box of every id and metadata stays inside the cell ------ */
    {
        static const uint8_t metas[] = {0, 1, 2, 3, 7, 8, 15, 255};
        /* One past BLOCK_COUNT probes the out-of-range fallback too. */
        for (int id = 0; id <= (int)BLOCK_COUNT + 4; ++id) {
            for (size_t m = 0; m < sizeof(metas) / sizeof(metas[0]); ++m) {
                ShapeBox boxes[SHAPE_MAX_BOXES];
                const int count =
                    shape_boxes((uint8_t)id, metas[m], boxes, SHAPE_MAX_BOXES);
                CHECK(count >= 0 && count <= SHAPE_MAX_BOXES);
                for (int i = 0; i < count; ++i) CHECK(box_valid(&boxes[i]));
                /* The size query agrees with the buffer query. */
                CHECK(shape_boxes((uint8_t)id, metas[m], NULL, 0) == count);
                /* Capacity is clamped, and a zero capacity writes nothing. */
                CHECK(shape_boxes((uint8_t)id, metas[m], boxes, 0) == 0);
                if (count > 0) {
                    ShapeBox first;
                    CHECK(shape_boxes((uint8_t)id, metas[m], &first, 1) == 1);
                    CHECK(box_valid(&first));
                }
            }
        }
    }

    /* --- Out-of-range ids are safe full cubes ------------------------- */
    {
        ShapeBox box;
        CHECK(shape_kind(200) == SHAPE_KIND_FULL);
        CHECK(shape_kind(255) == SHAPE_KIND_FULL);
        CHECK(shape_is_full(200) == 1);
        CHECK(shape_is_solid(200, 0) == 1);
        CHECK(shape_is_passable(200) == 0);
        CHECK(shape_boxes(200, 0, &box, 1) == 1);
        CHECK(box_valid(&box));
        CHECK(nearf(box.y1, 1.0f));
        CHECK(shape_boxes(255, 0, NULL, 0) == 1);
    }

    (void)puts("all block shape checks passed");
    return 0;
}


