# Installing Hyprnotes

Hyprnotes is packaged for Arch Linux on x86_64. The package installs `/usr/bin/hyprnotes`. It requires a Wayland session and is built and tested with Hyprland in mind.

## Before you start

Check that you are on Arch (or something that uses pacman) and on x86_64:

```sh
uname -m          # x86_64
pacman --version  # prints the pacman banner
```

pacman pulls in the runtime libraries for you: `qt6-base`, `qt6-svg`, `qt6-wayland`, `md4c`, `sqlite` (3.35 or newer; older versions make search report "unavailable" instead of returning nothing), `lua`, `libarchive`, `libglvnd`, `gcc-libs`, `glibc` and Node.js 20 or newer. Building from source needs the development tools and these libraries installed before makepkg starts:

```sh
sudo pacman -S --needed git base-devel cmake ninja qt6-base qt6-svg qt6-wayland md4c sqlite lua libarchive libglvnd nodejs npm
```

A tray icon needs a desktop StatusNotifier host. Waybar provides one when its `tray` module is enabled. Hyprnotes also works without a tray host; open it from the app drawer.

## Three ways to install

Choose the method that fits what you have. Each installs the same pacman package.

### 1. A release package

Version 0.8.0 is being prepared for release. Use the source-build route below until its signed package assets are available. The commands in this section apply only once the release page provides all the listed files; a version number in a checkout is not proof they have been published.

