# Release notes

## 0.6.0 — 2026-11-12

- Reject notes folders that name a file or sit beneath one, including the default folder. Keep setup open for correction and save relative choices as absolute paths so the same library reopens after restart.
- Explain failed restoration of a missing note while keeping its draft in recovery and leaving blocking files untouched.
- Give setup a themed panel, subtle depth, readable large-text errors, scrolling and full-path tooltips.
- Scale the Organizer rail and label new notes as “New note”; clarify the Search hint.

Scoped automated and native checks passed, including a separate matching-source forced-Dark probe. Native host Dark-hint behavior and an actual old-process-to-new-process upgrade remain unverified. The local 0.6.0-1 package is verified; the installed package remains 0.5.0-1. The GitHub release entry and signed package assets remain pending. See [testing.md](docs/testing.md) for scope and limits.

## 0.5.0 — 2026-11-07

- Add a separate opt-in assistant editing grant and app-owned note write facade for create, append and update operations.
- Track retry receipts and operation status so clients can distinguish an accepted request, an editor change and a completed save.
- Keep the current search query and filters after Retry, distinguish genuine no-results from an error, and return focus to the editor after moving a sticky note to the Organizer.
- Fit Assistants connection and guidance panels at large text sizes and in compact Settings windows.
- Scoped functional acceptance is complete. The installed 0.5.0-1 package passed host-side integrity verification and a private offscreen smoke using the installed app and companion. The smoke used persisted grant fixtures; it did not exercise Settings consent UI or real-profile upgrade preservation. Public release entries and signed assets have not been created. See [testing.md](docs/testing.md) for limits.

## 0.4.0 — 2026-11-03

- Add opt-in, persistent read-only assistant access for the selected library through a local MCP companion. Settings → Assistants provides the switch and connection instructions.
- Provide status, draft-aware search and current Markdown reads. Search cursors expire when notes change, keeping pages consistent. Revocation and folder changes stop access.
- Show when the search index is preparing or unavailable. Assistant searches run independently of Organizer searches.
- Refresh the index when a closed note changes on disk, so assistant search can find the updated file.
- Keep compact Settings focus in the expected page after its selector is used.
- Keep empty external recovery copies intact and show unresolved recovery failures in a dismissible Organizer notice.

The 0.4.0 tag is pushed. Its GitHub release entry and signed package assets remain pending.

## 0.3.0 — 2026-10-24

- Scale note lists, navigation, editor toolbars and window controls with the text-size preference. Larger glyphs get larger rows and buttons; narrow toolbars put remaining actions in More.
- Use a Settings page selector when the tabs do not fit. All five pages remain available at the supported minimum window size, and Home followed by Return or Enter stays in page navigation.
- Use “Move to Organizer” for transferring a sticky back into the main window. The workspace chip says “This workspace”; compact stickies put window and plugin-panel actions in a menu.
- Add read-only Note details with the full title, file path and every tag. In a sticky, Shift+F10 opens the note menu for keyboard access.
- Explain that Rename file changes the Markdown filename and leaves the heading alone. The confirmation button now says “Rename file”.

The 0.3.0 tag is pushed. Its GitHub release entry and signed package assets remain pending.

## 0.2.2

- Restore the coloured fills in the note-colour picker.
- Match tooltips to the theme’s menu surface, text and border colours.
- Dissolve the previous view over 120 ms when switching notes or settings pages. Navigation stays responsive; Reduce motion disables the transition.
- Use one red-and-white app and tray icon in every theme and colour scheme.
- Give sticky windows a 32 px header, shorter workspace labels, clearer formatting hints and a subtle active-window outline.
- Simplify the No matches state and add Clear filters. Repeated clicks while results are loading keep clearing filters rather than creating a note.
- Remove the separate shortcuts sheet. F1 opens Settings → Keys, which now also includes fixed shortcuts and Markdown typing tips. Plugin bindings remain editable there.

Notes, settings formats and plugin API versions are unchanged. Version 0.2.2 has not been tagged or published as a release package. See [testing and validation](docs/testing.md) for the checks and their limits.

## 0.2.1

- Fix Markdown import and export for lists, nested quotes, emphasis and whitespace. List structure now survives saving and reopening a note.
- Fix Organizer pagination during index sync so loaded pages remain a unique prefix of the current results.
- Wait for queued Worker task captures to be released before returning to blocking callers.
- Require SQLite 3.35 or newer for search and show an error when the index is unavailable.
- Improve plugin lifecycle handling, permission and trust checks, completion, and installation feedback.
- Improve dialog keyboard access, accessible names, theme contrast, tray rendering and desktop IPC lifecycle handling.
- Add fuzz regressions, sanitizer controls, static-analysis tools, stress tests and an isolated Hyprland test harness.

Plugin API versions 1 and 2 remain supported. Notes remain plain Markdown files.

Focused checks for the Markdown and pagination fixes are complete. Broader qualification and the original performance and memory targets remain open; recorded failures have not been reclassified as passes. See [testing and validation](docs/testing.md) for the runs and their limits. Version 0.2.1 has not been tagged or published.
