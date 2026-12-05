import fs from 'node:fs';
import path from 'node:path';
const root = process.cwd();
const js = fs.readFileSync(path.join(root, 'docs/fleditor_site/js/fleditor.js'), 'utf8');
const html = fs.readFileSync(path.join(root, 'docs/fleditor_site/index.html'), 'utf8');
const css = fs.readFileSync(path.join(root, 'docs/fleditor_site/css/fleditor.css'), 'utf8');
const runtimeHeader = fs.readFileSync(path.join(root, 'include/flat_runtime.h'), 'utf8');
const runtimeSource = fs.readFileSync(path.join(root, 'src/common/flat_runtime.c'), 'utf8');
const wasmBridge = fs.readFileSync(path.join(root, 'src/fleditor_wasm/flat_wasm.c'), 'utf8');
const checks = [
  ['shutdown modal includes diagnostics summary', html.includes('id="shutdownDiagnosticsSummary"')],
  ['shutdown modal includes task blocker list', html.includes('id="shutdownDiagnosticsTasks"')],
  ['shutdown modal includes subscription blocker list', html.includes('id="shutdownDiagnosticsSubscriptions"')],
  ['diagnostics calculate elapsed shutdown time', js.includes('Date.now() - shutdownStartedAt')],
  ['diagnostics classify waiting tasks', js.includes("Number(task.state) === 4")],
  ['diagnostics distinguish timer waits', js.includes("Waiting · timer")],
  ['diagnostics expose waiting task dependency', js.includes("Waiting · task #")],
  ['diagnostics show source subscription ID', js.includes("subscription #" + "' + Number(task.sourceSubscriptionId)")],
  ['diagnostics include active subscription work', js.includes('activeSubscriptions') && js.includes('sub.activeHandlers') && js.includes('sub.queued')],
  ['task history telemetry carries VM termination and diagnostic', /int termination;\s+char diagnostic\[256\];/.test(runtimeHeader) && runtimeSource.includes('task->result.termination') && runtimeSource.includes('task->result.diagnostic')],
  ['WASM task-history JSON exports escaped termination details', wasmBridge.includes('\\\"termination\\\":%d') && wasmBridge.includes('\\\"diagnostic\\\":\\\"') && wasmBridge.includes('\\\\u%04x')],
  ['diagnostics expose VM termination classification', js.includes('terminationLabel') && js.includes('Termination: ')],
  ['diagnostics render escaped VM diagnostic text', js.includes('task.diagnostic') && js.includes('escapeHtml(diagnostic)')],
  ['diagnostics escape telemetry text before HTML rendering', js.includes('const escapeHtml = function (value)')],
  ['diagnostics panel is scrollable and bounded', css.includes('.fleditor-shutdown-diagnostics') && css.includes('overflow: auto')],
];
let failed = 0;
for (const [label, ok] of checks) { console.log((ok ? 'PASS' : 'FAIL') + ' ' + label); if (!ok) failed++; }
if (failed) throw new Error('shutdown diagnostics smoke failed: ' + failed + '/' + checks.length);
console.log('OK: FLEditor shutdown diagnostics smoke (' + checks.length + ' checks)');
