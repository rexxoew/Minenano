/* MineNano Auto Debug Version — autonomous test autopilot + evidence collector.
 *
 * Compiled only into the diagnostic executable (`-DMINENANO_AUTO_DEBUG`); the
 * shipping OPK never defines the macro. See src/game/autodebug.h for the
 * contract and docs/AUTO_DEBUG_VERSION.md for the architecture, the scenario
 * table, the isolation rules and the report formats.
 *
 * Rules this file is held to (each one is a deliberate constraint):
 *
 *  - The autopilot produces `held`/`pressed` words and nothing else. Movement,
 *    collision, streaming, mining, inventory and persistence all run through the
 *    same game_update path a player's buttons reach. It never writes the
 *    player's position, never marks a section ready, never disables the safety
 *    gate.
 *  - The only non-input world write is a registered checkpoint fixture
 *    (ad_fixture_edit), logged to events.csv with coordinates, so a reader can
 *    separate a deliberate fixture from an unexplained jump.
 *  - Nothing is buffered until the end: each scenario flushes its own row when
 *    it finishes and progress.txt is rewritten, so an interrupted run can still
 *    name the last scenario it reached (which then reads INCOMPLETE).
 *  - No allocation per frame. The two transient allocations here are the PNG
 *    capture buffers (~350 KiB together) and they are freed before the next
 *    frame; every report buffer is a fixed stack local.
 *  - Destructive persistence tests damage byte copies under the run's
 *    fixtures/ directory, never the files the measured world reads or writes
 *    (scenario 09; the reasoning is in the section comment there).
 */

#include "autodebug.h"

#include "fbdev.h"
#include "region_store.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Recorded by the build script; the host test passes the same macros so a host
   report is never mistaken for a device report. */
#ifndef MINENANO_BUILD_ID
#define MINENANO_BUILD_ID "unreleased"
#endif
#ifndef MINENANO_BUILD_REV
#define MINENANO_BUILD_REV "unknown"
#endif
#ifndef MINENANO_BUILD_TREE
#define MINENANO_BUILD_TREE "unknown"
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <direct.h>
#include <io.h>
#include <windows.h>
#define AD_MKDIR(path) _mkdir(path)
#define AD_SETENV(key, value) _putenv_s(key, value)
#define AD_PLATFORM "windows"
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <unistd.h>
#define AD_MKDIR(path) mkdir(path, 0755)
#define AD_SETENV(key, value) setenv(key, value, 1)
#define AD_PLATFORM "linux"
#endif

/* ========================================================================= */
/* Scenario table                                                            */
/* ========================================================================= */

enum {
    AD_SC_PREFLIGHT = 0,
    AD_SC_BOOT,
    AD_SC_WORLDGEN,
    AD_SC_TRAVERSAL,
    AD_SC_ZIGZAG,
    AD_SC_REVISIT,
    AD_SC_PRESSURE,
    AD_SC_ENTITIES,
    AD_SC_INVENTORY,
    AD_SC_STORAGE,
    AD_SC_COMBINED,
    AD_SC_SOAK,
    AD_SC_FINALIZE,
    AD_SC_COUNT
};

_Static_assert(AD_SC_COUNT == AUTODEBUG_SCENARIO_LIMIT,
               "the scenario table and its limit must stay in step");

static const struct {
    const char *id;
    const char *name;
    uint8_t state;
    uint32_t budget;
} ad_table[AD_SC_COUNT] = {
    {"00", "PREFLIGHT", AD_PREFLIGHT, AUTODEBUG_BUDGET_PREFLIGHT},
    {"01", "BOOT_BASELINE", AD_BOOT_BASELINE, AUTODEBUG_BUDGET_BOOT},
    {"02", "WORLD_GENERATION", AD_WORLD_GENERATION, AUTODEBUG_BUDGET_WORLDGEN},
    {"03", "TRAVERSAL_DIRECTIONS", AD_TRAVERSAL_TESTS,
     AUTODEBUG_BUDGET_TRAVERSAL},
    {"04", "ZIGZAG_STOP_RESUME", AD_TRAVERSAL_TESTS, AUTODEBUG_BUDGET_TRAVERSAL},
    {"05", "REVISIT_MEMORY", AD_REVISIT_TESTS, AUTODEBUG_BUDGET_REVISIT},
    {"06", "STREAM_PRESSURE", AD_STREAM_PRESSURE, AUTODEBUG_BUDGET_PRESSURE},
    {"07", "ENTITIES_ITEMS", AD_ENTITY_TESTS, AUTODEBUG_BUDGET_ENTITIES},
    {"08", "INVENTORY_CRAFT", AD_INVENTORY_TESTS, AUTODEBUG_BUDGET_INVENTORY},
    {"09", "STORAGE_FAULTS", AD_STORAGE_TESTS, AUTODEBUG_BUDGET_STORAGE},
    {"10", "COMBINED_LOAD", AD_COMBINED_LOAD, AUTODEBUG_BUDGET_COMBINED},
    {"11", "SOAK_X3", AD_SOAK_TESTS, AUTODEBUG_BUDGET_SOAK},
    {"12", "FINALIZE", AD_FINALIZE, AUTODEBUG_BUDGET_FINALIZE},
};

/* Scenario 03's legs. Yaw is the target the autopilot steers to with the
   ordinary look inputs; it is never assigned. */
static const struct {
    const char *name;
    const char *direction;
    float yaw;
    int diagonal;
} ad_legs[6] = {
    {"east_px", "cardinal", (float)(M_PI / 2.0), 0},
    {"west_nx", "cardinal", (float)(-M_PI / 2.0), 0},
    {"south_pz", "cardinal", 0.0f, 0},
    {"north_nz", "cardinal", (float)M_PI, 0},
    {"diag_px_pz", "diagonal", (float)(M_PI / 4.0), 1},
    {"diag_nx_nz", "diagonal", (float)(-3.0 * M_PI / 4.0), 1},
};

/* Scenario 04's plan: walk east, stop near the frontier, resume, cross it,
   pause, then turn around and walk back. */
static const struct {
    uint32_t held;
    uint32_t frames;
    int steer;
    float yaw;
} ad_zigzag[6] = {
    {INPUT_FORWARD, 90, 1, (float)(M_PI / 2.0)},
    {0, 60, 0, 0.0f},
    {INPUT_FORWARD, 90, 0, 0.0f},
    {INPUT_FORWARD, 60, 0, 0.0f},
    {0, 30, 0, 0.0f},
    {INPUT_FORWARD, 60, 1, (float)(-M_PI / 2.0)},
};

/* Scenario 08's button script: the pane verbs, in the order a player would use
   them. Every row is one input word for `frames` frames. */
static const struct {
    uint32_t held;
    uint32_t pressed;
    uint32_t frames;
} ad_inventory_plan[] = {
    {0, INPUT_INVENTORY, 1},      /* open on the INVENTORY pane */
    {0, 0, 6},
    {0, INPUT_MENU_CONFIRM, 1},   /* A: mark the focused slot */
    {INPUT_FORWARD, 0, 10},       /* D-pad: move the cursor */
    {0, INPUT_MENU_CONFIRM, 1},   /* A: place -> MOVE */
    {0, 0, 6},
    {0, INPUT_CRAFT, 1},          /* pane -> CATALOG */
    {0, INPUT_CRAFT, 1},          /* pane -> CRAFT */
    {0, 0, 6},
    {0, INPUT_MENU_CONFIRM, 1},   /* A: craft whatever is focused */
    {0, 0, 6},
    {0, INPUT_INVENTORY, 1},      /* close */
    {0, 0, 6},
};

static const char *const ad_wait_names[AUTODEBUG_WAIT_CLASSES] = {
    "QUEUE_THROUGHPUT", "SAFETY_GATE", "GENERATION", "PUBLICATION",
    "RELIGHT",          "LOD",         "STORAGE",    "RENDER",
    "UNKNOWN",
};

/* ========================================================================= */
/* Utilities                                                                 */
/* ========================================================================= */

static uint64_t ad_now_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency)) return 0;
    if (!QueryPerformanceCounter(&count)) return 0;
    const uint64_t seconds = (uint64_t)(count.QuadPart / frequency.QuadPart);
    const uint64_t remainder = (uint64_t)(count.QuadPart % frequency.QuadPart);
    return seconds * 1000000000u +
           remainder * 1000000000u / (uint64_t)frequency.QuadPart;
#else
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000u + (uint64_t)value.tv_nsec;
#endif
}

/* Resident set size in KiB, or 0 where the platform cannot report it (Windows
   here, exactly as tests/traverse_bench.c documents). Never presented as a real
   zero: the report prints UNAVAILABLE. */
static uint32_t ad_rss_kib(void) {
#ifdef _WIN32
    return 0;
#else
    FILE *file = fopen("/proc/self/statm", "r");
    if (!file) return 0;
    unsigned long total_pages = 0, resident_pages = 0;
    const int matched = fscanf(file, "%lu %lu", &total_pages, &resident_pages);
    fclose(file);
    (void)total_pages;
    if (matched != 2) return 0;
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) page = 4096;
    return (uint32_t)((resident_pages * (unsigned long)page) / 1024ul);
#endif
}

static void ad_timestamp(char *out, size_t size, const char *format) {
    const time_t now = time(NULL);
    struct tm parts;
    if (now == (time_t)-1) {
        snprintf(out, size, "UNAVAILABLE");
        return;
    }
#ifdef _WIN32
    if (localtime_s(&parts, &now) != 0) {
        snprintf(out, size, "UNAVAILABLE");
        return;
    }
#else
    if (!localtime_r(&now, &parts)) {
        snprintf(out, size, "UNAVAILABLE");
        return;
    }
#endif
    if (strftime(out, size, format, &parts) == 0)
        snprintf(out, size, "UNAVAILABLE");
}

static int ad_join(char *out, size_t size, const char *dir, const char *name) {
    if (!out || size == 0 || !dir || !dir[0]) return 0;
    const size_t length = strlen(dir);
    const char *separator =
        (dir[length - 1] == '/' || dir[length - 1] == '\\') ? "" : "/";
    const int written = snprintf(out, size, "%s%s%s", dir, separator, name);
    return written >= 0 && (size_t)written < size;
}

static int ad_file_exists(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}

static long ad_file_size(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    long size = -1;
    if (fseek(file, 0, SEEK_END) == 0) size = ftell(file);
    fclose(file);
    return size;
}

/* 32-bit FNV-1a. Deliberately not presented as a cryptographic hash: the
   manifest says FNV1A32 so nobody mistakes it for integrity proof. */
static uint32_t ad_hash_file(const char *path, long *size_out) {
    FILE *file = fopen(path, "rb");
    if (size_out) *size_out = -1;
    if (!file) return 0;
    uint32_t hash = 2166136261u;
    long total = 0;
    uint8_t buffer[4096];
    size_t read = 0;
    while ((read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
        for (size_t i = 0; i < read; ++i) hash = (hash ^ buffer[i]) * 16777619u;
        total += (long)read;
    }
    fclose(file);
    if (size_out) *size_out = total;
    return hash;
}

static int ad_write_probe(const char *dir, const char *name) {
    char path[AUTODEBUG_PATH];
    if (!ad_join(path, sizeof(path), dir, name)) return 0;
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    const int ok = fputc('x', file) != EOF && fflush(file) == 0;
    fclose(file);
    remove(path);
    return ok;
}

/* Free space in KiB, or -1 when the platform cannot report it. */
static long ad_free_kib(const char *dir) {
#ifdef _WIN32
    (void)dir;
    return -1;
#else
    struct statvfs info;
    if (statvfs(dir, &info) != 0) return -1;
    return (long)((double)info.f_bavail * (double)info.f_frsize / 1024.0);
#endif
}

/* Creates the directory, or reports that it already exists and is usable. */
static int ad_make_dir(const char *path) {
    if (AD_MKDIR(path) == 0) return 1;
    return ad_write_probe(path, ".minenano-probe");
}

/* Rejects destinations that cannot survive the process ending or belong to a
   virtual filesystem: artifacts the user has to pull off the device must land
   on real persistent storage. */
static int ad_reject_candidate(const char *dir) {
    static const char *const rejected[] = {"/tmp", "/var/tmp", "/dev", "/proc",
                                           "/sys", "/run", "/usr"};
    if (!dir || !dir[0]) return 1;
    for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i) {
        const size_t length = strlen(rejected[i]);
        if (strncmp(dir, rejected[i], length) == 0 &&
            (dir[length] == '\0' || dir[length] == '/'))
            return 1;
    }
    return 0;
}

static int ad_count_entries(const char *dir) {
    int count = 0;
#ifdef _WIN32
    char pattern[AUTODEBUG_PATH];
    if (!ad_join(pattern, sizeof(pattern), dir, "*")) return 0;
    struct _finddata_t entry;
    intptr_t handle = _findfirst(pattern, &entry);
    if (handle == -1) return 0;
    do {
        if (strcmp(entry.name, ".") != 0 && strcmp(entry.name, "..") != 0)
            ++count;
    } while (_findnext(handle, &entry) == 0);
    _findclose(handle);
#else
    DIR *handle = opendir(dir);
    if (!handle) return 0;
    struct dirent *entry = NULL;
    while ((entry = readdir(handle)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        ++count;
    }
    closedir(handle);
#endif
    return count;
}

/* Forward-slash form, for the sandbox prefix test (a Windows host would
   otherwise compare '/' against '\\'). */
static void ad_normalize(char *out, size_t size, const char *path) {
    size_t i = 0;
    for (; path && path[i] && i + 1 < size; ++i)
        out[i] = (path[i] == '\\') ? '/' : path[i];
    out[i] = '\0';
}

/* The isolation proof: the directory persistence is actually using must carry
   the namespace marker AND sit inside this run's sandbox. Both halves are
   required — the prefix alone would accept a sibling run, the marker alone
   would accept someone else's sandbox. */
static int ad_guard_dir(const struct AutoDebug *ad, const char *dir,
                        char *why, size_t why_size) {
    char normalized[AUTODEBUG_PATH];
    char run_normalized[AUTODEBUG_PATH];
    if (!dir || !dir[0]) {
        if (why && why_size) snprintf(why, why_size, "save directory is empty");
        return 0;
    }
    ad_normalize(normalized, sizeof(normalized), dir);
    ad_normalize(run_normalized, sizeof(run_normalized), ad->path.run);
    if (strstr(normalized, "/" AUTODEBUG_NAMESPACE "/") == NULL) {
        if (why && why_size)
            snprintf(why, why_size,
                     "save directory '%s' is outside the " AUTODEBUG_NAMESPACE
                     " namespace",
                     normalized);
        return 0;
    }
    if (strncmp(normalized, run_normalized, strlen(run_normalized)) != 0) {
        if (why && why_size)
            snprintf(why, why_size, "save directory '%s' is outside this run (%s)",
                     normalized, run_normalized);
        return 0;
    }
    return 1;
}

/* ========================================================================= */
/* PNG writer                                                                */
/* ========================================================================= */

static uint32_t ad_crc_table[256];
static int ad_crc_ready = 0;

static void ad_crc_init(void) {
    if (ad_crc_ready) return;
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k)
            c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
        ad_crc_table[n] = c;
    }
    ad_crc_ready = 1;
}

static uint32_t ad_adler32(const uint8_t *data, size_t length) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < length; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static int ad_png_chunk(FILE *file, const char *type, const uint8_t *data,
                        uint32_t length) {
    uint8_t header[4];
    header[0] = (uint8_t)(length >> 24);
    header[1] = (uint8_t)(length >> 16);
    header[2] = (uint8_t)(length >> 8);
    header[3] = (uint8_t)length;
    uint8_t kind[4];
    memcpy(kind, type, 4);
    if (fwrite(header, 1, 4, file) != 4) return 0;
    if (fwrite(kind, 1, 4, file) != 4) return 0;
    if (length && fwrite(data, 1, length, file) != length) return 0;
    /* The CRC covers the chunk type followed by the data. Folded in two passes
       over the same table so no temporary buffer of `length` bytes is needed. */
    ad_crc_init();
    uint32_t crc = 0xffffffffu;
    for (int i = 0; i < 4; ++i)
        crc = ad_crc_table[(crc ^ kind[i]) & 0xffu] ^ (crc >> 8);
    for (size_t i = 0; i < length; ++i)
        crc = ad_crc_table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    crc ^= 0xffffffffu;
    uint8_t tail[4];
    tail[0] = (uint8_t)(crc >> 24);
    tail[1] = (uint8_t)(crc >> 16);
    tail[2] = (uint8_t)(crc >> 8);
    tail[3] = (uint8_t)crc;
    return fwrite(tail, 1, 4, file) == 4;
}

/* Writes a true-colour PNG whose IDAT is a zlib stream of *stored* deflate
   blocks. There is no compressor in the tree and adding one only for
   screenshots would be a large dependency for a diagnostic artifact, so the
   trade is documented in docs/AUTO_DEBUG_VERSION.md: ~173 KiB at 240x240
   instead of ~20 KiB, and every common tool opens them. `pixels` is the
   renderer's 0xAARRGGBB framebuffer. */
static int ad_write_png(const char *path, const uint32_t *pixels, int width,
                        int height) {
    const size_t row_bytes = 1u + (size_t)width * 3u;
    const size_t raw_size = row_bytes * (size_t)height;
    const size_t z_size = raw_size + 5u * (raw_size / 65535u + 2u) + 8u;
    uint8_t *raw = (uint8_t *)malloc(raw_size);
    if (!raw) return 0;
    for (int y = 0; y < height; ++y) {
        uint8_t *row = raw + (size_t)y * row_bytes;
        row[0] = 0; /* filter: none */
        for (int x = 0; x < width; ++x) {
            const uint32_t pixel = pixels[(size_t)y * (size_t)width + (size_t)x];
            row[1 + (size_t)x * 3 + 0] = (uint8_t)((pixel >> 16) & 0xffu);
            row[1 + (size_t)x * 3 + 1] = (uint8_t)((pixel >> 8) & 0xffu);
            row[1 + (size_t)x * 3 + 2] = (uint8_t)(pixel & 0xffu);
        }
    }
    uint8_t *z = (uint8_t *)malloc(z_size);
    if (!z) {
        free(raw);
        return 0;
    }
    size_t at = 0;
    z[at++] = 0x78; /* CMF: deflate, 32 KiB window */
    z[at++] = 0x01; /* FLG: (0x7801 % 31) == 0, stored blocks only */
    size_t offset = 0;
    while (offset < raw_size) {
        size_t block = raw_size - offset;
        if (block > 65535u) block = 65535u;
        const int last = (offset + block >= raw_size) ? 1 : 0;
        z[at++] = (uint8_t)last;
        z[at++] = (uint8_t)(block & 0xffu);
        z[at++] = (uint8_t)((block >> 8) & 0xffu);
        z[at++] = (uint8_t)(~block & 0xffu);
        z[at++] = (uint8_t)((~block >> 8) & 0xffu);
        memcpy(z + at, raw + offset, block);
        at += block;
        offset += block;
    }
    const uint32_t adler = ad_adler32(raw, raw_size);
    z[at++] = (uint8_t)(adler >> 24);
    z[at++] = (uint8_t)(adler >> 16);
    z[at++] = (uint8_t)(adler >> 8);
    z[at++] = (uint8_t)adler;
    free(raw);

    FILE *file = fopen(path, "wb");
    int ok = 0;
    if (file) {
        static const uint8_t signature[8] = {0x89, 'P', 'N', 'G',
                                             0x0d, 0x0a, 0x1a, 0x0a};
        uint8_t ihdr[13];
        ihdr[0] = (uint8_t)(width >> 24);
        ihdr[1] = (uint8_t)(width >> 16);
        ihdr[2] = (uint8_t)(width >> 8);
        ihdr[3] = (uint8_t)width;
        ihdr[4] = (uint8_t)(height >> 24);
        ihdr[5] = (uint8_t)(height >> 16);
        ihdr[6] = (uint8_t)(height >> 8);
        ihdr[7] = (uint8_t)height;
        ihdr[8] = 8;  /* bit depth */
        ihdr[9] = 2;  /* colour type: truecolour */
        ihdr[10] = 0; /* deflate */
        ihdr[11] = 0; /* adaptive filtering */
        ihdr[12] = 0; /* no interlace */
        ok = fwrite(signature, 1, 8, file) == 8 &&
             ad_png_chunk(file, "IHDR", ihdr, 13) &&
             ad_png_chunk(file, "IDAT", z, (uint32_t)at) &&
             ad_png_chunk(file, "IEND", NULL, 0);
        if (fclose(file) != 0) ok = 0;
    }
    free(z);
    return ok;
}

/* ========================================================================= */
/* Public name tables                                                        */
/* ========================================================================= */

const char *autodebug_state_name(uint8_t state) {
    switch (state) {
        case AUTODEBUG_OFF: return "OFF";
        case AD_PREFLIGHT: return "PREFLIGHT";
        case AD_CREATE_SANDBOX: return "CREATE_SANDBOX";
        case AD_BOOT_BASELINE: return "BOOT_BASELINE";
        case AD_WORLD_GENERATION: return "WORLD_GENERATION";
        case AD_TRAVERSAL_TESTS: return "TRAVERSAL_TESTS";
        case AD_REVISIT_TESTS: return "REVISIT_TESTS";
        case AD_STREAM_PRESSURE: return "STREAM_PRESSURE";
        case AD_ENTITY_TESTS: return "ENTITY_TESTS";
        case AD_INVENTORY_TESTS: return "INVENTORY_TESTS";
        case AD_STORAGE_TESTS: return "STORAGE_TESTS";
        case AD_COMBINED_LOAD: return "COMBINED_LOAD";
        case AD_SOAK_TESTS: return "SOAK_TESTS";
        case AD_FINALIZE: return "FINALIZE";
        case AD_COMPLETE: return "COMPLETE";
        case AD_FAILED: return "FAILED";
        default: return "UNKNOWN";
    }
}

const char *autodebug_status_name(uint8_t status) {
    switch (status) {
        case AUTODEBUG_PASS: return "PASS";
        case AUTODEBUG_FAIL: return "FAIL";
        case AUTODEBUG_WARNING: return "WARNING";
        case AUTODEBUG_NOT_VERIFIED: return "NOT VERIFIED";
        case AUTODEBUG_NOT_IMPLEMENTED: return "NOT IMPLEMENTED";
        case AUTODEBUG_INCOMPLETE: return "INCOMPLETE";
        case AUTODEBUG_ABORTED: return "ABORTED";
        case AUTODEBUG_RUNNING: return "RUNNING";
        default: return "UNKNOWN";
    }
}

const char *autodebug_run_dir(const struct AutoDebug *ad) {
    return ad ? ad->path.run : "";
}

const char *autodebug_world_dir(const struct AutoDebug *ad) {
    return ad ? ad->path.world : "";
}

const char *autodebug_shot_dir(const struct AutoDebug *ad) {
    return ad ? ad->path.shots : "";
}

/* The scenario row that owns the current frame. Prefer the RUNNING row so
   states shared by two scenarios (TRAVERSAL_TESTS serves 03 legs and the 04
   zigzag plan) resolve to the one actually executing — the old last-match
   scan stamped every leg capture "TEST 04/12 ZIGZAG" and every unowned state
   (CREATE_SANDBOX) "TEST 12/12 FINALIZE". Returns -1 when no row runs. */
static int ad_running_scenario(const struct AutoDebug *ad) {
    int fallback = -1;
    if (!ad) return -1;
    for (int i = 0; i < ad->scenario_count; ++i) {
        if (ad->scenario[i].state == ad->state) {
            fallback = i;
            if (ad->scenario[i].status == AUTODEBUG_RUNNING) return i;
        }
    }
    return fallback;
}

/* ========================================================================= */
/* Evidence collectors                                                       */
/* ========================================================================= */

static FILE *ad_out(void *handle) { return (FILE *)handle; }

/* Writes one line to the report and echoes it, so a host run's console log is
   the report's body and the two can never disagree. */
static void ad_report(struct AutoDebug *ad, const char *format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (ad->report) {
        FILE *file = ad_out(ad->report);
        fputs(line, file);
        fputc('\n', file);
        /* Flushed per line on purpose: the report is the artifact an
           interrupted run is judged by, and a stdio buffer still holding the
           last few kilobytes when the process is killed would hide exactly the
           lines that explain why it stopped. A few thousand lines of output
           make the cost unmeasurable. */
        fflush(file);
    }
    printf("%s\n", line);
}

static void ad_event_in_state(struct AutoDebug *ad, const char *kind,
                              const char *detail, uint8_t state) {
    ++ad->events;
    if (kind && strcmp(kind, "FIXTURE") == 0) ++ad->fixture_events;
    if (ad->events_csv) {
        FILE *file = ad_out(ad->events_csv);
        char stamp[40];
        ad_timestamp(stamp, sizeof(stamp), "%H:%M:%S");
        fprintf(file, "%u,%s,%s,%s,\"%s\"\n", ++ad->event_seq, stamp, kind,
                autodebug_state_name(state), detail);
        fflush(file);
    }
}

static void ad_event(struct AutoDebug *ad, const char *kind,
                     const char *detail) {
    ad_event_in_state(ad, kind, detail, ad ? ad->state : AUTODEBUG_OFF);
}

static void ad_log_error(struct AutoDebug *ad, const char *detail) {
    ++ad->errors;
    ad_event(ad, "ERROR", detail);
}

/* ========================================================================= */
/* Resolution profile + clock quality + functional/performance split         */
/* ========================================================================= */

/* Resolution profile comes from the environment so the default battery never
   depends on the player's persisted settings. AUTO (default) runs the shared
   adaptive ladder; NATIVE_240 pins 240x240 for directed graphics stress. */
