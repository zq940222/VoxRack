import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { DatabaseSync } from 'node:sqlite';
import { test } from 'node:test';
import { onRequest as admin } from '../functions/api/admin.js';
import { digest } from '../server/common.js';
import { onRequest } from '../functions/api/feedback.js';

const sample = {
  requestId: '0123456789abcdef'.repeat(2), category: 'bug', source: 'desktop',
  title: ' 掉音 ', details: "Step 1\nCan't hear input", environment: 'VoxRack 1.0.1', contact: '',
};

function setup(t) {
  const db = new DatabaseSync(':memory:');
  t.after(() => db.close());
  const schema = readFileSync(new URL('../feedback.sql', import.meta.url), 'utf8');
  db.exec(schema);
  db.exec(schema);
  const env = { FEEDBACK: {
    prepare: sql => {
      const statement = db.prepare(sql);
      const bind = (...args) => ({
        bind, first: () => statement.get(...args),
        run: () => /^SELECT/i.test(sql) ? { results: statement.all(...args) } : { meta: statement.run(...args) },
      });
      return bind();
    },
    batch: statements => statements.map(s => s.run()),
  } };
  const send = (overrides = {}, headers = {}, method = 'POST') => onRequest({
    request: new Request('https://voxrack.qzai.org/api/feedback', {
      method, headers: { 'Content-Type': 'application/json', ...headers },
      body: method === 'POST' ? JSON.stringify({ ...sample, ...overrides }) : undefined,
    }), env,
  });
  return { db, send, env };
}

test('private write-only receipt, deduplicated retries and editable drafts', async t => {
  const { db, send } = setup(t);
  const response = await send();
  assert.equal(response.status, 200);
  const receipt = await response.json();
  assert.deepEqual(Object.keys(receipt), ['id']);
  assert.match(receipt.id, /^[A-F0-9]{16}$/);
  assert.deepEqual(await (await send()).json(), receipt);
  const row = db.prepare('SELECT * FROM feedback').get();
  assert.equal(row.title, '掉音');
  assert.equal(row.details, sample.details);
  assert.equal(row.status, 'new');
  assert.equal(row.id, receipt.id);
  assert.equal(row.requestId, undefined);
  const other = await send({ source: 'website', category: 'feature', title: '需要按钮' });
  assert.notEqual((await other.json()).id, receipt.id);
  assert.equal(db.prepare('SELECT count(*) n FROM feedback').get().n, 2);
  assert.equal((await send({}, {}, 'GET')).status, 405);
});

test('reject invalid inputs, fail closed on missing binding, allow only the official mirror across origins', async t => {
  const { send, env } = setup(t);
  for (const bad of [{ requestId: '' }, { title: '   ' }, { details: null }, { contact: 3 },
    { category: 'invalid' }, { source: 'email' }, { environment: 'x'.repeat(161) },
    { details: 'x'.repeat(4001) }, { title: 'a\nb' }, { extra: 'a'.repeat(33000) }])
    assert.equal((await send(bad)).status, 400);
  assert.equal((await send({}, { 'Content-Type': 'text/plain' })).status, 415);
  assert.equal((await send({}, { Origin: 'https://example.org' })).status, 403);
  const Origin = 'https://zq940222.github.io';
  const preflight = await send({}, { Origin }, 'OPTIONS');
  assert.equal(preflight.status, 204);
  assert.equal(preflight.headers.get('Access-Control-Allow-Origin'), Origin);
  assert.equal((await send({}, { Origin })).headers.get('Access-Control-Allow-Origin'), Origin);
  delete env.FEEDBACK;
  assert.equal((await send()).status, 503);
});

test('cap requests per network and clean up expired buckets', async t => {
  const { send, db } = setup(t);
  db.exec("INSERT INTO feedback_limits VALUES ('expired', 1, 5)");
  for (let i = 0; i < 3; i++) assert.equal((await send({ title: String(i) })).status, 200);
  assert.equal(db.prepare('SELECT count(*) n FROM feedback_limits WHERE expires=1').get().n, 0);
  const blocked = await send({ title: 'blocked' });
  assert.equal(blocked.status, 429);
  assert.ok(Number(blocked.headers.get('Retry-After')) > 0);
  assert.equal(db.prepare('SELECT count(*) n FROM feedback').get().n, 3);
  assert.equal((await send({ category: 'other' }, { 'CF-Connecting-IP': '192.0.2.1' })).status, 200);
});

test('honeypot, link spam, normalized repeats, shared IPv6 prefix and ten-minute quota', async t => {
  const { send, db } = setup(t);
  for (const bad of [{ company: 'bot' }, { title: '!', details: '\u200b' }, { details: 'https://t.test '.repeat(6) }])
    assert.equal((await send(bad)).status, 400);
  const v6 = { 'CF-Connecting-IP': '2001:db8::1' };
  assert.equal((await send({}, v6)).status, 200);
  const duplicate = { ...sample, requestId: '1'.repeat(32), source: 'website', title: '掉 \u200b音' };
  assert.equal((await send(duplicate, { 'CF-Connecting-IP': '2001:0db8:0:0:0:0:0:2' })).status, 429);
  assert.equal(db.prepare('SELECT count(*) n FROM feedback').get().n, 1);
  let now = Date.parse('2026-01-01T09:00:01Z');
  t.mock.method(Date, 'now', () => now);
  for (let i = 0; i < 5; i++) {
    now += 61000;
    assert.equal((await send({ title: 'unique' + i })).status, 200);
  }
  assert.equal((await send({ title: 'sixth' })).status, 429);
});

