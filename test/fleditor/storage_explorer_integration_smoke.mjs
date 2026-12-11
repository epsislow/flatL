#!/usr/bin/env node
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '../..');
const html = fs.readFileSync(path.join(root, 'docs/fleditor_site/index.html'), 'utf8');
const app = fs.readFileSync(path.join(root, 'docs/fleditor_site/js/fleditor.js'), 'utf8');
const css = fs.readFileSync(path.join(root, 'docs/fleditor_site/css/fleditor.css'), 'utf8');
const storageScript = html.indexOf('js/fleditor-storage.js');
const projectScript = html.indexOf('js/fleditor-project.js');
const projectStorageScript = html.indexOf('js/fleditor-project-storage.js');
const appScript = html.indexOf('js/fleditor.js?v=');
assert.ok(storageScript >= 0 && projectScript > storageScript);
assert.ok(projectStorageScript > projectScript && appScript > projectStorageScript,
  'storage facade must load before the FLEditor app');
assert.match(html, /id="newFileModalStorage"/);
assert.match(html, /option value="indexeddb"/);
assert.match(app, /hydrateIndexedDbFiles\(project, storageAdapter\)/);
assert.match(app, /persistProject\(project, storageAdapter\)/);
assert.match(app, /requestRenameFile\(node\.path\)/);
assert.match(app, /requestCopyFile\(node\.path\)/);
assert.match(app, /FleditorProjectStorage\.deleteFiles/);
assert.match(app, /PA\.parseStorageManifest/);
assert.match(app, /PA\.createStorageManifest/);
assert.match(app, /FleditorProjectStorage\.readArchiveBytes/);
assert.match(app, /FleditorProjectStorage\.auditProject/);
assert.match(html, /id="projectStorageAuditBtn"/);
assert.match(app, /Storage diagnostics/);
assert.match(app, /await adapter\.deleteProject\(previousProjectId\)/);
assert.match(app, /choice\.backend \|\| 'project'/);
assert.match(css, /\.fleditor-tree-storage-badge/);
console.log('PASS: Stage829 storage audit UI plus Stage828 storage-aware ZIP import/export and Stage827 Project Explorer integration');
