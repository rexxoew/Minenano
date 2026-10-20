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
    MOB_KIND_CREEPER,
    MOB_KIND_SKELETON,
    MOB_KIND_COW,
    MOB_KIND_CHICKEN,
    MOB_KIND_SPIDER,
    /* Nether kinds, appended so every earlier id keeps its meaning in
       tests and harnesses. The pigman is neutral (never auto-hostile);
       the ghast flies. */
    MOB_KIND_GHAST,
    MOB_KIND_ZOMBIE_PIGMAN,
    /* Slimes, appended last: big ones split into small ones, small ones
       drop slimeballs. Session-only kinds like every other body. */
    MOB_KIND_SLIME_SMALL,
    MOB_KIND_SLIME_BIG,
    MOB_KIND_COUNT
};

/* AI states. IDLE/WANDER is the passive loop; CHASE tracks a visible
   player (hostiles); ATTACK is the strike beat; HURT is the flinch
   after a non-killing hit; FLEE runs away from attacker. */
enum {
    MOB_AI_IDLE = 0,
    MOB_AI_WANDER,
    MOB_AI_CHASE,
    MOB_AI_ATTACK,
    MOB_AI_HURT,
    MOB_AI_FLEE,
    MOB_AI_COUNT
};

/* Body volumes in blocks. The renderer draws from these same numbers, so
   what collides is what is shown. Slime sizes are the era's two: a big cube
   that splits and a small one that drops. */
#define MOB_SLIME_SMALL_WIDTH 0.6f
#define MOB_SLIME_SMALL_HEIGHT 0.6f
#define MOB_SLIME_BIG_WIDTH 1.2f
#define MOB_SLIME_BIG_HEIGHT 1.2f
#define MOB_PIG_WIDTH 0.9f
#define MOB_PIG_HEIGHT 0.9f
#define MOB_SHEEP_WIDTH 0.9f
#define MOB_SHEEP_HEIGHT 1.3f
#define MOB_ZOMBIE_WIDTH 0.6f
#define MOB_ZOMBIE_HEIGHT 1.9f
#define MOB_CREEPER_WIDTH 0.6f
#define MOB_CREEPER_HEIGHT 1.7f
#define MOB_SKELETON_WIDTH 0.6f
#define MOB_SKELETON_HEIGHT 1.9f
#define MOB_COW_WIDTH 0.9f
#define MOB_COW_HEIGHT 1.3f
#define MOB_CHICKEN_WIDTH 0.4f
#define MOB_CHICKEN_HEIGHT 0.7f
#define MOB_SPIDER_WIDTH 1.4f
#define MOB_SPIDER_HEIGHT 0.9f
#define MOB_GHAST_WIDTH 4.0f
#define MOB_GHAST_HEIGHT 4.0f
#define MOB_GHAST_BLAST_RADIUS 2.0f
#define MOB_PIGMAN_WIDTH 0.6f
#define MOB_PIGMAN_HEIGHT 1.9f

