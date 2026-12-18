# MariaDB Connector/C (stripped vendor drop)

Upstream: MariaDB Connector/C **3.4.3** (LGPL-2.1+).  
Source tree copied from the official release; `benchmark/`, `unittest/`, and CMake build dirs are omitted from git where possible.

FlatL builds the static client with CMake into `build-flatl/` (gitignored):

```bash
cmake -S . -B build-flatl -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=OFF -DWITH_SSL=OPENSSL -DWITH_CURL=OFF -DWITH_UNIT_TESTS=OFF \
  -DCLIENT_PLUGIN_CACHING_SHA2_PASSWORD=STATIC \
  -DCLIENT_PLUGIN_SHA256_PASSWORD=STATIC
cmake --build build-flatl --target mariadbclient
```

`make flvm dbmar=1 dbmar_compile=1` runs this automatically when `build-flatl/libmariadb/libmariadbclient.a` is missing.

License: see `COPYING.LIB` in this directory.