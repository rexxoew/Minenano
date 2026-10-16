/* The deferred world simulation: the rules that outlive the edit that started
   them.

   Poured water spreads and dries, lava sets timber alight, a felled trunk lets
   its canopy rot, and a lever actually powers the wire it touches. All of it
   runs on the same bounded budget the rest of the deferred work keeps — a few
   hashed columns near the player per batch, derived from the seed and the
   frame — so none of it can eat a frame on the panel and all of it is
   reproducible in a harness.

   Extracted from game.c so the file that owns the player, the menus and the
   edit path stops also owning the world's own slow rules. These rules reach
   the world only through game.h's public surface (game_block,
   game_set_block, game_set_meta, game_mark_persistent_change), so they link
   the same way whether they are compiled into the game or into a test. */
#include "world_sim.h"

#include "game.h"
#include "shapes.h"
#include "world.h"
#include "worldgen.h"

/* Grass spread: a dirt cell beside a grass cell creeps green again, the era's
   slow recovery of a dug lawn. Bounded exactly like farm_tick — a few columns
   per deferred batch, hashed from the seed and the frame so it is cheap on the
   panel and reproducible in harnesses. The cell must be open to the air above
   (a lawn surface, not a buried pocket), which is the cheap stand-in for the
   era's light check without reading the light volume here. */
static void grass_spread_tick(Game *game) {
    if (!game || !game->world) return;
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    const uint32_t frame = (uint32_t)(game->anim_time * 20.0f) * 7u;
    for (int k = 0; k < 4; ++k) {
        uint32_t h = game->seed ^ (uint32_t)(k * 40503u) ^ frame ^
                     (game->changed_blocks * 131u);
        h ^= h >> 15;
        h *= 0x85ebca6bu;
        h ^= h >> 13;
        const int x = px - 16 + (int)(h % 33u);
        const int z = pz - 16 + (int)((h >> 8) % 33u);
        int y = WORLD_HEIGHT - 1;
        for (; y >= 0; --y) {
            if (game_block(game, x, y, z) != BLOCK_AIR) break;
        }
        if (y < 0 || y + 1 >= WORLD_HEIGHT) continue;
        if (game_block(game, x, y, z) != BLOCK_DIRT) continue;
        if (game_block(game, x, y + 1, z) != BLOCK_AIR) continue;
        int seeded = 0;
        for (int dx = -1; dx <= 1 && !seeded; ++dx)
            for (int dz = -1; dz <= 1 && !seeded; ++dz)
                for (int dy = -1; dy <= 1 && !seeded; ++dy)
                    if (game_block(game, x + dx, y + dy, z + dz) == BLOCK_GRASS)
                        seeded = 1;
        if (!seeded) continue;
        if (game_set_block(game, x, y, z, BLOCK_GRASS) != WORLD_ACCESS_OK)
            continue;
        (void)game_set_meta(game, x, y, z, 0);
        game->changed_blocks++;
        game_mark_persistent_change(game);
    }
}

/* ------------------------------------------------------------------------- */
/* Deferred world simulation: fluids, fire, redstone                          */
/* ------------------------------------------------------------------------- */
/*
   All three run on the same bounded budget as farm_tick and grass spread: a
   few hashed columns near the player per deferred batch, so none of them can
   eat the frame on the device. What they buy is a world that keeps acting
   after the player has walked away from the edit — poured water flows and
   dries, lava sets wood alight, and a lever actually powers the wire it
   touches.
*/

/* block_is_fluid(), block_is_lava() and block_is_water() live in game.h. */

/* Beta 1.7.3 flammables (BlockFire.setBurnRate): each material carries two
   numbers, how strongly it feeds a flame beside it (`encourage`) and how
   readily it catches (`catch`). Timber, foliage, cloth, books, TNT and dry
   plants burn; the rest of the old list (doors, signs, ladder, plate,
   trapdoor, sapling, crops) keeps burning at the planks' rate so existing
   worlds do not lose a behaviour. */
static void fire_rates(uint8_t id, int *encourage, int *catch_) {
    int e = 0, c = 0;
    if (block_is_wood(id)) { e = 5; c = 5; }
    else if (block_is_leaf(id)) { e = 30; c = 60; }
    else if (id == BLOCK_WOOL) { e = 30; c = 60; }
    else if (id == BLOCK_BOOKSHELF) { e = 30; c = 20; }
    else if (id == BLOCK_TNT) { e = 15; c = 100; }
    else if (id == BLOCK_TALL_GRASS || id == BLOCK_DEAD_BUSH ||
             id == BLOCK_SAPLING || id == BLOCK_CROPS) { e = 60; c = 100; }
    else if (id == BLOCK_PLANKS || id == BLOCK_FENCE ||
             id == BLOCK_WOOD_STAIRS || id == BLOCK_TRAPDOOR ||
             id == BLOCK_WOOD_DOOR || id == BLOCK_STANDING_SIGN ||
             id == BLOCK_WALL_SIGN || id == BLOCK_WOOD_PRESSURE_PLATE ||
             id == BLOCK_LADDER || id == BLOCK_COBWEB) { e = 5; c = 20; }
    *encourage = e;
    *catch_ = c;
}

static int block_is_flammable(uint8_t id) {
    int e, c;
    fire_rates(id, &e, &c);
    return e > 0;
}

/* Registry of live flames. The old pass sampled six random columns of a
   25x25 window and scanned each top-down, so a given flame was visited about
   once in a hundred batches; the registry lets the tick visit actual fires
   at a fixed cost. Entries are advisory: each is re-checked against the
   world when visited, so a stale one (an old world, an extinguished flame)
   just drops out. Fires the registry never heard of (loaded from disk) are
   found by a two-column scan per batch. */
#define FIRE_REGISTRY_LIMIT 256
#define FIRE_VISITS_PER_BATCH 12
/* Batches between two ticks of one flame: the era ticks a flame every
   30-40 game ticks (1.5-2 s) and a batch runs every third frame (about 0.1 s
   at 30 fps). */
