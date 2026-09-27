#include "worldgen.h"
#include "game.h"

#include <string.h>

/* Deterministic terrain generation for the finite 864x864x128 world. Every
   output cell derives from global coordinates, so chunk borders are seams by
   construction: neighboring sections independently compute the same field
   values. No allocation happens during generation.

   Version 3 ("living world") keeps that property and adds, in stamping order:
   ten biomes, five tree species, ground cover (tall grass, flowers,
   mushrooms, sugar cane, cactus, dead bush, snow) and five structure types
   (tower, village with farm and lamps, cabin, desert pyramid, ruin), with
   dwellings in the Beta village look. The single-cell oracle
   worldgen_block_at walks the same rules in the same order, which is what
   tests/test_worldgen_integrity.c verifies cell by cell. */

#define WORLDGEN_WG(v) ((v) == MINENANO_WORLDGEN_VERSION)

/* ------------------------------------------------------------------------- */
/* Hash / noise helpers (integers only, deterministic across devices)         */
/* ------------------------------------------------------------------------- */

static uint32_t hash_u32(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

static uint32_t hash3(int x, int y, int z, uint32_t salt) {
    return hash_u32((uint32_t)x * 0x9e3779b1u ^ (uint32_t)y * 0x85ebca77u ^
                    (uint32_t)z * 0xc2b2ae3du ^ salt);
}

static uint32_t hash4(int x, int y, int z, uint32_t w, uint32_t salt) {
    return hash_u32((uint32_t)x * 0x9e3779b1u ^ (uint32_t)y * 0x85ebca77u ^
                    (uint32_t)z * 0xc2b2ae3du ^ (uint32_t)w * 0x27d4eb2fu ^
                    salt);
}

static float grid3(int x, int y, int z, uint32_t salt) {
    return (float)(hash3(x, y, z, salt) >> 8) * (1.0f / 16777216.0f);
}

static float smooth_curve(float t) { return t * t * (3.0f - 2.0f * t); }

/* floor without libm; terrain coordinates are small so this is bit-exact. */
static int wg_floorf(float value) {
    const int truncated = (int)value;
    return value < (float)truncated ? truncated - 1 : truncated;
}

static float noise2(float x, float z, uint32_t salt) {
    const int ix = wg_floorf(x), iz = wg_floorf(z);
    const float fx = smooth_curve(x - (float)ix);
    const float fz = smooth_curve(z - (float)iz);
    const float v00 = grid3(ix, 0, iz, salt), v10 = grid3(ix + 1, 0, iz, salt);
    const float v01 = grid3(ix, 0, iz + 1, salt);
    const float v11 = grid3(ix + 1, 0, iz + 1, salt);
    const float top = v00 + (v10 - v00) * fx;
    const float bottom = v01 + (v11 - v01) * fx;
    return top + (bottom - top) * fz;
}

static float fbm2(float x, float z, uint32_t salt) {
    return noise2(x, z, salt) * 0.62f +
           noise2(x * 2.03f, z * 2.03f, salt + 1u) * 0.26f +
           noise2(x * 4.11f, z * 4.11f, salt + 2u) * 0.12f;
}

static float noise3(float x, float y, float z, uint32_t salt) {
    const int ix = wg_floorf(x), iy = wg_floorf(y), iz = wg_floorf(z);
    const float fx = smooth_curve(x - (float)ix);
    const float fy = smooth_curve(y - (float)iy);
    const float fz = smooth_curve(z - (float)iz);
    const float c000 = grid3(ix, iy, iz, salt);
    const float c100 = grid3(ix + 1, iy, iz, salt);
    const float c010 = grid3(ix, iy + 1, iz, salt);
    const float c110 = grid3(ix + 1, iy + 1, iz, salt);
    const float c001 = grid3(ix, iy, iz + 1, salt);
    const float c101 = grid3(ix + 1, iy, iz + 1, salt);
    const float c011 = grid3(ix, iy + 1, iz + 1, salt);
    const float c111 = grid3(ix + 1, iy + 1, iz + 1, salt);
    const float x00 = c000 + (c100 - c000) * fx;
    const float x10 = c010 + (c110 - c010) * fx;
    const float x01 = c001 + (c101 - c001) * fx;
    const float x11 = c011 + (c111 - c011) * fx;
    const float y0 = x00 + (x10 - x00) * fy;
    const float y1 = x01 + (x11 - x01) * fy;
    return y0 + (y1 - y0) * fz;
}

/* ------------------------------------------------------------------------- */
/* Height, climate and biome                                                 */
/* ------------------------------------------------------------------------- */

#define SHORE_LEVEL 0.36f
#define SHORE_SLOPE 46.0f
/* Height budget: sea 64, peaks up to 121, floor down to ~10. */
#define HEIGHT_MIN 1
#define HEIGHT_MAX 121
/* Rock and snow lines. Above MOUNTAIN_LEVEL the biome is MOUNTAINS and the
   surface turns to stone; above SNOW_LEVEL it turns white. TREE_LINE keeps
   the peaks bare. */
#define MOUNTAIN_LEVEL 96
/* Climate cut points. The fields are smooth low-frequency noise whose values
   fill roughly 0.2..0.85 across the map (measured with the histogram in
   tests/), so the cuts sit where each class actually gets a share of terrain
   instead of a thin tail: taiga a quarter, warm climates a quarter, and
   desert/jungle/swamp a few percent each. */
#define TAIGA_LEVEL 0.34f      /* below this it is cold */
#define WARM_LEVEL 0.55f       /* above this the hot classes apply */
#define DRY_LEVEL 0.36f        /* hot and this dry: desert */
#define SAVANNA_LEVEL 0.50f    /* hot and dry-ish: savanna */
#define WET_LEVEL 0.56f        /* wet: the warm band's swamp/lowland cut */
#define SWAMP_LEVEL 0.53f      /* wet and warm enough for a temperate swamp */
#define JUNGLE_LEVEL 0.66f     /* hot and this wet: jungle */
#define FOREST_LEVEL 0.54f     /* temperate and this wet: forest */
#define SNOW_LEVEL 104
#define TREE_LINE 106

int worldgen_surface_height(uint32_t seed, uint32_t version, int global_x,
                            int global_z) {
    if (!WORLDGEN_WG(version)) return WORLDGEN_UNSUPPORTED_VERSION;
    if (global_x < 0 || global_x >= WORLD_WIDTH || global_z < 0 ||
        global_z >= WORLD_DEPTH)
        return WORLDGEN_INVALID_COORD;
    const float fx = (float)global_x, fz = (float)global_z;
    const float continent = fbm2(fx * 0.0068f, fz * 0.0068f, seed);
    const float detail = fbm2(fx * 0.031f, fz * 0.031f, seed ^ 0x51ed2701u);
    const float ridge = fbm2(fx * 0.0115f + 37.0f, fz * 0.0115f + 91.0f,
                             seed ^ 0x2545f491u);
    /* One continuous ramp keeps shorelines walkable: the continental mask
       maps straight onto the height axis around the named sea level. */
    float height = (float)WORLD_SEA_LEVEL + (continent - SHORE_LEVEL) * SHORE_SLOPE;
    if (continent >= SHORE_LEVEL) {
        height += detail * 6.0f + ridge * ridge * 22.0f;
    } else {
        height += detail * 2.0f;
        /* Ocean floors slope down but never to the void. */
        height -= (SHORE_LEVEL - continent) * 26.0f;
    }
    int result = (int)(height + 0.5f);
    if (result < HEIGHT_MIN) result = HEIGHT_MIN;
    if (result > HEIGHT_MAX) result = HEIGHT_MAX;
    return result;
}

/* Height decides the coastal and alpine classes, the two climate fields the
   inland ones. Order counts: a cold shallow shore is a frozen taiga shore,
   not a warm beach. */
static uint8_t biome_classify(float temperature, float moisture, int height) {
    if (height <= WORLD_SEA_LEVEL - 2) return (uint8_t)BIOME_OCEAN;
    if (height <= WORLD_SEA_LEVEL + 1)
        return temperature < TAIGA_LEVEL ? (uint8_t)BIOME_TAIGA
                                         : (uint8_t)BIOME_BEACH;
    if (height >= MOUNTAIN_LEVEL) return (uint8_t)BIOME_MOUNTAINS;
    if (temperature < TAIGA_LEVEL) return (uint8_t)BIOME_TAIGA;
    if (temperature > WARM_LEVEL) {
        if (moisture < DRY_LEVEL) return (uint8_t)BIOME_DESERT;
        if (moisture < SAVANNA_LEVEL) return (uint8_t)BIOME_SAVANNA;
        if (moisture > JUNGLE_LEVEL) return (uint8_t)BIOME_JUNGLE;
        if (moisture > WET_LEVEL && height <= WORLD_SEA_LEVEL + 6)
            return (uint8_t)BIOME_SWAMP;
        return (uint8_t)BIOME_PLAINS;
    }
    if (temperature > 0.42f && moisture > SWAMP_LEVEL &&
        height <= WORLD_SEA_LEVEL + 6)
        return (uint8_t)BIOME_SWAMP;
    if (moisture > FOREST_LEVEL) return (uint8_t)BIOME_FOREST;
    return (uint8_t)BIOME_PLAINS;
}

uint8_t worldgen_biome_at(uint32_t seed, uint32_t version, int global_x,
                          int global_z) {
    if (!WORLDGEN_WG(version)) return (uint8_t)BIOME_PLAINS;
    const float fx = (float)global_x, fz = (float)global_z;
    /* Separate climate fields so inland biome borders ignore height borders. */
    const float temperature = fbm2(fx * 0.0052f + 511.0f, fz * 0.0052f + 97.0f,
                                   seed ^ 0x2f9e44c9u);
    const float moisture = fbm2(fx * 0.0068f - 313.0f, fz * 0.0068f + 41.0f,
                                seed ^ 0x77a1b3d0u);
    const int height = worldgen_surface_height(seed, version, global_x,
                                               global_z);
    if (height < 0) return (uint8_t)BIOME_PLAINS;
    return biome_classify(temperature, moisture, height);
}

const char *worldgen_biome_name(uint8_t biome) {
    switch (biome) {
    case BIOME_FOREST: return "FOREST";
    case BIOME_DESERT: return "DESERT";
    case BIOME_TAIGA: return "TAIGA";
    case BIOME_SWAMP: return "SWAMP";
    case BIOME_JUNGLE: return "JUNGLE";
    case BIOME_SAVANNA: return "SAVANNA";
    case BIOME_MOUNTAINS: return "MOUNTAINS";
    case BIOME_OCEAN: return "OCEAN";
    case BIOME_BEACH: return "BEACH";
    default: return "PLAINS";
    }
}

/* Packed 0xRRGGBB tints. The raycaster looks these up from the cached biome
   mask, so no noise is evaluated in the per-pixel loop.

   These are the era's own colormap values for its biome grid — the colour set a
   grass block's texture was multiplied by, and the set a leaf block's was. They
   are colours of a *neutral* detail layer's multiply, not colours to blend an
   already-green texture toward (see tint_neutral in the renderer), which is why
   they read as olive rather than as the vivid green a texture is drawn in. The
   plains pair is the anchor: 0x91bd59 grass, 0x77ab2f foliage. */
uint32_t worldgen_grass_tint(uint8_t biome) {
    switch (biome) {
    case BIOME_FOREST: return 0x79c05au;
    case BIOME_DESERT: return 0xbfb755u;
    case BIOME_TAIGA:  return 0x86b783u;
    case BIOME_SWAMP:  return 0x6a7039u;
    case BIOME_JUNGLE: return 0x59c93cu;
    case BIOME_SAVANNA: return 0xbfb755u;
    case BIOME_MOUNTAINS: return 0x8ab689u;
    case BIOME_OCEAN: return 0x8eb971u;
    case BIOME_BEACH: return 0x91bd59u;
    default:           return 0x91bd59u;   /* plains */
    }
}

uint32_t worldgen_leaf_tint(uint8_t biome) {
    switch (biome) {
    case BIOME_FOREST: return 0x59ae30u;
    case BIOME_DESERT: return 0xaea42au;
    case BIOME_TAIGA:  return 0x68a464u;
    case BIOME_SWAMP:  return 0x6a7039u;
    case BIOME_JUNGLE: return 0x30bb0bu;
    case BIOME_SAVANNA: return 0xaea42au;
    case BIOME_MOUNTAINS: return 0x6da36bu;
    case BIOME_OCEAN: return 0x71a74du;
    case BIOME_BEACH: return 0x77ab2fu;
    default:           return 0x77ab2fu;   /* plains */
    }
}

/* ------------------------------------------------------------------------- */
/* Terrain cell                                                              */
/* ------------------------------------------------------------------------- */

/* Approximate classic ore veins with deterministic 3x2x3 patches; thresholds
   fall with depth like the classic progression. */
static uint8_t ore_at(int x, int y, int z, uint32_t salt) {
    const int gx = x / 3, gy = y / 2, gz = z / 3;
    if (y <= 12 && hash3(gx, gy, gz, salt ^ 0x31u) % 1700u == 0u)
        return BLOCK_DIAMOND_ORE;
    if (y <= 16 && hash3(gx, gy, gz, salt ^ 0x53u) % 720u == 0u)
        return BLOCK_REDSTONE_ORE;
    if (y <= 28 && hash3(gx, gy, gz, salt ^ 0x79u) % 1900u == 0u)
        return BLOCK_LAPIS_ORE;
    if (y <= 24 && hash3(gx, gy, gz, salt ^ 0x97u) % 1500u == 0u)
        return BLOCK_GOLD_ORE;
    if (y <= 32 && hash3(gx, gy, gz, salt ^ 0xb5u) % 1200u == 0u)
        return BLOCK_IRON_ORE;
    return BLOCK_AIR;
}

/* Snow cover turns the surface block white in taiga patches and above the
   snow line on mountains, nowhere else. Ground cover consults the same rule,
   so no blade of grass grows out of the snow. */
static int snow_covered(int gx, int gz, int height, uint8_t biome,
                        uint32_t seed) {
    if (biome == BIOME_MOUNTAINS) return height >= SNOW_LEVEL;
    if (biome == BIOME_TAIGA)
        return height > WORLD_SEA_LEVEL + 1 &&
               (hash3(gx, 0, gz, seed ^ 0x2d1f7a55u) % 100u) < 34u;
    return 0;
}

/* Surface block of a column: one rule shared by every cell of that column and
   by the ground-cover pass, so the two can never disagree. */
static uint8_t column_surface_block(int gx, int gz, int height, uint8_t biome,
                                    uint32_t seed) {
    if (height <= WORLD_SEA_LEVEL)
        return biome == BIOME_TAIGA ? BLOCK_GRAVEL : BLOCK_SAND;   /* sea floor */
    if (biome == BIOME_DESERT || biome == BIOME_BEACH) return BLOCK_SAND;
    if (snow_covered(gx, gz, height, biome, seed)) return BLOCK_SNOW_BLOCK;
    if (biome == BIOME_MOUNTAINS && height >= MOUNTAIN_LEVEL) return BLOCK_STONE;
    return BLOCK_GRASS;
}

/* Frozen shallows: a cold column whose floor is under water grows an ice
   sheet on the sea-level cell. */
static int column_frozen(int height, uint8_t biome) {
    return biome == BIOME_TAIGA && height < WORLD_SEA_LEVEL;
}

/* Terrain-only classification for one cell. Trees, ground cover and
   structures are applied afterwards by both the oracle and the section
   generator using the same rules. `sandy` follows the column's surface block
   so an ocean floor keeps its sand/sandstone column. */
static void terrain_cell(int gx, int gy, int gz, int height, uint8_t biome,
                         uint8_t surface_block, int frozen, uint32_t cave_salt,
                         uint32_t ore_salt, uint8_t *out) {
    if (gy == 0) {
        *out = BLOCK_BEDROCK;
        return;
    }
    if (gy > height) {
        if (gy > WORLD_SEA_LEVEL) {
            *out = BLOCK_AIR;
        } else if (frozen && gy == WORLD_SEA_LEVEL) {
            *out = BLOCK_ICE;
        } else {
            *out = BLOCK_WATER;
        }
        return;
    }
    const int sandy = surface_block == BLOCK_SAND ||
                      surface_block == BLOCK_SANDSTONE;
    if (gy < height - 3 && gy > 1) {
        const float cave = noise3((float)gx * 0.075f, (float)gy * 0.11f,
                                  (float)gz * 0.075f, cave_salt) * 0.68f +
                           noise3((float)gx * 0.16f, (float)gy * 0.24f,
                                  (float)gz * 0.16f, cave_salt + 1u) * 0.32f;
        if (cave > 0.63f) {
            *out = BLOCK_AIR;
            return;
        }
        if ((hash3(gx, gy, gz, ore_salt) % 512u) < 3u) {
            *out = BLOCK_COAL_ORE;
            return;
        }
        const uint8_t ore = ore_at(gx, gy, gz, ore_salt);
        if (ore != BLOCK_AIR) {
            *out = ore;
            return;
        }
    }
    if (gy == height) {
        *out = surface_block;
        return;
    }
    if (gy >= height - 3) {
        *out = sandy ? BLOCK_SAND : BLOCK_DIRT;
        return;
    }
    if (sandy && gy >= height - 6) {
        *out = BLOCK_SANDSTONE;
        return;
    }
    (void)biome;
    *out = BLOCK_STONE;
}

/* ------------------------------------------------------------------------- */
/* Deterministic trees                                                       */
/* ------------------------------------------------------------------------- */

/* One candidate per 16x16 chunk cell, offset inside the cell so a crown can
   cross into a neighbour: generating a section therefore inspects the 3x3
   neighbourhood of chunk anchors. */
enum {
    TREE_NONE = 0,
    TREE_OAK,
    TREE_BIRCH,
    TREE_SPRUCE,
    TREE_JUNGLE,
    TREE_ACACIA,
    TREE_BUSH
};

typedef struct {
    int x, z;      /* Global base column. */
    int ground;    /* Surface height at (x,z). */
    int trunk;     /* Trunk height above the ground surface. */
    int8_t lean_x, lean_z;   /* Acacia crown offset; 0 for other species. */
    uint8_t kind;  /* TREE_* */
} TreeAnchor;

#define TREE_TRUNK_MIN 4
#define TREE_TRUNK_SPAN 3

/* True when the cell lies under a tree trunk. */
static int tree_trunk_cell(const TreeAnchor *tree, int gx, int gy, int gz) {
    return gx == tree->x && gz == tree->z &&
           gy >= tree->ground + 1 && gy <= tree->ground + tree->trunk;
}

/* True when the cell lies inside a species' canopy. Both the oracle and the
   section stamping call this one predicate, so a crown can never be described
   two different ways. */
static int tree_leaf_cell(const TreeAnchor *tree, int gx, int gy, int gz) {
    const int top = tree->ground + tree->trunk;
    const int dx = gx - tree->x, dz = gz - tree->z;
    int radius;
    switch (tree->kind) {
    case TREE_BIRCH:
        if (gy < top - 2 || gy > top + 1) return 0;
        return dx >= -1 && dx <= 1 && dz >= -1 && dz <= 1;
    case TREE_SPRUCE: {
        /* Conical silhouette: one block of trunk between tiers. */
        if (gy < top - 4 || gy > top + 1) return 0;
        const int layer = top + 1 - gy;
        radius = layer <= 1 ? 0 : (layer <= 2 ? 1 : 2);
        break;
    }
    case TREE_JUNGLE: {
        if (gy < top - 3 || gy > top + 1) return 0;
        radius = gy <= top - 1 ? 3 : 1;
        break;
    }
    case TREE_ACACIA: {
        /* Flat, leaning umbrella crown. */
        if (gy < top - 1 || gy > top + 1) return 0;
        const int ox = dx - tree->lean_x, oz = dz - tree->lean_z;
        radius = gy == top + 1 ? 1 : 3;
        if (ox < -radius || ox > radius || oz < -radius || oz > radius)
            return 0;
        return !(radius == 3 && (ox == 3 || ox == -3) &&
                 (oz == 3 || oz == -3));
    }
    case TREE_BUSH: {
        if (gy < tree->ground + 1 || gy > tree->ground + 2) return 0;
        radius = gy <= tree->ground + 1 ? 2 : 1;
        break;
    }
    default:   /* oak */
        if (gy < top - 2 || gy > top + 1) return 0;
        radius = gy <= top - 1 ? 2 : 1;
        break;
    }
    if (dx < -radius || dx > radius || dz < -radius || dz > radius) return 0;
    /* Trim the four corners of the wide layers for a rounded crown. */
    if (radius == 2 && dx != 0 && dz != 0 && (dx == 2 || dx == -2) &&
        (dz == 2 || dz == -2))
        return 0;
    return 1;
}

static uint8_t tree_wood_block(uint8_t kind) {
    if (kind == TREE_BIRCH) return BLOCK_BIRCH_WOOD;
    if (kind == TREE_SPRUCE) return BLOCK_SPRUCE_WOOD;
    return BLOCK_WOOD;
}

static uint8_t tree_leaf_block(uint8_t kind) {
    if (kind == TREE_BIRCH) return BLOCK_BIRCH_LEAVES;
    if (kind == TREE_SPRUCE) return BLOCK_SPRUCE_LEAVES;
    return BLOCK_LEAVES;
}

/* Rejects anchors inside structure footprints; defined with the structures
   below, which only read height and biome. */
static int tree_blocked_by_feature(uint32_t seed, uint32_t version, int gx,
                                   int gz);
static int feature_for_cell(uint32_t seed, uint32_t version, int ax, int az,
                            WorldFeature *out);

static int tree_for_chunk(uint32_t seed, uint32_t version, int cx, int cz,
                          TreeAnchor *out) {
    const uint32_t h = hash4(cx, 0, cz, version, seed ^ 0x7f4a7c15u);
    const int gx = cx * 16 + (int)((h >> 8) % 16u);
    const int gz = cz * 16 + (int)((h >> 16) % 16u);
    const uint8_t biome = worldgen_biome_at(seed, version, gx, gz);
    unsigned presence;
    switch (biome) {
    case BIOME_JUNGLE: presence = 66; break;
    case BIOME_FOREST: presence = 58; break;
    case BIOME_TAIGA:  presence = 46; break;
    case BIOME_SWAMP:  presence = 30; break;
    case BIOME_SAVANNA: presence = 16; break;
    case BIOME_PLAINS: presence = 12; break;
    case BIOME_MOUNTAINS: presence = 10; break;
    default: return 0;   /* desert, beach and ocean stay bare */
    }
    if ((h % 100u) >= presence) return 0;
    const int ground = worldgen_surface_height(seed, version, gx, gz);
    if (ground <= WORLD_SEA_LEVEL + 1) return 0;   /* no trees on water/beach */
    if (ground > TREE_LINE) return 0;
    if (tree_blocked_by_feature(seed, version, gx, gz)) return 0;
    const uint32_t s = hash4(cx, 7, cz, version, seed ^ 0x2c9277b5u);
    const unsigned pick = s % 100u;
    uint8_t kind;
    switch (biome) {
    case BIOME_FOREST: kind = pick < 55 ? TREE_OAK : (pick < 82 ? TREE_BIRCH
                                                               : TREE_BUSH); break;
    case BIOME_TAIGA:  kind = pick < 80 ? TREE_SPRUCE : TREE_BIRCH; break;
    case BIOME_JUNGLE: kind = pick < 62 ? TREE_JUNGLE
                                        : (pick < 88 ? TREE_OAK : TREE_BUSH); break;
    case BIOME_SWAMP:  kind = pick < 62 ? TREE_BUSH : TREE_OAK; break;
    case BIOME_SAVANNA: kind = pick < 72 ? TREE_ACACIA : TREE_BUSH; break;
    case BIOME_MOUNTAINS: kind = pick < 74 ? TREE_SPRUCE : TREE_OAK; break;
    default: kind = pick < 76 ? TREE_OAK : TREE_BIRCH; break;   /* plains */
    }
    int trunk;
    switch (kind) {
    case TREE_BIRCH:  trunk = 5 + (int)((s >> 8) % 3u); break;    /* 5..7  */
    case TREE_SPRUCE: trunk = 6 + (int)((s >> 10) % 4u); break;   /* 6..9  */
    case TREE_JUNGLE: trunk = 7 + (int)((s >> 12) % 5u); break;   /* 7..11 */
    case TREE_ACACIA: trunk = 4 + (int)((s >> 14) % 3u); break;   /* 4..6  */
    case TREE_BUSH:   trunk = 1; break;
    default:          trunk = TREE_TRUNK_MIN +
                              (int)((s >> 16) % (uint32_t)TREE_TRUNK_SPAN);
                      break;
    }
    if (ground + trunk + 3 >= WORLD_HEIGHT) return 0;
    out->x = gx;
    out->z = gz;
    out->ground = ground;
    out->trunk = trunk;
    out->kind = kind;
    out->lean_x = 0;
    out->lean_z = 0;
    if (kind == TREE_ACACIA) {
        out->lean_x = (int8_t)(((s >> 20) & 1u) ? 1 : -1);
        out->lean_z = (int8_t)(((s >> 21) & 1u) ? 1 : -1);
    }
    return 1;
}

/* Full oracle for one cell, including trees. Anchors are collected once in
   the same (dz, dx) order as worldgen_generate_section, so trunks and canopies
   resolve identically. */
static int tree_cell(uint32_t seed, uint32_t version, int gx, int gy, int gz,
                     uint8_t *out) {
    const int cx = gx >> 4, cz = gz >> 4;
    TreeAnchor trees[9];
    int count = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ncx = cx + dx, ncz = cz + dz;
            if (ncx < 0 || ncx >= WORLD_CHUNKS_X || ncz < 0 ||
                ncz >= WORLD_CHUNKS_Z)
                continue;
            if (tree_for_chunk(seed, version, ncx, ncz, &trees[count]))
                ++count;
        }
    }
    for (int i = 0; i < count; ++i) {
        if (tree_trunk_cell(&trees[i], gx, gy, gz)) {
            *out = tree_wood_block(trees[i].kind);
            return 1;
        }
    }
    for (int i = 0; i < count; ++i) {
        if (tree_leaf_cell(&trees[i], gx, gy, gz)) {
            *out = tree_leaf_block(trees[i].kind);
            return 1;
        }
    }
    return 0;
}

