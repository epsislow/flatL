import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import fs from 'node:fs';
import vm from 'node:vm';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const FleditorUiWebHost = require(path.join(root, 'docs/fleditor_site/js/fleditor-uiweb.js'));

class FakeElement {
  constructor(tagName = 'div') {
    this.tagName = tagName;
    this.children = [];
    this.listeners = new Map();
    this.textContent = '';
    this.open = false;
  }
  addEventListener(name, fn) { this.listeners.set(name, fn); }
  removeEventListener(name) { this.listeners.delete(name); }
  appendChild(child) { this.children.push(child); return child; }
  removeChild(child) { this.children.splice(this.children.indexOf(child), 1); return child; }
  get firstChild() { return this.children[0] || null; }
  click() { const fn = this.listeners.get('click'); if (fn) fn({ type: 'click' }); }
  showModal() { this.open = true; }
  close() { this.open = false; }
}

class FakePort {
  constructor() { this.onmessage = null; this.peer = null; this.closed = false; this.started = false; this.sent = []; }
  postMessage(data) {
    if (this.closed) throw new Error('port closed');
    this.sent.push(data);
    if (this.peer && this.peer.onmessage) this.peer.onmessage({ data });
  }
  start() { this.started = true; }
  close() { this.closed = true; }
}
class FakeMessageChannel {
  constructor() {
    this.port1 = new FakePort();
    this.port2 = new FakePort();
    this.port1.peer = this.port2;
    this.port2.peer = this.port1;
  }
}

const listeners = new Map();
const popupAttempts = [];
const timerCallbacks = new Map();
let nextTimerId = 1;
let shouldBlock = false;
const fakeWindow = {
  location: { href: 'https://fleditor.test/index.html', origin: 'https://fleditor.test' },
  crypto: null,
  MessageChannel: FakeMessageChannel,
  addEventListener(name, fn) { listeners.set(name, fn); },
  removeEventListener(name) { listeners.delete(name); },
  setTimeout(callback) { const id = nextTimerId++; timerCallbacks.set(id, callback); return id; },
  clearTimeout(id) { timerCallbacks.delete(id); },
  open(url, name, features) {
    popupAttempts.push({ url, name, features });
    if (shouldBlock) return null;
    const popup = {
      name: '', closed: false, writes: [], messages: [],
      document: {
        open() {},
        write(value) { popup.writes.push(value); },
        close() {},
      },
      postMessage(message, origin, transfer) { popup.messages.push({ message, origin, transfer }); },
      close() { popup.closed = true; },
    };
    return popup;
  },
};
const fakeDocument = {
  baseURI: 'https://fleditor.test/index.html',
  createElement(tag) { return new FakeElement(tag); },
};
const dialog = new FakeElement('dialog');
const list = new FakeElement('ul');
const count = new FakeElement('p');
const status = new FakeElement('p');
const openButton = new FakeElement('button');
const cancelButton = new FakeElement('button');
const events = [];
const states = [];
const host = new FleditorUiWebHost({
  window: fakeWindow,
  document: fakeDocument,
  dialog, list, count, status, openButton, cancelButton,
  MessageChannel: FakeMessageChannel,
  presentationMode: 'popup',
  onEvent: (event) => events.push(event),
  onWindowState: (state) => states.push(state),
});

assert.equal(host.getRuntimeState(), 'created');

// Initial windows are logical requests only: no popup before start/authorization.
const first = host.createWindow({ title: 'Dashboard', html: '<!doctype html><h1>Dashboard</h1>' });
const second = host.createWindow({ title: 'Reports' });
assert.equal(first, 1);
assert.equal(second, 2);
assert.equal(popupAttempts.length, 0, 'createWindow must not open popups');
assert.equal(dialog.open, false, 'start has not been called yet');
assert.equal(host.start(), true);
assert.equal(host.getRuntimeState(), 'running');
assert.equal(dialog.open, true);
assert.equal(count.textContent, '2 windows requested');
assert.equal(list.children.length, 2);
assert.match(openButton.textContent, /Open all windows \(2\)/);