#define FIRE_BATCHES_PER_TICK 20
typedef struct { int16_t x, y, z; } FireCell;
static FireCell fire_registry[FIRE_REGISTRY_LIMIT];
static int fire_registry_count = 0;
static int fire_registry_cursor = 0;

void world_sim_note_fire(int x, int y, int z) {
    for (int i = 0; i < fire_registry_count; ++i)
        if (fire_registry[i].x == x && fire_registry[i].y == y &&
            fire_registry[i].z == z)
            return;
    if (fire_registry_count >= FIRE_REGISTRY_LIMIT) return;
    fire_registry[fire_registry_count].x = (int16_t)x;
    fire_registry[fire_registry_count].y = (int16_t)y;
    fire_registry[fire_registry_count].z = (int16_t)z;
    fire_registry_count++;
}

static int block_is_redstone_wire(uint8_t id) {
    return id == BLOCK_REDSTONE_WIRE;
}

/* Power reads go through game.c's game_cell_is_powered (shared with the
   door edge); the repeater lookahead below is one of its readers. */

/* Repeater delay in deferred batches (one batch runs every 3rd play frame):
   bits 0-1 of the cell meta hold the click setting (0-3 = 1-4 batches),
   bits 2-4 the live countdown (0 = settled). Select on a repeater cycles
   the setting, the era's right-click. */
#define REPEATER_DELAY_MASK 0x3u
#define REPEATER_COUNT_SHIFT 2
#define REPEATER_COUNT_MASK 0x1Cu

/* A repeater's input: discrete sources (lit torch, lever, button, pressed
   plate) plus wires that are held by someone OTHER than this repeater. The
   lookahead is what keeps lever -> wire -> repeater -> wire from latching
   on: once the lever drops, the middle wire is powered only by the repeater
   itself and stops counting. Neighbouring repeaters never count (no
   repeater-to-repeater chains), and like the wire rule the read is
   direction-agnostic: without a stored facing there is no input side to
   prefer. Level-aware: a wire counts at any level above zero. */
static int repeater_input_powered(const Game *game, int x, int y, int z) {
    static const int nd[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1},
                                 {0, 0, -1}, {0, 1, 0}, {0, -1, 0}};
    for (int d = 0; d < 6; ++d) {
        const int nx = x + nd[d][0], ny = y + nd[d][1], nz = z + nd[d][2];
        const uint8_t id = game_block(game, nx, ny, nz);
        if (id == BLOCK_REDSTONE_TORCH_ON) return 1;
        if (id != BLOCK_LEVER && id != BLOCK_STONE_BUTTON &&
            id != BLOCK_WOOD_PRESSURE_PLATE &&
            id != BLOCK_STONE_PRESSURE_PLATE &&
            !block_is_redstone_wire(id))
            continue;
        uint8_t meta = 0;
        if (world_get_meta(game->world, nx, ny, nz, &meta) != WORLD_ACCESS_OK)
            continue;
        if (block_is_redstone_wire(id)) {
            if ((meta & 0xFu) == 0) continue;
        } else if ((meta & 0x1u) == 0) {
            continue;
        }
        if (!block_is_redstone_wire(id)) return 1;
        for (int e = 0; e < 6; ++e) {
            const int wx = nx + nd[e][0], wy = ny + nd[e][1],
                      wz = nz + nd[e][2];
            if (wx == x && wy == y && wz == z) continue;
            if (game_cell_power_level(game, wx, wy, wz) > 0) return 1;
        }
    }
    return 0;
}

/* 1 when the cell is currently delivering power: an always-on source, a
   toggled lever/button, or a wire carrying the powered meta bit. */
/* Water meeting lava: flowing flows into cobblestone, a source pours into
   obsidian, exactly as the era did. Returns 1 when the lava cell was cooled
   (and therefore no longer needs spreading). */
static int cool_lava_with_water(Game *game, int x, int y, int z) {
    const uint8_t id = game_block(game, x, y, z);
    if (!block_is_lava(id)) return 0;
    const uint8_t cooled =
        id == BLOCK_STATIONARY_LAVA ? BLOCK_OBSIDIAN : BLOCK_COBBLESTONE;
    if (game_set_block(game, x, y, z, cooled) != WORLD_ACCESS_OK) return 0;
    (void)game_set_meta(game, x, y, z, 0);
    game->changed_blocks++;
    game_mark_persistent_change(game);
    return 1;
}

/* One bounded fluid step: find one fluid cell in a hashed column near the
   player and act on it. Sources only fall (so an ocean never floods a beach);
   flowing cells fall, creep sideways over solid ground, and evaporate when no
   source remains within three cells. */
