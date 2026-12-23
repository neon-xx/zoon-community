/*
 * bluedwarf — a digital polysynth in the spirit of the English VAs of the late 1990s and their small descendants
 * (Novation's Supernova, MiniNova, Circuit): stacked saws, a virtual sync, a rubbery filter. For pads, keys and arps
 * first, on the chord, lead, arp and bass tracks (5 KB slot).
 *
 *   P1  shape      one sweep, nine rows, linear between, each at the loudness of the others (within 0.3 dB):
 *                  0         soft: nearly one saw, a ceiling on the filter 1.5 octaves over the note
 *                  32 .. 96  the ceiling lifts, four detuned saws rise around the centre one
 *                  128       the widest stack: +- 20 cents, breathing slowly (0.3 Hz, an eighth of the detune)
 *                  160       the outer two have left (before the sync starts: both at once would cost the most)
 *                  .. 255    the centre saw synced to a master at the note's pitch that isn't heard, itself up to 2.1
 *                            octaves over it
 *   P2  motion     0         the filter stays where it is
 *                  .. 128    the swell: it opens with the amplitude's envelope, from up to 3 octaves down
 *                  .. 255    the snap: closed by 3 octaves, thrown open by 5 on each note-on, back in 260 .. 90 ms; the
 *                            sync's pitch goes with it. Legato notes don't snap. Never closed past a quarter octave
 *                            over the note, so no note is lost
 *   filter         its own (plug flag 0x04, the OS's is off): 0 .. 128 a 4-pole low-pass from 25 Hz to open, tracking
 *                  half the keyboard; past 128 a high-pass rises, 6 dB an octave, for thin pads
 *   resonance      to self-oscillation in the top fifth
 *   velocity       level, and the filter: -1 .. +0.3 octaves
 *
 * The saws: PolyBLEP, lucina's wrap finder. The centre is in both sides, the four around it two a side: in mono, on the
 * OP-Z's own speaker, two saws alone would beat to silence. They run on across notes, so no two attacks are alike.
 * The sync takes a sample at a time: each step, the saw's own or the master's, corrected by its height, the correction
 * of a step after the block's last sample carried to the next, and the mean of the cut last cycle taken off.
 *
 * The filter is lucina's ladder in two lanes, left and right at once on the Blackfin's two multipliers: 28 instructions a
 * sample for the two. The saws and the output work on both sides at once too: the same bits as the C beside them
 * (BD_NO_ASM, `opz cycles`' hashes).
 *
 * Above 3 kHz the outer saws fade (gone at 4.5 kHz), the synced saw stays under 10 kHz.
 *
 * CPU (`opz cycles`): 125 cycles per sample per voice, worst mean 138, worst block 145; with the high-pass on (the filter
 * knob past 128, forced with --define BD_FORCE_HP) 142 and 150 across P1; the soak's costliest render 151 (budget:
 * target 150, sustained 167, one block 188).
 *
 * Built with -mspecld-anomaly and -mcsync-anomaly (plug.json cflags, dev/docs/engines.md rule 10).
 *
 * Status: in development; not yet on a device.
 */
#include "opz_dsp.h"
#include "opz_engine.h"
#include "opz_env.h"

#define ROWS      9                     /* P1's rows, every 32 bytes */
#define P_MID     32896                 /* opz_param_u16 of byte 128 */
#define OCT_PER_U16  21                 /* the filter knob: 25 Hz x 2^(10.5 octaves x the lower half's travel) */
#define OCT_MAX   607308                /* 15.4 kHz over 25 Hz, octaves Q16 */
#define OCT_MIN   (-131072)
#define OCT_F0    1390357               /* log2 of 25 Hz's increment, Q16 */
#define OCT_C4    1612374               /* log2 of C4's */
#define W_LOG2E   86214u                /* 2 pi 25 / 44100 x log2 e, Q24 */
#define TOP_FADE  292174000u            /* 3 kHz: the outer saws start fading */
#define TOP_GONE  438261000u            /* 4.5 kHz: gone */
#define SYNC_TOP  974000000u            /* the synced saw's highest increment, 10 kHz */
#define DRIFT     29000u                /* 0.3 Hz, per block: the stack's slow breathing */
#define OUT_GAIN  25400                 /* the loudness, Q15 */

