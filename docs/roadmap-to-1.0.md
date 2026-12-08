# Hyprnotes: roadmap to 1.0

Updated December 8, 2026. The 0.8 UI/functionality acceptance scope is complete, and release preparation is underway. That closes the interface overhaul; package publication and the broader 1.0 support commitments remain separate. [Testing notes](testing.md) record the evidence and limits.

## What 1.0 should mean

Hyprnotes should be dependable for everyday capture, editing, search and recovery, with or without an assistant. Notes remain plain Markdown files. MCP gives an external assistant access to a selected library. Built-in AI chat, remote MCP hosting and running external clients inside Hyprnotes are outside this roadmap.

## Milestones

| Milestone | Result | Current position |
| --- | --- | --- |
| 0.3: core experience | App-wide text scaling, compact Settings navigation, note details and clearer file renaming. | Scoped UI work completed. |
| 0.4: MCP reading | Opt-in assistant search and reads, draft-aware results and revocation. | Scoped functional acceptance completed. |
| 0.5: MCP editing and faster workflows | Separate editing consent, stale-write protection, operation status and search-error recovery. | Scoped functional work completed. |
| 0.6: core reliability | Correctable setup errors, clearer recovery and save feedback, and preserved conflict copies. | Scoped functional checks completed. |
| 0.7: everyday editing | Note-local Find/Replace, sticky-to-Organizer search and opt-in smart formatting with local preferences and fixed rules. | Source milestone completed; its recorded package/process checks keep their original limits. |
| 0.8: consistent interface | Responsive Organizer, Settings and sticky editor; shared typography, menus, controls, custom colours and motion; explicit Apply/Discard. | Agreed UI/functionality acceptance complete. Release preparation remains separate. |
| 1.0: supported release | Documented installation, a repeatable upgrade path and dependable daily use. | Requires the checks below and deliberate publication of the qualified package. |

## Next work

Use the 0.8 interface for ordinary note-taking and fix reproduced problems. Prioritize capture, Undo, save/reopen, recovery and awkward workflows found in daily use. Keep the UI acceptance decision closed unless a concrete regression affects it; another broad redesign is not the next milestone.

Package installation, upgrade from a supported earlier version and removal need explicit preservation checks. Disposable old-process-to-new-process compatibility tests are useful evidence, but do not establish a pacman transaction. Collect feedback on different hardware and document which environments are supported before calling 1.0 ready.

Bug fixes can ship between milestones. A daily commit does not require a new version or package release.

## Before 1.0

- No known reproducible data-loss bug or broken core save/reopen workflow remains.
- Undo, recovery and external-change handling have focused regressions for supported cases.
- MCP permissions, stale-edit refusal and write completion/retry behavior are enforced and tested.
- Supported clients, setup steps and unavailable-app behavior are documented.
- Installation, upgrade and removal preserve notes and preferences.
- Keyboard operation, large text and compact windows remain usable.
- The appropriate checks pass on the final source and package; earlier failed or limited runs retain their original status.
- Release notes, screenshots, versions, package contents and signing instructions describe the build being published.

The original Part A performance and memory budgets are not automatic release gates. Investigate reproducible freezes, excessive resource use and leaks that affect daily work. A small fuzz run does not establish complete fuzz qualification or universal platform support.

## Later ideas

Keep existing plugins working. Additional plugin APIs, attachments, built-in AI chat, collaboration, custom sync, remote MCP hosting and other desktop platforms are not 1.0 requirements. Delete, bulk rewrite and rename-with-link-updates remain deferred until there is a demonstrated need and a reviewed design.

## Technical references

- [MCP architecture](https://modelcontextprotocol.io/docs/2026-07-28/learn/architecture): the host/client/server model.
- [MCP transports](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports): stdio and Streamable HTTP.
- [Official SDKs](https://modelcontextprotocol.io/docs/2026-07-28/sdk): supported implementations and maintenance tiers.
- In a source checkout, start with `src/app/plugin_bridges.h`, `src/core/include/hn/core/note_repository.h` and `src/platform/include/hn/platform/instance_transport.h` for the library and launcher integration points.
