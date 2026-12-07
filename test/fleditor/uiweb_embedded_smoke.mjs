import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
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
    this.attributes = new Map();
    this.dataset = {};
    this.style = {};
    this.hidden = false;
    this.textContent = '';
    this.parentNode = null;
    this.removeCount = 0;
    this.onload = null;
    this._srcdoc = '';
    if (tagName === 'iframe') {
      this.contentWindow = { sent: [], postMessage: (message, origin, transfer) => {
        this.contentWindow.sent.push({ message, origin, transfer });
      } };
    }
  }
  addEventListener(name, fn) { this.listeners.set(name, fn); }
  removeEventListener(name) { this.listeners.delete(name); }
  appendChild(child) {
    if (child.parentNode) child.parentNode.removeChild(child);
    this.children.push(child); child.parentNode = this; return child;
  }
  removeChild(child) { const i = this.children.indexOf(child); if (i >= 0) { this.children.splice(i, 1); this.removeCount += 1; } child.parentNode = null; return child; }
  get firstChild() { return this.children[0] || null; }
  querySelector(selector) { return selector === '.fleditor-dock-restore-mark' ? (this.children.find((child) => child.className === 'fleditor-dock-restore-mark') || this.children[0] || null) : null; }
  setAttribute(name, value) { this.attributes.set(name, String(value)); }
  getAttribute(name) { return this.attributes.get(name) || null; }
  set srcdoc(value) { this._srcdoc = value; }
  get srcdoc() { return this._srcdoc; }
  click() { const fn = this.listeners.get('click'); if (fn) fn({ type: 'click' }); }
  load() { const fn = this.listeners.get('load'); if (fn) fn({ type: 'load' }); }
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
    this.port1 = new FakePort(); this.port2 = new FakePort();
    this.port1.peer = this.port2; this.port2.peer = this.port1;
  }
}

function makeHost({ mobile = false, layout = 'tabs' } = {}) {
  const popupAttempts = [];
  const fakeWindow = {
    location: { href: 'https://fleditor.test/index.html', origin: 'https://fleditor.test' },
    crypto: null,
    MessageChannel: FakeMessageChannel,
    matchMedia: () => ({ matches: mobile }),
    open: (...args) => { popupAttempts.push(args); return null; },
    addEventListener() {}, removeEventListener() {},
  };
  const fakeDocument = { baseURI: 'https://fleditor.test/index.html', createElement: (tag) => new FakeElement(tag) };
  const workspace = new FakeElement('section');
  const workspaceTabs = new FakeElement('nav');
  const workspacePanels = new FakeElement('div');
  const returnEditorButton = new FakeElement('button');
  const showWindowsButton = new FakeElement('button');
  showWindowsButton.hidden = true;
  const dockRestoreButton = new FakeElement('button');
  dockRestoreButton.hidden = true;
  const dockMark = new FakeElement('span');
  dockMark.className = 'fleditor-dock-restore-mark';
  dockRestoreButton.appendChild(dockMark);
  const events = [];
  const host = new FleditorUiWebHost({
    window: fakeWindow, document: fakeDocument, workspace, workspaceTabs, workspacePanels,
    returnEditorButton, showWindowsButton, dockRestoreButton,
    MessageChannel: FakeMessageChannel, presentationMode: 'embedded', desktopLayout: layout,
    onEvent: (event) => events.push(event),
  });
  return { host, workspace, workspaceTabs, workspacePanels, returnEditorButton, showWindowsButton, dockRestoreButton, events, popupAttempts };
}

function connectFrame(record) {
  record.iframe.load();
  const sent = record.iframe.contentWindow.sent[0];
  assert.equal(sent.message.type, 'connect');
  assert.equal(sent.message.windowId, record.windowId);
  assert.equal(sent.origin, '*', 'sandboxed iframe has an opaque origin');
  const transferredPort = sent.transfer[0];
  const receivedMessages = [];
  transferredPort.onmessage = (event) => { receivedMessages.push(event.data); };
  transferredPort.postMessage({ channel: 'flatl-uiweb', version: 1, type: 'ready', windowId: record.windowId });
  assert.equal(record.state, 'open');
  return { transferredPort, receivedMessages, get received() { return receivedMessages[receivedMessages.length - 1] || null; } };
}

