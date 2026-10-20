/* The opening pose (F-11). A new world should open on grass with a trunk in
 * view, because the first minute is the tree -> table -> pickaxe chain; a
 * beach or a desert start writes a different tutorial. The first three
 * scenarios build their own terrain out of the real world's cells and ask the
 * shipping decision (`game_test_pick_spawn`); the last one is a census over
 * generated seed starts, which is what the player actually gets.
 *
 * Host-only: needs the testing archive because the pick is exposed behind
 * MINENANO_TESTING.
 */
#include "game.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* How far a tree counts as "in view" at the start, and how far the walk may
   look for one (the decision's SPAWN_SCAN_RINGS). */
#define TREE_REACH 16
#define TREE_SCAN_RINGS 32

static int drain_window(Game *game) {
    for (int i = 0; i < 400000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY) return 1;
        if (result == WORLD_STEP_ERROR) return 0;
    }
    return 0;
}

static void new_game(Game *game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    if (!game_alloc(game)) {
        (void)fputs("could not allocate the world layer\n", stderr);
        exit(2);
    }
    if (!game_new_world(game, seed)) {
        (void)fputs("could not start a new world\n", stderr);
        exit(2);
    }
    if (!drain_window(game)) {
        (void)fputs("the window never became resident\n", stderr);
        exit(3);
    }
}

/* Top solid cell of a column, or -1 for a column open to the sky. */
static int top_solid(const Game *game, int x, int z) {
    for (int y = WORLD_HEIGHT - 1; y > 0; --y)
        if (game_block_is_solid(game_block(game, x, y, z))) return y;
    return -1;
}

/* Centre the streaming window on the map centre, so the staging below always
   edits resident cells instead of silently missing them. */
static void centre_window(Game *game) {
    game->x = (float)(WORLD_WIDTH / 2) + 0.5f;
    game->z = (float)(WORLD_DEPTH / 2) + 0.5f;
    game->y = (float)WORLD_SEA_LEVEL + 8.0f + PLAYER_EYE_HEIGHT;
    world_request_window(game->world, (WORLD_WIDTH / 2) >> 4,
                         (WORLD_DEPTH / 2) >> 4);
    game->world_ready = 1;
    (void)drain_window(game);
}

/* The highest ground in a square, so the staged plateau clears every hill.
   Square, not disk: the spawn walk visits Chebyshev rings, whose corners sit
   past the Euclidean radius, and a corner the staging missed would leave
   generated grass (or a trunk) inside a scenario meant to be all sand. */
static int highest_ground(const Game *game, int radius) {
    const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
    int highest = 0;
    for (int dz = -radius; dz <= radius; ++dz) {
        for (int dx = -radius; dx <= radius; ++dx) {
            const int top = top_solid(game, cx + dx, cz + dz);
            if (top > highest) highest = top;
        }
    }
    return highest;
}

/* A flat square of `top` around the map centre with `headroom` clear cells
   over it. Returns the number of columns the world refused (a non-resident
   cell), so a staging bug fails the test instead of changing the scenario. */
static int flatten_area(Game *game, int radius, uint8_t top, int headroom) {
    const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
    const int y = highest_ground(game, radius) + 1;
    int refused = 0;
    for (int dz = -radius; dz <= radius; ++dz) {
        for (int dx = -radius; dx <= radius; ++dx) {
            const int x = cx + dx, z = cz + dz;
            if (game_set_block(game, x, y, z, top) != WORLD_ACCESS_OK) {
                ++refused;
                continue;
            }
            for (int up = 1; up <= headroom; ++up)
                (void)game_set_block(game, x, y + up, z, BLOCK_AIR);
        }
    }
    return refused;
}

/* --- The census oracle -------------------------------------------------
   The decision's own criteria, restated here: a column is standable when it
   is dry, above the sea and has two clear cells; a column holds a trunk when
   a log sits in its top few cells. Keeping the oracle independent of the
   decision is the point — it reads the generated world and says what a
   correct opening pose is allowed to be. */

