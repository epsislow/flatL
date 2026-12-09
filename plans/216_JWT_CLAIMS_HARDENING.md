# 216 — JWT Registered Claims Validation Hardening

## Stage 789 — strict registered-claim and verification-policy validation

### Scope

Harden the platform-neutral JWT verification path in `src/lib/mod_jwt.c` without changing the public API or cryptographic provider boundary.

- `exp`, `nbf` and `iat`, when present, must be finite, representable NUMBER values in Unix seconds.
- `exp` rejects at `now >= exp + leeway`.
- `nbf` rejects while `now + leeway < nbf`.
- `iat` rejects when `iat > now + leeway`; it is not a token-age limit.
- `leeway` must be a NUMBER in the inclusive range `0..86400`.
- Present `iss` and `sub` claims must be STRING values; configured `issuer` and `subject` options must be STRING values and match exactly.
- `aud` must be a non-empty STRING or a non-empty LIST containing only non-empty STRING values. This is enforced both with and without an `audience` policy.
- `require`, when supplied, must be a LIST of non-empty claim-name strings. An empty list is valid and requires no claims.

### Stage 789 implementation

- Reject empty-string `aud` values and empty-string members in audience lists, including when `audience` is configured.
- Preserve validation of list shape and all members rather than accepting a matching member while ignoring malformed members.
- Expand registered-claim tests for malformed `nbf`, `iat`, `iss` and `sub`; `exp` and `iat` leeway; maximum leeway; invalid policy option types; empty `aud` variants; and `require` edge cases.
- Update `doc_src/natives/jwt.md` with the exact non-empty audience rules.

### Focused validation

- `make tools run_tests jwt=1 -j2`
- `bin/run_tests jwt -v -e`
- `bin/run_tests jwt --flatl -v -e`

Do not run the full test suite as part of this stage. HMAC work is a later stage and must not begin until Stage 789 is delivered and verified.
