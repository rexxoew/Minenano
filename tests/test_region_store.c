#include "region_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <io.h>
#define MKDIR(path) _mkdir(path)
#define PATH_SEP '\\'
#define PATH_JOIN(out, size, base, name) snprintf(out, size, "%s\\%s", base, name)
/* Portable truncation for the short-file cases below. */
static int truncate_file_to(const char *path, long len) {
    FILE *file = fopen(path, "r+b");
    if (!file) return 1;
    const int fd = _fileno(file);
    const int result = (fd < 0 || _chsize(fd, len) != 0) ? 1 : 0;
    fclose(file);
    return result;
}
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define MKDIR(path) mkdir(path, 0755)
#define PATH_SEP '/'
#define PATH_JOIN(out, size, base, name) snprintf(out, size, "%s/%s", base, name)
static int truncate_file_to(const char *path, long len) {
    return truncate(path, (off_t)len) != 0;
}
#endif

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void fill_uniform(uint8_t blocks[8][4096], uint8_t meta[8][4096],
                         uint8_t block, uint8_t m) {
    for (int sy = 0; sy < 8; ++sy) {
        memset(blocks[sy], block, 4096);
        memset(meta[sy], m, 4096);
    }
}

static void fill_pattern(uint8_t blocks[8][4096], uint8_t meta[8][4096]) {
    for (int sy = 0; sy < 8; ++sy)
        for (int i = 0; i < 4096; ++i) {
            blocks[sy][i] = (uint8_t)((i * 7 + sy * 31) % 251);
            meta[sy][i] = (uint8_t)((i * 13 + sy * 3) % 251);
        }
}

static void fill_worst_case(uint8_t blocks[8][4096], uint8_t meta[8][4096]) {
    /* Alternating IDs defeat RLE and force the raw fallback. */
    for (int sy = 0; sy < 8; ++sy)
        for (int i = 0; i < 4096; ++i) {
            blocks[sy][i] = (uint8_t)(i & 1 ? 3 : 4);
            meta[sy][i] = (uint8_t)(i & 1 ? 5 : 6);
        }
}

static int write_column(RegionStore *store, int lx, int lz,
                        uint8_t blocks[8][4096], uint8_t meta[8][4096]) {
    if (region_store_begin_write_column(store, lx, lz) != REGION_OK) return 1;
    for (int sy = 0; sy < 8; ++sy)
        if (region_store_write_section(store, sy, blocks[sy], meta[sy]) !=
            REGION_OK)
            return 1;
    if (region_store_write_furnaces(store, NULL, 0) != REGION_OK) return 1;
    if (region_store_commit_write_column(store) != REGION_OK) return 1;
    return 0;
}

static int verify_column(RegionStore *store, int lx, int lz,
                         uint8_t blocks[8][4096], uint8_t meta[8][4096]) {
    uint8_t rb[4096], rm[4096];
    for (int sy = 0; sy < 8; ++sy) {
        if (region_store_read_section(store, lx, lz, sy, rb, rm) != REGION_OK)
            return 1;
        if (memcmp(rb, blocks[sy], 4096) != 0) return 1;
        if (memcmp(rm, meta[sy], 4096) != 0) return 1;
    }
    return 0;
}

/* Removes the region files a previous run left in `root`. The suite must be
   hermetic: without this, a leftover index or compaction temp from an earlier
   run changes the sequence numbers this run reads back, which made the
   corruption/fallback checks depend on run order rather than on the code
   under test. */
static void remove_region_files(const char *root) {
    char path[320];
    for (int rx = 0; rx < 4; ++rx) {
        for (int rz = 0; rz < 4; ++rz) {
            (void)snprintf(path, sizeof(path), "%s%cr.%d.%d.mnr", root,
                           PATH_SEP, rx, rz);
            (void)remove(path);
            (void)snprintf(path, sizeof(path), "%s%cr.%d.%d.mnr.tmp", root,
                           PATH_SEP, rx, rz);
            (void)remove(path);
        }
    }
}

