#!/usr/bin/env node
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../..');
const context = vm.createContext({
  console, Uint8Array, ArrayBuffer, TextEncoder, TextDecoder, btoa, atob, Map, Set, Promise,
  Math, JSON, Object, String, Error, TypeError, RegExp, Date,
  localStorage: {
    values: new Map(),
    getItem(key) { return this.values.has(key) ? this.values.get(key) : null; },
    setItem(key, value) { this.values.set(key, String(value)); },
    removeItem(key) { this.values.delete(key); }
  }
});
context.window = context;
for (const file of ['fleditor-storage.js', 'fleditor-project.js', 'fleditor-project-storage.js']) {
  vm.runInContext(fs.readFileSync(path.join(repo, 'docs/fleditor_site/js', file), 'utf8'), context, { filename: file });
}
const P = context.FleditorProject;
const S = context.FleditorProjectStorage;
const project = P.defaultProject();
const records = new Map();
const payloads = new Map();
const storage = {
  async open() {},
  async getMetadata(pid, filePath) { return records.get(pid + '\0' + filePath) || null; },
  async registerProjectFile(pid, filePath) {
    const value = { projectId: pid, path: filePath, storage: 'project' };
    records.set(pid + '\0' + filePath, value); return value;
  },
  async createIndexedDbFile(pid, filePath, bytes) {
    const value = { projectId: pid, path: filePath, storage: 'indexeddb', storageId: 'id-' + filePath };
    records.set(pid + '\0' + filePath, value); payloads.set(pid + '\0' + filePath, new Uint8Array(bytes)); return value;
  },
  async readFile(pid, filePath) { return new Uint8Array(payloads.get(pid + '\0' + filePath)); },
  async writeFile(pid, filePath, bytes) { payloads.set(pid + '\0' + filePath, new Uint8Array(bytes)); },
  async renameFile(pid, oldPath, newPath) {
    const oldKey = pid + '\0' + oldPath; const value = records.get(oldKey);
    if (!value) throw new Error('missing');
    records.delete(oldKey); const next = { ...value, path: newPath };
    records.set(pid + '\0' + newPath, next);
    if (value.storage === 'indexeddb') { const bytes = payloads.get(oldKey); payloads.delete(oldKey); payloads.set(pid + '\0' + newPath, bytes); }
    return next;
  },
  async copyFile(pid, oldPath, newPath) {
    const source = records.get(pid + '\0' + oldPath);
    const bytes = payloads.get(pid + '\0' + oldPath);
    return this.createIndexedDbFile(pid, newPath, bytes);
  },
  async deleteFile(pid, filePath) {
    const key = pid + '\0' + filePath; const existed = records.delete(key); payloads.delete(key); return existed;
  },
  async listMetadata(pid) { return [...records.values()].filter(item => item.projectId === pid); }
};

await P.ensureStorageMetadata(project, storage);
assert.ok((await S.listFiles(project, storage)).includes(P.DEFAULT_MAIN));
assert.equal((await S.readFile(project, storage, P.DEFAULT_MAIN)), P.DEFAULT_SOURCE);
await S.writeFile(project, storage, P.DEFAULT_MAIN, '#main\n  UPDATED\n');
assert.match(await S.readFile(project, storage, P.DEFAULT_MAIN), /UPDATED/);

await S.createFile(project, storage, 'assets/data.bin', 'hello bytes', 'indexeddb');
assert.equal(Object.hasOwn(project.files, 'assets/data.bin'), false, 'IndexedDB payload must not enter local project.files');
assert.equal(await S.readFile(project, storage, 'assets/data.bin'), 'hello bytes');
await S.writeFile(project, storage, 'assets/data.bin', 'updated bytes');
assert.equal(await S.readFile(project, storage, 'assets/data.bin'), 'updated bytes');
const binaryValue = P.bytesToProjectValueBinary(new Uint8Array([0, 255, 1, 128]));
await S.createFile(project, storage, 'assets/raw.bin', binaryValue, 'indexeddb');
assert.deepEqual(Array.from(P.binaryProjectValueToBytes(await S.readFile(project, storage, 'assets/raw.bin'))), [0, 255, 1, 128]);

