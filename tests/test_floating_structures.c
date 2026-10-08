/* Floating-structure detector, categories A-E, over 100 deterministic seeds.
 *
 * The previous detector (test_worldgen_integrity.c) only recognises category
 * A - a single block with all six neighbours in air - and only scans two
 * areas of one seed plus a 16x16 sample per stress seed. A floating SLAB has
 * no cell with six air neighbours (its own cells carry it), so the old check
 * cannot see it. This test labels whole 6-connected components instead:
 *
 *   A) isolated block            - component of exactly one cell
 *   B) floating 1x1xN column     - one (x,z) column, several cells, carried
 *                                  by nothing horizontal
 *   C) disconnected volume/slab  - any other component with no path to the
 *                                  ground mass
 *   D) partially disconnected    - a component that leaves the scan box: the
 *                                  box cannot prove it is unsupported, so it
 *                                  is reported but never counted as a bug
 *   E) above the surface         - a flag over A-D: any cell above its own
 *                                  column's surface height, i.e. what a
 *                                  player would see hanging in the sky
 *
 * "No path to the ground" is decided exactly, not heuristically: a second
 * BFS (S_ground) spreads from every solid cell at y=0 through solid cells;
 * a component disjoint from S_ground is floating. Bedrock at the world floor
 * anchors the main mass, so overhangs, cave shells and tree canopies stay
 * anchored and are never reported.
 *
 * Findings are CLASSIFIED, not removed: underground components are counted
 * and printed (the known terrain_cell carve defect puts ore inside caves),
 * while material hanging ABOVE the surface is a hard failure, because that
 * is the reported visual symptom.
 *
 * The LOD1 aggregation is held to the same rule: a derived distant cell with
 * six air neighbours is a floating column in the far view, so it must not
 * exist either (checked on every seed).
 */

#include "game.h"
#include "lod.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REPORT_LIMIT 20
#define SEED_COUNT 100
#define BOX 48
#define BOX_CELLS (BOX * BOX * WORLD_HEIGHT)   /* 294,912 */

static int failures;
#define CHECK(condition, ...) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: ", __FILE__, __LINE__); \
        (void)fprintf(stderr, __VA_ARGS__); \
        (void)fputc('\n', stderr); \
        ++failures; \
    } \
} while (0)

