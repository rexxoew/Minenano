/* Post-audit hardening: the device validation harness (§3 of the gate).
 *
 * The host numbers in docs/SYSTEM_COST_REPORT.md say the new systems are
 * microseconds, but they are desktop numbers and the audit says so. This tool
 * answers the only question that closes the gate: does the same build stay
 * cheap on the RG Nano, in the configurations a player actually runs?
 *
 * It measures, on the real framebuffer when built with
 * -DMINENANO_DEVICE_FBDEV (simulated present otherwise):
 *   - frame time: mean, p95 and WORST frame per configuration;
 *   - FPS from the mean;
 *   - RSS (RAM) at the start and end of every configuration;
 *   - 0/8/16/24 mobs, 64 simultaneous drops and the open inventory pane,
 *     plus the populated worst case (24 mobs + 64 drops);
 *   - time to the first spawned mob through the real spawner path, and the
 *     time world generation takes before the first frame.
 *
 * Report-only: it gates nothing and prints whatever it measures. Build and run
 * commands, plus the record sheet, are in docs/POST_AUDIT_HARDENING.md.
 */
#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#include <unistd.h>
#endif

#define WIDTH 240
#define HEIGHT 240
#define ARENA 16
#define FLOOR 5
#define CLEAR_TOP 32
#define CAM_X 2.5f
#define CAM_Z 8.5f
#define CAM_EYE (FLOOR + PLAYER_EYE_HEIGHT)
#define MAX_SAMPLES 4096

/* --- Clock, memory -------------------------------------------------------- */

/* Nanoseconds. clock() has 1 ms granularity on Windows, which cannot resolve
   a frame stage, so both targets use their monotonic counter. */
#ifdef _WIN32
static uint64_t now_ns(void) {
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency))
        return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds =
        (uint64_t)(count.QuadPart / frequency.QuadPart);
    const uint64_t remainder =
        (uint64_t)(count.QuadPart % frequency.QuadPart);
    return seconds * 1000000000ull +
           remainder * 1000000000ull / (uint64_t)frequency.QuadPart;
}
#else
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull +
           (uint64_t)value.tv_nsec;
}
#endif

static double now_ms(void) {
    return (double)now_ns() / 1.0e6;
}

/* Resident set size in KiB, or 0 where the platform cannot say. Same source
   the in-game overlay uses, so the two can be compared directly. */
static uint32_t rss_kib(void) {
#if defined(__linux__)
    FILE *file = fopen("/proc/self/statm", "r");
    if (!file) return 0;
    unsigned long total_pages = 0, resident_pages = 0;
    const int matched = fscanf(file, "%lu %lu", &total_pages, &resident_pages);
    fclose(file);
    (void)total_pages;
    if (matched != 2) return 0;
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) page = 4096;
    return (uint32_t)((resident_pages * (unsigned long)page) / 1024ul);
#else
    return 0;
#endif
}

/* --- Present -------------------------------------------------------------- */

static int g_real_present = 0;
static uint8_t *g_fake_mapped = NULL;

/* RGB565 conversion into a heap buffer: the same work fbdev_present does, so a
   host run prices the present stage instead of skipping it. */
static void simulated_present(Fbdev *fb) {
    if (!g_fake_mapped) return;
    const int bytes_per_pixel = fb->bits_per_pixel / 8;
    const size_t pitch = (size_t)fb->line_length;
    for (int y = 0; y < fb->height; ++y) {
        const size_t row = (size_t)y * pitch;
        for (int x = 0; x < fb->width; ++x) {
            const uint32_t rgb = fb->pixels[(size_t)y * fb->width + x];
            const uint16_t rgb565 = (uint16_t)(((rgb >> 19) << 11) |
                                               (((rgb >> 10) & 0x3f) << 5) |
                                               ((rgb >> 3) & 0x1f));
            uint8_t *dest = g_fake_mapped + row + (size_t)x * bytes_per_pixel;
            *(uint16_t *)dest = rgb565;
        }
    }
}

static void present(Fbdev *fb) {
#ifdef MINENANO_DEVICE_FBDEV
    if (g_real_present) {
        fbdev_present(fb);
        return;
    }
#endif
    simulated_present(fb);
}

/* --- Scene ---------------------------------------------------------------- */

static void drain_window(Game *game) {
    world_request_window(game->world, 0, 0);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) break;
    }
}

/* Same arena as the other renderer harnesses: a 16x16 stone floor at y=5 in
   the resident window, open air above, the camera looking down +x. */
static void arena_reset(Game *game) {
    game->x = CAM_X;
    game->y = CAM_EYE;
    game->z = CAM_Z;
    game->yaw = 1.5707963f;
    game->pitch = 0.0f;
    game->grounded = 1;
    drain_window(game);
    for (int z = 0; z < ARENA; ++z) {
        for (int x = 0; x < ARENA; ++x) {
            (void)game_set_block(game, x, 0, z, BLOCK_BEDROCK);
            for (int y = 1; y <= FLOOR - 1; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_STONE);
            for (int y = FLOOR; y <= CLEAR_TOP; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_AIR);
        }
    }
}

