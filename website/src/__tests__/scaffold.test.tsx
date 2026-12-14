import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { render, screen } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import App from '../App';

const websiteRoot = resolve(import.meta.dirname, '../..');

describe('VoxRack website scaffold', () => {
  it('renders App with VoxRack branding and a heading', () => {
    render(<App />);
    expect(screen.getAllByRole('heading').length).toBeGreaterThan(0);
    expect(screen.getAllByText(/VoxRack/i).length).toBeGreaterThan(0);
  });

  it('keeps website/index.html strictly free of root-absolute asset href/src attributes', () => {
    const indexHtml = readFileSync(resolve(websiteRoot, 'index.html'), 'utf-8');

    expect(indexHtml).toContain(
      'VoxRack — 跨平台实时人声机架调音台 | Real-Time Vocal Rack & Live Mixer'
    );
    expect(indexHtml).toContain('./icon.png');
    expect(indexHtml).toContain(
      '<meta property="og:image" content="https://zq940222.github.io/VoxRack/logo-highres.png" />'
    );
    expect(indexHtml).not.toMatch(/\b(?:href|src)=["']\//i);
  });

  it('defines studio hardware CSS variables in src/index.css', () => {
    const indexCss = readFileSync(resolve(websiteRoot, 'src/index.css'), 'utf-8');

    expect(indexCss).toContain('@import "tailwindcss";');
    expect(indexCss).toContain('--bg-canvas: #090b10');
    expect(indexCss).toContain('--bg-surface: #121620');
    expect(indexCss).toContain('--bg-elevated: #181d2a');
    expect(indexCss).toContain('--accent-cyan: #38bdf8');
    expect(indexCss).toContain('--accent-emerald: #10b981');
    expect(indexCss).toContain('--accent-violet: #a78bfa');
    expect(indexCss).toContain('--accent-amber: #f59e0b');
    expect(indexCss).toContain('--accent-crimson: #f43f5e');
  });
});
