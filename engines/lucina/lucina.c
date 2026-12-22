/*
 * lucina — an 80s DCO polysynth voice with a bucket-brigade chorus, for the OP-Z's synth tracks (bass, lead, arp,
 * chord).
 *
 *   P1        wave    0..85: a saw, a pulse fading in under it (gentle PWM); 85..170: the saw fading out, the PWM
 *                     deepening; 170..255: the PWM pulse with a square sub-oscillator an octave down fading in. Every
 *                     setting at the loudness of the saw alone.
 *   P2        env     how far the envelope opens the low-pass: 0 .. 7 octaves above the filter knob
 *   filter    0..128  the 4-pole low-pass's cutoff, as the OS's own knob: 25 Hz (0), 1 kHz (64), open from about 112;
 *                     128..255 a one-pole high-pass rising from 15 Hz to 1.2 kHz, the low-pass open (plug flag 0x04:
 *                     the OS skips its track filter, so the filter page, its step locks and its LFO play this one)
 *   resonance         the low-pass's feedback, self-oscillating at the top
 *   pan       chorus  0..128: dry (0) .. chorus I fully in (128, the knob's centre); 128..192 chorus I to II;
 *                     192..255 chorus II to I+II. The voice itself is not panned (as supasaw's width).
 *
 * The voice: a DCO (one phase, a saw, a pulse made of the saw minus itself shifted by the pulse width, a square sub
 * that flips on every other wrap), a one-pole high-pass, a 4-pole low-pass (four one-pole stages, the last one fed
 * back through a soft clip), the host's ADSR, and the chorus, the envelope and the output gains last.
 *
 * Band-limiting: the oscillator is written naive in a branch-free loop, then each wrap of the two saws gets a
 * two-sample PolyBLEP. The wraps are found per block, never per sample (one reciprocal, one exact period, then one
 * compare per wrap), so the cost grows only by a few cycles per wrap with the pitch. The sub's edges sit on the saw's
 * wraps and share their correction. Past Nyquist the oscillator is silent.
 *
 * The filter: four one-pole stages y += g (x - y), each fed the average of its input and the previous one (a zero at
 * Nyquist: the loop can't ring there, and the resonance holds up at high cutoffs), g = 1 - e^-w from the cutoff in
 * octaves (the knob, half key tracking around C4, the envelope times P2), computed once per block and ramped across
 * it. The fourth stage is fed back through x - x^3 / 3, so the loop is bounded whatever the knobs: every stage stays
 * within a third of full scale. The feedback is scaled by the cutoff (k = 4.8 r / (1 + 1.3 g), from this filter's
 * measured self-oscillation threshold), so the top of the resonance knob self-oscillates evenly from 50 Hz to 13 kHz.
 * Half the level the feedback takes off the passband is given back at the input.
 *
 * The chorus: one delay line per voice in its state, at a quarter of the sample rate (a 4-sample average in, a
 * linear read out, as a BBD's band-limited path), read at a triangle-swept delay: left = dry + wet, right = dry - wet
 * (equal power at every mix). Chorus I 0.51 Hz and II 0.86 Hz sweep 1.66..5.35 ms, I+II 9.75 Hz sweeps 3.3..3.7 ms
 * (published measurements of the 1982 polysynths' chorus). The chorus is linear, so a delay line per voice sums to
 * the one chorus of the voices' mix; each voice's sweep runs free. The envelope comes after it: a voice ends silent,
 * delay line included.
 *
 * All per-sample maths is 16 x 16 multiplies (one Blackfin instruction) on Q31 audio and saturating adds, in seven
 * hardware loops with no branch inside: the DCO, the PolyBLEP (a counted loop, one pass per wrap), the filters (two
 * builds: with the high-pass, or without it below byte 129 of the filter knob, where the OS's DC blocker does its
 * job), the envelope (four builds by stage, stepped per 4 samples), and the chorus and output (per group of
 * 4 samples: the chorus read, the gains x the envelope at its two ends; per sample the dry, the ramped wet and gains,
 * the two adds into out).
 * The filter's output and the dry are each averaged with the sample before: two zeros at Nyquist, which take the
 * PolyBLEP's residue down (a saw's non-harmonic content -51 dB at C5, -42 dB at G7; open, the top octave loses
 * 2.4 dB at 8 kHz). The scratch is on the stack (480 bytes at most: `opz crashcheck`).
 *
 * Loudness: at level 128 each track's presets sit within 0.6 dB of TE's synths' median (K-weighted, dev/docs/host.md);
 * one voice never passes -7.6 dBFS (level 255, velocity 127, any knobs: a host fuzz of 4 million blocks).
 *
 * CPU (`opz cycles`): 113 cycles per sample per voice across P1 and P2, 124 at the top of the keyboard and with 19 voices
 * high up, worst block 133; with the high-pass on (the filter knob past 128, forced with --define LUCINA_FORCE_HP) worst
 * mean 135, worst block 145 (budget: target 150, sustained 167, one block 188). Version 2 (120, 131, 141) multiplied
 * registers' high halves in place (mulhl, mulhh: one instruction, as gater) and walked the PolyBLEP with a pointer.
 * Version 3 runs the output's left and right, and the gains, on both multipliers at once (LUCINA_NO_ASM: the C they
 * match). All three render the same bits. The PolyBLEP costs a few cycles per wrap, so the pulse and the sub fade out
 * over the saw from 5.5 to 7.8 kHz (only three harmonics are left there), and the DCO is silent past Nyquist.
 *
 * Built with -mspecld-anomaly and -mcsync-anomaly (plug.json cflags, dev/docs/engines.md rule 10).
 */
#include "opz_dsp.h"
#include "opz_engine.h"
#include "opz_env.h"

/* ---- constants ------------------------------------------------------------------------------------------------ */

