# Filer

A small, fast file manager for Wayland with a preview on Space. C++20, Qt 6 and
QML; no KDE Frameworks, libadwaita or gvfs. Files change only when
you ask for it. By itself it writes its own settings, its palette's cache folder
and the shared thumbnail cache.

## Build

    cmake --preset release && cmake --build --preset release
    build/app/filer [folder]

As a package: `makepkg -s` next to `PKGBUILD` builds the last commit.

## Keys

| Key | Action |
|---|---|
| Space, Esc | preview, close it; arrows turn the files, Page Up/Down scroll |
| Enter, Backspace, Alt+Up | open, one level up |
| Alt+Left, Alt+Right | back, forward |
| Shift or Ctrl with a click | select up to there, add or take out one |
| Shift+arrows, Ctrl+A | select more, everything |
| Ctrl+arrows, Ctrl+Space | walk without selecting, add or take out one |
| Ctrl+C, Ctrl+X, Ctrl+V | copy, cut, paste; also between Filer and other file managers |
| F2, Ctrl+Shift+N | rename, new folder |
| F4, Ctrl+S, Esc | in the preview of a text: edit, save, stop editing |
| Delete, Shift+Delete | move to the trash, delete for good after a question |
| Ctrl+Z | undo the last change of files, except deleting for good |
| letters | jump to a file, in either keyboard layout |
| Ctrl+F, Ctrl+L | search, path |
| Ctrl+T, Ctrl+W, Ctrl+Tab | new, close, next tab |
| Ctrl+1, 2, 3 | grid, list, compact |
| Ctrl+Plus, Minus, 0 | size of icons, or zoom in the preview |
| Ctrl+H, F5 | hidden files, read again |
| Tab | sidebar and back |
| Ctrl+E | eject the disk that is open or chosen in the sidebar |
| Menu, Shift+F10 | menu of the file; of the folder when nothing is selected |

Files can be dragged to folders, tabs, the path, the sidebar and other programs,
and from there into Filer. On the same disk they are moved, to another disk they
are copied; Ctrl always copies, Shift always moves. Held above a tab, they open it.

The menu of a file compresses to ZIP, 7z, RAR, TAR.GZ, TAR.XZ and TAR.ZST, the first
three also with a password, and extracts these, ISO, DEB and others next to the
archive. Space shows what is in one without extracting it. 7z and RAR go through the
program `7z`; making RAR files needs `rar`, which is not free (AUR).

The preview plays GIFs, and shows the photos of cameras (CR2, NEF, ARW, DNG and
others) by the JPEG they carry. An encrypted disk asks for its password when it
is opened; the password goes to udisks and is not kept.

Texts up to 1 MB can be edited in the preview, with the pencil or F4. Encoding and
line ends stay as they are, and nothing another program wrote meanwhile is replaced
without a question.

In the preview the wheel zooms pictures, Ctrl+wheel zooms PDFs, and text can be
selected and copied.

## Look

Colours come from Noctalia. `packaging/` (installed to `/usr/share/filer`) has
the template `palette.json.tmpl` and `noctalia.toml`, which makes Noctalia write
`~/.cache/filer/palette.json`; Filer follows that file while it runs and has a
dark palette of its own without it. `niri.kdl` is a window rule for niri.

## Inside

- `core/` reads folders on worker threads (`dirreader`), turns them into minimal
  row changes (`dirmodel`), follows them with inotify (`dirwatch`), counts
  folders (`foldersizer`), searches with `fd` (`namesearch`), talks to udisks2
  (`drives`), starts applications through GIO (`launcher`), and changes files
  (`fileops`, `trash`, in the background through `opqueue`). No QML.
- `preview/` is the QML module `Filer.Preview`: the look (`Theme`, icons,
  controls), the viewers and the thumbnail cache. Made to be reused.
- `app/` is the window: tabs, history, sidebar and the three views.

## Tests and measuring

Photos of real cameras are not in the repository: `FILER_RAW_SAMPLES=folder
build/tests/tst_preview rawSamples` checks those in a folder, for example from
https://raw.pixls.us.

    ctest --preset release
    cmake --preset asan && cmake --build --preset asan && ctest --preset asan
    cmake --build build --target all_qmllint

- `build/tests/filer-shot OUT.png FOLDER ...` saves the window as a picture; the
  arguments are at the top of `tests/shot.cpp`. Works offscreen.
- `build/tests/filer-bench FOLDER` measures opening and scrolling on screen.
- `FILER_TIMING=$(date +%s%N) build/app/filer` prints the time to the first
  frame and quits.