/* --- Arms ----------------------------------------------------------------- */

enum {
    ARM_IDLE = 0,
    ARM_INVENTORY,
    ARM_DROPS,
    ARM_MOBS8,
    ARM_MOBS16,
    ARM_MOBS24,
    ARM_MOBS24_DROPS,
    ARM_COUNT
};

static const char *const ARM_NAMES[ARM_COUNT] = {
    "idle",
    "inventory open",
    "64 drops",
    "8 mobs",
    "16 mobs",
    "24 mobs",
    "24 mobs + 64 drops",
};
static const int ARM_MOB_COUNT[ARM_COUNT] = {0, 0, 0, 8, 16, 24, 24};
static const int ARM_DROP_COUNT[ARM_COUNT] = {0, 0, 64, 0, 0, 0, 64};
static const int ARM_INVENTORY_OPEN[ARM_COUNT] = {0, 1, 0, 0, 0, 0, 0};

/* One live item per slot in front of the camera. The pickup delay is parked
   so the population stays exactly what the arm label says for the whole
   measurement instead of draining into the inventory mid-run. */
static void place_drops(Game *game, int count) {
    for (int i = 0; i < count && i < ITEM_ENTITY_LIMIT; ++i) {
        ItemEntity *item = &game->items[i];
        memset(item, 0, sizeof(*item));
        item->x = CAM_X + 2.0f + (float)(i % 8) * 1.2f;
        item->y = (float)FLOOR + 0.2f;
        item->z = CAM_Z - 3.0f + (float)(i / 8) * 1.3f;
        item->kind = RECIPE_BLOCK;
        item->id = BLOCK_DIRT;
        item->count = 1;
        item->alive = 1;
        item->pickup_delay = 1.0e9f;
    }
    game->item_count = (uint8_t)(count < ITEM_ENTITY_LIMIT ? count
                                                           : ITEM_ENTITY_LIMIT);
}

/* Zombies spread in front of the camera, all inside the fog. Their attack
   cooldown is parked: a strike beat stops them walking, and this harness
   measures a populated world, not a frozen one. */
static void place_mobs(Game *game, int count) {
    for (int i = 0; i < count && i < MOB_LIMIT; ++i) {
        const float x = CAM_X + 3.0f + (float)(i % 6) * 1.4f;
        const float z = CAM_Z - 3.0f + (float)(i / 6) * 2.0f;
        mob_setup(&game->mobs.mobs[i], MOB_KIND_ZOMBIE, x, (float)FLOOR, z);
        game->mobs.mobs[i].attack_cooldown = 1.0e9f;
    }
}

static void stage_arm(Game *game, int arm) {
    memset(&game->mobs, 0, sizeof(game->mobs));
    memset(game->items, 0, sizeof(game->items));
    game->item_count = 0;
    game->inventory_open = (uint8_t)ARM_INVENTORY_OPEN[arm];
    game->inventory_tab = INVENTORY_TAB_INVENTORY;
    /* Night keeps the zombies from despawning by day; the parked spawner
       keeps the population exactly the arm's count. */
    game->day_phase = 0.8f;
    game->mobs.spawner.timer = -1.0e9f;
    place_mobs(game, ARM_MOB_COUNT[arm]);
    place_drops(game, ARM_DROP_COUNT[arm]);
}

/* Runs one frame and returns its wall time in milliseconds. The frame is the
   whole player-facing frame: simulation, draw and present. */
static double frame_ms(Game *game, Fbdev *fb) {
    const uint64_t start = now_ns();
    game_update(game, 0, 0, 0.016f);
    voxel_renderer_draw(fb, game);
    present(fb);
    return (double)(now_ns() - start) / 1.0e6;
}

static int compare_double(const void *a, const void *b) {
    const double left = *(const double *)a;
    const double right = *(const double *)b;
    return (left > right) - (left < right);
}

struct ArmResult {
    double mean_ms;
    double p95_ms;
    double worst_ms;
    double fps;
    uint32_t rss_start;
    uint32_t rss_end;
    int mobs_alive;
    int drops_alive;
};

static void measure_arm(Game *game, Fbdev *fb, int arm, int frames,
                        struct ArmResult *out) {
    stage_arm(game, arm);
    /* Warm-up: the first frames of an arm settle gravity and the columns a
       staged edit dirtied. */
    for (int i = 0; i < 5; ++i) (void)frame_ms(game, fb);

    memset(out, 0, sizeof(*out));
    out->rss_start = rss_kib();
    double samples[MAX_SAMPLES];
    if (frames > MAX_SAMPLES) frames = MAX_SAMPLES;
    double total = 0.0;
    for (int i = 0; i < frames; ++i) {
        const double ms = frame_ms(game, fb);
        samples[i] = ms;
        total += ms;
    }
    out->rss_end = rss_kib();
    out->mean_ms = total / (double)frames;
    out->fps = 1000.0 / out->mean_ms;
    qsort(samples, (size_t)frames, sizeof(samples[0]), compare_double);
    out->worst_ms = samples[frames - 1];
    int p95 = (int)((double)frames * 0.95);
    if (p95 >= frames) p95 = frames - 1;
    if (p95 < 0) p95 = 0;
    out->p95_ms = samples[p95];
    out->mobs_alive = mobs_count(&game->mobs);
    int alive = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        if (game->items[i].alive) ++alive;
    out->drops_alive = alive;
}