/* P1's rows: the centre saw's level and each inner and outer one's (Q15), the detune (Q15 of k_cents), the filter's
 * ceiling over the note and the sync's pitch over it (octaves, Q8). */
static const int16_t k_a[ROWS]    = { 7153, 5355, 4060, 3017, 2530, 3600, 4145, 3998, 3715 };
static const int16_t k_b[ROWS]    = { 785, 1198, 2300, 2504, 2400, 2350, 1363, 1263, 1173 };
static const int16_t k_c[ROWS]    = { 0, 0, 880, 1926, 2530, 0, 0, 0, 0 };
static const int16_t k_det[ROWS]  = { 9000, 10000, 12000, 16000, 26000, 20000, 14000, 14000, 14000 };
static const int16_t k_cap[ROWS]  = { 380, 680, 1050, 1700, 2560, 2560, 2560, 2560, 2560 };
static const int16_t k_sync[ROWS] = { 0, 0, 0, 0, 0, 0, 220, 370, 540 };
/* the detune of the centre saw (none) and of the four around it, left and right (Q31 >> 16 of the increment at full
 * scale: cents x 18.9) */
static const int16_t k_cents[5] = { 0, -170, 147, 351, -378 };
/* lucina's: the feedback that self-oscillates the ladder at 1.2 x its threshold, by the coefficient (Q15), k / 8 */
static const int16_t k_kmax[9] = { 19661, 20076, 21205, 22602, 22766, 22345, 19605, 14819, 14819 };

typedef struct State {
    uint32_t ph[5];             /* the saws: the centre (the sync's master), an inner pair, an outer one (left, right) */
    uint32_t ps;                /* the centre's own phase, under sync */
    int32_t w[12];              /* the filter: per stage its left and right (Q31), then both high halves in a word */
    int32_t fb;                 /* its output, fed back: left low, right high */
    int32_t hl, hr;             /* the high-pass */
    int32_t carry;              /* the synced saw's step correction for the next block's first sample */
    uint32_t drift;
    fract32 pl, g;              /* the snap, 1 at a note-on; the filter's coefficient at the last block's end */
    fract32 amp, track_gain;
    OpzGains gains;
    int16_t vel;
    uint8_t fresh;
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
    uint32_t seed = 0x2545f491u + track * 0x9e3779b9u;
    for (int k = 0; k < 5; k++) {
        seed = seed * 1664525u + 1013904223u;
        s->ph[k] = seed;
    }
    s->ps = s->ph[0];
    s->drift = seed;
    s->fresh = 1;
}

