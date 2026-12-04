# Trying the 0.7 beta

The beta adds Find and Replace within a note and improves keyboard navigation between sticky notes and the Organizer. It is still a development build. Keep a backup and use a disposable notes folder for your first check.

Version 0.7.0 is still in development. The local archive and private app/companion checks passed, but system package transactions and full beta acceptance remain open. Follow [installation instructions](install.md) for the supported Arch/Hyprland setup. Close the running app before an upgrade.

Try these ordinary tasks without a walkthrough:

1. Create a note, write a few paragraphs, add a tag, then close and reopen it. Check that the saved text is what you expected.
2. Find a word, move between matches and replace one occurrence. Undo it. Try both Visual and Source mode if you use both.
3. Open the note as a sticky. Use Search all notes to return to the Organizer, then find the note by its text and tag.
4. Try a Markdown link and the text-size setting you normally use. Check whether focused controls stay visible in your usual window sizes.
5. Close and reopen the app. Confirm the same library, notes and preferences are available.

Smart formatting is a separate opt-in feature in current development source. If your build includes it, try the [smart-formatting guide](smart-formatting.md) in a disposable note: type a Tasks block, pause, then test Undo after adding more text. Check the mode, fixed-rule controls and keyboard access at your usual text size. Some earlier development packages do not contain this addition; check the version and build you are trying.

MCP is optional. If you use it, follow [assistant setup](assistants.md), start with read access, and enable editing only for the disposable library. Turn access off afterward and confirm the client can no longer read or edit it.

Report the app version, desktop, the task you attempted, what happened and what you expected. Include screenshots only when they help; remove note text and connection credentials you do not want to share. A confusing label or an action you could not discover is useful feedback too.

Scoped checks in [testing.md](testing.md) cover specific candidates and workflows. They do not establish full beta acceptance or cover every desktop. Feedback from ordinary use is still needed, and final-package installation and upgrade checks remain open.
