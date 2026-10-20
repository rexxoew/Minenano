#include "game.h"
#include "region_store.h"
#include "world.h"
#include "worldgen.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <io.h>
#define MINENANO_MKDIR(path) _mkdir(path)
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <dirent.h>
#define MINENANO_MKDIR(path) mkdir(path, 0755)
#endif

#define PATH_LIMIT 512

/* Legacy v12 full-map save name. MNR2 never reads, writes or deletes it; it is
   only referenced so the first-run message can name the untouched file. */
#define WORLD_NAME "minenano-save.dat"
#define SETTINGS_NAME "minenano.cfg"

static char save_dir[PATH_LIMIT];
/* Active world slot directory (save_dir/worldN). While no slot is selected
   (world_slot < 0) the world lives directly in save_dir, which is the
   pre-slot layout every harness still uses. */
static char world_dir[PATH_LIMIT];
static int world_slot = -1;
static char program_dir[PATH_LIMIT];
static int save_dir_ready = 0;
static int save_dir_writable = 0;

void game_set_program_path(const char *program_path) {
    program_dir[0] = '\0';
    if (!program_path) return;
    const char *slash = strrchr(program_path, '/');
    const char *backslash = strrchr(program_path, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
    if (!slash) return;
    const size_t length = (size_t)(slash - program_path);
    if (length == 0 || length >= sizeof(program_dir)) return;
    memcpy(program_dir, program_path, length);
    program_dir[length] = '\0';
}

static int ends_with_separator(const char *dir) {
    const size_t length = strlen(dir);
    if (!length) return 1;
    return dir[length - 1] == '/' || dir[length - 1] == '\\';
}

static int join_path(char *out, size_t out_size, const char *dir,
                     const char *name) {
    if (!dir || !dir[0]) return 0;
    const int written = snprintf(out, out_size, "%s%s%s", dir,
                                 ends_with_separator(dir) ? "" : "/", name);
    return written >= 0 && (size_t)written < out_size;
}

/* A save location the RG Nano can actually write to. The OPK itself is a
   read-only SquashFS mount, so the executable directory is only usable when
   the game was unpacked to writable storage. */
static int directory_is_writable(const char *dir) {
    char probe[PATH_LIMIT];
    if (!join_path(probe, sizeof(probe), dir, ".minenano-probe")) return 0;
    FILE *file = fopen(probe, "wb");
    if (!file) return 0;
    const int ok = fputc('x', file) != EOF && fflush(file) == 0;
    fclose(file);
    remove(probe);
    return ok;
}

static void adopt_dir(const char *dir) {
    snprintf(save_dir, sizeof(save_dir), "%s", dir);
}

static int resolve_save_dir(void) {
    if (save_dir_ready) return save_dir_writable;
    char candidate[PATH_LIMIT];
    save_dir_ready = 1;
    save_dir_writable = 0;

    const char *env = getenv("MINENANO_SAVE_DIR");
    if (env && env[0] && directory_is_writable(env)) {
        adopt_dir(env);
        save_dir_writable = 1;
        return 1;
    }
    if (program_dir[0] && directory_is_writable(program_dir)) {
        adopt_dir(program_dir);
        save_dir_writable = 1;
        return 1;
    }
    const char *home = getenv("HOME");
    if (home && home[0] && directory_is_writable(home)) {
        adopt_dir(home);
        save_dir_writable = 1;
        return 1;
    }
    const char *profile = getenv("USERPROFILE");
    if (profile && profile[0] && directory_is_writable(profile)) {
        adopt_dir(profile);
        save_dir_writable = 1;
        return 1;
    }
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0] && join_path(candidate, sizeof(candidate), xdg, "minenano")) {
        (void)MINENANO_MKDIR(candidate);
        if (directory_is_writable(candidate)) {
            adopt_dir(candidate);
            save_dir_writable = 1;
            return 1;
        }
    }
    if (directory_is_writable(".")) {
        adopt_dir(".");
        save_dir_writable = 1;
        return 1;
    }
    if (directory_is_writable("/tmp")) {
        adopt_dir("/tmp");
        save_dir_writable = 1;
        return 1;
    }

    /* Nothing is writable: still pick a readable location so an existing save
       can be played, and let the caller report the failure on screen. */
    if (home && home[0]) adopt_dir(home);
    else if (program_dir[0]) adopt_dir(program_dir);
    else adopt_dir(".");
    return 0;
}

static int resolve_paths(char *world, size_t world_size, char *settings,
                         size_t settings_size) {
    (void)resolve_save_dir();
    return join_path(world, world_size, save_dir, WORLD_NAME) &&
           join_path(settings, settings_size, save_dir, SETTINGS_NAME);
}

/* ------------------------------------------------------------------------- */
/* Small serialisation helpers                                               */
/* ------------------------------------------------------------------------- */

static uint32_t checksum(const uint8_t *data, size_t length) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; ++i) hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

static int write_bytes(FILE *file, const void *value, size_t size) {
    return fwrite(value, 1, size, file) == size;
}

static int read_bytes(FILE *file, void *value, size_t size) {
    return fread(value, 1, size, file) == size;
}

/* Push buffered bytes to the OS, then ask the OS to commit the file contents
   before the temporary file is made visible under its final name. */
static int sync_file(FILE *file) {
    if (fflush(file) != 0) return 0;
#ifdef _WIN32
    return _commit(_fileno(file)) == 0;
#else
    return fsync(fileno(file)) == 0;
#endif
}

