/* Ad-hoc: plants must be targetable/breakable; slabs keep geometry rule. */
#include "game.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u

static void drain(Game *g) {
    for (int i = 0; i < 300000; ++i)
        if (game_load_progress(g) == WORLD_STEP_READY) return;
}

int main(void) {
    Game g;
    memset(&g, 0, sizeof(g));
    if (!game_init(&g, SEED)) return 7;
    drain(&g);
    /* Flat arena in front of spawn: clear a row at eye height. */
    const int px = (int)g.x, pz = (int)g.z;
    const int py = (int)g.y;
    g.yaw = 0.0f;
    g.pitch = 0.0f;
    for (int dx = -2; dx <= 2; ++dx)
        for (int dy = -2; dy <= 2; ++dy)
            for (int dz = 1; dz <= 5; ++dz)
                (void)game_set_block(&g, px + dx, py + dy, pz + dz,
                                     BLOCK_AIR);
    /* Tall grass 3 ahead at eye level; mushroom 4 ahead. */
    (void)game_set_block(&g, px, py, pz + 3, BLOCK_TALL_GRASS);
    (void)game_set_block(&g, px, py, pz + 4, BLOCK_BROWN_MUSHROOM);
    int hx, hy, hz, lx, ly, lz;
    if (!game_ray_target(&g, &hx, &hy, &hz, &lx, &ly, &lz)) {
        fputs("FAIL: no target through plants\n", stderr);
        return 1;
    }
    printf("target: (%d,%d,%d) id=%u (want tall grass at z+3)\n", hx, hy,
           hz, game_block(&g, hx, hy, hz));
    if (hx != px || hy != py || hz != pz + 3) {
        fputs("FAIL: crosshair skipped the tall grass\n", stderr);
        return 1;
    }
    game_update(&g, INPUT_BREAK, INPUT_BREAK, 1.0f / 30.0f);
    if (game_block(&g, px, py, pz + 3) != BLOCK_AIR) {
        fputs("FAIL: tall grass did not break on click\n", stderr);
        return 1;
    }
    puts("tall grass breaks on click");
    /* Now the mushroom is exposed: target + break it. */
    if (!game_ray_target(&g, &hx, &hy, &hz, &lx, &ly, &lz) || hz != pz + 4) {
        fputs("FAIL: mushroom not targeted\n", stderr);
        return 1;
    }
    /* Cooldown from the previous break: tick it down. */
    for (int i = 0; i < 60; ++i)
        game_update(&g, 0, 0, 1.0f / 30.0f);
    game_update(&g, INPUT_BREAK, INPUT_BREAK, 1.0f / 30.0f);
    if (game_block(&g, px, py, pz + 4) != BLOCK_AIR) {
        fputs("FAIL: mushroom did not break on click\n", stderr);
        return 1;
    }
    puts("mushroom breaks on click");
    game_free(&g);
    puts("plant-break checks passed");
    return 0;
}
