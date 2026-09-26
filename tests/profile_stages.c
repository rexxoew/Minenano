#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    return seconds * 1000000000u + remainder * 1000000000u / (uint64_t)frequency.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
}
#endif

/* Simulated fbdev present for benchmark (measuring conversion cost) */
static void benchmark_fbdev_present(Fbdev *fb, uint8_t *fake_mapped) {
    const int bytes_per_pixel = fb->bits_per_pixel / 8;
    const size_t pitch = (size_t)fb->line_length;
    for (int y = 0; y < fb->height; ++y) {
        const size_t row = (size_t)y * pitch;
        for (int x = 0; x < fb->width; ++x) {
            const uint32_t rgb = fb->pixels[(size_t)y * fb->width + x];
            /* RGB565 simulation */
            const uint16_t rgb565 = (uint16_t)(((rgb >> 19) << 11) |
                                               (((rgb >> 10) & 0x3f) << 5) |
                                               ((rgb >> 3) & 0x1f));
            uint8_t *dest = fake_mapped + row + (size_t)x * bytes_per_pixel;
            *(uint16_t *)dest = rgb565;
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
                "usage: profile_stages <atlas_path> [frames] [resolution]\n");
        return 1;
    }
    const int frames = argc > 2 ? atoi(argv[2]) : 60;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fprintf(stderr, "could not load atlas\n");
        return 2;
    }

    Fbdev fb = {0};
    uint8_t *fake_mapped = NULL;
    int use_real_fb = 0;
#ifdef MINENANO_DEVICE_FBDEV
    /* Device builds present through the real framebuffer so stage 3 times the
       actual RGB565 conversion + mmap write instead of a heap simulation. */
    if (fbdev_open(&fb, "/dev/fb0") == 0) {
        use_real_fb = 1;
        printf("present source: real /dev/fb0 (%dx%d, %d bpp)\n", fb.width,
               fb.height, fb.bits_per_pixel);
    } else {
        fprintf(stderr, "warning: fbdev_open(/dev/fb0) failed; "
                        "falling back to the simulated present\n");
    }
#endif
    if (!use_real_fb) {
        fb.width = 240;
        fb.height = 240;
        fb.bits_per_pixel = 16;
        fb.line_length = 240 * 2;
        fb.pixels = (uint32_t *)calloc(240 * 240, sizeof(uint32_t));
        fake_mapped = (uint8_t *)calloc(240 * 240 * 2, 1);
        if (!fb.pixels || !fake_mapped) {
            fputs("could not allocate the simulated buffers\n", stderr);
            return 4;
        }
    }

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) {
        fprintf(stderr, "could not create the world\n");
        return 3;
    }
    if (argc > 3) {
        const int pixels = atoi(argv[3]);
        voxel_renderer_set_size(pixels, pixels);
    }

    /* Warm-up */
    for (int i = 0; i < 5; ++i) {
        game_update(&game, INPUT_FORWARD, 0, 0.016f);
        voxel_renderer_draw(&fb, &game);
    }

    uint64_t t_update = 0, t_draw = 0, t_fb = 0, t_total = 0;

    for (int i = 0; i < frames; ++i) {
        const uint64_t start_frame = now_ns();

        const uint64_t start_update = now_ns();
        game_update(&game, INPUT_FORWARD | ((i % 10 == 0) ? INPUT_LOOK_RIGHT : 0), 0, 0.016f);
        const uint64_t end_update = now_ns();
        t_update += (end_update - start_update);

        const uint64_t start_draw = now_ns();
        voxel_renderer_draw(&fb, &game);
        const uint64_t end_draw = now_ns();
        t_draw += (end_draw - start_draw);

        const uint64_t start_fb = now_ns();
#ifdef MINENANO_DEVICE_FBDEV
        if (use_real_fb) fbdev_present(&fb);
        else
#endif
            benchmark_fbdev_present(&fb, fake_mapped);
        const uint64_t end_fb = now_ns();
        t_fb += (end_fb - start_fb);

        const uint64_t end_frame = now_ns();
        t_total += (end_frame - start_frame);
    }

    /* Keep the simulated present result observable so the compiler cannot
     * dead-store-eliminate the RGB565 conversion loop. */
    if (fake_mapped) {
        volatile uint32_t present_sink = 0;
        for (size_t i = 0; i < 240u * 240u * 2u; i += 97) {
            present_sink += fake_mapped[i];
        }
    }

    const double n = (double)frames;
    printf("=== MINENANO STAGE PROFILE (%d frames, resolution %dx%d -> %dx%d) ===\n",
           frames, voxel_renderer_width(), voxel_renderer_height(), fb.width,
           fb.height);
    printf("1. Game Simulation (Physics/Input):   %8.4f ms  (%5.1f%%)\n",
           (t_update / n) / 1e6, (double)t_update / (double)t_total * 100.0);
    printf("2. Voxel Render (Raycast/Tex/HUD):    %8.4f ms  (%5.1f%%)\n",
           (t_draw / n) / 1e6, (double)t_draw / (double)t_total * 100.0);
    printf("3. Framebuffer Present (RGB565 blit): %8.4f ms  (%5.1f%%)\n",
           (t_fb / n) / 1e6, (double)t_fb / (double)t_total * 100.0);
    printf("------------------------------------------------------------\n");
    printf("Total Mean Frame Time:                %8.4f ms\n", (t_total / n) / 1e6);
    printf("Mean FPS (this machine):              %8.1f FPS\n",
           1000.0 / ((t_total / n) / 1e6));
#ifdef MINENANO_DEVICE_FBDEV
    printf("Status: [DEVICE BUILD - verify this ran on the RG Nano]\n");
#else
    printf("Status: [DESKTOP BENCHMARK - DEVICE NOT TESTED]\n");
#endif

    game_free(&game);
#ifdef MINENANO_DEVICE_FBDEV
    if (use_real_fb) fbdev_close(&fb);
    else
#endif
    {
        free(fake_mapped);
        free(fb.pixels);
    }
    return 0;
}
