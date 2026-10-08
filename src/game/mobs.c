#include "mobs.h"

#include <math.h>
#include <string.h>

/* --- Tuning constants (Beta-flavoured, original values) ------------------- */
#define MOB_GRAVITY 20.0f
#define MOB_FALL_SPEED 40.0f
#define MOB_PASSIVE_SPEED 1.2f
#define MOB_ZOMBIE_SPEED 2.2f
#define MOB_WANDER_MIN 2.0f
#define MOB_WANDER_MAX 5.0f
#define MOB_CHASE_RANGE 16.0f
#define MOB_CHASE_DROP_RANGE 20.0f
#define MOB_ATTACK_RANGE 1.2f
#define MOB_ATTACK_VERTICAL 2.0f
#define MOB_ATTACK_COOLDOWN 1.0f
#define MOB_ATTACK_BEAT 0.35f
#define MOB_HURT_TIME 0.4f
#define MOB_EYE_FACTOR 0.85f
#define MOB_EPSILON 0.0005f
#define MOB_MAX_DT 0.1f

#define MOB_SPAWN_INTERVAL 4.0f
#define MOB_SPAWN_TRIES 8
#define MOB_SPAWN_MIN_DIST 5.0f
#define MOB_SPAWN_MAX_DIST 24.0f
#define MOB_SPAWN_SCAN_UP 2
#define MOB_SPAWN_SCAN_DOWN 8
#define MOB_DESPAWN_DIST 48.0f

#define MOB_PIG_HEALTH 10.0f
#define MOB_SHEEP_HEALTH 8.0f
#define MOB_ZOMBIE_HEALTH 20.0f

#define MOB_PI 3.14159265358979323846f
#define MOB_FORWARD_DOT 0.3f

/* --- Deterministic RNG (xorshift32 keyed by the pool) --------------------- */

static uint32_t mob_rng_next(MobPool *pool) {
    uint32_t x = pool->rng;
    if (x == 0u) x = 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    pool->rng = x;
    return x;
}

static float mob_rng_unit(MobPool *pool) {
    return (float)(mob_rng_next(pool) >> 8) * (1.0f / 16777216.0f);
}

/* --- Terrain queries ------------------------------------------------------ */

/* 1 = solid (can be stood on). 2 = unloaded, never treated as ground. */
static int mob_cell_is_solid(const MobTerrain *t, int x, int y, int z) {
    return t && t->solid && t->solid(t->solid_ctx, x, y, z) == 1;
}

/* Solid or unloaded both stop a body: mobs never walk into a chunk that
   is not there. A missing terrain answers "blocked" so a broken caller
   cannot walk a body off the world. */
static int mob_cell_blocks(const MobTerrain *t, int x, int y, int z) {
    return !t || !t->solid || t->solid(t->solid_ctx, x, y, z) != 0;
}

/* --- Body volume ---------------------------------------------------------- */

/* Cell-grid clearance: every cell the box [cx-hw, cx+hw] x [feet, feet+h]
   touches must be passable. The epsilon keeps a body resting exactly on a
   cell boundary from reading the cell above as occupied. This is the
   fallback for worlds with no partial shapes (the unit tests); the game
   supplies the exact box test below instead. */
static int mob_cell_box_free(const MobTerrain *t, float cx, float feet,
                             float cz, float hw, float h) {
    const int x0 = (int)floorf(cx - hw);
    const int x1 = (int)floorf(cx + hw - MOB_EPSILON);
    const int z0 = (int)floorf(cz - hw);
    const int z1 = (int)floorf(cz + hw - MOB_EPSILON);
    const int y0 = (int)floorf(feet);
    const int y1 = (int)floorf(feet + h - MOB_EPSILON);
    for (int bx = x0; bx <= x1; ++bx)
        for (int bz = z0; bz <= z1; ++bz)
            for (int by = y0; by <= y1; ++by)
                if (mob_cell_blocks(t, bx, by, bz)) return 0;
    return 1;
}

