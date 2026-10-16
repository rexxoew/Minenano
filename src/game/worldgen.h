#ifndef MINENANO_WORLDGEN_H
#define MINENANO_WORLDGEN_H

#include <stddef.h>
#include <stdint.h>

/* Stored in MNR2 world.dat. Bumping it invalidates generated terrain: the
   loader refuses worlds whose generator version it cannot reproduce.

   Version 5 is the "smooth coast" generator over version 4's transitions:
   gentle beach ramp (no 5-block cliff, sand feathering +2/+3, ridge damped
   near the shore with quadratic blend over a wider 0.14 band), wider beach
   biome band (SEA+3), denser forests (oak/birch) and taiga spruce, full snow
   cover in taiga/tundra with 100% spruce pines, open plains with rare
   solitaries.

   Version 6 is the "full country" generator over version 5's coast: three
   Beta-flavoured biomes (shrubland steppe, seasonal forest, ice plains),
   each with its own surface/trees/cover/tint rules, plus three small
   deterministic structures (stone circle, dead tree, ice spike).
   Older worlds are refused, as agreed, because their region records hold
   terrain this build cannot reproduce.

   Version 7 keeps version 6's terrain and fixes two decoration-ground
   mismatches at the rules (no post-erase): clay blobs stay submerged
   (sugar cane anchored on shore sand no longer stands on stamped clay),
   and the lake stone/gravel rim yields to a claimed plant anchor.
   Placement hashes ignore the version (WORLDGEN_LAYOUT_VERSION, frozen
   at 6), so no tower, tree or pyramid moves with the bump — only the two
   rules above change bytes. A full reseed of existing saves is still the
   price, as with every terrain change.

   Version 8 is the "Beta country" generator over version 7's rules: steep
   faces shed grass and snow and show rock (the era's cliff bands), and rare
   springs pour waterfalls down cliff faces as flowing water. Both rules read
   neighbour heights through the memoized surface function, so the oracle and
   the section stamp agree by construction; tree, structure and lake
   placement hashes are untouched (layout still frozen at 6). Older worlds
   are refused, as agreed, because their region records hold terrain this
   build cannot reproduce.

   Version 9 keeps version 8's terrain and fixes one structure defect at the
   rules: a ruin wall stone now requires the stone below it to exist. The ruin
   floor has 18% gaps and its height reference is the centre column's surface,
   so on a sloped site a wall stone could survive over a gap and stand as a
   single block above the local surface (the one proven above-surface float the
   structure audit reported). Placement hashes are untouched (layout still at
   6), so no site moves; the only byte that changes is the strutted wall stone,
   which is now absent. Older worlds are refused, as with every terrain change.

   Version 10 is the "Beta census" generator over version 9: rules measured
   against Beta 1.7.3 with tests/terrain_census.c and corrected where they
   were off by multiples. Ores follow the era's height ranges and per-chunk
   counts (iron to y 63, ~77 per chunk instead of ~5 under y 32; redstone,
   gold, diamond and coal raised to match) as thinned veins; cave cells at
   y <= 10 hold lava like the era's carver; lava lakes stay underground nine
   times in ten (surface lava fell from 7.8% of chunks to under 1%); plains
   and tundra are treeless and savanna/shrubland/swamp keep only the bonus
   tree, with the era's species mix (forest birch 1 in 5, big oaks, no
   acacia or bushes); dead bushes only in the desert, ~2 per chunk. Layout
   hashes stay frozen at 6, so no surviving tree or structure moves. Older
   worlds are refused, as with every terrain change.

   Version 11 adds the era's monster dungeons over version 10: cobblestone rooms
   dug into rock beside caves, a monster spawner in the middle and one or two
   chests on the walls (8 tries per chunk, see docs/DUNGEONS.md). Replaces the
   old torch-lit empty shell. Older worlds are refused. */
#define MINENANO_WORLDGEN_VERSION 11u

/* Nether generation version: a separate lineage from the overworld's, so
   region records stamped (nether-seed, 110) never collide with overworld
   ones and the oracle tests (which pin the overworld version) are untouched. v110 adds
   the fortress ruins; older Nether records regenerate under the new key. */
#define MINENANO_NETHER_VERSION 110u

#define WORLDGEN_OK 0
#define WORLDGEN_UNSUPPORTED_VERSION (-1)
#define WORLDGEN_INVALID_COORD (-2)

/* Named sea level shared by terrain, beaches and spawn rules. */
#define WORLD_SEA_LEVEL 64

/* Biome IDs are stable and append-only (persisted only as derived data). */
enum {
    BIOME_PLAINS = 0,
    BIOME_FOREST,
    BIOME_DESERT,
    BIOME_TAIGA,
    /* Added by generator version 2. */
    BIOME_SWAMP,
    BIOME_JUNGLE,
    BIOME_SAVANNA,
    BIOME_MOUNTAINS,
    BIOME_OCEAN,
    BIOME_BEACH,
    BIOME_TUNDRA,
    /* Added by generator version 6. Appended only: old values never move. */
    BIOME_SHRUBLAND,
    BIOME_SEASONAL,
    BIOME_ICE_PLAINS,
    BIOME_COUNT
};

/* Fills exactly one 16x16x16 section, indexed [y][z][x] with global block
   coordinates gx = chunk_x*16 + lx and so on. Same seed, version and
   coordinates always produce identical bytes regardless of load order. */
int worldgen_generate_section(uint32_t seed, uint32_t version, int chunk_x,
                              int section_y, int chunk_z, uint8_t *blocks,
                              uint8_t *meta);

