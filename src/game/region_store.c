#include "region_store.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

/* ------------------------------------------------------------------------- */
/* On-disk layout (all fields explicitly little-endian)                      */
/*                                                                           */
/*   header  : "MNRG" ver u32 rx i32 rz i32 index_crc u32 pad u32  (24 B)    */
/*   index   : 256 entries x 2 slots x 32 B                        (16 KiB)  */
/*   payload : appended column records                                      */
/*                                                                           */
/*   index slot : seq u32, offset u64, length u32, flags u32,                */
/*                record_crc u32, slot_crc u32                               */
/*                                                                           */
/*   record  : "MNRC" lx u8 lz u8 pad u16, 8 x {off u32 len u32 crc u32},    */
/*             furnace_off u32 furnace_len u32, seed u32, gen_version u32,   */
/*             then encoded sections and the furnace payload. record_crc in  */
/*             the index covers the fixed directory prefix, key included,   */
/*             so a record stamped by another seed can never validate as    */
/*             this world's data.                                           */
/* ------------------------------------------------------------------------- */

#define REGION_HEADER_SIZE 24
#define REGION_INDEX_SIZE (256 * 2 * 32)
#define REGION_INDEX_OFFSET REGION_HEADER_SIZE
#define REGION_PAYLOAD_OFFSET (REGION_HEADER_SIZE + REGION_INDEX_SIZE)
#define REGION_RECORD_PREFIX 120
/* On-disk size of one furnace record. The struct has output_id/output_count,
   so the record must carry them too: dropping them on write and zeroing them
   on read would silently lose a smelted stack across a save/load. The two pad
   bytes keep each record a fixed 4-byte multiple for the payload stride. */
#define REGION_FURNACE_RECORD_BYTES 24
#define REGION_INDEX_MAGIC 0x47524e4du /* "MNRG" little-endian */
#define REGION_RECORD_MAGIC 0x43524e4du /* "MNRC" little-endian */
#define REGION_FORMAT_VERSION 1u

struct RegionStore {
    FILE *file;
    int region_x, region_z;
    char path[512];
    /* Expected record key. Unset ({0,0}, key_set==0) accepts every record;
       set via region_store_set_identity, stamped on write and enforced on
       read so another seed's columns regenerate instead of rendering. */
    uint32_t key_seed;
    uint32_t key_version;
    int key_set;
    /* Decoded index: [entry][slot]. seq==0 marks an empty slot. */
    uint32_t slot_seq[256][2];
    uint64_t slot_offset[256][2];
    uint32_t slot_length[256][2];
    uint32_t slot_flags[256][2];
    uint32_t slot_record_crc[256][2];
    /* Per-session directory validation cache for the winning slot. */
    /* Incremental write state. */
    struct {
        int active;
        int local_x, local_z;
        long record_offset;
        uint32_t section_offset[REGION_SECTIONS_PER_COLUMN];
        uint32_t section_length[REGION_SECTIONS_PER_COLUMN];
        uint32_t section_crc[REGION_SECTIONS_PER_COLUMN];
        int sections_written;
        RegionFurnaceRecord furnaces[REGION_MAX_FURNACE_RECORDS];
        uint8_t furnace_count;
        long furnace_offset;
        uint32_t furnace_length;
    } write;
    /* Incremental compaction state. */
    struct {
        int active;
        FILE *tmp;
        char tmp_path[512 + 8];
        int next_entry;
        uint32_t next_offset;
        /* New index being built in RAM. */
        uint32_t seq[256][2];
        uint64_t off[256][2];
        uint32_t len[256][2];
        uint32_t flags[256][2];
        uint32_t crc[256][2];
    } compact;
    /* I/O accounting (see region_store.h). Drained by the owner, never reset
       internally, so closes/switches must drain first. */
    RegionIoStats io;
};

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static uint32_t fnv1a(const uint8_t *data, size_t length) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; ++i) hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

static int write_u32(FILE *file, uint32_t value) {
    const uint8_t bytes[4] = {(uint8_t)(value & 0xffu),
                              (uint8_t)((value >> 8) & 0xffu),
                              (uint8_t)((value >> 16) & 0xffu),
                              (uint8_t)((value >> 24) & 0xffu)};
    return fwrite(bytes, 1, 4, file) == 4;
}

static int write_u64(FILE *file, uint64_t value) {
    uint8_t bytes[8];
    for (int i = 0; i < 8; ++i) bytes[i] = (uint8_t)((value >> (8 * i)) & 0xffu);
    return fwrite(bytes, 1, 8, file) == 8;
}

#ifdef _WIN32
/* windows.h and io.h already included above. */
static uint64_t io_now_ns(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER count;
    if (!freq.QuadPart && !QueryPerformanceFrequency(&freq)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds = (uint64_t)(count.QuadPart / freq.QuadPart);
    const uint64_t remainder = (uint64_t)(count.QuadPart % freq.QuadPart);
    return seconds * 1000000000u + remainder * 1000000000u /
           (uint64_t)freq.QuadPart;
}
#else
#include <time.h>
static uint64_t io_now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull +
           (uint64_t)value.tv_nsec;
}
#endif

static void io_note(RegionIoStats *io, int kind, uint64_t ns) {
    if (kind == 0) {
        io->read_ns += ns;
        ++io->reads;
    } else if (kind == 1) {
        io->write_ns += ns;
        ++io->writes;
    } else if (kind == 2) {
        io->fsync_ns += ns;
        ++io->fsyncs;
    } else {
        io->open_ns += ns;
        ++io->opens;
    }
    if (ns > io->max_stall_ns) {
        io->max_stall_ns = ns;
        io->max_stall_kind = kind;
    }
}

