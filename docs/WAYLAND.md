# Running Wayland on MINIX — feasibility and roadmap

Now that MINIX has a working userland graphics stack (the `/dev/fb0` fb
driver, pixman + FreeType, and the `fbcompd` compositor — see
`docs/examples/compositor/`), this note assesses what it would take to run
**Wayland**, and records what was verified on the tree and on a running
system.

## TL;DR

**Feasible, and the one hard prerequisite is already in place.** The
blocker Wayland cannot live without — an fd-backed, writable, cross-process
shared-memory object (POSIX `shm_open`, the backing of `wl_shm`) — **is
implemented and verified on-target** (amd64). Everything else Wayland
strictly requires is already present; the rest (libffi, libwayland,
xkbcommon, meson, the compositor itself) is ordinary user-space porting with
no further kernel/VM work.

> **History.** Earlier revisions of this document declared shared memory a
> deep, unsolved kernel blocker requiring a new holder service plus
> `mmap`→`vm_remap` routing. That turned out to be unnecessary: `shm_open`
> was instead built on **tmpfs** plus a small VM/VFS "map-write" protocol
> (below). The sections that follow describe what actually shipped.

## The two make-or-break primitives — verified on-target

A probe (`/usr/bin/wlprobe`, source `minix/commands/wlprobe/`) exercises the
two things Wayland cannot live without. Run live on amd64 it reports
**`wlprobe: ALL PASS`**:

| primitive | result | evidence |
|---|---|---|
| **fd-passing** over AF_UNIX (`SCM_RIGHTS`) | **WORKS** | `wlprobe`: `SCM_RIGHTS: pass shm fd to peer -> OK`; libc `sendmsg`/`recvmsg` implement ancillary data via the UDS server (`minix/lib/libc/sys/sendmsg.c`, `recvmsg.c`); covered by `minix/tests/test90.c` |
| **fd-backed writable shared memory** (`wl_shm`) | **WORKS** | `wlprobe`: `wl_shm: mmap(MAP_SHARED, PROT_WRITE) -> OK`, `peer sees the parent's write (shared, not COW) -> OK`, `parent sees the peer's write (bidirectional) -> OK` |

The second row is the full `wl_shm` handshake: the probe `shm_open`s a pool,
`mmap(MAP_SHARED, PROT_WRITE)`s it, passes **only the fd** to a separate
process over `SCM_RIGHTS`, and that process `mmap`s the received fd
independently. Both sides see each other's writes — the pages are genuinely
shared, not copy-on-write. `wlprobe` additionally confirms
`wl_shm_pool_resize` (ftruncate-grow then re-`mmap` the same fd, old
contents preserved past the old end) and the `os_create_anonymous_file`
idiom every real client uses (shm_open, unlink the name immediately, keep
only the fd, then size and map it).

## How shared memory actually works now

`shm_open` is a thin libc wrapper over the filesystem, not a bespoke kernel
object:

- **`shm_open`/`shm_unlink`** (`minix/lib/libc/sys/shm_open.c`) open/unlink a
  file under **`/var/shm`**, a `tmpfs` the system mounts at boot
  (`etc/rc.minix:168`). Objects are opened `O_CLOEXEC | O_NOFOLLOW`;
  `/var/shm` is sticky, so unlink permissions match POSIX shm semantics.
- **Writable `MAP_SHARED` of a file is supported** when the backing FS opts
  in. `tmpfs` advertises `RES_HASMAPWRITE` and implements the map-write hook
  (`minix/fs/tmpfs/*`: `RES_HASMAPWRITE`, `FSC_MAPWRITE`). The old blanket
  `if (MAP_SHARED && PROT_WRITE) return ENXIO;` in `minix/servers/vm/mmap.c`
  is gone; `mmap_file_cont` now allows it when the FS set `VMVF_MAPWRITE`.
