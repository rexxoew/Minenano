/* Terrain census: what the generator actually puts in the world, counted.
 *
 * Generates whole chunk columns over a spread of chunks and seeds and
 * reports the numbers a Beta 1.7.3 comparison needs: biome shares, surface
 * and subsurface block per biome, ore counts per chunk with their y range,
 * the bedrock floor profile, trunks per chunk by biome and wood, ground
 * cover per biome, surface lava/water pools, cave air share, snow and ice.
 *
 * REPORT ONLY. The Beta reference numbers it is compared against live in
 * docs/PERF_WORLDGEN_PASS.md.
 *
 * Usage: terrain_census [chunks_per_side=10] [seed...]
 */
#include "game.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VERSION MINENANO_WORLDGEN_VERSION

static uint8_t column[WORLD_HEIGHT * 256];
static uint8_t meta[WORLD_SECTION_BLOCKS];

static long biome_cols[BIOME_COUNT];
static long surf[BIOME_COUNT][256];
static long sub[BIOME_COUNT][256];
static long trunks[BIOME_COUNT][256];
static long cover[BIOME_COUNT][256];
static long ore_n[256], ore_ymin[256], ore_ymax[256], ore_ysum[256];
static long bedrock_y[8], cells_y[8];
static long cave_air, cave_cells;
static long lava_surface_chunks, lava_any_chunks, water_lake_chunks;
static long chunks;

static uint8_t at(int lx, int y, int lz) {
    if (y < 0 || y >= WORLD_HEIGHT) return BLOCK_AIR;
    return column[(size_t)(y >> 4) * WORLD_SECTION_BLOCKS +
                  (size_t)(y & 15) * 256 + (size_t)lz * 16 + (size_t)lx];
}

static int is_wood(uint8_t b) {
    return b == BLOCK_WOOD || b == BLOCK_BIRCH_WOOD || b == BLOCK_SPRUCE_WOOD;
}

static int is_cover(uint8_t b) {
    return b == BLOCK_TALL_GRASS || b == BLOCK_DANDELION || b == BLOCK_ROSE ||
           b == BLOCK_BROWN_MUSHROOM || b == BLOCK_RED_MUSHROOM ||
           b == BLOCK_DEAD_BUSH || b == BLOCK_CACTUS ||
           b == BLOCK_SUGAR_CANE || b == BLOCK_PUMPKIN ||
           b == BLOCK_SNOW_LAYER;
}

static const char *name(int id) {
    switch (id) {
    case BLOCK_AIR: return "air";
    case BLOCK_GRASS: return "grass";
    case BLOCK_DIRT: return "dirt";
    case BLOCK_STONE: return "stone";
    case BLOCK_WOOD: return "oak";
    case BLOCK_BIRCH_WOOD: return "birch";
    case BLOCK_SPRUCE_WOOD: return "spruce";
    case BLOCK_SAND: return "sand";
    case BLOCK_GRAVEL: return "gravel";
    case BLOCK_SANDSTONE: return "sandstone";
    case BLOCK_SNOW_BLOCK: return "snow_block";
    case BLOCK_SNOW_LAYER: return "snow_layer";
    case BLOCK_ICE: return "ice";
    case BLOCK_CLAY: return "clay";
    case BLOCK_WATER: return "water";
    case BLOCK_COAL_ORE: return "coal";
    case BLOCK_IRON_ORE: return "iron";
    case BLOCK_GOLD_ORE: return "gold";
    case BLOCK_REDSTONE_ORE: return "redstone";
    case BLOCK_DIAMOND_ORE: return "diamond";
    case BLOCK_LAPIS_ORE: return "lapis";
    case BLOCK_TALL_GRASS: return "tallgrass";
    case BLOCK_DANDELION: return "dandelion";
    case BLOCK_ROSE: return "rose";
    case BLOCK_BROWN_MUSHROOM: return "brown_mush";
    case BLOCK_RED_MUSHROOM: return "red_mush";
    case BLOCK_DEAD_BUSH: return "deadbush";
    case BLOCK_CACTUS: return "cactus";
    case BLOCK_SUGAR_CANE: return "cane";
    case BLOCK_PUMPKIN: return "pumpkin";
    case BLOCK_COBBLESTONE: return "cobble";
    case BLOCK_PLANKS: return "planks";
    default: return NULL;
    }
}

/* Top six entries, largest first; shown entries are negated while the
   scan runs and restored at the end. */
static void print_hist(const char *label, long *h, long denom) {
    printf("    %-9s", label);
    for (int pass = 0; pass < 6; ++pass) {
        long best = 0;
        int bi = -1;
        for (int i = 0; i < 256; ++i)
            if (h[i] > best) {
                best = h[i];
                bi = i;
            }
        if (bi < 0) break;
        const char *n = name(bi);
        char buf[16];
        if (!n) {
            snprintf(buf, sizeof buf, "#%d", bi);
            n = buf;
        }
        printf(" %s %.1f%%", n, 100.0 * (double)best / (double)denom);
        h[bi] = -best;
    }
    for (int i = 0; i < 256; ++i)
        if (h[i] < 0) h[i] = -h[i];
    printf("\n");
}

