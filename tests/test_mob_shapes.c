#include "game.h"
#include "mobs.h"
#include "shapes.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Mob movement against partial block shapes (post-audit hardening, §1 and §2).
 *
 * Two behaviours are regression cases here:
 *   1. a blocked diagonal step resolves per axis, so a body pressed against a
 *      wall slides along the free axis instead of stopping dead;
 *   2. clearance reads the real shape geometry, so a bottom slab is climbed by
 *      half a block, an upper slab by a whole one, a fence post blocks only
 *      its post, and a torch (non-solid) blocks nothing.
 *
 * The clearance callback below is the same rule game_mob_box_free applies to
 * the live world: only solid cells are considered, a full cube blocks its
 * whole cell, and a partial shape blocks exactly the boxes src/game/shapes.c
 * returns. It is a synthetic stage for the module, not a copy of the game
 * wiring -- the live callback is covered end to end by tests/test_game.c.
 * Links mobs.c + shapes.c only: no world, save or renderer.
 */

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* Grid bounds. Enough room for a 9-block corridor and a fall. */
#define SW_X 40
#define SW_Y 12
#define SW_Z 20

/* Half-width of both body kinds used below. */
#define HW_ZOMBIE (MOB_ZOMBIE_WIDTH * 0.5f)
#define HW_PIG (MOB_PIG_WIDTH * 0.5f)

/* The mob step-up fits inside one block, so a walking body stays below y=4. */
#define MOB_FLOOR 1.0f

typedef struct {
    uint8_t id[SW_X][SW_Y][SW_Z];
    uint8_t meta[SW_X][SW_Y][SW_Z];
} ShapeWorld;

static void sw_clear(ShapeWorld *world) {
    memset(world, 0, sizeof(*world));
}

static void sw_set(ShapeWorld *world, int x, int y, int z, uint8_t id,
                   uint8_t meta) {
    if (x < 0 || x >= SW_X || y < 0 || y >= SW_Y || z < 0 || z >= SW_Z) return;
    world->id[x][y][z] = id;
    world->meta[x][y][z] = meta;
}

/* One full stone layer at `y`, the floor every case stands on. */
static void sw_floor(ShapeWorld *world, int y) {
    for (int x = 0; x < SW_X; ++x)
        for (int z = 0; z < SW_Z; ++z) sw_set(world, x, y, z, BLOCK_STONE, 0);
}

static void sw_fill(ShapeWorld *world, int x0, int y0, int z0, int x1, int y1,
                    int z1, uint8_t id, uint8_t meta) {
    for (int x = x0; x <= x1; ++x)
        for (int y = y0; y <= y1; ++y)
            for (int z = z0; z <= z1; ++z) sw_set(world, x, y, z, id, meta);
}

/* --- Terrain callbacks ---------------------------------------------------- */

/* 1 = solid, 0 = passable, 2 = unloaded. Out of bounds reads as unloaded, the
   same verdict the live window gives for a chunk that is not resident. */
static int sw_solid(void *ctx, int x, int y, int z) {
    const ShapeWorld *world = (const ShapeWorld *)ctx;
    if (!world || x < 0 || x >= SW_X || z < 0 || z >= SW_Z) return 2;
    if (y < 0) return 2;
    if (y >= SW_Y) return 0;
    return shape_is_solid(world->id[x][y][z], world->meta[x][y][z]) ? 1 : 0;
}

/* Exact clearance for one body box. */
static int sw_box_free(void *ctx, float min_x, float min_y, float min_z,
                       float max_x, float max_y, float max_z) {
    const ShapeWorld *world = (const ShapeWorld *)ctx;
    if (!world) return 0;
    /* Same 0.02 vertical shrink the live callback uses, so a body resting on a
       surface reads clear instead of marginally inside it. */
    const float lo_y = min_y + 0.02f;
    const float hi_y = max_y - 0.02f;
    const int bottom = (int)floorf(lo_y);
    const int top = (int)floorf(hi_y);
    const int x0 = (int)floorf(min_x), x1 = (int)floorf(max_x);
    const int z0 = (int)floorf(min_z), z1 = (int)floorf(max_z);
    for (int x = x0; x <= x1; ++x) {
        for (int z = z0; z <= z1; ++z) {
            for (int y = bottom; y <= top; ++y) {
                if (x < 0 || x >= SW_X || z < 0 || z >= SW_Z || y < 0 ||
                    y >= SW_Y)
                    return 0;   /* unloaded: blocks movement */
                const uint8_t id = world->id[x][y][z];
                const uint8_t meta = world->meta[x][y][z];
                if (!shape_is_solid(id, meta)) continue;
                if (shape_is_full(id)) return 0;
                ShapeBox boxes[SHAPE_MAX_BOXES];
                const int count = shape_boxes(id, meta, boxes, SHAPE_MAX_BOXES);
                for (int i = 0; i < count; ++i) {
                    const ShapeBox *box = &boxes[i];
                    if (max_x > (float)x + box->x0 &&
                        min_x < (float)x + box->x1 &&
                        hi_y > (float)y + box->y0 &&
                        lo_y < (float)y + box->y1 &&
                        max_z > (float)z + box->z0 &&
                        min_z < (float)z + box->z1)
                        return 0;
                }
            }
        }
    }
    return 1;
}

