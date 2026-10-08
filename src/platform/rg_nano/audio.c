#include "audio.h"
#include "game.h"

#if defined(__linux__)

#include <fcntl.h>
#include <unistd.h>

#define MINENANO_AUDIO_RATE 8000

#define BREAK_SAMPLES (MINENANO_AUDIO_RATE / 10)
#define PLACE_SAMPLES (MINENANO_AUDIO_RATE * 3 / 50)
#define STEP_SAMPLES (MINENANO_AUDIO_RATE / 20)
#define HURT_SAMPLES (MINENANO_AUDIO_RATE * 13 / 100)
#define CRAFT_TONE_A (MINENANO_AUDIO_RATE * 7 / 100)
#define CRAFT_TONE_B (MINENANO_AUDIO_RATE * 9 / 100)
#define CRAFT_SAMPLES (CRAFT_TONE_A + CRAFT_TONE_B)
#define PICKUP_SAMPLES (MINENANO_AUDIO_RATE * 6 / 100)

static unsigned char s_break[BREAK_SAMPLES];
static unsigned char s_place[PLACE_SAMPLES];
static unsigned char s_step[STEP_SAMPLES];
static unsigned char s_hurt[HURT_SAMPLES];
static unsigned char s_craft[CRAFT_SAMPLES];
static unsigned char s_pickup[PICKUP_SAMPLES];
/* Material variants of break and step. Same sample budget and same event
   table; only the fill frequency changes, which is the whole of what a
   square-wave beeper can honestly say about timber vs sand vs foliage. */
static unsigned char s_break_stone[BREAK_SAMPLES];
static unsigned char s_break_wood[BREAK_SAMPLES];
static unsigned char s_break_sand[BREAK_SAMPLES];
static unsigned char s_break_grass[BREAK_SAMPLES];
static unsigned char s_step_stone[STEP_SAMPLES];
static unsigned char s_step_wood[STEP_SAMPLES];
static unsigned char s_step_sand[STEP_SAMPLES];
static unsigned char s_step_grass[STEP_SAMPLES];

static unsigned char *const s_buffers[MINENANO_SOUND_COUNT] = {
    s_break, s_place, s_step, s_hurt, s_craft, s_pickup,
    s_break_stone, s_break_wood, s_break_sand, s_break_grass,
    s_step_stone, s_step_wood, s_step_sand, s_step_grass
};

static const int s_lengths[MINENANO_SOUND_COUNT] = {
    BREAK_SAMPLES, PLACE_SAMPLES, STEP_SAMPLES, HURT_SAMPLES, CRAFT_SAMPLES,
    PICKUP_SAMPLES,
    BREAK_SAMPLES, BREAK_SAMPLES, BREAK_SAMPLES, BREAK_SAMPLES,
    STEP_SAMPLES, STEP_SAMPLES, STEP_SAMPLES, STEP_SAMPLES
};

static int s_fd = -1;
static int s_probed = 0;
static int s_enabled = 0;

static void audio_fill_tone(unsigned char *samples, int count, unsigned hz,
                            int amplitude) {
    unsigned period = MINENANO_AUDIO_RATE / hz;
    if (period < 2) period = 2;
    const unsigned half = period / 2;
    for (int i = 0; i < count; ++i) {
        int level = (unsigned)i % period < half ? amplitude : -amplitude;
        if (i < 8) level = level * i / 8;
        if (count - 1 - i < 8) level = level * (count - 1 - i) / 8;
        samples[i] = (unsigned char)(128 + level);
    }
}

static void audio_open(void) {
    if (s_fd >= 0) return;
    const int fd = open("/dev/dsp", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;

    audio_fill_tone(s_break, BREAK_SAMPLES, 160u, 48);
    audio_fill_tone(s_place, PLACE_SAMPLES, 880u, 48);
    audio_fill_tone(s_step, STEP_SAMPLES, 180u, 48);
    audio_fill_tone(s_hurt, HURT_SAMPLES, 140u, 48);
    audio_fill_tone(s_craft, CRAFT_TONE_A, 523u, 48);
    audio_fill_tone(s_craft + CRAFT_TONE_A, CRAFT_TONE_B, 784u, 48);
    audio_fill_tone(s_pickup, PICKUP_SAMPLES, 1320u, 40);
    /* Material variants: stone cracks lowest, timber thuds mid, sand hisses
       high and dry, foliage rustles highest. */
    audio_fill_tone(s_break_stone, BREAK_SAMPLES, 110u, 52);
    audio_fill_tone(s_break_wood, BREAK_SAMPLES, 240u, 48);
    audio_fill_tone(s_break_sand, BREAK_SAMPLES, 620u, 36);
    audio_fill_tone(s_break_grass, BREAK_SAMPLES, 900u, 32);
    audio_fill_tone(s_step_stone, STEP_SAMPLES, 150u, 44);
    audio_fill_tone(s_step_wood, STEP_SAMPLES, 300u, 44);
    audio_fill_tone(s_step_sand, STEP_SAMPLES, 560u, 36);
    audio_fill_tone(s_step_grass, STEP_SAMPLES, 780u, 34);

    s_fd = fd;
}

static void audio_close(void) {
    if (s_fd >= 0) close(s_fd);
    s_fd = -1;
}

void minenano_audio_init(void) {
    if (s_probed) return;
    s_probed = 1;
    /* Silent by default: the device is only opened through set_enabled, so
       a fresh boot never bleeps before the player opts in. */
}

void minenano_audio_set_enabled(int enabled) {
    s_enabled = enabled ? 1 : 0;
    if (s_enabled) audio_open();
    else audio_close();
}

void minenano_audio_shutdown(void) {
    audio_close();
}

void minenano_audio_event(int sound) {
    if (s_fd < 0 || sound < 0 || sound >= MINENANO_SOUND_COUNT) return;
    (void)write(s_fd, s_buffers[sound], (size_t)s_lengths[sound]);
}

int minenano_audio_available(void) {
    return s_fd >= 0;
}

#else

void minenano_audio_init(void) {}
void minenano_audio_shutdown(void) {}
void minenano_audio_set_enabled(int enabled) { (void)enabled; }
void minenano_audio_event(int sound) { (void)sound; }
int minenano_audio_available(void) { return 0; }

#endif
