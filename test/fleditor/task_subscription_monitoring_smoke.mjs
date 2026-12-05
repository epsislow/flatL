#!/usr/bin/env node
/** Task-to-subscription observability contract smoke. */
import fs from 'fs';
import path from 'path';
import { fileURLToPath } from 'url';
const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const read = (p) => fs.readFileSync(path.join(repo, p), 'utf8');
const header = read('include/flat_runtime.h');
const runtime = read('src/common/flat_runtime.c');
const bridge = read('src/fleditor_wasm/flat_wasm.c');
const wasmMake = read('Makefile.wasm');
const html = read('docs/fleditor_site/index.html');
const js = read('docs/fleditor_site/js/fleditor.js');
const doc = read('doc_src/FLEDITOR.md');
function assert(ok, message) { if (!ok) throw new Error('task_subscription_monitoring_smoke: ' + message); }
assert(header.includes('source_subscription_id') && header.includes('FlatRuntimeSubscriptionTelemetry'), 'telemetry structs must expose task source and subscription records');
assert(runtime.includes('item.source_subscription_id = task->event_handler_accounted ? task->event_subscription_id : 0;'), 'task telemetry must identify the active source subscription');
assert(runtime.includes('flat_runtime_wasm_subscription_telemetry') && runtime.includes('item.active_handlers') && runtime.includes('item.queued'), 'runtime must export subscription occupancy and handler counts');
assert(bridge.includes('flat_wasm_subscription_stats_json') && bridge.includes('sourceSubscriptionId'), 'WASM JSON bridge must expose task and subscription linkage');
assert(wasmMake.includes('_flat_wasm_subscription_stats_json'), 'subscription telemetry JSON must be exported by Emscripten');
assert(html.includes('id="monitoringSubscriptionsSummary"') && html.includes('id="monitoringSubscriptionsList"'), 'Tasks view must include subscription monitoring');
assert(js.includes("wasmModule.ccall('flat_wasm_subscription_stats_json'") && js.includes('Source subscription #'), 'Tasks view must render subscription linkage and details');
assert(js.includes('Pending events') && js.includes('Active handlers'), 'subscription cards must show pending and active work');
assert(doc.includes('source subscription ID') && doc.includes('pending event count'), 'FLEditor docs must explain task/subscription correlation');
console.log('OK: FLEditor task/subscription monitoring contract smoke');