static int sync_file(RegionStore *store, FILE *file) {
    const uint64_t t0 = io_now_ns();
    if (fflush(file) != 0) return 0;
#ifdef _WIN32
    const int ok = _commit(_fileno(file)) == 0;
#else
    const int ok = fsync(fileno(file)) == 0;
#endif
    if (store) io_note(&store->io, 2, io_now_ns() - t0);
    return ok;
}

static int file_size(FILE *file, long *out) {
    if (fseek(file, 0, SEEK_END) != 0) return 0;
    const long size = ftell(file);
    if (size < 0) return 0;
    *out = size;
    return 1;
}

static void varint_encode(uint8_t *out, size_t *length, uint32_t value) {
    do {
        uint8_t byte = (uint8_t)(value & 0x7fu);
        value >>= 7;
        if (value) byte |= 0x80u;
        out[(*length)++] = byte;
    } while (value);
}

static int varint_decode(const uint8_t *data, size_t size, size_t *offset,
                         uint32_t *out) {
    uint32_t value = 0;
    int shift = 0;
    for (;;) {
        if (*offset >= size) return 0;
        const uint8_t byte = data[(*offset)++];
        value |= (uint32_t)(byte & 0x7fu) << shift;
        if (!(byte & 0x80u)) break;
        shift += 7;
        if (shift > 21) return 0;
    }
    *out = value;
    return 1;
}

/* RLE for one 4096-byte plane: 0x00 escape + value + varint run for runs,
   a literal byte for single values (mirrors the save-format encoder). */
static size_t rle_encode(const uint8_t *data, size_t count, uint8_t *out,
                         size_t out_capacity) {
    size_t in = 0, out_length = 0;
    while (in < count) {
        const uint8_t value = data[in];
        uint32_t run = 1;
        while (in + run < count && data[in + run] == value && run < 0xFFFFFFu)
            ++run;
        if (run == 1 && value != 0) {
            if (out_length + 1 > out_capacity) return 0;
            out[out_length++] = value;
        } else {
            if (out_length + 2 > out_capacity) return 0;
            out[out_length++] = 0x00;
            out[out_length++] = value;
            uint8_t varint[5];
            size_t varint_length = 0;
            varint_encode(varint, &varint_length, run);
            if (out_length + varint_length > out_capacity) return 0;
            memcpy(out + out_length, varint, varint_length);
            out_length += varint_length;
        }
        in += run;
    }
    return out_length;
}

static int rle_decode(const uint8_t *data, size_t size, uint8_t *out,
                      size_t count) {
    size_t in = 0, out_length = 0;
    while (out_length < count) {
        if (in >= size) return 0;
        const uint8_t header = data[in++];
        uint8_t value;
        uint32_t run;
        if (header == 0x00) {
            if (in >= size) return 0;
            value = data[in++];
            if (!varint_decode(data, size, &in, &run)) return 0;
        } else {
            value = header;
            run = 1;
        }
        if (run == 0 || (size_t)run > count - out_length) return 0;
        memset(out + out_length, value, run);
        out_length += run;
    }
    return in == size;
}

/* Encodes one section (blocks + meta). Codec byte: 1 uniform, 2 RLE, 3 raw. */
static size_t section_encode(const uint8_t *blocks, const uint8_t *meta,
                             uint8_t *out, size_t out_capacity) {
    if (out_capacity < 2) return 0;
    uint8_t uniform_blocks = blocks[0], uniform_meta = meta[0];
    int uniform = 1;
    for (int i = 1; i < REGION_SECTION_BLOCKS; ++i) {
        if (blocks[i] != uniform_blocks || meta[i] != uniform_meta) {
            uniform = 0;
            break;
        }
    }
    if (uniform) {
        out[0] = 1;
        out[1] = uniform_blocks;
        out[2] = uniform_meta;
        return 3;
    }
    /* Two disjoint halves: each plane may expand up to its raw size plus
       varint overhead, so give each half its own guarded space. */
    const size_t half = (size_t)REGION_SECTION_BLOCKS * 2 + 16;
    uint8_t *scratch = (uint8_t *)malloc(half * 2);
    if (!scratch) {
        /* Fall back to raw rather than failing the write. */
        if (out_capacity < 1 + (size_t)REGION_SECTION_BLOCKS * 2) return 0;
        out[0] = 3;
        memcpy(out + 1, blocks, REGION_SECTION_BLOCKS);
        memcpy(out + 1 + REGION_SECTION_BLOCKS, meta, REGION_SECTION_BLOCKS);
        return 1 + (size_t)REGION_SECTION_BLOCKS * 2;
    }
    uint8_t *const blocks_scratch = scratch;
    uint8_t *const meta_scratch = scratch + half;
    const size_t blocks_encoded =
        rle_encode(blocks, REGION_SECTION_BLOCKS, blocks_scratch, half - 16);
    size_t meta_encoded = 0;
    if (blocks_encoded > 0)
        meta_encoded = rle_encode(meta, REGION_SECTION_BLOCKS,
                                  meta_scratch, half - 16);
    const size_t encoded_total =
        1 + 8 + blocks_encoded + 8 + meta_encoded;
    if (blocks_encoded > 0 && meta_encoded > 0 &&
        encoded_total < (size_t)REGION_SECTION_BLOCKS * 2 &&
        encoded_total + 1 <= out_capacity) {
        size_t offset = 0;
        out[offset++] = 2;
        uint8_t varint[5];
        size_t varint_length = 0;
        varint_encode(varint, &varint_length, (uint32_t)blocks_encoded);
        memcpy(out + offset, varint, varint_length);
        offset += varint_length;
        memcpy(out + offset, blocks_scratch, blocks_encoded);
        offset += blocks_encoded;
        varint_length = 0;
        varint_encode(varint, &varint_length, (uint32_t)meta_encoded);
        memcpy(out + offset, varint, varint_length);
        offset += varint_length;
        memcpy(out + offset, meta_scratch, meta_encoded);
        offset += meta_encoded;
        free(scratch);
        return offset;
    }
    free(scratch);
    if (out_capacity < 1 + (size_t)REGION_SECTION_BLOCKS * 2) return 0;
    out[0] = 3;
    memcpy(out + 1, blocks, REGION_SECTION_BLOCKS);
    memcpy(out + 1 + REGION_SECTION_BLOCKS, meta, REGION_SECTION_BLOCKS);
    return 1 + (size_t)REGION_SECTION_BLOCKS * 2;
}

