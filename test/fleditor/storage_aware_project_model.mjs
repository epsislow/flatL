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
  async createIndexedDbFile(pid, filePath, bytes, options) {
    const value = { projectId: pid, path: filePath, storage: 'indexeddb', storageId: 'id-' + filePath, ...(options && options.kind ? { kind: options.kind } : {}) };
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
    return this.createIndexedDbFile(pid, newPath, bytes, source.kind === 'sqlite' ? { kind: 'sqlite' } : undefined);
  },
  async deleteFile(pid, filePath) {
    const key = pid + '\0' + filePath; const existed = records.delete(key); payloads.delete(key); return existed;
  },
  async deleteFiles(pid, filePaths) {
    let removed = 0;
    for (const filePath of filePaths) if (await this.deleteFile(pid, filePath)) removed++;
    return removed;
  },
  async createSqliteDatabaseFile(pid, filePath, bytes) { return this.createIndexedDbFile(pid, filePath, bytes, { kind: 'sqlite' }); },
  async readSqliteDatabaseFile(pid, filePath) {
    const meta = records.get(pid + '\0' + filePath);
    if (!meta || meta.kind !== 'sqlite') throw new Error('not sqlite');
    return this.readFile(pid, filePath);
  },
  async writeSqliteDatabaseFile(pid, filePath, bytes) {
    const meta = records.get(pid + '\0' + filePath);
    if (!meta || meta.kind !== 'sqlite') throw new Error('not sqlite');
    return this.writeFile(pid, filePath, bytes);
  },
  async listSqliteDatabaseFiles(pid) { return [...records.values()].filter(item => item.projectId === pid && item.kind === 'sqlite'); },
  async listMetadata(pid) { return [...records.values()].filter(item => item.projectId === pid); },
  async auditProject(pid, files, indexedPaths) { return { projectId: pid, files: files.slice(), indexedPaths: indexedPaths.slice(), ok: true, issueCount: 0 }; }
};

await P.ensureStorageMetadata(project, storage);
assert.ok((await S.listFiles(project, storage)).includes(P.DEFAULT_MAIN));
assert.equal((await S.readFile(project, storage, P.DEFAULT_MAIN)), P.DEFAULT_SOURCE);
await S.writeFile(project, storage, P.DEFAULT_MAIN, '#main\n  UPDATED\n');
assert.match(await S.readFile(project, storage, P.DEFAULT_MAIN), /UPDATED/);

await S.createFile(project, storage, 'assets/data.bin', 'hello bytes', 'indexeddb');
assert.equal(Object.hasOwn(project.files, 'assets/data.bin'), true, 'new IndexedDB files are cached for synchronous editor/tree consumers');
project.openPath = 'assets/data.bin';
await S.persistProject(project, storage);
const persistedRecord = JSON.parse(context.localStorage.getItem(P.PROJECT_KEY));
assert.ok(persistedRecord.indexedDbPaths.includes('assets/data.bin'));
assert.equal(Object.hasOwn(persistedRecord.files, 'assets/data.bin'), false, 'IndexedDB payload must not be duplicated into localStorage project JSON');
const reloadedProject = P.loadProject();
assert.equal(reloadedProject.openPath, 'assets/data.bin', 'an IndexedDB-backed openPath must survive reload before hydration');
assert.equal(Object.hasOwn(reloadedProject.files, 'assets/data.bin'), false);
const hydration = await S.hydrateIndexedDbFiles(reloadedProject, storage);
assert.equal(hydration.hydrated, 1);
assert.equal(await S.readFile(reloadedProject, storage, 'assets/data.bin'), 'hello bytes');
assert.equal(await S.readFile(project, storage, 'assets/data.bin'), 'hello bytes');
await S.writeFile(project, storage, 'assets/data.bin', 'updated bytes');
assert.equal(await S.readFile(project, storage, 'assets/data.bin'), 'updated bytes');
const binaryValue = P.bytesToProjectValueBinary(new Uint8Array([0, 255, 1, 128]));
await S.createFile(project, storage, 'assets/raw.bin', binaryValue, 'indexeddb');
assert.deepEqual(Array.from(P.binaryProjectValueToBytes(await S.readFile(project, storage, 'assets/raw.bin'))), [0, 255, 1, 128]);