/* Blocks a tree's crown can reach, clipped by the caller to the section. */
static void tree_bounds(const TreeAnchor *tree, int *min_x, int *max_x,
                        int *min_y, int *max_y, int *min_z, int *max_z) {
    int radius;
    switch (tree->kind) {
    case TREE_JUNGLE: radius = 3; break;
    case TREE_ACACIA: radius = 4; break;
    case TREE_BIRCH:  radius = 1; break;
    default:          radius = 2; break;   /* oak, spruce, bush */
    }
    *min_x = tree->x - radius;
    *max_x = tree->x + radius;
    *min_z = tree->z - radius;
    *max_z = tree->z + radius;
    *min_y = tree->ground - 1;
    *max_y = tree->ground + tree->trunk + 2;
}

/* ------------------------------------------------------------------------- */
/* Ground cover                                                              */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint8_t block;   /* BLOCK_* of the plant, or BLOCK_AIR for "nothing". */
    uint8_t count;   /* Stacked blocks above the surface (1..3). */
} PlantAnchor;

/* Per-biome cover weights out of 1000 columns. Tall grass dominates; flowers,
   mushrooms and dead bushes tint the biome without hiding the ground. */
static int plant_weights(uint8_t biome, unsigned *grass, unsigned *dandelion,
                         unsigned *rose, unsigned *brown, unsigned *red,
                         unsigned *dead) {
    switch (biome) {
    case BIOME_JUNGLE:
        *grass = 520; *dandelion = 20; *rose = 16; *brown = 12; *red = 8;
        *dead = 0; return 1;
    case BIOME_FOREST:
        *grass = 240; *dandelion = 22; *rose = 14; *brown = 14; *red = 10;
        *dead = 0; return 1;
    case BIOME_PLAINS:
        *grass = 260; *dandelion = 26; *rose = 16; *brown = 2; *red = 2;
        *dead = 0; return 1;
    case BIOME_SAVANNA:
        *grass = 300; *dandelion = 10; *rose = 6; *brown = 0; *red = 0;
        *dead = 14; return 1;
    case BIOME_SWAMP:
        *grass = 210; *dandelion = 10; *rose = 6; *brown = 40; *red = 26;
        *dead = 8; return 1;
    case BIOME_TAIGA:
        *grass = 130; *dandelion = 4; *rose = 2; *brown = 8; *red = 4;
        *dead = 0; return 1;
    case BIOME_MOUNTAINS:
        *grass = 90; *dandelion = 6; *rose = 4; *brown = 2; *red = 2;
        *dead = 0; return 1;
    default:
        return 0;   /* desert, beach and ocean have their own rules */
    }
}

