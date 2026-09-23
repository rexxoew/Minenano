#include "fbdev.h"
#include "game.h"
#include "voxel_renderer.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_INPUTS 8
#define ATLAS_NAME "minenano-atlas.ppm"

static int load_atlas_near(const char *program_path) {
    char path[512];
    const char *slash = program_path ? strrchr(program_path, '/') : NULL;
    if (!slash) return 0;
    const size_t directory_length = (size_t)(slash - program_path) + 1;
    if (directory_length + sizeof(ATLAS_NAME) <= sizeof(path)) {
        memcpy(path, program_path, directory_length);
        memcpy(path + directory_length, ATLAS_NAME, sizeof(ATLAS_NAME));
        if (voxel_renderer_load_atlas(path)) return 1;
    }
    return 0;
}

static int load_atlas(const char *program_path) {
    char executable[512];
    const ssize_t executable_length = readlink("/proc/self/exe", executable,
                                               sizeof(executable) - 1);
    if (executable_length > 0) {
        executable[executable_length] = '\0';
        if (load_atlas_near(executable)) return 1;
    }
    if (load_atlas_near(program_path)) return 1;
    if (voxel_renderer_load_atlas(ATLAS_NAME)) return 1;
    return voxel_renderer_load_atlas("assets/" ATLAS_NAME);
}

static uint32_t key_action(unsigned short code) {
    switch (code) {
        case KEY_UP: case BTN_DPAD_UP: return INPUT_FORWARD;
        case KEY_DOWN: case BTN_DPAD_DOWN: return INPUT_BACK;
        case KEY_LEFT: case BTN_DPAD_LEFT: return INPUT_LEFT;
        case KEY_RIGHT: case BTN_DPAD_RIGHT: return INPUT_RIGHT;
        case BTN_SOUTH: case KEY_Z: case KEY_SPACE: return INPUT_BREAK;
        case BTN_EAST: case KEY_X: return INPUT_PLACE;
        case BTN_NORTH: case KEY_PAGEUP: return INPUT_LOOK_UP;
        case BTN_WEST: case KEY_PAGEDOWN: return INPUT_LOOK_DOWN;
        case BTN_SELECT: case KEY_C: return INPUT_NEXT_BLOCK;
        case BTN_MODE: case KEY_F5: return INPUT_SAVE;
        case BTN_THUMBR: case KEY_F9: return INPUT_LOAD;
        case BTN_THUMBL: case KEY_E: return INPUT_CRAFT;
        case BTN_START: case KEY_ESC: return INPUT_EXIT;
        default: return 0;
    }
}

static int open_inputs(int fds[MAX_INPUTS]) {
    char path[32];
    int count = 0;
    for (int i = 0; i < MAX_INPUTS; ++i) {
        (void)snprintf(path, sizeof(path), "/dev/input/event%d", i);
        const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) fds[count++] = fd;
    }
    return count;
}

static void consume_events(const struct pollfd *poll_fds, const int fds[],
                           int count, uint32_t *held, uint32_t *pressed) {
    for (int i = 0; i < count; ++i) {
        if (!(poll_fds[i].revents & POLLIN)) continue;
        struct input_event event;
        while (read(fds[i], &event, sizeof(event)) == (ssize_t)sizeof(event)) {
            if (event.type != EV_KEY) continue;
            const uint32_t action = key_action(event.code);
            if (event.value == 0) *held &= ~action;
            else {
                *held |= action;
                if (event.value == 1) *pressed |= action;
            }
        }
    }
}

int main(int argc, char **argv) {
    (void)argc;
    if (!load_atlas(argv[0])) {
        (void)fprintf(stderr, "minenano: could not load %s\n", ATLAS_NAME);
        return 1;
    }
    Fbdev fb;
    if (fbdev_open(&fb, "/dev/fb0") != 0) {
        (void)fprintf(stderr, "minenano: could not open /dev/fb0: %s\n",
                      strerror(errno));
        return 1;
    }

    Game game;
    game_init(&game);
    int input_fds[MAX_INPUTS];
    const int input_count = open_inputs(input_fds);
    if (input_count == 0) {
        (void)fprintf(stderr, "minenano: no readable /dev/input/event* devices found\n");
        fbdev_close(&fb);
        return 1;
    }
    uint32_t held = 0;
    int done = 0;
    struct timespec previous;
    if (clock_gettime(CLOCK_MONOTONIC, &previous) != 0) {
        fbdev_close(&fb);
        for (int i = 0; i < input_count; ++i) close(input_fds[i]);
        return 1;
    }

    while (!done) {
        struct pollfd poll_fds[MAX_INPUTS];
        for (int i = 0; i < input_count; ++i) {
            poll_fds[i].fd = input_fds[i];
            poll_fds[i].events = POLLIN;
            poll_fds[i].revents = 0;
        }
        (void)poll(poll_fds, (nfds_t)input_count, 16);

        uint32_t pressed = 0;
        consume_events(poll_fds, input_fds, input_count, &held, &pressed);
        struct timespec now;
        (void)clock_gettime(CLOCK_MONOTONIC, &now);
        const float dt = (float)(now.tv_sec - previous.tv_sec) +
                         (float)(now.tv_nsec - previous.tv_nsec) / 1000000000.0f;
        previous = now;
        if (pressed & INPUT_EXIT) done = 1;
        game_update(&game, held, pressed, dt);
        if ((pressed & INPUT_SAVE) && !game_save(&game))
            (void)fprintf(stderr, "minenano: save failed\n");
        if ((pressed & INPUT_LOAD) && !game_load(&game))
            (void)fprintf(stderr, "minenano: no valid save found\n");
        voxel_renderer_draw(&fb, &game);
        fbdev_present(&fb);
    }

    for (int i = 0; i < input_count; ++i) close(input_fds[i]);
    fbdev_close(&fb);
    return 0;
}
