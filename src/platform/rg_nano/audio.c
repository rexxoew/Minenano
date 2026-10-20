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
/* Frente 1 action voices: a two-bite chew, three low gulps, a chest lid and a
   door creak. Short enough to sit under the 8-voice mix with ambience. */
#define EAT_SAMPLES (MINENANO_AUDIO_RATE * 22 / 100)
#define DRINK_SAMPLES (MINENANO_AUDIO_RATE * 30 / 100)
#define CHEST_SAMPLES (MINENANO_AUDIO_RATE * 26 / 100)
#define DOOR_SAMPLES (MINENANO_AUDIO_RATE * 34 / 100)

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
_Static_assert(EAT_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits eat");
_Static_assert(DRINK_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits drink");
_Static_assert(CHEST_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits chest");
_Static_assert(DOOR_SAMPLES <= AUDIO_VOICE_SCRATCH, "scratch fits door");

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
/* Frente 1 action voices. */
static unsigned char s_eat[EAT_SAMPLES];
static unsigned char s_drink[DRINK_SAMPLES];
static unsigned char s_chest[CHEST_SAMPLES];
static unsigned char s_door[DOOR_SAMPLES];

static unsigned char *const s_buffers[MINENANO_SOUND_COUNT] = {
    s_break, s_place, s_step, s_hurt, s_craft, s_pickup,
    s_break_stone, s_break_wood, s_break_sand, s_break_grass,
    s_step_stone, s_step_wood, s_step_sand, s_step_grass,
    s_explode, s_shoot, s_mob_hurt,
    s_splash, s_portal, s_fuse,
    s_pig, s_cow, s_sheep, s_chicken, s_zombie, s_skeleton, s_spider,
    s_ghast, s_pigman, s_slime,
    s_eat, s_drink, s_chest, s_door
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
    SLIME_SAMPLES,
    EAT_SAMPLES, DRINK_SAMPLES, CHEST_SAMPLES, DOOR_SAMPLES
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
    /* The generic step is a soft scuff (a low knock under a little grit),
       not a beep: footsteps are the most frequent sound in the game. */
    audio_fill_voice(s_step, STEP_SAMPLES, 170u, 24, 35, 90, 75);
    audio_add_noise(s_step, STEP_SAMPLES, 26, 0.30f, 85);
    audio_fill_voice(s_hurt, HURT_SAMPLES, 140u, 50, 50, 65, 55);
    audio_fill_voice(s_craft, CRAFT_TONE_A, 523u, 44, 45, 100, 45);
    audio_fill_voice(s_craft + CRAFT_TONE_A, CRAFT_TONE_B, 784u, 44, 45, 100, 45);
    audio_fill_voice(s_pickup, PICKUP_SAMPLES, 1320u, 40, 50, 150, 60);
    /* Material variants. The era's dig and step sounds are textured noise,
       not notes, so these are noise-led: stone is a gritty crack over a low
       knock, timber a hollow thunk with a little splinter, sand a dry hiss
       and foliage a bright rustle. Tones alone read as a beeper. */
    audio_fill_voice(s_break_stone, BREAK_SAMPLES, 110u, 26, 60, 80, 70);
    audio_add_noise(s_break_stone, BREAK_SAMPLES, 42, 0.35f, 85);
    audio_fill_voice(s_break_wood, BREAK_SAMPLES, 230u, 36, 40, 80, 75);
    audio_add_noise(s_break_wood, BREAK_SAMPLES, 22, 0.12f, 85);
    audio_fill_noise(s_break_sand, BREAK_SAMPLES, 46, 0.55f, 70, 0);
    audio_fill_noise(s_break_grass, BREAK_SAMPLES, 42, 0.78f, 80, 0);
    audio_fill_voice(s_step_stone, STEP_SAMPLES, 140u, 20, 50, 85, 80);
    audio_add_noise(s_step_stone, STEP_SAMPLES, 32, 0.40f, 85);
    audio_fill_voice(s_step_wood, STEP_SAMPLES, 280u, 30, 40, 85, 80);
    audio_add_noise(s_step_wood, STEP_SAMPLES, 16, 0.15f, 85);
    audio_fill_noise(s_step_sand, STEP_SAMPLES, 36, 0.60f, 75, 0);
    audio_fill_noise(s_step_grass, STEP_SAMPLES, 32, 0.80f, 80, 0);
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
    /* Frente 1 action voices. Eating is dry chewing (broadband clicks), a
       drink is three low gulps, and the chest lid / door are short wooden
       creaks with grit, so the four verbs no longer share PLACE's tone. */
    audio_fill_rattle(s_eat, EAT_SAMPLES, 48, 0.62f, 4);
    /* Three gulps: a low, damped thump per swallow. The one-pole smooth is
       high enough (0.22) that the bursts actually move the level; 0.10 left
       the voice under the shelf's audibility floor. */
    audio_fill_rattle(s_drink, DRINK_SAMPLES, 62, 0.22f, 3);
    audio_add_noise(s_drink, DRINK_SAMPLES, 10, 0.12f, 70);
    audio_fill_voice(s_chest, CHEST_SAMPLES, 130u, 30, 20, 75, 55);
    audio_add_noise(s_chest, CHEST_SAMPLES, 14, 0.10f, 80);
    audio_fill_voice(s_door, DOOR_SAMPLES, 95u, 30, 18, 55, 45);
    audio_add_noise(s_door, DOOR_SAMPLES, 12, 0.12f, 75);
}

/* ------------------------------------------------------------------------- */
/* Voice mixer                                                               */
/* ------------------------------------------------------------------------- */
/* Events start voices; the frame loop pumps the mix into the device. Before
   the mixer every event was its own write(), so a footstep queued behind a
   break played after it instead of with it, and a burst of events stacked a
   second of latency into the driver. Mixing overlaps them the way the era's
   sound engine does and keeps the queue short and steady.
   Positions are 16.16 fixed point so a device that refuses 16 kHz (OSS
   emulation that only offers 44.1/48 kHz) still plays at the right pitch:
   the step is the baked rate over the device rate. */
#define AUDIO_VOICE_LIMIT 8

typedef struct {
    const unsigned char *data;
    int len;
    uint32_t pos;   /* 16.16 */
    int vol;        /* 0-256 */
} AudioVoice;

static AudioVoice s_voices[AUDIO_VOICE_LIMIT];
static uint32_t s_mix_step = 1u << 16;

static void audio_voice_start(int sound, unsigned vol) {
    if (sound < 0 || sound >= MINENANO_SOUND_COUNT || vol == 0u) return;
    audio_fill_all();
    int pick = -1;
    /* A free voice first; otherwise steal the one nearest its end, which is
       the one the ear will miss least. */
    uint32_t best_left = 0xffffffffu;
    for (int i = 0; i < AUDIO_VOICE_LIMIT; ++i) {
        const AudioVoice *v = &s_voices[i];
        if (!v->data) {
            pick = i;
            break;
        }
        const uint32_t end = (uint32_t)v->len << 16;
        const uint32_t left = end > v->pos ? end - v->pos : 0u;
        if (left < best_left) {
            best_left = left;
            pick = i;
        }
    }
    AudioVoice *v = &s_voices[pick];
    v->data = s_buffers[sound];
    v->len = s_lengths[sound];
    v->pos = 0;
    v->vol = vol >= 255u ? 256 : (int)vol;
}

/* Mixes n mono samples into out as signed levels (-127..127). Returns the
   number of voices that were live when the call began. A soft knee above
   96 keeps a pile-up (explosion + hurt + break) from hard-clipping. */
static int audio_mix_levels(int *out, int n) {
    int live = 0;
    for (int i = 0; i < n; ++i) out[i] = 0;
    for (int k = 0; k < AUDIO_VOICE_LIMIT; ++k) {
        AudioVoice *v = &s_voices[k];
        if (!v->data) continue;
        ++live;
        const uint32_t end = (uint32_t)v->len << 16;
        for (int i = 0; i < n && v->pos < end; ++i) {
            const int s = (int)v->data[v->pos >> 16] - 128;
            out[i] += (s * v->vol) >> 8;
            v->pos += s_mix_step;
        }
        if (v->pos >= end) v->data = 0;
    }
    for (int i = 0; i < n; ++i) {
        int s = out[i];
        const int mag = s < 0 ? -s : s;
        if (mag > 96) {
            int knee = 96 + (mag - 96) / 3;
            if (knee > 127) knee = 127;
            s = s < 0 ? -knee : knee;
        }
        out[i] = s;
    }
    return live;
}

#endif /* defined(__linux__) || defined(MINENANO_TESTING) */

#if defined(__linux__)

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>
#include <unistd.h>

static int s_fd = -1;
static int s_probed = 0;
static int s_enabled = 0;
/* Negotiated output: OSS opens at 8 kHz U8 mono unless told otherwise, which
   is why the unconfigured driver played every voice an octave low and twice
   as long. The ioctls ask for the baked format; whatever the device answers
   is what the mixer then writes. */
static int s_rate = MINENANO_AUDIO_RATE;
static int s_s16 = 0;
static int s_stereo = 0;
/* 1 when GETOSPACE works and the frame loop paces the queue; 0 falls back to
   the old direct write per event (still mixed one event at a time). */
static int s_paced = 0;

/* Queue the pump keeps in the device, in device frames. ~100 ms covers a
   15 FPS frame with margin, so a slow frame never underruns into a click,
   while a new event still starts within about one frame of being raised. */
static int audio_target_frames(void) { return s_rate / 10; }
#define AUDIO_PUMP_MAX 4096

static void audio_open(void) {
    if (s_fd >= 0) return;
    const int fd = open("/dev/dsp", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    audio_fill_all();
    /* 8 fragments of 1 KiB: a short hardware queue (the pump never fills
       more than ~100 ms of it anyway). Must precede the format calls. */
    int frag = (8 << 16) | 10;
    (void)ioctl(fd, SNDCTL_DSP_SETFRAGMENT, &frag);
    int fmt = AFMT_U8;
    if (ioctl(fd, SNDCTL_DSP_SETFMT, &fmt) < 0) fmt = AFMT_U8;
    if (fmt != AFMT_U8) {
        fmt = AFMT_S16_LE;
        if (ioctl(fd, SNDCTL_DSP_SETFMT, &fmt) < 0 || fmt != AFMT_S16_LE) {
            close(fd);
            return;
        }
    }
    s_s16 = fmt == AFMT_S16_LE;
    int channels = 1;
    if (ioctl(fd, SNDCTL_DSP_CHANNELS, &channels) < 0) channels = 1;
    s_stereo = channels == 2;
    if (channels != 1 && channels != 2) {
        close(fd);
        return;
    }
    int rate = MINENANO_AUDIO_RATE;
    if (ioctl(fd, SNDCTL_DSP_SPEED, &rate) < 0 || rate < 4000 ||
        rate > 192000)
        rate = 8000;   /* OSS's documented default when SPEED is refused */
    s_rate = rate;
    s_mix_step = (uint32_t)(((uint64_t)MINENANO_AUDIO_RATE << 16) /
                            (uint64_t)rate);
    audio_buf_info info;
    s_paced = ioctl(fd, SNDCTL_DSP_GETOSPACE, &info) == 0 &&
              info.fragsize > 0 && info.fragstotal > 0;
    for (int i = 0; i < AUDIO_VOICE_LIMIT; ++i) s_voices[i].data = 0;
    s_fd = fd;
}

static void audio_close(void) {
    if (s_fd >= 0) close(s_fd);
    s_fd = -1;
    for (int i = 0; i < AUDIO_VOICE_LIMIT; ++i) s_voices[i].data = 0;
}

/* Mixes `frames` device frames and writes them. Short writes are dropped
   like every other best-effort path here: the next pump re-measures. */
static void audio_write_mix(int frames) {
    static int levels[AUDIO_PUMP_MAX];
    static unsigned char bytes[AUDIO_PUMP_MAX * 4];
    if (frames > AUDIO_PUMP_MAX) frames = AUDIO_PUMP_MAX;
    if (frames <= 0) return;
    (void)audio_mix_levels(levels, frames);
    const int per = (s_s16 ? 2 : 1) * (s_stereo ? 2 : 1);
    int o = 0;
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < (s_stereo ? 2 : 1); ++c) {
            if (s_s16) {
                const int v = levels[i] * 256;
                bytes[o++] = (unsigned char)(v & 0xff);
                bytes[o++] = (unsigned char)((v >> 8) & 0xff);
            } else {
                bytes[o++] = (unsigned char)(128 + levels[i]);
            }
        }
    }
    (void)write(s_fd, bytes, (size_t)(frames * per));
}

void minenano_audio_init(void) {
    if (s_probed) return;
    s_probed = 1;
    /* The device is only opened through set_enabled: init alone never
       touches /dev/dsp, so the setting (on by default since the mixer
       landed) is what decides. */
}

void minenano_audio_set_enabled(int enabled) {
    if ((enabled ? 1 : 0) == s_enabled && (!enabled || s_fd >= 0)) return;
    s_enabled = enabled ? 1 : 0;
    if (s_enabled) audio_open();
    else audio_close();
}

void minenano_audio_shutdown(void) {
    audio_close();
    s_enabled = 0;
}

/* Same event at reduced volume (0-255, 255 = full): the distance model. */
void minenano_audio_event_vol(int sound, unsigned vol) {
    if (s_fd < 0 || sound < 0 || sound >= MINENANO_SOUND_COUNT) return;
    if (vol == 0u) return;
    audio_voice_start(sound, vol);
    /* Unpaced fallback: no queue measurement, so flush this voice now the
       way the driver always did. */
    if (!s_paced) {
        const int frames =
            (int)(((uint64_t)s_lengths[sound] << 16) / s_mix_step);
        audio_write_mix(frames);
    }
}

void minenano_audio_event(int sound) {
    minenano_audio_event_vol(sound, 255u);
}

/* Once per frame: top the device queue back up to the target with the live
   mix (silence when nothing plays, so the latency stays constant). */
void minenano_audio_pump(void) {
    if (s_fd < 0 || !s_paced) return;
    audio_buf_info info;
    if (ioctl(s_fd, SNDCTL_DSP_GETOSPACE, &info) < 0) return;
    const int frame_bytes = (s_s16 ? 2 : 1) * (s_stereo ? 2 : 1);
    const int queued =
        (info.fragstotal * info.fragsize - info.bytes) / frame_bytes;
    int want = audio_target_frames() - queued;
    const int room = info.bytes / frame_bytes;
    if (want > room) want = room;
    audio_write_mix(want);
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
void minenano_audio_pump(void) {}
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

/* The mixer without a device: start a voice and pull levels out of it. */
void minenano_audio_test_start(int sound, unsigned vol) {
    audio_voice_start(sound, vol);
}

int minenano_audio_test_mix(int *levels, int n) {
    return audio_mix_levels(levels, n);
}

int minenano_audio_test_voice_limit(void) {
    return AUDIO_VOICE_LIMIT;
}

#endif
