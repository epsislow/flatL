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
    if (!storage || typeof storage.commitSqliteDatabaseFiles !== 'function') {
      throw new Error('IndexedDB adapter does not support atomic SQLite workspace commits.');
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
      if (global.FleditorProjectStorage && typeof global.FleditorProjectStorage.persistProject === 'function') {
        await global.FleditorProjectStorage.persistProject(project, storage);
      }
    }
    return { saved: saved.length, removed: removedPaths.length, paths: saved, removedPaths };
  }

  function clearPathPrefix(Module) {
    if (!Module || typeof Module.ccall !== 'function' || typeof Module._flat_dbsl_set_path_prefix !== 'function') return;
    Module.ccall('flat_dbsl_set_path_prefix', 'number', ['string'], ['']);
    if (typeof Module._flat_dbsl_clear_project_paths === 'function') Module.ccall('flat_dbsl_clear_project_paths', 'number', [], []);
  }

  global.FleditorDbslStorage = { WORKSPACE, prepare, persist, clearPathPrefix, listWorkspaceFiles };
})(typeof window !== 'undefined' ? window : globalThis);
