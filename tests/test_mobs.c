#include "mobs.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* Synthetic flat world: every cell at y <= 0 is solid, everything above is
   passable air. No Game, no renderer, no world module needed. */
static int flat_world(void *ctx, int x, int y, int z) {
    (void)ctx;
    (void)x;
    (void)z;
    return (y <= 0) ? 1 : 0;
}

/* Flat world with a wall plane at x == 5, four cells tall. */
static int wall_world(void *ctx, int x, int y, int z) {
    (void)ctx;
    (void)z;
    if (y <= 0) return 1;
    if (x == 5 && y >= 1 && y <= 4) return 1;
    return 0;
}

/* Visibility through the same wall: anything crossing x in [5, 6) below
   y = 4 is unseen. */
static int wall_los(void *ctx, float x0, float y0, float z0, float x1,
                    float y1, float z1) {
    (void)ctx;
    (void)z0;
    (void)z1;
    const float dx = x1 - x0, dy = y1 - y0;
    const float dist = sqrtf(dx * dx + dy * dy);
    const int steps = (int)(dist / 0.2f) + 1;
    for (int i = 1; i < steps; ++i) {
        const float t = (float)i / (float)steps;
        const float px = x0 + dx * t, py = y0 + dy * t;
        if (px >= 5.0f && px < 6.0f && py >= 0.0f && py < 4.0f) return 0;
    }
    return 1;
}

/* Visibility that never blocks: the open-field observer. */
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

/* Cell-only terrain wrappers. The flat and wall worlds have no partial
   shapes, so they exercise the module's own grid fallback (box_free NULL);
   the partial-shape cases below supply an exact box test of their own. */
static const MobTerrain flat_terrain = {flat_world, NULL, NULL, NULL};
static const MobTerrain wall_terrain = {wall_world, NULL, NULL, NULL};

static struct {
    int called;
    uint8_t kind;
    float x, y, z;
} drop_cap;

static void capture_drop(void *ctx, uint8_t kind, float x, float y, float z) {
    (void)ctx;
    drop_cap.called = 1;
    drop_cap.kind = kind;
    drop_cap.x = x;
    drop_cap.y = y;
    drop_cap.z = z;
}

/* Skeleton shots and creeper blasts are announced through the observer, so
   the module can be tested without a Game, an arrow pool or a world. */
static struct {
    int called;
    float x, y, z, tx, ty, tz;
} shot_cap;

static void capture_shot(void *ctx, float x, float y, float z, float tx,
                         float ty, float tz) {
    (void)ctx;
    shot_cap.called = 1;
    shot_cap.x = x;
    shot_cap.y = y;
    shot_cap.z = z;
    shot_cap.tx = tx;
    shot_cap.ty = ty;
    shot_cap.tz = tz;
}

static struct {
    int called;
    float x, y, z, radius;
} boom_cap;

static void capture_boom(void *ctx, float x, float y, float z,
                         float radius) {
    (void)ctx;
    boom_cap.called = 1;
    boom_cap.x = x;
    boom_cap.y = y;
    boom_cap.z = z;
    boom_cap.radius = radius;
}

static int count_kind(const MobPool *pool, uint8_t kind) {
    int count = 0;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *mob = mobs_at(pool, i);
        if (mob && mob->kind == kind) ++count;
    }
    return count;
}

static void make_mob(Mob *mob, uint8_t kind, float x, float y, float z,
                     float health) {
    mob_setup(mob, kind, x, y, z);
    mob->health = health;
    mob->on_ground = 1;
}

