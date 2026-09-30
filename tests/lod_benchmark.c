/* Isolated A/B harness for the distant LOD1 level.
 *
 * Renders the same world, the same camera and the same day phase twice — once
 * with the detailed window only (LOD off) and once with LOD1 enabled — and
 * reports frame time, cells traversed per ray by level, resident detailed
 * columns, LOD bytes and how far the horizon actually resolves.
 *
 * The claim under test is not "it is faster": the empty-section skip already
 * made distance cheap. The claim is that the horizon grows while the resident
 * detailed window stays exactly 25 columns and the frame time does not grow
 * with it. DESKTOP BENCHMARK — no RG Nano number is implied. */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define PROBE_STRIDE 3            /* pixel step for the distance probe */

/* Same pseudo-block the renderer uses for "nothing loaded here". */
#define PROBE_HAZE 255u

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds = (uint64_t)(count.QuadPart / frequency.QuadPart);
    const uint64_t remainder = (uint64_t)(count.QuadPart % frequency.QuadPart);
    return seconds * 1000000000u + remainder * 1000000000u /
           (uint64_t)frequency.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}
#endif

static int compare_u64(const void *left, const void *right) {
    const uint64_t a = *(const uint64_t *)left;
    const uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

/* What a grid of real rays resolved to: terrain, haze at the edge of the
   resident data, or open sky. Used to state the visible distance instead of
   inferring it from frame time. */
typedef struct {
    int rays;
    int terrain;
    int haze;
    int sky;
    float max_terrain_distance;
} Horizon;

static void probe_horizon(const Game *game, Horizon *out) {
    const int w = voxel_renderer_width();
    const int h = voxel_renderer_height();
    const float cos_p = cosf(game->pitch), sin_p = sinf(game->pitch);
    const float sin_y = sinf(game->yaw), cos_y = cosf(game->yaw);
    const float fw_x = sin_y * cos_p, fw_y = sin_p, fw_z = cos_y * cos_p;
    const float rt_x = cos_y * 0.68f, rt_z = -sin_y * 0.68f;
    const float up_x = -sin_y * sin_p * 0.68f, up_y = cos_p * 0.68f;
    const float up_z = -cos_y * sin_p * 0.68f;
    const float inv_half_w = 2.0f / (float)w;
    const float inv_half_h = 2.0f / (float)h;
    const float base_screen_x = -((float)w * 0.5f - 0.5f) * inv_half_w;

    memset(out, 0, sizeof(*out));
    for (int y = 0; y < h; y += PROBE_STRIDE) {
        const float screen_y =
            ((float)h * 0.5f - ((float)y + 0.5f)) * inv_half_h;
        for (int x = 0; x < w; x += PROBE_STRIDE) {
            const float rx =
                fw_x + rt_x * base_screen_x + rt_x * inv_half_w * (float)x +
                up_x * screen_y;
            const float ry = fw_y + up_y * screen_y;
            const float rz =
                fw_z + rt_z * base_screen_x + rt_z * inv_half_w * (float)x +
                up_z * screen_y;
            uint8_t id = 0;
            int axis = 0, step = 0, bx = 0, by = 0, bz = 0;
            float distance = 0.0f;
            ++out->rays;
            if (!voxel_renderer_debug_cast(game, rx, ry, rz, 0, &id, &axis,
                                           &step, &distance, &bx, &by, &bz)) {
                ++out->sky;
                continue;
            }
            if (id == PROBE_HAZE) {
                ++out->haze;
                continue;
            }
            ++out->terrain;
            if (distance > out->max_terrain_distance)
                out->max_terrain_distance = distance;
        }
    }
}

/* Deterministic cameras. Every scene stands inside the resident window so the
   near field is identical between the two runs; only the horizon differs. */
static int pick_scene(Game *game, const char *scene, float *out_x, float *out_y,
                      float *out_z, float *out_yaw, float *out_pitch) {
    const int cx = (int)game->x, cz = (int)game->z;
    int best_x = cx, best_z = cz, best_value = -1;
    int found = 0;

    if (strcmp(scene, "relief") == 0) {
        /* Highest column in a 64x64 box, looking at the lowest: mountains,
           slopes and whatever the horizon holds behind them. */
        int low_h = 1 << 30, low_x = cx, low_z = cz;
        for (int z = cz - 32; z <= cz + 32; z += 2) {
            for (int x = cx - 32; x <= cx + 32; x += 2) {
                int h = -1;
                for (int y = WORLD_HEIGHT - 1; y >= 0; --y) {
                    if (game_block(game, x, y, z) != BLOCK_AIR) { h = y; break; }
                }
                if (h < 0) continue;
                found = 1;
                if (h > best_value) { best_value = h; best_x = x; best_z = z; }
                if (h < low_h) { low_h = h; low_x = x; low_z = z; }
            }
        }
        if (!found) return 0;
        *out_yaw = atan2f((float)(low_x - best_x), (float)(low_z - best_z));
        *out_pitch = -0.30f;
    } else if (strcmp(scene, "flat") == 0) {
        /* Flattest column: the column whose four neighbours agree with it. */
        int best_spread = 1 << 30;
        for (int z = cz - 32; z <= cz + 32; z += 2) {
            for (int x = cx - 32; x <= cx + 32; x += 2) {
                int h[5], n = 0;
                const int offsets[5][2] = {{0, 0}, {-2, 0}, {2, 0}, {0, -2},
                                           {0, 2}};
                for (int i = 0; i < 5; ++i) {
                    h[n] = -1;
                    for (int y = WORLD_HEIGHT - 1; y >= 0; --y) {
                        if (game_block(game, x + offsets[i][0], y,
                                       z + offsets[i][1]) != BLOCK_AIR) {
                            h[n] = y;
                            break;
                        }
                    }
                    if (h[n] < 0) { n = -1; break; }
                    ++n;
                }
                if (n != 5) continue;
                int lo = h[0], hi = h[0];
                for (int i = 1; i < 5; ++i) {
                    if (h[i] < lo) lo = h[i];
                    if (h[i] > hi) hi = h[i];
                }
                found = 1;
                if (hi - lo < best_spread) {
                    best_spread = hi - lo;
                    best_x = x;
                    best_z = z;
                    best_value = h[0];
                }
            }
        }
        if (!found || best_spread > 4) return 0;
        *out_yaw = 0.0f;
        *out_pitch = -0.12f;
        *out_x = (float)best_x + 0.5f;
        *out_z = (float)best_z + 0.5f;
        *out_y = (float)best_value + 1.0f + 1.62f;
        return 1;
    } else if (strcmp(scene, "water") == 0) {
        /* Nearest sea column that still has water ahead of it, located with
           the generator oracle rather than the resident cache: the nearest
           water sits outside the 5x5 window, so the caller recentres
           streaming on this camera before rendering. */
        int best_distance = -1;
        for (int z = cz - 320; z <= cz + 320; z += 2) {
            for (int x = cx - 320; x <= cx + 320; x += 2) {
                uint8_t here = BLOCK_AIR, ahead = BLOCK_AIR, side = BLOCK_AIR;
                if (worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION, x,
                                      WORLD_SEA_LEVEL, z, &here) != WORLDGEN_OK ||
                    worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION, x,
                                      WORLD_SEA_LEVEL, z + 4, &ahead) !=
                        WORLDGEN_OK ||
                    worldgen_block_at(SEED, MINENANO_WORLDGEN_VERSION, x + 4,
                                      WORLD_SEA_LEVEL, z, &side) != WORLDGEN_OK)
                    continue;
                if (here != BLOCK_WATER || ahead != BLOCK_WATER ||
                    side != BLOCK_WATER)
                    continue;
                const int dx = x - cx, dz = z - cz;
                const int distance = dx * dx + dz * dz;
                if (best_distance >= 0 && distance >= best_distance) continue;
                best_distance = distance;
                best_x = x;
                best_z = z;
                found = 1;
            }
        }
        if (!found) return 0;
        *out_yaw = 0.0f;
        *out_pitch = -0.22f;
        *out_x = (float)best_x + 0.5f;
        *out_z = (float)best_z + 0.5f;
        *out_y = (float)WORLD_SEA_LEVEL + 2.4f;
        return 1;
    } else {
        return 0;
    }

    *out_x = (float)best_x + 0.5f;
    *out_z = (float)best_z + 0.5f;
    *out_y = (float)best_value + 2.0f + 1.62f;
    return 1;
}

