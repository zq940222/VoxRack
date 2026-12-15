import { ArrowDownToLine, ArrowUpRight, CirclePlay, Link2, Maximize2 } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { getCopyStatusLabel, useCopyFeedback } from '../utils/clipboard';
import type { ReleaseDownloads, VisitorOs } from '../utils/platform';
import { siteFile } from '../utils/routes';

export interface HeroSectionProps {
  visitorOs: VisitorOs;
  downloads: ReleaseDownloads;
}

export function HeroSection({ visitorOs, downloads }: HeroSectionProps) {
  const { lang, t } = useI18n();
  const zh = lang === 'zh';
  const share = useCopyFeedback();
  const shareUrl = new URL(siteFile(lang + '/#download'), location.href).href;
  const buttons = (['macos', 'windows'] as const).map((os) => {
    const url = os === 'macos' ? downloads.macosUrl : downloads.windowsUrl;
    const primary = visitorOs === os;
    return (
      <a
        key={os}
        href={url}
        data-testid={`hero-cta-${os}`}
        data-primary={primary}
        className={primary ? 'action primary' : 'alternate'}
      >
        {primary && <ArrowDownToLine size={18} />}
        {url === downloads.releasesPageUrl
          ? t.download[os].ctaFallback
          : os === 'macos'
            ? t.hero.downloadMac
            : t.hero.downloadWindows}
        {!primary && <ArrowUpRight size={13} />}
      </a>
    );
  });

  return (
    <section id="top" className="hero-split wrap">
      <div>
        <p className="kicker flex items-center gap-3">
          <span className="led-emerald rounded-full h-2 w-2" />
          VoxRack {downloads.version} <span className="text-slate-500">/</span>
          {zh ? '免费开源' : 'Free & open source'}
        </p>
        <h1>
          {t.hero.titlePrefix}
          <span>{t.hero.titleHighlight}</span>
          {t.hero.titleSuffix}
        </h1>
        <p className="max-w-md leading-relaxed text-slate-300 text-base sm:text-lg">
          {t.hero.subtitle}
        </p>
        <div className="mt-7 flex gap-3 flex-wrap">
          {buttons.filter((_, i) => visitorOs === (i ? 'windows' : 'macos'))}
          <a href="#listen" className={`action ${visitorOs === 'other' ? 'primary' : ''}`}>
            <CirclePlay size={18} />
            {zh ? '试听调音效果' : 'Listen'}
          </a>
          {visitorOs === 'other' && (
            <button className="action" onClick={() => void share.copy(shareUrl)}>
              <Link2 size={16} />
              {getCopyStatusLabel(
                share.status,
                lang,
                zh ? '复制下载链接' : 'Copy link',
                zh ? '链接已复制' : 'Copied'
              )}
            </button>
          )}
        </div>
        {share.status === 'unavailable' && (
          <input
            readOnly
            value={shareUrl}
            onFocus={(e) => e.target.select()}
            aria-label={zh ? '下载链接' : 'Download link'}
            className="w-full mt-3 rounded bg-black/40 p-2 text-sm"
          />
        )}
        <div className="mt-4 flex gap-x-4 gap-y-2 flex-wrap text-xs text-slate-400">
          {buttons.filter((_, i) => visitorOs !== (i ? 'windows' : 'macos'))}
          <a className="alternate" href={downloads.notesUrl}>
            {zh ? '更新日志' : 'Release notes'} <ArrowUpRight size={13} />
          </a>
        </div>
      </div>
      <a className="screenshot" target="_blank" rel="noreferrer" href={siteFile('mixer.webp')}>
        <img
          src={siteFile('mixer.webp')}
          srcSet={`${siteFile('mixer-small.webp')} 1120w, ${siteFile('mixer.webp')} 2560w`}
          sizes="(max-width: 1000px) 95vw, 60vw"
          width={2560}
          height={1520}
          fetchPriority="high"
          alt={t.download.firstLaunch.mainScreenshotAlt}
        />
        <span>
          <Maximize2 size={14} />
          {zh ? '查看实机大图' : 'Full screenshot'}
        </span>
      </a>
    </section>
  );
}
