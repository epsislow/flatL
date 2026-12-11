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
const routePrefs = T.saveRemoteTunnelPrefs(storage, {
  tcpRoutingEnabled: true,
  tcpRoutes: [
    { host: 'API.Example.com.', portStart: 443, portEnd: 443 },
    { host: '[2001:db8::1]', portStart: 8000, portEnd: 8010 },
    { host: 'api.example.com', portStart: 443, portEnd: 443 },
    { host: 'bad host', portStart: 1, portEnd: 2 },
    { host: '*.example.com', portStart: 443, portEnd: 443 },
    { host: 'api.example.com', portStart: 9000, portEnd: 8000 },
  ],
});
if (routePrefs.tcpRoutes.length !== 2) {
  throw new Error('TCP route rules should normalize, reject invalid entries and deduplicate');
}
if (!T.remoteTcpRouteMatches(routePrefs, 'api.example.com', 443) ||
    !T.remoteTcpRouteMatches(routePrefs, 'API.EXAMPLE.COM.', 443) ||
    !T.remoteTcpRouteMatches(routePrefs, '2001:db8::1', 8005)) {
  throw new Error('exact host/port TCP route matching failed');
}
if (T.remoteTcpRouteMatches(routePrefs, 'sub.api.example.com', 443) ||
    T.remoteTcpRouteMatches(routePrefs, 'api.example.com', 444) ||
    T.remoteTcpRouteMatches(Object.assign({}, routePrefs, { tcpRoutingEnabled: false }), 'api.example.com', 443)) {
  throw new Error('TCP routing must require enabled exact host and matching port');
}
const policyBase = Object.assign({}, T.DEFAULT_REMOTE_TUNNEL_PREFS, {
  enabled: true, tcpEnabled: true, udpEnabled: true,
  defaultTransport: 'local', fallback: 'strict',
  tcpRoutingEnabled: true, udpRoutingEnabled: true,
  tcpRoutes: [{ host: 'api.example.com', portStart: 443, portEnd: 443, transport: 'remote' }],
  udpRoutes: [{ host: 'dns.example.com', portStart: 53, portEnd: 53, transport: 'remote' }],
});
const localPolicy = Object.assign({}, T.DEFAULT_NETWORK_PREFS);
let decision = T.resolveNetworkRoute(policyBase, localPolicy, 'tcp', 'api.example.com', 443, true);
if (decision.transport !== 'remote' || decision.reason !== 'matched-rule') {
  throw new Error('TCP remote route policy should select the configured remote transport');
}
decision = T.resolveNetworkRoute(policyBase, localPolicy, 'tcp', 'api.example.com', 443, false);
if (decision.transport !== 'unavailable' || decision.reason !== 'remote-unavailable') {
  throw new Error('strict policy must not silently move a remote route to the local simulator');
}
decision = T.resolveNetworkRoute(Object.assign({}, policyBase, { fallback: 'local' }), localPolicy, 'tcp', 'api.example.com', 443, false);
if (decision.transport !== 'local' || !decision.fallbackApplied) {
  throw new Error('local fallback should apply only when opening a new unavailable remote connection');
}
decision = T.resolveNetworkRoute(policyBase, localPolicy, 'udp', 'dns.example.com', 53, true);
if (decision.transport !== 'remote' || decision.reason !== 'matched-rule') {
  throw new Error('UDP route policy should be independent and select Remote Tunnel');
}
decision = T.resolveNetworkRoute(policyBase, localPolicy, 'udp', '8.8.8.8', 53, false);
if (decision.transport !== 'local' || decision.reason !== 'default') {
  throw new Error('unmatched UDP destinations should use the configured local default');
}
decision = T.resolveNetworkRoute(Object.assign({}, policyBase, { defaultTransport: 'remote', fallback: 'remote' }), localPolicy, 'tcp', 'unmatched.example', 80, true);
if (decision.transport !== 'remote' || decision.reason !== 'default') {
  throw new Error('default remote transport should be selectable independently of route rules');
}
if (!T.remoteUdpRouteMatches(policyBase, 'DNS.EXAMPLE.COM.', 53) ||
    T.remoteUdpRouteMatches(policyBase, 'dns.example.com', 54)) {
  throw new Error('UDP rule matching should use exact host and inclusive port range');
}
const localActionPrefs = Object.assign({}, policyBase, {
  tcpRoutes: [{ host: 'intranet.example', portStart: 8080, portEnd: 8080, transport: 'local' }],
});
decision = T.resolveNetworkRoute(localActionPrefs, localPolicy, 'tcp', 'intranet.example', 8080, false);
if (decision.transport !== 'local' || decision.reason !== 'matched-rule' ||
    T.remoteTcpRouteMatches(localActionPrefs, 'intranet.example', 8080)) {
  throw new Error('explicit Local route rules must override the default and must not be reported as Remote routes');
}
const remoteFallbackPrefs = Object.assign({}, policyBase, {
  defaultTransport: 'local', fallback: 'remote', tcpRoutingEnabled: false,
});
decision = T.resolveNetworkRoute(remoteFallbackPrefs, Object.assign({}, localPolicy, { simulatorEnabled: false }), 'tcp', 'unmatched.example', 80, true);
if (decision.transport !== 'remote' || !decision.fallbackApplied || decision.reason !== 'fallback-remote') {
  throw new Error('remote fallback should be selected only when the remote transport is available');
}
const duplicateActionRules = T.normalizeRemoteTcpRoutes([
  { host: 'same.example', portStart: 80, portEnd: 80, transport: 'remote' },
  { host: 'same.example', portStart: 80, portEnd: 80, transport: 'local' },
]);
if (duplicateActionRules.length !== 1) throw new Error('conflicting duplicate destination rules must be rejected');
T.saveRemoteTunnelPrefs(storage, { tcpRoutes: Array.from({ length: 70 }, (_, i) => ({
  host: 'host' + i + '.example', portStart: 443, portEnd: 443,
})) });
if (T.loadRemoteTunnelPrefs(storage).tcpRoutes.length !== 64) {
  throw new Error('TCP route table must be bounded to 64 entries');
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
for (const id of ['settingsRemoteTunnelProtocol', 'settingsRemoteTunnelHost', 'settingsRemoteTunnelPort', 'settingsRemoteTunnelToken', 'settingsRemoteTunnelCopyUrl', 'settingsRemoteTunnelStatus', 'settingsRemoteTunnelConnect', 'settingsRemoteTunnelDisconnect', 'settingsRemoteTunnelState', 'settingsRemoteTunnelAuthenticated', 'settingsRemoteTunnelMessages', 'settingsRemoteTunnelPongs', 'settingsRemoteTunnelRoutingEnabled', 'settingsRemoteTunnelEnabled', 'settingsRemoteTunnelTcpEnabled', 'settingsRemoteTunnelUdpEnabled', 'settingsNetworkDefaultTransport', 'settingsNetworkFallback', 'settingsRemoteTunnelUdpRoutingEnabled', 'settingsRemoteTunnelUdpRouteHost', 'settingsRemoteTunnelUdpRoutePortStart', 'settingsRemoteTunnelUdpRoutePortEnd', 'settingsRemoteTunnelUdpRouteAdd', 'settingsRemoteTunnelUdpRouteList', 'settingsRemoteTunnelRouteHost', 'settingsRemoteTunnelRoutePortStart', 'settingsRemoteTunnelRoutePortEnd', 'settingsRemoteTunnelRouteAdd', 'settingsRemoteTunnelRouteList', 'settingsRemoteTunnelRouteStatus']) {
  if (!html.includes(`id="${id}"`)) throw new Error(`missing Remote Tunnel settings UI element: ${id}`);
}
if (!settings.includes('normalizeRemoteTcpRoutes') || !settings.includes('addRemoteTunnelRoute') ||
    !settings.includes('settingsRemoteTunnelRoutingEnabled') || !settings.includes('remoteTunnelPrefs.tcpRoutes') || !settings.includes('remoteTunnelPrefs.udpRoutes') || !settings.includes('addRemoteTunnelUdpRoute')) {
  throw new Error('Remote Tunnel TCP route rule editor is missing persistence or event wiring');
}
if (!html.includes('exact destination hosts') || !html.includes('applied to new TCP connections at the start of each program run') || !html.includes('Strict — fail connection') || !html.includes('Local simulator')) {
  throw new Error('TCP route UI must clearly describe exact-match rules and current transport boundary');
}
if (!html.includes('fleditor-settings.js?v=remote-udp-tunnel-2') || !html.includes('fleditor-theme.js?v=remote-udp-tunnel-2') || !html.includes('fleditor-settings.css?v=remote-udp-tunnel-2') || !appJs.includes('wasm/flatl.js?v=dbsl-sqlite-file-handles-1')) {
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
if (!settings.includes('flat_wasm_tunnel_tcp_routing_configure') || !settings.includes('flat_wasm_tunnel_tcp_routing_add') || !settings.includes('normalizeRemoteTcpRoutes')) {
  throw new Error('TCP route preferences are not synchronized into the native runtime');
}
if (!settings.includes('flat_wasm_tunnel_udp_routing_configure') || !settings.includes('flat_wasm_tunnel_udp_routing_add') || !settings.includes('normalizeRemoteUdpRoutes')) {
  throw new Error('UDP route preferences are not synchronized into the native runtime');
}
if (!wasm.includes('flat_tunnel_runtime_udp_client_message') || !wasm.includes('fleditor_tunnel_run_udp_attach') || !wasm.includes('flat_runtime_wasm_set_udp_remote_hooks') || !wasm.includes('flat_tunnel_runtime_udp_client_transport_failed') || !wasmMake.includes('_flat_wasm_tunnel_udp_routing_configure')) {
  throw new Error('Remote UDP bridge is not attached to program runtime or FLT1 message dispatch');
}
if (!wasm.includes('flat_tunnel_runtime_tcp_client_message') || !wasm.includes('fleditor_tunnel_run_tcp_attach') || !wasm.includes('flat_runtime_wasm_set_tcp_remote_hooks') || !wasm.includes('flat_tunnel_runtime_tcp_client_transport_failed') || !wasmMake.includes('_flat_wasm_tunnel_tcp_routing_configure') || !wasm.includes('tcp_debug') || !settings.includes('TCP diagnostic:')) {
  throw new Error('Remote TCP bridge is not attached to program runtime or FLT1 message dispatch');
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
