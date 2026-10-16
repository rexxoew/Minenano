#include "audio.h"
#include "game.h"

#include <math.h>

/* 16 kHz mono 8-bit unsigned PCM. Every duration below derives from the
   rate, so the budget retunes itself if the rate ever moves again. The
   synthesis is platform-independent (pure fills into static buffers); only
   opening /dev/dsp and the write itself are Linux-specific, which is why
   the buffers and the fills live outside the #if below and the host tests
   can verify them on any target.
   Non-Linux builds without MINENANO_TESTING need none of this (their
   driver is a silent stub), so the tables are compiled out there instead
   of warning the build. */
#if defined(__linux__) || defined(MINENANO_TESTING)
#define MINENANO_AUDIO_RATE 16000

#define BREAK_SAMPLES (MINENANO_AUDIO_RATE / 10)
#define PLACE_SAMPLES (MINENANO_AUDIO_RATE * 3 / 50)
#define STEP_SAMPLES (MINENANO_AUDIO_RATE / 20)
#define HURT_SAMPLES (MINENANO_AUDIO_RATE * 13 / 100)
#define CRAFT_TONE_A (MINENANO_AUDIO_RATE * 7 / 100)
#define CRAFT_TONE_B (MINENANO_AUDIO_RATE * 9 / 100)
#define CRAFT_SAMPLES (CRAFT_TONE_A + CRAFT_TONE_B)
#define PICKUP_SAMPLES (MINENANO_AUDIO_RATE * 6 / 100)
#define EXPLODE_SAMPLES (MINENANO_AUDIO_RATE * 4 / 10)
#define SHOOT_SAMPLES (MINENANO_AUDIO_RATE / 20)
#define MOB_HURT_SAMPLES (MINENANO_AUDIO_RATE * 12 / 100)
#define SPLASH_SAMPLES (MINENANO_AUDIO_RATE / 4)
#define PORTAL_SAMPLES (MINENANO_AUDIO_RATE * 45 / 100)
#define FUSE_SAMPLES (MINENANO_AUDIO_RATE / 2)
/* Mob voices. The longest (moo, groan, wail) set the scratch size. */
#define PIG_SAMPLES (MINENANO_AUDIO_RATE * 24 / 100)
#define COW_SAMPLES (MINENANO_AUDIO_RATE * 60 / 100)
#define SHEEP_SAMPLES (MINENANO_AUDIO_RATE * 45 / 100)
#define CHICKEN_SAMPLES (MINENANO_AUDIO_RATE * 20 / 100)
#define ZOMBIE_SAMPLES (MINENANO_AUDIO_RATE * 60 / 100)
#define SKELETON_SAMPLES (MINENANO_AUDIO_RATE * 22 / 100)
#define SPIDER_SAMPLES (MINENANO_AUDIO_RATE * 28 / 100)
#define GHAST_SAMPLES (MINENANO_AUDIO_RATE * 60 / 100)
#define PIGMAN_SAMPLES (MINENANO_AUDIO_RATE * 30 / 100)
#define SLIME_SAMPLES (MINENANO_AUDIO_RATE * 12 / 100)

/* The distance-scaled write stages through a stack temp; it must fit the
   longest baked buffer. The static asserts below pin that. */
