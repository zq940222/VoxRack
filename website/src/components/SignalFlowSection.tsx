import React, { useId, useState } from 'react';
import { Headphones, Radio, Volume2, VolumeX } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import type { SignalNodeTranslation } from '../i18n/translations';

type NodeAccent = 'cyan' | 'emerald' | 'violet' | 'amber' | 'crimson';

interface SvgNodeBox {
  id: string;
  x: number;
  y: number;
  w: number;
  h: number;
  accent: NodeAccent;
  copy: SignalNodeTranslation;
  maxSubtitleUnits?: number;
}

const ACCENT_HEX: Record<NodeAccent, string> = {
  cyan: '#38bdf8',
  emerald: '#10b981',
  violet: '#a78bfa',
  amber: '#f59e0b',
  crimson: '#f43f5e',
};

function charVisualUnits(char: string): number {
  const code = char.charCodeAt(0);
  return code >= 0x2e80 ? 1.85 : 1;
}

/**
 * Wraps mixed CJK/Latin strings into at most two SVG tspan lines without overflowing node bounds.
 */
function wrapSvgLines(text: string, maxUnits: number): [string, string | null] {
  let totalUnits = 0;
  for (const ch of text) {
    totalUnits += charVisualUnits(ch);
  }
  if (totalUnits <= maxUnits) {
    return [text, null];
  }

  let units = 0;
  let splitIndex = 0;
  let lastSpaceIndex = -1;

  for (let i = 0; i < text.length; i += 1) {
    const ch = text[i];
    if (ch === ' ') {
      lastSpaceIndex = i;
    }
    units += charVisualUnits(ch);
    if (units > maxUnits) {
      splitIndex = lastSpaceIndex > Math.floor(i * 0.45) ? lastSpaceIndex : i;
      break;
    }
    splitIndex = i + 1;
  }

  const first = text.slice(0, splitIndex).trim();
  const second = text.slice(splitIndex).trim();
  return [first, second.length > 0 ? second : null];
}

function SignalNodeSvg({
  node,
  dimmed = false,
}: {
  node: SvgNodeBox;
  dimmed?: boolean;
}): React.JSX.Element {
  const color = ACCENT_HEX[node.accent];
  const [subLine1, subLine2] = wrapSvgLines(node.copy.subtitle, node.maxSubtitleUnits ?? 30);

  return (
    <g opacity={dimmed ? 0.65 : 1}>
      {/* Node Recessed Housing */}
      <rect
        x={node.x}
        y={node.y}
        width={node.w}
        height={node.h}
        rx="10"
        fill="#0d111a"
        stroke={color}
        strokeOpacity={dimmed ? 0.25 : 0.45}
        strokeWidth="1.25"
      />
      {/* Top 3px Channel Accent Strip */}
      <rect
        x={node.x + 12}
        y={node.y + 1}
        width={node.w - 24}
        height="2.5"
        rx="1.25"
        fill={color}
        fillOpacity={dimmed ? 0.35 : 0.9}
      />

      {/* Badge & LED */}
      <circle
        cx={node.x + 16}
        cy={node.y + 18}
        r="3.2"
        fill={color}
        fillOpacity={dimmed ? 0.35 : 1}
      />
      <text
        x={node.x + 25}
        y={node.y + 21.5}
        fill={color}
        fontSize="9.5"
        fontWeight="700"
        letterSpacing="0.06em"
        fontFamily="var(--font-studio-mono)"
      >
        {node.copy.badge}
      </text>

      {/* Node Title */}
      <text
        x={node.x + 12}
        y={node.y + 41}
        fill="#f1f5f9"
        fontSize="12"
        fontWeight="700"
        fontFamily="var(--font-studio-sans)"
      >
        {node.copy.title}
      </text>

      {/* Node Subtitle (1–2 clean lines) */}
      <text
        x={node.x + 12}
        y={node.y + 59}
        fill="#94a3b8"
        fontSize="10"
        fontFamily="var(--font-studio-sans)"
      >
        <tspan x={node.x + 12} dy="0">
          {subLine1}
        </tspan>
        {subLine2 && (
          <tspan x={node.x + 12} dy="13">
            {subLine2}
          </tspan>
        )}
      </text>
    </g>
  );
}

