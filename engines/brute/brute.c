/*
 * brute — a bass synth: three band-limited saws and a square sub through a
 * 4-pole ladder with its own pluck envelope, then drive. Mono on the OP-Z's bass track (the OS forces it), poly on the
 * lead, arp and chord tracks.
 *
 *   P1  character   one sweep through nine rows, linear between (every row at the loudness of the others), each
 *                   its oscillators, its pluck's time and its drive:
 *                   0     smooth:  saw + sub, clean
 *                   64    pluck:   saw + sub, a quick pluck (150 ms), a little drive
 *                   96    pluck edge: the pluck in 120 ms
 *                   128   thick:   two more saws +-6 cents fade in, the sub down
 *                   160   wide:    three saws +-10 cents, a slower pluck (260 ms)
 *                   192   edge:    +-14 cents, the pluck in 150 ms, driven harder
 *                   224.. gnarly:  +-20 .. 28 cents, the sub back up, the pluck in 110 .. 90 ms, the drive into
 *                                  grit and fuzz (the ladder's input up to 8 x into its own soft clip, its output
 *                                  through a second one, z - z |z| / 2, with an offset: even harmonics)
 *   P2  env         the pluck's depth: 0 .. 6 octaves over the filter knob, x the velocity's accent
 *   filter          the ladder's cutoff, 25 Hz .. 15.4 kHz at C4, half key tracking (flag 4: the OS's track
 *                   filter off, the knob is brute's)
 *   resonance       the ladder's, from its measured self-oscillation table: the top fifth self-oscillates. A low
 *                   shelf after the ladder (a one-pole an octave under the cutoff, its gain 1.5 x the feedback) gives
 *                   back the lows the resonance takes: the sub and the root within 0.5 dB of no resonance at any
 *                   setting (a ladder alone loses up to 8.5 dB, mostly in its input's saturation, which the
 *                   resonance fills; a high-pass in the feedback was tried: it weakens the resonance as much as it
 *                   saves the lows)
 *   ADSR            the host's, on the amplitude. The pluck restarts on each note-on, not on legato notes: slides keep
 *                   the ladder where it was, as a classic mono synth's envelope does with legato.
 *
 * The pluck: the ladder's cutoff is the filter knob's, plus 2^(depth x p), p falling exponentially from 1 at the
 * note-on by the row's time, its depth P2 x velocity (0.55 .. 1: an accent). Each note starts from rest, its main saw
 * at phase 0 (the same punch every time) and the two detuned saws at random phases.
 *
 * The detune is uneven: the upper saw 1.23 x the row's spacing above, the lower 0.77 x below (the cents above are
 * their mean). Spaced evenly, both beat against the main saw at one rate and the spectrum repeats exactly at that
 * rate, the same way on every note: a steady, predictable pulse (version 3). Uneven, with their ratio near the golden
 * one, the three saws beat at three rates of equal strength that never line up, and the random phases start each
 * note's movement elsewhere.
 *
 * Fixed spacings in cents still pulse at a rate that doubles with the octave, plain to hear where the drive locks the
 * overtones' beating together. So from P1 192 to 224 (version 7) they give way to random ones: each side saw 1/4 .. 1 x the
 * row's spacing from the main saw, drawn at the note and wandering while it lasts, the most narrowed by 2^(-1/2) an octave
 * above C2. The main saw and the sub never move. Over a rising scale at P1 240 the swells' rate follows the pitch at
 * r 0.38 (version 6: 0.92), the overtones' pitch centre 0 cents (3 sharp) and their spread 8 (16).
 *
 * The voice: lucina's PolyBLEP oscillators (wraps found per block, the sub's edges on the main saw's wraps) and her
 * ladder (four one-poles, the averaged fourth stage fed back through x - x |x| / 2, the resonance from its measured
 * self-oscillation table, the output averaged: a zero at Nyquist). The drive's input gain rides in the oscillators'
 * gains (/ 8), the ladder's input x 8 saturating. Three hardware loops do the audio, then the output stage (the host's
 * envelope stepped per 8 samples, the gains ramped). Above 2 kHz the detuned saws and the sub fade out
 * (gone at 3 kHz): their edges are what costs up there, and a bass is long done by then.
 *
 * Loudness: at level 128 with the filter and P2 centred, every P1 row within 0.1 dB of -24 LUFS (K-weighted, a C2
 * bassline) at no resonance, rows 128 .. 192 trimmed 1.4 .. 2.5 dB for the random phases (the even ones partly
 * cancelled the saws at each attack). The presets with resonance are 1.5 .. 4.4 dB louder than version 2's: the bass the
 * shelf keeps.
 *
 * The shapers run at twice the rate (version 6): at the gnarly rows both flatten their peaks, and at 44.1 kHz the
 * overtones that makes fold back off pitch. The ladder's input is shaped on the sample and halfway from the last one,
 * the mean of the two; the clipper's too, through 1 2 1 / 4. Aliasing at P1 255 (A-weighted, one pitch for the three
 * saws, C1 .. C6): with the filter open -25 .. -34 dB to -36 .. -45, half open -42 .. -52 to -48 .. -58, half open with
 * resonance 160 -30 .. -41 to -40 .. -50. The input's quarter sample of delay is in the ladder's loop: k_kmax allows
 * for it, and at the top cutoffs the self-oscillation sings up to 2 semitones lower than version 5's.
 *
 * CPU (`opz cycles`): 140 cycles per sample per voice on average across the cases, worst mean 151, worst block 158
 * (budget: target 150, sustained 167, one block 188); version 6: 137, 148, 154; version 5: 124, 135, 142. The ladder, the shelf and the clipper are
 * three loops, each with its states in registers; the shapers' two points and the output's two sides go through both
 * multipliers at once. The envelope is stepped per 8 samples.
 *
 * Built with -mspecld-anomaly and -mcsync-anomaly (plug.json cflags, dev/docs/engines.md rule 10).
 *
 * Status: in development; not yet on a device.
 */
