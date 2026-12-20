/*
 * upright — a felt piano for the OP-Z's synth tracks: its strings computed, not recorded (5 KB slot).
 *
 *   P1  tone       live: partial i x t^i, t from 0.6 (muffled, 0) to 1 (the felt's own spectrum, 255)
 *   P2  strings    the detune between each note's two strings: one (0) .. 8 cents apart (255): the shimmer
 *   ADSR           the host's, after the strings: decay long and sustain full; a soft attack, release as the pedal
 *
 * A note is 7 partials. The first three, where most of a felt piano's sound is, are each two strings detuned
 * against each other, one on the left, one on the right: they start in phase and drift apart, the beating and the
 * width of a real unison. Partials 4-7 are one string each, alternately left and right (below 150 Hz the upper four
 * spread to the 4th, 6th, 9th and 13th, so the bass keeps some body). Each string is a recursive "magic circle"
 * sine (two 16 x 16 multiplies a sample, no table, within 0.2 cents and 0.2 dB over 5 s), run at a constant half of
 * full scale with its level applied as a third multiply: pitch and decay stay exact at any level.
 *
 * Per note, from the pitch and the velocity (set up in onNoteOn, the render skipping that voice's block meanwhile):
 *   - the stiffness stretches the partials: f_k = k f0 (1 + B k^2 / 2), B rising from the bass to the treble
 *   - the felt's spectrum: k^-p (p 2.8 soft .. 1.6 hard) under a Gaussian roll-off past 2 .. 9 harmonics, the
 *     strike point at 1/7.4 of the string thinning the 7th
 *   - the decay: 12 s at C4, longer in the bass, 2^-1 an octave in the treble, a little faster for higher
 *     partials, the prompt sound eight times faster than the aftersound it gives way to
 *   - the felt's thud: 20 ms of noise low-passed at 2 .. 4 x the note (300 Hz .. 5 kHz), quiet, a little louder
 *     and brighter up the treble, where a piano's attack is most of its sound
 *   - the strings' detune (P2) full up to C4, 2^-0.6 an octave above: tighter unisons, no chorus in the treble
 * Per block the strings follow the pitch (bends, glides, the LFO) and P2. A circle's coefficient e = 2 sin(pi f / fs)
 * reaches 1 at 7.1 kHz: a pair with a string past it runs on e / 2, each product doubled (two more instructions a
 * string). Strings past 13.5 kHz (e 1.7, where the circle's ellipse would double its peak) are left out.
 *
 * The left and right sums share one word per sample (16 bits each: PACK and a dual saturating add, one instruction
 * each), so the stereo costs no more than mono did.
 *
 * Status: a prototype (in development) to hear the approach; not yet on a device.
 */
#include "opz_dsp.h"
#include "opz_engine.h"
#include "opz_env.h"

#define NP        7                     /* partials per voice */
#define NC        10                    /* circles: partials 1-3 as two strings each, 4-7 as one */
#define OSC_AMP   0x40000000            /* the circles run at half of full scale */
#define INC_MAX   1315000000u           /* 13.5 kHz: a circle's increment limit (e < 1.7) */
#define E_HALF    0x40000000            /* e >= 1 (sin >= 1/2, Q31): the circle runs on e / 2, doubled */
#define PI_4      1686629713            /* pi / 4, Q31 */
#define OCT_C4    1612374               /* log2 of C4's increment, Q16 */
#define LAM_C4    219                   /* C4's fundamental: T60 12 s, per block, Q18 */
#define LAM_MIN   60                    /* T60 44 s */
#define LAM_MAX   52428                 /* T60 50 ms */
#define KHZ_INC   2890138u              /* 44.1 kHz in Q16: (inc x this) >> 40 is a frequency in kHz, Q8 */
#define NZ_DECAY  30500                 /* the thud, per block: 20 ms, Q15 */
#define SUM_PEAK  0x44000000            /* the partials' levels add up to 0.53 of full scale */
#define INC_150   14606u                /* 150 Hz, >> 10: below it the upper partials spread out */
#define DET_MAX   76                    /* P2's spread: 4 cents each way at 255 (Q31 per u16 step) */

/* The partials' numbers, from the middle of the keyboard up and below 150 Hz, and for each the strike point
 * 0.3 + 0.7 |sin(pi k / 7.4)| (Q15) and log2 k (Q16). */