/* 1 when the body box at (cx, feet, cz) is stopped by terrain. The world's
   exact test wins when it has one (partial shapes block only the volume they
   occupy); otherwise the cell grid answers for the whole box. */
static int mob_box_blocked(const MobTerrain *t, float cx, float feet,
                           float cz, float hw, float h) {
    if (t && t->box_free)
        return !t->box_free(t->box_ctx, cx - hw, feet, cz - hw, cx + hw,
                            feet + h, cz + hw);
    return !mob_cell_box_free(t, cx, feet, cz, hw, h);
}

/* --- Spawning ------------------------------------------------------------- */

static Mob *mob_free_slot(MobPool *pool) {
    for (int i = 0; i < MOB_LIMIT; ++i) {
        if (!pool->mobs[i].alive) return &pool->mobs[i];
    }
    return NULL;
}

/* Body volume and health per kind. Shared by setup and the spawner, so the
   box a spawn is tested against is the box the body then collides with. */
static int mob_volume(uint8_t kind, float *width, float *height,
                      float *health) {
    switch (kind) {
        case MOB_KIND_PIG:
            *width = MOB_PIG_WIDTH;
            *height = MOB_PIG_HEIGHT;
            *health = MOB_PIG_HEALTH;
            return 1;
        case MOB_KIND_SHEEP:
            *width = MOB_SHEEP_WIDTH;
            *height = MOB_SHEEP_HEIGHT;
            *health = MOB_SHEEP_HEALTH;
            return 1;
        case MOB_KIND_ZOMBIE:
            *width = MOB_ZOMBIE_WIDTH;
            *height = MOB_ZOMBIE_HEIGHT;
            *health = MOB_ZOMBIE_HEALTH;
            return 1;
        default:
            return 0;
    }
}

void mob_setup(Mob *mob, uint8_t kind, float x, float y, float z) {
    if (!mob) return;
    memset(mob, 0, sizeof(*mob));
    mob->x = x;
    mob->y = y;
    mob->z = z;
    mob->kind = kind;
    mob->alive = 1;
    mob->on_ground = 1;
    mob->ai_state = MOB_AI_IDLE;
    mob->state_timer = MOB_WANDER_MIN;
    mob->target_visible = 1;
    if (!mob_volume(kind, &mob->width, &mob->height, &mob->health)) {
        mob->alive = 0;
        return;
    }
    /* A placed body is settled by the next gravity step; a partial surface
       under it is honoured there (the exact box test), not here. */
}

static void mob_spawn_attempt(MobPool *pool, float px, float py, float pz,
                              int is_night, const MobTerrain *terrain) {
    Mob *mob = mob_free_slot(pool);
    if (!mob) return;

    const int base_y = (int)floorf(py);
    for (int attempt = 0; attempt < MOB_SPAWN_TRIES; ++attempt) {
        const float angle = mob_rng_unit(pool) * (2.0f * MOB_PI);
        const float dist =
            MOB_SPAWN_MIN_DIST +
            mob_rng_unit(pool) * (MOB_SPAWN_MAX_DIST - MOB_SPAWN_MIN_DIST);
        const float sx = px + sinf(angle) * dist;
        const float sz = pz + cosf(angle) * dist;
        const int bx = (int)floorf(sx);
        const int bz = (int)floorf(sz);

        uint8_t kind = MOB_KIND_PIG;
        if (is_night) {
            kind = MOB_KIND_ZOMBIE;
        } else if (mob_rng_unit(pool) < 0.5f) {
            kind = MOB_KIND_PIG;
        } else {
            kind = MOB_KIND_SHEEP;
        }
        float width = 0.0f, height = 0.0f, health = 0.0f;
        if (!mob_volume(kind, &width, &height, &health)) return;

        /* Search a short column around the player for a surface: ground below
           must exist and be solid, and the body the spawn is about to place
           must actually fit there. The cell checks are the cheap reject; the
           box check is what notices a low ceiling or a body too tall for the
           pocket, which the cell grid alone cannot see. */
        for (int dy = MOB_SPAWN_SCAN_UP; dy >= -MOB_SPAWN_SCAN_DOWN; --dy) {
            const int by = base_y + dy;
            if (!mob_cell_is_solid(terrain, bx, by - 1, bz)) continue;
            if (mob_cell_blocks(terrain, bx, by, bz)) continue;
            if (mob_cell_blocks(terrain, bx, by + 1, bz)) continue;
            if (mob_box_blocked(terrain, sx, (float)by, sz, width * 0.5f,
                                height))
                continue;

            mob_setup(mob, kind, sx, (float)by, sz);
            mob->yaw = mob_rng_unit(pool) * (2.0f * MOB_PI);
            mob->state_timer =
                MOB_WANDER_MIN +
                mob_rng_unit(pool) * (MOB_WANDER_MAX - MOB_WANDER_MIN);
            if (kind == MOB_KIND_ZOMBIE)
                mob->attack_cooldown = MOB_ATTACK_COOLDOWN;
            return;
        }
    }
}

