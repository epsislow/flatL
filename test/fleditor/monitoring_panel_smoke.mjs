#!/usr/bin/env node
/** Monitoring panel structure and runtime wiring contract smoke. */
import fs from 'fs';
import path from 'path';
import { fileURLToPath } from 'url';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const html = fs.readFileSync(path.join(repo, 'docs/fleditor_site/index.html'), 'utf8');
const js = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor.js'), 'utf8');
const layout = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor-layout.js'), 'utf8');
const css = fs.readFileSync(path.join(repo, 'docs/fleditor_site/css/fleditor.css'), 'utf8');
const doc = fs.readFileSync(path.join(repo, 'doc_src/FLEDITOR.md'), 'utf8');

function assert(ok, message) {
  if (!ok) throw new Error('monitoring_panel_smoke: ' + message);
}

assert((html.match(/id="fbViewerPanel"/g) || []).length === 1, 'there must be exactly one resizable Monitoring panel');
assert(html.includes('id="monitoringConnection"') && html.includes('id="monitoringConnectionText"'), 'runtime connection LED must exist');
assert(html.includes('id="monitoringSections"') && html.includes('id="monitoringView"'), 'section selector and content host must exist');
for (const section of ['mq', 'network', 'runtime', 'tasks', 'memory']) {
  assert(html.includes('data-monitoring-section="' + section + '"'), 'missing ' + section + ' selector');
  assert(html.includes('data-monitoring-view="' + section + '"'), 'missing ' + section + ' view');
}
assert(html.includes('id="fbDumpModal"') && html.includes('id="fbViewerContent"') && html.includes('id="fbDumpConnection"'), 'FbDump must have an independent dialog');
assert(!html.slice(html.indexOf('<section id="fbViewerPanel"'), html.indexOf('</section>', html.indexOf('<section id="fbViewerPanel"'))).includes('fbViewerContent'), 'Monitoring panel must not contain FbDump content');
assert(!html.includes('id="monitoringSections" class="fleditor-monitoring-tabs" aria-label="Monitoring sections" hidden'), 'section selector must remain visible while stopped');
assert(!html.includes('id="monitoringView" class="fleditor-monitoring-content" hidden'), 'section content must remain visible while stopped');
assert(js.includes("monitoringConnectionText.textContent = connected ? 'Connected' : 'Disconnected'"), 'Connected indicator must reflect runtime execution');
assert(js.includes('Monitoring is independent from FbDump and remains visible while stopped.'), 'Monitoring must not switch to FbDump when stopped');
assert(js.includes('fbDumpModal.showModal()'), 'FbDump must open independently of the Monitoring panel');
assert(js.includes('Program disconnected · showing the last available network snapshot.'), 'stopped network view must identify retained snapshot values');
assert(js.includes("wasmModule.ccall('flat_wasm_virtual_net_stats_json'"), 'Network view must read live WASM virtual-network stats');
assert(js.includes("setFbViewerOpen(true);"), 'run path must open the monitoring panel');
assert(js.includes("panelRect.bottom - clientY"), 'panel resize must use the resized panel bounds');
assert(!layout.includes('if (out.fbViewerOpen) out.terminalOpen = false'), 'terminal and monitoring panels must be independently open');
assert(css.includes('.fleditor-monitoring-tabs') && css.includes('.fleditor-monitoring-content'), 'monitoring panel styles must exist');
assert(doc.includes('Monitoring never switches to the bytecode dump'), 'FLEditor docs must document independent stopped-state Monitoring');
assert(doc.includes('opens a separate bytecode-viewer dialog'), 'FLEditor docs must document independent FbDump dialog');
console.log('OK: FLEditor Monitoring panel contract smoke');
