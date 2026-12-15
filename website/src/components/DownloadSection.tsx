import React, { useId, useState } from 'react';
import {
  Check,
  Copy,
  Cpu,
  Download,
  ExternalLink,
  HardDriveDownload,
  Monitor,
  ShieldCheck,
  Terminal,
} from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import type { PlatformDownloadCardTranslation } from '../i18n/translations';
import { getCopyStatusLabel, useCopyFeedback } from '../utils/clipboard';
import type { ReleaseDownloads, VisitorOs } from '../utils/platform';

export interface DownloadSectionProps {
  visitorOs: VisitorOs;
  downloads: ReleaseDownloads;
}

type BuildTab = 'macos' | 'windows';

interface PlatformCardConfig {
  id: 'macos' | 'windows';
  archBadge: string;
  downloadUrl: string;
  isDirect: boolean;
  isRecommended: boolean;
  copy: PlatformDownloadCardTranslation;
  testId: string;
  accent: 'cyan' | 'emerald';
}

function PlatformDownloadCard({
  config,
  recommendedBadge,
  directBadge,
  releasePageBadge,
  version,
  releasesPageUrl,
  actionsPageUrl,
  releasesLabel,
  actionsLabel,
}: {
  config: PlatformCardConfig;
  recommendedBadge: string;
  directBadge: string;
  releasePageBadge: string;
  version: string;
  releasesPageUrl: string;
  actionsPageUrl: string;
  releasesLabel: string;
  actionsLabel: string;
}): React.JSX.Element {
  const isCyan = config.accent === 'cyan';
  const cardBorder = config.isRecommended
    ? 'border-sky-400/45 shadow-[inset_0_1px_0_rgba(255,255,255,0.16),0_0_32px_-8px_rgba(56,189,248,0.35)]'
    : 'border-white/[0.08]';

  const topBarClass = isCyan
    ? 'bg-sky-400 shadow-[0_0_12px_rgba(56,189,248,0.85)]'
    : 'bg-emerald-400 shadow-[0_0_12px_rgba(16,185,129,0.85)]';

  const ctaClass = config.isRecommended
    ? 'border border-sky-200/60 bg-gradient-to-b from-sky-300 to-sky-400 text-[#06090f] shadow-[inset_0_1px_0_rgba(255,255,255,0.65),0_0_24px_-4px_rgba(56,189,248,0.52)] hover:from-sky-200 hover:to-sky-300'
    : 'studio-panel-elevated text-slate-100 hover:border-sky-400/45 hover:text-white';

  return (
    <article
      data-testid={`download-card-${config.id}`}
      data-recommended={config.isRecommended ? 'true' : 'false'}
      className={`studio-panel relative overflow-hidden rounded-2xl p-6 flex flex-col justify-between transition-all ${cardBorder}`}
    >
      <div aria-hidden="true" className={`absolute inset-x-0 top-0 h-[3px] ${topBarClass}`} />

      <div>
        <div className="flex flex-wrap items-center justify-between gap-2 pt-1">
          <div className="flex items-center gap-2.5">
            <span
              className={`flex h-10 w-10 items-center justify-center rounded-xl border ${
                isCyan
                  ? 'border-sky-400/30 bg-sky-500/10 text-sky-300'
                  : 'border-emerald-400/30 bg-emerald-500/10 text-emerald-300'
              }`}
            >
              {config.id === 'macos' ? (
                <HardDriveDownload className="h-5 w-5" aria-hidden="true" />
              ) : (
                <Monitor className="h-5 w-5" aria-hidden="true" />
              )}
            </span>

            <div>
              <div className="flex items-center gap-2">
                <h3 className="text-xl font-bold text-slate-50">{config.copy.osName}</h3>
                <span className="studio-readout rounded border border-white/10 bg-[#080b12] px-2 py-0.5 text-[10px] font-semibold text-slate-300">
                  {version}
                </span>
              </div>
              <p className="studio-readout text-[11px] text-slate-400">{config.archBadge}</p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-1.5">
            {config.isRecommended && (
              <span className="rounded-md border border-sky-400/40 bg-sky-500/15 px-2 py-0.5 text-[10px] font-bold uppercase tracking-wider text-sky-300">
                {recommendedBadge}
              </span>
            )}
            <span
              className={`studio-readout rounded-md border px-2 py-0.5 text-[10px] font-semibold ${
                config.isDirect
                  ? 'border-emerald-400/35 bg-emerald-500/10 text-emerald-300'
                  : 'border-amber-400/30 bg-amber-500/10 text-amber-200'
              }`}
            >
              {config.isDirect ? directBadge : releasePageBadge}
            </span>
          </div>
        </div>

        <p className="mt-4 text-sm leading-relaxed text-slate-300">{config.copy.subtitle}</p>

        {/* Technical Metadata Strip */}
        <div className="mt-4 grid grid-cols-1 sm:grid-cols-2 gap-2.5 rounded-xl border border-white/[0.06] bg-[#070a10] p-3.5 text-xs">
          <div>
            <span className="block studio-readout text-[10px] uppercase tracking-wider text-slate-500">
              {config.copy.packageFormat}
            </span>
            <span className="mt-0.5 block studio-readout font-semibold text-slate-200">
              {config.copy.assetFileName}
            </span>
          </div>
          <div>
            <span className="block studio-readout text-[10px] uppercase tracking-wider text-slate-500">
              OS TARGET
            </span>
            <span className="mt-0.5 block font-medium text-slate-300">
              {config.copy.requirements}
            </span>
          </div>
        </div>
      </div>

      <div className="mt-6 space-y-3">
        <a
          href={config.downloadUrl}
          data-testid={config.testId}
          target="_blank"
          rel="noopener noreferrer"
          className={`flex w-full items-center justify-center gap-2 rounded-xl px-5 py-3 text-sm font-semibold transition-all ${ctaClass}`}
        >
          <Download className="h-4 w-4 shrink-0" aria-hidden="true" />
          <span>{config.isDirect ? config.copy.ctaDirect : config.copy.ctaFallback}</span>
        </a>

        <div className="flex flex-wrap items-center justify-between gap-2 text-xs text-slate-400">
          <a
            href={releasesPageUrl}
            target="_blank"
            rel="noopener noreferrer"
            className="inline-flex items-center gap-1 hover:text-sky-300 transition-colors"
          >
            <span>{releasesLabel}</span>
            <ExternalLink className="h-3 w-3 opacity-75" aria-hidden="true" />
          </a>

          <a
            href={actionsPageUrl}
            target="_blank"
            rel="noopener noreferrer"
            className="inline-flex items-center gap-1 hover:text-sky-300 transition-colors"
          >
            <Cpu className="h-3.5 w-3.5" aria-hidden="true" />
            <span>{actionsLabel}</span>
            <ExternalLink className="h-3 w-3 opacity-75" aria-hidden="true" />
          </a>
        </div>
      </div>
    </article>
  );
}

