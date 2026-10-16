/* Mob 3D visual scene: the fifteen acceptance screenshots at 240x240.
 *
 * Usage: mob3d_scene <atlas> <outdir>
 * Writes mob3d-<name>.ppm (P6): pig front/side/back/threequarter, sheep,
 * zombie, zombie close-up, a close pair, partial occlusion, hidden-half,
 * behind-wall (empty), roofed shade, a mid-stride walk, ghast side and
 * pigman front. Visible shots assert a
 * pixel delta vs the empty frame; the behind-wall shot asserts none
 * (occlusion preserved by the 3D path). The threequarter + close-up pair
 * is the anti-sprite proof: orbiting the mob reveals different faces with
 * real parallax between parts, which a billboard cannot do.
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
#define CAM_YAW 1.5707963f /* forward = +x */
#define NEG_HALF_PI (-1.5707963f)

static Game game;
static Fbdev fb;
static const char *outdir;

static void render_frame(void) {
    memset(fb.pixels, 0,
           (size_t)fb.width * (size_t)fb.height * sizeof(uint32_t));
    voxel_renderer_draw(&fb, &game);
}

static void camera_at(float x, float y) {
    game.x = x;
    game.y = y;
    game.z = CAM_Z;
    game.yaw = CAM_YAW;
    game.pitch = 0.0f;
    game.target_x = -1;
    game.target_y = -1;
    game.target_z = -1;
    game.mining_progress = 0.0f;
    game.head_in_water = 0;
}

static void arena_reset(void) {
    camera_at(CAM_X, (float)FLOOR + PLAYER_EYE_HEIGHT);
    world_request_window(game.world, 0, 0);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(&game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) break;
    }
    for (int z = 0; z < ARENA; ++z) {
        for (int x = 0; x < ARENA; ++x) {
            (void)game_set_block(&game, x, 0, z, BLOCK_BEDROCK);
            for (int y = 1; y <= FLOOR - 1; ++y)
                (void)game_set_block(&game, x, y, z, BLOCK_STONE);
            for (int y = FLOOR; y <= CLEAR_TOP; ++y)
                (void)game_set_block(&game, x, y, z, BLOCK_AIR);
        }
    }
    for (int z = PLATFORM_Z0; z <= PLATFORM_Z1; ++z)
        for (int x = PLATFORM_X0; x <= PLATFORM_X1; ++x)
            (void)game_set_block(&game, x, FLOOR, z, BLOCK_STONE);
}

static void wall_build(int top) {
    for (int z = WALL_Z0; z <= WALL_Z1; ++z)
        for (int y = FLOOR; y <= top; ++y)
            (void)game_set_block(&game, WALL_X, y, z, BLOCK_STONE);
}

static void roof_build(void) {
    for (int z = PLATFORM_Z0; z <= PLATFORM_Z1; ++z)
        for (int x = PLATFORM_X0; x < ARENA; ++x)
            (void)game_set_block(&game, x, ROOF_Y, z, BLOCK_STONE);
}

static void place(uint8_t kind, int index, float x, float yaw, uint8_t ai,
                  float timer) {
    mob_setup(&game.mobs.mobs[index], kind, x, (float)FLOOR, CAM_Z);
    game.mobs.mobs[index].yaw = yaw;
    game.mobs.mobs[index].ai_state = ai;
    game.mobs.mobs[index].state_timer = timer;
}

static int write_ppm(const char *name) {
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/mob3d-%s.ppm", outdir, name);
    FILE *out = fopen(path, "wb");
    if (!out) return 1;
    (void)fprintf(out, "P6\n%d %d\n255\n", fb.width, fb.height);
    for (size_t i = 0; i < (size_t)fb.width * fb.height; ++i) {
        const unsigned char rgb[3] = {
            (unsigned char)(fb.pixels[i] >> 16),
            (unsigned char)(fb.pixels[i] >> 8),
            (unsigned char)fb.pixels[i]};
        if (fwrite(rgb, sizeof(rgb), 1, out) != 1) {
            fclose(out);
            return 1;
        }
    }
    fclose(out);
    (void)printf("wrote %s\n", path);
    return 0;
}

