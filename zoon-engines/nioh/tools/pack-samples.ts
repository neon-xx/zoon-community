/**
 * Packs nioh's cymbal samples (TR-909 closed hat, open hat, crash, ride) into `samples.h`.
 *
 *   node engines/nioh/tools/pack-samples.ts <folder> [--check]
 *
 * <folder> holds 909_CH.wav, 909_OH.wav, 909_Crash.wav and 909_Ride.wav (any rate, PCM or float). `--check` only
 * prints what would be written.
 *
 * Each sample is normalised, resampled (band-limited) to its own rate, kept up to its stored length and coded in blocks
 * of 32 samples (its level kept as a gain): one byte picks the block's scale on a 0.75 dB grid, then 32 4-bit codes pick
 * levels shaped for noise-like signals (closer together near zero). 4.25 bits a sample, about 22 dB SNR on these
 * cymbals: the 909's own 6-bit ROMs give about as much at full level and less in their tails. Each sample is first
 * pre-emphasised against the engine's linear interpolation (preEmphasis): its highs as the 909's. The open hat's,
 * crash's and ride's quiet blocks (from the first under `bits3Below` dB of their loudest) take 3-bit codes: 3.25 bits
 * a sample, about 16 dB SNR (the 909's ROMs at -20 dB give about as much), the bytes that let the open hat store 0.4 s.
 * The engine decodes with one table lookup and one 16 x 16 multiply a sample (nioh.c, sample voice); this file's
 * decode() is the same integer maths.
 *
 * The open hat, crash and ride keep their attack and body; their tails are loops: the voice jumps (a crossfade) from
 * the stored part's end back to a restart point in [r0, r1] and plays on, scaled to the source's envelope at the time
 * it stands for (s_smp_env: the smoothed envelope of the whole source, -dB x 2 every 256 samples). The closed hat is
 * stored whole (its end faded over 10 ms) and only loops when held in the loop play mode.
 *
 * A loop replays its region's level bumps at the loop's rate, a tremolo the source doesn't have. So the open hat, crash
 * and ride lose their DC and their loop regions are flattened band by band, and their envelope tables are measured as
 * the engine plays them (flattenLoop); the ride keeps its own slow shimmer. A loop that comes back often (a short
 * stored part) is heard as a reverb, the same material every 50-150 ms: the open hat stores 0.4 s so that only its
 * quiet end loops, its repeats ~160 ms apart, like the crash's and ride's.
 */
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { readWav, resample } from "../../../packages/cli/src/ab/wav.ts";

interface Sound {
  id: string;
  file: string;
  /** target rate, Hz */
  rate: number;
  /** stored length, seconds (the source's if shorter: then its end is faded) */
  seconds: number;
  /** the loop's restart range, seconds */
  r0: number;
  r1: number;
  /** the loop's crossfade, seconds (XFADE_S if not given) */
  xfade?: number;
  /** the loop region flattened (see flattenLoop): band splits (Hz), its trend's span (ms), and the slow beats kept */
  flatten?: { splits: number[]; trendMs: number; keepBelowHz?: number };
  /** 3-bit codes from the first block (past the first eighth) under this level (dB of the loudest block) */
  bits3Below?: number;
}

const SOUNDS: Sound[] = [
  { id: "CH", file: "909_CH.wav", rate: 29400, seconds: 0.2, r0: 0.07, r1: 0.12 },
  {
    id: "OH",
    file: "909_OH.wav",
    rate: 29400,
    seconds: 0.4,
    r0: 0.17,
    r1: 0.21,
    xfade: 0.03,
    flatten: { splits: [2000, 5000, 8000], trendMs: 160 },
    bits3Below: -16,
  },
  {
    id: "CRASH",
    file: "909_Crash.wav",
    rate: 25200,
    seconds: 0.76,
    r0: 0.45,
    r1: 0.58,
    xfade: 0.04,
    flatten: { splits: [2000, 5000, 8000], trendMs: 170 },
    bits3Below: -15,
  },
  {
    id: "RIDE",
    file: "909_Ride.wav",
    rate: 25200,
    seconds: 0.586,
    r0: 0.347,
    r1: 0.447,
    flatten: { splits: [2000, 4800, 8200], trendMs: 200, keepBelowHz: 5.5 },
    bits3Below: -16,
  },
];

