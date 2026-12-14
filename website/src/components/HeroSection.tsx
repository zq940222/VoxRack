import React from 'react';
import { ArrowDownRight, Cpu, Download, ExternalLink, Github, Sparkles } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import type { ReleaseDownloads, VisitorOs } from '../utils/platform';
import { InteractiveConsole } from './InteractiveConsole';

export interface HeroSectionProps {
  visitorOs: VisitorOs;
  downloads: ReleaseDownloads;
}

export function HeroSection({ visitorOs, downloads }: HeroSectionProps): React.JSX.Element {
  const { t } = useI18n();

  const isWinPrimary = visitorOs === 'windows';
  const isMacPrimary = !isWinPrimary;

  const isMacDirect = downloads.macosUrl !== downloads.releasesPageUrl;
  const isWinDirect = downloads.windowsUrl !== downloads.releasesPageUrl;
  const isPrimaryDirect = isWinPrimary ? isWinDirect : isMacDirect;

  const primaryCtaClasses =
    'group relative inline-flex items-center justify-center gap-2.5 rounded-xl border border-sky-200/60 bg-gradient-to-b from-sky-300 to-sky-400 px-6 py-3.5 text-sm font-semibold text-[#06090f] shadow-[inset_0_1px_0_rgba(255,255,255,0.65),0_0_28px_-4px_rgba(56,189,248,0.58)] transition-all hover:from-sky-200 hover:to-sky-300 hover:-translate-y-0.5';

  const secondaryCtaClasses =
    'group relative inline-flex items-center justify-center gap-2.5 rounded-xl studio-panel-elevated px-5 py-3.5 text-sm font-semibold text-slate-100 transition-all hover:border-sky-400/40 hover:text-white hover:-translate-y-0.5';

  const macButton = (
    <a
      key="macos-cta"
      href={downloads.macosUrl}
      data-testid="hero-cta-macos"
      data-primary={isMacPrimary ? 'true' : 'false'}
      target="_blank"
      rel="noopener noreferrer"
      className={isMacPrimary ? primaryCtaClasses : secondaryCtaClasses}
    >
      <Download className="h-4 w-4 shrink-0" aria-hidden="true" />
      <span>{t.hero.downloadMac}</span>
      {visitorOs === 'macos' && (
        <span className="rounded-md bg-[#06090f]/15 px-1.5 py-0.5 text-[10px] font-bold uppercase tracking-wider studio-readout">
          {t.download.recommendedBadge}
        </span>
      )}
    </a>
  );

  const winButton = (
    <a
      key="windows-cta"
      href={downloads.windowsUrl}
      data-testid="hero-cta-windows"
      data-primary={isWinPrimary ? 'true' : 'false'}
      target="_blank"
      rel="noopener noreferrer"
      className={isWinPrimary ? primaryCtaClasses : secondaryCtaClasses}
    >
      <Download className="h-4 w-4 shrink-0" aria-hidden="true" />
      <span>{t.hero.downloadWindows}</span>
      {visitorOs === 'windows' && (
        <span className="rounded-md bg-[#06090f]/15 px-1.5 py-0.5 text-[10px] font-bold uppercase tracking-wider studio-readout">
          {t.download.recommendedBadge}
        </span>
      )}
    </a>
  );

  const orderedDownloadCtas = isWinPrimary ? [winButton, macButton] : [macButton, winButton];

  return (
    <section id="top" className="relative overflow-hidden pt-10 pb-16 sm:pt-14 sm:pb-24">
      {/* Subtle Studio Overhead Stage Illumination */}
      <div
        aria-hidden="true"
        className="pointer-events-none absolute inset-x-0 top-0 h-[520px] bg-[radial-gradient(ellipse_75%_55%_at_50%_0%,rgba(56,189,248,0.12),transparent_70%)]"
      />

      <div className="relative mx-auto max-w-7xl px-4 sm:px-6 lg:px-8">
        <div className="mx-auto max-w-4xl text-center">
          {/* Refined Hardware Status Badge */}
          <div className="mb-5 inline-flex flex-wrap items-center justify-center gap-2.5 rounded-full border border-white/10 bg-[#121620]/90 px-4 py-1.5 shadow-[inset_0_1px_0_rgba(255,255,255,0.12),0_8px_24px_-8px_rgba(0,0,0,0.8)]">
            <span className="h-2 w-2 rounded-full led-cyan" aria-hidden="true" />
            <span className="studio-readout text-xs font-semibold text-sky-300">
              {downloads.version}
            </span>
            <span className="text-slate-600" aria-hidden="true">
              ·
            </span>
            <span className="studio-readout text-xs text-slate-200">Open Source AGPLv3</span>
            <span className="text-slate-600" aria-hidden="true">
              ·
            </span>
            <span className="studio-readout text-xs text-emerald-300/90">macOS &amp; Windows</span>
          </div>

          {/* Architecture Eyebrow */}
          <p className="mb-3 studio-readout text-[11px] sm:text-xs font-medium uppercase tracking-[0.18em] text-slate-400">
            {t.hero.eyebrow}
          </p>

          {/* Main Studio Headline */}
          <h1 className="text-3xl sm:text-5xl lg:text-[3.35rem] font-bold tracking-tight text-slate-50 leading-[1.16]">
            {t.hero.titlePrefix}
            <span className="text-sky-300 drop-shadow-[0_0_24px_rgba(56,189,248,0.3)]">
              {t.hero.titleHighlight}
            </span>
            {t.hero.titleSuffix}
          </h1>

          {/* Hero Subtitle */}
          <p className="mx-auto mt-5 max-w-3xl text-sm sm:text-base lg:text-lg leading-relaxed text-slate-400">
            {t.hero.subtitle}
          </p>

          {/* OS-Aware Primary / Secondary Download CTAs */}
          <div className="mt-8 flex flex-col sm:flex-row items-stretch sm:items-center justify-center gap-3.5">
            {orderedDownloadCtas}

            <a
              href={downloads.repoUrl}
              target="_blank"
              rel="noopener noreferrer"
              className="inline-flex items-center justify-center gap-2 rounded-xl border border-white/10 bg-[#0d1017] px-4 py-3.5 text-sm font-medium text-slate-300 transition-colors hover:border-white/25 hover:text-white"
            >
              <Github className="h-4 w-4 text-slate-400" aria-hidden="true" />
              <span>{t.hero.viewGithub}</span>
            </a>
          </div>

          {/* Direct Release / CI Fallback & Console Anchor Telemetry Strip */}
          <div className="mt-4 flex flex-wrap items-center justify-center gap-x-4 gap-y-2 text-xs text-slate-400">
            <span className="inline-flex items-center gap-1.5">
              <span
                className={`h-1.5 w-1.5 rounded-full ${
                  isPrimaryDirect ? 'led-emerald' : 'led-amber'
                }`}
                aria-hidden="true"
              />
              <span>
                {visitorOs !== 'other' ? `${t.hero.osRecommendedPrefix} · ` : ''}
                {isPrimaryDirect ? t.hero.directAssetReady : t.hero.releasesFallbackHint}
              </span>
            </span>

            <a
              href={downloads.actionsPageUrl}
              target="_blank"
              rel="noopener noreferrer"
              className="inline-flex items-center gap-1 text-sky-300/90 hover:text-sky-200 underline decoration-sky-400/30 underline-offset-4"
            >
              <Cpu className="h-3.5 w-3.5" aria-hidden="true" />
              <span>{t.hero.ciArtifactsLink}</span>
              <ExternalLink className="h-3 w-3 opacity-75" aria-hidden="true" />
            </a>

            <a
              href="#console"
              className="inline-flex items-center gap-1 text-slate-300 hover:text-sky-300 transition-colors"
            >
              <Sparkles className="h-3.5 w-3.5 text-amber-400" aria-hidden="true" />
              <span>{t.hero.exploreConsole}</span>
            </a>

            <a
              href="#download"
              className="inline-flex items-center gap-1 text-slate-400 hover:text-slate-200 transition-colors"
            >
              <span>{t.hero.allPlatformsAnchor}</span>
              <ArrowDownRight className="h-3.5 w-3.5" aria-hidden="true" />
            </a>
          </div>

          {/* 4 Hardware Spec Telemetry Pills */}
          <div className="mt-8 grid grid-cols-2 lg:grid-cols-4 gap-3 text-left">
            {t.hero.specs.map((spec) => (
              <div
                key={spec.value}
                className="studio-panel rounded-xl px-3.5 py-3 transition-colors hover:border-white/15"
              >
                <div className="flex items-center justify-between gap-2">
                  <span className="studio-readout text-sm font-bold text-sky-300">
                    {spec.value}
                  </span>
                  <span className="h-1.5 w-1.5 rounded-full bg-sky-400/70" aria-hidden="true" />
                </div>
                <div className="mt-1 text-xs font-semibold text-slate-100">{spec.label}</div>
                <div className="mt-0.5 text-[11px] leading-snug text-slate-400">{spec.detail}</div>
              </div>
            ))}
          </div>
        </div>

        {/* Centerpiece Hardware Studio Console & Draggable OLED EQ */}
        <div id="console" className="mt-10 sm:mt-12 scroll-mt-20">
          <InteractiveConsole />
        </div>
      </div>
    </section>
  );
}
