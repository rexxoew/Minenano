#ifndef MINENANO_WORLD_H
#define MINENANO_WORLD_H

#include <stddef.h>
#include <stdint.h>

/* Finite world: 864x128x864 blocks stored as 54x54 horizontal chunk columns
   of 16x16 blocks and 128 rows. Eight vertical 16^3 sections make one column.
   The full map is never resident; a bounded window of columns lives in RAM
   and region files on the microSD hold everything else. */
#define WORLD_WIDTH 864
#define WORLD_HEIGHT 128
#define WORLD_DEPTH 864

#define WORLD_CHUNK_SIZE 16
#define WORLD_CHUNKS_X (WORLD_WIDTH / WORLD_CHUNK_SIZE)   /* 54 */
#define WORLD_CHUNKS_Z (WORLD_DEPTH / WORLD_CHUNK_SIZE)   /* 54 */
#define WORLD_REGION_SIZE 16   /* 16x16 chunk columns per region file. */
#define WORLD_REGIONS_X ((WORLD_CHUNKS_X + WORLD_REGION_SIZE - 1) / WORLD_REGION_SIZE) /* 4 */
#define WORLD_REGIONS_Z ((WORLD_CHUNKS_Z + WORLD_REGION_SIZE - 1) / WORLD_REGION_SIZE) /* 4 */
#define WORLD_SECTIONS_PER_COLUMN (WORLD_HEIGHT / WORLD_CHUNK_SIZE) /* 8 */
#define WORLD_SECTION_BLOCKS (WORLD_CHUNK_SIZE * WORLD_CHUNK_SIZE * \
                              WORLD_CHUNK_SIZE) /* 4096 */

/* Default 5x5 cache window. The 7x7 variant builds with
   -DMINENANO_WIDE_WINDOW=1 (49 columns, ~3.2 MiB): the window shift that
   stops the player at a loading border moves out, at the cost of the extra
   resident columns plus their light volume. The flip stays off until a real
   RG Nano run passes it (memory + hitch on hardware); there is no host-only
   auto-expansion, and the suite always runs the 5x5 default. */
#ifdef MINENANO_WIDE_WINDOW
#define WORLD_CACHE_SIDE 7
#else
#define WORLD_CACHE_SIDE 5
#endif
#define WORLD_CACHE_COLUMNS (WORLD_CACHE_SIDE * WORLD_CACHE_SIDE)

/* Block id 0 is air in the game registry. The world layer needs only that one
   fact to maintain the per-section occupancy flags the raycaster skips on. */
#define WORLD_BLOCK_AIR 0u

/* One resident chunk column: 32768 block IDs + 32768 metadata bytes plus its
   streaming state. */
