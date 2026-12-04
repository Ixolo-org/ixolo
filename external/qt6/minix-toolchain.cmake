# CMake cross-compilation toolchain for MINIX 3 / amd64.
#
# Targets the MINIX sysroot that build.sh populates (destdir.amd64) using the
# tree's cross-clang wrappers.
#
# The three -D__minix defines are NOT optional decoration.  <sys/errno.h> gates
# its definition of _SIGN on "#if defined(__minix)", and every errno constant is
# spelled (_SIGN 96) -- so without them _SIGN is undefined and the C library
# headers fail to parse.  The MINIX build supplies these through bsd.own.mk; a
# CMake build has to supply them itself.

set(CMAKE_SYSTEM_NAME Minix)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_SYSTEM_VERSION 3)

# CMake ships no Platform/Minix.cmake; ours lives here.
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake")

# Sysroot and cross tools come from the environment so this file is not tied to
# one machine: releasetools/build-desktop.sh exports MINIX_SYSROOT (=DESTDIR) and
# MINIX_TOOLS (=TOOLDIR/bin).  A manual build can export them too; the fallbacks
# are only a convenience default for one particular checkout.
if(NOT DEFINED MINIX_SYSROOT)
    if(DEFINED ENV{MINIX_SYSROOT})
        set(MINIX_SYSROOT "$ENV{MINIX_SYSROOT}")
    else()
        set(MINIX_SYSROOT "/home/david/Documentos/Code/build/destdir.amd64")
    endif()
endif()
if(NOT DEFINED MINIX_TOOLS)
    if(DEFINED ENV{MINIX_TOOLS})
        set(MINIX_TOOLS "$ENV{MINIX_TOOLS}")
    else()
        set(MINIX_TOOLS "/home/david/Documentos/Code/build/tooldir.Linux-x86_64/bin")
    endif()
endif()

set(CMAKE_SYSROOT "${MINIX_SYSROOT}")
# Only if the project has not chosen for itself.  A project that installs into
# /etc or /var (D-Bus does both) needs a plain prefix plus DESTDIR instead, and
# an unconditional set() here would silently override its -D and bake build-host
# paths into the installed binaries.
# A project that also installs into /etc or /var (D-Bus does both) cannot use a
# staging prefix: an absolute sysconfdir escapes it and lands on the build host.
# Such a project passes -DMINIX_NO_STAGING=1 and installs with DESTDIR instead.
# Setting CMAKE_STAGING_PREFIX to the empty string does NOT work as an opt-out --
# CMake then treats "" as the install destination and everything lands in
# DESTDIR/bin rather than DESTDIR/usr/bin.
if(NOT MINIX_NO_STAGING)
    set(CMAKE_STAGING_PREFIX "${MINIX_SYSROOT}/usr")
endif()

set(CMAKE_C_COMPILER   "${MINIX_TOOLS}/x86_64-elf64-minix-clang")
set(CMAKE_CXX_COMPILER "${MINIX_TOOLS}/x86_64-elf64-minix-clang++")
set(CMAKE_AR           "${MINIX_TOOLS}/x86_64-elf64-minix-ar")
set(CMAKE_RANLIB       "${MINIX_TOOLS}/x86_64-elf64-minix-ranlib")
set(CMAKE_NM           "${MINIX_TOOLS}/x86_64-elf64-minix-nm")
set(CMAKE_OBJDUMP      "${MINIX_TOOLS}/x86_64-elf64-minix-objdump")
set(CMAKE_STRIP        "${MINIX_TOOLS}/x86_64-elf64-minix-strip")

# Use the MINIX linker (lld) and the sysroot libraries when linking executables
# or shared objects.  Without -fuse-ld=lld the cross clang falls back to the
# build host's /usr/bin/ld.bfd, which cannot link MINIX objects or find
# libc++/libc in the sysroot; -L points it at them.
#
# The -z/--no-rosegment triplet collapses the ELF to exactly TWO PT_LOAD
# segments, which is what MINIX's loader requires: ld.elf_so
# (libexec/ld.elf_so/map_object.c) rejects any object with nsegs != 2 --
# "wrong number of segments (4 != 2)" -- and every reachover MINIX binary is
# linked this way.  Default lld emits 4 (separate rodata via -z separate-code,
# plus a RELRO split), so a Qt/dbus binary built without these fails to exec:
#   noseparate-code -> merge rodata into the text segment (no separate R seg)
#   norelro         -> no PT_GNU_RELRO / RW split (one RW data segment)
#   --no-rosegment  -> lld: do not give read-only data its own segment
set(_MINIX_LINK "-fuse-ld=lld -L${MINIX_SYSROOT}/usr/lib -Wl,-z,noseparate-code -Wl,-z,norelro -Wl,--no-rosegment")

# Link model: MINIX_DESKTOP_LINK=shared (default) or static.
#
#   shared -- the desktop stack is built as shared libraries and dynamically
#     linked executables, loaded by ld.elf_so.  Plugins (Qt platform/QML/image
#     plugins, KF6/Plasma plugins) are .so files dlopen()ed at runtime, the way
#     upstream intends.  Verified on amd64: dynamic TLS, dlopen of a .so whose
#     load-time constructor touches thread_local, dynamic QtCore/QThreadStorage,
#     dynamic QtGui over Wayland and dynamic QtQuick with dlopen()ed QML
#     plugins all run.  (This works because the kernel saves and restores the
#     WRFSBASE-set %fs base across context switches.)
#   static -- the earlier model: everything static, executables -static.  It
#     cannot host Plasma, whose ~40 runtime plugins have to be dlopen()ed, and
#     it forces Qt D-Bus to be linked in.  Kept for bisecting.
if(NOT DEFINED MINIX_DESKTOP_LINK)
    if(DEFINED ENV{MINIX_DESKTOP_LINK})
        set(MINIX_DESKTOP_LINK "$ENV{MINIX_DESKTOP_LINK}")
    else()
        set(MINIX_DESKTOP_LINK shared)
    endif()