static int section_decode(const uint8_t *data, size_t size, uint8_t *blocks,
                          uint8_t *meta) {
    if (size < 1) return 0;
    const uint8_t codec = data[0];
    if (codec == 1) {
        if (size < 3) return 0;
        memset(blocks, data[1], REGION_SECTION_BLOCKS);
        memset(meta, data[2], REGION_SECTION_BLOCKS);
        return 1;
    }
    if (codec == 3) {
        if (size < 1 + (size_t)REGION_SECTION_BLOCKS * 2) return 0;
        memcpy(blocks, data + 1, REGION_SECTION_BLOCKS);
        memcpy(meta, data + 1 + REGION_SECTION_BLOCKS, REGION_SECTION_BLOCKS);
        return 1;
    }
    if (codec != 2) return 0;
    size_t offset = 1;
    uint32_t blocks_length = 0, meta_length = 0;
    if (!varint_decode(data, size, &offset, &blocks_length)) return 0;
    if (offset + blocks_length > size) return 0;
    const size_t half = (size_t)REGION_SECTION_BLOCKS * 2 + 16;
    uint8_t *scratch = (uint8_t *)malloc(half * 2);
    if (!scratch) return 0;
    uint8_t *const blocks_scratch = scratch;
    uint8_t *const meta_scratch = scratch + half;
    const int blocks_ok =
        rle_decode(data + offset, blocks_length, blocks_scratch,
                   REGION_SECTION_BLOCKS);
    offset += blocks_length;
    int meta_ok = 0;
    if (blocks_ok && varint_decode(data, size, &offset, &meta_length) &&
        offset + meta_length <= size)
        meta_ok = rle_decode(data + offset, meta_length, meta_scratch,
                             REGION_SECTION_BLOCKS);
    if (blocks_ok && meta_ok) {
        memcpy(blocks, blocks_scratch, REGION_SECTION_BLOCKS);
        memcpy(meta, meta_scratch, REGION_SECTION_BLOCKS);
    }
    free(scratch);
    return blocks_ok && meta_ok;
}

/* ------------------------------------------------------------------------- */
/* Index helpers                                                             */
/* ------------------------------------------------------------------------- */

static int entry_coords_valid(int local_x, int local_z) {
    return local_x >= 0 && local_x < REGION_CHUNKS && local_z >= 0 &&
           local_z < REGION_CHUNKS;
}

static int entry_index(int local_x, int local_z) {
    return local_z * REGION_CHUNKS + local_x;
}

/* Selects the valid slot with the highest sequence. Slot validity was
   established by slot checksum at load time and by the commit path at
   runtime, so only the sequence comparison matters here. */
static int winning_slot(const RegionStore *store, int entry) {
    int best = -1;
    uint32_t best_sequence = 0;
    for (int slot = 0; slot < 2; ++slot) {
        const uint32_t sequence = store->slot_seq[entry][slot];
        if (sequence == 0) continue;
        if (sequence > best_sequence) {
            best_sequence = sequence;
            best = slot;
        }
    }
    return best;
}

static uint32_t slot_crc_of(uint32_t sequence, uint64_t offset, uint32_t length,
                            uint32_t flags, uint32_t record_crc) {
    /* Exactly the 24 bytes of a slot: seq(4) + offset(8) + length(4) +
       flags(4) + record_crc(4). The buffer must be this size and no larger:
       an oversized buffer would hash its tail, and only 24 bytes are written,
       so the extra bytes would be uninitialized — the write and the read
       would then agree or not depending on what the optimizer left on the
       stack, which made slot validation non-deterministic (the -O0 build read
       every slot as invalid). */
    uint8_t bytes[24];
    size_t at = 0;
    memcpy(bytes + at, &sequence, 4); at += 4;
    memcpy(bytes + at, &offset, 8); at += 8;
    memcpy(bytes + at, &length, 4); at += 4;
    memcpy(bytes + at, &flags, 4); at += 4;
    memcpy(bytes + at, &record_crc, 4); at += 4;
    return fnv1a(bytes, sizeof(bytes));
}

static int write_index_slot(FILE *file, int entry, int slot, uint32_t sequence,
                            uint64_t offset, uint32_t length, uint32_t flags,
                            uint32_t record_crc) {
    const long slot_offset = REGION_INDEX_OFFSET +
                             (long)entry * 64 + slot * 32;
    if (fseek(file, slot_offset, SEEK_SET) != 0) return 0;
    if (!write_u32(file, sequence) || !write_u64(file, offset) ||
        !write_u32(file, length) || !write_u32(file, flags) ||
        !write_u32(file, record_crc) ||
        !write_u32(file, slot_crc_of(sequence, offset, length, flags,
                                     record_crc)))
        return 0;
    return 1;
}

