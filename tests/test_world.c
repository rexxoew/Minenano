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

/* Deterministic flat test generator: bedrock at section 0 y==0, stone floor at
   y==1, air elsewhere. Fills exactly one section with global-x metadata. */
static int test_generator(void *context, uint32_t seed, uint32_t version,
                          int chunk_x, int section_y, int chunk_z,
                          uint8_t *blocks, uint8_t *meta) {
    int *calls = (int *)context;
    if (calls) ++*calls;
    (void)seed;
    (void)chunk_z;
    if (version != 1u) return 7;
    for (int i = 0; i < WORLD_SECTION_BLOCKS; ++i) {
        blocks[i] = 0;
        meta[i] = 0;
    }
    if (section_y == 0) {
        const int gx = chunk_x * 16;
        for (int lz = 0; lz < 16; ++lz) {
            for (int lx = 0; lx < 16; ++lx) {
                for (int ly = 0; ly < 16; ++ly) {
                    const size_t i = (size_t)ly * 256 + (size_t)lz * 16 + lx;
                    if (ly == 0) blocks[i] = 9;                    /* bedrock */
                    else if (ly == 1) blocks[i] = 3;               /* stone */
                    if ((gx + lx) % 7 == 0 && ly == 1) meta[i] = 3;
                }
            }
        }
    }
    return 0;
}

/* In-memory storage fixture: read 0 ok / 2 missing / 1 error. Slots cover
   all 4x4 regions with 16x16 chunk entries each. */
typedef struct {
    uint8_t *sections[WORLD_REGIONS_X * WORLD_REGIONS_Z * 256];
    uint8_t *meta[WORLD_REGIONS_X * WORLD_REGIONS_Z * 256];
    int fail_write;
} StoreFixture;

static int fixture_slot(int rx, int rz, int lx, int lz) {
    return ((rz * WORLD_REGIONS_X) + rx) * 256 + (lz & 15) * 16 + (lx & 15);
}

static int fixture_read(void *ctx, int rx, int rz, int lx, int lz, int sy,
                        uint8_t *blocks, uint8_t *meta) {
    StoreFixture *store = (StoreFixture *)ctx;
    const int slot = fixture_slot(rx, rz, lx, lz);
    if (!store->sections[slot]) return 2;
    memcpy(blocks, store->sections[slot] + (size_t)sy * 4096, 4096);
    memcpy(meta, store->meta[slot] + (size_t)sy * 4096, 4096);
    return 0;
}

static int fixture_write(void *ctx, int rx, int rz, int lx, int lz, int sy,
                         const uint8_t *blocks, const uint8_t *meta) {
    StoreFixture *store = (StoreFixture *)ctx;
    if (store->fail_write) return 1;
    const int slot = fixture_slot(rx, rz, lx, lz);
    if (!store->sections[slot]) {
        store->sections[slot] = (uint8_t *)calloc(8 * 4096, 1);
        store->meta[slot] = (uint8_t *)calloc(8 * 4096, 1);
        if (!store->sections[slot] || !store->meta[slot]) return 1;
    }
    memcpy(store->sections[slot] + (size_t)sy * 4096, blocks, 4096);
    memcpy(store->meta[slot] + (size_t)sy * 4096, meta, 4096);
    return 0;
}

static World *make_world(StoreFixture *store, int *calls) {
    WorldConfig config;
    memset(&config, 0, sizeof(config));
    config.save_root = "unused";
    config.seed = 0x51ed2701u;
    config.generator_version = 1;
    config.generate_section = test_generator;
    config.generate_context = calls;
    World *world = NULL;
    if (!world_create(&config, &world)) return NULL;
    if (store) world_attach_storage(world, fixture_read, fixture_write, store);
    return world;
}

static void drain(World *world) {
    for (int i = 0; i < 200000; ++i) {
        const WorldStepResult result = world_stream_step(world);
        if (result == WORLD_STEP_READY || result == WORLD_STEP_ERROR) return;
    }
}

