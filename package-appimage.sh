#!/usr/bin/env bash
# Packs the triangle designer (shipgen-designer, the main program) into an
# AppImage, with the generator's window (shipgen-gui) and the shipgen
# command line inside it too:
#
#   ./build.sh && ./package-appimage.sh            -> build/shipgen-designer-<version>-x86_64.AppImage
#
#   ./shipgen-designer-x86_64.AppImage [...]          the triangle designer
#   ./shipgen-designer-x86_64.AppImage gui [...]      the generator's window (shipgen-gui)
#   ./shipgen-designer-x86_64.AppImage shipgen [...]  the command line
#
# Bundled: Qt 5 and its plugins (the X11 and Wayland platforms, image
# formats, icon engines), OpenAL and every other library the programs need,
# except those that have to come from the system the AppImage runs on: the C
# library, the OpenGL drivers, X11/xcb, fontconfig and freetype (the
# AppImage project's exclude list). The C library sets the floor: the
# AppImage runs on systems with a glibc at least as new as the one it was
# built on. For the widest reach, build it on an old distribution (for
# example in a container).
#
# appimagetool is downloaded into build/tools/ the first time
# (APPDIR_ONLY=1 makes only the folder, build/AppDir, without it).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# BIN (the programs) and OUT (where the AppDir and AppImage go) can be set,
# as packaging/build-appimage-portable.sh does.
BIN="${BIN:-$HERE/build/bin}"
OUT="${OUT:-$HERE/build}"
APPDIR="$OUT/AppDir"
TOOLS="$HERE/build/tools"
ARCH="$(uname -m)"
if [ -z "${QT_PLUGINS:-}" ]; then
	for q in qmake-qt5 qmake; do
		QT_PLUGINS="$($q -query QT_INSTALL_PLUGINS 2>/dev/null)" && [ -d "$QT_PLUGINS" ] && break
		QT_PLUGINS=""
	done
	QT_PLUGINS="${QT_PLUGINS:-/usr/lib64/qt5/plugins}"
fi

for program in shipgen-gui shipgen-designer shipgen; do
	[ -x "$BIN/$program" ] || { echo "build/bin/$program is missing: run ./build.sh first" >&2; exit 1; }
done

# The libraries never bundled (from the AppImage project's excludelist:
# they must match the system's kernel, drivers or C library). The Wayland
# libraries are among them: the system's OpenGL driver (Mesa's libEGL) needs
# one as new as itself, and with Ubuntu 22.04's bundled the 3D view stayed
# empty on a Wayland desktop ("EGL not available").
EXCLUDE='^(ld-linux.*|libc|libm|libdl|libpthread|librt|libresolv|libutil|libanl|libnsl|libmvec|libthread_db|libBrokenLocale|libnss_.*|libstdc\+\+|libgcc_s|libGL|libEGL|libGLX|libGLdispatch|libOpenGL|libGLESv2|libdrm|libgbm|libglapi|libxcb|libX11|libX11-xcb|libxshmfence|libfontconfig|libfreetype|libharfbuzz|libexpat|libz|libasound|libjack|libpipewire-.*|libpulse.*|libsystemd|libudev|libdbus-1|libgpg-error|libcom_err|libuuid|libICE|libSM|libusb-1\.0|libwayland-[a-z]+)\.so'

rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$APPDIR/usr/plugins" "$APPDIR/usr/share/applications" \
	"$APPDIR/usr/share/icons/hicolor/256x256/apps"
cp "$BIN/shipgen-gui" "$BIN/shipgen-designer" "$BIN/shipgen" "$APPDIR/usr/bin/"

# The Qt plugins the programs load.
for dir in platforms xcbglintegrations wayland-shell-integration wayland-graphics-integration-client \
		wayland-decoration-client imageformats iconengines platforminputcontexts; do
	[ -d "$QT_PLUGINS/$dir" ] && cp -r "$QT_PLUGINS/$dir" "$APPDIR/usr/plugins/"