static void fluid_tick(Game *game) {
    if (!game || !game->world) return;
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    const uint32_t frame = (uint32_t)(game->anim_time * 20.0f);
    static const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int k = 0; k < 6; ++k) {
        uint32_t h = game->seed ^ (uint32_t)(k * 2246822519u) ^ frame ^
                     (game->changed_blocks * 37u);
        h ^= h >> 15;
        h *= 0x85ebca6bu;
        h ^= h >> 13;
        const int x = px - 12 + (int)(h % 25u);
        const int z = pz - 12 + (int)((h >> 8) % 25u);
        int y = WORLD_HEIGHT - 1;
        for (; y >= 0; --y) {
            if (block_is_fluid(game_block(game, x, y, z))) break;
        }
        if (y < 0) continue;
        const uint8_t id = game_block(game, x, y, z);
        const int lava = block_is_lava(id);
        const uint8_t flow = lava ? BLOCK_FLOWING_LAVA : BLOCK_FLOWING_WATER;
        /* Water nearby solidifies lava (and the water cell is spent). */
        if (lava) {
            for (int d = 0; d < 4; ++d) {
                if (!block_is_water(game_block(game, x + dirs[d][0], y,
                                              z + dirs[d][1])))
                    continue;
                const uint8_t w = game_block(game, x + dirs[d][0], y,
                                             z + dirs[d][1]);
                if (game_set_block(game, x + dirs[d][0], y, z + dirs[d][1],
                                   BLOCK_AIR) == WORLD_ACCESS_OK) {
                    (void)game_set_meta(game, x + dirs[d][0], y,
                                        z + dirs[d][1], 0);
                    game->changed_blocks++;
                    game_mark_persistent_change(game);
                }
                if (cool_lava_with_water(game, x, y, z)) break;
                if (w == BLOCK_FLOWING_WATER) break;
            }
            /* Lava sets its flammable neighbours alight. */
            if ((h >> 16) % 3u == 0u) {
                const int d = (int)((h >> 20) & 3u);
                const int fx = x + dirs[d][0], fz = z + dirs[d][1];
                if (block_is_flammable(game_block(game, fx, y, fz)) &&
                    game_block(game, fx, y + 1, fz) == BLOCK_AIR &&
                    game_set_block(game, fx, y + 1, fz, BLOCK_FIRE) ==
                        WORLD_ACCESS_OK) {
                    (void)game_set_meta(game, fx, y + 1, fz, 0);
                    world_sim_note_fire(fx, y + 1, fz);
                    game->changed_blocks++;
                    game_mark_persistent_change(game);
                }
            }
        }
        if (y > 0 && game_block(game, x, y - 1, z) == BLOCK_AIR) {
            if (game_set_block(game, x, y - 1, z, flow) == WORLD_ACCESS_OK) {
                (void)game_set_meta(game, x, y - 1, z, 0);
                game->changed_blocks++;
                game_mark_persistent_change(game);
            }
            continue;
        }
        const int flowing = id == BLOCK_FLOWING_WATER || id == BLOCK_FLOWING_LAVA;
        if (!flowing) continue;
        const int d = (int)((h >> 12) & 3u);
        const int nx = x + dirs[d][0], nz = z + dirs[d][1];
        if ((h >> 16) % 3u == 0u && game_block(game, nx, y, nz) == BLOCK_AIR &&
            game_block(game, nx, y - 1, nz) != BLOCK_AIR) {
            /* A flow settling between two or more same-level sources becomes
               a source itself: the era's 2x2 infinite spring. Lava never
               renews, only water. */
            uint8_t settle = flow;
            if (!lava) {
                int sources = 0;
                for (int e = 0; e < 4; ++e) {
                    if (game_block(game, nx + dirs[e][0], y, nz + dirs[e][1]) ==
                        BLOCK_WATER)
                        sources++;
                }
                if (sources >= 2) settle = BLOCK_WATER;
            }
            if (game_set_block(game, nx, y, nz, settle) == WORLD_ACCESS_OK) {
                (void)game_set_meta(game, nx, y, nz, 0);
                game->changed_blocks++;
                game_mark_persistent_change(game);
                continue;
            }
        }
        /* Evaporate when nothing sources it. */
        if ((h >> 24) % 4u != 0u) continue;
        int sourced = 0;
        for (int dx = -3; dx <= 3 && !sourced; ++dx)
            for (int dz = -3; dz <= 3 && !sourced; ++dz)
                for (int dy = -1; dy <= 1 && !sourced; ++dy) {
                    const uint8_t n = game_block(game, x + dx, y + dy, z + dz);
                    if (!lava && n == BLOCK_WATER) sourced = 1;
                    if (lava && n == BLOCK_STATIONARY_LAVA) sourced = 1;
                }
        if (sourced) continue;
        if (game_set_block(game, x, y, z, BLOCK_AIR) == WORLD_ACCESS_OK) {
            (void)game_set_meta(game, x, y, z, 0);
            game->changed_blocks++;
            game_mark_persistent_change(game);
        }
    }
}

/* One lightning strike onto the tallest surface of a column hashed from `h`
   in the 49x49 ring around the player. A flammable top catches (Normal and
   Hard only, the era's difficulty gate on lightning fire); every strike
   reports its cell so the caller can flash the sky and roll the thunder
   from there. The storm clock in game.c decides when — this used to run
   on every third deferred batch of any rain, which was several strikes a
   second and set every forest in reach alight. */
int world_sim_lightning(Game *game, uint32_t h, int *out_x, int *out_y,
                        int *out_z) {
    if (!game || !game->world) return 0;
    h ^= h >> 15;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    const int sx = minenano_floorf(game->x) - 24 + (int)(h % 49u);
    const int sz = minenano_floorf(game->z) - 24 + (int)((h >> 9) % 49u);
    int sy = WORLD_HEIGHT - 2;
    for (; sy > 0; --sy)
        if (game_block(game, sx, sy, sz) != BLOCK_AIR) break;
    if (sy <= 0 || sy >= WORLD_HEIGHT - 1) return 0;
    const uint8_t top = game_block(game, sx, sy, sz);
    if (top == BLOCK_BEDROCK) return 0;   /* unloaded haze, not a surface */
    if (game->settings.difficulty >= DIFFICULTY_NORMAL &&
        block_is_flammable(top) &&
        game_block(game, sx, sy + 1, sz) == BLOCK_AIR &&
        game_set_block(game, sx, sy + 1, sz, BLOCK_FIRE) == WORLD_ACCESS_OK) {
        (void)game_set_meta(game, sx, sy + 1, sz, 0);
        world_sim_note_fire(sx, sy + 1, sz);
        game->changed_blocks++;
        game_mark_persistent_change(game);
    }
    if (out_x) *out_x = sx;
    if (out_y) *out_y = sy;
    if (out_z) *out_z = sz;
    return 1;
}