static MobTerrain sw_terrain(ShapeWorld *world) {
    const MobTerrain terrain = {sw_solid, world, sw_box_free, world,
                                NULL, NULL, NULL, NULL, NULL, NULL};
    return terrain;
}

/* --- Driving the real mob loop ------------------------------------------- */

/* Sight that never blocks: every case wants a held heading, not a chase
   verdict -- LOS itself is covered by tests/test_mobs.c. */
static int clear_los(void *ctx, float x0, float y0, float z0, float x1,
                     float y1, float z1) {
    (void)ctx;
    (void)x0;
    (void)y0;
    (void)z0;
    (void)x1;
    (void)y1;
    (void)z1;
    return 1;
}

static const MobObserver clear_observer = {clear_los, NULL, NULL, NULL,
                                          NULL, NULL, NULL, NULL,
                                          NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};

/* The spawner is parked for every case: this file measures the bodies it
   places, and an extra arrival mid-assertion would be noise, not coverage. */
static void park_spawner(MobPool *pool) {
    pool->spawner.timer = -1.0e9f;
}

/* A zombie that walks at the player from (x, y, z) and keeps walking: the
   attack beat and the flinch would stop the body, so the cooldown is parked
   as well. */
static void place_chaser(MobPool *pool, float x, float y, float z) {
    mobs_init(pool, 0x5eed1234u);
    park_spawner(pool);
    mob_setup(&pool->mobs[0], MOB_KIND_ZOMBIE, x, y, z);
    pool->mobs[0].ai_state = MOB_AI_CHASE;
    pool->mobs[0].attack_cooldown = 1.0e9f;
}

/* A passive body walking a fixed heading: yaw and timer are set, so WANDER
   holds the direction for as long as the case runs. */
static void place_walker(MobPool *pool, uint8_t kind, float x, float y, float z,
                         float yaw) {
    mobs_init(pool, 0x5eed1234u);
    park_spawner(pool);
    mob_setup(&pool->mobs[0], kind, x, y, z);
    pool->mobs[0].ai_state = MOB_AI_WANDER;
    pool->mobs[0].state_timer = 1.0e9f;
    pool->mobs[0].yaw = yaw;
}

static void run_steps(MobPool *pool, const MobTerrain *terrain, float px,
                      float py, float pz, int steps) {
    for (int i = 0; i < steps; ++i)
        (void)mobs_update(pool, 0.05f, px, py, pz, 1, terrain,
                          &clear_observer);
}

static int nearf(float a, float b, float epsilon) {
    return fabsf(a - b) <= epsilon;
}

