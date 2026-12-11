/* Storage-aware asynchronous file operations for FLEditor projects.
 * Backend selection is always explicit metadata; paths/extensions never decide it.
 */
(function (global) {
  'use strict';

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
    return P.bytesToProjectValue(await storage.readFile(project.projectId, p), p);
  }

  async function writeFile(project, storage, path, value) {
    const p = normalize(path);
    const meta = await metadata(project, storage, p, true);
    if (!meta) throw new Error('Project file not found: ' + p);
    if (meta.storage === 'project') {
      project.files[p] = value;
      global.FleditorProject.saveProject(project);
    } else if (meta.storage === 'indexeddb') {
      await storage.writeFile(project.projectId, p, bytesFromValue(value));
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
    } else {
      throw new Error('Unsupported file storage backend: ' + selected);
    }
    global.FleditorProject.ensureParentDirs(project, p);
    global.FleditorProject.saveProject(project);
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
    const result = await storage.renameFile(project.projectId, from, to);
    if (meta.storage === 'project') {
      project.files[to] = project.files[from];
      delete project.files[from];
    }
    global.FleditorProject.ensureParentDirs(project, to);
    global.FleditorProject.saveProject(project);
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
      project.files[to] = project.files[from];
      result = await storage.registerProjectFile(project.projectId, to);
    } else {
      result = await storage.copyFile(project.projectId, from, to);
    }
    global.FleditorProject.ensureParentDirs(project, to);
    global.FleditorProject.saveProject(project);
    return result;
  }

  async function deleteFile(project, storage, path) {
    const p = normalize(path);
    const meta = await metadata(project, storage, p, true);
    if (!meta) return false;
    const removed = await storage.deleteFile(project.projectId, p);
    if (meta.storage === 'project') delete project.files[p];
    global.FleditorProject.saveProject(project);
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
        delete project.files[p];
      }
    }
    P.saveProject(project);
    return report;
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
    readFile, writeFile, createFile, renameFile, copyFile, deleteFile, listFiles,
    syncToMemfs, syncMemfsChangesToStorage
  };
})(typeof window !== 'undefined' ? window : globalThis);