const BLOCK = 32;
const BLOCK_BYTES = 1 + BLOCK / 2;
const BLOCK3_BYTES = 1 + (BLOCK * 3) / 8;
const PEAK = 0.9;
const FADE_S = 0.01;
/** The loop's crossfade, seconds. */
const XFADE_S = 0.02;
/** The envelope table's step, samples (at the stored rate). */
const ENV_STEP = 256;
/** Levels for a unit-variance Gaussian (Lloyd-Max, 16 levels), scaled so the outermost is 32767. */
const GAUSS = [
  -2.733, -2.069, -1.618, -1.256, -0.942, -0.657, -0.388, -0.128, 0.128, 0.388, 0.657, 0.942, 1.256, 1.618, 2.069,
  2.733,
];
const LEVELS = GAUSS.map((g) => Math.round((g / 2.733) * 32767));
/** The same for 8 levels (3-bit codes). */
const GAUSS3 = [-2.152, -1.344, -0.756, -0.245, 0.245, 0.756, 1.344, 2.152];
const LEVELS3 = GAUSS3.map((g) => Math.round((g / 2.152) * 32767));
/** 8 mantissas 0.75 dB apart, Q15: scale index s (127: 1.0, down to -95 dB at 0) is MANT[e & 7] >> (e >> 3), e = 127 - s. */
const MANT = Array.from({ length: 8 }, (_, k) => Math.round(32767 * 2 ** (-k / 8)));
const SCALES = Array.from({ length: 128 }, (_, s) => MANT[(127 - s) & 7] >> ((127 - s) >> 3));

/** One decoded sample, Q15: the same integer maths as the engine. */
function decode(levels: number[], code: number, scale: number): number {
  return (levels[code] * SCALES[scale]) >> 15;
}

function readSource(path: string): Map<string, { rate: number; data: Float64Array }> {
  const out = new Map<string, { rate: number; data: Float64Array }>();
  for (const s of SOUNDS) {
    const a = readWav(readFileSync(join(path, s.file)));
    out.set(s.file, { rate: a.rate, data: a.channels[0] });
  }
  return out;
}

interface Prepared {
  /** the stored part, normalised to PEAK, padded to whole blocks */
  pcm: Int16Array;
  /** the source's peak (the 909's level for this sound) */
  peak: number;
  /** the whole source at the stored rate, normalised as pcm */
  full: Float64Array;
}

/** The source resampled and normalised to PEAK; its first `seconds` kept (faded if that is the whole source). */
function prepare(s: Sound, src: { rate: number; data: Float64Array }): Prepared {
  const x = src.data.slice();
  const keepSrc = Math.round(s.seconds * src.rate);
  if (keepSrc >= x.length) {
    const fade = Math.round(FADE_S * src.rate);
    for (let i = 0; i < fade && i < x.length; i++) x[x.length - 1 - i] *= 0.5 - 0.5 * Math.cos((Math.PI * i) / fade);
  }
  let srcPeak = 0;
  for (const v of x) srcPeak = Math.max(srcPeak, Math.abs(v));
  const y = resample(x, src.rate, s.rate);
  let peak = 0;
  for (const v of y) peak = Math.max(peak, Math.abs(v));
  const full = y.map((v) => (v / peak) * PEAK);
  const keep = Math.min(full.length, Math.round(s.seconds * s.rate));
  const out = new Int16Array(Math.ceil(keep / BLOCK) * BLOCK);
  for (let i = 0; i < keep; i++) out[i] = Math.round(full[i] * 32767);
  return { pcm: out, peak: srcPeak, full };
}

/**
 * The source's envelope, -dB x 2 (0 .. 255) every ENV_STEP samples from `from`: RMS over each step, in dB, a mean over
 * three steps (the closed hat's; the looped sounds' come from flattenLoop).
 */
