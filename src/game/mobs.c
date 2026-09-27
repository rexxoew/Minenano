#include "mobs.h"

#include <math.h>
#include <string.h>

/* Body: a mob occupies two cells standing on its feet position. The collision
   test samples the centre of the column (a 0.6-wide body inside 1.0 blocks), so
   a mob can brush a corner; the container it cannot leave is the world itself. */
#define MOB_GRAVITY 13.0f
#define MOB_TERMINAL_VY -20.0f
#define MOB_LIFETIME 300.0f
#define MOB_AGGRO_RANGE 16.0f
#define MOB_ATTACK_COOLDOWN 1.0f
#define MOB_CONTACT_RANGE 1.2f

typedef struct {
    uint16_t health;
    uint8_t hostile;
    float speed;
    float reach;
} MobStats;

/* Indexed by mob type. health 0 marks the unused slot. */
static const MobStats mob_stats[MOB_TYPE_COUNT] = {
    { 0, 0, 0.0f, 0.0f },
    { 10, 0, 0.90f, 0.0f },  /* MOB_PIG */
    { 10, 0, 0.90f, 0.0f },  /* MOB_COW */
    {  8, 0, 0.90f, 0.0f },  /* MOB_SHEEP */
    {  4, 0, 1.10f, 0.0f },  /* MOB_CHICKEN */
    { 20, 1, 1.10f, MOB_CONTACT_RANGE },  /* MOB_ZOMBIE */
    { 20, 1, 1.10f, MOB_CONTACT_RANGE },  /* MOB_SKELETON */
    { 20, 1, 1.10f, MOB_CONTACT_RANGE },  /* MOB_CREEPER */
    { 16, 1, 1.40f, MOB_CONTACT_RANGE }   /* MOB_SPIDER */
};

/* A deterministic integer mix. Every random decision below comes from this, so
   the same seed and the same update sequence always give the same mobs. */
static uint32_t mix32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static uint32_t hash3(uint32_t a, uint32_t b, uint32_t c) {
    return mix32(mix32(a ^ 0x9e3779b9u) ^ mix32(b + 0x85ebca6bu) ^ mix32(c));
}

/* Floor that behaves for the small negative coordinates a spawn ring can
   produce before it is rejected, unlike C's truncation toward zero. */
static int mob_floor(float v) {
    const int truncated = (int)v;
    return v < (float)truncated ? truncated - 1 : truncated;
}

static int cell_solid(const MobContext *ctx, int x, int y, int z) {
    return ctx && ctx->solid_at ? ctx->solid_at(ctx->ctx, x, y, z) : 0;
}

static int cell_free(const MobContext *ctx, int x, int y, int z) {
    if (ctx && ctx->free_at) return ctx->free_at(ctx->ctx, x, y, z);
    return !cell_solid(ctx, x, y, z);
}

static int cell_light(const MobContext *ctx, int x, int y, int z) {
    return ctx && ctx->light_at ? ctx->light_at(ctx->ctx, x, y, z) : 15;
}

/* Surface a mob can stand on at (x,z). The default is a large negative number
   so an unknown world refuses every spawn instead of putting a mob in mid-air. */
static int column_ground(const MobContext *ctx, float x, float z, float from_y) {
    return ctx && ctx->ground_y ? ctx->ground_y(ctx->ctx, x, z, from_y) : -1000000;
}

/* 1 when a mob standing with its feet at `y` in column (x,z) has room for its
   two-cell body. */
static int body_fits(const MobContext *ctx, float x, float y, float z) {
    const int by = mob_floor(y);
    return cell_free(ctx, mob_floor(x), by, mob_floor(z)) &&
           cell_free(ctx, mob_floor(x), by + 1, mob_floor(z));
}

static void mob_turn_toward(Mob *m, float tx, float tz) {
    const float dx = tx - m->x;
    const float dz = tz - m->z;
    if (dx != 0.0f || dz != 0.0f) m->yaw = atan2f(dx, dz);
}

/* Moves one step of `dx/dz`, climbing a single block when that is what the
   ground in front does. Returns 1 when the mob actually moved. */
static int mob_move(Mob *m, const MobContext *ctx, float dx, float dz) {
    if (dx == 0.0f && dz == 0.0f) return 1;
    const float nx = m->x + dx;
    const float nz = m->z + dz;
    if (body_fits(ctx, nx, m->y, nz)) {
        m->x = nx;
        m->z = nz;
        return 1;
    }
    /* One-block step-up: only when the destination floor is exactly one block
       higher, so a wall the mob cannot climb still blocks it. */
    if ((m->flags & MOB_FLAG_GROUNDED) != 0u) {
        const int here = mob_floor(m->y);
        const int there = column_ground(ctx, nx, nz, m->y + 1.0f);
        if (there == here + 1 && body_fits(ctx, nx, (float)there, nz)) {
            m->y = (float)there;
            m->x = nx;
            m->z = nz;
            return 1;
        }
    }
    return 0;
}

