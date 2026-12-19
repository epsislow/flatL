import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const wasmDir = path.join(root, 'docs/fleditor_site/wasm');
const config = await readFile(path.join(wasmDir, '.flatl-build-config'), 'utf8');
const values = Object.fromEntries(config.trim().split(/\r?\n/).map((line) => {
  const at = line.indexOf('=');
  return [line.slice(0, at), line.slice(at + 1)];
}));
assert.equal(values.http, '1', 'DBMAR WASM requires HTTP support');
assert.equal(values.dbmar, '1', 'WASM artifact was not built with dbmar=1');
await readFile(path.join(wasmDir, 'flatl.js'));
await readFile(path.join(wasmDir, 'flatl.wasm'));
console.log('fleditor WASM DBMAR config smoke: OK (dbmar=1 artifact present)');
