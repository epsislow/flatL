#!/usr/bin/env node
/**
 * Cross-runtime JWT interoperability test.
 * Native signs -> WASM verifies, then WASM signs -> Native verifies.
 * Uses only a committed, explicitly test-only RSA keypair.
 */
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(__dirname, '../..');
const wasmDir = path.join(repo, 'docs/fleditor_site/wasm');
const require = createRequire(import.meta.url);
const FlatLModule = require(path.join(wasmDir, 'flatl.js'));
const privateKey = fs.readFileSync(path.join(repo, 'test/fixtures/jwt/interop-private-test-only.pem'));
const publicKey = fs.readFileSync(path.join(repo, 'test/fixtures/jwt/interop-public-test-only.pem'));
const privateB64 = privateKey.toString('base64');
const publicB64 = publicKey.toString('base64');
const algorithms = ['RS256', 'RS384', 'RS512'];
const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'flatl-jwt-interop-'));


function flatBase64DecodeSource(encoded, name) {
  const chunks = encoded.match(/.{1,32}/g) ?? [];
  assert.ok(chunks.length > 0, `${name}: empty base64 fixture`);
  const lines = [];
  let groups = [];
  const suffix = (index) => String.fromCharCode(97 + index);
  for (let i = 0; i < chunks.length; i += 4) {
    const groupName = `${name}_p${suffix(groups.length)}`;
    const args = chunks.slice(i, i + 4).map((chunk) => `'${chunk}'`).join(', ');
    lines.push(`  str.concat(${args}) -> ${groupName}`);
    groups.push(groupName);
  }
  let level = 2;
  while (groups.length > 4) {
    const next = [];
    for (let i = 0; i < groups.length; i += 4) {
      const groupName = `${name}_g${level}${suffix(next.length)}`;
      lines.push(`  str.concat(${groups.slice(i, i + 4).join(', ')}) -> ${groupName}`);
      next.push(groupName);
    }
    groups = next;
    level++;
  }
  lines.push(`  str.concat(${groups.join(', ')}) -> ${name}_b64`);
  lines.push(`  enc.decode('base64', ${name}_b64) -> ${name}`);
  return lines.join('\n') + '\n';
}


function flatStringValueSource(value, name) {
  const chunks = value.match(/.{1,32}/g) ?? [];
  assert.ok(chunks.length > 0, `${name}: empty string value`);
  const lines = [];
  let groups = [];
  const suffix = (index) => String.fromCharCode(97 + index);
  for (let i = 0; i < chunks.length; i += 4) {
    const groupName = `${name}_p${suffix(groups.length)}`;
    const args = chunks.slice(i, i + 4).map((chunk) => `'${chunk}'`).join(', ');
    lines.push(`  str.concat(${args}) -> ${groupName}`);
    groups.push(groupName);
  }
  let level = 2;
  while (groups.length > 4) {
    const next = [];
    for (let i = 0; i < groups.length; i += 4) {
      const groupName = `${name}_g${level}${suffix(next.length)}`;
      lines.push(`  str.concat(${groups.slice(i, i + 4).join(', ')}) -> ${groupName}`);
      next.push(groupName);
    }
    groups = next;
    level++;
  }
  lines.push(`  str.concat(${groups.join(', ')}) -> ${name}`);
  return lines.join('\n') + '\n';
}

function signSource(keyB64, label) {
  return `use native jwt\nuse native enc\n\n#main\n` +
    flatBase64DecodeSource(keyB64, 'private_key') +
    `  {sub: '${label}', iss: 'flatl-jwt-interop', aud: 'native-wasm'} -> claims\n` +
    algorithms.map((alg) => {
      const token = `token_${alg.toLowerCase()}`;
      const length = `${token}_len`;
      const parts = [];
      for (let offset = 0; offset < 448; offset += 64) {
        parts.push(`  io.outln(str.slice(${token}, ${offset}, ${offset + 64}))`);
      }
      parts.push(`  io.outln(str.slice(${token}, 448, ${length}))`);
      return `  jwt.sign(claims, private_key, {alg: '${alg}'}) -> ${token}\n` +
        `  str.len(${token}) -> ${length}\n` +
        `  io.outln('BEGIN_${alg}')\n` + parts.join('\n') + `\n  io.outln('END_${alg}')\n`;
    }).join('') +
    `  OK\n`;
}

function tamperSignature(token) {
  const parts = token.split('.');
  assert.equal(parts.length, 3, 'generated token must use compact JWT serialization');
  assert.ok(parts[2].length > 8, 'generated RSA signature must be non-empty');
  parts[2] = (parts[2][0] === 'A' ? 'B' : 'A') + parts[2].slice(1);
  return parts.join('.');
}

