/* Storage-aware asynchronous file operations for FLEditor projects.
 * Backend selection is always explicit metadata; paths/extensions never decide it.
 */
(function (global) {
  'use strict';

  const persistedPayloadCache = new WeakMap();

  function payloadCache(project) {
    let state = persistedPayloadCache.get(project);
    if (!state || state.projectId !== project.projectId) {
      state = { projectId: project.projectId, values: new Map() };
      persistedPayloadCache.set(project, state);
    }
    return state.values;
  }

  function requireProject(project) {
    if (!project || !project.files || typeof project.files !== 'object') {
      throw new Error('A valid FLEditor project is required.');
    }
  }

  function ensureProjectId(project) {
    if (!project.projectId) project.projectId = global.FleditorProject.createProjectId();
    return project.projectId;
  }

  function requireStorage(storage) {
    if (!storage || typeof storage.open !== 'function' || typeof storage.getMetadata !== 'function') {
      throw new Error('A compatible FLEditor storage adapter is required.');
    }
  }

  function normalize(path) {
    const P = global.FleditorProject;
    const result = global.FleditorStorage && global.FleditorStorage.normalizePath
      ? global.FleditorStorage.normalizePath(path) : P.normalizePath(path);
    if (!result) throw new Error('A non-empty file path is required.');
    return result;
  }

  function isCanonicalPath(path) {
    try { return typeof path === 'string' && !!path && normalize(path) === path; }
    catch (_error) { return false; }
  }

  function bytesFromValue(value) {
    const P = global.FleditorProject;
    const payload = P.projectValueToMemfsPayload(value);
    if (payload instanceof Uint8Array) return new Uint8Array(payload);
    return new TextEncoder().encode(String(payload == null ? '' : payload));
  }

  async function metadata(project, storage, path, createProjectMetadata) {
    requireProject(project);
    requireStorage(storage);
    const P = global.FleditorProject;
    ensureProjectId(project);
    await storage.open();
    const p = normalize(path);
    let meta = await storage.getMetadata(project.projectId, p);
    if (!meta && createProjectMetadata && Object.prototype.hasOwnProperty.call(project.files, p)) {
      if (typeof storage.registerProjectFile !== 'function') {
        throw new Error('Storage adapter cannot register project-backed files.');
      }
      meta = await storage.registerProjectFile(project.projectId, p);
    }
    return meta;
  }

  async function readFile(project, storage, path) {
    const P = global.FleditorProject;
    const p = normalize(path);
    const meta = await metadata(project, storage, p, true);
    if (!meta) throw new Error('Project file not found: ' + p);
    if (meta.storage === 'project') {
      if (!Object.prototype.hasOwnProperty.call(project.files, p)) {
        throw new Error('Project-backed file payload is missing: ' + p);
      }
      return project.files[p];
    }
    if (meta.storage !== 'indexeddb') throw new Error('Unsupported file storage backend: ' + meta.storage);
    if (meta.kind === 'sqlite') {
      return global.FleditorProject.bytesToProjectValueBinary(new Uint8Array(0));
    }
    project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(p)));
    return P.bytesToProjectValue(await storage.readFile(project.projectId, p), p);
  }

  async function writeFile(project, storage, path, value) {
    const p = normalize(path);
    const meta = await metadata(project, storage, p, true);
    if (!meta) throw new Error('Project file not found: ' + p);
    if (meta.storage === 'project') {
      project.files[p] = value;
      await persistProject(project, storage);
    } else if (meta.storage === 'indexeddb' && meta.kind === 'sqlite') {
      throw new Error('SQLite database files cannot be edited as ordinary project files; use dbsl.open(path).');
    } else if (meta.storage === 'indexeddb') {
      await storage.writeFile(project.projectId, p, bytesFromValue(value));
      payloadCache(project).set(p, value);
      project.files[p] = value;
      project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(p)));
      await persistProject(project, storage);
    } else {
      throw new Error('Unsupported file storage backend: ' + meta.storage);
    }
    return meta;
  }

  async function createFile(project, storage, path, value, backend) {
    requireProject(project);
    requireStorage(storage);
    const p = normalize(path);
    ensureProjectId(project);
    await storage.open();
    const existing = await storage.getMetadata(project.projectId, p);
    if (existing || Object.prototype.hasOwnProperty.call(project.files, p)) {
      throw new Error('Project file already exists: ' + p);
    }
    const selected = backend || 'project';
    let meta;
    if (selected === 'project') {
      meta = await storage.registerProjectFile(project.projectId, p);
      project.files[p] = value;
    } else if (selected === 'indexeddb') {
      if (typeof storage.createIndexedDbFile !== 'function') throw new Error('Storage adapter cannot create IndexedDB files.');
      meta = await storage.createIndexedDbFile(project.projectId, p, bytesFromValue(value));
      project.files[p] = value; // editor/tree cache; persistProject excludes its payload from localStorage
      payloadCache(project).set(p, value);
      project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(p)));
    } else {
      throw new Error('Unsupported file storage backend: ' + selected);
    }
    global.FleditorProject.ensureParentDirs(project, p);
    await persistProject(project, storage);
    return meta;
  }

  function isBinaryIndexedDbKind(kind) {
    return kind === 'sqlite' || kind === 'lmdb';
  }

  async function createSqliteDatabaseFile(project, storage, path, bytes) {
    requireProject(project);
    requireStorage(storage);
    if (typeof storage.createSqliteDatabaseFile !== 'function') {
      throw new Error('Storage adapter cannot create SQLite project assets.');
    }
    const p = normalize(path);
    ensureProjectId(project);
    await storage.open();
    if (await storage.getMetadata(project.projectId, p) || Object.prototype.hasOwnProperty.call(project.files, p)) {
      throw new Error('Project file already exists: ' + p);
    }
    const payload = bytes instanceof Uint8Array ? new Uint8Array(bytes) : new Uint8Array(bytes || 0);
    const meta = await storage.createSqliteDatabaseFile(project.projectId, p, payload);
    project.files[p] = global.FleditorProject.bytesToProjectValueBinary(new Uint8Array(0));
    project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(p)));
    project.sqliteDatabasePaths = Array.from(new Set((project.sqliteDatabasePaths || []).concat(p)));
    global.FleditorProject.ensureParentDirs(project, p);
    await persistProject(project, storage);
    return meta;
  }

  async function createLmdbEnvironmentFile(project, storage, path, bytes) {
    requireProject(project);
    requireStorage(storage);
    if (typeof storage.createLmdbEnvironmentFile !== 'function') {
      throw new Error('Storage adapter cannot create LMDB project assets.');
    }
    const p = normalize(path);
    ensureProjectId(project);
    await storage.open();
    if (await storage.getMetadata(project.projectId, p) || Object.prototype.hasOwnProperty.call(project.files, p)) {
      throw new Error('Project file already exists: ' + p);
    }
    const payload = bytes instanceof Uint8Array ? new Uint8Array(bytes) : new Uint8Array(bytes || 0);
    const meta = await storage.createLmdbEnvironmentFile(project.projectId, p, payload);
    project.files[p] = global.FleditorProject.bytesToProjectValueBinary(new Uint8Array(0));
    project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(p)));
    project.lmdbEnvironmentPaths = Array.from(new Set((project.lmdbEnvironmentPaths || []).concat(p)));
    global.FleditorProject.ensureParentDirs(project, p);
    await persistProject(project, storage);
    return meta;
  }

  async function renameFile(project, storage, oldPath, newPath) {
    const from = normalize(oldPath);
    const to = normalize(newPath);
    const meta = await metadata(project, storage, from, true);
    if (!meta) throw new Error('Project file not found: ' + from);
    if (await storage.getMetadata(project.projectId, to) || Object.prototype.hasOwnProperty.call(project.files, to)) {
      throw new Error('Project file already exists: ' + to);
    }
    if (meta.storage === 'project' && !Object.prototype.hasOwnProperty.call(project.files, from)) {
      throw new Error('Project-backed file payload is missing: ' + from);
    }
    if (meta.storage === 'indexeddb' && !Object.prototype.hasOwnProperty.call(project.files, from)) {
      project.files[from] = isBinaryIndexedDbKind(meta.kind)
        ? global.FleditorProject.bytesToProjectValueBinary(new Uint8Array(0))
        : global.FleditorProject.bytesToProjectValue(await storage.readFile(project.projectId, from), from);
    }
    const result = await storage.renameFile(project.projectId, from, to);
    if (meta.storage === 'project') {
      project.files[to] = project.files[from];
      delete project.files[from];
    } else {
      project.files[to] = project.files[from];
      delete project.files[from];
      const cache = payloadCache(project);
      cache.set(to, project.files[to]);
      cache.delete(from);
      project.indexedDbPaths = (project.indexedDbPaths || []).filter(path => path !== from).concat(to);
      if (meta.kind === 'sqlite') {
        project.sqliteDatabasePaths = (project.sqliteDatabasePaths || []).filter(path => path !== from).concat(to);
      }
      if (meta.kind === 'lmdb') {
        project.lmdbEnvironmentPaths = (project.lmdbEnvironmentPaths || []).filter(path => path !== from).concat(to);
      }
    }
    global.FleditorProject.ensureParentDirs(project, to);
    await persistProject(project, storage);
    return result;
  }

  async function copyFile(project, storage, sourcePath, destinationPath) {
    const from = normalize(sourcePath);
    const to = normalize(destinationPath);
    const meta = await metadata(project, storage, from, true);
    if (!meta) throw new Error('Project file not found: ' + from);
    if (await storage.getMetadata(project.projectId, to) || Object.prototype.hasOwnProperty.call(project.files, to)) {
      throw new Error('Project file already exists: ' + to);
    }
    let result;
    if (meta.storage === 'project') {
      if (!Object.prototype.hasOwnProperty.call(project.files, from)) {
        throw new Error('Project-backed file payload is missing: ' + from);
      }
      project.files[to] = project.files[from];
      result = await storage.registerProjectFile(project.projectId, to);
    } else {
      if (!Object.prototype.hasOwnProperty.call(project.files, from)) {
        project.files[from] = isBinaryIndexedDbKind(meta.kind)
          ? global.FleditorProject.bytesToProjectValueBinary(new Uint8Array(0))
          : global.FleditorProject.bytesToProjectValue(await storage.readFile(project.projectId, from), from);
      }
      payloadCache(project).set(from, project.files[from]);
      result = await storage.copyFile(project.projectId, from, to);
      project.files[to] = project.files[from];
      payloadCache(project).set(to, project.files[to]);
      project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(to)));
      if (meta.kind === 'sqlite') {
        project.sqliteDatabasePaths = Array.from(new Set((project.sqliteDatabasePaths || []).concat(to)));
      }
      if (meta.kind === 'lmdb') {
        project.lmdbEnvironmentPaths = Array.from(new Set((project.lmdbEnvironmentPaths || []).concat(to)));
      }
    }
    global.FleditorProject.ensureParentDirs(project, to);
    await persistProject(project, storage);
    return result;
  }

  async function deleteFile(project, storage, path) {
    const p = normalize(path);
    const meta = await metadata(project, storage, p, true);
    if (!meta) return false;
    const removed = await storage.deleteFile(project.projectId, p);
    delete project.files[p];
    payloadCache(project).delete(p);
    project.indexedDbPaths = (project.indexedDbPaths || []).filter(path => path !== p);
    project.sqliteDatabasePaths = (project.sqliteDatabasePaths || []).filter(path => path !== p);
    project.lmdbEnvironmentPaths = (project.lmdbEnvironmentPaths || []).filter(path => path !== p);
    await persistProject(project, storage);
    return removed;
  }

  async function syncToMemfs(Module, project, storage) {
    requireProject(project);
    ensureProjectId(project);
    const P = global.FleditorProject;
    const files = Object.assign({}, project.files);
    let indexeddbCount = 0;
    if (storage) {
      await storage.open();
      const records = await storage.listMetadata(project.projectId);
      for (const meta of records) {
        if (meta.storage === 'indexeddb' && meta.kind === 'sqlite') {
          // SQLite databases are mounted in their own private workspace.
          delete files[meta.path];
        } else if (meta.storage === 'indexeddb') {
          files[meta.path] = P.bytesToProjectValue(await storage.readFile(project.projectId, meta.path), meta.path);
          indexeddbCount++;
        }
      }
    }
    P.syncToMemfs(Module, files);
    return { files: Object.keys(files).length, indexeddb: indexeddbCount };
  }

  async function syncMemfsChangesToStorage(Module, project, storage, beforeBytesMap) {
    const P = global.FleditorProject;
    requireProject(project);
    ensureProjectId(project);
    const report = P.syncMemfsChangesToProject(Module, project, beforeBytesMap);
    if (!storage || !report.length) return report;
    await storage.open();
    for (const item of report) {
      const p = item.path;
      let meta = await storage.getMetadata(project.projectId, p);
      if (!meta) meta = await storage.registerProjectFile(project.projectId, p);
      if (meta.storage === 'indexeddb') {
        await storage.writeFile(project.projectId, p, bytesFromValue(project.files[p]));
        payloadCache(project).set(p, project.files[p]);
      }
    }
    await persistProject(project, storage);
    return report;
  }


  async function hydrateIndexedDbFiles(project, storage) {
    requireProject(project);
    requireStorage(storage);
    ensureProjectId(project);
    await storage.open();
    if (typeof storage.syncPayloadPaths === 'function') await storage.syncPayloadPaths(project.projectId);
    const records = await storage.listMetadata(project.projectId);
    const indexedRecords = records.filter(record => record.storage === 'indexeddb');
    const hydratedFiles = {};
    for (const record of indexedRecords) {
      if (isBinaryIndexedDbKind(record.kind)) {
        // Keep only a lightweight project-tree stub; database bytes stay in IndexedDB.
        hydratedFiles[record.path] = global.FleditorProject.bytesToProjectValueBinary(new Uint8Array(0));
      } else {
        const bytes = await storage.readFile(project.projectId, record.path);
        hydratedFiles[record.path] = global.FleditorProject.bytesToProjectValue(bytes, record.path);
      }
    }
    Object.assign(project.files, hydratedFiles);
    project.indexedDbPaths = indexedRecords.map(record => record.path);
    project.sqliteDatabasePaths = indexedRecords.filter(record => record.kind === 'sqlite').map(record => record.path);
    project.lmdbEnvironmentPaths = indexedRecords.filter(record => record.kind === 'lmdb').map(record => record.path);
    const cache = payloadCache(project);
    cache.clear();
    for (const path of project.indexedDbPaths) cache.set(path, project.files[path]);
    return { hydrated: indexedRecords.length, paths: project.indexedDbPaths.slice() };
  }

  // Persist only project-backed payloads in localStorage. IndexedDB-backed
  // values may exist in project.files as an editor cache, but their bytes stay
  // in IndexedDB and are never duplicated into the project JSON record.
  async function persistProject(project, storage) {
    requireProject(project);
    const P = global.FleditorProject;
    ensureProjectId(project);
    const projectFiles = {};
    const indexedDbPaths = new Set();
    if (storage) {
      requireStorage(storage);
      await storage.open();
      if (typeof storage.syncPayloadPaths === 'function') await storage.syncPayloadPaths(project.projectId);
      const records = await storage.listMetadata(project.projectId);
      for (const record of records) {
        if (record.storage === 'indexeddb') indexedDbPaths.add(record.path);
      }
    } else {
      (project.indexedDbPaths || []).forEach(path => indexedDbPaths.add(path));
    }
    for (const path of Object.keys(project.files)) {
      let meta = storage ? await storage.getMetadata(project.projectId, path) : null;
      if (!meta && storage) meta = await storage.registerProjectFile(project.projectId, path);
      if (meta && meta.storage === 'indexeddb') {
        indexedDbPaths.add(path);
        if (isBinaryIndexedDbKind(meta.kind)) {
          // SQLite/LMDB payloads are committed only by the runtime-boundary bridge.
          payloadCache(project).delete(path);
          continue;
        }
        const cache = payloadCache(project);
        if (cache.get(path) !== project.files[path]) {
          await storage.writeFile(project.projectId, path, bytesFromValue(project.files[path]));
          cache.set(path, project.files[path]);
        }
      } else {
        payloadCache(project).delete(path);
        projectFiles[path] = project.files[path];
      }
    }
    project.indexedDbPaths = Array.from(indexedDbPaths);
    P.saveProject({
      projectId: project.projectId,
      openPath: project.openPath,
      files: projectFiles,
      indexedDbPaths: Array.from(indexedDbPaths),
      dirs: project.dirs || []
    });
    return { projectFiles: Object.keys(projectFiles).length,
      indexeddbFiles: Object.keys(project.files).length - Object.keys(projectFiles).length };
  }

  async function deleteFiles(project, storage, paths) {
    requireProject(project);
    requireStorage(storage);
    ensureProjectId(project);
    await storage.open();
    const normalized = Array.from(new Set((paths || []).map(normalize)));
    const records = [];
    for (const path of normalized) {
      const meta = await storage.getMetadata(project.projectId, path);
      if (meta) records.push(meta);
    }
    let removed = 0;
    if (records.length && typeof storage.deleteFiles === 'function') {
      removed = await storage.deleteFiles(project.projectId, records.map(record => record.path));
    } else {
      for (const record of records) if (await storage.deleteFile(project.projectId, record.path)) removed++;
    }
    for (const path of normalized) {
      delete project.files[path];
      payloadCache(project).delete(path);
    }
    const deleted = new Set(normalized);
    project.indexedDbPaths = (project.indexedDbPaths || []).filter(path => !deleted.has(path));
    project.sqliteDatabasePaths = (project.sqliteDatabasePaths || []).filter(path => !deleted.has(path));
    project.lmdbEnvironmentPaths = (project.lmdbEnvironmentPaths || []).filter(path => !deleted.has(path));
    await persistProject(project, storage);
    return removed;
  }

  async function listOrphanPayloads(project, storage) {
    requireProject(project);
    requireStorage(storage);
    ensureProjectId(project);
    await storage.open();
    if (typeof storage.listOrphanPayloads !== 'function') throw new Error('Storage adapter cannot list orphan payloads.');
    return storage.listOrphanPayloads(project.projectId);
  }

  async function inspectOrphanPayload(project, storage, payloadId) {
    requireProject(project);
    requireStorage(storage);
    ensureProjectId(project);
    await storage.open();
    if (typeof storage.inspectOrphanPayload !== 'function') throw new Error('Storage adapter cannot inspect orphan payloads.');
    return storage.inspectOrphanPayload(project.projectId, payloadId);
  }

  async function restoreOrphanPayload(project, storage, storageId, destinationPath) {
    requireProject(project);
    requireStorage(storage);
    ensureProjectId(project);
    await storage.open();
    const path = normalize(destinationPath);
    const existingProjectPaths = Object.keys(project.files).map(normalize);
    if (existingProjectPaths.some(existing => existing === path || path.startsWith(existing + '/') || existing.startsWith(path + '/'))) {
      throw new Error('A project file or directory already conflicts with: ' + path);
    }
    const existingDirs = (project.dirs || []).map(normalize);
    if (existingDirs.some(existing => existing === path || existing.startsWith(path + '/'))) {
      throw new Error('A project directory already conflicts with: ' + path);
    }
    const metadataRecords = typeof storage.listMetadata === 'function'
      ? await storage.listMetadata(project.projectId) : [];
    if (metadataRecords.some(record => record && typeof record.path === 'string' &&
        (record.path === path || path.startsWith(record.path + '/') || record.path.startsWith(path + '/')))) {
      throw new Error('A project storage path already conflicts with: ' + path);
    }
    if (typeof storage.restoreOrphanPayload !== 'function') throw new Error('Storage adapter cannot restore orphan payloads.');
    const restored = await storage.restoreOrphanPayload(project.projectId, storageId, path);
    // Keep an exact in-memory snapshot. persistProject() updates the IndexedDB
    // cache and project indexes before writing localStorage, so a failed final
    // write must roll all of those mutations back, including parent dirs.
    const hadFile = Object.prototype.hasOwnProperty.call(project.files, path);
    const previousFile = project.files[path];
    const indexedDbPathsBefore = Array.isArray(project.indexedDbPaths)
      ? project.indexedDbPaths.slice() : project.indexedDbPaths;
    const dirsBefore = Array.isArray(project.dirs) ? project.dirs.slice() : project.dirs;
    const cache = payloadCache(project);
    const cacheHadPath = cache.has(path);
    const cachedValueBefore = cache.get(path);
    try {
      const bytes = await storage.readFile(project.projectId, path);
      project.files[path] = global.FleditorProject.bytesToProjectValue(bytes, path);
      cache.set(path, project.files[path]);
      project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(path)));
      global.FleditorProject.ensureParentDirs(project, path);
      await persistProject(project, storage);
      return restored;
    } catch (error) {
      if (hadFile) project.files[path] = previousFile;
      else delete project.files[path];
      if (cacheHadPath) cache.set(path, cachedValueBefore);
      else cache.delete(path);
      if (indexedDbPathsBefore === undefined) delete project.indexedDbPaths;
      else project.indexedDbPaths = indexedDbPathsBefore;
      if (dirsBefore === undefined) delete project.dirs;
      else project.dirs = dirsBefore;

      // Remove only the metadata association created above; retain the orphan payload and its path.
      if (typeof storage.detachRestoredOrphan === 'function') {
        try {
          await storage.detachRestoredOrphan(project.projectId, path, storageId, restored.previousPath);
        } catch (rollbackError) {
          const combined = new Error('Orphan restore failed and its storage association could not be rolled back: ' +
            (rollbackError && rollbackError.message ? rollbackError.message : rollbackError));
          combined.cause = error;
          combined.rollbackError = rollbackError;
          throw combined;
        }
      }
      throw error;
    }
  }

  async function deleteOrphanPayload(project, storage, payloadId) {
    requireProject(project);
    requireStorage(storage);
    ensureProjectId(project);
    await storage.open();
    if (typeof storage.deleteOrphanPayload !== 'function') throw new Error('Storage adapter cannot delete orphan payloads.');
    return storage.deleteOrphanPayload(project.projectId, payloadId);
  }

  async function auditProject(project, storage) {
    requireProject(project);
    requireStorage(storage);
    ensureProjectId(project);
    await storage.open();
    if (typeof storage.auditProject !== 'function') {
      throw new Error('Storage adapter does not support project consistency audits.');
    }
    return storage.auditProject(project.projectId, Object.keys(project.files), project.indexedDbPaths || []);
  }

  async function createRecoveryPlan(project, storage) {
    const report = await auditProject(project, storage);
    const listedIndexedDb = new Set((project.indexedDbPaths || []).map(normalize));
    const registerPaths = report.projectFilesMissingMetadata.filter(path => !listedIndexedDb.has(path));
    const records = await storage.listMetadata(project.projectId);
    const metadataByPath = new Map(records.map(record => [record.path, record]));
    const unsafeStorageIds = new Set(report.invalidPayloads
      .filter(item => item.storageId).map(item => item.storageId));
    for (const item of report.invalidMetadata) {
      if (item.reason === 'duplicate-payload-storage-id') {
        const record = metadataByPath.get(item.path);
        if (record && record.storageId) unsafeStorageIds.add(record.storageId);
      }
    }
    const cachePaths = report.indexedDbCacheMissing.filter(path => {
      const record = metadataByPath.get(path);
      return record && record.storage === 'indexeddb' &&
        !report.missingIndexedDbPayloads.some(item => item.path === path) &&
        !unsafeStorageIds.has(record.storageId);
    });
    const indexedPaths = records.filter(record => record && record.projectId === project.projectId &&
      record.storage === 'indexeddb' && isCanonicalPath(record.path) && typeof record.storageId === 'string' && record.storageId)
      .map(record => record.path).sort();
    const currentPaths = Array.from(new Set((project.indexedDbPaths || []).map(normalize))).sort();
    const actions = [];
    if (registerPaths.length) actions.push({
      id: 'register-project-metadata', type: 'register-project-metadata', paths: registerPaths,
      description: 'Register existing project-backed files that have no storage metadata.'
    });
    if (cachePaths.length) actions.push({
      id: 'hydrate-indexeddb-cache', type: 'hydrate-indexeddb-cache', paths: cachePaths,
      description: 'Restore editor cache entries from valid IndexedDB payloads.'
    });
    if (JSON.stringify(currentPaths) !== JSON.stringify(indexedPaths)) actions.push({
      id: 'sync-indexeddb-paths', type: 'sync-indexeddb-paths', paths: indexedPaths,
      description: 'Synchronize the project index with authoritative IndexedDB metadata.'
    });
    return {
      projectId: project.projectId,
      auditIssueCount: report.issueCount,
      actions,
      blocked: {
        missingPayloads: report.missingIndexedDbPayloads.length,
        staleMetadata: report.projectMetadataMissingFiles.length,
        orphanPayloads: report.orphanIndexedDbPayloads.length,
        invalidMetadata: report.invalidMetadata.length,
        invalidPayloads: report.invalidPayloads.length
      },
      applicable: actions.length > 0
    };
  }

  async function applyRecoveryPlan(project, storage, plan, selectedActionIds) {
    requireProject(project);
    requireStorage(storage);
    if (!plan || plan.projectId !== project.projectId || !Array.isArray(plan.actions)) {
      throw new Error('Invalid or mismatched storage recovery plan.');
    }
    const selected = new Set(Array.isArray(selectedActionIds) ? selectedActionIds : []);
    const actions = plan.actions.filter(action => selected.has(action.id));
    if (!actions.length) return { applied: [], registered: 0, hydrated: 0 };

    // Rebuild the preview immediately before applying it. If the underlying
    // project/storage changed since preview, require a fresh preview instead.
    const fresh = await createRecoveryPlan(project, storage);
    const freshById = new Map(fresh.actions.map(action => [action.id, action]));
    for (const action of actions) {
      const current = freshById.get(action.id);
      if (!current || JSON.stringify(current.paths) !== JSON.stringify(action.paths)) {
        throw new Error('Storage changed after the recovery preview. Run the audit and preview again.');
      }
    }

    let registered = 0;
    let hydrated = 0;
    let recoveryToken = { registered: [] };
    const previousIndexedDbPaths = (project.indexedDbPaths || []).slice();
    const cacheAction = actions.find(action => action.type === 'hydrate-indexeddb-cache');
    const previousCacheValues = new Map();
    if (cacheAction) {
      for (const path of cacheAction.paths) {
        previousCacheValues.set(path, Object.prototype.hasOwnProperty.call(project.files, path)
          ? project.files[path] : undefined);
      }
    }
    try {
      const registerAction = actions.filter(action => action.type === 'register-project-metadata');
      if (registerAction.length) {
        recoveryToken = await storage.applyRecovery(project.projectId, registerAction);
        registered = recoveryToken.count;
      }

      if (cacheAction) {
        for (const path of cacheAction.paths) {
          const bytes = await storage.readFile(project.projectId, path);
          project.files[path] = global.FleditorProject.bytesToProjectValue(bytes, path);
          payloadCache(project).set(path, project.files[path]);
          hydrated++;
        }
      }

      if (actions.some(action => action.type === 'sync-indexeddb-paths')) {
        const records = await storage.listMetadata(project.projectId);
        project.indexedDbPaths = records.filter(record => record && record.projectId === project.projectId &&
          record.storage === 'indexeddb' && isCanonicalPath(record.path) &&
          typeof record.storageId === 'string' && record.storageId)
          .map(record => record.path).sort();
      }
      // Persist only explicitly project-backed payloads. IndexedDB-backed values
      // in project.files are an editor cache and must never be copied into the
      // localStorage project record by the recovery path.
      const records = await storage.listMetadata(project.projectId);
      const metadataByPath = new Map(records.map(record => [record.path, record]));
      const projectFiles = {};
      for (const path of Object.keys(project.files)) {
        const meta = metadataByPath.get(path);
        if (meta && meta.storage === 'project') projectFiles[path] = project.files[path];
      }
      global.FleditorProject.saveProject({
        projectId: project.projectId,
        openPath: project.openPath,
        files: projectFiles,
        indexedDbPaths: project.indexedDbPaths || [],
        dirs: project.dirs || []
      });
    } catch (error) {
      for (const [path, previousValue] of previousCacheValues) {
        if (previousValue === undefined) {
          delete project.files[path];
          payloadCache(project).delete(path);
        } else {
          project.files[path] = previousValue;
          payloadCache(project).set(path, previousValue);
        }
      }
      project.indexedDbPaths = previousIndexedDbPaths;
      if (recoveryToken.registered && recoveryToken.registered.length &&
          typeof storage.rollbackRecovery === 'function') {
        await storage.rollbackRecovery(project.projectId, recoveryToken);
      }
      throw error;
    }
    return { applied: actions.map(action => action.id), registered, hydrated };
  }

  async function readArchiveBytes(project, storage, path) {
    const p = normalize(path);
    const meta = await metadata(project, storage, p, true);
    if (!meta) throw new Error('Project file not found: ' + p);
    if (meta.storage === 'indexeddb') return new Uint8Array(await storage.readFile(project.projectId, p));
    if (!Object.prototype.hasOwnProperty.call(project.files, p)) throw new Error('Project-backed file payload is missing: ' + p);
    return bytesFromValue(project.files[p]);
  }

  async function getFileMetadata(project, storage, path) {
    return metadata(project, storage, path, true);
  }

  async function listFiles(project, storage) {
    requireProject(project);
    ensureProjectId(project);
    const paths = new Set(Object.keys(project.files).map(normalize));
    if (storage) {
      await storage.open();
      const records = await storage.listMetadata(project.projectId);
      for (const record of records) paths.add(record.path);
    }
    return Array.from(paths).sort();
  }

  global.FleditorProjectStorage = {
    readFile, writeFile, createFile, createSqliteDatabaseFile, createLmdbEnvironmentFile, renameFile, copyFile, deleteFile, deleteFiles, listFiles, getFileMetadata,
    hydrateIndexedDbFiles, persistProject, readArchiveBytes, auditProject, createRecoveryPlan, applyRecoveryPlan,
    listOrphanPayloads, inspectOrphanPayload, restoreOrphanPayload, deleteOrphanPayload,
    syncToMemfs, syncMemfsChangesToStorage
  };
})(typeof window !== 'undefined' ? window : globalThis);
