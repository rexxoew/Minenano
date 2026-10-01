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

/* True when `block` occurs somewhere inside the 2x2x2 cell whose low corner is
   (bx, by, bz). Used to prove the LOD never invents a block the detailed
   generator would not have put there. */
static int block_in_cell(uint32_t seed, uint32_t version, int bx, int by,
                         int bz, uint8_t block) {
    for (int dz = 0; dz < LOD1_CELL; ++dz) {
        for (int dy = 0; dy < LOD1_CELL; ++dy) {
            for (int dx = 0; dx < LOD1_CELL; ++dx) {
                uint8_t value = BLOCK_AIR;
                if (worldgen_block_at(seed, version, bx + dx, by + dy, bz + dz,
                                      &value) == WORLDGEN_OK &&
                    value == block)
                    return 1;
            }
        }
    }
    return 0;
}

int main(void) {
    /* --- Derivation is deterministic, seed-keyed and safe --------------- */
    {
        const uint8_t a = lod1_derive_cell(SEED, VERSION, 300, 70, 300);
        const uint8_t b = lod1_derive_cell(SEED, VERSION, 300, 70, 300);
        CHECK(a == b);

        /* A different seed must be able to change the result somewhere. */
        int differs = 0;
        for (int i = 0; i < 64 && !differs; ++i) {
            const int x = 100 + i * 11, z = 100 + i * 7;
            if (lod1_derive_cell(SEED, VERSION, x & ~1, 70, z & ~1) !=
                lod1_derive_cell(SEED ^ 0x9e3779b9u, VERSION, x & ~1, 70, z & ~1))
                differs = 1;
        }
        CHECK(differs);

        /* An unsupported generator version reports air rather than garbage. */
        CHECK(lod1_derive_cell(SEED, 999u, 300, 70, 300) == BLOCK_AIR);
        /* Out of bounds is air, never a wrapped coordinate. */
        CHECK(lod1_derive_cell(SEED, VERSION, WORLD_WIDTH - 1, 70, 10) ==
              BLOCK_AIR);
        CHECK(lod1_derive_cell(SEED, VERSION, 10, WORLD_HEIGHT - 1, 10) ==
              BLOCK_AIR);
    }

    /* --- Structural cases: below is solid, above is air ----------------- */
    {
        int saw_solid = 0, saw_air = 0;
        for (int i = 0; i < 256; ++i) {
            const int x = (i * 37) % (WORLD_WIDTH - 4);
            const int z = (i * 53) % (WORLD_DEPTH - 4);
            const int height =
                worldgen_surface_height(SEED, VERSION, x, z);
            if (height < 8) continue;
            const uint8_t below = lod1_derive_cell(SEED, VERSION, x & ~1,
                                                   (height - 6) & ~1, z & ~1);
            if (below != BLOCK_AIR && below != LOD1_UNKNOWN) saw_solid = 1;
            const int above_y = height + 24 < WORLD_HEIGHT - LOD1_CELL
                                    ? height + 24
                                    : WORLD_HEIGHT - LOD1_CELL;
            const uint8_t above = lod1_derive_cell(SEED, VERSION, x & ~1,
                                                   above_y & ~1, z & ~1);
            if (above == BLOCK_AIR) saw_air = 1;
        }
        CHECK(saw_solid);
        CHECK(saw_air);
    }

    /* --- The LOD never invents a block the detailed world lacks --------- */
    {
        int checked = 0;
        for (int i = 0; i < 400 && checked < 60; ++i) {
            const int x = (i * 37) % (WORLD_WIDTH - 4);
            const int z = (i * 53) % (WORLD_DEPTH - 4);
            const int height = worldgen_surface_height(SEED, VERSION, x, z);
            if (height < 4) continue;
            const int by = (height / LOD1_CELL) * LOD1_CELL;
            const int bx = x & ~1, bz = z & ~1;
            const uint8_t cell = lod1_derive_cell(SEED, VERSION, bx, by, bz);
            /* An air cell is legal (a tree canopy can sit above the surface
               block), and so is any block actually present in the cell. */
            CHECK(cell == BLOCK_AIR ||
                  block_in_cell(SEED, VERSION, bx, by, bz, cell));
            ++checked;
        }
        CHECK(checked > 0);
    }

    /* --- The cache reaches past the detailed window --------------------- */
    {
        LodConfig config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;
        Lod *lod = NULL;
        CHECK(lod_create(&config, &lod));
        CHECK(lod_slice_count(lod) == LOD1_SLICE_DEFAULT);

        /* Nothing is generated yet: the horizon must read UNKNOWN (haze),
           never air, or the distant view would open holes. */
        CHECK(lod1_cell(lod, 0, 0, 0) == LOD1_UNKNOWN);
        CHECK(lod_ready_chunks(lod) == 0);

        lod_request_window(lod, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
        int guard = 0;
        while (lod_pending_chunks(lod) > 0 && guard++ < 10000)
            (void)lod_stream_step(lod);
        CHECK(lod_ready_chunks(lod) == LOD1_CACHE_CHUNKS);
        CHECK(lod_pending_chunks(lod) == 0);

        /* The detailed window is 5x5 chunks = +-40 blocks. A cell 96 blocks
           from the player is therefore far outside it, and must still resolve
           from the seed alone. This is the claim the LOD exists to prove. */
        const int centre_cell_x = (WORLD_WIDTH / 2) / LOD1_CELL;
        const int centre_cell_z = (WORLD_DEPTH / 2) / LOD1_CELL;
        const int far_cell_x = centre_cell_x + (96 / LOD1_CELL);
        int resolved = 0;
        for (int cy = 20; cy < 60; ++cy) {
            const uint8_t cell =
                lod1_cell(lod, far_cell_x, cy, centre_cell_z);
            CHECK(cell != LOD1_UNKNOWN);
            if (cell != BLOCK_AIR) resolved = 1;
        }
        CHECK(resolved);   /* real terrain out there, not just air */

        /* Beyond the LOD cache itself it drops back to UNKNOWN, not air. */
        const int outside_cell_x = centre_cell_x + LOD1_CACHE_SIDE *
                                                       LOD1_CHUNK_CELLS_X + 8;
        CHECK(lod1_cell(lod, outside_cell_x, 30, centre_cell_z) ==
              LOD1_UNKNOWN);

        /* The invariant the occupancy skip rests on: a section reported empty
           must really hold nothing but air, and the probe must agree with the
           plain accessor on every cell it reports. A stale "empty" would let
           the distant DDA jump straight through a solid section — a hole in
           the horizon — so this is checked against the cell data itself, not
           against the flag's own bookkeeping. */
        {
            int empty_sections = 0, solid_sections = 0;
            for (int cy = 0; cy < LOD1_CHUNK_CELLS_Y; ++cy) {
                for (int cz = 0; cz < LOD1_CHUNK_CELLS_Z; ++cz) {
                    for (int cx = 0; cx < LOD1_CHUNK_CELLS_X; ++cx) {
                        const int gx = centre_cell_x + cx;
                        const int gz = centre_cell_z + cz;
                        int empty = 0;
                        const uint8_t value =
                            lod1_probe(lod, gx, cy, gz, &empty);
                        /* Probe and accessor must never disagree. */
                        CHECK(value == lod1_cell(lod, gx, cy, gz));
                        if (!empty) {
                            ++solid_sections;
                            continue;
                        }
                        ++empty_sections;
                        /* Every cell of the whole section must be air. */
                        const int base_y = (cy / LOD1_SECTION_CELLS) *
                                           LOD1_SECTION_CELLS;
                        for (int y = base_y;
                             y < base_y + LOD1_SECTION_CELLS; ++y) {
                            for (int z = 0; z < LOD1_CHUNK_CELLS_Z; ++z) {
                                for (int x = 0; x < LOD1_CHUNK_CELLS_X; ++x) {
                                    CHECK(lod1_cell(lod, centre_cell_x + x, y,
                                                    centre_cell_z + z) ==
                                          BLOCK_AIR);
                                }
                            }
                        }
                    }
                }
            }
            /* The surface column has both: sky above, ground below. A run that
               reported only one of them would mean the flag is constant. */
            CHECK(empty_sections > 0);
            CHECK(solid_sections > 0);
        }

        /* Memory stays bounded and reported. */
        CHECK(lod_bytes(lod) > 0);
        CHECK(lod_bytes(lod) < 4u * 1024u * 1024u);

        lod_destroy(lod);
    }

    (void)puts("all LOD1 derivation and cache checks passed");
    return 0;
}