#define WAVE_ROWS 25                    /* P1 table rows, 8 per zone */
#define PWM_RATE  4674794u              /* the PWM sweep: 0.75 Hz, Q32 turns per block */
#define P_MID     32896                 /* opz_param_u16 of byte 128 */
#define TOP_FADE  536870912u            /* 2^29: the pulse and the sub start fading (5.5 kHz) */
#define TOP_GONE  759250125u            /* 2^29.5: they are gone (7.8 kHz) */
                                        /* 158217 = 2^31 / ((TOP_GONE - TOP_FADE) >> 14) */

/* Filter: cutoff in octaves above 25 Hz, Q16. The knob as the OS's: byte / 12 octaves (u16 x 21.25). */
#define OCT_PER_U16  21                 /* 21.25: the .25 added as u16 >> 2 */
#define OCT_MAX      607308             /* 15.4 kHz */
#define OCT_MIN      (-131072)          /* 6.25 Hz */
#define OCT_C4       1612374            /* log2 of C4's increment, Q16: the key tracking's pivot */
#define ENV_OCT_MAX  (7 << 16)          /* P2 at 255: the envelope opens 7 octaves */
#define W_LOG2E      86214u             /* 2 pi 25 / 44100 x log2 e, Q24 */
#define HP_W_MIN     70                 /* the high-pass at 15 Hz: g ~ w, Q15 */
#define HP_OCTS      414306             /* 15 Hz .. 1.2 kHz: 6.32 octaves, Q16 */

/* Chorus, per 4-sample group: sweep rates (Q32 turns) and delays (quarter-rate samples, Q8). */
#define CH_RATE_1    199847
#define CH_RATE_2    336196
#define CH_RATE_12   3798270
#define CH_CENTRE_1  9893
#define CH_DEPTH_1   5207
#define CH_CENTRE_12 9878
#define CH_DEPTH_12  564
#define RING         64                 /* 5.8 ms at a quarter rate: the longest delay (59) plus its read */
#define DRY_DIP      9598               /* 1 - 1/sqrt 2, Q15: the dry at full chorus */
#define WET_FULL     23170              /* 1/sqrt 2, Q15 */

/* Output: OUT_GAIN (Q15) after the envelope, then x 2^OUT_SHIFT. Sets lucina's loudness at TE's median on the
 * track at level 128 (dev/docs/host.md, measured in this engine's README notes). */
#define OUT_GAIN  23655
#define OUT_SHIFT 3

/*
 * P1's wave tables (computed offline, see the header): per row the saw-term gain a1 (the saw plus the pulse's own
 * saw), the shifted saw's gain a2 (minus the pulse), the sub's gain a3, all Q15 of full scale, and the PWM's sweep
 * depth (Q16 turns). The gains keep every mix at the rms of the saw alone at 0.2 of full scale, the PWM's average
 * included.
 */
static const int16_t k_a1[WAVE_ROWS] = { 6554, 6211, 5928, 5699, 5510, 5355, 5224, 5114, 5019, 4960, 4899, 4833, 4761,
                                         4680, 4586, 4471, 4327, 4283, 4160, 3976, 3756, 3520, 3284, 3059, 2848 };
static const int16_t k_a2[WAVE_ROWS] = { 0, -690, -1186, -1554, -1837, -2059, -2239, -2386, -2510, -2645, -2799, -2974,
                                         -3174, -3404, -3669, -3974, -4327, -4283, -4160, -3976, -3756, -3520, -3284,
                                         -3059, -2848 };
static const int16_t k_a3[WAVE_ROWS] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 535, 1040, 1491, 1878, 2200,
                                         2463, 2676, 2848 };
static const int16_t k_pwd[WAVE_ROWS] = { 9830, 9830, 9830, 9830, 9830, 9830, 9830, 9830, 9830, 12042, 14254, 16466,
                                           18678, 20890, 23101, 25313, 27525, 27525, 27525, 27525, 27525, 27525,
                                           27525, 27525, 27525 };

/* The feedback that self-oscillates the loop at 1.2 x its threshold, by the low-pass coefficient (0, 4096 .. 32768,
 * Q15), as k / 8 in Q15: the threshold is 4.0 to 1 kHz, 4.6 around 5 kHz, 3.0 at 13 kHz (the fed-back average's
 * half-sample delay), measured by bisection on this code. */
static const int16_t k_kmax[9] = { 19661, 20076, 21205, 22602, 22766, 22345, 19605, 14819, 14819 };

/* ---- per-voice state: the host does not clear it between notes, init() does ------------------------------------ */
typedef struct State {
    uint32_t phase;             /* the DCO, Q32 turns */
    uint32_t width;             /* the pulse's shift (the second saw's phase minus the first's), Q32 turns */
    uint32_t pwm_phase;         /* the PWM sweep */
    uint32_t ch_phase;          /* the chorus sweep */
    int32_t sub;                /* the sub's state: 1 high, -1 low */
    fract32 hp;                 /* the high-pass's low-pass memory */
    fract32 x0;                 /* the low-pass's feedback and output: its fourth stage, one back, averaged */
    fract32 y[4];               /* the low-pass's four stages */
    fract32 g;                  /* the low-pass coefficient where the last block ended, Q31 */
    fract32 wet;                /* the chorus output at the last group's end, Q31 */
    int32_t blast;              /* the filter's last output sample, Q15 */
    fract32 gd, gw;             /* the output gains of the dry and the wet, Q31, ramped per group */
    fract32 track_gain;         /* TE's gain for this track, from init */
    fract32 amp;                /* velocity x track gain, from onNoteOn */
    uint8_t write;              /* the chorus ring's next slot */
    uint8_t fresh;              /* a note started: reset the per-note states on its first block */
    uint8_t pad[2];
    int16_t ring[RING];         /* the chorus delay line, Q15, at a quarter of the sample rate */
} State;

_Static_assert(sizeof(State) <= OPZ_VOICE_STATE_BYTES, "the voice state must fit in OPZ_VOICE_STATE_BYTES");

static const ModuleCallbackInterface *s_cb;

uint32_t initModule(uint32_t version, const ModuleCallbackInterface *cb, uint32_t *memRequest)
{
    (void)version;
    s_cb = cb;
    *memRequest = 0;
    return 1;
}

