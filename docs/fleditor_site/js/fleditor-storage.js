/* FLEditor per-file storage registry and IndexedDB payload adapter.
 *
 * Stage 824 foundation, integrated with the FLEditor Project Explorer and
 * storage-aware project model in Stage 827; Stage831 adds payload path identity
 * and explicit orphan inspection, restore, export and deletion operations.
 */
(function (global) {
  'use strict';

  const DB_NAME = 'flatl-fleditor-storage';
  const DB_VERSION = 4;
  const META_STORE = 'fileMetadata';
  const PAYLOAD_STORE = 'filePayloads';
  const SQLITE_COMMIT_STORE = 'sqliteProjectCommits';
  const LMDB_COMMIT_STORE = 'lmdbProjectCommits';
  const NAMED_MEMORY_STORE = 'namedMemoryDatabases';

  function normalizePath(raw) {
    if (typeof raw !== 'string' || !raw.trim()) return '';
    const parts = raw.replace(/\\/g, '/').trim().split('/');
    const clean = [];
    for (const part of parts) {
      if (!part || part === '.') continue;
      if (part === '..') throw new Error('Storage path cannot contain "..".');
      if (part.indexOf('\0') >= 0) throw new Error('Storage path contains a null byte.');
      clean.push(part);
    }
    return clean.join('/');
  }

  function requireProjectId(projectId) {
    if (typeof projectId !== 'string' || !projectId.trim()) {
      throw new Error('A non-empty projectId is required.');
    }
    return projectId.trim();
  }

  function metadataKey(projectId, path) {
    return projectId + '\u0000' + path;
  }

  function payloadKey(projectId, storageId) {
    return projectId + '\u0000' + storageId;
  }

  function makeStorageId(cryptoObject) {
    if (cryptoObject && typeof cryptoObject.randomUUID === 'function') {
      return cryptoObject.randomUUID();
    }
    const bytes = new Uint8Array(16);
    if (cryptoObject && typeof cryptoObject.getRandomValues === 'function') {
      cryptoObject.getRandomValues(bytes);
    } else {
      for (let i = 0; i < bytes.length; i++) bytes[i] = Math.floor(Math.random() * 256);
    }
    return Array.from(bytes, b => b.toString(16).padStart(2, '0')).join('');
  }

  function normalizeMetadata(projectId, path, value) {
    const pid = requireProjectId(projectId);
    const normalizedPath = normalizePath(path);
    if (!normalizedPath) throw new Error('A non-empty file path is required.');
    if (!value || (value.storage !== 'project' && value.storage !== 'indexeddb')) {
      throw new Error('Storage metadata must specify storage="project" or storage="indexeddb".');
    }
    if (value.storage === 'indexeddb' &&
        (typeof value.storageId !== 'string' || !value.storageId.trim())) {
      throw new Error('IndexedDB metadata requires a non-empty storageId.');
    }
    const result = {
      projectId: pid,
      path: normalizedPath,
      storage: value.storage
    };
    if (value.storage === 'indexeddb') {
      result.storageId = value.storageId;
      // The payload kind is explicit metadata. Never infer SQLite from a path suffix.
      if (value.kind !== undefined && value.kind !== 'sqlite' && value.kind !== 'lmdb') {
        throw new Error('Unsupported IndexedDB payload kind: ' + value.kind);
      }
      if (value.kind === 'sqlite' || value.kind === 'lmdb') result.kind = value.kind;
    } else if (value.kind !== undefined) {
      throw new Error('Project-backed files cannot declare an IndexedDB payload kind.');
    }
    return result;
  }

  function requestResult(request) {
    return new Promise((resolve, reject) => {
      request.onsuccess = () => resolve(request.result);
      request.onerror = () => reject(request.error || new Error('IndexedDB request failed.'));
    });
  }

  function transactionDone(tx) {
    return new Promise((resolve, reject) => {
      tx.oncomplete = () => resolve();
      tx.onabort = () => reject(tx.error || new Error('IndexedDB transaction aborted.'));
      tx.onerror = () => reject(tx.error || new Error('IndexedDB transaction failed.'));
    });
  }

  function isSqliteDatabaseBytes(bytes) {
    if (!bytes || bytes.length < 16) return false;
    const signature = 'SQLite format 3\0';
    for (let i = 0; i < signature.length; i++) {
      if (bytes[i] !== signature.charCodeAt(i)) return false;
    }
    return true;
  }

  function isLmdbBundleBytes(bytes) {
    if (!bytes || bytes.length < 8) return false;
    return bytes[0] === 0x46 && bytes[1] === 0x4c && bytes[2] === 0x4d && bytes[3] === 0x31;
  }

  class IndexedDbFileStorage {
    constructor(options) {
      const opts = options || {};
      this.indexedDB = opts.indexedDB || global.indexedDB;
      this.crypto = opts.crypto || global.crypto;
      this.databaseName = opts.databaseName || DB_NAME;
      this.version = opts.version || DB_VERSION;
      if (!this.indexedDB || typeof this.indexedDB.open !== 'function') {
        throw new Error('IndexedDB is not available in this environment.');
      }
      this.db = null;
      this._opening = null;
    }

    async open() {
      if (this.db) return this;
      if (this._opening) return this._opening;
      this._opening = new Promise((resolve, reject) => {
        const request = this.indexedDB.open(this.databaseName, this.version);
        request.onupgradeneeded = () => {
          const db = request.result;
          if (!db.objectStoreNames.contains(META_STORE)) {
            const store = db.createObjectStore(META_STORE, { keyPath: 'id' });
            store.createIndex('byProject', 'projectId', { unique: false });
          }
          if (!db.objectStoreNames.contains(PAYLOAD_STORE)) {
            const store = db.createObjectStore(PAYLOAD_STORE, { keyPath: 'id' });
            store.createIndex('byProject', 'projectId', { unique: false });
            store.createIndex('byStorageId', ['projectId', 'storageId'], { unique: true });
          }
          if (!db.objectStoreNames.contains(SQLITE_COMMIT_STORE)) {
            const store = db.createObjectStore(SQLITE_COMMIT_STORE, { keyPath: 'id' });
            store.createIndex('byProject', 'projectId', { unique: false });
          }
          if (!db.objectStoreNames.contains(LMDB_COMMIT_STORE)) {
            const store = db.createObjectStore(LMDB_COMMIT_STORE, { keyPath: 'id' });
            store.createIndex('byProject', 'projectId', { unique: false });
          }
          if (!db.objectStoreNames.contains(NAMED_MEMORY_STORE)) {
            const store = db.createObjectStore(NAMED_MEMORY_STORE, { keyPath: 'name' });
            store.createIndex('byUpdatedAt', 'updatedAt', { unique: false });
          }
        };
        request.onsuccess = () => {
          this.db = request.result;
          this.db.onversionchange = () => {
            this.db.close();
            this.db = null;
          };
          resolve(this);
        };
        request.onerror = () => reject(request.error || new Error('Unable to open storage database.'));
        request.onblocked = () => reject(new Error('Opening storage database is blocked by another tab.'));
      }).finally(() => { this._opening = null; });
      return this._opening;
    }

    close() {
      if (this.db) this.db.close();
      this.db = null;
    }

    _requireOpen() {
      if (!this.db) throw new Error('Storage adapter is not open; call open() first.');
      return this.db;
    }

    async getMetadata(projectId, path) {
      const pid = requireProjectId(projectId);
      const p = normalizePath(path);
      if (!p) return null;
      const db = this._requireOpen();
      const tx = db.transaction(META_STORE, 'readonly');
      const result = await requestResult(tx.objectStore(META_STORE).get(metadataKey(pid, p)));
      await transactionDone(tx);
      if (!result) return null;
      return { projectId: result.projectId, path: result.path, storage: result.storage,
        ...(result.storage === 'indexeddb' ? { storageId: result.storageId } : {}),
        ...(result.kind === 'sqlite' || result.kind === 'lmdb' ? { kind: result.kind } : {}) };
    }

    async setMetadata(projectId, path, value) {
      const meta = normalizeMetadata(projectId, path, value);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const metaStore = tx.objectStore(META_STORE);
      const done = transactionDone(tx);
      const key = metadataKey(meta.projectId, meta.path);
      const previous = await requestResult(metaStore.get(key));
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      if (previous && previous.storage === 'indexeddb' &&
          (meta.storage !== 'indexeddb' || previous.storageId !== meta.storageId)) {
        payloadStore.delete(payloadKey(meta.projectId, previous.storageId));
      }
      if (meta.storage === 'indexeddb') {
        const payloadId = payloadKey(meta.projectId, meta.storageId);
        const payload = await requestResult(payloadStore.get(payloadId));
        if (payload && payload.id === payloadId && payload.storageId === meta.storageId) {
          if (meta.kind === 'sqlite' && payload.bytes && payload.bytes.byteLength &&
              !isSqliteDatabaseBytes(new Uint8Array(payload.bytes))) {
            tx.abort();
            try { await done; } catch (_e) { /* expected abort */ }
            throw new Error('SQLite database payload has an invalid file header.');
          }
          payload.path = meta.path;
          if (meta.kind === 'sqlite') payload.kind = 'sqlite';
          else delete payload.kind;
          payloadStore.put(payload);
        }
      }
      metaStore.put({ ...meta, id: key });
      await done;
      return meta;
    }

    async registerProjectFile(projectId, path) {
      return this.setMetadata(projectId, path, { storage: 'project' });
    }

    async syncPayloadPaths(projectId) {
      const pid = requireProjectId(projectId);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const done = transactionDone(tx);
      const [metadataRecords, payloadRecords] = await Promise.all([
        requestResult(tx.objectStore(META_STORE).index('byProject').getAll(pid)),
        requestResult(tx.objectStore(PAYLOAD_STORE).index('byProject').getAll(pid))
      ]);
      const byStorageId = new Map();
      const ambiguous = new Set();
      for (const meta of metadataRecords) {
        if (!meta || meta.storage !== 'indexeddb' || typeof meta.storageId !== 'string' || !meta.storageId ||
            typeof meta.path !== 'string' || !meta.path) continue;
        let canonicalPath = false;
        try { canonicalPath = normalizePath(meta.path) === meta.path; } catch (_error) { /* invalid metadata path */ }
        if (!canonicalPath) continue;
        if (byStorageId.has(meta.storageId)) ambiguous.add(meta.storageId);
        else byStorageId.set(meta.storageId, meta.path);
      }
      let updated = 0;
      const store = tx.objectStore(PAYLOAD_STORE);
      for (const payload of payloadRecords) {
        if (!payload || typeof payload.storageId !== 'string' || ambiguous.has(payload.storageId) ||
            !byStorageId.has(payload.storageId) || payload.id !== payloadKey(pid, payload.storageId)) continue;
        const authoritativePath = byStorageId.get(payload.storageId);
        if (payload.path !== authoritativePath) {
          payload.path = authoritativePath;
          store.put(payload);
          updated++;
        }
      }
      await done;
      return { updated };
    }

    async listMetadata(projectId) {
      const pid = requireProjectId(projectId);
      const db = this._requireOpen();
      const tx = db.transaction(META_STORE, 'readonly');
      const request = tx.objectStore(META_STORE).index('byProject').getAll(pid);
      const records = await requestResult(request);
      await transactionDone(tx);
      return records.map(record => ({
        projectId: record.projectId,
        path: record.path,
        storage: record.storage,
        ...(record.storage === 'indexeddb' ? { storageId: record.storageId } : {}),
        ...(record.kind === 'sqlite' ? { kind: 'sqlite' } : {})
      })).sort((a, b) => a.path.localeCompare(b.path));
    }

    async auditProject(projectId, projectFilePaths, indexedDbPaths) {
      const pid = requireProjectId(projectId);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readonly');
      const done = transactionDone(tx);
      const metadataRequest = tx.objectStore(META_STORE).index('byProject').getAll(pid);
      const payloadRequest = tx.objectStore(PAYLOAD_STORE).index('byProject').getAll(pid);
      const [metadataRecords, payloadRecords] = await Promise.all([
        requestResult(metadataRequest), requestResult(payloadRequest)
      ]);
      await done;

      const projectFiles = new Set((projectFilePaths || []).map(normalizePath).filter(Boolean));
      const listedIndexedDb = new Set((indexedDbPaths || []).map(normalizePath).filter(Boolean));
      const metadataByPath = new Map();
      const payloadByStorageId = new Map();
      const report = {
        projectId: pid,
        checked: { metadata: metadataRecords.length, payloads: payloadRecords.length,
          projectFiles: projectFiles.size, indexedDbPaths: listedIndexedDb.size },
        missingIndexedDbPayloads: [],
        orphanIndexedDbPayloads: [],
        projectFilesMissingMetadata: [],
        projectMetadataMissingFiles: [],
        indexedDbCacheMissing: [],
        indexedDbPathMismatches: [],
        invalidMetadata: [],
        invalidPayloads: [],
        ok: true
      };

      for (const payload of payloadRecords) {
        if (!payload || typeof payload.storageId !== 'string' || !payload.storageId) {
          report.invalidPayloads.push({ payloadId: payload && payload.id || null, reason: 'invalid-storage-id' });
          continue;
        }
        if (payload.id !== payloadKey(pid, payload.storageId)) {
          report.invalidPayloads.push({ storageId: payload.storageId, reason: 'payload-key-mismatch' });
        }
        if (!(payload.bytes instanceof Uint8Array) && !(payload.bytes instanceof ArrayBuffer)) {
          report.invalidPayloads.push({ storageId: payload.storageId, reason: 'invalid-payload-bytes' });
        }
        if (!payloadByStorageId.has(payload.storageId)) payloadByStorageId.set(payload.storageId, []);
        payloadByStorageId.get(payload.storageId).push(payload);
      }

      for (const record of metadataRecords) {
        const path = normalizePath(record && record.path);
        if (!record || record.projectId !== pid || !path || path !== record.path ||
            (record.storage !== 'project' && record.storage !== 'indexeddb') ||
            (record.storage === 'indexeddb' && (typeof record.storageId !== 'string' || !record.storageId))) {
          report.invalidMetadata.push({ path: record && record.path || null, reason: 'invalid-metadata-record' });
          continue;
        }
        if (metadataByPath.has(path)) {
          report.invalidMetadata.push({ path, reason: 'duplicate-metadata-path' });
          continue;
        }
        metadataByPath.set(path, record);
        if (record.storage === 'project') {
          if (!projectFiles.has(path)) report.projectMetadataMissingFiles.push(path);
          if (listedIndexedDb.has(path)) report.indexedDbPathMismatches.push({ path, expected: 'project', listed: 'indexeddb' });
        } else {
          if (!projectFiles.has(path)) report.indexedDbCacheMissing.push(path);
          if (!listedIndexedDb.has(path)) report.indexedDbPathMismatches.push({ path, expected: 'indexeddb', listed: 'project-or-unlisted' });
          const matching = (payloadByStorageId.get(record.storageId) || []).filter(payload =>
            payload.id === payloadKey(pid, record.storageId));
          if (!matching.length) report.missingIndexedDbPayloads.push({ path, storageId: record.storageId });
          else if (matching.length > 1) report.invalidMetadata.push({ path, reason: 'duplicate-payload-storage-id' });
        }
      }

      for (const path of projectFiles) {
        if (!metadataByPath.has(path)) report.projectFilesMissingMetadata.push(path);
      }
      for (const [storageId, payloads] of payloadByStorageId) {
        const referenced = metadataRecords.some(record => record && record.projectId === pid &&
          record.storage === 'indexeddb' && record.storageId === storageId);
        if (!referenced) {
          for (const payload of payloads) report.orphanIndexedDbPayloads.push({ storageId, payloadId: payload.id || null });
        }
      }
      for (const path of listedIndexedDb) {
        const record = metadataByPath.get(path);
        if (!record || record.storage !== 'indexeddb') {
          if (!report.indexedDbPathMismatches.some(item => item.path === path)) {
            report.indexedDbPathMismatches.push({ path, expected: 'indexeddb', listed: 'stale' });
          }
        }
      }

      report.ok = Object.keys(report).filter(key => Array.isArray(report[key])).every(key => report[key].length === 0);
      report.issueCount = Object.keys(report).filter(key => Array.isArray(report[key]))
        .reduce((total, key) => total + report[key].length, 0);
      return report;
    }

    async applyRecovery(projectId, actions) {
      const pid = requireProjectId(projectId);
      const selected = Array.isArray(actions) ? actions : [];
      const registerPaths = [];
      for (const action of selected) {
        if (!action || action.type !== 'register-project-metadata' || !Array.isArray(action.paths)) {
          throw new Error('Unsupported storage recovery action.');
        }
        for (const rawPath of action.paths) {
          const path = normalizePath(rawPath);
          if (!path) throw new Error('Recovery action contains an invalid path.');
          registerPaths.push(path);
        }
      }
      const uniquePaths = Array.from(new Set(registerPaths));
      if (!uniquePaths.length) return { registered: [], count: 0 };
      const db = this._requireOpen();
      const tx = db.transaction(META_STORE, 'readwrite');
      const store = tx.objectStore(META_STORE);
      const done = transactionDone(tx);
      const registered = [];
      try {
        for (const path of uniquePaths) {
          const key = metadataKey(pid, path);
          const existing = await requestResult(store.get(key));
          if (existing) throw new Error('Recovery plan is stale; metadata now exists for: ' + path);
          const meta = { id: key, projectId: pid, path, storage: 'project' };
          store.put(meta);
          registered.push(path);
        }
        await done;
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may already be finished */ }
        try { await done; } catch (_e) { /* preserve the original error */ }
        throw error;
      }
      return { registered, count: registered.length };
    }

    async rollbackRecovery(projectId, recoveryResult) {
      const pid = requireProjectId(projectId);
      const paths = recoveryResult && Array.isArray(recoveryResult.registered)
        ? recoveryResult.registered.map(normalizePath).filter(Boolean) : [];
      if (!paths.length) return { removed: 0 };
      const db = this._requireOpen();
      const tx = db.transaction(META_STORE, 'readwrite');
      const store = tx.objectStore(META_STORE);
      const done = transactionDone(tx);
      let removed = 0;
      try {
        for (const path of paths) {
          const key = metadataKey(pid, path);
          const existing = await requestResult(store.get(key));
          // Roll back only the exact project metadata created by this recovery.
          if (existing && existing.projectId === pid && existing.path === path && existing.storage === 'project') {
            store.delete(key);
            removed++;
          }
        }
        await done;
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may already be finished */ }
        try { await done; } catch (_e) { /* preserve the original error */ }
        throw error;
      }
      return { removed };
    }

    async createIndexedDbFile(projectId, path, bytes, options) {
      const pid = requireProjectId(projectId);
      const p = normalizePath(path);
      if (!p) throw new Error('A non-empty file path is required.');
      const storageId = makeStorageId(this.crypto);
      const opts = options || {};
      const meta = normalizeMetadata(pid, p, {
        storage: 'indexeddb', storageId,
        ...(opts.kind !== undefined ? { kind: opts.kind } : {})
      });
      const payload = bytes instanceof Uint8Array ? new Uint8Array(bytes) : new Uint8Array(bytes || 0);
      if (meta.kind === 'sqlite' && payload.length && !isSqliteDatabaseBytes(payload)) {
        throw new Error('SQLite database payload has an invalid file header.');
      }
      if (meta.kind === 'lmdb' && payload.length && !isLmdbBundleBytes(payload)) {
        throw new Error('LMDB environment bundle has an invalid header.');
      }
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const metaStore = tx.objectStore(META_STORE);
      const done = transactionDone(tx);
      const key = metadataKey(pid, p);
      const existing = await requestResult(metaStore.get(key));
      if (existing) {
        tx.abort();
        try { await done; } catch (_e) { /* expected abort */ }
        throw new Error('Storage metadata already exists: ' + p);
      }
      metaStore.put({ ...meta, id: key });
      tx.objectStore(PAYLOAD_STORE).put({
        id: payloadKey(pid, storageId), projectId: pid, storageId,
        path: p, ...((meta.kind === 'sqlite' || meta.kind === 'lmdb') ? { kind: meta.kind } : {}), bytes: payload
      });
      await done;
      return meta;
    }

    async createSqliteDatabaseFile(projectId, path, bytes) {
      const payload = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes || 0);
      if (payload.length && !isSqliteDatabaseBytes(payload)) {
        throw new Error('SQLite database payload has an invalid file header.');
      }
      return this.createIndexedDbFile(projectId, path, payload, { kind: 'sqlite' });
    }

    async createLmdbEnvironmentFile(projectId, path, bytes) {
      const payload = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes || 0);
      if (payload.length && !isLmdbBundleBytes(payload)) {
        throw new Error('LMDB environment bundle has an invalid header.');
      }
      return this.createIndexedDbFile(projectId, path, payload, { kind: 'lmdb' });
    }

    async listSqliteDatabaseFiles(projectId) {
      const records = await this.listMetadata(projectId);
      return records.filter(record => record.storage === 'indexeddb' && record.kind === 'sqlite');
    }

    async readSqliteDatabaseFile(projectId, path) {
      const meta = await this.getMetadata(projectId, path);
      if (!meta || meta.storage !== 'indexeddb' || meta.kind !== 'sqlite') {
        throw new Error('SQLite database metadata not found for file: ' + path);
      }
      return this.readFile(projectId, path);
    }

    async writeSqliteDatabaseFile(projectId, path, bytes) {
      const meta = await this.getMetadata(projectId, path);
      if (!meta || meta.storage !== 'indexeddb' || meta.kind !== 'sqlite') {
        throw new Error('SQLite database metadata not found for file: ' + path);
      }
      const payload = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes || 0);
      if (payload.length && !isSqliteDatabaseBytes(payload)) {
        throw new Error('SQLite database payload has an invalid file header.');
      }
      return this.writeFile(projectId, path, payload);
    }

    async listLmdbEnvironmentFiles(projectId) {
      const records = await this.listMetadata(projectId);
      return records.filter(record => record.storage === 'indexeddb' && record.kind === 'lmdb');
    }

    async readLmdbEnvironmentFile(projectId, path) {
      const meta = await this.getMetadata(projectId, path);
      if (!meta || meta.storage !== 'indexeddb' || meta.kind !== 'lmdb') {
        throw new Error('LMDB environment metadata not found for path: ' + path);
      }
      return this.readFile(projectId, path);
    }

    async writeLmdbEnvironmentFile(projectId, path, bytes) {
      const meta = await this.getMetadata(projectId, path);
      if (!meta || meta.storage !== 'indexeddb' || meta.kind !== 'lmdb') {
        throw new Error('LMDB environment metadata not found for path: ' + path);
      }
      const payload = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes || 0);
      if (payload.length && !isLmdbBundleBytes(payload)) {
        throw new Error('LMDB environment bundle has an invalid header.');
      }
      return this.writeFile(projectId, path, payload);
    }

    async commitSqliteDatabaseFiles(projectId, writes, deletes) {
      const pid = requireProjectId(projectId);
      const writeRecords = (Array.isArray(writes) ? writes : []).map(item => {
        const path = normalizePath(item && item.path);
        if (!path) throw new Error('A non-empty SQLite project path is required.');
        const bytes = item.bytes instanceof Uint8Array ? new Uint8Array(item.bytes) : new Uint8Array(item.bytes || 0);
        if (bytes.length && !isSqliteDatabaseBytes(bytes)) {
          throw new Error('SQLite database payload has an invalid file header: ' + path);
        }
        return { path, bytes };
      });
      const deletePaths = Array.from(new Set((Array.isArray(deletes) ? deletes : []).map(normalizePath).filter(Boolean)));
      const writePaths = new Set();
      for (const item of writeRecords) {
        if (writePaths.has(item.path)) throw new Error('Duplicate SQLite write path: ' + item.path);
        writePaths.add(item.path);
      }
      for (const path of deletePaths) {
        if (writePaths.has(path)) throw new Error('SQLite path cannot be written and deleted in the same commit: ' + path);
      }
      if (!writeRecords.length && !deletePaths.length) return { saved: [], removed: [], commitId: null };

      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE, SQLITE_COMMIT_STORE], 'readwrite');
      const metaStore = tx.objectStore(META_STORE);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const commitStore = tx.objectStore(SQLITE_COMMIT_STORE);
      const done = transactionDone(tx);
      try {
        const paths = [...writeRecords.map(item => item.path), ...deletePaths];
        const existingRecords = await Promise.all(paths.map(path =>
          requestResult(metaStore.get(metadataKey(pid, path)))));
        const existingByPath = new Map(paths.map((path, index) => [path, existingRecords[index] || null]));
        const payloadChecks = [];
        for (const item of writeRecords) {
          const existing = existingByPath.get(item.path);
          if (existing && (existing.projectId !== pid || existing.storage !== 'indexeddb' || existing.kind !== 'sqlite' ||
              typeof existing.storageId !== 'string' || !existing.storageId)) {
            throw new Error('SQLite path collides with non-SQLite project metadata: ' + item.path);
          }
          if (existing) payloadChecks.push({ path: item.path, meta: existing,
            promise: requestResult(payloadStore.get(payloadKey(pid, existing.storageId))) });
        }
        for (const path of deletePaths) {
          const existing = existingByPath.get(path);
          if (existing && (existing.projectId !== pid || existing.storage !== 'indexeddb' || existing.kind !== 'sqlite')) {
            throw new Error('Refusing to delete non-SQLite project metadata: ' + path);
          }
        }
        const payloads = await Promise.all(payloadChecks.map(item => item.promise));
        for (let i = 0; i < payloadChecks.length; i++) {
          const check = payloadChecks[i];
          const payload = payloads[i];
          if (!payload || payload.id !== payloadKey(pid, check.meta.storageId) || payload.storageId !== check.meta.storageId) {
            throw new Error('SQLite payload is missing or invalid for file: ' + check.path);
          }
        }

        const saved = [];
        for (const item of writeRecords) {
          let meta = existingByPath.get(item.path);
          if (!meta) {
            const storageId = makeStorageId(this.crypto);
            meta = { projectId: pid, path: item.path, storage: 'indexeddb', storageId, kind: 'sqlite' };
          }
          const key = metadataKey(pid, item.path);
          metaStore.put({ ...meta, id: key });
          payloadStore.put({ id: payloadKey(pid, meta.storageId), projectId: pid,
            storageId: meta.storageId, path: item.path, kind: 'sqlite', bytes: item.bytes });
          saved.push(item.path);
        }
        const removed = [];
        for (const path of deletePaths) {
          const meta = existingByPath.get(path);
          if (!meta) continue;
          metaStore.delete(metadataKey(pid, path));
          payloadStore.delete(payloadKey(pid, meta.storageId));
          removed.push(path);
        }
        const commitId = makeStorageId(this.crypto);
        commitStore.put({
          id: pid + '\u0000' + commitId,
          projectId: pid,
          commitId,
          createdAt: Date.now(),
          savedPaths: saved.slice(),
          removedPaths: removed.slice()
        });
        await done;
        return { saved, removed, commitId };
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may already have completed */ }
        try { await done; } catch (_e) { /* preserve original failure */ }
        throw error;
      }
    }

    async listPendingSqliteDatabaseCommits(projectId) {
      const pid = requireProjectId(projectId);
      const db = this._requireOpen();
      const tx = db.transaction(SQLITE_COMMIT_STORE, 'readonly');
      const records = await requestResult(tx.objectStore(SQLITE_COMMIT_STORE).index('byProject').getAll(pid));
      await transactionDone(tx);
      return records.filter(record => record && record.projectId === pid && typeof record.commitId === 'string')
        .map(record => ({
          commitId: record.commitId,
          createdAt: record.createdAt,
          savedPaths: Array.isArray(record.savedPaths) ? record.savedPaths.slice() : [],
          removedPaths: Array.isArray(record.removedPaths) ? record.removedPaths.slice() : []
        })).sort((a, b) => (a.createdAt || 0) - (b.createdAt || 0));
    }

    async acknowledgeSqliteDatabaseCommits(projectId, commitIds) {
      const pid = requireProjectId(projectId);
      const ids = Array.from(new Set((Array.isArray(commitIds) ? commitIds : []).filter(id => typeof id === 'string' && id)));
      if (!ids.length) return 0;
      const db = this._requireOpen();
      const tx = db.transaction(SQLITE_COMMIT_STORE, 'readwrite');
      const store = tx.objectStore(SQLITE_COMMIT_STORE);
      const done = transactionDone(tx);
      let removed = 0;
      try {
        const records = await Promise.all(ids.map(id => requestResult(store.get(pid + '\u0000' + id))));
        for (let i = 0; i < records.length; i++) {
          const record = records[i];
          if (record && record.projectId === pid && record.commitId === ids[i]) {
            store.delete(record.id);
            removed++;
          }
        }
        await done;
        return removed;
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may have completed */ }
        try { await done; } catch (_e) { /* preserve original error */ }
        throw error;
      }
    }

    async commitLmdbEnvironmentFiles(projectId, writes, deletes) {
      const pid = requireProjectId(projectId);
      const writeRecords = (Array.isArray(writes) ? writes : []).map(item => {
        const path = normalizePath(item && item.path);
        if (!path) throw new Error('A non-empty LMDB project path is required.');
        const bytes = item.bytes instanceof Uint8Array ? new Uint8Array(item.bytes) : new Uint8Array(item.bytes || 0);
        if (bytes.length && !isLmdbBundleBytes(bytes)) {
          throw new Error('LMDB environment bundle has an invalid header: ' + path);
        }
        return { path, bytes };
      });
      const deletePaths = Array.from(new Set((Array.isArray(deletes) ? deletes : []).map(normalizePath).filter(Boolean)));
      const writePaths = new Set();
      for (const item of writeRecords) {
        if (writePaths.has(item.path)) throw new Error('Duplicate LMDB write path: ' + item.path);
        writePaths.add(item.path);
      }
      for (const path of deletePaths) {
        if (writePaths.has(path)) throw new Error('LMDB path cannot be written and deleted in the same commit: ' + path);
      }
      if (!writeRecords.length && !deletePaths.length) return { saved: [], removed: [], commitId: null };

      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE, LMDB_COMMIT_STORE], 'readwrite');
      const metaStore = tx.objectStore(META_STORE);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const commitStore = tx.objectStore(LMDB_COMMIT_STORE);
      const done = transactionDone(tx);
      try {
        const paths = [...writeRecords.map(item => item.path), ...deletePaths];
        const existingRecords = await Promise.all(paths.map(path =>
          requestResult(metaStore.get(metadataKey(pid, path)))));
        const existingByPath = new Map(paths.map((path, index) => [path, existingRecords[index] || null]));
        const payloadChecks = [];
        for (const item of writeRecords) {
          const existing = existingByPath.get(item.path);
          if (existing && (existing.projectId !== pid || existing.storage !== 'indexeddb' || existing.kind !== 'lmdb' ||
              typeof existing.storageId !== 'string' || !existing.storageId)) {
            throw new Error('LMDB path collides with non-LMDB project metadata: ' + item.path);
          }
          if (existing) payloadChecks.push({ path: item.path, meta: existing,
            promise: requestResult(payloadStore.get(payloadKey(pid, existing.storageId))) });
        }
        for (const path of deletePaths) {
          const existing = existingByPath.get(path);
          if (existing && (existing.projectId !== pid || existing.storage !== 'indexeddb' || existing.kind !== 'lmdb')) {
            throw new Error('Refusing to delete non-LMDB project metadata: ' + path);
          }
        }
        const payloads = await Promise.all(payloadChecks.map(item => item.promise));
        for (let i = 0; i < payloadChecks.length; i++) {
          const check = payloadChecks[i];
          const payload = payloads[i];
          if (!payload || payload.id !== payloadKey(pid, check.meta.storageId) || payload.storageId !== check.meta.storageId) {
            throw new Error('LMDB payload is missing or invalid for path: ' + check.path);
          }
        }

        const saved = [];
        for (const item of writeRecords) {
          let meta = existingByPath.get(item.path);
          if (!meta) {
            const storageId = makeStorageId(this.crypto);
            meta = { projectId: pid, path: item.path, storage: 'indexeddb', storageId, kind: 'lmdb' };
          }
          const key = metadataKey(pid, item.path);
          metaStore.put({ ...meta, id: key });
          payloadStore.put({ id: payloadKey(pid, meta.storageId), projectId: pid,
            storageId: meta.storageId, path: item.path, kind: 'lmdb', bytes: item.bytes });
          saved.push(item.path);
        }
        const removed = [];
        for (const path of deletePaths) {
          const meta = existingByPath.get(path);
          if (!meta) continue;
          metaStore.delete(metadataKey(pid, path));
          payloadStore.delete(payloadKey(pid, meta.storageId));
          removed.push(path);
        }
        const commitId = makeStorageId(this.crypto);
        commitStore.put({
          id: pid + '\u0000' + commitId,
          projectId: pid,
          commitId,
          createdAt: Date.now(),
          savedPaths: saved.slice(),
          removedPaths: removed.slice()
        });
        await done;
        return { saved, removed, commitId };
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may already have completed */ }
        try { await done; } catch (_e) { /* preserve original failure */ }
        throw error;
      }
    }

    async listPendingLmdbEnvironmentCommits(projectId) {
      const pid = requireProjectId(projectId);
      const db = this._requireOpen();
      const tx = db.transaction(LMDB_COMMIT_STORE, 'readonly');
      const records = await requestResult(tx.objectStore(LMDB_COMMIT_STORE).index('byProject').getAll(pid));
      await transactionDone(tx);
      return records.filter(record => record && record.projectId === pid && typeof record.commitId === 'string')
        .map(record => ({
          commitId: record.commitId,
          createdAt: record.createdAt,
          savedPaths: Array.isArray(record.savedPaths) ? record.savedPaths.slice() : [],
          removedPaths: Array.isArray(record.removedPaths) ? record.removedPaths.slice() : []
        })).sort((a, b) => (a.createdAt || 0) - (b.createdAt || 0));
    }

    async acknowledgeLmdbEnvironmentCommits(projectId, commitIds) {
      const pid = requireProjectId(projectId);
      const ids = Array.from(new Set((Array.isArray(commitIds) ? commitIds : []).filter(id => typeof id === 'string' && id)));
      if (!ids.length) return 0;
      const db = this._requireOpen();
      const tx = db.transaction(LMDB_COMMIT_STORE, 'readwrite');
      const store = tx.objectStore(LMDB_COMMIT_STORE);
      const done = transactionDone(tx);
      let removed = 0;
      try {
        const records = await Promise.all(ids.map(id => requestResult(store.get(pid + '\u0000' + id))));
        for (let i = 0; i < records.length; i++) {
          const record = records[i];
          if (record && record.projectId === pid && record.commitId === ids[i]) {
            store.delete(record.id);
            removed++;
          }
        }
        await done;
        return removed;
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may have completed */ }
        try { await done; } catch (_e) { /* preserve original error */ }
        throw error;
      }
    }

    async readFile(projectId, path) {
      const meta = await this.getMetadata(projectId, path);
      if (!meta) throw new Error('Storage metadata not found for file: ' + path);
      if (meta.storage !== 'indexeddb') {
        throw new Error('File is project-backed; its payload belongs to the project filesystem.');
      }
      const db = this._requireOpen();
      const tx = db.transaction(PAYLOAD_STORE, 'readonly');
      const record = await requestResult(tx.objectStore(PAYLOAD_STORE).get(payloadKey(meta.projectId, meta.storageId)));
      await transactionDone(tx);
      if (!record) throw new Error('IndexedDB payload is missing for file: ' + meta.path);
      return new Uint8Array(record.bytes);
    }

    async writeFile(projectId, path, bytes) {
      const meta = await this.getMetadata(projectId, path);
      if (!meta) throw new Error('Storage metadata not found for file: ' + path);
      if (meta.storage !== 'indexeddb') {
        throw new Error('File is project-backed; its payload belongs to the project filesystem.');
      }
      const payload = bytes instanceof Uint8Array ? new Uint8Array(bytes) : new Uint8Array(bytes || 0);
      if (meta.kind === 'sqlite' && payload.length && !isSqliteDatabaseBytes(payload)) {
        throw new Error('SQLite database payload has an invalid file header.');
      }
      if (meta.kind === 'lmdb' && payload.length && !isLmdbBundleBytes(payload)) {
        throw new Error('LMDB environment bundle has an invalid header.');
      }
      const db = this._requireOpen();
      const tx = db.transaction(PAYLOAD_STORE, 'readwrite');
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const key = payloadKey(meta.projectId, meta.storageId);
      payloadStore.put({
        id: key, projectId: meta.projectId, storageId: meta.storageId,
        path: meta.path, ...((meta.kind === 'sqlite' || meta.kind === 'lmdb') ? { kind: meta.kind } : {}), bytes: payload
      });
      await transactionDone(tx);
      return meta;
    }

    async renameFile(projectId, oldPath, newPath) {
      const pid = requireProjectId(projectId);
      const oldP = normalizePath(oldPath);
      const newP = normalizePath(newPath);
      if (!oldP || !newP) throw new Error('Both source and destination paths are required.');
      if (oldP === newP) return this.getMetadata(pid, oldP);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const store = tx.objectStore(META_STORE);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const done = transactionDone(tx);
      const oldKey = metadataKey(pid, oldP);
      const newKey = metadataKey(pid, newP);
      const existing = await requestResult(store.get(oldKey));
      if (!existing) {
        tx.abort();
        try { await done; } catch (_e) { /* expected abort */ }
        throw new Error('Storage metadata not found for file: ' + oldP);
      }
      const collision = await requestResult(store.get(newKey));
      if (collision) {
        tx.abort();
        try { await done; } catch (_e) { /* expected abort */ }
        throw new Error('Destination storage metadata already exists: ' + newP);
      }
      if (existing.storage === 'indexeddb') {
        const pkey = payloadKey(pid, existing.storageId);
        const payload = await requestResult(payloadStore.get(pkey));
        if (!payload || payload.id !== pkey || payload.storageId !== existing.storageId) {
          tx.abort();
          try { await done; } catch (_e) { /* expected abort */ }
          throw new Error('IndexedDB payload is missing or invalid for file: ' + oldP);
        }
        payload.path = newP;
        payloadStore.put(payload);
      }
      existing.path = newP;
      existing.id = newKey;
      store.delete(oldKey);
      store.put(existing);
      await done;
      return this.getMetadata(pid, newP);
    }

    async copyFile(projectId, sourcePath, destinationPath) {
      const pid = requireProjectId(projectId);
      const source = await this.getMetadata(pid, sourcePath);
      if (!source) throw new Error('Storage metadata not found for file: ' + sourcePath);
      const dest = normalizePath(destinationPath);
      if (!dest) throw new Error('Destination path is required.');
      if (await this.getMetadata(pid, dest)) {
        throw new Error('Destination storage metadata already exists: ' + dest);
      }
      if (source.storage === 'project') {
        // The project filesystem owns these bytes; this layer copies only the
        // destination's backend metadata. The caller must copy the file payload.
        return this.registerProjectFile(pid, dest);
      }
      const bytes = await this.readFile(pid, source.path);
      return this.createIndexedDbFile(pid, dest, bytes,
        source.kind === 'sqlite' ? { kind: 'sqlite' } : undefined);
    }

    async deleteFile(projectId, path) {
      const pid = requireProjectId(projectId);
      const p = normalizePath(path);
      if (!p) return false;
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const store = tx.objectStore(META_STORE);
      const key = metadataKey(pid, p);
      const meta = await requestResult(store.get(key));
      if (!meta) {
        await transactionDone(tx);
        return false;
      }
      store.delete(key);
      if (meta.storage === 'indexeddb') {
        tx.objectStore(PAYLOAD_STORE).delete(payloadKey(pid, meta.storageId));
      }
      await transactionDone(tx);
      return true;
    }

    async deleteFiles(projectId, paths) {
      const pid = requireProjectId(projectId);
      const normalized = Array.from(new Set((paths || []).map(normalizePath).filter(Boolean)));
      if (!normalized.length) return 0;
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const metaStore = tx.objectStore(META_STORE);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const done = transactionDone(tx);
      let removed = 0;
      try {
        const records = await Promise.all(normalized.map(path =>
          requestResult(metaStore.get(metadataKey(pid, path)))));
        for (const meta of records) {
          if (!meta) continue;
          metaStore.delete(metadataKey(pid, meta.path));
          if (meta.storage === 'indexeddb') payloadStore.delete(payloadKey(pid, meta.storageId));
          removed++;
        }
        await done;
        return removed;
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may already have completed */ }
        try { await done; } catch (_e) { /* preserve original failure */ }
        throw error;
      }
    }

    async listOrphanPayloads(projectId) {
      const pid = requireProjectId(projectId);
      await this.syncPayloadPaths(pid);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readonly');
      const done = transactionDone(tx);
      const [metadataRecords, payloadRecords] = await Promise.all([
        requestResult(tx.objectStore(META_STORE).index('byProject').getAll(pid)),
        requestResult(tx.objectStore(PAYLOAD_STORE).index('byProject').getAll(pid))
      ]);
      await done;
      const referenced = new Map();
      for (const meta of metadataRecords) {
        if (meta && meta.storage === 'indexeddb' && typeof meta.storageId === 'string') {
          referenced.set(meta.storageId, (referenced.get(meta.storageId) || 0) + 1);
        }
      }
      const payloadCounts = new Map();
      for (const record of payloadRecords) {
        if (record && typeof record.storageId === 'string') {
          payloadCounts.set(record.storageId, (payloadCounts.get(record.storageId) || 0) + 1);
        }
      }
      return payloadRecords.filter(record => record &&
        (typeof record.storageId !== 'string' || (referenced.get(record.storageId) || 0) === 0)).map(record => {
          const bytesValid = record.bytes instanceof Uint8Array || record.bytes instanceof ArrayBuffer;
          const keyValid = typeof record.storageId === 'string' && !!record.storageId && record.id === payloadKey(pid, record.storageId);
          let path = '';
          if (typeof record.path === 'string') {
            try { const normalized = normalizePath(record.path); if (normalized === record.path) path = normalized; } catch (_error) { /* invalid path */ }
          }
          const duplicateStorageId = typeof record.storageId === 'string' && (payloadCounts.get(record.storageId) || 0) > 1;
          return {
            payloadId: record.id || null,
            storageId: typeof record.storageId === 'string' ? record.storageId : '',
            ...(record.kind === 'sqlite' ? { kind: 'sqlite' } : {}),
            path,
            size: bytesValid ? record.bytes.byteLength : null,
            restorable: bytesValid && keyValid && !duplicateStorageId,
            issues: [!keyValid ? 'payload-key-mismatch' : null, !bytesValid ? 'invalid-payload-bytes' : null,
              !path ? 'missing-or-invalid-path' : null, duplicateStorageId ? 'duplicate-storage-id' : null].filter(Boolean)
          };
        }).sort((a, b) => a.path.localeCompare(b.path) || String(a.storageId || a.payloadId).localeCompare(String(b.storageId || b.payloadId)));
    }

    async inspectOrphanPayload(projectId, payloadId) {
      const pid = requireProjectId(projectId);
      if (typeof payloadId !== 'string' || !payloadId) throw new Error('A payload id is required.');
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readonly');
      const done = transactionDone(tx);
      const [record, metadataRecords] = await Promise.all([
        requestResult(tx.objectStore(PAYLOAD_STORE).get(payloadId)),
        requestResult(tx.objectStore(META_STORE).index('byProject').getAll(pid))
      ]);
      await done;
      if (!record || record.projectId !== pid) throw new Error('Orphan payload not found.');
      if (typeof record.storageId === 'string' && metadataRecords.some(meta => meta && meta.storage === 'indexeddb' && meta.storageId === record.storageId)) {
        throw new Error('Payload is no longer orphaned; refresh Storage Recovery.');
      }
      const validBytes = record.bytes instanceof Uint8Array || record.bytes instanceof ArrayBuffer;
      const bytes = validBytes ? (record.bytes instanceof Uint8Array ? new Uint8Array(record.bytes) : new Uint8Array(record.bytes)) : null;
      const prefix = bytes ? Array.from(bytes.subarray(0, 16)) : [];
      const starts = (...values) => values.every((value, index) => prefix[index] === value);
      let signature = 'Unknown binary format';
      if (starts(0x53, 0x51, 0x4c, 0x69, 0x74, 0x65, 0x20, 0x66, 0x6f, 0x72, 0x6d, 0x61, 0x74, 0x20, 0x33)) signature = 'SQLite database';
      else if (starts(0x50, 0x4b, 0x03, 0x04) || starts(0x50, 0x4b, 0x05, 0x06) || starts(0x50, 0x4b, 0x07, 0x08)) signature = 'ZIP archive';
      else if (starts(0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a)) signature = 'PNG image';
      else if (starts(0x25, 0x50, 0x44, 0x46, 0x2d)) signature = 'PDF document';
      else if (starts(0xff, 0xd8, 0xff)) signature = 'JPEG image';
      else if (starts(0x47, 0x49, 0x46, 0x38)) signature = 'GIF image';
      else if (starts(0x1f, 0x8b)) signature = 'GZIP data';
      let sha256 = null;
      let hashStatus = 'unavailable';
      if (bytes && bytes.byteLength > 64 * 1024 * 1024) {
        hashStatus = 'skipped-size-limit';
      } else if (bytes && this.crypto && this.crypto.subtle && typeof this.crypto.subtle.digest === 'function') {
        try {
          const digest = await this.crypto.subtle.digest('SHA-256', bytes);
          sha256 = Array.from(new Uint8Array(digest), value => value.toString(16).padStart(2, '0')).join('');
          hashStatus = 'computed';
        } catch (_error) { /* hashing is optional; the payload remains exportable */ }
      }
      const textSample = bytes ? new TextDecoder('utf-8', { fatal: false }).decode(bytes.subarray(0, 256)) : '';
      const printable = textSample.length > 0 && !textSample.includes('�') &&
        Array.from(textSample).filter(char => char === '\n' || char === '\r' || char === '\t' || char >= ' ').length / textSample.length >= 0.9;
      return {
        payloadId: record.id, storageId: record.storageId,
        ...(record.kind === 'sqlite' ? { kind: 'sqlite' } : {}),
        path: typeof record.path === 'string' ? record.path : '',
        size: bytes ? bytes.byteLength : null,
        validBytes: !!bytes,
        keyValid: typeof record.storageId === 'string' && !!record.storageId && record.id === payloadKey(pid, record.storageId),
        signature, sha256, hashStatus,
        hexPreview: bytes ? Array.from(bytes.subarray(0, 128), value => value.toString(16).padStart(2, '0').toUpperCase()).join(' ') : '',
        textPreview: printable ? textSample : null,
        bytes
      };
    }

    async restoreOrphanPayload(projectId, storageId, destinationPath) {
      const pid = requireProjectId(projectId);
      if (typeof storageId !== 'string' || !storageId) throw new Error('A storageId is required.');
      const path = normalizePath(destinationPath);
      if (!path) throw new Error('A destination path is required.');
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const done = transactionDone(tx);
      const metaStore = tx.objectStore(META_STORE);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const key = payloadKey(pid, storageId);
      try {
        const [payload, metadataRecords, collision, payloadRecords] = await Promise.all([
          requestResult(payloadStore.get(key)),
          requestResult(metaStore.index('byProject').getAll(pid)),
          requestResult(metaStore.get(metadataKey(pid, path))),
          requestResult(payloadStore.index('byProject').getAll(pid))
        ]);
        if (!payload || payload.id !== key || payload.projectId !== pid || payload.storageId !== storageId ||
            (!(payload.bytes instanceof Uint8Array) && !(payload.bytes instanceof ArrayBuffer))) {
          throw new Error('Orphan payload is invalid or cannot be restored.');
        }
        if (payload.kind === 'sqlite' && payload.bytes.byteLength &&
            !isSqliteDatabaseBytes(new Uint8Array(payload.bytes))) {
          throw new Error('SQLite orphan payload has an invalid file header and cannot be restored as a database.');
        }
        if (metadataRecords.some(meta => meta && meta.storage === 'indexeddb' && meta.storageId === storageId)) {
          throw new Error('Payload is no longer orphaned; refresh Storage Recovery.');
        }
        if (payloadRecords.filter(item => item && item.storageId === storageId).length !== 1) {
          throw new Error('Payload storageId is ambiguous and cannot be restored.');
        }
        if (collision || metadataRecords.some(meta => meta && typeof meta.path === 'string' && meta.path !== path &&
            (meta.path.startsWith(path + '/') || path.startsWith(meta.path + '/')))) {
          throw new Error('A file or directory already conflicts with: ' + path);
        }
        const previousPath = typeof payload.path === 'string' ? payload.path : '';
        payload.path = path;
        payloadStore.put(payload);
        const meta = {
          id: metadataKey(pid, path), projectId: pid, path, storage: 'indexeddb', storageId,
          ...(payload.kind === 'sqlite' ? { kind: 'sqlite' } : {})
        };
        metaStore.put(meta);
        await done;
        return { projectId: pid, path, storage: 'indexeddb', storageId,
          ...(payload.kind === 'sqlite' ? { kind: 'sqlite' } : {}), previousPath };
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may already be finished */ }
        try { await done; } catch (_e) { /* preserve original error */ }
        throw error;
      }
    }

    async detachRestoredOrphan(projectId, path, storageId, previousPath) {
      const pid = requireProjectId(projectId);
      const p = normalizePath(path);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const done = transactionDone(tx);
      const metaStore = tx.objectStore(META_STORE);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      try {
        const key = metadataKey(pid, p);
        const meta = await requestResult(metaStore.get(key));
        const payloadKeyValue = payloadKey(pid, storageId);
        const payload = await requestResult(payloadStore.get(payloadKeyValue));
        if (meta && meta.storage === 'indexeddb' && meta.storageId === storageId && payload) {
          metaStore.delete(key);
          payload.path = typeof previousPath === 'string' ? previousPath : '';
          payloadStore.put(payload);
        }
        await done;
        return true;
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may already be finished */ }
        try { await done; } catch (_e) { /* preserve original */ }
        throw error;
      }
    }

    async deleteOrphanPayload(projectId, payloadId) {
      const pid = requireProjectId(projectId);
      if (typeof payloadId !== 'string' || !payloadId) throw new Error('A payload id is required.');
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const done = transactionDone(tx);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const metaStore = tx.objectStore(META_STORE);
      try {
        const record = await requestResult(payloadStore.get(payloadId));
        if (!record || record.projectId !== pid) throw new Error('Orphan payload not found.');
        const metadataRecords = await requestResult(metaStore.index('byProject').getAll(pid));
        if (metadataRecords.some(meta => meta && meta.storage === 'indexeddb' && meta.storageId === record.storageId)) {
          throw new Error('Payload is referenced by file metadata and cannot be deleted as an orphan.');
        }
        payloadStore.delete(payloadId);
        await done;
        return true;
      } catch (error) {
        try { tx.abort(); } catch (_e) { /* transaction may already be finished */ }
        try { await done; } catch (_e) { /* preserve original error */ }
        throw error;
      }
    }

    async listNamedMemoryDatabases() {
      const db = this._requireOpen();
      const tx = db.transaction(NAMED_MEMORY_STORE, 'readonly');
      const records = await requestResult(tx.objectStore(NAMED_MEMORY_STORE).getAll());
      await transactionDone(tx);
      return records.filter(record => record && typeof record.name === 'string')
        .map(record => ({ name: record.name, size: record.bytes ? record.bytes.byteLength : 0, updatedAt: record.updatedAt || 0 }))
        .sort((a, b) => a.name.localeCompare(b.name));
    }

    async readNamedMemoryDatabase(name) {
      if (typeof name !== 'string' || !/^[A-Za-z0-9._-]{1,120}$/.test(name)) throw new Error('Invalid named-memory database name.');
      const db = this._requireOpen();
      const tx = db.transaction(NAMED_MEMORY_STORE, 'readonly');
      const record = await requestResult(tx.objectStore(NAMED_MEMORY_STORE).get(name));
      await transactionDone(tx);
      return record && record.bytes ? new Uint8Array(record.bytes) : null;
    }

    async writeNamedMemoryDatabase(name, bytes) {
      if (typeof name !== 'string' || !/^[A-Za-z0-9._-]{1,120}$/.test(name)) throw new Error('Invalid named-memory database name.');
      const payload = bytes instanceof Uint8Array ? new Uint8Array(bytes) : new Uint8Array(bytes || 0);
      if (!isSqliteDatabaseBytes(payload)) throw new Error('Named-memory snapshot is not a valid SQLite database.');
      const db = this._requireOpen();
      const tx = db.transaction(NAMED_MEMORY_STORE, 'readwrite');
      const done = transactionDone(tx);
      tx.objectStore(NAMED_MEMORY_STORE).put({ name, bytes: payload, updatedAt: Date.now() });
      await done;
      return { name, size: payload.byteLength };
    }

    async deleteNamedMemoryDatabase(name) {
      if (typeof name !== 'string' || !/^[A-Za-z0-9._-]{1,120}$/.test(name)) return false;
      const db = this._requireOpen();
      const tx = db.transaction(NAMED_MEMORY_STORE, 'readwrite');
      const done = transactionDone(tx);
      const store = tx.objectStore(NAMED_MEMORY_STORE);
      const existing = await requestResult(store.get(name));
      if (existing) store.delete(name);
      await done;
      return !!existing;
    }

    async deleteAllNamedMemoryDatabases() {
      const db = this._requireOpen();
      const tx = db.transaction(NAMED_MEMORY_STORE, 'readwrite');
      const done = transactionDone(tx);
      const store = tx.objectStore(NAMED_MEMORY_STORE);
      const keys = await requestResult(store.getAllKeys());
      for (const key of keys) store.delete(key);
      await done;
      return keys.length;
    }

    async deleteProject(projectId) {
      const pid = requireProjectId(projectId);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE, SQLITE_COMMIT_STORE, LMDB_COMMIT_STORE], 'readwrite');
      const metaStore = tx.objectStore(META_STORE);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const commitStore = tx.objectStore(SQLITE_COMMIT_STORE);
      const lmdbCommitStore = tx.objectStore(LMDB_COMMIT_STORE);
      const metaRecords = await requestResult(metaStore.index('byProject').getAll(pid));
      const payloadRecords = await requestResult(payloadStore.index('byProject').getAll(pid));
      const commitRecords = await requestResult(commitStore.index('byProject').getAll(pid));
      const lmdbCommitRecords = await requestResult(lmdbCommitStore.index('byProject').getAll(pid));
      for (const record of metaRecords) metaStore.delete(record.id);
      for (const record of payloadRecords) payloadStore.delete(record.id);
      for (const record of commitRecords) commitStore.delete(record.id);
      for (const record of lmdbCommitRecords) lmdbCommitStore.delete(record.id);
      await transactionDone(tx);
      return {
        metadata: metaRecords.length,
        payloads: payloadRecords.length,
        pendingCommits: commitRecords.length + lmdbCommitRecords.length
      };
    }
  }

  global.FleditorStorage = {
    DB_NAME,
    DB_VERSION,
    normalizePath,
    normalizeMetadata,
    isLmdbBundleBytes,
    IndexedDbFileStorage
  };
})(typeof window !== 'undefined' ? window : globalThis);
