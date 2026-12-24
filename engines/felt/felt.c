/*
 * felt — a felt piano for the OP-Z's synth tracks: its strings computed, not recorded (5 KB slot).
 *
 *   P1  tone       live: each partial up the note t more, t 0.5 (muffled, 0) .. 1 (open, 255); the loudness held
 *   P2  strings    live: the detune between a note's paired strings, one (0) .. 8 cents apart (255), tighter up the
 *                  keyboard; and, from the next note, the second string's level (to a third of its gap): the shimmer
 *   ADSR           the host's, after the strings: decay long and sustain full; a soft attack, release as the pedal
 *
 * A note is 14 oscillators, laid out by register (k_lay):
 *   to C#3     partials 1-7 and 9-11 (the 8th is at the hammer's node), the first four as two strings
 *   to A4      partials 1-7, the first three as two strings, and four soundboard modes
 *   above      partials 1-5 (nothing past them is heard up there), the first two as two strings, and six modes
 * Each is a recursive "magic circle" sine (x += e y, y -= e x, e = 2 sin(pi f / fs)) at a constant half of full
 * scale, its level a third multiply: pitch and decay stay exact at any level.
 *
 * The two strings of a pair are not alike, as a piano's aren't: the first loud and quick to fade (its motion drives the
 * soundboard), the second 7 .. 16 dB under it and three to five times slower. Together they are a piano's two-stage
 * decay, and beat gently where they cross. (Version 1 had them equal: notes that pulsed to silence and back, and high
 * notes that rang on, like an electric piano's tines.)
 *
 * k_key holds what changes along the keyboard, an octave a row, linear between: the partials' levels, both strings'
 * decays, the thump, the detune. Its curves are drawn by hand along measurements of a grand played softly (the partials'
 * levels and decays over 24 keys of the Salamander Grand Piano, Alexander Holm, CC BY 3.0: no audio of it is here), the
 * decays longer than the grand's, the bass's fundamental stronger. What the measurements put right: a soft high
 * note is nearly a sine (C6's second partial at -17 dB, its third at -40), fading in a second or two; a low one is mostly
 * its 2nd to 7th partials.
 *
 * The thump: the hammer and the soundboard, low (60 Hz .. 1 kHz) and ~0.3 s long on every key, 22 dB under a low note
 * and 7 under a high one, where it is most of what says piano. Noise under 360 Hz (made at a quarter of the rate) and
 * the modes, each a little elsewhere on every key. The gains rise over 2 .. 4 blocks (3 .. 6 ms), the felt's contact.
 *
 * No two strikes of a note are alike: the felt's hardness (as 10 of velocity either way), each oscillator's level (1 dB,
 * the fundamental's half), the thump's (1.5 dB) and the detune vary with each, so a pattern doesn't repeat one sample.
 *
 * Stereo: each pair's first oscillator left, its second right, then each side given half of the other.
 *
 * Partials stop at 7 kHz (e < 1); a note above that plays an octave down. The coefficients are dithered to 16 bits per
 * block. A moving pitch retunes the strings each block and puts each circle back to its size, which it would shift.
 *
 * On the Blackfin a pair runs on both multipliers at once (8 instructions a sample, x in the accumulators; the
 * compiler's own code took 15 for two), and so does the output: the same bits as the C beside them (FELT_NO_ASM,
 * `opz cycles`' hashes).
 *
 * Loudness: at level 128 the presets within 0.8 dB of TE's synths' median on their track (K-weighted).
 *
 * CPU (`opz cycles`): 110 cycles per sample per voice, worst mean 113, worst block 135 (budget: target 150, sustained
 * 167, one block 188).
 *
 * Built with -mspecld-anomaly and -mcsync-anomaly (plug.json cflags, dev/docs/engines.md rule 10). s_pr is written by a
 * hardware loop in the slot, external memory: a CSYNC follows it (rule 12).
 */
#include "opz_dsp.h"
#include "opz_engine.h"
#include "opz_env.h"

