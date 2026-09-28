/* LOD2 occupancy census (investigation only — NOT registered in the suite).
 *
 * Question: what would a cheaper LOD2 representation/traversal skip? Counts,
 * never mechanisms. No src/ file is modified; this links lod.c/lod2.c (which
 * carry the derivation), world.c and worldgen.c (the voxel oracle).
 *
 * Per LOD2 cell (4x4x4 blocks = 8 LOD1 sub-cells = 64 voxels), over full
 * 7x7 windows at several centres:
 *  1. material histogram (air/solid/water) at LOD2 granularity;
 *  2. sub-cell occupancy distribution (k of 8 LOD1 sub-cells non-air);
 *  3. empty-section fractions at 16^3 (current), 8^3 and 4^3 granularity
 *     (skip-pool comparison for finer flags);
 *  4. per-column max occupied LOD2-cell Y + fraction of cells strictly
 *     above it (sky certifiable WITHOUT probing — the probe-skip pool);
 *  5. voxel truth subsample: true solid fraction inside cells that read
 *     solid at LOD2 (coarseness waste), via the worldgen oracle.
 *
 * All outputs are counts. The design decision lives in
 * docs/LOD2_CENSUS_REPORT.md, not here. */

#include "game.h"
#include "lod.h"
#include "lod2.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define VERSION MINENANO_WORLDGEN_VERSION

#define MAX_CX (WORLD_WIDTH / LOD2_CELL)
#define MAX_CY (WORLD_HEIGHT / LOD2_CELL)
#define MAX_CZ (WORLD_DEPTH / LOD2_CELL)

static int is_solid_id(uint8_t id) {
    return id != BLOCK_AIR && id != LOD2_UNKNOWN;
}