int main(void) {
    /* --- 1. WALL: a diagonal walk slides along the free axis ------------- */
    {
        /* A four-tall wall plane at x == 5. The body presses into it and must
           keep travelling on z instead of stopping at the impact frame. */
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 5, 1, 0, 5, 4, SW_Z - 1, BLOCK_STONE, 0);

        MobPool pool;
        place_chaser(&pool, 2.5f, MOB_FLOOR, 2.5f);
        const MobTerrain terrain = sw_terrain(&world);
        /* Player to the north-east: sin/cos are equal, so the desired motion
           is a true diagonal into the wall. */
        const float start_z = pool.mobs[0].z;
        float min_wall_clearance = 1.0e9f;
        for (int step = 0; step < 80; ++step) {
            run_steps(&pool, &terrain, 14.0f, MOB_FLOOR, 14.0f, 1);
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            const float clearance = 5.0f - (mob->x + HW_ZOMBIE);
            if (clearance < min_wall_clearance) min_wall_clearance = clearance;
            CHECK(clearance >= -1.0e-4f);          /* never inside the wall */
            CHECK(nearf(mob->y, MOB_FLOOR, 0.03f)); /* walker stays grounded */
        }
        const Mob *mob = mobs_at(&pool, 0);
        CHECK(mob != NULL);
        CHECK(mob->x + HW_ZOMBIE > 4.9f);            /* it did reach the wall */
        CHECK(mob->z - start_z > 3.0f);              /* and slid along it */
        CHECK(min_wall_clearance < 0.2f);
    }

    /* --- 2. STEP: one full block is climbed, not bumped ----------------- */
    {
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 5, 1, 0, SW_X - 1, 1, SW_Z - 1, BLOCK_STONE, 0);

        MobPool pool;
        place_chaser(&pool, 3.0f, MOB_FLOOR, 4.5f);
        const MobTerrain terrain = sw_terrain(&world);
        run_steps(&pool, &terrain, 14.0f, MOB_FLOOR + 1.0f, 4.5f, 60);
        const Mob *mob = mobs_at(&pool, 0);
        CHECK(mob != NULL);
        CHECK(nearf(mob->y, MOB_FLOOR + 1.0f, 0.03f));  /* feet on the step */
        CHECK(mob->x > 7.0f);                           /* and it kept going */
        CHECK(mob->on_ground == 1);
    }

    /* --- 3a. SLAB (bottom half): a half-height step --------------------- */
    {
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 5, 1, 0, SW_X - 1, 1, SW_Z - 1, BLOCK_SLAB, 0);

        MobPool pool;
        place_chaser(&pool, 3.0f, MOB_FLOOR, 4.5f);
        const MobTerrain terrain = sw_terrain(&world);
        run_steps(&pool, &terrain, 14.0f, MOB_FLOOR, 4.5f, 60);
        const Mob *mob = mobs_at(&pool, 0);
        CHECK(mob != NULL);
        CHECK(nearf(mob->y, MOB_FLOOR + 0.5f, 0.06f));  /* half block, not one */
        CHECK(mob->y < MOB_FLOOR + 0.9f);
        CHECK(mob->x > 7.0f);
    }

    /* --- 3b. SLAB (top half): the same id, a whole-block step ----------- */
    {
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 5, 1, 0, SW_X - 1, 1, SW_Z - 1, BLOCK_SLAB,
                SHAPE_META_SLAB_TOP);

        MobPool pool;
        place_chaser(&pool, 3.0f, MOB_FLOOR, 4.5f);
        const MobTerrain terrain = sw_terrain(&world);
        run_steps(&pool, &terrain, 14.0f, MOB_FLOOR + 1.0f, 4.5f, 60);
        const Mob *mob = mobs_at(&pool, 0);
        CHECK(mob != NULL);
        /* Metadata moved the solid half up, so the top is a full block above
           the floor: the body must climb onto it, not through it. */
        CHECK(nearf(mob->y, MOB_FLOOR + 1.0f, 0.06f));
        CHECK(mob->y > MOB_FLOOR + 0.9f);
        CHECK(mob->x > 7.0f);
    }

    /* --- 4. STAIRS: two half-steps, not one full block ------------------ */
    {
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 5, 1, 0, SW_X - 1, 1, SW_Z - 1, BLOCK_WOOD_STAIRS,
                1);   /* facing +X: the quarter step sits on the far half */

        MobPool pool;
        place_chaser(&pool, 3.4f, MOB_FLOOR, 4.5f);
        const MobTerrain terrain = sw_terrain(&world);
        float feet_on_lower = -1.0f;
        for (int step = 0; step < 120; ++step) {
            run_steps(&pool, &terrain, 14.0f, MOB_FLOOR + 2.0f, 4.5f, 1);
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            if (feet_on_lower < 0.0f && mob->x > 5.0f) feet_on_lower = mob->y;
        }
        const Mob *mob = mobs_at(&pool, 0);
        CHECK(mob != NULL);
        /* On the lower slab first (the tread), then on the upper step. */
        CHECK(feet_on_lower > MOB_FLOOR + 0.4f && feet_on_lower < MOB_FLOOR + 0.6f);
        CHECK(nearf(mob->y, MOB_FLOOR + 1.0f, 0.06f));
        CHECK(mob->x > 5.5f);
    }

    /* --- 5. CORNER: two walls, neither is entered ----------------------- */
    {
        /* Inside corner at (8, 9): free space is x < 8 and z < 9. */
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 8, 1, 0, 8, 4, 9, BLOCK_STONE, 0);
        sw_fill(&world, 0, 1, 9, 8, 4, 9, BLOCK_STONE, 0);

        MobPool pool;
        place_chaser(&pool, 3.5f, MOB_FLOOR, 3.5f);
        const MobTerrain terrain = sw_terrain(&world);
        for (int step = 0; step < 200; ++step) {
            run_steps(&pool, &terrain, 14.0f, MOB_FLOOR, 14.0f, 1);
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            CHECK(mob->x + HW_ZOMBIE <= 8.0f + 1.0e-4f);
            CHECK(mob->z + HW_ZOMBIE <= 9.0f + 1.0e-4f);
        }
        const Mob *mob = mobs_at(&pool, 0);
        CHECK(mob != NULL);
        /* It reached the corner rather than being blocked early. */
        CHECK(mob->x > 7.0f);
        CHECK(mob->z > 8.0f);
    }

    /* --- 6. NARROW CORRIDOR: a one-block lane is traversable ------------ */
    {
        /* Walls at z == 4 and z == 6, one free cell at z == 5. */
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 3, 1, 4, SW_X - 1, 4, 4, BLOCK_STONE, 0);
        sw_fill(&world, 3, 1, 6, SW_X - 1, 4, 6, BLOCK_STONE, 0);

        const MobTerrain terrain = sw_terrain(&world);
        {
            MobPool pool;
            place_chaser(&pool, 5.5f, MOB_FLOOR, 5.5f);
            for (int step = 0; step < 100; ++step) {
                run_steps(&pool, &terrain, 18.0f, MOB_FLOOR, 5.5f, 1);
                const Mob *mob = mobs_at(&pool, 0);
                CHECK(mob != NULL);
                CHECK(mob->z - HW_ZOMBIE > 4.0f);
                CHECK(mob->z + HW_ZOMBIE < 6.0f);
            }
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            CHECK(mob->x > 14.0f);            /* walked the lane */
            CHECK(nearf(mob->y, MOB_FLOOR, 0.03f));
        }
        {
            /* The wider body (0.9 against a 1.0 lane) still fits and walks. */
            MobPool pool;
            place_walker(&pool, MOB_KIND_PIG, 5.5f, MOB_FLOOR, 5.5f,
                         1.5707963f);   /* +x */
            for (int step = 0; step < 100; ++step) {
                run_steps(&pool, &terrain, 14.0f, MOB_FLOOR, 5.5f, 1);
                const Mob *mob = mobs_at(&pool, 0);
                CHECK(mob != NULL);
                CHECK(mob->z - HW_PIG > 4.0f);
                CHECK(mob->z + HW_PIG < 6.0f);
            }
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            CHECK(mob->x > 9.0f);
        }
    }

    /* --- 7a. LOW CEILING: a step-up that would not fit is refused ------- */
    {
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 5, 1, 0, 5, 1, SW_Z - 1, BLOCK_STONE, 0);
        /* A ceiling over the step: a body standing on the step (feet +2) would
           need two and a half blocks and hits it. */
        sw_fill(&world, 5, 3, 0, 5, 3, SW_Z - 1, BLOCK_STONE, 0);

        MobPool pool;
        place_chaser(&pool, 3.4f, MOB_FLOOR, 4.5f);
        const MobTerrain terrain = sw_terrain(&world);
        for (int step = 0; step < 80; ++step) {
            run_steps(&pool, &terrain, 10.0f, MOB_FLOOR, 4.5f, 1);
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            CHECK(mob->x + HW_ZOMBIE <= 5.0f + 1.0e-4f);   /* still outside */
            CHECK(mob->y == MOB_FLOOR);                    /* never lifted */
        }
    }
    /* --- 7b. the same step without the ceiling is climbed --------------- */
    {
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 5, 1, 0, SW_X - 1, 1, SW_Z - 1, BLOCK_STONE, 0);

        MobPool pool;
        place_chaser(&pool, 3.4f, MOB_FLOOR, 4.5f);
        const MobTerrain terrain = sw_terrain(&world);
        run_steps(&pool, &terrain, 10.0f, MOB_FLOOR + 1.0f, 4.5f, 60);
        const Mob *mob = mobs_at(&pool, 0);
        CHECK(mob != NULL);
        CHECK(nearf(mob->y, MOB_FLOOR + 1.0f, 0.03f));
        CHECK(mob->x > 6.0f);
    }
    /* --- 7c. LOW TUNNEL: the body needs its own headroom ---------------- */
    {
        /* A ceiling over a lane: the zombie is 1.9 tall, so one free cell is
           not enough and two are. The body box is what collides, and a body
           that does not fit is stopped outside the entrance instead of being
           squeezed into the ceiling. */
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_fill(&world, 5, 2, 4, 12, 2, 6, BLOCK_STONE, 0);   /* 1 cell */

        MobPool pool;
        place_chaser(&pool, 3.4f, MOB_FLOOR, 5.5f);
        const MobTerrain terrain = sw_terrain(&world);
        for (int step = 0; step < 80; ++step) {
            run_steps(&pool, &terrain, 18.0f, MOB_FLOOR, 5.5f, 1);
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            CHECK(mob->x + HW_ZOMBIE <= 5.0f + 1.0e-4f);
            CHECK(mob->y == MOB_FLOOR);
        }

        /* Raise the same passage by one cell: the body fits and walks it. */
        ShapeWorld tall;
        sw_clear(&tall);
        sw_floor(&tall, 0);
        sw_fill(&tall, 5, 3, 4, 12, 3, 6, BLOCK_STONE, 0);
        MobPool walker;
        place_chaser(&walker, 3.4f, MOB_FLOOR, 5.5f);
        const MobTerrain tall_terrain = sw_terrain(&tall);
        run_steps(&walker, &tall_terrain, 18.0f, MOB_FLOOR, 5.5f, 120);
        const Mob *gone = mobs_at(&walker, 0);
        CHECK(gone != NULL);
        CHECK(gone->x > 13.0f);
        CHECK(nearf(gone->y, MOB_FLOOR, 0.03f));
    }

    /* --- 8. FENCE: the post blocks, the open corner does not ------------ */
    {
        /* A fence cell is a post plus two bars, never a cube: a body dropped
           over the post rests on top of it, one dropped over the open corner
           falls to the floor. */
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_set(&world, 5, 1, 5, BLOCK_FENCE, 0);
        const MobTerrain terrain = sw_terrain(&world);

        {
            MobPool pool;
            mobs_init(&pool, 8u);
            park_spawner(&pool);
            /* Centred on the post (cell-local 0.5). */
            mob_setup(&pool.mobs[0], MOB_KIND_PIG, 5.5f, 3.0f, 5.5f);
            pool.mobs[0].ai_state = MOB_AI_IDLE;
            pool.mobs[0].state_timer = 1.0e9f;
            run_steps(&pool, &terrain, 20.0f, MOB_FLOOR, 20.0f, 60);
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            CHECK(nearf(mob->y, MOB_FLOOR + 1.0f, 0.06f));   /* on the post */
        }
        {
            MobPool pool;
            mobs_init(&pool, 8u);
            park_spawner(&pool);
            /* Centred over the cell corner: the body covers the open corner
               square and clears the post and both bars (which start at 6/16
               of the cell). */
            mob_setup(&pool.mobs[0], MOB_KIND_PIG, 4.9f, 3.0f, 4.9f);
            pool.mobs[0].ai_state = MOB_AI_IDLE;
            pool.mobs[0].state_timer = 1.0e9f;
            run_steps(&pool, &terrain, 20.0f, MOB_FLOOR, 20.0f, 60);
            const Mob *mob = mobs_at(&pool, 0);
            CHECK(mob != NULL);
            CHECK(nearf(mob->y, MOB_FLOOR, 0.06f));          /* fell through */
        }
    }

    /* --- 9. TORCH: a non-solid partial shape blocks nothing ------------- */
    {
        ShapeWorld world;
        sw_clear(&world);
        sw_floor(&world, 0);
        sw_set(&world, 5, 1, 5, BLOCK_TORCH, 0);
        const MobTerrain terrain = sw_terrain(&world);

        MobPool pool;
        mobs_init(&pool, 9u);
        park_spawner(&pool);
        mob_setup(&pool.mobs[0], MOB_KIND_PIG, 5.5f, 3.0f, 5.5f);
        pool.mobs[0].ai_state = MOB_AI_IDLE;
        pool.mobs[0].state_timer = 1.0e9f;
        run_steps(&pool, &terrain, 20.0f, MOB_FLOOR, 20.0f, 60);
        const Mob *mob = mobs_at(&pool, 0);
        CHECK(mob != NULL);
        /* The torch's own top is at +0.625: a body resting above that would
           have been supported by a shape that must not support anything. */
        CHECK(mob->y < MOB_FLOOR + 0.3f);
        CHECK(nearf(mob->y, MOB_FLOOR, 0.06f));
    }

    (void)printf("all mob shape checks passed\n");
    return 0;
}
