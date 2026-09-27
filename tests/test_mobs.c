/* Host check for the mob simulation module. Mirrors the CHECK(condition) style
 * of the other host suites: one printed summary, non-zero exit on failure. */

#include "mobs.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* Tiny world: flat floor with its surface at y = 8 inside a 64x64 arena,
   a solid wall plane at x = -1 so wandering turns around, air above. */
static int g_light;

static int t_solid(void *ctx, int x, int y, int z) {
    (void)ctx;
    if (x < 0 || x >= 64 || z < 0 || z >= 64) return 1;
    if (x == 0 && y >= 8 && y <= 9) return 1;   /* fence post column */
    return y < 8;
}

static int t_free(void *ctx, int x, int y, int z) {
    return !t_solid(ctx, x, y, z);
}

static int t_light(void *ctx, int x, int y, int z) {
    (void)ctx; (void)x; (void)y; (void)z;
    return g_light;
}

static int t_ground(void *ctx, float x, float z, float from_y) {
    (void)ctx; (void)from_y;
    if (x < 0.0f || x >= 64.0f || z < 0.0f || z >= 64.0f) return -1000000;
    return 8;
}

static int g_player_hits;
static int t_damage(void *ctx, int amount) {
    (void)ctx;
    ++g_player_hits;
    return amount;
}

static int g_deaths;
static uint8_t g_death_type;
static void t_death(void *ctx, uint8_t type, float x, float y, float z) {
    (void)ctx; (void)x; (void)y; (void)z;
    ++g_deaths;
    g_death_type = type;
}

static MobContext arena(float px, float py, float pz) {
    MobContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.solid_at = t_solid;
    ctx.free_at = t_free;
    ctx.light_at = t_light;
    ctx.ground_y = t_ground;
    ctx.player_x = px;
    ctx.player_y = py;
    ctx.player_z = pz;
    ctx.damage_player = t_damage;
    ctx.on_death = t_death;
    return ctx;
}

static void force_spawn(MobPool *pool, uint8_t type, float x, float y,
                        float z) {
    for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
        Mob *m = &pool->mobs[i];
        if (m->flags & MOB_FLAG_ALIVE) continue;
        memset(m, 0, sizeof(*m));
        m->x = x; m->y = y; m->z = z;
        m->type = type;
        m->health = type == MOB_PIG ? 10.0f : 20.0f;
        m->flags = MOB_FLAG_ALIVE;
        if (type >= MOB_HOSTILE_FIRST) m->flags |= MOB_FLAG_HOSTILE;
        return;
    }
}


