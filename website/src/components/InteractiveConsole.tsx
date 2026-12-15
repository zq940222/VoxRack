import React, { useCallback, useEffect, useId, useMemo, useRef, useState } from 'react';
import type { PreviewSettings } from '../utils/preview';
import { RotateCcw, ShieldCheck, Volume2, VolumeX } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import {
  CONSOLE_PRESETS,
  EQ_MAX_GAIN_DB,
  EQ_MIN_GAIN_DB,
  clampBandUpdate,
  computeEqResponseDb,
  type ConsoleScenePreset,
  type EqBand,
} from '../utils/eqMath';

const SVG_WIDTH = 680;
const SVG_HEIGHT = 200;
const PLOT = {
  left: 38,
  right: 656,
  top: 18,
  bottom: 174,
} as const;

const PLOT_WIDTH = PLOT.right - PLOT.left;
const PLOT_HEIGHT = PLOT.bottom - PLOT.top;

const FREQ_GRID_LINES = [50, 100, 200, 500, 1000, 2000, 5000, 10000] as const;
const DB_GRID_LINES = [12, 6, 0, -6, -12] as const;
const METER_SEGMENTS = 12;

type SceneId = ConsoleScenePreset['id'];
const SCENE_ORDER: readonly SceneId[] = ['talk', 'pop', 'clean', 'dry'];

interface ConsoleModulesState {
  gateEnabled: boolean;
  eqEnabled: boolean;
  compEnabled: boolean;
  deEsserEnabled: boolean;
  reverbEnabled: boolean;
  delayEnabled: boolean;
  duckingEnabled: boolean;
}

interface ConsoleFadersState {
  micFaderDb: number;
  bgmFaderDb: number;
  fxFaderDb: number;
}

function cloneBands(bands: readonly EqBand[]): [EqBand, EqBand, EqBand, EqBand] {
  return [
    { ...bands[0] },
    { ...bands[1] },
    { ...bands[2] },
    { ...bands[3] },
  ];
}

function clampFinite(value: number, min: number, max: number, fallback: number): number {
  const safe = Number.isFinite(value) ? value : fallback;
  return Math.min(max, Math.max(min, safe));
}

function freqToX(freqHz: number): number {
  const clamped = clampFinite(freqHz, 20, 20000, 1000);
  const norm = Math.log10(clamped / 20) / 3;
  return PLOT.left + norm * PLOT_WIDTH;
}

function xToFreq(svgX: number): number {
  const norm = clampFinite((svgX - PLOT.left) / PLOT_WIDTH, 0, 1, 0.5);
  return 20 * Math.pow(10, norm * 3);
}

function dbToY(db: number): number {
  const clamped = clampFinite(db, EQ_MIN_GAIN_DB, EQ_MAX_GAIN_DB, 0);
  const norm = (EQ_MAX_GAIN_DB - clamped) / (EQ_MAX_GAIN_DB - EQ_MIN_GAIN_DB);
  return PLOT.top + norm * PLOT_HEIGHT;
}

function yToDb(svgY: number): number {
  const norm = clampFinite((svgY - PLOT.top) / PLOT_HEIGHT, 0, 1, 0.5);
  return EQ_MAX_GAIN_DB - norm * (EQ_MAX_GAIN_DB - EQ_MIN_GAIN_DB);
}

function clientToSvgPoint(
  svg: SVGSVGElement,
  clientX: number,
  clientY: number
): { x: number; y: number } {
  const rect = svg.getBoundingClientRect();
  const width = Number.isFinite(rect.width) && rect.width > 0 ? rect.width : SVG_WIDTH;
  const height = Number.isFinite(rect.height) && rect.height > 0 ? rect.height : SVG_HEIGHT;
  const left = Number.isFinite(rect.left) ? rect.left : 0;
  const top = Number.isFinite(rect.top) ? rect.top : 0;
  const safeClientX = Number.isFinite(clientX) ? clientX : left;
  const safeClientY = Number.isFinite(clientY) ? clientY : top;

  return {
    x: ((safeClientX - left) / width) * SVG_WIDTH,
    y: ((safeClientY - top) / height) * SVG_HEIGHT,
  };
}

function formatDb(db: number): string {
  if (db <= -59.5) {
    return '-∞ dB';
  }
  const rounded = Math.abs(db) < 0.05 ? 0 : db;
  return `${rounded >= 0 ? '+' : ''}${rounded.toFixed(1)} dB`;
}

function faderDbToPercent(db: number): number {
  const clamped = clampFinite(db, -60, 6, 0);
  return ((clamped + 60) / 66) * 100;
}

function combineSignalDb(levelsDb: readonly number[]): number {
  let powerSum = 0;
  for (const db of levelsDb) {
    if (db > -59) {
      powerSum += Math.pow(10, db / 10);
    }
  }
  if (powerSum <= 1e-6) {
    return -60;
  }
  return clampFinite(10 * Math.log10(powerSum), -60, -1.0, -60);
}

interface SegmentedMeterProps {
  levelDb: number;
  accent: 'cyan' | 'emerald' | 'violet' | 'amber';
  compact?: boolean;
}

function SegmentedMeter({ levelDb, accent, compact = false }: SegmentedMeterProps): React.JSX.Element {
  const activeCount = Math.round(
    (clampFinite(levelDb, -60, 0, -60) + 60) / 60 * METER_SEGMENTS
  );

  const baseLitClass =
    accent === 'cyan'
      ? 'bg-sky-400 shadow-[0_0_6px_rgba(56,189,248,0.75)]'
      : accent === 'emerald'
        ? 'bg-emerald-400 shadow-[0_0_6px_rgba(16,185,129,0.75)]'
        : accent === 'violet'
          ? 'bg-violet-400 shadow-[0_0_6px_rgba(167,139,250,0.75)]'
          : 'bg-emerald-400 shadow-[0_0_6px_rgba(16,185,129,0.7)]';

  return (
    <div
      className={`flex flex-col-reverse gap-[2px] rounded bg-[#05070b] p-1 border border-white/[0.06] ${
        compact ? 'w-2.5 h-24' : 'w-3 h-28'
      }`}
      aria-hidden="true"
    >
      {Array.from({ length: METER_SEGMENTS }, (_, idx) => {
        const isLit = idx < activeCount;
        let litColor = baseLitClass;
        if (idx >= METER_SEGMENTS - 2) {
          litColor = 'bg-rose-500 shadow-[0_0_7px_rgba(244,63,94,0.85)]';
        } else if (idx >= METER_SEGMENTS - 4) {
          litColor = 'bg-amber-400 shadow-[0_0_6px_rgba(245,158,11,0.8)]';
        }

        return (
          <span
            key={idx}
            className={`flex-1 rounded-[1px] transition-colors duration-75 ${
              isLit ? litColor : 'bg-white/[0.06]'
            }`}
          />
        );
      })}
    </div>
  );
}

interface VerticalHardwareFaderProps {
  label: string;
  valueDb: number;
  accentHex: string;
  onChangeDb: (nextDb: number) => void;
}