/* Pixels the mobs own in the current frame: render, clear the pool,
   render again, count differences. */
static int mob_bbox_x0, mob_bbox_x1, mob_bbox_y0, mob_bbox_y1;

static int mob_pixels(void) {
    static uint32_t with[WIDTH * HEIGHT];
    memcpy(with, fb.pixels, sizeof(with));
    memset(&game.mobs, 0, sizeof(game.mobs));
    render_frame();
    int n = 0;
    mob_bbox_x0 = WIDTH;
    mob_bbox_x1 = -1;
    mob_bbox_y0 = HEIGHT;
    mob_bbox_y1 = -1;
    for (int y = 0; y < HEIGHT; ++y) {
        for (int x = 0; x < WIDTH; ++x) {
            const size_t i = (size_t)y * WIDTH + (size_t)x;
            if (fb.pixels[i] == with[i]) continue;
            ++n;
            if (x < mob_bbox_x0) mob_bbox_x0 = x;
            if (x > mob_bbox_x1) mob_bbox_x1 = x;
            if (y < mob_bbox_y0) mob_bbox_y0 = y;
            if (y > mob_bbox_y1) mob_bbox_y1 = y;
        }
    }
    if (getenv("MOB3D_DEBUG"))
        (void)fprintf(stderr, "mob_pixels=%d bbox x %d..%d y %d..%d\n", n,
                      mob_bbox_x0, mob_bbox_x1, mob_bbox_y0, mob_bbox_y1);
    return n;
}

/* Ground contact, the gate that catches a mob drawn off the ground grid.

   The expected row comes from the WORLD's own projection — a pixel's ray is
   `fw + rt*Sx + up*Sy` with the 0.68 already inside rt/up
   (voxel_renderer.c:7220-7250), so a world point at camera depth `cz` whose
   height below the eye is `dy` lands at
       half_h + (0.68 * dy / cz) * (half_h / 0.68^2).
   Evaluated at the model's own NEAR face (mob_model_bounds gives the local z
   that yaw -pi/2 turns into world x), because the silhouette's lowest pixel
   belongs to the near face of the body, not to its centre plane.

   Nothing here reads mob_model's internals: a model that projects at the
   wrong scale or drifts toward the frame centre fails this instead of
   shipping as a floating sprite. Tolerance is one pixel, because the feet are
   a plane and the fill is integer. */
static int ground_contact_ok(uint8_t kind, float mob_x, float cam_x,
                             float cam_y, float feet_y) {
    float minx, miny, minz, maxx, maxy, maxz;
    mob_model_bounds(kind, &minx, &miny, &minz, &maxx, &maxy, &maxz);
    const float cz = (mob_x + minz) - cam_x;
    if (cz <= 0.5f) return 0;
    const float expected =
        (float)(HEIGHT / 2) +
        (0.68f * (cam_y - feet_y) / cz) *
            ((float)(HEIGHT / 2) / (0.68f * 0.68f));
    const int col = (mob_bbox_x0 + mob_bbox_x1) / 2;
    if (col < mob_bbox_x0 || col > mob_bbox_x1) return 0;
    (void)printf("ground contact %d: feet row %d, world says %.1f\n",
                 (int)kind, mob_bbox_y1, expected);
    return mob_bbox_y1 - (int)(expected + 0.5f) <= 1 &&
           mob_bbox_y1 - (int)(expected + 0.5f) >= -1;
}