void mob_spawner_update(MobSpawner *spawner, MobPool *pool, float dt,
                        float px, float py, float pz, int is_night,
                        const MobTerrain *terrain) {
    if (!spawner || !pool || !terrain || !terrain->solid) return;
    if (!(dt > 0.0f)) return;
    spawner->timer += dt;
    if (spawner->timer < MOB_SPAWN_INTERVAL) return;
    spawner->timer -= MOB_SPAWN_INTERVAL;
    if (mobs_count(pool) < MOB_LIMIT)
        mob_spawn_attempt(pool, px, py, pz, is_night, terrain);
}

/* --- Movement ------------------------------------------------------------- */

/* Lifts tried, lowest first, when a horizontal axis is blocked: 0.125 clears
   a snow layer, 0.5 a bottom slab, 1.0 a full block. The lowest lift that
   clears the destination is the step, so a slab is climbed by half a block
   instead of a whole one. */
static const float MOB_STEP_LIFTS[] = {0.125f, 0.25f, 0.5f, 0.75f, 1.0f};
#define MOB_STEP_LIFT_COUNT 5

/* Moves the whole body box along one axis. Returns 1 when the body moved.
   The clamped frame step (<= 0.22 blocks at zombie speed) stays below the
   narrowest body half-width, so one box test per frame cannot tunnel. */
static int mob_try_axis(Mob *mob, const MobTerrain *terrain, float nx,
                        float nz) {
    const float hw = mob->width * 0.5f;
    if (mob_box_blocked(terrain, nx, mob->y, nz, hw, mob->height)) return 0;
    mob->x = nx;
    mob->z = nz;
    return 1;
}

/* Blocked on an axis while grounded: step onto the obstacle when a lift
   clears the destination. Returns 1 when the body moved. */
static int mob_try_step_up(Mob *mob, const MobTerrain *terrain, float nx,
                           float nz) {
    if (!mob->on_ground) return 0;
    const float hw = mob->width * 0.5f;
    for (int i = 0; i < MOB_STEP_LIFT_COUNT; ++i) {
        const float lift = MOB_STEP_LIFTS[i];
        if (mob_box_blocked(terrain, nx, mob->y + lift, nz, hw, mob->height))
            continue;
        mob->y += lift;
        mob->x = nx;
        mob->z = nz;
        return 1;
    }
    return 0;
}

/* Horizontal advance resolved per axis, the same way the player's own
   movement resolves it: X first, then Z, each attempted on its own, so a
   body blocked diagonally against a wall slides along the free axis instead
   of stopping dead. Each axis may step up once per frame, which keeps a
   diagonal walk from climbing two blocks in one step. Returns 1 when the
   body moved at all (a slide counts). */
static int mob_move_horizontal(Mob *mob, const MobTerrain *terrain, float dx,
                               float dz) {
    int moved = 0;
    int stepped = 0;
    if (dx != 0.0f) {
        const float nx = mob->x + dx;
        if (mob_try_axis(mob, terrain, nx, mob->z)) {
            moved = 1;
        } else if (!stepped && mob_try_step_up(mob, terrain, nx, mob->z)) {
            moved = 1;
            stepped = 1;
        }
    }
    if (dz != 0.0f) {
        const float nz = mob->z + dz;
        if (mob_try_axis(mob, terrain, mob->x, nz)) {
            moved = 1;
        } else if (!stepped && mob_try_step_up(mob, terrain, mob->x, nz)) {
            moved = 1;
        }
    }
    return moved;
}