typedef struct WorldChunkColumn {
    int32_t chunk_x, chunk_z;   /* Global chunk coordinates when resident. */
    uint8_t *blocks;            /* [y][z][x] inside each 16^3 section. */
    uint8_t *meta;
    uint8_t state;              /* WorldChunkState. */
    uint8_t dirty;
    uint8_t sections_ready;     /* Sections loaded/generated so far (0..8). */
    uint8_t stream_stage;       /* Per-column streaming phase. */
    /* Derived 16x16 biome IDs, indexed [z*16+x]. Rebuilt from seed/version
       when the column becomes ready; never persisted (it is a pure function
       of the world seed and global coordinates). */
    uint8_t biome[256];
    /* Occupancy: 1 means the whole 16^3 section is known to contain nothing
       but air, so a ray crossing it cannot hit anything and may jump straight
       to the section exit. Derived on load and cleared (never re-derived) as
       soon as a non-air block is written, so it can only ever be conservative
       — a stale 0 costs a little speed, a stale 1 would be a correctness bug. */
    uint8_t section_empty[WORLD_SECTIONS_PER_COLUMN];
    /* Vertical occupancy bounds per 16^3 section (FASE vertical skip):
       local Y 0..15 of the lowest/highest non-air cell in the section.
       Valid only when the section is non-empty (section_empty==0); for empty
       sections the values are don't-care (set to 0/15 = "fully occupied" so a
       forgotten empty-check can only cost speed, never correctness).
       Derived in the same per-section scan as section_empty (load/generate),
       expanded conservatively on non-air writes (min=min, max=max), never
       shrunk on removals — a stale range is a superset of the true occupied
       set, so "Y above max / below min is empty" stays true forever.
       Initial (pre-load) state is empty=0, min=0, max=15 = fully occupied.
       Never persisted: re-derived on every load, like section_empty. */
    uint8_t section_min[WORLD_SECTIONS_PER_COLUMN];
    uint8_t section_max[WORLD_SECTIONS_PER_COLUMN];
    /* Column range certificate per (x,z) (FASE column-range prototype):
       col_min[i]/col_max[i] with i = (z&15)*16+(x&15) is the [min_y,max_y]
       (global Y 0..127) of occupied cells in that 16x1x16 column slice.
       Occupied = any id != WORLD_BLOCK_AIR (water/leaves/plants/trees/
       structures count), same rule as section_empty.
       Semantics: OUTSIDE [min,max] is certified empty (air); INSIDE is
       UNKNOWN and must be walked normally — never treated as heightfield.
       Empty slice (no occupied cell): min=255, max=0 (min>max), so every
       y is outside = certified empty. Fully-occupied init (pre-load):
       min=0, max=127 = everything unknown (no skip, safe).
       Derived by full 32 KiB scan when the column becomes READY; expanded
       conservatively on non-air writes (min=min, max=max, empty->single),
       never shrunk on removals — stale range is a superset, so "outside
       is empty" stays true forever. Never persisted (re-derived on load
       like section_empty/biome). Cost: 512 B/column, 12.8 KiB for the
       25-column window. Decay of never-shrink is registered by the gate
       (edit test + metadata audit), not fixed in v1. */
    uint8_t col_min[256];
    uint8_t col_max[256];
    /* Functional lighting volume: one byte per block, same [y][z][x] layout
       as `blocks`. High nibble = skylight, low nibble = block light (torches,
       lava, furnaces), both 0..15 like the original game. Allocated only when
       lighting is enabled, so the pool grows by 32 KiB per column (25 columns
       = 800 KiB) exactly when the player asks for it. Never persisted: it is
       a pure function of the stored blocks, rebuilt on load and after every
       edit, so a save file never carries stale light. */
    uint8_t *light;
    /* Pending relight passes for this column (0 = clean). Relighting a column
       also bumps its four neighbours once, which is how light crosses chunk
       borders without a window-wide BFS. */
    uint8_t light_dirty;
    uint8_t light_reserved[3];
    /* Definitive streaming failure for this column (P1 recovery): 1 means the
       column stopped being attempted after its bounded retries (or an
       immediately-definitive generator refusal). A failed column keeps its
       partial sections in RAM, reads as UNLOADED like any non-READY column,
       and is skipped by the picker so healthy columns keep streaming. It
       retries on explicit world_clear_error or when a window shift recycles
       its slot (evict-and-return), never by itself: generation failures are
       deterministic per (seed, version, coords) and storage faults must not
       spin the queue. attempts counts section operations that already
       failed (0..WORLD_FAIL_ATTEMPTS); preemption abandons without failing,
       so they never inflate the count. */
    uint8_t failed;
    uint8_t fail_attempts;
    /* Telemetry: step-counter value when this column was assigned its current
       coordinates (0 = never assigned). On publish, steps - req_step is the
       request->READY latency in scheduler steps — deterministic for a fixed
       call sequence, so scenarios stay comparable run to run. Unconditional
       integer stamps: no branch, no allocation, no clock read. */
    uint32_t req_step;
} WorldChunkColumn;

enum {
    WORLD_CHUNK_EMPTY = 0,
    WORLD_CHUNK_LOADING,
    WORLD_CHUNK_READY,
    WORLD_CHUNK_DIRTY_STATE = WORLD_CHUNK_READY /* dirty is a separate flag */
};

/* Access result for every block-level query. UNLOADED must never be treated
   as air by callers: movement, mining, placing and rendering all stop there. */
typedef enum {
    WORLD_ACCESS_OK = 0,
    WORLD_ACCESS_UNLOADED,
    WORLD_ACCESS_OUTSIDE,
    WORLD_ACCESS_ERROR
} WorldAccess;

typedef enum {
    WORLD_STEP_IDLE = 0,
    WORLD_STEP_PENDING,
    WORLD_STEP_READY,
    WORLD_STEP_ERROR
} WorldStepResult;

/* Stream one unit of work (generation, one 16^3 section read/write, index
   publish). Zero means the callback produced the section successfully. */
typedef int (*WorldGenerateSectionFn)(void *context, uint32_t seed,
                                      uint32_t version, int chunk_x,
                                      int section_y, int chunk_z,
                                      uint8_t blocks[WORLD_SECTION_BLOCKS],
                                      uint8_t meta[WORLD_SECTION_BLOCKS]);

/* Optional biome classifier. When set, each ready column derives its 16x16
   biome mask from it; world.c stays free of terrain rules. */
typedef uint8_t (*WorldBiomeFn)(uint32_t seed, uint32_t version, int global_x,
                                int global_z);

/* Light properties of one block id, owned by the block registry (game.c), so
   world.c never has to know a single block number. Attenuation is how much
   light the block eats (0 transparent, 5 opaque); emission is 0..15. When
   either callback is NULL the world falls back to "only air is transparent
   and nothing emits", which is what its own tests need. */
