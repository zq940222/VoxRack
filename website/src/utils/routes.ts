import type { Lang } from '../i18n/translations';

export const siteUrl = 'https://zq940222.github.io/VoxRack/';

export function currentPage() {
  const path = window.location.pathname.replace(/index\.html$/, '');
  const match = path.match(/\/(zh|en)\/(guide\/)?$/);
  const locale = match?.[1] as Lang | undefined;
  const guide = Boolean(match?.[2]);
  return { locale, guide, root: guide ? '../../' : locale ? '../' : './' };
}

export function siteFile(file: string) {
  return currentPage().root + file;
}