int main(int argc, char **argv) {
    const int side = argc > 1 ? atoi(argv[1]) : 10;
    uint32_t seeds[16] = {0x51ed2701u, 2798201826u, 12345u, 0xdeadbeefu,
                          777u, 31337u};
    int seed_count = 6;
    if (argc > 2) {
        seed_count = 0;
        for (int i = 2; i < argc && seed_count < 16; ++i)
            seeds[seed_count++] = (uint32_t)strtoul(argv[i], NULL, 0);
    }
    for (int i = 0; i < 256; ++i) ore_ymin[i] = 999;
    for (int s = 0; s < seed_count; ++s) {
        for (int kz = 0; kz < side; ++kz) {
            for (int kx = 0; kx < side; ++kx) {
                /* Spread the sample over the whole map, 2 chunks in. */
                const int cx = 2 + kx * (WORLD_CHUNKS_X - 4) / side;
                const int cz = 2 + kz * (WORLD_CHUNKS_Z - 4) / side;
                for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy)
                    if (worldgen_generate_section(
                            seeds[s], VERSION, cx, sy, cz,
                            &column[(size_t)sy * WORLD_SECTION_BLOCKS],
                            meta) != WORLDGEN_OK)
                        return 1;
                ++chunks;
                int lava_surface = 0, lava_any = 0, lake = 0;
                for (int lz = 0; lz < 16; ++lz) {
                    for (int lx = 0; lx < 16; ++lx) {
                        const int gx = cx * 16 + lx, gz = cz * 16 + lz;
                        const int h =
                            worldgen_surface_height(seeds[s], VERSION, gx, gz);
                        const uint8_t b =
                            worldgen_biome_at(seeds[s], VERSION, gx, gz);
                        ++biome_cols[b];
                        ++surf[b][at(lx, h, lz)];
                        ++sub[b][at(lx, h - 1, lz)];
                        if (is_cover(at(lx, h + 1, lz)))
                            ++cover[b][at(lx, h + 1, lz)];
                        for (int y = 0; y < WORLD_HEIGHT; ++y) {
                            const uint8_t v = at(lx, y, lz);
                            if (y < 8) {
                                ++cells_y[y];
                                if (v == BLOCK_BEDROCK) ++bedrock_y[y];
                            }
                            if (v == BLOCK_COAL_ORE || v == BLOCK_IRON_ORE ||
                                v == BLOCK_GOLD_ORE || v == BLOCK_REDSTONE_ORE ||
                                v == BLOCK_DIAMOND_ORE || v == BLOCK_LAPIS_ORE) {
                                ++ore_n[v];
                                ore_ysum[v] += y;
                                if (y < ore_ymin[v]) ore_ymin[v] = y;
                                if (y > ore_ymax[v]) ore_ymax[v] = y;
                            }
                            if (is_wood(v) && !is_wood(at(lx, y - 1, lz)))
                                ++trunks[b][v];
                            if (y >= 5 && y <= h - 5) {
                                ++cave_cells;
                                if (v == BLOCK_AIR) ++cave_air;
                            }
                            if (v == BLOCK_STATIONARY_LAVA ||
                                v == BLOCK_FLOWING_LAVA) {
                                lava_any = 1;
                                if (y >= h - 1 && y >= WORLD_SEA_LEVEL - 4)
                                    lava_surface = 1;
                            }
                            if (v == BLOCK_WATER && y > WORLD_SEA_LEVEL)
                                lake = 1;
                        }
                    }
                }
                lava_surface_chunks += lava_surface;
                lava_any_chunks += lava_any;
                water_lake_chunks += lake;
            }
        }
    }
    long cols = 0;
    for (int b = 0; b < BIOME_COUNT; ++b) cols += biome_cols[b];
    printf("terrain census: %ld chunk columns (%d seeds)\n", chunks, seed_count);
    printf("biomes (share of columns), surface / subsurface / trunks per chunk / cover:\n");
    for (int b = 0; b < BIOME_COUNT; ++b) {
        if (!biome_cols[b]) continue;
        const double bchunks = (double)biome_cols[b] / 256.0;
        printf("  %-10s %5.1f%%\n", worldgen_biome_name((uint8_t)b),
               100.0 * (double)biome_cols[b] / (double)cols);
        print_hist("surface", surf[b], biome_cols[b]);
        print_hist("below", sub[b], biome_cols[b]);
        printf("    trunks/chunk: oak %.2f birch %.2f spruce %.2f\n",
               (double)trunks[b][BLOCK_WOOD] / bchunks,
               (double)trunks[b][BLOCK_BIRCH_WOOD] / bchunks,
               (double)trunks[b][BLOCK_SPRUCE_WOOD] / bchunks);
        print_hist("cover", cover[b], biome_cols[b]);
    }
    printf("ores per chunk column (count, y min..max, mean y):\n");
    const int ores[] = {BLOCK_COAL_ORE, BLOCK_IRON_ORE, BLOCK_GOLD_ORE,
                        BLOCK_REDSTONE_ORE, BLOCK_DIAMOND_ORE, BLOCK_LAPIS_ORE};
    for (int i = 0; i < 6; ++i) {
        const int o = ores[i];
        printf("  %-9s %7.2f  y %ld..%ld  mean %.1f\n", name(o),
               (double)ore_n[o] / (double)chunks, ore_n[o] ? ore_ymin[o] : 0,
               ore_n[o] ? ore_ymax[o] : 0,
               ore_n[o] ? (double)ore_ysum[o] / (double)ore_n[o] : 0.0);
    }
    printf("bedrock share by y:");
    for (int y = 0; y < 8; ++y)
        printf(" y%d %.0f%%", y, 100.0 * (double)bedrock_y[y] / (double)cells_y[y]);
    printf("\ncave air below surface-5: %.2f%%\n",
           100.0 * (double)cave_air / (double)cave_cells);
    printf("chunks with lava: %.1f%% (at the surface: %.1f%%), with a water "
           "lake above sea level: %.1f%%\n",
           100.0 * (double)lava_any_chunks / (double)chunks,
           100.0 * (double)lava_surface_chunks / (double)chunks,
           100.0 * (double)water_lake_chunks / (double)chunks);
    return 0;
}
