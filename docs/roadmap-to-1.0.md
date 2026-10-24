# Hyprnotes: roadmap to 1.0

Updated October 24, 2026. The bounded 0.3 UI fixes and scoped live checks are complete. Version 0.3.0 release preparation is underway; the public tag and signed package are not published. The next milestone is reliable notes and MCP reading. Later milestones remain proposals. Listing an item here does not establish that it has been implemented or tested.

## What 1.0 should mean

Hyprnotes should be dependable enough to use every day, with or without an assistant. Capturing, editing, finding and reopening a note should behave predictably. Codex and other MCP clients should be able to work with the same library without fighting an open editor or silently overwriting a change.

The notes stay plain Markdown files. The app remains useful without MCP, an AI account or an internet connection. MCP lets an assistant access Hyprnotes; adding an assistant or external MCP clients inside Hyprnotes is outside this roadmap.

The 0.2.2 baseline is commit `b9e7e66588a4a7b78c1bec2a0fc905d6ca58a648`: pushed source, a verified local Arch package, and a verified system installation. The 0.3.0 UI fixes are complete in the current local checkout and passed scoped live acceptance. Release packaging and installation are still pending. A public 0.2.2 release tag/package was not published. The historical qualification limits in [testing.md](testing.md) still apply.

## Release sequence

Core-app reliability takes priority whenever it conflicts with MCP work. UI consistency, editing, storage and everyday navigation are explicit work throughout the roadmap. MCP adds another way to use those same dependable paths.

| Milestone | User-visible result | Enough to move on |
| --- | --- | --- |
| 0.3.0: core experience | Resolve the five bounded UI audit findings and verify the changed workflows. | Complete. Public tag and signed package are part of the current release preparation. |
| 0.4: reliable notes and MCP reading | Strengthen save/reopen, recovery and external-change workflows; prototype MCP, then ship assistant search/read access. | Supported editing/storage cases have focused regressions; read access respects the selected library, access modes, open drafts and index readiness. |
| 0.5: faster workflows and MCP editing | Capture, search and navigation improve; assistants can create, append to and update notes through the verified editing paths. | Common workflows are comfortable, stale writes are refused, retries do not duplicate notes, and save results are clear. |
| 0.9: beta | Someone else can install, connect and use the app without a walkthrough from us. | Feedback is triaged, release blockers are fixed, and remaining limitations are documented. |
| 1.0: stable release | A supported, documented release with a repeatable upgrade path. | The release checklist below is met and the package is published through the documented release process. |

Bug fixes can ship as patch releases between these milestones. We do not need a version bump or a package rebuild for every daily commit.

## 0.3: improve the core experience

The bounded UI/UX audit supplied the findings list for this milestone. The five findings have been addressed, and the combined behavior passed scoped live acceptance. The remaining 0.3.0 work is release preparation. The historical qualification limits still apply; see [testing.md](testing.md).

Exercise the editor through paste, lists, checklists, links, undo/redo and switching between source and visual mode. Save and reopen the resulting notes. Fix any reproducible content loss or broken editing workflow before advancing MCP work.

The implementation stayed within UI-01 through UI-05 and regressions caused by those changes. No new product feature was added to 0.3.0.

### Audit-backed work queue

These items come from the user-supplied UI/UX audit. Implementation and scoped live verification are complete in the local checkout; release preparation remains outstanding. The original screenshots 55 and 57 show the large-text mismatch and compact Settings navigation condition. Current checks and their limits are recorded in [testing.md](testing.md).

