# Omarchy Vinyl Manager

![Omarchy Vinyl Manager](docs/screenshot.png)

A Qt Quick window for browsing and editing your vinyl collection. It keeps its
own copy of the SQLite database, follows Omarchy's theme and language live, and
leaves the Python records manager untouched.

## What it does

- Browse artists, albums, and tracks in three linked panes.
- Search artists, album titles, feature notes, and track titles in one field.
- Add, edit, and delete artists, albums, and tracks. The database's foreign keys
  are respected: an artist with albums cannot be deleted until its albums are
  gone; deleting an album removes its tracks.
- Show an album's year, catalog number, features, and date added.
- Use compact icon buttons for the actions; hovering one shows its name.

The window opens its database at `~/.local/share/omarchy-vinyl/vinyl.db`. The
`database_path` in `~/.config/record_manager/config.toml` still overrides that
when present, and `VINYL_DB=/path/to/vinyl.db vinyl` opens another copy, which
is handy for trying the app without touching the collection.

## Shortcuts

| Key | Action |
| --- | --- |
| `F1`, `Ctrl+Shift+/` | Show or hide the shortcuts |
| `Ctrl+F` | Focus search |
| `Ctrl+N` | New album |
| `Ctrl+Shift+A` | New artist |
| `Ctrl+E` | Edit album |
| `Ctrl+R` | Edit artist |
| `Ctrl+T` | Add track |
| `Ctrl+D` | Delete album |
| `Ctrl+Backspace` | Delete artist |
| `Ctrl+Q` | Quit |

## Build and test

```sh
bin/build                 # cmake into build/
bin/test -V               # build and run the offscreen Qt tests
qmllint --unqualified disable src/*.qml
cmake --install build --prefix ~/.local   # puts the app in the launcher
```

After installing, remove that local copy with `xargs rm < build/install_manifest.txt`
once the packaged version is available, so the two don't shadow each other.
