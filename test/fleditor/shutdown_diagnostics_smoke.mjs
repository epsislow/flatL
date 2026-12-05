import fs from 'node:fs';
import path from 'node:path';
const root = process.cwd();
const js = fs.readFileSync(path.join(root, 'docs/fleditor_site/js/fleditor.js'), 'utf8');
const html = fs.readFileSync(path.join(root, 'docs/fleditor_site/index.html'), 'utf8');
const css = fs.readFileSync(path.join(root, 'docs/fleditor_site/css/fleditor.css'), 'utf8');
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
  ['diagnostics escape telemetry text before HTML rendering', js.includes('const escapeHtml = function (value)')],
  ['diagnostics panel is scrollable and bounded', css.includes('.fleditor-shutdown-diagnostics') && css.includes('overflow: auto')],
];
let failed = 0;
for (const [label, ok] of checks) { console.log((ok ? 'PASS' : 'FAIL') + ' ' + label); if (!ok) failed++; }
if (failed) throw new Error('shutdown diagnostics smoke failed: ' + failed + '/' + checks.length);
console.log('OK: FLEditor shutdown diagnostics smoke (' + checks.length + ' checks)');