static const uint8_t k_num[2][NP] = { { 1, 2, 3, 4, 5, 6, 7 }, { 1, 2, 3, 4, 6, 9, 13 } };
static const int16_t k_comb[2][NP] = { { 19278, 27048, 31762, 32581, 29362, 22674, 13706 },
                                       { 19278, 27048, 31762, 32581, 22674, 20210, 24426 } };
static const int32_t k_log2[2][NP] = { { 0, 65536, 103872, 131072, 152170, 169408, 183983 },
                                       { 0, 65536, 103872, 131072, 169408, 207744, 242516 } };

typedef struct State {
    int32_t x[NC], y[NC];       /* the circles: 0/1, 2/3, 4/5 the two strings of partials 1-3, 6-9 partials 4-7 */
    int32_t ec[NP];             /* the partials' coefficients 2 sin(pi f / fs) / 2, Q31 (0: none) */
    fract32 a[NP];              /* the partials' levels, Q31 */
    uint16_t lam[NP];           /* their prompt decays per block, Q18 (the aftersound's a fifth) */
    fract32 half_b;             /* B / 2, Q31 */
    fract32 prompt;             /* 1 at the strike, falling: the prompt decay's share */
    fract32 nz, nlp;            /* the thud's level and its low-pass state */
    uint32_t seed, dith, inc_e;
    fract32 amp, track_gain;
    OpzGains gains;
    uint16_t ng;                /* the thud's low-pass coefficient, Q15 */
    uint16_t dsc;               /* the strings' detune scale by register, Q15 (tighter in the treble) */
    uint8_t busy, vel, low;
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
    s->seed = 0x2545f491u + track;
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

/* log2(inc) in Q16, within 0.005 octave. */
__attribute__((noinline)) static int32_t log2_q16(uint32_t inc)
{
    int n = opz_norm32((int32_t)inc);
    int32_t x = (int32_t)(((inc << n) - 0x40000000u) >> 14);
    return ((30 - n) << 16) + x + ((((int32_t)(((uint32_t)x * (uint32_t)(65536 - x)) >> 16)) * 22715) >> 16);
}

/* Partial number k's increment: inc k (1 + B k^2 / 2), or 0 past INC_MAX. */
static uint32_t partial_inc(const State *s, uint32_t inc, int k)
{
    uint32_t hi = opz_mul_u32_shr16(inc, (uint32_t)k) >> 16;                       /* the high word of inc k */
    if (hi || inc * (uint32_t)k > INC_MAX) return 0;
    uint32_t stretch = (uint32_t)opz_mul_q31(s->half_b, k * k << 16) + 65536u;     /* Q16 */
    uint32_t pi = opz_mul_u32_shr16(inc * (uint32_t)k, stretch);
    return pi > INC_MAX ? 0 : pi;
}

/* The note's partials: the felt's spectrum, the decays, the thud. From onNoteOn, the render skipping the voice. */
static void strike(State *s, uint32_t inc)
{
    int low = (inc >> 10) < INC_150;
    s->low = (uint8_t)low;
    int32_t oct = log2_q16(inc) - OCT_C4;                                         /* octaves from C4, Q16 */
    int32_t lb = clampi((oct * 59) >> 6, -86000, 255000);                           /* B: x 2^0.9 an octave */
    s->half_b = (fract32)opz_mul_u32_shr16(opz_exp2_q16(lb), 107374u);             /* 5e-5 x 2^lb, Q31 */
    /* the felt: bright = velocity (Q14, 0..1), the roll-off k^-p with p 2.8 .. 1.6 (0.3 less an octave above C4,
     * down to 0.9), a Gaussian past 2 .. 9 harmonics (3 more an octave above C4): the treble's harder hammers */
    int32_t v15 = (s->vel * 258) & 0x7fff, bright = v15 >> 1;
    int32_t tr = oct > 0 ? oct : 0;                                                /* octaves above C4, Q16 */
    int32_t p = clampi(183501 - ((bright * 78643) >> 14) - ((tr * 19661) >> 16), 58982, 183501);
    int32_t c = 131072 + ((bright * 458752) >> 14) + tr * 3;                       /* 2 + 7 bright + 3 / octave */
    uint32_t invc = opz_div_one_by((uint32_t)c >> 4);                              /* 2^35 / c */
    /* the decay: T60 12 s at C4, x 2^-0.65 an octave, 2^-1 above C4 (the treble rings short) */
    int32_t treble = oct > 0 ? oct : 0;                                            /* octaves above C4, Q16 */
    int32_t lam1 = (int32_t)((LAM_C4 * opz_exp2_q16(((oct * 42) >> 6) + ((treble * 23) >> 6))) >> 16);
    int32_t sum = 0;
    for (int i = 0; i < NP; i++) {
        int k = k_num[low][i];
        uint32_t pi = partial_inc(s, inc, k);
        if (!pi) {
            s->a[i] = 0;
            s->lam[i] = 0;
            continue;
        }
        int32_t r = (int32_t)(((uint32_t)k * (invc >> 3)) >> 16);                  /* k / c, Q16 */
        int32_t rr = (int32_t)(((uint32_t)r * (uint32_t)r) >> 16);
        int32_t e = -(int32_t)opz_mul_u32_shr16((uint32_t)p, (uint32_t)k_log2[low][i]) - (rr > 0x7ffff ? 0x7ffff : rr);
        int32_t amp = (int32_t)((opz_exp2_q16(e) * (uint32_t)k_comb[low][i]) >> 1);  /* Q30 */
        s->a[i] = amp;
        sum += amp >> 6;
        /* the partial's decay: the fundamental's x (1 + 0.16 (k - 1)), + 6e-4 per kHz^2 */
        uint32_t khz = opz_mul_u32_shr16(pi, KHZ_INC) >> 24;                        /* kHz, Q8 */
        int32_t lam = lam1 + (((lam1 * (k - 1)) * 5) >> 5) + (int32_t)((khz * khz * 160u) >> 16);
        s->lam[i] = (uint16_t)clampi(lam, LAM_MIN, LAM_MAX);
    }
    uint32_t sc = opz_div_one_by((uint32_t)(sum > 1 ? sum : 1));                  /* 2^31 / sum */
    for (int i = 0; i < NP; i++) {
        uint32_t ratio = opz_mul_u32_shr16((uint32_t)(s->a[i] >> 6), sc);            /* a / sum, Q15 */
        s->a[i] = opz_mul_q31((fract32)(ratio << 16), SUM_PEAK);
    }
    /* every string from rest in the same phase: they drift apart by their detune */
    for (int i = 0; i < NC; i++) {
        s->x[i] = 0;
        s->y[i] = OSC_AMP;
    }
    s->prompt = OPZ_ONE;
    /* the thud: v^2 x 0.03 of full scale, x (1 + 0.75 octave above C4) */
    s->nz = opz_mul_q31(opz_mul_q31(v15 << 16, v15 << 16), 64424509 + treble * 491);
    /* its cutoff follows the note: f0 x (2 .. 4 by velocity), 300 Hz .. 5 kHz (g ~ 2 pi fc / fs) */
    int32_t f0 = (int32_t)(opz_mul_u32_shr16(inc, 44100u) >> 16);                 /* Hz */
    int32_t fc = clampi((f0 * (32768 + bright * 2)) >> 14, 300, 5000);
    s->ng = (uint16_t)((fc * 4670) >> 10);
    /* the strings' detune: full to C4, 2^-0.6 an octave above */
    s->dsc = (uint16_t)clampi((int32_t)(opz_exp2_q16(-((treble * 38) >> 6)) >> 1), 0, 32767);
    s->nlp = 0;
    s->inc_e = 0;
}

void onNoteOn(int note, uint8_t velocity, void *state, const uint32_t *params)
{
    (void)params;
    State *s = state;
    s->busy = 1;                /* render skips the voice until the strike is set up */
    __asm__ volatile("" ::: "memory");
    s->amp = opz_mul_q31(opz_velocity_q31(velocity), s->track_gain);
    s->vel = velocity;
    s->gains.started = 0;
    strike(s, opz_note_inc(note));
    __asm__ volatile("" ::: "memory");
    s->busy = 0;
}

void onNoteOff(int note, void *state)
{
    (void)note; (void)state;
}

/* Two circles into buf, the first into the left half of each word, the second into the right: x += e y, y -= e x;
 * out += a x. e and a packed: the first circle's in the low halves, the second's in the high. `half` is a constant
 * at each call: then e holds e / 2 (a circle past 7.1 kHz, e from 1 to 1.7) and each product is doubled. */
__attribute__((always_inline)) static inline void pair_loop(int32_t *buf, State *s, int c, int32_t e, int32_t a,
                                                            int half)
{
    int32_t x0 = s->x[c], y0 = s->y[c], x1 = s->x[c + 1], y1 = s->y[c + 1];
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        x0 += mul_hl(y0, e) << half;
        y0 -= mul_hl(x0, e) << half;
        x1 += mul_hh(y1, e) << half;
        y1 -= mul_hh(x1, e) << half;
        buf[i] = add2(buf[i], pack_hh(mul_hl(x0, a), mul_hh(x1, a)));
    }
    s->x[c] = x0;
    s->y[c] = y0;
    s->x[c + 1] = x1;
    s->y[c + 1] = y1;
}

