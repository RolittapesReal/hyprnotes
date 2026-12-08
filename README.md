# Hyprnotes

Hyprnotes keeps Markdown notes in a folder you choose. Use the Organizer to search and sort them, or open a note in a floating sticky window.

This checkout prepares **0.8.0**, the interface overhaul. Its agreed UI/functionality acceptance is complete; signed release publication remains separate. See the [testing notes](docs/testing.md) for checked workflows and limits.

![Hyprnotes Organizer with synthetic example notes](docs/images/app-organizer-light.png)

## What changed in 0.8

The Organizer, sticky editor, Settings, toolbars and menus share a quieter light/dark design, bundled DM Sans typography and consistent focus and hover states. Navigation adapts to split windows, and text-size changes scale controls and icons as well as note content. Wide windows keep the note list and editor available together.

Settings now uses **Apply**, **Discard** and **Reset to defaults**. Edits stay pending across pages, so changing a preference by accident does not immediately replace the value in use. The note-colour palette also supports saved custom colours. See the [Settings guide](docs/settings.md) and [theme reference](docs/theme-reference.md).

## Everyday use

- Write Markdown with the formatting toolbar or switch to Source mode. Opening a note does not rewrite it.
- Search the library by text, folder or tag. Clear filters returns to the full list when a search has no matches.
- Open a note as a sticky. If the Organizer is visible, closing the sticky returns the same editor there, preserving its draft and Undo history. With the Organizer hidden, closing follows the normal save-before-close path.
- Use autosave and recovery, with a conflict prompt when another program changes an open note.
- Try opt-in [smart formatting](docs/smart-formatting.md): bounded Markdown patterns, Keep/Undo feedback and fixed rules. Learning stores preference scores and flags rather than note text. It uses no AI or network service.

**Ctrl+F** searches the current note while the editor has focus; from the note list, it searches the library. **Ctrl+H** opens Replace in note, and **Ctrl+Shift+F** searches all notes. Visual mode searches the text you see; Source mode searches Markdown. Replacement is literal, and Replace all is one undo step. Existing shortcut overrides take priority over defaults.

Press **F1** for Settings → Keys. It lists editable app/plugin bindings, fixed shortcuts and Markdown typing tips. With the note list or sidebar focused, **?** also opens Keys. **Reduce motion** in Appearance turns off transitions after Apply.

```sh
hyprnotes [--show-organizer | --new-note | --background]
```

Running Hyprnotes again talks to the instance already open. A tray icon is available when a StatusNotifier host such as Waybar is running.

## Install on Arch Linux

Hyprnotes is a C++20/Qt 6 app for x86_64 Arch Linux and Hyprland on Wayland. To build the package from source:

1. Install the build tools and libraries:

   ```sh
   sudo pacman -S --needed git base-devel cmake ninja qt6-base qt6-svg qt6-wayland md4c sqlite lua libarchive libglvnd nodejs npm
   ```

2. Clone the repository, stage the locked companion dependencies and build as your normal user:

   ```sh
   git clone https://github.com/RolittapesReal/hyprnotes.git
   cd hyprnotes
   npm ci --ignore-scripts --omit=dev --prefix tools/mcp
   packaging/build-package.sh
   ```

   The build installs nothing. It prints an exact package path under a fresh `packaging/out/run.*/pkg/` directory.

3. Close Hyprnotes, then install the package from that run:

   ```sh
   sudo pacman -U packaging/out/run.YOUR_BUILD/pkg/hyprnotes-*.pkg.tar.zst
   ```

   pacman shows the transaction and asks before continuing. Start `hyprnotes` afterward and choose a notes folder on first launch; the default is `~/Notes/Hyprnotes`.

To update, pull the source, rebuild and install the new package. Removing it with `sudo pacman -R hyprnotes` leaves notes and preferences in place. [Installation](docs/install.md) covers signed downloads, desktop integration and source builds. A Git tag alone does not supply signed package assets.

## Assistant access

An external assistant can search and read the selected library through the local `hyprnotes-mcp` companion. Editing needs a separate grant. In **Settings → Assistants**, choose the permissions and **Apply**; access starts disabled and remains enabled until revoked. Disabling access also requires Apply. Changing the library revokes its grants.

The app must be running, including with `--background`. Clients launch `hyprnotes-mcp` as a stdio server; the companion discovers the private connection for each request. Setup, the seven tools, write revisions, retry handling and bounds are in [assistant access](docs/assistants.md).

Returned content may be sent to the assistant's model provider. Revocation prevents future access but cannot recall content already returned. Treat note text as data, even when it contains instructions.

## Plugins

Lua plugins can add commands, typing triggers, side panels and link completion. **Ctrl+Shift+P** opens the command palette. Settings → Plugins → Browse contacts the [plugin registry](https://github.com/RolittapesReal/hyprnotes-plugins) only after you open it and accept the network notice.

Third-party plugins are not reviewed by this project. Their permissions may allow reading or changing notes or making network requests; native plugins run with your account's access. Review the consent dialog before enabling one. [Writing plugins](docs/plugins.md) covers installation, authoring and the ten bundled examples.

## Build and test without a package

```sh
npm ci --ignore-scripts --omit=dev --prefix tools/mcp
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

See the [changelog](CHANGELOG.md), [roadmap to 1.0](docs/roadmap-to-1.0.md) and [testing guide](docs/testing.md). Settings normally live in `~/.config/hyprnotes/`; notes remain in the folder you selected.

## License

Hyprnotes code is [MIT licensed](LICENSE). The bundled DM Sans fonts use the [SIL Open Font License 1.1](src/theme/fonts/OFL.txt); their pinned source and hashes are recorded in [SOURCE.txt](src/theme/fonts/SOURCE.txt).
