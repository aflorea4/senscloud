# How Senscloud is made

A Windows CE 7 program for ARM, with no C library of its own, in a thin Qt shell. All that is seen and nearly all that is done is plain C in `core/`, which
also compiles on a Mac, where the tests and the preview run it.

## Threads

- **The window's thread** (Qt) takes touches and keys and tells `browse.c` (`ui_touch`, `ui_moving_car`, `ui_shown`).
- **The drawing thread** (Qt's scene graph) calls `draw_all`, which calls `ui_frame`. Nothing there waits for the net or the disk.
- **cloud.c's worker** fills pages and does what the user asked for, one thing after the other, on one kept connection. Saving to the stick has a thread of its own.
- **art.c** fetches and decodes pictures, **fetch.c** fetches ahead what plays, **player.c** reads and decodes it.
- **pdf.c** has a thread for as long as a document is open. It reads the file in pieces of 128 kB, keeps the last 3.5 MB of them, and draws into the places that art.c has for
  large pictures. All that MuPDF takes is counted, 22 MB at most, and given back when the document is closed, also if MuPDF gives up.
- **src/** has threads for the sound, the decoder and its pictures, the driver display, the reversing camera and the log.

Locks are `os_lock(LOCK_...)`, see `core/os.h`. `browse.c` holds `LOCK_UI` while it calls `cloud.h`, so nothing in there may take it or wait for the net.

## Files

| `core/` | |
|---|---|
| `browse.*` | every screen and touch |
| `draw.*`, `icons.def` | OpenGL ES: boxes, letters, icons, pictures, the film |
| `cloud.*`, `xml.*`, `json.c`, `ics.*` | settings, sign-in, WebDAV, OCS, CalDAV and its repeating events |
| `http.*` | HTTP/1.1 and TLS 1.2 (BearSSL) |
| `art.*`, `photo.*` | previews and covers; large JPEGs made small while they are read |
| `pdf.*` | the pages of a PDF, drawn by MuPDF; `tools/mupdf.py` says how that is compiled and what is switched off |
| `pin.*`, `qr.*` | the PIN's hash; QR codes |
| `places.*` | where one stopped in a film, recording or PDF, and what played last |
| `fetch.*`, `hls.c` | what plays, fetched ahead; the transcoder's playlists |
| `mp4.*`, `ts.c`, `media.h` | the containers of films |
| `audio.*`, `decode.h`, `mp3.c`, `flac.c`, `aac.c` | songs to samples; the last three wrap other people's decoders |
| `text.*`, `strings_*.def` | the texts in all languages |
| `update.*`, `util.*`, `os.h` | the check for a new version; small helpers; what the system has to give |

| `src/` | |
|---|---|
| `main.cpp`, `shell.cpp` | start, window, touches, keys, the small place on the home screen |
| `player.c`, `sound.c`, `video.c` | playing; waveOut and the car's sound; the unit's H.264 decoder |
| `car.c`, `camera.c`, `dim.c` | does it move; is the reversing camera up; the driver display |
| `os.c`, `firewall.c`, `permit.*` | files, USB stick, sockets, and the car's leave to go online |
| `log.c` | log, threads, DLLs |

`ihu/` has the toolchain and the package's manifest, `qml/main.qml` the one QML page, `content/` the font picture and the certificates, `third_party/` other people's code.

## Rules worth knowing

- An access violation resets the whole unit. Every length from a server or a file is checked before it is used. No unaligned access, no NEON.
- A stack frame stays below 3900 bytes (`build.py` warns): the unit hands out a stack page by page.
- MuPDF is made with stack probes (`__chkstk` in `ihu/libc/pdf/jump.s`) and has a small C library of its own there. Before a call from its depths into TLS: `os_stack()`.
- Any app can read the log: no name, path, server, user, token or link in `os_log`. Quote a changed log line in `docs/CAR-TEST.md` anew; `tests/assets_test.py` tells.
- While the car moves: no keyboard, pictures, texts, slideshow, deleting, and no setting for it. A film only when a passenger has said so (`ui_passenger`): for that one film, never
  kept, and gone when it ends, when the app is left and when it locks.

## Add a text

One line in `core/strings_ui.def`, `strings_cloud.def` or `strings_player.def`:

    S(S_HELLO, "Hello", "Salut", "Hallo", "Bonjour", "Hola", "Ciao", "Hallo", "Hej")

in the order English, Romanian, German, French, Spanish, Italian, Dutch, Swedish, none left empty. Use it as `T(S_HELLO)`. The font has Latin, Greek and Cyrillic letters.

## Add a language

1. `LANG_..` before `LANG_COUNT` in `core/text.h`, and its own name in `LANG_NAMES` (`core/text.c`).
2. One more text at the end of every line of the three `strings_*.def`.
3. If it needs letters that are not there: `CODES` in `tools/make-font.py`, then run it. Accents for the keyboard are in `ACCENTS` in `core/browse.c`.

## Add a page

1. A `FILL_..` in `core/cloud.h`, and in `cloud.c` a function that fills its rows, called from the worker. A page never has more than `ROWS` rows.
2. In `core/browse.c`: its title, how its rows are drawn if a list or cards do not do, and a button that opens it with `open_page`.
3. Say what stays of it while the car moves, and check that nothing of it is drawn while the app is locked.

A setting: a field in `settings` (`cloud.h`), a line in `texts` or `numbers` (`cloud.c`), and a row in `show_settings` (`browse.c`).

## Pictures

    .venv/bin/python tools/make-icons.py             the app's icon, in all sizes
    .venv/bin/python tools/make-font.py              letters and icons, content/font.bin
    .venv/bin/python tools/preview.py --readme       all screenshots of the README. Run it after changing a screen

## Versions and their letters

`app.conf` has two: `VersionName` (0.1.5) is what people see, `Version` (1, 2, 3...) what units compare. Raise both for a release.

The unit's software download skips a part that has the version letters it already has, so every package needs higher ones. `build.py car` makes them from `Version`: 1 is BB, 2 is BC,
and so on. For trying things out give letters of your own below those, `build.py car AA`, then AB. After a release build is installed, trial builds need letters above it.

`tools/make-store.py` writes the list for Homebrew from the finished file. Homebrew reads `spappstore.json` at the top of `main`, and loads the package from
`packages/`. Both come from raw.githubusercontent.com, the one host that is known to work from a car; release downloads are not. For a release:

    .venv/bin/python build.py car && cp build/car/Senscloud_v0.1.5.vbf packages/
    .venv/bin/python tools/make-store.py packages/Senscloud_v0.1.5.vbf https://raw.githubusercontent.com/aflorea4/senscloud/main/packages/Senscloud_v0.1.5.vbf --author aflorea4 --discoverable

Commit the package and the list together: the size and the checksum have to fit.

`docs/homebrew.md` is the app's page in Homebrew, and `CHANGELOG.md` what it shows as new: each version needs a heading there. At most 12 pictures, which have to be PNG files of this
repository. The main store has copies of both: `repo-tool.py page <store> 0x000000C5 --page docs/homebrew.md --changes CHANGELOG.md`.
