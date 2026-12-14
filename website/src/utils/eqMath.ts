export interface EqBand {
  id: 'lowShelf' | 'mid1' | 'mid2' | 'highShelf';
  label: 'L' | '1' | '2' | 'H';
  freqHz: number;
  gainDb: number;
  q: number;
  minHz: number;
  maxHz: number;
  color: string;
}

export interface ConsoleScenePreset {
  id: 'talk' | 'pop' | 'clean' | 'dry';
  hpfHz: number;
  eqEnabled: boolean;
  gateEnabled: boolean;
  compEnabled: boolean;
  deEsserEnabled: boolean;
  reverbEnabled: boolean;
  delayEnabled: boolean;
  duckingEnabled: boolean;
  micFaderDb: number;
  bgmFaderDb: number;
  fxFaderDb: number;
  bands: [EqBand, EqBand, EqBand, EqBand];
}

export const EQ_BAND_LIMITS: [
  { minHz: 40; maxHz: 400 },
  { minHz: 200; maxHz: 2500 },
  { minHz: 1000; maxHz: 8000 },
  { minHz: 4000; maxHz: 18000 },
] = [
  { minHz: 40, maxHz: 400 },
  { minHz: 200, maxHz: 2500 },
  { minHz: 1000, maxHz: 8000 },
  { minHz: 4000, maxHz: 18000 },
];

export const EQ_MIN_GAIN_DB = -15;
export const EQ_MAX_GAIN_DB = 15;

const BUTTERWORTH_Q = Math.SQRT1_2;

const BAND_COLORS = {
  lowShelf: '#f59e0b',
  mid1: '#38bdf8',
  mid2: '#a78bfa',
  highShelf: '#10b981',
} as const;

function buildBands(
  lowShelf: { freqHz: number; gainDb: number; q: number },
  mid1: { freqHz: number; gainDb: number; q: number },
  mid2: { freqHz: number; gainDb: number; q: number },
  highShelf: { freqHz: number; gainDb: number; q: number }
): [EqBand, EqBand, EqBand, EqBand] {
  return [
    {
      id: 'lowShelf',
      label: 'L',
      freqHz: lowShelf.freqHz,
      gainDb: lowShelf.gainDb,
      q: lowShelf.q,
      minHz: EQ_BAND_LIMITS[0].minHz,
      maxHz: EQ_BAND_LIMITS[0].maxHz,
      color: BAND_COLORS.lowShelf,
    },
    {
      id: 'mid1',
      label: '1',
      freqHz: mid1.freqHz,
      gainDb: mid1.gainDb,
      q: mid1.q,
      minHz: EQ_BAND_LIMITS[1].minHz,
      maxHz: EQ_BAND_LIMITS[1].maxHz,
      color: BAND_COLORS.mid1,
    },
    {
      id: 'mid2',
      label: '2',
      freqHz: mid2.freqHz,
      gainDb: mid2.gainDb,
      q: mid2.q,
      minHz: EQ_BAND_LIMITS[2].minHz,
      maxHz: EQ_BAND_LIMITS[2].maxHz,
      color: BAND_COLORS.mid2,
    },
    {
      id: 'highShelf',
      label: 'H',
      freqHz: highShelf.freqHz,
      gainDb: highShelf.gainDb,
      q: highShelf.q,
      minHz: EQ_BAND_LIMITS[3].minHz,
      maxHz: EQ_BAND_LIMITS[3].maxHz,
      color: BAND_COLORS.highShelf,
    },
  ];
}

/**
 * Mirrors desktop factory presets from `src/state/SceneManager.cpp`:
 * - talk  = 直播聊天 (factory-live-chat)
 * - pop   = 流行唱歌 (factory-pop-singing)
 * - clean = 清唱录制 (factory-acapella-record)
 * - dry   = 纯干声   (factory-dry-vocal)
 */
