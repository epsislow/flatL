#!/usr/bin/env node
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../..');
const source = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor-storage.js'), 'utf8');

class FakeRequest {
  constructor(tx, operation) {
    this.result = undefined;
    this.error = null;
    tx.pending++;
    queueMicrotask(() => {
      try {
        this.result = operation();
        this.onsuccess?.();
      } catch (error) {
        this.error = error;
        this.onerror?.();
        tx.abort(error);
      } finally {
        tx.pending--;
        tx.scheduleComplete();
      }
    });
  }
}

class FakeStore {
  constructor(tx, store) { this.tx = tx; this.store = store; }
  get(key) {
    return new FakeRequest(this.tx, () => this.store.records.get(key));
  }
  put(record) {
    return new FakeRequest(this.tx, () => {
      this.store.records.set(record[this.store.keyPath], structuredClone(record));
      return record[this.store.keyPath];
    });
  }
  delete(key) {
    return new FakeRequest(this.tx, () => this.store.records.delete(key));
  }
  index(name) {
    const index = this.store.indexes.get(name);
    if (!index) throw new Error('Unknown index: ' + name);
    return {
      getAll: value => new FakeRequest(this.tx, () =>
        Array.from(this.store.records.values())
          .filter(record => record[index.keyPath] === value)
          .map(record => structuredClone(record)))
    };
  }
}

class FakeTransaction {
  constructor(db, names, mode) {
    this.db = db; this.names = Array.isArray(names) ? names : [names];
    this.mode = mode; this.pending = 0; this.finished = false; this.aborted = false;
  }
  objectStore(name) {
    if (!this.names.includes(name)) throw new Error('Store not in transaction: ' + name);
    return new FakeStore(this, this.db.stores.get(name));
  }
  abort(error) {
    if (this.finished) return;
    this.aborted = true; this.error = error || new Error('Transaction aborted.');
    setTimeout(() => {
      if (this.finished) return;
      this.finished = true;
      this.onabort?.();
    }, 0);
  }
  scheduleComplete() {
    if (this.pending || this.finished || this.aborted) return;
    setTimeout(() => {
      if (this.pending || this.finished || this.aborted) return;
      this.finished = true;
      this.oncomplete?.();
    }, 0);
  }
}

class FakeDatabase {
  constructor(name) {
    this.name = name; this.stores = new Map();
    this.objectStoreNames = { contains: value => this.stores.has(value) };
  }
  createObjectStore(name, options) {
    const store = { keyPath: options.keyPath, records: new Map(), indexes: new Map() };
    this.stores.set(name, store);
    return {
      createIndex: (indexName, keyPath) => store.indexes.set(indexName, { keyPath })
    };
  }
  transaction(names, mode) { return new FakeTransaction(this, names, mode); }
  close() {}
}

class FakeIndexedDB {
  constructor() { this.databases = new Map(); }
  open(name) {
    const request = { result: null, error: null };
    setTimeout(() => {
      let db = this.databases.get(name);
      const isNew = !db;
      if (!db) { db = new FakeDatabase(name); this.databases.set(name, db); }
      request.result = db;
      if (isNew) request.onupgradeneeded?.();
      request.onsuccess?.();
    }, 0);
    return request;
  }
}

vm.runInThisContext(source, { filename: 'fleditor-storage.js' });
const api = globalThis.FleditorStorage;
assert.ok(api, 'storage API should be exposed');
assert.equal(api.normalizePath('a\\b/./c'), 'a/b/c');
assert.throws(() => api.normalizePath('../escape'), /cannot contain/);
assert.throws(() => api.normalizeMetadata('p', 'x', { storage: 'indexeddb' }), /storageId/);

const storage = new api.IndexedDbFileStorage({
  indexedDB: new FakeIndexedDB(),
  crypto: { randomUUID: (() => { let n = 0; return () => 'storage-' + (++n); })() },
  databaseName: 'stage824-test'
});
await storage.open();

const original = new Uint8Array([0, 1, 2, 127, 128, 255]);
const a = await storage.createIndexedDbFile('project-A', 'data/orders.db', original);
assert.equal(a.storage, 'indexeddb');
assert.ok(a.storageId);
assert.equal((await storage.getMetadata('project-A', 'data/orders.db')).storageId, a.storageId);
assert.equal(await storage.getMetadata('project-B', 'data/orders.db'), null);
assert.deepEqual(Array.from(await storage.readFile('project-A', 'data/orders.db')), Array.from(original));

