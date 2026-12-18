import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const searchSrc = fs.readFileSync(new URL('../../docs/doc_site/js/doc-search.js', import.meta.url), 'utf8');
const ctx = { globalThis: null };
ctx.globalThis = ctx;
vm.runInNewContext(searchSrc, ctx, { filename: 'doc-search.js' });
const Search = ctx.FlatDocSearch;

const sample = [
  {
    id: 'dbsl-native',
    label: 'Native dbsl',
    file: 'natives/dbsl.md',
    group: 'Databases',
    searchPrimary: 'dbsl',
    searchExtra: 'sqlite bind wasm'
  },
  {
    id: 'list-native',
    label: 'Native list',
    file: 'natives/list.md',
    group: 'Core natives',
    searchPrimary: 'list',
    searchExtra: 'pack push'
  },
  {
    id: 'specification',
    label: 'Specification',
    file: 'SPECIFICATION.md',
    group: 'Language & specification',
    searchExtra: 'flatl language'
  }
];

const index = Search.buildIndexFromSections(sample);
const dbsl = Search.filterDocSearch(index, 'dbsl');
assert.equal(dbsl[0].id, 'dbsl-native');

const list = Search.filterDocSearch(index, 'list push');
assert.ok(list.some((e) => e.id === 'list-native'));

const mode = Search.filterDocSearch(index, 'language');
assert.ok(mode.some((e) => e.id === 'specification'));

console.log('doc_search_smoke: ok');