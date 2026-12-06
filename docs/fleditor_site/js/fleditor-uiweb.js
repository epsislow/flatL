/* FLEditor UIWeb browser host. The WASM bridge will call this host in a later slice. */
(function (root, factory) {
  'use strict';
  const api = factory();
  if (typeof module === 'object' && module.exports) module.exports = api;
  root.FleditorUiWebHost = api;
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
  'use strict';

  const CHANNEL = 'flatl-uiweb';
  const VERSION = 1;
  const MAX_EVENT_NAME = 47;

  function makeNonce(random) {
    const bytes = new Uint8Array(16);
    let secureRandom = false;
    if (random && typeof random.getRandomValues === 'function') {
      try { random.getRandomValues(bytes); secureRandom = true; } catch (_e) {}
    }
    if (!secureRandom) {
      for (let i = 0; i < bytes.length; i += 1) bytes[i] = Math.floor(Math.random() * 256);
    }
    return Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
  }

  class FleditorUiWebHost {
    constructor(options) {
      const opts = options || {};
      this.window = opts.window || (typeof window !== 'undefined' ? window : null);
      this.document = opts.document || (this.window && this.window.document) || null;
      this.dialog = opts.dialog || null;
      this.list = opts.list || null;
      this.count = opts.count || null;
      this.status = opts.status || null;
      this.openButton = opts.openButton || null;
      this.cancelButton = opts.cancelButton || null;
      this.popupScriptUrl = opts.popupScriptUrl || 'js/fleditor-uiweb-popup.js';
      this.MessageChannel = opts.MessageChannel || (this.window && this.window.MessageChannel) ||
        (typeof MessageChannel !== 'undefined' ? MessageChannel : null);
      this.onEvent = typeof opts.onEvent === 'function' ? opts.onEvent : function () {};
      this.onWindowState = typeof opts.onWindowState === 'function' ? opts.onWindowState : function () {};
      this.nextWindowId = 1;
      this.runtimeNonce = makeNonce(this.window && this.window.crypto);
      this.windows = new Map();
      this.initialWindows = [];
      this.started = false;
      this.stopped = false;
      this.currentGroup = null;
      this._boundMessage = this._onWindowMessage.bind(this);
      this._boundOpen = this.approveCurrentGroup.bind(this);
      this._boundCancel = this.rejectCurrentGroup.bind(this);
      this._boundDialogCancel = (event) => {
        if (event && typeof event.preventDefault === 'function') event.preventDefault();
        this.rejectCurrentGroup();
      };
      if (this.window && this.window.addEventListener) {
        this.window.addEventListener('message', this._boundMessage);
      }
      if (this.openButton && this.openButton.addEventListener) this.openButton.addEventListener('click', this._boundOpen);
      if (this.cancelButton && this.cancelButton.addEventListener) this.cancelButton.addEventListener('click', this._boundCancel);
      if (this.dialog && this.dialog.addEventListener) this.dialog.addEventListener('cancel', this._boundDialogCancel);
    }

    createWindow(options) {
      if (this.stopped) throw new Error('uiweb.runtime.stopped');
      const opts = options || {};
      const windowId = this.nextWindowId++;
      const record = {
        windowId,
        title: typeof opts.title === 'string' && opts.title.trim() ? opts.title.trim() : 'Window' + windowId,
        html: typeof opts.html === 'string' ? opts.html : '',
        htmlSet: typeof opts.html === 'string',
        state: 'pending',
        popup: null,
        port: null,
        nonce: makeNonce(this.window && this.window.crypto),
        handshakeTimer: null,
        groupId: 0,
        error: '',
      };
      this.windows.set(windowId, record);
      this._notifyState(record);
      if (this.started) this._queueWindow(record);
      else this.initialWindows.push(record);
      return windowId;
    }

    start() {
      if (this.stopped) throw new Error('uiweb.runtime.stopped');
      if (this.started) return false;
      this.started = true;
      if (this.initialWindows.length) {
        const initial = this.initialWindows.splice(0);
        this._showGroup(initial);
      }
      return true;
    }

    setHtml(windowId, html) {
      const record = this._getWindow(windowId);
      if (typeof html !== 'string') throw new TypeError('uiweb.html.value');
      record.html = html;
      record.htmlSet = true;
      if (record.state === 'open') this._send(record, { type: 'html', html });
      else if (record.state !== 'pending' && record.state !== 'opening' && record.state !== 'connecting') {
        throw new Error('uiweb.window.not-open');
      }
      return true;
    }

    evalJs(windowId, javascript, requestId) {
      const record = this._getWindow(windowId);
      if (typeof javascript !== 'string') throw new TypeError('uiweb.evaljs.value');
      if (record.state !== 'open') throw new Error('uiweb.window.not-open');
      this._send(record, { type: 'evaljs', code: javascript, requestId: requestId == null ? 0 : requestId });
      return true;
    }

    closeWindow(windowId) {
      const record = this._getWindow(windowId);
      this._disposeWindow(record, 'closed');
      return true;
    }

    stop(silent) {
      if (this.stopped) return false;
      this.stopped = true;
      this.started = false;
      this.initialWindows.length = 0;
      this.currentGroup = null;
      this._hideDialog();
      for (const record of this.windows.values()) this._disposeWindow(record, 'closed', !!silent);
      return true;
    }

    reset() {
      this.stop();
      this.windows.clear();
      this.initialWindows.length = 0;
      this.currentGroup = null;
      this.started = false;
      this.stopped = false;
      this.nextWindowId = 1;
      this.runtimeNonce = makeNonce(this.window && this.window.crypto);
      this._hideDialog();
      return true;
    }

    destroy() {
      this.stop();
      if (this.window && this.window.removeEventListener) this.window.removeEventListener('message', this._boundMessage);
      if (this.openButton && this.openButton.removeEventListener) this.openButton.removeEventListener('click', this._boundOpen);
      if (this.cancelButton && this.cancelButton.removeEventListener) this.cancelButton.removeEventListener('click', this._boundCancel);
      if (this.dialog && this.dialog.removeEventListener) this.dialog.removeEventListener('cancel', this._boundDialogCancel);
    }

    getWindowState(windowId) {
      return this._getWindow(windowId).state;
    }

    getRuntimeState() {
      return this.stopped ? 'stopped' : this.started ? 'running' : 'created';
    }

    _getWindow(windowId) {
      if (!Number.isSafeInteger(windowId) || windowId <= 0) throw new TypeError('uiweb.window.invalid-id');
      const record = this.windows.get(windowId);
      if (!record) throw new Error('uiweb.window.unknown');
      return record;
    }

    _queueWindow(record) {
      if (this.currentGroup) {
        this.currentGroup.records.push(record);
        record.groupId = this.currentGroup.id;
        this._renderGroup();
      } else {
        this._showGroup([record]);
      }
    }

    _showGroup(records) {
      if (!records.length) return;
      this.currentGroup = { id: records[0].windowId, records: records.slice(), retryOnly: false };
      for (const record of records) record.groupId = this.currentGroup.id;
      this._renderGroup();
      if (this.dialog && !this.dialog.open && typeof this.dialog.showModal === 'function') this.dialog.showModal();
    }

    _renderGroup() {
      const group = this.currentGroup;
      if (!group) return;
      const records = group.records;
      const blocked = records.filter((r) => r.state === 'blocked');
      if (this.list) {
        while (this.list.firstChild) this.list.removeChild(this.list.firstChild);
        for (const record of records) {
          const item = this.document.createElement('li');
          const title = this.document.createElement('strong');
          title.textContent = record.title;
          const detail = this.document.createElement('span');
          detail.textContent = 'Window ' + record.windowId + (record.state === 'blocked' ? ' — ' + (record.error || 'popup blocked') : '');
          item.appendChild(title);
          item.appendChild(detail);
          this.list.appendChild(item);
        }
      }
      if (this.count) this.count.textContent = records.length + (records.length === 1 ? ' window requested' : ' windows requested');
      const pending = records.filter((r) => r.state === 'pending');
      if (this.openButton) this.openButton.textContent = blocked.length && pending.length
        ? 'Retry / open windows (' + records.length + ')'
        : blocked.length
          ? 'Retry blocked popups (' + blocked.length + ')'
          : 'Open all windows (' + records.length + ')';
      if (this.status) this.status.textContent = blocked.length
        ? blocked.length + ' popup' + (blocked.length === 1 ? ' could not be opened' : 's could not be opened') + '. Allow popups in your browser and retry.'
        : 'Each window will open in a separate browser popup, subject to your browser settings.';
    }

    approveCurrentGroup() {
      const group = this.currentGroup;
      if (!group || !this.window || typeof this.window.open !== 'function') return false;
      const candidates = group.records.filter((record) => record.state === 'pending' || record.state === 'blocked');
      const blocked = [];
      // Do not await or schedule anything before these calls: they must remain in the click gesture.
      for (const record of candidates) {
        let popup = null;
        record.error = '';
        try {
          popup = this.window.open('about:blank', 'flatl_uiweb_' + this.runtimeNonce + '_' + record.windowId, 'popup,width=960,height=720');
        } catch (_e) {
          popup = null;
        }
        if (!popup) {
          record.state = 'blocked';
          record.error = 'popup blocked by browser';
          blocked.push(record);
          this._notifyState(record);
          continue;
        }
        record.popup = popup;
        record.state = 'opening';
        this._notifyState(record);
        try {
          this._writePopupShell(record);
          if (record.handshakeTimer != null && this.window.clearTimeout) this.window.clearTimeout(record.handshakeTimer);
          if (this.window.setTimeout) {
            record.handshakeTimer = this.window.setTimeout(() => {
              if (record.state === 'opening') {
                record.state = 'blocked';
                record.error = 'popup did not initialize';
                this._disposePopupOnly(record);
                this._notifyState(record);
                this._queueWindow(record);
              }
            }, 12000);
          }
        } catch (_writeError) {
          record.state = 'blocked';
          record.error = 'popup could not be initialized';
          this._disposePopupOnly(record);
          blocked.push(record);
          this._notifyState(record);
        }
      }
      group.records = blocked;
      if (blocked.length) {
        group.retryOnly = true;
        this._renderGroup();
        if (this.dialog && !this.dialog.open && typeof this.dialog.showModal === 'function') this.dialog.showModal();
      } else {
        this.currentGroup = null;
        this._hideDialog();
      }
      return true;
    }

    rejectCurrentGroup() {
      const group = this.currentGroup;
      if (!group) return false;
      this.currentGroup = null;
      for (const record of group.records) this._disposeWindow(record, 'rejected');
      this._hideDialog();
      return true;
    }

    _writePopupShell(record) {
      const popup = record.popup;
      if (!popup || !popup.document) throw new Error('uiweb.popup.document');
      popup.name = 'flatl-uiweb:' + record.windowId + ':' + record.nonce;
      const scriptUrl = new URL(this.popupScriptUrl, this.document ? this.document.baseURI : this.window.location.href).href;
      const safeUrl = this._escapeHtml(scriptUrl);
      popup.document.open();
      popup.document.write('<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>' +
        this._escapeHtml(record.title) + '</title><script src="' + safeUrl + '"><\/script></head><body><p>Connecting to FlatL UIWeb…</p></body></html>');
      popup.document.close();
    }

    _onWindowMessage(event) {
      const data = event && event.data;
      if (!data || data.channel !== CHANNEL || data.version !== VERSION || data.type !== 'ready') return;
      const record = this.windows.get(data.windowId);
      if (!record || record.popup !== event.source || record.nonce !== data.nonce || record.state !== 'opening') return;
      if (!this.window || !this.window.location || event.origin !== this.window.location.origin) return;
      // A popup can navigate before its bootstrap runs. Verify that it is still
      // same-origin before transferring the private MessagePort.
      try { void record.popup.document; } catch (_crossOriginPopup) { return; }
      if (!this.MessageChannel) {
        record.state = 'blocked';
        record.error = 'MessageChannel is unavailable';
        this._disposePopupOnly(record);
        this._notifyState(record);
        this._queueWindow(record);
        return;
      }
      if (record.handshakeTimer != null && this.window.clearTimeout) this.window.clearTimeout(record.handshakeTimer);
      record.handshakeTimer = null;
      const channel = new this.MessageChannel();
      record.port = channel.port1;
      record.port.onmessage = (messageEvent) => this._onPortMessage(record, messageEvent && messageEvent.data);
      if (record.port.start) record.port.start();
      record.state = 'connecting';
      this._notifyState(record);
      try {
        record.popup.postMessage({ channel: CHANNEL, version: VERSION, type: 'connect', windowId: record.windowId, nonce: record.nonce }, '*', [channel.port2]);
        if (this.window.setTimeout) {
          record.handshakeTimer = this.window.setTimeout(() => {
            if (record.state === 'connecting') {
              record.state = 'blocked';
              record.error = 'popup channel did not initialize';
              this._disposePopupOnly(record);
              this._notifyState(record);
              this._queueWindow(record);
            }
          }, 8000);
        }
      } catch (_e) {
        record.state = 'blocked';
        record.error = 'popup channel setup failed';
        this._disposePopupOnly(record);
        this._notifyState(record);
        this._queueWindow(record);
      }
    }

    _onPortMessage(record, data) {
      if (!data || typeof data !== 'object' || data.channel !== CHANNEL ||
          data.version !== VERSION || data.windowId !== record.windowId) return;
      if (data.type === 'ready' && data.windowId === record.windowId && record.state === 'connecting') {
        if (record.handshakeTimer != null && this.window && this.window.clearTimeout) this.window.clearTimeout(record.handshakeTimer);
        record.handshakeTimer = null;
        record.state = 'open';
        this._notifyState(record);
        if (record.htmlSet) this._send(record, { type: 'html', html: record.html });
        return;
      }
      if (data.type === 'event' && typeof data.name === 'string' && data.name.length > 0 && data.name.length <= MAX_EVENT_NAME) {
        this.onEvent({ windowId: record.windowId, name: data.name, payload: data.payload });
        return;
      }
      if (data.type === 'result' && Number.isSafeInteger(data.requestId)) {
        this.onEvent({ windowId: record.windowId, name: 'uiweb.evaljs.result', payload: data });
        return;
      }
      if (data.type === 'closed') this._disposeWindow(record, 'closed');
    }

    _send(record, message) {
      if (!record.port || record.state !== 'open') throw new Error('uiweb.window.not-open');
      record.port.postMessage(Object.assign({ channel: CHANNEL, version: VERSION, windowId: record.windowId }, message));
    }

    _disposePopupOnly(record) {
      if (record.handshakeTimer != null && this.window && this.window.clearTimeout) this.window.clearTimeout(record.handshakeTimer);
      record.handshakeTimer = null;
      if (record.port) {
        try { record.port.close(); } catch (_e) {}
        record.port = null;
      }
      if (record.popup) {
        try { if (!record.popup.closed) record.popup.close(); } catch (_e2) {}
        record.popup = null;
      }
    }

    _disposeWindow(record, state, silent) {
      this._disposePopupOnly(record);
      record.state = state;
      this._notifyState(record);
      if (!silent && (state === 'closed' || state === 'rejected')) {
        this.onEvent({ windowId: record.windowId, name: 'close', payload: null });
      }
      this.initialWindows = this.initialWindows.filter((item) => item !== record);
      if (this.currentGroup) {
        this.currentGroup.records = this.currentGroup.records.filter((item) => item !== record);
        if (!this.currentGroup.records.length) {
          this.currentGroup = null;
          this._hideDialog();
        } else {
          this._renderGroup();
        }
      }
    }

    _notifyState(record) {
      this.onWindowState({ windowId: record.windowId, title: record.title, state: record.state });
    }

    _hideDialog() {
      if (this.dialog && this.dialog.open && typeof this.dialog.close === 'function') this.dialog.close();
    }

    _escapeHtml(value) {
      return String(value).replace(/[&<>"']/g, (ch) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[ch]));
    }
  }

  return FleditorUiWebHost;
});
