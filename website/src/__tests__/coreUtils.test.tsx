import { version as packageVersion } from '../../package.json';
import { fireEvent, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import {
  CONSOLE_PRESETS,
  EQ_BAND_LIMITS,
  clampBandUpdate,
  computeEqResponseDb,
  type EqBand,
} from '../utils/eqMath';
import {
  REPO_URL,
  detectVisitorOs,
  fetchLatestReleaseDownloads,
  getDefaultDownloads,
} from '../utils/platform';
import { I18nProvider, useI18n } from '../i18n/I18nContext';
import { translations } from '../i18n/translations';

function makeFlatBands(): [EqBand, EqBand, EqBand, EqBand] {
  return [
    {
      id: 'lowShelf',
      label: 'L',
      freqHz: 120,
      gainDb: 0,
      q: 0.707,
      minHz: EQ_BAND_LIMITS[0].minHz,
      maxHz: EQ_BAND_LIMITS[0].maxHz,
      color: '#f59e0b',
    },
    {
      id: 'mid1',
      label: '1',
      freqHz: 800,
      gainDb: 0,
      q: 1.0,
      minHz: EQ_BAND_LIMITS[1].minHz,
      maxHz: EQ_BAND_LIMITS[1].maxHz,
      color: '#38bdf8',
    },
    {
      id: 'mid2',
      label: '2',
      freqHz: 2500,
      gainDb: 0,
      q: 1.0,
      minHz: EQ_BAND_LIMITS[2].minHz,
      maxHz: EQ_BAND_LIMITS[2].maxHz,
      color: '#a78bfa',
    },
    {
      id: 'highShelf',
      label: 'H',
      freqHz: 10000,
      gainDb: 0,
      q: 0.707,
      minHz: EQ_BAND_LIMITS[3].minHz,
      maxHz: EQ_BAND_LIMITS[3].maxHz,
      color: '#10b981',
    },
  ];
}

function I18nProbe() {
  const { lang, toggleLang, setLang, t } = useI18n();
  return (
    <div>
      <span data-testid="lang">{lang}</span>
      <span data-testid="nav-features">{t.nav.features}</span>
      <span data-testid="preset-talk">{t.console.presets.talk.name}</span>
      <button type="button" onClick={toggleLang}>
        toggle
      </button>
      <button type="button" onClick={() => setLang('en')}>
        force-en
      </button>
    </div>
  );
}

afterEach(() => {
  vi.restoreAllMocks();
});

describe('RBJ Biquad EQ Math & Presets (eqMath.ts)', () => {
  it('defines exact hardware EQ band frequency limits and 4 factory scene presets', () => {
    expect(EQ_BAND_LIMITS).toEqual([
      { minHz: 40, maxHz: 400 },
      { minHz: 200, maxHz: 2500 },
      { minHz: 1000, maxHz: 8000 },
      { minHz: 4000, maxHz: 18000 },
    ]);

    expect(Object.keys(CONSOLE_PRESETS)).toEqual(['talk', 'pop', 'clean', 'dry']);
    expect(CONSOLE_PRESETS.talk.duckingEnabled).toBe(true);
    expect(CONSOLE_PRESETS.pop.reverbEnabled).toBe(true);
    expect(CONSOLE_PRESETS.pop.delayEnabled).toBe(true);
    expect(CONSOLE_PRESETS.clean.reverbEnabled).toBe(true);
    expect(CONSOLE_PRESETS.clean.delayEnabled).toBe(false);
    expect(CONSOLE_PRESETS.dry.eqEnabled).toBe(false);
  });

  it('returns ~0 dB (±0.15 dB) at 1000 Hz when all bands are flat and HPF is 20 Hz', () => {
    const flatBands = makeFlatBands();
    const dbAt1k = computeEqResponseDb(1000, 20, flatBands, 48000);
    expect(Math.abs(dbAt1k)).toBeLessThanOrEqual(0.15);
  });

  it('attenuates 40 Hz by <= -12 dB when HPF is set to 150 Hz', () => {
    const flatBands = makeFlatBands();
    const dbAt40 = computeEqResponseDb(40, 150, flatBands, 48000);
    expect(dbAt40).toBeLessThanOrEqual(-12);
  });

  it('produces +9 dB (±0.25 dB) at 2500 Hz for a +9 dB peak filter and zero NaN/Infinity across 20..20000 Hz', () => {
    const bands = makeFlatBands();
    bands[2] = { ...bands[2], freqHz: 2500, gainDb: 9, q: 1.2 };

    const dbAtPeak = computeEqResponseDb(2500, 20, bands, 48000);
    expect(dbAtPeak).toBeGreaterThanOrEqual(8.75);
    expect(dbAtPeak).toBeLessThanOrEqual(9.25);

    for (let i = 0; i <= 120; i += 1) {
      const freq = 20 * Math.pow(1000, i / 120);
      const response = computeEqResponseDb(freq, 85, bands, 48000);
      expect(Number.isFinite(response)).toBe(true);
      expect(Number.isNaN(response)).toBe(false);
    }

    // Also verify shelf filters and malformed inputs remain finite
    const shelfBands = makeFlatBands();
    shelfBands[0] = { ...shelfBands[0], gainDb: 6 };
    shelfBands[3] = { ...shelfBands[3], gainDb: -6 };
    expect(computeEqResponseDb(50, 20, shelfBands, 48000)).toBeGreaterThan(3);
    expect(computeEqResponseDb(16000, 20, shelfBands, 48000)).toBeLessThan(-3);
    expect(Number.isFinite(computeEqResponseDb(Number.NaN, Number.NaN, shelfBands, 0))).toBe(true);
  });

  it('clamps out-of-range frequency 99999 Hz on band 0 to 400 Hz and gain -40 dB to -15 dB', () => {
    const band0 = makeFlatBands()[0];
    const clampedHighFreqLowGain = clampBandUpdate(band0, 99999, -40);
    expect(clampedHighFreqLowGain.freqHz).toBe(400);
    expect(clampedHighFreqLowGain.gainDb).toBe(-15);
    // Original object remains immutable
    expect(band0.freqHz).toBe(120);
    expect(band0.gainDb).toBe(0);

    const clampedLowFreqHighGain = clampBandUpdate(band0, 5, 48);
    expect(clampedLowFreqHighGain.freqHz).toBe(40);
    expect(clampedLowFreqHighGain.gainDb).toBe(15);
  });
});

describe('Visitor OS Detection & Progressive Release Resolver (platform.ts)', () => {
  it('identifies Macintosh, Win64, iPhone/iPad as other, and empty string as other', () => {
    expect(
      detectVisitorOs(
        'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15',
        'MacIntel'
      )
    ).toBe('macos');
    expect(
      detectVisitorOs('Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36', 'Win64')
    ).toBe('windows');
    expect(detectVisitorOs('Win64')).toBe('windows');
    expect(
      detectVisitorOs(
        'Mozilla/5.0 (iPhone; CPU iPhone OS 17_4 like Mac OS X) AppleWebKit/605.1.15',
        'iPhone'
      )
    ).toBe('other');
    expect(
      detectVisitorOs(
        'Mozilla/5.0 (iPad; CPU OS 17_4 like Mac OS X) AppleWebKit/605.1.15',
        'iPad'
      )
    ).toBe('other');
    expect(detectVisitorOs('')).toBe('other');
  });

  it('extracts .dmg and .zip browser_download_url + tag_name from mocked GitHub Releases API JSON', async () => {
    const mockReleasePayload = {
      tag_name: 'v0.2.0',
      assets: [
        {
          name: 'VoxRack-macOS.dmg',
          browser_download_url:
            'https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg',
        },
        {
          name: 'VoxRack-Windows-x64.zip',
          browser_download_url:
            'https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-Windows-x64.zip',
        },
      ],
    };

    const mockFetch = vi.fn(async () =>
      new Response(JSON.stringify(mockReleasePayload), {
        status: 200,
        headers: { 'Content-Type': 'application/json' },
      })
    ) as unknown as typeof fetch;

    const resolved = await fetchLatestReleaseDownloads(mockFetch, 2000);
    expect(resolved.version).toBe('v0.2.0');
    expect(resolved.isDirectAsset).toBe(true);
    expect(resolved.macosUrl).toBe(
      'https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg'
    );
    expect(resolved.windowsUrl).toBe(
      'https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-Windows-x64.zip'
    );
    expect(resolved.releasesPageUrl).toBe('https://github.com/zq940222/VoxRack/releases');
    expect(resolved.actionsPageUrl).toBe(
      'https://github.com/zq940222/VoxRack/actions/workflows/build.yml'
    );
    expect(REPO_URL).toBe('https://github.com/zq940222/VoxRack');
  });

  it('keeps the correct binary and checksum together when other ZIPs are present', async () => {
    const base = 'https://github.com/zq940222/VoxRack/releases/download/v0.5.0/';
    const result = await fetchLatestReleaseDownloads(async () => Response.json({
      tag_name: 'v0.5.0',
      assets: [
        { name: 'symbols.zip', browser_download_url: base + 'symbols.zip' },
        { name: 'VoxRack-Windows-x64.zip', browser_download_url: base + 'VoxRack-Windows-x64.zip', size: 7340032 },
        { name: 'SHA256SUMS.txt', browser_download_url: base + 'SHA256SUMS.txt' },
      ],
    }));
    expect(result.windowsUrl).toBe(base + 'VoxRack-Windows-x64.zip');
    expect(result.windowsBytes).toBe(7340032);
    expect(result.checksumUrl).toBe(base + 'SHA256SUMS.txt');
    expect(result.macosUrl).toBe(result.releasesPageUrl);
  });

  it('falls back cleanly to getDefaultDownloads() on HTTP 404, HTTP 403, network rejection, or timeout', async () => {
    const expectedFallback = getDefaultDownloads();
    expect(expectedFallback).toMatchObject({
      version: `v${packageVersion}`,
      macosUrl: 'https://github.com/zq940222/VoxRack/releases/latest/download/VoxRack-macOS.dmg',
      windowsUrl: 'https://github.com/zq940222/VoxRack/releases/latest/download/VoxRack-Setup.exe',
      windowsPortableUrl: 'https://github.com/zq940222/VoxRack/releases/latest/download/VoxRack-Windows-x64.zip',
      releasesPageUrl: 'https://github.com/zq940222/VoxRack/releases',
      actionsPageUrl: 'https://github.com/zq940222/VoxRack/actions/workflows/build.yml',
      isDirectAsset: true,
    });

    const fetch404 = vi.fn(async () => new Response('Not Found', { status: 404 })) as unknown as typeof fetch;
    expect(await fetchLatestReleaseDownloads(fetch404, 500)).toEqual(expectedFallback);

    const fetch403 = vi.fn(async () => new Response('Rate limited', { status: 403 })) as unknown as typeof fetch;
    expect(await fetchLatestReleaseDownloads(fetch403, 500)).toEqual(expectedFallback);

    const fetchRejected = vi.fn(async () => {
      throw new Error('Offline');
    }) as unknown as typeof fetch;
    expect(await fetchLatestReleaseDownloads(fetchRejected, 500)).toEqual(expectedFallback);

    const fetchTimeout = vi.fn(
      (_input: RequestInfo | URL, init?: RequestInit) =>
        new Promise<Response>((_resolve, reject) => {
          init?.signal?.addEventListener('abort', () => {
            reject(new DOMException('Aborted', 'AbortError'));
          });
        })
    ) as unknown as typeof fetch;
    expect(await fetchLatestReleaseDownloads(fetchTimeout, 25)).toEqual(expectedFallback);
  });
});

describe('Bilingual i18n Context & Translations (I18nContext.tsx / translations.ts)', () => {
  it('respects explicit locale URLs before browser language and saved preferences', () => {
    localStorage.setItem('voxrack-lang', 'zh');
    window.history.replaceState(null, '', '/VoxRack/en/guide/');
    try {
      render(<I18nProvider><I18nProbe /></I18nProvider>);
      expect(screen.getByTestId('lang')).toHaveTextContent('en');
    } finally {
      window.history.replaceState(null, '', '/');
    }
  });

  it('defaults to zh, toggles cleanly to en and back, and provides complete section copy', () => {
    window.localStorage.removeItem('voxrack-lang');

    render(
      <I18nProvider>
        <I18nProbe />
      </I18nProvider>
    );

    expect(screen.getByTestId('lang')).toHaveTextContent('zh');
    expect(screen.getByTestId('nav-features')).toHaveTextContent(translations.zh.nav.features);
    expect(screen.getByTestId('preset-talk')).toHaveTextContent('直播聊天');

    fireEvent.click(screen.getByRole('button', { name: 'toggle' }));
    expect(screen.getByTestId('lang')).toHaveTextContent('en');
    expect(screen.getByTestId('nav-features')).toHaveTextContent(translations.en.nav.features);

    fireEvent.click(screen.getByRole('button', { name: 'toggle' }));
    expect(screen.getByTestId('lang')).toHaveTextContent('zh');

    expect(translations.zh.features.cards).toHaveLength(6);
    expect(translations.en.features.cards).toHaveLength(6);
    expect(translations.zh.streamingGuide.tabs.macos.steps).toHaveLength(3);
    expect(translations.en.streamingGuide.tabs.windows.steps).toHaveLength(3);
    expect(translations.zh.faq.items.length).toBeGreaterThanOrEqual(4);
    expect(translations.en.faq.items.length).toBe(translations.zh.faq.items.length);
  });

  it('survives a mocked localStorage that throws SecurityError on read and write', () => {
    const throwingStorage = {
      getItem: () => {
        throw new DOMException('Blocked localStorage read', 'SecurityError');
      },
      setItem: () => {
        throw new DOMException('Blocked localStorage write', 'SecurityError');
      },
      removeItem: () => {
        throw new DOMException('Blocked localStorage remove', 'SecurityError');
      },
      clear: () => {},
      key: () => null,
      length: 0,
    };

    vi.spyOn(window, 'localStorage', 'get').mockReturnValue(throwingStorage as Storage);

    expect(() =>
      render(
        <I18nProvider>
          <I18nProbe />
        </I18nProvider>
      )
    ).not.toThrow();

    expect(screen.getByTestId('lang')).toHaveTextContent('zh');
    expect(() => fireEvent.click(screen.getByRole('button', { name: 'force-en' }))).not.toThrow();
    expect(screen.getByTestId('lang')).toHaveTextContent('en');
  });
});