#define AUDIO_VOICE_SCRATCH COW_SAMPLES
_Static_assert(BREAK_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits break");
_Static_assert(PLACE_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits place");
_Static_assert(STEP_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits step");
_Static_assert(HURT_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits hurt");
_Static_assert(CRAFT_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits craft");
_Static_assert(PICKUP_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits pickup");
_Static_assert(EXPLODE_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits explode");
_Static_assert(SHOOT_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits shoot");
_Static_assert(MOB_HURT_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits hurt");
_Static_assert(SPLASH_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits splash");
_Static_assert(PORTAL_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits portal");
_Static_assert(FUSE_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits fuse");
_Static_assert(ZOMBIE_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits groan");
_Static_assert(GHAST_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits wail");
_Static_assert(SHEEP_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits bleat");

static unsigned char s_break[BREAK_SAMPLES];
static unsigned char s_place[PLACE_SAMPLES];
static unsigned char s_step[STEP_SAMPLES];
static unsigned char s_hurt[HURT_SAMPLES];
static unsigned char s_craft[CRAFT_SAMPLES];
static unsigned char s_pickup[PICKUP_SAMPLES];
static unsigned char s_explode[EXPLODE_SAMPLES];
static unsigned char s_shoot[SHOOT_SAMPLES];
static unsigned char s_mob_hurt[MOB_HURT_SAMPLES];
/* Material variants of break and step. Same sample budget and same event
   table; the fill frequency and brightness change, which is what a small
   beeper can honestly say about timber vs sand vs foliage. */
static unsigned char s_break_stone[BREAK_SAMPLES];
static unsigned char s_break_wood[BREAK_SAMPLES];
static unsigned char s_break_sand[BREAK_SAMPLES];
static unsigned char s_break_grass[BREAK_SAMPLES];
static unsigned char s_step_stone[STEP_SAMPLES];
static unsigned char s_step_wood[STEP_SAMPLES];
static unsigned char s_step_sand[STEP_SAMPLES];
static unsigned char s_step_grass[STEP_SAMPLES];
/* 16 kHz voices: splash, portal, fuse. Same static treatment. */
static unsigned char s_splash[SPLASH_SAMPLES];
static unsigned char s_portal[PORTAL_SAMPLES];
static unsigned char s_fuse[FUSE_SAMPLES];
/* Mob voices: every kind its own call. */
static unsigned char s_pig[PIG_SAMPLES];
static unsigned char s_cow[COW_SAMPLES];
static unsigned char s_sheep[SHEEP_SAMPLES];
static unsigned char s_chicken[CHICKEN_SAMPLES];
static unsigned char s_zombie[ZOMBIE_SAMPLES];
static unsigned char s_skeleton[SKELETON_SAMPLES];
static unsigned char s_spider[SPIDER_SAMPLES];
static unsigned char s_ghast[GHAST_SAMPLES];
static unsigned char s_pigman[PIGMAN_SAMPLES];
static unsigned char s_slime[SLIME_SAMPLES];

static unsigned char *const s_buffers[MINENANO_SOUND_COUNT] = {
    s_break, s_place, s_step, s_hurt, s_craft, s_pickup,
    s_break_stone, s_break_wood, s_break_sand, s_break_grass,
    s_step_stone, s_step_wood, s_step_sand, s_step_grass,
    s_explode, s_shoot, s_mob_hurt,
    s_splash, s_portal, s_fuse,
    s_pig, s_cow, s_sheep, s_chicken, s_zombie, s_skeleton, s_spider,
    s_ghast, s_pigman, s_slime
};

static const int s_lengths[MINENANO_SOUND_COUNT] = {
    BREAK_SAMPLES, PLACE_SAMPLES, STEP_SAMPLES, HURT_SAMPLES, CRAFT_SAMPLES,
    PICKUP_SAMPLES,
    BREAK_SAMPLES, BREAK_SAMPLES, BREAK_SAMPLES, BREAK_SAMPLES,
    STEP_SAMPLES, STEP_SAMPLES, STEP_SAMPLES, STEP_SAMPLES,
    EXPLODE_SAMPLES, SHOOT_SAMPLES, MOB_HURT_SAMPLES,
    SPLASH_SAMPLES, PORTAL_SAMPLES, FUSE_SAMPLES,
    PIG_SAMPLES, COW_SAMPLES, SHEEP_SAMPLES, CHICKEN_SAMPLES, ZOMBIE_SAMPLES,
    SKELETON_SAMPLES, SPIDER_SAMPLES, GHAST_SAMPLES, PIGMAN_SAMPLES,
    SLIME_SAMPLES
};

/* Shared envelope: exponential-style decay (decay_percent of the peak gone
   by the end, or a swell when rise is set), a 16-sample attack, and a
   16-sample release so the first and last bytes are exactly 128 — no
   clicks when one voice follows another on a single output. */
static float audio_envelope(int i, int count, int decay_percent, int rise) {
    const float frac =
        count > 1 ? (float)i / (float)(count - 1) : 0.0f;
    float env;
    if (rise) {
        env = frac;
    } else {
        env = 1.0f - (float)decay_percent * frac / 100.0f;
        if (env < 0.0f) env = 0.0f;
    }
    if (i < 16) {
        const float attack = (float)i / 16.0f;
        if (attack < env) env = attack;
    }
    if (count - 1 - i < 16) {
        const float release = (float)(count - 1 - i) / 16.0f;
        if (release < env) env = release;
    }
    return env;
}

static unsigned char audio_quantize(float level) {
    if (level > 120.0f) level = 120.0f;
    else if (level < -120.0f) level = -120.0f;
    return (unsigned char)(128 + (int)level);
}

/* Harmonic tone: fundamental plus 2nd/3rd partials (bright 0-100), a
   linear frequency glide (glide_percent, 100 = steady) and the shared
   envelope. Deterministic: phase starts at zero every fill, so the same
   buffer bakes the same bytes on every boot. */
static void audio_fill_voice(unsigned char *samples, int count, unsigned hz,
                             int amplitude, int bright, int glide_percent,
                             int decay_percent) {
    const float rate = (float)MINENANO_AUDIO_RATE;
    const float bright01 = (float)bright / 100.0f;
    const float glide = (float)glide_percent / 100.0f;
    const float norm = 1.0f + 0.53f * bright01;
    const float base = hz > 0u ? (float)hz / rate : 0.0f;
    float phase = 0.0f;
    for (int i = 0; i < count; ++i) {
        const float frac =
            count > 1 ? (float)i / (float)(count - 1) : 0.0f;
        phase += base * (1.0f + (glide - 1.0f) * frac);
        const float p1 = phase * 6.2831853f;
        float s = sinf(p1) + bright01 * (0.35f * sinf(2.0f * p1 + 0.7f) +
                                         0.18f * sinf(3.0f * p1 + 1.3f));
        s /= norm;
        samples[i] = audio_quantize((float)amplitude *
                                    audio_envelope(i, count, decay_percent, 0) * s);
    }
}

/* Filtered noise from a fixed-seed LCG: identical bytes every boot, no
   rand(), no heap. smooth is the one-pole coefficient (small = low rumble,
   large = bright hiss). */
static void audio_fill_noise(unsigned char *samples, int count, int amplitude,
                             float smooth, int decay_percent, int rise) {
    uint32_t rng = 0xC0FFEEu;
    float lp = 0.0f;
    for (int i = 0; i < count; ++i) {
        rng = rng * 1664525u + 1013904223u;
        const float white = (float)(rng >> 9) / 8388607.0f - 0.5f;
        lp += (white - lp) * smooth;
        samples[i] = audio_quantize((float)amplitude * 2.0f * lp *
                                    audio_envelope(i, count, decay_percent, rise));
    }
}

/* Adds noise over an already-filled buffer (the blast is a low tone plus a
   noise burst, baked in two passes so no staging buffer is needed). */
static void audio_add_noise(unsigned char *samples, int count, int amplitude,
                            float smooth, int decay_percent) {
    uint32_t rng = 0xB1A57u;
    float lp = 0.0f;
    for (int i = 0; i < count; ++i) {
        rng = rng * 1664525u + 1013904223u;
        const float white = (float)(rng >> 9) / 8388607.0f - 0.5f;
        lp += (white - lp) * smooth;
        const float mixed = (float)((int)samples[i] - 128) +
                            (float)amplitude * 2.0f * lp *
                                audio_envelope(i, count, decay_percent, 0);
        samples[i] = audio_quantize(mixed);
    }
}

/* An animal call: a harmonic voice with vibrato (vib_hz, vib_percent of the
   pitch), a pitch glide, and `syllables` gated bursts (1 = one continuous
   call; 2-3 = an oink's grunts, a cluck's pecks). Each syllable gets its own
   attack and release so the gaps are clean silence, never clicks. */
static void audio_fill_call(unsigned char *samples, int count, unsigned hz,
                            int amplitude, int bright, int glide_percent,
                            int decay_percent, float vib_hz, int vib_percent,
                            int syllables) {
    const float rate = (float)MINENANO_AUDIO_RATE;
    const float bright01 = (float)bright / 100.0f;
    const float glide = (float)glide_percent / 100.0f;
    const float norm = 1.0f + 0.53f * bright01;
    const float base = (float)hz / rate;
    const float depth = (float)vib_percent / 100.0f;
    if (syllables < 1) syllables = 1;
    const int span = count / syllables;
    float phase = 0.0f;
    for (int i = 0; i < count; ++i) {
        const float frac = count > 1 ? (float)i / (float)(count - 1) : 0.0f;
        const float vib =
            1.0f + depth * sinf(6.2831853f * vib_hz * (float)i / rate);
        phase += base * (1.0f + (glide - 1.0f) * frac) * vib;
        const float p1 = phase * 6.2831853f;
        float v = sinf(p1) + bright01 * (0.35f * sinf(2.0f * p1 + 0.7f) +
                                         0.18f * sinf(3.0f * p1 + 1.3f));
        v /= norm;
        /* Syllable gate: 70 % voiced, 30 % gap, per syllable. */
        float gate = 1.0f;
        if (syllables > 1) {
            const int local = i % span;
            const int voiced = span * 7 / 10;
            gate = local < voiced ? audio_envelope(local, voiced, 30, 0) : 0.0f;
        }
        samples[i] = audio_quantize((float)amplitude * gate *
                                    audio_envelope(i, count, decay_percent, 0) *
                                    v);
    }
}

/* A rattle or chitter: noise chopped into `bursts` clicks. */
static void audio_fill_rattle(unsigned char *samples, int count, int amplitude,
                              float smooth, int bursts) {
    uint32_t rng = 0x5EEDu + (uint32_t)bursts;
    float lp = 0.0f;
    const int span = count / (bursts > 0 ? bursts : 1);
    for (int i = 0; i < count; ++i) {
        rng = rng * 1664525u + 1013904223u;
        const float white = (float)(rng >> 9) / 8388607.0f - 0.5f;
        lp += (white - lp) * smooth;
        const int local = i % span;
        const int voiced = span / 2;
        const float gate =
            local < voiced ? audio_envelope(local, voiced, 70, 0) : 0.0f;
        samples[i] = audio_quantize((float)amplitude * 2.0f * lp * gate *
                                    audio_envelope(i, count, 20, 0));
    }
}

static int s_filled = 0;
static void audio_fill_all(void) {
    if (s_filled) return;
    s_filled = 1;
    audio_fill_voice(s_break, BREAK_SAMPLES, 160u, 46, 55, 85, 65);
    audio_fill_voice(s_place, PLACE_SAMPLES, 880u, 44, 40, 100, 60);
    audio_fill_voice(s_step, STEP_SAMPLES, 180u, 42, 45, 90, 70);
    audio_fill_voice(s_hurt, HURT_SAMPLES, 140u, 50, 50, 65, 55);
    audio_fill_voice(s_craft, CRAFT_TONE_A, 523u, 44, 45, 100, 45);
    audio_fill_voice(s_craft + CRAFT_TONE_A, CRAFT_TONE_B, 784u, 44, 45, 100, 45);
    audio_fill_voice(s_pickup, PICKUP_SAMPLES, 1320u, 40, 50, 150, 60);
    /* Material variants: stone cracks lowest, timber thuds mid, sand hisses
       high and dry, foliage rustles highest. */
    audio_fill_voice(s_break_stone, BREAK_SAMPLES, 110u, 50, 60, 80, 60);
    audio_fill_voice(s_break_wood, BREAK_SAMPLES, 240u, 46, 50, 85, 60);
    audio_fill_voice(s_break_sand, BREAK_SAMPLES, 620u, 34, 30, 90, 75);
    audio_fill_voice(s_break_grass, BREAK_SAMPLES, 900u, 32, 35, 95, 75);
    audio_fill_voice(s_step_stone, STEP_SAMPLES, 150u, 42, 50, 90, 70);
    audio_fill_voice(s_step_wood, STEP_SAMPLES, 300u, 42, 50, 90, 70);
    audio_fill_voice(s_step_sand, STEP_SAMPLES, 560u, 34, 30, 90, 75);
    audio_fill_voice(s_step_grass, STEP_SAMPLES, 780u, 32, 35, 95, 75);
    /* Blast: a falling low tone with a rumble burst over it. Bowstring: a
       sharp falling twang. Struck mob: a lower, duller hurt than the
       player's own. */
    audio_fill_voice(s_explode, EXPLODE_SAMPLES, 55u, 34, 30, 70, 70);
    audio_add_noise(s_explode, EXPLODE_SAMPLES, 40, 0.05f, 80);
    audio_fill_voice(s_shoot, SHOOT_SAMPLES, 1250u, 44, 55, 40, 80);
    audio_fill_voice(s_mob_hurt, MOB_HURT_SAMPLES, 220u, 46, 45, 68, 60);
    /* Splash: bright noise that dies fast. Portal: a rising shimmer.
       Fuse: a swelling hiss that the blast cuts off. */
    audio_fill_noise(s_splash, SPLASH_SAMPLES, 50, 0.30f, 85, 0);
    audio_fill_voice(s_portal, PORTAL_SAMPLES, 180u, 44, 70, 400, 35);
    audio_fill_noise(s_fuse, FUSE_SAMPLES, 44, 0.65f, 0, 1);
    /* Mob voices, original syntheses in the era's spirit (no samples):
       oink = two nasal grunts falling; moo = a long low call that sags;
       baa = a bleat, fast vibrato; cluck = three short high pecks; groan
       = a slow low moan with a rough edge; rattle = dry bone clicks;
       spider = a hissing chitter; ghast = a high falling wail; pigman = a
       short rough grunt; slime = a low wet squish. */
    audio_fill_call(s_pig, PIG_SAMPLES, 290u, 46, 75, 82, 20, 0.0f, 0, 2);
    audio_fill_call(s_cow, COW_SAMPLES, 150u, 50, 60, 82, 45, 4.5f, 3, 1);
    audio_fill_call(s_sheep, SHEEP_SAMPLES, 420u, 42, 55, 92, 40, 11.0f, 7, 1);
    audio_fill_call(s_chicken, CHICKEN_SAMPLES, 1050u, 36, 40, 75, 20, 0.0f,
                    0, 3);
    audio_fill_call(s_zombie, ZOMBIE_SAMPLES, 95u, 48, 85, 80, 35, 3.0f, 8, 1);
    audio_add_noise(s_zombie, ZOMBIE_SAMPLES, 10, 0.08f, 40);
    audio_fill_rattle(s_skeleton, SKELETON_SAMPLES, 46, 0.70f, 5);
    audio_fill_rattle(s_spider, SPIDER_SAMPLES, 34, 0.45f, 7);
    audio_fill_call(s_ghast, GHAST_SAMPLES, 720u, 38, 30, 55, 50, 6.0f, 4, 1);
    audio_fill_call(s_pigman, PIGMAN_SAMPLES, 170u, 48, 80, 72, 40, 0.0f, 0,
                    1);
    audio_add_noise(s_pigman, PIGMAN_SAMPLES, 12, 0.10f, 60);
    audio_fill_call(s_slime, SLIME_SAMPLES, 85u, 46, 20, 150, 70, 0.0f, 0, 1);
    audio_add_noise(s_slime, SLIME_SAMPLES, 16, 0.12f, 80);
}

#endif /* defined(__linux__) || defined(MINENANO_TESTING) */

#if defined(__linux__)

#include <fcntl.h>
#include <unistd.h>

static int s_fd = -1;
static int s_probed = 0;
static int s_enabled = 0;

static void audio_open(void) {
    if (s_fd >= 0) return;
    const int fd = open("/dev/dsp", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    audio_fill_all();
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

/* Same event at reduced volume (0-255, 255 = full): the distance model.
   Scales the baked buffer into a stack temp, so no per-volume storage and
   no change to the tables above. Best-effort like the rest: short writes
   are ignored, exactly as minenano_audio_event already does. */
void minenano_audio_event_vol(int sound, unsigned vol) {
    if (s_fd < 0 || sound < 0 || sound >= MINENANO_SOUND_COUNT) return;
    if (vol >= 255u) {
        minenano_audio_event(sound);
        return;
    }
    if (vol == 0u) return;
    unsigned char tmp[AUDIO_VOICE_SCRATCH];
    const int n = s_lengths[sound];
    if (n > (int)sizeof(tmp)) return;
    for (int i = 0; i < n; ++i) {
        const int centered = (int)s_buffers[sound][i] - 128;
        tmp[i] = (unsigned char)(128 + centered * (int)vol / 255);
    }
    (void)write(s_fd, tmp, (size_t)n);
}

int minenano_audio_available(void) {
    return s_fd >= 0;
}

#else

void minenano_audio_init(void) {}
void minenano_audio_shutdown(void) {}
void minenano_audio_set_enabled(int enabled) { (void)enabled; }
void minenano_audio_event(int sound) { (void)sound; }
void minenano_audio_event_vol(int sound, unsigned vol) {
    (void)sound;
    (void)vol;
}
int minenano_audio_available(void) { return 0; }

#endif

#ifdef MINENANO_TESTING

/* Host verification of the baked voices: lengths, determinism, edges and
   headroom, without any device. Shipping builds never define
   MINENANO_TESTING, so none of this ships. */
int minenano_audio_test_rate(void) {
    return MINENANO_AUDIO_RATE;
}

void minenano_audio_test_fill(void) {
    audio_fill_all();
}

int minenano_audio_test_len(int sound) {
    if (sound < 0 || sound >= MINENANO_SOUND_COUNT) return -1;
    return s_lengths[sound];
}

const unsigned char *minenano_audio_test_data(int sound) {
    if (sound < 0 || sound >= MINENANO_SOUND_COUNT) return 0;
    audio_fill_all();
    return s_buffers[sound];
}

#endif