__attribute__((noinline)) static void pair_block(int32_t *buf, State *s, int c, int32_t e, int32_t a)
{
    pair_loop(buf, s, c, e, a, 0);
}

__attribute__((noinline)) static void pair_block_half(int32_t *buf, State *s, int c, int32_t e, int32_t a)
{
    pair_loop(buf, s, c, e, a, 1);
}

/* The thud into both halves of buf (written, not added), or silence. */
__attribute__((noinline)) static void thud_block(int32_t *buf, State *s)
{
    if (s->nz < 0x8000) {
        for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) buf[i] = 0;
        return;
    }
    uint32_t seed = s->seed;
    int32_t lvl = s->nz >> 16, g = s->ng;
    fract32 lp = s->nlp;
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        seed = seed * 1664525u + 1013904223u;
        lp += mul16((mul16((int32_t)seed >> 16, lvl) - lp) >> 16, g);
        buf[i] = pack_hh(lp, lp);
    }
    s->seed = seed;
    s->nlp = lp;
    s->nz = mul16(s->nz >> 16, NZ_DECAY);
}

/* The host's envelope stepped per 4 samples (r = c^4 level, level = r + (1 - r^3) s (1 + c + c^2 + c^3)), its level
 * at each group's start and end; the left and right gains x the envelope x 2 packed in one word (Q15 halves), ramped
 * across each group; per sample each half of buf x its gain ADDed into out, x 4. Returns the envelope's last level. */
