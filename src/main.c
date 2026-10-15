#include "audio.h"
#include "fbdev.h"
#include "game.h"
#include "adapt_resolution.h"
#include "input_events.h"
#include "input_map.h"
#include "voxel_renderer.h"

#ifdef MINENANO_AUTO_DEBUG
/* The autonomous diagnostics build (MineNano Auto Debug Version) replaces the
   interactive loop with the battery in src/game/autodebug.c. Only this
   executable is built with the macro; the shipping OPK never is. */
#include "autodebug.h"
#endif

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_INPUTS 8
_Static_assert(MAX_INPUTS == RG_NANO_MAX_INPUTS,
               "main and input-state device counts must match");
#define ATLAS_NAME "minenano-atlas.ppm"
/* Physics runs on a fixed step so a slow frame never turns into slow motion. */
#define FIXED_STEP (1.0f / 60.0f)
#define MAX_SUBSTEPS 5
/* Upper bound on the synchronous drain a manual LOAD performs before the next
   frame. The normal path reaches READY in a few hundred steps; the cap only
   exists so a storage error or a corrupt window cannot spin forever. */
#define LOAD_DRAIN_STEP_LIMIT 300000
/* Adaptive resolution lives in src/game/adapt_resolution.h: the ladder, the
   thresholds and the stepping helper are shared with the diagnostics battery
   so AUTO measures the same policy the player approved. */

_Static_assert(KEY_MAX == RG_NANO_INPUT_KEY_MAX,
               "mapper key array must cover Linux KEY_MAX");
_Static_assert(EV_SYN == RG_EV_SYN && EV_KEY == RG_EV_KEY &&
               SYN_REPORT == RG_SYN_REPORT && SYN_DROPPED == RG_SYN_DROPPED,
               "event parser values must match Linux");
_Static_assert(KEY_A == RG_KEY_A && KEY_B == RG_KEY_B && KEY_C == RG_KEY_C &&
               KEY_D == RG_KEY_D && KEY_E == RG_KEY_E && KEY_K == RG_KEY_K &&
               KEY_L == RG_KEY_L && KEY_M == RG_KEY_M && KEY_N == RG_KEY_N &&
               KEY_P == RG_KEY_P && KEY_R == RG_KEY_R && KEY_S == RG_KEY_S &&
               KEY_U == RG_KEY_U && KEY_X == RG_KEY_X && KEY_Y == RG_KEY_Y &&
               KEY_Z == RG_KEY_Z, "mapper keyboard codes must match Linux");
_Static_assert(KEY_UP == RG_KEY_UP && KEY_DOWN == RG_KEY_DOWN &&
               KEY_LEFT == RG_KEY_LEFT && KEY_RIGHT == RG_KEY_RIGHT &&
               KEY_PAGEUP == RG_KEY_PAGEUP && KEY_PAGEDOWN == RG_KEY_PAGEDOWN &&
               KEY_HOME == RG_KEY_HOME && KEY_END == RG_KEY_END &&
               KEY_MINUS == RG_KEY_MINUS && KEY_EQUAL == RG_KEY_EQUAL &&
               KEY_ENTER == RG_KEY_ENTER && KEY_BACKSPACE == RG_KEY_BACKSPACE &&
               KEY_SPACE == RG_KEY_SPACE && KEY_LEFTSHIFT == RG_KEY_LEFTSHIFT &&
               KEY_ESC == RG_KEY_ESC && KEY_F5 == RG_KEY_F5 &&
               KEY_F9 == RG_KEY_F9 && KEY_F10 == RG_KEY_F10,
               "mapper keyboard shortcuts must match Linux");
_Static_assert(BTN_SOUTH == RG_BTN_SOUTH && BTN_EAST == RG_BTN_EAST &&
               BTN_NORTH == RG_BTN_NORTH && BTN_WEST == RG_BTN_WEST &&
               BTN_TL == RG_BTN_TL && BTN_TR == RG_BTN_TR &&
               BTN_SELECT == RG_BTN_SELECT && BTN_START == RG_BTN_START &&
               BTN_MODE == RG_BTN_MODE && BTN_DPAD_UP == RG_BTN_DPAD_UP &&
               BTN_DPAD_DOWN == RG_BTN_DPAD_DOWN &&
               BTN_DPAD_LEFT == RG_BTN_DPAD_LEFT &&
               BTN_DPAD_RIGHT == RG_BTN_DPAD_RIGHT,
               "mapper gamepad codes must match Linux");

