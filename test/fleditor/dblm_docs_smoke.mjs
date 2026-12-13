#!/usr/bin/env node
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const read = (rel) => fs.readFileSync(path.join(root, rel), 'utf8');
const nativeDoc = read('doc_src/natives/dblm.md');
const nativeRegistry = read('src/lib/native_registry.c');
const editorReadme = read('docs/fleditor_site/examples/README.md');
const dbReadme = read('docs/fleditor_site/examples/dblm/README.MD');
const manifest = JSON.parse(read('docs/fleditor_site/examples/manifest.json'));
const rel = 'dblm/26_storage_stats.fl';
const source = read('examples/' + rel);
const editorCopy = read('docs/fleditor_site/examples/' + rel);

assert.ok(manifest.files.includes(rel), 'storage statistics example must be available in the FLEditor example picker');
assert.equal(editorCopy, source, 'FLEditor storage statistics example must match Native source');
assert.ok(nativeRegistry.includes('usedPercent,freePercent,pageSize'), 'native registry must expose both percentage fields');
for (const field of ['usedPercent', 'freePercent']) {
  assert.ok(nativeDoc.includes('`' + field + '`'), 'Native DBLM docs must describe ' + field);
  assert.ok(source.includes('storage.' + field), 'storage statistics example must display ' + field);
}
assert.ok(nativeDoc.includes('not live payload occupancy'), 'Native docs must distinguish map page extent from live payload occupancy');
assert.ok(editorReadme.includes('`usedPercent` / `freePercent`'), 'FLEditor examples index must describe both percentage fields');
assert.ok(dbReadme.includes('`usedPercent` / `freePercent`'), 'DBLM FLEditor README must describe both percentage fields');
console.log('OK: DBLM storageStats API docs, percentages and FLEditor example picker');