/* Time from a clean pool to the first spawned mob, through the real spawner
   path (game_update -> mobs_update -> mob_spawner_update). The spawner keeps
   its shipping interval, so this is the wait a player actually has, and the
   simulated seconds are reported beside the device's wall time. */
static void measure_spawn(Game *game) {
    stage_arm(game, ARM_IDLE);
    memset(&game->mobs, 0, sizeof(game->mobs));
    game->day_phase = 0.8f;
    const double start = now_ms();
    double simulated = 0.0;
    int frames = 0;
    while (mobs_count(&game->mobs) == 0 && simulated < 240.0) {
        game_update(game, 0, 0, 0.05f);
        simulated += 0.05f;
        ++frames;
    }
    const double wall = now_ms() - start;
    printf("first mob spawn: %d frames, %.1f s simulated, %.1f ms wall "
           "(alive %d)\n",
           frames, simulated, wall, mobs_count(&game->mobs));
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: device_hardening <atlas.ppm> [frames] [resolution]\n",
              stderr);
        return 2;
    }
    const int frames = argc > 2 ? atoi(argv[2]) : 120;
    const int pixels = argc > 3 ? atoi(argv[3]) : WIDTH;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("device_hardening could not load the atlas\n", stderr);
        return 3;
    }

    Fbdev fb = {0};
#ifdef MINENANO_DEVICE_FBDEV
    if (fbdev_open(&fb, "/dev/fb0") == 0) {
        g_real_present = 1;
        printf("present source: real /dev/fb0 (%dx%d, %d bpp)\n", fb.width,
               fb.height, fb.bits_per_pixel);
    } else {
        fputs("warning: fbdev_open(/dev/fb0) failed; falling back to the "
              "simulated present\n", stderr);
    }
#endif
    if (!g_real_present) {
        fb.width = WIDTH;
        fb.height = HEIGHT;
        fb.bits_per_pixel = 16;
        fb.line_length = WIDTH * 2;
        fb.pixels = (uint32_t *)calloc((size_t)WIDTH * HEIGHT,
                                       sizeof(uint32_t));
        g_fake_mapped = (uint8_t *)calloc((size_t)WIDTH * HEIGHT * 2, 1);
        if (!fb.pixels || !g_fake_mapped) {
            fputs("could not allocate the framebuffer\n", stderr);
            return 4;
        }
    }

    voxel_renderer_set_size(pixels, pixels);

    const uint32_t rss_before_world = rss_kib();
    Game game;
    memset(&game, 0, sizeof(game));
    const double world_start = now_ms();
    if (!game_init(&game, 0x51ed2701u)) {
        fprintf(stderr, "could not create the world\n");
        return 5;
    }
    const double world_ms = now_ms() - world_start;

    printf("\n== Minenano post-audit hardening — device validation ==\n");
    printf("frame %dx%d | render size %d | %s\n", WIDTH, HEIGHT,
           voxel_renderer_width(),
           g_real_present ? "REAL framebuffer" : "simulated present");
    printf("world ready: %.1f ms (before arena staging)\n", world_ms);
    printf("RAM before the world: %u KiB\n", rss_before_world);
    printf("\n%-20s | %4s | %5s | %4s | %8s | %8s | %7s | %7s | %9s | %9s\n",
           "arm", "mobs", "drops", "inv", "mean ms", "p95 ms", "worst",
           "FPS", "RSS start", "RSS end");
    arena_reset(&game);

    uint32_t rss_peak = rss_kib();
    for (int arm = 0; arm < ARM_COUNT; ++arm) {
        struct ArmResult result;
        measure_arm(&game, &fb, arm, frames, &result);
        if (result.rss_end > rss_peak) rss_peak = result.rss_end;
        printf("%-20s | %4d | %5d | %4d | %8.2f | %8.2f | %7.2f | %7.1f "
               "| %9u | %9u\n",
               ARM_NAMES[arm], result.mobs_alive, result.drops_alive,
               ARM_INVENTORY_OPEN[arm], result.mean_ms, result.p95_ms,
               result.worst_ms, result.fps, result.rss_start, result.rss_end);
    }

    measure_spawn(&game);
    stage_arm(&game, ARM_MOBS24_DROPS);
    printf("peak RSS measured: %u KiB\n", rss_peak);
    printf("\n");
#ifdef MINENANO_DEVICE_FBDEV
    printf("STATUS: DEVICE BUILD — confirm this ran on the RG Nano.\n");
#else
    printf("STATUS: DESKTOP BUILD — the present stage is simulated; these "
           "are not device numbers.\n");
#endif

    game_free(&game);
#ifdef MINENANO_DEVICE_FBDEV
    if (g_real_present) fbdev_close(&fb);
    else
#endif
    {
        free(g_fake_mapped);
        free(fb.pixels);
    }
    voxel_renderer_shutdown();
    return 0;
}