/* Reads the whole index, validating slot checksums. */
static RegionStatus load_index(RegionStore *store) {
    uint8_t index[REGION_INDEX_SIZE];
    if (fseek(store->file, REGION_INDEX_OFFSET, SEEK_SET) != 0)
        return REGION_IO_ERROR;
    if (fread(index, 1, sizeof(index), store->file) != sizeof(index))
        return REGION_IO_ERROR;
    for (int entry = 0; entry < 256; ++entry) {
        for (int slot = 0; slot < 2; ++slot) {
            const uint8_t *at = index + (size_t)entry * 64 + slot * 32;
            uint32_t sequence, length, flags, record_crc, slot_crc;
            uint64_t offset;
            memcpy(&sequence, at, 4);
            memcpy(&offset, at + 4, 8);
            memcpy(&length, at + 12, 4);
            memcpy(&flags, at + 16, 4);
            memcpy(&record_crc, at + 20, 4);
            memcpy(&slot_crc, at + 24, 4);
            if (sequence == 0) continue;
            if (slot_crc != slot_crc_of(sequence, offset, length, flags,
                                        record_crc)) {
                /* Interrupted slot write: treat as absent. */
                continue;
            }
            store->slot_seq[entry][slot] = sequence;
            store->slot_offset[entry][slot] = offset;
            store->slot_length[entry][slot] = length;
            store->slot_flags[entry][slot] = flags;
            store->slot_record_crc[entry][slot] = record_crc;
        }
    }
    return REGION_OK;
}

/* Validates a record directory against the indexed CRC of its own slot. */
static int record_directory_valid(RegionStore *store, int entry, int slot,
                                  uint8_t prefix[REGION_RECORD_PREFIX]) {
    return fnv1a(prefix, REGION_RECORD_PREFIX) ==
           store->slot_record_crc[entry][slot];
}

/* ------------------------------------------------------------------------- */
/* Open / close                                                              */
/* ------------------------------------------------------------------------- */

RegionStatus region_store_open(const char *save_root, int region_x,
                               int region_z, RegionStore **out) {
    if (!save_root || !save_root[0] || !out || region_x < 0 ||
        region_x >= WORLD_REGIONS_X || region_z < 0 ||
        region_z >= WORLD_REGIONS_Z)
        return REGION_INVALID;
    RegionStore *store = (RegionStore *)calloc(1, sizeof(RegionStore));
    if (!store) return REGION_IO_ERROR;
    store->region_x = region_x;
    store->region_z = region_z;
    const int path_length =
        snprintf(store->path, sizeof(store->path), "%s/r.%d.%d.mnr", save_root,
                 region_x, region_z);
    if (path_length < 0 || path_length >= (int)sizeof(store->path)) {
        free(store);
        return REGION_INVALID;
    }
    store->file = fopen(store->path, "r+b");
    if (!store->file) {
        /* New region: create with a zeroed index, synced before first use. */
        store->file = fopen(store->path, "w+b");
        if (!store->file) {
            free(store);
            return REGION_IO_ERROR;
        }
        uint8_t header[REGION_HEADER_SIZE] = {0};
        const uint32_t magic = REGION_INDEX_MAGIC;
        const uint32_t version = REGION_FORMAT_VERSION;
        memcpy(header, &magic, 4);
        memcpy(header + 4, &version, 4);
        memcpy(header + 8, &region_x, 4);
        memcpy(header + 12, &region_z, 4);
        uint8_t zero_index[REGION_INDEX_SIZE] = {0};
        const uint32_t index_crc =
            fnv1a(zero_index, REGION_INDEX_SIZE);
        memcpy(header + 16, &index_crc, 4);
        int ok = fwrite(header, 1, sizeof(header), store->file) ==
                 sizeof(header) &&
                 fwrite(zero_index, 1, sizeof(zero_index), store->file) ==
                     sizeof(zero_index);
        if (ok) ok = sync_file(store, store->file);
        if (!ok) {
            fclose(store->file);
            (void)remove(store->path);
            free(store);
            return REGION_IO_ERROR;
        }
        *out = store;
        return REGION_OK;
    }
    /* Existing file: validate the header. */
    uint8_t header[REGION_HEADER_SIZE];
    if (fread(header, 1, sizeof(header), store->file) != sizeof(header)) {
        fclose(store->file);
        free(store);
        return REGION_IO_ERROR;
    }
    uint32_t magic = 0, version = 0, header_rx = 0, header_rz = 0;
    memcpy(&magic, header, 4);
    memcpy(&version, header + 4, 4);
    memcpy(&header_rx, header + 8, 4);
    memcpy(&header_rz, header + 12, 4);
    if (magic != REGION_INDEX_MAGIC || version != REGION_FORMAT_VERSION ||
        (int)header_rx != region_x || (int)header_rz != region_z) {
        fclose(store->file);
        free(store);
        return REGION_CORRUPT;
    }
    const RegionStatus index_status = load_index(store);
    if (index_status != REGION_OK) {
        fclose(store->file);
        free(store);
        return index_status;
    }
    *out = store;
    return REGION_OK;
}

void region_store_drain_io_stats(RegionStore *store, RegionIoStats *acc) {
    if (!store || !acc) return;
    acc->read_ns += store->io.read_ns;
    acc->write_ns += store->io.write_ns;
    acc->fsync_ns += store->io.fsync_ns;
    acc->open_ns += store->io.open_ns;
    acc->reads += store->io.reads;
    acc->writes += store->io.writes;
    acc->fsyncs += store->io.fsyncs;
    acc->opens += store->io.opens;
    if (store->io.max_stall_ns > acc->max_stall_ns) {
        acc->max_stall_ns = store->io.max_stall_ns;
        acc->max_stall_kind = store->io.max_stall_kind;
    }
    memset(&store->io, 0, sizeof(store->io));
}