function envelope(full: Float64Array, from: number): number[] {
  const db: number[] = [];
  for (let i = from; i < full.length; i += ENV_STEP) {
    let e = 0;
    const n = Math.min(ENV_STEP, full.length - i);
    for (let j = 0; j < n; j++) e += full[i + j] ** 2;
    db.push(10 * Math.log10(e / n + 1e-12));
  }
  return db.map((_, i) => {
    const w = db.slice(Math.max(0, i - 1), i + 2);
    return Math.max(0, Math.min(255, Math.round((-2 * w.reduce((a, b) => a + b, 0)) / w.length)));
  });
}

/** Each point's local quadratic fit over [i - h, i + h] (clipped at the ends), its value at i. */
function localQuad(y: ArrayLike<number>, h: number): number[] {
  const out: number[] = [];
  for (let i = 0; i < y.length; i++) {
    // sums of x^k and x^k y over the window (x = step - i), then the fit's value at x = 0
    const lo = Math.max(0, i - h);
    const hi = Math.min(y.length - 1, i + h);
    const sx = [0, 0, 0, 0, 0];
    const sy = [0, 0, 0];
    for (let k = lo; k <= hi; k++) {
      const x = k - i;
      for (let n = 0; n < 5; n++) sx[n] += x ** n;
      for (let n = 0; n < 3; n++) sy[n] += x ** n * y[k];
    }
    const det =
      sx[0] * (sx[2] * sx[4] - sx[3] ** 2) -
      sx[1] * (sx[1] * sx[4] - sx[3] * sx[2]) +
      sx[2] * (sx[1] * sx[3] - sx[2] ** 2);
    out.push(
      det
        ? (sy[0] * (sx[2] * sx[4] - sx[3] ** 2) -
            sx[1] * (sy[1] * sx[4] - sx[3] * sy[2]) +
            sx[2] * (sy[1] * sx[3] - sx[2] * sy[2])) /
            det
        : y[i],
    );
  }
  return out;
}

/* ---- the looped region -------------------------------------------------------------------------------------------
 * A loop replays its region's own level bumps at the loop rate, and a crossfade sums the source's DC at +3 dB. So the
 * source loses its DC (a zero-phase high-pass at 80 Hz), and the region from 15 ms before r0 to the stored part's end
 * is flattened band by band: each band's level divided by its own smooth decay (the ride only above keepBelowHz: its
 * 3.6 Hz shimmer is the 909's). The envelope table is centred on its steps (it was half a step early) and measured on
 * the highs as the engine plays them (linear interpolation at 44.1 kHz); a last trim makes the region's level follow
 * it, so the loop's correction is exact. Zero-phase FFT filters throughout. */

const SR_OUT = 44100;

/** In-place radix-2 FFT (n a power of two); inverse scaled by 1 / n. */
function fft(re: Float64Array, im: Float64Array, inverse: boolean): void {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      [re[i], re[j]] = [re[j], re[i]];
      [im[i], im[j]] = [im[j], im[i]];
    }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const half = len >> 1;
    for (let k = 0; k < half; k++) {
      const a = ((inverse ? 2 : -2) * Math.PI * k) / len;
      const cr = Math.cos(a);
      const ci = Math.sin(a);
      for (let i = k; i < n; i += len) {
        const vr = re[i + half] * cr - im[i + half] * ci;
        const vi = re[i + half] * ci + im[i + half] * cr;
        re[i + half] = re[i] - vr;
        im[i + half] = im[i] - vi;
        re[i] += vr;
        im[i] += vi;
      }
    }
  }
  if (inverse)
    for (let i = 0; i < n; i++) {
      re[i] /= n;
      im[i] /= n;
    }
}

interface Spectrum {
  re: Float64Array;
  im: Float64Array;
  rate: number;
}

function spectrum(x: ArrayLike<number>, rate: number): Spectrum {
  let n = 1;
  while (n < x.length) n <<= 1;
  const re = new Float64Array(n);
  for (let i = 0; i < x.length; i++) re[i] = x[i];
  const im = new Float64Array(n);
  fft(re, im, false);
  return { re, im, rate };
}

/** The signal through a zero-phase filter (a gain by frequency), its first len samples. */
function masked(sp: Spectrum, mask: (hz: number) => number, len: number): Float64Array {
  const n = sp.re.length;
  const re = new Float64Array(n);
  const im = new Float64Array(n);
  for (let k = 0; k < n; k++) {
    const g = mask((Math.min(k, n - k) * sp.rate) / n);
    re[k] = sp.re[k] * g;
    im[k] = sp.im[k] * g;
  }
  fft(re, im, true);
  return re.slice(0, len);
}

