/* Mob 3D model: animation states and visual/collision consistency.
 *
 * Through the real draw (voxel_renderer_draw) on a minimal flat arena:
 *   - IDLE renders deterministically (same frame twice);
 *   - WALK changes the silhouette (two walk phases differ);
 *   - HURT flashes (differs from IDLE at the same spot);
 *   - ATTACK raises the zombie's arms (differs from IDLE);
 *   - a dead mob draws nothing.
 * Plus a pure check that every model's rest bounds sit on the feet plane,
 * stay under the collision height, and keep the footprint within the
 * collider + 0.20 (protruding parts: snout, reach arms).
 */
#include "fbdev.h"
#include "game.h"
#include "mob_model.h"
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
#define ARENA 16
#define FLOOR 3
#define CLEAR_TOP 32
#define CAM_X 8.5f
#define CAM_Z 8.5f
#define MOB_X 12.5f
#define CAM_YAW 1.5707963f /* forward = +x */

static void render_frame(const Game *game, Fbdev *fb) {
    memset(fb->pixels, 0, (size_t)fb->width * (size_t)fb->height *
                              sizeof(uint32_t));
    voxel_renderer_draw(fb, game);
}

static int frame_diff(const Fbdev *a, const Fbdev *b) {
    int n = 0;
    const size_t total = (size_t)a->width * (size_t)a->height;
    for (size_t i = 0; i < total; ++i)
        if (a->pixels[i] != b->pixels[i]) ++n;
    return n;
}

static void arena_build(Game *game) {
    game->x = CAM_X;
    game->y = (float)FLOOR + PLAYER_EYE_HEIGHT;
    game->z = CAM_Z;
    game->yaw = CAM_YAW;
    game->pitch = 0.0f;
    game->target_x = -1;
    game->target_y = -1;
    game->target_z = -1;
    game->mining_progress = 0.0f;
    game->head_in_water = 0;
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
    memset(&game->mobs, 0, sizeof(game->mobs));
}