/* Gravity plus ground contact, using the world's own surface height. */
static void mob_physics(Mob *m, const MobContext *ctx, float dt) {
    m->vy -= MOB_GRAVITY * dt;
    if (m->vy < MOB_TERMINAL_VY) m->vy = MOB_TERMINAL_VY;
    float ny = m->y + m->vy * dt;
    const float ground = (float)column_ground(ctx, m->x, m->z, m->y + 1.0f);
    if (m->vy <= 0.0f && ny <= ground) {
        ny = ground;
        m->vy = 0.0f;
        m->flags = (uint8_t)(m->flags | MOB_FLAG_GROUNDED);
    } else {
        m->flags = (uint8_t)(m->flags & ~MOB_FLAG_GROUNDED);
    }
    m->y = ny;
}

/* Hostiles pursue and hit on a cooldown; passives wander and stand still
   most of the time. Both are pure functions of the mob's own state, so a
   deterministic test can replay them exactly. */
static void mob_ai(Mob *m, const MobContext *ctx, const MobStats *stats,
                   float dt, uint32_t slot) {
    if (stats->hostile) {
        const float dx = ctx->player_x - m->x;
        const float dz = ctx->player_z - m->z;
        const float dist = sqrtf(dx * dx + dz * dz);
        if (m->ai_timer > 0.0f) m->ai_timer -= dt;
        if (dist >= MOB_AGGRO_RANGE) return;
        mob_turn_toward(m, ctx->player_x, ctx->player_z);
        if (dist <= stats->reach) {
            if (m->ai_timer <= 0.0f) {
                if (ctx->damage_player) (void)ctx->damage_player(ctx->ctx, 1);
                m->ai_timer = MOB_ATTACK_COOLDOWN;
            }
            return;
        }
        const float inv = 1.0f / (dist > 0.0001f ? dist : 0.0001f);
        const float step = stats->speed * dt;
        if (!mob_move(m, ctx, dx * inv * step, dz * inv * step)) return;
        m->anim += step * 2.0f;
        return;
    }

    m->wander_timer -= dt;
    if (m->wander_timer <= 0.0f) {
        /* Age bits stand in for a tick counter: the age already advances with
           dt, so the decision stays deterministic without global state. */
        const uint32_t h = hash3(slot ^ (uint32_t)(m->type * 0x9e37u),
                                 (uint32_t)m->type,
                                 (uint32_t)(m->age * 8.0f));
        m->wander_timer = 0.8f + (float)(h & 15u) * 0.25f;
        if ((h & 3u) == 0u) {
            m->move_speed = 0.0f;   /* graze */
        } else {
            m->move_speed =
                stats->speed * (0.6f + (float)((h >> 4) & 1u) * 0.4f);
            m->yaw = (float)((h >> 5) & 1023u) * (6.2831853f / 1024.0f);
        }
    }
    if (m->move_speed > 0.0f) {
        const float step = m->move_speed * dt;
        const float dx = sinf(m->yaw) * step;
        const float dz = cosf(m->yaw) * step;
        if (mob_move(m, ctx, dx, dz)) {
            m->anim += step * 2.0f;
        } else {
            /* Something solid in front: turn a quarter turn and try again soon,
               instead of grinding into the wall until the next decision. */
            const int turn = (int)(slot ^ (uint32_t)(m->age * 4.0f)) & 1;
            m->yaw += turn ? 1.5707963f : -1.5707963f;
            m->wander_timer = 0.1f;
        }
    }
}

void mobs_init(MobPool *pool) {
    if (!pool) return;
    memset(pool, 0, sizeof(*pool));
}

void mobs_update(MobPool *pool, const MobContext *ctx, float dt) {
    if (!pool) return;
    if (dt < 0.0f) dt = 0.0f;
    for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
        Mob *m = &pool->mobs[i];
        if ((m->flags & MOB_FLAG_ALIVE) == 0u) continue;
        if (m->type == MOB_NONE || m->type >= MOB_TYPE_COUNT) {
            m->flags = 0;
            continue;
        }
        m->age += dt;
        if (dt > 0.0f && m->hurt_timer > 0.0f) {
            m->hurt_timer -= dt;
            if (m->hurt_timer < 0.0f) m->hurt_timer = 0.0f;
        }
        /* Despawn rules: a mob the world stopped supporting, or one that has
           simply been around long enough, leaves the pool instead of piling up. */
        if (m->age > MOB_LIFETIME || m->y < -8.0f) {
            m->flags = 0;
            continue;
        }
        if (ctx) {
            mob_ai(m, ctx, &mob_stats[m->type], dt, (uint32_t)i);
        }
        mob_physics(m, ctx, dt);
    }
}

