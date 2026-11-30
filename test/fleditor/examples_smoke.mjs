#!/usr/bin/env node
import fs from 'fs';
import os from 'os';
import { execFileSync } from 'child_process';
import path from 'path';
import { fileURLToPath } from 'url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(__dirname, '../..');
const examplesDir = path.join(repo, 'docs/fleditor_site/examples');
const manifest = JSON.parse(fs.readFileSync(path.join(examplesDir, 'manifest.json'), 'utf8'));

if (!Array.isArray(manifest.files) || manifest.files.length < 3) {
  console.error('examples_smoke: manifest too small');
  process.exit(1);
}

for (const rel of manifest.files) {
  const fp = path.join(examplesDir, rel);
  if (!fs.existsSync(fp)) {
    console.error('examples_smoke: missing', rel);
    process.exit(1);
  }
}

// Regression guard: imported modules prefix their block labels. Ensure the
// paired TCP sample registers the prefixed labels that actually exist in the
// combined bytecode, rather than stale unprefixed local names.
const project = path.join(examplesDir, 'tcp_server_client/main.fl');
const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'flatl-example-smoke-'));
try {
  const bytecode = path.join(tmpDir, 'tcp_server_client.fb');
  execFileSync(path.join(repo, 'bin/flatl'), ['compile', '-o', bytecode, project], {
    cwd: repo,
    stdio: 'pipe',
  });
  const dump = execFileSync(path.join(repo, 'bin/fbdump'), [bytecode], {
    cwd: repo,
    encoding: 'utf8',
  });
  const requiredLabels = [
    '#srv_onConnection', '#srv_onReceive',
    '#cli_onOpen', '#cli_onReceive', '#cli_onError',
  ];
  for (const label of requiredLabels) {
    if (!dump.includes('label=' + label)) {
      throw new Error('compiled TCP example is missing handler ' + label);
    }
  }
  const requiredRegistrations = [
    "#srv_onConnection, state)", "#srv_onReceive, peer, state)",
    "#cli_onOpen, socket, state)", "#cli_onReceive, state)",
    "#cli_onError, state)",
  ];
  for (const registration of requiredRegistrations) {
    if (!dump.includes(registration)) {
      throw new Error('TCP example does not register prefixed handler: ' + registration);
    }
  }
} catch (error) {
  console.error('examples_smoke: TCP imported-module handler regression:', error.message);
  process.exitCode = 1;
} finally {
  fs.rmSync(tmpDir, { recursive: true, force: true });
}

if (process.exitCode !== 1) {
  console.log('OK: fleditor examples smoke (' + manifest.files.length + ' files; TCP module handlers compile)');
}
