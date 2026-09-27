/* FASE shapes — synthetic ray-vs-shape hit geometry (host only).
 *
 * A partial block must be MISSED by a ray that crosses the empty part of its
 * cell and HIT, on the box face, by a ray that meets the solid part. A full
 * cube in the same cell is the control: the same rays must behave exactly as
 * they did before the shape layer existed, which is what proves the change is
 * a refinement and not a rewrite of the walk.
 *
 * Rays are cast with the real raycaster (voxel_renderer_debug_cast), so what
 * is asserted here is the production path, not a reimplementation of it.
 *
 * Usage: lod0_shapes atlas [res]
 */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "shapes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u

static int failures;
static int checks;

static void fail(const char *what, const char *detail) {
    fprintf(stderr, "FAIL %s: %s\n", what, detail);
    ++failures;
}

static void expect(int condition, const char *what, const char *detail) {
    ++checks;
    if (!condition) fail(what, detail);
}

typedef struct {
    int hit;
    uint8_t block;
    int axis, step;
    float distance;
    int bx, by, bz;
} Hit;

static Hit cast_ray(const Game *game, float rx, float ry, float rz) {
    Hit h;
    memset(&h, 0, sizeof h);
    h.hit = voxel_renderer_debug_cast(game, rx, ry, rz, 0, &h.block, &h.axis,
                                      &h.step, &h.distance, &h.bx, &h.by,
                                      &h.bz);
    return h;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const int res = argc > 2 ? atoi(argv[2]) : 240;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    Game game;
    memset(&game, 0, sizeof game);
    if (!game_init(&game, SEED)) return 7;
    voxel_renderer_set_size(res, res);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_lod_enabled(1);

    /* A 5x5 arena around the spawn: stone floor, four cells of clear air. */
    const int cx = (int)game.x, cz = (int)game.z;
    const int fy = (int)(game.y - PLAYER_EYE_HEIGHT) - 1;
    for (int dx = -2; dx <= 2; ++dx)
        for (int dz = -2; dz <= 2; ++dz) {
            game_set_block(&game, cx + dx, fy, cz + dz, BLOCK_STONE);
            for (int dy = 1; dy <= 4; ++dy)
                game_set_block(&game, cx + dx, fy + dy, cz + dz, BLOCK_AIR);
        }
    const int tx = cx, ty = fy + 1, tz = cz;
    const float cell_x = (float)tx, cell_y = (float)ty, cell_z = (float)tz;

    /* --- Control: a full cube, unchanged behaviour ------------------------ */
    game_set_block(&game, tx, ty, tz, BLOCK_STONE);
    game_set_meta(&game, tx, ty, tz, 0);

    game.x = cell_x + 0.5f;
    game.z = cell_z + 0.5f;
    game.y = cell_y + 3.0f;
    Hit down = cast_ray(&game, 0.0f, -1.0f, 0.0f);
    expect(down.hit && down.block == BLOCK_STONE, "cube/down",
           "a full cube must be hit looking straight down");
    expect(fabsf(down.distance - 2.0f) < 1.0e-3f, "cube/down distance",
           "a full cube's top face is one block above its cell base");

    game.x = cell_x - 0.5f;
    game.y = cell_y + 0.75f;
    Hit side_hi = cast_ray(&game, 1.0f, 0.0f, 0.0f);
    expect(side_hi.hit && side_hi.block == BLOCK_STONE, "cube/side-high",
           "a full cube fills its cell, so the upper half is solid too");

    /* --- A bottom slab ---------------------------------------------------- */
    game_set_block(&game, tx, ty, tz, BLOCK_SLAB);
    game_set_meta(&game, tx, ty, tz, 0);

    game.x = cell_x + 0.5f;
    game.z = cell_z + 0.5f;
    game.y = cell_y + 3.0f;
    down = cast_ray(&game, 0.0f, -1.0f, 0.0f);
    expect(down.hit && down.block == BLOCK_SLAB, "slab/down",
           "a bottom slab must be hit from above");
    expect(fabsf(down.distance - 2.5f) < 1.0e-3f, "slab/down distance",
           "a bottom slab's top face sits at y+0.5, not y+1");
    expect(down.axis == 1 && down.step == -1, "slab/down face",
           "the slab's top face is the -Y face");
    expect(down.bx == tx && down.by == ty && down.bz == tz, "slab/down cell",
           "the hit must report the slab's own cell");

    /* Above the slab: the ray must pass through the empty half. */
    game.x = cell_x - 0.5f;
    game.y = cell_y + 0.75f;
    side_hi = cast_ray(&game, 1.0f, 0.0f, 0.0f);
    expect(!(side_hi.hit && side_hi.block == BLOCK_SLAB &&
             side_hi.bx == tx && side_hi.bz == tz),
           "slab/side-high misses",
           "a ray through the empty half of a slab cell must not stop there");

    /* Inside the slab: the side face must be hit at the cell boundary. */
    game.y = cell_y + 0.25f;
    Hit side_lo = cast_ray(&game, 1.0f, 0.0f, 0.0f);
    expect(side_lo.hit && side_lo.block == BLOCK_SLAB, "slab/side-low",
           "a ray through the solid half must hit the slab");
    expect(side_lo.axis == 0 && side_lo.step == 1, "slab/side-low face",
           "the struck face is the +X face");
    expect(fabsf(side_lo.distance - 0.5f) < 1.0e-3f, "slab/side-low distance",
           "the slab's side face is the cell boundary, half a block away");

    /* --- An upper slab is the mirror image -------------------------------- */
    game_set_meta(&game, tx, ty, tz, SHAPE_META_SLAB_TOP);
    game.x = cell_x + 0.5f;
    game.z = cell_z + 0.5f;
    game.y = cell_y + 3.0f;
    down = cast_ray(&game, 0.0f, -1.0f, 0.0f);
    expect(down.hit && down.block == BLOCK_SLAB &&
               fabsf(down.distance - 2.0f) < 1.0e-3f,
           "slab-top/down distance",
           "an upper slab's top face is the cell top, y+1");

    game.x = cell_x - 0.5f;
    game.y = cell_y + 0.75f;
    side_hi = cast_ray(&game, 1.0f, 0.0f, 0.0f);
    expect(side_hi.hit && side_hi.block == BLOCK_SLAB, "slab-top/side-high",
           "an upper slab occupies the half the lower one leaves empty");

    game.y = cell_y + 0.25f;
    side_lo = cast_ray(&game, 1.0f, 0.0f, 0.0f);
    expect(!(side_lo.hit && side_lo.block == BLOCK_SLAB &&
             side_lo.bx == tx && side_lo.bz == tz),
           "slab-top/side-low misses",
           "the lower half of an upper slab's cell is empty");

    /* --- A fence: three boxes, and the post is a missable gap ------------- */
    game_set_block(&game, tx, ty, tz, BLOCK_FENCE);
    game_set_meta(&game, tx, ty, tz, 0);
    /* Straight down the post's centre line: must hit. */
    game.x = cell_x + 0.5f;
    game.z = cell_z + 0.5f;
    game.y = cell_y + 3.0f;
    down = cast_ray(&game, 0.0f, -1.0f, 0.0f);
    expect(down.hit && down.block == BLOCK_FENCE, "fence/down",
           "the fence post must be hit down its centre");
    /* Through the cell's corner, outside the post and below the bars: the
       fence's own geometry leaves that gap open, so the ray must pass. */
    game.x = cell_x - 0.5f;
    game.z = cell_z + 0.25f;
    game.y = cell_y + 0.25f;
    Hit corner = cast_ray(&game, 1.0f, 0.0f, 0.0f);
    expect(!(corner.hit && corner.block == BLOCK_FENCE && corner.bx == tx &&
             corner.bz == tz),
           "fence/corner-gap",
           "a fence leaves its cell corner open below the rails");

    /* --- The torch stays non-solid ---------------------------------------- */
    game_set_block(&game, tx, ty, tz, BLOCK_TORCH);
    game_set_meta(&game, tx, ty, tz, 0);
    expect(shape_is_solid(BLOCK_TORCH, 0) == 0, "torch/solid",
           "a torch carries no collision volume");
    expect(shape_is_passable(BLOCK_TORCH) == 1, "torch/passable",
           "the player walks through a torch");

    /* --- Collision rests on the shape, not on the cell -------------------- */
    game_set_block(&game, tx, ty, tz, BLOCK_SLAB);
    game_set_meta(&game, tx, ty, tz, 0);
    game.x = cell_x + 0.5f;
    game.z = cell_z + 0.5f;
    game.y = cell_y + 4.0f + PLAYER_EYE_HEIGHT;
    game.grounded = 0;
    game.vertical_velocity = 0.0f;
    for (int i = 0; i < 60; ++i) game_update(&game, 0, 0, 0.05f);
    const float rest_feet = game.y - PLAYER_EYE_HEIGHT;
    expect(game.grounded, "collision/slab grounded",
           "the player must land on a slab");
    expect(fabsf(rest_feet - (cell_y + 0.5f)) < 0.01f, "collision/slab rest",
           "a bottom slab supports the player at y+0.5, not y+1");

    /* An upper slab is the mirror case: its support surface is the cell top,
       one half block above where a bottom slab would put the player. */
    game_set_meta(&game, tx, ty, tz, SHAPE_META_SLAB_TOP);
    game.x = cell_x + 0.5f;
    game.z = cell_z + 0.5f;
    game.y = cell_y + 4.0f + PLAYER_EYE_HEIGHT;
    game.grounded = 0;
    game.vertical_velocity = 0.0f;
    for (int i = 0; i < 60; ++i) game_update(&game, 0, 0, 0.05f);
    const float upper_feet = game.y - PLAYER_EYE_HEIGHT;
    expect(game.grounded, "collision/upper-slab grounded",
           "the player must land on an upper slab");
    expect(fabsf(upper_feet - (cell_y + 1.0f)) < 0.01f,
           "collision/upper-slab rest",
           "an upper slab supports the player at y+1, half a block above the "
           "bottom slab");

    /* A torch carries no volume: the player walks through its cell. */
    game_set_block(&game, tx, ty, tz, BLOCK_TORCH);
    game_set_meta(&game, tx, ty, tz, 0);
    game.x = cell_x + 0.5f;
    game.z = cell_z + 0.5f;
    game.y = (float)ty + PLAYER_EYE_HEIGHT;
    game.grounded = 1;
    game.vertical_velocity = 0.0f;
    for (int i = 0; i < 20; ++i) game_update(&game, 0, 0, 0.05f);
    expect(fabsf((game.y - PLAYER_EYE_HEIGHT) - (float)ty) < 0.01f,
           "collision/torch passable",
           "a torch must not hold the player up");

    /* --- Targeting sees the shape too ------------------------------------- */
    /* game_ray_target is the gameplay crosshair (mining and placement); it is
       external but not in game.h, so it is declared here. */
    extern int game_ray_target(const Game *game, int *hit_x, int *hit_y,
                               int *hit_z, int *last_x, int *last_y,
                               int *last_z);
    game_set_block(&game, tx, ty, tz, BLOCK_SLAB);
    game_set_meta(&game, tx, ty, tz, 0);
    game.pitch = 0.0f;
    game.yaw = 1.5707964f;   /* looking +X */
    game.z = cell_z + 0.5f;
    game.x = cell_x - 0.5f;
    int hx = 0, hy = 0, hz = 0, lx = 0, ly = 0, lz = 0;
    game.y = cell_y + 0.75f;   /* above the slab's volume */
    const int aim_high = game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz);
    expect(!(aim_high && hx == tx && hy == ty && hz == tz),
           "target/slab empty half",
           "a slab must not be targetable through the half it leaves empty");
    game.y = cell_y + 0.25f;   /* inside the slab's volume */
    const int aim_low = game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz);
    expect(aim_low && hx == tx && hy == ty && hz == tz, "target/slab solid half",
           "a ray through the slab's volume must target its cell");

    printf("lod0_shapes: %d checks, %d failures\n", checks, failures);
    game_free(&game);
    voxel_renderer_shutdown();
    return failures == 0 ? 0 : 1;
}
