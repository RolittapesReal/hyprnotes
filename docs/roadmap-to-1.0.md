# Hyprnotes: roadmap to 1.0

Updated December 4, 2026. Version 0.7.0 is in development and has not been published. Scoped checks on development candidates have passed for several editing and smart-formatting workflows, and the local archive and private app/companion checks passed. System package transactions and full beta acceptance remain open. See [testing.md](testing.md) for evidence and limits.

## What 1.0 should mean

Hyprnotes should be dependable for everyday note capture, editing, search and recovery, with or without an assistant. Notes remain plain Markdown files. MCP gives an external assistant access to a selected library; built-in AI chat and hosting external clients inside Hyprnotes are outside this roadmap.

## Release sequence

| Milestone | User-visible result | Status |
| --- | --- | --- |
| 0.3.0: core experience | Consistent text scaling, compact Settings navigation, note details and clearer file renaming. | Scoped UI work completed; historical qualification limits remain in [testing.md](testing.md). |
| 0.4.0: reliable notes and MCP reading | Improve save/reopen and recovery workflows; provide assistant search and read access. | Scoped functional acceptance completed. It does not establish broad sanitizer, performance or cross-machine qualification. |
| 0.5.0: faster workflows and MCP editing | Improve capture, search and navigation; provide consent-gated assistant note edits. | Scoped functional work completed; public release and package claims are limited to the evidence in [testing.md](testing.md). |
| 0.6.0: core reliability | Make first-run setup, save/recovery failures and upgrades clearer and safer. | Scoped functional checks completed. Native host Dark-hint behavior and a real old-process-to-new-package upgrade remain unverified. |
| 0.7.0: everyday editing and beta | Add note-local Find/Replace and improve ordinary editing, activation and opt-in smart formatting. | In development. Specific automated and native checks passed; local archive and private compatibility checks passed; system package transactions, ordinary beta feedback and full acceptance remain open. |
| 1.0: stable release | Provide a supported release with documented installation and a repeatable upgrade path. | Requires the checklist below and deliberate publication of the qualified package. |

Bug fixes can ship between milestones. A new version or package rebuild is not needed for every daily commit.

## 0.7: everyday editing and beta

Prioritize capture, editing, Undo, save/reopen and crash recovery in ordinary window sizes. Find/Replace searches the current note in Visual or Source mode; replacement is literal, and Replace all is a single undo step. Library search remains available separately. Regex, cross-note replacement and bulk rewriting are outside this milestone.

The beta also includes opt-in smart formatting. It is Off by default and only acts in Visual mode after a short pause. Basic, Personalized and Explore modes use bounded structural patterns, explicit feedback and fixed rules. The learning store holds numeric preference scores and flags, not note text. See [smart-formatting.md](smart-formatting.md) for the limits and controls.

Scoped automated and native checks cover Find/Replace, editing, save/reopen and selected smart-formatting behavior, including feedback actions and preference persistence. The local package passed archive, app/companion and disposable-profile process compatibility checks. Full beta acceptance still requires ordinary-use feedback and system package transaction coverage. Accessibility and platform coverage limits are listed in [testing.md](testing.md).

Before calling the beta ready, verify system installation/upgrade/removal and collect ordinary-use feedback on the checked build. The disposable old-process-to-new-process compatibility check has passed; it is separate from a pacman transaction. Fix reproduced blockers and retain limits that the checks do not cover. Do not call scoped candidate checks full release qualification.

## Before 1.0

- No known reproducible data-loss bug or broken core save/reopen workflow remains.
- Undo, recovery and external-change handling have focused regression coverage for supported cases.
- MCP access modes are enforced, stale edits cannot overwrite newer work, and write completion/retry behavior is tested.
- Supported client versions, setup steps and unavailable-app behavior are documented.
- Installation, upgrade from a supported prior version and removal preserve user notes and settings.
- Keyboard operation, large text and compact windows remain usable.
- The appropriate release checks pass on the final source and package. Earlier failures remain visible; focused checks are not full qualification.
- Release notes, screenshots, version assertions, package contents and signing instructions match the qualified release.

The old Part A performance and memory budgets are not automatic release gates. Investigate reproducible freezes, excessive resource use and leaks that affect daily use. A small local fuzz run does not establish complete fuzz qualification or universal platform support.

## Later ideas

Keep existing plugins working. New plugin APIs, attachments, built-in AI chat, collaboration, custom sync, remote MCP hosting and additional desktop platforms are not 1.0 requirements. Delete, bulk rewrite and rename-with-link-updates also remain deferred until there is a demonstrated need and a reviewed design.

## Technical references

- [MCP architecture](https://modelcontextprotocol.io/docs/2026-07-28/learn/architecture): the host/client/server model.
- [MCP transports](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports): stdio and Streamable HTTP.
- [Official SDKs](https://modelcontextprotocol.io/docs/2026-07-28/sdk): supported implementations and maintenance tiers.
- Current integration points: [library bridges](../src/app/plugin_bridges.h), [repository](../src/core/include/hn/core/note_repository.h), [launcher IPC](../src/platform/include/hn/platform/instance_transport.h).
