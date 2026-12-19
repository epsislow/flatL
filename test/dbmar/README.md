# DBMAR integration fixtures (local Docker)

Requires Docker and `docker compose`. FlatL tests use **`FLAT_DBMAR_DSN`** (not committed in `program.fl`).

## MariaDB (port 3307)

```bash
docker compose -f test/dbmar/docker-compose-mariadb.yml up -d
export FLAT_DBMAR_DSN='mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4'
make flvm dbmar=1 flc dbmar=1
bin/run_tests dbmar_mariadb
```

Suite **`dbmar_mariadb`** / **`dbmar_mysql`** (11 cases each): connect, CRUD, bind types, counters, row metadata, UNIQUE constraint/index, datetime + `INTERVAL`, `JOIN`, invalid DSN.

Convenience (builds `flvm`/`flc` with `dbmar=1`, starts compose, runs suite):

```bash
make test-dbmar-mariadb
make test-dbmar-mysql
```

Override DSN: `make test-dbmar-mariadb DBMAR_MARIADB_DSN='mariadb://…'`.

Skip steps when iterating:

```bash
make test-dbmar-mysql DBMAR_SKIP_BUILD=1 DBMAR_SKIP_COMPOSE=1
```

(`DBMAR_SKIP_BUILD=1` assumes `bin/flvm` / `bin/flc` were already built with `dbmar=1`.)

**Docker permission denied:** your user must read `/var/run/docker.sock` (Linux/WSL: `sudo usermod -aG docker $USER`, then a new login shell). If you start compose with `sudo`, skip the Make step that calls Docker:

```bash
sudo docker compose -f test/dbmar/docker-compose-mariadb.yml up -d
make test-dbmar-mariadb DBMAR_SKIP_COMPOSE=1
```

## MySQL 8 (port 3308)

MariaDB (3307) and MySQL (3308) can run **at the same time** — different compose files, different ports.

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml up -d
# First start can take 30–60s until mysqld accepts connections.
until mysqladmin ping -h 127.0.0.1 -P 3308 -uflatl -pflatl --silent 2>/dev/null; do sleep 2; done
# (use -h 127.0.0.1 — without it, mysqladmin prefers a Unix socket)

export FLAT_DBMAR_DSN='mysql://flatl:flatl@127.0.0.1:3308/flatl_test?charset=utf8mb4'
make flvm dbmar=1 flc dbmar=1
bin/run_tests dbmar_mysql -e
```

Use the **`mysql://`** scheme (not `mariadb://`) when running suite **`dbmar_mysql`**. Same username/password/database as MariaDB; only the port and URI scheme change.

If `mysqladmin` is not installed on the host, wait ~30s after `up -d` or run a one-off client inside the container:

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml exec mysql mysqladmin ping -h 127.0.0.1 -uflatl -pflatl
```

Or watch init until **ready for connections** appears:

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml logs -f mysql
```

From the **host** (TCP via published port 3308):

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml exec mysql mysql -h 127.0.0.1 -uflatl -pflatl -e 'SELECT 1' flatl_test
```

Credentials are for local fixtures only (`flatl` / `flatl`, database `flatl_test`).

**Auth:** current `make flvm dbmar_compile=1` links **`caching_sha2_password`** into the static client (MySQL 8 default). After changing Connector/C plugin flags, wipe `external/mariadb-connector-c/build-flatl/` and rebuild `flvm`.

Optional `mysql-init-native-auth.sql` (mounted in compose) forces `mysql_native_password` for older clients; you can remove that volume mount if you only use a current FlatL build.

## Native connection manager lifecycle smoke test

The manager has a standalone C11 smoke test that exercises two independent
manager instances and concurrent calls against invalid/stale connection IDs.
It does not require a running MariaDB server. Build and run it with the same
Connector/C configuration used by the VM:

```sh
make test-dbmar-manager-lifecycle dbmar=1 dbmar_compile=0
```

For the bundled Connector/C build, use `dbmar_compile=1`. The test links the
real `flat_dbmar_manager.c` and `flat_dbmar_runtime.c`; function-section garbage
collection discards unrelated runtime entry points that are not needed by this
smoke test. This is a lifecycle/synchronization smoke test, not a substitute for
end-to-end MariaDB query tests.


## Live native connection-manager integration test

With a MariaDB/MySQL test server already running and `FLAT_DBMAR_DSN` set:

```sh
make test-dbmar-manager-live dbmar=1 dbmar_compile=0
```

This opens two persistent connections through one manager, sets connection-local
session variables, prepares and steps a query on each connection, checks that
IDs from one manager are rejected by another manager, and verifies statement
invalidation after finalize/connection close. It uses the real Connector/C
runtime and must only be pointed at a disposable test database.