/* One plant per column at most, deterministic in (seed, version, gx, gz).
   Sugar cane lines every shoreline; cacti and dead bushes own the desert;
   everything else grows on grass. */
static int plant_for_column(uint32_t seed, uint32_t version, int gx, int gz,
                            int surface, uint8_t surface_block, uint8_t biome,
                            PlantAnchor *out) {
    if (surface <= WORLD_SEA_LEVEL) return 0;
    const uint32_t h = hash3(gx, 0, gz, seed ^ 0x51c2f7a3u);
    /* Sugar cane: the era's rule — a sand shore one block above the water.
       The ground must be sand and a neighbouring column must lie under the
       sea surface, so cane never drifts inland onto dirt or grass. */
    if (surface == WORLD_SEA_LEVEL + 1 && surface_block == BLOCK_SAND &&
        (h % 1000u) < 420u) {
        static const int DX[4] = {1, -1, 0, 0};
        static const int DZ[4] = {0, 0, 1, -1};
        for (int d = 0; d < 4; ++d) {
            const int nh = worldgen_surface_height(seed, version, gx + DX[d],
                                                   gz + DZ[d]);
            if (nh >= 0 && nh <= WORLD_SEA_LEVEL) {
                out->block = BLOCK_SUGAR_CANE;
                out->count = (uint8_t)(1u + (h >> 10) % 3u);
                return 1;
            }
        }
    }
    if (biome == BIOME_DESERT) {
        const unsigned roll = h % 1000u;
        if (roll < 26u) {
            out->block = BLOCK_CACTUS;
            out->count = (uint8_t)(1u + (h >> 12) % 3u);
            return 1;
        }
        if (roll < 86u) {
            out->block = BLOCK_DEAD_BUSH;
            out->count = 1;
            return 1;
        }
        return 0;
    }
    if (biome == BIOME_OCEAN || biome == BIOME_BEACH) return 0;
    if (surface_block != BLOCK_GRASS && surface_block != BLOCK_DIRT) return 0;
    if (snow_covered(gx, gz, surface, biome, seed)) return 0;
    unsigned grass, dandelion, rose, brown, red, dead;
    if (!plant_weights(biome, &grass, &dandelion, &rose, &brown, &red, &dead))
        return 0;
    const unsigned roll = h % 1000u;
    unsigned cursor = grass;
    if (roll < cursor) { out->block = BLOCK_TALL_GRASS; out->count = 1; return 1; }
    cursor += dandelion;
    if (roll < cursor) { out->block = BLOCK_DANDELION; out->count = 1; return 1; }
    cursor += rose;
    if (roll < cursor) { out->block = BLOCK_ROSE; out->count = 1; return 1; }
    cursor += brown;
    if (roll < cursor) { out->block = BLOCK_BROWN_MUSHROOM; out->count = 1; return 1; }
    cursor += red;
    if (roll < cursor) { out->block = BLOCK_RED_MUSHROOM; out->count = 1; return 1; }
    cursor += dead;
    if (roll < cursor) { out->block = BLOCK_DEAD_BUSH; out->count = 1; return 1; }
    return 0;
}

