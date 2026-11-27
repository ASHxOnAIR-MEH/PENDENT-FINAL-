import { readdir, readFile, writeFile } from 'node:fs/promises';
import { createHash } from 'node:crypto';
import { join } from 'node:path';

async function filesAt(directory, prefix = '') {
  const entries = await readdir(directory, { withFileTypes: true });
  return (await Promise.all(entries.map(entry => {
    const path = prefix + '/' + entry.name;
    return entry.isDirectory() ? filesAt(join(directory, entry.name), path) : path;
  }))).flat();
}
const files = (await filesAt('out')).filter(path => path.startsWith('/_next/static/') ||
  /^\/(index\.html|manifest\.webmanifest|icon-(192|512)\.png)$/.test(path));
const hash = createHash('sha256');
for (const path of files.sort()) hash.update(await readFile(join('out', path.slice(1))));
const version = 'ambient-next-' + hash.digest('hex').slice(0, 12);
await writeFile('out/sw.js', `
const cacheName = ${JSON.stringify(version)};
const assets = ${JSON.stringify(files)};
self.addEventListener('install', event => {
  event.waitUntil(caches.open(cacheName).then(cache => cache.addAll(assets)).then(() => self.skipWaiting()));
});
self.addEventListener('activate', event => {
  event.waitUntil(caches.keys().then(keys => Promise.all(keys.filter(key =>
    key.startsWith('ambient-next-') && key !== cacheName).map(key => caches.delete(key)))).then(() => self.clients.claim()));
});
self.addEventListener('fetch', event => {
  const request = event.request;
  const url = new URL(request.url);
  if (request.method !== 'GET' || url.origin !== self.location.origin) return;
  if (request.mode === 'navigate' && (url.pathname === '/' || url.pathname === '/index.html')) {
    event.respondWith(fetch(request).catch(() => caches.open(cacheName).then(cache => cache.match('/index.html'))));
  } else if (assets.includes(url.pathname)) {
    event.respondWith(caches.open(cacheName).then(cache => cache.match(request)).then(hit => hit || fetch(request)));
  }
});
`);
console.log('Prepared offline cache with ' + files.length + ' assets.');
