/* Ad-hoc: stream steps + ms to refill after a window shift (not in suite). */
#include "game.h"
#include "lod.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SEED 0x51ed2701u

static double ms(clock_t a, clock_t b) {
    return 1000.0 * (double)(b - a) / (double)CLOCKS_PER_SEC;
}

static long drain_count(Game *g) {
    long steps = 0;
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(g);
        if (r == WORLD_STEP_READY) break;
        if (r == WORLD_STEP_ERROR) break;
        ++steps;
    }
    return steps;
}

int main(void) {
    Game g;
    memset(&g, 0, sizeof(g));
    if (!game_init(&g, SEED)) return 7;
    drain_count(&g);
    /* Walk-like shifts: 1 and 2 columns, plus a far jump (no overlap). */
    static const int jumps[][2] = {{1, 0}, {2, 2}, {10, 0}};
    for (int j = 0; j < 3; ++j) {
        int wx = 0, wz = 0;
        world_window_origin(g.world, &wx, &wz);
        const clock_t t0 = clock();
        world_request_window(g.world, wx + jumps[j][0] + 2,
                             wz + jumps[j][1] + 2);
        if (g.lod)
            lod_request_window(g.lod, (wx + jumps[j][0] + 2) * 16,
                               (wz + jumps[j][1] + 2) * 16);
        const long steps = drain_count(&g);
        const double el = ms(t0, clock());
        printf("shift (%d,%d): %ld stream steps, %.1f ms, ready=%d\n",
               jumps[j][0], jumps[j][1], steps, el, g.world_ready);
    }
    game_free(&g);
    return 0;
}