// One user gesture attempts every popup synchronously.
openButton.click();
assert.equal(popupAttempts.length, 2);
assert.ok(popupAttempts.every((attempt) => attempt.url === 'about:blank'));
assert.ok(popupAttempts.every((attempt) => attempt.features.includes('popup')));
assert.equal(dialog.open, false);
assert.equal(host.getWindowState(first), 'opening');
const firstRecord = host.windows.get(first);
const firstPopup = firstRecord.popup;
assert.match(firstPopup.writes[0], /fleditor-uiweb-popup\.js/);
assert.match(firstPopup.writes[0], /Dashboard/);

// A message from an unrelated window or with a wrong nonce is ignored.
const dispatchMessage = (event) => listeners.get('message')(event);
dispatchMessage({
  data: { channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: first, nonce: firstRecord.nonce },
  source: {}, origin: 'https://fleditor.test',
});
assert.equal(host.getWindowState(first), 'opening');
dispatchMessage({
  data: { channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: first, nonce: '0'.repeat(32) },
  source: firstPopup, origin: 'https://fleditor.test',
});
assert.equal(host.getWindowState(first), 'opening');
dispatchMessage({
  data: { channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: first, nonce: firstRecord.nonce },
  source: firstPopup, origin: 'https://attacker.invalid',
});
assert.equal(host.getWindowState(first), 'opening');

// Correct source + nonce + origin establishes a dedicated MessageChannel.
dispatchMessage({
  data: { channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: first, nonce: firstRecord.nonce },
  source: firstPopup, origin: 'https://fleditor.test',
});
assert.equal(host.getWindowState(first), 'connecting');
const transferred = firstPopup.messages[0];
assert.equal(transferred.message.type, 'connect');
assert.equal(transferred.transfer.length, 1);
const popupPort = transferred.transfer[0];
const firstCommands = [];
popupPort.onmessage = (event) => { firstPopup.lastCommand = event.data; firstCommands.push(event.data); };
popupPort.postMessage({ channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: first });
assert.equal(host.getWindowState(first), 'open');
assert.equal(firstCommands[0].type, 'html');
assert.equal(firstCommands[0].html, '<!doctype html><h1>Dashboard</h1>');
assert.equal(firstCommands[1].type, 'title');
assert.equal(firstCommands[1].title, 'Dashboard');

// The second popup gets a distinct port pair and independent command routing.
const secondRecord = host.windows.get(second);
const secondPopup = secondRecord.popup;
dispatchMessage({
  data: { channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: second, nonce: secondRecord.nonce },
  source: secondPopup, origin: 'https://fleditor.test',
});
const secondPort = secondPopup.messages[0].transfer[0];
let secondCommand = null;
const secondCommands = [];
secondPort.onmessage = (event) => { secondCommand = event.data; secondCommands.push(event.data); };
secondPort.postMessage({ channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: second });
assert.equal(host.getWindowState(second), 'open');
assert.notEqual(firstRecord.port, secondRecord.port);
host.setHtml(second, '');
assert.equal(secondCommands[0].type, 'html');
assert.equal(secondCommands[0].html, '', 'empty HTML must still clear the popup document');
assert.equal(secondCommands[1].type, 'title');

host.evalJs(first, 'document.title = "Updated";', 41);
assert.equal(firstPopup.lastCommand.type, 'evaljs');
assert.equal(firstPopup.lastCommand.requestId, 41);
assert.equal(firstPopup.lastCommand.code, 'document.title = "Updated";');
host.evalJs(second, 'document.title = "Second";', 42);
assert.equal(secondCommand.requestId, 42);
assert.equal(secondCommand.code, 'document.title = "Second";');
host.setTitle(first, 'Dashboard — Updated');
assert.equal(firstRecord.title, 'Dashboard — Updated');
assert.equal(firstPopup.document.title, 'Dashboard — Updated');
assert.equal(firstPopup.lastCommand.type, 'title');
assert.equal(firstPopup.lastCommand.title, 'Dashboard — Updated');
popupPort.postMessage({ channel: 'flatl-uiweb', version: 1, type: 'event', windowId: second, name: 'spoofed.event', payload: {} });
assert.equal(events.length, 0, 'a mismatched windowId on a channel must be ignored');
popupPort.postMessage({ channel: 'flatl-uiweb', version: 1, type: 'event', windowId: first, name: 'dashboard.ready', payload: { count: 3 } });
assert.deepEqual(events[0], { windowId: first, name: 'dashboard.ready', payload: { count: 3 } });

