# VoxRack Official Website Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build the official `VoxRack` product website inside `website/` using Vite + React + TypeScript + Tailwind CSS, featuring an interactive browser console & RBJ Biquad 4-band EQ preview, bilingual ZH/EN toggle, progressive GitHub Release downloads, and automated GitHub Pages + Universal Release CI workflows.

**Architecture:** An isolated frontend workspace in `website/` builds a zero-backend static SPA (`base: './'` so assets resolve cleanly on `/VoxRack/` GitHub Pages subpaths, custom root domains, and local previews). Pure TypeScript modules compute exact 64-bit RBJ Biquad EQ frequency responses and resolve GitHub Release download URLs with a 3-second timeout fallback; `.github/workflows/deploy-website.yml` deploys `website/dist` to GitHub Pages, while `.github/workflows/build.yml` produces Universal macOS `.dmg` + Windows `.zip` and publishes them to GitHub Releases on `v*` tags.

**Tech Stack:** Vite 6, React 19, TypeScript 5, Tailwind CSS v4 (`@tailwindcss/vite`), Lucide React, Vitest + React Testing Library (`jsdom`), GitHub Actions (`actions/deploy-pages@v4`, `softprops/action-gh-release@v2`).

**Spec:** [docs/superpowers/specs/2026-12-14-voxrack-website-design.md](../specs/2026-12-14-voxrack-website-design.md)

## Global Constraints

- Directory isolation: all frontend dependencies and build scripts stay strictly inside `website/`; root C++ CMake build and `VoxRackTests` must remain untouched and passing.
- Relative asset paths: Vite `base` MUST be `'./'`, and all public asset references (`./icon.png`, `./logo-highres.png`) must be relative—never root-absolute `/icon.png` or `/assets/...`.
- No microphone permission prompt: interactive console & EQ preview uses deterministic mathematical simulation only (never call `navigator.mediaDevices.getUserMedia`).
- Visual palette: obsidian studio theme (`#090B10` canvas, `#121620` / `#181D2A` anodized surfaces, `#38BDF8` MIC cyan, `#10B981` BGM emerald, `#A78BFA` FX violet, `#F59E0B` Master amber, `#F43F5E` record crimson); monospace typography for Hz/dB/timers/CLI snippets.
- Bilingual support: Simplified Chinese (`zh`) default with instant `zh` ↔ `en` toggle in Navbar; safe against `localStorage` throwing in restricted browsers.
- Progressive download links: static initial `href` points to `https://github.com/zq940222/VoxRack/releases` (never 404s pre-tag or offline), upgrading asynchronously via `https://api.github.com/repos/zq940222/VoxRack/releases/latest` (3s timeout) when `.dmg` / `.zip` assets exist.

## Review Focus

1. **GitHub Pages `/VoxRack/` subpath broken images/favicons** — any leading-slash `/icon.png` in `index.html` or JSX breaks under `https://<user>.github.io/VoxRack/`; built `dist/index.html` must contain zero root-absolute asset paths. (Pinned in Task 1 & Task 4)
2. **Pre-tag / blocked-API / 404 GitHub Release lookup** — when no `v*` release exists yet (HTTP 404) or `api.github.com` times out / rate-limits (HTTP 403), download buttons must stay clickable pointing to `https://github.com/zq940222/VoxRack/releases` without unhandled promise rejections. (Pinned in Task 2)
3. **Restricted `localStorage` or non-standard `navigator.userAgent`** — Safari Private Mode / sandboxed iframes throwing on `localStorage.getItem`/`setItem` or empty `userAgent` must not crash React mount. (Pinned in Task 2)
4. **EQ node dragging out of band bounds or zero-width SVG container** — dragging a node to negative/huge coordinates or before layout measurement (`width === 0`) must clamp frequencies to each band's exact `[minHz, maxHz]` and gains to `[-15, +15]` dB with zero `NaN` SVG path coordinates. (Pinned in Task 2 & Task 3)
5. **Clipboard API unavailability in non-HTTPS / older browsers** — clicking copy buttons on CLI commands (`brew install blackhole-2ch` / `cmake`) when `navigator.clipboard` is undefined or rejects must handle errors gracefully without crashing. (Pinned in Task 4)

---

## File Structure

