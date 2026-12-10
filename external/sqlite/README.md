# SQLite amalgamation

This directory contains the official SQLite amalgamation 3.55.0, supplied by
SQLite.org and used by FlatL's optional native `dbsl` driver.

SQLite is in the public domain. See https://sqlite.org/copyright.html for the
upstream copyright and license statement.

Files included:

- `sqlite3.c` — SQLite implementation amalgamation
- `sqlite3.h` — public SQLite API
- `sqlite3ext.h` — loadable-extension API declarations (extensions are disabled
  in FlatL's bundled build)

The SQLite command-line shell (`shell.c`) is intentionally not included.
