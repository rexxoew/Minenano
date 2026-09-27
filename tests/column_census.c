/* FASE column skip — F1: air-cell census (diagnostic, host only).
 *
 * The question this answers before any metadata is chosen: of the AIR cells
 * the detailed walk actually visits, how many sit provably OUTSIDE the true
 * occupancy band of their own (x,z) column, and how many sit INSIDE it?
 *
 *   above max  -> a `max_occupied_y[x][z]` certificate proves them empty
 *   below min  -> a `min_occupied_y[x][z]` certificate proves them empty
 *   in band    -> only an exact per-Y structure (a bitmap) can prove anything
 *
 * The walk is run with every ADOPTED mechanism in its shipping state (section
 * skip on, section-entry vertical on, water resume on), so the numbers describe
 * the pool that is left after the mechanisms already shipped, not the naive
 * pool. No metadata is built, no world-layer file is touched, and the hook is
 * a NULL pointer in every build that does not ask for it.
 *
 * Usage: column_census atlas [scene] [res] */

#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define DAY_PHASE 0.35f

/* A ray is "level" when |ry| is under this; the mechanism under study is
   direction-sensitive, so the split matters more than the total. */
#define LEVEL_EPS 1.0e-4f

/* --- True column band, from the resident payload -------------------------- */
/* The world is 864x864 columns and does not change during a census, so a full
   table beats a hash: no collisions, no eviction policy, and the residency
   question is answered once per column. */
static uint8_t *band_lo, *band_hi, *band_state;
static Game *census_game;

enum { BAND_UNKNOWN = 0, BAND_OK = 1, BAND_UNRESIDENT = 2, BAND_EMPTY = 3 };

static void census_reset(void) {
    memset(band_state, 0, (size_t)WORLD_WIDTH * (size_t)WORLD_DEPTH);
}

/* Band of a resident (x,z) column, read straight out of the resolved payload
   with the same index formula the world layer uses. Returns BAND_OK and fills
   lo/hi, or BAND_UNRESIDENT / BAND_EMPTY. Reading through world_get_block
   instead would report bedrock for an unloaded column and invent a band that
   spans the whole world. */
static int column_band(int x, int z, int *lo, int *hi) {
    const size_t k = (size_t)z * (size_t)WORLD_WIDTH + (size_t)x;
    const uint8_t state = band_state[k];
    if (state != BAND_UNKNOWN) {
        *lo = band_lo[k];
        *hi = band_hi[k];
        return state;
    }
    WorldColumnView view;
    if (world_resolve_column(census_game->world, x >> 4, z >> 4, &view) !=
            WORLD_ACCESS_OK ||
        !view.blocks) {
        band_state[k] = BAND_UNRESIDENT;
        return BAND_UNRESIDENT;
    }
    int l = WORLD_HEIGHT, h = -1;
    for (int y = 0; y < WORLD_HEIGHT; ++y) {
        const uint8_t id = view.blocks[(y >> 4) * 4096 + (y & 15) * 256 +
                                       (z & 15) * 16 + (x & 15)];
        if (id != BLOCK_AIR) {
            if (y < l) l = y;
            h = y;
        }
    }
    if (h < 0) {
        band_state[k] = BAND_EMPTY;
        band_lo[k] = band_hi[k] = 0;
        *lo = *hi = 0;
        return BAND_EMPTY;
    }
    band_state[k] = BAND_OK;
    band_lo[k] = (uint8_t)l;
    band_hi[k] = (uint8_t)h;
    *lo = l;
    *hi = h;
    return BAND_OK;
}

/* --- Census --------------------------------------------------------------- */
enum { DIR_DOWN = 0, DIR_LEVEL = 1, DIR_UP = 2, DIR_COUNT = 3 };

typedef struct {
    uint64_t air_total;
    uint64_t above_max, below_min, in_band;
    uint64_t unresident, empty_column;
    uint64_t n_dir[DIR_COUNT];
    uint64_t above_dir[DIR_COUNT], below_dir[DIR_COUNT];
} Census;

static Census cen;

static void census_cb(void *ctx, int x, int y, int z, float rx, float ry,
                      float rz) {
    (void)ctx;
    (void)rx;
    (void)rz;
    ++cen.air_total;
    const int d = ry > LEVEL_EPS ? DIR_UP : (ry < -LEVEL_EPS ? DIR_DOWN : DIR_LEVEL);
    ++cen.n_dir[d];
    int lo = 0, hi = 0;
    const int state = column_band(x, z, &lo, &hi);
    if (state == BAND_UNRESIDENT) {
        ++cen.unresident;
        return;
    }
    if (state == BAND_EMPTY) {
        ++cen.empty_column;
        return;
    }
    if (y > hi) {
        ++cen.above_max;
        ++cen.above_dir[d];
    } else if (y < lo) {
        ++cen.below_min;
        ++cen.below_dir[d];
    } else {
        ++cen.in_band;
    }
}

/* --- Scene driving -------------------------------------------------------- */
static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (g->lod) {
        lod_request_window(g->lod, (int)g->x, (int)g->z);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(g->lod)) break;
    }
}

