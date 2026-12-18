import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(here, '../..');
const fixtureDir = path.join(here, 'remote_tunnel');
const relay = path.join(repoRoot, 'bin', 'flat-tunnel-relay');
const config = path.join(fixtureDir, 'relay.conf');
const relayScript = path.join(fixtureDir, 'start_relay.sh');
const echoScript = path.join(fixtureDir, 'start_tcp_echo.sh');
const echoServer = path.join(fixtureDir, 'tcp_echo_server.js');
const readme = path.join(fixtureDir, 'README.md');

for (const file of [config, relayScript, echoScript, echoServer, readme]) {
  assert.ok(fs.existsSync(file), `missing fixture file: ${path.relative(repoRoot, file)}`);
}
for (const file of [relayScript, echoScript]) {
  const st = fs.statSync(file);
  if ((st.mode & 0o111) === 0) {
    // Git tracks these as 0755; some checkouts (e.g. core.fileMode=false) drop +x.
    fs.chmodSync(file, (st.mode & 0o777) | 0o755);
  }
  assert.ok((fs.statSync(file).mode & 0o111) !== 0, `script is not executable: ${file}`);
}

const cfg = fs.readFileSync(config, 'utf8');
assert.match(cfg, /^listen_host\s*=\s*127\.0\.0\.1\s*$/m);
assert.match(cfg, /^listen_port\s*=\s*18765\s*$/m);
assert.match(cfg, /^auth_token\s*=\s*flatl-fleditor-local-test-only-526\s*$/m);
assert.match(cfg, /^allow_host\s*=\s*127\.0\.0\.1\s*$/m);
assert.match(cfg, /^allow_port\s*=\s*8000-8100\s*$/m);

const echo = fs.readFileSync(echoServer, 'utf8');
assert.match(echo, /socket\.write\(data\)/, 'echo server must return exact received bytes');
assert.match(echo, /127\.0\.0\.1/, 'echo server must default to loopback');

if (fs.existsSync(relay)) {
  // The checked-in fixture uses a public dummy token and is intentionally
  // readable. The relay correctly requires private permissions for configs
  // containing credentials, so validate an equivalent private temp copy.
  const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'flatl-relay-smoke-'));
  const privateConfig = path.join(tempDir, 'relay.conf');
  try {
    fs.copyFileSync(config, privateConfig);
    fs.chmodSync(privateConfig, 0o600);
    const check = spawnSync(relay, ['--config', privateConfig, '--check-config'], { encoding: 'utf8' });
    assert.equal(check.status, 0, `relay config check failed:\n${check.stdout}\n${check.stderr}`);
    assert.match(check.stdout, /listen=127\.0\.0\.1:18765/);
  } finally {
    fs.rmSync(tempDir, { recursive: true, force: true });
  }
} else {
  console.log('SKIP: relay binary not built; run make flat-tunnel-relay to validate relay.conf');
}

console.log('OK: FLEditor Remote Tunnel test setup (loopback relay + TCP echo + dummy token)');