void mobs_try_spawn(MobPool *pool, const MobContext *ctx, uint32_t seed,
                    int is_night, int attempts) {
    if (!pool || !ctx) return;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        const uint32_t key = pool->spawn_cursor++;
        const uint32_t h = hash3(seed, key, is_night ? 1u : 0u);
        int slot = -1;
        for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
            if ((pool->mobs[i].flags & MOB_FLAG_ALIVE) == 0u) {
                slot = i;
                break;
            }
        }
        if (slot < 0) return;   /* pool full: never overflows */

        const float angle = (float)(h & 1023u) * (6.2831853f / 1024.0f);
        const float radius = 10.0f + (float)((h >> 10) & 7u);
        const float x = ctx->player_x + cosf(angle) * radius;
        const float z = ctx->player_z + sinf(angle) * radius;
        const int bx = mob_floor(x);
        const int bz = mob_floor(z);
        const int gy = column_ground(ctx, x, z, ctx->player_y + 4.0f);
        /* `column_ground` returns a large negative number outside the world,
           so this single test rejects both "no floor here" and "off the map". */
        if (gy < 1) continue;
        if (!cell_free(ctx, bx, gy, bz) || !cell_free(ctx, bx, gy + 1, bz))
            continue;
        const int light = cell_light(ctx, bx, gy + 1, bz);
        /* Light decides which family this spot is allowed to produce: passives
           only in the open (>= 8), hostiles in the dark or at night. */
        const int want_hostile = (int)((h >> 16) & 1u);
        uint8_t type;
        if (want_hostile) {
            if (!is_night && light > 7) continue;
            type = (uint8_t)(MOB_HOSTILE_FIRST + ((h >> 18) & 3u));
        } else {
            if (light < 8) continue;
            type = (uint8_t)(MOB_PASSIVE_FIRST + ((h >> 18) & 3u));
        }
        if (type >= MOB_TYPE_COUNT) continue;

        Mob *m = &pool->mobs[slot];
        memset(m, 0, sizeof(*m));
        m->x = x;
        m->y = (float)gy;
        m->z = z;
        m->type = type;
        m->health = (float)mob_stats[type].health;
        m->yaw = atan2f(ctx->player_x - x, ctx->player_z - z);
        m->flags = (uint8_t)(MOB_FLAG_ALIVE | MOB_FLAG_GROUNDED |
                             (mob_stats[type].hostile ? MOB_FLAG_HOSTILE : 0u));
    }
}

int mobs_nearest_within(const MobPool *pool, const MobContext *ctx, float reach) {
    if (!pool || !ctx || reach <= 0.0f) return -1;
    float best = -1.0f;
    int best_slot = -1;
    for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
        const Mob *m = &pool->mobs[i];
        if ((m->flags & MOB_FLAG_ALIVE) == 0u) continue;
        const float dx = m->x - ctx->player_x;
        const float dz = m->z - ctx->player_z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d > reach) continue;
        /* Reaching sideways only: a swing must also connect vertically, so a
           mob three blocks below the player is not hit through the floor. */
        const float dy = m->y - ctx->player_y;
        if (dy < -2.5f || dy > 2.5f) continue;
        if (best < 0.0f || d < best) {
            best = d;
            best_slot = i;
        }
    }
    return best_slot;
}

int mobs_damage_slot(MobPool *pool, const MobContext *ctx, int slot,
                     int damage) {
    if (!pool || slot < 0 || slot >= MOB_POOL_LIMIT || damage <= 0) return 0;
    Mob *m = &pool->mobs[slot];
    if ((m->flags & MOB_FLAG_ALIVE) == 0u) return 0;
    m->health -= (float)damage;
    m->hurt_timer = 0.35f;
    if (m->health <= 0.0f) {
        /* Clearing ALIVE here is what makes on_death fire exactly once: a
           second swing on the same slot finds a corpse and returns 0. */
        if (ctx && ctx->on_death)
            ctx->on_death(ctx->ctx, m->type, m->x, m->y, m->z);
        m->flags = 0;
    }
    return 1;
}

int mobs_alive_count(const MobPool *pool, uint8_t type) {
    if (!pool) return 0;
    int count = 0;
    for (int i = 0; i < MOB_POOL_LIMIT; ++i) {
        if ((pool->mobs[i].flags & MOB_FLAG_ALIVE) == 0u) continue;
        if (type == MOB_NONE || pool->mobs[i].type == type) ++count;
    }
    return count;
}
