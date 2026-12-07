import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const runtime = fs.readFileSync(path.join(root, 'src/common/flat_runtime.c'), 'utf8');
const docs = fs.readFileSync(path.join(root, 'doc_src/natives/uiweb.md'), 'utf8');
const example = fs.readFileSync(path.join(root, 'examples/advanced/uiweb/001_two_windows.fl'), 'utf8');
const exampleReadme = fs.readFileSync(path.join(root, 'examples/advanced/uiweb/README.md'), 'utf8');

// There is exactly one UI Task slot per runtime. This is a public contract,
// not a test-only restriction.
assert.match(runtime, /if \(runtime->ui_task_claimed \|\| runtime->ui_task_id != 0\)\s*\{[\s\S]*?return -3;/,
  'runtime must reject a second UI Task');

// uiweb.wait() is deliberately restricted to that dedicated task on every
// build target. In particular, do not add a FLAT_WASM_BUILD exception.
const waitFn = runtime.match(/static int runtime_task_native_uiweb_wait\(void \*user, uint64_t task_id, uint64_t ui_id\) \{[\s\S]*?\n\}/)?.[0];
assert.ok(waitFn, 'runtime UIWeb wait callback must exist');
assert.match(waitFn, /if \(!task \|\| !task->is_ui_task \|\| task->cleanup_owned\)/,
  'ordinary tasks must not be allowed to wait on UIWeb');
assert.doesNotMatch(waitFn, /#ifdef FLAT_WASM_BUILD[\s\S]*?!task->is_ui_task/,
  'WASM must not bypass the UI Task role check');

assert.match(docs, /task\.spawnUi\(\)[\s\S]*?uiweb\.create\(\)[\s\S]*?uiweb\.start\(\)[\s\S]*?uiweb\.wait\(ui\)/,
  'documentation must state that the UI Task owns create/start/wait');
assert.match(docs, /Ordinary tasks[\s\S]*?may update titles, content, JavaScript and close windows, and request[\s\S]*?uiweb\.stop\(ui\)/,
  'documentation must describe ordinary-task operations without wait');
assert.ok(example.includes('uiTask = task.spawnUi(#uiTask)'), 'example must spawn a dedicated UI Task');
assert.ok(example.includes('uiweb.wait(ui)'), 'example must wait from the UI Task');
assert.match(exampleReadme, /single UI Task role[\s\S]*?That task owns[\s\S]*?uiweb\.create\(\)`[\s\S]*?uiweb\.start\(\)`[\s\S]*?uiweb\.wait\(ui\)`/,
  'example guide must explain the single UI Task contract');

console.log('OK: UIWeb wait is UI-Task-only; ordinary tasks can request stop but cannot wait');
