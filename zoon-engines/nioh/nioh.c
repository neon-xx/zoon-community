/*
 * LOUDER BUILD (neon-xx, 2026-12-22, plug version 14): modified from zoon's nioh, +3 dB on every sound. The output
 * stage adds each product shifted by 2 (x 4) instead of twice (x 2): +6 dB at the same size and cost, then the
 * level constant trimmed to leave +3 dB, the most that keeps every test's loudest voice under zoon's ceiling
 * (-6 dBFS: a full-scale oscillator through TE's gains + 2 dB). Not zoon's release: see zoon's repository for that.
 *
 * nioh — a TR-909 kit for the OP-Z's drum tracks (kick, snare, perc, sample): the 909's eleven sounds on the
 * white keys in its panel's order, their accented hits on the black keys, a pitched kick and two reversed ones.
 *
 *   keys     F3 BD, G3 SD, A3 LT, B3 MT, C4 HT, D4 RS, E4 CP, F4 CH, G4 OH, A4 crash, B4 ride; each black key plays the
 *            white key on its left fully accented (C#5 the clap, D#5 the ride); C5 the kick pitched in semitones,
 *            D5 that kick reversed, E5 the 909's kick reversed (its click on a step). Octave presses move the kit 12
 *            semitones.
 *   P1       tune: the 909's Tune dial (0 = 0, 128 = noon, 255 = 10); the hats', the rim's and the clap's are extras;
 *            the pitched kicks' pitch
 *   P2       the 909's second dial: BD attack, SD snappy; toms the sweep's depth, RS and the cymbals a tone, CP the
 *            spread of its bursts, the pitched kicks' sweep (extras)
 *   attack   0 .. 128 a fade-in (0 .. 100 ms); 129 .. 255 the samples play reversed from a later start, the
 *            synthesized sounds get a noise transient, 1 ms at -12 dB to 30 ms (the tr_len tweak) at full level
 *            (the kit's colour and level)
 *   decay    the 909's Decay dial (SD: its Tone; RS: the ring; CP: the tail; crash and ride: an extra); the reversed
 *            kicks' length, 1 .. 16 steps at the tempo
 *   sustain  the 909's Accent dial: how much an accent adds (level and, on BD and SD, punch); a drum track's
 *            default (255, the OS's fallback) is the 909's full accent
 *   release  0 the clean 909 (the OS's fallback); 1 .. 128 a compressor that keeps each hit's peak (punch, then
 *            raised tails); 129 .. 255 a drive, warm then crunched (lows split off and pushed), loudness held
 *
 * Velocity is the accent: up to 100 (the OP-Z's step default) a plain hit, quieter below; 100 .. 127 a growing
 * accent; the black keys a full one. The dials are absolute and track-wide, as the 909's: the knobs set the sound.
 *
 * The drum play modes (the note style byte): retrig and mono play one-shots; gate ends each hit at its note-off (the
 * gate tweak's S-curve, 1.5 ms);
 * loop rolls a held synthesized sound at its own length (a reversed kick on the steps) and holds a held sample's tail
 * on its loop.
 *
 * BD, SD, toms, RS and CP are synthesized (our own fixed-point DSP, after measurements of TR-909 models); CH, OH,
 * crash and ride play TR-909 samples (samples.h: 4.25 bits a sample, decoded as they play; the long ones store their
 * first part and loop the rest with crossfades under the source's decay) through a VCA, as the 909 plays its ROMs. A
 * closed hat chokes the open hats ringing on its track.
 *
 * Every hit restarts its oscillators, filters and noise: the same key, dials and velocity give the same sound. A voice
 * ends itself when its sound has decayed (or a hat is choked) by moving the drum envelope's end to now.
 *
 * Same ground rules as every engine: integers only, no division in the sample loop, P1, P2 and the green page read
 * every block, level, pan and velocity applied here (opz_voice_gains). BD at level 200, velocity 100: about -15 dBFS.
 * Built against the BF707's speculative-load hang (v11, dev/docs/engines.md rule 10): -mspecld-anomaly, and leave()
 * before render returns. No store to s_buf or s_scr (statics, in external memory) shares an instruction with another
 * memory access in a hardware loop, so no other CSYNC is needed (scripts/loops.ts: out_ramp's paired stores go to out).
 *
 * The gate and loop play modes and the octave presses -1 .. +2 work on an OP-Z (proven 2026-12-07). The bytes each
 * mode reaches the engine with (0, 64, 128, 192 in the simulator and the lab) and whether a drum engine gets the
 * note-off or only the gate byte come from reading the OS's code (not recorded on a unit). Engines don't see the
 * swing: on a swung step a reversed kick's click lands a few ms off it.
 *
 * The looped tails, measured as level wobble over 2 kHz (dB rms, the source / now): open hat 0.47 / 0.34, ride 1.04 /
 * 1.07, crash end 1.22 / 0.81; held in the loop mode 0.19 .. 0.31. The open hat's tail (0.26 .. 0.55 s) replays
 * earlier material for 54 % of it (the original: none). The slot is nearly full: 51,168 of 51,200 bytes at version 13,
 * 25.3 KB of them the samples.
 *
 * CPU (`opz cycles`, measured on version 10's code; per sound, mean / worst block, at Release 255, the crunch drive,
 * the costliest): BD 80/120, SD 118/136, toms 96/151, rim 75/161, clap 107/143, hats and cymbals 75-77/96-107, the
 * pitched kick 83/123, the reversed kicks 107/136 (144-149 with every voice at its click). Attack's upper half adds up
 * to 20 on the hats and cymbals (played backwards: CH 93/117, OH 97/118) and up to 12 on the others (SD 119/142, clap
 * 109/133, the pitched kick 87/131); the loop mode up to 3 more (SD 122/143; the rim at Attack 255 157 at the worst).
 * The compressor (Release 64) costs about 5 more on average, its worst blocks within 6 of the drive's (toms 100/157,
 * rim 79/151); the warm drive less. A glide out of the compressor adds ~6 for its ~40 blocks, never in a hit's first
 * three. `crashcheck --soak` (1,000,000 random blocks): 0 errors, the costliest render 198 (the hats' and cymbals'
 * rate capped at 1.125 for it: 227 at 2; the open hat forced, 191). TE's drum sampler (sampleplayergain): ~131, 136
 * at most. Version 11's hardening adds up to 1.4 a sample to a worst block (1.7 in the gate mode), the same bits
 * (2,275 of 2,275 `opz cycles --quick` hashes: every key, the dynamics, play modes and Attack 255). Version 12's
 * fixes add up to 1.3 more to a hit's first block (the rim 163 at the worst) and 2.1 to Attack's transient blocks
 * (built for size, to fit), 0.1-0.3 on average. Version 13's 3-bit decoding (each level scaled where it's read, the
 * same bits) adds up to 1.1 to the hats' and cymbals' worst blocks (121 at most).
 */
#include "opz_dsp.h"
#include "opz_engine.h"
#include "opz_env.h"
#include "opz_tweak.h"
#include "samples.h"

enum { BD, SD, LT, MT, HT, RS, CP, CH, OH, CRASH, RIDE, BDP, BDRP, BDR, SOUNDS };   /* BDP .. BDR: the kick pitched, reversed */
enum { CHOKE_NONE, CHOKE_CLOSED, CHOKE_OPEN };

_Static_assert(OPZ_TABLE_KIT_ROWS == 24, "the kit table has one row per key");

/* ---- helpers ------------------------------------------------------------------------------------------------- */

static inline int32_t clampi(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }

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

/* fract16 arithmetic (Q15, saturating; M16's product truncates, MR16's rounds): one instruction each on the Blackfin. */
#if defined(__bfin__)
#define M16(a, b) __builtin_bfin_mult_fr1x16((fract16)(a), (fract16)(b))
#define MR16(a, b) __builtin_bfin_multr_fr1x16((fract16)(a), (fract16)(b))
#define A16(a, b) __builtin_bfin_add_fr1x16((fract16)(a), (fract16)(b))
#define S16(a, b) __builtin_bfin_sub_fr1x16((fract16)(a), (fract16)(b))
#define SHL16(a, n) __builtin_bfin_shl_fr1x16((fract16)(a), (n))
#else
static inline int32_t sat16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }
#define M16(a, b) sat16(((int32_t)(int16_t)(a) * (int16_t)(b)) >> 15)
#define MR16(a, b) sat16(((int32_t)(int16_t)(a) * (int16_t)(b) + 0x4000) >> 15)
#define A16(a, b) sat16((int32_t)(int16_t)(a) + (int16_t)(b))
#define S16(a, b) sat16((int32_t)(int16_t)(a) - (int16_t)(b))
#define SHL16(a, n) sat16((int32_t)(int16_t)(a) << (n))
#endif

/* Per-block arithmetic, out of line: the SDK's inline versions repeated in every model cost kilobytes. */
__attribute__((noinline)) static uint32_t mulsat(uint32_t a, uint32_t b) { return opz_mul_u32_shr16_sat(a, b); }
__attribute__((noinline)) static uint32_t exp2q(int32_t x) { return opz_exp2_q16(x); }
__attribute__((noinline)) static fract32 mulq(fract32 a, fract32 b) { return opz_mul_q31(a, b); }
__attribute__((noinline)) static fract32 recipq(int32_t m) { return opz_recip_q31(m); }
/* opz_div_one_by on recipq: the reciprocal's code once in the slot, not twice. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static uint32_t div1(uint32_t n)
{
    if (n <= 1) return 0x7fffffffu;
    if (n > 0x7fffffffu) return 0;
    int k = opz_norm32((int32_t)n);
    return (uint32_t)recipq((int32_t)(n << k)) >> (30 - k);
}
__attribute__((noinline)) static fract32 onepole(uint32_t inc) { return opz_onepole_coef(inc); }
__attribute__((noinline)) static fract32 sine(uint32_t ph) { return opz_sine(ph); }

/* A dial (a parameter word) as 0 .. 65535. */
static inline int32_t dial(uint32_t p) { return opz_param_u16(p); }

/* a + (b - a) d for a dial d (0 .. 65535). */
static inline int32_t along(int32_t a, int32_t b, int32_t d) { return a + (((b - a) * (d >> 1)) >> 15); }   /* |b - a| < 2^15 */

/* log2(n) in Q8, n >= 1. Per block. */
__attribute__((noinline)) static int32_t log2_q8(uint32_t n)
{
    if (n < 1) n = 1;
    if (n > 0x7fffffffu) n = 0x7fffffffu;
    int k = opz_norm32((int32_t)n);
    int32_t f = (int32_t)(((n << k) - 0x40000000u) >> 14);
    int32_t c = (int32_t)(((uint32_t)f * (uint32_t)(65536 - f)) >> 16);
    return ((30 - k) << 8) + ((f + ((c * 22713) >> 16)) >> 8);
}

/* A level in -dB x 2 (Q8) as Q15. */
__attribute__((noinline)) static int32_t db2_q15(int32_t db2q8) { return clampi((int32_t)(exp2q(-((db2q8 * 1361) >> 6)) >> 1), 0, 32767); }

/* A time in 0.1 ms as Q8 log2 of samples. */
static int32_t time_q8(uint32_t dms) { return log2_q8((dms * 4516u) >> 10); }

/* Per-block factor of an exponential decay, e^-u for u = 64 / tau (samples) in Q24 (precise for the slowest): its
 * series under 0.25 (within 0.5 %), else one exp2. decay64(l): for a time constant of 2^(l / 256) samples. Per block. */
static inline __attribute__((always_inline)) fract32 decay_u_in(uint32_t u)
{
    if (u < (1u << 22)) {   /* x exact, its powers in 16 bits (they matter only where x does) */
        fract32 x = (fract32)(u << 7);
        int32_t x1 = x >> 16, x2 = M16(x1, x1), x3 = M16(x2, x1);
        return OPZ_ONE - x + ((x2 - M16(x3, 10923) + M16(M16(x2, x2), 2731)) << 15);   /* x^2 / 2 - x^3 / 6 + x^4 / 24 */
    }
    uint32_t c = exp2q(-(int32_t)opz_mul_u32_shr16(u >> 8, 94548u));   /* e^-u = 2^(-u log2 e) */
    return c >= 0x10000u ? OPZ_ONE : (fract32)(c << 15);
}

__attribute__((noinline)) __attribute__((optimize("Os"))) static fract32 decay_u(uint32_t u) { return decay_u_in(u); }

/* u = 64 / tau for a time constant of 2^(l / 256) samples, Q24. */
__attribute__((optimize("Os"))) static uint32_t decay_l2u(int32_t l) { return exp2q((14 * 256 - clampi(l, 4 * 256, 4600)) << 8); }

__attribute__((noinline)) static fract32 decay64(int32_t l) { return decay_u(decay_l2u(l)); }


/* Semitones (Q8) as a Q16 frequency factor. */
__attribute__((noinline)) static uint32_t semis_q16(int32_t st_q8) { return exp2q((clampi(st_q8, -96 * 256, 96 * 256) * 21845) >> 10); }

#define CLIP_K    24576    /* 0.75, Q15 */

/* The soft clip 1.5 x - 0.5 x^3 halved (x Q15, fract16; flat at +-1): x (0.75 - x^2 / 4). */
#define CLIP2(x, out) ((out) = M16((x), S16(CLIP_K, M16((x), (x)) >> 2)))

/* ---- shared synthesis pieces ---------------------------------------------------------------------------------- */

/* tanh(3 v) for v (Q15, -1 .. 1: x / 3, saturated at 3) in Q15, an int32: an odd polynomial in v (slope 0.993 at 0,
 * within 1.6 % of tanh, |y| <= 32752 for every v; coefficients / 16), Horner in fract16. */
#define TANHV(v, out)                                                                                                \
    do {                                                                                                             \
        fract16 tv_ = (fract16)(v), tw_ = M16(tv_, tv_), ta_ = A16(-28722, M16(10606, tw_));                         \
        ta_ = A16(29624, M16(ta_, tw_));                                                                             \
        ta_ = A16(-15574, M16(ta_, tw_));                                                                            \
        ta_ = A16(6114, M16(ta_, tw_));                                                                              \
        (out) = mul16(ta_, tv_) >> 12;                                                                               \
    } while (0)

/* 16 x 16 -> 32 integer multiply: one fractional multiply and a shift on the Blackfin (GCC makes a plain 16 x 16
 * product a 32-bit multiply), the same bits on the host (-32768 x -32768 saturates to 0x3fffffff on both). */
#if defined(__bfin__)
static inline int32_t imul(int32_t a, int32_t b) { return __builtin_bfin_mult_fr1x32((fract16)a, (fract16)b) >> 1; }
#else
static inline int32_t imul(int32_t a, int32_t b)
{
    int32_t p = (int32_t)(int16_t)a * (int16_t)b;
    return p == 0x40000000 ? 0x3fffffff : p;
}
#endif

/* tanh of a Q12 value, Q15, per block. */
__attribute__((noinline)) static int32_t tanh12(int32_t x)
{
    int32_t y;
    TANHV(clampi((x * 21845) >> 13, -32767, 32767), y);
    return y;
}


/* sin of a Q32 phase from the host's table, Q15. */
#define SIN15(sn, ph) (((const int16_t *)(sn))[(((uint32_t)(ph) >> 18) | 1u)])   /* the Q31 entry's high half */

/* A Chamberlin state-variable filter's coefficients for a cutoff in Hz: f = 2 sin(pi fc / fs), Q15. Held at 7,350 Hz
 * (fs / 6, f 32767): over it a 16-bit coefficient wraps negative and the filter runs away (the clap at octave +2 with
 * P1 up, v12). */
__attribute__((noinline)) static int32_t svf_f(uint32_t hz) { return sine((hz < 7350u ? hz : 7350u) * 97391u >> 1) >> 15; }

/* An envelope's value over the block: from v, by a per-block factor; the samples ramp linearly between. */
static inline fract32 env_next(fract32 v, fract32 factor) { return opz_mul_q31(v, factor); }

/* Hz in Q4 as a Q32 increment per sample, times a Q16 factor (the tuning). */
__attribute__((noinline)) static uint32_t hz4_inc(int32_t hz4, uint32_t k16)
{
    return mulsat((uint32_t)(hz4 < 0 ? 0 : hz4) * 6087u, k16);   /* 2^32 / 44100 / 16 */
}

/* The three-point calibration (low, centre, high) at x (0 .. 65535 across the tune dial). */
__attribute__((noinline)) static int32_t three(const int16_t *v, int32_t x)
{
    return x < 32768 ? v[0] + (((v[1] - v[0]) * x) >> 15) : v[1] + (((v[2] - v[1]) * (x - 32768)) >> 15);
}

/* ---- toms (LT, MT, HT) ---------------------------------------------------------------------------------------
 * A sine with its 2nd, 3rd and 5th harmonics and a sub at ~0.64 f (with its 3rd), each driven into tanh by a drive
 * that relaxes from ~3.6 to 1; the pitch falls by two exponentials to the tuned anchor (its value 325 ms in). An attack
 * partial at ~1.7-2.1 f with a short glide, band-passed noise (~550 Hz, for 300 Hz-1 kHz) with a burst, and a click
 * (1.5 .. 11 kHz). Everything through tanh(0.3 x). Times are Q8 log2 of samples (τ), levels Q15 unless noted. */

typedef struct TomK {
    int16_t hz[3];        /* the anchor at tune 0, noon, 10: Hz Q4 */
    int16_t fast[3], slow[3], glide[3];   /* sweep depths, attack glide: Hz Q4, low/centre/high */
    int16_t alvl[3];      /* attack partial level, Q12 */
    int16_t fast_off, slow_off;           /* the sweeps' values at 325 ms */
    int16_t l_fast, l_slow, l_glide, l_drive;
    int16_t sub_ratio, sub_lvl, h2, h3, h5, sub_h3;
    uint16_t ph[3];       /* start phases: main, sub, attack (Q16 turns) */
    int16_t a_ratio;      /* attack partial over the anchor, Q12 */
    int16_t l_arise, l_atk, l_brise;
    int16_t drive;        /* the drive at the hit, Q12 */
    int16_t l_body, l_late, sw;           /* body decay, after the switch (block sw x decay) */
    int16_t l_sub, l_sublate, len;        /* sub decays; the voice's length (blocks x decay) */
    int16_t l_nrise, nlvl, l_noise, nburst, l_nburst, n_hz;   /* nlvl Q10; n_hz: the noise band's centre */
    int16_t clvl, l_crise, l_click, cburst, l_cburst, c_a;    /* cburst Q12; c_a: the click's high-pass (1.5 kHz), Q15 */
    int16_t out;          /* the output tanh's input scale */
} TomK;

static const TomK s_tom[3] = {
    { { 916, 1397, 1816 }, { 520, 580, 607 }, { 10, 5, 1 }, { 896, 960, 960 }, { 4710, 4710, 4710 }, 9, 4105, 2756, 3265, 2804, 2911, 20972, 17203, 1638, 4424, 1147, 3604, { 45257, 64700, 31479 }, 8479, 1910, 2459, 1737, 14746, 3225, 3130, 241, 3246, 3151, 1170, 2523, 6502, 2385, 14582, 1260, 548, 3749, 1788, 2482, 16179, 1097, 6304, 10158 },
    { { 1152, 1760, 2294 }, { 448, 626, 768 }, { 354, 382, 394 }, { 768, 720, 784 }, { 6554, 5530, 5530 }, 0, 9432, 2463, 3454, 3060, 2505, 21103, 14746, 2064, 4424, 983, 4588, { 39323, 45007, 41617 }, 6922, 1910, 2510, 1737, 14746, 3144, 3035, 103, 3213, 3074, 941, 2523, 6502, 2385, 14582, 1260, 548, 4325, 1087, 2338, 0, 0, 6304, 9601 },
    { { 1560, 2217, 3016 }, { 516, 671, 827 }, { 388, 391, 391 }, { 1264, 1264, 1264 }, { 7578, 7578, 7578 }, 0, 885, 2466, 3060, 2788, 2911, 20578, 12452, 2064, 4751, 1180, 3604, { 35881, 50170, 31291 }, 6963, 1910, 2482, 1737, 11469, 3115, 2888, 207, 3133, 2906, 868, 2106, 3430, 2385, 19005, 1457, 568, 4047, 1353, 2468, 17531, 957, 6304, 9830 },
};

/* the envelopes: first those no dial moves (their factors made once: s_tom_cf), then the decay dial's (t->fd) */
enum { TE_F, TE_S, TE_G, TE_D, TE_RB, TE_AR, TE_NR, TE_CR, TE_EB, TE_ES, TE_A, TE_N, TE_NB, TE_C, TE_CB, TE_COUNT };
#define TOM_FIXED TE_EB

typedef struct Tom {
    uint32_t ph[3];           /* main, sub, attack */
    fract32 e[TE_COUNT];      /* envelopes (the rises' remainders: 1 - rise) */
    fract32 fd[TE_COUNT - TOM_FIXED];   /* the decay dial's envelopes' per-block factors */
    OpzSvf n1, c1;            /* the noise band, the click's high-pass */
    int32_t zlast;            /* the last half-rate sample, Q15 */
    uint32_t inc[3];          /* the last block's end increments: main, sub, attack */
    uint32_t dkey;            /* the tune and P2 dials dv was made for */
    int16_t dv[4];            /* their sweep depths (fast, slow), glide and attack level */
    int32_t obp;              /* and its 1 / (2 tanh g) */
    uint32_t key;             /* the decay dial the factors were derived for (+1) */
    uint16_t blocks, sw, len;
    uint8_t which;
} Tom;

/* The factors the decay dial doesn't move, made once (initModule); the others' u = 64 / tau at a full decay (Q24): the
 * dial's d divides it. */
static fract32 s_tom_cf[3][TOM_FIXED];
static uint32_t s_tom_u[3][TE_COUNT - TOM_FIXED + 2];

__attribute__((optimize("Os"))) static void tom_init(void)
{
    for (int w = 0; w < 3; w++) {
        const TomK *k = &s_tom[w];
        const int16_t l[TOM_FIXED] = { k->l_fast, k->l_slow, k->l_glide, k->l_drive, k->l_brise, k->l_arise, k->l_nrise, k->l_crise };
        for (int i = 0; i < TOM_FIXED; i++) s_tom_cf[w][i] = decay64(l[i]);
        const int16_t ld[TE_COUNT - TOM_FIXED + 2] = { k->l_body, k->l_sub, k->l_atk, k->l_noise, k->l_nburst, k->l_click,
                                                       k->l_cburst, k->l_late, k->l_sublate };
        for (int i = 0; i < TE_COUNT - TOM_FIXED + 2; i++) s_tom_u[w][i] = decay_l2u(ld[i]);
    }
}

/* The decay dial's factors per tom, made when the dial moves: hits at the same dial copy them (a hit's first block
 * is its costliest). */
typedef struct TomCache {
    uint32_t key;                       /* the decay dial + 1 (0: none yet) */
    fract32 fd[TE_COUNT - TOM_FIXED];   /* as Tom's, before the switch */
    fract32 late[2];                    /* the body's and the sub's after it (0: not made yet: at the switch) */
    uint16_t sw, len;
} TomCache;

static TomCache s_tom_c[3];

/* n decay factors for u (Q24) over d (id = 1 / d, Q16), inline: a miss is in a hit's first block. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static void tom_us(fract32 *f, const uint32_t *u, uint32_t id, int n)
{
    for (int i = 0; i < n; i++) f[i] = decay_u_in(opz_mul_u32_shr16_sat(u[i], id));
}

__attribute__((noinline)) __attribute__((optimize("Os"))) static void tom_factors(Tom *t, int32_t dd)
{
    TomCache *c = &s_tom_c[t->which];
    const TomK *k = &s_tom[t->which];
    const uint32_t *u = s_tom_u[t->which];
    int32_t d = clampi(655 + (int32_t)(((uint32_t)dd * 64881u) >> 16), 3277, 65536);   /* 0.01 + 0.99 v, 0.05 .. 1, Q16 */
    uint32_t id = 0;
    if (c->key != (uint32_t)dd + 1u) {
        id = div1((uint32_t)d) << 1;    /* 1 / d, Q16 */
        tom_us(c->fd, u, id, TE_COUNT - TOM_FIXED);
        if (!k->cburst) c->fd[TE_CB - TOM_FIXED] = 0;
        c->late[0] = 0;
        c->sw = (uint16_t)((k->sw * d) >> 16);
        c->len = (uint16_t)(((k->len * d) >> 16) + 69);   /* + 0.1 s */
        c->key = (uint32_t)dd + 1u;
    }
    uint32_t late = t->blocks >= t->sw;   /* the switch as it was (the old dial's) */
    for (int i = 0; i < TE_COUNT - TOM_FIXED; i++) t->fd[i] = c->fd[i];
    t->sw = c->sw;
    t->len = c->len;
    if (late) {
        if (!c->late[0]) {
            if (!id) id = div1((uint32_t)d) << 1;
            tom_us(c->late, u + (TE_COUNT - TOM_FIXED), id, 2);
        }
        t->fd[TE_EB - TOM_FIXED] = c->late[0];
        t->fd[TE_ES - TOM_FIXED] = c->late[1];
    }
    t->key = (uint32_t)dd + 1u;
}


/* ---- bass drum ------------------------------------------------------------------------------------------------
 * A near-sine (2nd and 3rd harmonics at -27 and -24 dB) swept by one pole from 268 Hz to 52.6 Hz; Tune sets the
 * sweep's time (6.8 .. 29 ms). The amplitude holds, then decays (Decay: 10 .. 94 ms, the hold 0.67 of it), with a
 * small DC thump riding on it. The hit: a 2 ms rise into a sharp negative spike (the thud, Attack's click), an onset
 * pulse and the body starting in its negative lobe 2.7 ms after the trigger; and the 909's filtered noise, which
 * Attack adds too. The variants: BDP and BDRP pitched in semitones, P2 their sweep; BDRP and BDR played backwards, a
 * block at a time from closed forms (bd_setup), a swell into the click. */