endif()

if(MINIX_DESKTOP_LINK STREQUAL "static")
    # In the static model, executables must be linked -static: without it the
    # driver still emits a PT_INTERP=/usr/libexec/ld.elf_so dynamic executable
    # even when every library resolves to a .a.  -static is EXE-only, because a
    # shared object (libdbus-1.so) cannot be linked static.
    set(CMAKE_EXE_LINKER_FLAGS_INIT "-static ${_MINIX_LINK}")
else()
    set(CMAKE_EXE_LINKER_FLAGS_INIT "${_MINIX_LINK}")
endif()
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_MINIX_LINK}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_MINIX_LINK}")

set(MINIX_DEFINES "-D__minix=3 -D__minix__=3 -D__ELF__=1 -D_NETBSD_SOURCE")

set(CMAKE_C_FLAGS_INIT   "${MINIX_DEFINES}")
set(CMAKE_CXX_FLAGS_INIT "${MINIX_DEFINES}")

# libc++ is the C++ runtime, and libc carries the unwinder; see cxxprobe.
# Appended last on the link line, which is where a static libffi has to go:
# libwayland-client.a calls ffi_call() but, being an archive, records no
# dependency of its own, so ffi must be resolved after it.
# -lpthread is where MINIX keeps the POSIX semaphores (sem_wait/sem_post/sem_open);
# libc.a has none of them.  QtCore's QSystemSemaphore calls them, so a consumer
# that pulls it in fails to link without this.  Appended last, which is where it
# has to be: libQt6Core.a is an archive, so its references resolve left-to-right.
# MINIX keeps backtrace(3) in libexecinfo, not libc; GLib's gbacktrace.c calls it.
#
# MINIX_EXTRA_STANDARD_LIBRARIES lets a project append libraries that must be
# resolved at the very end of the link.  Needed because everything here is a
# static archive, so a library that records no dependencies of its own -- GLib
# found via find_library(), say -- leaves its callees (glib__private__,
# bindtextdomain) unresolved unless they follow it on the command line.  The
# extras go FIRST so that -lffi still lands after -lgobject-2.0, which needs it.
# -ldbus-1: Qt6DBus is built "linked" (FEATURE_dbus_linked), i.e. it calls into
# libdbus directly rather than dlopen'ing it -- because a static binary cannot
# dlopen, so the runtime-loaded default leaves Qt's D-Bus permanently
# disconnected (isConnected()==false, registerService() fails).  libdbus-1.a has
# to be on the final link line of anything that pulls in Qt6DBus; as a static
# archive it costs nothing when unreferenced.  Before -lpthread, which it needs.
#
# In the shared model, none of this ordering matters: every library records its
# own DT_NEEDED entries, so libdbus-1 and libffi are pulled in by whatever uses
# them (QtDBus, libwayland-client).  -ldbus-1 also has to go, since it would
# fail every try_compile that runs before dbus itself is built.  --as-needed
# keeps the remaining defaults from becoming DT_NEEDED entries on objects that
# never reference them.
if(MINIX_DESKTOP_LINK STREQUAL "static")
    set(CMAKE_CXX_STANDARD_LIBRARIES
        "${MINIX_EXTRA_STANDARD_LIBRARIES} -lffi -lc++ -lm -ldbus-1 -lpthread -lexecinfo -lelf")
    set(CMAKE_C_STANDARD_LIBRARIES
        "${MINIX_EXTRA_STANDARD_LIBRARIES} -lffi -lm -lpthread -lexecinfo")
else()
    set(CMAKE_CXX_STANDARD_LIBRARIES
        "-Wl,--as-needed ${MINIX_EXTRA_STANDARD_LIBRARIES} -lc++ -lm -lpthread -lexecinfo -lelf")
    set(CMAKE_C_STANDARD_LIBRARIES
        "-Wl,--as-needed ${MINIX_EXTRA_STANDARD_LIBRARIES} -lm -lpthread -lexecinfo")
endif()

# pkg-config must answer for the TARGET, not the build host: without this it
# would happily report the host's wayland-client and Qt would link the wrong
# library -- or, as happened here, fail to find Wayland::Client at all.
set(ENV{PKG_CONFIG_LIBDIR} "${MINIX_SYSROOT}/usr/lib/pkgconfig")
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${MINIX_SYSROOT}")
set(ENV{PKG_CONFIG_PATH} "")

# Look for headers and libraries in the sysroot, never on the build host.
# The static model finds only archives; the shared model prefers the .so and
# falls back to an archive where the sysroot has nothing else.
if(MINIX_DESKTOP_LINK STREQUAL "static")
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
else()
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".so" ".a")
endif()

set(CMAKE_FIND_ROOT_PATH "${MINIX_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# try_compile builds a static library, so feature checks compile but do not
# link.  This matches what the static stack was validated with.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# A side effect of the above: Qt and ECM probe whether the linker accepts
# --no-undefined (or -undefined) with a try_compile, which then hands the
# linker flag to `ar` ("ar: unknown option W").  The probe fails and Qt
# configure aborts for shared builds.  lld supports --no-undefined, so record
# the answer up front.
if(NOT MINIX_DESKTOP_LINK STREQUAL "static")
    set(HAVE_DASH_DASH_NO_UNDEFINED TRUE CACHE INTERNAL "lld supports --no-undefined")
    set(HAVE_DASH_UNDEFINED_SYMBOLS FALSE CACHE INTERNAL "-undefined,error is Mach-O only")
endif()
