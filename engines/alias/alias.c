/*
 * alias — a retro console synth (NES, Game Boy, C64) for the OP-Z's synth tracks (bass, lead, arp, chord), in a 5 KB
 * slot.
 *
 *   P1        the wave, five zones, moving on inside: a pulse (0..95) from 50 % down to 6.25 % wide, halving every
 *             32 bytes (25 % at 32, 12.5 % at 64), a saw minus another one a width ahead, PolyBLEP band-limited. A
 *             4-bit sine (96..127, the Game Boy's wave channel: 32 steps of 16 levels from its peak), its thirds at 4,
 *             3 and 2 bits (the channel's volume shift, at one amplitude). A 4-bit wave (128..191): the NES triangle
 *             at 128 (from its peak, half the cycle down and half up), its fall shortening to one step of 32 at 184,
 *             a rising ramp held to 191. Noise (192..231): the 15-bit shift register (taps 0 and 1) clocked
 *             `noise_oct` - 3 .. + 3 octaves over the note, at most once a sample. Metal (232..255, 8 bytes each):
 *             the register's short loops, read at the note's pitch from bit tables: the NES's 31 and 93 steps, the
 *             Game Boy's 7-bit 127, each with two levels set for no DC and one loudness
 *   P2        the arpeggio: 0 off, then eight chords of 32 bytes, each a list of semitones over the note, and in each
 *             four patterns of 8 bytes: up, up over two octaves (the chord again 12 up, no note twice), ping-pong,
 *             ping-pong over two octaves. The root again at each note
 *   attack    0..63 the OS's attack index 0..76 (0.9 ms .. 6 s). 64..127 an instant attack and sample-rate
 *             reduction: the wave held from 44.1 kHz (64) down to about 710 Hz (127), exponential, before the
 *             envelope and gains. 128..255 an instant attack and a pitch sweep, down (128..191) or up (192..255), from
 *             2^`sweep_slow` to 2^`sweep_fast` octaves a second across each zone, held `sweep_range` semitones away
 *   decay     below its centre a pluck: the OS's decay index 1..99 squared, no sustain, the release the same index,
 *             above it a hold: full sustain, the release the OS's index 0..120 squared
 *   sustain   the arpeggio's rate: below its centre locked to the tempo (1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T,
 *             1/64, 1/64T), above it in frames of a 60 Hz console (8 frames .. 1 frame at 255, the classic)
 *   release   two halves, each from nothing at its first byte (squared): a vibrato (0..127, up to `vib_max`
 *             cents, after `vib_delay` ms, faded in over 186 ms, at `vib_rate` tenths of a hertz), a PWM (128..255: a
 *             triangle at `pwm_rate` tenths of a hertz moving P1 within its zone by up to half the zone, reflected at
 *             the zone's start: the pulse's width, the 4-bit wave's fall, the noise's clock, not the metal)
 *
 * The pitch moves once a block (1.45 ms: a NES moves it once a frame, 16.7 ms): the note's pitch from the host (its
 * glide kept), times 2 to the arpeggio's, the sweep's and the vibrato's semitones, held below Nyquist. The arpeggio
 * steps at the first block after its count rolls over: at most 1.45 ms late. The arpeggio, the sweep, the vibrato
 * and the sample-rate reduction restart at each note (not on a legato glide). Each voice keeps its own
 * noise register, running from note to note. From 5.5 kHz (F8) a pulse plays its fundamental alone, a sine in phase
 * with it at its amplitude ((2 / pi) sin(pi width)): its next partials are near or past Nyquist there, and its
 * PolyBLEP would run on most samples. The 4-bit wave, noise and metal cost the same at any pitch, and alias at the
 * top as the consoles' do.
 *
 * The host's ADSR (updated every block, stepped as TE's ep and analoga step theirs: coef x level + step, a straight
 * attack, one product a sample where opz_env_tick takes four), velocity, the track's gain, the key gain at the
 * sounding pitch (so a sweep up fades out past C9) and a gain per wave set the output, level and pan as TE's engines
 * apply them, the output's three products on 16 bits (mul16). The filter is the OS's (no flag 0x04).
 *
 * Loudness: each wave's gain puts it at TE's lead median at level 128 (K -28.1 for a line of sixteenths at velocity
 * 100 on lead): every pulse width, the 4-bit sine at each depth, the triangle, the saw and the centred noise within
 * 0.5 dB, the noise from 3.6 dB under (the darkest: its rumble weighs little in K) to 1.4 dB over (the brightest),
 * the metal loops within 0.7 dB.
 *
 * Size (`opz build`, version 5's code): 4,584 of the slot's 5,120 bytes. Three sample loops (an always-inline
 * kernel): the pulse, its fundamental at the top, and the stepped waves sharing one, which keeps the triangle and
 * saw in line and branches out to the sine, noise and metal (about 10 cycles a sample on noise, 500 bytes saved).
 * The per-block work is built for size.
 *
 * CPU (`opz cycles`, version 5's code, P1 forced with --define ALIAS_P1=<byte>, the attack with ALIAS_ATTACK, the
 * release with ALIAS_RELEASE): per voice, the pulses 92 over the cases at any width, 106 steady at C7 .. E8 (the
 * PolyBLEP on more samples) and a worst block of 116 there, the 4-bit sine 94, the triangle and saw 108, noise
 * 107 .. 119, metal 99 .. 102. The sample-rate reduction and the sweeps add nothing measurable (budget: target 150,
 * sustained 167, one block 188). `opz crashcheck --soak 1000000`: its costliest render 123, 101 on average.
 *
 * Rule 10 (dev/docs/engines.md: no load in a wrong path through a register that holds data): built with
 * -mspecld-anomaly and -mcsync-anomaly (plug.json cflags), no Q31 0.5 held in a register (the pulse's width and the
 * noise's level stay one below it), and no call in a sample loop (the PolyBLEP's residual in line, where the SDK's
 * out-of-line one kept the gains, the increment and the phase in pointer registers across each call and return).
 * render clears P0..P2 before it returns (the stepped loop's phase sits in P2), and the note's age is held at 2^24,
 * under every hazardous window. Version 5 checked on the device bench's trace (bfin-elf-run --trace-insn
 * --trace-register, `opz cycles --quick`, each wave, the sample-rate reduction, the sweep and the PWM forced): every
 * conditional branch replayed on its wrong side (0.6 .. 1.2 million a variant), no load through a register that
 * holds a value outside memory there, and no pointer register holding a value in the core MMR, system MMR, SPI2 or
 * SMC windows at any call or return. Every case's output the same bits as version 4's.
 */