export const CONSOLE_PRESETS: Record<ConsoleScenePreset['id'], ConsoleScenePreset> = {
  talk: {
    id: 'talk',
    hpfHz: 90,
    eqEnabled: true,
    gateEnabled: true,
    compEnabled: true,
    deEsserEnabled: true,
    reverbEnabled: false,
    delayEnabled: false,
    duckingEnabled: true,
    micFaderDb: 0,
    bgmFaderDb: -6,
    fxFaderDb: -60,
    bands: buildBands(
      { freqHz: 120, gainDb: -1.0, q: 0.707 },
      { freqHz: 500, gainDb: -1.0, q: 1.2 },
      { freqHz: 3000, gainDb: 2.0, q: 1.0 },
      { freqHz: 10000, gainDb: 1.0, q: 0.707 }
    ),
  },
  pop: {
    id: 'pop',
    hpfHz: 85,
    eqEnabled: true,
    gateEnabled: true,
    compEnabled: true,
    deEsserEnabled: true,
    reverbEnabled: true,
    delayEnabled: true,
    duckingEnabled: false,
    micFaderDb: 0,
    bgmFaderDb: -2,
    fxFaderDb: 0,
    bands: buildBands(
      { freqHz: 120, gainDb: 1.0, q: 0.707 },
      { freqHz: 450, gainDb: -1.5, q: 1.3 },
      { freqHz: 3200, gainDb: 2.5, q: 1.0 },
      { freqHz: 10500, gainDb: 2.0, q: 0.707 }
    ),
  },
  clean: {
    id: 'clean',
    hpfHz: 80,
    eqEnabled: true,
    gateEnabled: true,
    compEnabled: true,
    deEsserEnabled: true,
    reverbEnabled: true,
    delayEnabled: false,
    duckingEnabled: false,
    micFaderDb: 0,
    bgmFaderDb: -60,
    fxFaderDb: -12,
    bands: buildBands(
      { freqHz: 120, gainDb: 0.5, q: 0.707 },
      { freqHz: 800, gainDb: 0.0, q: 1.0 },
      { freqHz: 3000, gainDb: 1.0, q: 1.0 },
      { freqHz: 10000, gainDb: 1.5, q: 0.707 }
    ),
  },
  dry: {
    id: 'dry',
    hpfHz: 20,
    eqEnabled: false,
    gateEnabled: false,
    compEnabled: false,
    deEsserEnabled: false,
    reverbEnabled: false,
    delayEnabled: false,
    duckingEnabled: false,
    micFaderDb: 0,
    bgmFaderDb: -60,
    fxFaderDb: -60,
    bands: buildBands(
      { freqHz: 120, gainDb: 0.0, q: 0.707 },
      { freqHz: 800, gainDb: 0.0, q: 1.0 },
      { freqHz: 3000, gainDb: 0.0, q: 1.0 },
      { freqHz: 10000, gainDb: 0.0, q: 0.707 }
    ),
  },
};

interface BiquadCoeffs {
  b0: number;
  b1: number;
  b2: number;
  a1: number;
  a2: number;
}

function sanitizeFinite(value: number, fallback: number): number {
  return Number.isFinite(value) ? value : fallback;
}

function clamp(value: number, min: number, max: number): number {
  return Math.min(max, Math.max(min, value));
}

function clampFilterFreq(freqHz: number, sampleRate: number): number {
  const maxFreq = Math.max(20, sampleRate * 0.45);
  return clamp(sanitizeFinite(freqHz, 1000), 10, maxFreq);
}

function clampQ(q: number): number {
  return clamp(sanitizeFinite(q, BUTTERWORTH_Q), 0.1, 20);
}

function clampFilterGainDb(gainDb: number): number {
  return clamp(sanitizeFinite(gainDb, 0), -36, 36);
}

function makeHighPassCoeffs(sampleRate: number, freqHz: number, q: number): BiquadCoeffs {
  const fc = clampFilterFreq(freqHz, sampleRate);
  const safeQ = clampQ(q);
  const w0 = (2 * Math.PI * fc) / sampleRate;
  const cosW0 = Math.cos(w0);
  const sinW0 = Math.sin(w0);
  const alpha = sinW0 / (2 * safeQ);

  const b0 = (1 + cosW0) * 0.5;
  const b1 = -(1 + cosW0);
  const b2 = (1 + cosW0) * 0.5;
  const a0 = 1 + alpha;
  const a1 = -2 * cosW0;
  const a2 = 1 - alpha;
  const invA0 = 1 / a0;

  return {
    b0: b0 * invA0,
    b1: b1 * invA0,
    b2: b2 * invA0,
    a1: a1 * invA0,
    a2: a2 * invA0,
  };
}