const originalMeta = await storage.getMetadata(project.projectId, 'assets/data.bin');
await S.copyFile(project, storage, 'assets/data.bin', 'assets/copy.bin');
const copiedMeta = await storage.getMetadata(project.projectId, 'assets/copy.bin');
assert.notEqual(copiedMeta.storageId, originalMeta.storageId, 'IndexedDB copy must have an independent identity');
assert.equal(await S.readFile(project, storage, 'assets/copy.bin'), 'updated bytes');
await S.renameFile(project, storage, 'assets/copy.bin', 'assets/renamed.bin');
assert.equal(await S.readFile(project, storage, 'assets/renamed.bin'), 'updated bytes');
assert.equal((await storage.getMetadata(project.projectId, 'assets/renamed.bin')).storageId, copiedMeta.storageId,
  'rename must preserve storageId');
assert.equal(await S.deleteFile(project, storage, 'assets/renamed.bin'), true);
assert.equal(await storage.getMetadata(project.projectId, 'assets/renamed.bin'), null);

await S.createFile(project, storage, 'src/extra.fl', '#main\n  OK\n', 'project');
await S.copyFile(project, storage, 'src/extra.fl', 'src/extra-copy.fl');
assert.equal(await S.readFile(project, storage, 'src/extra-copy.fl'), '#main\n  OK\n');
await S.renameFile(project, storage, 'src/extra-copy.fl', 'src/final.fl');
assert.equal(await S.readFile(project, storage, 'src/final.fl'), '#main\n  OK\n');
assert.equal(await S.deleteFile(project, storage, 'src/final.fl'), true);

// Verify IndexedDB-backed files are hydrated into WASM MEMFS and runtime writes
// are routed back to IndexedDB instead of being persisted in project.files.
const nodes = new Map();
const FS = {
  mkdirTree(dir) {
    const parts = dir.split('/').filter(Boolean);
    let current = '';
    for (const part of parts) {
      current += '/' + part;
      if (!nodes.has(current)) nodes.set(current, { dir: true });
    }
  },
  rmTree(root) { for (const key of [...nodes.keys()]) if (key === root || key.startsWith(root + '/')) nodes.delete(key); },
  writeFile(filePath, data) {
    const slash = filePath.lastIndexOf('/');
    if (slash > 0) this.mkdirTree(filePath.slice(0, slash));
    nodes.set(filePath, { dir: false, bytes: typeof data === 'string' ? new TextEncoder().encode(data) : new Uint8Array(data) });
  },
  readFile(filePath) { return new Uint8Array(nodes.get(filePath).bytes); },
  readdir(dir) {
    const prefix = dir.endsWith('/') ? dir : dir + '/';
    const names = new Set(['.', '..']);
    for (const key of nodes.keys()) {
      if (!key.startsWith(prefix)) continue;
      const rest = key.slice(prefix.length);
      if (rest && !rest.includes('/')) names.add(rest);
      else if (rest.includes('/')) names.add(rest.split('/')[0]);
    }
    return [...names];
  },
  stat(filePath) { const node = nodes.get(filePath); if (!node) throw new Error('ENOENT'); return { mode: node.dir ? 0x4000 : 0x8000 }; },
  isDir(mode) { return (mode & 0x4000) === 0x4000; }
};
const Module = { FS };
const syncResult = await S.syncToMemfs(Module, project, storage);
assert.ok(syncResult.indexeddb >= 1);
assert.equal(new TextDecoder().decode(FS.readFile('/fleditor/assets/data.bin')), 'updated bytes');
const beforeRuntime = P.snapshotMemfsBytes(Module);
FS.writeFile('/fleditor/assets/data.bin', 'runtime changed');
const runtimeReport = await S.syncMemfsChangesToStorage(Module, project, storage, beforeRuntime);
assert.ok(runtimeReport.some(item => item.path === 'assets/data.bin'));
assert.equal(await S.readFile(project, storage, 'assets/data.bin'), 'runtime changed');
assert.equal(Object.hasOwn(project.files, 'assets/data.bin'), false, 'runtime changes must not leak into project.files');

await assert.rejects(S.readFile(project, storage, '../escape'), /Storage path|non-empty|Invalid/);
console.log('PASS: Stage826 storage-aware project read/write/create/copy/rename/delete and backend isolation');
