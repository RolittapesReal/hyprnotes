# Trying Hyprnotes 0.8

The 0.8 interface overhaul has completed its agreed UI/functionality acceptance. Ordinary-use feedback is still useful, especially on different hardware and desktop layouts. Start with a disposable notes folder; [installation](install.md) explains how to build a package and how to check published assets.

Try a normal session rather than a checklist of isolated clicks:

1. Create a note, write a few paragraphs and add a tag. Close and reopen it, then find it through search or its folder.
2. Find a word, replace one occurrence and undo the edit. Try Visual and Source mode if you use both.
3. Open the note as a sticky while the Organizer is visible. Close the sticky and continue editing in the Organizer. The draft and Undo history should follow it.
4. Change your window layout: full width, a split beside another app, then wide again. Check the title, search, menus and focused controls at the text size you normally use.
5. Choose a custom note colour, restart the app and check that the colour remains.

Settings changes stay pending until **Apply**. Change a theme or text size, switch pages, then choose **Discard**: the applied value should remain. Apply a change and reopen Settings to confirm it was saved. Reset to defaults stages a reset for review. File imports and the separate Reset learned preferences action have their own effects; the [Settings guide](settings.md) explains the distinction.

Smart formatting is optional. In a disposable note, follow the [smart-formatting guide](smart-formatting.md), type a Tasks block and pause. Try its Undo after adding more wording, and check your mode and fixed rules. No model or network service is involved.

If you use MCP, enable read access first and reserve editing for the disposable library. Apply the permissions, then revoke and Apply afterward. See [assistant setup](assistants.md); there is no need to register an assistant to try the rest of the app.

For a useful report, include `hyprnotes --version`, your desktop, the task, what happened and what you expected. Screenshots can help with layout problems; remove private note text and connection credentials. A confusing label or an action you could not discover is useful feedback too.

[Testing notes](testing.md) separate native and automated coverage from remaining limits. Screen-reader/AT-SPI coverage, physical ultrawide hardware and system package upgrade/removal transactions have not been established by the UI review.
