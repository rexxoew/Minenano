/* LOD2 determinism + streaming contract (Fase 6-7).
 *
 * The distant-visual level is only trustworthy if a cell is a pure function
 * of (seed, generator version, coordinates): no generation order, window
 * path, eviction or reload may influence it. This proves that directly:
 * every resident cell must equal the pure lod2_derive_cell oracle no matter
 * how the cache got there, several window paths must converge on identical
 * bytes, and an evict/reload cycle must restore identical bytes.
 *
 * Links lod.c (which carries lod2), world.c and worldgen.c. No renderer, no
 * game state, no disk. */

#include "game.h"
#include "lod.h"
#include "lod2.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define SEED2 0x12345678u
#define VERSION MINENANO_WORLDGEN_VERSION

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* FNV-1a over opaque bytes: order-sensitive, deterministic, no tables. */
static uint32_t hash_bytes(uint32_t hash, const uint8_t *data, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        hash ^= data[i];
        hash *= 16777619u;
    }
    return hash;
}

static void drain(Lod2 *lod2) {
    for (int k = 0; k < 100000; ++k)
        if (!lod2_stream_step(lod2)) break;
}

/* Hash of the whole resident content plus window placement: two caches with
   the same bytes in different slots must NOT compare equal, so the slot
   coordinates join the hash. Reached only through public probes (what the
   renderer sees), never through internals. */
static uint32_t content_hash(const Lod2 *lod2) {
    uint32_t hash = 2166136261u;
    const int max_cx = WORLD_WIDTH / LOD2_CELL;
    const int max_cz = WORLD_DEPTH / LOD2_CELL;
    const int max_cy = WORLD_HEIGHT / LOD2_CELL;
    for (int cz = 0; cz < max_cz; ++cz) {
        for (int cx = 0; cx < max_cx; ++cx) {
            /* Column hash folded with coordinates (cheap order check). */
            uint32_t col = 2166136261u;
            col = hash_bytes(col, (const uint8_t *)&cx, sizeof(cx));
            col = hash_bytes(col, (const uint8_t *)&cz, sizeof(cz));
            for (int cy = 0; cy < max_cy; ++cy)
                col = hash_bytes(col,
                                 &(uint8_t){lod2_cell(lod2, cx, cy, cz)}, 1);
            hash ^= col;
            hash *= 16777619u;
        }
    }
    return hash;
}