/* The saws run on across notes (no two attacks alike); the snap restarts on a note-on, not on a legato note. */
void onNoteOn(int note, uint8_t velocity, void *state, const uint32_t *params)
{
    (void)note; (void)params;
    State *s = state;
    s->amp = opz_mul_q31(opz_velocity_q31(velocity), s->track_gain);
    s->vel = velocity;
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

/* Both halves subtracted, multiplied by a's, saturated: the C of the two-lane loops below. */
static inline int32_t sat16(int32_t x) { return clampi(x, -32768, 32767); }
static inline int32_t lo16(int32_t x) { return (int16_t)x; }
static inline int32_t sub2(int32_t a, int32_t b) { return pack2(sat16(lo16(a) - lo16(b)), sat16((a >> 16) - (b >> 16))); }

__attribute__((noinline)) static uint32_t exp2_q16(int32_t x) { return opz_exp2_q16(x); }
__attribute__((noinline)) static uint32_t one_by(uint32_t n) { return opz_div_one_by(n); }
__attribute__((noinline)) static uint32_t mul_shr16(uint32_t a, uint32_t b) { return opz_mul_u32_shr16(a, b); }

/* ---- the saws --------------------------------------------------------------------------------------------------- */

/* A left and a right saw added into buf (words: left low, right high), naive: a the level, Q15 in both halves. */
__attribute__((noinline)) static void saws_block(int32_t *buf, uint32_t p0, uint32_t p1, uint32_t i0, uint32_t i1,
                                                 int32_t a)
{
    int32_t v0 = (int32_t)(p0 ^ 0x80000000u), v1 = (int32_t)(p1 ^ 0x80000000u);
#if defined(__bfin__) && !defined(BD_NO_ASM)
    __asm__ volatile(
        "I0 = %[b];\n\t"
        "I1 = %[b];\n\t"
        "P2 = 64 (X);\n\t"
        "R3 = [I0++];\n\t"
        "LSETUP (1f, 2f) LC0 = P2;\n"
        "1: R2 = PACK(%[v1].H, %[v0].H);\n\t"
        "R2.H = R2.H * %[a].H, R2.L = R2.L * %[a].L (T);\n\t"
        "R3 = R3 +|+ R2 (S);\n\t"
        "%[v0] = %[v0] + %[i0] (NS) || [I1++] = R3 || R3 = [I0++];\n"
        "2: %[v1] = %[v1] + %[i1];\n\t"
        : [v0] "+d"(v0), [v1] "+d"(v1)
        : [b] "a"(buf), [a] "d"(a), [i0] "d"(i0), [i1] "d"(i1)
        : "R2", "R3", "P2", "I0", "I1", "A0", "A1", "LC0", "LT0", "LB0", "ASTAT", "memory");
#else
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        buf[i] = add2(buf[i], pack_hh(mul_hl(v0, a), mul_hh(v1, a)));
        v0 = (int32_t)((uint32_t)v0 + i0);
        v1 = (int32_t)((uint32_t)v1 + i1);
    }
#endif
}

/*
 * The PolyBLEP of one saw on one side of buf (b: its first half word, every other one its), from lucina: every wrap of
 * a phase that starts the block at p0 and moves by inc (2^16 <= inc < 2^31) takes h x^2 off the sample before it and
 * adds h (1 - x)^2 to the one after, x the post sample's phase in increments. buf[-1] and buf[64] must exist (guards).
 */
__attribute__((noinline)) static void blep_wraps(int16_t *b, uint32_t p0, uint32_t inc, int32_t h)
{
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
    int32_t rr = (int32_t)((r > 65535 ? 65535 : r) >> 1), sq = sh + 1;
    int16_t *p = b + 2 * (int32_t)j;
    for (int k = 0; k < n; k++) {
        int32_t x = mul16((int32_t)(q >> sq), rr) >> 15;
        x = x > 32767 ? 32767 : x;
        int32_t u = 32767 - x;
        p[-2] = (int16_t)(p[-2] - (mul_hl(mul16(x, x), h) >> 16));
        p[0] = (int16_t)(p[0] + (mul_hl(mul16(u, u), h) >> 16));
        uint32_t c = q < rem;                            /* the period's remainder not reached: one sample more */
        q = q - rem + (inc & (0u - c));
        p += 2 * (P + c);
    }
}

/* One over an increment, for a phase / increment in Q15: ((q >> sh) x r) >> 15. */
typedef struct Rec {
    int32_t sh, r;
} Rec;
static Rec rec_of(uint32_t inc)
{
    Rec c;
    int sh = 15 - opz_norm32((int32_t)inc);
    uint32_t r = one_by(inc >> sh);                      /* 2^31 / (inc >> sh), in (2^15, 2^16] */
    c.sh = sh + 1;
    c.r = (int32_t)((r > 65535 ? 65535 : r) >> 1);
    return c;
}
static inline int32_t frac(uint32_t q, const Rec *c)
{
    int32_t x = mul16((int32_t)(q >> c->sh), c->r) >> 15;
    return x > 32767 ? 32767 : x;
}

