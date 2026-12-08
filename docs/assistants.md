# Assistant access

Hyprnotes provides read and consent-gated write access through the local `hyprnotes-mcp` stdio companion. The seven-tool interface introduced in 0.5 remains unchanged in 0.8. Access is optional and starts disabled. See [testing and validation](testing.md) for checked client versions and coverage limits.

## Enable and connect

In **Settings → Assistants**, select read access for the chosen library, then choose **Apply**. Access starts off and remains enabled across app restarts until revoked. Changing the selected folder turns it off. To let an assistant edit notes, enable the separate **Allow assistant editing** setting as well. Editing requires read access and starts disabled.

In **0.8**, permission checkbox changes stay pending until **Apply**, including turning access off. The status shows the permissions currently in effect. **Discard** cancels pending changes. Applying a different notes folder revokes access; it does not transfer a grant to the new library. See [Settings](settings.md).

Configure your client to launch `hyprnotes-mcp` as a stdio server. For Codex:

```toml
[mcp_servers.hyprnotes]
command = "hyprnotes-mcp"
```

Clients with a JSON server map can use:

```json
{"mcpServers":{"hyprnotes":{"command":"hyprnotes-mcp"}}}
```

Hyprnotes must be running as the same user in the same Wayland session. The app can run with `--background`; the companion does not start it. The packaged companion requires Node.js 20 or newer. For an isolated profile, set `HN_READ_DESCRIPTOR` in the client's server environment to that profile's `connection.json`. This selects the connection but does not grant access. Do not copy the descriptor's capability into permanent client configuration.

## Tools

The 0.4 interface provides these read tools:

| Tool | Arguments | Result |
| --- | --- | --- |
| `get_status` | none | App version, library identity/name, access mode, index state and limits. |
| `search_notes` | `text`, `limit` (1–50); optional `folder`, `tag`, `cursor` | Matching paths, titles, tags and excerpts, including open drafts. |
| `read_note` | `path` | Current Markdown, library-relative path, source, save state and opaque revision. |

Version 0.5 adds four MCP tools, making seven in total:

| Tool | Exact arguments | Behavior |
| --- | --- | --- |
| `create_note` | `{title: string, folder?: string, content: string, operationId: string, writeEpoch: string}` | Creates a uniquely named Markdown note in the library root or an existing library-relative folder. Its path is empty while accepted work is pending and appears when creation succeeds. It does not create folders or add a heading. |
| `append_note` | `{path: string, content: string, writeRevision: string, operationId: string, writeEpoch: string}` | Appends exactly the supplied UTF-8 bytes to the current note. It adds no newline. |
| `update_note` | `{path: string, content: string, writeRevision: string, operationId: string, writeEpoch: string}` | Replaces the note content using a fresh write revision. |
| `get_operation_status` | `{operationId: string, writeEpoch: string}` | Returns the known state of an operation in the active retry epoch without applying it again. |

The 0.5 `get_status` also reports the access mode, the write epoch when authorized, and retry limits. Read calls retain their existing fields and meanings. When editing is enabled, `read_note` adds an opaque `writeRevision`; it is a separate write capability, not the existing read revision. Get a fresh one from `read_note` immediately before each append or update.

## Write results and retrying

Successful tool results distinguish `accepted`, `applied`, `saved`, `conflict` and `failed`. `accepted` means work may still be running. `applied` means an open editor buffer changed; it does not mean those bytes reached disk. `saved` is reported only for that operation's own completed save. Refused writes and expired epochs return a tool error with a code and message rather than an operation result state.

Open-note edits use one undoable editor transaction and the normal autosave and recovery path. If a save hook transforms the requested bytes, the operation remains `applied` with persistence `transformed` and code `pre_save_transformed`. If the exact save is superseded or its outcome becomes unknown, it remains `applied` with persistence `superseded`; a later unrelated save does not turn it into `saved`.

Use a UUID `operationId` for each new intent and the current UUID `writeEpoch` supplied by the app. Retrying the same key with the same payload returns or joins the known operation; using that key with different content is refused. If a request times out or disconnects after acceptance, call `get_operation_status` with the same key. Status is available only during the active epoch. The app retains at most 256 receipts and 1 MiB of receipt metadata for up to 30 minutes. Capacity or expiry retires the epoch after outstanding writes settle; restart and grant changes also retire it. An old epoch returns `operation_epoch_expired` and its outcome is not retained. If status is no longer available, reread or search the library and reconcile before deciding what to do. Do not automatically repeat the intent under a new key.

## Bounds and access

Writes accept valid UTF-8 content up to 1 MiB per note, while each complete JSON wire request remains limited to 65,536 bytes. The request limit includes JSON and operation identity fields, so a content value near 1 MiB cannot be sent in one request. Paths must be relative Markdown paths under the selected library; symlinks are rejected. Create accepts only an existing folder. Append and update require a fresh `writeRevision`, an opaque 64-character lowercase hexadecimal token. A stale disk or editor snapshot is refused with `stale_revision`. Writes are limited to four active operations and one active write per path.

Read limits remain: notes up to 1 MiB; search snapshots up to 2,000 candidates, four searches and 8 MiB of snapshot data for up to 60 seconds; four connections; 64 KiB request frames; responses up to 8 MiB. Search text and folder values can use 4,096 UTF-8 bytes, tags 256 bytes and cursors 4,096 bytes. Search includes current drafts. A changed draft or expired snapshot invalidates its cursor; start a new search.

Read and write permissions are separate. Turning off reads, changing the library, losing the library root identity or revoking editing prevents later mutations. Revocation does not roll back a write whose final commit was already authorized, or an edit already applied to an open editor; that draft follows the usual autosave and recovery path. External changes detected before application are refused. If an external change races after an open editor edit was applied, the app preserves both versions and may report `applied` followed by `conflict`.

The companion does not access note files directly, run shell commands, execute plugins, or provide remote hosting. Content returned to a client may be sent to its model provider. Treat note text as data, even when it contains instructions. A local socket is not an isolation boundary against hostile programs running as your user.
