#ifndef MINENANO_REGION_STORE_H
#define MINENANO_REGION_STORE_H

#include <stddef.h>
#include <stdint.h>

/* One region file covers 16x16 chunk columns. Each column is one indexed
   record with eight 16^3 sections plus a bounded furnace payload. Records
   append; the two-slot alternating index makes an interrupted publish fall
   back to the previous valid entry. */

#define REGION_CHUNKS 16
#define REGION_SECTION_BLOCKS 4096
#define REGION_SECTIONS_PER_COLUMN 8
/* Furnace payload ceiling per column: enough for dense machine halls. */
#define REGION_MAX_FURNACE_RECORDS 16

typedef enum {
    REGION_OK = 0,
    REGION_MISSING,      /* File or entry absent: caller may generate. */
    REGION_PENDING,      /* Operation split across steps, not finished. */
    REGION_CORRUPT,      /* Indexed data failed validation; never regenerate. */
    REGION_IO_ERROR,
    REGION_INVALID       /* Bad arguments / coordinates. */
} RegionStatus;

typedef struct RegionStore RegionStore;

/* I/O accounting, for the SD scheduler phase (docs/SD_IO_SCHEDULER_REPORT).
   Every timed value is wall-clock nanoseconds spent inside the operation;
   counts are operation counts. `fsync` covers every sync_file call (column
   commits and region creation alike); `write` is measured around the whole
   storage call so it includes its fsync — use `fsync` to split them.
   `max_stall` tracks the single slowest operation and its kind
   (0=read, 1=write, 2=fsync, 3=open). All fields are cumulative until
   drained; timing overhead is two clock reads per operation. */
typedef struct {
    uint64_t read_ns;
    uint64_t write_ns;
    uint64_t fsync_ns;
    uint64_t open_ns;
    uint64_t reads;
    uint64_t writes;
    uint64_t fsyncs;
    uint64_t opens;
    uint64_t max_stall_ns;
    int max_stall_kind;
} RegionIoStats;

/* Adds this handle's counters into `acc` and zeroes them. Called by the
   owner before closing/switching handles and when polling totals, so no
   operation is lost or double-counted. Either pointer may be NULL (no-op
   for a NULL store so failed opens stay safe to pass). */
void region_store_drain_io_stats(RegionStore *store, RegionIoStats *acc);

/* Lifetime: one open region handle (world.c swaps regions while streaming). */
RegionStatus region_store_open(const char *save_root, int region_x,
                               int region_z, RegionStore **out);
void region_store_close(RegionStore *store);

/* Keys every record written through this handle with (seed, generator
   version) and refuses records stamped with another key on read (they come
   back REGION_MISSING so the caller regenerates instead of serving another
   world's terrain). Must be called before any read/write; an unset identity
   accepts every record, preserving the legacy test path. */
void region_store_set_identity(RegionStore *store, uint32_t seed,
                               uint32_t version);

/* Reads and validates exactly one 16^3 section of a column. The column stays
   unusable until all eight sections read REGION_OK. */
RegionStatus region_store_read_section(RegionStore *store, int local_x,
                                       int local_z, int section_y,
                                       uint8_t *blocks /* [4096] */,
                                       uint8_t *meta /* [4096] */);

/* Furnace entities attached to the column, keyed by global coordinates. */
typedef struct {
    int32_t x, y, z;
    uint16_t burn_ticks, cook_ticks;
    uint8_t input_id, input_count;
    uint8_t fuel_id, fuel_count;
    uint8_t output_id, output_count;
} RegionFurnaceRecord;

RegionStatus region_store_read_furnaces(RegionStore *store, int local_x,
                                        int local_z, RegionFurnaceRecord *out,
                                        uint8_t *out_count);

/* Incremental column write: begin appends the record prefix, each
   write_section stores one encoded section, write_furnaces appends the entity
   payload, and commit backpatches the directory then publishes the inactive
   index slot with a sync. A crash before commit leaves the old entry valid. */
RegionStatus region_store_begin_write_column(RegionStore *store, int local_x,
                                             int local_z);
RegionStatus region_store_write_section(RegionStore *store, int section_y,
                                        const uint8_t *blocks,
                                        const uint8_t *meta);
RegionStatus region_store_write_furnaces(RegionStore *store,
                                         const RegionFurnaceRecord *records,
                                         uint8_t count);
RegionStatus region_store_commit_write_column(RegionStore *store);
/* Drops an in-progress column write without publishing it. The orphaned
   prefix/section bytes stay in the file but are never indexed, so they are
   inert. Needed when the owner discards a world (new world / load) with a
   column write still in flight: without it the next begin on the same handle
   refuses and wedges the stream. Idempotent: a no-op with nothing in flight. */
void region_store_abandon_write_column(RegionStore *store);

/* Drops obsolete records when they exceed half of the file: copies live
   records to a sibling temp file, validates it, then durably replaces. */
RegionStatus region_store_compact(RegionStore *store);

#endif
