#include "worldgen.h"
#include "game.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define TEST_SEED 0x51ed2701u
#define TEST_VERSION MINENANO_WORLDGEN_VERSION

static size_t cell_index(int ly, int lz, int lx) {
    return (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
}

int main(void) {
    /* --- Same input always yields identical bytes ---------------------- */
    {
        uint8_t a[4096], b[4096], am[4096], bm[4096];
        CHECK(worldgen_generate_section(TEST_SEED, TEST_VERSION, 0, 0, 0,
                                        a, am) == WORLDGEN_OK);
        CHECK(worldgen_generate_section(TEST_SEED, TEST_VERSION, 0, 0, 0,
                                        b, bm) == WORLDGEN_OK);
        CHECK(memcmp(a, b, sizeof a) == 0);
        CHECK(memcmp(am, bm, sizeof am) == 0);
        /* Generating another chunk in between must not change the result:
           generation carries no state from the previous call. */
        uint8_t other[4096], other_meta[4096];
        CHECK(worldgen_generate_section(TEST_SEED, TEST_VERSION, 5, 2, 7,
                                        other, other_meta) == WORLDGEN_OK);
        CHECK(worldgen_generate_section(TEST_SEED, TEST_VERSION, 0, 0, 0,
                                        b, bm) == WORLDGEN_OK);
        CHECK(memcmp(a, b, sizeof a) == 0);
        CHECK(memcmp(am, bm, sizeof am) == 0);
    }

    /* --- An unsupported generator version writes nothing --------------- */
    {
        uint8_t blocks[4096], meta[4096];
        memset(blocks, 0xA5, sizeof blocks);
        memset(meta, 0x5A, sizeof meta);
        CHECK(worldgen_generate_section(TEST_SEED, 999u, 0, 0, 0, blocks,
                                        meta) == WORLDGEN_UNSUPPORTED_VERSION);
        CHECK(blocks[0] == 0xA5 && blocks[4095] == 0xA5);
        CHECK(meta[0] == 0x5A && meta[4095] == 0x5A);
        uint8_t value = 0x11;
        CHECK(worldgen_block_at(TEST_SEED, 999u, 10, 10, 10, &value) ==
              WORLDGEN_UNSUPPORTED_VERSION);
        CHECK(value == 0x11);
        /* Out-of-range coordinates are rejected, not wrapped. */
        CHECK(worldgen_generate_section(TEST_SEED, TEST_VERSION,
                                        WORLD_CHUNKS_X, 0, 0, blocks,
                                        meta) == WORLDGEN_INVALID_COORD);
        CHECK(worldgen_generate_section(TEST_SEED, TEST_VERSION, 0, 8, 0,
                                        blocks, meta) ==
              WORLDGEN_INVALID_COORD);
        CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION, -1, 10, 10,
                                &value) == WORLDGEN_INVALID_COORD);
        CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION, 10, WORLD_HEIGHT, 10,
                                &value) == WORLDGEN_INVALID_COORD);
    }

    /* --- Bedrock floor is solid and stable ----------------------------- */
    {
        uint8_t blocks[4096], meta[4096];
        CHECK(worldgen_generate_section(TEST_SEED, TEST_VERSION, 0, 0, 0,
                                        blocks, meta) == WORLDGEN_OK);
        for (int lz = 0; lz < 16; ++lz)
            for (int lx = 0; lx < 16; ++lx)
                CHECK(blocks[cell_index(0, lz, lx)] == BLOCK_BEDROCK);
        uint8_t value = 0;
        CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION, 10, 0, 10,
                                &value) == WORLDGEN_OK);
        CHECK(value == BLOCK_BEDROCK);
    }

    /* --- Height field stays in budget and shows real relief ------------ */
    {
        int peak_seen = 0, valley_seen = 0;
        for (int z = 0; z < WORLD_DEPTH; z += 7) {
            for (int x = 0; x < WORLD_WIDTH; x += 7) {
                const int height =
                    worldgen_surface_height(TEST_SEED, TEST_VERSION, x, z);
                CHECK(height >= 1 && height <= 121);
                if (height > 80) peak_seen = 1;
                if (height < WORLD_SEA_LEVEL) valley_seen = 1;
            }
        }
        CHECK(peak_seen);
        CHECK(valley_seen);
    }

    /* --- Caves exist below the surface, above the bedrock ------------- */
    {
        int cave_seen = 0;
        for (int z = 0; z < WORLD_DEPTH && !cave_seen; z += 3) {
            for (int x = 0; x < WORLD_WIDTH && !cave_seen; x += 3) {
                const int height =
                    worldgen_surface_height(TEST_SEED, TEST_VERSION, x, z);
                const int limit = height - 4 < WORLD_HEIGHT
                                      ? height - 4 : WORLD_HEIGHT;
                for (int y = 2; y < limit; ++y) {
                    uint8_t value = 0;
                    if (worldgen_block_at(TEST_SEED, TEST_VERSION, x, y, z,
                                          &value) != WORLDGEN_OK)
                        continue;
                    if (value == BLOCK_AIR) {
                        cave_seen = 1;
                        break;
                    }
                }
            }
        }
        CHECK(cave_seen);
    }

    /* --- Section output matches the oracle across chunk/region edges --- */
    {
        static const int chunks[][2] = {
            {0, 0}, {15, 15}, {16, 15}, {15, 16}, {16, 16}, {53, 53}
        };
        uint8_t blocks[4096], meta[4096];
        for (size_t c = 0; c < sizeof chunks / sizeof chunks[0]; ++c) {
            const int cx = chunks[c][0], cz = chunks[c][1];
            for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy) {
                CHECK(worldgen_generate_section(TEST_SEED, TEST_VERSION, cx,
                                                sy, cz, blocks,
                                                meta) == WORLDGEN_OK);
                for (int ly = 0; ly < 16; ++ly) {
                    const int gy = sy * 16 + ly;
                    for (int lz = 0; lz < 16; ++lz) {
                        for (int lx = 0; lx < 16; ++lx) {
                            uint8_t expected = 0;
                            CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION,
                                                    cx * 16 + lx, gy,
                                                    cz * 16 + lz,
                                                    &expected) == WORLDGEN_OK);
                            if (blocks[cell_index(ly, lz, lx)] != expected) {
                                (void)fprintf(stderr,
                                              "edge mismatch at chunk (%d,%d) "
                                              "sy %d cell (%d,%d,%d)\n",
                                              cx, cz, sy, lx, gy, lz);
                                return 1;
                            }
                        }
                    }
                }
            }
        }
    }

    /* --- Biomes are stable and each covers a wide contiguous region ---- */
    {
        int present[BIOME_COUNT];
        memset(present, 0, sizeof(present));
        for (int bz = 0; bz + 32 <= WORLD_DEPTH; bz += 32) {
            for (int bx = 0; bx + 32 <= WORLD_WIDTH; bx += 32) {
                const uint8_t first =
                    worldgen_biome_at(TEST_SEED, TEST_VERSION, bx, bz);
                int uniform = 1;
                for (int z = bz; z < bz + 32 && uniform; ++z) {
                    for (int x = bx; x < bx + 32; ++x) {
                        if (worldgen_biome_at(TEST_SEED, TEST_VERSION, x, z) !=
                            first) {
                            uniform = 0;
                            break;
                        }
                    }
                }
                if (uniform && first < BIOME_COUNT) present[first] = 1;
            }
        }
        CHECK(present[BIOME_PLAINS]);
        CHECK(present[BIOME_FOREST]);
        CHECK(present[BIOME_DESERT]);
        CHECK(present[BIOME_TAIGA]);
        /* Version 2 adds swamp, jungle, savanna, mountains, ocean and beach.
           The coastal ones are thin bands, so instead of asking for a whole
           uniform 32x32 region of each (which a 3-block-wide beach can never
           give), sample the map and require a wide spread of classes. */
        {
            int seen[BIOME_COUNT];
            memset(seen, 0, sizeof(seen));
            for (int z = 0; z < WORLD_DEPTH; z += 11) {
                for (int x = 0; x < WORLD_WIDTH; x += 11) {
                    const uint8_t biome =
                        worldgen_biome_at(TEST_SEED, TEST_VERSION, x, z);
                    CHECK(biome < BIOME_COUNT);
                    seen[biome] = 1;
                }
            }
            int distinct = 0;
            for (int i = 0; i < BIOME_COUNT; ++i) distinct += seen[i];
            CHECK(distinct >= 7);
            CHECK(seen[BIOME_OCEAN]);
            CHECK(seen[BIOME_BEACH]);
            CHECK(seen[BIOME_MOUNTAINS]);
        }
        /* Every biome has a name the HUD can print. */
        for (int i = 0; i < BIOME_COUNT; ++i)
            CHECK(worldgen_biome_name((uint8_t)i)[0] != '\0');
        /* Same global coordinates always classify the same way. */
        const uint8_t expected =
            worldgen_biome_at(TEST_SEED, TEST_VERSION, 500, 500);
        (void)worldgen_biome_at(TEST_SEED, TEST_VERSION, 597, 447);
        CHECK(worldgen_biome_at(TEST_SEED, TEST_VERSION, 500, 500) == expected);
        /* Tint tables stay distinct per biome so the renderer can shift hue. */
        CHECK(worldgen_grass_tint(BIOME_PLAINS) !=
              worldgen_grass_tint(BIOME_TAIGA));
        CHECK(worldgen_leaf_tint(BIOME_FOREST) !=
              worldgen_leaf_tint(BIOME_DESERT));
    }

    /* --- Structures: rare, deterministic, sorted, order-independent ---- */
    {
        WorldFeature a[WORLDGEN_FEATURE_LIMIT];
        WorldFeature b[WORLDGEN_FEATURE_LIMIT];
        int total = 0;
        for (int cz = 0; cz < WORLD_CHUNKS_Z; ++cz) {
            for (int cx = 0; cx < WORLD_CHUNKS_X; ++cx) {
                const size_t n = worldgen_features_for_chunk(
                    TEST_SEED, TEST_VERSION, cx, cz, a);
                CHECK(n <= WORLDGEN_FEATURE_LIMIT);
                for (size_t i = 0; i < n; ++i) {
                    /* The upper bound must be the LAST member of the FEATURE_*
                       enum, which is FEATURE_ICE_SPIKE. It used to be
                       FEATURE_RUIN, then FEATURE_OASIS, because those were
                       the last ones when this check was written, and every
                       species appended after them failed the test. There is
                       no FEATURE_COUNT sentinel to compare against, so if a
                       new species is ever appended, this line is the one that
                       has to move with it. */
                    CHECK(a[i].type >= FEATURE_TOWER &&
                          a[i].type <= FEATURE_ICE_SPIKE);
                    CHECK(worldgen_feature_span(a[i].type) >= 3);
                    CHECK(a[i].anchor_x >= 0 && a[i].anchor_x < WORLD_WIDTH);
                    CHECK(a[i].anchor_z >= 0 && a[i].anchor_z < WORLD_DEPTH);
                    if (i > 0) CHECK(a[i - 1].id < a[i].id);   /* sorted+unique */
                }
                total += (int)n;
                /* Reading a neighbour must not disturb this chunk's list. */
                if (cx + 1 < WORLD_CHUNKS_X)
                    (void)worldgen_features_for_chunk(TEST_SEED, TEST_VERSION,
                                                      cx + 1, cz, b);
                const size_t again = worldgen_features_for_chunk(
                    TEST_SEED, TEST_VERSION, cx, cz, b);
                CHECK(again == n);
                for (size_t i = 0; i < n; ++i) CHECK(b[i].id == a[i].id);
            }
        }
        /* A chunk and its X neighbour must agree about a shared feature. */
        {
            WorldFeature left[WORLDGEN_FEATURE_LIMIT];
            WorldFeature right[WORLDGEN_FEATURE_LIMIT];
            const size_t ln = worldgen_features_for_chunk(
                TEST_SEED, TEST_VERSION, 15, 15, left);
            const size_t rn = worldgen_features_for_chunk(
                TEST_SEED, TEST_VERSION, 16, 15, right);
            for (size_t i = 0; i < ln; ++i) {
                for (size_t j = 0; j < rn; ++j) {
                    if (left[i].id != right[j].id) continue;
                    CHECK(left[i].anchor_x == right[j].anchor_x);
                    CHECK(left[i].anchor_z == right[j].anchor_z);
                    CHECK(left[i].type == right[j].type);
                    CHECK(left[i].rotation == right[j].rotation);
                }
            }
        }
        /* The world must host at least one structure somewhere. */
        int any = total > 0;
        for (uint32_t s = 1; s <= 6 && !any; ++s) {
            const uint32_t probe = 0x51ed2701u + s * 2654435761u;
            for (int cz = 0; cz < WORLD_CHUNKS_Z && !any; ++cz) {
                for (int cx = 0; cx < WORLD_CHUNKS_X && !any; ++cx) {
                    if (worldgen_features_for_chunk(probe, TEST_VERSION, cx,
                                                    cz, a) > 0)
                        any = 1;
                }
            }
        }
        CHECK(any);
    }

    /* --- No tree trunk grows inside a structure footprint --------------- */
    {
        /* Structures stamp after trees and always win, so a tree anchored
           inside a tower or a house footprint would surface as timber above
           the roofline. The tree rule rejects those anchors, and this scan is
           what proves it: no wood of any species above the roof of any
           building, over the whole map and a second seed. Canopy overhang is
           ignored because leaves only fill air. */
        const uint32_t seeds[2] = {TEST_SEED, 1374496513u};
        for (size_t s = 0; s < 2; ++s) {
            for (int cz = 0; cz < WORLD_CHUNKS_Z; ++cz) {
                for (int cx = 0; cx < WORLD_CHUNKS_X; ++cx) {
                    WorldFeature list[WORLDGEN_FEATURE_LIMIT];
                    const size_t n = worldgen_features_for_chunk(
                        seeds[s], TEST_VERSION, cx, cz, list);
                    for (size_t i = 0; i < n; ++i) {
                        const int span = worldgen_feature_span(list[i].type);
                        for (int gz = list[i].anchor_z;
                             gz < list[i].anchor_z + span; ++gz) {
                            for (int gx = list[i].anchor_x;
                                 gx < list[i].anchor_x + span; ++gx) {
                                /* Buildings stand on the ground measured at
                                   their own reference column, not on this
                                   column's surface: on a slope the two differ
                                   by design, so the run is compared against
                                   the structure's floor, not the terrain's. */
                                int base_x = list[i].anchor_x;
                                int base_z = list[i].anchor_z;
                                if (list[i].type == FEATURE_TOWER) {
                                    base_x += 1;
                                    base_z += 1;
                                } else if (list[i].type == FEATURE_VILLAGE) {
                                    const int house =
                                        (gx - list[i].anchor_x >= 11 ? 1 : 0) |
                                        ((gz - list[i].anchor_z >= 11 ? 1 : 0) << 1);
                                    base_x += (house & 1) * 11 + 2;
                                    base_z += (house >> 1) * 11 + 2;
                                } else if (list[i].type == FEATURE_PYRAMID) {
                                    base_x += 3;
                                    base_z += 3;
                                } else {
                                    base_x += 2;
                                    base_z += 2;
                                }
                                const int surface = worldgen_surface_height(
                                    seeds[s], TEST_VERSION, base_x, base_z);
                                CHECK(surface >= 0);
                                /* Roof height above the structure's floor:
                                   dwellings wear a stepped pyramid roof
                                   (5x5, 3x3, cap), six over the floor. */
                                const int roof = list[i].type == FEATURE_TOWER
                                                     ? 10
                                                     : (list[i].type ==
                                                                FEATURE_VILLAGE ||
                                                        list[i].type ==
                                                                FEATURE_CABIN)
                                                           ? 6
                                                           : 3;
                                for (int gy = surface + roof + 1;
                                     gy < WORLD_HEIGHT; ++gy) {
                                    uint8_t cell = BLOCK_AIR;
                                    CHECK(worldgen_block_at(
                                              seeds[s], TEST_VERSION, gx, gy,
                                              gz, &cell) == WORLDGEN_OK);
                                    /* Every species counts: a birch trunk
                                       through a roof is just as wrong. */
                                    CHECK(cell != BLOCK_WOOD &&
                                          cell != BLOCK_BIRCH_WOOD &&
                                          cell != BLOCK_SPRUCE_WOOD);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    /* --- Living surface content (grass, flowers, cane, species) --------- */
    {
        int grass = 0, flowers = 0, cane = 0, cactus = 0, dead_bush = 0;
        int mushrooms = 0, snow = 0, ice = 0, birch = 0, spruce = 0;
        int grass_biomes[BIOME_COUNT];
        memset(grass_biomes, 0, sizeof(grass_biomes));
        /* Stride 7 over the whole map: enough columns for the rare covers
           (cane, cactus, ice) to show up without paying for every block. */
        for (int gz = 0; gz < WORLD_DEPTH; gz += 7) {
            for (int gx = 0; gx < WORLD_WIDTH; gx += 7) {
                const int surface = worldgen_surface_height(
                    TEST_SEED, TEST_VERSION, gx, gz);
                if (surface < 0) continue;
                const uint8_t biome =
                    worldgen_biome_at(TEST_SEED, TEST_VERSION, gx, gz);
                /* Snow is the surface block itself (taiga patches, mountain
                   tops), so it is counted on the surface cell. */
                {
                    uint8_t top_cell = BLOCK_AIR;
                    CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION, gx, surface,
                                            gz, &top_cell) == WORLDGEN_OK);
                    if (top_cell == BLOCK_SNOW_BLOCK) ++snow;
                }
                for (int gy = surface + 1;
                     gy <= surface + 8 && gy < WORLD_HEIGHT; ++gy) {
                    uint8_t cell = BLOCK_AIR;
                    CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION, gx, gy,
                                            gz, &cell) == WORLDGEN_OK);
                    switch (cell) {
                    case BLOCK_TALL_GRASS:
                        ++grass;
                        grass_biomes[biome] = 1;
                        break;
                    case BLOCK_DANDELION:
                    case BLOCK_ROSE: ++flowers; break;
                    case BLOCK_SUGAR_CANE: ++cane; break;
                    case BLOCK_CACTUS: ++cactus; break;
                    case BLOCK_DEAD_BUSH: ++dead_bush; break;
                    case BLOCK_BROWN_MUSHROOM:
                    case BLOCK_RED_MUSHROOM: ++mushrooms; break;
                    case BLOCK_ICE: ++ice; break;
                    case BLOCK_BIRCH_WOOD:
                    case BLOCK_BIRCH_LEAVES: ++birch; break;
                    case BLOCK_SPRUCE_WOOD:
                    case BLOCK_SPRUCE_LEAVES: ++spruce; break;
                    default: break;
                    }
                }
            }
        }
        (void)printf("living surface: grass %d flowers %d cane %d cactus %d "
                     "bush %d mushrooms %d snow %d ice %d birch %d spruce %d\n",
                     grass, flowers, cane, cactus, dead_bush, mushrooms, snow,
                     ice, birch, spruce);
        CHECK(grass > 0);
        CHECK(flowers > 0);
        CHECK(cane > 0);
        CHECK(cactus > 0);
        CHECK(dead_bush > 0);
        CHECK(mushrooms > 0);
        CHECK(snow > 0);
        CHECK(ice > 0);
        CHECK(birch > 0);
        CHECK(spruce > 0);
        /* Ground cover is a per-biome rule, not one global density. */
        {
            int covered = 0;
            for (int i = 0; i < BIOME_COUNT; ++i) covered += grass_biomes[i];
            CHECK(covered >= 3);
        }
    }

    /* --- Decoration ground compatibility (no bleed) ----------------------
       Every plant stands on Beta-compatible ground: cane on sand/dirt/
       grass, cactus on sand, soft cover on grass/dirt (desert bush on
       sand), and snow ground only in cold biomes. The rules that stamp a
       different surface over an anchor (clay blobs, lake rims) are the
       classic source; the census below pins all of them at once. */
    {
        int cane = 0, cactus = 0, snow_warm = 0;
        for (int gz = 0; gz < WORLD_DEPTH; gz += 7) {
            for (int gx = 0; gx < WORLD_WIDTH; gx += 7) {
                const int surface = worldgen_surface_height(
                    TEST_SEED, TEST_VERSION, gx, gz);
                if (surface < 0) continue;
                const uint8_t biome =
                    worldgen_biome_at(TEST_SEED, TEST_VERSION, gx, gz);
                /* Snow ground itself: cold biomes (or high mountains) only. */
                {
                    uint8_t top_cell = BLOCK_AIR;
                    CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION, gx,
                                            surface, gz,
                                            &top_cell) == WORLDGEN_OK);
                    if (top_cell == BLOCK_SNOW_BLOCK &&
                        biome != BIOME_TAIGA && biome != BIOME_TUNDRA &&
                        biome != BIOME_ICE_PLAINS &&
                        biome != BIOME_MOUNTAINS)
                        ++snow_warm;
                }
                /* Lowest decoration cell above the surface and the solid
                   ground right under its stack. */
                uint8_t deco = BLOCK_AIR;
                int deco_y = -1;
                for (int gy = surface + 1;
                     gy <= surface + 4 && gy < WORLD_HEIGHT; ++gy) {
                    uint8_t cell = BLOCK_AIR;
                    CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION, gx, gy,
                                            gz, &cell) == WORLDGEN_OK);
                    if (cell == BLOCK_AIR) continue;
                    if (cell == BLOCK_CACTUS ||
                        cell == BLOCK_SUGAR_CANE ||
                        cell == BLOCK_TALL_GRASS ||
                        cell == BLOCK_DANDELION || cell == BLOCK_ROSE ||
                        cell == BLOCK_DEAD_BUSH ||
                        cell == BLOCK_BROWN_MUSHROOM ||
                        cell == BLOCK_RED_MUSHROOM ||
                        cell == BLOCK_SNOW_LAYER) {
                        if (deco == BLOCK_AIR) {
                            deco = cell;
                            deco_y = gy;
                        }
                        continue;
                    }
                    break; /* solid above ground: not a plant stack */
                }
                if (deco == BLOCK_AIR) continue;
                uint8_t ground = BLOCK_AIR;
                CHECK(worldgen_block_at(TEST_SEED, TEST_VERSION, gx, deco_y - 1,
                                        gz, &ground) == WORLDGEN_OK);
                if (deco == BLOCK_SUGAR_CANE) {
                    ++cane;
                    CHECK(ground == BLOCK_SAND || ground == BLOCK_DIRT ||
                          ground == BLOCK_GRASS);
                } else if (deco == BLOCK_CACTUS) {
                    ++cactus;
                    CHECK(ground == BLOCK_SAND);
                } else if (deco == BLOCK_DEAD_BUSH) {
                    CHECK(ground == BLOCK_GRASS || ground == BLOCK_DIRT ||
                          ground == BLOCK_SAND);
                } else {
                    CHECK(ground == BLOCK_GRASS || ground == BLOCK_DIRT);
                }
            }
        }
        (void)printf("deco ground: cane %d cactus %d snow-warm %d\n", cane,
                     cactus, snow_warm);
        CHECK(cane > 0);
        CHECK(cactus > 0);
        CHECK(snow_warm == 0);
    }

    /* --- Generator structures: every type appears somewhere ------------ */
    {
        int types[6];
        memset(types, 0, sizeof(types));
        for (int cz = 0; cz < WORLD_CHUNKS_Z; ++cz) {
            for (int cx = 0; cx < WORLD_CHUNKS_X; ++cx) {
                WorldFeature list[WORLDGEN_FEATURE_LIMIT];
                const size_t n = worldgen_features_for_chunk(
                    TEST_SEED, TEST_VERSION, cx, cz, list);
                for (size_t i = 0; i < n; ++i)
                    if (list[i].type < 6) types[list[i].type] = 1;
            }
        }
        CHECK(types[FEATURE_TOWER]);
        CHECK(types[FEATURE_VILLAGE]);
        CHECK(types[FEATURE_CABIN]);
        CHECK(types[FEATURE_PYRAMID]);
        CHECK(types[FEATURE_RUIN]);
    }

    (void)puts("all deterministic worldgen section checks passed");
    return 0;
}
