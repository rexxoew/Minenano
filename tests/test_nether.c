/* The Nether crossing, end to end through the public surface.
 *
 * On a flat arena: raise a 4x5 obsidian frame, strike it with flint and
 * steel (the 2x3 fills with portal, one steel spent), stand inside for four
 * seconds (overworld -> Nether at 1:8 with a built arrival ring), save and
 * reload down there (dimension and netherrack persist), stand inside again
 * (back at the recorded overworld portal). Plus the generator's own
 * contract, straight from worldgen_nether_section: bedrock shells at 0 and
 * 127, deterministic bytes.
 *
 * The linked network: the first crossing records its twin (count 1, exact
 * cells both ends); the way back updates instead of doubling; a second
 * crossing through the same frame lands on the recorded twin (no new ring);
 * a frame one cell over adopts the standing ring; a far frame builds a
 * second twin (count 2, persisted). Pigmen trade gold for Nether goods
 * (calm only), ghast tears stock and heal, and one chunk in eight carries
 * a fortress ruin.
 */
#include "game.h"
#include "mobs.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_SEED 0x51ed2701u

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

/* Jumps the body to (x, z) and pulls the window along: edits after a
   far jump need resident columns, and pumping alone never recenters. */
static void teleport(Game *game, int x, int z) {
    game->x = (float)x + 0.5f;
    game->z = (float)z + 0.5f;
    world_request_window(game->world, x >> 4, z >> 4);
    drain_window(game);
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
    drain_window(game);
    game->game_mode = GAME_MODE_SURVIVAL;
}

static void press(Game *game, uint32_t pressed) {
    game_update(game, 0, pressed, 0.02f);
}

static void advance(Game *game, float seconds) {
    for (float t = 0.0f; t < seconds; t += 0.05f)
        game_update(game, 0, 0, 0.05f);
}

static int arena_feet = 0;
static int arena_px = 0, arena_pz = 0;

static void build_arena(Game *game) {
    arena_px = minenano_floorf(game->x);
    arena_pz = minenano_floorf(game->z);
    arena_feet = minenano_floorf(game->y - PLAYER_EYE_HEIGHT);
    for (int dx = -4; dx <= 4; ++dx) {
        for (int dz = -4; dz <= 4; ++dz) {
            (void)game_set_block(game, arena_px + dx, arena_feet - 1,
                                 arena_pz + dz, BLOCK_STONE);
            (void)game_set_meta(game, arena_px + dx, arena_feet - 1,
                                arena_pz + dz, 0);
            for (int dy = 0; dy <= 6; ++dy) {
                (void)game_set_block(game, arena_px + dx, arena_feet + dy,
                                      arena_pz + dz, BLOCK_AIR);
                (void)game_set_meta(game, arena_px + dx, arena_feet + dy,
                                     arena_pz + dz, 0);
            }
        }
    }
    game->x = (float)arena_px + 0.5f;
    game->z = (float)arena_pz + 0.5f;
    game->y = (float)arena_feet + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    mobs_init(&game->mobs, 0);
}

static void face_block(Game *game, int x, int y, int z) {
    const float dx = (float)x + 0.5f - game->x;
    const float dy = (float)y + 0.5f - game->y;
    const float dz = (float)z + 0.5f - game->z;
    game->yaw = atan2f(dx, dz);
    game->pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
    if (game->pitch > 1.3f) game->pitch = 1.3f;
    if (game->pitch < -1.3f) game->pitch = -1.3f;
}

static uint8_t block_at(Game *game, int x, int y, int z) {
    return game_block(game, x, y, z);
}

static int slot_of_item(const Game *game, uint8_t kind, uint8_t id) {
    for (int i = 0; i < INV_SLOT_LIMIT; ++i)
        if (game->slots[i].count > 0 && game->slots[i].kind == kind &&
            game->slots[i].id == id)
            return i;
    return -1;
}

/* Counts an id in the box around (x, y, z). */
static int count_near(Game *game, uint8_t id, int x, int y, int z, int r) {
    int n = 0;
    for (int dx = -r; dx <= r; ++dx)
        for (int dy = -r; dy <= r; ++dy)
            for (int dz = -r; dz <= r; ++dz)
                if (block_at(game, x + dx, y + dy, z + dz) == id) ++n;
    return n;
}

/* Raises an unlit x-span 4x5 obsidian frame with (x, y, z) at the interior
   origin (feet cell of the 2x3). */
