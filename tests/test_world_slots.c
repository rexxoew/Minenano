#include "game.h"
#include "worldgen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define MKDIR(path) _mkdir(path)
#define SETENV(name, value) _putenv_s(name, value)
#define PATH_JOIN(out, size, base, name) snprintf(out, size, "%s\\%s", base, name)
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define MKDIR(path) mkdir(path, 0755)
#define SETENV(name, value) setenv(name, value, 1)
#define PATH_JOIN(out, size, base, name) snprintf(out, size, "%s/%s", base, name)
#endif

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* World slots end to end, on a private MINENANO_SAVE_DIR:
   - migration of a real single-slot world (world.dat + region files in the
     save root) into slot 1, byte-for-byte loadable afterwards, idempotent,
     resumable after an interruption, never replacing a file;
   - create / list / select / last-played / delete through the API;
   - the SELECT WORLD screens driven through game_update exactly as the
     title screen receives input: create with a picked name, a typed letter
     and a mode, play, the delete confirmation (cancel first), and a damaged
     slot that refuses to load but can still be deleted. */

#define SEED_ROOT 0x51A7C0DEu
#define SEED_FRESH 0x0BADF00Du
#define PATH_LIMIT 320

#define EDIT_X (27 * 16 + 3)
#define EDIT_Y 60
#define EDIT_Z (27 * 16 + 3)

static void drain_window(Game *game) {
    for (int i = 0; i < 300000; ++i)
        if (game_load_progress(game) == WORLD_STEP_READY) return;
    (void)fprintf(stderr, "window never became ready\n");
}

static int file_exists(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}

static int write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    const size_t length = strlen(text);
    const int ok = fwrite(text, 1, length, file) == length;
    return fclose(file) == 0 && ok;
}

static int copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb");
    if (!in) return 0;
    FILE *out = fopen(to, "wb");
    if (!out) {
        fclose(in);
        return 0;
    }
    char buffer[4096];
    size_t got;
    int ok = 1;
    while ((got = fread(buffer, 1, sizeof(buffer), in)) > 0)
        if (fwrite(buffer, 1, got, out) != got) ok = 0;
    fclose(in);
    return fclose(out) == 0 && ok;
}

static void slot_path(char *out, size_t size, const char *root, int slot,
                      const char *name) {
    char dir[PATH_LIMIT], folder[16];
    snprintf(folder, sizeof(folder), "world%d", slot + 1);
    PATH_JOIN(dir, sizeof(dir), root, folder);
    if (name) PATH_JOIN(out, size, dir, name);
    else snprintf(out, size, "%s", dir);
}

/* Every slot cleared and no root world left: a clean start and exit. */
static void reset_root(const char *root) {
    for (int i = 0; i < WORLD_SLOT_COUNT; ++i) (void)game_world_slot_delete(i);
    char path[PATH_LIMIT];
    PATH_JOIN(path, sizeof(path), root, "world.dat");
    (void)remove(path);
    for (int rz = 0; rz < WORLD_REGIONS_Z; ++rz)
        for (int rx = 0; rx < WORLD_REGIONS_X; ++rx) {
            char name[32];
            snprintf(name, sizeof(name), "r.%d.%d.mnr", rx, rz);
            PATH_JOIN(path, sizeof(path), root, name);
            (void)remove(path);
        }
}

static void press(Game *game, uint32_t input) {
    game_update(game, input, input, 0.05f);
    game_update(game, 0, 0, 0.05f);
}

