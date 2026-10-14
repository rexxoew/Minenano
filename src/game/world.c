#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The World owns a fixed pool of 25 chunk columns (5x5 window) plus a scratch
   buffer for section transfers. Chunks are generated, loaded or written one
   16^3 section per world_stream_step call; nothing here sleeps or touches a
   thread. Persisted state lives in region files handled by the save layer
   through a small file-op callback so world.c stays storage-agnostic. */

struct World {
    WorldConfig config;
    WorldChunkColumn columns[WORLD_CACHE_COLUMNS];
    int window_x;   /* Chunk coordinate of window origin (top-left). */
    int window_z;
    int want_x;     /* Requested center chunk. */
    int want_z;
    int window_valid;       /* Requested window == current window. */
    /* In-flight column work: index into columns, next section to move. */
    int active_column;      /* -1 when idle. */
    int active_section;     /* 0..7 next section for the active column. */
    int active_mode;        /* 0 load/generate, 1 write. */
    uint8_t scratch_blocks[WORLD_SECTION_BLOCKS];
    uint8_t scratch_meta[WORLD_SECTION_BLOCKS];
    /* Last recorded definitive-failure cause (WorldStreamError): a latch for
       HUD/tests, not a halt. Streaming continues around failed columns (each
       parked per-column), and ERROR is returned only on the step where a
       section just failed — never as a standing state. */
    int error;
    /* Telemetry counters (see world_telemetry): unconditional integers, no
       clock, no allocation. t_steps is also the epoch for req_step stamps. */
    uint32_t t_steps;
    uint32_t t_assigns;
    uint32_t t_sections;
    uint32_t t_publishes;
    uint32_t t_flush_sections;
    uint32_t t_relights;
    uint32_t t_err_events[4];
    uint32_t t_req_ready_total;
    uint32_t t_req_ready_worst;
    int32_t t_req_ready_worst_cx;
    int32_t t_req_ready_worst_cz;
    /* Storage hooks (implemented by save.c region layer). */
    int (*section_read)(void *ctx, int rx, int rz, int lx, int lz, int sy,
                        uint8_t *blocks, uint8_t *meta);
    int (*section_write)(void *ctx, int rx, int rz, int lx, int lz, int sy,
                         const uint8_t *blocks, const uint8_t *meta);
    void *storage_ctx;
    uint32_t stats_generated;
    uint32_t stats_loaded;
    uint32_t stats_written;
    /* Functional lighting: off by default, turned on by the settings file.
       `light_queue` is the BFS ring used by one column relight at a time (one
       cell index per block, 16 bits is enough for 32768 cells). */
    int lighting;
    uint16_t *light_queue;
};

/* ------------------------------------------------------------------------- */
/* Coordinate math                                                           */
/* ------------------------------------------------------------------------- */

int world_chunk_coords(int block, int *chunk, int *local) {
    if (!chunk || !local) return 0;
    if (block < 0 || block >= WORLD_WIDTH) return 0;
    *local = block & (WORLD_CHUNK_SIZE - 1);
    *chunk = block >> 4;
    return 1;
}

int world_region_coords(int chunk, int *region, int *local) {
    if (!region || !local) return 0;
    if (chunk < 0 || chunk >= WORLD_CHUNKS_X) return 0;
    *local = chunk & (WORLD_REGION_SIZE - 1);
    *region = chunk >> 4;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Window slot mapping (O(1))                                                */
/* ------------------------------------------------------------------------- */

static void window_origin(int center_x, int center_z, int *ox, int *oz) {
    int wx = center_x - (WORLD_CACHE_SIDE / 2);
    int wz = center_z - (WORLD_CACHE_SIDE / 2);
    if (wx < 0) wx = 0;
    if (wz < 0) wz = 0;
    if (wx > WORLD_CHUNKS_X - WORLD_CACHE_SIDE)
        wx = WORLD_CHUNKS_X - WORLD_CACHE_SIDE;
    if (wz > WORLD_CHUNKS_Z - WORLD_CACHE_SIDE)
        wz = WORLD_CHUNKS_Z - WORLD_CACHE_SIDE;
    *ox = wx;
    *oz = wz;
}

static int slot_for(const World *world, int chunk_x, int chunk_z) {
    const int dx = chunk_x - world->window_x;
    const int dz = chunk_z - world->window_z;
    if (dx < 0 || dx >= WORLD_CACHE_SIDE || dz < 0 ||
        dz >= WORLD_CACHE_SIDE)
        return -1;
    return dz * WORLD_CACHE_SIDE + dx;
}

static const WorldChunkColumn *column_for_const(const World *world,
                                                 int chunk_x, int chunk_z) {
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return NULL;
    const WorldChunkColumn *column = &world->columns[slot];
    if (column->state == WORLD_CHUNK_EMPTY) return NULL;
    if (column->chunk_x != chunk_x || column->chunk_z != chunk_z) return NULL;
    return column;
}

static WorldChunkColumn *column_for(World *world, int chunk_x, int chunk_z) {
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return NULL;
    WorldChunkColumn *column = &world->columns[slot];
    if (column->state == WORLD_CHUNK_EMPTY) return NULL;
    if (column->chunk_x != chunk_x || column->chunk_z != chunk_z) return NULL;
    return column;
}

/* ------------------------------------------------------------------------- */
/* Lifetime                                                                  */
/* ------------------------------------------------------------------------- */

int world_create(const WorldConfig *config, World **out) {
    if (!config || !out || !config->generate_section || !config->save_root ||
        !config->save_root[0])
        return 0;
    World *world = (World *)calloc(1, sizeof(World));
    if (!world) return 0;
    world->config = *config;
    world->active_column = -1;
    world->active_section = 0;
    world->active_mode = 0;
    world->error = 0;
    world->window_x = -1;
    world->window_z = -1;
    const size_t column_bytes =
        (size_t)WORLD_SECTIONS_PER_COLUMN * WORLD_SECTION_BLOCKS;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        world->columns[i].blocks = (uint8_t *)malloc(column_bytes);
        world->columns[i].meta = (uint8_t *)malloc(column_bytes);
        if (!world->columns[i].blocks || !world->columns[i].meta) {
            world_destroy(world);
            return 0;
        }
    }
    *out = world;
    return 1;
}

void world_destroy(World *world) {
    if (!world) return;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        free(world->columns[i].blocks);
        free(world->columns[i].meta);
        free(world->columns[i].light);
    }
    free(world->light_queue);
    free(world);
}

void world_set_seed(World *world, uint32_t seed) {
    if (!world) return;
    world->config.seed = seed;
    world->window_x = -1;
    world->window_z = -1;
    world->window_valid = 0;
    world->active_column = -1;
    world->error = 0;
    /* New generation epoch: telemetry restarts with the columns it measures. */
    world->t_steps = 0;
    world->t_assigns = 0;
    world->t_sections = 0;
    world->t_publishes = 0;
    world->t_flush_sections = 0;
    world->t_relights = 0;
    memset(world->t_err_events, 0, sizeof(world->t_err_events));
    world->t_req_ready_total = 0;
    world->t_req_ready_worst = 0;
    world->t_req_ready_worst_cx = 0;
    world->t_req_ready_worst_cz = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        world->columns[i].state = WORLD_CHUNK_EMPTY;
        world->columns[i].dirty = 0;
        world->columns[i].sections_ready = 0;
        world->columns[i].stream_stage = 0;
        world->columns[i].failed = 0;
        world->columns[i].fail_attempts = 0;
        world->columns[i].req_step = 0;
        world->columns[i].chunk_x = -1;
        world->columns[i].chunk_z = -1;
        world->columns[i].light_dirty = 0;
        memset(world->columns[i].section_empty, 0,
               sizeof(world->columns[i].section_empty));
        memset(world->columns[i].section_min, 0,
               sizeof(world->columns[i].section_min));
        memset(world->columns[i].section_max, 15,
               sizeof(world->columns[i].section_max));
        /* Column-range init: fully occupied [0,127] = no skip, safe. */
        memset(world->columns[i].col_min, 0,
               sizeof(world->columns[i].col_min));
        memset(world->columns[i].col_max, 127,
               sizeof(world->columns[i].col_max));
    }
}

