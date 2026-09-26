#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* Deterministic fixture world: bedrock at y==0, stone up to y==40, air above,
   and a 3-block-high tunnel at y 18..20 carved across the middle of the map so
   there is a real cave to light. Block ids are the world layer's own minimal
   vocabulary (0 air, 1 stone, 2 bedrock, 3 torch-ish emitter) so the test
   never depends on the game registry. */
#define LIGHT_TEST_VERSION 1u
#define LIGHT_TEST_FLOOR 40
#define LIGHT_TEST_TUNNEL_Y 19

#define TEST_BLOCK_AIR 0
#define TEST_BLOCK_STONE 1
#define TEST_BLOCK_EMITTER 3

static int test_attenuation(uint8_t id) {
    switch (id) {
    case TEST_BLOCK_AIR: return 0;
    case TEST_BLOCK_EMITTER: return 0;
    default: return 5;
    }
}

static int test_emission(uint8_t id) {
    return id == TEST_BLOCK_EMITTER ? 14 : 0;
}

static int test_generator(void *context, uint32_t seed, uint32_t version,
                          int chunk_x, int section_y, int chunk_z,
                          uint8_t *blocks, uint8_t *meta) {
    int *calls = (int *)context;
    if (calls) ++*calls;
    (void)seed;
    if (version != LIGHT_TEST_VERSION) return 7;
    memset(meta, 0, WORLD_SECTION_BLOCKS);
    for (int ly = 0; ly < 16; ++ly) {
        const int gy = section_y * 16 + ly;
        for (int lz = 0; lz < 16; ++lz) {
            for (int lx = 0; lx < 16; ++lx) {
                uint8_t value = TEST_BLOCK_AIR;
                if (gy == 0) value = 2;                     /* bedrock */
                else if (gy <= LIGHT_TEST_FLOOR) value = TEST_BLOCK_STONE;
                /* Tunnel along z inside the stone, 3 blocks high. */
                if (gy >= LIGHT_TEST_TUNNEL_Y && gy <= LIGHT_TEST_TUNNEL_Y + 2)
                    value = TEST_BLOCK_AIR;
                blocks[(size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx] = value;
            }
        }
    }
    (void)chunk_x;
    (void)chunk_z;
    return 0;
}

/* Streams until every slot of the window is resident and every pending
   relight has run. `world_stream_step` reports READY only when it found no
   work at all, and the whole-pool count is what proves the window is full:
   window_progress() intentionally answers about work in flight, not about
   slots that have never been assigned a coordinate. */
static int settle(World *world) {
    for (int step = 0; step < 20000; ++step) {
        const WorldStepResult result = world_stream_step(world);
        if (result == WORLD_STEP_ERROR) return 0;
        if (result == WORLD_STEP_READY && world_light_pending(world) == 0 &&
            world_ready_count(world) == WORLD_CACHE_COLUMNS)
            return 1;
    }
    return 0;
}

static int light_at(World *world, int x, int y, int z, uint8_t *out) {
    return world_get_light(world, x, y, z, out) == WORLD_ACCESS_OK;
}

static int sky_of(uint8_t light) {
    return (int)(light & WORLD_LIGHT_SKY_MASK) >> WORLD_LIGHT_SKY_SHIFT;
}

static int block_of(uint8_t light) {
    return (int)(light & WORLD_LIGHT_BLOCK_MASK);
}

int main(void) {
    WorldConfig config;
    memset(&config, 0, sizeof(config));
    config.save_root = "build/tests/light";
    config.seed = 7u;
    config.generator_version = LIGHT_TEST_VERSION;
    config.generate_section = test_generator;
    config.light_attenuation = test_attenuation;
    config.light_emission = test_emission;

    int calls = 0;
    config.generate_context = &calls;
    World *world = NULL;
    CHECK(world_create(&config, &world) == 1);

    /* --- Lighting off: no volume, no answers --------------------------- */
    CHECK(world_lighting_enabled(world) == 0);
    uint8_t value = 0;
    CHECK(!light_at(world, 32, 60, 32, &value));

    /* --- Lighting on --------------------------------------------------- */
    CHECK(world_set_lighting_enabled(world, 1) == 1);
    CHECK(world_lighting_enabled(world) == 1);
    world_request_window(world, 2, 2);
    CHECK(settle(world));

    /* Open sky is full daylight all the way down to the surface, and the
       cavity below a solid roof is dark: that is the cave complaint. */
    CHECK(light_at(world, 32, 120, 32, &value));
    CHECK(sky_of(value) == 15);
    CHECK(light_at(world, 32, LIGHT_TEST_FLOOR, 32, &value));
    CHECK(sky_of(value) == 15);        /* the surface block sees the sky */
    CHECK(light_at(world, 32, LIGHT_TEST_FLOOR - 1, 32, &value));
    CHECK(sky_of(value) < 15);         /* one block under the surface: dimmed */
    CHECK(light_at(world, 32, LIGHT_TEST_FLOOR - 3, 32, &value));
    CHECK(sky_of(value) == 0);         /* three blocks down: dark */
    CHECK(light_at(world, 32, 10, 32, &value));
    CHECK(sky_of(value) == 0);
    CHECK(block_of(value) == 0);       /* and nothing glows down there */

    /* The tunnel: dark until a torch is placed in it. */
    CHECK(light_at(world, 32, LIGHT_TEST_TUNNEL_Y, 32, &value));
    CHECK(sky_of(value) == 0);
    CHECK(block_of(value) == 0);

    CHECK(world_set_block(world, 32, LIGHT_TEST_TUNNEL_Y, 32,
                          TEST_BLOCK_EMITTER) == WORLD_ACCESS_OK);
    CHECK(settle(world));
    CHECK(light_at(world, 32, LIGHT_TEST_TUNNEL_Y, 32, &value));
    CHECK(block_of(value) == 14);
    CHECK(light_at(world, 33, LIGHT_TEST_TUNNEL_Y, 32, &value));
    CHECK(block_of(value) == 13);
    CHECK(light_at(world, 32 + 5, LIGHT_TEST_TUNNEL_Y, 32, &value));
    CHECK(block_of(value) == 9);
    CHECK(light_at(world, 32 + 20, LIGHT_TEST_TUNNEL_Y, 32, &value));
    CHECK(block_of(value) == 0);       /* out of reach, one chunk away */
    /* Light stops at solid rock: the stone above the tunnel stays black. */
    CHECK(light_at(world, 32, LIGHT_TEST_TUNNEL_Y - 1, 32, &value));
    CHECK(block_of(value) == 0);

    /* Taking the torch away must darken the tunnel again, not leave a glow. */
    CHECK(world_set_block(world, 32, LIGHT_TEST_TUNNEL_Y, 32,
                          TEST_BLOCK_AIR) == WORLD_ACCESS_OK);
    CHECK(settle(world));
    CHECK(light_at(world, 33, LIGHT_TEST_TUNNEL_Y, 32, &value));
    CHECK(block_of(value) == 0);

    /* Opening the roof lets daylight into a room that was dark. */
    CHECK(world_set_block(world, 40, LIGHT_TEST_FLOOR, 40,
                          TEST_BLOCK_AIR) == WORLD_ACCESS_OK);
    CHECK(settle(world));
    CHECK(light_at(world, 40, LIGHT_TEST_FLOOR - 1, 40, &value));
    CHECK(sky_of(value) == 15);
    /* The neighbouring column is still roofed, so it only gets the leaked
       remnant of daylight: dimmed, never full. */
    CHECK(light_at(world, 40, LIGHT_TEST_FLOOR - 1, 41, &value));
    CHECK(sky_of(value) < 15);

    /* Sealing a surface cell back up darkens it. */
    CHECK(world_set_block(world, 40, LIGHT_TEST_FLOOR, 40,
                          TEST_BLOCK_STONE) == WORLD_ACCESS_OK);
    CHECK(settle(world));
    CHECK(light_at(world, 40, LIGHT_TEST_FLOOR - 1, 40, &value));
    CHECK(sky_of(value) < 15);   /* roofed again: daylight is back out */
    CHECK(light_at(world, 40, LIGHT_TEST_FLOOR - 3, 40, &value));
    CHECK(sky_of(value) == 0);   /* and three blocks down there is none */

    /* --- Turning lighting off frees the volumes and the answers -------- */
    CHECK(world_set_lighting_enabled(world, 0) == 1);
    CHECK(world_lighting_enabled(world) == 0);
    CHECK(!light_at(world, 32, 120, 32, &value));
    /* Re-enabling rebuilds the same field: sky and torch light agree. */
    CHECK(world_set_lighting_enabled(world, 1) == 1);
    CHECK(settle(world));
    CHECK(light_at(world, 32, 120, 32, &value));
    CHECK(sky_of(value) == 15);
    CHECK(light_at(world, 32, 10, 32, &value));
    CHECK(sky_of(value) == 0);
    CHECK(world_set_block(world, 48, LIGHT_TEST_TUNNEL_Y, 48,
                          TEST_BLOCK_EMITTER) == WORLD_ACCESS_OK);
    CHECK(settle(world));
    CHECK(light_at(world, 48, LIGHT_TEST_TUNNEL_Y, 48, &value));
    CHECK(block_of(value) == 14);
    CHECK(calls > 0);

    world_destroy(world);
    (void)puts("all functional lighting checks passed");
    return 0;
}
