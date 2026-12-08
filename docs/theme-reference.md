# Theme and config reference

## Themes

The picker lists `modernist` (light and dark), `catppuccin-mocha`, `tokyo-night`, `dracula`, `nord`,
`gruvbox-dark` and `one-dark`, in that order. The six named presets define dark colors. Selecting Light uses the Modernist light tokens.
If the UI is in Light mode, choosing a bundled dark preset in Settings also selects the Dark color scheme; from 0.8, both take effect after Apply. Importing a theme does not change the scheme. Built-ins are compiled into the app and need no configuration files.
Custom themes are stored at `$XDG_CONFIG_HOME/hyprnotes/themes/<name>.json`
(default `~/.config/hyprnotes/themes/`). Set `"theme": "<name>"` in `config.json` to select one.
A sample is at `packaging/share/themes/modernist-example.json`.

```json
{ "version": 1, "base": "modernist", "light": { "accent": "#1F4FB5" }, "dark": { } }
```

- `version` must be `1`. `base` is optional and must be `modernist`.
- `light` and `dark` hold tokens. Omitted tokens inherit from the base.
- An invalid file (malformed JSON, wrong version, invalid color, out-of-range number or unknown base) is rejected as a whole. `loadTheme` returns the built-in base, and `hn::theme::lastThemeError()` reports the reason. Unknown keys are ignored.

### Import and export

From 0.8, choose a theme in Settings > Appearance > Theme, then choose **Apply** to use it. **Discard** restores the last applied selection. Earlier versions apply the selection immediately. The [Settings guide](settings.md) covers pending changes and resetting preferences.

**Import theme...** adds a theme file and selects it in the draft; **Export current theme...** writes the selected theme to a file. **Remove** is available for user themes only; apply another theme before removing one that is in use. Discard does not remove an imported file. Drop a `.json`, `.yaml` or `.yml` file on Settings to import it into the draft. Dropping it on the organizer outside the text editor remains an explicit import-and-select action. From the command line, `hyprnotes --import-theme FILE` imports the file and selects it if `config.json` exists. A running instance applies the change through its config watcher. The command prints the result and exits with code 1 on failure.

Accepted files are at most 64 KiB and use one of these formats: a Hyprnotes theme (`"version": 1`, optional `"name"`); base16 YAML with all values from `base00` through `base0F`; or a VS Code color theme JSON with `editor.background` and `editor.foreground`. Comments are not supported in JSON.
Imported base16 and VS Code themes become Hyprnotes themes with one section, `dark` or `light`, chosen from the luminance of `base00` or `editor.background`. The other scheme inherits Modernist. base16 mapping: bg=00, surface=01, selection=02, border=03, muted=04, text=05,
danger=08, success=0B, accent=0D, noteAccent=08,0D,0A,0B,03,07. VS Code: bg/text, `editor.selectionBackground`, `sideBar.background`,
`panel.border`, `editorLineNumber.foreground`, `errorForeground`, accent from `focusBorder` or `button.background`.

The installed name comes from the `name` field or file name and is reduced to `[A-Za-z0-9._-]`, with a 48-character limit. Names containing `/`, `\` or `..` are rejected;
all seven built-in IDs are reserved, case-insensitively. Files with those IDs stay on disk but are hidden from the picker and cannot override a built-in. An identical theme is reused. If a different theme already uses that name, the new one is saved as `name-2`, `name-3` and so on; existing themes are never overwritten. A text/background contrast ratio below 4.5:1 produces a warning during import. Export writes a user theme unchanged. A built-in is exported as `<canonical-id>-copy` (for example, `nord-copy`). Import that copy to edit or remove it; a dark-only copy keeps its Modernist light inheritance.

### Tokens

| token | type | modernist light / dark |
|---|---|---|
| bg | `#rrggbb` | #EAE8E1 / #161618 |
| surface | color | #FFFEFB / #252527 |
| text | color | #282A25 / #ECECEE |
| muted | color | #66695F / #B0B0B5 |
| accent | color | #AC4936 / #E89F8A |
| accentText | color, text on accent | #FFFFFF / #161618 |
| border | color | #8C8980 / #757578 |
| danger | color | #B3261E / #FF7A6B |
| success | color | #1D7439 / #5FBF7A |
| selection | color | #EEE4DE / #403332 |
| noteAccent | array of exactly 6 theme-provided note colours | |
| fontFamily | string (bundled DM Sans, then Inter, Noto Sans and sans-serif) | |
| monoFamily | string (default JetBrains Mono, then monospace) | |
| baseSize | int px 8..32 | 14 |
| lineHeight | number 1.0..3.0 | 1.45 |
| padding | int px 0..64 | 16 (editor padding; aligned with organizer header text) |
| radius | int px 0..32 | 4 |
| borderWidth | int px 0..4 | 1 |

