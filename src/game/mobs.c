#include "mobs.h"
#include "worldgen.h"

#include <math.h>
#include <string.h>

/* --- Tuning constants (Beta-flavoured, original values) ------------------- */
#define MOB_GRAVITY 20.0f
#define MOB_FALL_SPEED 40.0f
#define MOB_PASSIVE_SPEED 1.2f
#define MOB_FLEE_SPEED 2.5f
#define MOB_ZOMBIE_SPEED 2.2f
#define MOB_SKELETON_SPEED 2.0f
#define MOB_CREEPER_SPEED 1.8f
#define MOB_WANDER_MIN 2.0f
#define MOB_WANDER_MAX 5.0f
#define MOB_CHASE_RANGE 16.0f
#define MOB_CHASE_DROP_RANGE 20.0f
#define MOB_ATTACK_RANGE 1.2f
#define MOB_ATTACK_VERTICAL 2.0f
#define MOB_ATTACK_COOLDOWN 1.0f
#define MOB_ATTACK_BEAT 0.35f
#define MOB_HURT_TIME 0.4f
#define MOB_FLEE_TIME 4.0f
#define MOB_CREEPER_FUSE_RANGE 3.0f
#define MOB_CREEPER_FUSE_TIME 1.5f
/* A lit creeper that loses its target past this range — or sight of it for
   half a second — defuses back to the chase, the era's cancelled hiss. */
#define MOB_CREEPER_DEFUSE_RANGE 7.0f
#define MOB_CREEPER_BLIND_DEFUSE_TIME 0.5f
/* A lit creeper keeps walking its target down at half pace instead of
   planting like a turret. */
#define MOB_CREEPER_LIT_SPEED 0.9f
#define MOB_SKELETON_SHOOT_RANGE 12.0f
#define MOB_SKELETON_SHOOT_COOLDOWN 2.0f
#define MOB_SPIDER_SPEED 2.8f
#define MOB_GHAST_SPEED 1.6f
#define MOB_PIGMAN_SPEED 2.2f
/* Ghast fireball beat: range, cooldown and blast. */
#define MOB_GHAST_SHOOT_RANGE 24.0f
#define MOB_GHAST_SHOOT_COOLDOWN 3.0f
/* A spider that cannot walk forward and can see its prey climbs instead:
   the height it gains per second while pressed against a wall. */
#define MOB_SPIDER_CLIMB_SPEED 2.2f
/* Leaps at the player when this close and grounded. */
#define MOB_SPIDER_JUMP_RANGE 4.0f
#define MOB_SPIDER_JUMP_SPEED 7.0f
#define MOB_SPIDER_JUMP_COOLDOWN 1.6f
#define MOB_CREEPER_BLAST_RADIUS 2.5f
#define MOB_EYE_FACTOR 0.85f
#define MOB_EPSILON 0.0005f
#define MOB_MAX_DT 0.1f

#define MOB_SPAWN_INTERVAL 4.0f
/* Spawn ring (era values): nothing spawns inside 24 blocks of the player,
   nothing past 128 tries. Packs arrive together, up to four to a success. */
#define MOB_SPAWN_PACK_MAX 4
/* Same grace as the player's own falls (FALL_DAMAGE_THRESHOLD, game.h). */
#define MOB_FALL_DAMAGE_THRESHOLD 3.0f
/* Chicken glide speed (blocks/s) and the slime hop. */
#define MOB_CHICKEN_GLIDE 2.5f
#define MOB_SLIME_HOP_SMALL 5.5f
#define MOB_SLIME_HOP_BIG 6.5f
#define MOB_SLIME_CHASE_SPEED 2.6f
/* Hit feedback and the herd alarm. */
#define MOB_HURT_FLASH 0.4f
#define MOB_HERD_ALARM_RANGE 8.0f
#define MOB_HERD_ALARM_TIME 2.5f
/* Head look range and limits (radians). */
#define MOB_LOOK_RANGE 6.0f
#define MOB_HEAD_YAW_LIMIT 1.1f
#define MOB_GRAZE_PITCH 0.85f
#define MOB_VOICE_RANGE 24.0f
/* Spiders are neutral in daylight (skylight at or above this at their head)
   and only hunt the dark or a grudge. */
#define MOB_SPIDER_CALM_SKY 12
/* An angry pigman forgives after this many seconds without a chase. */
#define MOB_PIGMAN_FORGIVE_TIME 30.0f
/* Melee contact damage by kind (era table, hearts x2): zombie 3, spider 2,
   pigman 6, big slime 3; small slimes are harmless. */
#define MOB_ZOMBIE_TOUCH_DAMAGE 3
#define MOB_SPIDER_TOUCH_DAMAGE 2
#define MOB_PIGMAN_TOUCH_DAMAGE 6
#define MOB_SLIME_BIG_TOUCH_DAMAGE 3
/* Spawn light rules (era values): hostiles only at light 7 and under,
   farm animals only at 9 and up. */
#define MOB_SPAWN_DARK_MAX 7
#define MOB_SPAWN_LIT_MIN 9
/* Skylight at which the sun burns hostiles (caves stay safe: their skylight
   is low no matter the torches). */
#define MOB_SUNBURN_SKY 13
/* Ticks (at 20 Hz) per point of sunburn damage. */
#define MOB_SUNBURN_PERIOD 20

/* Pasture for herds: everything landlike. Ocean, desert, ice plains and
   high rock grow no herds. */
static int mob_pasture_biome(int biome) {
    switch (biome) {
    case BIOME_OCEAN:
    case BIOME_DESERT:
    case BIOME_ICE_PLAINS:
    case BIOME_MOUNTAINS:
        return 0;
    default:
        return 1;
    }
}

/* One landed hit (defined below the update loop that can now cause one by
   falling): subtract the health, kill or flinch, report a kill. */
static void mob_apply_hit(MobPool *pool, Mob *mob, int damage,
                          const MobObserver *obs);
#define MOB_SPAWN_TRIES 8
/* The era forbids spawns inside 24 blocks and past 128; the middle ring is
   the only ground a new body may take. */
#define MOB_SPAWN_MIN_DIST 24.0f
#define MOB_SPAWN_MAX_DIST 128.0f
#define MOB_SPAWN_SCAN_UP 2
#define MOB_SPAWN_SCAN_DOWN 8
/* Past 128 blocks a body is gone, the era's instant despawn. */
#define MOB_DESPAWN_DIST 128.0f

#define MOB_PIG_HEALTH 10.0f
#define MOB_SHEEP_HEALTH 8.0f
#define MOB_ZOMBIE_HEALTH 20.0f
#define MOB_CREEPER_HEALTH 20.0f
#define MOB_SKELETON_HEALTH 20.0f
#define MOB_COW_HEALTH 10.0f
#define MOB_CHICKEN_HEALTH 4.0f
#define MOB_SPIDER_HEALTH 16.0f
#define MOB_GHAST_HEALTH 10.0f
#define MOB_PIGMAN_HEALTH 20.0f
/* Slime bodies: big splits, small drops (0-2 slimeballs, game.c). */
#define MOB_SLIME_SMALL_HEALTH 8.0f
#define MOB_SLIME_BIG_HEALTH 16.0f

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

/* --- Temperament per kind ------------------------------------------------- */

/* What used to be one shared set of numbers for every body: the pace of a
   wander, how often a walk ends in a pause, how fast the body turns, how
   often it calls out, and whether it grazes or follows the player with its
   eyes. Chase speeds stay the era constants above. */
typedef struct {
    float walk;        /* wander pace, blocks/s */
    float run;         /* panic pace (passives), blocks/s */
    float wander_min;  /* one walk leg, seconds */
    float wander_max;
    float idle_odds;   /* chance a finished leg becomes a pause */
    float turn_rate;   /* rad/s the drawn body catches its heading */
    float call_min;    /* idle call spacing, seconds; 0 = silent kind */
    float call_max;
    uint8_t grazes;    /* lowers its head to the grass while idle */
    uint8_t looks;     /* turns its head toward a nearby player */
} MobTraits;

static const MobTraits MOB_TRAITS[MOB_KIND_COUNT] = {
    [MOB_KIND_PIG] = {1.0f, 2.4f, 2.0f, 6.0f, 0.55f, 7.0f, 8.0f, 20.0f, 1, 1},
    [MOB_KIND_SHEEP] = {0.9f, 2.3f, 2.0f, 5.0f, 0.60f, 6.0f, 10.0f, 24.0f, 1, 1},
    [MOB_KIND_ZOMBIE] = {0.8f, 2.5f, 3.0f, 7.0f, 0.40f, 5.0f, 6.0f, 16.0f, 0, 1},
    /* Creepers are silent until the fuse: that is the whole point of them. */
    [MOB_KIND_CREEPER] = {0.9f, 2.5f, 2.0f, 5.0f, 0.50f, 5.0f, 0.0f, 0.0f, 0, 1},
    [MOB_KIND_SKELETON] = {1.0f, 2.5f, 2.0f, 6.0f, 0.45f, 7.0f, 8.0f, 18.0f, 0, 1},
    [MOB_KIND_COW] = {0.8f, 2.2f, 3.0f, 7.0f, 0.65f, 5.0f, 10.0f, 26.0f, 1, 1},
    /* Chickens are twitchy: short legs, quick turns, frequent clucks. */
    [MOB_KIND_CHICKEN] = {1.1f, 2.6f, 1.0f, 3.0f, 0.45f, 10.0f, 5.0f, 14.0f, 0, 1},
    [MOB_KIND_SPIDER] = {1.3f, 2.5f, 2.0f, 5.0f, 0.40f, 9.0f, 7.0f, 16.0f, 0, 0},
    [MOB_KIND_GHAST] = {1.0f, 2.5f, 3.0f, 8.0f, 0.30f, 3.0f, 6.0f, 14.0f, 0, 0},
    [MOB_KIND_ZOMBIE_PIGMAN] = {1.0f, 2.5f, 2.0f, 6.0f, 0.50f, 6.0f, 8.0f, 20.0f, 0, 1},
    /* Slimes speak by landing (the squish), never by calling. */
    [MOB_KIND_SLIME_SMALL] = {1.6f, 2.5f, 1.0f, 3.0f, 0.40f, 8.0f, 0.0f, 0.0f, 0, 0},
    [MOB_KIND_SLIME_BIG] = {1.6f, 2.5f, 1.0f, 3.0f, 0.40f, 8.0f, 0.0f, 0.0f, 0, 0},
};