__attribute__((noinline)) static fract32 out_block(fract32 *out, const int32_t *buf, State *s, ADSR *env, fract32 dl,
                                                   fract32 dr)
{
    fract32 level = OPZ_ADSR_LEVEL(env), coef = OPZ_ADSR_COEF(env), step = OPZ_ADSR_STEP(env);
    fract32 c2 = opz_mul_q31(coef, coef), c4 = opz_mul_q31(c2, c2);
    fract32 s4 = opz_mul_q31(opz_mul_q31(step, (OPZ_ONE >> 1) + (coef >> 1)), (OPZ_ONE >> 1) + (c2 >> 1));
    s4 = opz_shl_q31(s4, 2);
    fract32 gl = s->gains.l, gr = s->gains.r;
    int32_t g = pack2(opz_shl_q31(mul16(gl >> 16, level >> 16), 1) >> 16,
                      opz_shl_q31(mul16(gr >> 16, level >> 16), 1) >> 16);
    for (int grp = 0; grp < OPZ_BLOCK_FRAMES / 4; grp++) {
        fract32 r = opz_mul_q31(c4, level);
        int32_t r16 = r >> 16;
        level = opz_add_q31(r, opz_mul_q31(OPZ_ONE - mul16(mul16(r16, r16) >> 16, r16), s4));
        gl = opz_add_q31(gl, dl << 2);
        gr = opz_add_q31(gr, dr << 2);
        int32_t e1 = level >> 16;
        int32_t l1 = opz_shl_q31(mul16(gl >> 16, e1), 1) >> 16, r1 = opz_shl_q31(mul16(gr >> 16, e1), 1) >> 16;
        int32_t st = pack2((l1 - (int16_t)g) >> 2, (r1 - (g >> 16)) >> 2);
        const int32_t *b = buf + 4 * grp;
        fract32 *o = out + 8 * grp;
        for (int k = 0; k < 4; k++) {
            o[2 * k] = opz_add_q31(o[2 * k], opz_shl_q31(mul_ll(b[k], g), 2));
            o[2 * k + 1] = opz_add_q31(o[2 * k + 1], opz_shl_q31(mul_hh(b[k], g), 2));
            g = add2(g, st);
        }
        g = pack2(l1, r1);
    }
    s->gains.l = gl;
    s->gains.r = gr;
    return level;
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
    if (inc > 0x7fff0000u) inc = 0x7fff0000u;

    /* the partials' coefficients when the pitch moved: 2 sin(pi f / fs) (a - a^3/6 + a^5/120 - a^7/5040) */
    if (inc != s->inc_e) {
        s->inc_e = inc;
        for (int i = 0; i < NP; i++) {
            uint32_t pi = partial_inc(s, inc, k_num[s->low][i]);
            if (!pi) {
                s->ec[i] = 0;
                continue;
            }
            fract32 a = opz_shl_q31(opz_mul_q31((fract32)(pi >> 1), PI_4), 2);      /* pi f / fs, Q31 */
            int32_t a16 = a >> 16, a2 = mul16(a16, a16) >> 16, a3 = mul16(a2, a16) >> 16; /* small terms, 16 bits */
            int32_t a5 = mul16(a3, a2) >> 16, a7 = mul16(a5, a2) >> 16;
            s->ec[i] = a - mul16(a3, 5461) + mul16(a5, 273) - mul16(a7, 7);             /* sin a = e / 2 */
        }
    }

    /* per block: the coefficients dithered to Q15; each partial's level decays, prompt then aftersound */
    s->dith = s->dith * 1664525u + 1013904223u;
    uint32_t dith = s->dith >> 17;                                                  /* under one Q15 step */
    fract32 f = (OPZ_ONE / 8) + opz_mul_q31(s->prompt, 0x70000000);                 /* 1/8 + 7/8 prompt */
    s->prompt = opz_mul_q31(s->prompt, OPZ_ONE - ((int32_t)s->lam[0] << 14));    /* gone by T60 / 3 */
    for (int i = 0; i < NP; i++) s->a[i] = opz_mul_q31(s->a[i], OPZ_ONE - opz_mul_q31((fract32)s->lam[i] << 13, f));

    int32_t buf[OPZ_BLOCK_FRAMES];
    thud_block(buf, s);
    /* P1, live: partial i's level x t^i, t 0.6 .. 1; each of the first three's two strings at half its level */
    int32_t t = 19661 + ((opz_param_u16(params[OPZ_P_P1]) * 13107) >> 16), g = 32767;   /* Q15 */
    int32_t lv[NP];
    for (int i = 0; i < NP; i++) {
        lv[i] = mul16(s->a[i] >> 16, g) >> 16;
        g = mul16(g, t) >> 16;
    }
    /* the strings: partials 1-3 detuned -+ P2 (0 .. 4 cents each way: e (1 -+ d), d under 0.24 %, its error well under
     * a cent), dithered to Q15 */
    fract32 dq = opz_mul_q31(opz_param_u16(params[OPZ_P_P2]) * DET_MAX, s->dsc << 16); /* d, Q31 */
    for (int c = 0; c < NC; c += 2) {
        int i = c < 6 ? c >> 1 : c - 3;                                             /* the circle's partial */
        int32_t ea = s->ec[i], eb = c < 6 ? ea : s->ec[i + 1];
        int32_t d = c < 6 ? opz_mul_q31(ea, dq) : 0;
        int32_t a0 = c < 6 ? lv[i] >> 1 : lv[i], a1 = c < 6 ? a0 : lv[i + 1];
        if (!(ea | eb)) continue;
        int half = ea >= E_HALF || eb >= E_HALF, sh = 15 + half;     /* a pair past 7.1 kHz runs on e / 2 */
        int32_t e0 = ea ? (int32_t)(((uint32_t)(ea - d) + (dith << half)) >> sh) : 0;
        int32_t e1 = eb ? (int32_t)(((uint32_t)(eb + d) + (dith << half)) >> sh) : 0;
        e0 = e0 > 32767 ? 32767 : e0;
        e1 = e1 > 32767 ? 32767 : e1;
        if (half) pair_block_half(buf, s, c, pack2(e0, e1), pack2(a0, a1));
        else pair_block(buf, s, c, pack2(e0, e1), pack2(a0, a1));
    }

    fract32 dl, dr;
    opz_voice_gains(&s->gains, params, s->amp, opz_key_gain(inc), &dl, &dr);
    OPZ_ADSR_LEVEL(env) = out_block(out, buf, s, env, dl, dr);
}

OPZ_EXPORTS_INSTRUMENT();
