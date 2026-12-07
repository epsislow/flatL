#!/usr/bin/env node
'use strict';

const http = require('node:http');
const os = require('node:os');
const path = require('node:path');
const fs = require('node:fs');
const { spawn, spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '../..');
const CASES = [
  { name: 'success', path: '/ok', status: 200, body: 'mock-ok',
    headers: { 'Content-Type': 'text/plain', 'X-Trace': ['one', 'two'] } },
  { name: 'not_found', path: '/missing', status: 404, body: 'not found',
    headers: { 'Content-Type': 'text/plain' } },
  { name: 'server_error', path: '/error', status: 500, body: 'server error',
    headers: { 'Content-Type': 'text/plain' } },
];

const byPath = new Map(CASES.map(item => [item.path, item]));
const server = http.createServer((req, res) => {
  if (req.url === '/slow') {
    const timer = setTimeout(() => { res.writeHead(200); res.end('too-late'); }, 5000);
    res.on('close', () => clearTimeout(timer));
    return;
  }
  const item = byPath.get(req.url);
  if (!item) { res.writeHead(404); res.end(); return; }
  res.writeHead(item.status, item.headers);
  res.end(item.body);
});
const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'flat-http-test-'));
const binary = path.join(tempDir, process.platform === 'win32' ? 'http_probe.exe' : 'http_probe');
const cc = process.env.CC || 'cc';

function cleanup() {
  try { server.close(); } catch (_) {}
  try { fs.rmSync(tempDir, { recursive: true, force: true }); } catch (_) {}
}

server.listen(0, '127.0.0.1', async () => {
  const compile = spawnSync(cc, [
    '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-Wall', '-Wextra', `-I${path.join(ROOT, 'include')}`,
    path.join(ROOT, 'src/http/flat_http_curl.c'),
    path.join(ROOT, 'test/http/transport_probe.c'), '-lcurl', '-o', binary,
  ], { cwd: ROOT, encoding: 'utf8' });
  if (compile.status !== 0) {
    process.stderr.write(`C probe compilation failed:\n${compile.stdout || ''}${compile.stderr || ''}`);
    process.exitCode = 1; cleanup(); return;
  }
  const address = server.address();
  for (const item of CASES) {
    const args = [
      `http://127.0.0.1:${address.port}${item.path}`, String(item.status), item.body,
    ];
    const result = await new Promise(resolve => {
      const child = spawn(binary, args, { cwd: ROOT });
      let stdout = '', stderr = '';
      child.stdout.setEncoding('utf8').on('data', chunk => { stdout += chunk; });
      child.stderr.setEncoding('utf8').on('data', chunk => { stderr += chunk; });
      child.on('error', error => resolve({ code: -1, stdout, stderr: `${stderr}${error}` }));
      child.on('close', code => resolve({ code, stdout, stderr }));
    });
    if (result.code !== 0) {
      process.stderr.write(`${item.name} (exit ${result.code}): ${result.stdout} ${result.stderr}\n`);
      process.exitCode = 1; break;
    }
    process.stdout.write(`PASS ${item.name}\n`);
  }
  if (!process.exitCode) {
    const cancelBinary = path.join(tempDir, process.platform === 'win32' ? 'http_cancel_probe.exe' : 'http_cancel_probe');
    const cancelCompile = spawnSync(cc, [
      '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-Wall', '-Wextra', `-I${path.join(ROOT, 'include')}`,
      path.join(ROOT, 'src/http/flat_http_curl.c'),
      path.join(ROOT, 'test/http/transport_cancel_probe.c'), '-lcurl', '-o', cancelBinary,
    ], { cwd: ROOT, encoding: 'utf8' });
    if (cancelCompile.status !== 0) {
      process.stderr.write(`Cancellation probe compilation failed:\n${cancelCompile.stdout || ''}${cancelCompile.stderr || ''}`);
      process.exitCode = 1;
    } else {
      const address = server.address();
      const result = await new Promise(resolve => {
        const child = spawn(cancelBinary, [`http://127.0.0.1:${address.port}/slow`], { cwd: ROOT });
        let stdout = '', stderr = '';
        child.stdout.setEncoding('utf8').on('data', chunk => { stdout += chunk; });
        child.stderr.setEncoding('utf8').on('data', chunk => { stderr += chunk; });
        child.on('error', error => resolve({ code: -1, stdout, stderr: `${stderr}${error}` }));
        child.on('close', code => resolve({ code, stdout, stderr }));
      });
      if (result.code !== 0) {
        process.stderr.write(`cancellation (exit ${result.code}): ${result.stdout} ${result.stderr}\n`);
        process.exitCode = 1;
      } else process.stdout.write('PASS cooperative cancellation aborts active HTTP transfer\n');
    }
  }
  cleanup();
});