static int write_ppm(const char *path, const uint32_t *pixels, int width,
                     int height) {
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    (void)fprintf(file, "P6\n%d %d\n255\n", width, height);
    for (size_t i = 0; i < (size_t)width * (size_t)height; ++i) {
        const unsigned char rgb[3] = {
            (unsigned char)(pixels[i] >> 16), (unsigned char)(pixels[i] >> 8),
            (unsigned char)pixels[i]
        };
        if (fwrite(rgb, sizeof(rgb), 1, file) != 1) {
            fclose(file);
            return 0;
        }
    }
    fclose(file);
    return 1;
}

/* Visual A/B of the distant level on one frozen frame: the same seed, camera,
   day phase, resolution and caches, only the distant level toggled. Dumps both
   frames, the detail-band mask, the amplified detail-band difference, and the
   occupancy-skip A/B frame, and reports the numbers.

   The claim being checked is not "they look similar": it is that the two
   frames agree on *which* pixels the detailed walk produced, and that every
   such pixel is byte-identical. Everything the distant level is allowed to
   change is outside that band. */
static void lod_equivalence_report(const Game *game, Fbdev *fb,
                                   const char *scene, const char *prefix) {
    const int w = fb->width, h = fb->height;
    const size_t count = (size_t)w * (size_t)h;
    uint32_t *frame_off = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *band = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *diff = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint8_t *map_off = (uint8_t *)malloc(count);
    uint8_t *map_on = (uint8_t *)malloc(count);
    if (!frame_off || !band || !diff || !map_off || !map_on) {
        free(frame_off); free(band); free(diff); free(map_off); free(map_on);
        return;
    }

    /* A budget far beyond any real ray so neither variant is measuring the
       budget, and the distant cache filled so the comparison is not vacuous. */
    voxel_renderer_set_ray_budget(2000, 400.0f, 400.0f);
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;

    voxel_renderer_set_source_map(1);
    voxel_renderer_set_lod_enabled(0);
    voxel_renderer_draw(fb, game);
    memcpy(frame_off, fb->pixels, count * sizeof(uint32_t));
    voxel_renderer_get_source_map(map_off, count);

    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_draw(fb, game);
    voxel_renderer_get_source_map(map_on, count);
    voxel_renderer_set_source_map(0);

    size_t lod0_checked = 0, lod0_mismatch = 0, band_disagreement = 0;
    size_t water_changed = 0, lod1_pixels = 0, haze_pixels = 0;
    (void)0;
    int water_max_delta = 0;
    for (size_t i = 0; i < count; ++i) {
        const int off_lod0 = map_off[i] == LOD_SOURCE_LOD0;
        const int on_lod0 = map_on[i] == LOD_SOURCE_LOD0;
        if (off_lod0 != on_lod0) ++band_disagreement;
        if (map_on[i] == LOD_SOURCE_LOD1) ++lod1_pixels;
        if (map_on[i] == LOD_SOURCE_HAZE) ++haze_pixels;
        if (map_on[i] == LOD_SOURCE_WATER && frame_off[i] != fb->pixels[i]) {
            ++water_changed;
            /* A translucent water pixel is a fixed-weight blend of the front
               hit and whatever is behind it. The front hit is detailed and
               identical in both frames; only the background can move, and it
               moves at the blend weight. So the change is *bounded*, and the
               bound is checkable: if a water pixel moved further than the
               weight allows, the difference is not the distant level showing
               through the water and something else is wrong. */
            const uint32_t a = frame_off[i], b = fb->pixels[i];
            const int dr = abs((int)((a >> 16) & 0xffu) - (int)((b >> 16) & 0xffu));
            const int dg = abs((int)((a >> 8) & 0xffu) - (int)((b >> 8) & 0xffu));
            const int db = abs((int)(a & 0xffu) - (int)(b & 0xffu));
            const int delta = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
            if (delta > water_max_delta) water_max_delta = delta;
        }
        /* Mask and difference images: the band in green, any mismatch in red. */
        if (on_lod0) {
            ++lod0_checked;
            if (frame_off[i] != fb->pixels[i]) {
                ++lod0_mismatch;
                diff[i] = 0x0000ffu;                 /* red = must not happen */
                band[i] = 0x0000ffu;
            } else {
                diff[i] = 0x000000u;
                band[i] = 0x00c000u;                 /* green = detail band */
            }
        } else {
            band[i] = 0x202020u;
            diff[i] = 0x000000u;
        }
    }

    char path[512];
    (void)snprintf(path, sizeof(path), "%s-lod-off.ppm", prefix);
    (void)write_ppm(path, frame_off, w, h);
    (void)snprintf(path, sizeof(path), "%s-lod-on.ppm", prefix);
    (void)write_ppm(path, fb->pixels, w, h);
    (void)snprintf(path, sizeof(path), "%s-lod0-band.ppm", prefix);
    (void)write_ppm(path, band, w, h);
    (void)snprintf(path, sizeof(path), "%s-lod0-diff.ppm", prefix);
    (void)write_ppm(path, diff, w, h);

    /* Occupancy-skip A/B on the same frozen frame: the flag it reads must not
       change a single pixel, or everything above describes a different image. */
    LodStats stats_off = {0}, stats_on = {0};
    uint8_t *land_off = (uint8_t *)malloc(count);
    uint8_t *land_on = (uint8_t *)malloc(count);
    float *dist_off = (float *)malloc(count * sizeof(float));
    float *dist_on = (float *)malloc(count * sizeof(float));
    uint32_t *cell_off = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *cell_on = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint8_t *land_off_use = land_off, *land_on_use = land_on;
    float *dist_off_use = dist_off, *dist_on_use = dist_on;
    uint32_t *cell_off_use = cell_off, *cell_on_use = cell_on;
    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_lod_stats(1);
    voxel_renderer_set_landing_map(land_off != NULL);
    voxel_renderer_set_lod1_section_skip(0);
    voxel_renderer_draw(fb, game);
    voxel_renderer_get_lod_stats(&stats_off);
    if (land_off)
        voxel_renderer_get_landing_map(land_off, dist_off, cell_off, count);
    memcpy(frame_off, fb->pixels, count * sizeof(uint32_t));
    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_draw(fb, game);
    voxel_renderer_get_lod_stats(&stats_on);
    if (land_on)
        voxel_renderer_get_landing_map(land_on, dist_on, cell_on, count);
    voxel_renderer_set_landing_map(0);
    voxel_renderer_set_lod_stats(0);
    (void)land_off_use; (void)land_on_use;
    (void)dist_off_use; (void)dist_on_use;
    (void)cell_off_use; (void)cell_on_use;
    fprintf(stderr,
            "  skip A/B work: LOD1 cells %lld -> %lld, rays into LOD1 %lld -> "
            "%lld, unknown(haze) %lld -> %lld, budget(haze) %lld -> %lld\n",
            (long long)stats_off.cells[1], (long long)stats_on.cells[1],
            (long long)stats_off.lod1_rays, (long long)stats_on.lod1_rays,
            (long long)stats_off.lod1_unknown, (long long)stats_on.lod1_unknown,
            (long long)stats_off.lod1_budget, (long long)stats_on.lod1_budget);
    /* Is each configuration even stable across two draws of its own settings?
       If it is not, a difference between the configurations is state moving
       between draws (a stream step, a warm cache) and not the switch. */
    size_t self_off = 0, self_on = 0;
    voxel_renderer_set_lod1_section_skip(0);
    voxel_renderer_draw(fb, game);
    {   /* frame_off still holds the first skip-off frame */
        for (size_t i = 0; i < count; ++i)
            if (frame_off[i] != fb->pixels[i]) ++self_off;
    }
    voxel_renderer_set_lod1_section_skip(1);
    memcpy(frame_off, fb->pixels, count * sizeof(uint32_t));   /* skip-on, 1st */
    voxel_renderer_draw(fb, game);
    for (size_t i = 0; i < count; ++i)
        if (frame_off[i] != fb->pixels[i]) ++self_on;
    fprintf(stderr, "  repeat-draw stability: skip off %zu px, skip on %zu px\n",
            self_off, self_on);
    voxel_renderer_set_lod1_section_skip(0);
    voxel_renderer_draw(fb, game);
    memcpy(frame_off, fb->pixels, count * sizeof(uint32_t));
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_draw(fb, game);
    size_t skip_diff = 0;
    int skip_max = 0;
    size_t skip_first = (size_t)-1;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t a = frame_off[i], b = fb->pixels[i];
        if (a == b) continue;
        if (skip_first == (size_t)-1) skip_first = i;
        ++skip_diff;
        const int dr = abs((int)((a >> 16) & 0xffu) - (int)((b >> 16) & 0xffu));
        const int dg = abs((int)((a >> 8) & 0xffu) - (int)((b >> 8) & 0xffu));
        const int db = abs((int)(a & 0xffu) - (int)(b & 0xffu));
        const int delta = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
        if (delta > skip_max) skip_max = delta;
    }

    /* The water blend weight is 96/256, so a translucent pixel cannot move by
       more than that fraction of full scale if the only thing that changed is
       what is behind the water. */
    const int water_bound = 96 * 255 / 256;
    fprintf(stderr,
            "%s: detail band %zu px, %zu changed, %zu band disagreements; "
            "distant hits %zu px, haze %zu px, translucent water changed %zu "
            "(max delta %d, bound %d)%s; occupancy skip %zu px differ "
            "(max delta %d)%s\n",
            scene, lod0_checked, lod0_mismatch, band_disagreement, lod1_pixels,
            haze_pixels, water_changed, water_max_delta, water_bound,
            water_max_delta <= water_bound ? "" : "  ** OUT OF BOUNDS **",
            skip_diff, skip_max, skip_diff == 0 ? "" : "  ** NOT IDENTICAL **");
    if (skip_diff && skip_first != (size_t)-1) {
        const size_t sx = skip_first % (size_t)w;
        const size_t sy = skip_first / (size_t)w;
        fprintf(stderr,
                "  first occupancy-skip difference at (%zu,%zu): "
                "skip off #%06x (path %d), skip on #%06x (path %d)\n",
                sx, sy, (unsigned)(frame_off[skip_first] & 0xffffffu),
                (int)map_off[skip_first],
                (unsigned)(fb->pixels[skip_first] & 0xffffffu),
                (int)map_on[skip_first]);
        if (land_off && land_on) {
            const uint32_t c_off = cell_off[skip_first];
            const uint32_t c_on = cell_on[skip_first];
            fprintf(stderr,
                    "    landing off: block %u at %.3f blocks, cell "
                    "(%u,%u,%u) face %u/%d | on: block %u at %.3f blocks, "
                    "cell (%u,%u,%u) face %u/%d\n",
                    (unsigned)land_off[skip_first], (double)dist_off[skip_first],
                    (unsigned)(c_off & 0x1ffu),
                    (unsigned)((c_off >> 9) & 0x3fu),
                    (unsigned)((c_off >> 15) & 0x1ffu),
                    (unsigned)((c_off >> 24) & 0x3u),
                    (int)(((c_off >> 26) & 0x3u)) - 1,
                    (unsigned)land_on[skip_first], (double)dist_on[skip_first],
                    (unsigned)(c_on & 0x1ffu),
                    (unsigned)((c_on >> 9) & 0x3fu),
                    (unsigned)((c_on >> 15) & 0x1ffu),
                    (unsigned)((c_on >> 24) & 0x3u),
                    (int)(((c_on >> 26) & 0x3u)) - 1);
        }
        free(land_off); free(land_on); free(dist_off); free(dist_on);
        free(cell_off); free(cell_on);
    }
    if (lod0_mismatch != 0 || band_disagreement != 0 ||
        water_max_delta > water_bound || skip_diff != 0)
        fputs("LOD equivalence FAILED — see the line above\n", stderr);
    free(frame_off);
    free(band);
    free(diff);
    free(map_off);
    free(map_on);
}