await storage.writeFile('project-A', 'data/orders.db', new Uint8Array([9, 8, 7]));
assert.deepEqual(Array.from(await storage.readFile('project-A', 'data/orders.db')), [9, 8, 7]);

await storage.renameFile('project-A', 'data/orders.db', 'data/orders.bin');
const renamed = await storage.getMetadata('project-A', 'data/orders.bin');
assert.equal(renamed.storageId, a.storageId);
assert.equal(renamed.storage, 'indexeddb');
assert.deepEqual(Array.from(await storage.readFile('project-A', 'data/orders.bin')), [9, 8, 7]);
assert.equal(await storage.getMetadata('project-A', 'data/orders.db'), null);

const copied = await storage.copyFile('project-A', 'data/orders.bin', 'backup/copy.any');
assert.notEqual(copied.storageId, renamed.storageId);
await storage.writeFile('project-A', 'backup/copy.any', new Uint8Array([4, 5]));
assert.deepEqual(Array.from(await storage.readFile('project-A', 'data/orders.bin')), [9, 8, 7]);

await storage.registerProjectFile('project-A', 'ordinary/file.db');
const normal = await storage.getMetadata('project-A', 'ordinary/file.db');
assert.equal(normal.storage, 'project');
assert.equal(normal.storageId, undefined);
await assert.rejects(() => storage.writeFile('project-A', 'ordinary/file.db', new Uint8Array([1])), /project-backed/);

const b = await storage.createIndexedDbFile('project-B', 'data/orders.db', new Uint8Array([6]));
assert.notEqual(b.storageId, a.storageId);
assert.deepEqual(Array.from(await storage.readFile('project-B', 'data/orders.db')), [6]);
assert.deepEqual(Array.from(await storage.readFile('project-A', 'data/orders.bin')), [9, 8, 7]);

assert.equal(await storage.deleteFile('project-A', 'data/orders.bin'), true);
assert.equal(await storage.getMetadata('project-A', 'data/orders.bin'), null);
await storage.createIndexedDbFile('project-A', 'tmp/a.db', new Uint8Array([1]));
const cleanAudit = await storage.auditProject('project-A', ['ordinary/file.db', 'backup/copy.any', 'tmp/a.db'],
  ['backup/copy.any', 'tmp/a.db']);
assert.equal(cleanAudit.ok, true, 'a consistent project should pass the storage audit');
assert.equal(cleanAudit.issueCount, 0);
const tmpMeta = await storage.getMetadata('project-A', 'tmp/a.db');
storage.db.stores.get('filePayloads').records.delete('project-A\0' + tmpMeta.storageId);
storage.db.stores.get('filePayloads').records.set('project-A\0orphan-payload', {
  id: 'project-A\0orphan-payload', projectId: 'project-A', storageId: 'orphan-payload', bytes: new Uint8Array([7])
});
storage.db.stores.get('filePayloads').records.set('project-A\0bad-key', {
  id: 'wrong-key', projectId: 'project-A', storageId: 'bad-key', bytes: new Uint8Array([8])
});
const brokenAudit = await storage.auditProject('project-A', ['lost-project.fl', 'backup/copy.any'],
  ['backup/copy.any', 'tmp/a.db', 'stale-idb.bin']);
assert.equal(brokenAudit.ok, false);
assert.equal(brokenAudit.missingIndexedDbPayloads.some(item => item.path === 'tmp/a.db'), true);
assert.equal(brokenAudit.orphanIndexedDbPayloads.some(item => item.storageId === 'orphan-payload'), true);
assert.equal(brokenAudit.invalidPayloads.some(item => item.reason === 'payload-key-mismatch'), true);
assert.equal(brokenAudit.projectFilesMissingMetadata.includes('lost-project.fl'), true);
assert.equal(brokenAudit.projectMetadataMissingFiles.includes('ordinary/file.db'), true);
assert.equal(brokenAudit.indexedDbPathMismatches.some(item => item.path === 'stale-idb.bin'), true);
const deleted = await storage.deleteProject('project-A');
assert.deepEqual(deleted, { metadata: 3, payloads: 3 });
assert.equal((await storage.getMetadata('project-B', 'data/orders.db')).storageId, b.storageId);

storage.close();
console.log('PASS: Stage829 storage consistency audit plus Stage824 registry create/read/write/rename/copy/delete and project isolation');