static void raise_frame(Game *game, int x, int y, int z) {
    for (int ry = 0; ry <= 4; ++ry)
        for (int rx = -1; rx <= 2; ++rx) {
            const int edge = ry == 0 || ry == 4 || rx == -1 || rx == 2;
            if (!edge) continue;
            (void)game_set_block(game, x + rx, y + ry, z, BLOCK_OBSIDIAN);
            (void)game_set_meta(game, x + rx, y + ry, z, 0);
        }
}

/* Flattens a 5x5 pad around (px, pz) at feet level: stone floor, air above.
   The far frames stand on wild terrain, so each gets its own bubble. */
static void build_pad(Game *game, int px, int feet, int pz) {
    for (int dx = -2; dx <= 2; ++dx) {
        for (int dz = -2; dz <= 2; ++dz) {
            (void)game_set_block(game, px + dx, feet - 1, pz + dz,
                                 BLOCK_STONE);
            (void)game_set_meta(game, px + dx, feet - 1, pz + dz, 0);
            for (int dy = 0; dy <= 6; ++dy) {
                (void)game_set_block(game, px + dx, feet + dy, pz + dz,
                                     BLOCK_AIR);
                (void)game_set_meta(game, px + dx, feet + dy, pz + dz, 0);
            }
        }
    }
}

/* Stands inside the frame at (x, y, z) and strikes it: 1 when the spark
   lights the crossing (the steel spends), 0 otherwise. The flint must
   already be bound to hotbar 0. */
static int light_frame(Game *game, int x, int y, int z) {
    game->x = (float)x + 0.5f;
    game->z = (float)z + 0.5f;
    game->y = (float)(y + 1) + PLAYER_EYE_HEIGHT;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    face_block(game, x, y + 1, z);
    advance(game, 0.3f);
    press(game, INPUT_PLACE);
    return game->status_message == STATUS_PORTAL_LIT;
}

