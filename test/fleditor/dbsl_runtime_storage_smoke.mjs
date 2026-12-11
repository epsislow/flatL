import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const source = fs.readFileSync(new URL('../../docs/fleditor_site/js/fleditor-dbsl-storage.js', import.meta.url), 'utf8');
const context = { console, globalThis: null };
context.globalThis = context;
context.FleditorStorage = {
  normalizePath(path) {
    if (typeof path !== 'string' || !path.trim()) return '';
    const parts = path.replace(/\\/g, '/').split('/').filter(Boolean);
    if (parts.some(part => part === '..')) throw new Error('parent path');
    return parts.join('/');
  }
};
vm.runInNewContext(source, context, { filename: 'fleditor-dbsl-storage.js' });
context.FleditorProject = {
  bytesToProjectValueBinary(bytes) { return 'binary:' + Array.from(bytes).join(','); },
  ensureParentDirs(project, path) { project.dirs = Array.from(new Set([...(project.dirs || []), path.split('/').slice(0, -1).join('/')].filter(Boolean))); }
};
let persisted = 0;
let failPersist = false;
context.FleditorProjectStorage = { async persistProject() { if (failPersist) throw new Error('simulated project model persist failure'); persisted++; } };

const encoder = new TextEncoder();
const sqliteBytes = (marker = 1) => {
  const bytes = new Uint8Array(24);
  bytes.set(encoder.encode('SQLite format 3\0'));
  bytes[20] = marker;
  return bytes;
};

const directories = new Set(['/']);
const files = new Map();
const FS = {
  mkdirTree(path) {
    const parts = path.split('/').filter(Boolean);
    let current = '';
    for (const part of parts) {
      current += '/' + part;
      directories.add(current);
    }
  },
  rmTree(path) {
    for (const key of [...files.keys()]) if (key === path || key.startsWith(path + '/')) files.delete(key);
    for (const key of [...directories]) if (key === path || key.startsWith(path + '/')) directories.delete(key);
  },
  rmdir(path) { directories.delete(path); },
  writeFile(path, bytes) {
    const parent = path.slice(0, path.lastIndexOf('/')) || '/';
    if (!directories.has(parent)) throw new Error('missing parent: ' + parent);
    files.set(path, new Uint8Array(bytes));
  },
  readFile(path) {
    if (!files.has(path)) throw new Error('missing file: ' + path);
    return new Uint8Array(files.get(path));
  },
  readdir(path) {
    if (!directories.has(path)) throw new Error('missing dir');
    const prefix = path === '/' ? '/' : path + '/';
    const names = new Set();
    for (const key of [...directories, ...files.keys()]) {
      if (!key.startsWith(prefix) || key === path) continue;
      const tail = key.slice(prefix.length);
      if (tail) names.add(tail.split('/')[0]);
    }
    return ['.', '..', ...names];
  },
  stat(path) {
    if (directories.has(path)) return { mode: 0x4000 };
    if (files.has(path)) return { mode: 0x8000 };
    throw new Error('ENOENT');
  },
  isDir(mode) { return (mode & 0x4000) === 0x4000; }
};

