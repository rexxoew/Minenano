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

/* The mob upgrade, module level: what used to be one generic body for every
   kind. Per-individual looks (fleece, tint), a panic that zigzags and
   alarms the herd, the hit flash, per-kind voices (idle, hurt, death) that
   stay near the player, body turn lag, the head that follows a nearby
   player and lowers to graze, a sheared sheep regrowing on grass, the
   chicken's glide, the slime's hop and a walk cycle driven by distance. */

static int flat_world(void *ctx, int x, int y, int z) {
    (void)ctx;
    (void)x;
    (void)z;
    return (y <= 0) ? 1 : 0;
}

static const MobTerrain flat = {flat_world, NULL, NULL, NULL, NULL,
                                NULL,       NULL, NULL, NULL, NULL};

typedef struct {
    int idle[MOB_KIND_COUNT];
    int hurt[MOB_KIND_COUNT];
    int death[MOB_KIND_COUNT];
} Voices;
static Voices heard;

static void on_voice(void *ctx, uint8_t kind, uint8_t event, float x,
                     float y, float z) {
    (void)ctx;
    (void)x;
    (void)y;
    (void)z;
    if (kind >= MOB_KIND_COUNT) return;
    if (event == MOB_VOICE_IDLE) ++heard.idle[kind];
    else if (event == MOB_VOICE_HURT) ++heard.hurt[kind];
    else if (event == MOB_VOICE_DEATH) ++heard.death[kind];
}

static int graze_answer = 1;
static int graze_calls = 0;
static int on_graze(void *ctx, int x, int y, int z) {
    (void)ctx;
    (void)x;
    (void)z;
    ++graze_calls;
    return graze_answer && y == 0;   /* the cell under the feet */
}

static MobObserver observer(void) {
    MobObserver obs;
    memset(&obs, 0, sizeof(obs));
    obs.voice = on_voice;
    obs.graze = on_graze;
    return obs;
}

/* A quiet pool: the spawner never adds bodies during these checks. */
static void quiet_pool(MobPool *pool, uint32_t seed) {
    mobs_init(pool, seed);
    pool->spawner.timer = -1.0e9f;
}

static void step(MobPool *pool, float seconds, float px, float pz,
                 const MobObserver *obs) {
    for (float t = 0.0f; t < seconds - 1.0e-4f; t += 0.05f)
        (void)mobs_update(pool, 0.05f, px, 1.0f, pz, 1, &flat, obs);
}