int main(void) {
    /* --- Coordinate mapping ------------------------------------------- */
    {
        int chunk = -1, local = -1;
        CHECK(world_chunk_coords(0, &chunk, &local) && chunk == 0 && local == 0);
        CHECK(world_chunk_coords(15, &chunk, &local) && chunk == 0 && local == 15);
        CHECK(world_chunk_coords(16, &chunk, &local) && chunk == 1 && local == 0);
        CHECK(world_chunk_coords(255, &chunk, &local) && chunk == 15 && local == 15);
        CHECK(world_chunk_coords(256, &chunk, &local) && chunk == 16 && local == 0);
        CHECK(world_chunk_coords(863, &chunk, &local) && chunk == 53 && local == 15);
        CHECK(!world_chunk_coords(-1, &chunk, &local));
        CHECK(!world_chunk_coords(864, &chunk, &local));
        int region = -1;
        CHECK(world_region_coords(0, &region, &local) && region == 0 && local == 0);
        CHECK(world_region_coords(15, &region, &local) && region == 0 && local == 15);
        CHECK(world_region_coords(16, &region, &local) && region == 1 && local == 0);
        CHECK(world_region_coords(53, &region, &local) && region == 3 && local == 5);
        CHECK(!world_region_coords(-1, &region, &local));
        CHECK(!world_region_coords(54, &region, &local));
    }

    /* --- Window fills to exactly 25 ready columns ---------------------- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 27, 27);
        drain(world);
        CHECK(world_window_progress(world) == WORLD_STEP_READY);
        CHECK(world_ready_count(world) == WORLD_CACHE_COLUMNS);
        int ready = 0;
        for (int cz = 25; cz <= 29; ++cz)
            for (int cx = 25; cx <= 29; ++cx)
                ready += world_chunk_is_ready(world, cx, cz);
        CHECK(ready == WORLD_CACHE_COLUMNS);
        uint8_t value = 0;
        CHECK(world_get_block(world, 27 * 16 + 3, 17, 27 * 16 + 3, &value) ==
              WORLD_ACCESS_OK);
        CHECK(value == 0);   /* Section 1 is air in the test generator. */
        CHECK(world_get_block(world, 27 * 16 + 3, 1, 27 * 16 + 3, &value) ==
              WORLD_ACCESS_OK && value == 3);
        CHECK(world_get_block(world, 27 * 16 + 3, 0, 27 * 16 + 3, &value) ==
              WORLD_ACCESS_OK && value == 9);
        CHECK(world_get_block(world, 24 * 16, 17, 27 * 16, &value) ==
              WORLD_ACCESS_UNLOADED);
        CHECK(world_get_block(world, -1, 17, 27 * 16, &value) ==
              WORLD_ACCESS_OUTSIDE);
        CHECK(world_get_block(world, 27 * 16, 128, 27 * 16, &value) ==
              WORLD_ACCESS_OUTSIDE);
        CHECK(world_get_block(world, 27 * 16, 17, 27 * 16, NULL) ==
              WORLD_ACCESS_ERROR);
        world_destroy(world);
    }

    /* --- One section per stream step ----------------------------------- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 0, 0);
        const WorldStepResult first = world_stream_step(world);
        const WorldStepResult second = world_stream_step(world);
        CHECK(first == WORLD_STEP_PENDING && second == WORLD_STEP_PENDING);
        drain(world);
        CHECK(world_window_progress(world) == WORLD_STEP_READY);
        world_destroy(world);
    }

    /* --- One-column shifts keep 20 columns in every direction --------- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 27, 27);
        drain(world);
        CHECK(world_ready_count(world) == WORLD_CACHE_COLUMNS);
        /* East (+x): the documented 20-kept case. */
        world_request_window(world, 28, 27);
        CHECK(world_ready_count(world) == 20);
        CHECK(world_chunk_is_ready(world, 27, 27));
        drain(world);
        /* West (-x): the same overlap must survive — the old ascending-only
           slide order destroyed every kept column here (count went to 0),
           re-streaming the whole window under the walking player. */
        world_request_window(world, 27, 27);
        CHECK(world_ready_count(world) == 20);
        CHECK(world_chunk_is_ready(world, 27, 27));
        CHECK(world_chunk_is_ready(world, 28, 27));
        drain(world);
        /* North (-z) and south (+z) likewise. */
        world_request_window(world, 27, 26);
        CHECK(world_ready_count(world) == 20);
        CHECK(world_chunk_is_ready(world, 27, 27));
        drain(world);
        world_request_window(world, 27, 27);
        CHECK(world_ready_count(world) == 20);
        drain(world);
        /* Diagonal (-x,-z): 4x4 overlap keeps 16. */
        world_request_window(world, 26, 26);
        CHECK(world_ready_count(world) == 16);
        CHECK(world_chunk_is_ready(world, 27, 27));
        drain(world);
        CHECK(world_ready_count(world) == WORLD_CACHE_COLUMNS);
        world_destroy(world);
    }

    /* --- A dirty kept column survives a west shift (no silent edit loss) - */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 27, 27);
        drain(world);
        CHECK(world_set_block(world, 27 * 16 + 2, 17, 27 * 16 + 8, 3) ==
              WORLD_ACCESS_OK);
        CHECK(world_set_meta(world, 27 * 16 + 2, 17, 27 * 16 + 8, 6) ==
              WORLD_ACCESS_OK);
        CHECK(world_dirty_count(world) == 1);
        /* Column (27,27) stays inside the (26,27) window: the shift must
           carry its RAM edits along (they were silently dropped before the
           directional slide fix). */
        world_request_window(world, 26, 27);
        CHECK(world_dirty_count(world) == 1);
        CHECK(world_chunk_is_ready(world, 27, 27));
        drain(world);
        CHECK(world_dirty_count(world) == 0);
        uint8_t value = 0, meta = 0;
        CHECK(world_get_block(world, 27 * 16 + 2, 17, 27 * 16 + 8, &value) ==
              WORLD_ACCESS_OK && value == 3);
        CHECK(world_get_meta(world, 27 * 16 + 2, 17, 27 * 16 + 8, &meta) ==
              WORLD_ACCESS_OK && meta == 6);
        world_destroy(world);
    }

    /* --- Window shift to the far corner clamps inside the world -------- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 0, 0);
        drain(world);
        uint8_t value = 0;
        CHECK(world_get_block(world, 3, 17, 3, &value) == WORLD_ACCESS_OK);
        world_request_window(world, 53, 53);
        drain(world);
        CHECK(world_ready_count(world) == WORLD_CACHE_COLUMNS);
        CHECK(world_chunk_is_ready(world, 53, 53));
        CHECK(world_chunk_is_ready(world, 50, 50));
        CHECK(!world_chunk_is_ready(world, 0, 0));
        CHECK(world_get_block(world, 53 * 16 + 3, 1, 53 * 16 + 3, &value) ==
              WORLD_ACCESS_OK && value == 3);
        world_destroy(world);
    }

    /* --- Edits mark dirty; failed write keeps the column resident ------ */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 2, 2);
        drain(world);
        CHECK(world_set_block(world, 40, 17, 40, 3) == WORLD_ACCESS_OK);
        CHECK(world_set_meta(world, 40, 17, 40, 5) == WORLD_ACCESS_OK);
        CHECK(world_dirty_count(world) == 1);
        store.fail_write = 1;
        int errored = 0;
        for (int i = 0; i < 2000; ++i) {
            if (world_stream_step(world) == WORLD_STEP_ERROR) {
                errored = 1;
                break;
            }
        }
        CHECK(errored);
        CHECK(world_dirty_count(world) == 1);
        CHECK(world_chunk_is_ready(world, 2, 2));
        uint8_t value = 0, meta = 0;
        CHECK(world_get_block(world, 40, 17, 40, &value) == WORLD_ACCESS_OK &&
              value == 3);
        CHECK(world_get_meta(world, 40, 17, 40, &meta) == WORLD_ACCESS_OK &&
              meta == 5);
        store.fail_write = 0;
        (void)world_clear_error(world);
        drain(world);
        CHECK(world_dirty_count(world) == 0);
        CHECK(world_get_meta(world, 40, 17, 40, &meta) == WORLD_ACCESS_OK &&
              meta == 5);   /* data survived the retry */
        world_destroy(world);
    }

    /* --- Dirty column survives an evicting window shift ---------------- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 2, 2);
        drain(world);
        CHECK(world_set_block(world, 40, 17, 40, 3) == WORLD_ACCESS_OK);
        CHECK(world_set_meta(world, 40, 17, 40, 6) == WORLD_ACCESS_OK);
        CHECK(world_dirty_count(world) == 1);
        /* A far window would evict the edited column. The first request is
           deferred until the incremental flush makes the edit durable. */
        world_request_window(world, 40, 40);
        drain(world);
        CHECK(world_dirty_count(world) == 0);
        /* The dirty section reached storage before the slot was recycled. */
        const int edited_slot = fixture_slot(0, 0, 2, 2);
        CHECK(store.sections[edited_slot] != NULL);
        CHECK(store.sections[edited_slot][(size_t)1 * 4096 + 392] == 3);
        CHECK(store.meta[edited_slot][(size_t)1 * 4096 + 392] == 6);
        /* Now that nothing is dirty the same request is honoured. */
        world_request_window(world, 40, 40);
        drain(world);
        CHECK(!world_chunk_is_ready(world, 2, 2));
        /* Coming back reloads the persisted edit instead of regenerating. */
        world_request_window(world, 2, 2);
        drain(world);
        uint8_t value = 0, meta = 0;
        CHECK(world_get_block(world, 40, 17, 40, &value) == WORLD_ACCESS_OK &&
              value == 3);
        CHECK(world_get_meta(world, 40, 17, 40, &meta) == WORLD_ACCESS_OK &&
              meta == 6);
        world_destroy(world);
    }

    /* --- Shift with a dirty column inside the new window is honoured --- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 2, 2);
        drain(world);
        CHECK(world_set_block(world, 40, 17, 40, 3) == WORLD_ACCESS_OK);
        CHECK(world_set_meta(world, 40, 17, 40, 6) == WORLD_ACCESS_OK);
        CHECK(world_dirty_count(world) == 1);
        /* Column (2,2) stays inside the (1,0) window, so the shift must not
           wait for the flush: slot reuse carries the RAM edits along. */
        world_request_window(world, 3, 2);
        int ox = -1, oz = -1;
        world_window_origin(world, &ox, &oz);
        CHECK(ox == 1 && oz == 0);
        CHECK(world_dirty_count(world) == 1);
        CHECK(world_stream_step(world) != WORLD_STEP_ERROR);
        drain(world);
        CHECK(world_dirty_count(world) == 0);
        /* The edit reached storage through the shifted window, intact. */
        const int edited_slot = fixture_slot(0, 0, 2, 2);
        CHECK(store.sections[edited_slot] != NULL);
        CHECK(store.sections[edited_slot][(size_t)1 * 4096 + 392] == 3);
        CHECK(store.meta[edited_slot][(size_t)1 * 4096 + 392] == 6);
        world_destroy(world);
    }

    /* --- A shift mid-flush heals instead of wedging ---------------------- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 2, 2);
        drain(world);
        CHECK(world_set_block(world, 40, 17, 40, 3) == WORLD_ACCESS_OK);
        CHECK(world_dirty_count(world) == 1);
        /* Start the flush (pick + first section) so a column write is in
           flight, then shift: the slot recycles and the partial record is
           orphaned. */
        CHECK(world_stream_step(world) == WORLD_STEP_PENDING);
        CHECK(world_stream_step(world) == WORLD_STEP_PENDING);
        CHECK(world_dirty_count(world) == 1);
        world_request_window(world, 3, 2);
        int ox = -1, oz = -1;
        world_window_origin(world, &ox, &oz);
        CHECK(ox == 1 && oz == 0);
        /* The retry must heal (next begin abandons the orphan) instead of
           erroring: drain to clean with no sticky ERROR. */
        drain(world);
        CHECK(world_dirty_count(world) == 0);
        /* Edit intact in RAM and persisted to storage through the shift. */
        uint8_t value = 0;
        CHECK(world_get_block(world, 40, 17, 40, &value) == WORLD_ACCESS_OK &&
              value == 3);
        const int edited_slot = fixture_slot(0, 0, 2, 2);
        CHECK(store.sections[edited_slot] != NULL);
        CHECK(store.sections[edited_slot][(size_t)1 * 4096 + 392] == 3);
        world_destroy(world);
    }

    /* --- Section loads and flushes precede relights --------------------- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 27, 27);
        drain(world);
        /* Lighting on marks every ready column for relight. */
        CHECK(world_set_lighting_enabled(world, 1) == 1);
        /* One stream step to let the enablement settle, then drain the
           relight queue it created so the window is fully clean. */
        drain(world);
        CHECK(world_light_pending(world) == 0);
        CHECK(world_dirty_count(world) == 0);
        /* Dirty a corner column far from the center: the next step must
           serve the load-bearing flush, not a nearer relight. Re-dirty one
           column first (the drain above flushed nothing, lighting marks
           relight, not dirty) — then dirty the corner for real. */
        CHECK(world_set_block(world, 25 * 16 + 2, 17, 25 * 16 + 2, 3) ==
              WORLD_ACCESS_OK);
        CHECK(world_dirty_count(world) == 1);
        /* Queue relights everywhere again without touching the dirty flag:
           toggling lighting off and on re-marks every ready column. */
        CHECK(world_set_lighting_enabled(world, 0) == 1);
        CHECK(world_set_lighting_enabled(world, 1) == 1);
        CHECK(world_dirty_count(world) == 1);
        const int pending_before = world_light_pending(world);
        CHECK(pending_before == WORLD_CACHE_COLUMNS);
        CHECK(world_stream_step(world) == WORLD_STEP_PENDING);
        /* The flush started (dirty still set, write in flight); no relight
           was consumed first. */
        CHECK(world_dirty_count(world) == 1);
        CHECK(world_light_pending(world) == pending_before);
        world_destroy(world);
    }

    /* --- Read preemption: loads cut in front of an in-flight flush ---- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 27, 27);
        drain(world);
        CHECK(world_set_block(world, 27 * 16 + 2, 17, 27 * 16 + 2, 3) ==
              WORLD_ACCESS_OK);
        CHECK(world_dirty_count(world) == 1);
        /* Start the flush, then shift east: new loads arrive while the
           write is in flight. The phased scheduler abandons the partial
           write for the loads and retries it afterwards. */
        CHECK(world_stream_step(world) == WORLD_STEP_PENDING);
        CHECK(world_stream_step(world) == WORLD_STEP_PENDING);
        world_request_window(world, 29, 27);
        int ox = -1, oz = -1;
        world_window_origin(world, &ox, &oz);
        CHECK(ox == 27 && oz == 25);
        /* Liveness: finite loads, then the flush still completes — no
           ping-pong livelock, no sticky error, no lost edit. */
        for (int i = 0; i < 200000; ++i) {
            const WorldStepResult r = world_stream_step(world);
            if (r == WORLD_STEP_ERROR) break;
            if (r == WORLD_STEP_READY && world_dirty_count(world) == 0)
                break;
        }
        CHECK(world_dirty_count(world) == 0);
        CHECK(world_ready_count(world) == WORLD_CACHE_COLUMNS);
        uint8_t value = 0;
        CHECK(world_get_block(world, 27 * 16 + 2, 17, 27 * 16 + 2, &value) ==
                  WORLD_ACCESS_OK &&
              value == 3);
        world_destroy(world);
    }

    /* --- Occupancy flags drive the raycaster's empty-section skip ------- */
    {
        StoreFixture store;
        memset(&store, 0, sizeof(store));
        int calls = 0;
        World *world = make_world(&store, &calls);
        CHECK(world != NULL);
        world_request_window(world, 27, 27);
        drain(world);
        WorldColumnView view;
        CHECK(world_resolve_column(world, 27, 27, &view) == WORLD_ACCESS_OK);
        CHECK(view.section_empty != NULL);
        /* The flat test generator fills section 0 only, so 1..7 are pure air
           and must be flagged skippable. */
        CHECK(view.section_empty[0] == 0);
        for (int sy = 1; sy < WORLD_SECTIONS_PER_COLUMN; ++sy)
            CHECK(view.section_empty[sy] == 1);
        /* Writing a block into an air section must clear its flag at once: a
           stale 1 would let the raycaster jump over a real block. */
        CHECK(world_set_block(world, 27 * 16 + 2, 40, 27 * 16 + 2, 3) ==
              WORLD_ACCESS_OK);
        CHECK(world_resolve_column(world, 27, 27, &view) == WORLD_ACCESS_OK);
        CHECK(view.section_empty[2] == 0);   /* y=40 lives in section 2 */
        CHECK(view.section_empty[3] == 1);   /* neighbours are untouched */
        world_destroy(world);
    }

    (void)puts("all world coordinate, cache and streaming checks passed");
    return 0;
}