typedef int (*WorldLightAttenuationFn)(uint8_t block_id);
typedef int (*WorldLightEmissionFn)(uint8_t block_id);

typedef struct {
    const char *save_root;      /* Directory holding world.dat and r.*.mnr. */
    uint32_t seed;
    uint32_t generator_version;
    WorldGenerateSectionFn generate_section;
    void *generate_context;
    WorldBiomeFn biome_at;      /* May be NULL (mask stays zero). */
    WorldLightAttenuationFn light_attenuation;   /* May be NULL. */
    WorldLightEmissionFn light_emission;         /* May be NULL. */
} WorldConfig;

typedef struct {
    int chunk_x, chunk_z;
    const uint8_t *blocks;
    const uint8_t *meta;
    const uint8_t *biome;       /* [z*16+x] derived biome IDs. */
    const uint8_t *section_empty; /* [8] occupancy, see WorldChunkColumn. */
    const uint8_t *section_min;   /* [8] local min Y, see WorldChunkColumn. */
    const uint8_t *section_max;   /* [8] local max Y, see WorldChunkColumn. */
    const uint8_t *col_min;       /* [256] per-(x,z) min Y, see WorldChunkColumn. */
    const uint8_t *col_max;       /* [256] per-(x,z) max Y, see WorldChunkColumn. */
    /* Lighting volume, or NULL when lighting is disabled. Sampling is one
       array lookup, which is what keeps the per-pixel cost flat. */
    const uint8_t *light;
} WorldColumnView;

typedef struct World World;

/* Coordinate math (no world allocation needed). Returns nonzero when the
   input is inside the finite world. */
int world_chunk_coords(int block, int *chunk, int *local);
int world_region_coords(int chunk, int *region, int *local);

/* Lifetime. */
int world_create(const WorldConfig *config, World **out);
void world_destroy(World *world);
/* Re-keys generation; also discards all resident columns (a new seed means
   new terrain). The caller re-requests the window afterwards. */
void world_set_seed(World *world, uint32_t seed);
/* Retargets generation at a dimension crossing (seed, version, callbacks)
   with the same discard. The caller flushes first, then re-requests. */
void world_retarget(World *world, uint32_t seed, uint32_t version,
                    WorldGenerateSectionFn generate, void *generate_context,
                    WorldBiomeFn biome_at);

/* Window management and incremental work. */
void world_request_window(World *world, int center_chunk_x, int center_chunk_z);
WorldStepResult world_stream_step(World *world);

/* Block and metadata access. */
WorldAccess world_get_block(const World *world, int x, int y, int z,
                            uint8_t *out);
WorldAccess world_get_meta(const World *world, int x, int y, int z,
                           uint8_t *out);
/* Biome ID for a column; UNLOADED when its chunk is not resident. */
WorldAccess world_get_biome(const World *world, int x, int z, uint8_t *out);

/* --- Functional lighting ------------------------------------------------ */

/* Light byte layout: (skylight << 4) | blocklight, each 0..15. */
#define WORLD_LIGHT_SKY_SHIFT 4
#define WORLD_LIGHT_MAX 15
#define WORLD_LIGHT_BLOCK_MASK 0x0fu
#define WORLD_LIGHT_SKY_MASK 0xf0u

/* Turns the per-column light volumes on or off. Enabling allocates 32 KiB per
   resident column and relights every ready column; disabling frees them and
   leaves the renderer on its flat ambient path. Returns 1 when the requested
   state is in effect (a failed allocation leaves lighting off). */
int world_set_lighting_enabled(World *world, int enabled);
int world_lighting_enabled(const World *world);
/* Light byte for one block cell. UNLOADED when the cell is not resident, and
   when lighting is disabled. */
WorldAccess world_get_light(const World *world, int x, int y, int z,
                            uint8_t *out);
/* Pending relight passes across the resident window (0 when dark-free). */
int world_light_pending(const World *world);
WorldAccess world_set_block(World *world, int x, int y, int z, uint8_t id);
WorldAccess world_set_meta(World *world, int x, int y, int z, uint8_t value);

/* Marks the containing column dirty (flush queue decides when to write). */
WorldAccess world_mark_dirty(World *world, int chunk_x, int chunk_z);

/* O(1) resolve of a loaded column for the renderer's DDA fast path. Pointers
   stay valid until the next stream step / eviction. */
WorldAccess world_resolve_column(const World *world, int chunk_x, int chunk_z,
                                 WorldColumnView *out);

/* Storage hooks (wired by save.c): read returns 0 = ok, 2 = missing record
   (caller generates from seed), 1 = corrupt/I-O error. */
