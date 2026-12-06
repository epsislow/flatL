#!/usr/bin/env node
/**
 * Unit smoke for fleditor theme helpers (no browser).
 */
import { createRequire } from 'module';
import { fileURLToPath } from 'url';
import path from 'path';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const themeJs = path.join(repo, 'docs/fleditor_site/js/fleditor-theme.js');
const settingsJs = path.join(repo, 'docs/fleditor_site/js/fleditor-settings.js');

const require = createRequire(import.meta.url);
require(themeJs);
require(settingsJs);

const T = globalThis.FleditorTheme;
const S = globalThis.FleditorSettings;

class MemStorage {
  constructor() {
    this.map = new Map();
  }
  getItem(k) {
    return this.map.has(k) ? this.map.get(k) : null;
  }
  setItem(k, v) {
    this.map.set(k, String(v));
  }
  removeItem(k) {
    this.map.delete(k);
  }
}

const dark = T.effectiveTokens(T.defaultThemeState());
if (dark['fl-bg'] !== '#141418' || dark['fl-panel-bg'] !== '#1c1c22') {
  console.error('theme_smoke: dark tokens', dark['fl-bg'], dark['fl-panel-bg']);
  process.exit(1);
}
if (dark['fl-editor-fl-bg'] !== '#1c1c22' || dark['fl-editor-hex-bg'] !== '#1c1c22') {
  console.error('theme_smoke: editor split tokens', dark['fl-editor-fl-bg']);
  process.exit(1);
}

const migrated = T.normalizeTokens({ 'fl-editor-pane-bg': '#010203', 'fl-editor-gutter-bg': '#040506' });
if (migrated['fl-editor-fl-bg'] !== '#010203' || migrated['fl-editor-text-gutter'] !== '#040506') {
  console.error('theme_smoke: legacy editor token migration', migrated);
  process.exit(1);
}

let st = T.setActivePreset(T.defaultThemeState(), 'light');
const light = T.effectiveTokens(st);
if (light['fl-bg'] === dark['fl-bg']) {
  console.error('theme_smoke: light should differ from dark');
  process.exit(1);
}

st = T.setTokenOverride(st, 'fl-bg', '#010101');
if (st.activePresetId !== T.CUSTOM_PRESET_ID) {
  console.error('theme_smoke: override should switch to custom', st.activePresetId);
  process.exit(1);
}
if (T.effectiveTokens(st)['fl-bg'] !== '#010101') {
  console.error('theme_smoke: override value');
  process.exit(1);
}

const added = T.addUserPreset(st, 'Test', T.effectiveTokens(st));
st = added.state;
if (!T.isUserPresetId(added.id)) {
  console.error('theme_smoke: user id');
  process.exit(1);
}
st = T.deleteUserPreset(st, added.id);
if (st.userPresets.length !== 0) {
  console.error('theme_smoke: delete user preset');
  process.exit(1);
}

const store = new MemStorage();
T.saveThemeState(store, T.setActivePreset(T.defaultThemeState(), 'carbon'));
const loaded = T.loadThemeState(store);
if (loaded.activePresetId !== 'carbon') {
  console.error('theme_smoke: roundtrip', loaded);
  process.exit(1);
}

const ep = T.loadEditorPrefs(store);
if (ep.fontSize !== T.DEFAULT_EDITOR_PREFS.fontSize) {
  console.error('theme_smoke: editor prefs default');
  process.exit(1);
}
T.saveEditorPrefs(store, { fontSize: 16 });
if (T.loadEditorPrefs(store).fontSize !== 16) {
  console.error('theme_smoke: editor prefs save');
  process.exit(1);
}

const uiwebDefaults = T.loadUiWebPrefs(store);
if (uiwebDefaults.presentationMode !== 'embedded' || uiwebDefaults.desktopLayout !== 'tabs') {
  console.error('theme_smoke: UIWeb presentation defaults', uiwebDefaults);
  process.exit(1);
}
T.saveUiWebPrefs(store, { presentationMode: 'popup', desktopLayout: 'panels' });
const uiwebSaved = T.loadUiWebPrefs(store);
if (uiwebSaved.presentationMode !== 'popup' || uiwebSaved.desktopLayout !== 'panels') {
  console.error('theme_smoke: UIWeb prefs roundtrip', uiwebSaved);
  process.exit(1);
}
T.saveUiWebPrefs(store, { presentationMode: 'invalid', desktopLayout: 'invalid' });
const uiwebNormalized = T.loadUiWebPrefs(store);
if (uiwebNormalized.presentationMode !== 'embedded' || uiwebNormalized.desktopLayout !== 'tabs') {
  console.error('theme_smoke: UIWeb prefs normalization', uiwebNormalized);
  process.exit(1);
}

