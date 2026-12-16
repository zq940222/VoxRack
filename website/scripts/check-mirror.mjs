import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, truncateSync, mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { publish } from './mirror.mjs';
import { onRequest } from '../r2/functions/downloads/[[path]].js';

test('checks all three packages before switching latest, rejecting damaged or unlisted files', async t => {
  const dir = mkdtempSync(join(tmpdir(), 'voxrack-'));
  t.after(() => rmSync(dir, {recursive:true, force:true}));
  const published = [];
  const mac = 'VoxRack-macOS.dmg', win = 'VoxRack-Windows-x64.zip';
  const digest = 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad';
  const release = { tag_name: 'v1.2.3', assets: [mac,win,'SHA256SUMS.txt'].map(name => ({
    name, browser_download_url: 'https://github.com/zq940222/VoxRack/releases/download/v1.2.3/' + name,
  })) };
  writeFileSync(join(dir,'release.json'), JSON.stringify(release));
  writeFileSync(join(dir,'SHA256SUMS.txt'), digest+'  '+mac+'\n'+digest+'  '+win+'\n');
  writeFileSync(join(dir, mac), 'abc');
  writeFileSync(join(dir, win), 'bad');
  const upload = key => published.push(key);
  assert.throws(() => publish(dir,upload), /SHA256/);
  assert.deepEqual(published, []);
  writeFileSync(join(dir, win), 'abc');
  const setup = 'VoxRack-Setup.exe';
  release.assets.push({ name: setup, browser_download_url: 'https://github.com/zq940222/VoxRack/releases/download/v1.2.3/' + setup });
  writeFileSync(join(dir,'release.json'), JSON.stringify(release));
  writeFileSync(join(dir,setup), 'abc');
  assert.throws(() => publish(dir,upload), /SHA256/);
  assert.deepEqual(published, []);
  writeFileSync(join(dir,'SHA256SUMS.txt'), [mac,win,setup].map(name => digest+'  '+name).join('\n'));
  const manifest = publish(dir,upload);
  assert.equal(manifest.assets[0].digest,'sha256:'+digest);
  assert.deepEqual(published,['v1.2.3/'+mac,'v1.2.3/'+win,'v1.2.3/'+setup,'v1.2.3/SHA256SUMS.txt','latest.json']);
});

test('only named public files are readable and missing files return 404', async () => {
  const env = { RELEASES: { get: async key => key === 'latest.json' ? null : {body:'abc', size:3, httpEtag:'"abc"'} } };
  const read = (path,method='GET') => onRequest({env,request:new Request('https://site.example/downloads/'+path,{method})});
  assert.equal((await read('private.txt')).status,404);
  assert.equal((await read('latest.json')).status,404);
  assert.equal((await read('latest.json','POST')).status,405);
  assert.equal((await read('v1.2.3/VoxRack-Setup.exe')).status,200);
  assert.equal((await read('v1.2.3/other.exe')).status,404);
  const response = await read('v1.2.3/VoxRack-macOS.dmg');
  assert.equal(response.headers.get('content-disposition'),'attachment; filename="VoxRack-macOS.dmg"');
  assert.equal(await response.text(),'abc');
});

test('static Pages bundle contains only verified files and rejects oversized objects', async t => {
  const { copyToPages } = await import('./mirror.mjs');
  const dir = mkdtempSync(join(tmpdir(), 'voxrack-'));
  t.after(() => rmSync(dir, {recursive:true, force:true}));
  const file = join(dir,'asset');
  const key = 'v1.2.3/VoxRack-macOS.dmg';
  writeFileSync(file, 'abc');
  copyToPages(dir, key, file);
  assert.equal(readFileSync(join(dir, 'downloads', key), 'utf8'), 'abc');
  truncateSync(file, 25*1024*1024 + 1);
  assert.throws(() => copyToPages(dir, key, file), /25 MiB/);
});