/* Retarget the world at a dimension crossing: swap the generation
   identity (seed, version, section callback, biome classifier) and discard
   every resident column exactly like world_set_seed does. The caller flushes
   dirty columns first (game_save on travel): anything still only in RAM is
   dropped with its dimension, which is why travel always saves first. */
void world_retarget(World *world, uint32_t seed, uint32_t version,
                    WorldGenerateSectionFn generate, void *generate_context,
                    WorldBiomeFn biome_at) {
    if (!world) return;
    world->config.seed = seed;
    world->config.generator_version = version;
    if (generate) {
        world->config.generate_section = generate;
        world->config.generate_context = generate_context;
    }
    world->config.biome_at = biome_at;
    world->window_x = -1;
    world->window_z = -1;
    world->window_valid = 0;
    world->active_column = -1;
    world->error = 0;
    /* New generation epoch: telemetry restarts with the columns it measures. */
    world->t_steps = 0;
    world->t_assigns = 0;
    world->t_sections = 0;
    world->t_publishes = 0;
    world->t_flush_sections = 0;
    world->t_relights = 0;
    memset(world->t_err_events, 0, sizeof(world->t_err_events));
    world->t_req_ready_total = 0;
    world->t_req_ready_worst = 0;
    world->t_req_ready_worst_cx = 0;
    world->t_req_ready_worst_cz = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        world->columns[i].state = WORLD_CHUNK_EMPTY;
        world->columns[i].dirty = 0;
        world->columns[i].sections_ready = 0;
        world->columns[i].stream_stage = 0;
        world->columns[i].failed = 0;
        world->columns[i].fail_attempts = 0;
        world->columns[i].req_step = 0;
        world->columns[i].chunk_x = -1;
        world->columns[i].chunk_z = -1;
        world->columns[i].light_dirty = 0;
        memset(world->columns[i].section_empty, 0,
               sizeof(world->columns[i].section_empty));
        memset(world->columns[i].section_min, 0,
               sizeof(world->columns[i].section_min));
        memset(world->columns[i].section_max, 15,
               sizeof(world->columns[i].section_max));
        /* Column-range init: fully occupied [0,127] = no skip, safe. */
        memset(world->columns[i].col_min, 0,
               sizeof(world->columns[i].col_min));
        memset(world->columns[i].col_max, 127,
               sizeof(world->columns[i].col_max));
    }
}

/* Storage hooks (wired by save.c). */
void world_attach_storage(World *world,
                          int (*read_fn)(void *, int, int, int, int, int,
                                         uint8_t *, uint8_t *),
                          int (*write_fn)(void *, int, int, int, int, int,
                                          const uint8_t *, const uint8_t *),
                          void *ctx) {
    if (!world) return;
    world->section_read = read_fn;
    world->section_write = write_fn;
    world->storage_ctx = ctx;
}

/* ------------------------------------------------------------------------- */
/* Streaming queue                                                           */
/* ------------------------------------------------------------------------- */

/* Homes one positional slot during a window slide: the kept column holding
   the slot's wanted coordinates swaps in, or a genuinely new coordinate
   resets the slot to EMPTY (restarting failed/attempts/telemetry with it).
   Must only run when every new coordinate sorts after every kept one in the
   pass order (see slide_pass): otherwise the reset lands on a kept column
   that a later target still needs. */
static void slide_assign_slot(World *world, int ox, int oz, int target) {
    const int want_x = ox + (target % WORLD_CACHE_SIDE);
    const int want_z = oz + (target / WORLD_CACHE_SIDE);
    int found = -1;
    for (int s = 0; s < WORLD_CACHE_COLUMNS; ++s) {
        if (world->columns[s].state != WORLD_CHUNK_EMPTY &&
            world->columns[s].chunk_x == want_x &&
            world->columns[s].chunk_z == want_z) {
            found = s;
            break;
        }
    }
    if (found >= 0) {
        if (found != target) {
            WorldChunkColumn tmp = world->columns[target];
            world->columns[target] = world->columns[found];
            world->columns[found] = tmp;
        }
        return;
    }
    WorldChunkColumn *column = &world->columns[target];
    column->state = WORLD_CHUNK_EMPTY;
    column->dirty = 0;
    column->sections_ready = 0;
    column->stream_stage = 0;
    /* A recycled slot restarts clean: evict-and-return is the walk-away
       recovery path for parked columns. */
    column->failed = 0;
    column->fail_attempts = 0;
    column->req_step = 0;
    column->chunk_x = -1;
    column->chunk_z = -1;
    column->light_dirty = 0;
    memset(column->section_empty, 0, sizeof(column->section_empty));
    memset(column->section_min, 0, sizeof(column->section_min));
    memset(column->section_max, 15, sizeof(column->section_max));
    memset(column->col_min, 0, sizeof(column->col_min));
    memset(column->col_max, 127, sizeof(column->col_max));
}

/* Sweep leftovers: a slot whose content does not match its positional
   coordinates would read as unloaded yet never be refilled (READY looks
   done to the picker). Reset every such slot to EMPTY. Safety net only —
   a correct slide leaves nothing for it. */
static void slide_sweep(World *world, int ox, int oz) {
    for (int dz = 0; dz < WORLD_CACHE_SIDE; ++dz) {
        for (int dx = 0; dx < WORLD_CACHE_SIDE; ++dx) {
            const int slot = dz * WORLD_CACHE_SIDE + dx;
            WorldChunkColumn *column = &world->columns[slot];
            if (column->state != WORLD_CHUNK_EMPTY &&
                (column->chunk_x != ox + dx ||
                 column->chunk_z != oz + dz)) {
                column->state = WORLD_CHUNK_EMPTY;
                column->dirty = 0;
                column->sections_ready = 0;
                column->stream_stage = 0;
                column->failed = 0;
                column->fail_attempts = 0;
                column->req_step = 0;
                column->chunk_x = -1;
                column->chunk_z = -1;
                column->light_dirty = 0;
                memset(column->section_empty, 0,
                       sizeof(column->section_empty));
                memset(column->section_min, 0,
                       sizeof(column->section_min));
                memset(column->section_max, 15,
                       sizeof(column->section_max));
                memset(column->col_min, 0, sizeof(column->col_min));
                memset(column->col_max, 127, sizeof(column->col_max));
            }
        }
    }
}

/* One single-axis slide to (ox, oz): re-homes kept columns, resets only
   uncovered coordinates, then sweeps. `ascending` must match the direction
   the origin moved: when it increases, kept columns sort below their new
   slots and displaced stale content lands on still-unprocessed high slots,
   where the new-coordinate resets harmlessly consume it; when it
   decreases the mirror holds. Processing the wrong order destroys kept
   columns — including dirty ones — on the decreasing side (a full-window
   re-stream plus silent edit loss, caught by traverse_bench's frame-0
   hold and the west-shift regression tests). Diagonal shifts run as two
   single-axis passes from world_request_window. */
static void slide_pass(World *world, int ox, int oz, int ascending) {
    if (ascending) {
        for (int target = 0; target < WORLD_CACHE_COLUMNS; ++target)
            slide_assign_slot(world, ox, oz, target);
    } else {
        for (int target = WORLD_CACHE_COLUMNS - 1; target >= 0; --target)
            slide_assign_slot(world, ox, oz, target);
    }
    world->window_x = ox;
    world->window_z = oz;
    slide_sweep(world, ox, oz);
}

