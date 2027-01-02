#!/usr/bin/env node
/**
 * Add group / searchPrimary / searchExtra to doc_src/index.json sections.
 * Run before gen_doc_site (make docs).
 */
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const indexPath = path.join(root, 'doc_src/index.json');

function inferGroup(sec) {
  const id = sec.id;
  const f = sec.file || '';
  const base = f.replace(/^.*\//, '').replace(/\.md$/i, '');

  if ([
    'specification', 'local-blocks', 'panic-external-errors', 'jump-block-max',
    'language-types', 'strict-types', 'typed-bind', 'type-tags', 'user-functions',
    'block-attrs', 'call-block', 'list-literals', 'runtime-architecture'
  ].includes(id)) {
    return 'Language & specification';
  }
  if ([
    'toolchain', 'runtime-logging', 'fleditor', 'portability', 'fmod-modules',
    'fleditor-execution-stop', 'fleditor-remote-tcp-routing', 'fleditor-remote-tcp-runtime'
  ].includes(id)) {
    return 'Toolchain & editor';
  }
  if (['io', 'io-contexts', 'io-collections', 'list-object', 'json-query'].includes(id)) {
    return 'I/O & data model';
  }
  if ([
    'task-runtime-audit', 'task-runtime-model', 'native-thread-capabilities',
    'task-native', 'channel-native', 'sync-native', 'mq-native', 'vcx-native',
    'executor-native', 'runtime-channels'
  ].includes(id)) {
    return 'Concurrency & tasks';
  }
  if (id === 'natives') return 'Optional natives';
  if (id.startsWith('flj1-') || base.startsWith('FLJ1')) return 'FLJ1 & DBLM JSON';
  if (['dbsl-native', 'dblm-native'].includes(id) || /\/(dbsl|dblm|dbmar)\.md$/i.test(f)) {
    return 'Databases';
  }
  if (['math', 'math-trig', 'math-stats', 'math-mdim', 'math-gpu'].includes(id) ||
      f.startsWith('natives/math')) {
    return 'Math natives';
  }
  if (
    id === 'remote-tunnel-operations' || id.startsWith('remote-tunnel') || id.startsWith('tunnel-') ||
    f.startsWith('TUNNEL_') || f.startsWith('REMOTE_TUNNEL')
  ) {
    return 'Remote tunnel';
  }
  if ([
    'http-native', 'virtual-network', 'io-service', 'raw-socket-transports',
    'tunnel-gateway-protocol', 'websocket-transport', 'socket-event-adapter',
    'runtime-websocket-registry'
  ].includes(id)) {
    return 'Networking';
  }
  if (id === 'sockets-native' || f.includes('SOCKET')) return 'Sockets & WebSocket';
  if (['enc-native', 're-native', 'hash-native', 'jwt-native'].includes(id)) return 'Security & encoding';
  if (id === 'dom-native') return 'DOM & browser';
  if (id === 'uiweb-native') return 'Toolchain & editor';
  if (id === 'tls-native' || f === 'natives/tls.md') return 'Security & encoding';
  if (f.startsWith('natives/')) return 'Core natives';
  return 'Reference';
}

function inferSearchPrimary(sec) {
  const f = sec.file || '';
  if (!f.startsWith('natives/')) return '';
  const stem = f.replace(/^natives\//, '').replace(/\.md$/i, '');
  if (stem === 'README') return 'natives';
  if (stem === 'math_mdim') return 'math.mdim';
  if (stem === 'math_gpu') return 'math_gpu';
  return stem.replace(/_/g, '.');
}

function inferSearchExtra(sec) {
  const parts = [sec.label, sec.id.replace(/-/g, ' '), (sec.file || '').replace(/\.md$/i, '').replace(/\//g, ' ')];
  if (sec.group) parts.push(sec.group);
  return parts.join(' ').replace(/\s+/g, ' ').trim();
}

const raw = JSON.parse(fs.readFileSync(indexPath, 'utf8'));
if (!Array.isArray(raw.sections)) {
  console.error('index.json missing sections array');
  process.exit(1);
}

let changed = 0;
for (const sec of raw.sections) {
  delete sec.title;
  const group = sec.group || inferGroup(sec);
  const searchPrimary = inferSearchPrimary(sec) || sec.searchPrimary || '';
  const searchExtra = sec.searchExtra || inferSearchExtra({ ...sec, group });
  if (sec.group !== group) { sec.group = group; changed++; }
  if (searchPrimary && sec.searchPrimary !== searchPrimary) {
    sec.searchPrimary = searchPrimary;
    changed++;
  }
  if (sec.searchExtra !== searchExtra) {
    sec.searchExtra = searchExtra;
    changed++;
  }
}

const orderedKeys = ['id', 'label', 'file', 'group', 'searchPrimary', 'searchExtra'];
const sections = raw.sections.map((sec) => {
  const out = {};
  for (const key of orderedKeys) {
    if (sec[key]) out[key] = sec[key];
  }
  return out;
});

const outDoc = { title: raw.title || 'flatL documentation', sections };
fs.writeFileSync(indexPath, JSON.stringify(outDoc, null, 2) + '\n', 'utf8');
console.log('doc_enrich_index:', indexPath, changed ? `updated ${changed} fields` : 'ok (no changes)');