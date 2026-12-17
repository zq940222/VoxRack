import { contentSignature, digest, network, readJson, retryAfter } from '../../server/common.js';

const mirrorOrigin = 'https://zq940222.github.io';

async function readFeedback(request) {
  const data = await readJson(request, 32 * 1024);
  if (data?.company) return null; // Honeypot. Older clients omit the field.
  if (!data || typeof data.requestId !== 'string' || !/^[a-f0-9]{32}$/.test(data.requestId)
      || !['bug', 'feature', 'other'].includes(data.category)
      || !['desktop', 'website'].includes(data.source)) return null;
  const fields = ['title', 'details', 'environment', 'contact'];
  const limits = [120, 4000, 160, 160];
  for (const [i, key] of fields.entries()) {
    const value = data[key];
    if (typeof value !== 'string' || [...value].length > limits[i] || value.includes('\0')
        || (key !== 'details' && /[\r\n]/.test(value))) return null;
    data[key] = value.trim();
  }
  if (!data.title || !data.details) return null;
  const text = (data.title + ' ' + data.details).normalize('NFKC').replace(/\p{Cf}/gu, '');
  if (!/[\p{L}\p{N}]/u.test(text) || (text.match(/(?:https?:\/\/|www\.)/gi)?.length ?? 0) > 5)
    return null;
  return [data.requestId, data.category, data.source, ...fields.map(k => data[k])];
}

export async function onRequest({ request, env }) {
  const origin = request.headers.get('Origin');
  const headers = { 'Cache-Control': 'no-store', Vary: 'Origin' };
  const reply = (status, body) => Response.json(body, { status, headers });
  if (origin === mirrorOrigin) headers['Access-Control-Allow-Origin'] = mirrorOrigin;
  else if (origin && origin !== new URL(request.url).origin) return reply(403, { error: 'origin' });
  if (request.method === 'OPTIONS') {
    return new Response(null, { status: 204, headers: {
      ...headers, 'Access-Control-Allow-Methods': 'POST', 'Access-Control-Allow-Headers': 'Content-Type',
    } });
  }
  if (request.method !== 'POST') return reply(405, { error: 'method' });
  if (request.headers.get('Content-Type')?.split(';')[0].trim().toLowerCase() !== 'application/json')
    return reply(415, { error: 'type' });
  const submission = await readFeedback(request).catch(() => null);
  if (!submission) return reply(400, { error: 'invalid' });

  const db = env.FEEDBACK;
  try {
    const ip = network(request);
    const signature = await contentSignature(submission[3], submission[4]);
    const wait = await retryAfter(db, [
      ['send:' + ip, 60, 3], ['send10:' + ip, 600, 5],
    ]);
    if (wait) {
      headers['Retry-After'] = String(wait);
      return reply(429, { error: 'rate' });
    }

    // Retries of the same draft never insert another row or consume the content quota.
    const id = (await digest(JSON.stringify(submission))).slice(0, 16).toUpperCase();
    if (await db.prepare('SELECT 1 FROM feedback WHERE id = ?').bind(id).first()) return reply(200, { id });
    const repeat = await retryAfter(db, [
      ['repeat:' + ip + ':' + signature, 600, 1], ['content:' + signature, 600, 4],
    ]);
    if (repeat) {
      headers['Retry-After'] = String(repeat);
      return reply(429, { error: 'rate' });
    }
    // Check the spam list in the write transaction. Restoring a report removes its block.
    const [inserted] = await db.batch([
      db.prepare(`INSERT INTO feedback (id, category, source, title, details, environment, contact)
        SELECT ?, ?, ?, ?, ?, ?, ? WHERE NOT EXISTS
          (SELECT 1 FROM feedback_review WHERE spam = 1 AND signature = ?)
        ON CONFLICT(id) DO NOTHING`).bind(id, ...submission.slice(1), signature),
      db.prepare(`INSERT INTO feedback_review (id, signature)
        SELECT id, ? FROM feedback WHERE id = ? ON CONFLICT(id) DO NOTHING`).bind(signature, id),
    ]);
    if (!inserted.meta.changes) return reply(400, { error: 'invalid' });
    return reply(200, { id });
  } catch {
    return reply(503, { error: 'unavailable' });
  }
}
