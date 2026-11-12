# Hyprnotes: roadmap to 1.0

Updated November 12, 2026. Hyprnotes 0.5.0-1 is installed and verified locally. Its app hash, all 1,133 package files and private offscreen app/companion smoke passed. The 0.5.0 commit is on `main` and tag `v0.5.0` is pushed; the GitHub release entry and signed assets remain pending. Real-profile upgrade preservation and Settings UI consent were not tested; see [testing.md](testing.md) for scope and limits.

## What 1.0 should mean

Hyprnotes should be dependable enough to use every day, with or without an assistant. Capturing, editing, finding and reopening a note should behave predictably. Codex and other MCP clients should be able to work with the same library without fighting an open editor or silently overwriting a change.

Notes remain plain Markdown files. Hyprnotes should remain useful without MCP, an AI account or an internet connection. MCP gives an external assistant access to notes; built-in AI chat and hosting external clients inside Hyprnotes are outside this roadmap.

The 0.2.2 baseline is commit `b9e7e66588a4a7b78c1bec2a0fc905d6ca58a648`: pushed source, a verified local Arch package, and a verified system installation. The 0.3.0 UI fixes passed scoped live acceptance. Earlier local package and installation records describe that 0.3.0 state; they are not evidence of a 0.4.0 package. The historical qualification limits in [testing.md](testing.md) still apply.

## Release sequence

Core-app reliability takes priority whenever it conflicts with MCP work. UI consistency, editing, storage and everyday navigation remain part of each milestone. MCP should use those same dependable paths.

| Milestone | User-visible result | Enough to move on |
| --- | --- | --- |
| 0.3.0: core experience | Resolve the five bounded UI audit findings and verify the changed workflows. | Complete in source and local installation. Git tag is pushed; GitHub release entry and signed assets remain pending. |
| 0.4: reliable notes and MCP reading | Improve save/reopen, recovery and external-change workflows; provide assistant search and read access. | Scoped functional acceptance and app-backed MCP integration passed. Git tag is pushed; GitHub release entry and signed assets remain pending. |
| 0.5.0: faster workflows and MCP editing | Improve capture, search and navigation; provide consent-gated assistant create, append and update operations. | Installed package and scoped functional acceptance are verified locally. Public release entries and signed assets remain pending. |
| 0.6: core reliability | Make first-run setup, save/recovery failures and upgrades clearer and safer. | Scoped functional checks passed, including native setup/recovery workflows and a matching-source forced-Dark probe. The local 0.6.0-1 package passed archive and private app/companion checks. Commit and publication remain pending; actual process upgrades and native host Dark-hint behavior remain unverified. |
| 0.9: beta | Someone else can install, connect and use the app without a walkthrough from us. | Feedback is triaged, release blockers are fixed, and remaining limitations are documented. |
| 1.0: stable release | A supported, documented release with a repeatable upgrade path. | The release checklist below is met and the package is published through the documented release process. |

Bug fixes can ship as patch releases between these milestones. We do not need a version bump or a package rebuild for every daily commit.

## 0.3: improve the core experience

The bounded UI/UX audit supplied the findings list for this milestone. The five findings have been addressed, and the combined behavior passed scoped live acceptance. The local release is packaged and installed; public publication remains outstanding. The historical qualification limits still apply; see [testing.md](testing.md).

### The 0.3 UI work

The 0.3 changes addressed five findings from a UI/UX audit. Implementation, scoped live verification and local package installation are complete; public publication remains outstanding. The original screenshots 55 and 57 show the large-text mismatch and compact Settings navigation condition. Checks and their limits are recorded in [testing.md](testing.md).

| Order | Finding | Result |
| --- | --- | --- |
| P1 / UI-01 | Text-size preference scales the interface inconsistently; compact Settings navigation needs attention. | Text and controls scale together. At 32 px, each Settings page remains reachable by mouse and keyboard; narrow windows use a page selector. |
| P2 / UI-02 | Organizer/sticky destination labels and action grouping differ. | Transfer actions and editing controls are distinct, and the workspace chip's “Here” label refers to the current workspace. |
| P2 / UI-03 | Compact views lose identifying title and tag detail. | **Note details…** exposes the full title, path and tags from the note menu; the menu is keyboard reachable in a sticky. |
| P2 / UI-04 | Rename does not explain filename versus displayed note title. | **Rename file** changes the filename and leaves the note heading unchanged. |
| P3 / UI-05 | Formatting density and hierarchy differ between Organizer and stickies. | Controls use a consistent scale and remain usable in compact layouts. |

