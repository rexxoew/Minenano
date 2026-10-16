/* Beta 1.7.3 terrain-rule gate (generator v10 rules; v11 leaves them alone
 * and adds dungeons, which this file does not measure).
 *
 * Generates whole chunk columns over a spread of the map for several seeds
 * and checks the rules v10 aligned with Beta 1.7.3's generator, as measured
 * quantities with tolerances (the census behind them is
 * tests/terrain_census.c; the Beta reference figures and their source are in
 * docs/PERF_WORLDGEN_PASS.md):
 *   - ore height ceilings (diamond/redstone 15, lapis 30, gold 31, iron 63)
 *     and mean count per chunk column within 30% of the era's;
 *   - the bedrock floor: y0 solid, y1..y4 thinning (80/60/40/20%), y5 clear;
 *   - cave lava at y <= 10, never open cave air there;
 *   - surface lava pools rare (Beta ~0.2-1% of chunks, v9 7.8%);
 *   - treeless plains, desert and tundra; sparse savanna/shrubland/swamp;
 *     forest birch near one in five and no acacia-only biome;
 *   - desert sand over sandstone, cactus and ~2 dead bushes per chunk;
 *   - cold biomes white on top, ice over their shallows.
 */
#include "game.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <string.h>

#define VERSION MINENANO_WORLDGEN_VERSION
#define SIDE 8

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static uint8_t column[WORLD_HEIGHT * 256];
static uint8_t meta[WORLD_SECTION_BLOCKS];

static uint8_t at(int lx, int y, int lz) {
    if (y < 0 || y >= WORLD_HEIGHT) return BLOCK_AIR;
    return column[(size_t)(y >> 4) * WORLD_SECTION_BLOCKS +
                  (size_t)(y & 15) * 256 + (size_t)lz * 16 + (size_t)lx];
}

static int is_wood(uint8_t b) {
    return b == BLOCK_WOOD || b == BLOCK_BIRCH_WOOD || b == BLOCK_SPRUCE_WOOD;
}

static int is_leaf(uint8_t b) {
    return b == BLOCK_LEAVES || b == BLOCK_BIRCH_LEAVES ||
           b == BLOCK_SPRUCE_LEAVES;
}

/* A trunk is a log run capped by leaves. Structure logs (village corner
   posts, cabin walls, the dead tree) carry planks, air or nothing on top,
   so they are not counted as trees. */
static int is_tree(int lx, int y, int lz) {
    int top = y;
    while (top + 1 < WORLD_HEIGHT && is_wood(at(lx, top + 1, lz))) ++top;
    return is_leaf(at(lx, top + 1, lz));
}

static const uint32_t SEEDS[] = {0x51ed2701u, 2798201826u, 12345u,
                                 0xdeadbeefu, 777u, 31337u};
#define SEED_COUNT ((int)(sizeof SEEDS / sizeof SEEDS[0]))

enum { ORE_COAL, ORE_IRON, ORE_GOLD, ORE_REDSTONE, ORE_DIAMOND, ORE_LAPIS,
       ORE_KINDS };
static const uint8_t ORE_BLOCK[ORE_KINDS] = {
    BLOCK_COAL_ORE, BLOCK_IRON_ORE, BLOCK_GOLD_ORE,
    BLOCK_REDSTONE_ORE, BLOCK_DIAMOND_ORE, BLOCK_LAPIS_ORE};
/* Beta 1.7.3 mean blocks per chunk column and height ceiling. */
static const double ORE_BETA[ORE_KINDS] = {142.0, 77.0, 8.2, 24.8, 3.1, 3.4};
static const int ORE_TOP[ORE_KINDS] = {127, 63, 31, 15, 15, 30};

