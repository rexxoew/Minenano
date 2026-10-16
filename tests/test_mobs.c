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

/* Pocket maze: a U of 4-tall walls opening west. A chase from inside to a
   target east of the back wall must leave through the mouth and around an
   end; the greedy probes alone slide in the pocket. */
static int pocket_world(void *ctx, int x, int y, int z) {
    (void)ctx;
    if (y <= 0) return 1;
    if (y < 1 || y > 4) return 0;
    if (x == 5 && z >= -2 && z <= 2) return 1;
    if (z == -2 && x >= 3 && x <= 5) return 1;
    if (z == 2 && x >= 3 && x <= 5) return 1;
    return 0;
}

/* Visibility against the pocket walls: anything crossing a wall cell. */
static int pocket_los(void *ctx, float x0, float y0, float z0, float x1,
                      float y1, float z1) {
    (void)ctx;
    const float dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    const float dist =
        sqrtf(dx * dx + dy * dy + dz * dz);
    const int steps = (int)(dist / 0.2f) + 1;
    for (int i = 1; i < steps; ++i) {
        const float t = (float)i / (float)steps;
        const float px = x0 + dx * t, py = y0 + dy * t, pz = z0 + dz * t;
        const int cx = (int)floorf(px), cy = (int)floorf(py),
                  cz = (int)floorf(pz);
        if (pocket_world(NULL, cx, cy, cz)) return 0;
    }
    return 1;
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
static const MobTerrain flat_terrain = {flat_world, NULL, NULL, NULL,
                                         NULL, NULL, NULL, NULL, NULL, NULL};

/* Light/biome-gated variants: a settable lamp byte and biome id over the
   same flat world. NULL callbacks (flat_terrain above) keep the legacy
   blind behavior exactly. */
static int stub_lamp = -1;
static int stub_biome = -1;

static int stub_light(void *ctx, int x, int y, int z) {
    (void)ctx;
    (void)x;
    (void)y;
    (void)z;
    return stub_lamp;
}

static int stub_biome_fn(void *ctx, int x, int z) {
    (void)ctx;
    (void)x;
    (void)z;
    return stub_biome;
}

static const MobTerrain gated_terrain = {flat_world, NULL,  NULL, NULL,
                                         stub_light, NULL, stub_biome_fn,
                                         NULL, NULL, NULL};
static const MobTerrain wall_terrain = {wall_world, NULL, NULL, NULL,
                                         NULL, NULL, NULL, NULL, NULL, NULL};
static const MobTerrain pocket_terrain = {pocket_world, NULL, NULL, NULL,
                                          NULL, NULL, NULL, NULL, NULL, NULL};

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

/* Ghast fireballs announce exactly like shots, through the appended
   observer slot (older positional initializers leave it NULL). */
static struct {
    int called;
    float x, y, z, tx, ty, tz;
} fire_cap;

static void capture_fireball(void *ctx, float x, float y, float z, float tx,
                             float ty, float tz) {
    (void)ctx;
    fire_cap.called = 1;
    fire_cap.x = x;
    fire_cap.y = y;
    fire_cap.z = z;
    fire_cap.tx = tx;
    fire_cap.ty = ty;
    fire_cap.tz = tz;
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

/* A creeper's fuse lighting: announced once at the chase-to-attack
   transition, so the game can hiss before the blast. */
static struct {
    int count;
    float x, y, z;
} fuse_cap;

static void capture_fuse(void *ctx, float x, float y, float z) {
    (void)ctx;
    fuse_cap.count += 1;
    fuse_cap.x = x;
    fuse_cap.y = y;
    fuse_cap.z = z;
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
                    /* Era ring: nothing inside 24, nothing past 128. */
                    CHECK(dist >= 24.0f - 0.01f);
                    CHECK(dist <= 128.0f + 0.01f);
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
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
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
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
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
        /* Melee weight: the survivor staggers back along the blow (away
           from the player at the origin, so +z grows) and hops. */
        CHECK(hurt->z > 2.0f);
        CHECK(hurt->z < 2.0f + 0.5f);
        CHECK(hurt->vy > 0.0f);

        memset(&drop_cap, 0, sizeof(drop_cap));
        const MobObserver loot = {NULL, NULL, capture_drop, NULL,
                                  NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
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

    /* --- A killing blow on a big slime splits it ------------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 31337u);
        make_mob(&pool.mobs[0], MOB_KIND_SLIME_BIG, 3.0f, 1.0f, 0.0f, 16.0f);
        memset(&drop_cap, 0, sizeof(drop_cap));
        const MobObserver loot = {NULL, NULL, capture_drop, NULL,
                                  NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
        CHECK(mobs_damage_at(&pool, 3.0f, 1.0f, 0.0f, 1.0f, 100, &loot) ==
              100);
        /* The big one is gone (its slot is already recycled by the split). */
        CHECK(count_kind(&pool, MOB_KIND_SLIME_BIG) == 0);
        CHECK(drop_cap.called == 1);
        CHECK(drop_cap.kind == MOB_KIND_SLIME_BIG);
        /* Two to four small ones stand where the big one died. */
        int smalls = 0;
        for (int i = 0; i < MOB_LIMIT; ++i) {
            const Mob *mob = mobs_at(&pool, i);
            if (mob && mob->kind == MOB_KIND_SLIME_SMALL) ++smalls;
        }
        CHECK(smalls >= 2 && smalls <= 4);
    }

    /* --- Spiders are neutral in daylight, hunters in the dark ------------ */
    {
        MobPool pool;
        mobs_init(&pool, 77u);
        make_mob(&pool.mobs[0], MOB_KIND_SPIDER, 8.0f, 1.0f, 0.0f, 16.0f);
        /* Open skylight: a whole day of idling never chases. */
        stub_lamp = 0xF0;
        for (int step = 0; step < 20 * 10; ++step)
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 0,
                              &gated_terrain, NULL);
        CHECK(mobs_at(&pool, 0)->ai_state != MOB_AI_CHASE);
        CHECK(mobs_at(&pool, 0)->ai_state != MOB_AI_ATTACK);
        /* Dark: the same spider acquires. */
        stub_lamp = 0x00;
        int chased = 0;
        for (int step = 0; step < 20 * 10; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 0,
                              &gated_terrain, NULL);
            const Mob *spider = mobs_at(&pool, 0);
            if (!spider) break;
            if (spider->ai_state == MOB_AI_CHASE ||
                spider->ai_state == MOB_AI_ATTACK) {
                chased = 1;
                break;
            }
        }
        CHECK(chased);
        stub_lamp = -1;
    }

    /* --- A pig kill reports pork loot at the body ------------------------ */
    {
        MobPool pool;
        mobs_init(&pool, 77u);
        make_mob(&pool.mobs[0], MOB_KIND_PIG, 4.0f, 1.0f, 4.0f, 10.0f);
        memset(&drop_cap, 0, sizeof(drop_cap));
        const MobObserver loot = {NULL, NULL, capture_drop, NULL,
                                  NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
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
                                   NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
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
                                   NULL, NULL, capture_boom, NULL,
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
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

    /* --- A creeper hisses once when its fuse lights --------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 909u);
        make_mob(&pool.mobs[0], MOB_KIND_CREEPER, 1.5f, 1.0f, 0.5f, 20.0f);
        memset(&fuse_cap, 0, sizeof(fuse_cap));
        const MobObserver watch = {clear_los, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, capture_fuse, NULL,
                                   NULL, NULL, NULL, NULL};
        for (int step = 0; step < 10; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1,
                              &flat_terrain, &watch);
        }
        /* The chase reached attack range, lit the fuse exactly once near
           the body's midpoint, and stayed lit (no refire while burning).
           The body walks while it burns, so the report is pinned to the
           lighting point, not to the final pose. */
        const Mob *lit = mobs_at(&pool, 0);
        CHECK(lit != NULL);
        CHECK(lit->ai_state == MOB_AI_ATTACK);
        CHECK(fuse_cap.count == 1);
        CHECK(fabsf(fuse_cap.x - 1.5f) < 0.3f);
        CHECK(fabsf(fuse_cap.y - 1.5f) < 0.1f);
        CHECK(fabsf(fuse_cap.z - 0.5f) < 0.3f);
        /* Without the appended slot the sim is identical, just silent. */
        make_mob(&pool.mobs[1], MOB_KIND_CREEPER, 1.5f, 1.0f, 0.5f, 20.0f);
        const MobObserver silent = {clear_los, NULL, NULL, NULL,
                                    NULL, NULL, NULL, NULL,
                                    NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
        for (int step = 0; step < 10; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1,
                              &flat_terrain, &silent);
        }
        const Mob *quiet = mobs_at(&pool, 1);
        CHECK(quiet != NULL);
        CHECK(quiet->ai_state == MOB_AI_ATTACK);
    }

    /* --- A spider climbs the wall it just walked into ------------------- */
    {
        /* The player stands on the far side of the wall: a walking mob gets
           around it by detouring, a spider goes over it. */
        MobPool pool;
        mobs_init(&pool, 31u);
        make_mob(&pool.mobs[0], MOB_KIND_SPIDER, 4.0f, 1.0f, 0.5f, 16.0f);
        const MobObserver clear = {clear_los, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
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

    /* --- A long fall hurts like the player's own ------------------------- */
    {
        /* A 2-block hop: under the 3-block grace, lands whole. */
        MobPool pool;
        mobs_init(&pool, 77u);
        make_mob(&pool.mobs[0], MOB_KIND_PIG, 0.5f, 3.0f, 0.5f, 10.0f);
        pool.mobs[0].on_ground = 0;
        pool.mobs[0].vy = 0.0f;
        for (int step = 0; step < 20 * 4; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 0,
                              &flat_terrain, NULL);
        }
        const Mob *hopper = mobs_at(&pool, 0);
        CHECK(hopper != NULL);
        CHECK(hopper->on_ground == 1);
        CHECK(hopper->health == 10.0f);
        CHECK(hopper->fall_peak == 0.0f);
    }
    {
        /* A 9.5-block drop: 6 points past the grace, and the peak resets.
           Half a block past the integer so float dust cannot flip the
           truncation either way. */
        MobPool pool;
        mobs_init(&pool, 78u);
        make_mob(&pool.mobs[0], MOB_KIND_PIG, 0.5f, 10.5f, 0.5f, 10.0f);
        pool.mobs[0].on_ground = 0;
        pool.mobs[0].vy = 0.0f;
        for (int step = 0; step < 20 * 6; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 0,
                              &flat_terrain, NULL);
        }
        const Mob *faller = mobs_at(&pool, 0);
        CHECK(faller != NULL);
        CHECK(faller->on_ground == 1);
        CHECK(faller->health == 4.0f);
        CHECK(faller->fall_peak == 0.0f);
    }
    {
        /* A lethal drop kills through the observer like any other hit. */
        MobPool pool;
        mobs_init(&pool, 79u);
        make_mob(&pool.mobs[0], MOB_KIND_PIG, 0.5f, 30.0f, 0.5f, 10.0f);
        pool.mobs[0].on_ground = 0;
        pool.mobs[0].vy = 0.0f;
        drop_cap.called = 0;
        const MobObserver dropper = {clear_los, NULL, capture_drop, NULL,
                                     NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
        for (int step = 0; step < 20 * 10; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 0,
                              &flat_terrain, &dropper);
            if (mobs_at(&pool, 0) == NULL) break;
        }
        CHECK(mobs_at(&pool, 0) == NULL);
        CHECK(drop_cap.called == 1);
        CHECK(drop_cap.kind == MOB_KIND_PIG);
    }

    /* --- Spawn obeys light: hostiles need the dark --------------------- */
    {
        /* Lamplight everywhere: a night of spawner ticks raises herds but
           never a hostile — the roster reads the candidate's own lamp, not
           the sky clock. */
        MobPool pool;
        mobs_init(&pool, 501u);
        stub_lamp = 15;
        stub_biome = -1;
        for (int step = 0; step < 40 * 60; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 1,
                              &gated_terrain, NULL);
        }
        CHECK(count_kind(&pool, MOB_KIND_ZOMBIE) == 0);
        CHECK(count_kind(&pool, MOB_KIND_SKELETON) == 0);
        CHECK(count_kind(&pool, MOB_KIND_CREEPER) == 0);
        CHECK(count_kind(&pool, MOB_KIND_SPIDER) == 0);
        CHECK(count_kind(&pool, MOB_KIND_GHAST) == 0);
    }
    {
        /* Pitch dark: the same night fills with hostiles. */
        MobPool pool;
        mobs_init(&pool, 502u);
        stub_lamp = 0;
        stub_biome = -1;
        int hostiles = 0;
        for (int step = 0; step < 40 * 60 && !hostiles; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 1,
                              &gated_terrain, NULL);
            for (int i = 0; i < MOB_LIMIT; ++i) {
                const Mob *mob = mobs_at(&pool, i);
                if (mob && (mob->kind == MOB_KIND_ZOMBIE ||
                            mob->kind == MOB_KIND_SKELETON ||
                            mob->kind == MOB_KIND_CREEPER ||
                            mob->kind == MOB_KIND_SPIDER)) {
                    hostiles = 1;
                    break;
                }
            }
        }
        CHECK(hostiles);
    }
    {
        /* Farm animals want lamplight: no herd animal at light 0 by day
           (darkness breeds hostiles instead now), herds at 15. */
        MobPool dark;
        mobs_init(&dark, 503u);
        stub_lamp = 0;
        stub_biome = -1;
        for (int step = 0; step < 40 * 60; ++step) {
            (void)mobs_update(&dark, 0.05f, 0.5f, 1.0f, 0.5f, 0,
                              &gated_terrain, NULL);
        }
        CHECK(count_kind(&dark, MOB_KIND_PIG) == 0);
        CHECK(count_kind(&dark, MOB_KIND_SHEEP) == 0);
        CHECK(count_kind(&dark, MOB_KIND_COW) == 0);
        CHECK(count_kind(&dark, MOB_KIND_CHICKEN) == 0);
        MobPool lit;
        mobs_init(&lit, 504u);
        stub_lamp = 15;
        stub_biome = -1;
        int herd = 0;
        for (int step = 0; step < 40 * 60 && !herd; ++step) {
            (void)mobs_update(&lit, 0.05f, 0.5f, 1.0f, 0.5f, 0,
                              &gated_terrain, NULL);
            herd = mobs_count(&lit) > 0;
        }
        CHECK(herd);
    }

    /* --- Spawn obeys pasture: no herds on desert rock ------------------ */
    {
        MobPool pool;
        mobs_init(&pool, 505u);
        stub_lamp = 15;
        stub_biome = 2; /* BIOME_DESERT, numeric to keep worldgen.h out */
        for (int step = 0; step < 40 * 60; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 0,
                              &gated_terrain, NULL);
        }
        CHECK(mobs_count(&pool) == 0);
        stub_biome = 0; /* BIOME_PLAINS */
        int herd = 0;
        for (int step = 0; step < 40 * 60 && !herd; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 0,
                              &gated_terrain, NULL);
            herd = mobs_count(&pool) > 0;
        }
        CHECK(herd);
    }

        /* --- Open sun burns hostiles; shade and torchlight do not ----------- */
    {
        /* Full skylight (0xF0): a zombie loses health within two seconds. */
        MobPool pool;
        mobs_init(&pool, 506u);
        make_mob(&pool.mobs[0], MOB_KIND_ZOMBIE, 0.5f, 1.0f, 0.5f, 20.0f);
        stub_lamp = 0xF0;
        stub_biome = -1;
        for (int step = 0; step < 20 * 3; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 20.5f, 1,
                              &gated_terrain, NULL);
        }
        const Mob *burned = mobs_at(&pool, 0);
        CHECK(burned != NULL);
        CHECK(burned->health < 20.0f);
    }
    {
        /* Torchlight only (0x0E): the same zombie is untouched. */
        MobPool pool;
        mobs_init(&pool, 507u);
        make_mob(&pool.mobs[0], MOB_KIND_ZOMBIE, 0.5f, 1.0f, 0.5f, 20.0f);
        stub_lamp = 0x0E;
        stub_biome = -1;
        for (int step = 0; step < 20 * 3; ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 20.5f, 1,
                              &gated_terrain, NULL);
        }
        const Mob *shaded = mobs_at(&pool, 0);
        CHECK(shaded != NULL);
        CHECK(shaded->health == 20.0f);
    }

        /* --- A blind chase routes around the pocket -------------------------- */
    {
        /* Zombie inside the U (mouth faces west), player east of the back
           wall: direct sight is blocked for the whole pocket, the greedy
           probes alone slide in it, and the graph path must engage (path
           waypoints laid) and carry the body out and around to the east
           side — without ever entering a wall cell. */
        MobPool pool;
        mobs_init(&pool, 601u);
        make_mob(&pool.mobs[0], MOB_KIND_ZOMBIE, 4.0f, 1.0f, 0.5f, 20.0f);
        const MobObserver pocket_obs = {pocket_los, NULL, NULL, NULL,
                                        NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
        /* Acquire first with a clear line (player at the mouth), then move
           the player behind the back wall: the chase goes blind with a
           live target. */
        (void)mobs_update(&pool, 0.05f, 2.0f, 1.0f, 0.5f, 1,
                          &pocket_terrain, &pocket_obs);
        CHECK(mobs_at(&pool, 0)->ai_state == MOB_AI_CHASE);
        int engaged = 0;
        int crossed = 0;
        for (int step = 0; step < 20 * 60; ++step) {
            (void)mobs_update(&pool, 0.05f, 8.5f, 1.0f, 0.5f, 1,
                              &pocket_terrain, &pocket_obs);
            const Mob *zombie = mobs_at(&pool, 0);
            CHECK(zombie != NULL);
            if (zombie->path_n > 0) engaged = 1;
            /* Half-width 0.3: the box must stay clear of every wall cell. */
            const float hw = zombie->width * 0.5f;
            CHECK(!pocket_world(NULL, (int)floorf(zombie->x - hw),
                                (int)floorf(zombie->y + 0.1f),
                                (int)floorf(zombie->z)));
            CHECK(!pocket_world(NULL, (int)floorf(zombie->x + hw),
                                (int)floorf(zombie->y + 0.1f),
                                (int)floorf(zombie->z)));
            if (zombie->x > 5.5f) {
                crossed = 1;
                break;
            }
        }
        CHECK(engaged);
        CHECK(crossed);
    }

    /* --- Nether roster: pigmen walk, ghasts haunt ---------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 701u);
        pool.nether = 1;
        int pigmen = 0, ghasts = 0;
        for (int step = 0; step < 40 * 240 && (!pigmen || !ghasts); ++step) {
            (void)mobs_update(&pool, 0.05f, 0.5f, 1.0f, 0.5f, 1,
                              &flat_terrain, NULL);
            for (int i = 0; i < MOB_LIMIT; ++i) {
                const Mob *mob = mobs_at(&pool, i);
                if (!mob) continue;
                CHECK(mob->kind == MOB_KIND_ZOMBIE_PIGMAN ||
                      mob->kind == MOB_KIND_GHAST);
                if (mob->kind == MOB_KIND_ZOMBIE_PIGMAN) pigmen = 1;
                if (mob->kind == MOB_KIND_GHAST) ghasts = 1;
            }
        }
        CHECK(pigmen);
        CHECK(ghasts);
    }

    /* --- A struck pigman turns the pack -------------------------------- */
    {
        MobPool pool;
        mobs_init(&pool, 702u);
        make_mob(&pool.mobs[0], MOB_KIND_ZOMBIE_PIGMAN, 0.0f, 1.0f, 0.0f,
                 20.0f);
        make_mob(&pool.mobs[1], MOB_KIND_ZOMBIE_PIGMAN, 10.0f, 1.0f, 0.0f,
                 20.0f);
        make_mob(&pool.mobs[2], MOB_KIND_PIG, 5.0f, 1.0f, 0.0f, 10.0f);
        CHECK(mobs_player_attack(&pool, 0.0f, 1.0f, -2.0f, 0.0f, 3.5f, 5,
                                 NULL) == 5);
        CHECK(pool.mobs[0].angry == 1);
        CHECK(pool.mobs[0].ai_state == MOB_AI_CHASE);
        CHECK(pool.mobs[1].angry == 1);
        CHECK(pool.mobs[1].ai_state == MOB_AI_CHASE);
        /* The pig is nobody's business. */
        CHECK(pool.mobs[2].angry == 0);
        CHECK(pool.mobs[2].ai_state != MOB_AI_CHASE);
    }

    /* --- A ghast flies level and announces its fireball ------------------ */
    {
        MobPool pool;
        mobs_init(&pool, 703u);
        make_mob(&pool.mobs[0], MOB_KIND_GHAST, 0.0f, 20.0f, 0.0f, 10.0f);
        pool.mobs[0].on_ground = 0;
        const MobObserver watch = {clear_los, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL,
                                   capture_fireball, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
        memset(&fire_cap, 0, sizeof(fire_cap));
        for (int step = 0; step < 20 * 10; ++step) {
            (void)mobs_update(&pool, 0.05f, 8.0f, 20.0f, 0.0f, 1,
                              &flat_terrain, &watch);
        }
        const Mob *ghast = mobs_at(&pool, 0);
        CHECK(ghast != NULL);
        /* Still aloft after ten seconds: no gravity on a flyer. */
        CHECK(ghast->y > 15.0f);
        CHECK(ghast->on_ground == 0);
        CHECK(fire_cap.called == 1);
    }

    (void)printf("all mobs checks passed\n");
    return 0;
}
