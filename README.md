# Omarchy Vinyl Manager

![Omarchy Vinyl Manager](docs/screenshot.png)

An application to track a personal collection of vinyl records.
It is made for Omarchy Linux and use the colors from the current Omarchy theme.

## What it does

- Browse artists, albums, and tracks in three linked panes.
- Search artists, album titles, feature notes, and track titles in one field.
- Add, edit, and delete artists, albums, and tracks. The database's foreign keys
  are respected: an artist with albums cannot be deleted until its albums are
  gone; deleting an album removes its tracks.
- Show an album's year, catalog number, features, and date added.
- Import an album's year, catalog number, features, track list, and cover art
  from Discogs or MusicBrainz in the new/edit album dialog.
- Add or replace an album cover from an image URL or a local image path, and
  see it at the top of the album details. Covers are stored with the collection
  in the SQLite database.

The window opens its database at `~/.local/share/omarchy-vinyl/vinyl.db`. The
`database_path` in `~/.config/omarchy-vinyl/config.toml` overrides that when
present, and `VINYL_DB=/path/to/vinyl.db vinyl` opens another copy, which is
handy for trying the app without touching the collection.

## Importing album metadata

Open the new or edit album dialog, choose Discogs or MusicBrainz, and click
**Import metadata**. Search by artist and album title, then select a release.
The dialog fills in the year, catalog number, and features; saving the album
replaces its track list with the imported one.

MusicBrainz works without credentials. For Discogs, set `discogs_token` in
`~/.config/omarchy-vinyl/config.toml` or export `DISCOGS_TOKEN`. The
`musicbrainz_user_agent` config key (or `MUSICBRAINZ_USER_AGENT`) is used when
available. Cover art comes from Discogs images or the MusicBrainz Cover Art
Archive; `VINYL_COVERART_URL` can point the latter at another server.

## Album covers

Select an album and use **Add cover** above its details. Paste any HTTP(S)
image URL and click **Fetch from URL**, or enter a local image path and click
**Use local file**. The imported release's cover is fetched automatically when
you save an album after importing metadata. **Remove cover** clears it. The
image is saved in `vinyl.db`, so moving or deleting the source file later does
not break the collection.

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
qmllint src/*.qml
cmake --install build --prefix ~/.local   # puts the app in the launcher
```

## Package for Arch Linux

The package recipe is in `packaging/`. It snapshots the committed git `HEAD`,
runs the tests, and installs the binary, desktop entry, icon, and license under
`/usr`.

```sh
cd packaging
./make-source.sh            # snapshot the committed HEAD
makepkg -s                  # build; -s installs missing build dependencies
sudo pacman -U omarchy-vinyl-*.pkg.tar.zst
```

Run `./make-source.sh` again after committing changes, then rebuild with
`makepkg`; uncommitted changes are not packaged. To build from another checkout,
pass its path: `./make-source.sh /path/to/omarchy-vinyl`.

A copy installed for one user with `cmake --install build --prefix ~/.local`
shadows the package's desktop entry. From the repository root, remove it before
installing the package:

```sh
xargs rm < build/install_manifest.txt
```
