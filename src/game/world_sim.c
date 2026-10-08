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
#include "world.h"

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

/* Beta 1.7.3 flammables: timber, foliage, cloth, books, plants. */
static int block_is_flammable(uint8_t id) {
    return block_is_wood(id) || block_is_leaf(id) || id == BLOCK_PLANKS ||
           id == BLOCK_BOOKSHELF || id == BLOCK_WOOL || id == BLOCK_COBWEB ||
           id == BLOCK_TALL_GRASS || id == BLOCK_DEAD_BUSH ||
           id == BLOCK_FENCE || id == BLOCK_WOOD_STAIRS ||
           id == BLOCK_TRAPDOOR || id == BLOCK_WOOD_DOOR ||
           id == BLOCK_STANDING_SIGN || id == BLOCK_WALL_SIGN ||
           id == BLOCK_WOOD_PRESSURE_PLATE || id == BLOCK_LADDER ||
           id == BLOCK_SAPLING || id == BLOCK_CROPS;
}

static int block_is_redstone_wire(uint8_t id) {
    return id == BLOCK_REDSTONE_WIRE;
}

/* 1 when the cell is currently delivering power: an always-on source, a
   toggled lever/button, or a wire carrying the powered meta bit. */
static int cell_is_powered(const Game *game, int x, int y, int z) {
    const uint8_t id = game_block(game, x, y, z);
    if (id == BLOCK_REDSTONE_TORCH_ON || id == BLOCK_REDSTONE_REPEATER_ON)
        return 1;
    if (id == BLOCK_LEVER || id == BLOCK_STONE_BUTTON ||
        block_is_redstone_wire(id)) {
        uint8_t meta = 0;
        if (world_get_meta(game->world, x, y, z, &meta) != WORLD_ACCESS_OK)
            return 0;
        return (meta & 0x1u) != 0;
    }
    return 0;
}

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
            if (game_set_block(game, nx, y, nz, flow) == WORLD_ACCESS_OK) {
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

/* One bounded fire step: a fire cell spreads to a flammable neighbour, dies
   out when it has nothing to eat, and is extinguished by water next to it. */
static void fire_tick(Game *game) {
    if (!game || !game->world) return;
    const int px = minenano_floorf(game->x);
    const int pz = minenano_floorf(game->z);
    const uint32_t frame = (uint32_t)(game->anim_time * 20.0f);
    static const int dirs[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 0, 1},
                                   {0, 0, -1}, {0, 1, 0},  {0, -1, 0}};
    for (int k = 0; k < 6; ++k) {
        uint32_t h = game->seed ^ (uint32_t)(k * 3266489917u) ^ (frame * 131u) ^
                     (game->changed_blocks * 17u);
        h ^= h >> 16;
        h *= 0x7feb352du;
        h ^= h >> 15;
        const int x = px - 12 + (int)(h % 25u);
        const int z = pz - 12 + (int)((h >> 8) % 25u);
        int y = WORLD_HEIGHT - 2;
        for (; y >= 0; --y) {
            if (game_block(game, x, y, z) == BLOCK_FIRE) break;
        }
        if (y < 0) continue;
        /* Water next to fire puts it out. */
        int doused = 0;
        for (int d = 0; d < 6 && !doused; ++d)
            if (block_is_water(game_block(game, x + dirs[d][0], y + dirs[d][1],
                                          z + dirs[d][2])))
                doused = 1;
        if (doused || (h >> 24) % 5u == 0u) {
            if (game_set_block(game, x, y, z, BLOCK_AIR) == WORLD_ACCESS_OK) {
                (void)game_set_meta(game, x, y, z, 0);
                game->changed_blocks++;
                game_mark_persistent_change(game);
            }
            continue;
        }
        if ((h >> 16) % 2u != 0u) continue;
        const int d = (int)((h >> 20) % 6u);
        const int nx = x + dirs[d][0], ny = y + dirs[d][1], nz = z + dirs[d][2];
        if (ny < 0 || ny >= WORLD_HEIGHT) continue;
        const uint8_t target = game_block(game, nx, ny, nz);
        if (!block_is_flammable(target)) continue;
        if (game_set_block(game, nx, ny, nz, BLOCK_FIRE) == WORLD_ACCESS_OK) {
            (void)game_set_meta(game, nx, ny, nz, 0);
            game->changed_blocks++;
            game_mark_persistent_change(game);
        }
    }
}

/* One bounded redstone step: wires take the powered bit from any powered
   neighbour, and a redstone torch inverts its support (the era's NOT gate).
   The sweep is a small box around the player rather than a hashed pick,
   because a circuit has to be seen as a whole to converge. */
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
                    int powered = 0;
                    for (int d = 0; d < 6 && !powered; ++d) {
                        static const int nd[6][3] = {
                            {1, 0, 0}, {-1, 0, 0}, {0, 0, 1},
                            {0, 0, -1}, {0, 1, 0}, {0, -1, 0}};
                        powered = cell_is_powered(game, x + nd[d][0],
                                                  y + nd[d][1],
                                                  z + nd[d][2]);
                    }
                    uint8_t meta = 0;
                    if (world_get_meta(game->world, x, y, z, &meta) !=
                        WORLD_ACCESS_OK)
                        meta = 0;
                    const uint8_t next =
                        (uint8_t)((meta & ~0x1u) | (powered ? 0x1u : 0u));
                    if (next != meta) {
                        (void)game_set_meta(game, x, y, z, next);
                        touched = 1;
                    }
                } else if (id == BLOCK_REDSTONE_TORCH_ON ||
                           id == BLOCK_REDSTONE_TORCH_OFF) {
                    /* A torch on a powered wire (or any powered support) goes
                       out: the classic inverter. Without a support it stays
                       lit, which keeps a torch on the ground working. */
                    const uint8_t under = game_block(game, x, y - 1, z);
                    const int want_off =
                        (under == BLOCK_REDSTONE_TORCH_ON ||
                         under == BLOCK_REDSTONE_REPEATER_ON) ||
                        (block_is_redstone_wire(under) &&
                         cell_is_powered(game, x, y - 1, z));
                    const uint8_t next_id =
                        want_off ? BLOCK_REDSTONE_TORCH_OFF
                                 : BLOCK_REDSTONE_TORCH_ON;
                    if (next_id != id) {
                        (void)game_set_block(game, x, y, z, next_id);
                        touched = 1;
                    }
                }
            }
        }
    }
    if (touched) {
        game->changed_blocks++;
        game_mark_persistent_change(game);
    }
}
/* One deferred batch, in the order the era applied it: growth, then flow, then
   ignition, then the circuit — so a lever flipped this frame has already
   powered its wire before the next frame draws it. */
void world_sim_tick(Game *game) {
    grass_spread_tick(game);
    fluid_tick(game);
    fire_tick(game);
    redstone_tick(game);
}
