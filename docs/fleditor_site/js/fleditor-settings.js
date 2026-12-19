/* global FleditorTheme, FleditorVersion */
(function (global) {
  'use strict';

  const T = FleditorTheme;
  const V = global.FleditorVersion || { FLEDITOR_UI_VERSION: '?' };

  /** @type {ReturnType<typeof T.loadThemeState>} */
  let themeState = T.loadThemeState();
  /** @type {ReturnType<typeof T.loadEditorPrefs>} */
  let editorPrefs = T.loadEditorPrefs();
  /** @type {ReturnType<typeof T.loadTerminalPrefs>} */
  let terminalPrefs = T.loadTerminalPrefs();
  /** @type {ReturnType<typeof T.loadHttpPrefs>} */
  let httpPrefs = T.loadHttpPrefs();
  /** @type {ReturnType<typeof T.loadNetworkPrefs>} */
  let networkPrefs = T.loadNetworkPrefs();
  let remoteTunnelPrefs = T.loadRemoteTunnelPrefs();
  const REMOTE_TUNNEL_TOKEN_SESSION_KEY = 'flatl-fleditor-remote-tunnel-token';
  const DBSL_PREFS_KEY = 'flatl-fleditor-dbsl-prefs';
  /** @type {ReturnType<typeof T.loadEnvPrefs>} */
  let envPrefs = T.loadEnvPrefs();
  let editingEnvKey = null;
  /** @type {ReturnType<typeof T.loadPathPrefs>} */
  let pathPrefs = T.loadPathPrefs();
  let monitoringPrefs = T.loadMonitoringPrefs();
  let uiwebPrefs = T.loadUiWebPrefs();

  /** @type {null | HTMLElement} */
  let appEl = null;
  /** @type {null | (() => import('codemirror').Editor | null)} */
  let getCm = null;
  /** @type {null | (() => import('xterm').Terminal | null)} */
  let getTerm = null;
  /** @type {null | (() => void)} */
  let onRefreshLayout = null;

  /** @type {null | ((opts: object) => Promise<string | null>)} */
  let showPromptFn = null;
  /** @type {null | ((msg: string, title?: string) => Promise<void>)} */
  let showAlertFn = null;
  /** @type {null | (() => string | null)} */
  let getWasmToolchainVersion = null;
  /** @type {null | (() => string | null)} */
  let getWasmMods = null;
  let getWasmModule = null;
  let getStorageAdapter = null;
  let isRuntimeRunning = null;
  let networkingStatsTimer = null;
  let dbmarAdminToken = '';
  let dbmarAdminBusy = false;
  let dbmarSelectedDbid = '';
  let dbmarSelectedType = 'shared';
  let dbmarSqlBusy = false;
  let remoteTunnelPollTimer = null;

  let dialog = null;
  let themeSelect = null;
  let tokenCustomizeRoot = null;

  function persistThemeAndApply() {
    themeState = T.saveThemeState(null, themeState);
    if (appEl) {
      T.applyTheme(appEl, T.effectiveTokens(themeState));
    }
    applyTerminalTheme();
    refreshThemeSelect();
    syncTokenInputs();
  }

  function applyTerminalTheme() {
    const term = getTerm ? getTerm() : null;
    if (!term) {
      return;
    }
    const tokens = T.effectiveTokens(themeState);
    term.options.theme = T.xtermThemeFromTokens(tokens);
    if (typeof term.refresh === 'function') {
      term.refresh(0, term.rows - 1);
    }
  }

  function applyEditorPrefs() {
    const cm = getCm ? getCm() : null;
    if (!cm) {
      return;
    }
    cm.setOption('lineNumbers', editorPrefs.lineNumbers);
    cm.setOption('lineWrapping', editorPrefs.wordWrap);
    cm.setOption('tabSize', editorPrefs.tabSize);
    cm.setOption('indentUnit', editorPrefs.tabSize);
    const wrap = cm.getWrapperElement();
    if (wrap) {
      wrap.style.fontSize = editorPrefs.fontSize + 'px';
    }
    cm.refresh();
  }

  function applyTerminalPrefs() {
    const term = getTerm ? getTerm() : null;
    if (!term) {
      return;
    }
    term.options.fontSize = terminalPrefs.fontSize;
    if (onRefreshLayout) {
      onRefreshLayout();
    }
  }

  function applyHttpPrefs() {
    global.FLAT_HTTP_ALLOW_CROSS_ORIGIN = httpPrefs.allowCrossOrigin !== false;
  }

  function syncUiwebSettingsFields() {
    const presentation = document.getElementById('settingsUiwebPresentation');
    const layout = document.getElementById('settingsUiwebDesktopLayout');
    const field = document.getElementById('settingsUiwebDesktopLayoutField');
    const isEmbedded = !presentation || presentation.value === 'embedded';
    if (layout) layout.disabled = !isEmbedded;
    if (field) field.classList.toggle('is-disabled', !isEmbedded);
  }

  function saveUiwebFromForm() {
    const presentation = document.getElementById('settingsUiwebPresentation');
    const layout = document.getElementById('settingsUiwebDesktopLayout');
    uiwebPrefs = T.saveUiWebPrefs(null, {
      presentationMode: presentation ? presentation.value : uiwebPrefs.presentationMode,
      desktopLayout: layout ? layout.value : uiwebPrefs.desktopLayout,
    });
    const host = global.fleditorUiWebHost;
    if (host && typeof host.configure === 'function') host.configure(uiwebPrefs);
    syncUiwebSettingsFields();
    const status = document.getElementById('settingsUiwebStatus');
    if (status) status.textContent = 'Saved. Changes apply to the next FlatL Run.';
  }

  function refreshThemeSelect() {
    if (!themeSelect) {
      return;
    }
    themeSelect.innerHTML = '';
    const opts = T.listPresetOptions(themeState);
    /** @type {HTMLOptGroupElement | null} */
    let userGroup = null;
    for (let i = 0; i < opts.length; i++) {
      const o = opts[i];
      if (o.kind === 'user' && !userGroup) {
        userGroup = document.createElement('optgroup');
        userGroup.label = 'My themes';
        themeSelect.appendChild(userGroup);
      }
      const opt = document.createElement('option');
      opt.value = o.id;
      opt.textContent = o.name;
      if (o.kind === 'user' && userGroup) {
        userGroup.appendChild(opt);
      } else {
        themeSelect.appendChild(opt);
      }
    }
    const active = themeState.activePresetId;
    themeSelect.value = active;
    if (themeSelect.value !== active) {
      themeSelect.value = T.CUSTOM_PRESET_ID;
    }
  }

  function hexForColorInput(cssColor) {
    if (!cssColor || cssColor.charAt(0) !== '#') {
      return '#000000';
    }
    if (cssColor.length === 4) {
      return (
        '#' +
        cssColor[1] +
        cssColor[1] +
        cssColor[2] +
        cssColor[2] +
        cssColor[3] +
        cssColor[3]
      );
    }
    return cssColor.slice(0, 7);
  }

  function buildTokenCustomizeUI() {
    if (!tokenCustomizeRoot) {
      return;
    }
    tokenCustomizeRoot.innerHTML = '';
    const tokens = T.effectiveTokens(themeState);
    const groups = T.GROUP_LABELS;
    const byGroup = {};
    for (let i = 0; i < T.TOKEN_KEYS.length; i++) {
      const key = T.TOKEN_KEYS[i];
      const meta = T.TOKEN_META[key] || { label: key, group: 'chrome' };
      if (!byGroup[meta.group]) {
        byGroup[meta.group] = [];
      }
      byGroup[meta.group].push({ key: key, label: meta.label });
    }
    const groupOrder = [
      'chrome',
      'project',
      'editorFl',
      'syntaxFl',
      'editorText',
      'editorHex',
      'terminal',
    ];
    for (let g = 0; g < groupOrder.length; g++) {
      const gid = groupOrder[g];
      const items = byGroup[gid];
      if (!items || !items.length) {
        continue;
      }
      const details = document.createElement('details');
      details.className = 'fleditor-settings-token-group';
      details.open = gid === 'project' || gid === 'editorFl';
      const summary = document.createElement('summary');
      summary.textContent = groups[gid] || gid;
      details.appendChild(summary);
      for (let j = 0; j < items.length; j++) {
        const item = items[j];
        const row = document.createElement('div');
        row.className = 'fleditor-settings-token-row';
        row.dataset.tokenKey = item.key;
        const lab = document.createElement('label');
        lab.textContent = item.label;
        const color = document.createElement('input');
        color.type = 'color';
        color.value = hexForColorInput(tokens[item.key]);
        color.dataset.tokenKey = item.key;
        const text = document.createElement('input');
        text.type = 'text';
        text.value = tokens[item.key] || '';
        text.spellcheck = false;
        text.autocomplete = 'off';
        text.dataset.tokenKey = item.key;
        function applyFromInputs(key, val) {
          themeState = T.setTokenOverride(themeState, key, val.trim());
          persistThemeAndApply();
        }
        color.addEventListener('input', function () {
          text.value = color.value;
          applyFromInputs(item.key, color.value);
        });
        text.addEventListener('change', function () {
          color.value = hexForColorInput(text.value);
          applyFromInputs(item.key, text.value);
        });
        row.appendChild(lab);
        row.appendChild(color);
        row.appendChild(text);
        details.appendChild(row);
      }
      tokenCustomizeRoot.appendChild(details);
    }
  }

  function syncTokenInputs() {
    if (!tokenCustomizeRoot) {
      return;
    }
    const tokens = T.effectiveTokens(themeState);
    const rows = tokenCustomizeRoot.querySelectorAll('.fleditor-settings-token-row');
    rows.forEach(function (row) {
      const key = row.dataset.tokenKey;
      if (!key) {
        return;
      }
      const color = row.querySelector('input[type="color"]');
      const text = row.querySelector('input[type="text"]');
      if (color && text && tokens[key]) {
        color.value = hexForColorInput(tokens[key]);
        text.value = tokens[key];
      }
    });
  }

  function loadDbslPrefs() {
    try {
      const raw = global.localStorage ? global.localStorage.getItem(DBSL_PREFS_KEY) : null;
      const parsed = raw ? JSON.parse(raw) : null;
      return { persistentMemory: !!(parsed && parsed.persistentMemory === true) };
    } catch (_e) { return { persistentMemory: false }; }
  }

  function saveDbslPrefs(prefs) {
    const next = { persistentMemory: !!(prefs && prefs.persistentMemory === true) };
    if (global.localStorage) global.localStorage.setItem(DBSL_PREFS_KEY, JSON.stringify(next));
    return next;
  }

  async function refreshDbslPanel() {
    const prefs = loadDbslPrefs();
    const toggle = document.getElementById('settingsDbslPersistentMemory');
    const status = document.getElementById('settingsDbslStatus');
    const list = document.getElementById('settingsDbslMemoryList');
    const empty = document.getElementById('settingsDbslMemoryEmpty');
    if (toggle) toggle.checked = prefs.persistentMemory;
    if (list) list.replaceChildren();
    if (!prefs.persistentMemory) {
      if (status) status.textContent = 'Persistent memory is off. :mem:name: databases exist only for the current Run and are discarded when it ends.';
      if (empty) empty.hidden = false;
      return;
    }
    const storage = getStorageAdapter ? getStorageAdapter() : null;
    if (!storage || typeof storage.listNamedMemoryDatabases !== 'function') {
      if (status) status.textContent = 'IndexedDB storage is unavailable; persistent named memory cannot be used in this browser session.';
      if (empty) empty.hidden = false;
      return;
    }
    try {
      const records = await storage.listNamedMemoryDatabases();
      if (status) status.textContent = records.length + ' persistent named database' + (records.length === 1 ? '' : 's') + '.';
      if (empty) empty.hidden = records.length !== 0;
      for (const record of records) {
        const row = document.createElement('div');
        row.className = 'fleditor-env-table-row';
        const name = document.createElement('strong');
        name.className = 'fleditor-env-cell fleditor-env-cell--key';
        name.textContent = ':mem:' + record.name + ':';
        const meta = document.createElement('span');
        meta.className = 'fleditor-env-cell fleditor-env-cell--value';
        meta.textContent = Math.max(0, Math.round(record.size / 1024)) + ' KB';
        const drop = document.createElement('button');
        drop.type = 'button'; drop.className = 'fleditor-env-cell fleditor-io-btn'; drop.textContent = 'Drop';
        drop.dataset.dbslDropName = record.name;
        row.append(name, meta, drop);
        list.appendChild(row);
      }
    } catch (error) {
      if (status) status.textContent = 'Unable to list persistent named databases: ' + error.message;
      if (empty) empty.hidden = true;
    }
  }

  function showSection(sectionId) {
    const sections = document.querySelectorAll('.fleditor-settings-section');
    sections.forEach(function (el) {
      el.hidden = el.dataset.settingsSection !== sectionId;
    });
    const navBtns = document.querySelectorAll('.fleditor-settings-nav-btn');
    navBtns.forEach(function (btn) {
      btn.classList.toggle(
        'fleditor-settings-nav-btn--active',
        btn.dataset.settingsSection === sectionId
      );
    });
    const title = document.getElementById('settingsSectionTitle');
    if (title) {
      const labels = {
        display: 'Display',
        editor: 'Editor',
        terminal: 'Terminal',
        http: 'HTTP',
        networking: 'Networking',
        env: 'Env',
        path: 'Path',
        dbsl: 'DBSL',
        dbmar: 'DBMAR',
        about: 'About',
        monitoring: 'Monitoring',
      };
      title.textContent = labels[sectionId] || 'Settings';
    }
    if (sectionId === 'about') {
      refreshAboutPanel();
    }
    if (sectionId === 'http') {
      refreshHttpPanel();
    }
    if (sectionId === 'networking') {
      refreshNetworkingPanel();
      refreshRemoteTunnelStatus();
      refreshNetworkingStats();
      refreshRemoteTunnelPanel();
    }
    if (sectionId === 'env') {
      refreshEnvPanel();
    }
    if (sectionId === 'path') {
      refreshPathPanel();
    }
    if (sectionId === 'dbsl') {
      refreshDbslPanel();
    }
    if (sectionId === 'dbmar' && dbmarAdminToken) {
      refreshDbmarAdmin();
    }
  }

  function refreshPathPanel() {
    pathPrefs = T.loadPathPrefs();
    const sel = document.getElementById('settingsPathSep');
    if (sel) {
      if (pathPrefs.sep === '/') {
        sel.value = '/';
      } else if (pathPrefs.sep === '\\') {
        sel.value = 'backslash';
      } else {
        sel.value = 'auto';
      }
    }
  }

  function wasmHasModule(name) {
    let modsStr = null;
    if (getWasmMods) {
      try {
        modsStr = getWasmMods();
      } catch (_e) {
        modsStr = null;
      }
    }
    const mods = parseModsList(modsStr);
    return mods.indexOf(name) >= 0;
  }

  function wasmHasHttpModule() {
    return wasmHasModule('http');
  }

  function wasmHasEnvModule() {
    return wasmHasModule('env');
  }

  function refreshHttpPanel() {
    httpPrefs = T.loadHttpPrefs();
    const noMod = document.getElementById('settingsHttpNoModule');
    const controls = document.getElementById('settingsHttpControls');
    const cross = document.getElementById('settingsHttpAllowCrossOrigin');
    const hasHttp = wasmHasHttpModule();
    if (noMod) {
      noMod.hidden = hasHttp;
    }
    if (controls) {
      controls.hidden = !hasHttp;
    }
    if (cross) {
      cross.checked = httpPrefs.allowCrossOrigin !== false;
    }
    applyHttpPrefs();
  }

  function refreshNetworkingPanel() {
    networkPrefs = T.loadNetworkPrefs();
    const fields = {
      settingsNetSimulatorEnabled: 'simulatorEnabled',
      settingsNetTcpEnabled: 'tcpEnabled',
      settingsNetUdpEnabled: 'udpEnabled',
      settingsNetMaxEndpoints: 'maxEndpoints',
      settingsNetUdpMaxDatagrams: 'udpMaxDatagrams',
      settingsNetUdpMaxBytes: 'udpMaxBytes',
      settingsNetTcpMaxPeerBytes: 'tcpMaxPeerBytes',
      settingsNetTcpMaxTotalBytes: 'tcpMaxTotalBytes',
      settingsNetTcpMaxBacklog: 'tcpMaxBacklog',
      settingsNetEphemeralPortFirst: 'ephemeralPortFirst',
      settingsNetEphemeralPortLast: 'ephemeralPortLast',
    };
    Object.keys(fields).forEach(function (id) {
      const el = document.getElementById(id);
      if (!el) return;
      const key = fields[id];
      if (el.type === 'checkbox') el.checked = !!networkPrefs[key];
      else el.value = String(networkPrefs[key]);
    });
    syncNetworkingFieldsDisabled();
    const status = document.getElementById('settingsNetStatus');
    if (status) {
      status.textContent = networkPrefs.simulatorEnabled
        ? 'Enabled. TCP: ' + (networkPrefs.tcpEnabled ? 'on' : 'off') +
          '; UDP: ' + (networkPrefs.udpEnabled ? 'on' : 'off') +
          '. Saved preferences are applied before the next Run.'
        : 'Disabled. Socket APIs are unavailable in the WASM run until the simulator is enabled.';
    }
  }

  function getRemoteTunnelToken() {
    try { return global.sessionStorage ? global.sessionStorage.getItem(REMOTE_TUNNEL_TOKEN_SESSION_KEY) || '' : ''; }
    catch (_e) { return ''; }
  }

  function setRemoteTunnelToken(value) {
    try {
      if (!global.sessionStorage) return false;
      if (value) global.sessionStorage.setItem(REMOTE_TUNNEL_TOKEN_SESSION_KEY, value);
      else global.sessionStorage.removeItem(REMOTE_TUNNEL_TOKEN_SESSION_KEY);
      return true;
    } catch (_e) { return false; }
  }

  function refreshRemoteTunnelPanel() {
    remoteTunnelPrefs = T.loadRemoteTunnelPrefs();
    const protocol = document.getElementById('settingsRemoteTunnelProtocol');
    const host = document.getElementById('settingsRemoteTunnelHost');
    const port = document.getElementById('settingsRemoteTunnelPort');
    const token = document.getElementById('settingsRemoteTunnelToken');
    const timeout = document.getElementById('settingsRemoteTunnelTimeout');
    const maxFrame = document.getElementById('settingsRemoteTunnelMaxFrame');
    if (protocol) protocol.value = remoteTunnelPrefs.protocol;
    if (host) host.value = remoteTunnelPrefs.host;
    if (port) port.value = String(remoteTunnelPrefs.port);
    if (token) token.value = getRemoteTunnelToken();
    if (timeout) timeout.value = String(remoteTunnelPrefs.connectTimeoutMs);
    if (maxFrame) maxFrame.value = String(remoteTunnelPrefs.maxFrameBytes);
    const routingEnabled = document.getElementById('settingsRemoteTunnelRoutingEnabled');
    if (routingEnabled) routingEnabled.checked = !!remoteTunnelPrefs.tcpRoutingEnabled;
    const remoteEnabled = document.getElementById('settingsRemoteTunnelEnabled');
    const remoteTcpEnabled = document.getElementById('settingsRemoteTunnelTcpEnabled');
    const remoteUdpEnabled = document.getElementById('settingsRemoteTunnelUdpEnabled');
    const defaultTransport = document.getElementById('settingsNetworkDefaultTransport');
    const fallback = document.getElementById('settingsNetworkFallback');
    const udpRoutingEnabled = document.getElementById('settingsRemoteTunnelUdpRoutingEnabled');
    if (remoteEnabled) remoteEnabled.checked = !!remoteTunnelPrefs.enabled;
    if (remoteTcpEnabled) remoteTcpEnabled.checked = remoteTunnelPrefs.tcpEnabled !== false;
    if (remoteUdpEnabled) remoteUdpEnabled.checked = remoteTunnelPrefs.udpEnabled !== false;
    if (defaultTransport) defaultTransport.value = remoteTunnelPrefs.defaultTransport || 'local';
    if (fallback) fallback.value = remoteTunnelPrefs.fallback || 'strict';
    if (udpRoutingEnabled) udpRoutingEnabled.checked = !!remoteTunnelPrefs.udpRoutingEnabled;
    renderRemoteTunnelRoutes();
    renderRemoteTunnelUdpRoutes();
    updateRemoteTunnelUrlPreview();
    refreshRemoteTunnelStatus();
  }

  function updateRemoteTunnelUrlPreview() {
    const preview = document.getElementById('settingsRemoteTunnelUrl');
    const status = document.getElementById('settingsRemoteTunnelStatus');
    const copy = document.getElementById('settingsRemoteTunnelCopyUrl');
    if (!preview) return;
    try {
      const url = T.buildRemoteTunnelUrl({
        protocol: (document.getElementById('settingsRemoteTunnelProtocol') || {}).value || remoteTunnelPrefs.protocol,
        host: (document.getElementById('settingsRemoteTunnelHost') || {}).value || '',
        port: Number((document.getElementById('settingsRemoteTunnelPort') || {}).value),
      });
      preview.textContent = url;
      preview.dataset.url = url;
      if (copy) copy.disabled = false;
      if (status) status.textContent = 'Endpoint format is valid. Profile changes are saved automatically.';
    } catch (error) {
      preview.textContent = 'Invalid endpoint';
      delete preview.dataset.url;
      if (copy) copy.disabled = true;
      if (status) status.textContent = error && error.message ? error.message : 'Invalid Remote Tunnel endpoint.';
    }
  }

  function saveRemoteTunnelFromForm() {
    const value = function (id) {
      const el = document.getElementById(id);
      return el ? el.value : '';
    };
    remoteTunnelPrefs = T.saveRemoteTunnelPrefs(null, {
      protocol: value('settingsRemoteTunnelProtocol'),
      host: value('settingsRemoteTunnelHost'),
      port: Number(value('settingsRemoteTunnelPort')),
      connectTimeoutMs: Number(value('settingsRemoteTunnelTimeout')),
      maxFrameBytes: Number(value('settingsRemoteTunnelMaxFrame')),
      enabled: !!(document.getElementById('settingsRemoteTunnelEnabled') || {}).checked,
      tcpEnabled: !!(document.getElementById('settingsRemoteTunnelTcpEnabled') || {}).checked,
      udpEnabled: !!(document.getElementById('settingsRemoteTunnelUdpEnabled') || {}).checked,
      defaultTransport: (document.getElementById('settingsNetworkDefaultTransport') || {}).value || 'local',
      fallback: (document.getElementById('settingsNetworkFallback') || {}).value || 'strict',
      tcpRoutingEnabled: !!(document.getElementById('settingsRemoteTunnelRoutingEnabled') || {}).checked,
      udpRoutingEnabled: !!(document.getElementById('settingsRemoteTunnelUdpRoutingEnabled') || {}).checked,
      tcpRoutes: remoteTunnelPrefs.tcpRoutes || [],
      udpRoutes: remoteTunnelPrefs.udpRoutes || [],
    });
    const tokenValue = value('settingsRemoteTunnelToken');
    const tokenValid = tokenValue.length === 0 || (tokenValue.length >= 16 && tokenValue.length <= 256);
    const tokenSaved = tokenValid ? setRemoteTunnelToken(tokenValue) : false;
    updateRemoteTunnelUrlPreview();
    const status = document.getElementById('settingsRemoteTunnelStatus');
    if (status && !tokenValid) status.textContent = 'Relay tokens must contain 16 to 256 characters.';
    else if (status && !tokenSaved) status.textContent += ' Browser session storage is unavailable; the token was not retained.';
  }

  function renderRemoteTunnelRoutes() {
    const list = document.getElementById('settingsRemoteTunnelRouteList');
    const status = document.getElementById('settingsRemoteTunnelRouteStatus');
    if (!list) return;
    list.textContent = '';
    remoteTunnelPrefs.tcpRoutes = T.normalizeRemoteTcpRoutes(remoteTunnelPrefs.tcpRoutes);
    remoteTunnelPrefs.tcpRoutes.forEach(function (route, index) {
      const item = document.createElement('li');
      const label = document.createElement('span');
      const remove = document.createElement('button');
      label.textContent = route.host + ':' + (route.portStart === route.portEnd
        ? route.portStart : route.portStart + '-' + route.portEnd) + ' → ' + (route.transport === 'remote' ? 'Remote Tunnel' : 'Local simulator');
      remove.type = 'button';
      remove.className = 'fleditor-io-btn';
      remove.textContent = 'Remove';
      remove.setAttribute('aria-label', 'Remove route ' + label.textContent);
      remove.addEventListener('click', function () {
        const routes = remoteTunnelPrefs.tcpRoutes.slice();
        routes.splice(index, 1);
        remoteTunnelPrefs = T.saveRemoteTunnelPrefs(null, { tcpRoutes: routes });
        renderRemoteTunnelRoutes();
      });
      item.appendChild(label);
      item.appendChild(remove);
      list.appendChild(item);
    });
    if (status) {
      status.textContent = remoteTunnelPrefs.tcpRoutes.length
        ? remoteTunnelPrefs.tcpRoutes.length + ' exact TCP route rule(s) saved. ' +
          (remoteTunnelPrefs.tcpRoutingEnabled ? 'TCP rule matching is enabled.' : 'TCP rule matching is disabled.')
        : 'No TCP routing rules configured.';
    }
  }

  function addRemoteTunnelRoute() {
    const hostEl = document.getElementById('settingsRemoteTunnelRouteHost');
    const firstEl = document.getElementById('settingsRemoteTunnelRoutePortStart');
    const lastEl = document.getElementById('settingsRemoteTunnelRoutePortEnd');
    const status = document.getElementById('settingsRemoteTunnelRouteStatus');
    const host = hostEl ? hostEl.value.trim() : '';
    const portStart = Number(firstEl && firstEl.value);
    const portEnd = Number(lastEl && lastEl.value);
    const transport = (document.getElementById('settingsRemoteTunnelRouteTransport') || {}).value || 'remote';
    const route = T.normalizeRemoteTcpRoutes([{ host: host, portStart: portStart, portEnd: portEnd, transport: transport }]);
    if (!route.length) {
      if (status) status.textContent = 'Enter a valid exact hostname/IP and a port range from 1 to 65535.';
      return;
    }
    const routes = (remoteTunnelPrefs.tcpRoutes || []).concat(route);
    const normalized = T.normalizeRemoteTcpRoutes(routes);
    if (normalized.length === (remoteTunnelPrefs.tcpRoutes || []).length) {
      if (status) status.textContent = 'That exact host/port rule already exists or the 64-rule limit was reached.';
      return;
    }
    remoteTunnelPrefs = T.saveRemoteTunnelPrefs(null, { tcpRoutes: normalized });
    if (hostEl) hostEl.value = '';
    renderRemoteTunnelRoutes();
  }

  function renderRemoteTunnelUdpRoutes() {
    const list = document.getElementById('settingsRemoteTunnelUdpRouteList');
    const status = document.getElementById('settingsRemoteTunnelUdpRouteStatus');
    if (!list) return;
    list.textContent = '';
    remoteTunnelPrefs.udpRoutes = T.normalizeRemoteUdpRoutes(remoteTunnelPrefs.udpRoutes);
    remoteTunnelPrefs.udpRoutes.forEach(function (route, index) {
      const item = document.createElement('li');
      const label = document.createElement('span');
      const remove = document.createElement('button');
      label.textContent = route.host + ':' + (route.portStart === route.portEnd ? route.portStart : route.portStart + '-' + route.portEnd) + ' → ' + (route.transport === 'remote' ? 'Remote Tunnel' : 'Local simulator');
      remove.type = 'button'; remove.className = 'fleditor-io-btn'; remove.textContent = 'Remove';
      remove.setAttribute('aria-label', 'Remove UDP route ' + label.textContent);
      remove.addEventListener('click', function () {
        const routes = remoteTunnelPrefs.udpRoutes.slice(); routes.splice(index, 1);
        remoteTunnelPrefs = T.saveRemoteTunnelPrefs(null, { udpRoutes: routes });
        renderRemoteTunnelUdpRoutes();
      });
      item.appendChild(label); item.appendChild(remove); list.appendChild(item);
    });
    if (status) status.textContent = remoteTunnelPrefs.udpRoutes.length
      ? remoteTunnelPrefs.udpRoutes.length + ' exact UDP route rule(s) saved. ' + (remoteTunnelPrefs.udpRoutingEnabled ? 'UDP rule matching is enabled.' : 'UDP rule matching is disabled.')
      : 'No UDP routing rules configured.';
  }

  function addRemoteTunnelUdpRoute() {
    const hostEl = document.getElementById('settingsRemoteTunnelUdpRouteHost');
    const firstEl = document.getElementById('settingsRemoteTunnelUdpRoutePortStart');
    const lastEl = document.getElementById('settingsRemoteTunnelUdpRoutePortEnd');
    const status = document.getElementById('settingsRemoteTunnelUdpRouteStatus');
    const route = T.normalizeRemoteUdpRoutes([{
      host: hostEl ? hostEl.value.trim() : '',
      portStart: Number(firstEl && firstEl.value),
      portEnd: Number(lastEl && lastEl.value),
      transport: (document.getElementById('settingsRemoteTunnelUdpRouteTransport') || {}).value || 'remote',
    }]);
    if (!route.length) { if (status) status.textContent = 'Enter a valid exact hostname/IP and UDP port range from 1 to 65535.'; return; }
    const previous = remoteTunnelPrefs.udpRoutes || [];
    const normalized = T.normalizeRemoteUdpRoutes(previous.concat(route));
    if (normalized.length === previous.length) { if (status) status.textContent = 'That exact UDP host/port/transport rule already exists or the 64-rule limit was reached.'; return; }
    remoteTunnelPrefs = T.saveRemoteTunnelPrefs(null, { udpRoutes: normalized });
    if (hostEl) hostEl.value = '';
    renderRemoteTunnelUdpRoutes();
  }

  function remoteTunnelStateLabel(status) {
    const labels = {
      disconnected: 'Disconnected',
      connecting: 'Connecting to relay',
      handshaking: 'WebSocket connected · FLT1 handshake',
      authenticating: 'Authenticating with relay',
      connected: 'Authenticated · Connected',
      disconnecting: 'Disconnecting',
      error: 'Connection error',
    };
    return labels[status] || 'Disconnected';
  }

  function refreshRemoteTunnelStatus() {
    const Module = getWasmModule ? getWasmModule() : null;
    const statusEl = document.getElementById('settingsRemoteTunnelStatus');
    const stateEl = document.getElementById('settingsRemoteTunnelState');
    const authEl = document.getElementById('settingsRemoteTunnelAuthenticated');
    const messagesEl = document.getElementById('settingsRemoteTunnelMessages');
    const pongsEl = document.getElementById('settingsRemoteTunnelPongs');
    const connectBtn = document.getElementById('settingsRemoteTunnelConnect');
    const disconnectBtn = document.getElementById('settingsRemoteTunnelDisconnect');
    let status;
    if (!Module || typeof Module.ccall !== 'function' ||
        typeof Module._flat_wasm_tunnel_status_json !== 'function') {
      if (stateEl) stateEl.textContent = 'WASM unavailable';
      if (statusEl && !remoteTunnelPollTimer) statusEl.textContent = 'Build or reload the FLEditor WASM module to enable Remote Tunnel.';
      if (connectBtn) connectBtn.disabled = true;
      if (disconnectBtn) disconnectBtn.disabled = true;
      return;
    }
    try {
      status = JSON.parse(Module.ccall('flat_wasm_tunnel_status_json', 'string', [], []));
    } catch (_e) {
      if (statusEl) statusEl.textContent = 'Could not read Remote Tunnel status.';
      return;
    }
    if (stateEl) stateEl.textContent = remoteTunnelStateLabel(status.status);
    if (authEl) authEl.textContent = status.authenticated ? 'Yes' : 'No';
    if (messagesEl) messagesEl.textContent = String(status.messages || 0);
    if (pongsEl) pongsEl.textContent = String(status.pongs || 0);
    if (statusEl) {
      const summary = status.error || (status.authenticated
        ? 'Connected and authenticated with the Remote Tunnel relay.'
        : remoteTunnelStateLabel(status.status) + '.');
      const tcpDebug = typeof status.tcp_debug === 'string' ? status.tcp_debug : '';
      statusEl.textContent = tcpDebug
        ? summary + ' | TCP diagnostic: ' + tcpDebug
        : summary;
    }
    if (connectBtn) connectBtn.disabled = !!status.active;
    if (disconnectBtn) disconnectBtn.disabled = !status.active;
    if (status.status === 'error' || status.status === 'disconnected') {
      if (remoteTunnelPollTimer) {
        global.clearInterval(remoteTunnelPollTimer);
        remoteTunnelPollTimer = null;
      }
    }
  }

  function pollRemoteTunnel() {
    const Module = getWasmModule ? getWasmModule() : null;
    if (!Module || typeof Module._flat_wasm_tunnel_poll !== 'function') {
      if (remoteTunnelPollTimer) global.clearInterval(remoteTunnelPollTimer);
      remoteTunnelPollTimer = null;
      refreshRemoteTunnelStatus();
      return;
    }
    try {
      Module.ccall('flat_wasm_tunnel_poll', 'number', ['number'], [32]);
    } catch (_e) {
      if (remoteTunnelPollTimer) global.clearInterval(remoteTunnelPollTimer);
      remoteTunnelPollTimer = null;
    }
    refreshRemoteTunnelStatus();
  }

  function connectRemoteTunnel() {
    saveRemoteTunnelFromForm();
    const statusEl = document.getElementById('settingsRemoteTunnelStatus');
    const token = getRemoteTunnelToken();
    const Module = getWasmModule ? getWasmModule() : null;
    if (!Module || typeof Module.ccall !== 'function' ||
        typeof Module._flat_wasm_tunnel_connect !== 'function') {
      if (statusEl) statusEl.textContent = 'Remote Tunnel support is missing from this WASM build. Rebuild FLEditor WASM.';
      return;
    }
    if (token.length < 16 || token.length > 256) {
      if (statusEl) statusEl.textContent = 'Enter a relay token containing 16 to 256 characters.';
      return;
    }
    let url;
    try {
      url = T.buildRemoteTunnelUrl({
        protocol: (document.getElementById('settingsRemoteTunnelProtocol') || {}).value,
        host: (document.getElementById('settingsRemoteTunnelHost') || {}).value,
        port: Number((document.getElementById('settingsRemoteTunnelPort') || {}).value),
      });
    } catch (error) {
      if (statusEl) statusEl.textContent = error.message || 'Invalid Remote Tunnel endpoint.';
      return;
    }
    const bytes = new TextEncoder().encode(token);
    const ptr = Module._malloc(bytes.length);
    if (!ptr) {
      if (statusEl) statusEl.textContent = 'Unable to allocate temporary token memory.';
      return;
    }
    Module.HEAPU8.set(bytes, ptr);
    try {
      const rc = Module.ccall('flat_wasm_tunnel_connect', 'number',
        ['string', 'number', 'number', 'number', 'number'],
        [url, ptr, bytes.length, remoteTunnelPrefs.connectTimeoutMs, remoteTunnelPrefs.maxFrameBytes]);
      if (rc !== 0) {
        if (statusEl) statusEl.textContent = rc === -2
          ? 'A Remote Tunnel connection is already active.'
          : 'Could not start Remote Tunnel connection. Check browser WebSocket support and settings.';
        refreshRemoteTunnelStatus();
        return;
      }
      if (statusEl) statusEl.textContent = 'Connecting to ' + url + '…';
      if (remoteTunnelPollTimer) global.clearInterval(remoteTunnelPollTimer);
      remoteTunnelPollTimer = global.setInterval(pollRemoteTunnel, 50);
      pollRemoteTunnel();
    } catch (error) {
      if (statusEl) statusEl.textContent = error && error.message ? error.message : 'Remote Tunnel connection failed.';
    } finally {
      Module.HEAPU8.fill(0, ptr, ptr + bytes.length);
      Module._free(ptr);
    }
  }

  function disconnectRemoteTunnel() {
    const Module = getWasmModule ? getWasmModule() : null;
    if (remoteTunnelPollTimer) global.clearInterval(remoteTunnelPollTimer);
    remoteTunnelPollTimer = null;
    if (Module && typeof Module.ccall === 'function' &&
        typeof Module._flat_wasm_tunnel_disconnect === 'function') {
      try { Module.ccall('flat_wasm_tunnel_disconnect', 'number', [], []); }
      catch (_e) { /* status refresh reports the resulting state */ }
    }
    refreshRemoteTunnelStatus();
  }

  function formatNetworkBytes(value) {
    const n = Math.max(0, Number(value) || 0);
    if (n < 1024) return n + ' B';
    if (n < 1024 * 1024) return (n / 1024).toFixed(1) + ' KiB';
    return (n / (1024 * 1024)).toFixed(2) + ' MiB';
  }

  function refreshNetworkingStats() {
    const summary = document.getElementById('settingsNetLiveSummary');
    if (!summary) return;
    const Module = getWasmModule ? getWasmModule() : null;
    if (!Module || typeof Module.ccall !== 'function') {
      summary.textContent = 'WASM module is not loaded yet.';
      return;
    }
    try {
      const raw = Module.ccall('flat_wasm_virtual_net_stats_json', 'string', [], []);
      const stats = raw ? JSON.parse(raw) : null;
      if (!stats || stats.ok !== true) {
        summary.textContent = 'Runtime statistics are unavailable. Rebuild FLEditor WASM.';
        return;
      }
      const values = {
        settingsNetStatTcpListeners: stats.tcpListeners,
        settingsNetStatTcpPeers: stats.tcpPeers,
        settingsNetStatTcpPending: stats.tcpPendingAccepts,
        settingsNetStatTcpBytes: formatNetworkBytes(stats.tcpQueuedBytes),
        settingsNetStatTcpBackpressure: stats.tcpBackpressure,
        settingsNetStatUdpEndpoints: stats.udpEndpoints,
        settingsNetStatUdpDatagrams: stats.udpQueuedDatagrams,
        settingsNetStatUdpBytes: formatNetworkBytes(stats.udpQueuedBytes),
        settingsNetStatUdpBackpressure: stats.udpBackpressure,
      };
      Object.keys(values).forEach(function (id) {
        const el = document.getElementById(id);
        if (el) el.textContent = String(values[id] == null ? 0 : values[id]);
      });
      summary.textContent = stats.enabled
        ? 'Simulator active · TCP ' + (stats.tcpEnabled ? 'enabled' : 'disabled') +
          ' · UDP ' + (stats.udpEnabled ? 'enabled' : 'disabled')
        : 'Simulator disabled. No virtual endpoints are currently available.';
    } catch (_e) {
      summary.textContent = 'Could not read runtime statistics.';
    }
  }

  function syncNetworkingFieldsDisabled() {
    const simulator = document.getElementById('settingsNetSimulatorEnabled');
    const tcp = document.getElementById('settingsNetTcpEnabled');
    const udp = document.getElementById('settingsNetUdpEnabled');
    const simOn = !simulator || simulator.checked;
    if (tcp) tcp.disabled = !simOn;
    if (udp) udp.disabled = !simOn;
    [
      'settingsNetMaxEndpoints', 'settingsNetEphemeralPortFirst', 'settingsNetEphemeralPortLast',
    ].forEach(function (id) {
      const el = document.getElementById(id);
      if (el) el.disabled = !simOn;
    });
    [
      'settingsNetTcpMaxPeerBytes', 'settingsNetTcpMaxTotalBytes', 'settingsNetTcpMaxBacklog',
    ].forEach(function (id) {
      const el = document.getElementById(id);
      if (el) el.disabled = !simOn || (tcp && !tcp.checked);
    });
    [
      'settingsNetUdpMaxDatagrams', 'settingsNetUdpMaxBytes',
    ].forEach(function (id) {
      const el = document.getElementById(id);
      if (el) el.disabled = !simOn || (udp && !udp.checked);
    });
  }

  function saveNetworkingFromForm() {
    const value = function (id) {
      const el = document.getElementById(id);
      return el ? el.value : '';
    };
    const checked = function (id) {
      const el = document.getElementById(id);
      return !!(el && el.checked);
    };
    networkPrefs = T.saveNetworkPrefs(null, {
      simulatorEnabled: checked('settingsNetSimulatorEnabled'),
      tcpEnabled: checked('settingsNetTcpEnabled'),
      udpEnabled: checked('settingsNetUdpEnabled'),
      maxEndpoints: Number(value('settingsNetMaxEndpoints')),
      udpMaxDatagrams: Number(value('settingsNetUdpMaxDatagrams')),
      udpMaxBytes: Number(value('settingsNetUdpMaxBytes')),
      tcpMaxPeerBytes: Number(value('settingsNetTcpMaxPeerBytes')),
      tcpMaxTotalBytes: Number(value('settingsNetTcpMaxTotalBytes')),
      tcpMaxBacklog: Number(value('settingsNetTcpMaxBacklog')),
      ephemeralPortFirst: Number(value('settingsNetEphemeralPortFirst')),
      ephemeralPortLast: Number(value('settingsNetEphemeralPortLast')),
    });
    refreshNetworkingPanel();
  }

  function applyNetworkingToWasm(Module) {
    networkPrefs = T.loadNetworkPrefs();
    if (!Module || typeof Module.ccall !== 'function') return false;
    try {
      const rc = Module.ccall(
        'flat_wasm_virtual_net_configure', 'number',
        ['number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number'],
        [networkPrefs.simulatorEnabled ? 1 : 0, networkPrefs.tcpEnabled ? 1 : 0,
          networkPrefs.udpEnabled ? 1 : 0, networkPrefs.maxEndpoints,
          networkPrefs.udpMaxDatagrams, networkPrefs.udpMaxBytes,
          networkPrefs.tcpMaxPeerBytes, networkPrefs.tcpMaxTotalBytes,
          networkPrefs.tcpMaxBacklog, networkPrefs.ephemeralPortFirst,
          networkPrefs.ephemeralPortLast]
      );
      if (rc !== 0) return false;

      /* Keep the native runtime's TCP route decision in sync with the same
       * persisted preferences used by the Settings preview. */
      if (typeof Module._flat_wasm_tunnel_tcp_routing_configure === 'function' &&
          typeof Module._flat_wasm_tunnel_tcp_routing_clear === 'function' &&
          typeof Module._flat_wasm_tunnel_tcp_routing_add === 'function') {
        const remote = T.loadRemoteTunnelPrefs();
        const fallback = remote.fallback === 'local' ? 1 : (remote.fallback === 'remote' ? 2 : 0);
        const routeRc = Module.ccall('flat_wasm_tunnel_tcp_routing_configure', 'number',
          ['number', 'number', 'number', 'number', 'number', 'number'],
          [remote.enabled ? 1 : 0, remote.tcpEnabled ? 1 : 0,
            networkPrefs.simulatorEnabled ? 1 : 0, networkPrefs.tcpEnabled ? 1 : 0,
            remote.defaultTransport === 'remote' ? 1 : 0, fallback]);
        if (routeRc !== 0) return false;
        Module.ccall('flat_wasm_tunnel_tcp_routing_clear', 'number', [], []);
        if (remote.tcpRoutingEnabled) {
          T.normalizeRemoteTcpRoutes(remote.tcpRoutes).forEach(function (route) {
            const addRc = Module.ccall('flat_wasm_tunnel_tcp_routing_add', 'number',
              ['string', 'number', 'number', 'number'],
              [route.host, route.portStart, route.portEnd, route.transport === 'remote' ? 1 : 0]);
            if (addRc !== 0) throw new Error('Invalid TCP route rule: ' + route.host);
          });
        }
      }
      /* UDP uses its own route rules and enable switch; do not infer it from TCP. */
      if (typeof Module._flat_wasm_tunnel_udp_routing_configure === 'function' &&
          typeof Module._flat_wasm_tunnel_udp_routing_clear === 'function' &&
          typeof Module._flat_wasm_tunnel_udp_routing_add === 'function') {
        const remote = T.loadRemoteTunnelPrefs();
        const fallback = remote.fallback === 'local' ? 1 : (remote.fallback === 'remote' ? 2 : 0);
        const routeRc = Module.ccall('flat_wasm_tunnel_udp_routing_configure', 'number',
          ['number', 'number', 'number', 'number', 'number', 'number'],
          [remote.enabled ? 1 : 0, remote.udpEnabled ? 1 : 0,
            networkPrefs.simulatorEnabled ? 1 : 0, networkPrefs.udpEnabled ? 1 : 0,
            remote.defaultTransport === 'remote' ? 1 : 0, fallback]);
        if (routeRc !== 0) return false;
        Module.ccall('flat_wasm_tunnel_udp_routing_clear', 'number', [], []);
        if (remote.udpRoutingEnabled) {
          T.normalizeRemoteUdpRoutes(remote.udpRoutes).forEach(function (route) {
            const addRc = Module.ccall('flat_wasm_tunnel_udp_routing_add', 'number',
              ['string', 'number', 'number', 'number'],
              [route.host, route.portStart, route.portEnd, route.transport === 'remote' ? 1 : 0]);
            if (addRc !== 0) throw new Error('Invalid UDP route rule: ' + route.host);
          });
        }
      }
      return true;
    } catch (_e) {
      return false;
    }
  }

  function findEnvEntryIndex(key) {
    const k = (key || '').trim();
    for (let i = 0; i < envPrefs.entries.length; i++) {
      if (envPrefs.entries[i].key === k) {
        return i;
      }
    }
    return -1;
  }

  function renderEnvList() {
    const list = document.getElementById('settingsEnvList');
    const empty = document.getElementById('settingsEnvEmpty');
    const count = document.getElementById('settingsEnvCount');
    if (!list) {
      return;
    }
    list.innerHTML = '';
    const entries = envPrefs.entries || [];
    if (empty) {
      empty.hidden = entries.length > 0;
    }
    if (count) {
      count.textContent = entries.length + (entries.length === 1 ? ' entry' : ' entries');
    }
    if (entries.length === 0) {
      list.hidden = true;
      return;
    }
    list.hidden = false;

    const header = document.createElement('div');
    header.className = 'fleditor-env-table-row fleditor-env-table-row--header';
    header.setAttribute('role', 'row');
    [
      ['Key', 'key'],
      ['Value', 'value'],
      ['Type', 'type'],
      ['Actions', 'actions'],
    ].forEach(function (item) {
      const cell = document.createElement('div');
      cell.className = 'fleditor-env-cell fleditor-env-cell--' + item[1];
      cell.setAttribute('role', 'columnheader');
      cell.textContent = item[0];
      header.appendChild(cell);
    });
    list.appendChild(header);

    entries.forEach(function (e) {
      const row = document.createElement('div');
      row.className = 'fleditor-env-table-row';
      row.setAttribute('role', 'row');

      const key = document.createElement('div');
      key.className = 'fleditor-env-cell fleditor-env-cell--key';
      key.setAttribute('role', 'cell');
      const keyCode = document.createElement('code');
      keyCode.textContent = e.key;
      key.appendChild(keyCode);

      const value = document.createElement('div');
      value.className = 'fleditor-env-cell fleditor-env-cell--value';
      value.setAttribute('role', 'cell');
      const valueCode = document.createElement('code');
      valueCode.textContent = e.sensitive ? '••••••••' : (e.value === '' ? '(empty)' : e.value);
      valueCode.title = e.sensitive ? 'Sensitive value hidden' : e.value;
      value.appendChild(valueCode);

      const type = document.createElement('div');
      type.className = 'fleditor-env-cell fleditor-env-cell--type';
      type.setAttribute('role', 'cell');
      const typeTag = document.createElement('span');
      typeTag.className = e.sensitive ? 'fleditor-env-type fleditor-env-type--secret' : 'fleditor-env-type';
      typeTag.textContent = e.sensitive ? 'Secret' : 'Plain';
      type.appendChild(typeTag);

      const actions = document.createElement('div');
      actions.className = 'fleditor-env-cell fleditor-env-cell--actions';
      actions.setAttribute('role', 'cell');

      const editBtn = document.createElement('button');
      editBtn.type = 'button';
      editBtn.className = 'fleditor-env-icon-btn';
      editBtn.title = 'Edit ' + e.key;
      editBtn.setAttribute('aria-label', 'Edit ' + e.key);
      editBtn.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 20h9"/><path d="M16.5 3.5a2.12 2.12 0 0 1 3 3L8 18l-4 1 1-4Z"/></svg>';
      editBtn.addEventListener('click', function () {
        const keyEl = document.getElementById('settingsEnvKey');
        const valEl = document.getElementById('settingsEnvValue');
        const sensEl = document.getElementById('settingsEnvSensitive');
        const addBtn = document.getElementById('settingsEnvAddBtn');
        const cancelBtn = document.getElementById('settingsEnvCancelBtn');
        const removeBtn = document.getElementById('settingsEnvRemoveBtn');
        editingEnvKey = e.key;
        if (keyEl) keyEl.value = e.key;
        if (valEl) valEl.value = e.sensitive ? '' : e.value;
        if (sensEl) sensEl.checked = !!e.sensitive;
        if (addBtn) {
          addBtn.querySelector('span:last-child').textContent = 'Save changes';
          addBtn.querySelector('.fleditor-env-button-icon').textContent = '✓';
        }
        if (cancelBtn) cancelBtn.hidden = false;
        if (removeBtn) removeBtn.hidden = false;
        if (keyEl) keyEl.focus();
      });

      const copyBtn = document.createElement('button');
      copyBtn.type = 'button';
      copyBtn.className = 'fleditor-env-icon-btn';
      copyBtn.title = 'Copy value';
      copyBtn.setAttribute('aria-label', 'Copy value for ' + e.key);
      copyBtn.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true"><rect x="8" y="8" width="12" height="12" rx="2"/><path d="M16 8V5a2 2 0 0 0-2-2H5a2 2 0 0 0-2 2v9a2 2 0 0 0 2 2h3"/></svg>';
      copyBtn.addEventListener('click', async function () {
        try {
          if (navigator.clipboard && navigator.clipboard.writeText) {
            await navigator.clipboard.writeText(e.value);
          } else {
            const temp = document.createElement('textarea');
            temp.value = e.value;
            temp.style.position = 'fixed';
            temp.style.opacity = '0';
            document.body.appendChild(temp);
            temp.select();
            document.execCommand('copy');
            temp.remove();
          }
          copyBtn.classList.add('is-copied');
          copyBtn.title = 'Copied';
          window.setTimeout(function () {
            copyBtn.classList.remove('is-copied');
            copyBtn.title = 'Copy value';
          }, 1000);
        } catch (_err) {
          /* Clipboard may be unavailable in an insecure context. */
        }
      });

      actions.appendChild(editBtn);
      actions.appendChild(copyBtn);
      row.appendChild(key);
      row.appendChild(value);
      row.appendChild(type);
      row.appendChild(actions);
      list.appendChild(row);
    });
  }

  function refreshEnvPanel() {
    envPrefs = T.loadEnvPrefs();
    const noMod = document.getElementById('settingsEnvNoModule');
    const controls = document.getElementById('settingsEnvControls');
    const argsEl = document.getElementById('settingsEnvProgramArgs');
    const hasEnv = wasmHasEnvModule();
    if (noMod) {
      noMod.hidden = hasEnv;
    }
    if (controls) {
      controls.hidden = !hasEnv;
    }
    if (argsEl) {
      argsEl.value = envPrefs.programArgs || '';
    }
    renderEnvList();
  }

  function persistEnvPrefs(next) {
    envPrefs = T.saveEnvPrefs(null, next || envPrefs);
    return envPrefs;
  }

  function parseModsList(modsStr) {
    if (!modsStr || typeof modsStr !== 'string') {
      return [];
    }
    return modsStr
      .split(/\s+/)
      .map(function (s) {
        return s.trim();
      })
      .filter(Boolean);
  }

  function refreshAboutPanel() {
    const uiEl = document.getElementById('settingsAboutUiVersion');
    const wasmEl = document.getElementById('settingsAboutWasmVersion');
    const httpEl = document.getElementById('settingsAboutHttpMod');
    const modsEl = document.getElementById('settingsAboutBuiltMods');
    const httpHint = document.getElementById('settingsAboutHttpHint');
    if (uiEl) {
      uiEl.textContent = V.FLEDITOR_UI_VERSION || '—';
    }
    if (wasmEl) {
      let wasmVer = null;
      if (getWasmToolchainVersion) {
        try {
          wasmVer = getWasmToolchainVersion();
        } catch (_e) {
          wasmVer = null;
        }
      }
      if (wasmVer) {
        wasmEl.textContent = wasmVer;
      } else if (typeof global.FlatLModule === 'function') {
        wasmEl.textContent = 'loaded (version unknown — rebuild WASM)';
      } else {
        wasmEl.textContent = 'not loaded';
      }
    }

    let modsStr = null;
    if (getWasmMods) {
      try {
        modsStr = getWasmMods();
      } catch (_e) {
        modsStr = null;
      }
    }
    const mods = parseModsList(modsStr);
    const hasHttp = mods.indexOf('http') >= 0;
    if (modsEl) {
      if (mods.length > 0) {
        modsEl.textContent = mods.join(', ');
      } else if (wasmEl && wasmEl.textContent === 'not loaded') {
        modsEl.textContent = '—';
      } else {
        modsEl.textContent = 'unknown (rebuild WASM for flat_wasm_mods)';
      }
    }
    if (httpEl) {
      if (mods.length > 0) {
        httpEl.textContent = hasHttp
          ? 'yes (use native http)'
          : 'no (built with http=0)';
      } else if (wasmEl && wasmEl.textContent === 'not loaded') {
        httpEl.textContent = '—';
      } else {
        httpEl.textContent = 'unknown (rebuild WASM)';
      }
    }
    if (httpHint) {
      httpHint.hidden = !(mods.length > 0 && !hasHttp);
    }
  }

  function syncEditorTerminalFormInputs() {
    editorPrefs = T.loadEditorPrefs();
    terminalPrefs = T.loadTerminalPrefs();
    httpPrefs = T.loadHttpPrefs();
    networkPrefs = T.loadNetworkPrefs();
    uiwebPrefs = T.loadUiWebPrefs();
    const uiwebPresentation = document.getElementById('settingsUiwebPresentation');
    const uiwebLayout = document.getElementById('settingsUiwebDesktopLayout');
    if (uiwebPresentation) uiwebPresentation.value = uiwebPrefs.presentationMode;
    if (uiwebLayout) uiwebLayout.value = uiwebPrefs.desktopLayout;
    syncUiwebSettingsFields();
    const editorFont = document.getElementById('settingsEditorFontSize');
    const editorLines = document.getElementById('settingsEditorLineNumbers');
    const editorTab = document.getElementById('settingsEditorTabSize');
    const editorWrap = document.getElementById('settingsEditorWordWrap');
    const termFont = document.getElementById('settingsTerminalFontSize');
    const termClear = document.getElementById('settingsTerminalClearOnRun');
    const termProgramInput = document.getElementById('settingsTerminalProgramInput');
    const termMaxJumps = document.getElementById('settingsTerminalMaxJumps');
    const termMaxSteps = document.getElementById('settingsTerminalMaxSteps');
    const termNoJumpLimit = document.getElementById('settingsTerminalNoJumpLimit');
    const httpCross = document.getElementById('settingsHttpAllowCrossOrigin');
    const monitoringEnabled = document.getElementById('settingsMonitoringEnabled');
    const monitoringAutoOpen = document.getElementById('settingsMonitoringAutoOpenOnRun');
    monitoringPrefs = T.loadMonitoringPrefs();
    if (monitoringEnabled) monitoringEnabled.checked = monitoringPrefs.enabled !== false;
    if (monitoringAutoOpen) monitoringAutoOpen.checked = monitoringPrefs.autoOpenOnRun === true;
    if (editorFont) {
      editorFont.value = String(editorPrefs.fontSize);
    }
    if (editorLines) {
      editorLines.checked = editorPrefs.lineNumbers;
    }
    if (editorTab) {
      editorTab.value = String(editorPrefs.tabSize);
    }
    if (editorWrap) {
      editorWrap.checked = editorPrefs.wordWrap;
    }
    if (termFont) {
      termFont.value = String(terminalPrefs.fontSize);
    }
    if (termClear) {
      termClear.checked = terminalPrefs.clearOnRun;
    }
    if (termProgramInput) {
      termProgramInput.value =
        terminalPrefs.programInput === 'modal' ? 'modal' : 'terminal';
    }
    if (termMaxJumps) {
      termMaxJumps.value = String(terminalPrefs.maxJumps);
      termMaxJumps.disabled = !!terminalPrefs.noJumpLimit;
    }
    if (termMaxSteps) {
      termMaxSteps.value = String(terminalPrefs.maxSteps);
    }
    if (termNoJumpLimit) {
      termNoJumpLimit.checked = terminalPrefs.noJumpLimit;
    }
    if (httpCross) {
      httpCross.checked = httpPrefs.allowCrossOrigin !== false;
    }
    applyHttpPrefs();
    refreshNetworkingPanel();
  }

  function syncTerminalRunLimitFieldsDisabled() {
    const termMaxJumps = document.getElementById('settingsTerminalMaxJumps');
    const termNoJumpLimit = document.getElementById('settingsTerminalNoJumpLimit');
    if (termMaxJumps && termNoJumpLimit) {
      termMaxJumps.disabled = termNoJumpLimit.checked;
    }
  }

  /* DBMAR Settings use explicit inputs first and project Env entries as per-field fallback. */
  function dbmarEnvValue(key) {
    let prefs;
    try { prefs = T.loadEnvPrefs(); } catch (_e) { prefs = envPrefs; }
    const entries = prefs && Array.isArray(prefs.entries) ? prefs.entries : [];
    for (let i = 0; i < entries.length; i++) {
      const entry = entries[i];
      if (entry && entry.key === key) return String(entry.value || '').trim();
    }
    return '';
  }

  function dbmarSettingValue(inputId, envKey, fallback) {
    const input = document.getElementById(inputId);
    const manual = String(input && input.value || '').trim();
    return manual || dbmarEnvValue(envKey) || fallback || '';
  }

  function dbmarAdminBaseUrl() {
    return dbmarSettingValue('settingsDbmarUrl', 'DBMAR_BRIDGE_URL', 'http://127.0.0.1:8765').replace(/\/+$/, '');
  }

  function dbmarEffectiveAdminToken() {
    return dbmarSettingValue('settingsDbmarToken', 'DBMAR_ADMIN_TOKEN', '');
  }

  async function dbmarAdminRequest(path, method, extraHeaders, body) {
    dbmarAdminToken = dbmarEffectiveAdminToken();
    if (!dbmarAdminToken) throw new Error('Enter an admin token or define DBMAR_ADMIN_TOKEN in Env.');
    const headers = Object.assign({ Authorization: 'Bearer ' + dbmarAdminToken }, extraHeaders || {});
    const response = await fetch(dbmarAdminBaseUrl() + path, {
      method: method || 'GET',
      headers: headers,
      body: body === undefined ? undefined : JSON.stringify(body),
      cache: 'no-store',
    });
    let data;
    try { data = await response.json(); } catch (_e) { data = null; }
    if (!response.ok || !data || data.ok !== true) {
      const message = data && data.error ? data.error : ('HTTP ' + response.status);
      throw new Error(message);
    }
    return data;
  }

  function renderDbmarConnections(connections) {
    const root = document.getElementById('settingsDbmarConnectionList');
    if (!root) return;
    root.replaceChildren();
    if (!Array.isArray(connections) || !connections.length) {
      const empty = document.createElement('p');
      empty.className = 'fleditor-settings-hint';
      empty.textContent = 'No active DBMAR connections.';
      root.appendChild(empty);
      return;
    }
    const table = document.createElement('table');
    table.className = 'fleditor-settings-dbmar-table';
    const head = document.createElement('thead');
    const hr = document.createElement('tr');
    ['DBID', 'Type', 'Statements', 'Idle', 'Actions'].forEach(function (label) {
      const th = document.createElement('th'); th.scope = 'col'; th.textContent = label; hr.appendChild(th);
    });
    head.appendChild(hr); table.appendChild(head);
    const body = document.createElement('tbody');
    connections.forEach(function (connection) {
      const tr = document.createElement('tr');
      [String(connection.dbid), connection.type === 'admin' ? 'Dedicated admin' : 'Shared', String(connection.activeStatements), formatDbmarIdle(connection.idleForMs)].forEach(function (value) {
        const td = document.createElement('td'); td.textContent = value; tr.appendChild(td);
      });
      const actions = document.createElement('td');
      const detail = document.createElement('button');
      detail.type = 'button'; detail.className = 'fleditor-io-btn'; detail.textContent = 'Details';
      detail.addEventListener('click', function () { showDbmarConnectionDetail(connection.dbid); });
      const close = document.createElement('button');
      close.type = 'button'; close.className = 'fleditor-io-btn fleditor-io-btn--danger'; close.textContent = 'Close';
      close.addEventListener('click', function () { closeDbmarConnection(connection.dbid, connection.type); });
      const consoleButton = document.createElement('button');
      consoleButton.type = 'button'; consoleButton.className = 'fleditor-io-btn'; consoleButton.textContent = 'SQL Console';
      consoleButton.addEventListener('click', function () { selectDbmarConsoleConnection(connection.dbid, connection.type); });
      actions.appendChild(detail); actions.appendChild(consoleButton); actions.appendChild(close); tr.appendChild(actions);
      body.appendChild(tr);
    });
    table.appendChild(body); root.appendChild(table);
  }

  function selectDbmarConsoleConnection(dbid, type) {
    dbmarSelectedDbid = String(dbid);
    dbmarSelectedType = type === 'admin' ? 'admin' : 'shared';
    const label = document.getElementById('settingsDbmarSelectedDbid');
    const execute = document.getElementById('settingsDbmarExecute');
    const status = document.getElementById('settingsDbmarSqlStatus');
    if (label) label.textContent = 'Selected DBID: ' + dbmarSelectedDbid;
    if (execute) execute.disabled = false;
    if (status) status.textContent = 'SQL will execute on this live ' + (dbmarSelectedType === 'admin' ? 'dedicated admin connection.' : 'shared connection; its owning program sees session and transaction changes.');
  }

  function renderDbmarSqlResults(results) {
    const root = document.getElementById('settingsDbmarSqlResults');
    if (!root) return;
    root.replaceChildren();
    (Array.isArray(results) ? results : []).forEach(function (result, index) {
      const section = document.createElement('section');
      const heading = document.createElement('h4');
      heading.textContent = 'Result ' + (index + 1) + ' · ' + (result.rowCount || 0) + ' rows' + (result.truncated ? ' (display limit reached)' : '');
      section.appendChild(heading);
      if (result.affectedRows !== undefined) {
        const meta = document.createElement('p');
        meta.textContent = 'Affected rows: ' + result.affectedRows + ' · Last insert ID: ' + (result.lastInsertId || '0');
        section.appendChild(meta);
      }
      if (Array.isArray(result.columns) && result.columns.length) {
        const table = document.createElement('table'); table.className = 'fleditor-settings-dbmar-table';
        const thead = document.createElement('thead'); const trh = document.createElement('tr');
        result.columns.forEach(function (name) { const th = document.createElement('th'); th.scope = 'col'; th.textContent = String(name); trh.appendChild(th); });
        thead.appendChild(trh); table.appendChild(thead);
        const tbody = document.createElement('tbody');
        (result.rows || []).forEach(function (row) { const tr = document.createElement('tr'); row.forEach(function (value) { const td = document.createElement('td'); td.textContent = value === null ? 'NULL' : String(value); tr.appendChild(td); }); tbody.appendChild(tr); });
        table.appendChild(tbody); section.appendChild(table);
      }
      root.appendChild(section);
    });
  }

  async function executeDbmarSql() {
    const sql = document.getElementById('settingsDbmarSql');
    const maxRowsInput = document.getElementById('settingsDbmarMaxRows');
    const button = document.getElementById('settingsDbmarExecute');
    const status = document.getElementById('settingsDbmarSqlStatus');
    if (dbmarSqlBusy || !dbmarSelectedDbid || !sql || !String(sql.value).trim()) return;
    const sqlText = String(sql.value);
    if (!sqlText.trim()) {
      if (status) status.textContent = 'Enter an SQL statement first.';
      return;
    }
    const maxRows = Math.max(1, Math.min(256, Number(maxRowsInput && maxRowsInput.value) || 100));
    const requestBody = { sql: sqlText, maxRows: maxRows };
    dbmarSqlBusy = true; if (button) button.disabled = true;
    if (status) status.textContent = 'Executing on DBID ' + dbmarSelectedDbid + '…';
    try {
      const data = await dbmarAdminRequest('/admin/connections/' + encodeURIComponent(dbmarSelectedDbid) + '/query', 'POST', { 'Content-Type': 'application/json' }, requestBody);
      renderDbmarSqlResults(data.results || []);
      if (status) status.textContent = 'SQL completed on DBID ' + dbmarSelectedDbid + (dbmarSelectedType === 'admin' ? '. This dedicated admin connection has independent session and transaction state.' : '. The owning program shares this connection and sees the resulting session/transaction state.');
      await refreshDbmarAdmin();
    } catch (error) {
      if (status) status.textContent = 'SQL execution failed: ' + error.message;
    } finally {
      dbmarSqlBusy = false; if (button) button.disabled = !dbmarSelectedDbid;
    }
  }

  async function showDbmarConnectionDetail(dbid) {
    const root = document.getElementById('settingsDbmarDetail');
    if (!root) return;
    root.textContent = 'Loading connection details…';
    try {
      const data = await dbmarAdminRequest('/admin/connections/' + encodeURIComponent(String(dbid)));
      const c = data.connection || {};
      root.textContent = 'DBID ' + c.dbid + ' · Type: ' + (c.type === 'admin' ? 'Dedicated admin' : 'Shared') + ' · State: ' + c.state + ' · Owner session active: ' + (c.ownerSessionActive ? 'yes' : 'no') + ' · Active statements: ' + c.activeStatements + ' · Idle: ' + formatDbmarIdle(c.idleForMs);
    } catch (error) {
      root.textContent = 'Unable to load connection details: ' + error.message;
    }
  }

  async function closeDbmarConnection(dbid, type) {
    const isAdmin = type === 'admin';
    const warning = isAdmin ? 'Close dedicated admin connection ' + dbid + '? This will not affect a FlatL program.' : 'Close shared DBMAR connection ' + dbid + '? This affects its owning FlatL program and invalidates active statements.';
    if (!global.confirm(warning)) return;
    const status = document.getElementById('settingsDbmarStatus');
    try {
      await dbmarAdminRequest('/admin/connections/' + encodeURIComponent(String(dbid)) + '/close', 'POST');
      if (dbmarSelectedDbid === String(dbid)) {
        dbmarSelectedDbid = ''; dbmarSelectedType = 'shared';
        const selected = document.getElementById('settingsDbmarSelectedDbid'); if (selected) selected.textContent = 'No DBID selected.';
        const execute = document.getElementById('settingsDbmarExecute'); if (execute) execute.disabled = true;
      }
      if (status) status.textContent = 'Connection ' + dbid + ' closed.';
      await refreshDbmarAdmin();
    } catch (error) {
      if (status) status.textContent = 'Unable to close connection: ' + error.message;
    }
  }

  async function closeAllDbmarConnections() {
    if (!global.confirm('Close ALL shared and dedicated admin DBMAR connections? Active client sessions will lose their DB connections, and dedicated admin sessions will be closed.')) return;
    const status = document.getElementById('settingsDbmarStatus');
    try {
      await dbmarAdminRequest('/admin/connections/close-all', 'POST', { 'X-DBMAR-Confirm': 'CLOSE-ALL' });
      if (status) status.textContent = 'All DBMAR connections closed.';
      dbmarSelectedDbid = ''; dbmarSelectedType = 'shared';
      const selected = document.getElementById('settingsDbmarSelectedDbid'); if (selected) selected.textContent = 'No DBID selected.';
      const execute = document.getElementById('settingsDbmarExecute'); if (execute) execute.disabled = true;
      const detail = document.getElementById('settingsDbmarDetail'); if (detail) detail.textContent = '';
      await refreshDbmarAdmin();
    } catch (error) {
      if (status) status.textContent = 'Unable to close all connections: ' + error.message;
    }
  }

  async function createDbmarAdminConnection() {
    const input = document.getElementById('settingsDbmarAdminDsn');
    const button = document.getElementById('settingsDbmarCreateAdmin');
    const status = document.getElementById('settingsDbmarStatus');
    const dsn = dbmarSettingValue('settingsDbmarAdminDsn', 'DBMAR_DSN', '');
    if (!dsn) { if (status) status.textContent = 'Enter a MariaDB/MySQL DSN or define DBMAR_DSN in Env.'; return; }
    if (button) button.disabled = true;
    if (status) status.textContent = 'Opening dedicated admin connection…';
    try {
      const data = await dbmarAdminRequest('/admin/connections/admin', 'POST', { 'Content-Type': 'application/json' }, { dsn: dsn });
      if (input) input.value = '';
      if (status) status.textContent = 'Dedicated admin connection opened as DBID ' + data.dbid + '.';
      await refreshDbmarAdmin();
      selectDbmarConsoleConnection(data.dbid, 'admin');
    } catch (error) {
      if (status) status.textContent = 'Unable to open dedicated admin connection: ' + error.message;
    } finally {
      if (button) button.disabled = false;
    }
  }

  function formatDbmarIdle(value) {
    const ms = Number(value);
    if (!Number.isFinite(ms) || ms < 0) return '—';
    if (ms < 1000) return Math.round(ms) + ' ms';
    if (ms < 60000) return (ms / 1000).toFixed(1) + ' s';
    return (ms / 60000).toFixed(1) + ' min';
  }

  async function refreshDbmarAdmin() {
    const status = document.getElementById('settingsDbmarStatus');
    const connect = document.getElementById('settingsDbmarConnect');
    if (dbmarAdminBusy) return;
    dbmarAdminToken = dbmarEffectiveAdminToken();
    if (!dbmarAdminToken) {
      if (status) status.textContent = 'Enter the admin token or define DBMAR_ADMIN_TOKEN in Env, then choose Connect / Refresh.';
      return;
    }
    dbmarAdminBusy = true;
    if (connect) connect.disabled = true;
    if (status) status.textContent = 'Connecting to DBMAR Bridge…';
    try {
      const results = await Promise.all([
        dbmarAdminRequest('/admin/status'),
        dbmarAdminRequest('/admin/connections'),
        dbmarAdminRequest('/admin/stats'),
      ]);
      const bridge = results[0];
      const list = results[1];
      const stats = results[2];
      const sessions = document.getElementById('settingsDbmarSessions');
      const connections = document.getElementById('settingsDbmarConnections');
      const statements = document.getElementById('settingsDbmarStatements');
      if (sessions) sessions.textContent = String(bridge.activeSessions);
      if (connections) connections.textContent = String(bridge.activeConnections);
      if (statements) statements.textContent = String(bridge.activeStatements);
      renderDbmarConnections(list.connections || []);
      if (status) status.textContent = 'Connected — bridge ready. Stats: ' + stats.sessions + ' sessions, ' + stats.connections + ' connections, ' + stats.statements + ' statements.';
    } catch (error) {
      if (status) status.textContent = 'DBMAR admin connection failed: ' + error.message + '. Check the URL, token, bridge CORS policy, and browser local-network permission.';
      renderDbmarConnections([]);
    } finally {
      dbmarAdminBusy = false;
      if (connect) connect.disabled = false;
    }
  }

  function initDbmarAdminPanel() {
    const url = document.getElementById('settingsDbmarUrl');
    const token = document.getElementById('settingsDbmarToken');
    const connect = document.getElementById('settingsDbmarConnect');
    const clear = document.getElementById('settingsDbmarClearToken');
    const closeAll = document.getElementById('settingsDbmarCloseAll');
    const executeSql = document.getElementById('settingsDbmarExecute');
    const createAdmin = document.getElementById('settingsDbmarCreateAdmin');
    if (createAdmin) createAdmin.addEventListener('click', createDbmarAdminConnection);
    if (executeSql) executeSql.addEventListener('click', executeDbmarSql);
    if (url) {
      try { url.value = global.localStorage.getItem('flatl-fleditor-dbmar-bridge-url') || ''; } catch (_e) { /* storage disabled */ }
      url.addEventListener('change', function () {
        try {
          const manualUrl = String(url.value || '').trim();
          if (manualUrl) global.localStorage.setItem('flatl-fleditor-dbmar-bridge-url', manualUrl.replace(/\/+$/, ''));
          else global.localStorage.removeItem('flatl-fleditor-dbmar-bridge-url');
        } catch (_e) { /* storage disabled */ }
      });
    }
    if (connect) connect.addEventListener('click', function () {
      dbmarAdminToken = dbmarEffectiveAdminToken();
      refreshDbmarAdmin();
    });
    if (closeAll) closeAll.addEventListener('click', closeAllDbmarConnections);
    if (clear) clear.addEventListener('click', function () {
      dbmarAdminToken = '';
      if (token) token.value = '';
      const status = document.getElementById('settingsDbmarStatus');
      if (status) status.textContent = 'Manual admin token cleared. DBMAR_ADMIN_TOKEN from Env remains available as fallback.';
      renderDbmarConnections([]);
      const detail = document.getElementById('settingsDbmarDetail'); if (detail) detail.textContent = '';
      ['settingsDbmarSessions', 'settingsDbmarConnections', 'settingsDbmarStatements'].forEach(function (id) {
        const el = document.getElementById(id); if (el) el.textContent = '—';
      });
    });
    if (token) token.addEventListener('keydown', function (event) {
      if (event.key === 'Enter' && connect) connect.click();
    });
  }

  function initSettingsModal() {
    dialog = document.getElementById('settingsModal');
    themeSelect = document.getElementById('settingsThemeSelect');
    tokenCustomizeRoot = document.getElementById('settingsTokenCustomize');
    const settingsBtn = document.getElementById('settingsBtn');
    const doneBtn = document.getElementById('settingsDoneBtn');
    const resetThemeBtn = document.getElementById('settingsResetThemeBtn');
    const saveThemeBtn = document.getElementById('settingsSaveThemeBtn');
    const deleteThemeBtn = document.getElementById('settingsDeleteThemeBtn');

    if (!dialog || !settingsBtn) {
      return;
    }

    settingsBtn.addEventListener('click', function () {
      refreshThemeSelect();
      buildTokenCustomizeUI();
      syncEditorTerminalFormInputs();
      showSection('display');
      dialog.showModal();
    });

    const resetAllBtn = document.getElementById('settingsResetAllBtn');
    if (resetAllBtn) {
      resetAllBtn.addEventListener('click', async function () {
        if (
          !window.confirm(
            'Reset all settings? Theme, editor, terminal, HTTP, Networking, UIWeb, Env, Path, and DBSL preferences will return to defaults. Saved :mem:name: snapshots will also be deleted. Project files and panel layout are not affected.'
          )
        ) {
          return;
        }
        disconnectRemoteTunnel();
        const defaults = T.resetAllSettings(null);
        const dbslStorage = getStorageAdapter ? getStorageAdapter() : null;
        if (!dbslStorage || typeof dbslStorage.deleteAllNamedMemoryDatabases !== 'function') {
          if (showAlertFn) await showAlertFn('Unable to reset DBSL settings because IndexedDB storage is unavailable.', 'DBSL');
          return;
        }
        try { await dbslStorage.deleteAllNamedMemoryDatabases(); }
        catch (dbslResetError) {
          if (showAlertFn) await showAlertFn('Unable to delete persistent named databases: ' + dbslResetError.message, 'DBSL');
          return;
        }
        saveDbslPrefs({ persistentMemory: false });
        themeState = defaults.theme;
        editorPrefs = defaults.editorPrefs;
        terminalPrefs = defaults.terminalPrefs;
        httpPrefs = defaults.httpPrefs || Object.assign({}, T.DEFAULT_HTTP_PREFS);
        networkPrefs = defaults.networkPrefs || Object.assign({}, T.DEFAULT_NETWORK_PREFS);
        remoteTunnelPrefs = defaults.remoteTunnelPrefs || Object.assign({}, T.DEFAULT_REMOTE_TUNNEL_PREFS);
        setRemoteTunnelToken('');
        envPrefs =
          defaults.envPrefs ||
          Object.assign({}, T.DEFAULT_ENV_PREFS, { entries: [] });
        pathPrefs = defaults.pathPrefs || Object.assign({}, T.DEFAULT_PATH_PREFS);
        monitoringPrefs = defaults.monitoringPrefs || Object.assign({}, T.DEFAULT_MONITORING_PREFS);
        const monitoringEnabledInput = document.getElementById('settingsMonitoringEnabled');
        const monitoringAutoOpenInput = document.getElementById('settingsMonitoringAutoOpenOnRun');
        if (monitoringEnabledInput) monitoringEnabledInput.checked = monitoringPrefs.enabled !== false;
        if (monitoringAutoOpenInput) monitoringAutoOpenInput.checked = monitoringPrefs.autoOpenOnRun === true;
        uiwebPrefs = defaults.uiwebPrefs || Object.assign({}, T.DEFAULT_UIWEB_PREFS);
        const uiwebHost = global.fleditorUiWebHost;
        if (uiwebHost && typeof uiwebHost.configure === 'function') uiwebHost.configure(uiwebPrefs);
        if (typeof options.onMonitoringChange === 'function') options.onMonitoringChange(monitoringPrefs.enabled);
        persistThemeAndApply();
        refreshThemeSelect();
        buildTokenCustomizeUI();
        syncEditorTerminalFormInputs();
        applyEditorPrefs();
        applyTerminalPrefs();
        applyHttpPrefs();
        refreshHttpPanel();
        refreshNetworkingPanel();
        refreshRemoteTunnelPanel();
        refreshEnvPanel();
        refreshPathPanel();
        await refreshDbslPanel();
        if (showAlertFn) {
          await showAlertFn('Settings restored to defaults.', 'About');
        }
      });
    }

    if (doneBtn) {
      doneBtn.addEventListener('click', function () {
        dialog.close();
      });
    }

    document.querySelectorAll('.fleditor-settings-nav-btn').forEach(function (btn) {
      btn.addEventListener('click', function () {
        showSection(btn.dataset.settingsSection || 'display');
      });
    });

    const uiwebPresentation = document.getElementById('settingsUiwebPresentation');
    const uiwebLayout = document.getElementById('settingsUiwebDesktopLayout');
    if (uiwebPresentation) uiwebPresentation.addEventListener('change', saveUiwebFromForm);
    if (uiwebLayout) uiwebLayout.addEventListener('change', saveUiwebFromForm);

    const monitoringEnabled = document.getElementById('settingsMonitoringEnabled');
    if (monitoringEnabled) monitoringEnabled.addEventListener('change', function () {
      monitoringPrefs = T.saveMonitoringPrefs(null, { enabled: monitoringEnabled.checked });
      if (typeof options.onMonitoringChange === 'function') options.onMonitoringChange(monitoringPrefs.enabled);
    });
    const monitoringAutoOpen = document.getElementById('settingsMonitoringAutoOpenOnRun');
    if (monitoringAutoOpen) monitoringAutoOpen.addEventListener('change', function () {
      monitoringPrefs = T.saveMonitoringPrefs(null, { autoOpenOnRun: monitoringAutoOpen.checked });
    });

    if (themeSelect) {
      themeSelect.addEventListener('change', function () {
        const id = themeSelect.value;
        if (id === T.CUSTOM_PRESET_ID) {
          return;
        }
        themeState = T.setActivePreset(themeState, id);
        persistThemeAndApply();
      });
    }

    if (resetThemeBtn) {
      resetThemeBtn.addEventListener('click', function () {
        themeState = T.resetThemeState();
        persistThemeAndApply();
        buildTokenCustomizeUI();
      });
    }

    if (saveThemeBtn) {
      saveThemeBtn.addEventListener('click', async function () {
        if (!showPromptFn) {
          return;
        }
        const name = await showPromptFn({
          title: 'Save theme',
          message: 'Name for this theme preset:',
          defaultValue: 'My theme',
        });
        if (!name || !name.trim()) {
          return;
        }
        const tokens = T.effectiveTokens(themeState);
        const result = T.addUserPreset(themeState, name.trim(), tokens);
        themeState = result.state;
        persistThemeAndApply();
        refreshThemeSelect();
        if (themeSelect) {
          themeSelect.value = result.id;
        }
      });
    }

    if (deleteThemeBtn) {
      deleteThemeBtn.addEventListener('click', async function () {
        const id = themeSelect ? themeSelect.value : '';
        if (!T.isUserPresetId(id)) {
          if (showAlertFn) {
            await showAlertFn('Only user-created themes can be deleted.', 'Settings');
          }
          return;
        }
        themeState = T.deleteUserPreset(themeState, id);
        persistThemeAndApply();
        refreshThemeSelect();
        buildTokenCustomizeUI();
      });
    }

    const editorFont = document.getElementById('settingsEditorFontSize');
    const editorLines = document.getElementById('settingsEditorLineNumbers');
    const editorTab = document.getElementById('settingsEditorTabSize');
    const editorWrap = document.getElementById('settingsEditorWordWrap');

    if (editorFont) {
      editorFont.value = String(editorPrefs.fontSize);
      editorFont.addEventListener('change', function () {
        editorPrefs.fontSize = T.loadEditorPrefs().fontSize;
        editorPrefs = T.saveEditorPrefs(null, {
          fontSize: Number(editorFont.value),
        });
        applyEditorPrefs();
      });
    }
    if (editorLines) {
      editorLines.checked = editorPrefs.lineNumbers;
      editorLines.addEventListener('change', function () {
        editorPrefs = T.saveEditorPrefs(null, { lineNumbers: editorLines.checked });
        applyEditorPrefs();
      });
    }
    if (editorTab) {
      editorTab.value = String(editorPrefs.tabSize);
      editorTab.addEventListener('change', function () {
        editorPrefs = T.saveEditorPrefs(null, { tabSize: Number(editorTab.value) });
        applyEditorPrefs();
      });
    }
    if (editorWrap) {
      editorWrap.checked = editorPrefs.wordWrap;
      editorWrap.addEventListener('change', function () {
        editorPrefs = T.saveEditorPrefs(null, { wordWrap: editorWrap.checked });
        applyEditorPrefs();
      });
    }

    const termFont = document.getElementById('settingsTerminalFontSize');
    const termClear = document.getElementById('settingsTerminalClearOnRun');
    const termProgramInput = document.getElementById('settingsTerminalProgramInput');
    if (termFont) {
      termFont.value = String(terminalPrefs.fontSize);
      termFont.addEventListener('change', function () {
        terminalPrefs = T.saveTerminalPrefs(null, {
          fontSize: Number(termFont.value),
        });
        applyTerminalPrefs();
      });
    }
    if (termClear) {
      termClear.checked = terminalPrefs.clearOnRun;
      termClear.addEventListener('change', function () {
        terminalPrefs = T.saveTerminalPrefs(null, { clearOnRun: termClear.checked });
      });
    }
    if (termProgramInput) {
      termProgramInput.value =
        terminalPrefs.programInput === 'modal' ? 'modal' : 'terminal';
      termProgramInput.addEventListener('change', function () {
        terminalPrefs = T.saveTerminalPrefs(null, {
          programInput: termProgramInput.value === 'modal' ? 'modal' : 'terminal',
        });
      });
    }

    const termMaxJumps = document.getElementById('settingsTerminalMaxJumps');
    const termMaxSteps = document.getElementById('settingsTerminalMaxSteps');
    const termNoJumpLimit = document.getElementById('settingsTerminalNoJumpLimit');
    if (termMaxJumps) {
      termMaxJumps.value = String(terminalPrefs.maxJumps);
      termMaxJumps.addEventListener('change', function () {
        terminalPrefs = T.saveTerminalPrefs(null, {
          maxJumps: Number(termMaxJumps.value),
        });
      });
    }
    if (termMaxSteps) {
      termMaxSteps.value = String(terminalPrefs.maxSteps);
      termMaxSteps.addEventListener('change', function () {
        terminalPrefs = T.saveTerminalPrefs(null, {
          maxSteps: Number(termMaxSteps.value),
        });
      });
    }
    if (termNoJumpLimit) {
      termNoJumpLimit.checked = terminalPrefs.noJumpLimit;
      termNoJumpLimit.addEventListener('change', function () {
        terminalPrefs = T.saveTerminalPrefs(null, { noJumpLimit: termNoJumpLimit.checked });
        syncTerminalRunLimitFieldsDisabled();
      });
      syncTerminalRunLimitFieldsDisabled();
    }

    const httpCross = document.getElementById('settingsHttpAllowCrossOrigin');
    if (httpCross) {
      httpCross.checked = httpPrefs.allowCrossOrigin !== false;
      httpCross.addEventListener('change', function () {
        httpPrefs = T.saveHttpPrefs(null, { allowCrossOrigin: httpCross.checked });
        applyHttpPrefs();
      });
    }

    const networkRefresh = document.getElementById('settingsNetRefresh');
    if (networkRefresh) networkRefresh.addEventListener('click', refreshNetworkingStats);

    [
      'settingsNetSimulatorEnabled', 'settingsNetTcpEnabled', 'settingsNetUdpEnabled',
      'settingsNetMaxEndpoints', 'settingsNetUdpMaxDatagrams', 'settingsNetUdpMaxBytes',
      'settingsNetTcpMaxPeerBytes', 'settingsNetTcpMaxTotalBytes', 'settingsNetTcpMaxBacklog',
      'settingsNetEphemeralPortFirst', 'settingsNetEphemeralPortLast',
    ].forEach(function (id) {
      const el = document.getElementById(id);
      if (!el) return;
      el.addEventListener('change', saveNetworkingFromForm);
    });

    [
      'settingsRemoteTunnelProtocol', 'settingsRemoteTunnelHost', 'settingsRemoteTunnelPort',
      'settingsRemoteTunnelTimeout', 'settingsRemoteTunnelMaxFrame',
    ].forEach(function (id) {
      const el = document.getElementById(id);
      if (!el) return;
      el.addEventListener('change', saveRemoteTunnelFromForm);
      el.addEventListener('input', updateRemoteTunnelUrlPreview);
    });
    ['settingsRemoteTunnelEnabled', 'settingsRemoteTunnelTcpEnabled', 'settingsRemoteTunnelUdpEnabled',
      'settingsNetworkDefaultTransport', 'settingsNetworkFallback', 'settingsRemoteTunnelRoutingEnabled',
      'settingsRemoteTunnelUdpRoutingEnabled'].forEach(function (id) {
      const el = document.getElementById(id);
      if (el) el.addEventListener('change', saveRemoteTunnelFromForm);
    });
    const remoteRouteAdd = document.getElementById('settingsRemoteTunnelRouteAdd');
    if (remoteRouteAdd) remoteRouteAdd.addEventListener('click', addRemoteTunnelRoute);
    const remoteUdpRouteAdd = document.getElementById('settingsRemoteTunnelUdpRouteAdd');
    if (remoteUdpRouteAdd) remoteUdpRouteAdd.addEventListener('click', addRemoteTunnelUdpRoute);
    const remoteToken = document.getElementById('settingsRemoteTunnelToken');
    if (remoteToken) remoteToken.addEventListener('change', saveRemoteTunnelFromForm);
    const remoteConnect = document.getElementById('settingsRemoteTunnelConnect');
    if (remoteConnect) remoteConnect.addEventListener('click', connectRemoteTunnel);
    const remoteDisconnect = document.getElementById('settingsRemoteTunnelDisconnect');
    if (remoteDisconnect) remoteDisconnect.addEventListener('click', disconnectRemoteTunnel);
    const remoteCopy = document.getElementById('settingsRemoteTunnelCopyUrl');
    if (remoteCopy) {
      remoteCopy.addEventListener('click', function () {
        const preview = document.getElementById('settingsRemoteTunnelUrl');
        const url = preview && preview.dataset.url;
        if (!url) return;
        const status = document.getElementById('settingsRemoteTunnelStatus');
        if (global.navigator && global.navigator.clipboard && global.navigator.clipboard.writeText) {
          global.navigator.clipboard.writeText(url).then(function () {
            if (status) status.textContent = 'WebSocket URL copied.';
          }).catch(function () {
            if (status) status.textContent = 'Clipboard access was denied.';
          });
        } else if (status) {
          status.textContent = 'Clipboard API is unavailable in this browser context.';
        }
      });
    }

    const envArgs = document.getElementById('settingsEnvProgramArgs');
    if (envArgs) {
      envArgs.addEventListener('change', function () {
        persistEnvPrefs({ programArgs: envArgs.value });
      });
    }
    const envAdd = document.getElementById('settingsEnvAddBtn');
    const envRemove = document.getElementById('settingsEnvRemoveBtn');
    function resetEnvEditor() {
      const keyEl = document.getElementById('settingsEnvKey');
      const valEl = document.getElementById('settingsEnvValue');
      const sensEl = document.getElementById('settingsEnvSensitive');
      const addBtn = document.getElementById('settingsEnvAddBtn');
      const cancelBtn = document.getElementById('settingsEnvCancelBtn');
      const removeBtn = document.getElementById('settingsEnvRemoveBtn');
      editingEnvKey = null;
      if (keyEl) keyEl.value = '';
      if (valEl) valEl.value = '';
      if (sensEl) sensEl.checked = false;
      if (addBtn) {
        addBtn.querySelector('span:last-child').textContent = 'Add variable';
        addBtn.querySelector('.fleditor-env-button-icon').textContent = '＋';
      }
      if (cancelBtn) cancelBtn.hidden = true;
      if (removeBtn) removeBtn.hidden = true;
    }
    const envCancel = document.getElementById('settingsEnvCancelBtn');
    if (envCancel) {
      envCancel.addEventListener('click', function () {
        resetEnvEditor();
      });
    }
    if (envAdd) {
      envAdd.addEventListener('click', function () {
        const keyEl = document.getElementById('settingsEnvKey');
        const valEl = document.getElementById('settingsEnvValue');
        const sensEl = document.getElementById('settingsEnvSensitive');
        const key = keyEl ? keyEl.value.trim() : '';
        if (!key) {
          if (keyEl) keyEl.focus();
          return;
        }
        const sensitive = !!(sensEl && sensEl.checked);
        let value = valEl ? valEl.value : '';
        const entries = envPrefs.entries.slice();
        const originalIndex = editingEnvKey
          ? entries.findIndex(function (entry) { return entry.key === editingEnvKey; })
          : -1;
        if (originalIndex >= 0) {
          if (sensitive && value === '') value = entries[originalIndex].value;
          const duplicateIndex = entries.findIndex(function (entry) {
            return entry.key === key && entry.key !== editingEnvKey;
          });
          if (duplicateIndex >= 0) {
            entries[duplicateIndex] = { key: key, value: value, sensitive: sensitive };
            entries.splice(originalIndex, 1);
          } else {
            entries[originalIndex] = { key: key, value: value, sensitive: sensitive };
          }
        } else {
          const ix = entries.findIndex(function (entry) { return entry.key === key; });
          if (ix >= 0) {
            if (sensitive && value === '') value = entries[ix].value;
            entries[ix] = { key: key, value: value, sensitive: sensitive };
          } else {
            entries.push({ key: key, value: value, sensitive: sensitive });
          }
        }
        persistEnvPrefs({ entries: entries });
        resetEnvEditor();
        renderEnvList();
      });
    }
    if (envRemove) {
      envRemove.addEventListener('click', function () {
        const keyEl = document.getElementById('settingsEnvKey');
        const key = editingEnvKey || (keyEl ? keyEl.value.trim() : '');
        if (!key) return;
        persistEnvPrefs({
          entries: envPrefs.entries.filter(function (entry) {
            return entry.key !== key;
          }),
        });
        resetEnvEditor();
        renderEnvList();
      });
    }

    const pathSep = document.getElementById('settingsPathSep');
    if (pathSep) {
      pathSep.addEventListener('change', function () {
        const v = pathSep.value === 'backslash' ? '\\' : pathSep.value;
        pathPrefs = T.savePathPrefs(null, { sep: v });
      });
    }
    const dbslPersistent = document.getElementById('settingsDbslPersistentMemory');
    if (dbslPersistent) dbslPersistent.addEventListener('change', async function () {
      const storage = getStorageAdapter ? getStorageAdapter() : null;
      if (!dbslPersistent.checked) {
        const accepted = global.confirm('Turn off Persistent memory? All saved :mem:name: database snapshots will be deleted. Project database files are not affected.');
        if (!accepted) { dbslPersistent.checked = true; return; }
        try {
          if (!storage || typeof storage.deleteAllNamedMemoryDatabases !== 'function') throw new Error('IndexedDB storage is unavailable.');
          await storage.deleteAllNamedMemoryDatabases();
          saveDbslPrefs({ persistentMemory: false });
          await refreshDbslPanel();
        } catch (error) {
          dbslPersistent.checked = true;
          if (showAlertFn) await showAlertFn('Unable to disable persistent memory: ' + error.message, 'DBSL');
        }
      } else {
        saveDbslPrefs({ persistentMemory: true });
        await refreshDbslPanel();
      }
    });
    const dbslList = document.getElementById('settingsDbslMemoryList');
    if (dbslList) dbslList.addEventListener('click', async function (event) {
      const button = event.target && event.target.closest ? event.target.closest('[data-dbsl-drop-name]') : null;
      if (!button) return;
      const name = button.dataset.dbslDropName;
      if (!name) return;
      if (isRuntimeRunning && isRuntimeRunning()) {
        if (showAlertFn) await showAlertFn('Stop the current Run before dropping a named database.', 'DBSL');
        return;
      }
      if (!global.confirm('Drop :mem:' + name + ': permanently?')) return;
      const storage = getStorageAdapter ? getStorageAdapter() : null;
      if (!storage || typeof storage.deleteNamedMemoryDatabase !== 'function') return;
      button.disabled = true;
      try { await storage.deleteNamedMemoryDatabase(name); await refreshDbslPanel(); }
      catch (error) { button.disabled = false; if (showAlertFn) await showAlertFn('Unable to drop named database: ' + error.message, 'DBSL'); }
    });
  }

  function init(options) {
    appEl = options.appEl || document.querySelector('.fleditor-app');
    getCm = options.getCm || null;
    getTerm = options.getTerm || null;
    onRefreshLayout = options.onRefreshLayout || null;
    showPromptFn = options.showPrompt || null;
    showAlertFn = options.showAlert || null;
    getWasmToolchainVersion = options.getWasmToolchainVersion || null;
    getWasmMods = options.getWasmMods || null;
    getWasmModule = options.getWasmModule || null;
    getStorageAdapter = options.getStorageAdapter || null;
    isRuntimeRunning = options.isRuntimeRunning || null;

    themeState = T.loadThemeState();
    editorPrefs = T.loadEditorPrefs();
    terminalPrefs = T.loadTerminalPrefs();
    httpPrefs = T.loadHttpPrefs();
    networkPrefs = T.loadNetworkPrefs();
    remoteTunnelPrefs = T.loadRemoteTunnelPrefs();
    envPrefs = T.loadEnvPrefs();
    pathPrefs = T.loadPathPrefs();
    monitoringPrefs = T.loadMonitoringPrefs();
    applyHttpPrefs();

    if (appEl) {
      T.applyTheme(appEl, T.effectiveTokens(themeState));
    }

    initDbmarAdminPanel();
    initSettingsModal();
    if (!networkingStatsTimer && typeof global.setInterval === 'function') {
      networkingStatsTimer = global.setInterval(function () {
        const section = document.getElementById('settingsSectionNetworking');
        if (dialog && dialog.open && section && !section.hidden) refreshNetworkingStats();
      }, 1000);
    }
  }

  function getMonitoringPrefs() { return T.loadMonitoringPrefs(); }

  function getTerminalPrefs() {
    return terminalPrefs;
  }

  function getHttpPrefs() {
    return httpPrefs;
  }

  function getNetworkPrefs() {
    return T.loadNetworkPrefs();
  }

  function getEnvPrefs() {
    return T.loadEnvPrefs();
  }

  function splitProgramArgs(s) {
    if (!s || typeof s !== 'string') {
      return [];
    }
    const out = [];
    const re = /"([^"\\]*(?:\\.[^"\\]*)*)"|'([^'\\]*(?:\\.[^'\\]*)*)'|(\S+)/g;
    let m;
    while ((m = re.exec(s)) !== null) {
      if (m[1] != null) {
        out.push(m[1].replace(/\\"/g, '"'));
      } else if (m[2] != null) {
        out.push(m[2].replace(/\\'/g, "'"));
      } else {
        out.push(m[3]);
      }
    }
    return out;
  }

  function getPathPrefs() {
    return T.loadPathPrefs();
  }

  /** Push Settings→Path sep into WASM before run. */
  function applyPathToWasm(Module) {
    if (!Module) {
      return;
    }
    const prefs = getPathPrefs();
    const sep = prefs.sep === '/' || prefs.sep === '\\' ? prefs.sep : 'auto';
    try {
      if (typeof Module._flat_wasm_path_sep_set === 'function') {
        Module.ccall('flat_wasm_path_sep_set', 'number', ['string'], [sep]);
      }
    } catch (_e) {
      /* older wasm */
    }
  }

  /** Push Settings→Env into WASM before flat_wasm_run*. Safe no-op on older builds. */
  function applyEnvToWasm(Module) {
    if (!Module) {
      return;
    }
    const prefs = getEnvPrefs();
    try {
      if (typeof Module._flat_wasm_env_clear === 'function') {
        Module._flat_wasm_env_clear();
      } else {
        return;
      }
    } catch (_e) {
      return;
    }
    const entries = prefs.entries || [];
    for (let i = 0; i < entries.length; i++) {
      const e = entries[i];
      if (!e || !e.key) {
        continue;
      }
      try {
        Module.ccall(
          'flat_wasm_env_set',
          'number',
          ['string', 'string'],
          [e.key, e.value != null ? String(e.value) : '']
        );
      } catch (_setErr) {
        /* ignore */
      }
    }
    try {
      if (typeof Module._flat_wasm_env_args_clear === 'function') {
        Module._flat_wasm_env_args_clear();
      }
    } catch (_clearArgs) {
      /* ignore */
    }
    const args = splitProgramArgs(prefs.programArgs || '');
    for (let j = 0; j < args.length; j++) {
      try {
        Module.ccall('flat_wasm_env_args_push', 'number', ['string'], [args[j]]);
      } catch (_pushErr) {
        /* ignore */
      }
    }
  }

  function applyThemeFromStorage() {
    themeState = T.loadThemeState();
    if (appEl) {
      T.applyTheme(appEl, T.effectiveTokens(themeState));
    }
    applyTerminalTheme();
  }

  global.FleditorSettings = {
    init,
    getTerminalPrefs,
    getMonitoringPrefs,
    getHttpPrefs,
    getNetworkPrefs,
    applyNetworkingToWasm,
    refreshNetworkingStats,
    getEnvPrefs,
    getPathPrefs,
    getDbslPrefs: loadDbslPrefs,
    refreshDbslPanel,
    splitProgramArgs,
    applyEnvToWasm,
    applyPathToWasm,
    applyThemeFromStorage,
    applyEditorPrefs,
    applyTerminalPrefs,
    applyHttpPrefs,
    applyTerminalTheme,
    refreshAboutPanel,
    refreshHttpPanel,
    refreshEnvPanel,
    refreshPathPanel,
  };
})(typeof window !== 'undefined' ? window : globalThis);