static const int16_t s_bd_thud[144] = { 0, 281, 545, 795, 1030, 1251, 1460, 1657, 1842, 2017, 2182, 2337, 2484, 2622, 2752, 2874, 2990, 3099, 3201, 3298, 3389, 3475, 3556, 3632, 3704, 3772, 3836, 3896, 3953, 4006, 4057, 4104, 4149, 4191, 4231, 4269, 4304, 4337, 4369, 4398, 4426, 4453, 4477, 4501, 4523, 4543, 4563, 4581, 4599, 4615, 4631, 4645, 4659, 4672, 4684, 4695, 4706, 4716, 4726, 4735, 4744, 4752, 4759, 4766, 4773, 4780, 4786, 4791, 4796, 4801, 4806, 4811, 4815, 4819, 4823, 4826, 4829, 4832, 4835, 4838, 4841, 4843, 4846, 4848, 4850, 4852, 4854, 4855, 4857, 4858, 4860, 4861, 4825, -887, -11797, -21374, -22853, -20221, -17892, -15831, -14007, -12394, -10966, -9703, -8586, -7597, -6722, -5947, -5262, -4656, -4120, -3645, -3225, -2854, -2525, -2234, -1977, -1749, -1548, -1370, -1212, -1072, -949, -839, -743, -657, -581, -515, -455, -403, -356, -315, -279, -247, -218, -193, -171, -151, -134, -118, -105, -93, -82, -73 };
static const int16_t s_bd_tau[5] = { 2108, 2236, 2363, 2520, 2648 };   /* the sweep's time constant at tune 0, 2.5, 5, 7.5, 10 */

#define BD_BODY    121      /* samples: the body's start (2.74 ms); its oscillator starts 18 samples before, at pi */
#define BD_OSC     103
#define BD_PULSE   98       /* the onset pulse's start: a half sine (4 samples), then two exponentials */
#define BD_PULSE_END 354    /* the pulse at -80 dB */
#define BD_NOISE   95       /* the 909's noise's start */

typedef struct Kick {
    uint32_t ph;         /* the body's phase */
    fract32 sweep;       /* (f - fe) / (fc - fe), Q30 (up to 2 before the body's start) */
    fract32 amp;         /* the amplitude after its hold */
    fract32 thump;       /* e^(-t / 8 ms): the thump is 0.06 (1 - this) */
    int32_t pa, pb;      /* the onset pulse's two exponentials, Q15 */
    fract32 nz, lp;      /* the attack noise's envelope and low-pass */
    int32_t zq;          /* the oscillator's last quarter-rate value */
    uint32_t len, step;  /* reversed: the forward kick's samples it plays (0: forward) and a step's */
    int16_t la;          /* reversed: the swell's time constant, Q8 log2 of samples */
    uint16_t blocks;
} Kick;

/* ---- snare drum -----------------------------------------------------------------------------------------------
 * The body: two oscillators (125 .. 255 Hz and 1.29 x that over the tune dial) as their 7 strongest partials and
 * intermodulation products (f1, f2, 2f1 - f2, f2 - f1, 2f2 - f1, 2f1, 3f1 - f2), each with its own fitted envelope,
 * all swept up by +250 Hz (6 ms) and +7 Hz (60 ms) at the hit, starting 2.3 ms in, ending near 200 ms. The snappy
 * noise: white noise coloured around 7 kHz, a 3.6 ms rise with a crack at 3.6 ms and a ~100 ms stretched tail, with
 * three short transients (750 Hz, 1.45 kHz, 5.1 kHz) as its attack; Snappy sets its level. The 909's body noise: the
 * same noise, low-passed by Tone (which colours the snappy noise too), decaying with the body. A gate ends it all by
 * 356 ms. */

#define SD_PARTS 7
#define SD_BODY  100        /* samples: the body's start (2.28 ms) */

typedef struct __attribute__((aligned(4))) SdPart {
    int16_t sc[5][2];       /* its sine and cosine amplitudes, paired (one word: the asm's loads): polynomials in E^16,
                             * E^8, E^4, E^2, E (Q13) */
    int8_t m, n;            /* the partial is m f1 + n f2 */
} SdPart;

static const SdPart s_sd_part[SD_PARTS] = {
    { { { -543, -1116 }, { 2415, 3094 }, { 470, -2919 }, { -68, 504 }, { 20, -182 } }, 1, 0 },
    { { { 2920, -162 }, { -2183, 424 }, { 1494, 394 }, { -377, -75 }, { 100, 17 } }, 0, 1 },
    { { { -2409, 625 }, { 1487, -2724 }, { -542, 3843 }, { -210, -3150 }, { 187, 1174 } }, 2, -1 },
    { { { 3759, -2458 }, { -8872, 6782 }, { 12435, -9816 }, { -10558, 8434 }, { 3834, -3088 } }, -1, 1 },
    { { { -522, 1509 }, { 1686, -1835 }, { -2636, 1488 }, { 2327, -927 }, { -872, 272 } }, -1, 2 },
    { { { -1395, -291 }, { 2455, 2870 }, { -2434, -4752 }, { 2045, 4239 }, { -783, -1655 } }, 2, 0 },
    { { { 570, -1414 }, { -1247, 2535 }, { 1629, -3088 }, { -1358, 2491 }, { 495, -885 } }, 3, -1 },
};

static const int16_t s_sd_early[57] = { 0, 1314, 2654, 4090, 5678, 7441, 9346, 11293, 13128, 14671, 15764, 16311, 16308, 15881, 15309, 14687, 14089, 13575, 13164, 12837, 12580, 12460, 12439, 12477, 12545, 12624, 12704, 12779, 12847, 12906, 12959, 13004, 13042, 13074, 13101, 13122, 13139, 13152, 13161, 13166, 13169, 13168, 13165, 13159, 13151, 13142, 13130, 13116, 13101, 13085, 13067, 13048, 13028, 13007, 12985, 12962, 12938 };
static const int16_t s_str15[33] = { 32767, 31350, 28917, 26044, 23009, 19992, 17114, 14453, 12054, 9936, 8100, 6534, 5219, 4129, 3236, 2514, 1937, 1480, 1121, 843, 629, 466, 343, 250, 181, 131, 94, 66, 47, 33, 23, 16, 11 };
static const int16_t s_str16[33] = { 32767, 31631, 29426, 26654, 23605, 20489, 17459, 14625, 12054, 9785, 7828, 6175, 4805, 3691, 2800, 2098, 1553, 1136, 822, 588, 416, 291, 202, 138, 94, 63, 42, 28, 18, 12, 8, 5, 3 };

typedef struct Snare {
    uint32_t ph[SD_PARTS];   /* partial phases */
    int16_t as[SD_PARTS], ac[SD_PARTS];   /* their sine and cosine amplitudes at the block's start, Q15 */
    uint32_t binc[3];        /* the last block's end increments of f1, f2 and the sweep */
    int32_t zq;              /* the body's last quarter-rate sample */
    int32_t u1, u2, v1, v2;  /* the noise colour's two biquads (transposed direct form 2) */
    int16_t lp;              /* Tone's low-pass */
    int16_t gs, gb;          /* the noise gains at the last block's end */
    uint16_t blocks;
} Snare;

/* ---- rim shot ------------------------------------------------------------------------------------------------
 * A slow bump (the thump) and five damped resonant modes fitted to a 909 rim shot (its spectrum, its envelope down to
 * -70 dB): a pair at 212.5 and 216.5 Hz whose cancelling makes the ring rise and fall, 481 Hz, 1 kHz and a 3 kHz crack;
 * plus a short click of filtered noise for the highs (700 Hz high-pass, two 800 Hz low-passes, 3 ms). Each mode is a
 * two-pole resonator y = 2 c y1 - rho^2 y2 in 16 bits, renormalised every block (an exponent per mode keeps its
 * precision as it decays: rounding never holds a tail up), those under 1.1 kHz at a quarter rate, the crack at full
 * rate. Tune scales every frequency (+-1 octave); P2 the click (none, as fitted at noon, x 2); Decay damps every mode
 * more (noon: as fitted) and moves the fade-out window. */

#define RS_MODES 5
#define RS_HI    4          /* the crack (3 kHz), at full rate; the others at a quarter rate */

typedef struct RsMode {
    uint16_t hz4;           /* Hz, Q4 */
    uint16_t ith;           /* 1 / theta at noon (its step, a quarter-rate one but RS_HI's), Q12 */
    uint32_t itau;          /* 2^31 / tau (samples): the mode's damping per sample */
    int16_t re, im;         /* its start A (cos phi, sin phi) at quarter scale, Q15 */
} RsMode;

static const RsMode s_rs_mode[RS_MODES] = {
    { 3400, 33822, 6186650, 11654, -2608 },    /* 212.5 Hz, tau 7.87 ms */
    { 3464, 33197, 12457186, -13306, 3938 },   /* 216.5 Hz, tau 3.91 ms */
    { 7694, 14946, 6678879, 1144, -4564 },     /* 480.9 Hz, tau 7.29 ms */
    { 16253, 7075, 20365678, -2242, -2144 },  /* 1015.8 Hz, tau 2.39 ms */
    { 48026, 9578, 115078753, 1786, 922 },    /* 3001.6 Hz, tau 0.42 ms */
};

/* the bump: (B0 + B1 t / 10 ms) e^(-t / 19.35 ms), quarter scale */
#define RS_B0    534
#define RS_B1    (-102)
#define RS_BTAU  2516328u   /* 2^31 / tau (samples) */
#define RS_CLICK 18596      /* the click's level (9.08 x its noise at full scale), / 2048 */

typedef struct Rim {
    int16_t u[RS_MODES], v[RS_MODES];   /* each resonator's next two values: mantissas, quarter scale x 2^(e - 3) */
    int16_t c[RS_MODES], a2[RS_MODES];  /* rho cos theta, rho^2 (Q15; a quarter-rate step but RS_HI's) */
    int32_t ri[RS_MODES];               /* ~1 / (rho sin theta), Q12: for the amplitude */
    uint8_t e[RS_MODES];                /* the exponents; 0: not started */
    uint32_t key;                       /* the dials the coefficients were made for */
    int32_t hx, hy, l1, l2;             /* the click's filters */
    fract32 ce;                         /* its envelope */
    fract32 be, bf;                     /* the bump's e^(-t / tau), its factor a block */
    int16_t trim;                       /* the tune's level trim x 0.794, Q15 */
    uint16_t fade0, fade1;              /* the fade-out window (samples) */
    int32_t zq;                         /* the quarter-rate modes' last sum */
} Rim;

/* ---- hand clap -----------------------------------------------------------------------------------------------
 * One noise source through two filters: the body (a 1.4 kHz band with some highs: the bursts) and the room (a 914 Hz
 * band, low-passed at 2.1 kHz: the reverb tail). Their levels follow fitted envelopes (bursts at 0.4, 12.1,
 * 23.8 and 32.2 ms, the last held, then the room's ~100 ms decay) and a fine contour gates them (-12 dB in the gaps,
 * spikes at the onsets), after a mild cubic expansion. Spread stretches or squeezes the burst region (noon as
 * fitted, 0: one clap); Decay sets the room's level (x0 .. x3); Tune moves both filters (+-1 octave). */

static const uint8_t s_cp_body[70] = { 46, 46, 46, 46, 46, 51, 56, 62, 67, 72, 76, 81, 86, 81, 58, 47, 42, 40, 40, 42, 46, 52, 57, 62, 67, 72, 77, 82, 86, 81, 58, 48, 42, 40, 40, 42, 46, 51, 56, 61, 65, 65, 55, 47, 42, 39, 38, 38, 38, 39, 39, 40, 41, 42, 42, 43, 43, 44, 44, 45, 46, 47, 48, 48, 49, 50, 50, 51, 51, 51 };   /* -dB x 2, every 32 samples */
static const uint8_t s_cp_room[70] = { 74, 74, 75, 78, 82, 84, 86, 75, 62, 61, 61, 64, 68, 72, 75, 73, 61, 55, 57, 62, 67, 75, 69, 57, 55, 54, 54, 54, 56, 62, 62, 60, 61, 62, 69, 78, 69, 68, 67, 64, 64, 66, 67, 68, 67, 68, 71, 74, 73, 71, 71, 72, 75, 77, 77, 76, 75, 75, 76, 76, 78, 79, 80, 79, 78, 77, 78, 78, 79, 81 };   /* -dB x 2, every 64 samples */
static const uint8_t s_cp_gate[146] = { 60, 134, 151, 124, 109, 107, 98, 81, 72, 72, 69, 60, 55, 56, 57, 56, 55, 61, 66, 65, 60, 55, 55, 58, 59, 57, 54, 58, 66, 67, 62, 60, 59, 60, 59, 56, 53, 44, 29, 19, 16, 16, 16, 16, 16, 16, 16, 33, 75, 102, 93, 75, 68, 62, 56, 55, 60, 60, 55, 53, 57, 60, 58, 60, 64, 66, 65, 61, 61, 63, 59, 55, 56, 54, 56, 61, 64, 63, 64, 71, 69, 62, 56, 52, 47, 37, 29, 25, 20, 18, 17, 17, 16, 16, 40, 90, 106, 82, 68, 63, 59, 61, 61, 58, 56, 59, 64, 65, 61, 57, 55, 54, 55, 57, 59, 63, 66, 62, 58, 51, 37, 30, 26, 20, 18, 18, 16, 24, 50, 77, 79, 71, 68, 65, 62, 65, 69, 70, 68, 65, 65, 67, 70, 71, 70, 64 };   /* x 64, every 11 samples from 5.5 */

typedef struct Clap {
    OpzSvf b, r;            /* body and room filters (16-bit values) */
    int32_t rlp;            /* the room's low-pass */
    int16_t gb, gr;         /* body and room levels at the last block's end (gb < 0: none yet) */
    int16_t zr;             /* the room's last half-rate value */
    int16_t fb, fr, la;     /* the filters' coefficients (body, room at half rate, its low-pass at half rate) */
    uint32_t key;           /* the tune dial and pitch they were made for */
} Clap;


/* ---- the sample voice (CH, OH, crash, ride) ------------------------------------------------------------------- */

typedef struct Smp {
    uint32_t pos;        /* the sample under the read position */
    uint32_t frac;       /* the read position past it, Q16 */
    uint32_t t;          /* the time in the source it stands for (samples): pos until it loops; held in the loop mode */
    uint32_t posb;       /* while crossfading into a restart: its sample (the same frac) */
    int32_t xf;          /* the crossfade's source samples done; -1: none */
    fract32 env;         /* the VCA */
    int32_t lp;          /* the tone control's low-pass, Q14 */
    uint32_t rnd;        /* picks the restarts */
    uint8_t which;       /* SMP_CH .. SMP_RIDE */
    uint8_t rev;         /* played backwards (the attack dial's upper half) */
} Smp;

/* The VCA's decay by sound: the dial's ends (0.1 ms), as Q8 log2 of samples (initModule). */
static const uint16_t s_smp_decay[4][2] = {
    { 150, 1500 },     /* CH */
    { 600, 12000 },    /* OH */
    { 1200, 60000 },   /* crash */
    { 1200, 60000 },   /* ride */
};
static int16_t s_smp_lq[4][2];

/* Per-render scratch: the sample voice's decoded samples (s_dec), the synthesized models' working buffer (s_tmp); never
 * both in one call. */
static union {
    int16_t dec[2 * 64 + 4];
    fract32 tmp[OPZ_BLOCK_FRAMES];
} s_scr;
#define s_dec s_scr.dec
#define s_tmp s_scr.tmp

/* Decodes samples pos .. pos + count - 1 of a sound into s_dec, Q14: zeros before its start (played backwards) and
 * past its end. mix: s_dec's samples x ca and the new ones x cb, summed (both Q31, ramped by dca, dcb a sample).
 * Per block: 4-bit codes, then 3-bit ones from block b3 (the quiet ones: a loop each, the 4-bit ones as fast as
 * before). */
__attribute__((noinline)) static void smp_decode(const uint8_t *base, int32_t pos, uint32_t count, uint32_t len,
                                                 uint32_t b3, int mix, fract32 ca, fract32 dca, fract32 cb, fract32 dcb)
{
    uint32_t k = 0;
    for (; pos < 0 && k < count; pos++, k++) s_dec[k] = 0;
    uint32_t n = (uint32_t)pos, end = n + (count - k) > len ? (len > n ? len : n) : n + (count - k);
    while (n < end) {   /* per coded block: its scale, then its samples */
        uint32_t i = n / SMP_BLOCK, three = i >= b3;
        const uint8_t *b = base + i * SMP_BLOCK_BYTES - (three ? (i - b3) * (SMP_BLOCK_BYTES - SMP_BLOCK3_BYTES) : 0u);
        uint32_t e = 127u - (b[0] & 127u), stop = (n | (SMP_BLOCK - 1u)) + 1u;
        int32_t sc = s_smp_mant[e & 7u] >> (e >> 3);
        if (stop > end) stop = end;
        if (three) {   /* code j: bits 3j .. 3j + 2 (two bytes read: samples.h pads the data's end); each level scaled
                        * where it's read, as the 4-bit ones: a table of the block's 8 levels made first was a short
                        * loop (a table load, a multiply, a stack store last: fuse's hang, dev/docs/open-questions.md
                        * Q-buffer), the suspect of a hang on the cymbals' tails (v12) */
            uint32_t j = (n % SMP_BLOCK) * 3u;
            b++;
            if (mix) {
                for (; n < stop; n++, k++, j += 3u) {
                    int32_t v = imul(s_smp_level3[((b[j >> 3] | ((uint32_t)b[(j >> 3) + 1] << 8)) >> (j & 7u)) & 7u], sc) >> 16;
                    s_dec[k] = (int16_t)((imul(s_dec[k], ca >> 16) + imul(v, cb >> 16)) >> 15);
                    ca += dca;
                    cb += dcb;
                }
            } else {
                for (; n < stop; n++, k++, j += 3u)
                    s_dec[k] = (int16_t)(imul(s_smp_level3[((b[j >> 3] | ((uint32_t)b[(j >> 3) + 1] << 8)) >> (j & 7u)) & 7u], sc) >> 16);
            }
        } else if (mix) {
            for (; n < stop; n++, k++) {
                uint32_t code = (b[1 + ((n % SMP_BLOCK) >> 1)] >> ((n & 1u) << 2)) & 15u;
                int32_t v = imul(s_smp_level[code], sc) >> 16;
                s_dec[k] = (int16_t)((imul(s_dec[k], ca >> 16) + imul(v, cb >> 16)) >> 15);
                ca += dca;
                cb += dcb;
            }
        } else {
            for (; n < stop; n++, k++) {
                uint32_t code = (b[1 + ((n % SMP_BLOCK) >> 1)] >> ((n & 1u) << 2)) & 15u;
                s_dec[k] = (int16_t)(imul(s_smp_level[code], sc) >> 16);
            }
        }
    }
    for (; k < count; k++) s_dec[k] = mix ? (int16_t)(imul(s_dec[k], ca >> 16) >> 15) : 0;
}

/* ---- the voice ----------------------------------------------------------------------------------------------- */

typedef struct State {
    OpzAhd ahd;          /* the drum envelope's landmarks; its end moves to now when the voice ends itself */
    OpzGains gains;      /* level, pan, ramped per block */
    uint32_t pos;        /* frames since the hit */
    fract32 track_gain;  /* TE's gain for this track, from init */
    fract32 vel;         /* the hit's level from its velocity (accents not included), Q31 */
    fract32 accent;      /* how accented the hit is, 0 .. 1 (Q31); the accent dial (sustain) scales it */
    fract32 acc;         /* this block's accent: accent x the accent dial (sustain), Q31 */
    uint32_t k16, kpitch; /* the tuning factor (Q16) and the host pitch it was made for */
    uint32_t seed;
    int16_t shift;       /* the octave press, Q8 semitones */
    int16_t up;          /* the attack dial's upper half at the hit (0: none, .. 32767) */
    uint16_t tlen;       /* its transient's length (samples, from 1.45 ms in; set at its first block) */
    int16_t te, tf;      /* the transient's envelope and its factor a sample, Q15 */
    int32_t ce;          /* the compressor's detector (Q31 of s_buf: a tail's last LSBs never round it to 0) */
    int16_t cp;          /* its hit's peak (Q15 of s_buf) */
    int16_t wcur, wprev; /* its detector's window: this bucket's and the last one's peaks (Q15 of s_buf) */
    int16_t dlp;         /* the drive's split low-pass, Q15 */
    int32_t cg;          /* the compressor's gain at the last block's end (Q12) */
    uint8_t sound, key, track, choke, ending, start;
    uint8_t p_sound, p_key, p_vel;   /* the next hit, from onNoteOn; start is stored last */
    int8_t p_oct;
    uint8_t note, p_note;   /* the hit's note and the next one's (onNoteOff names the note it ends) */
    uint8_t off;            /* onNoteOff came for this hit */
    uint8_t wn;             /* the detector window's blocks in this bucket */
    int16_t hp;             /* the hit's block peak so far (Q15 of s_buf): the loop mode's roll restarts under -40 dB */
    int16_t fl0;            /* the level an end's fade started from (Q15; 0: none): its S-curve's start */
    int16_t rlag;           /* a reversed kick rolling in the loop mode: how late its hit starts after its step */
    uint16_t flen;          /* its length, samples */
    uint32_t fpos;          /* where it started */
    union {
        Smp smp;
        Tom tom;
        Kick bd;
        Snare sd;
        Rim rs;
        Clap cp;
    } u;
} State;

_Static_assert(sizeof(State) <= OPZ_VOICE_STATE_BYTES, "the voice state must fit in OPZ_VOICE_STATE_BYTES");

static const ModuleCallbackInterface *s_cb;
static uint8_t s_choke[16];   /* per track: bumped by every closed hat; an open hat that sees it move ends */

/* Scratch for one render call: the voice's mono signal at half scale, shared by every voice (the OS renders voices
 * one after the other, and each call writes what it reads). */
static fract32 s_buf[OPZ_BLOCK_FRAMES];

/* Before render returns: no loop count, pointer or CSYNC left pending (fuse v6's leave(), v11: dev/docs/engines.md,
 * rule 10, and open-questions.md, Q-buffer). */
static inline void leave(void)
{
#if defined(__bfin__)
    __asm__ volatile("LC1 = %0; P0 = %0; P1 = %0; P2 = %0; I0 = %0; I1 = %0; I2 = %0; I3 = %0; CSYNC;"
                     :: "d"(0) : "LC1", "P0", "P1", "P2", "I0", "I1", "I2", "I3", "memory");
#endif
}

/* The tables made once at load; for size (they run once). */
static void sd_init(const fract32 *sn);
static void tr_init(void);

__attribute__((optimize("Os"))) uint32_t initModule(uint32_t version, const ModuleCallbackInterface *cb, uint32_t *memRequest)
{
    (void)version;
    s_cb = cb;
    *memRequest = 0;
    tom_init();
    sd_init(cb->g_sine);
    tr_init();
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 2; k++) s_smp_lq[i][k] = (int16_t)time_q8(s_smp_decay[i][k]);
    return 1;
}

void init(void *state, uint32_t track, uint32_t arg2, void *mem, void *scratch)
{
    (void)arg2; (void)mem; (void)scratch;
    State *s = state;
    opz_clear(s, sizeof(State));
    s->track_gain = opz_track_gain(track);
    s->track = (uint8_t)(track & 15u);
}

/* A hit: only notes what it is; render starts it on its next block (render can run while this is half done). */
__attribute__((optimize("Os"))) void onNoteOn(int note, uint8_t velocity, void *state, const uint32_t *params)
{
    (void)params;
    State *s = state;
    int rel = (note < 0 ? 0 : note > 127 ? 127 : note) - OPZ_DRUM_FIRST_KEY, oct = 0;
    while (rel < 0) { rel += 24; oct--; }
    while (rel >= 24) { rel -= 24; oct++; }
#ifdef NIOH_FORCE_KEY
    rel = NIOH_FORCE_KEY;   /* opz cycles --define NIOH_FORCE_KEY=n: time one key's sound */
#endif
    int32_t sound = clampi(opz_table(KIT, rel, SOUND), 0, SOUNDS - 1);
    s->p_sound = (uint8_t)sound;
    s->p_key = (uint8_t)rel;
    s->p_vel = velocity;
    s->p_oct = (int8_t)clampi(oct, -3, 3);
    s->p_note = (uint8_t)(note & 127);
    __asm__ volatile("" ::: "memory");   /* start last: render waits for it (rule 6) */
    s->start = 1;
}

/* A note-off: the gate and loop play modes end the hit (render reads it; the gate byte says it too). Short and
 * idempotent: it only notes it, for the hit it names. */
void onNoteOff(int note, void *state)
{
    State *s = state;
    if ((note & 127) == s->note) s->off = 1;
}

/* Move the drum envelope's end to now: the host fades the voice out in `frames` and frees it. */
__attribute__((optimize("Os"))) static void end_soon(State *s, uint32_t frames)
{
    s->ahd.attack_end = s->pos;
    s->ahd.hold_end = s->pos;
    s->ahd.decay_end = s->pos + frames;
    s->ahd.coef = OPZ_ONE;
    s->ahd.shape = 0;
    s->ending = frames > OPZ_BLOCK_FRAMES ? 2 : 1;   /* 2: a choke or the gate, faded as an S-curve */
}

/* The tweak in dB (negative) as a Q31 level: a power of two, -6.02 dB each. */
static fract32 silence_level(void) { return 1 << (31 - (clampi(-opz_tweak(OPZ_TWEAK_SILENCE), 48, 120) * 100 + 301) / 602); }

/* ---- the attack's transient (its upper half, on the synthesized sounds) ----------------------------------------
 * A burst of noise band-passed around 4-5 kHz (two state-variable band-passes, then a soft clip that packs 4 dB more
 * energy under the same peak: crest 5 dB; s_tr_tab, made once, its centroid at 5.4 kHz; 512 samples, which a transient
 * at the kit's colours (up to 5 kHz, 30 ms) never comes round to),
 * read at the key's colour over that (the kit table's `transient`), from 1 ms and -12 dB (the dial just above 128) to
 * the tr_len tweak (30 ms, 40 at most: the snare's cost) and full level (255), at the key's tr_level (-12 .. +12 dB;
 * the clap +6: its own noise masks it): decaying e^(-4 n / length),
 * sharp from its first sample, added to the sound before the dynamics (velocity and the drive see it). */

#define TR_LEN 512
static int8_t s_tr_tab[TR_LEN];

__attribute__((optimize("Os"))) static void tr_init(void)
{
    uint32_t x = 0x9e3779b9u;
    int32_t l1 = 0, b1 = 0, l2 = 0, b2 = 0;
    for (int i = -256; i < TR_LEN; i++) {   /* the filters settle first */
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        int32_t v = (int32_t)x >> 20, h;
        l1 += M16(18422, b1);   /* f = 2 sin(pi 4 kHz / fs), 1 / Q = 0.7 */
        h = v - l1 - M16(22938, b1);
        b1 += M16(18422, h);
        l2 += M16(18422, b2);
        h = b1 - l2 - M16(22938, b2);
        b2 += M16(18422, h);
        if (i >= 0) {   /* x at RMS 0.45, then 1.5 x - 0.5 x^3: RMS 71 of 127 */
            int32_t c, z = clampi(b2 * 15, -32767, 32767);
            CLIP2(z, c);
            s_tr_tab[i] = (int8_t)((c * 127) >> 14);
        }
    }
}

