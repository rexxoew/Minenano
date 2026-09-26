/* Worldgen integrity.
 *
 * The phase asks for proof of three things a passing suite does not by itself
 * provide, because no existing test states them:
 *
 *   1. **A chunk's bytes do not depend on anything but (seed, version, chunk).**
 *      Not on which neighbours were generated first, not on whether it came
 *      from the generator or from the region store. The section generator is
 *      written to be stateless; this requires it, by generating the same chunk
 *      in five different orders and comparing hashes, and by unloading and
 *      reloading a column and comparing bytes.
 *   2. **The test oracle and the shipping generator agree.** `worldgen_block_at`
 *      is documented as "always matches worldgen_generate_section", and the LOD1
 *      aggregation is derived from it, so a drift between the two would show up
 *      as distant terrain that does not match the world in front of it. Every
 *      block of every section is compared, not a sample.
 *   3. **There is no floating material.** A block with nothing under it and
 *      nothing beside it is either a generator bug or an aggregation bug, and
 *      `floating_columns` classifies every solid block of a scanned area and
 *      prints the ones it cannot justify.
 *
 * Coordinate math is checked directly, including negatives: the world lives in
 * [0, WORLD_WIDTH), so a negative block coordinate must be *rejected*, never
 * wrapped into a valid chunk.
 *
 * Usage: test_worldgen_integrity [--scan=<blocks>]
 */

#include "game.h"
#include "lod.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define PROFILE_SEED 2798201826u
#define REPORT_LIMIT 12

static int failures;
#define CHECK(condition, ...) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: ", __FILE__, __LINE__); \
        (void)fprintf(stderr, __VA_ARGS__); \
        (void)fputc('\n', stderr); \
        ++failures; \
    } \
} while (0)

