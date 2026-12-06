import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const Bridge = require(path.join(root, 'docs/fleditor_site/js/fleditor-uiweb-wasm.js'));

const calls = [];
const errors = [];
let rc = 0;
const module = {
  ccall(name, returnType, argTypes, args) {
    calls.push({ name, returnType, argTypes, args });
    return rc;
  },
};
const bridge = new Bridge({ getModule: () => module, onError: (reason) => errors.push(reason) });

assert.equal(bridge.forward({ windowId: 7, name: 'mail.selected', payload: { id: 42, unread: false } }), true);
assert.deepEqual(calls[0], {
  name: 'flat_wasm_uiweb_event',
  returnType: 'number',
  argTypes: ['number', 'string', 'string'],
  args: [7, 'mail.selected', '{"id":42,"unread":false}'],
});
assert.equal(bridge.forward({ windowId: 7, name: 'close', payload: null }), true);
assert.equal(calls[1].args[2], 'null');

assert.equal(bridge.forward({ windowId: 0, name: 'invalid', payload: null }), false);
assert.equal(errors.at(-1), 'uiweb.event.invalid');
assert.equal(bridge.forward({ windowId: 7, name: 'x'.repeat(48), payload: null }), false);
assert.equal(errors.at(-1), 'uiweb.event.invalid');
const cyclic = {}; cyclic.self = cyclic;
assert.equal(bridge.forward({ windowId: 7, name: 'cyclic', payload: cyclic }), false);
assert.equal(errors.at(-1), 'uiweb.event.payload.not-json');
assert.equal(bridge.forward({ windowId: 7, name: 'huge', payload: 'x'.repeat(64 * 1024) }), false);
assert.equal(errors.at(-1), 'uiweb.event.payload.limit');

rc = -3;
assert.equal(bridge.forward({ windowId: 7, name: 'queue.full', payload: null }), false);
assert.equal(errors.at(-1), 'uiweb.event.queue-full');

const notReady = new Bridge({ getModule: () => null, onError: (reason) => errors.push(reason) });
assert.equal(notReady.forward({ windowId: 7, name: 'late', payload: null }), false);
assert.equal(errors.at(-1), 'uiweb.wasm.not-ready');

console.log('OK: UIWeb WASM event bridge (window identity, JSON payload, bounds, unavailable runtime, backpressure errors)');
