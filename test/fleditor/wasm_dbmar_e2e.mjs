#!/usr/bin/env node
/**
 * DBMAR WASM end-to-end: Node.js Emscripten module -> HTTP -> Bridge -> MariaDB.
 * Requires a WASM artifact built with dbmar=1 and FLAT_DBMAR_DSN pointing at
 * a disposable test database. The test owns and terminates its Bridge process.
 */
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { readFile } from 'node:fs/promises';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../..');
const wasmDir = path.join(repo, 'docs/fleditor_site/wasm');
const bridgeExe = path.join(repo, 'bin/dbmar_bridge_server');
const dsn = process.env.FLAT_DBMAR_DSN || '';
const buildConfig = await readFile(path.join(wasmDir, '.flatl-build-config'), 'utf8');
assert.match(buildConfig, /^dbmar=1$/m, 'WASM artifact was not built with dbmar=1');
assert.match(buildConfig, /^http=1$/m, 'DBMAR WASM requires http=1');
assert.ok(dsn, 'FLAT_DBMAR_DSN must point to a disposable MariaDB test database');

const port = Number(process.env.FLAT_DBMAR_BRIDGE_TEST_PORT || (20000 + (process.pid % 20000)));
const token = `flatl-wasm-e2e-${process.pid}-token`;
const adminToken = `flatl-wasm-e2e-${process.pid}-admin`;
const bridgeUrl = `http://127.0.0.1:${port}`;
const log = [];
const server = spawn(bridgeExe, [String(port)], {
  cwd: repo,
  env: { ...process.env, FLAT_DBMAR_BRIDGE_TOKEN: token, FLAT_DBMAR_BRIDGE_ADMIN_TOKEN: adminToken },
  stdio: ['ignore', 'pipe', 'pipe'],
});
server.stdout.setEncoding('utf8');
server.stderr.setEncoding('utf8');
server.stdout.on('data', (s) => log.push(s));
server.stderr.on('data', (s) => log.push(s));

let M;
try {
  let ready = false;
  for (let i = 0; i < 80; i++) {
    if (server.exitCode !== null) break;
    try {
      const response = await fetch(`${bridgeUrl}/health`);
      if (response.ok) { ready = true; break; }
    } catch (_e) { /* listener not ready */ }
    await delay(100);
  }
  assert.ok(ready, `DBMAR Bridge did not become ready:\n${log.join('')}`);

  const require = createRequire(import.meta.url);
  const FlatLModule = require(path.join(wasmDir, 'flatl.js'));
  let stdout = '';
  let stderr = '';
  M = await FlatLModule({
    locateFile: (name) => path.join(wasmDir, name),
    flatWasmOnStdout: (bytes) => { stdout += Buffer.from(bytes).toString('utf8'); },
    flatWasmOnStderr: (bytes) => { stderr += Buffer.from(bytes).toString('utf8'); },
  });

  M._flat_wasm_env_clear();
  assert.equal(M.ccall('flat_wasm_env_set', 'number', ['string', 'string'], ['DBMAR_BRIDGE_URL', bridgeUrl]), 0);
  assert.equal(M.ccall('flat_wasm_env_set', 'number', ['string', 'string'], ['DBMAR_ADMIN_TOKEN', token]), 0);
  assert.equal(M.ccall('flat_wasm_env_set', 'number', ['string', 'string'], ['FLAT_DBMAR_DSN', dsn]), 0);

  const table = `flatl_wasm_e2e_${process.pid}`;
  const source = `use native env
use native dbmar
use native list
use native obj
#main
  env.get('FLAT_DBMAR_DSN') -> dsn
  dbmar.open(dsn) -> db
  dbmar.exec(db, 'CREATE TEMPORARY TABLE ${table} (id INT NOT NULL, label VARCHAR(64) NOT NULL)')
  dbmar.exec(db, "INSERT INTO ${table} (id, label) VALUES (7, 'wasm-bridge-ok')")
  affected = dbmar.affectedRows(db)
  io.outln(affected)
  stmt = dbmar.prepare(db, 'SELECT id AS id, label AS label FROM ${table} WHERE id = ?')
  dbmar.bind(stmt, 1, 7)
  has_row = dbmar.step(stmt)
  io.outln(has_row)
  dbmar.columnCount(stmt) -> column_count
  io.outln(column_count)
  dbmar.columnNames(stmt) -> names
  list.get(names, 0) -> first_name
  list.get(names, 1) -> second_name
  io.outln(first_name)
  io.outln(second_name)
  dbmar.row(stmt) -> cells
  list.get(cells, 0) -> row_id
  list.get(cells, 1) -> row_label
  io.outln(row_id)
  io.outln(row_label)
  dbmar.finalize(stmt)
  stmt2 = dbmar.prepare(db, 'SELECT id AS id, label AS label FROM ${table} WHERE id = ?')
  dbmar.bind(stmt2, 1, 7)
  dbmar.step(stmt2)
  dbmar.rowObj(stmt2) -> row_obj
  obj.get(row_obj, 'label') -> object_label
  io.outln(object_label)
  dbmar.finalize(stmt2)
  dbmar.close(db)
  io.outln('wasm-dbmar-e2e-ok')
  OK
`;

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

  assert.equal(rc, 0, `DBMAR WASM program failed: ${err}; panic=${panic}; stderr=${stderr}`);
  assert.equal(term, 1, `DBMAR WASM termination was ${term}; panic=${panic}`);
  assert.equal(panic, '', `unexpected DBMAR WASM panic: ${panic}`);
  assert.match(stdout, /wasm-dbmar-e2e-ok/);
  for (const expected of ['1', 'true', '2', 'id', 'label', '7', 'wasm-bridge-ok']) {
    assert.ok(stdout.includes(expected), `missing expected output ${JSON.stringify(expected)}:\n${stdout}`);
  }
  assert.equal(stderr, '', `unexpected DBMAR WASM stderr: ${stderr}`);
  console.log('OK: DBMAR WASM E2E (open/exec/prepare/bind/step/metadata/row/rowObj/finalize/close)');
} finally {
  if (M && typeof M.close === 'function') {
    try { await M.close(); } catch (_e) { /* test result takes precedence */ }
  }
  if (server.exitCode === null) {
    server.kill('SIGTERM');
    await Promise.race([new Promise((resolve) => server.once('exit', resolve)), delay(1500)]);
    if (server.exitCode === null) server.kill('SIGKILL');
  }
}