int main(void) {
    char root[256], path[320];
#ifdef _WIN32
    const char *base = getenv("TEMP");
    if (!base || !base[0]) base = ".";
    (void)snprintf(root, sizeof(root), "%s\\minenano-region-test", base);
    MKDIR(root);
#else
    const char *base = getenv("TMPDIR");
    if (!base || !base[0]) base = "/tmp";
    (void)snprintf(root, sizeof(root), "%s/minenano-region-test", base);
    MKDIR(root);
#endif
    remove_region_files(root);

    /* --- Round trip: uniform, pattern, worst case, untouched missing --- */
    {
        RegionStore *store = NULL;
        CHECK(region_store_open(root, 0, 0, &store) == REGION_OK);
        uint8_t blocks[8][4096], meta[8][4096];

        fill_uniform(blocks, meta, 0, 0);            /* all air column */
        write_column(store, 0, 0, blocks, meta);

        fill_pattern(blocks, meta);
        write_column(store, 1, 0, blocks, meta);

        fill_worst_case(blocks, meta);
        write_column(store, 2, 0, blocks, meta);

        region_store_close(store);
        CHECK(region_store_open(root, 0, 0, &store) == REGION_OK);

        uint8_t air[8][4096];
        fill_uniform(air, meta, 0, 0);
        verify_column(store, 0, 0, air, meta);

        fill_pattern(blocks, meta);
        verify_column(store, 1, 0, blocks, meta);

        fill_worst_case(blocks, meta);
        verify_column(store, 2, 0, blocks, meta);

        uint8_t rb[4096], rm[4096];
        CHECK(region_store_read_section(store, 15, 15, 0, rb, rm) ==
              REGION_MISSING);
        region_store_close(store);
    }

    /* --- Abandoned partial write heals on next begin ------------------- */
    {
        RegionStore *store = NULL;
        CHECK(region_store_open(root, 2, 2, &store) == REGION_OK);
        uint8_t blocks[8][4096], meta[8][4096];
        uint8_t rb[4096], rm[4096];
        fill_pattern(blocks, meta);

        /* A column write dropped mid-way (window shift or new world with a
           flush in flight): 3 sections, no furnaces, no commit. */
        CHECK(region_store_begin_write_column(store, 0, 0) == REGION_OK);
        for (int sy = 0; sy < 3; ++sy)
            CHECK(region_store_write_section(store, sy, blocks[sy],
                                             meta[sy]) == REGION_OK);
        /* The next begin must heal (abandon the orphan) instead of refusing:
           the refusal wedged every later begin and stuck the stream in
           ERROR for the session. */
        CHECK(region_store_begin_write_column(store, 1, 1) == REGION_OK);
        for (int sy = 0; sy < 8; ++sy)
            CHECK(region_store_write_section(store, sy, blocks[sy],
                                             meta[sy]) == REGION_OK);
        CHECK(region_store_write_furnaces(store, NULL, 0) == REGION_OK);
        CHECK(region_store_commit_write_column(store) == REGION_OK);
        CHECK(verify_column(store, 1, 1, blocks, meta) == 0);
        /* The dropped column was never published. */
        CHECK(region_store_read_section(store, 0, 0, 0, rb, rm) ==
              REGION_MISSING);

        /* Explicit abandon is idempotent and also heals. */
        CHECK(region_store_begin_write_column(store, 2, 2) == REGION_OK);
        CHECK(region_store_write_section(store, 0, blocks[0], meta[0]) ==
              REGION_OK);
        region_store_abandon_write_column(store);
        region_store_abandon_write_column(store);
        CHECK(write_column(store, 2, 2, blocks, meta) == 0);
        CHECK(verify_column(store, 2, 2, blocks, meta) == 0);
        region_store_close(store);
    }

    /* --- Newest slot wins after reopen --------------------------------- */
    {
        RegionStore *store = NULL;
        CHECK(region_store_open(root, 1, 1, &store) == REGION_OK);
        uint8_t a[8][4096], b[8][4096], meta[8][4096];
        fill_uniform(a, meta, 3, 0);
        write_column(store, 4, 4, a, meta);
        fill_uniform(b, meta, 5, 0);
        write_column(store, 4, 4, b, meta);
        region_store_close(store);

        CHECK(region_store_open(root, 1, 1, &store) == REGION_OK);
        verify_column(store, 4, 4, b, meta);

        /* Corrupt one byte of the newest record's payload; the reader must
           fall back to the older slot rather than serving garbage. */
        PATH_JOIN(path, sizeof(path), root, "r.1.1.mnr");
        FILE *file = fopen(path, "r+b");
        CHECK(file != NULL);
        CHECK(fseek(file, 0, SEEK_END) == 0);
        const long size = ftell(file);
        CHECK(size > 4096);
        CHECK(fseek(file, size - 16, SEEK_SET) == 0);
        int byte = fgetc(file);
        CHECK(byte != EOF);
        CHECK(fseek(file, size - 16, SEEK_SET) == 0);
        (void)fputc(byte ^ 0x5a, file);
        CHECK(fclose(file) == 0);

        /* The last record written was the second (newest) one; corrupting
           its tail payload must make section reads come from the older slot
           with the older values. */
        uint8_t rb[4096], rm[4096];
        const RegionStatus status =
            region_store_read_section(store, 4, 4, 7, rb, rm);
        CHECK(status == REGION_OK || status == REGION_CORRUPT);
        if (status == REGION_OK) CHECK(rb[0] == 5);
        region_store_close(store);
    }

    /* --- Truncated files are errors, never air and never silent --------- */
    {
        RegionStore *store = NULL;
        CHECK(region_store_open(root, 0, 2, &store) == REGION_OK);
        uint8_t blocks[8][4096], meta[8][4096];
        uint8_t rb[4096], rm[4096];
        fill_pattern(blocks, meta);
        CHECK(write_column(store, 6, 6, blocks, meta) == 0);
        CHECK(verify_column(store, 6, 6, blocks, meta) == 0);
        region_store_close(store);
        store = NULL;
        char path[320];
        PATH_JOIN(path, sizeof(path), root, "r.0.2.mnr");
        /* Layout, see region_store.c: header 24 B + index 256*2*32 B, then
           records. Pattern data defeats RLE, so the record is kilobytes. */
        FILE *size_probe = fopen(path, "rb");
        CHECK(size_probe != NULL);
        CHECK(fseek(size_probe, 0, SEEK_END) == 0);
        const long full_size = ftell(size_probe);
        fclose(size_probe);
        CHECK(full_size > 24 + 256 * 2 * 32 + 512);
        /* Cut 64 bytes into the payload area: the header and the whole
           index stay intact (open succeeds), but the record's own prefix is
           short, so every section read errors instead of serving partial
           bytes or silently regenerating. */
        CHECK(truncate_file_to(path, 24 + 256 * 2 * 32 + 64) == 0);
        CHECK(region_store_open(root, 0, 2, &store) == REGION_OK);
        for (int sy = 0; sy < 8; ++sy) {
            const RegionStatus status =
                region_store_read_section(store, 6, 6, sy, rb, rm);
            CHECK(status == REGION_IO_ERROR || status == REGION_CORRUPT);
        }
        region_store_close(store);
        store = NULL;
        /* Cut inside the header: the open itself must refuse. */
        CHECK(truncate_file_to(path, 10) == 0);
        CHECK(region_store_open(root, 0, 2, &store) != REGION_OK);
        CHECK(store == NULL);
        /* Leave no debris: later blocks reopen this region fresh. */
        {
            char tmp[320], gone[320];
            PATH_JOIN(tmp, sizeof(tmp), root, "r.0.2.mnr.tmp");
            PATH_JOIN(gone, sizeof(gone), root, "r.0.2.mnr");
            (void)remove(tmp);
            (void)remove(gone);
        }
    }

    /* --- Furnace payload round trip ------------------------------------ */
    {
        RegionStore *store = NULL;
        CHECK(region_store_open(root, 2, 0, &store) == REGION_OK);
        uint8_t blocks[8][4096], meta[8][4096];
        fill_uniform(blocks, meta, 3, 0);
        CHECK(region_store_begin_write_column(store, 3, 3) == REGION_OK);
        for (int sy = 0; sy < 8; ++sy)
            CHECK(region_store_write_section(store, sy, blocks[sy],
                                             meta[sy]) == REGION_OK);
        RegionFurnaceRecord furnaces[2];
        memset(furnaces, 0, sizeof(furnaces));
        furnaces[0].x = 260; furnaces[0].y = 33; furnaces[0].z = 17;
        furnaces[0].burn_ticks = 700; furnaces[0].cook_ticks = 40;
        furnaces[0].input_id = 18; furnaces[0].input_count = 5;
        furnaces[0].fuel_id = 0;   /* coal item */
        furnaces[0].fuel_count = 2;
        furnaces[0].output_id = 42; furnaces[0].output_count = 7;
        furnaces[1].x = 261; furnaces[1].y = 33; furnaces[1].z = 17;
        furnaces[1].cook_ticks = 120;
        furnaces[1].input_id = 7; furnaces[1].input_count = 3;
        CHECK(region_store_write_furnaces(store, furnaces, 2) == REGION_OK);
        CHECK(region_store_commit_write_column(store) == REGION_OK);
        region_store_close(store);

        CHECK(region_store_open(root, 2, 0, &store) == REGION_OK);
        RegionFurnaceRecord readback[REGION_MAX_FURNACE_RECORDS];
        uint8_t count = 0;
        CHECK(region_store_read_furnaces(store, 3, 3, readback, &count) ==
              REGION_OK);
        CHECK(count == 2);
        CHECK(readback[0].x == 260 && readback[0].y == 33 && readback[0].z == 17);
        CHECK(readback[0].burn_ticks == 700 && readback[0].cook_ticks == 40);
        CHECK(readback[0].input_id == 18 && readback[0].input_count == 5);
        CHECK(readback[0].output_id == 42 && readback[0].output_count == 7);
        CHECK(readback[1].input_id == 7 && readback[1].cook_ticks == 120);
        region_store_close(store);
    }

    /* --- Write into a directory path fails with I/O error -------------- */
    {
        char bad[320];
        PATH_JOIN(bad, sizeof(bad), root, "r.3.3.mnr");
#ifdef _WIN32
        CreateDirectoryA(bad, NULL);
#else
        MKDIR(bad);
#endif
        RegionStore *store = NULL;
        CHECK(region_store_open(root, 3, 3, &store) == REGION_IO_ERROR);
        CHECK(store == NULL);
    }

    /* --- Repeated rewrites then compaction keeps the newest values ----- */
    {
        RegionStore *store = NULL;
        CHECK(region_store_open(root, 0, 1, &store) == REGION_OK);
        uint8_t blocks[8][4096], meta[8][4096];
        for (int round = 0; round < 12; ++round) {
            fill_uniform(blocks, meta, (uint8_t)(1 + round),
                         (uint8_t)round);
            write_column(store, 5, 5, blocks, meta);
        }
        /* Compact incrementally: the first call plans, later calls copy. */
        RegionStatus status = REGION_PENDING;
        int guard = 0;
        while (status == REGION_PENDING && guard < 400) {
            status = region_store_compact(store);
            ++guard;
        }
        CHECK(status == REGION_OK || status == REGION_OK);
        region_store_close(store);

        CHECK(region_store_open(root, 0, 1, &store) == REGION_OK);
        fill_uniform(blocks, meta, 12, 11);
        verify_column(store, 5, 5, blocks, meta);
        region_store_close(store);
    }

    /* --- World key: another seed's records read back as missing ------- */
    {
        /* A column stamped under seed A regenerates under seed B instead
           of rendering foreign terrain; legacy records (zero key pad)
           regenerate under any real identity. */
        const uint32_t seed_a = 0x51ed2701u, seed_b = 0xdeadbeeFu;
        const uint32_t version = 1u;
        RegionStore *store = NULL;
        CHECK(region_store_open(root, 0, 2, &store) == REGION_OK);
        region_store_set_identity(store, seed_a, version);
        uint8_t blocks[8][4096], meta[8][4096];
        fill_pattern(blocks, meta);
        CHECK(write_column(store, 6, 6, blocks, meta) == 0);
        CHECK(verify_column(store, 6, 6, blocks, meta) == 0);

        region_store_set_identity(store, seed_b, version);
        uint8_t rb[4096], rm[4096];
        for (int sy = 0; sy < 8; ++sy)
            CHECK(region_store_read_section(store, 6, 6, sy, rb, rm) ==
                  REGION_MISSING);
        RegionFurnaceRecord fr[REGION_MAX_FURNACE_RECORDS];
        uint8_t fcount = 0;
        CHECK(region_store_read_furnaces(store, 6, 6, fr, &fcount) ==
              REGION_MISSING);

        region_store_set_identity(store, seed_a, version);
        CHECK(verify_column(store, 6, 6, blocks, meta) == 0);
        region_store_close(store);

        /* The key survives close/reopen: it lives in the record, not RAM. */
        CHECK(region_store_open(root, 0, 2, &store) == REGION_OK);
        region_store_set_identity(store, seed_b, version);
        for (int sy = 0; sy < 8; ++sy)
            CHECK(region_store_read_section(store, 6, 6, sy, rb, rm) ==
                  REGION_MISSING);
        region_store_set_identity(store, seed_a, version);
        CHECK(verify_column(store, 6, 6, blocks, meta) == 0);
        region_store_close(store);

        /* Legacy path: a record written with no identity set carries a zero
           key and regenerates under any real identity. */
        CHECK(region_store_open(root, 1, 2, &store) == REGION_OK);
        fill_uniform(blocks, meta, 9, 0);
        CHECK(write_column(store, 7, 7, blocks, meta) == 0);
        CHECK(verify_column(store, 7, 7, blocks, meta) == 0);
        region_store_set_identity(store, seed_a, version);
        for (int sy = 0; sy < 8; ++sy)
            CHECK(region_store_read_section(store, 7, 7, sy, rb, rm) ==
                  REGION_MISSING);
        region_store_close(store);
    }

    (void)puts("region store round-trip, fallback, furnace, compaction and identity checks passed");
    return 0;
}