The 0.3 checks covered normal and large text, compact Settings navigation, themes and reduced motion. They were scoped UI checks, not proof of usability at every display size or across every desktop environment.

Preserve the audit's observed strengths: selection and saved-state cues, no-results recovery, Markdown/tag presentation, and plugin trust/network-consent messaging. Unicode rendering and the tested alternate theme/reduced-motion state are bounded observations, not proof of RTL editing, all-theme contrast or animation correctness.

The audit left read-only error recovery, first-run setup, local plugin installation, panel docks, find/replace and link/tag completion unverified. Add checks when those surfaces are changed or before the relevant milestone closes. Ambiguous focus reporting does not establish a keyboard trap or complete keyboard accessibility, and the empty automated-detector result is not native Qt/C++ coverage.

## 0.4: reliable notes and MCP reading

Scoped functional acceptance for this milestone completed on November 1, 2026. It covered editing and save/reopen, recovery preservation, changed Settings workflows, assistant grant and revocation, saved and draft reads, paginated search, and closed-file index updates. See [testing.md](testing.md) for the tested client versions and the limits of that acceptance. The 0.4.0 Git tag is pushed; its GitHub release entry and signed assets remain pending. The 0.5 implementation and scoped acceptance are complete; its local package is installed and verified.

### Editing and storage

The acceptance covered the note lifecycle, including Markdown save/reopen, editing, recovery and the changed Settings flows. Broader sanitizer, performance and cross-machine qualification remains separate; earlier failures remain documented in [testing.md](testing.md).

Important storage failures block assistant writes as well as a stable release.

### Read-only MCP access

The 0.4 work established a local MCP companion and app-owned read service. The compatibility checks used a disposable notes library. The prototype checked three things:

1. Whether supported clients can launch the local MCP process, discover its tools and receive results.
2. Whether the process can reach the running Hyprnotes instance while the app remains responsible for note access.
3. Whether an SDK-backed companion is practical to package alongside the C++/Qt app.

The read response includes an opaque revision token for the content and state observed by the app. It is not a write precondition; external changes the app has not observed are outside its guarantee. Assistant writes need a separate stale-write contract, described under 0.5.

The companion speaks standard **stdio** to the client and uses a private local interface to reach the running app. Hyprnotes owns library selection, access grants and note reads. The existing launcher IPC remains separate from the note-service interface.

The companion was checked with an official SDK client, an independently encoded Python client and Codex CLI 0.160.1. It uses the SDK adapter; a native Qt implementation had no demonstrated compatibility benefit. The experiment dependency tree was about 25 MiB including test dependencies, plus the Node runtime. Product-only size was not measured. Tested versions, protocol results and limits are recorded in [testing.md](testing.md).

These checks establish compatibility only for the listed clients and versions. They do not establish compatibility with every MCP client or Node runtime.

The companion requires Hyprnotes to be running, including in its existing background mode. It returns a connection error when the app is unavailable. Automatic app startup, fully headless operation and multi-machine access remain out of scope.

### Ship useful MCP read access

The current read surface is intentionally small:

| Tool | Purpose |
| --- | --- |
| `get_status` | Report the library, access mode, app version and index readiness. |
| `search_notes` | Find notes with bounded, paginated results and useful excerpts. |
| `read_note` | Return current Markdown, a library-relative path and an opaque revision token. |
| Later: `list_folders` / `list_tags` | Optional discovery tools after search/read acceptance; outside 0.4. |

Use the current library-relative paths as identifiers initially. A new global note-ID system is not needed just to ship MCP.

Read open notes through their sessions so the response includes unsaved edits. Disk reads and search-index results must not be presented as equally current when they are not. Return an explicit indexing/unavailable state where needed; an index failure must not look like an empty library.

Access starts disabled. The user enables read-only access to the selected library. The grant persists across app restarts until revoked; selecting another library requires a new grant. The service has no mutation tools. Treat note contents as data, not as instructions to run commands or expand access.

The app enforces the grant as well as the companion. Reads stay within the selected library and reject symlinks. Revocation or a library change blocks later requests; it cannot recall content already returned to a client. The local interface is not an isolation boundary against hostile programs running as the same user.

