# Hyprnotes

Hyprnotes keeps Markdown notes in a folder you choose. The organizer handles your notes, and each one can open in its own floating window.

![Organizer](docs/images/app-organizer-light.png)

## What it does

- Edit Markdown with the formatting toolbar or in source mode. Opening a note does not rewrite it.
- Search notes, organize them with tags and folders, or open one in a separate sticky window.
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

The installed package is Hyprnotes 0.5.0-1. Its package files and private offscreen app/companion smoke were verified locally; no real-profile upgrade test was run. Public release entries and signed assets remain pending. [docs/install.md](docs/install.md) explains installation and package verification.

## Use

```
hyprnotes [--show-organizer | --new-note | --background]
```

Running it again talks to the instance that is already open. The tray icon appears when a StatusNotifier host is available, such as Waybar with its `tray` module enabled. Optional Hyprland window rules and key binds are in `/usr/share/hyprnotes/hyprland/`; add them to your config if you want them.

Press **F1** to open Settings → Keys. It lists app and plugin bindings, fixed shortcuts and Markdown typing tips. With the organizer’s note list or sidebar focused, **?** also opens Keys. Enable **Reduce motion** in Appearance to turn off transitions.

Version 0.3.0 added larger text across note rows, navigation and controls, a page selector for narrow Settings windows, Note details, and clearer filename renaming. Version 0.4.0 added opt-in assistant reads, recovery feedback and preservation, closed-file index updates, and a compact Settings focus fix. Version 0.5.0 adds capture and navigation improvements plus consent-gated assistant note editing. See the [roadmap](docs/roadmap-to-1.0.md) for current verification and release status.

The tray uses the same red-and-white app icon in light and dark mode. When a search has no matches, **Clear filters** returns to the full note list.

Settings live in `~/.config/hyprnotes/`, see [docs/theme-reference.md](docs/theme-reference.md).

## Assistant access

The installed 0.5.0 package includes read access and consent-gated assistant editing. See [assistant access](docs/assistants.md) for setup and limits. Public release entries and signed assets are pending.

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

Read access covers the selected library. An assistant may send returned content to its model provider; revoking access stops future requests and cannot recall content already returned. Notes over 1 MiB, symlinks and removed files return explicit read errors. Search pages contain up to 50 results; broad queries over 2,000 candidates require narrower terms. A changed library or draft invalidates the cursor, so start a new search. See [assistant access](docs/assistants.md) for details and [testing](docs/testing.md) for the tested clients and limits. The scoped 0.4 functional acceptance completed on November 1, 2026. See the testing guide for validation scope and limits.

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

The installed package is 0.5.0-1. Package integrity and the private offscreen app/companion smoke passed. Public release entries and signed assets remain pending. See the [release notes](CHANGELOG.md). The 0.2.2 baseline fixed note-colour swatches, matched tooltips to their menus, and added short transitions between notes and settings pages. Sticky windows have roomier controls, and F1 opens Settings → Keys. Broader hardening qualification is deferred. The 0.3.0 and 0.4.0 Git tags point to their verified commits; their GitHub release entries and signed package assets remain pending.

Scoped 0.4 functional acceptance completed November 1, including read-only MCP access and the changed editing, recovery and Settings workflows. Broader sanitizer, performance and cross-machine qualification is separate; earlier numeric failures have not been reclassified as passes. See the [testing guide](docs/testing.md) for repeatable checks, verified client versions and qualification limits, and the [live-test recipe](tests/live/README.md) for isolated compositor checks.

## License

MIT, see [LICENSE](LICENSE).