const audit = await S.auditProject(project, storage);
assert.equal(audit.ok, true);
assert.equal(audit.projectId, project.projectId);
assert.ok(audit.indexedPaths.includes('assets/data.bin'));
const rawIndexedDbExport = await S.readArchiveBytes(project, storage, 'assets/data.bin');
assert.equal(new TextDecoder().decode(rawIndexedDbExport), 'updated bytes', 'archive export reads original IndexedDB payload bytes');
const rawBinaryExport = await S.readArchiveBytes(project, storage, 'assets/raw.bin');
assert.deepEqual(Array.from(rawBinaryExport), [0, 255, 1, 128], 'archive export preserves binary IndexedDB bytes');
const rawProjectExport = await S.readArchiveBytes(project, storage, P.DEFAULT_MAIN);
assert.match(new TextDecoder().decode(rawProjectExport), /UPDATED/);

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
await S.copyFile(project, storage, 'assets/data.bin', 'assets/runtime-copy.bin');
assert.equal(await S.readFile(project, storage, 'assets/runtime-copy.bin'), 'runtime changed');
assert.equal(Object.hasOwn(project.files, 'assets/runtime-copy.bin'), true, 'copy must populate the editor cache');
await S.renameFile(project, storage, 'assets/runtime-copy.bin', 'assets/runtime-renamed.bin');
assert.equal(await S.readFile(project, storage, 'assets/runtime-renamed.bin'), 'runtime changed');
assert.equal(Object.hasOwn(project.files, 'assets/runtime-copy.bin'), false);
assert.equal(Object.hasOwn(project.files, 'assets/runtime-renamed.bin'), true);
await S.deleteFile(project, storage, 'assets/runtime-renamed.bin');
await S.createFile(project, storage, 'folder/idb.bin', 'idb payload', 'indexeddb');
await S.createFile(project, storage, 'folder/project.fl', '#main\n  OK\n', 'project');
assert.equal(await S.deleteFiles(project, storage, ['folder/idb.bin', 'folder/project.fl']), 2);
assert.equal(await storage.getMetadata(project.projectId, 'folder/idb.bin'), null);
assert.equal(Object.hasOwn(project.files, 'folder/project.fl'), false);
assert.equal(Object.hasOwn(project.files, 'assets/data.bin'), true, 'hydrated IndexedDB files remain available as an editor cache');
await S.persistProject(project, storage);
const afterRuntimePersist = JSON.parse(context.localStorage.getItem(P.PROJECT_KEY));
assert.equal(Object.hasOwn(afterRuntimePersist.files, 'assets/data.bin'), false, 'runtime-updated IndexedDB bytes stay out of localStorage');

