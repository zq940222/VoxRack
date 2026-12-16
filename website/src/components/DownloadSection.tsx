import { useId, useState } from 'react';
import { Check, Copy, Download, Terminal } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { getCopyStatusLabel, useCopyFeedback } from '../utils/clipboard';
import type { ReleaseDownloads, VisitorOs } from '../utils/platform';
import { siteFile } from '../utils/routes';

export interface DownloadSectionProps {
  visitorOs: VisitorOs;
  downloads: ReleaseDownloads;
}

type BuildTab = 'macos' | 'windows';

export function DownloadSection({ visitorOs, downloads: d }: DownloadSectionProps) {
  const { lang, t } = useI18n();
  const zh = lang === 'zh';
  const hasSetup = d.windowsUrl.endsWith('.exe');
  const platforms: BuildTab[] =
    visitorOs === 'windows' ? ['windows', 'macos'] : ['macos', 'windows'];
  return (
    <section id="download" className="wrap block-section">
      {d.notesUrl?.includes('/tag/') && (
        <p className="kicker">VoxRack {d.version} {d.published && ' · ' + d.published}</p>
      )}
      <h2>{t.download.title}</h2>
      <p className="section-lead text-center">
        {d.githubBackup
          ? (zh ? '安装包由 Cloudflare 分发。如果下载缓慢，可使用同版本的 GitHub 备用链接。'
                : 'Downloads are served by Cloudflare. GitHub links provide the same release.')
          : zh ? '安装包来自 GitHub Releases。' : 'Downloads come from GitHub Releases.'}
        {zh ? '预览展示的是开发中的界面，已发布版本的功能可能有所不同。'
            : ' The previews show the development build and may differ from the published version.'}
      </p>
      <div className="grid md:grid-cols-2 gap-5 mt-7">
        {platforms.map((os) => {
          const mac = os === 'macos';
          const info = t.download[os];
          const legacyZip = !mac && !hasSetup;
          const bytes = mac ? d.macosBytes : d.windowsBytes;
          const url = mac ? d.macosUrl : d.windowsUrl;
          return (
            <article
              key={os}
              className="studio-panel rounded-2xl p-5 sm:p-7 min-w-0"
              data-recommended={os === visitorOs}
              data-testid={`download-card-${os}`}
            >
              <div className="flex items-center justify-between gap-3 flex-wrap">
                <h3 className="flex items-center gap-3 text-2xl font-bold">
                  {info.osName}
                  {os === visitorOs && <span className="recommended">{zh ? '适合本机' : 'Your device'}</span>}
                </h3>
                <span className="text-xs text-sky-300">
                  {mac ? 'Apple Silicon / Intel' : 'x64 · WASAPI'}
                </span>
              </div>
              <p className="mt-3 text-slate-300 text-sm">{info.requirements}</p>
              <p className="my-3 text-xs text-slate-400">
                {legacyZip ? (zh ? 'ZIP 免安装版' : 'Portable ZIP') : info.packageFormat} {bytes ? `· ${(bytes / 1048576).toFixed(1)} MiB` : ''}
              </p>
              <a
                href={url}
                className={`action w-full ${os === visitorOs ? 'primary' : ''}`}
                data-testid={`download-card-${os}-cta`}
              >
                <Download size={16} />
                {url === d.releasesPageUrl ? info.ctaFallback :
                  legacyZip ? (zh ? '下载 ZIP 免安装版' : 'Download portable ZIP') : info.ctaDirect}
              </a>
              {d.githubBackup && (
                <a className="block mt-3 text-center text-sm text-sky-300" href={d.githubBackup[os]}>
                  {zh ? 'GitHub 备用下载' : 'Download from GitHub'}
                </a>
              )}
              {!mac && d.windowsPortableUrl && (
                <div className="mt-4 flex flex-wrap justify-center gap-x-4 gap-y-2 border-t border-white/10 pt-3 text-sm">
                  <a href={d.windowsPortableUrl} data-testid="windows-portable" className="text-sky-300">
                    {zh ? '下载 ZIP 免安装版' : 'Download portable ZIP'}
                  </a>
                  {d.githubBackup?.portable && (
                    <a className="text-slate-300" href={d.githubBackup.portable}>
                      {zh ? 'GitHub 备用 ZIP' : 'ZIP on GitHub'}
                    </a>
                  )}
                </div>
              )}
            </article>
          );
        })}
      </div>
      <div className="flex flex-wrap gap-5 text-sm mt-5 text-sky-300">
        <a href={d.notesUrl ?? d.releasesPageUrl}>{zh ? '更新日志' : 'Release notes'}</a>
        {d.checksumUrl && <a href={d.checksumUrl}>SHA256SUMS.txt</a>}
        <a href={siteFile(lang + '/guide/#build')}>{t.download.source.title} ↗</a>
      </div>
      <details className="mt-5 text-sm text-slate-300 leading-relaxed">
        <summary className="cursor-pointer py-2">
          {zh ? '安装、更新与文件校验' : 'Installation, updates and integrity checks'}
        </summary>
        <p className="mt-3">
          {zh
            ? '从 v1.0.1 起，只有发现新版本时，顶栏才会显示「更新」。如需手动检查，请打开「设置 → 版本与更新 → 立即检查更新」。'
            : 'Starting with v1.0.1, the Update button appears in the top bar only when a new version is available. You can check manually in Settings → Version & Updates.'}
        </p>
        <p className="mt-3">
          {zh
            ? '当前安装包未使用商业开发者证书签名。请从项目发布页下载，核对文件摘要后再打开。若摘要不匹配，请停止安装。'
            : 'These builds lack a commercial developer signature. Download from the project release page and compare the hash before opening. Stop if it differs.'}
        </p>
        <div className="grid md:grid-cols-2 gap-6 mt-5">
          {platforms.map((os) => (
            <div className="min-w-0" key={os}>
              <strong>{t.download[os].osName}</strong>
              <p className="my-2">
                {zh
                  ? '在下载目录中运行，核对 SHA256SUMS.txt 中的对应值。'
                  : 'Run in Downloads and compare against SHA256SUMS.txt.'}
              </p>
              <pre className="overflow-auto bg-black/40 text-xs p-3 mb-2">
                {os === 'macos'
                  ? 'shasum -a 256 VoxRack-macOS.dmg'
                  : hasSetup
                    ? 'Get-FileHash .\\VoxRack-Setup.exe -Algorithm SHA256'
                    : 'Get-FileHash .\\VoxRack-Windows-x64.zip -Algorithm SHA256'}
              </pre>
              {os === 'macos'
                ? zh
                  ? '打开 DMG，将 VoxRack 拖入「应用程序」。'
                  : 'Open the DMG and drag VoxRack to Applications.'
                : <>
                    {hasSetup && <p>{zh ? '双击 VoxRack-Setup.exe，按提示安装。可在开始菜单中打开 VoxRack。'
                      : 'Run VoxRack-Setup.exe and follow the prompts. Open VoxRack from the Start menu.'}</p>}
                    {d.windowsPortableUrl && <pre className="overflow-auto bg-black/40 text-xs p-3 my-2">
                      {'Get-FileHash .\\VoxRack-Windows-x64.zip -Algorithm SHA256'}
                    </pre>}
                    {(!hasSetup || d.windowsPortableUrl) && (zh
                      ? '免安装版请完整解压 ZIP，双击 VoxRack.exe。'
                      : 'For the portable version, extract the ZIP fully and launch VoxRack.exe.')}
                  </>}
            </div>
          ))}
        </div>
      </details>
    </section>
  );
}

export function BuildGuide({ visitorOs }: { visitorOs: VisitorOs }) {
  const { lang, t } = useI18n();
  const [buildTab, setBuildTab] = useState<BuildTab>(() =>
    visitorOs === 'windows' ? 'windows' : 'macos'
  );
  const sourceCopy = useCopyFeedback();
  const asioCopy = useCopyFeedback();

  const terminalPanelId = useId();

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

  return (
    <section id="build" className="wrap pb-14">
      <h2 className="text-2xl font-bold">{lang === 'zh' ? '获取源码' : 'Get the source'}</h2>
      <pre className="mt-4 overflow-x-auto text-sm text-slate-300">
        {'git clone https://github.com/zq940222/VoxRack.git\\ncd VoxRack'}
      </pre>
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
    </section>
  );
}