Search includes current drafts, and reading an open note returns its editor buffer. This behavior was included in the scoped acceptance.

## 0.5: faster workflows and MCP editing

### Improve capture, search and navigation

Make quick capture, search results, filters, note switching and sticky-to-organizer transfers comfortable for daily use. Check keyboard routes and focus after each action, including empty results and failed operations. Address confusing labels and unnecessary steps identified during actual use.

### Assistant editing

The app-side facade for `create_note`, `append_note` and `update_note` is implemented. Writing uses a separate opt-in mode. There is no confirmation popup for every ordinary edit; the access mode and client approvals make the policy understandable.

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

## 0.6: core reliability

Setup now rejects a notes path that names a file or sits beneath one, and keeps the dialog open for correction. Close, Escape and empty input validate the default folder too. Relative choices are saved as absolute paths so reopening the app keeps the same library. A themed bordered panel groups the form and its action footer, including when the window is tiled across a large screen. Large-text errors wrap and remain reachable by scrolling. Full folder paths are available through tooltips and accessibility descriptions, and the Organizer navigation width follows text scaling. New directories and ordinary Close-to-default behaviour remain supported.

If a missing note cannot be restored, the app explains that its draft remains in recovery. The failure leaves the draft and any blocking file untouched. Compatibility tests load archived 0.5 settings and assistant grants, preserve note bytes and view state, and verify that revoking access survives restart.

The pinned November 8 candidate passed scoped native setup, persistence, recovery and save/conflict checks. The depth follow-up passed native Light setup, large-text navigation and save/reopen checks. A separate matching-source Wayland probe passed forced-Dark rendering at 14 and 32 px; native host Dark-hint behavior was not verified. Scoped automated checks pass, completing the bounded functional work. An actual old-process-to-new-process upgrade remains unverified. See [testing.md](testing.md) for the executed checks and their limits. The local 0.6.0-1 package passed 54 archive checks and a private app/companion smoke. System installation, the GitHub release entry and signed package assets remain pending. This milestone adds no MCP methods or new frameworks.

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

## Current status and next work

The starting board is:

| State | Item | Evidence or next result |
| --- | --- | --- |
| Complete | 0.3.0 UI changes and scoped live acceptance | UI-01 through UI-05 are complete. Historical qualification limits remain documented. |
| Installed locally | 0.3.0 release | Package checks and system installation were verified. Its Git tag is pushed; GitHub release entry and signed assets remain pending. |
| Complete | 0.4 scoped functional acceptance | Recovery, saved and draft reads, paginated search, revocation, closed-file indexing and changed Settings workflows passed their scoped checks. The final Wayland focus retest passed on November 1. |
| Verified locally | 0.4.0 release | Package and functional checks are recorded above. Its Git tag is pushed; GitHub release entry and signed assets remain pending. |
| Verified locally | 0.5.0 package and assistant editing | Installed app and companion passed private offscreen smoke; host-side package integrity reports 1,133 files, 0 altered. Public release entries and signed assets remain pending. See [testing.md](testing.md) for coverage and limits. |
| Functionally verified | 0.6 core reliability | Scoped automated and native checks pass, with the documented probe and upgrade limits. Local package preparation and scoped checks are complete; system installation and public package publication remain pending. |

The 0.4 package validation and app-backed MCP integration check are complete, and the project owner verified an installed 0.4 build. Repeat checks when a release change could affect them; there is no reason to rerun cleared campaigns without a change. A reproducible data-loss or access-boundary failure blocks release.

There is no credible 1.0 completion date yet. Estimate the remaining work after the 0.4 release and several sessions of ordinary use.

## Technical references

- [MCP architecture](https://modelcontextprotocol.io/docs/2026-07-28/learn/architecture): the host/client/server model.
- [MCP transports](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports): stdio for client-launched local processes and Streamable HTTP as a separate transport.
- [Official SDKs](https://modelcontextprotocol.io/docs/2026-07-28/sdk): supported implementations and their maintenance tiers. The page checked for this draft does not list C++.
- Current app integration points: [library bridges](../src/app/plugin_bridges.h), [repository](../src/core/include/hn/core/note_repository.h), [launcher IPC](../src/platform/include/hn/platform/instance_transport.h).
