#ifndef MINENANO_SHAPES_H
#define MINENANO_SHAPES_H

#include <stddef.h>
#include <stdint.h>

/* Block-shape module.
   Non-full-cube blocks (slabs, stairs, fences, doors, ...) need a collision
   volume that the raycaster, the player collision sweep and block targeting
   can all query from one place. This module owns that geometry and the
   solid/passable classification; it never allocates and never touches world
   state, so it is safe to call on every ray/collision step.

   The block id namespace is the stable BLOCK_* enum in game.h. Callers pass
   ids as plain uint8_t so this header stays independent of the registry. */

/* One cell-local axis-aligned collision box. Coordinates are fractions of the
   owning block cell: 0 is the low corner and 1 the high corner, so a
   well-formed box satisfies 0 <= lo < hi <= 1 on every axis. The world layer
   adds the block's integer origin (+x, +y, +z) to reach world space. */
typedef struct {
    float x0, y0, z0;
    float x1, y1, z1;
} ShapeBox;

/* Upper bound on the boxes any single block returns; the fence is the widest
   shape at three. Callers can size a stack buffer without allocating. */
#define SHAPE_MAX_BOXES 3

/* Block metadata bits consumed by the shape layer. */
#define SHAPE_META_SLAB_TOP      0x8u  /* slab: 1 selects the upper half */
#define SHAPE_META_STAIRS_FACING 0x3u  /* stairs: bits 0..1 select facing */
#define SHAPE_META_DOOR_OPEN     0x1u  /* door: 1 swings the panel sideways */
#define SHAPE_META_DOOR_UPPER    0x2u  /* door: 1 marks the upper half cell */
#define SHAPE_META_DOOR_FACING   0xCu  /* door: bits 2..3 select the hinge side */
#define SHAPE_META_SNOW_MASK     0x7u  /* snow layer: layer count minus one */

/* Coarse shape family. SHAPE_KIND_FULL is the default and the fallback for
   every id not listed in the registry, including out-of-range ids, so a bad
   id degrades to a plain cube instead of crashing. */
typedef enum {
    SHAPE_KIND_FULL = 0,   /* full cube, also BLOCK_DOUBLE_SLAB */
    SHAPE_KIND_NONE,       /* no collision volume (air, plants, fluids) */
    SHAPE_KIND_SLAB,       /* one half-height slab */
    SHAPE_KIND_STAIRS,     /* lower full slab + upper half slab */
    SHAPE_KIND_FENCE,      /* centre post + two crossing bars */
    SHAPE_KIND_DOOR,       /* thin panel on the closed or open side */
    SHAPE_KIND_BED,        /* low single box */
    SHAPE_KIND_SNOW_LAYER, /* stacked 1/8 layers from metadata */
    SHAPE_KIND_CAKE,       /* box up to y = 0.5 */
    SHAPE_KIND_TORCH,      /* thin post, non-solid */
    SHAPE_KIND_COUNT
} ShapeKind;

/* Shape family for a block id. Unknown and out-of-range ids read as
   SHAPE_KIND_FULL. Metadata never changes the family. */
int shape_kind(uint8_t block_id);

/* 1 when the block's canonical shape fills its whole cell (the default cube
   and BLOCK_DOUBLE_SLAB). Metadata independent: a fully stacked snow layer is
   still SHAPE_KIND_SNOW_LAYER and reports 0 here. */
int shape_is_full(uint8_t block_id);

/* 1 when the block contributes a collision volume. Meta is accepted for
   interface symmetry; no current shape changes solidity with metadata. Air,
   decorative plants, fluids and the torch are not solid. */
int shape_is_solid(uint8_t block_id, uint8_t meta);

/* 1 when the player moves through the block freely: air, decorative plants,
   fluids and the torch. Complementary to shape_is_solid() for this table. */
int shape_is_passable(uint8_t block_id);

/* Writes up to capacity collision boxes into out and returns how many were
   written (capacity is clamped to the shape's box count). Pass out == NULL to
   query the required count instead, in which case capacity is ignored. All
   boxes are cell-local 0..1 with lo < hi on every axis. */
int shape_boxes(uint8_t block_id, uint8_t meta, ShapeBox *out, int capacity);

/* Entry distance of a ray into one cell-local box, or a negative value when it
   misses. `ox/oy/oz` is the cell origin in world space, `px/py/pz` the ray
   origin and `dx/dy/dz` its direction; `t_from`/`t_to` bound the interval the
   caller cares about, normally the cell's own passage, so a ray already inside
   the box is not re-entered. Distances are in the direction's own units. */
float shape_box_entry(const ShapeBox *box, float ox, float oy, float oz,
                      float px, float py, float pz, float dx, float dy,
                      float dz, float t_from, float t_to);

/* 1 when the ray meets any collision box of this block inside [t_from, t_to].
   This is what makes a partial block missable: the targeting ray and the
   renderer both ask it before letting a cell stop the ray. */
int shape_ray_hits(uint8_t block_id, uint8_t meta, float ox, float oy, float oz,
                   float px, float py, float pz, float dx, float dy, float dz,
                   float t_from, float t_to);

#endif /* MINENANO_SHAPES_H */
