/* Cost of the new systems (audit §10): measure before optimising.
 *
 * Report-only. Prints one table of host costs for the pieces this phase added
 * — mob simulation (AI + collision + gravity + LOS), the spawner, the falling
 * drops, entity and interface rendering, the inventory pool and the audio
 * events — and exits 0 whatever the numbers say. Host milliseconds are not
 * device milliseconds, and a phase whose brief is "measure first" must not
 * gate a change on a desktop's clock.
 *
 * The simulation half runs the real mobs module on a synthetic flat world and
 * the real item pool through game_update; the rendering half draws the real
 * 240x240 frame and reports the delta between configurations, so each line is
 * an attributable cost rather than a whole-frame number.
 */
#include "audio.h"
#include "fbdev.h"
#include "game.h"
#include "mobs.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WIDTH 240
#define HEIGHT 240
#define ARENA 16
#define FLOOR 5
#define CLEAR_TOP 32
#define CAM_X 2.5f
#define CAM_Z 8.5f
#define CAM_EYE (FLOOR + PLAYER_EYE_HEIGHT)

/* A sub-millisecond clock, portable across the Windows and Linux builds:
   clock() has 1 ms granularity on Windows, which cannot resolve any of the
   per-update costs this tool exists to report. */
static double now_ms(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}

/* --- Synthetic worlds for the mob simulation ---------------------------- */

static int flat_solid(void *ctx, int x, int y, int z) {
    (void)ctx;
    (void)x;
    (void)z;
    return y <= 0 ? 1 : 0;
}

/* A wall the walkers keep bumping into: this is the collision-cost arm. */
static int wall_solid(void *ctx, int x, int y, int z) {
    (void)ctx;
    (void)z;
    if (y <= 0) return 1;
    if (x == 4 && y >= 1 && y <= 3) return 1;
    return 0;
}

/* Mirrors game_mob_los's rule (0.25-block samples, first solid full cube
   blocks), so the pure-module arm prices the same walk the shipping game
   does. The synthetic world is open air above y = 0, so the verdict is always
   visible; the work is the loop. */
static int sampling_los(void *ctx, float x0, float y0, float z0, float x1,
                        float y1, float z1) {
    (void)ctx;
    const float dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!(dist > 0.001f)) return 1;
    int steps = (int)(dist / 0.25f) + 1;
    if (steps > 256) steps = 256;
    for (int i = 1; i < steps; ++i) {
        const float t = (float)i / (float)steps;
        if (y0 + dy * t <= 0.0f) return 0;   /* the flat world's ground */
    }
    return 1;
}

/* Fills the pool with `count` zombies spread around the player: the near half
   chases (LOS clear), the far half wanders, so the measured mix matches a
   populated world instead of the cheapest possible state. */
static void fill_pool(MobPool *pool, int count) {
    mobs_init(pool, 0x51ed2701u);
    for (int i = 0; i < count && i < MOB_LIMIT; ++i) {
        const float angle = (float)i * 0.7f;
        const float dist = (i % 2 == 0) ? 6.0f + (float)(i % 5) : 20.0f;
        mob_setup(&pool->mobs[i], MOB_KIND_ZOMBIE,
                  sinf(angle) * dist, 1.0f, cosf(angle) * dist);
    }
}

/* Measurement shape shared by every arm: BATCHES batches of `iterations`
   calls, reporting the best batch's per-call time. Host scheduling only ever
   adds time, so the minimum is the stable estimator; the population check
   keeps the label honest when a walker despawns or the spawner adds one. */
#define BATCHES 10

