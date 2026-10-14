/* Furnace smelt chain: the Beta inputs this furnace accepts and what each
 * one becomes. Pork cooks, clay fires into brick, logs char, cactus greens,
 * and charcoal burns like coal. Material inputs ride the input slot with
 * the high bit set (FURNACE_INPUT_MATERIAL packing), so a pork smelt and a
 * save/load round-trip prove the record layout never changed.
 *
 * Run with a private save directory. Usage: test_furnace_smelt
 */
#include "game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEED 0xF07E5201u

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

static void new_game(Game *game) {
    memset(game, 0, sizeof(*game));
    if (!game_alloc(game)) {
        (void)fputs("could not allocate the world layer\n", stderr);
        exit(2);
    }
    if (!game_new_world(game, SEED)) {
        (void)fputs("could not start a new world\n", stderr);
        exit(2);
    }
    drain_window(game);
    game->game_mode = GAME_MODE_SURVIVAL;
}

/* A furnace entity at the player's feet, addressed directly: the struct is
   public and the tick reads it, so no UI dance is needed to load it. */
static FurnaceEntity *ready_furnace(Game *game) {
    const int fx = minenano_floorf(game->x);
    const int fz = minenano_floorf(game->z);
    const int fy = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    if (game_set_block(game, fx, fy, fz, BLOCK_FURNACE) != WORLD_ACCESS_OK)
        return NULL;
    if (game->furnace_count >= FURNACE_ENTITY_LIMIT) return NULL;
    FurnaceEntity *f = &game->furnaces[game->furnace_count++];
    memset(f, 0, sizeof(*f));
    f->x = (int16_t)fx;
    f->y = (int16_t)fy;
    f->z = (int16_t)fz;
    return f;
}

static void cook(Game *game, int frames) {
    for (int i = 0; i < frames; ++i)
        game_update(game, 0, 0, 0.05f);
}

/* Loads input+fuel, cooks until the input is gone, and returns the output
   id/count through the out parameters (0/0 when nothing smelted). */
static void smelt(Game *game, uint8_t in_id, int in_count, uint8_t fuel_id,
                  uint8_t *out_id, uint8_t *out_count) {
    FurnaceEntity *f = ready_furnace(game);
    if (!f) {
        *out_id = 0;
        *out_count = 0;
        return;
    }
    f->input_id = in_id;
    f->input_count = (uint8_t)in_count;
    f->fuel_id = fuel_id;
    f->fuel_count = 1;
    /* 200 cook ticks per item at ~1 per frame: 600 frames cover two pork,
       so the bigger batches below cook longer. */
    cook(game, in_count > 2 ? 1200 : 600);
    *out_id = f->output_id;
    *out_count = f->output_count;
}

int main(void) {
    Game game;
    new_game(&game);

    /* Raw pork cooks into cooked pork (the furnace takes materials now). */
    {
        uint8_t id = 0, count = 0;
        smelt(&game, (uint8_t)(ITEM_PORK | 0x80u), 2, ITEM_COAL, &id, &count);
        CHECK(id == ITEM_COOKED_PORK && count == 2);
    }
    /* Clay balls fire into brick. */
    {
        uint8_t id = 0, count = 0;
        smelt(&game, (uint8_t)(ITEM_CLAY_BALL | 0x80u), 4, ITEM_COAL, &id,
              &count);
        CHECK(id == ITEM_BRICK && count == 4);
    }
    /* Logs char into charcoal, and charcoal burns as fuel. */
    {
        uint8_t id = 0, count = 0;
        smelt(&game, BLOCK_WOOD, 1, ITEM_COAL, &id, &count);
        CHECK(id == ITEM_CHARCOAL && count == 1);
    }
    {
        uint8_t id = 0, count = 0;
        smelt(&game, BLOCK_SAND, 1, ITEM_CHARCOAL, &id, &count);
        CHECK(id == BLOCK_GLASS && count == 1);
    }
    /* Cactus greens into dye. */
    {
        uint8_t id = 0, count = 0;
        smelt(&game, BLOCK_CACTUS, 2, ITEM_COAL, &id, &count);
        CHECK(id == ITEM_CACTUS_GREEN && count == 2);
    }
    /* A pork smelt survives a save/load with its kind packing intact. A
       fresh pad two columns over keeps the lookup unambiguous: every smelt
       above appended at the spawn feet. */
    {
        game.x += 16.0f;
        game.z += 16.0f;
        FurnaceEntity *f = ready_furnace(&game);
        CHECK(f != NULL);
        f->input_id = (uint8_t)(ITEM_PORK | 0x80u);
        f->input_count = 1;
        f->fuel_id = ITEM_COAL;
        f->fuel_count = 1;
        CHECK(game_save(&game));
        game_free(&game);
        new_game(&game);
        CHECK(game_load(&game));
        drain_window(&game);
        CHECK(game.furnace_count >= 1);
        const FurnaceEntity *back = game_furnace_at(
            &game, f->x, f->y, f->z);
        CHECK(back != NULL);
        CHECK(back->input_id == (uint8_t)(ITEM_PORK | 0x80u));
        CHECK(back->input_count == 1);
        cook(&game, 600);
        back = game_furnace_at(&game, f->x, f->y, f->z);
        CHECK(back != NULL);
        CHECK(back->output_id == ITEM_COOKED_PORK);
        CHECK(back->output_count == 1);
    }

    game_free(&game);
    (void)puts("all furnace smelt checks passed");
    return 0;
}