void region_store_close(RegionStore *store) {
    if (!store) return;
    if (store->compact.active && store->compact.tmp) {
        fclose(store->compact.tmp);
        (void)remove(store->compact.tmp_path);
    }
    if (store->file) fclose(store->file);
    free(store);
}

void region_store_set_identity(RegionStore *store, uint32_t seed,
                               uint32_t version) {
    if (!store) return;
    store->key_seed = seed;
    store->key_version = version;
    store->key_set = 1;
}

/* ------------------------------------------------------------------------- */
/* Reading                                                                   */
/* ------------------------------------------------------------------------- */

RegionStatus region_store_read_section(RegionStore *store, int local_x,
                                       int local_z, int section_y,
                                       uint8_t *blocks, uint8_t *meta) {
    if (!store || !store->file || !blocks || !meta ||
        !entry_coords_valid(local_x, local_z) ||
        section_y < 0 || section_y >= REGION_SECTIONS_PER_COLUMN)
        return REGION_INVALID;
    const int entry = entry_index(local_x, local_z);
    const int slot = winning_slot(store, entry);
    if (slot < 0) return REGION_MISSING;
    const long record_offset = (long)store->slot_offset[entry][slot];
    const uint32_t record_length = store->slot_length[entry][slot];
    if (record_offset < REGION_PAYLOAD_OFFSET || record_length < REGION_RECORD_PREFIX)
        return REGION_CORRUPT;
    uint8_t prefix[REGION_RECORD_PREFIX];
    if (fseek(store->file, record_offset, SEEK_SET) != 0 ||
        fread(prefix, 1, sizeof(prefix), store->file) != sizeof(prefix))
        return REGION_IO_ERROR;
    uint32_t record_magic = 0;
    memcpy(&record_magic, prefix, 4);
    if (record_magic != REGION_RECORD_MAGIC || prefix[4] != (uint8_t)local_x ||
        prefix[5] != (uint8_t)local_z)
        return REGION_CORRUPT;
    if (!record_directory_valid(store, entry, slot, prefix))
        return REGION_CORRUPT;
    /* Another seed's (or another generator's) column: not corruption, just
       not this world. Report it missing so the caller regenerates from the
       current seed instead of rendering shifted terrain. Legacy records
       (zeroed key pad) always take this path under a real identity. */
    if (store->key_set) {
        uint32_t record_seed = 0, record_version = 0;
        memcpy(&record_seed, prefix + 112, 4);
        memcpy(&record_version, prefix + 116, 4);
        if (record_seed != store->key_seed ||
            record_version != store->key_version)
            return REGION_MISSING;
    }
    uint32_t section_offset = 0, section_length = 0, section_crc = 0;
    const int dir_at = 8 + section_y * 12;
    memcpy(&section_offset, prefix + dir_at, 4);
    memcpy(&section_length, prefix + dir_at + 4, 4);
    memcpy(&section_crc, prefix + dir_at + 8, 4);
    if (section_offset < REGION_RECORD_PREFIX ||
        (uint64_t)section_offset + section_length > record_length ||
        section_length == 0)
        return REGION_CORRUPT;
    uint8_t *payload = (uint8_t *)malloc(section_length);
    if (!payload) return REGION_IO_ERROR;
    if (fseek(store->file, record_offset + (long)section_offset, SEEK_SET) !=
            0 ||
        fread(payload, 1, section_length, store->file) != section_length) {
        free(payload);
        return REGION_IO_ERROR;
    }
    if (fnv1a(payload, section_length) != section_crc) {
        /* The newer slot may reference a damaged section: fall back to the
           older valid slot once before reporting corruption. */
        free(payload);
        const int older = 1 - slot;
        if (store->slot_seq[entry][older] != 0 &&
            store->slot_seq[entry][older] < store->slot_seq[entry][slot]) {
            store->slot_seq[entry][slot] = 0; /* demote the damaged slot */
            return region_store_read_section(store, local_x, local_z,
                                             section_y, blocks, meta);
        }
        return REGION_CORRUPT;
    }
    const int decoded = section_decode(payload, section_length, blocks, meta);
    free(payload);
    return decoded ? REGION_OK : REGION_CORRUPT;
}

