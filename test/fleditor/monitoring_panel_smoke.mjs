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
const wasmBridge = fs.readFileSync(path.join(repo, 'src/fleditor_wasm/flat_wasm.c'), 'utf8');
const wasmMake = fs.readFileSync(path.join(repo, 'Makefile.wasm'), 'utf8');
const httpFetch = fs.readFileSync(path.join(repo, 'src/http/flat_http_fetch.c'), 'utf8');
const wsClient = fs.readFileSync(path.join(repo, 'src/fleditor_wasm/flat_ws_event_client_browser.c'), 'utf8');

function assert(ok, message) {
  if (!ok) throw new Error('monitoring_panel_smoke: ' + message);
}

assert((html.match(/id="fbViewerPanel"/g) || []).length === 1, 'there must be exactly one resizable Monitoring panel');
assert(html.includes('id="monitoringConnection"') && html.includes('id="monitoringConnectionText"'), 'runtime connection LED must exist');
assert(html.includes('id="monitoringSections"') && html.includes('id="monitoringView"'), 'section selector and content host must exist');
assert(html.includes('Measured scope: string-pool payloads and LIST/OBJECT backing arrays.'), 'Memory view must disclose the exact telemetry scope');
for (const id of ['monitorMemoryCurrent', 'monitorMemoryPeak', 'monitorMemoryAllocated', 'monitorMemoryFreed', 'monitorMemoryStrings', 'monitorMemoryCollections', 'monitorMemoryActive', 'monitorMemoryPeakActive', 'monitorMemoryAllocCount', 'monitorMemoryFreeCount', 'monitorMemoryFailures', 'monitorMemoryTimeline']) {
  assert(html.includes('id=\"' + id + '\"'), 'Memory dashboard is missing ' + id);
}
assert(html.includes('id="monitoringChannelsSummary"') && html.includes('id="monitoringChannelsList"'), 'Channels dashboard must have live summary and channel host');
assert(js.includes("wasmModule.ccall('flat_wasm_channel_stats_json'"), 'Channels view must read live runtime channel snapshots');
assert(wasmBridge.includes('flat_wasm_channel_stats_json') && wasmMake.includes('_flat_wasm_channel_stats_json'), 'Channel telemetry JSON API must be exported by WASM');
assert(html.includes('Channels are shared key/value stores, not message queues.') || js.includes('Channels are shared key/value stores, not message queues.'), 'Channels view must explain channel semantics');
assert(html.includes('id="monitoringMqSummary"') && html.includes('id="monitoringMqQueues"'), 'MQ dashboard must have live summary and queue host');
assert(!html.includes('mq.stats(queue)') && !html.includes('mq.consumerStats(queue, taskId)'), 'MQ view must not be API documentation');
assert(js.includes("wasmModule.ccall('flat_wasm_mq_stats_json'"), 'MQ view must read runtime-wide WASM queue snapshots');
assert(js.includes('monitoringMqLastSnapshot') && js.includes('retryScheduled') && js.includes('dlqReceived'), 'MQ dashboard must retain queue, retry and DLQ telemetry');
assert(wasmBridge.includes('flat_wasm_mq_stats_json') && wasmMake.includes('_flat_wasm_mq_stats_json'), 'MQ telemetry JSON API must be exported by WASM');
assert(js.includes("wasmModule.ccall('flat_wasm_runtime_stats_json'"), 'Runtime and Tasks views must read live WASM runtime snapshots');
assert(html.includes('id="monitoringRuntimeSummary"') && html.includes('id="monitoringTasksList"'), 'Runtime and Tasks dashboards must have live content hosts');
assert(js.includes('monitoringRuntimeLastSnapshot') && js.includes('taskList'), 'Runtime telemetry must retain aggregate and per-task snapshots');
assert(wasmBridge.includes('flat_wasm_runtime_stats_json') && wasmMake.includes('_flat_wasm_runtime_stats_json'), 'Runtime telemetry JSON API must be exported by WASM');
assert(js.includes("wasmModule.ccall('flat_wasm_memory_stats_json'"), 'Memory view must read live WASM allocator statistics');
assert(js.includes('monitoringMemoryTimeline.length > 60'), 'Memory timeline must be bounded to 60 samples');
assert(js.includes('peakBytes: peakBytes') && js.includes('const peakValues = monitoringMemoryTimeline.map'), 'Memory timeline must plot allocator high-water marks as well as current bytes');
assert(js.includes('refreshMonitoringMemoryStats(); } catch (_memoryFinalError)'), 'Memory timeline must capture a final snapshot before disconnect');
assert(js.includes('}, 200);'), 'Memory timeline must sample at 200 ms while selected');
assert(html.includes('fleditor-memory-legend-peak'), 'Memory timeline must label its peak series');
assert(js.includes('Program disconnected · showing the last collected snapshot.'), 'Memory view must retain and label its last snapshot while stopped');
assert(wasmBridge.includes('flat_wasm_memory_stats_json') && wasmMake.includes('_flat_wasm_memory_stats_json'), 'Memory telemetry JSON API must be exported by the WASM bridge');
for (const section of ['mq', 'network', 'runtime', 'tasks', 'channels', 'memory']) {
  assert(html.includes('data-monitoring-section="' + section + '"'), 'missing ' + section + ' selector');
  assert(html.includes('data-monitoring-view="' + section + '"'), 'missing ' + section + ' view');
}
assert(html.includes('id="fbDumpPanel"') && html.includes('id="fbViewerContent"') && html.includes('id="fbDumpConnection"'), 'fbDump must have an independent panel');
assert(html.includes('id="dockRestoreFbDump"') && html.includes('id="fbDumpPanelResize"'), 'fbDump must be independently restorable and resizable');
assert(!html.includes('fbDumpModal'), 'fbDump must not use a dialog');
assert(!html.slice(html.indexOf('<section id="fbViewerPanel"'), html.indexOf('</section>', html.indexOf('<section id="fbViewerPanel"'))).includes('fbViewerContent'), 'Monitoring panel must not contain FbDump content');
assert(!html.includes('id="monitoringSections" class="fleditor-monitoring-tabs" aria-label="Monitoring sections" hidden'), 'section selector must remain visible while stopped');
assert(!html.includes('id="monitoringView" class="fleditor-monitoring-content" hidden'), 'section content must remain visible while stopped');
assert(js.includes("monitoringConnectionText.textContent = connected ? 'Connected' : 'Disconnected'"), 'Connected indicator must reflect runtime execution');
assert(js.includes('Monitoring is independent from FbDump and remains visible while stopped.'), 'Monitoring must not switch to FbDump when stopped');
assert(js.includes('setFbDumpOpen(true);'), 'fbDump action must open its own panel');
assert(js.includes('initBottomPanelResizer(fbDumpPanelResize, fbDumpPanel'), 'fbDump must have its own resize handle');
assert(js.includes('initBottomPanelResizer(fbViewerPanelResize, fbViewerPanel'), 'Monitoring must have its own resize handle');
assert(js.includes('initBottomPanelResizer(terminalPanelResize, terminalPanel'), 'Terminal must have its own resize handle');
assert(js.includes('Program disconnected · showing the last available network snapshot.'), 'stopped network view must identify retained snapshot values');
assert(js.includes("wasmModule.ccall('flat_wasm_virtual_net_stats_json'"), 'Network view must read live WASM virtual-network stats');
assert(js.includes("wasmModule.ccall('flat_wasm_http_stats_json'"), 'Network view must read live HTTP transport counters');
assert(js.includes("wasmModule.ccall('flat_wasm_websocket_stats_json'"), 'Network view must read live WebSocket client counters');
assert(wasmBridge.includes('flat_wasm_http_stats_json') && wasmMake.includes('_flat_wasm_http_stats_json'), 'HTTP telemetry JSON API must be exported by WASM');
assert(wasmBridge.includes('flat_wasm_websocket_stats_json') && wasmMake.includes('_flat_wasm_websocket_stats_json'), 'WebSocket telemetry JSON API must be exported by WASM');
for (const id of ['monitorHttpRequests', 'monitorHttpActive', 'monitorHttpSucceededFailed', 'monitorHttpStatus23', 'monitorHttpStatus45', 'monitorHttpRequestBytes', 'monitorHttpResponseBytes', 'monitorHttpLast', 'monitorWsAttempts', 'monitorWsOpenActive', 'monitorWsClosedErrors', 'monitorWsMessages', 'monitorWsBytes']) {
  assert(html.includes('id=\"' + id + '\"'), 'Network HTTP/WebSocket dashboard is missing ' + id);
}
assert(html.includes('HTTP 4xx/5xx are completed responses, not transport failures.'), 'HTTP dashboard must distinguish HTTP statuses from transport failures');
assert(html.includes('Native server-side WebSocket telemetry is not included in this WASM snapshot.'), 'WebSocket dashboard must disclose browser-client-only measurement scope');
assert(httpFetch.includes('flat_http_wasm_stats.requests++') && httpFetch.includes('status_4xx++') && httpFetch.includes('status_5xx++'), 'HTTP transport must count requests and response status classes');
assert(wsClient.includes('flat_ws_wasm_stats.messages_sent++') && wsClient.includes('flat_ws_wasm_stats.messages_received++') && wsClient.includes('flat_ws_wasm_mark_closed'), 'WebSocket client must count sent/received messages and connection lifecycle');
assert(js.includes('monitoringPrefs.autoOpenOnRun === true'), 'Monitoring auto-open must be controlled by its Settings preference');
assert(js.includes('if (monitoringPrefs && monitoringPrefs.autoOpenOnRun === true) setFbViewerOpen(true);'), 'Run must not force-open Monitoring unless opted in');
assert(!js.slice(js.indexOf('function openTerminalIo'), js.indexOf('function openTerminalIo') + 700).includes('setFbViewerOpen(true)'), 'program I/O must not force-open Monitoring');
assert(js.includes("panelRect.bottom - clientY"), 'panel resize must use the resized panel bounds');
assert(!layout.includes('if (out.fbViewerOpen) out.terminalOpen = false'), 'terminal and monitoring panels must be independently open');
assert(css.includes('.fleditor-monitoring-tabs') && css.includes('.fleditor-monitoring-content'), 'monitoring panel styles must exist');
assert(css.includes('.fleditor-monitoring-metric-grid') && css.includes('.fleditor-monitoring-chart-card'), 'Memory dashboard styles must exist');
assert(doc.includes('Monitoring never switches to fbDump'), 'FLEditor docs must document independent stopped-state Monitoring');
assert(doc.includes('opens the dedicated fbDump panel'), 'FLEditor docs must document fbDump panel');
assert(doc.includes('rolling 60-sample timeline') && doc.includes('does not mix estimates with measured values'), 'FLEditor docs must describe Memory dashboard behavior and measurement scope');
console.log('OK: FLEditor Monitoring panel contract smoke');