| Order | Finding | Acceptance criteria |
| --- | --- | --- |
| P1 / UI-01 | Text-size preference scales the interface inconsistently; compact Settings navigation needs attention. | Define a coherent typography scale for navigation, note rows, toolbars, status and dialogs. Derive their layout space from font metrics rather than enlarging glyphs inside fixed boxes. Verify the supported text-size range, theme-default reset, normal Settings geometry and the supported minimum size. At 32 px, text and controls stay readable, and every Settings page remains reachable by mouse and keyboard. Use adaptive navigation where necessary; do not solve overflow by reducing the chosen text size or removing pages. |
| P2 / UI-02 | Organizer/sticky destination labels and action grouping differ. | Use consistent wording for opening a sticky and moving a note into Organizer. Separate editing controls from window-transfer actions. Clarify the workspace chip independently: “Here” means the current workspace, not Organizer. Preserve its pinning behavior. |
| P2 / UI-03 | Compact views lose identifying title and tag detail. | Keep enough active-note identity visible and provide full-title/tag disclosure through keyboard and accessibility paths as well as pointer interaction. Existing title tooltips and accessible note-list text are a starting point; check actual discoverability and full tag access. Screenshot 47 demonstrates truncation, not a proven minimum-size defect. |
| P2 / UI-04 | Rename does not explain filename versus displayed note title. | Explain whether the action changes the Markdown filename, its first heading, or both; make the dialog match the implemented behavior. Use a specific confirmation label such as “Rename file”. Check the result after confirmation, cancellation and link-update choices. The audit did not verify post-confirmation behavior. |
| P3 / UI-05 | Formatting density and hierarchy differ between Organizer and stickies. | Use shared sizing and grouping rules while preserving compact desktop use. Coordinate with UI-01 and UI-02 so controls are not redesigned twice. Verify focus, toolbar visibility and editor layout after toggling. |

The scaling work must handle typography and geometry together. Simply multiplying every fixed pixel value can make minimum-size windows unusable. Reference screenshots and focused layout checks should cover both the normal appearance and large text; a test that keeps rows within a viewport does not establish that every tab is comfortably reachable.

Preserve the audit's observed strengths: selection and saved-state cues, no-results recovery, Markdown/tag presentation, and plugin trust/network-consent messaging. Unicode rendering and the tested alternate theme/reduced-motion state are bounded observations, not proof of RTL editing, all-theme contrast or animation correctness.

The audit left read-only error recovery, first-run setup, local plugin installation, panel docks, find/replace and link/tag completion unverified. Add checks when those surfaces are changed or before the relevant milestone closes. Ambiguous focus reporting does not establish a keyboard trap or complete keyboard accessibility, and the empty automated-detector result is not native Qt/C++ coverage.

## 0.4: reliable notes and MCP reading

### Strengthen editing and storage

Follow the 0.3 findings through the full note lifecycle. Cover Markdown save/reopen behavior, paste, nested lists, checklists, links, undo/redo and source/visual switching with focused regressions where behavior can break. Preserve formatting and content through repeated edits rather than checking only the first render.

Exercise autosave, recovery after interruption, external-file changes and conflict choices. The user should understand which version is saved, which changes remain local and what each recovery action does. Important storage failures block assistant writes as well as the stable release.

### Prototype the MCP integration

Alongside that core work, make a short compatibility prototype using a disposable notes library. Its purpose is to answer three questions before building settings pages or a large tool catalog:

1. Can the installed primary client launch a local MCP process, discover a small tool and receive a useful result?
2. Can that process reach the running Hyprnotes instance without introducing a second note writer?
3. Which implementation is simplest to package and maintain alongside the C++/Qt app?

Before fixing the read response format, define what its revision token covers: the open buffer, external disk changes, and invalidation after an app restart or library change. The current repository's `baseRevision` argument is not a caller-supplied compare-and-swap precondition, so exposing it directly would not establish the stale-write protection we need. The prototype should establish the contract; the editing milestone implements and tests its enforcement.

My proposed starting architecture is a small MCP companion speaking standard **stdio** to the assistant and a private, typed local interface to Hyprnotes. The app owns note access. The existing launcher IPC accepts only a few short commands; it is not already a note-service API. Keep its compatibility intact while designing the new interface.

A companion using an official SDK avoids owning the entire MCP protocol implementation. It also adds a packaging decision. Compare a suitable SDK-backed companion with a native Qt implementation during the prototype; record the choice, supported protocol revisions and dependencies before committing to it. Do not assume the newest SDK automatically matches every installed client.

Use Codex as the proposed first client. Check a second independent MCP client or the MCP Inspector before calling the integration generally compatible. List the actual tested client versions in the docs.

