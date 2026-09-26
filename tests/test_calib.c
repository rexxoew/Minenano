/* The PERFORMANCE CALIBRATION screen, checked on the host.
 *
 * The screen is the only instrument the RG Nano has, so the properties that
 * make its output worth anything are the ones worth testing:
 *
 *   1. **Every stage the machine can run is measured.** All sixteen must
 *      report units and a positive cost per unit. A stage that silently
 *      stopped running would leave a term out of the calibrated model, and a
 *      model missing a term understates the device.
 *   0. **A stage cannot be measured without being prepared.** The setup has to
 *      happen outside the timed region or the per-unit cost is the operation
 *      plus its preparation. That is not a style rule: the first real device
 *      profile reported 569 ns for one empty-section jump because the direction
 *      fan was inside the clock. The renderer now refuses an unprepared stage,
 *      and this test asserts the refusal — a defect that produces a plausible
 *      number cannot be caught any other way.
 *   2. **A stage that cannot run is reported, never zeroed.** With no world and
 *      no LOD cache the block read, the distant probe and both whole frames
 *      must come back unavailable. A zero would turn into a free primitive.
 *   3. **The profile is written where the docs say and carries every measured
 *      key.** The benchmark's parser reads it; a key that never lands means a
 *      term that silently disappears from the model.
 *   4. **The run is deterministic in its work.** The pure stages run a fixed
 *      chunk size, so their unit counts are exact multiples of it, and two runs
 *      measure exactly the same amount of work. Only the timings may differ.
 *
 * Every number printed here is a HOST number on the build machine. None of it
 * is an RG Nano measurement, and none of it is asserted to be fast or slow. */

#include "calib.h"
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "voxel_renderer.h"
#include "world.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define WIDTH 240
#define HEIGHT 240
/* Short per-stage budget: the host is fast, so 4 ms of work per stage is
   already thousands of units and the whole list runs in well under a second.
   The shipping budget is CALIB_STAGE_TARGET_NS_DEFAULT (400 ms). */
#define TEST_STAGE_TARGET_NS 4000000ull

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define CHUNK_INT_UNITS 2048u
#define CHUNK_BYTE_UNITS 16384u

/* Runs the whole list to completion. Returns 0 if it did not finish. */
static int run_calibration(Calib *calib, Game *game, Fbdev *fb) {
    calib_begin(calib, game ? game->seed : SEED);
    calib_set_stage_target(calib, TEST_STAGE_TARGET_NS);
    for (int guard = 0; guard < 20000 && !calib->finished; ++guard)
        calib_service(calib, game, fb, 100000000ull);
    return calib->finished;
}