/* Milliseconds per mobs_update call, best batch. */
static double mob_sim_ms(int count, int iterations, int walled, int with_los) {
    MobPool pool;
    fill_pool(&pool, count);
    const MobObserver observer = {sampling_los, NULL, NULL, NULL,
                                 NULL, NULL, NULL, NULL,
                                 NULL, NULL, NULL, NULL,
                                   NULL, NULL, NULL, NULL};
    const MobSolidFn solid = walled ? wall_solid : flat_solid;
    /* mobs_update takes the terrain bundle, not a bare solid callback. */
    const MobTerrain terrain = {solid, NULL, NULL, NULL,
                                NULL, NULL, NULL, NULL};
    const MobObserver *obs = with_los ? &observer : NULL;
    double best = 1.0e30;
    for (int batch = 0; batch < BATCHES; ++batch) {
        const double t0 = now_ms();
        for (int i = 0; i < iterations; ++i) {
            (void)mobs_update(&pool, 0.05f, 0.0f, 1.0f, 0.0f, 1, &terrain,
                              obs);
            if (mobs_count(&pool) != count) fill_pool(&pool, count);
        }
        const double ms = (now_ms() - t0) / (double)iterations;
        if (ms < best) best = ms;
    }
    return best;
}

/* --- Staged world for the rendering and drop measurements ---------------- */

static void arena_reset(Game *game) {
    game->x = CAM_X;
    game->y = CAM_EYE;
    game->z = CAM_Z;
    game->yaw = 1.5707963f;   /* forward = +x */
    game->pitch = 0.0f;
    game->grounded = 1;
    world_request_window(game->world, 0, 0);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) break;
    }
    for (int z = 0; z < ARENA; ++z) {
        for (int x = 0; x < ARENA; ++x) {
            (void)game_set_block(game, x, 0, z, BLOCK_BEDROCK);
            for (int y = 1; y <= FLOOR - 1; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_STONE);
            for (int y = FLOOR; y <= CLEAR_TOP; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_AIR);
        }
    }
}

static void render_frame(const Game *game, Fbdev *fb) {
    memset(fb->pixels, 0, (size_t)fb->width * (size_t)fb->height *
                              sizeof(uint32_t));
    voxel_renderer_draw(fb, game);
}

/* 24 zombies in front of the camera, all inside the fog. */
static void place_frame_mobs(Game *game) {
    memset(&game->mobs, 0, sizeof(game->mobs));
    for (int i = 0; i < MOB_LIMIT; ++i) {
        const float x = CAM_X + 3.0f + (float)(i % 6) * 1.4f;
        const float z = CAM_Z - 3.0f + (float)(i / 6) * 2.0f;
        mob_setup(&game->mobs.mobs[i], MOB_KIND_ZOMBIE, x, FLOOR, z);
    }
}

/* Every drop slot alive in front of the camera. */
static void place_frame_drops(Game *game) {
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        ItemEntity *item = &game->items[i];
        memset(item, 0, sizeof(*item));
        item->x = CAM_X + 2.0f + (float)(i % 8) * 1.2f;
        item->y = (float)FLOOR + 0.2f;
        item->z = CAM_Z - 3.0f + (float)(i / 8) * 1.3f;
        item->kind = RECIPE_BLOCK;
        item->id = BLOCK_DIRT;
        item->count = 1;
        item->alive = 1;
        item->pickup_delay = 1.0f;
    }
    game->item_count = ITEM_ENTITY_LIMIT;
}

static void clear_frame_entities(Game *game) {
    memset(&game->mobs, 0, sizeof(game->mobs));
    memset(game->items, 0, sizeof(game->items));
    game->item_count = 0;
    game->inventory_open = 0;
}

/* Milliseconds per game_update call with `drops` item entities alive, best
   batch. */
static double drop_sim_ms(Game *game, int drops, int iterations) {
    double best = 1.0e30;
    for (int batch = 0; batch < BATCHES; ++batch) {
        clear_frame_entities(game);
        place_frame_drops(game);
        for (int i = drops; i < ITEM_ENTITY_LIMIT; ++i)
            game->items[i].alive = 0;
        const double t0 = now_ms();
        for (int i = 0; i < iterations; ++i) game_update(game, 0, 0, 0.05f);
        const double ms = (now_ms() - t0) / (double)iterations;
        if (ms < best) best = ms;
    }
    clear_frame_entities(game);
    return best;
}

/* One frame with the requested configuration staged before the clock starts,
   so the number is the draw, not the staging. */
