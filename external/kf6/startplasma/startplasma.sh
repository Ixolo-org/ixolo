#!/bin/sh
#
# startplasma -- start a KDE Plasma desktop on MINIX.
#
# Run it from a text-console login.  It does what a display manager plus KWin
# would do elsewhere: makes the per-user runtime directory, starts a D-Bus
# session bus and the wlcompd compositor, sets the environment Plasma expects,
# and runs plasmashell.
#
# Upstream's startplasma-wayland is not used: it expects to be started by a
# display manager and then launches KWin (via plasma_session) as the
# compositor, and leans on systemd and logind on the way.  On MINIX wlcompd is
# the compositor and window manager, so everything between the login and
# plasmashell happens here instead.
#
# It returns when the session ends (Log Out in Plasma quits plasmashell),
# after stopping the D-Bus daemon and the compositor if it started them.
# Under wlgreetd(8) the compositor belongs to wlgreetd and is left alone.

# A private, 0700 runtime dir: the D-Bus and Wayland sockets live here.  D-Bus
# refuses a directory others can write, so /tmp itself will not do, and there is
# no logind to make /run/user/$UID.
if [ -z "$XDG_RUNTIME_DIR" ] || [ ! -d "$XDG_RUNTIME_DIR" ]; then
	XDG_RUNTIME_DIR="/tmp/runtime-$(id -u)"
	mkdir -p "$XDG_RUNTIME_DIR"
	chmod 700 "$XDG_RUNTIME_DIR"
fi
export XDG_RUNTIME_DIR

# A text-console login leaves LANG unset, and the C locale's charset is ASCII:
# Qt then mis-decodes any non-ASCII byte.  Keep a locale the user chose.
: "${LANG:=en_US.UTF-8}"
export LANG

# Who and what this session is.  KDE code checks these to decide it is running
# inside Plasma (KDE_FULL_SESSION), which config/menu flavour to read
# (XDG_CURRENT_DESKTOP, XDG_MENU_PREFIX) and that it is on Wayland.
export XDG_SESSION_TYPE=wayland
export XDG_CURRENT_DESKTOP=KDE
export XDG_SESSION_DESKTOP=KDE
export KDE_FULL_SESSION=true
export KDE_SESSION_VERSION=6
# Plasma's menu is /etc/xdg/menus/plasma-applications.menu; without the prefix
# KService looks for applications.menu, finds nothing, and the launcher and the
# task manager's icon lookup come up empty.
export XDG_MENU_PREFIX=plasma-
: "${XDG_DATA_DIRS:=/usr/share}"
: "${XDG_CONFIG_DIRS:=/etc/xdg}"
export XDG_DATA_DIRS XDG_CONFIG_DIRS

# Qt's built-in plugin, QML and font paths point into the build host's DESTDIR,
# which does not exist here.
export QT_PLUGIN_PATH=/usr/plugins
export QML_IMPORT_PATH=/usr/qml
export QML2_IMPORT_PATH=/usr/qml
export QT_QPA_FONTDIR=/usr/share/fonts/TTF
# There is no GPU driver, so Qt Quick (all of Plasma's UI) renders in software.
export QT_QUICK_BACKEND=software
export QT_QPA_PLATFORM=wayland
# wlcompd draws the title bars; without this Qt adds a second one.
export QT_WAYLAND_DISABLE_WINDOWDECORATION=1

# The session bus.  Started after the environment above is final, because the
# services it activates on demand (kactivitymanagerd, kded6, ...) inherit the
# bus daemon's environment, not ours.
bus_pid=
wl_pid=
if [ -z "$DBUS_SESSION_BUS_ADDRESS" ]; then
	if [ ! -S "$XDG_RUNTIME_DIR/bus" ]; then
		bus_pid=$(dbus-daemon --session --fork --print-pid \
		    --address="unix:path=$XDG_RUNTIME_DIR/bus") ||
		    echo "startplasma: could not start dbus-daemon" >&2
	fi
	export DBUS_SESSION_BUS_ADDRESS="unix:path=$XDG_RUNTIME_DIR/bus"
fi

# The compositor.  Nothing has opened the framebuffer on a text-console boot.
if [ -z "$WAYLAND_DISPLAY" ]; then
	export WAYLAND_DISPLAY=wayland-0
	if [ ! -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]; then
		minix-service up /service/fb -dev /dev/fb0 >/dev/null 2>&1
		wlcompd >"$XDG_RUNTIME_DIR/wlcompd.log" 2>&1 &
		wl_pid=$!
		i=0
		while [ ! -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ] && [ "$i" -lt 30 ]; do
			sleep 1
			i=$((i + 1))
		done
		if [ ! -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]; then
			echo "startplasma: wlcompd did not come up;" \
			    "see $XDG_RUNTIME_DIR/wlcompd.log" >&2
			exit 1
		fi
	fi
fi

# The console and wlcompd share /dev/fb0, so anything printed here would land
# on top of the desktop.  Log instead.
cd "$HOME" 2>/dev/null
plasmashell >"$XDG_RUNTIME_DIR/plasmashell.log" 2>&1
status=$?

# The session is over.  Stopping the compositor disconnects every window left
# open, and Qt programs exit when that happens; services the bus started on
# demand (kded6, kactivitymanagerd) are Wayland clients too.  Then the bus.
if [ -n "$wl_pid" ]; then
	kill "$wl_pid" 2>/dev/null
fi
if [ -n "$bus_pid" ]; then
	kill "$bus_pid" 2>/dev/null
	rm -f "$XDG_RUNTIME_DIR/bus"
fi
exit $status