For the first MCP release, require Hyprnotes to be running, including its existing background mode. If it is unavailable, return a clear connection error. Automatically starting the app, fully headless service operation and multi-machine access can be considered later rather than silently becoming prerequisites.

### Ship useful MCP read access

Start with a small surface:

| Proposed tool | Purpose |
| --- | --- |
| `get_status` | Report the library, access mode, app version and index readiness. |
| `search_notes` | Find notes with bounded, paginated results and useful excerpts. |
| `read_note` | Return current Markdown, a library-relative path and an opaque revision token. |
| `list_folders` / `list_tags` | Help the assistant narrow a search. |

Use the current library-relative paths as identifiers initially. A new global note-ID system is not needed just to ship MCP.

Read open notes through their sessions so the response includes unsaved edits. Disk reads and search-index results must not be presented as equally current when they are not. Return an explicit indexing/unavailable state where needed; an index failure must not look like an empty library.

Access starts disabled. The user explicitly enables access to a particular configured library. Read-only mode must reject mutation requests in the service itself. Notes are data: their contents must not be interpreted as instructions to execute commands or expand access.

Library containment, symlink handling and local-interface access checks belong in this first read milestone. Enforce the grant in Hyprnotes as well as the companion, without trusting a client's advertised name as proof of identity. Disabling access or changing the library must invalidate existing grants and stop subsequent requests; define the treatment of requests already in progress. Revocation cannot take back note contents already returned to a client.

The first demonstration should be ordinary: ask an assistant to find project notes, read the relevant ones and summarize them in the conversation. Verify that the results include a note currently being edited.

## 0.5: faster workflows and MCP editing

### Improve capture, search and navigation

Make quick capture, search results, filters, note switching and sticky-to-organizer transfers comfortable for daily use. Check keyboard routes and focus after each action, including empty results and failed operations. Address confusing labels and unnecessary steps identified during actual use.

### Add trustworthy assistant edits

Add `create_note`, `append_note` and `update_note` after the read path is useful and the underlying editing/storage behavior is ready. Writing is a separate opt-in mode. Avoid a confirmation popup for every ordinary edit; the access mode and normal client approvals should make the policy understandable.

For existing notes, writes carry the revision returned by a read. If the user or another program changed the note, reject the stale write and let the assistant reread. The comparison and application must be one operation owned by the app, not a check followed by an unrelated filesystem write.

Open-note changes should use the normal editor transaction, undo and autosave paths. Closed-note changes should use the repository's atomic save and conflict handling. The existing plugin/library bridges offer useful behavior to reuse, but their synchronous calls and limits need review before treating them as a ready-made MCP API.

Give mutating operations an idempotency mechanism. A disconnected client must not create two copies when it retries a request whose completion it did not receive. Define how long operation results remain available and what a retry after an app restart means. An ambiguous result should stay ambiguous rather than inviting an automatic replay.

Report whether a change was applied, saved, refused or failed. Do not report a disk save merely because an editor buffer changed. Keep enough operation metadata to diagnose failures, with bounded retention and no full note contents logged by default.

Keep the access boundaries established in 0.4. Do not expose arbitrary filesystem operations, shell commands, plugin installation or arbitrary plugin-command execution. Enabling MCP gives the chosen assistant access to note contents; a local server cannot control what that assistant subsequently sends to its model provider.

Delete, bulk rewrite and rename-with-link-updates remain deferred until there is a demonstrated need and a separately reviewed design.

### Check complete workflows

Pick a few workflows and use them repeatedly:

- Capture an idea quickly, edit it in a sticky, then continue in the organizer.
- Find notes about a project and create a summary note with links to its sources.
- Turn a meeting note into a checklist, then edit it manually and undo an assistant change.
- Change a file through another editor or sync tool and handle the conflict without losing either version.

Fix awkward steps found in those workflows: search and filter behavior, focus, keyboard access, note switching, small windows, large text and clear error messages. Choose improvements from observed friction instead of adding an unrelated feature list.