/* The transient into s_buf (added), from the hit's second block (1.45 ms in: within every attack, and the first block
 * is a hit's costliest): up 1 .. 32767 (the dial's upper half), colour in 0.1 kHz, level in dB. Its length, level and factor are
 * made at its first block, its envelope carried in the state (Q15 of x 4: +12 dB, saturating). */
__attribute__((noinline)) __attribute__((optimize("Os", "no-tree-loop-distribute-patterns"))) static void tr_block(State *s, int32_t colour, int32_t db)
{
    uint32_t n0 = s->pos - OPZ_BLOCK_FRAMES;
    if (n0 >= s->tlen) {   /* over: no more calls (tlen 0) */
        s->tlen = 0;
        return;
    }
    if (!n0) {
        int32_t up = s->up;
        int32_t l2 = log2_q8((uint32_t)clampi(opz_tweak(OPZ_TWEAK_TR_LEN), 2, 40));
        uint32_t len = mulsat(44u, exp2q((up * l2) >> 7));    /* 44 x tr_len^up samples: 1 ms .. tr_len */
        uint32_t k = ((div1(len) >> 15) * 378197u) >> 16;    /* 4 log2(e) / len, Q16 octaves a sample */
        s->tlen = (uint16_t)(len + (len >> 1));               /* -52 dB */
        uint32_t g = exp2q((clampi(db, -12, 12) - 12) * 10885) >> 1;   /* 2^((dB - 12) / 6.02), Q15 */
        s->te = (int16_t)(((8192 + ((up * 24575) >> 15)) * g) >> 15);  /* 0.25 .. 1 x the level, Q15 of x 4 */
        s->tf = (int16_t)(exp2q(-(int32_t)k) >> 1);           /* a sample's factor, Q15 */
    }
    int32_t e = s->te, f = s->tf;
    uint32_t inc = (uint32_t)clampi(colour, 5, 80) * 38836u, ph = n0 * inc;   /* colour / 5.4 kHz, Q23: wraps */
    int32_t v = s_tr_tab[ph >> 23];
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {   /* each value read a sample ahead (the address is ready) */
        ph += inc;
        int32_t vn = s_tr_tab[ph >> 23];
        s_buf[j] = opz_add_q31(s_buf[j], opz_shl_q31(mul16(v, e), 9));
        e = M16(e, f);
        v = vn;
    }
    s->te = (int16_t)e;
    if (!e) s->tlen = 0;   /* over (its last steps fall linearly to 0): no more calls */
}

/* ---- per-sound starts and blocks -------------------------------------------------------------------------------
 * A block function writes the voice's mono signal (half scale) into s_buf and returns 0 once its sound is over. */


/* att: the attack dial's upper half (0 .. 32767): played backwards from 30 ms (just above the half) to the whole stored
 * sound (at 255), ending on the hit. */
__attribute__((noinline)) static void smp_start(State *s, int32_t att)
{
    Smp *m = &s->u.smp;
    const SmpInfo *in = &s_smp_info[s->sound - CH];
    opz_clear(m, sizeof *m);
    m->which = (uint8_t)(s->sound - CH);
    m->xf = -1;
    m->env = OPZ_ONE;
    m->rnd = s->seed;
    if (att > 0) {
        uint32_t len = (uint32_t)in->blocks * SMP_BLOCK, lo = ((uint32_t)in->rate * 983u) >> 15;   /* 30 ms */
        m->rev = 1;
        m->pos = lo + (((len - lo) * (uint32_t)((att * att) >> 15)) >> 15);
    }
}


/* The samples tweak's boost (dB) as a Q16 gain, made when it moves (a constant on the OP-Z). */
static int32_t s_boost_db = -1;
static uint32_t s_boost;

static uint32_t smp_boost(void)
{
    int32_t db = clampi(opz_tweak(OPZ_TWEAK_SAMPLES), 0, 9);
    if (db != s_boost_db) {
        s_boost = exp2q(db * 10885);
        s_boost_db = db;
    }
    return s_boost;
}

/* -dB x 2 (Q8) of a sound's source at its sample x: its envelope table, linear between the steps. Per block. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static int32_t smp_env(const SmpInfo *in, uint32_t x)
{
    const uint8_t *e = s_smp_env + in->envi;
    uint32_t n = ((uint32_t)in->end - in->env0 + SMP_ENV_STEP - 1u) / SMP_ENV_STEP, i, f;
    x = x > in->env0 ? x - in->env0 : 0;
    i = x / SMP_ENV_STEP;
    f = x % SMP_ENV_STEP;
    if (i + 1u >= n) return e[n - 1u] << 8;
    return (e[i] << 8) + (e[i + 1u] - e[i]) * (int32_t)f;
}

/* The level a sample recorded at p plays at to stand for the source's time t: the source's level at t over p's, Q15. */
__attribute__((optimize("Os"))) static int32_t smp_ratio(const SmpInfo *in, uint32_t t, uint32_t p) { return db2_q15(smp_env(in, t) - smp_env(in, p)); }

/* The VCA played backwards: its level `p / inc` output samples after the hit, for a time constant of 2^(l / 256). */
__attribute__((noinline)) __attribute__((optimize("Os"))) static fract32 smp_rev_vca(int32_t p, uint32_t inc, int32_t l)
{
    uint32_t rem = p > 0 ? mulsat((uint32_t)p, div1(inc)) >> 15 : 0;   /* p / inc */
    uint32_t x = exp2q((log2_q8(rem) - l) << 8);                         /* rem / tau, Q16 */
    uint32_t a = mulsat(x, 94548u);                                     /* x log2(e) */
    uint32_t v = a >= (31u << 16) ? 0 : exp2q(-(int32_t)a);
    return v >= 0x10000u ? OPZ_ONE : (fract32)(v << 15);
}

/* The sample voice, written into s_buf. hold: the key is held in the loop play mode (the tail loops at its level). */
__attribute__((noinline)) static int smp_block(State *s, const uint32_t *params, uint32_t pitch, int hold)
{
    Smp *m = &s->u.smp;
    const SmpInfo *in = &s_smp_info[m->which];
    const uint8_t *base = s_smp_data + in->first;
    uint32_t len = (uint32_t)in->blocks * SMP_BLOCK, x = in->xfade, stop = (len < in->end ? len : in->end) - x;
    int32_t d1 = dial(params[OPZ_P_P1]), d2 = dial(params[OPZ_P_P2]), dd = dial(params[OPZ_P_DECAY]);
    dd = (int32_t)(((uint32_t)dd * (uint32_t)clampi(opz_table(KIT, s->key, DECAY), 1, 100) * 655u) >> 16);

    /* rate: the sample's own over the OP-Z's, then tune (+-6 semitones), the octave and the host's tuning; <= 1.125:
     * the decoding grows with it (a crossfade's twice), and over it the open hat's costliest blocks passed 188 cycles
     * a sample (crashcheck --soak). The hats reach +9.1 semitones over their own pitch, the cymbals +11.7: P1's
     * range whole, an octave press up (or bend, the LFO) stops there */
    uint32_t inc = (uint32_t)in->rate * 97391u >> 16;   /* rate / 44100, Q16 */
    inc = mulsat(inc, semis_q16(along(-6 * 256, 6 * 256, d1) + s->shift));
    inc = mulsat(inc, (pitch > 4 * OPZ_DRUM_UNITY_PITCH ? 4 * OPZ_DRUM_UNITY_PITCH : pitch) << 6);
    if (inc > 0x12000u) inc = 0x12000u;

    /* the VCA (Decay: an exponential, its time constant 2^(l / 256) samples), held with the loop; the level is the
     * source's (halved) with the samples tweak's boost */
    int32_t l = along(s_smp_lq[m->which][0], s_smp_lq[m->which][1], dd);
    /* held in the loop mode, the time stops at the stored part's end (pos runs to it in every crossfade: frozen
     * before, the head dipped by its decay there); the closed hat, stored whole, at the crossfade's start */
    int frozen = hold && m->t >= (len < in->end ? len : stop), alive;
    fract32 env = m->env, end = frozen ? env : mulq(env, decay64(l)), g0, g1;
    fract32 g = (fract32)((uint32_t)in->gain * smp_boost());   /* Q31 */
    uint32_t frac = m->frac;
    int32_t q, step;
    if (m->rev) {
        /* backwards, from the start point to the hit, at the VCA's level there forwards (the swell mirrors the decay) */
        int32_t p = (int32_t)((m->pos << 16) | frac), pe = p - (int32_t)(OPZ_BLOCK_FRAMES * inc), b = pe >> 16;
        q = p - b * 65536;
        step = -(int32_t)inc;
        smp_decode(base, b, (uint32_t)(q >> 16) + 2u, len, in->b3, 0, 0, 0, 0, 0);
        g0 = smp_rev_vca(p, inc, l);
        g1 = smp_rev_vca(pe, inc, l);
        m->pos = pe > 0 ? (uint32_t)pe >> 16 : 0;
        m->frac = pe > 0 ? (uint32_t)pe & 0xffffu : 0;
        alive = pe > 0;
    } else {
        uint32_t pos = m->pos, t = m->t, adv = (frac + OPZ_BLOCK_FRAMES * inc) >> 16, need = adv + 2u;
        /* the loop: at the stored part's end (less the crossfade), on to a random restart point, while the source
         * lasts (or the key is held in the loop mode) */
        if (m->xf < 0 && pos >= stop && (t + x < in->end || hold)) {
            uint32_t r = m->rnd;
            r ^= r << 13;
            r ^= r >> 17;
            r ^= r << 5;
            m->rnd = r;
            m->posb = in->r0 + (((r >> 16) * (uint32_t)(in->r1 - in->r0)) >> 16) + (pos - stop);   /* as late as the jump */
            m->xf = 0;
        }
        uint32_t t1 = frozen ? t : t + adv;
        g0 = env;
        g1 = end;
        if (t != pos) {   /* past the first jump: at the level of the time it stands for */
            g0 = mulq(g0, smp_ratio(in, t, pos) << 16);
            g1 = mulq(g1, smp_ratio(in, t1, pos + adv) << 16);
        }
        smp_decode(base, (int32_t)pos, need, len, in->b3, 0, 0, 0, 0, 0);
        if (m->xf >= 0) {   /* the restart mixed in: equal power, at its level relative to the head's */
            uint32_t rx = div1(x), p0 = (uint32_t)m->xf, p1 = p0 + OPZ_BLOCK_FRAMES;
            if (p0 > x) p0 = x;
            if (p1 > x) p1 = x;
            uint32_t ph0 = (p0 * rx) >> 1, ph1 = (p1 * rx) >> 1;   /* quarter turns */
            fract32 rab = smp_ratio(in, pos, m->posb) << 16;
            fract32 ca0 = sine(0x40000000u + ph0), ca1 = sine(0x40000000u + ph1);
            fract32 cb0 = mulq(sine(ph0), rab), cb1 = mulq(sine(ph1), rab);
            smp_decode(base, (int32_t)m->posb, need, len, in->b3, 1, ca0, (ca1 - ca0) >> 6, cb0, (cb1 - cb0) >> 6);
            m->posb += adv;
            if ((m->xf += (int32_t)adv) >= (int32_t)x) {
                pos = m->posb - adv;
                m->xf = -1;
            }
        }
        q = (int32_t)frac;
        step = (int32_t)inc;
        m->pos = pos + adv;
        m->frac = (frac + OPZ_BLOCK_FRAMES * inc) & 0xffffu;
        m->t = t1;
        alive = (m->pos < len || m->xf >= 0) && t1 < in->end;
    }

    /* interpolated (linear) and toned: out = lp + t (x - lp), a shelf over a one-pole low-pass at ~2.4 kHz. P2 0: t 1
     * (flat: the samples as stored, a drum track's P2 as it starts) .. 255: 2 (+3.4 dB at 2.4 kHz, +5.2 dB up top) */
    fract32 genv = mulq(g0, g), denv = (mulq(g1, g) - genv) >> 6;
    int32_t tn = 16384 + (d2 >> 2), lp = m->lp;   /* 1 .. 2 in Q14 */
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    /* asm (the same bits: compare the outHash with NIOH_NO_ASM): 16-bit wrapping where the C's imul truncates (only
     * xs, lp and y mod 2^16 reach the output), genv >= 0 (no -1 x -1 product). The next sample's address is made
     * mid-loop, well before its loads. */
    {
        int32_t *rd;
        fract32 *pp = s_buf;
        uint32_t lk = (9480u << 16) | (uint16_t)lp, xt = (uint32_t)tn << 16;
        int32_t t0, t1;
        __asm__ volatile(
            "I2 = %[pp];\n\t"
            "%[t1] = %[q] >> 16;\n\t"
            "%[pp] = %[t1];\n\t"
            "%[pp] = %[dec] + (%[pp] << 1);\n\t"
            "%[rd] = 64 (X);\n\t"
            "LSETUP (1f, 2f) LC0 = %[rd];\n"
            "1: %[xt].L = %[q].L >> 1 || %[t1] = W[%[pp]] (X) || NOP;\n\t"
            "%[q] = %[q] + %[st] (NS) || %[t0] = W[%[pp] + 2] (X) || NOP;\n\t"
            "%[t0].L = %[t0].L - %[t1].L (NS);\n\t"
            "%[t0].L = %[t0].L * %[xt].L (T);\n\t"
            "%[xt].L = %[t0].L + %[t1].L (NS);\n\t"
            "%[t1] = %[q] >> 16;\n\t"
            "%[pp] = %[t1];\n\t"
            "%[t0].L = %[xt].L - %[lk].L (NS);\n\t"
            "%[t0].L = %[t0].L * %[lk].H (T);\n\t"
            "%[lk].L = %[lk].L + %[t0].L (NS);\n\t"
            "%[t0].L = %[xt].L - %[lk].L (NS);\n\t"
            "%[pp] = %[dec] + (%[pp] << 1);\n\t"
            "%[t0] = %[t0].L * %[xt].H;\n\t"
            "%[t0] = %[t0] >>> 15;\n\t"
            "%[t0].L = %[t0].L + %[lk].L (NS);\n\t"
            "%[t0] = %[t0].L * %[g].H;\n\t"
            "%[t0] = %[t0] << 1;\n"
            "2: %[g] = %[g] + %[dg] (NS) || [I2++] = %[t0] || NOP;\n\t"
            : [q] "+d"(q), [g] "+d"(genv), [lk] "+d"(lk), [xt] "+d"(xt), [t0] "=&d"(t0), [t1] "=&d"(t1),
              [pp] "+a"(pp), [rd] "=&a"(rd)
            : [st] "d"(step), [dg] "d"(denv), [dec] "a"(s_dec)
            : "I2", "LC0", "LT0", "LB0", "memory");
        lp = (int16_t)lk;
    }
#else
    const int16_t *dec = s_dec;
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
        uint32_t i = (uint32_t)q >> 16;
        int32_t d0 = dec[i], xs = d0 + (imul(dec[i + 1] - d0, (int32_t)(((uint32_t)q & 0xffffu) >> 1)) >> 15);
        lp += imul(xs - lp, 9480) >> 15;   /* a = 0.289: ~2.4 kHz */
        int32_t y = lp + (imul(xs - lp, tn) >> 14);
        s_buf[j] = imul(y, genv >> 16) << 2;   /* half scale, the 909's level (x 2) */
        genv += denv;
        q += step;
    }
#endif
    m->lp = lp;
    m->env = end;
    return alive && end > silence_level();
}

__attribute__((noinline)) __attribute__((optimize("Os"))) static void tom_start(State *s)
{
    Tom *t = &s->u.tom;
    const TomK *k;
    t->which = (uint8_t)(s->sound == HT ? 2 : s->sound == MT ? 1 : 0);
    k = &s_tom[t->which];
    for (int i = 0; i < 3; i++) t->ph[i] = (uint32_t)k->ph[i] << 16;
    for (int i = 0; i < TE_COUNT; i++) t->e[i] = OPZ_ONE;
    t->n1.low = t->n1.band = t->c1.low = t->c1.band = 0;
    t->zlast = 0;
    t->blocks = 0;
    t->key = 0;
    t->sw = 0xffff;
}

#if defined(__bfin__) && !defined(NIOH_NO_ASM)
/* TANHV's coefficients as two 2 x 16 words for the toms' asm (its last, 6114, rides with each loop's input scale) */
#define TOM_K1 (((uint32_t)(uint16_t)-28722 << 16) | 10606u)
#define TOM_K2 (((uint32_t)(uint16_t)-15574 << 16) | 29624u)
/* TANHV on R1.L (v) in asm: R3 = y (32 bits); R2 its scratch; k1, k2 and kc (6114 in .L) the coefficients */
#define TOM_TANH_ASM                                                                                                 \
    "R2.L = R1.L * R1.L (T);\n\t"                                                                                   \
    "R3.L = R2.L * %[k1].L (T);\n\t"                                                                                \
    "R3.L = R3.L + %[k1].H (S);\n\t"                                                                                \
    "R3.L = R3.L * R2.L (T);\n\t"                                                                                   \
    "R3.L = R3.L + %[k2].L (S);\n\t"                                                                                \
    "R3.L = R3.L * R2.L (T);\n\t"                                                                                   \
    "R3.L = R3.L + %[k2].H (S);\n\t"                                                                                \
    "R3.L = R3.L * R2.L (T);\n\t"                                                                                   \
    "R3.L = R3.L + %[kc].L (S);\n\t"                                                                                \
    "R3 = R3.L * R1.L;\n\t"                                                                                         \
    "R3 = R3 >>> 12;\n\t"
#endif

/* A 16-bit gain ramped across the block: g0 + j * dg (both << 16). */
#define RAMP(g0, g1) int32_t g0##_r = (g0) << 16, g0##_d = (((g1) - (g0)) << 16) >> 6
#define RAMP32(g0, g1) int32_t g0##_r = (g0) << 16, g0##_d = (((g1) - (g0)) << 16) >> 5
#define RAMP8(g0, g1) int32_t g0##_r = (g0) << 16, g0##_d = (((g1) - (g0)) << 16) >> 3

