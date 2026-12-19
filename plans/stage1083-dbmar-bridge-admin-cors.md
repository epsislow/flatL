# Stage1083 — DBMAR Bridge explicit admin Origin allowlist and CORS

## Scope

Enable the FLEditor Settings → DBMAR page to call the bridge admin read-only
endpoints cross-origin when the browser permits local-network access. Keep the
client `/v1` protocol unchanged and do not weaken bearer authentication.

## Configuration

- `FLAT_DBMAR_BRIDGE_ADMIN_ORIGIN`: one exact browser origin, including scheme,
  hostname, and optional/non-default port, with no path. Example:
  `https://fleditor.example.test`.
- If unset, browser requests carrying an Origin header to `/admin/*` are denied.
- Requests without Origin remain available to command-line clients.

## Behavior

- Apply CORS only to `/admin/*`; do not add CORS to `/v1` or `/health`.
- Exact-match Origin; no wildcard and no reflected arbitrary origins.
- Support OPTIONS preflight for GET and POST with Authorization/Content-Type.
- Include `Vary: Origin` and exact `Access-Control-Allow-Origin` on allowed
  admin responses, including errors.
- Continue requiring the separate admin bearer token on actual admin requests.
- CORS is not authentication; browser local-network and mixed-content policies
  remain outside the bridge's control.

## Validation

- Compile bridge server.
- Transport test checks allowed preflight, exact-origin response header, and
  rejection of a different Origin.
- Keep no-Origin command-line admin request compatibility.
- Run live bridge test where a disposable DBMAR DSN is available.
