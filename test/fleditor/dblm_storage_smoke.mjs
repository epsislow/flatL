import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const source = fs.readFileSync(new URL('../../docs/fleditor_site/js/fleditor-dblm-storage.js', import.meta.url), 'utf8');
const context = { console, TextEncoder, TextDecoder, globalThis: null };
context.globalThis = context;
context.FleditorStorage = {
  normalizePath(path) {
    if (typeof path !== 'string' || !path.trim()) return '';
    const parts = path.replace(/\\/g, '/').split('/').filter(Boolean);
    if (parts.some(part => part === '..')) throw new Error('parent path');
    return parts.join('/');
  }
};
vm.runInNewContext(source, context, { filename: 'fleditor-dblm-storage.js' });
const D = context.FleditorDblmStorage;

const empty = D.emptyBundleBytes();
assert.ok(D.isLmdbBundleBytes(empty));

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

const Module = {
  FS,
  ccall(name) {
    if (name === 'flat_dblm_clear_project_paths') return 0;
    if (name === 'flat_dblm_set_path_prefix') return 0;
    if (name === 'flat_dblm_register_project_path') return 0;
    throw new Error('unexpected ccall: ' + name);
  },
  _flat_dblm_set_path_prefix: 1,
  _flat_dblm_clear_project_paths: 1,
  _flat_dblm_register_project_path: 1
};

const envRoot = D.WORKSPACE + '/demo.lmdb';
FS.mkdirTree(envRoot);
FS.writeFile(envRoot + '/data.mdb', new Uint8Array([1, 2, 3, 4]));
const packed = D.packEnvironment(Module, 'demo.lmdb');
assert.ok(D.isLmdbBundleBytes(packed));
FS.rmTree(envRoot);
D.unpackEnvironment(Module, 'demo.lmdb', packed);
assert.deepEqual([...FS.readFile(envRoot + '/data.mdb')], [1, 2, 3, 4]);
assert.equal(D.listWorkspaceEnvPaths(Module).join(','), 'demo.lmdb');

console.log('dblm_storage_smoke: ok');