__attribute__((noinline)) static int tom_block(State *s, const uint32_t *params, uint32_t k16)
{
    Tom *t = &s->u.tom;
    const TomK *k = &s_tom[t->which];
    const fract32 *sn = s_cb->g_sine;
    int32_t d1 = dial(params[OPZ_P_P1]), d2 = dial(params[OPZ_P_P2]), dd = dial(params[OPZ_P_DECAY]);
    if (t->key != (uint32_t)dd + 1u || t->blocks == t->sw) tom_factors(t, dd);
    if (t->blocks >= t->len || t->e[TE_EB] < 0x8000) return 0;
    fract32 *e = t->e, n[TE_COUNT];
    for (int i = 0; i < TOM_FIXED; i++) n[i] = env_next(e[i], s_tom_cf[t->which][i]);
    for (int i = TOM_FIXED; i < TE_COUNT; i++) n[i] = env_next(e[i], t->fd[i - TOM_FIXED]);
    int first = t->blocks == 0;

    /* the tune dial: the anchor on its curve (tune 0, noon, 10), the calibration between low, centre and high;
     * P2 scales the sweeps (noon as voiced) */
    int32_t c0 = k->hz[0], c2 = k->hz[1], c3 = k->hz[2], tq = d1 >> 1;
    int32_t anchor = c0 + (((c3 - c0) * tq) >> 15) + (((c2 - ((c0 + c3) >> 1)) * ((tq * (32768 - tq)) >> 13)) >> 15);
    uint32_t dk = ((uint32_t)d1 << 16) | (uint32_t)d2;
    if (first || dk != t->dkey) {
        t->dkey = dk;
        t->dv[0] = (int16_t)((three(k->fast, d1) * d2) >> 15);
        t->dv[1] = (int16_t)((three(k->slow, d1) * d2) >> 15);
        t->dv[2] = (int16_t)three(k->glide, d1);
        t->dv[3] = (int16_t)three(k->alvl, d1);
    }
    int32_t fd = t->dv[0], sd = t->dv[1], gl = t->dv[2], al = t->dv[3];
    int32_t hz0 = anchor + ((fd * ((e[TE_F] >> 16) - k->fast_off)) >> 15) + ((sd * ((e[TE_S] >> 16) - k->slow_off)) >> 15);
    int32_t hz1 = anchor + ((fd * ((n[TE_F] >> 16) - k->fast_off)) >> 15) + ((sd * ((n[TE_S] >> 16) - k->slow_off)) >> 15);
    /* each block starts where the last ended (the same values unless a dial moved: then it glides) */
    uint32_t im1 = hz4_inc(hz1, k16), im = first ? hz4_inc(hz0, k16) : t->inc[0];
    uint32_t is1 = opz_mul_u32_shr16(im1, (uint32_t)k->sub_ratio << 1), is_ = first ? opz_mul_u32_shr16(im, (uint32_t)k->sub_ratio << 1) : t->inc[1];
    int32_t ah = (anchor * k->a_ratio) >> 12;
    uint32_t ia1 = hz4_inc(ah + ((gl * (n[TE_G] >> 16)) >> 15), k16), ia = first ? hz4_inc(ah + ((gl * (e[TE_G] >> 16)) >> 15), k16) : t->inc[2];
    t->inc[0] = im1;
    t->inc[1] = is1;
    t->inc[2] = ia1;

    /* the drive g = 1 + (start - 1) D into tanh, normalised by tanh(g); the body's rise after it */
    int32_t g0 = 4096 + (((k->drive - 4096) * (e[TE_D] >> 16)) >> 15), g1 = 4096 + (((k->drive - 4096) * (n[TE_D] >> 16)) >> 15);
    int32_t ib0 = (g0 * (e[TE_EB] >> 16)) >> 15, ib1 = (g1 * (n[TE_EB] >> 16)) >> 15;   /* Q12 */
    int32_t is0 = (g0 * (e[TE_ES] >> 16)) >> 15, is1g = (g1 * (n[TE_ES] >> 16)) >> 15;
    int32_t r0 = (OPZ_ONE - e[TE_RB]) >> 16, r1 = (OPZ_ONE - n[TE_RB]) >> 16;
    int32_t ob1 = recipq(tanh12(g1) << 16) >> 15, ob0 = first ? recipq(tanh12(g0) << 16) >> 15 : t->obp;   /* 1 / (2 tanh g), Q16 */
    t->obp = ob1;
    ob0 = (ob0 * r0) >> 16;   /* rise / tanh g, Q14 */
    ob1 = (ob1 * r1) >> 16;
    int32_t os0 = imul(ob0, k->sub_lvl) >> 15, os1 = imul(ob1, k->sub_lvl) >> 15;
    /* the attack partial: its level x its decay x its rise, Q14 */
    int32_t ag0 = (((al * (e[TE_A] >> 16)) >> 15) * ((OPZ_ONE - e[TE_AR]) >> 16)) >> 13;
    int32_t ag1 = (((al * (n[TE_A] >> 16)) >> 15) * ((OPZ_ONE - n[TE_AR]) >> 16)) >> 13;

    /* Everything but the click runs at half rate (22.05 kHz: the body, the attack partial and the noise band stay
     * under ~3 kHz) into h[32], in Q29 (Q13 << 16), one layer per pass (fewer live values, no spills): main, sub,
     * attack, then the noise and the output's tanh. Then linear interpolation to 44.1 kHz (one sample late) with the
     * click at full rate. Each pair's phase step is the two samples' sum; gains ramp in 16 bits. */
    fract32 *h = s_tmp, *wv = s_buf;   /* s_buf: the sub's waveform, then the click's noise, until the end */
    uint32_t pm = t->ph[0], ps = t->ph[1], pa = t->ph[2];
    {
        /* main = s (1 + 3 h3 + 5 h5 - (4 h3 + 20 h5) s^2 + 16 h5 s^4) + h2 sin 2 phase (Chebyshev), at half scale; the
         * phase steps by the block's mean increment (the sweep moves < 2 Hz a block) */
        int32_t ca = 16384 + ((3 * k->h3 + 5 * k->h5) >> 1), h2 = k->h2 >> 1, c2 = -((4 * k->h3 + 20 * k->h5) >> 1), c4 = 8 * k->h5;
        uint32_t i2 = im + im1;
        /* sub = u (1 + 3 k - 4 k u^2), at half scale */
        int32_t sa = 16384 + ((3 * k->sub_h3) >> 1), s2c = -2 * k->sub_h3;
        uint32_t i2s = is_ + is1;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
        /* asm (the same bits: NIOH_NO_ASM): each sine read as its whole Q31 entry (its high half used), the next
         * phase's entry found after this sample's polynomial; the sums kept in 16 bits (the tanh reads those) */
        {
            uint32_t ka = ((uint32_t)c2 << 16) | (uint16_t)c4, kb = ((uint32_t)h2 << 16) | (uint16_t)ca;
            __asm__ volatile(
                "I0 = %[h];\n\t"
                "P2 = 32 (X);\n\t"
                "%[ph] = %[ph] + %[i2] (NS);\n\t"
                "R2 = %[ph] >> 19;\n\t"
                "P1 = R2;\n\t"
                "P1 = %[sn] + (P1 << 2);\n\t"
                "R2 = %[ph] << 1 || R0 = [P1] || NOP;\n\t"
                "R2 = R2 >> 19;\n\t"
                "P0 = R2;\n\t"
                "P0 = %[sn] + (P0 << 2);\n\t"
                "R1 = [P0];\n\t"
                "LSETUP (1f, 2f) LC0 = P2;\n"
                "1: R2.L = R0.H * R0.H (T);\n\t"
                "R3.L = %[ka].L * R2.L (T);\n\t"
                "R3.L = R3.L + %[ka].H (S);\n\t"
                "R3.L = R2.L * R3.L (T);\n\t"
                "R3.L = R3.L + %[kb].L (S);\n\t"
                "R3.L = R0.H * R3.L (T);\n\t"
                "R1.L = %[kb].H * R1.H (T);\n\t"
                "R3.L = R3.L + R1.L (NS);\n\t"
                "%[ph] = %[ph] + %[i2] (NS) || [I0++] = R3 || NOP;\n\t"
                "R2 = %[ph] >> 19;\n\t"
                "P1 = R2;\n\t"
                "P1 = %[sn] + (P1 << 2);\n\t"
                "R2 = %[ph] << 1 || R0 = [P1] || NOP;\n\t"
                "R2 = R2 >> 19;\n\t"
                "P0 = R2;\n\t"
                "P0 = %[sn] + (P0 << 2);\n"
                "2: R1 = [P0];\n\t"
                "%[ph] = %[ph] - %[i2] (NS);\n\t"
                : [ph] "+d"(pm)
                : [i2] "d"(i2), [ka] "d"(ka), [kb] "d"(kb), [sn] "a"(sn), [h] "a"(h)
                : "R0", "R1", "R2", "R3", "P0", "P1", "P2", "I0", "LC0", "LT0", "LB0", "memory");
            uint32_t kk = ((uint32_t)sa << 16) | (uint16_t)s2c;
            __asm__ volatile(
                "I0 = %[wv];\n\t"
                "P2 = 32 (X);\n\t"
                "%[ph] = %[ph] + %[i2] (NS);\n\t"
                "R3 = %[ph] >> 19;\n\t"
                "P1 = R3;\n\t"
                "P1 = %[sn] + (P1 << 2);\n\t"
                "R1 = [P1];\n\t"
                "LSETUP (1f, 2f) LC0 = P2;\n"
                "1: R2.L = R1.H * R1.H (T);\n\t"
                "R2.L = %[kk].L * R2.L (T);\n\t"
                "R2.L = R2.L + %[kk].H (S);\n\t"
                "R2.L = R1.H * R2.L (T);\n\t"
                "%[ph] = %[ph] + %[i2] (NS) || [I0++] = R2 || NOP;\n\t"
                "R3 = %[ph] >> 19;\n\t"
                "P1 = R3;\n\t"
                "P1 = %[sn] + (P1 << 2);\n"
                "2: R1 = [P1];\n\t"
                "%[ph] = %[ph] - %[i2] (NS);\n\t"
                : [ph] "+d"(ps)
                : [i2] "d"(i2s), [kk] "d"(kk), [sn] "a"(sn), [wv] "a"(wv)
                : "R1", "R2", "R3", "P1", "P2", "I0", "LC0", "LT0", "LB0", "memory");
        }
#else
        fract32 *p = h;
        for (int j = 0; j < 32; j++) {
            pm += i2;
            int32_t sv = SIN15(sn, pm), s2 = M16(sv, sv);
            *p++ = M16(sv, A16(ca, M16(s2, A16(c2, M16(c4, s2))))) + M16(h2, SIN15(sn, pm << 1));
        }
        p = wv;
        for (int j = 0; j < 32; j++) {
            ps += i2s;
            int32_t u = SIN15(sn, ps);
            *p++ = M16(u, A16(sa, M16(s2c, M16(u, u))));
        }
#endif
    }
    {
        /* each into tanh(g w) as v = g w / 3: the drive at the block's mean, the output gain (the body's rise) ramped */
        int32_t ib = ((ib0 + ib1) * 21845) >> 15, ob = ob0, dob = (ob1 - ob0) >> 5;
        int32_t is = ((is0 + is1g) * 21845) >> 15, os = os0, dos = (os1 - os0) >> 5;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
        {
            uint32_t kc = ((uint32_t)ib << 16) | 6114u, g = ((uint32_t)dob << 16) | (uint16_t)ob;
            __asm__ volatile(
                "I0 = %[h];\n\t"
                "I1 = %[h];\n\t"
                "P2 = 32 (X);\n\t"
                "R0 = [I0++];\n\t"
                "LSETUP (1f, 2f) LC0 = P2;\n"
                "1: R1.L = R0.L * %[kc].H (T);\n\t"
                "R1.L = R1.L << 2 (S) || R0 = [I0++] || NOP;\n\t"
                TOM_TANH_ASM
                "R3 = R3.L * %[g].L;\n\t"
                "R3 = R3 >>> 1;\n"
                "2: %[g].L = %[g].L + %[g].H (NS) || [I1++] = R3 || NOP;\n\t"
                : [g] "+d"(g)
                : [h] "a"(h), [kc] "d"(kc), [k1] "d"(TOM_K1), [k2] "d"(TOM_K2)
                : "R0", "R1", "R2", "R3", "P2", "I0", "I1", "LC0", "LT0", "LB0", "memory");
            kc = ((uint32_t)is << 16) | 6114u;
            g = ((uint32_t)dos << 16) | (uint16_t)os;
            __asm__ volatile(
                "I0 = %[wv];\n\t"
                "I1 = %[h];\n\t"
                "I2 = %[h];\n\t"
                "P2 = 32 (X);\n\t"
                "R0 = [I0++];\n\t"
                "LSETUP (1f, 2f) LC0 = P2;\n"
                "1: R1.L = R0.L * %[kc].H (T);\n\t"
                "R1.L = R1.L << 2 (S) || R0 = [I0++] || NOP;\n\t"
                TOM_TANH_ASM
                "R3 = R3.L * %[g].L || R1 = [I1++] || NOP;\n\t"
                "R3 = R3 >>> 1;\n\t"
                "R3 = R3 + R1 (NS);\n"
                "2: %[g].L = %[g].L + %[g].H (NS) || [I2++] = R3 || NOP;\n\t"
                : [g] "+d"(g)
                : [h] "a"(h), [wv] "a"(wv), [kc] "d"(kc), [k1] "d"(TOM_K1), [k2] "d"(TOM_K2)
                : "R0", "R1", "R2", "R3", "P2", "I0", "I1", "I2", "LC0", "LT0", "LB0", "memory");
        }
#else
        fract32 *p = h;
        for (int j = 0; j < 32; j++) {
            int32_t y;
            TANHV(SHL16(M16(*p, ib), 2), y);
            *p++ = mul16(y, ob) >> 1;
            ob += dob;
        }
        const fract32 *q = wv;
        p = h;
        for (int j = 0; j < 32; j++) {
            int32_t y;
            TANHV(SHL16(M16(*q++, is), 2), y);
            *p++ += mul16(y, os) >> 1;
            os += dos;
        }
#endif
    }
    if (ag0 + ag1 > 8) {
        int32_t ag = ag0, dag = (ag1 - ag0) >> 5;
        uint32_t i2 = ia + ia1;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
        uint32_t g = ((uint32_t)dag << 16) | (uint16_t)ag;
        __asm__ volatile(
            "I0 = %[h];\n\t"
            "I1 = %[h];\n\t"
            "P2 = 32 (X);\n\t"
            "%[ph] = %[ph] + %[i2] (NS);\n\t"
            "R2 = %[ph] >> 19;\n\t"
            "P1 = R2;\n\t"
            "P1 = %[sn] + (P1 << 2);\n\t"
            "R1 = [P1];\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R1 = R1.H * %[g].L || R0 = [I0++] || NOP;\n\t"
            "R1 = R1 >>> 1;\n\t"
            "R0 = R0 + R1 (NS);\n\t"
            "%[g].L = %[g].L + %[g].H (NS) || [I1++] = R0 || NOP;\n\t"
            "%[ph] = %[ph] + %[i2] (NS);\n\t"
            "R2 = %[ph] >> 19;\n\t"
            "P1 = R2;\n\t"
            "P1 = %[sn] + (P1 << 2);\n"
            "2: R1 = [P1];\n\t"
            "%[ph] = %[ph] - %[i2] (NS);\n\t"
            : [ph] "+d"(pa), [g] "+d"(g)
            : [i2] "d"(i2), [sn] "a"(sn), [h] "a"(h)
            : "R0", "R1", "R2", "P1", "P2", "I0", "I1", "LC0", "LT0", "LB0", "memory");
#else
        fract32 *p = h;
        for (int j = 0; j < 32; j++) {
            pa += i2;
            *p++ += mul16(SIN15(sn, pa), ag) >> 1;
            ag += dag;
        }
#endif
    } else {
        pa += (ia + ia1) << 5;
    }
    t->ph[0] = pm;
    t->ph[1] = ps;
    t->ph[2] = pa;

    /* the noise (a 548 Hz band, Q 0.69, for the 300 Hz - 1 kHz band, its burst and its rise; x 1.33: the band's peak
     * to the original filters'; / sqrt 2: white noise at half rate is twice as dense) into the output's tanh(out x)
     * (as v = out x / 3: out x 4/3 on x's Q13); then the click (1.5 kHz up, its top the interpolation's roll-off),
     * after it: x its slope there (1 - y^2) and its input scale. One xorshift word, two noises (its halves). */
    int32_t ng0 = (k->nlvl * ((imul(k->nburst, e[TE_NB] >> 16) >> 15) + (imul((OPZ_ONE - e[TE_NR]) >> 16, e[TE_N] >> 16) >> 15))) >> 14;
    int32_t ng1 = (k->nlvl * ((imul(k->nburst, n[TE_NB] >> 16) >> 15) + (imul((OPZ_ONE - n[TE_NR]) >> 16, n[TE_N] >> 16) >> 15))) >> 14;
    ng0 = (ng0 * 30816) >> 15;
    ng1 = (ng1 * 30816) >> 15;
    int32_t cg0 = (k->clvl * ((imul((OPZ_ONE - e[TE_CR]) >> 16, e[TE_C] >> 16) >> 15) + ((k->cburst * (e[TE_CB] >> 16)) >> 12))) >> 15;
    int32_t cg1 = (k->clvl * ((imul((OPZ_ONE - n[TE_CR]) >> 16, n[TE_C] >> 16) >> 15) + ((k->cburst * (n[TE_CB] >> 16)) >> 12))) >> 15;
    int32_t out = k->out, oq = (out * 43691) >> 15;
    cg0 = (((cg0 * out) >> 14) * 23170) >> 15;
    cg1 = (((cg1 * out) >> 14) * 23170) >> 15;
    uint32_t x = s->seed | 1u;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    /* asm (the same bits: NIOH_NO_ASM): the noise band added into h first, then the output's tanh on its own (as when
     * there is no noise), the click, the interpolation; the filters' states in 16 bits (the C's M16 truncates them) */
    int noisy = ng0 + ng1 + cg0 + cg1 > 16;
    if (noisy) {
        int32_t ng = ng0, dng = (ng1 - ng0) >> 5;   /* Q11 */
        int32_t f = svf_f(k->n_hz << 1);
        uint32_t lb = ((uint32_t)t->n1.band << 16) | (uint16_t)t->n1.low, fk = (14713u << 16) | (uint16_t)f;
        uint32_t g = ((uint32_t)dng << 16) | (uint16_t)ng;
        __asm__ volatile(
            "I0 = %[h];\n\t"
            "I1 = %[h];\n\t"
            "I2 = %[wv];\n\t"
            "P2 = 32 (X);\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R1 = %[x] << 13;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R1 = %[x] >> 17;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R1 = %[x] << 5;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R2 = %[x] >>> 17;\n\t"
            "R1 = %[x] << 16;\n\t"
            "R1 = R1 >>> 17;\n\t"
            "R0.L = %[fk].L * %[lb].H (T) || [I2++] = R1 || NOP;\n\t"
            "%[lb].L = %[lb].L + R0.L (NS);\n\t"
            "R0.L = %[fk].H * %[lb].H (T);\n\t"
            "R2.L = R2.L - %[lb].L (NS);\n\t"
            "R2.L = R2.L - %[lb].H (NS);\n\t"
            "R2.L = R2.L - R0.L (NS);\n\t"
            "R0.L = %[fk].L * R2.L (T);\n\t"
            "%[lb].H = %[lb].H + R0.L (NS);\n\t"
            "R0 = %[lb].H * %[g].L || R1 = [I0++] || NOP;\n\t"
            "R0 = R0 << 3;\n\t"
            "R0 = R0 + R1 (NS);\n"
            "2: %[g].L = %[g].L + %[g].H (NS) || [I1++] = R0 || NOP;\n\t"
            : [x] "+d"(x), [lb] "+d"(lb), [g] "+d"(g)
            : [h] "a"(h), [wv] "a"(wv), [fk] "d"(fk)
            : "R0", "R1", "R2", "P2", "I0", "I1", "I2", "LC0", "LT0", "LB0", "memory");
        t->n1.low = (int16_t)lb;
        t->n1.band = (int16_t)(lb >> 16);
    }
    {
        uint32_t kc = ((uint32_t)oq << 16) | 6114u;
        __asm__ volatile(
            "I0 = %[h];\n\t"
            "I1 = %[h];\n\t"
            "P2 = 32 (X);\n\t"
            "R0 = [I0++];\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R1.L = R0.H * %[kc].H (T) || R0 = [I0++] || NOP;\n\t"
            TOM_TANH_ASM
            "2: [I1++] = R3;\n\t"
            :
            : [h] "a"(h), [kc] "d"(kc), [k1] "d"(TOM_K1), [k2] "d"(TOM_K2)
            : "R0", "R1", "R2", "R3", "P2", "I0", "I1", "LC0", "LT0", "LB0", "memory");
    }
    if (noisy && cg0 + cg1 > 8) {
        int32_t cg = cg0, dcg = (cg1 - cg0) >> 5;
        int32_t fc = 2 * k->c_a - ((k->c_a * k->c_a) >> 15);   /* the click's pole at half rate */
        uint32_t ch = (uint32_t)t->c1.low, kf = (32767u << 16) | (uint16_t)fc, g = ((uint32_t)dcg << 16) | (uint16_t)cg;
        __asm__ volatile(
            "I0 = %[h];\n\t"
            "I1 = %[wv];\n\t"
            "I2 = %[h];\n\t"
            "P2 = 32 (X);\n\t"
            "R1 = [I1++];\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R2.L = R1.L - %[ch].L (NS) || R0 = [I0++] || NOP;\n\t"
            "R2.L = R2.L * %[kf].L (T);\n\t"
            "%[ch].L = %[ch].L + R2.L (NS);\n\t"
            "R2.L = R1.L - %[ch].L (NS);\n\t"
            "R3.L = R0.L * R0.L (T) || R1 = [I1++] || NOP;\n\t"
            "R3.L = %[kf].H - R3.L (NS);\n\t"
            "R3.L = %[g].L * R3.L (T);\n\t"
            "R3.L = R2.L * R3.L (T);\n\t"
            "R3 = R3.L (X);\n\t"
            "R0 = R0 + R3 (NS);\n"
            "2: %[g].L = %[g].L + %[g].H (NS) || [I2++] = R0 || NOP;\n\t"
            : [ch] "+d"(ch), [g] "+d"(g)
            : [h] "a"(h), [wv] "a"(wv), [kf] "d"(kf)
            : "R0", "R1", "R2", "R3", "P2", "I0", "I1", "I2", "LC0", "LT0", "LB0", "memory");
        t->c1.low = (int16_t)ch;
    }

    /* to 44.1 kHz */
    int32_t prev = t->zlast;
    __asm__ volatile(
        "I0 = %[h];\n\t"
        "I1 = %[o];\n\t"
        "P2 = 32 (X);\n\t"
        "LSETUP (1f, 2f) LC0 = P2;\n"
        "1: R0 = [I0++];\n\t"
        "R1 = R0 + %[prev] (NS);\n\t"
        "R1 = R1 << 14;\n\t"
        "R2 = R0 << 15 || [I1++] = R1 || NOP;\n"
        "2: %[prev] = PACK (R0.H, R0.L) || [I1++] = R2 || NOP;\n\t"
        : [prev] "+d"(prev)
        : [h] "a"(h), [o] "a"(s_buf)
        : "R0", "R1", "R2", "P2", "I0", "I1", "LC0", "LT0", "LB0", "memory");
#else
    if (ng0 + ng1 + cg0 + cg1 > 16) {
        int32_t ng = ng0, dng = (ng1 - ng0) >> 5;   /* Q11 */
        int32_t f = svf_f(k->n_hz << 1);
        int32_t lo = t->n1.low, bd = t->n1.band;
        fract32 *p = h, *q = wv;
        for (int j = 0; j < 32; j++) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            int32_t w = (int32_t)x >> 17;   /* half scale, Q15 */
            *q++ = (int32_t)(x << 16) >> 17;
            lo += M16(f, bd);
            int32_t hi = w - lo - bd - M16(14713, bd);   /* 1 / Q = 1.449 */
            bd += M16(f, hi);
            int32_t y;
            TANHV(M16((*p + (mul16(bd, ng) << 3)) >> 16, oq), y);
            *p++ = y;
            ng += dng;
        }
        t->n1.low = lo;
        t->n1.band = bd;
        if (cg0 + cg1 > 8) {
            int32_t cg = cg0, dcg = (cg1 - cg0) >> 5;
            int32_t fc = 2 * k->c_a - ((k->c_a * k->c_a) >> 15), chp = t->c1.low;   /* the click's pole at half rate */
            const fract32 *r = wv;
            p = h;
            for (int j = 0; j < 32; j++) {
                int32_t y = *p, wc = *r++;
                chp += M16(wc - chp, fc);
                *p++ = y + M16(wc - chp, M16(cg, 32767 - M16(y, y)));
                cg += dcg;
            }
            t->c1.low = chp;
        }
    } else {
        fract32 *p = h;
        for (int j = 0; j < 32; j++) {
            int32_t y;
            TANHV(M16(*p >> 16, oq), y);
            *p++ = y;
        }
    }

    /* to 44.1 kHz */
    int32_t prev = t->zlast;
    fract32 *o = s_buf;
    const fract32 *p = h;
    for (int j = 0; j < 32; j++) {
        int32_t y = *p++;
        o[0] = (prev + y) << 14;
        o[1] = y << 15;
        o += 2;
        prev = y;
    }
#endif
    t->zlast = prev;
    s->seed = x;
    for (int i = 0; i < TE_COUNT; i++) e[i] = n[i];
    t->blocks++;
    return 1;
}

/* 2^(-n rate / 2^20) in Q15 (<= 32767): e^(-n / tau) for rate = 2^20 / (tau ln 2), tau and n in samples. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static int32_t ex15(uint32_t n, uint32_t rate)
{
    uint32_t x = (n * rate) >> 4;
    if (x >= (15u << 16)) return 0;
    int32_t v = (int32_t)(exp2q(-(int32_t)x) >> 1);
    return v > 32767 ? 32767 : v;
}

/* e^(-x^p) from a 33-point table (x = 0 .. 4 in eighths), x in Q8. */
__attribute__((noinline)) static int32_t stretched(const int16_t *tab, int32_t q8)
{
    if (q8 <= 0) return 32767;
    int32_t i = q8 >> 5;
    if (i >= 32) return tab[32];
    return tab[i] + (((tab[i + 1] - tab[i]) * (q8 & 31)) >> 5);
}

/* ---- bass drum ---- */

#define BD_SPIKE 95        /* the reversed kicks: the thud's spike (its steepest sample, 94) lands on a step */
#define BD_RHOLD 934       /* their amplitude's hold: the 909's at noon */

/* e^(-t / 2^(l / 256)), Q31, for t samples (< 2^24) and l >= 257. Per block. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static fract32 ekl(uint32_t t, int32_t l) { return decay_u(mulsat(t << 8, exp2q((4096 - l) << 8))); }

/* The sweep e^(-(n - 121) / tau) at sample n, for tau = 2^(lsw / 256), Q30: a series near the body's start, else
 * ekl. Per block. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static fract32 bd_sw(int32_t n, int32_t lsw)
{
    if (n >= BD_BODY + 64) return ekl((uint32_t)(n - BD_BODY), lsw) >> 1;
    fract32 r = (BD_BODY - n) * (fract32)exp2q((15 * 256 - lsw) << 8);   /* (121 - n) / tau, Q31 */
    return (1 << 30) + (r >> 1) + (mulq(r, r) >> 2);
}

/* A reversed kick's oscillator phase at sample n >= 99 (its quarter-rate value there): pi at 99, where the forward
 * kick's starts, then the integral of its increment ie + (ic - ie) sweep in closed form, ie (n - 99) + (ic - ie)
 * tau (sweep(99) - sweep(n)), with kc = (ic - ie) tau / 2^12 and ds the sweeps' difference (Q30), both a sample
 * later (sweep(100) - sweep(n + 1): the sweep at n0 serves the block's start). Per block. */
static inline uint32_t bd_phase(int32_t n, uint32_t ie, int32_t kc, fract32 ds)
{
    return 0x80000000u + ie * (uint32_t)(n - 99) + ((uint32_t)mulq(kc, ds) << 13);
}

/* The body's oscillator at a phase: the fundamental, its 2nd and 3rd harmonics (-27, -24 dB), Q15. */
static inline int32_t bd_osc(const fract32 *sn, uint32_t ph)
{
    return SIN15(sn, ph) + (imul(1398, SIN15(sn, (ph << 1) + 1142938519u)) >> 15) +
           (imul(2044, SIN15(sn, ph + (ph << 1) + 4291388157u)) >> 15);
}

/* roll: the loop mode's restart (a reversed kick keeps to the grid: rlag, how late it starts). The reversed kicks'
 * length: Decay's 1 .. 16 steps at the tempo, from the hit to the spike. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static void bd_start(State *s, const uint32_t *params, int roll)
{
    Kick *b = &s->u.bd;
    b->ph = 0x80000000u;
    b->sweep = 1 << 30;
    b->amp = OPZ_ONE;
    b->thump = OPZ_ONE;
    b->pa = b->pb = 32767;
    b->nz = OPZ_ONE;
    b->lp = 0;
    b->zq = 0;
    b->blocks = 0;
    b->len = 0;
    if (s->sound >= BDRP) {
        int32_t bpm = s_cb->sequencerGetValue(OPZ_SEQ_KEY(OPZ_SEQ_TEMPO, 0));
        if (bpm < 40 || bpm > 200) bpm = 120;
        uint32_t steps = 1u + ((uint32_t)dial(params[OPZ_P_DECAY]) >> 12);
        b->step = mulsat(steps * 661500u, div1((uint32_t)bpm) >> 4) >> 11;   /* steps x 15 s / bpm */
        if (!roll) s->rlag = 0;
        b->len = b->step + BD_SPIKE - (uint32_t)clampi(s->rlag, 0, 255);
#ifdef NIOH_FORCE_REVLEN
        b->len = NIOH_FORCE_REVLEN;   /* opz cycles --define NIOH_FORCE_REVLEN=samples: time a reversed kick's click */
#endif
        /* the swell's time constant: 36 dB from the hold to the start, (len - hold) / (36 ln(10) / 20); 4620 is
         * log2_q8(36 x 7545) */
        b->la = (int16_t)(log2_q8(b->len - BD_RHOLD) + 16 * 256 - 4620);
    }
}

/* A kick block's settings from the dials. */
typedef struct BdSet {
    uint32_t k16, hold, n0, n1;   /* the tuning (Q16), the amplitude's hold, the samples to render (n0 .. n1) */
    int32_t fe, fc, lsw, la, d2;  /* the sweep's ends (Hz Q4) and time constant, the amplitude's, the attack dial */
} BdSet;

/* The block's settings, and a reversed kick's states at n0 in closed form; 0: the kick is over. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static int bd_setup(State *s, const uint32_t *params, BdSet *o)
{
    Kick *b = &s->u.bd;
    int32_t d1 = dial(params[OPZ_P_P1]), d2 = dial(params[OPZ_P_P2]), dd = dial(params[OPZ_P_DECAY]);
    int rev = s->sound >= BDRP;
    uint32_t k16 = o->k16;
    int32_t fe = 841, fc = 4288, lsw, xl = 0;                              /* 52.58 and 268 Hz, Q4 */

    if (s->sound == BDP || s->sound == BDRP) {
        /* pitched: P1 the pitch (25 semitones, noon G#1); P2 the sweep: its depth (0: none, noon the 909's x 5.1, 255:
         * x 10) and time (the 909's at noon, then up to 3.5 x); the thud and noise as voiced; Decay past noon the
         * amplitude's time constant on from 94 ms to 300 ms */
        int32_t up = d2 - 32768;
        k16 = mulsat(k16, semis_q16((((d1 * 25) >> 16) - 12) << 8));
        fe = 831;
        fc = (int32_t)((831u * exp2q((up < 0 ? (d2 * 602) >> 15 : 602 + ((up * 248) >> 15)) << 8)) >> 16);
        lsw = up < 0 ? 2363 : 2363 + ((up * 480) >> 15);
        d2 = 32768;
        if (dd > 32768) xl = ((dd - 32768) * 428) >> 15;
        dd = dd < 32768 ? dd << 1 : 65535;
    } else {   /* tune: the sweep's time constant, geometric between five points */
        int32_t u = d1 >> 2, i = u >> 12;
        lsw = i >= 4 ? s_bd_tau[4] : s_bd_tau[i] + (((s_bd_tau[i + 1] - s_bd_tau[i]) * (u & 4095)) >> 12);
    }
    /* decay: amplitude 10 .. 94 ms, held 0.67 of it; reversed, held as at noon, the swell's from the hit */
    uint32_t hold = BD_RHOLD;
    int32_t la = b->la;
    if (!rev) {
        int32_t d = 655 + (int32_t)(((uint32_t)dd * 64881u) >> 16);   /* 0.01 + 0.99 v, Q16 */
        int32_t d2q = (int32_t)(((uint32_t)d * (uint32_t)d) >> 16);   /* its square */
        uint32_t ta = 441u + (((uint32_t)d2q * 3704u) >> 16);                  /* samples */
        hold = (ta * 44198u) >> 16;                                           /* 0.6744 */
        if (hold > 2797) hold = 2797;
        la = log2_q8(ta) + xl;
    }

    /* the samples this block renders: forward, the next 64; reversed, the 64 before the last block's (n0 .. n1), in
     * the forward order, every state there in closed form, the block reversed at the end */
    uint32_t n0 = (uint32_t)b->blocks * OPZ_BLOCK_FRAMES, n1 = n0 + OPZ_BLOCK_FRAMES;
    if (rev) {
        int32_t e = (int32_t)(b->len - s->pos);
        if (e <= 0) return 0;
        n1 = (uint32_t)e;
        n0 = n1 > OPZ_BLOCK_FRAMES ? n1 - OPZ_BLOCK_FRAMES : 0;
        b->amp = n0 < hold ? OPZ_ONE : ekl(n0 - hold, la);
        b->thump = n0 < BD_BODY ? OPZ_ONE : ekl(n0 - BD_BODY, 2167);
        if (n0 < BD_PULSE_END) {
            int up = n0 > BD_PULSE + 4;
            b->pa = up ? ekl(n0 - (BD_PULSE + 4), 1143) >> 16 : 32767;   /* tau 22 */
            b->pb = up ? ekl(n0 - (BD_PULSE + 4), 257) >> 16 : 32767;    /* tau 2 */
        }
        b->nz = n0 <= BD_NOISE ? OPZ_ONE : n0 < 700 ? ex15(n0 - BD_NOISE, 22920) << 16 : 0;
        b->sweep = bd_sw((int32_t)n0, lsw);
    } else if (n0 >= hold && b->amp < 0x10000) {
        return 0;
    }
    o->k16 = k16;
    o->hold = hold;
    o->n0 = n0;
    o->n1 = n1;
    o->fe = fe;
    o->fc = fc;
    o->lsw = lsw;
    o->la = la;
    o->d2 = d2;
    return 1;
}

