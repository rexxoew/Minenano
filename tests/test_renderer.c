#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH 240
#define HEIGHT 240
#define ROOM_Y 40

/* What the caster reports for "there is no data here": it must shade as haze,
   never as sky, or the horizon would open a hole wherever the cache has not
   caught up. Same value the renderer uses internally. */
#define PROBE_HAZE 255u
/* Fine sampling step for the "no cell was skipped" sweep, in blocks. */
#define SWEEP_STEP 0.05f

static uint64_t frame_hash(const uint32_t *pixels, size_t count) {
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < count; ++i) {
        hash ^= pixels[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

/* Finds a world column whose whole room footprint sits inside one chunk and
   shares one biome, so a sealed room built there is tinted by that biome. */
static int find_biome_column(const Game *game, uint8_t biome, int *out_x,
                             int *out_z) {
    for (int z = 4; z < WORLD_DEPTH - 4; z += 3) {
        for (int x = 4; x < WORLD_WIDTH - 4; x += 3) {
            if ((x & 15) < 2 || (x & 15) > 13) continue;
            if ((z & 15) < 2 || (z & 15) > 13) continue;
            if (worldgen_biome_at(game->seed, MINENANO_WORLDGEN_VERSION, x, z)
                != biome)
                continue;
            if (worldgen_biome_at(game->seed, MINENANO_WORLDGEN_VERSION, x + 2,
                                  z - 1) != biome)
                continue;
            if (worldgen_biome_at(game->seed, MINENANO_WORLDGEN_VERSION, x + 2,
                                  z) != biome)
                continue;
            if (worldgen_biome_at(game->seed, MINENANO_WORLDGEN_VERSION, x + 2,
                                  z + 1) != biome)
                continue;
            *out_x = x;
            *out_z = z;
            return 1;
        }
    }
    return 0;
}

/* Sealed 5x5x5 stone room with the +X wall replaced by `accent`, viewed from
   the centre. Because nothing but the walls is visible, the only thing that
   can change the frame between two identical rooms is the wall's biome tint. */
static uint64_t room_hash(Game *game, Fbdev *fb, int bx, int bz,
                          uint8_t accent) {
    for (int dx = -2; dx <= 2; ++dx) {
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dz = -2; dz <= 2; ++dz) {
                const int ax = dx < 0 ? -dx : dx;
                const int ay = dy < 0 ? -dy : dy;
                const int az = dz < 0 ? -dz : dz;
                uint8_t value = BLOCK_AIR;
                if (ax == 2 || ay == 2 || az == 2)
                    value = dx == 2 ? accent : BLOCK_STONE;
                (void)game_set_block(game, bx + dx, ROOM_Y + dy, bz + dz,
                                     value);
            }
        }
    }
    game->x = (float)bx + 0.5f;
    game->y = (float)ROOM_Y + 0.5f;
    game->z = (float)bz + 0.5f;
    game->yaw = 1.5707963f;   /* forward = +X */
    game->pitch = 0.0f;
    game->target_x = -1;
    game->target_y = -1;
    game->target_z = -1;
    game->mining_progress = 0.0f;
    game->head_in_water = 0;
    memset(fb->pixels, 0, (size_t)fb->width * (size_t)fb->height *
                              sizeof(uint32_t));
    voxel_renderer_draw(fb, game);
    return frame_hash(fb->pixels, (size_t)fb->width * (size_t)fb->height);
}

static int material_hash(Game *game, Fbdev *fb, uint8_t block, uint8_t biome,
                         uint64_t *out) {
    int bx = 0, bz = 0;
    if (!find_biome_column(game, biome, &bx, &bz)) return 0;
    for (int i = 0; i < 300000; ++i) {
        world_request_window(game->world, bx >> 4, bz >> 4);
        if (world_chunk_is_ready(game->world, bx >> 4, bz >> 4)) break;
        if (world_stream_step(game->world) == WORLD_STEP_ERROR) return 0;
    }
    if (!world_chunk_is_ready(game->world, bx >> 4, bz >> 4)) return 0;
    *out = room_hash(game, fb, bx, bz, block);
    return 1;
}

/* Ray through pixel (px,py) of a w*h frame, built exactly like the renderer
   builds it, so a test inspects the same rays the frame actually draws. */
static void pixel_ray(const Game *game, int w, int h, int px, int py,
                      float *rx, float *ry, float *rz) {
    const float cos_p = cosf(game->pitch), sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw), cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)w;
    const float inv_half_h = 2.0f / (float)h;
    const float base = -((float)w * 0.5f - 0.5f) * inv_half_w;
    const float screen_y = ((float)h * 0.5f - ((float)py + 0.5f)) * inv_half_h;
    *rx = fw_x + rt_x * base + rt_x * inv_half_w * (float)px + up_x * screen_y;
    *ry = fw_y + up_y * screen_y;
    *rz = fw_z + rt_z * base + rt_z * inv_half_w * (float)px + up_z * screen_y;
}