#include "opz_dsp.h"
#include "opz_engine.h"
#include "opz_env.h"

/* ---- constants ------------------------------------------------------------------------------------------------ */

#define ROWS      9                     /* P1 rows, every 32 bytes */
#define OCT_MAX   607308                /* 15.4 kHz */
#define OCT_MIN   (-131072)
#define OCT_C4    1612374               /* log2 of C4's increment, Q16: the key tracking's pivot */
#define SHELF_SH  1                     /* the bass shelf: a one-pole at g / 2, an octave under the cutoff */
#define ENV_OCT   6                     /* P2 at 255: the pluck opens the ladder 6 octaves (x the velocity's accent) */
#define W_LOG2E   86214u                /* 2 pi 25 / 44100 x log2 e, Q24 */
#define TOP_FADE  194783000u            /* 2 kHz: the detuned saws and the sub start fading */
#define TOP_GONE  292174000u            /* 3 kHz: gone, the main saw alone (a bass's top: two edges a period cost) */
#define WANDER_P1 49344                 /* P1 192, 0..65535: the detune's wander fades in from here */
#define OUT_GAIN  29810                 /* the loudness, Q15 (the rows at the filter and P2 centred: -24 LUFS) */

/* P1's rows (computed by tables.py): the main saw's, the sub's and each detuned saw's gains (Q15 of full scale, every
 * row's mix at the rms of a 0.2 saw), the detune (Q31 >> 16 of the increment), the ladder's base and pluck depth over the note (octaves, Q8), the pluck's decay per block (Q15) and
 * the resonance (Q15). */
static const int16_t k_a1[ROWS]   = { 2799, 3513, 3998, 3998, 3651, 3348, 3147, 2346, 1797 };
static const int16_t k_sub[ROWS]  = { 3421, 3194, 2998, 2998, 2434, 1762, 1798, 2737, 2875 };
static const int16_t k_det[ROWS]  = { 0, 0, 0, 0, 2434, 3348, 3417, 2737, 2731 };
static const int16_t k_cent[ROWS] = { 0, 0, 0, 0, 114, 189, 265, 379, 530 };
static const int16_t k_dec[ROWS]  = { 32610, 32578, 32452, 32374, 32553, 32586, 32452, 32339, 32244 };
/* the drive each row runs at (the old P2 byte x 128): clean at smooth, fuzz at gnarly */
static const int16_t k_pdrv[ROWS] = { 2560, 3840, 6400, 8960, 11520, 14080, 19200, 25600, 30080 };
static const int16_t k_lvl[ROWS]  = { 17100, 17196, 18426, 20675, 23197, 26329, 32767, 26329, 26000 };
/* each row's output trim, after the drive (Q15): every row within 0.5 dB at the filter and P2 centred */
static const int16_t k_trim[ROWS] = { 29878, 28869, 26634, 24289, 21909, 19516, 18466, 31295, 32767 };
/* the drive's level compensation, every 32 x 256 of it (Q15) */
static const int16_t k_drv[ROWS]  = { 27570, 25144, 22932, 21156, 19074, 9895, 6538, 5827, 5438 };

/* the feedback that self-oscillates the ladder at 1.15 x its threshold, by the coefficient (Q15), k / 8: lucina's x the
 * thresholds' ratio with and without the two-point input's (3 + z^-1) / 4 in the loop */
