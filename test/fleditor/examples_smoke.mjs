#!/usr/bin/env node
import fs from 'fs';
import os from 'os';
import { execFileSync } from 'child_process';
import path from 'path';
import { fileURLToPath } from 'url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(__dirname, '../..');
const examplesDir = path.join(repo, 'docs/fleditor_site/examples');
const manifest = JSON.parse(fs.readFileSync(path.join(examplesDir, 'manifest.json'), 'utf8'));

// Stop must be a real cooperative WASM cancellation request, not just a UI state change.
const editorSource = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor.js'), 'utf8');
const wasmSource = fs.readFileSync(path.join(repo, 'src/fleditor_wasm/flat_wasm.c'), 'utf8');
const runtimeSource = fs.readFileSync(path.join(repo, 'src/common/flat_runtime.c'), 'utf8');
const wasmMakefile = fs.readFileSync(path.join(repo, 'Makefile.wasm'), 'utf8');
for (const [label, condition] of [
  ['Run button switches to Stop', editorSource.includes("runBtn.textContent = running ? 'Stop' : 'Run'")],
  ['Stop invokes graceful WASM shutdown', editorSource.includes("ccall('flat_wasm_request_shutdown', 'number', ['number'], [2])")],
  ['shutdown report replaces Force Stop with Close Window', editorSource.includes('completeShutdownModal();') && editorSource.includes('shutdownCloseBtn') && editorSource.includes('onForceStop')],
  ['WASM exports legacy cancellation request', wasmMakefile.includes('_flat_wasm_request_cancel')],
  ['WASM exports graceful/forced shutdown request', wasmMakefile.includes('_flat_wasm_request_shutdown')],
  ['WASM cancellation is observed by scheduled runtime', runtimeSource.includes('flat_wasm_cancel_requested()')],
  ['WASM cancellation request is rejected when idle', wasmSource.includes('if (!g_run_active) return -1;')],
  ['terminal input is woken on Stop', editorSource.includes('if (ioPendingWake) finishIoWake(\'\', IO_PANIC_CANCEL)')],
  ['UIBASH live IME compositionupdate forwarding', editorSource.includes('uibashImeFlushCompositionData') &&
    editorSource.includes("'compositionupdate'")],
  ['UIBASH onData dedupes after incremental IME', editorSource.includes('uibashImeDedupeOnData')],
]) {
  if (!condition) throw new Error('missing execution cancellation behavior: ' + label);
}

if (!Array.isArray(manifest.files) || manifest.files.length < 3) {
  console.error('examples_smoke: manifest too small');
  process.exit(1);
}

const requiredDblmExamples = [
  'dblm/21_practical_workflow.fl',
  'dblm/26_storage_stats.fl',
  'dblm/products.jsonl',
  'dblm/README.MD',
];
for (const rel of requiredDblmExamples) {
  if (!manifest.files.includes(rel)) {
    throw new Error('examples_smoke: DBLM example is missing from manifest: ' + rel);
  }
}

for (const rel of manifest.files) {
  const fp = path.join(examplesDir, rel);
  if (!fs.existsSync(fp)) {
    console.error('examples_smoke: missing', rel);
    process.exit(1);
  }
}

// Regression guard: imported modules prefix their block labels. Ensure the
// paired TCP sample registers the prefixed labels that actually exist in the
// combined bytecode, rather than stale unprefixed local names.
const project = path.join(examplesDir, 'tcp_server_client/main.fl');
const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'flatl-example-smoke-'));
try {
  const bytecode = path.join(tmpDir, 'tcp_server_client.fb');
  execFileSync(path.join(repo, 'bin/flatl'), ['compile', '-o', bytecode, project], {
    cwd: repo,
    stdio: 'pipe',
  });
  const dump = execFileSync(path.join(repo, 'bin/fbdump'), [bytecode], {
    cwd: repo,
    encoding: 'utf8',
  });
  const requiredLabels = [
    '#srv_onConnection', '#srv_onReceive',
    '#cli_onReceive', '#cli_onError',
  ];
  for (const label of requiredLabels) {
    if (!dump.includes('label=' + label)) {
      throw new Error('compiled TCP example is missing handler ' + label);
    }
  }
  const requiredRegistrations = [
    "#srv_onConnection, state)", "#srv_onReceive, peer, state)",
    "#cli_onReceive, state)", "#cli_onError, state)",
  ];
  for (const registration of requiredRegistrations) {
    if (!dump.includes(registration)) {
      throw new Error('TCP example does not register prefixed handler: ' + registration);
    }
  }
  const clientSource = fs.readFileSync(path.join(examplesDir, 'tcp_server_client/client.fl'), 'utf8');
  if (clientSource.includes("'open', #cli_onOpen")) {
    throw new Error('TCP client subscribes to an open event that virtual tcpConnect publishes synchronously');
  }
  if (!(clientSource.indexOf("'receive', #cli_onReceive") < clientSource.indexOf("sockets.tcpSend(socket"))) {
    throw new Error('TCP client must subscribe to receive before sending its request');
  }
  const serverSource = fs.readFileSync(path.join(examplesDir, 'tcp_server_client/server.fl'), 'utf8');
  for (const [file, source] of [['server.fl', serverSource], ['client.fl', clientSource]]) {
    for (const block of ['#start(state)', '#stop(state)']) {
      const start = source.indexOf(block);
      if (start < 0) throw new Error(file + ' is missing ' + block);
      const next = source.indexOf('\n#', start + block.length);
      const body = source.slice(start, next < 0 ? source.length : next);
      if (!/\n  return\s*$/.test(body)) {
        throw new Error(file + ' ' + block + ' must return to its caller (OK terminates the task)');
      }
    }
  }
  const mainSource = fs.readFileSync(project, 'utf8');
  if (!(mainSource.indexOf('task.sleep(10)') < mainSource.indexOf('call #srv_stop(state)') &&
        mainSource.indexOf('call #srv_stop(state)') < mainSource.indexOf('call #cli_stop(state)'))) {
    throw new Error('TCP sample must let receive handlers drain and stop the server before closing the client');
  }
  if (!runtimeSource.includes('runtime_event_unsubscribe_all_idle')) {
    throw new Error('scheduled runtime cleanup must release idle event subscriptions after cancellation');
  }
} catch (error) {
  console.error('examples_smoke: TCP imported-module handler regression:', error.message);
  process.exitCode = 1;
} finally {
  fs.rmSync(tmpDir, { recursive: true, force: true });
}

if (process.exitCode !== 1) {
  console.log('OK: fleditor examples smoke (' + manifest.files.length + ' files; TCP handlers and Stop control checked)');
}