```text
VoxRack/
├── .gitignore                                  # Modify: add website/node_modules/, website/dist/
├── README.md                                   # Modify: add official website link
├── .github/workflows/
│   ├── build.yml                               # Modify: v* tag trigger, Universal macOS archs, GitHub Release upload
│   └── deploy-website.yml                      # Create: test, build & deploy website/dist to GitHub Pages
└── website/
    ├── package.json
    ├── tsconfig.json
    ├── vite.config.ts
    ├── index.html
    ├── public/
    │   ├── icon.png
    │   └── logo-highres.png
    └── src/
        ├── main.tsx
        ├── App.tsx
        ├── index.css
        ├── testSetup.ts
        ├── i18n/
        │   ├── translations.ts
        │   └── I18nContext.tsx
        ├── utils/
        │   ├── eqMath.ts
        │   └── platform.ts
        ├── components/
        │   ├── Navbar.tsx
        │   ├── HeroSection.tsx
        │   ├── InteractiveConsole.tsx
        │   ├── BentoFeatures.tsx
        │   ├── SignalFlowSection.tsx
        │   ├── StreamingGuide.tsx
        │   ├── DownloadSection.tsx
        │   ├── FaqSection.tsx
        │   └── Footer.tsx
        └── __tests__/
            ├── scaffold.test.tsx
            ├── coreUtils.test.tsx
            ├── interactiveConsole.test.tsx
            └── landingSections.test.tsx
```

---

### Task 1: Vite + React + Tailwind v4 Scaffold, Vitest Runner & Studio Tokens

**Files:**
- Modify: `.gitignore`
- Create: `website/package.json`
- Create: `website/tsconfig.json`
- Create: `website/vite.config.ts`
- Create: `website/index.html`
- Create: `website/public/icon.png` (copied from `resources/icons/VoxRack_128.png`)
- Create: `website/public/logo-highres.png` (copied from `resources/icons/VoxRack_1024.png`)
- Create: `website/src/index.css`
- Create: `website/src/testSetup.ts`
- Create: `website/src/main.tsx`
- Create: `website/src/App.tsx`
- Create: `website/src/__tests__/scaffold.test.tsx`

**Interfaces:**
- Produces:
  - NPM scripts in `website/package.json`: `"dev"`, `"build"` (`tsc -b && vite build`), `"test"` (`vitest run`), `"preview"`.
  - Studio CSS variables & utility classes in `website/src/index.css` (`--bg-canvas: #090b10`, `--bg-surface: #121620`, `--bg-elevated: #181d2a`, `--accent-cyan: #38bdf8`, `--accent-emerald: #10b981`, `--accent-violet: #a78bfa`, `--accent-amber: #f59e0b`, `--accent-crimson: #f43f5e`).

- [ ] **Step 1: Update `.gitignore` and copy brand icons into `website/public/`**

Append `node_modules/` and `website/dist/` to root `.gitignore`; copy `resources/icons/VoxRack_128.png` to `website/public/icon.png` and `resources/icons/VoxRack_1024.png` to `website/public/logo-highres.png`.

- [ ] **Step 2: Create `website/package.json`, `website/tsconfig.json`, `website/vite.config.ts`, and `website/index.html`**

- `vite.config.ts` sets `base: './'`, `@vitejs/plugin-react`, `@tailwindcss/vite`, and `test: { environment: 'jsdom', setupFiles: './src/testSetup.ts', globals: true }`.
- `index.html` uses relative `./icon.png` for `<link rel="icon">` and sets bilingual-friendly title `"VoxRack — 跨平台实时人声机架调音台 | Real-Time Vocal Rack & Live Mixer"`.

- [ ] **Step 3: Create `src/index.css`, `src/testSetup.ts`, `src/main.tsx`, minimal `src/App.tsx`, and `src/__tests__/scaffold.test.tsx`**

