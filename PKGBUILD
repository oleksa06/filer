# Builds the last commit of this repository: run makepkg next to this file.
pkgname=filer
pkgver=0.1.0
pkgrel=1
pkgdesc='Small, fast file manager with instant preview'
arch=('x86_64')
license=('LicenseRef-none')
depends=(
  '7zip'                  # archives with passwords, 7z and RAR
  'fd'                    # search below a folder
  'ffmpeg'                # thumbnails of videos
  'fuse3'                 # clouds, servers and phones as folders
  'glib2'                 # default applications
  'glibc'
  'hicolor-icon-theme'
  'ifuse'                 # iPhone
  'libarchive'            # archives
  'libgcc'
  'libimobiledevice'      # iPhone
  'libheif'               # HEIC and AVIF
  'libraw'                # photos of cameras
  'libstdc++'
  'poppler-qt6'           # PDF
  'qt6-base'
  'qt6-declarative'
  'qt6-imageformats'      # WebP, TIFF
  'qt6-multimedia'        # preview of video and sound
  'qt6-multimedia-ffmpeg'
  'qt6-svg'
  'rclone'                # clouds and servers
  'shared-mime-info'      # file types
  'udisks2'               # disks
  'usbmuxd'               # iPhone
  'zlib'
)
options=('!debug')
makedepends=('cmake' 'git' 'ninja')
optdepends=(
  'rar: makes RAR archives (AUR, not free)'
  'openssh: shows the key of a new SSH server'
  'udiskie: mounts sticks on its own and unlocks encrypted disks'
  'otf-san-francisco: the font of the interface'
  'ttf-jetbrains-mono: the font of text previews'
  'xdg-user-dirs: Documents, Downloads and the like in the sidebar'
)
source=("$pkgname::git+file://$startdir")
sha256sums=('SKIP')

# Grows with every commit: with the same version makepkg would install the old package again.
pkgver() {
  cd "$pkgname"
  printf '0.1.0.r%s.g%s' "$(git rev-list --count HEAD)" "$(git rev-parse --short HEAD)"
}

build() {
  cmake -S "$pkgname" -B out -G Ninja -DCMAKE_BUILD_TYPE=None -DCMAKE_INSTALL_PREFIX=/usr -DFILER_TESTS=OFF -Wno-dev
  cmake --build out
}

package() {
  DESTDIR="$pkgdir" cmake --install out
  # Nautilus owns this name in /usr/share, and /usr/local comes before it. To be
  # moved there when Nautilus is gone.
  install -Dm644 "$pkgname/packaging/org.freedesktop.FileManager1.service" -t "$pkgdir/usr/local/share/dbus-1/services"
}