const raisedCos = (u: number) => 0.5 - 0.5 * Math.cos(Math.PI * Math.max(0, Math.min(1, u)));
/** A high-pass from fc / 2 (0) to 1.5 fc (1). */
const highPass = (fc: number) => (hz: number) => raisedCos((hz - fc / 2) / fc);
/** Band masks summing to 1: a crossover (raised cosine, 15 % of fc wide, 200 Hz at most) at each split. */
function bandMasks(splits: number[]): ((hz: number) => number)[] {
  const lows = splits.map((fc) => {
    const tw = Math.min(200, fc * 0.15);
    return (hz: number) => 1 - raisedCos((hz - (fc - tw)) / (2 * tw));
  });
  return [
    ...lows.map((lo, i) => (hz: number) => lo(hz) - (i ? lows[i - 1](hz) : 0)),
    (hz: number) => 1 - lows[lows.length - 1](hz),
  ];
}

const maxAbs = (x: ArrayLike<number>) => {
  let m = 0;
  for (let i = 0; i < x.length; i++) m = Math.max(m, Math.abs(x[i]));
  return m;
};

/** The engine plays the samples through a linear interpolation, a sinc² roll-off (-3 dB at 0.32 x the stored rate,
 * -7 dB at the resampler's cutoff): x through its inverse (zero-phase), up to that cutoff (0.95 x Nyquist; above it,
 * the resampler left nothing). Hats +3 dB at 9.4 kHz, +7 at 14.0; cymbals +3 dB at 8.0 kHz, +7 at 12.0. */
function preEmphasis(x: Float64Array, rate: number): Float64Array {
  const pad = new Float64Array(2 * x.length);
  pad.set(x);
  const cut = 0.95 * (rate / 2);
  return masked(
    spectrum(pad, rate),
    (hz) => {
      const u = (Math.PI * Math.min(hz, cut)) / rate;
      return u ? (u / Math.sin(u)) ** 2 : 1;
    },
    x.length,
  );
}

/** numpy.interp: fp at x over the increasing points xp, held at the ends. */
function interp(x: number, xp: ArrayLike<number>, fp: ArrayLike<number>): number {
  if (x <= xp[0]) return fp[0];
  const n = xp.length;
  if (x >= xp[n - 1]) return fp[n - 1];
  let lo = 0;
  let hi = n - 1;
  while (hi - lo > 1) {
    const m = (lo + hi) >> 1;
    if (xp[m] <= x) lo = m;
    else hi = m;
  }
  return fp[lo] + ((fp[hi] - fp[lo]) * (x - xp[lo])) / (xp[hi] - xp[lo]);
}

/** A Hann-weighted RMS (dB) every hop samples, over +-hwMs (the signal mirrored at its ends). */
function hannRmsDb(x: ArrayLike<number>, rate: number, hwMs: number, hop: number): { at: number[]; db: number[] } {
  const hw = Math.max(hop, Math.round(hwMs * 0.001 * rate));
  const w: number[] = [];
  for (let k = 0; k <= 2 * hw; k++) w.push(0.5 - 0.5 * Math.cos((2 * Math.PI * k) / (2 * hw)));
  const sum = w.reduce((a, b) => a + b, 0);
  const n = x.length;
  const at: number[] = [];
  const db: number[] = [];
  for (let c = 0; c < n; c += hop) {
    let p = 0;
    for (let k = 0; k <= 2 * hw; k++) {
      let j = c - hw + k;
      if (j < 0) j = -j;
      if (j >= n) j = 2 * (n - 1) - j;
      p += w[k] * x[j] * x[j];
    }
    at.push(c);
    db.push(10 * Math.log10(p / sum + 1e-18));
  }
  return { at, db };
}

