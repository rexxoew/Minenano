/* Mob rendering under occlusion (audit §6).
 *
 * The cases the phase brief names, driven through the real draw
 * (voxel_renderer_draw) on a synthetic arena:
 *   - a mob on open ground above the terrain shows;
 *   - a mob in a roofed pocket (cave) shows;
 *   - a mob whose feet ray is blocked by the step edge but whose head ray
 *     clears it shows (partial occlusion);
 *   - a mob behind a full wall hides;
 *   - a mob buried in rock (below the terrain) hides;
 *   - with two mobs on one screen column, the nearer one owns the shared
 *     pixels — and the frame is identical whichever pool index each mob
 *     sits in (depth order, never pool order).
 *
 * The verdict is not eyeballed: each case renders the same frame with and
 * without the mob and counts the mob's flat billboard colours, so whatever
 * the world or the HUD happened to paint in those colours subtracts out.
 * The obscured cases additionally assert the two rays the renderer actually
 * uses (feet and head, with its own 0.3-block tolerance) are blocked or
 * clear, so the pixel result and the rule behind it are pinned together.
 */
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

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define WIDTH 240
#define HEIGHT 240

/* Arena geometry in blocks: solid cells 1..FLOOR-1, air from FLOOR up, so the
   walkable floor top is y = FLOOR. The camera stands on a one-block platform
   on its side, which is what turns the wall at WALL_X into a step edge. */
#define ARENA 16
#define FLOOR 5
#define CLEAR_TOP 32
#define PLATFORM_X0 4
#define PLATFORM_X1 9
#define PLATFORM_Z0 4
#define PLATFORM_Z1 12
#define WALL_X 10
#define WALL_Z0 7
#define WALL_Z1 9
#define ROOF_Y 12
#define CAM_X 8.5f
#define CAM_Z 8.5f
#define MOB_X 13.5f
#define NEAR_MOB_X 11.5f
#define FAR_MOB_X 14.5f
#define PLATFORM_EYE (FLOOR + 1.0f + PLAYER_EYE_HEIGHT)
#define GROUND_EYE (FLOOR + PLAYER_EYE_HEIGHT)
#define CAM_YAW 1.5707963f   /* forward = +x */

/* The mob billboard's flat era colours (draw_mobs); unique to mobs in the
   frame, and the baseline subtraction below tolerates any accidental match. */
#define PIG_BODY 0xe59aaeu
#define PIG_HEAD 0xf2c2ceu
#define SHEEP_BODY 0xdcdcd2u
#define SHEEP_HEAD 0x8a8a82u
#define ZOMBIE_BODY 0x567e3eu
#define ZOMBIE_HEAD 0x6e9a4eu

/* Scene F geometry, verified per-render below rather than trusted: at these
   depths both billboards project onto screen column 120, the near pig covers
   rows 141..164 and the far sheep rows 126..142. */
#define OVERLAP_X 120
#define OVERLAP_Y 141   /* inside both: pig body over sheep head */
#define SHEEP_ONLY_X 120
#define SHEEP_ONLY_Y 130 /* inside the sheep body, above the pig */

static int count_rgb(const Fbdev *fb, uint32_t rgb) {
    int count = 0;
    const size_t total = (size_t)fb->width * (size_t)fb->height;
    for (size_t i = 0; i < total; ++i)
        if (fb->pixels[i] == rgb) ++count;
    return count;
}

static void mob_colors(uint8_t kind, uint32_t *body, uint32_t *head) {
    switch (kind) {
        case MOB_KIND_PIG:
            *body = PIG_BODY;
            *head = PIG_HEAD;
            break;
        case MOB_KIND_SHEEP:
            *body = SHEEP_BODY;
            *head = SHEEP_HEAD;
            break;
        default:
            *body = ZOMBIE_BODY;
            *head = ZOMBIE_HEAD;
            break;
    }
}

/* Pixels this mob contributed: its colours now minus the same colours in the
   identical scene rendered with no mobs. The renderer is deterministic, so
   the subtraction removes the world, the sky and the HUD. */
static void mob_delta(const Fbdev *fb, const Fbdev *base, uint8_t kind,
                      int *body, int *head) {
    uint32_t body_rgb = 0, head_rgb = 0;
    mob_colors(kind, &body_rgb, &head_rgb);
    *body = count_rgb(fb, body_rgb) - count_rgb(base, body_rgb);
    *head = count_rgb(fb, head_rgb) - count_rgb(base, head_rgb);
    if (*body < 0) *body = 0;
    if (*head < 0) *head = 0;
}