/* Clear the state (it holds the previous plug's bytes); the sweeps start at scattered phases per track. */
void init(void *state, uint32_t track, uint32_t arg2, void *mem, void *scratch)
{
    (void)arg2; (void)mem; (void)scratch;
    State *s = state;
    opz_clear(s, sizeof(State));
    s->track_gain = opz_track_gain(track);
    s->width = 0x80000000u;
    s->sub = 1;
    s->pwm_phase = track * 0x9e3779b9u;
    s->ch_phase = track * 0x7f4a7c15u;
    s->fresh = 1;
}

/* Velocity x the track's gain, then the flag render resets the note's states on (stored last: render may run in
 * between, and then plays the previous note's states one more block). Never a frequency (legato skips this). */
void onNoteOn(int note, uint8_t velocity, void *state, const uint32_t *params)
{
    (void)note; (void)params;
    State *s = state;
    s->amp = opz_mul_q31(opz_velocity_q31(velocity), s->track_gain);
    __asm__ volatile("" ::: "memory");
    s->fresh = 1;
}

void onNoteOff(int note, void *state)
{
    (void)note; (void)state;
}

/* 16 x 16 -> 32 fractional multiply, one Blackfin instruction (-1 x -1 saturates), the same bits on the host. */
#if defined(__bfin__)
static inline fract32 mul16(int32_t a, int32_t b) { return __builtin_bfin_mult_fr1x32((fract16)a, (fract16)b); }
#else
static inline fract32 mul16(int32_t a, int32_t b)
{
    int32_t p = (int32_t)(fract16)a * (fract16)b;
    return p == 0x40000000 ? INT32_MAX : p * 2;
}
#endif

/*
 * mul16(a >> 16, b) and mul16(a >> 16, b >> 16) without the shifts: the Blackfin multiplies a register's high half
 * directly (one instruction, as gater). The same bits on the host.
 */
#if defined(__bfin__)
static inline fract32 mulhl(int32_t a, int32_t b)
{
    fract32 r;
    __asm__("%0 = %1.H * %2.L;" : "=d"(r) : "d"(a), "d"(b));
    return r;
}
static inline fract32 mulhh(int32_t a, int32_t b)
{
    fract32 r;
    __asm__("%0 = %1.H * %2.H;" : "=d"(r) : "d"(a), "d"(b));
    return r;
}
#else
static inline fract32 mulhl(int32_t a, int32_t b) { return mul16(a >> 16, b); }
static inline fract32 mulhh(int32_t a, int32_t b) { return mul16(a >> 16, b >> 16); }
#endif

static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

/* x << n of a signed value, in unsigned arithmetic (defined for negatives). */
static inline int32_t shl(int32_t x, int n) { return (int32_t)((uint32_t)x << n); }

/* Two 16-bit values in one word (lo in the low half), and both halves added (wrapping). */
static inline int32_t pack2(int32_t lo, int32_t hi)
{
    return (int32_t)(((uint32_t)hi << 16) | ((uint32_t)lo & 0xffff));
}
#if defined(__bfin__) && !defined(LUCINA_NO_ASM)
static inline int32_t add2w(int32_t a, int32_t b)
{
    int32_t r;
    __asm__("%0 = %1 +|+ %2;" : "=d"(r) : "d"(a), "d"(b));
    return r;
}
/* Half values of g (Q15, two in a word) x e, each x 4 and saturated: the two gains at an envelope level. */
static inline int32_t gains_at(int32_t g, int32_t e)
{
    int32_t r;
    __asm__("R1 = %1.H * %2.L, R0 = %1.L * %2.L;\n\tR0 = R0 << 2 (S);\n\tR1 = R1 << 2 (S);\n\t%0 = PACK(R1.H, R0.H);"
            : "=d"(r) : "d"(g), "d"(e) : "R0", "R1", "A0", "A1", "ASTAT");
    return r;
}
/* (b - a) / 4, both halves (gains, never negative: the difference fits). */
static inline int32_t quarter2(int32_t a, int32_t b)
{
    int32_t r;
    __asm__("%0 = %2 -|- %1;\n\t%0 = %0 >>> 2 (V);" : "=&d"(r) : "d"(a), "d"(b) : "ASTAT");
    return r;
}
#endif

/* Per-block helpers kept out of line: each is called a few times per block, inlined they cost the slot's room. */
__attribute__((noinline)) static uint32_t exp2_q16(int32_t x) { return opz_exp2_q16(x); }
__attribute__((noinline)) static uint32_t one_by(uint32_t n) { return opz_div_one_by(n); }
__attribute__((noinline)) static uint32_t mul_shr16(uint32_t a, uint32_t b) { return opz_mul_u32_shr16(a, b); }

/* ---- the oscillator ------------------------------------------------------------------------------------------- */

/* The naive DCO into buf: a1 x saw(p) + a2 x saw(p + width) + the sub, a square at half the pitch (+-sa). The saws
 * run as their values (phase + 2^31: a sample is the value's top half), the sub as its own phase at half the pitch,
 * whose top bit flips exactly on p's wraps (inc is even: psub = (p - (p & 1)) / 2 + 2^31 x the sub's sign, exact).
 * Returns psub at the block's end. inc below 2^31. */
__attribute__((noinline)) static uint32_t dco_block(fract32 *buf, uint32_t v1, uint32_t inc, uint32_t v2, uint32_t inc2,
                                                    int32_t a1, int32_t a2, uint32_t psub, int32_t sa)
{
    uint32_t half = inc >> 1;
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        int32_t m = (int32_t)psub >> 31;                       /* -1 while the sub is low */
        buf[i] = opz_add_q31(opz_add_q31(mul16((int32_t)v1 >> 16, a1), mul16((int32_t)v2 >> 16, a2)), (sa ^ m) - m);
        v1 += inc;
        v2 += inc2;
        psub += half;
    }
    return psub;
}