/** x played as the engine plays it at the OP-Z's rate (linear interpolation); idx: where each sample reads x. */
function at44(x: ArrayLike<number>, rate: number, n44: number): { y: Float64Array; idx: Float64Array } {
  const inc = Math.floor((rate * 97391) / 65536);
  const y = new Float64Array(n44);
  const idx = new Float64Array(n44);
  for (let k = 0; k < n44; k++) {
    const p = (k * inc) / 65536;
    const i = Math.max(0, Math.min(x.length - 2, Math.floor(p)));
    const f = p - i;
    y[k] = x[i] * (1 - f) + x[i + 1] * f;
    idx[k] = p;
  }
  return { y, idx };
}

/** The table's level (dB) at each step from env0, centred on it, measured on the highs (> 2 kHz) as played. */
function centredEnvDb(x: ArrayLike<number>, env0: number, rate: number): number[] {
  const { y } = at44(x, rate, Math.floor((x.length * SR_OUT) / rate) - 2);
  const hi = masked(spectrum(y, SR_OUT), highPass(2000), y.length);
  const hw = Math.floor((128 * SR_OUT) / rate);
  const db: number[] = [];
  for (let i = env0; i < x.length; i += ENV_STEP) {
    const c = Math.floor((i * SR_OUT) / rate);
    let e = 0;
    let n = 0;
    for (let j = Math.max(0, c - hw); j < Math.min(hi.length, c + hw); j++, n++) e += hi[j] * hi[j];
    db.push(10 * Math.log10(e / Math.max(1, n) + 1e-12));
  }
  return db;
}

/** The table's curve: a local quadratic fit over 13 steps; with beats, its residual kept under ~7 Hz (a 9-tap
 * binomial), not on the last 6 steps (the steep end). */
function tableCurve(db: number[], beats: boolean): number[] {
  const tr = localQuad(db, 6);
  if (!beats) return tr;
  const k = [1, 8, 28, 56, 70, 56, 28, 8, 1];
  const res = db.map((v, i) => v - tr[i]);
  return tr.map((t, i) => {
    let lp = 0;
    for (let j = 0; j < 9; j++) lp += k[j] * res[Math.max(0, Math.min(res.length - 1, i + j - 4))];
    const taper = i < db.length - 6 ? 1 : (db.length - 1 - i) / 5;
    return t + (lp / 256) * taper;
  });
}

/** The engine's smp_env: the table's level (-dB x 2, Q8) at sample x, linear between its steps. */
function smpEnv(table: number[], env0: number, x: number): number {
  const n = table.length;
  const d = x > env0 ? x - env0 : 0;
  const i = Math.floor(d / ENV_STEP);
  if (i + 1 >= n) return table[n - 1] * 256;
  return table[i] * 256 + (table[i + 1] - table[i]) * (d % ENV_STEP);
}

/** Each band's level over [from, n) divided by its own smooth decay (only above keepBelowHz if given), from 15 ms
 * before `from` in. */
function flattenBands(
  x: ArrayLike<number>,
  n: number,
  rate: number,
  from: number,
  f: { splits: number[]; trendMs: number; keepBelowHz?: number },
): Float64Array {
  const len = Math.min(x.length, n + Math.round(0.06 * rate));
  const sp = spectrum(Array.prototype.slice.call(x, 0, len), rate);
  const w = weight(n, from, rate);
  const hop = 32;
  const hTr = Math.max(3, Math.round((f.trendMs * 0.001 * rate) / hop / 2));
  const out = new Float64Array(n);
  for (const mask of bandMasks(f.splits)) {
    const xb = masked(sp, mask, len);
    const { at, db } = hannRmsDb(xb, rate, 6, hop);
    const tr = localQuad(db, hTr);
    let dev = db.map((v, i) => v - tr[i]);
    if (f.keepBelowHz) {
      const wk = Math.max(3, Math.round((0.95 * rate) / f.keepBelowHz / hop) | 1);
      const kw: number[] = [];
      for (let j = 1; j <= wk; j++) kw.push(0.5 - 0.5 * Math.cos((2 * Math.PI * j) / (wk + 1)));
      const ks = kw.reduce((a, b) => a + b, 0);
      const h = wk >> 1;
      dev = dev.map((v, i) => {
        let slow = 0;
        for (let j = 0; j < wk; j++) slow += kw[j] * dev[Math.max(0, Math.min(dev.length - 1, i + j - h))];
        return v - slow / ks;
      });
    }
    for (let i = 0; i < n; i++) {
      const c = Math.max(-6, Math.min(6, -w[i] * interp(i, at, dev)));
      out[i] += xb[i] * 10 ** (c / 20);
    }
  }
  return out;
}