/* Visual + accounting A/B of the experimental LOD1 post-fog cap on one frozen
   frame: the same seed, camera, day phase, budget and caches, only the cap
   toggled. The cap claims to stop walking a level or descending ray once its
   distance has reached the point where shade_hit clamps the fog to MAX_FOG,
   so the claim this checks is the sharp one: every pixel it touches must come
   out byte-identical, because the stopped pixel and the walked-to pixel are
   the same arithmetic.

   Each differing pixel is classified two ways: by the source path each frame
   used (the provenance map — terrain, distant hit, haze, water, sky) and by
   the sign of ry, since the cap only ever claims rays that do not climb. Any
   pixel with ry > 0 differing is a rule violation, not a rounding artefact. */
static void post_fog_cap_report(const Game *game, Fbdev *fb, const char *scene,
                                const char *prefix) {
    const int w = fb->width, h = fb->height;
    const size_t count = (size_t)w * (size_t)h;
    uint32_t *frame_off = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *frame_on = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint32_t *diff = (uint32_t *)malloc(count * sizeof(uint32_t));
    uint8_t *map_off = (uint8_t *)malloc(count);
    uint8_t *map_on = (uint8_t *)malloc(count);
    if (!frame_off || !frame_on || !diff || !map_off || !map_on) {
        free(frame_off); free(frame_on); free(diff); free(map_off);
        free(map_on);
        return;
    }

    /* Shipping configuration, so the picture under test is the real one. */
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    if (game->lod)
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game->lod)) break;

    LodStats stats_off, stats_on;
    voxel_renderer_set_source_map(1);

    voxel_renderer_set_lod1_post_fog_cap(0);
    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_lod_stats(1);
    voxel_renderer_draw(fb, game);
    voxel_renderer_set_lod_stats(0);
    voxel_renderer_get_lod_stats(&stats_off);
    voxel_renderer_draw(fb, game);
    memcpy(frame_off, fb->pixels, count * sizeof(uint32_t));
    voxel_renderer_get_source_map(map_off, count);

    voxel_renderer_set_lod1_post_fog_cap(1);
    voxel_renderer_reset_lod_stats();
    voxel_renderer_set_lod_stats(1);
    voxel_renderer_draw(fb, game);
    voxel_renderer_set_lod_stats(0);
    voxel_renderer_get_lod_stats(&stats_on);
    voxel_renderer_draw(fb, game);
    memcpy(frame_on, fb->pixels, count * sizeof(uint32_t));
    voxel_renderer_get_source_map(map_on, count);

    voxel_renderer_set_source_map(0);
    /* Back to the shipping default (cap ON), so whatever runs after this
       report measures the configuration users get. */
    voxel_renderer_set_lod1_post_fog_cap(1);

    static const char *const source_name[5] = {
        "sky/miss", "detail", "LOD1", "haze", "water"
    };
    size_t pair[5][5];
    memset(pair, 0, sizeof(pair));
    size_t differ = 0, above = 0, below = 0;
    int max_delta = 0;
    long sum_delta = 0;
    int min_x = w, min_y = h, max_x = -1, max_y = -1;
    for (int y = 0; y < h; ++y) {
        /* The renderer's own basis: ry depends on the row only, so this is the
           exact direction those pixels were cast with, not an estimate. */
        const float cos_p = cosf(game->pitch);
        const float screen_y = ((float)h * 0.5f - ((float)y + 0.5f)) *
                               (2.0f / (float)h);
        const float ry = sinf(game->pitch) + cos_p * 0.68f * screen_y;
        for (int x = 0; x < w; ++x) {
            const size_t i = (size_t)y * (size_t)w + (size_t)x;
            const uint32_t a = frame_off[i], b = frame_on[i];
            diff[i] = a == b ? 0x000000u : 0x0000ffu;
            if (a == b) continue;
            ++differ;
            if (ry > 0.0f) ++above;
            else ++below;
            const int da = abs((int)((a >> 16) & 0xffu) -
                               (int)((b >> 16) & 0xffu));
            const int dg = abs((int)((a >> 8) & 0xffu) -
                               (int)((b >> 8) & 0xffu));
            const int db = abs((int)(a & 0xffu) - (int)(b & 0xffu));
            const int pixel_max = da > dg ? (da > db ? da : db)
                                          : (dg > db ? dg : db);
            if (pixel_max > max_delta) max_delta = pixel_max;
            sum_delta += da + dg + db;
            if (x < min_x) min_x = x;
            if (y < min_y) min_y = y;
            if (x > max_x) max_x = x;
            if (y > max_y) max_y = y;
            const int from = map_off[i] <= 4 ? map_off[i] : 3;
            const int to = map_on[i] <= 4 ? map_on[i] : 3;
            ++pair[from][to];
        }
    }

    char bbox[64];
    if (differ)
        (void)snprintf(bbox, sizeof(bbox), "x %d..%d, y %d..%d",
                       min_x, max_x, min_y, max_y);
    else
        (void)snprintf(bbox, sizeof(bbox), "-");
    fprintf(stderr,
            "%s post-fog cap A/B: %zu/%zu px differ (%.4f%%), max delta %d, "
            "mean delta %.4f, bbox %s; above horizon %zu, at/below %zu\n",
            scene, differ, count, 100.0 * (double)differ / (double)count,
            max_delta,
            differ ? (double)sum_delta / (double)(differ * 3) : 0.0,
            bbox, above, below);
    if (differ) {
        fputs("  differing pixels by source path (off -> on):", stderr);
        for (int a = 0; a < 5; ++a)
            for (int b = 0; b < 5; ++b)
                if (pair[a][b])
                    fprintf(stderr, " %s->%s %zu", source_name[a],
                            source_name[b], pair[a][b]);
        fputc('\n', stderr);
        if (above)
            fputs("  ** climbing rays changed - the cap rule is violated "
                  "**\n",
                  stderr);
    }
    fprintf(stderr,
            "  work: LOD1 cells %llu -> %llu (%+lld), probes %llu -> %llu, "
            "cap stops %llu; LOD1 walk %.3f -> %.3f ms\n",
            (unsigned long long)stats_off.cells[1],
            (unsigned long long)stats_on.cells[1],
            (long long)stats_on.cells[1] - (long long)stats_off.cells[1],
            (unsigned long long)stats_off.lod_lookups,
            (unsigned long long)stats_on.lod_lookups,
            (unsigned long long)stats_on.lod1_cap_stops,
            (double)stats_off.ns_cast_lod1 / 1e6,
            (double)stats_on.ns_cast_lod1 / 1e6);

    if (prefix) {
        char path[512];
        (void)snprintf(path, sizeof(path), "%s-cap-off.ppm", prefix);
        (void)write_ppm(path, frame_off, w, h);
        (void)snprintf(path, sizeof(path), "%s-cap-on.ppm", prefix);
        (void)write_ppm(path, frame_on, w, h);
        (void)snprintf(path, sizeof(path), "%s-cap-diff.ppm", prefix);
        (void)write_ppm(path, diff, w, h);
    }
    free(frame_off);
    free(frame_on);
    free(diff);
    free(map_off);
    free(map_on);
}