int main(void) {
    const MobObserver obs = observer();

    /* --- Individuals: fleeces follow the era's odds, fixed per spot ------ */
    {
        int counts[MOB_FLEECE_COUNT] = {0};
        for (int i = 0; i < 4000; ++i) {
            Mob sheep;
            mob_setup(&sheep, MOB_KIND_SHEEP, (float)(i % 97) * 3.1f, 1.0f,
                      (float)(i / 97) * 2.7f);
            ++counts[mob_fleece(&sheep)];
        }
        CHECK(counts[MOB_FLEECE_WHITE] > 2800);   /* ~82 % */
        CHECK(counts[MOB_FLEECE_WHITE] < 3700);
        CHECK(counts[MOB_FLEECE_BLACK] > 60);     /* ~5 % */
        CHECK(counts[MOB_FLEECE_GRAY] > 60);
        CHECK(counts[MOB_FLEECE_BROWN] > 20);     /* ~3 % */
        Mob a, b;
        mob_setup(&a, MOB_KIND_SHEEP, 10.0f, 1.0f, 20.0f);
        mob_setup(&b, MOB_KIND_SHEEP, 10.0f, 1.0f, 20.0f);
        CHECK(a.variant == b.variant);            /* deterministic */
        Mob pig;
        mob_setup(&pig, MOB_KIND_PIG, 10.0f, 1.0f, 20.0f);
        CHECK(mob_fleece(&pig) == MOB_FLEECE_WHITE);
        /* Variants spread: 64 pigs in a row are not one look. */
        int seen[256] = {0}, distinct = 0;
        for (int i = 0; i < 64; ++i) {
            mob_setup(&pig, MOB_KIND_PIG, (float)i * 1.7f, 1.0f, 3.0f);
            if (!seen[pig.variant]++) ++distinct;
        }
        CHECK(distinct > 20);
    }

    /* --- A struck pig panics in zigzags and alarms its herd -------------- */
    {
        MobPool pool;
        quiet_pool(&pool, 99u);
        mob_setup(&pool.mobs[0], MOB_KIND_PIG, 0.5f, 1.0f, 2.0f);
        mob_setup(&pool.mobs[1], MOB_KIND_PIG, 4.0f, 1.0f, 5.0f);    /* kin, near */
        mob_setup(&pool.mobs[2], MOB_KIND_PIG, 20.0f, 1.0f, 20.0f);  /* kin, far */
        mob_setup(&pool.mobs[3], MOB_KIND_COW, 2.0f, 1.0f, 4.0f);    /* not kin */
        memset(&heard, 0, sizeof(heard));
        /* Player at the origin, facing +z. */
        CHECK(mobs_player_attack(&pool, 0.5f, 1.0f, 0.0f, 0.0f, 4.0f, 2,
                                 &obs) == 2);
        const Mob *pig = mobs_at(&pool, 0);
        CHECK(pig->ai_state == MOB_AI_FLEE);
        CHECK(pig->hurt_timer > 0.0f);
        CHECK(heard.hurt[MOB_KIND_PIG] == 1);
        CHECK(mobs_at(&pool, 1)->ai_state == MOB_AI_FLEE);
        CHECK(mobs_at(&pool, 2)->ai_state != MOB_AI_FLEE);
        CHECK(mobs_at(&pool, 3)->ai_state != MOB_AI_FLEE);
        /* Over three seconds the heading changes several times while the
           pig still ends up farther away than it started. */
        float headings[64];
        int heading_count = 0;
        const float start_d = hypotf(pig->x - 0.5f, pig->z);
        for (int i = 0; i < 60; ++i) {
            step(&pool, 0.05f, 0.5f, 0.0f, &obs);
            int known = 0;
            for (int h = 0; h < heading_count; ++h)
                if (fabsf(headings[h] - pig->yaw) < 1.0e-4f) known = 1;
            if (!known && heading_count < 64) headings[heading_count++] = pig->yaw;
        }
        CHECK(heading_count >= 3);
        CHECK(hypotf(pig->x - 0.5f, pig->z) > start_d + 2.0f);
        CHECK(pig->hurt_timer <= 0.0f);   /* the flash has faded */
    }

    /* --- Voices: idle calls near the player, silence far, none for creepers;
           a kill cries its death once ------------------------------------ */
    {
        MobPool pool;
        quiet_pool(&pool, 7u);
        mob_setup(&pool.mobs[0], MOB_KIND_COW, 3.0f, 1.0f, 3.0f);
        mob_setup(&pool.mobs[1], MOB_KIND_CREEPER, -3.0f, 1.0f, 30.0f);
        mob_setup(&pool.mobs[2], MOB_KIND_CHICKEN, 60.0f, 1.0f, 60.0f);
        memset(&heard, 0, sizeof(heard));
        step(&pool, 60.0f, 0.0f, 0.0f, &obs);
        CHECK(heard.idle[MOB_KIND_COW] >= 2);
        CHECK(heard.idle[MOB_KIND_CREEPER] == 0);
        CHECK(heard.idle[MOB_KIND_CHICKEN] == 0);   /* out of earshot */
        Mob *cow = &pool.mobs[0];
        CHECK(cow->alive);
        cow->x = 0.5f;
        cow->z = 2.0f;
        cow->health = 1.0f;
        CHECK(mobs_player_attack(&pool, 0.5f, 1.0f, 0.0f, 0.0f, 4.0f, 5,
                                 &obs) == 5);
        CHECK(!cow->alive);
        CHECK(heard.death[MOB_KIND_COW] == 1);
        CHECK(heard.hurt[MOB_KIND_COW] == 0);
    }

    /* --- Turn lag: a new heading is worked off, not snapped -------------- */
    {
        MobPool pool;
        quiet_pool(&pool, 3u);
        Mob *cow = &pool.mobs[0];
        mob_setup(cow, MOB_KIND_COW, 0.5f, 1.0f, 30.0f);
        cow->ai_state = MOB_AI_IDLE;
        cow->state_timer = 10.0f;
        step(&pool, 0.05f, 0.0f, 0.0f, &obs);
        cow->state_timer = 10.0f;
        cow->yaw = cow->last_yaw + 2.0f;   /* the logic turns by 2 rad */
        step(&pool, 0.05f, 0.0f, 0.0f, &obs);
        CHECK(fabsf(cow->turn_offset) > 1.5f);   /* body still facing back */
        step(&pool, 1.0f, 0.0f, 0.0f, &obs);
        CHECK(fabsf(cow->turn_offset) < 1.0e-4f); /* caught up */
    }

    /* --- Head look: a calm sheep turns its head to a player beside it, and
           lets go when the player walks off ----------------------------- */
    {
        MobPool pool;
        quiet_pool(&pool, 5u);
        Mob *sheep = &pool.mobs[0];
        mob_setup(sheep, MOB_KIND_SHEEP, 0.5f, 1.0f, 0.5f);
        sheep->ai_state = MOB_AI_IDLE;
        sheep->state_timer = 100.0f;
        /* Player 3 blocks to the sheep's +x side: atan2(+x, 0) = +pi/2,
           clamped to the head limit. */
        step(&pool, 0.6f, 3.5f, 0.5f, &obs);
        CHECK(sheep->head_yaw > 0.9f);
        step(&pool, 0.8f, 30.0f, 0.5f, &obs);
        CHECK(fabsf(sheep->head_yaw) < 1.0e-4f);
    }

    /* --- Grazing: a sheared sheep regrows on grass, not elsewhere -------- */
    {
        MobPool pool;
        quiet_pool(&pool, 11u);
        Mob *sheep = &pool.mobs[0];
        mob_setup(sheep, MOB_KIND_SHEEP, 40.5f, 1.0f, 40.5f);
        sheep->sheared = 1;
        sheep->ai_state = MOB_AI_IDLE;
        sheep->state_timer = 5.0f;
        sheep->graze_timer = 0.5f;
        graze_answer = 0;   /* not grass */
        graze_calls = 0;
        step(&pool, 0.3f, 0.0f, 0.0f, &obs);
        CHECK(sheep->head_pitch > 0.3f);   /* the head went down */
        step(&pool, 0.3f, 0.0f, 0.0f, &obs);
        CHECK(graze_calls == 1);
        CHECK(sheep->sheared == 1);
        sheep->ai_state = MOB_AI_IDLE;
        sheep->state_timer = 5.0f;
        sheep->graze_timer = 0.5f;
        graze_answer = 1;   /* grass under the feet */
        step(&pool, 0.6f, 0.0f, 0.0f, &obs);
        CHECK(sheep->sheared == 0);
        /* A pause can turn into grazing on its own: some cow over a minute
           lowers its head. */
        int grazed = 0;
        quiet_pool(&pool, 1234u);
        for (int i = 0; i < 6; ++i)
            mob_setup(&pool.mobs[i], MOB_KIND_COW, 50.0f + (float)i * 6.0f,
                      1.0f, 50.0f);
        for (int t = 0; t < 1200 && !grazed; ++t) {
            step(&pool, 0.05f, 0.0f, 0.0f, &obs);
            for (int i = 0; i < 6; ++i)
                if (pool.mobs[i].graze_timer > 0.0f) grazed = 1;
        }
        CHECK(grazed);
    }

    /* --- A chicken glides down a cliff unhurt; a pig does not ------------- */
    {
        MobPool pool;
        quiet_pool(&pool, 21u);
        Mob *hen = &pool.mobs[0];
        Mob *pig = &pool.mobs[1];
        mob_setup(hen, MOB_KIND_CHICKEN, 30.5f, 12.0f, 30.5f);
        mob_setup(pig, MOB_KIND_PIG, 40.5f, 12.0f, 40.5f);
        hen->on_ground = 0;
        pig->on_ground = 0;
        float slowest = 0.0f;
        for (int t = 0; t < 200; ++t) {
            step(&pool, 0.05f, 0.0f, 0.0f, &obs);
            if (hen->vy < slowest) slowest = hen->vy;
        }
        CHECK(hen->alive && hen->on_ground);
        CHECK(fabsf(hen->health - 4.0f) < 1.0e-3f);   /* untouched */
        CHECK(slowest >= -2.5f - 1.0e-3f);
        CHECK(pig->alive && pig->health < 10.0f);       /* a pig is no bird */
    }

    /* --- A slime hops: on the ground it gathers, in the air it travels ---- */
    {
        MobPool pool;
        quiet_pool(&pool, 31u);
        Mob *slime = &pool.mobs[0];
        mob_setup(slime, MOB_KIND_SLIME_SMALL, 60.5f, 1.0f, 60.5f);
        slime->ai_state = MOB_AI_WANDER;
        slime->state_timer = 100.0f;
        int hops = 0, grounded_moves = 0;
        memset(&heard, 0, sizeof(heard));
        for (int t = 0; t < 200; ++t) {
            const float x0 = slime->x, z0 = slime->z;
            const int grounded_before = slime->on_ground;
            /* Player 30 blocks off: out of the chase, inside earshot. */
            (void)mobs_update(&pool, 0.05f, 60.5f, 1.0f, 80.5f, 1, &flat,
                              &obs);
            if (grounded_before && !slime->on_ground) ++hops;
            if (grounded_before && slime->on_ground &&
                hypotf(slime->x - x0, slime->z - z0) > 1.0e-4f)
                ++grounded_moves;
            slime->ai_state = MOB_AI_WANDER;
            slime->state_timer = 100.0f;   /* keep it wandering */
        }
        CHECK(hops >= 3);
        CHECK(grounded_moves == 0);
        CHECK(heard.idle[MOB_KIND_SLIME_SMALL] >= 2);   /* squish on landing */
    }

    /* --- The walk cycle runs on distance --------------------------------- */
    {
        MobPool pool;
        quiet_pool(&pool, 41u);
        Mob *pig = &pool.mobs[0];
        mob_setup(pig, MOB_KIND_PIG, 70.5f, 1.0f, 70.5f);
        float travelled = 0.0f;
        for (int t = 0; t < 40; ++t) {
            pig->ai_state = MOB_AI_WANDER;
            pig->state_timer = 100.0f;
            const float x0 = pig->x, z0 = pig->z;
            step(&pool, 0.05f, 0.0f, 0.0f, &obs);
            travelled += hypotf(pig->x - x0, pig->z - z0);
        }
        CHECK(travelled > 1.0f);
        CHECK(fabsf(pig->anim_time - travelled) < 1.0e-2f);
        /* Standing still adds nothing. */
        pig->ai_state = MOB_AI_IDLE;
        pig->state_timer = 100.0f;
        pig->graze_timer = 0.0f;
        const float before = pig->anim_time;
        step(&pool, 1.0f, 0.0f, 0.0f, &obs);
        CHECK(fabsf(pig->anim_time - before) < 1.0e-3f);
    }

    puts("all mob life checks passed");
    return 0;
}