/** 0 before `from` - 15 ms, a raised-cosine ramp to 1 at `from`. */
function weight(n: number, from: number, rate: number): Float64Array {
  const ramp = Math.floor(0.015 * rate);
  const w = new Float64Array(n);
  for (let i = 0; i < n; i++)
    w[i] =
      i >= from ? 1 : from > ramp && i >= from - ramp ? 0.5 - 0.5 * Math.cos((Math.PI * (i - from + ramp)) / ramp) : 0;
  return w;
}

/** The stored part flattened from r0 and trimmed to its envelope table, and the table (-dB x 2 from env0). */
function flattenLoop(
  full: Float64Array,
  n: number,
  rate: number,
  r0: number,
  env0: number,
  f: { splits: number[]; trendMs: number; keepBelowHz?: number },
): { out: Float64Array; table: number[] } {
  const out = flattenBands(full, n, rate, r0, f);
  const all = new Float64Array(full.length);
  all.set(out);
  all.set(full.subarray(n), n);
  const table = tableCurve(centredEnvDb(all, env0, rate), f.keepBelowHz !== undefined).map((v) =>
    Math.max(0, Math.min(255, Math.round(-2 * v))),
  );
  // the region's level, as played, trimmed onto the table's curve
  const { y, idx } = at44(out, rate, Math.floor(((n - 2) * 65536) / Math.floor((rate * 97391) / 65536)));
  const { at, db } = hannRmsDb(masked(spectrum(y, SR_OUT), highPass(2000), y.length), SR_OUT, 5, 32);
  const where = at.map((c) => idx[c]);
  const eAt = Array.from({ length: n }, (_, i) => interp(i, where, db));
  const eTab = Array.from({ length: n }, (_, i) => -smpEnv(table, env0, i) / 512);
  const d = eAt
    .slice(r0)
    .map((v, i) => v - eTab[r0 + i])
    .sort((a, b) => a - b);
  const off = d[d.length >> 1];
  const w = weight(n, r0, rate);
  for (let i = 0; i < n; i++) out[i] *= 10 ** ((-w[i] * Math.max(-3, Math.min(3, eAt[i] - eTab[i] - off))) / 20);
  return { out, table };
}

/** The first block (past the first eighth) whose level, a mean over 5 blocks, is under `below` dB of the loudest
 * block's: the 3-bit codes start there (the block count if none). */
function quietFrom(x: Int16Array, below: number | undefined): number {
  const n = x.length / BLOCK;
  if (below === undefined) return n;
  const db: number[] = [];
  for (let b = 0; b < n; b++) {
    let e = 0;
    for (let j = 0; j < BLOCK; j++) e += x[b * BLOCK + j] ** 2;
    db.push(10 * Math.log10(e / BLOCK + 1e-9));
  }
  const top = Math.max(...db);
  for (let b = n >> 3; b < n; b++) {
    const w = db.slice(Math.max(0, b - 2), b + 3);
    if (w.reduce((a, v) => a + v, 0) / w.length - top < below) return b;
  }
  return n;
}

/** Codes one sound: per block the scale with the least squared error, each sample its nearest level; 4-bit codes (low
 * nibble first) up to block `from3`, then 3-bit ones (32 x 3 bits, the lowest first, in 12 bytes). */