#include "opz_dsp.h"
#include "opz_engine.h"
#include "opz_env.h"
#include "opz_tweak.h"

#define HALF_W 0x40000000u            /* between bytes 127 (0x3fbfbfbf) and 128 (0x40404040): a knob's two halves */
#define QUART_W 0x20000000u           /* between bytes 63 (0x1f9f9f9f) and 64 (0x20202020) */
#define U_SINE 24672u                 /* P1's zones on its word >> 15: byte 96 */
#define U_TRI 32896u                  /* byte 128 */
#define U_NOISE 49344u                /* byte 192 */
#define U_METAL 59624u                /* byte 232, its loops every 8 bytes (2056) */
#define NOISE_A 0x3fffffff            /* the noise's two levels, +-0.5 (never 0x40000000: rule 10) */
#define RAMP_SHIFT 18                 /* the vibrato's fade-in: 2^13 samples, 186 ms */
#define SEMI_Q16 65536
#define TOP_INC 0x20000000u           /* 5.5 kHz: from there a pulse plays its fundamental alone */
#define TWO_OVER_PI 0x517cc1b7
#define PCT_Q30 10737418              /* 1 % in Q30: the gains reach 200 % */

enum { K_PULSE, K_TOP, K_STEP };      /* the sample loops */
enum { S_TRI, S_SINE, S_NOISE, S_METAL };   /* the stepped waves, sharing one loop */