const payloads = new Map([['data/orders.db', sqliteBytes(7)], ['data/remove.sqlite', sqliteBytes(5)]]);
const pendingCommits = [];
const metadata = new Map([['data/orders.db', { projectId: 'p1', path: 'data/orders.db', storage: 'indexeddb', storageId: 's1', kind: 'sqlite' }], ['data/remove.sqlite', { projectId: 'p1', path: 'data/remove.sqlite', storage: 'indexeddb', storageId: 's2', kind: 'sqlite' }]]);
const storage = {
  async open() {},
  async listSqliteDatabaseFiles(projectId) {
    return [...metadata.values()].filter(item => item.projectId === projectId && item.kind === 'sqlite');
  },
  async getMetadata(projectId, path) {
    const item = metadata.get(path);
    return item && item.projectId === projectId ? { ...item } : null;
  },
  async readSqliteDatabaseFile(projectId, path) {
    assert.equal((await this.getMetadata(projectId, path)).kind, 'sqlite');
    return new Uint8Array(payloads.get(path));
  },
  async commitSqliteDatabaseFiles(projectId, writes, deletes) {
    if (this.failCommit) throw new Error('simulated IndexedDB commit failure');
    const stagedWrites = writes.map(item => ({ path: item.path, bytes: new Uint8Array(item.bytes) }));
    for (const item of stagedWrites) {
      const existing = metadata.get(item.path);
      if (existing && (existing.projectId !== projectId || existing.kind !== 'sqlite' || existing.storage !== 'indexeddb')) {
        throw new Error('non-SQLite collision');
      }
      if (item.bytes.length && new TextDecoder().decode(item.bytes.slice(0, 16)) !== 'SQLite format 3\0') {
        throw new Error('invalid SQLite header');
      }
    }
    const removed = [];
    for (const path of deletes) {
      const meta = metadata.get(path);
      if (meta && (meta.projectId !== projectId || meta.kind !== 'sqlite')) throw new Error('non-SQLite delete');
    }
    for (const item of stagedWrites) {
      let meta = metadata.get(item.path);
      if (!meta) {
        meta = { projectId, path: item.path, storage: 'indexeddb', storageId: 'new-' + item.path, kind: 'sqlite' };
        metadata.set(item.path, meta);
      }
      payloads.set(item.path, item.bytes);
    }
    for (const path of deletes) {
      if (metadata.has(path)) { metadata.delete(path); payloads.delete(path); removed.push(path); }
    }
    const commitId = 'commit-' + (pendingCommits.length + 1);
    pendingCommits.push({ commitId, savedPaths: stagedWrites.map(item => item.path), removedPaths: removed.slice() });
    return { saved: stagedWrites.map(item => item.path), removed, commitId };
  },
  async listPendingSqliteDatabaseCommits(projectId) {
    assert.equal(projectId, 'p1');
    return pendingCommits.map(item => ({ ...item, savedPaths: item.savedPaths.slice(), removedPaths: item.removedPaths.slice() }));
  },
  async acknowledgeSqliteDatabaseCommits(projectId, commitIds) {
    assert.equal(projectId, 'p1');
    const selected = new Set(commitIds);
    const before = pendingCommits.length;
    for (let i = pendingCommits.length - 1; i >= 0; i--) if (selected.has(pendingCommits[i].commitId)) pendingCommits.splice(i, 1);
    return before - pendingCommits.length;
  },
};
const calls = [];
const Module = {
  FS,
  _flat_dbsl_set_path_prefix() {},
  _flat_dbsl_clear_project_paths() {},
  _flat_dbsl_register_project_path() {},
  ccall(name, _returnType, _types, args) {
    calls.push([name, ...args]);
    return 0;
  }
};
const project = {
  projectId: 'p1',
  files: { 'ordinary.db': 'plain text', 'data/orders.db': '' },
  dirs: ['data']
};

const api = context.FleditorDbslStorage;
const session = await api.prepare(Module, project, storage);
assert.equal(session.loaded, 2);
assert.deepEqual([...files.keys()].sort(), ['/__flatl_sqlite__/data/orders.db', '/__flatl_sqlite__/data/remove.sqlite']);
assert.deepEqual([...api.listWorkspaceFiles(Module)], ['data/orders.db', 'data/remove.sqlite']);
assert.deepEqual(calls.slice(0, 2), [['flat_dbsl_clear_project_paths'], ['flat_dbsl_set_path_prefix', '/__flatl_sqlite__/']]);
assert.ok(calls.some(call => call[0] === 'flat_dbsl_register_project_path' && call[1] === 'data/orders.db'));
assert.ok(directories.has('/fleditor/data'), 'SQLite parent directories are visible to the normal project filesystem');

const updated = sqliteBytes(9);
FS.writeFile('/__flatl_sqlite__/data/orders.db', updated);
files.delete('/__flatl_sqlite__/data/remove.sqlite');
FS.writeFile('/__flatl_sqlite__/data/orders.db-journal', new Uint8Array([1, 2, 3]));
FS.writeFile('/__flatl_sqlite__/new.db', sqliteBytes(11));
const report = await api.persist(Module, project, storage);
assert.equal(report.saved, 2);
assert.equal(report.removed, 1);
assert.equal(report.saved, 2, 'existing and newly-created database files are persisted independently of removed assets');
assert.deepEqual(Array.from(report.removedPaths), ['data/remove.sqlite']);
assert.deepEqual(Array.from(report.paths), ['data/orders.db', 'new.db']);
assert.equal(payloads.get('data/orders.db')[20], 9);
assert.equal(metadata.has('data/remove.sqlite'), false);
assert.equal(Object.hasOwn(project.files, 'data/remove.sqlite'), false);
assert.equal(payloads.get('new.db')[20], 11);
assert.equal(metadata.get('new.db').kind, 'sqlite');
assert.equal(project.files['new.db'], 'binary:');
assert.ok(project.indexedDbPaths.includes('new.db'));
assert.ok(!project.indexedDbPaths.includes('data/remove.sqlite'));
assert.equal(persisted, 1, 'new SQLite database assets must be added to the project index');
assert.equal(pendingCommits.length, 0, 'successful project-index persistence acknowledges its SQLite journal');