void world_request_window(World *world, int center_chunk_x,
                          int center_chunk_z) {
    if (!world) return;
    if (center_chunk_x < 0) center_chunk_x = 0;
    if (center_chunk_z < 0) center_chunk_z = 0;
    if (center_chunk_x >= WORLD_CHUNKS_X) center_chunk_x = WORLD_CHUNKS_X - 1;
    if (center_chunk_z >= WORLD_CHUNKS_Z) center_chunk_z = WORLD_CHUNKS_Z - 1;
    world->want_x = center_chunk_x;
    world->want_z = center_chunk_z;
    int ox, oz;
    window_origin(center_chunk_x, center_chunk_z, &ox, &oz);
    if (ox == world->window_x && oz == world->window_z) {
        world->window_valid = 1;
        return;
    }
    /* In-flight work restarts on a shift (at most one section lost): loads
       resume via sections_ready, and an aborted column write self-heals
       because the next begin abandons the orphaned partial record (the data
       still lives in RAM, so the retry regenerates it). Only a dirty column
       that would actually LEAVE the window blocks, below. */
    /* A shift recycles every slot, so it must not evict a column whose edits
       are still only in RAM: that would silently drop the player's changes.
       But blocking on ANY dirty column freezes exploration after every edit,
       even when the dirty columns stay inside the new window (slot reuse
       carries their RAM data along untouched). So block only when a dirty
       column would actually leave the window: anything staying inside shifts
       with its edits intact, and only a truly evicted edit waits for the
       incremental flush. The caller retries on a later frame once the dirty
       count reaches zero (test_world.c's eviction test covers the blocked
       path: its dirty column sits outside the requested window). */
    if (world->window_x >= 0) {
        for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
            const WorldChunkColumn *column = &world->columns[i];
            if (!column->dirty) continue;
            if (column->state == WORLD_CHUNK_EMPTY) continue;
            if (column->chunk_x < ox || column->chunk_x >= ox + WORLD_CACHE_SIDE ||
                column->chunk_z < oz || column->chunk_z >= oz + WORLD_CACHE_SIDE)
                return;
        }
    }
    world->window_valid = 1;
    /* Sliding window: slots are positional (slot_for maps chunk minus
       origin), so kept columns move to their new positional slot and only
       uncovered coordinates go stale. A one-column shift re-streams 5
       columns instead of 25 (40 sections instead of 200) with identical
       memory — in every direction (see slide_pass). In-flight work restarts
       (at most one section lost). */
    world->active_column = -1;
    if (ox != world->window_x && oz != world->window_z) {
        /* Diagonal shift: run it as two single-axis slides (x, then z) so
           each pass moves the origin in one direction only. */
        slide_pass(world, ox, world->window_z, ox > world->window_x);
        slide_pass(world, ox, oz, oz > world->window_z);
    } else if (ox != world->window_x) {
        slide_pass(world, ox, oz, ox > world->window_x);
    } else {
        slide_pass(world, ox, oz, oz > world->window_z);
    }
    /* A shift that leaves no parked column behind also retires the cause
       latch: evict-and-return is the walk-away recovery path, and a stale
       cause would keep reporting failure for a window that has none. */
    if (world_failed_count(world) == 0)
        world->error = 0;
}

/* Picks the nearest not-ready column in the window, biased toward the center.
   Load-bearing work goes first: phase 0 serves section loads and dirty
   flushes (without which the player walks into unloadeds or loses edits);
   relights wait for phase 1, when nothing load-bearing remains. A relight is
   visual-only — lighting converges a few frames later with no gameplay
   effect — while with lighting on every fresh column costs 2 relights plus
   a cascade onto 4 neighbours, enough to eat the whole streaming budget the
   loads need while exploring. Starvation is impossible: loads and flushes
   are finite, so phase 1 always drains. */
/* I/O scheduler v1 (docs/SD_IO_SCHEDULER): the phases below are READ (0) >
   WRITE (1) > RELIGHT (2), so an urgent column load never queues behind a
   flush or a relight, and no fsync (which rides inside the write commit)
   precedes a read the player is waiting on. `scheduler_phased` selects
   this; 0 restores the legacy single-phase nearest-needy order for A/B
   (harness only — the game never calls the setter). */
static int scheduler_phased = 1;

void world_set_scheduler_phased(int enabled) {
    scheduler_phased = enabled != 0;
}

static int column_phase(const WorldChunkColumn *column) {
    if (column->failed) return -1;   /* parked: skipped until clear/recycle */
    if (column->state == WORLD_CHUNK_READY && !column->dirty &&
        column->light_dirty == 0)
        return -1;   /* nothing to do */
    if (column->state == WORLD_CHUNK_LOADING && column->sections_ready >=
        WORLD_SECTIONS_PER_COLUMN)
        return -1;   /* completing through the in-flight path */
    if (column->state == WORLD_CHUNK_READY)
        return column->dirty ? 1 : 2;
    return 0;   /* EMPTY (assign) or LOADING: read work */
}

static int pick_phased(World *world) {
    int best = -1;
    int best_key[2] = {1 << 30, 1 << 30};
    const int cx = world->want_x, cz = world->want_z;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        const WorldChunkColumn *column = &world->columns[i];
        const int phase = column_phase(column);
        if (phase < 0) continue;
        const int distance = (column->chunk_x - cx) * (column->chunk_x - cx) +
                             (column->chunk_z - cz) * (column->chunk_z - cz);
        if (phase < best_key[0] ||
            (phase == best_key[0] && distance < best_key[1])) {
            best_key[0] = phase;
            best_key[1] = distance;
            best = i;
        }
    }
    return best;
}

static int pick_next_column(World *world) {
    if (scheduler_phased) return pick_phased(world);
    int best = -1;
    int best_distance = 1 << 30;
    const int cx = world->want_x, cz = world->want_z;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        WorldChunkColumn *column = &world->columns[i];
        if (column->failed) continue;
        if (column->state == WORLD_CHUNK_READY && !column->dirty &&
            column->light_dirty == 0) continue;
        if (column->state == WORLD_CHUNK_LOADING && column->sections_ready >=
            WORLD_SECTIONS_PER_COLUMN) continue;
        const int distance = (column->chunk_x - cx) * (column->chunk_x - cx) +
                             (column->chunk_z - cz) * (column->chunk_z - cz);
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

/* A pending READ for the preemption check: a column the loader still owes
   sections, under the same skips the picker applies. */
static int has_pending_load(const World *world) {
    if (!world->window_valid) return 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        const WorldChunkColumn *column = &world->columns[i];
        if (column->failed) continue;
        if (column->state == WORLD_CHUNK_LOADING &&
            column->sections_ready < WORLD_SECTIONS_PER_COLUMN)
            return 1;
        if (column->state == WORLD_CHUNK_EMPTY && column->chunk_x >= 0)
            return 1;
    }
    return 0;
}

/* Rebuilds a column's derived biome mask from the configured classifier.
   Deterministic in (seed, version, global coordinates), so it never needs to
   be stored in a region record. */
static void derive_biome(World *world, WorldChunkColumn *column) {
    if (!world->config.biome_at) {
        memset(column->biome, 0, sizeof column->biome);
        return;
    }
    for (int lz = 0; lz < WORLD_CHUNK_SIZE; ++lz) {
        for (int lx = 0; lx < WORLD_CHUNK_SIZE; ++lx) {
            column->biome[lz * WORLD_CHUNK_SIZE + lx] =
                world->config.biome_at(world->config.seed,
                                       world->config.generator_version,
                                       column->chunk_x * WORLD_CHUNK_SIZE + lx,
                                       column->chunk_z * WORLD_CHUNK_SIZE + lz);
        }
    }
}