/*
 * The centre saw under virtual sync, into both halves of buf (written, not added): a master at the note's own pitch (m,
 * im) that is not heard puts it (p, is) back to 0 at each of its wraps. Each step, the saw's own or the master's, takes
 * its PolyBLEP, sized by its height. dc is added: the mean the cut-short last cycle leaves.
 */
__attribute__((noinline)) static void sync_block(int32_t *buf, State *s, uint32_t im, uint32_t is, int32_t a, int32_t dc)
{
    Rec rm = rec_of(im), rs = rec_of(is);
    uint32_t m = s->ph[0], p = s->ps;
    int32_t carry = s->carry;
    int32_t is15 = (int32_t)(is >> 16);
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        int32_t v0 = (mul16((int32_t)(p ^ 0x80000000u) >> 16, a) >> 16) + carry + dc;
        carry = 0;
        uint32_t m1 = m + im, p1 = p + is;
        if (m1 < im || p1 < is) {                        /* a step between this sample and the next */
            int32_t before = 0;
            uint32_t full = p1 < is;                     /* the saw's own wrap */
            if (m1 < im) {
                int32_t d = frac(m1, &rm);               /* the time since the master's wrap, Q15 */
                uint32_t since = (uint32_t)(d * is15) << 1;                       /* the saw's phase now */
                uint32_t top = p1 - since;               /* its phase at the reset */
                full = top < p;                          /* its own wrap came first, before the reset */
                int32_t h = mul16(a, (int32_t)(top >> 17)) >> 16, u = 32767 - d;   /* the reset's height */
                before += mul_hl(mul16(d, d), h) >> 16;
                carry += mul_hl(mul16(u, u), h) >> 16;
                p1 = full ? since + top : p1;            /* for the own wrap's place: as if not reset */
                if (full) {
                    int32_t x = frac(p1 < is ? p1 : is - 1, &rs), v = 32767 - x;
                    before += mul_hl(mul16(x, x), a) >> 16;
                    carry += mul_hl(mul16(v, v), a) >> 16;
                }
                p1 = since;
            } else if (full) {
                int32_t x = frac(p1, &rs), v = 32767 - x;
                before += mul_hl(mul16(x, x), a) >> 16;
                carry += mul_hl(mul16(v, v), a) >> 16;
            }
            v0 -= before;
        }
        buf[i] = pack2(v0, v0);
        m = m1;
        p = p1;
    }
    s->ph[0] = m;
    s->ps = p;
    s->carry = carry;
}

/* ---- the filter --------------------------------------------------------------------------------------------------- */

/*
 * Left and right at once: buf's words (Q15 halves) less the fed-back output x k, through x - x |x| / 2, then four
 * one-poles (y += g (x - y), the states Q31, the differences 16 bits), the output averaged with the sample before (a
 * zero at Nyquist, in and out of the loop): lucina's ladder in two lanes. The output goes one sample late, from
 * buf[-1] on. g holds 8 samples. On the Blackfin 28 instructions a sample for the two, the same bits as the C.
 */