function encode(
  x: Int16Array,
  from3: number,
): { bytes: number[]; err: number; sig: number; err3: number; sig3: number } {
  const bytes: number[] = [];
  let err = 0;
  let sig = 0;
  let err3 = 0;
  let sig3 = 0;
  for (let b = 0; b < x.length; b += BLOCK) {
    const three = b / BLOCK >= from3;
    const levels = three ? LEVELS3 : LEVELS;
    let peak = 0;
    for (let j = 0; j < BLOCK; j++) peak = Math.max(peak, Math.abs(x[b + j]));
    let best = { e: Number.POSITIVE_INFINITY, s: 0, codes: [] as number[] };
    for (let s = 0; s < 128; s++) {
      if (decode(levels, levels.length - 1, s) < peak * 0.5 && s < 127) continue;
      let e = 0;
      const codes: number[] = [];
      for (let j = 0; j < BLOCK; j++) {
        let c = 0;
        let ce = Number.POSITIVE_INFINITY;
        for (let k = 0; k < levels.length; k++) {
          const d = decode(levels, k, s) - x[b + j];
          if (d * d < ce) {
            ce = d * d;
            c = k;
          }
        }
        e += ce;
        codes.push(c);
        if (e >= best.e) break;
      }
      if (e < best.e) best = { e, s, codes };
    }
    bytes.push(best.s);
    if (three) {
      const packed = new Array<number>(BLOCK3_BYTES - 1).fill(0);
      for (let j = 0; j < BLOCK; j++) {
        const bit = j * 3;
        packed[bit >> 3] |= (best.codes[j] << (bit & 7)) & 255;
        if ((bit & 7) > 5) packed[(bit >> 3) + 1] |= best.codes[j] >> (8 - (bit & 7));
      }
      bytes.push(...packed);
    } else {
      for (let j = 0; j < BLOCK; j += 2) bytes.push(best.codes[j] | (best.codes[j + 1] << 4));
    }
    let e = 0;
    for (let j = 0; j < BLOCK; j++) e += x[b + j] * x[b + j];
    err += best.e;
    sig += e;
    if (three) {
      err3 += best.e;
      sig3 += e;
    }
  }
  return { bytes, err, sig, err3, sig3 };
}

function rows(values: number[], perRow: number, fmt: (v: number) => string): string {
  const out: string[] = [];
  for (let i = 0; i < values.length; i += perRow)
    out.push(
      `    ${values
        .slice(i, i + perRow)
        .map(fmt)
        .join(", ")},`,
    );
  return out.join("\n");
}