// Embedded desktop tabs preserve each iframe and its independent channel.
{
  const { host, workspace, workspaceTabs, workspacePanels, returnEditorButton, showWindowsButton, dockRestoreButton, events, popupAttempts } = makeHost({ layout: 'tabs' });
  const one = host.createWindow();
  const two = host.createWindow();
  host.setTitle(one, 'Dashboard');
  host.setTitle(two, 'Reports');
  host.setHtml(one, '<h1>Dashboard</h1>');
  host.setHtml(two, '<h1>Reports</h1>');
  host.start();
  assert.equal(workspace.hidden, false);
  assert.equal(showWindowsButton.hidden, true, 'legacy editor-header launcher remains hidden');
  assert.equal(dockRestoreButton.hidden, false, 'UIWeb dock toggle remains available while workspace is visible');
  assert.equal(dockRestoreButton.children[0].textContent, '[−]', 'visible workspace exposes a minimize control in the dock');
  assert.equal(popupAttempts.length, 0, 'Embedded mode must never call window.open');
  assert.equal(workspaceTabs.hidden, false);
  assert.equal(workspaceTabs.children.length, 2);
  const first = host.windows.get(one);
  const second = host.windows.get(two);
  assert.equal(first.iframe.getAttribute('sandbox'), 'allow-scripts allow-forms');
  assert.doesNotMatch(first.iframe.getAttribute('sandbox'), /allow-same-origin/);
  assert.match(first.iframe.srcdoc, /window\.flat_emit=emit/);
  const firstChannel = connectFrame(first);
  const secondChannel = connectFrame(second);
  returnEditorButton.click();
  assert.equal(workspace.hidden, true, 'Back to editor hides the UIWeb overlay');
  assert.equal(showWindowsButton.hidden, true, 'restore entry is not duplicated in the editor toolbar');
  assert.equal(dockRestoreButton.hidden, false, 'editor dock keeps the UIWeb restore control visible');
  assert.equal(dockRestoreButton.children[0].textContent, '[+]', 'minimized workspace exposes a restore control in the dock');
  assert.equal(first.panel.parentNode, workspacePanels, 'hiding workspace keeps the iframe panel mounted');
  assert.equal(first.iframe.parentNode, first.panel, 'hiding workspace preserves iframe DOM and JS context');
  dockRestoreButton.click();
  assert.equal(workspace.hidden, false, 'UIWeb windows button restores the workspace');
  assert.equal(showWindowsButton.hidden, true, 'legacy launcher remains hidden');
  assert.equal(dockRestoreButton.hidden, false, 'dock toggle remains available while workspace is visible');
  assert.equal(dockRestoreButton.children[0].textContent, '[−]');
  dockRestoreButton.click();
  assert.equal(workspace.hidden, true, 'dock [−] minimizes UIWeb without closing its windows');
  assert.equal(dockRestoreButton.children[0].textContent, '[+]');
  assert.equal(first.iframe.parentNode, first.panel, 'dock minimize keeps iframe mounted');
  dockRestoreButton.click();
  assert.equal(workspace.hidden, false, 'dock [+] restores the same UIWeb workspace');
  assert.equal(dockRestoreButton.children[0].textContent, '[−]');
  assert.equal(firstChannel.receivedMessages[0].type, 'html');
  assert.equal(firstChannel.receivedMessages[0].html, '<h1>Dashboard</h1>');
  assert.equal(firstChannel.receivedMessages[1].type, 'title');
  assert.equal(firstChannel.receivedMessages[1].title, 'Dashboard');
  assert.equal(secondChannel.receivedMessages[0].html, '<h1>Reports</h1>');
  assert.equal(secondChannel.receivedMessages[1].title, 'Reports');
  assert.notEqual(first.port, second.port, 'each iframe must have an independent MessageChannel');
  firstChannel.transferredPort.postMessage({ channel: 'flatl-uiweb', version: 1, type: 'event', windowId: one, name: 'dashboard.ready', payload: { count: 2 } });
  assert.deepEqual(events[0], { windowId: one, name: 'dashboard.ready', payload: { count: 2 } });
  host.evalJs(one, 'document.body.dataset.ready="yes";', 11);
  assert.equal(firstChannel.received.type, 'evaljs');
  host.setTitle(two, 'Reports — Daily');
  assert.equal(secondChannel.received.type, 'title');
  assert.equal(secondChannel.received.title, 'Reports — Daily');
  assert.equal(first.panel.hidden, false);
  assert.equal(second.panel.hidden, true);
  const panelDetachCount = workspacePanels.removeCount;
  const secondFrameBeforeSwitch = second.iframe;
  workspaceTabs.children[1].click();
  assert.equal(workspacePanels.removeCount, panelDetachCount, 'tab switching must not detach iframe panels');
  assert.equal(second.iframe, secondFrameBeforeSwitch, 'tab switching must preserve the iframe browsing context');
  assert.equal(first.panel.hidden, true);
  assert.equal(second.panel.hidden, false);
  assert.equal(second.iframe.parentNode, second.panel, 'switching tabs must not recreate or detach the iframe');
  host.closeWindow(two);
  assert.equal(second.iframe, null);
  assert.equal(workspaceTabs.children.length, 1);
  assert.equal(first.panel.hidden, false);
  host.stop();
  assert.equal(workspace.hidden, true);
  assert.equal(dockRestoreButton.hidden, true, 'stopping UIWeb removes its dock entry');
}

// Desktop panels show all iframes; mobile always switches to tab navigation.
{
  const desktop = makeHost({ layout: 'panels' });
  const a = desktop.host.createWindow();
  const b = desktop.host.createWindow();
  desktop.host.start();
  assert.equal(desktop.workspaceTabs.hidden, true);
  assert.equal(desktop.host.windows.get(a).panel.hidden, false);
  assert.equal(desktop.host.windows.get(b).panel.hidden, false);
  desktop.host.stop(true);
}
{
  const mobile = makeHost({ mobile: true, layout: 'panels' });
  const a = mobile.host.createWindow();
  const b = mobile.host.createWindow();
  mobile.host.start();
  assert.equal(mobile.workspaceTabs.hidden, false, 'mobile always shows tabs');
  assert.equal(mobile.host.windows.get(a).panel.hidden, false);
  assert.equal(mobile.host.windows.get(b).panel.hidden, true);
  mobile.workspaceTabs.children[1].click();
  assert.equal(mobile.host.windows.get(a).panel.hidden, true);
  assert.equal(mobile.host.windows.get(b).panel.hidden, false);
  mobile.host.stop(true);
}

console.log('uiweb_embedded_smoke: PASS');