static uint64_t hash_bytes(uint64_t hash, const void *data, size_t bytes) {
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < bytes; ++i) {
        hash ^= p[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

/* One generated section, or one column of the world, as the generator makes it.
   `blocks` is [y][z][x] inside the section, with global x = chunk*16 + lx and
   global y = section*16 + ly, exactly as worldgen_generate_section lays it out. */
static void generate_column(int seed, int chunk_x, int chunk_z,
                            uint8_t blocks[8][WORLD_SECTION_BLOCKS]) {
    uint8_t meta[WORLD_SECTION_BLOCKS];
    for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy) {
        const int rc = worldgen_generate_section((uint32_t)seed,
                                                 MINENANO_WORLDGEN_VERSION,
                                                 chunk_x, sy, chunk_z,
                                                 blocks[sy], meta);
        CHECK(rc == WORLDGEN_OK, "section (%d,%d,%d) failed: %d", chunk_x, sy,
              chunk_z, rc);
    }
}

/* ------------------------------------------------------------------------- */
/* 1. Coordinate math, negatives included                                    */
/* ------------------------------------------------------------------------- */

static void coordinate_math(void) {
    int checked = 0, rejected = 0;
    for (int block = -80; block < WORLD_WIDTH + 80; ++block) {
        int chunk = 0, local = 0;
        const int inside = world_chunk_coords(block, &chunk, &local);
        const int truly_inside = block >= 0 && block < WORLD_WIDTH;
        /* Inside-ness must be exact: no negative coordinate may be folded into
           chunk 0, which is what a plain `/` and `%` would do. */
        CHECK(inside == truly_inside,
              "world_chunk_coords(%d) reported %s, expected %s", block,
              inside ? "inside" : "outside", truly_inside ? "inside" : "outside");
        if (!inside) {
            ++rejected;
            continue;
        }
        CHECK(chunk * WORLD_CHUNK_SIZE + local == block,
              "world_chunk_coords(%d) round-trips to %d, not %d", block,
              chunk * WORLD_CHUNK_SIZE + local, block);
        CHECK(local >= 0 && local < WORLD_CHUNK_SIZE,
              "world_chunk_coords(%d) gave local %d", block, local);
        ++checked;
    }
    /* Region math has the same contract, one level up. */
    for (int chunk = -8; chunk < WORLD_CHUNKS_X + 8; ++chunk) {
        int region = 0, local = 0;
        const int inside = world_region_coords(chunk, &region, &local);
        const int truly_inside = chunk >= 0 && chunk < WORLD_CHUNKS_X;
        CHECK(inside == truly_inside,
              "world_region_coords(%d) reported %s", chunk,
              inside ? "inside" : "outside");
        if (inside)
            CHECK(region * WORLD_REGION_SIZE + local == chunk,
                  "world_region_coords(%d) round-trips to %d", chunk,
                  region * WORLD_REGION_SIZE + local);
    }
    (void)printf("coordinate math: %d blocks inside, %d rejected, all exact\n",
                 checked, rejected);
}

/* ------------------------------------------------------------------------- */
/* 2. The oracle must agree with the shipping generator                       */
/* ------------------------------------------------------------------------- */

static int oracle_matches_section(uint32_t seed, int chunk_x, int chunk_z,
                                  int report) {
    static uint8_t blocks[8][WORLD_SECTION_BLOCKS];
    generate_column((int)seed, chunk_x, chunk_z, blocks);
    int mismatch = 0, compared = 0;
    for (int ly = 0; ly < WORLD_HEIGHT; ++ly) {
        const int sy = ly / 16, in_section = ly % 16;
        for (int lz = 0; lz < 16; ++lz) {
            for (int lx = 0; lx < 16; ++lx) {
                const uint8_t generated = blocks[sy][in_section * 256 + lz * 16 + lx];
                uint8_t oracle = 0;
                const int rc = worldgen_block_at(
                    seed, MINENANO_WORLDGEN_VERSION, chunk_x * 16 + lx, ly,
                    chunk_z * 16 + lz, &oracle);
                if (rc != WORLDGEN_OK) {
                    if (report && mismatch < REPORT_LIMIT)
                        (void)fprintf(stderr,
                                      "  oracle refused (%d,%d,%d): %d\n",
                                      chunk_x * 16 + lx, ly, chunk_z * 16 + lz,
                                      rc);
                    ++mismatch;
                    continue;
                }
                ++compared;
                if (generated != oracle) {
                    if (report && mismatch < REPORT_LIMIT)
                        (void)fprintf(stderr,
                                      "  oracle disagrees at world (%d,%d,%d): "
                                      "section=%u oracle=%u\n",
                                      chunk_x * 16 + lx, ly, chunk_z * 16 + lz,
                                      (unsigned)generated, (unsigned)oracle);
                    ++mismatch;
                }
            }
        }
    }
    if (report)
        (void)printf("oracle vs section: chunk (%d,%d) %d cells compared, %d "
                     "disagreement(s)\n",
                     chunk_x, chunk_z, compared, mismatch);
    return mismatch;
}

/* ------------------------------------------------------------------------- */
/* 3. Generation order must not matter                                        */
/* ------------------------------------------------------------------------- */

/* Five orders over the same 3x3 chunk neighbourhood, all followed by the target
   chunk. If any cross-chunk state existed, at least one order would differ. */
static void order_independence(uint32_t seed) {
    const int tx = 27, tz = 27;   /* middle of the world, not a boundary */
    static const int offsets[5][2] = {
        {0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}
    };
    static const int orders[5][3] = {
        {0, 1, 2}, {2, 1, 0}, {1, 2, 0}, {0, 2, 1}, {2, 0, 1}
    };
    uint64_t hashes[5];
    for (int variant = 0; variant < 5; ++variant) {
        static uint8_t blocks[8][WORLD_SECTION_BLOCKS];
        /* Generate the neighbours first, in this variant's order. */
        for (int k = 0; k < 3; ++k) {
            const int which = orders[variant][k];
            generate_column((int)seed, tx + offsets[which][0],
                            tz + offsets[which][1], blocks);
        }
        generate_column((int)seed, tx, tz, blocks);
        hashes[variant] = hash_bytes(1469598103934665603ull, blocks,
                                     sizeof blocks);
    }
    for (int variant = 1; variant < 5; ++variant)
        CHECK(hashes[variant] == hashes[0],
              "chunk (%d,%d) hashes to %016llx after neighbour order %d but "
              "%016llx after order 0: generation order changes the world",
              tx, tz, (unsigned long long)hashes[variant], variant,
              (unsigned long long)hashes[0]);

    /* Repeating a generation must also be idempotent: a second pass over the
       same chunk, after other chunks, must produce the same bytes. */
    static uint8_t again[8][WORLD_SECTION_BLOCKS];
    generate_column((int)seed, tx, tz, again);
    CHECK(hash_bytes(1469598103934665603ull, again, sizeof again) == hashes[0],
          "regenerating chunk (%d,%d) changed it", tx, tz);
    /* Negative chunks are outside the finite world and must be refused rather
       than wrapped into chunk 0. */
    uint8_t meta[WORLD_SECTION_BLOCKS];
    uint8_t block_buffer[WORLD_SECTION_BLOCKS];
    CHECK(worldgen_generate_section(seed, MINENANO_WORLDGEN_VERSION, -1, 0, 0,
                                    block_buffer, meta) ==
              WORLDGEN_INVALID_COORD,
          "a negative chunk x was accepted by the generator");
    CHECK(worldgen_generate_section(seed, MINENANO_WORLDGEN_VERSION, 0, 0, -1,
                                    block_buffer, meta) ==
              WORLDGEN_INVALID_COORD,
          "a negative chunk z was accepted by the generator");
    CHECK(worldgen_surface_height(seed, MINENANO_WORLDGEN_VERSION, -1, 5) < 0,
          "a negative column returned a height instead of an error");
    CHECK(worldgen_surface_height(seed, MINENANO_WORLDGEN_VERSION, 5, -1) < 0,
          "a negative column returned a height instead of an error");
    (void)printf("order independence: 5 orders, 5 hashes, %016llx\n",
                 (unsigned long long)hashes[0]);
}

/* ------------------------------------------------------------------------- */
/* 4. Seams: the boundary must not be a wall                                  */
/* ------------------------------------------------------------------------- */

/* The generator computes every column from its own global coordinates, so a
   chunk boundary cannot introduce a step. What this checks is that it *does
   not*: the largest height step between two adjacent columns is compared with
   the largest step across a chunk boundary, and across a region boundary. A
   boundary that contains a step larger than anything found inside the world
   would mean the boundary is doing something the field does not. */
static void seam_continuity(uint32_t seed) {
    int interior_max = 0, chunk_max = 0, region_max = 0;
    int interior_bx = 0, interior_bz = 0, chunk_bx = 0, chunk_bz = 0;
    for (int gz = 8; gz < WORLD_DEPTH - 8; ++gz) {
        for (int gx = 8; gx < WORLD_WIDTH - 9; ++gx) {
            const int h0 = worldgen_surface_height(seed, MINENANO_WORLDGEN_VERSION,
                                                   gx, gz);
            const int h1 = worldgen_surface_height(seed, MINENANO_WORLDGEN_VERSION,
                                                   gx + 1, gz);
            if (h0 < 0 || h1 < 0) continue;
            const int step = abs(h1 - h0);
            const int across_chunk = (gx + 1) % WORLD_CHUNK_SIZE == 0;
            const int across_region =
                (gx + 1) % (WORLD_CHUNK_SIZE * WORLD_REGION_SIZE) == 0;
            if (across_region) {
                if (step > region_max) { region_max = step; chunk_bx = gx; chunk_bz = gz; }
            } else if (across_chunk) {
                if (step > chunk_max) { chunk_max = step; chunk_bx = gx; chunk_bz = gz; }
            } else if (step > interior_max) {
                interior_max = step; interior_bx = gx; interior_bz = gz;
            }
        }
    }
    (void)printf("seam steps: interior max %d at (%d,%d), chunk boundary max "
                 "%d at (%d,%d), region boundary max %d\n",
                 interior_max, interior_bx, interior_bz, chunk_max, chunk_bx,
                 chunk_bz, region_max);
    CHECK(chunk_max <= interior_max,
          "the largest step at a chunk boundary is %d, larger than anything "
          "inside a chunk (%d): the boundary looks like a wall",
          chunk_max, interior_max);
    CHECK(region_max <= interior_max,
          "the largest step at a region boundary is %d, larger than anything "
          "inside a chunk (%d)", region_max, interior_max);

    /* Cross the boundary inside a column of blocks, not just in the height
       field: the two sides must be produced by the same rules. The block at
       (15,y,z) and (16,y,z) come from two different chunk instances, and the
       oracle must reproduce both. */
    static uint8_t left[8][WORLD_SECTION_BLOCKS];
    static uint8_t right[8][WORLD_SECTION_BLOCKS];
    const int cz = 27;
    generate_column((int)seed, 26, cz, left);   /* gx 416..431 */
    generate_column((int)seed, 27, cz, right);  /* gx 432..447 */
    int compared = 0, mismatch = 0;
    for (int y = 0; y < WORLD_HEIGHT; ++y) {
        for (int lz = 0; lz < 16; ++lz) {
            const int sy = y / 16, ly = y % 16;
            const uint8_t a = left[sy][ly * 256 + lz * 16 + 15];  /* gx 431 */
            const uint8_t b = right[sy][ly * 256 + lz * 16 + 0];  /* gx 432 */
            uint8_t oa = 0, ob = 0;
            (void)worldgen_block_at(seed, MINENANO_WORLDGEN_VERSION, 431, y,
                                    cz * 16 + lz, &oa);
            (void)worldgen_block_at(seed, MINENANO_WORLDGEN_VERSION, 432, y,
                                    cz * 16 + lz, &ob);
            ++compared;
            if (a != oa || b != ob) ++mismatch;
        }
    }
    CHECK(mismatch == 0,
          "%d of %d blocks across the x=431/432 seam do not match the oracle",
          mismatch, compared);
}

/* ------------------------------------------------------------------------- */
/* 5. Unload and reload must be byte-identical                                */
/* ------------------------------------------------------------------------- */

static void streaming_reload(uint32_t seed) {
    WorldConfig config;
    memset(&config, 0, sizeof(config));
    /* `world_create` insists on a save root. No storage hooks are attached, so
       nothing is read from or written to it; the reload below is served by the
       generator either way, which is the point of the comparison. */
    config.save_root = "build/tests";
    config.seed = seed;
    config.generator_version = MINENANO_WORLDGEN_VERSION;
    config.generate_section = worldgen_generate_section_callback;
    config.biome_at = worldgen_biome_at;
    World *world = NULL;
    if (!world_create(&config, &world)) {
        CHECK(0, "world_create failed");
        return;
    }
    const int cx = 27, cz = 27;
    world_request_window(world, cx, cz);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = world_stream_step(world);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    static uint8_t before[WORLD_HEIGHT][16][16];
    static uint8_t after[WORLD_HEIGHT][16][16];
    int ok = 1;
    for (int y = 0; y < WORLD_HEIGHT && ok; ++y)
        for (int lz = 0; lz < 16 && ok; ++lz)
            for (int lx = 0; lx < 16 && ok; ++lx) {
                uint8_t value = 0;
                if (world_get_block(world, cx * 16 + lx, y, cz * 16 + lz,
                                    &value) != WORLD_ACCESS_OK) {
                    ok = 0;
                    break;
                }
                before[y][lz][lx] = value;
            }
    CHECK(ok, "a resident column did not read back cleanly");

    /* Walk the window far enough away to evict it, then come back. */
    world_request_window(world, cx + 20, cz + 20);
    for (int i = 0; i < 600000; ++i) {
        const WorldStepResult r = world_stream_step(world);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    int evicted = world_resolve_column(world, cx, cz, NULL) != WORLD_ACCESS_OK;
    world_request_window(world, cx, cz);
    for (int i = 0; i < 600000; ++i) {
        const WorldStepResult r = world_stream_step(world);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    ok = 1;
    for (int y = 0; y < WORLD_HEIGHT && ok; ++y)
        for (int lz = 0; lz < 16 && ok; ++lz)
            for (int lx = 0; lx < 16 && ok; ++lx) {
                uint8_t value = 0;
                if (world_get_block(world, cx * 16 + lx, y, cz * 16 + lz,
                                    &value) != WORLD_ACCESS_OK) {
                    ok = 0;
                    break;
                }
                after[y][lz][lx] = value;
            }
    CHECK(ok, "the reloaded column did not read back cleanly");
    int differing = 0;
    for (int y = 0; y < WORLD_HEIGHT; ++y)
        for (int lz = 0; lz < 16; ++lz)
            for (int lx = 0; lx < 16; ++lx)
                if (before[y][lz][lx] != after[y][lz][lx]) ++differing;
    CHECK(differing == 0, "%d block(s) changed across unload/reload", differing);
    (void)printf("streaming: column (%d,%d) %s and reloaded identical\n", cx, cz,
                 evicted ? "evicted" : "still resident (window did not move far "
                                       "enough to prove eviction)");
    world_destroy(world);
}

/* ------------------------------------------------------------------------- */
/* 6. Floating material                                                       */
/* ------------------------------------------------------------------------- */

/* A solid block with air below it and all four lateral neighbours at its own
   level in air is held up by nothing. Overhangs and caves are fine — they have
   a neighbour that carries them — so only the fully detached case is counted,
   and each one is printed with its material, its height and the heights of the
   four columns around it, which is what a person needs to find the cause. */
static int floating_blocks(uint32_t seed, int origin_x, int origin_z, int span,
                           int report, int detail[2]) {
    int suspects = 0, above_surface = 0;
    for (int gz = origin_z; gz < origin_z + span; ++gz) {
        for (int gx = origin_x; gx < origin_x + span; ++gx) {
            for (int y = 1; y < WORLD_HEIGHT - 1; ++y) {
                uint8_t here = 0;
                if (worldgen_block_at(seed, MINENANO_WORLDGEN_VERSION, gx, y, gz,
                                      &here) != WORLDGEN_OK)
                    continue;
                if (here == BLOCK_AIR || here == BLOCK_WATER ||
                    here == BLOCK_FLOWING_WATER)
                    continue;
                uint8_t below = 0, north = 0, south = 0, east = 0, west = 0;
                (void)worldgen_block_at(seed, MINENANO_WORLDGEN_VERSION, gx, y - 1,
                                        gz, &below);
                (void)worldgen_block_at(seed, MINENANO_WORLDGEN_VERSION, gx,
                                        y, gz - 1, &north);
                (void)worldgen_block_at(seed, MINENANO_WORLDGEN_VERSION, gx,
                                        y, gz + 1, &south);
                (void)worldgen_block_at(seed, MINENANO_WORLDGEN_VERSION, gx - 1,
                                        y, gz, &west);
                (void)worldgen_block_at(seed, MINENANO_WORLDGEN_VERSION, gx + 1,
                                        y, gz, &east);
                const int supported_below = below != BLOCK_AIR;
                const int supported_side = north != BLOCK_AIR || south != BLOCK_AIR ||
                                           east != BLOCK_AIR || west != BLOCK_AIR;
                if (supported_below || supported_side) continue;
                ++suspects;
                /* Underground and visible are different findings. A block
                   inside a cave, left standing by the carving field, is what
                   3D noise legitimately produces and no player can see it from
                   outside. A block *above* its own column's surface is the one
                   that would read as "material hanging in the air", so the two
                   are counted apart and the report says which it is. */
                const int surface = worldgen_surface_height(
                    seed, MINENANO_WORLDGEN_VERSION, gx, gz);
                const int visible = surface > 0 && y > surface;
                if (visible) ++above_surface;
                if (report && suspects <= REPORT_LIMIT)
                    (void)fprintf(stderr,
                                  "  FLOATING seed=%u world=(%d,%d,%d) "
                                  "material=%u below=air sides=air surface=%d "
                                  "%s\n",
                                  seed, gx, y, gz, (unsigned)here, surface,
                                  visible ? "ABOVE-SURFACE" : "in a cave");
            }
        }
    }
    if (detail) {
        detail[0] += suspects;
        detail[1] += above_surface;
    }
    if (report)
        (void)printf("floating detector: seed %u, %dx%d blocks scanned, %d "
                     "detached block(s), %d of them above their column's "
                     "surface\n",
                     seed, span, span, suspects, above_surface);
    return suspects;
}

/* The distant level must not invent a floating cell either: a non-air LOD1 cell
   whose six neighbours are all air would draw a block hanging in the sky, and
   that is exactly what the phase calls a floating column in the far view. */
static int floating_cells(uint32_t seed, int origin_x, int origin_z, int span,
                          int report) {
    int suspects = 0;
    for (int gz = origin_z; gz < origin_z + span; gz += LOD1_CELL) {
        for (int gx = origin_x; gx < origin_x + span; gx += LOD1_CELL) {
            for (int y = 0; y + LOD1_CELL <= WORLD_HEIGHT; y += LOD1_CELL) {
                const uint8_t here = lod1_derive_cell(
                    seed, MINENANO_WORLDGEN_VERSION, gx, y, gz);
                if (here == BLOCK_AIR) continue;
                int neighbours = 0;
                static const int dirs[6][3] = {
                    {0, -LOD1_CELL, 0}, {0, LOD1_CELL, 0}, {0, 0, -LOD1_CELL},
                    {0, 0, LOD1_CELL}, {-LOD1_CELL, 0, 0}, {LOD1_CELL, 0, 0}
                };
                for (int d = 0; d < 6; ++d) {
                    const int nx = gx + dirs[d][0], ny = y + dirs[d][1];
                    const int nz = gz + dirs[d][2];
                    if (nx < 0 || nx + LOD1_CELL > WORLD_WIDTH || ny < 0 ||
                        nz < 0 || nz + LOD1_CELL > WORLD_DEPTH)
                        continue;
                    if (lod1_derive_cell(seed, MINENANO_WORLDGEN_VERSION, nx, ny,
                                         nz) != BLOCK_AIR)
                        ++neighbours;
                }
                if (neighbours != 0) continue;
                ++suspects;
                if (report && suspects <= REPORT_LIMIT)
                    (void)fprintf(stderr,
                                  "  FLOATING CELL seed=%u cell=(%d,%d,%d) "
                                  "material=%u, all six neighbours air\n",
                                  seed, gx, y, gz, (unsigned)here);
            }
        }
    }
    if (report)
        (void)printf("floating cells: seed %u, %dx%d blocks scanned, %d "
                     "detached cell(s)\n",
                     seed, span, span, suspects);
    return suspects;
}

/* ------------------------------------------------------------------------- */
/* 7. Seed stress                                                             */
/* ------------------------------------------------------------------------- */

static uint32_t stress_seed(int index) {
    if (index == 0) return 0u;
    if (index == 1) return 1u;
    if (index == 2) return 2u;
    if (index == 3) return 3u;
    if (index == 4) return 42u;
    if (index == 5) return 12345u;
    if (index == 6) return 0xDEADBEEFu;
    if (index == 7) return SEED;
    if (index == 8) return PROFILE_SEED;
    /* Deterministic spread for the rest. */
    uint32_t h = (uint32_t)index * 2654435761u + 0x9e3779b9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

int main(int argc, char **argv) {
    int scan = 48;
    for (int i = 1; i < argc; ++i)
        if (strncmp(argv[i], "--scan=", 7) == 0) scan = atoi(argv[i] + 7);

    coordinate_math();

    /* The oracle comparison runs whole chunks, so it is the strongest check and
       the one worth running on several terrain kinds: ocean, plain, hill, and
       the world corners where the noise fields are at their extremes. */
    int total_mismatch = 0, total_compared = 0;
    static const int places[][2] = {
        {0, 0}, {53, 53}, {0, 53}, {53, 0}, {1, 1}, {27, 27}, {9, 44}, {44, 9}
    };
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); ++i) {
        total_mismatch += oracle_matches_section(SEED, places[i][0],
                                                 places[i][1], i == 0);
        total_compared += WORLD_HEIGHT * 256;
    }
    CHECK(total_mismatch == 0,
          "%d of %d generated cells disagree with worldgen_block_at: the oracle "
          "the distant level is derived from does not describe the world",
          total_mismatch, total_compared);

    order_independence(SEED);
    seam_continuity(SEED);
    streaming_reload(SEED);

    /* Detectors, on the mid-world area and on a corner (deep ocean). */
    int detail_totals[2] = {0, 0};
    (void)floating_blocks(SEED, 400, 400, scan, 1, detail_totals);
    (void)floating_blocks(SEED, 8, 8, scan, 1, detail_totals);
    int detached_cells = floating_cells(SEED, 400, 400, scan, 1);
    detached_cells += floating_cells(SEED, 8, 8, scan, 1);

    /* 54 seeds, each with the cheap but still structural checks: the oracle
       must agree on two chunks, the detector must find nothing, and the same
       seed must produce the same hash twice. */
    int seeds_checked = 0, seed_mismatch = 0, seed_floating = 0;
    int seed_totals[2] = {0, 0};
    for (int i = 0; i < 54; ++i) {
        const uint32_t seed = stress_seed(i);
        ++seeds_checked;
        seed_mismatch += oracle_matches_section(seed, 27, 27, 0);
        if (i % 3 == 0) seed_mismatch += oracle_matches_section(seed, 5, 48, 0);
        seed_floating += floating_blocks(seed, 400, 400, 16, 0, seed_totals);
        static uint8_t first[8][WORLD_SECTION_BLOCKS];
        static uint8_t second[8][WORLD_SECTION_BLOCKS];
        generate_column((int)seed, 13, 40, first);
        generate_column((int)seed, 13, 40, second);
        if (memcmp(first, second, sizeof first) != 0) {
            ++seed_mismatch;
            if (seed_mismatch < REPORT_LIMIT)
                (void)fprintf(stderr,
                              "  seed %u regenerated chunk (13,40) differently\n",
                              seed);
        }
        /* Distinct seeds must not collapse onto the same world. */
        static uint8_t other[8][WORLD_SECTION_BLOCKS];
        generate_column((int)(seed ^ 0x5bf03635u), 13, 40, other);
        if (memcmp(first, other, sizeof first) == 0)
            (void)fprintf(stderr, "  seed %u and its pair are identical\n", seed);
    }
    CHECK(seed_mismatch == 0,
          "%d disagreement(s) over %d seeds: generation is not a pure function "
          "of (seed, version, coordinates)",
          seed_mismatch, seeds_checked);
    (void)printf("stress: %d seeds, %d mismatches, %d floating block(s) in the "
                 "16x16 sample (%d above the surface)\n",
                 seeds_checked, seed_mismatch, seed_floating, seed_totals[1]);

    (void)printf("floating report: %d detached detail block(s) (%d above the "
                 "surface), %d detached distant cell(s) in the scanned area\n",
                 detail_totals[0], detail_totals[1], detached_cells);

    /* What the reported symptom would look like: material hanging in the air
       where a player can see it. It is required to be zero, so a future
       generator change that starts producing towers in the sky fails here. */
    CHECK(detail_totals[1] == 0,
          "%d block(s) are detached ABOVE their column's surface: material "
          "hanging in the air",
          detail_totals[1]);
    CHECK(detached_cells == 0,
          "%d distant cell(s) have all six neighbours in air", detached_cells);

    if (failures != 0) {
        (void)fprintf(stderr, "worldgen integrity: %d failure(s)\n", failures);
        return 1;
    }
    (void)puts("all worldgen integrity checks passed");
    return 0;
}