Keep existing plugins working. New plugin APIs, attachments, built-in AI chat, collaboration, custom sync, remote MCP hosting and additional desktop platforms are later ideas, not 1.0 requirements.

## Beta and the 1.0 checklist

Freeze new features at 0.9. Improve first-run setup, onboarding, useful error messages and the installation/upgrade instructions. Ask a few people to install the supported Arch/Hyprland package and use ordinary note-taking workflows without our help. Include users who do not enable MCP, and ask those who do to try the documented assistant connection. Use a short feedback period; extend it for unresolved blockers, not for an arbitrary test-duration target.

Before 1.0:

- No known reproducible data-loss bug or broken core save/reopen workflow remains.
- Undo, recovery and external-change handling have focused regression coverage for the cases we support.
- MCP access modes are enforced, stale edits cannot overwrite newer work, and write completion/retry behavior is tested.
- The supported client matrix, setup steps and unavailable-app behavior are documented.
- Installation, upgrade from the supported prior version and removal preserve user notes and settings.
- Keyboard operation, large text and compact windows remain usable.
- The appropriate release regression suite and checks affected by the final changes pass. Earlier failures remain visible; focused checks are not called full qualification.
- Release notes, screenshots, version assertions, package contents and signing instructions match the actual release. Publish the signed package and tag deliberately.

The original Part A performance and memory budgets do not return as automatic release gates. Investigate reproducible freezes, excessive resource use and leaks that affect daily use. Do not claim universal platform support or complete fuzz qualification from a small local run.

## How we work each day

The starting board is:

| State | Item | Evidence or next result |
| --- | --- | --- |
| Done | 0.3.0 bounded UI changes and scoped live acceptance | UI-01 through UI-05 complete. Historical qualification limits remain documented. |
| Done | 0.3.0 local release | Version, package checks and system installation verified. The public tag and signed package are not published. |
| Next | 0.4 reliable notes and MCP reading | Strengthen editing, save/reopen, recovery and external-change handling; prototype bounded assistant search/read access. |
| Later | Faster workflows and safe assistant edits; beta | Move one outcome into active work at a time. |

Keep at most three active items: one outcome being built, the next outcome, and one blocker if there is one. Each item states the user problem, the expected behavior and how we will check it. Optional ideas go into Later rather than growing the current milestone.

At the start of a session, briefly use the installed app and review the last result. Then finish one meaningful unit, run the checks relevant to that change, review it and commit it. Push completed work when authorized. Record the result and the next item in a short progress log. Do not install an unfinished build over the daily-use app.

Review the roadmap weekly: what improved, what still blocks the next milestone, and what we should drop. Update docs alongside changed behavior. Prepare versioned packages at coherent checkpoints rather than spending every session on release bookkeeping.

After 0.3.0 release preparation, continue the editing/save/reopen and recovery work in 0.4, alongside the bounded MCP reading prototype. These are ordered outcomes, not promises that each takes exactly one day. A serious editing or storage issue takes precedence over the prototype. If the prototype exposes a packaging or lifecycle problem, revise the estimate before building around it.

## Decisions still to make

The MCP direction is agreed: assistants access Hyprnotes. The architecture, initial running-app requirement, first client and milestone numbering above are my recommendations, not decisions already approved by the user. The next implementation design should settle the companion language, local service interface, access configuration and revision/operation contracts.

There is no credible 1.0 completion date yet. Estimate the remaining work after the first working MCP slice and a few sessions of actual use.

## Technical references

- [MCP architecture](https://modelcontextprotocol.io/docs/2026-07-28/learn/architecture): the host/client/server model.
- [MCP transports](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports): stdio for client-launched local processes and Streamable HTTP as a separate transport.
- [Official SDKs](https://modelcontextprotocol.io/docs/2026-07-28/sdk): supported implementations and their maintenance tiers. The page checked for this draft does not list C++.
- Current app integration points: [library bridges](../src/app/plugin_bridges.h), [repository](../src/core/include/hn/core/note_repository.h), [launcher IPC](../src/platform/include/hn/platform/instance_transport.h).
