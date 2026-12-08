# Release notes

## 0.8.0 — release candidate

- Rework the Organizer, sticky editor, Settings, toolbars, menus and dialogs around shared light/dark surfaces, DM Sans typography, quieter note rows and consistent focus states.
- Adapt navigation and editor controls to split windows and larger text. Scale action icons and their reserved space, including controls created after the text size changes.
- Keep Settings preferences pending across pages. Apply saves them, Discard reloads applied values, and Reset to defaults stages a reset while preserving the notes folder, note files and learned formatting data. Closing with pending edits offers Apply, Discard or Keep editing.
- Apply the same preference flow to assistant grants, shortcuts and plugin settings. Report failed persistence without silently dropping the draft or reviving revoked access. Keep installation/import commands and Reset learned preferences as separate explicit actions.
- Add custom note colours with a colour field, hue slider, hex input and preview. Keep up to 24 recent swatches, reuse duplicates and retain each note's chosen colour across restarts without editing its Markdown.
- Align menu insets, popup placement, toolbar grouping and theme selection. Enabled actions share pointing cursors and short hover feedback; Reduce motion applies state changes without transitions.
- Return a closed sticky to an already-visible Organizer with its draft, cursor and Undo history. Preserve the hidden-Organizer and failed-save close behavior.
- Preserve existing Markdown through view-only Visual/Source switches. Keep focused Find/Replace and recovery controls reachable after layout changes.
- Fix Settings failing to reopen after window-close followed by Discard. No-change Apply and Discard stay disabled; ordinary Close and Apply from the dismissal prompt have native coverage.

The agreed UI/functionality acceptance scope is complete. Package qualification and signed publication are separate; [testing notes](docs/testing.md) describe the coverage and limits. The seven MCP tools and plugin API versions 1/2 are unchanged. Hyprnotes remains MIT licensed; bundled DM Sans uses SIL OFL 1.1.

## 0.7.0 — source milestone

- Find and replace literal text within the current note, in Visual or Source mode. Preserve formatting and link targets in Visual mode, and keep Replace all in one undo step.
- Keep library search available as a separate command while Find follows the focused editor.
- Reflow Find controls in narrow windows and share space with save/recovery actions as keyboard focus moves, so large text remains usable in a compact sticky. Keep the focused Find control in view after resizing.
- Request Hyprland focus for an already-mapped, verified Organizer on foreground actions. Background presentation stays passive; first-show and unavailable-IPC activation still use Qt.
- Add opt-in Hyprland IPC diagnostics for connection paths, errors and retries. Normal logging stays quiet.
- Add opt-in local smart formatting in Visual mode, with Basic, Personalized and Explore modes, Keep/Undo feedback and fixed rules. Recognize bounded structural patterns without AI or storing note text for learning. See [smart formatting](docs/smart-formatting.md) for supported patterns and limits.
- Keep formatting feedback beneath the passage with a temporary highlight, using a left-aligned footer in small or crowded views. Update placement as later text is typed, and size buttons for the theme’s font, padding and icons so their contents remain visible. In very short stickies, formatting tools and feedback alternate to preserve a readable text line.
- Add F6 keyboard access to formatting feedback. Escape returns to typing, and list Tab keeps its indentation behavior.
- Prevent a crash when accepting, undoing or dismissing formatting feedback with the keyboard, or disabling it while a feedback button has focus.

Scoped native and automated checks have passed for the workflows described in [testing.md](docs/testing.md), including feedback actions after a teardown crash fix. The local 0.7.0-1 archive, private app/companion smoke and disposable-profile process compatibility checks passed. These checks do not establish system package transactions or broad beta acceptance. No signed 0.7 package release is recorded here.

## 0.6.0 — 2026-11-12

- Reject notes folders that name a file or sit beneath one, including the default folder. Keep setup open for correction and save relative choices as absolute paths so the same library reopens after restart.
- Explain failed restoration of a missing note while keeping its draft in recovery and leaving blocking files untouched.
- Give setup a themed panel, subtle depth, readable large-text errors, scrolling and full-path tooltips.
- Scale the Organizer rail and label new notes as “New note”; clarify the Search hint.

Scoped automated and native checks passed, including a separate matching-source forced-Dark probe. Native host Dark-hint behavior and an actual old-process-to-new-process upgrade remain unverified. The source release and local package checks are historical evidence; they do not describe a current installation. Public release assets have not been published. See [testing.md](docs/testing.md) for scope and limits.

## 0.5.0 — 2026-11-07

- Add a separate opt-in assistant editing grant and app-owned note write facade for create, append and update operations.
- Track retry receipts and operation status so clients can distinguish an accepted request, an editor change and a completed save.
- Keep the current search query and filters after Retry, distinguish genuine no-results from an error, and return focus to the editor after moving a sticky note to the Organizer.
- Fit Assistants connection and guidance panels at large text sizes and in compact Settings windows.
- Scoped functional acceptance and local package checks were recorded for this milestone. The private offscreen smoke used persisted grant fixtures; it did not exercise Settings consent UI or real-profile upgrade preservation. See [testing.md](docs/testing.md) for limits.

## 0.4.0 — 2026-11-03

- Add opt-in, persistent read-only assistant access for the selected library through a local MCP companion. Settings → Assistants provides the switch and connection instructions.
- Provide status, draft-aware search and current Markdown reads. Search cursors expire when notes change, keeping pages consistent. Revocation and folder changes stop access.
- Show when the search index is preparing or unavailable. Assistant searches run independently of Organizer searches.
- Refresh the index when a closed note changes on disk, so assistant search can find the updated file.
- Keep compact Settings focus in the expected page after its selector is used.
- Keep empty external recovery copies intact and show unresolved recovery failures in a dismissible Organizer notice.

The 0.4.0 source tag is historical; public release assets were not part of that scoped acceptance.

## 0.3.0 — 2026-10-24

- Scale note lists, navigation, editor toolbars and window controls with the text-size preference. Larger glyphs get larger rows and buttons; narrow toolbars put remaining actions in More.
- Use a Settings page selector when the tabs do not fit. All five pages remain available at the supported minimum window size, and Home followed by Return or Enter stays in page navigation.
- Use “Move to Organizer” for transferring a sticky back into the main window. The workspace chip says “This workspace”; compact stickies put window and plugin-panel actions in a menu.
- Add read-only Note details with the full title, file path and every tag. In a sticky, Shift+F10 opens the note menu for keyboard access.
- Explain that Rename file changes the Markdown filename and leaves the heading alone. The confirmation button now says “Rename file”.

The 0.3.0 source tag is historical; see [testing.md](docs/testing.md) for the checks and limits recorded at the time.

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