/*
 * The PolyBLEP of one saw on the block's naive samples: every wrap of a phase that starts the block at p0 and moves
 * by inc (2^16 <= inc < 2^31) takes h (Q15, half the drop) x x^2 off the sample before it and adds h x (1 - x)^2 to
 * the one after, x the post sample's phase in increments. The gains alternate h0, h1 from the first wrap whose
 * post sample is in the block (or is the block's first); buf[-1] and buf[64] must exist (guards). The first wrap
 * from a quotient (an estimate a few steps
 * finish), the next ones one exact period of P or P + 1 samples later (rem = 2^32 - P inc): one compare each.
 */
__attribute__((noinline)) static void blep_wraps(fract32 *buf, uint32_t p0, uint32_t inc, int32_t h0, int32_t h1)
{
    if (!(h0 | h1)) return;
    /* the wraps whose post sample is 0..64: one before the block if p0 < inc, then p's wraps over 64 increments */
    uint32_t end = p0 + (inc << 6);
    int32_t n = (int32_t)((inc >> 26) + (end < p0)) + (p0 < inc);
    if (n <= 0) return;
    int sh = 15 - opz_norm32((int32_t)inc);              /* inc >> sh in [2^15, 2^16): sh >= 1 */
    uint32_t r = one_by(inc >> sh);                      /* 2^31 / (inc >> sh), in (2^15, 2^16] */
    uint32_t j, q;
    if (p0 < inc) {
        j = 0;
        q = p0;
    } else {
        uint32_t d = 0u - p0;                            /* to the wrap: (0, 64 inc] here */
        j = ((((d >> sh) >> 6) * r) >> 25);              /* d / inc, never above it */
        uint32_t prod = j * inc;
        for (int k = 0; k < 4 && prod < d; k++) prod += inc, j++;
        if (prod < d) return;
        q = prod - d;                                    /* the post sample's phase: [0, inc) */
    }
    /* P = floor(2^32 / inc) exactly: P inc in (2^32 - inc, 2^32] */
    uint32_t P = r >> (sh - 1), rem = 0;
    int ok = 0;
    for (int k = 0; k < 6; k++) {
        uint32_t lo = P * inc, hi = mul_shr16(P, inc) >> 16;
        if (hi > 1 || (hi == 1 && lo)) { P--; continue; }
        rem = 0u - lo;
        if (rem >= inc) { P++; continue; }
        ok = 1;
        break;
    }
    if (!ok || P < 2 || n > 33) return;
    /* n passes, one wrap each, no branch: buf[-1] and buf[64] are guards (the sample before a wrap that the last block
     * ended on, the one after a wrap the next block starts with: both corrected there). x = q / inc in Q15 from a
     * 16 x 16 product: (q >> (sh + 1)) and (r >> 1) are both under 2^15. */
    int32_t h = h0, hx = h0 ^ h1, rr = (int32_t)((r > 65535 ? 65535 : r) >> 1), sq = sh + 1;
    fract32 *p = buf + (int32_t)j;                      /* the post sample: a pointer walked, no index to scale */
    for (int k = 0; k < n; k++) {
        int32_t x = mul16((int32_t)(q >> sq), rr) >> 15;
        x = x > 32767 ? 32767 : x;
        int32_t u = 32767 - x;
        p[-1] = opz_sub_q31(p[-1], mulhl(mul16(x, x), h));
        p[0] = opz_add_q31(p[0], mulhl(mul16(u, u), h));
        uint32_t c = q < rem;                            /* the period's remainder not reached: one sample more */
        q = q - rem + (inc & (0u - c));
        p += P + c;
        h ^= hx;
    }
}

/* ---- the filters ---------------------------------------------------------------------------------------------- */

typedef struct Filt {
    int32_t gh;                 /* high-pass coefficient, Q15 */
    int32_t kq;                 /* feedback / 8, Q15 */
    fract32 g, dg;              /* the low-pass coefficient (Q31) at the block's start and its step per sample */
} Filt;

/*
 * In place: the high-pass (`hp` a constant at each call: below byte 129 of the filter knob it would sit at 15 Hz, where
 * the OS's DC blocker after the engine already is), then the 4-pole low-pass, its input less the fed-back fourth stage
 * (the average of its last two values: a zero at Nyquist in the loop) through x - x |x| / 2 (smooth, flat at +-1/2:
 * every stage stays under half of full scale, whatever the knobs). One hardware loop, every state in a register.
 */
__attribute__((always_inline)) static inline void filter_loop(fract32 *buf, State *s, const Filt *f, int hp_on)
{
    /* `o` is the output, the fourth stage's last two averaged: also the feedback, its high half (y4 + last) >> 17 */
    fract32 hp = s->hp, y1 = s->y[0], y2 = s->y[1], y3 = s->y[2], y4 = s->y[3], o = s->x0, g = f->g, dg = f->dg;
    int32_t k = shl(f->kq, 16) | f->gh;              /* one register: the feedback's kq high, the high-pass's gh low */
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        fract32 x = buf[i];
        if (hp_on) {
            fract32 d = opz_sub_q31(x, hp), m = mulhl(d, k);
            hp = opz_add_q31(hp, m);
            x = opz_sub_q31(d, m);                     /* x - hp, x not kept: both well inside full scale */
        }
        x = opz_sub_q31(x, opz_shl_q31(mulhh(o, k), 3));                   /* the fourth stage's last two, halved */
        int32_t v = clampi(x >> 16, -32767, 32767);                        /* Q15: |v| never -1 (v |v| fits) */
        x = shl(v, 16) - (mul16(v, opz_abs_q31(v)) >> 1);                  /* under half of full scale */
        fract32 last = y4;
        y1 = opz_add_q31(y1, mulhh(opz_sub_q31(x, y1), g));
        y2 = opz_add_q31(y2, mulhh(opz_sub_q31(y1, y2), g));
        y3 = opz_add_q31(y3, mulhh(opz_sub_q31(y2, y3), g));
        y4 = opz_add_q31(y4, mulhh(opz_sub_q31(y3, y4), g));
        o = (y4 + last) >> 1;                                              /* |y| < 1/2: the sum fits */
        g += dg;
        buf[i] = o;                            /* the output averaged too: a zero at Nyquist, for the DCO's aliases */
    }
    if (hp_on) s->hp = hp;
    s->x0 = o;
    s->y[0] = y1;
    s->y[1] = y2;
    s->y[2] = y3;
    s->y[3] = y4;
}

