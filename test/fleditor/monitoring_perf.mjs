#!/usr/bin/env node
/**
 * Informational FLEditor WASM monitoring benchmark.
 * Requires `make fleditor-wasm`. Compares task-heavy runs with history OFF/ON
 * and validates the bounded 500-entry history under repeated stress.
 */
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { performance } from 'node:perf_hooks';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../..');
const wasmDir = path.join(repo, 'docs/fleditor_site/wasm');
const wasmJs = path.join(wasmDir, 'flatl.js');
const require = createRequire(import.meta.url);
const FlatLModule = require(wasmJs);

const TASKS = Number(process.env.FLAT_MONITORING_BENCH_TASKS || 48);
const ROUNDS = Number(process.env.FLAT_MONITORING_BENCH_ROUNDS || 7);
assert.ok(Number.isInteger(TASKS) && TASKS >= 1 && TASKS <= 96);
assert.ok(Number.isInteger(ROUNDS) && ROUNDS >= 3 && ROUNDS <= 30);

const workers = Array.from({ length: TASKS }, (_, i) =>
  `  t${i} = task.spawn(#worker, ${i + 1})`).join('\n');
const waits = Array.from({ length: TASKS }, (_, i) =>
  `  task.wait(t${i})`).join('\n');
const source = `use native task\nuse native math\n#main\n${workers}\n${waits}\n  OK\n#worker(value)\n  for(80, i, '#step')\n  OK\n#step\n  math.calc('value + i') -> value\n  next\n`;

async function makeModule() {
  return FlatLModule({
    locateFile: name => path.join(wasmDir, name),
    flatWasmOnStdout: () => {},
  });
}
const M = await makeModule();

async function runOnce(enabled) {
  M.ccall('flat_wasm_monitoring_set_enabled', null, ['number'], [enabled ? 1 : 0]);
  M.ccall('flat_wasm_task_history_reset', null, [], []);
  const err = M._malloc(4096);
  const started = performance.now();
  let rc = M.ccall('flat_wasm_run_source', 'number', ['string', 'number', 'number'],
    [source, err, 4096], { async: true });
  if (rc && typeof rc.then === 'function') rc = await rc;
  const elapsed = performance.now() - started;
  const error = M.UTF8ToString(err);
  M._free(err);
  assert.equal(rc, 0, `WASM run failed: ${error}`);
  const raw = M.ccall('flat_wasm_task_history_json', 'string', [], []);
  const history = JSON.parse(raw);
  assert.equal(history.ok, true);
  return { elapsed, count: history.tasks.length, dropped: history.dropped };
}

async function measure(enabled) {
  const values = [];
  let last;
  for (let i = 0; i < ROUNDS; i++) {
    last = await runOnce(enabled);
    values.push(last.elapsed);
  }
  values.sort((a, b) => a - b);
  return { medianMs: Number(values[Math.floor(values.length / 2)].toFixed(3)), last };
}

// Warm up both branches before measuring.
await runOnce(false);
await runOnce(true);
const off = await measure(false);
const on = await measure(true);
assert.equal(off.last.count, 0, 'OFF must not record terminal task history');
assert.ok(on.last.count >= TASKS, 'ON must record completed task history');

console.log(`monitoring_perf: tasks=${TASKS} rounds=${ROUNDS}`);
console.log(`monitoring_perf: off_median_ms=${off.medianMs} history=${off.last.count}`);
console.log(`monitoring_perf: on_median_ms=${on.medianMs} history=${on.last.count}`);
console.log(`monitoring_perf: informational_on_over_off_pct=${off.medianMs > 0 ? (((on.medianMs / off.medianMs) - 1) * 100).toFixed(2) : 'n/a'}`);

M.ccall('flat_wasm_monitoring_set_enabled', null, ['number'], [1]);
M.ccall('flat_wasm_task_history_reset', null, [], []);
let stressRuns = 0;
while (stressRuns < 12) {
  const err = M._malloc(4096);
  let rc = M.ccall('flat_wasm_run_source', 'number', ['string', 'number', 'number'],
    [source, err, 4096], { async: true });
  if (rc && typeof rc.then === 'function') rc = await rc;
  const error = M.UTF8ToString(err);
  M._free(err);
  assert.equal(rc, 0, `stress run ${stressRuns + 1} failed: ${error}`);
  stressRuns++;
}
const stress = JSON.parse(M.ccall('flat_wasm_task_history_json', 'string', [], []));
assert.equal(stress.ok, true);
assert.equal(stress.tasks.length, 500, 'history must remain bounded to 500 records');
assert.ok(stress.dropped > 0, 'overflow must increment dropped counter');
console.log(`monitoring_perf: stress_runs=${stressRuns} retained=${stress.tasks.length} dropped=${stress.dropped}`);
console.log('monitoring_perf: PASS (informational timings; bounded history verified)');