int main(void) {
    /* --- 1. aggregation unit rule ------------------------------------- */
    {
        uint8_t air[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        CHECK(lod2_derive_from_lod1(air) == BLOCK_AIR);
        uint8_t water[8];
        for (int i = 0; i < 8; ++i) water[i] = BLOCK_WATER;
        CHECK(lod2_derive_from_lod1(water) == BLOCK_WATER);
        /* Solid majority wins. */
        uint8_t mix[8] = {BLOCK_STONE, BLOCK_STONE, BLOCK_STONE,
                          BLOCK_GRASS, BLOCK_AIR, BLOCK_AIR,
                          BLOCK_AIR, BLOCK_AIR};
        CHECK(lod2_derive_from_lod1(mix) == BLOCK_STONE);
        /* Tie: lowest id wins (deterministic, no hash, no rand). */
        uint8_t tie[8] = {BLOCK_GRASS, BLOCK_DIRT, BLOCK_AIR, BLOCK_AIR,
                          BLOCK_AIR, BLOCK_AIR, BLOCK_AIR, BLOCK_AIR};
        CHECK(lod2_derive_from_lod1(tie) ==
              (BLOCK_GRASS < BLOCK_DIRT ? BLOCK_GRASS : BLOCK_DIRT));
        /* One solid among water: shore reads as shore, not sea. */
        uint8_t shore[8] = {BLOCK_WATER, BLOCK_WATER, BLOCK_WATER,
                            BLOCK_WATER, BLOCK_WATER, BLOCK_WATER,
                            BLOCK_WATER, BLOCK_SAND};
        CHECK(lod2_derive_from_lod1(shore) == BLOCK_SAND);
        /* UNKNOWN (gap) inputs are ignored, never invented. */
        uint8_t gap[8] = {LOD2_UNKNOWN, LOD2_UNKNOWN, LOD2_UNKNOWN,
                          LOD2_UNKNOWN, LOD2_UNKNOWN, LOD2_UNKNOWN,
                          LOD2_UNKNOWN, BLOCK_STONE};
        CHECK(lod2_derive_from_lod1(gap) == BLOCK_STONE);
        uint8_t all_gap[8];
        for (int i = 0; i < 8; ++i) all_gap[i] = LOD2_UNKNOWN;
        CHECK(lod2_derive_from_lod1(all_gap) == BLOCK_AIR);
    }

    /* --- 2. fast contract: stone/air/water only, from heights --------- */
    {
        /* The fast derivation never answers leaves, wood, sand or anything
           else the oracle used to resolve: height rules only. Scan wide and
           require every cell to be one of the three. */
        int checked = 0, differ_with_seed = 0;
        for (int z = 0; z < WORLD_DEPTH - LOD2_CELL; z += 37) {
            for (int x = 0; x < WORLD_WIDTH - LOD2_CELL; x += 41) {
                for (int y = 0; y < WORLD_HEIGHT - LOD2_CELL; y += 7) {
                    const uint8_t v =
                        lod2_derive_cell(SEED, VERSION, x, y, z);
                    CHECK(v == BLOCK_STONE || v == BLOCK_AIR ||
                          v == BLOCK_WATER);
                    if (v != lod2_derive_cell(SEED2, VERSION, x, y, z))
                        ++differ_with_seed;
                    ++checked;
                }
            }
        }
        (void)fprintf(stderr, "fast contract: %d cells, %d differ with seed\n",
                      checked, differ_with_seed);
        CHECK(checked > 0 && differ_with_seed > 0);
        /* Deep below the surface reads stone; open sea reads water; high
           above the relief reads air. Heights come straight from the
           generator, so the witnesses are terrain, not constants. */
        {
            int stone_hit = 0, water_hit = 0, air_hit = 0;
            for (int z = 0;
                 z < WORLD_DEPTH - LOD2_CELL &&
                 !(stone_hit && water_hit && air_hit);
                 z += 8) {
                for (int x = 0;
                     x < WORLD_WIDTH - LOD2_CELL &&
                     !(stone_hit && water_hit && air_hit);
                     x += 8) {
                    const int h00 = worldgen_surface_height(SEED, VERSION, x,
                                                            z);
                    const int h10 = worldgen_surface_height(SEED, VERSION,
                                                            x + 3, z);
                    const int h01 = worldgen_surface_height(SEED, VERSION, x,
                                                            z + 3);
                    const int h11 = worldgen_surface_height(SEED, VERSION,
                                                            x + 3, z + 3);
                    int hmin = h00, hmax = h00;
                    if (h10 < hmin) hmin = h10;
                    if (h10 > hmax) hmax = h10;
                    if (h01 < hmin) hmin = h01;
                    if (h01 > hmax) hmax = h01;
                    if (h11 < hmin) hmin = h11;
                    if (h11 > hmax) hmax = h11;
                    if (hmin < 0 || hmax < 0) continue;
                    if (!stone_hit && hmin > 10) {
                        CHECK(lod2_derive_cell(SEED, VERSION, x, 0, z) ==
                              BLOCK_STONE);
                        stone_hit = 1;
                    }
                    if (!water_hit &&
                        hmax + LOD2_CELL <= WORLD_SEA_LEVEL) {
                        const int by = hmax + 1;
                        CHECK(lod2_derive_cell(SEED, VERSION, x, by, z) ==
                              BLOCK_WATER);
                        water_hit = 1;
                    }
                    if (!air_hit && hmax < 100) {
                        CHECK(lod2_derive_cell(SEED, VERSION, x, 120, z) ==
                              BLOCK_AIR);
                        air_hit = 1;
                    }
                }
            }
            CHECK(stone_hit && water_hit && air_hit);
        }
    }

    /* --- 3. bounds ------------------------------------------------------ */
    {
        CHECK(lod2_derive_cell(SEED, VERSION, WORLD_COORD_MIN - 2, 0, 0) ==
              BLOCK_AIR);
        CHECK(lod2_derive_cell(SEED, VERSION, 0, 0, WORLD_COORD_MIN - 2) ==
              BLOCK_AIR);
        CHECK(lod2_derive_cell(SEED, VERSION, WORLD_COORD_MAX - 2, 0, 0) ==
              BLOCK_AIR);
        CHECK(lod2_derive_cell(SEED, VERSION, 0, WORLD_HEIGHT - 3, 0) ==
              BLOCK_AIR);
        CHECK(lod2_derive_cell(SEED, 0xdeadbeefu, 64, 64, 64) == BLOCK_AIR);
        Lod2 *probe_lod = NULL;
        Lod2Config probe_config;
        memset(&probe_config, 0, sizeof(probe_config));
        probe_config.seed = SEED;
        probe_config.generator_version = VERSION;
        CHECK(lod2_create(&probe_config, &probe_lod));
        CHECK(lod2_cell(probe_lod, 0, 0, 0) == LOD2_UNKNOWN);
        CHECK(lod2_cell(probe_lod, -1, 0, 0) == LOD2_UNKNOWN);
        CHECK(lod2_pending_chunks(probe_lod) == 0);
        lod2_destroy(probe_lod);
    }

    /* --- 4. order independence: three window paths, one hash ------------ */
    {
        Lod2 *a = NULL, *b = NULL, *c = NULL;
        Lod2Config config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;
        CHECK(lod2_create(&config, &a));
        CHECK(lod2_create(&config, &b));
        CHECK(lod2_create(&config, &c));
        const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
        /* Path A: straight to centre (radial nearest-first fill). */
        lod2_request_window(a, cx, cz);
        drain(a);
        CHECK(lod2_pending_chunks(a) == 0);
        /* Path B: far corner first, partial drain, then centre. */
        lod2_request_window(b, 32, 32);
        for (int k = 0; k < 5; ++k) lod2_stream_step(b);
        lod2_request_window(b, cx, cz);
        drain(b);
        CHECK(lod2_pending_chunks(b) == 0);
        /* Path C: two detours before settling. */
        lod2_request_window(c, WORLD_WIDTH - 32, WORLD_DEPTH - 32);
        for (int k = 0; k < 3; ++k) lod2_stream_step(c);
        lod2_request_window(c, 32, WORLD_DEPTH - 32);
        for (int k = 0; k < 3; ++k) lod2_stream_step(c);
        lod2_request_window(c, cx, cz);
        drain(c);
        CHECK(lod2_pending_chunks(c) == 0);
        const uint32_t ha = content_hash(a);
        const uint32_t hb = content_hash(b);
        const uint32_t hc = content_hash(c);
        (void)fprintf(stderr, "order independence: %08x %08x %08x\n", ha,
                      hb, hc);
        CHECK(ha == hb && hb == hc);
        /* Every resident cell equals the pure oracle (no path dependence). */
        const int max_cx = WORLD_WIDTH / LOD2_CELL;
        const int max_cz = WORLD_DEPTH / LOD2_CELL;
        const int max_cy = WORLD_HEIGHT / LOD2_CELL;
        int checked = 0;
        for (int cz2 = 0; cz2 < max_cz; ++cz2)
            for (int cx2 = 0; cx2 < max_cx; ++cx2)
                for (int cy2 = 0; cy2 < max_cy; ++cy2) {
                    const uint8_t cached = lod2_cell(a, cx2, cy2, cz2);
                    if (cached == LOD2_UNKNOWN) continue;
                    CHECK(cached == lod2_derive_cell(SEED, VERSION,
                                                    cx2 * LOD2_CELL,
                                                    cy2 * LOD2_CELL,
                                                    cz2 * LOD2_CELL));
                    ++checked;
                }
        (void)fprintf(stderr, "oracle agreement: %d resident cells\n",
                      checked);
        CHECK(checked > 100000);
        /* Occupancy invariant (mirrors test_lod.c): empty means all-air.
           Scan every resident section in several windows and require each
           flag to agree with a full scan. Do not require the current terrain
           to happen to contain an all-air 64-block vertical section: that is
           a worldgen witness, not an occupancy invariant. */
        {
            const int centres[4][2] = {{432, 432}, {64, 64}, {800, 800},
                                       {64, 800}};
            int empty_sections = 0, occupied_sections = 0;
            int checked_sections = 0;
            for (int w = 0; w < 4; ++w) {
                lod2_request_window(a, centres[w][0], centres[w][1]);
                drain(a);
                /* The flag lives per chunk (16x16 columns share it), so
                   agreement is checked per chunk over its full 16x16x16
                   cells — never per column. */
                /* Global-cell grouping pass (chunk boundaries fall out of
                   the integer division, no window bookkeeping needed). */
                const int max_cx = WORLD_WIDTH / LOD2_CELL;
                const int max_cz = WORLD_DEPTH / LOD2_CELL;
                const int max_cy = WORLD_HEIGHT / LOD2_CELL;
                for (int cz2 = 0; cz2 < max_cz; ++cz2)
                    for (int cx2 = 0; cx2 < max_cx; ++cx2) {
                        int se = 0;
                        const uint8_t v = lod2_probe(
                            a, cx2, 0, cz2, &se);
                        if (v == LOD2_UNKNOWN) continue;
                        /* Resident column, chunk flag meaningful: a SET
                           flag must imply this column is all solid-free
                           (the dangerous direction for a hole). */
                        if (se) {
                            for (int cy2 = 0; cy2 < max_cy; ++cy2)
                                CHECK(lod2_cell(a, cx2, cy2, cz2) ==
                                      BLOCK_AIR);
                        }
                    }
                /* Chunk-level agreement on a coarse sample (every 4th
                   chunk cell): flag SET iff all 4096 cells air. */
                for (int cz2 = 0; cz2 < max_cz;
                     cz2 += LOD2_CHUNK_CELLS_Z * 2)
                    for (int cx2 = 0; cx2 < max_cx;
                         cx2 += LOD2_CHUNK_CELLS_X * 2) {
                        for (int s = 0; s < LOD2_SECTIONS_Y; ++s) {
                            int se = 0;
                            const uint8_t v = lod2_probe(
                                a, cx2, s * LOD2_SECTION_CELLS, cz2, &se);
                            if (v == LOD2_UNKNOWN) continue;
                            ++checked_sections;
                            int all_air = 1;
                            const int kx =
                                (cx2 / LOD2_CHUNK_CELLS_X) *
                                LOD2_CHUNK_CELLS_X;
                            const int kz =
                                (cz2 / LOD2_CHUNK_CELLS_Z) *
                                LOD2_CHUNK_CELLS_Z;
                            for (int z = kz;
                                 z < kz + LOD2_CHUNK_CELLS_Z; ++z)
                                for (int x = kx;
                                     x < kx + LOD2_CHUNK_CELLS_X; ++x)
                                    for (int y =
                                             s * LOD2_SECTION_CELLS;
                                         y < (s + 1) * LOD2_SECTION_CELLS;
                                         ++y)
                                        if (lod2_cell(a, x, y, z) !=
                                            BLOCK_AIR) {
                                            all_air = 0;
                                            z = kz + LOD2_CHUNK_CELLS_Z;
                                            break;
                                        }
                            CHECK((se != 0) == (all_air != 0));
                            if (se)
                                ++empty_sections;
                            else
                                ++occupied_sections;
                        }
                    }
            }
            (void)fprintf(stderr,
                          "occupancy: %d sections checked, %d empty(all-air), "
                          "%d occupied\n",
                          checked_sections, empty_sections,
                          occupied_sections);
            CHECK(checked_sections > 0);
        }
        lod2_destroy(a);
        lod2_destroy(b);
        lod2_destroy(c);
    }

    /* Worldgen-independent positive witness for the empty flag. An
       unsupported generator version is specified by lod2_derive_cell() to
       produce AIR, so this exercises the all-air transition without adding
       a production test hook or relying on terrain height/biome placement. */
    {
        Lod2 *lod2 = NULL;
        Lod2Config config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION + 1u;
        CHECK(lod2_create(&config, &lod2));
        lod2_request_window(lod2, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
        drain(lod2);
        CHECK(lod2_ready_chunks(lod2) == LOD2_CACHE_CHUNKS);
        int checked_sections = 0;
        for (int cz = 0; cz < WORLD_DEPTH / LOD2_CELL;
             cz += LOD2_CHUNK_CELLS_Z)
            for (int cx = 0; cx < WORLD_WIDTH / LOD2_CELL;
                 cx += LOD2_CHUNK_CELLS_X) {
                for (int section = 0; section < LOD2_SECTIONS_Y; ++section) {
                    int section_empty = 0;
                    const int cy = section * LOD2_SECTION_CELLS;
                    const uint8_t value = lod2_probe(lod2, cx, cy, cz,
                                                     &section_empty);
                    if (value == LOD2_UNKNOWN) continue;
                    CHECK(section_empty);
                    const int chunk_x = cx / LOD2_CHUNK_CELLS_X;
                    const int chunk_z = cz / LOD2_CHUNK_CELLS_Z;
                    const int x0 = chunk_x * LOD2_CHUNK_CELLS_X;
                    const int z0 = chunk_z * LOD2_CHUNK_CELLS_Z;
                    for (int y = cy; y < cy + LOD2_SECTION_CELLS; ++y)
                        for (int z = z0; z < z0 + LOD2_CHUNK_CELLS_Z; ++z)
                            for (int x = x0; x < x0 + LOD2_CHUNK_CELLS_X; ++x)
                                CHECK(lod2_cell(lod2, x, y, z) == BLOCK_AIR);
                    ++checked_sections;
                }
            }
        (void)fprintf(stderr,
                      "all-air occupancy witness: %d sections verified\n",
                      checked_sections);
        CHECK(checked_sections > 0);
        lod2_destroy(lod2);
    }

    /* Legacy edge: 864 is ordinary terrain now. The edge window still includes
       chunk 13, and the cells past the old map edge must derive as real
       terrain, not AIR. */
    {
        Lod2 *lod2 = NULL;
        Lod2Config config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;
        CHECK(lod2_create(&config, &lod2));
        lod2_request_window(lod2, WORLD_WIDTH - 1, WORLD_DEPTH - 1);
        /* Sliced streaming: one step publishes nothing (only COMPLETE is
           visible), so the edge window drains like every other window. */
        drain(lod2);
        CHECK(lod2_pending_chunks(lod2) == 0);
        const int edge_x =
            ((WORLD_WIDTH - 1) / LOD2_CHUNK_BLOCKS) *
            LOD2_CHUNK_CELLS_X;
        const int edge_z =
            ((WORLD_DEPTH - 1) / LOD2_CHUNK_BLOCKS) *
            LOD2_CHUNK_CELLS_Z;
        for (int y = 0; y < WORLD_HEIGHT / LOD2_CELL; ++y)
            for (int z = edge_z;
                 z < WORLD_DEPTH / LOD2_CELL; ++z)
                for (int x = edge_x;
                     x < WORLD_WIDTH / LOD2_CELL; ++x) {
                    const uint8_t cached = lod2_cell(lod2, x, y, z);
                    CHECK(cached != LOD2_UNKNOWN);
                    CHECK(cached == lod2_derive_cell(
                                        SEED, VERSION, x * LOD2_CELL,
                                        y * LOD2_CELL, z * LOD2_CELL));
                }
        CHECK(lod2_cell(lod2, WORLD_WIDTH / LOD2_CELL, 0,
                        WORLD_DEPTH / LOD2_CELL) ==
              lod2_derive_cell(SEED, VERSION, WORLD_WIDTH, 0, WORLD_DEPTH));
        CHECK(lod2_cell(lod2, -1, 0, 0) == LOD2_UNKNOWN);
        lod2_request_window(lod2, 0, 0);
        drain(lod2);
        CHECK(lod2_cell(lod2, 0, 0, 0) ==
              lod2_derive_cell(SEED, VERSION, 0, 0, 0));
        lod2_destroy(lod2);
    }

    /* --- 5. streaming: evict, reload byte-equal ------------------------- */
    {
        Lod2 *lod2 = NULL;
        Lod2Config config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;
        CHECK(lod2_create(&config, &lod2));
        const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
        lod2_request_window(lod2, cx, cz);
        drain(lod2);
        const uint32_t before = content_hash(lod2);
        const int ready_before = lod2_ready_chunks(lod2);
        CHECK(ready_before == LOD2_CACHE_CHUNKS);
        /* Move far away and fill there: centre chunks are evicted. */
        lod2_request_window(lod2, 32, 32);
        drain(lod2);
        CHECK(lod2_pending_chunks(lod2) == 0);
        /* Come back and refill: bytes must return exactly. */
        lod2_request_window(lod2, cx, cz);
        drain(lod2);
        const uint32_t after = content_hash(lod2);
        (void)fprintf(stderr, "streaming: %08x -> evict -> %08x\n", before,
                      after);
        CHECK(before == after);
        /* Re-key drops everything (another world's data must never leak). */
        lod2_set_seed(lod2, SEED2);
        CHECK(lod2_ready_chunks(lod2) == 0);
        lod2_request_window(lod2, cx, cz);
        drain(lod2);
        CHECK(content_hash(lod2) != before);
        lod2_destroy(lod2);
    }

    /* --- 6. memory budget ------------------------------------------------ */
    {
        Lod2 *lod2 = NULL;
        Lod2Config config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;
        CHECK(lod2_create(&config, &lod2));
        const size_t bytes = lod2_bytes(lod2);
        const size_t cells = (size_t)LOD2_CACHE_CHUNKS * LOD2_CHUNK_BYTES;
        (void)fprintf(stderr, "memory: lod2_bytes %zu (cells %zu)\n", bytes,
                      cells);
        CHECK(cells == 401408u);
        CHECK(bytes >= cells && bytes < cells + 65536u);
        lod2_destroy(lod2);
        CHECK(lod2_bytes(NULL) == 0);
    }

    /* --- 7. slicing: bounded units, resume priority -------------------- */
    {
        Lod2 *lod2 = NULL;
        Lod2Config config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;
        CHECK(lod2_create(&config, &lod2));
        const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
        lod2_request_window(lod2, cx, cz);
        /* One step starts exactly one chunk and publishes nothing: only
           COMPLETE is ever visible. */
        CHECK(lod2_stream_step(lod2));
        CHECK(lod2_ready_chunks(lod2) == 0);
        CHECK(lod2_pending_chunks(lod2) == LOD2_CACHE_CHUNKS - 1);
        /* Sixteen steps finish the nearest chunk (resume priority keeps one
           mid-flight chunk, never two): exactly one resident. */
        for (int k = 0; k < LOD2_SLICE_COUNT - 1; ++k)
            CHECK(lod2_stream_step(lod2));
        CHECK(lod2_ready_chunks(lod2) == 1);
        CHECK(lod2_pending_chunks(lod2) == LOD2_CACHE_CHUNKS - 1);
        /* The published chunk is byte-exact against the oracle. */
        {
            int checked = 0;
            const int max_cx = WORLD_WIDTH / LOD2_CELL;
            const int max_cz = WORLD_DEPTH / LOD2_CELL;
            const int max_cy = WORLD_HEIGHT / LOD2_CELL;
            for (int z = 0; z < max_cz; ++z)
                for (int x = 0; x < max_cx; ++x)
                    for (int y = 0; y < max_cy; ++y) {
                        const uint8_t cached = lod2_cell(lod2, x, y, z);
                        if (cached == LOD2_UNKNOWN) continue;
                        CHECK(cached ==
                              lod2_derive_cell(SEED, VERSION, x * LOD2_CELL,
                                              y * LOD2_CELL, z * LOD2_CELL));
                        ++checked;
                    }
            CHECK(checked == LOD2_CHUNK_CELLS);
        }
        lod2_destroy(lod2);
    }

    /* --- 8. prune: the detailed window suppresses its LOD2 chunk --------- */
    {
        World *world = NULL;
        WorldConfig world_config;
        memset(&world_config, 0, sizeof(world_config));
        /* The prune only reads the world's window origin, never its
           columns: the save root just has to be non-empty. */
        world_config.save_root = ".";
        world_config.seed = SEED;
        world_config.generator_version = VERSION;
        world_config.generate_section = worldgen_generate_section_callback;
        CHECK(world_create(&world_config, &world));
        /* Centre chunk (26, 26): the world window opens at (24, 24), so
           LOD2 chunk (6, 6) = blocks [384, 448) sits fully inside and is
           never generated. */
        world_request_window(world, 26, 26);
        Lod2 *lod2 = NULL;
        Lod2Config config;
        memset(&config, 0, sizeof(config));
        config.seed = SEED;
        config.generator_version = VERSION;
        CHECK(lod2_create(&config, &lod2));
        lod2_attach_world(lod2, world);
        lod2_request_window(lod2, 424, 424);
        drain(lod2);
        CHECK(lod2_pruned_chunks(lod2) == 1);
        CHECK(lod2_ready_chunks(lod2) == LOD2_CACHE_CHUNKS - 1);
        CHECK(lod2_pending_chunks(lod2) == 0);
        /* The suppressed chunk reads haze; its neighbour reads oracle. */
        CHECK(lod2_cell(lod2, 6 * LOD2_CHUNK_CELLS_X, 0,
                        6 * LOD2_CHUNK_CELLS_Z) == LOD2_UNKNOWN);
        {
            const int nx = 7 * LOD2_CHUNK_CELLS_X, nz = 6 * LOD2_CHUNK_CELLS_Z;
            CHECK(lod2_cell(lod2, nx, 0, nz) ==
                  lod2_derive_cell(SEED, VERSION, nx * LOD2_CELL, 0,
                                   nz * LOD2_CELL));
        }
        /* Prune off: the centre chunk generates too, byte-exact. */
        lod2_set_prune_enabled(lod2, 0);
        CHECK(lod2_pruned_chunks(lod2) == 0);
        drain(lod2);
        CHECK(lod2_ready_chunks(lod2) == LOD2_CACHE_CHUNKS);
        CHECK(lod2_pending_chunks(lod2) == 0);
        CHECK(lod2_cell(lod2, 6 * LOD2_CHUNK_CELLS_X, 0,
                        6 * LOD2_CHUNK_CELLS_Z) ==
              lod2_derive_cell(SEED, VERSION,
                               6 * LOD2_CHUNK_CELLS_X * LOD2_CELL, 0,
                               6 * LOD2_CHUNK_CELLS_Z * LOD2_CELL));
        /* Moving the world window re-arms suppression elsewhere: centre
           (11, 11) opens at block 144, where no 64-block chunk fits, so
           nothing is suppressed. */
        world_request_window(world, 11, 11);
        lod2_request_window(lod2, 184, 184);
        drain(lod2);
        CHECK(lod2_pruned_chunks(lod2) == 0);
        CHECK(lod2_ready_chunks(lod2) == LOD2_CACHE_CHUNKS);
        lod2_destroy(lod2);
        world_destroy(world);
    }

    (void)fprintf(stderr, "all LOD2 determinism/streaming checks passed\n");
    return 0;
}
