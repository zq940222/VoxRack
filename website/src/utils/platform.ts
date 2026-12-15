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
  releasesPageUrl: string;
  actionsPageUrl: string;
  isDirectAsset: boolean;
}

interface GitHubReleaseAsset {
  name?: unknown;
  browser_download_url?: unknown;
}

interface GitHubLatestReleasePayload {
  tag_name?: unknown;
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

export function getDefaultDownloads(): ReleaseDownloads {
  return {
    version: 'v0.1.1',
    repoUrl: REPO_URL,
    macosUrl: RELEASES_PAGE_URL,
    windowsUrl: RELEASES_PAGE_URL,
    releasesPageUrl: RELEASES_PAGE_URL,
    actionsPageUrl: ACTIONS_PAGE_URL,
    isDirectAsset: false,
  };
}

function isValidAsset(
  candidate: unknown
): candidate is { name: string; browser_download_url: string } {
  if (typeof candidate !== 'object' || candidate === null) {
    return false;
  }
  const asset = candidate as GitHubReleaseAsset;
  return (
    typeof asset.name === 'string' &&
    asset.name.trim().length > 0 &&
    typeof asset.browser_download_url === 'string' &&
    asset.browser_download_url.startsWith('https://')
  );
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
      fetchImpl(LATEST_RELEASE_API_URL, {
        method: 'GET',
        headers: {
          Accept: 'application/vnd.github+json',
        },
        signal: controller.signal,
      }),
      timeoutPromise,
    ]);

    if (!response.ok) {
      return fallback;
    }

    const payload = (await response.json()) as GitHubLatestReleasePayload;
    const rawAssets = Array.isArray(payload?.assets) ? payload.assets : [];
    const validAssets = rawAssets.filter(isValidAsset);

    const macosAsset = validAssets.find((a) => a.name.toLowerCase().endsWith('.dmg'));
    const windowsZipAsset = validAssets.find((a) => a.name.toLowerCase().endsWith('.zip'));
    const windowsExeAsset = validAssets.find((a) => a.name.toLowerCase().endsWith('.exe'));
    const windowsAsset = windowsZipAsset ?? windowsExeAsset;

    if (!macosAsset && !windowsAsset) {
      return fallback;
    }

    const version =
      typeof payload?.tag_name === 'string' && payload.tag_name.trim().length > 0
        ? payload.tag_name.trim()
        : fallback.version;

    return {
      version,
      repoUrl: REPO_URL,
      macosUrl: macosAsset ? macosAsset.browser_download_url : fallback.macosUrl,
      windowsUrl: windowsAsset ? windowsAsset.browser_download_url : fallback.windowsUrl,
      releasesPageUrl: RELEASES_PAGE_URL,
      actionsPageUrl: ACTIONS_PAGE_URL,
      isDirectAsset: true,
    };
  } catch {
    return fallback;
  } finally {
    if (timeoutId !== undefined) {
      clearTimeout(timeoutId);
    }
  }
}