/* Interleaved A/B.
 *
 * Host timing drifts by tens of percent between runs, so a single
 * "all off, then all on" pass cannot resolve a few-millisecond difference.
 * Alternating the two states block by block, many times over, and taking the
 * median of the per-repetition differences cancels the drift instead of
 * averaging it into the answer.
 *
 * `what` selects the pair under test:
 *   0 = distant level off vs on (the cost the level adds, shipping config)
 *   1 = LOD1 occupancy skip off vs on, with the level on (what the fix saved)
 *   2 = experimental LOD1 post-fog cap off vs on, with the level on (the
 *       saving the cap would buy, on the same picture it must not change)
 *   3 = BETA173 lighting pass 1 off vs on: the pre-pass per-orientation
 *       factors against the shipping ones. The change is a value swap inside
 *       a table the shading already reads, so the expected cost is zero and
 *       this arm exists to show that rather than assert it.
 *   4 = BETA173 fog pass off vs on: the pre-pass linear law against the
 *       shipping quadratic. Unlike arm 3 this one *is* new code in the hot
 *       path — one extra multiply and a compare per shaded pixel — so the
 *       timing is the measurement, and a section-hash proof would not apply.
 */
static void interleaved_ab(Game *game, Fbdev *fb, const char *scene,
                           int repetitions, int block, int what) {
    enum { MAX_REPS = 32 };
    if (repetitions < 1) repetitions = 1;
    if (repetitions > MAX_REPS) repetitions = MAX_REPS;
    if (block < 4) block = 4;
    uint64_t *samples = (uint64_t *)malloc((size_t)block * sizeof(uint64_t));
    if (!samples) return;

    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);

    double deltas[MAX_REPS];
    double base_med[MAX_REPS];
    for (int r = 0; r < repetitions; ++r) {
        for (int m = 0; m < 2; ++m) {
            if (what == 0) voxel_renderer_set_lod_enabled(m);
            else if (what == 1) voxel_renderer_set_lod1_section_skip(m);
            else if (what == 3) voxel_renderer_set_face_shade_pass1(m);
            else if (what == 4) voxel_renderer_set_fog_legacy(m);
            else voxel_renderer_set_lod1_post_fog_cap(m);
            for (int i = 0; i < 3; ++i) voxel_renderer_draw(fb, game);
            for (int i = 0; i < block; ++i) {
                const uint64_t start = now_ns();
                voxel_renderer_draw(fb, game);
                const uint64_t end = now_ns();
                samples[i] = end > start ? end - start : 1;
            }
            qsort(samples, (size_t)block, sizeof(uint64_t), compare_u64);
            const double median = (double)samples[block / 2] / 1e6;
            if (m == 0) base_med[r] = median;
            else deltas[r] = median - base_med[r];
        }
    }
    double sorted[MAX_REPS];
    memcpy(sorted, deltas, sizeof(double) * (size_t)repetitions);
    for (int i = 1; i < repetitions; ++i) {
        const double value = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > value) {
            sorted[j + 1] = sorted[j];
            --j;
        }
        sorted[j + 1] = value;
    }
    const double median_delta = repetitions % 2
        ? sorted[repetitions / 2]
        : (sorted[repetitions / 2 - 1] + sorted[repetitions / 2]) / 2.0;
    const double base = base_med[repetitions / 2];
    /* Hand the renderer back to the shipping default (cap ON) whatever pair
       was just timed, so the next scene measures what users get. */
    if (what == 2) voxel_renderer_set_lod1_post_fog_cap(1);
    /* The lighting arm leaves the shipping set on, which is its default. */
    if (what == 3) voxel_renderer_set_face_shade_pass1(1);
    if (what == 4) voxel_renderer_set_fog_legacy(0);
    fprintf(stderr,
            "%s interleaved %s: %d reps x %d frames, median %+.3f ms (%+.1f%% "
            "of %.2f ms); deltas",
            scene, what == 0 ? "LOD cost"
                             : what == 1 ? "occupancy-skip saving"
                             : what == 3 ? "lighting pass1 cost"
                             : what == 4 ? "fog pass cost"
                                         : "post-fog cap saving",
            repetitions, block, median_delta,
            base > 0.0 ? 100.0 * median_delta / base : 0.0, base);
    for (int r = 0; r < repetitions; ++r) fprintf(stderr, " %+.2f", deltas[r]);
    fputs(" ms\n", stderr);
    free(samples);
}