static int standable_column(const Game *game, int x, int z, int ground) {
    if (ground <= WORLD_SEA_LEVEL) return 0;
    if (ground + 3 >= WORLD_HEIGHT) return 0;
    if (game_block_is_solid(game_block(game, x, ground + 1, z))) return 0;
    if (game_block_is_solid(game_block(game, x, ground + 2, z))) return 0;
    return 1;
}

static int trunk_column(const Game *game, int x, int z, int ground) {
    for (int d = 0; d < 6 && ground - d >= 0; ++d)
        if (block_is_wood(game_block(game, x, ground - d, z))) return 1;
    return 0;
}

/* What the walk can find inside its scan rings, around the map centre:
   a trunk with a standable spot beside it, and a standable grass column.
   `with_grass_spot` is the stricter tree (one whose neighbour is grass). */
static void scan_origin(const Game *game, int *with_tree, int *with_grass_spot,
                        int *with_grass) {
    const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
    *with_tree = 0;
    *with_grass_spot = 0;
    *with_grass = 0;
    for (int radius = 0; radius <= TREE_SCAN_RINGS; ++radius) {
        for (int dz = -radius; dz <= radius; ++dz) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (radius > 0 && dx > -radius && dx < radius &&
                    dz > -radius && dz < radius)
                    continue;
                const int x = cx + dx, z = cz + dz;
                if (x < 3 || x >= WORLD_WIDTH - 3 || z < 3 ||
                    z >= WORLD_DEPTH - 3)
                    continue;
                const int ground = top_solid(game, x, z);
                if (ground < 0) continue;
                const uint8_t top = game_block(game, x, ground, z);
                if (top == BLOCK_GRASS && standable_column(game, x, z, ground))
                    *with_grass = 1;
                if (!trunk_column(game, x, z, ground)) continue;
                for (int r = 2; r <= 5 && !*with_tree; ++r) {
                    for (int sz = -r; sz <= r && !*with_tree; ++sz) {
                        for (int sx = -r; sx <= r; ++sx) {
                            if (sx > -r && sx < r && sz > -r && sz < r)
                                continue;
                            const int wx = x + sx, wz = z + sz;
                            const int wg = top_solid(game, wx, wz);
                            if (wg < 0) continue;
                            const uint8_t wtop = game_block(game, wx, wg, wz);
                            if (wtop != BLOCK_GRASS && wtop != BLOCK_SAND)
                                continue;
                            if (!standable_column(game, wx, wz, wg)) continue;
                            *with_tree = 1;
                            if (wtop == BLOCK_GRASS) *with_grass_spot = 1;
                            break;
                        }
                    }
                }
            }
        }
    }
}

/* 1 when a trunk stands within `reach` blocks (x/z) of the point. */
static int trunk_near(const Game *game, int px, int pz, int reach) {
    for (int dz = -reach; dz <= reach; ++dz) {
        for (int dx = -reach; dx <= reach; ++dx) {
            if (dx * dx + dz * dz > reach * reach) continue;
            const int x = px + dx, z = pz + dz;
            if (x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH)
                continue;
            const int top = top_solid(game, x, z);
            if (top < 0) continue;
            for (int d = 0; d < 6 && top - d >= 0; ++d)
                if (block_is_wood(game_block(game, x, top - d, z))) return 1;
        }
    }
    return 0;
}

/* Asks the shipping decision where a new body would wake up. */
static void pick(const Game *game, float *x, float *z, int *feet_y) {
    *x = -1.0f;
    *z = -1.0f;
    *feet_y = -1;
    game_test_pick_spawn(game, x, z, feet_y);
}

