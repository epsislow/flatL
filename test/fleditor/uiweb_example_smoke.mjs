import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const sourcePath = 'examples/advanced/uiweb/001_two_windows.fl';
const editorPath = 'docs/fleditor_site/examples/advanced/uiweb/001_two_windows.fl';
const source = fs.readFileSync(path.join(root, sourcePath), 'utf8');
const editorCopy = fs.readFileSync(path.join(root, editorPath), 'utf8');
const manifest = JSON.parse(fs.readFileSync(path.join(root, 'docs/fleditor_site/examples/manifest.json'), 'utf8'));
const nativeUse = fs.readFileSync(path.join(root, 'src/common/native_use.c'), 'utf8');
const nativeMods = fs.readFileSync(path.join(root, 'src/lib/native_mods.c'), 'utf8');
const nativeHeader = fs.readFileSync(path.join(root, 'include/flat_native.h'), 'utf8');
const nativeDispatch = fs.readFileSync(path.join(root, 'src/lib/native_dispatch.c'), 'utf8');
const nativeRegistry = fs.readFileSync(path.join(root, 'src/lib/native_registry.c'), 'utf8');
const taskBridgeHeader = fs.readFileSync(path.join(root, 'include/flat_task_native.h'), 'utf8');
const runtimeSource = fs.readFileSync(path.join(root, 'src/common/flat_runtime.c'), 'utf8');
const wasmSource = fs.readFileSync(path.join(root, 'src/fleditor_wasm/flat_wasm.c'), 'utf8');

assert.equal(editorCopy, source, 'FLEditor copy must match the source example');
assert.ok(manifest.files.includes('advanced/uiweb/001_two_windows.fl'), 'example must be in FLEditor picker');
for (const [label, needle] of [
  ['dedicated scheduler UI task', 'uiTask = task.spawnUi(#uiTask)'],
  ['two explicit windows', 'dashboard = uiweb.create()\n  details = uiweb.create()'],
  ['explicit window titles', "uiweb.title(dashboard, 'Dashboard')\n  uiweb.title(details, 'Details')"],
  ['first popup HTML', 'uiweb.html(dashboard, dashboardHtml)'],
  ['second popup HTML', 'uiweb.html(details, detailsHtml)'],
  ['UIWeb start', 'ui = uiweb.start()'],
  ['dashboard event subscription', "task.spawnFor(dashboard, 'uiweb', 'dashboard.increment'"],
  ['FlatL-to-second-window update', 'uiweb.evaljs(detailsWindow, javascript)'],
  ['UI runtime wait', 'uiweb.wait(ui)'],
  ['UI runtime stop', 'uiweb.stop(ui)'],
]) assert.ok(source.includes(needle), 'missing ' + label);

assert.match(nativeUse, /#if defined\(FLAT_WASM_BUILD\) \|\| defined\(FLAT_UIWEB_WINDOWS_BACKEND\)[\s\S]*?FLAT_NATIVE_MODULE_UIWEB[\s\S]*?#endif/,
  'compiler must recognize uiweb only in WASM builds or when the Windows UIWeb backend is enabled');
assert.match(nativeMods, /#if defined\(FLAT_WASM_BUILD\) \|\| defined\(FLAT_UIWEB_WINDOWS_BACKEND\)[\s\S]*?FLAT_NATIVE_MODULE_UIWEB[\s\S]*?#endif/,
  'native module availability must match the WASM and Windows UIWeb build gates');
assert.match(nativeHeader, /FLAT_NATIVE_UIWEB_TITLE/, 'uiweb.title must have a stable native ID');
assert.ok(nativeRegistry.includes('META_SIG("uiweb", "title", "uiweb.title(windowId, title)")'), 'uiweb.title must be registered');
assert.match(nativeDispatch, /FLAT_NATIVE_UIWEB_TITLE\) return flat_native_uiweb_title/, 'uiweb.title must be dispatched');
assert.match(taskBridgeHeader, /uiweb_title/, 'uiweb.title must be represented in the task bridge');
assert.match(runtimeSource, /runtime_task_native_uiweb_title[\s\S]*?flat_wasm_uiweb_host_title/, 'runtime must bridge uiweb.title to WASM');
assert.match(wasmSource, /flat_wasm_uiweb_host_title[\s\S]*?host\.setTitle/, 'WASM must route title to the browser host');

console.log('OK: UIWeb FlatL two-window example, FLEditor copy, event flow and WASM/Windows module gate');
