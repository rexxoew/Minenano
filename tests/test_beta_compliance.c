/* The Beta 1.7.3 compliance ledger (F-14): one table, printed every run,
 * comparing what Minenano ships against what the era held. The study behind
 * docs/FEEL_OPPORTUNITIES.md found the kind of deviation a human review
 * misses — five tool durabilities sitting exactly +1 over the era while the
 * shears matched — so the table locks BOTH numbers per row: the Beta
 * reference and Minenano's own value at the time the row was written. A row
 * passes only when Minenano still equals its recorded value; an EQ row must
 * also equal Beta, a DELTA row is an accepted deviation, and a TRACK row has
 * no Beta reference yet (the study's wiki sources returned 403 — §6 says
 * validate against an exact 1.7.3 client, not the modern wiki).
 *
 * Drift fails in either direction: introducing a deviation is a failure, and
 * so is quietly "fixing" one — the fix must promote the row to EQ in this
 * table, which is exactly the review the ledger exists to force.
 *
 * Two rows cannot be read from a header and are measured by running the game
 * instead: `food` must never drain (hunger is Beta 1.8), and a killed zombie
 * must drop feathers — and only feathers — through the shipping loot path
 * (game_update -> mobs_player_attack -> game_mob_drop).
 *
 * Host-only: needs the world layer, no MINENANO_TESTING hooks.
 */
#include "game.h"
#include "mobs.h"
#include "world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The food row watches 200 in-game seconds from sunrise: with a 1200 s cycle
   that window never reaches night (game_is_night turns at day_phase 0.758),
   so no hostile can spawn, land a lethal hit and refill the field from the
   respawn path. */
#define FOOD_TICKS 4000

/* Six kills, each in its own block cell so block_drop_roll gives six distinct
   rolls: the zombie's feather count is (roll >> 8) % 3 and can be zero, but
   six independent cells all rolling zero is the point the row would fail on.
   Offsets stay inside the swing (reach 4, feet-vs-chest -0.62) with margin
   for the step a chasing zombie takes before the swing lands. */
#define KILL_COUNT 6
static const float KILL_DX[KILL_COUNT] = {-0.5f, 0.5f, -0.5f, 0.5f, -0.5f, 0.5f};
static const float KILL_DZ[KILL_COUNT] = {1.0f, 1.4f, 2.2f, 2.6f, 3.2f, 3.6f};

typedef struct {
    int food_ok;    /* food still 17 after FOOD_TICKS of survival updates */
    int kills;      /* placed zombies that actually died to the swing */
    int feathers;   /* new feather count from those kills */
    int foreign;    /* new material drops of any OTHER id from those kills */
} EraChecks;

typedef struct {
    const char *group;
    const char *item;
    double beta;      /* era reference; NAN when the study recorded none */
    double recorded;  /* Minenano's value when this row was written */
    double actual;    /* measured now */
    const char *source;
} Row;

static int drain_window(Game *game) {
    for (int i = 0; i < 400000; ++i) {
        const WorldStepResult result = game_load_progress(game);
        if (result == WORLD_STEP_READY) return 1;
        if (result == WORLD_STEP_ERROR) return 0;
    }
    return 0;
}

static void new_game(Game *game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    if (!game_alloc(game)) {
        (void)fputs("could not allocate the world layer\n", stderr);
        exit(2);
    }
    if (!game_new_world(game, seed)) {
        (void)fputs("could not start a new world\n", stderr);
        exit(2);
    }
    if (!drain_window(game)) {
        (void)fputs("the window never became resident\n", stderr);
        exit(3);
    }
}

/* Every material drop on the ground, summed per item id. */
static void count_material(const Game *game, int by_id[256]) {
    memset(by_id, 0, 256 * sizeof(int));
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        const ItemEntity *entity = &game->items[i];
        if (entity->alive && entity->kind == RECIPE_MATERIAL)
            by_id[entity->id] += entity->count;
    }
}

/* The two behavior rows, run on one generated world in shipping order:
   first the long survival stretch for the food claim, then the kills. */