/* The register's short loops, bit k = step k, with their two levels (Q31, RMS 0.4, mean 0): the NES's from 1 (93
 * steps) and its other one (31), the Game Boy's 7-bit loop from 1 (127). */
typedef struct Loop {
    uint32_t bits[4];
    fract32 hi, lo;
    uint32_t len;
} Loop;
static const Loop k_loops[3] = {
    { { 0x68958737u, 0, 0, 0 }, 0x3192fde8, -887164630, 31 },
    { { 0x41008001u, 0x00492402u, 0x00824824u, 0 }, 0x70000000, -390451572, 93 },
    { { 0x278a1820u, 0x385f2b9au, 0xb1bdad92u, 0x3faa6774u }, 0x32cc6598, -865784027, 127 },
};

/* The 4-bit sine: 16 levels over 32 steps, from its peak (as the triangle starts). */
static const uint8_t k_sine[32] = { 15, 15, 14, 13, 12, 11, 10, 8, 7, 5, 4, 3, 2, 1, 0, 0,
                                    0, 0, 1, 2, 3, 4, 5, 7, 8, 10, 11, 12, 13, 14, 15, 15 };

/* The chords: the semitones of steps 1..3 in nibbles from the low one, the step count in the top nibble. */
static const uint16_t k_chords[8] = {
    0x200c, /* octave 0 12 */
    0x30c7, /* fifth  0 7 12 */
    0x3074, /* major  0 4 7 */
    0x3073, /* minor  0 3 7 */
    0x3075, /* sus4   0 5 7 */
    0x4b74, /* maj7   0 4 7 11 */
    0x4a73, /* min7   0 3 7 10 */
    0x3063, /* dim    0 3 6 */
};

/* The arpeggio's count per block, a step each time it rolls over 2^32: 2^32 x 64 / (735 x frames) for 8 frames down
 * to 1 of a 60 Hz console, and for the tempo-locked rates BPM x steps per beat x 103,884 (2^32 x 64 / 2,646,000, the
 * samples in a minute). */
static const uint32_t k_frames[8] = { 46747943u, 53426221u, 62330591u, 74796709u,
                                      93495887u, 124661182u, 186991773u, 373983547u };
static const uint8_t k_per_beat[8] = { 2, 3, 4, 6, 8, 12, 16, 24 };

typedef struct State {
    uint32_t phase;       /* the oscillator, Q32 turns (the noise: its clock) */
    uint32_t lfsr;        /* the noise register, 15 bits, never 0 */
    uint32_t arp_count;   /* the arpeggio's count, rolling over at each step */
    uint32_t lfo_phase;   /* release's triangle (vibrato or PWM), Q32 turns */
    uint32_t age;         /* samples since the note started, held at 2^24 (6 minutes: past any vibrato delay) */
    int32_t sweep;        /* the sweep's offset, semitones Q16 */
    uint32_t srr_count;   /* the sample-rate reduction's count: a new sample each time it rolls over */
    fract32 srr_hold;     /* the sample it holds */
    fract32 track_gain;   /* TE's gain for this track, from init */
    fract32 amp;          /* velocity x track gain, from onNoteOn */
    OpzGains gains;       /* level and pan, ramped per block */
    uint8_t arp_step;     /* the pattern's step sounding */
    uint8_t fresh;        /* set last by onNoteOn: render restarts the note's arpeggio, sweep, release and SRR */
} State;

_Static_assert(sizeof(State) <= OPZ_VOICE_STATE_BYTES, "the voice state must fit in OPZ_VOICE_STATE_BYTES");

static const ModuleCallbackInterface *s_cb;