static const int16_t k_kmax[9] = { 19661, 19372, 19743, 20145, 19611, 19029, 17411, 14716, 14716 };

typedef struct State {
    uint32_t ph[3];             /* the saws: the main, +detune, -detune */
    uint32_t seed, seedw;       /* the side saws' start phases, new ones each note; their wander's draws */
    fract32 dw[2], dt[2];       /* the wander of the side saws' spacings, +-1/2, and where it is heading */
    int32_t dn;                 /* blocks until it heads elsewhere */
    int32_t sub;                /* 1 high, -1 low */
    fract32 x0, y[4], g;        /* the ladder: its feedback, stages, coefficient at the last block's end */
    fract32 lo;                 /* the bass shelf's low-pass memory */
    fract32 xp, op, sum;        /* the shapers' last inputs, the clipper's part of the next sample */
    fract32 pl;                 /* the pluck, Q31 */
    fract32 amp, track_gain;
    OpzGains gains;
    int16_t acc;                /* the pluck's depth by velocity, Q15 */
    uint8_t fresh, pluck;       /* a note started (reset the voice), a note-on (restart the pluck) */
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

void init(void *state, uint32_t track, uint32_t arg2, void *mem, void *scratch)
{
    (void)arg2; (void)mem; (void)scratch;
    State *s = state;
    opz_clear(s, sizeof(State));
    s->track_gain = opz_track_gain(track);
    s->seed = 0x9e3779b9u * (track + 1);
    s->sub = 1;
    s->fresh = 1;
}

/* Velocity x the track's gain and the pluck's accent, then the flags (stored last: a render in between plays the last
 * note's states a block more). Legato notes skip this: no pluck. */
void onNoteOn(int note, uint8_t velocity, void *state, const uint32_t *params)
{
    (void)note; (void)params;
    State *s = state;
    s->amp = opz_mul_q31(opz_velocity_q31(velocity), s->track_gain);
    s->acc = (int16_t)(18022 + ((velocity * 14745) >> 7));                    /* 0.55 .. 1 */
    s->gains.started = 0;
    __asm__ volatile("" ::: "memory");
    s->fresh = 1;
}

void onNoteOff(int note, void *state)
{
    (void)note; (void)state;
}


#if defined(__bfin__)
static inline fract32 mul16(int32_t a, int32_t b) { return __builtin_bfin_mult_fr1x32((fract16)a, (fract16)b); }
#else
static inline fract32 mul16(int32_t a, int32_t b)
{
    int32_t p = (int32_t)(fract16)a * (fract16)b;
    return p == 0x40000000 ? INT32_MAX : p * 2;
}
#endif

static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Two 16-bit values in one word (lo in the low half), and 16 x 16 multiplies that read a word's high half and one
 * half of a packed word directly: one instruction each on the Blackfin, the same bits as mul16 on the host. */
static inline int32_t pack2(int32_t lo, int32_t hi)
{
    return (int32_t)(((uint32_t)hi << 16) | ((uint32_t)lo & 0xffff));
}
#if defined(__bfin__) && !defined(BRUTE_NO_ASM)
static inline fract32 mul_hl(int32_t a, int32_t p)
{
    fract32 r;
    __asm__("%0 = %1.H * %2.L;" : "=d"(r) : "d"(a), "d"(p));
    return r;
}
static inline fract32 mul_hh(int32_t a, int32_t p)
{
    fract32 r;
    __asm__("%0 = %1.H * %2.H;" : "=d"(r) : "d"(a), "d"(p));
    return r;
}
static inline fract32 mul_ll(int32_t a, int32_t p)
{
    fract32 r;
    __asm__("%0 = %1.L * %2.L;" : "=d"(r) : "d"(a), "d"(p));
    return r;
}
/* the high halves of l and r in one word: l's in the low half */
static inline int32_t pack_hh(int32_t l, int32_t r)
{
    int32_t w;
    __asm__("%0 = PACK(%1.H, %2.H);" : "=d"(w) : "d"(r), "d"(l));
    return w;
}
/* both halves added, each saturated at 16 bits */
static inline int32_t add2(int32_t a, int32_t b)
{
    int32_t r;
    __asm__("%0 = %1 +|+ %2 (S);" : "=d"(r) : "d"(a), "d"(b));
    return r;
}
/* 1/2 - |z| / 4 of both halves (Q15): z x this is half of z - z |z| / 2, the shapers' curve */
static inline int32_t curve2(int32_t z)
{
    int32_t a;
    __asm__("%0 = ABS %1 (V);" : "=d"(a) : "d"(z));
    __asm__("%0 = %1 >>> 2 (V);" : "=d"(a) : "d"(a));
    __asm__("%0 = %1 -|- %2;" : "=d"(a) : "d"(0x40004000), "d"(a));
    return a;
}
/* the halves multiplied, both at once: the high ones' product + the low ones' */
static inline fract32 dot2(int32_t a, int32_t b)
{
    fract32 r;
    __asm__("A1 = %1.H * %2.H, A0 = %1.L * %2.L;\n\t%0 = (A0 += A1);" : "=d"(r) : "d"(a), "d"(b) : "A0", "A1");
    return r;
}
/* the same, the two products apart */
static inline void mul2(int32_t a, int32_t b, fract32 *h, fract32 *l)
{
    register fract32 rh __asm__("R1"), rl __asm__("R0");
    __asm__("%0 = %2.H * %3.H, %1 = %2.L * %3.L;" : "=d"(rh), "=d"(rl) : "d"(a), "d"(b));
    *h = rh;
    *l = rl;
}
#else
static inline int32_t curve2(int32_t z)
{
    int32_t l = (int16_t)z, h = z >> 16;
    l = l < 0 ? (l == -32768 ? 32767 : -l) : l;
    h = h < 0 ? (h == -32768 ? 32767 : -h) : h;
    return pack2(16384 - (l >> 2), 16384 - (h >> 2));
}
static inline fract32 mul_hl(int32_t a, int32_t p) { return mul16(a >> 16, (int16_t)p); }
static inline fract32 mul_hh(int32_t a, int32_t p) { return mul16(a >> 16, p >> 16); }
static inline fract32 mul_ll(int32_t a, int32_t p) { return mul16((int16_t)a, (int16_t)p); }
static inline int32_t pack_hh(int32_t l, int32_t r) { return pack2(l >> 16, r >> 16); }
static inline fract32 dot2(int32_t a, int32_t b) { return opz_add_q31(mul_hh(a, b), mul_ll(a, b)); }
static inline void mul2(int32_t a, int32_t b, fract32 *h, fract32 *l)
{
    *h = mul_hh(a, b);
    *l = mul_ll(a, b);
}
static inline int32_t add2(int32_t a, int32_t b)
{
    int32_t lo = clampi((int16_t)a + (int16_t)b, -32768, 32767), hi = clampi((a >> 16) + (b >> 16), -32768, 32767);
    return pack2(lo, hi);
}
#endif

/* x << n of a signed value, in unsigned arithmetic (defined for negatives). */
static inline int32_t shl(int32_t x, int n) { return (int32_t)((uint32_t)x << n); }

__attribute__((noinline)) static uint32_t exp2_q16(int32_t x) { return opz_exp2_q16(x); }
__attribute__((noinline)) static uint32_t one_by(uint32_t n) { return opz_div_one_by(n); }
__attribute__((noinline)) static uint32_t mul_shr16(uint32_t a, uint32_t b) { return opz_mul_u32_shr16(a, b); }

/* ---- the oscillators ------------------------------------------------------------------------------------------ */

typedef struct Dco {
    uint32_t v[3], inc[3];      /* the saws' values (phase + 2^31) and increments */
    int32_t a1, ad, sa;         /* the main's and each detuned one's gains, Q15; the sub's, Q31 */
} Dco;

/* The naive sum into buf: a1 saw0 + ad (saw1 + saw2) + the sub (+-sa), a square at half the pitch whose
 * phase's top bit flips on saw0's wraps (lucina's). Returns the sub's phase at the block's end. */
__attribute__((noinline)) static uint32_t dco_block(fract32 *buf, Dco *d, uint32_t psub)
{
    uint32_t v0 = d->v[0], v1 = d->v[1], v2 = d->v[2];
    uint32_t i0 = d->inc[0], i1 = d->inc[1], i2 = d->inc[2], half = i0 >> 1;
    int32_t a1 = d->a1, ad = d->ad, sa = d->sa;
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        int32_t m = (int32_t)psub >> 31;
        fract32 x = opz_add_q31(mul16((int32_t)v0 >> 16, a1), mul16(((int32_t)v1 >> 17) + ((int32_t)v2 >> 17), ad));
        buf[i] = opz_add_q31(x, (sa ^ m) - m);
        v0 += i0;
        v1 += i1;
        v2 += i2;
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
        p[-1] = opz_sub_q31(p[-1], mul_hl(mul16(x, x), h));
        p[0] = opz_add_q31(p[0], mul_hl(mul16(u, u), h));
        uint32_t c = q < rem;                            /* the period's remainder not reached: one sample more */
        q = q - rem + (inc & (0u - c));
        p += P + c;
        h ^= hx;
    }
}