__attribute__((noinline)) static void filter_block(int32_t *buf, State *s, fract32 g, fract32 dg, int32_t kq)
{
    int32_t *w = s->w, fb = s->fb;
    for (int grp = 0; grp < OPZ_BLOCK_FRAMES / 8; grp++) {
        g += dg;
        int32_t kg = pack2(kq, g >> 16);
#if defined(__bfin__) && !defined(BD_NO_ASM)
        __asm__ volatile(
            "R7 = %[kg];\n\t"
            "R6 = %[fb];\n\t"
            "P0 = %[b];\n\t"
            "I1 = P0;\n\t"
            "P0 += -4;\n\t"
            "P1 = %[w];\n\t"
            "I2 = P1;\n\t"
            "I0 = P1;\n\t"
            "I0 += 4;\n\t"
            "I0 += 4;\n\t"
            "P2 = 8 (X);\n\t"
            "M3 = P2;\n\t"
            "R0 = 12 (X);\n\t"
            "M1 = R0;\n\t"
            "R0 = -36 (X);\n\t"
            "M2 = R0;\n\t"
            "R0 = -40 (X);\n\t"
            "M0 = R0;\n\t"
            "LSETUP (1f, 2f) LC1 = P2;\n\t"
            "1: R0.H = R6.H * R7.L, R0.L = R6.L * R7.L (T) || [P0++] = R6 || R1 = [I1++];\n\t"
            "R0 = R0 << 3 (V, S) || R4 = [I2++] || NOP;\n\t"
            "R0 = R1 -|- R0 (S) || R5 = [I2++M3] || NOP;\n\t"
            "R1 = ABS R0 (V) || R2 = [I0++M1] || NOP;\n\t"
            "R1.H = R0.H * R1.H, R1.L = R0.L * R1.L (T);\n\t"
            "R1 = R1 >>> 1 (V);\n\t"
            "R0 = R0 -|- R1 (S);\n\t"
            /* stage 1 */
            "R0 = R0 -|- R2 (S);\n\t"
            "R1 = R0.H * R7.H, R0 = R0.L * R7.H;\n\t"
            "R4 = R4 + R0 (S) || R2 = [I0++M1] || NOP;\n\t"
            "R5 = R5 + R1 (S) || [P1++] = R4 || NOP;\n\t"
            "R3 = PACK(R5.H, R4.H) || [P1++] = R5 || R4 = [I2++];\n\t"
            /* stage 2 */
            "R0 = R3 -|- R2 (S) || [P1++] = R3 || R5 = [I2++M3];\n\t"
            "R1 = R0.H * R7.H, R0 = R0.L * R7.H;\n\t"
            "R4 = R4 + R0 (S) || R2 = [I0++M1] || NOP;\n\t"
            "R5 = R5 + R1 (S) || [P1++] = R4 || NOP;\n\t"
            "R3 = PACK(R5.H, R4.H) || [P1++] = R5 || R4 = [I2++];\n\t"
            /* stage 3 */
            "R0 = R3 -|- R2 (S) || [P1++] = R3 || R5 = [I2++M3];\n\t"
            "R1 = R0.H * R7.H, R0 = R0.L * R7.H;\n\t"
            "R4 = R4 + R0 (S) || R2 = [I0++M2] || NOP;\n\t"
            "R5 = R5 + R1 (S) || [P1++] = R4 || NOP;\n\t"
            "R3 = PACK(R5.H, R4.H) || [P1++] = R5 || R4 = [I2++];\n\t"
            /* stage 4 */
            "R0 = R3 -|- R2 (S) || [P1++] = R3 || R5 = [I2++M0];\n\t"
            "R1 = R0.H * R7.H, R0 = R0.L * R7.H;\n\t"
            "R4 = R4 + R0 (S);\n\t"
            "R5 = R5 + R1 (S) || [P1++] = R4 || NOP;\n\t"
            "R3 = PACK(R5.H, R4.H) || [P1++] = R5 || NOP;\n\t"
            "R6 = R3 +|+ R2, R0 = R3 -|- R2 (ASR) || [P1] = R3 || NOP;\n\t"
            "2: P1 += -44;\n\t"
            "%[fb] = R6;\n\t"
            : [fb] "+a"(fb)
            : [kg] "a"(kg), [b] "a"(buf), [w] "a"(w)
            : "R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7", "P0", "P1", "P2", "I0", "I1", "I2", "M0", "M1", "M2", "M3",
              "A0", "A1", "LC1", "LT1", "LB1", "ASTAT", "memory");
#else
        for (int i = 0; i < 8; i++) {
            int32_t in = buf[i];
            buf[i - 1] = fb;
            int32_t f0 = sat16(shl(mul_ll(fb, kg) >> 16, 3)), f1 = sat16(shl(mul_hl(fb, kg) >> 16, 3));
            int32_t x = sub2(in, pack2(f0, f1));
            int32_t x0 = lo16(x), x1 = x >> 16;
            x = sub2(x, pack2(mul16(x0, sat16(x0 < 0 ? -x0 : x0)) >> 17, mul16(x1, sat16(x1 < 0 ? -x1 : x1)) >> 17));
            int32_t old = 0;
            for (int k = 0; k < 12; k += 3) {
                old = w[k + 2];
                int32_t d = sub2(x, old);
                w[k] = opz_add_q31(w[k], mul16(lo16(d), kg >> 16));
                w[k + 1] = opz_add_q31(w[k + 1], mul16(d >> 16, kg >> 16));
                x = w[k + 2] = pack_hh(w[k], w[k + 1]);
            }
            fb = pack2((lo16(x) + lo16(old)) >> 1, ((x >> 16) + (old >> 16)) >> 1);
        }
#endif
        buf += 8;
    }
    s->fb = fb;
}