/* --- Deterministic seed list: named seeds first, then a hash spread ------ */
static uint32_t stress_seed(int index) {
    if (index == 0) return 0u;
    if (index == 1) return 1u;
    if (index == 2) return 2u;
    if (index == 3) return 3u;
    if (index == 4) return 42u;
    if (index == 5) return 12345u;
    if (index == 6) return 0xDEADBEEFu;
    if (index == 7) return 0x51ed2701u;   /* the integrity-test seed */
    if (index == 8) return 2798201826u;   /* the performance-profile seed */
    if (index == 9) return 0xC0FFEE01u;   /* the persistence-test seed */
    uint32_t h = (uint32_t)index * 2654435761u + 0x9e3779b9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

/* --- One scan box, filled from the oracle once per seed ------------------ */
static uint8_t ids[BOX_CELLS];
static uint8_t ground[BOX_CELLS];
static uint8_t visited[BOX_CELLS];
static int queue[BOX_CELLS];
static int surface[BOX * BOX];
static int box_origin_x, box_origin_z;   /* set per scan */

static int box_index(int bx, int y, int bz) {
    return (y * BOX + bz) * BOX + bx;
}

static int is_solid(uint8_t id) {
    return id != BLOCK_AIR && id != BLOCK_WATER && id != BLOCK_FLOWING_WATER;
}

static const int DIRS[6][3] = {
    {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}
};

typedef struct {
    int size;
    int min_x, max_x, min_y, max_y, min_z, max_z;
    int column_x, column_z;     /* -1 when the component spans several */
    uint8_t dominant;           /* most common material in the component */
    int touches_edge;           /* leaves the scan box: category D */
    int above_surface;          /* category E flag */
} Component;

/* Track every registered block id so the dominant-material report is honest. */
#define TRACKED_MATERIALS BLOCK_COUNT

/* BFS over one solid cell; fills `out` and marks `visited`. `ground` cells
   are skipped entirely: they are the anchored mass, not findings. */
static void flood_component(int origin_box, Component *out) {
    memset(out, 0, sizeof(*out));
    out->column_x = out->column_z = -1;
    int head = 0, tail = 0;
    queue[tail++] = origin_box;
    visited[origin_box] = 1;
    int material_counts[TRACKED_MATERIALS] = {0};

    while (head < tail) {
        const int idx = queue[head++];
        const int bx = idx % BOX;
        const int bz = (idx / BOX) % BOX;
        const int y = idx / (BOX * BOX);
        const int gx = box_origin_x + bx;
        const int gz = box_origin_z + bz;
        ++out->size;
        if (out->size == 1) {
            out->min_x = out->max_x = gx;
            out->min_y = out->max_y = y;
            out->min_z = out->max_z = gz;
            out->column_x = gx;
            out->column_z = gz;
        } else {
            if (gx < out->min_x) out->min_x = gx;
            if (gx > out->max_x) out->max_x = gx;
            if (y < out->min_y) out->min_y = y;
            if (y > out->max_y) out->max_y = y;
            if (gz < out->min_z) out->min_z = gz;
            if (gz > out->max_z) out->max_z = gz;
            if (gx != out->column_x || gz != out->column_z) {
                out->column_x = -1;
                out->column_z = -1;
            }
        }
        if (bx == 0 || bx == BOX - 1 || bz == 0 || bz == BOX - 1)
            out->touches_edge = 1;
        if (surface[bz * BOX + bx] > 0 && y > surface[bz * BOX + bx])
            out->above_surface = 1;
        if (ids[idx] && ids[idx] < TRACKED_MATERIALS)
            ++material_counts[ids[idx]];

        for (int d = 0; d < 6; ++d) {
            const int nx = bx + DIRS[d][0];
            const int ny = y + DIRS[d][1];
            const int nz = bz + DIRS[d][2];
            if (nx < 0 || nx >= BOX || nz < 0 || nz >= BOX ||
                ny < 0 || ny >= WORLD_HEIGHT)
                continue;
            const int nidx = box_index(nx, ny, nz);
            if (visited[nidx] || ground[nidx] || !is_solid(ids[nidx]))
                continue;
            visited[nidx] = 1;
            queue[tail++] = nidx;
        }
    }
    int best = 0;
    for (int id = 1; id < TRACKED_MATERIALS; ++id) {
        if (material_counts[id] > best) {
            best = material_counts[id];
            out->dominant = (uint8_t)id;
        }
    }
}

/* Scan one 48x128x48 box; returns the number of floating components and
   accumulates the category counters. Findings are printed up to the limit. */
static int scan_box(uint32_t seed, int origin_x, int origin_z, int report,
                    int category[6] /* A, B, C, spare, D, E */) {
    box_origin_x = origin_x;
    box_origin_z = origin_z;
    for (int bz = 0; bz < BOX; ++bz)
        for (int bx = 0; bx < BOX; ++bx)
            surface[bz * BOX + bx] = worldgen_surface_height(
                seed, MINENANO_WORLDGEN_VERSION, origin_x + bx, origin_z + bz);
    /* Fill the box from whole 16^3 sections rather than one oracle call per
       cell: the section generator shares the per-chunk biome/feature work and
       is the same terrain the game streams (their agreement is pinned by
       test_worldgen_integrity). This is the difference between minutes and
       seconds over the 100 seeds. */
    {
        uint8_t section_blocks[WORLD_SECTION_BLOCKS];
        uint8_t section_meta[WORLD_SECTION_BLOCKS];
        const int cx0 = origin_x >> 4, cx1 = (origin_x + BOX - 1) >> 4;
        const int cz0 = origin_z >> 4, cz1 = (origin_z + BOX - 1) >> 4;
        for (int cx = cx0; cx <= cx1; ++cx) {
            for (int cz = cz0; cz <= cz1; ++cz) {
                for (int sy = 0; sy < WORLD_SECTIONS_PER_COLUMN; ++sy) {
                    if (worldgen_generate_section(
                            seed, MINENANO_WORLDGEN_VERSION, cx, sy, cz,
                            section_blocks, section_meta) != WORLDGEN_OK)
                        return -1;
                    for (int ly = 0; ly < WORLD_CHUNK_SIZE; ++ly) {
                        const int gy = sy * WORLD_CHUNK_SIZE + ly;
                        for (int lz = 0; lz < WORLD_CHUNK_SIZE; ++lz) {
                            const int gz = cz * WORLD_CHUNK_SIZE + lz;
                            if (gz < origin_z || gz >= origin_z + BOX) continue;
                            for (int lx = 0; lx < WORLD_CHUNK_SIZE; ++lx) {
                                const int gx = cx * WORLD_CHUNK_SIZE + lx;
                                if (gx < origin_x || gx >= origin_x + BOX)
                                    continue;
                                const uint8_t block =
                                    section_blocks[ly * 256 + lz * 16 + lx];
                                ids[box_index(gx - origin_x, gy, gz - origin_z)] =
                                    is_solid(block) ? block : BLOCK_AIR;
                            }
                        }
                    }
                }
            }
        }
    }
    memset(ground, 0, sizeof(ground));
    memset(visited, 0, sizeof(visited));

    /* S_ground: everything 6-connected to a solid cell at the world floor. */
    int head = 0, tail = 0;
    for (int bz = 0; bz < BOX; ++bz)
        for (int bx = 0; bx < BOX; ++bx)
            if (is_solid(ids[box_index(bx, 0, bz)])) {
                const int idx = box_index(bx, 0, bz);
                ground[idx] = 1;
                queue[tail++] = idx;
            }
    while (head < tail) {
        const int idx = queue[head++];
        const int bx = idx % BOX;
        const int bz = (idx / BOX) % BOX;
        const int y = idx / (BOX * BOX);
        for (int d = 0; d < 6; ++d) {
            const int nx = bx + DIRS[d][0];
            const int ny = y + DIRS[d][1];
            const int nz = bz + DIRS[d][2];
            if (nx < 0 || nx >= BOX || nz < 0 || nz >= BOX ||
                ny < 0 || ny >= WORLD_HEIGHT)
                continue;
            const int nidx = box_index(nx, ny, nz);
            if (ground[nidx] || !is_solid(ids[nidx])) continue;
            ground[nidx] = 1;
            queue[tail++] = nidx;
        }
    }

    /* Components among the solid cells the ground BFS never reached. */
    int findings = 0;
    for (int y = 0; y < WORLD_HEIGHT; ++y)
        for (int bz = 0; bz < BOX; ++bz)
            for (int bx = 0; bx < BOX; ++bx) {
                const int idx = box_index(bx, y, bz);
                if (!is_solid(ids[idx]) || visited[idx] || ground[idx]) continue;
                Component component;
                flood_component(idx, &component);
                ++findings;
                int category_index;
                if (component.touches_edge) {
                    category_index = 4;   /* D: unproven, the box cut it */
                } else if (component.size == 1) {
                    category_index = 0;   /* A */
                } else if (component.column_x >= 0 &&
                           component.max_y > component.min_y) {
                    category_index = 1;   /* B */
                } else {
                    category_index = 2;   /* C */
                }
                ++category[category_index];
                /* E is a *proven* above-surface float: fully inside the box.
                   An edge-cut component above the surface is usually just a
                   tree canopy the box sliced through, so it is counted
                   separately as unproven and reported, never failed. */
                const int proven_float =
                    component.above_surface && category_index != 4;
                if (component.above_surface) {
                    if (category_index == 4) ++category[3];
                    else ++category[5];
                }
                /* Always report a proven above-surface float so the failure
                   names its cell, even when it falls past the report limit. */
                if (report && (findings <= REPORT_LIMIT || proven_float)) {
                    const int cx = (component.min_x + component.max_x) / 2;
                    const int cz = (component.min_z + component.max_z) / 2;
                    int chunk_x = -1, chunk_z = -1, local = -1, region_x = -1,
                        region_z = -1, region_local = -1;
                    (void)world_chunk_coords(cx, &chunk_x, &local);
                    (void)world_chunk_coords(cz, &chunk_z, &local);
                    (void)world_region_coords(chunk_x, &region_x, &region_local);
                    (void)world_region_coords(chunk_z, &region_z, &region_local);
                    static const char *const names[5] = {
                        "A-isolated-block", "B-1x1xN-column",
                        "C-disconnected-volume", "?", "D-partial-edge"};
                    const int surface_y =
                        surface[(cz - origin_z) * BOX + (cx - origin_x)];
                    const int cave = component.max_y < surface_y;
                    const char *stage;
                    switch (component.dominant) {
                        case BLOCK_COAL_ORE:
                        case BLOCK_IRON_ORE:
                        case BLOCK_GOLD_ORE:
                        case BLOCK_DIAMOND_ORE:
                        case BLOCK_REDSTONE_ORE:
                        case BLOCK_LAPIS_ORE:
                            stage = "carve/terrain_cell (ore stranded by cave)";
                            break;
                        case BLOCK_WOOD:
                        case BLOCK_LEAVES:
                            stage = "tree structure";
                            break;
                        case BLOCK_CACTUS:
                        case BLOCK_SUGAR_CANE:
                            stage = "plant structure";
                            break;
                        default:
                            stage = "terrain/carve";
                    }
                    (void)fprintf(stderr,
                                  "  FLOATING seed=%u ver=%u category=%s "
                                  "world=(%d..%d,%d..%d,%d..%d) chunk=(%d,%d) "
                                  "region=(%d,%d) material=%u size=%d "
                                  "surface_y=%d support=none cave=%s "
                                  "stage=%s\n",
                                  seed, MINENANO_WORLDGEN_VERSION,
                                  names[category_index],
                                  component.min_x, component.max_x,
                                  component.min_y, component.max_y,
                                  component.min_z, component.max_z,
                                  chunk_x, chunk_z, region_x, region_z,
                                  (unsigned)component.dominant,
                                  component.size, surface_y,
                                  cave ? "yes" : "no", stage);
                    if (component.above_surface)
                        (void)fprintf(stderr,
                                      "    ABOVE-SURFACE: this component has "
                                      "cell(s) over their column's surface\n");
                }
            }
    return findings;
}

/* Distant level: a derived LOD1 cell whose six neighbours are all air would
   draw material hanging in the sky from far away. */
static int floating_lod_cells(uint32_t seed, int origin_x, int origin_z,
                              int span) {
    int suspects = 0;
    for (int gz = origin_z; gz < origin_z + span; gz += LOD1_CELL)
        for (int gx = origin_x; gx < origin_x + span; gx += LOD1_CELL)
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
                    if (lod1_derive_cell(seed, MINENANO_WORLDGEN_VERSION, nx,
                                         ny, nz) != BLOCK_AIR)
                        ++neighbours;
                }
                if (neighbours == 0) {
                    ++suspects;
                    if (suspects <= REPORT_LIMIT)
                        (void)fprintf(stderr,
                                      "  FLOATING LOD CELL seed=%u "
                                      "cell=(%d,%d,%d) material=%u\n",
                                      seed, gx, y, gz, (unsigned)here);
                }
            }
    return suspects;
}

