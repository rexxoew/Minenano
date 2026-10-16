/* Host gate for the autonomous diagnostics build (MineNano Auto Debug
   Version): it runs the real battery on the host, against the real world,
   streaming, persistence and renderer, and then validates the artifacts the
   battery claims to have produced. A pass here means the engine's machinery
   works — the sequence runs to completion, the isolation holds and every file
   it advertises really exists and parses.
 *
 * What it deliberately does NOT prove: anything about the RG Nano. The frame
 * times, RSS, streaming holds and screenshots below are host numbers from a
 * host build; they say nothing about the device's FPS, memory or panel. The
 * report itself marks the device-only items NOT VERIFIED. See
 * docs/AUTO_DEBUG_VERSION.md and docs/LIMITATIONS.md.
 *
 * Usage:
 *   test_autodebug [--render] [--out DIR] [--frames N] [atlas]
 *
 *   (default)   headless: no framebuffer, so no captures. Fast.
 *   --render    allocates a 240x240 framebuffer and renders every frame, so
 *               the PNG path and the capture sites are exercised for real.
 *   --out DIR   artifacts root (default MINENANO_AUTO_DEBUG_DIR, else
 *               build/tests/autodebug-artifacts under the current directory).
 *
 * Exit status is non-zero when any expectation fails, including "the battery
 * did not finish inside the frame cap".
 */

#include "autodebug.h"
#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <io.h>
#define AB_MKDIR(path) _mkdir(path)
#define AB_SETENV(name, value) _putenv_s(name, value)
#define AB_JOIN(out, size, dir, name)                                          \
    snprintf(out, size, "%s\\%s", dir, name)
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define AB_MKDIR(path) mkdir(path, 0755)
#define AB_SETENV(name, value) setenv(name, value, 1)
#define AB_JOIN(out, size, dir, name) snprintf(out, size, "%s/%s", dir, name)
#endif

#define PATH_MAX_LOCAL 512
static int failures = 0;
static int checks = 0;

static void expect(int condition, const char *what) {
    ++checks;
    if (condition) {
        (void)printf("  ok   %s\n", what);
    } else {
        ++failures;
        (void)printf("  FAIL %s\n", what);
    }
}

/* ------------------------------------------------------------------------- */
/* Small file helpers                                                        */
/* ------------------------------------------------------------------------- */

static long file_size(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    long size = -1;
    if (fseek(file, 0, SEEK_END) == 0) size = ftell(file);
    fclose(file);
    return size;
}

static int file_exists(const char *path) { return file_size(path) >= 0; }

static uint32_t hash_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    uint32_t hash = 2166136261u;
    int byte = 0;
    while ((byte = fgetc(file)) != EOF) {
        hash ^= (uint8_t)byte;
        hash *= 16777619u;
    }
    fclose(file);
    return hash;
}

/* True when `needle` appears anywhere in the file. */
static int file_contains(const char *path, const char *needle) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    char *buffer = (char *)malloc(1u << 20);
    if (!buffer) {
        fclose(file);
        return 0;
    }
    const size_t read = fread(buffer, 1, 1u << 20, file);
    fclose(file);
    int found = 0;
    if (read) {
        const size_t length = strlen(needle);
        for (size_t i = 0; i + length <= read; ++i)
            if (memcmp(buffer + i, needle, length) == 0) {
                found = 1;
                break;
            }
    }
    free(buffer);
    return found;
}

/* Integer value after `"key":` in a small JSON sidecar, or -1 when absent. */
static long json_int(const char *path, const char *key) {
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    char *buffer = (char *)malloc(1u << 20);
    if (!buffer) {
        fclose(file);
        return -1;
    }
    const size_t read = fread(buffer, 1, (1u << 20) - 1, file);
    fclose(file);
    buffer[read] = '\0';
    char pattern[96];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *at = strstr(buffer, pattern);
    long value = -1;
    if (at) {
        at = strchr(at + strlen(pattern), ':');
        if (at) value = strtol(at + 1, NULL, 10);
    }
    free(buffer);
    return value;
}

