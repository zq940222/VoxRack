export async function digest(value) {
  const bytes = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(value));
  return Array.from(new Uint8Array(bytes), b => b.toString(16).padStart(2, '0')).join('');
}

export function contentSignature(title, details) {
  const normalize = value => value.normalize('NFKC').toLowerCase().replace(/[\s\p{Cf}]+/gu, '');
  return digest(JSON.stringify([normalize(title), normalize(details)]));
}

export async function readJson(request, maxBytes) {
  // Enforce the cap even on streamed requests without a Content-Length.
  const reader = request.body?.getReader();
  if (!reader) return null;
  const bytes = new Uint8Array(maxBytes);
  let length = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    if (length + value.length > maxBytes) {
      await reader.cancel();
      return null;
    }
    bytes.set(value, length);
    length += value.length;
  }
  return JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(bytes.subarray(0, length)));
}

// Cloudflare supplies this header. Group IPv6 privacy addresses by /64.
export function network(request) {
  const ip = request.headers.get('CF-Connecting-IP') || 'local';
  if (!ip.includes(':')) return ip;
  const [left, right] = ip.split('::');
  const prefix = left ? left.split(':') : [];
  const suffix = right ? right.split(':') : [];
  const groups = [...prefix, ...Array(8 - prefix.length - suffix.length).fill('0'), ...suffix];
  return groups.slice(0, 4).map(part => parseInt(part, 16).toString(16)).join(':');
}

// Multiple independent limits are checked atomically. Only expiring hashes reach D1.
export async function retryAfter(db, rules) {
  const now = Math.floor(Date.now() / 1000);
  const windows = await Promise.all(rules.map(async ([scope, seconds, limit]) => {
    const expires = now - now % seconds + seconds;
    const bucket = await digest(expires + ':' + scope);
    return { expires, statement: db.prepare(`INSERT INTO feedback_limits (bucket, expires, attempts)
      VALUES (?, ?, 1) ON CONFLICT(bucket) DO UPDATE SET attempts = attempts + 1
      WHERE attempts < ?`).bind(bucket, expires, limit) };
  }));
  const [, ...results] = await db.batch([
    db.prepare('DELETE FROM feedback_limits WHERE expires <= ?').bind(now),
    ...windows.map(w => w.statement),
  ]);
  return Math.max(...results.map((result, i) => result.meta.changes ? 0 : windows[i].expires - now));
}