/* Highest feet position in [blocked, free] that clears the terrain, by
   bisection. Used when a fall is stopped: the cell-top snap the cell grid
   used landed a body on top of a slab's cell instead of on the slab. Twelve
   steps of a <= 2-block fall bracket the surface to ~0.0005 blocks, and the
   loop only runs on the stopping frame — a body already resting keeps its
   feet and is settled by the shallow-contact rule below. */
static float mob_landing_feet(const MobTerrain *terrain, const Mob *mob,
                              float free, float blocked) {
    const float hw = mob->width * 0.5f;
    float lo = blocked;
    float hi = free;
    for (int i = 0; i < 12; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (mob_box_blocked(terrain, mob->x, mid, mob->z, hw, mob->height))
            lo = mid;
        else
            hi = mid;
    }
    return hi;
}

static void mob_apply_gravity(Mob *mob, float dt, const MobTerrain *terrain) {
    mob->vy -= MOB_GRAVITY * dt;
    if (mob->vy < -MOB_FALL_SPEED) mob->vy = -MOB_FALL_SPEED;
    const float hw = mob->width * 0.5f;
    if (mob->vy <= 0.0f) {
        const float feet = mob->y + mob->vy * dt;
        if (!mob_box_blocked(terrain, mob->x, feet, mob->z, hw, mob->height)) {
            mob->y = feet;
        } else {
            /* Settle onto the surface: a long step down bisects to it, a
               shallow contact (the ground the body already stands on) keeps
               the current feet, so standing still costs no extra tests. */
            if (mob->y - feet > 0.1f)
                mob->y = mob_landing_feet(terrain, mob, mob->y, feet);
            mob->vy = 0.0f;
        }
    } else if (!mob_box_blocked(terrain, mob->x, mob->y + mob->vy * dt,
                                mob->z, hw, mob->height)) {
        mob->y += mob->vy * dt;
    } else {
        mob->vy = 0.0f;
    }
    /* Grounded means supported: a body with passable space under its feet
       is falling, even right after walking off a ledge. */
    mob->on_ground =
        mob_box_blocked(terrain, mob->x, mob->y - 0.05f, mob->z, hw,
                        mob->height);
}

/* --- Visibility ----------------------------------------------------------- */

static int mob_can_see(const Mob *mob, float px, float py, float pz,
                       const MobObserver *obs) {
    if (!obs || !obs->los) return 1;
    const float eye = mob->y + mob->height * MOB_EYE_FACTOR;
    return obs->los(obs->los_ctx, mob->x, eye, mob->z, px, py, pz) != 0;
}

/* --- Per-mob simulation --------------------------------------------------- */

static int mob_acquire(const Mob *mob, float px, float pz) {
    if (mob->kind != MOB_KIND_ZOMBIE) return 0;
    const float pdx = px - mob->x;
    const float pdz = pz - mob->z;
    return pdx * pdx + pdz * pdz <= MOB_CHASE_RANGE * MOB_CHASE_RANGE;
}