/* Per-block work, built for size: the sample loops alone are built for speed (the lab's clang build ignores it). */
#if defined(__clang__)
#define PER_BLOCK __attribute__((noinline))
#else
#define PER_BLOCK __attribute__((noinline, optimize("Os")))
#endif

/* opz cycles --define ALIAS_P1=<byte> / ALIAS_ATTACK=<byte>: one wave or one attack zone on every case. */
#ifdef ALIAS_P1
#define P1_WORD(params) opz_param_from_byte(ALIAS_P1)
#else
#define P1_WORD(params) ((params)[OPZ_P_P1] & 0x7fffffffu)
#endif
#ifdef ALIAS_ATTACK
#define ATTACK_WORD(params) opz_param_from_byte(ALIAS_ATTACK)
#else
#define ATTACK_WORD(params) ((params)[OPZ_P_ATTACK] & 0x7fffffffu)
#endif
#ifdef ALIAS_RELEASE
#define RELEASE_WORD(params) opz_param_from_byte(ALIAS_RELEASE)
#else
#define RELEASE_WORD(params) ((params)[OPZ_P_RELEASE] & 0x7fffffffu)
#endif

/* a x b on their top 16 bits, Q31: one instruction on the Blackfin where opz_mul_q31 takes five. The output stage's
 * three products: a 4-bit or pulse wave, the envelope and the gains need no more (a -96 dB floor under a voice). */
static inline fract32 mul16(fract32 a, fract32 b)
{
#if defined(__bfin__)
    return __builtin_bfin_mult_fr1x32((short)(a >> 16), (short)(b >> 16));
#else
    return opz_sat32(((int64_t)(int16_t)(a >> 16) * (int16_t)(b >> 16)) * 2);
#endif
}

uint32_t initModule(uint32_t version, const ModuleCallbackInterface *cb, uint32_t *memRequest)
{
    (void)version;
    s_cb = cb;
    *memRequest = 0;
    return 1;
}

void init(void *state, uint32_t track, uint32_t arg2, void *mem, void *scratch)
{
    (void)arg2; (void)mem; (void)scratch;
    State *s = state;
    opz_clear(s, sizeof(State));
    s->track_gain = opz_track_gain(track);
    s->lfsr = 1;
}

void onNoteOn(int note, uint8_t velocity, void *state, const uint32_t *params)
{
    (void)note; (void)params;
    State *s = state;
    s->amp = opz_mul_q31(opz_velocity_q31(velocity), s->track_gain);
    s->gains.started = 0;
    __asm__ volatile("" ::: "memory");
    s->fresh = 1;
}

void onNoteOff(int note, void *state)
{
    (void)note; (void)state;
}

/* The envelope's knobs to the host's words (see the header), once a block. */
PER_BLOCK static void envelope(ADSR *env, const uint32_t *params)
{
    uint32_t aw = ATTACK_WORD(params), dw = params[OPZ_P_DECAY] & 0x7fffffffu;
    uint32_t ai = aw >= QUART_W ? 0 : ((aw >> 14) * 77u) >> 15;
    int hold = dw >= HALF_W;
    uint32_t f = ((hold ? dw - HALF_W : dw) >> 15) & 0x7fffu;
    f = (f * f) >> 15;
    uint32_t di = hold ? (f * 121u) >> 15 : 1u + ((f * 99u) >> 15);
    s_cb->updateParametersADSR(env, ai << 24, di << 24, hold ? 0x7fffffffu : 0, di << 24);
}

/* What a block's loop needs, worked out once a block. */
typedef struct Block {
    uint32_t inc, end, srr;
    int32_t slope;
    fract32 dl, dr;
    int32_t pwm;            /* release's PWM: P1's offset within its zone, Q16 of the zone */
    int kind, type;         /* the loop (K_*) and, for K_STEP, the wave (S_*) */
    uint32_t a, b;          /* the wave's own: see wave() */
    const Loop *loop;
} Block;

/* The semitones (Q16) the arpeggio, the sweep and the vibrato add to the note this block, release's PWM and the
 * sample-rate reduction, and moves them all on. */
