import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const require = createRequire(import.meta.url);
const Host = require(path.join(root, 'docs/fleditor_site/js/fleditor-uiweb.js'));
const runtime = fs.readFileSync(path.join(root, 'src/common/flat_runtime.c'), 'utf8');
const taskHeader = fs.readFileSync(path.join(root, 'include/flat_task_native.h'), 'utf8');
const nativeUiWeb = fs.readFileSync(path.join(root, 'src/lib/mod_uiweb.c'), 'utf8');

const events = [];
const host = new Host({
  presentationMode: 'popup',
  onEvent: (event) => events.push(event),
});
const first = host.createWindow({ title: 'First' });
const second = host.createWindow({ title: 'Second' });
assert.equal(host.start(), true);
assert.equal(host.getRuntimeState(), 'running');

// Closing one of two windows must not satisfy uiweb.wait().
assert.equal(host.closeWindow(first), true);
assert.equal(host.getRuntimeState(), 'running');
assert.ok(events.some((e) => e.windowId === first && e.name === 'close'));

// Closing the final live window transitions the host before its close event
// is consumed by the FlatL scheduler. That ordering is required by wait().
assert.equal(host.closeWindow(second), true);
assert.equal(host.getRuntimeState(), 'stopped');
assert.ok(events.some((e) => e.windowId === second && e.name === 'close'));

// Explicit stop also closes every remaining window and transitions to stopped.
host.reset();
const a = host.createWindow({ title: 'A' });
const b = host.createWindow({ title: 'B' });
host.start();
host.stop();
assert.equal(host.getRuntimeState(), 'stopped');
assert.equal(host.getWindowState(a), 'closed');
assert.equal(host.getWindowState(b), 'closed');

// Scheduler wake-up contract: all eligible waiters are made runnable only
// after the backend reports stopped; cleanup/worker-owned tasks are excluded.
assert.match(runtime, /static void runtime_uiweb_wake_waiters\(FlatRuntime \*runtime\)[\s\S]*?if \(state != 2\) return;[\s\S]*?for \(task = runtime->tasks; task; task = task->next\)[\s\S]*?task->waiting_uiweb && task->state == FLAT_TASK_WAITING[\s\S]*?!task->cleanup_owned && !task->dispatch.worker_owned[\s\S]*?task->waiting_uiweb = 0;[\s\S]*?RUNTIME_TASK_SET_STATE\(task, FLAT_TASK_RUNNABLE\)/);
assert.match(runtime, /strcmp\(event \? event->event_name : "", "close"\) == 0\)[\s\S]*?runtime_uiweb_wake_waiters\(runtime\)/,
  'close event dispatch must trigger UIWeb waiter reevaluation');
assert.match(nativeUiWeb, /rc == 1 && op == 1[\s\S]*?retry_requested = 1;[\s\S]*?yield_requested = 1/,
  'uiweb.wait must cooperatively yield while runtime remains running');
assert.match(taskHeader, /uiweb_wait/, 'task bridge must expose UIWeb wait');

host.destroy();
console.log('OK: UIWeb wait wake-up contract (single close, final close, explicit stop, scheduler waiters)');