const filesBeforeFailedCommit = { ...project.files };
const metadataBeforeFailedCommit = new Map(metadata);
const payloadsBeforeFailedCommit = new Map([...payloads].map(([key, value]) => [key, new Uint8Array(value)]));
FS.writeFile('/__flatl_sqlite__/failure.db', sqliteBytes(13));
storage.failCommit = true;
await assert.rejects(() => api.persist(Module, project, storage), /simulated IndexedDB commit failure/);
storage.failCommit = false;
assert.deepEqual(project.files, filesBeforeFailedCommit, 'failed SQLite commit does not mutate project stubs');
assert.deepEqual([...metadata.keys()].sort(), [...metadataBeforeFailedCommit.keys()].sort(), 'failed SQLite commit leaves metadata unchanged');
assert.deepEqual([...payloads.keys()].sort(), [...payloadsBeforeFailedCommit.keys()].sort(), 'failed SQLite commit leaves payload records unchanged');
assert.equal(persisted, 1, 'failed SQLite commit must not persist a changed project index');

// Simulate the cross-store failure: IndexedDB commits, but the project-model
// save fails. A stale project snapshot must be repaired from the durable journal.
const staleProject = {
  projectId: project.projectId,
  files: { ...project.files },
  indexedDbPaths: (project.indexedDbPaths || []).filter(path => path !== 'data/orders.db'),
  sqliteDatabasePaths: [],
  dirs: (project.dirs || []).slice()
};
files.delete('/__flatl_sqlite__/data/orders.db');
FS.writeFile('/__flatl_sqlite__/failure.db', sqliteBytes(17));
failPersist = true;
await assert.rejects(() => api.persist(Module, project, storage), /simulated project model persist failure/);
failPersist = false;
assert.equal(pendingCommits.length, 1, 'journal remains after project-model persistence failure');
assert.equal(metadata.has('data/orders.db'), false, 'SQLite payload transaction already committed its deletion');
assert.equal(metadata.has('failure.db'), true, 'SQLite payload transaction already committed its creation');
failPersist = true;
await assert.rejects(() => api.recoverProject(staleProject, storage), /simulated project model persist failure/);
assert.equal(pendingCommits.length, 1, 'a failed recovery save must retain the journal for a later retry');
failPersist = false;
const recovered = await api.recoverProject(staleProject, storage);
assert.equal(recovered.recovered, 1);
assert.equal(recovered.acknowledged, 1);
assert.equal(Object.hasOwn(staleProject.files, 'data/orders.db'), false, 'recovery removes stale deleted SQLite project stubs');
assert.equal(staleProject.files['failure.db'], 'binary:', 'recovery creates the missing SQLite project stub');
assert.ok(staleProject.indexedDbPaths.includes('failure.db'));
assert.ok(!staleProject.indexedDbPaths.includes('data/orders.db'));
assert.equal(pendingCommits.length, 0, 'recovery acknowledges journal only after project persistence succeeds');
assert.equal(persisted, 2, 'recovery persists the reconciled project model');

// A path may be claimed by a newer project-backed file before a delayed
// recovery runs; the journal must not delete that replacement.
metadata.set('reused.db', { projectId: 'p1', path: 'reused.db', storage: 'project' });
staleProject.files['reused.db'] = 'new project-backed content';
pendingCommits.push({ commitId: 'commit-reused-path', savedPaths: [], removedPaths: ['reused.db'] });
const reusedRecovery = await api.recoverProject(staleProject, storage);
assert.equal(reusedRecovery.recovered, 1);
assert.equal(staleProject.files['reused.db'], 'new project-backed content');
assert.equal(pendingCommits.length, 0);
api.clearPathPrefix(Module);
assert.deepEqual(calls.slice(-2), [['flat_dbsl_set_path_prefix', ''], ['flat_dbsl_clear_project_paths']]);

assert.throws(() => context.FleditorStorage.normalizePath('../escape.db'), /parent path/);
console.log('PASS dbsl_runtime_storage_smoke: project path registration and deletion reconciliation');