typedef struct {
    float x, y, z; /* Feet position (y = bottom of the body box). */
    float vy;
    float yaw;
    float health;
    float width;  /* Full body width (x/z); half-width collides. */
    float height; /* Full body height (y). */
    float state_timer;
    float attack_cooldown;
    /* A leap's own cooldown (the spider's jump). Kept apart from
       attack_cooldown so hopping at prey and striking it are independent
       beats, and never serialized: the mob pool is session state. */
    float jump_cooldown;
    uint8_t kind;
    uint8_t alive;
    uint8_t on_ground;
    uint8_t ai_state;
    /* Born from a dungeon spawner: stays through daylight (the room is
       underground), still despawns far from the player. */
    uint8_t dungeon;
    /* Highest feet Y since leaving the ground (0 while grounded): the fall
       lands for fall_start_y - y damage like the player's own falls. Never
       serialized — the pool is session state. */
    float fall_peak;
    /* Sunburn clock (frames under open sky): hostiles burn in daylight. */
    int burn_ticks;
    /* Last visibility verdict, kept for debugging: 1 when the current
       chase target has line-of-sight, 0 otherwise. */
    uint8_t target_visible;
    /* Graph path (BFS waypoints) for chases without line-of-sight: up to 12
       cells, recomputed while blind. Cleared the moment sight returns.
       Never serialized — the pool is session state. */
    int16_t path_x[12];
    int16_t path_y[12];
    int16_t path_z[12];
    uint8_t path_n;
    uint8_t path_i;
    /* Blind-chase clock (recomputes the path) and path clock (expires it). */
    float nolos_timer;
    float path_timer;
    /* Pigman grudge: set when hurt by the player, cleared past chase range.
       A neutral body with a grudge chases like a hostile until it calms. */
    uint8_t angry;
    /* Grudge clock in seconds: an angry pigman forgives when it runs out,
       the era's 20-40 s pardon (30 here). Spiders borrow `angry` as their
       provoked flag. Session state. */
    float grudge_timer;
    /* Fuse-blind clock: a lit creeper that cannot see its target defuses
       after half a second blind. Session state. */
    float fuse_blind;
    /* --- Personality and presentation. Session state like the rest of the
       pool (never serialized); mob_setup zeroes them, so a harness that
       builds a body by hand renders and behaves exactly as before. ---- */
    /* Body turn lag: the rendered body faces yaw + turn_offset, and the
       offset eases to zero at the kind's turn rate, so a new heading reads
       as a turn instead of a snap. last_yaw detects the logic's changes. */
    float turn_offset;
    float last_yaw;
    /* Head pose relative to the body: yaw looks at a nearby player, pitch
       lowers the head to graze. Radians. */
    float head_yaw;
    float head_pitch;
    /* Red flash after any landed hit, passive or hostile. Seconds. */
    float hurt_timer;
    /* Grazing (pig, cow, sheep): stands with the head down while > 0. */
    float graze_timer;
    /* Seconds until the next idle call (oink, moo, groan...). */
    float voice_timer;
    /* Walk-cycle clock in blocks travelled: legs step with ground speed. */
    float anim_time;
    /* Panic re-heading clock: a frightened animal zigzags. */
    float turn_timer;
    /* Per-individual look, fixed at setup: sheep fleece colour, hide tint. */
    uint8_t variant;
    /* Sheep: wool cut by shears; grazing a grass block regrows it. */
    uint8_t sheared;
} Mob;

/* Natural fleece colours, picked per sheep from its variant with the era's
   odds (white dominant, greys and black uncommon, brown rare, pink very
   rare). Visual only: the block catalog has one (white) wool, so every
   fleece drops that. */
enum {
    MOB_FLEECE_WHITE = 0,
    MOB_FLEECE_LIGHT_GRAY,
    MOB_FLEECE_GRAY,
    MOB_FLEECE_BLACK,
    MOB_FLEECE_BROWN,
    MOB_FLEECE_PINK,
    MOB_FLEECE_COUNT
};
int mob_fleece(const Mob *mob);

/* Voice events, announced through the observer so the game can play the
   kind's own call positionally (mobs.c stays free of the sound table). */
enum {
    MOB_VOICE_IDLE = 0,
    MOB_VOICE_HURT,
    MOB_VOICE_DEATH,
    MOB_VOICE_COUNT
};

/* Spawning is its own object, updated separately from the pool: the pool
   simulates bodies, the spawner decides when one appears. */
typedef struct {
    float timer;
} MobSpawner;

/* Dungeon spawner blocks (generator v11): the game scans the chunks around
   the player and feeds the spawner positions it finds to mob_dungeon_tick.
   One timer per spawner, kept here so the state lives with the pool. */
#define MOB_DUNGEON_SLOTS 8
#define MOB_DUNGEON_RANGE 16.0f          /* player must be this close */
#define MOB_DUNGEON_RADIUS 4             /* spawn within this many blocks */
#define MOB_DUNGEON_BATCH_MAX 4          /* bodies per activation */
#define MOB_DUNGEON_NEARBY_MAX 6         /* live dungeon bodies near it */
#define MOB_DUNGEON_INTERVAL_MIN 10.0f   /* seconds between activations */
#define MOB_DUNGEON_INTERVAL_MAX 30.0f
typedef struct {
    int x, y, z;
    float timer;   /* seconds until the next activation */
    uint8_t used;
} MobDungeonTimer;

