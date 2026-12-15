import { siteFile } from '../utils/routes';
import React from 'react';
import { ExternalLink, Github, Scale } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import type { ReleaseDownloads } from '../utils/platform';

export interface FooterProps {
  downloads: ReleaseDownloads;
}

export function Footer({ downloads }: FooterProps): React.JSX.Element {
  const { t } = useI18n();

  const resourceLinks = [
    { label: t.footer.links.releases, href: downloads.releasesPageUrl },
    { label: t.footer.links.actions, href: downloads.actionsPageUrl },
    { label: t.footer.links.sourceCode, href: downloads.repoUrl },
    { label: t.footer.links.issues, href: `${downloads.repoUrl}/issues` },
    { label: t.footer.links.license, href: `${downloads.repoUrl}/blob/main/LICENSE` },
  ];

  return (
    <footer className="border-t border-white/[0.08] bg-[#06080d] py-12 sm:py-16">
      <div className="mx-auto max-w-7xl px-4 sm:px-6 lg:px-8">
        <div className="grid grid-cols-1 lg:grid-cols-12 gap-8 pb-10 border-b border-white/[0.06]">
          {/* Brand & Open-Source Identity */}
          <div className="lg:col-span-5">
            <div className="flex items-center gap-3">
              <span className="flex h-10 w-10 items-center justify-center rounded-xl border border-sky-400/35 bg-[#121620] shadow-[0_0_18px_rgba(56,189,248,0.2)]">
                <img
                  src={siteFile('icon.png')}
                  alt={t.nav.brand}
                  width={36}
                  height={36}
                  className="h-7 w-7 rounded-lg object-contain"
                />
              </span>
              <div>
                <div className="flex items-center gap-2">
                  <span className="text-lg font-bold tracking-tight text-slate-100">
                    {t.nav.brand}
                  </span>
                  <span className="studio-readout rounded border border-sky-400/30 bg-sky-500/10 px-2 py-0.5 text-[10px] font-semibold text-sky-300">
                    {downloads.version}
                  </span>
                </div>
                <span className="studio-readout text-[11px] text-slate-500">
                  {t.nav.editionBadge}
                </span>
              </div>
            </div>

            <p className="mt-4 max-w-md text-sm leading-relaxed text-slate-400">
              {t.footer.tagline}
            </p>

            <div className="mt-4 inline-flex items-center gap-2 rounded-lg border border-emerald-400/25 bg-emerald-500/10 px-3 py-1.5 text-xs font-semibold text-emerald-300">
              <Scale className="h-3.5 w-3.5 shrink-0" aria-hidden="true" />
              <span>{t.footer.licenseBadge}</span>
            </div>
          </div>

          {/* License & Legal Notices */}
          <div className="lg:col-span-4 space-y-2.5 text-xs leading-relaxed text-slate-400">
            <p className="text-slate-300">{t.footer.licenseNotice}</p>
            <p>{t.footer.juceNotice}</p>
            <p className="text-slate-500">{t.footer.vstNotice}</p>
          </div>

          {/* Project Links */}
          <div className="lg:col-span-3">
            <ul className="space-y-2.5 text-xs sm:text-sm">
              {resourceLinks.map((link) => (
                <li key={link.label}>
                  <a
                    href={link.href}
                    target="_blank"
                    rel="noopener noreferrer"
                    className="inline-flex items-center gap-1.5 text-slate-300 transition-colors hover:text-sky-300"
                  >
                    <Github className="h-3.5 w-3.5 text-slate-500" aria-hidden="true" />
                    <span>{link.label}</span>
                    <ExternalLink className="h-3 w-3 opacity-60" aria-hidden="true" />
                  </a>
                </li>
              ))}
            </ul>
          </div>
        </div>

        <div className="pt-6 flex flex-col sm:flex-row items-center justify-between gap-3 text-xs text-slate-500">
          <p>{t.footer.copyright}</p>
          <p className="studio-readout text-[11px] text-slate-600">
            48.0 kHz · 64-BIT RBJ DSP · DUAL-BUS HARDWARE STUDIO
          </p>
        </div>
      </div>
    </footer>
  );
}
