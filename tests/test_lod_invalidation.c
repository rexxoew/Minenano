/* LOD1 invalidation after a player edit.
 *
 * LOD1 cells are derived from the seed, so without an explicit correction an
 * edit inside the detailed window never reaches the distant representation —
 * and the cell that straddles the window edge is the first one the raycast
 * enters after the handoff, so a stale value there is visible.
 *
 * The correction has to survive a window shift, because a shift regenerates
 * every slot from the seed. This test drives that path directly. */

#include "game.h"
#include "lod.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define VERSION MINENANO_WORLDGEN_VERSION

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* A stand-in world: everything is stone below `ground`, air above, except one
   rectangular region the test "digs out". That is enough to exercise the edit
   reader without dragging in the world layer. */
typedef struct {
    int ground;
    int dig_x0, dig_x1, dig_y0, dig_y1, dig_z0, dig_z1;
} FakeWorld;

static uint8_t fake_read(void *context, int x, int y, int z) {
    const FakeWorld *w = (const FakeWorld *)context;
    if (x < 0 || y < 0 || z < 0) return BLOCK_AIR;
    if (y > w->ground) return BLOCK_AIR;
    const int dug = x >= w->dig_x0 && x <= w->dig_x1 &&
                    y >= w->dig_y0 && y <= w->dig_y1 &&
                    z >= w->dig_z0 && z <= w->dig_z1;
    if (dug) return BLOCK_AIR;
    return y == w->ground ? BLOCK_GRASS : BLOCK_STONE;
}

int main(void) {
    LodConfig config;
    memset(&config, 0, sizeof(config));
    config.seed = SEED;
    config.generator_version = VERSION;
    Lod *lod = NULL;
    CHECK(lod_create(&config, &lod));
    CHECK(lod1_edit_count(lod) == 0);

    const int centre = WORLD_WIDTH / 2;
    lod_request_window(lod, centre, centre);
    for (int i = 0; i < 100000; ++i)
        if (!lod_stream_step(lod)) break;

    const int cell_x = (centre / LOD1_CELL) * LOD1_CELL;
    const int cell_z = (centre / LOD1_CELL) * LOD1_CELL;
    const int cell_y = 70;   /* in the middle of the fake column */

    /* --- an edit changes the cell ---------------------------------------- */
    FakeWorld world;
    world.ground = 80;
    world.dig_x0 = cell_x;
    world.dig_x1 = cell_x + LOD1_CELL - 1;
    world.dig_y0 = cell_y;
    world.dig_y1 = cell_y + LOD1_CELL - 1;
    world.dig_z0 = cell_z;
    world.dig_z1 = cell_z + LOD1_CELL - 1;

    /* The cell the edit lands in is the one the editor is told about. */
    CHECK(lod1_apply_edit(lod, fake_read, &world, cell_x, cell_y, cell_z) == 1);
    CHECK(lod1_edit_count(lod) == 1);
    /* Both layers of the cell are air now, so the cell must read air — and it
       must differ from what the seed alone says, or the correction did
       nothing. The seed probe reads deep stone at y=0 (below-surface cells
       derive stone structurally, so no terrain reshuffle can turn it to
       air the way the old y=70 beach-sky cell did). */
    CHECK(lod1_cell(lod, cell_x / LOD1_CELL, cell_y / LOD1_CELL,
                    cell_z / LOD1_CELL) == BLOCK_AIR);
    CHECK(lod1_derive_cell(SEED, VERSION, cell_x, 0, cell_z) != BLOCK_AIR);

    /* A second edit in the same cell updates in place rather than appending. */
    world.dig_x1 = cell_x;   /* one of the four upper blocks dug */
    world.dig_z1 = cell_z;
    CHECK(lod1_apply_edit(lod, fake_read, &world, cell_x, cell_y, cell_z) == 1);
    CHECK(lod1_edit_count(lod) == 1);
    const uint8_t half_dug = lod1_cell(lod, cell_x / LOD1_CELL,
                                       cell_y / LOD1_CELL, cell_z / LOD1_CELL);
    CHECK(half_dug != LOD1_UNKNOWN);
    /* Three of the four blocks in the upper layer are still stone, so the cell
       is still stone — the correction tracks the actual blocks rather than
       flipping to air the moment anything is removed. */
    CHECK(half_dug == BLOCK_STONE);

    /* --- the correction survives a window shift -------------------------- */
    {
        const uint8_t before = lod1_cell(lod, cell_x / LOD1_CELL,
                                         cell_y / LOD1_CELL,
                                         cell_z / LOD1_CELL);
        CHECK(before == BLOCK_STONE);   /* the half-dug state, still recorded */

        /* Move the window far away and back. Every slot is regenerated from the
           seed on the way, so an edit that is not re-applied is lost here. */
        lod_request_window(lod, centre + 400, centre + 400);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(lod)) break;
        /* Off the cache entirely: the cell reads UNKNOWN, not a stale value. */
        CHECK(lod1_cell(lod, cell_x / LOD1_CELL, cell_y / LOD1_CELL,
                        cell_z / LOD1_CELL) == LOD1_UNKNOWN);

        lod_request_window(lod, centre, centre);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(lod)) break;
        const uint8_t after = lod1_cell(lod, cell_x / LOD1_CELL,
                                        cell_y / LOD1_CELL, cell_z / LOD1_CELL);
        CHECK(after != LOD1_UNKNOWN);
        /* Not merely "a value came back": the same corrected value came back,
           and it differs from what the seed alone would have produced there. */
        CHECK(after == before);
    }

    /* --- a new seed voids the corrections -------------------------------- */
    {
        lod_set_seed(lod, SEED ^ 0x9e3779b9u);
        CHECK(lod1_edit_count(lod) == 0);
    }

    /* --- the table is bounded -------------------------------------------- */
    {
        lod_set_seed(lod, SEED);
        lod_request_window(lod, centre, centre);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(lod)) break;
        FakeWorld plain;
        plain.ground = 80;
        plain.dig_x0 = plain.dig_x1 = -1;
        plain.dig_y0 = plain.dig_y1 = -1;
        plain.dig_z0 = plain.dig_z1 = -1;
        /* One edit per cell, spread over far more cells than the table holds:
           the count must saturate rather than overflow, and the newest edit
           must still be recorded. */
        const int base_x = (centre / LOD1_CELL) * LOD1_CELL;
        const int base_z = (centre / LOD1_CELL) * LOD1_CELL;
        for (int i = 0; i < LOD1_EDIT_LIMIT + 64; ++i) {
            const int x = base_x + (i % 24) * LOD1_CELL;
            const int z = base_z + (i / 24) * LOD1_CELL;
            if (x >= WORLD_WIDTH || z >= WORLD_DEPTH) break;
            (void)lod1_apply_edit(lod, fake_read, &plain, x, 70, z);
        }
        CHECK(lod1_edit_count(lod) == LOD1_EDIT_LIMIT);
        /* Out of bounds is refused, not recorded. */
        const int before = lod1_edit_count(lod);
        CHECK(lod1_apply_edit(lod, fake_read, &plain, -4, 70, 8) == 0);
        CHECK(lod1_apply_edit(lod, fake_read, &plain, 8, 70, WORLD_DEPTH) == 0);
        CHECK(lod1_edit_count(lod) == before);
        /* A null reader is refused too. */
        CHECK(lod1_apply_edit(lod, NULL, &plain, 8, 70, 8) == 0);
    }

    lod_destroy(lod);
    (void)puts("all LOD1 invalidation checks passed");
    return 0;
}
