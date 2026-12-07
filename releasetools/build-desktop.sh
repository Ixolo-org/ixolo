#!/usr/bin/env bash
#
# build-desktop.sh — build the LXQt/Qt6 desktop stack and install it into a
# MINIX DESTDIR, so `build.sh sets` (or the amd64_cdimage.sh overlay) can put it
# on an image.  This is an OPT-IN stage: a normal `build.sh release` does not run
# it, because the reachover world does not build Qt/glib/LXQt at all — they are
# out-of-tree CMake/meson/autotools packages fetched from upstream.
#
# The per-package rationale (patches, flags, why each define is there) lives in
# external/{glib,dbus,qt6,kf6,lxqt,xdg-user-dirs}/README.md.  This script is the
# executable form of those recipes; keep the two in sync.
#
# Sources are pinned in releasetools/desktop-sources.manifest (version + URL +
# sha256).  Fill the sha256 fields once with:  build-desktop.sh checksums
#
# Usage:
#   build-desktop.sh [build]        install the desktop into DESTDIR (default)
#   build-desktop.sh checksums      fetch each source, print sha256 lines
#   build-desktop.sh list           print the ordered component list
#   build-desktop.sh clean          remove all desktop files from DESTDIR (backed
#                                   up to a tar in DESKTOP_WORK) + RESUME stamps
#
# MINIX_DESKTOP_LINK=shared|static selects the link model (default shared).
#
# Environment (with defaults):
#   DESTDIR       required — the MINIX sysroot to install into
#   TOOLDIR       required — the cross toolchain (…/tooldir.<host>)
#   QT_HOST_PATH  /usr      — host Qt of the SAME version as qtbase (moc/rcc/uic)
#   DESKTOP_WORK  ${DESTDIR%/*}/desktop-build   — download + build scratch area
#   JOBS          number of parallel jobs (default: nproc)
#
set -euo pipefail

SRCROOT=$(cd "$(dirname "$0")/.." && pwd)
MANIFEST="$SRCROOT/releasetools/desktop-sources.manifest"
EXT="$SRCROOT/external"
QT6DIR="$EXT/qt6"
TOOLCHAIN_FILE="$QT6DIR/minix-toolchain.cmake"
SHIM="$QT6DIR/cmake/MinixWaylandShim.cmake"

: "${QT_HOST_PATH:=/usr}"
: "${JOBS:=$(nproc 2>/dev/null || echo 4)}"

# Link model for the whole stack: shared (default) or static.  See the long note
# in external/qt6/minix-toolchain.cmake, which reads the same variable.  Shared
# is what Plasma needs: its runtime plugins are .so files it has to dlopen().
# Switching models on a populated DESTDIR leaves the other model's .a/.so and
# CMake package files behind, so run `build-desktop.sh clean` first.
: "${MINIX_DESKTOP_LINK:=shared}"
case "$MINIX_DESKTOP_LINK" in
	shared) BSL=ON ;;
	static) BSL=OFF ;;
	*) echo "build-desktop: MINIX_DESKTOP_LINK must be shared or static" >&2; exit 1 ;;
esac
export MINIX_DESKTOP_LINK
is_shared() { [ "$MINIX_DESKTOP_LINK" = shared ]; }

die() { echo "build-desktop: ERROR: $*" >&2; exit 1; }
log() { echo "==> $*" >&2; }

# The exact dependency order.  Each name has a build_<name> function below and a
# matching manifest record.  Native-only helpers (ECM, lxqt-build-tools) install
# host CMake modules into the sysroot; everything else is cross-compiled.
COMPONENTS="
pcre2 glib dbus qtbase qtsvg qtshadertools qtdeclarative qt5compat qtpositioning wayland-protocols
extra-cmake-modules kcoreaddons kconfig kcodecs karchive kguiaddons kwidgetsaddons ki18n kcolorscheme kauth kconfigwidgets kitemviews kcrash kdbusaddons kglobalaccel kiconthemes kxmlgui kwindowsystem
kirigami knotifications kcompletion kjobwidgets kpackage kdeclarative ksvg kservice kbookmarks solid kio kcmutils
plasma-wayland-protocols plasma-activities libplasma
kwayland plasma-activities-stats kidletime qcoro libksysguard plasma5support libkscreen phonon
kitemmodels kunitconversion sonnet attica ksyntaxhighlighting qrencode prison
knotifyconfig kded kstatusnotifieritem ktextwidgets krunner kwallet
kparts knewstuff
dbusstubs
layer-shell-qt
plasmaworkspace
plasmadesktop startplasma wlgreeter
boost kactivitymanagerd hicolor-icon-theme breeze-icons breeze kquickcharts kirigami-addons
lxqt-build-tools libqtxdg liblxqt lxqt-globalkeys lxqt-menu-data qtxdg-tools xdg-user-dirs
lxqt-panel lxqt-session qtermwidget qterminal lxqt-about lxqt-config
"

# ---------------------------------------------------------------------------
# Manifest + fetch helpers
# ---------------------------------------------------------------------------
manifest_field() { # $1=id $2=col(2=version,3=url,4=sha256)
	awk -v id="$1" -v c="$2" '!/^#/ && $1==id {print $c; exit}' "$MANIFEST"
}

fetch() { # $1=id -> echoes path to the downloaded tarball
	local id="$1" url ver sha out
	url=$(manifest_field "$id" 3);  ver=$(manifest_field "$id" 2)
	sha=$(manifest_field "$id" 4)
	[ -n "$url" ] || die "no manifest entry for '$id'"
	out="$DL/$(basename "$url")"
	if [ ! -f "$out" ]; then
		log "fetch $id $ver"
		curl -fL --retry 3 -o "$out.tmp" "$url" || die "download failed: $url"
		mv "$out.tmp" "$out"
	fi
	if [ "$sha" != "TOFILL" ]; then
		echo "$sha  $out" | sha256sum -c - >/dev/null 2>&1 \
			|| die "sha256 mismatch for $id ($out) — refusing to build"
	elif [ "${ALLOW_TOFILL:-0}" != 1 ]; then
		die "sha256 for '$id' is TOFILL in the manifest — run 'build-desktop.sh checksums' and fill it in"
	fi
	echo "$out"
}

