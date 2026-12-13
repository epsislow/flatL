#!/usr/bin/env node
/**
 * Headless DBLM regression smoke against the actual Emscripten module.
 * Requires make fleditor-wasm-dblm-smoke (emcc + Node.js).
 */
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(__dirname, '../..');
const wasmDir = path.join(repo, 'docs/fleditor_site/wasm');
const require = createRequire(import.meta.url);
const FlatLModule = require(path.join(wasmDir, 'flatl.js'));

const source = String.raw`use native dblm
use native list
#main
  db = dblm.open('wasm-dblm-stage932', {mapSize: 16777216})
  dblm.reset(db)
  dblm.set(db, 'a', '{"status":"active","score":1}')
  dblm.set(db, 'b', '{"status":"idle","score":2}')
  tx = dblm.begin(db, 'write')
  dblm.set(tx, 'c', '{"status":"active","score":3}')
  dblm.commit(tx)
  rollback_tx = dblm.begin(db, 'write')
  dblm.set(rollback_tx, 'rollback', '{"status":"active"}')
  dblm.abort(rollback_tx)
  dblm.has(db, 'rollback') == false
  dblm.indexDefine(db, 'by_status', 'status')
  dblm.indexBuild(db, 'by_status')
  dblm.count(db, '*', '$.status = "active"') == 2
  zeros = str.repeat('0,', 599)
  ones = str.repeat('1,', 599)
  first = str.concat('[', zeros, '0]')
  second = str.concat('[', ones, '1]')
  payload = str.concat('[', first, ',', second, ']')
  dblm.set(db, 'large', payload)
  dblm.count(db, '=large', '$[*][*] = 1') == 1
  dblm.count(db, '=large', '$[*][*] >= 0') == 1
  hits = dblm.find(db, '=large', '$[*][*] = 1', 10, 0)
  list.len(hits) == 1
  dblm.delWhere(db, '=large', '$[*][*] = 1') == 1
  dblm.has(db, 'large') == false
  stats = dblm.storageStats(db)
  stats.mapSize >= 16777216
  stats.usedPercent >= 0
  stats.usedPercent <= 100
  stats.freePercent >= 0
  stats.freePercent <= 100
  dblm.mapGrow(db, 33554432)
  grown = dblm.storageStats(db)
  grown.mapSize >= 33554432
  dblm.clear(db) == 3
  dblm.count(db) == 0
  dblm.reset(db)
  dblm.close(db)
  io.outln('wasm-dblm-smoke-ok')
  OK
`;

let stdout = '';
let stderr = '';
const M = await FlatLModule({
  locateFile: (name) => path.join(wasmDir, name),
  flatWasmOnStdout: (bytes) => { stdout += Buffer.from(bytes).toString('utf8'); },
  flatWasmOnStderr: (bytes) => { stderr += Buffer.from(bytes).toString('utf8'); },
});

const errPtr = M._malloc(4096);
assert.ok(errPtr, 'WASM error buffer allocation');
M.HEAPU8.fill(0, errPtr, errPtr + 4096);
let rc = M.ccall(
  'flat_wasm_run_source', 'number',
  ['string', 'number', 'number'],
  [source, errPtr, 4096],
  { async: true },
);
if (rc && typeof rc.then === 'function') rc = await rc;
const err = M.UTF8ToString(errPtr);
const term = M.ccall('flat_wasm_get_last_termination', 'number', [], []);
const panic = M.UTF8ToString(M.ccall('flat_wasm_get_last_panic', 'number', [], []));
M._free(errPtr);

assert.equal(rc, 0, `DBLM WASM run failed: ${err}`);
assert.equal(term, 1, `DBLM WASM termination was ${term}; panic=${panic}`);
assert.equal(panic, '', `unexpected DBLM WASM panic: ${panic}`);
assert.match(stdout, /wasm-dblm-smoke-ok/);
assert.equal(stderr, '', `unexpected DBLM WASM stderr: ${stderr}`);

console.log('OK: DBLM WASM smoke (KV, transactions, indexes, JSON_QUERY wildcard >1024, find, bulk delete, storageStats, mapGrow, clear/reset)');
