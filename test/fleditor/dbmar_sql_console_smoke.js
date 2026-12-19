#!/usr/bin/env node
'use strict';

const fs = require('fs');
const path = require('path');
const root = path.resolve(__dirname, '../..');
const html = fs.readFileSync(path.join(root, 'docs/fleditor_site/index.html'), 'utf8');
const js = fs.readFileSync(path.join(root, 'docs/fleditor_site/js/fleditor-settings.js'), 'utf8');

function check(ok, message) {
  if (!ok) {
    process.stderr.write('dbmar_sql_console_smoke: ' + message + '\n');
    process.exit(1);
  }
}

check(html.includes('fleditor-settings.js?v=dbmar-sql-console-2'),
  'DBMAR settings script cache key was not advanced');
check((html.match(/id="settingsDbmarSql"/g) || []).length === 1,
  'expected exactly one SQL textarea');
check(js.includes("document.getElementById('settingsDbmarSql')"),
  'SQL textarea lookup is missing');
check(js.includes('const sqlText = String(sql.value);'),
  'SQL textarea value is not snapshotted as text');
check(js.includes('const requestBody = { sql: sqlText, maxRows: maxRows };'),
  'query request body does not contain the SQL field');
check(js.includes("'Content-Type': 'application/json'"),
  'JSON content type is missing');
check(js.includes("'/query', 'POST'"),
  'SQL query POST endpoint is missing');
process.stdout.write('OK: DBMAR SQL Console request contract smoke\n');