int main(void) {
    Game game;

    /* --- A tree at the centre of a sand flat wins over nearer sand -------- */
    {
        new_game(&game, 0x5eed7e11u);
        centre_window(&game);
        CHECK(flatten_area(&game, 14, BLOCK_SAND, 6) == 0);
        /* A five-by-five grass clearing with a trunk in its middle, seven
           blocks off the centre: inside the staged disk, closer to the centre
           than anything the generator left outside it, and wide enough that
           the 2..5 ring the decision uses lands on grass. */
        const int tx = WORLD_WIDTH / 2 + 7, tz = WORLD_DEPTH / 2 + 7;
        const int ground = top_solid(&game, tx, tz);
        CHECK(ground > WORLD_SEA_LEVEL);
        for (int dz = -2; dz <= 2; ++dz)
            for (int dx = -2; dx <= 2; ++dx)
                CHECK(game_set_block(&game, tx + dx, ground, tz + dz,
                                     BLOCK_GRASS) == WORLD_ACCESS_OK);
        for (int up = 1; up <= 4; ++up)
            CHECK(game_set_block(&game, tx, ground + up, tz, BLOCK_WOOD) ==
                  WORLD_ACCESS_OK);
        float x = 0.0f, z = 0.0f;
        int feet_y = 0;
        pick(&game, &x, &z, &feet_y);
        const int px = minenano_floorf(x), pz = minenano_floorf(z);
        CHECK(px >= 0 && px < WORLD_WIDTH && pz >= 0 && pz < WORLD_DEPTH);
        /* Standing on grass, beside the trunk (2..5 out), not inside it. */
        const int floor_y = feet_y - 1;
        CHECK(game_block(&game, px, floor_y, pz) == BLOCK_GRASS);
        const int tdx = px - tx, tdz = pz - tz;
        const int tree_distance = tdx * tdx + tdz * tdz;
        CHECK(tree_distance >= 4 && tree_distance <= 25);
        /* The staged clearing is clear of leaves: the body has headroom. */
        CHECK(!game_block_is_solid(game_block(&game, px, floor_y + 1, pz)));
        CHECK(!game_block_is_solid(game_block(&game, px, floor_y + 2, pz)));
        game_free(&game);
    }

    /* --- No tree: grass still beats the sand at the centre --------------- */
    {
        new_game(&game, 0x5eed7e11u);
        centre_window(&game);
        CHECK(flatten_area(&game, 14, BLOCK_SAND, 6) == 0);
        /* A grass patch at ring 10, with no trunk anywhere in the staged
           disk: the walk must pass the sand at ring 0 and settle on grass. */
        const int gx = WORLD_WIDTH / 2 + 10, gz = WORLD_DEPTH / 2;
        const int ground = top_solid(&game, gx, gz);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
                CHECK(game_set_block(&game, gx + dx, ground, gz + dz,
                                     BLOCK_GRASS) == WORLD_ACCESS_OK);
        float x = 0.0f, z = 0.0f;
        int feet_y = 0;
        pick(&game, &x, &z, &feet_y);
        const int px = minenano_floorf(x), pz = minenano_floorf(z);
        /* The near sand was passed over: either the pick is on grass, or it
           stands beside a generated trunk that happened to be found first
           (trees outrank grass by design). */
        const int in_staged_sand = game_block(&game, px, feet_y - 1, pz) == BLOCK_SAND &&
                                   abs(px - WORLD_WIDTH / 2) <= 14 &&
                                   abs(pz - WORLD_DEPTH / 2) <= 14;
        CHECK(!in_staged_sand);
        game_free(&game);
    }

    /* --- Sand everywhere: the old fallback still answers ----------------- */
    {
        new_game(&game, 0x0ddf00d5u);
        centre_window(&game);
        /* Thirty-two is exactly the ring limit the decision uses (and the
           widest disk the 5x5 window can hold around the map centre), so no
           generator grass or trunk survives inside the hunt. */
        CHECK(flatten_area(&game, 32, BLOCK_SAND, 6) == 0);
        float x = 0.0f, z = 0.0f;
        int feet_y = 0;
        pick(&game, &x, &z, &feet_y);
        const int px = minenano_floorf(x), pz = minenano_floorf(z);
        CHECK(px >= 0 && px < WORLD_WIDTH && pz >= 0 && pz < WORLD_DEPTH);
        CHECK(game_block(&game, px, feet_y - 1, pz) == BLOCK_SAND);
        /* And it is a real pose: dry, supported, with two clear cells. */
        CHECK(feet_y > WORLD_SEA_LEVEL);
        CHECK(!game_block_is_solid(game_block(&game, px, feet_y, pz)));
        CHECK(!game_block_is_solid(game_block(&game, px, feet_y + 1, pz)));
        game_free(&game);
    }

    /* --- Census over generated starts ------------------------------------ */
    {
        static const uint32_t seeds[] = {0x5eed7e11u, 0x0ddf00d5u,
                                         0x1234567u, 3735928559u};
        int on_grass = 0;
        int with_tree = 0;
        int standable = 0;
        const int count = (int)(sizeof(seeds) / sizeof(seeds[0]));
        for (int i = 0; i < count; ++i) {
            new_game(&game, seeds[i]);
            const int px = minenano_floorf(game.x);
            const int pz = minenano_floorf(game.z);
            const int feet_y = minenano_floorf(game.y - PLAYER_EYE_HEIGHT);
            const uint8_t under = game_block(&game, px, feet_y - 1, pz);
            const int pick_has_trunk = trunk_near(&game, px, pz, 6);
            if (under == BLOCK_GRASS) ++on_grass;
            if (pick_has_trunk) ++with_tree;
            const int is_standable =
                feet_y > WORLD_SEA_LEVEL &&
                !game_block_is_solid(game_block(&game, px, feet_y, pz)) &&
                !game_block_is_solid(game_block(&game, px, feet_y + 1, pz));
            if (is_standable) ++standable;
            int reachable_tree = 0, reachable_tree_grass = 0;
            int reachable_grass = 0;
            scan_origin(&game, &reachable_tree, &reachable_tree_grass,
                        &reachable_grass);
            /* The contract that has to hold for any seed: a reachable trunk is
               used, and a reachable grass column is used when no trunk is. */
            CHECK(is_standable);
            if (reachable_tree) CHECK(pick_has_trunk);
            if (!reachable_tree && reachable_grass) CHECK(under == BLOCK_GRASS);
            (void)printf("seed %10u: ground=%s tree@6=%d tree@%d=%d "
                         "reachable=%s feet_y=%d\n",
                         seeds[i],
                         under == BLOCK_GRASS ? "grass"
                                              : (under == BLOCK_SAND ? "sand"
                                                                     : "other"),
                         pick_has_trunk,
                         TREE_REACH, trunk_near(&game, px, pz, TREE_REACH),
                         reachable_tree ? "tree"
                                        : (reachable_grass ? "grass" : "none"),
                         feet_y);
            /* The decision is one-time, at world creation. Timing it here is
               host-only (the device is slower and unmeasured), but it says
               whether the ring walk is a frame cost or a load-screen cost. */
            {
                float tx = 0.0f, tz = 0.0f;
                int ty = 0;
                const clock_t started = clock();
                for (int k = 0; k < 20; ++k) pick(&game, &tx, &tz, &ty);
                const double us =
                    (double)(clock() - started) * 1000000.0 /
                    ((double)CLOCKS_PER_SEC * 20.0);
                (void)printf("  decision: %.0f us per pick (host)\n", us);
            }
            game_free(&game);
        }
        (void)printf("spawn census: %d/%d grass, %d/%d with a trunk within %d, "
                     "%d/%d standable\n",
                     on_grass, count, with_tree, count, TREE_REACH,
                     standable, count);
        /* The contract, not a headcount: every start must be standable, a
           tree is used whenever one is reachable, and grass is used whenever
           it is reachable and no tree is. A world whose whole scan ring is
           beach keeps the era's sand answer — that is the fallback, not a
           miss. */
        CHECK(standable == count);
    }

    puts("all spawn-bias checks passed");
    return 0;
}