__attribute__((noinline)) static void filter_block(fract32 *buf, State *s, const Filt *f)
{
    filter_loop(buf, s, f, 0);
}

__attribute__((noinline)) static void filter_block_hp(fract32 *buf, State *s, const Filt *f)
{
    filter_loop(buf, s, f, 1);
}

/* ---- chorus, envelope, output --------------------------------------------------------------------------------- */

typedef struct Out {
    fract32 dd, dw;             /* the dry and wet gains' steps per group */
    int32_t d, dd_d;            /* the chorus delay at the first group (Q16 of quarter-rate samples) and its step */
} Out;

/*
 * The envelope over the block, its level at the start of each 4-sample group and at the block's end kept (Q15, 17 of
 * them) for the output gains, its last level returned. The host reads the level only after render, so it is stepped
 * once per group, four of the host's samples at once (opz_env.h: r = c level, level = r + (1 - r^3) s): c4 = c^4 and
 * s4 = s (1 + c + c^2 + c^3) from env_group, r^3 at 16 bits and taken at the group's start (the host's level within a
 * few LSB at a block's end, its stage changes within a group of their sample). `mode` is a constant at each call:
 * 0 decay and release (s 0: one multiply), 1 any other, 2 attack and fade (c 1.0), 3 sustain (c 1.0, (1 - r^3) s
 * taken once per block: `c4` is then four of its steps).
 */
__attribute__((always_inline)) static inline fract32 env_levels(int16_t *e, fract32 level, fract32 c4, fract32 s4,
                                                                int mode)
{
    for (int grp = 0; grp < OPZ_BLOCK_FRAMES / 4; grp++) {
        e[grp] = (int16_t)(level >> 16);
        if (mode == 3) {
            level = opz_add_q31(level, c4);
        } else if (mode == 0) {
            level = opz_mul_q31(c4, level);
        } else {
            fract32 r = mode == 2 ? level - (level > 0) : opz_mul_q31(c4, level);
            int32_t r16 = r >> 16;
            level = opz_add_q31(r, opz_mul_q31(OPZ_ONE - mul16(mul16(r16, r16) >> 16, r16), s4));
        }
    }
    e[OPZ_BLOCK_FRAMES / 4] = (int16_t)(level >> 16);
    return level;
}

__attribute__((noinline)) static fract32 env_decay(int16_t *e, fract32 level, fract32 c4)
{
    return env_levels(e, level, c4, 0, 0);
}

__attribute__((noinline)) static fract32 env_general(int16_t *e, fract32 level, fract32 c4, fract32 s4)
{
    return env_levels(e, level, c4, s4, 1);
}

__attribute__((noinline)) static fract32 env_attack(int16_t *e, fract32 level, fract32 s4)
{
    return env_levels(e, level, OPZ_ONE, s4, 2);
}

__attribute__((noinline)) static fract32 env_sustain(int16_t *e, fract32 level, fract32 inc4)
{
    return env_levels(e, level, inc4, 0, 3);
}

/*
 * Per group of 4 samples: the delayed read (linear between two quarter-rate samples, 18 or more back), the wet ramped
 * across the group, the gains x the envelope (x 4, saturated: the output's x 8 is the rest) ramped across it too; per
 * sample dry +- wet ADDed into out; then the group's average into the ring.
 */
