import type { Plugin } from 'vite';
import { translations, type Lang } from './src/i18n/translations';
import { siteUrl as githubUrl } from './src/utils/routes';

// GitHub Pages serves directories verbatim, without a SPA rewrite rule.
export function localizedPages(): Plugin {
  const origin = process.env.VITE_SITE_ORIGIN;
  if (origin && !/^https:\/\/[a-z0-9-]+(?:\.[a-z0-9-]+)+$/.test(origin))
    throw new Error('Expected HTTPS site origin without a path or trailing slash');
  const siteUrl = origin ? origin + '/' : githubUrl;
  return {
    name: 'voxrack-localized-pages',
    enforce: 'post',
    generateBundle(_, bundle) {
      const index = bundle['index.html'];
      if (index?.type !== 'asset') throw new Error('Missing homepage');
      const html = String(index.source).replace(githubUrl + 'share.jpg', siteUrl + 'share.jpg');
      const urls: string[] = [];
      function page(lang: Lang, guide: boolean, root = false) {
        const suffix = guide ? 'guide/' : '';
        const path = root ? '' : lang + '/' + suffix;
        const url = siteUrl + path;
        const meta = translations[lang].meta;
        const title = guide
          ? lang === 'zh'
            ? 'VoxRack 使用指南'
            : 'VoxRack User Guide'
          : meta.title;
        const description = !guide
          ? meta.description
          : lang === 'zh'
            ? '配置 OBS 直播推流、虚拟声卡、AI 调音、CLI 与 MCP，或从源码构建 VoxRack。'
            : 'Set up OBS streaming, virtual audio devices, AI tuning, CLI and MCP, or build VoxRack from source.';
        const schema = guide
          ? { '@type': 'TechArticle', headline: title }
          : {
              '@type': 'SoftwareApplication',
              name: 'VoxRack',
              applicationCategory: 'MultimediaApplication',
              operatingSystem: 'macOS, Windows',
              offers: { '@type': 'Offer', price: 0, priceCurrency: 'USD' },
            };
        urls.push(url);
        const extra = `
    <link rel="canonical" href="${url}" />
    <link rel="alternate" hreflang="zh-CN" href="${siteUrl}zh/${suffix}" />
    <link rel="alternate" hreflang="en" href="${siteUrl}en/${suffix}" />
    <link rel="alternate" hreflang="x-default" href="${guide ? siteUrl + 'en/guide/' : siteUrl}" />
    <meta property="og:url" content="${url}" />
    <meta name="twitter:card" content="summary_large_image" />
    <script type="application/ld+json">${JSON.stringify({ '@context': 'https://schema.org', ...schema, url, description })}</script>`;
        return html
          .replace('lang="zh-CN"', lang === 'zh' ? 'lang="zh-CN"' : 'lang="en"')
          .replace(/<title>.*?<\/title>/, `<title>${title}</title>${extra}`)
          .replace(
            /((?:name="description"|property="og:description")\s+content=")[^"]+"/g,
            `$1${description}"`
          )
          .replace(/(property="og:title"\s+content=")[^"]+"/, `$1${title}"`)
          .replaceAll('="./', '="' + (root ? './' : guide ? '../../' : '../'))
          .replace(
            '<div id="root"></div>',
            `<div id="root"><h1>${title}</h1><p>${description}</p>
            <a href="${siteUrl}zh/${suffix}">中文</a> · <a href="${siteUrl}en/${suffix}">English</a>
            <a href="https://github.com/zq940222/VoxRack/releases/latest">GitHub Releases</a></div>`
          );
      }
      index.source = page('zh', false, true);
      for (const lang of ['zh', 'en'] as const) {
        for (const guide of [false, true]) {
          this.emitFile({
            type: 'asset',
            fileName: lang + (guide ? '/guide/' : '/') + 'index.html',
            source: page(lang, guide),
          });
        }
      }
      this.emitFile({
        type: 'asset',
        fileName: 'sitemap.xml',
        source: `<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">${urls.map((url) => `<url><loc>${url}</loc></url>`).join('')}</urlset>`,
      });
      this.emitFile({
        type: 'asset',
        fileName: 'robots.txt',
        source: `User-agent: *\nAllow: /\nSitemap: ${siteUrl}sitemap.xml\n`,
      });
    },
  };
}