/* Derives the occupancy flag plus the vertical bounds for one freshly
   loaded/generated section. Scans the 4096 bytes once per section load (not
   per frame), so the cost is negligible. A section that is entirely air can
   then be jumped over by the raycaster in a single step instead of up to 48
   cell steps; a non-empty section records its lowest/highest non-air local Y
   so the vertical skip can jump the proven-empty band above max / below min.
   Empty sections get min=0/max=15 ("fully occupied"): a forgotten empty-check
   then costs speed, never correctness. */
static void update_section_empty(WorldChunkColumn *column, int section_y) {
    const uint8_t *const blocks =
        column->blocks + (size_t)section_y * WORLD_SECTION_BLOCKS;
    uint8_t empty = 1;
    uint8_t lo = 15, hi = 0;
    for (int i = 0; i < WORLD_SECTION_BLOCKS; ++i) {
        if (blocks[i] != WORLD_BLOCK_AIR) {
            /* Local Y inside the section: index = ly*256 + lz*16 + lx. */
            const uint8_t ly = (uint8_t)((i >> 8) & 15);
            if (empty) {
                lo = hi = ly;
            } else {
                if (ly < lo) lo = ly;
                if (ly > hi) hi = ly;
            }
            empty = 0;
        }
    }
    column->section_empty[section_y] = empty;
    if (empty) {
        column->section_min[section_y] = 0;
        column->section_max[section_y] = 15;
    } else {
        column->section_min[section_y] = lo;
        column->section_max[section_y] = hi;
    }
}

/* Derives the per-(x,z) column-range certificate by full scan (32 KiB).
   Runs once when the column becomes READY (not per frame, not per section),
   so the cost is negligible next to generation/load. Empty slices get
   min=255/max=0 (min>max = everything certified empty); occupied slices get
   the exact [min_y,max_y]. Any non-air id counts as occupied (water, leaves,
   plants, trees, structures), same rule as update_section_empty. */
static void derive_column_range(WorldChunkColumn *column) {
    for (int i = 0; i < 256; ++i) {
        column->col_min[i] = 255;
        column->col_max[i] = 0;
    }
    for (int y = 0; y < WORLD_HEIGHT; ++y) {
        const size_t base = (size_t)(y >> 4) * WORLD_SECTION_BLOCKS +
                            (size_t)(y & 15) * 256u;
        for (int lz = 0; lz < WORLD_CHUNK_SIZE; ++lz) {
            for (int lx = 0; lx < WORLD_CHUNK_SIZE; ++lx) {
                const uint8_t id =
                    column->blocks[base + (size_t)lz * 16u + (size_t)lx];
                if (id != WORLD_BLOCK_AIR) {
                    const int idx = lz * WORLD_CHUNK_SIZE + lx;
                    if (column->col_min[idx] > column->col_max[idx]) {
                        column->col_min[idx] = (uint8_t)y;
                        column->col_max[idx] = (uint8_t)y;
                    } else {
                        if ((uint8_t)y < column->col_min[idx])
                            column->col_min[idx] = (uint8_t)y;
                        if ((uint8_t)y > column->col_max[idx])
                            column->col_max[idx] = (uint8_t)y;
                    }
                }
            }
        }
    }
}

/* Parks a column as definitively failed: partial sections stay in RAM (reads
   keep returning UNLOADED, resident edits stay dirty and unsaved), the cause
   latches for HUD/tests, and in-flight work is dropped so the picker moves
   on to healthy columns. No new allocation, no spin: a parked column is
   skipped until world_clear_error or a slot recycle. */
static void park_column_failed(World *world, WorldChunkColumn *column,
                               WorldStreamError cause) {
    column->failed = 1;
    if ((int)cause >= 0 && (int)cause < 4)
        ++world->t_err_events[(int)cause];
    world->error = (int)cause;
    world->active_column = -1;
}

static int generate_one_section(World *world, WorldChunkColumn *column,
                                 int section_y) {
    uint8_t *blocks = column->blocks + (size_t)section_y * WORLD_SECTION_BLOCKS;
    uint8_t *meta = column->meta + (size_t)section_y * WORLD_SECTION_BLOCKS;
    if (world->config.generate_section(world->config.generate_context,
                                       world->config.seed,
                                       world->config.generator_version,
                                       column->chunk_x, section_y,
                                       column->chunk_z, blocks, meta) != 0) {
        /* Deterministic per (seed, version, coords): retrying identical
           inputs cannot heal, so this parks at once instead of burning the
           bounded storage retries. Corrupt-or-I/O is still an error, never
           air: the column simply never publishes. */
        park_column_failed(world, column, WORLD_STREAM_GENERATE_FAILED);
        return 0;
    }
    ++world->stats_generated;
    return 1;
}

static int load_one_section(World *world, WorldChunkColumn *column,
                            int section_y) {
    uint8_t *blocks = column->blocks + (size_t)section_y * WORLD_SECTION_BLOCKS;
    uint8_t *meta = column->meta + (size_t)section_y * WORLD_SECTION_BLOCKS;
    if (!world->section_read)
        return generate_one_section(world, column, section_y);
    const int rx = column->chunk_x >> 4;
    const int rz = column->chunk_z >> 4;
    const int lx = column->chunk_x & 15;
    const int lz = column->chunk_z & 15;
    /* Try the region store first; a missing record falls back to generation. */
    const int status = world->section_read(world->storage_ctx, rx, rz, lx, lz,
                                           section_y, blocks, meta);
    if (status == 0) {
        ++world->stats_loaded;
        return 1;
    }
    if (status == 2)
        return generate_one_section(world, column, section_y);
    /* Corrupt or I/O failure is an error, not air — but possibly a transient
       SD fault, so bounded retries precede parking (same scratch buffers, no
       new allocation). Attempts that may still heal report PENDING, not
       ERROR: ERROR is reserved for the step where a column parks as
       definitively failed, which is what the HUD toast and the drains key
       on. */
    /* Still retryable: report failure and let the advance path drop the
       in-flight slot (PENDING, re-picked later). Past the cap the column is
       parked above and the same 0 reports the definitive ERROR there. */
    if (++column->fail_attempts > WORLD_FAIL_ATTEMPTS)
        park_column_failed(world, column, WORLD_STREAM_STORAGE_READ_FAILED);
    return 0;
}