static int mob_update_one(MobPool *pool, Mob *mob, float dt, float px,
                          float py, float pz, int is_night,
                          const MobTerrain *terrain,
                          const MobObserver *obs) {
    if (mob->attack_cooldown > 0.0f) mob->attack_cooldown -= dt;
    if (mob->state_timer > 0.0f) mob->state_timer -= dt;

    const float pdx = px - mob->x;
    const float pdz = pz - mob->z;
    const float player_h2 = pdx * pdx + pdz * pdz;
    const int too_far =
        player_h2 > MOB_CHASE_DROP_RANGE * MOB_CHASE_DROP_RANGE;

    switch (mob->ai_state) {
        case MOB_AI_HURT:
            /* Flinch in place, then fall back to wandering; a zombie with a
               visible target re-acquires below. */
            if (mob->state_timer <= 0.0f) {
                mob->ai_state = MOB_AI_WANDER;
                mob->state_timer = MOB_WANDER_MIN;
            }
            break;
        case MOB_AI_ATTACK:
            /* The strike beat: stand still, then chase again. */
            if (mob->state_timer <= 0.0f) mob->ai_state = MOB_AI_CHASE;
            break;
        case MOB_AI_CHASE: {
            if (too_far || mob->kind != MOB_KIND_ZOMBIE) {
                mob->ai_state = MOB_AI_WANDER;
                mob->state_timer = MOB_WANDER_MIN;
                break;
            }
            mob->target_visible = (uint8_t)mob_can_see(mob, px, py, pz, obs);
            if (!mob->target_visible) {
                /* Lost sight behind a wall: wander, do not path through it. */
                mob->ai_state = MOB_AI_WANDER;
                mob->state_timer = MOB_WANDER_MIN;
                break;
            }
            mob->yaw = atan2f(pdx, pdz);
            break;
        }
        case MOB_AI_IDLE: {
            /* Stand still until the timer runs out; a zombie that acquires
               still wakes straight into the chase. */
            if (mob_acquire(mob, px, pz) &&
                mob_can_see(mob, px, py, pz, obs)) {
                mob->ai_state = MOB_AI_CHASE;
                mob->target_visible = 1;
                mob->yaw = atan2f(pdx, pdz);
                break;
            }
            if (mob->state_timer <= 0.0f) {
                if (mob_rng_unit(pool) < 0.5f) {
                    mob->state_timer = MOB_WANDER_MIN;
                } else {
                    mob->ai_state = MOB_AI_WANDER;
                    mob->yaw = mob_rng_unit(pool) * (2.0f * MOB_PI);
                    mob->state_timer =
                        MOB_WANDER_MIN +
                        mob_rng_unit(pool) * (MOB_WANDER_MAX - MOB_WANDER_MIN);
                }
            }
            break;
        }
        case MOB_AI_WANDER: {
            if (mob_acquire(mob, px, pz) &&
                mob_can_see(mob, px, py, pz, obs)) {
                mob->ai_state = MOB_AI_CHASE;
                mob->target_visible = 1;
                mob->yaw = atan2f(pdx, pdz);
                break;
            }
            if (mob->state_timer <= 0.0f) {
                /* Pause between walks: alternate idle and wander headings. */
                if (mob_rng_unit(pool) < 0.5f) {
                    mob->ai_state = MOB_AI_IDLE;
                    mob->state_timer = MOB_WANDER_MIN;
                } else {
                    mob->yaw = mob_rng_unit(pool) * (2.0f * MOB_PI);
                    mob->state_timer =
                        MOB_WANDER_MIN +
                        mob_rng_unit(pool) * (MOB_WANDER_MAX - MOB_WANDER_MIN);
                }
            }
            break;
        }
        default: {
            mob->ai_state = MOB_AI_IDLE;
            mob->state_timer = MOB_WANDER_MIN;
            break;
        }
    }

    /* Only the walking states travel; HURT flinches and ATTACK plants. */
    if (mob->ai_state == MOB_AI_WANDER || mob->ai_state == MOB_AI_CHASE) {
        const float speed = (mob->kind == MOB_KIND_ZOMBIE) ? MOB_ZOMBIE_SPEED
                                                           : MOB_PASSIVE_SPEED;
        const float dx = sinf(mob->yaw) * speed * dt;
        const float dz = cosf(mob->yaw) * speed * dt;
        if (!mob_move_horizontal(mob, terrain, dx, dz)) {
            /* Nothing moved on either axis: pick a new heading next step. A
               body that only slid was not blocked and keeps its heading. */
            if (mob->ai_state == MOB_AI_WANDER) mob->state_timer = 0.0f;
        }
    }

    mob_apply_gravity(mob, dt, terrain);

    const float dx = mob->x - px;
    const float dy = mob->y - py;
    const float dz = mob->z - pz;
    const float dist2 = dx * dx + dy * dy + dz * dz;

    /* Day despawns zombies; every kind despawns far from the player. */
    if (mob->kind == MOB_KIND_ZOMBIE && !is_night) {
        mob->alive = 0;
        return 0;
    }
    if (dist2 > MOB_DESPAWN_DIST * MOB_DESPAWN_DIST) {
        mob->alive = 0;
        return 0;
    }

    if (mob->kind == MOB_KIND_ZOMBIE &&
        mob->ai_state == MOB_AI_CHASE) {
        const float h2 = dx * dx + dz * dz;
        if (h2 <= MOB_ATTACK_RANGE * MOB_ATTACK_RANGE &&
            dy > -MOB_ATTACK_VERTICAL && dy < MOB_ATTACK_VERTICAL &&
            mob->attack_cooldown <= 0.0f) {
            mob->attack_cooldown = MOB_ATTACK_COOLDOWN;
            mob->ai_state = MOB_AI_ATTACK;
            mob->state_timer = MOB_ATTACK_BEAT;
            return 1;
        }
    }
    return 0;
}

