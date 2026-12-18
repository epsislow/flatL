/* Runtime-boundary bridge for project LMDB environments (dblm).
 * LMDB uses a private synchronous WASM workspace; IndexedDB is touched only
 * before and after the runtime run.
 */
(function (global) {
  'use strict';

  const WORKSPACE = '/__flatl_lmdb__';
  const BUNDLE_MAGIC = new Uint8Array([0x46, 0x4c, 0x4d, 0x31]); /* FLM1 */
  const SKIP_FILES = new Set(['lock.mdb']);

  function requireProject(project) {
    if (!project || typeof project.projectId !== 'string' || !project.projectId) {
      throw new Error('A project with a stable projectId is required for LMDB storage.');
    }
  }

  function requireRuntime(Module) {
    if (!Module || !Module.FS || typeof Module.FS.mkdirTree !== 'function') {
      throw new Error('WASM filesystem is unavailable for LMDB storage.');
    }
    if (typeof Module.ccall !== 'function') {
      throw new Error('WASM dblm path bridge is unavailable; rebuild FLEditor WASM.');
    }
  }

  function normalizePath(path) {
    const Storage = global.FleditorStorage;
    const normalized = Storage && Storage.normalizePath
      ? Storage.normalizePath(path) : String(path || '').replace(/\\/g, '/').replace(/^\/+|\/+$/g, '');
    if (!normalized || normalized.split('/').some(part => part === '..')) {
      throw new Error('Invalid LMDB project path: ' + path);
    }
    return normalized;
  }

  function absolutePath(path) {
    return WORKSPACE + '/' + normalizePath(path);
  }

  function readUint32Le(bytes, offset) {
    return (bytes[offset] | (bytes[offset + 1] << 8) | (bytes[offset + 2] << 16) | (bytes[offset + 3] << 24)) >>> 0;
  }

  function writeUint32Le(target, offset, value) {
    target[offset] = value & 0xff;
    target[offset + 1] = (value >>> 8) & 0xff;
    target[offset + 2] = (value >>> 16) & 0xff;
    target[offset + 3] = (value >>> 24) & 0xff;
  }

  function writeUint16Le(target, offset, value) {
    target[offset] = value & 0xff;
    target[offset + 1] = (value >>> 8) & 0xff;
  }

  function isLmdbBundleBytes(bytes) {
    if (!bytes || bytes.length < 8) return false;
    for (let i = 0; i < BUNDLE_MAGIC.length; i++) {
      if (bytes[i] !== BUNDLE_MAGIC[i]) return false;
    }
    return true;
  }

  function packEnvironment(Module, envPath) {
    const root = absolutePath(envPath);
    const files = [];
    function walk(directory, relativePrefix) {
      let names;
      try { names = Module.FS.readdir(directory); } catch (_error) { return; }
      for (const name of names) {
        if (name === '.' || name === '..') continue;
        const absolute = directory + '/' + name;
        const rel = relativePrefix ? relativePrefix + '/' + name : name;
        let stat;
        try { stat = Module.FS.stat(absolute); } catch (_error) { continue; }
        if (Module.FS.isDir(stat.mode)) walk(absolute, rel);
        else if (!SKIP_FILES.has(name)) files.push({ name: rel, bytes: Module.FS.readFile(absolute) });
      }
    }
    try { walk(root, ''); } catch (_error) { files.length = 0; }
    files.sort((a, b) => a.name.localeCompare(b.name));
    let total = 8;
    const encoder = new TextEncoder();
    const encodedNames = files.map(file => encoder.encode(file.name));
    for (let i = 0; i < files.length; i++) {
      total += 2 + encodedNames[i].length + 4 + files[i].bytes.length;
    }
    const out = new Uint8Array(total);
    out.set(BUNDLE_MAGIC, 0);
    writeUint32Le(out, 4, files.length);
    let offset = 8;
    for (let i = 0; i < files.length; i++) {
      writeUint16Le(out, offset, encodedNames[i].length);
      offset += 2;
      out.set(encodedNames[i], offset);
      offset += encodedNames[i].length;
      writeUint32Le(out, offset, files[i].bytes.length);
      offset += 4;
      out.set(files[i].bytes, offset);
      offset += files[i].bytes.length;
    }
    return out;
  }

  function unpackEnvironment(Module, envPath, bytes) {
    const path = normalizePath(envPath);
    const root = absolutePath(path);
    try {
      if (typeof Module.FS.rmTree === 'function') Module.FS.rmTree(root);
      else Module.FS.rmdir(root);
    } catch (_error) { /* may not exist */ }
    Module.FS.mkdirTree(root);
    if (!bytes || !bytes.length) return;
    if (!isLmdbBundleBytes(bytes)) throw new Error('LMDB environment bundle has an invalid header: ' + path);
    const fileCount = readUint32Le(bytes, 4);
    let offset = 8;
    const decoder = new TextDecoder();
    for (let i = 0; i < fileCount; i++) {
      if (offset + 2 > bytes.length) throw new Error('Truncated LMDB bundle for: ' + path);
      const nameLen = bytes[offset] | (bytes[offset + 1] << 8);
      offset += 2;
      if (offset + nameLen + 4 > bytes.length) throw new Error('Truncated LMDB bundle entry for: ' + path);
      const name = decoder.decode(bytes.subarray(offset, offset + nameLen));
      offset += nameLen;
      const dataLen = readUint32Le(bytes, offset);
      offset += 4;
      if (offset + dataLen > bytes.length) throw new Error('Truncated LMDB bundle payload for: ' + path);
      const target = root + '/' + name;
      const slash = target.lastIndexOf('/');
      if (slash > root.length) Module.FS.mkdirTree(target.slice(0, slash));
      Module.FS.writeFile(target, bytes.subarray(offset, offset + dataLen));
      offset += dataLen;
    }
  }

  function removeWorkspace(Module) {
    try {
      if (typeof Module.FS.rmTree === 'function') Module.FS.rmTree(WORKSPACE);
      else Module.FS.rmdir(WORKSPACE);
    } catch (_error) { /* workspace may not exist */ }
  }

  function listWorkspaceEnvPaths(Module) {
    const result = new Set();
    function walk(directory, relative) {
      let names;
      try { names = Module.FS.readdir(directory); } catch (_error) { return; }
      let hasDataMdb = false;
      for (const name of names) {
        if (name === 'data.mdb') {
          try {
            const stat = Module.FS.stat(directory + '/' + name);
            if (!Module.FS.isDir(stat.mode)) hasDataMdb = true;
          } catch (_error) { /* ignore */ }
        }
      }
      if (hasDataMdb && relative) result.add(relative);
      for (const name of names) {
        if (name === '.' || name === '..') continue;
        const absolute = directory + '/' + name;
        let stat;
        try { stat = Module.FS.stat(absolute); } catch (_error) { continue; }
        if (Module.FS.isDir(stat.mode)) {
          const rel = relative ? relative + '/' + name : name;
          walk(absolute, rel);
        }
      }
    }
    walk(WORKSPACE, '');
    return Array.from(result).sort();
  }

  async function prepare(Module, project, storage) {
    requireProject(project);
    requireRuntime(Module);
    if (!storage || typeof storage.listLmdbEnvironmentFiles !== 'function' ||
        typeof storage.readLmdbEnvironmentFile !== 'function') {
      throw new Error('IndexedDB adapter does not support LMDB project assets.');
    }
    await storage.open();
    const records = await storage.listLmdbEnvironmentFiles(project.projectId);
    if (typeof Module._flat_dblm_set_path_prefix !== 'function') {
      if (records.length) throw new Error('This WASM build does not include dblm; rebuild with dblm=1 to open project environments.');
      return null;
    }
    if (typeof Module._flat_dblm_clear_project_paths !== 'function' ||
        typeof Module._flat_dblm_register_project_path !== 'function') {
      if (records.length) throw new Error('This WASM build lacks the LMDB project filesystem bridge; rebuild FLEditor WASM.');
      return null;
    }
    Module.ccall('flat_dblm_clear_project_paths', 'number', [], []);
    const prefixRc = Module.ccall('flat_dblm_set_path_prefix', 'number', ['string'], [WORKSPACE + '/']);
    if (prefixRc !== 0) throw new Error('Could not configure the private LMDB workspace path.');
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
        if (!meta || meta.storage !== 'indexeddb' || meta.kind !== 'lmdb') {
          throw new Error('LMDB storage metadata changed while preparing: ' + path);
        }
        const bytes = await storage.readLmdbEnvironmentFile(project.projectId, path);
        unpackEnvironment(Module, path, bytes);
        const registerRc = Module.ccall('flat_dblm_register_project_path', 'number', ['string'], [path]);
        if (registerRc !== 0) throw new Error('Could not register LMDB project path: ' + path);
        loaded++;
      }
      return { projectId: project.projectId, loaded, workspace: WORKSPACE };
    } catch (error) {
      try { Module.ccall('flat_dblm_set_path_prefix', 'number', ['string'], ['']); } catch (_e) {}
      try { Module.ccall('flat_dblm_clear_project_paths', 'number', [], []); } catch (_e) {}
      removeWorkspace(Module);
      throw error;
    }
  }

  async function persist(Module, project, storage) {
    requireProject(project);
    requireRuntime(Module);
    if (!storage || typeof storage.commitLmdbEnvironmentFiles !== 'function' ||
        typeof storage.acknowledgeLmdbEnvironmentCommits !== 'function') {
      throw new Error('IndexedDB adapter does not support journaled LMDB workspace commits.');
    }
    await storage.open();
    const envPaths = listWorkspaceEnvPaths(Module);
    const present = new Set(envPaths);
    const records = await storage.listLmdbEnvironmentFiles(project.projectId);
    const removed = records.map(record => normalizePath(record.path)).filter(path => !present.has(path));
    const writes = [];
    for (const relative of envPaths) {
      const path = normalizePath(relative);
      const bytes = packEnvironment(Module, path);
      const meta = await storage.getMetadata(project.projectId, path);
      if (meta && (meta.storage !== 'indexeddb' || meta.kind !== 'lmdb')) {
        throw new Error('LMDB path collides with a non-LMDB project file: ' + path);
      }
      if (!meta && Object.prototype.hasOwnProperty.call(project.files, path)) {
        throw new Error('LMDB path collides with an existing project file: ' + path);
      }
      writes.push({ path, bytes });
    }
    const committed = await storage.commitLmdbEnvironmentFiles(project.projectId, writes, removed);
    const saved = committed.saved || [];
    const removedPaths = committed.removed || [];
    let recoveryPending = false;
    for (const path of removedPaths) delete project.files[path];
    for (const path of saved) {
      if (!Object.prototype.hasOwnProperty.call(project.files, path)) {
        const P = global.FleditorProject;
        if (!P || typeof P.bytesToProjectValueBinary !== 'function') {
          throw new Error('FLEditor project model cannot create an LMDB project-file stub.');
        }
        project.files[path] = P.bytesToProjectValueBinary(new Uint8Array(0));
      }
    }
    if (saved.length || removedPaths.length) {
      const removedSet = new Set(removedPaths);
      project.indexedDbPaths = Array.from(new Set((project.indexedDbPaths || []).filter(p => !removedSet.has(p)).concat(saved)));
      project.lmdbEnvironmentPaths = Array.from(new Set((project.lmdbEnvironmentPaths || []).filter(p => !removedSet.has(p)).concat(saved)));
      const P = global.FleditorProject;
      if (P && typeof P.ensureParentDirs === 'function') {
        for (const path of saved) P.ensureParentDirs(project, path);
      }
      if (!global.FleditorProjectStorage || typeof global.FleditorProjectStorage.persistProject !== 'function') {
        throw new Error('FLEditor project storage cannot persist the LMDB project index.');
      }
      await global.FleditorProjectStorage.persistProject(project, storage);
      if (committed.commitId) {
        try {
          await storage.acknowledgeLmdbEnvironmentCommits(project.projectId, [committed.commitId]);
        } catch (_ackError) {
          recoveryPending = true;
        }
      }
    }
    return { saved: saved.length, removed: removedPaths.length, paths: saved, removedPaths, recoveryPending };
  }

  async function recoverProject(project, storage) {
    requireProject(project);
    if (!storage || typeof storage.listPendingLmdbEnvironmentCommits !== 'function' ||
        typeof storage.acknowledgeLmdbEnvironmentCommits !== 'function') {
      throw new Error('IndexedDB adapter does not support LMDB project recovery journals.');
    }
    await storage.open();
    const pending = await storage.listPendingLmdbEnvironmentCommits(project.projectId);
    if (!pending.length) return { recovered: 0, commits: 0, saved: 0, removed: 0 };

    const affected = new Set();
    for (const commit of pending) {
      for (const path of commit.savedPaths || []) affected.add(normalizePath(path));
      for (const path of commit.removedPaths || []) affected.add(normalizePath(path));
    }
    const currentRecords = await storage.listLmdbEnvironmentFiles(project.projectId);
    const indexedPaths = new Set((project.indexedDbPaths || []).map(normalizePath).filter(Boolean));
    const lmdbPaths = new Set();
    let saved = 0;
    let removed = 0;
    const P = global.FleditorProject;

    for (const path of affected) {
      const meta = await storage.getMetadata(project.projectId, path);
      if (meta && meta.storage === 'indexeddb' && meta.kind === 'lmdb') {
        if (!P || typeof P.bytesToProjectValueBinary !== 'function') {
          throw new Error('FLEditor project model cannot create an LMDB project-file stub.');
        }
        if (!Object.prototype.hasOwnProperty.call(project.files, path)) {
          project.files[path] = P.bytesToProjectValueBinary(new Uint8Array(0));
          saved++;
        }
        indexedPaths.add(path);
        lmdbPaths.add(path);
        if (P && typeof P.ensureParentDirs === 'function') P.ensureParentDirs(project, path);
      } else if (!meta) {
        if (Object.prototype.hasOwnProperty.call(project.files, path)) {
          delete project.files[path];
          removed++;
        }
        indexedPaths.delete(path);
      } else if (meta.storage === 'indexeddb') {
        indexedPaths.add(path);
      } else {
        indexedPaths.delete(path);
      }
    }

    for (const record of currentRecords) {
      const path = normalizePath(record.path);
      indexedPaths.add(path);
      lmdbPaths.add(path);
      if (!Object.prototype.hasOwnProperty.call(project.files, path)) {
        if (!P || typeof P.bytesToProjectValueBinary !== 'function') {
          throw new Error('FLEditor project model cannot create an LMDB project-file stub.');
        }
        project.files[path] = P.bytesToProjectValueBinary(new Uint8Array(0));
        saved++;
      }
      if (P && typeof P.ensureParentDirs === 'function') P.ensureParentDirs(project, path);
    }
    project.indexedDbPaths = Array.from(indexedPaths);
    project.lmdbEnvironmentPaths = Array.from(lmdbPaths);

    if (!global.FleditorProjectStorage || typeof global.FleditorProjectStorage.persistProject !== 'function') {
      throw new Error('FLEditor project storage cannot persist a recovered LMDB project index.');
    }
    await global.FleditorProjectStorage.persistProject(project, storage);
    const acknowledged = await storage.acknowledgeLmdbEnvironmentCommits(project.projectId,
      pending.map(commit => commit.commitId));
    return { recovered: pending.length, commits: pending.length, saved, removed, acknowledged };
  }

  function clearPathPrefix(Module) {
    if (!Module || typeof Module.ccall !== 'function') return;
    try { Module.ccall('flat_dblm_set_path_prefix', 'number', ['string'], ['']); } catch (_e) {}
    try { Module.ccall('flat_dblm_clear_project_paths', 'number', [], []); } catch (_e) {}
  }

  function emptyBundleBytes() {
    const out = new Uint8Array(8);
    out.set(BUNDLE_MAGIC, 0);
    writeUint32Le(out, 4, 0);
    return out;
  }

  global.FleditorDblmStorage = {
    WORKSPACE,
    isLmdbBundleBytes,
    packEnvironment,
    unpackEnvironment,
    emptyBundleBytes,
    prepare,
    persist,
    recoverProject,
    clearPathPrefix,
    listWorkspaceEnvPaths
  };
})(typeof globalThis !== 'undefined' ? globalThis : window);