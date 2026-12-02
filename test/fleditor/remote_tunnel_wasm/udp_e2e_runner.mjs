#!/usr/bin/env node
'use strict';

// Headless integration test of the actual FLEditor WASM Remote Tunnel UDP exports.
// Node supplies the WebSocket implementation; the compiled C browser adapter,
// FLEditor routing hooks, FlatL UDP runtime and FLT1 relay remain production code.
// No Playwright, Chromium, npm packages or duplicate FLT1 client are used.

import assert from 'node:assert/strict';
import fs from 'node:fs';
import net from 'node:net';
import dgram from 'node:dgram';
import os from 'node:os';
import path from 'node:path';
import { createRequire } from 'node:module';
import { spawn, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(process.argv[2] || path.join(here, '../../..'));
const relayBin = path.join(root, 'bin/flat-tunnel-relay');
const fixtureDir = path.join(root, 'test/fleditor/remote_tunnel');
const wasmDir = path.join(root, 'docs/fleditor_site/wasm');
const wasmJs = path.join(wasmDir, 'flatl.js');
const multiplex = process.env.FLAT_TUNNEL_WASM_UDP_MULTIPLEX === '1';
const benchmark = process.env.FLAT_TUNNEL_WASM_UDP_BENCH === '1';
const sourcePath = path.join(root, 'docs/fleditor_site/examples',
  multiplex ? 'remote_udp_multiplex_tunnel.fl' : 'remote_udp_echo_tunnel.fl');
const token = 'flatl-run-tests-remote-tunnel-wasm-dummy-token';
const timeoutMs = 15000;

function delay(ms) { return new Promise(resolve => setTimeout(resolve, ms)); }
function assertFile(file, hint) {
  assert.ok(fs.existsSync(file), `missing ${file}; ${hint}`);
}
async function listen(server, port, host) {
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(port, host, resolve);
  });
}
async function waitRelay(port, child) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    if (child.exitCode !== null) throw new Error(`relay exited early (${child.exitCode})`);
    const ready = await new Promise(resolve => {
      const socket = net.connect(port, '127.0.0.1');
      socket.once('connect', () => { socket.destroy(); resolve(true); });
      socket.once('error', () => resolve(false));
    });
    if (ready) return;
    await delay(50);
  }
  throw new Error('FLT1 relay did not become ready');
}
async function waitForAuthenticated(Module, pollTimer) {
  const deadline = Date.now() + timeoutMs;
  let last = {};
  while (Date.now() < deadline) {
    Module.ccall('flat_wasm_tunnel_poll', 'number', ['number'], [32]);
    try {
      last = JSON.parse(Module.ccall('flat_wasm_tunnel_status_json', 'string', [], []));
    } catch { /* status may be transient during startup */ }
    if (last.authenticated === true && last.status === 'connected') return last;
    if (last.status === 'error') throw new Error(`WASM tunnel connect failed: ${JSON.stringify(last)}`);
    await delay(10);
  }
  throw new Error(`WASM tunnel authentication timed out: ${JSON.stringify(last)}`);
}