static uint32_t fire_rng(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int fire_rand(uint32_t *state, int n) {
    return (int)(fire_rng(state) % (uint32_t)n);
}

static void fire_put(Game *game, int x, int y, int z, uint8_t id,
                     uint8_t meta) {
    if (y < 0 || y >= WORLD_HEIGHT) return;
    if (game_set_block(game, x, y, z, id) != WORLD_ACCESS_OK) return;
    (void)game_set_meta(game, x, y, z, meta);
    if (id == BLOCK_FIRE) world_sim_note_fire(x, y, z);
    game->changed_blocks++;
    game_mark_persistent_change(game);
}

/* BlockFire.tryToCatchBlockOnFire: the neighbour burns when a roll under
   `chance` lands below its `catch` rate; it then either becomes a flame
   (more likely while the fire is young) or just vanishes. TNT is primed
   instead of consumed, the block being left to the fuse. */
static void fire_try_catch(Game *game, int x, int y, int z, int chance,
                           uint32_t *rng, int age, int raining) {
    if (y < 0 || y >= WORLD_HEIGHT) return;
    const uint8_t id = game_block(game, x, y, z);
    int enc, catch_;
    fire_rates(id, &enc, &catch_);
    if (catch_ <= 0) return;
    if (fire_rand(rng, chance) >= catch_) return;
    if (id == BLOCK_TNT) {
        (void)game_ignite_tnt(game, x, y, z);
        return;
    }
    if (fire_rand(rng, age + 10) < 5 && !raining) {
        int a = age + fire_rand(rng, 5) / 4;
        fire_put(game, x, y, z, BLOCK_FIRE, (uint8_t)(a > 15 ? 15 : a));
    } else {
        fire_put(game, x, y, z, BLOCK_AIR, 0);
    }
}

/* Strongest encouragement among the six neighbours of an air cell. */
static int fire_encouragement(Game *game, int x, int y, int z) {
    static const int dirs[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 0, 1},
                                   {0, 0, -1}, {0, 1, 0},  {0, -1, 0}};
    if (game_block(game, x, y, z) != BLOCK_AIR) return 0;
    int best = 0;
    for (int d = 0; d < 6; ++d) {
        int e, c;
        fire_rates(game_block(game, x + dirs[d][0], y + dirs[d][1],
                              z + dirs[d][2]), &e, &c);
        if (e > best) best = e;
    }
    return best;
}

/* One flame's tick, after BlockFire.updateTick in Beta 1.7.3: water or rain
   puts it out; it ages (meta 0-15); with nothing to eat it dies at once on
   an unsupported cell or past age 3; a fully aged flame over unburnable
   ground dies a quarter of the time; otherwise it tries to ignite each of
   the six neighbours (rolls of 300 sideways, 250 up and down) and to spread
   a new flame into the 3x6x3 box around it, harder with height. Fire on
   netherrack never goes out. */
static void fire_burn_one(Game *game, int x, int y, int z, uint32_t *rng,
                          int raining) {
    static const int dirs[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 0, 1},
                                   {0, 0, -1}, {0, 1, 0},  {0, -1, 0}};
    int doused = 0;
    for (int d = 0; d < 6 && !doused; ++d)
        if (block_is_water(game_block(game, x + dirs[d][0], y + dirs[d][1],
                                      z + dirs[d][2])))
            doused = 1;
    if (!doused && raining) {
        int open = 1;
        for (int k = 1; k <= 8 && open; ++k)
            if (game_block(game, x, y + k, z) != BLOCK_AIR) open = 0;
        doused = open;
    }
    const uint8_t below = y > 0 ? game_block(game, x, y - 1, z) : BLOCK_BEDROCK;
    const int eternal = below == BLOCK_NETHERRACK;
    if (doused && !eternal) {
        fire_put(game, x, y, z, BLOCK_AIR, 0);
        return;
    }
    uint8_t age = 0;
    if (world_get_meta(game->world, x, y, z, &age) != WORLD_ACCESS_OK) age = 0;
    if (age > 15) age = 15;
    if (age < 15) {
        age = (uint8_t)(age + fire_rand(rng, 3) / 2);
        (void)game_set_meta(game, x, y, z, age);
    }
    int neighbour_burns = 0;
    for (int d = 0; d < 6 && !neighbour_burns; ++d)
        neighbour_burns = block_is_flammable(game_block(
            game, x + dirs[d][0], y + dirs[d][1], z + dirs[d][2]));
    if (!eternal && !neighbour_burns) {
        if (!game_block_is_solid(below) || age > 3)
            fire_put(game, x, y, z, BLOCK_AIR, 0);
        return;
    }
    if (!eternal && !block_is_flammable(below) && age == 15 &&
        fire_rand(rng, 4) == 0) {
        fire_put(game, x, y, z, BLOCK_AIR, 0);
        return;
    }
    fire_try_catch(game, x + 1, y, z, 300, rng, age, raining);
    fire_try_catch(game, x - 1, y, z, 300, rng, age, raining);
    fire_try_catch(game, x, y - 1, z, 250, rng, age, raining);
    fire_try_catch(game, x, y + 1, z, 250, rng, age, raining);
    fire_try_catch(game, x, y, z + 1, 300, rng, age, raining);
    fire_try_catch(game, x, y, z - 1, 300, rng, age, raining);
    if (raining) return;
    for (int i = x - 1; i <= x + 1; ++i)
        for (int k = z - 1; k <= z + 1; ++k)
            for (int j = y - 1; j <= y + 4; ++j) {
                if (i == x && j == y && k == z) continue;
                if (j < 0 || j >= WORLD_HEIGHT) continue;
                int r = 100;
                if (j > y + 1) r += (j - (y + 1)) * 100;
                const int enc = fire_encouragement(game, i, j, k);
                if (enc <= 0 || fire_rand(rng, r) > enc) continue;
                int a = age + fire_rand(rng, 5) / 4;
                fire_put(game, i, j, k, BLOCK_FIRE, (uint8_t)(a > 15 ? 15 : a));
            }
}