/* One ray through the real caster (detailed window, handoff, LOD1). */
static int probe_cast(const Game *game, float rx, float ry, float rz,
                      uint8_t *block, float *distance, int *bx, int *by,
                      int *bz) {
    int axis = 0, step = 0;
    return voxel_renderer_debug_cast(game, rx, ry, rz, 0, block, &axis, &step,
                                     distance, bx, by, bz);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("renderer smoke could not load atlas\n", stderr);
        return 3;
    }
    Fbdev fb = {0};
    fb.width = WIDTH;
    fb.height = HEIGHT;
    const size_t pixel_count = (size_t)WIDTH * HEIGHT;
    fb.pixels = (uint32_t *)calloc(pixel_count, sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) {
        free(fb.pixels);
        return 5;
    }

    /* --- Every craftable tool has an icon, never text-only (audit §4) ---- */
    {
        /* The result tile draws a sprite where the atlas has one and a
           provisional glyph otherwise (shears, hoe); this walks the whole
           vocabulary and every tool recipe so a future kind cannot silently
           fall back to a bare name. The atlas half of the contract — that
           the sprite cells exist — is the texture-atlas check's job. */
        int kinds = 0, tool_recipes = 0;
        for (int kind = TOOL_NONE + 1; kind < TOOL_COUNT; ++kind) {
            if (!voxel_renderer_tool_icon_has_ink((uint8_t)kind)) {
                fprintf(stderr, "tool kind %d draws no icon ink\n", kind);
                game_free(&game);
                free(fb.pixels);
                voxel_renderer_shutdown();
                return 20;
            }
            ++kinds;
        }
        for (int i = 0; i < MINENANO_CRAFT_RECIPE_COUNT; ++i) {
            const CraftRecipe *recipe = &MINENANO_CRAFT_RECIPES[i];
            if (recipe->output_kind != RECIPE_TOOL) continue;
            ++tool_recipes;
            if (!voxel_renderer_tool_icon_has_ink(
                    TOOL_OUTPUT_KIND(recipe->output_id))) {
                fprintf(stderr, "recipe %s draws no icon ink\n",
                        recipe->name);
                game_free(&game);
                free(fb.pixels);
                voxel_renderer_shutdown();
                return 20;
            }
        }
        if (kinds < (TOOL_COUNT - 1) || tool_recipes < 20) {
            fputs("the tool-icon gate never really ran\n", stderr);
            game_free(&game);
            free(fb.pixels);
            voxel_renderer_shutdown();
            return 20;
        }
        fprintf(stderr, "tool-icon contract: %d kinds, %d tool recipes\n",
                kinds, tool_recipes);
    }

    /* The fog law's reciprocal rides beside the fog distance, and the distance
       has two writers (the test budget and the render-distance preset). Both
       are checked here rather than trusted: a writer that moves one without
       the other leaves the pixels shaded under one fog while the distant
       walk's post-fog cap classifies against the other, and no A/B inside a
       single configuration can see that. A fog of zero is deliberately not
       tested: the reciprocal is an infinity there, exactly as the per-use
       division was, and that is the shipping behaviour for the unset budget. */
    {
        static const float fogs[] = {15.0f, 48.0f, 96.0f, 400.0f};
        for (size_t i = 0; i < sizeof(fogs) / sizeof(fogs[0]); ++i) {
            voxel_renderer_set_ray_budget(1000, fogs[i], fogs[i] * 0.5f);
            const float inv = voxel_renderer_get_inv_fog_distance();
            if (fabsf(inv * fogs[i] - 1.0f) > 1.0e-6f) {
                fputs("the fog reciprocal is out of step with its distance\n",
                      stderr);
                return 19;
            }
        }
        /* The preset is the other writer, and it is reached through a draw:
           the budget override has to be off for apply_render_dist to run at
           all. The frames these checks render are then erased from the stats
           and the saved preset is re-applied by one last draw, so the smoke
           test below starts from the state it always started from. */
        voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
        const uint8_t saved_dist = game.settings.render_dist;
        for (int mode = 0; mode < RENDER_DIST_COUNT; ++mode) {
            game.settings.render_dist = (uint8_t)mode;
            voxel_renderer_draw(&fb, &game);
            float fog = 0.0f;
            voxel_renderer_calibrate_config(NULL, &fog, NULL, NULL);
            const float inv = voxel_renderer_get_inv_fog_distance();
            if (!(fabsf(inv * fog - 1.0f) <= 1.0e-6f)) {
                fputs("the render-distance preset left the fog reciprocal "
                      "out of step with its distance\n", stderr);
                return 19;
            }
        }
        game.settings.render_dist = saved_dist;
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_reset_lod_stats();
    }

    voxel_renderer_draw(&fb, &game);
    const uint64_t first = frame_hash(fb.pixels, pixel_count);
    int nonzero_pixels = 0;
    uint32_t first_pixel = fb.pixels[0];
    int different_pixels = 0;
    for (size_t i = 0; i < pixel_count; ++i) {
        nonzero_pixels += fb.pixels[i] != 0;
        different_pixels += fb.pixels[i] != first_pixel;
    }
    if (!first || nonzero_pixels < (int)(pixel_count * 9 / 10) ||
        different_pixels < (int)(pixel_count / 10)) {
        fputs("renderer smoke produced an empty or nearly uniform frame\n", stderr);
        game_free(&game);
        free(fb.pixels);
        voxel_renderer_shutdown();
        return 6;
    }

    memset(fb.pixels, 0, pixel_count * sizeof(uint32_t));
    voxel_renderer_draw(&fb, &game);
    if (frame_hash(fb.pixels, pixel_count) != first) {
        fputs("renderer smoke frame is not deterministic\n", stderr);
        game_free(&game);
        free(fb.pixels);
        voxel_renderer_shutdown();
        return 7;
    }

    /* --- Empty-section skip must be pixel-identical to the plain DDA ---- */
    {
        /* Several very different views: open sky (mostly empty sections),
           steeply down at the ground (dense), and oblique angles that cross
           section boundaries mid-ray. Any divergence is a correctness bug. */
        static const float views[][2] = {
            {0.0f, 0.0f},   {0.9f, -0.5f}, {2.4f, 0.7f},
            {-1.3f, -1.2f}, {3.0f, 1.2f}
        };
        /* The budget is raised far beyond any real ray so that both paths run
           every ray to its true end (first solid hit or the world border).
           Comparing at the default budget would instead measure the intended
           effect that skipping reaches further for the same work. */
        voxel_renderer_set_ray_budget(2000, 400.0f, 400.0f);
        for (size_t v = 0; v < sizeof views / sizeof views[0]; ++v) {
            game.yaw = views[v][0];
            game.pitch = views[v][1];
            voxel_renderer_set_section_skip(1);
            memset(fb.pixels, 0, pixel_count * sizeof(uint32_t));
            voxel_renderer_draw(&fb, &game);
            const uint64_t with_skip = frame_hash(fb.pixels, pixel_count);
            voxel_renderer_set_section_skip(0);
            memset(fb.pixels, 0, pixel_count * sizeof(uint32_t));
            voxel_renderer_draw(&fb, &game);
            const uint64_t without_skip = frame_hash(fb.pixels, pixel_count);
            voxel_renderer_set_section_skip(1);
            if (with_skip != without_skip) {
                fputs("empty-section skip changed the rendered frame\n", stderr);
                game_free(&game);
                free(fb.pixels);
                voxel_renderer_shutdown();
                return 11;
            }
        }
        voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);   /* back to presets */
    }

    /* --- The detailed band must be identical with the distant level on/off - */
    {
        /* Same world, camera, day phase, resolution and caches; only the
           distant level changes. Two claims, both required:
             (1) the two frames agree on *which* pixels came from the detailed
                 walk — the distant level must not reach back into the near
                 field, nor take a near pixel away from it;
             (2) every pixel the on-frame attributes to the detailed walk is
                 byte-identical to the off-frame.
           Pixels the distant level legitimately changes are haze, sky and
           distant terrain — and translucent water, whose colour is a blend
           with whatever is behind it, which the distant level is *supposed* to
           change. Those are counted separately and reported, not ignored. */
        static const float views[][2] = {
            {0.0f, 0.0f},   {0.9f, -0.5f}, {2.4f, 0.7f},
            {-1.3f, -1.2f}, {3.0f, 1.2f},  {0.0f, -1.35f}, {0.0f, 1.35f}
        };
        uint8_t *map_off = (uint8_t *)malloc(pixel_count);
        uint8_t *map_on = (uint8_t *)malloc(pixel_count);
        uint32_t *frame_off = (uint32_t *)malloc(pixel_count * sizeof(uint32_t));
        if (!map_off || !map_on || !frame_off) {
            free(map_off); free(map_on); free(frame_off);
            fputs("could not allocate the LOD equivalence buffers\n", stderr);
            game_free(&game);
            free(fb.pixels);
            voxel_renderer_shutdown();
            return 15;
        }
        /* A budget far beyond any real ray, so both variants run every ray to
           its true end and the comparison is not measuring the budget. */
        voxel_renderer_set_ray_budget(2000, 400.0f, 400.0f);
        if (game.lod)
            for (int i = 0; i < 100000; ++i)
                if (!lod_stream_step(game.lod)) break;

        size_t lod0_checked = 0, lod0_mismatch = 0;
        size_t band_disagreement = 0, water_changed = 0;
        for (size_t v = 0; v < sizeof views / sizeof views[0]; ++v) {
            game.yaw = views[v][0];
            game.pitch = views[v][1];

            voxel_renderer_set_lod_enabled(0);
            voxel_renderer_set_source_map(1);
            memset(fb.pixels, 0, pixel_count * sizeof(uint32_t));
            voxel_renderer_draw(&fb, &game);
            memcpy(frame_off, fb.pixels, pixel_count * sizeof(uint32_t));
            voxel_renderer_get_source_map(map_off, pixel_count);

            voxel_renderer_set_lod_enabled(1);
            memset(fb.pixels, 0, pixel_count * sizeof(uint32_t));
            voxel_renderer_draw(&fb, &game);
            voxel_renderer_get_source_map(map_on, pixel_count);
            voxel_renderer_set_source_map(0);

            for (size_t i = 0; i < pixel_count; ++i) {
                const int off_lod0 = map_off[i] == LOD_SOURCE_LOD0;
                const int on_lod0 = map_on[i] == LOD_SOURCE_LOD0;
                if (off_lod0 != on_lod0) ++band_disagreement;
                if (!on_lod0) continue;
                ++lod0_checked;
                if (frame_off[i] != fb.pixels[i]) {
                    if (lod0_mismatch < 5) {
                        fprintf(stderr,
                                "detail band changed: view (%.2f,%.2f) px %zu "
                                "off %06x on %06x\n",
                                (double)views[v][0], (double)views[v][1], i,
                                frame_off[i], fb.pixels[i]);
                    }
                    ++lod0_mismatch;
                }
            }
            for (size_t i = 0; i < pixel_count; ++i)
                if (map_on[i] == LOD_SOURCE_WATER &&
                    frame_off[i] != fb.pixels[i])
                    ++water_changed;
        }
        free(map_off);
        free(map_on);
        free(frame_off);
        voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);

        fprintf(stderr,
                "LOD equivalence: %zu detail-band pixels checked, %zu changed; "
                "band disagreement %zu; translucent water changed %zu\n",
                lod0_checked, lod0_mismatch, band_disagreement, water_changed);
        if (lod0_checked == 0) {
            fputs("LOD equivalence probe checked no detail-band pixels\n",
                  stderr);
            game_free(&game);
            free(fb.pixels);
            voxel_renderer_shutdown();
            return 16;
        }
        if (lod0_mismatch != 0) {
            fputs("the distant level changed the detailed band\n", stderr);
            game_free(&game);
            free(fb.pixels);
            voxel_renderer_shutdown();
            return 17;
        }
        if (band_disagreement != 0) {
            fputs("the two frames disagree on which pixels are detailed\n",
                  stderr);
            game_free(&game);
            free(fb.pixels);
            voxel_renderer_shutdown();
            return 18;
        }
    }

    /* --- LOD1 occupancy skip must be pixel-identical to the plain walk ---- */
    {
        /* The same argument as the detailed skip above, one level up: the flag
           is only ever set when a whole 16^3-cell LOD1 section is air, so a ray
           that jumps across it has to land exactly where the cell-by-cell walk
           would, and the same views are used so a boundary case cannot hide.
           The distant cache is filled first: a chunk reading UNKNOWN would
           make the comparison vacuous. */
        static const float views[][2] = {
            {0.0f, 0.0f},   {0.9f, -0.5f}, {2.4f, 0.7f},
            {-1.3f, -1.2f}, {3.0f, 1.2f},  {0.0f, -1.35f}, {0.0f, 1.35f}
        };
        voxel_renderer_set_ray_budget(2000, 400.0f, 400.0f);
        voxel_renderer_set_lod_enabled(1);
        if (game.lod)
            for (int i = 0; i < 100000; ++i)
                if (!lod_stream_step(game.lod)) break;
        for (size_t v = 0; v < sizeof views / sizeof views[0]; ++v) {
            game.yaw = views[v][0];
            game.pitch = views[v][1];
            voxel_renderer_set_lod1_section_skip(1);
            memset(fb.pixels, 0, pixel_count * sizeof(uint32_t));
            voxel_renderer_draw(&fb, &game);
            const uint64_t with_skip = frame_hash(fb.pixels, pixel_count);
            voxel_renderer_set_lod1_section_skip(0);
            memset(fb.pixels, 0, pixel_count * sizeof(uint32_t));
            voxel_renderer_draw(&fb, &game);
            const uint64_t without_skip = frame_hash(fb.pixels, pixel_count);
            voxel_renderer_set_lod1_section_skip(1);
            if (with_skip != without_skip) {
                fputs("LOD1 occupancy skip changed the rendered frame\n",
                      stderr);
                game_free(&game);
                free(fb.pixels);
                voxel_renderer_shutdown();
                return 14;
            }
        }
        voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);
    }

    /* --- LOD1 geometry: exact landing cell, no skipped cell, no gap ------ */
    {
        /* Directions the plan calls out: level, oblique, steeply up and
           steeply down — each of them also crosses the LOD0/LOD1 border. */
        static const float views[][2] = {
            {0.0f, 0.0f},   {0.9f, -0.5f}, {2.4f, 0.7f},
            {-1.3f, -1.2f}, {3.0f, 1.2f},  {0.0f, -1.35f}, {0.0f, 1.35f}
        };
        const float save_x = game.x, save_y = game.y, save_z = game.z;
        const float save_yaw = game.yaw, save_pitch = game.pitch;
        voxel_renderer_set_lod_stats(1);
        /* Warm distant cache first: every cell reading UNKNOWN would make the
           whole probe vacuous. */
        if (game.lod)
            for (int i = 0; i < 100000; ++i)
                if (!lod_stream_step(game.lod)) break;
        /* A ray budget far beyond any real ray, so both variants run every
           ray to its true end; fog is irrelevant because the caster never
           reads it. */
        voxel_renderer_set_ray_budget(4000, 1.0e6f, 1.0e6f);

        int near_matches = 0, gap_checks = 0;
        for (size_t v = 0; v < sizeof views / sizeof views[0]; ++v) {
            game.yaw = views[v][0];
            game.pitch = views[v][1];
            for (int py = 0; py < HEIGHT; py += 5) {
                for (int px = 0; px < WIDTH; px += 5) {
                    float rx, ry, rz;
                    pixel_ray(&game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);
                    uint8_t off_block = 0, on_block = 0;
                    float off_d = 0.0f, on_d = 0.0f;
                    int off_bx = 0, off_by = 0, off_bz = 0;
                    int on_bx = 0, on_by = 0, on_bz = 0;

                    voxel_renderer_set_lod_enabled(0);
                    const int off_hit =
                        probe_cast(&game, rx, ry, rz, &off_block, &off_d,
                                   &off_bx, &off_by, &off_bz);
                    voxel_renderer_set_lod_enabled(1);
                    const int on_hit =
                        probe_cast(&game, rx, ry, rz, &on_block, &on_d, &on_bx,
                                   &on_by, &on_bz);
                    ++gap_checks;

                    /* No gap: a ray that resolved anything without the LOD may
                       never come back as open sky with the LOD on — unless the
                       ray genuinely ran off the end of the finite world, which
                       is sky on both sides. */
                    if (off_hit && !on_hit) {
                        /* The caster reports the cell it left the world
                           through, which is out of range by construction —
                           unlike the crossing point, which sits on the very
                           edge of the volume. */
                        const int left_world =
                            on_d > 0.0f &&
                            (on_bx < 0 || on_bx >= WORLD_WIDTH ||
                             on_by < 0 || on_by >= WORLD_HEIGHT ||
                             on_bz < 0 || on_bz >= WORLD_DEPTH);
                        if (!left_world) {
                            const float mx = game.x + rx * on_d;
                            const float my = game.y + ry * on_d;
                            const float mz = game.z + rz * on_d;
                            fprintf(stderr,
                                    "LOD opened a sky gap the plain DDA "
                                    "filled: view (%.2f,%.2f) px (%d,%d) "
                                    "off block %u at %.1f, on miss at %.1f, "
                                    "exit cell (%d,%d,%d) exit point "
                                    "(%.1f,%.1f,%.1f) ray (%.3f,%.3f,%.3f)\n",
                                    (double)views[v][0], (double)views[v][1],
                                    px, py, (unsigned)off_block,
                                    (double)off_d, (double)on_d, on_bx, on_by,
                                    on_bz, (double)mx, (double)my, (double)mz,
                                    (double)rx, (double)ry, (double)rz);
                            return 13;
                        }
                    }
                    /* Terrain must not degrade into haze either — that would
                       read as a hole in the horizon too. */
                    if (off_hit && off_block != PROBE_HAZE && on_hit &&
                        on_block == PROBE_HAZE) {
                        fputs("LOD turned solid terrain into haze\n", stderr);
                        return 13;
                    }
                    /* Inside the detailed window nothing may change at all:
                       same block, same distance, same cell. */
                    if (off_hit && off_block != PROBE_HAZE && off_d < 30.0f) {
                        ++near_matches;
                        if (!on_hit || on_block != off_block ||
                            fabsf(on_d - off_d) > 1.0e-3f || on_bx != off_bx ||
                            on_by != off_by || on_bz != off_bz) {
                            fputs("LOD changed a ray that ends inside the "
                                  "detailed window\n", stderr);
                            return 12;
                        }
                    }
                    /* The handoff continues from where the detailed walk
                       stopped; restarting behind it would tear the surface. */
                    if (off_hit && on_hit && off_block == PROBE_HAZE &&
                        on_block != PROBE_HAZE &&
                        on_d + 1.0e-3f < off_d) {
                        fputs("LOD restarted the ray behind the handoff point\n",
                              stderr);
                        return 17;
                    }
                }
            }
        }
        if (near_matches < 100 || gap_checks < 1000) {
            fputs("LOD geometry probe never really ran\n", stderr);
            return 12;
        }

        /* --- Camera outside the resident window: every hit is LOD1 ------- */
        {
            const int out_x = WORLD_WIDTH / 2 + 320;
            const int out_z = WORLD_DEPTH / 2;
            /* The detailed window is deliberately left where the spawn put
               it: far from the camera, so every ray leaves it before the
               first cell and the whole probe runs through cast_lod1. Only
               the distant cache is re-centred on the camera. */
            if (game.lod) {
                lod_request_window(game.lod, out_x, out_z);
                for (int i = 0; i < 100000; ++i)
                    if (!lod_stream_step(game.lod)) break;
            }
            float cam_y = (float)WORLD_HEIGHT - 2.0f;
            uint8_t probe = BLOCK_AIR;
            while (cam_y > 1.0f &&
                   (worldgen_block_at(game.seed, MINENANO_WORLDGEN_VERSION,
                                      out_x, (int)cam_y, out_z, &probe) !=
                        WORLDGEN_OK ||
                    probe != BLOCK_AIR))
                cam_y -= 1.0f;
            if (cam_y <= 1.0f) {
                fputs("no open sky above the outside-window probe\n", stderr);
                return 14;
            }
            game.x = (float)out_x + 0.5f;
            game.y = cam_y;
            game.z = (float)out_z + 0.5f;
            voxel_renderer_set_lod_enabled(1);

            int lod_hits = 0, unknown_rays = 0, world_border_rays = 0;
            for (size_t v = 0; v < sizeof views / sizeof views[0]; ++v) {
                game.yaw = views[v][0];
                game.pitch = views[v][1];
                for (int py = 0; py < HEIGHT; py += 5) {
                    for (int px = 0; px < WIDTH; px += 5) {
                        float rx, ry, rz;
                        pixel_ray(&game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);
                        uint8_t block = 0;
                        float d = 0.0f;
                        int bx = 0, by = 0, bz = 0;
                        int axis = 0, step = 0;
                        const int hit =
                            voxel_renderer_debug_cast(&game, rx, ry, rz, 0,
                                                      &block, &axis, &step, &d,
                                                      &bx, &by, &bz);
                        if (!hit) {
                            /* Outside the resident window the only legal miss
                               is the finite world border — "no data" must
                               come back as haze. The border case leaves the
                               distance untouched, so count and move on. */
                            ++world_border_rays;
                            continue;
                        }
                        const float hx = game.x + rx * d;
                        const float hy = game.y + ry * d;
                        const float hz = game.z + rz * d;
                        /* Landing cell: the crossing point must sit inside the
                           cell the DDA reports. On the crossed axis that cell
                           is the one entered through the face, and the face
                           itself belongs to both cells — so containment, not
                           floored equality, is the rule there. The other two
                           axes must land squarely inside their cell. */
                        const int expect_x =
                            (int)floorf(hx / LOD1_CELL) * LOD1_CELL;
                        const int expect_y =
                            (int)floorf(hy / LOD1_CELL) * LOD1_CELL;
                        const int expect_z =
                            (int)floorf(hz / LOD1_CELL) * LOD1_CELL;
                        const float lo = -0.05f, hi = (float)LOD1_CELL + 0.05f;
                        const int ok_x =
                            axis == 0
                                ? hx - (float)bx >= lo &&
                                      hx - (float)bx <= hi
                                : bx == expect_x;
                        const int ok_y =
                            axis == 1
                                ? hy - (float)by >= lo &&
                                      hy - (float)by <= hi
                                : by == expect_y;
                        const int ok_z =
                            axis == 2
                                ? hz - (float)bz >= lo &&
                                      hz - (float)bz <= hi
                                : bz == expect_z;
                        if (!ok_x || !ok_y || !ok_z) {
                            fprintf(stderr,
                                    "LOD landing cell mismatch: hit (%d,%d,%d) "
                                    "expected (%d,%d,%d) axis %d\n",
                                    bx, by, bz, expect_x, expect_y, expect_z,
                                    axis);
                            return 14;
                        }
                        if (block == PROBE_HAZE) {
                            ++unknown_rays;
                            /* The cell it stopped on must really be missing. */
                            if (lod1_cell(game.lod, bx / LOD1_CELL,
                                          by / LOD1_CELL, bz / LOD1_CELL) !=
                                LOD1_UNKNOWN) {
                                LodStats stats;
                                uint8_t again = 0;
                                float again_d = 0.0f;
                                int again_bx = 0, again_by = 0, again_bz = 0;
                                voxel_renderer_reset_lod_stats();
                                voxel_renderer_debug_cast(&game, rx, ry, rz, 0,
                                                          &again, &axis, &step,
                                                          &again_d, &again_bx,
                                                          &again_by, &again_bz);
                                voxel_renderer_get_lod_stats(&stats);
                                fprintf(stderr,
                                        "LOD reported haze over a resident "
                                        "cell: hit (%d,%d,%d) block %u cell "
                                        "value %u, retry block %u at %.1f "
                                        "(rays %llu unknown %llu budget %llu "
                                        "lod0 %llu lod1 %llu)\n",
                                        bx, by, bz, (unsigned)block,
                                        (unsigned)lod1_cell(
                                            game.lod, bx / LOD1_CELL,
                                            by / LOD1_CELL, bz / LOD1_CELL),
                                        (unsigned)again, (double)again_d,
                                        (unsigned long long)stats.rays,
                                        (unsigned long long)stats.lod1_unknown,
                                        (unsigned long long)stats.lod1_budget,
                                        (unsigned long long)stats.cells[0],
                                        (unsigned long long)stats.cells[1]);
                                return 16;
                            }
                            continue;
                        }
                        ++lod_hits;
                        if (block == BLOCK_AIR) continue;

                        /* No opaque cell may be skipped: a fine sweep must
                           find the first solid texel at the DDA's hit (one
                           sweep step of slack). Alpha-zero cutout texels are
                           transparent and the production LOD1 DDA must walk
                           through them just as the detailed DDA does. */
                        float first = -1.0f;
                        int last_cx = -1, last_cy = -1, last_cz = -1;
                        for (float t = 0.0f; t <= d + SWEEP_STEP;
                             t += SWEEP_STEP) {
                            const int cx =
                                (int)floorf((game.x + rx * t) / LOD1_CELL);
                            const int cy =
                                (int)floorf((game.y + ry * t) / LOD1_CELL);
                            const int cz =
                                (int)floorf((game.z + rz * t) / LOD1_CELL);
                            if (cx == last_cx && cy == last_cy &&
                                cz == last_cz)
                                continue;
                            last_cx = cx;
                            last_cy = cy;
                            last_cz = cz;
                            const uint8_t cell =
                                lod1_cell(game.lod, cx, cy, cz);
                            if (cell != BLOCK_AIR && cell != LOD1_UNKNOWN &&
                                voxel_renderer_debug_lod1_cell_opaque(
                                    &game, cell, rx, ry, rz,
                                    cx * LOD1_CELL, cy * LOD1_CELL,
                                    cz * LOD1_CELL)) {
                                first = t;
                                break;
                            }
                        }
                        /* A ray can cut across a cell in less than one sweep
                           step — the landing cell is sampled at the reported
                           distance as well, so a corner clip is never missed. */
                        if (first < 0.0f) {
                            const uint8_t landing =
                                lod1_cell(game.lod, bx / LOD1_CELL,
                                          by / LOD1_CELL, bz / LOD1_CELL);
                            if (landing != BLOCK_AIR &&
                                landing != LOD1_UNKNOWN &&
                                voxel_renderer_debug_lod1_cell_opaque(
                                    &game, landing, rx, ry, rz, bx, by, bz))
                                first = d;
                        }
                        if (first < 0.0f) {
                            const int sx0 = (int)floorf(game.x / LOD1_CELL);
                            const int sy0 = (int)floorf(game.y / LOD1_CELL);
                            const int sz0 = (int)floorf(game.z / LOD1_CELL);
                            LodStats stats;
                            uint8_t again = 0;
                            float again_d = 0.0f;
                            int again_axis = 0, again_step = 0;
                            int again_bx = 0, again_by = 0, again_bz = 0;
                            voxel_renderer_reset_lod_stats();
                            voxel_renderer_debug_cast(&game, rx, ry, rz, 0,
                                                      &again, &again_axis,
                                                      &again_step, &again_d,
                                                      &again_bx, &again_by,
                                                      &again_bz);
                            voxel_renderer_get_lod_stats(&stats);
                            fprintf(stderr,
                                    "LOD hit a cell the sweep never saw "
                                    "(block %u at %.4f), hit cell (%d,%d,%d) "
                                    "= %u, camera cell (%d,%d,%d) = %u, retry "
                                    "block %u at %.1f cell (%d,%d,%d) (rays "
                                    "%llu lod1 %llu lod0 %llu)\n",
                                    (unsigned)block, (double)d, bx, by, bz,
                                    (unsigned)lod1_cell(game.lod, bx / LOD1_CELL,
                                                        by / LOD1_CELL,
                                                        bz / LOD1_CELL),
                                    sx0, sy0, sz0,
                                    (unsigned)lod1_cell(game.lod, sx0, sy0,
                                                        sz0),
                                    (unsigned)again, (double)again_d, again_bx,
                                    again_by, again_bz,
                                    (unsigned long long)stats.rays,
                                    (unsigned long long)stats.lod1_rays,
                                    (unsigned long long)stats.cells[0]);
                            return 15;
                        }
                        if (fabsf(first - d) > SWEEP_STEP + 1.0e-3f) {
                            fprintf(stderr,
                                    "LOD skipped cells: first solid at %.2f, "
                                    "reported hit at %.2f\n",
                                    (double)first, (double)d);
                            return 15;
                        }
                    }
                }
            }
            if (lod_hits < 50) {
                fputs("outside-window probe never exercised the LOD1 DDA\n",
                      stderr);
                return 14;
            }
            fprintf(stderr,
                    "outside-window probe: %d solid hits, %d haze, %d border\n",
                    lod_hits, unknown_rays, world_border_rays);
        }

        /* --- Missing data must shade as haze, never as sky --------------- */
        {
            /* Mid-air over the spawn column, looking level or down, so a ray
               runs out of distant cache long before it can run out of world:
               every sample below points at cells the game has never
               generated, and those must come back as haze. Rays that point
               up are skipped — leaving the top of the finite world really is
               sky, on both sides of the A/B. */
            world_request_window(game.world, WORLD_CHUNKS_X / 2,
                                 WORLD_CHUNKS_Z / 2);
            for (int i = 0; i < 300000; ++i) {
                const WorldStepResult r = game_load_progress(&game);
                if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
            }
            if (game.lod) {
                lod_request_window(game.lod, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
                for (int i = 0; i < 100000; ++i)
                    if (!lod_stream_step(game.lod)) break;
            }
            /* High in the air — the steepest downward ray must still run out
               of distant cache before it can run out of world, so the camera
               stays at y >= 100 (worst case: 100/0.68 = 147 blocks to the
               floor, past the 112-block cache). */
            float cam_y = (float)WORLD_HEIGHT - 2.0f;
            uint8_t probe = BLOCK_AIR;
            while (cam_y >= 100.0f &&
                   (worldgen_block_at(game.seed, MINENANO_WORLDGEN_VERSION,
                                      WORLD_WIDTH / 2, (int)cam_y,
                                      WORLD_DEPTH / 2, &probe) != WORLDGEN_OK ||
                    probe != BLOCK_AIR))
                cam_y -= 1.0f;
            if (cam_y < 100.0f) {
                fputs("no open air at altitude for the haze probe\n", stderr);
                return 16;
            }
            game.x = (float)WORLD_WIDTH * 0.5f;
            game.y = cam_y;
            game.z = (float)WORLD_DEPTH * 0.5f;
            game.pitch = 0.0f;
            voxel_renderer_set_lod_enabled(1);
            voxel_renderer_set_section_skip(1);
            /* A budget far beyond any real ray — the skip crosses an empty
               section in one step and a steep ray needs a handful more to
               reach terrain — so a miss can only come from the world border
               or from missing data, never from the walk giving up early. */
            voxel_renderer_set_ray_budget(4000, 0.0f, 0.0f);
            voxel_renderer_reset_lod_stats();

            int misses = 0, hazes = 0, solids = 0, checked = 0;
            for (int i = 0; i < 8; ++i) {
                game.yaw = (float)i * 0.7853982f;   /* eight level bearings */
                for (int py = 0; py < HEIGHT; py += 7) {
                    for (int px = 0; px < WIDTH; px += 7) {
                        float rx, ry, rz;
                        pixel_ray(&game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);
                        if (ry > 0.0f) continue;
                        ++checked;
                        uint8_t block = 0;
                        float d = 0.0f;
                        int bx = 0, by = 0, bz = 0;
                        if (!probe_cast(&game, rx, ry, rz, &block, &d, &bx,
                                        &by, &bz)) {
                            if (misses == 0) {
                                LodStats st;
                                int dbg_axis = 0, dbg_step = 0;
                                voxel_renderer_reset_lod_stats();
                                voxel_renderer_trace_cast(24);
                                voxel_renderer_debug_cast(&game, rx, ry, rz, 0,
                                                          &block, &dbg_axis,
                                                          &dbg_step, &d, &bx,
                                                          &by, &bz);
                                voxel_renderer_trace_cast(0);
                                voxel_renderer_get_lod_stats(&st);
                                fprintf(stderr,
                                        "first sky ray: dir (%.3f,%.3f,%.3f) "
                                        "at %.1f, cell (%d,%d,%d) block %u "
                                        "(detailed cells %llu lod1 cells %llu "
                                        "budget cell (%d,%d,%d) | misses "
                                        "init %llu world %llu detailed %llu "
                                        "lod1 %llu)\n",
                                        (double)rx, (double)ry, (double)rz,
                                        (double)d, bx, by, bz,
                                        (unsigned)block,
                                        (unsigned long long)st.cells[0],
                                        (unsigned long long)st.cells[1],
                                        st.budget_x, st.budget_y, st.budget_z,
                                        (unsigned long long)st.miss_init,
                                        (unsigned long long)st.miss_world,
                                        (unsigned long long)st.miss_budget,
                                        (unsigned long long)st.miss_lod1);
                            }
                            ++misses;
                        } else if (block == PROBE_HAZE) {
                            ++hazes;
                        } else if (block != BLOCK_AIR) {
                            ++solids;
                        }
                    }
                }
            }
            {
                LodStats end;
                voxel_renderer_get_lod_stats(&end);
                fprintf(stderr,
                        "haze probe: %d checked, %d misses, %d haze, %d "
                        "solids | misses init %llu world %llu detailed %llu "
                        "lod1 %llu\n",
                        checked, misses, hazes, solids,
                        (unsigned long long)end.miss_init,
                        (unsigned long long)end.miss_world,
                        (unsigned long long)end.miss_budget,
                        (unsigned long long)end.miss_lod1);
            }
            if (checked < 500) {
                fputs("haze probe barely sampled any rays\n", stderr);
                return 16;
            }
            if (misses != 0) {
                fprintf(stderr,
                        "LOD turned %d of %d rays with no data into open sky\n",
                        misses, checked);
                return 16;
            }
            if (hazes < 200) {
                fprintf(stderr,
                        "missing distant cells never reached the haze path "
                        "(%d haze, %d solids)\n",
                        hazes, solids);
                return 16;
            }
        }

        /* --- The section skip must not stall on a section face ------------ */
        {
            /* Regression: the skip measured the section-exit t from the camera
               origin, so a camera sitting exactly on a section face (x or z a
               multiple of 16) computed an exit t equal to the t it already had
               and jumped back into the box it had just left — an endless
               two-cell cycle that never advanced and burned the whole ray
               budget, which the test then saw as open sky. A camera at a
               section corner, high in open air, must now answer identically
               with the skip on and with it off, and no ray may die of budget. */
            float corner_y = (float)WORLD_HEIGHT - 2.0f;
            uint8_t corner_probe = BLOCK_AIR;
            while (corner_y >= 100.0f &&
                   (worldgen_block_at(game.seed, MINENANO_WORLDGEN_VERSION,
                                      WORLD_WIDTH / 2, (int)corner_y,
                                      WORLD_DEPTH / 2, &corner_probe) !=
                        WORLDGEN_OK ||
                    corner_probe != BLOCK_AIR))
                corner_y -= 1.0f;
            if (corner_y < 100.0f) {
                fputs("no open air at altitude for the section-face test\n",
                      stderr);
                return 17;
            }
            game.x = (float)WORLD_WIDTH * 0.5f;   /* 432 = 27 * 16: a face */
            game.y = corner_y;
            game.z = (float)WORLD_DEPTH * 0.5f;   /* 432 = 27 * 16: a face */
            game.pitch = 0.0f;
            voxel_renderer_set_lod_enabled(1);
            voxel_renderer_set_ray_budget(4000, 0.0f, 0.0f);
            int compared = 0;
            for (int i = 0; i < 8; ++i) {
                game.yaw = (float)i * 0.7853982f;
                for (int py = 0; py < HEIGHT; py += 7) {
                    for (int px = 0; px < WIDTH; px += 7) {
                        float rx, ry, rz;
                        float d_on = 0.0f, d_off = 0.0f;
                        uint8_t b_on = 0, b_off = 0;
                        int x_on = 0, y_on = 0, z_on = 0;
                        int x_off = 0, y_off = 0, z_off = 0;
                        pixel_ray(&game, WIDTH, HEIGHT, px, py, &rx, &ry, &rz);

                        voxel_renderer_set_section_skip(1);
                        voxel_renderer_reset_lod_stats();
                        const int hit_on = probe_cast(&game, rx, ry, rz, &b_on,
                                                      &d_on, &x_on, &y_on,
                                                      &z_on);
                        LodStats st;
                        voxel_renderer_get_lod_stats(&st);
                        voxel_renderer_set_section_skip(0);
                        const int hit_off = probe_cast(&game, rx, ry, rz, &b_off,
                                                       &d_off, &x_off, &y_off,
                                                       &z_off);
                        voxel_renderer_set_section_skip(1);
                        if (st.miss_budget != 0) {
                            fprintf(stderr,
                                    "section-face ray burned its budget with "
                                    "the skip on: dir (%.3f,%.3f,%.3f), last "
                                    "cell (%d,%d,%d)\n",
                                    (double)rx, (double)ry, (double)rz,
                                    st.budget_x, st.budget_y, st.budget_z);
                            return 17;
                        }
                        if (hit_on != hit_off || b_on != b_off ||
                            fabsf(d_on - d_off) > 1.0e-3f ||
                            x_on != x_off || y_on != y_off || z_on != z_off) {
                            fprintf(stderr,
                                    "section-face skip mismatch: on(%d,%u,"
                                    "%.4f,(%d,%d,%d)) off(%d,%u,%.4f,"
                                    "(%d,%d,%d)) dir (%.3f,%.3f,%.3f)\n",
                                    hit_on, (unsigned)b_on, (double)d_on, x_on,
                                    y_on, z_on, hit_off, (unsigned)b_off,
                                    (double)d_off, x_off, y_off, z_off,
                                    (double)rx, (double)ry, (double)rz);
                            return 17;
                        }
                        ++compared;
                    }
                }
            }
            if (compared < 400) {
                fprintf(stderr,
                        "section-face test barely sampled any rays (%d)\n",
                        compared);
                return 17;
            }
            fprintf(stderr, "section-face skip: %d rays, budget burns 0\n",
                    compared);
        }

        game.x = save_x;
        game.y = save_y;
        game.z = save_z;
        game.yaw = save_yaw;
        game.pitch = save_pitch;
        voxel_renderer_set_lod_enabled(1);
        voxel_renderer_set_ray_budget(0, 0.0f, 0.0f);   /* back to presets */
    }

    /* --- Biome tint shifts grass but never stone ----------------------- */
    {
        uint64_t grass_plains = 0, grass_taiga = 0;
        uint64_t stone_plains = 0, stone_taiga = 0;
        const int ok =
            material_hash(&game, &fb, BLOCK_GRASS, BIOME_PLAINS, &grass_plains) &&
            material_hash(&game, &fb, BLOCK_GRASS, BIOME_TAIGA, &grass_taiga) &&
            material_hash(&game, &fb, BLOCK_STONE, BIOME_PLAINS, &stone_plains) &&
            material_hash(&game, &fb, BLOCK_STONE, BIOME_TAIGA, &stone_taiga);
        if (!ok) {
            fputs("renderer could not build a biome-tint scene\n", stderr);
            game_free(&game);
            free(fb.pixels);
            voxel_renderer_shutdown();
            return 8;
        }
        if (grass_plains == grass_taiga) {
            fputs("grass does not respond to biome tint\n", stderr);
            game_free(&game);
            free(fb.pixels);
            voxel_renderer_shutdown();
            return 9;
        }
        if (stone_plains != stone_taiga) {
            fputs("stone must not be biome-tinted\n", stderr);
            game_free(&game);
            free(fb.pixels);
            voxel_renderer_shutdown();
            return 10;
        }
    }

    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    puts("240x240 voxel renderer smoke checks passed");
    return 0;
}