/* A reversed kick's oscillator past its start: the phase it starts the block from (n0 - 1), from the closed form, and
 * the block's increment slope (di) fitted to end on the phase the last block started from (so the swell is seamless
 * and lands on pi). */
__attribute__((noinline)) __attribute__((optimize("Os"))) static uint32_t bd_rev_phase(Kick *b, const BdSet *o, uint32_t inc0, int32_t *di)
{
    uint32_t ie = hz4_inc(o->fe, o->k16), ph = b->ph;
    int32_t kc = (int32_t)mulsat((hz4_inc(o->fc, o->k16) - ie) >> 6, exp2q(o->lsw << 8) >> 6);
    fract32 s100 = bd_sw(100, o->lsw);
    uint32_t p0 = bd_phase((int32_t)o->n0 - 1, ie, kc, s100 - b->sweep);   /* b->sweep: sweep(n0), from bd_setup */
    if (!b->blocks) ph = bd_phase((int32_t)o->n1 - 1, ie, kc, s100 - bd_sw((int32_t)o->n1, o->lsw));
    int32_t r = (int32_t)(ph - p0 - (inc0 << 6) - 2016u * (uint32_t)*di);
    *di += mulq(clampi(r, -(1 << 26), 1 << 26), 1065220);   /* / 2016: up to 6 degrees a block */
    return p0;
}

__attribute__((noinline)) static int bd_block(State *s, const uint32_t *params, uint32_t k16)
{
    Kick *b = &s->u.bd;
    const fract32 *sn = s_cb->g_sine;
    BdSet o;
    o.k16 = k16;
    if (!bd_setup(s, params, &o)) return 0;
    int rev = s->sound >= BDRP;
    uint32_t n0 = o.n0, n1 = o.n1, hold = o.hold;
    int32_t fe = o.fe, fc = o.fc, lsw = o.lsw, la = o.la, d2 = o.d2;
    k16 = o.k16;

    /* the attack dial: the thud (noon: 0.7 as voiced, up to 1.4) and the 909's noise; an accent adds to both */
    int32_t acc = s->acc >> 16;
    int32_t gth = (d2 * 14336) >> 16;                                     /* 1.4 x dial, Q14 */
    gth += ((imul(gth, acc) >> 15) * 13107) >> 15;   /* + 0.4 x accent */
    int32_t gnz = ((d2 * 9830) >> 16) + (imul((d2 * 9830) >> 16, acc) >> 15);   /* 0.6 x dial, Q14 */

    /* the sweep at the block's ends: e^(-(n - 121) / tau) (forward, at the oscillator's first block, then by a factor
     * a block), the increments linear between (the sweep moves < 21 % a block: within 0.6 %) */
    if (n0 <= BD_OSC && n1 > BD_OSC) b->sweep = bd_sw((int32_t)n0, lsw);
    fract32 sw0 = b->sweep, sw1 = n1 > BD_OSC ? mulq(sw0, decay64(lsw)) : sw0;
    uint32_t inc0 = hz4_inc(fe + (((fc - fe) * (sw0 >> 14)) >> 16), k16);
    uint32_t inc1 = hz4_inc(fe + (((fc - fe) * (sw1 >> 14)) >> 16), k16);
    int32_t di = (int32_t)(inc1 - inc0) >> 6;

    /* s_tmp: the body's oscillator (from 103, at pi) at a quarter rate, interpolated (Q15; each quarter-rate value
     * is the 4th of its 4 samples). Reversed, past its start: its phase from the closed form, the block's increments
     * fitted to end on the phase the last block started from (so the swell is seamless and lands on pi) */
    fract32 *sm = s_tmp;
    {
        int ko = n0 + 3 >= BD_OSC ? 0 : (int)(BD_OSC - n0) / 4, k = 0;
        for (; k < ko && k < 16; k++) sm[4 * k] = sm[4 * k + 1] = sm[4 * k + 2] = sm[4 * k + 3] = 0;
        uint32_t ph = b->ph, p0 = 0x80000000u;
        int32_t prev = b->zq;
        if (rev) {
            prev = 0;
            if (!ko) {
                p0 = bd_rev_phase(b, &o, inc0, &di);
                prev = bd_osc(sn, p0);
            }
            ph = p0;
        }
        uint32_t i4 = (inc0 << 2) + (uint32_t)((16 * k + 6) * di), d4 = (uint32_t)di << 4;
        fract32 *o = sm + 4 * k;
        for (; k < 16; k++) {
            ph += i4;
            i4 += d4;
            int32_t v = bd_osc(sn, ph);
            int32_t dv = (v - prev) >> 2;
            o[0] = prev + dv;
            o[1] = prev + 2 * dv;
            o[2] = v - dv;
            o[3] = v;
            o += 4;
            prev = v;
        }
        b->ph = rev ? p0 : ph;
        b->zq = prev;
    }

    /* the lead-in ramp until the body (121), then the thump 0.06 (1 - e^(-t / 8 ms)) */
    int jb = n0 >= BD_BODY ? 0 : n1 <= BD_BODY ? 64 : BD_BODY - (int)n0;
    for (int j = 0; j < jb; j++) sm[j] -= (int32_t)(((n0 + (uint32_t)j) * 309u) >> 5);
    fract32 th1 = n1 > BD_BODY ? mulq(b->thump, decay64(2167)) : b->thump;
    int32_t t0 = (1966 * ((OPZ_ONE - b->thump) >> 16)) >> 15, t1 = (1966 * ((OPZ_ONE - th1) >> 16)) >> 15;
    if (t0 | t1) {
        RAMP(t0, t1);
        for (int j = jb; j < OPZ_BLOCK_FRAMES; j++) {
            sm[j] += t0_r >> 16;
            t0_r += t0_d;
        }
    }
    b->thump = th1;

    /* the onset pulse: a half sine, then -0.28 (e^(-t / 22) - e^(-t / 2)) (samples) */
    if (n0 < BD_PULSE_END && n1 > BD_PULSE) {
        static const int16_t half[4] = { 0, 979, 1376, 955 };
        int j = n0 >= BD_PULSE ? 0 : BD_PULSE - (int)n0, je = (int)(BD_PULSE + 4 - n0);
        for (; j < je && j < 64; j++) sm[j] += half[(int)n0 + j - BD_PULSE];
        int32_t ea = b->pa, eb = b->pb;
        for (; j < 64; j++) {
            sm[j] -= imul(9175, ea - eb) >> 15;
            ea = (imul(ea, 31315) + 16384) >> 15;
            eb = (imul(eb, 19897) + 16384) >> 15;
        }
        b->pa = ea;
        b->pb = eb;
    }

    /* the amplitude (held, then decaying) x 0.786 over the clamped sum; the thud (Attack) on top over its 144 samples,
     * clipped (a full Attack and accent reach 1.25) */
    fract32 amp1 = n1 > hold ? mulq(b->amp, decay64(la)) : b->amp;
    int32_t a0 = mul16(b->amp >> 16, 25751) >> 16, a1 = mul16(amp1 >> 16, 25751) >> 16;
    b->amp = amp1;
    {
        RAMP(a0, a1);
        int jt = n0 >= 144 ? 0 : n1 <= 144 ? 64 : 144 - (int)n0, j = 0;
        const int16_t *th = s_bd_thud + (n0 < 144 ? n0 : 0);
        for (; j < jt; j++) {
            s_buf[j] = clampi((imul(clampi(sm[j], -32767, 32767), a0_r >> 16) >> 16) + (imul(*th++, gth) >> 14), -32767, 32767) << 16;
            a0_r += a0_d;
        }
        for (; j < OPZ_BLOCK_FRAMES; j++) {
            s_buf[j] = imul(clampi(sm[j], -32767, 32767), a0_r >> 16);   /* whole: the compressor's raise keeps its low bits */
            a0_r += a0_d;
        }
    }

    /* the 909's noise (from 95): ~3 kHz low-passed, e^(-t / 1.5 ms) */
    if (n1 > BD_NOISE && b->nz > 0x10000 && gnz) {
        int jn = n0 >= BD_NOISE ? 0 : BD_NOISE - (int)n0;
        fract32 nzb = mulq(b->nz, ex15(n1 - (n0 > BD_NOISE ? n0 : BD_NOISE), 22920) << 16);   /* tau 66 samples */
        int32_t nz0 = imul(b->nz >> 16, gnz) >> 15, nz1 = imul(nzb >> 16, gnz) >> 15;
        RAMP(nz0, nz1);
        nz0_r += jn * nz0_d;
        uint32_t x = s->seed | 1u;
        int32_t lp = b->lp;
        for (int j = jn; j < OPZ_BLOCK_FRAMES; j++) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            lp += M16(((int32_t)x >> 17) - lp, 11410);   /* ~3 kHz; half scale */
            s_buf[j] = opz_add_q31(s_buf[j], (imul(lp, nz0_r >> 16) >> 14) << 16);
            nz0_r += nz0_d;
        }
        s->seed = x;
        b->lp = lp;
        b->nz = nzb;
    }
    b->sweep = sw1;
    b->blocks++;
    if (rev) {   /* the block played backwards; the last one ends on the hit's start */
        int m = (int)(n1 - n0) - 1;
        for (int j = 0, q = m; j < q; j++, q--) {
            fract32 t = s_buf[j];
            s_buf[j] = s_buf[q];
            s_buf[q] = t;
        }
        for (int j = m + 1; j < OPZ_BLOCK_FRAMES; j++) s_buf[j] = 0;
    }
    return 1;
}

/* ---- snare drum ---- */

/* x / 16 (rounding toward zero, as C's division) without a branch. */
static inline int32_t div16(int32_t x) { return (x + (int32_t)((uint32_t)(x >> 31) >> 28)) >> 4; }

/* The transients: 750 Hz + 1.45 kHz from 1.2 ms (sample 53), 5.1 kHz from 1.9 ms (84), each with its fitted
 * envelope; the snappy dial and the gate scale them. Rendered once, at initModule. */
#define SD_TR_START 53
#define SD_TR_END   210   /* the envelopes at -51 dB */
static int16_t s_sd_tr[SD_TR_END - SD_TR_START];

__attribute__((optimize("Os"))) static void sd_init(const fract32 *sn)
{
    int32_t ea = 32767, eab = 32767, e3 = 0;
    uint32_t p0 = 11089u << 16, p1 = 30236u << 16, p2 = 0;
    for (int n = SD_TR_START; n < SD_TR_END; n++) {
        if (n == 84) { e3 = 32767; p2 = 958u << 16; }
        int32_t s1 = ((imul(3931, SIN15(sn, p0)) + imul(4024, SIN15(sn, p1))) >> 15) - 2013;
        int32_t tr = imul(ea - eab, s1) >> 15;
        tr += imul(e3 - (imul(e3, e3) >> 15), imul(31391, SIN15(sn, p2)) >> 15) >> 15;
        s_sd_tr[n - SD_TR_START] = (int16_t)clampi(tr, -32767, 32767);
        ea = (imul(ea, 31553) + 16384) >> 15;
        eab = (imul(eab, 29574) + 16384) >> 15;
        e3 = (imul(e3, 29256) + 16384) >> 15;
        p0 += 73043250u;      /* 750 Hz */
        p1 += 141216950u;     /* 1450 Hz */
        p2 += 496694100u;     /* 5100 Hz */
    }
}

__attribute__((noinline)) static void sd_start(State *s)
{
    Snare *d = &s->u.sd;
    opz_clear(d, sizeof(Snare));
}

#define SD_GATE_HOLD 9391u   /* the gate (fitted at Decay noon): held 213 ms, then e^(-11.05 x) over 144 ms */
#define SD_GATE_END  15721u

__attribute__((noinline)) static int32_t sd_gate(uint32_t n) { return n <= SD_GATE_HOLD ? 32767 : n >= SD_GATE_END ? 0 : ex15(n - SD_GATE_HOLD, 2641); }

/* The snappy noise's envelope at n samples (n a multiple of 16), Q15. */
__attribute__((noinline)) static int32_t sd_noise_env(uint32_t n)
{
    if (n < 57 * 16) return s_sd_early[n >> 4];
    return (stretched(s_str16, (int32_t)((n * 60u) >> 10)) * 14044) >> 15;   /* 0.4286 x e^(-(t / 99 ms)^1.61) */
}

__attribute__((noinline)) static int sd_block(State *s, const uint32_t *params, uint32_t k16)
{
    Snare *d = &s->u.sd;
    const fract32 *sn = s_cb->g_sine;
    int32_t T = dial(params[OPZ_P_P1]), d2 = dial(params[OPZ_P_P2]), dd = dial(params[OPZ_P_DECAY]);
    uint32_t n0 = (uint32_t)d->blocks * OPZ_BLOCK_FRAMES, n1 = n0 + OPZ_BLOCK_FRAMES;
    if (n0 >= SD_GATE_END) return 0;
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) s_buf[j] = 0;
    int32_t gate1 = sd_gate(n1);

    /* the body at a quarter rate (11 kHz: every partial stays under ~1.1 kHz) into q[16], then interpolated into
     * s_buf (4 samples late): per partial, its amplitude and phase offset at the block's end from the fitted
     * polynomials (CORDIC), ramped from the last block's; its frequency m f1 + n f2 + (m + n) sweep, ramped too */
    fract32 *q = s_tmp;
    for (int k = 0; k < 16; k++) q[k] = 0;
    if (n1 > SD_BODY) {
        uint32_t t1 = n1 - SD_BODY;
        int32_t T2 = (int32_t)(((uint32_t)T * (uint32_t)T) >> 16);
        int32_t f1 = 2011 + ((2054 * T) >> 16) + ((15 * T2) >> 16), f2 = 2590 + ((2633 * T) >> 16) + ((24 * T2) >> 16);
        int32_t sw1 = ((4000 * ex15(t1, 5717)) >> 15) + ((112 * ex15(t1, 572)) >> 15);
        int16_t ep[6];   /* 6: word-aligned pairs */
        ep[4] = (int16_t)ex15(t1, 357);
        for (int k = 3; k >= 0; k--) ep[k] = (int16_t)(imul(ep[k + 1], ep[k + 1]) >> 15);
        int32_t late = stretched(s_str15, (int32_t)((t1 - 1764) * 198) >> 10);
        int32_t second = ((31883 * stretched(s_str15, (int32_t)((t1 - 1341) * 186) >> 10)) >> 15) + 885;
        int32_t stop_at = 8370 + ((1253 * T) >> 16) - ((595 * T2) >> 16);
        int32_t common = stretched(s_str15, (int32_t)((t1 - 6615) * 119) >> 10);   /* fade from 150 ms */
        if ((int32_t)t1 > stop_at) common = imul(common, ex15(t1 - (uint32_t)stop_at, 6861)) >> 15;
        int32_t kt = imul((31467 + ((3444 * T) >> 16) - ((1684 * T2) >> 16)) >> 1, 22616) >> 14;   /* the level trim x 1.38 / 2 */
        common = imul(imul(common, gate1) >> 15, kt) >> 15;
        int first = n0 < SD_BODY;
        int k0 = first ? (int)(SD_BODY - n0) >> 2 : 0;
        uint32_t b1 = hz4_inc(f1, k16), b2 = hz4_inc(f2, k16), bs = hz4_inc(sw1, k16);
        uint32_t a1 = first ? b1 : d->binc[0], a2 = first ? b2 : d->binc[1], as = first ? bs : d->binc[2];
        d->binc[0] = b1;
        d->binc[1] = b2;
        d->binc[2] = bs;
        /* m a1 + n a2 + (m + n) as as m (a1 + as) + n (a2 + as): the same bits mod 2^32, two multiplies fewer */
        uint32_t a1s = a1 + as, a2s = a2 + as, b1s = b1 + bs, b2s = b2 + bs;
        for (int p = 0; p < SD_PARTS; p++) {
            /* the partial is As sin(phase) + Ac cos(phase): its fitted sine and cosine amplitudes (Q28 -> Q15) x its
             * envelope (the late or second fade) x the common one */
            const SdPart *c = &s_sd_part[p];
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
            /* both sums in the accumulators, the exact products (no -1 x -1: ep >= 0; |sums| < 2^31) */
            register int32_t ps __asm__("R2"), pc __asm__("R3");
            __asm__ volatile(
                "I0 = %[sc];\n\t"
                "I1 = %[ep];\n\t"
                "MNOP || R0 = [I0++] || R1.L = W[I1++];\n\t"
                "A1 = R0.H * R1.L, A0 = R0.L * R1.L (IS) || R0 = [I0++] || R1.L = W[I1++];\n\t"
                "A1 += R0.H * R1.L, A0 += R0.L * R1.L (IS) || R0 = [I0++] || R1.L = W[I1++];\n\t"
                "A1 += R0.H * R1.L, A0 += R0.L * R1.L (IS) || R0 = [I0++] || R1.L = W[I1++];\n\t"
                "A1 += R0.H * R1.L, A0 += R0.L * R1.L (IS) || R0 = [I0++] || R1.L = W[I1++];\n\t"
                "A1 += R0.H * R1.L, A0 += R0.L * R1.L (IS);\n\t"
                "%[pc] = A1, %[ps] = A0;\n\t"
                : [ps] "=d"(ps), [pc] "=d"(pc)
                : [sc] "a"(c->sc), [ep] "a"(ep)
                : "R0", "R1", "I0", "I1", "A0", "A1", "memory");
#else
            int32_t ps = 0, pc = 0;
            for (int k = 0; k < 5; k++) {
                ps += imul(c->sc[k][0], ep[k]);
                pc += imul(c->sc[k][1], ep[k]);
            }
#endif
            int32_t g = imul(p < 2 ? 32767 : p == 5 ? second : late, common) >> 15;
            int32_t as1 = imul(ps >> 13, g) >> 15, ac1 = imul(pc >> 13, g) >> 15;
            uint32_t m = (uint32_t)c->m, nn = (uint32_t)c->n;
            uint32_t inc0 = m * a1s + nn * a2s, inc1 = m * b1s + nn * b2s;
            int32_t as0 = as1, ac0 = ac1;
            uint32_t ph = 0, i4 = inc1 << 2, di4 = 0;
            if (!first) {
                ph = d->ph[p];
                as0 = d->as[p];
                ac0 = d->ac[p];
                i4 = inc0 << 2;
                di4 = (uint32_t)((int32_t)(inc1 - inc0) >> 2);
            }
            /* the phase steps by the block's mean increment (its end phase within 8 / 2^32 of the ramp's); the amplitudes
             * ramp in 16 bits (on the Blackfin, asm: one 2 x 16 vector) */
            int32_t sa = as0, sd = div16(as1 - as0), ca = ac0, cd = div16(ac1 - ac0);
            uint32_t im = i4 + (uint32_t)(((int32_t)di4 * 15) >> 1);
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
            {
                uint32_t sc = ((uint32_t)ca << 16) | (uint16_t)sa, dsc = ((uint32_t)cd << 16) | (uint16_t)sd;
                fract32 *qp = q + k0;
                /* the sine read as its whole Q31 entry (the high half used) through a circular I1 over the table:
                 * the cosine a quarter of it on; the next phase's entry found while this one's is used. L1 is 0
                 * again before the block ends (engines.md: L0-L3 = 0 at every return and call) */
                __asm__ volatile(
                    "B1 = %[sn];\n\t"
                    "L1 = 32768 (Z);\n\t"
                    "M1 = 8192 (X);\n\t"
                    "%[ph] = %[ph] + %[im] (NS);\n\t"
                    "R3 = %[ph] >> 19;\n\t"
                    "P1 = R3;\n\t"
                    "P1 = %[sn] + (P1 << 2);\n\t"
                    "I1 = P1;\n\t"
                    "LSETUP (1f, 2f) LC0 = %[n];\n"
                    "1: %[ph] = %[ph] + %[im] (NS) || R1 = [I1 ++ M1] || NOP;\n\t"
                    "R3 = %[ph] >> 19 || R2 = [I1] || NOP;\n\t"
                    "P1 = R3;\n\t"
                    "A0 = R1.H * %[sc].L || R0 = [%[qp]] || NOP;\n\t"
                    "R2 = (A0 += R2.H * %[sc].H);\n\t"
                    "P1 = %[sn] + (P1 << 2);\n\t"
                    "R0 = R0 + R2 (NS);\n\t"
                    "%[sc] = %[sc] +|+ %[dsc] (S) || [%[qp]++] = R0 || NOP;\n"
                    "2: I1 = P1;\n\t"
                    "%[ph] = %[ph] - %[im] (NS);\n\t"
                    "L1 = 0 (X);\n\t"
                    : [ph] "+d"(ph), [sc] "+d"(sc), [qp] "+a"(qp)
                    : [im] "d"(im), [dsc] "d"(dsc), [sn] "a"(sn), [n] "a"(16 - k0)
                    : "R0", "R1", "R2", "R3", "P1", "I1", "B1", "L1", "M1", "A0", "LC0", "LT0", "LB0", "memory");
            }
#else
            {
                fract32 *qp = q + k0;
                for (int k = k0; k < 16; k++) {
                    ph += im;
                    *qp++ += mul16(SIN15(sn, ph), sa) + mul16(SIN15(sn, ph + 0x40000000u), ca);
                    sa = clampi(sa + sd, -32768, 32767);
                    ca = clampi(ca + cd, -32768, 32767);
                }
            }
#endif
            d->ph[p] = ph;
            d->as[p] = (int16_t)as1;
            d->ac[p] = (int16_t)ac1;
        }
    }
    {
        int32_t prev = d->zq;
        fract32 *o = s_buf;
        for (int k = 0; k < 16; k++) {
            int32_t v = q[k], dv = (v >> 2) - (prev >> 2);
            o[0] = prev + dv;
            o[1] = prev + 2 * dv;
            o[2] = v - dv;
            o[3] = v;
            o += 4;
            prev = v;
        }
        d->zq = prev;
    }

    /* the noise: Tone's low-pass (wide open at 10), then the snappy band (~7 kHz) and the body noise */
    int32_t acc = s->acc >> 16;
    int32_t snap = clampi(d2 + (imul(d2 >> 1, acc) >> 15), 0, 65535) >> 1;   /* Q15; an accent adds up to half */
    int32_t ta = 32767;
    if (dd < 64225) {
        uint32_t hz = (800u * exp2q(((dd >> 4) * 18842) >> 8)) >> 16;   /* 800 Hz x 2^(4.6 u) */
        ta = onepole(hz * 97391u) >> 16;
    }
    /* the noise gains every 16 samples over the first 20 ms (the snappy rise and its crack), at the block's end
     * after; each block starts where the last ended */
    int32_t gs[5], gb[5];
    gs[0] = d->blocks ? d->gs : 0;
    gb[0] = d->blocks ? d->gb : 0;
    for (int c = n0 < 57 * 16 ? 1 : 4; c < 5; c++) {
        uint32_t n = n0 + 16u * (uint32_t)c;
        int32_t g = imul(sd_gate(n), 22616) >> 15;
        gs[c] = imul(imul(sd_noise_env(n), snap) >> 15, g) >> 15;
        gb[c] = n > SD_BODY ? imul(imul(ex15(n - SD_BODY, 1372), 3932) >> 15, g) >> 15 : 0;   /* 0.12, e^(-t / 25 ms) */
    }
    if (n0 >= 57 * 16)
        for (int c = 1; c < 4; c++) {
            gs[c] = gs[0] + (((gs[4] - gs[0]) * c) >> 2);
            gb[c] = gb[0] + (((gb[4] - gb[0]) * c) >> 2);
        }
    d->gs = (int16_t)gs[4];
    d->gb = (int16_t)gb[4];
    /* pass A: the noise (+-8192: 1.0), its low-pass lp and the first biquad y (Q14 coefficients, states x 2^15) into
     * s_tmp as y << 16 | lp; pass B: the second biquad z, as z << 16 | lp; |y|, |z| < 11200 (the filters' L1 norms
     * < 1.4); pass C: the gains into s_buf. On the Blackfin, A and B in asm, each biquad's states in the
     * accumulators (the same bits: NIOH_NO_ASM) */
    uint32_t x = s->seed | 1u;
    int32_t lp = d->lp;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    {
        uint32_t tb = (5137u << 16) | (uint16_t)ta, k1 = ((uint32_t)(uint16_t)-9781 << 16) | 4656u;
        uint32_t k2 = ((uint32_t)(uint16_t)-10465 << 16) | 8745u;
        __asm__ volatile(
            "R2 = [%[st]];\n\t"
            "A0 = R2;\n\t"
            "R1 = [%[st] + 4];\n\t"
            "A1 = R1;\n\t"
            "I0 = %[q];\n\t"
            "P2 = 64 (X);\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R1 = %[x] << 13;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R1 = %[x] >> 17;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R1 = %[x] << 5;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R1 = %[x] >>> 18;\n\t"
            "R1.L = R1.L - %[lp].L (NS);\n\t"
            "R1.L = R1.L * %[tb].L (T);\n\t"
            "%[lp].L = %[lp].L + R1.L (NS);\n\t"
            "R2 = (A0 += %[lp].L * %[tb].H);\n\t"
            "R2 >>>= 15;\n\t"
            "R1 = PACK (R2.L, %[lp].L);\n\t"
            "A0 = A1 || [I0++] = R1 || NOP;\n\t"
            "A1 = %[lp].L * %[k1].L, A0 += %[lp].L * %[k1].H;\n"
            "2: A1 -= R2.L * %[k2].L, A0 -= R2.L * %[k2].H;\n\t"
            "R2 = A0;\n\t"
            "[%[st]] = R2;\n\t"
            "R1 = A1;\n\t"
            "[%[st] + 4] = R1;\n\t"
            : [x] "+d"(x), [lp] "+d"(lp)
            : [tb] "d"(tb), [k1] "d"(k1), [k2] "d"(k2), [q] "a"(s_tmp), [st] "a"(&d->u1)
            : "R1", "R2", "P2", "I0", "A0", "A1", "LC0", "LT0", "LB0", "memory");
        uint32_t kz = 16384u << 16, k3 = (7147u << 16) | 779u, k4 = ((uint32_t)(uint16_t)-28293 << 16) | 12215u;
        __asm__ volatile(
            "R2 = [%[st]];\n\t"
            "A0 = R2;\n\t"
            "R1 = [%[st] + 4];\n\t"
            "A1 = R1;\n\t"
            "I0 = %[q];\n\t"
            "I2 = %[q];\n\t"
            "P2 = 64 (X);\n\t"
            "R1 = [I2++];\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R2 = (A0 += R1.H * %[kz].H);\n\t"
            "R2 >>>= 15;\n\t"
            "R3 = PACK (R2.L, R1.L);\n\t"
            "A0 = A1 || [I0++] = R3 || NOP;\n\t"
            "A1 = R1.H * %[k3].L, A0 += R1.H * %[k3].H;\n"
            "2: A1 -= R2.L * %[k4].L, A0 -= R2.L * %[k4].H || R1 = [I2++] || NOP;\n\t"
            "R2 = A0;\n\t"
            "[%[st]] = R2;\n\t"
            "R1 = A1;\n\t"
            "[%[st] + 4] = R1;\n\t"
            :
            : [kz] "d"(kz), [k3] "d"(k3), [k4] "d"(k4), [q] "a"(s_tmp), [st] "a"(&d->v1)
            : "R1", "R2", "R3", "P2", "I0", "I2", "A0", "A1", "LC0", "LT0", "LB0", "memory");
    }
