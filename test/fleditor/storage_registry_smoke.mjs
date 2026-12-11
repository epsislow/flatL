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
    tx.whenActive().then(() => {
      if (tx.aborted || tx.finished) return;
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
    this.ready = Promise.resolve();
    this.releaseCompletion = null;
    this.completion = new Promise(resolve => { this.releaseCompletion = resolve; });
  }
  whenActive() { return this.ready; }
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
      this.releaseCompletion?.();
    }, 0);
  }
  scheduleComplete() {
    if (this.pending || this.finished || this.aborted) return;
    setTimeout(() => {
      if (this.pending || this.finished || this.aborted) return;
      this.finished = true;
      this.oncomplete?.();
      this.releaseCompletion?.();
    }, 0);
  }
}

class FakeDatabase {
  constructor(name) {
    this.name = name; this.version = 0; this.stores = new Map();
    this.readwriteTail = Promise.resolve();
    this.objectStoreNames = { contains: value => this.stores.has(value) };
  }
  createObjectStore(name, options) {
    const store = { keyPath: options.keyPath, records: new Map(), indexes: new Map() };
    this.stores.set(name, store);
    return {
      createIndex: (indexName, keyPath) => store.indexes.set(indexName, { keyPath })
    };
  }
  transaction(names, mode) {
    const tx = new FakeTransaction(this, names, mode);
    if (mode === 'readwrite') {
      tx.ready = this.readwriteTail;
      this.readwriteTail = tx.completion;
    }
    return tx;
  }
  close() {}
}