__attribute__((noinline)) static void out_block(fract32 *out, const fract32 *buf, const int16_t *e, State *s,
                                                const Out *o)
{
    fract32 gd = s->gd, gw = s->gw, wet = s->wet, dd = o->dd, dw = o->dw;
    int32_t d = o->d, step_d = o->dd_d;
    uint32_t w = s->write;
    int16_t *ring = s->ring;
    for (int grp = 0; grp < OPZ_BLOCK_FRAMES / 4; grp++) {
        const fract32 *b = buf + 4 * grp;
        uint32_t i0 = (w - 1 - (uint32_t)(d >> 16)) & (RING - 1), i1 = (i0 - 1) & (RING - 1);
        int32_t r0 = ring[i0];
        fract32 now = shl(r0 + (((ring[i1] - r0) * ((d >> 8) & 255)) >> 8), 16);   /* between two int16 */
        fract32 step_w = (now >> 2) - (wet >> 2);
        /* the gains x the envelope, from this group's level to the next one's, linear across the 4 samples: the
         * envelope never steps at a quarter of the sample rate */
        int32_t lv = e[grp], ln = e[grp + 1];
        fract32 *o2 = out + 8 * grp;
        fract32 w0 = wet + step_w, w1 = w0 + step_w, w2 = w1 + step_w;
        int32_t sum;
#if defined(__bfin__) && !defined(LUCINA_NO_ASM)
        /* the C below in 11 instructions a sample, both sides at once: the same bits. The wet and the packed gains (dry
         * low, wet high) of the 4 samples first; b[-1] is the sample before (render sets it on the first group) */
        int32_t gg = pack2(gd >> 16, gw >> 16), ge = gains_at(gg, lv), se = quarter2(ge, gains_at(gg, ln)), k[8];
        k[0] = w0;
        k[1] = ge;
        ge = add2w(ge, se);
        k[2] = w1;
        k[3] = ge;
        ge = add2w(ge, se);
        k[4] = w2;
        k[5] = ge;
        k[6] = now;
        k[7] = add2w(ge, se);
        __asm__ volatile(
            "I0 = %[o];\n\t"
            "I1 = %[o];\n\t"
            "I2 = %[k];\n\t"
            "I3 = %[b];\n\t"
            "P2 = 4 (X);\n\t"
            "A0 = 0;\n\t"
            "R7 = 1 (X);\n\t"
            "R0 = [I3++];\n\t"
            "R1 = [I3];\n\t"
            "LSETUP (1f, 2f) LC1 = P2;\n"
            "1: R2.L = R0.H + R1.H (NS) || R3 = [I2++] || NOP;\n\t"
            "R2.L = R2.L >>> 1 || R4 = [I2++] || NOP;\n\t"
            "A0 += R2.L * R7.L (IS);\n\t"
            "R5 = R2.L * R4.L || R6 = [I0++] || NOP;\n\t"
            "R3 = R3.H * R4.H || R4 = [I0++] || NOP;\n\t"
            "R2 = R5 + R3, R3 = R5 - R3 (S);\n\t"
            "R2 = R2 << 1 (S) || R0 = [I3++] || NOP;\n\t"
            "R3 = R3 << 1 (S) || R1 = [I3] || NOP;\n\t"
            "R6 = R6 + R2 (S);\n\t"
            "R4 = R4 + R3 (S) || [I1++] = R6 || NOP;\n"
            "2: [I1++] = R4;\n\t"
            "R0 = A0.W;\n\t"
            "[%[k]] = R0;\n\t"
            :
            : [o] "a"(o2), [k] "a"(k), [b] "a"(b - 1)
            : "R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7", "P2", "I0", "I1", "I2", "I3", "A0", "A1", "LC1", "LT1",
              "LB1", "ASTAT", "memory");
        sum = k[0];
#else
        int32_t gde = opz_shl_q31(mulhl(gd, lv), 2) >> 16, gwe = opz_shl_q31(mulhl(gw, lv), 2) >> 16;
        int32_t sde = ((opz_shl_q31(mulhl(gd, ln), 2) >> 16) - gde) >> 2;
        int32_t swe = ((opz_shl_q31(mulhl(gw, ln), 2) >> 16) - gwe) >> 2;
        /* the dry averaged with the sample before (a second zero at Nyquist, for the DCO's aliases) */
        int32_t c0 = b[0] >> 16, c1 = b[1] >> 16, c2 = b[2] >> 16, c3 = b[3] >> 16;
        int32_t b0 = (c0 + (b[-1] >> 16)) >> 1, b1 = (c1 + c0) >> 1, b2 = (c2 + c1) >> 1, b3 = (c3 + c2) >> 1;
        fract32 dr, wt;
        dr = mul16(b0, gde), wt = mulhl(w0, gwe);
        o2[0] = opz_add_q31(o2[0], opz_shl_q31(opz_add_q31(dr, wt), OUT_SHIFT - 2));
        o2[1] = opz_add_q31(o2[1], opz_shl_q31(opz_sub_q31(dr, wt), OUT_SHIFT - 2));
        gde += sde, gwe += swe;
        dr = mul16(b1, gde), wt = mulhl(w1, gwe);
        o2[2] = opz_add_q31(o2[2], opz_shl_q31(opz_add_q31(dr, wt), OUT_SHIFT - 2));
        o2[3] = opz_add_q31(o2[3], opz_shl_q31(opz_sub_q31(dr, wt), OUT_SHIFT - 2));
        gde += sde, gwe += swe;
        dr = mul16(b2, gde), wt = mulhl(w2, gwe);
        o2[4] = opz_add_q31(o2[4], opz_shl_q31(opz_add_q31(dr, wt), OUT_SHIFT - 2));
        o2[5] = opz_add_q31(o2[5], opz_shl_q31(opz_sub_q31(dr, wt), OUT_SHIFT - 2));
        gde += sde, gwe += swe;
        dr = mul16(b3, gde), wt = mulhl(now, gwe);
        o2[6] = opz_add_q31(o2[6], opz_shl_q31(opz_add_q31(dr, wt), OUT_SHIFT - 2));
        o2[7] = opz_add_q31(o2[7], opz_shl_q31(opz_sub_q31(dr, wt), OUT_SHIFT - 2));
        sum = b0 + b1 + b2 + b3;
#endif
        ring[w] = (int16_t)(sum >> 2);
        w = (w + 1) & (RING - 1);
        wet = now;
        d += step_d;
        gd = opz_add_q31(gd, dd);
        gw = opz_add_q31(gw, dw);
    }
    s->gd = gd;
    s->gw = gw;
    s->wet = wet;
    s->blast = buf[OPZ_BLOCK_FRAMES - 1] >> 16;
    s->write = (uint8_t)w;
}

/* ---- per block ------------------------------------------------------------------------------------------------ */

/* log2(inc) in Q16, within 0.005 octave: the octave from the leading zeros, the fraction x (1.3466 - 0.3466 x). */
__attribute__((noinline)) static int32_t log2_q16(uint32_t inc)
{
    int n = opz_norm32((int32_t)inc);                       /* inc << n in [2^30, 2^31) */
    int32_t x = (int32_t)(((inc << n) - 0x40000000u) >> 14); /* 0..65535 */
    int32_t l = x + ((((int32_t)(((uint32_t)x * (uint32_t)(65536 - x)) >> 16)) * 22715) >> 16);
    return ((30 - n) << 16) + l;
}

/* The low-pass coefficient for a cutoff of 25 Hz x 2^(oct / 65536): 1 - 2^-(w log2 e), Q31. */
__attribute__((noinline)) static fract32 lp_coef(int32_t oct)
{
    uint32_t e = exp2_q16(clampi(oct, OCT_MIN, OCT_MAX));        /* 2^oct, Q16: up to 2^25.3 */
    uint32_t t = mul_shr16(e, W_LOG2E) >> 8;                      /* w log2 e, Q16: up to 3.2 */
    return (fract32)((65536u - exp2_q16(-(int32_t)t)) << 15);
}

/* Linear between rows of a P1 table, u the knob 0..65535 (row = u x 24 / 65536). */
__attribute__((noinline)) static int32_t row_lerp(const int16_t *t, uint32_t u)
{
    uint32_t pos = u * 24u, i = pos >> 16, f = pos & 0xffff;
    if (i >= WAVE_ROWS - 1) return t[WAVE_ROWS - 1];
    return t[i] + (int32_t)(((t[i + 1] - t[i]) * (int32_t)f) >> 16);
}