#else
    {
        int32_t u1 = d->u1, u2 = d->u2;
        fract32 *q = s_tmp;
        for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            lp += M16(((int32_t)x >> 18) - lp, ta);
            int32_t y = (mul16(5137, lp) + u1) >> 15;
            u1 = mul16(-9781, lp) - mul16(-10465, y) + u2;
            u2 = mul16(4656, lp) - mul16(8745, y);
            *q++ = (int32_t)((uint32_t)y << 16) | (lp & 0xffff);
        }
        d->u1 = u1;
        d->u2 = u2;
        int32_t v1 = d->v1, v2 = d->v2;
        q = s_tmp;
        for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
            int32_t y = *q >> 16, z = ((y << 15) + v1) >> 15;
            v1 = mul16(7147, y) - mul16(-28293, z) + v2;
            v2 = mul16(779, y) - mul16(12215, z);
            *q = (int32_t)((uint32_t)z << 16) | (*q & 0xffff);
            q++;
        }
        d->v1 = v1;
        d->v2 = v2;
    }
#endif
    s->seed = x;
    d->lp = (int16_t)lp;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    {
        /* pass C in asm: the two gains as one 2 x 16 vector (gb | gs, wrapping as the C's mul16 truncates them), per
         * 16 samples */
        uint32_t gg[8];
        for (int c = 0; c < 4; c++) {
            gg[2 * c] = ((uint32_t)gb[c] << 16) | (uint16_t)gs[c];
            gg[2 * c + 1] = ((uint32_t)((gb[c + 1] - gb[c]) >> 4) << 16) | (uint16_t)((gs[c + 1] - gs[c]) >> 4);
        }
        const uint32_t *gp = gg;
        __asm__ volatile(
            "I0 = %[q];\n\t"
            "I1 = %[o];\n\t"
            "P2 = 16 (X);\n\t"
            "R0 = [I0++];\n\t"
            "LSETUP (3f, 4f) LC1 = %[nc];\n"
            "3: R3 = [%[gp]++];\n\t"
            "R4 = [%[gp]++];\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: A0 = R0.H * R3.L || R1 = [I1] || NOP;\n\t"
            "R2 = (A0 += R0.L * R3.H);\n\t"
            "R2 = R2 << 2 || R0 = [I0++] || NOP;\n\t"
            "R1 = R1 + R2 (S);\n"
            "2: R3 = R3 +|+ R4 || [I1++] = R1 || NOP;\n"
            "4: NOP;\n\t"
            : [gp] "+a"(gp)
            : [q] "a"(s_tmp), [o] "a"(s_buf), [nc] "a"(4)
            : "R0", "R1", "R2", "R3", "R4", "P2", "I0", "I1", "A0", "LC0", "LT0", "LB0", "LC1", "LT1", "LB1", "memory");
    }
#else
    {
        const fract32 *q = s_tmp;
        fract32 *o = s_buf;
        for (int c = 0; c < 4; c++) {
            int32_t g1 = gs[c], dg1 = (gs[c + 1] - gs[c]) >> 4, g2 = gb[c], dg2 = (gb[c + 1] - gb[c]) >> 4;
            for (int j = 0; j < 16; j++) {
                int32_t t = *q++;
                *o = opz_add_q31(*o, (mul16(t >> 16, g1) + mul16((int16_t)t, g2)) << 2);
                o++;
                g1 += dg1;
                g2 += dg2;
            }
        }
    }
#endif

    /* the transients, the snappy noise's attack (rendered once: sd_init) */
    if (n0 < SD_TR_END && n1 > SD_TR_START) {
        int32_t gt = imul(imul(snap, sd_gate(n0)) >> 15, 22616) >> 15;
        int j = n0 >= SD_TR_START ? 0 : SD_TR_START - (int)n0, je = n1 > SD_TR_END ? SD_TR_END - (int)n0 : 64;
        const int16_t *tr = s_sd_tr + ((int)n0 + j - SD_TR_START);
        for (; j < je; j++) s_buf[j] = opz_add_q31(s_buf[j], imul(*tr++, gt) << 1);
    }
    d->blocks++;
    return 1;
}

/* ---- rim shot ---- */

__attribute__((noinline)) static void rs_start(State *s)
{
    Rim *r = &s->u.rs;
    opz_clear(r, sizeof *r);
    r->ce = OPZ_ONE;
    r->be = OPZ_ONE;
}

/* The rim's coefficients for the tune and decay dials (16-bit maths, the host's sine table); at the first, each
 * mode's first two values. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static void rs_coefs(Rim *r, int32_t d1, int32_t dd, uint32_t k16)
{
    /* decay: noon as fitted (d = 1), down to d = 0 (+400 /s on every mode: the 909's ring at its decay's ends), up to
     * d = 1.3 (-60 /s) */
    int32_t d = dd < 32768 ? dd << 1 : 65536 + (((dd - 32768) * 39322) >> 15);   /* Q16 */
    int32_t extra = ((65536 - d) * (d < 65536 ? 19482 : 9741)) >> 7;   /* (1 - d) x 400 / 44100, Q31 */
    uint32_t rq16 = mulsat(exp2q(((d1 >> 1) - 16384) << 2), k16);   /* 2^(2u - 1), Q16 */
    uint32_t irq = div1(rq16 > 0x4000u ? rq16 : 0x4000u) << 1;           /* 1 / r, Q16 */
    const fract32 *tab = s_cb->g_sine;
    int first = r->key == 0;
    for (int i = 0; i < RS_MODES; i++) {
        const RsMode *m = &s_rs_mode[i];
        int32_t x = ((int32_t)m->itau + extra) >> 16;   /* the damping a sample, Q15 */
        if (x < 1) x = 1;
        uint32_t inc = mulsat((uint32_t)m->hz4 * 6087u, rq16);   /* 2^32 / 44100 / 16 */
        if (i != RS_HI) {   /* four samples a step (<= 2 kHz: under a quarter turn) */
            x <<= 2;
            if (inc > 0x10000000u) inc = 0x10000000u;   /* clamped before the shift (it wrapped to ~50 Hz past 11 kHz) */
            inc <<= 2;
        }
        if (inc > 0x40000000u) inc = 0x40000000u;
        int32_t rho = 32767 - x + ((x * x) >> 16);   /* e^(-x), Q15 */
        int32_t c = M16(rho, SIN15(tab, inc + 0x40000000u)), sn = M16(rho, SIN15(tab, inc));
        if (first) {   /* y0 = A cos phi, y1 = A rho cos(theta + phi), at e = 3 (half the quarter scale) */
            r->u[i] = (int16_t)(m->re >> 1);
            r->v[i] = (int16_t)((c * m->re - sn * m->im) >> 16);
            r->e[i] = 3;
        } else {   /* a dial moved: the next value from the new step, the same amplitude and phase now (no step) */
            int32_t u = r->u[i], qd = (((imul(r->c[i], u) >> 15) - r->v[i]) * r->ri[i]) >> 12;
            r->v[i] = (int16_t)clampi((c * u - sn * qd) >> 15, -32767, 32767);
        }
        r->c[i] = (int16_t)c;
        r->a2[i] = (int16_t)M16(rho, rho);
        r->ri[i] = (int32_t)mulsat(m->ith, irq);   /* 1 / theta for 1 / (rho sin theta): <= 20 % under, Q12 */
    }
    /* the bump's factor a block: e^(-64 x) */
    int32_t xb = (int32_t)RS_BTAU + extra;
    r->bf = (fract32)(exp2q(-(int32_t)mulsat((uint32_t)(xb > 0x10000 ? xb : 0x10000) >> 9, 94548u)) << 15);
    /* the level trim: 1 / (1 + 1.25 (r - 1)^2) above r = 1, 0.28 + 0.72 r below; then -2 dB */
    int32_t rr = (int32_t)(rq16 > 0x20000u ? 0x20000u : rq16), t;
    if (rr >= 65536) {
        int32_t e = rr - 65536, e2 = (int32_t)(((uint32_t)e * (uint32_t)e) >> 16);
        t = (int32_t)div1((uint32_t)(65536 + e2 + (e2 >> 2)));   /* Q15 */
    } else {
        t = 9175 + ((rr * 23593) >> 16);
    }
    r->trim = (int16_t)((clampi(t, 0, 32767) * 26029) >> 15);
    r->fade0 = (uint16_t)(1544 + ((d * 1985) >> 16));
    r->fade1 = (uint16_t)(2426 + ((d * 3308) >> 16));
    r->key = (uint32_t)(d1 ^ (dd << 16)) | 1u;
}

/* n steps of resonator i, each adding its value at quarter scale ((u << 17) >> sh) into p, then u, v = v,
 * 2 c v - a2 u (rounded). On the Blackfin, asm: the state as one 2 x 16 vector (v, u), both products in one dual
 * multiply (the same bits: NIOH_NO_ASM). */
__attribute__((noinline)) static void rs_run(Rim *r, int i, fract32 *p, int32_t n)
{
    int32_t sh = r->e[i] - 3;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    uint32_t uv = ((uint32_t)(uint16_t)r->v[i] << 16) | (uint16_t)r->u[i];
    uint32_t ca = ((uint32_t)(uint16_t)r->c[i] << 16) | (uint16_t)r->a2[i];
    int32_t left = 1 - sh;
    __asm__ volatile(
        "I0 = %[p];\n\t"
        "I1 = %[p];\n\t"
        "P2 = %[n];\n\t"
        "R3 = 0;\n\t"
        "LSETUP (1f, 2f) LC0 = P2;\n"
        "1: R0.H = %[uv].H * %[ca].H, R0.L = %[uv].L * %[ca].L || R1 = [I0++] || NOP;\n\t"
        "R2 = PACK (%[uv].L, R3.L);\n\t"
        "R2 = ASHIFT R2 BY %[left].L;\n\t"
        "R1 = R1 + R2;\n\t"
        "R2.L = R0.H + R0.H (S) || [I1++] = R1 || NOP;\n\t"
        "R2.L = R2.L - R0.L (S);\n"
        "2: %[uv] = PACK (R2.L, %[uv].H);\n\t"
        : [uv] "+d"(uv)
        : [p] "a"(p), [n] "d"(n), [ca] "d"(ca), [left] "d"(left)
        : "R0", "R1", "R2", "R3", "P2", "I0", "I1", "LC0", "LT0", "LB0", "memory");
    r->u[i] = (int16_t)uv;
    r->v[i] = (int16_t)(uv >> 16);
#else
    int32_t u = r->u[i], v = r->v[i], c = r->c[i], a2 = r->a2[i];
    for (int k = 0; k < n; k++) {
        *p++ += (u << 17) >> sh;
        int32_t y = S16(SHL16(MR16(c, v), 1), MR16(a2, u));
        u = v;
        v = y;
    }
    r->u[i] = (int16_t)u;
    r->v[i] = (int16_t)v;
#endif
}

/* A resonator renormalised: its state scaled up by powers of two while its amplitude (u and its quadrature
 * (c u - v) / s, both under 4096) stays under a quarter of full scale (the recursion's 2 c v must not saturate); the
 * exponent counts them. Returns 0 once under -96 dB. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static int rs_norm(Rim *r, int i)
{
    int32_t u = r->u[i], v = r->v[i], e = r->e[i];
    int32_t q = (((imul(r->c[i], u) >> 15) - v) * r->ri[i]) >> 12;
    int32_t m = (u < 0 ? -u : u) | (q < 0 ? -q : q);
    while (m < 4096 && e < 26) {
        u <<= 1;
        v <<= 1;
        m <<= 1;
        e++;
    }
    r->u[i] = (int16_t)u;
    r->v[i] = (int16_t)v;
    r->e[i] = (uint8_t)e;
    return e < 26 || m >= 64;
}

/* The rim into s_buf. */
__attribute__((noinline)) static int rs_block(State *s, const uint32_t *params, uint32_t k16)
{
    Rim *r = &s->u.rs;
    int32_t d1 = dial(params[OPZ_P_P1]), dd = dial(params[OPZ_P_DECAY]);
    uint32_t key = (uint32_t)(d1 ^ (dd << 16)) | 1u;
    /* new coefficients when a dial moves, every 4th block at most */
    if (r->key == 0 || (r->key != key && !((s->pos >> 6) & 3u))) rs_coefs(r, d1, dd, k16);
    uint32_t n0 = s->pos, n1 = n0 + OPZ_BLOCK_FRAMES;
    if (n0 >= r->fade1) return 0;

    /* the fade-out: linear across its window, as gains at the block's ends */
    int32_t g0 = r->trim, g1 = r->trim, w = r->fade1 - r->fade0;
    if (n1 > r->fade0) {
        uint32_t inv = div1((uint32_t)w);   /* 2^31 / w */
        g0 = n0 <= r->fade0 ? r->trim : imul(r->trim, (int32_t)(((r->fade1 - n0) * inv) >> 16)) >> 15;
        g1 = imul(r->trim, (int32_t)(((n1 >= r->fade1 ? 0 : r->fade1 - n1) * inv) >> 16)) >> 15;
    }

    /* the bump, ramped across the block's 16 quarter-rate steps, into q (s_tmp's last quarter) */
    fract32 *q = s_tmp + 48;
    {
        int32_t t0 = (int32_t)((n0 * 4755u) >> 11), t1 = (int32_t)((n1 * 4755u) >> 11);   /* t / 10 ms = n / 441, Q10 */
        fract32 b0 = mulq(r->be, (RS_B0 + ((RS_B1 * t0) >> 10)) << 16);
        r->be = mulq(r->be, r->bf);
        fract32 b1 = mulq(r->be, (RS_B0 + ((RS_B1 * t1) >> 10)) << 16), db = (b1 - b0) >> 4;
        for (int k = 0; k < 16; k++, b0 += db) q[k] = b0;
    }
    /* the resonators under 1 kHz, at a quarter rate (u at quarter scale: (u << 17) >> (e - 3)), interpolated into
     * s_tmp (4 samples late, each value written after its slot is read) */
    for (int i = 0; i < RS_HI; i++)
        if (r->e[i] && rs_norm(r, i)) rs_run(r, i, q, 16);
    {
        int32_t prev = r->zq;
        fract32 *o = s_tmp;
        for (int k = 0; k < 16; k++) {
            int32_t v = q[k], dv = (v >> 2) - (prev >> 2);
            o[0] = prev + dv;
            o[1] = prev + 2 * dv;
            o[2] = v - dv;
            o[3] = v;
            o += 4;
            prev = v;
        }
        r->zq = prev;
    }
    /* the crack at full rate */
    if (r->e[RS_HI] && rs_norm(r, RS_HI)) rs_run(r, RS_HI, s_tmp, OPZ_BLOCK_FRAMES);

    /* the click (noise at quarter scale: 700 Hz high-pass, two 800 Hz low-passes, 3 ms; |input| < 31212 for the
     * high-pass' L1 norm of 1.81) */
    fract32 ce = r->ce;
    int32_t tone = dial(params[OPZ_P_P2]) >> 1;   /* P2: the click (the bright attack) x 0 .. 1 (noon) .. 2, Q14 */
    int32_t cg = imul(ce >> 16, tone) >> 15, cg1 = imul(mulq(ce, 1302148454) >> 16, tone) >> 15;   /* Q14; e^(-64 / 3 ms) */
    r->ce = mulq(ce, 1302148454);
    if (cg + cg1 > 8) {
        RAMP(cg, cg1);
        uint32_t x = s->seed | 1u;
        int32_t hx = r->hx, hy = r->hy, l1 = r->l1, l2 = r->l2;
        fract32 *p = s_tmp;
        for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            int32_t v = (int32_t)x >> 18;
            hy = M16(hy + v - hx, 29656);   /* 0.905 */
            hx = v;
            l1 += M16(hy - l1, 3526);       /* 0.1076 */
            l2 += M16(l1 - l2, 3526);
            *p = opz_add_q31(*p, opz_shl_q31(mul16(imul(l2, cg_r >> 16) >> 14, RS_CLICK), 4));   /* saturating */
            p++;
            cg_r += cg_d;
        }
        s->seed = x;
        r->hx = hx; r->hy = hy; r->l1 = l1; r->l2 = l2;
    }

    /* the trims, quarter scale to half. The sum takes one more bit before its 16-bit product (it stays under 0.33 of
     * full scale): its tail keeps 6 dB more resolution */
    RAMP(g0, g1);
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
        s_buf[j] = mul16(opz_shl_q31(s_tmp[j], 1) >> 16, g0_r >> 16);
        g0_r += g0_d;
    }
    return 1;
}

/* ---- hand clap ---- */

__attribute__((noinline)) __attribute__((optimize("Os"))) static void cp_start(State *s)
{
    Clap *c = &s->u.cp;
    c->b.low = c->b.band = c->r.low = c->r.band = 0;
    c->rlp = 0;
    c->gb = c->gr = -1;
    c->zr = 0;
    c->key = 0;
}

#define CP_END (28512 << 8)   /* model time (Q8 samples): the room's end */

/* Model time (Q8 samples) at sample n: Spread stretches the bursts' region (16.5 .. last) by 2 spread, the rest
 * follows from the last burst on. */
__attribute__((noinline)) static int32_t cp_model(uint32_t n, int32_t last, int32_t slope)
{
    int32_t nq = (int32_t)(n > 0x7fffffu ? 0x7fffffu : n) << 8;
    if (nq < 4224) return nq;
    if (nq < last) return 4224 + (((nq - 4224) * slope) >> 8);
    return nq + 364672 - last;   /* 1424.5 */
}


/* The body's and room's levels (Q15, before their filters' normalisation) at model time m. For size, as cp_gates
 * (three calls a block). */
__attribute__((noinline)) __attribute__((optimize("Os", "no-tree-loop-distribute-patterns"))) static void cp_levels(int32_t m, int32_t *body, int32_t *room)
{
    if (m > 0xffffff) m = 0xffffff;   /* 1.5 s: everything is silent by then */
    int32_t p = m >> 5, i = p >> 8, v;
    v = i >= 69 ? (s_cp_body[69] << 8) + (((m - 565248) * 91) >> 12) : (s_cp_body[i] << 8) + (s_cp_body[i + 1] - s_cp_body[i]) * (p & 255);
    *body = db2_q15(v);
    p = m >> 6;
    i = p >> 8;
    v = i >= 69 ? (s_cp_room[69] << 8) + ((m - 1130496) >> 8) : (s_cp_room[i] << 8) + (s_cp_room[i + 1] - s_cp_room[i]) * (p & 255);
    *room = db2_q15(v);
}

/* The contour (x 64 x 101: x 3.16 / 2, Q12) every 8 samples from n0, 9 points. */
__attribute__((noinline)) __attribute__((optimize("Os", "no-tree-loop-distribute-patterns"))) static void cp_gates(uint32_t n0, int32_t last, int32_t slope, int32_t *xg)
{
    /* past the contour's table from n0 (model time never goes back): 64 at all nine points */
    if (cp_model(n0, last, slope) >= 1408 + (102000 << 2)) {
        for (int k = 0; k < 9; k++) xg[k] = 64 * 101;
        return;
    }
    for (int k = 0; k < 9; k++) {
        uint32_t n = n0 + 8u * (uint32_t)k;
        int32_t nq = (int32_t)(n > 0x7fffffu ? 0x7fffffu : n) << 8, g = 64;
        int32_t m = nq < 4224 ? nq : nq < last ? 4224 + (((nq - 4224) * slope) >> 8) : nq + 364672 - last;   /* cp_model */
        if (m < 1408) {
            g = 18;
        } else if (m < 1408 + (102000 << 2)) {
            int32_t p = (((m - 1408) >> 2) * 5958) >> 14, i = p >> 8;   /* / 11, Q8 */
            if (i < 145) g = ((s_cp_gate[i] << 8) + (s_cp_gate[i + 1] - s_cp_gate[i]) * (p & 255)) >> 8;
        }
        xg[k] = g * 101;
    }
}

__attribute__((noinline)) __attribute__((optimize("Os", "no-tree-loop-distribute-patterns"))) static int cp_block(State *s, const uint32_t *params, uint32_t k16)
{
    Clap *c = &s->u.cp;
    int32_t d1 = dial(params[OPZ_P_P1]), d2 = dial(params[OPZ_P_P2]), dd = dial(params[OPZ_P_DECAY]);
    int32_t last = 4224 + 11 * d2, slope = d2 > 0 ? (int32_t)(div1((uint32_t)d2) >> 8) : 0;
    uint32_t n0 = s->pos;
    if (cp_model(n0, last, slope) >= CP_END) return 0;

    /* tune: both filters x 2^(2u - 1) (the room's at half rate); decay: the room x 0 .. 1 (noon) .. 3 */
    uint32_t key = ((uint32_t)d1 << 16) ^ k16;
    if (key != c->key && (c->key == 0 || ((s->pos >> 6) & 3u) == 2u)) {   /* every 4th block at most, off the rim's */
        uint32_t r16 = mulsat(exp2q(((d1 >> 1) - 16384) << 2), k16);
        c->fb = (int16_t)svf_f(mulsat(1400, r16));
        c->fr = (int16_t)svf_f(mulsat(1828, r16));
        c->la = (int16_t)(onepole(mulsat(4220u * 97391u, r16)) >> 16);
        c->key = key;
    }
    int32_t fb = c->fb, fr = c->fr, la = c->la;
    int32_t rg = dd < 32768 ? dd >> 2 : 8192 + ((dd - 32768) >> 1);   /* Q13: 0 .. 1 (noon) .. 3 */

    /* the levels every 32 samples x the filters' normalisation (body 7.01, room 8.29 x the decay dial), the contour
     * every 8; each block starts where the last ended */
    int32_t lb[3], lr[3], xg[9];
    if (c->gb < 0) {
        cp_levels(cp_model(n0, last, slope), &lb[0], &lr[0]);
    } else {
        lb[0] = c->gb;
        lr[0] = c->gr;
    }
    cp_levels(cp_model(n0 + 32, last, slope), &lb[1], &lr[1]);
    cp_levels(cp_model(n0 + 64, last, slope), &lb[2], &lr[2]);
    cp_gates(n0, last, slope, xg);
    c->gb = (int16_t)lb[2];
    c->gr = (int16_t)lr[2];
    for (int k = 0; k < 3; k++) {
        lb[k] = (lb[k] * 7178) >> 10;                 /* Q15 */
        lr[k] = (((((lr[k] * 8489) >> 10) * rg) >> 14) * 23170) >> 15;   /* Q14; / sqrt 2: noise at half rate */
    }

    /* the noise (+-4096: the original's 0.5 / 4) through both filters, at 16 bits: s_tmp = the body's output (1.04
     * band + 0.121 high), s_buf = the room's (-0.065 low + 1.3 band - 0.085 high, low-passed at 2.1 kHz), both
     * x 1/8; three passes (the noise, each filter) */
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    /* On the Blackfin, asm (the same bits: NIOH_NO_ASM), the filters' states in 16 bits where only their low halves
     * reach the output (the C's M16 truncates them): the noise and the body in one loop, then the room. */
    {
        uint32_t x = s->seed | 1u, y = (uint32_t)c->b.band << 16, bl = (uint32_t)c->b.low;
        uint32_t fk = (19497u << 16) | (uint16_t)fb, k2 = (17039u << 16) | 1982u;
        __asm__ volatile(
            "I0 = %[nz];\n\t"
            "I1 = %[bo];\n\t"
            "P2 = 64 (X);\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R1 = %[x] << 13;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R1 = %[x] >> 17;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R1 = %[x] << 5;\n\t"
            "%[x] = %[x] ^ R1;\n\t"
            "R2 = %[x] >>> 19;\n\t"
            "R1.L = %[fk].L * %[y].H (T) || [I0++] = R2 || NOP;\n\t"
            "%[bl].L = %[bl].L + R1.L (NS);\n\t"
            "R1.L = %[fk].H * %[y].H (T);\n\t"
            "%[y].L = R2.L - %[bl].L (NS);\n\t"
            "%[y].L = %[y].L - R1.L (NS);\n\t"
            "R1.L = %[fk].L * %[y].L (T);\n\t"
            "%[y].H = %[y].H + R1.L (NS);\n\t"
            "R3.H = %[y].H * %[k2].H, R3.L = %[y].L * %[k2].L (T);\n\t"
            "R3.L = R3.L + R3.H (NS);\n"
            "2: [I1++] = R3;\n\t"
            : [x] "+d"(x), [y] "+d"(y), [bl] "+d"(bl)
            : [fk] "d"(fk), [k2] "d"(k2), [nz] "a"(s_buf), [bo] "a"(s_tmp)
            : "R1", "R2", "R3", "P2", "I0", "I1", "LC0", "LT0", "LB0", "memory");
        s->seed = x;
        c->b.low = (int16_t)bl;
        c->b.band = (int16_t)(y >> 16);
    }
    {
        int32_t rlp = c->rlp, prev = c->zr;
        uint32_t sv = ((uint32_t)c->r.low << 16) | (uint16_t)c->r.band;
        uint32_t fk = (15253u << 16) | (uint16_t)fr, kc = ((uint32_t)(uint16_t)-1065 << 16) | 21316u;
        uint32_t kl = ((uint32_t)(uint16_t)-1393 << 16) | (uint16_t)la;
        fract32 *po = s_buf;
        __asm__ volatile(
            "I0 = %[po];\n\t"
            "M0 = 8 (X);\n\t"
            "P1 = 8 (X);\n\t"
            "P2 = 32 (X);\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R1.L = %[fk].L * %[sv].L (T) || R2 = [I0 ++ M0] || NOP;\n\t"
            "%[sv].H = %[sv].H + R1.L (NS);\n\t"
            "R1.L = %[fk].H * %[sv].L (T);\n\t"
            "R2.L = R2.L - %[sv].H (NS);\n\t"
            "R2.L = R2.L - R1.L (NS);\n\t"
            "R1.L = %[fk].L * R2.L (T);\n\t"
            "%[sv].L = %[sv].L + R1.L (NS);\n\t"
            "R1.H = %[sv].H * %[kc].H, R1.L = %[sv].L * %[kc].L (T);\n\t"
            "R1.L = R1.L + R1.H (NS);\n\t"
            "R1.H = R2.L * %[kl].H (T);\n\t"
            "R1.L = R1.L + R1.H (NS);\n\t"
            "R1.L = R1.L - %[rlp].L (NS);\n\t"
            "R1.L = R1.L * %[kl].L (T);\n\t"
            "R1 = R1.L (X);\n\t"
            "%[rlp] = %[rlp] + R1 (NS);\n\t"
            "R2 = %[prev] + %[rlp] (NS) || [%[po] + 4] = %[rlp] || NOP;\n\t"
            "R2 = R2 >>> 1;\n"
            "2: %[prev] = PACK (%[rlp].H, %[rlp].L) || [%[po] ++ P1] = R2 || NOP;\n\t"
            : [sv] "+d"(sv), [rlp] "+d"(rlp), [prev] "+d"(prev), [po] "+a"(po)
            : [fk] "d"(fk), [kc] "d"(kc), [kl] "d"(kl)
            : "R1", "R2", "P1", "P2", "I0", "M0", "LC0", "LT0", "LB0", "memory");
        c->r.low = (int16_t)(sv >> 16);
        c->r.band = (int16_t)sv;
        c->rlp = rlp;
        c->zr = (int16_t)prev;
    }
#else
    {
        uint32_t x = s->seed | 1u;
        fract32 *o = s_buf;
        for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            *o++ = (int32_t)x >> 19;
        }
        s->seed = x;
    }
    {
        int32_t bl = c->b.low, bb = c->b.band;
        const fract32 *w = s_buf;
        fract32 *o = s_tmp;
        for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
            bl += M16(fb, bb);
            int32_t bh = *w++ - bl - M16(19497, bb);   /* 1 / Q = 0.595 */
            bb += M16(fb, bh);
            *o++ = M16(bb, 17039) + M16(bh, 1982);
        }
        c->b.low = bl;
        c->b.band = bb;
    }
    {
        /* the room (under 3 kHz) at half rate, on every other noise sample, interpolated in place (one sample late) */
        int32_t rl = c->r.low, rb = c->r.band, rlp = c->rlp, prev = c->zr;
        fract32 *o = s_buf;
        for (int j = 0; j < 32; j++) {
            rl += M16(fr, rb);
            int32_t rh = o[0] - rl - M16(15253, rb);   /* 1 / Q = 0.466 */
            rb += M16(fr, rh);
            rlp += M16(M16(rl, -1065) + M16(rb, 21316) + M16(rh, -1393) - rlp, la);
            o[0] = (prev + rlp) >> 1;
            o[1] = rlp;
            o += 2;
            prev = rlp;
        }
        c->r.low = rl;
        c->r.band = rb;
        c->rlp = rlp;
        c->zr = (int16_t)prev;
    }

