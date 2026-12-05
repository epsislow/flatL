#!/usr/bin/env node
'use strict';

// End-to-end FLT1 test: starts the real relay and a real TCP echo server,
// authenticates over WebSocket, opens a TCP channel, sends bytes and verifies
// the echoed bytes. No external npm dependencies are required (Node 22+).

import net from 'node:net';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
const __dirname = path.dirname(fileURLToPath(import.meta.url));

const root = path.resolve(process.argv[2] || path.join(__dirname, '../../..'));
const relayBin = path.join(root, 'bin', 'flat-tunnel-relay');
const fixtureDir = __dirname;
const baseConfig = path.join(fixtureDir, 'relay.conf');
const TOKEN = 'flatl-run-tests-remote-tunnel-dummy-token';
const TEST_PAYLOAD = Buffer.from('run_tests remote tunnel TCP echo ✓', 'utf8');
const TIMEOUT_MS = 10000;

function assert(condition, message) {
  if (!condition) throw new Error(message);
}
function delay(ms) { return new Promise(resolve => setTimeout(resolve, ms)); }
function frame(type, channelId, payload = Buffer.alloc(0)) {
  const body = Buffer.from(payload);
  const out = Buffer.alloc(16 + body.length);
  out.write('FLT1', 0, 'ascii');
  out[4] = 1;
  out[5] = type;
  out.writeUInt16BE(0, 6);
  out.writeUInt32BE(channelId >>> 0, 8);
  out.writeUInt32BE(body.length, 12);
  body.copy(out, 16);
  return out;
}
function decode(data) {
  const b = Buffer.from(data);
  assert(b.length >= 16, `short FLT1 frame (${b.length} bytes)`);
  assert(b.toString('ascii', 0, 4) === 'FLT1', 'invalid FLT1 magic');
  assert(b[4] === 1, `unsupported FLT1 version ${b[4]}`);
  assert(b.readUInt16BE(6) === 0, 'nonzero FLT1 flags');
  const n = b.readUInt32BE(12);
  assert(b.length === 16 + n, `invalid FLT1 length ${b.length}, expected ${16 + n}`);
  return { type: b[5], channel: b.readUInt32BE(8), payload: b.subarray(16) };
}
function waitForMessage(ws, predicate, label, timeout = TIMEOUT_MS) {
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => finish(new Error(`timeout waiting for ${label}`)), timeout);
    const onMessage = event => {
      try {
        const msg = decode(event.data);
        if (predicate(msg)) finish(null, msg);
      } catch (error) { finish(error); }
    };
    const onError = event => finish(new Error(`WebSocket error while waiting for ${label}: ${event.message || 'unknown'}`));
    const onClose = () => finish(new Error(`WebSocket closed while waiting for ${label}`));
    function finish(error, value) {
      clearTimeout(timer);
      ws.removeEventListener('message', onMessage);
      ws.removeEventListener('error', onError);
      ws.removeEventListener('close', onClose);
      if (error) reject(error); else resolve(value);
    }
    ws.addEventListener('message', onMessage);
    ws.addEventListener('error', onError);
    ws.addEventListener('close', onClose);
  });
}
function send(ws, type, channel, payload) {
  assert(ws.readyState === WebSocket.OPEN, 'WebSocket is not open');
  ws.send(frame(type, channel, payload));
}
async function waitTcpPort(host, port, child) {
  const deadline = Date.now() + TIMEOUT_MS;
  while (Date.now() < deadline) {
    if (child.exitCode !== null) throw new Error(`relay exited early (${child.exitCode})`);
    const ok = await new Promise(resolve => {
      const s = net.connect(port, host);
      s.once('connect', () => { s.destroy(); resolve(true); });
      s.once('error', () => resolve(false));
    });
    if (ok) return;
    await delay(100);
  }
  throw new Error('relay listener did not become ready');
}
async function main() {
  assert(typeof WebSocket === 'function', 'Node.js 22+ with global WebSocket is required');
  assert(fs.existsSync(relayBin), `missing ${relayBin}; build with: make flat-tunnel-relay`);
  const echo = net.createServer(socket => socket.on('data', data => socket.write(data)));
  const echoPort = Number(process.env.FLAT_TUNNEL_E2E_ECHO_PORT || 8000);
  assert(Number.isInteger(echoPort) && echoPort >= 8000 && echoPort <= 8100, 'FLAT_TUNNEL_E2E_ECHO_PORT must be within relay allowlist 8000-8100');
  await new Promise((resolve, reject) => {
    echo.once('error', reject);
    echo.listen(echoPort, '127.0.0.1', resolve);
  });

  // Reserve an ephemeral loopback port, then write a private test config.
  const probe = net.createServer();
  await new Promise((resolve, reject) => probe.listen(0, '127.0.0.1', resolve).once('error', reject));
  const relayPort = probe.address().port;
  await new Promise(resolve => probe.close(resolve));
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'flatl-remote-tunnel-'));
  const config = path.join(tmp, 'relay.conf');
  let cfg = fs.readFileSync(baseConfig, 'utf8')
    .replace(/^listen_port\s*=.*$/m, `listen_port = ${relayPort}`)
    .replace(/^auth_token\s*=.*$/m, `auth_token = ${TOKEN}`);
  fs.writeFileSync(config, cfg, { mode: 0o600 });

  let relay;
  let ws;
  try {
    const check = spawnSync(relayBin, ['--config', config, '--check-config'], { encoding: 'utf8' });
    assert(check.status === 0, `relay config invalid:\n${check.stdout}\n${check.stderr}`);
    relay = spawn(relayBin, ['--config', config], { stdio: ['ignore', 'pipe', 'pipe'] });
    let relayOutput = '';
    relay.stdout.on('data', d => { relayOutput += d.toString(); });
    relay.stderr.on('data', d => { relayOutput += d.toString(); });
    await waitTcpPort('127.0.0.1', relayPort, relay);

    ws = new WebSocket(`ws://127.0.0.1:${relayPort}`);
    ws.binaryType = 'arraybuffer';
    await new Promise((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error('WebSocket connect timeout')), TIMEOUT_MS);
      ws.addEventListener('open', () => { clearTimeout(timer); resolve(); }, { once: true });
      ws.addEventListener('error', () => { clearTimeout(timer); reject(new Error('WebSocket connect failed')); }, { once: true });
    });

    const helloAck = waitForMessage(ws, m => m.type === 7, 'HELLO_ACK');
    send(ws, 1, 0, Buffer.from([0, 1, 0, 1]));
    const ack = await helloAck;
    assert(ack.payload.length === 2 && ack.payload.readUInt16BE(0) === 1, 'relay selected unexpected FLT1 version');

    const authOk = waitForMessage(ws, m => m.type === 3 || m.type === 4, 'AUTH_OK');
    const token = Buffer.from(TOKEN, 'utf8');
    const authPayload = Buffer.alloc(2 + token.length);
    authPayload.writeUInt16BE(token.length, 0);
    token.copy(authPayload, 2);
    send(ws, 2, 0, authPayload);
    const auth = await authOk;
    assert(auth.type === 3, `relay rejected test token (AUTH_ERROR payload ${auth.payload.toString('utf8')})`);

    const channel = 1;
    const host = Buffer.from('127.0.0.1');
    const openPayload = Buffer.alloc(2 + host.length + 2);
    openPayload.writeUInt16BE(host.length, 0);
    host.copy(openPayload, 2);
    openPayload.writeUInt16BE(echoPort, 2 + host.length);
    const openedPromise = waitForMessage(ws, m => m.type === 17 && m.channel === channel, 'TCP_OPENED');
    send(ws, 16, channel, openPayload);
    const opened = await openedPromise;
    assert(opened.payload.length >= 6, 'malformed TCP_OPENED payload');
    const status = opened.payload.readUInt16BE(0);
    if (status !== 0) throw new Error(`TCP_OPEN rejected: ${opened.payload.subarray(6).toString('utf8')}`);

    // Grant relay-to-client receive credit, then send client-to-relay stream bytes.
    const sessionCredit = Buffer.alloc(4);
    sessionCredit.writeUInt32BE(4 * 1024 * 1024, 0);
    const channelCredit = Buffer.alloc(4);
    channelCredit.writeUInt32BE(65536, 0);
    send(ws, 48, 0, sessionCredit);
    send(ws, 48, channel, channelCredit);
    const echoPromise = waitForMessage(ws, m => m.type === 18 && m.channel === channel || m.type === 49 || m.type === 20, 'TCP_DATA echo or error');
    send(ws, 18, channel, TEST_PAYLOAD);
    const echoed = await echoPromise;
    assert(echoed.type === 18, `relay returned frame type ${echoed.type}: ${echoed.payload.toString('utf8')}`);
    assert(echoed.payload.equals(TEST_PAYLOAD), `TCP echo mismatch: got ${echoed.payload.toString('hex')}`);

    console.log('remote-tunnel-e2e-ok: auth,tcp-open,tcp-data,echo,cleanup');
    console.log(`relay=${relayPort} echo=${echoPort} payload_bytes=${TEST_PAYLOAD.length}`);
  } finally {
    if (ws && ws.readyState < WebSocket.CLOSING) {
      try { ws.close(); } catch {}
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
  console.error(`remote-tunnel-e2e-failed: ${error.stack || error.message}`);
  process.exitCode = 1;
});
