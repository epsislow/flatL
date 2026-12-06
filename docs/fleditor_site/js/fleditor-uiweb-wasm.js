/* Bridge UIWeb host events into the active FlatL/WASM runtime. */
(function (root, factory) {
  'use strict';
  const api = factory();
  if (typeof module === 'object' && module.exports) module.exports = api;
  root.FleditorUiWebWasmBridge = api;
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
  'use strict';

  const MAX_EVENT_NAME = 47; // task.spawnFor currently accepts at most 47 bytes/chars.
  const MAX_PAYLOAD_JSON = 64 * 1024;

  class FleditorUiWebWasmBridge {
    constructor(options) {
      const opts = options || {};
      this.getModule = typeof opts.getModule === 'function' ? opts.getModule : function () { return null; };
      this.onError = typeof opts.onError === 'function' ? opts.onError : function () {};
    }

    forward(event) {
      if (!event || !Number.isSafeInteger(event.windowId) || event.windowId <= 0 ||
          typeof event.name !== 'string' || !event.name || event.name.length > MAX_EVENT_NAME) {
        this.onError('uiweb.event.invalid');
        return false;
      }
      let payloadJson;
      try {
        payloadJson = JSON.stringify(event.payload === undefined ? null : event.payload);
      } catch (_error) {
        this.onError('uiweb.event.payload.not-json');
        return false;
      }
      if (typeof payloadJson !== 'string' || payloadJson.length > MAX_PAYLOAD_JSON) {
        this.onError('uiweb.event.payload.limit');
        return false;
      }
      const module = this.getModule();
      if (!module || typeof module.ccall !== 'function') {
        this.onError('uiweb.wasm.not-ready');
        return false;
      }
      try {
        const rc = module.ccall('flat_wasm_uiweb_event', 'number',
          ['number', 'string', 'string'], [event.windowId, event.name, payloadJson]);
        if (typeof rc !== 'number' || rc < 0) {
          this.onError(rc === -3 ? 'uiweb.event.queue-full' : 'uiweb.event.enqueue-failed');
          return false;
        }
        return true;
      } catch (_error) {
        this.onError('uiweb.wasm.event-call-failed');
        return false;
      }
    }
  }

  return FleditorUiWebWasmBridge;
});