static int write_one_section(World *world, WorldChunkColumn *column,
                             int section_y) {
    if (!world->section_write) return 1;   /* No storage: keep in RAM only. */
    const uint8_t *blocks =
        column->blocks + (size_t)section_y * WORLD_SECTION_BLOCKS;
    const uint8_t *meta =
        column->meta + (size_t)section_y * WORLD_SECTION_BLOCKS;
    const int rx = column->chunk_x >> 4;
    const int rz = column->chunk_z >> 4;
    const int lx = column->chunk_x & 15;
    const int lz = column->chunk_z & 15;
    if (world->section_write(world->storage_ctx, rx, rz, lx, lz, section_y,
                              blocks, meta) != 0) {
        /* Same bounded-retry rule as reads: transient faults heal, past the
           cap the column parks (dirty kept, nothing discarded). */
        if (++column->fail_attempts > WORLD_FAIL_ATTEMPTS)
            park_column_failed(world, column,
                               WORLD_STREAM_STORAGE_WRITE_FAILED);
        return 0;
    }
    ++world->stats_written;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Functional lighting                                                       */
/* ------------------------------------------------------------------------- */

#define WORLD_LIGHT_CELLS (WORLD_SECTIONS_PER_COLUMN * WORLD_SECTION_BLOCKS)

/* How much light one block eats while passing through it, asked of the block
   registry through the config callback (world.c knows no block ids). The
   fallback treats only air as transparent and everything else as solid. */
static int light_attenuation(const World *world, uint8_t id) {
    if (world->config.light_attenuation)
        return world->config.light_attenuation(id);
    return id == WORLD_BLOCK_AIR ? 0 : 5;
}

/* Emissive blocks. 15 is daylight, 14 a torch, matching the classic scale. */
static int light_emission(const World *world, uint8_t id) {
    if (world->config.light_emission)
        return world->config.light_emission(id);
    return 0;
}

/* Cheap fingerprint of a light volume, used to decide whether a relight pass
   changed anything at all. Without it the neighbour cascade could ping-pong
   forever: relight A, mark B, relight B, mark A, ... */
static uint32_t light_fingerprint(const uint8_t *light) {
    uint32_t sum = 0;
    for (int i = 0; i < WORLD_LIGHT_CELLS; ++i) sum += light[i];
    return sum;
}

/* Marks the four side neighbours for one extra pass. Called only when a
   relight actually changed this column, which is what makes the cascade
   terminate at the fixpoint instead of looping. */
static void mark_light_neighbours(World *world, const WorldChunkColumn *column) {
    static const int DX[4] = {1, -1, 0, 0};
    static const int DZ[4] = {0, 0, 1, -1};
    for (int d = 0; d < 4; ++d) {
        const int cx = column->chunk_x + DX[d];
        const int cz = column->chunk_z + DZ[d];
        const int index = slot_for(world, cx, cz);
        if (index < 0) continue;
        WorldChunkColumn *neighbour = &world->columns[index];
        if (neighbour->state != WORLD_CHUNK_READY) continue;
        if (neighbour->chunk_x != cx || neighbour->chunk_z != cz) continue;
        if (neighbour->light_dirty < 255) ++neighbour->light_dirty;
    }
}

static void light_queue_push(uint16_t *queue, size_t *tail, size_t capacity,
                             uint16_t index) {
    const size_t next = (*tail + 1) % capacity;
    if (next == 0 && *tail == capacity - 1) return;   /* full: drop */
    queue[*tail] = index;
    *tail = next;
}

/* Vertical skylight: one accumulator per column, which is what a raycaster
   needs (a face is lit by the air cell in front of it) and what keeps the
   pass linear instead of a 3D flood fill. */
static void light_sky_pass(const World *world, WorldChunkColumn *column) {
    for (int lz = 0; lz < WORLD_CHUNK_SIZE; ++lz) {
        for (int lx = 0; lx < WORLD_CHUNK_SIZE; ++lx) {
            int level = WORLD_LIGHT_MAX;
            for (int y = WORLD_HEIGHT - 1; y >= 0; --y) {
                const size_t index =
                    (size_t)(y >> 4) * WORLD_SECTION_BLOCKS +
                    (size_t)(y & 15) * 256 + (size_t)lz * 16 + (size_t)lx;
                column->light[index] =
                    (uint8_t)((unsigned)level << WORLD_LIGHT_SKY_SHIFT);
                if (level == 0) continue;
                level -= light_attenuation(world, column->blocks[index]);
                if (level < 0) level = 0;
            }
        }
    }
}

/* Block light: a bounded BFS from every emitter in the column plus one seed
   layer from each resident neighbour, so a torch next to a chunk border
   lights both sides. */
static void light_block_pass(World *world, WorldChunkColumn *column) {
    uint16_t *queue = world->light_queue;
    if (!queue) return;
    const size_t capacity = WORLD_LIGHT_CELLS;
    size_t head = 0, tail = 0;
    /* Own emitters. */
    for (int i = 0; i < WORLD_LIGHT_CELLS; ++i) {
        const int emission = light_emission(world, column->blocks[i]);
        if (emission <= 0) continue;
        column->light[i] = (uint8_t)((column->light[i] &
                                      WORLD_LIGHT_SKY_MASK) |
                                     (uint8_t)emission);
        light_queue_push(queue, &tail, capacity, (uint16_t)i);
    }
    /* Seeds from the boundary layer of each resident side neighbour. */
    static const int DX[4] = {1, -1, 0, 0};
    static const int DZ[4] = {0, 0, 1, -1};
    for (int d = 0; d < 4; ++d) {
        const int cx = column->chunk_x + DX[d];
        const int cz = column->chunk_z + DZ[d];
        const int index = slot_for(world, cx, cz);
        if (index < 0) continue;
        const WorldChunkColumn *neighbour = &world->columns[index];
        if (neighbour->state != WORLD_CHUNK_READY || !neighbour->light)
            continue;
        if (neighbour->chunk_x != cx || neighbour->chunk_z != cz) continue;
        for (int y = 0; y < WORLD_HEIGHT; ++y) {
            for (int t = 0; t < WORLD_CHUNK_SIZE; ++t) {
                int nlx = 0, nlz = 0, lx = 0, lz = 0;
                if (DX[d] == 1) { nlx = 0; nlz = t; lx = 15; lz = t; }
                else if (DX[d] == -1) { nlx = 15; nlz = t; lx = 0; lz = t; }
                else if (DZ[d] == 1) { nlx = t; nlz = 0; lx = t; lz = 15; }
                else { nlx = t; nlz = 15; lx = t; lz = 0; }
                const size_t nindex =
                    (size_t)(y >> 4) * WORLD_SECTION_BLOCKS +
                    (size_t)(y & 15) * 256 + (size_t)nlz * 16 + (size_t)nlx;
                const int level =
                    (int)(neighbour->light[nindex] & WORLD_LIGHT_BLOCK_MASK);
                if (level <= 1) continue;
                const size_t target =
                    (size_t)(y >> 4) * WORLD_SECTION_BLOCKS +
                    (size_t)(y & 15) * 256 + (size_t)lz * 16 + (size_t)lx;
                const int attenuation =
                    light_attenuation(world, column->blocks[target]);
                if (attenuation >= 5) continue;
                int next = level - 1 - attenuation;
                if (next < 0) next = 0;
                if (next <= (int)(column->light[target] & WORLD_LIGHT_BLOCK_MASK))
                    continue;
                column->light[target] =
                    (uint8_t)((column->light[target] & WORLD_LIGHT_SKY_MASK) |
                              (uint8_t)next);
                light_queue_push(queue, &tail, capacity, (uint16_t)target);
            }
        }
    }
    /* Relaxation. The budget bounds the worst case (each cell can be pushed
       several times as its level improves); it can only stop early, never
       invent light. */
    const size_t budget = capacity * 4u;
    for (size_t popped = 0; popped < budget && head != tail; ++popped) {
        const uint16_t index = queue[head];
        head = (head + 1) % capacity;
        const int level = (int)(column->light[index] & WORLD_LIGHT_BLOCK_MASK);
        if (level <= 1) continue;
        const int section = index >> 12;
        const int ly = (index >> 8) & 15;
        const int lz = (index >> 4) & 15;
        const int lx = index & 15;
        for (int axis = 0; axis < 3; ++axis) {
            for (int step = -1; step <= 1; step += 2) {
                int nx = lx, ny = ly + section * 16, nz = lz;
                if (axis == 0) nx += step;
                else if (axis == 1) ny += step;
                else nz += step;
                if (nx < 0 || nx >= WORLD_CHUNK_SIZE || nz < 0 ||
                    nz >= WORLD_CHUNK_SIZE || ny < 0 || ny >= WORLD_HEIGHT)
                    continue;
                const size_t nindex =
                    (size_t)(ny >> 4) * WORLD_SECTION_BLOCKS +
                    (size_t)(ny & 15) * 256 + (size_t)nz * 16 + (size_t)nx;
                const int attenuation =
                    light_attenuation(world, column->blocks[nindex]);
                if (attenuation >= 5) continue;   /* solid: light stops here */
                int next = level - 1 - attenuation;
                if (next <= 0) continue;
                if (next <= (int)(column->light[nindex] & WORLD_LIGHT_BLOCK_MASK))
                    continue;
                column->light[nindex] =
                    (uint8_t)((column->light[nindex] & WORLD_LIGHT_SKY_MASK) |
                              (uint8_t)next);
                light_queue_push(queue, &tail, capacity, (uint16_t)nindex);
            }
        }
    }
}

/* Rebuilds one column's light from scratch: sky, then block light. The result
   depends only on the column's blocks and its neighbours' current light, so
   repeated passes converge, and a pass that changes nothing stops the
   neighbour cascade. Returns nonzero when the volume changed. A stable pass
   clears the column outright instead of counting down: the pass just proved
   consistency with the current neighbours, so further passes could only
   repeat the same bytes — this bounds the drain to one pass per change
   event instead of one per accumulated bump. */
static int relight_column(World *world, WorldChunkColumn *column) {
    if (!column->light) return 0;
    const uint32_t before = light_fingerprint(column->light);
    light_sky_pass(world, column);
    light_block_pass(world, column);
    if (light_fingerprint(column->light) == before) return 0;
    mark_light_neighbours(world, column);
    return 1;
}

int world_set_lighting_enabled(World *world, int enabled) {
    if (!world) return 0;
    if (!enabled) {
        world->lighting = 0;
        for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
            free(world->columns[i].light);
            world->columns[i].light = NULL;
            world->columns[i].light_dirty = 0;
        }
        free(world->light_queue);
        world->light_queue = NULL;
        return 1;
    }
    if (!world->light_queue) {
        world->light_queue =
            (uint16_t *)malloc(sizeof(uint16_t) * (size_t)WORLD_LIGHT_CELLS);
        if (!world->light_queue) return world->lighting;
    }
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        WorldChunkColumn *column = &world->columns[i];
        if (!column->light) {
            column->light = (uint8_t *)malloc((size_t)WORLD_LIGHT_CELLS);
            if (!column->light) {
                /* Out of memory: leave lighting off rather than half-lit. */
                world_set_lighting_enabled(world, 0);
                return 0;
            }
            memset(column->light, 0, (size_t)WORLD_LIGHT_CELLS);
        }
        if (column->state == WORLD_CHUNK_READY) column->light_dirty = 1;
    }
    world->lighting = 1;
    return 1;
}

