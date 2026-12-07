#!/usr/bin/env node
'use strict';

const http = require('node:http');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { performance } = require('node:perf_hooks');
const { spawn, spawnSync } = require('node:child_process');

const root = path.resolve(__dirname, '../..');
const mode = process.argv[2];
const sources = {
  good: '002_http_work_good.fl',
  bad: '003_http_work_bad.fl',
  concurrent: '004_http_concurrent.fl',
  stats: '005_http_stats.fl',
  shutdown: '006_http_shutdown.fl',
  busy: '007_http_shutdown_busy.fl'
};
if (!Object.prototype.hasOwnProperty.call(sources, mode)) {
  process.stderr.write('usage: node run_workflows.js <good|bad|concurrent|stats|shutdown|busy>\n');
  process.exit(2);
}

const temp = fs.mkdtempSync(path.join(os.tmpdir(), `flat-http-${mode}-`));
const source = path.join(root, 'examples/advanced/http', sources[mode]);
const program = path.join(temp, sources[mode]);
let concurrentRequests = 0;
let slowRequestAt = null;
let slowResponseAt = null;
let shutdownOutputAt = null;
let slowRequestRelease = null;
const slowStartWaiters = [];

function sendJson(res, status, value) {
  res.writeHead(status, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
  res.end(JSON.stringify(value));
}

const server = http.createServer((req, res) => {
  if (req.method === 'POST' && req.url === '/work') {
    let body = '';
    req.setEncoding('utf8');
    req.on('data', chunk => { body += chunk; });
    req.on('end', () => {
      let payload;
      try { payload = JSON.parse(body); } catch (_) {
        sendJson(res, 400, { result: 'BAD', error: 'invalid_json' });
        return;
      }
      if (Number.isInteger(payload.quantity) && payload.quantity > 0 &&
          Number.isInteger(payload.jobId) && payload.operation === 'ship') {
        sendJson(res, 200, { result: 'GOOD', jobId: payload.jobId, accepted: true });
      } else {
        sendJson(res, 422, { result: 'BAD', error: 'quantity_must_be_positive' });
      }
    });
    return;
  }
  if (req.method === 'GET' && req.url === '/concurrent') {
    concurrentRequests += 1;
    sendJson(res, 200, { result: 'GOOD', sequence: concurrentRequests });
    return;
  }
  if (req.method === 'GET' && req.url === '/stats/ok') {
    sendJson(res, 200, { result: 'GOOD' });
    return;
  }
  if (req.method === 'GET' && req.url === '/stats/missing') {
    sendJson(res, 404, { result: 'BAD', error: 'not_found' });
    return;
  }
  if (req.method === 'GET' && req.url === '/stats/unavailable') {
    sendJson(res, 503, { result: 'BAD', error: 'temporarily_unavailable' });
    return;
  }
  if (req.method === 'GET' && req.url === '/shutdown/quick') {
    setTimeout(() => sendJson(res, 200, { result: 'GOOD', phase: 'quick' }), 10);
    return;
  }
  if (req.method === 'GET' && req.url === '/shutdown/slow') {
    slowRequestAt = performance.now();
    slowRequestRelease = () => {
      slowResponseAt = performance.now();
      sendJson(res, 200, { result: 'GOOD', phase: 'drained' });
      slowRequestRelease = null;
    };
    while (slowStartWaiters.length) {
      const waiter = slowStartWaiters.shift();
      clearTimeout(waiter.timer);
      sendJson(waiter.res, 200, { started: true });
    }
    return;
  }
  if (req.method === 'GET' && req.url === '/shutdown/await-start') {
    if (slowRequestRelease) {
      sendJson(res, 200, { started: true });
    } else {
      const waiter = { res, timer: null };
      waiter.timer = setTimeout(() => {
        const index = slowStartWaiters.indexOf(waiter);
        if (index >= 0) slowStartWaiters.splice(index, 1);
        sendJson(res, 504, { started: false });
      }, 5000);
      slowStartWaiters.push(waiter);
    }
    return;
  }
  if (req.method === 'GET' && req.url === '/shutdown/release') {
    if (!slowRequestRelease) {
      sendJson(res, 409, { released: false });
    } else {
      sendJson(res, 200, { released: true });
      slowRequestRelease();
    }
    return;
  }
  sendJson(res, 404, { result: 'BAD', error: 'not_found' });
});

function cleanup() {
  try { server.close(); } catch (_) {}
  try { server.closeAllConnections(); } catch (_) {}
  try { fs.rmSync(temp, { recursive: true, force: true }); } catch (_) {}
}

server.listen(0, '127.0.0.1', () => {
  const address = server.address();
  const text = fs.readFileSync(source, 'utf8').replaceAll(
    'http://127.0.0.1:0', `http://127.0.0.1:${address.port}`);
  fs.writeFileSync(program, text);

  const output = path.join(temp, 'out.fb');
  const compile = spawnSync(path.join(root, 'bin/flc'), ['-o', output, program],
    { cwd: root, encoding: 'utf8' });
  if (compile.status !== 0) {
    process.stderr.write(`${compile.stdout || ''}${compile.stderr || ''}`);
    process.exitCode = 1;
    cleanup();
    return;
  }

  const child = spawn(path.join(root, 'bin/flatl'),
    ['run', '-r', '-t', mode === 'concurrent' || mode === 'busy' ? '4' : '2', output], { cwd: root });
  let stdout = '', stderr = '';
  child.stdout.setEncoding('utf8').on('data', chunk => {
    stdout += chunk;
    if (mode === 'busy' && shutdownOutputAt === null && stdout.includes('shutdown=accepted')) {
      shutdownOutputAt = performance.now();
    }
  });
  child.stderr.setEncoding('utf8').on('data', chunk => { stderr += chunk; });
  const timer = setTimeout(() => child.kill('SIGKILL'), 20000);
  child.on('close', code => {
    clearTimeout(timer);
    const expected = {
      good: ['work=accepted', 'result=GOOD', 'job=42'],
      bad: ['work=rejected', 'http_status=422', 'result=BAD'],
      concurrent: ['workers=4', 'completed=4', 'http_success=4'],
      stats: ['requests=4', 'good=2', 'client_errors=1', 'server_errors=1'],
      shutdown: ['http_request=completed', 'worker_state=COMPLETED', 'shutdown=accepted'],
      busy: ['shutdown=accepted', 'active_http=drained', 'worker_state=COMPLETED', 'http_request=completed']
    }[mode];
    const orderedBusyDrain = mode !== 'busy' ||
      (stdout.indexOf('shutdown=accepted') < stdout.indexOf('http_request=completed') &&
       slowRequestAt !== null && slowResponseAt !== null && shutdownOutputAt !== null &&
       slowRequestAt < shutdownOutputAt && shutdownOutputAt < slowResponseAt);
    if (code !== 0 || !expected.every(value => stdout.includes(value)) || !orderedBusyDrain) {
      process.stderr.write(`HTTP ${mode} workflow failed (exit ${code}; slowRequest=${slowRequestAt}; shutdownOutput=${shutdownOutputAt}; slowResponse=${slowResponseAt}):\n${stdout}${stderr}`);
      process.exitCode = 1;
    } else {
      process.stdout.write(`PASS http-${mode}\n`);
    }
    cleanup();
  });
});