- **Writes hit the shared page, not a private COW copy.** VM's
  `mappedfile_writable()` (`minix/servers/vm/mem_file.c:264`) returns true
  for `VR_SHARED && PBF_MAPWRITE`, so a store to a shared, map-write page
  updates the one shared physical page (via the `REQ_MAPWRITE` /
  `VMVFSREQ_FDMAPWRITE` protocol) instead of faulting into private memory.

Because the object is an ordinary file descriptor, it passes over
`SCM_RIGHTS` unchanged and an unrelated process maps the very same pages —
exactly what `wl_shm` requires. (SysV shm — `shmget`/`shmat`, what `fbcompd`
uses today — still exists, but is keyed by an integer id rather than an fd
and is not what the `wl_shm` protocol expects; it is no longer the path of
interest.)

Regression coverage: `minix/tests/test150` (`test150b`) does the same
shm_open + `mmap(MAP_SHARED, PROT_WRITE)` + cross-process shared-write
pattern (via a forked child) and is in the quick suite; `wlprobe` adds the
stricter unrelated-process / `SCM_RIGHTS` / independent-`mmap` case.

## What else Wayland needs — inventory

Already present (no work):

- AF_UNIX sockets + `SCM_RIGHTS` ancillary data (see above).
- fd-backed writable shared memory / `shm_open` (see above).
- `kqueue` (`sys/sys/event.h`) — libwayland's event loop uses epoll on
  Linux but also runs on poll/kqueue.
- An input source: the MINIX input server (`/dev/kbdmux`, `/dev/mousemux`,
  raw USB-HID `struct input_event`). Wayland normally uses libinput+evdev,
  which do **not** apply here; a compositor reads these devices directly, as
  `fbcompd` already does. Not a blocker — just a custom input backend.
- A software rendering path: pixman + FreeType + `libfbgui` → `/dev/fb0`.

Missing but portable (not blockers):

- **libffi** — libwayland's generated marshalling needs it. Not in tree;
  portable from NetBSD pkgsrc.
- **xkbcommon** — keymap handling. Portable, or hardcode a US keymap for a
  PoC (as `fbcompd` does).
- **meson/ninja** — Wayland/Weston's build system. Bootstrap from pkgsrc, or
  write reachover BSD Makefiles for libwayland (it is a small library).

Not available, worked around by design:

- **No GPU / Mesa / DRM-KMS** → software rendering only (pixman). Fine for a
  compositor; rules out Weston's GL renderer and its drm backend.
- **No epoll, no libinput/evdev, no Weston fbdev backend** → use kqueue/poll,
  the MINIX input server, and a custom `/dev/fb0` backend respectively.

## Recommended path

**A lightweight custom Wayland compositor on `libwayland-server`**, reusing
the `fbcompd` architecture (pixman/FreeType/`libfbgui` for output, the MINIX
input server for input), rather than porting Weston (which additionally
needs a resurrected fbdev backend, xkbcommon, and full meson). The
compositor teaches an `fbcompd`-derived server the Wayland wire protocol for
`wl_compositor` / `wl_shm` / `wl_surface` / `xdg_shell` / `wl_seat`. With
`shm_open` in place, `wl_shm` maps straight onto the shared-memory primitive
verified above.

## Prerequisite roadmap (ordered)

1. ~~**Shared memory (the blocker).**~~ **DONE** — `shm_open` on tmpfs +
   writable `MAP_SHARED` map-write, verified end-to-end by `wlprobe`
   (`ALL PASS` on amd64) and by `test150b`.
2. **libffi** — port/build for MINIX.
3. **libwayland** — build `libwayland-server`/`-client` (poll or kqueue
   event loop); reachover Makefile or bootstrapped meson.
4. **Keymap** — xkbcommon, or a minimal keymap to start.
5. **Compositor** — extend an `fbcompd`-style server to speak Wayland:
   `wl_shm` over the shm fds, `wl_surface` commit → pixman composite →
   `/dev/fb0`, `wl_seat`/`wl_keyboard`/`wl_pointer` from `/dev/kbdmux` and
   `/dev/mousemux`.

**Status:** the kernel/VM prerequisite is cleared; the remaining work is
well-trodden user-space porting, starting with libffi.
