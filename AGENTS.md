# Compose Lookup

Compose Lookup is a standalone GTK4 picker written in C. The project uses a
single source file and a Makefile. The README is for users and covers the
app's behavior and installation.

## Design

- `compose-lookup.c` loads the active Compose table through libxkbcommon.
  Locale priority is `LC_ALL`, `LC_CTYPE`, `LANG`, then `C`. The library
  resolves files, includes, and overrides. The iterator requires
  libxkbcommon 1.6 or newer.
- The GUI groups rows by exact UTF-8 output. The search matches the
  case-folded, NFC-normalized output, ICU name, short Latin accent names,
  and Unicode search terms. The Key sequences column renders keycaps from
  the stored keysyms, one sequence per line. Printable keys show glyphs,
  with separate labels for dead keys and keypad keys. Names and keycaps
  are formatted for display without changing the dump.
  `--dump` runs before GTK starts and emits one TSV row per sequence with
  the leading `Multi_key` omitted.
- The GUI checks each sequence against the keysyms in GDK's active
  keyboard layout before grouping the rows, and refreshes on layout
  changes. It synchronizes the display before reading the initial keymap.
  If GDK cannot identify an active layout, it shows all sequences.
  `--dump` always lists the full Compose table.
- Entries with empty output are skipped. The GUI accepts outputs with one
  base code point and any attached Unicode marks. ICU
  names each output code point, with `U+XXXX` notation for unnamed code
  points. The complete model is
  loaded before the window opens. `GtkColumnView` creates cells for the
  visible rows. A search change clears the selection and scrolls to the top.
  Enter from the search field selects the first match when there is no selection.
- Activation passes the selected UTF-8 output directly to `wl-copy`. The
  window closes after the command reports success. The clipboard stays
  available through the background process started by `wl-copy`.

## Search data

`search-terms.h` combines English keywords and spoken labels from
[CLDR 48](https://raw.githubusercontent.com/unicode-org/cldr/release-48/common/annotations/en.xml)
with aliases and mathematical group headings from
[Unicode 17.0 NamesList](https://www.unicode.org/Public/17.0.0/ucd/NamesList.txt).
The application looks up terms by exact UTF-8 output. Only the official
Unicode name is displayed. Unicode data is covered by `LICENSE-Unicode`.

To regenerate after downloading the two inputs, run:

```sh
python3 tools/generate-search-terms.py en.xml NamesList.txt > search-terms.h
```

## Build and packaging

- `make` builds the binary and `make install` supports `PREFIX`, `BINDIR`,
  `DATADIR`, and `DESTDIR`.
- The app ID matches the desktop entry and icon filenames. The app embeds
  the 256 px icon for GTK and installs both icon sizes under `hicolor` for
  desktop launchers.
- `compose-lookup.spec` builds with Fedora compiler flags and installs the
  binary under `/usr/bin`. The RPM depends on `wl-clipboard` and the
  package that supplies Fedora's system Compose tables.
- `make srpm` writes the source RPM to `build/rpm/SRPMS`. `make rpm`
  builds binary RPMs under `build/rpm/RPMS`. Both reuse up-to-date packages.
- `make clean` removes the compiled binary, generated resources, and
  `build/rpm`, including the generated packages.
- For COPR, use SCM with Git, `compose-lookup.spec`, and the `make_srpm`
  method. COPR invokes `.copr/Makefile` with `spec` and `outdir`. Keep its
  source archive file list in `.copr/sources.mk` in sync with the build inputs.
- Use an `XCOMPOSEFILE` fixture for headless dump checks. Cover overrides,
  output containing multiple code points, and entries without UTF-8 output.
  Check focus, filtering, activation, and clipboard behavior in a Wayland
  session.
