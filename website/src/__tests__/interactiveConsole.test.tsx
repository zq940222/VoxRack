import { fireEvent, render, screen } from '@testing-library/react';
import { afterAll, beforeAll, beforeEach, describe, expect, it, vi } from 'vitest';
import { HeroSection } from '../components/HeroSection';
import { InteractiveConsole } from '../components/InteractiveConsole';
import { Navbar } from '../components/Navbar';
import { I18nProvider } from '../i18n/I18nContext';
import { getDefaultDownloads, type ReleaseDownloads } from '../utils/platform';

function makeDirectDownloads(): ReleaseDownloads {
  return {
    version: 'v0.2.0',
    repoUrl: 'https://github.com/zq940222/VoxRack',
    macosUrl: 'https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg',
    windowsUrl:
      'https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-Windows-x64.zip',
    releasesPageUrl: 'https://github.com/zq940222/VoxRack/releases',
    actionsPageUrl: 'https://github.com/zq940222/VoxRack/actions/workflows/build.yml',
    isDirectAsset: true,
  };
}

describe('InteractiveConsole, Navbar & HeroSection', () => {
  const originalPointerEvent = window.PointerEvent;

  beforeAll(() => {
    if (typeof window.PointerEvent === 'undefined') {
      class JsdomPointerEvent extends MouseEvent {
        readonly pointerId: number;
        readonly pointerType: string;

        constructor(type: string, params: PointerEventInit = {}) {
          super(type, params);
          this.pointerId = params.pointerId ?? 1;
          this.pointerType = params.pointerType ?? 'mouse';
        }
      }
      window.PointerEvent = JsdomPointerEvent as unknown as typeof PointerEvent;
      globalThis.PointerEvent = window.PointerEvent;
    }
  });

  afterAll(() => {
    window.PointerEvent = originalPointerEvent;
    globalThis.PointerEvent = originalPointerEvent;
  });

  beforeEach(() => {
    window.localStorage.removeItem('voxrack-lang');
    vi.restoreAllMocks();
  });

  it('renders 4 factory scene presets, ear-return toggle, and 4 draggable EQ band handles', () => {
    render(
      <I18nProvider>
        <InteractiveConsole />
      </I18nProvider>
    );

    expect(screen.getByRole('button', { name: /直播聊天/ })).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /流行唱歌/ })).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /清唱录制/ })).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /纯干声/ })).toBeInTheDocument();

    expect(screen.getByTestId('ear-return-toggle')).toHaveTextContent(/耳返/);
    expect(screen.getByTestId('eq-node-lowShelf')).toBeInTheDocument();
    expect(screen.getByTestId('eq-node-mid1')).toBeInTheDocument();
    expect(screen.getByTestId('eq-node-mid2')).toBeInTheDocument();
    expect(screen.getByTestId('eq-node-highShelf')).toBeInTheDocument();
  });

  it('disables EQ/Gate/Comp and flattens EQ readout on 纯干声, and activates Reverb & Delay on 流行唱歌', () => {
    render(
      <I18nProvider>
        <InteractiveConsole />
      </I18nProvider>
    );

    fireEvent.click(screen.getByRole('button', { name: /纯干声/ }));

    expect(screen.getByTestId('dsp-module-gate')).toHaveAttribute('aria-pressed', 'false');
    expect(screen.getByTestId('dsp-module-eq')).toHaveAttribute('aria-pressed', 'false');
    expect(screen.getByTestId('dsp-module-comp')).toHaveAttribute('aria-pressed', 'false');
    expect(screen.getByTestId('dsp-module-deEsser')).toHaveAttribute('aria-pressed', 'false');

    expect(screen.getByTestId('eq-readout-lowShelf')).toHaveTextContent('+0.0 dB');
    expect(screen.getByTestId('eq-readout-mid1')).toHaveTextContent('+0.0 dB');
    expect(screen.getByTestId('eq-readout-mid2')).toHaveTextContent('+0.0 dB');
    expect(screen.getByTestId('eq-readout-highShelf')).toHaveTextContent('+0.0 dB');

    fireEvent.click(screen.getByRole('button', { name: /流行唱歌/ }));

    expect(screen.getByTestId('dsp-module-eq')).toHaveAttribute('aria-pressed', 'true');
    expect(screen.getByTestId('dsp-module-gate')).toHaveAttribute('aria-pressed', 'true');
    expect(screen.getByTestId('dsp-module-comp')).toHaveAttribute('aria-pressed', 'true');
    expect(screen.getByTestId('dsp-module-reverb')).toHaveAttribute('aria-pressed', 'true');
    expect(screen.getByTestId('dsp-module-delay')).toHaveAttribute('aria-pressed', 'true');
  });

  it('toggles ear-return from active to muted while keeping the stream bus active', () => {
    render(
      <I18nProvider>
        <InteractiveConsole />
      </I18nProvider>
    );

    const earToggle = screen.getByTestId('ear-return-toggle');
    const monitorBus = screen.getByTestId('monitor-bus-meter');
    const streamBus = screen.getByTestId('stream-bus-meter');

    expect(earToggle).toHaveAttribute('data-monitor-vocal', 'active');
    expect(monitorBus).toHaveAttribute('data-monitor-vocal', 'active');
    expect(streamBus).toHaveAttribute('data-stream-vocal', 'active');

    fireEvent.click(earToggle);

    expect(earToggle).toHaveAttribute('data-monitor-vocal', 'muted');
    expect(monitorBus).toHaveAttribute('data-monitor-vocal', 'muted');
    expect(streamBus).toHaveAttribute('data-stream-vocal', 'active');
  });

  it('drags eq-node-mid2 safely when getBoundingClientRect returns 0x0 and clamps frequency/gain without NaN paths', () => {
    const { container } = render(
      <I18nProvider>
        <InteractiveConsole />
      </I18nProvider>
    );

    const svg = screen.getByTestId('eq-analyzer-svg');
    vi.spyOn(svg, 'getBoundingClientRect').mockReturnValue({
      x: 0,
      y: 0,
      left: 0,
      top: 0,
      right: 0,
      bottom: 0,
      width: 0,
      height: 0,
      toJSON: () => ({}),
    } as DOMRect);

    const mid2Node = screen.getByTestId('eq-node-mid2');
    const mid2Readout = screen.getByTestId('eq-readout-mid2');

    // Drag to an upper-right point inside fallback 680x200 coordinate space
    fireEvent.pointerDown(mid2Node, { pointerId: 1, clientX: 430, clientY: 90 });
    fireEvent.pointerMove(mid2Node, { pointerId: 1, clientX: 520, clientY: 54 });

    const textMidDrag = mid2Readout.textContent ?? '';
    const freqMatch = textMidDrag.match(/(\d+)\s*Hz/);
    const gainMatch = textMidDrag.match(/([+-]?\d+(?:\.\d+)?)\s*dB/);

    expect(freqMatch).not.toBeNull();
    expect(gainMatch).not.toBeNull();

    const draggedFreq = Number(freqMatch?.[1]);
    const draggedGain = Number(gainMatch?.[1]);
    expect(draggedFreq).toBeGreaterThan(3000);
    expect(draggedFreq).toBeLessThanOrEqual(8000);
    expect(draggedGain).toBeGreaterThan(0);
    expect(draggedGain).toBeLessThanOrEqual(15);

    // Drag far outside SVG bounds to verify strict clamping & zero NaN path coordinates
    fireEvent.pointerMove(mid2Node, { pointerId: 1, clientX: 9999, clientY: -999 });
    expect(mid2Readout).toHaveTextContent('8000 Hz');
    expect(mid2Readout).toHaveTextContent('+15.0 dB');

    fireEvent.pointerMove(mid2Node, { pointerId: 1, clientX: -500, clientY: 9999 });
    expect(mid2Readout).toHaveTextContent('1000 Hz');
    expect(mid2Readout).toHaveTextContent('-15.0 dB');

    // Also verify degenerate rect (NaN) and missing-coordinate events cannot inject NaN into SVG path
    vi.spyOn(svg, 'getBoundingClientRect').mockReturnValue({
      x: Number.NaN,
      y: Number.NaN,
      left: Number.NaN,
      top: Number.NaN,
      right: Number.NaN,
      bottom: Number.NaN,
      width: 0,
      height: 0,
      toJSON: () => ({}),
    } as DOMRect);
    fireEvent(mid2Node, new Event('pointermove', { bubbles: true }));
    fireEvent.pointerUp(mid2Node, { pointerId: 1, clientX: -500, clientY: 9999 });

    const paths = container.querySelectorAll('svg path');
    expect(paths.length).toBeGreaterThan(0);
    paths.forEach((path) => {
      const d = path.getAttribute('d') ?? '';
      expect(d.length).toBeGreaterThan(0);
      expect(d).not.toContain('NaN');
      expect(d).not.toContain('Infinity');
    });
  });

  it('highlights macOS .dmg CTA as primary for macOS visitors and Windows .zip CTA as primary for Windows visitors', () => {
    const downloads = makeDirectDownloads();

    const { rerender } = render(
      <I18nProvider>
        <HeroSection visitorOs="macos" downloads={downloads} />
      </I18nProvider>
    );

    const macPrimaryCta = screen.getByTestId('hero-cta-macos');
    const winSecondaryCta = screen.getByTestId('hero-cta-windows');
    expect(macPrimaryCta).toHaveAttribute('data-primary', 'true');
    expect(macPrimaryCta).toHaveAttribute('href', downloads.macosUrl);
    expect(macPrimaryCta).toHaveTextContent(/\.dmg/i);
    expect(winSecondaryCta).toHaveAttribute('data-primary', 'false');
    expect(winSecondaryCta).toHaveAttribute('href', downloads.windowsUrl);

    rerender(
      <I18nProvider>
        <HeroSection visitorOs="windows" downloads={downloads} />
      </I18nProvider>
    );

    const macSecondaryCta = screen.getByTestId('hero-cta-macos');
    const winPrimaryCta = screen.getByTestId('hero-cta-windows');
    expect(winPrimaryCta).toHaveAttribute('data-primary', 'true');
    expect(winPrimaryCta).toHaveAttribute('href', downloads.windowsUrl);
    expect(winPrimaryCta).toHaveTextContent(/\.zip/i);
    expect(macSecondaryCta).toHaveAttribute('data-primary', 'false');
  });

  it('renders Navbar links and switches copy between ZH and EN via the segmented language toggle', () => {
    const downloads = getDefaultDownloads();
    render(
      <I18nProvider>
        <Navbar downloads={downloads} />
        <HeroSection visitorOs="other" downloads={downloads} />
      </I18nProvider>
    );

    expect(screen.getByRole('link', { name: '核心特性' })).toHaveAttribute('href', '#features');
    expect(screen.getByRole('link', { name: '信号拓扑' })).toHaveAttribute('href', '#signal-flow');
    expect(screen.getByRole('link', { name: '推流指南' })).toHaveAttribute(
      'href',
      '#streaming-guide'
    );
    expect(screen.getByRole('link', { name: '下载与构建' })).toHaveAttribute('href', '#download');
    expect(screen.getByRole('link', { name: '常见问题' })).toHaveAttribute('href', '#faq');

    fireEvent.click(screen.getByTestId('lang-btn-en'));

    expect(screen.getByRole('link', { name: 'Features' })).toHaveAttribute('href', '#features');
    expect(screen.getByRole('button', { name: /Live Talk/i })).toBeInTheDocument();

    fireEvent.click(screen.getByTestId('lang-btn-zh'));
    expect(screen.getByRole('button', { name: /直播聊天/i })).toBeInTheDocument();
  });

  it('supports keyboard EQ node adjustment, BGM ducking toggle, and factory preset reset', () => {
    render(
      <I18nProvider>
        <InteractiveConsole />
      </I18nProvider>
    );

    const duckingTile = screen.getByTestId('dsp-module-ducking');
    expect(duckingTile).toHaveAttribute('aria-pressed', 'true');
    fireEvent.click(duckingTile);
    expect(duckingTile).toHaveAttribute('aria-pressed', 'false');

    const mid1Node = screen.getByTestId('eq-node-mid1');
    const mid1Readout = screen.getByTestId('eq-readout-mid1');
    const lowShelfNode = screen.getByTestId('eq-node-lowShelf');
    const lowShelfReadout = screen.getByTestId('eq-readout-lowShelf');
    expect(lowShelfReadout.className).not.toContain('border-sky-400/40');
    fireEvent.focus(lowShelfNode);
    expect(lowShelfReadout.className).toContain('border-sky-400/40');
    expect(mid1Readout).toHaveTextContent('500 Hz');
    expect(mid1Readout).toHaveTextContent('-1.0 dB');

    fireEvent.keyDown(mid1Node, { key: 'ArrowUp' });
    fireEvent.keyDown(mid1Node, { key: 'ArrowRight' });
    expect(mid1Readout).toHaveTextContent('530 Hz');
    expect(mid1Readout).toHaveTextContent('-0.5 dB');

    fireEvent.click(screen.getByRole('button', { name: /复位当前预设/ }));
    expect(duckingTile).toHaveAttribute('aria-pressed', 'true');
    expect(mid1Readout).toHaveTextContent('500 Hz');
    expect(mid1Readout).toHaveTextContent('-1.0 dB');
  });
});