function VerticalHardwareFader({
  label,
  valueDb,
  accentHex,
  onChangeDb,
}: VerticalHardwareFaderProps): React.JSX.Element {
  const trackRef = useRef<HTMLDivElement | null>(null);
  const draggingRef = useRef(false);
  const percent = faderDbToPercent(valueDb);

  const updateFromClientY = useCallback(
    (clientY: number) => {
      const track = trackRef.current;
      if (!track) {
        return;
      }
      const rect = track.getBoundingClientRect();
      const height = Number.isFinite(rect.height) && rect.height > 0 ? rect.height : 112;
      const top = Number.isFinite(rect.top) ? rect.top : 0;
      const ratio = clampFinite(1 - (clientY - top) / height, 0, 1, 0.9);
      const rawDb = -60 + ratio * 66;
      const snapped = Math.round(rawDb * 2) / 2;
      onChangeDb(clampFinite(snapped, -60, 6, 0));
    },
    [onChangeDb]
  );

  return (
    <div
      ref={trackRef}
      role="slider"
      tabIndex={0}
      aria-label={`${label} fader`}
      aria-valuemin={-60}
      aria-valuemax={6}
      aria-valuenow={valueDb}
      aria-valuetext={formatDb(valueDb)}
      onPointerDown={(e) => {
        e.preventDefault();
        draggingRef.current = true;
        e.currentTarget.setPointerCapture?.(e.pointerId);
        updateFromClientY(e.clientY);
      }}
      onPointerMove={(e) => {
        if (!draggingRef.current) {
          return;
        }
        updateFromClientY(e.clientY);
      }}
      onPointerUp={(e) => {
        draggingRef.current = false;
        if (e.currentTarget.hasPointerCapture?.(e.pointerId)) {
          e.currentTarget.releasePointerCapture?.(e.pointerId);
        }
      }}
      onPointerCancel={() => {
        draggingRef.current = false;
      }}
      onKeyDown={(e) => {
        if (e.key === 'ArrowUp' || e.key === 'ArrowRight') {
          e.preventDefault();
          onChangeDb(clampFinite(valueDb + 1.5, -60, 6, 0));
        } else if (e.key === 'ArrowDown' || e.key === 'ArrowLeft') {
          e.preventDefault();
          onChangeDb(clampFinite(valueDb - 1.5, -60, 6, 0));
        } else if (e.key === 'Home') {
          e.preventDefault();
          onChangeDb(0);
        }
      }}
      className="relative flex h-28 w-8 cursor-ns-resize touch-none select-none items-center justify-center focus:outline-none focus-visible:ring-2 focus-visible:ring-sky-400 rounded"
    >
      {/* Fader Scale Ticks */}
      <div
        aria-hidden="true"
        className="pointer-events-none absolute inset-y-2 left-0.5 flex flex-col justify-between"
      >
        {Array.from({ length: 7 }, (_, i) => (
          <span key={i} className="h-px w-1.5 bg-slate-600/70" />
        ))}
      </div>

      {/* Recessed Fader Slot */}
      <div
        aria-hidden="true"
        className="relative h-24 w-1.5 rounded-full bg-[#05070b] shadow-[inset_0_1px_3px_rgba(0,0,0,0.95)] border border-white/[0.06]"
      >
        <div
          className="absolute bottom-0 inset-x-0 rounded-full opacity-60"
          style={{
            height: `${percent}%`,
            backgroundColor: accentHex,
          }}
        />
      </div>

      {/* Sculpted 3D Metallic Fader Cap */}
      <div
        aria-hidden="true"
        className="pointer-events-none absolute left-1/2 -translate-x-1/2 translate-y-1/2 h-5 w-7 rounded-[4px] border border-white/25 bg-gradient-to-b from-[#343c4f] via-[#1c212e] to-[#11151e] shadow-[0_3px_8px_rgba(0,0,0,0.85),inset_0_1px_0_rgba(255,255,255,0.28)] flex items-center justify-center"
        style={{ bottom: `calc(${percent * 0.8 + 10}%)` }}
      >
        <span
          className="h-[2px] w-4 rounded-full"
          style={{
            backgroundColor: accentHex,
            boxShadow: `0 0 6px ${accentHex}`,
          }}
        />
      </div>
    </div>
  );
}

interface DspTileProps {
  testId: string;
  shortLabel: string;
  name: string;
  active: boolean;
  accent: 'cyan' | 'emerald' | 'violet';
  onClick: () => void;
}

function DspModuleTile({
  testId,
  shortLabel,
  name,
  active,
  accent,
  onClick,
}: DspTileProps): React.JSX.Element {
  const activeBorder =
    accent === 'cyan'
      ? 'border-sky-400/45 bg-sky-500/[0.09] text-slate-100 shadow-[inset_0_1px_0_rgba(255,255,255,0.12),0_0_14px_-4px_rgba(56,189,248,0.4)]'
      : accent === 'emerald'
        ? 'border-emerald-400/45 bg-emerald-500/[0.09] text-slate-100 shadow-[inset_0_1px_0_rgba(255,255,255,0.12),0_0_14px_-4px_rgba(16,185,129,0.4)]'
        : 'border-violet-400/45 bg-violet-500/[0.09] text-slate-100 shadow-[inset_0_1px_0_rgba(255,255,255,0.12),0_0_14px_-4px_rgba(167,139,250,0.4)]';

  const ledClass =
    accent === 'cyan' ? 'led-cyan' : accent === 'emerald' ? 'led-emerald' : 'led-violet';

  return (
    <button
      type="button"
      data-testid={testId}
      aria-pressed={active}
      data-active={active ? 'true' : 'false'}
      onClick={onClick}
      className={`flex w-full items-center justify-between gap-2 rounded-lg border px-2.5 py-1.5 text-left transition-all cursor-pointer ${
        active
          ? activeBorder
          : 'border-white/[0.07] bg-[#0b0e16]/90 text-slate-500 hover:border-white/15 hover:text-slate-300'
      }`}
    >
      <span className="flex items-center gap-1.5 min-w-0">
        <span
          className={`h-2 w-2 shrink-0 rounded-full transition-all ${
            active ? ledClass : 'bg-slate-700'
          }`}
          aria-hidden="true"
        />
        <span className="truncate text-[11px] font-medium">{name}</span>
      </span>
      <span className="studio-readout shrink-0 text-[9px] font-semibold tracking-wider opacity-75">
        {shortLabel}
      </span>
    </button>
  );
}

