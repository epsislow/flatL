# DBMAR integration fixtures (local Docker)

Requires Docker and `docker compose`. FlatL tests use **`FLAT_DBMAR_DSN`** (not committed in `program.fl`).

## MariaDB (port 3307)

```bash
docker compose -f test/dbmar/docker-compose-mariadb.yml up -d
export FLAT_DBMAR_DSN='mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4'
make flvm dbmar=1 flc dbmar=1
bin/run_tests dbmar_mariadb
```

Suite **`dbmar_mariadb`** / **`dbmar_mysql`**: connect/ping, CRUD, `affectedRows`/`lastInsertId`, row metadata (`row`/`rowObj`), UNIQUE error, invalid DSN (`dbmar.open.dsn`).

## MySQL 8 (port 3308)

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml up -d
export FLAT_DBMAR_DSN='mysql://flatl:flatl@127.0.0.1:3308/flatl_test?charset=utf8mb4'
make flvm dbmar=1 flc dbmar=1
bin/run_tests dbmar_mysql
```

Credentials are for local fixtures only (`flatl` / `flatl`, database `flatl_test`).