int world_lighting_enabled(const World *world) {
    return world ? world->lighting : 0;
}

WorldAccess world_get_light(const World *world, int x, int y, int z,
                            uint8_t *out) {
    if (!world || !out) return WORLD_ACCESS_ERROR;
    if (x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH ||
        y < 0 || y >= WORLD_HEIGHT)
        return WORLD_ACCESS_OUTSIDE;
    if (!world->lighting) return WORLD_ACCESS_ERROR;
    const int chunk_x = x >> 4, chunk_z = z >> 4;
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return WORLD_ACCESS_UNLOADED;
    const WorldChunkColumn *column = &world->columns[slot];
    if (column->state != WORLD_CHUNK_READY || !column->light ||
        column->chunk_x != chunk_x || column->chunk_z != chunk_z)
        return WORLD_ACCESS_UNLOADED;
    const size_t index = (size_t)(y >> 4) * WORLD_SECTION_BLOCKS +
                         (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                         (size_t)(x & 15);
    *out = column->light[index];
    return WORLD_ACCESS_OK;
}

int world_light_pending(const World *world) {
    if (!world) return 0;
    int count = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i)
        count += world->columns[i].light_dirty != 0;
    return count;
}

/* Continues an in-flight column (load/generate or write), one section per
   call, and publishes the column when its last section lands. */
static WorldStepResult world_stream_advance_active(World *world) {
    WorldChunkColumn *column = &world->columns[world->active_column];
    if (world->active_mode == 0) {
        /* A section that just parked its column reports ERROR (the
           definitive-failure event the HUD and drains key on); a section
           that may still heal on retry reports PENDING with in-flight work
           dropped, so the picker re-attempts it on a later step. Either way
           sections_ready only advances on real data. */
        if (!load_one_section(world, column, world->active_section)) {
            if (column->failed) return WORLD_STEP_ERROR;
            world->active_column = -1;
            return WORLD_STEP_PENDING;
        }
        update_section_empty(column, world->active_section);
        ++column->sections_ready;
        ++world->t_sections;
        ++world->active_section;
        if (world->active_section >= WORLD_SECTIONS_PER_COLUMN) {
            column->state = WORLD_CHUNK_READY;
            ++world->t_publishes;
            /* Request->READY latency in scheduler steps (see req_step):
               deterministic for a fixed call sequence. */
            if (column->req_step > 0) {
                const uint32_t latency =
                    world->t_steps - column->req_step;
                world->t_req_ready_total += latency;
                if (latency > world->t_req_ready_worst) {
                    world->t_req_ready_worst = latency;
                    world->t_req_ready_worst_cx = column->chunk_x;
                    world->t_req_ready_worst_cz = column->chunk_z;
                }
            }
            derive_biome(world, column);
            derive_column_range(column);
            /* A fresh column needs its light volume before the player can
               see it, and its neighbours need theirs refreshed so light
               crosses the new border. */
            if (world->lighting) {
                column->light_dirty = 2;
                mark_light_neighbours(world, column);
            }
            world->active_column = -1;
        }
        return WORLD_STEP_PENDING;
    }
    if (!write_one_section(world, column, world->active_section)) {
        if (column->failed) return WORLD_STEP_ERROR;
        world->active_column = -1;
        return WORLD_STEP_PENDING;
    }
    ++world->active_section;
    ++world->t_flush_sections;
    if (world->active_section >= WORLD_SECTIONS_PER_COLUMN) {
        column->dirty = 0;
        world->active_column = -1;
        return WORLD_STEP_PENDING;
    }
    /* Read preemption (scheduler v1): a column the player is waiting on
       outranks the rest of this flush. The orphaned partial record is
       never indexed; the next begin abandons it and the retry
       regenerates from RAM, so no edit is lost — only already-written
       bytes are repeated. Legacy order (setter off) finishes the flush
       before looking at loads. */
    if (scheduler_phased && has_pending_load(world))
        world->active_column = -1;
    return WORLD_STEP_PENDING;
}

/* Picks the next column needing work and starts it (a fresh generation, a
   dirty flush, a relight or the publication of an assigned column). */
static WorldStepResult world_stream_start_work(World *world) {
    const int index = pick_next_column(world);
    if (index < 0) return WORLD_STEP_READY;
    WorldChunkColumn *column = &world->columns[index];

    if (column->state == WORLD_CHUNK_READY && column->dirty) {
        world->active_column = index;
        world->active_section = 0;
        world->active_mode = 1;
        return WORLD_STEP_PENDING;
    }
    if (column->state == WORLD_CHUNK_READY && column->light_dirty > 0) {
        /* One bounded unit of work, like every other streaming stage: a whole
           column relight in one step. 32 KiB of sky pass plus a small torch
           BFS is well inside a frame. */
        ++world->t_relights;
        if (!relight_column(world, column)) column->light_dirty = 0;
        else --column->light_dirty;
        return WORLD_STEP_PENDING;
    }
    if (column->state == WORLD_CHUNK_EMPTY) {
        /* New assignment: generate a placeholder coordinate first. */
        if (column->chunk_x < 0) {
            const int cx = world->want_x, cz = world->want_z;
            int nearest_x = cx, nearest_z = cz;
            /* Fill in deterministic order: scan window slots by distance. */
            int best_slot = -1, best_distance = 1 << 30;
            for (int dz = 0; dz < WORLD_CACHE_SIDE; ++dz) {
                for (int dx = 0; dx < WORLD_CACHE_SIDE; ++dx) {
                    const int slot = dz * WORLD_CACHE_SIDE + dx;
                    if (world->columns[slot].state != WORLD_CHUNK_EMPTY ||
                        world->columns[slot].chunk_x >= 0)
                        continue;
                    const int wx = world->window_x + dx;
                    const int wz = world->window_z + dz;
                    const int distance = (wx - cx) * (wx - cx) +
                                         (wz - cz) * (wz - cz);
                    if (distance < best_distance) {
                        best_distance = distance;
                        best_slot = slot;
                        nearest_x = wx;
                        nearest_z = wz;
                    }
                }
            }
            if (best_slot < 0) return WORLD_STEP_READY;
            world->columns[best_slot].chunk_x = nearest_x;
            world->columns[best_slot].chunk_z = nearest_z;
            world->columns[best_slot].state = WORLD_CHUNK_LOADING;
            world->columns[best_slot].sections_ready = 0;
            world->columns[best_slot].req_step = world->t_steps;
            ++world->t_assigns;
            world->active_column = best_slot;
            world->active_section = 0;
            world->active_mode = 0;
            return WORLD_STEP_PENDING;
        }
    }
    if (column->state == WORLD_CHUNK_LOADING) {
        world->active_column = index;
        world->active_section = column->sections_ready;
        world->active_mode = 0;
        return WORLD_STEP_PENDING;
    }
    return WORLD_STEP_READY;
}