done
# Only the platforms the AppImage needs: X11, Wayland, and offscreen for
# running without a display.
find "$APPDIR/usr/plugins/platforms" -name '*.so' ! -name 'libqxcb.so' ! -name 'libqwayland-*.so' \
	! -name 'libqoffscreen.so' -delete
# Qt's own image and icon plugins only (the desktop's own, KDE's for
# example, would bring the whole desktop's libraries along), and the plain
# input methods.
find "$APPDIR/usr/plugins/imageformats" "$APPDIR/usr/plugins/iconengines" -name '*.so' ! -name 'libq*.so' -delete 2>/dev/null || true
find "$APPDIR/usr/plugins/platforminputcontexts" -name '*.so' ! -name 'libcompose*.so' ! -name 'libibus*.so' -delete 2>/dev/null || true
cat > "$APPDIR/usr/bin/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Plugins = plugins
EOF

# Every library the programs and plugins need, but not the excluded ones.
bundle_deps() {
	ldd "$1" 2>/dev/null | awk '/=> \// { print $3 }' | while read -r lib; do
		name="$(basename "$lib")"
		if [[ "$name" =~ $EXCLUDE ]] || [ -e "$APPDIR/usr/lib/$name" ]; then
			continue
		fi
		cp -L "$lib" "$APPDIR/usr/lib/$name"
	done
}
for f in "$APPDIR"/usr/bin/shipgen* $(find "$APPDIR/usr/plugins" -name '*.so'); do
	bundle_deps "$f"