async function main() {
  assert.equal(typeof WebSocket, 'function', 'Node.js 22+ global WebSocket is required');
  assertFile(relayBin, 'build with make flat-tunnel-relay');
  assertFile(wasmJs, 'build the real FLEditor module with make fleditor-wasm');
  assertFile(sourcePath, 'restore docs/fleditor_site/examples/remote_tcp_echo_tunnel.fl');
  const wasmBinary = path.join(wasmDir, 'flatl.wasm');
  assertFile(wasmBinary, 'build the real FLEditor module with make fleditor-wasm');

  const echoPort = Number(process.env.FLAT_TUNNEL_WASM_UDP_ECHO_PORT || 8053);
  assert.ok(Number.isInteger(echoPort) && echoPort >= 8000 && echoPort <= 8100,
    'FLAT_TUNNEL_WASM_UDP_ECHO_PORT must be within relay allowlist 8000-8100');

  const echo = dgram.createSocket('udp4');
  echo.on('message', (data, remote) => {
    const response = Buffer.concat([Buffer.from('pong:'), data]);
    echo.send(response, remote.port, remote.address);
  });
  await new Promise((resolve, reject) => {
    echo.once('error', reject);
    echo.bind(echoPort, '127.0.0.1', resolve);
  });

  const probe = net.createServer();
  await listen(probe, 0, '127.0.0.1');
  const relayPort = probe.address().port;
  await new Promise(resolve => probe.close(resolve));

  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'flatl-remote-tunnel-wasm-'));
  const configPath = path.join(tmp, 'relay.conf');
  const configText = fs.readFileSync(path.join(fixtureDir, 'relay.conf'), 'utf8')
    .replace(/^listen_port\s*=.*$/m, `listen_port = ${relayPort}`)
    .replace(/^auth_token\s*=.*$/m, `auth_token = ${token}`);
  fs.writeFileSync(configPath, configText, { mode: 0o600 });

  let relay = null;
  let Module = null;
  let pollTimer = null;
  let stdout = '';
  let stderr = '';
  try {
    const check = spawnSync(relayBin, ['--config', configPath, '--check-config'], { encoding: 'utf8' });
    assert.equal(check.status, 0, `invalid relay fixture:\n${check.stdout}\n${check.stderr}`);
    relay = spawn(relayBin, ['--config', configPath], { stdio: ['ignore', 'pipe', 'pipe'] });
    let relayOutput = '';
    relay.stdout.on('data', chunk => { relayOutput += chunk.toString(); });
    relay.stderr.on('data', chunk => { relayOutput += chunk.toString(); });
    await waitRelay(relayPort, relay);

    const require = createRequire(import.meta.url);
    const FlatLModule = require(wasmJs);
    Module = await FlatLModule({
      locateFile: name => path.join(wasmDir, name),
      flatWasmOnStdout: bytes => { stdout += Buffer.from(bytes).toString('utf8'); },
      flatWasmOnStderr: bytes => { stderr += Buffer.from(bytes).toString('utf8'); },
    });

    // Match the FLEditor settings path: enable remote UDP, disable local UDP,
    // and add an exact host/port route that selects Remote Tunnel.
    let rc = Module.ccall('flat_wasm_tunnel_udp_routing_configure', 'number',
      ['number', 'number', 'number', 'number', 'number', 'number'], [1, 1, 0, 0, 1, 0]);
    assert.equal(rc, 0, 'could not configure FLEditor UDP routing');
    rc = Module.ccall('flat_wasm_tunnel_udp_routing_add', 'number',
      ['string', 'number', 'number', 'number'], ['127.0.0.1', echoPort, echoPort, 1]);
    assert.equal(rc, 0, 'could not install Remote Tunnel UDP route');

    const tokenBytes = Buffer.from(token, 'utf8');
    const tokenPtr = Module._malloc(tokenBytes.length);
    assert.ok(tokenPtr, 'WASM token buffer allocation failed');
    Module.HEAPU8.set(tokenBytes, tokenPtr);
    try {
      rc = Module.ccall('flat_wasm_tunnel_connect', 'number',
        ['string', 'number', 'number', 'number', 'number'],
        [`ws://127.0.0.1:${relayPort}`, tokenPtr, tokenBytes.length, 5000, 1048576]);
    } finally {
      Module.HEAPU8.fill(0, tokenPtr, tokenPtr + tokenBytes.length);
      Module._free(tokenPtr);
    }
    assert.equal(rc, 0, `flat_wasm_tunnel_connect failed with ${rc}`);

    pollTimer = setInterval(() => {
      try { Module.ccall('flat_wasm_tunnel_poll', 'number', ['number'], [32]); }
      catch (error) { stderr += `\n[tunnel poll] ${error.message}`; }
    }, 10);
    await waitForAuthenticated(Module, pollTimer);

    const source = fs.readFileSync(sourcePath, 'utf8').replace(
      /sockets\.udpSendTo\((client[A-B]?), '127\.0\.0\.1',\s*8053,/g,
      (_match, socketName) => `sockets.udpSendTo(${socketName}, '127.0.0.1', ${echoPort},`);
    const errorPtr = Module._malloc(4096);
    const elapsedSamplesMs = [];
    assert.ok(errorPtr, 'WASM error buffer allocation failed');
    Module.HEAPU8.fill(0, errorPtr, errorPtr + 4096);
    try {
      const sampleCount = benchmark ? 5 : 1;
      for (let sample = 0; sample < sampleCount; sample += 1) {
        Module.HEAPU8.fill(0, errorPtr, errorPtr + 4096);
        const startedAt = process.hrtime.bigint();
        let runResult = Module.ccall('flat_wasm_run_source', 'number',
          ['string', 'number', 'number'], [source, errorPtr, 4096], { async: true });
        if (runResult && typeof runResult.then === 'function') runResult = await runResult;
        elapsedSamplesMs.push(Number(process.hrtime.bigint() - startedAt) / 1e6);
        const runError = Module.UTF8ToString(errorPtr);
        assert.equal(runResult, 0,
          `FlatL Remote Tunnel program failed: rc=${runResult}, error=${runError}, stderr=${stderr}, stdout=${stdout}`);
        const termination = Module.ccall('flat_wasm_get_last_termination', 'number', [], []);
        assert.equal(termination, 1,
          `expected FLAT_TERM_OK, got ${termination}; stderr=${stderr}; stdout=${stdout}`);
      }
    } finally {
      Module._free(errorPtr);
    }

    const successMarker = multiplex ?
      'Remote UDP multiplex echo received and verified: PASS' :
      'Remote UDP echo received and verified: PASS';
    assert.ok(stdout.includes(successMarker),
      `FlatL program did not verify the echoed UDP payload. stdout=${JSON.stringify(stdout)} stderr=${JSON.stringify(stderr)}`);
    const status = JSON.parse(Module.ccall('flat_wasm_tunnel_status_json', 'string', [], []));
    assert.equal(status.authenticated, true, `tunnel lost authentication during UDP echo: ${JSON.stringify(status)}`);
    // The message counter is timing-dependent and is diagnostic only.
    // The verified echo above is the end-to-end proof of the routed data path.
    console.log(multiplex ?
      'remote-tunnel-wasm-udp-multiplex-e2e-ok: wasm-connect,auth,two-sockets,two-channels,isolated-replies,cleanup' :
      'remote-tunnel-wasm-udp-e2e-ok: wasm-connect,auth,routed-udp,echo,cleanup');
    console.log(`relay=${relayPort} echo=${echoPort} wasm_stdout_bytes=${Buffer.byteLength(stdout)} relay_messages=${status.messages}`);
    if (benchmark) {
      const sorted = [...elapsedSamplesMs].sort((a, b) => a - b);
      const median = sorted[Math.floor(sorted.length / 2)];
      console.log(`udp_e2e_bench,sockets=${multiplex ? 2 : 1},samples=${sorted.length},min_ms=${sorted[0].toFixed(3)},median_ms=${median.toFixed(3)},max_ms=${sorted[sorted.length - 1].toFixed(3)}`);
      console.log('udp_e2e_bench: ok');
    }
  } finally {
    if (pollTimer) clearInterval(pollTimer);
    if (Module) {
      try { Module.ccall('flat_wasm_tunnel_disconnect', 'number', [], []); } catch { /* cleanup best effort */ }
    }
    if (relay && relay.exitCode === null) {
      relay.kill('SIGTERM');
      await Promise.race([new Promise(resolve => relay.once('exit', resolve)), delay(1500)]);
      if (relay.exitCode === null) relay.kill('SIGKILL');
    }
    await new Promise(resolve => echo.close(() => resolve()));
    fs.rmSync(tmp, { recursive: true, force: true });
  }
}

main().catch(error => {
  console.error(`remote-tunnel-wasm-e2e-failed: ${error.stack || error.message}`);
  process.exitCode = 1;
});
