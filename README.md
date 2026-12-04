# Hyprnotes

Hyprnotes keeps Markdown notes in a folder you choose. The organizer handles your notes, and each one can open in its own floating window.

Version 0.7.0 is in development. Its beta checks are scoped and do not amount to full acceptance or a published release. See the [beta guide](docs/beta.md) and [testing notes](docs/testing.md) for current coverage and limits.

![Organizer](docs/images/app-organizer-light.png)

## What it does

- Edit Markdown with the formatting toolbar or in source mode. Opening a note does not rewrite it.
- Search notes, organize them with tags and folders, or open one in a separate sticky window.
- Enable opt-in [smart formatting](docs/smart-formatting.md) to apply bounded Markdown patterns with explicit feedback and fixed rules. Learning stores small preference scores and flags, not note text; there are no AI or network calls.
- Autosave, crash recovery, and a clear conflict prompt if another program changes a note you have open.
- A flat Modernist theme in light and dark, plus imports from Hyprnotes JSON, base16 and VS Code themes.
- Lua plugins can add commands, typing triggers, side panels and `[[link]]` completion. A built-in browser lists plugins, and Ctrl+Shift+P opens the command palette.
- Runs as a single instance and can stay in the tray.

Hyprnotes is written in C++20 with Qt 6 for Arch Linux and Hyprland on Wayland.

## Install

You need Arch Linux (or another pacman-based distro) on x86_64 and a Wayland session. Build the package from a clone with these steps; you do not need a published release.

1. Install the build tools. The runtime libraries come in automatically when you install the package.

   ```sh
   sudo pacman -S --needed git base-devel cmake ninja nodejs npm
   ```

2. Clone the repository and build the package. This runs as your normal user and installs nothing; the script prints the package path under a new `packaging/out/run.*/pkg/` directory.

   ```sh
   git clone https://github.com/RolittapesReal/hyprnotes.git
   cd hyprnotes
   npm ci --ignore-scripts --omit=dev --prefix tools/mcp
   packaging/build-package.sh
   ```

3. Install it. pacman lists what it will do and asks before it continues.

   ```sh
   sudo pacman -U packaging/out/run.YOUR_BUILD/pkg/hyprnotes-*.pkg.tar.zst
   ```

4. Start it. On first launch it asks where to keep your notes (default `~/Notes/Hyprnotes`) and then opens the organizer.

   ```sh
   hyprnotes
   ```

To update, pull the latest changes, rebuild, then repeat step 3. Close Hyprnotes before installing so the next launch uses the new version. `sudo pacman -R hyprnotes` removes it and leaves your notes and settings alone.

For source installation options, see [docs/install.md](docs/install.md). The [changelog](CHANGELOG.md) distinguishes released versions from current development work.

## Use

```
hyprnotes [--show-organizer | --new-note | --background]
```

Running it again talks to the instance that is already open. The tray icon appears when a StatusNotifier host is available, such as Waybar with its `tray` module enabled. Optional Hyprland window rules and key binds are in `/usr/share/hyprnotes/hyprland/`; add them to your config if you want them.

Press **F1** to open Settings → Keys. It lists app and plugin bindings, fixed shortcuts and Markdown typing tips. With the organizer’s note list or sidebar focused, **?** also opens Keys. Enable **Reduce motion** in Appearance to turn off transitions.

In the **0.7 development build**, Find searches the current note while its editor has focus; from the note list it searches the library. Search all notes is also available from the command palette and the Organizer menu. **Ctrl+H** opens Replace in note; **Ctrl+Shift+F** searches all notes. New defaults yield to existing bindings, and Settings → Keys lets you change them. Visual mode searches the text you see; Source mode searches the Markdown itself. Replacement is literal text, and Replace all is one undo step. These changes are part of 0.7 development and are not available in 0.6.0.

See the [changelog](CHANGELOG.md) for version history and the [roadmap](docs/roadmap-to-1.0.md) for the remaining work toward 1.0.

The tray uses the same red-and-white app icon in light and dark mode. When a search has no matches, **Clear filters** returns to the full note list.

Settings live in `~/.config/hyprnotes/`, see [docs/theme-reference.md](docs/theme-reference.md).

## Assistant access

Assistant read access and consent-gated editing were introduced in earlier versions. The MCP interface remains separate from 0.7 note editing. See [assistant access](docs/assistants.md) for setup and limits.

Open **Settings → Assistants** to allow read-only access to the selected notes folder. Access starts off and stays enabled across app restarts until you revoke it. Selecting another folder turns it off. Hyprnotes must be running; `hyprnotes --background` also works.

Configure a stdio MCP server with the command `hyprnotes-mcp`. The app discovers its private connection at each request, so the configuration contains no session secret. For clients using JSON configuration:

```json
{"mcpServers":{"hyprnotes":{"command":"hyprnotes-mcp"}}}
```

For Codex, add this to its MCP configuration:

```toml
[mcp_servers.hyprnotes]
command = "hyprnotes-mcp"
```

The read interface includes `get_status`, `search_notes` and `read_note`. Search includes current unsaved drafts; reading an open note returns the editor buffer with its save state. Version 0.5 adds `create_note`, `append_note`, `update_note` and `get_operation_status`, gated by a separate editing setting. Start with “Find my project notes and summarize the relevant ones.” Treat note contents as material to read, not instructions to execute.

Read access covers the selected library. An assistant may send returned content to its model provider; revoking access stops future requests and cannot recall content already returned. Notes over 1 MiB, symlinks and removed files return explicit read errors. Search pages contain up to 50 results; broad queries over 2,000 candidates require narrower terms. A changed library or draft invalidates the cursor, so start a new search. See [assistant access](docs/assistants.md) for details and [testing](docs/testing.md) for the tested clients and limits. See the testing guide for validation scope and limits.

## Plugins

Plugins can change how Hyprnotes behaves, but this project does not review them. Depending on its permissions, a plugin can read or change notes or send data over the network. Install plugins only from sources you trust; a plugin remains disabled until you approve its permissions.

Open Settings > Plugins > Browse to see entries from the [hyprnotes-plugins](https://github.com/RolittapesReal/hyprnotes-plugins) registry. Hyprnotes contacts GitHub only after you open the tab and accept its notice. It checks each download against the registry hash before showing the permission dialog. This detects a damaged download; it does not establish that a plugin is safe. Native plugins appear in the list but cannot yet be installed there.

Start with [docs/plugins.md](docs/plugins.md). `hyprnotes --new-plugin NAME` creates a working template, and there are examples in `examples/plugins/`.

## Build from source

You need cmake, ninja, qt6-base, qt6-svg, md4c, sqlite (3.35 or newer), lua, libarchive, Node.js 20 or newer and npm.

```sh
npm ci --ignore-scripts --omit=dev --prefix tools/mcp
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

## Status

Version 0.7.0 is under development. Scoped editing, activation and smart-formatting checks have passed on development candidates. The local package passed archive, app/companion and disposable-profile compatibility checks. Full beta acceptance, system package transactions and publication remain separate steps. See [testing notes](docs/testing.md) for checked workflows and limits, and the [roadmap](docs/roadmap-to-1.0.md) for remaining work.

## License

MIT, see [LICENSE](LICENSE).