await assert.rejects(S.readFile(project, storage, '../escape'), /Storage path|non-empty|Invalid/);
const finalReload = P.loadProject();
assert.equal(finalReload.openPath, 'assets/data.bin');
assert.equal(Object.hasOwn(finalReload.files, 'assets/data.bin'), false);
await S.hydrateIndexedDbFiles(finalReload, storage);
assert.equal(await S.readFile(finalReload, storage, 'assets/data.bin'), 'runtime changed');
// Stage830 recovery preview/apply: metadata is registered only for existing
// project-backed values, valid IndexedDB bytes hydrate the cache, and the
// project's indexedDbPaths index is synchronized from metadata.
const recoveryProject = {
  projectId: 'recovery-project', openPath: 'legacy.txt',
  files: { 'legacy.txt': 'legacy project bytes' }, indexedDbPaths: [], dirs: []
};
const recoveryRecords = new Map([
  ['recovery-project\0binary/data.bin', { projectId: 'recovery-project', path: 'binary/data.bin', storage: 'indexeddb', storageId: 'recovery-id' }]
]);
const recoveryPayloads = new Map([['recovery-project\0binary/data.bin', new Uint8Array([65, 66, 67])]]);
const recoveryStorage = {
  async open() {},
  async listMetadata(pid) { return [...recoveryRecords.values()].filter(item => item.projectId === pid); },
  async getMetadata(pid, filePath) { return recoveryRecords.get(pid + '\0' + filePath) || null; },
  async registerProjectFile(pid, filePath) {
    const value = { projectId: pid, path: filePath, storage: 'project' };
    recoveryRecords.set(pid + '\0' + filePath, value); return value;
  },
  async applyRecovery(pid, actions) {
    const registered = [];
    for (const action of actions) for (const filePath of action.paths) {
      const key = pid + '\0' + filePath;
      if (recoveryRecords.has(key)) throw new Error('Recovery plan is stale');
      recoveryRecords.set(key, { projectId: pid, path: filePath, storage: 'project' });
      registered.push(filePath);
    }
    return { registered, count: registered.length };
  },
  async rollbackRecovery(pid, token) {
    let removed = 0;
    for (const filePath of token.registered || []) {
      if (recoveryRecords.delete(pid + '\0' + filePath)) removed++;
    }
    return { removed };
  },
  async readFile(pid, filePath) {
    const bytes = recoveryPayloads.get(pid + '\0' + filePath);
    if (!bytes) throw new Error('missing payload');
    return new Uint8Array(bytes);
  },
  async auditProject(pid, files, indexedPaths) {
    const recordsForProject = [...recoveryRecords.values()].filter(item => item.projectId === pid);
    const metadataPaths = new Set(recordsForProject.map(item => item.path));
    const indexedMetadata = recordsForProject.filter(item => item.storage === 'indexeddb');
    const missingPayloads = indexedMetadata.filter(item => !recoveryPayloads.has(pid + '\0' + item.path))
      .map(item => ({ path: item.path, storageId: item.storageId }));
    return {
      projectId: pid, checked: { metadata: recordsForProject.length, payloads: recoveryPayloads.size, projectFiles: files.length, indexedDbPaths: indexedPaths.length },
      projectFilesMissingMetadata: files.filter(filePath => !metadataPaths.has(filePath)),
      indexedDbCacheMissing: indexedMetadata.filter(item => !files.includes(item.path)).map(item => item.path),
      missingIndexedDbPayloads: missingPayloads,
      projectMetadataMissingFiles: recordsForProject.filter(item => item.storage === 'project' && !files.includes(item.path)).map(item => item.path),
      orphanIndexedDbPayloads: [], invalidMetadata: [], invalidPayloads: [],
      indexedDbPathMismatches: indexedMetadata.filter(item => !indexedPaths.includes(item.path)).map(item => ({ path: item.path, expected: 'indexeddb', listed: 'project-or-unlisted' })),
      ok: false, issueCount: 0
    };
  }
};
const recoveryPlan = await S.createRecoveryPlan(recoveryProject, recoveryStorage);
assert.deepEqual(Array.from(recoveryPlan.actions, action => action.id), [
  'register-project-metadata', 'hydrate-indexeddb-cache', 'sync-indexeddb-paths'
]);
const recoveryApplied = await S.applyRecoveryPlan(recoveryProject, recoveryStorage, recoveryPlan,
  recoveryPlan.actions.map(action => action.id));