PER_BLOCK static int32_t offsets(Block *b, State *s, const uint32_t *params)
{
    int32_t semis = 0;

    /* The arpeggio: this block's step of the pattern, then the count towards the next one. */
    uint32_t b2 = (params[OPZ_P_P2] & 0x7fffffffu) >> 23;
    if (b2) {
        uint32_t z = b2 - 1, chord = k_chords[(z >> 5) & 7], pat = (z >> 3) & 3;
        uint32_t n = chord >> 12;
        uint32_t dup = ((chord >> ((n - 2) << 2)) & 15u) == 12u;     /* the top note is the octave */
        uint32_t m = pat & 1 ? 2 * n - dup : n;                         /* notes over one or two octaves */
        uint32_t len = pat & 2 ? 2 * m - 2 : m;                         /* ping-pong: up, then down between */
        uint32_t k = s->arp_step;
        if (k >= len) k = 0;
        uint32_t j = k < m ? k : 2 * m - 2 - k;
        int32_t oct = 0;
        if (j >= n) {
            j = j - n + dup;
            oct = 12;
        }
        semis = ((int32_t)(j ? (chord >> ((j - 1) << 2)) & 15u : 0) + oct) << 16;
        uint32_t sw = params[OPZ_P_SUSTAIN] & 0x7fffffffu, add;
        if (sw >= HALF_W) {
            add = k_frames[((sw - HALF_W) >> 27) & 7];
        } else {
            int bpm = s_cb->sequencerGetValue(OPZ_SEQ_TEMPO);
            if (bpm < 20) bpm = 20;
            if (bpm > 400) bpm = 400;
            add = (uint32_t)bpm * k_per_beat[(sw >> 27) & 7] * 103884u;
        }
        uint32_t c = s->arp_count + add;
        if (c < add) k = k + 1 >= len ? 0 : k + 1;
        s->arp_count = c;
        s->arp_step = (uint8_t)k;
    }

    /* The attack's upper zones: the sample-rate reduction (64..127), the sweep (128..255), held within
     * sweep_range semitones. */
    int32_t sweep = s->sweep;
    uint32_t aw = ATTACK_WORD(params);
    b->srr = 0xffffffffu;
    if (aw >= HALF_W) {
        uint32_t z = aw - HALF_W;
        int32_t span = opz_tweak(OPZ_TWEAK_SWEEP_FAST) - opz_tweak(OPZ_TWEAK_SWEEP_SLOW);
        uint32_t m = opz_exp2_q16((int32_t)(((z & 0x1fffffffu) >> 13) * (uint32_t)span) - (span << 16));
        int32_t step = (int32_t)opz_mul_u32_shr16(m, 1141u << opz_tweak(OPZ_TWEAK_SWEEP_FAST));
        int32_t range = opz_tweak(OPZ_TWEAK_SWEEP_RANGE) * SEMI_Q16;
        if (z & 0x20000000u) {
            sweep += step;
            if (sweep > range) sweep = range;
        } else {
            sweep -= step;
            if (sweep < -range) sweep = -range;
        }
        s->sweep = sweep;
    } else if (aw >= QUART_W) {
        b->srr = (opz_exp2_q16(-(int32_t)(((aw - QUART_W) >> 13) * 6u)) << 16) - 1u;   /* 2^32 .. 2^26 a sample */
    }
    semis += sweep;

    /* Release: a half (vibrato, PWM) and the depth within it, squared. */
    uint32_t rw = RELEASE_WORD(params), age = s->age;
    int pwm = rw >= HALF_W;
    uint32_t rpos = (pwm ? rw - HALF_W : rw) << 1;
    fract32 depth = rpos > 0x7fffffffu ? OPZ_ONE : (fract32)rpos;
    depth = opz_mul_q31(depth, depth);
    b->pwm = 0;
    if (!pwm) {
        uint32_t delay = (uint32_t)opz_tweak(OPZ_TWEAK_VIB_DELAY) * 441u / 10u;
        if (age > delay) {
            uint32_t ramp = age - delay;
            fract32 in = ramp >= (1u << (31 - RAMP_SHIFT)) ? OPZ_ONE : (fract32)(ramp << RAMP_SHIFT);
            int32_t max = opz_tweak(OPZ_TWEAK_VIB_MAX) * 655;   /* cents to semitones Q16 */
            semis += opz_mul_q31(opz_mul_q31(opz_tri(s->lfo_phase), opz_mul_q31(depth, in)), max);
        }
        s->lfo_phase += (uint32_t)opz_tweak(OPZ_TWEAK_VIB_RATE) * 623306u;   /* tenths of a hertz, per block */
    } else {
        b->pwm = opz_mul_q31(opz_tri(s->lfo_phase), depth) >> 16;            /* +-32768: half P1's zone */
        s->lfo_phase += (uint32_t)opz_tweak(OPZ_TWEAK_PWM_RATE) * 623306u;
    }
    s->age = age >= 0x01000000u ? age : age + OPZ_BLOCK_FRAMES;
    return semis;
}

