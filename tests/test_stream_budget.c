/* Streaming wall-clock budget (mechanism test).
 *
 * game.stream_budget_ms caps what one live game_load_progress call spends
 * past the world unit: once the world unit already cost more than the
 * budget, the discretionary LOD slice waits for the next call. Spawn settle
 * and saves always run — only the slice is gated — and zero (the shipping
 * default) disables the clock reads entirely.
 *
 * The clock is scripted (game_set_stream_clock) so every trip/pass below is
 * exact, with uniform gaps that stay aligned no matter how many calls
 * return early from world work.
 */

#include "game.h"
#include "lod.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0x51ed2701u
#define MS (1000000u)

static uint64_t script[256];
static int script_n = 0;
static int script_i = 0;

static uint64_t script_clock(void) {
    if (script_i < script_n) return script[script_i++];
    return script_n > 0 ? script[script_n - 1] : 0;
}

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void drain_world(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
}

int main(void) {
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) {
        fputs("game_alloc failed\n", stderr);
        return 2;
    }
    if (!game_new_world(&game, SEED)) {
        fputs("game_new_world failed\n", stderr);
        return 2;
    }
    drain_world(&game);
    CHECK(game.world_ready);
    CHECK(game.lod != NULL);
    /* Queue the distant fill without draining it: every assertion below is
       about whether progress steps it. */
    lod_request_window(game.lod, (int)game.x, (int)game.z);
    game_set_stream_clock(script_clock);

    /* --- Tripping budget: the world unit costs 20 ms, the cap is 8 ------ */
    game.stream_budget_ms = 8;
    script_n = 0;
    for (int i = 0; i < 64; ++i) {
        script[script_n++] = (uint64_t)(i * 2) * 20u * MS;
        script[script_n++] = (uint64_t)(i * 2 + 1) * 20u * MS;
    }
    script_i = 0;
    /* The drain above may already have stepped the distant fill: pin the
       counters, not zeroes, and require the tripping calls to move
       nothing. */
    const int ready_before = lod_ready_chunks(game.lod);
    const int pending_before = lod_pending_chunks(game.lod);
    CHECK(pending_before > 0);
    for (int i = 0; i < 32; ++i) (void)game_load_progress(&game);
    /* Thirty-two over-budget calls stepped nothing: the horizon waited. */
    CHECK(lod_pending_chunks(game.lod) == pending_before);
    CHECK(lod_ready_chunks(game.lod) == ready_before);

    /* --- Passing budget: the world unit costs 1 ms --------------------- */
    script_n = 0;
    for (int i = 0; i < 64; ++i) {
        script[script_n++] = (uint64_t)(i * 2) * 1u * MS;
        script[script_n++] = (uint64_t)(i * 2 + 1) * 1u * MS;
    }
    script_i = 0;
    for (int i = 0; i < 32; ++i) (void)game_load_progress(&game);
    /* Same cap, cheap world: the fill moved (fewer pending, more ready). */
    CHECK(lod_pending_chunks(game.lod) < pending_before);
    CHECK(lod_ready_chunks(game.lod) > ready_before);

    /* --- Legacy (budget 0): the clock is never read --------------------- */
    game.stream_budget_ms = 0;
    script_i = 0;
    for (int i = 0; i < 8; ++i) (void)game_load_progress(&game);
    CHECK(script_i == 0);

    game_set_stream_clock(NULL);
    game_free(&game);
    (void)puts("all stream-budget checks passed");
    return 0;
}
