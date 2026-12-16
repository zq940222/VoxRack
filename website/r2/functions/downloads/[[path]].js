// Only expose the release manifest and known assets, never an arbitrary R2 key.
const asset = /^v\d+\.\d+\.\d+\/(VoxRack-macOS\.dmg|VoxRack-Setup\.exe|VoxRack-Windows-x64\.zip|SHA256SUMS\.txt)$/;

export async function onRequest({ request, env }) {
  const head = request.method === 'HEAD';
  if (!head && request.method !== 'GET')
    return new Response(null, { status: 405, headers: { Allow: 'GET, HEAD' } });

  const key = new URL(request.url).pathname.slice('/downloads/'.length);
  const manifest = key === 'latest.json';
  const name = key.match(asset)?.[1];
  if (!manifest && !name) return new Response(null, { status: 404 });

  const object = head ? await env.RELEASES.head(key) : await env.RELEASES.get(key);
  if (!object) return new Response(null, { status: 404 });
  const headers = new Headers({
    'Content-Type': manifest ? 'application/json' : name === 'SHA256SUMS.txt' ? 'text/plain' : 'application/octet-stream',
    'Content-Length': String(object.size),
    'X-Content-Type-Options': 'nosniff',
    'Cache-Control': manifest ? 'no-cache' : 'public, max-age=86400',
    ETag: object.httpEtag,
  });
  if (name && name !== 'SHA256SUMS.txt')
    headers.set('Content-Disposition', `attachment; filename="${name}"`);
  return new Response(head ? null : object.body, { headers });
}