#define NS        14                    /* oscillators per voice, in pairs: the first of each left, the second right */
#define OSC_AMP   0x40000000            /* they run at half of full scale */
#define INC_MAX   681000000u            /* 7 kHz: e = 2 sin(pi f / fs) stays under 1 */
#define PI_4      1686629713            /* pi / 4, Q31 */
#define HZ_EC     152982                /* pi / 44100, Q31: a low frequency's e / 2 */
#define DET_MAX   76                    /* P2's spread: 4 cents each way at 255 (Q31 per u16 step) */
#define SPREAD    16384                 /* each side's share of the other, Q15: half */
#define OUT_GAIN  22600                 /* the loudness, Q15: TE's synths' median on the lead track at level 128 */
#define KC        15                    /* k_key's columns: ten partials, then these */
#define K_THUMP   10
#define K_R1      11
#define K_R2      12
#define K_GAP     13
#define K_DET     14
#define NOISE_G   6000                  /* the thump's noise: two one-poles at 360 Hz, a quarter of the rate, Q15 */

/* Along the keyboard, a row an octave from E1 (midi 28): ten partials' levels and the thump's (half dB under full
 * scale), the first and the second string's decays (k_lam), the second's level under the first (half dB), the detune. */
static const uint8_t k_key[8][KC] = {
    {  53,  37,  31,  41,  45,  47,  45,  53,  51,  49,  81,   9,   2,  14, 200 },
    {  38,  32,  38,  46,  48,  54,  50,  64,  60,  58,  80,  10,   2,  14, 230 },
    {  34,  36,  44,  48,  54,  54,  56,  72,  74,  76,  76,  11,   2,  16, 255 },
    {  30,  40,  58,  62,  62,  70,  74,  98,  98,  98,  68,  13,   4,  18, 255 },
    {  26,  54,  74,  86,  90,  98, 106, 118, 114, 110,  52,  16,   7,  22, 200 },
    {  24,  68,  92, 108, 120, 124, 120, 116, 112, 108,  40,  20,  11,  26, 130 },
    {  24,  84, 116, 132, 128, 124, 120, 116, 112, 108,  38,  24,  17,  30,  80 },
    {  24, 100, 136, 132, 128, 124, 120, 116, 112, 108,  38,  28,  21,  32,  50 },
};
/* A level's decay per block, Q18: 1.5 dB a second x 2^(row / 4). */
static const uint16_t k_lam[32] = {
    66, 78, 93, 111, 132, 157, 187, 222, 264, 314, 373, 444, 528, 628, 747, 888,
    1056, 1256, 1493, 1776, 2112, 2512, 2987, 3552, 4224, 5023, 5974, 7104, 8448, 10046, 11947, 14208
};

/* What each oscillator plays, by register (to C#3, to A4, above): the low bits a column of k_key (0..9: partials 1-7,
 * 9, 10, 11; THUMP: a soundboard mode, in order), the high bits its string: alone, or the first or second of two. */
#define THUMP  10
#define FIRST  0x10
#define SECOND 0x20
static const uint8_t k_part[10] = { 1, 2, 3, 4, 5, 6, 7, 9, 10, 11 };
static const uint8_t k_lay[3][NS] = {
    { FIRST, SECOND, SECOND | 1, FIRST | 1, FIRST | 2, SECOND | 2, SECOND | 3, FIRST | 3, 4, 5, 6, 7, 8, 9 },
    { FIRST, SECOND, SECOND | 1, FIRST | 1, FIRST | 2, SECOND | 2, 3, 4, 5, 6, THUMP, THUMP, THUMP, THUMP },
    { FIRST, SECOND, FIRST | 1, SECOND | 1, 2, 3, 4, 5, THUMP, THUMP, THUMP, THUMP, THUMP, THUMP },
};
static const uint8_t k_modes[3] = { NS, 10, 8 };       /* where each layout's modes start */
/* The soundboard's modes under the thump: Hz, their level under it (half dB) and their decay (k_lam). */
static const uint16_t k_mode[6] = { 97, 163, 241, 372, 548, 790 };
static const uint8_t k_mlv[6] = { 14, 10, 12, 16, 20, 26 }, k_mlam[6] = { 26, 27, 27, 28, 29, 30 };

