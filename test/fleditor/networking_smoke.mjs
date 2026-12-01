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
T.saveRemoteTunnelPrefs(storage, { maxFrameBytes: 16777216 });
if (T.loadRemoteTunnelPrefs(storage).maxFrameBytes !== 1048592) {
  throw new Error('Remote Tunnel frame preference should clamp to FLT1 header plus 1 MiB payload');
}
T.saveNetworkPrefs(storage, { ephemeralPortFirst: 65000, ephemeralPortLast: 64000 });
const normalized = T.loadNetworkPrefs(storage);
if (normalized.ephemeralPortLast < normalized.ephemeralPortFirst) {
  throw new Error('ephemeral port range should normalize to a valid range');
}

const remoteDefaults = T.loadRemoteTunnelPrefs(storage);
if (remoteDefaults.protocol !== 'ws' || remoteDefaults.host !== '127.0.0.1' || remoteDefaults.port !== 8080) {
  throw new Error('remote tunnel defaults should target localhost');
}
T.saveRemoteTunnelPrefs(storage, { protocol: 'ws', host: '127.0.0.1', port: 8080 });
if (T.buildRemoteTunnelUrl(T.loadRemoteTunnelPrefs(storage)) !== 'ws://127.0.0.1:8080') {
  throw new Error('IPv4 localhost URL should be constructed correctly');
}
if (T.buildRemoteTunnelUrl({ protocol: 'wss', host: 'relay.example.com', port: 443 }) !== 'wss://relay.example.com') {
  throw new Error('DNS hostname URL should be constructed correctly');
}
if (T.buildRemoteTunnelUrl({ protocol: 'ws', host: '::1', port: 8080 }) !== 'ws://[::1]:8080') {
  throw new Error('IPv6 URL should be bracketed correctly');
}
if (T.buildRemoteTunnelUrl({ protocol: 'ws', host: '[::1]', port: 8080 }) !== 'ws://[::1]:8080') {
  throw new Error('bracketed IPv6 input should be accepted');
}
for (const host of ['', 'http://127.0.0.1', '127.0.0.1/path', 'bad host', 'user@host']) {
  let rejected = false;
  try { T.buildRemoteTunnelUrl({ host, port: 8080 }); } catch (_e) { rejected = true; }
  if (!rejected) throw new Error(`invalid Remote Tunnel host was accepted: ${host}`);
}
let badPortRejected = false;
try { T.buildRemoteTunnelUrl({ host: '127.0.0.1', port: 65536 }); } catch (_e) { badPortRejected = true; }
if (!badPortRejected) throw new Error('out-of-range Remote Tunnel port was accepted');
T.resetAllSettings(storage);
if (T.loadRemoteTunnelPrefs(storage).host !== '127.0.0.1' || storage.getItem(T.REMOTE_TUNNEL_PREFS_KEY) != null) {
  throw new Error('resetAllSettings should clear the Remote Tunnel endpoint profile');
}

const html = fs.readFileSync(path.join(repo, 'docs/fleditor_site/index.html'), 'utf8');
const settings = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor-settings.js'), 'utf8');
const wasm = fs.readFileSync(path.join(repo, 'src/fleditor_wasm/flat_wasm.c'), 'utf8');
const wasmMake = fs.readFileSync(path.join(repo, 'Makefile.wasm'), 'utf8');
const appJs = fs.readFileSync(path.join(repo, 'docs/fleditor_site/js/fleditor.js'), 'utf8');
for (const id of [
  'settingsNetLiveSummary', 'settingsNetStatTcpListeners', 'settingsNetStatTcpPeers',
  'settingsNetStatTcpPending', 'settingsNetStatTcpBytes', 'settingsNetStatTcpBackpressure',
  'settingsNetStatUdpEndpoints', 'settingsNetStatUdpDatagrams',
  'settingsNetStatUdpBytes', 'settingsNetStatUdpBackpressure', 'settingsNetRefresh',
]) {
  if (!html.includes(`id="${id}"`)) throw new Error(`missing live stats UI element: ${id}`);
}
for (const id of ['settingsRemoteTunnelProtocol', 'settingsRemoteTunnelHost', 'settingsRemoteTunnelPort', 'settingsRemoteTunnelToken', 'settingsRemoteTunnelCopyUrl', 'settingsRemoteTunnelStatus', 'settingsRemoteTunnelConnect', 'settingsRemoteTunnelDisconnect', 'settingsRemoteTunnelState', 'settingsRemoteTunnelAuthenticated', 'settingsRemoteTunnelMessages', 'settingsRemoteTunnelPongs']) {
  if (!html.includes(`id="${id}"`)) throw new Error(`missing Remote Tunnel settings UI element: ${id}`);
}
if (!html.includes('fleditor-settings.js?v=2') || !appJs.includes('wasm/flatl.js?v=remote-tunnel-1')) {
  throw new Error('Remote Tunnel UI/WASM cache versions were not bumped');
}
if (!settings.includes('saveRemoteTunnelFromForm') || !settings.includes('buildRemoteTunnelUrl') ||
    !settings.includes('connectRemoteTunnel') || !settings.includes('disconnectRemoteTunnel') ||
    !settings.includes('status.authenticated') || !settings.includes('flat_wasm_tunnel_status_json') ||
    !settings.includes('flat_wasm_tunnel_poll')) {
  throw new Error('Remote Tunnel settings controller is missing profile persistence, URL validation or lifecycle controls');
}
if (!wasm.includes('flat_wasm_tunnel_connect') || !wasm.includes('flat_wasm_tunnel_disconnect') ||
    !wasm.includes('flat_wasm_tunnel_status_json') || !wasm.includes('g_fleditor_tunnel_runtime') ||
    !wasm.includes('g_fleditor_tunnel_client ? \"connecting\" : \"disconnected\"') || !wasmMake.includes('_flat_wasm_tunnel_connect') ||
    !wasmMake.includes('_flat_wasm_tunnel_poll')) {
  throw new Error('Persistent Remote Tunnel WASM lifecycle exports are missing');
}
if (wasm.includes('flat_wasm_run_scheduled') && !wasm.includes('g_fleditor_tunnel_runtime')) {
  throw new Error('Remote Tunnel must own a runtime separate from the one-shot program runtime');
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
