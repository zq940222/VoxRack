import { ArrowUp, ArrowUpRight } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import type { ReleaseDownloads } from '../utils/platform';
import { currentPage, siteFile } from '../utils/routes';
import { Brand } from './Navbar';

export function Footer({ downloads }: { downloads: ReleaseDownloads }) {
  const { lang, t: { footer: info } } = useI18n();
  const home = currentPage().guide ? siteFile(lang + '/') : '';
  const links = [
    [lang === 'zh' ? '用户反馈' : 'Feedback', home + '#feedback'],
    [info.links.releases, downloads.releasesPageUrl],
    [info.links.actions, downloads.actionsPageUrl],
    [info.links.sourceCode, downloads.repoUrl],
    [info.links.issues, downloads.repoUrl + '/issues'],
    [info.links.license, downloads.repoUrl + '/blob/main/LICENSE'],
  ];
  return (
    <footer>
      <div className="wrap">
        <div className="footer-head">
          <Brand/>
          <a href="#page-start">{lang === 'zh' ? '回到顶部' : 'Back to top'}<ArrowUp size={16}/></a>
        </div>
        <div className="footer-links">
          {links.map(([label, url]) => <a key={url} href={url}>{label}<ArrowUpRight size={14}/></a>)}
        </div>
        <p>{info.licenseNotice} {info.juceNotice} {info.vstNotice}</p>
        <p>{info.copyright} · {info.licenseBadge}</p>
      </div>
    </footer>
  );
}