// A later batch groups additional requests while its authorization dialog is visible.
const third = host.createWindow({ title: 'Monitoring' });
const fourth = host.createWindow({ title: 'Tools' });
assert.equal(dialog.open, true);
assert.equal(count.textContent, '2 windows requested');
assert.equal(list.children.length, 2);
cancelButton.click();
assert.equal(host.getWindowState(third), 'rejected');
assert.equal(host.getWindowState(fourth), 'rejected');
assert.equal(dialog.open, false);
assert.ok(events.some((event) => event.windowId === third && event.name === 'close'));
assert.ok(events.some((event) => event.windowId === fourth && event.name === 'close'));

// Popup-blocked requests remain visible and can be retried from a fresh click.
shouldBlock = true;
const fifth = host.createWindow({ title: 'Blocked popup' });
assert.equal(dialog.open, true);
openButton.click();
assert.equal(host.getWindowState(fifth), 'blocked');
assert.equal(dialog.open, true);
assert.match(openButton.textContent, /Retry blocked popups \(1\)/);
assert.match(status.textContent, /could not be opened/);
shouldBlock = false;
openButton.click();
assert.equal(host.getWindowState(fifth), 'opening');
assert.equal(dialog.open, false);
const fifthRecord = host.windows.get(fifth);
timerCallbacks.get(fifthRecord.handshakeTimer)();
assert.equal(host.getWindowState(fifth), 'blocked');
assert.equal(dialog.open, true, 'a popup handshake failure must offer a retry');
assert.match(status.textContent, /could not be opened/);
openButton.click();
assert.equal(host.getWindowState(fifth), 'opening');
assert.equal(dialog.open, false);

// A popup that sends ready but never accepts the transferred port is also retryable.
const sixth = host.createWindow({ title: 'Channel handshake timeout' });
openButton.click();
const sixthRecord = host.windows.get(sixth);
const sixthPopup = sixthRecord.popup;
dispatchMessage({
  data: { channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: sixth, nonce: sixthRecord.nonce },
  source: sixthPopup, origin: 'https://fleditor.test',
});
assert.equal(host.getWindowState(sixth), 'connecting');
timerCallbacks.get(sixthRecord.handshakeTimer)();
assert.equal(host.getWindowState(sixth), 'blocked');
assert.equal(dialog.open, true);
openButton.click();
assert.equal(host.getWindowState(sixth), 'opening');
assert.equal(dialog.open, false);

// Closing a window only closes that window and releases its channel.
host.closeWindow(first);
assert.equal(host.getWindowState(first), 'closed');
assert.equal(firstPopup.closed, true);
assert.ok(events.some((event) => event.windowId === first && event.name === 'close'));
assert.equal(host.windows.get(first).port, null);
assert.equal(secondPopup.closed, false, 'closing one window must leave the other open');
assert.equal(host.getWindowState(second), 'open');

// Stop closes remaining windows and rejects further creation.
host.stop();
assert.equal(host.getRuntimeState(), 'stopped');
assert.equal(host.getWindowState(second), 'closed');
assert.equal(host.getWindowState(fifth), 'closed');
assert.equal(host.getWindowState(sixth), 'closed');
assert.throws(() => host.createWindow(), /uiweb\.runtime\.stopped/);
host.reset();
assert.equal(host.getRuntimeState(), 'created');
assert.equal(host.createWindow({ title: 'Fresh run' }), 1);
const freshId = host.nextWindowId - 1;
const closeEventsBeforeSilentStop = events.filter((event) => event.windowId === freshId && event.name === 'close').length;
host.stop(true);
assert.equal(events.filter((event) => event.windowId === freshId && event.name === 'close').length, closeEventsBeforeSilentStop);
host.destroy();

