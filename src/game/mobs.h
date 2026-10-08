#ifndef MINENANO_MOBS_H
#define MINENANO_MOBS_H

#include <stdint.h>

/* Self-contained mob simulation (pigs, sheep, zombies) inspired by the
   classic voxel-game formulas. It owns no world and no renderer: terrain is
   queried exclusively through the MobSolidFn callback, visibility through
   MobLosFn, and loot through MobDropFn, so the module unit-tests on
   synthetic worlds and the game wires all three to the live window. */

#define MOB_LIMIT 24

enum {
    MOB_KIND_NONE = 0,
    MOB_KIND_PIG,
    MOB_KIND_SHEEP,
    MOB_KIND_ZOMBIE,
    MOB_KIND_COUNT
};

/* AI states. IDLE/WANDER is the passive loop; CHASE tracks a visible
   player (zombies only); ATTACK is the strike beat; HURT is the flinch
   after a non-killing hit. There is no FLEE: hurt passives flinch in place
   (documented follow-up, not silent scope). */
enum {
    MOB_AI_IDLE = 0,
    MOB_AI_WANDER,
    MOB_AI_CHASE,
    MOB_AI_ATTACK,
    MOB_AI_HURT,
    MOB_AI_COUNT
};

/* Body volumes in blocks. The renderer draws from these same numbers, so
   what collides is what is shown. */
#define MOB_PIG_WIDTH 0.9f
#define MOB_PIG_HEIGHT 0.9f
#define MOB_SHEEP_WIDTH 0.9f
#define MOB_SHEEP_HEIGHT 1.3f
#define MOB_ZOMBIE_WIDTH 0.6f
#define MOB_ZOMBIE_HEIGHT 1.9f

typedef struct {
    float x, y, z; /* Feet position (y = bottom of the body box). */
    float vy;
    float yaw;
    float health;
    float width;  /* Full body width (x/z); half-width collides. */
    float height; /* Full body height (y). */
    float state_timer;
    float attack_cooldown;
    uint8_t kind;
    uint8_t alive;
    uint8_t on_ground;
    uint8_t ai_state;
    /* Last visibility verdict, kept for debugging: 1 when the current
       chase target has line-of-sight, 0 otherwise. */
    uint8_t target_visible;
} Mob;

/* Spawning is its own object, updated separately from the pool: the pool
   simulates bodies, the spawner decides when one appears. */
typedef struct {
    float timer;
} MobSpawner;

typedef struct {
    Mob mobs[MOB_LIMIT];
    MobSpawner spawner;
    uint32_t rng;
} MobPool;

/* 1 = solid (blocks movement); 0 = passable (air/plants/water);
   2 = outside the world / not loaded. */
typedef int (*MobSolidFn)(void *ctx, int x, int y, int z);
/* Exact clearance test for one body box in world coordinates: 1 when the box
   touches no collision volume. The game wires this to the same shape boxes
   the player collides against, so a slab blocks only its half and a fence
   only its post and bars; the cell test above stays the fallback for worlds
   that have no partial shapes (the unit tests). */
typedef int (*MobBoxFn)(void *ctx, float min_x, float min_y, float min_z,
                        float max_x, float max_y, float max_z);
/* The terrain the pool asks about: the cheap cell test (spawn surfaces, the
   gravity fallback) plus the exact box test when the world has one. */
typedef struct {
    MobSolidFn solid;
    void *solid_ctx;
    MobBoxFn box_free;   /* NULL = the cell test answers for the whole box */
    void *box_ctx;
} MobTerrain;
/* 1 when the segment runs through passable cells only (endpoints excluded:
   the mob's eye and the player's eye are passable by construction). */
typedef int (*MobLosFn)(void *ctx, float x0, float y0, float z0, float x1,
                        float y1, float z1);
/* A kill reports which kind died and where; the game maps the kind to loot
   (mobs.c stays free of the item vocabulary). */
typedef void (*MobDropFn)(void *ctx, uint8_t mob_kind, float x, float y,
                          float z);

typedef struct {
    MobLosFn los;
    void *los_ctx;
    MobDropFn drop;
    void *drop_ctx;
} MobObserver;

void mobs_init(MobPool *pool, uint32_t seed);

/* Places a live mob of `kind` at feet position (x, y, z) with the kind's
   body volume, health and IDLE state. Shared by the spawner and the tests,
   so a test mob and a spawned mob start identical. */
void mob_setup(Mob *mob, uint8_t kind, float x, float y, float z);

/* One spawner tick: every MOB_SPAWN_INTERVAL seconds, one surface attempt
   while the pool has room. */
void mob_spawner_update(MobSpawner *spawner, MobPool *pool, float dt,
                        float px, float py, float pz, int is_night,
                        const MobTerrain *terrain);

/* Advances the pool by `dt` seconds (spawner included). Returns the total
   damage dealt to the player this step (zombie contact hits). A NULL
   observer keeps the legacy behavior: chase without a visibility gate and
   no loot on kills. */
int mobs_update(MobPool *pool, float dt, float px, float py, float pz,
                int is_night, const MobTerrain *terrain,
                const MobObserver *obs);

/* Swings at the closest live mob inside `reach` and the forward cone
   (dot with (sin(yaw), 0, cos(yaw)) > 0.3). Returns the damage dealt, or 0.
   A non-killing hit flinches (HURT); a kill reports through the observer. */
int mobs_player_attack(MobPool *pool, float px, float py, float pz,
                       float yaw, float reach, int damage,
                       const MobObserver *obs);

int mobs_count(const MobPool *pool);
const Mob *mobs_at(const MobPool *pool, int index); /* NULL if invalid/dead */

#endif