static volatile sig_atomic_t terminate_requested = 0;

/* FunKey OS/the launcher can shut the process down; saving here means a power
   event does not cost the player their world. */
static void handle_terminate(int signal_number) {
    (void)signal_number;
    terminate_requested = 1;
}

static double now_seconds(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0.0;
    return (double)value.tv_sec + (double)value.tv_nsec / 1000000000.0;
}

static void sleep_seconds(double seconds) {
    if (seconds <= 0.0) return;
    struct timespec request;
    request.tv_sec = (time_t)seconds;
    request.tv_nsec = (long)((seconds - (double)request.tv_sec) * 1000000000.0);
    nanosleep(&request, NULL);
}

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

/* Prefers the real executable path so the save game can live next to the OPK
   when it was unpacked onto writable storage. */
static const char *self_path(const char *program_path) {
    static char executable[512];
    const ssize_t length = readlink("/proc/self/exe", executable,
                                    sizeof(executable) - 1);
    if (length > 0) {
        executable[length] = '\0';
        return executable;
    }
    return program_path;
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

static int read_device_keys(int fd, uint8_t *snapshot) {
    const int bits_per_word = (int)(sizeof(unsigned long) * 8u);
    unsigned long key_bits[(KEY_MAX + bits_per_word) / bits_per_word];
    memset(key_bits, 0, sizeof(key_bits));
    if (fd >= 0 && ioctl(fd, EVIOCGKEY(sizeof(key_bits)), key_bits) == 0) {
        for (int key = 0; key <= KEY_MAX; ++key)
            snapshot[key] =
                (uint8_t)((key_bits[key / bits_per_word] >>
                           (key % bits_per_word)) & 1ul);
        return 1;
    }
    return 0;
}

static void consume_events(const struct pollfd *poll_fds, int fds[],
                           int count, RgNanoInputState *state, float dt,
                           uint32_t *held, uint32_t *pressed) {
    rg_nano_input_begin_frame(state);
    for (int i = 0; i < count; ++i) {
        if (fds[i] < 0) continue;
        if (poll_fds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            close(fds[i]);
            fds[i] = -1;
            rg_nano_input_disconnect(state, i);
            continue;
        }
        if (!(poll_fds[i].revents & POLLIN)) continue;
        struct input_event event;
        while (read(fds[i], &event, sizeof(event)) == (ssize_t)sizeof(event)) {
            const int needs_resync = rg_nano_input_event(
                state, i, event.type, event.code, event.value);
            if (needs_resync) {
                uint8_t snapshot[KEY_MAX + 1];
                if (read_device_keys(fds[i], snapshot))
                    rg_nano_input_resync(state, i, snapshot);
            }
        }
    }
    /* dt drives the L tap/hold threshold; the machine is a plain accumulator
       with no polling of its own. */
    rg_nano_input_map(state, dt, held, pressed);
}

/* Pushes the persisted render size into the renderer. RENDER_AUTO leaves the
   adaptive ladder in charge, so this is a no-op for it. */
static void apply_render_size(const Game *game) {
    if (game->settings.render_size != RENDER_AUTO) {
        const int pixels = game_render_size_pixels(game->settings.render_size);
        voxel_renderer_set_size(pixels, pixels);
    }
}

/* Averages the last ADAPT_INTERVAL frames and steps the ladder one rung when
   the average crosses the (frame-budget-scaled) thresholds. Shared policy:
   see src/game/adapt_resolution.h. */
static void update_adaptive_resolution(AdaptState *adapt, double render_seconds,
                                       double up_seconds, double down_seconds) {
    int old_size = 0, new_size = 0;
    double average_ms = 0.0;
    const char *reason = NULL;
    const int stepped = adapt_update(adapt, render_seconds, up_seconds,
                                     down_seconds, &old_size, &new_size,
                                     &average_ms, &reason);
    (void)stepped;
    (void)old_size;
    (void)average_ms;
    (void)reason;
    voxel_renderer_set_size(adapt_ladder_size(adapt->index),
                            adapt_ladder_size(adapt->index));
}

/* Render cost of the previous frame, read at the top of the next one for the
   anti-spiral "was this frame late" decision. File scope (not a main local)
   so the render/pacing helper can update it. */
static double prev_render_seconds = 0.0;

/* Pushes the active render size, draws and presents one frame, updates the
   adaptive ladder, and sleeps for the remainder of the frame budget. */
static void render_and_pace(Fbdev *fb, Game *game, AdaptState *adapt,
                            double up_seconds, double down_seconds,
                            double frame_budget, double frame_start) {
    if (game->settings.render_size != RENDER_AUTO) {
        apply_render_size(game);
    } else {
        /* Coming back from a fixed size: resync the ladder with whatever is
           active so AUTO adapts from there instead of snapping. */
        adapt_resync(adapt, voxel_renderer_width());
    }

    const double render_start = now_seconds();
    voxel_renderer_draw(fb, game);
    fbdev_present(fb);
    const double render_seconds = now_seconds() - render_start;
    /* Feeds next frame's budget: only the render counts; physics and streaming
       were already capped above when this frame was late. */
    prev_render_seconds = render_seconds;

    if (game->settings.render_size == RENDER_AUTO)
        update_adaptive_resolution(adapt, render_seconds, up_seconds,
                                   down_seconds);

    if (frame_budget > 0.0)
        sleep_seconds(frame_budget - (now_seconds() - frame_start));
}

int main(int argc, char **argv) {
    const char *program = self_path(argc > 0 ? argv[0] : NULL);
    game_set_program_path(program);
#ifdef MINENANO_AUTO_DEBUG
    /* Before anything resolves a save directory: the sandbox has to own the
       persistence root from the first call, or the battery would read the
       player's world. Everything below therefore runs sandboxed, including
       minenano.cfg, which is why a diagnostic run starts on defaults. */
    struct AutoDebug autodebug;
    memset(&autodebug, 0, sizeof(autodebug));
    int autodebug_ready = 0;
    /* Launched from the OPK the battery always runs, as the launcher expects.
       MINENANO_AUTO_DEBUG_OFF=1 is the escape hatch for a human who started
       the diagnostic entry by mistake; unset (the device default) means run. */
    const char *autodebug_off = getenv("MINENANO_AUTO_DEBUG_OFF");
    if (!(autodebug_off && autodebug_off[0] && strcmp(autodebug_off, "0") != 0))
        autodebug_ready = autodebug_prepare(&autodebug, program);
#endif
    if (!load_atlas(argv[0])) {
        (void)fprintf(stderr, "minenano: could not load %s\n", ATLAS_NAME);
        return 1;
    }
    /* The separate Beta-era catalog stays opt-in until its real RG Nano
       memory/frame cost is measured. Its UI/font/item sheets load lazily; an
       invalid or absent sheet keeps the long-established rendering path. */
    const char *catalog_opt_in = getenv("MINENANO_ENABLE_VISUAL_CATALOG");
    if (catalog_opt_in && catalog_opt_in[0] &&
        strcmp(catalog_opt_in, "0") != 0) {
        char directory[512];
        const char *slash = strrchr(program, '/');
        if (slash && (size_t)(slash - program) +
                         sizeof("/visual_catalog") <= sizeof(directory)) {
            const size_t prefix = (size_t)(slash - program);
            memcpy(directory, program, prefix);
            memcpy(directory + prefix, "/visual_catalog",
                   sizeof("/visual_catalog"));
        } else {
            (void)snprintf(directory, sizeof(directory),
                           "assets/visual_catalog");
        }
        if (!voxel_renderer_enable_visual_catalog(directory))
            (void)fprintf(stderr,
                          "minenano: visual catalog opt-in path is invalid\n");
    }
    Fbdev fb;
    if (fbdev_open(&fb, "/dev/fb0") != 0) {
        (void)fprintf(stderr, "minenano: could not open /dev/fb0: %s\n",
                      strerror(errno));
        return 1;
    }

    voxel_renderer_draw_boot(&fb, "MINENANO", "PREPARING WORLD");
    fbdev_present(&fb);

#ifdef MINENANO_AUTO_DEBUG
    if (!autodebug_ready) {
        /* No persistent, writable storage was proven. The battery writes
           nothing at all in that case rather than risk touching a real save,
           so the run stops here with the reason on the panel: the device has
           no shell to read stderr from. */
        voxel_renderer_draw_boot(&fb, "AUTO DEBUG",
                                 autodebug_failure_text(&autodebug));
        fbdev_present(&fb);
        sleep_seconds(6.0);
        fbdev_close(&fb);
        minenano_audio_shutdown();
        voxel_renderer_shutdown();
        return 2;
    }
#endif

    int input_fds[MAX_INPUTS];
    const int input_count = open_inputs(input_fds);
    if (input_count == 0) {
        /* Visible on the device where stderr goes nowhere. */
        voxel_renderer_draw_boot(&fb, "MINENANO", "NO INPUT DEVICES FOUND");
        fbdev_present(&fb);
        sleep_seconds(4.0);
        fbdev_close(&fb);
        minenano_audio_shutdown();
        voxel_renderer_shutdown();
        return 1;
    }

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_alloc(&game)) {
        (void)fprintf(stderr, "minenano: out of memory for the world\n");
        fbdev_close(&fb);
        return 1;
    }
    (void)game_load_settings(&game);
    /* Init never opens the device. Events stay wired so gameplay code
       never branches on audio; the per-frame apply below opens the mixer
       only while the SOUND setting is on (the default). The host never
       links this file at all. */
    minenano_audio_init();
    game_set_audio(minenano_audio_event);
    game_set_audio_vol(minenano_audio_event_vol);
    /* LOD2 is the renderer's distant fallback (default on): create its cache
       exactly when the renderer samples it, so the frame loop never streams
       a cache no ray reads. game_step_lod streams it on LOD1's idle time
       only, one bounded slice per call. */
    (void)game_set_lod2_enabled(&game, voxel_renderer_lod2_enabled());
    /* The startup menu owns the first input: Continue (only when a valid MNR2
       manifest exists), New World, Game Mode, Settings and Quit. Nothing is
       generated or loaded until the player chooses, so a legacy
       minenano-save.dat is never touched by simply reaching the title screen. */
    const GameSaveProbe probe = game_probe_save();
    game.game_mode = GAME_MODE_SURVIVAL;
    game.main_menu_has_save = (probe == SAVE_PROBE_VALID) ? 1 : 0;
    game.main_menu_index = MAIN_CONTINUE;
    game.main_menu = 1;
    game.world_ready = 0;
    if (probe == SAVE_PROBE_CORRUPT || probe == SAVE_PROBE_IO_ERROR) {
        game_notify_for(&game, STATUS_LOAD_FAILED, 4.0f);
    } else if (probe == SAVE_PROBE_MISSING && game_legacy_save_exists()) {
        game_notify_for(&game, STATUS_LEGACY_KEPT, 4.0f);
    }
    apply_render_size(&game);
    AdaptState adapt = {0};
    adapt_init(&adapt, voxel_renderer_width());

#ifdef MINENANO_AUTO_DEBUG
    if (!autodebug_begin(&autodebug, &game)) {
        (void)fprintf(stderr, "minenano: autodebug refused to start\n");
        fbdev_close(&fb);
        return 2;
    }
#endif

    RgNanoInputState input;
    rg_nano_input_init(&input);
    uint32_t held = 0;
    int done = 0;
    float accumulator = 0.0f;
    double previous = now_seconds();
    double frame_budget = (double)game_frame_seconds(game.settings.fps_limit);
    uint8_t fps_mode = game.settings.fps_limit;
    /* Frame budget (anti-spiral): late_streak counts consecutive LATE
       frames. prev_render_seconds is file scope (see above) so the
       render/pacing helper can update it. */
    static int late_streak = 0;
    /* Keep 30 FPS behavior at the existing 32/17 ms thresholds. For 60 FPS,
       scale the same hysteresis to its shorter frame budget. Uncapped mode
       retains the existing 30 FPS reference so AUTO does not thrash upward. */
    double adapt_up_seconds = adapt_up_for_budget(frame_budget);
    double adapt_down_seconds = adapt_down_for_budget(frame_budget);

    signal(SIGTERM, handle_terminate);
    signal(SIGINT, handle_terminate);
    signal(SIGQUIT, handle_terminate);

    while (!done) {
        if (terminate_requested) {
#ifdef MINENANO_AUTO_DEBUG
            /* The launcher can stop the process at any time; close the report
               as INCOMPLETE instead of losing it. */
            if (autodebug.active) autodebug_abort_external(&autodebug, &game);
#endif
            (void)game_save(&game);
            done = 1;
        }
        /* Budget policy: when the previous render overran its budget
           (render_seconds > frame_budget, or >33ms when uncapped, which has
           no budget), this frame is LATE and only load-bearing world
           sections stream; the discretionary distant fill (LOD slices,
           column relights) runs on time, plus every 4th consecutive late
           frame so the horizon and the lighting still converge instead of
           freezing. Skipping world sections on a perpetually late device
           would starve forward progress (the loading wall) instead of
           saving the frame, while the render itself is what is late.
           Physics is deliberately NOT capped: game_update costs ~0.01% of
           a frame, so capping it saves nothing and turns low FPS into slow
           motion. */
        int frame_late = 0;
        if (frame_budget > 0.0) {
            frame_late = (prev_render_seconds > frame_budget);
        } else {
            frame_late = (prev_render_seconds > 0.033);
        }
        if (frame_late) {
            ++late_streak;
        } else {
            late_streak = 0;
        }
        /* The common path streams everything; a late streak conserves the
           distant work except when late_streak hits 4, 8, 12... */
        game.stream_conserve = (frame_late && (late_streak % 4 != 0)) ? 1 : 0;
        const double frame_start = now_seconds();
        const double elapsed = frame_start - previous;
        double timeout = 0.016;
        if (frame_budget > 0.0) {
            const double remaining = frame_budget - elapsed;
            timeout = remaining > 0.0 ? remaining : 0.0;
        }
        if (timeout > 0.05) timeout = 0.05;

        struct pollfd poll_fds[MAX_INPUTS];
        for (int i = 0; i < input_count; ++i) {
            poll_fds[i].fd = input_fds[i];
            poll_fds[i].events = POLLIN;
            poll_fds[i].revents = 0;
        }
        (void)poll(poll_fds, (nfds_t)input_count, (int)(timeout * 1000.0));

        uint32_t pressed = 0;
        /* Measure the frame before consuming input: the L tap/hold machine
           needs this frame's dt, and it must be the same interval the rest of
           the loop uses. */
        const double now = now_seconds();
        float frame_dt = (float)(now - previous);
        previous = now;
        if (frame_dt > 0.25f) frame_dt = 0.25f;
        consume_events(poll_fds, input_fds, input_count, &input, frame_dt, &held,
                       &pressed);
#ifdef MINENANO_AUTO_DEBUG
        /* Autonomous path: the battery owns the frame from here. Physical
           input is not required and is otherwise ignored, except for the exit
           gesture, which stays wired so a human at the device can stop a run
           without pulling the battery — aborting still writes the partial
           report first. */
        if (autodebug.active) {
            if (pressed & INPUT_EXIT) {
                autodebug_abort_external(&autodebug, &game);
                done = 1;
            }
            const double autodebug_start = now_seconds();
            const int autodebug_done =
                autodebug_frame(&autodebug, &game, &fb, frame_dt);
            fbdev_present(&fb);
            /* The battery draws the frame itself; only the pacing is left, so
               the device does not spin at 100% for the whole battery. */
            prev_render_seconds = now_seconds() - autodebug_start;
            if (autodebug_done) done = 1;
            if (frame_budget > 0.0)
                sleep_seconds(frame_budget - (now_seconds() - frame_start));
            continue;
        }
#endif
        if (pressed & INPUT_EXIT) done = 1;

        /* Fixed-step simulation: a heavy frame loses frames, never physics.
           Streaming budget: while the window is still loading (!world_ready)
           every substep streams aggressively behind the loading screen; once
           gameplay is live one unit runs per frame (a world section OR a
           distant slice, world first — see game_load_progress), plus up to
           2 extra world sections while translating (the distant fill is
           already paused then, so the saved budget keeps a walking player
           ahead of the 40-section window shift instead of hitting the
           loading wall). Standing still keeps the single unit. */
        uint32_t edge = pressed;
        int substeps = 0;
        accumulator += frame_dt;
        while (accumulator >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
            game_update(&game, held, edge, FIXED_STEP);
            edge = 0;
            accumulator -= FIXED_STEP;
            ++substeps;
            if (!game.world_ready) {
                if (game_load_progress(&game) == WORLD_STEP_ERROR)
                    game_notify(&game, STATUS_LOAD_FAILED);
            }
            if (game.exit_requested) break;
        }
        if (substeps == 0 && !game.exit_requested) {
            /* Faster than the fixed step: feed the remainder so menu input and
               button edges stay responsive. */
            const float step = accumulator;
            accumulator = 0.0f;
            game_update(&game, held, edge, step);
        } else if (substeps >= MAX_SUBSTEPS) {
            accumulator = 0.0f;
        }
        /* Sound follows the SOUND setting: the game layer only stores the
           preference, the driver opens/closes here. set_enabled is a no-op
           when the state already matches, so this costs one branch. */
        minenano_audio_set_enabled(game.settings.sound);
        if (!game.exit_requested) {
            if (game.world_ready) {
                if (game_load_progress(&game) == WORLD_STEP_ERROR)
                    game_notify(&game, STATUS_LOAD_FAILED);
                /* Catch-up while translating: the distant fill is already
                   paused by game->moving, so spend the saved budget on the
                   world (up to 2 extra sections here, 3 total per frame). A
                   one-column shift needs 40 sections; at 1/frame a walking
                   player falls a full shift behind and hits the loading wall,
                   while standing still keeps the single unit (world or one
                   distant slice). world_window_progress is a cheap 25-column
                   scan with no I/O. */
                for (int catchup = 0;
                     catchup < 2 && game.moving &&
                     world_window_progress(game.world) == WORLD_STEP_PENDING;
                     ++catchup) {
                    if (game_load_progress(&game) == WORLD_STEP_ERROR) {
                        game_notify(&game, STATUS_LOAD_FAILED);
                        break;
                    }
                }
            } else if (substeps == 0) {
                /* Loading but faster than the fixed step: no substep ran, so
                   nothing streamed yet this frame. */
                if (game_load_progress(&game) == WORLD_STEP_ERROR)
                    game_notify(&game, STATUS_LOAD_FAILED);
            }
        }

        /* Performance overlay sample. `substeps` hitting the cap means the
           loop had to drop simulation work to keep up, which is the kind of
           stall an average frame time hides. */
        game_perf_sample(&game, frame_dt, substeps >= MAX_SUBSTEPS);

        if (fps_mode != game.settings.fps_limit) {
            fps_mode = game.settings.fps_limit;
            frame_budget = (double)game_frame_seconds(fps_mode);
            adapt_up_seconds = adapt_up_for_budget(frame_budget);
            adapt_down_seconds = adapt_down_for_budget(frame_budget);
            adapt.total = 0.0;
            adapt.samples = 0;
        }

        if (pressed & INPUT_SAVE)
            game_notify(&game, game_save(&game) ? STATUS_SAVED
                                                : STATUS_SAVE_FAILED);
        if (pressed & INPUT_LOAD) {
            const int load_ok = game_load(&game);
            if (load_ok) {
                /* Drain the requested window before the next frame so the
                   loaded pose is settled before gameplay resumes. Bounded, and
                   it stops on a storage error instead of retrying it to the
                   cap. */
                for (int i = 0; i < LOAD_DRAIN_STEP_LIMIT; ++i) {
                    const WorldStepResult step = game_load_progress(&game);
                    if (step == WORLD_STEP_READY || step == WORLD_STEP_ERROR)
                        break;
                }
            }
            game_notify(&game, load_ok ? STATUS_LOADED : STATUS_LOAD_FAILED);
        }
        if (game.exit_requested) {
            (void)game_save(&game);   /* drains dirty columns first */
            game_close_storage();
            done = 1;
        }

        /* Mix right before the render, the longest phase of the frame, so
           the queue is full when it starts and the voices this frame raised
           are already on their way. */
        minenano_audio_pump();
        render_and_pace(&fb, &game, &adapt, adapt_up_seconds,
                        adapt_down_seconds, frame_budget, frame_start);
    }

    (void)game_save(&game);
    (void)game_save_settings(&game);
    game_close_storage();
    for (int i = 0; i < input_count; ++i) close(input_fds[i]);
    game_free(&game);
    fbdev_close(&fb);
    minenano_audio_shutdown();
    voxel_renderer_shutdown();
    return 0;
}