void render(fract32 *out, uint32_t pitch, int32_t pitchSlope, void *state, const uint32_t *params, ADSR *env)
{
    State *s = state;
    if (OPZ_ADSR_STAGE(env) == OPZ_STAGE_IDLE) return;
    s_cb->updateParametersADSR(env, params[OPZ_P_ATTACK], params[OPZ_P_DECAY], params[OPZ_P_SUSTAIN],
                               params[OPZ_P_RELEASE]);

    /* A new note: its states from silence (the envelope starts there), its gains and cutoff at their targets. */
    int fresh = s->fresh;
    if (fresh) {
        s->fresh = 0;
        s->hp = 0;
        s->x0 = 0;
        s->y[0] = s->y[1] = s->y[2] = s->y[3] = 0;
        s->wet = 0;
        s->blast = 0;
        for (int i = 0; i < RING; i++) s->ring[i] = 0;
    }

    /* pitch at the middle of the block (a glide moves in 1.5 ms steps); past Nyquist the DCO is silent */
    uint32_t half = (uint32_t)pitchSlope << 5;                /* x 32, in unsigned arithmetic: no overflow */
    uint32_t inc = pitch + half;
    if (pitchSlope < 0 ? inc > pitch : inc < pitch) inc = pitch; /* a slope past 0 or 2^32: the block's own pitch */
    int silent = inc >= 0x7fff0000u;
    if (inc < 0x20000u) inc = 0x20000u;               /* 1.3 Hz: keeps both saws' increments above 2^16 */
    if (silent) inc = 0x7fff0000u;
    inc &= ~1u;                                       /* even: the sub's half-rate phase stays exact */

    /* ---- P1: the wave --------------------------------------------------------------------------------------- */
    uint32_t u1 = (uint32_t)opz_param_u16(params[OPZ_P_P1]);
    int32_t a1 = row_lerp(k_a1, u1), a2 = row_lerp(k_a2, u1), a3 = row_lerp(k_a3, u1);
    int32_t pwd = row_lerp(k_pwd, u1);

    /* at the top of the keyboard (5.5 .. 7.8 kHz, inc 2^29 .. 2^29.5) the pulse and the sub fade out over the saw at
     * the loudness of the mix: only the first three harmonics are left below Nyquist, and their edges are what costs
     * there (`opz cycles` plays the top notes) */
    if (inc > TOP_FADE) {
        int32_t keep = inc >= TOP_GONE ? 0 : (int32_t)((((TOP_GONE - inc) >> 14) * 158217u) >> 16);   /* Q15 */
        int32_t pul = -a2, saw = a1 - pul;                       /* the saw's and the pulse's own gains */
        saw = ((saw * keep) + (k_a1[0] * (32767 - keep))) >> 15;  /* towards the saw alone, at its table level */
        pul = (pul * keep) >> 15;
        a1 = saw + pul;
        a2 = -pul;
        a3 = (a3 * keep) >> 15;
    }

    /* ---- the filter's coefficients (before the oscillator: the resonance sets its level) -------------------- */
    Filt f;
    int32_t uf = opz_param_u16(params[OPZ_P_FILTER]);
    int32_t oct = uf >= P_MID ? OCT_MAX : uf * OCT_PER_U16 + (uf >> 2);
    oct += (log2_q16(inc) - OCT_C4) >> 1;                                            /* half key tracking */
    oct += opz_mul_q31(opz_mul_q31(opz_param_q31(params[OPZ_P_P2]), ENV_OCT_MAX), OPZ_ADSR_LEVEL(env));
    fract32 g = lp_coef(oct);
    f.g = fresh ? g : s->g;
    f.dg = (g - f.g) >> 6;
    s->g = f.g + f.dg * OPZ_BLOCK_FRAMES;
    /* the high-pass over the knob's upper half: 15 Hz x 2^(6.32 octaves x the half's travel), g ~ w (Q15); a new
     * note's starts from 0 (its state is reset), a knob turned past 128 from the last value it held */
    f.gh = HP_W_MIN;
    if (uf > P_MID)
        f.gh = clampi((int32_t)((HP_W_MIN * exp2_q16((int32_t)(((uint32_t)(uf - P_MID) * 12994u) >> 10))) >> 16),
                      HP_W_MIN, 5600);
    /* the resonance: kq = r x k_kmax(g), k = 8 kq; k_kmax holds 1.2 x the loop's self-oscillation threshold by the
     * coefficient (measured on this filter), so the knob's top fifth self-oscillates at every cutoff */
    int32_t res = opz_param_u16(params[OPZ_P_RESONANCE]) >> 1;                        /* Q15 */
    int32_t g16 = g >> 16, gi = g16 >> 12, gf = g16 & 4095;                          /* g16 < 32768: gi <= 7 */
    int32_t kmax = k_kmax[gi] + (((k_kmax[gi + 1] - k_kmax[gi]) * gf) >> 12);
    f.kq = (res * kmax) >> 15;
    /* the input raised by 1 + k / 4, at most 2: half the level the feedback takes off the passband given back */
    int32_t comp = 32768 + 2 * f.kq;
    if (comp > 65536) comp = 65536;
    a1 = (a1 * comp) >> 15;
    a2 = (a2 * comp) >> 15;
    a3 = (a3 * comp) >> 15;

    /* the pulse width: 50 % +- the sweep, slewed within a quarter of the pitch per sample (the second saw's
     * increment stays within 0.75..1.25 of the first's), held above 5.5 kHz */
    s->pwm_phase += PWM_RATE;
    uint32_t target = 0x80000000u + (uint32_t)shl(pwd * (opz_tri(s->pwm_phase) >> 16), 1);
    int32_t dd = (int32_t)(target - s->width) >> 6, lim = (int32_t)(inc >> 2);
    dd = inc >= 0x20000000u ? 0 : clampi(dd, -lim, lim);
    uint32_t p0 = s->phase, w0 = s->width, inc2 = inc + (uint32_t)dd;

    /* ---- the oscillator into the scratch -------------------------------------------------------------------- */
    fract32 guarded[OPZ_BLOCK_FRAMES + 2], *buf = guarded + 1;   /* buf[-1], buf[64]: the BLEP's guards */
    int32_t sneg = s->sub < 0;                                /* the sub low at the block's start */
    if (silent) {
        for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) buf[i] = 0;
    } else {
        uint32_t psub = ((p0 - (p0 & 1)) >> 1) + ((uint32_t)sneg << 31);
        psub = dco_block(buf, p0 ^ 0x80000000u, inc, (p0 + w0) ^ 0x80000000u, inc2, a1, a2, psub, shl(a3, 16));
        s->sub = (int32_t)psub < 0 ? -1 : 1;
        /* the sub's edges on p's wraps: half its drop is +-a3, before the wrap at the sign it had */
        int32_t sb = (p0 < inc) ? -1 : 1;                    /* the first wrap: before the block's start or in it */
        if (sneg) sb = -sb;
        blep_wraps(buf, p0, inc, a1 + sb * a3, a1 - sb * a3);
        blep_wraps(buf, p0 + w0, inc2, a2, a2);
    }
    s->phase = p0 + (inc << 6);
    s->width = w0 + ((uint32_t)dd << 6);