int main(void) {
    char root[PATH_LIMIT], path[PATH_LIMIT], other[PATH_LIMIT];
    const char *preset = getenv("MINENANO_SAVE_DIR");
    if (preset && preset[0]) {
        snprintf(root, sizeof(root), "%s", preset);
    } else {
#ifdef _WIN32
        const char *base = getenv("TEMP");
#else
        const char *base = getenv("TMPDIR");
#endif
        if (!base || !base[0]) base = ".";
        PATH_JOIN(root, sizeof(root), base, "minenano-world-slots-test");
    }
    (void)MKDIR(root);
    CHECK(SETENV("MINENANO_SAVE_DIR", root) == 0);
    CHECK(strcmp(game_save_root(), root) == 0);
    CHECK(game_world_slot_active() == -1);
    CHECK(strcmp(game_save_dir(), root) == 0);   /* pre-slot layout default */
    reset_root(root);

    /* --- 1. A single-slot world saved straight into the root ------------- */
    uint8_t edited = 0;
    {
        Game game;
        memset(&game, 0, sizeof(game));
        CHECK(game_alloc(&game));
        CHECK(game_new_world(&game, SEED_ROOT));
        drain_window(&game);
        CHECK(game.world_ready);
        CHECK(game_set_block(&game, EDIT_X, EDIT_Y, EDIT_Z, BLOCK_BRICKS) ==
              WORLD_ACCESS_OK);
        CHECK(game_save(&game));
        CHECK(world_get_block(game.world, EDIT_X, EDIT_Y, EDIT_Z, &edited) ==
              WORLD_ACCESS_OK);
        CHECK(edited == BLOCK_BRICKS);
        game_close_storage();
        game_free(&game);
    }
    PATH_JOIN(path, sizeof(path), root, "world.dat");
    CHECK(file_exists(path));
    PATH_JOIN(path, sizeof(path), root, "r.1.1.mnr");
    CHECK(file_exists(path));   /* the edited spawn column lives in region 1.1 */
    /* Settings written before the migration stay in the root afterwards. */
    {
        Game settings;
        memset(&settings, 0, sizeof(settings));
        settings.settings.fps_limit = FPS_60;
        CHECK(game_save_settings(&settings));
    }

    /* --- 2. Migration into slot 1 ---------------------------------------- */
    CHECK(game_world_slots_migrate() == 0);
    PATH_JOIN(path, sizeof(path), root, "world.dat");
    CHECK(!file_exists(path));
    PATH_JOIN(path, sizeof(path), root, "r.1.1.mnr");
    CHECK(!file_exists(path));
    slot_path(path, sizeof(path), root, 0, "world.dat");
    CHECK(file_exists(path));
    slot_path(path, sizeof(path), root, 0, "r.1.1.mnr");
    CHECK(file_exists(path));
    slot_path(path, sizeof(path), root, 0, "slot.txt");
    CHECK(file_exists(path));
    PATH_JOIN(path, sizeof(path), root, "minenano.cfg");
    CHECK(file_exists(path));
    {
        WorldSlotInfo info;
        game_world_slot_read(0, &info);
        CHECK(info.state == WORLD_SLOT_READY);
        CHECK(info.seed == SEED_ROOT);
        CHECK(strcmp(info.name, "MY WORLD") == 0);
    }
    CHECK(game_world_slots_migrate() == -1);   /* nothing left to move */
    CHECK(game_world_slot_last_played() == 0);

    /* The migrated world loads from its slot with the edit intact. */
    {
        CHECK(game_world_slot_select(0));
        CHECK(game_world_slot_active() == 0);
        /* save_root/world1, whatever separator the platform joins with. */
        const char *dir = game_save_dir();
        CHECK(strncmp(dir, root, strlen(root)) == 0);
        CHECK(strcmp(dir + strlen(root) + 1, "world1") == 0);
        CHECK(game_probe_save() == SAVE_PROBE_VALID);
        Game game;
        memset(&game, 0, sizeof(game));
        CHECK(game_alloc(&game));
        CHECK(game_load(&game));
        drain_window(&game);
        CHECK(game.seed == SEED_ROOT);
        uint8_t block = 0;
        CHECK(world_get_block(game.world, EDIT_X, EDIT_Y, EDIT_Z, &block) ==
              WORLD_ACCESS_OK);
        CHECK(block == BLOCK_BRICKS);
        game_close_storage();
        game_free(&game);
        CHECK(game_world_slot_select(-1));
    }

    /* --- 3. An interrupted migration resumes into the same slot ---------- */
    /* State left by a power cut mid-move: the manifest is still in the root,
       one region already reached world2, one is still in the root, and a
       stray root copy of the moved region collides with the slot's one. */
    slot_path(other, sizeof(other), root, 0, "world.dat");
    PATH_JOIN(path, sizeof(path), root, "world.dat");
    CHECK(copy_file(other, path));
    slot_path(other, sizeof(other), root, 0, "r.1.1.mnr");
    PATH_JOIN(path, sizeof(path), root, "r.0.0.mnr");
    CHECK(copy_file(other, path));
    slot_path(path, sizeof(path), root, 1, NULL);
    (void)MKDIR(path);
    slot_path(path, sizeof(path), root, 1, "r.1.1.mnr");
    CHECK(write_file(path, "moved-before-the-cut"));
    PATH_JOIN(path, sizeof(path), root, "r.1.1.mnr");
    CHECK(write_file(path, "stray-root-copy"));
    CHECK(game_world_slots_migrate() == 1);
    slot_path(path, sizeof(path), root, 1, "world.dat");
    CHECK(file_exists(path));
    slot_path(path, sizeof(path), root, 1, "r.0.0.mnr");
    CHECK(file_exists(path));
    /* No file was replaced: the collision left the root copy where it was. */
    PATH_JOIN(path, sizeof(path), root, "r.1.1.mnr");
    CHECK(file_exists(path));
    {
        slot_path(path, sizeof(path), root, 1, "r.1.1.mnr");
        FILE *file = fopen(path, "rb");
        CHECK(file != NULL);
        char text[32] = {0};
        CHECK(fread(text, 1, sizeof(text) - 1, file) > 0);
        fclose(file);
        CHECK(strcmp(text, "moved-before-the-cut") == 0);
    }
    PATH_JOIN(path, sizeof(path), root, "r.1.1.mnr");
    CHECK(remove(path) == 0);
    {
        WorldSlotInfo info;
        game_world_slot_read(1, &info);
        CHECK(info.state == WORLD_SLOT_READY);
        CHECK(info.seed == SEED_ROOT);
    }
    CHECK(game_world_slot_last_played() == 1);

    /* --- 4. Create, list, touch through the API -------------------------- */
    CHECK(game_world_slot_create(2, "  my test, 1!  ", SEED_FRESH,
                                 GAME_MODE_CREATIVE));
    CHECK(!game_world_slot_create(2, "AGAIN", 1u, 0));   /* never overwrites */
    CHECK(!game_world_slot_create(0, "TAKEN", 1u, 0));
    {
        WorldSlotInfo slots[WORLD_SLOT_COUNT];
        CHECK(game_world_slots_list(slots) == 3);
        CHECK(slots[2].state == WORLD_SLOT_FRESH);
        CHECK(strcmp(slots[2].name, "MY TEST 1") == 0);
        CHECK(slots[2].seed == SEED_FRESH);
        CHECK(slots[2].game_mode == GAME_MODE_CREATIVE);
        CHECK(slots[3].state == WORLD_SLOT_EMPTY);
        CHECK(slots[4].state == WORLD_SLOT_EMPTY);
    }
    CHECK(game_world_slot_last_played() == 2);
    CHECK(game_world_slot_touch(0));
    CHECK(game_world_slot_last_played() == 0);
    CHECK(game_world_slot_touch(0));   /* already latest: still latest */
    CHECK(game_world_slot_last_played() == 0);

    /* --- 5. The title screen as the handheld boots it -------------------- */
    Game game;
    memset(&game, 0, sizeof(game));
    CHECK(game_alloc(&game));
    game_open_title(&game, 1);
    CHECK(game.main_menu);
    CHECK(game_world_slot_active() == 0);   /* CONTINUE = last played */
    CHECK(game.main_menu_has_save);
    CHECK(game.world_menu.continue_slot == 0);

    /* SELECT WORLD lists the slots, cursor on the CONTINUE world. */
    press(&game, INPUT_BACK);
    CHECK(game.main_menu_index == MAIN_SELECT_WORLD);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(game.world_menu.screen == WORLD_SCREEN_LIST);
    CHECK(game.world_menu.list_index == 0);
    CHECK(game.world_menu.slots[0].state == WORLD_SLOT_READY);
    CHECK(game.world_menu.slots[2].state == WORLD_SLOT_FRESH);
    /* Y on an empty slot does nothing; B goes back to the title. */
    game.world_menu.list_index = 3;
    press(&game, INPUT_TOGGLE_INVERT);
    CHECK(game.world_menu.screen == WORLD_SCREEN_LIST);
    press(&game, INPUT_MENU_CANCEL);
    CHECK(game.world_menu.screen == WORLD_SCREEN_NONE);
    CHECK(game.main_menu_index == MAIN_SELECT_WORLD);

    /* Create in slot 4: a suggested name not used by another slot, the seed
       shown up front, CREATE preselected. */
    press(&game, INPUT_MENU_CONFIRM);
    press(&game, INPUT_BACK);
    press(&game, INPUT_BACK);
    press(&game, INPUT_BACK);
    CHECK(game.world_menu.list_index == 3);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(game.world_menu.screen == WORLD_SCREEN_CREATE);
    CHECK(game.world_menu.slot == 3);
    CHECK(game.world_menu.row == CREATE_ROW_CREATE);
    CHECK(strcmp(game.world_menu.name, "NEW WORLD") == 0);
    const uint32_t shown_seed = game.world_menu.seed;
    /* NAME row: right picks the next suggestion, A starts the letter picker,
       up on the cursor (just past the name) types an 'A'... then a 'B'. */
    for (int i = 0; i < CREATE_ROW_CREATE; ++i) press(&game, INPUT_FORWARD);
    CHECK(game.world_menu.row == CREATE_ROW_NAME);
    press(&game, INPUT_STRAFE_RIGHT);
    CHECK(strcmp(game.world_menu.name, "OAK HILLS") == 0);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(game.world_menu.editing);
    CHECK(game.world_menu.cursor == 9);
    press(&game, INPUT_STRAFE_RIGHT);   /* leave a space */
    press(&game, INPUT_FORWARD);        /* ' ' -> 'A' */
    press(&game, INPUT_FORWARD);        /* 'A' -> 'B' */
    press(&game, INPUT_BACK);           /* 'B' -> 'A' */
    press(&game, INPUT_BACK);           /* 'A' -> ' ' */
    press(&game, INPUT_BACK);           /* ' ' wraps to '-' */
    press(&game, INPUT_BACK);           /* '-' -> '9' */
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(!game.world_menu.editing);
    CHECK(strcmp(game.world_menu.name, "OAK HILLS 9") == 0);
    /* SEED row rerolls, MODE row toggles; CANCEL is a row away. */
    press(&game, INPUT_BACK);
    CHECK(game.world_menu.row == CREATE_ROW_SEED);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(game.world_menu.seed != shown_seed);
    const uint32_t chosen_seed = game.world_menu.seed;
    press(&game, INPUT_BACK);
    press(&game, INPUT_STRAFE_RIGHT);
    CHECK(game.world_menu.game_mode == GAME_MODE_CREATIVE);
    press(&game, INPUT_STRAFE_LEFT);
    CHECK(game.world_menu.game_mode == GAME_MODE_SURVIVAL);
    press(&game, INPUT_BACK);
    CHECK(game.world_menu.row == CREATE_ROW_CREATE);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(!game.main_menu);
    CHECK(game_world_slot_active() == 3);
    CHECK(game.seed == chosen_seed);
    CHECK(!game_is_creative(&game));
    drain_window(&game);
    CHECK(game.world_ready);
    CHECK(game_save(&game));
    {
        WorldSlotInfo info;
        game_world_slot_read(3, &info);
        CHECK(info.state == WORLD_SLOT_READY);
        CHECK(info.seed == chosen_seed);
        CHECK(strcmp(info.name, "OAK HILLS 9") == 0);
    }
    CHECK(game_world_slot_last_played() == 3);
    /* The save went into the slot, never into the root. */
    PATH_JOIN(path, sizeof(path), root, "world.dat");
    CHECK(!file_exists(path));

    /* --- 6. Play a fresh slot from the list: it regenerates from slot.txt - */
    game_open_title(&game, 1);
    CHECK(game_world_slot_active() == 3);
    press(&game, INPUT_BACK);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(game.world_menu.list_index == 3);
    press(&game, INPUT_FORWARD);
    CHECK(game.world_menu.list_index == 2);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(!game.main_menu);
    CHECK(game_world_slot_active() == 2);
    CHECK(game.seed == SEED_FRESH);
    CHECK(game_is_creative(&game));
    CHECK(game_world_slot_last_played() == 2);
    drain_window(&game);
    CHECK(game.world_ready);

    /* --- 7. Delete with confirmation (CANCEL first) ---------------------- */
    game_open_title(&game, 1);
    press(&game, INPUT_BACK);
    press(&game, INPUT_MENU_CONFIRM);
    game.world_menu.list_index = 1;
    press(&game, INPUT_TOGGLE_INVERT);
    CHECK(game.world_menu.screen == WORLD_SCREEN_DELETE);
    CHECK(game.world_menu.row == 1);
    press(&game, INPUT_MENU_CONFIRM);   /* CANCEL */
    CHECK(game.world_menu.screen == WORLD_SCREEN_LIST);
    CHECK(game.world_menu.slots[1].state == WORLD_SLOT_READY);
    press(&game, INPUT_TOGGLE_INVERT);
    press(&game, INPUT_MENU_CANCEL);    /* B also cancels */
    CHECK(game.world_menu.screen == WORLD_SCREEN_LIST);
    CHECK(game.world_menu.slots[1].state == WORLD_SLOT_READY);
    press(&game, INPUT_TOGGLE_INVERT);
    press(&game, INPUT_FORWARD);
    CHECK(game.world_menu.row == 0);
    press(&game, INPUT_MENU_CONFIRM);   /* DELETE */
    CHECK(game.world_menu.screen == WORLD_SCREEN_LIST);
    CHECK(game.status_message == STATUS_WORLD_DELETED);
    CHECK(game.world_menu.slots[1].state == WORLD_SLOT_EMPTY);
    slot_path(path, sizeof(path), root, 1, "world.dat");
    CHECK(!file_exists(path));
    slot_path(path, sizeof(path), root, 1, "slot.txt");
    CHECK(!file_exists(path));
    /* The other worlds are untouched. */
    CHECK(game.world_menu.slots[0].state == WORLD_SLOT_READY);
    CHECK(game.world_menu.slots[2].state == WORLD_SLOT_FRESH);
    CHECK(game.world_menu.slots[3].state == WORLD_SLOT_READY);

    /* --- 8. A damaged slot refuses to load and can still be deleted ------ */
    slot_path(path, sizeof(path), root, 4, NULL);
    (void)MKDIR(path);
    slot_path(path, sizeof(path), root, 4, "world.dat");
    CHECK(write_file(path, "not a manifest"));
    press(&game, INPUT_MENU_CANCEL);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(game.world_menu.slots[4].state == WORLD_SLOT_DAMAGED);
    game.world_menu.list_index = 4;
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(game.main_menu);
    CHECK(game.world_menu.screen == WORLD_SCREEN_LIST);
    CHECK(game.status_message == STATUS_LOAD_FAILED);
    press(&game, INPUT_TOGGLE_INVERT);
    press(&game, INPUT_FORWARD);
    press(&game, INPUT_MENU_CONFIRM);
    CHECK(game.world_menu.slots[4].state == WORLD_SLOT_EMPTY);

    /* --- 9. Deleting the active slot drops back to the root layout ------- */
    press(&game, INPUT_MENU_CANCEL);   /* title: CONTINUE follows the third slot */
    CHECK(game.world_menu.screen == WORLD_SCREEN_NONE);
    CHECK(game_world_slot_active() == 2);
    CHECK(game.main_menu_has_save);
    CHECK(game_world_slot_delete(2));
    CHECK(game_world_slot_active() == -1);
    CHECK(strcmp(game_save_dir(), root) == 0);
    game_close_storage();
    game_free(&game);

    reset_root(root);
    for (int i = 0; i < WORLD_SLOT_COUNT; ++i) {
        WorldSlotInfo info;
        game_world_slot_read(i, &info);
        CHECK(info.state == WORLD_SLOT_EMPTY);
    }
    PATH_JOIN(path, sizeof(path), root, "minenano.cfg");
    (void)remove(path);
    puts("world slot checks passed");
    return 0;
}