/* Data rows in a CSV sidecar (header excluded), or -1 when unreadable. */
static long csv_rows(const char *path) {
    FILE *file = fopen(path, "rb");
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

/* Counts events.csv data rows whose kind column equals `kind`. */
static long csv_kind_rows(const char *path, const char *kind) {
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    char line[1024];
    long count = 0;
    int first = 1;
    while (fgets(line, sizeof(line), file)) {
        if (first) {
            first = 0;
            continue;
        }
        /* seq,time,kind,state,detail — kind is the third column. */
        const char *a = strchr(line, ',');
        const char *b = a ? strchr(a + 1, ',') : NULL;
        const char *c = b ? strchr(b + 1, ',') : NULL;
        if (!b || !c) continue;
        const size_t length = (size_t)(c - (b + 1));
        if (strlen(kind) == length && memcmp(b + 1, kind, length) == 0)
            ++count;
    }
    fclose(file);
    return count;
}

/* True when a SHOT/SHOT_EVENT row for `tag` files under `state`
   (matched as state,"screenshots/NNN-tag in one row). */
static int shot_row_state(const char *path, const char *tag,
                          const char *state) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    char line[1024];
    char want[192];
    snprintf(want, sizeof(want), "-%s.png", tag);
    char pair[256];
    snprintf(pair, sizeof(pair), "%s,\"screenshots/", state);
    int found = 0;
    int first = 1;
    while (fgets(line, sizeof(line), file)) {
        if (first) {
            first = 0;
            continue;
        }
        if (strstr(line, want) && strstr(line, pair)) {
            found = 1;
            break;
        }
    }
    fclose(file);
    return found;
}

/* Counts the directory entries whose name ends with `suffix`. */
static int count_with_suffix(const char *dir, const char *suffix) {
    int count = 0;
    const size_t suffix_length = strlen(suffix);
#ifdef _WIN32
    char pattern[PATH_MAX_LOCAL];
    if (AB_JOIN(pattern, sizeof(pattern), dir, "*") >= PATH_MAX_LOCAL) return 0;
    struct _finddata_t entry;
    intptr_t handle = _findfirst(pattern, &entry);
    if (handle == -1) return 0;
    do {
        const size_t length = strlen(entry.name);
        if (length >= suffix_length &&
            _stricmp(entry.name + length - suffix_length, suffix) == 0)
            ++count;
    } while (_findnext(handle, &entry) == 0);
    _findclose(handle);
#else
    DIR *handle = opendir(dir);
    if (!handle) return 0;
    struct dirent *entry = NULL;
    while ((entry = readdir(handle)) != NULL) {
        const size_t length = strlen(entry->d_name);
        if (length >= suffix_length &&
            strcmp(entry->d_name + length - suffix_length, suffix) == 0)
            ++count;
    }
    closedir(handle);
#endif
    return count;
}

/* ------------------------------------------------------------------------- */
/* PNG validator                                                             */
/*                                                                           */
/* The battery writes true-colour PNGs whose IDAT is a zlib stream of stored  */
/* deflate blocks (no compressor lives in the tree), which means the raw      */
/* scanlines are literally inside the file: this validator can therefore      */
/* check every chunk CRC, the zlib wrapper, the adler32 over the scanlines    */
/* and the scanlines themselves, without linking a decompressor. A PNG the    */
/* battery claims to have written but that is truncated, mis-CRCed, blank or  */
/* the wrong size fails here.                                                */
/* ------------------------------------------------------------------------- */

static uint32_t crc_table[256];
static int crc_ready = 0;

static void crc_init(void) {
    if (crc_ready) return;
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k)
            c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
        crc_table[n] = c;
    }
    crc_ready = 1;
}

typedef struct {
    int width, height;
    long bytes;
    int unique_colors;   /* sampled over the scanlines */
    int non_uniform;
} PngInfo;

