import { ArrowDownToLine, ArrowUpRight, CirclePlay, Link2 } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { getCopyStatusLabel, useCopyFeedback } from '../utils/clipboard';
import type { ReleaseDownloads, VisitorOs } from '../utils/platform';
import { siteFile } from '../utils/routes';
import { ProductPreview } from './ProductPreview';

function SoundField() {
  return (
    <svg className="sound-field" viewBox="0 0 1440 540" preserveAspectRatio="none" aria-hidden="true">
      <defs>
        <linearGradient id="ice">
          <stop stopColor="#3179ff"/><stop offset=".14" stopColor="#78ebff"/>
          <stop offset=".38" stopColor="#2966ff" stopOpacity=".12"/>
          <stop offset=".65" stopColor="#346cff" stopOpacity=".15"/>
          <stop offset=".9" stopColor="#76a7ff"/><stop offset="1" stopColor="#977bff"/>
        </linearGradient>
      </defs>
      {Array.from({ length: 64 }, (_, i) => {
        const t = i / 63;
        const path = [
          'M -10 ' + (110 + t * 225),
          'C 130 ' + (110 - t * 200) + ' 170 ' + (475 - t * 100) + ' 410 ' + (220 + t * 148),
          'S 820 ' + (340 + t * 200) + ' 1040 ' + (270 + t * 45),
          'S 1290 ' + (-36 + t * 350) + ' 1450 ' + (180 + t * 145),
        ];
        return <path key={i} d={path.join(' ')} stroke="url(#ice)" fill="none" strokeWidth=".92" opacity={.64 - t * .54}/>;
      })}
    </svg>
  );
}

export function HeroSection({ visitorOs, downloads }: { visitorOs: VisitorOs; downloads: ReleaseDownloads }) {
  const { lang, t } = useI18n();
  const zh = lang === 'zh';
  const share = useCopyFeedback();
  const shareUrl = new URL(siteFile(lang + '/#download'), location.href).href;
  const platformLink = (os: 'macos' | 'windows') => {
    const url = os === 'macos' ? downloads.macosUrl : downloads.windowsUrl;
    const primary = visitorOs === os;
    return (
      <a href={url} data-testid={'hero-cta-' + os} data-primary={primary}
        className={primary ? 'action primary' : 'alternate'}>
        {primary && <ArrowDownToLine size={18} />}
        {url === downloads.releasesPageUrl ? t.download[os].ctaFallback
          : os === 'macos' ? t.hero.downloadMac : t.hero.downloadWindows}
        {primary && url !== downloads.releasesPageUrl && <small>{os === 'macos' ? '.dmg' : url.endsWith('.exe') ? '.exe' : '.zip'}</small>}
        {!primary && <ArrowUpRight size={14}/>}
      </a>
    );
  };

  return (
    <section id="top" className="hero">
      <SoundField />
      <div className="hero-copy wrap">
        <p className="availability">
          <span aria-hidden="true" />{zh ? '免费开源' : 'Free & open source'}<i/>macOS &amp; Windows
        </p>
        <h1>{t.hero.titlePrefix}<span>{t.hero.titleHighlight}</span>{t.hero.titleSuffix}</h1>
        <p className="hero-sub">{t.hero.subtitle}</p>
        <div className="hero-actions">
          {visitorOs !== 'other' && platformLink(visitorOs)}
          <a href="#listen" className={visitorOs === 'other' ? 'action primary' : 'action'}>
            <CirclePlay size={19} />{zh ? '试听调音效果' : 'Listen to a demo'}
          </a>
          {visitorOs === 'other' && (
            <button className="action" onClick={() => void share.copy(shareUrl)}>
              <Link2 size={17} />
              {getCopyStatusLabel(share.status, lang, zh ? '复制下载链接' : 'Copy link', zh ? '已复制' : 'Copied')}
            </button>
          )}
        </div>
        {share.status === 'unavailable' && (
          <input readOnly value={shareUrl} onFocus={(e) => e.target.select()}
            aria-label={zh ? '下载链接' : 'Download link'} className="max-w-full mt-3 rounded bg-black/40 p-2 text-sm"/>
        )}
        <div className="more-links">
          {visitorOs !== 'macos' && platformLink('macos')}
          {visitorOs !== 'windows' && platformLink('windows')}
          <a className="alternate" href={downloads.notesUrl}>
            {zh ? '更新日志' : 'Release notes'}<ArrowUpRight size={14}/>
          </a>
        </div>
      </div>
      <ProductPreview/>
    </section>
  );
}