export function SignalFlowSection(): React.JSX.Element {
  const { lang, t } = useI18n();
  const [monitorVocalEnabled, setMonitorVocalEnabled] = useState<boolean>(true);
  const uid = useId();
  const arrowCyanId = `arrow-cyan-${uid}`;
  const arrowEmeraldId = `arrow-emerald-${uid}`;
  const arrowVioletId = `arrow-violet-${uid}`;
  const arrowCrimsonId = `arrow-crimson-${uid}`;
  const arrowMutedId = `arrow-muted-${uid}`;

  const softwareModeLabel = lang === 'zh' ? '软件耳返开启' : 'Software Ear-Return ON';
  const hardwareModeLabel =
    lang === 'zh'
      ? '硬件直接监听模式（关闭软件耳返）'
      : 'Hardware Direct Monitor (Mute Software Ear-Return)';

  const monitorStatusText =
    lang === 'zh'
      ? monitorVocalEnabled
        ? '耳机监听：人声 + 混响 + 伴奏'
        : '耳机监听：仅伴奏 (人声耳返已静音)'
      : monitorVocalEnabled
        ? 'Monitor Cans: Vocal + FX + BGM'
        : 'Monitor Cans: BGM Only (Vocal Muted)';

  const streamStatusText =
    lang === 'zh' ? '直播推流：人声 + 混响 + 伴奏始终激活' : 'Stream Out: Vocal + FX + BGM Always Active';

  const nodes: SvgNodeBox[] = [
    { id: 'micInput', x: 20, y: 32, w: 214, h: 86, accent: 'cyan', copy: t.signalFlow.nodes.micInput },
    { id: 'dryTap', x: 20, y: 170, w: 214, h: 86, accent: 'crimson', copy: t.signalFlow.nodes.dryTap },
    { id: 'builtInDsp', x: 276, y: 32, w: 218, h: 86, accent: 'cyan', copy: t.signalFlow.nodes.builtInDsp },
    { id: 'vstRack', x: 538, y: 32, w: 218, h: 86, accent: 'violet', copy: t.signalFlow.nodes.vstRack },
    { id: 'fxSendBus', x: 538, y: 170, w: 218, h: 86, accent: 'violet', copy: t.signalFlow.nodes.fxSendBus },
    { id: 'bgmPlayer', x: 276, y: 314, w: 218, h: 86, accent: 'emerald', copy: t.signalFlow.nodes.bgmPlayer },
    { id: 'autoDucker', x: 538, y: 314, w: 218, h: 86, accent: 'emerald', copy: t.signalFlow.nodes.autoDucker },
    {
      id: 'vocalWetSubmix',
      x: 800,
      y: 72,
      w: 216,
      h: 92,
      accent: 'cyan',
      copy: t.signalFlow.nodes.vocalWetSubmix,
    },
    {
      id: 'monitorBus',
      x: 1124,
      y: 42,
      w: 216,
      h: 112,
      accent: 'amber',
      copy: t.signalFlow.nodes.monitorBus,
    },
    {
      id: 'streamBus',
      x: 1124,
      y: 268,
      w: 216,
      h: 112,
      accent: 'emerald',
      copy: t.signalFlow.nodes.streamBus,
    },
    {
      id: 'multiStemRecorder',
      x: 276,
      y: 468,
      w: 740,
      h: 88,
      accent: 'crimson',
      copy: t.signalFlow.nodes.multiStemRecorder,
      maxSubtitleUnits: 90,
    },
  ];

  const legendItems = [
    { color: 'bg-sky-400', label: t.signalFlow.legend.micBus },
    { color: 'bg-emerald-400', label: t.signalFlow.legend.bgmBus },
    { color: 'bg-violet-400', label: t.signalFlow.legend.fxBus },
    { color: 'bg-amber-400', label: t.signalFlow.legend.masterBus },
    { color: 'bg-rose-500', label: t.signalFlow.legend.recorderBus },
  ];

  return (
    <section
      id="signal-flow"
      aria-labelledby="signal-flow-heading"
      className="relative py-16 sm:py-24 scroll-mt-20 border-t border-white/[0.06]"
    >
      <div className="mx-auto max-w-7xl px-4 sm:px-6 lg:px-8">
        <div className="max-w-3xl">
          <p className="studio-readout text-[11px] sm:text-xs font-semibold uppercase tracking-[0.18em] text-sky-400/90">
            {t.signalFlow.eyebrow}
          </p>
          <h2
            id="signal-flow-heading"
            className="mt-2.5 text-2xl sm:text-4xl font-bold tracking-tight text-slate-50"
          >
            {t.signalFlow.title}
          </h2>
          <p className="mt-3 text-sm sm:text-base leading-relaxed text-slate-400">
            {t.signalFlow.subtitle}
          </p>
        </div>

        {/* Studio Schematic Hardware Chassis */}
        <div className="mt-10 studio-panel rounded-2xl p-4 sm:p-6">
          {/* Interactive Ear-Return Mode Control Header */}
          <div className="flex flex-col lg:flex-row lg:items-center lg:justify-between gap-4 pb-5 border-b border-white/[0.08]">
            <div
              role="group"
              aria-label={lang === 'zh' ? '耳返监听模式切换' : 'Monitor Routing Mode'}
              className="inline-flex flex-wrap items-center gap-1.5 rounded-xl border border-white/10 bg-[#07090e] p-1.5 shadow-[inset_0_2px_6px_rgba(0,0,0,0.85)]"
            >
              <button
                type="button"
                data-testid="signal-mode-software"
                aria-pressed={monitorVocalEnabled}
                onClick={() => setMonitorVocalEnabled(true)}
                className={`inline-flex items-center gap-2 rounded-lg px-3.5 py-2 text-xs font-semibold transition-all cursor-pointer ${
                  monitorVocalEnabled
                    ? 'border border-sky-300/60 bg-sky-400 text-[#06090f] shadow-[0_0_16px_rgba(56,189,248,0.45)]'
                    : 'border border-transparent text-slate-300 hover:bg-white/[0.05] hover:text-white'
                }`}
              >
                <Volume2 className="h-3.5 w-3.5" aria-hidden="true" />
                <span>{softwareModeLabel}</span>
              </button>

              <button
                type="button"
                data-testid="signal-mode-hardware"
                aria-pressed={!monitorVocalEnabled}
                onClick={() => setMonitorVocalEnabled(false)}
                className={`inline-flex items-center gap-2 rounded-lg px-3.5 py-2 text-xs font-semibold transition-all cursor-pointer ${
                  !monitorVocalEnabled
                    ? 'border border-amber-300/60 bg-amber-400 text-[#06090f] shadow-[0_0_16px_rgba(245,158,11,0.45)]'
                    : 'border border-transparent text-slate-300 hover:bg-white/[0.05] hover:text-white'
                }`}
              >
                <VolumeX className="h-3.5 w-3.5" aria-hidden="true" />
                <span>{hardwareModeLabel}</span>
              </button>
            </div>

            {/* Live Bus Routing Telemetry Pills */}
            <div className="flex flex-wrap items-center gap-2.5">
              <div
                className={`inline-flex items-center gap-2 rounded-lg border px-3 py-1.5 text-xs font-medium ${
                  monitorVocalEnabled
                    ? 'border-sky-400/30 bg-sky-500/10 text-sky-200'
                    : 'border-amber-400/35 bg-amber-500/10 text-amber-200'
                }`}
              >
                <Headphones className="h-3.5 w-3.5 shrink-0" aria-hidden="true" />
                <span>{monitorStatusText}</span>
              </div>

              <div className="inline-flex items-center gap-2 rounded-lg border border-emerald-400/30 bg-emerald-500/10 px-3 py-1.5 text-xs font-medium text-emerald-200">
                <Radio className="h-3.5 w-3.5 shrink-0" aria-hidden="true" />
                <span>{streamStatusText}</span>
              </div>
            </div>
          </div>

          {/* Bus Color Legend */}
          <div className="mt-4 flex flex-wrap items-center gap-x-5 gap-y-2 text-xs text-slate-300">
            {legendItems.map((item) => (
              <span key={item.label} className="inline-flex items-center gap-2">
                <span className={`h-2 w-2 rounded-full ${item.color}`} aria-hidden="true" />
                <span>{item.label}</span>
              </span>
            ))}
          </div>

          {/* Recessed OLED Dual-Bus Signal Flow SVG Schematic */}
          <div className="mt-4 oled-screen rounded-xl p-3 sm:p-4 overflow-x-auto">
            <svg
              data-testid="signal-flow-svg"
              viewBox="0 0 1360 580"
              className="block w-full min-w-[820px] h-auto select-none"
              role="img"
              aria-label={t.signalFlow.title}
            >
              <defs>
                <marker id={arrowCyanId} markerWidth="7" markerHeight="7" refX="6" refY="3.5" orient="auto">
                  <path d="M 0 0.5 L 6.5 3.5 L 0 6.5 z" fill="#38bdf8" />
                </marker>
                <marker id={arrowEmeraldId} markerWidth="7" markerHeight="7" refX="6" refY="3.5" orient="auto">
                  <path d="M 0 0.5 L 6.5 3.5 L 0 6.5 z" fill="#10b981" />
                </marker>
                <marker id={arrowVioletId} markerWidth="7" markerHeight="7" refX="6" refY="3.5" orient="auto">
                  <path d="M 0 0.5 L 6.5 3.5 L 0 6.5 z" fill="#a78bfa" />
                </marker>
                <marker id={arrowCrimsonId} markerWidth="7" markerHeight="7" refX="6" refY="3.5" orient="auto">
                  <path d="M 0 0.5 L 6.5 3.5 L 0 6.5 z" fill="#f43f5e" />
                </marker>
                <marker id={arrowMutedId} markerWidth="7" markerHeight="7" refX="6" refY="3.5" orient="auto">
                  <path d="M 0 0.5 L 6.5 3.5 L 0 6.5 z" fill="#f59e0b" fillOpacity="0.6" />
                </marker>
              </defs>

              {/* Subtle Schematic Grid */}
              <rect x="0" y="0" width="1360" height="580" rx="8" fill="#06080d" />

              {/* 1. Mic Input -> Built-in DSP -> VST3/AU Rack -> Vocal Wet Submix */}
              <path
                d="M 234 75 L 270 75"
                fill="none"
                stroke="#38bdf8"
                strokeWidth="2.4"
                markerEnd={`url(#${arrowCyanId})`}
              />
              <path
                d="M 494 75 L 532 75"
                fill="none"
                stroke="#38bdf8"
                strokeWidth="2.4"
                markerEnd={`url(#${arrowCyanId})`}
              />
              <path
                d="M 756 75 C 778 75, 778 102, 794 102"
                fill="none"
                stroke="#38bdf8"
                strokeWidth="2.4"
                markerEnd={`url(#${arrowCyanId})`}
              />

              {/* Animated Pulse on Mic Main Chain */}
              <path
                d="M 234 75 L 270 75 M 494 75 L 532 75 M 756 75 C 778 75, 778 102, 794 102"
                fill="none"
                stroke="#bae6fd"
                strokeWidth="2.4"
                strokeDasharray="6 18"
                strokeLinecap="round"
              >
                <animate
                  attributeName="stroke-dashoffset"
                  from="24"
                  to="0"
                  dur="1.2s"
                  repeatCount="indefinite"
                />
              </path>

              {/* 2. Mic Input -> Pre-FX Dry Tap -> Multi-Stem Recorder (STEM 01 *_dry.wav + PDC) */}
              <path
                d="M 127 118 L 127 164"
                fill="none"
                stroke="#38bdf8"
                strokeWidth="2.2"
                markerEnd={`url(#${arrowCyanId})`}
              />
              <path
                d="M 127 256 L 127 512 Q 127 522 137 522 L 270 522"
                fill="none"
                stroke="#f43f5e"
                strokeWidth="2.2"
                strokeDasharray="6 4"
                markerEnd={`url(#${arrowCrimsonId})`}
              />
              <rect x="74" y="346" width="106" height="24" rx="5" fill="#180c12" stroke="#f43f5e" strokeOpacity="0.5" />
              <text
                x="127"
                y="362"
                textAnchor="middle"
                fill="#fda4af"
                fontSize="9.5"
                fontWeight="700"
                fontFamily="var(--font-studio-mono)"
              >
                *_dry.wav · PDC
              </text>

              {/* 3. VST Rack -> FX Send Bus -> Vocal Wet Submix (Violet Aux) */}
              <path
                d="M 647 118 L 647 164"
                fill="none"
                stroke="#a78bfa"
                strokeWidth="2.2"
                markerEnd={`url(#${arrowVioletId})`}
              />
              <path
                d="M 756 213 C 778 213, 778 138, 794 138"
                fill="none"
                stroke="#a78bfa"
                strokeWidth="2.2"
                markerEnd={`url(#${arrowVioletId})`}
              />
              <path
                d="M 647 118 L 647 164 M 756 213 C 778 213, 778 138, 794 138"
                fill="none"
                stroke="#ddd6fe"
                strokeWidth="2.2"
                strokeDasharray="5 16"
                strokeLinecap="round"
              >
                <animate
                  attributeName="stroke-dashoffset"
                  from="21"
                  to="0"
                  dur="1.4s"
                  repeatCount="indefinite"
                />
              </path>

              {/* 4. Vocal Sidechain Key -> Auto-Ducker */}
              <path
                d="M 466 118 L 466 142 Q 466 152 476 152 L 508 152 Q 518 152 518 162 L 518 326 Q 518 336 528 336 L 532 336"
                fill="none"
                stroke="#38bdf8"
                strokeOpacity="0.7"
                strokeWidth="1.6"
                strokeDasharray="4 4"
                markerEnd={`url(#${arrowCyanId})`}
              />
              <text
                x="514"
                y="244"
                textAnchor="end"
                fill="#7dd3fc"
                fontSize="9"
                fontFamily="var(--font-studio-mono)"
              >
                SIDECHAIN
              </text>

              {/* 5. BGM Player -> Auto-Ducker -> Monitor Bus & Stream Bus (Always Active!) */}
              <path
                d="M 494 357 L 532 357"
                fill="none"
                stroke="#10b981"
                strokeWidth="2.4"
                markerEnd={`url(#${arrowEmeraldId})`}
              />
              {/* BGM to Monitor Bus */}
              <path
                d="M 756 340 C 858 340, 1020 128, 1118 128"
                fill="none"
                stroke="#10b981"
                strokeWidth="2.2"
                markerEnd={`url(#${arrowEmeraldId})`}
              />
              {/* BGM to Stream Bus */}
              <path
                d="M 756 364 L 1118 352"
                fill="none"
                stroke="#10b981"
                strokeWidth="2.4"
                markerEnd={`url(#${arrowEmeraldId})`}
              />
              <path
                d="M 494 357 L 532 357 M 756 340 C 858 340, 1020 128, 1118 128 M 756 364 L 1118 352"
                fill="none"
                stroke="#a7f3d0"
                strokeWidth="2.2"
                strokeDasharray="6 20"
                strokeLinecap="round"
              >
                <animate
                  attributeName="stroke-dashoffset"
                  from="26"
                  to="0"
                  dur="1.5s"
                  repeatCount="indefinite"
                />
              </path>

              {/* 6. Vocal Wet Submix -> Monitor Bus (Toggleable Ear-Return Gate!) */}
              <path
                data-testid="signal-path-vocal-to-monitor"
                data-vocal-to-monitor={monitorVocalEnabled ? 'active' : 'muted'}
                d="M 1016 98 L 1118 82"
                fill="none"
                stroke={monitorVocalEnabled ? '#38bdf8' : '#f59e0b'}
                strokeOpacity={monitorVocalEnabled ? 1 : 0.4}
                strokeWidth={monitorVocalEnabled ? '2.8' : '2'}
                strokeDasharray={monitorVocalEnabled ? undefined : '6 6'}
                markerEnd={monitorVocalEnabled ? `url(#${arrowCyanId})` : `url(#${arrowMutedId})`}
              />
              {monitorVocalEnabled && (
                <path
                  d="M 1016 98 L 1118 82"
                  fill="none"
                  stroke="#e0f2fe"
                  strokeWidth="2.6"
                  strokeDasharray="5 16"
                  strokeLinecap="round"
                >
                  <animate
                    attributeName="stroke-dashoffset"
                    from="21"
                    to="0"
                    dur="1s"
                    repeatCount="indefinite"
                  />
                </path>
              )}

              {/* Ear-Return Gate Switch Pill in Corridor */}
              <g>
                <rect
                  x="1032"
                  y="62"
                  width="76"
                  height="22"
                  rx="6"
                  fill={monitorVocalEnabled ? '#0c2233' : '#241608'}
                  stroke={monitorVocalEnabled ? '#38bdf8' : '#f59e0b'}
                  strokeWidth="1.1"
                />
                <text
                  x="1070"
                  y="76.5"
                  textAnchor="middle"
                  fill={monitorVocalEnabled ? '#7dd3fc' : '#fcd34d'}
                  fontSize="9"
                  fontWeight="700"
                  fontFamily="var(--font-studio-mono)"
                >
                  {monitorVocalEnabled ? 'MON: ON' : 'MON: MUTE'}
                </text>
              </g>

              {/* 7. Vocal Wet Submix -> Stream Bus (ALWAYS ACTIVE!) */}
              <path
                data-testid="signal-path-vocal-to-stream"
                data-vocal-to-stream="active"
                d="M 1016 134 C 1068 134, 1066 298, 1118 298"
                fill="none"
                stroke="#38bdf8"
                strokeWidth="2.8"
                markerEnd={`url(#${arrowCyanId})`}
              />
              <path
                d="M 1016 134 C 1068 134, 1066 298, 1118 298"
                fill="none"
                stroke="#e0f2fe"
                strokeWidth="2.6"
                strokeDasharray="6 18"
                strokeLinecap="round"
              >
                <animate
                  attributeName="stroke-dashoffset"
                  from="24"
                  to="0"
                  dur="1.05s"
                  repeatCount="indefinite"
                />
              </path>

              {/* 8. Wet Submix & Stream Bus -> Multi-Stem Recorder (STEM 02 *_wet.wav, STEM 03 *_mix.wav) */}
              <path
                d="M 908 164 L 908 462"
                fill="none"
                stroke="#06080d"
                strokeWidth="6"
              />
              <path
                d="M 908 164 L 908 462"
                fill="none"
                stroke="#f43f5e"
                strokeWidth="2.2"
                strokeDasharray="6 4"
                markerEnd={`url(#${arrowCrimsonId})`}
              />
              <rect x="862" y="388" width="92" height="22" rx="5" fill="#180c12" stroke="#f43f5e" strokeOpacity="0.5" />
              <text
                x="908"
                y="402.5"
                textAnchor="middle"
                fill="#fda4af"
                fontSize="9.5"
                fontWeight="700"
                fontFamily="var(--font-studio-mono)"
              >
                *_wet.wav
              </text>

              <path
                d="M 1232 380 L 1232 512 Q 1232 522 1222 522 L 1022 522"
                fill="none"
                stroke="#f43f5e"
                strokeWidth="2.2"
                strokeDasharray="6 4"
                markerEnd={`url(#${arrowCrimsonId})`}
              />
              <rect x="1082" y="510" width="94" height="22" rx="5" fill="#180c12" stroke="#f43f5e" strokeOpacity="0.5" />
              <text
                x="1129"
                y="524.5"
                textAnchor="middle"
                fill="#fda4af"
                fontSize="9.5"
                fontWeight="700"
                fontFamily="var(--font-studio-mono)"
              >
                *_mix.wav
              </text>

              {/* Render All 11 Studio Hardware Signal Nodes */}
              {nodes.map((node) => (
                <SignalNodeSvg
                  key={node.id}
                  node={node}
                  dimmed={false}
                />
              ))}

              {/* Monitor Bus Dynamic Vocal Status Chip inside Monitor Box */}
              <g>
                <rect
                  x="1136"
                  y="124"
                  width="192"
                  height="20"
                  rx="4"
                  fill={monitorVocalEnabled ? '#0c2233' : '#241608'}
                  stroke={monitorVocalEnabled ? '#38bdf8' : '#f59e0b'}
                  strokeOpacity="0.55"
                />
                <text
                  x="1232"
                  y="137.5"
                  textAnchor="middle"
                  fill={monitorVocalEnabled ? '#7dd3fc' : '#fcd34d'}
                  fontSize="9.5"
                  fontWeight="700"
                  fontFamily="var(--font-studio-mono)"
                >
                  {monitorVocalEnabled ? 'VOCAL: ACTIVE · BGM: ON' : 'VOCAL: MUTED · BGM: ON'}
                </text>
              </g>

              {/* Stream Bus Always-Live Status Chip inside Stream Box */}
              <g>
                <rect
                  x="1136"
                  y="350"
                  width="192"
                  height="20"
                  rx="4"
                  fill="#072219"
                  stroke="#10b981"
                  strokeOpacity="0.6"
                />
                <text
                  x="1232"
                  y="363.5"
                  textAnchor="middle"
                  fill="#6ee7b7"
                  fontSize="9.5"
                  fontWeight="700"
                  fontFamily="var(--font-studio-mono)"
                >
                  VOCAL: ACTIVE · STREAM: LIVE
                </text>
              </g>
            </svg>
          </div>

          {/* Technical Explanation Callouts */}
          <div className="mt-5 grid grid-cols-1 md:grid-cols-2 gap-4">
            <div className="rounded-xl border border-sky-400/20 bg-[#0b0f18] p-4">
              <h3 className="text-sm font-bold text-sky-300">
                {t.signalFlow.callouts.monitorIsolationTitle}
              </h3>
              <p className="mt-1.5 text-xs sm:text-sm leading-relaxed text-slate-400">
                {t.signalFlow.callouts.monitorIsolationBody}
              </p>
            </div>

            <div className="rounded-xl border border-rose-400/20 bg-[#0b0f18] p-4">
              <h3 className="text-sm font-bold text-rose-300">
                {t.signalFlow.callouts.pdcAlignmentTitle}
              </h3>
              <p className="mt-1.5 text-xs sm:text-sm leading-relaxed text-slate-400">
                {t.signalFlow.callouts.pdcAlignmentBody}
              </p>
            </div>
          </div>
        </div>
      </div>
    </section>
  );
}