WorldStepResult world_stream_step(World *world) {
    if (!world) return WORLD_STEP_ERROR;
    ++world->t_steps;
    /* No sticky halt: a parked column is skipped by the picker while healthy
       columns keep streaming, and ERROR is returned only on the step where a
       section just parked its column (the definitive-failure event). */
    if (!world->window_valid) return WORLD_STEP_IDLE;
    if (world->active_column >= 0) return world_stream_advance_active(world);
    return world_stream_start_work(world);
}

/* ------------------------------------------------------------------------- */
/* Block access                                                              */
/* ------------------------------------------------------------------------- */

WorldAccess world_get_block(const World *world, int x, int y, int z,
                            uint8_t *out) {
    if (!world || !out) return WORLD_ACCESS_ERROR;
    if (x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH ||
        y < 0 || y >= WORLD_HEIGHT)
        return WORLD_ACCESS_OUTSIDE;
    const int chunk_x = x >> 4, chunk_z = z >> 4;
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return WORLD_ACCESS_UNLOADED;
    const WorldChunkColumn *column = &world->columns[slot];
    if (column->state != WORLD_CHUNK_READY ||
        column->chunk_x != chunk_x || column->chunk_z != chunk_z)
        return WORLD_ACCESS_UNLOADED;
    const size_t section = (size_t)(y >> 4) * WORLD_SECTION_BLOCKS;
    const size_t local = (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                         (size_t)(x & 15);
    *out = column->blocks[section + local];
    return WORLD_ACCESS_OK;
}

WorldAccess world_get_meta(const World *world, int x, int y, int z,
                           uint8_t *out) {
    if (!world || !out) return WORLD_ACCESS_ERROR;
    if (x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH ||
        y < 0 || y >= WORLD_HEIGHT)
        return WORLD_ACCESS_OUTSIDE;
    const int chunk_x = x >> 4, chunk_z = z >> 4;
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return WORLD_ACCESS_UNLOADED;
    const WorldChunkColumn *column = &world->columns[slot];
    if (column->state != WORLD_CHUNK_READY ||
        column->chunk_x != chunk_x || column->chunk_z != chunk_z)
        return WORLD_ACCESS_UNLOADED;
    const size_t section = (size_t)(y >> 4) * WORLD_SECTION_BLOCKS;
    const size_t local = (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                         (size_t)(x & 15);
    *out = column->meta[section + local];
    return WORLD_ACCESS_OK;
}

WorldAccess world_set_block(World *world, int x, int y, int z, uint8_t id) {
    if (!world) return WORLD_ACCESS_ERROR;
    if (x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH ||
        y < 0 || y >= WORLD_HEIGHT)
        return WORLD_ACCESS_OUTSIDE;
    const int chunk_x = x >> 4, chunk_z = z >> 4;
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return WORLD_ACCESS_UNLOADED;
    WorldChunkColumn *column = &world->columns[slot];
    if (column->state != WORLD_CHUNK_READY ||
        column->chunk_x != chunk_x || column->chunk_z != chunk_z)
        return WORLD_ACCESS_UNLOADED;
    const size_t section = (size_t)(y >> 4) * WORLD_SECTION_BLOCKS;
    const size_t local = (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                         (size_t)(x & 15);
    column->blocks[section + local] = id;
    column->dirty = 1;
    /* Placing anything non-air invalidates the section's "all air" claim. It
       is deliberately never re-derived on removal: a stale 0 only costs a
       little speed, while a stale 1 would let the raycaster skip real blocks.
       The vertical bounds follow the same conservative rule: expand on
       placement, never shrink on removal. A stale range is a superset of the
       true occupied set, so "above max / below min is empty" stays true. */
    if (id != WORLD_BLOCK_AIR) {
        const int sec = y >> 4;
        const uint8_t ly = (uint8_t)(y & 15);
        if (column->section_empty[sec]) {
            column->section_empty[sec] = 0;
            column->section_min[sec] = ly;
            column->section_max[sec] = ly;
        } else {
            if (ly < column->section_min[sec]) column->section_min[sec] = ly;
            if (ly > column->section_max[sec]) column->section_max[sec] = ly;
        }
        /* Column-range certificate: same conservative rule per (x,z).
           Expand on placement, never shrink on removal (stale = superset,
           so "outside is empty" stays true; decay registered by the gate). */
        const int cidx = (z & 15) * WORLD_CHUNK_SIZE + (x & 15);
        if (column->col_min[cidx] > column->col_max[cidx]) {
            column->col_min[cidx] = (uint8_t)y;
            column->col_max[cidx] = (uint8_t)y;
        } else {
            if ((uint8_t)y < column->col_min[cidx])
                column->col_min[cidx] = (uint8_t)y;
            if ((uint8_t)y > column->col_max[cidx])
                column->col_max[cidx] = (uint8_t)y;
        }
    }
    /* An edit can open a hole to the sky, seal one, or add/remove a light
       source: the column relights on the next stream step, and the cascade
       from `relight_column` reaches the neighbours it changed. */
    if (world->lighting && column->light) {
        if (column->light_dirty < 2) column->light_dirty = 2;
    }
    return WORLD_ACCESS_OK;
}

WorldAccess world_set_meta(World *world, int x, int y, int z, uint8_t value) {
    if (!world) return WORLD_ACCESS_ERROR;
    if (x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH ||
        y < 0 || y >= WORLD_HEIGHT)
        return WORLD_ACCESS_OUTSIDE;
    const int chunk_x = x >> 4, chunk_z = z >> 4;
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return WORLD_ACCESS_UNLOADED;
    WorldChunkColumn *column = &world->columns[slot];
    if (column->state != WORLD_CHUNK_READY ||
        column->chunk_x != chunk_x || column->chunk_z != chunk_z)
        return WORLD_ACCESS_UNLOADED;
    const size_t section = (size_t)(y >> 4) * WORLD_SECTION_BLOCKS;
    const size_t local = (size_t)(y & 15) * 256 + (size_t)(z & 15) * 16 +
                         (size_t)(x & 15);
    column->meta[section + local] = value;
    column->dirty = 1;
    return WORLD_ACCESS_OK;
}

WorldAccess world_mark_dirty(World *world, int chunk_x, int chunk_z) {
    if (!world) return WORLD_ACCESS_ERROR;
    if (chunk_x < 0 || chunk_x >= WORLD_CHUNKS_X || chunk_z < 0 ||
        chunk_z >= WORLD_CHUNKS_Z)
        return WORLD_ACCESS_OUTSIDE;
    WorldChunkColumn *column = column_for(world, chunk_x, chunk_z);
    if (!column) return WORLD_ACCESS_UNLOADED;
    column->dirty = 1;
    return WORLD_ACCESS_OK;
}

WorldAccess world_resolve_column(const World *world, int chunk_x, int chunk_z,
                                 WorldColumnView *out) {
    if (!world || !out) return WORLD_ACCESS_ERROR;
    if (chunk_x < 0 || chunk_x >= WORLD_CHUNKS_X || chunk_z < 0 ||
        chunk_z >= WORLD_CHUNKS_Z)
        return WORLD_ACCESS_OUTSIDE;
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return WORLD_ACCESS_UNLOADED;
    const WorldChunkColumn *column = &world->columns[slot];
    if (column->state != WORLD_CHUNK_READY ||
        column->chunk_x != chunk_x || column->chunk_z != chunk_z)
        return WORLD_ACCESS_UNLOADED;
    out->chunk_x = chunk_x;
    out->chunk_z = chunk_z;
    out->blocks = column->blocks;
    out->meta = column->meta;
    out->biome = column->biome;
    out->section_empty = column->section_empty;
    out->section_min = column->section_min;
    out->section_max = column->section_max;
    out->col_min = column->col_min;
    out->col_max = column->col_max;
    out->light = column->light;
    return WORLD_ACCESS_OK;
}

WorldAccess world_get_biome(const World *world, int x, int z, uint8_t *out) {
    if (!world || !out) return WORLD_ACCESS_ERROR;
    if (x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH)
        return WORLD_ACCESS_OUTSIDE;
    const int chunk_x = x >> 4, chunk_z = z >> 4;
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return WORLD_ACCESS_UNLOADED;
    const WorldChunkColumn *column = &world->columns[slot];
    if (column->state != WORLD_CHUNK_READY ||
        column->chunk_x != chunk_x || column->chunk_z != chunk_z)
        return WORLD_ACCESS_UNLOADED;
    *out = column->biome[(z & 15) * WORLD_CHUNK_SIZE + (x & 15)];
    return WORLD_ACCESS_OK;
}

int world_chunk_is_ready(const World *world, int chunk_x, int chunk_z) {
    if (!world) return 0;
    if (chunk_x < 0 || chunk_x >= WORLD_CHUNKS_X || chunk_z < 0 ||
        chunk_z >= WORLD_CHUNKS_Z)
        return 0;
    const WorldChunkColumn *column = column_for_const(world, chunk_x, chunk_z);
    return column && column->state == WORLD_CHUNK_READY;
}

WorldStepResult world_window_progress(const World *world) {
    if (!world) return WORLD_STEP_ERROR;
    /* The sticky cause latch is informational only: parked columns are
       excluded, so a window with definitive failures still reports READY
       once every healthy column is done (the holes stay gate-held and the
       HUD distinguishes them via world_failed_count). */
    if (world->active_column >= 0) return WORLD_STEP_PENDING;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        const WorldChunkColumn *column = &world->columns[i];
        if (column->failed) continue;
        if (column->state == WORLD_CHUNK_LOADING) return WORLD_STEP_PENDING;
        if (column->dirty) return WORLD_STEP_PENDING;
        if (column->light_dirty) return WORLD_STEP_PENDING;
    }
    return world->window_valid ? WORLD_STEP_READY : WORLD_STEP_IDLE;
}

int world_dirty_count(const World *world) {
    if (!world) return 0;
    int count = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i)
        if (world->columns[i].state == WORLD_CHUNK_READY &&
            world->columns[i].dirty)
            ++count;
    return count;
}

int world_load_pending(const World *world) {
    if (!world || !world->window_valid) return 0;
    int count = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        const WorldChunkColumn *column = &world->columns[i];
        if (column->failed) continue;
        if (column->state == WORLD_CHUNK_LOADING &&
            column->sections_ready < WORLD_SECTIONS_PER_COLUMN)
            ++count;
        else if (column->state == WORLD_CHUNK_EMPTY && column->chunk_x >= 0)
            ++count;
    }
    return count;
}