RegionStatus region_store_read_furnaces(RegionStore *store, int local_x,
                                        int local_z, RegionFurnaceRecord *out,
                                        uint8_t *out_count) {
    if (!store || !store->file || !out_count ||
        !entry_coords_valid(local_x, local_z))
        return REGION_INVALID;
    const int entry = entry_index(local_x, local_z);
    const int slot = winning_slot(store, entry);
    if (slot < 0) return REGION_MISSING;
    const long record_offset = (long)store->slot_offset[entry][slot];
    const uint32_t record_length = store->slot_length[entry][slot];
    if (record_offset < REGION_PAYLOAD_OFFSET || record_length < REGION_RECORD_PREFIX)
        return REGION_CORRUPT;
    uint8_t prefix[REGION_RECORD_PREFIX];
    if (fseek(store->file, record_offset, SEEK_SET) != 0 ||
        fread(prefix, 1, sizeof(prefix), store->file) != sizeof(prefix))
        return REGION_IO_ERROR;
    uint32_t record_magic = 0;
    memcpy(&record_magic, prefix, 4);
    if (record_magic != REGION_RECORD_MAGIC || prefix[4] != (uint8_t)local_x ||
        prefix[5] != (uint8_t)local_z)
        return REGION_CORRUPT;
    if (!record_directory_valid(store, entry, slot, prefix))
        return REGION_CORRUPT;
    /* Same world key as section reads: another seed's furnaces belong to
       another world's machines. */
    if (store->key_set) {
        uint32_t record_seed = 0, record_version = 0;
        memcpy(&record_seed, prefix + 112, 4);
        memcpy(&record_version, prefix + 116, 4);
        if (record_seed != store->key_seed ||
            record_version != store->key_version)
            return REGION_MISSING;
    }
    uint32_t furnace_offset = 0, furnace_length = 0;
    memcpy(&furnace_offset, prefix + 8 + 96, 4);
    memcpy(&furnace_length, prefix + 8 + 96 + 4, 4);
    if (furnace_length == 0) {
        *out_count = 0;
        return REGION_OK;
    }
    if (furnace_offset < REGION_RECORD_PREFIX ||
        (uint64_t)furnace_offset + furnace_length > record_length)
        return REGION_CORRUPT;
    uint8_t *payload = (uint8_t *)malloc(furnace_length);
    if (!payload) return REGION_IO_ERROR;
    if (fseek(store->file, record_offset + (long)furnace_offset, SEEK_SET) !=
            0 ||
        fread(payload, 1, furnace_length, store->file) != furnace_length) {
        free(payload);
        return REGION_IO_ERROR;
    }
    RegionStatus status = REGION_OK;
    if (furnace_length < 1 ||
        (furnace_length - 1) / REGION_FURNACE_RECORD_BYTES != payload[0] ||
        payload[0] > REGION_MAX_FURNACE_RECORDS) {
        status = REGION_CORRUPT;
    } else {
        const uint8_t count = payload[0];
        for (uint8_t i = 0; i < count && status == REGION_OK; ++i) {
            const uint8_t *at = payload + 1 + (size_t)i * REGION_FURNACE_RECORD_BYTES;
            RegionFurnaceRecord *record = &out[i];
            memcpy(&record->x, at, 4);
            memcpy(&record->y, at + 4, 4);
            memcpy(&record->z, at + 8, 4);
            memcpy(&record->burn_ticks, at + 12, 2);
            memcpy(&record->cook_ticks, at + 14, 2);
            record->input_id = at[16];
            record->input_count = at[17];
            record->fuel_id = at[18];
            record->fuel_count = at[19];
            record->output_id = at[20];
            record->output_count = at[21];
            /* at[22] and at[23] are padding, ignored. */
        }
        *out_count = payload[0];
    }
    free(payload);
    return status;
}

/* ------------------------------------------------------------------------- */
/* Incremental column write                                                  */
/* ------------------------------------------------------------------------- */

RegionStatus region_store_begin_write_column(RegionStore *store, int local_x,
                                             int local_z) {
    if (!store || !store->file || !entry_coords_valid(local_x, local_z))
        return REGION_INVALID;
    /* A begin always starts a fresh column record: if a previous write never
       committed (window shift, new world or I/O error dropped it mid-column),
       its orphaned prefix/section bytes were never indexed and are simply
       abandoned here — the column data still lives in RAM, so the retry
       regenerates it correctly. Without this, one stranded write wedged
       every later begin and stuck the stream in ERROR for the session. */
    if (store->write.active)
        region_store_abandon_write_column(store);
    long size = 0;
    if (!file_size(store->file, &size)) return REGION_IO_ERROR;
    if (fseek(store->file, 0, SEEK_END) != 0) return REGION_IO_ERROR;
    memset(&store->write, 0, sizeof(store->write));
    store->write.active = 1;
    store->write.local_x = local_x;
    store->write.local_z = local_z;
    store->write.record_offset = size;
    /* Reserve the directory prefix; it is backpatched at commit. */
    uint8_t zero[REGION_RECORD_PREFIX] = {0};
    if (fwrite(zero, 1, sizeof(zero), store->file) != sizeof(zero))
        return REGION_IO_ERROR;
    return REGION_OK;
}

RegionStatus region_store_write_section(RegionStore *store, int section_y,
                                        const uint8_t *blocks,
                                        const uint8_t *meta) {
    if (!store || !store->write.active ||
        section_y < 0 || section_y >= REGION_SECTIONS_PER_COLUMN ||
        store->write.sections_written != section_y || !blocks || !meta)
        return REGION_INVALID;
    uint8_t *payload = (uint8_t *)malloc(REGION_SECTION_BLOCKS * 2 + 16);
    if (!payload) return REGION_IO_ERROR;
    const size_t encoded =
        section_encode(blocks, meta, payload, REGION_SECTION_BLOCKS * 2 + 16);
    if (encoded == 0) {
        free(payload);
        return REGION_IO_ERROR;
    }
    long position = 0;
    if (!file_size(store->file, &position)) {
        free(payload);
        return REGION_IO_ERROR;
    }
    if (fwrite(payload, 1, encoded, store->file) != encoded) {
        free(payload);
        return REGION_IO_ERROR;
    }
    store->write.section_offset[section_y] =
        (uint32_t)(position - store->write.record_offset);
    store->write.section_length[section_y] = (uint32_t)encoded;
    store->write.section_crc[section_y] = fnv1a(payload, encoded);
    ++store->write.sections_written;
    free(payload);
    return REGION_OK;
}