int main(void) {
    static const int centres[][2] = {{432, 432}, {64, 64}, {800, 800}};
    const int ncentres = (int)(sizeof(centres) / sizeof(centres[0]));

    long long cells_total = 0, cells_air = 0, cells_solid = 0,
              cells_water = 0;
    /* Sub-cell occupancy: hist[k] = LOD2 cells with k of 8 sub-cells solid
       (water counts as occupied for traversal: it stops the walk). */
    long long sub_hist[9];
    memset(sub_hist, 0, sizeof(sub_hist));
    /* Section granularity pools: sections fully air at each size. */
    long long sec16_total = 0, sec16_empty = 0;
    long long sec8_total = 0, sec8_empty = 0;
    long long sec4_total = 0, sec4_empty = 0;
    /* Column max: maxcol[x][z] over the union of windows (cells are a pure
       function of seed, so windows agree where they overlap). */
    static int8_t colmax[MAX_CX][MAX_CZ];
    static uint8_t colseen[MAX_CX][MAX_CZ];
    /* Above-max sky fraction needs per-window resident reads; accumulate
       sky cells and total cells over drained windows. */
    long long win_cells = 0, win_sky = 0;

    for (int w = 0; w < ncentres; ++w) {
        Lod2 *lod2 = NULL;
        Lod2Config config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;
        if (!lod2_create(&config, &lod2)) return 1;
        lod2_request_window(lod2, centres[w][0], centres[w][1]);
        for (int k = 0; k < 100000; ++k)
            if (!lod2_stream_step(lod2)) break;
        if (lod2_pending_chunks(lod2) != 0) {
            fputs("window did not drain\n", stderr);
            return 1;
        }
        for (int cz = 0; cz < MAX_CZ; ++cz) {
            for (int cx = 0; cx < MAX_CX; ++cx) {
                int col_max = -1;
                for (int cy = 0; cy < MAX_CY; ++cy) {
                    const uint8_t v =
                        lod2_cell(lod2, cx, cy, cz);
                    if (v == LOD2_UNKNOWN) continue;
                    ++cells_total;
                    if (v == BLOCK_AIR) ++cells_air;
                    else if (v == BLOCK_WATER ||
                             v == BLOCK_FLOWING_WATER)
                        ++cells_water;
                    else
                        ++cells_solid;
                    if (is_solid_id(v)) {
                        if (cy > col_max) col_max = cy;
                        /* Sub-cell census via pure LOD1 derivation. */
                        int k = 0;
                        for (int dy = 0; dy < 2; ++dy)
                            for (int dz = 0; dz < 2; ++dz)
                                for (int dx = 0; dx < 2; ++dx) {
                                    const uint8_t s = lod1_derive_cell(
                                        SEED, VERSION,
                                        cx * LOD2_CELL + dx * LOD1_CELL,
                                        cy * LOD2_CELL + dy * LOD1_CELL,
                                        cz * LOD2_CELL + dz * LOD1_CELL);
                                    if (s != BLOCK_AIR) ++k;
                                }
                        if (k >= 0 && k <= 8) ++sub_hist[k];
                    }
                }
                if (col_max >= 0) {
                    if (!colseen[cx][cz] || col_max > colmax[cx][cz]) {
                        colmax[cx][cz] = (int8_t)col_max;
                        colseen[cx][cz] = 1;
                    }
                }
                /* Above-max sky in this window (resident reads only). */
                for (int cy = 0; cy < MAX_CY; ++cy) {
                    const uint8_t v = lod2_cell(lod2, cx, cy, cz);
                    if (v == LOD2_UNKNOWN) continue;
                    ++win_cells;
                    if (v == BLOCK_AIR && cy > col_max) ++win_sky;
                }
            }
        }
        lod2_destroy(lod2);
    }

    /* Section granularity ALIGNED to the chunk grid (the sweep above was
       dropped): 16^3 chunk sections, their eight 8^3 halves and 4^3
       eighths. Nested single pass over ~120 aligned sections. */
    {
        int n16 = 0, e16 = 0, n8 = 0, e8 = 0, n4 = 0, e4 = 0;
        for (int czb = 0; czb + 16 <= MAX_CZ && n16 < 130; czb += 37) {
            for (int cxb = 0; cxb + 16 <= MAX_CX && n16 < 130; cxb += 41) {
                for (int cyb = 0; cyb + 16 <= MAX_CY && n16 < 130;
                     cyb += 16) {
                    int empty16 = 1;
                    for (int s8 = 0; s8 < 8; ++s8) {
                        const int ox =
                            cxb + (s8 & 1) * 8;
                        const int oy =
                            cyb + ((s8 >> 1) & 1) * 8;
                        const int oz =
                            czb + ((s8 >> 2) & 1) * 8;
                        int empty8 = 1;
                        for (int s4 = 0; s4 < 8; ++s4) {
                            const int qx =
                                ox + (s4 & 1) * 4;
                            const int qy =
                                oy + ((s4 >> 1) & 1) * 4;
                            const int qz =
                                oz + ((s4 >> 2) & 1) * 4;
                            int empty4 = 1;
                            for (int z = qz; z < qz + 4 && empty4;
                                 ++z)
                                for (int x = qx; x < qx + 4 && empty4;
                                     ++x)
                                    for (int y = qy; y < qy + 4 && empty4;
                                         ++y)
                                        if (lod2_derive_cell(
                                                SEED, VERSION,
                                                x * LOD2_CELL,
                                                y * LOD2_CELL,
                                                z * LOD2_CELL) !=
                                            BLOCK_AIR) {
                                            empty4 = 0;
                                            break;
                                        }
                            ++n4;
                            if (empty4) ++e4;
                            else empty8 = 0;
                        }
                        ++n8;
                        if (empty8) ++e8;
                        else empty16 = 0;
                    }
                    ++n16;
                    if (empty16) ++e16;
                }
            }
        }
        printf("aligned sections: 16^3 %d/%d empty (%.2f%%), 8^3 %d/%d "
               "(%.2f%%), 4^3 %d/%d (%.2f%%)\n",
               e16, n16,
               n16 ? 100.0 * (double)e16 / (double)n16 : 0.0, e8, n8,
               n8 ? 100.0 * (double)e8 / (double)n8 : 0.0, e4, n4,
               n4 ? 100.0 * (double)e4 / (double)n4 : 0.0);
        sec16_total = n16;
        sec16_empty = e16;
        sec8_total = n8;
        sec8_empty = e8;
        sec4_total = n4;
        sec4_empty = e4;
    }

    /* Voxel truth subsample: true solid fraction inside solid LOD2 cells. */
    {
        long long vox_total = 0, vox_solid = 0;
        int sampled = 0;
        for (int cz = 8; cz < MAX_CZ - 8 && sampled < 500; cz += 29) {
            for (int cx = 8; cx < MAX_CX - 8 && sampled < 500; cx += 31) {
                for (int cy = 0; cy < MAX_CY && sampled < 500; cy += 3) {
                    const uint8_t v = lod2_derive_cell(
                        SEED, VERSION, cx * LOD2_CELL, cy * LOD2_CELL,
                        cz * LOD2_CELL);
                    if (v == BLOCK_AIR) continue;
                    ++sampled;
                    for (int dz = 0; dz < LOD2_CELL; ++dz)
                        for (int dx = 0; dx < LOD2_CELL; ++dx)
                            for (int dy = 0; dy < LOD2_CELL; ++dy) {
                                uint8_t b = BLOCK_AIR;
                                if (worldgen_block_at(
                                        SEED, VERSION,
                                        cx * LOD2_CELL + dx,
                                        cy * LOD2_CELL + dy,
                                        cz * LOD2_CELL + dz,
                                        &b) != WORLDGEN_OK)
                                    continue;
                                ++vox_total;
                                if (b != BLOCK_AIR) ++vox_solid;
                            }
                }
            }
        }
        printf("voxel truth: %d solid cells sampled, %lld/%lld voxels "
               "solid (%.1f%%)\n",
               sampled, vox_solid, vox_total,
               vox_total ? 100.0 * (double)vox_solid / (double)vox_total
                         : 0.0);
    }

    printf("volume: %lld cells: air %lld (%.1f%%) solid %lld (%.1f%%) "
           "water %lld (%.1f%%)\n",
           cells_total, cells_air,
           cells_total ? 100.0 * (double)cells_air / (double)cells_total
                       : 0.0,
           cells_solid,
           cells_total ? 100.0 * (double)cells_solid / (double)cells_total
                       : 0.0,
           cells_water,
           cells_total ? 100.0 * (double)cells_water / (double)cells_total
                       : 0.0);
    printf("sub-cell occupancy (k of 8 non-air) over %lld solid cells:\n",
           cells_solid);
    for (int k = 0; k <= 8; ++k)
        printf("  k=%d: %lld (%.1f%%)\n", k, sub_hist[k],
               cells_solid ? 100.0 * (double)sub_hist[k] /
                                 (double)cells_solid
                           : 0.0);
    printf("section pools: 16^3 %lld/%lld empty (%.2f%%), 8^3 %lld/%lld "
           "(%.2f%%), 4^3 %lld/%lld (%.2f%%)\n",
           sec16_empty, sec16_total,
           sec16_total ? 100.0 * (double)sec16_empty / (double)sec16_total
                       : 0.0,
           sec8_empty, sec8_total,
           sec8_total ? 100.0 * (double)sec8_empty / (double)sec8_total
                       : 0.0,
           sec4_empty, sec4_total,
           sec4_total ? 100.0 * (double)sec4_empty / (double)sec4_total
                       : 0.0);
    printf("above-max sky: %lld/%lld resident cells (%.1f%%)\n", win_sky,
           win_cells,
           win_cells ? 100.0 * (double)win_sky / (double)win_cells : 0.0);
    {
        long long cols = 0, maxsum = 0;
        int maxmax = 0;
        for (int z = 0; z < MAX_CZ; ++z)
            for (int x = 0; x < MAX_CX; ++x)
                if (colseen[x][z]) {
                    ++cols;
                    maxsum += colmax[x][z];
                    if (colmax[x][z] > maxmax) maxmax = colmax[x][z];
                }
        printf("columns: %lld seen, mean max %.2f cells, max max %d "
               "(of %d)\n",
               cols,
               cols ? (double)maxsum / (double)cols : 0.0, maxmax,
               MAX_CY);
    }
    puts("census done");
    return 0;
}
