/* Runtime-boundary bridge for project SQLite databases.
 * SQLite sees a private synchronous WASM filesystem; IndexedDB is touched only
 * before and after the runtime run, never from SQLite VFS callbacks.
 */
(function (global) {
  'use strict';

  const WORKSPACE = '/__flatl_sqlite__';

  function requireProject(project) {
    if (!project || typeof project.projectId !== 'string' || !project.projectId) {
      throw new Error('A project with a stable projectId is required for SQLite storage.');
    }
  }

  function requireRuntime(Module) {
    if (!Module || !Module.FS || typeof Module.FS.mkdirTree !== 'function') {
      throw new Error('WASM filesystem is unavailable for SQLite storage.');
    }
    if (typeof Module.ccall !== 'function') {
      throw new Error('WASM dbsl path bridge is unavailable; rebuild FLEditor WASM.');
    }
  }

  function normalizePath(path) {
    const Storage = global.FleditorStorage;
    const normalized = Storage && Storage.normalizePath
      ? Storage.normalizePath(path) : String(path || '').replace(/\\/g, '/').replace(/^\/+|\/+$/g, '');
    if (!normalized || normalized.split('/').some(part => part === '..')) {
      throw new Error('Invalid SQLite project path: ' + path);
    }
    return normalized;
  }

  function absolutePath(path) {
    return WORKSPACE + '/' + normalizePath(path);
  }

  function removeWorkspace(Module) {
    try {
      if (typeof Module.FS.rmTree === 'function') Module.FS.rmTree(WORKSPACE);
      else Module.FS.rmdir(WORKSPACE);
    } catch (_error) { /* workspace may not exist */ }
  }

  function listWorkspaceFiles(Module) {
    const result = [];
    function walk(directory, relative) {
      let names;
      try { names = Module.FS.readdir(directory); } catch (_error) { return; }
      for (const name of names) {
        if (name === '.' || name === '..') continue;
        const absolute = directory + '/' + name;
        const rel = relative ? relative + '/' + name : name;
        let stat;
        try { stat = Module.FS.stat(absolute); } catch (_error) { continue; }
        if (Module.FS.isDir(stat.mode)) walk(absolute, rel);
        else if (!/(?:-journal|-wal|-shm)$/.test(name)) result.push(rel);
      }
    }
    walk(WORKSPACE, '');
    return result.sort();
  }

  async function prepare(Module, project, storage) {
    requireProject(project);
    requireRuntime(Module);
    if (!storage || typeof storage.listSqliteDatabaseFiles !== 'function' ||
        typeof storage.readSqliteDatabaseFile !== 'function') {
      throw new Error('IndexedDB adapter does not support SQLite project assets.');
    }
    await storage.open();
    const records = await storage.listSqliteDatabaseFiles(project.projectId);
    if (typeof Module._flat_dbsl_set_path_prefix !== 'function') {
      if (records.length) throw new Error('This WASM build does not include dbsl; rebuild with dbsl=1 to open project databases.');
      return null;
    }
    if (typeof Module._flat_dbsl_clear_project_paths !== 'function' ||
        typeof Module._flat_dbsl_register_project_path !== 'function') {
      if (records.length) throw new Error('This WASM build lacks the SQLite project filesystem bridge; rebuild FLEditor WASM.');
      return null;
    }
    Module.ccall('flat_dbsl_clear_project_paths', 'number', [], []);
    const prefixRc = Module.ccall('flat_dbsl_set_path_prefix', 'number', ['string'], [WORKSPACE + '/']);
    if (prefixRc !== 0) throw new Error('Could not configure the private SQLite workspace path.');
    removeWorkspace(Module);
    Module.FS.mkdirTree(WORKSPACE);
    Module.FS.mkdirTree('/fleditor');
    try {
    for (const rawDir of (project.dirs || [])) {
      const dir = normalizePath(rawDir);
      Module.FS.mkdirTree(WORKSPACE + '/' + dir);
      Module.FS.mkdirTree('/fleditor/' + dir);
    }
    let loaded = 0;
    for (const record of records) {
      const path = normalizePath(record.path);
      const meta = await storage.getMetadata(project.projectId, path);
      if (!meta || meta.storage !== 'indexeddb' || meta.kind !== 'sqlite') {
        throw new Error('SQLite storage metadata changed while preparing: ' + path);
      }
      const bytes = await storage.readSqliteDatabaseFile(project.projectId, path);
      const target = absolutePath(path);
      const slash = target.lastIndexOf('/');
      if (slash > WORKSPACE.length) {
        const parent = target.slice(0, slash);
        Module.FS.mkdirTree(parent);
        Module.FS.mkdirTree('/fleditor/' + path.slice(0, path.lastIndexOf('/')));
      }
      Module.FS.writeFile(target, bytes);
      const registerRc = Module.ccall('flat_dbsl_register_project_path', 'number', ['string'], [path]);
      if (registerRc !== 0) throw new Error('Could not register SQLite project path: ' + path);
      loaded++;
    }
    return { projectId: project.projectId, loaded, workspace: WORKSPACE };
    } catch (error) {
      try { Module.ccall('flat_dbsl_set_path_prefix', 'number', ['string'], ['']); } catch (_e) {}
      try { Module.ccall('flat_dbsl_clear_project_paths', 'number', [], []); } catch (_e) {}
      removeWorkspace(Module);
      throw error;
    }
  }

  async function persist(Module, project, storage) {
    requireProject(project);
    requireRuntime(Module);
    if (!storage || typeof storage.commitSqliteDatabaseFiles !== 'function' ||
        typeof storage.acknowledgeSqliteDatabaseCommits !== 'function') {
      throw new Error('IndexedDB adapter does not support journaled atomic SQLite workspace commits.');
    }
    await storage.open();
    const files = listWorkspaceFiles(Module);
    const present = new Set(files);
    const records = await storage.listSqliteDatabaseFiles(project.projectId);
    const removed = records.map(record => normalizePath(record.path)).filter(path => !present.has(path));
    const writes = [];
    for (const relative of files) {
      const path = normalizePath(relative);
      const bytes = Module.FS.readFile(absolutePath(path));
      const meta = await storage.getMetadata(project.projectId, path);
      if (meta && (meta.storage !== 'indexeddb' || meta.kind !== 'sqlite')) {
        throw new Error('SQLite path collides with a non-SQLite project file: ' + path);
      }
      if (!meta && Object.prototype.hasOwnProperty.call(project.files, path)) {
        throw new Error('SQLite path collides with an existing project file: ' + path);
      }
      writes.push({ path, bytes });
    }

    // One IndexedDB readwrite transaction applies every database update and
    // removal. Validation or quota failures cannot leave a half-saved set.
    const committed = await storage.commitSqliteDatabaseFiles(project.projectId, writes, removed);
    const saved = committed.saved || [];
    const removedPaths = committed.removed || [];
    let recoveryPending = false;
    for (const path of removedPaths) delete project.files[path];
    for (const path of saved) {
      if (!Object.prototype.hasOwnProperty.call(project.files, path)) {
        const P = global.FleditorProject;
        if (!P || typeof P.bytesToProjectValueBinary !== 'function') {
          throw new Error('FLEditor project model cannot create a SQLite project-file stub.');
        }
        project.files[path] = P.bytesToProjectValueBinary(new Uint8Array(0));
      }
    }
    if (saved.length || removedPaths.length) {
      const removedSet = new Set(removedPaths);
      project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).filter(path => !removedSet.has(path)).concat(saved)));
      project.sqliteDatabasePaths = Array.from(new Set((project.sqliteDatabasePaths || []).filter(path => !removedSet.has(path)).concat(saved)));
      const P = global.FleditorProject;
      if (P && typeof P.ensureParentDirs === 'function') {
        for (const path of saved) P.ensureParentDirs(project, path);
      }
      if (!global.FleditorProjectStorage || typeof global.FleditorProjectStorage.persistProject !== 'function') {
        throw new Error('FLEditor project storage cannot persist the SQLite project index.');
      }
      // The SQLite payload transaction also writes a durable recovery record.
      // Keep that record until the separate project model save has succeeded.
      await global.FleditorProjectStorage.persistProject(project, storage);
      if (committed.commitId) {
        try {
          await storage.acknowledgeSqliteDatabaseCommits(project.projectId, [committed.commitId]);
        } catch (_ackError) {
          // A leftover journal entry is safe: startup reconciliation is idempotent.
          recoveryPending = true;
        }
      }
    }
    return { saved: saved.length, removed: removedPaths.length, paths: saved, removedPaths, recoveryPending };
  }

  async function recoverProject(project, storage) {
    requireProject(project);
    if (!storage || typeof storage.listPendingSqliteDatabaseCommits !== 'function' ||
        typeof storage.acknowledgeSqliteDatabaseCommits !== 'function') {
      throw new Error('IndexedDB adapter does not support SQLite project recovery journals.');
    }
    await storage.open();
    const pending = await storage.listPendingSqliteDatabaseCommits(project.projectId);
    if (!pending.length) return { recovered: 0, commits: 0, saved: 0, removed: 0 };

    const affected = new Set();
    for (const commit of pending) {
      for (const path of commit.savedPaths || []) affected.add(normalizePath(path));
      for (const path of commit.removedPaths || []) affected.add(normalizePath(path));
    }
    const currentRecords = await storage.listSqliteDatabaseFiles(project.projectId);
    const indexedPaths = new Set((project.indexedDbPaths || []).map(normalizePath).filter(Boolean));
    const sqlitePaths = new Set();
    let saved = 0;
    let removed = 0;
    const P = global.FleditorProject;

    for (const path of affected) {
      const meta = await storage.getMetadata(project.projectId, path);
      if (meta && meta.storage === 'indexeddb' && meta.kind === 'sqlite') {
        if (!P || typeof P.bytesToProjectValueBinary !== 'function') {
          throw new Error('FLEditor project model cannot create a SQLite project-file stub.');
        }
        if (!Object.prototype.hasOwnProperty.call(project.files, path)) {
          project.files[path] = P.bytesToProjectValueBinary(new Uint8Array(0));
          saved++;
        }
        indexedPaths.add(path);
        sqlitePaths.add(path);
        if (P && typeof P.ensureParentDirs === 'function') P.ensureParentDirs(project, path);
      } else if (!meta) {
        // The journal proves this path participated in a SQLite commit. Since
        // no newer metadata owns it, remove any stale project-model stub even
        // if hydration already rebuilt indexedDbPaths without the deleted path.
        if (Object.prototype.hasOwnProperty.call(project.files, path)) {
          delete project.files[path];
          removed++;
        }
        indexedPaths.delete(path);
      } else if (meta.storage === 'indexeddb') {
        // The path has since been reused by a generic IndexedDB file.
        indexedPaths.add(path);
      } else {
        // A project-backed file now owns this path; preserve its payload.
        indexedPaths.delete(path);
      }
    }

    // Keep unrelated IndexedDB files indexed and rebuild the SQLite subset
    // from authoritative metadata, not from stale project-model state.
    for (const record of currentRecords) {
      const path = normalizePath(record.path);
      indexedPaths.add(path);
      sqlitePaths.add(path);
      if (!Object.prototype.hasOwnProperty.call(project.files, path)) {
        if (!P || typeof P.bytesToProjectValueBinary !== 'function') {
          throw new Error('FLEditor project model cannot create a SQLite project-file stub.');
        }
        project.files[path] = P.bytesToProjectValueBinary(new Uint8Array(0));
        saved++;
      }
      if (P && typeof P.ensureParentDirs === 'function') P.ensureParentDirs(project, path);
    }
    project.indexedDbPaths = Array.from(indexedPaths);
    project.sqliteDatabasePaths = Array.from(sqlitePaths);

    if (!global.FleditorProjectStorage || typeof global.FleditorProjectStorage.persistProject !== 'function') {
      throw new Error('FLEditor project storage cannot persist a recovered SQLite project index.');
    }
    // Do not acknowledge until this separate durable project save succeeds.
    await global.FleditorProjectStorage.persistProject(project, storage);
    const acknowledged = await storage.acknowledgeSqliteDatabaseCommits(project.projectId,
      pending.map(commit => commit.commitId));
    return { recovered: pending.length, commits: pending.length, saved, removed, acknowledged };
  }

  function namedMemoryBridgeAvailable(Module) {
    return !!(Module && typeof Module.ccall === 'function' &&
      typeof Module._flat_dbsl_named_memory_stage === 'function' &&
      typeof Module._flat_dbsl_named_memory_snapshot_count === 'function');
  }

  async function prepareNamedMemory(Module, storage, persistent) {
    if (!namedMemoryBridgeAvailable(Module)) return { restored: 0, supported: false };
    Module.ccall('flat_dbsl_named_memory_snapshot_clear', null, [], []);
    if (!persistent || !storage || typeof storage.listNamedMemoryDatabases !== 'function') {
      return { restored: 0, supported: true };
    }
    const records = await storage.listNamedMemoryDatabases();
    let restored = 0;
    for (const record of records) {
      const bytes = await storage.readNamedMemoryDatabase(record.name);
      if (!bytes || !bytes.length) continue;
      const ptr = Module._malloc(bytes.length);
      if (!ptr) throw new Error('Unable to allocate memory for named SQLite database: ' + record.name);
      try {
        Module.HEAPU8.set(bytes, ptr);
        const rc = Module.ccall('flat_dbsl_named_memory_stage', 'number',
          ['string', 'number', 'number'], [record.name, ptr, bytes.length]);
        if (rc !== 0) throw new Error('Unable to stage named SQLite database: ' + record.name + ' (' + rc + ')');
      } finally { Module._free(ptr); }
      restored++;
    }
    return { restored, supported: true };
  }

  async function persistNamedMemory(Module, storage, persistent) {
    if (!namedMemoryBridgeAvailable(Module)) return { saved: 0, supported: false };
    let saved = 0;
    try {
      if (!persistent || !storage || typeof storage.writeNamedMemoryDatabase !== 'function') {
        return { saved: 0, supported: true };
      }
      const count = Module.ccall('flat_dbsl_named_memory_snapshot_count', 'number', [], []);
      for (let i = 0; i < count; i++) {
        const namePtr = Module._malloc(128);
        if (!namePtr) throw new Error('Unable to allocate named-memory name buffer.');
        let bytesPtr = 0;
        try {
          const nameRc = Module.ccall('flat_dbsl_named_memory_snapshot_name', 'number',
            ['number', 'number', 'number'], [i, namePtr, 128]);
          if (nameRc !== 0) throw new Error('Unable to read named-memory snapshot name.');
          const name = Module.UTF8ToString(namePtr);
          const size = Module.ccall('flat_dbsl_named_memory_snapshot_size', 'number', ['number'], [i]);
          if (!Number.isSafeInteger(size) || size <= 0) continue;
          bytesPtr = Module._malloc(size);
          if (!bytesPtr) throw new Error('Unable to allocate named-memory snapshot bytes: ' + name);
          const copyRc = Module.ccall('flat_dbsl_named_memory_snapshot_copy', 'number',
            ['number', 'number', 'number'], [i, bytesPtr, size]);
          if (copyRc !== 0) throw new Error('Unable to copy named-memory snapshot: ' + name);
          const bytes = Module.HEAPU8.slice(bytesPtr, bytesPtr + size);
          await storage.writeNamedMemoryDatabase(name, bytes);
          saved++;
        } finally {
          if (bytesPtr) Module._free(bytesPtr);
          Module._free(namePtr);
        }
      }
      return { saved, supported: true };
    } finally {
      Module.ccall('flat_dbsl_named_memory_snapshot_clear', null, [], []);
    }
  }

  function clearPathPrefix(Module) {
    if (!Module || typeof Module.ccall !== 'function' || typeof Module._flat_dbsl_set_path_prefix !== 'function') return;
    Module.ccall('flat_dbsl_set_path_prefix', 'number', ['string'], ['']);
    if (typeof Module._flat_dbsl_clear_project_paths === 'function') Module.ccall('flat_dbsl_clear_project_paths', 'number', [], []);
  }

  global.FleditorDbslStorage = { WORKSPACE, prepare, persist, recoverProject, clearPathPrefix, listWorkspaceFiles, prepareNamedMemory, persistNamedMemory };
})(typeof window !== 'undefined' ? window : globalThis);
