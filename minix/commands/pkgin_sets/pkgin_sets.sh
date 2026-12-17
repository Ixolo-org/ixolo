#!/bin/sh

# The compiler (clang) and linker (ld.lld) come with the base system, in the
# comp set; the package repository has no clang or binutils.  An image built
# with MKLLVMCMDS=no (CI's) has no compiler, and none can be added here.
CORE_TOOLS="openssh vim curl bash"
DEV_TOOLS="git-base bmake gmake pkgconf cmake ninja-build meson"
EXTRA_TOOLS="bison groff perl python313"

cat <<START_EOT
This script contains 3 sets of packages, you can install any of those
sets independently, just type N when pkgin ask for confirmation to skip
a set.

The following sets are available:

1. Core tools:
${CORE_TOOLS}

2. Dev tools:
${DEV_TOOLS}

3. Extras:
${EXTRA_TOOLS}

START_EOT

echo "Installing core tools"
echo "====================="
echo

pkgin install ${CORE_TOOLS}

echo
echo "Installing default development tools"
echo "===================================="
echo

pkgin install ${DEV_TOOLS}

echo
echo "Installing extras"
echo "================="
echo

pkgin install ${EXTRA_TOOLS}
