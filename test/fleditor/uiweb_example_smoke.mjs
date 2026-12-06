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

assert.equal(editorCopy, source, 'FLEditor copy must match the source example');
assert.ok(manifest.files.includes('advanced/uiweb/001_two_windows.fl'), 'example must be in FLEditor picker');
for (const [label, needle] of [
  ['dedicated application task', 'uiTask = task.spawn(#uiTask)'],
  ['two explicit windows', 'dashboard = uiweb.create()\n  details = uiweb.create()'],
  ['first popup HTML', 'uiweb.html(dashboard, dashboardHtml)'],
  ['second popup HTML', 'uiweb.html(details, detailsHtml)'],
  ['UIWeb start', 'ui = uiweb.start()'],
  ['dashboard event subscription', "task.spawnFor(dashboard, 'uiweb', 'dashboard.increment'"],
  ['FlatL-to-second-window update', 'uiweb.evaljs(detailsWindow, javascript)'],
  ['UI runtime wait', 'uiweb.wait(ui)'],
  ['UI runtime stop', 'uiweb.stop(ui)'],
]) assert.ok(source.includes(needle), 'missing ' + label);

assert.match(nativeUse, /#ifdef FLAT_WASM_BUILD[\s\S]*?FLAT_NATIVE_MODULE_UIWEB[\s\S]*?#endif/,
  'compiler must recognize uiweb only in WASM builds');
assert.match(nativeMods, /#ifdef FLAT_WASM_BUILD[\s\S]*?FLAT_NATIVE_MODULE_UIWEB[\s\S]*?#endif/,
  'native module availability must keep uiweb WASM-only');

console.log('OK: UIWeb FlatL two-window example, FLEditor copy, event flow and WASM-only module gate');
