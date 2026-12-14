import React, { useId, useState } from 'react';
import { Activity, Check, Copy, ExternalLink, Terminal } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { getCopyStatusLabel, useCopyFeedback } from '../utils/clipboard';
import type { VisitorOs } from '../utils/platform';

export interface StreamingGuideProps {
  visitorOs: VisitorOs;
}

type GuidePlatform = 'macos' | 'windows';

export function StreamingGuide({ visitorOs }: StreamingGuideProps): React.JSX.Element {
  const { lang, t } = useI18n();
  const [activeTab, setActiveTab] = useState<GuidePlatform>(() =>
    visitorOs === 'windows' ? 'windows' : 'macos'
  );
  const { status: copyStatus, copy } = useCopyFeedback();
  const panelId = useId();

  const activePlatform = t.streamingGuide.tabs[activeTab];
  const copyLabel = getCopyStatusLabel(
    copyStatus,
    lang,
    t.download.source.copyButton,
    t.download.source.copiedButton
  );

  return (
    <section
      id="streaming-guide"
      aria-labelledby="streaming-guide-heading"
      className="relative py-16 sm:py-24 scroll-mt-20 border-t border-white/[0.06]"
    >
      <div className="mx-auto max-w-7xl px-4 sm:px-6 lg:px-8">
        <div className="flex flex-col lg:flex-row lg:items-end lg:justify-between gap-6">
          <div className="max-w-3xl">
            <p className="studio-readout text-[11px] sm:text-xs font-semibold uppercase tracking-[0.18em] text-emerald-400/90">
              {t.streamingGuide.eyebrow}
            </p>
            <h2
              id="streaming-guide-heading"
              className="mt-2.5 text-2xl sm:text-4xl font-bold tracking-tight text-slate-50"
            >
              {t.streamingGuide.title}
            </h2>
            <p className="mt-3 text-sm sm:text-base leading-relaxed text-slate-400">
              {t.streamingGuide.subtitle}
            </p>
          </div>

          {/* macOS (BlackHole 2ch) | Windows (VB-CABLE) Segmented Tab Switcher */}
          <div
            role="tablist"
            aria-label={lang === 'zh' ? '选择推流操作系统平台' : 'Select Streaming OS'}
            className="inline-flex self-start lg:self-auto items-center gap-1 rounded-xl border border-white/10 bg-[#07090e] p-1.5 shadow-[inset_0_2px_6px_rgba(0,0,0,0.85)]"
          >
            {(['macos', 'windows'] as const).map((platformKey) => {
              const isSelected = activeTab === platformKey;
              return (
                <button
                  key={platformKey}
                  type="button"
                  role="tab"
                  aria-selected={isSelected}
                  aria-controls={panelId}
                  data-testid={`guide-tab-${platformKey}`}
                  onClick={() => setActiveTab(platformKey)}
                  className={`rounded-lg px-4 py-2 text-xs font-semibold transition-all cursor-pointer ${
                    isSelected
                      ? 'border border-emerald-300/55 bg-emerald-400 text-[#06090f] shadow-[0_0_16px_rgba(16,185,129,0.45)]'
                      : 'border border-transparent text-slate-300 hover:bg-white/[0.05] hover:text-white'
                  }`}
                >
                  {t.streamingGuide.tabs[platformKey].label}
                </button>
              );
            })}
          </div>
        </div>

        {/* Active Platform Setup Panel */}
        <div
          id={panelId}
          role="tabpanel"
          aria-label={activePlatform.label}
          className="mt-8 studio-panel rounded-2xl p-5 sm:p-6"
        >
          {/* Driver Header Strip */}
          <div className="flex flex-wrap items-center justify-between gap-3 pb-5 border-b border-white/[0.08]">
            <div className="flex flex-wrap items-center gap-3">
              <span className="studio-readout inline-flex items-center gap-1.5 rounded-md border border-emerald-400/30 bg-emerald-500/10 px-2.5 py-1 text-[11px] font-semibold text-emerald-300">
                <span className="h-1.5 w-1.5 rounded-full led-emerald" aria-hidden="true" />
                {activePlatform.badge}
              </span>
              <span className="text-sm font-semibold text-slate-200">
                {activePlatform.driverName}
              </span>
            </div>

            <a
              href={activePlatform.driverUrl}
              target="_blank"
              rel="noopener noreferrer"
              className="inline-flex items-center gap-1.5 rounded-lg border border-white/10 bg-[#0d111a] px-3 py-1.5 text-xs font-medium text-sky-300 transition-colors hover:border-sky-400/40 hover:text-sky-200"
            >
              <span>{activePlatform.driverCta}</span>
              <ExternalLink className="h-3.5 w-3.5" aria-hidden="true" />
            </a>
          </div>

          {/* 3-Step Cards Grid */}
          <div className="mt-6 grid grid-cols-1 md:grid-cols-3 gap-5">
            {activePlatform.steps.map((step, index) => {
              const isCommandStep = index === 0;
              return (
                <div
                  key={step.stepNumber}
                  data-testid={`guide-step-${step.stepNumber}`}
                  className="relative overflow-hidden rounded-xl border border-white/[0.08] bg-[#0b0e16] p-5 flex flex-col justify-between shadow-[inset_0_1px_0_rgba(255,255,255,0.06)]"
                >
                  <div>
                    <div className="flex items-center justify-between gap-2">
                      <span className="studio-readout inline-flex h-7 items-center rounded-md border border-emerald-400/30 bg-emerald-500/10 px-2.5 text-xs font-bold text-emerald-300">
                        STEP {step.stepNumber}
                      </span>
                      <span className="h-1.5 w-1.5 rounded-full bg-emerald-400/70" aria-hidden="true" />
                    </div>

                    <h3 className="mt-3.5 text-base font-bold text-slate-100">{step.title}</h3>
                    <p className="mt-2 text-xs sm:text-sm leading-relaxed text-slate-400">
                      {step.description}
                    </p>
                  </div>

                  {/* Terminal / Route Code Readout */}
                  <div className="mt-4 rounded-lg border border-white/[0.08] bg-[#05070b] p-3">
                    <div className="flex items-start justify-between gap-2">
                      <div className="flex items-start gap-2 min-w-0">
                        <Terminal
                          className="mt-0.5 h-3.5 w-3.5 shrink-0 text-emerald-400/80"
                          aria-hidden="true"
                        />
                        <code className="studio-readout break-all text-xs leading-relaxed text-emerald-200">
                          {step.codeOrRoute}
                        </code>
                      </div>

                      {isCommandStep && (
                        <button
                          type="button"
                          data-testid="streaming-copy-btn"
                          onClick={() => void copy(step.codeOrRoute)}
                          aria-live="polite"
                          className={`inline-flex shrink-0 items-center gap-1 rounded-md border px-2 py-1 text-[11px] font-medium transition-colors cursor-pointer ${
                            copyStatus === 'copied'
                              ? 'border-emerald-400/50 bg-emerald-500/15 text-emerald-300'
                              : copyStatus === 'unavailable'
                                ? 'border-amber-400/45 bg-amber-500/15 text-amber-200'
                                : 'border-white/10 bg-[#121620] text-slate-300 hover:border-white/25 hover:text-white'
                          }`}
                        >
                          {copyStatus === 'copied' ? (
                            <Check className="h-3 w-3" aria-hidden="true" />
                          ) : (
                            <Copy className="h-3 w-3" aria-hidden="true" />
                          )}
                          <span>{copyLabel}</span>
                        </button>
                      )}
                    </div>
                  </div>
                </div>
              );
            })}
          </div>

          {/* PI Adaptive Clock-Drift Bridge Callout */}
          <div className="mt-6 rounded-xl border border-sky-400/20 bg-gradient-to-r from-sky-500/[0.07] via-[#0b0f18] to-emerald-500/[0.06] p-4 sm:p-5">
            <div className="flex flex-col sm:flex-row sm:items-start gap-3.5">
              <span className="flex h-9 w-9 shrink-0 items-center justify-center rounded-xl border border-sky-400/30 bg-sky-500/10 text-sky-300">
                <Activity className="h-4 w-4" aria-hidden="true" />
              </span>
              <div>
                <span className="studio-readout inline-block rounded border border-sky-400/30 bg-sky-500/10 px-2 py-0.5 text-[10px] font-semibold tracking-wider text-sky-300">
                  {t.streamingGuide.driftBridgeCallout.badge}
                </span>
                <h3 className="mt-2 text-sm sm:text-base font-bold text-slate-100">
                  {t.streamingGuide.driftBridgeCallout.title}
                </h3>
                <p className="mt-1 text-xs sm:text-sm leading-relaxed text-slate-400">
                  {t.streamingGuide.driftBridgeCallout.description}
                </p>
              </div>
            </div>
          </div>
        </div>
      </div>
    </section>
  );
}