int main(void) {
    MobContext day = arena(32.0f, 8.0f, 32.0f);

    /* --- Determinism: same seed, same updates, identical bytes ------------ */
    {
        g_light = 15;
        MobPool a, b;
        mobs_init(&a);
        mobs_init(&b);
        CHECK(mobs_alive_count(&a, MOB_NONE) == 0);
        mobs_try_spawn(&a, &day, 0x51ed2701u, 0, 20);
        mobs_try_spawn(&b, &day, 0x51ed2701u, 0, 20);
        CHECK(memcmp(&a, &b, sizeof(a)) == 0);
        for (int step = 0; step < 240; ++step) {
            mobs_update(&a, &day, 1.0f / 60.0f);
            mobs_update(&b, &day, 1.0f / 60.0f);
        }
        CHECK(memcmp(&a, &b, sizeof(a)) == 0);
        CHECK(mobs_alive_count(&a, MOB_NONE) > 0);
    }

    /* --- Pool bound: heavy spawning never overflows ----------------------- */
    {
        g_light = 15;
        MobPool pool;
        mobs_init(&pool);
        for (int round = 0; round < 8; ++round)
            mobs_try_spawn(&pool, &day, 0xabcd1234u, 0, 60);
        CHECK(mobs_alive_count(&pool, MOB_NONE) <= MOB_POOL_LIMIT);
    }

    /* --- A spawn lands in a free supported cell --------------------------- */
    {
        g_light = 15;
        MobPool pool;
        mobs_init(&pool);
        mobs_try_spawn(&pool, &day, 0x12345678u, 0, 40);
        int placed = 0;
        for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
            const Mob *m = &pool.mobs[i];
            if ((m->flags & MOB_FLAG_ALIVE) == 0u) continue;
            const int bx = (int)m->x;
            const int bz = (int)m->z;
            CHECK(t_free(NULL, bx, (int)m->y, bz));
            CHECK(t_free(NULL, bx, (int)m->y + 1, bz));
            CHECK(t_ground(NULL, m->x, m->z, 0.0f) == (int)m->y);
            ++placed;
        }
        CHECK(placed > 0);
    }

    /* --- A hostile damages the player, takes damage, and dies once -------- */
    {
        MobPool pool;
        mobs_init(&pool);
        g_player_hits = 0;
        g_deaths = 0;
        /* A zombie next to the player: pursuit costs nearly nothing to reach
           contact, then the per-mob cooldown does the rest. */
        force_spawn(&pool, MOB_ZOMBIE, 33.0f, 8.0f, 32.0f);
        for (int step = 0; step < 360 && g_player_hits == 0; ++step)
            mobs_update(&pool, &day, 1.0f / 60.0f);
        CHECK(g_player_hits >= 1);
        /* Reach is a query: the caller asks who is in front of the player and
           decides whether to land it. */
        const int slot = mobs_nearest_within(&pool, &day, 4.0f);
        CHECK(slot >= 0);
        CHECK(pool.mobs[slot].type == MOB_ZOMBIE);
        /* Five wooden-sword swings finish a 20-health zombie. */
        CHECK(mobs_damage_slot(&pool, &day, slot, 4) == 1);
        CHECK(pool.mobs[slot].hurt_timer > 0.0f);
        CHECK(g_deaths == 0);
        CHECK(mobs_alive_count(&pool, MOB_ZOMBIE) == 1);
        for (int k = 0; k < 4; ++k)
            CHECK(mobs_damage_slot(&pool, &day, slot, 4) == 1);
        CHECK(g_deaths == 1);
        CHECK(g_death_type == MOB_ZOMBIE);
        CHECK(mobs_alive_count(&pool, MOB_ZOMBIE) == 0);
        /* Striking the carcass is not a hit, and the corpse is no longer a
           reach answer either: the two views agree about who is alive. */
        CHECK(mobs_damage_slot(&pool, &day, slot, 4) == 0);
        CHECK(mobs_nearest_within(&pool, &day, 4.0f) < 0);
        /* Out of reach, out of the pool's answers, and no damage to give. */
        force_spawn(&pool, MOB_PIG, 40.0f, 8.0f, 32.0f);
        CHECK(mobs_nearest_within(&pool, &day, 1.0f) < 0);
        CHECK(mobs_nearest_within(&pool, &day, 12.0f) >= 0);
        CHECK(mobs_damage_slot(&pool, &day, 0, 0) == 0);
        CHECK(mobs_damage_slot(&pool, &day, -1, 4) == 0);
        CHECK(mobs_damage_slot(&pool, &day, MOB_POOL_LIMIT, 4) == 0);
    }

    /* --- Passive mobs never touch the player ------------------------------ */
    {
        MobPool pool;
        mobs_init(&pool);
        g_player_hits = 0;
        force_spawn(&pool, MOB_PIG, 33.0f, 8.0f, 32.0f);
        force_spawn(&pool, MOB_CHICKEN, 31.0f, 8.0f, 31.0f);
        for (int step = 0; step < 600; ++step)
            mobs_update(&pool, &day, 1.0f / 60.0f);
        CHECK(g_player_hits == 0);
        CHECK(mobs_alive_count(&pool, MOB_PIG) +
              mobs_alive_count(&pool, MOB_CHICKEN) == 2);
    }

    /* --- NULL contexts and zero dt are safe -------------------------------- */
    {
        MobPool pool;
        mobs_init(&pool);
        mobs_update(&pool, NULL, 1.0f / 60.0f);
        mobs_update(&pool, &day, 0.0f);
        mobs_update(NULL, &day, 1.0f / 60.0f);
        mobs_try_spawn(&pool, NULL, 1u, 0, 4);
        mobs_try_spawn(NULL, &day, 1u, 0, 4);
        CHECK(mobs_nearest_within(&pool, NULL, 4.0f) < 0);
        CHECK(mobs_nearest_within(NULL, &day, 4.0f) < 0);
        CHECK(mobs_nearest_within(&pool, &day, 0.0f) < 0);
        CHECK(mobs_damage_slot(&pool, NULL, 0, 4) == 0);
        CHECK(mobs_damage_slot(NULL, &day, 0, 4) == 0);
        CHECK(mobs_alive_count(NULL, MOB_NONE) == 0);
    }

    /* --- Light rules gate who spawns where --------------------------------- */
    {
        /* Bright day: only passives make it out. */
        g_light = 15;
        MobPool day_pool;
        mobs_init(&day_pool);
        mobs_try_spawn(&day_pool, &day, 0x2468ace0u, 0, 120);
        int passive = 0, hostile = 0;
        for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
            const Mob *m = &day_pool.mobs[i];
            if ((m->flags & MOB_FLAG_ALIVE) == 0u) continue;
            if (m->flags & MOB_FLAG_HOSTILE) ++hostile;
            else ++passive;
        }
        CHECK(passive > 0 && hostile == 0);

        /* Pitch dark at noon: only hostiles. */
        g_light = 0;
        MobPool dark_pool;
        mobs_init(&dark_pool);
        mobs_try_spawn(&dark_pool, &day, 0x2468ace0u, 0, 120);
        passive = 0;
        hostile = 0;
        for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
            const Mob *m = &dark_pool.mobs[i];
            if ((m->flags & MOB_FLAG_ALIVE) == 0u) continue;
            if (m->flags & MOB_FLAG_HOSTILE) ++hostile;
            else ++passive;
        }
        CHECK(hostile > 0 && passive == 0);

        /* Bright night: the dark rule is relaxed, so both appear. */
        g_light = 15;
        MobPool night_pool;
        mobs_init(&night_pool);
        mobs_try_spawn(&night_pool, &day, 0x2468ace0u, 1, 240);
        passive = 0;
        hostile = 0;
        for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
            const Mob *m = &night_pool.mobs[i];
            if ((m->flags & MOB_FLAG_ALIVE) == 0u) continue;
            if (m->flags & MOB_FLAG_HOSTILE) ++hostile;
            else ++passive;
        }
        CHECK(passive > 0 && hostile > 0);
    }

    (void)printf("all mob simulation checks passed\n");
    return 0;
}