/* The renderer's own visibility rule for one sample point: a cast that stops
   more than 0.3 blocks short of the target is blocked by terrain. */
static int sample_blocked(const Game *game, float tx, float ty, float tz) {
    const float dx = tx - game->x;
    const float dy = ty - game->y;
    const float dz = tz - game->z;
    const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!(dist > 0.001f)) return 0;
    uint8_t block = 0;
    int axis = 0, step = 0, bx = 0, by = 0, bz = 0;
    float distance = 0.0f;
    const int hit = voxel_renderer_debug_cast(game, dx / dist, dy / dist,
                                              dz / dist, 1, &block, &axis,
                                              &step, &distance, &bx, &by,
                                              &bz);
    /* Set MINENANO_MOB_RENDER_TRACE=1 to print every visibility ray: the
       first thing to want when a case fails is where the ray stopped. */
    if (getenv("MINENANO_MOB_RENDER_TRACE"))
        fprintf(stderr,
                "ray to (%.2f,%.2f,%.2f) dist %.2f: hit %d block %u at %.2f "
                "cell (%d,%d,%d)\n",
                (double)tx, (double)ty, (double)tz, (double)dist, hit,
                (unsigned)block, (double)distance, bx, by, bz);
    if (!hit) return 0;
    return distance < dist - 0.3f;
}

static int mob_feet_blocked(const Game *game, const Mob *mob) {
    return sample_blocked(game, mob->x, mob->y + 0.1f, mob->z);
}

static int mob_head_blocked(const Game *game, const Mob *mob) {
    return sample_blocked(game, mob->x, mob->y + mob->height - 0.1f, mob->z);
}

static void render_frame(const Game *game, Fbdev *fb) {
    memset(fb->pixels, 0, (size_t)fb->width * (size_t)fb->height *
                              sizeof(uint32_t));
    voxel_renderer_draw(fb, game);
}

static void camera_at(Game *game, float x, float y);

/* Flat arena: bedrock floor, stone to FLOOR-1, air above. The camera is
   parked on it and the first chunk drained before any edit, exactly like the
   other staged-world harnesses: an edit into a chunk that is not resident
   yet would be lost. */
