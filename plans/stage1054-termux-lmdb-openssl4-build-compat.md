# Stage1054 — Termux LMDB and OpenSSL 4 Build Compatibility

## Goal

Fix the Termux/Android Clang build failures and remove OpenSSL 4 hostname-verification deprecation warnings without changing LMDB synchronization behavior or weakening TLS peer verification.

## Changes

1. `external/lmdb/liblmdb/mdb.c`
   - Guard the `(void)excl` unused-parameter reference with `#ifndef mdb_env_close_active`.
   - On Android builds using POSIX mutexes without robust-mutex support, LMDB defines `mdb_env_close_active(env, excl)` as a function-like macro that drops the `excl` argument. The previous unconditional reference therefore expanded into an undeclared identifier. The guarded reference preserves the warning suppression on configurations where the function parameter exists.
   - No lock, semaphore, cleanup, durability, or transaction behavior changes.

2. `src/http/flat_wss_transport.c`
   - Use `SSL_set1_dnsname()` for DNS certificate identity verification on OpenSSL 4.0+.
   - Retain `SSL_set1_host()` on earlier OpenSSL versions.
   - Preserve IP verification through `X509_VERIFY_PARAM_set1_ip_asc()` and preserve SNI for DNS names.

3. `src/tls/flat_tls.c`
   - Use OpenSSL 4's `SSL_set1_dnsname()` for DNS peer identity verification.
   - Use `X509_VERIFY_PARAM_set1_ip_asc()` for IP literals on OpenSSL 4+.
   - Retain the previous `SSL_set1_host()` path on earlier OpenSSL versions.
   - Peer verification remains enabled/disabled according to the existing context configuration; this change does not disable verification.

## Validation

- Compile `mdb.c` with Clang and `-D__ANDROID__`, `-Werror`, and pthread support: PASS.
- Compile TLS and WSS sources against installed OpenSSL 3.5.5 with deprecated-declaration warnings treated as errors: PASS.
- Compile the OpenSSL 4 conditional source branch using a temporary declaration shim for the OpenSSL 4 `SSL_set1_dnsname()` API: PASS. This validates branch syntax, not the actual Termux OpenSSL 4 headers or linker.
- Full project build and Termux `make rebuild` remain pending user validation.

## Scope exclusions

- No LMDB algorithm or synchronization changes.
- No TLS verification policy changes.
- No DBLM, FLJ1, public API, or application behavior changes.
