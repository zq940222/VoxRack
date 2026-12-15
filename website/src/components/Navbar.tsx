import React, { useState } from 'react';
import { currentPage, siteFile } from '../utils/routes';
import { Download, Github, Menu, X } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import type { ReleaseDownloads } from '../utils/platform';

export interface NavbarProps {
  downloads: ReleaseDownloads;
}

export function Navbar({ downloads }: NavbarProps): React.JSX.Element {
  const { lang, setLang, t } = useI18n();
  const [mobileMenuOpen, setMobileMenuOpen] = useState(false);

  const { guide } = currentPage();
  const home = siteFile(lang + '/');
  const navLinks = guide ? [
    { href: home, label: lang === 'zh' ? '返回首页' : 'Home' },
    { href: '#streaming-guide', label: t.nav.streamingGuide },
    { href: '#signal-flow', label: t.nav.signalFlow },
    { href: '#ai-tuning', label: t.nav.aiTuning },
    { href: '#build', label: lang === 'zh' ? '源码编译' : 'Build' },
  ] : [
    { href: '#listen', label: lang === 'zh' ? '在线试听' : 'Listen' },
    { href: '#ai-tuning', label: t.nav.aiTuning },
    { href: '#features', label: t.nav.features },
    { href: siteFile(lang + '/guide/'), label: lang === 'zh' ? '使用指南' : 'Guide' },
    { href: '#faq', label: t.nav.faq },
  ];
  const download = (guide ? home : '') + '#download';

  return (
    <header className="sticky top-0 z-50 border-b border-white/[0.08] bg-[#090b10]/85 backdrop-blur-md shadow-[inset_0_1px_0_rgba(255,255,255,0.08),0_12px_32px_-12px_rgba(0,0,0,0.85)]">
      <div className="mx-auto flex h-16 max-w-7xl items-center justify-between gap-4 px-4 sm:px-6 lg:px-8">
        {/* Brand Lockup */}
        <a
          href={guide ? home : "#top"}
          className="group flex items-center gap-3 focus:outline-none focus-visible:ring-2 focus-visible:ring-sky-400 rounded-lg"
        >
          <span className="relative flex h-9 w-9 shrink-0 items-center justify-center rounded-xl border border-sky-400/35 bg-[#121620] shadow-[0_0_18px_rgba(56,189,248,0.22)] transition-shadow group-hover:shadow-[0_0_24px_rgba(56,189,248,0.4)]">
            <img
              src={siteFile('icon.png')}
              alt={t.nav.brand}
              width={36}
              height={36}
              className="h-7 w-7 rounded-lg object-contain"
            />
          </span>
          <span className="flex items-center gap-2">
            <span className="text-lg font-bold tracking-tight text-slate-100">{t.nav.brand}</span>
            <span className="hidden xl:inline-flex items-center rounded-md border border-white/10 bg-[#121620] px-2 py-0.5 text-[11px] font-medium studio-readout text-sky-300/90">
              {t.nav.editionBadge}
            </span>
          </span>
        </a>

        {/* Primary Anchor Navigation */}
        <nav aria-label="Primary Navigation" className="hidden xl:flex items-center gap-3.5 lg:gap-6">
          {navLinks.map((link) => (
            <a
              key={link.href}
              href={link.href}
              className="whitespace-nowrap text-[13px] lg:text-sm font-medium text-slate-300 transition-colors hover:text-sky-300 focus:outline-none focus-visible:text-sky-300"
            >
              {link.label}
            </a>
          ))}
        </nav>

        {/* Right Controls: Language Segmented Pill + GitHub + Download CTA */}
        <div className="flex items-center gap-2.5">
          {/* Sleek 中 / EN Segmented Pill Toggle */}
          <div
            role="group"
            aria-label={t.nav.langSwitchAria}
            className="inline-flex items-center rounded-lg border border-white/10 bg-[#07090e] p-0.5 shadow-[inset_0_1px_3px_rgba(0,0,0,0.85)]"
          >
            <button
              type="button"
              data-testid="lang-btn-zh"
              aria-pressed={lang === 'zh'}
              onClick={() => setLang('zh')}
              className={`rounded-md px-2.5 py-1 text-xs font-semibold transition-all cursor-pointer ${
                lang === 'zh'
                  ? 'bg-[#181d2a] text-sky-300 border border-sky-400/35 shadow-[inset_0_1px_0_rgba(255,255,255,0.14),0_0_12px_rgba(56,189,248,0.2)]'
                  : 'border border-transparent text-slate-400 hover:text-slate-200'
              }`}
            >
              中
            </button>
            <button
              type="button"
              data-testid="lang-btn-en"
              aria-pressed={lang === 'en'}
              onClick={() => setLang('en')}
              className={`rounded-md px-2.5 py-1 text-xs font-semibold studio-readout transition-all cursor-pointer ${
                lang === 'en'
                  ? 'bg-[#181d2a] text-sky-300 border border-sky-400/35 shadow-[inset_0_1px_0_rgba(255,255,255,0.14),0_0_12px_rgba(56,189,248,0.2)]'
                  : 'border border-transparent text-slate-400 hover:text-slate-200'
              }`}
            >
              EN
            </button>
          </div>

          <a
            href={downloads.repoUrl}
            target="_blank"
            rel="noopener noreferrer"
            aria-label={t.nav.github}
            className="hidden sm:inline-flex items-center gap-1.5 rounded-lg border border-white/10 bg-[#121620] px-2.5 lg:px-3 py-1.5 text-xs font-medium text-slate-200 shadow-[inset_0_1px_0_rgba(255,255,255,0.1)] transition-colors hover:border-white/25 hover:text-white"
          >
            <Github className="h-3.5 w-3.5 text-slate-300" aria-hidden="true" />
            <span className="hidden lg:inline">{t.nav.github}</span>
          </a>

          <a
            href={download}
            className="hidden sm:inline-flex whitespace-nowrap items-center gap-1.5 rounded-lg border border-sky-300/50 bg-gradient-to-b from-sky-300 to-sky-400 px-3.5 py-1.5 text-xs font-semibold text-[#06090f] shadow-[inset_0_1px_0_rgba(255,255,255,0.6),0_0_20px_-4px_rgba(56,189,248,0.55)] transition-all hover:from-sky-200 hover:to-sky-300"
          >
            <Download className="h-3.5 w-3.5" aria-hidden="true" />
            <span>{t.nav.downloadCta}</span>
            <span className="hidden lg:inline studio-readout text-[10px] font-bold opacity-80">
              {downloads.version}
            </span>
          </a>

          <button
            type="button"
            aria-label={lang === 'zh' ? '导航菜单' : 'Toggle navigation menu'}
            aria-expanded={mobileMenuOpen}
            onClick={() => setMobileMenuOpen((prev) => !prev)}
            className="inline-flex xl:hidden h-9 w-9 items-center justify-center rounded-lg border border-white/10 bg-[#121620] p-1.5 text-slate-300 hover:text-white"
          >
            {mobileMenuOpen ? (
              <X className="h-4 w-4" aria-hidden="true" />
            ) : (
              <Menu className="h-4 w-4" aria-hidden="true" />
            )}
          </button>
        </div>
      </div>

      {/* Mobile Collapsible Navigation Drawer */}
      {mobileMenuOpen && (
        <div className="xl:hidden max-h-[75vh] overflow-auto border-t border-white/[0.08] bg-[#0b0e16]/95 px-4 py-3 space-y-2">
          {[...navLinks, { href: download, label: t.nav.downloadCta }].map((link) => (
            <a
              key={link.href}
              href={link.href}
              onClick={() => setMobileMenuOpen(false)}
              className="block rounded-lg px-3 py-2 text-sm font-medium text-slate-200 hover:bg-white/[0.05] hover:text-sky-300"
            >
              {link.label}
            </a>
          ))}
          <a
            href={downloads.repoUrl}
            target="_blank"
            rel="noopener noreferrer"
            onClick={() => setMobileMenuOpen(false)}
            className="flex items-center gap-2 rounded-lg px-3 py-2 text-sm font-medium text-slate-300 hover:bg-white/[0.05] hover:text-white"
          >
            <Github className="h-4 w-4" aria-hidden="true" />
            <span>{t.nav.github}</span>
          </a>
        </div>
      )}
    </header>
  );
}
