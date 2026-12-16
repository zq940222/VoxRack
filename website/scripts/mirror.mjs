import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { copyFileSync, mkdirSync, readFileSync, statSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { pathToFileURL } from 'node:url';
import config from '../r2/wrangler.json' with { type: 'json' };

const files = ['VoxRack-macOS.dmg', 'VoxRack-Windows-x64.zip', 'VoxRack-Setup.exe', 'SHA256SUMS.txt'];

export function publish(dir, upload) {
  const read = name => readFileSync(join(dir, name));
  const release = JSON.parse(read('release.json'));
  const tag = release.tag_name;
  if (release.draft || release.prerelease || !/^v\d+\.\d+\.\d+$/.test(tag))
    throw new Error('Expected a stable GitHub release');
  const sums = read('SHA256SUMS.txt').toString().split(/\r?\n/);
  const assets = files.map(name => {
    const url = `https://github.com/zq940222/VoxRack/releases/download/${tag}/${name}`;
    const source = release.assets.find(a => a.name === name && a.browser_download_url === url);
    if (!source) throw new Error('Missing release asset ' + name);
    const bytes = read(name);
    const hash = createHash('sha256').update(bytes).digest('hex');
    const digest = 'sha256:' + hash;
    if (!bytes.length || (source.digest && source.digest !== digest) ||
        (name !== 'SHA256SUMS.txt' && !sums.includes(hash + '  ' + name)))
      throw new Error('SHA256 mismatch for ' + name);
    return { name, size: bytes.length, browser_download_url: url, digest };
  });
  const { name, body, html_url, published_at } = release;
  const manifest = { tag_name: tag, name, body, html_url, published_at, assets };
  const latest = join(dir, 'latest.json');
  writeFileSync(latest, JSON.stringify(manifest));
  for (const file of files) upload(tag + '/' + file, join(dir, file));
  // Keep the previous version live until all uploads succeed.
  upload('latest.json', latest);
  return manifest;
}

export function copyToPages(root, key, path) {
  if (statSync(path).size > 25 * 1024 * 1024)
    throw new Error('Pages file exceeds 25 MiB. Switch to R2 before deploying.');
  const dest = join(root, 'downloads', key);
  mkdirSync(dirname(dest), { recursive: true });
  copyFileSync(path, dest);
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  const [, , dir, mode] = process.argv;
  if (!dir || !['--pages', '--remote', '--local'].includes(mode))
    throw new Error('Usage: node scripts/mirror.mjs RELEASE_DIR --pages|--local|--remote');
  const bucket = config.r2_buckets[0].bucket_name;
  publish(dir, mode === '--pages'
    ? (key, path) => copyToPages('dist', key, path)
    : (key, path) => execFileSync('npm',
        ['run', 'wrangler', '--', 'r2', 'object', 'put', bucket + '/' + key, '--file', path, mode],
        { stdio: 'inherit' }));
}
