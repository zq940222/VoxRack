import { AiAgentSection } from '../components/AiAgentSection';
import { Navbar } from '../components/Navbar';
import { act, fireEvent, render, screen, waitFor, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import App from '../App';
import { BentoFeatures } from '../components/BentoFeatures';
import { BuildGuide, DownloadSection } from '../components/DownloadSection';
import { FaqSection } from '../components/FaqSection';
import { Footer } from '../components/Footer';
import { SignalFlowSection } from '../components/SignalFlowSection';
import { StreamingGuide } from '../components/StreamingGuide';
import { I18nProvider } from '../i18n/I18nContext';
import { translations } from '../i18n/translations';
import { getDefaultDownloads, type ReleaseDownloads } from '../utils/platform';

function makeDirectDownloads(overrides?: Partial<ReleaseDownloads>): ReleaseDownloads {
  return {
    version: 'v0.3.0',
    repoUrl: 'https://github.com/zq940222/VoxRack',
    macosUrl: 'https://github.com/zq940222/VoxRack/releases/download/v0.3.0/VoxRack-macOS.dmg',
    windowsUrl:
      'https://github.com/zq940222/VoxRack/releases/download/v0.3.0/VoxRack-Windows-x64.zip',
    releasesPageUrl: 'https://github.com/zq940222/VoxRack/releases',
    actionsPageUrl: 'https://github.com/zq940222/VoxRack/actions/workflows/build.yml',
    isDirectAsset: true,
    ...overrides,
  };
}

describe('Landing Sections & Full Page Assembly (Task 4)', () => {
  const originalClipboardDescriptor = Object.getOwnPropertyDescriptor(navigator, 'clipboard');
  const originalMediaDevicesDescriptor = Object.getOwnPropertyDescriptor(
    navigator,
    'mediaDevices'
  );

  beforeEach(() => {
    window.localStorage.removeItem('voxrack-lang');
    vi.restoreAllMocks();
    vi.spyOn(globalThis, 'fetch').mockResolvedValue(
      new Response('Not Found', { status: 404 })
    );
  });

  afterEach(() => {
    if (originalClipboardDescriptor) {
      Object.defineProperty(navigator, 'clipboard', originalClipboardDescriptor);
    } else {
      delete (navigator as { clipboard?: Clipboard }).clipboard;
    }

    if (originalMediaDevicesDescriptor) {
      Object.defineProperty(navigator, 'mediaDevices', originalMediaDevicesDescriptor);
    } else {
      delete (navigator as { mediaDevices?: MediaDevices }).mediaDevices;
    }
  });

  it('renders full <App /> with all major landmark sections, relative asset paths, and zero getUserMedia calls', async () => {
    const getUserMediaSpy = vi.fn();
    Object.defineProperty(navigator, 'mediaDevices', {
      configurable: true,
      value: { getUserMedia: getUserMediaSpy },
    });

    const { container } = render(<App />);

    await waitFor(() => {
      expect(globalThis.fetch).toHaveBeenCalledTimes(1);
    });

    expect(container.querySelector('#features')).toBeInTheDocument();
    expect(container.querySelector('#ai-tuning')).toBeInTheDocument();
    expect(container.querySelector('header a[href="#ai-tuning"]')).toBeInTheDocument();
    expect(container.querySelector('#top img')).toBeInTheDocument();
    expect(container.querySelector('#listen')).toBeInTheDocument();
    expect(container.querySelector('a[href$="SHA256SUMS.txt"]')).toBeInTheDocument();
    expect(container.querySelector('a[href*="guide/"]')).toBeInTheDocument();
    expect(container.querySelector('#download')).toBeInTheDocument();
    expect(container.querySelector('#faq')).toBeInTheDocument();
    expect(container.querySelector('header')).toBeInTheDocument();
    expect(container.querySelector('footer')).toBeInTheDocument();

    expect(getUserMediaSpy).not.toHaveBeenCalled();

    // Review Focus #1: verify every img/anchor/asset reference in rendered DOM avoids root-absolute / paths
    const images = Array.from(container.querySelectorAll('img'));
    expect(images.length).toBeGreaterThan(0);
    images.forEach((img) => {
      const src = img.getAttribute('src') ?? '';
      expect(src.startsWith('/')).toBe(false);
    });
  });

  it('upgrades <App /> download links progressively when latest release API returns binaries and cancels cleanly on unmount', async () => {
    const payload = {
      tag_name: 'v0.4.0',
      assets: [
        {
          name: 'VoxRack-macOS.dmg',
          browser_download_url:
            'https://github.com/zq940222/VoxRack/releases/download/v0.4.0/VoxRack-macOS.dmg',
        },
        {
          name: 'VoxRack-Windows-x64.zip',
          browser_download_url:
            'https://github.com/zq940222/VoxRack/releases/download/v0.4.0/VoxRack-Windows-x64.zip',
        },
      ],
    };

    vi.mocked(globalThis.fetch).mockResolvedValueOnce(
      new Response(JSON.stringify(payload), {
        status: 200,
        headers: { 'Content-Type': 'application/json' },
      })
    );

    render(<App />);

    const macCardCta = screen.getByTestId('download-card-macos-cta');
    const winCardCta = screen.getByTestId('download-card-windows-cta');

    await waitFor(() => {
      expect(macCardCta).toHaveAttribute(
        'href',
        'https://github.com/zq940222/VoxRack/releases/download/v0.4.0/VoxRack-macOS.dmg'
      );
      expect(winCardCta).toHaveAttribute(
        'href',
        'https://github.com/zq940222/VoxRack/releases/download/v0.4.0/VoxRack-Windows-x64.zip'
      );
    });

    // Also verify unmount before pending fetch resolves does not throw
    let resolveDeferred!: (value: Response) => void;
    vi.mocked(globalThis.fetch).mockImplementationOnce(
      () =>
        new Promise<Response>((resolve) => {
          resolveDeferred = resolve;
        })
    );
    const { unmount } = render(<App />);
    unmount();
    await act(async () => {
      resolveDeferred(new Response(JSON.stringify(payload), { status: 200 }));
    });
  });

  it('switches headings and copy from Chinese to English and back across the homepage', async () => {
    const { container } = render(<App />);

    await waitFor(() => {
      expect(globalThis.fetch).toHaveBeenCalledTimes(1);
    });

    expect(screen.getByRole('heading', { level: 1 })).toHaveTextContent(
      translations.zh.hero.titleHighlight
    );
    expect(container.querySelector('#features')).toHaveTextContent(translations.zh.features.title);
    expect(container.querySelector('#ai-tuning')).toHaveTextContent(translations.zh.aiTuning.title);
    expect(container.querySelector('#download')).toHaveTextContent(translations.zh.download.title);
    expect(container.querySelector('#faq')).toHaveTextContent(translations.zh.faq.title);

    fireEvent.click(screen.getByTestId('lang-btn-en'));

    expect(screen.getByRole('heading', { level: 1 })).toHaveTextContent(
      translations.en.hero.titleHighlight
    );
    expect(container.querySelector('#features')).toHaveTextContent(translations.en.features.title);
    expect(container.querySelector('#ai-tuning')).toHaveTextContent(translations.en.aiTuning.title);
    expect(container.querySelector('#download')).toHaveTextContent(translations.en.download.title);
    expect(container.querySelector('#faq')).toHaveTextContent(translations.en.faq.title);
    expect(screen.getByTestId('hero-cta-macos')).toHaveTextContent(
      translations.en.hero.downloadMac
    );

    fireEvent.click(screen.getByTestId('lang-btn-zh'));

    expect(screen.getByRole('heading', { level: 1 })).toHaveTextContent(
      translations.zh.hero.titleHighlight
    );
    expect(container.querySelector('#features')).toHaveTextContent(translations.zh.features.title);
    expect(container.querySelector('#download')).toHaveTextContent(translations.zh.download.title);
    expect(container.querySelector('#faq')).toHaveTextContent(translations.zh.faq.title);
  });

  it('switches the product preview without fetching audio or implying an offline version', async () => {
    const { container } = render(<App />);
    const hero = within(container.querySelector<HTMLElement>('#top')!);
    const choices = hero.getAllByRole('tab');
    expect(choices).toHaveLength(7);
    expect(choices[0]).toHaveAttribute('aria-selected', 'true');
    fireEvent.click(choices[2]);
    expect(choices[2]).toHaveAttribute('aria-selected', 'true');
    expect(hero.getByRole('img')).toHaveAttribute('src', './console.webp');
    fireEvent.keyDown(choices[2], { key: 'ArrowRight' });
    expect(choices[3]).toHaveFocus();
    expect(hero.getByRole('img')).toHaveAttribute('src', './stage.webp');
    await waitFor(() => expect(globalThis.fetch).toHaveBeenCalledTimes(1));
    expect(container).not.toHaveTextContent('v0.1.1');
  });

  it('keeps audio opt-in and allows comparing a preset before playback', () => {
    const { container } = render(<App />);
    const player = within(container.querySelector('#listen')! as HTMLElement);
    expect(player.getByRole('button', { name: '播放' })).toBeEnabled();
    fireEvent.click(player.getByRole('button', { name: /原声/ }));
    expect(player.getByRole('button', { name: /原声/ })).toHaveAttribute('aria-pressed', 'true');
    fireEvent.click(player.getByRole('button', { name: /调音后/ }));
    expect(player.getByRole('button', { name: /调音后/ })).toHaveAttribute('aria-pressed', 'true');
    expect(globalThis.fetch).toHaveBeenCalledTimes(1);
  });

  it('updates SVG monitor vocal path to muted while keeping stream vocal active in SignalFlowSection', () => {
    const { container } = render(
      <I18nProvider>
        <SignalFlowSection />
      </I18nProvider>
    );

    const svg = screen.getByTestId('signal-flow-svg');
    const monitorPath = svg.querySelector('[data-vocal-to-monitor]');
    const streamPath = svg.querySelector('[data-vocal-to-stream]');

    expect(monitorPath).not.toBeNull();
    expect(streamPath).not.toBeNull();
    expect(monitorPath).toHaveAttribute('data-vocal-to-monitor', 'active');
    expect(streamPath).toHaveAttribute('data-vocal-to-stream', 'active');

    const hardwareDirectBtn = screen.getByRole('button', {
      name: /硬件直接监听模式（关闭软件耳返）/,
    });
    fireEvent.click(hardwareDirectBtn);

    expect(monitorPath).toHaveAttribute('data-vocal-to-monitor', 'muted');
    expect(streamPath).toHaveAttribute('data-vocal-to-stream', 'active');

    const softwareMonitorBtn = screen.getByRole('button', {
      name: /软件耳返开启/,
    });
    fireEvent.click(softwareMonitorBtn);

    expect(monitorPath).toHaveAttribute('data-vocal-to-monitor', 'active');
    expect(streamPath).toHaveAttribute('data-vocal-to-stream', 'active');

    const svgPaths = Array.from(container.querySelectorAll('svg path'));
    expect(svgPaths.length).toBeGreaterThan(0);
    svgPaths.forEach((pathEl) => {
      const d = pathEl.getAttribute('d') ?? '';
      expect(d).not.toContain('NaN');
      expect(d).not.toContain('Infinity');
    });
  });

  it('switches StreamingGuide tabs between macOS (BlackHole 2ch) and Windows (VB-Cable) and copies safely when clipboard is missing or rejects', async () => {
    const writeTextMock = vi.fn().mockResolvedValue(undefined);
    Object.defineProperty(navigator, 'clipboard', {
      configurable: true,
      value: { writeText: writeTextMock },
    });

    const { rerender } = render(
      <I18nProvider>
        <StreamingGuide visitorOs="macos" />
      </I18nProvider>
    );

    const macTab = screen.getByRole('tab', { name: /macOS \(BlackHole 2ch\)/i });
    const winTab = screen.getByRole('tab', { name: /Windows \(VB-Cable\)/i });

    expect(macTab).toHaveAttribute('aria-selected', 'true');
    expect(screen.getByText('brew install blackhole-2ch')).toBeInTheDocument();

    const copyBtn = screen.getByTestId('streaming-copy-btn');
    await act(async () => {
      fireEvent.click(copyBtn);
    });
    expect(writeTextMock).toHaveBeenCalledWith('brew install blackhole-2ch');

    fireEvent.click(winTab);
    expect(winTab).toHaveAttribute('aria-selected', 'true');
    expect(
      screen.getByText('VBCABLE_Setup_x64.exe (Run as Administrator)')
    ).toBeInTheDocument();

    // Review Focus #5: navigator.clipboard is undefined
    Object.defineProperty(navigator, 'clipboard', {
      configurable: true,
      value: undefined,
    });
    await act(async () => {
      fireEvent.click(screen.getByTestId('streaming-copy-btn'));
    });

    // Review Focus #5: navigator.clipboard.writeText rejects
    const rejectingWriteText = vi.fn().mockRejectedValue(new Error('Clipboard permission denied'));
    Object.defineProperty(navigator, 'clipboard', {
      configurable: true,
      value: { writeText: rejectingWriteText },
    });
    await act(async () => {
      fireEvent.click(screen.getByTestId('streaming-copy-btn'));
    });
    expect(rejectingWriteText).toHaveBeenCalledWith('VBCABLE_Setup_x64.exe (Run as Administrator)');

    // Also verify Windows visitor defaults to Windows tab on initial mount
    rerender(
      <I18nProvider>
        <StreamingGuide key="win-visitor" visitorOs="windows" />
      </I18nProvider>
    );
    expect(screen.getByRole('tab', { name: /Windows \(VB-Cable\)/i })).toHaveAttribute(
      'aria-selected',
      'true'
    );
  });

  it('renders BentoFeatures, DownloadSection per-platform release gating, FaqSection accordion, and Footer cleanly', async () => {
    const partialDownloads = makeDirectDownloads({
      windowsUrl: getDefaultDownloads().releasesPageUrl,
    });
    const defaultDownloads = getDefaultDownloads();

    render(
      <I18nProvider>
        <BentoFeatures />
        <DownloadSection visitorOs="macos" downloads={partialDownloads} />
        <FaqSection />
        <Footer downloads={defaultDownloads} />
      </I18nProvider>
    );

    // 6 Bento cards
    translations.zh.features.cards.forEach((card) => {
      expect(screen.getByText(card.title)).toBeInTheDocument();
    });

    // DownloadSection checks per-platform URLs against releasesPageUrl (Task 2 reviewer advice)
    const macCta = screen.getByTestId('download-card-macos-cta');
    const winCta = screen.getByTestId('download-card-windows-cta');
    expect(macCta).toHaveAttribute('href', partialDownloads.macosUrl);
    expect(macCta).toHaveTextContent(translations.zh.download.macos.ctaDirect);
    expect(winCta).toHaveAttribute('href', partialDownloads.releasesPageUrl);
    expect(winCta).toHaveTextContent(translations.zh.download.windows.ctaFallback);

    render(<I18nProvider><BuildGuide visitorOs="macos" /></I18nProvider>);
    // CMake source tabs & safe clipboard copy
    const winSourceTab = screen.getByRole('tab', { name: translations.zh.download.source.windowsTab });
    fireEvent.click(winSourceTab);
    expect(screen.getByText(/VoxRackTests\.exe/)).toBeInTheDocument();

    Object.defineProperty(navigator, 'clipboard', {
      configurable: true,
      value: undefined,
    });
    await act(async () => {
      fireEvent.click(screen.getByTestId('source-copy-btn'));
    });

    // FAQ accordion expand/collapse
    const faqSection = document.querySelector('#faq')!;
    const secondQuestion = within(faqSection as HTMLElement).getByRole('button', {
      name: new RegExp(translations.zh.faq.items[1].question.slice(0, 12)),
    });
    expect(secondQuestion).toHaveAttribute('aria-expanded', 'false');
    fireEvent.click(secondQuestion);
    expect(secondQuestion).toHaveAttribute('aria-expanded', 'true');
    expect(screen.getByText(translations.zh.faq.items[1].answer)).toBeInTheDocument();
  });

  it('renders #ai-tuning BYOA AI Vocal Tuning showcase, switches Antigravity / Codex, 豆包, and MCP tabs, translates zh/en, and copies voxrack-cli skill install cleanly', async () => {
    const writeTextMock = vi.fn().mockResolvedValue(undefined);
    Object.defineProperty(navigator, 'clipboard', {
      configurable: true,
      value: { writeText: writeTextMock },
    });

    const { container } = render(<I18nProvider><Navbar downloads={getDefaultDownloads()} /><AiAgentSection /></I18nProvider>);


    const aiSection = container.querySelector('#ai-tuning') as HTMLElement | null;
    expect(aiSection).not.toBeNull();
    const scoped = within(aiSection!);

    expect(aiSection!).toHaveTextContent(translations.zh.aiTuning.title);

    const agentTab = scoped.getByRole('tab', { name: /Antigravity \/ Codex/i });
    const doubaoTab = scoped.getByRole('tab', { name: /豆包/i });
    const mcpTab = scoped.getByRole('tab', { name: /MCP/i });

    expect(doubaoTab).toHaveAttribute('aria-selected', 'true');
    fireEvent.click(agentTab);
    expect(agentTab).toHaveAttribute('aria-selected', 'true');
    expect(aiSection!).toHaveTextContent('voxrack-cli skill install');
    expect(aiSection!).toHaveTextContent('voxrack-cli analyze --seconds 5');

    const skillCopyBtn = scoped.getByTestId('ai-skill-copy-btn');
    await act(async () => {
      fireEvent.click(skillCopyBtn);
    });
    expect(writeTextMock).toHaveBeenCalledWith('voxrack-cli skill install');

    // Desktop workflow
    fireEvent.click(doubaoTab);
    expect(doubaoTab).toHaveAttribute('aria-selected', 'true');
    expect(aiSection!).toHaveTextContent('✨ AI 调音');
    expect(aiSection!).toHaveTextContent('5 秒试音');
    expect(aiSection!).toHaveTextContent('A/B');

    // MCP clients
    fireEvent.click(mcpTab);
    expect(mcpTab).toHaveAttribute('aria-selected', 'true');
    expect(aiSection!).toHaveTextContent('"mcpServers"');
    expect(aiSection!).toHaveTextContent('voxrack_analyze_voice');
    expect(aiSection!).toHaveTextContent('voxrack_apply_patch');

    const mcpCopyBtn = scoped.getByTestId('ai-mcp-copy-btn');
    await act(async () => {
      fireEvent.click(mcpCopyBtn);
    });
    expect(writeTextMock).toHaveBeenLastCalledWith(
      expect.stringContaining('"command": "voxrack-cli"')
    );

    // Switch language to English and verify tab labels & content translate cleanly
    fireEvent.click(screen.getByTestId('lang-btn-en'));
    expect(aiSection!).toHaveTextContent(translations.en.aiTuning.title);
    expect(
      scoped.getByRole('tab', { name: /Doubao \/ Any Chat AI/i })
    ).toBeInTheDocument();

    fireEvent.click(scoped.getByRole('tab', { name: /Antigravity \/ Codex/i }));
    expect(aiSection!).toHaveTextContent('voxrack-cli skill install');

    // Clipboard fallback safety when navigator.clipboard is undefined or rejects
    Object.defineProperty(navigator, 'clipboard', {
      configurable: true,
      value: undefined,
    });
    await act(async () => {
      fireEvent.click(scoped.getByTestId('ai-skill-copy-btn'));
      fireEvent.click(scoped.getByTestId('ai-workflow-copy-btn'));
    });

    const rejectingWrite = vi.fn().mockRejectedValue(new Error('Denied'));
    Object.defineProperty(navigator, 'clipboard', {
      configurable: true,
      value: { writeText: rejectingWrite },
    });
    fireEvent.click(scoped.getByRole('tab', { name: /Doubao \/ Any Chat AI/i }));
    await act(async () => {
      fireEvent.click(scoped.getByTestId('ai-patch-copy-btn'));
    });
    expect(rejectingWrite).toHaveBeenCalledTimes(1);
  });
});