The built-in text, muted-text and accent-text pairs meet the contrast checks in `theme_test`. These tokens are the base palette; navigation, note lists, editor, fields and overlays use coordinated surface roles. Custom themes derive those roles from their tokens.

The note list stays plain, with a quiet rounded fill for hover and selection. Menus and popovers use inset rows and theme-derived corners. Default controls use a 4 px radius and popups 6 px; a custom popup radius is the control radius plus 2 px, capped at 32 px. Setting `radius: 0` keeps those controls square. Layout spacing and action icons scale with interface text size.

DM Sans regular and italic are bundled in the application; it does not download fonts. The monospace family falls back to the system. Font provenance and the SIL Open Font License are in `src/theme/fonts/`; the package installs the font licence alongside Hyprnotes' MIT licence. `hn::theme::labelFont(theme)` provides the label font where QSS cannot express the required tracking.

## config.json

`config.json` is stored at `$XDG_CONFIG_HOME/hyprnotes/config.json`. Loading it does not write the file; `Config::save()` writes it atomically.

```json
{
  "version": 1,
  "theme": "modernist",
  "colorScheme": "system",
  "notesFolder": "/home/me/.local/share/hyprnotes/notes",
  "trayEnabled": false,
  "fontSize": 0,
  "reduceMotion": false,
  "keybindings": { "bold": "Ctrl+B", "new-note": "Ctrl+N" },
  "toolbar": ["bold", "italic", "link"],
  "windows": { "stickySize": [360, 300], "stickyMin": [260, 180], "organizerSize": [900, 640], "organizerFloating": false }
}
```

| field | validation |
|---|---|
| theme | plain name, no path separators |
| colorScheme | `system`, `light` or `dark` |
| notesFolder | absolute path |
| trayEnabled, reduceMotion | boolean |
| fontSize | 0..32; 0 uses the theme size, and the UI text-size control offers 8..32 px |
| smartFormatting | mode, fixed rules and bounded learned preferences; see [smart formatting](smart-formatting.md) |
| keybindings | object action -> Qt portable key sequence; `""` unbinds; missing actions keep defaults |
| toolbar | unique, non-empty action ids, in order |
| windows.stickySize, windows.stickyMin, windows.organizerSize | `[w,h]` integers (sticky >= 100, organizer >= 200) |
| windows.organizerFloating | boolean |

If the file is malformed or has the wrong `version`, all previous settings are kept and `Config::lastError()` is set.
If a field is invalid, that field keeps its previous value while valid fields are applied. `lastError()` lists the problems.
`Config::watch()` watches the config directory, or its nearest existing ancestor if the directory is missing. It coalesces events for 50 ms, re-arms after atomic replacements, and emits `changed()` only when settings or error state changes.

## Note colours

Open a note’s colour palette and choose **+ Add colour** to save a custom swatch. Use the colour field and hue slider, or enter a six-digit hex value such as `#A879C4`. **Add colour** saves the swatch and applies it to the note; **Cancel** or Escape leaves the note unchanged.

The palette keeps up to 24 recent custom colours. Each note stores its own colour value, so an older swatch leaving the palette does not change that note. Custom colours survive app restarts and theme changes. They are stored in local app state, alongside cursor and scroll positions; the Markdown file is unchanged. The six theme-provided colours remain available.

## AnimationPolicy

`hn::theme::AnimationPolicy{reduceMotion}.duration(ms)` returns `clamp(ms, 100, 200)`, or 0 when reduce motion is set.

Note and settings-page transitions are brief and stop when Reduce motion is enabled. Tooltips use the theme’s surface, text and border colours. The app and tray icon stay red and white across themes. Press F1 for Settings → Keys; fixed shortcuts and Markdown typing tips appear below the editable bindings.

Enabled actions use a pointing cursor. Buttons and note-list navigation use a short hover fade; Reduce motion applies the state immediately. Hover does not move controls or change note selection.