// Closing the final live window after start implicitly stops the host so the
// runtime can observe state=stopped when it dispatches the close event.
const lastCloseEvents = [];
const lastCloseHost = new FleditorUiWebHost({
  window: fakeWindow, document: fakeDocument, MessageChannel: FakeMessageChannel,
  presentationMode: 'popup', onEvent: (event) => lastCloseEvents.push(event),
});
const lastA = lastCloseHost.createWindow({ title: 'A' });
const lastB = lastCloseHost.createWindow({ title: 'B' });
lastCloseHost.start();
assert.equal(lastCloseHost.getRuntimeState(), 'running');
lastCloseHost.closeWindow(lastA);
assert.equal(lastCloseHost.getRuntimeState(), 'running', 'closing one of multiple windows must keep UIWeb running');
lastCloseHost.closeWindow(lastB);
assert.equal(lastCloseHost.getRuntimeState(), 'stopped', 'closing the last window must stop UIWeb');
assert.ok(lastCloseEvents.some((event) => event.windowId === lastB && event.name === 'close'));
assert.throws(() => lastCloseHost.createWindow(), /uiweb\.runtime\.stopped/);
lastCloseHost.destroy();

// Ensure the popup bootstrap remains a separate static asset and has no opener wildcard trust.
const popupJs = fs.readFileSync(path.join(root, 'docs/fleditor_site/js/fleditor-uiweb-popup.js'), 'utf8');
assert.match(popupJs, /event\.source !== opener/);
assert.match(popupJs, /window\.flat_emit = emit/);

// Exercise the popup bootstrap handshake and the page-to-host flat_emit bridge.
const popupListeners = new Map();
const popupWrites = [];
const popupPortSent = [];
const opener = { sent: [], postMessage(message, origin) { this.sent.push({ message, origin }); } };
const popupWindow = {
  name: 'flatl-uiweb:77:' + 'a'.repeat(32),
  opener,
  eval(code) { return code === '40 + 2' ? 42 : undefined; },
  addEventListener(name, fn) { popupListeners.set(name, fn); },
  removeEventListener(name) { popupListeners.delete(name); },
  close() { this.closed = true; },
};
const popupDocument = {
  open() {},
  write(value) { popupWrites.push(value); },
  close() {},
};
vm.runInNewContext(popupJs, { window: popupWindow, document: popupDocument });
assert.equal(opener.sent.length, 1);
assert.equal(opener.sent[0].message.type, 'ready');
assert.equal(popupWindow.name, '');
const pagePort = {
  onmessage: null,
  start() {},
  postMessage(message) { popupPortSent.push(message); },
};
popupListeners.get('message')({
  source: opener,
  data: { channel: 'flatl-uiweb', version: 1, type: 'connect', windowId: 77, nonce: 'a'.repeat(32) },
  ports: [pagePort],
});
assert.equal(popupPortSent[0].type, 'ready');
assert.equal(popupWindow.opener, null, 'caller page must not retain direct access to FLEditor opener');
pagePort.onmessage({ data: { channel: 'flatl-uiweb', version: 1, type: 'html', windowId: 77, html: '<h1>Page</h1>' } });
assert.equal(popupWrites[0], '<h1>Page</h1>');
assert.equal(popupWindow.flat_emit('page.clicked', { id: 9 }), true);
assert.equal(popupWindow.flat_emit('close', { spoofed: true }), false, 'page scripts cannot forge source closure');
assert.deepEqual(JSON.parse(JSON.stringify(popupPortSent.at(-1))), {
  channel: 'flatl-uiweb', version: 1, type: 'event', windowId: 77, name: 'page.clicked', payload: { id: 9 },
});
pagePort.onmessage({ data: { channel: 'flatl-uiweb', version: 1, type: 'evaljs', windowId: 77, code: '40 + 2', requestId: 8 } });
assert.equal(popupPortSent.at(-1).type, 'result');
assert.equal(popupPortSent.at(-1).result, 42);

// Dock status updates must target the marker span, not the button's leading
// whitespace text node (otherwise the old [+] remains beside the new marker).
const uiwebSource = fs.readFileSync(path.join(root, 'docs/fleditor_site/js/fleditor-uiweb.js'), 'utf8');
assert.match(uiwebSource, /querySelector\(['"]\.fleditor-dock-restore-mark['"]\)/);

console.log('OK: UIWeb browser host (grouped popup authorization, per-window channel, page bridge, routing, rejection, retry, cleanup)');