RegionStatus region_store_write_furnaces(RegionStore *store,
                                         const RegionFurnaceRecord *records,
                                         uint8_t count) {
    if (!store || !store->write.active || store->write.furnace_count ||
        store->write.sections_written != REGION_SECTIONS_PER_COLUMN)
        return REGION_INVALID;
    if (count > REGION_MAX_FURNACE_RECORDS) return REGION_INVALID;
    if (records && count) memcpy(store->write.furnaces, records,
                                 sizeof(RegionFurnaceRecord) * count);
    store->write.furnace_count = count;
    long position = 0;
    if (!file_size(store->file, &position)) return REGION_IO_ERROR;
    store->write.furnace_offset =
        (uint32_t)(position - store->write.record_offset);
    uint8_t header = count;
    if (fwrite(&header, 1, 1, store->file) != 1) return REGION_IO_ERROR;
    uint32_t written = 1;
    for (uint8_t i = 0; i < count; ++i) {
        uint8_t bytes[REGION_FURNACE_RECORD_BYTES];
        memset(bytes, 0, sizeof(bytes));
        const RegionFurnaceRecord *record = &records[i];
        memcpy(bytes, &record->x, 4);
        memcpy(bytes + 4, &record->y, 4);
        memcpy(bytes + 8, &record->z, 4);
        memcpy(bytes + 12, &record->burn_ticks, 2);
        memcpy(bytes + 14, &record->cook_ticks, 2);
        bytes[16] = record->input_id;
        bytes[17] = record->input_count;
        bytes[18] = record->fuel_id;
        bytes[19] = record->fuel_count;
        bytes[20] = record->output_id;
        bytes[21] = record->output_count;
        /* bytes[22] and bytes[23] stay zero (padding). */
        if (fwrite(bytes, 1, sizeof(bytes), store->file) != sizeof(bytes))
            return REGION_IO_ERROR;
        written += sizeof(bytes);
    }
    store->write.furnace_length = written;
    return REGION_OK;
}

RegionStatus region_store_commit_write_column(RegionStore *store) {
    if (!store || !store->write.active ||
        store->write.sections_written != REGION_SECTIONS_PER_COLUMN)
        return REGION_INVALID;
    /* Backpatch the directory prefix. */
    uint8_t prefix[REGION_RECORD_PREFIX] = {0};
    const uint32_t magic = REGION_RECORD_MAGIC;
    memcpy(prefix, &magic, 4);
    prefix[4] = (uint8_t)store->write.local_x;
    prefix[5] = (uint8_t)store->write.local_z;
    for (int sy = 0; sy < REGION_SECTIONS_PER_COLUMN; ++sy) {
        const int at = 8 + sy * 12;
        memcpy(prefix + at, &store->write.section_offset[sy], 4);
        memcpy(prefix + at + 4, &store->write.section_length[sy], 4);
        memcpy(prefix + at + 8, &store->write.section_crc[sy], 4);
    }
    memcpy(prefix + 8 + 96, &store->write.furnace_offset, 4);
    memcpy(prefix + 8 + 96 + 4, &store->write.furnace_length, 4);
    /* World key: which seed and generator stamped this record. Covered by
       record_crc like the rest of the prefix. */
    memcpy(prefix + 112, &store->key_seed, 4);
    memcpy(prefix + 116, &store->key_version, 4);
    const uint32_t record_crc = fnv1a(prefix, sizeof(prefix));
    if (fseek(store->file, store->write.record_offset, SEEK_SET) != 0 ||
        fwrite(prefix, 1, sizeof(prefix), store->file) != sizeof(prefix))
        return REGION_IO_ERROR;
    /* ONE fsync per column commit. The payload was written into this same file
       just above, and fsync() flushes every dirty page of the file, so the
       single sync after the index write below makes payload and index durable
       together. A crash before that sync leaves neither durable and the
       previous index slot still valid, so the column reloads unchanged — the
       ordering guarantee the removed sync used to provide is kept without a
       second disk flush (two syncs measured 94-125 ms on one host frame). */

    /* Publish the inactive index slot with the next sequence. */
    const int entry =
        entry_index(store->write.local_x, store->write.local_z);
    const int previous_slot = winning_slot(store, entry);
    const int publish_slot = previous_slot < 0 ? 0 : 1 - previous_slot;
    const uint32_t sequence =
        (previous_slot < 0 ? 0 : store->slot_seq[entry][previous_slot]) + 1;
    const uint64_t offset = (uint64_t)store->write.record_offset;
    long total = 0;
    if (!file_size(store->file, &total)) return REGION_IO_ERROR;
    const uint32_t length = (uint32_t)(total - store->write.record_offset);
    if (!write_index_slot(store->file, entry, publish_slot, sequence, offset,
                          length, 0, record_crc))
        return REGION_IO_ERROR;
    if (!sync_file(store, store->file)) {
        /* The index write may be torn; the previous slot remains valid. */
        return REGION_IO_ERROR;
    }
    store->slot_seq[entry][publish_slot] = sequence;
    store->slot_offset[entry][publish_slot] = offset;
    store->slot_length[entry][publish_slot] = length;
    store->slot_flags[entry][publish_slot] = 0;
    store->slot_record_crc[entry][publish_slot] = record_crc;

    memset(&store->write, 0, sizeof(store->write));
    return REGION_OK;
}

void region_store_abandon_write_column(RegionStore *store) {
    if (!store) return;
    memset(&store->write, 0, sizeof(store->write));
}

/* ------------------------------------------------------------------------- */
/* Compaction (incremental)                                                  */
/* ------------------------------------------------------------------------- */
/* Plans a compaction: worth it only when obsolete bytes exceed half of the
   payload area. When worth it, creates the sibling temp with a zeroed header
   and index and leaves the record-copy phase to later calls. */