export function InteractiveConsole({ preset = 'talk', onChange }: {
  preset?: SceneId;
  onChange?: (id: SceneId, settings: PreviewSettings) => void;
}): React.JSX.Element {
  const { lang, t } = useI18n();
  const uid = useId();
  const emblemGradId = `voxrack-emblem-bg-${uid}`;
  const eqFillGradId = `eq-curve-fill-${uid}`;

  const [activePresetId, setActivePresetId] = useState<SceneId>(preset);
  const [hpfHz, setHpfHz] = useState<number>(CONSOLE_PRESETS[preset].hpfHz);
  const [bands, setBands] = useState<[EqBand, EqBand, EqBand, EqBand]>(() =>
    cloneBands(CONSOLE_PRESETS[preset].bands)
  );
  const [modules, setModules] = useState<ConsoleModulesState>(() => ({
    gateEnabled: CONSOLE_PRESETS[preset].gateEnabled,
    eqEnabled: CONSOLE_PRESETS[preset].eqEnabled,
    compEnabled: CONSOLE_PRESETS[preset].compEnabled,
    deEsserEnabled: CONSOLE_PRESETS[preset].deEsserEnabled,
    reverbEnabled: CONSOLE_PRESETS[preset].reverbEnabled,
    delayEnabled: CONSOLE_PRESETS[preset].delayEnabled,
    duckingEnabled: CONSOLE_PRESETS[preset].duckingEnabled,
  }));
  const [faders, setFaders] = useState<ConsoleFadersState>(() => ({
    micFaderDb: CONSOLE_PRESETS[preset].micFaderDb,
    bgmFaderDb: CONSOLE_PRESETS[preset].bgmFaderDb,
    fxFaderDb: CONSOLE_PRESETS[preset].fxFaderDb,
  }));

  const [monitorVocalEnabled, setMonitorVocalEnabled] = useState<boolean>(true);
  const [micMuted, setMicMuted] = useState<boolean>(false);
  const [vstBypassed, setVstBypassed] = useState<[boolean, boolean, boolean, boolean]>([
    false,
    false,
    false,
    true,
  ]);
  const [selectedBandId, setSelectedBandId] = useState<EqBand['id']>('mid2');
  const [draggingBandId, setDraggingBandId] = useState<EqBand['id'] | null>(null);
  const [meterTick, setMeterTick] = useState<number>(0);

  const svgRef = useRef<SVGSVGElement | null>(null);
  const activeDragBandRef = useRef<EqBand['id'] | null>(null);

  const rack = useRef<HTMLDivElement>(null);
  useEffect(() => {
    onChange?.(activePresetId, { ...modules, bands, hpfHz });
  }, [activePresetId, modules, bands, hpfHz, onChange]);

  useEffect(() => {
    const reduced = window.matchMedia?.('(prefers-reduced-motion: reduce)');
    let visible = false;
    let timer: number | undefined;
    const refresh = () => {
      clearInterval(timer);
      if (visible && !document.hidden && !reduced?.matches)
        timer = window.setInterval(() => setMeterTick(tick => (tick + 1) % 3600), 110);
    };
    if (!window.IntersectionObserver || !rack.current) return;
    const observer = new IntersectionObserver(([entry]) => {
      visible = entry.isIntersecting;
      refresh();
    });
    observer.observe(rack.current);
    reduced?.addEventListener('change', refresh);
    document.addEventListener('visibilitychange', refresh);
    return () => {
      observer.disconnect();
      clearInterval(timer);
      reduced?.removeEventListener('change', refresh);
      document.removeEventListener('visibilitychange', refresh);
    };
  }, []);

  const applyPreset = useCallback((presetId: SceneId) => {
    const preset = CONSOLE_PRESETS[presetId];
    setActivePresetId(presetId);
    setHpfHz(preset.hpfHz);
    setBands(cloneBands(preset.bands));
    setModules({
      gateEnabled: preset.gateEnabled,
      eqEnabled: preset.eqEnabled,
      compEnabled: preset.compEnabled,
      deEsserEnabled: preset.deEsserEnabled,
      reverbEnabled: preset.reverbEnabled,
      delayEnabled: preset.delayEnabled,
      duckingEnabled: preset.duckingEnabled,
    });
    setFaders({
      micFaderDb: preset.micFaderDb,
      bgmFaderDb: preset.bgmFaderDb,
      fxFaderDb: preset.fxFaderDb,
    });
  }, []);

  const updateBandFromClientPoint = useCallback(
    (bandId: EqBand['id'], clientX: number, clientY: number) => {
      const svg = svgRef.current;
      if (!svg) {
        return;
      }
      const { x, y } = clientToSvgPoint(svg, clientX, clientY);
      const nextFreq = xToFreq(x);
      const nextGain = yToDb(y);

      setBands((prev) => {
        const next = cloneBands(prev);
        const index = next.findIndex((b) => b.id === bandId);
        if (index !== -1) {
          next[index] = clampBandUpdate(next[index], nextFreq, nextGain);
        }
        return next;
      });
    },
    []
  );

  useEffect(() => {
    if (draggingBandId === null) {
      return;
    }

    const handleWindowPointerMove = (e: PointerEvent) => {
      const dragId = activeDragBandRef.current;
      if (!dragId) {
        return;
      }
      updateBandFromClientPoint(dragId, e.clientX, e.clientY);
    };

    const handleWindowPointerUp = () => {
      activeDragBandRef.current = null;
      setDraggingBandId(null);
    };

    window.addEventListener('pointermove', handleWindowPointerMove);
    window.addEventListener('pointerup', handleWindowPointerUp);
    window.addEventListener('pointercancel', handleWindowPointerUp);

    return () => {
      window.removeEventListener('pointermove', handleWindowPointerMove);
      window.removeEventListener('pointerup', handleWindowPointerUp);
      window.removeEventListener('pointercancel', handleWindowPointerUp);
    };
  }, [draggingBandId, updateBandFromClientPoint]);

  const { curvePath, ghostCurvePath, fillPath } = useMemo(() => {
    const sampleCount = 144;
    const zeroY = dbToY(0);
    const curveSegments: string[] = [];
    const ghostSegments: string[] = [];
    const fillSegments: string[] = [];

    for (let i = 0; i <= sampleCount; i += 1) {
      const norm = i / sampleCount;
      const freq = 20 * Math.pow(10, norm * 3);
      const x = clampFinite(PLOT.left + norm * PLOT_WIDTH, PLOT.left, PLOT.right, PLOT.left);
      const computedDb = computeEqResponseDb(freq, hpfHz, bands, 48000);
      const activeDb = modules.eqEnabled ? computedDb : 0;
      const y = clampFinite(dbToY(activeDb), PLOT.top, PLOT.bottom, zeroY);
      const ghostY = clampFinite(dbToY(computedDb), PLOT.top, PLOT.bottom, zeroY);

      const xStr = x.toFixed(2);
      const yStr = y.toFixed(2);
      const ghostYStr = ghostY.toFixed(2);

      if (i === 0) {
        curveSegments.push(`M ${xStr} ${yStr}`);
        ghostSegments.push(`M ${xStr} ${ghostYStr}`);
        fillSegments.push(`M ${xStr} ${zeroY.toFixed(2)} L ${xStr} ${yStr}`);
      } else {
        curveSegments.push(`L ${xStr} ${yStr}`);
        ghostSegments.push(`L ${xStr} ${ghostYStr}`);
        fillSegments.push(`L ${xStr} ${yStr}`);
      }
    }

    fillSegments.push(`L ${PLOT.right.toFixed(2)} ${zeroY.toFixed(2)} Z`);

    return {
      curvePath: curveSegments.join(' '),
      ghostCurvePath: ghostSegments.join(' '),
      fillPath: fillSegments.join(' '),
    };
  }, [bands, hpfHz, modules.eqEnabled]);

  // Deterministic live meter simulation without browser microphone capture
  const vocalCadenceDb = -13.5 + Math.sin(meterTick * 0.48) * 4.2 + Math.cos(meterTick * 0.91) * 2.1;
  const micMeterDb = micMuted ? -60 : clampFinite(vocalCadenceDb + faders.micFaderDb, -60, -1, -60);

  const bgmBaseDb =
    faders.bgmFaderDb <= -55 ? -60 : -15.5 + Math.sin(meterTick * 0.34 + 1.3) * 2.4;
  const duckAttenuationDb = modules.duckingEnabled && !micMuted ? -6.5 : 0;
  const bgmMeterDb =
    faders.bgmFaderDb <= -55
      ? -60
      : clampFinite(bgmBaseDb + faders.bgmFaderDb + duckAttenuationDb, -60, -1, -60);

  const fxActive = (modules.reverbEnabled || modules.delayEnabled) && !micMuted && faders.fxFaderDb > -55;
  const fxMeterDb = fxActive
    ? clampFinite(vocalCadenceDb - 7.5 + faders.fxFaderDb, -60, -2, -60)
    : -60;

  const streamMasterL = combineSignalDb([micMeterDb, fxMeterDb, bgmMeterDb]);
  const streamMasterR = combineSignalDb([
    micMeterDb,
    fxMeterDb > -59 ? fxMeterDb - 0.6 : -60,
    bgmMeterDb > -59 ? bgmMeterDb - 0.4 : -60,
  ]);

  const monitorMasterL = monitorVocalEnabled ? streamMasterL : bgmMeterDb;
  const monitorMasterR = monitorVocalEnabled
    ? streamMasterR
    : bgmMeterDb > -59
      ? clampFinite(bgmMeterDb - 0.4, -60, -1, -60)
      : -60;

  const earReturnButtonText =
    lang === 'zh'
      ? monitorVocalEnabled
        ? '耳返: 开'
        : '耳返: 关'
      : monitorVocalEnabled
        ? 'Ear-Return: ON'
        : 'Ear-Return: OFF';

  const activePresetCopy = t.console.presets[activePresetId];
  const totalVstLatency = t.console.vstRack.slots.reduce((acc, slot, idx) => {
    if (vstBypassed[idx]) {
      return acc;
    }
    const parsed = parseInt(slot.latencySamples, 10);
    return acc + (Number.isFinite(parsed) ? parsed : 0);
  }, 0);

  return (
    <div ref={rack} className="relative mx-auto max-w-6xl">
      {/* Subtle Under-Rack Studio Shadow Glow */}
      <div
        aria-hidden="true"
        className="pointer-events-none absolute inset-x-0 -bottom-6 h-24 rounded-full bg-sky-500/10 blur-3xl"
      />

      {/* Anodized Aluminum Studio Hardware Rack Chassis */}
      <div className="relative overflow-hidden rounded-2xl border border-white/[0.12] bg-gradient-to-b from-[#161b28] via-[#10141e] to-[#0b0e15] shadow-[inset_0_1px_0_rgba(255,255,255,0.16),0_28px_64px_-20px_rgba(0,0,0,0.92)]">
        {/* Corner Hardware Rack Screws */}
        <span
          aria-hidden="true"
          className="pointer-events-none absolute top-2.5 left-2.5 h-2.5 w-2.5 rounded-full border border-white/15 bg-[#090b10] shadow-inner"
        />
        <span
          aria-hidden="true"
          className="pointer-events-none absolute top-2.5 right-2.5 h-2.5 w-2.5 rounded-full border border-white/15 bg-[#090b10] shadow-inner"
        />
        <span
          aria-hidden="true"
          className="pointer-events-none absolute bottom-2.5 left-2.5 h-2.5 w-2.5 rounded-full border border-white/15 bg-[#090b10] shadow-inner"
        />
        <span
          aria-hidden="true"
          className="pointer-events-none absolute bottom-2.5 right-2.5 h-2.5 w-2.5 rounded-full border border-white/15 bg-[#090b10] shadow-inner"
        />

        {/* Console Top Transport & Scene Dock Bar */}
        <div className="border-b border-white/[0.08] bg-gradient-to-b from-[#1b2130] to-[#121621] px-4 py-3 sm:px-6">
          <div className="flex flex-col lg:flex-row lg:items-center lg:justify-between gap-3">
            {/* Desktop-Authentic 3-Bar Glowing VoxRack Emblem + Console Identity */}
            <div className="flex items-center justify-between lg:justify-start gap-3 pl-3 lg:pl-2">
              <div className="flex items-center gap-2.5">
                <svg
                  width="26"
                  height="26"
                  viewBox="0 0 24 24"
                  aria-hidden="true"
                  className="shrink-0 drop-shadow-[0_0_8px_rgba(56,189,248,0.45)]"
                >
                  <defs>
                    <linearGradient id={emblemGradId} x1="0" y1="0" x2="0" y2="1">
                      <stop offset="0%" stopColor="#1d2738" />
                      <stop offset="100%" stopColor="#0e131d" />
                    </linearGradient>
                  </defs>
                  <rect
                    x="1"
                    y="1"
                    width="22"
                    height="22"
                    rx="6"
                    fill={`url(#${emblemGradId})`}
                    stroke="#38bdf8"
                    strokeOpacity="0.65"
                    strokeWidth="1.1"
                  />
                  <rect x="5.5" y="9" width="3" height="10" rx="1.5" fill="#38bdf8" />
                  <rect x="10.5" y="5" width="3" height="14" rx="1.5" fill="#7dd3fc" />
                  <rect x="15.5" y="8" width="3" height="11" rx="1.5" fill="#a78bfa" />
                </svg>
                <div>
                  <div className="flex items-center gap-2">
                    <span className="text-sm font-bold tracking-tight text-slate-100">
                      VoxRack Studio
                    </span>
                    <span className="studio-readout rounded border border-sky-400/25 bg-sky-500/10 px-1.5 py-0.5 text-[10px] font-semibold text-sky-300">
                      {t.console.sampleRateBadge}
                    </span>
                  </div>
                  <p className="text-[11px] text-slate-400 hidden sm:block">
                    {t.console.presetsLabel} · {activePresetCopy.tag}
                  </p>
                </div>
              </div>

              {/* Mobile demo badge */}
              <div className="flex lg:hidden items-center gap-2 rounded-lg border border-sky-500/35 bg-[#07090e] px-2.5 py-1">
                <span className="h-2 w-2 rounded-full led-cyan" aria-hidden="true" />
                <span className="studio-readout text-xs font-semibold text-sky-300">
                  DEMO
                </span>
              </div>
            </div>

            {/* Recessed #07090e Scene Preset Dock */}
            <div className="flex flex-wrap items-center justify-center gap-1.5 rounded-xl border border-white/[0.08] bg-[#07090e] p-1 shadow-[inset_0_2px_6px_rgba(0,0,0,0.85)]">
              {SCENE_ORDER.map((presetId) => {
                const isActive = activePresetId === presetId;
                const presetCopy = t.console.presets[presetId];
                return (
                  <button
                    key={presetId}
                    type="button"
                    data-testid={`preset-btn-${presetId}`}
                    data-preset-id={presetId}
                    data-active={isActive ? 'true' : 'false'}
                    aria-pressed={isActive}
                    onClick={() => applyPreset(presetId)}
                    className={`rounded-lg px-3 py-1.5 text-xs font-semibold transition-all cursor-pointer ${
                      isActive
                        ? 'bg-sky-400 text-[#06090f] shadow-[0_0_16px_rgba(56,189,248,0.5)]'
                        : 'bg-[#151a25] text-slate-300 hover:bg-[#1d2433] hover:text-white'
                    }`}
                  >
                    {presetCopy.name}
                  </button>
                );
              })}

              <button
                type="button"
                title={t.console.resetEqLabel}
                aria-label={t.console.resetEqLabel}
                onClick={() => applyPreset(activePresetId)}
                className="inline-flex items-center gap-1 rounded-lg border border-white/[0.06] bg-[#121620] px-2.5 py-1.5 text-[11px] font-medium text-slate-400 hover:border-white/15 hover:text-slate-200 cursor-pointer"
              >
                <RotateCcw className="h-3 w-3" aria-hidden="true" />
                <span className="hidden xl:inline">{t.console.resetEqLabel}</span>
              </button>
            </div>

            {/* Demo and monitor controls */}
            <div className="flex items-center justify-between lg:justify-end gap-2.5 pr-2">
              <div className="hidden lg:flex items-center gap-2 rounded-lg border border-sky-500/40 bg-[#07090e] px-3 py-1.5 shadow-[inset_0_1px_4px_rgba(0,0,0,0.9),0_0_14px_-4px_rgba(244,63,94,0.45)]">
                <span className="h-2 w-2 rounded-full led-cyan" aria-hidden="true" />
                <span className="studio-readout text-xs font-bold tracking-tight text-sky-300">
                  DEMO
                </span>
                <span className="text-[10px] studio-readout text-slate-500">3-STEM</span>
              </div>

              <button
                type="button"
                data-testid="ear-return-toggle"
                aria-pressed={monitorVocalEnabled}
                data-monitor-vocal={monitorVocalEnabled ? 'active' : 'muted'}
                onClick={() => setMonitorVocalEnabled((prev) => !prev)}
                className={`inline-flex items-center gap-2 rounded-lg border px-3.5 py-1.5 text-xs font-bold transition-all cursor-pointer ${
                  monitorVocalEnabled
                    ? 'border-sky-300/60 bg-sky-400 text-[#06090f] shadow-[0_0_18px_rgba(56,189,248,0.48)] hover:bg-sky-300'
                    : 'border-white/10 bg-[#141824] text-slate-300 shadow-[inset_0_1px_0_rgba(255,255,255,0.08)] hover:border-amber-400/40 hover:text-amber-200'
                }`}
              >
                {monitorVocalEnabled ? (
                  <Volume2 className="h-3.5 w-3.5" aria-hidden="true" />
                ) : (
                  <VolumeX className="h-3.5 w-3.5 text-amber-400" aria-hidden="true" />
                )}
                <span>{earReturnButtonText}</span>
              </button>
            </div>
          </div>

          {/* Active Preset Telemetry Line */}
          <div className="mt-2.5 flex flex-wrap items-center justify-between gap-2 border-t border-white/[0.05] pt-2 text-xs text-slate-400">
            <p className="flex items-center gap-2">
              <span className="studio-readout rounded bg-white/[0.05] px-1.5 py-0.5 text-[10px] font-semibold text-sky-300">
                {activePresetCopy.name}
              </span>
              <span>{activePresetCopy.description}</span>
            </p>
            <span className="studio-readout text-[11px] text-slate-500">
              {t.console.mixer.stemsLabel}
            </span>
          </div>
        </div>

        {/* Main Console Body: 4 Channel Strips + 4-Slot VST3/AU Rack */}
        <div className="p-4 sm:p-5 space-y-4">
          <div className="grid grid-cols-1 lg:grid-cols-12 gap-4">
            {/* 4 Channel Strips (MIC, BGM, FX, MASTER) */}
            <div className="lg:col-span-8 grid grid-cols-2 sm:grid-cols-4 gap-3">
              {/* Strip 1: MIC IN (Cyan #38BDF8) */}
              <div className="relative overflow-hidden rounded-xl border border-white/[0.08] bg-[#0e121b] p-3 flex flex-col justify-between shadow-[inset_0_1px_0_rgba(255,255,255,0.08)]">
                <div
                  aria-hidden="true"
                  className="absolute inset-x-0 top-0 h-[3px] bg-sky-400 shadow-[0_0_12px_rgba(56,189,248,0.85)]"
                />
                <div>
                  <div className="flex items-center justify-between pt-0.5">
                    <span className="studio-readout text-xs font-bold text-sky-300">
                      {t.console.mixer.micLabel}
                    </span>
                    <button
                      type="button"
                      onClick={() => setMicMuted((prev) => !prev)}
                      aria-pressed={micMuted}
                      className={`rounded px-1.5 py-0.5 text-[10px] font-bold studio-readout border cursor-pointer transition-colors ${
                        micMuted
                          ? 'border-rose-500/60 bg-rose-500/20 text-rose-300'
                          : 'border-white/10 bg-white/[0.04] text-slate-400 hover:text-slate-200'
                      }`}
                    >
                      {micMuted ? 'MUTE' : 'LIVE'}
                    </button>
                  </div>
                  <p className="text-[10px] text-slate-500 mt-0.5">{t.console.mixer.micSublabel}</p>

                  {/* Built-in MIC DSP Chain Tiles */}
                  <div className="mt-2.5 space-y-1.5">
                    <DspModuleTile
                      testId="dsp-module-gate"
                      shortLabel={t.console.modules.gate.short}
                      name={t.console.modules.gate.name}
                      active={modules.gateEnabled}
                      accent="cyan"
                      onClick={() =>
                        setModules((prev) => ({ ...prev, gateEnabled: !prev.gateEnabled }))
                      }
                    />
                    <DspModuleTile
                      testId="dsp-module-eq"
                      shortLabel={t.console.modules.eq.short}
                      name={t.console.modules.eq.name}
                      active={modules.eqEnabled}
                      accent="cyan"
                      onClick={() =>
                        setModules((prev) => ({ ...prev, eqEnabled: !prev.eqEnabled }))
                      }
                    />
                    <DspModuleTile
                      testId="dsp-module-comp"
                      shortLabel={t.console.modules.comp.short}
                      name={t.console.modules.comp.name}
                      active={modules.compEnabled}
                      accent="cyan"
                      onClick={() =>
                        setModules((prev) => ({ ...prev, compEnabled: !prev.compEnabled }))
                      }
                    />
                    <DspModuleTile
                      testId="dsp-module-deEsser"
                      shortLabel={t.console.modules.deEsser.short}
                      name={t.console.modules.deEsser.name}
                      active={modules.deEsserEnabled}
                      accent="cyan"
                      onClick={() =>
                        setModules((prev) => ({ ...prev, deEsserEnabled: !prev.deEsserEnabled }))
                      }
                    />
                  </div>
                </div>

                {/* Fader & Meter Cluster */}
                <div className="mt-3 border-t border-white/[0.06] pt-2.5">
                  <div className="flex items-center justify-center gap-3">
                    <VerticalHardwareFader
                      label={t.console.mixer.micLabel}
                      valueDb={faders.micFaderDb}
                      accentHex="#38bdf8"
                      onChangeDb={(nextDb) =>
                        setFaders((prev) => ({ ...prev, micFaderDb: nextDb }))
                      }
                    />
                    <SegmentedMeter levelDb={micMeterDb} accent="cyan" />
                  </div>
                  <div className="mt-1.5 text-center studio-readout text-[11px] font-semibold text-sky-300">
                    {formatDb(faders.micFaderDb)}
                  </div>
                </div>
              </div>

              {/* Strip 2: BGM (Emerald #10B981) */}
              <div className="relative overflow-hidden rounded-xl border border-white/[0.08] bg-[#0e121b] p-3 flex flex-col justify-between shadow-[inset_0_1px_0_rgba(255,255,255,0.08)]">
                <div
                  aria-hidden="true"
                  className="absolute inset-x-0 top-0 h-[3px] bg-emerald-400 shadow-[0_0_12px_rgba(16,185,129,0.85)]"
                />
                <div>
                  <div className="flex items-center justify-between pt-0.5">
                    <span className="studio-readout text-xs font-bold text-emerald-300">
                      {t.console.mixer.bgmLabel}
                    </span>
                    <span className="studio-readout rounded border border-emerald-400/25 bg-emerald-500/10 px-1.5 py-0.5 text-[9px] font-semibold text-emerald-300">
                      STEREO
                    </span>
                  </div>
                  <p className="text-[10px] text-slate-500 mt-0.5">{t.console.mixer.bgmSublabel}</p>

                  <div className="mt-2.5 space-y-2">
                    <DspModuleTile
                      testId="dsp-module-ducking"
                      shortLabel={t.console.modules.ducking.short}
                      name={t.console.modules.ducking.name}
                      active={modules.duckingEnabled}
                      accent="emerald"
                      onClick={() =>
                        setModules((prev) => ({ ...prev, duckingEnabled: !prev.duckingEnabled }))
                      }
                    />

                    {/* Simulated Backing Track Deck Mini OLED */}
                    <div className="rounded-lg border border-white/[0.06] bg-[#06080d] p-2">
                      <div className="flex items-center justify-between text-[10px] studio-readout">
                        <span className="text-slate-400">DECK</span>
                        <span
                          className={
                            faders.bgmFaderDb > -55 ? 'text-emerald-300' : 'text-slate-500'
                          }
                        >
                          {faders.bgmFaderDb > -55 ? 'LOOP PLAY' : 'MUTED'}
                        </span>
                      </div>
                      <div className="mt-1.5 flex items-center justify-between text-[10px] studio-readout">
                        <span className="text-slate-500">SIDECHAIN</span>
                        <span
                          className={
                            modules.duckingEnabled && !micMuted
                              ? 'text-emerald-400'
                              : 'text-slate-500'
                          }
                        >
                          {modules.duckingEnabled && !micMuted ? '-6.5 dB' : '0.0 dB'}
                        </span>
                      </div>
                    </div>
                  </div>
                </div>

                {/* Fader & Stereo Meter */}
                <div className="mt-3 border-t border-white/[0.06] pt-2.5">
                  <div className="flex items-center justify-center gap-3">
                    <VerticalHardwareFader
                      label={t.console.mixer.bgmLabel}
                      valueDb={faders.bgmFaderDb}
                      accentHex="#10b981"
                      onChangeDb={(nextDb) =>
                        setFaders((prev) => ({ ...prev, bgmFaderDb: nextDb }))
                      }
                    />
                    <div className="flex gap-1">
                      <SegmentedMeter levelDb={bgmMeterDb} accent="emerald" compact />
                      <SegmentedMeter
                        levelDb={bgmMeterDb > -59 ? bgmMeterDb - 0.5 : -60}
                        accent="emerald"
                        compact
                      />
                    </div>
                  </div>
                  <div className="mt-1.5 text-center studio-readout text-[11px] font-semibold text-emerald-300">
                    {formatDb(faders.bgmFaderDb)}
                  </div>
                </div>
              </div>

              {/* Strip 3: FX RET (Violet #A78BFA) */}
              <div className="relative overflow-hidden rounded-xl border border-white/[0.08] bg-[#0e121b] p-3 flex flex-col justify-between shadow-[inset_0_1px_0_rgba(255,255,255,0.08)]">
                <div
                  aria-hidden="true"
                  className="absolute inset-x-0 top-0 h-[3px] bg-violet-400 shadow-[0_0_12px_rgba(167,139,250,0.85)]"
                />
                <div>
                  <div className="flex items-center justify-between pt-0.5">
                    <span className="studio-readout text-xs font-bold text-violet-300">
                      {t.console.mixer.fxLabel}
                    </span>
                    <span className="studio-readout rounded border border-violet-400/25 bg-violet-500/10 px-1.5 py-0.5 text-[9px] font-semibold text-violet-300">
                      AUX
                    </span>
                  </div>
                  <p className="text-[10px] text-slate-500 mt-0.5">{t.console.mixer.fxSublabel}</p>

                  <div className="mt-2.5 space-y-1.5">
                    <DspModuleTile
                      testId="dsp-module-reverb"
                      shortLabel={t.console.modules.reverb.short}
                      name={t.console.modules.reverb.name}
                      active={modules.reverbEnabled}
                      accent="violet"
                      onClick={() =>
                        setModules((prev) => ({ ...prev, reverbEnabled: !prev.reverbEnabled }))
                      }
                    />
                    <DspModuleTile
                      testId="dsp-module-delay"
                      shortLabel={t.console.modules.delay.short}
                      name={t.console.modules.delay.name}
                      active={modules.delayEnabled}
                      accent="violet"
                      onClick={() =>
                        setModules((prev) => ({ ...prev, delayEnabled: !prev.delayEnabled }))
                      }
                    />

                    {/* FX Send Routing Note */}
                    <div className="rounded-lg border border-white/[0.06] bg-[#06080d] p-2 text-[10px] studio-readout text-slate-400">
                      <div className="flex items-center justify-between">
                        <span>PRE-DLY</span>
                        <span className="text-violet-300">18 ms</span>
                      </div>
                      <div className="mt-1 flex items-center justify-between">
                        <span>LPF FBK</span>
                        <span className="text-violet-300">4.2 kHz</span>
                      </div>
                    </div>
                  </div>
                </div>

                {/* Fader & Stereo Meter */}
                <div className="mt-3 border-t border-white/[0.06] pt-2.5">
                  <div className="flex items-center justify-center gap-3">
                    <VerticalHardwareFader
                      label={t.console.mixer.fxLabel}
                      valueDb={faders.fxFaderDb}
                      accentHex="#a78bfa"
                      onChangeDb={(nextDb) => setFaders((prev) => ({ ...prev, fxFaderDb: nextDb }))}
                    />
                    <div className="flex gap-1">
                      <SegmentedMeter levelDb={fxMeterDb} accent="violet" compact />
                      <SegmentedMeter
                        levelDb={fxMeterDb > -59 ? fxMeterDb - 0.8 : -60}
                        accent="violet"
                        compact
                      />
                    </div>
                  </div>
                  <div className="mt-1.5 text-center studio-readout text-[11px] font-semibold text-violet-300">
                    {formatDb(faders.fxFaderDb)}
                  </div>
                </div>
              </div>

              {/* Strip 4: MASTER Dual-Bus Out (Amber #F59E0B) */}
              <div className="relative overflow-hidden rounded-xl border border-white/[0.08] bg-[#0e121b] p-3 flex flex-col justify-between shadow-[inset_0_1px_0_rgba(255,255,255,0.08)]">
                <div
                  aria-hidden="true"
                  className="absolute inset-x-0 top-0 h-[3px] bg-amber-400 shadow-[0_0_12px_rgba(245,158,11,0.85)]"
                />
                <div>
                  <div className="flex items-center justify-between pt-0.5">
                    <span className="studio-readout text-xs font-bold text-amber-300">
                      MASTER
                    </span>
                    <span className="studio-readout rounded border border-amber-400/25 bg-amber-500/10 px-1.5 py-0.5 text-[9px] font-semibold text-amber-300">
                      DUAL BUS
                    </span>
                  </div>
                  <p className="text-[10px] text-slate-500 mt-0.5">
                    {t.console.mixer.limiterBadge}
                  </p>
                </div>

                {/* Dual Isolated Bus Peak Meters: Monitor vs. Stream */}
                <div className="mt-3 grid grid-cols-2 gap-2">
                  {/* Monitor Bus Meter */}
                  <div
                    data-testid="monitor-bus-meter"
                    data-monitor-vocal={monitorVocalEnabled ? 'active' : 'muted'}
                    className={`rounded-lg border p-2 flex flex-col items-center transition-colors ${
                      monitorVocalEnabled
                        ? 'border-sky-400/30 bg-[#07090e]'
                        : 'border-amber-400/35 bg-[#07090e]'
                    }`}
                  >
                    <span className="studio-readout text-[9px] font-bold uppercase tracking-wider text-slate-300">
                      Monitor
                    </span>
                    <span
                      className={`mt-0.5 mb-1.5 rounded px-1 py-0.5 text-[8px] font-bold studio-readout ${
                        monitorVocalEnabled
                          ? 'bg-sky-400/15 text-sky-300'
                          : 'bg-amber-400/15 text-amber-300'
                      }`}
                    >
                      {monitorVocalEnabled ? 'VOCAL ON' : 'BGM ONLY'}
                    </span>
                    <div className="flex gap-1">
                      <SegmentedMeter levelDb={monitorMasterL} accent="amber" compact />
                      <SegmentedMeter levelDb={monitorMasterR} accent="amber" compact />
                    </div>
                  </div>

                  {/* Stream Bus Meter */}
                  <div
                    data-testid="stream-bus-meter"
                    data-stream-vocal="active"
                    className="rounded-lg border border-emerald-400/30 bg-[#07090e] p-2 flex flex-col items-center"
                  >
                    <span className="studio-readout text-[9px] font-bold uppercase tracking-wider text-slate-300">
                      Stream
                    </span>
                    <span className="mt-0.5 mb-1.5 rounded bg-emerald-400/15 px-1 py-0.5 text-[8px] font-bold studio-readout text-emerald-300">
                      OBS LIVE
                    </span>
                    <div className="flex gap-1">
                      <SegmentedMeter levelDb={streamMasterL} accent="emerald" compact />
                      <SegmentedMeter levelDb={streamMasterR} accent="emerald" compact />
                    </div>
                  </div>
                </div>

                <div className="mt-2.5 rounded-lg border border-white/[0.06] bg-[#06080d] px-2 py-1.5 text-center studio-readout text-[10px] text-amber-300/90">
                  -1.0 dBFS BRICKWALL
                </div>
              </div>
            </div>

            {/* Right Column: 4-Slot VST3 / AU Insert Rack + Dual-Bus Isolation Telemetry */}
            <div className="lg:col-span-4 flex flex-col justify-between gap-3 rounded-xl border border-white/[0.08] bg-[#0c1018] p-3.5 shadow-[inset_0_1px_0_rgba(255,255,255,0.08)]">
              <div>
                <div className="flex items-center justify-between gap-2">
                  <span className="text-xs font-bold text-slate-100">{t.console.vstRack.title}</span>
                  <span className="studio-readout rounded border border-violet-400/30 bg-violet-500/10 px-1.5 py-0.5 text-[10px] font-semibold text-violet-300">
                    {t.console.vstRack.formatBadge}
                  </span>
                </div>

                <div className="mt-1.5 flex items-center justify-between text-[10px] text-slate-400">
                  <span className="inline-flex items-center gap-1 text-emerald-300/90">
                    <ShieldCheck className="h-3 w-3" aria-hidden="true" />
                    <span>{t.console.vstRack.crashGuardBadge}</span>
                  </span>
                  <span className="studio-readout text-slate-400">PDC: {totalVstLatency} smp</span>
                </div>

                {/* 4 Insert Slots */}
                <div className="mt-3 space-y-2">
                  {t.console.vstRack.slots.map((slot, idx) => {
                    const isBypassed = vstBypassed[idx];
                    const isEmpty = idx === 3;
                    return (
                      <button
                        key={slot.slot}
                        type="button"
                        disabled={isEmpty}
                        onClick={() => {
                          setVstBypassed((prev) => {
                            const next: [boolean, boolean, boolean, boolean] = [...prev];
                            next[idx] = !next[idx];
                            return next;
                          });
                        }}
                        className={`w-full rounded-lg border px-2.5 py-2 text-left transition-all ${
                          isEmpty
                            ? 'border-dashed border-white/[0.08] bg-[#07090e]/60 text-slate-500 cursor-default'
                            : !isBypassed
                              ? 'border-violet-400/35 bg-violet-500/[0.08] text-slate-100 hover:border-violet-400/60 cursor-pointer'
                              : 'border-white/[0.07] bg-[#080b11] text-slate-500 hover:border-white/20 cursor-pointer'
                        }`}
                      >
                        <div className="flex items-center justify-between gap-2">
                          <div className="flex items-center gap-2 min-w-0">
                            <span
                              className={`h-2 w-2 shrink-0 rounded-full ${
                                isEmpty
                                  ? 'bg-slate-700'
                                  : !isBypassed
                                    ? 'led-violet'
                                    : 'bg-slate-600'
                              }`}
                              aria-hidden="true"
                            />
                            <span className="studio-readout text-[10px] text-slate-400 shrink-0">
                              {slot.slot}
                            </span>
                            <span className="truncate text-xs font-semibold">{slot.pluginName}</span>
                          </div>
                          <span className="studio-readout shrink-0 text-[10px] text-slate-400">
                            {slot.latencySamples}
                          </span>
                        </div>
                      </button>
                    );
                  })}
                </div>

                <p className="mt-2 text-[10px] text-slate-500">{t.console.vstRack.crossfadeNote}</p>
              </div>

              {/* Monitor vs Stream Bus Status Callout */}
              <div
                className={`rounded-lg border p-2.5 text-xs transition-colors ${
                  monitorVocalEnabled
                    ? 'border-sky-400/25 bg-sky-500/[0.06]'
                    : 'border-amber-400/30 bg-amber-500/[0.07]'
                }`}
              >
                <div className="flex items-center justify-between gap-2 font-semibold">
                  <span className={monitorVocalEnabled ? 'text-sky-300' : 'text-amber-300'}>
                    {monitorVocalEnabled
                      ? t.console.mixer.earReturnOn
                      : t.console.mixer.earReturnMuted}
                  </span>
                </div>
                <p className="mt-1 text-[11px] leading-snug text-slate-400">
                  {t.console.mixer.earReturnHint}
                </p>
              </div>
            </div>
          </div>

          {/* Recessed #07090E OLED 4-Band Parametric EQ Analyzer */}
          <div className="oled-screen rounded-xl p-3.5 sm:p-4 bg-[#07090e]">
            {/* OLED Header Bar */}
            <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
              <div className="flex flex-wrap items-center gap-2.5">
                <span
                  className={`h-2 w-2 rounded-full ${modules.eqEnabled ? 'led-cyan' : 'bg-slate-600'}`}
                  aria-hidden="true"
                />
                <span className="studio-readout text-xs font-bold tracking-wide text-slate-200">
                  {t.console.oledTitle}
                </span>
                <span
                  className={`studio-readout rounded px-1.5 py-0.5 text-[10px] font-semibold ${
                    modules.eqEnabled
                      ? 'border border-sky-400/35 bg-sky-500/15 text-sky-300'
                      : 'border border-white/10 bg-white/[0.04] text-slate-400'
                  }`}
                >
                  {modules.eqEnabled ? t.console.eqActiveBadge : t.console.eqBypassBadge}
                </span>
              </div>

              <div className="flex flex-wrap items-center gap-3">
                {/* Interactive Butterworth HPF Trim */}
                <label className="flex items-center gap-2 text-[11px] text-slate-400">
                  <span className="studio-readout font-medium">{t.console.hpfLabel}</span>
                  <input
                    type="range"
                    min={20}
                    max={200}
                    step={5}
                    value={hpfHz}
                    onChange={(e) => setHpfHz(Number(e.target.value))}
                    aria-label={t.console.hpfLabel}
                    className="h-1.5 w-20 accent-sky-400 cursor-pointer"
                  />
                  <span className="studio-readout w-12 text-right font-semibold text-sky-300">
                    {hpfHz} Hz
                  </span>
                </label>

                <span className="hidden sm:inline text-[11px] text-slate-500">
                  {t.console.dragHint}
                </span>
              </div>
            </div>

            {/* OLED SVG Parametric EQ Plot */}
            <div className="relative overflow-hidden rounded-lg border border-white/[0.06] bg-[#05070b]">
              <svg
                ref={svgRef}
                data-testid="eq-analyzer-svg"
                viewBox={`0 0 ${SVG_WIDTH} ${SVG_HEIGHT}`}
                className="block w-full h-auto select-none touch-none"
                onPointerMove={(e) => {
                  const dragId = activeDragBandRef.current;
                  if (!dragId) {
                    return;
                  }
                  updateBandFromClientPoint(dragId, e.clientX, e.clientY);
                }}
                onPointerUp={(e) => {
                  if (activeDragBandRef.current !== null) {
                    activeDragBandRef.current = null;
                    setDraggingBandId(null);
                  }
                  if (e.currentTarget.hasPointerCapture?.(e.pointerId)) {
                    e.currentTarget.releasePointerCapture?.(e.pointerId);
                  }
                }}
                onPointerCancel={() => {
                  activeDragBandRef.current = null;
                  setDraggingBandId(null);
                }}
              >
                <defs>
                  <linearGradient id={eqFillGradId} x1="0" y1="0" x2="0" y2="1">
                    <stop
                      offset="0%"
                      stopColor={modules.eqEnabled ? '#38bdf8' : '#64748b'}
                      stopOpacity="0.28"
                    />
                    <stop
                      offset="100%"
                      stopColor={modules.eqEnabled ? '#38bdf8' : '#64748b'}
                      stopOpacity="0.02"
                    />
                  </linearGradient>
                </defs>

                {/* Logarithmic Frequency Grid */}
                {FREQ_GRID_LINES.map((freq) => {
                  const x = freqToX(freq);
                  const label = freq >= 1000 ? `${freq / 1000}k` : `${freq}`;
                  return (
                    <g key={freq}>
                      <line
                        x1={x}
                        y1={PLOT.top}
                        x2={x}
                        y2={PLOT.bottom}
                        stroke="rgba(148, 163, 184, 0.12)"
                        strokeWidth="1"
                      />
                      <text
                        x={x}
                        y={PLOT.bottom + 14}
                        textAnchor="middle"
                        fill="#64748b"
                        fontSize="10"
                        fontFamily="var(--font-studio-mono)"
                      >
                        {label}
                      </text>
                    </g>
                  );
                })}

                {/* dB Gain Grid */}
                {DB_GRID_LINES.map((db) => {
                  const y = dbToY(db);
                  const isZero = db === 0;
                  return (
                    <g key={db}>
                      <line
                        x1={PLOT.left}
                        y1={y}
                        x2={PLOT.right}
                        y2={y}
                        stroke={
                          isZero ? 'rgba(148, 163, 184, 0.34)' : 'rgba(148, 163, 184, 0.1)'
                        }
                        strokeWidth={isZero ? '1.2' : '1'}
                      />
                      <text
                        x={PLOT.left - 6}
                        y={y + 3}
                        textAnchor="end"
                        fill={isZero ? '#94a3b8' : '#64748b'}
                        fontSize="9.5"
                        fontFamily="var(--font-studio-mono)"
                      >
                        {db > 0 ? `+${db}` : `${db}`}
                      </text>
                    </g>
                  );
                })}

                {/* Outer Plot Frame */}
                <rect
                  x={PLOT.left}
                  y={PLOT.top}
                  width={PLOT_WIDTH}
                  height={PLOT_HEIGHT}
                  fill="none"
                  stroke="rgba(255, 255, 255, 0.08)"
                  strokeWidth="1"
                />

                {/* Vertical Gradient Fill & Double-Stroke Glowing Response Curve */}
                <path d={fillPath} fill={`url(#${eqFillGradId})`} />
                {!modules.eqEnabled && (
                  <path
                    d={ghostCurvePath}
                    fill="none"
                    stroke="#64748b"
                    strokeOpacity="0.28"
                    strokeWidth="1.5"
                    strokeDasharray="4 4"
                  />
                )}
                <path
                  d={curvePath}
                  fill="none"
                  stroke={modules.eqEnabled ? '#38bdf8' : '#64748b'}
                  strokeOpacity={modules.eqEnabled ? 0.25 : 0.12}
                  strokeWidth="5.5"
                  strokeLinecap="round"
                  strokeLinejoin="round"
                />
                <path
                  d={curvePath}
                  fill="none"
                  stroke={modules.eqEnabled ? '#7dd3fc' : '#64748b'}
                  strokeWidth="2.2"
                  strokeLinecap="round"
                  strokeLinejoin="round"
                />

                {/* 4 Color-Coded Draggable Band Handles (L / 1 / 2 / H) */}
                {bands.map((band) => {
                  const cx = freqToX(band.freqHz);
                  const cy = dbToY(band.gainDb);
                  const isSelected = selectedBandId === band.id;
                  const isDragging = draggingBandId === band.id;
                  const nodeColor = modules.eqEnabled ? band.color : '#64748b';
                  const radius = isDragging ? 11 : isSelected ? 10 : 8.5;

                  return (
                    <g
                      key={band.id}
                      data-testid={`eq-node-${band.id}`}
                      role="slider"
                      tabIndex={0}
                      aria-label={`${t.console.bands[band.id]} (${Math.round(band.freqHz)} Hz, ${band.gainDb.toFixed(1)} dB)`}
                      aria-valuemin={EQ_MIN_GAIN_DB}
                      aria-valuemax={EQ_MAX_GAIN_DB}
                      aria-valuenow={Number(band.gainDb.toFixed(1))}
                      className="cursor-grab active:cursor-grabbing focus:outline-none"
                      onFocus={() => setSelectedBandId(band.id)}
                      onPointerDown={(e) => {
                        e.preventDefault();
                        e.stopPropagation();
                        activeDragBandRef.current = band.id;
                        setDraggingBandId(band.id);
                        setSelectedBandId(band.id);
                        e.currentTarget.setPointerCapture?.(e.pointerId);
                        updateBandFromClientPoint(band.id, e.clientX, e.clientY);
                      }}
                      onKeyDown={(e) => {
                        const freqFactor = 1.06;
                        let nextFreq = band.freqHz;
                        let nextGain = band.gainDb;
                        if (e.key === 'ArrowRight') {
                          nextFreq = band.freqHz * freqFactor;
                        } else if (e.key === 'ArrowLeft') {
                          nextFreq = band.freqHz / freqFactor;
                        } else if (e.key === 'ArrowUp') {
                          nextGain = band.gainDb + 0.5;
                        } else if (e.key === 'ArrowDown') {
                          nextGain = band.gainDb - 0.5;
                        } else if (e.key === 'Home') {
                          nextGain = 0;
                        } else {
                          return;
                        }
                        e.preventDefault();
                        setSelectedBandId(band.id);
                        setBands((prev) => {
                          const next = cloneBands(prev);
                          const idx = next.findIndex((item) => item.id === band.id);
                          if (idx !== -1) {
                            next[idx] = clampBandUpdate(next[idx], nextFreq, nextGain);
                          }
                          return next;
                        });
                      }}
                    >
                      {/* Outer Luminous Halo */}
                      <circle
                        cx={cx}
                        cy={cy}
                        r={radius + 5}
                        fill={nodeColor}
                        fillOpacity={isDragging ? 0.32 : isSelected ? 0.2 : 0.12}
                      />
                      {/* Recessed Center + Colored Rim */}
                      <circle
                        cx={cx}
                        cy={cy}
                        r={radius}
                        fill="#0b0e16"
                        stroke={nodeColor}
                        strokeWidth={isSelected || isDragging ? 2.4 : 2}
                      />
                      <text
                        x={cx}
                        y={cy + 3.5}
                        textAnchor="middle"
                        fill="#f8fafc"
                        fontSize="10"
                        fontWeight="700"
                        fontFamily="var(--font-studio-mono)"
                      >
                        {band.label}
                      </text>
                    </g>
                  );
                })}
              </svg>
            </div>

            {/* Live Band Inspector Readout Cards */}
            <div className="mt-3 grid grid-cols-2 lg:grid-cols-4 gap-2.5">
              {bands.map((band) => {
                const isSelected = selectedBandId === band.id;
                const formattedGain = `${band.gainDb >= 0 ? '+' : ''}${band.gainDb.toFixed(1)} dB`;
                return (
                  <button
                    key={band.id}
                    type="button"
                    data-testid={`eq-readout-${band.id}`}
                    onClick={() => setSelectedBandId(band.id)}
                    className={`rounded-lg border px-3 py-2 text-left transition-all cursor-pointer ${
                      isSelected
                        ? 'border-sky-400/40 bg-[#121724] shadow-[0_0_16px_-6px_rgba(56,189,248,0.45)]'
                        : 'border-white/[0.07] bg-[#0b0e16] hover:border-white/15'
                    }`}
                  >
                    <div className="flex items-center justify-between gap-2">
                      <span className="flex items-center gap-2 min-w-0">
                        <span
                          className="inline-flex h-5 w-5 shrink-0 items-center justify-center rounded-full studio-readout text-[10px] font-bold text-slate-950"
                          style={{ backgroundColor: modules.eqEnabled ? band.color : '#64748b' }}
                        >
                          {band.label}
                        </span>
                        <span className="truncate text-xs font-medium text-slate-200">
                          {t.console.bands[band.id]}
                        </span>
                      </span>
                    </div>

                    <div className="mt-2 flex items-baseline justify-between gap-2 studio-readout text-xs">
                      <span className="font-semibold text-slate-100">
                        {Math.round(band.freqHz)} Hz
                      </span>
                      <span
                        className={`font-bold ${
                          Math.abs(band.gainDb) < 0.05
                            ? 'text-slate-400'
                            : band.gainDb > 0
                              ? 'text-sky-300'
                              : 'text-amber-300'
                        }`}
                      >
                        {formattedGain}
                      </span>
                      <span className="text-[11px] text-slate-400">Q {band.q.toFixed(2)}</span>
                    </div>
                  </button>
                );
              })}
            </div>
          </div>
        </div>
      </div>
    </div>
  );
}