/* The high-pass past the filter knob's centre: a one-pole a side taken off, g Q15. buf: Q15 halves. */
__attribute__((noinline)) static void hp_block(int32_t *buf, State *s, int32_t g)
{
    int32_t hl = s->hl, hr = s->hr;
#if defined(__bfin__) && !defined(BD_NO_ASM)
    __asm__ volatile(
        "I0 = %[b];\n\t"
        "I1 = %[b];\n\t"
        "P2 = 64 (X);\n\t"
        "LSETUP (1f, 2f) LC0 = P2;\n"
        "1: R2 = PACK(%[hr].H, %[hl].H) || R3 = [I0++] || NOP;\n\t"
        "R3 = R3 -|- R2 (S);\n\t"
        "R1 = R3.H * %[g].L, R0 = R3.L * %[g].L;\n\t"
        "%[hl] = %[hl] + R0 (NS) || [I1++] = R3 || NOP;\n"
        "2: %[hr] = %[hr] + R1;\n\t"
        : [hl] "+d"(hl), [hr] "+d"(hr)
        : [b] "a"(buf), [g] "d"(g)
        : "R0", "R1", "R2", "R3", "P2", "I0", "I1", "A0", "A1", "LC0", "LT0", "LB0", "ASTAT", "memory");
#else
    for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) {
        int32_t d = sub2(buf[i], pack_hh(hl, hr));
        hl += mul_ll(d, g);
        hr += mul_hl(d, g);
        buf[i] = d;
    }
#endif
    s->hl = hl;
    s->hr = hr;
}

/* ---- the output, per block ------------------------------------------------------------------------------------------ */

/* The output: buf x the gains x the host's envelope, ADDed into out x 4: felt's (the envelope stepped per 8 samples). */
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
        gl += dl << 3;
        gr += dr << 3;
        int32_t e1 = level >> 16;
        int32_t gn = pack_hh(opz_shl_q31(mul_hl(gl, e1), 1), opz_shl_q31(mul_hl(gr, e1), 1));
        int32_t st = pack2(((int16_t)gn - (int16_t)g) >> 3, ((gn >> 16) - (g >> 16)) >> 3);
#if defined(__bfin__) && !defined(BD_NO_ASM)
        __asm__ volatile(
            "I0 = %[o];\n\t"
            "I1 = %[o];\n\t"
            "I2 = %[b];\n\t"
            "P2 = 8 (X);\n\t"
            "R4 = [I2++];\n\t"
            "LSETUP (1f, 2f) LC1 = P2;\n"
            "1: R3 = R4.H * %[g].H, R2 = R4.L * %[g].L || R0 = [I0++] || R4 = [I2++];\n\t"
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
            int32_t b = buf[k];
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
    uint32_t e = exp2_q16(clampi(oct, OCT_MIN, OCT_MAX));        /* 2^oct, Q16: up to 2^25.3 */
    uint32_t t = mul_shr16(e, W_LOG2E) >> 8;                      /* w log2 e, Q16: up to 3.2 */
    return (fract32)((65536u - exp2_q16(-(int32_t)t)) << 15);
}