static const MobTraits *mob_traits(uint8_t kind) {
    static const MobTraits fallback = {MOB_PASSIVE_SPEED, MOB_FLEE_SPEED,
                                       MOB_WANDER_MIN,    MOB_WANDER_MAX,
                                       0.5f,              6.0f,
                                       0.0f,              0.0f,
                                       0,                 0};
    if (kind == MOB_KIND_NONE || kind >= MOB_KIND_COUNT) return &fallback;
    return &MOB_TRAITS[kind];
}

static int mob_is_slime(uint8_t kind) {
    return kind == MOB_KIND_SLIME_SMALL || kind == MOB_KIND_SLIME_BIG;
}

static int mob_is_animal(uint8_t kind) {
    return kind == MOB_KIND_PIG || kind == MOB_KIND_SHEEP ||
           kind == MOB_KIND_COW || kind == MOB_KIND_CHICKEN;
}

static float mob_wrap_angle(float a) {
    while (a > MOB_PI) a -= 2.0f * MOB_PI;
    while (a < -MOB_PI) a += 2.0f * MOB_PI;
    return a;
}

static float mob_approach(float value, float target, float step) {
    if (value < target) return value + step > target ? target : value + step;
    return value - step < target ? target : value - step;
}

/* Per-individual hash from the spawn spot: deterministic, no RNG state. */
static uint32_t mob_spot_hash(float x, float y, float z, uint8_t kind) {
    uint32_t h = (uint32_t)(int32_t)floorf(x * 4.0f) * 73856093u ^
                 (uint32_t)(int32_t)floorf(y * 4.0f) * 19349663u ^
                 (uint32_t)(int32_t)floorf(z * 4.0f) * 83492791u ^
                 (uint32_t)kind * 2654435761u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return h;
}

int mob_fleece(const Mob *mob) {
    if (!mob || mob->kind != MOB_KIND_SHEEP) return MOB_FLEECE_WHITE;
    /* Era odds out of 1000: white 818, the three greys/black 50 each,
       brown 30, pink 2. */
    const unsigned roll = ((unsigned)mob->variant * 1000u) / 256u;
    if (roll < 818u) return MOB_FLEECE_WHITE;
    if (roll < 868u) return MOB_FLEECE_LIGHT_GRAY;
    if (roll < 918u) return MOB_FLEECE_GRAY;
    if (roll < 968u) return MOB_FLEECE_BLACK;
    if (roll < 998u) return MOB_FLEECE_BROWN;
    return MOB_FLEECE_PINK;
}

static void mob_voice(const MobObserver *obs, const Mob *mob, uint8_t event) {
    if (obs && obs->voice)
        obs->voice(obs->voice_ctx, mob->kind, event, mob->x,
                   mob->y + mob->height * 0.5f, mob->z);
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

static int mob_is_hostile(uint8_t kind) {
    return kind == MOB_KIND_ZOMBIE || kind == MOB_KIND_SKELETON ||
           kind == MOB_KIND_CREEPER || kind == MOB_KIND_SPIDER ||
           kind == MOB_KIND_GHAST || kind == MOB_KIND_SLIME_SMALL ||
           kind == MOB_KIND_SLIME_BIG;
}

/* Burns in daylight: every hostile except the spider, which the era left
   sun-proof, and slimes, which ooze through noon. */
static int mob_burns_in_sun(uint8_t kind) {
    return mob_is_hostile(kind) && kind != MOB_KIND_SPIDER &&
           kind != MOB_KIND_SLIME_SMALL && kind != MOB_KIND_SLIME_BIG;
}

/* Despawns at sunrise: the burners. Spiders go neutral instead of dying
   (see the calm check in the chase), slimes never mind the sun. */
static int mob_despawns_by_day(uint8_t kind) {
    return mob_burns_in_sun(kind);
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
        case MOB_KIND_CREEPER:
            *width = MOB_CREEPER_WIDTH;
            *height = MOB_CREEPER_HEIGHT;
            *health = MOB_CREEPER_HEALTH;
            return 1;
        case MOB_KIND_SKELETON:
            *width = MOB_SKELETON_WIDTH;
            *height = MOB_SKELETON_HEIGHT;
            *health = MOB_SKELETON_HEALTH;
            return 1;
        case MOB_KIND_COW:
            *width = MOB_COW_WIDTH;
            *height = MOB_COW_HEIGHT;
            *health = MOB_COW_HEALTH;
            return 1;
        case MOB_KIND_CHICKEN:
            *width = MOB_CHICKEN_WIDTH;
            *height = MOB_CHICKEN_HEIGHT;
            *health = MOB_CHICKEN_HEALTH;
            return 1;
        case MOB_KIND_SPIDER:
            *width = MOB_SPIDER_WIDTH;
            *height = MOB_SPIDER_HEIGHT;
            *health = MOB_SPIDER_HEALTH;
            return 1;
        case MOB_KIND_GHAST:
            *width = MOB_GHAST_WIDTH;
            *height = MOB_GHAST_HEIGHT;
            *health = MOB_GHAST_HEALTH;
            return 1;
        case MOB_KIND_ZOMBIE_PIGMAN:
            *width = MOB_PIGMAN_WIDTH;
            *height = MOB_PIGMAN_HEIGHT;
            *health = MOB_PIGMAN_HEALTH;
            return 1;
        case MOB_KIND_SLIME_SMALL:
            *width = MOB_SLIME_SMALL_WIDTH;
            *height = MOB_SLIME_SMALL_HEIGHT;
            *health = MOB_SLIME_SMALL_HEALTH;
            return 1;
        case MOB_KIND_SLIME_BIG:
            *width = MOB_SLIME_BIG_WIDTH;
            *height = MOB_SLIME_BIG_HEIGHT;
            *health = MOB_SLIME_BIG_HEALTH;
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
    const uint32_t spot = mob_spot_hash(x, y, z, kind);
    mob->variant = (uint8_t)(spot & 0xffu);
    /* The first call comes a few seconds in, staggered per body so a herd
       never speaks in unison. */
    mob->voice_timer = 3.0f + (float)((spot >> 8) % 90u) * 0.1f;
    /* A placed body is settled by the next gravity step; a partial surface
       under it is honoured there (the exact box test), not here. */
}

/* Best light (sky vs block) at a cell, or -1 when unreadable. */
static int mob_best_light(const MobTerrain *terrain, int bx, int by, int bz) {
    if (!terrain || !terrain->light) return -1;
    const int lamp = terrain->light(terrain->light_ctx, bx, by, bz);
    if (lamp < 0) return -1;
    const int sky = (lamp >> 4) & 15;
    const int blk = lamp & 15;
    return sky > blk ? sky : blk;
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

        /* Find the ground first: the roster below needs the candidate's
           own light, and light is read at the surface, not mid-air.
           Unloaded columns fail here (no solid ground reads), so the far
           ring simply never lands outside the resident window. */
        int ground_y = -1000000;
        for (int dy = MOB_SPAWN_SCAN_UP; dy >= -MOB_SPAWN_SCAN_DOWN; --dy) {
            const int by = base_y + dy;
            if (!mob_cell_is_solid(terrain, bx, by - 1, bz)) continue;
            if (mob_cell_blocks(terrain, bx, by, bz)) continue;
            if (mob_cell_blocks(terrain, bx, by + 1, bz)) continue;
            ground_y = by;
            break;
        }
        if (ground_y == -1000000) continue;

        /* The roster comes from the candidate's own light, not the sky clock:
           a dark cave herds hostiles at noon and lamplight shelters at
           midnight. Dark (7 and under) breeds hostiles, lit (9 and up)
           breeds herds, the middle breeds nothing. Blind harnesses (NULL
           light) keep the legacy day/night roster exactly. */
        const int light = mob_best_light(terrain, bx, ground_y, bz);
        int want_hostile = is_night;
        if (light >= 0) {
            if (light <= MOB_SPAWN_DARK_MAX) want_hostile = 1;
            else if (light >= MOB_SPAWN_LIT_MIN) want_hostile = 0;
            else continue;
        }
        uint8_t kind = MOB_KIND_PIG;
        if (pool->nether) {
            /* Nether roster: pigmen walk the wastes, ghasts haunt the open
               caverns (the box fit below is what keeps a 4-wide body out of
               low pockets). No light or pasture gates down here: the dark
               is the point, and there is no pasture. */
            kind = mob_rng_unit(pool) < 0.70f ? MOB_KIND_ZOMBIE_PIGMAN
                                              : MOB_KIND_GHAST;
        } else if (want_hostile) {
            /* Swamp dark breeds slimes a quarter of the time; the rest is
               the night table. */
            const int biome = (terrain && terrain->biome)
                                  ? terrain->biome(terrain->biome_ctx, bx, bz)
                                  : -1;
            const float r = mob_rng_unit(pool);
            if (biome == BIOME_SWAMP && r < 0.25f) {
                kind = MOB_KIND_SLIME_BIG;
            } else if (r < 0.40f) {
                kind = MOB_KIND_ZOMBIE;
            } else if (r < 0.62f) {
                kind = MOB_KIND_SKELETON;
            } else if (r < 0.82f) {
                kind = MOB_KIND_CREEPER;
            } else {
                kind = MOB_KIND_SPIDER;
            }
        } else {
            const float r = mob_rng_unit(pool);
            if (r < 0.40f) {
                kind = MOB_KIND_PIG;
            } else if (r < 0.80f) {
                kind = MOB_KIND_SHEEP;
            } else if (r < 0.90f) {
                kind = MOB_KIND_COW;
            } else {
                kind = MOB_KIND_CHICKEN;
            }
        }
        if (pool->peaceful && mob_is_hostile(kind)) continue;
        float width = 0.0f, height = 0.0f, health = 0.0f;
        if (!mob_volume(kind, &width, &height, &health)) return;
        if (mob_box_blocked(terrain, sx, (float)ground_y, sz, width * 0.5f,
                            height))
            continue;
        /* Hostiles need the dark (era light 7 and under — torches protect),
           farm animals need lamplight or day (era 9 and up) on pasture (no
           herds in ocean, desert, ice or high rock). Unreadable (-1) never
           refuses: the legacy blind tests behave exactly as before. Slimes
           need only their swamp, chosen above. The Nether skips both gates. */
        if (!pool->nether && kind != MOB_KIND_SLIME_BIG &&
            kind != MOB_KIND_SLIME_SMALL) {
            const int best = mob_best_light(terrain, bx, ground_y, bz);
            if (best >= 0) {
                if (mob_is_hostile(kind)) {
                    if (best > MOB_SPAWN_DARK_MAX) continue;
                } else {
                    if (best < MOB_SPAWN_LIT_MIN) continue;
                }
            }
        }
        if (!pool->nether && !mob_is_hostile(kind) && terrain->biome) {
            const int biome =
                terrain->biome(terrain->biome_ctx, bx, bz);
            if (biome >= 0 && !mob_pasture_biome(biome)) continue;
        }

        /* The pack: the first body plus up to three herdmates around it, the
           era's group spawn. Each extra body refits the column on its own
           cell; a miss only skips that herdmate. */
        for (int member = 0; member < MOB_SPAWN_PACK_MAX; ++member) {
            Mob *slot = member == 0 ? mob : mob_free_slot(pool);
            if (!slot) break;
            float mx = sx, mz = sz;
            int my = ground_y;
            if (member > 0) {
                const float ma = mob_rng_unit(pool) * (2.0f * MOB_PI);
                const float md = 1.0f + mob_rng_unit(pool) * 3.0f;
                mx = sx + sinf(ma) * md;
                mz = sz + cosf(ma) * md;
                const int mbx = (int)floorf(mx);
                const int mbz = (int)floorf(mz);
                int found = 0;
                for (int dy = MOB_SPAWN_SCAN_UP; dy >= -MOB_SPAWN_SCAN_DOWN;
                     --dy) {
                    const int by = base_y + dy;
                    if (!mob_cell_is_solid(terrain, mbx, by - 1, mbz))
                        continue;
                    if (mob_cell_blocks(terrain, mbx, by, mbz)) continue;
                    if (mob_cell_blocks(terrain, mbx, by + 1, mbz)) continue;
                    my = by;
                    found = 1;
                    break;
                }
                if (!found) continue;
                if (mob_box_blocked(terrain, mx, (float)my, mz,
                                    width * 0.5f, height))
                    continue;
            }
            mob_setup(slot, kind, mx, (float)my, mz);
            slot->yaw = mob_rng_unit(pool) * (2.0f * MOB_PI);
            slot->state_timer =
                MOB_WANDER_MIN +
                mob_rng_unit(pool) * (MOB_WANDER_MAX - MOB_WANDER_MIN);
            if (mob_is_hostile(kind))
                slot->attack_cooldown = MOB_ATTACK_COOLDOWN;
        }
        return;
    }
}

