/* Decay probe: never-shrink leaves stale superset after removals. */
#include "game.h"
#include "world.h"
#include <stdio.h>
#include <string.h>
#define SEED 0x51ed2701u
int main(void) {
    Game g; memset(&g, 0, sizeof(g));
    if (!game_init(&g, SEED)) return 1;
    world_request_window(g.world, ((int)g.x) >> 4, ((int)g.z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_load_progress(&g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    int ox, oz; world_window_origin(g.world, &ox, &oz);
    WorldColumnView v;
    int found = 0, ex = 0, ez = 0;
    for (int dz = 0; dz < 5 && !found; ++dz)
        for (int dx = 0; dx < 5 && !found; ++dx) {
            if (world_resolve_column(g.world, ox + dx, oz + dz, &v) !=
                WORLD_ACCESS_OK) continue;
            for (int i = 0; i < 256 && !found; ++i) {
                int mn = v.col_min[i], mx = v.col_max[i];
                if (mn <= mx && mx - mn >= 10 && mx + 2 < 128) {
                    ex = (ox + dx) * 16 + (i & 15);
                    ez = (oz + dz) * 16 + (i >> 4);
                    found = 1;
                }
            }
        }
    if (!found) { printf("no slice\n"); return 2; }
    (void)world_resolve_column(g.world, ex >> 4, ez >> 4, &v);
    int idx = (ez & 15) * 16 + (ex & 15);
    int mn0 = v.col_min[idx], mx0 = v.col_max[idx];
    printf("slice %d,%d init [%d,%d] w=%d\n", ex, ez, mn0, mx0,
           mx0 - mn0 + 1);
    /* True band via brute force. */
    int lo = 128, hi = -1;
    for (int y = 0; y < 128; ++y) {
        uint8_t id = 0;
        world_get_block(g.world, ex, y, ez, &id);
        if (id != 0) { if (y < lo) lo = y; hi = y; }
    }
    printf("true [%d,%d]\n", lo, hi);
    /* Remove top -> stale. */
    (void)world_set_block(g.world, ex, hi, ez, 0);
    (void)world_resolve_column(g.world, ex >> 4, ez >> 4, &v);
    int mn1 = v.col_min[idx], mx1 = v.col_max[idx];
    lo = 128; hi = -1;
    for (int y = 0; y < 128; ++y) {
        uint8_t id = 0;
        world_get_block(g.world, ex, y, ez, &id);
        if (id != 0) { if (y < lo) lo = y; hi = y; }
    }
    printf("after 1 remove stale [%d,%d] w=%d true [%d,%d] decay=%d\n", mn1,
           mx1, mx1 - mn1 + 1, lo, hi,
           (mx1 - mn1 + 1) - (hi >= 0 ? hi - lo + 1 : 0));
    /* Clear whole slice -> worst decay. */
    for (int y = 0; y < 128; ++y)
        (void)world_set_block(g.world, ex, y, ez, 0);
    (void)world_resolve_column(g.world, ex >> 4, ez >> 4, &v);
    int mn2 = v.col_min[idx], mx2 = v.col_max[idx];
    lo = 128; hi = -1;
    for (int y = 0; y < 128; ++y) {
        uint8_t id = 0;
        world_get_block(g.world, ex, y, ez, &id);
        if (id != 0) { if (y < lo) lo = y; hi = y; }
    }
    printf("after clear stale [%d,%d] w=%d true empty=%d decay=%d\n", mn2,
           mx2, mx2 - mn2 + 1, hi < 0,
           hi < 0 ? mx2 - mn2 + 1 : 0);
    game_free(&g);
    return 0;
}