/* True when the global column stands inside a structure footprint, so a trunk
   never grows through planks or a doorway. */
static int tree_blocked_by_feature(uint32_t seed, uint32_t version, int gx,
                                   int gz) {
    const int cell_x = gx / FEATURE_CELL_SIZE;
    const int cell_z = gz / FEATURE_CELL_SIZE;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ax = cell_x + dx, az = cell_z + dz;
            if (ax < 0 || az < 0) continue;
            WorldFeature feature;
            if (!feature_for_cell(seed, version, ax, az, &feature)) continue;
            const int span = worldgen_feature_span(feature.type);
            if (gx >= feature.anchor_x && gx < feature.anchor_x + span &&
                gz >= feature.anchor_z && gz < feature.anchor_z + span)
                return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Small deterministic structures                                            */
/* ------------------------------------------------------------------------- */

#define FEATURE_HOUSE_WALL 3
#define FEATURE_VILLAGE_SPAN 16   /* Four 5x5 houses on an 11-block pitch. */
#define FEATURE_HOUSE_PITCH 11
#define FEATURE_FARM_ORIGIN 5
#define FEATURE_FARM_SIZE 6

int worldgen_feature_span(uint8_t type) {
    switch (type) {
    case FEATURE_TOWER: return 3;
    case FEATURE_VILLAGE: return FEATURE_VILLAGE_SPAN;
    case FEATURE_CABIN: return 5;
    case FEATURE_PYRAMID: return 7;
    case FEATURE_RUIN: return 5;
    default: return 3;
    }
}

typedef struct {
    uint8_t type;
    uint8_t weight;
} FeaturePick;

/* Which structures a biome offers, with the weight that doubles as its
   percentage chance inside one FEATURE_CELL_SIZE cell. */
static const FeaturePick FEATURES_PLAINS[] = {
    {FEATURE_VILLAGE, 15}, {FEATURE_TOWER, 8}, {FEATURE_RUIN, 9}};
static const FeaturePick FEATURES_FOREST[] = {
    {FEATURE_CABIN, 18}, {FEATURE_TOWER, 7}, {FEATURE_RUIN, 8}};
static const FeaturePick FEATURES_TAIGA[] = {
    {FEATURE_CABIN, 18}, {FEATURE_TOWER, 7}};
static const FeaturePick FEATURES_MOUNTAINS[] = {
    {FEATURE_CABIN, 12}, {FEATURE_TOWER, 8}};
static const FeaturePick FEATURES_DESERT[] = {
    {FEATURE_PYRAMID, 10}, {FEATURE_RUIN, 8}};
static const FeaturePick FEATURES_SAVANNA[] = {
    {FEATURE_VILLAGE, 14}, {FEATURE_RUIN, 9}};
static const FeaturePick FEATURES_JUNGLE[] = {
    {FEATURE_RUIN, 11}, {FEATURE_TOWER, 7}};
static const FeaturePick FEATURES_SWAMP[] = {
    {FEATURE_RUIN, 11}, {FEATURE_CABIN, 10}};

static const FeaturePick *feature_table(uint8_t biome, int *count) {
    switch (biome) {
    case BIOME_PLAINS:
        *count = (int)(sizeof FEATURES_PLAINS / sizeof FEATURES_PLAINS[0]);
        return FEATURES_PLAINS;
    case BIOME_FOREST:
        *count = (int)(sizeof FEATURES_FOREST / sizeof FEATURES_FOREST[0]);
        return FEATURES_FOREST;
    case BIOME_TAIGA:
        *count = (int)(sizeof FEATURES_TAIGA / sizeof FEATURES_TAIGA[0]);
        return FEATURES_TAIGA;
    case BIOME_MOUNTAINS:
        *count = (int)(sizeof FEATURES_MOUNTAINS / sizeof FEATURES_MOUNTAINS[0]);
        return FEATURES_MOUNTAINS;
    case BIOME_DESERT:
        *count = (int)(sizeof FEATURES_DESERT / sizeof FEATURES_DESERT[0]);
        return FEATURES_DESERT;
    case BIOME_SAVANNA:
        *count = (int)(sizeof FEATURES_SAVANNA / sizeof FEATURES_SAVANNA[0]);
        return FEATURES_SAVANNA;
    case BIOME_JUNGLE:
        *count = (int)(sizeof FEATURES_JUNGLE / sizeof FEATURES_JUNGLE[0]);
        return FEATURES_JUNGLE;
    case BIOME_SWAMP:
        *count = (int)(sizeof FEATURES_SWAMP / sizeof FEATURES_SWAMP[0]);
        return FEATURES_SWAMP;
    default:
        *count = 0;
        return NULL;
    }
}

/* One candidate per FEATURE_CELL_SIZE x FEATURE_CELL_SIZE block cell. The
   biome at the cell centre picks the table; rarity, type, rotation and the
   in-cell anchor all come from the same hash, so the result is a pure
   function of (seed, version, cell) and never depends on load order. */
static int feature_for_cell(uint32_t seed, uint32_t version, int ax, int az,
                            WorldFeature *out) {
    const uint32_t h = hash4(ax, 0, az, version, seed ^ 0x5a17c0deu);
    const int centre_x = ax * FEATURE_CELL_SIZE + FEATURE_CELL_SIZE / 2;
    const int centre_z = az * FEATURE_CELL_SIZE + FEATURE_CELL_SIZE / 2;
    if (centre_x < 0 || centre_x >= WORLD_WIDTH || centre_z < 0 ||
        centre_z >= WORLD_DEPTH)
        return 0;
    const uint8_t biome = worldgen_biome_at(seed, version, centre_x, centre_z);
    int pick_count = 0;
    const FeaturePick *table = feature_table(biome, &pick_count);
    if (!table || pick_count <= 0) return 0;
    unsigned total = 0;
    for (int i = 0; i < pick_count; ++i) total += table[i].weight;
    if (total == 0u || (h % 100u) >= total) return 0;
    unsigned want = (h >> 8) % total;
    uint8_t type = table[pick_count - 1].type;
    for (int i = 0; i < pick_count; ++i) {
        if (want < table[i].weight) {
            type = table[i].type;
            break;
        }
        want -= table[i].weight;
    }
    const int span = worldgen_feature_span(type);
    const int room = FEATURE_CELL_SIZE - span - 4;
    const int x = ax * FEATURE_CELL_SIZE + 2 +
                  (int)((h >> 12) % (uint32_t)(room > 0 ? room : 1));
    const int z = az * FEATURE_CELL_SIZE + 2 +
                  (int)((h >> 20) % (uint32_t)(room > 0 ? room : 1));
    if (x < 0 || x + span >= WORLD_WIDTH || z < 0 || z + span >= WORLD_DEPTH)
        return 0;
    /* Sample the footprint: reject water and steep village sites. */
    const int max_slope = type == FEATURE_VILLAGE ? 3
                          : type == FEATURE_PYRAMID ? 3
                          : type == FEATURE_RUIN ? 5 : 4;
    const int step = span > 4 ? span / 4 : 1;
    int min_h = 1 << 30, max_h = -(1 << 30);
    for (int dz = 0; dz < span; dz += step) {
        for (int dx = 0; dx < span; dx += step) {
            const int hh = worldgen_surface_height(seed, version, x + dx,
                                                  z + dz);
            if (hh < 0) return 0;
            if (hh < min_h) min_h = hh;
            if (hh > max_h) max_h = hh;
            if (hh <= WORLD_SEA_LEVEL + 1) return 0;
        }
    }
    if (max_h - min_h > max_slope) return 0;
    out->type = type;
    out->rotation = (uint8_t)((h >> 26) & 3u);
    out->anchor_x = (int16_t)x;
    out->anchor_z = (int16_t)z;
    out->id = h;
    return 1;
}

/* Doorway mask shared by houses and cabins: one open cell per wall side. */
static int template_door(uint8_t rotation, int dx, int dz, int size) {
    switch (rotation & 3u) {
    case 0: return dz == 0 && dx == size / 2;
    case 1: return dx == size - 1 && dz == size / 2;
    case 2: return dz == size - 1 && dx == size / 2;
    default: return dx == 0 && dz == size / 2;
    }
}

/* One 5x5 dwelling in the Beta village look: cobblestone foundation, log
   corner pillars, plank (or timber) walls, a glass window per free wall, a
   closed wooden door on the rotation side, a torch inside, and a stepped
   pyramid roof that reads as pitched from every angle, including above.
   Used by villages and cabins; the roof material contrasts the walls. */
static int dwelling_cell(int gx, int gy, int gz, int hx, int hz, int ground,
                         uint8_t rotation, uint8_t wall_block,
                         uint8_t roof_block, int with_glass, uint8_t *out) {
    const int dx = gx - hx, dz = gz - hz;
    if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
    const int ly = gy - ground;
    if (ly == 0) {
        *out = BLOCK_COBBLESTONE;
        return 1;
    }
    if (ly >= 1 && ly <= FEATURE_HOUSE_WALL) {
        const int edge = dx == 0 || dx == 4 || dz == 0 || dz == 4;
        if (!edge) {
            /* Interior: a torch on the floor, otherwise open air. */
            if (ly == 1 && dx == 2 && dz == 2) {
                *out = BLOCK_TORCH;
                return 1;
            }
            return 0;
        }
        /* Log pillars on the four corners, full height. */
        if ((dx == 0 || dx == 4) && (dz == 0 || dz == 4)) {
            *out = BLOCK_WOOD;
            return 1;
        }
        /* Closed wooden door, two high, on the rotation side. */
        if (template_door(rotation, dx, dz, 5)) {
            if (ly <= 2) {
                *out = BLOCK_WOOD_DOOR;
                return 1;
            }
        } else if (with_glass && ly == 2 &&
                   ((dx == 2 && (dz == 0 || dz == 4)) ||
                    (dz == 2 && (dx == 0 || dx == 4)))) {
            *out = BLOCK_GLASS;
            return 1;
        }
        *out = wall_block;
        return 1;
    }
    /* Stepped pyramid roof: 5x5, then 3x3, then the cap. */
    if (ly == FEATURE_HOUSE_WALL + 1) {
        *out = roof_block;
        return 1;
    }
    if (ly == FEATURE_HOUSE_WALL + 2) {
        if (dx >= 1 && dx <= 3 && dz >= 1 && dz <= 3) {
            *out = roof_block;
            return 1;
        }
        return 0;
    }
    if (ly == FEATURE_HOUSE_WALL + 3) {
        if (dx == 2 && dz == 2) {
            *out = roof_block;
            return 1;
        }
        return 0;
    }
    return 0;
}

/* The village farm: farmland rows with crops around a water channel, ringed
   by a fence. 6x6 at anchor + FEATURE_FARM_ORIGIN. */
static int farm_cell(int gx, int gy, int gz, int fx, int fz, int ground,
                     uint8_t *out) {
    const int dx = gx - fx, dz = gz - fz;
    if (dx < 0 || dx >= FEATURE_FARM_SIZE || dz < 0 || dz >= FEATURE_FARM_SIZE)
        return 0;
    const int ly = gy - ground;
    const int ring = dx == 0 || dx == FEATURE_FARM_SIZE - 1 || dz == 0 ||
                     dz == FEATURE_FARM_SIZE - 1;
    if (ly == 0) {
        *out = ring ? BLOCK_COBBLESTONE : BLOCK_FARMLAND;
        return 1;
    }
    if (ly == 1) {
        if (ring) {
            *out = BLOCK_FENCE;
            return 1;
        }
        if (dx == 2 || dx == 3) return 0;   /* open water channel */
        *out = BLOCK_CROPS;
        return 1;
    }
    if (ly == 2) {
        /* Lamp posts on the four fence corners: a torch over each corner
           post, so the farm glows at night. */
        const int last = FEATURE_FARM_SIZE - 1;
        if ((dx == 0 || dx == last) && (dz == 0 || dz == last)) {
            *out = BLOCK_TORCH;
            return 1;
        }
        return 0;
    }
    return 0;
}

/* True when the template defines a block for the cell (including deliberate
   air such as a doorway). Mirrors the stamping in worldgen_generate_section. */
static int feature_template_cell(const WorldFeature *f, uint32_t seed,
                                 uint32_t version, int gx, int gy, int gz,
                                 uint8_t *out) {
    if (f->type == FEATURE_TOWER) {
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 2 || dz < 0 || dz > 2) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 1,
                                                   f->anchor_z + 1);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        if (ly == 0) {
            *out = BLOCK_COBBLESTONE;
            return 1;
        }
        if (ly >= 1 && ly <= 8) {
            if ((dx == 0 || dx == 2) && (dz == 0 || dz == 2)) {
                *out = BLOCK_WOOD;   /* corner posts; interior stays open */
                return 1;
            }
            return 0;
        }
        if (ly == 9 || ly == 10) {
            *out = BLOCK_PLANKS;
            return 1;
        }
        return 0;
    }
    if (f->type == FEATURE_VILLAGE) {
        for (int house = 0; house < 4; ++house) {
            const int hx = f->anchor_x + (house & 1) * FEATURE_HOUSE_PITCH;
            const int hz = f->anchor_z + (house >> 1) * FEATURE_HOUSE_PITCH;
            if (gx < hx || gx > hx + 4 || gz < hz || gz > hz + 4) continue;
            const int ground = worldgen_surface_height(seed, version, hx + 2,
                                                       hz + 2);
            if (ground < 0) continue;
            /* Doors face different sides so a village reads as a settlement;
               roofs alternate timber and cobblestone for the same reason. */
            const uint8_t rotation =
                (uint8_t)((f->rotation + (unsigned)house) & 3u);
            const uint8_t roof = ((unsigned)house + (f->id & 1u)) & 1u
                                     ? BLOCK_WOOD
                                     : BLOCK_COBBLESTONE;
            if (dwelling_cell(gx, gy, gz, hx, hz, ground, rotation,
                              BLOCK_PLANKS, roof, 1, out))
                return 1;
        }
        const int fx = f->anchor_x + FEATURE_FARM_ORIGIN;
        const int fz = f->anchor_z + FEATURE_FARM_ORIGIN;
        if (gx >= fx && gx < fx + FEATURE_FARM_SIZE && gz >= fz &&
            gz < fz + FEATURE_FARM_SIZE) {
            const int ground = worldgen_surface_height(seed, version,
                                                       fx + FEATURE_FARM_SIZE / 2,
                                                       fz + FEATURE_FARM_SIZE / 2);
            if (ground >= 0 && farm_cell(gx, gy, gz, fx, fz, ground, out))
                return 1;
        }
        /* Gravel lanes in the gaps between houses and farm, draped over the
           terrain's own surface so they read as paths from above. Bounded
           to the footprint: without the span guard the lanes leak across
           the whole feature cell. */
        {
            const int lx = gx - f->anchor_x, lz = gz - f->anchor_z;
            if (lx < 0 || lx >= FEATURE_VILLAGE_SPAN || lz < 0 ||
                lz >= FEATURE_VILLAGE_SPAN)
                return 0;
            const int lane_x = lx >= 5 && lx <= 10 && (lz <= 4 || lz >= 11);
            const int lane_z = lz >= 5 && lz <= 10 && (lx <= 4 || lx >= 11);
            if (lane_x || lane_z) {
                const int ground = worldgen_surface_height(seed, version, gx,
                                                           gz);
                if (ground >= 0 && gy == ground) {
                    *out = BLOCK_GRAVEL;
                    return 1;
                }
            }
        }
        return 0;
    }
    if (f->type == FEATURE_CABIN) {
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        /* Alternate timber each cell so neighbouring cabins differ. */
        const uint8_t wall = (f->id & 1u) ? BLOCK_SPRUCE_WOOD : BLOCK_WOOD;
        return dwelling_cell(gx, gy, gz, f->anchor_x, f->anchor_z, ground,
                             f->rotation, wall, BLOCK_PLANKS, 1, out);
    }
    if (f->type == FEATURE_PYRAMID) {
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 6 || dz < 0 || dz > 6) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 3,
                                                   f->anchor_z + 3);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        if (ly == 0) {
            *out = BLOCK_SANDSTONE;
            return 1;
        }
        if (ly < 0 || ly > 3) return 0;
        if (ly >= 2) {
            /* Solid stepped top, which is also the chamber's ceiling: the
               burial room below stays dark until the player brings light. */
            const int inset = ly;
            if (dx < inset || dx > 6 - inset || dz < inset || dz > 6 - inset)
                return 0;
            *out = BLOCK_SANDSTONE;
            return 1;
        }
        /* Level 1: a 5x5 sandstone ring around a 3x3 chamber, with one
           doorway on the rotation side. */
        const int on_ring = dx == 1 || dx == 5 || dz == 1 || dz == 5;
        if (!on_ring) {
            if (dx == 3 && dz == 3) {
                *out = BLOCK_TORCH;
                return 1;
            }
            return 0;   /* hollow chamber */
        }
        if (dx >= 1 && dx <= 5 && dz >= 1 && dz <= 5 &&
            template_door(f->rotation, dx - 1, dz - 1, 5)) {
            *out = BLOCK_AIR;   /* entrance */
            return 1;
        }
        *out = BLOCK_SANDSTONE;
        return 1;
    }
    if (f->type == FEATURE_RUIN) {
        const int dx = gx - f->anchor_x, dz = gz - f->anchor_z;
        if (dx < 0 || dx > 4 || dz < 0 || dz > 4) return 0;
        const int ground = worldgen_surface_height(seed, version,
                                                   f->anchor_x + 2,
                                                   f->anchor_z + 2);
        if (ground < 0) return 0;
        const int ly = gy - ground;
        const uint32_t h = hash3(gx, gy, gz, f->id ^ 0x9e3779b9u);
        if (ly == 0) {
            if ((h % 100u) < 18u) return 0;   /* gaps in the old floor */
            *out = (h % 5u) == 0u ? BLOCK_MOSSY_COBBLESTONE
                                  : BLOCK_COBBLESTONE;
            return 1;
        }
        if (ly < 1 || ly > 3) return 0;
        /* Two collapsed walls: a full run along one edge and a stub beside it. */
        const int wall = dz == 0 || (dx == 4 && dz <= 2);
        if (!wall) return 0;
        const int height_limit = 1 + (int)((f->id >> 8) % 3u);
        if (ly > height_limit) return 0;
        if ((h % 100u) < 22u) return 0;   /* missing stones */
        *out = (h % 5u) == 0u ? BLOCK_MOSSY_COBBLESTONE : BLOCK_COBBLESTONE;
        return 1;
    }
    return 0;
}