function makeLowShelfCoeffs(
  sampleRate: number,
  freqHz: number,
  gainDb: number,
  q: number
): BiquadCoeffs | null {
  const g = clampFilterGainDb(gainDb);
  if (Math.abs(g) < 1e-3) {
    return null;
  }

  const fc = clampFilterFreq(freqHz, sampleRate);
  const safeQ = clampQ(q);
  const a = Math.pow(10, g / 40);
  const w0 = (2 * Math.PI * fc) / sampleRate;
  const cosW0 = Math.cos(w0);
  const sinW0 = Math.sin(w0);
  const alpha = sinW0 / (2 * safeQ);
  const twoSqrtAAlpha = 2 * Math.sqrt(a) * alpha;

  const b0 = a * (a + 1 - (a - 1) * cosW0 + twoSqrtAAlpha);
  const b1 = 2 * a * (a - 1 - (a + 1) * cosW0);
  const b2 = a * (a + 1 - (a - 1) * cosW0 - twoSqrtAAlpha);
  const a0 = a + 1 + (a - 1) * cosW0 + twoSqrtAAlpha;
  const a1 = -2 * (a - 1 + (a + 1) * cosW0);
  const a2 = a + 1 + (a - 1) * cosW0 - twoSqrtAAlpha;
  const invA0 = 1 / a0;

  return {
    b0: b0 * invA0,
    b1: b1 * invA0,
    b2: b2 * invA0,
    a1: a1 * invA0,
    a2: a2 * invA0,
  };
}

function makePeakCoeffs(
  sampleRate: number,
  freqHz: number,
  gainDb: number,
  q: number
): BiquadCoeffs | null {
  const g = clampFilterGainDb(gainDb);
  if (Math.abs(g) < 1e-3) {
    return null;
  }

  const fc = clampFilterFreq(freqHz, sampleRate);
  const safeQ = clampQ(q);
  const a = Math.pow(10, g / 40);
  const w0 = (2 * Math.PI * fc) / sampleRate;
  const cosW0 = Math.cos(w0);
  const sinW0 = Math.sin(w0);
  const alpha = sinW0 / (2 * safeQ);

  const b0 = 1 + alpha * a;
  const b1 = -2 * cosW0;
  const b2 = 1 - alpha * a;
  const a0 = 1 + alpha / a;
  const a1 = -2 * cosW0;
  const a2 = 1 - alpha / a;
  const invA0 = 1 / a0;

  return {
    b0: b0 * invA0,
    b1: b1 * invA0,
    b2: b2 * invA0,
    a1: a1 * invA0,
    a2: a2 * invA0,
  };
}

function makeHighShelfCoeffs(
  sampleRate: number,
  freqHz: number,
  gainDb: number,
  q: number
): BiquadCoeffs | null {
  const g = clampFilterGainDb(gainDb);
  if (Math.abs(g) < 1e-3) {
    return null;
  }

  const fc = clampFilterFreq(freqHz, sampleRate);
  const safeQ = clampQ(q);
  const a = Math.pow(10, g / 40);
  const w0 = (2 * Math.PI * fc) / sampleRate;
  const cosW0 = Math.cos(w0);
  const sinW0 = Math.sin(w0);
  const alpha = sinW0 / (2 * safeQ);
  const twoSqrtAAlpha = 2 * Math.sqrt(a) * alpha;

  const b0 = a * (a + 1 + (a - 1) * cosW0 + twoSqrtAAlpha);
  const b1 = -2 * a * (a - 1 + (a + 1) * cosW0);
  const b2 = a * (a + 1 + (a - 1) * cosW0 - twoSqrtAAlpha);
  const a0 = a + 1 - (a - 1) * cosW0 + twoSqrtAAlpha;
  const a1 = 2 * (a - 1 - (a + 1) * cosW0);
  const a2 = a + 1 - (a - 1) * cosW0 - twoSqrtAAlpha;
  const invA0 = 1 / a0;

  return {
    b0: b0 * invA0,
    b1: b1 * invA0,
    b2: b2 * invA0,
    a1: a1 * invA0,
    a2: a2 * invA0,
  };
}

