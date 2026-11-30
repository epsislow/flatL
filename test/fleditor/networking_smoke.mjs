#!/usr/bin/env node
/** FLEditor Networking preferences and live statistics UI contract smoke. */
import { createRequire } from 'module';
import { fileURLToPath } from 'url';
import fs from 'fs';
import path from 'path';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const require = createRequire(import.meta.url);
require(path.join(repo, 'docs/fleditor_site/js/fleditor-theme.js'));
require(path.join(repo, 'docs/fleditor_site/js/fleditor-settings.js'));
const T = globalThis.FleditorTheme;

class MemStorage {
  constructor() { this.map = new Map(); }
  getItem(key) { return this.map.has(key) ? this.map.get(key) : null; }
  setItem(key, value) { this.map.set(key, String(value)); }
  removeItem(key) { this.map.delete(key); }
}

const storage = new MemStorage();
const defaults = T.loadNetworkPrefs(storage);
if (!defaults.simulatorEnabled || !defaults.tcpEnabled || !defaults.udpEnabled) {
  throw new Error('network defaults should enable simulator, TCP and UDP');
}
T.saveNetworkPrefs(storage, { tcpEnabled: false, udpMaxBytes: 4096 });
const saved = T.loadNetworkPrefs(storage);
if (saved.tcpEnabled !== false || saved.udpMaxBytes !== 4096) {
  throw new Error('network preferences did not persist');
}
T.saveNetworkPrefs(storage, { ephemeralPortFirst: 65000, ephemeralPortLast: 64000 });
const normalized = T.loadNetworkPrefs(storage);
if (normalized.ephemeralPortLast < normalized.ephemeralPortFirst) {
  throw new Error('ephemeral port range should normalize to a valid range');
}

const html = fs.readFileSync(path.join(repo, 'docs/fleditor_site/index.html'), 'utf8');
const settings = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor-settings.js'), 'utf8');
const wasm = fs.readFileSync(path.join(repo, 'src/fleditor_wasm/flat_wasm.c'), 'utf8');
const wasmMake = fs.readFileSync(path.join(repo, 'Makefile.wasm'), 'utf8');
for (const id of [
  'settingsNetLiveSummary', 'settingsNetStatTcpListeners', 'settingsNetStatTcpPeers',
  'settingsNetStatTcpPending', 'settingsNetStatTcpBytes', 'settingsNetStatTcpBackpressure',
  'settingsNetStatUdpEndpoints', 'settingsNetStatUdpDatagrams',
  'settingsNetStatUdpBytes', 'settingsNetStatUdpBackpressure', 'settingsNetRefresh',
]) {
  if (!html.includes(`id="${id}"`)) throw new Error(`missing live stats UI element: ${id}`);
}
if (!settings.includes("flat_wasm_virtual_net_stats_json") ||
    !settings.includes('networkingStatsTimer')) {
  throw new Error('settings controller does not poll the WASM stats export');
}
if (!wasm.includes('flat_wasm_virtual_net_stats_json') ||
    !wasmMake.includes('_flat_wasm_virtual_net_stats_json')) {
  throw new Error('WASM live stats export is not implemented/exported');
}
console.log('fleditor-networking-smoke: OK');