#define PLATFORM_EYE (FLOOR + 1.0f + PLAYER_EYE_HEIGHT)

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("mob3d-scene could not load atlas\n", stderr);
        return 3;
    }
    outdir = argv[2];
    fb.width = WIDTH;
    fb.height = HEIGHT;
    fb.pixels = (uint32_t *)calloc((size_t)WIDTH * HEIGHT,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) {
        free(fb.pixels);
        return 5;
    }
    voxel_renderer_set_ray_budget(2000, 64.0f, 32.0f);

    /* 1: pig, front (facing the camera). */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_PIG, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_PIG, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("pig-front") == 0);

    /* 2: pig, side profile. */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_PIG, 0, MOB_X, 0.0f, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    /* The gate that would have caught the floating-sprite bug: the feet land
       on the ground the world draws, to the pixel. */
    CHECK(ground_contact_ok(MOB_KIND_PIG, MOB_X, CAM_X, PLATFORM_EYE,
                            (float)FLOOR));
    place(MOB_KIND_PIG, 0, MOB_X, 0.0f, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("pig-side") == 0);

    /* 3: pig, back (walking away). */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_PIG, 0, MOB_X, CAM_YAW, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_PIG, 0, MOB_X, CAM_YAW, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("pig-back") == 0);

    /* 4: sheep, side. */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_SHEEP, 0, MOB_X, 0.0f, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_SHEEP, 0, MOB_X, 0.0f, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("sheep-side") == 0);

    /* 5: zombie, front chase. */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_CHASE, 0.3f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_CHASE, 0.3f);
    render_frame();
    CHECK(write_ppm("zombie-front") == 0);

    /* 6: close pair, depth order. */
    arena_reset();
    camera_at(CAM_X, (float)FLOOR + PLAYER_EYE_HEIGHT);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_PIG, 0, 11.5f, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    place(MOB_KIND_SHEEP, 1, 14.5f, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 150);
    place(MOB_KIND_PIG, 0, 11.5f, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    place(MOB_KIND_SHEEP, 1, 14.5f, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("pair") == 0);

    /* 7: partial occlusion. The wall is TWO blocks (top at world y 7) seen
       from the platform (eye 7.62): the feet ray ends in the wall while the
       head ray clears its top edge, so the legs hide and the head shows.
       Verified by the same geometry in test_mob_render case 2 (feet blocked,
       head clear, pixels > 0). A one-block wall here would block nothing
       from this eye height and the shot would stop testing occlusion. */
    arena_reset();
    wall_build(FLOOR + 1);
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("partial") == 0);

    /* 7b: the same wall one block higher, seen from EYE LEVEL rather than
       from the platform: now every sight line to the body runs into the wall
       instead of grazing over its top edge (from PLATFORM_EYE the line to the
       head clears y=7 at x=10 and the mob is genuinely visible — geometry,
       not a renderer bug). Nothing may draw here. This is the regression gate
       for "mobs are seen through blocks". */
    arena_reset();
    wall_build(FLOOR + 1);
    camera_at(CAM_X, (float)FLOOR + PLAYER_EYE_HEIGHT);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() == 0);
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("hidden-half") == 0);

    /* 8: behind a wall (nothing draws). */
    arena_reset();
    wall_build(FLOOR + 3);
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() == 0);
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("hidden") == 0);

    /* 9: roofed shade. */
    arena_reset();
    roof_build();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_SHEEP, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_SHEEP, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("shade") == 0);

    /* 10: mid-stride walk. */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_PIG, 0, MOB_X, 0.0f, MOB_AI_WANDER, 0.5f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_PIG, 0, MOB_X, 0.0f, MOB_AI_WANDER, 0.5f);
    render_frame();
    CHECK(write_ppm("walk") == 0);

    /* 11: three-quarter view (orbiting reveals the side faces). */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_PIG, 0, MOB_X, -0.7853982f, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_PIG, 0, MOB_X, -0.7853982f, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("pig-threequarter") == 0);

    /* 12: zombie close-up (2.5 blocks: volume undeniable). */
    arena_reset();
    camera_at(11.0f, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 500);
    place(MOB_KIND_ZOMBIE, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("zombie-close") == 0);

    /* 13: ghast, side (a 4-wide flyer reads as one mass). */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_GHAST, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_GHAST, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("ghast-side") == 0);

    /* 14: zombie pigman, front (snout, ears and the gold sword). */
    arena_reset();
    camera_at(CAM_X, PLATFORM_EYE);
    memset(&game.mobs, 0, sizeof(game.mobs));
    place(MOB_KIND_ZOMBIE_PIGMAN, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(mob_pixels() > 50);
    place(MOB_KIND_ZOMBIE_PIGMAN, 0, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
    render_frame();
    CHECK(write_ppm("pigman-front") == 0);

    /* 15: a herd of individuals — natural fleeces (white, black, brown)
       and a sheared sheep, side by side. Variants are forced to the
       fleece bands so the shot does not depend on spawn spots. */
    {
        static const uint8_t variants[4] = {10u, 240u, 250u, 10u};
        static const float zs[4] = {5.5f, 7.5f, 9.5f, 11.5f};
        arena_reset();
        camera_at(CAM_X, PLATFORM_EYE);
        memset(&game.mobs, 0, sizeof(game.mobs));
        for (int i = 0; i < 4; ++i) {
            place(MOB_KIND_SHEEP, i, MOB_X, NEG_HALF_PI, MOB_AI_IDLE, 0.0f);
            game.mobs.mobs[i].z = zs[i];
            game.mobs.mobs[i].variant = variants[i];
        }
        game.mobs.mobs[3].sheared = 1;
        CHECK(mob_fleece(&game.mobs.mobs[1]) == MOB_FLEECE_BLACK);
        CHECK(mob_fleece(&game.mobs.mobs[2]) == MOB_FLEECE_BROWN);
        render_frame();
        static uint32_t herd[WIDTH * HEIGHT];
        memcpy(herd, fb.pixels, sizeof(herd));
        /* The black sheep must not paint like the white one: swap its
           fleece and the frame changes. */
        game.mobs.mobs[1].variant = 10u;
        render_frame();
        int fleece_delta = 0;
        for (size_t i = 0; i < (size_t)WIDTH * HEIGHT; ++i)
            if (fb.pixels[i] != herd[i]) ++fleece_delta;
        CHECK(fleece_delta > 30);
        memcpy(fb.pixels, herd, sizeof(herd));
        CHECK(write_ppm("herd") == 0);
    }

    /* 16: a grazing cow (head down) and a pig turning its head to the
       camera. Each pose must move pixels against the rest pose. */
    {
        arena_reset();
        camera_at(CAM_X, PLATFORM_EYE);
        memset(&game.mobs, 0, sizeof(game.mobs));
        place(MOB_KIND_COW, 0, MOB_X, 0.0f, MOB_AI_IDLE, 0.0f);
        game.mobs.mobs[0].z = 6.5f;
        place(MOB_KIND_PIG, 1, MOB_X - 1.5f, 0.0f, MOB_AI_IDLE, 0.0f);
        game.mobs.mobs[1].z = 10.5f;
        render_frame();
        static uint32_t rest[WIDTH * HEIGHT];
        memcpy(rest, fb.pixels, sizeof(rest));
        game.mobs.mobs[0].head_pitch = 0.85f;
        game.mobs.mobs[0].graze_timer = 1.0f;
        game.mobs.mobs[1].head_yaw = -1.1f;
        render_frame();
        int pose_delta = 0;
        for (size_t i = 0; i < (size_t)WIDTH * HEIGHT; ++i)
            if (fb.pixels[i] != rest[i]) ++pose_delta;
        CHECK(pose_delta > 40);
        CHECK(write_ppm("graze-look") == 0);
    }

    /* 17: the hit flash is red, on a passive animal too. */
    {
        arena_reset();
        camera_at(CAM_X, PLATFORM_EYE);
        memset(&game.mobs, 0, sizeof(game.mobs));
        place(MOB_KIND_PIG, 0, MOB_X, 0.0f, MOB_AI_FLEE, 2.0f);
        game.mobs.mobs[0].anim_time = 0.0f;
        game.mobs.mobs[0].hurt_timer = 0.3f;
        render_frame();
        int red = 0;
        for (size_t i = 0; i < (size_t)WIDTH * HEIGHT; ++i) {
            const uint32_t c = fb.pixels[i];
            const unsigned r = (c >> 16) & 255u, g = (c >> 8) & 255u,
                           b = c & 255u;
            if (r > 150u && r > g + 60u && r > b + 60u) ++red;
        }
        CHECK(red > 50);
        CHECK(write_ppm("hurt-flash") == 0);
    }

    voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    (void)printf("mob3d-scene done\n");
    return 0;
}