/* P1's zone and position to the block's loop and wave: b->kind, b->type, b->a, b->b, b->loop, the gain (Q30). */
PER_BLOCK static fract32 wave(Block *b, uint32_t w1)
{
    uint32_t u = w1 >> 15;
    b->a = 0;
    b->b = 0;
    b->loop = k_loops;
    if (u >= U_METAL) {
        uint32_t m = u - U_METAL;
        const Loop *l = &k_loops[m >= 4112u ? 2 : m >= 2056u ? 1 : 0];
        b->kind = K_STEP;
        b->type = S_METAL;
        b->loop = l;
        return opz_tweak(OPZ_TWEAK_G_METAL) * PCT_Q30;
    }
    /* The position within the zone (Q16), moved by release's PWM, reflected at the zone's start. */
    uint32_t start = 0, width = U_SINE, scale = 174082u;   /* the pulse's; scale = 2^32 / width */
    if (u >= U_NOISE) start = U_NOISE, width = U_METAL - U_NOISE, scale = 417798u;
    else if (u >= U_TRI) start = U_TRI, width = 14392u, scale = 298427u;   /* 128..184: the saw holds to 191 */
    else if (u >= U_SINE) start = U_SINE, width = U_TRI - U_SINE, scale = 522247u;
    uint32_t d = u - start;
    int32_t pos = (d >= width ? 65535 : (int32_t)((d * scale) >> 16)) + b->pwm;
    if (pos < 0) pos = -pos;
    if (pos > 65535) pos = 65535;
    if (u >= U_NOISE) {
        /* Noise: its clock noise_oct - 3 .. + 3 octaves over the note, at most a step a sample. */
        int32_t oct = ((opz_tweak(OPZ_TWEAK_NOISE_OCT) - 4) << 16) + pos * 6;
        b->kind = K_STEP;
        b->type = S_NOISE;
        b->inc = opz_mul_u32_shr16_sat(b->inc, opz_exp2_q16(oct)) << 1;
        b->slope = 0;
        return opz_tweak(OPZ_TWEAK_G_NOISE) * PCT_Q30;
    }
    if (u >= U_TRI) {
        /* The 4-bit wave: falls over f (half the cycle .. 1/32), rises over the rest. Their reciprocals (2^24 / the
         * length's top 16 bits, at least 2048: 16 bits each) packed in b. */
        uint32_t f = 0x80000000u - (uint32_t)pos * 30720u;
        b->kind = K_STEP;
        b->type = S_TRI;
        b->a = f;
        b->b = (opz_div_one_by(f >> 16) >> 7) | ((opz_div_one_by((0u - f) >> 16) >> 7) << 16);
        return opz_tweak(OPZ_TWEAK_G_TRI) * PCT_Q30;
    }
    if (u >= U_SINE) {
        /* The 4-bit sine: its bits dropped by the zone's thirds (shift 0, 1, 2) */
        b->kind = K_STEP;
        b->type = S_SINE;
        b->a = (uint32_t)(pos * 3) >> 16;
        return opz_tweak(OPZ_TWEAK_G_SINE) * PCT_Q30;
    }
    /* The pulse: 50 % .. 6.25 % (3 octaves), less one in 2^32 of a turn (25 % would be Q31 0.5: rule 10). Its gain
     * between the four widths' tweaks, by the octave. */
    int32_t oct = pos * 3;
    uint32_t duty = (opz_exp2_q16(-oct) << 15) - 1u;
    int i = oct >> 16;
    int32_t g0 = opz_tweak(OPZ_TWEAK_G_SQUARE + i), g1 = opz_tweak(OPZ_TWEAK_G_SQUARE + (i < 3 ? i + 1 : 3));
    fract32 gain = (g0 * 65536 + (g1 - g0) * (oct & 0xffff)) * (PCT_Q30 >> 16);
    if (b->inc < TOP_INC && b->end < TOP_INC) {
        b->kind = K_PULSE;
        b->a = duty;
        b->b = opz_saw_recip(b->inc);
    } else {   /* the fundamental, in phase with the pulse: its high part centred at 1 - width / 2 */
        b->kind = K_TOP;
        b->a = (duty >> 1) + 0x40000000u;
        b->b = (uint32_t)opz_mul_q31(opz_sine(duty >> 1), TWO_OVER_PI);
    }
    return gain;
}

