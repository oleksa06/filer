<p align="center">
  <img src="assets/icon.png" width="136" height="136" alt="Filer icon">
</p>

<h1 align="center">Filer</h1>

<p align="center"><strong>A Wayland file manager with quick preview on Space.</strong></p>

<p align="center">
  <a href="#what-it-needs">Dependencies</a> ·
  <a href="#build">Build</a> ·
  <a href="#keys">Keyboard shortcuts</a> ·
  <a href="#archives">Archives</a> ·
  <a href="#clouds-servers-and-phones">Remote folders</a>
</p>

---

A small, fast file manager for Wayland with a preview on Space. C++20, Qt 6 and
QML; no KDE Frameworks, libadwaita or gvfs. Files change only when
you ask for it. By itself it writes its own settings, its cache folder
and the shared thumbnail cache.

Browse files in grid, list or compact view. Preview PDFs, images and media with Space, browse archives and connect to remote folders.

![Filer in grid view with PDF and image thumbnails](screenshots/file-browser.png)

## What it needs

Made for Arch Linux and a Wayland session. `makepkg -si` installs what is missing;
most of it is already there on a desktop with Qt programs.

Needed, the package depends on them:

| Package | What for |
|---|---|
| `qt6-base`, `qt6-declarative`, `qt6-svg` | the window, icons, drawings (6.12 or newer) |
| `qt6-imageformats` | WebP and TIFF pictures |
| `qt6-multimedia`, `qt6-multimedia-ffmpeg` | video and sound in the preview |
| `ffmpeg` | thumbnails of videos |
| `poppler-qt6` | PDF |
| `libheif`, `libraw` | HEIC and AVIF; photos of cameras |
| `libarchive` | archives; `pacman` itself uses it |
| `7zip` | 7z and RAR files, passwords for them, rare kinds of archives |
| `fd` | search below a folder |
| `udisks2` | disks and sticks |
| `rclone`, `fuse3` | clouds and servers: OneDrive, Google Drive, Dropbox, SSH, Windows and NAS, WebDAV |
| `ifuse`, `libimobiledevice`, `usbmuxd` | iPhone by cable |
| `glib2`, `shared-mime-info` | default applications, types of files |
| `hicolor-icon-theme`, `zlib`, `glibc`, `libgcc`, `libstdc++` | basics that every desktop has |

Useful, Filer works without them:

| Package | What for | Without it |
|---|---|---|
| `rar` (AUR, not free) | making RAR files; takes the place of `unrar` | RAR files can still be opened |
| `openssh` | shows the key of a new SSH server | such a server cannot be connected for the first time |
| `udiskie` | mounts sticks on its own | a click in the sidebar mounts them |
| `otf-san-francisco` (AUR) | the font of the interface | another font |
| `ttf-jetbrains-mono` | the font of texts in the preview | another font |
| `xdg-user-dirs` | Documents, Downloads and the like in the sidebar | they may be missing there |
| an icon theme | icons of files | plain or no icons |
| Noctalia | colours that follow the desktop, see Look | a dark palette |

Only to build it: `cmake`, `ninja`, `git` and a C++20 compiler (`base-devel`).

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

The preview plays GIFs, and shows the photos of cameras (CR2, NEF, ARW, DNG and
others) by the JPEG they carry. An encrypted disk asks for its password when it
is opened; the password goes to udisks and is not kept.

Texts up to 1 MB can be edited in the preview, with the pencil or F4. Encoding and
line ends stay as they are, and nothing another program wrote meanwhile is replaced
without a question.

In the preview the wheel zooms pictures, Ctrl+wheel zooms PDFs, and text can be
selected and copied.

![Filer showing a PDF in Quick Preview](screenshots/quick-preview.png)

## Archives

Double-click an archive, press Enter, or run `filer archive.zip` to browse it.
Space still shows a quick preview. `filer --select archive.zip` selects the file in
its parent folder. The desktop entry handles archives opened from other applications.

- Enter or double-click to enter a folder or open a temporary read-only copy of
  a file with its default application. Extract a file first if you need to edit it.
  Temporary copies live in the session runtime directory while the archive is open.
