#!/usr/bin/env node
/** Application topic registry observability contract smoke. */
import fs from 'fs';
import path from 'path';
import { fileURLToPath } from 'url';
const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const read = (p) => fs.readFileSync(path.join(repo, p), 'utf8');
const header = read('include/flat_runtime_topic.h');
const runtime = read('src/common/flat_runtime.c');
const bridge = read('src/fleditor_wasm/flat_wasm.c');
const wasmMake = read('Makefile.wasm');
const html = read('docs/fleditor_site/index.html');
const js = read('docs/fleditor_site/js/fleditor.js');
const doc = read('doc_src/FLEDITOR.md');
const example = read('examples/task_topic/application_bus.fl');
function assert(ok, message) { if (!ok) throw new Error('task_topic_monitoring_smoke: ' + message); }
assert(header.includes('FlatRuntimeTopicTelemetry') && header.includes('FlatRuntimeTopicEventTelemetry'), 'topic telemetry structs must be defined');
assert(runtime.includes('flat_runtime_wasm_topic_telemetry') && runtime.includes('flat_runtime_wasm_topic_event_telemetry'), 'runtime must export WASM topic telemetry');
assert(bridge.includes('flat_wasm_topic_stats_json') && bridge.includes('eventName'), 'WASM JSON bridge must expose topic and event registry');
assert(wasmMake.includes('_flat_wasm_topic_stats_json'), 'topic telemetry JSON must be exported by Emscripten');
assert(html.includes('id="monitoringTopicsSummary"') && html.includes('id="monitoringTopicEventsList"'), 'Tasks view must include application-topic monitoring');
assert(js.includes("wasmModule.ccall('flat_wasm_topic_stats_json'") && js.includes('Application topics'), 'Tasks view must render topic registry');
assert(example.includes('task.createTopic') && example.includes('task.emit'), 'examples/task_topic must demonstrate the application bus');
assert(doc.includes('application topic') || doc.includes('application-topic') || doc.includes('Application topics'), 'FLEditor docs must mention application-topic monitoring');
console.log('OK: FLEditor application-topic monitoring contract smoke');