/* The block's pitch (the host's, its glide kept, transposed by the offsets, held below Nyquist), wave and gains. */
PER_BLOCK static void prepare(Block *b, State *s, uint32_t pitch, int32_t pitchSlope, const uint32_t *params)
{
    int32_t semis = offsets(b, s, params);
    uint32_t mult = opz_exp2_q16(opz_mul_q31(semis, 0x0aaaaaab));          /* / 12: octaves */
    b->inc = opz_mul_u32_shr16_sat(pitch, mult);
    b->end = opz_mul_u32_shr16_sat(pitch + ((uint32_t)pitchSlope << 6), mult);
    b->slope = (int32_t)(b->end - b->inc) >> 6;
    fract32 key = opz_key_gain(b->inc);
    fract32 gain = wave(b, P1_WORD(params));
    fract32 amp = opz_shl_q31(opz_mul_q31(s->amp, gain), 1);
    opz_voice_gains(&s->gains, params, amp, key, &b->dl, &b->dr);
}

/* The SDK's band-limited saw (opz_saw, the same bits) with its PolyBLEP residual written in line: the SDK calls it
 * out of line, and each call and return there would cross the loop's gains and phase in pointer registers
 * (dev/docs/engines.md rule 10). */
__attribute__((always_inline)) static inline fract32 saw(uint32_t phase, uint32_t inc, uint32_t recip)
{
    int32_t y = (int32_t)(phase ^ 0x80000000u);
    if (__builtin_expect(phase + inc < 2u * inc, 0)) {
        if (phase < inc) {                                                  /* just after the wrap: t / dt */
            int32_t x = (int32_t)opz_mul_u32_shr16(phase, recip);
            y = opz_sub_q31(y, (int32_t)(2u * (uint32_t)x - 0x7fffffffu) - opz_mul_q31(x, x));
        } else {                                                            /* just before: (1 - t) / dt */
            int32_t x = (int32_t)opz_mul_u32_shr16(~phase, recip);
            y = opz_sub_q31(y, (int32_t)(0x7fffffffu - 2u * (uint32_t)x) + opz_mul_q31(x, x));
        }
    }
    return y;
}