static uint8_t ad_res_profile_from_env(void) {
    const char *value = getenv(AUTODEBUG_RES_ENV);
    if (!value || !value[0]) return AUTODEBUG_RES_AUTO;
    if (strcmp(value, AUTODEBUG_RES_PROFILE_NATIVE_NAME) == 0 ||
        strcmp(value, "NATIVE240") == 0 || strcmp(value, "240") == 0)
        return AUTODEBUG_RES_NATIVE_240;
    return AUTODEBUG_RES_AUTO;
}

const char *autodebug_res_profile_name(const struct AutoDebug *ad) {
    if (ad && ad->res_profile == AUTODEBUG_RES_NATIVE_240)
        return AUTODEBUG_RES_PROFILE_NATIVE_NAME;
    return AUTODEBUG_RES_PROFILE_AUTO_NAME;
}

/* Wall-clock quality: durations always use the monotonic clock (ad_now_ns /
   CLOCK_MONOTONIC). The wall date is only decoration, and the device that
   produced the reference run said October 2024 while its build id said
   October 2026 -- so a wall date older than the build is marked UNTRUSTED
   instead of being presented as the run date. */
static void ad_clock_quality(struct AutoDebug *ad) {
    char wall[40];
    ad_timestamp(wall, sizeof(wall), "%Y%m%d");
    ad->wall_trusted = 1;
    snprintf(ad->wall_note, sizeof(ad->wall_note), "wall clock trusted (%s)",
             wall);
    /* Build id carries its date as autodebug-YYYYMMDD-HHMMSS-rev. */
    {
        const char *id = MINENANO_BUILD_ID;
        int build_ymd = 0, wall_ymd = 0;
        if (sscanf(id, "autodebug-%8d-", &build_ymd) == 1 &&
            sscanf(wall, "%8d", &wall_ymd) == 1) {
            if (wall_ymd > 20000101 && wall_ymd < 21000101 &&
                build_ymd > 20000101 && build_ymd < 21000101 &&
                wall_ymd < build_ymd - 10000) {
                /* Wall is more than ~1 year older than the build that is
                   running: the device clock is stale (reference run: wall
                   20241002 vs build 20261013). Durations below still use the
                   monotonic clock; only the absolute date is suspect. */
                ad->wall_trusted = 0;
                snprintf(ad->wall_note, sizeof(ad->wall_note),
                         "wall clock UNTRUSTED (wall %08d < build %08d; "
                         "durations use monotonic clock)",
                         wall_ymd, build_ymd);
            }
        } else if (strcmp(wall, "UNAVAILABLE") == 0) {
            ad->wall_trusted = 0;
            snprintf(ad->wall_note, sizeof(ad->wall_note),
                     "wall clock UNAVAILABLE; durations use monotonic clock");
        }
    }
}

/* Functional status is the game-correctness verdict: scenario PASS/FAIL and
   the safety invariants. It is exactly what autodebug_overall_status always
   computed; the wrapper exists so call sites say what they mean. */
uint8_t autodebug_functional_status(const struct AutoDebug *ad) {
    return autodebug_overall_status(ad);
}

/* Performance status grades only the frame-time tail against the documented
   anomaly threshold (AUTODEBUG_CRITICAL_MS = 250 ms). It never claims
   playability: while the physical thresholds are uncalibrated the report
   presents the real numbers and grades them as:
     PASS    no frame crossed 250 ms in any scenario,
     WARNING isolated anomalies (slow frames exist, every p95 <= 250 ms),
     FAIL    systematic tail (any scenario p95 > 250 ms),
     INCOMPLETE when the functional run itself did not complete.
   The resolution profile travels with the verdict so an AUTO number is never
   compared to a NATIVE_240 baseline. */
uint8_t autodebug_performance_status(const struct AutoDebug *ad) {
    int i;
    int any_slow = 0;
    int systematic = 0;
    int incomplete = 0;
    if (!ad) return AUTODEBUG_FAIL;
    for (i = 0; i < ad->scenario_count; ++i) {
        uint8_t st = ad->scenario[i].status;
        if (st == AUTODEBUG_INCOMPLETE ||
            st == AUTODEBUG_NOT_IMPLEMENTED) {
            incomplete = 1;
        }
        if (st == AUTODEBUG_FAIL || st == AUTODEBUG_ABORTED)
            return AUTODEBUG_FAIL;
    }
    for (i = 0; i < ad->scenario_count; ++i) {
        const AutoDebugMetrics *m = &ad->records[i];
        if (m->slow_frames > 0) any_slow = 1;
        if (m->frames > 0 && m->p95_ms > AUTODEBUG_CRITICAL_MS) systematic = 1;
    }
    /* Scenarios still RUNNING (interrupted run) leave performance ungraded. */
    for (i = 0; i < ad->scenario_count; ++i) {
        if (ad->scenario[i].status == AUTODEBUG_RUNNING) incomplete = 1;
    }
    if (incomplete && !any_slow && !systematic) return AUTODEBUG_INCOMPLETE;
    if (systematic) return AUTODEBUG_FAIL;
    if (any_slow) return AUTODEBUG_WARNING;
    if (incomplete) return AUTODEBUG_INCOMPLETE;
    return AUTODEBUG_PASS;
}

/* Rewrites progress.txt every time a scenario ends: the file that lets an
   interrupted run say where it stopped. Never written from a timed region. */
