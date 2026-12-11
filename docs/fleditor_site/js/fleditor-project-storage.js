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
      project.files[from] = global.FleditorProject.bytesToProjectValue(await storage.readFile(project.projectId, from), from);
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
        project.files[from] = global.FleditorProject.bytesToProjectValue(await storage.readFile(project.projectId, from), from);
      }
      payloadCache(project).set(from, project.files[from]);
      result = await storage.copyFile(project.projectId, from, to);
      project.files[to] = project.files[from];
      payloadCache(project).set(to, project.files[to]);
      project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).concat(to)));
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
        if (meta.storage === 'indexeddb') {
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
    const records = await storage.listMetadata(project.projectId);
    const indexedRecords = records.filter(record => record.storage === 'indexeddb');
    const hydratedFiles = {};
    for (const record of indexedRecords) {
      const bytes = await storage.readFile(project.projectId, record.path);
      hydratedFiles[record.path] = global.FleditorProject.bytesToProjectValue(bytes, record.path);
    }
    Object.assign(project.files, hydratedFiles);
    project.indexedDbPaths = indexedRecords.map(record => record.path);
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
    let removed = 0;
    for (const rawPath of paths || []) {
      const p = normalize(rawPath);
      const meta = await storage.getMetadata(project.projectId, p);
      if (meta && await storage.deleteFile(project.projectId, p)) removed++;
      delete project.files[p];
      payloadCache(project).delete(p);
      project.indexedDbPaths = (project.indexedDbPaths || []).filter(path => path !== p);
    }
    await persistProject(project, storage);
    return removed;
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

  async function readArchiveBytes(project, storage, path) {
    const p = normalize(path);
    const meta = await metadata(project, storage, p, true);
    if (!meta) throw new Error('Project file not found: ' + p);
    if (meta.storage === 'indexeddb') return new Uint8Array(await storage.readFile(project.projectId, p));
    if (!Object.prototype.hasOwnProperty.call(project.files, p)) throw new Error('Project-backed file payload is missing: ' + p);
    return bytesFromValue(project.files[p]);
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
    readFile, writeFile, createFile, renameFile, copyFile, deleteFile, deleteFiles, listFiles,
    hydrateIndexedDbFiles, persistProject, readArchiveBytes, auditProject, syncToMemfs, syncMemfsChangesToStorage
  };
})(typeof window !== 'undefined' ? window : globalThis);
