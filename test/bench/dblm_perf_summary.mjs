#!/usr/bin/env node
import fs from 'node:fs';

const [, , platform, file] = process.argv;
if (!platform || !file) throw new Error('usage: node dblm_perf_summary.mjs PLATFORM OUTPUT_FILE');
const groups = new Map();
for (const line of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
  const match = /^DBLM-SAMPLE\|([^|]+)\|(\d+)\|(\d+)$/.exec(line.trim());
  if (!match) continue;
  const [, scenario, round, elapsed] = match;
  const values = groups.get(scenario) ?? [];
  values.push(Number(elapsed));
  groups.set(scenario, values);
}
for (const [scenario, values] of groups) {
  values.sort((a, b) => a - b);
  const percentile = (p) => values[Math.max(0, Math.ceil(p * values.length) - 1)];
  const median = values.length % 2
    ? values[(values.length - 1) / 2]
    : Math.round((values[values.length / 2 - 1] + values[values.length / 2]) / 2);
  process.stdout.write(`DBLM-PERF-SUMMARY|platform=${platform}|scenario=${scenario}|samples=${values.length}|median_us=${median}|p95_us=${percentile(0.95)}\n`);
}