static void run_era_checks(Game *game, EraChecks *out) {
    /* --- food never drains ------------------------------------------------
       Survival mode is the honest setting: a drain that only exists under
       survival rules must be caught, and the daylight window keeps the body
       alive so the respawn path (which refills food) cannot fake the row. */
    game->food = 17;
    for (int i = 0; i < FOOD_TICKS; ++i) game_update(game, 0, 0, 0.05f);
    out->food_ok = (game->food == 17);

    /* --- the zombie drops feathers, and only feathers --------------------- */
    int before[256];
    count_material(game, before);

    /* Night: mobs.c despawns a day-burner on the first update in daylight,
       recycling the body before the swing could land. Creative: the swing
       hits for 1000 there, so one press is exactly one kill (mobs.c damage
       and the wear path both stay out of the way). yaw 0 faces +z. */
    game->day_phase = 0.8f;
    game->game_mode = GAME_MODE_CREATIVE;
    game->yaw = 0.0f;

    int kills = 0;
    for (int k = 0; k < KILL_COUNT; ++k) {
        int slot = -1;
        for (int i = 0; i < MOB_LIMIT; ++i)
            if (!mobs_at(&game->mobs, i)) { slot = i; break; }
        if (slot < 0) break;
        const float feet = game->y - PLAYER_EYE_HEIGHT;
        mob_setup(&game->mobs.mobs[slot], MOB_KIND_ZOMBIE,
                  game->x + KILL_DX[k], feet, game->z + KILL_DZ[k]);
        game_update(game, 0, INPUT_BREAK, 0.05f);
        if (!mobs_at(&game->mobs, slot)) ++kills;   /* dead: NULL slot */
    }

    int after[256];
    count_material(game, after);
    out->kills = kills;
    out->feathers = after[ITEM_FEATHER] - before[ITEM_FEATHER];
    out->foreign = 0;
    for (int id = 0; id < 256; ++id)
        if (id != ITEM_FEATHER && after[id] > before[id])
            out->foreign += after[id] - before[id];
}

/* Verdict for one row; see the header comment for the discipline. */
static const char *row_status(const Row *row, int *failures,
                              char *buf, size_t size) {
    const double eps = 1.0e-4;
    if (isnan(row->beta)) {
        if (fabs(row->actual - row->recorded) <= eps)
            return "TRACK (no Beta ref)";
        ++*failures;
        (void)snprintf(buf, size, "FAIL got %g, recorded %g",
                       row->actual, row->recorded);
        return buf;
    }
    if (fabs(row->actual - row->beta) <= eps &&
        fabs(row->recorded - row->beta) <= eps)
        return "OK";
    if (fabs(row->actual - row->recorded) <= eps &&
        fabs(row->recorded - row->beta) > eps) {
        (void)snprintf(buf, size, "DEVIATION %+.0f (locked)",
                       row->recorded - row->beta);
        return buf;
    }
    ++*failures;
    if (fabs(row->actual - row->beta) <= eps) {
        (void)snprintf(buf, size,
                       "FAIL deviation fixed - promote the row to OK");
        return buf;
    }
    (void)snprintf(buf, size, "FAIL got %g, recorded %g",
                   row->actual, row->recorded);
    return buf;
}

