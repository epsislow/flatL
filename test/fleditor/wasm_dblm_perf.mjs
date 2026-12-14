#!/usr/bin/env node
/** Run a generated DBLM benchmark source in the actual FLEditor Emscripten module. */
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(__dirname, '../..');
const wasmDir = path.join(repo, 'docs/fleditor_site/wasm');
const sourcePath = process.argv[2];
assert.ok(sourcePath, 'usage: node wasm_dblm_perf.mjs SOURCE.fl');
const source = fs.readFileSync(path.resolve(sourcePath), 'utf8');
const require = createRequire(import.meta.url);
const FlatLModule = require(path.join(wasmDir, 'flatl.js'));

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
let rc = M.ccall('flat_wasm_run_source', 'number', ['string', 'number', 'number'],
  [source, errPtr, 4096], { async: true });
if (rc && typeof rc.then === 'function') rc = await rc;
const err = M.UTF8ToString(errPtr);
const term = M.ccall('flat_wasm_get_last_termination', 'number', [], []);
const panic = M.UTF8ToString(M.ccall('flat_wasm_get_last_panic', 'number', [], []));
M._free(errPtr);

assert.equal(rc, 0, `DBLM WASM benchmark failed: ${err}`);
assert.equal(term, 1, `DBLM WASM termination was ${term}; panic=${panic}`);
assert.equal(panic, '', `unexpected DBLM WASM panic: ${panic}`);
assert.equal(stderr, '', `unexpected DBLM WASM stderr: ${stderr}`);
process.stdout.write(stdout);
console.log('OK: FLEditor WASM DBLM benchmark source');
