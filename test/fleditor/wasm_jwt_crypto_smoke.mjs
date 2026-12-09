#!/usr/bin/env node
/**
 * Focused FLEditor WASM smoke for JWT RSA/HMAC provider integration.
 * Requires `make fleditor-wasm` with the vendored TF-PSA-Crypto dependency.
 */
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';
import fs from 'node:fs';
import path from 'node:path';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(__dirname, '../..');
const wasmDir = path.join(repo, 'docs/fleditor_site/wasm');
const require = createRequire(import.meta.url);
const FlatLModule = require(path.join(wasmDir, 'flatl.js'));
const source = fs.readFileSync(path.join(repo, 'examples/jwt/rs256_sign_verify.fl'), 'utf8');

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
let rc = M.ccall('flat_wasm_run_source', 'number',
  ['string', 'number', 'number'], [source, errPtr, 4096], { async: true });
if (rc && typeof rc.then === 'function') rc = await rc;
const err = M.UTF8ToString(errPtr);
const term = M.ccall('flat_wasm_get_last_termination', 'number', [], []);
M._free(errPtr);

assert.equal(rc, 0, `WASM JWT RSA run failed: rc=${rc}, err=${err}, stderr=${stderr}`);
assert.equal(term, 1, `expected FLAT_TERM_OK, got ${term}; stderr=${stderr}`);
assert.ok(stdout.includes('RS256/384/512 verified'), `missing RSA success marker: ${stdout}`);
console.log('OK: WASM JWT RS256/384/512 sign+verify (Web Crypto entropy)');