`scaffold.test.tsx` renders `<App />`, asserts `"VoxRack"` heading renders, and reads `website/index.html` to assert zero root-absolute `href="/` or `src="/` asset attributes exist (Review Focus #1).

- [ ] **Step 4: Install dependencies, run tests, and verify production build relative paths**

Run:
```bash
cd website && npm install && npm test && npm run build
grep -E '(src|href)="/' dist/index.html && exit 1 || echo "Relative paths clean"
```
Expected: Vitest passes (`0 failures`), `vite build` succeeds, and `"Relative paths clean"` prints.

- [ ] **Step 5: Commit**

```bash
git add .gitignore website/
git commit -m "chore(website): scaffold Vite + React + Tailwind v4 workspace and tests"
```

---

### Task 2: RBJ Biquad EQ Math, Progressive Release Resolver & Bilingual i18n

**Files:**
- Create: `website/src/utils/eqMath.ts`
- Create: `website/src/utils/platform.ts`
- Create: `website/src/i18n/translations.ts`
- Create: `website/src/i18n/I18nContext.tsx`
- Create: `website/src/__tests__/coreUtils.test.tsx`

**Interfaces:**
- Produces:
  - `export interface EqBand { id: 'lowShelf' | 'mid1' | 'mid2' | 'highShelf'; label: 'L' | '1' | '2' | 'H'; freqHz: number; gainDb: number; q: number; minHz: number; maxHz: number; color: string; }`
  - `export interface ConsoleScenePreset { id: 'talk' | 'pop' | 'clean' | 'dry'; hpfHz: number; eqEnabled: boolean; gateEnabled: boolean; compEnabled: boolean; deEsserEnabled: boolean; reverbEnabled: boolean; delayEnabled: boolean; duckingEnabled: boolean; micFaderDb: number; bgmFaderDb: number; fxFaderDb: number; bands: [EqBand, EqBand, EqBand, EqBand]; }`
  - `export const EQ_BAND_LIMITS`: `[{ minHz: 40, maxHz: 400 }, { minHz: 200, maxHz: 2500 }, { minHz: 1000, maxHz: 8000 }, { minHz: 4000, maxHz: 18000 }]`
  - `export const CONSOLE_PRESETS: Record<ConsoleScenePreset['id'], ConsoleScenePreset>`
  - `export function computeEqResponseDb(freqHz: number, hpfHz: number, bands: readonly EqBand[], sampleRate?: number): number`
  - `export function clampBandUpdate(band: EqBand, freqHz: number, gainDb: number): EqBand`
  - `export type VisitorOs = 'macos' | 'windows' | 'other'`
  - `export interface ReleaseDownloads { version: string; macosUrl: string; windowsUrl: string; releasesPageUrl: string; actionsPageUrl: string; isDirectAsset: boolean; }`
  - `export function detectVisitorOs(userAgent?: string, platform?: string): VisitorOs`
  - `export function getDefaultDownloads(): ReleaseDownloads`
  - `export function fetchLatestReleaseDownloads(fetchImpl?: typeof fetch, timeoutMs?: number): Promise<ReleaseDownloads>`
  - `export type Lang = 'zh' | 'en'`
  - `export function I18nProvider({ children }: { children: React.ReactNode }): JSX.Element`
  - `export function useI18n(): { lang: Lang; setLang: (l: Lang) => void; toggleLang: () => void; t: typeof translations.zh }`

- [ ] **Step 1: Write failing unit tests in `website/src/__tests__/coreUtils.test.tsx`**

Assert:
1. `computeEqResponseDb`: flat bands (`gainDb = 0`, `hpfHz = 20`) return `0 dB` (`±0.15 dB`) at `1000 Hz`; HPF at `150 Hz` attenuates `40 Hz` by `<= -12 dB`; `+9 dB` peak filter at `2500 Hz` produces `+9 dB` (`±0.25 dB`) at `2500 Hz` and zero `NaN`/`Infinity` across `20..20000 Hz` (Review Focus #4).
2. `clampBandUpdate`: clamps out-of-range frequency `99999 Hz` on band 0 to `400 Hz` and gain `-40 dB` to `-15 dB` (Review Focus #4).
3. `detectVisitorOs`: identifies Mac (`Macintosh`), Windows (`Win64`), iPhone/iPad (`'other'`), and empty string (`'other'`).
4. `fetchLatestReleaseDownloads`: extracts `.dmg` and `.zip` `browser_download_url` + `tag_name` from mocked GitHub API JSON; returns `getDefaultDownloads()` (`isDirectAsset: false`, `https://github.com/zq940222/VoxRack/releases`) cleanly on HTTP 404, HTTP 403, network rejection, or timeout without throwing (Review Focus #2).
5. `I18nProvider`: defaults to `'zh'`, toggles to `'en'` and back, and survives a mocked `localStorage` that throws `SecurityError` (Review Focus #3).

- [ ] **Step 2: Run Vitest to verify RED failure**

Run: `cd website && npm test`
Expected: FAIL (modules not found).

- [ ] **Step 3: Implement `eqMath.ts`, `platform.ts`, `translations.ts`, and `I18nContext.tsx`**

Implement standard RBJ Audio EQ Cookbook complex transfer function $|H(e^{j\omega})|$ in `eqMath.ts`, `AbortController` timeout + safe fallback in `platform.ts`, and complete studio-grade ZH + EN copy in `translations.ts`.

- [ ] **Step 4: Run Vitest to verify GREEN pass**

Run: `cd website && npm test`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add website/src/utils/ website/src/i18n/ website/src/__tests__/coreUtils.test.tsx
git commit -m "feat(website): add RBJ biquad EQ math, release resolver, and ZH/EN i18n"
```

---

### Task 3: Navbar, Hero & Interactive Studio Console + Draggable OLED EQ

**Files:**
- Create: `website/src/components/Navbar.tsx`
- Create: `website/src/components/HeroSection.tsx`
- Create: `website/src/components/InteractiveConsole.tsx`
- Create: `website/src/__tests__/interactiveConsole.test.tsx`

**Interfaces:**
- Consumes: `useI18n()`, `CONSOLE_PRESETS`, `computeEqResponseDb`, `clampBandUpdate`, `VisitorOs`, `ReleaseDownloads`.
- Produces:
  - `export function Navbar({ downloads }: { downloads: ReleaseDownloads }): JSX.Element`
  - `export function HeroSection({ visitorOs, downloads }: { visitorOs: VisitorOs; downloads: ReleaseDownloads }): JSX.Element`
  - `export function InteractiveConsole(): JSX.Element`

- [ ] **Step 1: Write failing component tests in `website/src/__tests__/interactiveConsole.test.tsx`**

Assert:
1. Rendering `<InteractiveConsole />` inside `<I18nProvider>` displays all 4 scene preset buttons (`直播聊天`, `流行唱歌`, `清唱录制`, `纯干声`), `耳返` toggle, and 4 draggable EQ band handles (`data-testid="eq-node-lowShelf"`, `eq-node-mid1`, `eq-node-mid2`, `eq-node-highShelf`).
2. Clicking the `纯干声` preset disables EQ/Gate/Comp indicators and flattens the EQ readout; clicking `流行唱歌` activates Reverb & Delay indicators.
3. Clicking the `耳返` toggle switches `data-monitor-vocal="active"` to `"muted"` while keeping `data-stream-vocal="active"` (demonstrating Monitor vs. Stream bus isolation).
4. Simulating pointer drag on `eq-node-mid2` updates the displayed frequency/gain readout within `[1000, 8000]` Hz and `[-15, 15]` dB without producing `NaN` in the `<path d="...">` attribute, even when `getBoundingClientRect()` returns `0 × 0` in `jsdom` (use safe fallback width/height `640 × 180` when `rect.width <= 0`, Review Focus #4).
5. `<HeroSection />` highlights the macOS `.dmg` CTA as primary when `visitorOs === 'macos'` and highlights the Windows `.zip` CTA as primary when `visitorOs === 'windows'`.

- [ ] **Step 2: Run Vitest to verify RED failure**

Run: `cd website && npm test`
Expected: FAIL.

- [ ] **Step 3: Implement `Navbar.tsx`, `HeroSection.tsx`, and `InteractiveConsole.tsx`**

Craft an authentic anodized-metal studio console preview matching the desktop `VoxRack` look:
- Top console bar with glowing 3-bar emblem, 4 scene preset pills inside a recessed dock, crimson `REC 00:18` status badge, and illuminated `耳返: 开/关` switch.
- 4 compact channel strips (`MIC` cyan, `BGM` emerald with `说话闪避` toggle, `FX` violet, `MASTER` amber) with sculpted 3D vertical faders and animated segmented LED stereo peak meters (`Monitor` vs. `Stream`).
- Deep `#07090E` OLED 4-band EQ SVG plot (`20 Hz`–`20 kHz` log grid, `±15 dB` grid, glowing cyan gradient curve, luminous color-coded draggable nodes `L`/`1`/`2`/`H` + live band inspector pills).

- [ ] **Step 4: Run Vitest to verify GREEN pass**

Run: `cd website && npm test`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add website/src/components/Navbar.tsx website/src/components/HeroSection.tsx website/src/components/InteractiveConsole.tsx website/src/__tests__/interactiveConsole.test.tsx
git commit -m "feat(website): build Navbar, OS-aware Hero, and interactive studio console preview"
```

---

### Task 4: Bento Features, Interactive Signal Flow, Streaming Guide, Downloads, FAQ & Full Page Assembly

**Files:**
- Create: `website/src/components/BentoFeatures.tsx`
- Create: `website/src/components/SignalFlowSection.tsx`
- Create: `website/src/components/StreamingGuide.tsx`
- Create: `website/src/components/DownloadSection.tsx`
- Create: `website/src/components/FaqSection.tsx`
- Create: `website/src/components/Footer.tsx`
- Modify: `website/src/App.tsx`
- Create: `website/src/__tests__/landingSections.test.tsx`

**Interfaces:**
- Consumes: `useI18n()`, `detectVisitorOs`, `getDefaultDownloads`, `fetchLatestReleaseDownloads`, Task 3 components.
- Produces: Complete responsive landing page in `App.tsx`.

- [ ] **Step 1: Write failing integration tests in `website/src/__tests__/landingSections.test.tsx`**

Assert:
1. Full `<App />` renders all major landmark sections (`#features`, `#signal-flow`, `#streaming-guide`, `#download`, `#faq`) without errors and never calls `navigator.mediaDevices?.getUserMedia`.
2. Clicking the Navbar language toggle switches headings and buttons from Chinese to English and back across Hero, Features, Streaming Guide, Download, and FAQ.
3. In `SignalFlowSection`, toggling `硬件直接监听模式（关闭软件耳返）` updates the SVG monitor vocal path state (`data-vocal-to-monitor="muted"`) while keeping stream vocal path active (`data-vocal-to-stream="active"`).
4. In `StreamingGuide`, switching between `macOS (BlackHole 2ch)` and `Windows (VB-Cable)` tabs updates the step instructions, and clicking the copy button succeeds cleanly even when `navigator.clipboard` is `undefined` or rejects (Review Focus #5).

- [ ] **Step 2: Run Vitest to verify RED failure**

Run: `cd website && npm test`
Expected: FAIL.

- [ ] **Step 3: Implement all 6 components and wire `website/src/App.tsx`**

Ensure cohesive dark hardware styling, crisp SVG dual-bus signal flow diagram with animated signal pulses, safe clipboard helper (`try { await navigator.clipboard?.writeText(...) } catch { ... }`), and clean responsive grids (`grid-cols-1 md:grid-cols-2 lg:grid-cols-3`).

- [ ] **Step 4: Run Vitest and production Vite build**

Run: `cd website && npm test && npm run build`
Expected: PASS (`0 failures`) and clean production bundle in `website/dist/`.

- [ ] **Step 5: Commit**

```bash
git add website/src/
git commit -m "feat(website): complete Bento features, signal flow diagram, streaming guide, downloads, and FAQ"
```

---

### Task 5: GitHub Pages Workflow, Universal macOS + GitHub Release CI & End-to-End Verification

**Files:**
- Create: `.github/workflows/deploy-website.yml`
- Modify: `.github/workflows/build.yml`
- Modify: `README.md`

**Interfaces:**
- Produces:
  - Automated GitHub Pages deployment on pushes to `main` touching `website/**` or `.github/workflows/deploy-website.yml` (plus `workflow_dispatch`).
  - Universal (`arm64;x86_64`) macOS `.dmg` build in CI and automatic GitHub Release asset publishing (`VoxRack-macOS.dmg`, `VoxRack-Windows-x64.zip`) on `v*` git tags.

- [ ] **Step 1: Create `.github/workflows/deploy-website.yml`**

Configure `permissions: { contents: read, pages: write, id-token: write }`, `concurrency: { group: 'pages', cancel-in-progress: true }`, Node 22 with npm cache (`website/package-lock.json`), `npm ci`, `npm test`, `npm run build`, `actions/upload-pages-artifact@v3` (`path: website/dist`), and `actions/deploy-pages@v4`.

- [ ] **Step 2: Upgrade `.github/workflows/build.yml` and add website badge/link in `README.md`**

In `.github/workflows/build.yml`:
- Add `tags: ["v*"]` under `on.push`.
- Add `permissions: contents: write`.
- Pass `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` on `macos-latest` CMake configure step so downloadable `.dmg` supports both Apple Silicon and Intel Macs.
- Rename packaged Windows zip / macOS dmg paths consistently (`dist/VoxRack-macOS.dmg`, `dist/VoxRack-Windows-x64.zip`) and add a `Publish GitHub Release` step (`if: startsWith(github.ref, 'refs/tags/v')`) using `softprops/action-gh-release@v2` with `files: ${{ matrix.artifact_path }}`.
- Add Official Website link (`https://zq940222.github.io/VoxRack/`) to `README.md`.

- [ ] **Step 3: Verify frontend tests, production static bundle relative paths, and C++ `VoxRackTests` regression**

Run:
```bash
cd website && npm test && npm run build && cd ..
grep -E '(src|href)="/' website/dist/index.html && exit 1 || echo "Dist relative paths verified"
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: All Vitest tests pass, `website/dist/index.html` uses strictly `./` relative asset paths, and C++ `VoxRackTests` passes `44/44` tests (`0 failures`).

- [ ] **Step 4: Commit**

```bash
git add .github/workflows/deploy-website.yml .github/workflows/build.yml README.md
git commit -m "ci(website,release): add GitHub Pages deployment and Universal macOS / GitHub Release publishing"
```
