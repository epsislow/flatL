/* global FlatLModule, CodeMirror, Terminal, FleditorProject, FleditorProjectArchive, FleditorLayout, FleditorHex, FleditorHexGrid, FleditorTextFormat, FleditorCsvParse, FleditorCsvGrid, FleditorJsonlParse, FleditorJsonlAdvFilter, FleditorJsonlUi, FleditorTheme, FleditorSettings, FleditorBlockAnalyzer, FleditorCodeMap, FleditorUiWebHost, FleditorUiWebWasmBridge */
(function () {
  'use strict';

  const P = FleditorProject;
  const PA = FleditorProjectArchive;
  const L = FleditorLayout;
  const H = FleditorHex;
  const G = FleditorHexGrid;
  const CsvP = FleditorCsvParse;
  const CsvG = FleditorCsvGrid;
  const Jp = FleditorJsonlParse;
  const Af = typeof FleditorJsonlAdvFilter !== 'undefined' ? FleditorJsonlAdvFilter : null;
  const Ju = FleditorJsonlUi;
  const Txt = FleditorTextFormat;

  const IO_OK = 0;
  const IO_PANIC_EOF = 2;
  const IO_PANIC_CANCEL = 3;

  const IO_PROMPT_MAX = 32;
  const IO_KIND_SUFFIX = {
    0: ' (ln)',
    1: ' (num)',
    2: ' (bool)',
    3: ' (list)',
    4: ' (obj)',
    5: ' (bools)',
  };

  const statusEl = document.getElementById('status');
  const bannerEl = document.getElementById('wasmBanner');
  const runBtn = document.getElementById('runBtn');
  const fbDumpBtn = document.getElementById('fbDumpBtn');
  const codeMapBtn = document.getElementById('codeMapBtn');
  const csvViewToggleBtn = document.getElementById('csvViewToggleBtn');
  const jsonlViewToggleBtn = document.getElementById('jsonlViewToggleBtn');
  const jsonlBar = document.getElementById('jsonlBar');
  const jsonlRecordsHost = document.getElementById('jsonlRecordsHost');
  const jsonlListHost = document.getElementById('jsonlListHost');
  const jsonlLockPanel = document.getElementById('jsonlLockPanel');
  const jsonlFreePanel = document.getElementById('jsonlFreePanel');
  const jsonlFreeTa = document.getElementById('jsonlFreeTa');
  const jsonlFreeHint = document.getElementById('jsonlFreeHint');
  const jsonlFreeErr = document.getElementById('jsonlFreeErr');
  const jsonlLineLabel = document.getElementById('jsonlLineLabel');
  const jsonlFreeBtn = document.getElementById('jsonlFreeBtn');
  const jsonlLockBtn = document.getElementById('jsonlLockBtn');
  const jsonlApplyBtn = document.getElementById('jsonlApplyBtn');
  const jsonlRevertBtn = document.getElementById('jsonlRevertBtn');
  const jsonlWordWrapBtn = document.getElementById('jsonlWordWrapBtn');
  const jsonlPageLabel = document.getElementById('jsonlPageLabel');
  const jsonlPageInput = document.getElementById('jsonlPageInput');
  const jsonlPageTotal = document.getElementById('jsonlPageTotal');
  const jsonlFindModeBtn = document.getElementById('jsonlFindModeBtn');
  const jsonlSearchInput = document.getElementById('jsonlSearchInput');
  const jsonlSearchCount = document.getElementById('jsonlSearchCount');
  const jsonlAdvFilterErr = document.getElementById('jsonlAdvFilterErr');
  const jsonlHelpBanner = document.getElementById('jsonlHelpBanner');
  const jsonlHelpLabel = document.getElementById('jsonlHelpLabel');
  const jsonlTooLargeOpenRecords = document.getElementById('jsonlTooLargeOpenRecords');
  const csvTableBar = document.getElementById('csvTableBar');
  const csvGridHost = document.getElementById('csvGridHost');
  const csvTableSizeLabel = document.getElementById('csvTableSizeLabel');
  const csvSelectionStats = document.getElementById('csvSelectionStats');
  const csvFormatDelimiterSelect = document.getElementById('csvFormatDelimiterSelect');
  const csvFormatQuoteSelect = document.getElementById('csvFormatQuoteSelect');
  const csvFormatModal = document.getElementById('csvFormatModal');
  const csvFormatModalForm = document.getElementById('csvFormatModalForm');
  const csvFormatEncodingSelect = document.getElementById('csvFormatEncodingSelect');
  const csvFormatLineEndingSelect = document.getElementById('csvFormatLineEndingSelect');
  const csvFormatAutoDelimiterBtn = document.getElementById('csvFormatAutoDelimiterBtn');
  const csvFormatQuoteAllBtn = document.getElementById('csvFormatQuoteAllBtn');
  const textFormatBtn = document.getElementById('textFormatBtn');
  const textFormatModal = document.getElementById('textFormatModal');
  const textFormatModalForm = document.getElementById('textFormatModalForm');
  const textFormatLineEndingSelect = document.getElementById('textFormatLineEndingSelect');
  const textFormatEncodingSelect = document.getElementById('textFormatEncodingSelect');
  const csvTableSizeModal = document.getElementById('csvTableSizeModal');
  const csvTableSizeModalForm = document.getElementById('csvTableSizeModalForm');
  const csvTableSizeRowsInput = document.getElementById('csvTableSizeRowsInput');
  const csvTableSizeColsInput = document.getElementById('csvTableSizeColsInput');
  const csvHeaderRowBtn = document.getElementById('csvHeaderRowBtn');
  const csvTableSizeBtn = document.getElementById('csvTableSizeBtn');
  const csvFormatBtn = document.getElementById('csvFormatBtn');
  const csvGoCell = document.getElementById('csvGoCell');
  const csvGoBtn = document.getElementById('csvGoBtn');
  const csvSelectExtendBtn = document.getElementById('csvSelectExtendBtn');
  const csvCopyBtn = document.getElementById('csvCopyBtn');
  const csvPasteBtn = document.getElementById('csvPasteBtn');
  const csvPasteModal = document.getElementById('csvPasteModal');
  const csvPasteModalForm = document.getElementById('csvPasteModalForm');
  const csvPasteModalInput = document.getElementById('csvPasteModalInput');
  const csvPasteModalCancel = document.getElementById('csvPasteModalCancel');
  const csvSearchInput = document.getElementById('csvSearchInput');
  const csvSearchCount = document.getElementById('csvSearchCount');
  const csvSearchPrev = document.getElementById('csvSearchPrev');
  const csvSearchNext = document.getElementById('csvSearchNext');
  const csvHelpBanner = document.getElementById('csvHelpBanner');
  const csvHelpLabel = document.getElementById('csvHelpLabel');
  const csvTooLargeOpenTable = document.getElementById('csvTooLargeOpenTable');
  const codeMapView = document.getElementById('codeMapView');
  const clearBtn = document.getElementById('clearBtn');
  const saveBtn = document.getElementById('saveBtn');
  const undoBtn = document.getElementById('undoBtn');
  const redoBtn = document.getElementById('redoBtn');
  const fileTreeEl = document.getElementById('fileTree');
  const storageRecoverySection = document.getElementById('storageRecoverySection');
  let storageRecoveryRenderToken = 0;
  const editorKindLabel = document.getElementById('editorKindLabel');
  const editorPathLabel = document.getElementById('editorPathLabel');
  const dirtyBadge = document.getElementById('dirtyBadge');
  const binaryHexBar = document.getElementById('binaryHexBar');
  const binarySizeLabel = document.getElementById('binarySizeLabel');
  const binaryPageLabel = document.getElementById('binaryPageLabel');
  const binaryParseLabel = document.getElementById('binaryParseLabel');
  const binaryGoOffset = document.getElementById('binaryGoOffset');
  const binarySearchInput = document.getElementById('binarySearchInput');
  const binarySearchCount = document.getElementById('binarySearchCount');
  const binaryImportFile = document.getElementById('binaryImportFile');
  const newFileBtn = document.getElementById('newFileBtn');
  const newFolderBtn = document.getElementById('newFolderBtn');
  const mainLayout = document.querySelector('.fleditor-main');
  const projectPanel = document.getElementById('projectPanel');
  const projectPanelResize = document.getElementById('projectPanelResize');
  const editorPanelResize = document.getElementById('editorPanelResize');
  const terminalPanelResize = document.getElementById('terminalPanelResize');
  const terminalPanel = document.getElementById('terminalPanel');
  const fbViewerPanel = document.getElementById('fbViewerPanel');
  const fbViewerPanelResize = document.getElementById('fbViewerPanelResize');
  const fbDumpPanel = document.getElementById('fbDumpPanel');
  const fbDumpPanelResize = document.getElementById('fbDumpPanelResize');
  const fbDumpPanelToggle = document.getElementById('fbDumpPanelToggle');
  const fbViewerPanelToggle = document.getElementById('fbViewerPanelToggle');
  const fbViewerContent = document.getElementById('fbViewerContent');
  const fbDumpConnection = document.getElementById('fbDumpConnection');
  const fbDumpConnectionText = document.getElementById('fbDumpConnectionText');
  const shutdownModal = document.getElementById('shutdownModal');
  const shutdownModalMessage = document.getElementById('shutdownModalMessage');
  const shutdownModalTasks = document.getElementById('shutdownModalTasks');
  const shutdownDiagnosticsSummary = document.getElementById('shutdownDiagnosticsSummary');
  const shutdownDiagnosticsTasks = document.getElementById('shutdownDiagnosticsTasks');
  const shutdownDiagnosticsSubscriptions = document.getElementById('shutdownDiagnosticsSubscriptions');
  const shutdownDiagnosticsFinished = document.getElementById('shutdownDiagnosticsFinished');
  const shutdownCloseBtn = document.getElementById('shutdownCloseBtn');
  const shutdownForceBtn = document.getElementById('shutdownForceBtn');
  const monitoringConnection = document.getElementById('monitoringConnection');
  const monitoringConnectionText = document.getElementById('monitoringConnectionText');
  const monitoringSections = document.getElementById('monitoringSections');
  const monitoringView = document.getElementById('monitoringView');
  let activeMonitoringSection = 'mq';
  let monitoringNetworkHasSnapshot = false;
  let monitoringMemoryHasSnapshot = false;
  let monitoringMemoryTimeline = [];
  let monitoringMqHasSnapshot = false;
  let monitoringMqLastSnapshot = [];
  let monitoringChannelsHasSnapshot = false;
  let monitoringChannelsLastSnapshot = [];
  let monitoringRuntimeHasSnapshot = false;
  let monitoringRuntimeLastSnapshot = null;
  let monitoringSubscriptionsLastSnapshot = [];
  let monitoringTopicsLastSnapshot = { topics: [], events: [] };
  let monitoringTaskHistoryLastSnapshot = [];
  let monitoringTaskFilter = 'active';
  let monitoringTaskHistoryPage = 0;
  let monitoringSelectedTaskId = 0;
  let monitoringEnabled = true;
  let monitoringPollTimer = null;
  let monitoringMemoryTimer = null;
  const workPanel = document.getElementById('workPanel');
  const editorWrap = document.getElementById('editorWrap');
  const projectPanelToggle = document.getElementById('projectPanelToggle');
  const terminalPanelToggle = document.getElementById('terminalPanelToggle');
  const dockRestoreProject = document.getElementById('dockRestoreProject');
  const dockRestoreTerminal = document.getElementById('dockRestoreTerminal');
  const dockRestoreFbViewer = document.getElementById('dockRestoreFbViewer');
  const dockRestoreFbDump = document.getElementById('dockRestoreFbDump');
  const dockResetLayoutBtn = document.getElementById('dockResetLayoutBtn');
  const projectManageBtn = document.getElementById('projectManageBtn');
  const editorEmptyOverlay = document.getElementById('editorEmptyOverlay');

  let wasmModule = null;
  let wasmLoadPromise = null;
  let running = false;
  let runStarting = false;
  let projectMutationCount = 0;
  let shutdownPollTimer = null;
  let shutdownStartedAt = 0;
  let shutdownInitialHistoryIds = new Set();
  let fbDumping = false;
  let fbDumpText = null;
  let fbDumpEntryPath = null;
  let fbDumpSourceSnapshot = null;
  let fbDumpSourceMap = null;
  let term = null;
  let cm = null;
  let codeMapVisible = false;
  let codeMapModel = null;
  let blockNavigationMark = null;

  /** @type {ReturnType<typeof P.loadProject>} */
  let project = null;

  function fleditorDatabaseAssetPaths(proj) {
    const p = proj || project;
    if (!p) return [];
    return (p.sqliteDatabasePaths || []).concat(p.lmdbEnvironmentPaths || []);
  }

  function fleditorIsDatabaseAssetPath(path, proj) {
    return fleditorDatabaseAssetPaths(proj).includes(path);
  }
  let storageAdapter = null;
  let storagePersistQueue = Promise.resolve();
  let dirty = false;
  let suppressChange = false;
  /** @type {null | (() => void)} */
  let unsavedContinue = null;

  let ioDialog = null;
  let ioForm = null;
  let ioTitle = null;
  let ioHint = null;
  let ioInput = null;
  let ioCancelBtn = null;
  /** @type {null | ((line: string, status: number) => void)} */
  let ioPendingWake = null;
  let ioAllowEmpty = false;
  let ioCharMode = false;
  let ioLineBuffer = '';

  /** 'flatl' | 'plaintext' | 'binary' | 'csv' | 'jsonl' */
  let editorViewMode = 'flatl';
  /** @type {null | { path: string, rows: string[][], savedRows: string[][], delimiter: string, lineEnding: string, preferTab: boolean, savedSerialized: string, headerRow: boolean, gridForced: boolean }} */
  let csvSession = null;
  /** @type {null | { path: string, lines: string[], lineEnding: string, savedSerialized: string, pageIndex: number, selected: number|null, panelMode: 'free'|'lock'|'none', lockValue: *, draftText: string, draftDirty: boolean, expand: Record<string, boolean>, recordsForced: boolean }} */
  let jsonlSession = null;
  /** @type {number[]} */
  let jsonlSearchMatches = [];
  let jsonlSearchMatchIndex = -1;
  /** 'select' | 'filter' | 'advfilter' — cycle; Filter/Adv.Filter narrow the list when input non-empty */
  let jsonlFindMode = 'select';
  let jsonlWordWrapEnabled = false;
  let jsonlPendingDialog = null;
  let jsonlPendingAction = null;
  /** @type {null | { path: string, lineEnding: string, encoding: string, savedProjectValue: string }} */
  let textSession = null;
  /** @type {{r:number,c:number}[]} */
  let csvSearchMatches = [];
  let csvSearchMatchIndex = -1;
  /** @type {{r:number,c:number}} */
  let csvSearchAnchor = { r: 0, c: 0 };
  let csvSelectExtend = false;
  /** @type {Uint8Array | null} */
  let binaryBuffer = null;
  /** @type {Uint8Array | null} */
  let binarySavedSnapshot = null;
  let binaryPage = 0;
  let binarySearchAnchor = 0;
  /** @type {number[]} */
  let binarySearchMatches = [];
  let binarySearchMatchIndex = -1;
  let binaryHighlightOffset = -1;
  /** @type {{ type: 'append' } | { type: 'offset', off: number } | null} */
  let binaryGridFocusAfterRender = null;
  const BINARY_HELP_DISMISS_KEY = 'flatl-fleditor-hex-help-dismissed';

  let unsavedDialog = null;
  let unsavedContinueBtn = null;
  let unsavedCancelBtn = null;

  let deleteDialog = null;
  let deleteModalMessage = null;
  let deleteConfirmBtn = null;
  /** @type {null | (() => void)} */
  let deleteContinue = null;

  let resetProjectDialog = null;
  let resetProjectConfirmBtn = null;
  let resetProjectCancelBtn = null;
  let projectManageDialog = null;
  let projectConfirmDialog = null;
  let projectConfirmResolve = null;
  let projectExportSelection = new Set();

  let promptDialog = null;
  let promptForm = null;
  let promptTitle = null;
  let promptHint = null;
  let promptInput = null;
  /** @type {null | ((value: string | null) => void)} */
  let promptResolve = null;

  let alertDialog = null;
  let alertTitle = null;
  let alertMessage = null;
  /** @type {null | (() => void)} */
  let alertResolve = null;

  /** @type {ReturnType<typeof L.loadLayout>} */
  let layoutState = L.loadLayout();

  const TREE_FOLDER_STATE_KEY = 'flatl-fleditor-tree-folders';
  /** @type {Map<string, boolean>} explicit expand/collapse; missing = default */
  let treeFolderState = new Map();

  function loadTreeFolderState() {
    try {
      const raw = localStorage.getItem(TREE_FOLDER_STATE_KEY);
      if (!raw) {
        return new Map();
      }
      const data = JSON.parse(raw);
      if (!data || typeof data !== 'object') {
        return new Map();
      }
      const map = new Map();
      for (const k of Object.keys(data)) {
        map.set(k, !!data[k]);
      }
      return map;
    } catch (_e) {
      return new Map();
    }
  }

  function saveTreeFolderState() {
    const obj = {};
    treeFolderState.forEach(function (v, k) {
      obj[k] = v;
    });
    localStorage.setItem(TREE_FOLDER_STATE_KEY, JSON.stringify(obj));
  }

  function ancestorDirPaths(filePath) {
    const norm = P.normalizePath(filePath);
    if (!norm) {
      return [];
    }
    const parts = norm.split('/');
    parts.pop();
    const out = [];
    let acc = '';
    for (const p of parts) {
      acc = acc ? acc + '/' + p : p;
      out.push(acc);
    }
    return out;
  }

  function folderIsExpanded(dirPath, openPath) {
    if (treeFolderState.has(dirPath)) {
      return treeFolderState.get(dirPath);
    }
    if (openPath && ancestorDirPaths(openPath).indexOf(dirPath) >= 0) {
      return true;
    }
    return false;
  }

  function toggleFolderExpanded(dirPath) {
    const openPath = currentOpenPath();
    const currently = folderIsExpanded(dirPath, openPath);
    treeFolderState.set(dirPath, !currently);
    saveTreeFolderState();
    renderFileTree();
  }

  function expandAncestorDirsForPath(filePath) {
    const norm = P.normalizePath(filePath);
    if (!norm) {
      return;
    }
    for (const d of ancestorDirPaths(norm)) {
      treeFolderState.set(d, true);
    }
    saveTreeFolderState();
  }

  treeFolderState = loadTreeFolderState();

  function persistLayout() {
    layoutState = L.saveLayout(null, layoutState);
  }

  function syncDock() {
    if (dockRestoreProject) {
      dockRestoreProject.hidden = layoutState.projectOpen;
    }
    if (dockRestoreTerminal) {
      dockRestoreTerminal.hidden = layoutState.terminalOpen;
    }
    if (dockRestoreFbViewer) {
      dockRestoreFbViewer.hidden = layoutState.fbViewerOpen;
    }
    if (dockRestoreFbDump) {
      dockRestoreFbDump.hidden = layoutState.fbDumpOpen;
    }
  }

  const stackLayoutMq = window.matchMedia('(max-aspect-ratio: 1/1)');

  function isStackLayout() {
    return stackLayoutMq.matches;
  }

  function syncLayoutModeClass() {
    const stack = isStackLayout();
    document.documentElement.classList.toggle('fleditor-layout--stack', stack);
    document.documentElement.classList.toggle('fleditor-layout--row', !stack);
  }

  function workPanelHeightPx() {
    if (!workPanel) {
      return 480;
    }
    const h = workPanel.getBoundingClientRect().height;
    return h > 0 ? h : 480;
  }

  function panelHeightPx(panel, stackKey, fractionKey) {
    const workH = workPanelHeightPx();
    const stored = layoutState[stackKey];
    if (typeof stored === 'number') {
      return L.clampStackTerminalHeightPx(stored, workH);
    }
    return L.clampStackTerminalHeightPx(layoutState[fractionKey] * workH, workH);
  }

  function captureStackPanelHeight(panel, stackKey) {
    if (!panel || panel.hidden) return;
    const h = panel.getBoundingClientRect().height;
    if (h > 8) layoutState[stackKey] = L.clampStackTerminalHeightPx(h, workPanelHeightPx());
  }

  function syncLayoutModePanelSizing(fromStack, toStack) {
    if (fromStack === toStack || !workPanel) return;
    const panels = [
      [terminalPanel, 'stackTerminalHeightPx', 'terminalFraction'],
      [fbViewerPanel, 'stackFbViewerHeightPx', 'fbViewerFraction'],
      [fbDumpPanel, 'stackFbDumpHeightPx', 'fbDumpFraction'],
    ];
    panels.forEach(function (item) {
      const panel = item[0];
      const stackKey = item[1];
      const fractionKey = item[2];
      if (!panel || panel.hidden) return;
      if (toStack) {
        captureStackPanelHeight(panel, stackKey);
      } else {
        const px = typeof layoutState[stackKey] === 'number'
          ? layoutState[stackKey]
          : panel.getBoundingClientRect().height;
        layoutState[fractionKey] = L.clampFraction(px / workPanelHeightPx());
      }
    });
  }

  function applyPanelSizing(panel, open, stack, stackKey, fractionKey) {
    if (!panel) return;
    if (open) {
      if (stack) {
        panel.style.flexBasis = panelHeightPx(panel, stackKey, fractionKey) + 'px';
      } else {
        panel.style.flexBasis = (Math.round(layoutState[fractionKey] * 1000) / 10) + '%';
      }
      panel.style.flexGrow = '0';
      panel.style.flexShrink = '0';
    } else {
      panel.style.flexBasis = '';
      panel.style.flexGrow = '';
      panel.style.flexShrink = '';
    }
  }

  function applyLayout() {
    syncLayoutModeClass();
    const stack = isStackLayout();
    if (projectPanel) {
      projectPanel.hidden = !layoutState.projectOpen;
      if (layoutState.projectOpen) {
        if (stack) {
          projectPanel.style.width = '100%';
          const stackPct = Math.round(layoutState.stackProjectFraction * 1000) / 10;
          projectPanel.style.flexBasis = stackPct + '%';
          projectPanel.style.flexGrow = '0';
          projectPanel.style.flexShrink = '0';
        } else {
          projectPanel.style.flexBasis = '';
          projectPanel.style.flexGrow = '';
          projectPanel.style.flexShrink = '0';
          projectPanel.style.width = layoutState.projectWidthPx + 'px';
        }
      } else {
        projectPanel.style.width = '';
        projectPanel.style.flexBasis = '';
      }
    }
    if (projectPanelResize) {
      projectPanelResize.hidden =
        stack || !layoutState.projectOpen;
    }
    if (terminalPanel && workPanel) {
      terminalPanel.hidden = !layoutState.terminalOpen;
      if (fbViewerPanel) fbViewerPanel.hidden = !layoutState.fbViewerOpen;
      if (fbDumpPanel) fbDumpPanel.hidden = !layoutState.fbDumpOpen;
      const anyBottomPanel = layoutState.terminalOpen || layoutState.fbViewerOpen || layoutState.fbDumpOpen;
      workPanel.classList.toggle('fleditor-work--no-terminal', !anyBottomPanel);
      applyPanelSizing(terminalPanel, layoutState.terminalOpen, stack, 'stackTerminalHeightPx', 'terminalFraction');
      applyPanelSizing(fbViewerPanel, layoutState.fbViewerOpen, stack, 'stackFbViewerHeightPx', 'fbViewerFraction');
      applyPanelSizing(fbDumpPanel, layoutState.fbDumpOpen, stack, 'stackFbDumpHeightPx', 'fbDumpFraction');
    }
    syncDock();
    scheduleLayoutRefresh();
  }

  function resizeTerminalToHost() {
    if (!term || !terminalPanel || terminalPanel.hidden) {
      return;
    }
    const host = document.getElementById('terminalHost');
    if (!host) {
      return;
    }
    const rect = host.getBoundingClientRect();
    const w = Math.floor(rect.width);
    const h = Math.floor(rect.height);
    if (w < 8 || h < 8) {
      return;
    }
    const fontSize = term.options.fontSize || 14;
    const cellW = fontSize * 0.62;
    const cellH = fontSize + 3;
    const cols = Math.max(2, Math.floor(w / cellW));
    const rows = Math.max(1, Math.floor(h / cellH));
    term.resize(cols, rows);
  }

  function scheduleLayoutRefresh() {
    window.requestAnimationFrame(function () {
      if (cm) {
        cm.refresh();
      }
      resizeTerminalToHost();
    });
  }

  function setProjectOpen(open) {
    layoutState.projectOpen = !!open;
    persistLayout();
    applyLayout();
  }

  function setTerminalOpen(open) {
    layoutState.terminalOpen = !!open;
    persistLayout();
    applyLayout();
  }

  function setFbViewerOpen(open) {
    layoutState.fbViewerOpen = !!open;
    persistLayout();
    applyLayout();
  }

  function setFbDumpOpen(open) {
    layoutState.fbDumpOpen = !!open;
    persistLayout();
    applyLayout();
  }

  function resetLayout() {
    layoutState = L.resetLayout();
    applyLayout();
  }

  function writeTerminalEpilog(line) {
    if (!term) {
      return;
    }
    term.write('\r\n\x1b[90m' + line + '\x1b[0m\r\n');
  }

  const FLAT_TERM = {
    UNKNOWN: 0,
    OK: 1,
    COMPLETE: 2,
    FAIL: 3,
    PANIC: 4,
    ERROR: 5,
    CANCELLED: 6
  };

  function runFinishedEpilog(exitCode, termReason, panicDetail) {
    const detail = (panicDetail || '').trim();
    if (termReason === FLAT_TERM.OK) {
      return '-- finished: OK';
    }
    if (termReason === FLAT_TERM.FAIL || exitCode === 2) {
      return detail ? '-- finished: FAIL — ' + detail : '-- finished: FAIL';
    }
    if (termReason === FLAT_TERM.COMPLETE) {
      return '-- finished: complete';
    }
    if (termReason === FLAT_TERM.CANCELLED) {
      return '-- finished: stopped by user';
    }
    if (termReason === FLAT_TERM.PANIC) {
      return detail ? '-- finished: panic — ' + detail : '-- finished: panic';
    }
    if (exitCode !== 0) {
      return detail ? '-- finished: error — ' + detail : '-- finished: error';
    }
    return '-- finished: complete';
  }

  function setStatus(text, isError) {
    statusEl.textContent = text;
    statusEl.classList.toggle('fleditor-status--error', !!isError);
  }

  function showBanner(msg) {
    bannerEl.hidden = !msg;
    bannerEl.textContent = msg || '';
  }

  function hasOpenFile() {
    const p = project.openPath != null ? P.normalizePath(project.openPath) : '';
    return !!(p && project.files[p] != null);
  }

  function currentOpenPath() {
    if (!hasOpenFile()) {
      return null;
    }
    return P.normalizePath(project.openPath);
  }

  function pickFallbackOpenPath(excludePath) {
    const paths = P.listFilePaths(project).filter(function (p) {
      return p !== excludePath;
    });
    if (paths.includes(P.DEFAULT_MAIN)) {
      return P.DEFAULT_MAIN;
    }
    return paths[0] || null;
  }

  function isBinaryOpenFile() {
    const path = currentOpenPath();
    if (!path) {
      return false;
    }
    return editorViewMode === 'binary';
  }

  function refreshBinaryDirty() {
    if (!binaryBuffer || !binarySavedSnapshot) {
      return;
    }
    setDirty(!H.bytesEqual(binaryBuffer, binarySavedSnapshot));
  }

  function binaryHexGridEl() {
    return document.getElementById('binaryHexGrid');
  }

  function setEditorSurfaceMode(mode) {
    const grid = binaryHexGridEl();
    if (cm) {
      const wrap = cm.getWrapperElement();
      if (wrap) {
        wrap.style.display = mode === 'binary' || mode === 'csv' || mode === 'jsonl' ? 'none' : '';
      }
    }
    if (grid) {
      grid.hidden = mode !== 'binary';
    }
    if (csvGridHost) {
      csvGridHost.hidden = mode !== 'csv';
    }
    if (jsonlRecordsHost) {
      jsonlRecordsHost.hidden = mode !== 'jsonl';
    }
    if (jsonlBar) {
      jsonlBar.hidden = mode !== 'jsonl';
    }
    syncEditorWrapKind();
  }

  function syncEditorWrapKind() {
    if (!editorWrap) {
      return;
    }
    editorWrap.classList.remove(
      'fleditor-editor-wrap--flatl',
      'fleditor-editor-wrap--text',
      'fleditor-editor-wrap--binary',
      'fleditor-editor-wrap--csv',
      'fleditor-editor-wrap--jsonl',
      'fleditor-editor-wrap--idle'
    );
    if (!hasOpenFile()) {
      editorWrap.classList.add('fleditor-editor-wrap--idle');
    } else if (editorViewMode === 'binary') {
      editorWrap.classList.add('fleditor-editor-wrap--binary');
    } else if (editorViewMode === 'csv') {
      editorWrap.classList.add('fleditor-editor-wrap--csv');
    } else if (editorViewMode === 'jsonl') {
      editorWrap.classList.add('fleditor-editor-wrap--jsonl');
    } else if (editorViewMode === 'flatl') {
      editorWrap.classList.add('fleditor-editor-wrap--flatl');
    } else {
      editorWrap.classList.add('fleditor-editor-wrap--text');
    }
  }

  function setBinaryPosFieldFromGrid(offset) {
    if (!binaryGoOffset) {
      return;
    }
    binaryGoOffset.value = String(offset);
  }

  function focusBinaryGridAppend() {
    if (!binaryBuffer) {
      return;
    }
    const page = G.appendSlotPageIndex(binaryBuffer.length);
    if (page !== binaryPage) {
      binaryPage = page;
      renderBinaryGrid();
      updateBinaryBarMeta();
      refreshBinaryDirty();
    }
    const grid = binaryHexGridEl();
    window.requestAnimationFrame(function () {
      if (grid && G.focusAppendCell(grid)) {
        setBinaryPosFieldFromGrid(binaryBuffer.length);
      }
    });
  }

  function focusBinaryGridOffset(offset) {
    if (!binaryBuffer || offset < 0) {
      return;
    }
    if (offset >= binaryBuffer.length) {
      if (offset === binaryBuffer.length) {
        focusBinaryGridAppend();
      }
      return;
    }
    const page = Math.floor(offset / H.BYTES_PER_PAGE);
    if (page !== binaryPage) {
      binaryPage = page;
      renderBinaryGrid();
      updateBinaryBarMeta();
      refreshBinaryDirty();
    }
    const grid = binaryHexGridEl();
    window.requestAnimationFrame(function () {
      if (grid && G.focusCellByOffset(grid, offset)) {
        setBinaryPosFieldFromGrid(offset);
      }
    });
  }

  function updateBinarySearchCountLabel() {
    if (!binarySearchCount) {
      return;
    }
    const n = binarySearchMatches.length;
    if (n === 0) {
      binarySearchCount.textContent = '0';
      return;
    }
    const pos = binarySearchMatchIndex >= 0 ? binarySearchMatchIndex + 1 : '—';
    binarySearchCount.textContent = pos + ' / ' + n;
  }

  function recomputeBinarySearchMatches() {
    if (!binaryBuffer || !binarySearchInput) {
      binarySearchMatches = [];
      binarySearchMatchIndex = -1;
      updateBinarySearchCountLabel();
      return;
    }
    const q = binarySearchInput.value.trim();
    if (!q) {
      binarySearchMatches = [];
      binarySearchMatchIndex = -1;
      updateBinarySearchCountLabel();
      return;
    }
    const pat = H.parseSearchPattern(binarySearchInput.value);
    if (!pat.ok) {
      binarySearchMatches = [];
      binarySearchMatchIndex = -1;
      updateBinarySearchCountLabel();
      return;
    }
    binarySearchMatches = H.findAllMatches(binaryBuffer, pat.bytes);
    binarySearchMatchIndex = binarySearchMatches.indexOf(binarySearchAnchor);
    updateBinarySearchCountLabel();
  }

  function scheduleBinaryGridFocusAfterRender() {
    const grid = binaryHexGridEl();
    if (!binaryGridFocusAfterRender || !grid || !binaryBuffer) {
      return;
    }
    const f = binaryGridFocusAfterRender;
    binaryGridFocusAfterRender = null;
    window.requestAnimationFrame(function () {
      if (f.type === 'append') {
        if (G.focusAppendCell(grid)) {
          setBinaryPosFieldFromGrid(binaryBuffer.length);
        }
        return;
      }
      if (G.focusCellByOffset(grid, f.off)) {
        setBinaryPosFieldFromGrid(f.off);
        return;
      }
      focusBinaryGridOffset(f.off);
    });
  }

  function afterBinaryShrink(focusOff) {
    setDirty(true);
    recomputeBinarySearchMatches();
    binaryGridFocusAfterRender =
      focusOff >= binaryBuffer.length ? { type: 'append' } : { type: 'offset', off: focusOff };
    const page =
      focusOff >= binaryBuffer.length
        ? G.appendSlotPageIndex(binaryBuffer.length)
        : Math.floor(focusOff / H.BYTES_PER_PAGE);
    if (page !== binaryPage) {
      binaryPage = page;
    }
    renderBinaryGrid();
    updateBinaryBarMeta();
    refreshBinaryDirty();
  }

  function renderBinaryGrid() {
    const grid = binaryHexGridEl();
    if (!grid || !binaryBuffer || !G) {
      return;
    }
    G.renderHexGrid(grid, binaryBuffer, binaryPage, {
      highlightOffset: binaryHighlightOffset >= 0 ? binaryHighlightOffset : undefined,
      savedBuffer: binarySavedSnapshot || undefined,
      onCellChange: function (offset, byte) {
        binaryBuffer[offset] = byte;
        setDirty(true);
        updateBinaryBarMeta();
      },
      onCellFocus: function (offset) {
        setBinaryPosFieldFromGrid(offset);
      },
      onAppendByte: function (byte) {
        const off = binaryBuffer.length;
        binaryBuffer = H.insertBytes(binaryBuffer, off, new Uint8Array([byte]));
        setDirty(true);
        recomputeBinarySearchMatches();
        binaryGridFocusAfterRender = { type: 'append' };
        const page = G.appendSlotPageIndex(binaryBuffer.length);
        if (page !== binaryPage) {
          binaryPage = page;
        }
        renderBinaryGrid();
        updateBinaryBarMeta();
        refreshBinaryDirty();
      },
      onDeleteByteAt: function (off) {
        if (!binaryBuffer || off < 0 || off >= binaryBuffer.length) {
          return;
        }
        binaryBuffer = H.deleteBytes(binaryBuffer, off, 1);
        afterBinaryShrink(off);
      },
      onBackspaceByteAt: function (off) {
        if (!binaryBuffer || binaryBuffer.length === 0) {
          return;
        }
        let delAt;
        let focusAt;
        if (off >= binaryBuffer.length) {
          delAt = binaryBuffer.length - 1;
          focusAt = delAt;
        } else if (off > 0) {
          delAt = off - 1;
          focusAt = delAt;
        } else {
          return;
        }
        binaryBuffer = H.deleteBytes(binaryBuffer, delAt, 1);
        afterBinaryShrink(focusAt);
      },
      onRequestFocusOffset: focusBinaryGridOffset,
      onRequestFocusAppend: focusBinaryGridAppend,
    });
    scheduleBinaryGridFocusAfterRender();
  }

  function showBinaryPage(pageIndex) {
    if (!binaryBuffer) {
      return;
    }
    const pages = H.pageCountForLength(binaryBuffer.length);
    let p = pageIndex;
    if (p < 0) {
      p = 0;
    }
    if (p >= pages) {
      p = pages - 1;
    }
    binaryPage = p;
    renderBinaryGrid();
    updateBinaryBarMeta();
    refreshBinaryDirty();
  }

  function updateBinaryBarMeta() {
    if (!binaryHexBar || editorViewMode !== 'binary') {
      if (binaryHexBar) {
        binaryHexBar.hidden = true;
      }
      return;
    }
    binaryHexBar.hidden = false;
    const n = binaryBuffer ? binaryBuffer.length : 0;
    const pages = H.pageCountForLength(n);
    const off = H.pageByteOffset(binaryPage);
    const onPage = H.bytesOnPage(n, binaryPage);
    if (binarySizeLabel) {
      binarySizeLabel.textContent = n + ' bytes';
    }
    if (binaryPageLabel) {
      binaryPageLabel.textContent =
        'Page ' +
        (binaryPage + 1) +
        '/' +
        pages +
        ' · bytes ' +
        off +
        '–' +
        (onPage > 0 ? off + onPage - 1 : off);
    }
    if (binaryParseLabel) {
      binaryParseLabel.textContent = dirty ? 'Modified' : 'Grid';
      binaryParseLabel.classList.remove('fleditor-binary-parse--err');
    }
    updateBinaryHelpBanner(n);
  }

  function isBinaryHelpDismissed() {
    try {
      return localStorage.getItem(BINARY_HELP_DISMISS_KEY) === '1';
    } catch (_e) {
      return false;
    }
  }

  function updateBinaryHelpBanner(byteLength) {
    const banner = document.getElementById('binaryHelpBanner');
    const helpEl = document.getElementById('binaryHelpLabel');
    if (!banner || !helpEl) {
      return;
    }
    if (editorViewMode !== 'binary') {
      banner.hidden = true;
      return;
    }
    if (isBinaryHelpDismissed()) {
      banner.hidden = true;
      return;
    }
    if (byteLength === 0) {
      helpEl.innerHTML =
        'File is <strong>empty</strong> (0 bytes). Click the <strong>+</strong> cell to append bytes, or use <strong>Size…</strong> / <strong>Insert…</strong>.';
    } else {
      helpEl.innerHTML =
        'Click a cell and type hex (overwrite, then auto-advance). At EOF use the <strong>+</strong> cell to append bytes. ' +
        'Clear a cell → <strong>00</strong> on blur. Modified bytes stay highlighted until Save.';
    }
    banner.hidden = false;
  }

  function enterBinaryEditorFromBytes(bytes) {
    leaveCsvEditor();
    leaveJsonlEditor();
    binaryBuffer = H.copyBytes(bytes);
    binarySavedSnapshot = H.copyBytes(bytes);
    binaryPage = 0;
    binarySearchAnchor = 0;
    binaryHighlightOffset = -1;
    editorViewMode = 'binary';
    if (binaryHexBar) {
      binaryHexBar.hidden = false;
    }
    setEditorSurfaceMode('binary');
    showBinaryPage(0);
    recomputeBinarySearchMatches();
    updateEditorHeader();
    updateEditorEmptyState();
    updateUndoRedoButtons();
  }

  function leaveBinaryEditor() {
    binaryBuffer = null;
    binarySavedSnapshot = null;
    binaryPage = 0;
    binaryHighlightOffset = -1;
    editorViewMode = 'flatl';
    setEditorSurfaceMode('text');
    if (binaryHexBar) {
      binaryHexBar.hidden = true;
    }
    const grid = binaryHexGridEl();
    if (grid) {
      grid.innerHTML = '';
    }
    const banner = document.getElementById('binaryHelpBanner');
    if (banner) {
      banner.hidden = true;
    }
    updateUndoRedoButtons();
  }

  function isCsvPath(path) {
    const low = String(path || '').toLowerCase();
    return low.endsWith('.csv') || low.endsWith('.tsv');
  }

  function isCsvSessionActive() {
    return csvSession != null && isCsvPath(csvSession.path);
  }

  function isJsonlPath(path) {
    return Jp.isJsonlPath(path);
  }

  function isJsonlSessionActive() {
    return jsonlSession != null && isJsonlPath(jsonlSession.path);
  }

  function leaveTextSession() {
    textSession = null;
  }

  function isTextFormatEditorActive() {
    if (!hasOpenFile() || editorViewMode !== 'plaintext') return false;
    const path = currentOpenPath();
    if (P.isFlatlProjectFile(path)) return false;
    if (isCsvSessionActive()) return false;
    if (isJsonlSessionActive()) return false;
    return textSession != null && textSession.path === path;
  }

  function textStoredProjectValue(logicalBody) {
    if (!textSession) return logicalBody || '';
    return Txt.wrapProjectText(logicalBody, textSession.encoding);
  }

  function textLogicalBodyFromCm() {
    if (!textSession) return cm ? cm.getValue() : '';
    return Txt.textFromCmNewlines(cm.getValue(), textSession.lineEnding);
  }

  function recomputeTextDirty() {
    if (!textSession) return;
    setDirty(textStoredProjectValue(textLogicalBodyFromCm()) !== textSession.savedProjectValue);
  }

  function enterTextFromProject(path, content) {
    leaveTextSession();
    const raw = typeof content === 'string' ? content : '';
    const savedProjectValue = raw;
    const encoding = Txt.encodingFromProjectContent(raw);
    const body = Txt.projectTextFromContent(raw);
    const lineEnding = Txt.detectLineEnding(body);
    textSession = {
      path: path,
      lineEnding: lineEnding,
      encoding: encoding,
      savedProjectValue: savedProjectValue,
    };
    const forCm = Txt.textToCmNewlines(body);
    cm.setValue(forCm);
    cm.clearHistory();
    recomputeTextDirty();
  }

  function syncCsvSelectExtendBtn() {
    if (!csvSelectExtendBtn) return;
    csvSelectExtendBtn.setAttribute('aria-pressed', csvSelectExtend ? 'true' : 'false');
    csvSelectExtendBtn.classList.toggle('fleditor-csv-header-btn--active', csvSelectExtend);
  }

  function leaveCsvEditor() {
    csvSession = null;
    csvSelectExtend = false;
    syncCsvSelectExtendBtn();
    if (csvSelectionStats) csvSelectionStats.textContent = '';
    csvSearchMatches = [];
    csvSearchMatchIndex = -1;
    csvSearchAnchor = { r: 0, c: 0 };
    if (csvSearchInput) csvSearchInput.value = '';
    if (csvSearchCount) csvSearchCount.textContent = '0';
    if (csvGoCell) csvGoCell.value = '';
    if (csvTableBar) csvTableBar.hidden = true;
    if (csvGridHost) {
      csvGridHost.innerHTML = '';
      csvGridHost.hidden = true;
    }
    if (csvHelpBanner) csvHelpBanner.hidden = true;
    if (csvViewToggleBtn) csvViewToggleBtn.hidden = true;
    syncEditorWrapKind();
  }

  function leaveJsonlEditor() {
    jsonlSession = null;
    jsonlSearchMatches = [];
    jsonlSearchMatchIndex = -1;
    jsonlFindMode = 'select';
    if (jsonlSearchInput) {
      jsonlSearchInput.value = '';
      jsonlSearchInput.removeAttribute('aria-invalid');
    }
    if (jsonlSearchCount) jsonlSearchCount.textContent = '0';
    clearJsonlAdvFilterError();
    syncJsonlFindModeUi();
    if (jsonlBar) jsonlBar.hidden = true;
    if (jsonlRecordsHost) {
      jsonlRecordsHost.hidden = true;
    }
    if (jsonlListHost) jsonlListHost.innerHTML = '';
    if (jsonlLockPanel) jsonlLockPanel.innerHTML = '';
    if (jsonlFreeTa) jsonlFreeTa.value = '';
    if (jsonlHelpBanner) jsonlHelpBanner.hidden = true;
    if (jsonlTooLargeOpenRecords) jsonlTooLargeOpenRecords.hidden = true;
    if (jsonlViewToggleBtn) jsonlViewToggleBtn.hidden = true;
    syncEditorWrapKind();
  }

  function showJsonlHelpBanner(kind, lineCount) {
    if (!jsonlHelpBanner || !jsonlHelpLabel) return;
    if (kind === 'none') {
      jsonlHelpBanner.hidden = true;
      if (jsonlTooLargeOpenRecords) jsonlTooLargeOpenRecords.hidden = true;
      return;
    }
    if (kind === 'too-large') {
      jsonlHelpLabel.textContent = Jp.tooLargeMessage(lineCount);
      if (jsonlTooLargeOpenRecords) jsonlTooLargeOpenRecords.hidden = false;
      jsonlHelpBanner.hidden = false;
      return;
    }
    jsonlHelpLabel.textContent = '';
    if (jsonlTooLargeOpenRecords) jsonlTooLargeOpenRecords.hidden = true;
    jsonlHelpBanner.hidden = true;
  }

  function updateJsonlToggleButton() {
    if (!jsonlViewToggleBtn) return;
    if (!isJsonlSessionActive()) {
      jsonlViewToggleBtn.hidden = true;
      return;
    }
    jsonlViewToggleBtn.hidden = false;
    if (editorViewMode === 'jsonl') {
      jsonlViewToggleBtn.textContent = 'Text';
      jsonlViewToggleBtn.title = 'Open text editor';
      jsonlViewToggleBtn.setAttribute('aria-label', 'Open text editor');
      jsonlViewToggleBtn.setAttribute('aria-pressed', 'true');
    } else {
      jsonlViewToggleBtn.textContent = 'Records';
      jsonlViewToggleBtn.title = 'Open records editor';
      jsonlViewToggleBtn.setAttribute('aria-label', 'Open records editor');
      jsonlViewToggleBtn.setAttribute('aria-pressed', 'false');
    }
  }

  function jsonlFreeDraftRaw() {
    if (!jsonlSession || jsonlSession.selected == null) return '';
    if (jsonlFreeTa && jsonlSession.panelMode === 'free') return jsonlFreeTa.value;
    return jsonlSession.draftText || '';
  }

  function jsonlLinesForSerialize() {
    if (!jsonlSession) return [];
    const lines = jsonlSession.lines.slice();
    if (
      editorViewMode === 'jsonl' &&
      jsonlSession.panelMode === 'free' &&
      jsonlSession.selected != null &&
      jsonlSession.draftDirty
    ) {
      lines[jsonlSession.selected] = Jp.storeLineFromFreeText(jsonlFreeDraftRaw());
    }
    return lines;
  }

  function jsonlSerializedNow() {
    if (!jsonlSession) return '';
    if (editorViewMode === 'jsonl') {
      return Jp.joinLines(jsonlLinesForSerialize(), jsonlSession.lineEnding);
    }
    return cm ? cm.getValue() : '';
  }

  function recomputeJsonlDirty() {
    if (!jsonlSession) return;
    const text = jsonlSerializedNow();
    setDirty(text !== jsonlSession.savedSerialized);
  }

  function clearJsonlAdvFilterError() {
    if (jsonlAdvFilterErr) {
      jsonlAdvFilterErr.hidden = true;
      jsonlAdvFilterErr.textContent = '';
    }
    if (jsonlSearchInput) jsonlSearchInput.removeAttribute('aria-invalid');
  }

  function setJsonlAdvFilterError(msg) {
    const text = msg || 'invalid query';
    if (jsonlAdvFilterErr) {
      jsonlAdvFilterErr.hidden = false;
      jsonlAdvFilterErr.textContent = text;
      jsonlAdvFilterErr.title = text;
    }
    if (jsonlSearchInput) jsonlSearchInput.setAttribute('aria-invalid', 'true');
  }

  /** True when list is narrowed to match set (Filter or Adv.Filter with non-empty input). */
  function jsonlListIsNarrowed() {
    if (jsonlFindMode !== 'filter' && jsonlFindMode !== 'advfilter') return false;
    return !!(jsonlSearchInput && jsonlSearchInput.value);
  }

  function jsonlListItemCount() {
    if (!jsonlSession) return 0;
    return jsonlListIsNarrowed() ? jsonlSearchMatches.length : jsonlSession.lines.length;
  }

  function jsonlPageIndexForLine(lineIndex) {
    if (jsonlListIsNarrowed()) {
      const mi = jsonlSearchMatches.indexOf(lineIndex);
      if (mi < 0) return 0;
      return Math.floor(mi / Jp.LINES_PER_PAGE);
    }
    return Math.floor(Math.max(0, lineIndex) / Jp.LINES_PER_PAGE);
  }

  function jsonlIndicesForCurrentPage() {
    if (!jsonlSession) return [];
    if (jsonlListIsNarrowed()) {
      const range = Jp.pageRange(jsonlSession.pageIndex, jsonlSearchMatches.length);
      return jsonlSearchMatches.slice(range.start, range.end);
    }
    const n = jsonlSession.lines.length;
    const range = Jp.pageRange(jsonlSession.pageIndex, n);
    const out = [];
    for (let i = range.start; i < range.end; i++) out.push(i);
    return out;
  }

  function syncJsonlFindModeUi() {
    if (jsonlFindModeBtn) {
      let label = 'Select';
      let title = 'Select mode: full list; Prev/Next jump matches. Click to cycle.';
      if (jsonlFindMode === 'filter') {
        label = 'Filter';
        title = 'Filter mode: list shows matching lines only. Click to cycle.';
      } else if (jsonlFindMode === 'advfilter') {
        label = 'Adv.Filter';
        title =
          'Adv.Filter: $.field = "x" | $.id <= 3 | $.a is null | PATH[] len = N | between N to N | has / IN / contains / type | and or not. Click to cycle.';
      }
      jsonlFindModeBtn.textContent = label;
      jsonlFindModeBtn.classList.toggle('fleditor-csv-header-btn--active', jsonlFindMode === 'advfilter');
      jsonlFindModeBtn.setAttribute('aria-pressed', jsonlFindMode === 'advfilter' ? 'true' : 'false');
      jsonlFindModeBtn.title = title;
    }
    if (jsonlSearchInput) {
      if (jsonlFindMode === 'advfilter') {
        jsonlSearchInput.placeholder = '$.field = "x"';
        jsonlSearchInput.setAttribute('aria-label', 'Advanced filter expression');
      } else if (jsonlFindMode === 'filter') {
        jsonlSearchInput.placeholder = 'text…';
        jsonlSearchInput.setAttribute('aria-label', 'Filter lines');
      } else {
        jsonlSearchInput.placeholder = 'text…';
        jsonlSearchInput.setAttribute('aria-label', 'Select matches');
      }
    }
  }

  function cycleJsonlFindMode() {
    if (jsonlFindMode === 'select') jsonlFindMode = 'filter';
    else if (jsonlFindMode === 'filter') jsonlFindMode = 'advfilter';
    else jsonlFindMode = 'select';
  }

  function applyJsonlFindModeToSelection() {
    if (!jsonlSession) return;
    recomputeJsonlSearchMatches();
    if (jsonlListIsNarrowed()) {
      if (jsonlSession.selected != null && jsonlSearchMatches.indexOf(jsonlSession.selected) >= 0) {
        jsonlSession.pageIndex = jsonlPageIndexForLine(jsonlSession.selected);
      } else if (jsonlSearchMatches.length) {
        jsonlSession.selected = jsonlSearchMatches[0];
        jsonlSession.pageIndex = 0;
        loadJsonlSelectedIntoPanel();
      } else {
        jsonlSession.pageIndex = 0;
      }
    } else if (jsonlSession.selected != null) {
      jsonlSession.pageIndex = jsonlPageIndexForLine(jsonlSession.selected);
    }
  }

  function updateJsonlBarMeta() {
    if (!jsonlSession || !jsonlPageLabel) return;
    const n = jsonlListItemCount();
    const narrowed = jsonlListIsNarrowed();
    if (n <= 0) {
      jsonlPageLabel.textContent = narrowed ? 'Found 0 of 0' : 'Lines 0 of 0';
      if (jsonlPageInput) jsonlPageInput.value = '1';
      if (jsonlPageTotal) jsonlPageTotal.textContent = '/ 1';
      ['jsonlPagePrev', 'jsonlPageNext'].forEach(function (id) {
        const button = document.getElementById(id);
        if (button) button.disabled = true;
      });
      return;
    }
    const range = Jp.pageRange(jsonlSession.pageIndex, n);
    if (narrowed) {
      jsonlPageLabel.textContent =
        'Found ' + (range.start + 1) + '\u2013' + range.end + ' of ' + n;
    } else {
      jsonlPageLabel.textContent =
        'Lines ' + (range.start + 1) + '\u2013' + range.end + ' of ' + n;
    }
    const pageCount = Jp.pageCount(n);
    const pageIndex = Math.max(0, Math.min(jsonlSession.pageIndex, pageCount - 1));
    jsonlSession.pageIndex = pageIndex;
    if (jsonlPageInput) jsonlPageInput.value = String(pageIndex + 1);
    if (jsonlPageTotal) jsonlPageTotal.textContent = '/ ' + pageCount;
    [
      ['jsonlPagePrev', pageIndex <= 0],
      ['jsonlPageNext', pageIndex >= pageCount - 1],
    ].forEach(function (entry) {
      const button = document.getElementById(entry[0]);
      if (button) button.disabled = entry[1];
    });
  }

  function syncJsonlModeButtons() {
    if (!jsonlSession) return;
    const mode = jsonlSession.panelMode;
    if (jsonlFreeBtn) jsonlFreeBtn.classList.toggle('is-on', mode === 'free');
    if (jsonlLockBtn) jsonlLockBtn.classList.toggle('is-on', mode === 'lock');
  }

  function ensureJsonlSelectionOnPage() {
    if (!jsonlSession) return;
    if (jsonlSession.lines.length <= 0) {
      jsonlSession.selected = null;
      jsonlSession.panelMode = 'none';
      return;
    }
    if (jsonlListIsNarrowed()) {
      if (!jsonlSearchMatches.length) return;
      const range = Jp.pageRange(jsonlSession.pageIndex, jsonlSearchMatches.length);
      const pageMatches = jsonlSearchMatches.slice(range.start, range.end);
      if (!pageMatches.length) return;
      if (jsonlSession.selected == null || pageMatches.indexOf(jsonlSession.selected) < 0) {
        jsonlSession.selected = pageMatches[0];
      }
      return;
    }
    const n = jsonlSession.lines.length;
    const range = Jp.pageRange(jsonlSession.pageIndex, n);
    if (jsonlSession.selected == null || jsonlSession.selected < range.start || jsonlSession.selected >= range.end) {
      jsonlSession.selected = range.start;
    }
  }

  function loadJsonlSelectedIntoPanel() {
    if (!jsonlSession) return;
    jsonlSession.expand = {};
    jsonlSession.draftDirty = false;
    if (jsonlSession.selected == null) {
      jsonlSession.panelMode = 'none';
      jsonlSession.lockValue = undefined;
      jsonlSession.draftText = '';
      return;
    }
    const line = jsonlSession.lines[jsonlSession.selected];
    const parsed = Jp.parseLine(line);
    if (parsed.ok) {
      jsonlSession.panelMode = 'lock';
      jsonlSession.lockValue = parsed.value;
      jsonlSession.draftText = Jp.prettyLine(parsed.value);
    } else {
      jsonlSession.panelMode = 'free';
      jsonlSession.lockValue = undefined;
      jsonlSession.draftText = line;
    }
  }

  function commitJsonlFreeDraftToLines(force) {
    if (!jsonlSession || jsonlSession.selected == null) return;
    if (jsonlSession.panelMode !== 'free') return;
    if (!force && !jsonlSession.draftDirty) return;
    const stored = Jp.storeLineFromFreeText(jsonlFreeDraftRaw());
    jsonlSession.lines[jsonlSession.selected] = stored;
    /* Keep Free textarea pretty if still valid; lines[] stays compact. */
    const parsed = Jp.parseLine(stored);
    jsonlSession.draftText = parsed.ok ? Jp.prettyLine(parsed.value) : stored;
    if (jsonlFreeTa && document.activeElement !== jsonlFreeTa) {
      jsonlFreeTa.value = jsonlSession.draftText;
    }
    jsonlSession.draftDirty = false;
  }

  function renderJsonlFreePanel() {
    if (!jsonlSession || !jsonlFreePanel || !jsonlFreeTa) return;
    if (jsonlSession.selected == null) {
      jsonlFreeHint.hidden = false;
      jsonlFreeHint.textContent = 'No line selected. Use + to add a line.';
      jsonlFreeErr.hidden = true;
      jsonlFreeTa.value = '';
      jsonlFreeTa.classList.remove('is-bad');
      return;
    }
    const text = jsonlSession.draftText;
    jsonlFreeTa.value = text;
    const parsed = Jp.parseLine(text);
    if (parsed.empty) {
      jsonlFreeHint.hidden = false;
      jsonlFreeHint.textContent = 'no json detected';
      jsonlFreeErr.hidden = true;
      jsonlFreeTa.classList.remove('is-bad');
    } else if (!parsed.ok) {
      jsonlFreeHint.hidden = true;
      jsonlFreeErr.hidden = false;
      jsonlFreeErr.textContent =
        parsed.error + (parsed.errorPos != null ? ' (position ' + parsed.errorPos + ')' : '');
      jsonlFreeTa.classList.add('is-bad');
      Ju.applyFreeErrorHighlight(jsonlFreeTa, parsed.errorPos);
    } else {
      jsonlFreeHint.hidden = true;
      jsonlFreeErr.hidden = true;
      jsonlFreeTa.classList.remove('is-bad');
    }
  }

  function runAfterJsonlDraftDecision(onContinue) {
    if (!jsonlSession || !jsonlSession.draftDirty) {
      onContinue();
      return;
    }
    if (!jsonlPendingDialog) {
      const dialog = document.createElement('dialog');
      dialog.className = 'fleditor-io-modal';
      dialog.setAttribute('aria-labelledby', 'jsonlPendingTitle');
      const form = document.createElement('div');
      form.className = 'fleditor-io-form';
      const title = document.createElement('h2');
      title.className = 'fleditor-io-title';
      title.id = 'jsonlPendingTitle';
      title.textContent = 'Pending line changes';
      const message = document.createElement('p');
      message.className = 'fleditor-io-hint';
      message.textContent = 'The selected line has unapplied changes. Apply them or revert them before continuing.';
      const actions = document.createElement('div');
      actions.className = 'fleditor-io-actions';
      const apply = document.createElement('button');
      apply.type = 'button';
      apply.className = 'fleditor-io-btn fleditor-io-btn--primary';
      apply.textContent = 'Apply';
      const revert = document.createElement('button');
      revert.type = 'button';
      revert.className = 'fleditor-io-btn';
      revert.textContent = 'Revert';
      const cancel = document.createElement('button');
      cancel.type = 'button';
      cancel.className = 'fleditor-io-btn';
      cancel.textContent = 'Cancel';
      actions.appendChild(apply);
      actions.appendChild(revert);
      actions.appendChild(cancel);
      form.appendChild(title);
      form.appendChild(message);
      form.appendChild(actions);
      dialog.appendChild(form);
      document.body.appendChild(dialog);
      apply.addEventListener('click', function () {
        dialog.close();
        if (!jsonlSession) return;
        commitJsonlFreeDraftToLines(true);
        renderJsonlRecords();
        recomputeJsonlDirty();
        const action = jsonlPendingAction;
        jsonlPendingAction = null;
        if (action) action();
      });
      revert.addEventListener('click', function () {
        dialog.close();
        if (!jsonlSession) return;
        loadJsonlSelectedIntoPanel();
        renderJsonlRecords();
        recomputeJsonlDirty();
        const action = jsonlPendingAction;
        jsonlPendingAction = null;
        if (action) action();
      });
      cancel.addEventListener('click', function () {
        dialog.close();
        jsonlPendingAction = null;
      });
      dialog.addEventListener('cancel', function (event) {
        event.preventDefault();
        dialog.close();
        jsonlPendingAction = null;
      });
      jsonlPendingDialog = dialog;
    }
    jsonlPendingAction = onContinue;
    jsonlPendingDialog.showModal();
  }

  function syncJsonlWordWrapUi() {
    if (jsonlWordWrapBtn) {
      jsonlWordWrapBtn.classList.toggle('fleditor-csv-header-btn--active', jsonlWordWrapEnabled);
      jsonlWordWrapBtn.setAttribute('aria-pressed', jsonlWordWrapEnabled ? 'true' : 'false');
    }
    if (jsonlLockPanel) jsonlLockPanel.classList.toggle('is-word-wrap', jsonlWordWrapEnabled);
    if (jsonlFreeTa) jsonlFreeTa.classList.toggle('is-word-wrap', jsonlWordWrapEnabled);
  }

  function renderJsonlLockPanel() {
    if (!jsonlSession || !jsonlLockPanel) return;
    jsonlLockPanel.textContent = '';
    if (jsonlSession.selected == null) {
      const p = document.createElement('p');
      p.className = 'fleditor-jsonl-hint';
      p.textContent = 'No line selected. Use + to add a line.';
      jsonlLockPanel.appendChild(p);
      return;
    }
    const parsed = Jp.parseLine(jsonlSession.lines[jsonlSession.selected]);
    if (!parsed.ok) {
      const p = document.createElement('p');
      p.className = 'fleditor-jsonl-err';
      p.textContent = 'Cannot lock this line. Switch to Free to edit.';
      jsonlLockPanel.appendChild(p);
      return;
    }
    jsonlSession.lockValue = parsed.value;
    syncJsonlWordWrapUi();
    const searchQuery =
      jsonlFindMode !== 'advfilter' && jsonlSearchInput ? jsonlSearchInput.value : '';
    if (searchQuery) {
      function expandMatchingBranches(value, path) {
        if (!value || typeof value !== 'object') return;
        let contains = false;
        try { contains = JSON.stringify(value).indexOf(searchQuery) >= 0; } catch (_e) {}
        if (!contains) return;
        jsonlSession.expand[Ju.pathKey(path)] = true;
        if (Array.isArray(value)) {
          value.forEach(function (child, index) {
            expandMatchingBranches(child, path.concat([String(index)]));
          });
        } else {
          Object.keys(value).forEach(function (key) {
            expandMatchingBranches(value[key], path.concat([key]));
          });
        }
      }
      expandMatchingBranches(parsed.value, ['$']);
    }
    Ju.renderLockTree(jsonlLockPanel, parsed.value, {
      expand: jsonlSession.expand,
      onToggle: function (path) {
        const k = Ju.pathKey(path);
        jsonlSession.expand[k] = !jsonlSession.expand[k];
        renderJsonlLockPanel();
      },
    });
    if (searchQuery) Ju.highlightText(jsonlLockPanel, searchQuery);
  }

  function renderJsonlDetail() {
    if (!jsonlSession) return;
    if (jsonlLineLabel) {
      jsonlLineLabel.textContent =
        jsonlSession.selected == null ? 'No line' : 'Line ' + (jsonlSession.selected + 1);
    }
    syncJsonlModeButtons();
    const mode = jsonlSession.panelMode;
    if (jsonlLockPanel) jsonlLockPanel.hidden = mode !== 'lock';
    if (jsonlFreePanel) jsonlFreePanel.hidden = mode !== 'free';
    if (mode === 'lock') renderJsonlLockPanel();
    else if (mode === 'free') renderJsonlFreePanel();
    else {
      if (jsonlLockPanel) {
        jsonlLockPanel.hidden = false;
        renderJsonlLockPanel();
      }
      if (jsonlFreePanel) jsonlFreePanel.hidden = true;
    }
  }

  function renderJsonlRecords() {
    if (!jsonlSession || !jsonlListHost) return;
    // Keep the list viewport stable when an operation rebuilds the rows.
    const previousListScroll = jsonlListHost.querySelector('.fleditor-jsonl-list-scroll');
    const previousScrollTop = previousListScroll ? previousListScroll.scrollTop : 0;
    recomputeJsonlSearchMatches();
    const pc = Jp.pageCount(Math.max(1, jsonlListItemCount()));
    if (jsonlSession.pageIndex >= pc) jsonlSession.pageIndex = Math.max(0, pc - 1);
    ensureJsonlSelectionOnPage();
    Ju.renderLineList(jsonlListHost, {
      lines: jsonlSession.lines,
      lineIndices: jsonlIndicesForCurrentPage(),
      selected: jsonlSession.selected,
      onSelect: function (index) {
        if (jsonlSession.selected === index) return;
        // Only an unapplied edit in the current Free draft needs a decision.
        // Structural list changes (add, duplicate, move, delete) are already
        // part of the JSONL document and must not trigger a discard warning.
        runAfterJsonlDraftDecision(function () {
          jsonlSession.selected = index;
          loadJsonlSelectedIntoPanel();
          renderJsonlRecords();
          recomputeJsonlDirty();
        });
      },
      onDelete: function (index) {
        confirmDiscardIfDirty(function () {
          const wasSel = jsonlSession.selected;
          jsonlSession.lines.splice(index, 1);
          if (!jsonlSession.lines.length) {
            jsonlSession.selected = null;
            jsonlSession.panelMode = 'none';
          } else if (wasSel === index) {
            jsonlSession.selected = Math.max(0, index - 1);
            loadJsonlSelectedIntoPanel();
          } else if (wasSel != null && wasSel > index) {
            jsonlSession.selected = wasSel - 1;
          }
          renderJsonlRecords();
          recomputeJsonlDirty();
        });
      },
      onAdd: function () {
        // Adding a line is a repeatable list operation: keep the current draft,
        // insert the new empty line, and do not prompt about unsaved changes.
        commitJsonlFreeDraftToLines(false);
        const at =
          jsonlSession.selected == null ? jsonlSession.lines.length : jsonlSession.selected + 1;
        jsonlSession.lines.splice(at, 0, '');
        jsonlSession.selected = at;
        recomputeJsonlSearchMatches();
        jsonlSession.pageIndex = jsonlPageIndexForLine(at);
        loadJsonlSelectedIntoPanel();
        renderJsonlRecords();
        recomputeJsonlDirty();
      },
      onDuplicate: function (index) {
        runAfterJsonlDraftDecision(function () {
          if (!jsonlSession || index < 0 || index >= jsonlSession.lines.length) return;
          const copy = jsonlSession.lines[index];
          const at = index + 1;
          jsonlSession.lines.splice(at, 0, copy);
          jsonlSession.selected = at;
          recomputeJsonlSearchMatches();
          jsonlSession.pageIndex = jsonlPageIndexForLine(at);
          loadJsonlSelectedIntoPanel();
          renderJsonlRecords();
          recomputeJsonlDirty();
        });
      },
      onMove: function (index, direction) {
        runAfterJsonlDraftDecision(function () {
          if (!jsonlSession) return;
          const target = index + direction;
          if (index < 0 || index >= jsonlSession.lines.length ||
              target < 0 || target >= jsonlSession.lines.length) return;
          const tmp = jsonlSession.lines[index];
          jsonlSession.lines[index] = jsonlSession.lines[target];
          jsonlSession.lines[target] = tmp;
          jsonlSession.selected = target;
          recomputeJsonlSearchMatches();
          jsonlSession.pageIndex = jsonlPageIndexForLine(target);
          loadJsonlSelectedIntoPanel();
          renderJsonlRecords();
          recomputeJsonlDirty();
        });
      },
    });
    const listScroll = jsonlListHost.querySelector('.fleditor-jsonl-list-scroll');
    if (listScroll) {
      listScroll.scrollTop = previousScrollTop;
      const selectedRow = listScroll.querySelector('.fleditor-jsonl-list-item--sel');
      if (selectedRow) {
        const listRect = listScroll.getBoundingClientRect();
        const rowRect = selectedRow.getBoundingClientRect();
        const rowTop = rowRect.top - listRect.top + listScroll.scrollTop;
        const rowBottom = rowRect.bottom - listRect.top + listScroll.scrollTop;
        const viewTop = listScroll.scrollTop;
        const viewBottom = viewTop + listScroll.clientHeight;
        if (rowTop < viewTop) listScroll.scrollTop = rowTop;
        else if (rowBottom > viewBottom) listScroll.scrollTop = rowBottom - listScroll.clientHeight;
      }
    }
    updateJsonlBarMeta();
    syncJsonlFindModeUi();
    renderJsonlDetail();
  }

  function setJsonlPanelMode(next) {
    if (!jsonlSession || jsonlSession.selected == null) return;
    if (next === 'free') {
      if (jsonlSession.panelMode === 'lock') {
        const parsed = Jp.parseLine(jsonlSession.lines[jsonlSession.selected]);
        jsonlSession.draftText = parsed.ok ? Jp.prettyLine(parsed.value) : jsonlSession.lines[jsonlSession.selected];
        jsonlSession.draftDirty = false;
      }
      jsonlSession.panelMode = 'free';
      renderJsonlDetail();
      return;
    }
    if (next === 'lock') {
      if (jsonlSession.panelMode === 'free' && jsonlFreeTa) {
        jsonlSession.draftText = jsonlFreeTa.value;
      }
      const text = jsonlSession.draftText;
      const parsed = Jp.parseLine(text);
      if (!parsed.ok) {
        jsonlSession.panelMode = 'free';
        jsonlSession.draftDirty = true;
        renderJsonlDetail();
        if (jsonlFreeErr) {
          jsonlFreeErr.hidden = false;
          jsonlFreeErr.textContent =
            (parsed.empty ? 'no json detected' : parsed.error || 'Invalid JSON') +
            ' — stay in Free until fixed.';
        }
        if (!parsed.empty) Ju.applyFreeErrorHighlight(jsonlFreeTa, parsed.errorPos);
        return;
      }
      jsonlSession.lines[jsonlSession.selected] = Jp.serializeLine(parsed.value);
      jsonlSession.lockValue = parsed.value;
      jsonlSession.draftText = Jp.prettyLine(parsed.value);
      jsonlSession.draftDirty = false;
      jsonlSession.expand = {};
      jsonlSession.panelMode = 'lock';
      renderJsonlRecords();
      recomputeJsonlDirty();
    }
  }

  function updateJsonlSearchCount() {
    if (!jsonlSearchCount) return;
    const n = jsonlSearchMatches.length;
    jsonlSearchCount.textContent = n
      ? (jsonlSearchMatchIndex >= 0 ? jsonlSearchMatchIndex + 1 : '\u2014') + ' / ' + n
      : '0';
  }

  function collectJsonlSubstringMatches(q) {
    const out = [];
    if (!jsonlSession || !q) return out;
    for (let i = 0; i < jsonlSession.lines.length; i++) {
      if (String(jsonlSession.lines[i]).indexOf(q) >= 0) out.push(i);
    }
    return out;
  }

  function collectJsonlAdvFilterMatches(q) {
    const out = [];
    if (!jsonlSession || !q) return { ok: true, indices: out };
    if (!Af || typeof Af.parse !== 'function' || typeof Af.eval !== 'function') {
      return { ok: false, error: 'Adv.Filter engine not loaded' };
    }
    const parsed = Af.parse(q);
    if (!parsed.ok) return { ok: false, error: parsed.error || 'invalid query', pos: parsed.pos };
    for (let i = 0; i < jsonlSession.lines.length; i++) {
      const pl = Jp.parseLine(jsonlSession.lines[i]);
      if (!pl.ok) continue;
      if (Af.eval(parsed.ast, pl.value)) out.push(i);
    }
    return { ok: true, indices: out };
  }

  function recomputeJsonlSearchMatches() {
    const previousLine = jsonlSession && jsonlSession.selected != null
      ? jsonlSession.selected : -1;
    jsonlSearchMatches = [];
    jsonlSearchMatchIndex = -1;
    if (!jsonlSession || !jsonlSearchInput) {
      clearJsonlAdvFilterError();
      updateJsonlSearchCount();
      return;
    }
    const q = jsonlSearchInput.value;
    if (!q) {
      clearJsonlAdvFilterError();
      updateJsonlSearchCount();
      return;
    }
    if (jsonlFindMode === 'advfilter') {
      const res = collectJsonlAdvFilterMatches(q);
      if (!res.ok) {
        setJsonlAdvFilterError(res.error);
        updateJsonlSearchCount();
        return;
      }
      clearJsonlAdvFilterError();
      jsonlSearchMatches = res.indices;
    } else {
      clearJsonlAdvFilterError();
      jsonlSearchMatches = collectJsonlSubstringMatches(q);
    }
    if (previousLine >= 0) jsonlSearchMatchIndex = jsonlSearchMatches.indexOf(previousLine);
    updateJsonlSearchCount();
  }

  function gotoJsonlSearchMatch(dir) {
    if (!jsonlSession || !jsonlSearchInput) return;
    const q = jsonlSearchInput.value;
    if (!q) return;
    // Rebuild matches in case the selected line was edited since the last search.
    const selected = jsonlSession.selected == null ? -1 : jsonlSession.selected;
    recomputeJsonlSearchMatches();
    if (!jsonlSearchMatches.length) {
      jsonlSearchMatchIndex = -1;
      updateJsonlSearchCount();
      return;
    }
    let idx = -1;
    if (dir > 0) {
      for (let i = 0; i < jsonlSearchMatches.length; i++) {
        if (jsonlSearchMatches[i] > selected) { idx = i; break; }
      }
      if (idx < 0) idx = 0;
    } else {
      for (let i = jsonlSearchMatches.length - 1; i >= 0; i--) {
        if (jsonlSearchMatches[i] < selected) { idx = i; break; }
      }
      if (idx < 0) idx = jsonlSearchMatches.length - 1;
    }
    jsonlSearchMatchIndex = idx;
    const lineIndex = jsonlSearchMatches[idx];
    jsonlSession.selected = lineIndex;
    jsonlSession.pageIndex = jsonlPageIndexForLine(lineIndex);
    loadJsonlSelectedIntoPanel();
    renderJsonlRecords();
    // Keep the active search result visible inside the JSONL line-list scroller.
    const selectedRow = jsonlListHost &&
      jsonlListHost.querySelector('.fleditor-jsonl-list-item--sel');
    if (selectedRow && typeof selectedRow.scrollIntoView === 'function') {
      selectedRow.scrollIntoView({ block: 'nearest', inline: 'nearest', behavior: 'smooth' });
    }
    updateJsonlSearchCount();
  }

  function enterJsonlRecordsMode() {
    if (!jsonlSession) return;
    editorViewMode = 'jsonl';
    setEditorSurfaceMode('jsonl');
    ensureJsonlSelectionOnPage();
    if (jsonlSession.selected != null && jsonlSession.panelMode === 'none') {
      loadJsonlSelectedIntoPanel();
    } else if (jsonlSession.selected != null && jsonlSession.lockValue === undefined && jsonlSession.panelMode !== 'free') {
      loadJsonlSelectedIntoPanel();
    }
    renderJsonlRecords();
    showJsonlHelpBanner('none');
    updateJsonlToggleButton();
    updateEditorHeader();
    updateEditorEmptyState();
    updateUndoRedoButtons();
  }

  function enterJsonlFromProject(path, content) {
    leaveJsonlEditor();
    leaveCsvEditor();
    const raw = typeof content === 'string' ? content : '';
    const lineEnding = Jp.detectLineEnding(raw);
    const lines = Jp.splitLines(raw);
    jsonlSession = {
      path: path,
      lines: lines,
      lineEnding: lineEnding,
      savedSerialized: raw,
      pageIndex: 0,
      selected: lines.length ? 0 : null,
      panelMode: 'none',
      lockValue: undefined,
      draftText: '',
      draftDirty: false,
      expand: {},
      recordsForced: false,
    };
    updateJsonlToggleButton();
    if (Jp.isTooLarge(lines.length)) {
      suppressChange = true;
      loadTextEditorForPath(path, raw);
      suppressChange = false;
      showJsonlHelpBanner('too-large', lines.length);
      updateEditorHeader();
      updateEditorEmptyState();
      updateUndoRedoButtons();
      return;
    }
    if (lines.length) loadJsonlSelectedIntoPanel();
    enterJsonlRecordsMode();
  }

  function saveJsonlEditorToProject() {
    if (!jsonlSession || !hasOpenFile()) return;
    const path = currentOpenPath();
    let text = '';
    if (editorViewMode === 'jsonl') {
      if (jsonlSession.panelMode === 'free' && jsonlSession.selected != null) {
        commitJsonlFreeDraftToLines(true);
      }
      text = Jp.joinLines(jsonlSession.lines, jsonlSession.lineEnding);
    } else if (cm) {
      text = cm.getValue();
      jsonlSession.lines = Jp.splitLines(text);
      jsonlSession.lineEnding = Jp.detectLineEnding(text);
    }
    project.files[path] = text;
    jsonlSession.savedSerialized = text;
  }

  function doToggleJsonlView() {
    if (!jsonlSession) return;
    if (editorViewMode === 'jsonl') {
      commitJsonlFreeDraftToLines(true);
      const text = Jp.joinLines(jsonlSession.lines, jsonlSession.lineEnding);
      suppressChange = true;
      loadTextEditorForPath(jsonlSession.path, text);
      suppressChange = false;
      if (jsonlBar) jsonlBar.hidden = true;
      showJsonlHelpBanner('none');
      recomputeJsonlDirty();
    } else {
      const raw = cm ? cm.getValue() : '';
      const lines = Jp.splitLines(raw);
      if (Jp.isTooLarge(lines.length) && !jsonlSession.recordsForced) {
        showAlert(Jp.tooLargeMessage(lines.length), 'Jsonl editor');
        return;
      }
      jsonlSession.lines = lines;
      jsonlSession.lineEnding = Jp.detectLineEnding(raw);
      jsonlSession.pageIndex = 0;
      jsonlSession.selected = lines.length ? 0 : null;
      jsonlSession.expand = {};
      if (lines.length) loadJsonlSelectedIntoPanel();
      else {
        jsonlSession.panelMode = 'none';
      }
      enterJsonlRecordsMode();
      recomputeJsonlDirty();
    }
    updateJsonlToggleButton();
    updateEditorHeader();
  }

  function toggleJsonlView() {
    if (!jsonlSession) return;
    confirmDiscardIfDirty(doToggleJsonlView);
  }

  function openJsonlRecordsDespiteSize() {
    if (!jsonlSession) return;
    confirmDiscardIfDirty(function () {
      if (editorViewMode === 'plaintext' && cm) {
        jsonlSession.lines = Jp.splitLines(cm.getValue());
        jsonlSession.lineEnding = Jp.detectLineEnding(cm.getValue());
      }
      jsonlSession.recordsForced = true;
      jsonlSession.pageIndex = 0;
      jsonlSession.selected = jsonlSession.lines.length ? 0 : null;
      if (jsonlSession.selected != null) loadJsonlSelectedIntoPanel();
      enterJsonlRecordsMode();
      recomputeJsonlDirty();
      updateJsonlToggleButton();
    });
  }

  function csvParseOptsFromSession() {
    if (!csvSession) return {};
    return {
      preferTab: csvSession.preferTab,
      delimiter: csvSession.autoDetectDelimiter ? undefined : csvSession.delimiter,
      autoDetect: !!csvSession.autoDetectDelimiter,
      quoteChar: csvSession.quoteChar,
    };
  }

  function csvLogicalTextNow() {
    if (!csvSession) return '';
    if (editorViewMode === 'csv') return csvSerializedNow();
    return cm ? cm.getValue() : '';
  }

  function csvStoredProjectValue(logicalText) {
    if (!csvSession) return '';
    return CsvP.wrapProjectCsv(logicalText, csvSession.encoding);
  }

  function csvSerializedNow() {
    if (!csvSession) return '';
    return CsvP.serializeCsv(
      csvSession.rows,
      csvSession.delimiter,
      csvSession.lineEnding,
      csvSession.quoteChar,
      !!csvSession.quoteAllFields
    );
  }

  function recomputeCsvDirty() {
    if (!csvSession) return;
    const logical = csvLogicalTextNow();
    setDirty(csvStoredProjectValue(logical) !== csvSession.savedProjectValue);
  }

  function snapshotCsvSavedRows() {
    if (!csvSession) return;
    csvSession.savedRows = JSON.parse(JSON.stringify(csvSession.rows));
  }

  function csvColCount() {
    if (!csvSession || !csvSession.rows.length) return 1;
    return csvSession.rows[0].length;
  }

  function setCsvPosFieldFromCell(r, c) {
    if (!csvGoCell) return;
    csvGoCell.value = r + 1 + ',' + (c + 1);
  }

  function updateCsvSearchCountLabel() {
    if (!csvSearchCount) return;
    const n = csvSearchMatches.length;
    if (!n) {
      csvSearchCount.textContent = '0';
      return;
    }
    const pos = csvSearchMatchIndex >= 0 ? csvSearchMatchIndex + 1 : '\u2014';
    csvSearchCount.textContent = pos + ' / ' + n;
  }

  function recomputeCsvSearchMatches() {
    if (!csvSession || !csvSearchInput) {
      csvSearchMatches = [];
      csvSearchMatchIndex = -1;
      updateCsvSearchCountLabel();
      return;
    }
    const q = csvSearchInput.value.trim();
    if (!q) {
      csvSearchMatches = [];
      csvSearchMatchIndex = -1;
      updateCsvSearchCountLabel();
      applyCsvSearchVisuals();
      return;
    }
    csvSearchMatches = CsvG.findCellMatches(csvSession.rows, q);
    csvSearchMatchIndex = CsvG.matchIndexForAnchor(
      csvSearchMatches,
      csvSearchAnchor.r,
      csvSearchAnchor.c,
      csvColCount()
    );
    updateCsvSearchCountLabel();
    applyCsvSearchVisuals();
  }

  function applyCsvSearchVisuals() {
    if (!csvGridHost || editorViewMode !== 'csv') return;
    CsvG.applySearchHighlights(csvGridHost, csvSearchMatches, csvSearchMatchIndex);
  }

  function csvGoToCell(r, c) {
    if (!csvSession || !csvGridHost) return;
    const cols = csvColCount();
    if (r < 0 || c < 0 || r >= csvSession.rows.length || c >= cols) return;
    csvSearchAnchor = { r: r, c: c };
    csvSearchMatchIndex = CsvG.matchIndexForAnchor(csvSearchMatches, r, c, cols);
    setCsvPosFieldFromCell(r, c);
    updateCsvSearchCountLabel();
    applyCsvSearchVisuals();
    CsvG.focusCell(csvGridHost, r, c);
    const inp = csvGridHost.querySelector(
      'input.fleditor-csv-grid-cell[data-row="' + r + '"][data-col="' + c + '"]'
    );
    if (inp && inp.scrollIntoView) inp.scrollIntoView({ block: 'nearest', inline: 'nearest' });
  }

  function csvSearchStep(direction) {
    if (!csvSession || !csvSearchInput) return;
    const q = csvSearchInput.value.trim();
    if (!q) {
      showAlert('Enter a search pattern', 'CSV editor');
      return;
    }
    csvSearchMatches = CsvG.findCellMatches(csvSession.rows, q);
    const list = csvSearchMatches;
    if (!list.length) {
      csvSearchMatchIndex = -1;
      updateCsvSearchCountLabel();
      applyCsvSearchVisuals();
      return;
    }
    const cols = csvColCount();
    const anchorIdx = CsvG.cellLinearIndex(csvSearchAnchor.r, csvSearchAnchor.c, cols);
    let idx = -1;
    if (direction === 'next') {
      for (let i = 0; i < list.length; i++) {
        const li = CsvG.cellLinearIndex(list[i].r, list[i].c, cols);
        if (li > anchorIdx) {
          idx = i;
          break;
        }
      }
      if (idx < 0) idx = 0;
    } else {
      for (let i = list.length - 1; i >= 0; i--) {
        const li = CsvG.cellLinearIndex(list[i].r, list[i].c, cols);
        if (li < anchorIdx) {
          idx = i;
          break;
        }
      }
      if (idx < 0) idx = list.length - 1;
    }
    csvSearchMatchIndex = idx;
    csvGoToCell(list[idx].r, list[idx].c);
  }

  function updateCsvSelectionStats() {
    if (!csvSelectionStats) return;
    if (!csvSession || editorViewMode !== 'csv') {
      csvSelectionStats.textContent = '';
      return;
    }
    csvSelectionStats.textContent = CsvG.formatSelectionSummary(
      csvSession.rows,
      csvSession.selAnchor,
      csvSession.selFocus
    );
  }

  function updateCsvBarMeta() {
    if (!csvSession || !csvTableSizeLabel) return;
    const t = CsvP.tableSize(csvSession.rows);
    csvTableSizeLabel.textContent = t.rows + ' \u00d7 ' + t.cols;
    updateCsvSelectionStats();
    if (csvHeaderRowBtn) {
      csvHeaderRowBtn.setAttribute('aria-pressed', csvSession.headerRow ? 'true' : 'false');
      csvHeaderRowBtn.classList.toggle('fleditor-csv-header-btn--active', !!csvSession.headerRow);
    }
  }

  function updateCsvToggleButton() {
    if (!csvViewToggleBtn) return;
    if (!isCsvSessionActive()) {
      csvViewToggleBtn.hidden = true;
      return;
    }
    csvViewToggleBtn.hidden = false;
    if (editorViewMode === 'csv') {
      csvViewToggleBtn.textContent = 'Text';
      csvViewToggleBtn.title = 'Open text editor';
      csvViewToggleBtn.setAttribute('aria-label', 'Open text editor');
      csvViewToggleBtn.setAttribute('aria-pressed', 'true');
    } else {
      csvViewToggleBtn.textContent = '\u25a6';
      csvViewToggleBtn.title = 'Open table editor';
      csvViewToggleBtn.setAttribute('aria-label', 'Open table editor');
      csvViewToggleBtn.setAttribute('aria-pressed', 'false');
    }
  }

  function showCsvHelpBanner(kind, rows) {
    if (!csvHelpBanner || !csvHelpLabel) return;
    if (kind === 'too-large' && rows) {
      csvHelpLabel.textContent = CsvP.tooLargeMessage(rows);
      if (csvTooLargeOpenTable) csvTooLargeOpenTable.hidden = false;
      csvHelpBanner.hidden = false;
      return;
    }
    if (kind === 'empty') {
      csvHelpLabel.textContent =
        'File is empty. Type in a cell or use + to grow the table, or Size\u2026.';
      if (csvTooLargeOpenTable) csvTooLargeOpenTable.hidden = true;
      csvHelpBanner.hidden = false;
      return;
    }
    csvHelpBanner.hidden = true;
  }

  function applyCsvSelectionVisuals() {
    if (!csvGridHost || !csvSession) return;
    CsvG.applySelectionHighlights(csvGridHost, csvSession.selAnchor, csvSession.selFocus);
    applyCsvAxisHighlights();
    updateCsvSelectionStats();
  }

  function csvSetSelectionRect(r0, c0, r1, c1) {
    if (!csvSession) return;
    csvSession.selAnchor = { r: r0, c: c0 };
    csvSession.selFocus = { r: r1, c: c1 };
    applyCsvSelectionVisuals();
  }

  function csvSelectRow(r, shift) {
    if (!csvSession) return;
    const lastCol = Math.max(0, csvColCount() - 1);
    if (shift && csvSession.selAnchor && csvSession.selFocus) {
      const b = CsvG.normalizeSelection(csvSession.selAnchor, csvSession.selFocus);
      const r0 = Math.min(b.r0, b.r1, r);
      const r1 = Math.max(b.r0, b.r1, r);
      csvSetSelectionRect(r0, 0, r1, lastCol);
    } else {
      csvSetSelectionRect(r, 0, r, lastCol);
    }
    csvGoToCell(r, 0);
  }

  function csvSelectCol(c, shift) {
    if (!csvSession) return;
    const lastRow = Math.max(0, csvSession.rows.length - 1);
    if (shift && csvSession.selAnchor && csvSession.selFocus) {
      const b = CsvG.normalizeSelection(csvSession.selAnchor, csvSession.selFocus);
      const c0 = Math.min(b.c0, b.c1, c);
      const c1 = Math.max(b.c0, b.c1, c);
      csvSetSelectionRect(0, c0, lastRow, c1);
    } else {
      csvSetSelectionRect(0, c, lastRow, c);
    }
    csvGoToCell(0, c);
  }

  function applyCsvAxisHighlights() {
    if (!csvGridHost || !csvSession) return;
    csvGridHost.querySelectorAll('.fleditor-csv-grid-axis').forEach(function (el) {
      el.classList.remove('fleditor-csv-grid-axis--active');
    });
    const b = CsvG.normalizeSelection(csvSession.selAnchor, csvSession.selFocus);
    if (!b) return;
    const cols = csvColCount();
    const rows = csvSession.rows.length;
    const fullRowSel = b.c0 === 0 && b.c1 >= cols - 1;
    const fullColSel = b.r0 === 0 && b.r1 >= rows - 1;
    if (fullRowSel) {
      for (let ri = b.r0; ri <= b.r1; ri++) {
        const el = csvGridHost.querySelector('[data-csv-row="' + ri + '"]');
        if (el) el.classList.add('fleditor-csv-grid-axis--active');
      }
    }
    if (fullColSel) {
      for (let ci = b.c0; ci <= b.c1; ci++) {
        const el = csvGridHost.querySelector('[data-csv-col="' + ci + '"]');
        if (el) el.classList.add('fleditor-csv-grid-axis--active');
      }
    }
  }

  function csvWriteClipboard(text) {
    if (navigator.clipboard && navigator.clipboard.writeText) {
      return navigator.clipboard.writeText(text).catch(function () {
        return csvWriteClipboardFallback(text);
      });
    }
    return csvWriteClipboardFallback(text);
  }

  function csvWriteClipboardFallback(text) {
    return new Promise(function (resolve, reject) {
      const ta = document.createElement('textarea');
      ta.value = text;
      ta.setAttribute('readonly', '');
      ta.style.position = 'fixed';
      ta.style.left = '-9999px';
      document.body.appendChild(ta);
      ta.select();
      let ok = false;
      try {
        ok = document.execCommand('copy');
      } catch (_e) {
        ok = false;
      }
      document.body.removeChild(ta);
      if (ok) resolve();
      else reject(new Error('copy failed'));
    });
  }

  function csvPasteAnchorCell() {
    if (!csvSession) return { r: 0, c: 0 };
    const b = CsvG.normalizeSelection(csvSession.selAnchor, csvSession.selFocus);
    if (b) return { r: b.r0, c: b.c0 };
    const f = csvSession.selFocus || { r: 0, c: 0 };
    return { r: f.r, c: f.c };
  }

  function csvCopySelection() {
    if (!csvSession) return;
    const text = CsvG.copySelectionForClipboard(
      csvSession.rows,
      csvSession.selAnchor,
      csvSession.selFocus,
      csvSession.delimiter,
      csvSession.lineEnding,
      csvSession.quoteChar,
      csvSession.quoteAllFields
    );
    void csvWriteClipboard(text).catch(function () {
      void showAlert('Could not copy to clipboard', 'CSV editor');
    });
  }

  async function csvApplyPasteBlock(r, c, text) {
    if (!csvSession || !text) return;
    const block = CsvP.parseClipboardGrid(text, {
      preferTab: csvSession.preferTab,
      delimiter: csvSession.autoDetectDelimiter ? undefined : csvSession.delimiter,
      quoteChar: csvSession.quoteChar,
    });
    if (!block.length) return;
    let maxW = 0;
    block.forEach(function (row) {
      if (row.length > maxW) maxW = row.length;
    });
    const needRows = r + block.length;
    const needCols = c + maxW;
    const curCols = sessColCount(csvSession.rows);
    let rows = csvSession.rows;
    if (needRows > rows.length || needCols > curCols) {
      rows = CsvP.resizeGrid(
        rows,
        Math.max(rows.length, needRows),
        Math.max(curCols, needCols)
      );
    }
    for (let pr = 0; pr < block.length; pr++) {
      const src = block[pr];
      for (let pc = 0; pc < src.length; pc++) {
        if (!rows[r + pr]) rows[r + pr] = [];
        rows[r + pr][c + pc] = src[pc];
      }
    }
    if (CsvP.isTooLarge(rows)) {
      await showAlert(CsvP.tooLargeMessage(rows), 'CSV editor');
      return;
    }
    csvSession.rows = rows;
    csvSession.selAnchor = { r: r, c: c };
    csvSession.selFocus = {
      r: r + block.length - 1,
      c: c + Math.max(0, maxW - 1),
    };
    renderCsvGrid();
    recomputeCsvDirty();
    csvGoToCell(csvSession.selFocus.r, csvSession.selFocus.c);
  }

  function showCsvPasteModal() {
    return new Promise(function (resolve) {
      if (!csvPasteModal || !csvPasteModalInput) {
        resolve(null);
        return;
      }
      csvPasteModalInput.value = '';
      csvPasteResolve = resolve;
      csvPasteModal.showModal();
      window.setTimeout(function () {
        csvPasteModalInput.focus();
      }, 0);
    });
  }

  let csvPasteResolve = null;

  function initCsvPasteModal() {
    if (!csvPasteModal || !csvPasteModalForm || !csvPasteModalInput) return;
    csvPasteModalForm.addEventListener('submit', function (e) {
      e.preventDefault();
      const value = csvPasteModalInput.value;
      csvPasteModal.close();
      const resolve = csvPasteResolve;
      csvPasteResolve = null;
      if (resolve) resolve(value);
    });
    if (csvPasteModalCancel) {
      csvPasteModalCancel.addEventListener('click', function () {
        csvPasteModal.close();
        const resolve = csvPasteResolve;
        csvPasteResolve = null;
        if (resolve) resolve(null);
      });
    }
    csvPasteModal.addEventListener('cancel', function (e) {
      e.preventDefault();
      csvPasteModal.close();
      const resolve = csvPasteResolve;
      csvPasteResolve = null;
      if (resolve) resolve(null);
    });
  }

  async function csvPasteAt(r, c) {
    if (!csvSession) return;
    let text = '';
    if (navigator.clipboard && navigator.clipboard.readText) {
      try {
        text = await navigator.clipboard.readText();
      } catch (_e) {
        text = '';
      }
    }
    if (!text) {
      const manual = await showCsvPasteModal();
      if (manual == null || manual === '') return;
      text = manual;
    }
    await csvApplyPasteBlock(r, c, text);
  }

  async function csvPasteFromBar() {
    if (!csvSession) return;
    const anchor = csvPasteAnchorCell();
    await csvPasteAt(anchor.r, anchor.c);
  }

  function sessColCount(rows) {
    return rows[0] ? rows[0].length : 1;
  }

  function renderCsvGrid() {
    if (!csvSession || !csvGridHost) return;
    const sess = csvSession;
    CsvG.renderGrid(csvGridHost, sess.rows, sess.savedRows, {
      headerRow: sess.headerRow,
      getSelection: function () {
        return { anchor: sess.selAnchor, focus: sess.selFocus };
      },
      isMultiCellSelection: function () {
        return CsvG.isMultiCellSelection(sess.selAnchor, sess.selFocus);
      },
      isSelectExtend: function () {
        return csvSelectExtend;
      },
      onCellSelect: function (r, c) {
        sess.selAnchor = { r: r, c: c };
        sess.selFocus = { r: r, c: c };
        applyCsvSelectionVisuals();
      },
      onCellExtendSelect: function (r, c) {
        if (!sess.selAnchor) sess.selAnchor = { r: r, c: c };
        sess.selFocus = { r: r, c: c };
        applyCsvSelectionVisuals();
      },
      onCopy: function () {
        csvCopySelection();
      },
      onPaste: function (r, c) {
        void csvPasteAt(r, c);
      },
      onPasteText: function (r, c, text) {
        void csvApplyPasteBlock(r, c, text);
      },
      onRowHeaderSelect: function (r, shift) {
        csvSelectRow(r, shift);
      },
      onColHeaderSelect: function (c, shift) {
        csvSelectCol(c, shift);
      },
      onCellChange: function (r, c, val) {
        if (!sess.rows[r]) sess.rows[r] = [];
        sess.rows[r][c] = val;
        recomputeCsvDirty();
        updateCsvSelectionStats();
        if (csvSearchInput && csvSearchInput.value.trim()) recomputeCsvSearchMatches();
      },
      onGrowRow: function () {
        const cols = sess.rows[0] ? sess.rows[0].length : 1;
        const line = [];
        for (let i = 0; i < cols; i++) line.push('');
        sess.rows.push(line);
        if (CsvP.isTooLarge(sess.rows)) {
          showAlert(CsvP.tooLargeMessage(sess.rows), 'CSV editor');
          sess.rows.pop();
          return;
        }
        renderCsvGrid();
        updateCsvBarMeta();
        recomputeCsvDirty();
      },
      onCellFocus: function (r, c) {
        csvSearchAnchor = { r: r, c: c };
        setCsvPosFieldFromCell(r, c);
        if (csvSearchInput && csvSearchInput.value.trim()) {
          csvSearchMatchIndex = CsvG.matchIndexForAnchor(csvSearchMatches, r, c, csvColCount());
          updateCsvSearchCountLabel();
          applyCsvSearchVisuals();
        }
      },
      onGrowCol: function () {
        sess.rows.forEach(function (row) {
          row.push('');
        });
        if (CsvP.isTooLarge(sess.rows)) {
          showAlert(CsvP.tooLargeMessage(sess.rows), 'CSV editor');
          sess.rows.forEach(function (row) {
            row.pop();
          });
          return;
        }
        renderCsvGrid();
        updateCsvBarMeta();
        recomputeCsvDirty();
      },
    });
    updateCsvBarMeta();
    recomputeCsvSearchMatches();
    if (csvSession.rows.length) setCsvPosFieldFromCell(0, 0);
  }

  function enterCsvTableMode() {
    if (!csvSession) return;
    editorViewMode = 'csv';
    if (csvTableBar) csvTableBar.hidden = false;
    setEditorSurfaceMode('csv');
    renderCsvGrid();
    if (CsvP.isGridEmpty(csvSession.rows)) {
      showCsvHelpBanner('empty');
    } else {
      showCsvHelpBanner('none');
    }
    updateCsvToggleButton();
    updateEditorHeader();
    updateEditorEmptyState();
    updateUndoRedoButtons();
  }

  function enterCsvFromProject(path, content) {
    leaveCsvEditor();
    leaveJsonlEditor();
    const preferTab = path.toLowerCase().endsWith('.tsv');
    const raw = typeof content === 'string' ? content : '';
    const savedProjectValue = raw;
    const encoding = CsvP.encodingFromProjectContent(raw);
    const text = CsvP.projectTextFromContent(raw);
    const parsed = CsvP.parseFile(text, { preferTab: preferTab, autoDetect: true, quoteChar: '"' });
    csvSession = {
      path: path,
      rows: parsed.rows,
      savedRows: JSON.parse(JSON.stringify(parsed.rows)),
      delimiter: parsed.delimiter,
      lineEnding: parsed.lineEnding,
      quoteChar: parsed.quoteChar || '"',
      quoteAllFields: false,
      autoDetectDelimiter: true,
      encoding: encoding,
      preferTab: preferTab,
      savedSerialized: text,
      savedProjectValue: savedProjectValue,
      headerRow: false,
      gridForced: false,
      selAnchor: { r: 0, c: 0 },
      selFocus: { r: 0, c: 0 },
    };
    const tooLarge = CsvP.isTooLarge(parsed.rows);
    updateCsvToggleButton();
    if (tooLarge) {
      suppressChange = true;
      loadTextEditorForPath(path, text);
      suppressChange = false;
      showCsvHelpBanner('too-large', parsed.rows);
      updateEditorHeader();
      updateEditorEmptyState();
      updateUndoRedoButtons();
      return;
    }
    enterCsvTableMode();
    if (parsed.empty) showCsvHelpBanner('empty');
  }

  function saveCsvEditorToProject() {
    if (!csvSession || !hasOpenFile()) return;
    const path = currentOpenPath();
    let text = '';
    if (editorViewMode === 'csv') {
      text = csvSerializedNow();
    } else if (cm) {
      text = cm.getValue();
    }
    const stored = csvStoredProjectValue(text);
    project.files[path] = stored;
    csvSession.savedSerialized = text;
    csvSession.savedProjectValue = stored;
    if (editorViewMode === 'csv') {
      const reparsed = CsvP.parseFile(text, csvParseOptsFromSession());
      csvSession.rows = reparsed.rows;
      csvSession.quoteChar = reparsed.quoteChar || csvSession.quoteChar;
      snapshotCsvSavedRows();
    }
  }

  function applyCsvDelimiterFromUi(val) {
    if (!csvSession) return;
    const d = val === 'tab' ? '\t' : val;
    csvSession.autoDetectDelimiter = false;
    csvSession.delimiter = d;
    recomputeCsvDirty();
  }

  function applyCsvQuoteFromUi(val) {
    if (!csvSession) return;
    csvSession.quoteChar = val === "'" ? "'" : '"';
    recomputeCsvDirty();
  }

  function applyCsvEncoding(enc) {
    if (!csvSession) return;
    csvSession.encoding = CsvP.normalizeEncoding(enc);
    recomputeCsvDirty();
  }

  function syncCsvFormatModalFromSession() {
    if (!csvSession) return;
    if (csvFormatDelimiterSelect) {
      const d = csvSession.delimiter;
      csvFormatDelimiterSelect.value = d === '\t' ? 'tab' : d;
    }
    if (csvFormatQuoteSelect) {
      const q = csvSession.quoteChar || '"';
      csvFormatQuoteSelect.value = q === "'" ? "'" : '"';
    }
    if (csvFormatLineEndingSelect) {
      csvFormatLineEndingSelect.value = Txt.lineEndingKeyFromValue(
        csvSession.lineEnding || '\n'
      );
    }
    if (csvFormatEncodingSelect) {
      const enc = CsvP.normalizeEncoding(csvSession.encoding);
      csvFormatEncodingSelect.value =
        CsvP.ENCODINGS.indexOf(enc) >= 0 ? enc : 'utf-8';
    }
    if (csvFormatAutoDelimiterBtn) {
      const on = !!csvSession.autoDetectDelimiter;
      csvFormatAutoDelimiterBtn.setAttribute('aria-pressed', on ? 'true' : 'false');
      csvFormatAutoDelimiterBtn.classList.toggle('fleditor-csv-header-btn--active', on);
    }
    if (csvFormatDelimiterSelect) {
      csvFormatDelimiterSelect.disabled = !!csvSession.autoDetectDelimiter;
    }
    if (csvFormatQuoteAllBtn) {
      const on = !!csvSession.quoteAllFields;
      csvFormatQuoteAllBtn.setAttribute('aria-pressed', on ? 'true' : 'false');
      csvFormatQuoteAllBtn.classList.toggle('fleditor-csv-header-btn--active', on);
    }
  }

  function applyCsvLineEndingFromUi(key) {
    if (!csvSession) return;
    csvSession.lineEnding = Txt.lineEndingFromKey(key);
    recomputeCsvDirty();
  }

  function applyCsvFormatFromModal() {
    if (!csvSession) return;
    if (csvFormatQuoteSelect) {
      applyCsvQuoteFromUi(csvFormatQuoteSelect.value);
    }
    const autoOn =
      csvFormatAutoDelimiterBtn &&
      csvFormatAutoDelimiterBtn.getAttribute('aria-pressed') === 'true';
    if (autoOn) {
      csvSession.autoDetectDelimiter = true;
      const body = csvLogicalTextNow();
      const parsed = CsvP.parseFile(body, csvParseOptsFromSession());
      csvSession.delimiter = parsed.delimiter;
    } else if (csvFormatDelimiterSelect) {
      applyCsvDelimiterFromUi(csvFormatDelimiterSelect.value);
    }
    if (csvFormatLineEndingSelect) {
      applyCsvLineEndingFromUi(csvFormatLineEndingSelect.value);
    }
    if (csvFormatEncodingSelect) {
      applyCsvEncoding(csvFormatEncodingSelect.value);
    }
    if (csvFormatQuoteAllBtn) {
      csvSession.quoteAllFields =
        csvFormatQuoteAllBtn.getAttribute('aria-pressed') === 'true';
    }
    recomputeCsvDirty();
  }

  function syncTextFormatModalFromSession() {
    if (!textSession) return;
    if (textFormatLineEndingSelect) {
      textFormatLineEndingSelect.value = Txt.lineEndingKeyFromValue(textSession.lineEnding);
    }
    if (textFormatEncodingSelect) {
      const enc = Txt.normalizeEncoding(textSession.encoding);
      const encs = Txt.ENCODINGS();
      textFormatEncodingSelect.value = encs.indexOf(enc) >= 0 ? enc : 'utf-8';
    }
  }

  function applyTextFormatFromModal() {
    if (!textSession) return;
    if (textFormatLineEndingSelect) {
      textSession.lineEnding = Txt.lineEndingFromKey(textFormatLineEndingSelect.value);
    }
    if (textFormatEncodingSelect) {
      textSession.encoding = Txt.normalizeEncoding(textFormatEncodingSelect.value);
    }
    recomputeTextDirty();
  }

  function openTextFormatDialog() {
    if (!textSession || !textFormatModal) return;
    syncTextFormatModalFromSession();
    textFormatModal.showModal();
    if (textFormatLineEndingSelect) textFormatLineEndingSelect.focus();
  }

  function openCsvFormatDialog() {
    if (!csvSession || !csvFormatModal) return;
    syncCsvFormatModalFromSession();
    csvFormatModal.showModal();
    if (csvFormatDelimiterSelect) {
      csvFormatDelimiterSelect.focus();
    }
  }

  function openCsvTableSizeDialog() {
    if (!csvSession || !csvTableSizeModal || !csvTableSizeRowsInput || !csvTableSizeColsInput) return;
    const t = CsvP.tableSize(csvSession.rows);
    csvTableSizeRowsInput.value = String(t.rows);
    csvTableSizeColsInput.value = String(t.cols);
    csvTableSizeModal.showModal();
    csvTableSizeRowsInput.focus();
    csvTableSizeRowsInput.select();
  }

  async function applyCsvTableSizeFromInputs() {
    if (!csvSession || editorViewMode !== 'csv') return false;
    const t = CsvP.tableSize(csvSession.rows);
    const r = Math.max(1, parseInt(csvTableSizeRowsInput.value, 10) || 1);
    const c = Math.max(1, parseInt(csvTableSizeColsInput.value, 10) || 1);
    if (r > CsvP.MAX_ROWS || c > CsvP.MAX_COLS) {
      await showAlert('Too large (' + r + ' rows, ' + c + ' columns). Open as text.', 'CSV editor');
      return false;
    }
    const shrunk = r < t.rows || c < t.cols;
    let hasData = false;
    if (shrunk) {
      for (let y = r; y < csvSession.rows.length && !hasData; y++) {
        for (let x = 0; x < (csvSession.rows[y] || []).length; x++) {
          if (csvSession.rows[y][x]) hasData = true;
        }
      }
      for (let y = 0; y < Math.min(r, csvSession.rows.length) && !hasData; y++) {
        for (let x = c; x < (csvSession.rows[y] || []).length; x++) {
          if (csvSession.rows[y][x]) hasData = true;
        }
      }
    }
    if (hasData) {
      const ok = await showPrompt({
        title: 'Shrink table',
        message: 'Shrink will delete cells. Type yes to continue:',
        defaultValue: '',
      });
      if (ok !== 'yes') return false;
    }
    csvSession.rows = CsvP.resizeGrid(csvSession.rows, r, c);
    renderCsvGrid();
    recomputeCsvDirty();
    return true;
  }

  function doToggleCsvView() {
    if (!csvSession) return;
    if (editorViewMode === 'csv') {
      const text = csvSerializedNow();
      suppressChange = true;
      loadTextEditorForPath(csvSession.path, text);
      suppressChange = false;
      if (csvTableBar) csvTableBar.hidden = true;
      showCsvHelpBanner('none');
      recomputeCsvDirty();
    } else {
      const raw = cm ? cm.getValue() : '';
      const parsed = CsvP.parseFile(raw, csvParseOptsFromSession());
      if (CsvP.isTooLarge(parsed.rows) && !csvSession.gridForced) {
        showAlert(CsvP.tooLargeMessage(parsed.rows), 'CSV editor');
        return;
      }
      csvSession.rows = CsvP.ensureMinGrid(parsed.rows);
      csvSession.delimiter = parsed.delimiter;
      csvSession.lineEnding = parsed.lineEnding;
      enterCsvTableMode();
      recomputeCsvDirty();
    }
    updateCsvToggleButton();
    updateEditorHeader();
  }

  function toggleCsvView() {
    if (!csvSession) return;
    confirmDiscardIfDirty(doToggleCsvView);
  }

  function openCsvTableDespiteSize() {
    if (!csvSession) return;
    confirmDiscardIfDirty(function () {
      if (editorViewMode === 'plaintext' && cm) {
        const parsed = CsvP.parseFile(cm.getValue(), csvParseOptsFromSession());
        csvSession.rows = CsvP.ensureMinGrid(parsed.rows);
      }
      csvSession.gridForced = true;
      enterCsvTableMode();
      recomputeCsvDirty();
      updateCsvToggleButton();
    });
  }

  function saveBinaryEditorToProject() {
    const path = currentOpenPath();
    project.files[path] = P.bytesToProjectValueBinary(binaryBuffer);
    binarySavedSnapshot = H.copyBytes(binaryBuffer);
    return true;
  }

  function runEntryPath() {
    const open = currentOpenPath();
    if (open && P.isFlatlProjectFile(open)) {
      return open;
    }
    const paths = P.listFilePaths(project);
    if (paths.includes(P.DEFAULT_MAIN)) {
      return P.DEFAULT_MAIN;
    }
    for (let i = 0; i < paths.length; i++) {
      if (P.isFlatlProjectFile(paths[i])) {
        return paths[i];
      }
    }
    return open || P.DEFAULT_MAIN;
  }

  function loadTextEditorForPath(norm, content) {
    editorViewMode = P.isFlatlProjectFile(norm) ? 'flatl' : 'plaintext';
    setEditorSurfaceMode('text');
    cm.setOption('mode', editorViewMode === 'flatl' ? 'flatl' : 'text/plain');
    if (editorViewMode === 'flatl') {
      leaveTextSession();
      cm.setValue(typeof content === 'string' ? content : '');
      cm.clearHistory();
    } else if (isCsvSessionActive() && isCsvPath(norm)) {
      leaveTextSession();
      cm.setValue(typeof content === 'string' ? content : '');
      cm.clearHistory();
    } else if (isJsonlSessionActive() && isJsonlPath(norm)) {
      leaveTextSession();
      cm.setValue(typeof content === 'string' ? content : '');
      cm.clearHistory();
    } else {
      enterTextFromProject(norm, typeof content === 'string' ? content : '');
    }
    const wrap = cm.getWrapperElement();
    if (wrap) {
      wrap.style.display = '';
      wrap.style.visibility = 'visible';
    }
  }

  function updateEditorHeader() {
    if (editorKindLabel) {
      if (!hasOpenFile()) {
        editorKindLabel.textContent = 'Editor';
      } else if (editorViewMode === 'binary') {
        editorKindLabel.textContent = 'Hex editor';
      } else if (editorViewMode === 'csv') {
        editorKindLabel.textContent = 'CSV editor';
      } else if (editorViewMode === 'jsonl') {
        editorKindLabel.textContent = 'Jsonl editor';
      } else if (editorViewMode === 'flatl') {
        editorKindLabel.textContent = 'Fl editor';
      } else if (isCsvSessionActive()) {
        editorKindLabel.textContent = 'CSV editor (text)';
      } else if (isJsonlSessionActive()) {
        editorKindLabel.textContent = 'Jsonl editor (text)';
      } else {
        editorKindLabel.textContent = 'Text editor';
      }
    }
    if (codeMapBtn) {
      const showCodeMap = hasOpenFile() && editorViewMode === 'flatl';
      codeMapBtn.hidden = !showCodeMap;
      codeMapBtn.disabled = !showCodeMap;
    }
    if (textFormatBtn) {
      const showTextFormat = isTextFormatEditorActive();
      textFormatBtn.hidden = !showTextFormat;
    }
    if (!editorPathLabel) {
      return;
    }
    if (!hasOpenFile()) {
      editorPathLabel.textContent = 'No file open';
      return;
    }
    const path = currentOpenPath();
    const prefix = dirty ? '(not saved) ' : '';
    editorPathLabel.textContent = prefix + path;
  }

  function updateEditorEmptyState() {
    const noFiles = P.listFilePaths(project).length === 0;
    if (editorEmptyOverlay) {
      editorEmptyOverlay.hidden = !noFiles;
    }
    if (cm) {
      const hideEditor = noFiles || !hasOpenFile();
      cm.setOption('readOnly', hideEditor);
      const wrap = cm.getWrapperElement();
      if (wrap && editorViewMode !== 'binary') {
        wrap.style.visibility = hideEditor ? 'hidden' : 'visible';
        wrap.style.display = hideEditor ? 'none' : '';
      }
    }
    const grid = binaryHexGridEl();
    if (grid && editorViewMode === 'binary') {
      grid.hidden = noFiles || !hasOpenFile();
    }
    if (csvGridHost && editorViewMode === 'csv') {
      csvGridHost.hidden = noFiles || !hasOpenFile();
    }
    if (jsonlRecordsHost && editorViewMode === 'jsonl') {
      jsonlRecordsHost.hidden = noFiles || !hasOpenFile();
    }
    updateCsvToggleButton();
    updateJsonlToggleButton();
    updateRunSaveButtons();
  }

  function updateRunSaveButtons() {
    const open = hasOpenFile();
    runBtn.disabled = !running && !open;
    runBtn.textContent = running ? 'Stop' : 'Run';
    runBtn.title = running ? 'Stop execution' : 'Run';
    if (fbDumpBtn) {
      const flOpen = open && editorViewMode === 'flatl' && /\.fl$/i.test(currentOpenPath());
      fbDumpBtn.hidden = !flOpen;
      fbDumpBtn.disabled = !flOpen || running || fbDumping;
    }
    saveBtn.disabled = !open || !dirty;
  }

  function setDirty(value) {
    dirty = value;
    if (dirtyBadge) {
      dirtyBadge.hidden = true;
    }
    updateEditorHeader();
    renderFileTree();
    updateRunSaveButtons();
    updateFbViewerConnection();
  }

  function flushEditorToProject() {
    if (!hasOpenFile()) {
      return;
    }
    const path = currentOpenPath();
    if (editorViewMode === 'binary') {
      saveBinaryEditorToProject();
    } else if (isCsvSessionActive()) {
      saveCsvEditorToProject();
    } else if (isJsonlSessionActive()) {
      saveJsonlEditorToProject();
    } else if (textSession && textSession.path === path) {
      const stored = textStoredProjectValue(textLogicalBodyFromCm());
      project.files[path] = stored;
      textSession.savedProjectValue = stored;
    } else {
      project.files[path] = cm.getValue();
    }
    project.openPath = path;
  }

  function persistProject() {
    if (!storageAdapter || !globalThis.FleditorProjectStorage) {
      P.saveProject(project);
      return Promise.resolve();
    }
    const storageModel = globalThis.FleditorProjectStorage;
    storagePersistQueue = storagePersistQueue.catch(function () {}).then(function () {
      return storageModel.persistProject(project, storageAdapter);
    });
    storagePersistQueue.catch(function (error) {
      console.error('[storage] project persistence failed:', error);
      showBanner('Could not save one or more IndexedDB-backed files: ' + (error && error.message ? error.message : error));
    });
    return storagePersistQueue;
  }

  async function saveCurrentFile() {
    if (!hasOpenFile()) {
      return;
    }
    if (editorViewMode === 'binary') {
      saveBinaryEditorToProject();
    } else if (isCsvSessionActive()) {
      saveCsvEditorToProject();
    } else if (isJsonlSessionActive()) {
      saveJsonlEditorToProject();
    } else {
      flushEditorToProject();
    }
    try {
      await persistProject();
    } catch (error) {
      await showAlert('Could not save file: ' + error.message, 'Save file');
      return;
    }
    setDirty(false);
    if (editorViewMode === 'binary') {
      renderBinaryGrid();
      updateBinaryBarMeta();
    } else if (editorViewMode === 'csv' && csvSession) {
      snapshotCsvSavedRows();
      renderCsvGrid();
    } else if (editorViewMode === 'jsonl' && jsonlSession) {
      renderJsonlRecords();
    }
    setStatus('saved');
    window.setTimeout(function () {
      if (!running && statusEl.textContent === 'saved') {
        setStatus('idle');
      }
    }, 1200);
  }

  async function implicitSaveForRun() {
    if (editorViewMode === 'binary') {
      saveBinaryEditorToProject();
    } else if (isCsvSessionActive()) {
      saveCsvEditorToProject();
    } else if (isJsonlSessionActive()) {
      saveJsonlEditorToProject();
    } else {
      flushEditorToProject();
    }
    await persistProject();
    setDirty(false);
  }

  function enterEmptyEditorState() {
    if (codeMapVisible) setCodeMapVisible(false);
    leaveBinaryEditor();
    leaveCsvEditor();
    leaveJsonlEditor();
    leaveTextSession();
    editorViewMode = 'flatl';
    project.openPath = null;
    suppressChange = true;
    cm.setValue('');
    cm.clearHistory();
    suppressChange = false;
    dirty = false;
    updateEditorHeader();
    updateEditorEmptyState();
    renderFileTree();
  }

  function loadFileIntoEditor(path) {
    if (codeMapVisible) setCodeMapVisible(false);
    const norm = P.resolveProjectFilePath(project, path);
    if (project.files[norm] == null) {
      return;
    }
    leaveBinaryEditor();
    leaveCsvEditor();
    leaveJsonlEditor();
    leaveTextSession();
    suppressChange = true;
    if (P.isBinaryProjectFile(norm, project.files[norm])) {
      const bytes = P.binaryProjectValueToBytes(project.files[norm]);
      suppressChange = false;
      enterBinaryEditorFromBytes(bytes);
    } else if (isCsvPath(norm)) {
      suppressChange = false;
      enterCsvFromProject(norm, project.files[norm]);
    } else if (isJsonlPath(norm)) {
      suppressChange = false;
      enterJsonlFromProject(norm, project.files[norm]);
    } else {
      loadTextEditorForPath(norm, project.files[norm]);
      suppressChange = false;
      updateEditorEmptyState();
      updateEditorHeader();
      updateUndoRedoButtons();
    }
    project.openPath = norm;
    setDirty(false);
    updateEditorEmptyState();
    updateEditorHeader();
    updateRunSaveButtons();
  }

  function afterOpenFileChange(deletedPath) {
    const open = currentOpenPath();
    if (open && project.files[open] != null) {
      renderFileTree();
      return;
    }
    const next = pickFallbackOpenPath(deletedPath || null);
    if (next) {
      loadFileIntoEditor(next);
    } else {
      enterEmptyEditorState();
    }
  }

  function initUnsavedModal() {
    unsavedDialog = document.getElementById('unsavedModal');
    unsavedContinueBtn = document.getElementById('unsavedContinueBtn');
    unsavedCancelBtn = document.getElementById('unsavedCancelBtn');
    if (!unsavedDialog) {
      return;
    }
    unsavedContinueBtn.addEventListener('click', function () {
      unsavedDialog.close();
      const cont = unsavedContinue;
      unsavedContinue = null;
      if (cont) {
        cont();
      }
    });
    unsavedCancelBtn.addEventListener('click', function () {
      unsavedDialog.close();
      unsavedContinue = null;
    });
    unsavedDialog.addEventListener('cancel', function (e) {
      e.preventDefault();
      unsavedDialog.close();
      unsavedContinue = null;
    });
  }

  function discardUnsavedEditorChanges() {
    if (!hasOpenFile()) {
      setDirty(false);
      return;
    }
    const path = currentOpenPath();
    if (editorViewMode === 'binary') {
      binaryBuffer = H.copyBytes(binarySavedSnapshot);
      setDirty(false);
      renderBinaryGrid();
      updateBinaryBarMeta();
      return;
    }
    if (isCsvSessionActive() && csvSession && csvSession.path === path) {
      const text = CsvP.projectTextFromContent(csvSession.savedProjectValue);
      const parsed = CsvP.parseFile(text, csvParseOptsFromSession());
      csvSession.rows = CsvP.ensureMinGrid(parsed.rows);
      csvSession.savedRows = JSON.parse(JSON.stringify(csvSession.rows));
      csvSession.delimiter = parsed.delimiter;
      csvSession.lineEnding = parsed.lineEnding;
      csvSession.quoteChar = parsed.quoteChar || csvSession.quoteChar;
      if (editorViewMode === 'csv') {
        renderCsvGrid();
      } else if (cm) {
        suppressChange = true;
        cm.setValue(text);
        cm.clearHistory();
        suppressChange = false;
      }
      setDirty(false);
      updateEditorHeader();
      updateUndoRedoButtons();
      return;
    }
    if (isJsonlSessionActive() && jsonlSession && jsonlSession.path === path) {
      const text = jsonlSession.savedSerialized;
      jsonlSession.lines = Jp.splitLines(text);
      jsonlSession.lineEnding = Jp.detectLineEnding(text);
      jsonlSession.draftDirty = false;
      jsonlSession.expand = {};
      if (jsonlSession.selected != null && jsonlSession.selected >= jsonlSession.lines.length) {
        jsonlSession.selected = jsonlSession.lines.length ? jsonlSession.lines.length - 1 : null;
      }
      if (editorViewMode === 'jsonl') {
        if (jsonlSession.selected != null) loadJsonlSelectedIntoPanel();
        else jsonlSession.panelMode = 'none';
        renderJsonlRecords();
      } else if (cm) {
        suppressChange = true;
        cm.setValue(text);
        cm.clearHistory();
        suppressChange = false;
      }
      setDirty(false);
      updateEditorHeader();
      updateUndoRedoButtons();
      return;
    }
    if (textSession && textSession.path === path && editorViewMode === 'plaintext') {
      const body = Txt.projectTextFromContent(textSession.savedProjectValue);
      const forCm = Txt.textToCmNewlines(body);
      suppressChange = true;
      cm.setValue(forCm);
      cm.clearHistory();
      suppressChange = false;
      setDirty(false);
      updateEditorHeader();
      updateUndoRedoButtons();
      return;
    }
    const saved = project.files[path];
    suppressChange = true;
    cm.setValue(typeof saved === 'string' ? saved : '');
    cm.clearHistory();
    suppressChange = false;
    setDirty(false);
    updateEditorHeader();
    updateUndoRedoButtons();
  }

  function confirmDiscardIfDirty(onContinue) {
    if (!dirty) {
      onContinue();
      return;
    }
    if (!unsavedDialog) {
      discardUnsavedEditorChanges();
      onContinue();
      return;
    }
    unsavedContinue = function () {
      discardUnsavedEditorChanges();
      onContinue();
    };
    unsavedDialog.showModal();
  }

  function initPromptModal() {
    promptDialog = document.getElementById('promptModal');
    promptForm = document.getElementById('promptModalForm');
    promptTitle = document.getElementById('promptModalTitle');
    promptHint = document.getElementById('promptModalHint');
    promptInput = document.getElementById('promptModalInput');
    const promptCancel = document.getElementById('promptModalCancel');
    if (!promptDialog || !promptForm || !promptInput) {
      return;
    }
    promptForm.addEventListener('submit', function (e) {
      e.preventDefault();
      const value = promptInput.value;
      promptDialog.close();
      const resolve = promptResolve;
      promptResolve = null;
      if (resolve) {
        resolve(value);
      }
    });
    promptCancel.addEventListener('click', function () {
      promptDialog.close();
      const resolve = promptResolve;
      promptResolve = null;
      if (resolve) {
        resolve(null);
      }
    });
    promptDialog.addEventListener('cancel', function (e) {
      e.preventDefault();
      promptDialog.close();
      const resolve = promptResolve;
      promptResolve = null;
      if (resolve) {
        resolve(null);
      }
    });
  }

  function initAlertModal() {
    alertDialog = document.getElementById('alertModal');
    alertTitle = document.getElementById('alertModalTitle');
    alertMessage = document.getElementById('alertModalMessage');
    const alertOk = document.getElementById('alertModalOk');
    if (!alertDialog || !alertOk) {
      return;
    }
    alertOk.addEventListener('click', function () {
      alertDialog.close();
      const resolve = alertResolve;
      alertResolve = null;
      if (resolve) {
        resolve();
      }
    });
    alertDialog.addEventListener('cancel', function (e) {
      e.preventDefault();
      alertDialog.close();
      const resolve = alertResolve;
      alertResolve = null;
      if (resolve) {
        resolve();
      }
    });
  }

  function showPrompt(options) {
    return new Promise(function (resolve) {
      if (!promptDialog) {
        resolve(null);
        return;
      }
      promptTitle.textContent = options.title || 'Input';
      if (promptHint) {
        const msg = options.message || '';
        promptHint.textContent = msg;
        promptHint.hidden = !msg;
      }
      promptInput.value = options.defaultValue != null ? options.defaultValue : '';
      promptResolve = resolve;
      promptDialog.showModal();
      promptInput.focus();
      promptInput.select();
    });
  }

  function showAlert(message, title) {
    return new Promise(function (resolve) {
      if (!alertDialog) {
        resolve();
        return;
      }
      if (alertTitle) {
        alertTitle.textContent = title || 'Notice';
      }
      if (alertMessage) {
        alertMessage.textContent = message;
      }
      alertResolve = resolve;
      alertDialog.showModal();
    });
  }

  function isSqliteDatabaseBytes(bytes) {
    const signature = 'SQLite format 3\0';
    if (!bytes || bytes.length < 16) return false;
    for (let i = 0; i < signature.length; i++) if (bytes[i] !== signature.charCodeAt(i)) return false;
    return true;
  }

  async function downloadProjectFile(path) {
    if (running) { await showAlert('Stop the runtime before downloading project files so SQLite changes are fully committed.', 'Download file'); return; }
    const norm = P.normalizePath(path);
    try {
      let bytes;
      if (storageAdapter && globalThis.FleditorProjectStorage) {
        bytes = await globalThis.FleditorProjectStorage.readArchiveBytes(project, storageAdapter, norm);
      } else {
        bytes = projectValueToArchiveBytes(project.files[norm]);
      }
      const blob = new Blob([bytes], { type: 'application/octet-stream' });
      const url = URL.createObjectURL(blob);
      const link = document.createElement('a');
      link.href = url;
      link.download = norm.split('/').pop() || 'download.bin';
      document.body.appendChild(link);
      link.click();
      link.remove();
      window.setTimeout(function () { URL.revokeObjectURL(url); }, 30000);
    } catch (error) {
      await showAlert('Could not download file: ' + (error && error.message ? error.message : error), 'Download file');
    }
  }

  async function openFile(path) {
    const norm = P.resolveProjectFilePath(project, path);
    if (storageAdapter && globalThis.FleditorProjectStorage) {
      try {
        const meta = await globalThis.FleditorProjectStorage.getFileMetadata(project, storageAdapter, norm);
        if (meta && meta.kind === 'sqlite') {
          await showAlert('This is a SQLite database asset. Open it from FlatL with dbsl.open(\'' + norm + '\') or download its database bytes; it is not an editable text file.', 'SQLite database');
          return;
        }
      } catch (error) {
        await showAlert('Could not inspect file storage: ' + error.message, 'Open file');
        return;
      }
    }
    if (project.files[norm] == null && storageAdapter && globalThis.FleditorProjectStorage) {
      try {
        project.files[norm] = await globalThis.FleditorProjectStorage.readFile(project, storageAdapter, norm);
        if (project.indexedDbPaths && project.indexedDbPaths.includes(norm)) renderFileTree();
      } catch (_storageReadError) {
        // Fall through to the normal missing-file hint below.
      }
    }
    if (project.files[norm] == null) {
      const hint = P.listFilePaths(project)
        .filter(function (p) {
          return p.split('/').pop() === P.normalizePath(path).split('/').pop();
        })
        .join(', ');
      const msg = hint
        ? 'File not in project: ' + path + ' (try: ' + hint + ')'
        : 'File not in project: ' + path;
      void showAlert(msg, 'Open file');
      return;
    }
    const switching = norm !== currentOpenPath();
    if (switching && hasOpenFile() && dirty) {
      confirmDiscardIfDirty(async function () {
        try {
          await persistProject();
          loadFileIntoEditor(norm);
        } catch (error) {
          await showAlert('Could not save the current file: ' + error.message, 'Open file');
        }
      });
      return;
    }
    if (switching && hasOpenFile()) {
      flushEditorToProject();
      try { await persistProject(); }
      catch (error) { await showAlert('Could not save the current file: ' + error.message, 'Open file'); return; }
    }
    loadFileIntoEditor(norm);
  }

  function renderStorageRecoverySection() {
    if (!storageRecoverySection) return;
    function formatRecoveryBytes(value) {
      if (!Number.isFinite(value)) return 'Unknown size';
      if (value < 1024) return value + ' B';
      if (value < 1024 * 1024) return (value / 1024).toFixed(1) + ' KB';
      if (value < 1024 * 1024 * 1024) return (value / (1024 * 1024)).toFixed(1) + ' MB';
      return (value / (1024 * 1024 * 1024)).toFixed(2) + ' GB';
    }
    const token = ++storageRecoveryRenderToken;
    const itemsEl = document.getElementById('storageRecoveryItems');
    const countEl = document.getElementById('storageRecoveryCount');
    const toggle = document.getElementById('storageRecoveryToggle');
    if (!itemsEl || !countEl || !toggle || !project || !storageAdapter || !globalThis.FleditorProjectStorage) {
      storageRecoverySection.hidden = true;
      return;
    }
    globalThis.FleditorProjectStorage.listOrphanPayloads(project, storageAdapter).then(function (orphans) {
      if (token !== storageRecoveryRenderToken) return;
      itemsEl.innerHTML = '';
      countEl.textContent = String(orphans.length);
      storageRecoverySection.hidden = orphans.length === 0;
      if (!orphans.length) return;
      for (const orphan of orphans) {
        const item = document.createElement('div');
        item.className = 'fleditor-storage-recovery-item';
        const title = document.createElement('strong');
        const payloadSuffix = String(orphan.payloadId || '').split('\u0000').pop();
        const filename = orphan.path ? orphan.path.split('/').pop() :
          ('orphan-' + (orphan.storageId || payloadSuffix || 'payload') + '.bin');
        title.textContent = filename;
        item.appendChild(title);
        const detail = document.createElement('small');
        detail.textContent = (orphan.path || 'Original path unavailable') + ' · ' +
          (orphan.size == null ? 'Unknown size' : formatRecoveryBytes(orphan.size));
        item.appendChild(detail);
        const state = document.createElement('span');
        state.className = 'fleditor-storage-recovery-warning';
        state.textContent = orphan.restorable ? (orphan.path ? 'Orphan' : 'Orphan · choose path') : 'Needs inspection';
        item.appendChild(state);
        const actions = document.createElement('div');
        actions.className = 'fleditor-storage-recovery-actions';
        const inspectBtn = document.createElement('button');
        inspectBtn.type = 'button'; inspectBtn.textContent = 'Inspect / recover';
        inspectBtn.addEventListener('click', function () {
          openStorageRecoveryDialog(orphan, formatRecoveryBytes);
        });
        actions.appendChild(inspectBtn);
        item.appendChild(actions);
        if (orphan.issues.length) {
          const issue = document.createElement('small');
          issue.textContent = orphan.restorable
            ? 'Original path unavailable; choose a destination during restore.'
            : 'Not restorable: ' + orphan.issues.join(', ');
          item.appendChild(issue);
        }
        itemsEl.appendChild(item);
      }
    }).catch(function () {
      if (token === storageRecoveryRenderToken) storageRecoverySection.hidden = true;
    });
  }

  async function openStorageRecoveryDialog(orphan, formatRecoveryBytes) {
    const dialog = document.getElementById('storageRecoveryDialog');
    const summary = document.getElementById('storageRecoveryDialogSummary');
    const details = document.getElementById('storageRecoveryDialogDetails');
    const pathField = document.getElementById('storageRecoveryPathField');
    const pathInput = document.getElementById('storageRecoveryPath');
    const exportNameInput = document.getElementById('storageRecoveryExportName');
    const exportNameField = document.getElementById('storageRecoveryExportNameField');
    const status = document.getElementById('storageRecoveryDialogStatus');
    const exportBtn = document.getElementById('storageRecoveryExportBtn');
    const restoreBtn = document.getElementById('storageRecoveryRestoreBtn');
    const deleteBtn = document.getElementById('storageRecoveryDeleteBtn');
    const closeBtn = document.getElementById('storageRecoveryCloseBtn');
    if (!dialog || !summary || !details || !pathField || !pathInput || !exportNameInput ||
        !exportNameField || !status || !exportBtn || !restoreBtn || !deleteBtn || !closeBtn) return;

    try {
      const service = globalThis.FleditorProjectStorage;
      const info = await service.inspectOrphanPayload(project, storageAdapter, orphan.payloadId);
      const filename = (info.path && info.path.split('/').pop()) ||
        ('orphan-' + (info.storageId || String(info.payloadId || '').split('\u0000').pop() || 'payload') + '.bin');
      summary.textContent = filename + ' · ' + (info.size == null ? 'Invalid byte payload' : formatRecoveryBytes(info.size));
      const hashLabel = info.sha256 || (info.hashStatus === 'skipped-size-limit'
        ? 'Skipped (payload exceeds 64 MiB)' : 'Unavailable in this browser');
      let detailText = 'Original path: ' + (info.path || 'Unavailable') +
        '\nStorage ID: ' + (info.storageId || 'Invalid / missing') +
        '\nPayload key: ' + (info.keyValid ? 'valid' : 'mismatch') +
        '\nByte representation: ' + (info.validBytes ? 'valid' : 'invalid') +
        '\nDetected signature: ' + info.signature +
        '\nSHA-256: ' + hashLabel +
        '\n\nHex preview (first 128 bytes):\n' + (info.hexPreview || '(unavailable)');
      if (info.textPreview) detailText += '\n\nUTF-8 sample (first 256 bytes):\n' + info.textPreview;
      if (!info.validBytes) detailText += '\n\nThis payload cannot be exported or restored because its byte representation is invalid.';
      details.textContent = detailText;
      const canRestore = !!orphan.restorable && info.validBytes && info.keyValid;
      pathInput.value = info.path || '';
      pathField.hidden = !canRestore;
      exportNameInput.value = filename;
      exportNameField.hidden = !info.validBytes;
      exportBtn.disabled = !info.validBytes;
      restoreBtn.hidden = !canRestore;
      restoreBtn.disabled = !canRestore;
      deleteBtn.disabled = false;
      status.textContent = canRestore
        ? 'The payload is not currently linked to file metadata. No changes have been made.'
        : 'This payload is not safe to restore. You may inspect it, export valid bytes, or delete it explicitly.';
      dialog.showModal();
      if (canRestore) pathInput.focus();

      closeBtn.onclick = function () { dialog.close(); };
      exportBtn.onclick = function () {
        if (!info.validBytes) return;
        const requestedName = exportNameInput.value.trim();
        if (!requestedName) {
          status.textContent = 'Enter a filename before exporting.';
          exportNameInput.focus();
          return;
        }
        const blob = new Blob([info.bytes], { type: 'application/octet-stream' });
        const url = URL.createObjectURL(blob);
        const link = document.createElement('a');
        link.href = url;
        link.download = requestedName;
        document.body.appendChild(link);
        link.click();
        link.remove();
        window.setTimeout(function () { URL.revokeObjectURL(url); }, 1000);
        status.textContent = 'Original payload bytes exported without modification.';
      };
      restoreBtn.onclick = async function () {
        const destination = pathInput.value.trim();
        if (!destination) {
          status.textContent = 'Enter a project-relative destination path.';
          pathInput.focus();
          return;
        }
        dialog.close();
        const confirmed = await askProjectConfirm('Restore orphan payload',
          'Restore the existing payload as an IndexedDB-backed project file at "' + destination + '"? Existing files and metadata will not be overwritten.',
          'Restore file');
        if (!confirmed) {
          dialog.showModal();
          return;
        }
        restoreBtn.disabled = true;
        try {
          await globalThis.FleditorProjectStorage.restoreOrphanPayload(project, storageAdapter, orphan.storageId, destination);
          renderFileTree();
          updateProjectExportCount();
          renderStorageRecoverySection();
          await showAlert('Payload restored at ' + destination + '. The original storageId and bytes were retained.', 'Storage Recovery');
        } catch (error) {
          await showAlert('Could not restore orphan payload: ' + (error.message || error), 'Storage Recovery');
          dialog.showModal();
        } finally { restoreBtn.disabled = false; }
      };
      deleteBtn.onclick = async function () {
        dialog.close();
        const confirmed = await askProjectConfirm('Delete orphan payload permanently',
          'Permanently delete this unreferenced IndexedDB payload? Its bytes cannot be recovered after deletion. This does not delete a normal project file.',
          'Delete permanently');
        if (!confirmed) {
          dialog.showModal();
          return;
        }
        deleteBtn.disabled = true;
        try {
          await globalThis.FleditorProjectStorage.deleteOrphanPayload(project, storageAdapter, orphan.payloadId);
          renderStorageRecoverySection();
          await showAlert('Orphan payload deleted permanently.', 'Storage Recovery');
        } catch (error) {
          await showAlert('Could not delete orphan payload: ' + (error.message || error), 'Storage Recovery');
          dialog.showModal();
        } finally { deleteBtn.disabled = false; }
      };
    } catch (error) {
      await showAlert('Could not inspect orphan payload: ' + (error.message || error), 'Storage Recovery');
    }
  }

  function renderFileTree() {
    if (!fileTreeEl) {
      return;
    }
    fileTreeEl.innerHTML = '';
    const open = currentOpenPath();

    function addDeleteButton(row, title, onDelete) {
      const del = document.createElement('button');
      del.type = 'button';
      del.className = 'fleditor-tree-delete';
      del.textContent = '×';
      del.title = title;
      del.setAttribute('aria-label', title);
      del.addEventListener('click', function (e) {
        e.stopPropagation();
        onDelete();
      });
      row.appendChild(del);
    }

    function addTreeActionButton(row, className, title, text, action) {
      const button = document.createElement('button');
      button.type = 'button';
      button.className = 'fleditor-tree-action ' + className;
      button.textContent = text;
      button.title = title;
      button.setAttribute('aria-label', title);
      button.addEventListener('click', function (event) {
        event.stopPropagation();
        action();
      });
      row.appendChild(button);
    }

    function renderNodes(nodes, depth) {
      for (const node of nodes) {
        const row = document.createElement('div');
        row.className = 'fleditor-tree-row';
        row.style.paddingLeft = 0.5 + depth * 0.75 + 'rem';
        row.setAttribute('role', 'treeitem');
        const label = document.createElement('span');
        label.className = 'fleditor-tree-row-label';
        if (node.kind === 'dir') {
          row.classList.add('fleditor-tree-row--dir');
          const hasChildren = node.children && node.children.length > 0;
          if (hasChildren) {
            const expanded = folderIsExpanded(node.path, open);
            const toggle = document.createElement('button');
            toggle.type = 'button';
            toggle.className = 'fleditor-tree-toggle';
            toggle.textContent = expanded ? '▾' : '▸';
            toggle.title = expanded ? 'Collapse folder' : 'Expand folder';
            toggle.setAttribute('aria-label', toggle.title);
            toggle.setAttribute('aria-expanded', expanded ? 'true' : 'false');
            toggle.addEventListener('click', function (e) {
              e.stopPropagation();
              toggleFolderExpanded(node.path);
            });
            row.appendChild(toggle);
          } else {
            const spacer = document.createElement('span');
            spacer.className = 'fleditor-tree-toggle-spacer';
            spacer.setAttribute('aria-hidden', 'true');
            row.appendChild(spacer);
          }
          label.textContent = node.name + '/';
          label.classList.add('fleditor-tree-row-label--dir');
          label.addEventListener('click', function () {
            if (hasChildren) {
              toggleFolderExpanded(node.path);
            }
          });
          row.appendChild(label);
          addDeleteButton(row, 'Delete folder', function () {
            requestDeleteFolder(node.path);
          });
        } else {
          row.classList.add('fleditor-tree-row--file');
          row.dataset.path = node.path;
          row.dataset.storage = project.indexedDbPaths && project.indexedDbPaths.includes(node.path) ? 'indexeddb' : 'project';
          const spacer = document.createElement('span');
          spacer.className = 'fleditor-tree-toggle-spacer';
          spacer.setAttribute('aria-hidden', 'true');
          row.appendChild(spacer);
          if (node.path === open) {
            row.classList.add('fleditor-tree-row--active');
          }
          const kind = P.projectFileEditorKind(node.path, project.files[node.path]);
          label.textContent = node.name;
          if (storageAdapter && project.projectId) {
            label.title = project.indexedDbPaths && project.indexedDbPaths.includes(node.path)
              ? 'Stored in IndexedDB' : 'Stored in project';
          }
          label.classList.add('fleditor-tree-row-label--' + kind);
          row.tabIndex = 0;
          row.appendChild(label);
          if (project.indexedDbPaths && project.indexedDbPaths.includes(node.path) &&
              !fleditorIsDatabaseAssetPath(node.path)) {
            const storageMark = document.createElement('span');
            storageMark.className = 'fleditor-tree-storage-badge';
            storageMark.textContent = '◈';
            storageMark.title = 'Stored in IndexedDB';
            storageMark.setAttribute('aria-label', 'Stored in IndexedDB');
            row.appendChild(storageMark);
          }
          if (node.path === open && dirty) {
            const dirtyMark = document.createElement('span');
            dirtyMark.className = 'fleditor-tree-dirty';
            dirtyMark.textContent = '●';
            dirtyMark.title = 'Unsaved changes';
            dirtyMark.setAttribute('aria-hidden', 'true');
            row.appendChild(dirtyMark);
          }
          if (fleditorIsDatabaseAssetPath(node.path)) {
            const databaseMark = document.createElement('span');
            databaseMark.className = 'fleditor-tree-database-icon';
            databaseMark.textContent = '▤';
            const isLmdb = (project.lmdbEnvironmentPaths || []).includes(node.path);
            databaseMark.title = isLmdb ? 'LMDB environment' : 'SQLite database';
            databaseMark.setAttribute('aria-label', databaseMark.title);
            row.appendChild(databaseMark);
          }
          addTreeActionButton(row, 'fleditor-tree-download', 'Download file', '↓', function () {
            downloadProjectFile(node.path);
          });
          addTreeActionButton(row, 'fleditor-tree-rename', 'Rename file', '✎', function () {
            requestRenameFile(node.path);
          });
          addTreeActionButton(row, 'fleditor-tree-copy', 'Copy file', '⧉', function () {
            requestCopyFile(node.path);
          });
          addDeleteButton(row, 'Delete file', function () {
            requestDeleteFile(node.path);
          });
        }
        fileTreeEl.appendChild(row);
        if (node.kind === 'dir' && node.children && node.children.length) {
          if (folderIsExpanded(node.path, open)) {
            renderNodes(node.children, depth + 1);
          }
        }
      }
    }

    renderNodes(P.buildTree(project), 0);
    renderStorageRecoverySection();
    updateFbViewerConnection();
  }

  function initFileTreeOpen() {
    if (!fileTreeEl || fileTreeEl.dataset.openBound === '1') {
      return;
    }
    fileTreeEl.dataset.openBound = '1';
    fileTreeEl.addEventListener('click', function (e) {
      const row = e.target.closest('.fleditor-tree-row--file');
      if (!row || e.target.closest('.fleditor-tree-delete') || e.target.closest('.fleditor-tree-action')) {
        return;
      }
      const path = row.dataset.path;
      if (path) {
        openFile(path);
      }
    });
    fileTreeEl.addEventListener('keydown', function (e) {
      if (e.key !== 'Enter' && e.key !== ' ') {
        return;
      }
      const row = e.target.closest('.fleditor-tree-row--file');
      if (!row || e.target.closest('.fleditor-tree-delete') || e.target.closest('.fleditor-tree-action')) {
        return;
      }
      e.preventDefault();
      const path = row.dataset.path;
      if (path) {
        openFile(path);
      }
    });
  }

  function initDeleteModal() {
    deleteDialog = document.getElementById('deleteModal');
    deleteModalMessage = document.getElementById('deleteModalMessage');
    deleteConfirmBtn = document.getElementById('deleteConfirmBtn');
    const deleteCancelBtn = document.getElementById('deleteCancelBtn');
    if (!deleteDialog || !deleteConfirmBtn) {
      return;
    }
    deleteConfirmBtn.addEventListener('click', function () {
      deleteDialog.close();
      const cont = deleteContinue;
      deleteContinue = null;
      if (cont) {
        cont();
      }
    });
    deleteCancelBtn.addEventListener('click', function () {
      deleteDialog.close();
      deleteContinue = null;
    });
    deleteDialog.addEventListener('cancel', function (e) {
      e.preventDefault();
      deleteDialog.close();
      deleteContinue = null;
    });
  }

  function confirmDelete(message, onConfirm) {
    deleteModalMessage.textContent = message;
    deleteContinue = onConfirm;
    deleteDialog.showModal();
  }

  function beginProjectMutation(label) {
    if (running || runStarting) {
      void showAlert('Wait for the runtime to finish before ' + label + '.', 'Project Explorer');
      return null;
    }
    if (projectMutationCount > 0) {
      void showAlert('Another Project Explorer operation is already in progress. Wait for it to finish.', 'Project Explorer');
      return null;
    }
    projectMutationCount++;
    let released = false;
    return function releaseProjectMutation() {
      if (released) return;
      released = true;
      projectMutationCount = Math.max(0, projectMutationCount - 1);
    };
  }

  function performDeleteFile(path) {
    if (running) { void showAlert('Stop the runtime before deleting project files.', 'Delete file'); return; }
    const norm = P.normalizePath(path);
    confirmDelete('Delete `' + norm + '`? This cannot be undone.', async function () {
      const release = beginProjectMutation('deleting project files');
      if (!release) return;
      try {
        const wasOpen = currentOpenPath() === norm;
        if (storageAdapter && globalThis.FleditorProjectStorage) {
          await globalThis.FleditorProjectStorage.deleteFile(project, storageAdapter, norm);
        } else {
          P.removeFile(project, norm);
          await persistProject();
        }
        if (wasOpen) afterOpenFileChange(norm);
        else renderFileTree();
      } catch (error) {
        await showAlert('Could not delete file: ' + error.message, 'Delete file');
      } finally { release(); }
    });
  }

  async function requestRenameFile(path) {
    if (running || runStarting) { await showAlert('Wait for the runtime to finish before renaming project files.', 'Rename file'); return; }
    const from = P.normalizePath(path);
    const raw = await showPrompt({ title: 'Rename file', message: 'New file path:', defaultValue: from });
    if (raw == null) return;
    const release = beginProjectMutation('renaming project files');
    if (!release) return;
    try {
      const to = P.normalizePath(raw);
      if (!to) { await showAlert('Invalid path.', 'Rename file'); return; }
      if (to === from) return;
      const wasOpen = currentOpenPath() === from;
      if (wasOpen && dirty) flushEditorToProject();
      if (storageAdapter && globalThis.FleditorProjectStorage) {
        await globalThis.FleditorProjectStorage.renameFile(project, storageAdapter, from, to);
      } else {
        if (Object.prototype.hasOwnProperty.call(project.files, to)) throw new Error('File already exists.');
        project.files[to] = project.files[from];
        delete project.files[from];
        project.dirs = project.dirs || [];
        P.ensureParentDirs(project, to);
        await persistProject();
      }
      if (wasOpen) { project.openPath = to; loadFileIntoEditor(to); }
      renderFileTree();
    } catch (error) {
      await showAlert('Could not rename file: ' + error.message, 'Rename file');
    } finally { release(); }
  }

  function suggestedCopyPath(path) {
    return path.replace(/(\.[^/.]+)?$/, '-copy$1');
  }

  async function requestCopyFile(path) {
    if (running || runStarting) { await showAlert('Wait for the runtime to finish before copying project files.', 'Copy file'); return; }
    const from = P.normalizePath(path);
    const raw = await showPrompt({ title: 'Copy file', message: 'Destination file path:', defaultValue: suggestedCopyPath(from) });
    if (raw == null) return;
    const release = beginProjectMutation('copying project files');
    if (!release) return;
    try {
      const to = P.normalizePath(raw);
      if (!to) { await showAlert('Invalid path.', 'Copy file'); return; }
      if (currentOpenPath() === from && dirty) { flushEditorToProject(); await persistProject(); }
      if (storageAdapter && globalThis.FleditorProjectStorage) {
        await globalThis.FleditorProjectStorage.copyFile(project, storageAdapter, from, to);
      } else {
        if (Object.prototype.hasOwnProperty.call(project.files, to)) throw new Error('File already exists.');
        project.files[to] = project.files[from];
        P.ensureParentDirs(project, to);
        await persistProject();
      }
      expandAncestorDirsForPath(to);
      renderFileTree();
    } catch (error) {
      await showAlert('Could not copy file: ' + error.message, 'Copy file');
    } finally { release(); }
  }

  function requestDeleteFile(path) {
    const norm = P.normalizePath(path);
    function go() {
      performDeleteFile(norm);
    }
    if (norm === currentOpenPath() && dirty) {
      confirmDiscardIfDirty(go);
    } else {
      go();
    }
  }

  function performDeleteFolder(dirPath) {
    if (running) { void showAlert('Stop the runtime before deleting project folders.', 'Delete folder'); return; }
    const norm = P.normalizePath(dirPath);
    const files = P.filesUnderFolder(project, norm);
    if (files.length === 0) {
      confirmDelete('Delete folder `' + norm + '`?', async function () {
        const release = beginProjectMutation('deleting project folders');
        if (!release) return;
        try { P.removeEmptyFolder(project, norm); await persistProject(); renderFileTree(); }
        finally { release(); }
      });
      return;
    }
    const open = currentOpenPath();
    const openInFolder = open && (open.startsWith(norm + '/') || files.includes(open));
    confirmDelete(
      'Delete folder `' + norm + '` and ' + files.length + ' file(s)? This cannot be undone.',
      async function () {
        const release = beginProjectMutation('deleting project folders');
        if (!release) return;
        try {
          if (storageAdapter && globalThis.FleditorProjectStorage) {
            await globalThis.FleditorProjectStorage.deleteFiles(project, storageAdapter, files);
            project.dirs = (project.dirs || []).filter(function (dir) { return dir !== norm && !dir.startsWith(norm + '/'); });
            await persistProject();
          } else { P.removeFolder(project, norm); await persistProject(); }
          if (openInFolder) afterOpenFileChange(open); else renderFileTree();
        } catch (error) { await showAlert('Could not delete folder: ' + error.message, 'Delete folder'); }
        finally { release(); }
      }
    );
  }

  function requestDeleteFolder(dirPath) {
    const norm = P.normalizePath(dirPath);
    const files = P.filesUnderFolder(project, norm);
    const open = currentOpenPath();
    const openInFolder = open && files.includes(open);
    function go() {
      performDeleteFolder(norm);
    }
    if (openInFolder && dirty) {
      confirmDiscardIfDirty(go);
    } else {
      go();
    }
  }

  function initResetProjectModal() {
    resetProjectDialog = document.getElementById('resetProjectModal');
    resetProjectConfirmBtn = document.getElementById('resetProjectConfirmBtn');
    resetProjectCancelBtn = document.getElementById('resetProjectCancelBtn');
    if (!resetProjectDialog || !resetProjectConfirmBtn) {
      return;
    }
    resetProjectConfirmBtn.addEventListener('click', async function () {
      resetProjectDialog.close();
      const previousProjectId = project && project.projectId;
      project = await P.resetProjectWithExamples();
      if (storageAdapter && previousProjectId && previousProjectId !== project.projectId) {
        try { await storageAdapter.deleteProject(previousProjectId); }
        catch (error) { console.warn('[storage] old project cleanup failed:', error); }
      }
      loadFileIntoEditor(P.DEFAULT_MAIN);
      renderFileTree();
      updateEditorEmptyState();
    });
    resetProjectCancelBtn.addEventListener('click', function () {
      resetProjectDialog.close();
    });
    resetProjectDialog.addEventListener('cancel', function (e) {
      e.preventDefault();
      resetProjectDialog.close();
    });
  }

  function onResetProjectClick() {
    confirmDiscardIfDirty(function () {
      resetProjectDialog.showModal();
    });
  }


  function prepareProjectManagement() {
    if (dirty && hasOpenFile()) {
      flushEditorToProject();
      persistProject();
      setDirty(false);
    }
  }

  function updateProjectExportCount() {
    const count = document.getElementById('projectExportCount');
    const button = document.getElementById('projectExportBtn');
    const total = project ? P.listFilePaths(project).length : 0;
    const selected = projectExportSelection.size;
    if (count) count.textContent = selected + ' / ' + total + ' selected';
    if (button) button.disabled = selected === 0;
  }

  function renderProjectExportSelection() {
    const host = document.getElementById('projectExportFileList');
    if (!host || !project) return;
    host.textContent = '';
    const paths = P.listFilePaths(project);
    projectExportSelection = new Set(paths);
    const tree = P.buildTree(project);
    let rowIndex = 0;

    function appendNodes(nodes, depth) {
      nodes.forEach(function (node) {
        const row = document.createElement('div');
        row.className = 'fleditor-project-file-row';
        row.style.paddingLeft = (5 + depth * 16) + 'px';
        const input = document.createElement('input');
        input.type = 'checkbox';
        input.id = 'projectExportCheck' + (++rowIndex);
        if (node.kind === 'file') {
          input.checked = projectExportSelection.has(node.path);
          input.addEventListener('change', function () {
            if (input.checked) projectExportSelection.add(node.path);
            else projectExportSelection.delete(node.path);
            updateProjectExportCount();
          });
        } else {
          const descendants = P.filesUnderFolder(project, node.path);
          input.checked = descendants.length > 0 && descendants.every(p => projectExportSelection.has(p));
          input.indeterminate = descendants.some(p => projectExportSelection.has(p)) && !input.checked;
          input.addEventListener('change', function () {
            descendants.forEach(function (path) {
              if (input.checked) projectExportSelection.add(path);
              else projectExportSelection.delete(path);
            });
            renderProjectExportSelectionPreservingState();
          });
        }
        const label = document.createElement('label');
        label.htmlFor = input.id;
        label.textContent = (node.kind === 'dir' ? '📁 ' : '📄 ') + node.name;
        row.appendChild(input);
        row.appendChild(label);
        host.appendChild(row);
        if (node.kind === 'dir') appendNodes(node.children || [], depth + 1);
      });
    }
    appendNodes(tree, 0);
    updateProjectExportCount();
  }

  function renderProjectExportSelectionPreservingState() {
    const host = document.getElementById('projectExportFileList');
    if (!host || !project) return;
    const paths = P.listFilePaths(project);
    const tree = P.buildTree(project);
    host.textContent = '';
    let rowIndex = 0;
    function appendNodes(nodes, depth) {
      nodes.forEach(function (node) {
        const row = document.createElement('div');
        row.className = 'fleditor-project-file-row';
        row.style.paddingLeft = (5 + depth * 16) + 'px';
        const input = document.createElement('input');
        input.type = 'checkbox';
        input.id = 'projectExportCheck' + (++rowIndex);
        if (node.kind === 'file') {
          input.checked = projectExportSelection.has(node.path);
          input.addEventListener('change', function () {
            if (input.checked) projectExportSelection.add(node.path);
            else projectExportSelection.delete(node.path);
            updateProjectExportCount();
          });
        } else {
          const descendants = P.filesUnderFolder(project, node.path);
          input.checked = descendants.length > 0 && descendants.every(p => projectExportSelection.has(p));
          input.indeterminate = descendants.some(p => projectExportSelection.has(p)) && !input.checked;
          input.addEventListener('change', function () {
            descendants.forEach(p => input.checked ? projectExportSelection.add(p) : projectExportSelection.delete(p));
            renderProjectExportSelectionPreservingState();
          });
        }
        const label = document.createElement('label');
        label.htmlFor = input.id;
        label.textContent = (node.kind === 'dir' ? '📁 ' : '📄 ') + node.name;
        row.appendChild(input);
        row.appendChild(label);
        host.appendChild(row);
        if (node.kind === 'dir') appendNodes(node.children || [], depth + 1);
      });
    }
    appendNodes(tree, 0);
    updateProjectExportCount();
  }

  function downloadProjectZip(entries) {
    const bytes = PA.createZip(entries);
    const blob = new Blob([bytes], { type: 'application/zip' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = 'flatl-project.zip';
    document.body.appendChild(a);
    a.click();
    a.remove();
    window.setTimeout(function () { URL.revokeObjectURL(url); }, 30000);
  }

  function projectValueToArchiveBytes(value) {
    const payload = P.projectValueToMemfsPayload(value);
    if (payload instanceof Uint8Array) return new Uint8Array(payload);
    if (payload instanceof ArrayBuffer) return new Uint8Array(payload);
    return new TextEncoder().encode(String(payload == null ? '' : payload));
  }

  function askProjectConfirm(title, message, confirmLabel) {
    const dialog = projectConfirmDialog;
    if (!dialog) return Promise.resolve(false);
    document.getElementById('projectConfirmTitle').textContent = title;
    document.getElementById('projectConfirmMessage').textContent = message;
    document.getElementById('projectConfirmOk').textContent = confirmLabel || 'Continue';
    dialog.showModal();
    return new Promise(function (resolve) { projectConfirmResolve = resolve; });
  }

  function initProjectConfirm() {
    projectConfirmDialog = document.getElementById('projectConfirmModal');
    if (!projectConfirmDialog) return;
    document.getElementById('projectConfirmOk').addEventListener('click', function () {
      projectConfirmDialog.close();
      const resolve = projectConfirmResolve;
      projectConfirmResolve = null;
      if (resolve) resolve(true);
    });
    document.getElementById('projectConfirmCancel').addEventListener('click', function () {
      projectConfirmDialog.close();
      const resolve = projectConfirmResolve;
      projectConfirmResolve = null;
      if (resolve) resolve(false);
    });
    projectConfirmDialog.addEventListener('cancel', function (event) {
      event.preventDefault();
      projectConfirmDialog.close();
      const resolve = projectConfirmResolve;
      projectConfirmResolve = null;
      if (resolve) resolve(false);
    });
  }

  async function applyImportedProjectEntries(entries, mode, importedStorage, importedKinds) {
    if (running) throw new Error('Stop the runtime before importing project files.');
    const imported = {};
    const dirs = new Set();
    const storageByPath = importedStorage || {};
    const kindsByPath = importedKinds || {};
    for (const entry of entries) {
      const path = PA.safePath(entry.path);
      if (!path || path === PA.STORAGE_MANIFEST_PATH) throw new Error('Unsafe or reserved project path: ' + entry.path);
      if (Object.prototype.hasOwnProperty.call(imported, path)) throw new Error('Duplicate imported project path: ' + path);
      const kind = kindsByPath[path] === 'sqlite' ? 'sqlite' : null;
      const backend = storageByPath[path] === 'indexeddb' ? 'indexeddb' : 'project';
      if (kind === 'sqlite' && (backend !== 'indexeddb' || (entry.bytes.length && !isSqliteDatabaseBytes(entry.bytes)))) {
        throw new Error('Invalid SQLite project archive entry: ' + path);
      }
      if (kind === 'sqlite' && !storageAdapter) throw new Error('SQLite project assets require IndexedDB support in this browser.');
      imported[path] = { value: kind === 'sqlite' ? P.bytesToProjectValueBinary(new Uint8Array(0)) : P.bytesToProjectValue(entry.bytes, path),
        bytes: new Uint8Array(entry.bytes), storage: backend, kind };
      const parts = path.split('/');
      parts.pop();
      let acc = '';
      for (const part of parts) { acc = acc ? acc + '/' + part : part; dirs.add(acc); }
    }

    const paths = Object.keys(imported);
    const previous = {
      projectId: project.projectId, openPath: project.openPath,
      files: Object.assign({}, project.files), dirs: (project.dirs || []).slice(),
      indexedDbPaths: (project.indexedDbPaths || []).slice(),
      sqliteDatabasePaths: (project.sqliteDatabasePaths || []).slice(),
      lmdbEnvironmentPaths: (project.lmdbEnvironmentPaths || []).slice()
    };
    const adapter = storageAdapter && globalThis.FleditorProjectStorage ? storageAdapter : null;
    const rollback = async function (targetProjectId, backups, createdPaths) {
      if (!adapter) return;
      for (const path of createdPaths) {
        try { await adapter.deleteFile(targetProjectId, path); } catch (_e) { /* best-effort rollback */ }
      }
      for (const [path, bytes] of backups) {
        try { await adapter.writeFile(targetProjectId, path, bytes); } catch (_e) { /* best-effort rollback */ }
      }
    };

    if (mode === 'replace') {
      const previousProjectId = previous.projectId;
      const nextProjectId = P.createProjectId();
      project.projectId = nextProjectId;
      project.indexedDbPaths = [];
      project.sqliteDatabasePaths = [];
      project.lmdbEnvironmentPaths = [];
      project.files = {};
      project.dirs = Array.from(dirs);
      try {
        if (adapter) {
          await adapter.open();
          for (const path of paths) {
            if (imported[path].kind === 'sqlite') {
              await adapter.createSqliteDatabaseFile(nextProjectId, path, imported[path].bytes);
              project.indexedDbPaths.push(path);
              project.sqliteDatabasePaths.push(path);
            } else if (imported[path].storage === 'indexeddb') {
              await adapter.createIndexedDbFile(nextProjectId, path, imported[path].bytes);
              project.indexedDbPaths.push(path);
            } else {
              await adapter.registerProjectFile(nextProjectId, path);
            }
            project.files[path] = imported[path].value;
          }
        } else {
          for (const path of paths) project.files[path] = imported[path].value;
        }
        if (!paths.length) project.files[P.DEFAULT_MAIN] = '#main\n  OK\n';
        const allPaths = Object.keys(project.files).sort();
        const editablePaths = allPaths.filter(path => !fleditorIsDatabaseAssetPath(path));
        let preferred = editablePaths.find(path => path === P.DEFAULT_MAIN) ||
          editablePaths.find(path => /\.fl$/i.test(path)) || editablePaths[0];
        if (!preferred) {
          preferred = P.DEFAULT_MAIN;
          if (fleditorIsDatabaseAssetPath(preferred)) preferred = 'project-main.fl';
          while (Object.prototype.hasOwnProperty.call(project.files, preferred)) preferred = 'project-' + preferred;
          project.files[preferred] = P.DEFAULT_SOURCE;
        }
        project.openPath = preferred;
        await persistProject();
        // Delete the old project only after the new project's metadata and payloads are durable.
        if (adapter && previousProjectId) await adapter.deleteProject(previousProjectId);
      } catch (error) {
        if (adapter) {
          try { await adapter.deleteProject(nextProjectId); } catch (_e) { /* best-effort cleanup */ }
        }
        project.projectId = previous.projectId;
        project.openPath = previous.openPath;
        project.files = previous.files;
        project.dirs = previous.dirs;
        project.indexedDbPaths = previous.indexedDbPaths;
        project.sqliteDatabasePaths = previous.sqliteDatabasePaths;
        project.lmdbEnvironmentPaths = previous.lmdbEnvironmentPaths;
        try { await persistProject(); } catch (_e) { /* preserve original failure */ }
        throw error;
      }
    } else {
      const targetProjectId = project.projectId;
      const backups = new Map();
      const createdPaths = [];
      try {
        if (adapter) await adapter.open();
        for (const path of paths) {
          let existing = adapter ? await adapter.getMetadata(targetProjectId, path) : null;
          const backend = existing ? existing.storage : imported[path].storage;
          const kind = existing ? (existing.kind || null) : imported[path].kind;
          if (existing && ((existing.kind === 'sqlite') !== (imported[path].kind === 'sqlite'))) {
            throw new Error('Cannot overwrite a SQLite database with a non-SQLite file or vice versa: ' + path);
          }
          if (!existing && imported[path].kind === 'sqlite' && backend !== 'indexeddb') {
            throw new Error('SQLite project assets must use IndexedDB storage: ' + path);
          }
          if (adapter && existing && existing.storage === 'indexeddb') {
            backups.set(path, new Uint8Array(await adapter.readFile(targetProjectId, path)));
          }
          if (adapter && !existing) {
            if (kind === 'sqlite') await adapter.createSqliteDatabaseFile(targetProjectId, path, imported[path].bytes);
            else if (backend === 'indexeddb') await adapter.createIndexedDbFile(targetProjectId, path, imported[path].bytes);
            else await adapter.registerProjectFile(targetProjectId, path);
            createdPaths.push(path);
          } else if (adapter && backend === 'indexeddb') {
            if (kind === 'sqlite') await adapter.writeSqliteDatabaseFile(targetProjectId, path, imported[path].bytes);
            else await adapter.writeFile(targetProjectId, path, imported[path].bytes);
          }
          project.files[path] = kind === 'sqlite'
            ? P.bytesToProjectValueBinary(new Uint8Array(0)) : imported[path].value;
          if (backend === 'indexeddb') {
            project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(path)));
          } else {
            project.indexedDbPaths = (project.indexedDbPaths || []).filter(item => item !== path);
          }
          if (kind === 'sqlite') project.sqliteDatabasePaths = Array.from(new Set((project.sqliteDatabasePaths || []).concat(path)));
          else project.sqliteDatabasePaths = (project.sqliteDatabasePaths || []).filter(item => item !== path);
        }
        const existingDirs = new Set((project.dirs || []).map(P.normalizePath));
        dirs.forEach(d => existingDirs.add(d));
        project.dirs = Array.from(existingDirs).filter(Boolean);
        const allPaths = Object.keys(project.files).sort();
        const editablePaths = allPaths.filter(path => !fleditorIsDatabaseAssetPath(path));
        if (!editablePaths.length) {
          let mainPath = P.DEFAULT_MAIN;
          if (fleditorIsDatabaseAssetPath(mainPath)) mainPath = 'project-main.fl';
          while (Object.prototype.hasOwnProperty.call(project.files, mainPath)) mainPath = 'project-' + mainPath;
          project.files[mainPath] = P.DEFAULT_SOURCE;
          if (adapter) await adapter.registerProjectFile(targetProjectId, mainPath);
          editablePaths.push(mainPath);
        }
        if (!project.files[project.openPath] || fleditorIsDatabaseAssetPath(project.openPath)) {
          project.openPath = editablePaths.find(path => path === P.DEFAULT_MAIN) ||
            editablePaths.find(path => /\.fl$/i.test(path)) || editablePaths[0];
        }
        await persistProject();
      } catch (error) {
        await rollback(targetProjectId, backups, createdPaths);
        project.projectId = previous.projectId;
        project.openPath = previous.openPath;
        project.files = previous.files;
        project.dirs = previous.dirs;
        project.indexedDbPaths = previous.indexedDbPaths;
        project.sqliteDatabasePaths = previous.sqliteDatabasePaths;
        try { await persistProject(); } catch (_e) { /* preserve original failure */ }
        throw error;
      }
    }

    const openPath = project.openPath;
    if (openPath && project.files[openPath] != null) loadFileIntoEditor(openPath);
    else enterEmptyEditorState();
    renderFileTree();
    updateEditorEmptyState();
  }

  async function handleZipImport(file) {
    if (!file) return;
    try {
      const archive = PA.parseStorageManifest(await PA.readZip(await file.arrayBuffer()));
      const entries = archive.entries;
      if (!entries.length) throw new Error('The ZIP archive contains no files.');
      const mode = document.getElementById('projectZipImportMode').value || 'replace';
      const conflicts = mode === 'merge' ? entries.filter(e => Object.prototype.hasOwnProperty.call(project.files, e.path)).length : 0;
      const message = mode === 'replace'
        ? 'Replace the current project with ' + entries.length + ' files from this ZIP? The current project will be replaced.'
        : 'Merge ' + entries.length + ' files into the current project?' + (conflicts ? ' ' + conflicts + ' existing file(s) will be overwritten.' : '');
      const ok = await askProjectConfirm(mode === 'replace' ? 'Replace project' : 'Merge project', message, mode === 'replace' ? 'Replace' : 'Merge');
      if (!ok) return;
      await applyImportedProjectEntries(entries, mode, archive.storage, archive.kinds);
      projectManageDialog.close();
      setStatus('project imported');
    } catch (error) {
      showAlert(error && error.message ? error.message : String(error), 'Import project');
    }
  }

  async function handleLooseFileImport(fileList, keepRelativePaths) {
    const files = Array.from(fileList || []);
    if (!files.length) return;
    try {
      const entries = [];
      let total = 0;
      for (const file of files) {
        const rawPath = keepRelativePaths && file.webkitRelativePath ? file.webkitRelativePath : file.name;
        const path = PA.safePath(rawPath);
        if (!path || path.split('/').some(part => part === '__MACOSX' || part === '.DS_Store')) continue;
        if (file.size > 50 * 1024 * 1024 || (total += file.size) > 100 * 1024 * 1024) {
          throw new Error('Import exceeds the size limit (100 MB total; 50 MB per file).');
        }
        entries.push({ path, bytes: new Uint8Array(await file.arrayBuffer()) });
      }
      if (!entries.length) throw new Error('No supported files were selected.');
      const conflicts = entries.filter(e => Object.prototype.hasOwnProperty.call(project.files, e.path)).length;
      const ok = await askProjectConfirm('Add files to project',
        'Add ' + entries.length + ' file(s) to the current project?' + (conflicts ? ' ' + conflicts + ' existing file(s) will be overwritten.' : ''),
        'Add files');
      if (!ok) return;
      await applyImportedProjectEntries(entries, 'merge', {});
      projectManageDialog.close();
      setStatus('files imported');
    } catch (error) {
      showAlert(error && error.message ? error.message : String(error), 'Import files');
    }
  }

  async function handleCreateLmdbEnvironment() {
    if (running) { await showAlert('Stop the runtime before adding an LMDB environment.', 'New LMDB environment'); return; }
    try {
      if (!storageAdapter || !globalThis.FleditorProjectStorage) {
        throw new Error('LMDB project assets require IndexedDB support in this browser.');
      }
      if (!globalThis.FleditorDblmStorage || typeof globalThis.FleditorDblmStorage.emptyBundleBytes !== 'function') {
        throw new Error('LMDB storage bridge is unavailable; reload FLEditor.');
      }
      const rawPath = await showPrompt({
        title: 'New LMDB environment',
        message: 'Project path (directory name, e.g. data/products.lmdb):',
        defaultValue: 'data/demo.lmdb'
      });
      if (rawPath == null) return;
      const path = PA.safePath(rawPath);
      if (!path) throw new Error('Invalid project path.');
      const service = globalThis.FleditorProjectStorage;
      const existing = await service.getFileMetadata(project, storageAdapter, path);
      if (existing) throw new Error('Project file already exists: ' + path);
      const ok = await askProjectConfirm('New LMDB environment',
        'Create persistent LMDB environment at ' + path + '?', 'Create environment');
      if (!ok) return;
      if (running) { await showAlert('Stop the runtime before adding an LMDB environment.', 'New LMDB environment'); return; }
      const bytes = globalThis.FleditorDblmStorage.emptyBundleBytes();
      await service.createLmdbEnvironmentFile(project, storageAdapter, path, bytes);
      renderFileTree();
      updateProjectExportCount();
      setStatus('LMDB environment created');
    } catch (error) {
      await showAlert(error && error.message ? error.message : String(error), 'New LMDB environment');
    }
  }

  async function handleSqliteImport(file) {
    if (!file) return;
    if (running) { await showAlert('Stop the runtime before importing a SQLite database.', 'Import SQLite database'); return; }
    try {
      if (!storageAdapter || !globalThis.FleditorProjectStorage) {
        throw new Error('SQLite project assets require IndexedDB support in this browser.');
      }
      if (file.size > 50 * 1024 * 1024) throw new Error('SQLite database exceeds the 50 MB per-file import limit.');
      const bytes = new Uint8Array(await file.arrayBuffer());
      if (!isSqliteDatabaseBytes(bytes)) throw new Error('The selected file does not have a valid SQLite database header.');
      const defaultPath = file.name || 'database.sqlite';
      const rawPath = await showPrompt({ title: 'Import SQLite database', message: 'Project path:', defaultValue: defaultPath });
      if (rawPath == null) return;
      const path = PA.safePath(rawPath);
      if (!path) throw new Error('Invalid project path.');
      const service = globalThis.FleditorProjectStorage;
      const existing = await service.getFileMetadata(project, storageAdapter, path);
      if (existing && (existing.storage !== 'indexeddb' || existing.kind !== 'sqlite')) {
        throw new Error('The destination already exists as a non-SQLite project file: ' + path);
      }
      const ok = await askProjectConfirm(existing ? 'Replace SQLite database' : 'Import SQLite database',
        existing ? 'Replace the existing SQLite database at ' + path + '?' :
          'Import ' + path + ' as a persistent SQLite project asset?', existing ? 'Replace database' : 'Import database');
      if (!ok) return;
      if (running) { await showAlert('Stop the runtime before importing a SQLite database.', 'Import SQLite database'); return; }
      if (existing) {
        await storageAdapter.writeSqliteDatabaseFile(project.projectId, path, bytes);
        project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(path)));
        project.sqliteDatabasePaths = Array.from(new Set((project.sqliteDatabasePaths || []).concat(path)));
        await service.persistProject(project, storageAdapter);
      } else {
        await service.createSqliteDatabaseFile(project, storageAdapter, path, bytes);
      }
      renderFileTree();
      updateProjectExportCount();
      setStatus('SQLite database imported');
    } catch (error) {
      await showAlert(error && error.message ? error.message : String(error), 'Import SQLite database');
    }
  }

  function initProjectManagement() {
    projectManageDialog = document.getElementById('projectManageModal');
    if (!projectManageDialog) return;
    initProjectConfirm();
    const close = document.getElementById('projectManageClose');
    const exportAll = document.getElementById('projectExportAllBtn');
    const exportNone = document.getElementById('projectExportNoneBtn');
    const exportBtn = document.getElementById('projectExportBtn');
    const zipInput = document.getElementById('projectZipInput');
    const filesInput = document.getElementById('projectFilesInput');
    const sqliteInput = document.getElementById('projectSqliteInput');
    const folderInput = document.getElementById('projectFolderInput');
    const storageAuditBtn = document.getElementById('projectStorageAuditBtn');
    const storageRecoveryBtn = document.getElementById('projectStorageRecoveryBtn');
    close.addEventListener('click', () => projectManageDialog.close());
    if (storageRecoveryBtn) {
      storageRecoveryBtn.addEventListener('click', async function () {
        if (!storageAdapter || !globalThis.FleditorProjectStorage) {
          await showAlert('IndexedDB storage is not available in this browser session.', 'Storage recovery');
          return;
        }
        storageRecoveryBtn.disabled = true;
        const originalText = storageRecoveryBtn.textContent;
        storageRecoveryBtn.textContent = 'Preparing preview…';
        try {
          const service = globalThis.FleditorProjectStorage;
          const plan = await service.createRecoveryPlan(project, storageAdapter);
          const actionLabels = {
            'register-project-metadata': 'Register project-backed file metadata',
            'hydrate-indexeddb-cache': 'Restore editor cache from IndexedDB',
            'sync-indexeddb-paths': 'Synchronize IndexedDB path index'
          };
          let preview = 'Recovery preview (no changes have been made).';
          preview += '\nDetected issues: ' + plan.auditIssueCount;
          if (plan.actions.length) {
            preview += '\n\nProposed operations:';
            for (const action of plan.actions) {
              preview += '\n• ' + actionLabels[action.id] + ' (' + action.paths.length + '): ' + action.paths.join(', ');
            }
          } else {
            preview += '\n\nNo safe automatic recovery operation is available.';
          }
          const blocked = plan.blocked;
          const blockedLines = [];
          if (blocked.missingPayloads) blockedLines.push('Missing IndexedDB payloads: ' + blocked.missingPayloads + ' (not reconstructed)');
          if (blocked.staleMetadata) blockedLines.push('Metadata without project files: ' + blocked.staleMetadata + ' (left untouched)');
          if (blocked.orphanPayloads) blockedLines.push('Orphan payloads: ' + blocked.orphanPayloads + ' (left untouched)');
          if (blocked.invalidMetadata) blockedLines.push('Invalid metadata records: ' + blocked.invalidMetadata + ' (left untouched)');
          if (blocked.invalidPayloads) blockedLines.push('Invalid payload records: ' + blocked.invalidPayloads + ' (left untouched)');
          if (blockedLines.length) preview += '\n\nManual review required:\n' + blockedLines.join('\n');
          await showAlert(preview, 'Storage recovery preview');
          if (!plan.applicable) return;
          const ok = await askProjectConfirm('Apply storage recovery',
            'Apply the non-destructive operations listed in the preview? IndexedDB updates are transactional. No orphan payloads or stale metadata will be deleted.',
            'Apply recovery');
          if (!ok) return;
          const result = await service.applyRecoveryPlan(project, storageAdapter, plan,
            plan.actions.map(action => action.id));
          renderFileTree();
          updateProjectExportCount();
          const audit = await service.auditProject(project, storageAdapter);
          await showAlert('Recovery completed.\nRegistered project metadata: ' + result.registered +
            '\nRestored editor cache entries: ' + result.hydrated +
            '\nApplied operations: ' + result.applied.join(', ') +
            '\nRemaining audit issues: ' + audit.issueCount,
            'Storage recovery');
        } catch (error) {
          await showAlert('Storage recovery failed: ' + (error && error.message ? error.message : error), 'Storage recovery');
        } finally {
          storageRecoveryBtn.disabled = false;
          storageRecoveryBtn.textContent = originalText;
        }
      });
    }
    if (storageAuditBtn) {
      storageAuditBtn.addEventListener('click', async function () {
        if (!storageAdapter || !globalThis.FleditorProjectStorage) {
          await showAlert('IndexedDB storage is not available in this browser session.', 'Storage diagnostics');
          return;
        }
        storageAuditBtn.disabled = true;
        const originalText = storageAuditBtn.textContent;
        storageAuditBtn.textContent = 'Checking…';
        try {
          // Audit is read-only: do not persist first, because persistence can
          // legitimately register missing project metadata and hide the issue.
          const report = await globalThis.FleditorProjectStorage.auditProject(project, storageAdapter);
          const sections = [
            ['Missing IndexedDB payloads', report.missingIndexedDbPayloads],
            ['Orphan IndexedDB payloads', report.orphanIndexedDbPayloads],
            ['Project files without metadata', report.projectFilesMissingMetadata],
            ['Project metadata without files', report.projectMetadataMissingFiles],
            ['IndexedDB files missing from editor cache', report.indexedDbCacheMissing],
            ['indexedDbPaths mismatches', report.indexedDbPathMismatches],
            ['Invalid metadata', report.invalidMetadata],
            ['Invalid IndexedDB payloads', report.invalidPayloads]
          ];
          let message = (report.ok ? 'Storage is consistent.' : 'Storage inconsistencies detected.') +
            '\nChecked: ' + report.checked.metadata + ' metadata, ' + report.checked.payloads +
            ' payloads, ' + report.checked.projectFiles + ' project files.' +
            '\nIssues: ' + report.issueCount;
          for (const [title, items] of sections) {
            if (!items.length) continue;
            message += '\n\n' + title + ' (' + items.length + '):\n' +
              items.slice(0, 12).map(item => typeof item === 'string' ? item : JSON.stringify(item)).join('\n');
            if (items.length > 12) message += '\n…and ' + (items.length - 12) + ' more';
          }
          await showAlert(message, 'Storage diagnostics');
        } catch (error) {
          await showAlert('Storage audit failed: ' + (error && error.message ? error.message : error), 'Storage diagnostics');
        } finally {
          storageAuditBtn.disabled = false;
          storageAuditBtn.textContent = originalText;
        }
      });
    }
    projectManageDialog.addEventListener('cancel', e => { e.preventDefault(); projectManageDialog.close(); });
    exportAll.addEventListener('click', function () {
      projectExportSelection = new Set(P.listFilePaths(project));
      renderProjectExportSelectionPreservingState();
    });
    exportNone.addEventListener('click', function () {
      projectExportSelection.clear();
      renderProjectExportSelectionPreservingState();
    });
    exportBtn.addEventListener('click', async function () {
      if (running) { await showAlert('Stop the runtime before exporting the project so SQLite changes are fully committed.', 'Export project'); return; }
      try {
        await saveCurrentFile();
        await persistProject();
        const paths = P.listFilePaths(project).filter(path => projectExportSelection.has(path));
        const entries = [];
        const manifestEntries = [];
        for (const path of paths) {
          let backend = 'project';
          let bytes;
          let kind = null;
          if (storageAdapter && globalThis.FleditorProjectStorage) {
            const metadata = await storageAdapter.getMetadata(project.projectId, path);
            if (metadata) { backend = metadata.storage; kind = metadata.kind || null; }
            bytes = await globalThis.FleditorProjectStorage.readArchiveBytes(project, storageAdapter, path);
          } else {
            bytes = projectValueToArchiveBytes(project.files[path]);
          }
          entries.push({ path, bytes });
          manifestEntries.push({ path, storage: backend, ...(kind ? { kind } : {}) });
        }
        if (!entries.length) return;
        entries.push({ path: PA.STORAGE_MANIFEST_PATH, bytes: PA.createStorageManifest(manifestEntries) });
        downloadProjectZip(entries);
        setStatus('project exported');
      } catch (error) {
        showAlert(error && error.message ? error.message : String(error), 'Export project');
      }
    });
    document.getElementById('projectImportZipBtn').addEventListener('click', function () {
      projectManageDialog.close();
      zipInput.value = '';
      zipInput.click();
    });
    document.getElementById('projectImportFilesBtn').addEventListener('click', function () {
      projectManageDialog.close();
      filesInput.value = '';
      filesInput.click();
    });
    document.getElementById('projectImportSqliteBtn').addEventListener('click', function () {
      projectManageDialog.close();
      sqliteInput.value = '';
      sqliteInput.click();
    });
    const newLmdbBtn = document.getElementById('projectNewLmdbBtn');
    if (newLmdbBtn) {
      newLmdbBtn.addEventListener('click', function () {
        projectManageDialog.close();
        handleCreateLmdbEnvironment();
      });
    }
    document.getElementById('projectImportFolderBtn').addEventListener('click', function () {
      projectManageDialog.close();
      folderInput.value = '';
      folderInput.click();
    });
    zipInput.addEventListener('change', function () { handleZipImport(zipInput.files && zipInput.files[0]); });
    filesInput.addEventListener('change', function () { handleLooseFileImport(filesInput.files, false); });
    sqliteInput.addEventListener('change', function () { handleSqliteImport(sqliteInput.files && sqliteInput.files[0]); });
    folderInput.addEventListener('change', function () { handleLooseFileImport(folderInput.files, true); });
    document.getElementById('projectEmptyBtn').addEventListener('click', async function () {
      if (running) { await showAlert('Stop the runtime before emptying the project.', 'Empty project'); return; }
      const ok = await askProjectConfirm('Empty project', 'Remove all project files and start with a blank main.fl? This cannot be undone.', 'Empty project');
      if (!ok) return;
      if (running) { await showAlert('Stop the runtime before emptying the project.', 'Empty project'); return; }
      const previousProjectId = project.projectId;
      if (storageAdapter && previousProjectId) {
        try { await storageAdapter.deleteProject(previousProjectId); }
        catch (error) { await showAlert('Could not clear stored files: ' + error.message, 'Empty project'); return; }
      }
      project.projectId = P.createProjectId();
      project.indexedDbPaths = [];
      project.sqliteDatabasePaths = [];
      project.lmdbEnvironmentPaths = [];
      project.files = { [P.DEFAULT_MAIN]: '#main\n  OK\n' };
      project.dirs = [];
      project.openPath = P.DEFAULT_MAIN;
      await persistProject();
      loadFileIntoEditor(P.DEFAULT_MAIN);
      renderFileTree();
      projectManageDialog.close();
      setStatus('project emptied');
    });
    document.getElementById('projectRestoreBtn').addEventListener('click', function () {
      projectManageDialog.close();
      onResetProjectClick();
    });
  }

  function openProjectManagement() {
    prepareProjectManagement();
    renderProjectExportSelection();
    projectManageDialog.showModal();
  }

  let newFileModalResolve = null;

  function initNewFileModal() {
    const dialog = document.getElementById('newFileModal');
    const form = document.getElementById('newFileModalForm');
    const pathInput = document.getElementById('newFileModalPath');
    const binaryCheck = document.getElementById('newFileModalBinary');
    const storageSelect = document.getElementById('newFileModalStorage');
    const cancelBtn = document.getElementById('newFileModalCancel');
    if (!dialog || !form || !pathInput || !binaryCheck) {
      return;
    }
    form.addEventListener('submit', function (e) {
      e.preventDefault();
      const raw = pathInput.value;
      const isBinary = binaryCheck.checked;
      const backend = storageSelect ? storageSelect.value : 'project';
      const resolve = newFileModalResolve;
      newFileModalResolve = null;
      dialog.close();
      if (resolve) {
        window.requestAnimationFrame(function () {
          resolve({ path: raw, binary: isBinary, backend: backend });
        });
      }
    });
    cancelBtn.addEventListener('click', function () {
      dialog.close();
      const resolve = newFileModalResolve;
      newFileModalResolve = null;
      if (resolve) {
        resolve(null);
      }
    });
    dialog.addEventListener('cancel', function (e) {
      e.preventDefault();
      dialog.close();
      const resolve = newFileModalResolve;
      newFileModalResolve = null;
      if (resolve) {
        resolve(null);
      }
    });
  }

  function showNewFileModal() {
    return new Promise(function (resolve) {
      const dialog = document.getElementById('newFileModal');
      const pathInput = document.getElementById('newFileModalPath');
      const binaryCheck = document.getElementById('newFileModalBinary');
      const storageSelect = document.getElementById('newFileModalStorage');
      if (!dialog || !pathInput || !binaryCheck) {
        resolve(null);
        return;
      }
      pathInput.value = 'main.fl';
      binaryCheck.checked = false;
      if (storageSelect) {
        const indexedDbOption = storageSelect.querySelector('option[value="indexeddb"]');
        if (indexedDbOption) indexedDbOption.disabled = !(storageAdapter && globalThis.FleditorProjectStorage);
        storageSelect.value = 'project';
      }
      newFileModalResolve = resolve;
      dialog.showModal();
      pathInput.focus();
      pathInput.select();
    });
  }

  function initialTextContentForPath(path) {
    if (path.endsWith('.fl')) {
      return '#main\n  OK\n';
    }
    return '';
  }

  async function onNewFile() {
    const choice = await showNewFileModal();
    if (!choice) {
      return;
    }
    const norm = P.normalizePath(choice.path);
    if (!norm) {
      await showAlert('Invalid path.', 'New file');
      return;
    }
    if (Object.prototype.hasOwnProperty.call(project.files, norm)) {
      await showAlert('File already exists.', 'New file');
      return;
    }
    if (hasOpenFile() && dirty) {
      flushEditorToProject();
      dirty = false;
    }
    P.ensureParentDirs(project, norm);
    const initialValue = choice.binary
      ? P.bytesToProjectValueBinary(H.newEmptyBinaryBuffer())
      : initialTextContentForPath(norm);
    try {
      if (choice.backend === 'indexeddb' && (!storageAdapter || !globalThis.FleditorProjectStorage)) {
        throw new Error('IndexedDB storage is not available.');
      }
      if (storageAdapter && globalThis.FleditorProjectStorage) {
        await globalThis.FleditorProjectStorage.createFile(project, storageAdapter, norm, initialValue, choice.backend || 'project');
      } else {
        project.files[norm] = initialValue;
        await persistProject();
      }
    } catch (error) {
      await showAlert('Could not create file: ' + error.message, 'New file');
      return;
    }
    expandAncestorDirsForPath(norm);
    await persistProject();
    loadFileIntoEditor(norm);
    renderFileTree();
    window.requestAnimationFrame(function () {
      renderFileTree();
    });
  }

  async function onNewFolder() {
    const raw = await showPrompt({
      title: 'New folder',
      message: 'Folder path (e.g. lib):',
      defaultValue: 'lib',
    });
    if (raw == null) {
      return;
    }
    const norm = P.normalizePath(raw);
    if (!norm) {
      await showAlert('Invalid folder path.', 'New folder');
      return;
    }
    project.dirs = project.dirs || [];
    if (!project.dirs.includes(norm)) {
      project.dirs.push(norm);
      persistProject();
      renderFileTree();
    }
  }

  function updateUndoRedoButtons() {
    if (!cm || !undoBtn || !redoBtn) {
      return;
    }
    if (editorViewMode === 'binary' || editorViewMode === 'csv' || editorViewMode === 'jsonl') {
      undoBtn.disabled = true;
      redoBtn.disabled = true;
      return;
    }
    const hist = cm.historySize ? cm.historySize() : { undo: 0, redo: 0 };
    undoBtn.disabled = !hist.undo;
    redoBtn.disabled = !hist.redo;
  }

  function initIoModal() {
    ioDialog = document.getElementById('ioModal');
    ioForm = document.getElementById('ioModalForm');
    ioTitle = document.getElementById('ioModalTitle');
    ioHint = document.getElementById('ioModalHint');
    ioInput = document.getElementById('ioModalInput');
    ioCancelBtn = document.getElementById('ioModalCancel');
    if (!ioDialog || !ioForm || !ioInput) {
      return;
    }

    ioForm.addEventListener('submit', function (e) {
      e.preventDefault();
      submitIoModal();
    });
    ioCancelBtn.addEventListener('click', function () {
      dismissIoModal(null);
    });
    ioDialog.addEventListener('cancel', function (e) {
      e.preventDefault();
      dismissIoModal(null);
    });
  }

  function submitIoModal() {
    if (!ioPendingWake) {
      ioDialog.close();
      return;
    }
    const raw = ioInput.value;
    if (ioCharMode) {
      if (raw.length === 0) {
        dismissIoModal(null);
        return;
      }
      const ch = raw.charAt(0);
      if (term) term.write(ch);
      finishIoWake(ch, IO_OK);
      return;
    }
    dismissIoModal(raw);
  }

  function dismissIoModal(value) {
    if (!ioPendingWake) {
      if (ioDialog.open) ioDialog.close();
      return;
    }
    if (value === null) {
      finishIoWake('', IO_PANIC_EOF);
      return;
    }
    if (!ioAllowEmpty && value.trim() === '') {
      finishIoWake('', IO_PANIC_CANCEL);
      return;
    }
    if (term) term.write(value + '\r\n');
    finishIoWake(value, IO_OK);
  }

  function truncateIoPrompt(text) {
    const s = (text || '').trim();
    if (s.length <= IO_PROMPT_MAX) {
      return s;
    }
    return s.slice(0, IO_PROMPT_MAX) + '…';
  }

  function formatLineModalTitle(prompt, kind) {
    const suffix = IO_KIND_SUFFIX[kind] || ' (ln)';
    const p = truncateIoPrompt(prompt);
    if (!p) {
      return 'Input:' + suffix;
    }
    return p + suffix;
  }

  function formatCharModalTitle(prompt) {
    const p = truncateIoPrompt(prompt);
    if (!p) {
      return 'Input:';
    }
    return p;
  }

  function parseNeedLineHook(allowEmpty, a, b, c) {
    if (typeof a === 'function') {
      return { allowEmpty: allowEmpty, prompt: '', kind: 0, wake: a };
    }
    return { allowEmpty: allowEmpty, prompt: a || '', kind: b | 0, wake: c };
  }

  function parseNeedCharHook(a, b) {
    if (typeof a === 'function') {
      return { prompt: '', wake: a };
    }
    return { prompt: a || '', wake: b };
  }

  function finishIoWake(line, status) {
    const wake = ioPendingWake;
    ioPendingWake = null;
    ioCharMode = false;
    ioLineBuffer = '';
    if (ioDialog && ioDialog.open) {
      ioDialog.close();
    }
    setStatus('running');
    if (wake) wake(line, status);
  }

  function submitTerminalLine() {
    if (!ioPendingWake || ioCharMode) {
      return;
    }
    if (term) {
      term.write('\r\n');
    }
    const line = ioLineBuffer;
    ioLineBuffer = '';
    if (!ioAllowEmpty && line.trim() === '') {
      finishIoWake('', IO_PANIC_CANCEL);
      return;
    }
    finishIoWake(line, IO_OK);
  }

  function programInputUsesTerminal() {
    const prefs = FleditorSettings.getTerminalPrefs();
    return prefs.programInput !== 'modal';
  }

  function cancelTerminalIoInput() {
    ioLineBuffer = '';
    if (term) {
      term.write('\r\n');
    }
    finishIoWake('', IO_PANIC_CANCEL);
  }

  let uibashWasmTerminalLease = 0;
  /** UTF-8 already forwarded during the active IME composition (prefix of e.data). */
  let uibashImeSent = '';
  /** Full IME string xterm may resend via onData after compositionend; dedupe once. */
  let uibashImeDedupeOnData = '';
  let uibashImeHooksInstalled = false;

  function uibashResetImeState() {
    uibashImeSent = '';
    uibashImeDedupeOnData = '';
  }

  function uibashForwardInputToWasm(data) {
    if (!data || !uibashWasmTerminalLease || !wasmModule || !wasmModule.HEAPU8 ||
        typeof wasmModule._flat_wasm_uibash_input !== 'function') {
      return;
    }
    const bytes = new TextEncoder().encode(data);
    if (!bytes.length) return;
    const ptr = wasmModule._malloc(bytes.length);
    if (!ptr) return;
    try {
      wasmModule.HEAPU8.set(bytes, ptr);
      wasmModule._flat_wasm_uibash_input(uibashWasmTerminalLease, ptr, bytes.length);
    } finally {
      wasmModule._free(ptr);
    }
  }

  function uibashImeFlushCompositionData(composed) {
    if (!uibashWasmTerminalLease) return;
    if (composed == null) composed = '';
    let delta;
    if (composed.startsWith(uibashImeSent)) {
      delta = composed.slice(uibashImeSent.length);
    } else {
      let common = 0;
      const n = Math.min(composed.length, uibashImeSent.length);
      while (common < n && composed.charCodeAt(common) === uibashImeSent.charCodeAt(common)) {
        common += 1;
      }
      delta = composed.slice(common);
    }
    uibashImeSent = composed;
    if (delta) uibashForwardInputToWasm(delta);
  }

  function uibashHandleWasmTerminalData(data) {
    if (!uibashWasmTerminalLease) return false;
    let chunk = data;
    if (uibashImeDedupeOnData) {
      if (chunk === uibashImeDedupeOnData) {
        uibashImeDedupeOnData = '';
        return true;
      }
      if (chunk.startsWith(uibashImeDedupeOnData)) {
        chunk = chunk.slice(uibashImeDedupeOnData.length);
        uibashImeDedupeOnData = '';
      } else {
        uibashImeDedupeOnData = '';
      }
    }
    if (chunk) uibashForwardInputToWasm(chunk);
    return true;
  }

  function uibashInstallImeHooks() {
    if (!term || !term.textarea || uibashImeHooksInstalled) return;
    const ta = term.textarea;
    const capture = { capture: true };
    ta.addEventListener('compositionstart', function () {
      if (!uibashWasmTerminalLease) return;
      uibashResetImeState();
    }, capture);
    ta.addEventListener('compositionupdate', function (e) {
      if (!uibashWasmTerminalLease) return;
      uibashImeFlushCompositionData(e.data || '');
    }, capture);
    ta.addEventListener('compositionend', function (e) {
      if (!uibashWasmTerminalLease) return;
      uibashImeFlushCompositionData(e.data || '');
      if (uibashImeSent) uibashImeDedupeOnData = uibashImeSent;
      uibashImeSent = '';
    }, capture);
    uibashImeHooksInstalled = true;
  }

  function handleTerminalIoData(data) {
    if (!programInputUsesTerminal() || !ioPendingWake || !term) {
      return;
    }

    if (data === '\x1b') {
      cancelTerminalIoInput();
      return;
    }

    if (ioCharMode) {
      if (data === '\x03') {
        term.write('^C\r\n');
        finishIoWake('', IO_PANIC_EOF);
        return;
      }
      if (data === '\r' || data === '\n') {
        finishIoWake('', IO_PANIC_CANCEL);
        return;
      }
      if (data.charCodeAt(0) === 27) {
        cancelTerminalIoInput();
        return;
      }
      const ch = data.charAt(0);
      if (!ch) {
        return;
      }
      term.write(ch);
      finishIoWake(ch, IO_OK);
      return;
    }

    let i = 0;
    while (i < data.length) {
      const ch = data[i];
      if (ch === '\r') {
        i += 1;
        if (i < data.length && data[i] === '\n') {
          i += 1;
        }
        submitTerminalLine();
        return;
      }
      if (ch === '\n') {
        i += 1;
        submitTerminalLine();
        return;
      }
      if (ch === '\x03') {
        term.write('^C\r\n');
        ioLineBuffer = '';
        finishIoWake('', IO_PANIC_EOF);
        return;
      }
      if (ch === '\x7f' || ch === '\b') {
        if (ioLineBuffer.length > 0) {
          ioLineBuffer = ioLineBuffer.slice(0, -1);
          term.write('\b \b');
        }
        i += 1;
        continue;
      }
      if (ch === '\x1b') {
        const seqStart = i + 1;
        i += 1;
        while (i < data.length && !/[A-Za-z~]/.test(data[i])) {
          i += 1;
        }
        if (i < data.length) {
          i += 1;
          continue;
        }
        if (seqStart >= data.length) {
          cancelTerminalIoInput();
          return;
        }
        continue;
      }
      if (ch.charCodeAt(0) < 32) {
        i += 1;
        continue;
      }
      ioLineBuffer += ch;
      term.write(ch);
      i += 1;
    }
  }

  function openTerminalIo(options) {
    if (!term) {
      options.wake('', IO_PANIC_EOF);
      setStatus('running');
      return;
    }

    ioPendingWake = options.wake;
    ioAllowEmpty = !!options.allowEmpty;
    ioCharMode = !!options.charMode;
    ioLineBuffer = '';
    setTerminalOpen(true);
    scheduleLayoutRefresh();
    term.focus();
    if (options.charMode) {
      setStatus('type a character in the terminal');
    } else if (options.allowEmpty) {
      setStatus('waiting input in terminal (Enter, empty ok)');
    } else {
      setStatus('waiting input in terminal');
    }
  }

  function showProgramInputModal(options) {
    if (!ioDialog || !ioInput) {
      openTerminalIo(options);
      return;
    }

    ioPendingWake = options.wake;
    ioAllowEmpty = !!options.allowEmpty;
    ioCharMode = !!options.charMode;
    ioLineBuffer = '';
    if (ioTitle) {
      ioTitle.textContent = options.title || 'Program input';
    }
    if (ioHint) {
      ioHint.hidden = true;
      ioHint.textContent = '';
    }
    ioInput.value = '';
    ioInput.maxLength = options.charMode ? 8 : 8000;
    ioDialog.showModal();
    ioInput.focus();
    ioInput.select();
    if (options.charMode) {
      setStatus('waiting input (dialog)');
    } else if (options.allowEmpty) {
      setStatus('waiting input (dialog, empty ok)');
    } else {
      setStatus('waiting input (dialog)');
    }
  }

  function openProgramIo(options) {
    if (programInputUsesTerminal()) {
      openTerminalIo(options);
    } else {
      showProgramInputModal(options);
    }
  }

  function getCodeMapSelection() {
    if (!cm || !codeMapModel || !currentOpenPath()) return null;
    const cursor = cm.getCursor();
    const line = cursor.line + 1;
    const path = currentOpenPath();
    const block = codeMapModel.blocks.filter(function (item) {
      return item.file === path && line >= item.startLine && line <= item.endLine;
    }).sort(function (a, b) {
      const spanA = a.endLine - a.startLine;
      const spanB = b.endLine - b.startLine;
      return spanA - spanB || b.startLine - a.startLine;
    })[0];
    return block ? block.id : null;
  }

  function setCodeMapVisible(visible) {
    if (!cm || !codeMapView || !codeMapBtn) return;
    codeMapVisible = !!visible;
    const wrapper = cm.getWrapperElement();
    wrapper.hidden = codeMapVisible;
    codeMapView.hidden = !codeMapVisible;
    codeMapBtn.textContent = codeMapVisible ? 'Editor' : 'Code Map';
    codeMapBtn.title = codeMapVisible ? 'Return to source editor' : 'Show block transfer map';
    if (codeMapVisible) {
      flushEditorToProject();
      const openPath = currentOpenPath();
      const mapEntry = openPath && /\.fl$/i.test(openPath)
        ? openPath
        : (project.files[P.DEFAULT_MAIN] != null
          ? P.DEFAULT_MAIN
          : Object.keys(project.files).find(function (path) { return /\.fl$/i.test(path) && typeof project.files[path] === 'string'; }));
      codeMapModel = FleditorBlockAnalyzer.analyze(project.files, mapEntry || P.DEFAULT_MAIN);
      FleditorCodeMap.render(codeMapView, codeMapModel, function (block) {
        navigateToBlock(block, block.startLine);
      }, function (edge) {
        const source = codeMapModel.blocks.find(function (block) { return block.id === edge.from; });
        if (source) navigateToBlock(source, edge.lines.length ? edge.lines[0] : source.startLine);
      });
      FleditorCodeMap.setSelectedNode(getCodeMapSelection(), true);
    } else {
      cm.refresh();
      cm.focus();
    }
  }

  async function navigateToBlock(block, lineNumber) {
    if (!block || !block.file) return;
    if (codeMapVisible) setCodeMapVisible(false);
    if (currentOpenPath() !== block.file) await openFile(block.file);
    if (currentOpenPath() !== block.file || editorViewMode !== 'flatl') return;
    const line = Math.max(0, Math.min(cm.lineCount() - 1, (lineNumber || block.startLine || 1) - 1));
    if (blockNavigationMark) {
      cm.removeLineClass(blockNavigationMark.line, 'background', 'cm-fl-block-target');
      blockNavigationMark = null;
    }
    cm.setCursor({ line: line, ch: 0 });
    cm.scrollIntoView({ line: line, ch: 0 }, 120);
    cm.addLineClass(line, 'background', 'cm-fl-block-target');
    blockNavigationMark = { line: line };
    window.setTimeout(function () {
      if (blockNavigationMark && blockNavigationMark.line === line) {
        cm.removeLineClass(line, 'background', 'cm-fl-block-target');
        blockNavigationMark = null;
      }
    }, 1400);
    cm.focus();
  }

  async function initEditor() {
    const hadProject = !!localStorage.getItem(P.PROJECT_KEY);
    const hadLegacy = !!localStorage.getItem(P.LEGACY_KEY);
    project = P.loadProject();
    if (!hadProject && !hadLegacy) {
      await P.hydrateProjectExamples(project);
      P.saveProject(project);
    }
    // Stage 825: attach a stable project identity to the per-file storage
    // registry. Storage initialization is non-destructive; on unsupported
    // browsers the existing project filesystem remains usable.
    try {
      const Storage = globalThis.FleditorStorage;
      if (Storage && typeof Storage.IndexedDbFileStorage === 'function') {
        storageAdapter = new Storage.IndexedDbFileStorage();
        const report = await P.ensureStorageMetadata(project, storageAdapter);
        if (report.registered) {
          console.info('[storage] registered project-backed files:', report.registered);
        }
        const hydrated = await globalThis.FleditorProjectStorage.hydrateIndexedDbFiles(project, storageAdapter);
        if (hydrated.hydrated) {
          console.info('[storage] hydrated IndexedDB-backed project files:', hydrated.hydrated);
        }
        if (globalThis.FleditorDbslStorage && typeof globalThis.FleditorDbslStorage.recoverProject === 'function') {
          const recovered = await globalThis.FleditorDbslStorage.recoverProject(project, storageAdapter);
          if (recovered.recovered) {
            console.info('[storage] recovered pending SQLite project commits:', recovered.recovered);
          }
        }
        if (globalThis.FleditorDblmStorage && typeof globalThis.FleditorDblmStorage.recoverProject === 'function') {
          const lmdbRecovered = await globalThis.FleditorDblmStorage.recoverProject(project, storageAdapter);
          if (lmdbRecovered.recovered) {
            console.info('[storage] recovered pending LMDB project commits:', lmdbRecovered.recovered);
          }
        }
        await globalThis.FleditorProjectStorage.persistProject(project, storageAdapter);
      }
    } catch (storageError) {
      storageAdapter = null;
      console.warn('[storage] initialization deferred; project filesystem remains active:', storageError);
    }
    cm = CodeMirror.fromTextArea(document.getElementById('code'), {
      lineNumbers: true,
      theme: 'flatl-dark',
      mode: 'flatl',
      indentUnit: 2,
      tabSize: 2,
    });
    let open = currentOpenPath();
    if (open && fleditorIsDatabaseAssetPath(open)) {
      const editable = P.listFilePaths(project).filter(path => !fleditorIsDatabaseAssetPath(path));
      if (editable.length) {
        open = editable.find(path => path === P.DEFAULT_MAIN) || editable.find(path => /\.fl$/i.test(path)) || editable[0];
      } else {
        open = P.DEFAULT_MAIN;
        if (fleditorIsDatabaseAssetPath(open)) open = 'project-main.fl';
        while (Object.prototype.hasOwnProperty.call(project.files, open)) open = 'project-' + open;
        project.files[open] = P.DEFAULT_SOURCE;
      }
      project.openPath = open;
      if (storageAdapter && globalThis.FleditorProjectStorage) {
        await globalThis.FleditorProjectStorage.persistProject(project, storageAdapter);
      } else {
        P.saveProject(project);
      }
    }
    if (open && project.files[open] != null) {
      loadFileIntoEditor(open);
    } else {
      cm.setValue(project.files[open] || P.DEFAULT_SOURCE);
      updateEditorHeader();
    }
    cm.on('change', function () {
      if (suppressChange) {
        return;
      }
      if (editorViewMode === 'binary') {
        return;
      }
      if (isCsvSessionActive()) {
        recomputeCsvDirty();
        updateUndoRedoButtons();
        return;
      }
      if (isJsonlSessionActive()) {
        recomputeJsonlDirty();
        updateUndoRedoButtons();
        return;
      }
      if (textSession && editorViewMode === 'plaintext') {
        recomputeTextDirty();
        updateUndoRedoButtons();
        return;
      }
      setDirty(true);
      updateUndoRedoButtons();
    });
    cm.on('keydown', function (_cm, e) {
      if ((e.ctrlKey || e.metaKey) && e.key === 's') {
        e.preventDefault();
        saveCurrentFile();
      }
    });
    updateUndoRedoButtons();
    initFileTreeOpen();
    renderFileTree();
    updateEditorHeader();
    updateEditorEmptyState();
  }

  function initTerminal() {
    const tokens = FleditorTheme.effectiveTokens(FleditorTheme.loadThemeState());
    const tPrefs = FleditorSettings.getTerminalPrefs();
    term = new Terminal({
      theme: FleditorTheme.xtermThemeFromTokens(tokens),
      fontFamily: 'ui-monospace, Menlo, Consolas, monospace',
      fontSize: tPrefs.fontSize,
      cursorBlink: true,
      convertEol: true,
    });
    const host = document.getElementById('terminalHost');
    term.open(host);
    host.addEventListener('mousedown', function () {
      term.focus();
    });
    term.onData(function (data) {
      if (uibashHandleWasmTerminalData(data)) return;
      handleTerminalIoData(data);
    });
    uibashInstallImeHooks();
    scheduleLayoutRefresh();
  }

  function wasmModuleConfig() {
    return {
      locateFile: (p) => (p.endsWith('.wasm') ? 'wasm/' + p : p),
      flatWasmOnStdout: function (u8) {
        const text = new TextDecoder().decode(u8);
        if (term) term.write(text);
      },
      flatWasmOnStderr: function (u8) {
        const text = new TextDecoder().decode(u8);
        if (term) term.write('\x1b[90m' + text + '\x1b[0m');
      },
      flatWasmOnNeedLine: function (allowEmpty, prompt, kind, wake) {
        const io = parseNeedLineHook(allowEmpty, prompt, kind, wake);
        openProgramIo({
          title: formatLineModalTitle(io.prompt, io.kind),
          allowEmpty: io.allowEmpty,
          charMode: false,
          wake: io.wake,
        });
      },
      flatWasmOnNeedChar: function (prompt, wake) {
        const io = parseNeedCharHook(prompt, wake);
        openProgramIo({
          title: formatCharModalTitle(io.prompt),
          allowEmpty: false,
          charMode: true,
          wake: io.wake,
        });
      },
      flatWasmUibashAcquire: function (termId) {
        if (!term || uibashWasmTerminalLease) return 0;
        uibashWasmTerminalLease = termId | 0;
        uibashResetImeState();
        uibashInstallImeHooks();
        if (term.element) term.element.classList.add('uibash-input-active');
        return 1;
      },
      flatWasmUibashRelease: function (termId) {
        if (!term || !uibashWasmTerminalLease || uibashWasmTerminalLease !== (termId | 0)) return 0;
        term.write('\x1b[0m');
        uibashWasmTerminalLease = 0;
        uibashResetImeState();
        if (term.element) term.element.classList.remove('uibash-input-active');
        return 1;
      },
      flatWasmUibashGetSize: function (termId) {
        if (!term || !uibashWasmTerminalLease || uibashWasmTerminalLease !== (termId | 0)) return null;
        return { rows: term.rows | 0, columns: term.cols | 0 };
      },
    };
  }

  function loadScript(src) {
    return new Promise((resolve, reject) => {
      const s = document.createElement('script');
      s.src = src;
      s.onload = () => resolve();
      s.onerror = () => reject(new Error('failed to load ' + src));
      document.body.appendChild(s);
    });
  }

  function attachWasmHooks(Module) {
    const cfg = wasmModuleConfig();
    Module.flatWasmOnStdout = cfg.flatWasmOnStdout;
    Module.flatWasmOnStderr = cfg.flatWasmOnStderr;
    Module.flatWasmOnNeedLine = cfg.flatWasmOnNeedLine;
    Module.flatWasmOnNeedChar = cfg.flatWasmOnNeedChar;
    Module.flatWasmUibashAcquire = cfg.flatWasmUibashAcquire;
    Module.flatWasmUibashRelease = cfg.flatWasmUibashRelease;
    Module.flatWasmUibashGetSize = cfg.flatWasmUibashGetSize;
    Module.locateFile = cfg.locateFile;
    return Module;
  }

  function getWasmToolchainVersion() {
    if (!wasmModule) {
      return null;
    }
    try {
      return wasmModule.ccall('flat_wasm_toolchain_version', 'string', [], []);
    } catch (_e) {
      return null;
    }
  }

  function getWasmMods() {
    if (!wasmModule) {
      return null;
    }
    try {
      if (typeof wasmModule._flat_wasm_mods === 'function') {
        return wasmModule.ccall('flat_wasm_mods', 'string', [], []);
      }
      return null;
    } catch (_e) {
      return null;
    }
  }

  async function loadWasm() {
    if (wasmLoadPromise) {
      return wasmLoadPromise;
    }
    wasmLoadPromise = (async () => {
      if (typeof FlatLModule !== 'function') {
        try {
          /* bust browser cache when wasm toolchain is rebuilt */
          await loadScript('wasm/flatl.js?v=dbsl-named-memory-1');
        } catch (_e) {
          showBanner('WASM not built. Run: make -f Makefile.wasm fleditor-wasm');
          return null;
        }
      }
      if (typeof FlatLModule !== 'function') {
        showBanner('WASM not built. Run: make -f Makefile.wasm fleditor-wasm');
        return null;
      }
      try {
        const cfg = wasmModuleConfig();
        const Module = await FlatLModule(cfg);
        Module.noExitRuntime = true;
        return attachWasmHooks(Module);
      } catch (e) {
        showBanner('WASM init failed: ' + e.message);
        wasmLoadPromise = null;
        return null;
      }
    })();
    return wasmLoadPromise;
  }

  function isCompileErrorMessage(msg) {
    if (!msg) {
      return false;
    }
    return (
      msg.startsWith('flc:') ||
      msg.includes('use:') ||
      msg.includes('parse') ||
      msg.includes('link') ||
      msg.includes('compile') ||
      msg.includes('cannot open') ||
      msg.includes('cannot read')
    );
  }

  function applyWasmRunLimits(Module) {
    const p = FleditorSettings.getTerminalPrefs();
    const maxJumps = (p.maxJumps >>> 0) || 0;
    const maxSteps = (p.maxSteps >>> 0) || 0;
    const noJump = p.noJumpLimit ? 1 : 0;
    try {
      if (typeof Module._flat_wasm_set_run_limits === 'function') {
        Module._flat_wasm_set_run_limits(maxJumps, maxSteps, noJump);
      }
    } catch (_e) {
      /* older wasm without export or signature mismatch */
    }
  }

  async function runProjectEntry(Module, entryPath) {
    const errBuf = Module._malloc(4096);
    Module.setValue(errBuf, 0, 'i8');
    attachWasmHooks(Module);
    applyWasmRunLimits(Module);
    try {
      FleditorSettings.applyEnvToWasm(Module);
    } catch (_envErr) {
      /* older UI / wasm without env exports */
    }
    try {
      FleditorSettings.applyPathToWasm(Module);
    } catch (_pathErr) {
      /* older UI / wasm without path exports */
    }
    if (!FleditorSettings.applyNetworkingToWasm(Module)) {
      term.write('\r\n[networking error] could not apply virtual network settings; rebuild FLEditor WASM.\r\n');
      Module._free(errBuf);
      setStatus('error');
      return {
        exitCode: 1,
        compileFailed: false,
        termination: FLAT_TERM.ERROR,
        panicDetail: 'virtual network configuration failed',
      };
    }
    try {
      const enabled = !FleditorSettings.getMonitoringPrefs || FleditorSettings.getMonitoringPrefs().enabled !== false;
      Module.ccall('flat_wasm_monitoring_set_enabled', null, ['number'], [enabled ? 1 : 0]);
      Module.ccall('flat_wasm_task_history_reset', null, [], []);
    } catch (_monitoringConfigError) { /* older WASM builds remain usable */ }
    setStatus('running');
    const memPath = P.memfsEntryPath(entryPath);
    let runRc = Module.ccall(
      'flat_wasm_run_entry',
      'number',
      ['string', 'number', 'number'],
      [memPath, errBuf, 4096],
      { async: true }
    );
    if (runRc != null && typeof runRc.then === 'function') {
      runRc = await runRc;
    }

    let termination = FLAT_TERM.UNKNOWN;
    try {
      termination = Module.ccall('flat_wasm_get_last_termination', 'number', [], []);
    } catch (_e) {
      /* older wasm without export */
    }

    let panicDetail = '';
    try {
      panicDetail = Module.ccall('flat_wasm_get_last_panic', 'string', [], []) || '';
    } catch (_e2) {
      /* older wasm without export */
    }

    const logicalFail =
      runRc === 2 &&
      (termination === FLAT_TERM.FAIL || termination === FLAT_TERM.UNKNOWN);

    let compileFailed = false;
    if (runRc !== 0 && !logicalFail) {
      const msg = Module.UTF8ToString(errBuf);
      if (isCompileErrorMessage(msg)) {
        compileFailed = true;
        term.write('\r\n[compile/link error] ' + msg + '\r\n');
      } else if (msg) {
        const tag =
          termination === FLAT_TERM.PANIC
            ? 'panic'
            : termination === FLAT_TERM.ERROR
              ? 'error'
              : 'run';
        term.write('\r\n[' + tag + '] ' + msg + '\r\n');
      } else if (panicDetail) {
        term.write('\r\n[panic] ' + panicDetail + '\r\n');
      } else {
        term.write('\r\n[error] program failed (exit ' + runRc + ')\r\n');
      }
    }
    Module._free(errBuf);
    return {
      exitCode: runRc,
      compileFailed: compileFailed,
      termination: termination,
      panicDetail: panicDetail,
    };
  }

  function currentProjectSource(path) {
    const norm = P.normalizePath(path);
    if (hasOpenFile() && currentOpenPath() === norm && editorViewMode === 'flatl' && cm) {
      return cm.getValue();
    }
    return typeof project.files[norm] === 'string' ? project.files[norm] : null;
  }

  function fbDumpIsConnected() {
    if (!fbDumpText || !fbDumpSourceSnapshot) return false;
    const paths = Object.keys(fbDumpSourceSnapshot);
    for (let i = 0; i < paths.length; i += 1) {
      if (currentProjectSource(paths[i]) !== fbDumpSourceSnapshot[paths[i]]) return false;
    }
    return true;
  }

  function updateFbViewerConnection() {
    if (fbDumpConnection && fbDumpConnectionText) {
      fbDumpConnection.classList.remove(
        'fleditor-fbviewer-connection--empty',
        'fleditor-fbviewer-connection--connected',
        'fleditor-fbviewer-connection--disconnected'
      );
      if (!fbDumpText) {
        fbDumpConnection.classList.add('fleditor-fbviewer-connection--empty');
        fbDumpConnectionText.textContent = 'Not compiled';
        fbDumpConnection.title = 'No bytecode compiled';
      } else if (fbDumpIsConnected()) {
        fbDumpConnection.classList.add('fleditor-fbviewer-connection--connected');
        fbDumpConnectionText.textContent = 'Source matches bytecode';
        fbDumpConnection.title = 'Source matches the compiled bytecode. Click an instruction to open its source line.';
      } else {
        fbDumpConnection.classList.add('fleditor-fbviewer-connection--disconnected');
        fbDumpConnectionText.textContent = 'Source changed';
        fbDumpConnection.title = 'Source changed after compilation. Source navigation is disabled.';
      }
    }
    const connected = fbDumpIsConnected();
    if (fbViewerContent) {
      fbViewerContent.querySelectorAll('.fleditor-fbviewer-line--linked').forEach(function (row) {
        row.disabled = !connected;
        row.title = connected ? row.dataset.sourceTitle : 'Source changed after compilation';
      });
      fbViewerContent.querySelectorAll('.fleditor-fbviewer-instruction--linked').forEach(function (row) {
        if (!row.dataset.sourceTitle) row.dataset.sourceTitle = row.title;
        row.classList.toggle('fleditor-fbviewer-instruction--disconnected', !connected);
        row.title = connected ? row.dataset.sourceTitle : 'Source changed after compilation';
      });
    }
  }


  function formatMonitoringBytes(value) {
    const n = Math.max(0, Number(value) || 0);
    if (n < 1024) return n + ' B';
    if (n < 1024 * 1024) return (n / 1024).toFixed(1) + ' KiB';
    return (n / (1024 * 1024)).toFixed(2) + ' MiB';
  }

  function stopMonitoringTimers() {
    if (monitoringPollTimer !== null) {
      window.clearInterval(monitoringPollTimer);
      monitoringPollTimer = null;
    }
    if (monitoringMemoryTimer !== null) {
      window.clearInterval(monitoringMemoryTimer);
      monitoringMemoryTimer = null;
    }
  }

  function syncMonitoringTimers() {
    const shouldPoll = isMonitoringEnabled() && running;
    if (!shouldPoll) {
      stopMonitoringTimers();
      return;
    }
    if (monitoringPollTimer === null) {
      monitoringPollTimer = window.setInterval(function () {
        if (!running || !isMonitoringEnabled()) return;
        if (activeMonitoringSection === 'mq') refreshMonitoringMqStats();
        if (activeMonitoringSection === 'channels') refreshMonitoringChannelStats();
        if (activeMonitoringSection === 'network') refreshMonitoringNetworkStats();
        if (activeMonitoringSection === 'runtime' || activeMonitoringSection === 'tasks') refreshMonitoringRuntimeStats();
      }, 1000);
    }
    const needsMemoryPoll = activeMonitoringSection === 'memory';
    if (needsMemoryPoll && monitoringMemoryTimer === null) {
      monitoringMemoryTimer = window.setInterval(function () {
        if (running && isMonitoringEnabled() && activeMonitoringSection === 'memory') refreshMonitoringMemoryStats();
      }, 200);
    } else if (!needsMemoryPoll && monitoringMemoryTimer !== null) {
      window.clearInterval(monitoringMemoryTimer);
      monitoringMemoryTimer = null;
    }
  }

  function isMonitoringEnabled() { return monitoringEnabled; }

  function updateMonitoringPanel() {
    monitoringEnabled = !window.FleditorSettings || !window.FleditorSettings.getMonitoringPrefs ||
      window.FleditorSettings.getMonitoringPrefs().enabled !== false;
    const connected = running;
    if (monitoringConnection && monitoringConnectionText) {
      monitoringConnection.classList.toggle('fleditor-fbviewer-connection--connected', connected);
      monitoringConnection.classList.toggle('fleditor-fbviewer-connection--disconnected', !connected);
      monitoringConnection.classList.remove('fleditor-fbviewer-connection--empty');
      monitoringConnectionText.textContent = connected ? 'Connected' : 'Disconnected';
      monitoringConnection.title = connected ? 'FlatL program is running' : 'FlatL program is not running';
    }
    // Monitoring is independent from FbDump and remains visible while stopped.
    if (monitoringSections) monitoringSections.hidden = !monitoringEnabled;
    if (monitoringView) monitoringView.hidden = false;
    if (!monitoringEnabled) {
      const paused = '<strong>Monitoring paused</strong><span>Enable Monitoring in Settings to resume telemetry collection.</span>';
      ['monitoringMqSummary', 'monitoringChannelsSummary', 'monitoringRuntimeSummary', 'monitoringTasksSummary', 'monitoringNetworkSummary', 'monitoringMemorySummary'].forEach(function (id) {
        const el = document.getElementById(id); if (el) el.innerHTML = paused;
      });
      if (monitoringView) monitoringView.querySelectorAll('[data-monitoring-view]').forEach(function (view) {
        view.hidden = view.getAttribute('data-monitoring-view') !== activeMonitoringSection;
      });
      return;
    }
    selectMonitoringSection(activeMonitoringSection);
    if (!connected) {
      const summary = document.getElementById('monitoringNetworkSummary');
      if (summary) {
        summary.textContent = monitoringNetworkHasSnapshot
          ? 'Program disconnected · showing the last available network snapshot.'
          : 'Program disconnected · live network statistics are unavailable; no snapshot has been collected yet.';
      }
      updateMonitoringMemoryDisconnected();
    }
  }

  function selectMonitoringSection(section) {
    if (!isMonitoringEnabled()) { activeMonitoringSection = section; return; }
    const allowed = ['mq', 'network', 'runtime', 'tasks', 'channels', 'memory'];
    if (allowed.indexOf(section) < 0) return;
    activeMonitoringSection = section;
    syncMonitoringTimers();
    if (monitoringSections) {
      monitoringSections.querySelectorAll('[data-monitoring-section]').forEach(function (button) {
        const active = button.getAttribute('data-monitoring-section') === section;
        button.classList.toggle('is-active', active);
        button.setAttribute('aria-pressed', active ? 'true' : 'false');
      });
    }
    if (monitoringView) {
      monitoringView.querySelectorAll('[data-monitoring-view]').forEach(function (view) {
        view.hidden = view.getAttribute('data-monitoring-view') !== section;
      });
    }
    if (section === 'mq') refreshMonitoringMqStats();
    if (section === 'network') refreshMonitoringNetworkStats();
    if (section === 'memory') refreshMonitoringMemoryStats();
    if (section === 'runtime' || section === 'tasks') refreshMonitoringRuntimeStats();
    if (section === 'channels') refreshMonitoringChannelStats();
  }

  function refreshMonitoringMqStats() {
    if (!isMonitoringEnabled()) return;
    const summary = document.getElementById('monitoringMqSummary');
    const host = document.getElementById('monitoringMqQueues');
    if (!running || !wasmModule || !monitoringView) {
      if (summary) summary.innerHTML = '<strong>Message Queues</strong><span>' +
        (monitoringMqHasSnapshot ? 'Program disconnected · showing the last queue snapshot.' : 'Program disconnected · no MQ snapshot has been collected yet.') + '</span>';
      return;
    }
    try {
      const raw = wasmModule.ccall('flat_wasm_mq_stats_json', 'string', [], []);
      const data = raw ? JSON.parse(raw) : null;
      if (!data || !data.ok) throw new Error('MQ telemetry is unavailable');
      monitoringMqLastSnapshot = Array.isArray(data.queues) ? data.queues : [];
      monitoringMqHasSnapshot = true;
      if (summary) summary.innerHTML = '<strong>Message Queues</strong><span>' + monitoringMqLastSnapshot.length +
        ' active queue(s) · live runtime snapshot' + (data.truncated ? ' · display limited to first 64 queues' : '') + '</span>';
      if (!host) return;
      if (!monitoringMqLastSnapshot.length) {
        host.innerHTML = '<p class="fleditor-monitoring-muted">No queues have been created in this run yet.</p>';
        return;
      }
      host.innerHTML = monitoringMqLastSnapshot.map(function (q) {
        const n = function (v) { return String(Number(v) || 0); };
        return '<article><h3>Queue #' + n(q.id) + (q.isDlq ? ' · Dead Letter Queue' : '') + '</h3>' +
          '<dl><dt>Capacity</dt><dd>' + n(q.capacity) + '</dd><dt>Ready</dt><dd>' + n(q.ready) + '</dd>' +
          '<dt>In flight</dt><dd>' + n(q.inFlight) + '</dd><dt>Delayed retry</dt><dd>' + n(q.delayed) + '</dd>' +
          '<dt>No reply</dt><dd>' + n(q.noReply) + '</dd><dt>Total / available</dt><dd>' + n(q.total) + ' / ' + n(q.available) + '</dd>' +
          '<dt>Delivered</dt><dd>' + n(q.delivered) + '</dd><dt>ACK</dt><dd>' + n(q.acked) + '</dd>' +
          '<dt>NACK</dt><dd>' + n(q.nacked) + '</dd><dt>Failed / panicked</dt><dd>' + n(q.failed) + ' / ' + n(q.panicked) + '</dd>' +
          '<dt>Cancelled / retried</dt><dd>' + n(q.cancelled) + ' / ' + n(q.retried) + '</dd>' +
          '<dt>Retry scheduled / promoted / exhausted</dt><dd>' + n(q.retryScheduled) + ' / ' + n(q.retryPromoted) + ' / ' + n(q.retryExhausted) + '</dd>' +
          (q.isDlq ? '<dt>DLQ received / pending / requeued / discarded</dt><dd>' + n(q.dlqReceived) + ' / ' + n(q.dlqPending) + ' / ' + n(q.dlqRequeued) + ' / ' + n(q.dlqDiscarded) + '</dd>' : '') +
          '</dl></article>';
      }).join('');
    } catch (error) {
      if (summary) summary.innerHTML = '<strong>Message Queues</strong><span>Unable to read MQ telemetry: ' + String(error && error.message || error) + '</span>';
    }
  }

  function refreshMonitoringChannelStats() {
    if (!isMonitoringEnabled()) return;
    const summary = document.getElementById('monitoringChannelsSummary');
    const host = document.getElementById('monitoringChannelsList');
    if (!running || !wasmModule || !monitoringView) {
      if (summary) summary.innerHTML = '<strong>Shared Channels</strong><span>' +
        (monitoringChannelsHasSnapshot ? 'Program disconnected · showing the last channel snapshot.' : 'Program disconnected · no channel snapshot has been collected yet.') + '</span>';
      return;
    }
    try {
      const raw = wasmModule.ccall('flat_wasm_channel_stats_json', 'string', [], []);
      const data = raw ? JSON.parse(raw) : null;
      if (!data || !data.ok) throw new Error('Channel telemetry is unavailable');
      monitoringChannelsLastSnapshot = Array.isArray(data.channels) ? data.channels : [];
      monitoringChannelsHasSnapshot = true;
      if (summary) summary.innerHTML = '<strong>Shared Channels</strong><span>' + monitoringChannelsLastSnapshot.length +
        ' active channel(s) · live runtime snapshot' + (data.truncated ? ' · display limited to first 64 channels' : '') +
        ' · Channels are shared key/value stores, not message queues.</span>';
      if (!host) return;
      if (!monitoringChannelsLastSnapshot.length) {
        host.innerHTML = '<p class="fleditor-monitoring-muted">No channels have been created in this run yet.</p>';
        return;
      }
      host.innerHTML = monitoringChannelsLastSnapshot.map(function (c) {
        const n = function (v) { return String(Number(v) || 0); };
        return '<article><h3>Channel #' + n(c.id) + '</h3><dl>' +
          '<dt>Stored variables</dt><dd>' + n(c.variables) + '</dd>' +
          '<dt>Registered participants</dt><dd>' + n(c.participants) + '</dd>' +
          '<dt>Waiting tasks</dt><dd>' + n(c.waitingTasks) + '</dd>' +
          '<dt>Transaction</dt><dd>' + (c.transactionLocked ? 'Locked · owner task #' + n(c.transactionOwner) : 'Unlocked') + '</dd>' +
          '</dl></article>';
      }).join('');
    } catch (error) {
      if (summary) summary.innerHTML = '<strong>Shared Channels</strong><span>Unable to read channel telemetry: ' + String(error && error.message || error) + '</span>';
    }
  }

  function renderTaskDependencyGraph(activeTasks) {
    const host = document.getElementById('monitoringTaskDependencyGraph');
    const summary = document.getElementById('monitoringTaskDependencySummary');
    if (!host) return;
    const tasks = Array.isArray(activeTasks) ? activeTasks : [];
    const byId = new Map();
    tasks.forEach(function (task) { byId.set(Number(task.id), task); });
    const edges = tasks.map(function (task) {
      return { from: Number(task.id), to: Number(task.waitingOn) || 0 };
    }).filter(function (edge) { return edge.from > 0 && edge.to > 0; });

    // A cycle is a confirmed task deadlock only when every member is actively
    // WAITING on the next member in that same live cycle. Timer and Barrier
    // waits have no waitingOn task edge and therefore cannot form this cycle.
    const visiting = new Set();
    const visited = new Set();
    const stack = [];
    const cycles = [];
    function visit(id) {
      if (visiting.has(id)) {
        const start = stack.indexOf(id);
        if (start >= 0) {
          const cycle = stack.slice(start).concat(id);
          const cycleIds = cycle.slice(0, -1);
          const isDeadlock = cycleIds.every(function (cycleId) {
            const member = byId.get(cycleId);
            return !!member && Number(member.state) === 4 && Number(member.waitReason) === 4 &&
              Number(member.waitingOn) === cycle[(cycle.indexOf(cycleId) + 1) % cycleIds.length];
          });
          const key = cycleIds.slice().sort(function (a, b) { return a - b; }).join(':');
          if (!cycles.some(function (item) { return item.key === key; }))
            cycles.push({ key: key, ids: cycle, deadlock: isDeadlock });
        }
        return;
      }
      if (visited.has(id)) return;
      visiting.add(id);
      stack.push(id);
      const task = byId.get(id);
      const target = task ? Number(task.waitingOn) || 0 : 0;
      if (target && byId.has(target)) visit(target);
      stack.pop();
      visiting.delete(id);
      visited.add(id);
    }
    tasks.forEach(function (task) { visit(Number(task.id)); });

    if (summary) summary.innerHTML = '<strong>Task dependencies</strong><span>' +
      tasks.length + ' live task(s) · ' + edges.length + ' wait edge(s) · ' + cycles.length +
      ' cycle(s) · ' + cycles.filter(function (cycle) { return cycle.deadlock; }).length +
      ' confirmed deadlock(s) in the live snapshot</span>';
    if (!tasks.length) {
      host.innerHTML = '<p class="fleditor-monitoring-muted">No live tasks are available for the dependency graph.</p>';
      return;
    }
    host.innerHTML = tasks.map(function (task) {
      const id = Number(task.id);
      const target = Number(task.waitingOn) || 0;
      const targetKnown = target && byId.has(target);
      const state = ({1:'Created',2:'Runnable',3:'Running',4:'Waiting'})[Number(task.state)] || 'Active';
      const relation = !target ? '<p>No task dependency</p>' : (targetKnown ?
        '<p class="fleditor-task-dependency-edge">Task #' + id + ' → Task #' + target + '</p><button type="button" class="fleditor-io-btn" data-inspect-task-id="' + target + '">Inspect dependency</button>' :
        '<p class="fleditor-task-dependency-edge">Task #' + id + ' → Task #' + target + ' <span>(outside live snapshot)</span></p>');
      return '<article class="fleditor-task-dependency-node"><div><strong>Task #' + id + '</strong><span>' + state + '</span></div>' +
        relation + '<button type="button" class="fleditor-io-btn" data-inspect-task-id="' + id + '">Inspect task</button></article>';
    }).join('');
    if (cycles.length) {
      host.insertAdjacentHTML('beforeend', '<div class="fleditor-task-dependency-cycles' +
        (cycles.some(function (cycle) { return cycle.deadlock; }) ? ' has-deadlock' : '') +
        '"><strong>Wait-cycle diagnostics</strong><ul>' +
        cycles.map(function (cycle) {
          return '<li><strong class="fleditor-task-dependency-status' +
            (cycle.deadlock ? ' is-deadlock' : ' is-suspect') + '">' +
            (cycle.deadlock ? 'DEADLOCK' : 'SUSPECT CYCLE') + '</strong> · ' +
            cycle.ids.map(function (id) { return 'Task #' + id; }).join(' → ') + '</li>';
        }).join('') + '</ul></div>');
    }
  }

  function renderTaskInspector(activeTasks) {
    const tasksHost = document.getElementById('monitoringTasksList');
    renderTaskDependencyGraph(activeTasks);
    if (!tasksHost || !wasmModule) return;
    const states = ({1:'Created',2:'Runnable',3:'Running',4:'Waiting',5:'Completed',6:'Failed',7:'Cancelled'});
    let history = { tasks: [], dropped: 0, truncated: false };
    try {
      const historyRaw = wasmModule.ccall('flat_wasm_task_history_json', 'string', [], []);
      history = historyRaw ? JSON.parse(historyRaw) : history;
      if (!history || history.ok !== true) throw new Error('Task history unavailable');
      monitoringTaskHistoryLastSnapshot = Array.isArray(history.tasks) ? history.tasks : [];
    } catch (_historyError) { monitoringTaskHistoryLastSnapshot = []; }
    const done = monitoringTaskHistoryLastSnapshot.filter(function (task) { return Number(task.state) === 5; });
    const terminated = monitoringTaskHistoryLastSnapshot.filter(function (task) { return Number(task.state) === 6 || Number(task.state) === 7; });
    const historySummary = document.getElementById('monitoringTaskHistorySummary');
    if (historySummary) historySummary.innerHTML = '<strong>Task history</strong><span>' +
      monitoringTaskHistoryLastSnapshot.length + ' / 500 retained · ' + Number(history.dropped || 0) +
      ' older task(s) evicted' + (history.truncated ? ' · snapshot truncated' : '') +
      ' · showing at most 25 rows per page</span>';

    let selected = monitoringTaskFilter === 'active' ? (activeTasks || []) :
      (monitoringTaskFilter === 'completed' ? done : terminated);
    const taskSearch = document.getElementById('monitoringTaskIdSearch');
    const subscriptionSearch = document.getElementById('monitoringTaskSubscriptionFilter');
    const sortControl = document.getElementById('monitoringTaskHistorySort');
    const taskNeedle = taskSearch ? taskSearch.value.trim() : '';
    const subscriptionNeedle = subscriptionSearch ? subscriptionSearch.value.trim() : '';
    if (taskNeedle) selected = selected.filter(function (task) { return String(Number(task.id)).includes(taskNeedle); });
    if (subscriptionNeedle) selected = selected.filter(function (task) {
      return String(Number(task.sourceSubscriptionId) || 0) === subscriptionNeedle;
    });
    if (monitoringTaskFilter !== 'active') {
      const sortMode = sortControl ? sortControl.value : 'newest';
      selected = selected.slice();
      if (sortMode === 'duration-desc') selected.sort(function (a, b) { return Number(b.durationMs || 0) - Number(a.durationMs || 0); });
      else if (sortMode === 'duration-asc') selected.sort(function (a, b) { return Number(a.durationMs || 0) - Number(b.durationMs || 0); });
      else if (sortMode !== 'oldest') selected.reverse();
      // The ring buffer is chronological; oldest keeps insertion order, newest reverses it.
    }
    const pageSize = 25;
    const pageCount = Math.max(1, Math.ceil(selected.length / pageSize));
    monitoringTaskHistoryPage = Math.max(0, Math.min(monitoringTaskHistoryPage, pageCount - 1));
    const pageTasks = monitoringTaskFilter === 'active' ? selected :
      selected.slice(monitoringTaskHistoryPage * pageSize, (monitoringTaskHistoryPage + 1) * pageSize);
    tasksHost.innerHTML = pageTasks.length ? pageTasks.map(function (task) {
      const state = states[Number(task.state)] || 'Unknown';
      const details = [];
      if (Number(task.waitingOn)) details.push('Waiting on task #' + Number(task.waitingOn));
      if (task.timerWaiting) details.push('Timer wait');
      if (task.mqDelivery) details.push('MQ delivery');
      if (task.eventHandler) details.push('Event handler');
      if (Number(task.sourceSubscriptionId)) details.push('Source subscription #' + Number(task.sourceSubscriptionId));
      if (task.cancelRequested) details.push('Cancellation requested');
      if (task.durationMs != null) details.push('Duration ' + Number(task.durationMs) + ' ms');
      if (Number(task.waitReason)) details.push(({1:'Timer',2:'MQ delivery',3:'Event handler',4:'Task dependency'})[Number(task.waitReason)] || 'Wait');
      return '<article class="fleditor-task-inspector-item"><h3>Task #' + Number(task.id) + ' · ' + state + '</h3><p class="fleditor-monitoring-muted">' +
        (details.length ? details.join(' · ') : 'No additional task metadata') + '</p><button type="button" class="fleditor-io-btn" data-inspect-task-id="' + Number(task.id) + '">Inspect details</button></article>';
    }).join('') : '<p class="fleditor-monitoring-muted">No tasks match the selected category and filters.</p>';
    const pageLabel = document.getElementById('monitoringTaskHistoryPage');
    const prev = document.getElementById('monitoringTaskHistoryPrev');
    const next = document.getElementById('monitoringTaskHistoryNext');
    if (pageLabel) pageLabel.textContent = monitoringTaskFilter === 'active' ? 'Live tasks' :
      'Page ' + (monitoringTaskHistoryPage + 1) + ' of ' + pageCount + ' · ' + selected.length + ' matching';
    if (prev) prev.disabled = monitoringTaskFilter === 'active' || monitoringTaskHistoryPage <= 0;
    if (next) next.disabled = monitoringTaskFilter === 'active' || monitoringTaskHistoryPage >= pageCount - 1;

    const detailHost = document.getElementById('monitoringTaskDetails');
    if (detailHost) {
      const selectedTask = selected.find(function (task) { return Number(task.id) === Number(monitoringSelectedTaskId); });
      if (selectedTask) {
        const reason = ({1:'Timer',2:'MQ delivery',3:'Event handler',4:'Task dependency'})[Number(selectedTask.waitReason)] || 'None';
        detailHost.hidden = false;
        const timeline = Array.isArray(selectedTask.timeline) ? selectedTask.timeline : [];
        let waitingMs = 0;
        timeline.forEach(function (event, index) {
          if (Number(event.state) === 4 && timeline[index + 1]) {
            waitingMs += Math.max(0, Number(timeline[index + 1].atMs) - Number(event.atMs));
          }
        });
        const waitReasons = {1:'Timer',2:'MQ delivery',3:'Event handler',4:'Task dependency'};
        const timelineHtml = timeline.length ? '<h4>Lifecycle timeline</h4><ol class="fleditor-task-lifecycle-timeline">' +
          timeline.map(function (event) {
            const eventState = Number(event.state);
            return '<li><time>+' + Number(event.atMs || 0) + ' ms</time><strong>' +
              (states[eventState] || 'Unknown') + '</strong>' +
              (eventState === 4 ? '<span>Waiting · ' + (waitReasons[Number(event.waitReason)] || 'unspecified') + '</span>' : '') +
              '</li>';
          }).join('') + '</ol>' +
          (Number(selectedTask.eventsDropped) ? '<p class="fleditor-monitoring-muted">' + Number(selectedTask.eventsDropped) + ' earlier transition(s) omitted by the per-task history limit.</p>' : '') :
          '<p class="fleditor-monitoring-muted">No lifecycle transitions were recorded for this task.</p>';
        detailHost.innerHTML = '<strong>Task #' + Number(selectedTask.id) + ' details</strong><span>' +
          'Final/current state: ' + (states[Number(selectedTask.state)] || 'Unknown') +
          ' · Duration: ' + Number(selectedTask.durationMs || 0) + ' ms' +
          ' · Waiting time: ' + waitingMs + ' ms' +
          ' · Source subscription: ' + (Number(selectedTask.sourceSubscriptionId) || 'none') +
          ' · Waiting on: ' + (Number(selectedTask.waitingOn) || 'none') +
          ' · Current/final wait reason: ' + reason + '</span>' + timelineHtml;
      } else {
        detailHost.hidden = true;
        detailHost.textContent = '';
      }
    }
    document.querySelectorAll('[data-task-filter]').forEach(function (button) {
      const selectedFilter = button.getAttribute('data-task-filter') === monitoringTaskFilter;
      button.classList.toggle('is-active', selectedFilter);
      button.setAttribute('aria-pressed', selectedFilter ? 'true' : 'false');
    });
  }

  function refreshMonitoringRuntimeStats() {
    if (!isMonitoringEnabled()) return;
    const runtimeSummary = document.getElementById('monitoringRuntimeSummary');
    const tasksSummary = document.getElementById('monitoringTasksSummary');
    const tasksHost = document.getElementById('monitoringTasksList');
    if (!wasmModule || !monitoringView) return;
    if (!running) {
      const message = monitoringRuntimeHasSnapshot
        ? 'Program disconnected · showing the last runtime/task snapshot.'
        : 'Program disconnected · runtime/task statistics are unavailable; no snapshot has been collected yet.';
      if (runtimeSummary) runtimeSummary.innerHTML = '<strong>Runtime</strong><span>' + message + '</span>';
      if (tasksSummary) tasksSummary.innerHTML = '<strong>Tasks</strong><span>' + message + '</span>';
      const subscriptionsSummary = document.getElementById('monitoringSubscriptionsSummary');
      if (subscriptionsSummary) subscriptionsSummary.innerHTML = '<strong>Subscriptions</strong><span>' +
        (monitoringRuntimeHasSnapshot ? 'Program disconnected · showing the last subscription snapshot.' : 'Program disconnected · no subscription snapshot has been collected yet.') + '</span>';
      const topicsSummaryDisconnected = document.getElementById('monitoringTopicsSummary');
      const topicEventsSummaryDisconnected = document.getElementById('monitoringTopicEventsSummary');
      const topicsHostDisconnected = document.getElementById('monitoringTopicsList');
      const topicEventsHostDisconnected = document.getElementById('monitoringTopicEventsList');
      const topicsSnapMsg = monitoringRuntimeHasSnapshot
        ? 'Program disconnected · showing the last application-topic snapshot.'
        : 'Program disconnected · no application-topic snapshot has been collected yet.';
      if (topicsSummaryDisconnected) topicsSummaryDisconnected.innerHTML = '<strong>Application topics</strong><span>' + topicsSnapMsg + '</span>';
      if (topicEventsSummaryDisconnected) topicEventsSummaryDisconnected.innerHTML = '<strong>Topic events</strong><span>' + topicsSnapMsg + '</span>';
      const topicRows = Array.isArray(monitoringTopicsLastSnapshot.topics) ? monitoringTopicsLastSnapshot.topics : [];
      const topicEventRows = Array.isArray(monitoringTopicsLastSnapshot.events) ? monitoringTopicsLastSnapshot.events : [];
      if (topicsHostDisconnected) {
        topicsHostDisconnected.innerHTML = topicRows.length ? topicRows.map(function (row) {
          return '<article><h3>Topic #' + Number(row.topicId) + (row.closed ? ' · closed' : '') + '</h3><dl>' +
            '<dt>Registered events</dt><dd>' + Number(row.eventCount || 0) + '</dd></dl></article>';
        }).join('') : '<p class="fleditor-monitoring-muted">No application topics in the last snapshot.</p>';
      }
      if (topicEventsHostDisconnected) {
        topicEventsHostDisconnected.innerHTML = topicEventRows.length ? topicEventRows.map(function (row) {
          return '<article><h3>' + String(row.eventName || '—') + '</h3><dl>' +
            '<dt>Topic</dt><dd>#' + Number(row.topicId) + '</dd>' +
            '<dt>State</dt><dd>' + (row.closed ? 'Closed' : 'Open') + '</dd></dl></article>';
        }).join('') : '<p class="fleditor-monitoring-muted">No topic events in the last snapshot.</p>';
      }
      renderTaskInspector([]);
      return;
    }
    try {
      const raw = wasmModule.ccall('flat_wasm_runtime_stats_json', 'string', [], []);
      const data = raw ? JSON.parse(raw) : null;
      if (!data || !data.ok) throw new Error('Runtime telemetry is unavailable');
      monitoringRuntimeLastSnapshot = data;
      monitoringRuntimeHasSnapshot = true;
      const set = function (id, value) { const el = document.getElementById(id); if (el) el.textContent = String(value == null ? 0 : value); };
      const t = data.tasks || {};
      set('monitorRuntimeTasks', t.total); set('monitorRuntimeChannels', data.channels);
      set('monitorRuntimeQueues', data.queues); set('monitorRuntimeSubscriptions', data.subscriptions);
      set('monitorRuntimeActiveRuns', data.activeRuns); set('monitorRuntimeScheduleActive', data.scheduleActive);
      set('monitorRuntimeCreated', t.created); set('monitorRuntimeRunnable', t.runnable);
      set('monitorRuntimeRunning', t.running); set('monitorRuntimeWaiting', t.waiting);
      set('monitorRuntimeTerminal', (Number(t.completed) || 0) + ' / ' + (Number(t.failed) || 0) + ' / ' + (Number(t.cancelled) || 0));
      const lifecycle = ({1:'Running',2:'Draining',3:'Cancelling',4:'Stopped'})[Number(data.lifecycle)] || 'Unknown';
      set('monitorRuntimeLifecycle', lifecycle);
      if (runtimeSummary) runtimeSummary.innerHTML = '<strong>Runtime</strong><span>Live runtime snapshot · lifecycle: ' + lifecycle + (data.truncated ? ' · task list limited to first 128 records' : '') + '</span>';
      if (tasksSummary) tasksSummary.innerHTML = '<strong>Tasks</strong><span>' + (Array.isArray(data.taskList) ? data.taskList.length : 0) + ' task record(s) · live lifecycle snapshot' + (data.truncated ? ' · display limited to first 128 tasks' : '') + '</span>';
      let subscriptionsData = { subscriptions: [], truncated: false };
      try {
        const subRaw = wasmModule.ccall('flat_wasm_subscription_stats_json', 'string', [], []);
        subscriptionsData = subRaw ? JSON.parse(subRaw) : subscriptionsData;
        if (!subscriptionsData || !subscriptionsData.ok) throw new Error('Subscription telemetry unavailable');
        monitoringSubscriptionsLastSnapshot = Array.isArray(subscriptionsData.subscriptions) ? subscriptionsData.subscriptions : [];
      } catch (_subscriptionTelemetryError) { monitoringSubscriptionsLastSnapshot = []; }
      const subscriptionsSummary = document.getElementById('monitoringSubscriptionsSummary');
      const subscriptionsHost = document.getElementById('monitoringSubscriptionsList');
      if (subscriptionsSummary) subscriptionsSummary.innerHTML = '<strong>Subscriptions</strong><span>' +
        monitoringSubscriptionsLastSnapshot.length + ' event subscription(s) · ' +
        monitoringSubscriptionsLastSnapshot.reduce(function (n, item) { return n + (Number(item.activeHandlers) || 0); }, 0) +
        ' active handler(s)' + (subscriptionsData.truncated ? ' · display limited to first 64 subscriptions' : '') + '</span>';
      if (subscriptionsHost) {
        subscriptionsHost.innerHTML = monitoringSubscriptionsLastSnapshot.length ? monitoringSubscriptionsLastSnapshot.map(function (sub) {
          const state = sub.cancelRequested ? 'Cancelling' : (sub.sourceClosed ? 'Source closed' : 'Active');
          return '<article><h3>Subscription #' + Number(sub.id) + ' · ' + state + '</h3><dl>' +
            '<dt>Source</dt><dd>' + String(sub.sourceKind || 'event') + ' #' + Number(sub.sourceId) + '</dd>' +
            '<dt>Event</dt><dd>' + String(sub.eventName || '—') + '</dd>' +
            '<dt>Active handlers</dt><dd>' + Number(sub.activeHandlers || 0) + ' / ' + Number(sub.maxActive || 0) + '</dd>' +
            '<dt>Pending events</dt><dd>' + Number(sub.queued || 0) + ' / ' + Number(sub.queueCapacity || 0) + '</dd></dl></article>';
        }).join('') : '<p class="fleditor-monitoring-muted">No event subscriptions are currently registered.</p>';
      }
      let topicsData = { topics: [], events: [], truncatedTopics: false, truncatedEvents: false };
      try {
        const topicRaw = wasmModule.ccall('flat_wasm_topic_stats_json', 'string', [], []);
        topicsData = topicRaw ? JSON.parse(topicRaw) : topicsData;
        if (!topicsData || !topicsData.ok) throw new Error('Topic telemetry unavailable');
        monitoringTopicsLastSnapshot = {
          topics: Array.isArray(topicsData.topics) ? topicsData.topics : [],
          events: Array.isArray(topicsData.events) ? topicsData.events : []
        };
      } catch (_topicTelemetryError) {
        monitoringTopicsLastSnapshot = { topics: [], events: [] };
      }
      const topicsSummary = document.getElementById('monitoringTopicsSummary');
      const topicsHost = document.getElementById('monitoringTopicsList');
      const topicEventsSummary = document.getElementById('monitoringTopicEventsSummary');
      const topicEventsHost = document.getElementById('monitoringTopicEventsList');
      const liveTopics = monitoringTopicsLastSnapshot.topics;
      const liveTopicEvents = monitoringTopicsLastSnapshot.events;
      if (topicsSummary) topicsSummary.innerHTML = '<strong>Application topics</strong><span>' +
        liveTopics.length + ' topic(s) · live registry snapshot' +
        (topicsData.truncatedTopics ? ' · display limited to first 64 topics' : '') + '</span>';
      if (topicsHost) {
        topicsHost.innerHTML = liveTopics.length ? liveTopics.map(function (row) {
          return '<article><h3>Topic #' + Number(row.topicId) + (row.closed ? ' · closed' : '') + '</h3><dl>' +
            '<dt>Registered events</dt><dd>' + Number(row.eventCount || 0) + '</dd></dl></article>';
        }).join('') : '<p class="fleditor-monitoring-muted">No application topics are currently registered.</p>';
      }
      if (topicEventsSummary) topicEventsSummary.innerHTML = '<strong>Topic events</strong><span>' +
        liveTopicEvents.length + ' registered event name(s)' +
        (topicsData.truncatedEvents ? ' · display limited to first 128 events' : '') + '</span>';
      if (topicEventsHost) {
        topicEventsHost.innerHTML = liveTopicEvents.length ? liveTopicEvents.map(function (row) {
          return '<article><h3>' + String(row.eventName || '—') + '</h3><dl>' +
            '<dt>Topic</dt><dd>#' + Number(row.topicId) + '</dd>' +
            '<dt>State</dt><dd>' + (row.closed ? 'Closed' : 'Open') + '</dd></dl></article>';
        }).join('') : '<p class="fleditor-monitoring-muted">No topic events are currently registered.</p>';
      }
      renderTaskInspector(Array.isArray(data.taskList) ? data.taskList.filter(function (task) { return Number(task.state) >= 1 && Number(task.state) <= 4; }) : []);
    } catch (error) {
      const message = 'Unable to read runtime telemetry: ' + String(error && error.message || error);
      if (runtimeSummary) runtimeSummary.innerHTML = '<strong>Runtime</strong><span>' + message + '</span>';
      if (tasksSummary) tasksSummary.innerHTML = '<strong>Tasks</strong><span>' + message + '</span>';
    }
  }

  function refreshMonitoringNetworkStats() {
    if (!isMonitoringEnabled()) return;
    const summary = document.getElementById('monitoringNetworkSummary');
    if (!running || !wasmModule || !monitoringView) {
      if (summary && !running) {
        summary.textContent = monitoringNetworkHasSnapshot
          ? 'Program disconnected · showing the last available network snapshot.'
          : 'Program disconnected · live network statistics are unavailable; no snapshot has been collected yet.';
      }
      return;
    }
    try {
      if (typeof wasmModule.ccall !== 'function') throw new Error('WASM ccall unavailable');
      const raw = wasmModule.ccall('flat_wasm_virtual_net_stats_json', 'string', [], []);
      const stats = raw ? JSON.parse(raw) : null;
      if (!stats || stats.ok !== true) throw new Error('Network stats unavailable');
      const httpRaw = wasmModule.ccall('flat_wasm_http_stats_json', 'string', [], []);
      const http = httpRaw ? JSON.parse(httpRaw) : null;
      const wsRaw = wasmModule.ccall('flat_wasm_websocket_stats_json', 'string', [], []);
      const ws = wsRaw ? JSON.parse(wsRaw) : null;
      if (!http || http.ok !== true || !ws || ws.ok !== true) throw new Error('HTTP/WebSocket stats unavailable');
      const values = {
        monitorTcpListeners: stats.tcpListeners,
        monitorTcpPeers: stats.tcpPeers,
        monitorTcpPending: stats.tcpPendingAccepts,
        monitorTcpBytes: formatMonitoringBytes(stats.tcpQueuedBytes),
        monitorTcpBackpressure: stats.tcpBackpressure,
        monitorUdpEndpoints: stats.udpEndpoints,
        monitorUdpDatagrams: stats.udpQueuedDatagrams,
        monitorUdpBytes: formatMonitoringBytes(stats.udpQueuedBytes),
        monitorUdpBackpressure: stats.udpBackpressure,
        monitorHttpRequests: http.requests,
        monitorHttpActive: http.active,
        monitorHttpSucceededFailed: http.succeeded + ' / ' + http.failed,
        monitorHttpStatus23: http.status2xx + ' / ' + http.status3xx,
        monitorHttpStatus45: http.status4xx + ' / ' + http.status5xx,
        monitorHttpRequestBytes: formatMonitoringBytes(http.requestBytes),
        monitorHttpResponseBytes: formatMonitoringBytes(http.responseBytes),
        monitorHttpLast: http.lastStatus + ' / ' + http.lastErrorCode,
        monitorWsAttempts: ws.connectionAttempts,
        monitorWsOpenActive: ws.opened + ' / ' + ws.active,
        monitorWsClosedErrors: ws.closed + ' / ' + ws.errors,
        monitorWsMessages: ws.messagesSent + ' / ' + ws.messagesReceived,
        monitorWsBytes: formatMonitoringBytes(ws.bytesSent) + ' / ' + formatMonitoringBytes(ws.bytesReceived),
      };
      Object.keys(values).forEach(function (id) {
        const el = document.getElementById(id);
        if (el) el.textContent = String(values[id] == null ? 0 : values[id]);
      });
      monitoringNetworkHasSnapshot = true;
      if (summary) {
        summary.textContent = (stats.enabled
          ? 'Virtual network active · TCP ' + (stats.tcpEnabled ? 'enabled' : 'disabled') +
            ' · UDP ' + (stats.udpEnabled ? 'enabled' : 'disabled')
          : 'Virtual network simulator disabled') + ' · HTTP and WebSocket transport counters live';
      }
    } catch (_e) {
      if (summary) summary.textContent = 'Live network statistics are unavailable.';
    }
  }

  function updateMonitoringMemoryDisconnected() {
    const summary = document.getElementById('monitoringMemorySummary');
    if (summary) {
      const detail = summary.querySelector('span');
      if (detail) {
        detail.textContent = monitoringMemoryHasSnapshot
          ? 'Program disconnected · showing the last collected snapshot. The final allocator sample and timeline high-water mark are included. Scope: FlatL string-pool payloads and LIST/OBJECT backing arrays; not total WASM heap usage.'
          : 'Program disconnected · live memory statistics are unavailable; no snapshot has been collected yet. Scope: FlatL string-pool payloads and LIST/OBJECT backing arrays.';
      }
    }
    const label = document.getElementById('monitorMemoryTimelineLabel');
    if (label && monitoringMemoryHasSnapshot) {
      const last = monitoringMemoryTimeline[monitoringMemoryTimeline.length - 1];
      label.textContent = 'Last run · ' + monitoringMemoryTimeline.length + ' samples' +
        (last ? ' · peak ' + formatMonitoringBytes(last.peakBytes) : '');
    }
    drawMonitoringMemoryTimeline();
  }

  function drawMonitoringMemoryTimeline() {
    const canvas = document.getElementById('monitorMemoryTimeline');
    if (!canvas || typeof canvas.getContext !== 'function') return;
    const rect = canvas.getBoundingClientRect();
    const width = Math.max(240, Math.floor(rect.width || canvas.clientWidth || 480));
    const height = 120;
    const ratio = Math.max(1, Math.min(2, window.devicePixelRatio || 1));
    canvas.width = width * ratio;
    canvas.height = height * ratio;
    canvas.style.height = height + 'px';
    const ctx = canvas.getContext('2d');
    if (!ctx) return;
    ctx.scale(ratio, ratio);
    ctx.clearRect(0, 0, width, height);
    if (!monitoringMemoryTimeline.length) {
      ctx.fillStyle = getComputedStyle(document.documentElement).getPropertyValue('--fl-text-muted').trim() || '#888';
      ctx.font = '12px sans-serif';
      ctx.fillText('Samples appear while a FlatL program is running', 8, 62);
      return;
    }
    // Plot live current bytes and allocator high-water mark separately. The peak
    // series preserves short-lived allocations that finish between polling ticks.
    const currentValues = monitoringMemoryTimeline.map(function (sample) { return sample.bytes; });
    const peakValues = monitoringMemoryTimeline.map(function (sample) { return sample.peakBytes; });
    const max = Math.max(1, ...currentValues, ...peakValues);
    const plotTop = 8, plotBottom = height - 12, plotHeight = plotBottom - plotTop;
    const borderColor = getComputedStyle(document.documentElement).getPropertyValue('--fl-border').trim() || '#888';
    const accent = getComputedStyle(document.documentElement).getPropertyValue('--fl-accent').trim() || '#b7a77a';
    const muted = getComputedStyle(document.documentElement).getPropertyValue('--fl-text-muted').trim() || '#888';
    ctx.strokeStyle = borderColor;
    ctx.lineWidth = 1;
    for (let i = 0; i < 3; i++) {
      const y = plotTop + (plotHeight * i / 2);
      ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke();
    }
    function drawSeries(values, color, lineWidth) {
      ctx.strokeStyle = color;
      ctx.fillStyle = color;
      ctx.lineWidth = lineWidth;
      ctx.beginPath();
      values.forEach(function (value, index) {
        const x = values.length === 1 ? width / 2 : (width * index / (values.length - 1));
        const y = plotBottom - (value / max) * plotHeight;
        if (index === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
      });
      ctx.stroke();
      if (values.length === 1) {
        const y = plotBottom - (values[0] / max) * plotHeight;
        ctx.beginPath(); ctx.arc(width / 2, y, 3, 0, Math.PI * 2); ctx.fill();
      }
    }
    drawSeries(peakValues, muted, 1.5);
    drawSeries(currentValues, accent, 2.25);
  }

  function refreshMonitoringMemoryStats() {
    if (!isMonitoringEnabled()) return;
    const summary = document.getElementById('monitoringMemorySummary');
    if (!running || !wasmModule || !monitoringView) {
      if (!running) updateMonitoringMemoryDisconnected();
      return;
    }
    try {
      if (typeof wasmModule.ccall !== 'function') throw new Error('WASM ccall unavailable');
      const raw = wasmModule.ccall('flat_wasm_memory_stats_json', 'string', [], []);
      const stats = raw ? JSON.parse(raw) : null;
      if (!stats || stats.scope !== 'value_storage_only') throw new Error('Memory stats unavailable');
      const bytes = Math.max(0, Number(stats.currentBytes) || 0);
      const stringBytes = Math.max(0, Number(stats.stringBytes) || 0);
      const collectionBytes = Math.max(0, Number(stats.collectionBytes) || 0);
      const values = {
        monitorMemoryCurrent: formatMonitoringBytes(bytes),
        monitorMemoryPeak: formatMonitoringBytes(stats.peakBytes),
        monitorMemoryAllocated: formatMonitoringBytes(stats.totalAllocatedBytes),
        monitorMemoryFreed: formatMonitoringBytes(stats.totalFreedBytes),
        monitorMemoryStrings: formatMonitoringBytes(stringBytes),
        monitorMemoryCollections: formatMonitoringBytes(collectionBytes),
        monitorMemoryOther: formatMonitoringBytes(Math.max(0, bytes - stringBytes - collectionBytes)),
        monitorMemoryActive: stats.activeAllocations,
        monitorMemoryPeakActive: stats.peakAllocations,
        monitorMemoryAllocCount: stats.allocationCount,
        monitorMemoryFreeCount: stats.freeCount,
        monitorMemoryFailures: stats.allocationFailures,
      };
      Object.keys(values).forEach(function (id) {
        const el = document.getElementById(id);
        if (el) el.textContent = String(values[id] == null ? 0 : values[id]);
      });
      monitoringMemoryHasSnapshot = true;
      const peakBytes = Math.max(bytes, Number(stats.peakBytes) || 0);
      monitoringMemoryTimeline.push({ at: Date.now(), bytes: bytes, peakBytes: peakBytes });
      if (monitoringMemoryTimeline.length > 60) monitoringMemoryTimeline.shift();
      const detail = summary && summary.querySelector('span');
      if (detail) detail.textContent = 'Live · exact allocator counters for FlatL string-pool payloads and LIST/OBJECT backing arrays. Not total WASM heap usage.';
      const label = document.getElementById('monitorMemoryTimelineLabel');
      if (label) label.textContent = monitoringMemoryTimeline.length + ' samples · ' + formatMonitoringBytes(bytes) + ' current · ' + formatMonitoringBytes(peakBytes) + ' peak';
      drawMonitoringMemoryTimeline();
    } catch (_e) {
      if (summary) {
        const detail = summary.querySelector('span');
        if (detail) detail.textContent = 'Live memory statistics are unavailable. The dashboard only reports instrumented FlatL value-storage pools, not total WASM heap usage.';
      }
    }
  }

  function navigateToFbSource(path, lineNumber) {
    if (!fbDumpIsConnected() || !path || !Number.isFinite(lineNumber)) return;
    const norm = P.resolveProjectFilePath(project, path);
    if (!norm || project.files[norm] == null) return;
    const go = function () {
      if (currentOpenPath() !== norm) loadFileIntoEditor(norm);
      if (currentOpenPath() !== norm || editorViewMode !== 'flatl') return;
      const line = Math.max(0, Math.min(cm.lineCount() - 1, lineNumber - 1));
      if (blockNavigationMark) {
        cm.removeLineClass(blockNavigationMark.line, 'background', 'cm-fl-block-target');
        blockNavigationMark = null;
      }
      cm.setCursor({ line: line, ch: 0 });
      cm.scrollIntoView({ line: line, ch: 0 }, 120);
      cm.addLineClass(line, 'background', 'cm-fl-block-target');
      blockNavigationMark = { line: line };
      window.setTimeout(function () {
        if (blockNavigationMark && blockNavigationMark.line === line) {
          cm.removeLineClass(line, 'background', 'cm-fl-block-target');
          blockNavigationMark = null;
        }
      }, 1400);
      cm.focus();
    };
    if (norm !== currentOpenPath() && hasOpenFile() && dirty) {
      confirmDiscardIfDirty(function () {
        persistProject();
        go();
      });
      return;
    }
    if (norm !== currentOpenPath() && hasOpenFile()) {
      flushEditorToProject();
      persistProject();
    }
    go();
  }

  function renderFbDump() {
    if (!fbViewerContent) return;
    fbViewerContent.textContent = '';
    if (!fbDumpText) {
      const empty = document.createElement('div');
      empty.className = 'fleditor-fbviewer-empty';
      const title = document.createElement('strong');
      title.textContent = 'No .fl source was compiled';
      const hint = document.createElement('span');
      hint.textContent = 'Press FbDump to compile and inspect the bytecode.';
      empty.appendChild(title);
      empty.appendChild(hint);
      fbViewerContent.appendChild(empty);
      return;
    }

    const lines = fbDumpText.split('\n');
    const sections = Object.create(null);
    let current = 'Header';
    sections[current] = [];
    lines.forEach(function (line) {
      const heading = line.match(/^===\s*(.*?)\s*===\s*$/);
      if (heading) {
        current = heading[1];
        sections[current] = [];
      } else {
        sections[current].push(line);
      }
    });

    function makeDetails(label, open, className) {
      const details = document.createElement('details');
      details.className = 'fleditor-fbviewer-section' + (className ? ' ' + className : '');
      details.open = !!open;
      const summary = document.createElement('summary');
      summary.textContent = label;
      details.appendChild(summary);
      const body = document.createElement('div');
      body.className = 'fleditor-fbviewer-section-body';
      details.appendChild(body);
      fbViewerContent.appendChild(details);
      return body;
    }
    function makeTable(headers, rows, className) {
      const table = document.createElement('table');
      table.className = 'fleditor-fbviewer-table' + (className ? ' ' + className : '');
      const thead = document.createElement('thead');
      const hr = document.createElement('tr');
      headers.forEach(function (h) {
        const th = document.createElement('th');
        th.textContent = h;
        hr.appendChild(th);
      });
      thead.appendChild(hr);
      table.appendChild(thead);
      const tbody = document.createElement('tbody');
      rows.forEach(function (values) {
        const tr = document.createElement('tr');
        values.forEach(function (v) {
          const td = document.createElement('td');
          if (v && v.nodeType) td.appendChild(v);
          else td.textContent = v == null ? '' : String(v);
          tr.appendChild(td);
        });
        tbody.appendChild(tr);
      });
      table.appendChild(tbody);
      return table;
    }
    function appendEmpty(body, message) {
      const p = document.createElement('p');
      p.className = 'fleditor-fbviewer-muted';
      p.textContent = message;
      body.appendChild(p);
    }
    function linesFor(name) { return sections[name] || []; }

    // Header metadata.
    const headerBody = makeDetails('FB Header', false);
    const headerRows = linesFor('.fb header').map(function (line) {
      const m = line.match(/^\s*([^:]+):\s*(.*)$/);
      return m ? [m[1], m[2]] : null;
    }).filter(Boolean);
    if (headerRows.length) headerBody.appendChild(makeTable(['Field', 'Value'], headerRows));
    else appendEmpty(headerBody, 'No header metadata.');

    // Block directory: label first, followed by stable numeric identifiers.
    const directoryBody = makeDetails('Block Directory', false);
    const blockRows = [];
    linesFor('block directory').forEach(function (line) {
      const m = line.match(/^\s*id=(\d+)\s+ip=(\d+)(?:\s+label=(.*?))?(?:\s+native_unit=(\d+))?\s*$/);
      if (m) blockRows.push([m[3] || '(anonymous)', m[1], m[2], m[4] == null || m[4] === '255' ? '—' : m[4]]);
    });
    if (blockRows.length) directoryBody.appendChild(makeTable(['Label', 'ID', 'IP', 'Native Unit'], blockRows));
    else appendEmpty(directoryBody, 'No blocks.');

    // FNAT: global optional native declarations.
    const fnatBody = makeDetails('Optional Natives (FNAT)', false);
    const fnat = linesFor('optional natives (FNAT)').map(function (line) {
      return line.trim();
    }).filter(function (line) { return line && line !== '(none)'; });
    if (fnat.length) {
      const list = document.createElement('ul');
      list.className = 'fleditor-fbviewer-native-list';
      fnat.forEach(function (decl) {
        const li = document.createElement('li');
        li.textContent = decl;
        list.appendChild(li);
      });
      fnatBody.appendChild(list);
    } else appendEmpty(fnatBody, 'No global optional native declarations.');

    // FNUN: show compact unit summaries; details are revealed on demand.
    const fnunBody = makeDetails('Native Units (FNUN)', false);
    const fnunLines = linesFor('FNUN');
    let activeUnit = null;
    const nativeUnits = [];
    fnunLines.forEach(function (line) {
      const um = line.match(/^\s*unit\s+(\d+):\s*$/);
      if (um) {
        if (activeUnit) nativeUnits.push(activeUnit);
        activeUnit = { id: um[1], blocks: [], declarations: [] };
        return;
      }
      if (!activeUnit || !line.trim() || line.trim() === '(none)') return;
      const bm = line.match(/^\s*blocks:(.*)$/);
      if (bm) {
        const blockPattern = /id=(\d+)(?::([^\s]+))?/g;
        let match;
        while ((match = blockPattern.exec(bm[1])) !== null) {
          activeUnit.blocks.push({
            id: match[1],
            label: match[2] || '(anonymous)'
          });
        }
      } else {
        activeUnit.declarations.push(line.trim());
      }
    });

    function appendNativeUnit(unit) {
      const card = document.createElement('details');
      card.className = 'fleditor-fbviewer-item fleditor-fbviewer-native-unit';
      card.open = false;
      const summary = document.createElement('summary');
      summary.textContent = 'Native Unit ' + unit.id + '  ·  ' +
        unit.blocks.length + ' blocks  ·  ' + unit.declarations.length + ' natives';
      card.appendChild(summary);

      const body = document.createElement('div');
      body.className = 'fleditor-fbviewer-item-body';
      card.appendChild(body);

      if (unit.blocks.length) {
        const blockDetails = document.createElement('details');
        blockDetails.className = 'fleditor-fbviewer-subdetails';
        const blockSummary = document.createElement('summary');
        blockSummary.textContent = 'Assigned blocks (' + unit.blocks.length + ')';
        blockDetails.appendChild(blockSummary);
        const blockList = document.createElement('ul');
        blockList.className = 'fleditor-fbviewer-native-list';
        unit.blocks.forEach(function (block) {
          const li = document.createElement('li');
          li.textContent = block.label;
          li.title = 'Block ID ' + block.id;
          blockList.appendChild(li);
        });
        blockDetails.appendChild(blockList);
        body.appendChild(blockDetails);
      }

      const declarationsTitle = document.createElement('div');
      declarationsTitle.className = 'fleditor-fbviewer-detail-label';
      declarationsTitle.textContent = 'Native declarations';
      body.appendChild(declarationsTitle);
      if (unit.declarations.length) {
        const list = document.createElement('ul');
        list.className = 'fleditor-fbviewer-native-list';
        unit.declarations.forEach(function (declaration) {
          const li = document.createElement('li');
          li.textContent = declaration;
          list.appendChild(li);
        });
        body.appendChild(list);
      } else {
        appendEmpty(body, 'No native declarations.');
      }
      fnunBody.appendChild(card);
    }
    if (activeUnit) nativeUnits.push(activeUnit);
    nativeUnits.forEach(appendNativeUnit);
    if (!nativeUnits.length) appendEmpty(fnunBody, 'No native units.');

    // FFUN: compact function summaries with the full signature and metadata on demand.
    const ffunBody = makeDetails('Functions (FFUN)', false);
    const ffunLines = linesFor('FFUN');
    let functionCard = null;
    let functionBody = null;
    let functionCount = 0;
    ffunLines.forEach(function (line) {
      const fm = line.match(/^\s*\[(\d+)\]\s+(.+?)\s+params=(\d+)\s+returns=(\d+)\s+vcx_slots=(\d+)/);
      if (fm) {
        functionCount++;
        functionCard = document.createElement('details');
        functionCard.className = 'fleditor-fbviewer-item fleditor-fbviewer-function';
        functionCard.open = false;
        const summary = document.createElement('summary');
        summary.textContent = fm[2] + '  ·  ' + fm[3] + ' params  ·  ' + fm[4] + ' returns';
        functionCard.appendChild(summary);
        functionBody = document.createElement('div');
        functionBody.className = 'fleditor-fbviewer-item-body';
        functionCard.appendChild(functionBody);
        ffunBody.appendChild(functionCard);

        const meta = document.createElement('dl');
        meta.className = 'fleditor-fbviewer-meta-list';
        functionBody.appendChild(meta);
        functionCard._metaList = meta;
        appendMeta(meta, 'Index', fm[1]);
        appendMeta(meta, 'VCX seed', fm[5]);
        return;
      }
      if (!functionCard || !functionBody || !line.trim()) return;

      const pm = line.match(/^\s*param\[(\d+)\]\s+type=(.*)$/);
      const rm = line.match(/^\s*return\[(\d+)\]\s+name=(.*?)\s+type=(.*)$/);
      const impl = line.match(/^\s*impl_block_id=(\d+)(?:\s+\((.*?)\))?/);
      const exec = line.match(/^\s*executor_block_id=(\d+)(?:\s+\((.*?)\))?/);
      const scope = line.match(/^\s*executor_scope=(.*)$/);
      const tag = line.match(/^\s*tag=(.*)$/);
      if (pm) appendMeta(functionCard._metaList, 'Parameter ' + (Number(pm[1]) + 1), pm[2]);
      else if (rm) appendMeta(functionCard._metaList, 'Return ' + (Number(rm[1]) + 1), rm[2] + ' · ' + rm[3]);
      else if (impl) appendMeta(functionCard._metaList, 'Implementation', (impl[2] || '(anonymous)') + ' · ID ' + impl[1]);
      else if (exec) appendMeta(functionCard._metaList, 'Executor', (exec[2] || '(anonymous)') + ' · ID ' + exec[1]);
      else if (scope) appendMeta(functionCard._metaList, 'Executor scope', scope[1] === 'unique' ? 'unique VCX' : 'global or default unique seed');
      else if (tag) appendMeta(functionCard._metaList, 'Tag', tag[1]);
    });
    function appendMeta(list, label, value) {
      const dt = document.createElement('dt');
      dt.textContent = label;
      const dd = document.createElement('dd');
      dd.textContent = value;
      list.appendChild(dt);
      list.appendChild(dd);
    }
    if (!functionCount) appendEmpty(ffunBody, 'No function metadata.');
    // Code: each block is a card with an instruction table. Instruction rows remain
    // source-linked when the compiled source snapshot is still current.
    const codeBody = makeDetails('Code', true, 'fleditor-fbviewer-code-section');
    const blockHeaders = [];
    let currentBlock = null;
    lines.forEach(function (line) {
      const bm = line.match(/^--- block id=(\d+)(?:\s+(.*?))?\s+\(ip\s+(\d+)\.\.(\d+)\)\s+---$/);
      if (bm) {
        currentBlock = { id: bm[1], label: bm[2] || '(anonymous)', start: bm[3], end: bm[4], instructions: [] };
        blockHeaders.push(currentBlock);
        return;
      }
      if (currentBlock) {
        const im = line.match(/^\s+ip=(\d+)\s+([A-Z_]+)\(0x([0-9a-f]+)\)\s+len=(\d+)(.*)$/i);
        if (im) currentBlock.instructions.push({ ip: im[1], opcode: im[2], hex: im[3], length: im[4], operands: im[5].trim() });
      }
    });
    blockHeaders.forEach(function (block) {
      const card = document.createElement('details');
      card.className = 'fleditor-fbviewer-item fleditor-fbviewer-code-block';
      card.open = true;
      const summary = document.createElement('summary');
      summary.textContent = block.label + '  ·  ID ' + block.id + '  ·  IP ' + block.start + '–' + block.end;
      card.appendChild(summary);
      const body = document.createElement('div');
      body.className = 'fleditor-fbviewer-item-body';
      const tableWrap = document.createElement('div');
      tableWrap.className = 'fleditor-fbviewer-instructions-scroll';
      const table = document.createElement('table');
      table.className = 'fleditor-fbviewer-table fleditor-fbviewer-instructions';
      const thead = document.createElement('thead');
      const hr = document.createElement('tr');
      ['IP', 'Instruction', 'Operands / Payload'].forEach(function (h) {
        const th = document.createElement('th'); th.textContent = h; hr.appendChild(th);
      });
      thead.appendChild(hr); table.appendChild(thead);
      const tbody = document.createElement('tbody');
      const sourceBlock = fbDumpSourceMap && fbDumpSourceMap.blocks.find(function (candidate) {
        return candidate.qualifiedName === block.label || candidate.name === block.label;
      });
      block.instructions.forEach(function (instruction, index) {
        const tr = document.createElement('tr');
        const sourceInstruction = sourceBlock && sourceBlock.instructions[index];
        if (fbDumpIsConnected() && sourceInstruction && sourceBlock) {
          tr.className = 'fleditor-fbviewer-instruction--linked';
          tr.title = 'Open ' + sourceBlock.file + ':' + sourceInstruction.line;
          tr.dataset.sourceTitle = tr.title;
          tr.addEventListener('click', function () {
            navigateToFbSource(sourceBlock.file, sourceInstruction.line);
          });
        }
        const instructionLabel = instruction.opcode.toLowerCase().replace(/_/g, ' ');
        const instructionCell = document.createElement('td');
        instructionCell.textContent = instructionLabel;
        instructionCell.title = instruction.opcode + ' (0x' + instruction.hex + ')';
        [instruction.ip, instructionCell, instruction.operands].forEach(function (value) {
          const td = document.createElement('td');
          if (value && value.nodeType) td.appendChild(value);
          else td.textContent = value == null ? '' : String(value);
          tr.appendChild(td);
        });
        tr.title = tr.title || (instruction.opcode + ' (0x' + instruction.hex + ')');
        tbody.appendChild(tr);
      });
      table.appendChild(tbody);
      tableWrap.appendChild(table);
      body.appendChild(tableWrap);
      card.appendChild(body);
      codeBody.appendChild(card);
    });
    if (!blockHeaders.length) appendEmpty(codeBody, 'No code blocks.');
  }

  async function onFbDump() {
    if (fbDumping || running || !hasOpenFile() || editorViewMode !== 'flatl' || !/\.fl$/i.test(currentOpenPath())) return;
    setFbDumpOpen(true);
    if (!wasmModule) {
      wasmModule = await loadWasm();
      if (!wasmModule) return;
    }
    if (typeof wasmModule._flat_wasm_disassemble_entry !== 'function') {
      await showAlert('The FLEditor WASM toolchain is outdated. Rebuild it with: make -f Makefile.wasm fleditor-wasm', 'FbDump');
      return;
    }
    fbDumping = true;
    updateRunSaveButtons();
    setStatus('compiling bytecode');
    try {
      await implicitSaveForRun();
      if (globalThis.FleditorProjectStorage) {
        await globalThis.FleditorProjectStorage.syncToMemfs(wasmModule, project, storageAdapter);
      } else {
        P.syncToMemfs(wasmModule, project.files);
      }
      const entryPath = runEntryPath();
      const errPtr = wasmModule._malloc(4096);
      const outTextPtr = wasmModule._malloc(4);
      const outLenPtr = wasmModule._malloc(4);
      wasmModule.setValue(errPtr, 0, 'i8');
      wasmModule.setValue(outTextPtr, 0, 'i32');
      wasmModule.setValue(outLenPtr, 0, 'i32');
      let rc = -1;
      try {
        rc = wasmModule.ccall(
          'flat_wasm_disassemble_entry',
          'number',
          ['string', 'number', 'number', 'number', 'number'],
          [P.memfsEntryPath(entryPath), outTextPtr, outLenPtr, errPtr, 4096]
        );
        if (rc === 0) {
          const textPtr = wasmModule.getValue(outTextPtr, 'i32');
          const textLen = wasmModule.getValue(outLenPtr, 'i32');
          fbDumpText = textPtr ? wasmModule.UTF8ToString(textPtr, textLen) : '';
          fbDumpEntryPath = entryPath;
          if (textPtr) wasmModule._flat_wasm_free(textPtr);
          fbDumpSourceMap = FleditorBlockAnalyzer.analyze(project.files, entryPath);
          fbDumpSourceSnapshot = Object.create(null);
          fbDumpSourceMap.files.forEach(function (item) {
            fbDumpSourceSnapshot[item.path] = project.files[item.path];
          });
          updateFbViewerConnection();
          renderFbDump();
          setStatus('bytecode compiled');
        } else {
          const message = wasmModule.UTF8ToString(errPtr) || 'bytecode compilation failed';
          setStatus('FbDump failed', true);
          await showAlert(message, 'FbDump');
        }
      } finally {
        wasmModule._free(errPtr);
        wasmModule._free(outTextPtr);
        wasmModule._free(outLenPtr);
      }
    } catch (e) {
      setStatus('FbDump failed', true);
      await showAlert(e && e.message ? e.message : String(e), 'FbDump');
    } finally {
      fbDumping = false;
      updateRunSaveButtons();
      if (statusEl.textContent === 'bytecode compiled') {
        window.setTimeout(function () {
          if (!running && !fbDumping && statusEl.textContent === 'bytecode compiled') setStatus('idle');
        }, 1200);
      }
    }
  }

  function updateShutdownModal() {
    if (!running || !shutdownModal || !shutdownModal.open || !wasmModule) return;
    try {
      const raw = wasmModule.ccall('flat_wasm_runtime_stats_json', 'string', [], []);
      const snapshot = raw ? JSON.parse(raw) : null;
      if (!snapshot || snapshot.ok !== true) throw new Error('runtime telemetry unavailable');
      const tasks = snapshot.tasks || {};
      const active = Number(tasks.created || 0) + Number(tasks.runnable || 0) +
        Number(tasks.running || 0) + Number(tasks.waiting || 0);
      const lifecycle = Number(snapshot.lifecycle);
      const label = lifecycle === 3 ? 'Cancelling' : lifecycle === 4 ? 'Stopped' : 'Draining';
      shutdownModalMessage.textContent = lifecycle === 3
        ? 'Cancellation is being processed…'
        : 'Stopping new work and waiting for active tasks to finish…';
      shutdownModalTasks.textContent = label + ' · ' + active + ' active task(s) · ' +
        Number(snapshot.subscriptions || 0) + ' subscription(s)';

      const elapsedSeconds = shutdownStartedAt ? Math.max(0, Math.floor((Date.now() - shutdownStartedAt) / 1000)) : 0;
      const taskList = Array.isArray(snapshot.taskList) ? snapshot.taskList : [];
      const waiting = taskList.filter(function (task) { return Number(task.state) === 4; });
      const runningTasks = taskList.filter(function (task) { return Number(task.state) === 3; });
      const runnable = taskList.filter(function (task) { return Number(task.state) === 2 || Number(task.state) === 1; });
      const subscriptionRaw = wasmModule.ccall('flat_wasm_subscription_stats_json', 'string', [], []);
      const subscriptionSnapshot = subscriptionRaw ? JSON.parse(subscriptionRaw) : null;
      const subscriptions = subscriptionSnapshot && subscriptionSnapshot.ok && Array.isArray(subscriptionSnapshot.subscriptions)
        ? subscriptionSnapshot.subscriptions : [];
      const activeSubscriptions = subscriptions.filter(function (sub) {
        return Number(sub.activeHandlers) > 0 || Number(sub.queued) > 0;
      });
      const escapeHtml = function (value) {
        return String(value == null ? '' : value).replace(/[&<>"']/g, function (ch) {
          return ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'})[ch];
        });
      };
      if (shutdownDiagnosticsSummary) {
        shutdownDiagnosticsSummary.textContent = 'Elapsed ' + elapsedSeconds + 's · ' + active + ' active · ' +
          waiting.length + ' waiting · ' + runningTasks.length + ' running · ' + runnable.length +
          ' ready · ' + activeSubscriptions.length + ' subscription(s) with pending work';
      }
      if (shutdownDiagnosticsTasks) {
        const stateName = function (task) {
          if (Number(task.state) === 4) {
            if (task.timerWaiting) return 'Waiting · timer';
            if (task.mqDelivery) return 'Waiting · MQ delivery';
            if (Number(task.waitingOn)) return 'Waiting · task #' + Number(task.waitingOn);
            if (task.eventHandler) return 'Waiting · event handler';
            return 'Waiting · other';
          }
          return ({1:'Created',2:'Runnable',3:'Running',5:'Completed',6:'Failed',7:'Cancelled'})[Number(task.state)] || 'Unknown';
        };
        const blockers = taskList.filter(function (task) { return Number(task.state) >= 1 && Number(task.state) <= 4; });
        shutdownDiagnosticsTasks.innerHTML = blockers.length
          ? '<h4>Tasks still active (' + blockers.length + ')</h4><ul>' + blockers.slice(0, 12).map(function (task) {
              const reason = stateName(task) + (Number(task.sourceSubscriptionId) ? ' · subscription #' + Number(task.sourceSubscriptionId) : '') +
                (task.cancelRequested ? ' · cancellation requested' : '');
              return '<li><strong>Task #' + Number(task.id) + '</strong> — ' + escapeHtml(reason) + '</li>';
            }).join('') + '</ul>' + (blockers.length > 12 ? '<p>Showing first 12 task blockers.</p>' : '')
          : '<h4>Tasks</h4><p>No active task blockers in the current snapshot.</p>';
      }
      if (shutdownDiagnosticsSubscriptions) {
        shutdownDiagnosticsSubscriptions.innerHTML = activeSubscriptions.length
          ? '<h4>Subscriptions with pending work (' + activeSubscriptions.length + ')</h4><ul>' + activeSubscriptions.slice(0, 8).map(function (sub) {
              const source = escapeHtml(sub.sourceKind || 'event') + ' #' + Number(sub.sourceId);
              const eventName = escapeHtml(sub.eventName || 'event');
              return '<li><strong>Subscription #' + Number(sub.id) + '</strong> — ' + source + ' / ' + eventName +
                ' · ' + Number(sub.activeHandlers || 0) + ' active handler(s) · ' + Number(sub.queued || 0) +
                ' queued' + (sub.cancelRequested ? ' · cancelling' : '') + '</li>';
            }).join('') + '</ul>' + (activeSubscriptions.length > 8 ? '<p>Showing first 8 subscriptions.</p>' : '')
          : '<h4>Subscriptions</h4><p>No subscription has active handlers or queued events.</p>';
      }
      if (shutdownDiagnosticsFinished) {
        const historyRaw = wasmModule.ccall('flat_wasm_task_history_json', 'string', [], []);
        const history = historyRaw ? JSON.parse(historyRaw) : null;
        const finished = history && history.ok && Array.isArray(history.tasks) ? history.tasks.filter(function (task) {
          return !shutdownInitialHistoryIds.has(Number(task.id)) && [5, 6, 7].includes(Number(task.state));
        }) : [];
        const status = function (task) {
          return ({5:'Completed during shutdown',6:'Failed during shutdown',7:'Cancelled during shutdown'})[Number(task.state)] || 'Terminated';
        };
        shutdownDiagnosticsFinished.innerHTML = finished.length
          ? '<h4>Tasks finished during shutdown (' + finished.length + ')</h4><ul>' + finished.slice(-12).reverse().map(function (task) {
              const source = Number(task.sourceSubscriptionId) ? ' · subscription #' + Number(task.sourceSubscriptionId) : '';
              return '<li><button type="button" class="fleditor-io-btn" data-shutdown-inspect-task="' + Number(task.id) + '">Task #' + Number(task.id) + '</button> — ' +
                escapeHtml(status(task)) + ' · ' + Number(task.durationMs || 0) + ' ms' + escapeHtml(source) + '</li>';
            }).join('') + '</ul>' + (finished.length > 12 ? '<p>Showing the latest 12 task completions.</p>' : '')
          : '<h4>Task lifecycle</h4><p>No new terminal task records observed during shutdown.</p>';
      } else if (shutdownDiagnosticsFinished) {
        shutdownDiagnosticsFinished.textContent = 'Collecting the bounded shutdown task report…';
      }
    } catch (_e) {
      shutdownModalTasks.textContent = 'Waiting for runtime status…';
    }
  }

  function closeShutdownModal() {
    if (shutdownPollTimer !== null) {
      window.clearInterval(shutdownPollTimer);
      shutdownPollTimer = null;
    }
    if (shutdownModal && shutdownModal.open) shutdownModal.close();
    shutdownStartedAt = 0;
    shutdownInitialHistoryIds = new Set();
    if (shutdownCloseBtn) shutdownCloseBtn.hidden = true;
    if (shutdownForceBtn) { shutdownForceBtn.hidden = true; shutdownForceBtn.disabled = false; shutdownForceBtn.textContent = 'Force Stop'; }
    if (wasmModule) {
      try {
        wasmModule.ccall('flat_wasm_task_history_set_enabled', null, ['number'], [isMonitoringEnabled() ? 1 : 0]);
      } catch (_historyCleanupError) { /* older WASM builds remain usable */ }
    }
  }

  function completeShutdownModal() {
    if (!shutdownModal || !shutdownModal.open) return;
    if (shutdownPollTimer !== null) {
      window.clearInterval(shutdownPollTimer);
      shutdownPollTimer = null;
    }
    const historyRaw = wasmModule ? wasmModule.ccall('flat_wasm_task_history_json', 'string', [], []) : '';
    let history = null;
    try { history = historyRaw ? JSON.parse(historyRaw) : null; } catch (_e) { history = null; }
    const finished = history && history.ok && Array.isArray(history.tasks) ? history.tasks.filter(function (task) {
      return !shutdownInitialHistoryIds.has(Number(task.id)) && [5, 6, 7].includes(Number(task.state));
    }) : [];
    const counts = {completed:0, failed:0, cancelled:0};
    finished.forEach(function (task) {
      if (Number(task.state) === 5) counts.completed++;
      else if (Number(task.state) === 6) counts.failed++;
      else if (Number(task.state) === 7) counts.cancelled++;
    });
    const elapsedSeconds = shutdownStartedAt ? Math.max(0, Math.floor((Date.now() - shutdownStartedAt) / 1000)) : 0;
    shutdownModalMessage.textContent = 'Runtime stopped. Review how each task finished before closing this window.';
    shutdownModalTasks.textContent = 'STOPPED · ' + finished.length + ' task(s) finished during shutdown';
    if (shutdownDiagnosticsSummary) {
      shutdownDiagnosticsSummary.textContent = 'Shutdown completed in ' + elapsedSeconds + 's · ' +
        counts.completed + ' completed · ' + counts.failed + ' failed · ' + counts.cancelled + ' cancelled' +
        (history && Number(history.dropped || 0) > 0 ? ' · ' + Number(history.dropped) + ' older record(s) dropped' : '');
    }
    if (shutdownDiagnosticsTasks) shutdownDiagnosticsTasks.innerHTML = '<h4>Active tasks</h4><p>No active tasks remain.</p>';
    if (shutdownDiagnosticsSubscriptions) shutdownDiagnosticsSubscriptions.innerHTML = '<h4>Subscriptions</h4><p>Runtime shutdown completed; no subscriptions remain active.</p>';
    if (shutdownDiagnosticsFinished) {
      if (finished.length === 0) {
        shutdownDiagnosticsFinished.innerHTML = '<h4>Task shutdown report</h4><p>No task terminal transitions were recorded during shutdown.</p>';
      } else {
        const status = function (task) {
          return ({5:'Completed',6:'Failed',7:'Cancelled'})[Number(task.state)] || 'Terminated';
        };
        const terminationLabel = function (task) {
          return ({0:'Unknown',1:'OK',2:'Complete',3:'Fail',4:'Panic',5:'Error',6:'Cancelled'})[Number(task.termination)] || 'Unknown';
        };
        const escapeHtml = function (value) {
          return String(value == null ? '' : value).replace(/[&<>"']/g, function (ch) {
            return ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'})[ch];
          });
        };
        shutdownDiagnosticsFinished.innerHTML = '<h4>Task shutdown report (' + finished.length + ')</h4><ul>' +
          finished.slice().reverse().map(function (task) {
            const source = Number(task.sourceSubscriptionId) ? ' · subscription #' + Number(task.sourceSubscriptionId) : '';
            const label = 'Task #' + Number(task.id) + ' — ' + status(task) + ' · ' + Number(task.durationMs || 0) + ' ms' + source;
            const termination = 'Termination: ' + terminationLabel(task);
            const diagnostic = String(task.diagnostic || '').trim();
            const details = '<div class="fleditor-shutdown-task-details"><span>' + escapeHtml(termination) + '</span>' +
              (diagnostic ? '<p>' + escapeHtml(diagnostic) + '</p>' : '') + '</div>';
            return '<li>' + (isMonitoringEnabled()
              ? '<button type="button" class="fleditor-io-btn" data-shutdown-inspect-task="' + Number(task.id) + '">' + escapeHtml(label) + '</button>'
              : escapeHtml(label)) + details + '</li>';
          }).join('') + '</ul>' + (history && Number(history.dropped || 0) > 0 ? '<p>' + Number(history.dropped) + ' older task record(s) were dropped from the bounded history.</p>' : '');
      }
    }
    if (shutdownForceBtn) shutdownForceBtn.hidden = true;
    if (shutdownCloseBtn) shutdownCloseBtn.hidden = false;
    const title = document.getElementById('shutdownModalTitle');
    if (title) title.textContent = 'Shutdown report';
  }

  function readShutdownHistoryIds() {
    const ids = new Set();
    if (!wasmModule || !isMonitoringEnabled()) return ids;
    try {
      const raw = wasmModule.ccall('flat_wasm_task_history_json', 'string', [], []);
      const history = raw ? JSON.parse(raw) : null;
      if (history && history.ok && Array.isArray(history.tasks)) history.tasks.forEach(function (task) { ids.add(Number(task.id)); });
    } catch (_e) { /* history is optional diagnostics */ }
    return ids;
  }

  function openTaskInspectorForTask(taskId) {
    monitoringSelectedTaskId = Number(taskId) || 0;
    monitoringTaskHistoryPage = 0;
    monitoringTaskFilter = [5].includes(Number((monitoringTaskHistoryLastSnapshot.find(function (t) { return Number(t.id) === monitoringSelectedTaskId; }) || {}).state))
      ? 'completed' : 'terminated';
    if (!isMonitoringEnabled()) {
      shutdownModalMessage.textContent = 'Enable Monitoring in Settings to inspect task history.';
      return;
    }
    if (shutdownModal && shutdownModal.open) shutdownModal.close();
    selectMonitoringSection('tasks');
    refreshMonitoringRuntimeStats();
  }

  function onForceStop() {
    if (!running || !wasmModule || !shutdownModal || !shutdownModal.open) return;
    if (shutdownForceBtn) {
      shutdownForceBtn.disabled = true;
      shutdownForceBtn.textContent = 'Force Stop requested…';
    }
    shutdownModalMessage.textContent = 'Force Stop requested. Cancelling active tasks; work may be interrupted…';
    if (ioPendingWake) finishIoWake('', IO_PANIC_CANCEL);
    if (ioDialog && ioDialog.open) ioDialog.close();
    try {
      const rc = wasmModule.ccall('flat_wasm_request_shutdown', 'number', ['number'], [2]);
      if (rc !== 0) {
        shutdownModalMessage.textContent = 'Force Stop request was not accepted.';
        if (shutdownForceBtn) { shutdownForceBtn.disabled = false; shutdownForceBtn.textContent = 'Retry Force Stop'; }
        return;
      }
      if (term) term.write('\r\n[stop] force stop requested; active work may be interrupted…\r\n');
      updateShutdownModal();
      if (shutdownPollTimer === null) shutdownPollTimer = window.setInterval(updateShutdownModal, 250);
    } catch (e) {
      shutdownModalMessage.textContent = 'Force Stop failed: ' + (e && e.message ? e.message : String(e));
      if (shutdownForceBtn) { shutdownForceBtn.disabled = false; shutdownForceBtn.textContent = 'Retry Force Stop'; }
    }
  }

  function onStop() {
    if (!running || !wasmModule) return;
    runBtn.disabled = true;
    runBtn.textContent = 'Stopping…';
    runBtn.title = 'Graceful shutdown in progress';
    shutdownStartedAt = Date.now();
    shutdownInitialHistoryIds = readShutdownHistoryIds();
    if (shutdownCloseBtn) shutdownCloseBtn.hidden = true;
    if (shutdownForceBtn) { shutdownForceBtn.hidden = false; shutdownForceBtn.disabled = false; shutdownForceBtn.textContent = 'Force Stop'; }
    const title = document.getElementById('shutdownModalTitle');
    if (title) title.textContent = 'Graceful shutdown in progress';
    if (shutdownModal && !shutdownModal.open) shutdownModal.showModal();
    shutdownModalMessage.textContent = 'Stopping new work, closing runtime resources and allowing every task to clean up…';
    shutdownModalTasks.textContent = 'Starting graceful shutdown…';
    if (ioPendingWake) finishIoWake('', IO_PANIC_CANCEL);
    if (ioDialog && ioDialog.open) ioDialog.close();
    /* UIWeb belongs to this runtime session. Close every window before runtime-wide
     * cancellation so close events can wake UI tasks and release browser resources.
     * The host forwards those events synchronously into the active WASM runtime. */
    try {
      const uiwebHost = window.fleditorUiWebHost;
      if (uiwebHost && typeof uiwebHost.stop === 'function') uiwebHost.stop();
    } catch (uiwebStopError) {
      if (term) term.write('\r\n[stop] UIWeb shutdown warning: ' +
        (uiwebStopError && uiwebStopError.message ? uiwebStopError.message : String(uiwebStopError)) + '\r\n');
    }
    try {
      /* The shutdown report is independent of the optional Monitoring UI.
       * Enable only the bounded terminal-task ring while Stop is in progress. */
      try { wasmModule.ccall('flat_wasm_task_history_set_enabled', null, ['number'], [1]); }
      catch (_historyCaptureUnavailable) { /* older WASM builds still support graceful Stop */ }
      const rc = wasmModule.ccall('flat_wasm_request_shutdown', 'number', ['number'], [2]);
      if (rc !== 0) {
        shutdownModalMessage.textContent = 'Graceful shutdown request was not accepted.';
        shutdownModalTasks.textContent = 'The runtime may already be finishing.';
      } else if (term) {
        term.write('\r\n[stop] graceful runtime-wide task cleanup requested…\r\n');
      }
      updateShutdownModal();
      if (shutdownPollTimer === null) shutdownPollTimer = window.setInterval(updateShutdownModal, 250);
    } catch (e) {
      shutdownModalMessage.textContent = 'Graceful shutdown failed: ' + (e && e.message ? e.message : String(e));
    }
  }

  async function onRun() {
    if (running || runStarting || fbDumping) return;
    // Clear stale UIBASH IME styling before starting a new run.
    if (term && term.element) term.element.classList.remove('uibash-input-active');
    uibashWasmTerminalLease = 0;
    uibashResetImeState();
    if (projectMutationCount > 0) {
      await showAlert('Wait for the current Project Explorer operation to finish before starting the runtime.', 'Run');
      return;
    }
    runStarting = true;
    if (!hasOpenFile()) {
      runStarting = false;
      return;
    }
    if (ioPendingWake || (ioDialog && ioDialog.open)) {
      runStarting = false;
      return;
    }
    if (!wasmModule) {
      try { wasmModule = await loadWasm(); }
      catch (loadError) { runStarting = false; throw loadError; }
      if (!wasmModule) { runStarting = false; return; }
    }
    running = true;
    runStarting = false;
    monitoringMemoryTimeline = [];
    monitoringMemoryHasSnapshot = false;
    monitoringMqLastSnapshot = [];
    monitoringMqHasSnapshot = false;
    monitoringChannelsLastSnapshot = [];
    monitoringChannelsHasSnapshot = false;
    updateMonitoringPanel();
    syncMonitoringTimers();
    updateRunSaveButtons();
    if (fbDumpBtn) fbDumpBtn.disabled = true;
    setStatus('compiling');
    setTerminalOpen(true);
    const monitoringPrefs = FleditorSettings && FleditorSettings.getMonitoringPrefs
      ? FleditorSettings.getMonitoringPrefs() : null;
    if (monitoringPrefs && monitoringPrefs.autoOpenOnRun === true) setFbViewerOpen(true);
    scheduleLayoutRefresh();
    if (FleditorSettings.getTerminalPrefs().clearOnRun) {
      term.clear();
    }
    let runOutcome = {
      exitCode: 1,
      compileFailed: false,
      termination: FLAT_TERM.ERROR,
      panicDetail: '',
    };
    let sqliteSession = null;
    let lmdbSession = null;
    let namedMemorySession = null;
    try {
      await implicitSaveForRun();
      if (globalThis.FleditorProjectStorage) {
        await globalThis.FleditorProjectStorage.syncToMemfs(wasmModule, project, storageAdapter);
      } else {
        P.syncToMemfs(wasmModule, project.files);
      }
      // Project SQLite assets and persistent named memory are available only
      // when this WASM build includes DBSL. A dbsl=0 build must leave the
      // project's SQLite files untouched and must not run prepare/persist.
      const dbslAvailable = typeof wasmModule._flat_dbsl_set_path_prefix === 'function';
      if (storageAdapter && dbslAvailable && globalThis.FleditorDbslStorage) {
        sqliteSession = await globalThis.FleditorDbslStorage.prepare(wasmModule, project, storageAdapter);
        const dbslPrefs = FleditorSettings && FleditorSettings.getDbslPrefs ? FleditorSettings.getDbslPrefs() : { persistentMemory: false };
        namedMemorySession = await globalThis.FleditorDbslStorage.prepareNamedMemory(wasmModule, storageAdapter, dbslPrefs.persistentMemory === true);
      }
      if (storageAdapter && globalThis.FleditorDblmStorage) {
        lmdbSession = await globalThis.FleditorDblmStorage.prepare(wasmModule, project, storageAdapter);
      }
      const memfsBeforeRun = P.snapshotMemfsBytes(wasmModule);
      try {
        runOutcome = await runProjectEntry(wasmModule, runEntryPath());
      } finally {
        if (namedMemorySession && globalThis.FleditorDbslStorage) {
          const dbslPrefs = FleditorSettings && FleditorSettings.getDbslPrefs ? FleditorSettings.getDbslPrefs() : { persistentMemory: false };
          try {
            const memoryReport = await globalThis.FleditorDbslStorage.persistNamedMemory(wasmModule, storageAdapter, dbslPrefs.persistentMemory === true);
            if (memoryReport.saved) term.write('\r\n[dbsl] saved persistent named memory databases: ' + memoryReport.saved + '\r\n');
          } catch (memorySaveError) {
            term.write('\r\n[dbsl] unable to save persistent named memory: ' + memorySaveError.message + '\r\n');
          } finally { namedMemorySession = null; }
        }
        if (sqliteSession) {
          try {
            const sqliteReport = await globalThis.FleditorDbslStorage.persist(wasmModule, project, storageAdapter);
            if (sqliteReport.saved || sqliteReport.removed) {
              renderFileTree();
              if (sqliteReport.saved) term.write('\r\n[dbsl] saved SQLite project databases: ' + sqliteReport.paths.join(', ') + '\r\n');
              if (sqliteReport.removed) term.write('\r\n[dbsl] removed SQLite project databases: ' + sqliteReport.removedPaths.join(', ') + '\r\n');
            }
          } finally {
            globalThis.FleditorDbslStorage.clearPathPrefix(wasmModule);
            sqliteSession = null;
          }
        }
        if (lmdbSession) {
          try {
            const lmdbReport = await globalThis.FleditorDblmStorage.persist(wasmModule, project, storageAdapter);
            if (lmdbReport.saved || lmdbReport.removed) {
              renderFileTree();
              if (lmdbReport.saved) term.write('\r\n[dblm] saved LMDB project environments: ' + lmdbReport.paths.join(', ') + '\r\n');
              if (lmdbReport.removed) term.write('\r\n[dblm] removed LMDB project environments: ' + lmdbReport.removedPaths.join(', ') + '\r\n');
            }
          } finally {
            globalThis.FleditorDblmStorage.clearPathPrefix(wasmModule);
            lmdbSession = null;
          }
        }
      }
      const importReport = storageAdapter && globalThis.FleditorProjectStorage
        ? await globalThis.FleditorProjectStorage.syncMemfsChangesToStorage(wasmModule, project, storageAdapter, memfsBeforeRun)
        : P.syncMemfsChangesToProject(wasmModule, project, memfsBeforeRun);
      const importMsg = P.formatMemfsImportReport(importReport);
      updateFbViewerConnection();
      if (importMsg) {
        await persistProject();
        renderFileTree();
        term.write('\r\n' + importMsg + '\r\n');
      }
      if (hasOpenFile()) {
        loadFileIntoEditor(currentOpenPath());
      }
      updateFbViewerConnection();
    } catch (e) {
      if (sqliteSession && globalThis.FleditorDbslStorage) {
        try { globalThis.FleditorDbslStorage.clearPathPrefix(wasmModule); } catch (_sqlitePrefixError) {}
      }
      if (lmdbSession && globalThis.FleditorDblmStorage) {
        try { globalThis.FleditorDblmStorage.clearPathPrefix(wasmModule); } catch (_lmdbPrefixError) {}
      }
      term.write('\r\n[error] ' + e.message + '\r\n');
      runOutcome = {
        exitCode: 1,
        compileFailed: false,
        termination: FLAT_TERM.ERROR,
        panicDetail: '',
      };
      setStatus('failed', true);
    } finally {
      if (runOutcome.compileFailed) {
        writeTerminalEpilog('-- compile failed');
      } else {
        writeTerminalEpilog(
          runFinishedEpilog(
            runOutcome.exitCode,
            runOutcome.termination,
            runOutcome.panicDetail
          )
        );
      }
      // Capture the final allocator snapshot before marking the runtime disconnected.
      // This preserves peakBytes when execution finishes between polling ticks.
      try { refreshMonitoringMemoryStats(); } catch (_memoryFinalError) {}
      if (shutdownModal && shutdownModal.open) updateShutdownModal();
      running = false;
      runStarting = false;
      stopMonitoringTimers();
      if (shutdownModal && shutdownModal.open) completeShutdownModal();
      updateMonitoringPanel();
      updateRunSaveButtons();
      ioPendingWake = null;
      setStatus('idle');
    }
  }

  function initPanelResizers() {
    /** @type {null | (() => void)} */
    let cancelActiveDrag = null;

    function releasePointerSafe(el, pointerId) {
      if (!el || typeof el.hasPointerCapture !== 'function') {
        return;
      }
      try {
        if (el.hasPointerCapture(pointerId)) {
          el.releasePointerCapture(pointerId);
        }
      } catch (_e) {
        /* ignore */
      }
    }

    function stopActiveDrag() {
      if (cancelActiveDrag) {
        cancelActiveDrag();
        cancelActiveDrag = null;
      }
    }

    function startPointerDrag(e, captureEl, onMove, onEnd) {
      stopActiveDrag();
      const pointerId = e.pointerId;
      if (captureEl && captureEl.setPointerCapture) {
        try {
          captureEl.setPointerCapture(pointerId);
        } catch (_err) {
          /* ignore */
        }
      }
      document.body.classList.add('fleditor-resize-active');
      if (captureEl) {
        captureEl.classList.add('fleditor-splitter--active');
      }

      function cleanup() {
        document.removeEventListener('pointermove', onPointerMove);
        document.removeEventListener('pointerup', onPointerUp);
        document.removeEventListener('pointercancel', onPointerUp);
        window.removeEventListener('blur', onWindowBlur);
        document.body.classList.remove('fleditor-resize-active');
        if (captureEl) {
          captureEl.classList.remove('fleditor-splitter--active');
        }
        releasePointerSafe(captureEl, pointerId);
        cancelActiveDrag = null;
      }

      function onPointerMove(ev) {
        if (ev.pointerId !== pointerId) {
          return;
        }
        if (ev.pointerType === 'mouse' && ev.buttons === 0) {
          onPointerUp(ev);
          return;
        }
        onMove(ev.clientX, ev.clientY);
      }

      function onPointerUp(ev) {
        if (ev.pointerId !== pointerId) {
          return;
        }
        cleanup();
        if (onEnd) {
          onEnd();
        }
      }

      function onWindowBlur() {
        cleanup();
        if (onEnd) {
          onEnd();
        }
      }

      document.addEventListener('pointermove', onPointerMove);
      document.addEventListener('pointerup', onPointerUp);
      document.addEventListener('pointercancel', onPointerUp);
      window.addEventListener('blur', onWindowBlur);
      cancelActiveDrag = cleanup;
    }

    function isInteractiveTarget(el) {
      return !!(el && el.closest && el.closest('button, a, input, textarea, select'));
    }

    if (projectPanelResize && mainLayout && projectPanel) {
      projectPanelResize.addEventListener('pointerdown', function (e) {
        if (e.button !== 0 || isStackLayout() || !layoutState.projectOpen) {
          return;
        }
        e.preventDefault();
        const mainRect = mainLayout.getBoundingClientRect();
        const maxW = Math.min(560, Math.floor(mainRect.width * 0.55));
        startPointerDrag(
          e,
          projectPanelResize,
          function (clientX) {
            const w = L.clampProjectWidthPx(Math.min(maxW, clientX - mainRect.left));
            layoutState.projectWidthPx = w;
            projectPanel.style.width = w + 'px';
            scheduleLayoutRefresh();
          },
          function () {
            persistLayout();
          }
        );
      });
    }

    if (editorPanelResize && mainLayout) {
      editorPanelResize.addEventListener('pointerdown', function (e) {
        if (e.button !== 0 || !isStackLayout() || isInteractiveTarget(e.target)) {
          return;
        }
        e.preventDefault();
        const lockedPanelHeights = [
          [terminalPanel, 'stackTerminalHeightPx'],
          [fbViewerPanel, 'stackFbViewerHeightPx'],
          [fbDumpPanel, 'stackFbDumpHeightPx'],
        ].filter(function (item) {
          return item[0] && !item[0].hidden;
        }).map(function (item) {
          captureStackPanelHeight(item[0], item[1]);
          return [item[0], layoutState[item[1]]];
        });
        const mainRect = mainLayout.getBoundingClientRect();
        startPointerDrag(
          e,
          editorPanelResize,
          function (_x, clientY) {
            const frac = L.clampStackProjectFraction((clientY - mainRect.top) / mainRect.height);
            layoutState.stackProjectFraction = frac;
            const stackPct = Math.round(frac * 1000) / 10;
            if (projectPanel) {
              projectPanel.style.flexBasis = stackPct + '%';
            }
            lockedPanelHeights.forEach(function (item) {
              item[0].style.flexBasis = item[1] + 'px';
              item[0].style.flexGrow = '0';
              item[0].style.flexShrink = '0';
            });
            scheduleLayoutRefresh();
          },
          function () {
            persistLayout();
          }
        );
      });
    }

    function initBottomPanelResizer(handle, panel, openKey, stackKey, fractionKey) {
      if (!handle || !panel || !workPanel) return;
      handle.addEventListener('pointerdown', function (e) {
        if (e.button !== 0 || !layoutState[openKey] || isInteractiveTarget(e.target) ||
            (e.target.closest && e.target.closest('.fleditor-fbviewer-connection'))) return;
        e.preventDefault();
        const stack = isStackLayout();
        startPointerDrag(
          e,
          handle,
          function (_x, clientY) {
            const workRect = workPanel.getBoundingClientRect();
            const panelRect = panel.getBoundingClientRect();
            const requested = panelRect.bottom - clientY;
            if (stack) {
              const px = L.clampStackTerminalHeightPx(requested, workRect.height);
              layoutState[stackKey] = px;
              panel.style.flexBasis = px + 'px';
            } else {
              const frac = L.clampFraction(requested / workRect.height);
              layoutState[fractionKey] = frac;
              panel.style.flexBasis = (Math.round(frac * 1000) / 10) + '%';
            }
            scheduleLayoutRefresh();
          },
          function () { persistLayout(); }
        );
      });
    }

    initBottomPanelResizer(terminalPanelResize, terminalPanel, 'terminalOpen', 'stackTerminalHeightPx', 'terminalFraction');
    initBottomPanelResizer(fbViewerPanelResize, fbViewerPanel, 'fbViewerOpen', 'stackFbViewerHeightPx', 'fbViewerFraction');
    initBottomPanelResizer(fbDumpPanelResize, fbDumpPanel, 'fbDumpOpen', 'stackFbDumpHeightPx', 'fbDumpFraction');

    if (typeof stackLayoutMq.addEventListener === 'function') {
      stackLayoutMq.addEventListener('change', function () {
        const nowStack = isStackLayout();
        syncLayoutModePanelSizing(!nowStack, nowStack);
        applyLayout();
      });
    } else if (typeof stackLayoutMq.addListener === 'function') {
      stackLayoutMq.addListener(function () {
        const nowStack = isStackLayout();
        syncLayoutModePanelSizing(!nowStack, nowStack);
        applyLayout();
      });
    }
  }

  function initLayoutControls() {
    applyLayout();
    initPanelResizers();
    if (projectPanelToggle) {
      projectPanelToggle.addEventListener('click', () => setProjectOpen(false));
    }
    if (terminalPanelToggle) {
      terminalPanelToggle.addEventListener('click', () => setTerminalOpen(false));
    }
    if (fbViewerPanelToggle) {
      fbViewerPanelToggle.addEventListener('click', () => setFbViewerOpen(false));
    }
    if (fbDumpPanelToggle) fbDumpPanelToggle.addEventListener('click', () => setFbDumpOpen(false));
    if (dockRestoreProject) {
      dockRestoreProject.addEventListener('click', () => setProjectOpen(true));
    }
    if (dockRestoreTerminal) {
      dockRestoreTerminal.addEventListener('click', () => setTerminalOpen(true));
    }
    if (dockRestoreFbViewer) {
      dockRestoreFbViewer.addEventListener('click', () => setFbViewerOpen(true));
    }
    if (dockRestoreFbDump) {
      dockRestoreFbDump.addEventListener('click', () => setFbDumpOpen(true));
    }
    const taskListHost = document.getElementById('monitoringTasksList');
    const taskGraphHost = document.getElementById('monitoringTaskDependencyGraph');
    [taskListHost, taskGraphHost].forEach(function (host) {
      if (host) host.addEventListener('click', function (event) {
      const inspect = event.target.closest('[data-inspect-task-id]');
      if (inspect) {
        monitoringSelectedTaskId = Number(inspect.getAttribute('data-inspect-task-id')) || 0;
        refreshMonitoringRuntimeStats();
      }
      });
    });
    if (shutdownDiagnosticsFinished) shutdownDiagnosticsFinished.addEventListener('click', function (event) {
      const inspect = event.target.closest('[data-shutdown-inspect-task]');
      if (inspect) {
        const taskId = Number(inspect.getAttribute('data-shutdown-inspect-task')) || 0;
        const raw = wasmModule && wasmModule.ccall('flat_wasm_task_history_json', 'string', [], []);
        const history = raw ? JSON.parse(raw) : null;
        monitoringTaskHistoryLastSnapshot = history && Array.isArray(history.tasks) ? history.tasks : [];
        openTaskInspectorForTask(taskId);
      }
    });
    document.querySelectorAll('[data-task-filter]').forEach(function (button) {
      button.addEventListener('click', function () {
        monitoringTaskFilter = button.getAttribute('data-task-filter') || 'active';
        monitoringTaskHistoryPage = 0;
        refreshMonitoringRuntimeStats();
      });
    });
    ['monitoringTaskIdSearch', 'monitoringTaskSubscriptionFilter', 'monitoringTaskHistorySort'].forEach(function (id) {
      const control = document.getElementById(id);
      if (control) control.addEventListener('input', function () {
        monitoringTaskHistoryPage = 0;
        refreshMonitoringRuntimeStats();
      });
      if (control && control.tagName === 'SELECT') control.addEventListener('change', function () {
        monitoringTaskHistoryPage = 0;
        refreshMonitoringRuntimeStats();
      });
    });
    const taskHistoryPrev = document.getElementById('monitoringTaskHistoryPrev');
    const taskHistoryNext = document.getElementById('monitoringTaskHistoryNext');
    if (taskHistoryPrev) taskHistoryPrev.addEventListener('click', function () {
      monitoringTaskHistoryPage = Math.max(0, monitoringTaskHistoryPage - 1);
      refreshMonitoringRuntimeStats();
    });
    if (taskHistoryNext) taskHistoryNext.addEventListener('click', function () {
      monitoringTaskHistoryPage += 1;
      refreshMonitoringRuntimeStats();
    });
    if (monitoringSections) {
      monitoringSections.addEventListener('click', function (event) {
        const button = event.target.closest('[data-monitoring-section]');
        if (button) selectMonitoringSection(button.getAttribute('data-monitoring-section'));
      });
    }
    updateMonitoringPanel();
    syncMonitoringTimers();
    window.addEventListener('resize', function () {
      if (activeMonitoringSection === 'memory' && monitoringMemoryHasSnapshot) drawMonitoringMemoryTimeline();
    });
    if (dockResetLayoutBtn) {
      dockResetLayoutBtn.addEventListener('click', resetLayout);
    }
  }

  function binaryGoToByte(index) {
    if (!binaryBuffer) {
      return;
    }
    let i = index;
    if (binaryBuffer.length === 0) {
      i = 0;
    } else {
      if (i < 0) {
        i = 0;
      }
      if (i >= binaryBuffer.length) {
        i = binaryBuffer.length - 1;
      }
    }
    binarySearchAnchor = i;
    binaryHighlightOffset = i;
    binarySearchMatchIndex = binarySearchMatches.indexOf(i);
    updateBinarySearchCountLabel();
    setBinaryPosFieldFromGrid(i);
    const page = Math.floor(i / H.BYTES_PER_PAGE);
    showBinaryPage(page);
  }

  function binarySearchStep(direction) {
    if (!binaryBuffer || !binarySearchInput) {
      return;
    }
    const q = binarySearchInput.value;
    if (!q.trim()) {
      showAlert('Enter a search pattern', 'Hex editor');
      return;
    }
    const pat = H.parseSearchPattern(q);
    if (!pat.ok) {
      showAlert(pat.error || 'Invalid search', 'Hex editor');
      return;
    }
    binarySearchMatches = H.findAllMatches(binaryBuffer, pat.bytes);
    const list = binarySearchMatches;
    if (!list.length) {
      binarySearchMatchIndex = -1;
      updateBinarySearchCountLabel();
      return;
    }
    let idx;
    const cur = list.indexOf(binarySearchAnchor);
    if (direction === 'next') {
      if (cur >= 0) {
        idx = (cur + 1) % list.length;
      } else {
        idx = list.findIndex(function (m) {
          return m > binarySearchAnchor;
        });
        if (idx < 0) {
          idx = 0;
        }
      }
    } else if (cur >= 0) {
      idx = (cur - 1 + list.length) % list.length;
    } else {
      idx = -1;
      for (let i = list.length - 1; i >= 0; i--) {
        if (list[i] < binarySearchAnchor) {
          idx = i;
          break;
        }
      }
      if (idx < 0) {
        idx = list.length - 1;
      }
    }
    binarySearchMatchIndex = idx;
    binaryGoToByte(list[idx]);
    updateBinarySearchCountLabel();
  }

  function initJsonlBar() {
    if (jsonlViewToggleBtn) {
      jsonlViewToggleBtn.addEventListener('click', function () {
        toggleJsonlView();
      });
    }
    if (jsonlFreeBtn) {
      jsonlFreeBtn.addEventListener('click', function () {
        setJsonlPanelMode('free');
      });
    }
    if (jsonlLockBtn) {
      jsonlLockBtn.addEventListener('click', function () {
        setJsonlPanelMode('lock');
      });
    }
    if (jsonlWordWrapBtn) {
      jsonlWordWrapBtn.addEventListener('click', function () {
        jsonlWordWrapEnabled = !jsonlWordWrapEnabled;
        syncJsonlWordWrapUi();
      });
      syncJsonlWordWrapUi();
    }
    if (jsonlApplyBtn) {
      jsonlApplyBtn.addEventListener('click', function () {
        if (!jsonlSession || jsonlSession.selected == null) return;
        if (jsonlSession.panelMode === 'free') {
          commitJsonlFreeDraftToLines(true);
        }
        renderJsonlRecords();
        recomputeJsonlDirty();
      });
    }
    if (jsonlRevertBtn) {
      jsonlRevertBtn.addEventListener('click', function () {
        if (!jsonlSession || jsonlSession.selected == null) return;
        loadJsonlSelectedIntoPanel();
        renderJsonlRecords();
        recomputeJsonlDirty();
      });
    }
    if (jsonlFreeTa) {
      jsonlFreeTa.addEventListener('input', function () {
        if (!jsonlSession || jsonlSession.panelMode !== 'free') return;
        jsonlSession.draftText = jsonlFreeTa.value;
        jsonlSession.draftDirty = true;
        const parsed = Jp.parseLine(jsonlFreeTa.value);
        if (parsed.empty) {
          if (jsonlFreeHint) {
            jsonlFreeHint.hidden = false;
            jsonlFreeHint.textContent = 'no json detected';
          }
          if (jsonlFreeErr) jsonlFreeErr.hidden = true;
          jsonlFreeTa.classList.remove('is-bad');
        } else if (!parsed.ok) {
          if (jsonlFreeHint) jsonlFreeHint.hidden = true;
          if (jsonlFreeErr) {
            jsonlFreeErr.hidden = false;
            jsonlFreeErr.textContent =
              parsed.error + (parsed.errorPos != null ? ' (position ' + parsed.errorPos + ')' : '');
          }
          jsonlFreeTa.classList.add('is-bad');
        } else {
          if (jsonlFreeHint) jsonlFreeHint.hidden = true;
          if (jsonlFreeErr) jsonlFreeErr.hidden = true;
          jsonlFreeTa.classList.remove('is-bad');
        }
        recomputeJsonlDirty();
      });
    }
    function jsonlSetPage(page) {
      if (!jsonlSession) return;
      confirmDiscardIfDirty(function () {
        commitJsonlFreeDraftToLines(false);
        recomputeJsonlSearchMatches();
        const pc = Jp.pageCount(Math.max(1, jsonlListItemCount()));
        jsonlSession.pageIndex = Math.max(0, Math.min(page, pc - 1));
        ensureJsonlSelectionOnPage();
        loadJsonlSelectedIntoPanel();
        renderJsonlRecords();
      });
    }
    const pagePrev = document.getElementById('jsonlPagePrev');
    const pageNext = document.getElementById('jsonlPageNext');
    if (pagePrev) {
      pagePrev.addEventListener('click', function () {
        if (!jsonlSession) return;
        jsonlSetPage(jsonlSession.pageIndex - 1);
      });
    }
    if (pageNext) {
      pageNext.addEventListener('click', function () {
        if (!jsonlSession) return;
        jsonlSetPage(jsonlSession.pageIndex + 1);
      });
    }
    if (jsonlPageInput) {
      function commitPageInput() {
        if (!jsonlSession) return;
        const raw = String(jsonlPageInput.value || '').trim();
        const page = Number(raw);
        recomputeJsonlSearchMatches();
        const pageCount = Jp.pageCount(Math.max(1, jsonlListItemCount()));
        if (!/^\d+$/.test(raw) || !Number.isSafeInteger(page) || page < 1 || page > pageCount) {
          updateJsonlBarMeta();
          return;
        }
        jsonlSetPage(page - 1);
      }
      jsonlPageInput.addEventListener('keydown', function (ev) {
        if (ev.key === 'Enter') {
          ev.preventDefault();
          commitPageInput();
          jsonlPageInput.blur();
        } else if (ev.key === 'Escape') {
          updateJsonlBarMeta();
          jsonlPageInput.blur();
        }
      });
      jsonlPageInput.addEventListener('change', commitPageInput);
      jsonlPageInput.addEventListener('blur', updateJsonlBarMeta);
    }

    // Splitter between JSONL line list and detail (col on desktop, row on mobile).
    const jsonlListResize = document.getElementById('jsonlListResize');
    if (jsonlListResize && jsonlRecordsHost) {
      let pointerId = null;
      let hostRect = { left: 0, top: 0, width: 0, height: 0 };
      let stackMode = false;
      function jsonlStackMode() {
        return !!(window.matchMedia && window.matchMedia('(max-width: 720px)').matches);
      }
      function syncJsonlResizeAria() {
        const stack = jsonlStackMode();
        jsonlListResize.setAttribute('aria-orientation', stack ? 'horizontal' : 'vertical');
        document.body.style.cursor = '';
      }
      function resizeJsonlListTo(clientX, clientY) {
        if (stackMode) {
          const minPx = 80;
          const maxPx = Math.max(minPx, hostRect.height - 150);
          const px = Math.max(minPx, Math.min(maxPx, clientY - hostRect.top));
          const pct = Math.max(15, Math.min(65, (px / hostRect.height) * 100));
          jsonlRecordsHost.style.setProperty('--fl-jsonl-list-height', pct.toFixed(2) + '%');
          return;
        }
        const minPx = 120;
        const maxPx = Math.max(minPx, hostRect.width - 220);
        const px = Math.max(minPx, Math.min(maxPx, clientX - hostRect.left));
        const pct = Math.max(18, Math.min(70, (px / hostRect.width) * 100));
        jsonlRecordsHost.style.setProperty('--fl-jsonl-list-width', pct.toFixed(2) + '%');
      }
      jsonlListResize.addEventListener('pointerdown', function (ev) {
        if (ev.button !== 0) return;
        const rect = jsonlRecordsHost.getBoundingClientRect();
        hostRect = { left: rect.left, top: rect.top, width: rect.width, height: rect.height };
        if (!hostRect.width || !hostRect.height) return;
        stackMode = jsonlStackMode();
        pointerId = ev.pointerId;
        ev.preventDefault();
        try { jsonlListResize.setPointerCapture(pointerId); } catch (_e) { /* ignore */ }
        document.body.classList.add('fleditor-resize-active');
        document.body.style.cursor = stackMode ? 'ns-resize' : 'col-resize';
      });
      jsonlListResize.addEventListener('pointermove', function (ev) {
        if (pointerId === null || ev.pointerId !== pointerId) return;
        resizeJsonlListTo(ev.clientX, ev.clientY);
      });
      function stopJsonlResize(ev) {
        if (pointerId === null || (ev && ev.pointerId !== pointerId)) return;
        try { jsonlListResize.releasePointerCapture(pointerId); } catch (_e) { /* ignore */ }
        pointerId = null;
        document.body.classList.remove('fleditor-resize-active');
        document.body.style.cursor = '';
      }
      jsonlListResize.addEventListener('pointerup', stopJsonlResize);
      jsonlListResize.addEventListener('pointercancel', stopJsonlResize);
      jsonlListResize.addEventListener('keydown', function (ev) {
        const stack = jsonlStackMode();
        const vertKeys = ev.key === 'ArrowUp' || ev.key === 'ArrowDown';
        const horizKeys = ev.key === 'ArrowLeft' || ev.key === 'ArrowRight';
        if (stack ? !vertKeys : !horizKeys) return;
        ev.preventDefault();
        const rect = jsonlRecordsHost.getBoundingClientRect();
        const listEl = jsonlListResize.previousElementSibling;
        if (!listEl) return;
        if (stack) {
          const current = listEl.getBoundingClientRect().height;
          const minPx = 80;
          const maxPx = Math.max(minPx, rect.height - 150);
          const delta = ev.key === 'ArrowUp' ? -24 : 24;
          const px = Math.max(minPx, Math.min(maxPx, current + delta));
          jsonlRecordsHost.style.setProperty(
            '--fl-jsonl-list-height',
            Math.max(15, Math.min(65, (px / rect.height) * 100)).toFixed(2) + '%'
          );
        } else {
          const current = listEl.getBoundingClientRect().width;
          const minPx = 120;
          const maxPx = Math.max(minPx, rect.width - 220);
          const delta = ev.key === 'ArrowLeft' ? -24 : 24;
          const px = Math.max(minPx, Math.min(maxPx, current + delta));
          jsonlRecordsHost.style.setProperty(
            '--fl-jsonl-list-width',
            Math.max(18, Math.min(70, (px / rect.width) * 100)).toFixed(2) + '%'
          );
        }
      });
      syncJsonlResizeAria();
      if (window.matchMedia) {
        const mql = window.matchMedia('(max-width: 720px)');
        const onChange = function () { syncJsonlResizeAria(); };
        if (mql.addEventListener) mql.addEventListener('change', onChange);
        else if (mql.addListener) mql.addListener(onChange);
      }
    }
    if (jsonlFindModeBtn) {
      jsonlFindModeBtn.addEventListener('click', function () {
        if (!jsonlSession) return;
        cycleJsonlFindMode();
        applyJsonlFindModeToSelection();
        syncJsonlFindModeUi();
        renderJsonlRecords();
      });
      syncJsonlFindModeUi();
    }
    if (jsonlSearchInput) {
      jsonlSearchInput.addEventListener('input', function () {
        recomputeJsonlSearchMatches();
        if ((jsonlFindMode === 'filter' || jsonlFindMode === 'advfilter') && jsonlSession) {
          jsonlSession.pageIndex = 0;
          if (jsonlListIsNarrowed() && jsonlSearchMatches.length) {
            if (jsonlSession.selected == null || jsonlSearchMatches.indexOf(jsonlSession.selected) < 0) {
              jsonlSession.selected = jsonlSearchMatches[0];
              loadJsonlSelectedIntoPanel();
            }
          }
          renderJsonlRecords();
          return;
        }
        if (jsonlSession && jsonlSession.panelMode === 'lock') renderJsonlLockPanel();
        updateJsonlSearchCount();
      });
    }
    const searchPrev = document.getElementById('jsonlSearchPrev');
    const searchNext = document.getElementById('jsonlSearchNext');
    if (searchPrev) searchPrev.addEventListener('click', function () { gotoJsonlSearchMatch(-1); });
    if (searchNext) searchNext.addEventListener('click', function () { gotoJsonlSearchMatch(1); });
    const helpDismiss = document.getElementById('jsonlHelpDismiss');
    if (helpDismiss) {
      helpDismiss.addEventListener('click', function () {
        if (jsonlHelpBanner) jsonlHelpBanner.hidden = true;
      });
    }
    if (jsonlTooLargeOpenRecords) {
      jsonlTooLargeOpenRecords.addEventListener('click', function () {
        openJsonlRecordsDespiteSize();
      });
    }
  }

  function initCsvBar() {
    if (csvViewToggleBtn) {
      csvViewToggleBtn.addEventListener('click', function () {
        toggleCsvView();
      });
    }
    if (csvFormatQuoteAllBtn) {
      csvFormatQuoteAllBtn.addEventListener('click', function () {
        const on = csvFormatQuoteAllBtn.getAttribute('aria-pressed') !== 'true';
        csvFormatQuoteAllBtn.setAttribute('aria-pressed', on ? 'true' : 'false');
        csvFormatQuoteAllBtn.classList.toggle('fleditor-csv-header-btn--active', on);
      });
    }
    if (csvFormatAutoDelimiterBtn) {
      csvFormatAutoDelimiterBtn.addEventListener('click', function () {
        const on = csvFormatAutoDelimiterBtn.getAttribute('aria-pressed') !== 'true';
        csvFormatAutoDelimiterBtn.setAttribute('aria-pressed', on ? 'true' : 'false');
        csvFormatAutoDelimiterBtn.classList.toggle('fleditor-csv-header-btn--active', on);
        if (csvFormatDelimiterSelect) {
          csvFormatDelimiterSelect.disabled = on;
        }
      });
    }
    if (csvFormatDelimiterSelect) {
      csvFormatDelimiterSelect.addEventListener('change', function () {
        if (!csvFormatAutoDelimiterBtn) return;
        csvFormatAutoDelimiterBtn.setAttribute('aria-pressed', 'false');
        csvFormatAutoDelimiterBtn.classList.remove('fleditor-csv-header-btn--active');
        csvFormatDelimiterSelect.disabled = false;
      });
    }
    if (csvFormatModalForm && csvFormatModal) {
      csvFormatModalForm.addEventListener('submit', function (e) {
        e.preventDefault();
        applyCsvFormatFromModal();
        csvFormatModal.close();
        updateCsvBarMeta();
      });
      csvFormatModal.addEventListener('cancel', function (e) {
        e.preventDefault();
        csvFormatModal.close();
      });
      const csvFormatCancel = document.getElementById('csvFormatModalCancel');
      if (csvFormatCancel) {
        csvFormatCancel.addEventListener('click', function () {
          csvFormatModal.close();
        });
      }
    }
    if (csvHeaderRowBtn) {
      csvHeaderRowBtn.addEventListener('click', function () {
        if (!csvSession) return;
        csvSession.headerRow = !csvSession.headerRow;
        if (editorViewMode === 'csv') renderCsvGrid();
        updateCsvBarMeta();
      });
    }
    const helpDismiss = document.getElementById('csvHelpDismiss');
    if (helpDismiss) {
      helpDismiss.addEventListener('click', function () {
        if (csvHelpBanner) csvHelpBanner.hidden = true;
      });
    }
    if (csvTooLargeOpenTable) {
      csvTooLargeOpenTable.addEventListener('click', function () {
        openCsvTableDespiteSize();
      });
    }
    if (csvSelectExtendBtn) {
      csvSelectExtendBtn.addEventListener('click', function () {
        csvSelectExtend = !csvSelectExtend;
        syncCsvSelectExtendBtn();
      });
    }
    if (csvCopyBtn) {
      csvCopyBtn.addEventListener('click', function () {
        if (!csvSession || editorViewMode !== 'csv') return;
        csvCopySelection();
      });
    }
    if (csvPasteBtn) {
      csvPasteBtn.addEventListener('click', function () {
        if (!csvSession || editorViewMode !== 'csv') return;
        void csvPasteFromBar();
      });
    }
    if (csvGoBtn && csvGoCell) {
      csvGoBtn.addEventListener('click', function () {
        if (!csvSession || editorViewMode !== 'csv') return;
        const p = CsvG.parseCellPos(csvGoCell.value, csvSession.rows);
        if (!p.ok) {
          showAlert(p.error || 'Invalid position', 'CSV editor');
          return;
        }
        csvGoToCell(p.r, p.c);
      });
    }
    if (csvSearchInput) {
      csvSearchInput.addEventListener('input', function () {
        recomputeCsvSearchMatches();
      });
    }
    if (csvSearchPrev) {
      csvSearchPrev.addEventListener('click', function () {
        csvSearchStep('prev');
      });
    }
    if (csvSearchNext) {
      csvSearchNext.addEventListener('click', function () {
        csvSearchStep('next');
      });
    }
    if (csvFormatBtn) {
      csvFormatBtn.addEventListener('click', function () {
        openCsvFormatDialog();
      });
    }
    if (textFormatBtn) {
      textFormatBtn.addEventListener('click', function () {
        openTextFormatDialog();
      });
    }
    if (textFormatModalForm && textFormatModal) {
      textFormatModalForm.addEventListener('submit', function (e) {
        e.preventDefault();
        applyTextFormatFromModal();
        textFormatModal.close();
        updateEditorHeader();
      });
      textFormatModal.addEventListener('cancel', function (e) {
        e.preventDefault();
        textFormatModal.close();
      });
      const textFormatCancel = document.getElementById('textFormatModalCancel');
      if (textFormatCancel) {
        textFormatCancel.addEventListener('click', function () {
          textFormatModal.close();
        });
      }
    }
    if (csvTableSizeBtn) {
      csvTableSizeBtn.addEventListener('click', function () {
        if (!csvSession || editorViewMode !== 'csv') return;
        openCsvTableSizeDialog();
      });
    }
    if (csvTableSizeModalForm && csvTableSizeModal) {
      csvTableSizeModalForm.addEventListener('submit', function (e) {
        e.preventDefault();
        void (async function () {
          const ok = await applyCsvTableSizeFromInputs();
          if (ok) csvTableSizeModal.close();
        })();
      });
      csvTableSizeModal.addEventListener('cancel', function (e) {
        e.preventDefault();
        csvTableSizeModal.close();
      });
      const csvTableSizeCancel = document.getElementById('csvTableSizeModalCancel');
      if (csvTableSizeCancel) {
        csvTableSizeCancel.addEventListener('click', function () {
          csvTableSizeModal.close();
        });
      }
    }
  }

  function initBinaryBar() {
    const helpDismiss = document.getElementById('binaryHelpDismiss');
    if (helpDismiss) {
      helpDismiss.addEventListener('click', function () {
        try {
          localStorage.setItem(BINARY_HELP_DISMISS_KEY, '1');
        } catch (_e) {
          /* ignore */
        }
        const banner = document.getElementById('binaryHelpBanner');
        if (banner) {
          banner.hidden = true;
        }
      });
    }
    const startBtn = document.getElementById('binaryPageStart');
    const prevBtn = document.getElementById('binaryPagePrev');
    const nextBtn = document.getElementById('binaryPageNext');
    const endBtn = document.getElementById('binaryPageEnd');
    const goBtn = document.getElementById('binaryGoBtn');
    const searchPrev = document.getElementById('binarySearchPrev');
    const searchNext = document.getElementById('binarySearchNext');
    const insertBtn = document.getElementById('binaryInsertBtn');
    const deleteBtn = document.getElementById('binaryDeleteBtn');
    const sizeBtn = document.getElementById('binarySizeBtn');
    const revertBtn = document.getElementById('binaryRevertBtn');
    const importBtn = document.getElementById('binaryImportBtn');
    const downloadBtn = document.getElementById('binaryDownloadBtn');

    function pageNav(target) {
      if (editorViewMode !== 'binary' || !binaryBuffer) {
        return;
      }
      const pages = H.pageCountForLength(binaryBuffer.length);
      if (target === 'start') {
        showBinaryPage(0);
      } else if (target === 'end') {
        showBinaryPage(pages - 1);
      } else if (target === 'prev') {
        showBinaryPage(binaryPage - 1);
      } else if (target === 'next') {
        showBinaryPage(binaryPage + 1);
      }
    }

    if (startBtn) {
      startBtn.addEventListener('click', function () {
        pageNav('start');
      });
    }
    if (prevBtn) {
      prevBtn.addEventListener('click', function () {
        pageNav('prev');
      });
    }
    if (nextBtn) {
      nextBtn.addEventListener('click', function () {
        pageNav('next');
      });
    }
    if (endBtn) {
      endBtn.addEventListener('click', function () {
        pageNav('end');
      });
    }
    if (goBtn && binaryGoOffset) {
      goBtn.addEventListener('click', function () {
        const p = H.parseByteOffset(binaryGoOffset.value);
        if (!p.ok) {
          showAlert(p.error, 'Hex editor');
          return;
        }
        if (!binaryBuffer || binaryBuffer.length === 0) {
          showAlert('Empty file', 'Hex editor');
          return;
        }
        if (p.value >= binaryBuffer.length) {
          showAlert('Offset out of range (0..' + (binaryBuffer.length - 1) + ')', 'Hex editor');
          return;
        }
        binaryGoToByte(p.value);
      });
    }
    if (searchPrev) {
      searchPrev.addEventListener('click', function () {
        binarySearchStep('prev');
      });
    }
    if (searchNext) {
      searchNext.addEventListener('click', function () {
        binarySearchStep('next');
      });
    }
    if (binarySearchInput) {
      binarySearchInput.addEventListener('input', function () {
        recomputeBinarySearchMatches();
      });
    }
    if (insertBtn) {
      insertBtn.addEventListener('click', async function () {
        if (editorViewMode !== 'binary' || !binaryBuffer) {
          return;
        }
        const offStr = await showPrompt({
          title: 'Insert bytes',
          message: 'Byte offset (decimal or 0x):',
          defaultValue: '0',
        });
        if (offStr == null) {
          return;
        }
        const offP = H.parseByteOffset(offStr);
        if (!offP.ok) {
          await showAlert(offP.error, 'Insert bytes');
          return;
        }
        const dataStr = await showPrompt({
          title: 'Insert bytes',
          message: 'Hex (e.g. 4865) or base64:',
          defaultValue: '',
        });
        if (dataStr == null) {
          return;
        }
        const payload = H.decodePayloadHexOrBase64(dataStr);
        if (!payload.ok) {
          await showAlert(payload.error, 'Insert bytes');
          return;
        }
        binaryBuffer = H.insertBytes(binaryBuffer, offP.value, payload.bytes);
        showBinaryPage(Math.floor(offP.value / H.BYTES_PER_PAGE));
        setDirty(!H.bytesEqual(binaryBuffer, binarySavedSnapshot));
        recomputeBinarySearchMatches();
        updateBinaryBarMeta();
      });
    }
    if (deleteBtn) {
      deleteBtn.addEventListener('click', async function () {
        if (editorViewMode !== 'binary' || !binaryBuffer) {
          return;
        }
        const offStr = await showPrompt({
          title: 'Delete bytes',
          message: 'Start offset:',
          defaultValue: '0',
        });
        if (offStr == null) {
          return;
        }
        const offP = H.parseByteOffset(offStr);
        if (!offP.ok) {
          await showAlert(offP.error, 'Delete bytes');
          return;
        }
        const countStr = await showPrompt({
          title: 'Delete bytes',
          message: 'Count:',
          defaultValue: '1',
        });
        if (countStr == null) {
          return;
        }
        const countP = H.parseByteOffset(countStr);
        if (!countP.ok) {
          await showAlert(countP.error, 'Delete bytes');
          return;
        }
        binaryBuffer = H.deleteBytes(binaryBuffer, offP.value, countP.value);
        showBinaryPage(binaryPage);
        setDirty(!H.bytesEqual(binaryBuffer, binarySavedSnapshot));
        recomputeBinarySearchMatches();
        updateBinaryBarMeta();
      });
    }
    if (sizeBtn) {
      sizeBtn.addEventListener('click', async function () {
        if (editorViewMode !== 'binary' || !binaryBuffer) {
          return;
        }
        const nStr = await showPrompt({
          title: 'Set file size',
          message: 'New size in bytes:',
          defaultValue: String(binaryBuffer.length),
        });
        if (nStr == null) {
          return;
        }
        const nP = H.parseByteOffset(nStr);
        if (!nP.ok) {
          await showAlert(nP.error, 'Set file size');
          return;
        }
        binaryBuffer = H.setFileSize(binaryBuffer, nP.value);
        showBinaryPage(0);
        setDirty(!H.bytesEqual(binaryBuffer, binarySavedSnapshot));
        recomputeBinarySearchMatches();
        updateBinaryBarMeta();
      });
    }
    if (revertBtn) {
      revertBtn.addEventListener('click', function () {
        if (editorViewMode !== 'binary' || !binarySavedSnapshot) {
          return;
        }
        binaryBuffer = H.copyBytes(binarySavedSnapshot);
        showBinaryPage(binaryPage);
        setDirty(false);
        recomputeBinarySearchMatches();
        updateBinaryBarMeta();
      });
    }
    if (importBtn && binaryImportFile) {
      importBtn.addEventListener('click', function () {
        binaryImportFile.click();
      });
      binaryImportFile.addEventListener('change', function () {
        const file = binaryImportFile.files && binaryImportFile.files[0];
        binaryImportFile.value = '';
        if (!file || editorViewMode !== 'binary') {
          return;
        }
        const reader = new FileReader();
        reader.onload = function () {
          const buf = new Uint8Array(reader.result);
          binaryBuffer = H.copyBytes(buf);
          showBinaryPage(0);
          setDirty(!H.bytesEqual(binaryBuffer, binarySavedSnapshot));
          updateBinaryBarMeta();
        };
        reader.readAsArrayBuffer(file);
      });
    }
    if (downloadBtn) {
      downloadBtn.addEventListener('click', function () {
        if (!binaryBuffer || !currentOpenPath()) {
          return;
        }
        const path = currentOpenPath();
        const name = path.split('/').pop() || 'download.bin';
        const blob = new Blob([binaryBuffer], { type: 'application/octet-stream' });
        const a = document.createElement('a');
        a.href = URL.createObjectURL(blob);
        a.download = name;
        a.click();
        URL.revokeObjectURL(a.href);
      });
    }
  }

  async function boot() {
    const uiwebWasmBridge = new FleditorUiWebWasmBridge({
      getModule: function () { return wasmModule; },
      onError: function (reason) {
        if (window.console && console.warn) console.warn('[UIWeb bridge]', reason);
      },
    });
    const uiwebHost = new FleditorUiWebHost({
      window: window,
      document: document,
      dialog: document.getElementById('uiwebAuthModal'),
      list: document.getElementById('uiwebAuthList'),
      count: document.getElementById('uiwebAuthCount'),
      status: document.getElementById('uiwebAuthStatus'),
      openButton: document.getElementById('uiwebAuthOpen'),
      cancelButton: document.getElementById('uiwebAuthCancel'),
      popupScriptUrl: 'js/fleditor-uiweb-popup.js',
      workspace: document.getElementById('uiwebWorkspace'),
      workspaceTabs: document.getElementById('uiwebWorkspaceTabs'),
      workspacePanels: document.getElementById('uiwebWorkspacePanels'),
      returnEditorButton: document.getElementById('uiwebReturnEditorBtn'),
      showWindowsButton: null,
      dockRestoreButton: document.getElementById('dockRestoreUiWeb'),
      onEvent: function (event) {
        uiwebWasmBridge.forward(event);
      },
    });
    window.fleditorUiWebHost = uiwebHost;
    if (window.FleditorTheme && typeof window.FleditorTheme.loadUiWebPrefs === 'function') {
      uiwebHost.configure(window.FleditorTheme.loadUiWebPrefs());
    }
    initIoModal();
    initUnsavedModal();
    initDeleteModal();
    initResetProjectModal();
    initPromptModal();
    initCsvPasteModal();
    initAlertModal();
    initNewFileModal();
    initBinaryBar();
    initCsvBar();
    initJsonlBar();
    FleditorSettings.init({
      appEl: document.querySelector('.fleditor-app'),
      getCm: function () {
        return cm;
      },
      getTerm: function () {
        return term;
      },
      onRefreshLayout: scheduleLayoutRefresh,
      showPrompt: showPrompt,
      showAlert: showAlert,
      getWasmToolchainVersion: getWasmToolchainVersion,
      getWasmMods: getWasmMods,
      getWasmModule: function () {
        return wasmModule;
      },
      getStorageAdapter: function () { return storageAdapter; },
      isRuntimeRunning: function () { return running; },
      onMonitoringChange: function (enabled) {
        monitoringEnabled = enabled !== false;
        if (wasmModule) {
          try { wasmModule.ccall('flat_wasm_monitoring_set_enabled', null, ['number'], [monitoringEnabled ? 1 : 0]); } catch (_monitoringToggleError) {}
        }
        if (!monitoringEnabled) stopMonitoringTimers();
        updateMonitoringPanel();
        syncMonitoringTimers();
      },
    });
    await initEditor();
    FleditorSettings.applyEditorPrefs();
    initTerminal();
    FleditorSettings.applyTerminalTheme();
    initLayoutControls();
    window.addEventListener('resize', scheduleLayoutRefresh);
    clearBtn.addEventListener('click', () => term.clear());
    runBtn.addEventListener('click', () => { if (running) onStop(); else onRun(); });
    if (shutdownCloseBtn) shutdownCloseBtn.addEventListener('click', closeShutdownModal);
    if (shutdownForceBtn) shutdownForceBtn.addEventListener('click', onForceStop);
    if (shutdownModal) shutdownModal.addEventListener('cancel', (event) => event.preventDefault());
    if (fbDumpBtn) fbDumpBtn.addEventListener('click', () => onFbDump());
    if (codeMapBtn) {
      codeMapBtn.addEventListener('click', function () {
        if (editorViewMode !== 'flatl' || !hasOpenFile()) return;
        setCodeMapVisible(!codeMapVisible);
      });
    }
    saveBtn.addEventListener('click', () => saveCurrentFile());
    undoBtn.addEventListener('click', () => {
      cm.undo();
      updateUndoRedoButtons();
    });
    redoBtn.addEventListener('click', () => {
      cm.redo();
      updateUndoRedoButtons();
    });
    newFileBtn.addEventListener('click', onNewFile);
    newFolderBtn.addEventListener('click', onNewFolder);
    initProjectManagement();
    if (projectManageBtn) {
      projectManageBtn.addEventListener('click', openProjectManagement);
    }
    loadWasm().then((m) => {
      wasmModule = m;
      if (m) {
        showBanner('');
        if (typeof FleditorSettings !== 'undefined' && FleditorSettings.refreshAboutPanel) {
          FleditorSettings.refreshAboutPanel();
        }
      }
    });
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', boot);
  } else {
    boot();
  }
})();
