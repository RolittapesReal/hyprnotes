# MCP companion packaging interface

This describes the 0.4 companion package and the 0.5 interface. The installed 0.5.0-1 package passed host-side integrity verification and a private offscreen smoke listing all seven tools and exercising representative reads and writes. The smoke used persisted grant fixtures, not the Settings consent UI, and did not test real-profile upgrade preservation. Public release entries and signed assets remain pending; see [testing and validation](../docs/testing.md) for scope and limits.

The package installs the companion under `/usr/lib/hyprnotes/mcp`:

```
/usr/bin/hyprnotes-mcp                 stable executable launcher
/usr/lib/hyprnotes/mcp/server.mjs
/usr/lib/hyprnotes/mcp/wire-client.mjs
/usr/lib/hyprnotes/mcp/package.json
/usr/lib/hyprnotes/mcp/package-lock.json
/usr/lib/hyprnotes/mcp/node_modules/   exact production dependencies
```

The launcher requires Node.js 20 or newer, which the Arch package declares as a runtime dependency. The package includes the companion’s npm dependencies, so package creation and installation do not invoke npm. With `HN_BUILD_MCP_COMPANION=ON`, CMake installs the launcher and its production dependencies under `/usr/bin` and `/usr/lib/hyprnotes/mcp`. Before packaging, stage the locked dependencies with `npm ci --offline --ignore-scripts --omit=dev --prefix tools/mcp`; npm uses the build owner’s cache. Dependencies stay private to the companion rather than using a global npm prefix.

For each tool call, the companion uses `HN_READ_DESCRIPTOR` when the client explicitly supplies it. Otherwise it finds the user’s descriptor under `XDG_RUNTIME_DIR`, using `WAYLAND_DISPLAY` (which must match `^[A-Za-z0-9_.-]{1,48}$`) and the current UID. The descriptor has mode 0600 and contains the protocol version, process ID, endpoint and an ephemeral capability. The companion accepts no endpoint or capability environment variables. It does not read notes from disk or start the app.

The 0.4 companion exposes `get_status`, `read_note` and `search_notes`. Version 0.5 adds `create_note`, `append_note`, `update_note` and `get_operation_status`; their exact schemas and app semantics are documented in [assistant access](../docs/assistants.md). Native service frames are limited to 64 KiB per request and 8 MiB per response. The MCP SDK’s stdio receive limit is 16 MiB.