1. Download these three files from the [releases page](https://github.com/RolittapesReal/hyprnotes/releases) into one folder: the `hyprnotes-<version>-1-x86_64.pkg.tar.zst` package, its `.sig` file and `release-key.asc`.
2. Import the signing key and look at its fingerprint. It must read `1B42F4BE4E8C0722BE5D6EBD40A7D03B60FA39B5`. Stop if it doesn't:

   ```sh
   gpg --import release-key.asc
   gpg --fingerprint 1B42F4BE4E8C0722BE5D6EBD40A7D03B60FA39B5
   ```

   If the second command says "No public key", the file you imported isn't ours.
3. Verify the package against the signature. You should see `Good signature` and the same fingerprint:

   ```sh
   gpg --verify hyprnotes-0.8.0-1-x86_64.pkg.tar.zst.sig hyprnotes-0.8.0-1-x86_64.pkg.tar.zst
   ```

   gpg may also warn that the key is not certified with a trusted signature. That is normal for a key you haven't signed yourself; the fingerprint match is the check that counts.
4. Install it. pacman shows what it will do and asks before it continues:

   ```sh
   sudo pacman -U hyprnotes-0.8.0-1-x86_64.pkg.tar.zst
   ```

### 2. The bootstrap script

`packaging/bootstrap/install.sh` downloads and verifies a release before installing it. Read the script, then run it with the release you want:

```sh
git clone https://github.com/RolittapesReal/hyprnotes.git
cd hyprnotes
HYPRNOTES_RELEASE_URL=https://github.com/RolittapesReal/hyprnotes/releases/download/v0.8.0 bash packaging/bootstrap/install.sh
```

The URL is an example for version 0.8.0. Use it only if that release provides all the required signed files; otherwise build from source. A Git tag alone is not a downloadable package release.

The script has the release signing key's fingerprint built in (`1B42F4BE4E8C0722BE5D6EBD40A7D03B60FA39B5`). It downloads from the matching release page.

The release directory has to contain `release.txt` (one line: `package=<file> sha256=<hex>`), the package, `<package>.sig` and `release-key.asc`. The script then does this, in order:

1. Checks that you are on Arch, x86_64, with the tools it needs.
2. Downloads everything into a private temp directory.
3. Verifies the signature in an isolated keyring against the fingerprint pinned in the script. The key file in the release is only trusted if it matches that fingerprint.
4. Checks the package name, version and architecture.
5. Runs `sudo pacman -U`, with pacman's normal confirmation prompt.

It never runs `pacman -Sy` or passes `--noconfirm`, it won't downgrade you, and it deletes only its own temp directory. If pacman doesn't trust the release key, you get pacman's own message and the script leaves pacman's policy alone.

Exit codes: 2 for a setup problem, 3 for a download or metadata problem, 4 for a failed verification, 5 for a package that doesn't validate, 6 when pacman fails or you cancel.

### 3. Build the package yourself

Build from a fresh clone to package its current source. Check the version before installing; development branches may contain beta changes.

```sh
git clone https://github.com/RolittapesReal/hyprnotes.git
cd hyprnotes
npm ci --ignore-scripts --omit=dev --prefix tools/mcp
packaging/build-package.sh
```

The build runs as your normal user and gives each run its own directory under `packaging/out/`, so earlier output stays in place. It does not install anything; the package is in that run’s `pkg/` directory. Install Node.js and npm before staging the locked companion dependencies. If the npm cache already has them, add `--offline` to the staging command. The source tar includes the dependencies, and creating or installing the package does not run npm or download companion code. Node.js 20 or newer is required at runtime.

```sh
pkg_path=$(find packaging/out -type f -path '*/pkg/hyprnotes-*-x86_64.pkg.tar.zst' -printf '%T@ %p\n' | sort -nr | head -n1 | cut -d' ' -f2-)
sudo pacman -U "$pkg_path"
```

From an existing clone, `packaging/install-local.sh` rebuilds the package, closes a running Hyprnotes, then runs `pacman -U`. It still asks for your sudo password and pacman confirmation.

## First run

Start it from a terminal on first launch to see any messages:

```sh
hyprnotes
```

On first launch, Hyprnotes asks where to keep your notes. The default is `~/Notes/Hyprnotes`; it opens the organizer once you choose. After that:

- `hyprnotes --show-organizer` brings the organizer up, and `hyprnotes --new-note` opens a fresh sticky note. Running it again talks to the instance that is already open.
- The app also appears in your app drawer as Hyprnotes, with a "New Note" action.
- Settings are in `~/.config/hyprnotes/`, and your notes stay plain `.md` files in the folder you chose.

## Updating and removing

Install an updated package using the same method as the first one. If Hyprnotes is open during the upgrade, it keeps running the old version; close and reopen it to use the update.

Remove it with:

```sh
sudo pacman -R hyprnotes
```

Removal leaves your notes, settings, recovery files and installed plugins in place. To remove those as well, delete your notes folder and the Hyprnotes directories under `~/.config/`, `~/.local/share/`, `~/.local/state/` and `~/.cache/`. Check the notes folder before deleting it.

## If something goes wrong

- **`gpg: Can't check signature: No public key`:** you skipped the key import in step 2 of the release package route.
- **`pacman: invalid or corrupted package`:** the download is damaged. Download it again and compare the sha256 with the one in `release.txt`.
- **`ninja: command not found` while building:** install `ninja` and `cmake` (see "Before you start").
- **No tray icon:** turn on Waybar's `tray` module. The app itself keeps working without it.
- **The window opens but looks wrong or is missing:** run `hyprnotes` from a terminal and read what it prints, then open an issue with that output.

## What gets installed

| Path | What it is |
| --- | --- |
| `/usr/bin/hyprnotes` | the program |
| `/usr/bin/hyprnotes-mcp`, `/usr/lib/hyprnotes/mcp/` | the local companion and locked production dependencies |
| `/usr/share/applications/hyprnotes.desktop` | launcher, with a "New Note" action |
| `/usr/share/icons/hicolor/…/apps/hyprnotes.png`, `scalable/apps/hyprnotes.svg` | icons (16, 32, 48, 128 and 256 px) |
| `/usr/share/hyprnotes/` | example theme, autostart template, Hyprland snippets, example plugins and the native-plugin example |
| `/usr/include/hyprnotes/mod_api.h` | header for native plugins |
| `/usr/share/doc/hyprnotes/`, `/usr/share/licenses/hyprnotes/` | guides, Hyprnotes MIT licence and bundled DM Sans OFL licence |

## Setting up your desktop

The package leaves your desktop configuration alone. Set up any of these yourself:

- **Waybar:** add `"tray"` to one of your module lists.
- **Autostart:** switch it on in Settings and choose Apply, or copy `/usr/share/hyprnotes/autostart/hyprnotes.desktop` into `~/.config/autostart/`.
- **Hyprland:** `source` or `dofile` one of the snippets in `/usr/share/hyprnotes/hyprland/`. Its README says which one fits your config.
- **Plugins:** try the examples in `/usr/share/hyprnotes/examples/plugins/` from Settings, Plugins. Read the warning in the dialog first. To build the native example, run `cmake -S /usr/share/hyprnotes/examples/mods/uppercase-selection -B /tmp/mod -DHN_MOD_INCLUDE=/usr/include`.

Notes, settings and recovery files live outside the package, so upgrades and removal leave them in place. If Hyprnotes was open during an upgrade, restart it to use the new version.