static int probe_profile(const Calib *calib) {
    const char *path = calib_profile_path();
    CHECK(path && path[0]);
    FILE *file = fopen(path, "r");
    if (!file) {
        (void)fprintf(stderr, "could not open the profile at %s\n", path);
        return 1;
    }
    static char text[16384];
    const size_t got = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[got] = '\0';

    CHECK(strstr(text, "profile_version 2") != NULL);
    /* A frame time is meaningless without the configuration it ran under, so
       every key the profile needs to make one interpretable has to land. */
    CHECK(strstr(text, "render_dist ") != NULL);
    CHECK(strstr(text, "steps ") != NULL);
    CHECK(strstr(text, "fog ") != NULL);
    CHECK(strstr(text, "lod_distance ") != NULL);
    CHECK(strstr(text, "section_skip ") != NULL);
    CHECK(strstr(text, "pose_yaw ") != NULL);
    CHECK(strstr(text, "pose_pitch ") != NULL);
    /* The units the model needs, and the frame the device measured, are all
       present. A key that never lands is a term that silently vanishes. */
    for (int stage = 0; stage < CALIB_STAGE_COUNT; ++stage) {
        const CalibStage *s = &calib->stages[stage];
        if (!s->done || s->unavailable) continue;
        const char *key = calib_stage_key(stage);
        if (!strstr(text, key)) {
            (void)fprintf(stderr, "profile is missing key %s\n", key);
            return 1;
        }
    }
    /* And the two comparison keys the report leans on. */
    CHECK(strstr(text, "frame_lod0_ns") != NULL);
    CHECK(strstr(text, "frame_lod1_ns") != NULL);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        (void)fprintf(stderr, "usage: test_calib <atlas.ppm>\n");
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        (void)fprintf(stderr, "could not load the atlas\n");
        return 3;
    }
    voxel_renderer_set_size(WIDTH, HEIGHT);

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        free(fb.pixels);
        return 5;
    }
    game.world_ready = 1;
    game.day_phase = 0.35f;
    game.settings.render_dist = RENDER_DIST_FAR;
    game.x = (float)(WORLD_WIDTH / 2) + 0.5f;
    game.z = (float)(WORLD_DEPTH / 2) + 0.5f;
    game.y = (float)worldgen_surface_height(SEED, MINENANO_WORLDGEN_VERSION,
                                            WORLD_WIDTH / 2, WORLD_DEPTH / 2) +
             2.0f + PLAYER_EYE_HEIGHT;
    game.pitch = -0.25f;
    world_request_window(game.world, (WORLD_WIDTH / 2) >> 4,
                         (WORLD_DEPTH / 2) >> 4);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_world_stream_step(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod) {
        lod_request_window(game.lod, WORLD_WIDTH / 2, WORLD_DEPTH / 2);
        for (int i = 0; i < 100000; ++i)
            if (!lod_stream_step(game.lod)) break;
    }

    /* --- a machine with no world and no distant cache -------------------- */
    /*
       Run first, deliberately: both runs write nano_profile.txt into the save
       directory, and the profile that should be left there afterwards is the
       complete one from the run below. The test then doubles as the way to
       produce the profile the report reads.
    */
    {
        Game bare;
        memset(&bare, 0, sizeof(bare));
        Calib bare_calib;
        memset(&bare_calib, 0, sizeof(bare_calib));
        CHECK(run_calibration(&bare_calib, &bare, &fb));
        /* The pure stages need nothing but the CPU, the pixel, texture and
           blend stages need only the atlas (the blend is arithmetic over
           synthetic colors), and the section skip is arithmetic. */
        CHECK(bare_calib.stages[CALIB_INT_MATH].unavailable == 0);
        CHECK(bare_calib.stages[CALIB_FLOAT_MATH].unavailable == 0);
        CHECK(bare_calib.stages[CALIB_MEMCPY].unavailable == 0);
        CHECK(bare_calib.stages[CALIB_MEM_SCAN].unavailable == 0);
        CHECK(bare_calib.stages[CALIB_PIXEL].unavailable == 0);
        CHECK(bare_calib.stages[CALIB_TEXTURE].unavailable == 0);
        CHECK(bare_calib.stages[CALIB_SECTION_SKIP].unavailable == 0);
        CHECK(bare_calib.stages[CALIB_WATER_BLEND].unavailable == 0);
        /* ... and everything that needs the world or the LOD cache must say so
           rather than reporting a free primitive. */
        CHECK(bare_calib.stages[CALIB_WORLD_LOOKUP].unavailable == 1);
        CHECK(bare_calib.stages[CALIB_LOD_PROBE].unavailable == 1);
        CHECK(bare_calib.stages[CALIB_ENTRY_TEST].unavailable == 1);
        CHECK(bare_calib.stages[CALIB_FRAME_LOD0].unavailable == 1);
        CHECK(bare_calib.stages[CALIB_FRAME_LOD1].unavailable == 1);
        for (int stage = 0; stage < CALIB_STAGE_COUNT; ++stage)
            if (bare_calib.stages[stage].unavailable)
                CHECK(calib_ns_per_unit(&bare_calib, stage) == 0.0);
        (void)puts("  a machine with no world reports the stages it cannot run");
    }

    /* --- the rule the first device profile broke -------------------------- */
    {
        uint32_t units = 0;
        /* Unprepared: the renderer must refuse, because anything it did before
           the caller's clock read would be counted as the stage. */
        CHECK(voxel_renderer_calibrate(VOXEL_CALIB_DDA, &game, &fb, &units) == 0);
        CHECK(units == 0);
        voxel_renderer_calibrate_prepare(VOXEL_CALIB_DDA, &game, &fb);
        CHECK(voxel_renderer_calibrate(VOXEL_CALIB_DDA, &game, &fb, &units) == 1);
        CHECK(units > 0);
        /* And preparing one stage must not authorise a different one, or the
           refusal would only ever fire on the first call of a run. */
        CHECK(voxel_renderer_calibrate(VOXEL_CALIB_CAST, &game, &fb, &units) ==
              0);
        (void)puts("  a stage cannot be measured before it is prepared");
    }

    /* --- the full run ---------------------------------------------------- */
    Calib calib;
    memset(&calib, 0, sizeof(calib));
    CHECK(run_calibration(&calib, &game, &fb));
    CHECK(calib.progress >= 0.999f);
    CHECK(calib.wrote_profile == 1);
    CHECK(calib.elapsed_seconds > 0.0);

    int measured = 0, unavailable = 0;
    for (int stage = 0; stage < CALIB_STAGE_COUNT; ++stage) {
        const CalibStage *s = &calib.stages[stage];
        CHECK(s->done);
        CHECK(s->name != NULL && s->name[0]);
        CHECK(s->unit != NULL && s->unit[0]);
        CHECK(calib_stage_key(stage)[0]);
        if (s->unavailable) {
            ++unavailable;
            CHECK(calib_ns_per_unit(&calib, stage) == 0.0);
            continue;
        }
        ++measured;
        if (s->units == 0 || s->ns == 0) {
            (void)fprintf(stderr, "stage %s reported no work\n", s->name);
            return 1;
        }
        CHECK(calib_ns_per_unit(&calib, stage) > 0.0);
        (void)fprintf(stderr, "  %-14s %10llu %-7s %10.3f ns/unit\n", s->name,
                      (unsigned long long)s->units, s->unit,
                      calib_ns_per_unit(&calib, stage));
    }
    /* With a world, an atlas and a LOD cache resident there is nothing to mark
       unavailable — the frame stages included. */
    CHECK(measured == CALIB_STAGE_COUNT);
    CHECK(unavailable == 0);

    /* The pure stages run a fixed chunk, so the work is an exact multiple of it
       and two runs measure the same amount. Only the timings may differ. */
    CHECK(calib.stages[CALIB_INT_MATH].units % CHUNK_INT_UNITS == 0);
    CHECK(calib.stages[CALIB_FLOAT_MATH].units % CHUNK_INT_UNITS == 0);
    CHECK(calib.stages[CALIB_MEMCPY].units % CHUNK_BYTE_UNITS == 0);
    CHECK(calib.stages[CALIB_MEM_SCAN].units % CHUNK_BYTE_UNITS == 0);

    /* The frame stages measure whole frames, so their unit count is a frame
       count and their cost is a frame time. */
    CHECK(calib.stages[CALIB_FRAME_LOD0].units >= 1);
    CHECK(calib.stages[CALIB_FRAME_LOD1].units >= 1);
    CHECK(calib_ns_per_unit(&calib, CALIB_FRAME_LOD0) > 0.0);
    CHECK(calib_ns_per_unit(&calib, CALIB_FRAME_LOD1) > 0.0);

    CHECK(probe_profile(&calib) == 0);

    game_free(&game);
    free(fb.pixels);
    voxel_renderer_shutdown();
    (void)puts("all PERFORMANCE CALIBRATION checks passed");
    return 0;
}
