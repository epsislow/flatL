#!/usr/bin/env node
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const read = (rel) => fs.readFileSync(path.join(root, rel), 'utf8');
const doc = read('doc_src/natives/dbsl.md');
const nativeIndex = JSON.parse(read('doc_src/index.json'));
const nativeReadme = read('doc_src/natives/README.md');
const registry = read('src/lib/native_registry.c');
const manifest = JSON.parse(read('docs/fleditor_site/examples/manifest.json'));
const runtime = read('src/lib/flat_dbsl_runtime.c');

const functions = [
  ['open', 'dbsl.open(path)'],
  ['close', 'dbsl.close(db)'],
  ['exec', 'dbsl.exec(db, sql)'],
  ['prepare', 'dbsl.prepare(db, sql)'],
  ['bind', 'dbsl.bind(stmt, index, value)'],
  ['step', 'dbsl.step(stmt)'],
  ['column', 'dbsl.column(stmt, index)'],
  ['finalize', 'dbsl.finalize(stmt)'],
];
for (const [name, signature] of functions) {
  assert.ok(registry.includes(`META_SIG("dbsl", "${name}", "${signature}")`), `native registry missing ${signature}`);
  assert.ok(doc.includes(`| \`dbsl.${name}\` | \`${signature}\` |`), `API summary table missing ${signature}`);
  assert.ok(doc.includes(`### \`dbsl.${name}(`), `function explanation missing dbsl.${name}`);
}
assert.ok(nativeIndex.sections.some((section) => section.id === 'dbsl-native' && section.file === 'natives/dbsl.md'),
  'Native dbsl page must be registered in documentation navigation');
assert.ok(nativeReadme.includes('| `dbsl` | [dbsl.md]'), 'optional native index must link dbsl');

for (const rel of ['dbsl/memory_crud.fl', 'dbsl/project_database.fl']) {
  assert.ok(manifest.files.includes(rel), `FLEditor example manifest missing ${rel}`);
  assert.equal(read(`docs/fleditor_site/examples/${rel}`), read(`examples/${rel}`),
    `FLEditor example copy must match ${rel}`);
}
assert.ok(doc.includes('panicIsExt()') && doc.includes('panicExtErrCode2()'), 'DBSl docs must explain external panic accessors');
assert.ok(read('doc_src/PANIC_EXTERNAL_ERRORS.md').includes('task-local') && read('doc_src/PANIC_EXTERNAL_ERRORS.md').includes('panicExtErrSource()'), 'generic external error documentation must cover lifecycle and accessors');
assert.ok(doc.includes('IndexedDB') && doc.includes('kind: \"sqlite\"'), 'docs must explain explicit FLEditor SQLite project storage');
assert.ok(runtime.includes('strncmp(path, ":mem:", 5) == 0'), 'WASM DBSl must recognize named-memory paths explicitly');
assert.ok(runtime.includes('file:flatl_mem_') && runtime.includes('mode=memory&cache=shared'), 'named-memory databases must use SQLite shared in-memory URI');
assert.ok(runtime.includes('open_path = memory_uri'), 'named-memory paths must not resolve into the project workspace');
assert.ok(runtime.includes('sqlite3_serialize') && runtime.includes('sqlite3_deserialize'), 'named-memory persistence must snapshot and restore SQLite memory databases');
assert.ok(doc.includes('Persistent memory') && doc.includes('Drop'), 'DBSl docs must describe persistent named-memory settings and Drop');
console.log('OK: Native dbsl docs, all 8 API entries, navigation and FLEditor examples');
