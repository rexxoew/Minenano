#include "fbdev.h"
#include "game.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Gate-instrument debugger: place a staged scene and describe what the camera
 * is actually looking at, from the generator oracle.
 *
 * A staged scene is only useful as a gate if its camera sees what its comment
 * claims. When it does not — the `beach` scene photographed a green wall
 * because the camera stood inside terrain — the picture alone does not say
 * which of the scene's choices was wrong. This prints the camera, the surface
 * profile along the view ray, and where the first solid block sits, so the
 * answer is a number instead of a guess.
 *
 * The oracle is used for every query, never the resident window: the window is
 * whatever happens to be loaded, and a scene must be reproducible.
 *
 * usage: scene_probe <atlas.ppm> <scene>
 */
int main(int argc, char **argv) {
    if (argc < 3) {
        (void)fprintf(stderr, "usage: %s <atlas.ppm> <scene>\n", argv[0]);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    voxel_renderer_set_size(240, 240);

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) return 4;
    /* Shipping defaults, as `game_load_settings` sets them: the probe must
       describe the configuration the device shows, and functional lighting is
       part of that. */
    game.settings.lighting = 1;
    game.settings.render_dist = RENDER_DIST_NORMAL;
    game_apply_lighting(&game);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod)
        for (int i = 0; i < 10000; ++i)
            if (!lod_stream_step(game.lod)) break;

    const int placed = preview_setup_scene(&game, argv[2]);
    if (placed < 0) {
        (void)printf("scene %s FAILED with %d\n", argv[2], placed);
        return 1;
    }
    if (placed == 0) {
        (void)printf("scene %s is not a camera scene (overlay or unknown)\n",
                     argv[2]);
        return 1;
    }

    (void)printf("scene %s\n", argv[2]);
    (void)printf("  camera  x=%.2f y=%.2f z=%.2f yaw=%.4f pitch=%.4f\n",
                 (double)game.x, (double)game.y, (double)game.z,
                 (double)game.yaw, (double)game.pitch);
    (void)printf("  feet    y=%.2f  (eye height %.2f)\n",
                 (double)(game.y - PLAYER_EYE_HEIGHT),
                 (double)PLAYER_EYE_HEIGHT);

    /* The camera basis the renderer uses: forward from yaw/pitch. */
    const float cp = cosf(game.pitch), sp = sinf(game.pitch);
    const float sy = sinf(game.yaw), cy = cosf(game.yaw);
    const float fx = sy * cp, fy = sp, fz = cy * cp;
    (void)printf("  forward x=%.3f y=%.3f z=%.3f\n", (double)fx, (double)fy,
                 (double)fz);

    /* Where the ray meets the first solid block, from the oracle. */
    int first = -1;
    uint8_t first_id = 0;
    for (int i = 1; i <= 240; ++i) {
        const float t = (float)i * 0.5f;
        const int bx = (int)floorf(game.x + fx * t);
        const int by = (int)floorf(game.y + fy * t);
        const int bz = (int)floorf(game.z + fz * t);
        if (bx < 0 || bz < 0 || bx >= WORLD_WIDTH || bz >= WORLD_DEPTH ||
            by < 0 || by >= WORLD_HEIGHT)
            break;
        uint8_t id = BLOCK_AIR;
        if (worldgen_block_at(game.seed, MINENANO_WORLDGEN_VERSION, bx, by, bz,
                              &id) != WORLDGEN_OK)
            break;
        if (id != BLOCK_AIR && id != BLOCK_WATER) {
            first = i;
            first_id = id;
            break;
        }
    }
    if (first < 0)
        (void)printf("  first solid block along the view: NONE within 120 blocks\n");
    else
        (void)printf("  first solid block along the view: %.1f blocks away, "
                     "block id %u\n", (double)first * 0.5, (unsigned)first_id);

    /* Surface profile along the ray: is the ground rising into the camera? */
    (void)printf("  surface profile (blocks along the view, oracle height):\n");
    for (int i = 0; i <= 24; ++i) {
        const float t = (float)i * 2.0f;
        const int bx = (int)floorf(game.x + fx * t);
        const int bz = (int)floorf(game.z + fz * t);
        if (bx < 0 || bz < 0 || bx >= WORLD_WIDTH || bz >= WORLD_DEPTH) {
            (void)printf("    t=%5.1f  outside the world\n", (double)t);
            continue;
        }
        const int h = worldgen_surface_height(game.seed,
                                              MINENANO_WORLDGEN_VERSION, bx, bz);
        uint8_t top = BLOCK_AIR;
        (void)worldgen_block_at(game.seed, MINENANO_WORLDGEN_VERSION, bx, h, bz,
                                &top);
        (void)printf("    t=%5.1f  (%3d,%3d) h=%3d top=%3u %s\n", (double)t, bx,
                     bz, h, (unsigned)top,
                     (float)h > game.y ? "<-- ABOVE THE EYE" : "");
    }

    /* How much of a ring around the camera is above the eye: a camera in a pit
       is the failure mode the beach scene hit. */
    int above = 0, total = 0, highest = 0;
    for (int a = 0; a < 16; ++a) {
        const float ang = (float)a * (3.14159265f * 2.0f / 16.0f);
        for (int r = 2; r <= 12; r += 2) {
            const int bx = (int)(game.x + cosf(ang) * (float)r);
            const int bz = (int)(game.z + sinf(ang) * (float)r);
            if (bx < 0 || bz < 0 || bx >= WORLD_WIDTH || bz >= WORLD_DEPTH)
                continue;
            const int h = worldgen_surface_height(game.seed,
                                                  MINENANO_WORLDGEN_VERSION, bx,
                                                  bz);
            ++total;
            if ((float)h > game.y) ++above;
            if (h > highest) highest = h;
        }
    }
    (void)printf("  ring r=2..12: %d of %d columns above the eye, highest h=%d\n",
                 above, total, highest);

    /* The light volume, at the camera and along the view. This is what turns
       "the torch is in the scene" into "the torch is lighting the frame": a
       cave scene is only useful if the block light at the eye is non-zero, and
       the two numbers that decide it are sky light (should be 0 underground)
       and block light (should fall off with distance from the emitter). */
    if (game.world) {
        (void)printf("  world lighting enabled: %d (settings.lighting = %d)\n",
                     world_lighting_enabled(game.world),
                     (int)game.settings.lighting);
        uint8_t value = 0;
        int have = world_get_light(game.world, (int)floorf(game.x),
                                   (int)floorf(game.y),
                                   (int)floorf(game.z), &value) ==
                   WORLD_ACCESS_OK;
        if (have)
            (void)printf("  light at the eye: sky %d block %d\n",
                         (int)((value >> 4) & 0x0f),
                         (int)(value & 0x0f));
        else
            (void)printf("  light at the eye: cell not resident\n");
        (void)printf("  light along the view (t, sky, block):\n");
        for (int i = 1; i <= 10; ++i) {
            const float t = (float)i;
            const int bx = (int)floorf(game.x + fx * t);
            const int by = (int)floorf(game.y + fy * t);
            const int bz = (int)floorf(game.z + fz * t);
            if (world_get_light(game.world, bx, by, bz, &value) !=
                WORLD_ACCESS_OK) {
                (void)printf("    t=%2d  not resident\n", i);
                continue;
            }
            (void)printf("    t=%2d  sky %2d block %2d%s\n", i,
                         (int)((value >> 4) & 0x0f), (int)(value & 0x0f),
                         (value & 0x0f) > 0 ? "  <- lit" : "");
        }
        /* What is actually standing there. The oracle cannot see a scene's own
           edit, so the two columns answer different questions: oracle says what
           the generator put there, world says what is there now (including a
           torch a scene placed). An emitter that appears in both is the
           generator's; one that appears only in the world is the scene's. */
        (void)printf("  block along the view: t, eye cell (oracle/world), "
                     "cell below (oracle/world)\n");
        for (int i = 1; i <= 8; ++i) {
            const float t = (float)i;
            const int bx = (int)floorf(game.x + fx * t);
            const int by = (int)floorf(game.y + fy * t);
            const int bz = (int)floorf(game.z + fz * t);
            uint8_t ob = BLOCK_AIR, wb = BLOCK_AIR;
            uint8_t ob2 = BLOCK_AIR, wb2 = BLOCK_AIR;
            (void)worldgen_block_at(game.seed, MINENANO_WORLDGEN_VERSION, bx,
                                    by, bz, &ob);
            (void)worldgen_block_at(game.seed, MINENANO_WORLDGEN_VERSION, bx,
                                    by - 1, bz, &ob2);
            wb = game_block(&game, bx, by, bz);
            wb2 = game_block(&game, bx, by - 1, bz);
            (void)printf("    t=%2d  eye %3u/%3u  below %3u/%3u%s\n", i,
                         (unsigned)ob, (unsigned)wb, (unsigned)ob2,
                         (unsigned)wb2,
                         (ob != wb || ob2 != wb2) ? "  <- SCENE EDIT" : "");
        }
    }

    game_free(&game);
    return 0;
}