function main(): void {
  const args = process.argv.slice(2);
  const source = args.find((a) => !a.startsWith("--"));
  if (!source) {
    console.error("usage: node engines/nioh/tools/pack-samples.ts <folder> [--check]");
    process.exit(2);
  }
  const src = readSource(source);
  const data: number[] = [];
  const env: number[] = [];
  const index: string[] = [];
  for (const s of SOUNDS) {
    const raw = src.get(s.file);
    if (!raw) throw new Error(`${source}: no ${s.file}`);
    let { pcm: x, peak, full } = prepare(s, raw);
    {
      // the interpolation's roll-off undone (renormalised: the gain follows, the 909's level kept)
      const e = preEmphasis(full, s.rate);
      const g = maxAbs(e);
      peak *= g / maxAbs(full);
      full = e.map((v) => (v / g) * PEAK);
      const keep = Math.min(full.length, Math.round(s.seconds * s.rate));
      x = new Int16Array(x.length);
      for (let i = 0; i < keep; i++) x[i] = Math.round(full[i] * 32767);
    }
    const r0 = Math.round(s.r0 * s.rate);
    const r1 = Math.round(s.r1 * s.rate);
    const env0 = Math.floor(r0 / ENV_STEP) * ENV_STEP;
    let table: number[];
    if (s.flatten) {
      // no DC (renormalised: the gain follows), then the looped region flattened and its table
      const hp = masked(spectrum(full, s.rate), highPass(80), full.length);
      const g = maxAbs(hp);
      peak *= g / maxAbs(full);
      full = hp.map((v) => (v / g) * PEAK);
      const r = flattenLoop(full, x.length, s.rate, r0, env0, s.flatten);
      table = r.table;
      x = Int16Array.from(r.out, (v) => Math.max(-32768, Math.min(32767, Math.round(v * 32767))));
    } else {
      table = envelope(full, env0);
    }
    const from3 = quietFrom(x, s.bits3Below);
    const { bytes, err, sig, err3, sig3 } = encode(x, from3);
    const gain = Math.min(32767, Math.round((peak / PEAK) * 16384));
    const blocks = x.length / BLOCK;
    index.push(
      `    { ${data.length}, ${blocks}, ${s.rate}, ${gain}, ${Math.round((s.xfade ?? XFADE_S) * s.rate)}, ${r0}, ${r1}, ` +
        `${full.length}, ${env0}, ${env.length}, ${from3} },   /* ${s.id}: ${(x.length / s.rate).toFixed(3)} of ` +
        `${(full.length / s.rate).toFixed(3)} s, peak ${peak.toFixed(3)} */`,
    );
    data.push(...bytes);
    env.push(...table);
    const db = (a: number, b: number) => (10 * Math.log10(a / b)).toFixed(1);
    console.log(
      `${s.id.padEnd(6)} ${raw.rate} Hz ${(raw.data.length / raw.rate).toFixed(3)} s -> ${s.rate} Hz ${x.length} samples, ` +
        `${bytes.length} bytes, SNR ${db(sig, err)} dB, envelope ${table.length} steps` +
        (from3 < blocks
          ? `; 3-bit from ${((from3 * BLOCK) / s.rate).toFixed(3)} s (${blocks - from3} blocks, SNR ${db(sig3, err3)} dB)`
          : ""),
    );
  }
  data.push(0); // the decoder reads a 3-bit code's two bytes: the last one's second
  console.log(`total ${data.length + env.length} bytes`);
  if (args.includes("--check")) return;
  const header = `/*
 * nioh's cymbal samples: TR-909 closed hat, open hat, crash and ride. Generated by tools/pack-samples.ts: do not
 * edit. Blocks of ${BLOCK} samples in ${BLOCK_BYTES} bytes: a scale index s (0.75 dB apart: e = 127 - s, the scale is
 * s_smp_mant[e & 7] >> (e >> 3)), then ${BLOCK} 4-bit codes, low nibble first, into s_smp_level. From each sound's
 * block b3 on, ${BLOCK3_BYTES} bytes: the scale, then ${BLOCK} 3-bit codes (bits 3j to 3j + 2, the lowest bit first)
 * into s_smp_level3. A sample = level x scale >> 15 (Q15). The tails past the stored part are loops, at the levels of
 * s_smp_env.
 */
#ifndef NIOH_SAMPLES_H
#define NIOH_SAMPLES_H

#include <stdint.h>

enum { ${SOUNDS.map((s) => `SMP_${s.id}`).join(", ")}, SMP_COUNT };
#define SMP_BLOCK ${BLOCK}
#define SMP_BLOCK_BYTES ${BLOCK_BYTES}
#define SMP_BLOCK3_BYTES ${BLOCK3_BYTES}

typedef struct SmpInfo {
    uint16_t first;    /* the sound's first byte in s_smp_data */
    uint16_t blocks;   /* its stored length, in blocks */
    uint16_t rate;     /* Hz */
    int16_t gain;      /* back to the source's level, halved (its peak / ${PEAK} / 2), Q15 */
    uint16_t xfade;    /* the loop's crossfade, samples */
    uint16_t r0, r1;   /* the loop's restart range, samples */
    uint16_t end;      /* the source's length, samples (at the stored rate) */
    uint16_t env0;     /* the sample s_smp_env's first step stands for */
    uint16_t envi;     /* the sound's first step in s_smp_env */
    uint16_t b3;       /* its first block of 3-bit codes (blocks: none) */
} SmpInfo;

#define SMP_ENV_STEP ${ENV_STEP}

static const SmpInfo s_smp_info[SMP_COUNT] = {
${index.join("\n")}
};

static const int16_t s_smp_level[16] = {
${rows(LEVELS, 8, (v) => String(v))}
};

static const int16_t s_smp_level3[8] = {
${rows(LEVELS3, 8, (v) => String(v))}
};

static const int16_t s_smp_mant[8] = {
${rows(MANT, 8, (v) => String(v))}
};

/* the sources' envelopes, -dB x 2 every SMP_ENV_STEP samples from each sound's env0 */
static const uint8_t s_smp_env[${env.length}] = {
${rows(env, 24, (v) => String(v))}
};

static const uint8_t s_smp_data[${data.length}] = {
${rows(data, 24, (v) => `0x${v.toString(16).padStart(2, "0")}`)}
};

#endif
`;
  const out = join(dirname(fileURLToPath(import.meta.url)), "..", "samples.h");
  writeFileSync(out, header);
  console.log(`wrote ${out}`);
}

main();
