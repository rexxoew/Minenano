/* Worldgen memo equivalence gate.
 *
 * The generator keeps four exact-key memos of pure functions (surface
 * height, biome, feature cell, tree list per chunk). A memo may only ever
 * save work: this test generates the same terrain with every memo OFF
 * (worldgen_memo_enable(0), the reference) and ON, in a scrambled visiting
 * order that keeps evicting and refilling entries across seeds, and requires
 * byte equality of
 *   - whole sections (blocks and meta), including the map-edge chunks;
 *   - LOD1 derived cells over whole columns;
 *   - single oracle cells (worldgen_block_at) at scattered coordinates.
 * Any stale or colliding entry shows up as a byte difference.
 */
#include "lod.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <string.h>

#define VERSION MINENANO_WORLDGEN_VERSION

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static uint32_t rng_state = 0x9e3779b9u;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static const uint32_t SEEDS[] = {0x51ed2701u, 2798201826u, 12345u, 0u,
                                 0xdeadbeefu, 777u};
#define SEED_COUNT ((int)(sizeof SEEDS / sizeof SEEDS[0]))

typedef struct {
    uint32_t seed;
    int cx, cz;
} Pick;

#define PICKS 96

int main(void) {
    static uint8_t ref_blocks[WORLD_SECTION_BLOCKS], ref_meta[WORLD_SECTION_BLOCKS];
    static uint8_t blocks[WORLD_SECTION_BLOCKS], meta[WORLD_SECTION_BLOCKS];
    Pick picks[PICKS];
    int n = 0;
    /* Map corners and edges first: the clamped neighbourhoods live there. */
    for (int s = 0; s < SEED_COUNT && n < PICKS; ++s) {
        const int edge[4][2] = {{0, 0}, {WORLD_CHUNKS_X - 1, 0},
                                {0, WORLD_CHUNKS_Z - 1},
                                {WORLD_CHUNKS_X - 1, WORLD_CHUNKS_Z - 1}};
        for (int e = 0; e < 4; ++e) {
            picks[n].seed = SEEDS[s];
            picks[n].cx = edge[e][0];
            picks[n].cz = edge[e][1];
            ++n;
        }
    }
    /* Then clusters of neighbours (memo hits) mixed with jumps across the
       map and across seeds (evictions and tag misses). */
    while (n < PICKS) {
        const uint32_t seed = SEEDS[rng() % SEED_COUNT];
        const int bx = (int)(rng() % (uint32_t)(WORLD_CHUNKS_X - 2));
        const int bz = (int)(rng() % (uint32_t)(WORLD_CHUNKS_Z - 2));
        for (int k = 0; k < 4 && n < PICKS; ++k) {
            picks[n].seed = seed;
            picks[n].cx = bx + (k & 1);
            picks[n].cz = bz + (k >> 1);
            ++n;
        }
    }
    /* Shuffle so ON visits in a different order than OFF. */
    for (int i = PICKS - 1; i > 0; --i) {
        const int j = (int)(rng() % (uint32_t)(i + 1));
        const Pick t = picks[i];
        picks[i] = picks[j];
        picks[j] = t;
    }
    long sections = 0, cells = 0, oracle = 0;
    for (int i = 0; i < PICKS; ++i) {
        const Pick *p = &picks[i];
        for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy) {
            worldgen_memo_enable(0);
            CHECK(worldgen_generate_section(p->seed, VERSION, p->cx, sy, p->cz,
                                            ref_blocks, ref_meta) ==
                  WORLDGEN_OK);
            worldgen_memo_enable(1);
            CHECK(worldgen_generate_section(p->seed, VERSION, p->cx, sy, p->cz,
                                            blocks, meta) == WORLDGEN_OK);
            if (memcmp(ref_blocks, blocks, sizeof blocks) != 0 ||
                memcmp(ref_meta, meta, sizeof meta) != 0) {
                fprintf(stderr, "section differs: seed %u chunk %d,%d sy %d\n",
                        p->seed, p->cx, p->cz, sy);
                return 1;
            }
            ++sections;
        }
        /* LOD1 cells over two columns of this chunk (the derivation walks
           whole stacks, which is where the tree and feature memos work). */
        for (int k = 0; k < 2; ++k) {
            const int bx = p->cx * 16 + (int)(rng() % 15u);
            const int bz = p->cz * 16 + (int)(rng() % 15u);
            const int x = bx & ~1, z = bz & ~1;
            for (int y = 0; y < WORLD_HEIGHT; y += LOD1_CELL) {
                worldgen_memo_enable(0);
                const uint8_t a = lod1_derive_cell(p->seed, VERSION, x, y, z);
                worldgen_memo_enable(1);
                const uint8_t b = lod1_derive_cell(p->seed, VERSION, x, y, z);
                if (a != b) {
                    fprintf(stderr, "lod cell differs: seed %u at %d,%d,%d\n",
                            p->seed, x, y, z);
                    return 1;
                }
                ++cells;
            }
        }
        /* Scattered oracle cells near the surface band. */
        for (int k = 0; k < 64; ++k) {
            const int x = p->cx * 16 + (int)(rng() % 16u);
            const int z = p->cz * 16 + (int)(rng() % 16u);
            const int y = 40 + (int)(rng() % 80u);
            uint8_t a = 0, b = 0;
            worldgen_memo_enable(0);
            CHECK(worldgen_block_at(p->seed, VERSION, x, y, z, &a) ==
                  WORLDGEN_OK);
            worldgen_memo_enable(1);
            CHECK(worldgen_block_at(p->seed, VERSION, x, y, z, &b) ==
                  WORLDGEN_OK);
            if (a != b) {
                fprintf(stderr, "oracle differs: seed %u at %d,%d,%d\n",
                        p->seed, x, y, z);
                return 1;
            }
            ++oracle;
        }
    }
    worldgen_memo_enable(1);
    printf("worldgen memo equivalence: %ld sections, %ld LOD cells, %ld "
           "oracle cells byte-identical memo ON vs OFF\n",
           sections, cells, oracle);
    return 0;
}
