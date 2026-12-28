# KongMovie (콩무비)

![KongMovie screenshot](docs/screenshot.png)

Final Draft-inspired screenplay writer for Omarchy, supporting both **Hollywood** (A4, 12pt monospace) and **Korean** (A4, 충무로 style) screenplay layouts with plain-text **Fountain** (`.fountain`) storage and exact vector PDF export.

## Features

- **Switchable formats**: Toggle seamlessly between Hollywood standard and Korean screenplay format (`Ctrl+Shift+F`), saved cleanly as `.fountain`.
- **Keyboard-first element flow**: `Enter` advances to the next logical element (`Scene → Action`, `Character → Dialogue`, `Parenthetical → Dialogue`), `Tab` / `Shift+Tab` cycles element types, and `INT.`/`EXT.`/`S#` auto-switch to Scene Headings.
- **Korean IME-safe editing**: Respects active composition so Hangul syllables never split or drop on `Enter`, `Tab`, or arrow navigation.
- **Scene navigator & reordering**: Jump to any scene from the left sidebar, inspect scene numbers and page hints, reorder scenes with hover arrows, and track live script stats (pages, dialogue lines, unique characters, estimated runtime).
- **Character & location autocomplete**: Suggests previously entered characters, locations, and time-of-day tags while typing.
- **WYSIWYG Print Preview & PDF export**: Both the live Preview pane (`Ctrl+P`) and exported PDFs (`Ctrl+E`) share the exact same C++ pagination and vector painter, including a Title Page and widow/orphan protection.
- **Omarchy native**: Follows the desktop theme (light or dark), Hyprland corner rounding, and language (`en`, `ko`, `da`, `ar` with RTL mirroring) live. Uses `xdg-desktop-portal` for native open/save dialogs and atomic `QSaveFile` writes.

## Keyboard Shortcuts

| Shortcut | Action |
| --- | --- |
| `Enter` | New block (auto next element; empty Character/Dialogue collapses to Action) |
| `Tab` / `Shift+Tab` | Cycle element type |
| `Ctrl+1` … `Ctrl+6` | Set block type (Scene, Action, Character, Parenthetical, Dialogue, Transition) |
| `Ctrl+Shift+F` | Switch Hollywood / Korean format |
| `Ctrl+P` / `Ctrl+Shift+P` | Toggle Print Preview |
| `←` / `→` / `↑` / `↓` / `PgUp` / `PgDn` | Turn pages in Print Preview |
| `Ctrl++` / `Ctrl+-` / `Ctrl+0` | Increase / decrease / reset font size |
| `Ctrl+B` | Toggle Scene Navigator |
| `Ctrl+T` | Edit Title Page metadata |
| `Ctrl+N` / `Ctrl+O` / `Ctrl+S` | New / Open / Save `.fountain` file |
| `Ctrl+Shift+S` | Save As |
| `Ctrl+E` | Export PDF |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / Redo |
| `F1` / `Ctrl+?` | Show or hide shortcuts |
| `Ctrl+Q` | Quit (prompts before discarding unsaved changes) |

## Command Line

```sh
kongmovie [file.fountain]
kongmovie input.fountain --export-pdf output.pdf
```

## Build, Test, and Install

```sh
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```

## License

MIT — see [LICENSE](LICENSE).