class FakeIndexedDB {
  constructor() { this.databases = new Map(); }
  open(name, version = 1) {
    const request = { result: null, error: null };
    setTimeout(() => {
      let db = this.databases.get(name);
      if (!db) { db = new FakeDatabase(name); this.databases.set(name, db); }
      request.result = db;
      if (db.version < version) { db.version = version; request.onupgradeneeded?.(); }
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
  crypto: { randomUUID: (() => { let n = 0; return () => 'storage-' + (++n); })(), subtle: globalThis.crypto.subtle },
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
assert.equal(storage.db.stores.get('filePayloads').records.get('project-A\0' + a.storageId).path, 'data/orders.bin', 'payload path follows rename');
assert.deepEqual(Array.from(await storage.readFile('project-A', 'data/orders.bin')), [9, 8, 7]);
assert.equal(await storage.getMetadata('project-A', 'data/orders.db'), null);

const copied = await storage.copyFile('project-A', 'data/orders.bin', 'backup/copy.any');
assert.notEqual(copied.storageId, renamed.storageId);
assert.equal(storage.db.stores.get('filePayloads').records.get('project-A\0' + copied.storageId).path, 'backup/copy.any');
await storage.writeFile('project-A', 'backup/copy.any', new Uint8Array([4, 5]));
assert.deepEqual(Array.from(await storage.readFile('project-A', 'data/orders.bin')), [9, 8, 7]);

await storage.registerProjectFile('project-A', 'ordinary/file.db');
const normal = await storage.getMetadata('project-A', 'ordinary/file.db');
assert.equal(normal.storage, 'project');
assert.equal(normal.storageId, undefined);
await assert.rejects(() => storage.writeFile('project-A', 'ordinary/file.db', new Uint8Array([1])), /project-backed/);

// Stage835: SQLite database identity is explicit metadata, never inferred from an extension.
const sqliteHeader = new Uint8Array([
  0x53, 0x51, 0x4c, 0x69, 0x74, 0x65, 0x20, 0x66,
  0x6f, 0x72, 0x6d, 0x61, 0x74, 0x20, 0x33, 0x00,
  0x01, 0x02, 0x03, 0x04
]);
const sqliteMeta = await storage.createSqliteDatabaseFile('project-A', 'databases/main.data', sqliteHeader);
assert.equal(sqliteMeta.storage, 'indexeddb');
assert.equal(sqliteMeta.kind, 'sqlite');
assert.equal((await storage.getMetadata('project-A', 'databases/main.data')).kind, 'sqlite');
assert.equal((await storage.listSqliteDatabaseFiles('project-A')).some(item => item.path === 'databases/main.data'), true);
assert.deepEqual(Array.from(await storage.readSqliteDatabaseFile('project-A', 'databases/main.data')), Array.from(sqliteHeader));
await assert.rejects(
  () => storage.createSqliteDatabaseFile('project-A', 'databases/not-sqlite.bin', new Uint8Array([1, 2, 3])),
  /invalid file header/
);
await assert.rejects(
  () => storage.writeSqliteDatabaseFile('project-A', 'databases/main.data', new Uint8Array([1, 2, 3])),
  /invalid file header/
);
const genericSqliteSuffix = await storage.createIndexedDbFile('project-A', 'databases/generic.sqlite', sqliteHeader);
assert.equal(genericSqliteSuffix.kind, undefined, 'a .sqlite suffix does not classify a generic IndexedDB payload as a database');
assert.equal((await storage.listSqliteDatabaseFiles('project-A')).some(item => item.path === 'databases/generic.sqlite'), false);
await storage.renameFile('project-A', 'databases/main.data', 'renamed/main.notdb');
const renamedSqlite = await storage.getMetadata('project-A', 'renamed/main.notdb');
assert.equal(renamedSqlite.kind, 'sqlite', 'renaming or changing extension preserves explicit SQLite kind');
assert.equal(renamedSqlite.storageId, sqliteMeta.storageId);
const sqliteCopy = await storage.copyFile('project-A', 'renamed/main.notdb', 'copies/main.bin');
assert.equal(sqliteCopy.kind, 'sqlite', 'copy preserves explicit SQLite kind');
assert.notEqual(sqliteCopy.storageId, sqliteMeta.storageId, 'SQLite copy receives an independent payload identity');
await storage.writeSqliteDatabaseFile('project-A', 'copies/main.bin', new Uint8Array([...sqliteHeader, 0xaa]));
assert.deepEqual(Array.from(await storage.readSqliteDatabaseFile('project-A', 'renamed/main.notdb')), Array.from(sqliteHeader),
  'writing a copied database does not mutate the source');
assert.equal((await storage.listSqliteDatabaseFiles('project-A')).length, 2);

const atomicExisting = await storage.createSqliteDatabaseFile('project-A', 'atomic/existing.db', sqliteHeader);
const atomicRemoved = await storage.createSqliteDatabaseFile('project-A', 'atomic/removed.db', sqliteHeader);
await assert.rejects(() => storage.commitSqliteDatabaseFiles('project-A', [
  { path: 'atomic/existing.db', bytes: new Uint8Array([1, 2, 3]) }
], ['atomic/removed.db']), /invalid file header/);
assert.equal((await storage.getMetadata('project-A', 'atomic/removed.db')).storageId, atomicRemoved.storageId,
  'pre-commit validation failure leaves scheduled deletions untouched');
assert.deepEqual(Array.from(await storage.readSqliteDatabaseFile('project-A', 'atomic/existing.db')), Array.from(sqliteHeader),
  'pre-commit validation failure preserves the previous SQLite payload');
const atomicResult = await storage.commitSqliteDatabaseFiles('project-A', [
  { path: 'atomic/existing.db', bytes: new Uint8Array([...sqliteHeader, 0x31]) },
  { path: 'atomic/new.db', bytes: new Uint8Array([...sqliteHeader, 0x32]) }
], ['atomic/removed.db']);
assert.deepEqual(atomicResult.saved, ['atomic/existing.db', 'atomic/new.db']);
assert.deepEqual(atomicResult.removed, ['atomic/removed.db']);
assert.ok(atomicResult.commitId, 'SQLite payload commit must create a durable project-index recovery journal');
const pendingSqliteCommits = await storage.listPendingSqliteDatabaseCommits('project-A');
assert.equal(pendingSqliteCommits.some(item => item.commitId === atomicResult.commitId &&
  item.savedPaths.includes('atomic/new.db') && item.removedPaths.includes('atomic/removed.db')), true);
assert.equal(await storage.acknowledgeSqliteDatabaseCommits('project-A', [atomicResult.commitId]), 1);
assert.equal((await storage.listPendingSqliteDatabaseCommits('project-A')).some(item => item.commitId === atomicResult.commitId), false,
  'successfully persisted project-index commits can be acknowledged');
assert.equal((await storage.getMetadata('project-A', 'atomic/existing.db')).storageId, atomicExisting.storageId,
  'atomic updates preserve the existing SQLite storage identity');
assert.equal((await storage.getMetadata('project-A', 'atomic/new.db')).kind, 'sqlite');
assert.equal(await storage.getMetadata('project-A', 'atomic/removed.db'), null);
assert.equal((await storage.readSqliteDatabaseFile('project-A', 'atomic/existing.db'))[20], 0x31);
await storage.deleteFiles('project-A', ['atomic/existing.db', 'atomic/new.db']);

const batchDeleteA = await storage.createSqliteDatabaseFile('project-A', 'batch/remove-a.sqlite', sqliteHeader);
const batchDeleteB = await storage.createIndexedDbFile('project-A', 'batch/remove-b.bin', new Uint8Array([3, 4]));
assert.equal(await storage.deleteFiles('project-A', ['batch/remove-a.sqlite', 'batch/remove-b.bin']), 2,
  'mixed-backend batch deletion removes metadata and payloads in one IndexedDB transaction');
assert.equal(await storage.getMetadata('project-A', 'batch/remove-a.sqlite'), null);
assert.equal(await storage.getMetadata('project-A', 'batch/remove-b.bin'), null);
assert.equal(storage.db.stores.get('filePayloads').records.has('project-A\0' + batchDeleteA.storageId), false);
assert.equal(storage.db.stores.get('filePayloads').records.has('project-A\0' + batchDeleteB.storageId), false);


const legacyPayload = storage.db.stores.get('filePayloads').records.get('project-A\0' + copied.storageId);
delete legacyPayload.path;
storage.db.stores.get('filePayloads').records.set(legacyPayload.id, legacyPayload);
assert.deepEqual(await storage.syncPayloadPaths('project-A'), { updated: 1 });
assert.equal(storage.db.stores.get('filePayloads').records.get(legacyPayload.id).path, 'backup/copy.any',
  'legacy referenced payloads backfill their path from authoritative metadata');

const b = await storage.createIndexedDbFile('project-B', 'data/orders.db', new Uint8Array([6]));
assert.notEqual(b.storageId, a.storageId);
assert.deepEqual(Array.from(await storage.readFile('project-B', 'data/orders.db')), [6]);
assert.deepEqual(Array.from(await storage.readFile('project-A', 'data/orders.bin')), [9, 8, 7]);
const portableSqliteBytes = await storage.readSqliteDatabaseFile('project-A', 'renamed/main.notdb');
const importedSqlite = await storage.createSqliteDatabaseFile('project-B', 'imports/main.db', portableSqliteBytes);
assert.notEqual(importedSqlite.storageId, renamedSqlite.storageId,
  'importing a portable SQLite database allocates a new project-local storage identity');
assert.equal(importedSqlite.kind, 'sqlite');

assert.equal(await storage.deleteFile('project-A', 'data/orders.bin'), true);
assert.equal(await storage.getMetadata('project-A', 'data/orders.bin'), null);
await storage.createIndexedDbFile('project-A', 'tmp/a.db', new Uint8Array([1]));
const cleanAudit = await storage.auditProject('project-A', [
  'ordinary/file.db', 'backup/copy.any', 'tmp/a.db', 'databases/generic.sqlite',
  'renamed/main.notdb', 'copies/main.bin'
], ['backup/copy.any', 'tmp/a.db', 'databases/generic.sqlite', 'renamed/main.notdb', 'copies/main.bin']);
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
const recoveryResult = await storage.applyRecovery('project-C', [{
  id: 'register-project-metadata', type: 'register-project-metadata', paths: ['src/legacy.fl', 'data/readme.txt']
}]);
assert.deepEqual(recoveryResult, { registered: ['src/legacy.fl', 'data/readme.txt'], count: 2 });
assert.equal((await storage.getMetadata('project-C', 'src/legacy.fl')).storage, 'project');
await assert.rejects(() => storage.applyRecovery('project-C', [{
  id: 'register-project-metadata', type: 'register-project-metadata', paths: ['src/legacy.fl']
}]), /plan is stale/);
assert.deepEqual(await storage.rollbackRecovery('project-C', recoveryResult), { removed: 2 });
assert.equal(await storage.getMetadata('project-C', 'src/legacy.fl'), null);

// Stage831: payload paths survive orphaning and support safe inspection, restore and cleanup.
const orphanBytes = new Uint8Array([0x53, 0x51, 0x4c, 0x69, 0x74, 0x65, 0x20, 0x66, 0x6f, 0x72, 0x6d, 0x61, 0x74, 0x20, 0x33, 0, 1, 2]);
const orphanId = 'orphan-stage831';
storage.db.stores.get('filePayloads').records.set('project-C\0' + orphanId, {
  id: 'project-C\0' + orphanId, projectId: 'project-C', storageId: orphanId,
  path: 'data/recovered.db', kind: 'sqlite', bytes: orphanBytes
});
const orphanList = await storage.listOrphanPayloads('project-C');
assert.equal(orphanList.length, 1);
assert.equal(orphanList[0].path, 'data/recovered.db');
assert.equal(orphanList[0].restorable, true);
assert.equal(orphanList[0].kind, 'sqlite', 'orphan listing retains explicit SQLite kind');
const orphanInfo = await storage.inspectOrphanPayload('project-C', 'project-C\0' + orphanId);
assert.equal(orphanInfo.signature, 'SQLite database');
assert.equal(orphanInfo.kind, 'sqlite', 'orphan inspection exposes explicit SQLite kind');
assert.equal(orphanInfo.size, orphanBytes.length);
assert.equal(orphanInfo.keyValid, true);
assert.match(orphanInfo.sha256, /^[a-f0-9]{64}$/);
assert.match(orphanInfo.hexPreview, /^53 51 4C 69/);
await storage.registerProjectFile('project-C', 'occupied.db');
await assert.rejects(() => storage.restoreOrphanPayload('project-C', orphanId, 'occupied.db'), /already conflicts/);
const restoredOrphan = await storage.restoreOrphanPayload('project-C', orphanId, 'data/restored.sqlite');
assert.equal(restoredOrphan.storageId, orphanId, 'restore retains original storageId');
assert.equal(restoredOrphan.kind, 'sqlite', 'orphan restore retains explicit SQLite payload kind');
assert.equal((await storage.getMetadata('project-C', 'data/restored.sqlite')).storageId, orphanId);
assert.equal((await storage.getMetadata('project-C', 'data/restored.sqlite')).kind, 'sqlite');
assert.equal((await storage.listOrphanPayloads('project-C')).length, 0, 'restored payload is no longer orphaned');
assert.deepEqual(Array.from(await storage.readFile('project-C', 'data/restored.sqlite')), Array.from(orphanBytes));
await storage.deleteFile('project-C', 'data/restored.sqlite');
const deletableId = 'orphan-delete-stage831';
storage.db.stores.get('filePayloads').records.set('project-C\0' + deletableId, {
  id: 'project-C\0' + deletableId, projectId: 'project-C', storageId: deletableId,
  path: 'old/unused.bin', bytes: new Uint8Array([7, 8, 9])
});
assert.equal(await storage.deleteOrphanPayload('project-C', 'project-C\0' + deletableId), true);
assert.equal(storage.db.stores.get('filePayloads').records.has('project-C\0' + deletableId), false);

// Stage834: overlapping recovery mutations must serialize like IndexedDB readwrite transactions.
const addOrphan = (storageId, bytes = [21, 22, 23]) => {
  const id = 'project-C\0' + storageId;
  storage.db.stores.get('filePayloads').records.set(id, {
    id, projectId: 'project-C', storageId, path: 'orphan/' + storageId + '.bin', bytes: new Uint8Array(bytes)
  });
  return id;
};

const concurrentRestoreId = 'orphan-concurrent-restore-stage834';
addOrphan(concurrentRestoreId);
const restoreRace = await Promise.allSettled([
  storage.restoreOrphanPayload('project-C', concurrentRestoreId, 'race/first.bin'),
  storage.restoreOrphanPayload('project-C', concurrentRestoreId, 'race/second.bin')
]);
assert.equal(restoreRace.filter(result => result.status === 'fulfilled').length, 1,
  'exactly one concurrent restore may claim an orphan payload');
assert.equal(restoreRace.filter(result => result.status === 'rejected').length, 1);
const winningRestorePath = restoreRace.find(result => result.status === 'fulfilled').value.path;
assert.ok(['race/first.bin', 'race/second.bin'].includes(winningRestorePath));
assert.equal((await storage.getMetadata('project-C', winningRestorePath)).storageId, concurrentRestoreId);
assert.equal((await storage.listOrphanPayloads('project-C')).some(item => item.storageId === concurrentRestoreId), false);

const restoreDeleteId = 'orphan-restore-delete-stage834';
const restoreDeletePayloadId = addOrphan(restoreDeleteId);
const restoreDeleteRace = await Promise.allSettled([
  storage.restoreOrphanPayload('project-C', restoreDeleteId, 'race/restore-delete.bin'),
  storage.deleteOrphanPayload('project-C', restoreDeletePayloadId)
]);
assert.equal(restoreDeleteRace.filter(result => result.status === 'fulfilled').length, 1,
  'restore and delete of one orphan must have a single winner');
const restoreDeleteMeta = await storage.getMetadata('project-C', 'race/restore-delete.bin');
const restoreDeletePayload = storage.db.stores.get('filePayloads').records.get(restoreDeletePayloadId);
assert.equal(!!restoreDeleteMeta, !!restoreDeletePayload,
  'restore/delete race must never leave metadata without its payload or an unreferenced payload after a winning restore');
if (restoreDeleteMeta) assert.equal(restoreDeleteMeta.storageId, restoreDeleteId);

const deleteRestoreId = 'orphan-delete-restore-stage834';
const deleteRestorePayloadId = addOrphan(deleteRestoreId);
const deleteRestoreRace = await Promise.allSettled([
  storage.deleteOrphanPayload('project-C', deleteRestorePayloadId),
  storage.restoreOrphanPayload('project-C', deleteRestoreId, 'race/delete-first.bin')
]);
assert.equal(deleteRestoreRace.filter(result => result.status === 'fulfilled').length, 1,
  'a delete that commits first must prevent a later restore from recreating the payload association');
assert.equal(await storage.getMetadata('project-C', 'race/delete-first.bin'), null);
assert.equal(storage.db.stores.get('filePayloads').records.has(deleteRestorePayloadId), false);

const doubleDeleteId = 'orphan-double-delete-stage834';
const doubleDeletePayloadId = addOrphan(doubleDeleteId);
const deleteRace = await Promise.allSettled([
  storage.deleteOrphanPayload('project-C', doubleDeletePayloadId),
  storage.deleteOrphanPayload('project-C', doubleDeletePayloadId)
]);
assert.equal(deleteRace.filter(result => result.status === 'fulfilled').length, 1,
  'exactly one concurrent orphan deletion may succeed');
assert.equal(deleteRace.filter(result => result.status === 'rejected').length, 1);
assert.equal(storage.db.stores.get('filePayloads').records.has(doubleDeletePayloadId), false);

const legacyOrphanId = 'orphan-no-path-stage831';
storage.db.stores.get('filePayloads').records.set('project-C\0' + legacyOrphanId, {
  id: 'project-C\0' + legacyOrphanId, projectId: 'project-C', storageId: legacyOrphanId,
  bytes: new Uint8Array([11, 12])
});
const legacyOrphan = (await storage.listOrphanPayloads('project-C')).find(item => item.storageId === legacyOrphanId);
assert.equal(legacyOrphan.path, '');
assert.equal(legacyOrphan.restorable, true, 'valid legacy orphan without path can be restored using a manually supplied path');
assert.ok(legacyOrphan.issues.includes('missing-or-invalid-path'));
await storage.restoreOrphanPayload('project-C', legacyOrphanId, 'manual/recovered.bin');
assert.deepEqual(Array.from(await storage.readFile('project-C', 'manual/recovered.bin')), [11, 12]);

const malformedId = 'orphan-malformed-stage831';
storage.db.stores.get('filePayloads').records.set('project-C\0' + malformedId, {
  id: 'project-C\0' + malformedId, projectId: 'project-C', storageId: malformedId,
  path: 'bad/invalid.bin', bytes: 'not bytes'
});
const malformedOrphan = (await storage.listOrphanPayloads('project-C')).find(item => item.storageId === malformedId);
assert.equal(malformedOrphan.restorable, false);
assert.ok(malformedOrphan.issues.includes('invalid-payload-bytes'));
const malformedInfo = await storage.inspectOrphanPayload('project-C', 'project-C\0' + malformedId);
assert.equal(malformedInfo.validBytes, false);
await assert.rejects(() => storage.restoreOrphanPayload('project-C', malformedId, 'bad/restored.bin'), /invalid or cannot be restored/);
assert.equal(await storage.deleteOrphanPayload('project-C', 'project-C\0' + malformedId), true,
  'malformed unreferenced payload can be deleted only through the explicit orphan-delete API');

const deleted = await storage.deleteProject('project-A');
assert.deepEqual(deleted, { metadata: 6, payloads: 6, pendingCommits: 0 });
assert.equal((await storage.getMetadata('project-B', 'data/orders.db')).storageId, b.storageId);

storage.close();
// Existing version-1 storage databases upgrade in place without losing records.
const migrationIdb = new FakeIndexedDB();
const legacyDb = new FakeDatabase('stage842-migration-test');
legacyDb.version = 1;
const legacyMeta = legacyDb.createObjectStore('fileMetadata', { keyPath: 'id' });
legacyMeta.createIndex('byProject', 'projectId', { unique: false });
const legacyPayloadStore = legacyDb.createObjectStore('filePayloads', { keyPath: 'id' });
legacyPayloadStore.createIndex('byProject', 'projectId', { unique: false });
legacyPayloadStore.createIndex('byStorageId', ['projectId', 'storageId'], { unique: true });
legacyDb.stores.get('fileMetadata').records.set('migration-project\0legacy.txt', {
  id: 'migration-project\0legacy.txt', projectId: 'migration-project', path: 'legacy.txt',
  storage: 'indexeddb', storageId: 'legacy-storage'
});
legacyDb.stores.get('filePayloads').records.set('migration-project\0legacy-storage', {
  id: 'migration-project\0legacy-storage', projectId: 'migration-project',
  storageId: 'legacy-storage', path: 'legacy.txt', bytes: new Uint8Array([7, 8, 9])
});
migrationIdb.databases.set('stage842-migration-test', legacyDb);
const upgradedStorage = new api.IndexedDbFileStorage({
  indexedDB: migrationIdb, version: 2, databaseName: 'stage842-migration-test',
  crypto: { randomUUID: () => 'upgraded-id', subtle: globalThis.crypto.subtle }
});
await upgradedStorage.open();
assert.deepEqual(Array.from(await upgradedStorage.readFile('migration-project', 'legacy.txt')), [7, 8, 9],
  'version-1 IndexedDB payloads survive the Stage842 journal-store migration');
assert.ok(upgradedStorage.db.objectStoreNames.contains('sqliteProjectCommits'));

console.log('PASS: Stage837 transactional mixed-backend batch deletion and imported SQLite identity + Stage835 explicit SQLite IndexedDB asset metadata plus Stage834 serialized concurrent orphan restore/delete races and Stage831 payload path synchronization and orphan inspect/restore/delete plus Stage830 transactional recovery, Stage829 audit and Stage824 registry create/read/write/rename/copy/delete and project isolation');
