import React from 'react';
import { AudioWaveform, Cpu, Disc3, GitFork, Layers, Sliders } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import type { BentoAccent, FeatureBentoCard } from '../i18n/translations';

interface AccentTheme {
  topBar: string;
  led: string;
  badge: string;
  iconBox: string;
  iconText: string;
  bullet: string;
}

const ACCENT_THEMES: Record<BentoAccent, AccentTheme> = {
  cyan: {
    topBar: 'bg-sky-400 shadow-[0_0_12px_rgba(56,189,248,0.85)]',
    led: 'led-cyan',
    badge: 'border-sky-400/30 bg-sky-500/10 text-sky-300',
    iconBox: 'border-sky-400/30 bg-sky-500/10',
    iconText: 'text-sky-300',
    bullet: 'bg-sky-400',
  },
  amber: {
    topBar: 'bg-amber-400 shadow-[0_0_12px_rgba(245,158,11,0.85)]',
    led: 'led-amber',
    badge: 'border-amber-400/30 bg-amber-500/10 text-amber-300',
    iconBox: 'border-amber-400/30 bg-amber-500/10',
    iconText: 'text-amber-300',
    bullet: 'bg-amber-400',
  },
  violet: {
    topBar: 'bg-violet-400 shadow-[0_0_12px_rgba(167,139,250,0.85)]',
    led: 'led-violet',
    badge: 'border-violet-400/30 bg-violet-500/10 text-violet-300',
    iconBox: 'border-violet-400/30 bg-violet-500/10',
    iconText: 'text-violet-300',
    bullet: 'bg-violet-400',
  },
  emerald: {
    topBar: 'bg-emerald-400 shadow-[0_0_12px_rgba(16,185,129,0.85)]',
    led: 'led-emerald',
    badge: 'border-emerald-400/30 bg-emerald-500/10 text-emerald-300',
    iconBox: 'border-emerald-400/30 bg-emerald-500/10',
    iconText: 'text-emerald-300',
    bullet: 'bg-emerald-400',
  },
  crimson: {
    topBar: 'bg-rose-500 shadow-[0_0_12px_rgba(244,63,94,0.85)]',
    led: 'led-crimson',
    badge: 'border-rose-400/30 bg-rose-500/10 text-rose-300',
    iconBox: 'border-rose-400/30 bg-rose-500/10',
    iconText: 'text-rose-300',
    bullet: 'bg-rose-400',
  },
};

const CARD_ICONS: Record<FeatureBentoCard['id'], React.ComponentType<{ className?: string }>> = {
  engine: Cpu,
  dsp: Sliders,
  hosting: Layers,
  dualBus: GitFork,
  ducking: AudioWaveform,
  recorder: Disc3,
};

export function BentoFeatures(): React.JSX.Element {
  const { lang, t } = useI18n();

  return (
    <section
      id="features"
      aria-labelledby="features-heading"
      className="relative py-12 sm:py-16 scroll-mt-20 border-t border-white/[0.06]"
    >
      <div className="mx-auto max-w-7xl px-4 sm:px-6 lg:px-8">
        <div className="max-w-3xl">
          <p className="studio-readout text-[11px] sm:text-xs font-semibold uppercase tracking-[0.18em] text-sky-400/90">
            {t.features.eyebrow}
          </p>
          <h2
            id="features-heading"
            className="mt-2.5 text-2xl sm:text-4xl font-bold tracking-tight text-slate-50"
          >
            {t.features.title}
          </h2>
          <p className="mt-3 text-sm sm:text-base leading-relaxed text-slate-400">
            {t.features.subtitle}
          </p>
        </div>

        <div className="mt-10 grid grid-cols-1 md:grid-cols-2 lg:grid-cols-3 gap-5">
          {t.features.cards.map((card, index) => {
            const theme = ACCENT_THEMES[card.accent];
            const Icon = CARD_ICONS[card.id];
            const slotIndex = String(index + 1).padStart(2, '0');

            return (
              <article
                key={card.id}
                data-testid={`feature-card-${card.id}`}
                className="studio-panel relative overflow-hidden rounded-2xl p-5 sm:p-6 flex flex-col justify-between transition-all hover:border-white/15"
              >
                {/* Top Channel Strip Accent Bar */}
                <div
                  aria-hidden="true"
                  className={`absolute inset-x-0 top-0 h-[3px] ${theme.topBar}`}
                />

                <div>
                  {/* Module Header Row */}
                  <div className="flex items-center justify-between gap-3 pt-1">
                    <div className="flex items-center gap-2.5">
                      <span
                        className={`flex h-9 w-9 items-center justify-center rounded-xl border ${theme.iconBox} ${theme.iconText}`}
                      >
                        <Icon className="h-4 w-4" aria-hidden="true" />
                      </span>
                      <span
                        className={`studio-readout inline-flex items-center gap-1.5 rounded-md border px-2 py-0.5 text-[10px] font-semibold tracking-wider ${theme.badge}`}
                      >
                        <span className={`h-1.5 w-1.5 rounded-full ${theme.led}`} aria-hidden="true" />
                        {card.badge}
                      </span>
                    </div>

                    <span className="studio-readout text-[11px] font-semibold text-slate-500">
                      MOD {slotIndex}
                    </span>
                  </div>

                  <h3 className="mt-4 text-lg font-bold tracking-tight text-slate-100">
                    {card.title}
                  </h3>
                  <p className="mt-1 studio-readout text-[11px] font-medium text-slate-400">
                    {card.subtitle}
                  </p>

                  <p className="mt-3 text-sm leading-relaxed text-slate-400">
                    {card.description}
                  </p>
                </div>

                {/* Recessed Hardware Spec List */}
                <details className="mt-4">
                  <summary className="cursor-pointer text-sm text-sky-300">{lang === 'zh' ? '技术细节' : 'Technical details'}</summary>
                <ul className="mt-3 space-y-2 rounded-xl border border-white/[0.06] bg-[#070a10] p-3.5">
                  {card.highlights.map((item) => (
                    <li
                      key={item}
                      className="flex items-start gap-2.5 text-xs leading-relaxed text-slate-300"
                    >
                      <span
                        aria-hidden="true"
                        className={`mt-1.5 h-1.5 w-1.5 shrink-0 rounded-full ${theme.bullet}`}
                      />
                      <span>{item}</span>
                    </li>
                  ))}
                </ul>
                </details>
              </article>
            );
          })}
        </div>
      </div>
    </section>
  );
}
