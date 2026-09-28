/* Chunk-crossing stress (investigation for a Nano crash while exploring).
 * Mirrors main.c: fixed-step game_update + one game_load_progress per step,
 * mobs enabled like shipping, periodic jump/mine/place/save. Walks across
 * chunk boundaries so windows shift, columns evict (dirty flush through the
 * region store) and LOD caches re-centre. Reports per-frame/load timings
 * and window-shift events; any crash here reproduces the device failure on
 * host. Save dir: own TEMP subdirectory (never touches real saves).
 * NOT registered in the suite (investigation tool). */

#include "game.h"
#include "lod.h"
#include "lod2.h"
#include "voxel_renderer.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define MKDIR(path) _mkdir(path)
#define SETENV(name, value) _putenv_s(name, value)
#define PATH_JOIN(out, size, base, name) snprintf(out, size, "%s\\%s", base, name)
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define MKDIR(path) mkdir(path, 0755)
#define SETENV(name, value) setenv(name, value, 1)
#define PATH_JOIN(out, size, base, name) snprintf(out, size, "%s/%s", base, name)
#endif

#define SEED 0x51ed2701u
#define FRAMES 4000
#define DT (1.0f / 30.0f)
#define PATH_LIMIT 320

static double wall_ms(clock_t a, clock_t b) {
    return 1000.0 * (double)(b - a) / (double)CLOCKS_PER_SEC;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: chunk_cross_stress <atlas>\n", stderr);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("atlas load failed\n", stderr);
        return 3;
    }
    char root[PATH_LIMIT], path[PATH_LIMIT];
#ifdef _WIN32
    const char *base = getenv("TEMP");
    if (!base || !base[0]) base = ".";
    PATH_JOIN(root, sizeof(root), base, "minenano-chunkstress-test");
#else
    const char *base = getenv("TMPDIR");
    if (!base || !base[0]) base = "/tmp";
    PATH_JOIN(root, sizeof(root), base, "minenano-chunkstress-test");