typedef struct State {
    int32_t x[2 * NS];          /* the oscillators: every x, then every y */
    uint32_t ec[NS];            /* their coefficients sin(pi f / fs), Q31 (0: none), the decay's k_lam row in the low byte */
    fract32 a[NS];              /* their levels, Q31 */
    uint32_t inc_e, dith;
    fract32 nz, n1, n2;         /* the thump's noise: its level, its two low-passes, */
    int32_t nv;                 /* its last value */
    fract32 amp, track_gain;
    OpzGains gains;
    uint8_t det, lay, busy, ramp;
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
    s->dith = 0x2545f491u + track;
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

/* x << n of a signed value, in unsigned arithmetic (defined for negatives). */
static inline int32_t shl(int32_t x, int n) { return (int32_t)((uint32_t)x << n); }

/* Two 16-bit values in one word (lo in the low half), and 16 x 16 multiplies that read a word's high half and one
 * half of a packed word directly: one instruction each on the Blackfin, the same bits as mul16 on the host. */
static inline int32_t pack2(int32_t lo, int32_t hi)
{
    return (int32_t)(((uint32_t)hi << 16) | ((uint32_t)lo & 0xffff));
}
#if defined(__bfin__)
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
#else
static inline fract32 mul_hl(int32_t a, int32_t p) { return mul16(a >> 16, (int16_t)p); }
static inline fract32 mul_hh(int32_t a, int32_t p) { return mul16(a >> 16, p >> 16); }
static inline fract32 mul_ll(int32_t a, int32_t p) { return mul16((int16_t)a, (int16_t)p); }
static inline int32_t pack_hh(int32_t l, int32_t r) { return pack2(l >> 16, r >> 16); }
static inline int32_t add2(int32_t a, int32_t b)
{
    int32_t lo = clampi((int16_t)a + (int16_t)b, -32768, 32767), hi = clampi((a >> 16) + (b >> 16), -32768, 32767);
    return pack2(lo, hi);
}
#endif

/* 10^(-h / 40): h half decibels under full scale, Q31. */
__attribute__((noinline)) static fract32 level_q31(int32_t h)
{
    return (fract32)((opz_exp2_q16(-5443 * clampi(h, 1, 192)) << 15) - 1);
}

/* A partial's e / 2 = sin(pi f / fs), its frequency k f0 stretched by the string's stiffness, or 0 past 7 kHz. */
__attribute__((noinline)) static uint32_t partial_ec(uint32_t inc, uint32_t k)
{
    if ((inc >> 8) * k > (INC_MAX >> 8)) return 0;
    /* the stretch 1 + B k^2 / 2, Q16: B / 2 rises with the pitch, 7e-5 at C3 to 4e-4 at C6 */
    uint32_t pi = opz_mul_u32_shr16(inc * k, 65536u + ((((inc >> 14) + 400u) * k * k) >> 8));
    if (pi > INC_MAX) return 0;
    fract32 a = opz_shl_q31(opz_mul_q31((fract32)(pi >> 1), PI_4), 2);              /* pi f / fs, Q31 */
    int32_t a16 = a >> 16, a2 = mul16(a16, a16) >> 16, a3 = mul16(a2, a16) >> 16;    /* small terms, 16 bits */
    return (uint32_t)(a - mul16(a3, 5461) + mul16(mul16(a3, a2) >> 16, 270));        /* a - a^3 / 6 + a^5 / 120 */
}

/* The strings' coefficients at a pitch, each decay's row kept. */
__attribute__((noinline)) static void tune(State *s, uint32_t inc)
{
    s->inc_e = inc;
    while (inc > INC_MAX) inc >>= 1;                    /* past 7 kHz: an octave down */
    const uint8_t *lay = k_lay[s->lay];
    int last = -1;
    uint32_t e = 0;
    for (int i = 0; i < NS; i++) {
        int c = lay[i] & 15;
        if (c == THUMP) break;
        if (c != last) e = partial_ec(inc, k_part[c]) & ~255u;
        last = c;
        s->ec[i] = e | (s->ec[i] & 255u);
        /* a moving pitch pumps the circle (x^2 + y^2 - e x y shifts with e): back to its size, or a wide LFO would
         * slowly swell it */
        int32_t x = s->x[i] >> 16, y = s->x[NS + i] >> 16;
        fract32 d = 0x20000000 - mul16(x, x) - mul16(y, y) + shl(mul16(mul16(x, y) >> 16, (int32_t)(e >> 16)), 1);
        d = clampi(d, -0x10000000, 0x10000000) >> 16;
        s->x[i] += shl(mul16(x, d), 1);
        s->x[NS + i] += shl(mul16(y, d), 1);
    }
}

/* A column of k_key at a note, linear between its octaves. */
static int32_t key_at(const uint8_t *row, int c, int f)
{
    return row[c] + (((row[c + KC] - row[c]) * f * 5462) >> 16);                   /* f / 12 */
}

/* The next draw of a strike's variation: -n .. n. */
static inline int32_t vary(uint32_t *seed, int32_t n)
{
    *seed = *seed * 1664525u + 1013904223u;
    return (int32_t)(((*seed >> 16) * (uint32_t)(2 * n + 1)) >> 16) - n;
}

/* A note's oscillators from rest: levels, decays, the thump. From onNoteOn, the render skipping the voice. No two strikes
 * are alike: the felt's hardness, each oscillator's level, the thump's and the detune vary a little (at the same pitch). */
__attribute__((noinline)) static void strike(State *s, int note, int vel, uint32_t p2)
{
    int n = clampi(note - 28, 0, 83), o = (n * 171) >> 11, f = n - o * 12;           /* octave and semitone */
    const uint8_t *row = k_key[o];
    int lay = note < 50 ? 0 : note < 70 ? 1 : 2;
    s->lay = (uint8_t)lay;
    int32_t r1 = key_at(row, K_R1, f), r2 = key_at(row, K_R2, f);
    /* the second string's level: P2 brings it up, to a third of its gap */
    int32_t gap = (key_at(row, K_GAP, f) * (int32_t)(((98304u - p2) * 171u) >> 8)) >> 16;
    uint32_t seed = s->dith + (uint32_t)note * 0x9e3779b9u;
    int32_t soft = 100 - vel + vary(&seed, 10);
    int32_t th = key_at(row, K_THUMP, f) + vary(&seed, 3);
    for (int i = 0; i < NS; i++) {
        int c = k_lay[lay][i], k = c & 15, m = i - k_modes[lay];
        int32_t h, r;
        if (m >= 0) {
            h = th + k_mlv[m];
            r = k_mlam[m];
            /* the modes a little elsewhere on every key */
            s->ec[i] = ((uint32_t)k_mode[m] * (HZ_EC + (((note * (5 + 2 * m)) & 15) - 8) * 1200)) & ~255u;
        } else {
            h = key_at(row, k, f) + ((k * soft * 3) >> 5) + vary(&seed, k ? 2 : 1);  /* softer: darker */
            r = r1 + (k >> 1);
            if (c & SECOND) {
                h += gap;
                r = r2 + (k >> 1);
            }
            s->ec[i] = 0;
        }
        s->ec[i] |= (uint32_t)clampi(r, 0, 31);
        s->a[i] = level_q31(h);
        s->x[i] = 0;
        s->x[NS + i] = (i & 2) ? -OSC_AMP : OSC_AMP;
    }
    s->nz = level_q31(th);
    s->n1 = s->n2 = s->nv = 0;
    s->det = (uint8_t)clampi(key_at(row, K_DET, f) + vary(&seed, 24), 0, 255);
    s->dith = seed;
    tune(s, opz_note_inc(note));
}

void onNoteOn(int note, uint8_t velocity, void *state, const uint32_t *params)
{
    State *s = state;
    s->busy = 1;                /* render skips the voice until the strike is set up */
    __asm__ volatile("" ::: "memory");
    s->amp = mul16(opz_mul_q31(opz_velocity_q31(velocity), s->track_gain) >> 16, OUT_GAIN);
    strike(s, note, velocity, (uint32_t)opz_param_u16(params[OPZ_P_P2]));
    s->gains.l = s->gains.r = 0;                        /* the felt's soft contact: the gains rise from 0 */
    s->gains.started = 1;
    s->ramp = note < 70 ? 4 : 2;
    __asm__ volatile("" ::: "memory");
    s->busy = 0;
}

void onNoteOff(int note, void *state)
{
    (void)note; (void)state;
}

/* A pair's coefficients and levels, the first oscillator's in the low halves (Q15). */
typedef struct Pair {
    int32_t e, a;
} Pair;

/* Written whole and read within one render: in the slot, not on the stack, as `levels` reads the slot's tables and
 * multiplies in the loop that fills it (the hang trap, dev/docs/engines.md rule 11). */
static Pair s_pr[NS / 2];

/*
 * The pairs added into buf, the first oscillator of each in a word's low half (left), the second in its high half
 * (right): x += e y, y -= e x, out += a x. On the Blackfin a pair's two run at once on its two multipliers, x in the
 * accumulators: 8 instructions a sample (GCC's own code: 15). The same bits in C.
 */
__attribute__((noinline)) static void pairs_block(int32_t *buf, State *s, const Pair *p)
{
    int32_t *x = s->x;
    for (int n = 0; n < NS / 2; n++, x += 2, p++) {
        if (!p->a) continue;
#if defined(__bfin__) && !defined(FELT_NO_ASM)
        __asm__ volatile(
            "R0 = [%[x]];\n\t"
            "R1 = [%[x] + 4];\n\t"
            "A0 = R0;\n\t"
            "A1 = R1;\n\t"
            "R2 = [%[x] + %[y]];\n\t"
            "R3 = [%[x] + %[y] + 4];\n\t"
            "R6 = [%[p]];\n\t"
            "R5 = [%[p] + 4];\n\t"
            "I0 = %[b];\n\t"
            "I1 = %[b];\n\t"
            "P2 = 64 (X);\n\t"
            "R7 = PACK(R3.H, R2.H) || R4 = [I0++] || NOP;\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R1 = (A1 += R7.H * R6.H), R0 = (A0 += R7.L * R6.L);\n\t"
            "R7 = PACK(R1.H, R0.H);\n\t"
            "R1 = R7.H * R6.H, R0 = R7.L * R6.L;\n\t"
            "R2 = R2 - R0;\n\t"
            "R3 = R3 - R1;\n\t"
            "R0.H = R7.H * R5.H, R0.L = R7.L * R5.L (T);\n\t"
            "R4 = R4 +|+ R0 (S);\n"
            "2: R7 = PACK(R3.H, R2.H) || [I1++] = R4 || R4 = [I0++];\n\t"
            "R0 = A0.W;\n\t"
            "R1 = A1.W;\n\t"
            "[%[x]] = R0;\n\t"
            "[%[x] + 4] = R1;\n\t"
            "[%[x] + %[y]] = R2;\n\t"
            "[%[x] + %[y] + 4] = R3;\n\t"
            :
            : [x] "a"(x), [b] "a"(buf), [p] "a"(p), [y] "i"(4 * NS)
            : "R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7", "P2", "I0", "I1", "A0", "A1", "LC0", "LT0", "LB0", "ASTAT",
              "memory");
#else
        int32_t x0 = x[0], x1 = x[1], y0 = x[NS], y1 = x[NS + 1], e = p->e, a = p->a;
        for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
            x0 += mul_hl(y0, e);
            x1 += mul_hh(y1, e);
            y0 -= mul_hl(x0, e);
            y1 -= mul_hh(x1, e);
            buf[i] = add2(buf[i], pack_hh(mul_hl(x0, a), mul_hh(x1, a)));
        }
        x[0] = x0;
        x[1] = x1;
        x[NS] = y0;
        x[NS + 1] = y1;
#endif
    }
}