/* One mob, side-on to the camera (yaw 0 faces +z), in the given AI state. */
static void place_state(Game *game, uint8_t kind, uint8_t ai, float timer) {
    memset(&game->mobs, 0, sizeof(game->mobs));
    mob_setup(&game->mobs.mobs[0], kind, MOB_X, (float)FLOOR, CAM_Z);
    game->mobs.mobs[0].ai_state = ai;
    game->mobs.mobs[0].state_timer = timer;
    game->mobs.mobs[0].yaw = 0.0f;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("mob-anim check could not load atlas\n", stderr);
        return 3;
    }
    /* --- visual/collision consistency (no renderer needed) -------------- */
    {
        const struct {
            uint8_t kind;
            float w, h;
        } kinds[5] = {
            {MOB_KIND_PIG, MOB_PIG_WIDTH, MOB_PIG_HEIGHT},
            {MOB_KIND_SHEEP, MOB_SHEEP_WIDTH, MOB_SHEEP_HEIGHT},
            {MOB_KIND_ZOMBIE, MOB_ZOMBIE_WIDTH, MOB_ZOMBIE_HEIGHT},
            {MOB_KIND_GHAST, MOB_GHAST_WIDTH, MOB_GHAST_HEIGHT},
            {MOB_KIND_ZOMBIE_PIGMAN, MOB_PIGMAN_WIDTH, MOB_PIGMAN_HEIGHT},
        };
        for (int i = 0; i < 5; ++i) {
            float minx, miny, minz, maxx, maxy, maxz;
            mob_model_bounds(kinds[i].kind, &minx, &miny, &minz, &maxx,
                             &maxy, &maxz);
            CHECK(miny == 0.0f); /* feet planted, never floating or sunk */
            CHECK(maxy <= kinds[i].h + 0.05f);
            CHECK(minx >= -(kinds[i].w * 0.5f) - 0.20f);
            CHECK(maxx <= (kinds[i].w * 0.5f) + 0.20f);
            CHECK(minz >= -(kinds[i].w * 0.5f) - 0.20f);
            CHECK(maxz <= (kinds[i].w * 0.5f) + 0.20f);
        }
    }
    Fbdev fb = {0};
    Fbdev other = {0};
    fb.width = other.width = WIDTH;
    fb.height = other.height = HEIGHT;
    const size_t pixels = (size_t)WIDTH * HEIGHT;
    fb.pixels = (uint32_t *)calloc(pixels, sizeof(uint32_t));
    other.pixels = (uint32_t *)calloc(pixels, sizeof(uint32_t));
    if (!fb.pixels || !other.pixels) {
        free(fb.pixels);
        free(other.pixels);
        return 4;
    }
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) {
        free(fb.pixels);
        free(other.pixels);
        return 5;
    }
    voxel_renderer_set_ray_budget(2000, 64.0f, 32.0f);
    arena_build(&game);

    /* --- IDLE is deterministic ---------------------------------------- */
    place_state(&game, MOB_KIND_PIG, MOB_AI_IDLE, 0.0f);
    render_frame(&game, &fb);
    render_frame(&game, &other);
    CHECK(frame_diff(&fb, &other) == 0);

    /* --- hides have grain, not flat fills ------------------------------ */
    /* A flat-shaded model paints each face one colour: the whole pig is at
       most ~10 distinct values (3 parts x shade levels + eyes). The
       procedural hide multiplies every face (2 tones x speckle x shades),
       so the same silhouette carries dozens. Counting distinct mob-owned
       values (masked by the empty frame — the terrain has grain of its
       own) separates the two with a wide margin, and determinism above
       proves the grain is stable, not noise. */
    {
        memset(&game.mobs, 0, sizeof(game.mobs));
        render_frame(&game, &other);
        place_state(&game, MOB_KIND_PIG, MOB_AI_IDLE, 0.0f);
        render_frame(&game, &fb);
        uint32_t distinct[256];
        int n = 0;
        for (size_t i = 0; i < pixels; ++i) {
            if (fb.pixels[i] == other.pixels[i]) continue;
            int seen = 0;
            for (int j = 0; j < n; ++j)
                if (distinct[j] == fb.pixels[i]) seen = 1;
            if (!seen) {
                if (n < 256) distinct[n++] = fb.pixels[i];
                else ++n;
            }
        }
        CHECK(n >= 12);
    }

    /* --- WALK moves parts, not just pixels ---------------------------- */
    place_state(&game, MOB_KIND_PIG, MOB_AI_WANDER, 0.0f);
    render_frame(&game, &fb);
    place_state(&game, MOB_KIND_PIG, MOB_AI_WANDER, 0.5f);
    render_frame(&game, &other);
    CHECK(frame_diff(&fb, &other) > 5);

    /* --- HURT flashes -------------------------------------------------- */
    place_state(&game, MOB_KIND_ZOMBIE, MOB_AI_IDLE, 0.0f);
    render_frame(&game, &fb);
    place_state(&game, MOB_KIND_ZOMBIE, MOB_AI_HURT, 0.2f);
    render_frame(&game, &other);
    CHECK(frame_diff(&fb, &other) > 50);

    /* --- ATTACK raises the arms --------------------------------------- */
    place_state(&game, MOB_KIND_ZOMBIE, MOB_AI_IDLE, 0.0f);
    render_frame(&game, &fb);
    place_state(&game, MOB_KIND_ZOMBIE, MOB_AI_ATTACK, 0.1f);
    render_frame(&game, &other);
    CHECK(frame_diff(&fb, &other) > 20);

    /* --- dead mobs draw nothing --------------------------------------- */
    memset(&game.mobs, 0, sizeof(game.mobs));
    render_frame(&game, &other);
    place_state(&game, MOB_KIND_SHEEP, MOB_AI_IDLE, 0.0f);
    game.mobs.mobs[0].alive = 0;
    render_frame(&game, &fb);
    CHECK(frame_diff(&fb, &other) == 0);

    voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
    game_free(&game);
    free(fb.pixels);
    free(other.pixels);
    voxel_renderer_shutdown();
    (void)printf("all mob anim checks passed\n");
    return 0;
}