function evalBiquadMagnitudeSquared(
  coeffs: BiquadCoeffs,
  cosW: number,
  sinW: number,
  cos2W: number,
  sin2W: number
): number {
  const numRe = coeffs.b0 + coeffs.b1 * cosW + coeffs.b2 * cos2W;
  const numIm = -(coeffs.b1 * sinW + coeffs.b2 * sin2W);
  const denRe = 1 + coeffs.a1 * cosW + coeffs.a2 * cos2W;
  const denIm = -(coeffs.a1 * sinW + coeffs.a2 * sin2W);

  const denSq = denRe * denRe + denIm * denIm;
  if (!Number.isFinite(denSq) || denSq <= 1e-24) {
    return 1;
  }

  const magSq = (numRe * numRe + numIm * numIm) / denSq;
  return Number.isFinite(magSq) && magSq >= 0 ? magSq : 1;
}

/**
 * Evaluates the composite RBJ Audio EQ Cookbook magnitude response |H(e^{jw})| in dB
 * for VoxRack's 2nd-order Butterworth HPF + 4-band Parametric EQ cascade.
 */
export function computeEqResponseDb(
  freqHz: number,
  hpfHz: number,
  bands: readonly EqBand[],
  sampleRate = 48000
): number {
  const safeSampleRate =
    Number.isFinite(sampleRate) && sampleRate >= 8000 ? sampleRate : 48000;
  const evalFreq = clamp(sanitizeFinite(freqHz, 1000), 10, safeSampleRate * 0.48);
  const w = (2 * Math.PI * evalFreq) / safeSampleRate;
  const cosW = Math.cos(w);
  const sinW = Math.sin(w);
  const cos2W = Math.cos(2 * w);
  const sin2W = Math.sin(2 * w);

  let totalMagSq = 1;

  const safeHpfHz = sanitizeFinite(hpfHz, 20);
  if (safeHpfHz > 0) {
    const hpfCoeffs = makeHighPassCoeffs(safeSampleRate, safeHpfHz, BUTTERWORTH_Q);
    totalMagSq *= evalBiquadMagnitudeSquared(hpfCoeffs, cosW, sinW, cos2W, sin2W);
  }

  for (const band of bands) {
    let coeffs: BiquadCoeffs | null = null;
    if (band.id === 'lowShelf') {
      coeffs = makeLowShelfCoeffs(safeSampleRate, band.freqHz, band.gainDb, band.q);
    } else if (band.id === 'highShelf') {
      coeffs = makeHighShelfCoeffs(safeSampleRate, band.freqHz, band.gainDb, band.q);
    } else {
      coeffs = makePeakCoeffs(safeSampleRate, band.freqHz, band.gainDb, band.q);
    }

    if (coeffs !== null) {
      totalMagSq *= evalBiquadMagnitudeSquared(coeffs, cosW, sinW, cos2W, sin2W);
    }
  }

  const db = 10 * Math.log10(Math.max(totalMagSq, 1e-18));
  return Number.isFinite(db) ? db : 0;
}

const BAND_LIMITS_BY_ID: Record<EqBand['id'], { minHz: number; maxHz: number }> = {
  lowShelf: EQ_BAND_LIMITS[0],
  mid1: EQ_BAND_LIMITS[1],
  mid2: EQ_BAND_LIMITS[2],
  highShelf: EQ_BAND_LIMITS[3],
};

export function clampBandUpdate(band: EqBand, freqHz: number, gainDb: number): EqBand {
  const defaultLimits = BAND_LIMITS_BY_ID[band.id];
  const minHz = Number.isFinite(band.minHz) ? band.minHz : defaultLimits.minHz;
  const maxHz = Number.isFinite(band.maxHz) && band.maxHz >= minHz ? band.maxHz : defaultLimits.maxHz;

  const nextFreqHz = clamp(sanitizeFinite(freqHz, band.freqHz), minHz, maxHz);
  const nextGainDb = clamp(sanitizeFinite(gainDb, band.gainDb), EQ_MIN_GAIN_DB, EQ_MAX_GAIN_DB);

  return {
    ...band,
    freqHz: nextFreqHz,
    gainDb: nextGainDb,
  };
}