static const char *dir_name[DIR_COUNT] = {"down", "level", "up"};

static void report(const char *scene, const LodStats *st) {
    const uint64_t cert = cen.above_max + cen.below_min;
    const uint64_t classified = cert + cen.in_band;
    const double pct = classified ? 100.0 * (double)cert / (double)classified : 0.0;
    printf("%-11s air %8llu cells %9llu | above %8llu below %8llu inband %8llu"
           " | unres %6llu empty %6llu | cert %5.1f%%\n",
           scene, (unsigned long long)cen.air_total,
           (unsigned long long)st->cells[0],
           (unsigned long long)cen.above_max,
           (unsigned long long)cen.below_min,
           (unsigned long long)cen.in_band,
           (unsigned long long)cen.unresident,
           (unsigned long long)cen.empty_column, pct);
    for (int d = 0; d < DIR_COUNT; ++d) {
        printf("            %-5s rays %8llu | above %8llu below %8llu\n",
               dir_name[d], (unsigned long long)cen.n_dir[d],
               (unsigned long long)cen.above_dir[d],
               (unsigned long long)cen.below_dir[d]);
    }
    if (st->lod0_cells_air != cen.air_total)
        fprintf(stderr, "  note: stats air %llu != census air %llu\n",
                (unsigned long long)st->lod0_cells_air,
                (unsigned long long)cen.air_total);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *only = argc > 2 ? argv[2] : "all";
    const int res = argc > 3 ? atoi(argv[3]) : 240;

    band_lo = calloc((size_t)WORLD_WIDTH * (size_t)WORLD_DEPTH, 1);
    band_hi = calloc((size_t)WORLD_WIDTH * (size_t)WORLD_DEPTH, 1);
    band_state = calloc((size_t)WORLD_WIDTH * (size_t)WORLD_DEPTH, 1);
    if (!band_lo || !band_hi || !band_state) return 4;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    static const char *scenes[] = {"down",   "sky",     "flat",   "low",
                                   "far",    "high",    "water",  "seam",
                                   "region", "worldgen", "border", "descending"};
    const int nsc = (int)(sizeof(scenes) / sizeof(scenes[0]));

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    census_game = &game;
    game.day_phase = DAY_PHASE;
    game.settings.render_dist = 2;
    voxel_renderer_set_size(res, res);

    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    const size_t count = (size_t)fb.width * (size_t)fb.height;
    fb.pixels = calloc(count, sizeof(uint32_t));
    if (!fb.pixels) return 4;

    /* Shipping state: FAR preset, every adopted mechanism on. */
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);
    voxel_renderer_set_section_entry_vertical(1);
    voxel_renderer_set_cell_census(census_cb, NULL);

    Census total;
    memset(&total, 0, sizeof(total));

    printf("F1 air-cell census — res %d, FAR, seed 0x%08x\n", res, SEED);
    printf("class = air cells vs the TRUE [min,max] band of their own (x,z) "
           "column\n\n");
    for (int si = 0; si < nsc; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only, "all") != 0 && strcmp(only, sc) != 0) continue;
        if (!preview_setup_scene(&game, sc)) {
            fprintf(stderr, "scene %s unavailable\n", sc);
            continue;
        }
        recenter(&game);
        census_reset();
        memset(&cen, 0, sizeof(cen));
        LodStats st;
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&st);
        report(sc, &st);

        total.air_total += cen.air_total;
        total.above_max += cen.above_max;
        total.below_min += cen.below_min;
        total.in_band += cen.in_band;
        total.unresident += cen.unresident;
        total.empty_column += cen.empty_column;
        for (int d = 0; d < DIR_COUNT; ++d) {
            total.n_dir[d] += cen.n_dir[d];
            total.above_dir[d] += cen.above_dir[d];
            total.below_dir[d] += cen.below_dir[d];
        }
    }
    voxel_renderer_set_cell_census(NULL, NULL);

    const uint64_t cert = total.above_max + total.below_min;
    const uint64_t classified = cert + total.in_band;
    printf("\nTOTAL air %llu | above %llu below %llu inband %llu | unres %llu "
           "empty %llu\n",
           (unsigned long long)total.air_total,
           (unsigned long long)total.above_max,
           (unsigned long long)total.below_min,
           (unsigned long long)total.in_band,
           (unsigned long long)total.unresident,
           (unsigned long long)total.empty_column);
    if (classified) {
        printf("certificate reach (above+below) = %llu/%llu = %.1f%%\n",
               (unsigned long long)cert, (unsigned long long)classified,
               100.0 * (double)cert / (double)classified);
        printf("bitmap reach (exact, incl. in-band) = %llu/%llu = 100.0%%\n",
               (unsigned long long)classified,
               (unsigned long long)classified);
    }
    for (int d = 0; d < DIR_COUNT; ++d)
        printf("  %-5s rays %10llu | above %10llu below %10llu\n", dir_name[d],
               (unsigned long long)total.n_dir[d],
               (unsigned long long)total.above_dir[d],
               (unsigned long long)total.below_dir[d]);

    free(band_lo);
    free(band_hi);
    free(band_state);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    return 0;
}
