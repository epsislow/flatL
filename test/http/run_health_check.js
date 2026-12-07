#!/usr/bin/env node
'use strict';

const http = require('node:http');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');

const root = path.resolve(__dirname, '../..');
const source = path.join(root, 'examples/advanced/http/001_http_health.fl');
const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'flat-http-health-'));
const program = path.join(temp, '001_http_health.fl');
const server = http.createServer((req, res) => {
  if (req.method !== 'GET' || req.url !== '/health') {
    res.writeHead(404, { 'Content-Type': 'application/json' });
    res.end('{"status":"not-found"}');
    return;
  }
  res.writeHead(200, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
  res.end('{"status":"ok"}');
});

function cleanup() {
  try { server.close(); } catch (_) {}
  try { fs.rmSync(temp, { recursive: true, force: true }); } catch (_) {}
}

server.listen(0, '127.0.0.1', () => {
  const address = server.address();
  const text = fs.readFileSync(source, 'utf8').replace(
    'https://httpbin.org/status/200', `http://127.0.0.1:${address.port}/health`);
  fs.writeFileSync(program, text);

  const compile = spawnSync(path.join(root, 'bin/flc'),
    ['-o', path.join(temp, 'out.fb'), program],
    { cwd: root, encoding: 'utf8' });
  if (compile.status !== 0) {
    process.stderr.write(`${compile.stdout || ''}${compile.stderr || ''}`);
    process.exitCode = 1;
    cleanup();
    return;
  }

  const child = spawn(path.join(root, 'bin/flatl'),
    ['run', '-r', '-t', '2', path.join(temp, 'out.fb')], { cwd: root });
  let stdout = '', stderr = '';
  child.stdout.setEncoding('utf8').on('data', chunk => { stdout += chunk; });
  child.stderr.setEncoding('utf8').on('data', chunk => { stderr += chunk; });
  const timer = setTimeout(() => child.kill('SIGKILL'), 15000);
  child.on('close', code => {
    clearTimeout(timer);
    if (code !== 0 || !stdout.includes('health=ok') || !stdout.includes('http_status=200')) {
      process.stderr.write(`HTTP health check failed (exit ${code}):\n${stdout}${stderr}`);
      process.exitCode = 1;
    } else {
      process.stdout.write('PASS http-health-check\n');
    }
    cleanup();
  });
});