static void print_row(const char *scene, const char *mode, const Game *game,
                      int frames, double median_ms, double average_ms,
                      const LodStats *s, const Horizon *hz) {
    const double cells =
        (double)s->cells[0] + (double)s->cells[1];
    const double per_ray = s->rays ? cells / (double)s->rays : 0.0;
    /* Share of the distant walk that ran after fog had already saturated the
       pixel — the part that provably cannot change the image. */
    const double fog_waste =
        s->cells[1] ? 100.0 * (double)s->lod1_fog_steps / (double)s->cells[1]
                    : 0.0;
    /* One specifier per column, in header order. This row used to carry five
       `%llu` where the six work counters need six, so `lod1_fog_steps` was
       read as a double and every column after it was shifted. The counters
       below are appended in the same order they appear in the header above. */
    printf("%s,%s,%d,%d,%d,%.3f,%.3f,"
           "%llu,%llu,%llu,%llu,%llu,%llu,"
           "%.2f,%.1f,%d,%d,%d,%.1f,%d,"
           "%.2f,%.2f,%.2f,%llu,%llu,"
           "%llu,%llu,%llu,%llu,%llu,"
           "%zu,%d,%d\n",
           scene, mode, voxel_renderer_width(), voxel_renderer_height(),
           frames, median_ms, average_ms, (unsigned long long)s->rays,
           (unsigned long long)s->cells[0], (unsigned long long)s->cells[1],
           (unsigned long long)s->lod1_rays,
           (unsigned long long)s->lod1_unknown,
           (unsigned long long)s->lod1_fog_steps, per_ray, fog_waste,
           hz->terrain, hz->haze, hz->sky, (double)hz->max_terrain_distance,
           (int)s->lod1_hit_max_blocks,
           (double)s->ns_cast / 1e6, (double)s->ns_cast_lod1 / 1e6,
           (double)s->ns_shade / 1e6,
           (unsigned long long)s->lod0_hit_pixels,
           (unsigned long long)s->lod1_hit_pixels,
           (unsigned long long)s->world_lookups,
           (unsigned long long)s->lod_lookups,
           (unsigned long long)s->section_skips,
           (unsigned long long)s->lod_cache_hits,
           (unsigned long long)s->lod_cache_misses, lod_bytes(game->lod),
           lod_ready_chunks(game->lod), world_ready_count(game->world));
    fflush(stdout);
}