/* The thump's noise into both halves of buf (written, not added), or silence: made at a quarter of the rate (it stops
 * around 400 Hz), linear between. */
__attribute__((noinline)) static void noise_block(int32_t *buf, State *s)
{
    if (s->nz < 0x20000) {
        for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) buf[i] = 0;
        return;
    }
    uint32_t seed = s->dith;
    int32_t lvl = s->nz >> 16;
    fract32 n1 = s->n1, n2 = s->n2;
    int32_t v = s->nv;
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i += 4) {
        seed = seed * 1664525u + 1013904223u;
        n1 += mul16((((int32_t)seed >> 1) - n1) >> 16, NOISE_G);
        n2 += mul16((n1 - n2) >> 16, NOISE_G);
        int32_t w = opz_shl_q31(mul_hl(n2, lvl), 2) >> 16, d = (w - v) >> 2;
        int32_t p = pack2(v, v), q = pack2(d, d);
        buf[i] = p;
        p = add2(p, q);
        buf[i + 1] = p;
        p = add2(p, q);
        buf[i + 2] = p;
        buf[i + 3] = add2(p, q);
        v = w;
    }
    s->dith = seed;
    s->n1 = n1;
    s->n2 = n2;
    s->nv = v;
    s->nz -= mul16(s->nz >> 16, 1100);                  /* T60 300 ms */
}