export function DownloadSection({
  visitorOs,
  downloads,
}: DownloadSectionProps): React.JSX.Element {
  const { lang, t } = useI18n();
  const [buildTab, setBuildTab] = useState<BuildTab>(() =>
    visitorOs === 'windows' ? 'windows' : 'macos'
  );
  const sourceCopy = useCopyFeedback();
  const asioCopy = useCopyFeedback();
  const xattrCopy = useCopyFeedback();
  const terminalPanelId = useId();

  // Check per-platform URLs independently against releasesPageUrl (Task 2 reviewer advice)
  const isMacDirect = downloads.macosUrl !== downloads.releasesPageUrl;
  const isWinDirect = downloads.windowsUrl !== downloads.releasesPageUrl;

  const platformCards: PlatformCardConfig[] = [
    {
      id: 'macos',
      archBadge: 'Apple Silicon & Intel · Universal',
      downloadUrl: downloads.macosUrl,
      isDirect: isMacDirect,
      isRecommended: visitorOs === 'macos',
      copy: t.download.macos,
      testId: 'download-card-macos-cta',
      accent: 'cyan',
    },
    {
      id: 'windows',
      archBadge: 'x64 · WASAPI / Optional ASIO',
      downloadUrl: downloads.windowsUrl,
      isDirect: isWinDirect,
      isRecommended: visitorOs === 'windows',
      copy: t.download.windows,
      testId: 'download-card-windows-cta',
      accent: 'emerald',
    },
  ];

  const activeCommands =
    buildTab === 'windows' ? t.download.source.windowsCommands : t.download.source.macosCommands;

  const sourceCopyLabel = getCopyStatusLabel(
    sourceCopy.status,
    lang,
    t.download.source.copyButton,
    t.download.source.copiedButton
  );

  const asioCopyLabel = getCopyStatusLabel(
    asioCopy.status,
    lang,
    t.download.source.copyButton,
    t.download.source.copiedButton
  );

  const xattrCopyLabel = getCopyStatusLabel(
    xattrCopy.status,
    lang,
    t.download.source.copyButton,
    t.download.source.copiedButton
  );

  return (
    <section
      id="download"
      aria-labelledby="download-heading"
      className="relative py-16 sm:py-24 scroll-mt-20 border-t border-white/[0.06]"
    >
      <div className="mx-auto max-w-7xl px-4 sm:px-6 lg:px-8">
        <div className="max-w-3xl">
          <p className="studio-readout text-[11px] sm:text-xs font-semibold uppercase tracking-[0.18em] text-sky-400/90">
            {t.download.eyebrow}
          </p>
          <h2
            id="download-heading"
            className="mt-2.5 text-2xl sm:text-4xl font-bold tracking-tight text-slate-50"
          >
            {t.download.title}
          </h2>
          <p className="mt-3 text-sm sm:text-base leading-relaxed text-slate-400">
            {t.download.subtitle}
          </p>
        </div>

        {/* Side-by-Side macOS Universal & Windows x64 Binary Cards */}
        <div className="mt-10 grid grid-cols-1 md:grid-cols-2 gap-6">
          {platformCards.map((card) => (
            <PlatformDownloadCard
              key={card.id}
              config={card}
              recommendedBadge={t.download.recommendedBadge}
              directBadge={t.download.directDownloadBadge}
              releasePageBadge={t.download.releasePageBadge}
              version={downloads.version}
              releasesPageUrl={downloads.releasesPageUrl}
              actionsPageUrl={downloads.actionsPageUrl}
              releasesLabel={t.footer.links.releases}
              actionsLabel={t.footer.links.actions}
            />
          ))}
        </div>

        {/* CI Artifact Fallback Strip */}
        <div className="mt-5 rounded-xl border border-white/[0.08] bg-[#0b0e16] px-4 py-3 text-xs sm:text-sm text-slate-400 flex flex-wrap items-center gap-1.5">
          <Cpu className="h-4 w-4 text-sky-400 shrink-0 mr-1" aria-hidden="true" />
          <span>{t.download.ciFallbackPrefix}</span>
          <a
            href={downloads.actionsPageUrl}
            target="_blank"
            rel="noopener noreferrer"
            className="inline-flex items-center gap-1 font-semibold text-sky-300 underline decoration-sky-400/35 underline-offset-4 hover:text-sky-200"
          >
            <span>{t.download.ciFallbackLink}</span>
            <ExternalLink className="h-3 w-3" aria-hidden="true" />
          </a>
          <span>{t.download.ciFallbackSuffix}</span>
        </div>

        {/* 10-Second First-Launch Gatekeeper & SmartScreen Guide */}
        <div
          data-testid="first-launch-guide"
          className="mt-6 studio-panel rounded-2xl border-emerald-400/20 p-5 sm:p-6"
        >
          <div className="flex flex-wrap items-center gap-2">
            <span className="inline-flex items-center gap-1.5 rounded-full border border-emerald-400/35 bg-emerald-500/10 px-2.5 py-0.5 text-[11px] font-semibold studio-readout text-emerald-300">
              <ShieldCheck className="h-3.5 w-3.5" aria-hidden="true" />
              <span>{t.download.firstLaunch.badge}</span>
            </span>
          </div>
          <h3 className="mt-2.5 text-lg sm:text-xl font-bold text-slate-100">
            {t.download.firstLaunch.title}
          </h3>
          <p className="mt-1.5 text-xs sm:text-sm leading-relaxed text-slate-400">
            {t.download.firstLaunch.subtitle}
          </p>

          <div className="mt-5 grid grid-cols-1 lg:grid-cols-2 gap-4">
            <div className="rounded-xl border border-white/[0.07] bg-[#080b12] p-4">
              <h4 className="text-sm font-bold text-sky-300">
                {t.download.firstLaunch.macosTitle}
              </h4>
              <ol className="mt-2.5 space-y-2 text-xs leading-relaxed text-slate-300">
                {t.download.firstLaunch.macosSteps.map((step) => (
                  <li key={step}>{step}</li>
                ))}
              </ol>
              <div className="mt-3 flex items-center justify-between gap-2 rounded-lg border border-white/[0.08] bg-[#05070b] px-3 py-2">
                <code className="studio-readout text-[11px] sm:text-xs text-sky-200 break-all">
                  {t.download.firstLaunch.macosCommand}
                </code>
                <button
                  type="button"
                  data-testid="xattr-copy-btn"
                  onClick={() => void xattrCopy.copy(t.download.firstLaunch.macosCommand)}
                  aria-live="polite"
                  className="inline-flex shrink-0 items-center gap-1 rounded border border-white/10 bg-[#121620] px-2 py-1 text-[11px] font-medium text-slate-300 hover:border-white/25 hover:text-white cursor-pointer"
                >
                  {xattrCopy.status === 'copied' ? (
                    <Check className="h-3 w-3 text-emerald-300" aria-hidden="true" />
                  ) : (
                    <Copy className="h-3 w-3" aria-hidden="true" />
                  )}
                  <span>{xattrCopyLabel}</span>
                </button>
              </div>
            </div>

            <div className="rounded-xl border border-white/[0.07] bg-[#080b12] p-4 flex flex-col justify-between">
              <div>
                <h4 className="text-sm font-bold text-emerald-300">
                  {t.download.firstLaunch.windowsTitle}
                </h4>
                <ol className="mt-2.5 space-y-2 text-xs leading-relaxed text-slate-300">
                  {t.download.firstLaunch.windowsSteps.map((step) => (
                    <li key={step}>{step}</li>
                  ))}
                </ol>
              </div>
              <p className="mt-4 rounded-lg border border-emerald-400/20 bg-emerald-500/[0.06] px-3 py-2 text-[11px] leading-relaxed text-emerald-200/90">
                {t.download.firstLaunch.checksumNote}
              </p>
            </div>
          </div>

          {/* Real Desktop UI Screenshots */}
          <div className="mt-6 border-t border-white/[0.06] pt-5">
            <p className="studio-readout text-[11px] font-semibold uppercase tracking-wider text-slate-400">
              {t.download.firstLaunch.galleryTitle}
            </p>
            <div className="mt-3 grid grid-cols-1 lg:grid-cols-12 gap-4">
              <figure className="lg:col-span-7 overflow-hidden rounded-xl border border-white/[0.08] bg-[#06080d]">
                <img
                  src="./screenshot-main.png"
                  alt={t.download.firstLaunch.mainScreenshotAlt}
                  loading="lazy"
                  className="w-full h-auto block"
                />
                <figcaption className="border-t border-white/[0.06] px-3.5 py-2 text-[11px] text-slate-400">
                  {t.download.firstLaunch.mainScreenshotCaption}
                </figcaption>
              </figure>
              <figure className="lg:col-span-5 overflow-hidden rounded-xl border border-white/[0.08] bg-[#06080d]">
                <img
                  src="./screenshot-ai-tuning.png"
                  alt={t.download.firstLaunch.aiScreenshotAlt}
                  loading="lazy"
                  className="w-full h-auto block"
                />
                <figcaption className="border-t border-white/[0.06] px-3.5 py-2 text-[11px] text-slate-400">
                  {t.download.firstLaunch.aiScreenshotCaption}
                </figcaption>
              </figure>
            </div>
          </div>
        </div>

        {/* CMake Build-from-Source Terminal Card */}
        <div className="mt-8 studio-panel rounded-2xl p-5 sm:p-6">
          <div className="flex flex-col lg:flex-row lg:items-start lg:justify-between gap-6">
            <div className="max-w-2xl">
              <div className="flex items-center gap-2.5">
                <span className="flex h-8 w-8 items-center justify-center rounded-lg border border-violet-400/30 bg-violet-500/10 text-violet-300">
                  <Terminal className="h-4 w-4" aria-hidden="true" />
                </span>
                <h3 className="text-lg sm:text-xl font-bold text-slate-100">
                  {t.download.source.title}
                </h3>
              </div>
              <p className="mt-2 text-xs sm:text-sm leading-relaxed text-slate-400">
                {t.download.source.subtitle}
              </p>

              <div className="mt-4">
                <p className="studio-readout text-[11px] font-semibold uppercase tracking-wider text-slate-400">
                  {t.download.source.requirementsTitle}
                </p>
                <ul className="mt-2 flex flex-wrap gap-2">
                  {t.download.source.requirements.map((req) => (
                    <li
                      key={req}
                      className="rounded-lg border border-white/[0.08] bg-[#080b12] px-2.5 py-1 text-xs text-slate-300"
                    >
                      {req}
                    </li>
                  ))}
                </ul>
              </div>
            </div>

            {/* Source OS Tabs */}
            <div
              role="tablist"
              aria-label={lang === 'zh' ? '源码编译平台命令' : 'Source Build Platform'}
              className="inline-flex self-start items-center gap-1 rounded-xl border border-white/10 bg-[#07090e] p-1 shadow-[inset_0_2px_6px_rgba(0,0,0,0.85)]"
            >
              {(
                [
                  { id: 'macos', label: t.download.source.macosTab },
                  { id: 'windows', label: t.download.source.windowsTab },
                ] as const
              ).map((tab) => {
                const isSelected = buildTab === tab.id;
                return (
                  <button
                    key={tab.id}
                    type="button"
                    role="tab"
                    aria-selected={isSelected}
                    aria-controls={terminalPanelId}
                    onClick={() => setBuildTab(tab.id)}
                    className={`rounded-lg px-3.5 py-1.5 text-xs font-semibold studio-readout transition-all cursor-pointer ${
                      isSelected
                        ? 'border border-sky-300/50 bg-sky-400 text-[#06090f] shadow-[0_0_14px_rgba(56,189,248,0.4)]'
                        : 'border border-transparent text-slate-300 hover:bg-white/[0.05] hover:text-white'
                    }`}
                  >
                    {tab.label}
                  </button>
                );
              })}
            </div>
          </div>

          {/* Recessed Terminal Viewport */}
          <div
            id={terminalPanelId}
            role="tabpanel"
            className="mt-5 overflow-hidden rounded-xl border border-white/[0.08] bg-[#06080d] shadow-[inset_0_2px_10px_rgba(0,0,0,0.9)]"
          >
            <div className="flex items-center justify-between border-b border-white/[0.06] bg-[#0c1018] px-4 py-2.5">
              <div className="flex items-center gap-2">
                <span className="h-2.5 w-2.5 rounded-full bg-rose-500/75" aria-hidden="true" />
                <span className="h-2.5 w-2.5 rounded-full bg-amber-400/75" aria-hidden="true" />
                <span className="h-2.5 w-2.5 rounded-full bg-emerald-400/75" aria-hidden="true" />
                <span className="ml-2 studio-readout text-[11px] text-slate-400">
                  {buildTab === 'windows' ? 'powershell — CMake' : 'zsh — CMake'}
                </span>
              </div>

              <button
                type="button"
                data-testid="source-copy-btn"
                onClick={() => void sourceCopy.copy(activeCommands)}
                aria-live="polite"
                className={`inline-flex items-center gap-1.5 rounded-md border px-2.5 py-1 text-[11px] font-medium transition-colors cursor-pointer ${
                  sourceCopy.status === 'copied'
                    ? 'border-emerald-400/50 bg-emerald-500/15 text-emerald-300'
                    : sourceCopy.status === 'unavailable'
                      ? 'border-amber-400/45 bg-amber-500/15 text-amber-200'
                      : 'border-white/10 bg-[#141824] text-slate-300 hover:border-white/25 hover:text-white'
                }`}
              >
                {sourceCopy.status === 'copied' ? (
                  <Check className="h-3.5 w-3.5" aria-hidden="true" />
                ) : (
                  <Copy className="h-3.5 w-3.5" aria-hidden="true" />
                )}
                <span>{sourceCopyLabel}</span>
              </button>
            </div>

            <pre className="overflow-x-auto p-4 text-xs sm:text-[13px] leading-relaxed text-sky-200/95">
              <code>{activeCommands}</code>
            </pre>
          </div>

          {/* Optional Windows ASIO Flag Callout */}
          <div className="mt-4 rounded-xl border border-amber-400/20 bg-[#0b0e16] p-4">
            <div className="flex flex-col sm:flex-row sm:items-center sm:justify-between gap-3">
              <div>
                <h4 className="text-xs sm:text-sm font-bold text-amber-300">
                  {t.download.source.asioTitle}
                </h4>
                <p className="mt-1 text-xs text-slate-400">{t.download.source.asioDescription}</p>
              </div>
              <div className="flex items-center gap-2 rounded-lg border border-white/[0.08] bg-[#05070b] px-3 py-2">
                <code className="studio-readout text-[11px] sm:text-xs text-amber-200 break-all">
                  {t.download.source.asioCommand}
                </code>
                <button
                  type="button"
                  data-testid="asio-copy-btn"
                  onClick={() => void asioCopy.copy(t.download.source.asioCommand)}
                  aria-live="polite"
                  className="inline-flex shrink-0 items-center gap-1 rounded border border-white/10 bg-[#121620] px-2 py-1 text-[11px] font-medium text-slate-300 hover:border-white/25 hover:text-white cursor-pointer"
                >
                  {asioCopy.status === 'copied' ? (
                    <Check className="h-3 w-3 text-emerald-300" aria-hidden="true" />
                  ) : (
                    <Copy className="h-3 w-3" aria-hidden="true" />
                  )}
                  <span>{asioCopyLabel}</span>
                </button>
              </div>
            </div>
          </div>
        </div>
      </div>
    </section>
  );
}