typedef struct {
    Mob mobs[MOB_LIMIT];
    MobSpawner spawner;
    MobDungeonTimer dungeon[MOB_DUNGEON_SLOTS];
    /* Spawner positions found around the player's chunk (scan cache). */
    int dungeon_scan_valid, dungeon_scan_cx, dungeon_scan_cz;
    int dungeon_n;
    int dungeon_pos[MOB_DUNGEON_SLOTS][3];
    uint32_t rng;
    /* Nether roster when set (the game mirrors game->dimension here):
       pigmen and ghasts instead of the overworld tables. Session state. */
    uint8_t nether;
    /* PEACEFUL difficulty when set (mirrored by the game every frame):
       hostiles never spawn and any live one vanishes, as in the era. */
    uint8_t peaceful;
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
/* Light byte at a cell ((skylight << 4) | blocklight, world.h layout), or
   -1 when unreadable. The game wires world_get_light; NULL means
   ungated (the module tests). */
typedef int (*MobLightFn)(void *ctx, int x, int y, int z);
/* Biome id at a column (BIOME_* in worldgen.h), or -1 when unreadable. NULL
   means ungated. */
typedef int (*MobBiomeFn)(void *ctx, int x, int z);
/* 1 when the cell holds water (either kind); 0 otherwise. NULL means
   unknown: falls count full damage and bodies never float, the legacy
   behavior exactly. The game wires its water test. */
typedef int (*MobWaterFn)(void *ctx, int x, int y, int z);
/* The terrain the pool asks about: the cheap cell test (spawn surfaces, the
   gravity fallback) plus the exact box test when the world has one. Light,
   biome and water ride along for the spawn rules and the swim; all NULL
   keeps the legacy behavior exactly (spawn anywhere a body fits, sink like
   a stone). Appended last so every positional initializer still compiles —
   missing tails zero-fill to NULL. */
typedef struct {
    MobSolidFn solid;
    void *solid_ctx;
    MobBoxFn box_free;   /* NULL = the cell test answers for the whole box */
    void *box_ctx;
    MobLightFn light;
    void *light_ctx;
    MobBiomeFn biome;
    void *biome_ctx;
    MobWaterFn water;
    void *water_ctx;
} MobTerrain;
/* 1 when the segment runs through passable cells only (endpoints excluded:
   the mob's eye and the player's eye are passable by construction). */
typedef int (*MobLosFn)(void *ctx, float x0, float y0, float z0, float x1,
                        float y1, float z1);
/* A kill reports which kind died and where; the game maps the kind to loot
   (mobs.c stays free of the item vocabulary). */
typedef void (*MobDropFn)(void *ctx, uint8_t mob_kind, float x, float y,
                          float z);

/* A skeleton's shot, announced at the moment the bowstring releases. mobs.c
   decides only *that* a shot is due and where it comes from; the game spawns
   the projectile and owns its flight, because the arrow pool, the collision
   rules and the player's own arrows live there. The target is the player at
   the instant of the shot, so the game can lead the aim if it wants to. */
typedef void (*MobShotFn)(void *ctx, float x, float y, float z, float tx,
                          float ty, float tz);
/* A creeper's detonation. mobs.c has already applied the blast damage to the
   player (its return value); this callback is the terrain half: remove the
   blocks inside `radius` and spawn the debris. A NULL callback leaves the
   world intact, which is what the mob unit tests use. */
typedef void (*MobExplodeFn)(void *ctx, float x, float y, float z,
                             float radius);
/* A ghast's fireball, announced at release: where it leaves from and where
   the player stood. The game owns the projectile from there (flight,
   impact, blast), like a skeleton's shot. */
typedef void (*MobFireballFn)(void *ctx, float x, float y, float z, float tx,
                              float ty, float tz);
/* A creeper's fuse lighting: fired once when a creeper close enough to the
   player enters its attack state with a fresh fuse, so the game can hiss
   before the blast. A NULL callback keeps the mob tests silent. Appended
   last for the same initializer safety. */
typedef void (*MobFuseFn)(void *ctx, float x, float y, float z);
/* A mob speaking: an idle call, a hurt cry or a death. NULL keeps the module
   tests silent. */
typedef void (*MobVoiceFn)(void *ctx, uint8_t mob_kind, uint8_t event,
                           float x, float y, float z);
/* A sheared sheep finished grazing at the cell under its feet: return 1 when
   that cell was grass and has been eaten (the game turns it to dirt), which
   regrows the wool. NULL means no sheep ever regrows. */
typedef int (*MobGrazeFn)(void *ctx, int x, int y, int z);

typedef struct {
    MobLosFn los;
    void *los_ctx;
    MobDropFn drop;
    void *drop_ctx;
    /* Appended after the original four so a three- or four-field initializer
       keeps meaning what it did (the mob tests rely on that). NULL = the
       behavior is simply absent. */
    MobShotFn shot;
    void *shot_ctx;
    MobExplodeFn explode;
    void *explode_ctx;
    /* A ghast's fireball, announced like a shot but flown and burst by the
       game (straight flight, blast on impact). Appended last for the same
       initializer safety. */
    MobFireballFn fireball;
    void *fireball_ctx;
    /* A creeper's fuse lighting, announced like a shot. Appended after the
       fireball for the same initializer safety. */
    MobFuseFn fuse;
    void *fuse_ctx;
    /* Voices and grazing, appended last for the same initializer safety. */
    MobVoiceFn voice;
    void *voice_ctx;
    MobGrazeFn graze;
    void *graze_ctx;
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

/* The kind a dungeon spawner at (x, y, z) breeds: zombie, skeleton or
   spider (the era's 2:1:1), one type per spawner, a pure function of the
   position and the seed. */
uint8_t mob_dungeon_kind(uint32_t seed, int x, int y, int z);

/* One tick of the dungeon spawner at block (sx, sy, sz): counts `dt` down
   only while the player is within MOB_DUNGEON_RANGE, and on expiry (every
   10-30 s) spawns 1..MOB_DUNGEON_BATCH_MAX bodies of the spawner's kind
   within MOB_DUNGEON_RADIUS of it, never past MOB_LIMIT and never when
   PEACEFUL. No darkness is required. Returns the number spawned. */
int mob_dungeon_tick(MobPool *pool, uint32_t seed, int sx, int sy, int sz,
                     float dt, float px, float py, float pz,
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

/* Applies `damage` to the nearest live mob whose body box comes within
   `radius` of the given world point. Projectiles know a position and a
   direction, not a swing arc, so they need this rather than the cone test
   above; a passive animal still flees and a kill still reports through the
   observer exactly like a melee kill. Returns the damage dealt (0 = nothing). */
int mobs_damage_at(MobPool *pool, float x, float y, float z, float radius,
                   int damage, const MobObserver *obs);

/* Shoves the nearest live mob in `radius` of the point away from it without
   damage, flinch or provoke. Snowballs knock without wounding. A zero push
   only reports contact, which is how a flying snowball finds flesh.
   Returns 1 on contact. */
int mobs_nudge_at(MobPool *pool, float x, float y, float z, float radius,
                  float push);

int mobs_count(const MobPool *pool);
/* 1 when a live hostile body stands within `horizontal` blocks (x/z box) and
   `vertical` blocks (feet height) of the point. The bed's refusal reads this:
   the era will not let a player sleep with a monster that close. Neutral
   kinds (the pigman) never count. */
int mobs_hostile_near(const MobPool *pool, float x, float y, float z,
                      float horizontal, float vertical);
/* Nearest live hostile body within `radius` (x/z) of the point. Writes its
   feet position and returns 1, or returns 0. The mob-damage path uses it as
   the knockback source: the hit arrives as a total from mobs_update, and the
   nearest hostile is the body that delivered it. Neutral kinds (the pigman)
   never count. */
int mobs_nearest_hostile(const MobPool *pool, float x, float z, float radius,
                         float *out_x, float *out_z);
const Mob *mobs_at(const MobPool *pool, int index); /* NULL if invalid/dead */

#endif
