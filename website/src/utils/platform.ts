import { version as packageVersion } from '../../package.json';

export const REPO_URL = 'https://github.com/zq940222/VoxRack';
export const RELEASES_PAGE_URL = `${REPO_URL}/releases`;
export const ACTIONS_PAGE_URL = `${REPO_URL}/actions/workflows/build.yml`;
export const LATEST_RELEASE_API_URL =
  'https://api.github.com/repos/zq940222/VoxRack/releases/latest';

export type VisitorOs = 'macos' | 'windows' | 'other';

export interface ReleaseDownloads {
  version: string;
  repoUrl: string;
  macosUrl: string;
  windowsUrl: string;
  windowsPortableUrl?: string;
  releasesPageUrl: string;
  actionsPageUrl: string;
  isDirectAsset: boolean;
  macosBytes?: number;
  windowsBytes?: number;
  published?: string;
  notesUrl?: string;
  checksumUrl?: string;
  githubBackup?: { macos: string; windows: string; portable?: string };
}

interface GitHubReleaseAsset {
  name?: unknown;
  size?: unknown;
  browser_download_url?: unknown;
}

interface GitHubLatestReleasePayload {
  tag_name?: unknown;
  published_at?: unknown;
  assets?: unknown;
}

export function detectVisitorOs(userAgent?: string, platform?: string): VisitorOs {
  const hasExplicitArgs = userAgent !== undefined || platform !== undefined;
  const rawUa = hasExplicitArgs
    ? (userAgent ?? '')
    : typeof navigator !== 'undefined'
      ? navigator.userAgent
      : '';
  const rawPlatform = hasExplicitArgs
    ? (platform ?? '')
    : typeof navigator !== 'undefined'
      ? navigator.platform
      : '';

  const combined = `${rawUa} ${rawPlatform}`.trim().toLowerCase();
  if (!combined) {
    return 'other';
  }

  // Mobile/tablet OSes include "like Mac OS X" in WebKit UAs — exclude them first.
  if (!hasExplicitArgs && /macintel/.test(combined) && navigator.maxTouchPoints > 1) return 'other';
  if (/\b(iphone|ipad|ipod|android|cros)\b/.test(combined)) {
    return 'other';
  }

  if (/\b(windows|win64|win32|wow64|winnt)\b/.test(combined)) {
    return 'windows';
  }

  if (/\b(macintosh|macintel|macppc|mac68k|darwin)\b|mac os x/.test(combined)) {
    return 'macos';
  }

  return 'other';
}

const mac = 'VoxRack-macOS.dmg';
const setup = 'VoxRack-Setup.exe';
const portable = 'VoxRack-Windows-x64.zip';
const sums = 'SHA256SUMS.txt';

export function getDefaultDownloads(): ReleaseDownloads {
  const latest = `${RELEASES_PAGE_URL}/latest`;
  return {
    version: `v${packageVersion}`,
    repoUrl: REPO_URL,
    macosUrl: `${latest}/download/${mac}`,
    windowsUrl: `${latest}/download/${setup}`,
    windowsPortableUrl: `${latest}/download/${portable}`,
    notesUrl: latest,
    checksumUrl: `${latest}/download/${sums}`,
    releasesPageUrl: RELEASES_PAGE_URL,
    actionsPageUrl: ACTIONS_PAGE_URL,
    isDirectAsset: true,
  };
}

export async function fetchLatestReleaseDownloads(
  fetchImpl: typeof fetch | undefined = typeof fetch !== 'undefined' ? fetch : undefined,
  timeoutMs = 4000
): Promise<ReleaseDownloads> {
  const fallback = getDefaultDownloads();
  if (!fetchImpl) {
    return fallback;
  }

  const safeTimeoutMs = Number.isFinite(timeoutMs) && timeoutMs > 0 ? timeoutMs : 4000;
  if (import.meta.env.VITE_SITE_ORIGIN) {
    const mirror = await readRelease(fetchImpl, safeTimeoutMs, true);
    if (mirror.githubBackup) return mirror;
  }
  return readRelease(fetchImpl, safeTimeoutMs, false);
}

async function readRelease(fetchImpl: typeof fetch, safeTimeoutMs: number, mirror: boolean): Promise<ReleaseDownloads> {
  const fallback = getDefaultDownloads();
  const controller = new AbortController();
  let timeoutId: ReturnType<typeof setTimeout> | undefined;

  try {
    const timeoutPromise = new Promise<never>((_resolve, reject) => {
      timeoutId = setTimeout(() => {
        controller.abort();
        reject(new Error('Release fetch timed out'));
      }, safeTimeoutMs);
    });

    const response = await Promise.race([
      fetchImpl(mirror ? '/downloads/latest.json' : LATEST_RELEASE_API_URL, {
        method: 'GET',
        headers: {
          Accept: mirror ? 'application/json' : 'application/vnd.github+json',
        },
        signal: controller.signal,
      }),
      timeoutPromise,
    ]);

    if (!response.ok) {
      return fallback;
    }

    const payload = (await response.json()) as GitHubLatestReleasePayload;
    const version = payload?.tag_name;
    if (
      typeof version !== 'string' ||
      !/^v?\d+\.\d+\.\d+$/.test(version) ||
      !Array.isArray(payload.assets)
    ) {
      return fallback;
    }
    const files = payload.assets as GitHubReleaseAsset[];
    function asset(name: string) {
      const url = `${RELEASES_PAGE_URL}/download/${version}/${name}`;
      const file = files.find((item) => item?.name === name && item.browser_download_url === url);
      if (!file) return undefined;
      return { url, bytes: typeof file.size === 'number' && file.size > 0 ? file.size : undefined };
    }
    const dmg = asset(mac);
    const exe = asset(setup);
    const zip = asset(portable);
    if (!dmg && !zip && !exe) return fallback;
    const checksum = asset(sums);
    if (mirror && (!dmg || !zip || !checksum || !version.startsWith('v'))) return fallback;
    const base = '/downloads/' + version + '/';
    return {
      ...fallback,
      version,
      macosUrl: mirror ? base + mac : dmg?.url ?? RELEASES_PAGE_URL,
      windowsUrl: mirror ? base + (exe ? setup : portable) : exe?.url ?? zip?.url ?? RELEASES_PAGE_URL,
      windowsPortableUrl: exe && zip ? (mirror ? base + portable : zip.url) : undefined,
      githubBackup: mirror && dmg && zip
        ? { macos: dmg.url, windows: exe?.url ?? zip.url, portable: exe ? zip.url : undefined }
        : undefined,
      macosBytes: dmg?.bytes,
      windowsBytes: (exe ?? zip)?.bytes,
      notesUrl: `${RELEASES_PAGE_URL}/tag/${version}`,
      checksumUrl: mirror ? base + sums : checksum?.url,
      published:
        typeof payload.published_at === 'string' && /^\d{4}-\d{2}-\d{2}T/.test(payload.published_at)
          ? payload.published_at.slice(0, 10)
          : undefined,
    };
  } catch {
    return fallback;
  } finally {
    if (timeoutId !== undefined) {
      clearTimeout(timeoutId);
    }
  }
}