/* Adapter matching the WorldConfig streaming callback signature. */
int worldgen_generate_section_callback(void *context, uint32_t seed,
                                       uint32_t version, int chunk_x,
                                       int section_y, int chunk_z,
                                       uint8_t *blocks, uint8_t *meta);

/* Nether section generation (version MINENANO_NETHER_VERSION only): bedrock
   shell at y 0 and y 127, netherrack mass under a noise heightfield,
   stationary lava lakes where the field dips to 32 and under, soul-sand
   shores, glowstone blobs under the ceiling. Same determinism contract as
   the overworld entry above. */
int worldgen_nether_section(uint32_t seed, int chunk_x, int section_y,
                            int chunk_z, uint8_t *blocks, uint8_t *meta);

/* Nether streaming adapter (version-checked). */
int worldgen_nether_callback(void *context, uint32_t seed, uint32_t version,
                             int chunk_x, int section_y, int chunk_z,
                             uint8_t *blocks, uint8_t *meta);

/* Deterministic surface height for a column: 1..121, leaving headroom for
   trees and structures below Y=127. */
int worldgen_surface_height(uint32_t seed, uint32_t version, int global_x,
                            int global_z);

/* FASE-1 exact-key memo for surface_height (10 KiB static, pure function so
   entries never go stale; a hit returns the identical int). Harness A/B
   switch plus exact counters (calls/hits/misses). Default ON (adopted:
   2.17x derivation, 0px over scenes x seeds); the setter re-runs the A/B.
   See docs/LOD_DERIVATION_OPTIMIZATION.md. */
void worldgen_memo_enable(int enabled);
void worldgen_memo_stats(uint64_t *calls, uint64_t *hits, uint64_t *misses);
void worldgen_memo_reset_stats(void);

/* Complete test oracle for one generated cell, including trees, ground cover
   and structures, so it always matches worldgen_generate_section. Performs no
   disk I/O. */
int worldgen_block_at(uint32_t seed, uint32_t version, int x, int y, int z,
                      uint8_t *out);

/* Stable biome classification from separate low-frequency climate fields plus
   the height classes (ocean, beach, mountains) the coastline needs. */
uint8_t worldgen_biome_at(uint32_t seed, uint32_t version, int global_x,
                          int global_z);

/* Packed 0xRRGGBB tints for grass tops and leaves by biome. Looked up from
   the cached biome mask; no noise runs in the per-pixel renderer loop. */
uint32_t worldgen_grass_tint(uint8_t biome);
uint32_t worldgen_leaf_tint(uint8_t biome);

/* Human-readable biome name (3x5 font: A-Z, space and '-'). */
const char *worldgen_biome_name(uint8_t biome);

/* --- Small deterministic structures ---------------------------------- */

#define WORLDGEN_FEATURE_LIMIT 9
/* One structure candidate per 96x96 block cell. Smaller cells than the old
   128 are what gives the map enough candidates for all five types to appear:
   a 16-block village cannot fit in a smaller cell, so 96 is the floor. */
#define FEATURE_CELL_SIZE 96

enum {
    FEATURE_NONE = 0,
    FEATURE_TOWER,
    FEATURE_VILLAGE,
    /* Added by generator version 2. */
    FEATURE_CABIN,
    FEATURE_PYRAMID,
    FEATURE_RUIN,
    /* Added by generator version 4. Appended only: old values never move. */
    FEATURE_WELL,
    FEATURE_DOCK,
    FEATURE_CAIRN,
    FEATURE_CAMP,
    FEATURE_SWAMP_HUT,
    FEATURE_ARCH,
    FEATURE_STALL,
     FEATURE_LIGHTHOUSE,
     FEATURE_OASIS,
     /* Added by generator version 6. Appended only: old values never move. */
     FEATURE_STONE_CIRCLE,
     FEATURE_DEAD_TREE,
     FEATURE_ICE_SPIKE
};

typedef struct {
    uint8_t type;               /* FEATURE_* */
    uint8_t rotation;           /* 0..3, picks the doorway side */
    int16_t anchor_x, anchor_z; /* Global block coordinates of the anchor. */
    uint32_t id;                /* Stable identity; also the priority key. */
} WorldFeature;

/* Enumerates the seed-deterministic features whose bounded footprint
   intersects the chunk, sorted by id so the result never depends on query
   order. Returns the count (<= WORLDGEN_FEATURE_LIMIT). */
size_t worldgen_features_for_chunk(uint32_t seed, uint32_t version,
                                   int chunk_x, int chunk_z,
                                   WorldFeature out[WORLDGEN_FEATURE_LIMIT]);

/* Bounding span in blocks for one feature type (used by the tree and ground
   cover rules to stay out of a footprint). */
int worldgen_feature_span(uint8_t type);

/* Monster dungeons (generator v11). Spawner centres of the dungeons whose
   centre lies inside the chunk: out[i] = {x, y, z} of the spawner block.
   Returns the count (<= max, at most 8). Pure in (seed, version, chunk). */
int worldgen_dungeon_spawners_in_chunk(uint32_t seed, uint32_t version,
                                       int chunk_x, int chunk_z,
                                       int out[][3], int max);

/* 1 when (x, y, z) is the cell of a dungeon chest the generator places. The
   game fills such a chest with era loot the first time it is opened. */
int worldgen_dungeon_chest_at(uint32_t seed, uint32_t version, int x, int y,
                              int z);

#endif