function verifySource(keyB64, tokens, marker) {
  let source = `use native jwt\nuse native enc\n\n#main\n` +
    flatBase64DecodeSource(keyB64, 'public_key');
  for (const alg of algorithms) {
    const tokenName = `token_${alg.toLowerCase()}`;
    const badName = `tampered_${alg.toLowerCase()}`;
    source += flatStringValueSource(tokens[alg], tokenName);
    source += flatStringValueSource(tamperSignature(tokens[alg]), badName);
    source += `  jwt.verify(${tokenName}, public_key, {alg: '${alg}'}) == true\n`;
    source += `  jwt.verify(${badName}, public_key, {alg: '${alg}'}) == false\n`;
  }
  return source + `  io.outln('${marker}')\n  OK\n`;
}

function extractTokens(stdout, label) {
  const lines = stdout.split(/\r?\n/).map((line) => line.trim());
  const tokens = {};
  for (const alg of algorithms) {
    const begin = lines.indexOf(`BEGIN_${alg}`);
    const end = lines.indexOf(`END_${alg}`, begin + 1);
    assert.ok(begin >= 0 && end > begin, `${label}: missing ${alg} output markers; stdout=${stdout}`);
    const chunks = lines.slice(begin + 1, end);
    assert.ok(chunks.length >= 2 && chunks.every((part) => /^[A-Za-z0-9._-]{1,64}$/.test(part)),
      `${label}: malformed ${alg} token chunks: ${chunks.join('|')}`);
    tokens[alg] = chunks.join('');
    assert.match(tokens[alg], /^eyJ[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+$/,
      `${label}: invalid compact JWT for ${alg}`);
  }
  return tokens;
}

function runNative(source, label) {
  const sourcePath = path.join(tempDir, `${label}.fl`);
  const bytecodePath = path.join(tempDir, `${label}.fb`);
  fs.writeFileSync(sourcePath, source);
  const result = spawnSync(path.join(repo, 'bin/flatl'),
    ['crun', '-o', bytecodePath, sourcePath], { cwd: repo, encoding: 'utf8' });
  assert.equal(result.error, undefined, `${label}: failed to start Native FlatL: ${result.error}`);
  assert.equal(result.status, 0,
    `${label}: Native FlatL failed (status=${result.status})\nstdout=${result.stdout}\nstderr=${result.stderr}`);
  return result.stdout;
}

let wasmStdout = '';
let wasmStderr = '';
const M = await FlatLModule({
  locateFile: (name) => path.join(wasmDir, name),
  flatWasmOnStdout: (bytes) => { wasmStdout += Buffer.from(bytes).toString('utf8'); },
  flatWasmOnStderr: (bytes) => { wasmStderr += Buffer.from(bytes).toString('utf8'); },
});

async function runWasm(source, label) {
  wasmStdout = '';
  wasmStderr = '';
  const errPtr = M._malloc(4096);
  assert.ok(errPtr, `${label}: WASM error buffer allocation`);
  M.HEAPU8.fill(0, errPtr, errPtr + 4096);
  let rc = M.ccall('flat_wasm_run_source', 'number',
    ['string', 'number', 'number'], [source, errPtr, 4096], { async: true });
  if (rc && typeof rc.then === 'function') rc = await rc;
  const err = M.UTF8ToString(errPtr);
  const term = M.ccall('flat_wasm_get_last_termination', 'number', [], []);
  M._free(errPtr);
  assert.equal(rc, 0, `${label}: WASM run failed rc=${rc}, err=${err}, stderr=${wasmStderr}`);
  assert.equal(term, 1, `${label}: expected FLAT_TERM_OK, got ${term}; stderr=${wasmStderr}`);
  return wasmStdout;
}

try {
  // Direction 1: Native signs all three algorithms; WASM verifies and rejects tampering.
  const nativeTokens = extractTokens(
    runNative(signSource(privateB64, 'interop-signer'), 'native-sign'), 'Native signing');
  const wasmVerifyOutput = await runWasm(
    verifySource(publicB64, nativeTokens, 'NATIVE_TO_WASM_RS256_RS384_RS512_OK'),
    'WASM verifies Native tokens');
  assert.ok(wasmVerifyOutput.includes('NATIVE_TO_WASM_RS256_RS384_RS512_OK'),
    `missing Native -> WASM marker: ${wasmVerifyOutput}`);

  // Direction 2: WASM signs all three algorithms; Native verifies and rejects tampering.
  const wasmTokens = extractTokens(
    await runWasm(signSource(privateB64, 'interop-signer'), 'WASM signing'), 'WASM signing');
  for (const alg of algorithms) {
    assert.equal(wasmTokens[alg], nativeTokens[alg],
      `${alg}: Native and WASM compact JWT serialization/signature must be byte-identical`);
  }
  const nativeVerifyOutput = runNative(
    verifySource(publicB64, wasmTokens, 'WASM_TO_NATIVE_RS256_RS384_RS512_OK'),
    'native-verify');
  assert.ok(nativeVerifyOutput.includes('WASM_TO_NATIVE_RS256_RS384_RS512_OK'),
    `missing WASM -> Native marker: ${nativeVerifyOutput}`);

  console.log('OK: JWT Native <-> WASM interoperability (RS256/RS384/RS512, tamper rejection)');
} finally {
  fs.rmSync(tempDir, { recursive: true, force: true });
}