/* ---- the ladder, the drive ------------------------------------------------------------------------------------ */

typedef struct Lad {
    fract32 g, dg;              /* the coefficient (Q31) at the block's start and its step per sample */
    int32_t kq;                 /* feedback / 8, Q15 */
    int32_t post;               /* the clipper's drive, Q12 (8 x at most) */
    int32_t shelf;              /* the bass shelf's gain, Q15: the lows the resonance took, given back */
    int32_t bias;               /* the clipper's offset, Q15 */
} Lad;

/*
 * In place: lucina's 4-pole ladder (four one-poles, the averaged fourth stage fed back), its input (the DCO's gains carry
 * the drive / 8) x 8 through x - x |x| / 2, at twice the rate: the mean of the curve on the sample and halfway from the
 * last one. Its output: the averaged fourth stage, a zero at Nyquist.
 */
__attribute__((noinline)) static void ladder_block(fract32 *buf, State *s, const Lad *f)
{
    fract32 y1 = s->y[0], y2 = s->y[1], y3 = s->y[2], y4 = s->y[3], fbs = s->x0, g = f->g, dg = f->dg;
    fract32 xp = s->xp;
    int32_t kq = f->kq;
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        /* the input less the feedback, at an eighth (the drive's x 8 to come): shaped here and halfway from the last,
         * the mean of the two */
        fract32 xe = opz_sub_q31(buf[i], mul_hl(fbs >> 1, kq));
        int32_t v = pack_hh(opz_shl_q31(opz_add_q31(xe, xp), 2), opz_shl_q31(xe, 3));
        fract32 x = dot2(v, curve2(v));
        xp = xe;
        fract32 last = y4;
        y1 = opz_add_q31(y1, mul_hh(opz_sub_q31(x, y1), g));       /* the high halves multiplied: mul16(d >> 16, g16) */
        y2 = opz_add_q31(y2, mul_hh(opz_sub_q31(y1, y2), g));
        y3 = opz_add_q31(y3, mul_hh(opz_sub_q31(y2, y3), g));
        y4 = opz_add_q31(y4, mul_hh(opz_sub_q31(y3, y4), g));
        fbs = y4 + last;
        g += dg;
        buf[i] = fbs;
    }
    s->x0 = fbs;
    s->xp = xp;
    s->y[0] = y1;
    s->y[1] = y2;
    s->y[2] = y3;
    s->y[3] = y4;
}