/* A saw's increment. A call of its own: a loop reading k_cents into an array on the stack is the hang trap's shape
 * (dev/docs/engines.md rule 11). */
__attribute__((noinline)) static uint32_t detuned(uint32_t inc, int32_t det, int k)
{
    return inc + (uint32_t)opz_mul_q31((int32_t)inc, mul16(k_cents[k], det));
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
    int fresh = s->fresh;
    if (fresh) {
        s->fresh = 0;
        for (int k = 0; k < 12; k++) s->w[k] = 0;
        s->fb = s->hl = s->hr = 0;
        s->pl = OPZ_ONE;
    }

    uint32_t inc = pitch + ((uint32_t)pitchSlope << 5);                            /* the block's middle */
    if (pitchSlope < 0 ? inc > pitch : inc < pitch) inc = pitch;
    if (inc < 0x20000u) inc = 0x20000u;
    while (inc > 0x3c000000u) inc >>= 1;                /* past 10 kHz: octaves down */

    /* ---- P1: the stack, the softness, the sync; P2: the motion -------------------------------------------------- */
    uint32_t u1 = (uint32_t)opz_param_u16(params[OPZ_P_P1]);
    int32_t u2 = opz_param_u16(params[OPZ_P_P2]);
    int32_t swell = clampi(u2 * 2, 0, 65535) >> 1, snap = clampi(u2 * 2 - 65792, 0, 65535) >> 1;   /* Q15 halves */
    int32_t ga = row_lerp(k_a, u1), gb = row_lerp(k_b, u1), gc = row_lerp(k_c, u1);
    if (inc > TOP_FADE) {                               /* up there only the first pair: the wraps are what costs */
        int32_t keep = inc >= TOP_GONE ? 0 : (int32_t)((((TOP_GONE - inc) >> 14) * 240790u) >> 16);
        ga += ((gb + gc) * (32767 - keep)) >> 16;
        gb = (gb * keep) >> 15;
        gc = (gc * keep) >> 15;
    }

    /* the snap: an exponential from the note-on, 260 ms down to 90 with the knob */
    int32_t pl = s->pl >> 16;
    int32_t sn = mul16(snap, pl) >> 16;
    s->pl -= mul16(pl, 183 + ((snap * 345) >> 15));

    /* ---- the filter's place ------------------------------------------------------------------------------------- */
    int32_t uf = opz_param_u16(params[OPZ_P_FILTER]), note = log2_q16(inc);
    int32_t oct = uf >= P_MID ? OCT_MAX : uf * OCT_PER_U16 + (uf >> 2);
    oct += (note - OCT_C4) >> 1;                                                   /* half key tracking */
    /* the softness: P1's own ceiling over the note */
    int32_t cap = note - OCT_F0 + (row_lerp(k_cap, u1) << 8);
    if (cap < oct) oct = cap;
    oct += (s->vel - 100) * 700;                                                   /* touch: -1 .. +0.3 octaves */
    /* the swell opens with the amplitude's envelope from 3 octaves down; the snap takes over: 5 octaves of it */
    int32_t lvl = OPZ_ADSR_LEVEL(env) >> 16;
    int32_t follow = ((32767 - (mul16(swell, 32767 - lvl) >> 16)) * 6);            /* up to 3 octaves, Q16 */
    /* both close it from where the knob and P1 have it, not past a quarter octave over the note: never to silence */
    int32_t shut = oct + follow - 32767 * 6 - snap * 6, low = note - OCT_F0 + 16384;
    if (shut < low) shut = low < oct ? low : oct;
    oct = shut + sn * 10;
    fract32 g = lp_coef(oct), g0 = fresh ? g : s->g, dg = (g - g0) >> 3;
    s->g = g;
    int32_t res = opz_param_u16(params[OPZ_P_RESONANCE]) >> 1;
    int32_t g16 = g >> 16, gi = g16 >> 12, gf = g16 & 4095;
    int32_t kq = (res * (k_kmax[gi] + (((k_kmax[gi + 1] - k_kmax[gi]) * gf) >> 12))) >> 15;
    int32_t comp = clampi(32768 + 3 * kq, 32768, 98304);                           /* 1 + 3 k / 8: the passband held */
    ga = (int32_t)(((uint32_t)ga * (uint32_t)comp) >> 15);
    gb = (int32_t)(((uint32_t)gb * (uint32_t)comp) >> 15);
    gc = (int32_t)(((uint32_t)gc * (uint32_t)comp) >> 15);

    /* ---- the saws ------------------------------------------------------------------------------------------------ */
    int32_t guarded[OPZ_BLOCK_FRAMES + 2], *buf = guarded + 1;
    s->drift += DRIFT * 100u;
    int32_t det = row_lerp(k_det, u1);
    det += mul16(det, opz_tri(s->drift) >> 19) >> 16;                              /* +- 1 / 8 */
    int32_t sync = row_lerp(k_sync, u1) << 8;                                      /* octaves, Q16 */
    sync += mul16(sync >> 3, sn) >> 13;                                            /* the snap doubles it */
    int16_t *b16 = (int16_t *)buf;
    guarded[0] = guarded[OPZ_BLOCK_FRAMES + 1] = 0;
    if (sync > 0) {
        uint32_t ratio = exp2_q16(sync), f = ratio & 0xffff;
        uint32_t is = mul_shr16(inc, ratio);
        if (is > SYNC_TOP) is = SYNC_TOP;
        if (is < inc) is = inc;
        /* the mean: -a f (1 - f) / ratio, f the last cycle's length */
        int32_t dc = (int32_t)((((f * (65535u - f)) >> 16) * one_by(ratio >> 2)) >> 18);
        sync_block(buf, s, inc, is, ga, mul16(ga, clampi(dc, 0, 32767)) >> 16);
    } else {
        for (int i = 0; i < OPZ_BLOCK_FRAMES; i++) buf[i] = 0;
        saws_block(buf, s->ph[0], s->ph[0], inc, inc, pack2(ga, ga));
        blep_wraps(b16, s->ph[0], inc, ga);
        blep_wraps(b16 + 1, s->ph[0], inc, ga);
        s->ps = s->ph[0] += inc << 6;
        s->carry = 0;
    }
    for (int k = 1; k < 5; k += 2) {
        int32_t a = k == 1 ? gb : gc;
        uint32_t il = detuned(inc, det, k), ir = detuned(inc, det, k + 1);
        if (a) {
            saws_block(buf, s->ph[k], s->ph[k + 1], il, ir, pack2(a, a));
            blep_wraps(b16, s->ph[k], il, a);
            blep_wraps(b16 + 1, s->ph[k + 1], ir, a);
        }
        s->ph[k] += il << 6;
        s->ph[k + 1] += ir << 6;
    }

    filter_block(buf, s, g0, dg, kq);
    int32_t *o = buf - 1;                               /* the filter writes one sample early */
#if defined(BD_FORCE_HP)
    uf = 50000;                                         /* `opz cycles --define BD_FORCE_HP`: the high-pass in every case */
#endif
    if (uf > P_MID) {
        int32_t gh = 70 + (int32_t)((((uint32_t)(uf - P_MID) >> 8) * ((uint32_t)(uf - P_MID) >> 8) * 5600u) >> 14);
        hp_block(o, s, gh);
    } else {
        s->hl = s->hr = 0;
    }

    fract32 dl, dr;
    opz_voice_gains(&s->gains, params, mul16(s->amp >> 16, OUT_GAIN), opz_key_gain(inc), &dl, &dr);
    OPZ_ADSR_LEVEL(env) = out_block(out, o, s, env, dl, dr);
}

OPZ_EXPORTS_INSTRUMENT();