void world_attach_storage(World *world,
                          int (*read_fn)(void *ctx, int rx, int rz, int lx,
                                         int lz, int sy, uint8_t *blocks,
                                         uint8_t *meta),
                          int (*write_fn)(void *ctx, int rx, int rz, int lx,
                                          int lz, int sy, const uint8_t *blocks,
                                          const uint8_t *meta),
                          void *ctx);

/* Storage read retries before a column is parked as failed: transient SD
   faults may heal, so a corrupt/I-O section is re-attempted this many times
   (same scratch buffers, no new allocation); past the cap it is definitive.
   Generator refusals skip the retries (same inputs fail identically). */
#define WORLD_FAIL_ATTEMPTS 3

/* Definitive-failure cause latch (P1 recovery): which stage recorded the
   last failure. WORLD_STREAM_OK also means "loading, just slow" — a timeout
   alone is never proof of definitive failure; only a failed column (see
   world_failed_count) is. */
typedef enum {
    WORLD_STREAM_OK = 0,
    WORLD_STREAM_GENERATE_FAILED,
    WORLD_STREAM_STORAGE_READ_FAILED,
    WORLD_STREAM_STORAGE_WRITE_FAILED
} WorldStreamError;

/* Low-cost streaming telemetry (Etapa 2): unconditional integer counters
   only — no clock reads, no allocation, no I/O. Read via world_telemetry()
   outside the critical path (benchmarks, overlay); the game never branches
   on these. Overhead is a handful of integer ops inside a ~0.2 ms step;
   verified: the assign-step cost is unchanged at ~0.0003 ms after wiring
   (phase bench before/after, host). */
typedef struct {
    uint32_t steps;            /* world_stream_step calls */
    uint32_t assigns;          /* column assignments (new coordinates) */
    uint32_t sections;         /* sections completed (loaded/generated) */
    uint32_t publishes;        /* columns that reached READY */
    uint32_t flush_sections;   /* dirty sections written */
    uint32_t relights;         /* relight passes (phase 2, visual-only) */
    uint32_t err_events[4];    /* definitive parks by WorldStreamError */
    uint32_t req_ready_total;  /* request->READY latency sum, in steps */
    uint32_t req_ready_worst;  /* worst request->READY latency, in steps */
    int32_t req_ready_worst_cx; /* where the worst latency happened */
    int32_t req_ready_worst_cz;
    int pending;               /* snapshot: load work still owed */
    int failed;                /* snapshot: parked columns */
    int ready;                 /* snapshot: READY columns */
    int dirty;                 /* snapshot: dirty columns */
    uint32_t oldest_age_steps; /* oldest unfinished assignment, in steps */
} WorldTelemetry;
void world_telemetry(const World *world, WorldTelemetry *out);
/* Resident detail bytes: blocks+meta+biome+occupancy+range of every
   non-EMPTY column, plus light volumes when enabled. Exact by construction
   (fixed pools); RSS is larger — see docs/NANO_MEMORY.md, never conflate. */
uint32_t world_resident_bytes(const World *world);

/* Query helpers shared with the game layer. */
int world_chunk_is_ready(const World *world, int chunk_x, int chunk_z);
/* Last recorded definitive-failure cause (WORLD_STREAM_OK while loading). */
WorldStreamError world_stream_error(const World *world);
/* Columns parked as failed in the current window (0 = every column either
   loaded or still loading — loading is not failure). */
int world_failed_count(const World *world);
WorldStepResult world_window_progress(const World *world);
int world_dirty_count(const World *world);
void world_window_origin(const World *world, int *origin_x, int *origin_z);
int world_ready_count(const World *world);
/* Columns still waiting on storage reads (LOADING, or assigned but not
   started). Used as the read-queue depth by the I/O scheduler overlay. */
int world_load_pending(const World *world);
/* Diagnostic state lookup for streaming captures. Returns -1 when the chunk
   is outside the current resident window; otherwise returns WORLD_CHUNK_* and
   optionally the number of sections published so far. */
int world_debug_column_state(const World *world, int chunk_x, int chunk_z,
                             int *sections_ready);
/* I/O scheduler order (docs/SD_IO_SCHEDULER): nonzero (default) serves
   READ > WRITE > RELIGHT with read preemption of in-flight flushes; zero
   restores the legacy single-phase nearest-needy order for A/B. Harness
   only — the game never calls this. */
void world_set_scheduler_phased(int enabled);
/* Clears the sticky stream-error cause and unparks every failed column back
   to LOADING (attempts reset, partial sections kept), so a later step
   retries them. Returns the previous error cause. This is the explicit
   recovery trigger alongside evict-and-return (a recycled slot restarts
   clean); nothing retries by itself. */
int world_clear_error(World *world);

#endif