static double draw_arm(Game *game, Fbdev *fb, int arm) {
    clear_frame_entities(game);
    if (arm == 1) {
        place_frame_mobs(game);
    } else if (arm == 2) {
        place_frame_drops(game);
    } else if (arm == 3) {
        game->inventory_open = 1;
        game->inventory_tab = INVENTORY_TAB_INVENTORY;
    }
    const double t0 = now_ms();
    render_frame(game, fb);
    return now_ms() - t0;
}

/* Nanoseconds per inv_add of one block: the empty arm lands in the first
   slot, the full arm scans all 36 and hands the leftover back — the pickup
   overflow path. */
static double inventory_add_ns(int fill_slots) {
    InvSlot slots[INV_SLOT_LIMIT];
    memset(slots, 0, sizeof(slots));
    for (int i = 0; i < fill_slots && i < INV_SLOT_LIMIT; ++i)
        (void)inv_add(slots, RECIPE_BLOCK, (uint8_t)(1 + i), 99, 99u);
    const int iterations = 1000000;
    unsigned sink = 0;
    const double t0 = now_ms();
    for (int i = 0; i < iterations; ++i)
        sink += inv_add(slots, RECIPE_BLOCK, BLOCK_STONE, 1, 99u);
    const double ns = (now_ms() - t0) * 1.0e6 / (double)iterations;
    if (sink == 0xffffffffu) (void)printf("");
    return ns;
}

/* Milliseconds per game_update with `count` zombies in the arena — the
   shipping path, including the real world-read LOS. Night keeps the zombies
   from despawning in the daylight. The empty arm clears the pool every call:
   the shipping spawner fills it within seconds, and an empty-pool label has
   to mean an empty pool. */
static double mob_game_ms(Game *game, int count, int iterations) {
    double best = 1.0e30;
    for (int batch = 0; batch < BATCHES; ++batch) {
        clear_frame_entities(game);
        for (int i = 0; i < count && i < MOB_LIMIT; ++i) {
            mob_setup(&game->mobs.mobs[i], MOB_KIND_ZOMBIE,
                      CAM_X + 3.0f + (float)(i % 6) * 1.4f, (float)FLOOR,
                      CAM_Z - 3.0f + (float)(i / 6) * 2.0f);
        }
        game->day_phase = 0.8f;   /* night, per game_is_night's own rule */
        const double t0 = now_ms();
        for (int i = 0; i < iterations; ++i) {
            game_update(game, 0, 0, 0.05f);
            if (count == 0) memset(&game->mobs, 0, sizeof(game->mobs));
        }
        const double ms = (now_ms() - t0) / (double)iterations;
        if (ms < best) best = ms;
        if (getenv("MINENANO_MOB_COST_TRACE"))
            fprintf(stderr, "  [game arm %2d] alive at end %d\n", count,
                    mobs_count(&game->mobs));
    }
    clear_frame_entities(game);
    return best;
}