/*
 * The output: buf's sides each given half of the other, x the gains x the host's envelope, ADDed into out x 4.
 * The envelope is stepped per 8 samples (opz_env.h: r = c level, level = r + (1 - r^3) s: c^8 and s (1 + .. + c^7)), the
 * gains x the envelope x 2 packed in a word (Q15 halves) and ramped to each group's end. Returns its last level.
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
    const int32_t w = pack2(SPREAD, SPREAD);
    for (int grp = 0; grp < OPZ_BLOCK_FRAMES / 8; grp++) {
        fract32 r = opz_mul_q31(c, level);
        int32_t r16 = r >> 16;
        level = opz_add_q31(r, opz_mul_q31(OPZ_ONE - mul16(mul16(r16, r16) >> 16, r16), s8));
        gl += dl << 3;
        gr += dr << 3;
        int32_t e1 = level >> 16;
        int32_t gn = pack_hh(opz_shl_q31(mul_hl(gl, e1), 1), opz_shl_q31(mul_hl(gr, e1), 1));
        int32_t st = pack2(((int16_t)gn - (int16_t)g) >> 3, ((gn >> 16) - (g >> 16)) >> 3);
#if defined(__bfin__) && !defined(FELT_NO_ASM)
        __asm__ volatile(
            "I0 = %[o];\n\t"
            "I1 = %[o];\n\t"
            "I2 = %[b];\n\t"
            "P2 = 8 (X);\n\t"
            "R4 = [I2++];\n\t"
            "LSETUP (1f, 2f) LC1 = P2;\n"
            "1: R5.H = R4.L * %[w].H, R5.L = R4.H * %[w].L (T) || R0 = [I0++] || NOP;\n\t"
            "R4 = R4 +|+ R5 (S);\n\t"
            "R3 = R4.H * %[g].H, R2 = R4.L * %[g].L || R4 = [I2++] || NOP;\n\t"
            "R2 = R2 << 2 (S);\n\t"
            "R0 = R0 + R2 (S) || R5 = [I0++] || NOP;\n\t"
            "R3 = R3 << 2 (S) || [I1++] = R0 || NOP;\n\t"
            "R5 = R5 + R3 (S);\n"
            "2: %[g] = %[g] +|+ %[st] (S) || [I1++] = R5 || NOP;\n\t"
            : [g] "+d"(g)
            : [o] "a"(out), [b] "a"(buf), [st] "d"(st), [w] "d"(w)
            : "R0", "R2", "R3", "R4", "R5", "P2", "I0", "I1", "I2", "A0", "A1", "LC1", "LT1", "LB1", "ASTAT", "memory");
#else
        for (int k = 0; k < 8; k++) {
            int32_t b = add2(buf[k], pack_hh(mul_hl(buf[k], w), mul_ll(buf[k], w)));
            out[2 * k] = opz_add_q31(out[2 * k], opz_shl_q31(mul_ll(b, g), 2));
            out[2 * k + 1] = opz_add_q31(out[2 * k + 1], opz_shl_q31(mul_hh(b, g), 2));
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

/* Per block, each oscillator: its coefficient detuned and dithered to Q15, its level x the tilt, then decayed. No
 * branch: a jump costs more here than the arithmetic. */