#endif

    /* the levels, a mild cubic expansion (x + 1.5 x^3) and the contour; y is already x 3.16 / 2: half scale. The
     * levels ramp over 32 samples, the contour over 8, in 16 bits (on the Blackfin, asm: the levels one 2 x 16
     * vector, body and room one packed pair; the same bits: NIOH_NO_ASM) */
    {
        const fract32 *ob = s_tmp;
        fract32 *o = s_buf;
        for (int h = 0; h < 2; h++) {
            int32_t b = lb[h], db = (lb[h + 1] - lb[h]) >> 5, r = lr[h], dr = (lr[h + 1] - lr[h]) >> 5;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
            uint32_t br = ((uint32_t)r << 16) | (uint16_t)b, dbr = ((uint32_t)dr << 16) | (uint16_t)db;
#endif
            for (int k = 4 * h; k < 4 * h + 4; k++) {
                int32_t g = xg[k], dg = (xg[k + 1] - xg[k]) >> 3;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
                __asm__ volatile(
                    "P2 = 8;\n\t"
                    "LSETUP (1f, 2f) LC0 = P2;\n"
                    "1: R0 = [%[ob]++];\n\t"
                    "R1 = [%[o]];\n\t"
                    "R1 = PACK (R1.L, R0.L);\n\t"
                    "R3 = (A1 = R1.H * %[br].H), R2 = (A0 = R1.L * %[br].L);\n\t"
                    "R2 >>>= 13;\n\t"
                    "R3 >>>= 12;\n\t"
                    "R2 = R2 + R3;\n\t"
                    "R2 = R2 << 16 (S);\n\t"
                    "R2 >>>= 16;\n\t"
                    "R3.L = R2.L * R2.L (T);\n\t"
                    "R3.L = R3.L * R2.L (T);\n\t"
                    "R3 = R3.L (X);\n\t"
                    "R0 = R3 >>> 1;\n\t"
                    "R3 = R3 + R0;\n\t"
                    "R3 = R3 + R2;\n\t"
                    "R3 >>>= 2;\n\t"
                    "R3 = R3.L * %[g].L;\n\t"
                    "R3 >>>= 11;\n\t"
                    "R3 = R3 << 16 (S);\n\t"
                    "[%[o]++] = R3;\n\t"
                    "%[br] = %[br] +|+ %[dbr] (S);\n"
                    "2: %[g] = %[g] + %[dg];\n\t"
                    : [br] "+d"(br), [g] "+d"(g), [ob] "+a"(ob), [o] "+a"(o)
                    : [dbr] "d"(dbr), [dg] "d"(dg)
                    : "R0", "R1", "R2", "R3", "P2", "A0", "A1", "LC0", "LT0", "LB0", "memory");
#else
                for (int j = 0; j < 8; j++) {
                    int32_t sv = (mul16(*ob++, b) >> 13) + (mul16(*o, r) >> 12);
                    sv = clampi(sv, -32768, 32767);
                    int32_t s3 = M16(M16(sv, sv), sv);
                    int32_t v = mul16((sv + s3 + (s3 >> 1)) >> 2, g) >> 11;
                    *o++ = v > 32767 ? 0x7fffffff : v < -32768 ? (int32_t)0x80000000 : v << 16;
                    b = clampi(b + db, -32768, 32767);
                    r = clampi(r + dr, -32768, 32767);
                    g += dg;
                }
#endif
            }
        }
    }
    return 1;
}

/* ---- render --------------------------------------------------------------------------------------------------- */

#define ATT_HALF 32896u   /* the attack dial at 128 */

/* A hit's first block: the sound's start, the envelope's landmarks, the gains. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static void start_hit(State *s, const uint32_t *params)
{
    uint32_t key = s->p_key < 24 ? s->p_key : 0, sound = s->p_sound < SOUNDS ? s->p_sound : BD;
    uint32_t v = s->p_vel;
    int roll = s->start == 2;
    s->start = 0;
    s->key = (uint8_t)key;
    s->sound = (uint8_t)sound;
    s->note = s->p_note;
    s->off = 0;
    s->hp = 0;
    s->fl0 = 0;
    s->shift = (int16_t)(s->p_oct * 12 * 256);
    s->kpitch = 0xffffffffu;   /* the tuning factor, for this shift */
    s->pos = 0;
    s->ending = 0;
    /* a closed hat moves its track's choke count here, in render, not in onNoteOn (rule 6: onNoteOn touches only its
     * own voice): an open hat on a voice rendered before this one sees it a block later */
    if (opz_table(KIT, key, CHOKE) == CHOKE_CLOSED) s_choke[s->track & 15u]++;
    s->choke = s_choke[s->track & 15u];
    s->seed = 0x2545f491u + 7919u * key;
    s->gains.started = 0;
    s->ce = s->cp = s->wcur = s->wprev = s->dlp = 0;
    s->wn = 0;
    s->cg = 4096;

    /* the accent: forced on the black keys, else from the velocity above 100; below 100 a quieter plain hit */
    int forced = opz_table(KIT, key, ACCENT) != 0;
    s->accent = forced ? OPZ_ONE : v > 100 ? (fract32)((v > 127 ? 27 : v - 100) * 79536431u) : 0;   /* / 27 */
    s->vel = forced || v >= 100 ? OPZ_ONE : (fract32)(v * 21474836u);                               /* / 100 */

    /* the attack dial: up to 128 a fade-in (0 .. 100 ms); above, none, but the samples play backwards into the hit and
     * the synthesized drums get a transient (up: 1 .. 32767 over 129 .. 255) */
    uint32_t att = (uint32_t)dial(params[OPZ_P_ATTACK]);
#ifdef NIOH_FORCE_ATTACK
    att = NIOH_FORCE_ATTACK * 257u;   /* opz cycles --define NIOH_FORCE_ATTACK=byte: time the attack's upper half */
#endif
    int32_t up = att > ATT_HALF ? clampi((int32_t)(((att - ATT_HALF) * ATT_HALF) >> 15), 1, 32767) : 0;
    s->up = (int16_t)up;
    s->tlen = 0xffffu;   /* its transient's values come at its first block */

    /* the drum envelope: the fade-in, then held; the sound itself decides when it ends */
    s->ahd.attack_end = up ? 0 : (uint32_t)clampi((int32_t)((att * 8820u) >> 16), 0, 4410);
    s->ahd.hold_end = 12u * OPZ_SAMPLE_RATE;
    s->ahd.decay_end = 12u * OPZ_SAMPLE_RATE + OPZ_BLOCK_FRAMES;
    s->ahd.coef = OPZ_ONE;
    s->ahd.shape = OPZ_ONE;

    switch (sound) {
    case CH: case OH: case CRASH: case RIDE: smp_start(s, up); break;
    case LT: case MT: case HT: tom_start(s); break;
    case SD: sd_start(s); break;
    case RS: rs_start(s); break;
    case CP: cp_start(s); break;
    default: bd_start(s, params, roll); break;   /* BD, BDP, BDRP, BDR */
    }
}

/* The level tweak (%) as a Q31 gain. On the OP-Z the tweak is a constant and so is this. */
static fract32 level_gain(void) { return (fract32)(clampi(opz_tweak(OPZ_TWEAK_LEVEL), 0, 100) * 21474836); }

/* ---- the dynamics (release) and the output -------------------------------------------------------------------
 * 0: clean. 1 .. 128: a compressor that holds the hit's peak and raises what is under it, fatter and flatter: the knob
 * sweeps its threshold under the peak from 0 to the cmp_thr tweak (-24 dB) and its ratio from 1 to cmp_ratio's (5),
 * the make-up keeping the peak where it was (+19 dB for the tails at the defaults, up to +46); its detector (32 bits)
 * reads the peak over a window of at least a period of the sound's lowest partial (it follows the envelope, not a slow
 * kick's wave), a block late, rising at cmp_att (12 ms; 0: at once) and falling at cmp_rel (100 ms). Each block's own
 * peak is measured before its gain (a block of lookahead): no hit comes out more than cmp_punch (3 dB) over its clean
 * peak. Under the cmp_floor tweak (-60 dB of s_buf) the make-up falls back, a dB a dB, so a tail fades into its clean
 * self instead of its last bits raised to the voice's end. Leaving it, from any block, its gain glides to 1 (~11 ms).
 * 129 .. 255: a drive after velocity and accent (they drive it harder), warm then
 * crunchy: an asymmetric soft clip (even harmonics) of the signal raised up to the sat tweak (+12 dB at 191), then the
 * lows (under the xover tweak, 160 Hz) taken out of the clip and kept clean while the rest is raised on to the drive
 * tweak (+72 dB at 255, up to +84): hard mids, round lows; make-up tables (by the raise) hold the loudness, each hit's
 * loudest 100 ms within 1.5 dB of the clean hit's. Tweak dB count 6 an octave of gain. */

#define DYN_CLEAN 256u     /* the dynamics dial (release) up to here: clean */
#define MK_STEP   1792     /* the make-up tables' step: 0.875 octave of raise (Q11), 0 .. 14 octaves (84 dB) in 16 */


/* The make-up (-dB x 2) per sound by the raise (every MK_STEP: 5.25 dB, up to 84), warm (the whole signal into the
 * clip, its bias at 0.25) and crunchy (half the lows round it, split at 160 Hz): measured (K-weighted, velocity 100,
 * the hit's loudest 100 ms, Decay 128 and 255 averaged; the pitched kick within 1.5 dB of BD's row, the reversed
 * kicks at 3 and 5 steps within 0.5 dB: they take it) to hold each hit's level against its clean one; the tails come
 * out louder, as a drive's do.
 * Interpolated in the raise, then by the square of how far into the crunch half the dial is (the loudness follows
 * the lows' share late). */
#define MK_ROWS (RIDE + 1)

static const uint8_t s_drv_mk[MK_ROWS][2][17] = {
    { { 6, 14, 17, 19, 20, 21, 21, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22 },
      { 3, 9, 14, 17, 19, 20, 21, 22, 22, 22, 22, 22, 23, 23, 23, 23, 23 } },   /* BD */
    { { 7, 17, 25, 32, 38, 42, 45, 46, 47, 48, 48, 49, 49, 49, 49, 49, 49 },
      { 6, 16, 24, 32, 38, 42, 45, 46, 47, 48, 48, 49, 49, 49, 49, 49, 49 } },   /* SD */
    { { 7, 16, 24, 28, 30, 32, 32, 32, 33, 33, 33, 33, 33, 33, 33, 33, 33 },
      { 3, 9, 16, 23, 27, 30, 31, 32, 33, 33, 33, 33, 33, 33, 33, 33, 33 } },   /* LT */
    { { 7, 17, 25, 31, 34, 36, 36, 37, 37, 37, 37, 37, 37, 38, 38, 38, 38 },
      { 4, 11, 19, 26, 31, 34, 35, 36, 37, 37, 37, 38, 38, 38, 38, 38, 38 } },   /* MT */
    { { 7, 17, 25, 30, 33, 34, 35, 35, 36, 36, 36, 36, 36, 36, 36, 36, 36 },
      { 4, 12, 20, 27, 31, 33, 34, 35, 36, 36, 36, 36, 36, 36, 36, 36, 36 } },   /* HT */
    { { 7, 16, 23, 28, 32, 34, 36, 38, 39, 39, 40, 41, 41, 41, 41, 41, 41 },
      { 5, 14, 22, 27, 31, 34, 36, 38, 39, 40, 41, 41, 42, 42, 42, 42, 42 } },   /* RS */
    { { 6, 15, 21, 26, 29, 31, 32, 33, 33, 33, 34, 34, 34, 34, 34, 34, 34 },
      { 6, 15, 21, 25, 29, 31, 32, 33, 33, 34, 34, 34, 34, 34, 34, 34, 34 } },   /* CP */
    { { 7, 17, 26, 35, 41, 46, 49, 51, 53, 54, 54, 55, 55, 55, 55, 55, 55 },
      { 7, 17, 26, 34, 41, 45, 49, 51, 53, 54, 54, 55, 55, 55, 55, 55, 55 } },   /* CH */
    { { 7, 17, 27, 35, 42, 47, 49, 50, 51, 52, 52, 52, 52, 52, 52, 52, 52 },
      { 7, 17, 26, 35, 42, 46, 49, 50, 51, 52, 52, 52, 52, 52, 52, 52, 52 } },   /* OH */
    { { 7, 17, 26, 35, 41, 44, 46, 47, 48, 48, 48, 48, 48, 48, 48, 48, 48 },
      { 7, 17, 26, 35, 41, 45, 46, 47, 48, 48, 48, 48, 48, 48, 48, 48, 48 } },   /* crash */
    { { 7, 17, 27, 36, 43, 48, 51, 52, 53, 53, 54, 54, 54, 54, 54, 54, 54 },
      { 7, 17, 27, 36, 44, 49, 51, 53, 53, 54, 54, 54, 54, 54, 54, 54, 54 } },   /* ride */
};

typedef struct Drive {
    int32_t dial, tw;      /* the dynamics dial and the sat, drive and xover tweaks these are for (dial 0: none yet) */
    int32_t lpk;           /* the split's one-pole (xover), Q15 */
    int32_t g, sh;         /* the raise before the clip: g / 2^(15 - sh) (g Q15 < 1) */
    int32_t be, cb;        /* the clip's bias and its output at the bias (/ 2), Q15 */
    int32_t m;             /* how much of the lows goes round the clip, Q15 */
    int32_t at, c;         /* the make-up's place: in the tables (Q12 steps) and between them (the crunch, 0 .. 65535) */
} Drive;

static Drive s_drv;   /* one shared entry: tracks with other drives just recompute */
static fract32 s_drv_mkc[MK_ROWS];   /* each row's make-up at s_drv (0: not made yet) */

/* tw: the sat (dB) | drive (dB) << 8 | xover (Hz) << 16 tweaks. */
__attribute__((noinline)) __attribute__((optimize("Os", "no-tree-loop-distribute-patterns"))) static void drive_at(int32_t dv, int32_t tw)
{
    int32_t ts = tw & 255, td = (tw >> 8) & 255;
    int32_t d = clampi((int32_t)((((uint32_t)dv - ATT_HALF) * 131589u) >> 16), 0, 65535);   /* x 65535 / 32639 */
    int32_t warm = d < 32768 ? d << 1 : 65535, crunch = d < 32768 ? 0 : (d - 32768) << 1;   /* 0 .. 65535 each */
    /* the raise: x1 .. sat warm, then on to drive crunchy (octaves Q11: 6 dB each); 2 x it (from half scale) */
    int32_t sq = (ts << 10) / 3, dq = (td << 10) / 3;   /* constants on the OP-Z */
    int32_t oct = ((warm * sq) >> 16) + ((crunch * (dq - sq)) >> 16);
    uint32_t x = exp2q(oct << 5);   /* 2 x 2^oct, Q15 */
    int32_t sh = clampi(16 - opz_norm32((int32_t)x), 0, 15);   /* x >> sh < 2^15, from 0: a small raise keeps its gain
                                                                * word's bits; 15: past it every sample clips */
    s_drv.g = (int32_t)(x >> sh > 32767u ? 32767u : x >> sh);
    s_drv.sh = sh;
    if ((tw ^ s_drv.tw) >> 16) s_drv.lpk = onepole((uint32_t)(tw >> 16) * 97391u) >> 16;   /* 400 Hz: 1815; once */
    s_drv.be = clampi(oct, 0, 4096) << 1;                /* the bias: 0 .. 0.25 over the first 12 dB of raise */
    CLIP2(s_drv.be, s_drv.cb);
    s_drv.m = crunch >> 1;
    s_drv.at = clampi((oct * 18725) >> 13, 0, 16 << 12);   /* oct / MK_STEP, Q12 */
    s_drv.c = crunch;
    s_drv.dial = dv;
    s_drv.tw = tw;
    for (int i = 0; i < MK_ROWS; i++) s_drv_mkc[i] = 0;
}

/* A sound's make-up at the drive, Q31 (<= 0 dB), made once per sound and drive setting. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static fract32 drive_mk(uint32_t sound)
{
    sound = sound < MK_ROWS ? sound : BD;
    if (s_drv_mkc[sound]) return s_drv_mkc[sound];
    const uint8_t(*t)[17] = s_drv_mk[sound];
    int32_t i = s_drv.at >> 12, f = s_drv.at & 4095;
    if (i >= 16) {
        i = 15;
        f = 4096;
    }
    int32_t w = (t[0][i] << 12) + (t[0][i + 1] - t[0][i]) * f, c = (t[1][i] << 12) + (t[1][i + 1] - t[1][i]) * f;
    int32_t q = ((s_drv.c >> 1) * (s_drv.c >> 1)) >> 18;          /* the crunch squared, Q12: it louds late */
    int32_t db2 = w + ((((c - w) >> 4) * q) >> 8);                /* -dB x 2, Q12 */
    s_drv_mkc[sound] = (fract32)(exp2q(-(((db2 >> 4) * 10885) >> 9)) << 15);
    return s_drv_mkc[sound];
}

/* The compressor for a dynamics dial (1 .. 32896) and its tweaks: its threshold (Q8 octaves under the peak), slope k
 * (1 - 1 / ratio, Q15) and make-up (Q8 octaves); its detector's attack and release (Q15 a block; att 32768: at once). */
typedef struct Comp {
    int32_t dial, tt, tr, thr, k, mk;
    int32_t ta, tl, att, rel;
    int32_t capg;   /* the last gain's cap (Q12; 256 x: none): the punch over the hit's peak for the block's own peak */
} Comp;

static Comp s_cmp;

/* The detector's coefficients for the attack and release tweaks. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static void comp_coefs(void)
{
    int32_t ta = clampi(opz_tweak(OPZ_TWEAK_CMP_ATT), 0, 1000), tl = clampi(opz_tweak(OPZ_TWEAK_CMP_REL), 5, 1000);
    if (ta != s_cmp.ta || tl != s_cmp.tl) {
        s_cmp.rel = decay64(time_q8((uint32_t)tl * 10u)) >> 16;
        s_cmp.att = ta ? 32768 - (decay64(time_q8((uint32_t)ta)) >> 16) : 32768;
        s_cmp.ta = ta;
        s_cmp.tl = tl;
    }
}

/* A Q12 gain over 2^sh as Q31 (saturated below 1). */
static fract32 q12_sh(int32_t g, int32_t sh)
{
    uint32_t v = (uint32_t)g << (19 - sh);
    return v >= 0x80000000u ? OPZ_ONE : (fract32)v;
}

/* The compressor's gain (Q12, 1 .. 256) for the detector's level e under the hit's peak p (all Q31). With an attack,
 * the detector lags the fronts, which then pass at the make-up's gain: capped so a block whose peak is under l (the
 * window's peak with its own, measured before its gain: the hit's running peak in its front, so a constant cap there,
 * not one following the wave) comes out at most cmp_punch dB over p. The cap's gain in s_cmp.capg: the block's ramp
 * starts no higher. No detector yet (e 0, a hit's first block): the make-up, capped. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static int32_t comp_gain(int32_t dv, int32_t e, int32_t p, int32_t l)
{
    int32_t tt = clampi(opz_tweak(OPZ_TWEAK_CMP_THR), 0, 48), tr = clampi(opz_tweak(OPZ_TWEAK_CMP_RATIO), 10, 200);
    if (dv != s_cmp.dial || tt != s_cmp.tt || tr != s_cmp.tr) {
        int32_t a = clampi((int32_t)((((uint32_t)dv - DYN_CLEAN) * 65791u) >> 16), 0, 32767);   /* 0 .. 1, Q15 */
        int32_t rq = ((tr - 10) << 8) / 10;   /* ratio - 1, Q8 (a constant on the OP-Z) */
        int32_t c = (rq * a) >> 8;            /* (ratio - 1) a: the ratio at this dial is 1 + c */
        s_cmp.thr = -((a * ((tt * 10885) >> 8)) >> 15);                                    /* -thr a, Q8 octaves */
        s_cmp.k = (int32_t)mulsat((uint32_t)c, div1((uint32_t)(32768 + c)));              /* c / (1 + c), Q15 */
        s_cmp.mk = (-s_cmp.thr * s_cmp.k) >> 15;
        s_cmp.dial = dv;
        s_cmp.tt = tt;
        s_cmp.tr = tr;
    }
    s_cmp.capg = 4096 << 8;
    if (p <= 0) return 4096;
    int32_t pq = (clampi(opz_tweak(OPZ_TWEAK_CMP_PUNCH), 0, 12) * 10885) >> 8;   /* the punch, Q8 octaves */
    int32_t fl = 31 * 256 - ((clampi(-opz_tweak(OPZ_TWEAK_CMP_FLOOR), 30, 96) * 10885) >> 8);
    int32_t lp = log2_q8((uint32_t)p);
    if (e <= 0) {   /* no reading yet (a hit's start, its level p): the make-up, capped at the punch, under the floor */
        int32_t g = s_cmp.mk < pq ? s_cmp.mk : pq;
        if (lp < fl) g -= fl - lp;
        s_cmp.capg = clampi((int32_t)(exp2q(g << 8) >> 4), 4096, 4096 << 8);
        return s_cmp.capg;
    }
    int32_t le = log2_q8((uint32_t)e), over = le - lp - s_cmp.thr;
    int32_t g = s_cmp.mk - ((over > 0 ? over * s_cmp.k : 0) >> 15);
    if (le < fl) g -= fl - le;
    if (l > 0) {
        int32_t cap = pq + lp - log2_q8((uint32_t)l);
        s_cmp.capg = clampi((int32_t)(exp2q(cap << 8) >> 4), 4096, 4096 << 8);
        g = g < cap ? g : cap;
    }
    return clampi((int32_t)(exp2q(g << 8) >> 4), 4096, 4096 << 8);
}

/* The output: s_buf (the voice at half scale; y its high half) times the gains ramping from gl to gl + 64 dgl (Q15),
 * ADDED into out twice, saturating (x 2: s_buf is at half scale). On the Blackfin, asm with the gains as one 2 x 16
 * vector (the same bits: compare the outHash with NIOH_NO_ASM). */
__attribute__((noinline)) static void out_clean(fract32 *out, int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    uint32_t g = ((uint32_t)gr << 16) | (uint16_t)gl, dg = ((uint32_t)dgr << 16) | (uint16_t)dgl;
    __asm__ volatile(
        "I0 = %[in];\n\t"
        "I1 = %[out];\n\t"
        "I2 = %[out];\n\t"
        "P2 = 64 (X);\n\t"
        "R0 = [I0++];\n\t"
        "LSETUP (1f, 2f) LC0 = P2;\n"
        "1: R3 = (A1 = R0.H * %[g].H), R2 = (A0 = R0.H * %[g].L) || R1 = [I1++] || R0 = [I0++];\n\t"
        "R2 = R2 << 2 (S) || R4 = [I1++] || NOP;\n\t"
        "R1 = R1 + R2 (S);\n\t"
        "R3 = R3 << 2 (S) || [I2++] = R1 || NOP;\n\t"
        "R4 = R4 + R3 (S);\n"
        "2: %[g] = %[g] +|+ %[dg] (S) || [I2++] = R4 || NOP;\n\t"
        : [g] "+d"(g)
        : [in] "a"(s_buf), [out] "a"(out), [dg] "d"(dg)
        : "R0", "R1", "R2", "R3", "R4", "P2", "I0", "I1", "I2", "A0", "A1", "LC0", "LT0", "LB0", "memory");
#else
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
        int32_t y = s_buf[j] >> 16;
        fract32 pl = mul16(y, gl), pr = mul16(y, gr);
        out[2 * j] = opz_add_q31(out[2 * j], opz_shl_q31(pl, 2));
        out[2 * j + 1] = opz_add_q31(out[2 * j + 1], opz_shl_q31(pr, 2));
        gl = clampi(gl + dgl, -32768, 32767);   /* as the saturating vector add */
        gr = clampi(gr + dgr, -32768, 32767);
    }