size_t worldgen_features_for_chunk(uint32_t seed, uint32_t version,
                                   int chunk_x, int chunk_z,
                                   WorldFeature out[WORLDGEN_FEATURE_LIMIT]) {
    if (!WORLDGEN_WG(version) || !out) return 0;
    if (chunk_x < 0 || chunk_x >= WORLD_CHUNKS_X || chunk_z < 0 ||
        chunk_z >= WORLD_CHUNKS_Z)
        return 0;
    const int block_x0 = chunk_x * 16, block_z0 = chunk_z * 16;
    const int cell_x = block_x0 / FEATURE_CELL_SIZE;
    const int cell_z = block_z0 / FEATURE_CELL_SIZE;
    size_t count = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ax = cell_x + dx, az = cell_z + dz;
            if (ax < 0 || az < 0) continue;
            WorldFeature feature;
            if (!feature_for_cell(seed, version, ax, az, &feature)) continue;
            const int span = worldgen_feature_span(feature.type);
            if (feature.anchor_x + span < block_x0 ||
                feature.anchor_x > block_x0 + 15 ||
                feature.anchor_z + span < block_z0 ||
                feature.anchor_z > block_z0 + 15)
                continue;
            if (count < WORLDGEN_FEATURE_LIMIT) out[count++] = feature;
        }
    }
    /* Insertion sort by id: query order must not change the result. */
    for (size_t i = 1; i < count; ++i) {
        const WorldFeature key = out[i];
        size_t j = i;
        while (j > 0 && out[j - 1].id > key.id) {
            out[j] = out[j - 1];
            --j;
        }
        out[j] = key;
    }
    return count;
}

