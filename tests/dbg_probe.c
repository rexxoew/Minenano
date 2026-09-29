/* Micro-probe: reproduce one break trial step by step on stdout. */
#include "fbdev.h"
#include "game.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    voxel_renderer_set_size(240, 240);
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) return 5;
    game.main_menu = 0;
    game_set_game_mode(&game, GAME_MODE_CREATIVE);
    game.day_phase = 0.35f;
    game.autosave_timer = 1.0e9f;
    (void)world_set_lighting_enabled(game.world, 1);
    game_apply_lighting(&game);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY) break;
        if (r == WORLD_STEP_ERROR) return 6;
    }
    if (!preview_setup_scene(&game, "flat")) return 7;
    world_request_window(game.world, minenano_floorf(game.x) >> 4,
                         minenano_floorf(game.z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY) break;
        if (r == WORLD_STEP_ERROR) return 6;
    }
    /* Find first usable column like the harness. */
    int bcx = minenano_floorf(game.x) >> 4, bcz = minenano_floorf(game.z) >> 4;
    int fx = -1, fz = -1, fh = -1;
    for (int dz = -24; dz <= 24 && fx < 0; ++dz)
        for (int dx = -24; dx <= 24 && fx < 0; ++dx) {
            int x = bcx * 16 + 8 + dx, z = bcz * 16 + 8 + dz;
            if (x < 1 || z < 1) continue;
            int h = worldgen_surface_height(game.seed,
                                            MINENANO_WORLDGEN_VERSION, x, z);
            if (h < 2 || h + 5 >= WORLD_HEIGHT) continue;
            uint8_t top = game_block(&game, x, h, z);
            if (top != BLOCK_GRASS && top != BLOCK_DIRT &&
                top != BLOCK_STONE && top != BLOCK_SAND &&
                top != BLOCK_GRAVEL)
                continue;
            int air = 1;
            for (int y = h + 1; y <= h + 4; ++y)
                if (game_block(&game, x, y, z) != BLOCK_AIR) air = 0;
            if (!air) continue;
            fx = x; fz = z; fh = h;
        }
    printf("col x=%d h=%d z=%d top=%u\n", fx, fh, fz,
           game_block(&game, fx, fh, fz));
    game.x = (float)fx + 0.5f;
    game.z = (float)fz + 0.5f;
    game.y = (float)fh + 3.0f + PLAYER_EYE_HEIGHT;
    game.yaw = 0.0f;
    game.pitch = -1.5707963f;
    game.grounded = 1;
    game.vertical_velocity = 0.0f;
    int hx, hy, hz, lx, ly, lz;
    int ok = game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz);
    printf("ray ok=%d hit=(%d,%d,%d) last=(%d,%d,%d)\n", ok, hx, hy, hz, lx,
           ly, lz);
    printf("mode=%u ready=%u paused=%u menu=%u inv=%u cd_break=%f cd_place=%f "
           "dirty=%d light=%d\n",
           game.game_mode, game.world_ready, game.paused, game.main_menu,
           game.inventory_open, game.break_cooldown, game.place_cooldown,
           world_dirty_count(game.world), world_light_pending(game.world));
    printf("before=%u rev=%u\n", game_block(&game, fx, fh, fz),
           game.state_revision);
    game.break_cooldown = 0.0f;
    game.place_cooldown = 0.0f;
    printf("pose pre: x=%f y=%f z=%f yaw=%f pitch=%f\n", game.x, game.y,
           game.z, game.yaw, game.pitch);
    game_update(&game, INPUT_BREAK, INPUT_BREAK, 1.0f / 60.0f);
    printf("pose post: x=%f y=%f z=%f yaw=%f pitch=%f\n", game.x, game.y,
           game.z, game.yaw, game.pitch);
    ok = game_ray_target(&game, &hx, &hy, &hz, &lx, &ly, &lz);
    printf("ray post: ok=%d hit=(%d,%d,%d) last=(%d,%d,%d)\n", ok, hx, hy,
           hz, lx, ly, lz);
    printf("after update1: target=(%d,%d,%d) block=%u dirty=%d rev=%u\n",
           game.target_x, game.target_y, game.target_z,
           game_block(&game, fx, fh, fz), world_dirty_count(game.world),
           game.state_revision);
    game_update(&game, INPUT_BREAK, 0, 1.0f / 60.0f);
    printf("after update2: block=%u dirty=%d\n",
           game_block(&game, fx, fh, fz), world_dirty_count(game.world));
    game_free(&game);
    game_close_storage();
    return 0;
}
