/* Bootstrap for one UIWeb popup. It only accepts a channel from its opener. */
(function () {
  'use strict';

  const CHANNEL = 'flatl-uiweb';
  const VERSION = 1;
  const match = /^flatl-uiweb:(\d+):([a-f0-9]{32})$/i.exec(window.name || '');
  if (!match || !window.opener) return;

  const windowId = Number(match[1]);
  const nonce = match[2];
  const opener = window.opener;
  let port = null;
  let closedSent = false;
  window.name = '';

  function emit(name, payload) {
    if (!port || typeof name !== 'string' || !name || name.length > 47 || name === 'close') return false;
    port.postMessage({ channel: CHANNEL, version: VERSION, type: 'event', windowId, name, payload });
    return true;
  }

  // Install before caller HTML is parsed so inline page scripts can use flat_emit().
  window.flat_emit = emit;

  function sendClosed() {
    if (closedSent || !port) return;
    closedSent = true;
    try { port.postMessage({ channel: CHANNEL, version: VERSION, type: 'closed', windowId }); } catch (_e) {}
  }

  function onPortMessage(event) {
    const message = event && event.data;
    if (!message || message.channel !== CHANNEL || message.version !== VERSION || message.windowId !== windowId) return;
    if (message.type === 'html' && typeof message.html === 'string') {
      document.open();
      document.write(message.html);
      document.close();
      // document.open() clears Window event listeners in some browsers.
      window.flat_emit = emit;
      window.addEventListener('pagehide', sendClosed, { once: true });
      return;
    }
    if (message.type === 'title' && typeof message.title === 'string') {
      document.title = message.title;
      return;
    }
    if (message.type === 'evaljs' && typeof message.code === 'string') {
      let result;
      let ok = true;
      let error = '';
      try {
        result = window.eval(message.code);
      } catch (e) {
        ok = false;
        error = e && e.message ? String(e.message) : 'evaljs failed';
      }
      try {
        port.postMessage({ channel: CHANNEL, version: VERSION, type: 'result', windowId, requestId: message.requestId, ok, result: result === undefined ? null : result, error });
      } catch (_cloneError) {
        port.postMessage({ channel: CHANNEL, version: VERSION, type: 'result', windowId, requestId: message.requestId, ok: false, result: null, error: 'result is not structured-cloneable' });
      }
      return;
    }
    if (message.type === 'close') {
      window.close();
    }
  }

  function onConnect(event) {
    const message = event && event.data;
    if (event.source !== opener || !message || message.channel !== CHANNEL || message.version !== VERSION ||
        message.type !== 'connect' || message.windowId !== windowId || message.nonce !== nonce ||
        !event.ports || event.ports.length !== 1) return;
    window.removeEventListener('message', onConnect);
    port = event.ports[0];
    // The dedicated port is now the only bridge; do not expose the FLEditor
    // opener to caller-authored page JavaScript.
    try { window.opener = null; } catch (_e) {}
    port.onmessage = onPortMessage;
    port.start && port.start();
    port.postMessage({ channel: CHANNEL, version: VERSION, type: 'ready', windowId });
  }

  window.addEventListener('message', onConnect);
  window.addEventListener('pagehide', sendClosed, { once: true });
  opener.postMessage({ channel: CHANNEL, version: VERSION, type: 'ready', windowId, nonce }, '*');
})();