/* Lowest-id feature covering the cell wins, matching the section stamp. */
static int feature_cell(uint32_t seed, uint32_t version, int gx, int gy,
                        int gz, uint8_t *out) {
    const int cell_x = gx / FEATURE_CELL_SIZE;
    const int cell_z = gz / FEATURE_CELL_SIZE;
    int found = 0;
    uint32_t best_id = 0;
    uint8_t best_block = BLOCK_AIR;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ax = cell_x + dx, az = cell_z + dz;
            if (ax < 0 || az < 0) continue;
            WorldFeature feature;
            if (!feature_for_cell(seed, version, ax, az, &feature)) continue;
            uint8_t value = BLOCK_AIR;
            if (!feature_template_cell(&feature, seed, version, gx, gy, gz,
                                       &value))
                continue;
            if (!found || feature.id < best_id) {
                found = 1;
                best_id = feature.id;
                best_block = value;
            }
        }
    }
    if (found) {
        *out = best_block;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Single-cell oracle (terrain, trees, ground cover and structures)          */
/* ------------------------------------------------------------------------- */

int worldgen_block_at(uint32_t seed, uint32_t version, int x, int y, int z,
                      uint8_t *out) {
    if (!WORLDGEN_WG(version)) return WORLDGEN_UNSUPPORTED_VERSION;
    if (!out || x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH ||
        y < 0 || y >= WORLD_HEIGHT)
        return WORLDGEN_INVALID_COORD;
    const uint32_t cave_salt = seed ^ 0x6f4f2311u;
    const uint32_t ore_salt = seed ^ 0x1b873593u;
    const int height = worldgen_surface_height(seed, version, x, z);
    if (height < 0) return height;
    const uint8_t biome = worldgen_biome_at(seed, version, x, z);
    const uint8_t surface_block = column_surface_block(x, z, height, biome,
                                                       seed);
    uint8_t value = BLOCK_AIR;
    terrain_cell(x, y, z, height, biome, surface_block,
                 column_frozen(height, biome), cave_salt, ore_salt, &value);
    uint8_t tree = BLOCK_AIR;
    if (tree_cell(seed, version, x, y, z, &tree)) {
        if (tree == BLOCK_WOOD || tree == BLOCK_BIRCH_WOOD ||
            tree == BLOCK_SPRUCE_WOOD)
            value = tree;   /* trunks always win */
        else if (value == BLOCK_AIR)
            value = tree;
    }
    /* Ground cover grows into open air only, exactly like the section stamp.
       Structure footprints stay clear: no flowers on house floors. */
    PlantAnchor plant;
    if (plant_for_column(seed, version, x, z, height, surface_block, biome,
                         &plant) &&
        !tree_blocked_by_feature(seed, version, x, z) &&
        y > height && y <= height + (int)plant.count && value == BLOCK_AIR)
        value = plant.block;
    /* Structures are stamped last and always win, including deliberate air. */
    uint8_t feature = BLOCK_AIR;
    if (feature_cell(seed, version, x, y, z, &feature)) value = feature;
    *out = value;
    return WORLDGEN_OK;
}

/* ------------------------------------------------------------------------- */
/* Section generation                                                        */
/* ------------------------------------------------------------------------- */

/* Stamps every block of one tree that falls inside this section. Canopies
   only fill air, trunks always win, and both come from the same predicates
   the oracle uses. */
static void stamp_tree(const TreeAnchor *tree, int base_x, int base_y,
                       int base_z, uint8_t *blocks, int trunk_pass) {
    int min_x, max_x, min_y, max_y, min_z, max_z;
    tree_bounds(tree, &min_x, &max_x, &min_y, &max_y, &min_z, &max_z);
    if (max_x < base_x || min_x > base_x + 15) return;
    if (max_z < base_z || min_z > base_z + 15) return;
    if (max_y < base_y || min_y > base_y + 15) return;
    const int x0 = min_x < base_x ? base_x : min_x;
    const int x1 = max_x > base_x + 15 ? base_x + 15 : max_x;
    const int z0 = min_z < base_z ? base_z : min_z;
    const int z1 = max_z > base_z + 15 ? base_z + 15 : max_z;
    const int y0 = min_y < base_y ? base_y : min_y;
    const int y1 = max_y > base_y + 15 ? base_y + 15 : max_y;
    for (int gy = y0; gy <= y1; ++gy) {
        const int ly = gy - base_y;
        for (int gz = z0; gz <= z1; ++gz) {
            const int lz = gz - base_z;
            for (int gx = x0; gx <= x1; ++gx) {
                const int lx = gx - base_x;
                const size_t i =
                    (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                if (trunk_pass) {
                    if (tree_trunk_cell(tree, gx, gy, gz))
                        blocks[i] = tree_wood_block(tree->kind);
                } else if (tree_leaf_cell(tree, gx, gy, gz) &&
                           blocks[i] == BLOCK_AIR) {
                    blocks[i] = tree_leaf_block(tree->kind);
                }
            }
        }
    }
}

int worldgen_generate_section(uint32_t seed, uint32_t version, int chunk_x,
                              int section_y, int chunk_z, uint8_t *blocks,
                              uint8_t *meta) {
    if (!WORLDGEN_WG(version)) return WORLDGEN_UNSUPPORTED_VERSION;
    if (!blocks || !meta || chunk_x < 0 || chunk_x >= WORLD_CHUNKS_X ||
        chunk_z < 0 || chunk_z >= WORLD_CHUNKS_Z || section_y < 0 ||
        section_y >= WORLD_SECTIONS_PER_COLUMN)
        return WORLDGEN_INVALID_COORD;
    const uint32_t cave_salt = seed ^ 0x6f4f2311u;
    const uint32_t ore_salt = seed ^ 0x1b873593u;
    const int base_x = chunk_x * 16;
    const int base_y = section_y * 16;
    const int base_z = chunk_z * 16;
    memset(meta, 0, (size_t)WORLD_SECTION_BLOCKS);
    /* Heights, biomes and surface blocks depend only on (gx, gz): compute the
       16x16 fields once per section instead of once per cell. */
    int heights[16][16];
    uint8_t biomes[16][16];
    uint8_t surfaces[16][16];
    for (int lz = 0; lz < 16; ++lz) {
        for (int lx = 0; lx < 16; ++lx) {
            const int gx = base_x + lx, gz = base_z + lz;
            const int h = worldgen_surface_height(seed, version, gx, gz);
            const uint8_t biome = worldgen_biome_at(seed, version, gx, gz);
            heights[lz][lx] = h;
            biomes[lz][lx] = biome;
            surfaces[lz][lx] = h < 0 ? BLOCK_GRASS
                                     : column_surface_block(gx, gz, h, biome,
                                                            seed);
        }
    }
    for (int ly = 0; ly < 16; ++ly) {
        const int gy = base_y + ly;
        for (int lz = 0; lz < 16; ++lz) {
            for (int lx = 0; lx < 16; ++lx) {
                const size_t i =
                    (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                if (gy > HEIGHT_MAX + 1) {
                    blocks[i] = BLOCK_AIR;
                    continue;
                }
                terrain_cell(base_x + lx, gy, base_z + lz, heights[lz][lx],
                             biomes[lz][lx], surfaces[lz][lx],
                             column_frozen(heights[lz][lx], biomes[lz][lx]),
                             cave_salt, ore_salt, &blocks[i]);
            }
        }
    }
    /* Stamp trees from the 3x3 chunk neighbourhood: canopies first, then
       trunks, so overlapping crowns agree with the single-cell oracle. */
    TreeAnchor trees[9];
    int tree_count = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int ncx = chunk_x + dx, ncz = chunk_z + dz;
            if (ncx < 0 || ncx >= WORLD_CHUNKS_X || ncz < 0 ||
                ncz >= WORLD_CHUNKS_Z)
                continue;
            if (tree_for_chunk(seed, version, ncx, ncz, &trees[tree_count]))
                ++tree_count;
        }
    }
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < tree_count; ++i)
            stamp_tree(&trees[i], base_x, base_y, base_z, blocks, pass);
    /* Structures are fetched before ground cover so one footprint mask
       serves both: plants stay out of houses (like the oracle), and the
       stamp below reuses the same feature list. */
    WorldFeature features[WORLDGEN_FEATURE_LIMIT];
    const size_t feature_count = worldgen_features_for_chunk(
        seed, version, chunk_x, chunk_z, features);
    uint8_t footprint[16][16];
    memset(footprint, 0, sizeof footprint);
    for (size_t fi = 0; fi < feature_count; ++fi) {
        const int span = worldgen_feature_span(features[fi].type);
        const int x0 = features[fi].anchor_x < base_x
                           ? base_x
                           : features[fi].anchor_x;
        const int x1 = features[fi].anchor_x + span > base_x + 16
                           ? base_x + 16
                           : features[fi].anchor_x + span;
        const int z0 = features[fi].anchor_z < base_z
                           ? base_z
                           : features[fi].anchor_z;
        const int z1 = features[fi].anchor_z + span > base_z + 16
                           ? base_z + 16
                           : features[fi].anchor_z + span;
        for (int gz = z0; gz < z1; ++gz)
            for (int gx = x0; gx < x1; ++gx)
                footprint[gz - base_z][gx - base_x] = 1;
    }
    /* Ground cover: one plant per column at most, into open air only and
       never inside a structure footprint. */
    for (int lz = 0; lz < 16; ++lz) {
        for (int lx = 0; lx < 16; ++lx) {
            PlantAnchor plant;
            if (footprint[lz][lx]) continue;
            if (!plant_for_column(seed, version, base_x + lx, base_z + lz,
                                  heights[lz][lx], surfaces[lz][lx],
                                  biomes[lz][lx], &plant))
                continue;
            for (int step = 0; step < (int)plant.count; ++step) {
                const int gy = heights[lz][lx] + 1 + step;
                const int ly = gy - base_y;
                if (ly < 0 || ly > 15) continue;
                const size_t i =
                    (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                if (blocks[i] == BLOCK_AIR) blocks[i] = plant.block;
            }
        }
    }
    /* Structures are stamped last. Ascending-id order with a claim map makes
       the lowest-id feature win each cell, matching feature_cell(). The
       feature list was fetched above for the footprint mask. */
    if (feature_count > 0) {
        uint8_t claimed[WORLD_SECTION_BLOCKS];
        memset(claimed, 0, sizeof claimed);
        for (size_t fi = 0; fi < feature_count; ++fi) {
            for (int ly = 0; ly < 16; ++ly) {
                const int gy = base_y + ly;
                for (int lz = 0; lz < 16; ++lz) {
                    for (int lx = 0; lx < 16; ++lx) {
                        const size_t i =
                            (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
                        if (claimed[i]) continue;
                        uint8_t value = BLOCK_AIR;
                        if (!feature_template_cell(&features[fi], seed, version,
                                                   base_x + lx, gy,
                                                   base_z + lz, &value))
                            continue;
                        blocks[i] = value;
                        claimed[i] = 1;
                    }
                }
            }
        }
    }
    return WORLDGEN_OK;
}

int worldgen_generate_section_callback(void *context, uint32_t seed,
                                       uint32_t version, int chunk_x,
                                       int section_y, int chunk_z,
                                       uint8_t *blocks, uint8_t *meta) {
    (void)context;
    return worldgen_generate_section(seed, version, chunk_x, section_y,
                                     chunk_z, blocks, meta);
}