/* One bounded fire step. At most FIRE_VISITS_PER_BATCH registered flames are
   visited per batch, round-robin; with fewer flames than that each visit is
   thinned so a lone flame still ticks about once per FIRE_BATCHES_PER_TICK
   batches (the era's 1.5-2 s) instead of every batch. Two hashed columns are
   scanned for flames the registry has not met (fires loaded from a save). */
static void fire_tick(Game *game) {
    if (!game || !game->world) return;
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    const uint32_t frame = (uint32_t)(game->anim_time * 20.0f);
    const int raining = game->weather == WEATHER_RAIN;
    uint32_t rng = (game->seed ^ (frame * 2654435761u) ^
                    (game->changed_blocks * 40503u)) | 1u;
    (void)fire_rng(&rng);
    /* Discovery of unregistered flames. */
    for (int k = 0; k < 2; ++k) {
        const int x = px - 12 + fire_rand(&rng, 25);
        const int z = pz - 12 + fire_rand(&rng, 25);
        for (int y = WORLD_HEIGHT - 2; y >= 0; --y) {
            if (game_block(game, x, y, z) == BLOCK_FIRE) {
                world_sim_note_fire(x, y, z);
                break;
            }
        }
    }
    const int n = fire_registry_count;
    if (n == 0) return;
    const int visits = n < FIRE_VISITS_PER_BATCH ? n : FIRE_VISITS_PER_BATCH;
    /* Round-robin: each flame is visited every `period` batches. It should
       tick every FIRE_BATCHES_PER_TICK batches, so a visit ticks with chance
       period/FIRE_BATCHES_PER_TICK (always, once the period reaches it). */
    const int period = (n + FIRE_VISITS_PER_BATCH - 1) / FIRE_VISITS_PER_BATCH;
    const int tick_num = period;
    const int tick_den = FIRE_BATCHES_PER_TICK;
    for (int v = 0; v < visits && fire_registry_count > 0; ++v) {
        if (fire_registry_cursor >= fire_registry_count)
            fire_registry_cursor = 0;
        const FireCell c = fire_registry[fire_registry_cursor];
        if (game_block(game, c.x, c.y, c.z) != BLOCK_FIRE) {
            /* Stale: swap-remove, keep the cursor on the swapped-in entry. */
            fire_registry[fire_registry_cursor] =
                fire_registry[--fire_registry_count];
            continue;
        }
        fire_registry_cursor++;
        if (tick_num < tick_den && fire_rand(&rng, tick_den) >= tick_num)
            continue;
        fire_burn_one(game, c.x, c.y, c.z, &rng, raining);
    }
}

/* One bounded redstone step: wires carry a 0-15 level that falls by one per
   cell from the strongest powered neighbour, and a redstone torch inverts
   its support (the era's NOT gate). The sweep is a small box around the
   player rather than a hashed pick, because a circuit has to be seen as a
   whole to converge. */
static int plate_pressed(const Game *game, int x, int y, int z, int wood) {
    /* The player stands on the plate's own cell, feet first. */
    if (minenano_floorf(game->x) == x &&
        minenano_floorf(game->y - PLAYER_EYE_HEIGHT + 0.1f) == y &&
        minenano_floorf(game->z) == z)
        return 1;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *mob = mobs_at(&game->mobs, i);
        if (!mob) continue;
        if (minenano_floorf(mob->x) == x && minenano_floorf(mob->y) == y &&
            minenano_floorf(mob->z) == z)
            return 1;
    }
    /* Wood hears everything, stone only feet with a pulse: dropped items
       press wood alone. */
    if (wood) {
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
            const ItemEntity *e = &game->items[i];
            if (!e->alive) continue;
            if (minenano_floorf(e->x) == x && minenano_floorf(e->y) == y &&
                minenano_floorf(e->z) == z)
                return 1;
        }
    }
    return 0;
}