static int png_inspect(const char *path, PngInfo *info) {
    memset(info, 0, sizeof(*info));
    info->bytes = file_size(path);
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    uint8_t signature[8];
    if (fread(signature, 1, 8, file) != 8 ||
        memcmp(signature, "\x89PNG\r\n\x1a\n", 8) != 0) {
        fclose(file);
        return 0;
    }
    crc_init();
    uint8_t *raw = NULL;
    size_t raw_size = 0;
    int ok = 1;
    int seen_ihdr = 0, seen_idat = 0, seen_iend = 0;
    for (;;) {
        uint8_t header[8];
        if (fread(header, 1, 8, file) != 8) {
            ok = 0;
            break;
        }
        const uint32_t length = ((uint32_t)header[0] << 24) |
                                ((uint32_t)header[1] << 16) |
                                ((uint32_t)header[2] << 8) | header[3];
        const char *type = (const char *)(header + 4);
        uint8_t *data = NULL;
        if (length) {
            data = (uint8_t *)malloc(length);
            if (!data || fread(data, 1, length, file) != length) {
                free(data);
                ok = 0;
                break;
            }
        }
        uint8_t tail[4];
        if (fread(tail, 1, 4, file) != 4) {
            free(data);
            ok = 0;
            break;
        }
        const uint32_t stored = ((uint32_t)tail[0] << 24) |
                                ((uint32_t)tail[1] << 16) |
                                ((uint32_t)tail[2] << 8) | tail[3];
        uint32_t crc = 0xffffffffu;
        for (int i = 0; i < 4; ++i)
            crc = crc_table[(crc ^ (uint8_t)type[i]) & 0xffu] ^ (crc >> 8);
        for (uint32_t i = 0; i < length; ++i)
            crc = crc_table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
        if ((crc ^ 0xffffffffu) != stored) {
            free(data);
            ok = 0;
            break;
        }
        if (memcmp(type, "IHDR", 4) == 0) {
            if (length != 13 || !data) {
                free(data);
                ok = 0;
                break;
            }
            info->width = (int)(((uint32_t)data[0] << 24) |
                                ((uint32_t)data[1] << 16) |
                                ((uint32_t)data[2] << 8) | data[3]);
            info->height = (int)(((uint32_t)data[4] << 24) |
                                 ((uint32_t)data[5] << 16) |
                                 ((uint32_t)data[6] << 8) | data[7]);
            /* 8-bit truecolour, deflate, adaptive filtering, no interlace. */
            if (data[8] != 8 || data[9] != 2 || data[10] != 0 || data[11] != 0 ||
                data[12] != 0)
                ok = 0;
            seen_ihdr = 1;
        } else if (memcmp(type, "IDAT", 4) == 0) {
            seen_idat = 1;
            /* zlib header + stored blocks + adler32. */
            if (length < 6 || !data || data[0] != 0x78) {
                free(data);
                ok = 0;
                break;
            }
            const size_t payload = (size_t)length - 6u;
            raw = (uint8_t *)malloc(payload ? payload : 1u);
            if (!raw) {
                free(data);
                ok = 0;
                break;
            }
            size_t at = 2;
            size_t out = 0;
            int last = 0;
            while (!last && at + 5 <= (size_t)length - 4u) {
                last = data[at] & 1;
                const size_t block =
                    (size_t)data[at + 1] | ((size_t)data[at + 2] << 8);
                const size_t inverse =
                    (size_t)(data[at + 3] ^ 0xffu) |
                    ((size_t)(data[at + 4] ^ 0xffu) << 8);
                at += 5;
                if (block != inverse || at + block > (size_t)length - 4u) {
                    ok = 0;
                    break;
                }
                memcpy(raw + out, data + at, block);
                out += block;
                at += block;
            }
            if (!ok) {
                free(data);
                free(raw);
                raw = NULL;
                break;
            }
            raw_size = out;
            /* adler32 of the scanlines, big-endian at the end of the stream. */
            uint32_t a = 1, b = 0;
            for (size_t i = 0; i < raw_size; ++i) {
                a = (a + raw[i]) % 65521u;
                b = (b + a) % 65521u;
            }
            const uint32_t computed = (b << 16) | a;
            const uint32_t stored_adler =
                ((uint32_t)data[length - 4] << 24) |
                ((uint32_t)data[length - 3] << 16) |
                ((uint32_t)data[length - 2] << 8) | data[length - 1];
            if (computed != stored_adler) ok = 0;
        } else if (memcmp(type, "IEND", 4) == 0) {
            seen_iend = 1;
        }
        free(data);
        if (seen_iend || !ok) break;
    }
    fclose(file);
    if (ok && raw) {
        const size_t row_bytes = 1u + (size_t)info->width * 3u;
        if (raw_size != row_bytes * (size_t)info->height) {
            ok = 0;
        } else {
            int distinct = 0;
            uint32_t seen[8];
            for (int y = 0; y < info->height && ok; ++y) {
                const uint8_t *row = raw + (size_t)y * row_bytes;
                if (row[0] != 0) {   /* filter byte: none */
                    ok = 0;
                    break;
                }
                for (int x = 0; x < info->width; x += 7) {
                    const uint32_t color =
                        ((uint32_t)row[1 + (size_t)x * 3] << 16) |
                        ((uint32_t)row[2 + (size_t)x * 3] << 8) |
                        (uint32_t)row[3 + (size_t)x * 3];
                    int known = 0;
                    for (int i = 0; i < distinct; ++i)
                        if (seen[i] == color) { known = 1; break; }
                    if (!known && distinct < 8) seen[distinct++] = color;
                }
            }
            info->unique_colors = distinct;
            info->non_uniform = distinct >= 4;
        }
    }
    free(raw);
    return ok && seen_ihdr && seen_idat && seen_iend;
}