int main(void) {
    long ore_n[ORE_KINDS] = {0};
    int ore_ymax[ORE_KINDS] = {0};
    long bedrock[6] = {0}, cells_y = 0;
    long chunks = 0, surface_lava_chunks = 0;
    long cave_lava_low = 0, cave_air_low = 0;
    long biome_cols[BIOME_COUNT];
    long trunks[BIOME_COUNT], birch_trunks[BIOME_COUNT];
    long desert_dead = 0, desert_cactus = 0, desert_sandstone_cols = 0;
    long desert_top_sand = 0, cold_top = 0, cold_white = 0, cold_ice = 0;
    memset(biome_cols, 0, sizeof biome_cols);
    memset(trunks, 0, sizeof trunks);
    memset(birch_trunks, 0, sizeof birch_trunks);
    for (int s = 0; s < SEED_COUNT; ++s) {
        for (int kz = 0; kz < SIDE; ++kz) {
            for (int kx = 0; kx < SIDE; ++kx) {
                const int cx = 2 + kx * (WORLD_CHUNKS_X - 4) / SIDE;
                const int cz = 2 + kz * (WORLD_CHUNKS_Z - 4) / SIDE;
                for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy)
                    CHECK(worldgen_generate_section(
                              SEEDS[s], VERSION, cx, sy, cz,
                              &column[(size_t)sy * WORLD_SECTION_BLOCKS],
                              meta) == WORLDGEN_OK);
                ++chunks;
                int surface_lava = 0;
                for (int lz = 0; lz < 16; ++lz) {
                    for (int lx = 0; lx < 16; ++lx) {
                        const int gx = cx * 16 + lx, gz = cz * 16 + lz;
                        const int h =
                            worldgen_surface_height(SEEDS[s], VERSION, gx, gz);
                        const uint8_t b =
                            worldgen_biome_at(SEEDS[s], VERSION, gx, gz);
                        ++biome_cols[b];
                        for (int y = 0; y < 6; ++y)
                            if (at(lx, y, lz) == BLOCK_BEDROCK) ++bedrock[y];
                        ++cells_y;
                        for (int y = 0; y < WORLD_HEIGHT; ++y) {
                            const uint8_t v = at(lx, y, lz);
                            for (int o = 0; o < ORE_KINDS; ++o) {
                                if (v != ORE_BLOCK[o]) continue;
                                ++ore_n[o];
                                if (y > ore_ymax[o]) ore_ymax[o] = y;
                            }
                            if (is_wood(v) && !is_wood(at(lx, y - 1, lz)) &&
                                is_tree(lx, y, lz)) {
                                ++trunks[b];
                                if (v == BLOCK_BIRCH_WOOD) ++birch_trunks[b];
                            }
                            /* Deep cave band, well under the surface. */
                            if (y >= 5 && y <= 10 && y < h - 4) {
                                if (v == BLOCK_STATIONARY_LAVA) ++cave_lava_low;
                                if (v == BLOCK_AIR) ++cave_air_low;
                            }
                            if ((v == BLOCK_STATIONARY_LAVA ||
                                 v == BLOCK_FLOWING_LAVA) &&
                                y >= h - 1 && y >= WORLD_SEA_LEVEL - 4)
                                surface_lava = 1;
                        }
                        const uint8_t top = at(lx, h, lz);
                        const uint8_t above = at(lx, h + 1, lz);
                        if (b == BIOME_DESERT) {
                            if (top == BLOCK_SAND) ++desert_top_sand;
                            for (int y = h - 10; y < h; ++y)
                                if (at(lx, y, lz) == BLOCK_SANDSTONE) {
                                    ++desert_sandstone_cols;
                                    break;
                                }
                            if (above == BLOCK_DEAD_BUSH) ++desert_dead;
                            if (above == BLOCK_CACTUS) ++desert_cactus;
                        }
                        if (b == BIOME_TAIGA || b == BIOME_TUNDRA ||
                            b == BIOME_ICE_PLAINS) {
                            if (h > WORLD_SEA_LEVEL) {
                                ++cold_top;
                                if (top == BLOCK_SNOW_BLOCK ||
                                    top == BLOCK_SNOW_LAYER ||
                                    above == BLOCK_SNOW_LAYER)
                                    ++cold_white;
                            } else if (at(lx, WORLD_SEA_LEVEL, lz) ==
                                       BLOCK_ICE) {
                                ++cold_ice;
                            }
                        }
                    }
                }
                surface_lava_chunks += surface_lava;
            }
        }
    }

    /* --- Ores: ceilings and Beta-scale counts --------------------------- */
    for (int o = 0; o < ORE_KINDS; ++o) {
        const double mean = (double)ore_n[o] / (double)chunks;
        (void)printf("ore %d: %.2f per chunk (Beta %.1f), top y %d (Beta %d)\n",
                     o, mean, ORE_BETA[o], ore_ymax[o], ORE_TOP[o]);
        CHECK(ore_ymax[o] <= ORE_TOP[o]);
        CHECK(mean >= ORE_BETA[o] * 0.7 && mean <= ORE_BETA[o] * 1.3);
    }
    /* Iron reaches the upper half of its range (v9 stopped at y 32). */
    CHECK(ore_ymax[ORE_IRON] >= 55);

    /* --- Bedrock floor -------------------------------------------------- */
    CHECK(bedrock[0] == cells_y);
    for (int y = 1; y <= 4; ++y) {
        const double share = (double)bedrock[y] / (double)cells_y;
        const double want = (double)(5 - y) / 5.0;
        CHECK(share > want - 0.05 && share < want + 0.05);
    }
    CHECK(bedrock[5] == 0);

    /* --- Cave lava and surface lava ------------------------------------- */
    (void)printf("deep caves: %ld lava, %ld air; surface lava in %.2f%% of "
                 "chunks\n", cave_lava_low, cave_air_low,
                 100.0 * (double)surface_lava_chunks / (double)chunks);
    CHECK(cave_lava_low > 0);
    /* Dungeon rooms are the only open air left down there. */
    CHECK(cave_air_low * 20 < cave_lava_low);
    CHECK(surface_lava_chunks * 100 <= chunks * 3);

    /* --- Trees by biome ------------------------------------------------- */
    {
        const double per = 256.0;
        const double plains = (double)trunks[BIOME_PLAINS] * per /
                              (double)(biome_cols[BIOME_PLAINS] + 1);
        const double desert = (double)trunks[BIOME_DESERT] * per /
                              (double)(biome_cols[BIOME_DESERT] + 1);
        const double tundra = (double)trunks[BIOME_TUNDRA] * per /
                              (double)(biome_cols[BIOME_TUNDRA] + 1);
        const double forest = (double)trunks[BIOME_FOREST] * per /
                              (double)(biome_cols[BIOME_FOREST] + 1);
        const double taiga = (double)trunks[BIOME_TAIGA] * per /
                             (double)(biome_cols[BIOME_TAIGA] + 1);
        long sparse_t = 0, sparse_c = 0;
        const int sparse[3] = {BIOME_SAVANNA, BIOME_SHRUBLAND, BIOME_SWAMP};
        for (int i = 0; i < 3; ++i) {
            sparse_t += trunks[sparse[i]];
            sparse_c += biome_cols[sparse[i]];
        }
        const double sparse_rate = (double)sparse_t * per / (double)(sparse_c + 1);
        const double birch_share =
            (double)birch_trunks[BIOME_FOREST] / (double)(trunks[BIOME_FOREST] + 1);
        (void)printf("trunks per chunk: plains %.2f desert %.2f tundra %.2f "
                     "forest %.2f (birch %.0f%%) taiga %.2f "
                     "savanna/shrub/swamp %.2f\n",
                     plains, desert, tundra, forest, 100.0 * birch_share,
                     taiga, sparse_rate);
                CHECK(plains < 0.05);
        CHECK(desert < 0.05);
        CHECK(tundra < 0.05);
        CHECK(sparse_rate < 0.3);
        CHECK(forest > 2.5);
        CHECK(taiga > 2.0);
        CHECK(birch_share > 0.12 && birch_share < 0.30);
    }

    /* --- Desert and cold ground ----------------------------------------- */
    {
        const long dcols = biome_cols[BIOME_DESERT];
        const double dead = (double)desert_dead * 256.0 / (double)(dcols + 1);
        (void)printf("desert: %.2f dead bushes, %.2f cacti per chunk; cold: "
                     "%ld/%ld white tops, %ld iced shallows\n",
                     dead, (double)desert_cactus * 256.0 / (double)(dcols + 1),
                     cold_white, cold_top, cold_ice);
        CHECK(dcols > 0);
        CHECK(desert_top_sand * 100 >= dcols * 98);
        (void)printf("desert sandstone columns %ld of %ld\n",
                     desert_sandstone_cols, dcols);
        CHECK(desert_sandstone_cols * 100 >= dcols * 85);
        CHECK(desert_cactus > 0);
        CHECK(dead >= 1.0 && dead <= 4.0);
        CHECK(cold_top > 0);
        CHECK(cold_white * 100 >= cold_top * 80);
        CHECK(cold_ice > 0);
    }
    (void)puts("all Beta 1.7.3 terrain-rule checks passed");
    return 0;
}
