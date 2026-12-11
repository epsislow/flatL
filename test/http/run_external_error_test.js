#!/usr/bin/env node
'use strict';

const net = require('node:net');
const os = require('node:os');
const path = require('node:path');
const fs = require('node:fs');
const { spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '../..');
const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'flat-http-ext-error-'));
const source = path.join(tempDir, 'external_error.fl');
const bytecode = path.join(tempDir, 'external_error.fb');

function run(file, args) {
  const result = spawnSync(file, args, { cwd: ROOT, encoding: 'utf8' });
  if (result.error) throw result.error;
  if (result.status !== 0) {
    throw new Error(`${path.basename(file)} failed (${result.status}):\n${result.stdout || ''}${result.stderr || ''}`);
  }
  return result.stdout || '';
}

(async () => {
  let server;
  try {
    server = net.createServer();
    await new Promise((resolve, reject) => {
      server.once('error', reject);
      server.listen(0, '127.0.0.1', resolve);
    });
    const port = server.address().port;
    await new Promise((resolve, reject) => server.close(error => error ? reject(error) : resolve()));
    server = null;

    fs.writeFileSync(source, `use native http\n#main\n  req = http.create('GET', 'http://127.0.0.1:${port}/unavailable')\n  http.send(req)\n  io.outln(panicIsExt())\n  io.outln(panicExtErrSource())\n  io.outln(panicExtErrCode())\n  io.outln(panicExtError())\n  http.close(req)\n  OK\n`);
    run(path.join(ROOT, 'bin/flc'), ['-o', bytecode, source]);
    const output = run(path.join(ROOT, 'bin/flvm'), [bytecode]);
    const lines = output.trim().split(/\r?\n/);
    if (lines[0] !== 'true' || lines[1] !== 'libcurl' || lines[2] !== '7' || !/connect/i.test(lines.slice(3).join(' '))) {
      throw new Error(`unexpected external-error output:\n${output}`);
    }
    process.stdout.write('PASS native libcurl connection failure populates panicExt diagnostics\n');
  } catch (error) {
    process.stderr.write(`${error.stack || error}\n`);
    process.exitCode = 1;
  } finally {
    if (server) { try { server.close(); } catch (_) {} }
    try { fs.rmSync(tempDir, { recursive: true, force: true }); } catch (_) {}
  }
})();