/*
 * After the ladder, a loop of its own (in one, the states outgrow the registers and cost 15 cycles more): the bass
 * shelf, the output's lows (a one-pole at an octave under the cutoff, at half scale) x shelf added back, at a quarter
 * scale: no sum can overflow (|fbs| < 1), so no saturating adds.
 */
__attribute__((noinline)) static void shape_block(fract32 *buf, State *s, const Lad *f)
{
    fract32 lo = s->lo, g = f->g + f->dg, dg = f->dg;
    int32_t ps = shl(f->shelf, 16);
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        fract32 h = buf[i] >> 1;
        lo += mul_hh(h - lo, g >> SHELF_SH);
        g += dg;
        buf[i] = (h >> 1) + mul_hh(lo, ps);
    }
    s->lo = lo;
}

/*
 * The clipper, y = z - z |z| / 2, z = clamp(post x + bias) (Q15, flat at +-1/2), at twice the rate: its input also shaped
 * halfway from the last one, the outputs through 1 2 1 / 4 (half a sample late). y in Q31, its high half for out_block.
 */
__attribute__((noinline)) static void clip_block(fract32 *buf, State *s, const Lad *f)
{
    fract32 op = s->op, sum = s->sum;
    int32_t post = pack2(f->post, f->post), bias = pack2(f->bias, f->bias);
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        fract32 o = buf[i] >> 1, zc, zm;
        mul2(pack_hh(o + op, o), post, &zc, &zm);
        op = o;
        int32_t z = add2(pack_hh(opz_shl_q31(zm, 5), opz_shl_q31(zc, 6)), bias);
        mul2(z, curve2(z), &zc, &zm);
        zm >>= 1;
        buf[i] = sum + zm;
        sum = zc + zm;
    }
    s->op = op;
    s->sum = sum;
}

/*
 * The output: buf (its high halves) x the gains x the host's envelope, ADDed into out x 4. The envelope is stepped per 8
 * samples (opz_env.h: r = c level, level = r + (1 - r^3) s: c^8 and s (1 + .. + c^7)), the left and right gains x the
 * envelope x 2 packed in a word (Q15 halves) and ramped to each group's end. On the Blackfin both sides multiply at
 * once: 6 instructions a sample, the same bits as the C. Returns the envelope's last level.
 */