int main(void) {
    /* --- Passive mobs spawn during the day ------------------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 12345u);
        int spawned = 0;
        for (int step = 0; step < 40 * 60 && !spawned; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 0,
                              &flat_terrain, NULL);
            for (int i = 0; i < MOB_LIMIT; ++i) {
                const Mob *mob = mobs_at(&pool, i);
                if (!mob) continue;
                if (mob->kind == MOB_KIND_PIG || mob->kind == MOB_KIND_SHEEP) {
                    const float dx = mob->x - 0.5f;
                    const float dz = mob->z - 0.5f;
                    const float dist = sqrtf(dx * dx + dz * dz);
                    CHECK(dist >= 5.0f - 0.01f);
                    CHECK(dist <= 24.0f + 0.01f);
                    CHECK(mob->health > 0.0f);
                    CHECK(mob->on_ground == 1);
                    /* Spawned through the shared setup: volume + IDLE. */
                    CHECK(mob->width > 0.0f && mob->height > 0.0f);
                    spawned = 1;
                    break;
                }
            }
        }
        CHECK(spawned);
        CHECK(count_kind(&pool, MOB_KIND_ZOMBIE) == 0);
    }

    /* --- Zombies spawn at night and despawn by day ----------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 999u);
        int zombies = 0;
        for (int step = 0; step < 40 * 60 && !zombies; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 1,
                              &flat_terrain, NULL);
            zombies = count_kind(&pool, MOB_KIND_ZOMBIE);
        }
        CHECK(zombies >= 1);

        (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 0,
                          &flat_terrain, NULL);
        CHECK(count_kind(&pool, MOB_KIND_ZOMBIE) == 0);
    }

    /* --- Pursuit and contact damage -------------------------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 7u);
        make_mob(&pool.mobs[0], MOB_KIND_ZOMBIE, 8.0f, 1.0f, 0.0f, 20.0f);
        pool.mobs[0].attack_cooldown = 0.0f;

        int damage = 0;
        for (int step = 0; step < 20 * 6; ++step) {
            damage += mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1,
                                  &flat_terrain, NULL);
        }
        const Mob *zombie = mobs_at(&pool, 0);
        CHECK(zombie != NULL);
        CHECK(zombie->x < 6.0f);
        CHECK(zombie->ai_state == MOB_AI_CHASE ||
              zombie->ai_state == MOB_AI_ATTACK);
        CHECK(damage >= 1);
    }

    /* --- A visible zombie chases; a hidden one wanders ------------------- */
    {
        /* Open field with a clear observer: CHASE. */
        MobPool pool;
        mobs_init(&pool, 11u);
        make_mob(&pool.mobs[0], MOB_KIND_ZOMBIE, 8.0f, 1.0f, 0.0f, 20.0f);
        const MobObserver clear = {clear_los, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
        (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1, &flat_terrain,
                          &clear);
        const Mob *seen = mobs_at(&pool, 0);
        CHECK(seen != NULL);
        CHECK(seen->ai_state == MOB_AI_CHASE);
        CHECK(seen->target_visible == 1);
    }
    {
        /* A wall between zombie and player: no acquisition, no approach,
           no damage, and the body never enters the wall. */
        MobPool pool;
        mobs_init(&pool, 13u);
        make_mob(&pool.mobs[0], MOB_KIND_ZOMBIE, 2.5f, 1.0f, 0.5f, 20.0f);
        pool.mobs[0].attack_cooldown = 0.0f;
        const MobObserver blind = {wall_los, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
        for (int step = 0; step < 20 * 20; ++step) {
            (void)mobs_update(&pool, 0.05f, 10.0f, 1.0f, 0.5f, 1,
                              &wall_terrain, &blind);
            const Mob *zombie = mobs_at(&pool, 0);
            CHECK(zombie != NULL);
            /* Half-width 0.3: the box must stay clear of x == 5. */
            CHECK(zombie->x + zombie->width * 0.5f < 5.0f);
            /* No acquisition through the wall: never CHASE nor ATTACK.
               (Fresh spawns on the player's side may still hit; that is
               correct behavior and not this mob's verdict.) */
            CHECK(zombie->ai_state == MOB_AI_WANDER ||
                  zombie->ai_state == MOB_AI_IDLE);
        }
        const Mob *zombie = mobs_at(&pool, 0);
        CHECK(zombie != NULL);
        CHECK(zombie->ai_state == MOB_AI_WANDER ||
              zombie->ai_state == MOB_AI_IDLE);
    }

    /* --- Player attack hurts, flinches, kills and reports loot ----------- */
    {
        MobPool pool;
        mobs_init(&pool, 42u);
        make_mob(&pool.mobs[2], MOB_KIND_ZOMBIE, 0.0f, 1.0f, 2.0f, 20.0f);

        CHECK(mobs_player_attack(&pool, 0.0f, 1.0f, 0.0f, 0.0f, 3.5f, 10,
                                 NULL) == 10);
        const Mob *hurt = mobs_at(&pool, 2);
        CHECK(hurt != NULL);
        CHECK(hurt->health == 10.0f);
        CHECK(hurt->ai_state == MOB_AI_HURT);

        memset(&drop_cap, 0, sizeof(drop_cap));
        const MobObserver loot = {NULL, NULL, capture_drop, NULL,
                                  NULL, NULL, NULL, NULL};
        CHECK(mobs_player_attack(&pool, 0.0f, 1.0f, 0.0f, 0.0f, 3.5f, 10,
                                 &loot) == 10);
        CHECK(mobs_at(&pool, 2) == NULL);
        CHECK(mobs_count(&pool) == 0);
        CHECK(drop_cap.called == 1);
        CHECK(drop_cap.kind == MOB_KIND_ZOMBIE);

        /* Behind the player, outside the frontal cone: miss. */
        make_mob(&pool.mobs[3], MOB_KIND_ZOMBIE, 0.0f, 1.0f, -2.0f, 20.0f);
        CHECK(mobs_player_attack(&pool, 0.0f, 1.0f, 0.0f, 0.0f, 3.5f, 10,
                                 NULL) == 0);
        /* In front but out of reach: miss. */
        make_mob(&pool.mobs[4], MOB_KIND_ZOMBIE, 0.0f, 1.0f, 10.0f, 20.0f);
        CHECK(mobs_player_attack(&pool, 0.0f, 1.0f, 0.0f, 0.0f, 3.5f, 10,
                                 NULL) == 0);
    }

    /* --- A pig kill reports pork loot at the body ------------------------ */
    {
        MobPool pool;
        mobs_init(&pool, 77u);
        make_mob(&pool.mobs[0], MOB_KIND_PIG, 4.0f, 1.0f, 4.0f, 10.0f);
        memset(&drop_cap, 0, sizeof(drop_cap));
        const MobObserver loot = {NULL, NULL, capture_drop, NULL,
                                  NULL, NULL, NULL, NULL};
        /* Face the pig: player at origin looking +x/+z. */
        CHECK(mobs_player_attack(&pool, 0.0f, 1.0f, 0.0f, 0.7853982f, 8.0f,
                                 100, &loot) == 100);
        CHECK(drop_cap.called == 1);
        CHECK(drop_cap.kind == MOB_KIND_PIG);
        CHECK(fabsf(drop_cap.x - 4.0f) < 0.01f);
        CHECK(fabsf(drop_cap.z - 4.0f) < 0.01f);
    }

    /* --- Gravity settles a mob on the ground ----------------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 5u);
        make_mob(&pool.mobs[1], MOB_KIND_PIG, 20.5f, 6.0f, 20.5f, 10.0f);
        pool.mobs[1].on_ground = 0;

        for (int step = 0; step < 40 * 3; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 0,
                              &flat_terrain, NULL);
        }
        const Mob *pig = mobs_at(&pool, 1);
        CHECK(pig != NULL);
        CHECK(fabsf(pig->y - 1.0f) < 0.001f);
        CHECK(pig->vy == 0.0f);
        CHECK(pig->on_ground == 1);
    }

    /* --- Spawn count never exceeds MOB_LIMIT ----------------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 2024u);
        int max_seen = 0;
        for (int step = 0; step < 20 * 120; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 1,
                              &flat_terrain, NULL);
            const int count = mobs_count(&pool);
            CHECK(count <= MOB_LIMIT);
            if (count > max_seen) max_seen = count;
        }
        CHECK(max_seen == MOB_LIMIT);
    }

    /* --- IDLE really waits; WANDER really walks -------------------------- */
    {
        /* IDLE: three seconds, far from anything, position bit-identical. */
        MobPool pool;
        mobs_init(&pool, 21u);
        make_mob(&pool.mobs[0], MOB_KIND_PIG, 20.0f, 1.0f, 20.0f, 10.0f);
        pool.mobs[0].ai_state = MOB_AI_IDLE;
        pool.mobs[0].state_timer = 30.0f;
        for (int step = 0; step < 60 * 3; ++step) {
            (void)mobs_update(&pool, 0.05f, 40.0f, 1.0f, 40.0f, 0,
                              &flat_terrain, NULL);
        }
        const Mob *idle = mobs_at(&pool, 0);
        CHECK(idle != NULL);
        CHECK(idle->ai_state == MOB_AI_IDLE);
        CHECK(idle->x == 20.0f && idle->z == 20.0f);
    }
    {
        /* WANDER: five seconds on open ground must displace the body. */
        MobPool pool;
        mobs_init(&pool, 22u);
        make_mob(&pool.mobs[0], MOB_KIND_PIG, 20.0f, 1.0f, 20.0f, 10.0f);
        pool.mobs[0].ai_state = MOB_AI_WANDER;
        pool.mobs[0].state_timer = 30.0f;
        for (int step = 0; step < 60 * 5; ++step) {
            (void)mobs_update(&pool, 0.05f, 40.0f, 1.0f, 40.0f, 0,
                              &flat_terrain, NULL);
        }
        const Mob *wanderer = mobs_at(&pool, 0);
        CHECK(wanderer != NULL);
        const float moved =
            fabsf(wanderer->x - 20.0f) + fabsf(wanderer->z - 20.0f);
        CHECK(moved > 1.0f);
    }

    /* --- The spawner works on its own, apart from the pool --------------- */
    {
        MobPool pool;
        mobs_init(&pool, 31337u);
        MobSpawner spawner;
        memset(&spawner, 0, sizeof(spawner));
        int spawned = 0;
        for (int step = 0; step < 40 * 60 && !spawned; ++step) {
            mob_spawner_update(&spawner, &pool, 0.05f, 0.5f, 1.0f, 0.5f, 0,
                               &flat_terrain);
            spawned = mobs_count(&pool) > 0;
        }
        CHECK(spawned);
        CHECK(count_kind(&pool, MOB_KIND_ZOMBIE) == 0);
    }

    /* --- A skeleton announces a shot instead of dealing contact damage --- */
    {
        MobPool pool;
        mobs_init(&pool, 5150u);
        make_mob(&pool.mobs[0], MOB_KIND_SKELETON, 6.0f, 1.0f, 0.0f, 20.0f);
        memset(&shot_cap, 0, sizeof(shot_cap));
        const MobObserver watch = {clear_los, NULL, NULL, NULL, capture_shot,
                                   NULL, NULL, NULL};
        int damage = 0;
        for (int step = 0; step < 20; ++step) {
            damage += mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1,
                                  &flat_terrain, &watch);
        }
        const Mob *skel = mobs_at(&pool, 0);
        CHECK(skel != NULL);
        /* The bow is not a claw: nothing was returned as contact damage. */
        CHECK(damage == 0);
        CHECK(shot_cap.called == 1);
        /* From the skeleton's eye, aimed at the player's feet-box. */
        CHECK(shot_cap.y > 1.0f);
        CHECK(shot_cap.tx < shot_cap.x);
        CHECK(fabsf(shot_cap.ty - 1.0f) < 0.001f);
        /* The cooldown is what stops a machine-gun: one shot, not twenty. */
        for (int step = 0; step < 4; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1,
                              &flat_terrain, &watch);
        }
        CHECK(shot_cap.called == 1);
    }

    /* --- A creeper announces the blast at the point of detonation ------- */
    {
        MobPool pool;
        mobs_init(&pool, 808u);
        make_mob(&pool.mobs[0], MOB_KIND_CREEPER, 1.5f, 1.0f, 0.5f, 20.0f);
        pool.mobs[0].ai_state = MOB_AI_ATTACK;
        pool.mobs[0].state_timer = 0.01f;
        memset(&boom_cap, 0, sizeof(boom_cap));
        memset(&drop_cap, 0, sizeof(drop_cap));
        const MobObserver blast = {clear_los, NULL, capture_drop, NULL,
                                   NULL, NULL, capture_boom, NULL};
        const int damage =
            mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1,
                        &flat_terrain, &blast);
        CHECK(mobs_at(&pool, 0) == NULL);          /* the body is gone */
        CHECK(boom_cap.called == 1);
        CHECK(boom_cap.radius > 0.0f);
        CHECK(fabsf(boom_cap.x - 1.5f) < 0.001f);
        CHECK(drop_cap.called == 1);               /* sulphur where it stood */
        CHECK(drop_cap.kind == MOB_KIND_CREEPER);
        CHECK(damage > 0);                          /* the blast hurts */
        CHECK(damage <= 12);
        /* No observer: the detonation still works, it just tears nothing. */
        make_mob(&pool.mobs[1], MOB_KIND_CREEPER, 1.5f, 1.0f, 0.5f, 20.0f);
        pool.mobs[1].ai_state = MOB_AI_ATTACK;
        pool.mobs[1].state_timer = 0.01f;
        CHECK(mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1,
                          &flat_terrain, NULL) > 0);
        CHECK(mobs_at(&pool, 1) == NULL);
    }

    /* --- A spider climbs the wall it just walked into ------------------- */
    {
        /* The player stands on the far side of the wall: a walking mob gets
           around it by detouring, a spider goes over it. */
        MobPool pool;
        mobs_init(&pool, 31u);
        make_mob(&pool.mobs[0], MOB_KIND_SPIDER, 4.0f, 1.0f, 0.5f, 16.0f);
        const MobObserver clear = {clear_los, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
        /* Phase 1: pressed against the wall, it goes up rather than giving up. */
        for (int step = 0; step < 20 * 3; ++step) {
            (void)mobs_update(&pool, 0.05f, 10.0f, 1.0f, 0.5f, 1,
                              &wall_terrain, &clear);
        }
        const Mob *climbing = mobs_at(&pool, 0);
        CHECK(climbing != NULL);
        CHECK(climbing->y > 1.5f);
        /* And it never tunnelled into the wall while going up. */
        CHECK(climbing->x + climbing->width * 0.5f <= 5.0f + 0.001f);
        /* Phase 2: it reaches the top and walks over onto the far side. */
        for (int step = 0; step < 20 * 6; ++step) {
            (void)mobs_update(&pool, 0.05f, 10.0f, 1.0f, 0.5f, 1,
                              &wall_terrain, &clear);
        }
        const Mob *over = mobs_at(&pool, 0);
        CHECK(over != NULL);
        CHECK(over->x > 5.0f);
    }

    /* --- A spider leaps at prey it cannot yet reach ---------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 4242u);
        make_mob(&pool.mobs[0], MOB_KIND_SPIDER, 3.0f, 1.0f, 0.0f, 16.0f);
        pool.mobs[0].ai_state = MOB_AI_CHASE;
        pool.mobs[0].target_visible = 1;
        pool.mobs[0].yaw = 1.5707963f;
        (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1, &flat_terrain,
                          NULL);
        const Mob *leaper = mobs_at(&pool, 0);
        CHECK(leaper != NULL);
        CHECK(leaper->vy > 0.0f);   /* airborne, not walking */
        CHECK(leaper->jump_cooldown > 0.0f);
        const float cooldown = leaper->jump_cooldown;
        (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1, &flat_terrain,
                          NULL);
        CHECK(mobs_at(&pool, 0)->jump_cooldown < cooldown);
    }

    (void)printf("all mobs checks passed\n");
    return 0;
}
