/* Leaves-revert geometry probe.
 *
 * The art-direction decision restored the old leaf art, which also restored the
 * old cutout density (1-in-11 holes instead of the palette pass's 1-in-18).
 * That is not a colour change: `atlas_alpha` is read by the detailed DDA
 * (voxel_renderer.c, the cutout branch), so a hole is a ray that keeps
 * marching. Canopy density is therefore a *traversal* fact and has to be
 * measured, not assumed.
 *
 * This probe renders the same staged scene twice in ONE process, swapping only
 * the atlas between the two passes with `voxel_renderer_load_atlas`, and prints
 * the DDA counters that describe the geometry:
 *
 *   cells[0]   LOD0 block steps          (the traversal cost)
 *   lod0_cells_solid / _air / _water     (how the walked cells split)
 *   lod0_cutout_tests                    (cutout alpha tests taken)
 *   sh_tex / sh_flat / sh_water / sh_haze (how the hits were shaded)
 *   rays                                 (denominator)
 *
 * The two arms differ by nothing but the atlas file, so any counter that moves
 * is attributable to the art and to nothing else. The expected signature is:
 *
 *   cells[0] RISES in forest scenes with the restored (1-in-11) cutout, because
 *   more canopy texels are holes and the ray has to walk further; `sh_tex`
 *   moves with it. Scenes with no leaves (sky, cave) must not move at all.
 *
 * usage: leaves_probe <atlas_a.ppm> <atlas_b.ppm> <scene> [size] [reps]
 */
#include "fbdev.h"
#include "game.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint64_t rays;
    uint64_t cells_lod0;
    uint64_t cells_lod1;
    uint64_t cutout_tests;
    uint64_t solid;
    uint64_t air;
    uint64_t water;
    uint64_t sh_tex;
    uint64_t sh_flat;
    uint64_t sh_water;
    uint64_t sh_haze;
} Snap;

static void render_once(const char *atlas, const char *scene, int size,
                        int reps, Snap *out) {
    memset(out, 0, sizeof(*out));
    if (!voxel_renderer_load_atlas(atlas)) {
        (void)fprintf(stderr, "cannot load atlas %s\n", atlas);
        exit(3);
    }
    for (int i = 0; i < reps; ++i) {
        voxel_renderer_set_size(size, size);
        Game game;
        memset(&game, 0, sizeof(game));
        if (!game_init(&game, 0x51ed2701u)) exit(4);
        /* Shipping defaults, exactly as tests/scene_probe.c sets them. */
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

        if (preview_setup_scene(&game, scene) <= 0) {
            (void)fprintf(stderr, "scene %s is not a camera scene\n", scene);
            exit(6);
        }

        Fbdev fb;
        memset(&fb, 0, sizeof(fb));
        fb.width = size;
        fb.height = size;
        fb.pixels = (uint32_t *)calloc((size_t)size * (size_t)size,
                                       sizeof(uint32_t));
        if (fb.pixels == NULL) exit(5);

        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);

        LodStats st;
        memset(&st, 0, sizeof(st));
        voxel_renderer_get_lod_stats(&st);
        out->rays += st.rays;
        out->cells_lod0 += st.cells[0];
        out->cells_lod1 += st.cells[1];
        out->cutout_tests += st.lod0_cutout_tests;
        out->solid += st.lod0_cells_solid;
        out->air += st.lod0_cells_air;
        out->water += st.lod0_cells_water;
        out->sh_tex += st.sh_tex;
        out->sh_flat += st.sh_flat;
        out->sh_water += st.sh_water;
        out->sh_haze += st.sh_haze;
        free(fb.pixels);
    }
}

int main(int argc, char **argv) {
    if (argc < 4) {
        (void)fprintf(stderr,
                      "usage: %s <atlas_a.ppm> <atlas_b.ppm> <scene> "
                      "[size] [reps]\n", argv[0]);
        return 2;
    }
    const char *atlas_a = argv[1];
    const char *atlas_b = argv[2];
    const char *scene = argv[3];
    const int size = (argc > 4) ? atoi(argv[4]) : 240;
    const int reps = (argc > 5) ? atoi(argv[5]) : 1;

    Snap a, b;
    render_once(atlas_a, scene, size, reps, &a);
    render_once(atlas_b, scene, size, reps, &b);

    (void)printf("scene %s  %dx%d  reps %d\n", scene, size, size, reps);
    (void)printf("A = %s\n", atlas_a);
    (void)printf("B = %s\n", atlas_b);
    (void)printf("%-18s %14s %14s %14s\n", "counter", "A", "B", "B-A");
#define ROW(field) \
    (void)printf("%-18s %14llu %14llu %+14lld\n", #field, \
                 (unsigned long long)a.field, (unsigned long long)b.field, \
                 (long long)b.field - (long long)a.field)
    ROW(rays);
    ROW(cells_lod0);
    ROW(cells_lod1);
    ROW(cutout_tests);
    ROW(solid);
    ROW(air);
    ROW(water);
    ROW(sh_tex);
    ROW(sh_flat);
    ROW(sh_water);
    ROW(sh_haze);
#undef ROW
    return 0;
}