const store2 = new MemStorage();
T.saveThemeState(store2, T.setActivePreset(T.defaultThemeState(), 'light'));
T.saveEditorPrefs(store2, { fontSize: 18 });
T.saveHttpPrefs(store2, { allowCrossOrigin: false });
if (T.loadHttpPrefs(store2).allowCrossOrigin !== false) {
  console.error('theme_smoke: http prefs save');
  process.exit(1);
}
const netPrefs = T.saveNetworkPrefs(store2, {
  simulatorEnabled: false,
  tcpEnabled: false,
  udpEnabled: true,
  maxEndpoints: 4096,
  udpMaxDatagrams: 512,
  udpMaxBytes: 2097152,
  tcpMaxPeerBytes: 2097152,
  tcpMaxTotalBytes: 33554432,
  tcpMaxBacklog: 32,
  ephemeralPortFirst: 50000,
  ephemeralPortLast: 60000,
});
if (!netPrefs || netPrefs.simulatorEnabled !== false || netPrefs.tcpEnabled !== false ||
    netPrefs.udpEnabled !== true || netPrefs.maxEndpoints !== 4096 ||
    netPrefs.udpMaxDatagrams !== 512 || netPrefs.tcpMaxBacklog !== 32 ||
    netPrefs.ephemeralPortFirst !== 50000 || netPrefs.ephemeralPortLast !== 60000) {
  console.error('theme_smoke: networking prefs save', netPrefs);
  process.exit(1);
}
T.resetAllSettings(store2);
if (store2.getItem(T.THEME_KEY) != null || T.loadEditorPrefs(store2).fontSize !== 14) {
  console.error('theme_smoke: resetAllSettings');
  process.exit(1);
}
if (
  store2.getItem(T.HTTP_PREFS_KEY) != null ||
  T.loadHttpPrefs(store2).allowCrossOrigin !== true
) {
  console.error('theme_smoke: resetAllSettings http prefs');
  process.exit(1);
}
if (
  store2.getItem(T.NETWORK_PREFS_KEY) != null ||
  T.loadNetworkPrefs(store2).simulatorEnabled !== true ||
  T.loadNetworkPrefs(store2).tcpEnabled !== true ||
  T.loadNetworkPrefs(store2).udpEnabled !== true
) {
  console.error('theme_smoke: resetAllSettings networking prefs');
  process.exit(1);
}
if (store2.getItem(T.UIWEB_PREFS_KEY) != null || T.loadUiWebPrefs(store2).presentationMode !== 'embedded' ||
    T.loadUiWebPrefs(store2).desktopLayout !== 'tabs') {
  console.error('theme_smoke: resetAllSettings UIWeb prefs');
  process.exit(1);
}
const clampedNetworkPrefs = T.saveNetworkPrefs(store2, {
  maxEndpoints: 0,
  udpMaxBytes: 999999999,
  tcpMaxBacklog: 9999,
  ephemeralPortFirst: 65000,
  ephemeralPortLast: 64000,
});
if (clampedNetworkPrefs.maxEndpoints !== 1 || clampedNetworkPrefs.udpMaxBytes !== 67108864 ||
    clampedNetworkPrefs.tcpMaxBacklog !== 1024 || clampedNetworkPrefs.ephemeralPortLast !== 65535) {
  console.error('theme_smoke: networking prefs bounds', clampedNetworkPrefs);
  process.exit(1);
}

const netStore = new MemStorage();
T.saveNetworkPrefs(netStore, {
  simulatorEnabled: false,
  tcpEnabled: false,
  udpEnabled: true,
  maxEndpoints: 77,
  udpMaxDatagrams: 88,
  udpMaxBytes: 9999,
  tcpMaxPeerBytes: 12345,
  tcpMaxTotalBytes: 54321,
  tcpMaxBacklog: 7,
  ephemeralPortFirst: 55000,
  ephemeralPortLast: 55100,
});
globalThis.localStorage = netStore;
let configureCall = null;
const applied = S.applyNetworkingToWasm({
  ccall(name, returnType, argTypes, args) {
    configureCall = { name, returnType, argTypes, args };
    return 0;
  },
});
delete globalThis.localStorage;
if (!applied || !configureCall || configureCall.name !== 'flat_wasm_virtual_net_configure' ||
    configureCall.args.length !== 11 || configureCall.args[0] !== 0 ||
    configureCall.args[1] !== 0 || configureCall.args[2] !== 1 ||
    configureCall.args[3] !== 77 || configureCall.args[8] !== 7 ||
    configureCall.args[9] !== 55000 || configureCall.args[10] !== 55100) {
  console.error('theme_smoke: WASM network config bridge', configureCall);
  process.exit(1);
}

console.log('OK: fleditor theme smoke');
