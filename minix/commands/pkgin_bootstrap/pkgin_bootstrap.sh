#!/bin/sh
#
# Install pkgin, and the packages it needs, from the Ixolo package
# repository on the network.  setup(8) installs pkgin from the CD when the
# CD carries packages; this is for a system installed without them.
#
# pkg_add(1) can't do this alone: to find a package's dependencies it lists
# the repository's directory, and the repository (a GitHub Release) has no
# listing.  So read the repository's index, pkg_summary, and give pkg_add
# the exact file of each package, dependencies first.

set -e

ABI=$(sed -n 's/^IXOLO_PKG_ABI=//p' /etc/os-release 2>/dev/null)
URL=${1:-https://github.com/Ixolo-org/pkgsrc-ng/releases/download/packages-$ABI-$(uname -p)}
URL=${URL%/}

case "$URL" in
-*)	echo "Usage: $0 [repository URL]" >&2
	exit 2 ;;
esac
if [ -z "$1" ] && [ -z "$ABI" ]
then
	echo "$0: no IXOLO_PKG_ABI in /etc/os-release; give the repository URL." >&2
	exit 1
fi

if pkg_info -q -e pkgin
then
	echo "pkgin is already installed."
	exit 0
fi

TMP=$(mktemp -d /tmp/pkgin_bootstrap.XXXXXX)
trap 'rm -rf "$TMP"' EXIT INT TERM

echo "Fetching the package index from $URL..."
fetch -q -o "$TMP/pkg_summary.gz" "$URL/pkg_summary.gz"

# One line per package: "name file dep1 dep2 ...".
gzcat "$TMP/pkg_summary.gz" | awk '
	function out() {
		if (name != "")
			print name, file, deps
		name = file = deps = ""
	}
	/^$/			{ out(); next }
	/^PKGNAME=/		{ name = substr($0, 9) }
	/^FILE_NAME=/		{ file = substr($0, 11) }
	/^DEPENDS=/		{ deps = deps " " substr($0, 9) }
	END			{ out() }
' > "$TMP/index"

# The package in the index that matches the dependency pattern $1.  The
# name before the first operator narrows the candidates for pkg_admin.
match_pkg()
{
	prefix=$(echo "$1" | sed 's/[][<>={}*?].*//')
	for cand in $(awk -v p="$prefix" 'index($1, p) == 1 { print $1 }' \
	    "$TMP/index")
	do
		if pkg_admin pmatch "$1" "$cand"
		then
			echo "$cand"
			return
		fi
	done
}

# Every package pkgin needs that isn't installed yet.
todo=$(awk '$1 ~ /^pkgin-[0-9]/ { print $1; exit }' "$TMP/index")
if [ -z "$todo" ]
then
	echo "$0: there is no pkgin in $URL." >&2
	exit 1
fi
need=""
while [ -n "$todo" ]
do
	set -- $todo
	pkg=$1
	shift
	todo="$*"
	case " $need " in
	*" $pkg "*) continue ;;
	esac
	need="$need $pkg"
	for dep in $(awk -v n="$pkg" '$1 == n { $1 = $2 = ""; print }' \
	    "$TMP/index")
	do
		pkg_info -q -e "$dep" && continue
		found=$(match_pkg "$dep")
		if [ -z "$found" ]
		then
			echo "$0: $pkg needs $dep, which is not in $URL." >&2
			exit 1
		fi
		todo="$todo $found"
	done
done

# Install them, each after what it depends on.
while [ -n "$need" ]
do
	left=""
	for pkg in $need
	do
		ready=yes
		for dep in $(awk -v n="$pkg" '$1 == n { $1 = $2 = ""; print }' \
		    "$TMP/index")
		do
			pkg_info -q -e "$dep" || { ready=no; break; }
		done
		if [ $ready = no ]
		then
			left="$left $pkg"
			continue
		fi
		file=$(awk -v n="$pkg" '$1 == n { print $2 }' "$TMP/index")
		echo "Installing $pkg..."
		pkg_add "$URL/$file"
	done
	if [ "$(echo $left)" = "$(echo $need)" ]
	then
		echo "$0: can't order the installation of:$left" >&2
		exit 1
	fi
	need=$left
done

# pkgin's repository is the one it came from.
CONF=/usr/pkg/etc/pkgin/repositories.conf
if [ -f "$CONF" ] && ! grep -qx "$URL" "$CONF"
then
	{ grep '^#' "$CONF" || true; echo "$URL"; } >"$CONF.new"
	mv "$CONF.new" "$CONF"
fi

echo "pkgin is installed; its repository is $URL."
echo "Run \"pkgin update\", then \"pkgin install <package>\"."