/* --- Public API ----------------------------------------------------------- */

void mobs_init(MobPool *pool, uint32_t seed) {
    if (!pool) return;
    memset(pool, 0, sizeof(*pool));
    pool->rng = seed ? seed : 0x9e3779b9u;
}

int mobs_update(MobPool *pool, float dt, float px, float py, float pz,
                int is_night, const MobTerrain *terrain,
                const MobObserver *obs) {
    if (!pool || !terrain || !terrain->solid) return 0;
    if (!(dt > 0.0f)) return 0;
    if (dt > MOB_MAX_DT) dt = MOB_MAX_DT;

    int damage = 0;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        Mob *mob = &pool->mobs[i];
        if (!mob->alive) continue;
        damage += mob_update_one(pool, mob, dt, px, py, pz, is_night, terrain,
                                 obs);
    }

    mob_spawner_update(&pool->spawner, pool, dt, px, py, pz, is_night,
                       terrain);
    return damage;
}

int mobs_player_attack(MobPool *pool, float px, float py, float pz, float yaw,
                       float reach, int damage, const MobObserver *obs) {
    if (!pool || damage <= 0 || !(reach > 0.0f)) return 0;

    const float fx = sinf(yaw);
    const float fz = cosf(yaw);
    Mob *best = NULL;
    float best_d2 = 0.0f;

    for (int i = 0; i < MOB_LIMIT; ++i) {
        Mob *mob = &pool->mobs[i];
        if (!mob->alive) continue;

        const float dx = mob->x - px;
        const float dy = mob->y - py;
        const float dz = mob->z - pz;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > reach * reach) continue;

        const float h = sqrtf(dx * dx + dz * dz);
        const float dot = (h > 0.0001f) ? (dx * fx + dz * fz) / h : 1.0f;
        if (dot <= MOB_FORWARD_DOT) continue;

        if (!best || d2 < best_d2) {
            best = mob;
            best_d2 = d2;
        }
    }

    if (!best) return 0;
    best->health -= (float)damage;
    if (best->health <= 0.0f) {
        best->health = 0.0f;
        best->alive = 0;
        /* A kill becomes loot through the observer; the module never names
           the item vocabulary itself. */
        if (obs && obs->drop)
            obs->drop(obs->drop_ctx, best->kind, best->x, best->y + 0.5f,
                      best->z);
    } else {
        best->ai_state = MOB_AI_HURT;
        best->state_timer = MOB_HURT_TIME;
    }
    return damage;
}

int mobs_count(const MobPool *pool) {
    if (!pool) return 0;
    int count = 0;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        if (pool->mobs[i].alive) ++count;
    }
    return count;
}

const Mob *mobs_at(const MobPool *pool, int index) {
    if (!pool || index < 0 || index >= MOB_LIMIT) return NULL;
    if (!pool->mobs[index].alive) return NULL;
    return &pool->mobs[index];
}