int main(void) {
    int seeds_with_findings = 0;
    int total_findings = 0;
    int category[6] = {0, 0, 0, 0, 0, 0};   /* A, B, C, spare, D, E */
    int lod_suspects = 0;

    for (int i = 0; i < SEED_COUNT; ++i) {
        const uint32_t seed = stress_seed(i);
        /* Spread the boxes over the map, deterministic in the seed index. */
        const int origin_x = 8 + (i * 137) % (WORLD_WIDTH - BOX - 16);
        const int origin_z = 8 + (i * 349) % (WORLD_DEPTH - BOX - 16);
        int category_probe[6] = {0, 0, 0, 0, 0, 0};
        const int findings =
            scan_box(seed, origin_x, origin_z, 1, category_probe);
        if (findings < 0) {
            (void)fprintf(stderr,
                          "section generation failed for seed %u at (%d,%d)\n",
                          seed, origin_x, origin_z);
            ++failures;
            continue;
        }
        for (int c = 0; c < 6; ++c) category[c] += category_probe[c];
        total_findings += findings;
        if (findings > 0) ++seeds_with_findings;
        lod_suspects += floating_lod_cells(
            seed, origin_x + BOX / 4, origin_z + BOX / 4, BOX / 2);
    }

    (void)printf("floating structures: %d seeds, %d scan boxes of %dx%dx%d, "
                 "%d floating component(s) on %d seed(s)\n",
                 SEED_COUNT, SEED_COUNT, BOX, WORLD_HEIGHT, BOX,
                 total_findings, seeds_with_findings);
    (void)printf("categories: A isolated=%d B 1x1xN column=%d C volume=%d "
                 "D edge-cut(unproven)=%d (of which above-surface=%d) "
                 "E proven above-surface=%d\n",
                 category[0], category[1], category[2], category[4],
                 category[3], category[5]);
    (void)printf("lod1: %d detached cell(s) over %d seeds\n", lod_suspects,
                 SEED_COUNT);

    /* The reported symptom is material a player can SEE hanging in the air.
       Anything else is classified and reported, not failed: underground
       findings are the known carve behaviour pending a gameplay decision. */
    CHECK(category[5] == 0,
          "%d floating component(s) have cells ABOVE their column's surface: "
          "material hanging in the sky", category[5]);
    CHECK(lod_suspects == 0,
          "%d LOD1 cell(s) have all six neighbours in air", lod_suspects);

    if (failures != 0) {
        (void)fprintf(stderr, "floating structures: %d failure(s)\n", failures);
        return 1;
    }
    (void)puts("all floating-structure checks passed");
    return 0;
}
