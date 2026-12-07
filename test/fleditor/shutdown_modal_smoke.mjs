#!/usr/bin/env node
import fs from 'fs';
import path from 'path';
import { fileURLToPath } from 'url';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const editor = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor.js'), 'utf8');
const html = fs.readFileSync(path.join(repo, 'docs/fleditor_site/index.html'), 'utf8');
const css = fs.readFileSync(path.join(repo, 'docs/fleditor_site/css/fleditor.css'), 'utf8');
const wasm = fs.readFileSync(path.join(repo, 'src/fleditor_wasm/flat_wasm.c'), 'utf8');
const common = fs.readFileSync(path.join(repo, 'src/common/flat_runtime.c'), 'utf8');
const header = fs.readFileSync(path.join(repo, 'include/flat_wasm.h'), 'utf8');
const makefile = fs.readFileSync(path.join(repo, 'Makefile.wasm'), 'utf8');

const checks = [
  ['Stop opens graceful shutdown modal', editor.includes("shutdownModal.showModal()")],
  ['graceful Stop sends DRAIN mode', editor.includes("ccall('flat_wasm_request_shutdown', 'number', ['number'], [1])")],
  ['modal reports live task and subscription counts', editor.includes("snapshot.subscriptions") && editor.includes("tasks.waiting")],
  ['modal cannot be dismissed with Escape while running', editor.includes("shutdownModal.addEventListener('cancel', (event) => event.preventDefault())")],
  ['shutdown report remains open after run finalization', editor.includes('completeShutdownModal();')],
  ['Force Stop wakes pending terminal input', editor.includes("finishIoWake('', IO_PANIC_CANCEL)")],
  ['modal exposes Force Stop during graceful shutdown and Close Window after completion', html.includes('id="shutdownModal"') && html.includes('id="shutdownForceBtn"') && html.includes('id="shutdownCloseBtn"')],
  ['Force Stop requests runtime cancellation', editor.includes('function onForceStop()') && editor.includes("ccall('flat_wasm_request_shutdown', 'number', ['number'], [2])")],
  ['Force Stop remains available only while shutdown is in progress', editor.includes("shutdownForceBtn.addEventListener('click', onForceStop)") && editor.includes('shutdownForceBtn.hidden = true') && editor.includes('shutdownForceBtn.hidden = false')],
  ['Close Window is shown only after shutdown completes', editor.includes('shutdownCloseBtn.hidden = false') && editor.includes('shutdownCloseBtn.hidden = true')],
  ['modal has visible shutdown status styles', css.includes('.fleditor-shutdown-tasks')],
  ['WASM wrapper exposes graceful shutdown', wasm.includes('int flat_wasm_request_shutdown(int mode)')],
  ['runtime bridge forwards shutdown mode to active run', common.includes('flat_runtime_wasm_shutdown_request(FlatRuntimeShutdownMode mode)')],
  ['cancelled subscriptions no longer keep graceful drain alive', common.includes('(!sub->source_closed && !sub->cancel_requested)')],
  ['WASM header declares shutdown request', header.includes('int flat_wasm_request_shutdown(int mode);')],
  ['WASM linker exports shutdown request', makefile.includes('_flat_wasm_request_shutdown')],
  ['bounded task history can be enabled for shutdown report independently', editor.includes('flat_wasm_task_history_set_enabled') && wasm.includes('flat_wasm_task_history_set_enabled')],
  ['runtime has an independent task-history capture switch', common.includes('flat_runtime_wasm_task_history_set_enabled') && header.includes('flat_wasm_task_history_set_enabled') && makefile.includes('_flat_wasm_task_history_set_enabled')],
  ['shutdown report summarizes completed, failed and cancelled tasks', editor.includes('counts.completed') && editor.includes('counts.failed') && editor.includes('counts.cancelled')],
  ['shutdown report lists terminal task details after run completion', editor.includes('Task shutdown report (') && editor.includes('durationMs')],
  ['Close Window restores the Monitoring history preference', editor.includes("shutdownCloseBtn.addEventListener('click', closeShutdownModal)") && editor.includes('isMonitoringEnabled() ? 1 : 0')],
];
for (const [label, ok] of checks) {
  if (!ok) throw new Error('shutdown modal smoke failed: ' + label);
}
console.log('OK: FLEditor graceful shutdown modal smoke (' + checks.length + ' checks)');