async function owner(t) {
  const { send, db, env } = setup(t);
  const password = 'A'.repeat(43);
  env.FEEDBACK_ADMIN_SHA256 = await digest(password);
  const origin = 'https://voxrack.qzai.org';
  const call = (body, cookie = '', headers = {}, host = origin) => admin({
    env, request: new Request(host + '/api/admin', {
      method: 'POST', body: JSON.stringify(body),
      headers: { 'Content-Type': 'application/json', Origin: host, 'X-VoxRack-Admin': '1', Cookie: cookie, ...headers },
    }),
  });
  const login = () => call({ action: 'login', password });
  const filters = { action: 'list', query: '', status: '', category: '', source: '', spam: false, page: 1 };
  return { send, db, env, call, login, filters };
}

test('owner-only access, origin checks, login throttling, session expiry, revocation and rotation', async t => {
  const { db, env, call, login, filters } = await owner(t);
  assert.equal((await call(filters)).status, 401);
  assert.equal((await call({ action: 'update' })).status, 401);
  assert.equal((await call(filters, '', {}, 'https://voxrack.pages.dev')).status, 403);
  assert.equal((await call({ action: 'login', password: env.FEEDBACK_ADMIN_SHA256 })).status, 401);
  const response = await login();
  const cookie = response.headers.get('set-cookie');
  assert.match(cookie, /^__Host-vr_admin=.+; Max-Age=28800; Path=\/; HttpOnly; Secure; SameSite=Strict$/);
  assert.equal((await call(filters, cookie, { Origin: 'https://example.net' })).status, 403);
  assert.equal((await call(filters, cookie, { 'X-VoxRack-Admin': '' })).status, 403);
  const list = await call(filters, cookie);
  assert.equal(list.status, 200);
  assert.match(list.headers.get('Cache-Control'), /no-store/);
  assert.equal((await call({ action: 'logout' }, cookie)).status, 200);
  assert.equal((await call(filters, cookie)).status, 401);
  const second = (await login()).headers.get('set-cookie');
  db.exec('UPDATE feedback_sessions SET expires = 1');
  assert.equal((await call(filters, second)).status, 401);
  const third = (await login()).headers.get('set-cookie');
  assert.equal((await call({ action: 'login', password: 'X'.repeat(43) })).status, 401);
  assert.equal((await login()).status, 429);
  env.FEEDBACK_ADMIN_SHA256 = await digest('new');
  assert.equal((await call(filters, third)).status, 401);
  delete env.FEEDBACK_ADMIN_SHA256;
  assert.equal((await call(filters, third)).status, 503);
});

test('combined search, status, notes, conflict protection, spam blocking and restore', async t => {
  const { send, call, login, filters, db } = await owner(t);
  const { id } = await (await send()).json();
  const cookie = (await login()).headers.get('set-cookie');
  const list = async patch => (await call({ ...filters, ...patch }, cookie)).json();
  const patch = { action: 'update', id, revision: 0, status: 'planned', note: '跟进 #123', spam: false };
  assert.equal((await call({ ...patch, status: 'unknown' }, cookie)).status, 400);
  assert.equal((await call(patch, cookie)).status, 200);
  assert.equal((await call({ ...patch, status: 'closed' }, cookie)).status, 409);
  const result = await list({ query: '#123', status: 'planned', category: 'bug', source: 'desktop' });
  assert.equal(result.rows[0].id, id);
  assert.equal(result.rows[0].note, patch.note);
  assert.equal(result.rows[0].revision, 1);
  assert.equal((await list({ query: "' OR 1=1 --" })).total, 0);
  assert.equal((await list({ category: 'other' })).total, 0);
  assert.equal((await call({ ...patch, revision: 1, spam: true }, cookie)).status, 200);
  assert.equal((await list({})).total, 0);
  assert.equal((await list({ spam: true })).counts.spam, 1);
  const repeat = { requestId: '2'.repeat(32), title: '掉 音' };
  assert.equal((await send(repeat, { 'CF-Connecting-IP': '192.0.2.4' })).status, 400);
  assert.equal((await call({ ...patch, revision: 2 }, cookie)).status, 200);
  assert.equal((await send(repeat, { 'CF-Connecting-IP': '192.0.2.5' })).status, 200);
  for (let i = 0; i < 20; i++) db.prepare('INSERT INTO feedback SELECT ?, created_at, status, category, source, title, details, environment, contact FROM feedback WHERE id = ?')
    .run(String(i).padStart(16, '0'), id);
  assert.equal((await list({ page: 2 })).rows.length, 2);
  assert.equal((await call({ ...patch, id: '0'.repeat(16) }, cookie)).status, 200);
});

test('same content across different networks has a shared ceiling', async t => {
  const { send, db } = setup(t);
  t.mock.method(Date, 'now', () => Date.parse('2026-01-01T09:00:01Z'));
  for (let i = 1; i <= 5; i++) {
    const response = await send({ requestId: String(i).repeat(32) }, { 'CF-Connecting-IP': '192.0.2.' + i });
    assert.equal(response.status, i <= 4 ? 200 : 429);
  }
  assert.equal(db.prepare('SELECT count(*) n FROM feedback').get().n, 4);
});