static void redstone_tick(Game *game) {
    if (!game || !game->world) return;
    const int px = minenano_floorf(game->x);
    const int py = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    const int pz = minenano_floorf(game->z);
    int touched = 0;
    for (int dx = -6; dx <= 6; ++dx) {
        for (int dz = -6; dz <= 6; ++dz) {
            for (int dy = -5; dy <= 5; ++dy) {
                const int x = px + dx, y = py + dy, z = pz + dz;
                if (y < 0 || y >= WORLD_HEIGHT - 1) continue;
                const uint8_t id = game_block(game, x, y, z);
                if (block_is_redstone_wire(id)) {
                    /* Strongest powered neighbour minus one, floor zero:
                       sources drive 15, so a wire run fades cell by cell. */
                    int best = 0;
                    for (int d = 0; d < 6; ++d) {
                        static const int nd[6][3] = {
                            {1, 0, 0}, {-1, 0, 0}, {0, 0, 1},
                            {0, 0, -1}, {0, 1, 0}, {0, -1, 0}};
                        const int level = game_cell_power_level(
                            game, x + nd[d][0], y + nd[d][1], z + nd[d][2]);
                        if (level > best) best = level;
                    }
                    const int want = best > 0 ? best - 1 : 0;
                    uint8_t meta = 0;
                    if (world_get_meta(game->world, x, y, z, &meta) !=
                        WORLD_ACCESS_OK)
                        meta = 0;
                    const uint8_t next =
                        (uint8_t)((meta & (uint8_t)~0xFu) | (uint8_t)want);
                    if (next != meta) {
                        (void)game_set_meta(game, x, y, z, next);
                        touched = 1;
                    }
                } else if (id == BLOCK_REDSTONE_TORCH_ON ||
                           id == BLOCK_REDSTONE_TORCH_OFF) {
                    /* A torch on powered support goes out: the classic
                       inverter. Without support it stays lit, which keeps a
                       torch on the ground working. */
                    const int support =
                        game_cell_power_level(game, x, y - 1, z);
                    const uint8_t next_id =
                        support > 0 ? BLOCK_REDSTONE_TORCH_OFF
                                    : BLOCK_REDSTONE_TORCH_ON;
                    if (next_id != id) {
                        (void)game_set_block(game, x, y, z, next_id);
                        touched = 1;
                    }
                } else if (id == BLOCK_REDSTONE_REPEATER_ON ||
                           id == BLOCK_REDSTONE_REPEATER_OFF) {
                    /* A repeater is a delay and a diode: the output id
                       follows the input after the click setting (1-4
                       batches, both edges), counted down in meta bits 2-4
                       with the setting in bits 0-1 (0 = settled). A change
                       of mind mid-count re-arms instead of flipping early,
                       and the output always drives full strength. */
                    const int want_on =
                        repeater_input_powered(game, x, y, z);
                    const uint8_t want_id = want_on
                                                ? BLOCK_REDSTONE_REPEATER_ON
                                                : BLOCK_REDSTONE_REPEATER_OFF;
                    uint8_t meta = 0;
                    if (world_get_meta(game->world, x, y, z, &meta) !=
                        WORLD_ACCESS_OK)
                        meta = 0;
                    const int setting = (meta & REPEATER_DELAY_MASK) + 1;
                    int count = (meta & REPEATER_COUNT_MASK) >>
                                REPEATER_COUNT_SHIFT;
                    if (want_id == id) {
                        if (count != 0) {
                            (void)game_set_meta(
                                game, x, y, z,
                                (uint8_t)(meta & REPEATER_DELAY_MASK));
                            touched = 1;
                        }
                    } else if (count <= 0 || count > setting) {
                        count = setting;
                        (void)game_set_meta(
                            game, x, y, z,
                            (uint8_t)((meta & REPEATER_DELAY_MASK) |
                                      (uint8_t)(count << REPEATER_COUNT_SHIFT)));
                        touched = 1;
                    } else if (count > 1) {
                        (void)game_set_meta(
                            game, x, y, z,
                            (uint8_t)((meta & REPEATER_DELAY_MASK) |
                                      (uint8_t)((count - 1)
                                                << REPEATER_COUNT_SHIFT)));
                        touched = 1;
                    } else {
                        (void)game_set_block(game, x, y, z, want_id);
                        (void)game_set_meta(
                            game, x, y, z,
                            (uint8_t)(meta & REPEATER_DELAY_MASK));
                        touched = 1;
                    }
                } else if (shape_kind(id) == SHAPE_KIND_DOOR) {
                    /* Doors drink power: powered opens, unpowered closes
                       (game.c owns the bits). */
                    const int before = (int)game->changed_blocks;
                    game_door_power_update(game, x, y, z);
                    if ((int)game->changed_blocks != before) touched = 1;
                } else if (id == BLOCK_WOOD_PRESSURE_PLATE ||
                           id == BLOCK_STONE_PRESSURE_PLATE) {
                    /* Plates press under feet: wood hears players, mobs and
                       drops, stone only the first two. Bit 0 is the state. */
                    const int pressed = plate_pressed(
                        game, x, y, z, id == BLOCK_WOOD_PRESSURE_PLATE);
                    uint8_t meta = 0;
                    if (world_get_meta(game->world, x, y, z, &meta) !=
                        WORLD_ACCESS_OK)
                        meta = 0;
                    const uint8_t next =
                        (uint8_t)((meta & (uint8_t)~0x1u) |
                                  (pressed ? 0x1u : 0u));
                    if (next != meta) {
                        (void)game_set_meta(game, x, y, z, next);
                        touched = 1;
                    }
                } else if (id == BLOCK_NOTE_BLOCK) {
                    /* Note blocks sing on the rising edge: bit 0 remembers
                       power so held power plays once. Any powered neighbour
                       counts. The voice is a plain click — there is no tuned
                       scale on this panel yet. */
                    static const int nnd[6][3] = {{1, 0, 0},  {-1, 0, 0},
                                                  {0, 0, 1},  {0, 0, -1},
                                                  {0, 1, 0},  {0, -1, 0}};
                    int powered = 0;
                    for (int e = 0; e < 6 && !powered; ++e)
                        powered =
                            game_cell_power_level(game, x + nnd[e][0],
                                                  y + nnd[e][1], z + nnd[e][2]) >
                            0;
                    uint8_t meta = 0;
                    if (world_get_meta(game->world, x, y, z, &meta) !=
                        WORLD_ACCESS_OK)
                        meta = 0;
                    const int was = (meta & 0x1u) != 0;
                    if (powered && !was) {
                        game_play_sound_at(game, MINENANO_SOUND_PLACE,
                                           (float)x, (float)y, (float)z);
                        (void)game_set_meta(game, x, y, z,
                                            (uint8_t)(meta | 0x1u));
                        touched = 1;
                    } else if (!powered && was) {
                        (void)game_set_meta(game, x, y, z,
                                            (uint8_t)(meta & (uint8_t)~0x1u));
                        touched = 1;
                    }
                } else if (id == BLOCK_PISTON || id == BLOCK_STICKY_PISTON) {
                    /* Pistons push on power: same dirty protocol. */
                    const int before = (int)game->changed_blocks;
                    game_piston_power_update(game, x, y, z);
                    if ((int)game->changed_blocks != before) touched = 1;
                } else if (id == BLOCK_DISPENSER) {
                    /* Dispensers fire on the rising edge: same protocol. */
                    const int before = (int)game->changed_blocks;
                    game_dispenser_fire_update(game, x, y, z);
                    if ((int)game->changed_blocks != before) touched = 1;
                }
            }
        }
    }
    if (touched) {
        game->changed_blocks++;
        game_mark_persistent_change(game);
    }
}
/* One bounded snowfall step: while snow falls, cold ground accumulates snow
   layers and open cold water skins over with ice. Four hashed columns per
   batch, tops only, so a blizzard paints the world over minutes, not frames.
   Warm biomes never qualify; roofs count (their tops see the sky). */