#endif
}

/* out_clean for a ramp 64 doesn't divide (the gains moving: the compressor, a fade): the gains as Q16 accumulators from
 * l0, r0 (Q15), a step of dl, dr / 32 every two samples, so the block ends exactly on l0 + dl (a truncated step a
 * sample would fall up to 63 LSB short and the next block jump: a step at every block, a buzz at the block rate). On the
 * Blackfin, asm (the same bits: NIOH_NO_ASM), each sample's two products single multiplies of its high half. */
__attribute__((noinline)) static void out_ramp(fract32 *out, int32_t l0, int32_t dl, int32_t r0, int32_t dr)
{
    int32_t gl = l0 * 65536, gr = r0 * 65536, sl = dl * 2048, sr = dr * 2048;   /* l0, r0, l0 + dl, r0 + dr: 0 .. 32767 */
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    __asm__ volatile(
        "I0 = %[in];\n\t"
        "I1 = %[out];\n\t"
        "I2 = %[out];\n\t"
        "P2 = 32 (X);\n\t"
        "R0 = [I0++];\n\t"
        "LSETUP (1f, 2f) LC0 = P2;\n"
        "1: R2 = (A0 = R0.H * %[gl].H) || R1 = [I1++] || NOP;\n\t"
        "R2 = R2 << 2 (S) || R4 = [I1++] || NOP;\n\t"
        "R1 = R1 + R2 (S);\n\t"
        "R2 = (A0 = R0.H * %[gr].H) || [I2++] = R1 || R0 = [I0++];\n\t"
        "R2 = R2 << 2 (S);\n\t"
        "R4 = R4 + R2 (S);\n\t"
        "R2 = (A0 = R0.H * %[gl].H) || [I2++] = R4 || R1 = [I1++];\n\t"
        "R2 = R2 << 2 (S) || R4 = [I1++] || NOP;\n\t"
        "R1 = R1 + R2 (S);\n\t"
        "R2 = (A0 = R0.H * %[gr].H) || [I2++] = R1 || R0 = [I0++];\n\t"
        "R2 = R2 << 2 (S);\n\t"
        "R4 = R4 + R2 (S);\n\t"
        "%[gl] = %[gl] + %[sl] (NS) || [I2++] = R4 || NOP;\n"
        "2: %[gr] = %[gr] + %[sr] (NS);\n\t"
        : [gl] "+d"(gl), [gr] "+d"(gr)
        : [in] "a"(s_buf), [out] "a"(out), [sl] "d"(sl), [sr] "d"(sr)
        : "R0", "R1", "R2", "R4", "P2", "I0", "I1", "I2", "A0", "LC0", "LT0", "LB0", "memory");
#else
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j += 2) {
        int32_t a = gl >> 16, b = gr >> 16;
        for (int k = j; k < j + 2; k++) {
            int32_t y = s_buf[k] >> 16;
            fract32 pl = mul16(y, a), pr = mul16(y, b);
            out[2 * k] = opz_add_q31(out[2 * k], opz_shl_q31(pl, 2));
            out[2 * k + 1] = opz_add_q31(out[2 * k + 1], opz_shl_q31(pr, 2));
        }
        gl += sl;
        gr += sr;
    }
#endif
}

/* The dynamics run in place on s_buf before out_clean, which reads each value's high half. On the Blackfin, asm (its C
 * twin the same bits: NIOH_NO_ASM). */

/* s_buf's peak (|s_buf|, Q31): the block's own, before its gain. */
__attribute__((noinline)) static int32_t dyn_peak(void)
{
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    int32_t pk;
    __asm__ volatile(
        "I0 = %[buf];\n\t"
        "P2 = 63 (X);\n\t"
        "%[pk] = 0;\n\t"
        "R0 = [I0++];\n\t"
        "LSETUP (1f, 2f) LC0 = P2;\n"
        "1: R1 = ABS R0 || R0 = [I0++] || NOP;\n"
        "2: %[pk] = MAX (%[pk], R1);\n\t"
        "R1 = ABS R0;\n\t"
        "%[pk] = MAX (%[pk], R1);\n\t"
        : [pk] "=&d"(pk)
        : [buf] "a"(s_buf)
        : "R0", "R1", "P2", "I0", "LC0", "LT0", "LB0", "memory");
    return pk;
#else
    fract32 pk = 0;
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
        fract32 a = opz_abs_q31(s_buf[j]);
        pk = a > pk ? a : pk;
    }
    return pk;
#endif
}

/* The compressor: s_buf raised by 2^sh (saturating; the gains carry the rest). Returns the block's peak before it
 * (|s_buf|, Q31). */
__attribute__((noinline)) static int32_t dyn_comp(int32_t sh)
{
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    int32_t pk;
    __asm__ volatile(
        "I0 = %[buf];\n\t"
        "I1 = %[buf];\n\t"
        "P2 = 64 (X);\n\t"
        "%[pk] = 0;\n\t"
        "LSETUP (1f, 2f) LC0 = P2;\n"
        "1: R0 = [I0++];\n\t"
        "R1 = ABS R0;\n\t"
        "%[pk] = MAX (%[pk], R1);\n\t"
        "R0 = ASHIFT R0 BY %[sh].L (S);\n"
        "2: [I1++] = R0;\n\t"
        : [pk] "=&d"(pk)
        : [buf] "a"(s_buf), [sh] "d"(sh)
        : "R0", "R1", "P2", "I0", "I1", "LC0", "LT0", "LB0", "memory");
    return pk;
#else
    fract32 pk = 0;
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
        fract32 v = s_buf[j], a = opz_abs_q31(v);
        pk = a > pk ? a : pk;
        s_buf[j] = opz_shl_q31(v, sh);
    }
    return pk;
#endif
}

/* The drive: warm (m = 0: the whole signal into the clip) or crunchy (the lows' share m round it, clean, at the
 * velocity and accent's level va: the raise gz x 2^sh carries them too). */
__attribute__((noinline)) static void dyn_drive(int16_t *lpp, int32_t gz, int32_t va)
{
    int32_t be = s_drv.be, cb = s_drv.cb, m = s_drv.m, mva = M16(m, va), lp = *lpp, sh = s_drv.sh;
#if defined(__bfin__) && !defined(NIOH_NO_ASM)
    /* Two samples at a time as 2 x 16 vectors (y1 | y0: the C's operations on each half), the lows' one-pole run
     * between them; s_buf read a pair ahead, its two words written through two pointers (c0 << 16, then c1 over c0:
     * out_clean reads the high halves only). */
#define V2(x) (((uint32_t)(x) << 16) | (uint16_t)(x))
    if (!m) {
        uint32_t kk = ((uint32_t)gz << 16) | (uint16_t)sh;
        __asm__ volatile(
            "I0 = %[buf];\n\t"
            "I1 = %[buf];\n\t"
            "I2 = %[buf];\n\t"
            "I2 += 4;\n\t"
            "M2 = 8 (X);\n\t"
            "P2 = 32 (X);\n\t"
            "R0 = [I0++];\n\t"
            "R1 = [I0++];\n\t"
            "R2 = PACK (R1.H, R0.H);\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R2.H = R2.H * %[kk].H, R2.L = R2.L * %[kk].H (T);\n\t"
            "R2 = ASHIFT R2 BY %[kk].L (V, S) || R0 = [I0++] || NOP;\n\t"
            "R2 = R2 +|+ %[be] (S) || R1 = [I0++] || NOP;\n\t"
            "R3.H = R2.H * R2.H, R3.L = R2.L * R2.L (T);\n\t"
            "R3 = R3 >>> 2 (V);\n\t"
            "R3 = %[k2] -|- R3 (S);\n\t"
            "R2.H = R2.H * R3.H, R2.L = R2.L * R3.L (T);\n\t"
            "R2 = R2 -|- %[cb] (S);\n\t"
            "R3 = R2 << 16 || [I2 ++ M2] = R2 || NOP;\n"
            "2: R2 = PACK (R1.H, R0.H) || [I1 ++ M2] = R3 || NOP;\n\t"
            :
            : [buf] "a"(s_buf), [kk] "d"(kk), [be] "d"(V2(be)), [k2] "d"(V2(CLIP_K)), [cb] "d"(V2(cb))
            : "R0", "R1", "R2", "R3", "P2", "I0", "I1", "I2", "M2", "LC0", "LT0", "LB0", "memory");
    } else {
        /* the constants a pair needs, read in the loads' free slots (I3 back to their start once a pair) */
        int32_t cst[5] = { (int32_t)(((uint32_t)m << 16) | (uint16_t)mva), (int32_t)V2(be), sh, (int32_t)V2(CLIP_K),
                           (int32_t)V2(cb) };
        uint32_t kk = ((uint32_t)gz << 16) | (uint16_t)s_drv.lpk, lv = (uint32_t)lp << 16;
        __asm__ volatile(
            "I0 = %[buf];\n\t"
            "I1 = %[buf];\n\t"
            "I2 = %[buf];\n\t"
            "I2 += 4;\n\t"
            "M2 = 8 (X);\n\t"
            "I3 = %[cst];\n\t"
            "M3 = 20 (X);\n\t"
            "P2 = 32 (X);\n\t"
            "R0 = [I0++];\n\t"
            "R1 = [I0++];\n\t"
            "R2 = PACK (R1.H, R0.H);\n\t"
            "LSETUP (1f, 2f) LC0 = P2;\n"
            "1: R3.L = R2.L - %[lv].H (S) || R5 = [I3++] || NOP;\n\t"
            "R3.L = R3.L * %[kk].L (T);\n\t"
            "%[lv].L = %[lv].H + R3.L (S);\n\t"
            "R3.L = R2.H - %[lv].L (S);\n\t"
            "R3.L = R3.L * %[kk].L (T);\n\t"
            "%[lv].H = %[lv].L + R3.L (S);\n\t"
            "R3.H = %[lv].H * R5.H, R3.L = %[lv].L * R5.H (T);\n\t"
            "R4.H = %[lv].H * R5.L, R4.L = %[lv].L * R5.L (T);\n\t"
            "R2 = R2 -|- R3 (S) || R5 = [I3++] || NOP;\n\t"
            "R2.H = R2.H * %[kk].H, R2.L = R2.L * %[kk].H (T) || R3 = [I3++] || NOP;\n\t"
            "R2 = ASHIFT R2 BY R3.L (V, S);\n\t"
            "R2 = R2 +|+ R5 (S) || R0 = [I0++] || NOP;\n\t"
            "R3.H = R2.H * R2.H, R3.L = R2.L * R2.L (T) || R5 = [I3++] || NOP;\n\t"
            "R3 = R3 >>> 2 (V) || R1 = [I0++] || NOP;\n\t"
            "R3 = R5 -|- R3 (S);\n\t"
            "R2.H = R2.H * R3.H, R2.L = R2.L * R3.L (T) || R5 = [I3++] || NOP;\n\t"
            "R2 = R2 -|- R5 (S) || I3 -= M3 || NOP;\n\t"
            "R2 = R2 +|+ R4 (S);\n\t"
            "R3 = R2 << 16 || [I2 ++ M2] = R2 || NOP;\n"
            "2: R2 = PACK (R1.H, R0.H) || [I1 ++ M2] = R3 || NOP;\n\t"
            : [lv] "+d"(lv)
            : [buf] "a"(s_buf), [kk] "d"(kk), [cst] "a"(cst)
            : "R0", "R1", "R2", "R3", "R4", "R5", "P2", "I0", "I1", "I2", "I3", "M2", "M3", "LC0", "LT0", "LB0", "memory");
        lp = (int16_t)(lv >> 16);
    }
#undef V2
#else
    for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) {
        int32_t y = s_buf[j] >> 16, z, c, ml = 0;
        if (m) {
            lp = A16(lp, M16(S16(y, lp), s_drv.lpk));
            ml = M16(lp, mva);
            z = M16(S16(y, M16(lp, m)), gz);
        } else {
            z = M16(y, gz);
        }
        z = A16(SHL16(z, sh), be);
        CLIP2(z, c);
        c = A16(S16(c, cb), ml);
        s_buf[j] = (fract32)((uint32_t)c << 16);
    }
#endif
    *lpp = (int16_t)lp;
}

/* The engine's own fades (a choke, the gate mode's release) as S-curves in time: l0 S(1 - t / len), S(x) = x^2 (3 - 2 x)
 * (l0 Q15, t and len in samples): no corner where they leave or land, as long as a linear one. The OS's fades (a steal,
 * a kill: ~8.7 ms, front-loaded but smooth) keep its own trajectory. Per block. */
__attribute__((noinline)) __attribute__((optimize("Os"))) static fract32 fade_s(uint32_t t, uint32_t len, int32_t l0)
{
    if (t >= len) return 0;
    int32_t x = 32767 - clampi((int32_t)mulsat(t, div1(len)), 0, 32767);   /* 1 - t / len, Q15 */
    uint32_t x2 = ((uint32_t)x * (uint32_t)x) >> 15, sx = (x2 * (uint32_t)(98304 - 2 * x)) >> 16;   /* Q14 */
    return (fract32)(((uint32_t)l0 * sx) << 2);
}

/* render is per-block code (its sample loops are its callees'): compiled for size, its clear loops not turned into
 * memset calls (no libc). */
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns"))) void render(fract32 *out, uint32_t pitch, int32_t pitchSlope, void *state, const uint32_t *params, ADSR *env)
{
    (void)pitchSlope;
    State *s = state;
    if (OPZ_ADSR_STAGE(env) == OPZ_STAGE_IDLE) return;
    if (s->start) start_hit(s, params);
    else if (OPZ_ADSR_STAGE(env) == OPZ_STAGE_ATTACK && s->pos >= s->ahd.decay_end) return;
    /* (no new hit, the last one over and the envelope in its attack: the OS has just started this voice and its onNoteOn
     * hasn't stored start yet, the task interrupted. Nothing this block, the envelope untouched: walked from the last
     * hit's landmarks it would go idle and the new hit never play. A hit still fading after its end is in another
     * stage: it goes on to idle as before.) */
    /* the play mode (the note style byte, zones of 64: retrig, mono (the OS's voicing), gate, loop) and the key held */
    int pm = dial(params[OPZ_P_NOTE_STYLE]) >> 14;
#ifdef NIOH_FORCE_MODE
    pm = NIOH_FORCE_MODE;   /* opz cycles --define NIOH_FORCE_MODE=0..3: time a play mode */
#endif
    int held = OPZ_ADSR_GATE(env) && !s->off, synth = s->sound < CH || s->sound > RIDE;
    /* the octave press and the host's tuning (pitch / 1024) as one Q16 factor */
    if (pitch != s->kpitch) {
        s->kpitch = pitch;
        s->k16 = mulsat(semis_q16(s->shift), (pitch > 4 * OPZ_DRUM_UNITY_PITCH ? 4 * OPZ_DRUM_UNITY_PITCH : pitch) << 6);
    }
    uint32_t k16 = s->k16;

    s->acc = mulq(s->accent, opz_param_q31(params[OPZ_P_SUSTAIN]));
    int alive;
    switch (s->sound) {
    case CH: case OH: case CRASH: case RIDE: alive = smp_block(s, params, pitch, pm == 3 && held); break;
    case LT: case MT: case HT: alive = tom_block(s, params, k16); break;
    case SD: alive = sd_block(s, params, k16); break;
    case RS: alive = rs_block(s, params, k16); break;
    case CP: alive = cp_block(s, params, k16); break;
    default: alive = bd_block(s, params, k16); break;   /* BD, BDP, BDRP, BDR */
    }
    /* a synthesized sound that is over wrote nothing: silence under the end's fade, not the last render's s_buf (another
     * voice's); the sample voice always writes (its last block can hold a reversed sample's hit). The transient: from
     * the hit's second block until it's over; not on the samples (they play backwards instead) nor on the reversed
     * kicks (they end on their own click) */
    if (!alive && synth)
        for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) s_buf[j] = 0;
    else if (s->up && s->tlen && (s->sound < CH || s->sound == BDP) && s->pos)
        tr_block(s, opz_table(KIT, s->key, TRANSIENT), opz_table(KIT, s->key, TR_LEVEL));

    /* the loop mode on a synthesized sound: while the key is held, the hit starts again once it has fallen 42 dB under
     * its peak (or ended): a roll at the sound's own length, which Decay sets. The peaks come from every 4th sample (a
     * few dB low on the highs, plenty for a 42 dB threshold, a quarter of the cost), from the hit's second block (its
     * first is its costliest; no roll comes before the fourth) */
    int roll = 0;
    if (pm == 3 && held && synth && !s->ending) {
        int32_t pk = 0;
        for (int j = s->pos ? 0 : OPZ_BLOCK_FRAMES; j < OPZ_BLOCK_FRAMES; j += 4) {
            int32_t a = s_buf[j] >> 16;
            a = a < 0 ? -a : a;
            pk = a > pk ? a : pk;
        }
        if (pk > s->hp) s->hp = (int16_t)pk;
        roll = !alive || (s->pos >= 4u * OPZ_BLOCK_FRAMES && pk < (s->hp >> 7));
        if (roll) {   /* the next block starts it (2: a roll); a reversed kick's next swell keeps to the grid */
            if (s->sound >= BDRP) s->rlag = (int16_t)(s->rlag + s->pos + OPZ_BLOCK_FRAMES - s->u.bd.step);
            s->start = 2;
        }
    }
    if (!s->ending && !roll) {
        if (opz_table(KIT, s->key, CHOKE) == CHOKE_OPEN && s->choke != s_choke[s->track & 15u])
            end_soon(s, (uint32_t)(clampi(opz_tweak(OPZ_TWEAK_CHOKE), 5, 500) * 441 + 50) / 100);
        else if (pm == 2 && !held)   /* the gate mode: the key's release ends the hit */
            end_soon(s, (uint32_t)(clampi(opz_tweak(OPZ_TWEAK_GATE), 10, 5000) * 441 + 50) / 100);
        else if (!alive || s->pos > 10u * OPZ_SAMPLE_RATE)
            end_soon(s, OPZ_BLOCK_FRAMES);
    }
    s_cb->updateParametersAHD(env, s->pos, s->ahd.attack_end, s->ahd.hold_end, s->ahd.decay_end, s->ahd.coef,
                              s->ahd.shape);
    if (OPZ_ADSR_STAGE(env) == OPZ_STAGE_IDLE) {
        /* the voice is over, but its sound ran this block: pos follows it, or a render on a half-written note-on
         * (the OS's task interrupted) would play the hit's first block again on spent states */
        s->pos += OPZ_BLOCK_FRAMES;
        goto done;
    }

    /* velocity and accent (0.65 + 0.35 accent x the accent dial: up to +3.7 dB); the level: the track's x the level
     * tweak (<= 0.5), then the key's (-24 .. +6 dB: x 2 at most) */
    fract32 va = mulq(s->vel, 0x53333333 + mulq(s->acc, 0x2ccccccd));
    fract32 amp = mulq(mulq(1516700591, s->track_gain), level_gain());
    int32_t kdb = clampi(opz_table(KIT, s->key, LEVEL), -24, 6);
    if (kdb) amp = opz_shl_q31(mulq(amp, (fract32)(exp2q(kdb * 10885) << 14)), 1);   /* 2^(dB / 6.02), Q30 */
    int32_t sv = dial(params[OPZ_P_RELEASE]);
#ifdef NIOH_FORCE_DYN
    sv = NIOH_FORCE_DYN * 257;   /* opz cycles --define NIOH_FORCE_DYN=byte: time the compressor or a drive */
#endif
    int32_t mode = sv <= (int32_t)DYN_CLEAN ? 0 : sv <= (int32_t)ATT_HALF ? 1 : 2;
    if (mode == 2) {
        int32_t tw = clampi(opz_tweak(OPZ_TWEAK_SAT), 0, 48) | clampi(opz_tweak(OPZ_TWEAK_DRIVE), 0, 84) << 8 |
                     clampi(opz_tweak(OPZ_TWEAK_XOVER), 80, 2000) << 16;
        if (sv != s_drv.dial || tw != s_drv.tw) drive_at(sv, tw);
        amp = mulq(amp, drive_mk(s->sound));
    } else {
        amp = mulq(amp, va);
    }

    fract32 dl, dr;
    opz_voice_gains(&s->gains, params, amp, OPZ_ONE, &dl, &dr);
    fract32 level = OPZ_ADSR_LEVEL(env), coef = OPZ_ADSR_COEF(env), step = OPZ_ADSR_STEP(env), end;
    if (coef == OPZ_ONE) {
        end = opz_add_q31(level, opz_shl_q31(step, 6));
    } else {
        end = level;
        for (int j = 0; j < OPZ_BLOCK_FRAMES; j++) end = opz_ahd_tick(end, coef, step);
    }
    /* the levels at the block's ends: the envelope's (the engine's choke and gate fades as S-curves), and the
     * compressor's gain (Q12, from the last blocks' detector) over 2^sh */
    if (s->ending > 1 && OPZ_ADSR_STAGE(env) == OPZ_STAGE_RELEASE) {
        if (!s->fl0) {
            s->fl0 = (int16_t)clampi(level >> 16, 1, 32767);
            s->fpos = s->pos;
            s->flen = (uint16_t)clampi((int32_t)(s->ahd.decay_end - s->pos), 1, 65535);
        }
        level = fade_s(s->pos - s->fpos, s->flen, s->fl0);
        end = fade_s(s->pos + OPZ_BLOCK_FRAMES - s->fpos, s->flen, s->fl0);
    }
    fract32 a0 = level, a1 = end;
    int32_t cg = 4096, sh = 0, ex = 0, pk = 0;
    int32_t c0 = s->cg;   /* the gain the block's ramp starts from */
    if (mode == 1) {
        comp_coefs();
        pk = dyn_peak();   /* the block's own peak before its gain: a block of lookahead for the punch's cap */
        if ((pk >> 16) > s->cp) s->cp = (int16_t)(pk >> 16);
        /* the cap's level: the window's peak with this block's (the hit's running peak in its front: a constant cap
         * there; a block's own peak would make it follow the wave, a slow clipper on the hit) */
        int32_t wp = s->wcur > s->wprev ? s->wcur : s->wprev;
        wp = (pk >> 16) > wp ? pk : wp << 16;
        cg = comp_gain(sv, s->ce, s->cp << 16, wp);
        if (!s->pos || c0 > s_cmp.capg) c0 = s->pos ? s_cmp.capg : cg;   /* no part of the block over its cap; a hit
                                                                            * starts at its gain */
    } else if (s->cg > 4160) {   /* out of the compressor mid-hit, its front included: its gain glides to 1 (x 0.875 a
                                  * block, ~11 ms) */
        int32_t x = s->cg - 4096;
        cg = 4096 + x - (x >> 3);
    }
    if (mode == 1 || s->cg != 4096) {
        int32_t gm = cg > c0 ? cg : c0;
        while (sh < 8 && (4096 << sh) < gm) sh++;
        a0 = mulq(a0, q12_sh(c0, sh));
        a1 = mulq(a1, q12_sh(cg, sh));
    }
    s->cg = cg;
    fract32 gl = s->gains.l, gr = s->gains.r, gl1 = gl + (dl << 6), gr1 = gr + (dr << 6);
    fract32 pl0 = mulq(a0, gl), pr0 = mulq(a0, gr), pl1 = mulq(a1, gl1), pr1 = mulq(a1, gr1);
    /* s_buf's shift (the gain's octaves, rounded up) raises the block's peak at most to full scale: past it the
     * saturating shift would clip the crests; the octaves it leaves out (ex) ride on the output's gains, as long as
     * they don't clamp there. Leaving the compressor (its gain gliding out), the same. Not into the drive: it clips */
    if (sh && mode != 2) {
        if (mode == 0) pk = dyn_peak();
        fract32 go = pl0 > pl1 ? pl0 : pl1;
        go = go > pr0 ? go : pr0;
        go = go > pr1 ? go : pr1;
        while (sh > 0 && sh > opz_norm32(pk) && ((go >> 16) << (ex + 1)) <= 32767) {
            sh--;
            ex++;
        }
    }
    int32_t l0 = (pl0 >> 16) << ex, r0 = (pr0 >> 16) << ex, l1 = (pl1 >> 16) << ex, r1 = (pr1 >> 16) << ex;
    if (mode == 1) {
        dyn_comp(sh);
        /* the detector: the peak over a window of at least a period of the sound's lowest partial (this bucket's and
         * the last one's: 46 ms for the kicks, down to 22 Hz; 29 ms for the toms; 12 ms for the others), then its
         * attack and release */
        uint32_t snd = s->sound;
        int32_t win = snd == BD || snd >= BDP ? 32 : snd >= LT && snd <= HT ? 20 : 8;
        int32_t p16 = pk >> 16;
        if (p16 > s->wcur) s->wcur = (int16_t)p16;
        int32_t env = (s->wcur > s->wprev ? s->wcur : s->wprev) << 16;
        if (++s->wn >= win) {
            s->wprev = s->wcur;
            s->wcur = 0;
            s->wn = 0;
        }
        int32_t e = mulq(s->ce, s_cmp.rel << 16);
        if (env > e) e = s_cmp.att >= 32768 ? env : e + mulq(env - e, s_cmp.att << 16);
        s->ce = e > 0 || s->ce <= 0 ? e : 1;   /* once it has read, never 0 (0: no reading yet, a hit's start) */
    } else {
        if (sh) dyn_comp(sh);   /* a gliding gain's octaves at 32 bits, into the drive: its 16-bit rounding not raised */
        if (mode == 2) dyn_drive(&s->dlp, mul16(s_drv.g, va >> 16) >> 16, va >> 16);
    }
    if (((l1 - l0) | (r1 - r0)) & 63) out_ramp(out, l0, l1 - l0, r0, r1 - r0);   /* a gain moving: exact */
    else out_clean(out, l0, (l1 - l0) / 64, r0, (r1 - r0) / 64);
    OPZ_ADSR_LEVEL(env) = end;
    s->gains.l = gl1;
    s->gains.r = gr1;
    s->pos += OPZ_BLOCK_FRAMES;
done:
    leave();
}

OPZ_EXPORTS_INSTRUMENT();
