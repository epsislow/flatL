#!/usr/bin/env node
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const source = fs.readFileSync(new URL('../../docs/fleditor_site/js/fleditor-dbsl-storage.js', import.meta.url), 'utf8');
const context = { console, Uint8Array, Map, Set, Promise, TextDecoder };
vm.runInNewContext(source, context, { filename: 'fleditor-dbsl-storage.js' });

const sqlite = new Uint8Array(32);
sqlite.set(new TextEncoder().encode('SQLite format 3\0'));
sqlite[20] = 7;
const records = new Map([['cache', sqlite]]);
const storage = {
  async listNamedMemoryDatabases() { return [...records].map(([name, bytes]) => ({ name, size: bytes.length })); },
  async readNamedMemoryDatabase(name) { const bytes = records.get(name); return bytes ? new Uint8Array(bytes) : null; },
  async writeNamedMemoryDatabase(name, bytes) { records.set(name, new Uint8Array(bytes)); },
};

const memory = new Uint8Array(4096);
let nextPtr = 16;
const staged = [];
const captured = [{ name: 'cache', bytes: new Uint8Array(sqlite) }, { name: 'session', bytes: new Uint8Array(sqlite) }];
let cleared = 0;
const Module = {
  HEAPU8: memory,
  _malloc(size) { const ptr = nextPtr; nextPtr += size + 8; return ptr; },
  _free() {},
  UTF8ToString(ptr) { let end = ptr; while (memory[end]) end++; return new TextDecoder().decode(memory.slice(ptr, end)); },
  ccall(name, _returnType, _types, args) {
    if (name === 'flat_dbsl_named_memory_snapshot_clear') { cleared++; return 0; }
    if (name === 'flat_dbsl_named_memory_stage') {
      staged.push({ name: args[0], bytes: memory.slice(args[1], args[1] + args[2]) }); return 0;
    }
    if (name === 'flat_dbsl_named_memory_snapshot_count') return captured.length;
    if (name === 'flat_dbsl_named_memory_snapshot_name') {
      const encoded = new TextEncoder().encode(captured[args[0]].name + '\0');
      memory.set(encoded, args[1]); return 0;
    }
    if (name === 'flat_dbsl_named_memory_snapshot_size') return captured[args[0]].bytes.length;
    if (name === 'flat_dbsl_named_memory_snapshot_copy') {
      memory.set(captured[args[0]].bytes, args[1]); return 0;
    }
    throw new Error('Unexpected ccall: ' + name);
  },
  _flat_dbsl_named_memory_stage() {},
  _flat_dbsl_named_memory_snapshot_count() {},
};

const api = context.FleditorDbslStorage;
const prepared = await api.prepareNamedMemory(Module, storage, true);
assert.equal(prepared.restored, 1);
assert.equal(staged.length, 1);
assert.equal(staged[0].name, 'cache');
assert.deepEqual([...staged[0].bytes], [...sqlite]);

const saved = await api.persistNamedMemory(Module, storage, true);
assert.equal(saved.saved, 2);
assert.equal(records.size, 2);
assert.equal(records.get('cache')[20], 7);
assert.equal(records.get('session')[20], 7);
assert.equal(cleared, 2);

const volatile = await api.prepareNamedMemory(Module, storage, false);
assert.equal(volatile.restored, 0);
assert.equal(staged.length, 1, 'volatile mode must not stage persistent snapshots');
const discarded = await api.persistNamedMemory(Module, storage, false);
assert.equal(discarded.saved, 0);
assert.equal(records.size, 2, 'volatile run must not modify existing saved records by itself');
console.log('PASS dbsl_named_memory_storage_smoke: IndexedDB snapshot restore/save bridge and volatile mode');