static double audio_event_us(int events) {
    const double t0 = now_ms();
    for (int i = 0; i < events; ++i)
        minenano_audio_event(MINENANO_SOUND_PICKUP + (i & 3));
    return (now_ms() - t0) * 1000.0 / (double)events;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("usage: mob_cost <atlas.ppm>\n", stderr);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("mob cost could not load atlas\n", stderr);
        return 3;
    }
    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels = (uint32_t *)calloc((size_t)WIDTH * HEIGHT, sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) {
        free(fb.pixels);
        return 5;
    }

    printf("== Minenano system cost — DESKTOP HOST, not the RG Nano ==\n");
    printf("frame %dx%d | default render-distance preset | timespec clock\n",
           WIDTH, HEIGHT);

    /* --- Mob simulation ------------------------------------------------ */
    printf("\n-- mob simulation (mobs_update, dt 0.05 s) --\n");
    static const int counts[] = {0, 6, 12, 24};
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i) {
        const int count = counts[i];
        const int iterations = count == 0 ? 20000 : 2000;
        const double ms = mob_sim_ms(count, iterations, 0, 1);
        printf("  %2d mobs, flat world, LOS      : %8.3f ms/call", count, ms);
        if (count > 0)
            printf("  (%6.2f us/mob)", ms * 1000.0 / (double)count);
        printf("\n");
    }
    printf("  24 mobs, flat world, no LOS    : %8.3f ms/call\n",
           mob_sim_ms(24, 2000, 0, 0));
    printf("  24 mobs, walled world (bumping): %8.3f ms/call\n",
           mob_sim_ms(24, 2000, 1, 1));

    /* --- The shipping path: game_update with real LOS ------------------- */
    arena_reset(&game);
    printf("\n-- mobs through the game (arena, real world LOS) --\n");
    const double game0 = mob_game_ms(&game, 0, 1000);
    const double game24 = mob_game_ms(&game, MOB_LIMIT, 1000);
    printf("  update,  0 mobs               : %8.3f ms/call\n", game0);
    printf("  update, %2d mobs               : %8.3f ms/call"
           "  (delta %+.3f, %+.2f us/mob)\n", MOB_LIMIT, game24,
           game24 - game0,
           (game24 - game0) * 1000.0 / (double)MOB_LIMIT);

    /* --- Drops in the world -------------------------------------------- */
    printf("\n-- drops (game_update, dt 0.05 s) --\n");
    const double drops0 = drop_sim_ms(&game, 0, 1000);
    const double drops64 = drop_sim_ms(&game, ITEM_ENTITY_LIMIT, 1000);
    printf("  update, 0 drops               : %8.3f ms/call\n", drops0);
    printf("  update, %d drops              : %8.3f ms/call"
           "  (delta %+.3f)\n", ITEM_ENTITY_LIMIT, drops64, drops64 - drops0);

    /* --- Frames -------------------------------------------------------- */
    printf("\n-- 240x240 frames (voxel_renderer_draw) --\n");
    printf("   arm                          |      best |      mean |    delta\n");
    enum { ARM_COUNT = 4 };
    const int rounds = 25;
    double best[ARM_COUNT], total[ARM_COUNT];
    for (int a = 0; a < ARM_COUNT; ++a) {
        best[a] = 1.0e30;
        total[a] = 0.0;
    }
    /* Interleaved rounds: every round draws all four arms, so host drift and
       thermal state land on all of them equally. Best-of-N per arm is the
       cost; the mean is kept beside it so a noisy arm is visible. */
    for (int r = 0; r < rounds; ++r) {
        for (int a = 0; a < ARM_COUNT; ++a) {
            const double ms = draw_arm(&game, &fb, a);
            if (ms < best[a]) best[a] = ms;
            total[a] += ms;
        }
    }
    printf("  baseline (no mobs, no drops)  | %9.3f | %9.3f |        -\n",
           best[0], total[0] / (double)rounds);
    printf("  + %2d mobs                    | %9.3f | %9.3f | %+7.3f\n",
           MOB_LIMIT, best[1], total[1] / (double)rounds, best[1] - best[0]);
    printf("  + %2d ground drops            | %9.3f | %9.3f | %+7.3f\n",
           ITEM_ENTITY_LIMIT, best[2], total[2] / (double)rounds,
           best[2] - best[0]);
    printf("  inventory open                | %9.3f | %9.3f | %+7.3f\n",
           best[3], total[3] / (double)rounds, best[3] - best[0]);
    clear_frame_entities(&game);

    /* --- Inventory pool and audio -------------------------------------- */
    printf("\n-- inventory pool, audio --\n");
    printf("  inv_add(1), empty pool        : %8.2f ns/op\n",
           inventory_add_ns(0));
    printf("  inv_add(1), full 36-slot pool : %8.2f ns/op\n",
           inventory_add_ns(INV_SLOT_LIMIT));
    printf("  audio event, SOUND OFF        : %8.3f us/event\n",
           audio_event_us(200000));
    minenano_audio_init();
    minenano_audio_set_enabled(1);
    printf("  audio event, enabled          : %8.3f us/event"
           "  (device available: %d — host has no /dev/dsp)\n",
           audio_event_us(200000), minenano_audio_available());
    minenano_audio_set_enabled(0);
    minenano_audio_shutdown();

    printf("\nDESKTOP NUMBERS. Nothing here is a device measurement or a gate.\n");
    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    return 0;
}