int main(void) {
    Game game;
    EraChecks era;
    new_game(&game, 0x5eed7e11u);   /* the F-11 census seed: grass + tree */
    run_era_checks(&game, &era);
    game_free(&game);

    Row rows[] = {
        /* --- tools: the study's +1 cluster (FEEL_OPPORTUNITIES 2.G) ------- */
        {"tools", "wood pickaxe durability", 59.0, 60.0,
         tool_durability_for(TOOL_PICKAXE, PICKAXE_WOOD), "study F-14"},
        {"tools", "stone pickaxe durability", 131.0, 132.0,
         tool_durability_for(TOOL_PICKAXE, PICKAXE_STONE), "study F-14"},
        {"tools", "iron pickaxe durability", 250.0, 251.0,
         tool_durability_for(TOOL_PICKAXE, PICKAXE_IRON), "study F-14"},
        {"tools", "diamond pickaxe durability", 1561.0, 1562.0,
         tool_durability_for(TOOL_PICKAXE, PICKAXE_DIAMOND), "study F-14"},
        {"tools", "gold pickaxe durability", 32.0, 33.0,
         tool_durability_for(TOOL_PICKAXE, PICKAXE_GOLD), "study F-14"},
        {"tools", "shears durability", 238.0, 238.0,
         tool_durability_for(TOOL_SHEARS, TIER_SHEARS), "study F-14"},
        /* --- containers --------------------------------------------------- */
        {"chest", "slots per chest", 27.0, 18.0, CHEST_SLOT_COUNT,
         "accepted: MECHANICS_PASS"},
        /* --- player constants (fidelity claims, CHANGELOG iteration 11) ---- */
        {"player", "max health (hearts x2)", 20.0, 20.0, MAX_PLAYER_HEALTH,
         "era"},
        {"player", "body height (blocks)", 1.80, 1.80, PLAYER_HEIGHT,
         "era"},
        {"player", "eye height (blocks)", 1.62, 1.62, PLAYER_EYE_HEIGHT,
         "era"},
        {"player", "body radius (blocks)", NAN, 0.22, PLAYER_RADIUS,
         "no Beta ref"},
        {"player", "max food (vestigial)", NAN, 20.0, MAX_PLAYER_FOOD,
         "no Beta ref"},
        /* --- measured behavior rows --------------------------------------- */
        {"era", "food never drains", 1.0, 1.0, (double)era.food_ok,
         "anti-1.8 (5)"},
        {"era", "zombie drops only feathers", 1.0, 1.0,
         (era.kills == KILL_COUNT && era.feathers >= 1 &&
          era.foreign == 0) ? 1.0 : 0.0,
         "FEEL (5)"},
    };
    const int count = (int)(sizeof(rows) / sizeof(rows[0]));

    (void)printf("era probes: food 17 -> %s after %d ticks; zombies: %d/%d "
                 "kills, %+d feathers, %d foreign material drop(s)\n",
                 era.food_ok ? "unchanged" : "CHANGED", FOOD_TICKS,
                 era.kills, KILL_COUNT, era.feathers, era.foreign);

    puts("Beta 1.7.3 compliance ledger (test_beta_compliance)");
    puts("group      item                             beta   today  status");
    puts("---------- -------------------------------- ------ ------ "
         "------------------------------ ------------");

    int failures = 0, conforming = 0, deviations = 0, tracked = 0;
    for (int i = 0; i < count; ++i) {
        char beta_s[16], buf[96];
        if (isnan(rows[i].beta))
            (void)snprintf(beta_s, sizeof(beta_s), "n.d.");
        else
            (void)snprintf(beta_s, sizeof(beta_s), "%g", rows[i].beta);
        const char *status = row_status(&rows[i], &failures, buf, sizeof(buf));
        if (strncmp(status, "OK", 2) == 0) ++conforming;
        else if (strncmp(status, "DEVIATION", 9) == 0) ++deviations;
        else if (strncmp(status, "TRACK", 5) == 0) ++tracked;
        (void)printf("%-10s %-32s %6s %6g  %-30s %s\n",
                     rows[i].group, rows[i].item, beta_s, rows[i].actual,
                     status, rows[i].source);
    }

    puts("accepted structural deviations (not value-checkable): recipe "
         "browser instead of a 3x3 grid, hotbar by reference to the 36-slot "
         "pool, water without sorting/refraction.");
    puts("Beta values come from the F-14 study; validate against an exact "
         "1.7.3 client before changing any row (FEEL_OPPORTUNITIES.md 6).");
    (void)printf("%d rows: %d conforming, %d accepted deviations, %d "
                 "tracked, %d failures\n",
                 count, conforming, deviations, tracked, failures);
    if (failures) {
        (void)fprintf(stderr, "beta compliance ledger: %d failing row(s)\n",
                      failures);
        return 1;
    }
    puts("all beta compliance rows passed");
    return 0;
}