__attribute__((noinline)) static void levels(State *s, Pair *p, const int16_t *tilt, const int32_t *det, uint32_t dith)
{
    const uint8_t *lay = k_lay[s->lay];
    int16_t *o = (int16_t *)p;
    uint32_t *pe = s->ec;
    fract32 *pa = s->a;
    for (int i = 0; i < NS; i++) {
        int c = lay[i];
        uint32_t ec = pe[i];
        fract32 lv = pa[i];
        int32_t a = mul_hl(lv, tilt[c & 15]) >> 16;
        pa[i] = lv - (mul16(lv >> 16, k_lam[ec & 31]) >> 3);
        o[(i & 1) + 2] = (int16_t)(ec >> 8 ? a : 0);
        o[i & 1] = (int16_t)((ec + (uint32_t)mul_hh((int32_t)ec, det[c >> 4]) + dith) >> 15);
        o += (i & 1) << 2;
    }
}

/* After a hardware loop storing to s_pr (the slot: external memory), before the OS or the next loop: a BF707 core can hang
 * when an interrupt returns into such a loop, and a CSYNC after it cures that (dev/docs/engines.md rule 12). */
static inline void csync(void)
{
#if defined(__bfin__)
    __asm__ volatile("CSYNC;" ::: "memory");
#endif
}