- Backspace or Alt+Up goes up, Ctrl+F searches below the current folder, F5
  reloads. Esc leaves search, clears selection or closes the archive. Ctrl+W
  closes it directly.
- Choose a destination with the folder button. Ctrl+E extracts the entire archive
  or the selection (Ctrl/Shift+click, Ctrl+A). Selected files and folders go
  directly into the destination. Existing names get a number. Ctrl+Z undoes
  extraction in the file manager.
- The file menu also extracts one or several archives beside the originals.
  The menu compresses to ZIP, 7z, RAR, TAR.GZ, TAR.XZ and TAR.ZST. ZIP, 7z and
  RAR support passwords. Reading 7z and RAR uses `7z`. Creating RAR needs `rar` (AUR).

Browsing only reads the index. Compressed TAR files may need a full scan.
The browser reports a partial listing after 250,000 items or two minutes.
Extract All reads the archive independently of that limit. Existing archives
are left unchanged. To change one, extract it, edit the files and compress them again.

## Clouds, servers and phones

"Connect…" in the sidebar adds OneDrive, Google Drive, Dropbox, SSH, Windows shares, a
NAS or WebDAV. They open like folders. The button beside a name disconnects, a right
click or Delete removes the connection, and never any files.

- Clouds sign in in the browser. Filer never sees that password; `rclone` keeps a key
  for the account in `~/.config/rclone/rclone.conf`, readable only by you. A school or
  company can forbid this.
- Passwords of servers are not stored and asked for each time. SSH keys work too. The key
  of a new SSH server is shown once, and Filer refuses when it changes later.
- "Copied" means that the server has the file. What is moved there stays here until the
  server shows it. If the connection breaks, the rest is sent after connecting again.
- There is no trash there: deleting asks first and is for good. A cloud may keep deleted
  files in a trash of its own, on its website.
- To save downloads, pictures over 1 MB have no thumbnails and folders show no size.
- They stay connected when Filer closes, until logging out. Copies of open files lie in
  `~/.cache/filer/net`, 5 GB at most; what is not sent yet lies there too.

An iPhone shows up under Disks when it is plugged in, unlocked and trusts the computer.
It mostly gives out photos and videos.

Other kinds that `rclone config` can set up appear in the sidebar as well.

## For other programs

- "Show in folder" of browsers and others: the package makes Filer answer it, so it
  conflicts with Nautilus, which owns the same file. `filer --select FILE...` does the same by hand.
- To open folders of other programs in Filer:
  `xdg-mime default dev.sause.filer.desktop inode/directory`.
- `filer --choose REQUEST` is a window to open or save files for another program, with the
  app id `dev.sause.filer.chooser`. It prints
  what was chosen; the request and the answer are described at the top of `app/chooser.h`.

      filer --choose '{"mode":"open","multiple":true}'
      filer --choose '{"mode":"save","name":"letter.txt"}'

## Look

Colours come from Noctalia. `packaging/` (installed to `/usr/share/filer`) has
the template `palette.json.tmpl` and `noctalia.toml`, which makes Noctalia write
`~/.cache/filer/palette.json`; Filer follows that file while it runs and has a
dark palette of its own without it. `niri.kdl` is a window rule for niri.

## Inside

- `core/` also connects clouds and servers (`remotes`, `mounts`) and phones (`phones`).
- `core/` reads folders on worker threads (`dirreader`), turns them into minimal
  row changes (`dirmodel`), follows them with inotify (`dirwatch`), counts
  folders (`foldersizer`), searches with `fd` (`namesearch`), talks to udisks2
  (`drives`), starts applications through GIO (`launcher`), and changes files
  (`fileops`, `trash`, in the background through `opqueue`). No QML.
- `preview/` is the QML module `Filer.Preview`: the look (`Theme`, icons,
  controls), the viewers and the thumbnail cache. Made to be reused.
- `app/` is the window: tabs, history, sidebar and the three views.

## Not there yet

Android phones by cable (MTP): `android-file-transfer` could mount them, but there is none
at hand to try. Many also work over SSH with an app.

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