static RegionStatus compact_begin(RegionStore *store) {
    long size = 0;
    if (!file_size(store->file, &size)) return REGION_IO_ERROR;
    const long payload = size - REGION_PAYLOAD_OFFSET;
    if (payload <= 0) return REGION_OK;
    uint32_t live = 0;
    for (int entry = 0; entry < 256; ++entry) {
        const int slot = winning_slot(store, entry);
        if (slot >= 0) live += store->slot_length[entry][slot];
    }
    if ((long)live * 2 >= payload) return REGION_OK;

    memset(&store->compact, 0, sizeof(store->compact));
    store->compact.active = 1;
    (void)snprintf(store->compact.tmp_path, sizeof(store->compact.tmp_path),
                   "%s.tmp", store->path);
    store->compact.tmp = fopen(store->compact.tmp_path, "w+b");
    if (!store->compact.tmp) {
        store->compact.active = 0;
        return REGION_IO_ERROR;
    }
    uint8_t header[REGION_HEADER_SIZE] = {0};
    const uint32_t magic = REGION_INDEX_MAGIC;
    const uint32_t version = REGION_FORMAT_VERSION;
    memcpy(header, &magic, 4);
    memcpy(header + 4, &version, 4);
    memcpy(header + 8, &store->region_x, 4);
    memcpy(header + 12, &store->region_z, 4);
    if (fwrite(header, 1, sizeof(header), store->compact.tmp) !=
        sizeof(header)) {
        fclose(store->compact.tmp);
        store->compact.tmp = NULL;
        (void)remove(store->compact.tmp_path);
        store->compact.active = 0;
        return REGION_IO_ERROR;
    }
    uint8_t zero_index[REGION_INDEX_SIZE] = {0};
    if (fwrite(zero_index, 1, sizeof(zero_index), store->compact.tmp) !=
        sizeof(zero_index)) {
        fclose(store->compact.tmp);
        store->compact.tmp = NULL;
        (void)remove(store->compact.tmp_path);
        store->compact.active = 0;
        return REGION_IO_ERROR;
    }
    store->compact.next_offset = REGION_PAYLOAD_OFFSET;
    store->compact.next_entry = 0;
    return REGION_PENDING;
}

/* Copies one live record per call; once every record is copied, publishes the
   rebuilt index, fsyncs, and durably replaces the original. */
static RegionStatus compact_copy_or_publish(RegionStore *store) {
    while (store->compact.next_entry < 256) {
        const int entry = store->compact.next_entry++;
        const int slot = winning_slot(store, entry);
        if (slot < 0) continue;
        const long record_offset = (long)store->slot_offset[entry][slot];
        const uint32_t length = store->slot_length[entry][slot];
        uint8_t *buffer = (uint8_t *)malloc(length);
        if (!buffer) return REGION_IO_ERROR;
        if (fseek(store->file, record_offset, SEEK_SET) != 0 ||
            fread(buffer, 1, length, store->file) != length ||
            fseek(store->compact.tmp, (long)store->compact.next_offset,
                  SEEK_SET) != 0 ||
            fwrite(buffer, 1, length, store->compact.tmp) != length) {
            free(buffer);
            return REGION_IO_ERROR;
        }
        free(buffer);
        store->compact.seq[entry][0] = store->slot_seq[entry][slot];
        store->compact.off[entry][0] = store->compact.next_offset;
        store->compact.len[entry][0] = length;
        store->compact.flags[entry][0] = 0;
        store->compact.crc[entry][0] = store->slot_record_crc[entry][slot];
        store->compact.next_offset += length;
        return REGION_PENDING;
    }

    /* All records copied: publish the rebuilt index. */
    if (fseek(store->compact.tmp, REGION_INDEX_OFFSET, SEEK_SET) != 0)
        return REGION_IO_ERROR;
    for (int entry = 0; entry < 256; ++entry) {
        for (int slot = 0; slot < 2; ++slot) {
            const uint32_t sequence = store->compact.seq[entry][slot];
            if (!sequence) continue;
            if (!write_index_slot(store->compact.tmp, entry, slot, sequence,
                                  store->compact.off[entry][slot],
                                  store->compact.len[entry][slot],
                                  store->compact.flags[entry][slot],
                                  store->compact.crc[entry][slot]))
                return REGION_IO_ERROR;
        }
    }
    if (!sync_file(store, store->compact.tmp)) return REGION_IO_ERROR;
    if (fclose(store->compact.tmp) != 0) {
        store->compact.tmp = NULL;
        store->compact.active = 0;
        return REGION_IO_ERROR;
    }
    store->compact.tmp = NULL;

    /* Durably replace the original, then reopen it. The replace primitive
       differs per platform, but the failure handling does not: a failed
       replace leaves the original in place, so reopen whatever is there and
       report the error through one path. */
    if (store->file) fclose(store->file);
    store->file = NULL;
#ifdef _WIN32
    const int replaced =
        MoveFileExA(store->compact.tmp_path, store->path,
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    const int replaced = rename(store->compact.tmp_path, store->path) == 0;
#endif
    store->file = fopen(store->path, "r+b");
    store->compact.active = 0;
    if (!replaced || !store->file) return REGION_IO_ERROR;

    memset(&store->slot_seq, 0, sizeof(store->slot_seq));

    const RegionStatus status = load_index(store);
    if (status != REGION_OK) return status;
    return REGION_OK;
}

RegionStatus region_store_compact(RegionStore *store) {
    if (!store || !store->file) return REGION_INVALID;
    if (!store->compact.active) return compact_begin(store);
    return compact_copy_or_publish(store);
}