/* One block of one loop (a constant at each call: three loops, the stepped waves sharing one). */
__attribute__((always_inline)) static inline void voice_block(fract32 *out, State *s, ADSR *env, const Block *b,
                                                              int kind)
{
    fract32 level = OPZ_ADSR_LEVEL(env), coef = OPZ_ADSR_COEF(env), step = OPZ_ADSR_STEP(env);
    fract32 gl = s->gains.l, gr = s->gains.r, dl = b->dl, dr = b->dr, hold = s->srr_hold;
    uint32_t p = s->phase, r = s->lfsr, inc = b->inc, wa = b->a, wb = b->b, srr = b->srr, sc = s->srr_count;
    int32_t slope = b->slope;
    int type = b->type;
    const Loop *l = b->loop;
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        fract32 x;
        if (kind == K_PULSE) {
            x = (saw(p, inc, wb) >> 1) - (saw(p + wa, inc, wb) >> 1);
        } else if (kind == K_TOP) {
            x = opz_mul_q31(opz_sine(p + wa), (fract32)wb);
        } else if (type == S_TRI) {
            uint32_t d = p < wa ? wa - p : p - wa, rec = p < wa ? wb & 0xffffu : wb >> 16;
            uint32_t lv = ((d >> 16) * rec) >> 20;
            x = (fract32)(((lv > 15u ? 15u : lv) << 28) - 0x78000000u);
        } else if (type == S_SINE) {
            uint32_t lv = (uint32_t)k_sine[p >> 27] >> wa;
            x = (fract32)((((lv << (wa + 1)) + (1u << wa)) - 16u) << 27);   /* zero-mean at every depth */
        } else if (type == S_NOISE) {
            if (p + inc < p) r = (r >> 1) | (((r ^ (r >> 1)) & 1u) << 14);
            x = (r & 1u) ? -NOISE_A : NOISE_A;
        } else {
            uint32_t k = ((p >> 16) * l->len) >> 16;
            x = (l->bits[k >> 5] >> (k & 31u)) & 1u ? l->hi : l->lo;
        }
        sc += srr;                                                           /* the sample-rate reduction */
        if (sc < srr) hold = x;
        fract32 y = mul16(hold, level);
        out[2 * i] = opz_add_q31(out[2 * i], mul16(y, gl));
        out[2 * i + 1] = opz_add_q31(out[2 * i + 1], mul16(y, gr));
        level = opz_ahd_tick(level, coef, step);   /* coef x level + step, as TE's ep and analoga: a straight attack */
        gl = opz_add_q31(gl, dl);
        gr = opz_add_q31(gr, dr);
        p += inc;
        inc += (uint32_t)slope;
    }
    OPZ_ADSR_LEVEL(env) = level;
    s->gains.l = gl;
    s->gains.r = gr;
    s->phase = p;
    s->lfsr = r;
    s->srr_count = sc;
    s->srr_hold = hold;
}

void render(fract32 *out, uint32_t pitch, int32_t pitchSlope, void *state, const uint32_t *params, ADSR *env)
{
    State *s = state;
    if (OPZ_ADSR_STAGE(env) == OPZ_STAGE_IDLE) return;

    envelope(env, params);

    if (s->fresh) {
        s->fresh = 0;
        s->phase = 0;
        s->arp_count = 0;
        s->arp_step = 0;
        s->lfo_phase = 0;
        s->age = 0;
        s->sweep = 0;
        s->srr_count = 0xffffffffu;   /* the first sample is taken at once */
    }

    Block b;
    prepare(&b, s, pitch, pitchSlope, params);
    if (b.kind == K_PULSE) voice_block(out, s, env, &b, K_PULSE);
    else if (b.kind == K_TOP) voice_block(out, s, env, &b, K_TOP);
    else voice_block(out, s, env, &b, K_STEP);
#if defined(__bfin__)
    /* The loops leave the phase and the gains in pointer registers: cleared before returning to the OS (rule 10). */
    __asm__ volatile("P0 = 0; P1 = 0; P2 = 0;" ::: "P0", "P1", "P2");
#endif
}

OPZ_EXPORTS_INSTRUMENT();
