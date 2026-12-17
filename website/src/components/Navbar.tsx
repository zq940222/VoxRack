import { useEffect, useRef, useState } from 'react';
import { Github, Globe2, Menu, X } from 'lucide-react';
import { currentPage, siteFile } from '../utils/routes';
import { useI18n } from '../i18n/I18nContext';
import type { ReleaseDownloads } from '../utils/platform';

export function Brand() {
  return (
    <span className="brand">
      <svg width="31" height="30" viewBox="0 0 31 30" fill="none" aria-hidden="true">
        <path d="M3 12v6m6-12v18m12-16v14m6-10v6" stroke="#8cd9ff" strokeWidth="3.8" strokeLinecap="round" />
        <path d="M15 2v26" stroke="#ffb35d" strokeWidth="3.8" strokeLinecap="round" />
      </svg>
      VoxRack
    </span>
  );
}

export function Navbar({ downloads }: { downloads: ReleaseDownloads }) {
  const { lang, setLang, t } = useI18n();
  const [open, setOpen] = useState(false);
  const [active, setActive] = useState('');
  const menu = useRef<HTMLButtonElement>(null);
  const navigation = useRef<HTMLElement>(null);
  const { guide } = currentPage();
  const zh = lang === 'zh';
  const home = siteFile(lang + '/');
  const links = guide ? [
    [home, zh ? '返回首页' : 'Home'],
    ['#streaming-guide', t.nav.streamingGuide],
    ['#signal-flow', t.nav.signalFlow],
    ['#ai-tuning', t.nav.aiTuning],
    ['#build', zh ? '源码编译' : 'Build'],
  ] : [
    ['#overview', zh ? '产品概览' : 'Overview'],
    ['#listen', zh ? '在线试听' : 'Listen'],
    ['#features', t.nav.features],
    ['#ai-tuning', t.nav.aiTuning],
    [siteFile(lang + '/guide/'), zh ? '使用指南' : 'Guide'],
    ['#faq', t.nav.faq],
  ];

  links.push([(guide ? home : '') + '#feedback', zh ? '反馈' : 'Feedback']);

  useEffect(() => {
    const observe = () => {
      const sections = document.querySelectorAll('main > section[id]');
      const visible = Array.from(sections).filter((el) => el.getBoundingClientRect().top <= 150);
      const id = visible.at(-1)?.id;
      setActive(id === 'top' ? 'overview' : id ?? '');
    };
    observe();
    window.addEventListener('scroll', observe, { passive: true });
    return () => window.removeEventListener('scroll', observe);
  }, []);

  useEffect(() => {
    if (!open) return;
    const nav = navigation.current;
    nav?.querySelector('a')?.focus({ preventScroll: true });
    const dismiss = (e: Event) => {
      if (e.target instanceof Node && !nav?.closest('header')?.contains(e.target)) setOpen(false);
    };
    document.addEventListener('pointerdown', dismiss);
    document.addEventListener('focusin', dismiss);
    return () => {
      document.removeEventListener('pointerdown', dismiss);
      document.removeEventListener('focusin', dismiss);
    };
  }, [open]);

  const next = zh ? 'en' : 'zh';
  return (
    <header className="site-header" onKeyDown={(e) => {
      if (e.key === 'Escape' && open) { setOpen(false); menu.current?.focus(); }
    }}>
      <div className="wrap header-row">
        <a href={guide ? home : '#top'} onClick={() => setOpen(false)}><Brand /></a>
        <nav ref={navigation} id="site-nav" aria-label={zh ? '主导航' : 'Main navigation'} data-open={open}>
          {links.map(([href, label]) => (
            <a key={href} href={href} onClick={() => setOpen(false)}
              aria-current={href === '#' + active ? 'location' : undefined}>{label}</a>
          ))}
        </nav>
        <div className="nav-actions">
          <a className="repo-link" href={downloads.repoUrl} aria-label="GitHub"><Github size={19} /></a>
          <button data-testid={'lang-btn-' + next} aria-label={t.nav.langSwitchAria}
            onClick={() => { setOpen(false); setLang(next); }}>
            <Globe2 size={16} /> {zh ? 'EN' : '中文'}
          </button>
          <a className="nav-cta" href={(guide ? home : '') + '#download'} onClick={() => setOpen(false)}>
            {t.nav.downloadCta}
          </a>
          <button className="menu-trigger" ref={menu} aria-label={zh ? '导航菜单' : 'Toggle navigation menu'}
            aria-controls="site-nav" aria-expanded={open} onClick={() => setOpen(!open)}>
            {open ? <X size={21}/> : <Menu size={21}/>}
          </button>
        </div>
      </div>
    </header>
  );
}
