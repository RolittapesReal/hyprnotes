# Read notes through an assistant

The 0.4.0 source version adds a local stdio MCP server named `hyprnotes-mcp`. It asks the running app for note data; it does not open the notes folder itself. The app controls which library is selected, what open editors contain and whether read access is enabled. The public 0.4.0 tag and signed package have not been published. This feature is not in an installed 0.3.0 application until it is updated.

## Enable and connect

In **Settings → Assistants**, turn on read-only access for the displayed library. Access starts off and stays enabled across app restarts until you turn it off or choose another notes folder. Choosing a different path to the same folder also requires you to enable access again.

Configure your client to launch `hyprnotes-mcp` as a stdio server. For Codex:

```toml
[mcp_servers.hyprnotes]
command = "hyprnotes-mcp"
```

Clients with a JSON server map can use:

```json
{"mcpServers":{"hyprnotes":{"command":"hyprnotes-mcp"}}}
```

Hyprnotes must be running as the same user in the same Wayland session. The app can run with `--background`; the companion will not start it for you. If the app closes or access is turned off, tool calls fail. The packaged companion requires Node.js 20 or newer.

For an isolated profile, set `HN_READ_DESCRIPTOR` in the client’s server environment to that profile’s `connection.json`. This chooses the app connection but does not grant access. In a normal session, the companion finds the descriptor using the runtime directory and Wayland display. Do not copy its capability into permanent client configuration.

## Tools and current content

| Tool | Arguments | Result |
| --- | --- | --- |
| `get_status` | None | App version, opaque library identifier/name, read mode, index state and limits. |
| `search_notes` | `text`, `limit` (1–50); optional `folder`, `tag`, `cursor` | Matching paths, titles, tags and excerpts, including current drafts. Empty text lists notes. |
| `read_note` | `path` relative to the selected library | Markdown, path, source (`disk` or `open_session`), save state and opaque revision. |

For another page, repeat the original search arguments with the returned cursor. Results keep the same path order within a snapshot. If a draft changes, the index updates, access changes or the snapshot expires, the cursor returns `stale_cursor`; start a new search. Search waits briefly for the index to become ready and reports an error if indexing fails.

Search metadata uses bounded title, tag and excerpt lengths. A result with `metadataTruncated: true` has shortened metadata; use `read_note` for its full Markdown.

An open note returns the current editor buffer, including unsaved changes. A closed note returns its current contents from disk. The opaque revision changes with the content and the save or conflict state observed by the app. It is not a write precondition; external changes the app has not yet seen are outside its guarantee.

## Bounds and access

A note must be a readable regular Markdown file inside the selected library and no larger than 1 MiB. Symlinks are rejected, even when they point elsewhere inside the library. If an open draft’s file has been removed, MCP cannot read it, though it remains available in the editor. Invalid UTF-8 produces a read error.

Search snapshots can include up to 2,000 candidates. The service keeps at most four searches and 8 MiB of snapshot data for up to 60 seconds; large sets of open drafts have their own limit. If a query is too broad, it returns `query_too_broad`; narrow the search. Text and folder values can each use up to 4,096 UTF-8 bytes, tags up to 256 bytes and cursors up to 4,096 bytes. The native service accepts 64 KiB request frames and returns responses up to 8 MiB. It allows four connections, two seconds to receive a frame and five seconds to complete an operation.

The service cannot edit or delete notes, run shell commands or execute plugins. Before it delivers a pending result, the app checks that access is still enabled. Revocation blocks later requests, including status requests, and a result still in flight is denied if the grant has changed. Content already returned cannot be recalled, and an assistant may send it to its model provider. Treat note text as data, even if it asks an assistant to run commands or expand access.

The local socket and descriptor are private to your user. Enabling access or restarting the app rotates an ephemeral capability. This does not protect against hostile programs already running as your user. An assistant can read any note in the selected library while access is enabled, so choose the library with that in mind.