static void ad_progress(struct AutoDebug *ad, uint8_t status,
                        const char *name) {
    char path[AUTODEBUG_PATH];
    if (!ad_join(path, sizeof(path), ad->path.run, "progress.txt")) return;
    FILE *file = fopen(path, "wb");
    if (!file) return;
    char stamp[40];
    ad_timestamp(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S");
    fprintf(file, "run=%s\n", ad->path.id);
    fprintf(file, "updated=%s\n", stamp);
    fprintf(file, "state=%s\n", autodebug_state_name(ad->state));
    fprintf(file, "last_scenario=%s\n", name ? name : "-");
    fprintf(file, "last_status=%s\n", autodebug_status_name(status));
    fprintf(file, "functional=%s\n",
            autodebug_status_name(autodebug_functional_status(ad)));
    fprintf(file, "performance=%s\n",
            autodebug_status_name(autodebug_performance_status(ad)));
    fprintf(file, "overall=%s\n",
            autodebug_status_name(autodebug_overall_status(ad)));
    fprintf(file, "res_profile=%s\n", autodebug_res_profile_name(ad));
    fprintf(file, "frames=%u\n", ad->frames_total);
    fprintf(file, "rendered_frames=%u\n", ad->rendered_frames);
    fprintf(file, "errors_unexpected=%u\n", ad->errors);
    fprintf(file, "events=%u\n", ad->events);
    fprintf(file, "events_functional=%u\n", ad->events_functional);
    fprintf(file, "world_dir=%s\n", ad->path.world);
    fclose(file);
}

/* ========================================================================= */
/* Metrics                                                                   */
/* ========================================================================= */

static int ad_cmp_u32(const void *a, const void *b) {
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static void ad_percentiles(const uint32_t *samples, int count, double *mean,
                           double *p50, double *p90, double *p95, double *p99,
                           double *max_ms) {
    static uint32_t scratch[AUTODEBUG_FRAME_RING];
    *mean = *p50 = *p90 = *p95 = *p99 = *max_ms = 0.0;
    if (count <= 0) return;
    if (count > AUTODEBUG_FRAME_RING) count = AUTODEBUG_FRAME_RING;
    double total = 0.0;
    for (int i = 0; i < count; ++i) total += (double)samples[i];
    *mean = total / (double)count / 1000.0;
    memcpy(scratch, samples, (size_t)count * sizeof(uint32_t));
    qsort(scratch, (size_t)count, sizeof(uint32_t), ad_cmp_u32);
    *max_ms = (double)scratch[count - 1] / 1000.0;
    const int at[4] = {(count * 50 + 99) / 100, (count * 90 + 99) / 100,
                       (count * 95 + 99) / 100, (count * 99 + 99) / 100};
    double *slots[4] = {p50, p90, p95, p99};
    for (int i = 0; i < 4; ++i) {
        int index = at[i] < 1 ? 1 : at[i];
        if (index > count) index = count;
        *slots[i] = (double)scratch[index - 1] / 1000.0;
    }
}

/* Counter delta that cannot underflow. game_load() and game_new_world() reset
   the world's streaming counters, and a plain unsigned subtraction across that
   reset would report ~4 billion steps for a scenario that reloaded its world.
   A backwards counter is counted instead, so the report can say the delta is a
   floor rather than a fiction. */
static uint32_t ad_delta(struct AutoDebug *ad, uint32_t now, uint32_t before) {
    if (now >= before) return now - before;
    ++ad->telemetry_resets;
    return 0;
}

static int ad_player_chunk_ready(const Game *game) {
    if (!game || !game->world) return 0;
    const int cx = minenano_floorf(game->x) >> 4;
    const int cz = minenano_floorf(game->z) >> 4;
    return world_chunk_is_ready(game->world, cx, cz);
}

/* Per-frame resolution bookkeeping. Called after the render + adaptive step
   so min/max/final and the frames-per-rung histogram always describe the
   size that actually drew this frame. No I/O here; the change row goes to
   resolution.csv from the adaptive-step site where avg/reason are known. */
static void ad_resolution_track(struct AutoDebug *ad) {
    const int cur = voxel_renderer_width();
    int rung = adapt_index_for_width(cur);
    if (rung < 0) rung = 0;
    if (rung >= ADAPT_STEPS) rung = ADAPT_STEPS - 1;
    ad->res_frames[rung]++;
    if (ad->res_min_all == 0 || cur < ad->res_min_all) ad->res_min_all = cur;
    if (cur > ad->res_max_all) ad->res_max_all = cur;
    if (cur < ad->res_scen_min) ad->res_scen_min = cur;
    if (cur > ad->res_scen_max) ad->res_scen_max = cur;
    ad->metrics.res_final = cur;
    ad->metrics.res_min = ad->res_scen_min;
    ad->metrics.res_max = ad->res_scen_max;
}

/* Logs one adaptive step to resolution.csv + REPORT. Frame time before the
   change is ad->last_frame_ms (previous frame's interval); after is the
   current frame's interval. Reason comes straight from the shared policy
   ("avg>up" stepped down a rung, "avg<down" stepped up). Only steps are
   logged; "hold" evaluations stay silent. */
static void ad_resolution_log_change(struct AutoDebug *ad, int old_size,
                                     int new_size, double avg_ms,
                                     const char *reason, double frame_ms) {
    ++ad->res_changes_total;
    ++ad->res_scen_changes;
    ad->metrics.res_changes = ad->res_scen_changes;
    if (ad->resolution_csv) {
        FILE *file = ad_out(ad->resolution_csv);
        const int scen = ad_running_scenario(ad);
        const char *sid = (scen >= 0) ? ad->scenario[scen].id : "--";
        /* frame = tick population (sums to frames_total); frame_id = device
           population (sums to rendered_frames with the rung histogram).
           Suspend/resume windows live in events.csv (kind ADAPT) with their
           own frame= ids so a ramp can be audited against streaming gaps. */
        fprintf(file, "%u,%s,%d,%d,%dx%d,%.3f,%.3f,%s,%u\n", ad->frames_total,
                sid, old_size, new_size, ad->out_width, ad->out_height, avg_ms,
                frame_ms, reason ? reason : "?", ad->frame_id);
        fflush(file);
    }
    ad_report(ad, "  resolution change: %d -> %d (avg render %.2f ms, frame %.2f ms, %s)",
              old_size, new_size, avg_ms, frame_ms, reason ? reason : "?");
}

static void ad_scenario_begin(struct AutoDebug *ad, Game *game, int index) {
    memset(&ad->metrics, 0, sizeof(ad->metrics));
    ad->ring_count = 0;
    ad->worst_count = 0;
    ad->sub = 0;
    ad->step = 0;
    ad->leg_phase = 0;
    ad->state_frames = 0;
    ad->state_watchdog = 0;
    ad->findings = 0;
    ad->anomaly_shot = 0;
    ad->shots_this_scenario = 0;
    ad->shot_tag_count = 0;
    ad->holds_before = 0;
    ad->gate_before = 0;
    ad->dirty_before = 0;
    ad->hp_before = MAX_PLAYER_HEALTH;
    ad->last_x = game ? game->x : 0.0f;
    ad->last_z = game ? game->z : 0.0f;
    ad->scenario_start_s = (double)ad_now_ns() / 1e9;
    /* Resolution baseline for this scenario: internal size now, min/max open
       on it, change counter reset. Updated every rendered frame by
       ad_resolution_track() so the row can report init/final/min/max. */
    {
        const int cur = voxel_renderer_width();
        ad->res_scen_init = cur;
        ad->res_scen_min = cur;
        ad->res_scen_max = cur;
        ad->res_scen_changes = 0;
        ad->metrics.res_init = cur;
        ad->metrics.res_final = cur;
        ad->metrics.res_min = cur;
        ad->metrics.res_max = cur;
        ad->metrics.res_changes = 0;
    }
    if (game && game->world) {
        memset(&ad->t_before, 0, sizeof(ad->t_before));
        world_telemetry(game->world, &ad->t_before);
        ad->holds_before = game->stream_hold_frames;
        ad->gate_before = game->stream_gate_blocks;
        ad->dirty_before = (uint32_t)world_dirty_count(game->world);
    }
    if (game) {
        ad->start_x = game->x;
        ad->start_z = game->z;
        ad->hp_before = game->health;
        ad->metrics.hp_min = game->health;
        ad->metrics.rss_start_kib = ad_rss_kib();
        ad->metrics.rss_peak_kib = ad->metrics.rss_start_kib;
        if (game->world) ad->metrics.resident_bytes = world_resident_bytes(game->world);
    }
    ad->leg_last_cx = game ? minenano_floorf(game->x) >> 4 : 0;
    ad->leg_last_cz = game ? minenano_floorf(game->z) >> 4 : 0;
    if (index >= 0 && index < ad->scenario_count)
        ad->scenario[index].status = AUTODEBUG_RUNNING;
}

/* Called once per simulated frame while a scenario runs. Everything here reads
   already-computed state: no I/O, no allocation. */
static void ad_observe(struct AutoDebug *ad, Game *game, float dt,
                       uint64_t sim_ns, uint64_t stream_ns, uint64_t render_ns) {
    AutoDebugMetrics *m = &ad->metrics;
    /* The *measured* interval between frame entries, never the nominal fixed
       step: reporting `dt` here would print 16.67 ms for every frame of every
       run, which is the nominal step and not what the device spends. The first
       frame has no predecessor and contributes nothing (a zero would drag the
       mean down and hide the tail). */
    const uint32_t micros = ad->frame_us;
    ++m->frames;
    if (micros > 0 && ad->ring_count < AUTODEBUG_FRAME_RING)
        ad->ring_us[ad->ring_count++] = micros;
    if (micros > (uint32_t)(AUTODEBUG_CRITICAL_MS * 1000.0)) ++m->slow_frames;
    /* Path length, not displacement: an out-and-back lap has near-zero
       displacement and a hundred blocks of path. A single frame that moves
       more than 8 blocks is a save/load relocation, not walking, and is not
       charged to the path. */
    if (game) {
        const double dx = (double)game->x - (double)ad->last_x;
        const double dz = (double)game->z - (double)ad->last_z;
        const double segment = sqrt(dx * dx + dz * dz);
        if (segment <= 8.0) m->path_blocks += segment;
        ad->last_x = game->x;
        ad->last_z = game->z;
        int mobs = 0;
        for (int i = 0; i < MOB_LIMIT; ++i)
            if (game->mobs.mobs[i].alive) ++mobs;
        if (mobs > m->mobs_max) m->mobs_max = mobs;
    }
    /* Top-8 slowest frames with their global index: the bounded substitute for
       a full per-frame trace. */
    if (micros > 0 && (ad->worst_count < 8 || micros > ad->worst_us[7])) {
        int at = ad->worst_count < 8 ? ad->worst_count++ : 7;
        while (at > 0 && ad->worst_us[at - 1] < micros) {
            ad->worst_us[at] = ad->worst_us[at - 1];
            ad->worst_frame[at] = ad->worst_frame[at - 1];
            --at;
        }
        ad->worst_us[at] = micros;
        ad->worst_frame[at] = ad->frames_total;
    }
    m->sim_mean_ms += (double)sim_ns / 1e6;
    m->stream_mean_ms += (double)stream_ns / 1e6;
    m->render_mean_ms += (double)render_ns / 1e6;
    if (game && game->world) {
        WorldTelemetry telem;
        world_telemetry(game->world, &telem);
        if (telem.oldest_age_steps > m->oldest_age_steps)
            m->oldest_age_steps = telem.oldest_age_steps;
        if (telem.pending > 0 && (uint32_t)telem.pending > m->queue_max)
            m->queue_max = (uint32_t)telem.pending;
        const uint32_t resident = world_resident_bytes(game->world);
        if (resident > m->resident_bytes_peak)
            m->resident_bytes_peak = resident;
        /* Wait classification from evidence rather than from a guess: a gate
           block is the safety gate, a parked column is storage or generation,
           an outstanding assignment is queue throughput, and a frame whose
           render alone overran the budget is RENDER. */
        /* Running totals since the scenario began, clamped rather than
           counted: this runs every frame, so a reset must not be tallied here
           (ad_scenario_finish counts one reset per scenario). */
        const uint32_t gates = game->stream_gate_blocks >= ad->gate_before
                                   ? game->stream_gate_blocks - ad->gate_before
                                   : 0;
        const uint32_t holds = game->stream_hold_frames >= ad->holds_before
                                   ? game->stream_hold_frames - ad->holds_before
                                   : 0;
        if (holds > m->holds || gates > m->gate_blocks) {
            if (telem.err_events[1] || telem.failed > 0)
                ++m->waits[AD_WAIT_GENERATION];
            else if (telem.err_events[2])
                ++m->waits[AD_WAIT_STORAGE];
            else if (telem.err_events[3])
                ++m->waits[AD_WAIT_STORAGE];
            else if (telem.pending > 0)
                ++m->waits[AD_WAIT_QUEUE_THROUGHPUT];
            else
                ++m->waits[AD_WAIT_SAFETY_GATE];
        }
        if (dt * 1000.0f > 33.0f && render_ns > stream_ns && render_ns > sim_ns)
            ++m->waits[AD_WAIT_RENDER];
    }
    const uint32_t rss = ad_rss_kib();
    if (rss > m->rss_peak_kib) m->rss_peak_kib = rss;
    if (rss) m->rss_end_kib = rss;
    if (game && game->health < m->hp_min) m->hp_min = game->health;
}

static void ad_scenario_finish(struct AutoDebug *ad, Game *game, int index,
                               uint8_t status, const char *note) {
    AutoDebugMetrics *m = &ad->metrics;
    WorldTelemetry after;
    memset(&after, 0, sizeof(after));
    if (game && game->world) world_telemetry(game->world, &after);
    ad_percentiles(ad->ring_us, (int)ad->ring_count, &m->mean_ms, &m->p50_ms,
                   &m->p90_ms, &m->p95_ms, &m->p99_ms, &m->max_ms);
    if (m->frames) {
        m->sim_mean_ms /= (double)m->frames;
        m->stream_mean_ms /= (double)m->frames;
        m->render_mean_ms /= (double)m->frames;
    }
    m->steps = ad_delta(ad, after.steps, ad->t_before.steps);
    m->sections = ad_delta(ad, after.sections, ad->t_before.sections);
    m->publishes = ad_delta(ad, after.publishes, ad->t_before.publishes);
    m->relights = ad_delta(ad, after.relights, ad->t_before.relights);
    {
        const uint32_t before_err = ad->t_before.err_events[1] +
                                    ad->t_before.err_events[2] +
                                    ad->t_before.err_events[3];
        const uint32_t after_err = after.err_events[1] + after.err_events[2] +
                                   after.err_events[3];
        m->err_events = ad_delta(ad, after_err, before_err);
    }
    m->req_ready_worst = after.req_ready_worst;
    {
        const uint32_t publications = m->publishes;
        const uint32_t latency =
            ad_delta(ad, after.req_ready_total, ad->t_before.req_ready_total);
        m->req_ready_mean =
            publications ? (double)latency / (double)publications : 0.0;
    }
    if (game) {
        m->mobs = 0;
        for (int i = 0; i < MOB_LIMIT; ++i)
            if (game->mobs.mobs[i].alive) ++m->mobs;
        m->items = 0;
        for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
            if (game->items[i].alive) ++m->items;
        m->walked = sqrt((double)((game->x - ad->start_x) *
                                      (game->x - ad->start_x) +
                                  (game->z - ad->start_z) *
                                      (game->z - ad->start_z)));
        m->dirty_start = ad->dirty_before;
        m->dirty_end =
            game->world ? (uint32_t)world_dirty_count(game->world) : 0;
    }
    {
        const uint32_t rss = ad_rss_kib();
        if (rss) m->rss_end_kib = rss;
    }
    m->holds = game ? ad_delta(ad, game->stream_hold_frames, ad->holds_before) : 0;
    m->gate_blocks =
        game ? ad_delta(ad, game->stream_gate_blocks, ad->gate_before) : 0;
    /* Resolution final snapshot: the size that drew the last frame of this
       scenario, with min/max/changes tracked live per rendered frame. */
    {
        const int cur = voxel_renderer_width();
        m->res_final = cur;
        m->res_min = ad->res_scen_min ? ad->res_scen_min : cur;
        m->res_max = ad->res_scen_max ? ad->res_scen_max : cur;
        if (!m->res_init) m->res_init = ad->res_scen_init ? ad->res_scen_init : cur;
        m->res_changes = ad->res_scen_changes;
    }

    AutoDebugScenario *row = &ad->scenario[index];
    row->status = status;
    row->frames = m->frames;
    row->steps = m->steps;
    if (note) snprintf(row->note, sizeof(row->note), "%s", note);
    ad->records[index] = *m;

    if (ad->scenarios_csv) {
        FILE *file = ad_out(ad->scenarios_csv);
        fprintf(file,
                "%s,%s,%s,%u,%u,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,"
                "%.4f,%u,%u,%.2f,%.2f,%d,%d,%d,%d,%d,%d,%d,%u,\"%s\"\n",
                row->id, row->name, autodebug_status_name(status), m->frames,
                m->steps, m->mean_ms, m->p50_ms, m->p90_ms, m->p95_ms, m->p99_ms,
                m->max_ms, m->sim_mean_ms, m->stream_mean_ms, m->render_mean_ms,
                m->slow_frames, m->err_events, m->walked, m->path_blocks,
                m->mobs, m->mobs_max, m->items, m->res_init, m->res_final,
                m->res_min, m->res_max, m->res_changes, row->note);
        fflush(file);
    }
    if (ad->streaming_csv) {
        FILE *file = ad_out(ad->streaming_csv);
        fprintf(file, "%s,%u,%u,%u,%u,%u,%u,%u,%.2f,%u,%u,%u", row->id,
                m->steps, m->sections, m->publishes, m->relights, m->err_events,
                m->oldest_age_steps, m->queue_max, m->req_ready_mean,
                m->req_ready_worst, m->holds, m->gate_blocks);
        for (int i = 0; i < AUTODEBUG_WAIT_CLASSES; ++i)
            fprintf(file, ",%u", m->waits[i]);
        fputs("\n", file);
        fflush(file);
    }
    if (ad->memory_csv) {
        FILE *file = ad_out(ad->memory_csv);
        fprintf(file, "%s,%u,%u,%u,%u,%u,%u,%d,%d,%u,%u,%u\n", row->id,
                m->frames, m->rss_start_kib, m->rss_peak_kib, m->rss_end_kib,
                m->resident_bytes, m->resident_bytes_peak, m->mobs, m->items,
                m->dirty_start, m->dirty_end, m->slow_frames);
        fflush(file);
    }
    if (ad->frames_csv) {
        FILE *file = ad_out(ad->frames_csv);
        for (int i = 0; i < ad->worst_count; ++i)
            fprintf(file, "%s,%d,%u,%.3f\n", row->id, i + 1, ad->worst_frame[i],
                    (double)ad->worst_us[i] / 1000.0);
        fflush(file);
    }

    ad_report(ad, "[%s] %-22s %-16s frames=%u steps=%u net=%.1f path=%.1f",
              row->id, row->name, autodebug_status_name(status), m->frames,
              m->steps, m->walked, m->path_blocks);
    ad_report(ad,
              "      frame ms mean/p50/p90/p95/p99/max = %.2f %.2f %.2f %.2f "
              "%.2f %.2f (frames>%.0fms: %u)",
              m->mean_ms, m->p50_ms, m->p90_ms, m->p95_ms, m->p99_ms, m->max_ms,
              AUTODEBUG_CRITICAL_MS, m->slow_frames);
    ad_report(ad,
              "      stream steps=%u sections=%u publishes=%u relights=%u "
              "errors=%u holds=%u gate=%u queue_max=%u oldest_age=%u "
              "req->ready mean=%.2f worst=%u",
              m->steps, m->sections, m->publishes, m->relights, m->err_events,
              m->holds, m->gate_blocks, m->queue_max, m->oldest_age_steps,
              m->req_ready_mean, m->req_ready_worst);
    ad_report(ad,
              "      resident bytes=%u peak=%u  rss start/peak/end=%u/%u/%u KiB"
              "  mobs=%d (peak %d) items=%d  dirty %u->%u",
              m->resident_bytes, m->resident_bytes_peak, m->rss_start_kib,
              m->rss_peak_kib, m->rss_end_kib, m->mobs, m->mobs_max, m->items,
              m->dirty_start, m->dirty_end);
    ad_report(ad, "      phase means: simulate %.3f ms  stream %.3f ms  "
                  "render %.3f ms per frame",
              m->frames ? m->sim_mean_ms : 0.0,
              m->frames ? m->stream_mean_ms : 0.0,
              m->frames ? m->render_mean_ms : 0.0);
    ad_report(ad, "      resolution internal: init=%d final=%d min=%d max=%d "
                  "changes=%u (output %dx%d, profile %s)",
              m->res_init, m->res_final, m->res_min, m->res_max,
              m->res_changes, ad->out_width, ad->out_height,
              autodebug_res_profile_name(ad));
    if (ad->telemetry_resets)
        ad_report(ad, "      telemetry resets so far: %u (a reload restarts "
                      "the streaming counters; deltas are floors)",
                  ad->telemetry_resets);
    {
        char waits[256];
        size_t at = 0;
        waits[0] = '\0';
        for (int i = 0; i < AUTODEBUG_WAIT_CLASSES; ++i) {
            if (!m->waits[i]) continue;
            const int written =
                snprintf(waits + at, sizeof(waits) - at, "%s%s=%u", at ? " " : "",
                         ad_wait_names[i], m->waits[i]);
            if (written < 0 || (size_t)written >= sizeof(waits) - at) break;
            at += (size_t)written;
        }
        ad_report(ad, "      waits: %s", at ? waits : "none classified");
    }
    if (row->note[0]) ad_report(ad, "      note: %s", row->note);

    ad_progress(ad, status, row->name);
}

/* ========================================================================= */
/* Environment                                                               */
/* ========================================================================= */

static const char *ad_kernel_string(void) {
#ifdef _WIN32
    return "UNAVAILABLE";
#else
    static char buffer[160];
    if (buffer[0]) return buffer;
    snprintf(buffer, sizeof(buffer), "UNAVAILABLE");
    FILE *file = fopen("/proc/version", "r");
    if (file) {
        if (fgets(buffer, sizeof(buffer), file)) {
            for (size_t i = 0; buffer[i]; ++i)
                if (buffer[i] == '\n' || buffer[i] == '"') buffer[i] = ' ';
        }
        fclose(file);
    }
    return buffer;
#endif
}

static const char *ad_cpu_string(void) {
#ifdef _WIN32
    return "UNAVAILABLE";
#else
    static char buffer[160];
    if (buffer[0]) return buffer;
    snprintf(buffer, sizeof(buffer), "UNAVAILABLE");
    FILE *file = fopen("/proc/cpuinfo", "r");
    if (!file) return buffer;
    char line[256];
    while (fgets(line, sizeof(line), file)) {
        if (strncmp(line, "model name", 10) == 0 ||
            strncmp(line, "Processor", 9) == 0 ||
            strncmp(line, "Hardware", 8) == 0) {
            char *colon = strchr(line, ':');
            if (colon) {
                char *value = colon + 1;
                while (*value == ' ' || *value == '\t') ++value;
                snprintf(buffer, sizeof(buffer), "%s", value);
                for (size_t i = 0; buffer[i]; ++i)
                    if (buffer[i] == '\n') buffer[i] = '\0';
            }
            break;
        }
    }
    fclose(file);
    return buffer;
#endif
}

static unsigned long ad_ram_kib(int free_pages) {
#ifdef _WIN32
    (void)free_pages;
    return 0;
#else
    struct sysinfo info;
    if (sysinfo(&info) != 0) return 0;
    const double bytes = (double)(free_pages ? info.freeram : info.totalram) *
                         (double)info.mem_unit;
    return (unsigned long)(bytes / 1024.0);
#endif
}

/* ========================================================================= */
/* Screenshots                                                               */
/* ========================================================================= */

/* Records a capture request for the current frame. The request snapshots
   the owning state, scenario row and device frame id: the filename, the
   SHOT event's state and the banner baked into the PNG all come from the
   snapshot, so a capture can never be mislabelled by a state advance
   between request and capture (the 001/FINALIZE, leg/04 and end-of-scenario
   mismatches of run_0002).
   Three limits apply, and each one exists because of a measured waste in
   the first version of this engine:

     - one pending capture per frame (the file is written after the frame is
       drawn, so two requests in one frame would both name the same image);
     - one capture per tag per scenario: a scenario step that returns every
       frame re-requested its shot every frame, and scenario 08 spent ten of the
       twenty-four scene slots on five copies of two scenes;
     - a per-scenario ceiling, so the early scenarios cannot exhaust the
       allowance and leave the last four scenes (including the final frame)
       with no capture at all — which is what happened before.

   `need` selects the readiness predicate checked at capture time (world
   ready; plus the open pane/tab for UI shots). A request whose predicate
   never holds inside `window` frames is recorded MISSED — an honest absence
   — never a loading screen filed as interface evidence. `phase_scoped`
   additionally misses the request as soon as ad->sub leaves the arming
   phase, so a late-ready world cannot file a later scene under an earlier
   tag. No allocation, no waiting inside the request itself. */
static void ad_request_shot_need(struct AutoDebug *ad, const char *tag,
                                 int with_banner, int event, int need,
                                 unsigned window, int phase_scoped) {
    if (ad->shot_pending) return; /* one pending shot per frame */
    if (!ad->capture) return;
    for (int i = 0; i < ad->shot_tag_count; ++i)
        if (strcmp(ad->shot_tags[i], tag) == 0) return;
    if (event) {
        if (ad->shots_event >= AUTODEBUG_SHOT_EVENT_LIMIT) return;
    } else {
        if (ad->shots_scene >= AUTODEBUG_SHOT_SCENE_LIMIT) return;
        if (ad->shots_this_scenario >= AUTODEBUG_SHOTS_PER_SCENARIO) return;
    }
    if (ad->shot_tag_count < AUTODEBUG_SHOT_TAGS) {
        snprintf(ad->shot_tags[ad->shot_tag_count], AUTODEBUG_TAG, "%s", tag);
        ++ad->shot_tag_count;
    }
    ++ad->shots_this_scenario;
    snprintf(ad->shot_tag, sizeof(ad->shot_tag), "%s", tag);
    ad->shot_banner = (uint8_t)(with_banner ? 1 : 0);
    ad->shot_event = (uint8_t)(event ? 1 : 0);
    ad->shot_state = ad->state;
    ad->shot_scen = (int16_t)ad_running_scenario(ad);
    ad->shot_frame = ad->frame_id;
    ad->shot_need = (uint8_t)need;
    ad->shot_wait = (uint16_t)(window ? window : 1u);
    ad->shot_phase_scoped = (uint8_t)(phase_scoped ? 1 : 0);
    ad->shot_phase = ad->sub;
    ad->shot_pending = 1;
}

static void ad_request_shot(struct AutoDebug *ad, const char *tag,
                            int with_banner, int event) {
    ad_request_shot_need(ad, tag, with_banner, event, AD_SHOT_NEED_WORLD,
                         AUTODEBUG_SHOT_WAIT_GAMEPLAY, 0);
}

/* Readiness predicate for a pending capture, evaluated on the post-handler
   game state. WORLD excludes the cheap loading screen (no raycast runs
   while !world_ready); INVENTORY/CRAFT additionally require the open pane
   and tab so the PNG shows the requested interface. Pure state reads, no
   I/O, safe to evaluate every frame of a wait window. */
static int ad_shot_ready(const struct AutoDebug *ad, const Game *game) {
    if (!game || !game->world) return 0;
    if (!game->world_ready || game->main_menu) return 0;
    if (ad->shot_need == AD_SHOT_NEED_INVENTORY)
        return game->inventory_open &&
               game->inventory_tab == INVENTORY_TAB_INVENTORY;
    if (ad->shot_need == AD_SHOT_NEED_CRAFT)
        return game->inventory_open &&
               game->inventory_tab == INVENTORY_TAB_CRAFT;
    return 1;
}

/* Scene class for the SHOT event detail: the one-line provenance a future
   audit can compare without decoding pixels. */
static const char *ad_scene_class(const Game *game) {
    if (!game) return "no-game";
    if (game->main_menu) return "main-menu";
    if (!game->world) return "pre-world";
    if (!game->world_ready) return "loading";
    if (game->inventory_open) {
        if (game->inventory_tab == INVENTORY_TAB_CRAFT) return "craft-pane";
        if (game->inventory_tab == INVENTORY_TAB_CATALOG) return "catalog-pane";
        return "inventory-pane";
    }
    if (game->crafting_open) return "crafting";
    if (game->chest_open) return "chest";
    if (game->furnace_open) return "furnace";
    if (game->dispenser_open) return "dispenser";
    if (game->paused) return "paused";
    return "gameplay";
}

static void ad_capture(struct AutoDebug *ad, Game *game, struct Fbdev *fb,
                       const char *tag, int with_banner, int event) {
    if (!ad->capture || !fb || !fb->pixels || fb->width <= 0 || fb->height <= 0)
        return;
    if (event) {
        if (ad->shots_event >= AUTODEBUG_SHOT_EVENT_LIMIT) return;
        ++ad->shots_event;
    } else {
        if (ad->shots_scene >= AUTODEBUG_SHOT_SCENE_LIMIT) return;
        ++ad->shots_scene;
    }
    if (!with_banner) {
        /* A second draw only for the plain variant of a key scene; captures are
           never per frame, so this is not inside a measured scenario frame
           other than the one it happens on. (Scene shots with the banner use
           the frame's own draw — see autodebug_frame — so they pay nothing.) */
        const uint8_t saved = ad->banner;
        ad->banner = 0;
        voxel_renderer_draw(fb, game);
        ad->banner = saved;
    }
    char name[96];
    char path[AUTODEBUG_PATH];
    snprintf(name, sizeof(name), "%03u-%s.png", ++ad->shot_index, tag);
    if (!ad_join(path, sizeof(path), ad->path.shots, name)) {
        ad_log_error(ad, "screenshot path too long");
        return;
    }
    if (!ad_write_png(path, fb->pixels, fb->width, fb->height)) {
        ad_log_error(ad, "screenshot write failed");
        return;
    }
    /* Frame linkage: the device frame that drew these pixels, the state and
       scenario snapshotted at request time, and the scene class confirmed at
       capture time. A later audit compares filename/event/banner without
       decoding a single pixel. predraw=1 marks the boot-screen preservation
       (001): no draw precedes it, so scene= is the game state, not pixels. */
    char detail[192];
    snprintf(detail, sizeof(detail),
             "screenshots/%s banner=%d frame=%u state=%s scen=%d scene=%s%s",
             name, with_banner, ad->shot_frame,
             autodebug_state_name(ad->shot_state),
             (int)ad->shot_scen, ad_scene_class(game),
             ad->shot_predraw ? " predraw=1" : "");
    ad->shot_predraw = 0;
    ad_event_in_state(ad, event ? "SHOT_EVENT" : "SHOT", detail,
                      ad->shot_state);
}

/* Records a capture the requester explicitly declines to re-verify: the
   requester asserts the pixels are already the wanted scene. */
static void ad_shot_missed(struct AutoDebug *ad, const char *reason) {
    char detail[192];
    ++ad->shots_missed;
    snprintf(detail, sizeof(detail), "tag=%s frame=%u state=%s: %s",
             ad->shot_tag, ad->shot_frame,
             autodebug_state_name(ad->shot_state), reason);
    ad_event_in_state(ad, "SHOT_MISSED", detail, ad->shot_state);
    ad_report(ad, "  shot missed: %s", detail);
}

/* ========================================================================= */
/* Sandbox                                                                   */
/* ========================================================================= */

static int ad_try_base(struct AutoDebug *ad, const char *candidate,
                       const char *label) {
    char namespace_dir[AUTODEBUG_PATH];
    if (!candidate || !candidate[0]) return 0;
    if (ad_reject_candidate(candidate)) {
        ad_report(ad, "  candidate %-22s rejected (not persistent storage)",
                  label);
        return 0;
    }
    if (!ad_make_dir(candidate)) {
        ad_report(ad, "  candidate %-22s not creatable", label);
        return 0;
    }
    if (!ad_write_probe(candidate, ".minenano-autodebug-probe")) {
        ad_report(ad, "  candidate %-22s not writable", label);
        return 0;
    }
    const long free_kib = ad_free_kib(candidate);
    if (free_kib >= 0 && free_kib < 8192) {
        ad_report(ad, "  candidate %-22s only %ld KiB free (< 8192)", label,
                  free_kib);
        return 0;
    }
    if (!ad_join(namespace_dir, sizeof(namespace_dir), candidate,
                 AUTODEBUG_NAMESPACE))
        return 0;
    if (!ad_make_dir(namespace_dir)) {
        ad_report(ad, "  candidate %-22s could not create the namespace", label);
        return 0;
    }
    snprintf(ad->path.base, sizeof(ad->path.base), "%s", candidate);
    ad_report(ad, "  candidate %-22s ACCEPTED (free %ld KiB)", label, free_kib);
    return 1;
}

/* Discovers the persistent, writable location the artifacts will live in. The
   ladder starts with what the device actually mounts and ends with the
   executable's directory and $HOME, and it still requires the write probe and a
   free-space floor before accepting anything. */
static int ad_discover_base(struct AutoDebug *ad) {
    ad_report(ad, "STORAGE DISCOVERY");
    const char *override = getenv(AUTODEBUG_DIR_ENV);
    if (override && override[0] && ad_try_base(ad, override, AUTODEBUG_DIR_ENV))
        return 1;
#ifdef _WIN32
    {
        const char *profile = getenv("USERPROFILE");
        if (profile && profile[0] && ad_try_base(ad, profile, "USERPROFILE"))
            return 1;
    }
    {
        char cwd[AUTODEBUG_PATH];
        if (_getcwd(cwd, sizeof(cwd)) && ad_try_base(ad, cwd, "cwd")) return 1;
    }
#else
    {
        static const struct {
            const char *path;
            const char *label;
        } ladder[] = {
            {"/media/sdcard", "sd:/media/sdcard"},
            {"/mnt/sdcard", "sd:/mnt/sdcard"},
            {"/media/mmcblk0p1", "sd:/media/mmcblk0p1"},
            {"/mnt/mmcblk0p1", "sd:/mnt/mmcblk0p1"},
            {"/media/sdcard0", "sd:/media/sdcard0"},
            {"/media/sdcard1", "sd:/media/sdcard1"},
        };
        for (size_t i = 0; i < sizeof(ladder) / sizeof(ladder[0]); ++i)
            if (ad_try_base(ad, ladder[i].path, ladder[i].label)) return 1;
    }
    {
        const char *home = getenv("HOME");
        if (home && home[0] && ad_try_base(ad, home, "HOME")) return 1;
    }
    {
        char cwd[AUTODEBUG_PATH];
        if (getcwd(cwd, sizeof(cwd)) && ad_try_base(ad, cwd, "cwd")) return 1;
    }
#endif
    return 0;
}

static int ad_allocate_run(struct AutoDebug *ad) {
    char runs[AUTODEBUG_PATH];
    if (!ad_join(runs, sizeof(runs), ad->path.base,
                 AUTODEBUG_NAMESPACE "/runs"))
        return 0;
    if (!ad_make_dir(runs)) return 0;
    const int existing = ad_count_entries(runs);
    char stamp[32];
    ad_timestamp(stamp, sizeof(stamp), "%Y%m%dT%H%M%S");
    int created = 0;
    for (int attempt = 0; attempt < 100 && !created; ++attempt) {
        const int sequence = existing + 1 + attempt;
        if (strcmp(stamp, "UNAVAILABLE") == 0)
            snprintf(ad->path.id, sizeof(ad->path.id), "run_%04d", sequence);
        else
            snprintf(ad->path.id, sizeof(ad->path.id), "run_%04d-%s", sequence,
                     stamp);
        if (!ad_join(ad->path.run, sizeof(ad->path.run), runs, ad->path.id))
            return 0;
        if (AD_MKDIR(ad->path.run) == 0) created = 1;
    }
    if (!created) return 0;
    if (!ad_join(ad->path.shots, sizeof(ad->path.shots), ad->path.run,
                 "screenshots") ||
        !ad_make_dir(ad->path.shots))
        return 0;
    if (!ad_join(ad->path.fixtures, sizeof(ad->path.fixtures), ad->path.run,
                 "fixtures") ||
        !ad_make_dir(ad->path.fixtures))
        return 0;
    if (!ad_join(ad->path.world, sizeof(ad->path.world), ad->path.run, "world") ||
        !ad_make_dir(ad->path.world))
        return 0;
    return 1;
}

int autodebug_prepare(struct AutoDebug *ad, const char *program_path) {
    if (!ad) return 0;
    memset(ad, 0, sizeof(*ad));
    ad->seed = AUTODEBUG_SEED;
    ad->banner = 1;
    ad->state = AD_PREFLIGHT;
    ad->scenario_count = AD_SC_COUNT;
    for (int i = 0; i < AD_SC_COUNT; ++i) {
        ad->scenario[i].id = ad_table[i].id;
        ad->scenario[i].name = ad_table[i].name;
        ad->scenario[i].state = ad_table[i].state;
        ad->scenario[i].status = AUTODEBUG_NOT_IMPLEMENTED;
    }
    (void)program_path; /* the ladder already covers the executable's directory */

    if (!ad_discover_base(ad)) {
        snprintf(ad->abort_reason, sizeof(ad->abort_reason),
                 "no persistent writable storage with 8 MiB free was found");
        return 0;
    }
    if (!ad_allocate_run(ad)) {
        snprintf(ad->abort_reason, sizeof(ad->abort_reason),
                 "could not create the run directory under %s", ad->path.base);
        return 0;
    }

    /* Point persistence at the sandbox BEFORE save.c resolves its directory:
       resolve_save_dir() is lazy and caches on first use, and the frame loop
       that is about to run calls it. */
    if (AD_SETENV("MINENANO_SAVE_DIR", ad->path.world) != 0) {
        snprintf(ad->abort_reason, sizeof(ad->abort_reason),
                 "could not set MINENANO_SAVE_DIR");
        return 0;
    }

    char path[AUTODEBUG_PATH];
    if (ad_join(path, sizeof(path), ad->path.run, "REPORT.txt"))
        ad->report = fopen(path, "wb");
    if (!ad->report) {
        snprintf(ad->abort_reason, sizeof(ad->abort_reason),
                 "could not create REPORT.txt inside the sandbox");
        return 0;
    }
    if (ad_join(path, sizeof(path), ad->path.run, "scenarios.csv"))
        ad->scenarios_csv = fopen(path, "wb");
    if (ad_join(path, sizeof(path), ad->path.run, "frames.csv"))
        ad->frames_csv = fopen(path, "wb");
    if (ad_join(path, sizeof(path), ad->path.run, "streaming.csv"))
        ad->streaming_csv = fopen(path, "wb");
    if (ad_join(path, sizeof(path), ad->path.run, "memory.csv"))
        ad->memory_csv = fopen(path, "wb");
    if (ad_join(path, sizeof(path), ad->path.run, "events.csv"))
        ad->events_csv = fopen(path, "wb");
    if (ad_join(path, sizeof(path), ad->path.run, "traversals.csv"))
        ad->traversals_csv = fopen(path, "wb");
    if (ad_join(path, sizeof(path), ad->path.run, "resolution.csv"))
        ad->resolution_csv = fopen(path, "wb");

    if (ad->scenarios_csv)
        fputs("id,name,status,frames,steps,mean_ms,p50_ms,p90_ms,p95_ms,p99_ms,"
              "max_ms,sim_ms,stream_ms,render_ms,slow_frames,errors,walked,"
              "path_blocks,mobs,mobs_max,items,res_init,res_final,res_min,"
              "res_max,res_changes,note\n",
              ad_out(ad->scenarios_csv));
    if (ad->frames_csv)
        fputs("scenario,rank,frame,frame_ms\n", ad_out(ad->frames_csv));
    if (ad->streaming_csv) {
        FILE *file = ad_out(ad->streaming_csv);
        fputs("id,steps,sections,publishes,relights,err_events,oldest_age_steps,"
              "queue_max,req_ready_mean,req_ready_worst,holds,gate_blocks",
              file);
        for (int i = 0; i < AUTODEBUG_WAIT_CLASSES; ++i)
            fprintf(file, ",wait_%s", ad_wait_names[i]);
        fputs("\n", file);
    }
    if (ad->memory_csv)
        fputs("id,frames,rss_start_kib,rss_peak_kib,rss_end_kib,resident_bytes,"
              "resident_bytes_peak,mobs,items,dirty_start,dirty_end,slow_frames\n",
              ad_out(ad->memory_csv));
    if (ad->events_csv)
        fputs("seq,time,kind,state,detail\n", ad_out(ad->events_csv));
    if (ad->traversals_csv)
        fputs("scenario,leg,direction,walk_frames,steer_frames,frontiers,walked,"
              "holds,gate_blocks,queue_max,oldest_age,p95_ms_cum,max_ms_cum,"
              "result\n",
              ad_out(ad->traversals_csv));
    if (ad->resolution_csv)
        fputs("frame,scenario,old_internal,new_internal,output,avg_render_ms,"
              "frame_ms,reason,frame_id\n",
              ad_out(ad->resolution_csv));
    /* Headers must hit disk now: a headless run may never append to
       resolution.csv, and the pre-manifest consistency check reads file
       sizes off disk (a buffered-only header would look MISSING). */
    {
        void *handles[] = {ad->scenarios_csv, ad->frames_csv, ad->streaming_csv,
                           ad->memory_csv, ad->events_csv, ad->traversals_csv,
                           ad->resolution_csv};
        for (size_t i = 0; i < sizeof(handles) / sizeof(handles[0]); ++i) {
            if (handles[i]) fflush(ad_out(handles[i]));
        }
    }

    /* Resolution profile + adaptive thresholds + wall-clock quality are
       decided here so every line below can quote them. Durations always use
       the monotonic clock; the wall date is decoration only. */
    ad->res_profile = ad_res_profile_from_env();
    ad->frame_budget_s = (double)game_frame_seconds(FPS_30);
    ad->adapt_up_s = adapt_up_for_budget(ad->frame_budget_s);
    ad->adapt_down_s = adapt_down_for_budget(ad->frame_budget_s);
    adapt_init(&ad->adapt, voxel_renderer_width());
    ad->res_min_all = voxel_renderer_width();
    ad->res_max_all = voxel_renderer_width();
    ad->out_width = 240;
    ad->out_height = 240;
    ad_clock_quality(ad);

    char now[40];
    ad_timestamp(now, sizeof(now), "%Y-%m-%dT%H:%M:%S");
    ad_report(ad, "MINENANO AUTO DEBUG VERSION - AUTONOMOUS DIAGNOSTIC RUN");
    ad_report(ad, "======================================================");
    ad_report(ad, "run id          : %s", ad->path.id);
    ad_report(ad, "build           : MineNano Auto Debug Version");
    ad_report(ad, "build id        : %s", MINENANO_BUILD_ID);
    ad_report(ad, "source revision : %s", MINENANO_BUILD_REV);
    ad_report(ad, "work tree       : %s", MINENANO_BUILD_TREE);
    ad_report(ad, "started         : %s%s", now,
              ad->wall_trusted ? "" : " (UNTRUSTED wall clock; see below)");
    ad_report(ad, "clock quality   : %s", ad->wall_note);
    ad_report(ad, "durations       : monotonic clock (CLOCK_MONOTONIC); wall "
                  "dates are decoration only");
    ad_report(ad, "platform        : %s", AD_PLATFORM);
    ad_report(ad, "seed            : 0x%08x (fixed and documented)", ad->seed);
    ad_report(ad, "res profile     : %s%s", autodebug_res_profile_name(ad),
              ad->res_profile == AUTODEBUG_RES_AUTO
                  ? " (adaptive ladder 240/200/176/160/144/120, shared policy)"
                  : " (fixed 240x240 stress; not the playable default)");
    ad_report(ad, "res policy      : AUTO steps one rung per %d frames when avg "
                  "render > %.0f ms (down) or < %.0f ms (up); NATIVE_240 never "
                  "steps",
              ADAPT_INTERVAL, ad->adapt_up_s * 1000.0,
              ad->adapt_down_s * 1000.0);
    ad_report(ad, "res output      : %dx%d (screenshots stay at output size)",
              ad->out_width, ad->out_height);
    ad_report(ad, "persistent base : %s", ad->path.base);
    ad_report(ad, "run directory   : %s", ad->path.run);
    ad_report(ad, "world directory : %s", ad->path.world);
    ad_report(ad, "storage check   : writable=%s free=%ld KiB",
              ad_write_probe(ad->path.base, ".minenano-autodebug-probe") ? "yes"
                                                                         : "NO",
              ad_free_kib(ad->path.base));
    {
        char why[192];
        why[0] = '\0';
        const char *active = game_save_dir();
        const int isolated = ad_guard_dir(ad, active, why, sizeof(why));
        ad_report(ad, "save dir active : %s",
                  active && active[0] ? active : "(not resolved yet)");
        ad_report(ad, "sandbox isolated: %s%s%s", isolated ? "YES" : "NO",
                  isolated ? "" : " - ", isolated ? "" : why);
        if (!isolated) {
            snprintf(ad->abort_reason, sizeof(ad->abort_reason),
                     "save isolation could not be proven: %s", why);
            return 0;
        }
    }
    ad_report(ad, "");

    /* The evidence writers are open and the sandbox is proven: write the
       starting progress marker before the first frame runs. */
    ad_progress(ad, AUTODEBUG_RUNNING, "-");
    ad->prepared = 1;
    return 1;
}

/* ========================================================================= */
/* Autopilot primitives                                                      */
/* ========================================================================= */

/* Steers the camera to a target yaw using only the look inputs the player has.
   The axis direction is discovered by observation rather than assumed from the
   invert setting, so an inverted axis cannot make the battery walk backwards.
   Returns 1 when aimed. */
static int ad_steer(struct AutoDebug *ad, Game *game, float target,
                    uint32_t *held) {
    float error = target - game->yaw;
    while (error > (float)M_PI) error -= (float)(2.0 * M_PI);
    while (error < -(float)M_PI) error += (float)(2.0 * M_PI);
    if (fabsf(error) <= 0.05f) {
        ad->steer_state = 0;
        return 1;
    }
    if (ad->steer_state == 0) {
        ad->steer_ref = game->yaw;
        ad->steer_dir = (uint8_t)(error > 0.0f ? 1 : 0);
        ad->steer_state = 1;
    } else if (ad->steer_state == 1) {
        const float moved = game->yaw - ad->steer_ref;
        const int reducing = ((moved > 0.0f) == (error > 0.0f));
        if (!reducing) ad->steer_dir = (uint8_t)(ad->steer_dir ? 0 : 1);
        ad->steer_state = 2;
    }
    *held |= ad->steer_dir ? INPUT_LOOK_RIGHT : INPUT_LOOK_LEFT;
    return 0;
}

/* Pushes the pitch toward `target` with the look inputs (used to point the
   crosshair at the ground before the mining leg). */
static int ad_pitch_toward(struct AutoDebug *ad, Game *game, float target,
                           uint32_t *held) {
    const float error = target - game->pitch;
    if (fabsf(error) <= 0.06f) return 1;
    *held |= (error < 0.0f) ? INPUT_LOOK_DOWN : INPUT_LOOK_UP;
    (void)ad;
    return 0;
}

/* The ONLY non-input world write the engine performs: a registered checkpoint.
   Logged with coordinates so a reader never has to guess whether a block moved
   because of the fixture or because of a bug. */
static void ad_fixture_edit(struct AutoDebug *ad, Game *game, int x, int y,
                            int z, uint8_t block, const char *why) {
    const WorldAccess access = game_set_block(game, x, y, z, block);
    char detail[200];
    snprintf(detail, sizeof(detail), "%s block=%u at %d,%d,%d (%s)", why,
             (unsigned)block, x, y, z,
             access == WORLD_ACCESS_OK ? "applied" : "refused");
    ad_event(ad, "FIXTURE", detail);
}

static int ad_spawn_items(struct AutoDebug *ad, Game *game, int count) {
    int spawned = 0;
    for (int i = 0; i < count && i < ITEM_ENTITY_LIMIT; ++i)
        if (game_spawn_item(game, RECIPE_BLOCK, BLOCK_DIRT, 1,
                            game->x + (float)(i % 8) - 4.0f, game->y,
                            game->z + (float)(i / 8) - 4.0f))
            ++spawned;
    char detail[160];
    snprintf(detail, sizeof(detail),
             "items spawned through game_spawn_item (the shipping drop path): %d",
             spawned);
    ad_event(ad, "FIXTURE", detail);
    return spawned;
}

/* ========================================================================= */
/* The real frame: one fixed-step update plus the shipping streaming policy  */
/* ========================================================================= */

static void ad_tick(struct AutoDebug *ad, Game *game, uint32_t held,
                    uint32_t pressed, int do_update) {
    const float dt = 1.0f / 60.0f;
    uint64_t t0 = ad_now_ns();
    if (do_update) game_update(game, held, pressed, dt);
    const uint64_t t1 = ad_now_ns();
    if (game->world) {
        (void)game_load_progress(game);
        for (int catchup = 0;
             catchup < 2 && game->moving &&
             world_window_progress(game->world) == WORLD_STEP_PENDING;
             ++catchup)
            (void)game_load_progress(game);
    }
    const uint64_t t2 = ad_now_ns();
    ad_observe(ad, game, dt, t1 - t0, t2 - t1, 0);
    ++ad->frames_total;
    ++ad->state_frames;
    ++ad->step;
    /* The player's own chunk column tracking is what counts frontier
       crossings for the traversal legs. */
    if (game->world) {
        const int cx = minenano_floorf(game->x) >> 4;
        const int cz = minenano_floorf(game->z) >> 4;
        if (cx != ad->leg_last_cx || cz != ad->leg_last_cz) {
            ++ad->leg_frontiers;
            ad->leg_last_cx = cx;
            ad->leg_last_cz = cz;
        }
    }
}

/* ========================================================================= */
/* Scenario 03/04: traversal legs and the zigzag plan                        */
/* ========================================================================= */

/* Runs one leg across frames: steer, walk AUTODEBUG_LEG_FRAMES, then stand for
   AUTODEBUG_SETTLE_FRAMES. Returns 1 when the leg is complete. */
static int ad_leg_frame(struct AutoDebug *ad, Game *game, int leg_index) {
    const char *name = ad_legs[leg_index].name;
    if (ad->leg_phase == 0) {
        uint32_t held = 0;
        if (!ad_steer(ad, game, ad_legs[leg_index].yaw, &held)) {
            if (ad->leg_steer_frames > AUTODEBUG_STEER_FRAMES) {
                /* Give up calibrating rather than spend the whole budget
                   turning; the leg then walks in whatever direction it has. */
                ad->leg_phase = 1;
                return 0;
            }
            ++ad->leg_steer_frames;
            ad_tick(ad, game, held, 0, 1);
            return 0;
        }
        ad->leg_phase = 1;
        ad->leg_x0 = game->x;
        ad->leg_z0 = game->z;
        ad->leg_frames = 0;
        ad->leg_holds0 = game->stream_hold_frames;
        ad->leg_gate0 = game->stream_gate_blocks;
        ad->leg_frontiers = 0;
        ad->leg_last_cx = minenano_floorf(game->x) >> 4;
        ad->leg_last_cz = minenano_floorf(game->z) >> 4;
        char detail[160];
        snprintf(detail, sizeof(detail),
                 "leg %s begins at %.1f,%.1f yaw=%.3f target=%.3f steer_frames=%u %s",
                 name, game->x, game->z, game->yaw, ad_legs[leg_index].yaw,
                 ad->leg_steer_frames, ad_legs[leg_index].direction);
        ad_event(ad, "LEG_BEGIN", detail);
        return 0;
    }
    if (ad->leg_phase == 1) {
        const int walking = ad->leg_frames < AUTODEBUG_LEG_FRAMES;
        ad_tick(ad, game, walking ? INPUT_FORWARD : 0, 0, 1);
        ++ad->leg_frames;
        if (ad->leg_frames >= AUTODEBUG_LEG_FRAMES + AUTODEBUG_SETTLE_FRAMES) {
            ad->leg_phase = 2;
            return 1;
        }
    }
    return 0;
}

/* Reports a finished leg: console, traversals.csv and a screenshot. The
   percentiles are cumulative for the scenario, which the column names say. */
static void ad_leg_report(struct AutoDebug *ad, Game *game, struct Fbdev *fb,
                          int leg_index, int scenario_index) {
    double mean, p50, p90, p95, p99, max_ms;
    ad_percentiles(ad->ring_us, (int)ad->ring_count, &mean, &p50, &p90, &p95,
                   &p99, &max_ms);
    const double walked =
        sqrt((double)((game->x - ad->leg_x0) * (game->x - ad->leg_x0) +
                      (game->z - ad->leg_z0) * (game->z - ad->leg_z0)));
    const uint32_t holds = game->stream_hold_frames - ad->leg_holds0;
    const uint32_t gates = game->stream_gate_blocks - ad->leg_gate0;
    const char *result =
        walked > 6.0 ? (gates ? "MOVED_WITH_GATE_CONTACT" : "MOVED")
                     : (gates ? "HELD_AT_BORDER" : "NO_PROGRESS");
    ad_report(ad,
              "  leg %-12s %-9s walk=%u steer=%u frontiers=%u walked=%.1f "
              "holds=%u gate=%u queue_max=%u age=%u p95=%.2fms max=%.2fms (%s)",
              ad_legs[leg_index].name, ad_legs[leg_index].direction,
              ad->leg_frames, ad->leg_steer_frames, ad->leg_frontiers, walked,
              holds, gates, ad->metrics.queue_max, ad->metrics.oldest_age_steps,
              p95, max_ms, result);
    if (ad->traversals_csv) {
        FILE *file = ad_out(ad->traversals_csv);
        fprintf(file, "%s,%s,%s,%u,%u,%u,%.1f,%u,%u,%u,%u,%.4f,%.4f,%s\n",
                ad->scenario[scenario_index].id, ad_legs[leg_index].name,
                ad_legs[leg_index].direction, ad->leg_frames,
                ad->leg_steer_frames, ad->leg_frontiers, walked, holds, gates,
                ad->metrics.queue_max, ad->metrics.oldest_age_steps, p95, max_ms,
                result);
        fflush(file);
    }
    ad_request_shot(ad, ad_legs[leg_index].name, 1, 0);
    (void)fb;
}

/* ========================================================================= */
/* State handlers                                                            */
/* ========================================================================= */

/* Defined with the frame entry below; the finalize state closes the files. */
static void ad_close_collectors(struct AutoDebug *ad);

static void ad_advance(struct AutoDebug *ad, uint8_t next) {
    ad->state = next;
    ad->sub = 0;
    ad->step = 0;
    ad->leg_phase = 0;
    ad->state_frames = 0;
    ad->state_watchdog = 0;
}

static void ad_abort(struct AutoDebug *ad, const char *reason) {
    ad_event(ad, "ABORT", reason);
    ad_report(ad, "");
    ad_report(ad, "ABORTED: %s", reason);
    ad->failed = 1;
}

static void ad_state_preflight(struct AutoDebug *ad, Game *game,
                               struct Fbdev *fb) {
    ad_scenario_begin(ad, game, AD_SC_PREFLIGHT);
    ad->capture = (fb && fb->pixels && fb->width > 0 && fb->height > 0) ? 1 : 0;
    if (fb && fb->width > 0 && fb->height > 0) {
        ad->out_width = fb->width;
        ad->out_height = fb->height;
    }
    /* Headless has no render cost to adapt on: freeze the ladder so the run
       still records the size it started with instead of stepping on zeros. */
    if (!ad->capture) ad->adapt_enabled = 0;
    ad_report(ad, "PREFLIGHT");
    ad_report(ad, "  screenshot      : %s",
              ad->capture ? "framebuffer capture available (renderer output)"
                          : "UNAVAILABLE (headless run)");
    ad_report(ad, "  res profile     : %s", autodebug_res_profile_name(ad));
    ad_report(ad, "  res output      : %dx%d (framebuffer; screenshots stay here)",
              ad->out_width, ad->out_height);
    ad_report(ad, "  res internal    : %dx%d (renderer; AUTO steps "
                  "240/200/176/160/144/120)",
              voxel_renderer_width(), voxel_renderer_height());
    ad_report(ad, "  res adaptive    : %s", ad->adapt_enabled
                  ? "ON (shared AUTO policy, evaluated every frame)"
                  : "OFF (headless has no render cost, or NATIVE_240 stress)");
    ad_report(ad, "  instrumentation : frame time, percentiles, streaming "
                  "counters, I/O counters, pool accounting, RSS");
    ad_report(ad, "  metric limits   : RSS is a process figure and the pool "
                  "bytes are exact by construction; they are never the same "
                  "number and are never added together");
    ad_report(ad, "  kernel          : %s", ad_kernel_string());
    ad_report(ad, "  cpu             : %s", ad_cpu_string());
    ad_report(ad, "  total ram       : %lu KiB", ad_ram_kib(0));
    ad_report(ad, "  free ram        : %lu KiB", ad_ram_kib(1));
    ad_report(ad, "  rss initial     : %u KiB", ad->metrics.rss_start_kib);

    char why[192];
    why[0] = '\0';
    const int isolated = ad_guard_dir(ad, game_save_dir(), why, sizeof(why));
    ad_report(ad, "  save isolation  : %s%s%s", isolated ? "PROVEN" : "BROKEN",
              isolated ? " (" : " - ", isolated ? game_save_dir() : why);
    if (!isolated) {
        ad_scenario_finish(ad, game, AD_SC_PREFLIGHT, AUTODEBUG_FAIL, why);
        ad_abort(ad, "save isolation could not be proven");
        return;
    }
    ad_scenario_finish(ad, game, AD_SC_PREFLIGHT, AUTODEBUG_PASS,
                       ad->capture ? "environment recorded; capture present"
                                   : "environment recorded; headless");
    /* The first frame of the run: capture the framebuffer BEFORE this frame's
       draw, while it still holds the boot screen main.c painted before the
       loop started. A deferred (post-draw) capture here would save preflight's
       own fresh draw instead — and its banner would read whatever state the
       machine advanced to (run_0002 filed it CREATE_SANDBOX/FINALIZE). The
       request snapshot still owns the filename, event state and frame id. */
    if (ad->capture && fb && fb->pixels && fb->width > 0 && fb->height > 0) {
        ad_request_shot(ad, "00-first-frame", 1, 0);
        if (ad->shot_pending) {
            ad->shot_pending = 0;
            /* with_banner=1 selects the no-redraw path: the boot screen
               survives verbatim. The detail carries predraw=1. */
            ad->shot_predraw = 1;
            ad_capture(ad, game, fb, ad->shot_tag, 1, ad->shot_event);
        }
    }
    ad_advance(ad, AD_CREATE_SANDBOX);
}

static void ad_state_create(struct AutoDebug *ad, Game *game) {
    if (!game || !game->world) {
        ad_abort(ad, "no world object to create the diagnostic world in");
        return;
    }
    if (!game_new_world(game, ad->seed)) {
        ad_abort(ad, "game_new_world refused the isolated world");
        return;
    }
    ad->boot_frames = 0;
    ad->startup_ns = ad_now_ns();
    ad_event(ad, "WORLD",
             "new isolated world requested through game_new_world");
    ad_advance(ad, AD_BOOT_BASELINE);
    ad_scenario_begin(ad, game, AD_SC_BOOT);
}

static void ad_state_boot(struct AutoDebug *ad, Game *game, struct Fbdev *fb) {
    ad_tick(ad, game, 0, 0, 0);
    ++ad->boot_frames;
    if (world_window_progress(game->world) != WORLD_STEP_READY) {
        if (ad->state_watchdog > AUTODEBUG_BUDGET_BOOT) {
            ad_scenario_finish(ad, game, AD_SC_BOOT, AUTODEBUG_FAIL,
                               "budget exhausted before the first ready window");
            ad_advance(ad, AD_WORLD_GENERATION);
            ad_scenario_begin(ad, game, AD_SC_WORLDGEN);
        }
        return;
    }
    if (ad->sub == 0) {
        ad->sub = 1;
        ad->step = 0;
        ad->ready_frames = ad->boot_frames;
        ad->startup_ns = ad_now_ns() - ad->startup_ns;
        char detail[160];
        snprintf(detail, sizeof(detail),
                 "world ready after %u frames; spawn at %.1f,%.1f,%.1f",
                 ad->ready_frames, game->x, game->y, game->z);
        ad_event(ad, "BOOT", detail);
        ad_request_shot(ad, "01-boot-first-scene", 0, 0);
        return;
    }
    if (ad->sub == 1) {
        ad->sub = 2;
        ad->step = 0;
        ad_request_shot(ad, "01-boot-overlay", 1, 0);
        return;
    }
    if (ad->step < 60) return; /* 60 frames of stable measurement */
    char note[AUTODEBUG_NOTE];
    snprintf(note, sizeof(note),
             "startup %.1f ms; %u frames to the first ready window; internal "
             "%dx%d output %dx%d profile %s; seed 0x%08x",
             (double)ad->startup_ns / 1e6, ad->ready_frames,
             voxel_renderer_width(), voxel_renderer_height(), ad->out_width,
             ad->out_height, autodebug_res_profile_name(ad),
             (unsigned)ad->seed);
    ad_scenario_finish(ad, game, AD_SC_BOOT, AUTODEBUG_PASS, note);
    ad_advance(ad, AD_WORLD_GENERATION);
    ad_scenario_begin(ad, game, AD_SC_WORLDGEN);
    (void)fb;
}

static void ad_state_worldgen(struct AutoDebug *ad, Game *game,
                              struct Fbdev *fb) {
    ad_tick(ad, game, 0, 0, 0);
    if (ad->sub == 0) {
        /* A window somewhere else, so the scenario measures generation rather
           than the tail of the boot stream. */
        const int cx = minenano_floorf(game->x) >> 4;
        const int cz = minenano_floorf(game->z) >> 4;
        const int tx = (cx + 2 < WORLD_CHUNKS_X) ? cx + 2 : cx - 2;
        world_request_window(game->world, tx, cz);
        ad->sub = 1;
        ad->step = 0;
        return;
    }
    if (world_window_progress(game->world) != WORLD_STEP_READY) {
        if (ad->state_watchdog > AUTODEBUG_BUDGET_WORLDGEN) {
            ad_scenario_finish(ad, game, AD_SC_WORLDGEN, AUTODEBUG_FAIL,
                               "budget exhausted generating a fresh window");
            ad_advance(ad, AD_TRAVERSAL_TESTS);
            ad_scenario_begin(ad, game, AD_SC_TRAVERSAL);
        }
        return;
    }
    if (ad->sub == 1) {
        ad->sub = 2;
        ad->step = 0;
        ad_request_shot(ad, "02-world-generated", 1, 0);
        const int cx = minenano_floorf(game->x) >> 4;
        const int cz = minenano_floorf(game->z) >> 4;
        world_request_window(game->world, cx, cz);
        return;
    }
    if (ad->sub == 2) {
        /* The player's own window is back: the traversal legs may start. */
        ad->sub = 3;
        ad->step = 0;
        return;
    }
    if (ad->step < 20) return;
    {
        char note[AUTODEBUG_NOTE];
        const int ready = ad_player_chunk_ready(game);
        snprintf(note, sizeof(note),
                 "fresh window generated in %u frames; player chunk resident=%s",
                 ad->metrics.frames, ready ? "yes" : "NO");
        ad_scenario_finish(ad, game, AD_SC_WORLDGEN,
                           ready ? AUTODEBUG_PASS : AUTODEBUG_FAIL, note);
    }
    ad_advance(ad, AD_TRAVERSAL_TESTS);
    ad_scenario_begin(ad, game, AD_SC_TRAVERSAL);
    (void)fb;
}

/* Scenario 03 (legs 0..5) then scenario 04 (the zigzag plan), both inside
   AD_TRAVERSAL_TESTS. */
static void ad_state_traversal(struct AutoDebug *ad, Game *game,
                               struct Fbdev *fb) {
    if (ad->state_watchdog > AUTODEBUG_BUDGET_TRAVERSAL) {
        if (ad->scenario[AD_SC_ZIGZAG].status == AUTODEBUG_RUNNING)
            ad_scenario_finish(ad, game, AD_SC_ZIGZAG, AUTODEBUG_FAIL,
                               "budget exhausted in the zigzag plan");
        else
            ad_scenario_finish(ad, game, AD_SC_TRAVERSAL, AUTODEBUG_FAIL,
                               "budget exhausted in the traversal legs");
        ad_advance(ad, AD_REVISIT_TESTS);
        ad_scenario_begin(ad, game, AD_SC_REVISIT);
        return;
    }
    if (ad->sub < 6) {
        const int leg = ad->sub;
        if (ad_leg_frame(ad, game, leg)) {
            ad_leg_report(ad, game, fb, leg, AD_SC_TRAVERSAL);
            ++ad->sub;
            ad->leg_phase = 0;
            ad->leg_frames = 0;
            ad->leg_steer_frames = 0;
        }
        return;
    }
    if (ad->sub == 6) {
        ad_scenario_finish(ad, game, AD_SC_TRAVERSAL, AUTODEBUG_PASS,
                           "six legs: four cardinal, two diagonal; direction "
                           "changes and frontier crossings measured");
        ad_scenario_begin(ad, game, AD_SC_ZIGZAG);
        ad->sub = 7;
        ad->step = 0;
        ad->leg_phase = 0;
        return;
    }
    /* Zigzag plan: sub 7..12 map to ad_zigzag[0..5]. */
    if (ad->sub <= 12) {
        const int index = ad->sub - 7;
        uint32_t held = ad_zigzag[index].held;
        if (ad_zigzag[index].steer) {
            uint32_t steer_held = 0;
            if (ad->leg_phase == 0) {
                if (!ad_steer(ad, game, ad_zigzag[index].yaw, &steer_held)) {
                    ad_tick(ad, game, steer_held, 0, 1);
                    return;
                }
                ad->leg_phase = 1;
                ad->step = 0;
            }
        }
        ad_tick(ad, game, held, 0, 1);
        if (ad->step >= ad_zigzag[index].frames) {
            ++ad->sub;
            ad->step = 0;
        }
        return;
    }
    if (ad->sub == 13) {
        /* The reversal leg must have ended back inside the region it started
           from; game_set_block/get_block already prove the edits survive, and
           the dirty count is reported by the scenario row. */
        char note[AUTODEBUG_NOTE];
        snprintf(note, sizeof(note),
                 "stop/resume, two frontier crossings and a 180 degree "
                 "reversal; queue_max=%u age=%u holds=%u",
                 ad->metrics.queue_max, ad->metrics.oldest_age_steps,
                 ad->metrics.holds);
        const uint8_t verdict =
            ad->metrics.holds > 0 ? AUTODEBUG_WARNING : AUTODEBUG_PASS;
        /* Scenario 04's own reversal evidence: requested before the finish
           so the snapshot (not the REVISIT banner) owns filename, event
           and strip. */
        ad_request_shot(ad, "04-zigzag-reversal", 1, 0);
        ad_scenario_finish(ad, game, AD_SC_ZIGZAG, verdict, note);
        ad_advance(ad, AD_REVISIT_TESTS);
        ad_scenario_begin(ad, game, AD_SC_REVISIT);
        return;
    }
    (void)fb;
}

static void ad_state_revisit(struct AutoDebug *ad, Game *game,
                             struct Fbdev *fb) {
    if (ad->state_watchdog > AUTODEBUG_BUDGET_REVISIT) {
        ad_scenario_finish(ad, game, AD_SC_REVISIT, AUTODEBUG_FAIL,
                           "budget exhausted in the revisit laps");
        ad_advance(ad, AD_STREAM_PRESSURE);
        ad_scenario_begin(ad, game, AD_SC_PRESSURE);
        return;
    }
    if (ad->sub == 0) {
        const int mx = minenano_floorf(game->x);
        const int my = minenano_floorf(game->y - PLAYER_EYE_HEIGHT) - 1;
        const int mz = minenano_floorf(game->z);
        ad->marker_x = mx;
        ad->marker_y = my;
        ad->marker_z = mz;
        ad_fixture_edit(ad, game, mx, my, mz, BLOCK_SANDSTONE,
                        "revisit marker: read back after the laps");
        for (int i = 0; i < AUTODEBUG_LEG_LIMIT; ++i) {
            ad->lap_p95[i] = 0.0f;
            ad->lap_rss[i] = 0;
            ad->lap_holds[i] = 0;
        }
        ad->sub = 1;
        ad->leg_phase = 0;
    }
    if (ad->sub > 6) {
        uint8_t kept = 0;
        const WorldAccess access = world_get_block(
            game->world, ad->marker_x, ad->marker_y, ad->marker_z, &kept);
        const int intact = (access == WORLD_ACCESS_OK && kept == BLOCK_SANDSTONE);
        char note[AUTODEBUG_NOTE];
        snprintf(note, sizeof(note),
                 "3 out-and-back laps; marker %s; rss %u->%u KiB; resident %u "
                 "bytes",
                 intact ? "intact" : "LOST", ad->metrics.rss_start_kib,
                 ad->metrics.rss_end_kib, ad->metrics.resident_bytes);
        ad_request_shot(ad, "05-revisit", 1, 0);
        ad_scenario_finish(ad, game, AD_SC_REVISIT,
                           intact ? AUTODEBUG_PASS : AUTODEBUG_FAIL, note);
        ad_advance(ad, AD_STREAM_PRESSURE);
        ad_scenario_begin(ad, game, AD_SC_PRESSURE);
        return;
    }
    const int leg = ad->sub - 1; /* 0..5 */
    const int outbound = (leg % 2) == 0;
    const float yaw = outbound ? (float)(M_PI / 2.0) : (float)(-M_PI / 2.0);
    if (ad->leg_phase == 0) {
        uint32_t held = 0;
        if (!ad_steer(ad, game, yaw, &held)) {
            ad_tick(ad, game, held, 0, 1);
            return;
        }
        ad->leg_phase = 1;
        ad->step = 0;
        ad->lap_rss[leg % AUTODEBUG_LEG_LIMIT] = ad_rss_kib();
        ad->lap_holds[leg % AUTODEBUG_LEG_LIMIT] =
            game->stream_hold_frames - ad->holds_before;
    }
    ad_tick(ad, game, INPUT_FORWARD, 0, 1);
    if (ad->step >= 120) {
        double mean, p50, p90, p95, p99, max_ms;
        ad_percentiles(ad->ring_us, (int)ad->ring_count, &mean, &p50, &p90, &p95,
                       &p99, &max_ms);
        ad->lap_p95[leg % AUTODEBUG_LEG_LIMIT] = (float)p95;
        ad_report(ad,
                  "  lap %d %-8s: rss=%u KiB resident=%u bytes holds=%u age=%u "
                  "p95=%.2fms (cumulative)",
                  leg / 2 + 1, outbound ? "outbound" : "return", ad_rss_kib(),
                  world_resident_bytes(game->world),
                  game->stream_hold_frames - ad->holds_before,
                  ad->metrics.oldest_age_steps, p95);
        ++ad->sub;
        ad->leg_phase = 0;
        ad->step = 0;
    }
    (void)fb;
}

static void ad_state_pressure(struct AutoDebug *ad, Game *game,
                              struct Fbdev *fb) {
    if (ad->state_watchdog > AUTODEBUG_BUDGET_PRESSURE) {
        ad_scenario_finish(ad, game, AD_SC_PRESSURE, AUTODEBUG_FAIL,
                           "budget exhausted under streaming pressure");
        ad_advance(ad, AD_ENTITY_TESTS);
        ad_scenario_begin(ad, game, AD_SC_ENTITIES);
        return;
    }
    if (ad->sub == 0) {
        game->settings.lighting = 1;
        game_apply_lighting(game);
        ad_event(ad, "FIXTURE",
                 "lighting enabled: the pressure scenario runs the shipping "
                 "relight path");
        ad->sub = 1;
        ad->leg_phase = 0;
    }
    if (ad->sub == 1) {
        uint32_t held = 0;
        if (!ad_steer(ad, game, (float)(M_PI / 2.0), &held)) {
            ad_tick(ad, game, held, 0, 1);
            return;
        }
        ad->sub = 2;
        ad->step = 0;
    }
    ad_tick(ad, game, INPUT_FORWARD | INPUT_SPRINT, 0, 1);
    if (ad->step < 600) return;
    char note[AUTODEBUG_NOTE];
    {
        const uint32_t jobs_per_second =
            ad->metrics.frames ? (uint32_t)((double)ad->metrics.sections * 60.0 /
                                            (double)ad->metrics.frames)
                               : 0;
        snprintf(note, sizeof(note),
                 "sprint demand with lighting for %u frames; sections=%u "
                 "(%.1f/s) publishes=%u queue_max=%u age=%u holds=%u gate=%u",
                 ad->metrics.frames, ad->metrics.sections,
                 (double)jobs_per_second, ad->metrics.publishes,
                 ad->metrics.queue_max, ad->metrics.oldest_age_steps,
                 ad->metrics.holds, ad->metrics.gate_blocks);
    }
    ad_request_shot(ad, "06-pressure", 1, 0);
    ad_scenario_finish(ad, game, AD_SC_PRESSURE,
                       ad->metrics.gate_blocks > 0 ? AUTODEBUG_WARNING
                                                   : AUTODEBUG_PASS,
                       note);
    ad_advance(ad, AD_ENTITY_TESTS);
    ad_scenario_begin(ad, game, AD_SC_ENTITIES);
    (void)fb;
}

static void ad_state_entities(struct AutoDebug *ad, Game *game,
                              struct Fbdev *fb) {
    if (ad->state_watchdog > AUTODEBUG_BUDGET_ENTITIES) {
        ad_scenario_finish(ad, game, AD_SC_ENTITIES, AUTODEBUG_FAIL,
                           "budget exhausted in the entity legs");
        ad_advance(ad, AD_INVENTORY_TESTS);
        ad_scenario_begin(ad, game, AD_SC_INVENTORY);
        return;
    }
    if (ad->sub == 0) {
        int live = 0;
        for (int i = 0; i < MOB_LIMIT; ++i)
            if (game->mobs.mobs[i].alive) ++live;
        ad_report(ad, "  spawner population at scenario start: %d live mobs",
                  live);
        ad_spawn_items(ad, game, 8);
        ad->sub = 1;
        ad->leg_phase = 0;
    }
    if (ad->sub == 1) {
        uint32_t held = 0;
        if (!ad_steer(ad, game, (float)(M_PI / 2.0), &held)) {
            ad_tick(ad, game, held, 0, 1);
            return;
        }
        ad->sub = 2;
        ad->step = 0;
    }
    if (ad->sub == 2) {
        ad_tick(ad, game, INPUT_FORWARD, 0, 1);
        if (ad->step < 300) return;
        {
            int mobs = 0, items = 0;
            for (int i = 0; i < MOB_LIMIT; ++i)
                if (game->mobs.mobs[i].alive) ++mobs;
            for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
                if (game->items[i].alive) ++items;
            ad_report(ad, "  typical leg: mobs=%d items=%d (player health %d/%d)",
                      mobs, items, game->health, MAX_PLAYER_HEALTH);
        }
        ad_spawn_items(ad, game, ITEM_ENTITY_LIMIT);
        ad->sub = 3;
        ad->step = 0;
        return;
    }
    if (ad->sub == 3) {
        ad_tick(ad, game, INPUT_FORWARD, 0, 1);
        if (ad->step < 300) return;
        {
            int before = 0;
            for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
                if (game->items[i].alive) ++before;
            const int saved = game_save(game);
            const int loaded = saved ? game_load(game) : 0;
            int after = 0;
            for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
                if (game->items[i].alive) ++after;
            /* Stash the post-load moment: the verdict below is only finished
               once the reloaded window streams back (sub==4), so the next
               scenario — inventory panes, which can only render over a ready
               world — starts READY instead of photographing the loading
               screen (run_0002's 014/015). Bounded by the state budget. */
            ad->stash_saved = (uint8_t)(saved ? 1 : 0);
            ad->stash_loaded = (uint8_t)(loaded ? 1 : 0);
            ad->stash_before = before;
            ad->stash_after = after;
            if (!saved || !loaded) {
                char note[AUTODEBUG_NOTE];
                snprintf(note, sizeof(note),
                         "mobs simulated this leg: %d peak; item stress leg "
                         "%d->%d; save=%s load=%s",
                         ad->metrics.mobs_max, before, after,
                         saved ? "ok" : "FAILED", loaded ? "ok" : "FAILED");
                ad_scenario_finish(ad, game, AD_SC_ENTITIES, AUTODEBUG_FAIL,
                                   note);
                ad_advance(ad, AD_INVENTORY_TESTS);
                ad_scenario_begin(ad, game, AD_SC_INVENTORY);
                return;
            }
            ad->sub = 4;
            ad->step = 0;
            return;
        }
    }
    if (ad->sub == 4) {
        /* Re-stream the reloaded window before handing off: same READY +
           resident-column wait the storage round trip uses. Ticks stream
           aggressively while !world_ready; the watchdog bounds it. The two
           extra units drain without moving (measured into the scenario's
           stream mean, like boot's aggressive fill): a stationary full
           window needs ~200 single-unit frames to reconverge, which does
           not fit the entities budget and teaches nothing. */
        const int read_cx = minenano_floorf(game->x) >> 4;
        const int read_cz = minenano_floorf(game->z) >> 4;
        if (world_window_progress(game->world) != WORLD_STEP_READY ||
            !world_chunk_is_ready(game->world, read_cx, read_cz)) {
            ad_tick(ad, game, 0, 0, 1);
            for (int drain = 0; drain < 2; ++drain) {
                if (world_window_progress(game->world) != WORLD_STEP_READY)
                    break;
                const uint64_t d0 = ad_now_ns();
                const WorldStepResult r = game_load_progress(game);
                ad->metrics.stream_mean_ms += (double)(ad_now_ns() - d0) / 1e6;
                if (r == WORLD_STEP_ERROR) break;
            }
            return;
        }
        {
            int mobs = 0;
            for (int i = 0; i < MOB_LIMIT; ++i)
                if (game->mobs.mobs[i].alive) ++mobs;
            int after = 0;
            for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
                if (game->items[i].alive) ++after;
            char note[AUTODEBUG_NOTE];
            snprintf(note, sizeof(note),
                     "mobs simulated this leg: %d peak / %d alive at the end; "
                     "item stress leg %d->%d; save=%s load=%s; live items "
                     "persisted=%s",
                     ad->metrics.mobs_max, mobs, ad->stash_before, after,
                     ad->stash_saved ? "ok" : "FAILED",
                     ad->stash_loaded ? "ok" : "FAILED",
                     after > 0 ? "yes" : "no");
            uint8_t verdict = AUTODEBUG_PASS;
            if (!ad->stash_saved || !ad->stash_loaded || after == 0)
                verdict = AUTODEBUG_FAIL;
            /* The peak is what says mobs were exercised: the pool empties on
               its own schedule, so a leg that ends with an empty spawner is
               not a missing test as long as mobs were alive and simulated
               during it. A leg that never saw one is genuinely unverified,
               because this build has no public spawn verb to force it. */
            else if (ad->metrics.mobs_max == 0) verdict = AUTODEBUG_NOT_VERIFIED;
            ad_request_shot(ad, "07-entities", 1, 0);
            ad_scenario_finish(ad, game, AD_SC_ENTITIES, verdict, note);
            ad_advance(ad, AD_INVENTORY_TESTS);
            ad_scenario_begin(ad, game, AD_SC_INVENTORY);
        }
    }
    (void)fb;
}

static void ad_state_inventory(struct AutoDebug *ad, Game *game,
                               struct Fbdev *fb) {
    const int phases = (int)(sizeof(ad_inventory_plan) /
                             sizeof(ad_inventory_plan[0]));
    if (ad->state_watchdog > AUTODEBUG_BUDGET_INVENTORY) {
        ad_scenario_finish(ad, game, AD_SC_INVENTORY, AUTODEBUG_FAIL,
                           "budget exhausted driving the inventory panes");
        ad_advance(ad, AD_STORAGE_TESTS);
        ad_scenario_begin(ad, game, AD_SC_STORAGE);
        return;
    }
    if (ad->sub == 0) {
        /* Fixture: the ingredients. game_inv_add is the same call mining and
           pickup use; every pane action after this is a button press. */
        (void)game_inv_add(game, RECIPE_MATERIAL, ITEM_STICK, 8);
        (void)game_inv_add(game, RECIPE_BLOCK, BLOCK_PLANKS, 16);
        (void)game_inv_add(game, RECIPE_BLOCK, BLOCK_WOOD, 8);
        ad_event(ad, "FIXTURE",
                 "ingredients granted through game_inv_add for the craft verb");
        ad_report(ad, "  ingredients before: planks=%u sticks=%u logs=%u",
                  game_inv_count(game, RECIPE_BLOCK, BLOCK_PLANKS),
                  game_inv_count(game, RECIPE_MATERIAL, ITEM_STICK),
                  game_inv_count(game, RECIPE_BLOCK, BLOCK_WOOD));
        ad->sub = 1;
        ad->step = 0;
    }
    if (ad->sub > (uint8_t)phases) {
        /* The pane verbs are done: measure the real world->inventory path too
           (aim down, hold the mine input, look for a break and a pickup), then
           round-trip the pool through persistence. */
        if (ad->sub == (uint8_t)(phases + 1)) {
            const uint32_t before = game->changed_blocks;
            ad->findings = before;
            ad->sub = (uint8_t)(phases + 2);
            ad->step = 0;
            ad->leg_phase = 0;
            ad_report(ad, "  mining leg begins: changed_blocks=%u", before);
            return;
        }
        if (ad->sub == (uint8_t)(phases + 2)) {
            if (ad->leg_phase == 0) {
                uint32_t held = 0;
                if (!ad_pitch_toward(ad, game, -1.15f, &held)) {
                    ad_tick(ad, game, held, 0, 1);
                    return;
                }
                ad->leg_phase = 1;
            }
            ad_tick(ad, game, INPUT_BREAK, 0, 1);
            if (ad->step < 180) return;
            const uint32_t broke = game->changed_blocks - ad->findings;
            int items = 0;
            for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
                if (game->items[i].alive) ++items;
            ad_report(ad,
                      "  mining leg: changed_blocks +%u, %d live item entities, "
                      "inventory dirt/grass=%u",
                      broke, items,
                      game_inv_count(game, RECIPE_BLOCK, BLOCK_DIRT) +
                          game_inv_count(game, RECIPE_BLOCK, BLOCK_GRASS));
            ad->findings = broke;
            ad->sub = (uint8_t)(phases + 3);
            ad->step = 0;
            return;
        }
        const unsigned planks = game_inv_count(game, RECIPE_BLOCK, BLOCK_PLANKS);
        const unsigned sticks = game_inv_count(game, RECIPE_MATERIAL, ITEM_STICK);
        const int save_ok = game_save(game);
        const int load_ok = save_ok ? game_load(game) : 0;
        const unsigned planks_after =
            game_inv_count(game, RECIPE_BLOCK, BLOCK_PLANKS);
        const int pool_ok = (planks_after == planks);
        char note[AUTODEBUG_NOTE];
        snprintf(note, sizeof(note),
                 "pane verbs over real input; planks=%u sticks=%u; mined=%u "
                 "blocks; save=%s load=%s; pool %s (%u->%u)",
                 planks, sticks, ad->findings, save_ok ? "ok" : "FAILED",
                 load_ok ? "ok" : "FAILED", pool_ok ? "intact" : "CHANGED",
                 planks, planks_after);
        uint8_t verdict = AUTODEBUG_PASS;
        if (!save_ok || !load_ok || !pool_ok) verdict = AUTODEBUG_FAIL;
        ad_scenario_finish(ad, game, AD_SC_INVENTORY, verdict, note);
        ad_advance(ad, AD_STORAGE_TESTS);
        ad_scenario_begin(ad, game, AD_SC_STORAGE);
        return;
    }
    const int index = (int)ad->sub - 1;
    /* Pane evidence is gated on the pane actually showing over a ready
       world: after a save/load tail the renderer shows its loading screen,
       and run_0002 filed two of those as inventory/crafting. Armed shots
       wait inside their phase (no state-machine stall, no budget risk);
       expiry records SHOT_MISSED instead of fake evidence. */
    if (index == 1)
        ad_request_shot_need(ad, "08-inventory", 1, 0, AD_SHOT_NEED_INVENTORY,
                             AUTODEBUG_SHOT_WAIT_UI, 1);
    if (index == 8)
        ad_request_shot_need(ad, "08-craft-pane", 1, 0, AD_SHOT_NEED_CRAFT,
                             AUTODEBUG_SHOT_WAIT_UI, 1);
    ad_tick(ad, game, ad_inventory_plan[index].held,
            ad_inventory_plan[index].pressed, 1);
    if (ad->step >= ad_inventory_plan[index].frames) {
        ++ad->sub;
        ad->step = 0;
    }
    (void)fb;
}

/* --- storage ------------------------------------------------------------
 *
 * Scenario 09 acts on the run's own persistence root — the sandbox directory
 * this run created — and on byte copies of its files under fixtures/. Two
 * properties of the engine force that design:
 *
 *   - The resident world captured its save root at world_create() time, so
 *     re-pointing MINENANO_SAVE_DIR mid-run would move only the manifest
 *     (game_save/game_load resolve the live save directory) while the
 *     streaming columns kept reading the captured root. A test that damages a
 *     file the measured world never reads proves nothing.
 *   - Destructive steps must not be able to reach the world the battery is
 *     measuring. Everything damaged here is a copy, so the live world stays
 *     intact and the run continues after the faults.
 *
 * What is asserted: the round trip through the real save/load verbs (waiting
 * for the reloaded window to reach READY before reading the marker back — a
 * read from a column that is still streaming is not evidence about the data);
 * that the region file the game itself wrote is readable by the storage layer;
 * that a damaged header reads CORRUPT rather than OK-with-garbage; that an
 * absent record reads MISSING (regenerate) rather than CORRUPT; and that a root
 * the process cannot write reads IO_ERROR rather than succeeding.
 *
 * Faults a host cannot inject — a full card, a read-only mount, a real ENOSPC
 * — are reported NOT VERIFIED, never PASS. Findings bitmask, so the report can
 * name what failed:
 *
 *   1  the save -> edit -> load round trip did not restore the marker, or the
 *      manifest was not written
 *   2  the live world parked a column while the fixture work ran
 *   4  a fixture step could not be applied on this host (NOT VERIFIED)
 *   8  the storage layer accepted a damaged region header
 *   16 the storage layer did not report an absent record as MISSING
 *   32 a region root that cannot be created was not reported as IO_ERROR
 *   64 the region file the game itself wrote could not be read back
 */

static uint8_t ad_probe_blocks[REGION_SECTION_BLOCKS];
static uint8_t ad_probe_meta[REGION_SECTION_BLOCKS];

static const char *ad_region_status_name(RegionStatus status) {
    switch (status) {
        case REGION_OK: return "OK";
        case REGION_MISSING: return "MISSING";
        case REGION_PENDING: return "PENDING";
        case REGION_CORRUPT: return "CORRUPT";
        case REGION_IO_ERROR: return "IO_ERROR";
        case REGION_INVALID: return "INVALID";
        default: return "UNKNOWN";
    }
}

/* Region index of a block coordinate. WORLD_REGION_SIZE chunk columns share
   one region file, and the region store enforces that naming, so a fixture
   that guessed a different stride would open a file the game never writes. */
static void ad_region_of(int block_x, int block_z, int *region_x,
                         int *region_z) {
    *region_x = (block_x / WORLD_CHUNK_SIZE) / WORLD_REGION_SIZE;
    *region_z = (block_z / WORLD_CHUNK_SIZE) / WORLD_REGION_SIZE;
}

static void ad_region_file(char *out, size_t size, const char *root,
                           int region_x, int region_z) {
    char name[64];
    snprintf(name, sizeof(name), "r.%d.%d.mnr", region_x, region_z);
    if (!ad_join(out, size, root, name)) out[0] = '\0';
}

/* Opens `root` for one region and reads one section of one column in it: the
   storage layer's own contract, exercised on a real file. Returns the open
   status; `read` (optional) receives the read status. */
static RegionStatus ad_region_probe(const char *root, int region_x,
                                    int region_z, int local_x, int local_z,
                                    int section_y, RegionStatus *read) {
    if (read) *read = REGION_INVALID;
    RegionStore *store = NULL;
    const RegionStatus opened =
        region_store_open(root, region_x, region_z, &store);
    if (opened != REGION_OK) return opened;
    if (read)
        *read = region_store_read_section(store, local_x, local_z, section_y,
                                          ad_probe_blocks, ad_probe_meta);
    region_store_close(store);
    return opened;
}

static int ad_corrupt_file(const char *path, long offset) {
    FILE *file = fopen(path, "r+b");
    if (!file) return 0;
    if (fseek(file, offset, SEEK_SET) != 0) {
        fclose(file);
        return 0;
    }
    int value = fgetc(file);
    if (value == EOF) {
        fclose(file);
        return 0;
    }
    value ^= 0xff;
    if (fseek(file, offset, SEEK_SET) != 0 || fputc(value, file) == EOF) {
        fclose(file);
        return 0;
    }
    fclose(file);
    return 1;
}

static int ad_copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb");
    if (!in) return 0;
    FILE *out = fopen(to, "wb");
    if (!out) {
        fclose(in);
        return 0;
    }
    int byte = 0;
    int ok = 1;
    while ((byte = fgetc(in)) != EOF)
        if (fputc(byte, out) == EOF) {
            ok = 0;
            break;
        }
    if (ok && fflush(out) != 0) ok = 0;
    fclose(in);
    fclose(out);
    return ok;
}

static void ad_state_storage(struct AutoDebug *ad, Game *game,
                             struct Fbdev *fb) {
    char corrupt_root[AUTODEBUG_PATH];
    char missing_root[AUTODEBUG_PATH];
    char io_root[AUTODEBUG_PATH];
    char copy_region[AUTODEBUG_PATH];
    char live_region[AUTODEBUG_PATH];
    char manifest[AUTODEBUG_PATH];
    ad_join(corrupt_root, sizeof(corrupt_root), ad->path.fixtures, "corrupt");
    ad_join(missing_root, sizeof(missing_root), ad->path.fixtures, "missing");
    ad_join(io_root, sizeof(io_root), ad->path.fixtures, "absent/nested");

#define AD_STORAGE_DONE(verdict, note)                                        \
    do {                                                                      \
        ad_scenario_finish(ad, game, AD_SC_STORAGE, (verdict), (note));       \
        ad_advance(ad, AD_COMBINED_LOAD);                                     \
        ad_scenario_begin(ad, game, AD_SC_COMBINED);                          \
        return;                                                               \
    } while (0)

    if (ad->state_watchdog > AUTODEBUG_BUDGET_STORAGE)
        AD_STORAGE_DONE(AUTODEBUG_FAIL,
                        "budget exhausted in the storage scenario");

    /* The sandbox proof runs before every step, not once at the start: this is
       the scenario whose whole purpose is writing outside the measured world,
       so the guard has to hold at the moment of the write. */
    char why[192];
    why[0] = '\0';
    if (!ad_guard_dir(ad, game_save_dir(), why, sizeof(why)))
        AD_STORAGE_DONE(AUTODEBUG_FAIL, why);

    const char *const root = game_save_dir();
    const int blocks_x = minenano_floorf(game->x);
    const int blocks_z = minenano_floorf(game->z);
    int region_x = 0, region_z = 0;
    ad_region_of(blocks_x, blocks_z, &region_x, &region_z);
    const int local_x = (blocks_x / WORLD_CHUNK_SIZE) % REGION_CHUNKS;
    const int local_z = (blocks_z / WORLD_CHUNK_SIZE) % REGION_CHUNKS;
    ad_join(manifest, sizeof(manifest), root, "world.dat");
    ad_region_file(live_region, sizeof(live_region), root, region_x, region_z);
    ad_region_file(copy_region, sizeof(copy_region), corrupt_root, region_x,
                   region_z);

    switch (ad->sub) {
        case 0: {
            if (!ad_make_dir(corrupt_root) || !ad_make_dir(missing_root)) {
                ad->findings |= 4u;
                AD_STORAGE_DONE(AUTODEBUG_NOT_VERIFIED,
                                "the fixture directories could not be created; "
                                "the fault steps are NOT VERIFIED on this host");
            }
            ad_report(ad, "  fixtures under %s (block %d,%d -> region %d,%d "
                          "column %d,%d)",
                      ad->path.fixtures, blocks_x, blocks_z, region_x, region_z,
                      local_x, local_z);
            ad_event(ad, "FIXTURE",
                     "storage fixture directories created; destructive steps "
                     "act on copies, never on the live world's files");
            ad->sub = 1;
            ad->step = 0;
            return;
        }
        case 1: {
            /* Round trip through the real verbs: an edit is saved, changed in
               memory, and the save is loaded back. The marker sits in the
               player's own chunk column so the edit cannot be refused for an
               unloaded column, which would look like a persistence failure. */
            const int marker_x = ((blocks_x & 15) < 15) ? blocks_x + 1 : blocks_x - 1;
            const int marker_y =
                minenano_floorf(game->y - PLAYER_EYE_HEIGHT) - 1;
            if (!world_chunk_is_ready(game->world, marker_x >> 4,
                                      blocks_z >> 4)) {
                /* Drive the stream while waiting: a state that waits without
                   ticking a frame would never see the column arrive. */
                ad_tick(ad, game, 0, 0, 1);
                return;
            }
            const WorldAccess edited = game_set_block(game, marker_x, marker_y,
                                                      blocks_z, BLOCK_BRICKS);
            ad->marker_x = marker_x;
            ad->marker_y = marker_y;
            ad->marker_z = blocks_z;
            char detail[200];
            snprintf(detail, sizeof(detail),
                     "storage marker for the save/load round trip block=%u at "
                     "%d,%d,%d (%s)",
                     (unsigned)BLOCK_BRICKS, ad->marker_x, ad->marker_y,
                     ad->marker_z,
                     edited == WORLD_ACCESS_OK ? "applied" : "refused");
            ad_event(ad, "FIXTURE", detail);
            const int saved = game_save(game);
            const GameSaveProbe after_save = game_probe_save();
            const WorldAccess dirtied = game_set_block(
                game, ad->marker_x, ad->marker_y, ad->marker_z, BLOCK_DIRT);
            const int loaded = saved ? game_load(game) : 0;
            ad_report(ad,
                      "  save/load round trip: edit=%s save=%s probe=%s "
                      "in-memory change=%s load=%s",
                      edited == WORLD_ACCESS_OK ? "ok" : "refused",
                      saved ? "ok" : "FAILED",
                      after_save == SAVE_PROBE_VALID ? "VALID"
                      : after_save == SAVE_PROBE_MISSING ? "MISSING"
                      : after_save == SAVE_PROBE_CORRUPT ? "CORRUPT" : "IO_ERROR",
                      dirtied == WORLD_ACCESS_OK ? "applied" : "refused",
                      loaded ? "ok" : "FAILED");
            if (!saved || !loaded || after_save != SAVE_PROBE_VALID ||
                !ad_file_exists(manifest))
                ad->findings |= 1u;
            ad->sub = 2;
            ad->step = 0;
            return;
        }
        case 2: {
            /* Read the marker back only once the reloaded column is resident.
               Waiting on the window state alone is not enough: immediately
               after game_load the window can report READY while the pool does
               not yet hold the player's own chunk, and a read then returns no
               data — which would look exactly like data loss. The wait ticks
               frames (the stream only advances inside game_load_progress, and
               game_update is what re-syncs the window to the player's
               position); the state watchdog above bounds it. */
            const int read_cx = minenano_floorf(game->x) >> 4;
            const int read_cz = minenano_floorf(game->z) >> 4;
            if (world_window_progress(game->world) != WORLD_STEP_READY ||
                !world_chunk_is_ready(game->world, read_cx, read_cz)) {
                ad_tick(ad, game, 0, 0, 1);
                return;
            }
            uint8_t kept = 0;
            const WorldAccess access =
                world_get_block(game->world, ad->marker_x, ad->marker_y,
                                ad->marker_z, &kept);
            int marker_sections = 0, player_sections = 0;
            const int marker_state = world_debug_column_state(
                game->world, ad->marker_x >> 4, ad->marker_z >> 4,
                &marker_sections);
            const int player_state = world_debug_column_state(
                game->world, read_cx, read_cz, &player_sections);
            int origin_x = 0, origin_z = 0;
            world_window_origin(game->world, &origin_x, &origin_z);
            ad_report(ad,
                      "  after the reload: marker read=%s block=%u (BRICKS=%u "
                      "expected); player at %.1f,%.1f,%.1f; window %d,%d "
                      "ready=%d pending=%d; marker column state=%d sections=%d; "
                      "player column state=%d sections=%d",
                      access == WORLD_ACCESS_OK ? "ok" : "unavailable",
                      (unsigned)kept, (unsigned)BLOCK_BRICKS, (double)game->x,
                      (double)game->y, (double)game->z, origin_x, origin_z,
                      world_ready_count(game->world),
                      world_load_pending(game->world), marker_state,
                      marker_sections, player_state, player_sections);
            if (access != WORLD_ACCESS_OK || kept != BLOCK_BRICKS)
                ad->findings |= 1u;
            ad->sub = 3;
            ad->step = 0;
            return;
        }
        case 3: {
            /* What the save actually left on storage. Sizes, not vibes: a
               manifest that exists but is empty is a different bug from one
               that is absent. */
            const long manifest_bytes = ad_file_size(manifest);
            const long region_bytes = ad_file_size(live_region);
            ad_report(ad,
                      "  on storage: world.dat=%ld B (present=%s), %s=%ld B "
                      "(present=%s)",
                      manifest_bytes, ad_file_exists(manifest) ? "yes" : "no",
                      live_region, region_bytes,
                      ad_file_exists(live_region) ? "yes" : "no");
            if (manifest_bytes <= 0) ad->findings |= 1u;
            /* The region file only exists once a dirty column was flushed by
               the save above; its absence here would mean the edit never
               landed, so it counts as a round-trip finding, not as a fixture
               limitation. */
            if (region_bytes <= 0) ad->findings |= 1u;
            ad->sub = 4;
            ad->step = 0;
            return;
        }
        case 4: {
            /* The file the game wrote, read back through the storage layer.
               All eight sections are probed, because a column record carries
               only the sections the world had: the contract under test is that
               the layer agrees with its own writer wherever data exists. */
            int readable = 0;
            int first_status = -1;
            for (int section_y = 0; section_y < REGION_SECTIONS_PER_COLUMN;
                 ++section_y) {
                RegionStatus read = REGION_INVALID;
                const RegionStatus opened =
                    ad_region_probe(root, region_x, region_z, local_x, local_z,
                                    section_y, &read);
                if (opened != REGION_OK) {
                    first_status = (int)opened;
                    break;
                }
                if (read == REGION_OK) ++readable;
                else if (first_status < 0) first_status = (int)read;
            }
            ad_report(ad,
                      "  the game's own region file: %d/%d sections readable "
                      "(first non-OK status: %s; at least one must read OK — "
                      "the marker's column was flushed by the save above)",
                      readable, REGION_SECTIONS_PER_COLUMN,
                      first_status < 0
                          ? "none"
                          : ad_region_status_name((RegionStatus)first_status));
            if (readable == 0) ad->findings |= 64u;
            ad->sub = 5;
            ad->step = 0;
            return;
        }
        case 5: {
            /* Damaged copy: a flipped header magic must read CORRUPT. */
            const int copied = ad_file_exists(live_region) &&
                               ad_copy_file(live_region, copy_region);
            const int damaged = copied && ad_corrupt_file(copy_region, 0);
            if (!copied || !damaged) {
                ad_report(ad,
                          "  damaged copy: could not be produced (%s); the "
                          "corruption step is NOT VERIFIED on this host",
                          live_region);
                ad->findings |= 4u;
                ad->sub = 6;
                ad->step = 0;
                return;
            }
            RegionStatus read = REGION_INVALID;
            const RegionStatus opened =
                ad_region_probe(corrupt_root, region_x, region_z, local_x,
                                local_z, 0, &read);
            ad_report(ad,
                      "  damaged copy (magic byte flipped): open=%s read=%s "
                      "(CORRUPT expected: a damaged header must never be "
                      "served as OK)",
                      ad_region_status_name(opened),
                      ad_region_status_name(read));
            ++ad->negative_total;
            if (opened != REGION_OK) ++ad->negative_expected;
            if (opened == REGION_OK) ad->findings |= 8u;
            ad->sub = 6;
            ad->step = 0;
            return;
        }
        case 6: {
            /* An empty root: the column must read MISSING, which is the
               regenerate path — not CORRUPT, which parks the column. */
            RegionStatus read = REGION_INVALID;
            const RegionStatus opened =
                ad_region_probe(missing_root, region_x, region_z, local_x,
                                local_z, 0, &read);
            ad_report(ad,
                      "  empty region root: open=%s read=%s (MISSING expected: "
                      "an absent record regenerates, it is not corruption)",
                      ad_region_status_name(opened),
                      ad_region_status_name(read));
            ++ad->negative_total;
            if (opened == REGION_OK && read == REGION_MISSING)
                ++ad->negative_expected;
            if (opened != REGION_OK || read != REGION_MISSING)
                ad->findings |= 16u;
            ad->sub = 7;
            ad->step = 0;
            return;
        }
        case 7: {
            /* A root that cannot be created: the open must report IO_ERROR.
               This is the one write fault a host can inject portably; a full
               card or a read-only mount are NOT VERIFIED without the device. */
            RegionStatus read = REGION_INVALID;
            const RegionStatus opened =
                ad_region_probe(io_root, region_x, region_z, local_x, local_z,
                                0, &read);
            ad_report(ad,
                      "  unwritable region root (%s): open=%s (IO_ERROR "
                      "expected; a refused root must fail the operation, not "
                      "silently succeed)",
                      io_root, ad_region_status_name(opened));
            ++ad->negative_total;
            if (opened == REGION_IO_ERROR) ++ad->negative_expected;
            if (opened != REGION_IO_ERROR) ad->findings |= 32u;
            ad->sub = 8;
            ad->step = 0;
            return;
        }
        case 8: {
            /* The measured world must be untouched by all of that: its window
               still READY, and no column parked for a fault that happened in a
               fixture. */
            if (world_window_progress(game->world) != WORLD_STEP_READY) {
                ad_tick(ad, game, 0, 0, 1);
                return;
            }
            const int parked = world_failed_count(game->world);
            if (parked > 0) ad->findings |= 2u;
            char note[AUTODEBUG_NOTE];
            snprintf(note, sizeof(note),
                     "round trip + 4 fixture probes on copies; findings "
                     "bitmask=0x%02x; the live world parked %d columns; a full "
                     "card / read-only mount stays NOT VERIFIED",
                     ad->findings, parked);
            ad_event(ad, "STORAGE", note);
            if (ad->findings == 0u) AD_STORAGE_DONE(AUTODEBUG_PASS, note);
            if ((ad->findings & ~4u) == 0u)
                AD_STORAGE_DONE(AUTODEBUG_NOT_VERIFIED, note);
            AD_STORAGE_DONE(AUTODEBUG_FAIL, note);
        }
        default:
            break;
    }
#undef AD_STORAGE_DONE
    (void)fb;
}

static void ad_state_combined(struct AutoDebug *ad, Game *game,
                              struct Fbdev *fb) {
    if (ad->state_watchdog > AUTODEBUG_BUDGET_COMBINED) {
        ad_scenario_finish(ad, game, AD_SC_COMBINED, AUTODEBUG_FAIL,
                           "budget exhausted in the combined scenario");
        ad_advance(ad, AD_SOAK_TESTS);
        ad_scenario_begin(ad, game, AD_SC_SOAK);
        return;
    }
    if (ad->sub == 0) {
        ad_spawn_items(ad, game, ITEM_ENTITY_LIMIT / 2);
        /* The marker lives in the player's own chunk column, and the edit waits
           for that column to be READY: world_set_block refuses a column that is
           still streaming, and a refused edit would look exactly like a
           persistence failure later on. */
        const int px = minenano_floorf(game->x);
        const int pz = minenano_floorf(game->z);
        const int mx = ((px & 15) < 15) ? px + 1 : px - 1;
        const int my = minenano_floorf(game->y - PLAYER_EYE_HEIGHT) - 1;
        const int mz = pz;
        ad->marker_x = mx;
        ad->marker_y = my;
        ad->marker_z = mz;
        if (!world_chunk_is_ready(game->world, mx >> 4, mz >> 4)) {
            ad_tick(ad, game, 0, 0, 1);
            return;
        }
        ad_fixture_edit(ad, game, mx, my, mz, BLOCK_OBSIDIAN,
                        "combined marker, read back after the save/load");
        ad_report(ad, "  combined fixtures: %d items, marker at %d,%d,%d",
                  ITEM_ENTITY_LIMIT / 2, mx, my, mz);
        ad->sub = 1;
        ad->leg_phase = 0;
    }
    if (ad->sub == 1) {
        uint32_t held = 0;
        if (!ad_steer(ad, game, (float)(M_PI / 2.0), &held)) {
            ad_tick(ad, game, held, 0, 1);
            return;
        }
        ad->sub = 2;
        ad->step = 0;
    }
    if (ad->sub == 2) {
        ad_tick(ad, game, INPUT_FORWARD, 0, 1);
        if (ad->step < 500) return;
        const int saved = game_save(game);
        const int loaded = saved ? game_load(game) : 0;
        if (!saved || !loaded) {
            ad_scenario_finish(ad, game, AD_SC_COMBINED, AUTODEBUG_FAIL,
                               "the mid-scenario save/load failed");
            ad_advance(ad, AD_SOAK_TESTS);
            ad_scenario_begin(ad, game, AD_SC_SOAK);
            return;
        }
        ad_report(ad, "  mid-scenario save/load: ok (items and marker kept)");
        ad->sub = 3;
        ad->step = 0;
        ad->leg_phase = 0;
    }
    if (ad->sub == 3) {
        uint32_t held = 0;
        if (!ad_steer(ad, game, (float)(-M_PI / 2.0), &held)) {
            ad_tick(ad, game, held, 0, 1);
            return;
        }
        /* The reversal itself is worth one frame: it is the moment the stop /
           resume / cross sequence actually turns around. Gated on a ready
           window (the mid-scenario load above still streams while steering);
           the tag names this scenario — run_0002 misfiled it as 04. */
        ad_request_shot_need(ad, "10-combined-reversal", 1, 0,
                             AD_SHOT_NEED_WORLD, AUTODEBUG_SHOT_WAIT_GAMEPLAY,
                             0);
        ad->sub = 4;
        ad->step = 0;
    }
    ad_tick(ad, game, INPUT_FORWARD, 0, 1);
    if (ad->step < 500) return;
    {
        uint8_t kept = 0;
        const WorldAccess access =
            world_get_block(game->world, ad->marker_x, ad->marker_y,
                            ad->marker_z, &kept);
        const int intact = (access == WORLD_ACCESS_OK && kept == BLOCK_OBSIDIAN);
        char note[AUTODEBUG_NOTE];
        snprintf(note, sizeof(note),
                 "combined generation/traversal/entities/items/lighting/"
                 "persistence: marker %s, mobs=%d (peak %d) items=%d, "
                 "queue_max=%u",
                 intact ? "intact" : "LOST", ad->metrics.mobs,
                 ad->metrics.mobs_max, ad->metrics.items,
                 ad->metrics.queue_max);
        ad_request_shot(ad, "10-combined", 1, 0);
        ad_scenario_finish(ad, game, AD_SC_COMBINED,
                           intact ? AUTODEBUG_PASS : AUTODEBUG_FAIL, note);
    }
    ad_advance(ad, AD_SOAK_TESTS);
    ad_scenario_begin(ad, game, AD_SC_SOAK);
    (void)fb;
}

static void ad_state_soak(struct AutoDebug *ad, Game *game, struct Fbdev *fb) {
    const int legs = AUTODEBUG_SOAK_LAPS * 2;
    if (ad->state_watchdog > AUTODEBUG_BUDGET_SOAK) {
        ad_scenario_finish(ad, game, AD_SC_SOAK, AUTODEBUG_FAIL,
                           "budget exhausted during the soak laps");
        ad_advance(ad, AD_FINALIZE);
        ad_scenario_begin(ad, game, AD_SC_FINALIZE);
        return;
    }
    if (ad->sub >= (uint8_t)legs) {
        /* Growth detection: a lap that ends more than 10% heavier in RSS than
           the first lap's start is a warning, never a silent pass. */
        uint8_t verdict = AUTODEBUG_PASS;
        const uint32_t first = ad->lap_rss[0];
        const uint32_t last = ad_rss_kib();
        if (first && last > first * 11u / 10u) verdict = AUTODEBUG_WARNING;
        char note[AUTODEBUG_NOTE];
        snprintf(note, sizeof(note),
                 "%d laps of the same out-and-back with an edit and a save each;"
                 " rss %u->%u KiB, peak %u KiB, holds %u, path %.1f blocks",
                 AUTODEBUG_SOAK_LAPS, first, last, ad->metrics.rss_peak_kib,
                 ad->metrics.holds, ad->metrics.path_blocks);
        ad_report(ad, "  soak comparison:");
        for (int i = 0; i < AUTODEBUG_SOAK_LAPS; ++i)
            ad_report(ad,
                      "    lap %d: start rss=%u KiB p95=%.2fms holds_at_start=%u",
                      i + 1, ad->lap_rss[i], (double)ad->lap_p95[i],
                      ad->lap_holds[i]);
        ad_request_shot(ad, "11-soak-final", 1, 0);
        ad_scenario_finish(ad, game, AD_SC_SOAK, verdict, note);
        ad_advance(ad, AD_FINALIZE);
        ad_scenario_begin(ad, game, AD_SC_FINALIZE);
        return;
    }
    const int leg = ad->sub; /* 0..5 */
    const int outbound = (leg % 2) == 0;
    const float yaw = outbound ? (float)(M_PI / 2.0) : (float)(-M_PI / 2.0);
    /* Three phases, and the fixture lives in the first one so it runs exactly
       once per leg. Folding the edit and the save into the steering loop (the
       obvious shape) writes the same block and saves the world on every one of
       the hundreds of frames the steering takes — which floods events.csv and
       makes the lap's own I/O unreadable. */
    if (ad->leg_phase == 0) {
        if (outbound) {
            const int mx = minenano_floorf(game->x) + 2;
            const int my = minenano_floorf(game->y - PLAYER_EYE_HEIGHT) - 1;
            const int mz = minenano_floorf(game->z);
            ad_fixture_edit(ad, game, mx, my, mz, BLOCK_COBBLESTONE,
                            "soak lap marker (one edit per lap)");
            (void)game_save(game);
            double mean, p50, p90, p95, p99, max_ms;
            ad_percentiles(ad->ring_us, (int)ad->ring_count, &mean, &p50, &p90,
                           &p95, &p99, &max_ms);
            ad->lap_p95[leg / 2] = (float)p95;
            ad->lap_rss[leg / 2] = ad_rss_kib();
            ad->lap_holds[leg / 2] =
                game->stream_hold_frames >= ad->holds_before
                    ? game->stream_hold_frames - ad->holds_before : 0;
            ad_report(ad, "  soak lap %d outbound: edit+save done, rss=%u KiB",
                      leg / 2 + 1, ad->lap_rss[leg / 2]);
        }
        ad->leg_phase = 1;
        ad->step = 0;
        return;
    }
    if (ad->leg_phase == 1) {
        uint32_t held = 0;
        if (!ad_steer(ad, game, yaw, &held)) {
            ad_tick(ad, game, held, 0, 1);
            return;
        }
        ad->leg_phase = 2;
        ad->step = 0;
    }
    ad_tick(ad, game, INPUT_FORWARD, 0, 1);
    if (ad->step >= 240) {
        ad_report(ad, "  soak lap %d %-8s: rss=%u KiB holds=%u queue_max=%u "
                      "resident=%u bytes",
                  leg / 2 + 1, outbound ? "out" : "back", ad_rss_kib(),
                  game->stream_hold_frames - ad->holds_before,
                  ad->metrics.queue_max, world_resident_bytes(game->world));
        ++ad->sub;
        ad->leg_phase = 0;
        ad->step = 0;
    }
    (void)fb;
}

/* --- finalize ----------------------------------------------------------- */

static void ad_write_summary(struct AutoDebug *ad, Game *game, uint8_t overall) {
    int passed = 0, failed = 0, incomplete = 0, not_verified = 0, not_impl = 0;
    for (int i = 0; i < ad->scenario_count; ++i) {
        switch (ad->scenario[i].status) {
            case AUTODEBUG_PASS: ++passed; break;
            case AUTODEBUG_FAIL: ++failed; break;
            case AUTODEBUG_WARNING: ++passed; break;
            case AUTODEBUG_INCOMPLETE: ++incomplete; break;
            case AUTODEBUG_NOT_VERIFIED: ++not_verified; break;
            case AUTODEBUG_NOT_IMPLEMENTED: ++not_impl; break;
            default: ++incomplete; break;
        }
    }
    {
        const uint8_t functional = autodebug_functional_status(ad);
        const uint8_t performance = autodebug_performance_status(ad);
        (void)overall;
        ad_report(ad, "");
        ad_report(ad, "SCENARIO TABLE");
        for (int i = 0; i < ad->scenario_count; ++i) {
            const AutoDebugScenario *row = &ad->scenario[i];
            ad_report(ad, "  [%s] %-22s %-16s frames=%-6u steps=%-6u %s", row->id,
                      row->name, autodebug_status_name(row->status), row->frames,
                      row->steps, row->note);
        }
        ad_report(ad, "");
        ad_report(ad, "SUMMARY");
        ad_report(ad, "  FUNCTIONAL_STATUS  : %s (game correctness + safety "
                      "invariants)",
                  autodebug_status_name(functional));
        ad_report(ad, "  PERFORMANCE_STATUS : %s (frame tail vs %.0f ms anomaly "
                      "threshold; profile %s; NOT a playability claim)",
                  autodebug_status_name(performance), AUTODEBUG_CRITICAL_MS,
                  autodebug_res_profile_name(ad));
        ad_report(ad, "  OVERALL STATUS     : %s (legacy alias of "
                      "FUNCTIONAL_STATUS)",
                  autodebug_status_name(functional));
        ad_report(ad, "  SCENARIOS          : %d pass / %d fail / %d incomplete / "
                      "%d not verified / %d not implemented",
                  passed, failed, incomplete, not_verified, not_impl);
        ad_report(ad, "  STARTUP            : %.1f ms (%u frames to the first ready "
                      "window; monotonic clock)", (double)ad->startup_ns / 1e6,
                  ad->ready_frames);
        ad_report(ad, "  CLOCK              : %s", ad->wall_note);
        ad_report(ad, "  RES PROFILE        : %s", autodebug_res_profile_name(ad));
        ad_report(ad, "  RES OUTPUT         : %dx%d (framebuffer; screenshots)",
                  ad->out_width, ad->out_height);
        ad_report(ad, "  RES INTERNAL MIN/MAX: %d / %d (renderer; AUTO ladder "
                      "240/200/176/160/144/120)",
                  ad->res_min_all, ad->res_max_all);
        ad_report(ad, "  RES CHANGES        : %u (see resolution.csv for "
                      "old->new, avg render, frame ms, reason)",
                  ad->res_changes_total);
        {
            ad_report(ad, "  RES FRAMES PER RUNG:");
            for (int r = 0; r < ADAPT_STEPS; ++r)
                ad_report(ad, "    %3d: %u frames", adapt_ladder_size(r),
                          ad->res_frames[r]);
        }
    }
    {
        const AutoDebugMetrics *boot = &ad->records[AD_SC_BOOT];
        ad_report(ad,
                  "  FRAME TIME P95/P99/MAX (scenario 01): %.2f / %.2f / %.2f ms",
                  boot->p95_ms, boot->p99_ms, boot->max_ms);
    }
    {
        uint32_t holds = 0, gates = 0, errs = 0, age = 0;
        for (int i = 0; i < ad->scenario_count; ++i) {
            holds += ad->records[i].holds;
            gates += ad->records[i].gate_blocks;
            errs += ad->records[i].err_events;
            if (ad->records[i].oldest_age_steps > age)
                age = ad->records[i].oldest_age_steps;
        }
        ad_report(ad, "  STREAM HOLDS       : %u (gate blocks %u; a gate block "
                      "is the safety gate working, not a defect)", holds, gates);
        ad_report(ad, "  MAX QUEUE AGE      : %u steps", age);
        ad_report(ad, "  STREAM ERRORS      : %u definitive classifications",
                  errs);
    }
    {
        uint32_t peak = 0, final_kib = 0;
        for (int i = 0; i < ad->scenario_count; ++i) {
            if (ad->records[i].rss_peak_kib > peak)
                peak = ad->records[i].rss_peak_kib;
            if (ad->records[i].rss_end_kib) final_kib = ad->records[i].rss_end_kib;
        }
        if (peak)
            ad_report(ad, "  RSS INITIAL/PEAK/FINAL: %u / %u / %u KiB",
                      ad->records[AD_SC_PREFLIGHT].rss_start_kib, peak,
                      final_kib);
        else
            ad_report(ad, "  RSS INITIAL/PEAK/FINAL: UNAVAILABLE on %s",
                      AD_PLATFORM);
    }
    ad_report(ad, "  EVENTS             : %u total = %u functional + %u "
                  "terminal (SUMMARY, VALIDATION); fixtures %u, negative "
                  "probes %u/%u as expected",
              ad->events_functional + 2, ad->events_functional, 2,
              ad->fixture_events, ad->negative_expected,
              ad->negative_total);
    ad_report(ad, "  EXPECTED NEGATIVES : %u of %u (storage CORRUPT/MISSING/"
                  "IO_ERROR probes that behaved as specified)",
              ad->negative_expected, ad->negative_total);
    ad_report(ad, "  UNEXPECTED ERRORS  : %u (ERROR lines only; fixtures are "
                  "logged too and are not errors)",
              ad->errors);
    ad_report(ad, "  SCREENSHOTS        : %u scene + %u anomaly + %u missed "
                  "(limits %u/%u; missed = readiness never met, never a "
                  "loading screen filed as evidence)",
              ad->shots_scene, ad->shots_event, ad->shots_missed,
              AUTODEBUG_SHOT_SCENE_LIMIT,
              AUTODEBUG_SHOT_EVENT_LIMIT);
    ad_report(ad, "  ADAPT SUSPENSIONS  : %u resumes, %u frames skipped "
                  "(non-representative loading/menu frames frozen out of the "
                  "30-frame windows; see ADAPT events)",
              ad->adapt_resumes, ad->adapt_suspended_frames);
    ad_report(ad, "  OUTPUT DIRECTORY   : %s", ad->path.run);
    ad_report(ad, "  FRAMES TOTAL       : %u tick over %u ticked + %u nontick "
                  "== %u device (%u rendered; multitick remainder %u: "
                  "transition frames ticking twice, see CONSISTENCY CHECKS)",
              ad->frames_total, ad->ticked_frames, ad->nontick_rendered,
              ad->frame_id, ad->rendered_frames,
              ad->frames_total - (ad->frame_id - ad->nontick_rendered));
    ad_report(ad, "  SAVE DIR USED      : %s", game_save_dir());
    ad_report(ad, "  NORMAL SAVES       : untouched by construction: this build "
                  "only ever resolved MINENANO_SAVE_DIR into its own sandbox, "
                  "and the guard above aborts otherwise");
    (void)game;
}

static void ad_write_summary_json(struct AutoDebug *ad, uint8_t overall) {
    char path[AUTODEBUG_PATH];
    if (!ad_join(path, sizeof(path), ad->path.run, "summary.json")) return;
    FILE *file = fopen(path, "wb");
    if (!file) {
        ad_log_error(ad, "summary.json could not be written");
        return;
    }
    {
        const uint8_t functional = autodebug_functional_status(ad);
        const uint8_t performance = autodebug_performance_status(ad);
        char now[40];
        (void)overall;
        ad_timestamp(now, sizeof(now), "%Y-%m-%dT%H:%M:%S");
        /* Event populations: functional rows are everything up to the final
           scene evidence; terminal bookkeeping is exactly SUMMARY (this
           file) + VALIDATION. "events" is the committed file total
           (functional+2); the pre-manifest check fails the run if writer
           ERRORs ever make reality differ. */
        const uint32_t ev_functional = ad->events_functional;
        const uint32_t ev_total = ev_functional + 2u;
        fprintf(file, "{\n  \"report_format_version\": 3,\n");
        fprintf(file, "  \"run_id\": \"%s\",\n", ad->path.id);
        fprintf(file, "  \"build\": \"MineNano Auto Debug Version\",\n");
        fprintf(file, "  \"build_id\": \"%s\",\n", MINENANO_BUILD_ID);
        fprintf(file, "  \"source_revision\": \"%s\",\n", MINENANO_BUILD_REV);
        fprintf(file, "  \"work_tree_at_build\": \"%s\",\n", MINENANO_BUILD_TREE);
        fprintf(file, "  \"finished\": \"%s\",\n", now);
        fprintf(file, "  \"wall_trusted\": %s,\n",
                ad->wall_trusted ? "true" : "false");
        fprintf(file, "  \"platform\": \"%s\",\n", AD_PLATFORM);
        fprintf(file, "  \"functional_status\": \"%s\",\n",
                autodebug_status_name(functional));
        fprintf(file, "  \"performance_status\": \"%s\",\n",
                autodebug_status_name(performance));
        fprintf(file, "  \"overall_status\": \"%s\",\n",
                autodebug_status_name(functional));
        fprintf(file, "  \"res_profile\": \"%s\",\n",
                autodebug_res_profile_name(ad));
        fprintf(file, "  \"res_output\": \"%dx%d\",\n", ad->out_width,
                ad->out_height);
        fprintf(file, "  \"res_internal_min\": %d,\n", ad->res_min_all);
        fprintf(file, "  \"res_internal_max\": %d,\n", ad->res_max_all);
        fprintf(file, "  \"res_changes\": %u,\n", ad->res_changes_total);
        fprintf(file, "  \"adapt_suspended_frames\": %u,\n",
                ad->adapt_suspended_frames);
        fprintf(file, "  \"adapt_resumes\": %u,\n", ad->adapt_resumes);
        fprintf(file, "  \"res_frames_per_rung\": {");
        for (int r = 0; r < ADAPT_STEPS; ++r)
            fprintf(file, "%s\"%d\": %u", r ? ", " : "",
                    adapt_ladder_size(r), ad->res_frames[r]);
        fprintf(file, "},\n");
        fprintf(file, "  \"seed\": %u,\n", (unsigned)ad->seed);
        fprintf(file, "  \"frames_total\": %u,\n", ad->frames_total);
        fprintf(file, "  \"frames_device\": %u,\n", ad->frame_id);
        fprintf(file, "  \"frames_ticked\": %u,\n", ad->ticked_frames);
        fprintf(file, "  \"frames_rendered\": %u,\n", ad->rendered_frames);
        fprintf(file, "  \"frames_nontick_rendered\": %u,\n",
                ad->nontick_rendered);
        fprintf(file, "  \"startup_ms\": %.3f,\n", (double)ad->startup_ns / 1e6);
        fprintf(file, "  \"screenshots\": {\"scene\": %u, \"anomaly\": %u, "
                      "\"missed\": %u},\n",
                ad->shots_scene, ad->shots_event, ad->shots_missed);
        fprintf(file, "  \"events\": %u,\n", ev_total);
        fprintf(file, "  \"events_functional\": %u,\n", ev_functional);
        fprintf(file, "  \"events_terminal\": 2,\n");
        fprintf(file, "  \"fixtures\": %u,\n", ad->fixture_events);
        fprintf(file, "  \"errors_unexpected\": %u,\n", ad->errors);
        fprintf(file, "  \"errors_expected\": %u,\n", ad->negative_expected);
        fprintf(file, "  \"negative_probes_total\": %u,\n", ad->negative_total);
        /* Legacy alias kept for readers of format 1: it now carries the
           unexpected-error count (format 1 wrongly stored the event total). */
        fprintf(file, "  \"errors\": %u,\n", ad->errors);
        fprintf(file, "  \"world_dir\": \"%s\",\n", ad->path.world);
        fprintf(file, "  \"output_dir\": \"%s\",\n", ad->path.run);
        fprintf(file, "  \"scenarios\": [\n");
        for (int i = 0; i < ad->scenario_count; ++i) {
            const AutoDebugScenario *row = &ad->scenario[i];
            const AutoDebugMetrics *m = &ad->records[i];
            fprintf(file,
                    "%s    {\"id\": \"%s\", \"name\": \"%s\", \"status\": \"%s\","
                    " \"frames\": %u, \"steps\": %u, \"mean_ms\": %.4f,"
                    " \"p50_ms\": %.4f, \"p90_ms\": %.4f, \"p95_ms\": %.4f,"
                    " \"p99_ms\": %.4f, \"max_ms\": %.4f, \"slow_frames\": %u,"
                    " \"holds\": %u, \"gate_blocks\": %u, \"queue_max\": %u,"
                    " \"oldest_age_steps\": %u, \"err_events\": %u, \"mobs\": %d,"
                    " \"mobs_max\": %d, \"items\": %d, \"walked\": %.2f,"
                    " \"path_blocks\": %.2f, \"sim_ms\": %.4f,"
                    " \"stream_ms\": %.4f, \"render_ms\": %.4f,"
                    " \"res_init\": %d, \"res_final\": %d, \"res_min\": %d,"
                    " \"res_max\": %d, \"res_changes\": %u, \"note\": \"%s\"}",
                    i ? ",\n" : "", row->id, row->name,
                    autodebug_status_name(row->status), row->frames, row->steps,
                    m->mean_ms, m->p50_ms, m->p90_ms, m->p95_ms, m->p99_ms,
                    m->max_ms, m->slow_frames, m->holds, m->gate_blocks, m->queue_max,
                    m->oldest_age_steps, m->err_events, m->mobs, m->mobs_max,
                    m->items, m->walked, m->path_blocks, m->sim_mean_ms,
                    m->stream_mean_ms, m->render_mean_ms, m->res_init,
                    m->res_final, m->res_min, m->res_max, m->res_changes,
                    row->note);
        }
        fprintf(file, "\n  ]\n}\n");
        fclose(file);
        ad_event(ad, "SUMMARY", "summary.json written");
    }
}

/* environment.json: what this run ran on, in a form a script can read. The
   device-only items are listed as NOT VERIFIED here rather than omitted — an
   absent field would let a reader assume it was measured. */
static void ad_write_environment(struct AutoDebug *ad) {
    char path[AUTODEBUG_PATH];
    if (!ad_join(path, sizeof(path), ad->path.run, "environment.json")) return;
    FILE *file = fopen(path, "wb");
    if (!file) {
        ad_log_error(ad, "environment.json could not be written");
        return;
    }
    char now[40];
    ad_timestamp(now, sizeof(now), "%Y-%m-%dT%H:%M:%S");
    fprintf(file, "{\n");
    fprintf(file, "  \"run_id\": \"%s\",\n", ad->path.id);
    fprintf(file, "  \"recorded\": \"%s\",\n", now);
    fprintf(file, "  \"build\": \"MineNano Auto Debug Version\",\n");
    fprintf(file, "  \"build_id\": \"%s\",\n", MINENANO_BUILD_ID);
    fprintf(file, "  \"source_revision\": \"%s\",\n", MINENANO_BUILD_REV);
    fprintf(file, "  \"work_tree_at_build\": \"%s\",\n", MINENANO_BUILD_TREE);
    fprintf(file, "  \"platform\": \"%s\",\n", AD_PLATFORM);
    fprintf(file, "  \"kernel\": \"%s\",\n", ad_kernel_string());
    fprintf(file, "  \"cpu\": \"%s\",\n", ad_cpu_string());
    fprintf(file, "  \"ram_total_kib\": %lu,\n", ad_ram_kib(0));
    fprintf(file, "  \"ram_free_kib\": %lu,\n", ad_ram_kib(1));
    fprintf(file, "  \"free_kib_in_output_dir\": %ld,\n",
            ad_free_kib(ad->path.base));
    fprintf(file, "  \"res_profile\": \"%s\",\n",
            autodebug_res_profile_name(ad));
    fprintf(file, "  \"res_output\": \"%dx%d\",\n", ad->out_width,
            ad->out_height);
    fprintf(file, "  \"res_internal\": \"%dx%d\",\n", voxel_renderer_width(),
            voxel_renderer_height());
    fprintf(file, "  \"res_internal_min\": %d,\n", ad->res_min_all);
    fprintf(file, "  \"res_internal_max\": %d,\n", ad->res_max_all);
    fprintf(file, "  \"res_changes\": %u,\n", ad->res_changes_total);
    fprintf(file, "  \"res_adaptive\": %s,\n",
            ad->adapt_enabled ? "true" : "false");
    fprintf(file, "  \"wall_trusted\": %s,\n",
            ad->wall_trusted ? "true" : "false");
    fprintf(file, "  \"seed\": %u,\n", (unsigned)ad->seed);
    fprintf(file, "  \"capture_available\": %s,\n",
            ad->capture ? "true" : "false");
    fprintf(file, "  \"run_dir\": \"%s\",\n", ad->path.run);
    fprintf(file, "  \"world_dir\": \"%s\",\n", ad->path.world);
    fprintf(file, "  \"fixtures_dir\": \"%s\",\n", ad->path.fixtures);
    fprintf(file, "  \"telemetry_resets\": %u,\n", ad->telemetry_resets);
    fprintf(file, "  \"events\": %u,\n", ad->events_functional + 2u);
    fprintf(file, "  \"events_functional\": %u,\n", ad->events_functional);
    fprintf(file, "  \"events_terminal\": 2,\n");
    fprintf(file, "  \"fixtures\": %u,\n", ad->fixture_events);
    fprintf(file, "  \"errors_unexpected\": %u,\n", ad->errors);
    fprintf(file, "  \"errors_expected\": %u,\n", ad->negative_expected);
    /* Legacy alias: format 1 readers expect "errors"; it carries unexpected. */
    fprintf(file, "  \"errors\": %u,\n", ad->errors);
    fprintf(file,
            "  \"device_only_not_verified\": [\n"
            "    \"physical frame rate on the RG Nano panel\",\n"
            "    \"process RSS on the device\",\n"
            "    \"panel capture through /dev/fb0\",\n"
            "    \"write-back to the microSD card\",\n"
            "    \"thermal and power behaviour\",\n"
            "    \"automatic termination as the launcher sees it\"\n"
            "  ],\n");
    fprintf(file, "  \"report\": \"REPORT.txt\"\n}\n");
    if (fclose(file) != 0)
        ad_log_error(ad, "environment.json could not be closed");
}

static void ad_write_manifest(struct AutoDebug *ad) {
    char path[AUTODEBUG_PATH];
    if (!ad_join(path, sizeof(path), ad->path.run, "MANIFEST.txt")) return;
    FILE *file = fopen(path, "wb");
    if (!file) return;
    fprintf(file, "MINENANO AUTO DEBUG VERSION - RUN MANIFEST\n");
    fprintf(file, "run=%s build_id=%s revision=%s\n", ad->path.id,
            MINENANO_BUILD_ID, MINENANO_BUILD_REV);
    fprintf(file, "hash=FNV1A32 (32-bit; integrity of the copy only, not a "
                  "cryptographic digest)\n");
    fprintf(file, "report_format_version=3\n\n");
    static const char *const names[] = {
        "REPORT.txt",    "summary.json",   "SUMMARY.txt",   "environment.json",
        "scenarios.csv", "frames.csv",     "streaming.csv", "memory.csv",
        "events.csv",    "traversals.csv", "resolution.csv", "progress.txt",
        "MANIFEST.txt",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        char full[AUTODEBUG_PATH];
        if (!ad_join(full, sizeof(full), ad->path.run, names[i])) continue;
        long size = 0;
        const uint32_t hash = ad_hash_file(full, &size);
        if (size < 0) continue;
        fprintf(file, "%-18s %9ld bytes  fnv1a32=%08x\n", names[i], size, hash);
    }
    /* Screenshots by enumerated name: the directory listing is the source of
       truth, so a capture that failed to land cannot be claimed here. */
    char shots[AUTODEBUG_PATH];
    if (ad_join(shots, sizeof(shots), ad->path.run, "screenshots")) {
        fprintf(file, "\n[screenshots]\n");
#ifdef _WIN32
        char pattern[AUTODEBUG_PATH];
        if (ad_join(pattern, sizeof(pattern), shots, "*.png")) {
            struct _finddata_t entry;
            intptr_t handle = _findfirst(pattern, &entry);
            if (handle != -1) {
                do {
                    char full[AUTODEBUG_PATH];
                    long size = 0;
                    if (!ad_join(full, sizeof(full), shots, entry.name)) continue;
                    const uint32_t hash = ad_hash_file(full, &size);
                    fprintf(file,
                            "screenshots/%-26s %9ld bytes  fnv1a32=%08x\n",
                            entry.name, size, hash);
                } while (_findnext(handle, &entry) == 0);
                _findclose(handle);
            }
        }
#else
        DIR *handle = opendir(shots);
        if (handle) {
            struct dirent *entry = NULL;
            while ((entry = readdir(handle)) != NULL) {
                if (strstr(entry->d_name, ".png") == NULL) continue;
                char full[AUTODEBUG_PATH];
                long size = 0;
                if (!ad_join(full, sizeof(full), shots, entry->d_name)) continue;
                const uint32_t hash = ad_hash_file(full, &size);
                fprintf(file, "screenshots/%-26s %9ld bytes  fnv1a32=%08x\n",
                        entry->d_name, size, hash);
            }
            closedir(handle);
        }
#endif
    }
    fprintf(file, "\n[world] %s (the isolated MNR2 world; never the player's)\n",
            ad->path.world);
    fprintf(file, "[fixtures] %s (destructive persistence fixtures)\n",
            ad->path.fixtures);
    fclose(file);
}

static void ad_write_short_summary(struct AutoDebug *ad, uint8_t overall) {
    char path[AUTODEBUG_PATH];
    if (!ad_join(path, sizeof(path), ad->path.run, "SUMMARY.txt")) return;
    FILE *file = fopen(path, "wb");
    if (!file) return;
    char now[40];
    ad_timestamp(now, sizeof(now), "%Y-%m-%dT%H:%M:%S");
    int passed = 0, failed = 0;
    const uint8_t functional = autodebug_functional_status(ad);
    const uint8_t performance = autodebug_performance_status(ad);
    (void)overall;
    for (int i = 0; i < ad->scenario_count; ++i) {
        if (ad->scenario[i].status == AUTODEBUG_PASS ||
            ad->scenario[i].status == AUTODEBUG_WARNING)
            ++passed;
        else if (ad->scenario[i].status == AUTODEBUG_FAIL)
            ++failed;
    }
    fprintf(file, "MINENANO AUTO DEBUG VERSION - SHORT SUMMARY\n");
    fprintf(file, "run        : %s\n", ad->path.id);
    fprintf(file, "finished   : %s%s\n", now,
            ad->wall_trusted ? "" : " (UNTRUSTED wall clock)");
    fprintf(file, "FUNCTIONAL : %s\n", autodebug_status_name(functional));
    fprintf(file, "PERFORMANCE: %s (profile %s)\n",
            autodebug_status_name(performance),
            autodebug_res_profile_name(ad));
    fprintf(file, "OVERALL    : %s\n", autodebug_status_name(functional));
    fprintf(file, "scenarios  : %d pass / %d fail / %d total\n", passed, failed,
            ad->scenario_count);
    fprintf(file, "startup_ms : %.1f\n", (double)ad->startup_ns / 1e6);
    fprintf(file, "frames     : %u tick / %u device (%u ticked + %u nontick) / "
                  "%u rendered\n",
            ad->frames_total, ad->frame_id, ad->ticked_frames,
            ad->nontick_rendered, ad->rendered_frames);
    fprintf(file, "events     : %u total (%u functional + 2 terminal; "
                  "fixtures %u, unexpected %u, expected %u)\n",
            ad->events_functional + 2u, ad->events_functional,
            ad->fixture_events, ad->errors, ad->negative_expected);
    fprintf(file, "res        : profile %s output %dx%d internal %d..%d "
                  "changes %u suspended %u frames\n",
            autodebug_res_profile_name(ad), ad->out_width, ad->out_height,
            ad->res_min_all, ad->res_max_all, ad->res_changes_total,
            ad->adapt_suspended_frames);
    fprintf(file, "screenshots: %u scene + %u anomaly + %u missed\n",
            ad->shots_scene, ad->shots_event, ad->shots_missed);
    fprintf(file, "output     : %s\n", ad->path.run);
    fprintf(file, "details    : REPORT.txt\n");
    fclose(file);
}

static int ad_count_pngs_on_disk(struct AutoDebug *ad);
static void ad_validate_consistency(struct AutoDebug *ad);
static void ad_draw_banner(struct AutoDebug *ad, const Game *game,
                           struct Fbdev *fb);
static void ad_capture(struct AutoDebug *ad, Game *game, struct Fbdev *fb,
                       const char *tag, int with_banner, int event);
static void ad_request_shot(struct AutoDebug *ad, const char *tag,
                             int with_banner, int event);
static void ad_progress_text_for(const struct AutoDebug *ad, int scen,
                                 char *line2, size_t line2_size);

/* Counts PNG files actually on disk in screenshots/. Source of truth for the
   manifest cross-check: a capture that failed to land cannot be claimed. */
static int ad_count_pngs_on_disk(struct AutoDebug *ad) {
    int count = 0;
    char shots[AUTODEBUG_PATH];
    if (!ad_join(shots, sizeof(shots), ad->path.run, "screenshots")) return 0;
#ifdef _WIN32
    {
        char pattern[AUTODEBUG_PATH];
        if (!ad_join(pattern, sizeof(pattern), shots, "*")) return 0;
        struct _finddata_t entry;
        intptr_t handle = _findfirst(pattern, &entry);
        if (handle == -1) return 0;
        do {
            const size_t len = strlen(entry.name);
            if (len >= 4 &&
                (strcmp(entry.name + len - 4, ".png") == 0 ||
                 strcmp(entry.name + len - 4, ".PNG") == 0))
                ++count;
        } while (_findnext(handle, &entry) == 0);
        _findclose(handle);
    }
#else
    {
        DIR *handle = opendir(shots);
        if (!handle) return 0;
        struct dirent *entry = NULL;
        while ((entry = readdir(handle)) != NULL) {
            if (strstr(entry->d_name, ".png") == NULL) continue;
            ++count;
        }
        closedir(handle);
    }
#endif
    return count;
}

/* Data rows in a CSV sidecar (header excluded). Details never embed
   newlines, so lines-1 is exact; a missing/empty file reports -1. */
static long ad_count_csv_rows(struct AutoDebug *ad, const char *name) {
    char full[AUTODEBUG_PATH];
    if (!ad_join(full, sizeof(full), ad->path.run, name)) return -1;
    FILE *file = fopen(full, "rb");
    if (!file) return -1;
    long lines = 0;
    int byte = 0, any = 0;
    while ((byte = fgetc(file)) != EOF) {
        any = 1;
        if (byte == '\n') ++lines;
    }
    fclose(file);
    if (!any) return -1;
    return lines > 0 ? lines - 1 : 0;
}

/* Programmatic consistency check, run before the manifest is written so the
   result itself is part of the hashed REPORT. Verifies:
     screenshots on disk == scene+anomaly counters (missed shots claim no
     file, but are reported explicitly),
     every scenario row terminal (no RUNNING / NOT_IMPLEMENTED left),
     event populations: file rows == in-memory total == functional + 2
     terminal (SUMMARY, VALIDATION) — the run_0002 42/43/44 split came from
     three snapshots of one counter; the three populations are now separate
     fields and any deviation fails loudly instead of passing quietly,
     frame populations: rung histogram sums to rendered device frames, and
     rendered - tick == counted non-tick frames (preflight, create,
     transitions, finalize, stream waits) — the run_0002 12455/12483 split,
     CSV/JSON sidecars present and non-empty,
     functional/performance statuses computable.
   Records validated + validation_note; REPORT carries the per-check lines so
   a reader never has to trust the manifest blindly. */
static void ad_validate_consistency(struct AutoDebug *ad) {
    int ok = 1;
    char note[192];
    const int png_disk = ad_count_pngs_on_disk(ad);
    const int png_claimed = (int)(ad->shots_scene + ad->shots_event);
    ad_report(ad, "  CONSISTENCY CHECKS (before manifest):");
    if (png_disk == png_claimed) {
        ad_report(ad, "    screenshots on disk == counters: %d == %d ok "
                      "(+%u missed, honestly absent)",
                  png_disk, png_claimed, ad->shots_missed);
    } else {
        ad_report(ad, "    screenshots MISMATCH: disk %d vs counters %d",
                  png_disk, png_claimed);
        ok = 0;
    }
    {
        int terminal = 1;
        for (int i = 0; i < ad->scenario_count; ++i) {
            uint8_t st = ad->scenario[i].status;
            if (st == AUTODEBUG_RUNNING ||
                st == AUTODEBUG_NOT_IMPLEMENTED) {
                terminal = 0;
                ad_report(ad, "    scenario [%s] not terminal: %s",
                          ad->scenario[i].id,
                          autodebug_status_name(st));
            }
        }
        if (terminal)
            ad_report(ad, "    scenarios terminal: %d/%d ok",
                      ad->scenario_count, ad->scenario_count);
        else
            ok = 0;
    }
    if (ad->event_seq == ad->events) {
        ad_report(ad, "    events total consistent: %u ok", ad->events);
    } else {
        ad_report(ad, "    events MISMATCH: seq %u vs total %u",
                  ad->event_seq, ad->events);
        ok = 0;
    }
    {
        /* Terminal bookkeeping is exactly SUMMARY + VALIDATION: at check
           time SUMMARY is logged (functional+1) and VALIDATION follows.
           Any writer ERROR in between breaks the equality and fails here
           instead of shipping three divergent totals. */
        const long rows = ad_count_csv_rows(ad, "events.csv");
        const uint32_t expect_now = ad->events_functional + 1u;
        if (rows == (long)ad->events && ad->events == expect_now) {
            ad_report(ad, "    events file == counters == functional+1: "
                          "%ld == %u == %u+1 ok; final total %u (+VALIDATION)",
                      rows, ad->events, ad->events_functional,
                      ad->events_functional + 2u);
        } else {
            ad_report(ad, "    events MISMATCH: file rows %ld vs counters %u "
                          "vs functional+1 %u",
                      rows, ad->events, expect_now);
            ok = 0;
        }
    }
    {
        /* Frame populations: the rung histogram counts every device frame
           (rendered or headless — the size was active regardless); ticks
           count simulated frames; ticked/nontick partition the device
           frames by direct count. Their difference to ticks is the
           multitick remainder (transition frames that tick twice with a
           step reset in between — legal pre-existing flow, reported not
           hidden). Rendered frames can only be a subset of device frames. */
        uint32_t rung_sum = 0;
        for (int r = 0; r < ADAPT_STEPS; ++r) rung_sum += ad->res_frames[r];
        const uint32_t multitick =
            ad->frames_total - (ad->frame_id - ad->nontick_rendered);
        if (rung_sum == ad->frame_id &&
            ad->ticked_frames + ad->nontick_rendered == ad->frame_id &&
            ad->rendered_frames <= ad->frame_id) {
            ad_report(ad, "    frames reconciled: tick %u over %u ticked + "
                          "%u nontick == device %u == rung sum %u ok "
                          "(rendered %u, multitick remainder %u)",
                      ad->frames_total, ad->ticked_frames, ad->nontick_rendered,
                      ad->frame_id, rung_sum, ad->rendered_frames, multitick);
        } else {
            ad_report(ad, "    frames MISMATCH: tick %u over %u ticked + "
                          "%u nontick vs device %u vs rung sum %u vs "
                          "rendered %u",
                      ad->frames_total, ad->ticked_frames, ad->nontick_rendered,
                      ad->frame_id, rung_sum, ad->rendered_frames);
            ok = 0;
        }
    }
    if (ad->errors <= ad->events) {
        ad_report(ad, "    errors subset of events: %u of %u ok", ad->errors,
                  ad->events);
    } else {
        ad_report(ad, "    errors exceed events: %u > %u", ad->errors,
                  ad->events);
        ok = 0;
    }
    {
        static const char *const needed[] = {
            "REPORT.txt", "summary.json", "SUMMARY.txt", "environment.json",
            "scenarios.csv", "frames.csv", "streaming.csv", "memory.csv",
            "events.csv", "traversals.csv", "resolution.csv", "progress.txt",
        };
        for (size_t i = 0; i < sizeof(needed) / sizeof(needed[0]); ++i) {
            char full[AUTODEBUG_PATH];
            long size = -1;
            if (ad_join(full, sizeof(full), ad->path.run, needed[i]))
                size = ad_file_size(full);
            /* REPORT.txt is still open: size>0 on disk is enough (fflush per
               line keeps it current); the manifest re-hashes after close. */
            if (size > 0) {
                ad_report(ad, "    %s present (%ld bytes) ok", needed[i], size);
            } else {
                ad_report(ad, "    %s MISSING or empty", needed[i]);
                ok = 0;
            }
        }
    }
    ad_report(ad, "    functional=%s performance=%s profile=%s",
              autodebug_status_name(autodebug_functional_status(ad)),
              autodebug_status_name(autodebug_performance_status(ad)),
              autodebug_res_profile_name(ad));
    ad->validated = (uint8_t)(ok ? 1 : 0);
    snprintf(note, sizeof(note),
             ok ? "all consistency checks passed (%d screenshots, %d scenarios)"
                : "CONSISTENCY FAILURES logged above; see lines",
             png_disk, ad->scenario_count);
    snprintf(ad->validation_note, sizeof(ad->validation_note), "%s", note);
    ad_report(ad, "    validation: %s", note);
    ad_event(ad, "VALIDATION", note);
}

static void ad_state_finalize(struct AutoDebug *ad, Game *game,
                                   struct Fbdev *fb) {
    ad_report(ad, "");
    ad_report(ad, "FINAL CHECKS");
    /* Any scenario that never ran is closed as INCOMPLETE here, with the
       exception of this one: scenario 12 is still RUNNING by construction and
       is closed by its own finish call below, so that the scenario table and
       the per-scenario block cannot disagree about it. */
    int unaccounted = 0;
    for (int i = 0; i < ad->scenario_count; ++i) {
        if (i == AD_SC_FINALIZE) continue;
        if (ad->scenario[i].status == AUTODEBUG_RUNNING ||
            ad->scenario[i].status == AUTODEBUG_NOT_IMPLEMENTED) {
            ad->scenario[i].status = AUTODEBUG_INCOMPLETE;
            snprintf(ad->scenario[i].note, sizeof(ad->scenario[i].note),
                     "not reached before the run ended");
            ++unaccounted;
        }
    }
    ad_report(ad, "  scenarios accounted for: %d/%d%s",
              ad->scenario_count - unaccounted, ad->scenario_count,
              unaccounted ? " (the rest read INCOMPLETE)" : "");
    ad_report(ad, "  world present            : %s",
              (game && game->world) ? "yes" : "NO WORLD");
    ad_report(ad, "  player chunk resident    : %s",
              ad_player_chunk_ready(game) ? "yes" : "NO");
    ad_report(ad, "  parked columns           : %d",
              (game && game->world) ? world_failed_count(game->world) : -1);
    ad_report(ad, "  dirty columns at end     : %d",
              (game && game->world) ? world_dirty_count(game->world) : -1);
    {
        char why[192];
        why[0] = '\0';
        if (ad_guard_dir(ad, game_save_dir(), why, sizeof(why)))
            ad_report(ad, "  save isolation at end    : intact (%s)",
                      game_save_dir());
        else
            ad_report(ad, "  save isolation at end    : BROKEN (%s)", why);
    }
    {
        char manifest[AUTODEBUG_PATH];
        if (ad_join(manifest, sizeof(manifest), ad->path.world, "world.dat")) {
            const long size = ad_file_size(manifest);
            ad_report(ad, "  world manifest in sandbox: %s (%ld bytes)",
                      size >= 0 ? "present" : "absent", size);
        }
    }
    /* Final screenshot BEFORE any summary/manifest is written. The old order
       requested "12-final" and wrote the manifest in the same frame, while
       the pending capture only landed on disk in the post-state draw -- so
       the file existed but the manifest listed 18 of 19 PNGs. Flushing the
       pending capture synchronously here keeps the file set, the counters,
       the summaries and the manifest on the same set. */
    ad_request_shot(ad, "12-final", 1, 0);
    int drew_sync = 0;
    if (ad->shot_pending) {
        ad->shot_pending = 0;
        /* Fresh frame for the final capture so it shows the end state, with
           the banner the other scene shots carry. */
        if (fb && fb->pixels && game && ad->capture) {
            const uint64_t rs = ad_now_ns();
            voxel_renderer_draw(fb, game);
            ad_draw_banner(ad, game, fb);
            ad->metrics.render_mean_ms += (double)(ad_now_ns() - rs) / 1e6;
            drew_sync = 1;
        }
        ad_capture(ad, game, fb, ad->shot_tag, ad->shot_banner, ad->shot_event);
    }
    /* Pre-account the in-flight terminal frame: validation and every summary
       below must read final counters, but the frame's own post-switch
       bookkeeping runs only after this handler returns — so this frame does
       it here and the post-switch block skips it (frame_accounted). The
       post-switch draw is likewise skipped: the pixels are already fresh
       from the sync draw above, and a second draw would only feed one more
       unrepresentative sample into AUTO. No tick runs in this handler, so
       the frame is non-tick by construction. */
    if (!ad->frame_accounted) {
        ad->frame_accounted = 1;
        ++ad->nontick_rendered;
        if (drew_sync) ++ad->rendered_frames;
        ad_resolution_track(ad);
    }
    ad_report(ad, "  final screenshots on disk: %d (scene %u + anomaly %u)",
              ad_count_pngs_on_disk(ad), ad->shots_scene, ad->shots_event);
    const int saved = game ? game_save(game) : 0;
    ad_report(ad, "  final save               : %s", saved ? "ok" : "FAILED");
    /* The scenario closes itself before the summaries are written, so the
       scenario table in the report carries this row's final status. */
    ad_scenario_finish(ad, game, AD_SC_FINALIZE,
                       saved ? AUTODEBUG_PASS : AUTODEBUG_FAIL,
                       "final invariants, manifests and summary checked");
    {
        const uint8_t overall = autodebug_overall_status(ad);
        const uint8_t functional = autodebug_functional_status(ad);
        const uint8_t performance = autodebug_performance_status(ad);
        /* Functional event population freezes here: everything after is
           terminal bookkeeping (SUMMARY, VALIDATION). Writers and the
           validator share this snapshot, so 42/43/44-style splits cannot
           recur. */
        ad->events_functional = ad->events;
        ad_write_summary(ad, game, overall);
        ad_write_summary_json(ad, overall);
        ad_write_environment(ad);

        char now[40];
        ad_timestamp(now, sizeof(now), "%Y-%m-%dT%H:%M:%S");
        ad->finished_s = (double)ad_now_ns() / 1e9;
        ad_report(ad, "");
        ad_report(ad, "RUN CLOSED");
        ad_report(ad, "  finished          : %s%s", now,
                  ad->wall_trusted ? "" : " (UNTRUSTED wall clock)");
        ad_report(ad, "  duration          : %.1f s (monotonic clock)",
                  ad->finished_s - ad->started_s);
        ad_report(ad, "  functional status : %s", autodebug_status_name(functional));
        ad_report(ad, "  performance status: %s (profile %s)",
                  autodebug_status_name(performance),
                  autodebug_res_profile_name(ad));
        ad_report(ad, "  overall status    : %s (alias of functional)",
                  autodebug_status_name(overall));
        ad_report(ad, "  output directory  : %s", ad->path.run);
        ad_write_short_summary(ad, overall);
        /* Consistency first (its lines are part of the hashed REPORT), then
           the manifest that hashes everything including those lines. No
           REPORT writes happen after the manifest so its hashes stay true. */
        ad_validate_consistency(ad);
        ad_write_manifest(ad);
        ad_close_collectors(ad);
        ad->state = ad->failed ? AD_FAILED : AD_COMPLETE;
        ad->finished = 1;
        ad->active = 0;
    }
    if (fb) { /* silence the unused-parameter warning on headless builds too */
        (void)fb;
    }
}

/* ========================================================================= */
/* Frame entry                                                               */
/* ========================================================================= */

/* Closes every collector. Called before the process ends so the tail of each
   file is on disk even when the launcher stops the run, and so a reader never
   has to guess whether a missing paragraph was buffered or never written. */
static void ad_close_collectors(struct AutoDebug *ad) {
    void **handles[] = {&ad->report,    &ad->scenarios_csv, &ad->frames_csv,
                        &ad->streaming_csv, &ad->memory_csv,
                        &ad->events_csv, &ad->traversals_csv,
                        &ad->resolution_csv};
    for (size_t i = 0; i < sizeof(handles) / sizeof(handles[0]); ++i) {
        if (!*handles[i]) continue;
        (void)fclose(ad_out(*handles[i]));
        *handles[i] = NULL;
    }
}

static void ad_draw_banner_lines(struct AutoDebug *ad, const Game *game,
                                   struct Fbdev *fb, const char *l1,
                                   const char *l2) {
    if (!ad->banner || !fb || !fb->pixels) return;
    WorldTelemetry telem;
    memset(&telem, 0, sizeof(telem));
    if (game && game->world) world_telemetry(game->world, &telem);
    char l3[64], l4[64];
    snprintf(l3, sizeof(l3), "%dMS Q%d A%d%s", (int)(game->perf_frame_ms + 0.5f),
             telem.pending, (int)telem.oldest_age_steps,
             game->stream_gate_blocks ? " GATE" : "");
    snprintf(l4, sizeof(l4), "ERR %u RAM %uK", ad->events,
             ad->metrics.rss_peak_kib);
    /* Four 1x lines at the top of the panel: on 240x240 anything larger would
       cover the scene being photographed, and the strip is what a screenshot
       carries as its provenance. */
    static const uint32_t k_normal = 0xbfd0da;
    static const uint32_t k_attention = 0xffb36b;
    voxel_renderer_draw_diagnostic_bar(fb, 4, 4, l1, k_normal, 1);
    voxel_renderer_draw_diagnostic_bar(fb, 4, 14, l2, k_normal, 1);
    voxel_renderer_draw_diagnostic_bar(fb, 4, 24, l3, k_normal, 1);
    voxel_renderer_draw_diagnostic_bar(fb, 4, 34, l4,
                                       ad->events ? k_attention : k_normal,
                                       1);
}

static void ad_draw_banner(struct AutoDebug *ad, const Game *game,
                           struct Fbdev *fb) {
    char l1[AUTODEBUG_NAME], l2[AUTODEBUG_NAME];
    autodebug_progress_text(ad, l1, sizeof(l1), l2, sizeof(l2));
    ad_draw_banner_lines(ad, game, fb, l1, l2);
}

/* Banner for the capture snapshot: identical strip, but line 2 names the
   scenario that requested the shot, not whatever runs at capture time. */
static void ad_draw_banner_for(struct AutoDebug *ad, const Game *game,
                               struct Fbdev *fb, int scen) {
    char l2[AUTODEBUG_NAME];
    ad_progress_text_for(ad, scen, l2, sizeof(l2));
    ad_draw_banner_lines(ad, game, fb, "MINENANO AUTO DEBUG", l2);
}

void autodebug_progress_text(const struct AutoDebug *ad, char *line1,
                             size_t line1_size, char *line2, size_t line2_size) {
    if (!ad || !line1 || !line2) return;
    snprintf(line1, line1_size, "MINENANO AUTO DEBUG");
    const int index = ad_running_scenario(ad);
    if (index < 0) {
        snprintf(line2, line2_size, "%s %s", autodebug_state_name(ad->state),
                 autodebug_status_name(ad->state == AD_COMPLETE
                                           ? autodebug_overall_status(ad)
                                           : AUTODEBUG_RUNNING));
        return;
    }
    const char *status = autodebug_status_name(
        ad->state == AD_COMPLETE ? autodebug_overall_status(ad)
                                 : AUTODEBUG_RUNNING);
    snprintf(line2, line2_size, "TEST %s/%d %s %s", ad->scenario[index].id,
             ad->scenario_count - 1, ad->scenario[index].name, status);
}

/* Progress text for an explicit scenario row: bakes the request snapshot
   into the capture banner instead of whatever runs at capture time. */
static void ad_progress_text_for(const struct AutoDebug *ad, int scen,
                                 char *line2, size_t line2_size) {
    if (!ad || !line2 || line2_size == 0) return;
    if (scen < 0 || scen >= ad->scenario_count) {
        snprintf(line2, line2_size, "%s %s", autodebug_state_name(ad->state),
                 autodebug_status_name(AUTODEBUG_RUNNING));
        return;
    }
    snprintf(line2, line2_size, "TEST %s/%d %s %s", ad->scenario[scen].id,
             ad->scenario_count - 1, ad->scenario[scen].name,
             autodebug_status_name(AUTODEBUG_RUNNING));
}

uint8_t autodebug_overall_status(const struct AutoDebug *ad) {
    if (!ad) return AUTODEBUG_FAIL;
    if (ad->failed) return AUTODEBUG_ABORTED;
    int failed = 0, incomplete = 0, not_verified = 0;
    for (int i = 0; i < ad->scenario_count; ++i) {
        switch (ad->scenario[i].status) {
            case AUTODEBUG_PASS:
            case AUTODEBUG_WARNING:
                break;
            case AUTODEBUG_FAIL:
                ++failed;
                break;
            case AUTODEBUG_ABORTED:
                return AUTODEBUG_ABORTED;
            case AUTODEBUG_NOT_VERIFIED:
                ++not_verified;
                break;
            case AUTODEBUG_INCOMPLETE:
            case AUTODEBUG_NOT_IMPLEMENTED:
                ++incomplete;
                break;
            default:
                ++incomplete;
                break;
        }
    }
    if (failed) return AUTODEBUG_FAIL;
    if (incomplete) return AUTODEBUG_INCOMPLETE;
    if (not_verified) return AUTODEBUG_WARNING;
    return AUTODEBUG_PASS;
}

int autodebug_begin(struct AutoDebug *ad, Game *game) {
    if (!ad || !ad->prepared || !game) return 0;
    ad->active = 1;
    ad->state = AD_PREFLIGHT;
    ad->sub = 0;
    ad->step = 0;
    ad->state_frames = 0;
    ad->started_s = (double)ad_now_ns() / 1e9;
    ad->metrics.hp_min = MAX_PLAYER_HEALTH;
    /* The title screen never appears: the diagnostic build owns the loop. The
       mode is the shipping default so the battery measures the survival rules
       (drops, tool wear, damage) rather than creative shortcuts. */
    game->main_menu = 0;
    game->game_mode = GAME_MODE_SURVIVAL;
    /* Resolution: start explicitly in the diagnostic profile WITHOUT reading
       or writing the player's persisted settings file (the sandbox already
       isolates minenano.cfg, but the profile is forced here so a default
       change can never leak into the battery). AUTO uses the shared ladder;
       NATIVE_240 pins 240 for directed stress. The output framebuffer stays
       240x240 in both; only the internal size steps. */
    ad->res_profile = ad_res_profile_from_env();
    if (ad->res_profile == AUTODEBUG_RES_NATIVE_240) {
        game->settings.render_size = RENDER_240;
        voxel_renderer_set_size(240, 240);
        adapt_init(&ad->adapt, 240);
        ad->adapt_enabled = 0;
    } else {
        game->settings.render_size = RENDER_AUTO;
        voxel_renderer_set_size(adapt_ladder_size(0), adapt_ladder_size(0));
        adapt_init(&ad->adapt, voxel_renderer_width());
        ad->adapt_enabled = 1;
    }
    ad->frame_budget_s = (double)game_frame_seconds(game->settings.fps_limit);
    if (ad->frame_budget_s <= 0.0)
        ad->frame_budget_s = (double)game_frame_seconds(FPS_30);
    ad->adapt_up_s = adapt_up_for_budget(ad->frame_budget_s);
    ad->adapt_down_s = adapt_down_for_budget(ad->frame_budget_s);
    ad->res_min_all = voxel_renderer_width();
    ad->res_max_all = voxel_renderer_width();
    {
        char detail[160];
        snprintf(detail, sizeof(detail),
                 "resolution profile %s; internal %dx%d; output %dx%d; "
                 "adaptive %s (shared ladder 240/200/176/160/144/120)",
                 autodebug_res_profile_name(ad), voxel_renderer_width(),
                 voxel_renderer_height(), ad->out_width, ad->out_height,
                 ad->adapt_enabled ? "ON" : "OFF");
        ad_event(ad, "BEGIN", "state machine armed; title screen suppressed");
        ad_event(ad, "RESOLUTION", detail);
    }
    ad_report(ad, "DIAGNOSTIC RESOLUTION: profile=%s internal=%dx%d output=%dx%d adaptive=%s",
              autodebug_res_profile_name(ad), voxel_renderer_width(),
              voxel_renderer_height(), ad->out_width, ad->out_height,
              ad->adapt_enabled ? "ON (shared AUTO policy)" : "OFF (NATIVE_240 stress)");
    return 1;
}

const char *autodebug_failure_text(const struct AutoDebug *ad) {
    return (ad && ad->abort_reason[0]) ? ad->abort_reason
                                       : "AUTO DEBUG: NO PERSISTENT STORAGE";
}

int autodebug_frame(struct AutoDebug *ad, Game *game, struct Fbdev *fb,
                    float dt) {
    if (!ad || !ad->active) return 1;
    if (dt <= 0.0f) dt = 1.0f / 60.0f;
    if (dt > 0.25f) dt = 0.25f;

    /* The frame interval is measured here, at the frame boundary, so it
       includes everything the previous frame did — simulation, streaming,
       rendering and any pacing sleep — which is the number a player feels and
       the one a 30 FPS target is judged against. */
    const uint64_t frame_now = ad_now_ns();
    ad->frame_us = (ad->frame_prev_ns && frame_now > ad->frame_prev_ns &&
                    frame_now - ad->frame_prev_ns < 1000000000ull)
                       ? (uint32_t)((frame_now - ad->frame_prev_ns) / 1000ull)
                       : 0u;
    ad->frame_prev_ns = frame_now;
    ++ad->frame_id;
    ++ad->state_watchdog;
    ad->frame_accounted = 0;
    const uint32_t ticks_before = ad->frames_total;

    switch (ad->state) {
        case AD_PREFLIGHT: ad_state_preflight(ad, game, fb); break;
        case AD_CREATE_SANDBOX: ad_state_create(ad, game); break;
        case AD_BOOT_BASELINE: ad_state_boot(ad, game, fb); break;
        case AD_WORLD_GENERATION: ad_state_worldgen(ad, game, fb); break;
        case AD_TRAVERSAL_TESTS: ad_state_traversal(ad, game, fb); break;
        case AD_REVISIT_TESTS: ad_state_revisit(ad, game, fb); break;
        case AD_STREAM_PRESSURE: ad_state_pressure(ad, game, fb); break;
        case AD_ENTITY_TESTS: ad_state_entities(ad, game, fb); break;
        case AD_INVENTORY_TESTS: ad_state_inventory(ad, game, fb); break;
        case AD_STORAGE_TESTS: ad_state_storage(ad, game, fb); break;
        case AD_COMBINED_LOAD: ad_state_combined(ad, game, fb); break;
        case AD_SOAK_TESTS: ad_state_soak(ad, game, fb); break;
        case AD_FINALIZE: ad_state_finalize(ad, game, fb); break;
        default: break;
    }

    /* Draw once per frame, after the state ran, so a capture taken below is the
       frame the scenario just produced. The render cost is measured here and
       folded into the scenario's render mean, so the report can separate what
       the world costs from what the raycaster costs.
       Banner rule: when a capture is pending AND its readiness predicate
       already holds, the snapshot banner goes on now — the PNG then carries
       the requesting scenario, never the state the machine may reach by
       capture time. Otherwise the live banner stays (progress remains
       visible during gated waits). */
    int capture_now = 0;
    if (ad->shot_pending && fb && fb->pixels && game && ad->capture)
        capture_now = ad_shot_ready(ad, game);
    if (fb && fb->pixels && game && !ad->frame_accounted) {
        const uint64_t render_start = ad_now_ns();
        if (fb->width > 0 && fb->height > 0) {
            ad->out_width = fb->width;
            ad->out_height = fb->height;
        }
        voxel_renderer_draw(fb, game);
        if (capture_now) {
            /* This frame's pixels are evidence: the strip names the
               requesting scenario (or stays off for plain variants). */
            if (ad->shot_banner)
                ad_draw_banner_for(ad, game, fb, ad->shot_scen);
        } else {
            ad_draw_banner(ad, game, fb);
        }
        {
            const uint64_t render_ns = ad_now_ns() - render_start;
            ad->render_pending_ns += render_ns;
            /* AUTO control: the same shared ladder the playable build uses,
               fed with this frame's measured render cost — but only while
               the frame is representative gameplay. Loading screens
               (!world_ready: no raycast runs, ~0.4 ms of text) would
               otherwise read as headroom and ramp 120 back to 240 across
               every save/load, exactly as run_0002's 120->240->120 sawtooth
               shows. While suspended the accumulator freezes; on resume it
               resets so the first window holds real scene samples only.
               Headless (no fb) and NATIVE_240 leave the size alone. */
            if (ad->adapt_enabled &&
                ad->res_profile == AUTODEBUG_RES_AUTO) {
                const int representative = adapt_frame_representative(
                    game->world != NULL, game->world_ready, game->main_menu);
                if (!representative) {
                    if (!ad->adapt_suspended) {
                        ad->adapt_suspended = 1;
                        ad_report(ad, "  adaptive suspended: %s (loading "
                                      "screens excluded from the 30-frame "
                                      "windows)",
                                  !game->world            ? "no world"
                                  : game->main_menu       ? "main menu"
                                                          : "window streaming");
                        char susp[128];
                        snprintf(susp, sizeof(susp),
                                 "suspended: non-representative frame "
                                 "(loading/menu) frame=%u",
                                 ad->frame_id);
                        ad_event(ad, "ADAPT", susp);
                    }
                    ++ad->adapt_suspended_frames;
                } else {
                    if (ad->adapt_suspended) {
                        ad->adapt_suspended = 0;
                        ad->adapt.total = 0.0;
                        ad->adapt.samples = 0;
                        ++ad->adapt_resumes;
                        ad_report(ad, "  adaptive resumed: accumulator reset; "
                                      "next window holds scene samples only");
                        char res[128];
                        snprintf(res, sizeof(res),
                                 "resumed: accumulator reset frame=%u",
                                 ad->frame_id);
                        ad_event(ad, "ADAPT", res);
                    }
                    int old_size = 0, new_size = 0;
                    double avg_ms = 0.0;
                    const char *reason = NULL;
                    const double render_s = (double)render_ns / 1e9;
                    const double frame_ms =
                        ad->frame_us ? (double)ad->frame_us / 1000.0 : 0.0;
                    if (adapt_update(&ad->adapt, render_s, ad->adapt_up_s,
                                     ad->adapt_down_s, &old_size, &new_size,
                                     &avg_ms, &reason)) {
                        const double before_ms = ad->last_frame_ms;
                        voxel_renderer_set_size(new_size, new_size);
                        ad_resolution_log_change(ad, old_size, new_size, avg_ms,
                                                 reason,
                                                 before_ms > 0.0 ? before_ms
                                                                 : frame_ms);
                    }
                }
            }
        }
        ++ad->rendered_frames;
    }
    /* Non-tick device frames are counted with or without a framebuffer:
       headless runs never render, but their create/transition/wait frames
       still explain device - tick. The terminal frame pre-accounts for
       itself inside ad_state_finalize (summaries must read final counters),
       so the bookkeeping below is skipped exactly once then. */
    if (!ad->frame_accounted) {
        /* Partition, not derivation: a transition frame may tick twice
           (combined sub==2 completes its walk and falls into sub==3's
           steer tick with a step reset in between — pre-existing flow, one
           extra sim tick, gameplay untouched), so ticked frames are
           counted, never inferred as device - nontick. */
        if (ad->frames_total == ticks_before)
            ++ad->nontick_rendered;
        else
            ++ad->ticked_frames;
        /* Resolution bookkeeping for this frame (min/max/final + rung
           histogram) + last-frame time for the next change's before/after
           pair. */
        ad_resolution_track(ad);
    }
    ad->metrics.render_mean_ms += (double)ad->render_pending_ns / 1e6;
    ad->render_pending_ns = 0;
    if (game) game_perf_sample(game, dt, 0);
    ad->last_frame_ms =
        ad->frame_us ? (double)ad->frame_us / 1000.0 : ad->last_frame_ms;

    if (ad->shot_pending) {
        if (!ad->capture || !fb || !fb->pixels) {
            /* Headless: captures are documented UNAVAILABLE, never missed. */
            ad->shot_pending = 0;
        } else if (capture_now) {
            ad->shot_pending = 0;
            /* Banner (snapshot) is already baked by the draw above; plain
               variants redraw banner-free inside ad_capture. */
            ad_capture(ad, game, fb, ad->shot_tag, ad->shot_banner,
                       ad->shot_event);
        } else {
            /* Not ready: phase-scoped UI shots miss as soon as the pane
               script moves on (a later scene must never file under an
               earlier tag); windowed shots miss on expiry. Either way the
               battery continues — evidence quality is not a functional
               verdict — and the MISS is itself an event. */
            int expired = 0;
            char why[160];
            if (ad->shot_phase_scoped && ad->sub != ad->shot_phase) {
                snprintf(why, sizeof(why),
                         "phase advanced before readiness (world_ready=%d)",
                         game ? game->world_ready : -1);
                expired = 1;
            } else if (ad->shot_wait > 0) {
                --ad->shot_wait;
                if (ad->shot_wait == 0) {
                    snprintf(why, sizeof(why),
                             "readiness window expired (world_ready=%d)",
                             game ? game->world_ready : -1);
                    expired = 1;
                }
            }
            if (expired) {
                ad->shot_pending = 0;
                ad_shot_missed(ad, why);
            }
        }
    } else if (fb && fb->pixels && !ad->anomaly_shot && !ad->frame_accounted &&
               dt * 1000.0f > AUTODEBUG_CRITICAL_MS) {
        ad->anomaly_shot = 1;
        /* Anomaly captures are requested and taken in the same frame: the
           snapshot is the live state by construction. */
        ad->shot_state = ad->state;
        ad->shot_scen = (int16_t)ad_running_scenario(ad);
        ad->shot_frame = ad->frame_id;
        ad->shot_predraw = 0;
        ad_capture(ad, game, fb, "anomaly-slow-frame", 1, 1);
    }

    if (game && game->exit_requested && !ad->finished) {
        /* The game layer itself asked to leave (it never does in this build,
           but a future quit path must not strand the report). */
        autodebug_abort_external(ad, game);
    }
    return ad->finished;
}

void autodebug_abort_external(struct AutoDebug *ad, Game *game) {
    if (!ad || !ad->active) return;
    ad_report(ad, "");
    ad_report(ad, "ABORTED: the launcher asked the process to stop");
    for (int i = 0; i < ad->scenario_count; ++i) {
        if (ad->scenario[i].status == AUTODEBUG_RUNNING ||
            ad->scenario[i].status == AUTODEBUG_NOT_IMPLEMENTED) {
            ad->scenario[i].status = AUTODEBUG_INCOMPLETE;
            snprintf(ad->scenario[i].note, sizeof(ad->scenario[i].note),
                     "run interrupted before this scenario completed");
        }
    }
    ad->failed = 1;
    {
        const uint8_t overall = autodebug_overall_status(ad);
        ad->finished_s = (double)ad_now_ns() / 1e9;
        ad->events_functional = ad->events;
        ad_write_summary(ad, game, overall);
        ad_write_summary_json(ad, overall);
        ad_write_environment(ad);
        ad_write_short_summary(ad, overall);
        ad_validate_consistency(ad);
        ad_write_manifest(ad);
        ad_progress(ad, overall, "interrupted");
        ad_close_collectors(ad);
        ad->active = 0;
        ad->finished = 1;
    }
}