extract() { # $1=id -> echoes path to the extracted source tree (upstream dir name kept)
	local id="$1" tarball top dir
	tarball=$(fetch "$id")
	# The tarball's own top-level directory name is preserved, because the
	# per-package patches embed it (glib's are -p0 with a glib-2.80.5/ prefix,
	# etc.); renaming it would break patch application.  Capture the full
	# listing rather than `tar | head`: head closing the pipe early gives tar a
	# SIGPIPE, which `set -o pipefail` turns into a fatal 141.
	top=$(tar -tf "$tarball"); top=${top%%/*}
	dir="$WORK/$top"
	# Always extract to a PRISTINE tree.  extract() only runs for a component that
	# is being (re)built -- a stamped/done one is skipped before build_<id> is
	# called -- so re-extracting is never wasted.  Reusing a leftover tree from an
	# earlier run breaks patching: the patch is already (partially) applied, so it
	# neither applies forward nor reverses cleanly and apply_patch aborts.
	rm -rf "$dir"
	log "extract $id -> $top"
	tar -xf "$tarball" -C "$WORK"
	echo "$dir"
}

# Apply a patch into the current directory, trying -p1 then -p0 (the desktop
# patches vary: qt6 is -p1, glib and lxqt 01-05 are -p0, lxqt 06-07 -p1).  Skips
# cleanly if already applied.  $1 = patch file.
apply_patch() {
	# Try -p1 (git a/ b/ and versioned-dir patches), -p2 (qtermwidget/qterminal
	# use an a/<pkg>-<ver>/ double prefix, i.e. -p1-from-parent = -p2-from-tree),
	# then -p0.  --dry-run picks the level that actually applies.
	local p="$1" lvl
	for lvl in 1 2 0; do
		if patch -p"$lvl" --dry-run -N -r - < "$p" >/dev/null 2>&1; then
			patch -p"$lvl" -N -r - < "$p" >/dev/null; return 0
		fi
	done
	# already applied? (reverse-applies cleanly at some level) -> fine
	for lvl in 1 2 0; do
		patch -p"$lvl" -R --dry-run < "$p" >/dev/null 2>&1 && return 0
	done
	die "patch does not apply: $p"
}

# The desktop install list (consumed by amd64_cdimage.sh's MKDESKTOP overlay) is
# harvested from each build system's OWN install manifest at the end of the run
# (see harvest_install_list), not from a before/after snapshot of DESTDIR.  A
# snapshot silently misses anything already present (a re-run over a populated
# DESTDIR) or anything `ninja install` reports "up-to-date" and skips -- so it
# produced an empty list on exactly the re-runs people actually do.
INSTALL_LIST=""

# Build every component's install manifest into $INSTALL_LIST.  Sources:
#   cmake  -> <builddir>/install_manifest.txt
#   meson  -> `meson introspect --installed`
#   autotools (xdg-user-dirs) -> its fixed, known install set
# Paths are normalised to DESTDIR-relative (strip a leading $DESTDIR and any
# leading /), malformed entries dropped, and only paths that really exist kept.
harvest_install_list() {
	local raw; raw=$(mktemp)
	# cmake components (native + cross): install_manifest.txt lists installed paths
	find "$WORK" -maxdepth 2 -name install_manifest.txt -exec awk 1 {} + >> "$raw" 2>/dev/null || true
	# meson components: introspect each meson build dir (has a meson-info/ dir)
	local b
	for b in "$WORK"/*-b; do
		[ -d "$b/meson-info" ] || continue
		( cd "$b" && meson introspect --installed 2>/dev/null \
		  | python3 -c 'import json,sys; d=json.load(sys.stdin); [print(v) for v in d.values()]' ) >> "$raw" 2>/dev/null || true
	done
	# xdg-user-dirs (autotools, no manifest): its known install set for the pinned
	# 0.18 with --disable-nls --disable-documentation.
	local f
	for f in usr/bin/xdg-user-dir usr/bin/xdg-user-dirs-update \
	         etc/xdg/user-dirs.conf etc/xdg/user-dirs.defaults; do
		[ -e "$DESTDIR/$f" ] && echo "/$f" >> "$raw"
	done
	# normalise: strip $DESTDIR prefix and leading /, drop malformed (/./ or //),
	# keep only paths that exist, unique.
	#
	# Then filter to RUNTIME files only.  install.list is the manifest the MKDESKTOP
	# ISO overlay copies into the image, so it must not carry build/SDK artifacts:
	#   - headers, cmake configs, pkg-config, .prl, static .a archives (everything
	#     is static-linked into the apps already -- the image never links)
	#   - Qt's static-QML-module build leftovers (*.o, objects-Release/, .qt/rcc)
	#     whose deeply-nested 170+ char paths also crash nbmakefs ("double free")
	#     when building the cd9660 image.
	# Runtime .qml/qmldir/.qmltypes, binaries, .so plugins, fonts and share/ data
	# are kept.
	sed -e "s#^${DESTDIR}/##" -e 's#^/##' "$raw" \
	  | grep -vE '/\./|//|^$' \
	  | grep -vE '^usr/include/|/cmake/|\.cmake$|/pkgconfig/|\.prl$|/mkspecs/|\.a$|\.o$|/objects-|/\.qt/|\.h$|\.hpp$' \
	  | sort -u \
	  | while read -r p; do [ -e "$DESTDIR/$p" ] && printf '%s\n' "$p"; done > "$INSTALL_LIST"
	rm -f "$raw"
}

# Common cross-CMake configure for the LXQt/KF6 consumers.  Callers add the
# component-specific -D flags as extra args.
cross_cmake() { # $1=srcdir ; $2..=extra -D flags
	local src="$1"; shift
	cmake "$src" -GNinja \
		-DCMAKE_TOOLCHAIN_FILE="$DESTDIR/usr/lib/cmake/Qt6/qt.toolchain.cmake" \
		-DQT_HOST_PATH="$QT_HOST_PATH" \
		-DMINIX_NO_STAGING=1 \
		-DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_PREFIX_PATH="$DESTDIR/usr;$DESTDIR/usr/share/ECM" \
		-DCMAKE_PROJECT_INCLUDE="$SHIM" \
		`# host rcc (Qt 6.12, has zstd) compresses large .qrc with zstd by` \
		`# default, emitting a qt_resourceFeatureZstd reference the target` \
		`# QtCore (built without zstd) does not provide -> link fails.  Force` \
		`# zlib for all AUTORCC-processed resources.  Explicit Qt6::rcc calls` \
		`# in a few components need --no-zstd patched in separately.` \
		-DCMAKE_AUTORCC_OPTIONS=--no-zstd \
		`# ECM install dirs for Qt plugins and QML modules: see kf6_cmake.` \
		-DKDE_INSTALL_QTPLUGINDIR=plugins -DKDE_INSTALL_QMLDIR=qml \
		`# Configuration in /etc, where XDG_CONFIG_DIRS (/etc/xdg) looks.` \
		`# GNUInstallDirs (LXQt) maps prefix /usr to /etc by itself; ECM's` \
		`# KDEInstallDirs does not, and put plasma-workspace's autostart` \
		`# entries and plasma-applications.menu under /usr/etc -- so` \
		`# KService found no menu, the launcher listed no applications and` \
		`# task bar buttons had no icons.` \
		-DKDE_INSTALL_SYSCONFDIR=/etc \
		-DBUILD_SHARED_LIBS=$BSL -DBUILD_TESTING=OFF \
		"$@"
}

# KF6 framework cross-build: cross_cmake plus the flags every KDE Framework
# needs on this target.
#   KF_IGNORE_PLATFORM_CHECK=TRUE  — ECM's platform allowlist has no MINIX.
#   BUILD_PYTHON_BINDINGS=OFF      — no shiboken/python cross-tooling here.
#   KDE_INSTALL_QMLDIR=qml, KDE_INSTALL_QTPLUGINDIR=plugins (set in cross_cmake,
#     which non-KF6 KDE projects like layer-shell-qt use directly) -- we install
#     KF6 into the SAME prefix as Qt, whose QML modules live in <prefix>/qml and
#     plugins in <prefix>/plugins (target qtbase: QT_INSTALL_QML="qml",
#     QT_INSTALL_PLUGINS="plugins").  ECM otherwise asks the HOST qtpaths
#     (KDE_INSTALL_USE_QT_SYS_PATHS; here openSUSE's lib64/qt6/...), which
#     splits the QML import path, so neither the QML engine nor qmlcachegen
#     finds the frameworks' modules when building the next one up the stack.
#     It also puts every KF6/Plasma plugin (KIO workers, applets, kded modules,
#     Qt QPA shell integrations) where the target Qt never looks.
#     PLUGINDIR derives from QTPLUGINDIR.  (KDE_INSTALL_LIBDIR already resolves
#     to lib for this target, matching Qt, so libs need no override.)
#   MINIX_EXTRA_STANDARD_LIBRARIES=-lintl — KF6 executables (kconfig_compiler,
#     etc.) link Qt6Core, whose static interface drags in libglib-2.0.a; GLib's
#     g_dngettext/glib_gettext call gettext/bindtextdomain, which on MINIX live
#     in libintl (a static archive, so it must follow its callers on the link
#     line).  Harmless for the frameworks that build no executable.  A framework
#     needing more (e.g. the full GLib stack) overrides via its own -D… in "$@".
#   KF6_HOST_TOOLING — frameworks with .kcfg files run kconfig_compiler at BUILD
#     time; our target kconfig_compiler is a MINIX binary that can't run on the
#     build host.  build_host_tools() installs a NATIVE kconfig_compiler under
#     $WORK/host-tools; KF6ConfigConfig.cmake, when CMAKE_CROSSCOMPILING, picks
#     the host tool up from KF6_HOST_TOOLING instead of the sysroot one.
kf6_cmake() { # $1=srcdir ; $2..=extra -D flags (override the defaults)
	local src="$1"; shift
	local ht="" d
	for d in "$WORK/host-tools/lib64/cmake" "$WORK/host-tools/lib/cmake"; do
		[ -d "$d" ] && { ht="$d"; break; }
	done
	cross_cmake "$src" \
		-DKF_IGNORE_PLATFORM_CHECK=TRUE \
		-DBUILD_PYTHON_BINDINGS=OFF \
		-DMINIX_EXTRA_STANDARD_LIBRARIES=-lintl \
		${ht:+-DKF6_HOST_TOOLING="$ht"} \
		"$@"
}

build_host_tools() {
	# Native (build-host) KF6 code-generation tools that cross-builds must RUN at
	# build time.  Currently just kconfig_compiler (every framework with a .kcfg).
	# Built with the host compiler + host Qt6; ECM is noarch, taken from the
	# target install.  Installed under $WORK/host-tools and wired into cross-builds
	# via KF6_HOST_TOOLING in kf6_cmake.  QML/DBus off -- the compiler needs
	# neither, and it keeps the host dependency surface minimal.
	local tarball top src
	tarball=$(fetch kconfig)
	top=$(tar -tf "$tarball"); top=${top%%/*}
	rm -rf "$WORK/host-src"; mkdir -p "$WORK/host-src"
	tar -xf "$tarball" -C "$WORK/host-src"
	src="$WORK/host-src/$top"
	rm -rf "$WORK/host-kconfig-b"
	cmake -S "$src" -B "$WORK/host-kconfig-b" -GNinja \
		-DCMAKE_INSTALL_PREFIX="$WORK/host-tools" \
		-DCMAKE_PREFIX_PATH="$DESTDIR/usr/share/ECM" \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
		-DKF_IGNORE_PLATFORM_CHECK=TRUE -DBUILD_PYTHON_BINDINGS=OFF \
		-DKCONFIG_USE_DBUS=OFF -DKCONFIG_USE_QML=OFF
	ninja -C "$WORK/host-kconfig-b" -j"$JOBS"
	# CMAKE_INSTALL_PREFIX is absolute ($WORK/host-tools) and the driver exports
	# DESTDIR for the cross-component installs, so DESTDIR must be unset here or
	# ninja prepends it ($DESTDIR/$WORK/host-tools/...) and $WORK/host-tools stays
	# empty -- which silently disables KF6_HOST_TOOLING (same reason build_qtbase
	# installs with env -u DESTDIR).
	env -u DESTDIR ninja -C "$WORK/host-kconfig-b" install
}

ensure_wayland_scanner_data() {
	# Wayland-protocol codegen (plasmaquick, KWayland, libkscreen, ...) finds the
	# core wayland.xml via ECM's FindWayland -> pkg_get_variable(wayland-scanner
	# pkgdatadir).  The MINIX wayland sysroot ships libwayland but neither a
	# wayland-scanner.pc nor the core share/wayland/wayland.xml, so Wayland_DATADIR
	# comes back empty.  Provision both from qtwayland's bundled copy (version-
	# matched) if absent -- idempotent, and really a gap in the base wayland port.
	if [ ! -f "$DESTDIR/usr/share/wayland/wayland.xml" ]; then
		mkdir -p "$DESTDIR/usr/share/wayland"
		cp "$DESTDIR/usr/share/qt6/wayland/protocols/wayland/wayland.xml" \
			"$DESTDIR/usr/share/wayland/wayland.xml"
	fi
	if [ ! -f "$DESTDIR/usr/lib/pkgconfig/wayland-scanner.pc" ]; then
		cat > "$DESTDIR/usr/lib/pkgconfig/wayland-scanner.pc" <<-PC
			prefix=/usr
			datarootdir=\${prefix}/share
			pkgdatadir=\${datarootdir}/wayland
			bindir=\${prefix}/bin

			Name: Wayland Scanner
			Description: Wayland scanner
			Version: 1.22.0
		PC
	fi
}

CXXDEF="-D__minix=3 -D__minix__=3 -D__ELF__=1 -D_NETBSD_SOURCE"
# libqtxdg's GIO/mime backend drags in the whole GLib stack (and pcre2/intl via
# GLib); any executable that links the static libqtxdg must resolve them at the
# end of its link line.  MINIX_EXTRA_STANDARD_LIBRARIES puts them there.
GLIBLIBS="-lgio-2.0 -lgobject-2.0 -lgmodule-2.0 -lglib-2.0 -lintl -lpcre2-8 -lz"

# ---------------------------------------------------------------------------
# Component builds — see external/<pkg>/README.md for the reasoning behind each.
# ---------------------------------------------------------------------------

build_pcre2() {
	# glib needs pcre2 in the sysroot; PIC so anything downstream can go in a .so.
	# Built with the BASE MINIX toolchain, NOT cross_cmake — cross_cmake points at
	# Qt's qt.toolchain.cmake, which does not exist until qtbase is installed, and
	# pcre2 is built before Qt.
	# TODO(verify): pcre2 has no external/pcre2 README — version 10.44 and this
	# flag set are inferred.  Confirm the version glib 2.80.5 was built against.
	local s; s=$(extract pcre2)
	rm -rf "$WORK/pcre2-b"; mkdir -p "$WORK/pcre2-b"
	( cd "$WORK/pcre2-b" && cmake "$s" -GNinja \
		-DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE" \
		-DMINIX_NO_STAGING=1 -DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=$BSL \
		-DPCRE2_BUILD_TESTS=OFF -DPCRE2_BUILD_PCRE2GREP=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_glib() {
	# meson; see external/glib/README.md.  Patch is -p0 from external/glib.
	local s; s=$(extract glib)
	( cd "$s" && apply_patch "$EXT/glib/patches/01-glib-minix.patch" )
	( cd "$s" && apply_patch "$EXT/glib/patches/02-giounix-kqueue-udata.patch" )
	( cd "$s" && apply_patch "$EXT/glib/patches/03-no-kqueue-filemonitor.patch" )
	( cd "$s" && apply_patch "$EXT/glib/patches/04-gio-no-kqueue.patch" )
	# Generate the meson cross file from the committed template (meson has no env
	# substitution, so the paths are filled in here).
	local xfile="$WORK/glib-minix-cross.ini"
	# @MINIX_EXE_STATIC@ becomes '-static', (static model) or nothing (shared).
	local exe_static="" libkind=shared
	is_shared || { exe_static="'-static', "; libkind=static; }
	sed -e "s#@MINIX_TOOLS@#$TOOLDIR/bin#g" -e "s#@MINIX_SYSROOT@#$DESTDIR#g" \
		-e "s#@MINIX_EXE_STATIC@#$exe_static#g" \
		"$EXT/glib/minix-cross.ini" > "$xfile"
	rm -rf "$WORK/glib-b"
	# Scope the sysroot pkg-config env to a subshell: exporting it into the whole
	# script leaks into later NATIVE builds (wayland-protocols' meson, ECM's
	# cmake) and points their host pkg-config at the sysroot, where host tools
	# like wayland-scanner do not exist -> "wayland-scanner found: NO".
	(
		export PKG_CONFIG_LIBDIR="$DESTDIR/usr/lib/pkgconfig"
		export PKG_CONFIG_SYSROOT_DIR="$DESTDIR"
		# Static model only, prefer_static: the cross file forces -static, but
		# meson otherwise resolves dependency('libffi') et al to the shared .so
		# (an absolute path), which lld then refuses to link statically.  Make
		# meson pick the static archive for every dependency, matching -static.
		local prefer_static=false
		is_shared || prefer_static=true
		meson setup "$WORK/glib-b" "$s" --cross-file "$xfile" \
			--default-library=$libkind -Dprefer_static=$prefer_static \
			-Dtests=false -Dintrospection=disabled -Dman-pages=disabled \
			-Dnls=disabled -Dlibmount=disabled -Dselinux=disabled -Dxattr=false
		ninja -C "$WORK/glib-b" -j"$JOBS"
		DESTDIR="$DESTDIR" ninja -C "$WORK/glib-b" install
	)
}

build_dbus() {
	# Two builds: (1) the daemon + shared libdbus-1.so, (2) a static libdbus-1.a
	# for linking into Qt (-dbus-linked).  See external/dbus/README.md.
	# The flags are passed as an array so args that contain spaces
	# (-DCMAKE_C_STANDARD_LIBRARIES="-lpthread -lexecinfo") stay single args.
	local s; s=$(extract dbus)
	local common=(
		-DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE" -DMINIX_NO_STAGING=1
		-DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_SYSCONFDIR=/etc
		-DCMAKE_INSTALL_LOCALSTATEDIR=/var -DCMAKE_BUILD_TYPE=Release
		-DCMAKE_C_STANDARD_LIBRARIES="-lpthread -lexecinfo"
		-DCMAKE_C_FLAGS="$CXXDEF -DHAVE_UNPCBID=1"
		# Override the toolchain's -static EXE flags: the dbus DAEMON links its
		# own libdbus-1.so, and -static cannot link a shared object ("attempted
		# static link of dynamic object").  dbus-daemon is a plain C program with
		# no Qt/thread_local, so a dynamic link runs fine on MINIX.
		-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld\ -L"$DESTDIR"/usr/lib\ -Wl,-z,noseparate-code\ -Wl,-z,norelro\ -Wl,--no-rosegment
		-DDBUS_BUILD_TESTS=OFF -DDBUS_ENABLE_XML_DOCS=OFF
		-DDBUS_ENABLE_DOXYGEN_DOCS=OFF -DDBUS_WITH_GLIB=OFF
		-DENABLE_SYSTEMD=OFF -DDBUS_SESSION_SOCKET_DIR=/tmp
	)
	rm -rf "$WORK/dbus-b"; mkdir -p "$WORK/dbus-b"
	( cd "$WORK/dbus-b" && cmake "$s" -GNinja "${common[@]}" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
	# The shared model links Qt against libdbus-1.so; only static needs an archive.
	is_shared && return 0
	# static archive.  dbus hardcodes add_library(dbus-1 SHARED); flip it to
	# STATIC with sed rather than the committed patch, whose context (a blank
	# line before add_library) does not match dbus 1.16.2's CMakeLists.
	( cd "$s" && sed -i 's/add_library(dbus-1 SHARED/add_library(dbus-1 STATIC/' dbus/CMakeLists.txt )
	rm -rf "$WORK/dbus-static-b"; mkdir -p "$WORK/dbus-static-b"
	( cd "$WORK/dbus-static-b" && cmake "$s" -GNinja "${common[@]}" -DBUILD_SHARED_LIBS=OFF \
		&& ninja -j"$JOBS" dbus-1 && cp lib/libdbus-1.a "$DESTDIR/usr/lib/" )
}

build_qtbase() {
	# The big one; see external/qt6/README.md.  Static, dbus-linked, and
	# concurrent ON (lxqt-panel's wlroots backend needs it — the README notes
	# the base recipe had it off).
	local s; s=$(extract qtbase)
	( cd "$s" && for p in "$QT6DIR"/patches/*.patch; do apply_patch "$p"; done
	  cp -r "$QT6DIR/mkspecs/minix-clang" mkspecs/ )
	rm -rf "$WORK/qtbase-b"
	# xkbcommon: Qt's Wayland keyboard handler (keyboard_key) turns evdev
	# keycodes into keysyms and text through xkbcommon.  Without the feature it
	# takes its "xkbcommon not available, not performing key mapping" path and
	# drops every keystroke -- no Qt app on the desktop can be typed into, the
	# terminal included.  libxkbcommon is already in the sysroot (wlcompd links
	# it), but Qt's WrapXkbcommon only finds it when pkg-config is aimed there.
	# Do that in a subshell, like the glib build above, so the sysroot
	# pkg-config env does not leak into the native tool builds that follow.
	#
	# FEATURE_network=ON: QtNetwork was off while only LXQt (which needs no
	# network) was built; KIO -- a hard dependency of plasma-workspace --
	# requires it, so it goes on now.  MINIX has BSD sockets, getaddrinfo and
	# res_* in libc, so QtNetwork's core builds.
	#
	# FEATURE_sql + sql_sqlite ON (system_sqlite=OFF -> Qt's bundled SQLite, no
	# external dep): Qt6Sql is a hard dep of several Plasma pieces (Plasma5Support,
	# PlasmaActivitiesStats, plasma-workspace itself).
	#
	# FEATURE_ssl + openssl_linked ON: KIO's core assumes Qt has SSL -- 23 files
	# use QSsl* (cert management, SSL error UI, kssld, http/ftp workers), none
	# guarded by QT_CONFIG(ssl) -- so without it KIO (hence libplasma) cannot build.
	# MINIX ships static libssl.a/libcrypto.a + headers (OpenSSL 3).  openssl_linked
	# (not plain openssl) links OpenSSL at build time rather than dlopen'ing it,
	# which is required for a static Qt; OPENSSL_USE_STATIC_LIBS makes find_package
	# pick the .a (so Qt6Network's link interface references libssl.a/libcrypto.a,
	# not the .so -- no "static link of dynamic object" landmine for consumers).
	#
	# FEATURE_gssapi=OFF: Qt auto-detects the host Heimdal GSSAPI and would put
	# GSSAPI::GSSAPI (-> libgssapi.so) in Qt6Network's link interface, which every
	# static Network consumer then inherits -- and libgssapi's Heimdal chain has
	# no complete static form on MINIX (no libhcrypto.a/libresolv.a), so the
	# static link fails ("attempted static link of dynamic object libgssapi.so").
	# GSSAPI only provides SPNEGO/Kerberos HTTP "Negotiate" auth, which the desktop
	# does not use; turning it off keeps QtNetwork self-contained for static links.
	#
	# Shared model: link libssl/libcrypto/libdbus-1 as .so.  dbus stays "linked"
	# (no dlopen of libdbus at runtime): it's simpler and costs nothing.
	local ssl_static=ON dbus_lib="$DESTDIR/usr/lib/libdbus-1.a"
	if is_shared; then ssl_static=OFF; dbus_lib="$DESTDIR/usr/lib/libdbus-1.so"; fi
	(
		export PKG_CONFIG_LIBDIR="$DESTDIR/usr/lib/pkgconfig"
		export PKG_CONFIG_SYSROOT_DIR="$DESTDIR"
		cmake -S "$s" -B "$WORK/qtbase-b" -GNinja \
			-DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE" \
			-DQT_HOST_PATH="$QT_HOST_PATH" \
			-DQT_QMAKE_TARGET_MKSPEC=minix-clang \
			-DMINIX_NO_STAGING=1 -DCMAKE_INSTALL_PREFIX="$DESTDIR/usr" \
			-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=$BSL \
			-DINPUT_opengl=no -DINPUT_egl=no -DINPUT_xcb=no -DINPUT_dbus=no \
			-DINPUT_glib=no -DINPUT_icu=no -DINPUT_fontconfig=no \
			-DINPUT_harfbuzz=qt -DINPUT_pcre=qt -DINPUT_libpng=qt -DINPUT_libjpeg=qt \
			-DINPUT_zlib=system -DINPUT_freetype=system \
			-DFEATURE_libudev=OFF -DFEATURE_evdev=OFF -DFEATURE_libinput=OFF \
			-DFEATURE_testlib=OFF \
			-DFEATURE_sql=ON -DFEATURE_sql_sqlite=ON -DFEATURE_system_sqlite=OFF \
			-DFEATURE_network=ON \
			-DFEATURE_ssl=ON -DFEATURE_openssl=ON -DFEATURE_openssl_linked=ON \
			-DOPENSSL_ROOT_DIR="$DESTDIR/usr" -DOPENSSL_USE_STATIC_LIBS=$ssl_static \
			-DFEATURE_gssapi=OFF \
			-DFEATURE_printsupport=OFF \
			-DFEATURE_xkbcommon=ON -DFEATURE_xkbcommon_x11=OFF \
			-DFEATURE_dbus_linked=ON -DDBus1_LIBRARY="$dbus_lib" \
			-DFEATURE_concurrent=ON \
			-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF
	)
	ninja -C "$WORK/qtbase-b" -j"$JOBS"
	# The install prefix is absolute ($DESTDIR/usr), so DESTDIR must NOT be in
	# the environment or cmake prepends it again ($DESTDIR/$DESTDIR/usr/...).
	# The driver exports DESTDIR for its own use, so unset it just here.
	env -u DESTDIR ninja -C "$WORK/qtbase-b" install
}

build_qtsvg() {
	# Qt6Svg module (libqtxdg needs it).  Same cross toolchain as qtbase.
	# TODO(verify): flag set inferred — a Qt submodule usually just needs the
	# toolchain file + host path + install prefix.
	local s; s=$(extract qtsvg)
	rm -rf "$WORK/qtsvg-b"
	# Install via a plain /usr prefix + DESTDIR (like the LXQt consumers), NOT an
	# absolute CMAKE_INSTALL_PREFIX: qtsvg goes through Qt's qt.toolchain.cmake,
	# which layers its own staging on top, so an absolute prefix doubles the path
	# ($DESTDIR/$DESTDIR/usr/...) even with MINIX_NO_STAGING.
	cmake -S "$s" -B "$WORK/qtsvg-b" -GNinja \
		-DCMAKE_TOOLCHAIN_FILE="$DESTDIR/usr/lib/cmake/Qt6/qt.toolchain.cmake" \
		-DQT_HOST_PATH="$QT_HOST_PATH" \
		-DMINIX_NO_STAGING=1 -DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=$BSL \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF
	ninja -C "$WORK/qtsvg-b" -j"$JOBS"
	DESTDIR="$DESTDIR" ninja -C "$WORK/qtsvg-b" install
}

build_qtshadertools() {
	# Qt6ShaderTools — QtQuick's build compiles its built-in scene-graph shaders
	# with qsb (from this module) even when only the software backend will run,
	# so qtdeclarative needs it present first.  Same cross recipe as qtsvg: a
	# plain /usr prefix + DESTDIR via qt.toolchain.cmake (an absolute prefix
	# doubles under Qt's staging).  Host qsb comes from QT_HOST_PATH.
	local s; s=$(extract qtshadertools)
	rm -rf "$WORK/qtshadertools-b"
	cmake -S "$s" -B "$WORK/qtshadertools-b" -GNinja \
		-DCMAKE_TOOLCHAIN_FILE="$DESTDIR/usr/lib/cmake/Qt6/qt.toolchain.cmake" \
		-DQT_HOST_PATH="$QT_HOST_PATH" \
		-DMINIX_NO_STAGING=1 -DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=$BSL \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF
	ninja -C "$WORK/qtshadertools-b" -j"$JOBS"
	DESTDIR="$DESTDIR" ninja -C "$WORK/qtshadertools-b" install
}

build_qtdeclarative() {
	# Qt6Qml + Qt6Quick — the QML engine and scene graph.  This is the spike for
	# a KDE/Plasma target (Plasma's shell is all QtQuick).  MINIX has no GPU, so
	# at RUNTIME the app must use the software scene-graph backend
	# (QT_QUICK_BACKEND=software), which is QPainter-based and always built in;
	# nothing GPU-specific is needed at build time beyond qtshadertools (above).
	# qtbase was configured -DINPUT_opengl=no, so QtQuick builds without GL.
	local s; s=$(extract qtdeclarative)
	# MINIX recognition for the bundled JavaScriptCore WTF/masm (OS(UNIX)); without
	# it the V4 engine's masm sources don't compile.  See the patch header.
	( cd "$s" && for p in "$QT6DIR"/patches-declarative/*.patch; do apply_patch "$p"; done )
	rm -rf "$WORK/qtdeclarative-b"

	# Wayland::Client / Wayland::Cursor shim.  qtdeclarative is a Qt-repo build, so
	# it sets QT_REPO_DEPENDENCIES and find_package(Qt6) eagerly pulls in qtbase's
	# Gui *wayland* plugin packages (xdg-shell/wl-shell/fullscreen-shell/bradient).
	# Each lists Qt6WaylandClient as a dependency, whose exported link interface
	# references the external targets Wayland::Client and Wayland::Cursor -- but
	# qtbase recorded an EMPTY third_party_deps for WaylandClient, so nothing
	# re-finds libwayland and those targets never exist at configure time, which is
	# a hard CMake error (set_target_properties on a missing link-interface target).
	# Ordinary consumers (the whole LXQt stack, a plain QtQuick app) never hit this:
	# the plugins carry SKIP_IF_PROJECT_NAME_NOT_IN_QT_REPO_DEPENDENCIES and are
	# skipped outside a Qt-repo build.  We don't need the wayland QPA plugin to
	# BUILD qtdeclarative at all -- it's pulled in only transitively -- so just
	# pre-create the two imported targets (pointing at the libwayland already in
	# destdir) before find_package(Qt6) runs, via CMAKE_PROJECT_INCLUDE_BEFORE.
	local shim="$WORK/qtdeclarative-b-wayland-shim.cmake"
	local wl_kind=STATIC wl_ext=a
	is_shared && { wl_kind=SHARED; wl_ext=so; }
	mkdir -p "$WORK"
	cat > "$shim" <<-SHIM
		# Auto-generated by build-desktop.sh build_qtdeclarative(); see the note there.
		foreach(_wl Client Cursor)
		  string(TOLOWER "\${_wl}" _wll)
		  if(NOT TARGET Wayland::\${_wl})
		    add_library(Wayland::\${_wl} $wl_kind IMPORTED)
		    set_target_properties(Wayland::\${_wl} PROPERTIES
		      IMPORTED_LOCATION "$DESTDIR/usr/lib/libwayland-\${_wll}.$wl_ext"
		      INTERFACE_INCLUDE_DIRECTORIES "$DESTDIR/usr/include")
		  endif()
		endforeach()
	SHIM

	cmake -S "$s" -B "$WORK/qtdeclarative-b" -GNinja \
		-DCMAKE_TOOLCHAIN_FILE="$DESTDIR/usr/lib/cmake/Qt6/qt.toolchain.cmake" \
		-DQT_HOST_PATH="$QT_HOST_PATH" \
		-DCMAKE_PREFIX_PATH="$DESTDIR/usr" \
		-DCMAKE_PROJECT_INCLUDE_BEFORE="$shim" \
		-DMINIX_NO_STAGING=1 -DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=$BSL \
		-DFEATURE_qml_network=ON \
		-DFEATURE_qml_jit=OFF \
		-DMINIX_EXTRA_STANDARD_LIBRARIES="-lintl" \
		-DQT_BUILD_TOOLS_BY_DEFAULT=OFF \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF
	# MINIX_EXTRA_STANDARD_LIBRARIES=-lintl: the target end-user tools (qml,
	# qmleasing) link GLib, which calls gettext/textdomain from libintl (not libc);
	# as a static archive libintl has to follow its callers on the link line.  The
	# libraries themselves are archives and don't link, so this only affects the
	# tool executables.
	#
	# The HOST qmlcachegen (via QT_HOST_PATH) compiles each module's .qml ahead of
	# time, so it MUST match the pinned target qtbase version exactly -- a newer
	# host emits AOT lookup tables referencing struct fields the target headers
	# lack, and the QML modules won't compile.  Keep host Qt6 and the manifest's
	# pinned version in lockstep (both 6.12.1 here).
	# qml_network=ON: QQmlEngine::networkAccessManager() and QML remote-resource
	# loading.  qtbase is built with FEATURE_network=ON, so the module is present.
	# KDE QML code (Kirigami's Icon, libplasma, ...) uses networkAccessManager()
	# unguarded -- it assumes qml_network is always available -- so leaving it off
	# breaks the whole Plasma QML stack at compile time.  qml_ssl stays off
	# automatically (qtbase has openssl off).
	# qml_jit=OFF: the V4 engine falls back to its bytecode interpreter (moth).
	# The JIT path drags in 3rdparty/masm, whose MINIX wtf stubs lack
	# cryptographicallyRandomNumber() (used for JIT constant blinding), so it
	# won't compile; and MINIX's W^X memory policy makes a code-gen JIT a poor
	# fit at runtime anyway.  The interpreter is the correct, portable choice.

	# The target end-user tools (qml, qmleasing) link Qt6::Gui's exported deps,
	# which qtbase records with their .so path (freetype/z/xkbcommon/dbus/rt).
	# Under the toolchain's -static that fails ("attempted static link of dynamic
	# object").  qtbase's export location is fixed, and Qt resets any .a preference
	# during find_package(Qt6), so rewrite those five references to the static
	# archive directly in the generated ninja file.  The Qt libraries are archives
	# that never link these, so only the tool executables are affected -- the libs
	# and QML modules are untouched.  The shared model links the .so, as recorded.
	if ! is_shared; then
		for _l in libz libfreetype libxkbcommon libdbus-1 librt; do
			sed -i "s#$DESTDIR/usr/lib/$_l.so#$DESTDIR/usr/lib/$_l.a#g" \
				"$WORK/qtdeclarative-b/build.ninja"
		done
	fi

	ninja -C "$WORK/qtdeclarative-b" -j"$JOBS"
	DESTDIR="$DESTDIR" ninja -C "$WORK/qtdeclarative-b" install
}

build_qt5compat() {
	# Qt6Core5Compat (QTextCodec, QStringConverter compat, QRegExp, ...).  A hard
	# dep of plasma-workspace (Core5Compat).  Plain Qt module.
	# FEATURE_iconv=OFF: Core5Compat's qiconvcodec (extended/legacy codecs) assumes
	# glibc's iconv(char**) prototype, but MINIX (NetBSD) iconv takes const char**,
	# so it doesn't compile.  Disabled -> Qt's built-in codecs (UTF-*/Latin-1, what
	# the desktop uses) still work; only the extra legacy encodings are dropped.
	local s; s=$(extract qt5compat)
	rm -rf "$WORK/qt5compat-b"
	cmake -S "$s" -B "$WORK/qt5compat-b" -GNinja \
		-DCMAKE_TOOLCHAIN_FILE="$DESTDIR/usr/lib/cmake/Qt6/qt.toolchain.cmake" \
		-DQT_HOST_PATH="$QT_HOST_PATH" \
		-DMINIX_NO_STAGING=1 -DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=$BSL \
		-DFEATURE_iconv=OFF \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF
	ninja -C "$WORK/qt5compat-b" -j"$JOBS"
	DESTDIR="$DESTDIR" ninja -C "$WORK/qt5compat-b" install
}

build_qtpositioning() {
	# Qt6Positioning (geolocation API); a plasma-workspace dep.  MINIX has no
	# geoclue/GPS backend, so only the core library + the API build (no positioning
	# source plugins) -- enough for plasma-workspace to link against.
	local s; s=$(extract qtpositioning)
	rm -rf "$WORK/qtpositioning-b"
	cmake -S "$s" -B "$WORK/qtpositioning-b" -GNinja \
		-DCMAKE_TOOLCHAIN_FILE="$DESTDIR/usr/lib/cmake/Qt6/qt.toolchain.cmake" \
		-DQT_HOST_PATH="$QT_HOST_PATH" \
		-DMINIX_NO_STAGING=1 -DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=$BSL \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF
	ninja -C "$WORK/qtpositioning-b" -j"$JOBS"
	DESTDIR="$DESTDIR" ninja -C "$WORK/qtpositioning-b" install
}

build_wayland-protocols() {
	# Data only (protocol XML + a .pc); a native meson install into the sysroot.
	# layer-shell-qt/lxqt-panel's FindWaylandProtocols reads pkgdatadir from
	# wayland-protocols.pc, and the toolchain's pkg-config searches only the
	# sysroot, so this must live there rather than being a host package.
	local s; s=$(extract wayland-protocols)
	rm -rf "$WORK/wayland-protocols-b"
	# Native meson build: its meson.build requires host wayland-scanner via
	# pkg-config (unconditionally, even with -Dtests=false).  Force host
	# pkg-config by clearing any sysroot pkg-config env that may be set, so it
	# resolves the host's wayland-scanner rather than looking in the sysroot.
	env -u PKG_CONFIG_LIBDIR -u PKG_CONFIG_SYSROOT_DIR -u PKG_CONFIG_PATH \
		meson setup "$WORK/wayland-protocols-b" "$s" --prefix=/usr -Dtests=false
	DESTDIR="$DESTDIR" ninja -C "$WORK/wayland-protocols-b" install
	# meson installs the .pc under share/pkgconfig, but the sysroot pkg-config
	# only searches lib/pkgconfig — copy it where FindWaylandProtocols looks.
	cp "$DESTDIR/usr/share/pkgconfig/wayland-protocols.pc" "$DESTDIR/usr/lib/pkgconfig/"
}

build_extra-cmake-modules() {
	# Native — ships only CMake modules.  See external/kf6/README.md.
	local s; s=$(extract extra-cmake-modules)
	rm -rf "$WORK/ecm-b"; mkdir -p "$WORK/ecm-b"
	( cd "$WORK/ecm-b" && cmake "$s" -GNinja -DCMAKE_INSTALL_PREFIX=/usr \
		-DBUILD_TESTING=OFF -DBUILD_HTML_DOCS=OFF -DBUILD_MAN_DOCS=OFF \
		&& DESTDIR="$DESTDIR" ninja install )
}

build_kcoreaddons() {
	# KF6 tier-1 and the base every other KF6/Plasma framework links.
	#   USE_DBUS=OFF — KCoreAddons' only Qt6::DBus use is KDBusAddons glue it can
	#     build without (a static plugin a static app can't dlopen anyway).
	#   KCOREADDONS_USE_QML=ON — the QML plugin (org.kde.coreaddons, used by
	#     Plasma QML) pulls in Qt6::Qml + Qt6::Network, both now in the sysroot
	#     (qtbase is built with FEATURE_network=ON).
	local s; s=$(extract kcoreaddons)
	# MINIX port fixes: ksdclock semaphoreTimedLock guard + kfilesystemtype
	# statvfs branch.  KF6 patches are id-scoped (NN-<id>-minix.patch) so each
	# framework applies only its own.
	( cd "$s" && for p in "$EXT/kf6"/patches/*kcoreaddons-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kca-b"; mkdir -p "$WORK/kca-b"
	( cd "$WORK/kca-b" && kf6_cmake "$s" \
		-DUSE_DBUS=OFF \
		-DKCOREADDONS_USE_QML=ON \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kconfig() {
	# KF6 tier-1.  Builds its own kconfig_compiler (a target binary; the host
	# version needed by downstream .kcfg codegen is a separate concern handled
	# when the first consumer needs it).  QML + DBus stay on (both in the sysroot):
	# the org.kde.config QML module is used by Plasma, and KConfigWatcher's
	# cross-process notification uses DBus, which MINIX has.
	local s; s=$(extract kconfig)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kconfig-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kconfig-b"; mkdir -p "$WORK/kconfig-b"
	( cd "$WORK/kconfig-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kxmlgui() {
	# KF6 tier-3: the XMLGUI / KMainWindow widget framework.  Pulls together
	# KConfig(Widgets) + KGlobalAccel + KIconThemes + KItemViews + KWidgetsAddons
	# + KWindowSystem + KI18n (all built).  WITH_X11=OFF (no X11 on MINIX).
	local s; s=$(extract kxmlgui)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kxmlgui-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kxmlgui-b"; mkdir -p "$WORK/kxmlgui-b"
	( cd "$WORK/kxmlgui-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kiconthemes() {
	# KF6 tier-3: KArchive + KColorScheme + KConfigWidgets + KGuiAddons + KI18n +
	# KWidgetsAddons + Qt Svg (all built).  Builds the org.kde.iconthemes QML
	# module too.  USE_BreezeIcons=OFF for now: it would hard-require the separate
	# breeze-icons data framework; icons aren't needed to validate the widget
	# stack, and breeze-icons is better added when assembling the real desktop.
	local s; s=$(extract kiconthemes)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kiconthemes-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kiconthemes-b"; mkdir -p "$WORK/kiconthemes-b"
	( cd "$WORK/kiconthemes-b" && kf6_cmake "$s" \
		-DUSE_BreezeIcons=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kglobalaccel() {
	# KF6 tier-2: KConfig + KCoreAddons + KCrash + KDBusAddons + KWindowSystem
	# (all built).  Global shortcut registration (D-Bus to the accel daemon).
	# WITH_X11=OFF (no X11 keygrab path on MINIX; shortcuts go via the compositor).
	local s; s=$(extract kglobalaccel)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kglobalaccel-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kglobalaccel-b"; mkdir -p "$WORK/kglobalaccel-b"
	( cd "$WORK/kglobalaccel-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kdbusaddons() {
	# KF6 tier-1-ish: Qt6::DBus (+Gui).  WITH_X11=OFF (KDBusAddons' only X11 use
	# is X11 startup-notification cleanup, absent on MINIX).
	local s; s=$(extract kdbusaddons)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kdbusaddons-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kdbusaddons-b"; mkdir -p "$WORK/kdbusaddons-b"
	( cd "$WORK/kdbusaddons-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kitemviews() {
	# KF6 tier-1-ish: Qt6::Widgets only (extra item views/models).  No KF deps.
	local s; s=$(extract kitemviews)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kitemviews-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kitemviews-b"; mkdir -p "$WORK/kitemviews-b"
	( cd "$WORK/kitemviews-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kcrash() {
	# KF6 tier-2: KCoreAddons + KWindowSystem.  WITH_X11=OFF (MINIX has no X11;
	# it defaults ON on UNIX and then find_package(X11 REQUIRED) fails).  The
	# 01-kcrash patch drops the Qt6::OpenGL (GL_RENDERER logging) and unconditional
	# Qt6Test deps, neither of which this qtbase has.  Backtrace uses libexecinfo,
	# resolved at consumer link time.
	local s; s=$(extract kcrash)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kcrash-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kcrash-b"; mkdir -p "$WORK/kcrash-b"
	( cd "$WORK/kcrash-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kconfigwidgets() {
	# KF6 tier-2: KAuth + KCodecs + KColorScheme + KConfig + KGuiAddons + KI18n +
	# KWidgetsAddons (all built).  First framework with .kcfg files, so it runs
	# the native kconfig_compiler via KF6_HOST_TOOLING (wired in kf6_cmake).
	local s; s=$(extract kconfigwidgets)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kconfigwidgets-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kconfigwidgets-b"; mkdir -p "$WORK/kconfigwidgets-b"
	( cd "$WORK/kconfigwidgets-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kauth() {
	# KF6 tier-2: KCoreAddons.  Both backends FAKE:
	#   KAUTH_BACKEND_NAME=FAKE       — no polkit on MINIX; the always-allow stub.
	#   KAUTH_HELPER_BACKEND_NAME=FAKE — otherwise KAuth builds kauth_backend_plugin
	#     and kauth_helper_plugin as SHARED MODULEs (.so), which (a) a static MINIX
	#     app can't dlopen and (b) fail to link anyway since our KF6AuthCore.a is
	#     not PIC.  FAKE skips both; KF6AuthCore.a still builds with the stub in.
	# Nothing on the desktop escalates privileges, so always-allow is correct.
	local s; s=$(extract kauth)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kauth-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kauth-b"; mkdir -p "$WORK/kauth-b"
	( cd "$WORK/kauth-b" && kf6_cmake "$s" \
		-DKAUTH_BACKEND_NAME=FAKE -DKAUTH_HELPER_BACKEND_NAME=FAKE \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kcolorscheme() {
	# KF6 tier-2: KConfig(Gui) + KGuiAddons + KI18n (all built).  Qt6::Gui.
	local s; s=$(extract kcolorscheme)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kcolorscheme-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kcolorscheme-b"; mkdir -p "$WORK/kcolorscheme-b"
	( cd "$WORK/kcolorscheme-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_ki18n() {
	# KF6 tier-1 localization (gettext-based).  Links libintl (the kf6_cmake
	# -lintl default covers it) and builds the org.kde.i18n QML module
	# (KLocalizedContext) since Qt6Qml/Quick are present.  iso-codes is optional
	# (country/language display names) and simply stays off if absent.
	local s; s=$(extract ki18n)
	( cd "$s" && for p in "$EXT/kf6"/patches/*ki18n-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/ki18n-b"; mkdir -p "$WORK/ki18n-b"
	( cd "$WORK/ki18n-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kwidgetsaddons() {
	# KF6 tier-1, Qt6::Widgets (extra widgets).  No KF deps, no QML.
	local s; s=$(extract kwidgetsaddons)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kwidgetsaddons-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kwidgetsaddons-b"; mkdir -p "$WORK/kwidgetsaddons-b"
	( cd "$WORK/kwidgetsaddons-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kguiaddons() {
	# KF6 tier-1, Qt6::Gui.  Both platform backends off:
	#   WITH_X11=OFF    — MINIX has no X11.
	#   WITH_WAYLAND=OFF — the Wayland backend (KModifierKeyInfo / shortcut
	#     inhibition) requires PlasmaWaylandProtocols and the org_kde_kwin_keystate
	#     protocol, which wlcompd does not implement, so it would be a no-op at
	#     runtime anyway.  KSystemClipboard then falls back to QClipboard, which
	#     works over wlcompd's standard wl_data_device clipboard.
	local s; s=$(extract kguiaddons)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kguiaddons-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kguiaddons-b"; mkdir -p "$WORK/kguiaddons-b"
	( cd "$WORK/kguiaddons-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF -DWITH_WAYLAND=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_karchive() {
	# KF6 tier-1, Qt6::Core + compression backends.  The sysroot has zlib, lzma
	# and bz2, so gzip/xz/bzip2 archives all work.  zstd is absent and KArchive
	# makes it REQUIRED by default (WITH_LIBZSTD=ON), so turn that off -- zstd
	# archives are rare in KDE/Plasma and the other backends cover the shell's
	# needs; a target libzstd can be added later if something wants it.
	local s; s=$(extract karchive)
	( cd "$s" && for p in "$EXT/kf6"/patches/*karchive-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/karchive-b"; mkdir -p "$WORK/karchive-b"
	( cd "$WORK/karchive-b" && kf6_cmake "$s" \
		-DWITH_LIBZSTD=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kcodecs() {
	# KF6 tier-1, pure Qt6::Core (character-set encoding/decoding).  No KF deps,
	# no QML.  Builds a kf6/kcodecs host-less data tool; plain kf6_cmake.
	local s; s=$(extract kcodecs)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kcodecs-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kcodecs-b"; mkdir -p "$WORK/kcodecs-b"
	( cd "$WORK/kcodecs-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kwindowsystem() {
	# X11 backend off (no X11).  The wayland backend is on: it is the
	# KF6WindowSystemKWaylandPlugin platform plugin plus the real KWaylandExtras
	# (xdg-activation tokens, window export).  Its codegen needs the core
	# wayland.xml (provisioned by ensure_wayland_scanner_data) as
	# ${Wayland_DATADIR}/wayland.xml, but it never finds Wayland itself: the
	# Wayland shim already has, through Qt's bundled FindWayland, which does not
	# set Wayland_DATADIR.  So it is passed explicitly.  The QML module (org.kde.kwindowsystem)
	# is on too: Plasma's Desktop.qml and Panel.qml import it, and without it
	# plasmashell creates neither the desktop nor the panel.  The X11-only
	# classes (KX11Extras, KWindowInfo, KStartupInfo, netwm) stay absent, and
	# plasma-workspace's users of them are guarded out.
	ensure_wayland_scanner_data
	local s; s=$(extract kwindowsystem)
	# Overwrite the X11-only KX11Extras with a standalone no-op stub, then let
	# 01-kwindowsystem-minix.patch compile + install it (see the patch header).
	# The no-op KWaylandExtras stub in the same directory is only for a build
	# with the wayland backend off; this one uses upstream's.
	cp "$EXT/kf6/kwindowsystem-x11stub/kx11extras.h"   "$s/src/kx11extras.h"
	cp "$EXT/kf6/kwindowsystem-x11stub/kx11extras.cpp" "$s/src/kx11extras.cpp"
	( cd "$s" && for p in "$EXT/kf6"/patches/*kwindowsystem-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kws-b"; mkdir -p "$WORK/kws-b"
	( cd "$WORK/kws-b" && cross_cmake "$s" \
		-DKF_IGNORE_PLATFORM_CHECK=TRUE \
		-DKWINDOWSYSTEM_X11=OFF -DKWINDOWSYSTEM_WAYLAND=ON -DKWINDOWSYSTEM_QML=ON \
		-DWayland_DATADIR="$DESTDIR/usr/share/wayland" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

# --- KF6 frameworks on the path to libplasma (6.3.5) -----------------------

build_kirigami() {
	# KF6 QML UI framework; provides KF6::KirigamiPlatform (Kirigami.Theme) that
	# KSvg and libplasma need.  No KF6 deps — only Qt Quick/QuickControls2/Svg/
	# Concurrent/ShaderTools (all built).  Shaders are compiled by the HOST qsb
	# via QT_HOST_PATH.  BUILD_SHARED_LIBS=OFF (from kf6_cmake) builds the QML
	# plugins static, as the static app model requires.
	local s; s=$(extract kirigami)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kirigami-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kirigami-b"; mkdir -p "$WORK/kirigami-b"
	( cd "$WORK/kirigami-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kcmutils() {
	# KF6 tier-5: KConfigModule (KCM) framework used by Plasma System Settings.
	# KF6 KIO/ItemViews/ConfigWidgets/CoreAddons/GuiAddons/I18n/XmlGui/
	# WidgetsAddons (all built) + Qt Widgets/Qml/Quick/QuickWidgets.
	# 01-kcmutils-minix.patch drops the unconditional Qt6Test dep (tests only).
	local s; s=$(extract kcmutils)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kcmutils-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kcmutils-b"; mkdir -p "$WORK/kcmutils-b"
	( cd "$WORK/kcmutils-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kio() {
	# KF6 tier-5: the KDE I/O framework; libplasma hard-requires it.  All its KF6
	# deps are built (Archive/Config/CoreAddons/I18n/Service/Solid/Crash/Bookmarks/
	# ColorScheme/Completion/GuiAddons/IconThemes/ItemViews/JobWidgets/
	# WidgetsAddons/WindowSystem + DBusAddons/Auth); KDED + ACL are optional and
	# absent.  Qt6Core5Compat is skipped (Qt >= 6.7); LibMount is Linux-only.
	#   WITH_X11=OFF  — no X11 on MINIX.
	#   WITH_WAYLAND=OFF — KIO's wayland integration only adds window-handle
	#     passing (xdg-foreign/activation) for helper dialogs; off for this first
	#     build to minimise variables.  Can be revisited when the desktop wants
	#     dialog/window association.
	#   BUILD_DESIGNERPLUGIN=OFF — KIO uses a plain option() (not the cross-aware
	#     cmake_dependent_option other frameworks use), so it stays ON under cross
	#     and hard-requires Qt6UiPlugin (qttools, not built).  Designer plugins are
	#     a dev-only convenience; off.
	# 01-kio-minix.patch drops the unconditional Qt6Test dep (tests only).
	local s; s=$(extract kio)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kio-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kio-b"; mkdir -p "$WORK/kio-b"
	( cd "$WORK/kio-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF -DWITH_WAYLAND=OFF -DBUILD_DESIGNERPLUGIN=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_solid() {
	# KF6 tier-2 hardware/device API; a KIO dependency.  Qt Xml/Gui/DBus + host
	# flex/bison (Predicate parser).  MINIX (CMAKE_SYSTEM_NAME=Minix) falls into
	# Solid's generic "BSDs and other Unix" branch, which builds the fstab +
	# upower + fakehw backends -- no Linux udev/udisks2 hotplug.  fstab uses the
	# BSD getmntinfo(3)/statvfs path, which MINIX provides; upower is a pure-DBus
	# client, inert without a upowerd (MINIX has none) but harmless.
	#
	# FLEX/BISON_EXECUTABLE pinned to the host: the Predicate parser is generated
	# at BUILD time, so flex/bison must be the build-host binaries.  CMAKE_PREFIX_
	# PATH=$DESTDIR/usr makes find_program pick up the MINIX *target* flex in the
	# sysroot (which can't run here) -- bison isn't in the sysroot so it's found on
	# the host fine; pin both for symmetry.
	local s; s=$(extract solid)
	( cd "$s" && for p in "$EXT/kf6"/patches/*solid-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/solid-b"; mkdir -p "$WORK/solid-b"
	( cd "$WORK/solid-b" && kf6_cmake "$s" \
		-DFLEX_EXECUTABLE=/usr/bin/flex -DBISON_EXECUTABLE=/usr/bin/bison \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kbookmarks() {
	# KF6 tier-3: KF6Config + KF6CoreAddons + KF6WidgetsAddons + Qt Widgets/Xml
	# (all built).  A KIO dependency.
	local s; s=$(extract kbookmarks)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kbookmarks-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kbookmarks-b"; mkdir -p "$WORK/kbookmarks-b"
	( cd "$WORK/kbookmarks-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kservice() {
	# KF6 tier-3: KF6Config + KF6CoreAddons + KF6I18n + Qt Xml (all built).
	# Cornerstone of KIO (service/mime/sycoca database).  Builds kbuildsycoca6
	# (a target runtime tool).  DocTools optional, off.
	local s; s=$(extract kservice)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kservice-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kservice-b"; mkdir -p "$WORK/kservice-b"
	( cd "$WORK/kservice-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_ksvg() {
	# KF6 tier-4 (Plasma-adjacent): KF6 Archive/Config/ColorScheme/CoreAddons/
	# GuiAddons + KF6::KirigamiPlatform (Kirigami.Theme) + Qt Quick/QuickControls2/
	# Svg.  Must build AFTER kirigami.
	local s; s=$(extract ksvg)
	( cd "$s" && for p in "$EXT/kf6"/patches/*ksvg-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/ksvg-b"; mkdir -p "$WORK/ksvg-b"
	( cd "$WORK/ksvg-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kdeclarative() {
	# KF6 tier-3: KF6I18n + KF6Config + KF6GuiAddons + KF6GlobalAccel +
	# KF6WidgetsAddons (all built) + Qt Qml/Quick.
	local s; s=$(extract kdeclarative)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kdeclarative-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kdeclarative-b"; mkdir -p "$WORK/kdeclarative-b"
	( cd "$WORK/kdeclarative-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kpackage() {
	# KF6 tier-2: KF6Archive + KF6I18n + KF6CoreAddons (DocTools optional, off).
	# Builds kpackagetool6 as a target binary; downstream build-time use of it
	# (a host kpackagetool) is a separate concern handled when a consumer needs it.
	local s; s=$(extract kpackage)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kpackage-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kpackage-b"; mkdir -p "$WORK/kpackage-b"
	( cd "$WORK/kpackage-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kjobwidgets() {
	# KF6 tier-3: KF6CoreAddons + KF6WidgetsAddons + KF6Notifications (all built).
	# WITH_X11=OFF: it defaults ON and pulls private/qtx11extras_p.h (QX11Info::
	# appUserTime() for focus-stealing prevention), absent on MINIX.  The source
	# guards that use under #if WITH_X11, so the option cleanly drops it.
	local s; s=$(extract kjobwidgets)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kjobwidgets-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kjobwidgets-b"; mkdir -p "$WORK/kjobwidgets-b"
	( cd "$WORK/kjobwidgets-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kcompletion() {
	# KF6 tier-2: KF6Codecs + KF6Config + KF6WidgetsAddons (all built).
	# BUILD_DESIGNERPLUGIN auto-off under cross-compile.
	local s; s=$(extract kcompletion)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kcompletion-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kcompletion-b"; mkdir -p "$WORK/kcompletion-b"
	( cd "$WORK/kcompletion-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_knotifications() {
	# KF6 tier-2: KF6Config + Qt Gui/DBus (both present).  Canberra (audio) is
	# made optional by 01-knotifications-minix.patch -- MINIX has no libcanberra,
	# so the DBus notification path is built and the audio backend compiled out.
	local s; s=$(extract knotifications)
	( cd "$s" && for p in "$EXT/kf6"/patches/*knotifications-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/knotifications-b"; mkdir -p "$WORK/knotifications-b"
	( cd "$WORK/knotifications-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_libplasma() {
	# The Plasma library (libPlasma + libPlasmaQuick + QML imports) -- the core of
	# a Plasma/KDE shell.  All 14 KF6 components + PlasmaActivities +
	# PlasmaWaylandProtocols + Qt WaylandClient are built.  WITHOUT_X11=ON (no X11
	# on MINIX).  QML modules (ecm_add_qml_module) build as static libs; any .so
	# MODULE plugins a static app can't dlopen are skipped by the minix patch.
	ensure_wayland_scanner_data
	# KF6_HOST_TOOLING (set by kf6_cmake) makes EVERY KF6 config with a host-tool
	# branch look in host-tools for its <Fw>Tool(ing)Targets.cmake.  We only build
	# a host kconfig_compiler, so KF6Package and KF6KCMUtils' configs fail the
	# include (KPACKAGE/KCMUTILS_TARGETSFILE-NOTFOUND).  Those files just declare
	# IMPORTED build-time tools (kpackagetool6, kcmdesktopfilegenerator) that
	# libplasma never invokes.  Copy the targets files (and their -noconfig
	# variants) into host-tools, plus the referenced binaries at the exact relative
	# paths the imported targets expect -- the targets files re-root _IMPORT_PREFIX
	# to host-tools and assert the binary EXISTS.  The binaries are the target
	# (MINIX) builds: they only need to exist here, never run.  A later Plasma
	# component that actually RUNS these tools will need real host builds of them.
	local htp
	for htp in "$WORK/host-tools/lib64/cmake:lib64" "$WORK/host-tools/lib/cmake:lib"; do
		local htc="${htp%%:*}"
		[ -d "$htc" ] || continue
		local ht="$WORK/host-tools" fw
		for fw in KF6Package KF6KCMUtils; do
			if ls "$DESTDIR/usr/lib/cmake/$fw/"*Tool*Targets*.cmake >/dev/null 2>&1; then
				mkdir -p "$htc/$fw"
				cp "$DESTDIR/usr/lib/cmake/$fw/"*Tool*Targets*.cmake "$htc/$fw/" 2>/dev/null || true
			fi
		done
		mkdir -p "$ht/bin" "$ht/libexec/kf6"
		# plasma-workspace RUNS these at build time (kpackagetool6 installs plasma
		# packages; kcmdesktopfilegenerator makes KCM .desktop files), so prefer the
		# host's own Linux builds -- the DESTDIR copies are MINIX binaries that
		# SIGSEGV on the host.  Fall back to the target binary (existence stub) only
		# if the host lacks the tool (then only libplasma's EXISTS check is served).
		if [ -x /usr/bin/kpackagetool6 ]; then cp /usr/bin/kpackagetool6 "$ht/bin/"
		else cp "$DESTDIR/usr/bin/kpackagetool6" "$ht/bin/" 2>/dev/null || true; fi
		local kcmgen
		for kcmgen in /usr/libexec/kf6/kcmdesktopfilegenerator \
		              /usr/lib64/libexec/kf6/kcmdesktopfilegenerator \
		              /usr/lib/libexec/kf6/kcmdesktopfilegenerator \
		              "$DESTDIR/usr/libexec/kf6/kcmdesktopfilegenerator"; do
			[ -x "$kcmgen" ] && { cp "$kcmgen" "$ht/libexec/kf6/"; break; }
		done
		break
	done
	local s; s=$(extract libplasma)
	( cd "$s" && for p in "$EXT/kf6"/patches/*libplasma-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/libplasma-b"; mkdir -p "$WORK/libplasma-b"
	# gzip_EXECUTABLE pinned to the host: the Breeze theme SVGs are gzipped to
	# .svgz at BUILD time, so gzip must be the build-host binary.  CMAKE_PREFIX_
	# PATH=$DESTDIR/usr otherwise makes find_program pick the MINIX *target* gzip
	# in the sysroot, which segfaults when run on the Linux host.
	( cd "$WORK/libplasma-b" && kf6_cmake "$s" \
		-DWITHOUT_X11=ON \
		-Dgzip_EXECUTABLE=/usr/bin/gzip \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

# --- plasma-workspace prerequisites (Plasma 6.3.5 components) --------------

# Generic KF6 framework cross-build: extract, apply any id-scoped MINIX patches,
# configure with kf6_cmake (+ any extra -D flags), build, install.  The
# plasma-workspace prerequisite frameworks below are all standard KDE Frameworks
# that need nothing beyond this; per-component quirks go in a *<id>-minix.patch.
kf6_component_build() { # $1=id ; $2..=extra cmake -D flags
	local id="$1"; shift
	local s; s=$(extract "$id")
	( cd "$s" && for p in "$EXT/kf6"/patches/*"$id"-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/$id-b"; mkdir -p "$WORK/$id-b"
	( cd "$WORK/$id-b" && kf6_cmake "$s" "$@" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

# plasma-workspace KF6 prerequisites (6.10.0).  Dependency-ordered in COMPONENTS.
build_kitemmodels()        { kf6_component_build kitemmodels; }
build_kunitconversion()    { kf6_component_build kunitconversion; }
# SONNET_NO_BACKENDS: the spell-check backends (hunspell/aspell/voikko) are .so
# MODULE plugins a static image can't dlopen, and sonnet FATAL_ERRORs if none is
# found.  Build the Sonnet core/ui libs with no backend (spell-check inert); the
# frameworks above it only need libSonnet{Core,Ui}.
build_sonnet()             { kf6_component_build sonnet -DSONNET_NO_BACKENDS=ON; }
build_attica()             { kf6_component_build attica; }
build_ksyntaxhighlighting() { kf6_component_build ksyntaxhighlighting; }
build_qrencode() {
	# libqrencode: the QR-code backend KF6Prison REQUIREs.  Pure-C static lib
	# (BUILD_SHARED_LIBS defaults off); build just the library -- no CLI tool
	# (needs libpng) and no PNG support.
	local s; s=$(extract qrencode)
	( cd "$s" && for p in "$EXT/kf6"/patches/*qrencode-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/qrencode-b"; mkdir -p "$WORK/qrencode-b"
	# CMAKE_POLICY_VERSION_MINIMUM: qrencode's cmake_minimum_required predates 3.5,
	# which modern CMake refuses; pin the policy version to configure anyway.
	( cd "$WORK/qrencode-b" && cross_cmake "$s" \
		-DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
		-DWITH_TOOLS=OFF -DWITH_TESTS=OFF -DWITHOUT_PNG=ON \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
	# libqrencode ships only a .pc; install a CMake package config so
	# find_package(QRencode) works in CONFIG mode for KF6Prison's static consumers.
	install -d "$DESTDIR/usr/lib/cmake/QRencode"
	install -m644 "$EXT/kf6/qrencode-cmake/QRencodeConfig.cmake" \
		"$DESTDIR/usr/lib/cmake/QRencode/QRencodeConfig.cmake"
}

# WITH_MULTIMEDIA=OFF: the barcode *scanner* needs Qt6Multimedia (not built);
# generation (via libqrencode) is what plasma-workspace uses.
build_prison()             { kf6_component_build prison -DWITH_MULTIMEDIA=OFF; }
build_knotifyconfig()      { kf6_component_build knotifyconfig; }
build_kded()               { kf6_component_build kded; }
build_kstatusnotifieritem() { kf6_component_build kstatusnotifieritem; }
# WITH_TEXT_TO_SPEECH=OFF: needs Qt6TextToSpeech (qtspeech, not built).
build_ktextwidgets()       { kf6_component_build ktextwidgets -DWITH_TEXT_TO_SPEECH=OFF; }
build_krunner()            { kf6_component_build krunner; }
build_kwallet()            { kf6_component_build kwallet; }
build_kparts()             { kf6_component_build kparts; }
build_knewstuff()          { kf6_component_build knewstuff; }

build_plasmaworkspace() {
	# The Plasma shell itself (plasmashell, ksmserver, krunner KCMs, applets, ...).
	# Large: 43 subdirs, several Linux subsystems stubbed (see docs/ROADMAP.md).
	local s; s=$(extract plasmaworkspace)
	( cd "$s" && for p in "$EXT/kf6"/patches/*plasmaworkspace-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	ensure_wayland_scanner_data
	rm -rf "$WORK/plasmaworkspace-b"; mkdir -p "$WORK/plasmaworkspace-b"
	# WITH_X11=OFF: no X11/XCB on MINIX (pure Wayland over wlcompd).  PLASMA_X11_
	# DEFAULT_SESSION stays off, so the X11 session/libs are never pulled in.
	( cd "$WORK/plasmaworkspace-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_plasmadesktop() {
	# plasma-desktop: the org.kde.plasma.desktop shell package plasmashell loads
	# (without it: "starting invalid corona"), the desktop/panel containments,
	# toolboxes, layout templates and core applets.  The MINIX patch builds that
	# subset; the KCMs (X11/ICU/xkbregistry/libwacom) are left out.  The input
	# KCM backends are KWin/X11-specific, so their options are off too.
	local s; s=$(extract plasmadesktop)
	( cd "$s" && for p in "$EXT/kf6"/patches/*plasmadesktop-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/plasmadesktop-b"; mkdir -p "$WORK/plasmadesktop-b"
	( cd "$WORK/plasmadesktop-b" && kf6_cmake "$s" \
		-DBUILD_KCM_TABLET=OFF \
		-DBUILD_KCM_MOUSE_KWIN_WAYLAND=OFF -DBUILD_KCM_MOUSE_X11=OFF \
		-DBUILD_KCM_TOUCHPAD_KWIN_WAYLAND=OFF -DBUILD_KCM_TOUCHPAD_X11=OFF \
		-DBUILD_DOC=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_startplasma() {
	# The MINIX Plasma session script (external/kf6/startplasma): sets up the
	# runtime dir, D-Bus, wlcompd and Plasma's environment, then runs
	# plasmashell.  In-tree, so no manifest row; a CMake project only so its
	# files reach install_manifest.txt.
	rm -rf "$WORK/startplasma-b"; mkdir -p "$WORK/startplasma-b"
	( cd "$WORK/startplasma-b" && cmake "$EXT/kf6/startplasma" -GNinja \
		-DCMAKE_INSTALL_PREFIX=/usr \
		&& DESTDIR="$DESTDIR" ninja install )
}

build_wlgreeter() {
	# The login screen wlgreetd(8) runs (minix/commands/wlgreeter): Qt Widgets
	# on a LayerShellQt overlay surface.  In-tree, so no manifest row.
	rm -rf "$WORK/wlgreeter-b"; mkdir -p "$WORK/wlgreeter-b"
	( cd "$WORK/wlgreeter-b" && cross_cmake "$SRCROOT/minix/commands/wlgreeter" \
		-DCMAKE_CXX_FLAGS="$CXXDEF" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_boost() {
	# Boost headers only, into the sysroot's include dir: kactivitymanagerd uses
	# the header-only Boost.Range (adaptors + algorithms) throughout.  Nothing is
	# compiled and nothing reaches the image (usr/include is not in the install
	# list).  Copied rather than installed with b2, which would build libraries.
	local s; s=$(extract boost)
	rm -rf "$DESTDIR/usr/include/boost"
	cp -R "$s/boost" "$DESTDIR/usr/include/boost"
}

build_kactivitymanagerd() {
	# The activity manager daemon.  plasmashell refuses to load its shell without
	# it ("Aborting shell load: The activity manager daemon (kactivitymanagerd)
	# is not running").  D-Bus-activated via org.kde.ActivityManager.service.
	kf6_component_build kactivitymanagerd
}

build_hicolor-icon-theme() {
	# The freedesktop fallback icon theme: only its index.theme and the empty
	# size directories.  Every theme falls back to hicolor, and applications
	# put their own icons there (qterminal's is hicolor/64x64/apps), but an
	# icon theme without an index.theme is skipped by Qt's lookup -- so
	# without this, those icons are never found and a task bar button for
	# the window stays blank.  Data only: a native meson install.
	local s; s=$(extract hicolor-icon-theme)
	rm -rf "$WORK/hicolor-icon-theme-b"
	meson setup "$WORK/hicolor-icon-theme-b" "$s" --prefix=/usr
	DESTDIR="$DESTDIR" ninja -C "$WORK/hicolor-icon-theme-b" install
}

build_breeze-icons() {
	# The Breeze icon theme.  Without it only hicolor is installed, so Plasma's
	# applets and the menus have no icons.  The theme is data (SVGs and symlinks)
	# and identical on every target, so it is built NATIVELY, like the host tools.
	# Its src/ subtree is left out: it compiles the KF6BreezeIcons library (all
	# icons in one Qt resource) with tools (qrcAlias) that must run during the
	# build, which a cross-built binary cannot do on the host.  Nothing here
	# links that library (kiconthemes is built with USE_BreezeIcons=OFF).  With
	# no library, its export set and cmake config go too.  WITH_ICON_GENERATION
	# is off (it needs python's lxml and the dark-icon tool from src/), so the
	# generated 24px monochrome variants are absent and the 22px ones are used.
	local s; s=$(extract breeze-icons)
	sed -i -e '/^add_subdirectory(src)$/d' \
	       -e '/^install(EXPORT KF6BreezeIconsTargets$/,/^)$/d' \
	       -e '/^install(FILES$/,/^)$/d' "$s/CMakeLists.txt"
	if grep -qE '^add_subdirectory\(src\)$|^install\(EXPORT|^install\(FILES$' \
	    "$s/CMakeLists.txt"; then
		die "breeze-icons: CMakeLists.txt no longer matches the edits in build_breeze-icons"
	fi
	rm -rf "$WORK/breeze-icons-b"
	cmake -S "$s" -B "$WORK/breeze-icons-b" -GNinja \
		-DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_PREFIX_PATH="$DESTDIR/usr/share/ECM" \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
		-DWITH_ICON_GENERATION=OFF -DBINARY_ICONS_RESOURCE=OFF
	ninja -C "$WORK/breeze-icons-b" -j"$JOBS"
	DESTDIR="$DESTDIR" ninja -C "$WORK/breeze-icons-b" install
}

build_kquickcharts() {
	# KF6 QML charts (org.kde.quickcharts); the notifications applet imports it.
	# Its charts are drawn by custom scene-graph shaders, which Qt Quick's
	# software renderer (the only one without OpenGL) does not run: the module
	# loads and the applets that use it work, but a chart itself stays empty.
	kf6_component_build kquickcharts
}

build_kirigami-addons() {
	# Extra Kirigami components (org.kde.kirigamiaddons.*); the application
	# launcher (Kickoff) imports them.  1.9.0 is the last release that accepts
	# KF 6.10 (1.10 requires KF 6.16).  It still includes ECMGenerateQDoc from
	# ECM 6.11, so external/kf6/cmake-compat supplies a no-op one (see there).
	kf6_component_build kirigami-addons \
		-DCMAKE_MODULE_PATH="$EXT/kf6/cmake-compat"
}

build_breeze() {
	# Plasma's Breeze: the widget style, colour schemes, cursors and the default
	# "Next" wallpaper, which the Breeze look-and-feel packages name and without
	# which the desktop is black.  Qt 6 only.  WITH_DECORATIONS=OFF: window
	# decorations are a KWin plugin (KDecoration3), and wlcompd draws its own.
	kf6_component_build breeze \
		-DBUILD_QT5=OFF -DBUILD_QT6=ON \
		-DWITH_DECORATIONS=OFF -DWITH_WALLPAPERS=ON
}

build_dbusstubs() {
	# Vendored stand-ins (external/kf6/dbus-stubs) for the KWinDBusInterface,
	# ScreenSaverDBusInterface and KScreenLocker cmake packages that
	# plasma-workspace requires but which upstream ships from kwin/kscreenlocker
	# -- neither built here.  Installs the D-Bus interface XML, the three config
	# packages, and a no-op PW::KScreenLocker (KSldApp) stub lib.  Not a tarball
	# component: the source is in-tree, so there is no manifest row.
	local s="$EXT/kf6/dbus-stubs"
	rm -rf "$WORK/dbusstubs-b"; mkdir -p "$WORK/dbusstubs-b"
	( cd "$WORK/dbusstubs-b" && cross_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_phonon() {
	# Phonon4Qt6: the multimedia abstraction API; a plasma-workspace dep.  Builds
	# the core library (no audio backend -- phonon-vlc/gstreamer are separate and
	# not built), enough for plasma-workspace to link Phonon::phonon4qt6.
	# PHONON_BUILD_QT5=OFF/QT6=ON; designer plugin off (needs qttools).
	local s; s=$(extract phonon)
	( cd "$s" && for p in "$EXT/kf6"/patches/*phonon-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/phonon-b"; mkdir -p "$WORK/phonon-b"
	# -lintl: phonon's tool exes (phononsettings) call gettext/bindtextdomain,
	# which live in libintl on MINIX (not libc); put it on the link line.
	( cd "$WORK/phonon-b" && cross_cmake "$s" \
		-DPHONON_BUILD_QT5=OFF -DPHONON_BUILD_QT6=ON \
		-DPHONON_BUILD_DESIGNER_PLUGIN=OFF -DPHONON_BUILD_DEMOS=OFF -DPHONON_BUILD_EXPERIMENTAL=OFF \
		-DMINIX_EXTRA_STANDARD_LIBRARIES=-lintl \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_libkscreen() {
	# KF6Screen: output/screen management; a plasma-workspace dep.  Qt Core/DBus/
	# Gui/WaylandClient + wayland (output-management protocol, no DRM).  The patch
	# drops Qt6Test and skips the .so output backends; the KF6::Screen library
	# (what plasma-workspace links) builds, output mgmt is backend-less at runtime.
	ensure_wayland_scanner_data
	local s; s=$(extract libkscreen)
	( cd "$s" && for p in "$EXT/kf6"/patches/*libkscreen-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/libkscreen-b"; mkdir -p "$WORK/libkscreen-b"
	( cd "$WORK/libkscreen-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_plasma5support() {
	# Plasma5Support: compat/support lib a plasma-workspace dep.  Qt Core/Gui/
	# Quick/Sql/Qml/Widgets + KF6 Config/CoreAddons/GuiAddons/I18n/Notifications/
	# Solid/Service/IdleTime/KIO + KSysGuard (all built).  NetworkManagerQt
	# (geolocation) optional, absent.
	local s; s=$(extract plasma5support)
	( cd "$s" && for p in "$EXT/kf6"/patches/*plasma5support-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	# WITH_X11=OFF: it defaults ON only for an X11 mouse data engine; no X11 on MINIX.
	rm -rf "$WORK/plasma5support-b"; mkdir -p "$WORK/plasma5support-b"
	( cd "$WORK/plasma5support-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_libksysguard() {
	# KSysGuard libs (process/sensors/systemstats); Plasma5Support REQUIREs its
	# ProcessCore/Process/Processes targets.  Qt DBus/Network/Widgets/Qml/Quick +
	# KF6 CoreAddons/Config/I18n/Auth/Service/Package/Solid (all built) + zlib.
	# 01-libksysguard patch drops unused NewStuff and adds a MINIX process backend
	# (enumeration stubbed; kill/renice real).  Sensor/systemstats subdirs that
	# read Linux /proc//sys are skipped on MINIX via the same patch if they block.
	local s; s=$(extract libksysguard)
	( cd "$s" && for p in "$EXT/kf6"/patches/*libksysguard-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/libksysguard-b"; mkdir -p "$WORK/libksysguard-b"
	( cd "$WORK/libksysguard-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kidletime() {
	# KF6 framework: user idle-time detection; a Plasma5Support dep.  WITH_X11=OFF
	# (no X11 on MINIX) and WITH_WAYLAND=OFF too: the idle backends are SHARED
	# MODULE (.so) plugins a static app can't dlopen (and they fail to link against
	# non-PIC static libs).  With no backend KF6IdleTime builds and links; idle
	# detection is a no-op at runtime (same as if the plugin couldn't be loaded) --
	# fine for bring-up (no screensaver/power idle triggers).
	local s; s=$(extract kidletime)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kidletime-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kidletime-b"; mkdir -p "$WORK/kidletime-b"
	( cd "$WORK/kidletime-b" && kf6_cmake "$s" \
		-DWITH_X11=OFF -DWITH_WAYLAND=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_qcoro() {
	# QCoro6: Qt coroutine support; a plasma-workspace dep (QCoro6::Core).  Plain
	# Qt/CMake lib, no KDE deps.  QtWebSockets support off (qtwebsockets not built);
	# examples/tests off.
	local s; s=$(extract qcoro)
	# qcoro_find_qt() drops every *Private component, assuming find_package(Qt6
	# COMPONENTS Qml) also brings in QmlPrivate.  Since Qt 6.9 the private modules
	# are separate packages, so QCoro6Qml/Quick then fail with "Qt::QmlPrivate
	# ... target was not found".  (A static Qt hid this because its link interface
	# pulled the private targets in as a side effect.)  Keep them as components.
	sed -i '/list(FILTER REQUIRED_QT_COMPONENTS EXCLUDE REGEX "Private\$\$")/d' \
		"$s/cmake/QCoroFindQt.cmake"
	grep -q 'EXCLUDE REGEX "Private' "$s/cmake/QCoroFindQt.cmake" \
		&& die "qcoro: QCoroFindQt.cmake Private-filter line not removed"
	rm -rf "$WORK/qcoro-b"; mkdir -p "$WORK/qcoro-b"
	# QCORO_WITH_QTTEST=OFF: QCoro's QtTest wrappers pull in Qt6Test, which our
	# qtbase is built without (FEATURE_testlib=OFF).  plasma-workspace only needs
	# QCoro6::Core.  QtWebSockets off too (qtwebsockets not built).
	( cd "$WORK/qcoro-b" && cross_cmake "$s" \
		-DQCORO_BUILD_EXAMPLES=OFF -DQCORO_BUILD_TESTING=OFF -DBUILD_TESTING=OFF \
		-DQCORO_WITH_QTWEBSOCKETS=OFF -DQCORO_WITH_QTTEST=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_plasma-activities-stats() {
	# Activity usage statistics (Qt Core/DBus/Sql + KF6Config + PlasmaActivities,
	# all built; Boost optional).  A plasma-workspace dep.  Uses Qt6Sql (SQLite).
	local s; s=$(extract plasma-activities-stats)
	( cd "$s" && for p in "$EXT/kf6"/patches/*plasma-activities-stats-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/pastats-b"; mkdir -p "$WORK/pastats-b"
	( cd "$WORK/pastats-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_kwayland() {
	# Qt wrappers around Wayland client/server protocols; a hard dep of
	# plasma-workspace (and libkscreen/kscreenlocker).  Qt Gui/Concurrent/
	# WaylandClient(Private) + wayland + WaylandProtocols + PlasmaWaylandProtocols
	# (all built).  Needs the host wayland-scanner + the provisioned wayland.xml.
	ensure_wayland_scanner_data
	local s; s=$(extract kwayland)
	( cd "$s" && for p in "$EXT/kf6"/patches/*kwayland-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/kwayland-b"; mkdir -p "$WORK/kwayland-b"
	( cd "$WORK/kwayland-b" && kf6_cmake "$s" \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_plasma-activities() {
	# Plasma's activities library; libplasma requires it.  ECM + Qt Core/DBus only.
	# PLASMA_ACTIVITIES_LIBRARY_ONLY=ON builds just libPlasmaActivities and skips
	# src/imports -- the QML import plugin (a .so a static app can't dlopen) and
	# the only thing that needs Boost::headers.  So no Boost dependency and no
	# doomed plugin: exactly what the static MINIX model needs.
	local s; s=$(extract plasma-activities)
	( cd "$s" && for p in "$EXT/kf6"/patches/*plasma-activities-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/plasma-activities-b"; mkdir -p "$WORK/plasma-activities-b"
	( cd "$WORK/plasma-activities-b" && kf6_cmake "$s" \
		-DPLASMA_ACTIVITIES_LIBRARY_ONLY=ON \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_plasma-wayland-protocols() {
	# Plasma's extra Wayland protocol XML + a cmake config; libplasma requires it
	# (>= 1.10.0).  Noarch data only -- no C++.  BUILD_TESTING=OFF skips its
	# WaylandScanner/Wayland finds.
	local s; s=$(extract plasma-wayland-protocols)
	rm -rf "$WORK/pwp-b"; mkdir -p "$WORK/pwp-b"
	( cd "$WORK/pwp-b" && cross_cmake "$s" -DKF_IGNORE_PLATFORM_CHECK=TRUE \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_layer-shell-qt() {
	local s; s=$(extract layer-shell-qt)
	# The patch is static-model only: it makes the layer-shell QPA plugin a static
	# archive for Q_IMPORT_PLUGIN and drops the QML bindings (written before
	# qtdeclarative was ported).  The shared model builds upstream as-is: the
	# plugin is a .so Qt dlopen()s from plugins/wayland-shell-integration, and
	# org.kde.layershell (which Plasma uses) is built.
	is_shared || ( cd "$s" && for p in "$EXT/kf6"/patches/*layer-shell-qt-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/lsq-b"; mkdir -p "$WORK/lsq-b"
	( cd "$WORK/lsq-b" && cross_cmake "$s" -DKF_IGNORE_PLATFORM_CHECK=TRUE \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_lxqt-build-tools() {
	# Native — CMake modules only.  See external/lxqt/README.md.
	local s; s=$(extract lxqt-build-tools)
	rm -rf "$WORK/lbt-b"; mkdir -p "$WORK/lbt-b"
	( cd "$WORK/lbt-b" && cmake "$s" -GNinja -DCMAKE_INSTALL_PREFIX=/usr \
		-DLXQT_ETC_XDG_DIR=/etc/xdg \
		&& DESTDIR="$DESTDIR" ninja install )
}

# libqtxdg / liblxqt and the other LXQt consumers share this shape.
lxqt_consumer() { # $1=id ; $2..=extra -D flags
	local id="$1"; shift
	local s; s=$(extract "$id")
	# Apply the component's patch if it has one.  Use `if`, not `[ -f ] && …`:
	# for a patchless component (menu-data, qtxdg-tools) the glob does not expand
	# and the `&&` chain would return 1, which `set -e` turns into a silent exit.
	( cd "$s" && for p in "$EXT/lxqt"/patches/*"$id"-minix.patch; do
		if [ -f "$p" ]; then apply_patch "$p"; fi; done )
	rm -rf "$WORK/$id-b"; mkdir -p "$WORK/$id-b"
	( cd "$WORK/$id-b" && cross_cmake "$s" \
		-DLXQT_ETC_XDG_DIR=/etc/xdg -DBUILD_DEV_UTILS=OFF \
		"$@" && ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_libqtxdg() {
	lxqt_consumer libqtxdg \
		-DMINIX_EXTRA_STANDARD_LIBRARIES="-lgio-2.0 -lgobject-2.0 -lgmodule-2.0 -lglib-2.0 -lintl -lpcre2-8 -lz" \
		-DQTXDGX_ICONENGINEPLUGIN_INSTALL_PATH=/usr/lib/qt6/plugins/iconengines
}
build_liblxqt() {
	# -DLXQT_NO_X11 activates the patch's guards around lxqtscreensaver's X11
	# XScreenSaver include (MINIX has no X11).  The CMakeLists only sets the
	# LXQT_HAS_X11 cmake var; the source guard is a separate compile define.
	lxqt_consumer liblxqt \
		-DBUILD_BACKLIGHT_LINUX_BACKEND=OFF \
		-DCMAKE_CXX_FLAGS="$CXXDEF -DLXQT_NO_KWINDOWSYSTEM -DLXQT_NO_X11"
}
# TODO(verify): the READMEs do not give explicit flag sets for these four; they
# are plain LXQt/Qt6 consumers, so the shared lxqt_consumer shape is used.
# Confirm against your working build (esp. any -D…=OFF the panel/session need).
build_lxqt-globalkeys() { lxqt_consumer lxqt-globalkeys -DCMAKE_CXX_FLAGS="$CXXDEF"; }
build_lxqt-menu-data()  { lxqt_consumer lxqt-menu-data  -DCMAKE_CXX_FLAGS="$CXXDEF"; }
# qtxdg-tools/lxqt-panel/lxqt-session link the static libqtxdg (or liblxqt), so
# they need the GLib stack on the final link line.
build_qtxdg-tools()     { lxqt_consumer qtxdg-tools     -DCMAKE_CXX_FLAGS="$CXXDEF" -DMINIX_EXTRA_STANDARD_LIBRARIES="$GLIBLIBS"; }
build_lxqt-panel() {
	# Only the plugins that work on MINIX/Wayland (per external/lxqt/README.md):
	# mainmenu, fancymenu, quicklaunch, showdesktop, spacer, worldclock, taskbar,
	# desktopswitch.  Every other plugin needs statgrab/lm_sensors/ALSA/libsysstat
	# /X11 (hard FATAL_ERROR if absent) or is a module-only plugin a static binary
	# cannot dlopen.
	lxqt_consumer lxqt-panel -DCMAKE_CXX_FLAGS="$CXXDEF -DLXQT_PANEL_NO_X11" \
		-DMINIX_EXTRA_STANDARD_LIBRARIES="$GLIBLIBS" \
		-DMAINMENU_PLUGIN=ON -DFANCYMENU_PLUGIN=ON -DQUICKLAUNCH_PLUGIN=ON \
		-DSHOWDESKTOP_PLUGIN=ON -DSPACER_PLUGIN=ON -DWORLDCLOCK_PLUGIN=ON \
		-DTASKBAR_PLUGIN=ON -DDESKTOPSWITCH_PLUGIN=ON \
		-DCOLORPICKER_PLUGIN=OFF -DCPULOAD_PLUGIN=OFF -DCUSTOMCOMMAND_PLUGIN=OFF \
		-DDIRECTORYMENU_PLUGIN=OFF -DDOM_PLUGIN=OFF -DKBINDICATOR_PLUGIN=OFF \
		-DMOUNT_PLUGIN=OFF -DSENSORS_PLUGIN=OFF -DQEYES_PLUGIN=OFF \
		-DNETWORKMONITOR_PLUGIN=OFF -DSYSSTAT_PLUGIN=OFF -DSTATUSNOTIFIER_PLUGIN=OFF \
		-DTRAY_PLUGIN=OFF -DVOLUME_PLUGIN=OFF -DBACKLIGHT_PLUGIN=OFF
}
# WITH_LIBUDEV=OFF: MINIX has no udev (the session only uses it for device-hotplug
# monitoring), and the option is REQUIRED-on by default.
build_lxqt-session()    { lxqt_consumer lxqt-session    -DCMAKE_CXX_FLAGS="$CXXDEF -DLXQT_SESSION_NO_X11" -DMINIX_EXTRA_STANDARD_LIBRARIES="$GLIBLIBS" -DWITH_LIBUDEV=OFF; }
# lxqt-about: a plain LXQt/Qt6 consumer (about dialog).  Links lxqt -> libqtxdg ->
# GLib, so it needs the GLib stack on the final link line like qterminal/session.
build_lxqt-about()      { lxqt_consumer lxqt-about      -DCMAKE_CXX_FLAGS="$CXXDEF" -DMINIX_EXTRA_STANDARD_LIBRARIES="$GLIBLIBS"; }
# lxqt-config: the Configuration Center.  Only the X11/KScreen-free modules build
# on MINIX -- the launcher (src), locale and file-associations.  Appearance pulls
# in liblxqt-config-cursor (X11 XCursor); input/monitor/brightness need X11 or
# KScreen.  Disable those via the upstream WITH_* options (no patch needed for
# that); the patch only registers the wayland QPA plugin in each built executable.
build_lxqt-config()     { lxqt_consumer lxqt-config     -DCMAKE_CXX_FLAGS="$CXXDEF" -DMINIX_EXTRA_STANDARD_LIBRARIES="$GLIBLIBS" \
	-DWITH_INPUT=OFF -DWITH_APPEARANCE=OFF -DWITH_MONITOR=OFF -DWITH_BRIGHTNESS=OFF \
	-DWITH_LOCALE=ON -DWITH_FILE_ASSOCIATIONS=ON; }

build_qtermwidget() {
	local s; s=$(extract qtermwidget)
	( cd "$s" && apply_patch "$EXT/lxqt/patches/06-qtermwidget-minix.patch" )
	rm -rf "$WORK/qtermwidget-b"; mkdir -p "$WORK/qtermwidget-b"
	( cd "$WORK/qtermwidget-b" && cross_cmake "$s" \
		-DMINIX_EXTRA_STANDARD_LIBRARIES="-lutil -lexecinfo -lelf" \
		-DCMAKE_CXX_FLAGS="$CXXDEF" \
		-DQTERMWIDGET_USE_UTEMPTER=OFF -DUSE_UTF8PROC=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}
build_qterminal() {
	local s; s=$(extract qterminal)
	( cd "$s" && apply_patch "$EXT/lxqt/patches/07-qterminal-minix.patch" )
	rm -rf "$WORK/qterminal-b"; mkdir -p "$WORK/qterminal-b"
	# BUILD_TESTS=OFF: qterminal gates find_package(Qt6 ... Test) on it, and we
	# built qtbase with FEATURE_testlib=OFF, so Qt6Test does not exist.
	# GLIBLIBS: qterminal links liblxqt -> libqtxdg -> GLib (g_dngettext etc.).
	# -lutil: qtermwidget's kpty uses openpty(3), which lives in libutil.
	( cd "$WORK/qterminal-b" && cross_cmake "$s" \
		-DCMAKE_PREFIX_PATH="$DESTDIR/usr" \
		-DMINIX_EXTRA_STANDARD_LIBRARIES="$GLIBLIBS -lutil -lexecinfo -lelf" \
		-DCMAKE_CXX_FLAGS="$CXXDEF" -DBUILD_TESTS=OFF \
		&& ninja -j"$JOBS" && DESTDIR="$DESTDIR" ninja install )
}

build_xdg-user-dirs() {
	# autotools; see external/xdg-user-dirs/README.md.
	local s; s=$(extract xdg-user-dirs)
	local T="$TOOLDIR/bin"
	( cd "$s" && \
	  CC="$T/x86_64-elf64-minix-clang" \
	  CFLAGS="-O2 $CXXDEF --sysroot=$DESTDIR" \
	  LDFLAGS="--sysroot=$DESTDIR $(is_shared || echo -static) -fuse-ld=lld -L$DESTDIR/usr/lib -Wl,-z,noseparate-code -Wl,-z,norelro -Wl,--no-rosegment" \
	  ./configure --host=x86_64-elf64-minix --build=x86_64-linux-gnu \
		--prefix=/usr --disable-nls --disable-documentation && \
	  make -j"$JOBS" LIBS="-lintl" && \
	  make DESTDIR="$DESTDIR" LIBS="-lintl" install )
}

# ---------------------------------------------------------------------------
# Prereqs + subcommands
# ---------------------------------------------------------------------------
# Which components will actually build this run.  RESUME skips the .done ones,
# so the prereq check below need only demand the tools those pending components
# use -- e.g. a resume run of the cmake-only KF6/Plasma stack needs no meson.
pending_components() {
	local c
	for c in $COMPONENTS; do
		if [ "${RESUME:-0}" = 1 ] && [ -f "$WORK/.done-$c" ]; then continue; fi
		echo "$c"
	done
}

check_prereqs() {
	local miss=0 t pending
	pending=" $(pending_components | tr '\n' ' ') "
	for t in curl tar sha256sum cmake ninja patch pkg-config; do
		command -v "$t" >/dev/null || { echo "missing host tool: $t" >&2; miss=1; }
	done
	# meson builds only glib and wayland-protocols; demand it just when one of
	# those is pending (not already stamped .done).
	case "$pending" in
		*" glib "*|*" wayland-protocols "*)
			command -v meson >/dev/null || { echo "missing host tool: meson" >&2; miss=1; } ;;
	esac
	# wayland-protocols' meson build needs the host wayland-scanner (via
	# pkg-config) at configure time.  openSUSE ships it in wayland-devel.
	case "$pending" in
		*" wayland-protocols "*)
			command -v wayland-scanner >/dev/null || pkg-config --exists wayland-scanner 2>/dev/null \
				|| { echo "missing host wayland-scanner — install it (openSUSE: 'zypper in wayland-devel')" >&2; miss=1; } ;;
	esac
	# host Qt of the exact qtbase version, for moc/rcc/uic via QT_HOST_PATH.
	# The tools live in Qt's libexec, which is lib64 on multilib distros
	# (openSUSE/Fedora) and lib elsewhere; ask qmake where, then fall back to
	# the usual candidates.
	local want libexec="" moc="" c
	want=$(manifest_field qtbase 2)
	if command -v qmake6 >/dev/null; then libexec=$(qmake6 -query QT_INSTALL_LIBEXECS 2>/dev/null)
	elif command -v qmake >/dev/null; then libexec=$(qmake -query QT_INSTALL_LIBEXECS 2>/dev/null); fi
	for c in "${libexec:+$libexec/moc}" \
	         "$QT_HOST_PATH/lib64/qt6/libexec/moc" "$QT_HOST_PATH/lib/qt6/libexec/moc" \
	         "$(command -v moc-qt6 2>/dev/null)" "$(command -v moc 2>/dev/null)"; do
		if [ -n "$c" ] && [ -x "$c" ]; then moc="$c"; break; fi
	done
	if [ -n "$moc" ]; then
		"$moc" --version 2>/dev/null | grep -q "$want" \
			|| echo "WARNING: host moc ($moc) is not Qt $want — the cross build needs a version-exact host Qt" >&2
	else
		echo "missing host Qt $want moc/rcc/uic — install it (openSUSE: 'zypper in qt6-base-devel') and/or set QT_HOST_PATH" >&2; miss=1
	fi
	# Qt6LinguistTools (lrelease/lupdate): the KF6/LXQt components process .po
	# translations through them at configure time via ECM.
	local lrel=""
	for c in "${libexec:+$libexec/lrelease}" \
	         "$QT_HOST_PATH/lib64/qt6/libexec/lrelease" "$QT_HOST_PATH/lib/qt6/libexec/lrelease" \
	         "$(command -v lrelease-qt6 2>/dev/null)" "$(command -v lrelease6 2>/dev/null)" "$(command -v lrelease 2>/dev/null)"; do
		if [ -n "$c" ] && [ -x "$c" ]; then lrel="$c"; break; fi
	done
	[ -n "$lrel" ] || { echo "missing host Qt LinguistTools (lrelease/lupdate) — install it (openSUSE: 'zypper in qt6-linguist-devel')" >&2; miss=1; }
	[ "$miss" = 0 ] || die "install the missing host prerequisites and retry"
}

cmd_checksums() {
	ALLOW_TOFILL=1
	local id p
	for id in $COMPONENTS; do
		# vendored (in-tree) components have no manifest row -- skip them
		[ -n "$(manifest_field "$id" 3)" ] || continue
		p=$(fetch "$id")
		printf '%-20s %s\n' "$id" "$(sha256sum "$p" | cut -d' ' -f1)"
	done
	echo "# paste the sha256 column into releasetools/desktop-sources.manifest" >&2
}

cmd_list() { for c in $COMPONENTS; do echo "$c $(manifest_field "$c" 2 || echo vendored)"; done; }

# Remove every desktop-installed file from DESTDIR, for a from-scratch rebuild
# (e.g. after switching MINIX_DESKTOP_LINK, whose leftover .a/.so and CMake
# package files would otherwise be picked up by the other model).  "Desktop
# file" = anything in DESTDIR that the base build did not record in METALOG,
# minus build.sh's own bookkeeping.  The install manifests can't be used for
# this because build dirs get recycled.  The removed files are tarred into
# $WORK first unless DESKTOP_CLEAN_BACKUP=0.  Also clears the RESUME stamps.
cmd_clean() {
	[ -n "${DESTDIR:-}" ] || die "DESTDIR is required"
	local metalog="$DESTDIR/METALOG" list n
	[ -f "$metalog" ] || die "no $metalog -- cannot tell base files from desktop files"
	list=$(mktemp)
	( cd "$DESTDIR" && find . -mindepth 1 \( -type f -o -type l \) | sed 's#^\./##' | LC_ALL=C sort ) \
	  | LC_ALL=C comm -23 - <(awk '{print $1}' "$metalog" | sed 's#^\./##' | LC_ALL=C sort -u) \
	  | grep -vE '^(METALOG|SETS\.|etc/mtree/)' > "$list" || true
	n=$(wc -l < "$list")
	if [ "$n" -gt 0 ]; then
		if [ "${DESKTOP_CLEAN_BACKUP:-1}" = 1 ]; then
			local bk="$WORK/desktop-clean-backup-$(date +%Y%m%d-%H%M%S).tar"
			log "clean: backing up $n files to $bk"
			tar -C "$DESTDIR" -cf "$bk" -T "$list"
		fi
		log "clean: removing $n desktop files from $DESTDIR"
		( cd "$DESTDIR" && tr '\n' '\0' < "$list" | xargs -0 rm -f )
	else
		log "clean: no desktop files in $DESTDIR"
	fi
	# Prune directories the removal emptied, but never one the base system owns.
	# Deepest first (reverse sort), so a parent is tried after its children;
	# rmdir leaves any directory that still has content.
	( cd "$DESTDIR" && find . -mindepth 1 -type d | sed 's#^\./##' | LC_ALL=C sort ) \
	  | LC_ALL=C comm -23 - <(awk '{print $1}' "$metalog" | sed 's#^\./##' | LC_ALL=C sort -u) \
	  | LC_ALL=C sort -r | while read -r d; do rmdir "$DESTDIR/$d" 2>/dev/null || true; done
	rm -f "$WORK"/.done-* "$list"
}

cmd_build() {
	[ -n "${DESTDIR:-}" ] || die "DESTDIR is required"
	[ -n "${TOOLDIR:-}" ] || die "TOOLDIR is required"
	[ -f "$TOOLCHAIN_FILE" ] || die "missing $TOOLCHAIN_FILE (external/qt6 present?)"
	check_prereqs
	# The CMake toolchain file and the Wayland shim read these from the
	# environment so they are not tied to one machine's paths.
	export MINIX_SYSROOT="$DESTDIR" MINIX_TOOLS="$TOOLDIR/bin"
	INSTALL_LIST="$WORK/install.list"
	local c
	for c in $COMPONENTS; do
		# RESUME=1 skips components already built (stamp in $WORK), so a re-run
		# picks up where it stopped.  The install list is harvested from install
		# manifests at the end, so it is complete regardless of RESUME.
		if [ "${RESUME:-0}" = 1 ] && [ -f "$WORK/.done-$c" ]; then
			log "skip $c (RESUME: already built)"
		else
			log "build component: $c"
			"build_$c"
			touch "$WORK/.done-$c"
		fi
		# Native host code-gen tools (kconfig_compiler) the KF6 cross-builds run
		# at build time.  They need ECM from DESTDIR, so they are built right
		# after extra-cmake-modules and before the first framework.  Built once
		# into $WORK/host-tools and stamped like a component; installed OUTSIDE
		# the target DESTDIR so they never reach the image.
		if [ "$c" = extra-cmake-modules ]; then
			if [ "${RESUME:-0}" = 1 ] && [ -f "$WORK/.done-host-tools" ]; then
				log "skip host-tools (RESUME: already built)"
			else
				log "build host tooling (native kconfig_compiler)"
				build_host_tools
				touch "$WORK/.done-host-tools"
			fi
		fi
	done
	harvest_install_list
	log "done — $(wc -l < "$INSTALL_LIST") files installed into $DESTDIR"
	log "install list: $INSTALL_LIST"
}

main() {
	# Resolve to absolute paths: the build functions cd into per-component build
	# dirs, so any relative DESTDIR/WORK/source path would re-resolve against the
	# wrong cwd (a doubled ".../build.amd64/desktop-build/build.amd64/..." path).
	[ -n "${DESTDIR:-}" ] && [ -d "$DESTDIR" ] && DESTDIR=$(cd "$DESTDIR" && pwd)
	[ -n "${TOOLDIR:-}" ] && [ -d "$TOOLDIR" ] && TOOLDIR=$(cd "$TOOLDIR" && pwd)
	: "${DESKTOP_WORK:=${DESTDIR%/*}/desktop-build}"
	WORK="$DESKTOP_WORK"; DL="$WORK/downloads"
	mkdir -p "$WORK" "$DL"
	WORK=$(cd "$WORK" && pwd); DL=$(cd "$DL" && pwd)
	case "${1:-build}" in
		build)     cmd_build ;;
		checksums) cmd_checksums ;;
		list)      cmd_list ;;
		clean)     cmd_clean ;;
		*) die "unknown command '${1:-}'; use: build | checksums | list | clean" ;;
	esac
}
main "$@"