#endif
    MKDIR(root);
    PATH_JOIN(path, sizeof(path), root, "world.dat");
    (void)remove(path);
    PATH_JOIN(path, sizeof(path), root, "world.dat.tmp");
    (void)remove(path);
    for (int rz = 0; rz < WORLD_REGIONS_Z; ++rz)
        for (int rx = 0; rx < WORLD_REGIONS_X; ++rx) {
            char name[32];
            (void)snprintf(name, sizeof(name), "r.%d.%d.mnr", rx, rz);
            PATH_JOIN(path, sizeof(path), root, name);
            (void)remove(path);
        }
    SETENV("MINENANO_SAVE_DIR", root);

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED)) {
        fputs("init failed\n", stderr);
        return 7;
    }
    game.mobs_enabled = 1; /* shipping */
    printf("spawn (%.1f,%.1f,%.1f) yaw %.2f\n", (double)game.x,
           (double)game.y, (double)game.z, (double)game.yaw);
    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels =
        (uint32_t *)calloc((size_t)240 * 240, sizeof(uint32_t));
    if (!fb.pixels) {
        game_free(&game);
        return 4;
    }

    int last_pcx = ((int)game.x) >> 4, last_pcz = ((int)game.z) >> 4;
    int last_wx = -1000, last_wz = -1000;
    int crossings = 0, shifts = 0, saves = 0, mines = 0;
    double worst_frame = 0.0, worst_load = 0.0, worst_save = 0.0;
    double sum_frame = 0.0;
    int slow_frames = 0;

    for (int f = 0; f < FRAMES; ++f) {
        uint32_t held = INPUT_FORWARD;
        uint32_t pressed = 0;
        if ((f / 700) % 2) held |= INPUT_SPRINT;
        if (f % 37 == 0) pressed |= INPUT_JUMP;
        /* Turn periodically to cover varied terrain (and region seams). */
        if (f % 800 == 799) game.yaw += 1.1f;
        /* Real player actions through the input path (targeting +
           shapes code), not direct block writes. */
        if (f % 43 == 0) pressed |= INPUT_BREAK;
        if (f % 61 == 0) pressed |= INPUT_PLACE;
        /* Dirty a column near the player so evictions must flush. */
        if (f % 50 == 25) {
            const int bx = (int)game.x + 2, bz = (int)game.z;
            uint8_t cur = game_block(&game, bx, (int)game.y - 2, bz);
            if (cur != BLOCK_BEDROCK)
                (void)game_set_block(&game, bx, (int)game.y - 2, bz,
                                     cur == BLOCK_AIR ? BLOCK_WOOD
                                                      : BLOCK_AIR);
            ++mines;
        }
        if (f % 400 == 399) {
            const clock_t t0 = clock();
            (void)game_save(&game);
            const double ms = wall_ms(t0, clock());
            if (ms > worst_save) worst_save = ms;
            ++saves;
        }
        /* Teleport jump mid-run: forces a large window jump plus a long
           fall (damage/respawn/recovery path) in one go. */
        if (f == 2000) {
            game.x += 90.0f;
            game.y += 60.0f;
            game.z -= 70.0f;
            printf("teleport @frame %d -> (%.1f,%.1f,%.1f)\n", f,
                   (double)game.x, (double)game.y, (double)game.z);
        }
        const clock_t f0 = clock();
        game_update(&game, held, pressed, DT);
        const clock_t f1 = clock();
        const WorldStepResult r = game_load_progress(&game);
        const clock_t f2 = clock();
        if (r == WORLD_STEP_ERROR) {
            fprintf(stderr, "frame %d: WORLD_STEP_ERROR at (%.1f,%.1f)\n",
                    f, (double)game.x, (double)game.z);
            game_free(&game);
            return 1;
        }
        const double fms = wall_ms(f0, f2), lms = wall_ms(f1, f2);
        /* Render like the device does (atlas shapes/UV path included),
           every 8th frame to bound host runtime. */
        if ((f & 7) == 0) {
            const clock_t r0 = clock();
            voxel_renderer_draw(&fb, &game);
            const double rms = wall_ms(r0, clock());
            if (rms > 200.0)
                printf("slow render frame %d: %.1f ms\n", f, rms);
        }
        sum_frame += fms;
        if (fms > worst_frame) worst_frame = fms;
        if (lms > worst_load) worst_load = lms;
        if (fms > 100.0) {
            ++slow_frames;
            printf("slow frame %d: %.1f ms (load %.1f) at "
                   "(%.1f,%.1f,%.1f) ready=%d\n",
                   f, fms, lms, (double)game.x, (double)game.y,
                   (double)game.z, game.world_ready);
        }
        const int pcx = ((int)game.x) >> 4, pcz = ((int)game.z) >> 4;
        if (pcx != last_pcx || pcz != last_pcz) {
            ++crossings;
            last_pcx = pcx;
            last_pcz = pcz;
        }
        int wx = 0, wz = 0;
        world_window_origin(game.world, &wx, &wz);
        if (wx != last_wx || wz != last_wz) {
            ++shifts;
            printf("shift %d @frame %d: window (%d,%d) player chunk "
                   "(%d,%d) ready=%d dirty=%d lod %d/%d lod2 %d/%d\n",
                   shifts, f, wx, wz, pcx, pcz, game.world_ready,
                   world_dirty_count(game.world),
                   game.lod ? lod_ready_chunks(game.lod) : -1,
                   game.lod ? lod_pending_chunks(game.lod) : -1,
                   game.lod2 ? lod2_ready_chunks(game.lod2) : -1,
                   game.lod2 ? lod2_pending_chunks(game.lod2) : -1);
            last_wx = wx;
            last_wz = wz;
        }
        if ((f & 1023) == 0) {
            printf("... frame %d at (%.0f,%.0f) crossings=%d\n", f,
                   (double)game.x, (double)game.z, crossings);
            fflush(stdout);
        }
    }
    printf("done: frames=%d crossings=%d shifts=%d saves=%d mines=%d\n",
           FRAMES, crossings, shifts, saves, mines);
    printf("frame avg=%.2f worst=%.1f load worst=%.1f save worst=%.1f "
           "slow(>100ms)=%d\n",
           sum_frame / FRAMES, worst_frame, worst_load, worst_save,
           slow_frames);
    printf("final (%.1f,%.1f,%.1f) health=%u\n", (double)game.x,
           (double)game.y, (double)game.z, game.health);
    game_close_storage();
    game_free(&game);
    puts("chunk-cross stress passed (no crash on host)");
    return 0;
}
