#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef RENDER_WIDTH
#define RENDER_WIDTH 160
#endif
#ifndef RENDER_HEIGHT
#define RENDER_HEIGHT 160
#endif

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

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    int frames = argc > 2 ? atoi(argv[2]) : 40;
    if (frames < 5 || frames > 10000) return 2;
    if (!voxel_renderer_load_atlas(argv[1])) {
        fputs("could not load the texture atlas\n", stderr);
        return 3;
    }

    Fbdev fb = {0};
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    game_init(&game);
    for (int i = 0; i < 5; ++i) voxel_renderer_draw(&fb, &game);

    uint64_t *samples = (uint64_t *)malloc((size_t)frames * sizeof(uint64_t));
    if (!samples) { free(fb.pixels); return 5; }
    uint64_t total = 0;
    for (int i = 0; i < frames; ++i) {
        const uint64_t start = now_ns();
        voxel_renderer_draw(&fb, &game);
        const uint64_t end = now_ns();
        if (end <= start) { free(samples); free(fb.pixels); return 6; }
        samples[i] = end - start;
        total += samples[i];
    }
    qsort(samples, (size_t)frames, sizeof(uint64_t), compare_u64);
    const double average_ms = (double)total / (double)frames / 1000000.0;
    const double median_ms = frames % 2 ?
        (double)samples[frames / 2] / 1000000.0 :
        ((double)samples[frames / 2 - 1] + (double)samples[frames / 2]) /
            2000000.0;
    const int p95_index = (frames * 95 + 99) / 100 - 1;
    const double p95_ms = (double)samples[p95_index] / 1000000.0;
    const double fps = average_ms > 0.0 ? 1000.0 / average_ms : 0.0;
    printf("%d,%d,%d,%.3f,%.3f,%.3f,%.1f\n", RENDER_WIDTH,
           RENDER_HEIGHT, frames, average_ms, median_ms, p95_ms, fps);
    free(samples);
    free(fb.pixels);
    return 0;
}
