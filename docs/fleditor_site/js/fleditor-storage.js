/* FLEditor per-file storage registry and IndexedDB payload adapter.
 *
 * Stage 824 foundation, integrated with the FLEditor Project Explorer and
 * storage-aware project model in Stage 827.
 */
(function (global) {
  'use strict';

  const DB_NAME = 'flatl-fleditor-storage';
  const DB_VERSION = 1;
  const META_STORE = 'fileMetadata';
  const PAYLOAD_STORE = 'filePayloads';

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
    if (value.storage === 'indexeddb') result.storageId = value.storageId;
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
        ...(result.storage === 'indexeddb' ? { storageId: result.storageId } : {}) };
    }

    async setMetadata(projectId, path, value) {
      const meta = normalizeMetadata(projectId, path, value);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const metaStore = tx.objectStore(META_STORE);
      const done = transactionDone(tx);
      const key = metadataKey(meta.projectId, meta.path);
      const previous = await requestResult(metaStore.get(key));
      if (previous && previous.storage === 'indexeddb' &&
          (meta.storage !== 'indexeddb' || previous.storageId !== meta.storageId)) {
        tx.objectStore(PAYLOAD_STORE).delete(payloadKey(meta.projectId, previous.storageId));
      }
      metaStore.put({ ...meta, id: key });
      await done;
      return meta;
    }

    async registerProjectFile(projectId, path) {
      return this.setMetadata(projectId, path, { storage: 'project' });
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
        ...(record.storage === 'indexeddb' ? { storageId: record.storageId } : {})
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

    async createIndexedDbFile(projectId, path, bytes) {
      const pid = requireProjectId(projectId);
      const p = normalizePath(path);
      if (!p) throw new Error('A non-empty file path is required.');
      const storageId = makeStorageId(this.crypto);
      const meta = normalizeMetadata(pid, p, { storage: 'indexeddb', storageId });
      const payload = bytes instanceof Uint8Array ? new Uint8Array(bytes) : new Uint8Array(bytes || 0);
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
        bytes: payload
      });
      await done;
      return meta;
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
      const db = this._requireOpen();
      const tx = db.transaction(PAYLOAD_STORE, 'readwrite');
      tx.objectStore(PAYLOAD_STORE).put({
        id: payloadKey(meta.projectId, meta.storageId),
        projectId: meta.projectId, storageId: meta.storageId, bytes: payload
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
      const tx = db.transaction(META_STORE, 'readwrite');
      const store = tx.objectStore(META_STORE);
      const oldKey = metadataKey(pid, oldP);
      const newKey = metadataKey(pid, newP);
      const existing = await requestResult(store.get(oldKey));
      if (!existing) {
        tx.abort();
        throw new Error('Storage metadata not found for file: ' + oldP);
      }
      const collision = await requestResult(store.get(newKey));
      if (collision) {
        tx.abort();
        throw new Error('Destination storage metadata already exists: ' + newP);
      }
      existing.path = newP;
      existing.id = newKey;
      store.delete(oldKey);
      store.put(existing);
      await transactionDone(tx);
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
      return this.createIndexedDbFile(pid, dest, bytes);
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

    async deleteProject(projectId) {
      const pid = requireProjectId(projectId);
      const db = this._requireOpen();
      const tx = db.transaction([META_STORE, PAYLOAD_STORE], 'readwrite');
      const metaStore = tx.objectStore(META_STORE);
      const payloadStore = tx.objectStore(PAYLOAD_STORE);
      const metaRecords = await requestResult(metaStore.index('byProject').getAll(pid));
      const payloadRecords = await requestResult(payloadStore.index('byProject').getAll(pid));
      for (const record of metaRecords) metaStore.delete(record.id);
      for (const record of payloadRecords) payloadStore.delete(record.id);
      await transactionDone(tx);
      return { metadata: metaRecords.length, payloads: payloadRecords.length };
    }
  }

  global.FleditorStorage = {
    DB_NAME,
    DB_VERSION,
    normalizePath,
    normalizeMetadata,
    IndexedDbFileStorage
  };
})(typeof window !== 'undefined' ? window : globalThis);
