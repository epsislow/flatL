#!/usr/bin/env node
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../..');
const projectSource = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor-project.js'), 'utf8');
const storageSource = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor-storage.js'), 'utf8');

function createContext(initial) {
  const values = new Map(Object.entries(initial || {}));
  const context = {
    console,
    Uint8Array,
    Map,
    Set,
    TextDecoder,
    TextEncoder,
    Math,
    JSON,
    Object,
    Array,
    String,
    Error,
    RegExp,
    Promise,
    localStorage: {
      getItem: key => values.has(key) ? values.get(key) : null,
      setItem: (key, value) => values.set(key, String(value)),
      removeItem: key => values.delete(key)
    },
    crypto: { randomUUID: (() => { let n = 0; return () => 'project-id-' + (++n); })() }
  };
  context.globalThis = context;
  vm.createContext(context);
  vm.runInContext(projectSource, context, { filename: 'fleditor-project.js' });
  return { context, values, P: context.FleditorProject };
}

const fresh = createContext();
const a = fresh.P.defaultProject();
const b = fresh.P.defaultProject();
assert.ok(a.projectId);
assert.notEqual(a.projectId, b.projectId);
fresh.P.saveProject(a);
const saved = JSON.parse(fresh.values.get(fresh.P.PROJECT_KEY));
assert.equal(saved.projectId, a.projectId);
assert.equal(fresh.P.loadProject().projectId, a.projectId);

// Existing v1 project without projectId is migrated once and persisted.
const legacyRecord = {
  version: 1,
  openPath: 'main.fl',
  files: { 'main.fl': '#main\\n  OK\\n', 'lib/util.fl': '#util\\n  OK\\n' },
  dirs: ['lib']
};
const migrated = createContext({ 'flatl-fleditor-project': JSON.stringify(legacyRecord) });
const firstLoad = migrated.P.loadProject();
assert.equal(firstLoad.projectId, 'project-id-1');
assert.equal(JSON.parse(migrated.values.get('flatl-fleditor-project')).projectId, 'project-id-1');
assert.equal(migrated.P.loadProject().projectId, 'project-id-1');
assert.equal(Object.keys(firstLoad.files).length, 2);

// The old source-only key is migrated to a project with an identity.
const oldSource = createContext({ 'flatl-fleditor-source': '#main\\n  io.outln("legacy")\\n' });
const legacyProject = oldSource.P.loadProject();
assert.ok(legacyProject.projectId);
assert.ok(legacyProject.files['main.fl'].includes('legacy'));
assert.equal(oldSource.values.has('flatl-fleditor-source'), false);

// Ensure all current project files have metadata, without downgrading an
// already-existing IndexedDB-backed entry at the same path.
const registrations = [];
const existingMetadata = new Map([
  ['data/orders.db', { projectId: 'p-1', path: 'data/orders.db', storage: 'indexeddb', storageId: 'stable-db-id' }]
]);
const adapter = {
  async open() { this.opened = true; },
  async getMetadata(projectId, filePath) {
    assert.equal(projectId, 'p-1');
    return existingMetadata.get(filePath) || null;
  },
  async registerProjectFile(projectId, filePath) {
    registrations.push(filePath);
    const meta = { projectId, path: filePath, storage: 'project' };
    existingMetadata.set(filePath, meta);
    return meta;
  }
};
const report = await migrated.P.ensureStorageMetadata({
  projectId: 'p-1',
  files: { 'main.fl': 'source', 'lib/util.fl': 'lib', 'data/orders.db': 'opaque' }
}, adapter);
assert.equal(adapter.opened, true);
assert.equal(report.registered, 2);
assert.equal(report.existing, 1);
assert.deepEqual(registrations.sort(), ['lib/util.fl', 'main.fl']);
assert.equal(existingMetadata.get('data/orders.db').storage, 'indexeddb');

// Running the migration again is idempotent.
const second = await migrated.P.ensureStorageMetadata({
  projectId: 'p-1',
  files: { 'main.fl': 'source', 'lib/util.fl': 'lib', 'data/orders.db': 'opaque' }
}, adapter);
assert.equal(second.registered, 0);
assert.equal(second.existing, 3);

await assert.rejects(() => migrated.P.ensureStorageMetadata({}, adapter), /valid project/);
console.log('PASS: Stage825 stable project identity, legacy migration, metadata registration and idempotence');
