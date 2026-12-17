import assert from 'node:assert/strict';
import { chromium } from 'playwright-core';
import { preview } from 'vite';

const origin = process.env.VITE_SITE_ORIGIN;
const server = await preview({ base: origin ? '/' : '/VoxRack/', preview: { host: '127.0.0.1', port: 0 } });
const browser = await chromium.launch({ channel: 'chrome' });
const root = server.resolvedUrls.local[0];
const issues = [];
try {
  const page = await browser.newPage({ locale: 'en-US', reducedMotion: 'reduce' });
  page.setDefaultTimeout(5000);
  page.on('pageerror', (e) => issues.push(e.message));
  page.on('response', (response) => {
    if (response.status() >= 400) issues.push(response.url());
  });
  await page.route('https://api.github.com/**', (route) => route.abort());
  const clips = [];
  page.on('request', (request) => {
    if (request.url().includes('/audio/')) clips.push(request.url());
  });
  for (const path of ['', 'zh/', 'en/', 'zh/guide/', 'en/guide/']) {
    await page.goto(root + path);
    await page.waitForSelector(path.includes('guide') ? '#signal-flow' : '#listen');
    const locale = path.startsWith('zh') ? 'zh-CN' : 'en';
    assert.equal(await page.locator('html').getAttribute('lang'), locale);
    if (path)
      assert.equal(
        await page.locator('link[rel=canonical]').getAttribute('href'),
        (origin ? origin + '/' : 'https://zq940222.github.io/VoxRack/') + path
      );
    for (const width of [320, 390, 768, 1024, 1280, 1440]) {
      await page.setViewportSize({ width, height: 900 });
      const excess = await page.evaluate(() => document.body.scrollWidth - innerWidth);
      if (excess > 0) issues.push(`${path} ${width}: overflows by ${excess}px`);
    }
  }
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto(root + 'zh/');
  if (origin) {
    const release = await (await page.request.get(root + 'downloads/latest.json')).json();
    await page.locator('[data-testid="windows-portable"][href="/downloads/' + release.tag_name + '/VoxRack-Windows-x64.zip"]').waitFor();
    for (const [os, name] of [['macos','VoxRack-macOS.dmg'], ['windows','VoxRack-Setup.exe']]) {
      const href = '/downloads/' + release.tag_name + '/' + name;
      await page.locator(`[data-testid="download-card-${os}-cta"][href="${href}"]`).waitFor();
      assert.equal(await page.getByTestId('hero-cta-' + os).getAttribute('href'), href);
    }
  }
  const windows = await browser.newPage({
    locale: 'zh-CN',
    userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36',
  });
  await windows.route('https://api.github.com/**', route => route.abort());
  await windows.goto(root + 'zh/');
  const windowsCta = windows.getByTestId('hero-cta-windows');
  await windowsCta.waitFor({ timeout: 5000 });
  assert.equal(await windowsCta.getAttribute('data-primary'), 'true');
  assert.match(await windowsCta.innerText(), /\.exe/i);
  assert.match(await windowsCta.getAttribute('href'), /\/VoxRack-Setup\.exe$/);
  assert.match(await windows.getByTestId('windows-portable').getAttribute('href'), /\/VoxRack-Windows-x64\.zip$/);
  await windows.close();
  const tabs = page.locator('.view-options [role=tab]');
  assert.equal(await tabs.count(), 7);
  for (const tab of await tabs.all()) {
    await tab.click();
    await page.locator('.app-frame img').evaluate((el) => el.decode());
    assert.equal(await tab.getAttribute('aria-selected'), 'true');
  }
  await page.locator('.app-frame').click();
  const modal = page.getByRole('dialog');
  await modal.waitFor();
  await page.keyboard.press('ArrowRight');
  await modal.locator('img[src$="mixer.webp"]').waitFor();
  await modal.locator('.viewer-image').click();
  assert.ok(await modal.locator('.viewer-scroll').evaluate(el => el.scrollWidth > el.clientWidth));
  await page.keyboard.press('Escape');
  assert.equal(await modal.count(), 0);
  assert.equal(await page.locator('.app-frame').evaluate(el => el === document.activeElement), true);
  const menu = page.getByRole('button', { name: '导航菜单' });
  await menu.click();
  await page.locator('#site-nav a').first().waitFor();
  await page.keyboard.press('Escape');
  assert.equal(await menu.getAttribute('aria-expanded'), 'false');
  await page.getByTestId('lang-btn-en').click();
  await page.waitForURL('**/en/');
  await page.getByTestId('lang-btn-zh').click();
  await page.waitForURL('**/zh/');
  // Observe the real output of the Web Audio graph, including its final limiter.
  await page.addInitScript(() => {
    const connect = AudioNode.prototype.connect;
    AudioNode.prototype.connect = function (...args) {
      if (args[0] === this.context.destination && this.context instanceof AudioContext) {
        window.meter = this.context.createAnalyser();
        connect.call(this, window.meter);
      }
      return connect.apply(this, args);
    };
  });
  await page.goto(root + 'zh/');
  assert.equal(clips.length, 0);
  const player = page.locator('#listen');
  const play = player.locator('.play');
  await play.click();
  await page.waitForSelector('button[aria-label="暂停"]');
  await page.waitForFunction(
    () => document.querySelector('.wave').style.getPropertyValue('--progress').length > 0
  );
  const expectSound = async () => {
    await page.waitForFunction(() => {
      const frames = new Float32Array(window.meter.fftSize);
      window.meter.getFloatTimeDomainData(frames);
      return frames.some((sample) => Math.abs(sample) > 0.005);
    });
  };
  await expectSound();
  await player.getByRole('button', { name: /原声/ }).click();
  await expectSound();
  assert.equal(await play.getAttribute('aria-label'), '暂停');
  await play.click();
  await player.locator('.rack-toggle').click();
  await page.getByTestId('eq-node-mid1').press('ArrowUp');
  await page.getByTestId('preset-btn-pop').click();
  await player.locator('.scenes button').first().click();
  assert.equal(await page.getByTestId('preset-btn-talk').getAttribute('aria-pressed'), 'true');
  for (const width of [320, 390, 768, 1024, 1280]) {
    await page.setViewportSize({ width, height: 850 });
    assert.equal(await page.evaluate(() => document.body.scrollWidth), width);
  }
  await page.setViewportSize({ width: 390, height: 850 });
  await page.getByRole('button', { name: '导航菜单' }).click();
  await page.getByRole('link', { name: '立即下载', exact: true }).click();
  await page.waitForURL('**/#download');
  for (const sample of ['1', '2']) {
    await player.locator('select').selectOption(sample);
    await play.click();
    await page.waitForSelector('button[aria-label="暂停"]');
  }
  assert.equal(clips.length, 3);
  await player.locator('input[type=file]').setInputFiles('public/audio/voice-1.mp3');
  await play.click();
  await page.waitForSelector('button[aria-label="暂停"]');
  assert.equal(clips.length, 3);
  await player.locator('input[type=file]').setInputFiles({
    name: 'broken.wav',
    mimeType: 'audio/wav',
    buffer: Buffer.from('invalid'),
  });
  await play.click();
  await page.waitForSelector('[role=alert]');
  await page.goto(root + 'en/guide/#build');
  await page.waitForSelector('#build');
  await page.waitForFunction(
    () => document.querySelector('#build').getBoundingClientRect().top < innerHeight
  );
  await page.locator('footer a[href$="#feedback"]').click();
  await page.waitForURL('**/en/#feedback');
  await page.waitForFunction(() => document.querySelector('#feedback')?.getBoundingClientRect().top < 160);
  const feedback = page.locator('#feedback');
  await feedback.getByRole('button', { name: 'Request a feature' }).click();
  await feedback.getByLabel('Title').fill('Mixer');
  await feedback.getByLabel('Description').fill('Please add a shortcut.');
  let submission;
  await page.route('**/api/feedback', route => {
    submission = route.request().postDataJSON();
    return route.fulfill({ json: { id: 'ABCDEF0123456789' } });
  });
  await feedback.getByRole('button', { name: 'Send feedback' }).click();
  await feedback.getByText('ABCDEF0123456789').waitFor();
  assert.equal(submission.category, 'feature');
  assert.equal(submission.source, 'website');
  assert.deepEqual(issues, []);
  console.log('Responsive layout, locale pages, deep links and audio playback passed.');
} finally {
  await browser.close();
  server.httpServer.close();
}
