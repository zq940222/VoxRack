import { contentSignature, digest, network, readJson, retryAfter } from '../../server/common.js';

const lifetime = 8 * 3600;
const statuses = ['new', 'planned', 'in_progress', 'resolved', 'closed'];
const cookie = (token, age) =>
  `__Host-vr_admin=${token}; Max-Age=${age}; Path=/; HttpOnly; Secure; SameSite=Strict`;

function reply(status, body, extra = {}) {
  return Response.json(body, { status, headers: {
    'Cache-Control': 'private, no-store', 'X-Content-Type-Options': 'nosniff', ...extra,
  } });
}

const invalid = () => reply(400, { error: 'invalid' });
const denied = () => reply(401, { error: 'unauthorized' });
const unavailable = () => reply(503, { error: 'unavailable' });

async function login(request, password, db, verifier, now) {
  const wait = await retryAfter(db, [['login:' + network(request), 600, 5]]);
  if (wait) return reply(429, { error: 'rate' }, { 'Retry-After': String(wait) });

  // The sole credential is a 256-bit random key. Never accept the stored verifier itself.
  if (typeof password !== 'string' || !/^[A-Za-z0-9_-]{43}$/.test(password)) return denied();
  const actual = await digest(password);
  let difference = 0;
  for (let i = 0; i < verifier.length; i++) difference |= actual.charCodeAt(i) ^ verifier.charCodeAt(i);
  if (difference !== 0) return denied();

  const token = crypto.randomUUID() + crypto.randomUUID();
  const expires = now + lifetime;
  await db.batch([
    db.prepare('DELETE FROM feedback_sessions WHERE expires <= ?').bind(now),
    db.prepare('INSERT INTO feedback_sessions (token_hash, expires) VALUES (?, ?)')
      .bind(await digest(verifier + token), expires),
  ]);
  return reply(200, { expires }, { 'Set-Cookie': cookie(token, lifetime) });
}

async function list(db, { status, source, category, query, spam, page }) {
  if (!['', ...statuses].includes(status) || !['', 'website', 'desktop'].includes(source)
    || !['', 'bug', 'feature', 'other'].includes(category) || typeof spam !== 'boolean'
    || typeof query !== 'string' || query.length > 120 || !Number.isInteger(page) || page < 1 || page > 100000)
    return invalid();

  const conditions = ['COALESCE(r.spam, 0) = ?'];
  const values = [Number(spam)];
  for (const [column, value] of [['f.status', status], ['f.source', source], ['f.category', category]]) {
    if (value) {
      conditions.push(column + ' = ?');
      values.push(value);
    }
  }
  if (query.trim()) {
    conditions.push(`instr(lower(f.id || ' ' || f.title || ' ' || f.details || ' ' || f.environment
      || ' ' || f.contact || ' ' || COALESCE(r.note, '')), lower(?)) > 0`);
    values.push(query.trim());
  }
  const from = ' FROM feedback f LEFT JOIN feedback_review r ON r.id = f.id';
  const where = from + ' WHERE ' + conditions.join(' AND ');
  const size = 20;
  const [counts, total, rows] = await db.batch([
    db.prepare(`SELECT CASE WHEN r.spam = 1 THEN 'spam' ELSE f.status END AS bucket,
      COUNT(*) AS n ${from} GROUP BY bucket`),
    db.prepare('SELECT count(*) AS n' + where).bind(...values),
    db.prepare(`SELECT f.*, COALESCE(r.note, '') AS note, COALESCE(r.revision, 0) AS revision,
      r.updated_at ${where} ORDER BY f.created_at DESC, f.id DESC LIMIT ? OFFSET ?`)
      .bind(...values, size, (page - 1) * size),
  ]);
  return reply(200, {
    counts: Object.fromEntries(counts.results.map(row => [row.bucket, row.n])),
    total: total.results[0].n, size, rows: rows.results,
  });
}

async function update(db, { id, revision, status, note, spam }) {
  if (typeof id !== 'string' || !/^[0-9A-F]{16}$/.test(id)
    || !Number.isSafeInteger(revision) || revision < 0 || !statuses.includes(status)
    || typeof note !== 'string' || note.length > 2000 || note.includes('\0') || typeof spam !== 'boolean')
    return invalid();

  const legacy = spam && await db.prepare(`SELECT title, details FROM feedback f
    LEFT JOIN feedback_review r ON r.id = f.id WHERE f.id = ? AND r.signature IS NULL`).bind(id).first();
  const signature = legacy ? await contentSignature(legacy.title, legacy.details) : null;
  // Both writes use the same revision inside one D1 transaction. Legacy rows start at 0.
  const [, , saved] = await db.batch([
    db.prepare('INSERT OR IGNORE INTO feedback_review (id) SELECT id FROM feedback WHERE id = ?').bind(id),
    db.prepare(`UPDATE feedback SET status = ? WHERE id = ?
      AND EXISTS (SELECT 1 FROM feedback_review WHERE id = ? AND revision = ?)`)
      .bind(status, id, id, revision),
    db.prepare(`UPDATE feedback_review SET spam = ?, note = ?, signature = COALESCE(signature, ?), updated_at = CURRENT_TIMESTAMP,
      revision = revision + 1 WHERE id = ? AND revision = ?`).bind(Number(spam), note.trim(), signature, id, revision),
  ]);
  return saved.meta.changes ? reply(200, { ok: true }) : reply(409, { error: 'conflict' });
}

export async function onRequest({ request, env }) {
  const url = new URL(request.url);
  const local = ['127.0.0.1', 'localhost'].includes(url.hostname);
  if ((!local && url.origin !== 'https://voxrack.qzai.org') || request.method !== 'POST'
      || request.headers.get('Origin') !== url.origin || request.headers.get('X-VoxRack-Admin') !== '1'
      || request.headers.get('Content-Type')?.split(';')[0] !== 'application/json')
    return reply(403, { error: 'forbidden' });

  const { FEEDBACK: db, FEEDBACK_ADMIN_SHA256: verifier } = env;
  if (!db || typeof verifier !== 'string' || !/^[0-9a-f]{64}$/.test(verifier)) return unavailable();
  const body = await readJson(request, 16 * 1024).catch(() => null);
  if (!body) return invalid();

  try {
    const now = Math.floor(Date.now() / 1000);
    if (body.action === 'login') return await login(request, body.password, db, verifier, now);
    const token = request.headers.get('Cookie')?.match(/(?:^|;\s*)__Host-vr_admin=([a-f0-9-]{72})(?:;|$)/)?.[1];
    if (!token) return denied();
    const hash = await digest(verifier + token);
    const session = await db.prepare('SELECT expires FROM feedback_sessions WHERE token_hash = ? AND expires > ?')
      .bind(hash, now).first();
    if (!session) return denied();
    switch (body.action) {
      case 'session': return reply(200, { expires: session.expires });
      case 'logout':
        await db.prepare('DELETE FROM feedback_sessions WHERE token_hash = ?').bind(hash).run();
        return reply(200, { ok: true }, { 'Set-Cookie': cookie('', 0) });
      case 'list': return await list(db, body);
      case 'update': return await update(db, body);
      default: return invalid();
    }
  } catch {
    return unavailable();
  }
}