int main(void) {
    /* --- Generator contract: shells, determinism ---------------------- */
    {
        static uint8_t a[4096], b[4096], ma[4096], mb[4096];
        CHECK(worldgen_nether_section(TEST_SEED, 27, 0, 26, a, ma) ==
              WORLDGEN_OK);
        for (int i = 0; i < 256; ++i) CHECK(a[i] == BLOCK_BEDROCK);
        CHECK(worldgen_nether_section(TEST_SEED, 27, 7, 26, b, mb) ==
              WORLDGEN_OK);
        /* Top section (y 112..127): the y=127 slice is bedrock shell. */
        for (int lz = 0; lz < 16; ++lz)
            for (int lx = 0; lx < 16; ++lx)
                CHECK(b[(size_t)15 * 256 + (size_t)lz * 16 + (size_t)lx] ==
                      BLOCK_BEDROCK);
        /* Deterministic bytes: same inputs, same section. */
        CHECK(worldgen_nether_section(TEST_SEED, 27, 0, 26, b, mb) ==
              WORLDGEN_OK);
        CHECK(memcmp(a, b, sizeof(a)) == 0);
        /* Wrong lineage rejected, and the mass is real netherrack. */
        CHECK(worldgen_nether_callback(NULL, TEST_SEED,
                                       MINENANO_WORLDGEN_VERSION, 27, 0, 26,
                                       b, mb) ==
              WORLDGEN_UNSUPPORTED_VERSION);
        CHECK(worldgen_nether_callback(NULL, TEST_SEED,
                                       MINENANO_NETHER_VERSION, 27, 3, 26, b,
                                       mb) == WORLDGEN_OK);
        int rack = 0, lava = 0, souls = 0, glow = 0;
        for (int i = 0; i < 4096; ++i) {
            if (b[i] == BLOCK_NETHERRACK) ++rack;
            else if (b[i] == BLOCK_STATIONARY_LAVA) ++lava;
            else if (b[i] == BLOCK_SOUL_SAND) ++souls;
            else if (b[i] == BLOCK_GLOWSTONE) ++glow;
        }
        CHECK(rack > 1000);
        (void)lava;
        (void)souls;
        (void)glow;
    }

    /* --- Fortress ruins: one chunk in eight builds in brick ------------ */
    {
        static uint8_t f[4096], fm[4096], g[4096], gm[4096];
        int fort_x = -1, fort_z = -1;
        for (int cz = 0; cz < 16 && fort_x < 0; ++cz) {
            for (int cx = 0; cx < 16 && fort_x < 0; ++cx) {
                CHECK(worldgen_nether_section(TEST_SEED, cx, 4, cz, f,
                                              fm) == WORLDGEN_OK);
                int brick = 0;
                for (int i = 0; i < 4096; ++i)
                    if (f[i] == BLOCK_NETHER_BRICK) ++brick;
                /* A well-sited ruin lays deck, walls and court; a buried
                   one lays little. One good site in 256 chunks is certain
                   enough to pin without flaking. */
                if (brick >= 24) {
                    fort_x = cx;
                    fort_z = cz;
                }
            }
        }
        CHECK(fort_x >= 0);
        /* Deterministic: the same chunk bakes the same ruin. */
        CHECK(worldgen_nether_section(TEST_SEED, fort_x, 4, fort_z, g,
                                      gm) == WORLDGEN_OK);
        CHECK(memcmp(f, g, sizeof(f)) == 0);
    }

    Game game;
    new_game(&game, TEST_SEED);
    build_arena(&game);

    /* --- Raise a frame and light it ----------------------------------- */
    const int x = arena_px - 1, y = arena_feet, z = arena_pz - 1;
    for (int ry = 0; ry <= 4; ++ry)
        for (int rx = -1; rx <= 2; ++rx) {
            const int edge = ry == 0 || ry == 4 || rx == -1 || rx == 2;
            if (!edge) continue;
            (void)game_set_block(&game, x + rx, y + ry, z, BLOCK_OBSIDIAN);
            (void)game_set_meta(&game, x + rx, y + ry, z, 0);
        }
    memset(game.slots, 0, sizeof(game.slots));
    CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL, 2) == 0);
    CHECK(game_hotbar_bind(&game, 0,
                           slot_of_item(&game, RECIPE_MATERIAL,
                                        ITEM_FLINT_AND_STEEL)) == 1);
    /* Stand inside the ring and strike the wall: the placement cell is an
       interior cell, so the spark lights the crossing, not a fire. */
    game.x = (float)x + 0.5f;
    game.z = (float)z + 0.5f;
    game.y = (float)y + 1.0f + PLAYER_EYE_HEIGHT;
    face_block(&game, x, y + 1, z);
    advance(&game, 0.3f);
    press(&game, INPUT_PLACE);
    CHECK(game.status_message == STATUS_PORTAL_LIT);
    CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL) == 1);
    int lit = 0;
    for (int iy = 1; iy <= 3; ++iy)
        for (int ix = 0; ix <= 1; ++ix)
            if (block_at(&game, x + ix, y + iy, z) == BLOCK_NETHER_PORTAL)
                ++lit;
    CHECK(lit == 6);

    /* --- Four seconds inside crosses at 8:1 ---------------------------- */
    advance(&game, 4.5f);
    CHECK(game.dimension == -1);
    {
        const int ex = (int)floorf((float)x / 8.0f);
        const int ez = (int)floorf((float)z / 8.0f);
        CHECK(fabsf(game.x - ((float)ex + 0.5f)) < 3.0f);
        CHECK(fabsf(game.z - ((float)ez + 0.5f)) < 3.0f);
        /* The arrival ring stands around the body. */
        const int px = (int)floorf(game.x), py = (int)floorf(game.y),
                  pz = (int)floorf(game.z);
        CHECK(count_near(&game, BLOCK_OBSIDIAN, px, py, pz, 4) >= 10);
        CHECK(count_near(&game, BLOCK_NETHER_PORTAL, px, py, pz, 4) == 6);
        CHECK(game.return_x == x || game.return_x == x + 1);
        /* The crossing recorded its twin: one link, exact cells both
           ends (overworld return cell, nether arrival interior). */
        CHECK(game.portal_link_count == 1);
        CHECK(game.portal_links[0].ox == game.return_x);
        CHECK(game.portal_links[0].oy == game.return_y);
        CHECK(game.portal_links[0].oz == game.return_z);
        CHECK(game.portal_links[0].nx == px);
        CHECK(game.portal_links[0].ny == (int)floorf(game.y -
                                                     PLAYER_EYE_HEIGHT));
        CHECK(game.portal_links[0].nz == pz);
    }

    /* --- Save and reload down there ------------------------------------ */
    CHECK(game_save(&game));
    game_free(&game);
    new_game(&game, TEST_SEED);
    CHECK(game_load(&game));
    drain_window(&game);
    CHECK(game.dimension == -1);
    /* The link tail persists with the dimension. */
    CHECK(game.portal_link_count == 1);
    {
        const int px = (int)floorf(game.x), py = (int)floorf(game.y),
                  pz = (int)floorf(game.z);
        CHECK(count_near(&game, BLOCK_NETHERRACK, px, py, pz, 8) >= 1);
    }

    /* --- Standing inside again crosses back ----------------------------- */
    {
        const int px = (int)floorf(game.x), py = (int)floorf(game.y),
                  pz = (int)floorf(game.z);
        CHECK(count_near(&game, BLOCK_NETHER_PORTAL, px, py, pz, 4) == 6);
    }
    advance(&game, 4.5f);
    CHECK(game.dimension == 0);
    CHECK(fabsf(game.x - ((float)game.return_x + 0.5f)) < 3.0f);
    CHECK(fabsf(game.z - ((float)game.return_z + 0.5f)) < 3.0f);
    /* The way back updates the link instead of doubling it. */
    CHECK(game.portal_link_count == 1);

    /* --- Same frame again: twin reuse, no new ring --------------------- */
    {
        const int tx = game.portal_links[0].nx;
        const int ty = game.portal_links[0].ny;
        const int tz = game.portal_links[0].nz;
        /* Still inside the overworld frame: cross and land on the exact
           recorded twin, ring untouched, record untouched. */
        advance(&game, 4.5f);
        CHECK(game.dimension == -1);
        CHECK(game.portal_link_count == 1);
        CHECK(fabsf(game.x - ((float)tx + 0.5f)) < 0.01f);
        CHECK(fabsf(game.y - ((float)ty + PLAYER_EYE_HEIGHT)) < 0.01f);
        CHECK(fabsf(game.z - ((float)tz + 0.5f)) < 0.01f);
        const int px = (int)floorf(game.x), py = (int)floorf(game.y),
                  pz = (int)floorf(game.z);
        CHECK(count_near(&game, BLOCK_NETHER_PORTAL, px, py, pz, 4) == 6);
    }

    /* --- Back over, then a near frame adopts the standing ring --------- */
    advance(&game, 4.5f);
    CHECK(game.dimension == 0);
    CHECK(game.portal_link_count == 1);
    CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL, 2) ==
          0);
    {
        /* One cell over in div8 terms: the mapped point sits a block from
           the first twin, so the crossing adopts it instead of building. */
        const int x3 = x + 8, z3 = z;
        const int feet3 = minenano_floorf(game.y - PLAYER_EYE_HEIGHT);
        teleport(&game, x3, z3);
        build_pad(&game, x3, feet3, z3);
        raise_frame(&game, x3, feet3, z3);
        CHECK(light_frame(&game, x3, feet3, z3));
        CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_FLINT_AND_STEEL) ==
              2);
        advance(&game, 4.5f);
        CHECK(game.dimension == -1);
        /* Adopted, not built: the arrival is the first twin exactly, and
           the record repoints its overworld end at the new frame. */
        CHECK(game.portal_link_count == 1);
        CHECK(game.portal_links[0].ox == x3);
        CHECK(game.portal_links[0].oz == z3);
        CHECK(fabsf(game.x - ((float)game.portal_links[0].nx + 0.5f)) <
              0.01f);
        CHECK(fabsf(game.z - ((float)game.portal_links[0].nz + 0.5f)) <
              0.01f);
    }

    /* --- Back over, then a far frame builds a second twin -------------- */
    advance(&game, 4.5f);
    CHECK(game.dimension == 0);
    CHECK(game.portal_link_count == 1);
    {
        /* Nineteen div8 cells from the first twin: past adoption range,
           so a fresh ring rises and the network holds two links. */
        const int x4 = x + 152, z4 = z;
        const int feet4 = minenano_floorf(game.y - PLAYER_EYE_HEIGHT);
        teleport(&game, x4, z4);
        build_pad(&game, x4, feet4, z4);
        raise_frame(&game, x4, feet4, z4);
        CHECK(light_frame(&game, x4, feet4, z4));
        advance(&game, 4.5f);
        CHECK(game.dimension == -1);
        /* Nineteen div8 cells from the first twin: out of adoption range,
           so a fresh ring rises and the network holds two links. */
        CHECK(game.portal_link_count == 2);
        CHECK(game.portal_links[1].ox == x4);
        CHECK(game.portal_links[1].oz == z4);
        const int dx = (int)game.portal_links[1].nx -
                       (int)game.portal_links[0].nx;
        const int dz = (int)game.portal_links[1].nz -
                       (int)game.portal_links[0].nz;
        CHECK(dx * dx + dz * dz > 16 * 16);
        const int px = (int)floorf(game.x), py = (int)floorf(game.y),
                  pz = (int)floorf(game.z);
        CHECK(count_near(&game, BLOCK_NETHER_PORTAL, px, py, pz, 4) == 6);
    }

    /* --- Pigmen trade gold for Nether goods (calm only) ---------------- */
    {
        const int px = (int)floorf(game.x);
        const int py = (int)floorf(game.y - PLAYER_EYE_HEIGHT);
        const int pz = (int)floorf(game.z);
        mob_setup(&game.mobs.mobs[0], MOB_KIND_ZOMBIE_PIGMAN,
                  (float)px + 2.0f, (float)py, (float)pz);
        game.mobs.mobs[0].on_ground = 1;
        CHECK(mobs_at(&game.mobs, 0) != NULL);
        CHECK(mobs_at(&game.mobs, 0)->kind == MOB_KIND_ZOMBIE_PIGMAN);
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_GOLD_INGOT, 3) == 0);
        CHECK(game_hotbar_bind(&game, 1,
                               slot_of_item(&game, RECIPE_MATERIAL,
                                            ITEM_GOLD_INGOT)) == 1);
        game.hotbar_index = 1;
        face_block(&game, px + 2, py, pz);
        const unsigned gold_before =
            game_inv_count(&game, RECIPE_MATERIAL, ITEM_GOLD_INGOT);
        const unsigned pay_before[6] = {
            game_inv_count(&game, RECIPE_MATERIAL, ITEM_SULPHUR),
            game_inv_count(&game, RECIPE_BLOCK, BLOCK_GLOWSTONE),
            game_inv_count(&game, RECIPE_BLOCK, BLOCK_SOUL_SAND),
            game_inv_count(&game, RECIPE_BLOCK, BLOCK_OBSIDIAN),
            game_inv_count(&game, RECIPE_MATERIAL, ITEM_FLINT),
            game_inv_count(&game, RECIPE_BLOCK, BLOCK_NETHERRACK)
        };
        press(&game, INPUT_PLACE);
        CHECK(game.status_message == STATUS_BARTERED);
        CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_GOLD_INGOT) ==
              gold_before - 1);
        /* Exactly one row of the pay table landed, in full. */
        const int paid =
            (game_inv_count(&game, RECIPE_MATERIAL, ITEM_SULPHUR) ==
             pay_before[0] + 2) +
            (game_inv_count(&game, RECIPE_BLOCK, BLOCK_GLOWSTONE) ==
             pay_before[1] + 1) +
            (game_inv_count(&game, RECIPE_BLOCK, BLOCK_SOUL_SAND) ==
             pay_before[2] + 4) +
            (game_inv_count(&game, RECIPE_BLOCK, BLOCK_OBSIDIAN) ==
             pay_before[3] + 1) +
            (game_inv_count(&game, RECIPE_MATERIAL, ITEM_FLINT) ==
             pay_before[4] + 3) +
            (game_inv_count(&game, RECIPE_BLOCK, BLOCK_NETHERRACK) ==
             pay_before[5] + 8);
        CHECK(paid == 1);
        /* An angry body does not trade: the ingot stays, no gift lands.
           The spawner may have filled the pool during the crossings, so
           every other body is cleared first — the angry one must be the
           only pigman in reach. */
        for (int i = 1; i < MOB_LIMIT; ++i)
            game.mobs.mobs[i].alive = 0;
        game.mobs.mobs[0].angry = 1;
        /* Past the place cooldown, or the press is swallowed and the old
           BARTERED sentence (stale, not re-fired) fails the check below. */
        advance(&game, 0.3f);
        press(&game, INPUT_PLACE);
        CHECK(game.status_message != STATUS_BARTERED);
        CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_GOLD_INGOT) ==
              gold_before - 1);
    }

    /* --- Ghast tears stock, name and heal ------------------------------- */
    {
        CHECK(strcmp(game_item_name(ITEM_GHAST_TEAR), "GHAST TEAR") == 0);
        CHECK(game_inv_add(&game, RECIPE_MATERIAL, ITEM_GHAST_TEAR, 2) == 0);
        const int tear_slot = slot_of_item(&game, RECIPE_MATERIAL,
                                           ITEM_GHAST_TEAR);
        CHECK(tear_slot >= 0);
        game.health = 12;
        CHECK(game_inv_use(&game, tear_slot) != 0);
        CHECK(game.health == 12 + GHAST_TEAR_HEAL);
        CHECK(game.status_message == STATUS_ATE);
        CHECK(game_inv_count(&game, RECIPE_MATERIAL, ITEM_GHAST_TEAR) == 1);
    }

    /* --- The two-link network persists ---------------------------------- */
    CHECK(game_save(&game));
    game_free(&game);
    new_game(&game, TEST_SEED);
    CHECK(game_load(&game));
    drain_window(&game);
    CHECK(game.dimension == -1);
    CHECK(game.portal_link_count == 2);

    (void)puts("nether checks passed successfully!");
    return 0;
}