void render(fract32 *out, uint32_t pitch, int32_t pitchSlope, void *state, const uint32_t *params, ADSR *env)
{
    State *s = state;
    if (OPZ_ADSR_STAGE(env) == OPZ_STAGE_IDLE) return;
    s_cb->updateParametersADSR(env, params[OPZ_P_ATTACK], params[OPZ_P_DECAY], params[OPZ_P_SUSTAIN],
                               params[OPZ_P_RELEASE]);
    if (s->busy) return;        /* onNoteOn is setting the strike up: this block silent */

    uint32_t inc = pitch + ((uint32_t)pitchSlope << 5);                            /* the block's middle */
    if (pitchSlope < 0 ? inc > pitch : inc < pitch) inc = pitch;
    if (inc < 0x10000u) inc = 0x10000u;
    if (inc != s->inc_e) tune(s, inc);

    int32_t buf[OPZ_BLOCK_FRAMES + 1];                  /* + 1: the pipelined loops read one word ahead */
    s->dith = s->dith * 1664525u + 1013904223u;
    uint32_t dith = s->dith >> 17;                      /* the coefficients dithered to Q15: under one step */
    noise_block(buf, s);
    /* P1, live: each partial down the column x t more, t 0.5 .. 1 (the thump, column 10: as it is) */
    int32_t t = 16384 + (opz_param_u16(params[OPZ_P_P1]) >> 2);
    int32_t g = t > 25000 ? 32767 - (((t - 25000) * 3) >> 2) : 32767;              /* the bright end's loudness held */
    int16_t tilt[THUMP + 1];
    for (int k = 0; k < THUMP; k++) {
        tilt[k] = (int16_t)g;
        g = mul16(g, t) >> 16;
    }
    tilt[THUMP] = 32767;
    /* P2, live: the two strings' detune, down and up (Q31) */
    int32_t d = opz_mul_q31(opz_param_u16(params[OPZ_P_P2]) * DET_MAX, s->det << 23);
    const int32_t det[3] = { 0, -d, d };
    levels(s, s_pr, tilt, det, dith);
    csync();
    pairs_block(buf, s, s_pr);

    fract32 dl, dr, amp = s->amp;
    if (s->ramp) amp = (amp >> 2) * (4 - --s->ramp);
    opz_voice_gains(&s->gains, params, amp, opz_key_gain(inc), &dl, &dr);
    OPZ_ADSR_LEVEL(env) = out_block(out, buf, s, env, dl, dr);
}

OPZ_EXPORTS_INSTRUMENT();