static void snow_tick(Game *game) {
    if (!game || !game->world) return;
    if (game->weather != WEATHER_SNOW) return;
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    const uint32_t frame = (uint32_t)(game->anim_time * 20.0f);
    for (int k = 0; k < 4; ++k) {
        uint32_t h = game->seed ^ (uint32_t)(k * 2246822519u) ^ frame ^
                     (game->changed_blocks * 37u);
        h ^= h >> 15;
        h *= 0x85ebca6bu;
        h ^= h >> 13;
        const int x = px - 12 + (int)(h % 25u);
        const int z = pz - 12 + (int)((h >> 8) % 25u);
        const uint8_t biome = worldgen_biome_at(game->seed,
                                                MINENANO_WORLDGEN_VERSION, x,
                                                z);
        if (biome != BIOME_TAIGA && biome != BIOME_TUNDRA &&
            biome != BIOME_ICE_PLAINS && biome != BIOME_MOUNTAINS)
            continue;
        int y = WORLD_HEIGHT - 2;
        for (; y > 0; --y) {
            if (game_block(game, x, y, z) != BLOCK_AIR) break;
        }
        if (y <= 0 || y >= WORLD_HEIGHT - 1) continue;
        const uint8_t top = game_block(game, x, y, z);
        if (top == BLOCK_WATER || top == BLOCK_FLOWING_WATER) {
            if (game_set_block(game, x, y, z, BLOCK_ICE) == WORLD_ACCESS_OK) {
                (void)game_set_meta(game, x, y, z, 0);
                game->changed_blocks++;
                game_mark_persistent_change(game);
            }
            continue;
        }
        if (top == BLOCK_SNOW_LAYER) {
            uint8_t meta = 0;
            if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
                continue;
            if ((meta & 7u) < 7u &&
                game_set_meta(game, x, y, z, (uint8_t)(meta + 1u)) ==
                    WORLD_ACCESS_OK) {
                game->changed_blocks++;
                game_mark_persistent_change(game);
            }
            continue;
        }
        if (!game_block_is_solid(top)) continue;
        if (game_set_block(game, x, y + 1, z, BLOCK_SNOW_LAYER) ==
            WORLD_ACCESS_OK) {
            (void)game_set_meta(game, x, y + 1, z, 0);
            game->changed_blocks++;
            game_mark_persistent_change(game);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Plant growth: saplings, sugar cane, cactus, bonemeal                       */
/* ------------------------------------------------------------------------- */

static uint32_t plant_hash(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

/* Brightest of sky and block light at a cell. With the LIGHTING setting off
   there is no light volume to read, and a garden must not stop growing
   because of a render option: the cell then counts as daylit. */
static int cell_light(const Game *game, int x, int y, int z) {
    uint8_t lamp = 0;
    if (!world_lighting_enabled(game->world)) return 15;
    if (world_get_light(game->world, x, y, z, &lamp) != WORLD_ACCESS_OK)
        return 0;
    const int sky = (lamp >> 4) & 15;
    const int blk = lamp & 15;
    return sky > blk ? sky : blk;
}

static int put_cell(Game *game, int x, int y, int z, uint8_t id) {
    if (game_set_block(game, x, y, z, id) != WORLD_ACCESS_OK) return 0;
    (void)game_set_meta(game, x, y, z, 0);
    return 1;
}

/* The era's oak (WorldGenTrees): a trunk of 4-6 logs, two wide leaf layers
   of radius 2 around the top two logs, two narrow layers of radius 1 above
   them; wide corners drop out on a coin toss and the crown's cap is a plus.
   The same layer rule the generator stamps, so a grown tree and a generated
   one are the same species. Refuses (and changes nothing) when the soil is
   wrong, the trunk is obstructed or any crown cell is solid. */
int world_sim_grow_tree(Game *game, int x, int y, int z, uint32_t roll) {
    if (!game || !game->world) return 0;
    if (game_block(game, x, y, z) != BLOCK_SAPLING) return 0;
    const uint8_t soil = game_block(game, x, y - 1, z);
    if (soil != BLOCK_GRASS && soil != BLOCK_DIRT) return 0;
    const int height = 4 + (int)(plant_hash(roll) % 3u);
    const int top = y + height - 1;   /* highest log */
    if (top + 1 >= WORLD_HEIGHT - 1) return 0;
    for (int ty = y + 1; ty <= top; ++ty) {
        const uint8_t id = game_block(game, x, ty, z);
        if (id != BLOCK_AIR && !block_is_leaf(id)) return 0;
    }
    for (int ly = top - 2; ly <= top + 1; ++ly) {
        const int r = ly <= top - 1 ? 2 : 1;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                const uint8_t id = game_block(game, x + dx, ly, z + dz);
                if (id != BLOCK_AIR && !block_is_leaf(id) &&
                    !(dx == 0 && dz == 0 && ly <= top))
                    return 0;
            }
    }
    /* The ground under a trunk turns to dirt, as in the era. */
    if (soil == BLOCK_GRASS) (void)put_cell(game, x, y - 1, z, BLOCK_DIRT);
    for (int ty = y; ty <= top; ++ty) (void)put_cell(game, x, ty, z, BLOCK_WOOD);
    for (int ly = top - 2; ly <= top + 1; ++ly) {
        const int r = ly <= top - 1 ? 2 : 1;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                if (dx == 0 && dz == 0 && ly <= top) continue;
                if ((dx == r || dx == -r) && (dz == r || dz == -r)) {
                    if (ly == top + 1) continue;
                    const uint32_t c = plant_hash(
                        roll ^ (uint32_t)((dx + 3) * 7 + (dz + 3) * 61 +
                                          ly * 977));
                    if (c & 1u) continue;
                }
                if (game_block(game, x + dx, ly, z + dz) == BLOCK_AIR)
                    (void)put_cell(game, x + dx, ly, z + dz, BLOCK_LEAVES);
            }
    }
    game->changed_blocks++;
    game_mark_persistent_change(game);
    return 1;
}

/* Cane and cactus climb one block at a time to the era's three. */
static int grow_stalk(Game *game, int x, int y, int z, uint8_t id) {
    int height = 1;
    while (height < 3 && y - height >= 0 &&
           game_block(game, x, y - height, z) == id)
        ++height;
    if (height >= 3 || y + 1 >= WORLD_HEIGHT) return 0;
    if (game_block(game, x, y + 1, z) != BLOCK_AIR) return 0;
    if (!put_cell(game, x, y + 1, z, id)) return 0;
    game->changed_blocks++;
    game_mark_persistent_change(game);
    return 1;
}

/* Growth samples per second of play, spread over the 49x49 ring around the
   player: each column is reached about once every 20 s — the era's own
   random-tick period per block. Only that ring ages while the era aged every
   loaded chunk, so the per-hit odds are a few times the era's (sapling 1 in
   7 per stage, two stages; stalks 1 in 8 per block): a planted sapling
   shades over in roughly five minutes of standing near it. */
#define PLANT_SAMPLES_PER_SECOND 120.0f
#define PLANT_SAMPLES_PER_BATCH 24

/* One bounded growth step: the samples owed since the last batch (by the
   animation clock, so the pace does not follow the frame rate), capped so a
   long stall cannot turn into a burst. */
static void plant_tick(Game *game) {
    if (!game || !game->world) return;
    if (game->anim_time < game->growth_mark) game->growth_mark = 0.0f;
    int owed = (int)((game->anim_time - game->growth_mark) *
                     PLANT_SAMPLES_PER_SECOND);
    if (owed <= 0) return;
    game->growth_mark += (float)owed / PLANT_SAMPLES_PER_SECOND;
    if (owed > PLANT_SAMPLES_PER_BATCH) owed = PLANT_SAMPLES_PER_BATCH;
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    for (int k = 0; k < owed; ++k) {
        const uint32_t h = plant_hash(game->seed ^
                                      (game->growth_serial++ * 668265263u) ^
                                      0x27d4eb2fu);
        const int x = px - 24 + (int)(h % 49u);
        const int z = pz - 24 + (int)((h >> 8) % 49u);
        int y = WORLD_HEIGHT - 1;
        uint8_t id = BLOCK_AIR;
        /* Down through sky and canopy to the first thing that is neither:
           a sapling under its parent's leaves still counts. */
        for (; y > 0; --y) {
            id = game_block(game, x, y, z);
            if (id != BLOCK_AIR && !block_is_leaf(id)) break;
        }
        if (y <= 0) continue;
        const uint32_t roll = h >> 16;
        if (id == BLOCK_SAPLING) {
            if (cell_light(game, x, y, z) < 9) continue;
            if (roll % 7u) continue;
            uint8_t meta = 0;
            if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
                continue;
            if (!(meta & 8u)) {
                if (game_set_meta(game, x, y, z, (uint8_t)(meta | 8u)) ==
                    WORLD_ACCESS_OK)
                    game_mark_persistent_change(game);
            } else {
                (void)world_sim_grow_tree(game, x, y, z, h);
            }
        } else if (id == BLOCK_SUGAR_CANE || id == BLOCK_CACTUS) {
            if (roll % 8u) continue;
            (void)grow_stalk(game, x, y, z, id);
        }
    }
}

/* Bonemeal on a cell. Returns 1 when the dose is spent: a sapling tries to
   become a tree (spent even when it is boxed in, as in the era), a crop
   ripens at once, and a lawn sprouts tall grass with the odd flower in the
   cells around it. Anything else refuses. */
int world_sim_fertilize(Game *game, int x, int y, int z, uint32_t roll) {
    if (!game || !game->world) return 0;
    const uint8_t id = game_block(game, x, y, z);
    if (id == BLOCK_SAPLING) {
        (void)world_sim_grow_tree(game, x, y, z, roll);
        return 1;
    }
    if (id == BLOCK_CROPS) {
        if (game_set_meta(game, x, y, z, 7) != WORLD_ACCESS_OK) return 0;
        game->changed_blocks++;
        game_mark_persistent_change(game);
        return 1;
    }
    if (id != BLOCK_GRASS) return 0;
    int sprouted = 0;
    for (int i = 0; i < 24; ++i) {
        const uint32_t h = plant_hash(roll ^ (uint32_t)(i * 2654435761u));
        const int gx = x - 3 + (int)(h % 7u);
        const int gz = z - 3 + (int)((h >> 4) % 7u);
        for (int gy = y + 1; gy >= y - 1; --gy) {
            if (game_block(game, gx, gy, gz) != BLOCK_GRASS) continue;
            if (game_block(game, gx, gy + 1, gz) != BLOCK_AIR) break;
            const uint32_t pick = (h >> 12) % 10u;
            const uint8_t plant = pick == 0u   ? BLOCK_DANDELION
                                  : pick == 1u ? BLOCK_ROSE
                                               : BLOCK_TALL_GRASS;
            if (put_cell(game, gx, gy + 1, gz, plant)) ++sprouted;
            break;
        }
    }
    if (sprouted) {
        game->changed_blocks++;
        game_mark_persistent_change(game);
    }
    return 1;
}

/* One deferred batch, in the order the era applied it: growth, then flow, then
   ignition, then the circuit — so a lever flipped this frame has already
   powered its wire before the next frame draws it. */
void world_sim_tick(Game *game) {
    grass_spread_tick(game);
    plant_tick(game);
    fluid_tick(game);
    fire_tick(game);
    snow_tick(game);
    redstone_tick(game);
}