static int path_is_separator(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

static int parent_directory(const char *path, char *out, size_t out_size) {
    const char *last = NULL;
    for (const char *p = path; *p; ++p) {
        if (path_is_separator(*p)) last = p;
    }
    if (!last) {
        if (out_size < 2) return 0;
        out[0] = '.';
        out[1] = '\0';
        return 1;
    }
    size_t length = (size_t)(last - path);
    /* Keep a root separator as the directory name. */
    if (length == 0) length = 1;
#ifdef _WIN32
    /* C:\file has C:\ as its parent. */
    if (length == 2 && path[1] == ':') length = 3;
#endif
    if (length >= out_size) return 0;
    memcpy(out, path, length);
    out[length] = '\0';
    return 1;
}

static int sync_parent_directory(const char *path) {
    char parent[PATH_LIMIT];
    if (!parent_directory(path, parent, sizeof(parent))) return 0;
#ifdef _WIN32
    /* Windows has no portable directory-fsync equivalent. The replacement
       below uses MOVEFILE_WRITE_THROUGH, which waits for the move to reach
       disk; the file itself has already been committed with _commit(). */
    (void)parent;
    return 1;
#else
    int flags = O_RDONLY;
#ifdef O_DIRECTORY
    flags |= O_DIRECTORY;
#endif
    const int directory = open(parent, flags);
    if (directory < 0) return 0;
    const int ok = fsync(directory) == 0;
    const int close_ok = close(directory) == 0;
    return ok && close_ok;
#endif
}

/* The old save remains intact unless the complete temporary file is ready.
   rename() replaces atomically on POSIX; MoveFileEx provides the equivalent
   replacement behavior on Windows without deleting the old file first. */
static int durable_replace(const char *temp, const char *destination) {
#ifdef _WIN32
    if (!MoveFileExA(temp, destination,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return 0;
#else
    if (rename(temp, destination) != 0) return 0;
#endif
    return sync_parent_directory(destination);
}

static int write_u32(FILE *file, uint32_t value) {
    const unsigned char bytes[4] = {(unsigned char)(value & 0xffu),
                                    (unsigned char)((value >> 8) & 0xffu),
                                    (unsigned char)((value >> 16) & 0xffu),
                                    (unsigned char)((value >> 24) & 0xffu)};
    return write_bytes(file, bytes, sizeof(bytes));
}

static int read_u32(FILE *file, uint32_t *value) {
    unsigned char bytes[4];
    if (!read_bytes(file, bytes, sizeof(bytes))) return 0;
    *value = (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
             ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
    return 1;
}

/* The v12 chunked RLE helpers (varints, chunk bounds and the full-map chunk
   reader/writer) were removed: MNR2 stores one 16x16 chunk column per region
   record through region_store.c. */

static int item_entity_record_is_valid(const ItemEntity *item) {
    if (!item->alive) return 0;
    if (item->count == 0 || item->count > 99) return 0;
    if (!isfinite(item->x) || !isfinite(item->y) || !isfinite(item->z) ||
        !isfinite(item->vx) || !isfinite(item->vy) || !isfinite(item->vz) ||
        !isfinite(item->age) || !isfinite(item->pickup_delay)) return 0;
    if (item->x < 0.0f || item->x > (float)WORLD_WIDTH || item->y < 0.0f ||
        item->y > (float)WORLD_HEIGHT || item->z < 0.0f ||
        item->z > (float)WORLD_DEPTH) return 0;
    if (item->age < 0.0f || item->age > ITEM_ENTITY_LIFETIME ||
        item->kind > RECIPE_TOOL) return 0;
    if (item->kind == RECIPE_MATERIAL) {
        /* Bounds only. This used to enumerate the items that existed when the
           block was written, which silently made every later item (arrows,
           buckets, armor, leather, bone) unsavable: one arrow on the ground
           refused the whole manifest. The material ids are append-only, so
           "inside ITEM_COUNT" is the invariant; a list here can only rot. */
        if (item->id >= ITEM_COUNT) return 0;
        return 1;
    }
    if (item->kind == RECIPE_TOOL) {
        /* A tool drop is one tool with honest wear: count is always 1 and
           zero use never litters the world (the pool refuses it too). */
        const uint8_t tool = TOOL_OUTPUT_KIND(item->id);
        const uint8_t tier = TOOL_OUTPUT_TIER(item->id);
        if (item->count != 1 || item->durability == 0) return 0;
        if (tool <= TOOL_NONE || tool >= TOOL_COUNT) return 0;
        if (tool == TOOL_SHEARS)
            return tier == TIER_SHEARS;
        return tier > PICKAXE_NONE && tier < PICKAXE_TIER_COUNT;
    }
    if (item->kind != RECIPE_BLOCK || item->id >= BLOCK_COUNT ||
        !game_block_is_placeable(item->id)) return 0;
    return 1;
}


/* ------------------------------------------------------------------------- */
/* MNR2 persistence                                                          */
/*                                                                           */
/* world.dat holds the global manifest (dimensions, seed, generator version,  */
/* player, inventory, tools, drops). Chunk columns live in r.<rx>.<rz>.mnr    */
/* region files via the region store. The legacy minenano-save.dat is never  */
/* read, written, or deleted by MNR2 code paths.                             */
/* ------------------------------------------------------------------------- */

#define WORLD_NAME_MNR2 "world.dat"
/* Version 2 grows the block catalog from 97 to 101 entries (birch and spruce
   timber/foliage), which shifts every field after the inventory block. A v1
   manifest is therefore refused outright rather than misparsed: the world it
   describes was generated by a build whose terrain this one cannot reproduce
   anyway (see MINENANO_WORLDGEN_VERSION).
    Version 3 appends ITEM_APPLE to the material vocabulary, which grows
    material_inventory by one byte and shifts everything after it. A v2
    manifest is refused for the same reason: the layout no longer matches.
    Version 4 appends ITEM_SEEDS, ITEM_WHEAT, ITEM_BREAD and ITEM_PORK
    (the farming/food chain). A v3 manifest is refused outright rather than
    misparsed, like every earlier layout change.
    Version 5 replaces the two per-id counter arrays (101 block bytes + 14
    material bytes) with the 36-slot InvSlot pool (108 bytes) and turns the
    hotbar tail from block ids into slot indices. A v4 manifest is refused
    outright: per-id totals cannot be mapped back onto stacks without
    inventing a layout.
    Version 6 moves tools into the pool (a RECIPE_TOOL stack per tool with
    per-slot durability) and deletes the equipped-tool fields and the tool-
    kind tail byte. A v5 manifest is refused outright like every earlier
    layout change: its 3-byte slots no longer match the pool record. */
#define MNR2_FORMAT_VERSION 6u

static int world_manifest_path(char *out, size_t out_size) {
    return join_path(out, out_size, game_save_dir(), WORLD_NAME_MNR2);
}

/* True when a legacy v12 file is present. MNR2 never opens it; this only
   drives the "old save kept" notice on the title screen. */
int game_legacy_save_exists(void) {
    char path[PATH_LIMIT];
    (void)resolve_save_dir();
    if (!join_path(path, sizeof(path), save_dir, WORLD_NAME)) return 0;
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}

/* Reads the fixed MNR2 header only (magic, version, dimensions, seed); the
   manifest layout itself is never touched here. */
static GameSaveProbe probe_manifest(const char *path, uint32_t *seed_out) {
    FILE *file = fopen(path, "rb");
    if (!file) return SAVE_PROBE_MISSING;
    char magic[8];
    uint32_t version = 0, dims[3] = {0, 0, 0}, seed = 0, hash = 0;
    const int ok = read_bytes(file, magic, sizeof(magic)) &&
                   read_u32(file, &version) && read_u32(file, &dims[0]) &&
                   read_u32(file, &dims[1]) && read_u32(file, &dims[2]) &&
                   read_u32(file, &seed) && read_u32(file, &hash);
    fclose(file);
    if (!ok) return SAVE_PROBE_CORRUPT;
    static const char expected[8] = {'M','N','R','2','W','O','R','L'};
    if (memcmp(magic, expected, sizeof(magic)) != 0 ||
        version != MNR2_FORMAT_VERSION)
        return SAVE_PROBE_CORRUPT;
    if (seed_out) *seed_out = seed;
    return SAVE_PROBE_VALID;
}

GameSaveProbe game_probe_save(void) {
    char path[PATH_LIMIT];
    if (!world_manifest_path(path, sizeof(path))) return SAVE_PROBE_IO_ERROR;
    return probe_manifest(path, NULL);
}

/* Flushes every resident dirty column through the incremental queue before
   the manifest is replaced. A transient section fault heals inside the
   world's bounded retries (ERROR events are not a stop); a definitive one
   parks its column as failed with the dirty flag kept, and the save fails
   without discarding anything. */
static int flush_dirty_columns(Game *game) {
    int guard = 0;
    while (world_dirty_count(game->world) > 0 && guard < 100000) {
        const WorldStepResult step = world_stream_step(game->world);
        if (step == WORLD_STEP_READY)
            break; /* only failed dirties can remain (progress is READY) */
        if (step == WORLD_STEP_ERROR && world_failed_count(game->world) > 0 &&
            world_window_progress(game->world) != WORLD_STEP_PENDING)
            break;
        ++guard;
    }
    return world_dirty_count(game->world) == 0;
}

int game_save(Game *game) {
    if (!game || !game->world) return 0;
    if (game->furnace_count > FURNACE_ENTITY_LIMIT) return 0;
    if (game->chest_count > CHEST_ENTITY_LIMIT) return 0;
    if (game->dispenser_count > DISPENSER_ENTITY_LIMIT) return 0;
    if (game->health > MAX_PLAYER_HEALTH || game->food > MAX_PLAYER_FOOD)
        return 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        if (game->items[i].alive &&
            !item_entity_record_is_valid(&game->items[i]))
            return 0;
    }
    /* Falling blocks settle before anything writes: the save names blocks
       and drops, never mid-air — and settling first means the flush below
       carries the landed blocks to the region files. */
    game_falling_settle(game);
    /* Vehicles park as items for the same reason: the pool never saves. */
    game_vehicles_park(game);
    if (!flush_dirty_columns(game)) return 0;
    /* Item manifest compaction: item_count is a high-water mark, so dead
       slots can sit below live ones after pickups or merges — and the loader
       rightly requires every entry below the count to be alive. Compacting
       the live entries first (relative order preserved, tail zeroed) keeps
       the fixed-size layout while making every save loadable; a pool with
       no dead slots writes byte-identical bytes. */
    ItemEntity manifest_items[ITEM_ENTITY_LIMIT];
    uint8_t manifest_item_count = 0;
    memset(manifest_items, 0, sizeof(manifest_items));
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i) {
        if (!game->items[i].alive) continue;
        manifest_items[manifest_item_count++] = game->items[i];
    }

    char path[PATH_LIMIT];
    if (!world_manifest_path(path, sizeof(path))) return 0;
    char temp[PATH_LIMIT + 8];
    if (snprintf(temp, sizeof(temp), "%s.tmp", path) >= (int)sizeof(temp))
        return 0;
    FILE *file = fopen(temp, "wb");
    if (!file) return 0;
    static const char mnr2_magic[8] = {'M', 'N', 'R', '2', 'W', 'O', 'R', 'L'};
    const int write_ok =
        write_bytes(file, mnr2_magic, sizeof(mnr2_magic)) &&
        write_u32(file, MNR2_FORMAT_VERSION) &&
        write_u32(file, (uint32_t)WORLD_WIDTH) &&
        write_u32(file, (uint32_t)WORLD_HEIGHT) &&
        write_u32(file, (uint32_t)WORLD_DEPTH) &&
        write_u32(file, game->seed) &&
        write_u32(file, game->state_revision) &&
        write_bytes(file, &game->x, sizeof(game->x)) &&
        write_bytes(file, &game->y, sizeof(game->y)) &&
        write_bytes(file, &game->z, sizeof(game->z)) &&
        write_bytes(file, &game->yaw, sizeof(game->yaw)) &&
        write_bytes(file, &game->pitch, sizeof(game->pitch)) &&
        write_bytes(file, &game->vertical_velocity,
                    sizeof(game->vertical_velocity)) &&
        write_bytes(file, &game->grounded, sizeof(game->grounded)) &&
        write_bytes(file, &game->selected_block,
                    sizeof(game->selected_block)) &&
        write_bytes(file, game->slots, sizeof(game->slots)) &&
        write_u32(file, game->changed_blocks) &&
        write_bytes(file, &game->day_phase, sizeof(game->day_phase)) &&
        write_bytes(file, &game->health, sizeof(game->health)) &&
        write_bytes(file, &game->food, sizeof(game->food)) &&
        write_bytes(file, &manifest_item_count, sizeof(manifest_item_count)) &&
        /* Fixed-size pools keep the manifest layout stable: the compacted
           live items first, then zeroes (see the compaction above). */
        write_bytes(file, manifest_items, sizeof(manifest_items)) &&
        write_bytes(file, &game->furnace_count, sizeof(game->furnace_count)) &&
        write_bytes(file, game->furnaces, sizeof(game->furnaces)) &&
        /* Appended after the furnace block; an older MNR2 manifest simply
           ends here and is read back as survival mode. */
        write_bytes(file, &game->game_mode, sizeof(game->game_mode)) &&
        /* The generator version is written before the appended tail. A loader
           that cannot reproduce this terrain must refuse the world (see
           game_load) instead of rendering shifted columns from stale records. */
        write_u32(file, (uint32_t)MINENANO_WORLDGEN_VERSION) &&
        /* Appended after the generator version: the nine assignable hotbar
           slots plus the focused slot. A manifest ending at the generator
           version predates assignable hotbars and loads the default list;
           old builds keep reading, ignoring this tail. */
        write_bytes(file, game->hotbar, sizeof(game->hotbar)) &&
        write_bytes(file, &game->hotbar_index, sizeof(game->hotbar_index)) &&
        /* Append-only tail: chest storage, the four worn armor pieces and the
           bed spawn. An MNR2 manifest that ends at the hotbar predates these
           and loads with none of them, exactly like every earlier appended
           tail; an older build reading this file ignores the trailing bytes. */
        write_bytes(file, &game->chest_count, sizeof(game->chest_count)) &&
        write_bytes(file, game->chests, sizeof(game->chests)) &&
        write_bytes(file, game->armor, sizeof(game->armor)) &&
        write_bytes(file, &game->has_bed_spawn, sizeof(game->has_bed_spawn)) &&
        write_bytes(file, &game->bed_x, sizeof(game->bed_x)) &&
        write_bytes(file, &game->bed_y, sizeof(game->bed_y)) &&
        write_bytes(file, &game->bed_z, sizeof(game->bed_z)) &&
        /* Appended last: remaining hits per worn armor piece. A manifest
           ending at the bed predates armor wear and loads every worn piece
           at full below; older builds ignore these trailing bytes. */
        write_bytes(file, game->armor_durability,
                    sizeof(game->armor_durability)) &&
        /* Appended after the armor wear: dispenser records beside the
           blocks. A manifest ending at the wear predates dispensers and
           loads with none; older builds ignore the tail. */
        write_bytes(file, &game->dispenser_count,
                    sizeof(game->dispenser_count)) &&
        write_bytes(file, game->dispensers, sizeof(game->dispensers)) &&
        /* Appended after dispenser storage: the dimension (0 overworld,
           -1 Nether) and the overworld portal cell for the way back. A
           manifest ending at the dispensers predates dimensions and loads
           as overworld; older builds ignore the tail. */
        write_bytes(file, &game->dimension, sizeof(game->dimension)) &&
        write_bytes(file, &game->return_x, sizeof(game->return_x)) &&
        write_bytes(file, &game->return_y, sizeof(game->return_y)) &&
        write_bytes(file, &game->return_z, sizeof(game->return_z)) &&
        /* Appended last: the linked portal network beside the return cell.
           A manifest ending at the return cell predates links and travels
           legacy (mapped point plus fresh ring); older builds ignore the
           trailing bytes. */
        write_bytes(file, &game->portal_link_count,
                    sizeof(game->portal_link_count)) &&
        write_bytes(file, game->portal_links,
                    sizeof(game->portal_links));
    if (write_ok) {
        (void)sync_file(file);
        fclose(file);
    } else {
        fclose(file);
        (void)remove(temp);
        return 0;
    }
    if (!durable_replace(temp, path)) {
        (void)remove(temp);
        return 0;
    }
    game->saved_changed_blocks = game->changed_blocks;
    game->saved_state_revision = game->state_revision;
    return 1;
}

SaveProgress game_save_progress(const Game *game) {
    if (!game || !game->world) return SAVE_ERROR;
    if (world_dirty_count(game->world) > 0) return SAVE_PENDING;
    return SAVE_COMPLETE;
}

/* One chest slot must name a real kind+id at a legal count, exactly like a
   pool slot. A tool's packed id is not deep-checked here (the pool loader is
   the strict one); an impossible stack is simply cleared rather than refusing
   the world over a chest. */
static int chest_slot_is_valid(const InvSlot *slot) {
    if (slot->count == 0) return 1;
    if (slot->kind == RECIPE_BLOCK)
        return slot->id < BLOCK_COUNT && slot->count <= INV_BLOCK_STACK;
    if (slot->kind == RECIPE_MATERIAL)
        return slot->id < ITEM_COUNT && slot->count <= MATERIAL_STACK_LIMIT;
    if (slot->kind == RECIPE_TOOL) return slot->count == 1;
    return 0;
}

/* Reads the appended manifest tail (game mode, generator version, hotbar)
   and applies the hotbar to `game`. Returns 0 when the manifest names
   a generator this build cannot reproduce; a manifest that ends early keeps
   every default (older builds simply end the file earlier). */
static int read_manifest_tail(FILE *file, uint8_t *game_mode, Game *game) {
    /* Game mode was appended after the furnace block: an older MNR2 manifest
       ends at the furnaces and is read back as survival mode. */
    *game_mode = GAME_MODE_SURVIVAL;
    if (read_bytes(file, game_mode, sizeof(*game_mode))) {
        if (*game_mode >= GAME_MODE_COUNT) *game_mode = GAME_MODE_SURVIVAL;
    } else {
        *game_mode = GAME_MODE_SURVIVAL;
    }
    /* A manifest that names a generator this build cannot reproduce is refused
       outright: its region records belong to foreign terrain. Older manifests
       end at game_mode and stay loadable. */
    uint32_t gen_version = MINENANO_WORLDGEN_VERSION;
    if (read_u32(file, &gen_version) &&
        gen_version != MINENANO_WORLDGEN_VERSION)
        return 0;
    /* Appended after the generator version: the nine hotbar slot bindings
       plus the focused slot. A manifest that ends at the generator version
       predates assignable hotbars, so the default list applies. Stored
       bindings are slot indices into the pool; anything outside it sanitizes
       to unbound rather than refusing the world (the apply step below
       re-checks them against the loaded stacks). */
    uint8_t saved_hotbar[9];
    uint8_t saved_focus = 0;
    int hotbar_ok = 1;
    if (read_bytes(file, saved_hotbar, sizeof(saved_hotbar)) &&
        read_bytes(file, &saved_focus, sizeof(saved_focus))) {
        for (int i = 0; i < 9; ++i)
            if (saved_hotbar[i] >= INV_SLOT_LIMIT) saved_hotbar[i] = HOTBAR_EMPTY;
        if (saved_focus >= 9) saved_focus = 0;
    } else {
        hotbar_ok = 0;
    }
    if (hotbar_ok) {
        memcpy(game->hotbar, saved_hotbar, sizeof(game->hotbar));
        game->hotbar_index = saved_focus;
    } else {
        game_hotbar_reset_default(game);
    }
    /* Chest storage, worn armor and the bed spawn were appended after the
       hotbar. A manifest that ends here predates them, so the defaults (no
       chests, no armor, no bed) stand. A chest at an out-of-range position is
       dropped rather than refusing the whole world; an impossible stack inside
       a chest is cleared, not honoured. */
    uint8_t chest_count = 0;
    ChestEntity chests[CHEST_ENTITY_LIMIT];
    uint8_t armor[4];
    uint8_t has_bed = 0;
    int16_t bed_x = 0, bed_y = 0, bed_z = 0;
    memset(chests, 0, sizeof(chests));
    memset(armor, 0, sizeof(armor));
    if (read_bytes(file, &chest_count, sizeof(chest_count)) &&
        chest_count <= CHEST_ENTITY_LIMIT &&
        read_bytes(file, chests, sizeof(chests)) &&
        read_bytes(file, armor, sizeof(armor)) &&
        read_bytes(file, &has_bed, sizeof(has_bed)) &&
        read_bytes(file, &bed_x, sizeof(bed_x)) &&
        read_bytes(file, &bed_y, sizeof(bed_y)) &&
        read_bytes(file, &bed_z, sizeof(bed_z))) {
        for (uint8_t i = 0; i < chest_count; ++i) {
            ChestEntity *c = &chests[i];
            if (c->x < 0 || c->x >= WORLD_WIDTH || c->y < 0 ||
                c->y >= WORLD_HEIGHT || c->z < 0 || c->z >= WORLD_DEPTH) {
                chest_count = 0;
                memset(chests, 0, sizeof(chests));
                break;
            }
            for (int s = 0; s < CHEST_SLOT_COUNT; ++s) {
                InvSlot *slot = &c->slots[s];
                if (slot->count == 0 || !chest_slot_is_valid(slot))
                    memset(slot, 0, sizeof(*slot));
            }
        }
        memcpy(game->chests, chests, sizeof(game->chests));
        game->chest_count = chest_count;
        for (int i = 0; i < 4; ++i)
            game->armor[i] =
                (armor[i] >= ITEM_LEATHER_HELMET && armor[i] <= ITEM_DIAMOND_BOOTS)
                    ? armor[i]
                    : 0;
        /* Armor wear is its own tail read: a manifest ending at the bed
           predates it and every worn piece loads at full. A piece whose
           stored wear exceeds its max is clamped, never honoured. */
        {
            uint16_t worn[4];
            memset(worn, 0, sizeof(worn));
            if (read_bytes(file, worn, sizeof(worn))) {
                for (int i = 0; i < 4; ++i) {
                    const uint16_t max = armor_max_durability(game->armor[i]);
                    if (game->armor[i] == 0 || max == 0)
                        game->armor_durability[i] = 0;
                    else if (worn[i] == 0 || worn[i] > max)
                        game->armor_durability[i] = max;
                    else
                        game->armor_durability[i] = worn[i];
                }
            } else {
                for (int i = 0; i < 4; ++i)
                    game->armor_durability[i] =
                        armor_max_durability(game->armor[i]);
            }
        }
        /* Dispenser storage is its own tail read after the wear: absent in
           older manifests (which simply load with none), validated like
           chest storage when present. */
        {
            uint8_t dispenser_count = 0;
            DispenserEntity dispensers[DISPENSER_ENTITY_LIMIT];
            memset(dispensers, 0, sizeof(dispensers));
            if (read_bytes(file, &dispenser_count, sizeof(dispenser_count)) &&
                dispenser_count <= DISPENSER_ENTITY_LIMIT &&
                read_bytes(file, dispensers, sizeof(dispensers))) {
                int keep = 1;
                for (uint8_t i = 0; keep && i < dispenser_count; ++i) {
                    DispenserEntity *d = &dispensers[i];
                    if (d->x < 0 || d->x >= WORLD_WIDTH || d->y < 0 ||
                        d->y >= WORLD_HEIGHT || d->z < 0 ||
                        d->z >= WORLD_DEPTH) {
                        keep = 0;
                        break;
                    }
                    for (int s = 0; s < DISPENSER_SLOT_COUNT; ++s) {
                        InvSlot *slot = &d->slots[s];
                        if (slot->count == 0 || !chest_slot_is_valid(slot))
                            memset(slot, 0, sizeof(*slot));
                    }
                }
                if (keep) {
                    memcpy(game->dispensers, dispensers,
                           sizeof(game->dispensers));
                    game->dispenser_count = dispenser_count;
                }
            }
        }
        if (has_bed && bed_x >= 0 && bed_x < WORLD_WIDTH && bed_y >= 0 &&
            bed_y < WORLD_HEIGHT && bed_z >= 0 && bed_z < WORLD_DEPTH) {
            game->has_bed_spawn = 1;
            game->bed_x = bed_x;
            game->bed_y = bed_y;
            game->bed_z = bed_z;
        } else {
            game->has_bed_spawn = 0;
            game->bed_x = game->bed_y = game->bed_z = 0;
        }
        /* Dimension tail: absent in older manifests (overworld, no return).
           A present-but-impossible value is corruption: refuse the world
           rather than stranding the player in the wrong dimension. */
        {
            int8_t dimension = 0;
            int16_t rx = 0, ry = 0, rz = 0;
            const int have_tail =
                read_bytes(file, &dimension, sizeof(dimension)) &&
                read_bytes(file, &rx, sizeof(rx)) &&
                read_bytes(file, &ry, sizeof(ry)) &&
                read_bytes(file, &rz, sizeof(rz));
            if (!have_tail) {
                game->dimension = 0;
                game->return_x = game->return_y = game->return_z = 0;
            } else if (dimension != 0 && dimension != -1) {
                return 0;
            } else {
                game->dimension = dimension;
                game->return_x = rx;
                game->return_y = ry;
                game->return_z = rz;
            }
        }
        /* Portal-link tail: absent in older manifests (legacy travel). A
           link outside the world is corruption: drop the whole network
           rather than crossing into a wall, like dispenser storage does. */
        {
            uint8_t link_count = 0;
            PortalLink links[PORTAL_LINK_LIMIT];
            memset(links, 0, sizeof(links));
            game->portal_link_count = 0;
            memset(game->portal_links, 0, sizeof(game->portal_links));
            if (read_bytes(file, &link_count, sizeof(link_count)) &&
                link_count <= PORTAL_LINK_LIMIT &&
                read_bytes(file, links, sizeof(links))) {
                int keep = 1;
                for (uint8_t i = 0; keep && i < link_count; ++i) {
                    const PortalLink *link = &links[i];
                    if (link->ox < 0 || link->ox >= WORLD_WIDTH ||
                        link->oy < 0 || link->oy >= WORLD_HEIGHT ||
                        link->oz < 0 || link->oz >= WORLD_DEPTH ||
                        link->nx < 0 || link->nx >= WORLD_WIDTH ||
                        link->ny < 0 || link->ny >= WORLD_HEIGHT ||
                        link->nz < 0 || link->nz >= WORLD_DEPTH)
                        keep = 0;
                }
                if (keep) {
                    memcpy(game->portal_links, links,
                           sizeof(game->portal_links));
                    game->portal_link_count = link_count;
                }
            }
        }
    }
    return 1;
}

/* Re-keys streaming to the loaded world and resets the transient gameplay
   state. Physics stays frozen until the requested window is resident. */
static void game_resume_loaded_world(Game *game, uint32_t seed, float x,
                                     float z, uint8_t game_mode) {
    /* Region records are keyed by this seed from here on: columns stamped
       by a previous world read back as missing and regenerate. A Nether
       save resumes under the Nether identity (same xored seed the crossing
       used), never the overworld one. */
    if (game->dimension == -1) {
        const uint32_t nether = seed ^ NETHER_SEED_XOR;
        game_note_region_key(nether, MINENANO_NETHER_VERSION);
    } else {
        game_note_region_key(seed, MINENANO_WORLDGEN_VERSION);
    }
    /* Mobs never persist: a load starts with a clean pool seeded by the world,
       exactly like a new world. */
    mobs_init(&game->mobs, seed);
    game->mobs.nether = game->dimension == -1 ? 1 : 0;
    game->step_pip = 0;
    game->walk_phase = 0.0f;
    game->held_swing = 0.0f;
    /* A Nether save resumes under the Nether identity (retarget, not just
       re-seed: version and section callback change too). */
    if (game->dimension == -1) {
        world_retarget(game->world, seed ^ NETHER_SEED_XOR,
                       MINENANO_NETHER_VERSION, worldgen_nether_callback,
                       NULL, worldgen_biome_at);
    } else {
        world_set_seed(game->world, seed);
    }
    world_request_window(game->world, (int)x >> 4, (int)z >> 4);
    game->mining_progress = 0.0f;
    game->mining_x = game->mining_y = game->mining_z = -1;
    game->mining_block = BLOCK_AIR;
    /* Fired arrows are transient: a load starts with a clear sky. */
    memset(game->arrows, 0, sizeof(game->arrows));
    /* Vehicles never load either (they parked as items on save). */
    memset(game->vehicles, 0, sizeof(game->vehicles));
    game->riding = 0;
    /* Falling blocks never load mid-air either, but unlike arrows they must
       not vanish: game_save settles every live one into the world (or a
       drop) before writing, so by load time there is nothing to restore —
       and nothing stale to keep. */
    memset(game->falling, 0, sizeof(game->falling));
    game->paused = 0;
    game->inventory_open = 0;
    /* The pane cursors are screen state: a load starts with no mark (an index
       into a pool the save just rewrote would name the wrong stack) and the
       pool cursor on the first stocked slot. */
    game->inv_cursor = 0;
    game->inv_source = INV_SOURCE_NONE;
    game->catalog_index = 0;
    game->furnace_open = 0;
    game->chest_open = 0;
    game->chest_open_second = 0;
    game->crafting_open = 0;
    game->exit_requested = 0;
    game->menu_confirm = 0;
    game->autosave_timer = 90.0f; /* AUTOSAVE_SECONDS lives in game.c. */
    game->game_mode = game_mode;
    /* Freeze physics until the requested window is resident; game_load_progress
       clears this once the stream finishes. */
    game->world_ready = 0;
    game->moving = 0;
    /* Pose recovery needs the window resident: defer ALL of it to
       game_load_progress. world_set_seed above discarded every resident
       column, so recovering here would read bedrock everywhere, declare the
       embedded pose unsafe, and teleport the player to the world-centre
       fallback — losing the saved position on every load. With physics frozen
       there is also no fall to prevent in the meantime. */
    game->needs_pose_recovery = 1;
    /* Re-key the distant LOD to the loaded seed. The world cache was re-keyed
       above; leaving the LOD cache on the previous seed would keep rendering
       the old world's horizon around the newly loaded terrain. */
    if (game->lod) lod_set_seed(game->lod, seed);
    /* LOD2 is visual-only and never saved: rebuild it from the loaded seed
       like LOD1 so the horizon matches the newly loaded terrain. */
    if (game->lod2) lod2_set_seed(game->lod2, seed);
}

int game_load(Game *game) {
    if (!game || !game->world) return 0;
    char path[PATH_LIMIT];
    if (!world_manifest_path(path, sizeof(path))) return 0;
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    char magic[8];
    uint32_t version = 0, width = 0, height = 0, depth = 0, seed = 0, hash = 0;
    float x = 0, y = 0, z = 0, yaw = 0, pitch = 0;
    float vertical_velocity = 0, day_phase = 0.25f;
    uint8_t grounded = 1, selected = BLOCK_DIRT;
    InvSlot slots[INV_SLOT_LIMIT];
    uint8_t furnace_count = 0;
    FurnaceEntity furnaces[FURNACE_ENTITY_LIMIT];
    uint32_t changed_blocks = 0;
    uint8_t health = MAX_PLAYER_HEALTH, food = MAX_PLAYER_FOOD;
    ItemEntity items[ITEM_ENTITY_LIMIT];
    uint8_t item_count = 0;
    memset(slots, 0, sizeof(slots));
    memset(items, 0, sizeof(items));
    /* A manifest from an older catalog or slot layout puts different bytes in
       the inventory block, so parsing it as a v6 record would read the wrong
       fields. Refuse it at the header, before anything after it is read. */
    if (!read_bytes(file, magic, sizeof(magic)) || !read_u32(file, &version) ||
        version != MNR2_FORMAT_VERSION) {
        fclose(file);
        return 0;
    }
    const int ok =
        read_u32(file, &width) &&
        read_u32(file, &height) && read_u32(file, &depth) &&
        read_u32(file, &seed) && read_u32(file, &hash) &&
        read_bytes(file, &x, sizeof(x)) && read_bytes(file, &y, sizeof(y)) &&
        read_bytes(file, &z, sizeof(z)) && read_bytes(file, &yaw, sizeof(yaw)) &&
        read_bytes(file, &pitch, sizeof(pitch)) &&
        read_bytes(file, &vertical_velocity, sizeof(vertical_velocity)) &&
        read_bytes(file, &grounded, sizeof(grounded)) &&
        read_bytes(file, &selected, sizeof(selected)) &&
        read_bytes(file, slots, sizeof(slots)) &&
        read_u32(file, &changed_blocks) &&
        read_bytes(file, &day_phase, sizeof(day_phase)) &&
        read_bytes(file, &health, sizeof(health)) &&
        read_bytes(file, &food, sizeof(food)) &&
        read_bytes(file, &item_count, sizeof(item_count)) &&
        read_bytes(file, items, sizeof(items)) &&
        read_bytes(file, &furnace_count, sizeof(furnace_count)) &&
        furnace_count <= FURNACE_ENTITY_LIMIT &&
        read_bytes(file, furnaces, sizeof(furnaces)) &&
        width == (uint32_t)WORLD_WIDTH && height == (uint32_t)WORLD_HEIGHT &&
        depth == (uint32_t)WORLD_DEPTH &&
        version == MNR2_FORMAT_VERSION &&
        memcmp(magic, (const char[]){'M', 'N', 'R', '2', 'W', 'O', 'R', 'L'},
               8) == 0 &&
        isfinite(x) && isfinite(y) && isfinite(z) && isfinite(yaw) &&
        isfinite(pitch) && isfinite(vertical_velocity) &&
        isfinite(day_phase) && day_phase >= 0.0f && day_phase < 1.0f &&
        grounded <= 1 && x >= 1.0f && x < (float)WORLD_WIDTH - 1.0f &&
        z >= 1.0f && z < (float)WORLD_DEPTH - 1.0f && y >= 1.0f &&
        y < (float)WORLD_HEIGHT &&
        health <= MAX_PLAYER_HEALTH &&
        food <= MAX_PLAYER_FOOD &&
        furnace_count <= FURNACE_ENTITY_LIMIT;
    uint8_t game_mode = GAME_MODE_SURVIVAL;
    if (ok) {
        if (!read_manifest_tail(file, &game_mode, game)) {
            fclose(file);
            return 0;
        }
        /* Every live slot names a real kind+id; an empty slot normalizes to
           zero. A manifest that misnames a stack is refused outright, like
           every earlier layout change, instead of loading phantom items. A
           tool slot normalizes its wear: zero use means broken (emptied),
           over-max clamps to full — the kind+id is what must never lie. */
        int slots_ok = 1;
        for (int i = 0; i < INV_SLOT_LIMIT && slots_ok; ++i) {
            if (slots[i].count == 0) {
                memset(&slots[i], 0, sizeof(slots[i]));
                continue;
            }
            if (slots[i].kind == RECIPE_BLOCK) {
                if (slots[i].id >= BLOCK_COUNT ||
                    slots[i].count > INV_BLOCK_STACK)
                    slots_ok = 0;
                slots[i].durability = 0;
            } else if (slots[i].kind == RECIPE_MATERIAL) {
                if (slots[i].id >= ITEM_COUNT ||
                    slots[i].count > MATERIAL_STACK_LIMIT)
                    slots_ok = 0;
                slots[i].durability = 0;
            } else if (slots[i].kind == RECIPE_TOOL) {
                const uint8_t tool = TOOL_OUTPUT_KIND(slots[i].id);
                const uint8_t tier = TOOL_OUTPUT_TIER(slots[i].id);
                const int packing_ok =
                    tool > TOOL_NONE && tool < TOOL_COUNT &&
                    (tool == TOOL_SHEARS
                         ? tier == TIER_SHEARS
                         : (tier > PICKAXE_NONE &&
                            tier < PICKAXE_TIER_COUNT));
                const int max_wear = tool_durability_for(tool, tier);
                if (!packing_ok || max_wear <= 0 || slots[i].count != 1)
                    slots_ok = 0;
                else if (slots[i].durability == 0)
                    memset(&slots[i], 0, sizeof(slots[i]));
                else if (slots[i].durability > (unsigned)max_wear)
                    slots[i].durability = (uint16_t)max_wear;
            } else {
                slots_ok = 0;
            }
        }
        if (!slots_ok) {
            fclose(file);
            return 0;
        }
        for (uint8_t i = 0; i < furnace_count; ++i) {
            FurnaceEntity *f = &furnaces[i];
            if (f->x < 0 || f->x >= WORLD_WIDTH || f->y < 0 ||
                f->y >= WORLD_HEIGHT || f->z < 0 || f->z >= WORLD_DEPTH) {
                fclose(file);
                return 0;
            }
            /* Furnace slots were never range-checked on load: a corrupt
               manifest could park an impossible id there and the old code
               indexed the inventory arrays with it. Sanitize to empty.
               Material inputs ride the high bit (FURNACE_INPUT_MATERIAL
               packing in game.c); blocks pass through. */
            {
                const int is_material =
                    (f->input_id & 0x80u) != 0;
                const uint8_t in_id =
                    (uint8_t)(f->input_id & (uint8_t)~0x80u);
                const int input_ok =
                    (!is_material &&
                     (in_id == BLOCK_IRON_ORE || in_id == BLOCK_GOLD_ORE ||
                      in_id == BLOCK_SAND || in_id == BLOCK_COBBLESTONE ||
                      in_id == BLOCK_CACTUS || in_id == BLOCK_WOOD)) ||
                    (is_material &&
                     (in_id == ITEM_PORK || in_id == ITEM_CLAY_BALL));
                if (f->input_count == 0 || !input_ok ||
                    f->input_count > 64u) {
                    f->input_id = 0;
                    f->input_count = 0;
                }
            }
            if (f->fuel_count == 0 ||
                ((f->fuel_id != ITEM_COAL && f->fuel_id != ITEM_CHARCOAL &&
                  f->fuel_id != ITEM_STICK && f->fuel_id != BLOCK_PLANKS &&
                  f->fuel_id != BLOCK_WOOD)) ||
                f->fuel_count > 64u) {
                f->fuel_id = 0;
                f->fuel_count = 0;
            }
            if (f->output_count == 0 ||
                (f->output_id != ITEM_IRON_INGOT &&
                 f->output_id != ITEM_GOLD_INGOT &&
                 f->output_id != BLOCK_GLASS &&
                 f->output_id != BLOCK_STONE &&
                 f->output_id != ITEM_COOKED_PORK &&
                 f->output_id != ITEM_BRICK &&
                 f->output_id != ITEM_CHARCOAL &&
                 f->output_id != ITEM_CACTUS_GREEN)) {
                f->output_id = 0;
                f->output_count = 0;
            }
        }
        for (uint8_t i = 0; i < item_count; ++i) {
            if (!items[i].alive || !item_entity_record_is_valid(&items[i])) {
                fclose(file);
                return 0;
            }
        }
    }
    fclose(file);
    if (!ok) return 0;

    game->seed = seed;
    game->x = x; game->y = y; game->z = z;
    game->yaw = yaw; game->pitch = pitch;
    game->vertical_velocity = vertical_velocity;
    game->day_phase = day_phase;
    game->grounded = grounded;
    game->selected_block = selected < BLOCK_COUNT ? selected : BLOCK_DIRT;
    memcpy(game->slots, slots, sizeof(game->slots));
    /* Hotbar entries that point outside the pool, at an empty slot or at a
       food stack display as empty wells; sanitize them to unbound so the
       renderer and the cycler never chase a dangling binding. Blocks and
       tools both ride shortcuts now — each slot keeps its usability. */
    for (int i = 0; i < 9; ++i) {
        const uint8_t bound = game->hotbar[i];
        const InvSlot *slot =
            bound < INV_SLOT_LIMIT ? &game->slots[bound] : NULL;
        /* Blocks and tools ride shortcuts; the usable materials (bow, buckets)
           do too, since the hand can hold and use them. Anything else — food,
           a stray id — sanitizes to an empty well. */
        /* One predicate, exported by the game: a shortcut is live for blocks,
           tools and the materials the hand can actually use. This list was a
           private copy and silently lost every hand item added after buckets. */
        const int holdable =
            slot && slot->count > 0 &&
            (slot->kind == RECIPE_BLOCK || slot->kind == RECIPE_TOOL ||
             (slot->kind == RECIPE_MATERIAL &&
              game_item_is_hand_item(slot->id)));
        if (!holdable) game->hotbar[i] = HOTBAR_EMPTY;
    }
    game->changed_blocks = changed_blocks;
    game->saved_changed_blocks = changed_blocks;
    game->health = health;
    game->food = food;
    memcpy(game->furnaces, furnaces, sizeof(furnaces));
    game->furnace_count = furnace_count;
    memset(game->items, 0, sizeof(game->items));
    memcpy(game->items, items, sizeof(items));
    game->item_count = 0;
    for (int i = 0; i < ITEM_ENTITY_LIMIT; ++i)
        if (game->items[i].alive) game->item_count = (uint8_t)(i + 1);

    game_resume_loaded_world(game, seed, x, z, game_mode);
    /* The hand is derived, never stored: rebuild it from the loaded hotbar
       now that the mode (creative keeps virtual selections) is settled. */
    game_sync_hand(game);
    /* A load is not a first minute: the hint tour is armed only by a new
       world, and a stale knockback must not outlive the session. */
    game->hint_index = HINT_COUNT;
    game->knockback_x = 0.0f;
    game->knockback_z = 0.0f;
    return 1;
}
const char *game_save_dir(void) {
    (void)resolve_save_dir();
    return world_slot >= 0 ? world_dir : save_dir;
}

const char *game_save_root(void) {
    (void)resolve_save_dir();
    return save_dir;
}

/* SLOTS_MARKER */

/* ------------------------------------------------------------------------- */
/* Region storage hooks for the world layer                                  */
/* ------------------------------------------------------------------------- */

/* One open region store at a time; world.c only ever touches a 5x5 window,
   so reopen-on-region-change during a stream step stays cheap. Session I/O
   totals for the SD scheduler phase (docs/SD_IO_SCHEDULER) live here too:
   handles are short-lived (one cached at a time), so every switch, close and
   poll drains the open handle into `io`; nothing is lost. Grouping all of the
   single-open-handle state in one struct keeps the session mutable state in
   one named place (and one instance, which is all a single-threaded handheld
   has). `version` starts at the current generator so a read before the first
   explicit key is not mis-stamped. */
typedef struct {
    RegionStore *store;
    int rx, rz;
    RegionIoStats io;
    uint32_t seed;
    uint32_t version;
} SaveSession;

static SaveSession g_session = {
    .store = NULL,
    .rx = -1,
    .rz = -1,
    .seed = 0,
    .version = MINENANO_WORLDGEN_VERSION,
};

#ifdef _WIN32
/* windows.h already included above. */
static uint64_t save_now_ns(void) {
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
static uint64_t save_now_ns(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0;
    return (uint64_t)value.tv_sec * 1000000000ull +
           (uint64_t)value.tv_nsec;
}
#endif

static void io_note_save(int kind, uint64_t ns) {
    if (kind == 0) {
        g_session.io.read_ns += ns;
        ++g_session.io.reads;
    } else if (kind == 1) {
        g_session.io.write_ns += ns;
        ++g_session.io.writes;
    } else {
        g_session.io.open_ns += ns;
        ++g_session.io.opens;
    }
    if (ns > g_session.io.max_stall_ns) {
        g_session.io.max_stall_ns = ns;
        g_session.io.max_stall_kind = kind;
    }
}

void game_note_region_key(uint32_t seed, uint32_t version) {
    /* A re-key means a different world takes over this session (new world /
       load). Any column write of the previous world still in flight must be
       dropped, or the next begin on the same open handle refuses and wedges
       the new world's first flush. The orphaned bytes are never indexed. */
    if (g_session.store) region_store_abandon_write_column(g_session.store);
    g_session.seed = seed;
    g_session.version = version;
}

static RegionStatus store_for(int rx, int rz, RegionStore **out) {
    if (g_session.store && g_session.rx == rx && g_session.rz == rz) {
        *out = g_session.store;
        region_store_set_identity(g_session.store, g_session.seed,
                                  g_session.version);
        return REGION_OK;
    }
    if (g_session.store) {
        region_store_drain_io_stats(g_session.store, &g_session.io);
        region_store_close(g_session.store);
    }
    g_session.store = NULL;
    g_session.rx = -1;
    g_session.rz = -1;
    const uint64_t t0 = save_now_ns();
    const RegionStatus status = region_store_open(game_save_dir(), rx, rz, out);
    io_note_save(3, save_now_ns() - t0);
    if (status == REGION_OK) {
        g_session.store = *out;
        g_session.rx = rx;
        g_session.rz = rz;
        region_store_set_identity(g_session.store, g_session.seed,
                                  g_session.version);
    }
    return status;
}

static void close_store(void) {
    if (g_session.store) {
        region_store_drain_io_stats(g_session.store, &g_session.io);
        region_store_close(g_session.store);
        g_session.store = NULL;
        g_session.rx = -1;
        g_session.rz = -1;
    }
}

const char *game_io_op_name(int kind) {
    switch (kind) {
    case 0: return "READ";
    case 1: return "WRITE";
    case 2: return "FSYNC";
    case 3: return "OPEN";
    default: return "IO";
    }
}

/* Session I/O totals (see region_store.h). Drains the open handle first so
   a poll sees every operation so far. Queue depths come from the world. */
void game_io_stats(Game *game, GameIoStats *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (g_session.store) region_store_drain_io_stats(g_session.store, &g_session.io);
    out->read_ns = g_session.io.read_ns;
    out->write_ns = g_session.io.write_ns;
    out->fsync_ns = g_session.io.fsync_ns;
    out->open_ns = g_session.io.open_ns;
    out->reads = g_session.io.reads;
    out->writes = g_session.io.writes;
    out->fsyncs = g_session.io.fsyncs;
    out->opens = g_session.io.opens;
    out->max_stall_ns = g_session.io.max_stall_ns;
    out->max_stall_kind = g_session.io.max_stall_kind;
    if (game && game->world) {
        out->queue_read = world_load_pending(game->world);
        out->queue_write = world_dirty_count(game->world);
    }
}

/* 0 ok / 2 missing (generate) / 1 error, per the world.h contract. */
static int storage_read(void *ctx, int rx, int rz, int lx, int lz, int sy,
                        uint8_t *blocks, uint8_t *meta) {
    (void)ctx;
    const uint64_t t0 = save_now_ns();
    RegionStore *store = NULL;
    const RegionStatus open_status = store_for(rx, rz, &store);
    if (open_status == REGION_IO_ERROR || open_status == REGION_CORRUPT)
        return 1;
    if (open_status != REGION_OK) return 1;
    const RegionStatus status =
        region_store_read_section(store, lx, lz, sy, blocks, meta);
    io_note_save(0, save_now_ns() - t0);
    if (status == REGION_OK) return 0;
    if (status == REGION_MISSING) return 2;
    return 1;
}

static int storage_write(void *ctx, int rx, int rz, int lx, int lz, int sy,
                         const uint8_t *blocks, const uint8_t *meta) {
    (void)ctx;
    const uint64_t t0 = save_now_ns();
    RegionStore *store = NULL;
    if (store_for(rx, rz, &store) != REGION_OK) return 1;
    RegionStatus status = REGION_OK;
    if (sy == 0) status = region_store_begin_write_column(store, lx, lz);
    if (status == REGION_OK)
        status = region_store_write_section(store, sy, blocks, meta);
    if (status == REGION_OK && sy == REGION_SECTIONS_PER_COLUMN - 1) {
        if (region_store_write_furnaces(store, NULL, 0) != REGION_OK)
            status = REGION_IO_ERROR;
        else if (region_store_commit_write_column(store) != REGION_OK)
            status = REGION_IO_ERROR;
    }
    io_note_save(1, save_now_ns() - t0);
    return status == REGION_OK ? 0 : 1;
}

int game_attach_storage(Game *game) {
    if (!game || !game->world) return 0;
    world_attach_storage(game->world, storage_read, storage_write, NULL);
    return 1;
}

void game_close_storage(void) { close_store(); }

int game_save_settings(const Game *game) {
    char world_path[PATH_LIMIT], settings_path[PATH_LIMIT];
    if (!resolve_paths(world_path, sizeof(world_path), settings_path,
                       sizeof(settings_path))) return 0;
    char temp[PATH_LIMIT + 8];
    const int temp_length = snprintf(temp, sizeof(temp), "%s.tmp", settings_path);
    if (temp_length < 0 || (size_t)temp_length >= sizeof(temp)) return 0;
    const uint8_t payload[9] = {
        game->settings.invert_pitch, game->settings.invert_x,
        game->settings.sensitivity, game->settings.render_size,
        game->settings.fps_limit, game->settings.render_dist,
        game->settings.lighting ? 1 : 0,
        game->settings.sound ? 1 : 0,
        game->settings.difficulty};
    FILE *file = fopen(temp, "wb");
    if (!file) return 0;
    const char magic[8] = {'M','N','C','F','G','S','E','T'};
    const uint32_t hash = checksum(payload, sizeof(payload));
    const int ok = write_bytes(file, magic, sizeof(magic)) &&
        write_u32(file, 7) && write_bytes(file, payload, sizeof(payload)) &&
        write_u32(file, hash) && sync_file(file);
    if (fclose(file) != 0 || !ok) {
        (void)remove(temp);
        return 0;
    }
    if (!durable_replace(temp, settings_path)) {
        (void)remove(temp);
        return 0;
    }
    return 1;
}

int game_load_settings(Game *game) {
    if (!game) return 0;
    /* Defaults first: lighting ships on, the device can turn it off from
       either settings menu. A missing or unreadable settings file therefore
       leaves the game fully lit rather than dark by accident. Sound ships
       on since the driver mixes and configures the device; a file that
       stored the bit keeps the player's choice. */
    game->settings.lighting = 1;
    game->settings.sound = 1;
    game->settings.difficulty = DIFFICULTY_NORMAL;
    game->settings.render_dist = RENDER_DIST_NORMAL;
    char world_path[PATH_LIMIT], settings_path[PATH_LIMIT];
    if (!resolve_paths(world_path, sizeof(world_path), settings_path,
                       sizeof(settings_path))) {
        game_apply_lighting(game);
        return 0;
    }
    FILE *file = fopen(settings_path, "rb");
    if (!file) {
        game_apply_lighting(game);
        return 0;
    }
    char magic[8];
    uint32_t version = 0, hash = 0;
    uint8_t payload[9];
    memset(payload, 0, sizeof(payload));
    if (!read_bytes(file, magic, sizeof(magic)) ||
        !read_u32(file, &version)) {
        fclose(file);
        game_apply_lighting(game);
        return 0;
    }
    /* v1 = 5-byte payload (no render distance), v2 adds render_dist, v3 adds
       lighting, v4 adds an obsolete CPU clock preference, v5 removes it, and
       v6 appends the sound bit. A v4 payload is still checksummed/read as
       eight bytes, but its final byte is deliberately ignored; writing v6
       keeps the eight supported fields. v7 appends the difficulty byte.
       Files before v7 come back with sound ON: the bit they stored was
       written while the driver played unconfigured (an octave low) and off
       by default, so it says nothing about the mixed driver. */
    const size_t payload_size = version == 1 ? 5u
                                : version == 2 ? 6u
                                : version == 3 ? 7u
                                : version == 4 ? 8u
                                : version == 5 ? 7u
                                : version == 6 ? 8u
                                : version == 7 ? 9u : 0u;
    const int ok = payload_size != 0 &&
        read_bytes(file, payload, payload_size) &&
        read_u32(file, &hash);
    fclose(file);
    const char expected[8] = {'M','N','C','F','G','S','E','T'};
    if (!ok || memcmp(magic, expected, sizeof(magic)) != 0 ||
        checksum(payload, payload_size) != hash) {
        game_apply_lighting(game);
        return 0;
    }
    game->settings.invert_pitch = payload[0] ? 1 : 0;
    game->settings.invert_x = payload[1] ? 1 : 0;
    game->settings.sensitivity = payload[2] < SENS_COUNT ? payload[2] : SENS_NORMAL;
    game->settings.render_size =
        payload[3] < RENDER_SIZE_COUNT ? payload[3] : RENDER_AUTO;
    game->settings.fps_limit = payload[4] < FPS_LIMIT_COUNT ? payload[4] : FPS_30;
    if (payload_size >= 6)
        game->settings.render_dist =
            payload[5] < RENDER_DIST_COUNT ? payload[5] : RENDER_DIST_NORMAL;
    if (payload_size >= 7) game->settings.lighting = payload[6] ? 1 : 0;
    /* v4's eighth byte was the removed CPU clock preference and must never
       become sound; v6's sound bit is superseded (see above). */
    if (version >= 7) {
        game->settings.sound = payload[7] ? 1 : 0;
        game->settings.difficulty =
            payload[8] < DIFFICULTY_COUNT ? payload[8] : DIFFICULTY_NORMAL;
    }
    game_apply_lighting(game);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* World slots                                                               */
/*                                                                           */
/* Each world lives in its own directory, save_dir/world1 .. worldN, holding  */
/* the untouched MNR2 pair (world.dat + r.*.mnr) plus a small text slot.txt   */
/* with the display name, the seed chosen at creation, the creation mode and  */
/* a last-played counter. The settings file stays in save_dir. A world found  */
/* directly in save_dir (the single-slot layout) is moved into a free slot    */
/* by game_world_slots_migrate: region files first, world.dat last, so an     */
/* interrupted move resumes into the same slot on the next boot.             */
/* ------------------------------------------------------------------------- */

#define SLOT_META_NAME "slot.txt"
#define SLOT_FILE_LIMIT 96
#define SLOT_FILE_NAME_LIMIT 64

/* Directory scratch, shared by migration and delete. Neither runs per frame
   (only on boot or on a menu action), so a static table keeps the stack
   small without any heap traffic. */
static char slot_files[SLOT_FILE_LIMIT][SLOT_FILE_NAME_LIMIT];

static int slot_dir_path(int slot, char *out, size_t out_size) {
    if (slot < 0 || slot >= WORLD_SLOT_COUNT) return 0;
    char name[16];
    snprintf(name, sizeof(name), "world%d", slot + 1);
    (void)resolve_save_dir();
    return join_path(out, out_size, save_dir, name);
}

static int slot_file_path(int slot, const char *name, char *out,
                          size_t out_size) {
    char dir[PATH_LIMIT];
    return slot_dir_path(slot, dir, sizeof(dir)) &&
           join_path(out, out_size, dir, name);
}

static int path_exists(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}

/* Lists up to SLOT_FILE_LIMIT regular file names of `dir` into slot_files.
   Returns the count, or -1 when the directory cannot be opened. */
static int list_files(const char *dir) {
    int count = 0;
#ifdef _WIN32
    char pattern[PATH_LIMIT];
    if (!join_path(pattern, sizeof(pattern), dir, "*")) return -1;
    WIN32_FIND_DATAA data;
    HANDLE find = FindFirstFileA(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return -1;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (strlen(data.cFileName) >= SLOT_FILE_NAME_LIMIT) continue;
        snprintf(slot_files[count], SLOT_FILE_NAME_LIMIT, "%s", data.cFileName);
        ++count;
    } while (count < SLOT_FILE_LIMIT && FindNextFileA(find, &data));
    FindClose(find);
#else
    DIR *handle = opendir(dir);
    if (!handle) return -1;
    struct dirent *entry;
    while (count < SLOT_FILE_LIMIT && (entry = readdir(handle)) != NULL) {
        if (strlen(entry->d_name) >= SLOT_FILE_NAME_LIMIT) continue;
        char path[PATH_LIMIT];
        struct stat info;
        if (!join_path(path, sizeof(path), dir, entry->d_name) ||
            stat(path, &info) != 0 || !S_ISREG(info.st_mode))
            continue;
        snprintf(slot_files[count], SLOT_FILE_NAME_LIMIT, "%s", entry->d_name);
        ++count;
    }
    closedir(handle);
#endif
    return count;
}

static int is_region_file_name(const char *name) {
    const size_t length = strlen(name);
    return length > 6 && name[0] == 'r' && name[1] == '.' &&
           strcmp(name + length - 4, ".mnr") == 0;
}

/* Moves one file without ever replacing an existing destination: a name
   already present in the slot is left alone and the source stays put, so a
   collision can only leave a stray copy behind, never lose one. */
static int move_file_no_replace(const char *from, const char *to) {
    if (path_exists(to)) return 0;
#ifdef _WIN32
    if (!MoveFileExA(from, to, MOVEFILE_WRITE_THROUGH)) return 0;
#else
    if (rename(from, to) != 0) return 0;
#endif
    return sync_parent_directory(to);
}

static int remove_directory(const char *dir) {
#ifdef _WIN32
    return _rmdir(dir) == 0;
#else
    return rmdir(dir) == 0;
#endif
}

/* Folds a typed or stored name onto the font's alphabet (A-Z, 0-9, space,
   '-'), collapses and trims spaces and caps the length. Empty becomes
   "WORLD n". `name` holds at least WORLD_NAME_LIMIT + 1 bytes. */
void game_world_name_sanitize(char *name, int slot) {
    char clean[WORLD_NAME_LIMIT + 1];
    int length = 0;
    for (const char *p = name; *p && length < WORLD_NAME_LIMIT; ++p) {
        char c = *p;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        const int ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                       c == ' ' || c == '-';
        if (!ok) continue;
        if (c == ' ' && (length == 0 || clean[length - 1] == ' ')) continue;
        clean[length++] = c;
    }
    while (length > 0 && clean[length - 1] == ' ') --length;
    clean[length] = '\0';
    if (!length) snprintf(clean, sizeof(clean), "WORLD %d", slot + 1);
    memcpy(name, clean, strlen(clean) + 1);
}

typedef struct {
    char name[WORLD_NAME_LIMIT + 1];
    uint32_t seed;
    uint8_t game_mode;
    uint32_t played;
} SlotMeta;

static int slot_meta_read(int slot, SlotMeta *meta) {
    memset(meta, 0, sizeof(*meta));
    char path[PATH_LIMIT];
    if (!slot_file_path(slot, SLOT_META_NAME, path, sizeof(path))) return 0;
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    char line[96];
    int valid = 0;
    while (fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strcmp(line, "MNSLOT 1") == 0) {
            valid = 1;
        } else if (strncmp(line, "NAME ", 5) == 0) {
            snprintf(meta->name, sizeof(meta->name), "%.*s",
                     WORLD_NAME_LIMIT, line + 5);
        } else if (strncmp(line, "SEED ", 5) == 0) {
            meta->seed = (uint32_t)strtoul(line + 5, NULL, 10);
        } else if (strncmp(line, "MODE ", 5) == 0) {
            const unsigned long mode = strtoul(line + 5, NULL, 10);
            meta->game_mode = mode < GAME_MODE_COUNT ? (uint8_t)mode : 0;
        } else if (strncmp(line, "PLAYED ", 7) == 0) {
            meta->played = (uint32_t)strtoul(line + 7, NULL, 10);
        }
    }
    fclose(file);
    if (!valid) {
        memset(meta, 0, sizeof(*meta));
        return 0;
    }
    game_world_name_sanitize(meta->name, slot);
    return 1;
}

/* Written like every other save file: complete temp file, sync, atomic
   replace. Creates the slot directory on demand. */
static int slot_meta_write(int slot, const SlotMeta *meta) {
    char dir[PATH_LIMIT], path[PATH_LIMIT], temp[PATH_LIMIT + 8];
    if (!slot_dir_path(slot, dir, sizeof(dir)) ||
        !join_path(path, sizeof(path), dir, SLOT_META_NAME))
        return 0;
    (void)MINENANO_MKDIR(dir);
    const int temp_length = snprintf(temp, sizeof(temp), "%s.tmp", path);
    if (temp_length < 0 || (size_t)temp_length >= sizeof(temp)) return 0;
    char name[WORLD_NAME_LIMIT + 1];
    snprintf(name, sizeof(name), "%s", meta->name);
    game_world_name_sanitize(name, slot);
    FILE *file = fopen(temp, "wb");
    if (!file) return 0;
    const int ok =
        fprintf(file, "MNSLOT 1\nNAME %s\nSEED %lu\nMODE %u\nPLAYED %lu\n",
                name, (unsigned long)meta->seed, (unsigned)meta->game_mode,
                (unsigned long)meta->played) > 0 &&
        sync_file(file);
    if (fclose(file) != 0 || !ok) {
        (void)remove(temp);
        return 0;
    }
    if (!durable_replace(temp, path)) {
        (void)remove(temp);
        return 0;
    }
    return 1;
}

void game_world_slot_read(int slot, WorldSlotInfo *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (slot < 0 || slot >= WORLD_SLOT_COUNT) return;
    SlotMeta meta;
    const int has_meta = slot_meta_read(slot, &meta);
    char path[PATH_LIMIT];
    uint32_t seed = 0;
    const GameSaveProbe probe =
        slot_file_path(slot, WORLD_NAME_MNR2, path, sizeof(path))
            ? probe_manifest(path, &seed)
            : SAVE_PROBE_IO_ERROR;
    if (probe == SAVE_PROBE_VALID) {
        out->state = WORLD_SLOT_READY;
        out->seed = seed;   /* the manifest is authoritative over slot.txt */
    } else if (probe == SAVE_PROBE_MISSING && has_meta) {
        out->state = WORLD_SLOT_FRESH;
        out->seed = meta.seed;
    } else if (probe == SAVE_PROBE_MISSING) {
        out->state = WORLD_SLOT_EMPTY;
        return;
    } else {
        out->state = WORLD_SLOT_DAMAGED;
        out->seed = meta.seed;
    }
    out->game_mode = meta.game_mode;
    out->played = meta.played;
    if (has_meta) snprintf(out->name, sizeof(out->name), "%s", meta.name);
    else snprintf(out->name, sizeof(out->name), "WORLD %d", slot + 1);
}

int game_world_slots_list(WorldSlotInfo out[WORLD_SLOT_COUNT]) {
    int present = 0;
    for (int i = 0; i < WORLD_SLOT_COUNT; ++i) {
        game_world_slot_read(i, &out[i]);
        if (out[i].state != WORLD_SLOT_EMPTY) ++present;
    }
    return present;
}

static uint32_t slots_max_played(void) {
    uint32_t best = 0;
    for (int i = 0; i < WORLD_SLOT_COUNT; ++i) {
        SlotMeta meta;
        if (slot_meta_read(i, &meta) && meta.played > best) best = meta.played;
    }
    return best;
}

int game_world_slot_last_played(void) {
    int best = -1;
    uint32_t best_played = 0;
    for (int i = 0; i < WORLD_SLOT_COUNT; ++i) {
        WorldSlotInfo info;
        game_world_slot_read(i, &info);
        if (info.state == WORLD_SLOT_EMPTY) continue;
        if (best < 0 || info.played > best_played) {
            best = i;
            best_played = info.played;
        }
    }
    return best;
}

int game_world_slot_active(void) { return world_slot; }

int game_world_slot_select(int slot) {
    if (slot >= WORLD_SLOT_COUNT) return 0;
    /* The cached region handle belongs to the previous directory. */
    close_store();
    if (slot < 0) {
        world_slot = -1;
        world_dir[0] = '\0';
        return 1;
    }
    char dir[PATH_LIMIT];
    if (!slot_dir_path(slot, dir, sizeof(dir))) return 0;
    (void)MINENANO_MKDIR(dir);
    snprintf(world_dir, sizeof(world_dir), "%s", dir);
    world_slot = slot;
    return 1;
}

int game_world_slot_create(int slot, const char *name, uint32_t seed,
                           uint8_t game_mode) {
    if (slot < 0 || slot >= WORLD_SLOT_COUNT || !name) return 0;
    WorldSlotInfo info;
    game_world_slot_read(slot, &info);
    if (info.state != WORLD_SLOT_EMPTY) return 0;   /* never overwrite */
    SlotMeta meta;
    memset(&meta, 0, sizeof(meta));
    snprintf(meta.name, sizeof(meta.name), "%s", name);
    meta.seed = seed;
    meta.game_mode = game_mode < GAME_MODE_COUNT ? game_mode : 0;
    meta.played = slots_max_played() + 1;
    return slot_meta_write(slot, &meta);
}

int game_world_slot_touch(int slot) {
    WorldSlotInfo info;
    game_world_slot_read(slot, &info);
    if (info.state == WORLD_SLOT_EMPTY) return 0;
    SlotMeta meta;
    if (!slot_meta_read(slot, &meta)) {
        /* A world without slot.txt (an interrupted migration): adopt it. */
        memset(&meta, 0, sizeof(meta));
        snprintf(meta.name, sizeof(meta.name), "%s", info.name);
        meta.seed = info.seed;
    }
    uint32_t top = 0;
    for (int i = 0; i < WORLD_SLOT_COUNT; ++i) {
        SlotMeta other;
        if (i == slot || !slot_meta_read(i, &other)) continue;
        if (other.played > top) top = other.played;
    }
    if (meta.played > top) return 1;   /* already the latest */
    meta.played = top + 1;
    return slot_meta_write(slot, &meta);
}

int game_world_slot_delete(int slot) {
    char dir[PATH_LIMIT];
    if (!slot_dir_path(slot, dir, sizeof(dir))) return 0;
    if (slot == world_slot) (void)game_world_slot_select(-1);
    else close_store();
    /* Re-list until a pass removes nothing: a directory larger than the
       scratch table is cleared in several passes. */
    for (int pass = 0; pass < 64; ++pass) {
        const int count = list_files(dir);
        if (count <= 0) break;
        int removed = 0;
        for (int i = 0; i < count; ++i) {
            char path[PATH_LIMIT];
            if (join_path(path, sizeof(path), dir, slot_files[i]) &&
                remove(path) == 0)
                ++removed;
        }
        if (!removed) break;
    }
    (void)remove_directory(dir);
    WorldSlotInfo info;
    game_world_slot_read(slot, &info);
    return info.state == WORLD_SLOT_EMPTY && list_files(dir) <= 0;
}

int game_world_slots_migrate(void) {
    char root_manifest[PATH_LIMIT];
    (void)resolve_save_dir();
    if (!join_path(root_manifest, sizeof(root_manifest), save_dir,
                   WORLD_NAME_MNR2) ||
        !path_exists(root_manifest))
        return -1;
    /* Target: the lowest slot with neither a manifest nor slot.txt. A move
       interrupted earlier left exactly that (regions only), so a resumed
       migration lands in the same slot. */
    int target = -1;
    for (int i = 0; i < WORLD_SLOT_COUNT && target < 0; ++i) {
        char manifest[PATH_LIMIT], meta[PATH_LIMIT];
        if (!slot_file_path(i, WORLD_NAME_MNR2, manifest, sizeof(manifest)) ||
            !slot_file_path(i, SLOT_META_NAME, meta, sizeof(meta)))
            return -1;
        if (!path_exists(manifest) && !path_exists(meta)) target = i;
    }
    if (target < 0) return -1;   /* every slot taken: the root world stays */
    char dir[PATH_LIMIT];
    if (!slot_dir_path(target, dir, sizeof(dir))) return -1;
    (void)MINENANO_MKDIR(dir);
    uint32_t seed = 0;
    (void)probe_manifest(root_manifest, &seed);
    close_store();   /* a handle on a root region file must not move under it */

    /* Region files first; the manifest moves last and is the commit point. */
    const int count = list_files(save_dir);
    for (int i = 0; i < count; ++i) {
        if (!is_region_file_name(slot_files[i])) continue;
        char from[PATH_LIMIT], to[PATH_LIMIT];
        if (!join_path(from, sizeof(from), save_dir, slot_files[i]) ||
            !join_path(to, sizeof(to), dir, slot_files[i]))
            continue;
        (void)move_file_no_replace(from, to);
    }
    char to_manifest[PATH_LIMIT];
    if (!join_path(to_manifest, sizeof(to_manifest), dir, WORLD_NAME_MNR2) ||
        !move_file_no_replace(root_manifest, to_manifest))
        return -1;
    SlotMeta meta;
    memset(&meta, 0, sizeof(meta));
    snprintf(meta.name, sizeof(meta.name), "%s", "MY WORLD");
    meta.seed = seed;
    meta.played = slots_max_played() + 1;
    (void)slot_meta_write(target, &meta);   /* a missing slot.txt is benign */
    return target;
}