#if defined(LUCINA_FORCE_HP)
    uf = 65535;   /* `opz cycles --define LUCINA_FORCE_HP`: the costlier high-pass path in every case */
#endif
    if (uf > P_MID) {
        filter_block_hp(buf, s, &f);
    } else {
        s->hp = 0;   /* off: when the knob passes 128 it starts from 0, at 15 Hz, with no step */
        filter_block(buf, s, &f);
    }

    /* ---- chorus, envelope, gains ---------------------------------------------------------------------------- */
    Out o;
    int32_t up = opz_param_u16(params[OPZ_P_PAN]);
    int32_t mix = up >= P_MID ? 32767 : (up * 65281) >> 16;                          /* 0..1 by byte 128, Q15 */
    int32_t x2 = clampi((up - P_MID) * 2, 0, 32767);                                 /* I -> II over 128..192 */
    int32_t x3 = clampi((up - 49344) * 2, 0, 32767);                                 /* II -> I+II over 192..255 */
    uint32_t ch_inc = (uint32_t)(CH_RATE_1 + opz_mul_q31(CH_RATE_2 - CH_RATE_1, x2 << 16)
                                 + opz_mul_q31(CH_RATE_12 - CH_RATE_2, x3 << 16));
    int32_t centre = CH_CENTRE_1 + (((CH_CENTRE_12 - CH_CENTRE_1) * x3) >> 15);
    int32_t depth = CH_DEPTH_1 + (((CH_DEPTH_12 - CH_DEPTH_1) * x3) >> 15);
    /* the delay at the block's first group and after its last, linear between (a triangle under 10 Hz is a straight
     * line within 1.45 ms but at its two turns a block, where the line cuts the corner: a few samples of delay) */
    uint32_t ph0 = s->ch_phase + ch_inc, ph1 = s->ch_phase + (ch_inc << 4);
    s->ch_phase = ph1;
    int32_t d0 = centre + ((depth * (opz_tri(ph0) >> 16)) >> 15), d1 = centre + ((depth * (opz_tri(ph1) >> 16)) >> 15);
    o.d = d0 << 8;                                                                   /* Q8 -> Q16 */
    o.dd_d = (d1 - d0) * (256 / 15);
    /* level x velocity x track x key x OUT_GAIN, then the dry and wet shares: the OS applies neither level nor pan */
    fract32 gain = opz_mul_q31(opz_mul_q31(opz_param_q31(params[OPZ_P_LEVEL]), s->amp), opz_key_gain(inc));
    gain = mul16(gain >> 16, OUT_GAIN);
    fract32 gd = mul16(gain >> 16, 32767 - (mul16(mix, DRY_DIP) >> 16));   /* 1 .. 1 - 1/sqrt 2 */
    fract32 gw = mul16(gain >> 16, mul16(mix, WET_FULL) >> 16);            /* 0 .. 1/sqrt 2 */
    if (fresh) {
        s->gd = gd;
        s->gw = gw;
    }
    o.dd = opz_sub_q31(gd, s->gd) >> 6;
    o.dw = opz_sub_q31(gw, s->gw) >> 6;

    int16_t e[OPZ_BLOCK_FRAMES / 4 + 1];
    fract32 level = OPZ_ADSR_LEVEL(env), coef = OPZ_ADSR_COEF(env), step = OPZ_ADSR_STEP(env);
    fract32 c2 = opz_mul_q31(coef, coef), c4 = opz_mul_q31(c2, c2);
    if (!step) {
        level = env_decay(e, level, c4);
    } else if (coef == OPZ_ONE && OPZ_ADSR_STAGE(env) == OPZ_STAGE_SUSTAIN) {
        int32_t r16 = (level - (level > 0)) >> 16;
        fract32 d = opz_mul_q31(OPZ_ONE - mul16(mul16(r16, r16) >> 16, r16), step) - (level > 0);
        level = env_sustain(e, level, opz_shl_q31(d, 2));
        if (level < 0) level = 0;
    } else if (coef == OPZ_ONE) {
        level = env_attack(e, level, opz_shl_q31(step, 2));
    } else {
        /* s (1 + c + c^2 + c^3) = s (1 + c) (1 + c^2), each factor below 2: halved, then x 4 */
        fract32 s4 = opz_mul_q31(opz_mul_q31(step, (OPZ_ONE >> 1) + (coef >> 1)), (OPZ_ONE >> 1) + (c2 >> 1));
        level = env_general(e, level, c4, opz_shl_q31(s4, 2));
    }
    buf[-1] = shl(s->blast, 16);     /* the last block's last sample, before this one's first */
    out_block(out, buf, e, s, &o);
    OPZ_ADSR_LEVEL(env) = level;
}

OPZ_EXPORTS_INSTRUMENT();
