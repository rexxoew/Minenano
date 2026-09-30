#ifndef MINENANO_WORLDGEN_H
#define MINENANO_WORLDGEN_H

#include <stddef.h>
#include <stdint.h>

/* Stored in MNR2 world.dat. Bumping it invalidates generated terrain: the
   loader refuses worlds whose generator version it cannot reproduce.

   Version 4 is the "transitions and water" generator over version 3's living
   world: feathered biome fringes (patchy upper beaches, shore sand/gravel
   dabs, feathered mountain snowline), tapered bedrock 0-4 and breathing
   topsoil 3-5, pumpkins, fairy-ring mushrooms, clay blobs on shores, water
   and lava lakes with rims, buried mossy-cobble dungeons, and nine small
   structures (well, dock, cairn, camp, swamp hut, arch, market stall,
   lighthouse, oasis). Older worlds are refused, as agreed, because their
   region records hold terrain this build cannot reproduce. */
#define MINENANO_WORLDGEN_VERSION 4u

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

/* Deterministic surface height for a column: 1..121, leaving headroom for
   trees and structures below Y=127. */
int worldgen_surface_height(uint32_t seed, uint32_t version, int global_x,
                            int global_z);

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
    FEATURE_OASIS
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

#endif