assert.equal(recoveryApplied.registered, 1);
assert.equal(recoveryApplied.hydrated, 1);
assert.equal(recoveryProject.files['binary/data.bin'], 'ABC');
const recoveryPersisted = JSON.parse(context.localStorage.getItem(P.PROJECT_KEY));
assert.equal(Object.hasOwn(recoveryPersisted.files, 'binary/data.bin'), false, 'recovery must not duplicate IndexedDB cache bytes into localStorage');
assert.equal(recoveryPersisted.files['legacy.txt'], 'legacy project bytes');
assert.deepEqual(Array.from(recoveryProject.indexedDbPaths), ['binary/data.bin']);
assert.equal((await recoveryStorage.getMetadata('recovery-project', 'legacy.txt')).storage, 'project');
const stalePlan = await S.createRecoveryPlan(recoveryProject, recoveryStorage);
assert.equal(stalePlan.applicable, false, 'a successful recovery should leave no applicable safe actions');

const rollbackProject = { projectId: 'rollback-project', openPath: 'rollback.txt',
  files: { 'rollback.txt': 'keep me' }, indexedDbPaths: [], dirs: [] };
const rollbackPlan = await S.createRecoveryPlan(rollbackProject, recoveryStorage);
const originalSaveProject = P.saveProject;
P.saveProject = () => { throw new Error('simulated localStorage failure'); };
await assert.rejects(() => S.applyRecoveryPlan(rollbackProject, recoveryStorage, rollbackPlan,
  rollbackPlan.actions.map(action => action.id)), /simulated localStorage failure/);
P.saveProject = originalSaveProject;
assert.equal(await recoveryStorage.getMetadata('rollback-project', 'rollback.txt'), null,
  'failed project persistence must roll back metadata created by recovery');
assert.equal(rollbackProject.files['rollback.txt'], 'keep me');

// Stage831: facade restores an orphan into an explicitly chosen path without changing storage identity.
const orphanProject = { projectId: 'orphan-project', openPath: 'main.fl', files: { 'main.fl': '#main\n  OK\n' }, indexedDbPaths: ['legacy/indexed.bin'], dirs: ['existing-dir'] };
const orphanBytes = new Uint8Array([0, 1, 2, 255]);
let orphanReferenced = false;
const orphanStorage = {
  async open() {},
  async listOrphanPayloads() { return orphanReferenced ? [] : [{ payloadId: 'orphan-project\0orphan-id', storageId: 'orphan-id', path: 'old/location.bin', size: 4, restorable: true, issues: [] }]; },
  async inspectOrphanPayload() { return { payloadId: 'orphan-project\0orphan-id', storageId: 'orphan-id', path: 'old/location.bin', size: 4, validBytes: true, bytes: orphanBytes }; },
  async getMetadata(pid, filePath) {
    if (orphanReferenced && filePath === 'recovered/new.bin') return { projectId: pid, path: filePath, storage: 'indexeddb', storageId: 'orphan-id' };
    if (filePath === 'main.fl') return { projectId: pid, path: filePath, storage: 'project' };
    return null;
  },
  async registerProjectFile(pid, filePath) { return { projectId: pid, path: filePath, storage: 'project' }; },
  async restoreOrphanPayload(pid, storageId, destinationPath) {
    if (orphanReferenced) throw new Error('not orphaned');
    orphanReferenced = true;
    return { projectId: pid, path: destinationPath, storage: 'indexeddb', storageId, previousPath: 'old/location.bin' };
  },
  async readFile() { return new Uint8Array(orphanBytes); },
  async listMetadata(pid) { return orphanReferenced ? [{ projectId: pid, path: 'recovered/new.bin', storage: 'indexeddb', storageId: 'orphan-id' }] : []; },
  async detachRestoredOrphan() { orphanReferenced = false; }
};
assert.equal((await S.listOrphanPayloads(orphanProject, orphanStorage)).length, 1);
await assert.rejects(() => S.restoreOrphanPayload(orphanProject, orphanStorage, 'orphan-id', 'main.fl'), /project file or directory already conflicts/);
const saveBeforeOrphanRestore = P.saveProject;
P.saveProject = () => { throw new Error('simulated restore persistence failure'); };
await assert.rejects(() => S.restoreOrphanPayload(orphanProject, orphanStorage, 'orphan-id', 'recovered/new.bin'), /simulated restore persistence failure/);
P.saveProject = saveBeforeOrphanRestore;
assert.equal(orphanReferenced, false, 'failed project persistence detaches metadata but keeps orphan payload');
assert.equal(Object.hasOwn(orphanProject.files, 'recovered/new.bin'), false);
assert.deepEqual(orphanProject.indexedDbPaths, ['legacy/indexed.bin'], 'failed restore restores the exact prior IndexedDB path index');
assert.deepEqual(orphanProject.dirs, ['existing-dir'], 'failed restore removes parent directories created during the attempt');
assert.deepEqual(Object.keys(orphanProject.files).sort(), ['main.fl'], 'failed restore leaves the project file map unchanged');
const orphanRestored = await S.restoreOrphanPayload(orphanProject, orphanStorage, 'orphan-id', 'recovered/new.bin');
assert.equal(orphanRestored.storageId, 'orphan-id');
assert.equal(orphanReferenced, true);
assert.ok(Object.hasOwn(orphanProject.files, 'recovered/new.bin'));
assert.deepEqual(Array.from(orphanProject.indexedDbPaths), ['recovered/new.bin']);
const orphanPersisted = JSON.parse(context.localStorage.getItem(P.PROJECT_KEY));
assert.equal(Object.hasOwn(orphanPersisted.files, 'recovered/new.bin'), false, 'restored IndexedDB bytes stay out of localStorage project payload');