int main(int argc, char **argv) {
    /* lod_benchmark atlas [frames] [width] [day_phase] [yaw] [pitch]
       [render_dist] [scene] [ab_prefix] */
    if (argc < 2 || argc > 11) return 2;
    const int frames = argc > 2 ? atoi(argv[2]) : 60;
    if (frames < 5 || frames > 10000) return 2;
    if (argc > 3) {
        const int pixels = atoi(argv[3]);
        voxel_renderer_set_size(pixels, pixels);
    }
    const float day_phase = argc > 4 ? strtof(argv[4], NULL) : 0.35f;
    const char *scene = argc > 8 ? argv[8] : "relief";
    /* Optional 9th argument: prefix for the fog-cap visual A/B PPM dump. */
    const char *ab_prefix = argc > 9 ? argv[9] : NULL;
    if (argc > 10) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }

    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) { free(fb.pixels); return 7; }
    game.day_phase = day_phase;

    /* The distant cache must be full before either run, or the A/B would be
       comparing a cold horizon against a warm one. */
    float yaw = 0.0f, pitch = -0.30f;
    if (argc > 5) yaw = strtof(argv[5], NULL);
    if (argc > 6) pitch = strtof(argv[6], NULL);
    game.settings.render_dist = argc > 7 ? (uint8_t)atoi(argv[7]) : 2;
    int preview_applied = 0;
    if (argc > 8) {
        /* The named scene replaces yaw/pitch with a deterministic camera, so
           two runs of the same scene are the same picture. The shared preview
           scenes come first so a PNG capture and this harness' counters always
           describe the same pose; pick_scene keeps the three CSV scenes. */
        const int handled = preview_setup_scene(&game, scene);
        if (handled < 0) {
            fprintf(stderr, "scene '%s' could not be set up\n", scene);
            game_free(&game);
            free(fb.pixels);
            return 8;
        }
        if (handled) preview_applied = 1;
        else if (!pick_scene(&game, scene, &game.x, &game.y, &game.z, &yaw,
                             &pitch)) {
            fprintf(stderr, "scene '%s' not found near the spawn\n", scene);
            game_free(&game);
            free(fb.pixels);
            return 8;
        }
    }
    if (!preview_applied) {
        game.yaw = yaw;
        game.pitch = pitch;
    }

    /* Recentre both caches on the camera (the water scene sits outside the
       spawn window) and drain them completely before anything is timed. */
    world_request_window(game.world, ((int)game.x) >> 4, ((int)game.z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod) {
        lod_request_window(game.lod, (int)game.x, (int)game.z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game.lod)) break;
    }

    printf("scene,mode,width,height,frames,median_ms,average_ms,rays,"
           "cells_lod0,"
           "cells_lod1,lod1_rays,lod1_unknown,lod1_fog_steps,"
           "cells_per_ray,"
           "lod1_fog_waste_pct,probe_terrain,"
           "probe_haze,probe_sky,max_terrain_distance,lod1_hit_max_blocks,"
           "ms_cast,ms_cast_lod1,ms_shade,lod0_hit_pixels,lod1_hit_pixels,"
           /* Access accounting, without which a timing change cannot be
              attributed to a mechanism: how many world-layer reads the frame
              made, how many distant probes, how many occupancy jumps were
              actually taken, and how the distant probes split between cells
              that were resident and cells that were not. */
           "world_lookups,lod_lookups,section_skips,lod_cache_hits,"
           "lod_cache_misses,"
           "lod_bytes,"
           "lod_ready_chunks,world_ready_columns\n");

    uint64_t *samples = (uint64_t *)malloc((size_t)frames * sizeof(uint64_t));
    if (!samples) { game_free(&game); free(fb.pixels); return 5; }

    /* Matrix. The distant level and the empty-section skip are toggled
       independently; the ray budget is pinned to the FAR preset's shipping
       values so the only variables left are the switches under test —
       apply_render_dist() would otherwise rewrite the skip flag from the
       preset on every frame. `lod_on_skip_on` is the shipping configuration. */
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    static const char *const modes[6] = {
        "lod_off_dskip_off_lskip_off", "lod_off_dskip_on_lskip_on",
        "lod_on_dskip_off_lskip_off", "lod_on_dskip_off_lskip_on",
        "lod_on_dskip_on_lskip_off", "lod_on_dskip_on_lskip_on"
    };
    for (int m = 0; m < 6; ++m) {
        /* Orthogonal on purpose, with one variable per adjacent pair:
             m=2 vs m=3  the distant occupancy skip, detail skip off
             m=4 vs m=5  the distant occupancy skip, detail skip on (shipping)
             m=3 vs m=5  the detailed skip, both with the distant skip on
           The counters in the row are what makes each pair attributable to a
           mechanism rather than to "the raycast". */
        voxel_renderer_set_lod_enabled(m >= 2);
        voxel_renderer_set_section_skip((m == 1 || m >= 4) ? 1 : 0);
        voxel_renderer_set_lod1_section_skip((m % 2) == 1 ? 1 : 0);
        voxel_renderer_set_lod_stats(0);
        for (int i = 0; i < 3; ++i) voxel_renderer_draw(&fb, &game);
        uint64_t total = 0;
        for (int i = 0; i < frames; ++i) {
            const uint64_t start = now_ns();
            voxel_renderer_draw(&fb, &game);
            const uint64_t end = now_ns();
            if (end <= start) { free(samples); game_free(&game); free(fb.pixels); return 6; }
            samples[i] = end - start;
            total += samples[i];
        }
        qsort(samples, (size_t)frames, sizeof(uint64_t), compare_u64);
        const double average_ms = (double)total / (double)frames / 1e6;
        const double median_ms = frames % 2
            ? (double)samples[frames / 2] / 1e6
            : ((double)samples[frames / 2 - 1] + (double)samples[frames / 2]) /
                  2e6;

        /* Counting pass: same frame, counters on, so the numbers describe the
           exact image that was just timed. */
        LodStats stats;
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&stats);

        Horizon horizon;
        probe_horizon(&game, &horizon);
        print_row(scene, modes[m], &game, frames, median_ms, average_ms, &stats,
                  &horizon);
        fprintf(stderr, "%s/%s: median %.3f ms, %llu rays, %llu LOD0 cells, "
                        "%llu LOD1 cells (%llu beyond fog), horizon max %.1f "
                        "blocks, cast %.2f ms of which LOD1 %.2f ms\n",
                scene, modes[m], median_ms, (unsigned long long)stats.rays,
                (unsigned long long)stats.cells[0],
                (unsigned long long)stats.cells[1],
                (unsigned long long)stats.lod1_fog_steps,
                (double)horizon.max_terrain_distance,
                (double)stats.ns_cast / 1e6,
                (double)stats.ns_cast_lod1 / 1e6);
    }

    free(samples);
    interleaved_ab(&game, &fb, scene, 9, 12, 0);
    interleaved_ab(&game, &fb, scene, 9, 12, 1);
    interleaved_ab(&game, &fb, scene, 9, 12, 2);
    interleaved_ab(&game, &fb, scene, 9, 12, 3);
    interleaved_ab(&game, &fb, scene, 9, 12, 4);
    if (ab_prefix) lod_equivalence_report(&game, &fb, scene, ab_prefix);
    post_fog_cap_report(&game, &fb, scene, ab_prefix);
    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    return 0;
}