static void arena_reset(Game *game) {
    camera_at(game, CAM_X, GROUND_EYE);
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

static void camera_at(Game *game, float x, float y) {
    game->x = x;
    game->y = y;
    game->z = CAM_Z;
    game->yaw = CAM_YAW;
    game->pitch = 0.0f;
    game->target_x = -1;
    game->target_y = -1;
    game->target_z = -1;
    game->mining_progress = 0.0f;
    game->head_in_water = 0;
}

/* One-block step the camera side stands on. */
static void platform_build(Game *game) {
    for (int z = PLATFORM_Z0; z <= PLATFORM_Z1; ++z)
        for (int x = PLATFORM_X0; x <= PLATFORM_X1; ++x)
            (void)game_set_block(game, x, FLOOR, z, BLOCK_STONE);
}

/* Wall from the floor up to `top` (inclusive), three cells deep. */
static void wall_build(Game *game, int top) {
    for (int z = WALL_Z0; z <= WALL_Z1; ++z)
        for (int y = FLOOR; y <= top; ++y)
            (void)game_set_block(game, WALL_X, y, z, BLOCK_STONE);
}

static void roof_build(Game *game) {
    for (int z = PLATFORM_Z0; z <= PLATFORM_Z1; ++z)
        for (int x = PLATFORM_X0; x < ARENA; ++x)
            (void)game_set_block(game, x, ROOF_Y, z, BLOCK_STONE);
}

static void buried_mass_build(Game *game) {
    for (int z = WALL_Z0; z <= WALL_Z1; ++z)
        for (int x = WALL_X; x <= WALL_X + 4; ++x)
            for (int y = FLOOR; y <= FLOOR + 4; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_STONE);
}

static void clear_mobs(Game *game) {
    memset(&game->mobs, 0, sizeof(game->mobs));
}

/* One mob of `kind` at feet height y = FLOOR, placed in pool slot `index`. */
static void place_mob(Game *game, uint8_t kind, int index, float x) {
    mob_setup(&game->mobs.mobs[index], kind, x, (float)FLOOR, CAM_Z);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("mob-render check could not load atlas\n", stderr);
        return 3;
    }
    Fbdev fb = {0};
    Fbdev base = {0};
    fb.width = base.width = WIDTH;
    fb.height = base.height = HEIGHT;
    const size_t pixels = (size_t)WIDTH * HEIGHT;
    fb.pixels = (uint32_t *)calloc(pixels, sizeof(uint32_t));
    base.pixels = (uint32_t *)calloc(pixels, sizeof(uint32_t));
    if (!fb.pixels || !base.pixels) {
        free(fb.pixels);
        free(base.pixels);
        return 4;
    }
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) {
        free(fb.pixels);
        free(base.pixels);
        return 5;
    }
    /* Fog far beyond the test geometry: the mobs stand under six blocks away,
       so the fog distance must never be the reason a billboard is missing. */
    voxel_renderer_set_ray_budget(2000, 64.0f, 32.0f);

    /* --- 1: open ground above the terrain, both rays clear -------------- */
    {
        arena_reset(&game);
        platform_build(&game);
        camera_at(&game, CAM_X, PLATFORM_EYE);
        clear_mobs(&game);
        render_frame(&game, &base);
        place_mob(&game, MOB_KIND_ZOMBIE, 0, MOB_X);
        const Mob *mob = mobs_at(&game.mobs, 0);
        CHECK(mob != NULL);
        CHECK(!mob_feet_blocked(&game, mob));
        CHECK(!mob_head_blocked(&game, mob));
        render_frame(&game, &fb);
        int body = 0, head = 0;
        mob_delta(&fb, &base, MOB_KIND_ZOMBIE, &body, &head);
        CHECK(body > 100);
        CHECK(head > 20);
    }

    /* --- 2: partially occluded — feet blocked by the step edge, head ---- */
    /* --- clears it, so the body still shows ----------------------------- */
    {
        arena_reset(&game);
        platform_build(&game);
        wall_build(&game, FLOOR + 1);   /* two cells: top one block up */
        camera_at(&game, CAM_X, PLATFORM_EYE);
        clear_mobs(&game);
        render_frame(&game, &base);
        place_mob(&game, MOB_KIND_ZOMBIE, 0, MOB_X);
        const Mob *mob = mobs_at(&game.mobs, 0);
        CHECK(mob != NULL);
        /* The geometry is the test's premise: the feet ray ends in the step
           edge, the head ray passes over it. A one-ray renderer hides here. */
        CHECK(mob_feet_blocked(&game, mob));
        CHECK(!mob_head_blocked(&game, mob));
        render_frame(&game, &fb);
        int body = 0, head = 0;
        mob_delta(&fb, &base, MOB_KIND_ZOMBIE, &body, &head);
        CHECK(body > 100);
        CHECK(head > 20);
    }

    /* --- 3: fully behind a wall: both rays blocked, no pixels ----------- */
    {
        arena_reset(&game);
        platform_build(&game);
        wall_build(&game, FLOOR + 3);
        camera_at(&game, CAM_X, PLATFORM_EYE);
        clear_mobs(&game);
        render_frame(&game, &base);
        place_mob(&game, MOB_KIND_ZOMBIE, 0, MOB_X);
        const Mob *mob = mobs_at(&game.mobs, 0);
        CHECK(mob != NULL);
        CHECK(mob_feet_blocked(&game, mob));
        CHECK(mob_head_blocked(&game, mob));
        render_frame(&game, &fb);
        int body = 0, head = 0;
        mob_delta(&fb, &base, MOB_KIND_ZOMBIE, &body, &head);
        CHECK(body == 0);
        CHECK(head == 0);
    }

    /* --- 4: below the terrain — buried in rock, no pixels --------------- */
    {
        arena_reset(&game);
        platform_build(&game);
        buried_mass_build(&game);
        camera_at(&game, CAM_X, PLATFORM_EYE);
        clear_mobs(&game);
        render_frame(&game, &base);
        place_mob(&game, MOB_KIND_ZOMBIE, 0, MOB_X);
        const Mob *mob = mobs_at(&game.mobs, 0);
        CHECK(mob != NULL);
        CHECK(mob_feet_blocked(&game, mob));
        CHECK(mob_head_blocked(&game, mob));
        render_frame(&game, &fb);
        int body = 0, head = 0;
        mob_delta(&fb, &base, MOB_KIND_ZOMBIE, &body, &head);
        CHECK(body == 0);
        CHECK(head == 0);
    }

    /* --- 5: in a roofed pocket (cave): air between, so it shows --------- */
    {
        arena_reset(&game);
        platform_build(&game);
        roof_build(&game);
        camera_at(&game, CAM_X, PLATFORM_EYE);
        clear_mobs(&game);
        render_frame(&game, &base);
        place_mob(&game, MOB_KIND_SHEEP, 0, MOB_X);
        const Mob *mob = mobs_at(&game.mobs, 0);
        CHECK(mob != NULL);
        CHECK(!mob_feet_blocked(&game, mob));
        CHECK(!mob_head_blocked(&game, mob));
        render_frame(&game, &fb);
        int body = 0, head = 0;
        mob_delta(&fb, &base, MOB_KIND_SHEEP, &body, &head);
        CHECK(body > 100);
        CHECK(head > 20);
    }

    /* --- 6: two overlapping mobs resolve by depth, not by pool order ---- */
    {
        arena_reset(&game);
        camera_at(&game, CAM_X, GROUND_EYE);
        clear_mobs(&game);
        render_frame(&game, &base);

        /* Near pig alone: it owns the overlap pixel. */
        clear_mobs(&game);
        place_mob(&game, MOB_KIND_PIG, 0, NEAR_MOB_X);
        render_frame(&game, &fb);
        CHECK(fb.pixels[(size_t)OVERLAP_Y * WIDTH + OVERLAP_X] == PIG_BODY);

        /* Far sheep alone: the same pixel is its head, and its body shows a
           row above the pig's silhouette. */
        clear_mobs(&game);
        place_mob(&game, MOB_KIND_SHEEP, 0, FAR_MOB_X);
        render_frame(&game, &fb);
        CHECK(fb.pixels[(size_t)OVERLAP_Y * WIDTH + OVERLAP_X] == SHEEP_HEAD);
        CHECK(fb.pixels[(size_t)SHEEP_ONLY_Y * WIDTH + SHEEP_ONLY_X] ==
              SHEEP_BODY);

        /* Both, either index order: the nearer pig still owns the overlap
           pixel, the sheep still shows where the pig does not cover it, and
           the whole frame is identical — the painter's order is depth. */
        uint64_t frame_a = 0, frame_b = 0;
        for (int arrangement = 0; arrangement < 2; ++arrangement) {
            clear_mobs(&game);
            if (arrangement == 0) {
                place_mob(&game, MOB_KIND_PIG, 0, NEAR_MOB_X);
                place_mob(&game, MOB_KIND_SHEEP, 1, FAR_MOB_X);
            } else {
                place_mob(&game, MOB_KIND_SHEEP, 0, FAR_MOB_X);
                place_mob(&game, MOB_KIND_PIG, 1, NEAR_MOB_X);
            }
            render_frame(&game, &fb);
            CHECK(fb.pixels[(size_t)OVERLAP_Y * WIDTH + OVERLAP_X] == PIG_BODY);
            CHECK(fb.pixels[(size_t)SHEEP_ONLY_Y * WIDTH + SHEEP_ONLY_X] ==
                  SHEEP_BODY);
            uint64_t hash = UINT64_C(14695981039346656037);
            for (size_t i = 0; i < pixels; ++i) {
                hash ^= fb.pixels[i];
                hash *= UINT64_C(1099511628211);
            }
            if (arrangement == 0) frame_a = hash;
            else frame_b = hash;

            int pig_body = 0, pig_head = 0, sheep_body = 0, sheep_head = 0;
            mob_delta(&fb, &base, MOB_KIND_PIG, &pig_body, &pig_head);
            mob_delta(&fb, &base, MOB_KIND_SHEEP, &sheep_body, &sheep_head);
            CHECK(pig_body > 100);
            CHECK(pig_head > 20);
            CHECK(sheep_body > 50);
            CHECK(sheep_head > 20);
        }
        CHECK(frame_a == frame_b);
    }

    voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
    game_free(&game);
    free(fb.pixels);
    free(base.pixels);
    voxel_renderer_shutdown();
    (void)printf("all mob render checks passed\n");
    return 0;
}