// Stage836: SQLite project assets must not enter the generic Base64 project MEMFS snapshot.
const sqlitePath = 'data/catalog.asset';
records.set(project.projectId + '\0' + sqlitePath, {
  projectId: project.projectId, path: sqlitePath, storage: 'indexeddb',
  storageId: 'sqlite-catalog', kind: 'sqlite'
});
payloads.set(project.projectId + '\0' + sqlitePath, new Uint8Array([83, 81, 76]));
project.files[sqlitePath] = '';
project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(sqlitePath)));
const sqliteStubProject = { projectId: project.projectId, files: {}, dirs: [] };
await S.hydrateIndexedDbFiles(sqliteStubProject, storage);
assert.equal(P.isBinaryProjectFile(sqlitePath, sqliteStubProject.files[sqlitePath]), true,
  'SQLite project entries use a lightweight binary editor stub');
assert.equal(P.binaryProjectValueToBytes(sqliteStubProject.files[sqlitePath]).length, 0,
  'SQLite payload bytes must not be hydrated into project.files');
let memfsInputPaths = [];
const originalSyncToMemfs = P.syncToMemfs;
P.syncToMemfs = (_module, files) => { memfsInputPaths = Object.keys(files); };
await S.syncToMemfs({}, project, storage);
P.syncToMemfs = originalSyncToMemfs;
assert.equal(memfsInputPaths.includes(sqlitePath), false,
  'SQLite database assets must be excluded from generic project MEMFS synchronization');
const sqliteArchiveBytes = await S.readArchiveBytes(project, storage, sqlitePath);
assert.deepEqual(Array.from(sqliteArchiveBytes), [83, 81, 76],
  'project archive reads must use the actual IndexedDB SQLite payload rather than the project stub');
await S.persistProject(project, storage);
assert.equal(Object.hasOwn(JSON.parse(context.localStorage.getItem(P.PROJECT_KEY)).files, sqlitePath), false,
  'SQLite project database stubs must not be copied into localStorage project files');

