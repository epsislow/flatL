import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const source = fs.readFileSync(path.join(here, '../../docs/fleditor_site/js/fleditor-project-archive.js'), 'utf8');
vm.runInThisContext(source, { filename: 'fleditor-project-archive.js' });
const api = globalThis.FleditorProjectArchive;
assert.ok(api, 'archive API should be exposed');

const encoder = new TextEncoder();
const original = [
  { path: 'main.fl', bytes: encoder.encode('#main\n  OK\n') },
  { path: 'data/binary.bin', bytes: new Uint8Array([0, 1, 2, 127, 128, 255]) },
  { path: 'unicode/ă.txt', bytes: encoder.encode('Salut, lume!') },
];
const zip = api.createZip(original);
assert.ok(zip instanceof Uint8Array);
const decoded = await api.readZip(zip.buffer);
assert.equal(decoded.length, original.length);
for (let i = 0; i < original.length; i++) {
  assert.equal(decoded[i].path, original[i].path);
  assert.deepEqual(Array.from(decoded[i].bytes), Array.from(original[i].bytes));
}

assert.equal(api.safePath('../escape.txt'), '');
assert.equal(api.safePath('/absolute.txt'), '');
assert.equal(api.safePath('folder/../escape.txt'), '');
assert.equal(api.safePath('folder/ok.txt'), 'folder/ok.txt');
assert.equal(api.safePath('__proto__/polluted'), '');

const manifestBytes = api.createStorageManifest([
  { path: 'main.fl', storage: 'project' },
  { path: 'data/binary.bin', storage: 'indexeddb' },
  { path: 'data/orders.db', storage: 'indexeddb', kind: 'sqlite' },
  { path: 'ordinary.db', storage: 'project' }
]);
const sqliteBytes = new Uint8Array(24);
sqliteBytes.set(encoder.encode('SQLite format 3\0'));
const archiveEntries = original.concat([{ path: 'data/orders.db', bytes: sqliteBytes }, { path: 'ordinary.db', bytes: encoder.encode('not a database') }]);
const withManifest = api.parseStorageManifest(archiveEntries.concat([
  { path: api.STORAGE_MANIFEST_PATH, bytes: manifestBytes }
]));
assert.equal(withManifest.hasManifest, true);
assert.equal(withManifest.entries.length, archiveEntries.length);
const manifestObject = JSON.parse(new TextDecoder().decode(manifestBytes));
assert.equal(manifestObject.version, 2);
assert.equal(manifestObject.files['data/orders.db'].kind, 'sqlite');
assert.equal(Object.hasOwn(manifestObject.files['data/orders.db'], 'storageId'), false,
  'portable manifests do not export internal IndexedDB storage identities');
assert.equal(withManifest.storage['main.fl'], 'project');
assert.equal(withManifest.storage['data/binary.bin'], 'indexeddb');
assert.equal(withManifest.storage['data/orders.db'], 'indexeddb');
assert.equal(withManifest.kinds['data/orders.db'], 'sqlite');
assert.equal(withManifest.kinds['ordinary.db'], undefined, 'a .db extension does not infer SQLite kind');
const legacy = api.parseStorageManifest(original);
assert.equal(legacy.hasManifest, false);
assert.deepEqual(legacy.entries.map(entry => entry.path), original.map(entry => entry.path));
assert.deepEqual(legacy.kinds, {});
const v1Manifest = encoder.encode(JSON.stringify({ format: 'flatl-project-storage', version: 1, files: { 'data/binary.bin': 'indexeddb' } }));
const parsedV1 = api.parseStorageManifest(original.concat([{ path: api.STORAGE_MANIFEST_PATH, bytes: v1Manifest }]));
assert.equal(parsedV1.storage['data/binary.bin'], 'indexeddb');
assert.deepEqual(parsedV1.kinds, {}, 'version-1 manifests remain compatible and carry no inferred file kinds');
assert.throws(() => api.createStorageManifest([{ path: api.STORAGE_MANIFEST_PATH, storage: 'project' }]), /reserved/);
assert.throws(() => api.createStorageManifest([{ path: 'db.bin', storage: 'project', kind: 'sqlite' }]), /IndexedDB/);
assert.throws(() => api.parseStorageManifest([{ path: 'db.bin', bytes: new Uint8Array([1, 2, 3]) }, {
  path: api.STORAGE_MANIFEST_PATH, bytes: api.createStorageManifest([{ path: 'db.bin', storage: 'indexeddb', kind: 'sqlite' }])
}]), /invalid database header/);
const emptySqlite = api.parseStorageManifest([{ path: 'new/empty.sqlite', bytes: new Uint8Array(0) }, {
  path: api.STORAGE_MANIFEST_PATH, bytes: api.createStorageManifest([{ path: 'new/empty.sqlite', storage: 'indexeddb', kind: 'sqlite' }])
}]);
assert.equal(emptySqlite.kinds['new/empty.sqlite'], 'sqlite', 'explicit empty SQLite placeholders remain portable');
assert.throws(() => api.parseStorageManifest(original.concat([
  { path: api.STORAGE_MANIFEST_PATH, bytes: encoder.encode(JSON.stringify({
    format: 'flatl-project-storage', version: 1, files: { 'missing.bin': 'indexeddb' }
  })) }
])), /missing file/);

const corrupt = new Uint8Array(zip);
corrupt[40] ^= 0xff;
await assert.rejects(() => api.readZip(corrupt.buffer), /integrity|Invalid|Truncated/i);

console.log('PASS: project ZIP roundtrip, v1/v2 mixed-backend and SQLite manifest compatibility, SQLite header validation, path traversal rejection, CRC validation');