int world_debug_column_state(const World *world, int chunk_x, int chunk_z,
                             int *sections_ready) {
    if (sections_ready) *sections_ready = 0;
    const int slot = slot_for(world, chunk_x, chunk_z);
    if (slot < 0) return -1;
    const WorldChunkColumn *column = &world->columns[slot];
    if (column->chunk_x != chunk_x || column->chunk_z != chunk_z)
        return -1;
    if (sections_ready) *sections_ready = column->sections_ready;
    return column->state;
}

int world_ready_count(const World *world) {
    if (!world) return 0;
    int count = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i)
        if (world->columns[i].state == WORLD_CHUNK_READY)
            ++count;
    return count;
}

void world_telemetry(const World *world, WorldTelemetry *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!world) return;
    out->steps = world->t_steps;
    out->assigns = world->t_assigns;
    out->sections = world->t_sections;
    out->publishes = world->t_publishes;
    out->flush_sections = world->t_flush_sections;
    out->relights = world->t_relights;
    for (int i = 0; i < 4; ++i) out->err_events[i] = world->t_err_events[i];
    out->req_ready_total = world->t_req_ready_total;
    out->req_ready_worst = world->t_req_ready_worst;
    out->req_ready_worst_cx = world->t_req_ready_worst_cx;
    out->req_ready_worst_cz = world->t_req_ready_worst_cz;
    out->pending = world_load_pending(world);
    out->failed = world_failed_count(world);
    out->ready = world_ready_count(world);
    out->dirty = world_dirty_count(world);
    /* Oldest unfinished assignment, in scheduler steps. Failed columns are
       parked, not waiting, so they are excluded: age measures queue latency,
       and failure has its own counters. */
    uint32_t oldest = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        const WorldChunkColumn *column = &world->columns[i];
        if (column->failed || column->req_step == 0) continue;
        if (column->state == WORLD_CHUNK_READY) continue;
        const uint32_t age = world->t_steps - column->req_step;
        if (age > oldest) oldest = age;
    }
    out->oldest_age_steps = oldest;
}

uint32_t world_resident_bytes(const World *world) {
    if (!world) return 0;
    /* Exact pool math, matching docs/NANO_MEMORY.md: blocks+meta (2x32 KiB)
       plus the derived volumes that live per resident column. */
    const uint32_t per_column =
        (uint32_t)WORLD_SECTIONS_PER_COLUMN * WORLD_SECTION_BLOCKS * 2u +
        256u + /* biome */
        (uint32_t)WORLD_SECTIONS_PER_COLUMN * 3u + /* empty + min + max */
        256u * 2u; /* col_min + col_max */
    uint32_t total = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        const WorldChunkColumn *column = &world->columns[i];
        if (column->state == WORLD_CHUNK_EMPTY) continue;
        total += per_column;
        if (column->light) total += 32768u;
    }
    return total;
}

WorldStreamError world_stream_error(const World *world) {
    if (!world) return WORLD_STREAM_OK;
    return (WorldStreamError)world->error;
}

int world_failed_count(const World *world) {
    if (!world) return 0;
    int count = 0;
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i)
        if (world->columns[i].failed) ++count;
    return count;
}

int world_clear_error(World *world) {
    if (!world) return 0;
    const int previous = world->error;
    world->error = 0;
    /* Unpark every failed column back to LOADING with attempts reset and
       partial sections kept, so the next picked step resumes where the fault
       struck instead of restarting the column. */
    for (int i = 0; i < WORLD_CACHE_COLUMNS; ++i) {
        world->columns[i].failed = 0;
        world->columns[i].fail_attempts = 0;
    }
    return previous;
}

void world_window_origin(const World *world, int *origin_x, int *origin_z) {
    if (!world || !origin_x || !origin_z) return;
    *origin_x = world->window_x;
    *origin_z = world->window_z;
}