uint8_t mob_dungeon_kind(uint32_t seed, int x, int y, int z) {
    const uint32_t h = mob_spot_hash((float)x, (float)y, (float)z,
                                     (uint8_t)(seed ^ (seed >> 8) ^ 0x5du));
    switch ((h >> 4) % 4u) {
        case 0: return MOB_KIND_SKELETON;
        case 3: return MOB_KIND_SPIDER;
        default: return MOB_KIND_ZOMBIE;
    }
}

int mob_dungeon_tick(MobPool *pool, uint32_t seed, int sx, int sy, int sz,
                     float dt, float px, float py, float pz,
                     const MobTerrain *terrain) {
    if (!pool || !terrain || !terrain->solid || !(dt > 0.0f)) return 0;
    if (pool->peaceful || pool->nether) return 0;
    const float cx = (float)sx + 0.5f, cy = (float)sy + 0.5f,
                cz = (float)sz + 0.5f;
    const float dx = px - cx, dy = py - cy, dz = pz - cz;
    if (dx * dx + dy * dy + dz * dz >
        MOB_DUNGEON_RANGE * MOB_DUNGEON_RANGE)
        return 0;
    MobDungeonTimer *t = NULL;
    for (int i = 0; i < MOB_DUNGEON_SLOTS; ++i) {
        const MobDungeonTimer *c = &pool->dungeon[i];
        if (c->used && c->x == sx && c->y == sy && c->z == sz) {
            t = &pool->dungeon[i];
            break;
        }
    }
    if (!t) {
        for (int i = 0; i < MOB_DUNGEON_SLOTS && !t; ++i)
            if (!pool->dungeon[i].used) t = &pool->dungeon[i];
        if (!t) return 0;
        t->used = 1;
        t->x = sx;
        t->y = sy;
        t->z = sz;
        t->timer = MOB_DUNGEON_INTERVAL_MIN +
                   mob_rng_unit(pool) * (MOB_DUNGEON_INTERVAL_MAX -
                                         MOB_DUNGEON_INTERVAL_MIN);
    }
    t->timer -= dt;
    if (t->timer > 0.0f) return 0;
    t->timer = MOB_DUNGEON_INTERVAL_MIN +
               mob_rng_unit(pool) * (MOB_DUNGEON_INTERVAL_MAX -
                                     MOB_DUNGEON_INTERVAL_MIN);

    int nearby = 0;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *m = &pool->mobs[i];
        if (!m->alive || !m->dungeon) continue;
        const float ox = m->x - cx, oz = m->z - cz;
        if (ox * ox + oz * oz <= 64.0f) ++nearby;
    }
    const uint8_t kind = mob_dungeon_kind(seed, sx, sy, sz);
    float width = 0.0f, height = 0.0f, health = 0.0f;
    if (!mob_volume(kind, &width, &height, &health)) return 0;
    const int want =
        1 + (int)(mob_rng_unit(pool) * (float)MOB_DUNGEON_BATCH_MAX) %
                MOB_DUNGEON_BATCH_MAX;
    int made = 0;
    for (int attempt = 0; attempt < want * 4 && made < want; ++attempt) {
        if (nearby + made >= MOB_DUNGEON_NEARBY_MAX) break;
        Mob *slot = mob_free_slot(pool);
        if (!slot) break;
        const float mx = cx + (mob_rng_unit(pool) - 0.5f) *
                                  (float)(2 * MOB_DUNGEON_RADIUS);
        const float mz = cz + (mob_rng_unit(pool) - 0.5f) *
                                  (float)(2 * MOB_DUNGEON_RADIUS);
        const int bx = (int)floorf(mx), bz = (int)floorf(mz);
        int my = 0, found = 0;
        for (int by = sy; by <= sy + 1; ++by) {
            if (!mob_cell_is_solid(terrain, bx, by - 1, bz)) continue;
            if (mob_cell_blocks(terrain, bx, by, bz)) continue;
            if (mob_cell_blocks(terrain, bx, by + 1, bz)) continue;
            my = by;
            found = 1;
            break;
        }
        if (!found) continue;
        if (mob_box_blocked(terrain, mx, (float)my, mz, width * 0.5f, height))
            continue;
        mob_setup(slot, kind, mx, (float)my, mz);
        slot->dungeon = 1;
        slot->yaw = mob_rng_unit(pool) * (2.0f * MOB_PI);
        slot->attack_cooldown = MOB_ATTACK_COOLDOWN;
        ++made;
    }
    return made;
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

/* A spider climbs: when the heading is blocked it rises along the wall
   instead of walking into it, which is what lets it take a shortcut up a
   cliff the walking kinds have to go around. The lift is the frame's own
   climb distance, and the body keeps its heading so the next frame can
   resume the walk from a higher ledge. Returns 1 when the body rose. */