done
# The libraries' own dependencies (ldd lists them already, but a second
# pass catches anything a plugin brought in).
for f in "$APPDIR"/usr/lib/*.so*; do
	bundle_deps "$f"
done

# The licence notice of the game source the programs include (it has to go
# with every copy), and the release notes.
mkdir -p "$APPDIR/usr/share/doc/shipgen"
cp "$HERE/third_party/soh/LICENSE" "$APPDIR/usr/share/doc/shipgen/LICENSE-Shores-of-Hazeron"
cp "$HERE/RELEASE_NOTES.md" "$APPDIR/usr/share/doc/shipgen/"
# The Manifold and Clipper2 licences, when the container built them in.
for f in /usr/local/share/licenses/LICENSE-Manifold /usr/local/share/licenses/LICENSE-Clipper2; do
	if [ -f "$f" ]; then cp "$f" "$APPDIR/usr/share/doc/shipgen/"; fi
done

# The launcher: the bundled libraries and plugins first, then the program
# asked for.
cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
export LD_LIBRARY_PATH="$HERE/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$HERE/usr/plugins"

# The libraries that have to come from this system (the graphics driver,
# X11, fonts, the C library) are not in the AppImage. When one is missing,
# say which, with where to report it, and let the user go on at their own
# risk. SHIPGEN_SKIP_CHECK=1 skips this; the answer "go on" is remembered
# until the list of missing libraries changes.
check_libraries() {
	command -v ldd >/dev/null 2>&1 || return 0
	files="$HERE/usr/bin/$1"
	[ "$1" = shipgen ] || files="$files $HERE/usr/plugins/platforms/libqxcb.so $HERE/usr/plugins/xcbglintegrations/libqxcb-glx-integration.so"
	missing="$(for f in $files; do [ -e "$f" ] && ldd "$f" 2>/dev/null; done | awk '/not found/ { print $1 }' | sort -u | tr '\n' ' ')"
	[ -n "$missing" ] || return 0
	remembered="${XDG_CONFIG_HOME:-$HOME/.config}/shipgen-missing-libraries-accepted"
	[ "$(cat "$remembered" 2>/dev/null)" = "$missing" ] && return 0
	text="This system lacks libraries that Shipgen expects it to have:

$missing

The program may not start, or parts of it (the 3D view) may not work. Installing them with the system's package manager usually helps (the graphics driver for libGL/libEGL, the X11 libraries for libxcb/libX11, fontconfig and freetype for the fonts).

If it does not work, please report it, with your distribution and this list, at
https://github.com/crazykristi/openshores-designer/issues

Go on anyway, at your own risk?"
	echo "$text" >&2
	if [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v kdialog >/dev/null 2>&1; then
		kdialog --title "Shipgen: missing libraries" --warningcontinuecancel "$text" || exit 1
	elif [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v zenity >/dev/null 2>&1; then
		zenity --question --title "Shipgen: missing libraries" --ok-label "Go on at my own risk" --cancel-label "Quit" --no-wrap --text "$text" || exit 1
	elif [ -t 0 ]; then
		printf "Go on? [y/N] " >&2
		read -r answer
		case "$answer" in y|Y|yes) ;; *) exit 1 ;; esac
	elif [ -n "${DISPLAY:-}" ] && command -v xmessage >/dev/null 2>&1; then
		xmessage -buttons "Go on at my own risk:0,Quit:1" -default "Quit" "$text" || exit 1
	else
		return 0	# Nobody to ask: the warning above is all.
	fi
	mkdir -p "$(dirname "$remembered")" && printf "%s" "$missing" > "$remembered"
}

case "$1" in
	gui)      program=shipgen-gui ;;
	shipgen)  program=shipgen ;;
	*)        program=shipgen-designer ;;
esac
[ "${SHIPGEN_SKIP_CHECK:-0}" = "1" ] || check_libraries "$program"

case "$1" in
	gui)      shift; exec "$HERE/usr/bin/shipgen-gui" "$@" ;;
	shipgen)  shift; exec "$HERE/usr/bin/shipgen" "$@" ;;
	designer) shift; exec "$HERE/usr/bin/shipgen-designer" "$@" ;;
	*)        exec "$HERE/usr/bin/shipgen-designer" "$@" ;;
esac
EOF
chmod +x "$APPDIR/AppRun"

cat > "$APPDIR/shipgen-designer.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Shipgen Designer
X-AppImage-Version=@VERSION@
GenericName=Ship designer
Comment=Draws ships for Shores of Hazeron and OpenShores, triangle by triangle
Exec=shipgen-designer
Icon=shipgen-designer
Categories=Graphics;3DGraphics;
Terminal=false
EOF
sed -i "s/@VERSION@/$(sed -n 's/^#define SHIPGEN_VERSION "\(.*\)"$/\1/p' "$HERE/src/version.h")/" "$APPDIR/shipgen-designer.desktop"
cp "$APPDIR/shipgen-designer.desktop" "$APPDIR/usr/share/applications/"
cp "$HERE/packaging/shipgen-designer.png" "$APPDIR/shipgen-designer.png"
cp "$HERE/packaging/shipgen-designer.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/"
ln -sf shipgen-designer.png "$APPDIR/.DirIcon"
desktop-file-validate "$APPDIR/shipgen-designer.desktop" 2>/dev/null || true

# APPDIR_ONLY=1 stops here: the folder build/AppDir is the whole program,
# and build/AppDir/AppRun runs it.
if [ "${APPDIR_ONLY:-0}" = "1" ]; then
	echo "built $APPDIR (run $APPDIR/AppRun)"
	exit 0
fi

# appimagetool, once.
mkdir -p "$TOOLS"
TOOL="$TOOLS/appimagetool-$ARCH.AppImage"
if [ ! -x "$TOOL" ]; then
	curl -fL -o "$TOOL" "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-$ARCH.AppImage"
	chmod +x "$TOOL"
fi
VERSION="$(sed -n 's/^#define SHIPGEN_VERSION "\(.*\)"$/\1/p' "$HERE/src/version.h")"
TARGET="$OUT/shipgen-designer-$VERSION-$ARCH.AppImage"
rm -f "$TARGET"
# Without FUSE (containers), appimagetool can run unpacked.
ARCH="$ARCH" "$TOOL" --appimage-extract-and-run --no-appstream "$APPDIR" "$TARGET"
echo "built $TARGET ($(du -h "$TARGET" | cut -f1))"