__attribute__((noinline)) static fract32 out_block(fract32 *out, const int32_t *buf, State *s, ADSR *env, fract32 dl,
                                                   fract32 dr)
{
    fract32 level = OPZ_ADSR_LEVEL(env), c = OPZ_ADSR_COEF(env), s8 = OPZ_ADSR_STEP(env);
    for (int k = 0; k < 3; k++) {
        s8 = opz_shl_q31(opz_mul_q31(s8, (OPZ_ONE >> 1) + (c >> 1)), 1);           /* s (1 + c)(1 + c^2)(1 + c^4) */
        c = opz_mul_q31(c, c);
    }
    fract32 gl = s->gains.l, gr = s->gains.r;
    int32_t e0 = level >> 16;
    int32_t g = pack_hh(opz_shl_q31(mul_hl(gl, e0), 1), opz_shl_q31(mul_hl(gr, e0), 1));
    for (int grp = 0; grp < OPZ_BLOCK_FRAMES / 8; grp++) {
        fract32 r = opz_mul_q31(c, level);
        int32_t r16 = r >> 16;
        level = opz_add_q31(r, opz_mul_q31(OPZ_ONE - mul16(mul16(r16, r16) >> 16, r16), s8));
        gl += shl(dl, 3);
        gr += shl(dr, 3);
        int32_t e1 = level >> 16;
        int32_t gn = pack_hh(opz_shl_q31(mul_hl(gl, e1), 1), opz_shl_q31(mul_hl(gr, e1), 1));
        int32_t st = pack2(((int16_t)gn - (int16_t)g) >> 3, ((gn >> 16) - (g >> 16)) >> 3);
#if defined(__bfin__) && !defined(BRUTE_NO_ASM)
        __asm__ volatile(
            "I0 = %[o];\n\t"
            "I1 = %[o];\n\t"
            "I2 = %[b];\n\t"
            "P2 = 8 (X);\n\t"
            "R4 = [I2++];\n\t"
            "LSETUP (1f, 2f) LC1 = P2;\n"
            "1: R3 = R4.H * %[g].H, R2 = R4.H * %[g].L || R0 = [I0++] || R4 = [I2++];\n\t"
            "R2 = R2 << 2 (S);\n\t"
            "R0 = R0 + R2 (S) || R5 = [I0++] || NOP;\n\t"
            "R3 = R3 << 2 (S) || [I1++] = R0 || NOP;\n\t"
            "R5 = R5 + R3 (S);\n"
            "2: %[g] = %[g] +|+ %[st] (S) || [I1++] = R5 || NOP;\n\t"
            : [g] "+d"(g)
            : [o] "a"(out), [b] "a"(buf), [st] "d"(st)
            : "R0", "R2", "R3", "R4", "R5", "P2", "I0", "I1", "I2", "A0", "A1", "LC1", "LT1", "LB1", "ASTAT", "memory");
#else
        for (int k = 0; k < 8; k++) {
            out[2 * k] = opz_add_q31(out[2 * k], opz_shl_q31(mul_hl(buf[k], g), 2));
            out[2 * k + 1] = opz_add_q31(out[2 * k + 1], opz_shl_q31(mul_hh(buf[k], g), 2));
            g = add2(g, st);
        }
#endif
        g = gn;
        out += 16;
        buf += 8;
    }
    s->gains.l = gl;
    s->gains.r = gr;
    return level;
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

/* The ladder's coefficient for a cutoff of 25 Hz x 2^(oct / 65536): 1 - 2^-(w log2 e), Q31. */
__attribute__((noinline)) static fract32 lp_coef(int32_t oct)
{
    uint32_t e = exp2_q16(clampi(oct, OCT_MIN, OCT_MAX));
    uint32_t t = mul_shr16(e, W_LOG2E) >> 8;
    return (fract32)((65536u - exp2_q16(-(int32_t)t)) << 15);
}

/* Linear between a table's 9 rows, u the knob 0..65535. */
__attribute__((noinline)) static int32_t row_lerp(const int16_t *t, uint32_t u)
{
    uint32_t pos = u * 8u, i = pos >> 16, f = pos & 0xffff;
    if (i >= ROWS - 1) return t[ROWS - 1];
    return t[i] + (int32_t)(((t[i + 1] - t[i]) * (int32_t)f) >> 16);
}

void render(fract32 *out, uint32_t pitch, int32_t pitchSlope, void *state, const uint32_t *params, ADSR *env)
{
    State *s = state;
    if (OPZ_ADSR_STAGE(env) == OPZ_STAGE_IDLE) return;
    s_cb->updateParametersADSR(env, params[OPZ_P_ATTACK], params[OPZ_P_DECAY], params[OPZ_P_SUSTAIN],
                               params[OPZ_P_RELEASE]);

    uint32_t u1 = (uint32_t)opz_param_u16(params[OPZ_P_P1]), u2 = (uint32_t)opz_param_u16(params[OPZ_P_P2]);

    /* a note-on: the voice from rest, the main saw at 0, the side saws at random phases, the pluck at its top */
    int fresh = s->fresh;
    if (fresh) {
        s->fresh = 0;
        s->x0 = 0;
        s->lo = 0;
        s->xp = s->op = s->sum = 0;
        s->y[0] = s->y[1] = s->y[2] = s->y[3] = 0;
        /* the main saw at 0 (the attack's edge), the side saws anywhere: each note's beating starts elsewhere */
        s->seed += pitch;
        s->ph[0] = 0;
        s->ph[1] = (uint32_t)opz_noise(&s->seed);
        s->ph[2] = (uint32_t)opz_noise(&s->seed);
        s->seedw = s->seed ^ 0x5bd1e995u;
        s->dw[0] = opz_noise(&s->seedw) >> 1;
        s->dw[1] = opz_noise(&s->seedw) >> 1;
        s->dn = 0;
        s->sub = 1;
        s->pl = OPZ_ONE;
    }

    /* pitch at the block's middle, as lucina */
    uint32_t inc = pitch + ((uint32_t)pitchSlope << 5);
    if (pitchSlope < 0 ? inc > pitch : inc < pitch) inc = pitch;
    int silent = inc >= 0x7fff0000u;
    if (inc < 0x20000u) inc = 0x20000u;
    if (silent) inc = 0x7fff0000u;
    inc &= ~1u;

    /* ---- P1 ------------------------------------------------------------------------------------------------- */
    int32_t lv = row_lerp(k_lvl, u1);                                              /* the rows' loudness, Q15 */
    int32_t a1 = (row_lerp(k_a1, u1) * lv) >> 15, as = (row_lerp(k_sub, u1) * lv) >> 15;
    int32_t ad = (row_lerp(k_det, u1) * lv) >> 15;
    int32_t cent = row_lerp(k_cent, u1);
    if (inc > TOP_FADE) {           /* the top of the keyboard: the main saw alone */
        int32_t keep = inc >= TOP_GONE ? 0 : (int32_t)((((TOP_GONE - inc) >> 14) * 361281u) >> 16);
        as = (as * keep) >> 15;
        ad = (ad * keep) >> 15;
    }

    /* ---- the ladder: cutoff, resonance, drive --------------------------------------------------------------- */
    Lad f;
    /* the filter knob: 25 Hz .. 15.4 kHz at C4, half key tracking; P2: the pluck's depth (x the velocity's accent) */
    int32_t uf = opz_param_u16(params[OPZ_P_FILTER]);
    int32_t oct = uf * 9 + ((uf * 35) >> 7) + ((log2_q16(inc) - OCT_C4) >> 1);
    oct += opz_mul_q31((int32_t)u2 * ENV_OCT, opz_mul_q31(s->pl, s->acc << 16));
    s->pl = opz_mul_q31(s->pl, row_lerp(k_dec, u1) << 16);
    fract32 g = lp_coef(oct);
    f.g = fresh ? g : s->g;
    f.dg = (g - f.g) >> 6;
    s->g = f.g + f.dg * OPZ_BLOCK_FRAMES;
    int32_t res = opz_param_u16(params[OPZ_P_RESONANCE]) >> 1;                     /* Q15 */
    int32_t g16 = g >> 16, gi = g16 >> 12, gf = g16 & 4095;
    int32_t kmax = k_kmax[gi] + (((k_kmax[gi + 1] - k_kmax[gi]) * gf) >> 12);
    f.kq = (res * kmax) >> 15;
    int32_t comp = clampi(32768 + 2 * f.kq, 32768, 65536);                          /* 1 + k / 4, Q15 */
    f.shelf = clampi(f.kq + (f.kq >> 1), 0, 32767);                                 /* 1.5 kq: the lows level at any resonance */
    /* drive (P1's row): the input 2^(1.5 du) up to 128 x 256, 2^(3 du) .. 8 x past it; the clipper 2^(3 t), t = 2 du - 1 */
    uint32_t du = (uint32_t)row_lerp(k_pdrv, u1) * 2u;
    int32_t t2 = clampi((int32_t)du * 2 - 65536, 0, 65535);
    uint32_t pre = exp2_q16((int32_t)((du * 3) >> 1) + (t2 * 3 >> 1));            /* Q16: 1 .. 8 */
    int32_t m = (int32_t)(((pre >> 3) * (uint32_t)comp) >> 16);                    /* pre comp / 8, Q15: up to 2 */
    f.post = clampi((int32_t)(exp2_q16(t2 * 3) >> 4), 4096, 32767);                /* Q12 */
    f.bias = (t2 * 4915) >> 16;

    /* ---- the oscillators ------------------------------------------------------------------------------------ */
    Dco d;
    uint32_t dt = (uint32_t)opz_mul_q31((int32_t)inc, cent << 16);
    d.inc[0] = inc;
    /* uneven: 1.23 up, 0.77 down, their ratio near the golden one: three beat rates that never fall into one pulse */
    int32_t up = (int32_t)(dt + (dt >> 2) - (dt >> 6)), dn = (int32_t)(dt - (dt >> 2) + (dt >> 6));
    /* the wander, from P1 192 (none) to 224 (all): each spacing 1/4 .. 1 x the row's, never wider, drawn at the note, then
     * heading for a new draw every 0.2 .. 0.6 s (a one-pole of 0.19 s) */
    if (--s->dn < 0) {
        s->dt[0] = opz_noise(&s->seedw) >> 1;
        s->dt[1] = opz_noise(&s->seedw) >> 1;
        s->dn = 138 + (int32_t)((uint32_t)opz_noise(&s->seedw) >> 24);
    }
    int32_t wa = clampi(((int32_t)u1 - WANDER_P1) << 2, 0, 32767) << 16;
    for (int k = 0; k < 2; k++) s->dw[k] += (s->dt[k] - s->dw[k]) >> 7;
    /* the widest: the row's spacing, narrowed by half an octave's worth per octave above C2 (x 2^-(octaves / 2)) */
    int32_t ko = clampi(log2_q16(inc) - (OCT_C4 - 131072), 0, 262144);
    int32_t wide = opz_mul_q31((int32_t)dt, (int32_t)((exp2_q16(-(ko >> 1)) << 15) - 1));
    up += opz_mul_q31(((wide * 5) >> 3) + opz_mul_q31((wide * 3) >> 2, s->dw[0]) - up, wa);
    dn += opz_mul_q31(((wide * 5) >> 3) + opz_mul_q31((wide * 3) >> 2, s->dw[1]) - dn, wa);
    d.inc[1] = inc + (uint32_t)up;
    d.inc[2] = inc - (uint32_t)dn;
    for (int k = 0; k < 3; k++) d.v[k] = s->ph[k] ^ 0x80000000u;
    a1 = (a1 * m) >> 15;                                    /* the drive / 8 in the gains: under 8000 */
    ad = (ad * m) >> 15;
    as = (as * m) >> 15;
    d.a1 = a1;
    d.ad = ad;
    d.sa = shl(as, 16);
    fract32 guarded[OPZ_BLOCK_FRAMES + 2], *buf = guarded + 1;
    int32_t sneg = s->sub < 0;
    uint32_t p0 = s->ph[0];
    if (silent || d.inc[1] >= 0x7fff0000u) {
        for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) buf[i] = 0;
    } else {
        uint32_t psub = ((p0 - (p0 & 1)) >> 1) + ((uint32_t)sneg << 31);
        psub = dco_block(buf, &d, psub);
        s->sub = (int32_t)psub < 0 ? -1 : 1;
        int32_t sb = (p0 < inc) ? -1 : 1;
        if (sneg) sb = -sb;
        blep_wraps(buf, p0, inc, a1 + sb * as, a1 - sb * as);
        blep_wraps(buf, s->ph[1], d.inc[1], ad >> 1, ad >> 1);
        blep_wraps(buf, s->ph[2], d.inc[2], ad >> 1, ad >> 1);
    }
    for (int k = 0; k < 3; k++) s->ph[k] += d.inc[k] << 6;

    ladder_block(buf, s, &f);
    shape_block(buf, s, &f);
    clip_block(buf, s, &f);

    /* ---- gains: level x velocity x track x key x the drive's compensation ------------------------------------------- */
    fract32 lvl = mul16(mul16(row_lerp(k_drv, du), row_lerp(k_trim, u1)) >> 16, OUT_GAIN);
    fract32 dl, dr;
    opz_voice_gains(&s->gains, params, opz_mul_q31(s->amp, lvl), opz_key_gain(inc), &dl, &dr);
    OPZ_ADSR_LEVEL(env) = out_block(out, buf, s, env, dl, dr);
}

OPZ_EXPORTS_INSTRUMENT();
