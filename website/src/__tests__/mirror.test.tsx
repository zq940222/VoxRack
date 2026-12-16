import { render, screen } from '@testing-library/react';
import { afterEach, expect, it, vi } from 'vitest';
import { fetchLatestReleaseDownloads, LATEST_RELEASE_API_URL } from '../utils/platform';
import { DownloadSection } from '../components/DownloadSection';
import { I18nProvider } from '../i18n/I18nContext';

const release = {
  tag_name: 'v0.1.1',
  assets: ['VoxRack-macOS.dmg', 'VoxRack-Windows-x64.zip', 'SHA256SUMS.txt'].map(name => ({
    name, size: 123, browser_download_url: 'https://github.com/zq940222/VoxRack/releases/download/v0.1.1/' + name,
  })),
};

afterEach(() => vi.unstubAllEnvs());

it('serves versioned downloads from Pages with matching GitHub alternatives', async () => {
  vi.stubEnv('VITE_SITE_ORIGIN', 'https://site.example');
  const requests: string[] = [];
  const downloads = await fetchLatestReleaseDownloads(async url => {
    requests.push(String(url));
    return Response.json(release);
  });
  expect(requests).toEqual(['/downloads/latest.json']);
  expect(downloads.checksumUrl).toBe('/downloads/v0.1.1/SHA256SUMS.txt');
  render(<I18nProvider><DownloadSection visitorOs="macos" downloads={downloads} /></I18nProvider>);
  expect(screen.getByTestId('download-card-macos-cta')).toHaveAttribute('href', '/downloads/v0.1.1/VoxRack-macOS.dmg');
  expect(screen.getByTestId('download-card-windows-cta')).toHaveAttribute('href', '/downloads/v0.1.1/VoxRack-Windows-x64.zip');
  for (const asset of release.assets.slice(0,2))
    expect(document.querySelector(`a[href="${asset.browser_download_url}"]`)).toBeTruthy();
});

it('falls back to GitHub for incomplete or invalid mirrors', async () => {
  vi.stubEnv('VITE_SITE_ORIGIN', 'https://site.example');
  const result = await fetchLatestReleaseDownloads(async url => Response.json(
    url === LATEST_RELEASE_API_URL ? release : { ...release, assets: release.assets.slice(0,1) }
  ));
  expect(result.windowsUrl).toBe(release.assets[1].browser_download_url);
});

it('offers the EXE first, a separate portable ZIP and matching GitHub alternatives', async () => {
  vi.stubEnv('VITE_SITE_ORIGIN', 'https://voxrack.qzai.org');
  const setup = {
    name: 'VoxRack-Setup.exe', size: 10485760,
    browser_download_url: 'https://github.com/zq940222/VoxRack/releases/download/v0.1.1/VoxRack-Setup.exe',
  };
  const downloads = await fetchLatestReleaseDownloads(async () => Response.json({
    ...release, assets: [...release.assets, setup],
  }));
  render(<I18nProvider><DownloadSection visitorOs="windows" downloads={downloads} /></I18nProvider>);
  const main = screen.getByTestId('download-card-windows-cta');
  expect(main).toHaveAttribute('href', '/downloads/v0.1.1/VoxRack-Setup.exe');
  expect(main).toHaveTextContent(/EXE/i);
  expect(screen.getByTestId('download-card-windows')).toHaveTextContent('10.0 MiB');
  expect(screen.getByTestId('windows-portable')).toHaveAttribute('href', '/downloads/v0.1.1/VoxRack-Windows-x64.zip');
  for (const file of [setup, release.assets[1]]) {
    expect(document.querySelector(`a[href="${file.browser_download_url}"]`)).toBeTruthy();
  }
});

it('ignores a setup executable hosted outside this release', async () => {
  const result = await fetchLatestReleaseDownloads(async () => Response.json({
    ...release, assets: [...release.assets, { name: 'VoxRack-Setup.exe', browser_download_url: 'https://example.org/other.exe' }],
  }));
  expect(result.windowsUrl).toBe(release.assets[1].browser_download_url);
  expect(result.windowsPortableUrl).toBeUndefined();
});