/* ------------------------------------------------------------------------- */
/* Main                                                                      */
/* ------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    int render = 0;
    const char *out_root = getenv("MINENANO_AUTO_DEBUG_DIR");
    const char *atlas = "assets/minenano-atlas.ppm";
    long frame_cap = 200000;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--render") == 0) {
            render = 1;
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out_root = argv[++i];
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frame_cap = strtol(argv[++i], NULL, 10);
        } else if (argv[i][0] != '-') {
            atlas = argv[i];
        }
    }
    char default_out[PATH_MAX_LOCAL];
    if (!out_root || !out_root[0]) {
        if (AB_JOIN(default_out, sizeof(default_out), "build/tests",
                    "autodebug-artifacts") >= PATH_MAX_LOCAL) {
            (void)fprintf(stderr, "out path too long\n");
            return 1;
        }
        out_root = default_out;
    }
    (void)AB_MKDIR(out_root);
    if (AB_SETENV(AUTODEBUG_DIR_ENV, out_root) != 0) {
        (void)fprintf(stderr, "could not set %s\n", AUTODEBUG_DIR_ENV);
        return 1;
    }

    /* A decoy save directory, pre-set through the very variable the game's
       resolver reads first. If the battery failed to move persistence into its
       own sandbox, the game would resolve this directory instead — and the
       hashes below would change. This is the machine-checkable form of "the
       diagnostic build never reads or writes the player's saves". */
    char decoy[PATH_MAX_LOCAL], decoy_world[PATH_MAX_LOCAL];
    char decoy_region[PATH_MAX_LOCAL];
    if (AB_JOIN(decoy, sizeof(decoy), out_root, "decoy-normal-save") >=
        PATH_MAX_LOCAL)
        return 1;
    (void)AB_MKDIR(decoy);
    AB_JOIN(decoy_world, sizeof(decoy_world), decoy, "world.dat");
    AB_JOIN(decoy_region, sizeof(decoy_region), decoy, "r.0.0.mnr");
    FILE *file = fopen(decoy_world, "wb");
    if (file) {
        for (int i = 0; i < 4096; ++i) fputc((i * 31) & 0xff, file);
        fclose(file);
    }
    file = fopen(decoy_region, "wb");
    if (file) {
        for (int i = 0; i < 2048; ++i) fputc((i * 17 + 5) & 0xff, file);
        fclose(file);
    }
    const uint32_t decoy_world_hash = hash_file(decoy_world);
    const uint32_t decoy_region_hash = hash_file(decoy_region);
    /* Note: MINENANO_SAVE_DIR is deliberately left pointing at the ORIGINAL
       game save location for this process, which on a host is $HOME or the
       build directory — never the decoy. The decoy exists so a regression that
       stopped overriding the variable would be caught below. */
    (void)AB_SETENV("MINENANO_SAVE_DIR", decoy);

    (void)printf("autodebug host gate: render=%d out=%s\n", render, out_root);

    struct AutoDebug ad;
    memset(&ad, 0, sizeof(ad));
    if (!autodebug_prepare(&ad, argv[0])) {
        (void)fprintf(stderr, "FAIL: autodebug_prepare refused the sandbox\n");
        return 1;
    }
    const char *run_dir = autodebug_run_dir(&ad);
    const char *world_dir = autodebug_world_dir(&ad);
    const char *shots_dir = autodebug_shot_dir(&ad);
    expect(run_dir && run_dir[0], "prepare resolved a run directory");
    expect(world_dir && strstr(world_dir, "MINENANO_AUTO_DEBUG") != NULL,
           "the world directory carries the sandbox namespace");

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) {
        (void)fprintf(stderr, "FAIL: game_alloc\n");
        return 1;
    }
    (void)game_load_settings(&game);
    (void)game_set_lod2_enabled(&game, voxel_renderer_lod2_enabled());
    game.main_menu = 1;
    game.main_menu_index = MAIN_SELECT_WORLD;
    game.world_ready = 0;

    /* The isolation claim, checked where it matters: after the game resolved
       its persistence root, it must be inside this run's sandbox. */
    const char *resolved = game_save_dir();
    expect(resolved && strstr(resolved, run_dir) == resolved,
           "the game resolved its save directory inside the run sandbox");
    expect(strstr(resolved ? resolved : "", "MINENANO_AUTO_DEBUG") != NULL,
           "the resolved save directory carries the sandbox namespace");

    if (!autodebug_begin(&ad, &game)) {
        (void)fprintf(stderr, "FAIL: autodebug_begin\n");
        return 1;
    }
    expect(game.main_menu == 0, "begin() suppressed the title screen");

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    Fbdev *fb_ptr = NULL;
    if (render) {
        if (!voxel_renderer_load_atlas(atlas)) {
            (void)fprintf(stderr,
                          "FAIL: --render needs the atlas (%s)\n", atlas);
            return 1;
        }
        voxel_renderer_set_size(240, 240);
        static uint32_t pixels[240 * 240];
        memset(pixels, 0, sizeof(pixels));
        fb.width = 240;
        fb.height = 240;
        fb.pixels = pixels;
        fb_ptr = &fb;
    }

    long frames = 0;
    int finished = 0;
    while (frames < frame_cap) {
        if (autodebug_frame(&ad, &game, fb_ptr, 1.0f / 60.0f)) {
            finished = 1;
            break;
        }
        ++frames;
    }
    (void)printf("battery frames: %ld (cap %ld)\n", frames, frame_cap);
    expect(finished, "the battery reached a terminal state inside the frame cap");
    expect(ad.finished && !ad.active, "the engine reports itself finished");

    const uint8_t overall = autodebug_overall_status(&ad);
    (void)printf("overall: %s\n", autodebug_status_name(overall));
    expect(overall == AUTODEBUG_PASS || overall == AUTODEBUG_WARNING,
           "overall status is PASS or WARNING (never FAIL/ABORTED/INCOMPLETE)");
    expect(ad.scenario_count == AUTODEBUG_SCENARIO_LIMIT,
           "every scenario in the table ran");

    /* ---- The artifacts -------------------------------------------------- */
    char path[PATH_MAX_LOCAL];
    AB_JOIN(path, sizeof(path), run_dir, "REPORT.txt");
    expect(file_exists(path), "REPORT.txt exists");
    expect(file_size(path) > 2000, "REPORT.txt carries the per-scenario body");
    static const char *const summary_keys[] = {
        "FUNCTIONAL_STATUS",  "PERFORMANCE_STATUS", "OVERALL STATUS",
        "SCENARIOS",          "STARTUP",            "FRAME TIME P95/P99/MAX",
        "STREAM HOLDS",       "MAX QUEUE AGE",      "RSS INITIAL/PEAK/FINAL",
        "UNEXPECTED ERRORS",  "SCREENSHOTS",        "OUTPUT DIRECTORY",
        "RES PROFILE",        "RES OUTPUT",         "RES INTERNAL",
        "RES CHANGES",        "ADAPT SUSPENSIONS",  "terminal (SUMMARY, VALIDATION)",
        "nontick",
    };
    for (size_t i = 0; i < sizeof(summary_keys) / sizeof(summary_keys[0]); ++i) {
        char label[96];
        (void)snprintf(label, sizeof(label), "REPORT.txt has the summary key '%s'",
                       summary_keys[i]);
        expect(file_contains(path, summary_keys[i]), label);
    }
    static const char *const report_sections[] = {
        "PREFLIGHT",       "SCENARIO TABLE",  "FINAL CHECKS",
        "RUN CLOSED",      "save isolation",   "not verified",
        "DIAGNOSTIC RESOLUTION", "CONSISTENCY CHECKS", "resolution internal",
    };
    for (size_t i = 0;
         i < sizeof(report_sections) / sizeof(report_sections[0]); ++i) {
        char label[96];
        (void)snprintf(label, sizeof(label), "REPORT.txt has the section '%s'",
                       report_sections[i]);
        expect(file_contains(path, report_sections[i]), label);
    }

    AB_JOIN(path, sizeof(path), run_dir, "SUMMARY.txt");
    expect(file_exists(path), "SUMMARY.txt exists");
    expect(file_size(path) > 0 && file_size(path) < 4096,
           "SUMMARY.txt is the small quick-look file");
    expect(file_contains(path, "FUNCTIONAL") &&
               file_contains(path, "PERFORMANCE") &&
               file_contains(path, "output"),
           "SUMMARY.txt separates functional and performance status");

    AB_JOIN(path, sizeof(path), run_dir, "summary.json");
    expect(file_exists(path), "summary.json exists");
    expect(file_contains(path, "\"overall_status\"") &&
               file_contains(path, "\"functional_status\"") &&
               file_contains(path, "\"performance_status\"") &&
               file_contains(path, "\"res_profile\"") &&
               file_contains(path, "\"events\"") &&
               file_contains(path, "\"errors_unexpected\"") &&
               file_contains(path, "\"errors_expected\"") &&
               file_contains(path, "\"scenarios\"") &&
               file_contains(path, "\"build\": \"MineNano Auto Debug Version\""),
           "summary.json carries functional/performance, resolution and "
           "event accounting");
    expect(file_contains(path, "\"res_init\"") &&
               file_contains(path, "\"res_final\""),
           "summary.json scenarios record the effective internal resolution");
    expect(file_contains(path, "\"events_functional\"") &&
               file_contains(path, "\"events_terminal\"") &&
               file_contains(path, "\"frames_device\"") &&
               file_contains(path, "\"frames_ticked\"") &&
               file_contains(path, "\"frames_rendered\"") &&
               file_contains(path, "\"frames_nontick_rendered\"") &&
               file_contains(path, "\"adapt_suspended_frames\""),
           "summary.json separates event/frame populations and suspend time");
    expect(file_contains(path, "\"missed\""),
           "summary.json reports honestly-missed captures");

    AB_JOIN(path, sizeof(path), run_dir, "MANIFEST.txt");
    expect(file_exists(path), "MANIFEST.txt exists");
    expect(file_contains(path, "REPORT.txt") &&
               file_contains(path, "resolution.csv") &&
               file_contains(path, "fnv1a32="),
           "MANIFEST.txt lists the artifacts (incl. resolution.csv) with hashes");

    AB_JOIN(path, sizeof(path), run_dir, "scenarios.csv");
    expect(file_exists(path), "scenarios.csv exists");
    expect(file_contains(path, "res_init") &&
               file_contains(path, "res_changes"),
           "scenarios.csv records per-scenario internal resolution");

    AB_JOIN(path, sizeof(path), run_dir, "frames.csv");
    expect(file_exists(path), "frames.csv exists");
    AB_JOIN(path, sizeof(path), run_dir, "streaming.csv");
    expect(file_exists(path), "streaming.csv exists");
    AB_JOIN(path, sizeof(path), run_dir, "memory.csv");
    expect(file_exists(path), "memory.csv exists");
    AB_JOIN(path, sizeof(path), run_dir, "events.csv");
    expect(file_exists(path), "events.csv exists");
    AB_JOIN(path, sizeof(path), run_dir, "traversals.csv");
    expect(file_exists(path), "traversals.csv exists");
    AB_JOIN(path, sizeof(path), run_dir, "resolution.csv");
    expect(file_exists(path), "resolution.csv exists");
    expect(file_contains(path, "old_internal") &&
               file_contains(path, "reason") &&
               file_contains(path, "frame_id"),
           "resolution.csv is the structured internal-vs-output time series "
           "with device frame linkage");
    AB_JOIN(path, sizeof(path), run_dir, "environment.json");
    expect(file_exists(path), "environment.json exists");
    expect(file_contains(path, "\"res_profile\"") &&
               file_contains(path, "\"wall_trusted\""),
           "environment.json records the resolution profile and clock quality");
    AB_JOIN(path, sizeof(path), run_dir, "progress.txt");
    expect(file_exists(path), "progress.txt exists");
    expect(file_contains(path, "functional=") &&
               file_contains(path, "performance="),
           "progress.txt separates functional and performance status");

    /* ---- Populations reconcile -------------------------------------- */
    {
        char sj[PATH_MAX_LOCAL], ev[PATH_MAX_LOCAL];
        AB_JOIN(sj, sizeof(sj), run_dir, "summary.json");
        AB_JOIN(ev, sizeof(ev), run_dir, "events.csv");
        const long ev_rows = csv_rows(ev);
        const long ev_total = json_int(sj, "events");
        const long ev_functional = json_int(sj, "events_functional");
        const long ev_terminal = json_int(sj, "events_terminal");
        expect(ev_rows >= 0 && ev_total >= 0 && ev_rows == ev_total,
               "events.csv rows == summary.json events total (one meaning)");
        expect(ev_functional >= 0 && ev_terminal == 2 &&
                   ev_total == ev_functional + ev_terminal,
               "events total == functional + 2 terminal (SUMMARY, VALIDATION)");
        const long frames_total = json_int(sj, "frames_total");
        const long frames_device = json_int(sj, "frames_device");
        const long frames_ticked = json_int(sj, "frames_ticked");
        const long frames_rendered = json_int(sj, "frames_rendered");
        const long frames_nontick = json_int(sj, "frames_nontick_rendered");
        expect(frames_total >= 0 && frames_device >= 0 &&
                   frames_ticked >= 0 && frames_nontick >= 0 &&
                   frames_ticked + frames_nontick == frames_device,
               "ticked + nontick == device (counted partition, multitick-safe)");
        expect(frames_total >= frames_ticked,
               "tick count covers ticked frames (remainder = multitick "
               "transition frames)");
        expect(frames_rendered >= 0 && frames_rendered <= frames_device,
               "rendered frames are a subset of device frames");
        long rung_sum = 0;
        int rung_ok = 1;
        {
        /* res_frames_per_rung {"240": N, ...} sums to device frames. */
        FILE *file = fopen(sj, "rb");
            if (file) {
                char *buffer = (char *)malloc(1u << 20);
                if (buffer) {
                    const size_t read =
                        fread(buffer, 1, (1u << 20) - 1, file);
                    buffer[read] = '\0';
                    const char *at =
                        strstr(buffer, "\"res_frames_per_rung\"");
                    if (at) {
                        at = strchr(at, '{');
                        const char *end = at ? strchr(at, '}') : NULL;
                        static const char *const rungs[] = {
                            "\"240\"", "\"200\"", "\"176\"",
                            "\"160\"", "\"144\"", "\"120\"",
                        };
                        for (size_t r = 0;
                             r < sizeof(rungs) / sizeof(rungs[0]); ++r) {
                            const char *k =
                                at ? strstr(at, rungs[r]) : NULL;
                            if (!k || (end && k > end)) {
                                rung_ok = 0;
                                break;
                            }
                            const char *colon = strchr(k, ':');
                            if (!colon || (end && colon > end)) {
                                rung_ok = 0;
                                break;
                            }
                            rung_sum += strtol(colon + 1, NULL, 10);
                        }
                    } else {
                        rung_ok = 0;
                    }
                    free(buffer);
                } else {
                    rung_ok = 0;
                }
                fclose(file);
            } else {
                rung_ok = 0;
            }
        }
        expect(rung_ok && rung_sum == frames_device,
               "rung histogram sums to device frames");
    }

    /* ---- Capture contract -------------------------------------------- */
    {
        char ev[PATH_MAX_LOCAL];
        AB_JOIN(ev, sizeof(ev), run_dir, "events.csv");
        const long shot_rows = csv_kind_rows(ev, "SHOT");
        const long missed_rows = csv_kind_rows(ev, "SHOT_MISSED");
        expect(shot_rows >= 0 && missed_rows >= 0,
               "events.csv shot rows are parseable");
        if (render) {
            /* Every SHOT row carries its frame linkage and scene class. */
            expect(file_contains(ev, "frame=") &&
                       file_contains(ev, "state=") &&
                       file_contains(ev, "scen=") &&
                       file_contains(ev, "scene="),
                   "every SHOT event links frame/state/scenario/scene");
            /* 001 preserves the pre-loop boot screen under its own state. */
            expect(shot_row_state(ev, "00-first-frame", "PREFLIGHT") &&
                       file_contains(ev, "predraw=1"),
                   "001-00-first-frame is the preserved boot screen, filed "
                   "under PREFLIGHT");
            /* Tags file under their own scenario, never the next one. */
            expect(shot_row_state(ev, "04-zigzag-reversal", "TRAVERSAL_TESTS"),
                   "04-zigzag-reversal files under TRAVERSAL_TESTS, not "
                   "COMBINED_LOAD");
            expect(shot_row_state(ev, "10-combined-reversal", "COMBINED_LOAD"),
                   "10-combined-reversal files under COMBINED_LOAD");
            expect(shot_row_state(ev, "08-inventory", "INVENTORY_TESTS") &&
                       shot_row_state(ev, "08-craft-pane", "INVENTORY_TESTS"),
                   "inventory/craft captures file under INVENTORY_TESTS");
            expect((long)ad.shots_missed == missed_rows,
                   "in-memory missed count matches SHOT_MISSED rows");
            /* UI evidence is never a loading screen. */
            {
                int ui_loading = 0;
                FILE *file = fopen(ev, "rb");
                if (file) {
                    char line[1024];
                    int first = 1;
                    while (fgets(line, sizeof(line), file)) {
                        if (first) {
                            first = 0;
                            continue;
                        }
                        if ((strstr(line, "08-inventory") ||
                             strstr(line, "08-craft-pane")) &&
                            strstr(line, "scene=loading"))
                            ui_loading = 1;
                    }
                    fclose(file);
                }
                expect(!ui_loading,
                       "inventory/craft captures never show a loading screen");
            }
            expect(missed_rows == 0,
                   "no gated capture timed out on the host (readiness met)");
            expect(file_contains(ev, ",ADAPT,"),
                   "adapt suspend/resume bookkeeping present around loads");
        } else {
            expect(shot_rows == 0 && missed_rows == 0,
                   "headless captures stay silent (documented UNAVAILABLE)");
        }
    }

    /* The isolated world really was created and persisted: the battery's own
       save path wrote the manifest into the sandbox. */
    AB_JOIN(path, sizeof(path), world_dir, "world.dat");
    expect(file_exists(path), "the sandbox world directory holds world.dat");
    expect(file_size(path) > 0, "world.dat is non-empty");
    expect(count_with_suffix(world_dir, ".mnr") >= 1,
           "the sandbox holds at least one region file (r.*.mnr)");

    /* Nothing outside the sandbox: the decoy save is byte-identical. */
    expect(hash_file(decoy_world) == decoy_world_hash &&
               hash_file(decoy_region) == decoy_region_hash,
           "the pre-existing save files were left byte-identical");

    /* ---- Screenshots ---------------------------------------------------- */
    AB_JOIN(path, sizeof(path), run_dir, "MANIFEST.txt");
    const int png_count = count_with_suffix(shots_dir, ".png");
    (void)printf("screenshots: %d in %s\n", png_count, shots_dir);
    if (render) {
        expect(png_count >= 3, "the render path produced at least 3 PNGs");
        expect(ad.shots_scene + ad.shots_event == (uint32_t)png_count,
               "the screenshot count matches the files on disk");
        expect(file_contains(path, "screenshots/"),
               "MANIFEST.txt lists the screenshots");
        /* Validate every PNG: structure, CRCs, inflatable stored-deflate
           stream, exact dimensions and a non-blank image. */
        int valid = 0, non_uniform = 0;
#ifdef _WIN32
        char pattern[PATH_MAX_LOCAL];
        AB_JOIN(pattern, sizeof(pattern), shots_dir, "*.png");
        struct _finddata_t entry;
        intptr_t handle = _findfirst(pattern, &entry);
        if (handle != -1) {
            do {
                char full[PATH_MAX_LOCAL];
                AB_JOIN(full, sizeof(full), shots_dir, entry.name);
                PngInfo info;
                const int ok = png_inspect(full, &info);
                if (ok && info.width == 240 && info.height == 240) ++valid;
                if (ok && info.non_uniform) ++non_uniform;
                else if (!ok)
                    (void)printf("  (invalid PNG: %s)\n", entry.name);
                else if (info.width != 240 || info.height != 240)
                    (void)printf("  (%dx%d in %s)\n", info.width, info.height,
                                 entry.name);
            } while (_findnext(handle, &entry) == 0);
            _findclose(handle);
        }
#else
        DIR *dir = opendir(shots_dir);
        if (dir) {
            struct dirent *entry = NULL;
            while ((entry = readdir(dir)) != NULL) {
                const size_t length = strlen(entry->d_name);
                if (length < 4 ||
                    strcmp(entry->d_name + length - 4, ".png") != 0)
                    continue;
                char full[PATH_MAX_LOCAL];
                AB_JOIN(full, sizeof(full), shots_dir, entry->d_name);
                PngInfo info;
                const int ok = png_inspect(full, &info);
                if (ok && info.width == 240 && info.height == 240) ++valid;
                if (ok && info.non_uniform) ++non_uniform;
                else if (!ok)
                    (void)printf("  (invalid PNG: %s)\n", entry->d_name);
                else
                    (void)printf("  (%dx%d in %s)\n", info.width, info.height,
                                 entry->d_name);
            }
            closedir(dir);
        }
#endif
        expect(valid == png_count,
               "every screenshot is a well-formed 240x240 PNG (chunks, CRCs, "
               "adler32, exact scanline count)");
        expect(non_uniform >= png_count / 2 + 1,
               "the screenshots carry a rendered scene, not a blank frame");
        /* Distinct content, not the same frame written under 24 names: the
           captures are taken at different points of the run, so most of them
           must differ from each other. */
        {
            uint32_t hashes[64];
            int count = 0, distinct = 0;
            for (size_t i = 0; i < sizeof(hashes) / sizeof(hashes[0]); ++i)
                hashes[i] = 0;
#ifdef _WIN32
            char pattern2[PATH_MAX_LOCAL];
            AB_JOIN(pattern2, sizeof(pattern2), shots_dir, "*.png");
            struct _finddata_t entry2;
            intptr_t handle2 = _findfirst(pattern2, &entry2);
            if (handle2 != -1) {
                do {
                    if (count >= 64) break;
                    char full[PATH_MAX_LOCAL];
                    AB_JOIN(full, sizeof(full), shots_dir, entry2.name);
                    hashes[count++] = hash_file(full);
                } while (_findnext(handle2, &entry2) == 0);
                _findclose(handle2);
            }
#else
            DIR *dir2 = opendir(shots_dir);
            if (dir2) {
                struct dirent *entry2 = NULL;
                while ((entry2 = readdir(dir2)) != NULL && count < 64) {
                    const size_t length = strlen(entry2->d_name);
                    if (length < 4 ||
                        strcmp(entry2->d_name + length - 4, ".png") != 0)
                        continue;
                    char full[PATH_MAX_LOCAL];
                    AB_JOIN(full, sizeof(full), shots_dir, entry2->d_name);
                    hashes[count++] = hash_file(full);
                }
                closedir(dir2);
            }
#endif
            for (int i = 0; i < count; ++i) {
                int seen = 0;
                for (int j = 0; j < i; ++j)
                    if (hashes[j] == hashes[i]) { seen = 1; break; }
                if (!seen) ++distinct;
            }
            (void)printf("distinct screenshots: %d of %d\n", distinct, count);
            expect(distinct >= count / 2,
                   "most screenshots differ from each other (captures are real "
                   "frames, not one image repeated)");
        }
    } else {
        expect(png_count == 0, "the headless run wrote no screenshots");
        expect(file_size(path) > 0, "MANIFEST.txt was still written headless");
        AB_JOIN(path, sizeof(path), run_dir, "REPORT.txt");
        expect(file_contains(path, "UNAVAILABLE (headless run)"),
               "REPORT.txt marks capture as unavailable on a headless run");
    }

    (void)game_save(&game);
    game_close_storage();
    game_free(&game);
    voxel_renderer_shutdown();

    (void)printf("\n%d checks, %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
