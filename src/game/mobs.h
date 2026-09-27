#ifndef MINENANO_MOBS_H
#define MINENANO_MOBS_H

#include <stdint.h>

/* Deterministic mob simulation.

   The game layer owns nothing about mob behaviour: it hands this module a
   callback table for the world it lives in and the player it interacts with,
   and gets back a pool it can iterate. That keeps the module linkable on its
   own (`tests/test_mobs.c` links nothing but it) and keeps every random
   decision out of the renderer and the save path.

   Rules the callers can rely on:
   - no allocation, no `rand()`, no `time()`: the same seed and the same
     update sequence produce byte-identical mobs, so a test can predict them;
   - the pool is fixed, so a busy world never grows and the RG Nano never
     allocates per frame;
   - `mobs_update`/`mobs_try_spawn` are NULL-safe and safe with dt == 0. */

#define MOB_POOL_LIMIT 24

enum {
    MOB_NONE = 0,
    /* Passive. Order matters: spawning picks a type by offset from these. */
    MOB_PIG, MOB_COW, MOB_SHEEP, MOB_CHICKEN,
    /* Hostile. Two families of four: MOB_PASSIVE_FIRST and MOB_HOSTILE_FIRST
       head them, and a spawn picks one of the four by its own hash bits. */
    MOB_ZOMBIE, MOB_SKELETON, MOB_CREEPER, MOB_SPIDER,
    MOB_TYPE_COUNT
};
#define MOB_PASSIVE_FIRST MOB_PIG
#define MOB_HOSTILE_FIRST MOB_ZOMBIE

#define MOB_FLAG_ALIVE    0x1u
#define MOB_FLAG_GROUNDED 0x2u
#define MOB_FLAG_HOSTILE  0x4u

typedef struct {
    float x, y, z;        /* feet position, world blocks */
    float vx, vy, vz;
    float yaw;
    float health;
    float age;
    float hurt_timer;     /* > 0 while the hurt flash lasts */
    float ai_timer;       /* hostile contact cooldown, >= 1 s */
    float wander_timer;   /* passive: seconds until the next decision */
    float move_speed;     /* current horizontal speed (0 = standing still) */
    float anim;           /* walk phase for the renderer, cosmetic only */
    uint8_t type;         /* MOB_* */
    uint8_t flags;        /* MOB_FLAG_* */
    uint8_t reserved0, reserved1;
} Mob;

/* The world, as this module needs to know it. Every callback may be NULL, in
   which case the corresponding behaviour degrades instead of crashing. */
typedef struct {
    void *ctx;
    /* 1 when the cell blocks a mob body. */
    int (*solid_at)(void *ctx, int x, int y, int z);
    /* 1 when the cell is space a mob may occupy (never a solid or outside). */
    int (*free_at)(void *ctx, int x, int y, int z);
    /* 0..15 skylight+blocklight at a cell, used for the spawn rules. */
    int (*light_at)(void *ctx, int x, int y, int z);
    /* Surface height in blocks at (x,z) a mob can stand on, measured from
       `from_y` upward-then-downward; outside the world returns a large
       negative number so nothing spawns there. */
    int (*ground_y)(void *ctx, float x, float z, float from_y);
    /* Player feet position. */
    float player_x, player_y, player_z;
    /* Fired when a hostile reaches the player; `amount` is whole health
       points. Returning 0 lets a caller refuse damage (e.g. creative). */
    int (*damage_player)(void *ctx, int amount);
    /* Fired exactly once per death, so the game can spawn the drops. */
    void (*on_death)(void *ctx, uint8_t mob_type, float x, float y, float z);
} MobContext;

typedef struct {
    Mob mobs[MOB_POOL_LIMIT];
    uint32_t spawn_cursor;  /* advances per spawn attempt, feeds the hash */
} MobPool;

void mobs_init(MobPool *pool);

/* Advances every alive mob one step: gravity and step-up, passive wandering,
   hostile pursuit, contact damage on cooldown, hurt/age timers, despawn. */
void mobs_update(MobPool *pool, const MobContext *ctx, float dt);

/* Tries up to `attempts` deterministic spawns around the player. Passive mobs
   need light >= 8; hostiles need a dark cell (`light <= 7`) or `is_night`,
   which is what the era does. Never overflows the pool and never spawns inside
   a block or outside the world (both are rejected by `free_at`/`ground_y`). */
void mobs_try_spawn(MobPool *pool, const MobContext *ctx, uint32_t seed,
                    int is_night, int attempts);

/* Slot of the nearest alive mob within `reach` horizontal blocks of the player,
   or -1 when the player has nothing in front of them. The distance test carries
   the module's own vertical window, so a mob two floors below is out of reach.

   Query and effect are separate on purpose: the caller asks *who* is within
   reach, decides whether that swing is honest (the game checks its own line of
   sight, which this module cannot — it does not own the world), and only then
   calls `mobs_damage_slot`. */
int mobs_nearest_within(const MobPool *pool, const MobContext *ctx, float reach);

/* Damages the mob in `slot` by `damage` whole health points; returns 1 when a
   living mob was hit and 0 for an empty or dead slot. A mob at or below zero
   health fires `on_death` exactly once and stops being alive. */
int mobs_damage_slot(MobPool *pool, const MobContext *ctx, int slot,
                     int damage);

/* 1 when the pool holds at least one alive mob of that type. */
int mobs_alive_count(const MobPool *pool, uint8_t type);

#endif /* MINENANO_MOBS_H */