static int mob_try_climb(Mob *mob, const MobTerrain *terrain, float dt) {
    if (mob->health <= 0.0f) return 0;
    float rise = MOB_SPIDER_CLIMB_SPEED * dt;
    if (rise <= 0.0f) return 0;
    const float hw = mob->width * 0.5f;
    /* Climbing is not flying: a body with no ceiling keeps rising only the
       distance of one step per frame, and the box test is what stops it
       inside solid terrain. */
    if (rise > 0.25f) rise = 0.25f;
    const float ny = mob->y + rise;
    if (mob_box_blocked(terrain, mob->x, ny, mob->z, hw, mob->height)) return 0;
    mob->y = ny;
    /* A wall climb is a contact, not a fall: a spider hanging on a cliff
       must not be dropped by the gravity pass mid-climb, so the upward
       velocity is zeroed and the ground flag is left alone. */
    mob->vy = 0.0f;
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
    /* A heading of due east has cos(yaw) ~ 1e-8, not zero: without this the
       "free" axis carries a sub-microscopic step, reports success, and the
       caller never learns the body is actually pinned. Anything below a
       thousandth of a frame's step is no movement at all. */
    if (fabsf(dx) < 1.0e-6f) dx = 0.0f;
    if (fabsf(dz) < 1.0e-6f) dz = 0.0f;
    if (dx == 0.0f && dz == 0.0f) return 0;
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

/* Graph pathfinding (bounded BFS): the greedy detour slides along walls it
   can see around, but a pocket or a maze needs a route, not a heading. When
   a chase runs blind (no line-of-sight) for over a second, BFS lays up to 12
   waypoints on a 21x21 column grid around the body and the chase steers
   through them until sight returns (path dropped) or they expire (2 s,
   recomputed). Bounded and allocation-free: 441 cells, static scratch,
   fixed 4-neighbourhood, column tops from the same cell test gravity uses.
   One block up is steppable (the step lifts), drops up to 8 are allowed
   (gravity settles them, damage and all), headroom is two free cells. */
#define MOB_PATH_R 10
#define MOB_PATH_W (MOB_PATH_R * 2 + 1)
#define MOB_PATH_CELLS (MOB_PATH_W * MOB_PATH_W)
#define MOB_PATH_MAX 12
#define MOB_PATH_BLIND_TIME 1.5f
#define MOB_PATH_EXPIRE_TIME 2.0f
#define MOB_PATH_DROP 8

static uint8_t path_vis[MOB_PATH_CELLS];
static int16_t path_parent[MOB_PATH_CELLS];
static int16_t path_qx[MOB_PATH_CELLS];
static int16_t path_qz[MOB_PATH_CELLS];
static int16_t path_qy[MOB_PATH_CELLS];

/* Standable top surface of a column near feet y, or INT16_MIN when the
   column offers nothing within reach (too high, too deep, no headroom). */
static int path_column_top(const MobTerrain *terrain, int cx, int feet_y,
                           int cz) {
    for (int cy = feet_y + 2; cy >= feet_y - MOB_PATH_DROP; --cy) {
        if (!mob_cell_is_solid(terrain, cx, cy, cz)) continue;
        const int top = cy + 1;
        if (top > feet_y + 1) return INT16_MIN;
        if (mob_cell_blocks(terrain, cx, top, cz)) continue;
        if (mob_cell_blocks(terrain, cx, top + 1, cz)) continue;
        return top;
    }
    return INT16_MIN;
}

/* Lay waypoints from the body toward (tx, tz); returns the count stored
   (0 = unreachable: the caller keeps the greedy heading). The target cell
   itself must be standable; far targets outside the grid fail fast. */
static int mob_find_path(Mob *mob, const MobTerrain *terrain, float tx,
                         float tz) {
    const int ox = (int)floorf(mob->x) - MOB_PATH_R;
    const int oz = (int)floorf(mob->z) - MOB_PATH_R;
    const int feet_y = (int)floorf(mob->y);
    const int start_top =
        path_column_top(terrain, (int)floorf(mob->x), feet_y,
                        (int)floorf(mob->z));
    if (start_top == INT16_MIN) return 0;
    const int gx = (int)floorf(tx) - ox, gz = (int)floorf(tz) - oz;
    if (gx < 0 || gx >= MOB_PATH_W || gz < 0 || gz >= MOB_PATH_W) return 0;
    memset(path_vis, 0, sizeof(path_vis));
    for (int i = 0; i < MOB_PATH_CELLS; ++i) path_parent[i] = -1;
    int qh = 0, qt = 0;
    path_qx[qt] = MOB_PATH_R;
    path_qz[qt] = MOB_PATH_R;
    path_qy[qt] = (int16_t)start_top;
    ++qt;
    path_vis[MOB_PATH_R * MOB_PATH_W + MOB_PATH_R] = 1;
    static const int DX[4] = {1, -1, 0, 0};
    static const int DZ[4] = {0, 0, 1, -1};
    int found = -1;
    while (qh < qt) {
        const int cx = path_qx[qh], cz = path_qz[qh], cy = path_qy[qh];
        ++qh;
        if (cx == gx && cz == gz) {
            found = cz * MOB_PATH_W + cx;
            break;
        }
        for (int d = 0; d < 4; ++d) {
            const int nx = cx + DX[d], nz = cz + DZ[d];
            if (nx < 0 || nx >= MOB_PATH_W || nz < 0 || nz >= MOB_PATH_W)
                continue;
            const int ni = nz * MOB_PATH_W + nx;
            if (path_vis[ni]) continue;
            const int top = path_column_top(terrain, ox + nx, cy, oz + nz);
            if (top == INT16_MIN) continue;
            path_vis[ni] = 1;
            path_parent[ni] = (int16_t)(cz * MOB_PATH_W + cx);
            path_qx[qt] = (int16_t)nx;
            path_qz[qt] = (int16_t)nz;
            path_qy[qt] = (int16_t)top;
            ++qt;
        }
    }
    if (found < 0) return 0;
    /* Walk parents back to the start, then store forward (cap the tail:
       the path recomputes on expiry anyway). Y is the follower's business
       (gravity and step-ups own it), so waypoints are horizontal. */
    int16_t rev_x[MOB_PATH_CELLS], rev_z[MOB_PATH_CELLS];
    int rev_n = 0;
    for (int at = found; at >= 0 && rev_n < MOB_PATH_CELLS;
         at = path_parent[at]) {
        rev_x[rev_n] = (int16_t)(ox + at % MOB_PATH_W);
        rev_z[rev_n] = (int16_t)(oz + at / MOB_PATH_W);
        ++rev_n;
        if (at == MOB_PATH_R * MOB_PATH_W + MOB_PATH_R) break;
    }
    int n = 0;
    for (int i = rev_n - 2; i >= 0 && n < MOB_PATH_MAX; --i) {
        mob->path_x[n] = rev_x[i];
        mob->path_y[n] = (int16_t)feet_y;
        mob->path_z[n] = rev_z[i];
        ++n;
    }
    mob->path_n = (uint8_t)n;
    mob->path_i = 0;
    return n;
}

/* Wall following, one step deep. A body whose heading is blocked probes
   headings to either side and takes the first that moves, so a zombie walks
   around a tree or a fence post instead of grinding into it forever. This is
   not a pathfinder — it is a greedy detour, and it cannot solve a maze — but
   it is the difference between "stuck" and "gets there", and it costs at
   most eight box tests on the frames where the direct heading fails.

   While chasing, the heading deliberately is NOT committed: the chase re-aims
   at the player every step, so the mob slides around the obstacle while still
   closing in. While wandering, the detour heading IS committed, which is what
   makes it follow a wall instead of re-probing the same corner each step. */
static const float MOB_PROBE_OFFSETS[] = {0.6f,  -0.6f, 1.2f,  -1.2f,
                                          1.8f,  -1.8f, 2.6f,  -2.6f};
#define MOB_PROBE_COUNT 8

static int mob_move_with_detour(Mob *mob, const MobTerrain *terrain,
                                float speed, float dt) {
    if (mob_move_horizontal(mob, terrain, sinf(mob->yaw) * speed * dt,
                            cosf(mob->yaw) * speed * dt))
        return 1;
    /* A spider climbs before it detours: going up a wall it just walked into
       is the answer, and it keeps the mob closing on prey that is standing on
       the far side instead of circling the obstacle. The detour below is the
       fallback for the frame the wall has no headroom (a low ceiling). */
    if (mob->kind == MOB_KIND_SPIDER && mob_try_climb(mob, terrain, dt))
        return 1;
    for (int i = 0; i < MOB_PROBE_COUNT; ++i) {
        const float yaw = mob->yaw + MOB_PROBE_OFFSETS[i];
        if (mob_move_horizontal(mob, terrain, sinf(yaw) * speed * dt,
                                cosf(yaw) * speed * dt)) {
            if (mob->ai_state != MOB_AI_CHASE) mob->yaw = yaw;
            return 1;
        }
    }
    return 0;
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
    /* Flyers never fall: the chase steers y directly, wander holds level. */
    if (mob->kind == MOB_KIND_GHAST) {
        mob->vy = 0.0f;
        mob->on_ground = 0;
        mob->fall_peak = 0.0f;
        return;
    }
    /* Swimmers bob up instead of sinking: bodies float to the surface and
       never bank fall damage in the drink. Without a water callback the
       legacy sink applies exactly as before. */
    if (terrain && terrain->water &&
        terrain->water(terrain->water_ctx, (int)floorf(mob->x),
                       (int)floorf(mob->y + 0.3f), (int)floorf(mob->z))) {
        mob->vy = 1.5f;
        mob->on_ground = 0;
        mob->fall_peak = 0.0f;
        if (!mob_box_blocked(terrain, mob->x, mob->y + mob->vy * dt, mob->z,
                             mob->width * 0.5f, mob->height))
            mob->y += mob->vy * dt;
        else
            mob->vy = 0.0f;
        return;
    }
    mob->vy -= MOB_GRAVITY * dt;
    if (mob->vy < -MOB_FALL_SPEED) mob->vy = -MOB_FALL_SPEED;
    /* A chicken flutters down instead of dropping: its fall is capped to a
       glide and never banks fall damage. */
    if (mob->kind == MOB_KIND_CHICKEN && mob->vy < -MOB_CHICKEN_GLIDE) {
        mob->vy = -MOB_CHICKEN_GLIDE;
        mob->fall_peak = 0.0f;
    }
    const float hw = mob->width * 0.5f;
    if (!mob->on_ground && mob->y > mob->fall_peak) mob->fall_peak = mob->y;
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

static int mob_spider_calm(const Mob *mob, const MobTerrain *terrain) {
    /* Day-shift spiders are neutral until provoked: open skylight keeps
       them calm, dark or a grudge hunts. Blind harnesses (NULL light) keep
       the legacy always-hostile behavior exactly. */
    if (mob->kind != MOB_KIND_SPIDER || mob->angry) return 0;
    if (!terrain || !terrain->light) return 0;
    const int lamp = terrain->light(terrain->light_ctx, (int)floorf(mob->x),
                                    (int)floorf(mob->y + mob->height),
                                    (int)floorf(mob->z));
    if (lamp < 0) return 0;
    return ((lamp >> 4) & 15) >= MOB_SPIDER_CALM_SKY;
}

static int mob_acquire(const Mob *mob, float px, float pz,
                       const MobTerrain *terrain) {
    if (!mob_is_hostile(mob->kind)) return 0;
    if (mob_spider_calm(mob, terrain)) return 0;
    const float pdx = px - mob->x;
    const float pdz = pz - mob->z;
    return pdx * pdx + pdz * pdz <= MOB_CHASE_RANGE * MOB_CHASE_RANGE;
}

/* A pause may become grazing: pigs, cows and sheep drop their heads to the
   grass for a couple of seconds. */
static void mob_maybe_graze(MobPool *pool, Mob *mob) {
    if (!mob_traits(mob->kind)->grazes) return;
    if (mob_rng_unit(pool) >= 0.4f) return;
    mob->graze_timer = 1.6f + mob_rng_unit(pool) * 1.4f;
    if (mob->state_timer < mob->graze_timer) mob->state_timer = mob->graze_timer;
}

static int mob_update_core(MobPool *pool, Mob *mob, float dt, float px,
                           float py, float pz, int is_night,
                           const MobTerrain *terrain,
                           const MobObserver *obs);

/* The behaviour step, wrapped by the presentation pass: everything a body
   does that the simulation never reads back — walk cycle, body turn lag,
   head look and graze, the hit flash, idle calls, a sheep regrowing wool.
   Runs after the core step whatever it returned (the core has early exits
   for attacks and despawns). */
static int mob_update_one(MobPool *pool, Mob *mob, float dt, float px,
                          float py, float pz, int is_night,
                          const MobTerrain *terrain,
                          const MobObserver *obs) {
    const float x0 = mob->x, z0 = mob->z;
    const int was_airborne = !mob->on_ground;
    const int damage =
        mob_update_core(pool, mob, dt, px, py, pz, is_night, terrain, obs);
    if (!mob->alive) return damage;
    const MobTraits *traits = mob_traits(mob->kind);

    /* Legs step with distance covered, not with a clock. */
    const float mx = mob->x - x0, mz = mob->z - z0;
    mob->anim_time += sqrtf(mx * mx + mz * mz);
    if (mob->anim_time > 1000.0f) mob->anim_time -= 1000.0f;

    /* Body turn lag: a heading change becomes an offset the body works
       off at the kind's rate. */
    const float turned = mob_wrap_angle(mob->yaw - mob->last_yaw);
    mob->last_yaw = mob->yaw;
    mob->turn_offset = mob_wrap_angle(mob->turn_offset - turned);
    mob->turn_offset =
        mob_approach(mob->turn_offset, 0.0f, traits->turn_rate * dt);

    if (mob->hurt_timer > 0.0f) mob->hurt_timer -= dt;

    /* Grazing holds only through a calm pause; a sheared sheep that
       finishes one on grass regrows its fleece. */
    if (mob->graze_timer > 0.0f) {
        if (mob->ai_state != MOB_AI_IDLE) {
            mob->graze_timer = 0.0f;
        } else {
            mob->graze_timer -= dt;
            if (mob->graze_timer <= 0.0f && mob->kind == MOB_KIND_SHEEP &&
                mob->sheared && obs && obs->graze &&
                obs->graze(obs->graze_ctx, (int)floorf(mob->x),
                           (int)floorf(mob->y - 0.5f), (int)floorf(mob->z)))
                mob->sheared = 0;
        }
    }

    /* Head: down while grazing, toward a nearby player while calm. */
    const float pdx = px - mob->x, pdz = pz - mob->z;
    const float player_h2 = pdx * pdx + pdz * pdz;
    float want_yaw = 0.0f;
    if (traits->looks && mob->graze_timer <= 0.0f &&
        (mob->ai_state == MOB_AI_IDLE || mob->ai_state == MOB_AI_WANDER) &&
        player_h2 < MOB_LOOK_RANGE * MOB_LOOK_RANGE) {
        want_yaw = mob_wrap_angle(atan2f(pdx, pdz) -
                                  (mob->yaw + mob->turn_offset));
        if (want_yaw > MOB_HEAD_YAW_LIMIT) want_yaw = MOB_HEAD_YAW_LIMIT;
        if (want_yaw < -MOB_HEAD_YAW_LIMIT) want_yaw = -MOB_HEAD_YAW_LIMIT;
    }
    mob->head_yaw = mob_approach(mob->head_yaw, want_yaw, 5.0f * dt);
    mob->head_pitch = mob_approach(
        mob->head_pitch, mob->graze_timer > 0.0f ? MOB_GRAZE_PITCH : 0.0f,
        3.0f * dt);

    /* Voices: idle calls on the kind's own rhythm, heard only near the
       player; a slime speaks by landing. */
    if (mob_is_slime(mob->kind)) {
        if (was_airborne && mob->on_ground &&
            player_h2 < MOB_VOICE_RANGE * MOB_VOICE_RANGE)
            mob_voice(obs, mob, MOB_VOICE_IDLE);
    } else if (traits->call_max > 0.0f) {
        mob->voice_timer -= dt;
        if (mob->voice_timer <= 0.0f) {
            if (player_h2 < MOB_VOICE_RANGE * MOB_VOICE_RANGE)
                mob_voice(obs, mob, MOB_VOICE_IDLE);
            mob->voice_timer =
                traits->call_min +
                mob_rng_unit(pool) * (traits->call_max - traits->call_min);
        }
    }
    return damage;
}

static int mob_update_core(MobPool *pool, Mob *mob, float dt, float px,
                           float py, float pz, int is_night,
                           const MobTerrain *terrain,
                           const MobObserver *obs) {
    if (mob->attack_cooldown > 0.0f) mob->attack_cooldown -= dt;
    if (mob->jump_cooldown > 0.0f) mob->jump_cooldown -= dt;
    if (mob->state_timer > 0.0f) mob->state_timer -= dt;
    /* A pigman grudge pardons after half a minute without provocation; a
       spider's grudge only lifts with distance (see the chase drop below). */
    if (mob->angry && mob->kind == MOB_KIND_ZOMBIE_PIGMAN) {
        mob->grudge_timer += dt;
        if (mob->grudge_timer >= MOB_PIGMAN_FORGIVE_TIME) {
            mob->angry = 0;
            mob->grudge_timer = 0.0f;
        }
    }

    const float pdx = px - mob->x;
    const float pdz = pz - mob->z;
    const float player_h2 = pdx * pdx + pdz * pdz;
    const int too_far =
        player_h2 > MOB_CHASE_DROP_RANGE * MOB_CHASE_DROP_RANGE;

    switch (mob->ai_state) {
        case MOB_AI_HURT:
            /* Flinch in place, then fall back to wandering; a hostile with a
               visible target re-acquires below. */
            if (mob->state_timer <= 0.0f) {
                mob->ai_state = MOB_AI_WANDER;
                mob->state_timer = MOB_WANDER_MIN;
            }
            break;
        case MOB_AI_FLEE:
            if (mob->state_timer <= 0.0f) {
                mob->ai_state = MOB_AI_WANDER;
                mob->state_timer = MOB_WANDER_MIN;
                break;
            }
            /* Panic: away from the player, but in zigzags. A fixed heading
               straight away read as a sled on rails; a frightened animal
               re-picks a ragged line every half second or so. */
            mob->turn_timer -= dt;
            if (mob->turn_timer <= 0.0f) {
                mob->yaw = atan2f(-pdx, -pdz) +
                           (mob_rng_unit(pool) - 0.5f) * 2.4f;
                mob->turn_timer = 0.45f + mob_rng_unit(pool) * 0.6f;
            }
            break;
        case MOB_AI_ATTACK:
            if (mob->kind == MOB_KIND_CREEPER) {
                /* Defuse when the target escapes past seven blocks or stays
                   unseen for half a second; the hiss cancels back to a chase
                   instead of hanging on a lost target. */
                if (player_h2 > MOB_CREEPER_DEFUSE_RANGE *
                                    MOB_CREEPER_DEFUSE_RANGE) {
                    mob->ai_state = MOB_AI_CHASE;
                    mob->fuse_blind = 0.0f;
                    break;
                }
                if (!mob_can_see(mob, px, py, pz, obs)) {
                    mob->fuse_blind += dt;
                    if (mob->fuse_blind >= MOB_CREEPER_BLIND_DEFUSE_TIME) {
                        mob->ai_state = MOB_AI_CHASE;
                        mob->fuse_blind = 0.0f;
                        break;
                    }
                } else {
                    mob->fuse_blind = 0.0f;
                }
                if (mob->state_timer <= 0.0f) {
                    /* Detonate! The body dies, its loot drops where it stood,
                       the game tears the terrain out (the callback) and the
                       blast damage travels back as this step's return. The
                       radius is the one the game's blocks and this damage
                       share, so a body just outside the hole still takes
                       the hit. */
                    mob->alive = 0;
                    if (obs && obs->drop)
                        obs->drop(obs->drop_ctx, mob->kind, mob->x, mob->y + 0.5f, mob->z);
                    if (obs && obs->explode)
                        obs->explode(obs->explode_ctx, mob->x, mob->y + 0.5f,
                                     mob->z, MOB_CREEPER_BLAST_RADIUS);
                    const int blast = (int)(MOB_CREEPER_BLAST_RADIUS + 2.5f);
                    const float pdist = sqrtf(player_h2 + (mob->y - py) * (mob->y - py));
                    if (pdist < (float)blast) {
                        int boom_dmg =
                            (int)(12.0f * (1.0f - pdist / (float)blast)) + 2;
                        if (boom_dmg > 12) boom_dmg = 12;
                        return boom_dmg;
                    }
                    return 0;
                }
            } else if (mob->state_timer <= 0.0f) {
                mob->ai_state = MOB_AI_CHASE;
            }
            break;
        case MOB_AI_CHASE: {
            if (too_far) {
                /* Out of range the grudge lifts: pigmen forgive like the
                   era's do when you get far enough away. */
                mob->angry = 0;
                mob->ai_state = MOB_AI_WANDER;
                mob->state_timer = MOB_WANDER_MIN;
                mob->path_n = 0;
                mob->path_i = 0;
                mob->nolos_timer = 0.0f;
                mob->path_timer = 0.0f;
                break;
            }
            if (!mob_is_hostile(mob->kind) && !mob->angry) {
                mob->ai_state = MOB_AI_WANDER;
                mob->state_timer = MOB_WANDER_MIN;
                mob->path_n = 0;
                mob->path_i = 0;
                mob->nolos_timer = 0.0f;
                mob->path_timer = 0.0f;
                break;
            }
            /* Daylight calms a chasing spider that holds no grudge: it
               drops back to a wander instead of hunting through noon. */
            if (mob_spider_calm(mob, terrain)) {
                mob->ai_state = MOB_AI_WANDER;
                mob->state_timer = MOB_WANDER_MIN;
                mob->path_n = 0;
                mob->path_i = 0;
                mob->nolos_timer = 0.0f;
                mob->path_timer = 0.0f;
                break;
            }
            mob->target_visible = (uint8_t)mob_can_see(mob, px, py, pz, obs);
            if (!mob->target_visible) {
                /* Blind chase: the greedy detour below only slides along
                   what it touches, so a pocket or a maze needs the graph
                   path (laid after a second blind, recomputed while blind).
                   Sight returning drops it instantly below. */
                if (mob->path_timer > 0.0f) mob->path_timer -= dt;
                mob->nolos_timer += dt;
                if (mob->path_n == 0 &&
                    mob->nolos_timer >= MOB_PATH_BLIND_TIME &&
                    mob->path_timer <= 0.0f) {
                    mob_find_path(mob, terrain, px, pz);
                    mob->path_timer = MOB_PATH_EXPIRE_TIME;
                }
                if (mob->path_n > 0 && mob->path_i < mob->path_n) {
                    const float wx =
                        (float)mob->path_x[mob->path_i] + 0.5f - mob->x;
                    const float wz =
                        (float)mob->path_z[mob->path_i] + 0.5f - mob->z;
                    if (wx * wx + wz * wz < 0.36f) {
                        if (++mob->path_i >= mob->path_n) {
                            mob->path_n = 0;
                            mob->path_i = 0;
                        }
                    } else {
                        mob->yaw = atan2f(wx, wz);
                    }
                }
                break;
            }
            mob->path_n = 0;
            mob->path_i = 0;
            mob->nolos_timer = 0.0f;
            mob->path_timer = 0.0f;
            mob->yaw = atan2f(pdx, pdz);
            if (mob->kind == MOB_KIND_CREEPER &&
                player_h2 <= MOB_CREEPER_FUSE_RANGE * MOB_CREEPER_FUSE_RANGE) {
                mob->ai_state = MOB_AI_ATTACK;
                mob->state_timer = MOB_CREEPER_FUSE_TIME;
                /* The hiss starts here, not at detonation: the game plays it
                   positionally, the sim stays free of the sound vocabulary. */
                if (obs && obs->fuse)
                    obs->fuse(obs->fuse_ctx, mob->x, mob->y + 0.5f, mob->z);
            }
            break;
        }
        case MOB_AI_IDLE: {
            /* Stand still until the timer runs out; a hostile that acquires
               still wakes straight into the chase. */
            if (mob_acquire(mob, px, pz, terrain) &&
                mob_can_see(mob, px, py, pz, obs)) {
                mob->ai_state = MOB_AI_CHASE;
                mob->target_visible = 1;
                mob->yaw = atan2f(pdx, pdz);
                break;
            }
            if (mob->state_timer <= 0.0f && mob->graze_timer <= 0.0f) {
                const MobTraits *traits = mob_traits(mob->kind);
                if (mob_rng_unit(pool) < traits->idle_odds) {
                    mob->state_timer = MOB_WANDER_MIN;
                    mob_maybe_graze(pool, mob);
                } else {
                    mob->ai_state = MOB_AI_WANDER;
                    mob->yaw = mob_rng_unit(pool) * (2.0f * MOB_PI);
                    mob->state_timer =
                        traits->wander_min +
                        mob_rng_unit(pool) *
                            (traits->wander_max - traits->wander_min);
                }
            }
            break;
        }
        case MOB_AI_WANDER: {
            if (mob_acquire(mob, px, pz, terrain) &&
                mob_can_see(mob, px, py, pz, obs)) {
                mob->ai_state = MOB_AI_CHASE;
                mob->target_visible = 1;
                mob->yaw = atan2f(pdx, pdz);
                break;
            }
            if (mob->state_timer <= 0.0f) {
                /* Pause between walks, at the kind's own rhythm: cows linger,
                   chickens dart. A pause may be spent grazing. */
                const MobTraits *traits = mob_traits(mob->kind);
                if (mob_rng_unit(pool) < traits->idle_odds) {
                    mob->ai_state = MOB_AI_IDLE;
                    mob->state_timer = MOB_WANDER_MIN;
                    mob_maybe_graze(pool, mob);
                } else {
                    mob->yaw = mob_rng_unit(pool) * (2.0f * MOB_PI);
                    mob->state_timer =
                        traits->wander_min +
                        mob_rng_unit(pool) *
                            (traits->wander_max - traits->wander_min);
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

    /* Walking and fleeing states travel; HURT flinches. A lit creeper keeps
       walking its target down at half pace instead of planting like a
       turret, the era's following fuse. */
    const int lit_creeper = mob->kind == MOB_KIND_CREEPER &&
                            mob->ai_state == MOB_AI_ATTACK;
    if (mob->ai_state == MOB_AI_WANDER || mob->ai_state == MOB_AI_CHASE ||
        mob->ai_state == MOB_AI_FLEE || lit_creeper) {
        const MobTraits *traits = mob_traits(mob->kind);
        float speed = traits->walk;
        if (lit_creeper) {
            speed = MOB_CREEPER_LIT_SPEED;
            mob->yaw = atan2f(pdx, pdz);
        } else if (mob->ai_state == MOB_AI_FLEE) {
            speed = traits->run;
        } else if (mob->ai_state == MOB_AI_CHASE) {
            speed = MOB_PASSIVE_SPEED;
            if (mob->kind == MOB_KIND_ZOMBIE)
                speed = MOB_ZOMBIE_SPEED;
            else if (mob->kind == MOB_KIND_SKELETON)
                speed = MOB_SKELETON_SPEED;
            else if (mob->kind == MOB_KIND_CREEPER)
                speed = MOB_CREEPER_SPEED;
            else if (mob->kind == MOB_KIND_SPIDER)
                speed = MOB_SPIDER_SPEED;
            else if (mob->kind == MOB_KIND_GHAST)
                speed = MOB_GHAST_SPEED;
            else if (mob->kind == MOB_KIND_ZOMBIE_PIGMAN)
                speed = MOB_PIGMAN_SPEED;
            else if (mob_is_slime(mob->kind))
                speed = MOB_SLIME_CHASE_SPEED;
        }
        if (mob->kind == MOB_KIND_GHAST) {
            /* Flight: hover toward two blocks above the prey, back off
               inside six, drift in between; the detour still slides the
               body around rock, and gravity never touches a flyer. */
            const float want_y = py + 2.0f;
            float dy = want_y - mob->y;
            const float max_climb = 2.0f * dt;
            if (dy > max_climb) dy = max_climb;
            else if (dy < -max_climb) dy = -max_climb;
            const float hw = mob->width * 0.5f;
            if (dy != 0.0f &&
                !mob_box_blocked(terrain, mob->x, mob->y + dy, mob->z, hw,
                                 mob->height))
                mob->y += dy;
            mob->vy = 0.0f;
            mob->on_ground = 0;
            mob->fall_peak = 0.0f;
            if (mob->ai_state == MOB_AI_CHASE) {
                const float gx = mob->x - px, gz = mob->z - pz;
                const float h2 = gx * gx + gz * gz;
                if (h2 < 36.0f) {
                    mob->yaw = atan2f(-gx, -gz);
                } else if (h2 > 256.0f) {
                    mob->yaw = atan2f(gx, gz);
                }
            }
        }
        /* Slimes hop: they travel only in the air, gathering on the ground
           between jumps (quicker jumps on a chase). */
        int travels = 1;
        if (mob_is_slime(mob->kind)) {
            if (mob->on_ground) {
                travels = 0;
                if (mob->jump_cooldown <= 0.0f) {
                    mob->vy = mob->kind == MOB_KIND_SLIME_BIG
                                  ? MOB_SLIME_HOP_BIG
                                  : MOB_SLIME_HOP_SMALL;
                    mob->on_ground = 0;
                    mob->jump_cooldown =
                        mob->ai_state == MOB_AI_CHASE
                            ? 0.5f + mob_rng_unit(pool) * 0.4f
                            : 1.2f + mob_rng_unit(pool) * 1.5f;
                }
            }
        }
        if (travels && !mob_move_with_detour(mob, terrain, speed, dt)) {
            /* Both the heading and every detour probe were blocked: pick a
               new heading next step. A body that only slid was not blocked
               and keeps its heading. */
            if (mob->ai_state == MOB_AI_WANDER) mob->state_timer = 0.0f;
        }
    }

    mob_apply_gravity(mob, dt, terrain);

    /* Landing spends the tracked fall like the player's own landings do
       (same 3-block grace): a mob walked off a cliff arrives hurt, and a
       long enough drop kills through the observer like any other hit.
       Water cushions the landing the way it does the player's. */
    if (mob->alive && mob->on_ground && mob->fall_peak > 0.0f) {
        const float fall = mob->fall_peak - mob->y;
        mob->fall_peak = 0.0f;
        const int wet =
            terrain->water &&
            terrain->water(terrain->water_ctx, (int)floorf(mob->x),
                           (int)floorf(mob->y), (int)floorf(mob->z));
        if (fall > MOB_FALL_DAMAGE_THRESHOLD && !wet)
            mob_apply_hit(pool, mob, (int)(fall - MOB_FALL_DAMAGE_THRESHOLD),
                          obs);
    }

    /* Sunburn: day-burners under open sky take a point per second (caves and
       torchlight are safe — only skylight counts, exactly why roofs and
       overhangs shelter). Spiders and slimes never burn. Kills drop loot
       through the observer. */
    if (mob->alive && mob_burns_in_sun(mob->kind) && terrain->light) {
        const int lamp =
            terrain->light(terrain->light_ctx, (int)floorf(mob->x),
                           (int)floorf(mob->y + mob->height), mob->z);
        if (lamp >= 0 && ((lamp >> 4) & 15) >= MOB_SUNBURN_SKY) {
            if (++mob->burn_ticks >= MOB_SUNBURN_PERIOD) {
                mob->burn_ticks = 0;
                mob_apply_hit(pool, mob, 1, obs);
            }
        } else {
            mob->burn_ticks = 0;
        }
    }

    const float dx = mob->x - px;
    const float dy = mob->y - py;
    const float dz = mob->z - pz;
    const float dist2 = dx * dx + dy * dy + dz * dz;

    /* Day despawns the burners; spiders go neutral instead of dying and
       every kind despawns far from the player. */
    if (mob_despawns_by_day(mob->kind) && !is_night && !mob->dungeon) {
        mob->alive = 0;
        return 0;
    }
    if (dist2 > MOB_DESPAWN_DIST * MOB_DESPAWN_DIST) {
        mob->alive = 0;
        return 0;
    }

    if ((mob->kind == MOB_KIND_ZOMBIE || mob->kind == MOB_KIND_SPIDER ||
         mob->kind == MOB_KIND_ZOMBIE_PIGMAN ||
         mob->kind == MOB_KIND_SLIME_SMALL ||
         mob->kind == MOB_KIND_SLIME_BIG) &&
        mob->ai_state == MOB_AI_CHASE) {
        const float h2 = dx * dx + dz * dz;
        /* A spider leaps at prey that is still a few blocks away; the leap
           is the fangs' approach, so the bite itself still needs the melee
           range below. */
        if (mob->kind == MOB_KIND_SPIDER && mob->on_ground &&
            mob->jump_cooldown <= 0.0f &&
            h2 <= MOB_SPIDER_JUMP_RANGE * MOB_SPIDER_JUMP_RANGE) {
            mob->jump_cooldown = MOB_SPIDER_JUMP_COOLDOWN;
            mob->vy = MOB_SPIDER_JUMP_SPEED;
            mob->on_ground = 0;
        }
        if (h2 <= MOB_ATTACK_RANGE * MOB_ATTACK_RANGE &&
            dy > -MOB_ATTACK_VERTICAL && dy < MOB_ATTACK_VERTICAL &&
            mob->attack_cooldown <= 0.0f) {
            mob->attack_cooldown = MOB_ATTACK_COOLDOWN;
            mob->ai_state = MOB_AI_ATTACK;
            mob->state_timer = MOB_ATTACK_BEAT;
            /* Era contact damage by kind; small slimes are harmless. */
            if (mob->kind == MOB_KIND_ZOMBIE)
                return MOB_ZOMBIE_TOUCH_DAMAGE;
            if (mob->kind == MOB_KIND_SPIDER)
                return MOB_SPIDER_TOUCH_DAMAGE;
            if (mob->kind == MOB_KIND_ZOMBIE_PIGMAN)
                return MOB_PIGMAN_TOUCH_DAMAGE;
            if (mob->kind == MOB_KIND_SLIME_BIG)
                return MOB_SLIME_BIG_TOUCH_DAMAGE;
            return 0;
        }
    } else if (mob->kind == MOB_KIND_SKELETON &&
               mob->ai_state == MOB_AI_CHASE &&
               mob->target_visible) {
        const float h2 = dx * dx + dz * dz;
        if (h2 <= MOB_SKELETON_SHOOT_RANGE * MOB_SKELETON_SHOOT_RANGE &&
            mob->attack_cooldown <= 0.0f) {
            mob->attack_cooldown = MOB_SKELETON_SHOOT_COOLDOWN;
            /* The shot is a real projectile: announce it and let the game
               fly the arrow (or report nothing when no game is listening,
               which is how the module tests run). No contact damage is
               returned — the hurt arrives with the arrow, not the bow. */
            if (obs && obs->shot)
                obs->shot(obs->shot_ctx, mob->x, mob->y + mob->height * MOB_EYE_FACTOR,
                          mob->z, px, py, pz);
            return 0;
        }
    } else if (mob->kind == MOB_KIND_GHAST &&
               mob->ai_state == MOB_AI_CHASE &&
               mob->target_visible) {
        const float h2 = dx * dx + dz * dz;
        if (h2 <= MOB_GHAST_SHOOT_RANGE * MOB_GHAST_SHOOT_RANGE &&
            mob->attack_cooldown <= 0.0f) {
            mob->attack_cooldown = MOB_GHAST_SHOOT_COOLDOWN;
            /* Same contract as the skeleton's shot: announce, let the game
               fly it (nothing without a listener, which is how the module
               tests run). The hurt arrives with the blast, not the mouth. */
            if (obs && obs->fireball)
                obs->fireball(obs->fireball_ctx, mob->x,
                              mob->y + mob->height * 0.5f, mob->z, px, py,
                              pz);
            return 0;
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
        /* Peaceful clears hostiles outright, without loot: they were never
           fought, so they leave nothing behind. */
        if (pool->peaceful && mob_is_hostile(mob->kind)) {
            mob->alive = 0;
            continue;
        }
        damage += mob_update_one(pool, mob, dt, px, py, pz, is_night, terrain,
                                 obs);
    }

    mob_spawner_update(&pool->spawner, pool, dt, px, py, pz, is_night,
                       terrain);
    return damage;
}

/* One landed hit: subtract the health, kill or flinch, and report a kill
   through the observer. The single place the two attack paths (a swing and a
   projectile) agree about what a hit does. A killing blow on a big slime
   splits it into small ones in the free slots, the era's divide. */
static void mob_apply_hit(MobPool *pool, Mob *mob, int damage,
                          const MobObserver *obs) {
    /* A zero hit (a truncated short fall) is a non-event: no flinch, no
       flee, no state change. Only positive damage disturbs a body. */
    if (damage <= 0) return;
    mob->health -= (float)damage;
    if (mob->health <= 0.0f) {
        /* The kind is read before the split below: a big slime's death
           recycles its own slot for the first small one. */
        const uint8_t dead_kind = mob->kind;
        mob->health = 0.0f;
        mob->alive = 0;
        if (dead_kind == MOB_KIND_SLIME_BIG && pool) {
            int made = 0;
            for (int i = 0; i < MOB_LIMIT && made < 4; ++i) {
                if (pool->mobs[i].alive) continue;
                mob_setup(&pool->mobs[i], MOB_KIND_SLIME_SMALL,
                          mob->x + (made % 2 == 0 ? 0.5f : -0.5f), mob->y,
                          mob->z + (made < 2 ? 0.5f : -0.5f));
                made++;
            }
        }
        {
            /* The death cry belongs to the dead kind, at the body. */
            Mob dead = *mob;
            dead.kind = dead_kind;
            mob_voice(obs, &dead, MOB_VOICE_DEATH);
        }
        if (obs && obs->drop)
            obs->drop(obs->drop_ctx, dead_kind, mob->x, mob->y + 0.5f, mob->z);
        return;
    }
    mob->hurt_timer = MOB_HURT_FLASH;
    mob_voice(obs, mob, MOB_VOICE_HURT);
    /* A struck spider holds a grudge like a pigman: calm by day no longer. */
    if (mob->kind == MOB_KIND_SPIDER) {
        mob->angry = 1;
        mob->grudge_timer = 0.0f;
    }
    if (!mob_is_hostile(mob->kind)) {
        mob->ai_state = MOB_AI_FLEE;
        mob->state_timer = MOB_FLEE_TIME;
        mob->turn_timer = 0.0f;
        mob->graze_timer = 0.0f;
        /* Herd alarm: the struck animal's kin nearby bolt with it, briefly. */
        if (pool && mob_is_animal(mob->kind)) {
            for (int i = 0; i < MOB_LIMIT; ++i) {
                Mob *kin = &pool->mobs[i];
                if (kin == mob || !kin->alive || kin->kind != mob->kind ||
                    kin->ai_state == MOB_AI_FLEE)
                    continue;
                const float kx = kin->x - mob->x, kz = kin->z - mob->z;
                if (kx * kx + kz * kz >
                    MOB_HERD_ALARM_RANGE * MOB_HERD_ALARM_RANGE)
                    continue;
                kin->ai_state = MOB_AI_FLEE;
                kin->state_timer = MOB_HERD_ALARM_TIME;
                kin->turn_timer = 0.0f;
                kin->graze_timer = 0.0f;
            }
        }
    } else {
        mob->ai_state = MOB_AI_HURT;
        mob->state_timer = MOB_HURT_TIME;
    }
}

/* A struck pigman turns — and everyone within 16 blocks turns with it.
   Only player blows provoke (swings and arrows route through the two attack
   paths below); falls, burns and blasts never do. */
static void mob_provoke_pack(MobPool *pool, const Mob *victim) {
    if (!pool || !victim || victim->kind != MOB_KIND_ZOMBIE_PIGMAN) return;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        Mob *mob = &pool->mobs[i];
        if (!mob->alive || mob->kind != MOB_KIND_ZOMBIE_PIGMAN) continue;
        const float dx = mob->x - victim->x;
        const float dz = mob->z - victim->z;
        if (dx * dx + dz * dz > 16.0f * 16.0f) continue;
        mob->angry = 1;
        mob->grudge_timer = 0.0f;
        if (mob->ai_state != MOB_AI_CHASE) {
            mob->ai_state = MOB_AI_CHASE;
            mob->target_visible = 0;
            mob->nolos_timer = 0.0f;
            mob->path_timer = 0.0f;
            mob->path_n = 0;
            mob->path_i = 0;
        }
    }
}

int mobs_damage_at(MobPool *pool, float x, float y, float z, float radius,
                   int damage, const MobObserver *obs) {
    if (!pool || damage <= 0 || !(radius > 0.0f)) return 0;
    Mob *best = NULL;
    float best_d2 = 0.0f;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        Mob *mob = &pool->mobs[i];
        if (!mob->alive) continue;
        /* Closest point of the body box to the sample point, so a shot into
           a mob's edge still lands. */
        const float half = mob->width * 0.5f;
        float cx = x, cy = y, cz = z;
        if (cx < mob->x - half) cx = mob->x - half;
        else if (cx > mob->x + half) cx = mob->x + half;
        if (cy < mob->y) cy = mob->y;
        else if (cy > mob->y + mob->height) cy = mob->y + mob->height;
        if (cz < mob->z - half) cz = mob->z - half;
        else if (cz > mob->z + half) cz = mob->z + half;
        const float dx = cx - x, dy = cy - y, dz = cz - z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > radius * radius) continue;
        if (!best || d2 < best_d2) {
            best = mob;
            best_d2 = d2;
        }
    }
    if (!best) return 0;
    /* The kind is pinned before the hit: a killing blow on a big slime
       recycles this very slot for the split, and the newborns must not
       inherit the dead body's stagger. */
    const uint8_t struck_kind = best->kind;
    mob_apply_hit(pool, best, damage, obs);
    mob_provoke_pack(pool, best);
    /* A struck body staggers away from the impact: a short horizontal shove
       plus a hop when grounded, the era's hit weight. Only the living
       stagger — a killing blow leaves the loot where the body stood. */
    if (best->alive && best->kind == struck_kind) {
        const float px = best->x - x, pz = best->z - z;
        const float h = sqrtf(px * px + pz * pz);
        if (h > 0.001f) {
            best->x += px / h * 0.4f;
            best->z += pz / h * 0.4f;
        }
    }
    return damage;
}

/* A damageless shove: the closest live body in radius staggers away from
   the point without flinching, dying or provoking. Snowballs knock without
   wounding, the era's snow fight. A zero push only reports contact, which
   is how a flying snowball finds flesh. Returns 1 on contact. */
int mobs_nudge_at(MobPool *pool, float x, float y, float z, float radius,
                  float push) {
    if (!pool || !(radius > 0.0f) || push < 0.0f) return 0;
    Mob *best = NULL;
    float best_d2 = 0.0f;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        Mob *mob = &pool->mobs[i];
        if (!mob->alive) continue;
        const float half = mob->width * 0.5f;
        float cx = x, cy = y, cz = z;
        if (cx < mob->x - half) cx = mob->x - half;
        else if (cx > mob->x + half) cx = mob->x + half;
        if (cy < mob->y) cy = mob->y;
        else if (cy > mob->y + mob->height) cy = mob->y + mob->height;
        if (cz < mob->z - half) cz = mob->z - half;
        else if (cz > mob->z + half) cz = mob->z + half;
        const float dx = cx - x, dy = cy - y, dz = cz - z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > radius * radius) continue;
        if (!best || d2 < best_d2) {
            best = mob;
            best_d2 = d2;
        }
    }
    if (!best) return 0;
    {
        const float px = best->x - x, pz = best->z - z;
        const float h = sqrtf(px * px + pz * pz);
        if (push > 0.0f && h > 0.001f) {
            best->x += px / h * push;
            best->z += pz / h * push;
        }
    }
    return 1;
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
    /* A kill becomes loot through the observer; the module never names the
       item vocabulary itself. */
    const uint8_t struck_kind = best->kind;
    mob_apply_hit(pool, best, damage, obs);
    mob_provoke_pack(pool, best);
    /* Melee weight: the survivor staggers back along the blow and hops when
       grounded; the dead stay where they fell so loot lands on the body
       (and a split's newborns keep their footing). */
    if (best->alive && best->kind == struck_kind) {
        const float sx = best->x - px, sz = best->z - pz;
        const float h = sqrtf(sx * sx + sz * sz);
        if (h > 0.0001f) {
            best->x += sx / h * 0.45f;
            best->z += sz / h * 0.45f;
        }
        if (best->on_ground) best->vy = 2.2f;
    }
    return damage;
}

int mobs_nearest_hostile(const MobPool *pool, float x, float z, float radius,
                         float *out_x, float *out_z) {
    if (!pool || !(radius > 0.0f)) return 0;
    float best = radius * radius;
    const Mob *best_mob = NULL;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *m = &pool->mobs[i];
        if (!m->alive || !mob_is_hostile(m->kind)) continue;
        const float dx = m->x - x, dz = m->z - z;
        const float d2 = dx * dx + dz * dz;
        if (d2 > best) continue;
        best = d2;
        best_mob = m;
    }
    if (!best_mob) return 0;
    if (out_x) *out_x = best_mob->x;
    if (out_z) *out_z = best_mob->z;
    return 1;
}

int mobs_hostile_near(const MobPool *pool, float x, float y, float z,
                      float horizontal, float vertical) {
    if (!pool) return 0;
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const Mob *m = &pool->mobs[i];
        if (!m->alive || !mob_is_hostile(m->kind)) continue;
        if (fabsf(m->x - x) <= horizontal && fabsf(m->z - z) <= horizontal &&
            fabsf(m->y - y) <= vertical)
            return 1;
    }
    return 0;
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