// Stage837: explicit SQLite project assets use storage-aware file operations and portable archive metadata.
const sqliteProject = { projectId: 'sqlite-ops-project', openPath: 'main.fl', files: { 'main.fl': '#main\n  OK\n' }, indexedDbPaths: [], sqliteDatabasePaths: [], dirs: [] };
const sqlitePayload = new Uint8Array(32);
sqlitePayload.set(new TextEncoder().encode('SQLite format 3\0'));
sqlitePayload[20] = 17;
const sqliteOriginalMeta = await S.createSqliteDatabaseFile(sqliteProject, storage, 'db/orders.data', sqlitePayload);
assert.equal(sqliteOriginalMeta.kind, 'sqlite');
assert.equal(P.binaryProjectValueToBytes(sqliteProject.files['db/orders.data']).length, 0,
  'SQLite project entries contain only an empty binary tree stub');
assert.equal(P.binaryProjectValueToBytes(await S.readFile(sqliteProject, storage, 'db/orders.data')).length, 0,
  'generic file reads expose only the SQLite stub, never the database payload');
assert.deepEqual(Array.from(await S.readArchiveBytes(sqliteProject, storage, 'db/orders.data')), Array.from(sqlitePayload),
  'archive export reads the real SQLite bytes');
await assert.rejects(() => S.writeFile(sqliteProject, storage, 'db/orders.data', 'overwrite'), /cannot be edited/);
await S.renameFile(sqliteProject, storage, 'db/orders.data', 'db/orders.renamed');
const renamedSqliteMeta = await storage.getMetadata(sqliteProject.projectId, 'db/orders.renamed');
assert.equal(renamedSqliteMeta.kind, 'sqlite');
assert.equal(renamedSqliteMeta.storageId, sqliteOriginalMeta.storageId);
assert.ok(sqliteProject.sqliteDatabasePaths.includes('db/orders.renamed'));
await S.copyFile(sqliteProject, storage, 'db/orders.renamed', 'backup/orders.copy');
const sqliteCopyMeta = await storage.getMetadata(sqliteProject.projectId, 'backup/orders.copy');
assert.equal(sqliteCopyMeta.kind, 'sqlite');
assert.notEqual(sqliteCopyMeta.storageId, renamedSqliteMeta.storageId);
assert.deepEqual(Array.from(await S.readArchiveBytes(sqliteProject, storage, 'backup/orders.copy')), Array.from(sqlitePayload));
await S.deleteFiles(sqliteProject, storage, ['db/orders.renamed', 'backup/orders.copy']);
assert.equal(await storage.getMetadata(sqliteProject.projectId, 'db/orders.renamed'), null);
assert.equal(await storage.getMetadata(sqliteProject.projectId, 'backup/orders.copy'), null);
assert.deepEqual(Array.from(sqliteProject.sqliteDatabasePaths), []);
await S.createSqliteDatabaseFile(sqliteProject, storage, 'tree/nested/orders.sqlite', sqlitePayload);
await S.createFile(sqliteProject, storage, 'tree/readme.txt', 'ordinary project file', 'project');
await S.createFile(sqliteProject, storage, 'tree/nested/cache.bin', 'indexeddb payload', 'indexeddb');
const recursivePaths = P.filesUnderFolder(sqliteProject, 'tree');
assert.deepEqual(Array.from(recursivePaths).sort(), ['tree/nested/cache.bin', 'tree/nested/orders.sqlite', 'tree/readme.txt']);
assert.equal(await S.deleteFiles(sqliteProject, storage, recursivePaths), 3,
  'recursive mixed-backend folder deletion removes SQLite, generic IndexedDB and project files');
assert.equal(await storage.getMetadata(sqliteProject.projectId, 'tree/nested/orders.sqlite'), null);
assert.equal(await storage.getMetadata(sqliteProject.projectId, 'tree/nested/cache.bin'), null);
assert.equal(Object.hasOwn(sqliteProject.files, 'tree/readme.txt'), false);


console.log('PASS: Stage837 SQLite-aware file operations + Stage836 + Stage833 exact in-memory rollback after failed orphan restore plus Stage831 orphan facade restore and Stage830 recovery preview/apply, Stage829 project audit facade, Stage828 archive byte reads and Stage827 editor cache and MEMFS routing');
