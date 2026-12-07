# Wayland on MINIX — status

Wayland is **ported and running** on MINIX (amd64). A client talks
`wl_shm` / `xdg_shell` to the `wlcompd` compositor, which composites with
pixman and presents through the `/dev/fb0` fb driver; **Qt 6.11.1 renders
into it**. This note records what shipped and how the one hard prerequisite
(fd-backed shared memory) was verified. Open polish items live in
`docs/ROADMAP.md` under **"Desktop (wlcompd, fbcompd)"**, not here.

## What's in the tree

All built from reachover BSD Makefiles under `external/mit/`, installed into
`minix-base` (shared libs) / `minix-comp` (static), wired in
`external/mit/Makefile` as `pixman freetype libffi .WAIT libxkbcommon
wayland`:

| component | version | role |
|---|---|---|
| pixman | 0.46.4 | software compositing |
| libffi | 3.4.6 | libwayland's generated marshalling (`ffi_call`) |
| libwayland | 1.22.0 | `libwayland-server` / `-client` / `-cursor` |
| libxkbcommon | 1.7.0 | keymap handling (+ a shipped US keymap) |
| Qt | 6.11.1 | runs as a Wayland client, rendering into `wlcompd` |

Commands: `wlcompd` (the compositor), `wlclient` (a demo client), `fbcompd`
(the older direct-to-fb compositor), and the probes `wlprobe` /
`wlcoreprobe`. `wlcompd` implements `wl_compositor`/`wl_surface`,
`xdg_shell` (toplevels, popups, subsurfaces, client cursors), server-side
decorations, `wlr-layer-shell` (panels/docks/wallpapers),
`wlr-foreign-toplevel-management` (a taskbar) and `ext-workspace-v1`
(virtual desktops with a pager).

## The make-or-break prerequisite — fd-backed shared memory (verified)

`wl_shm` is the reason POSIX shared memory had to exist first: a client
`shm_open`s a pool, `mmap(MAP_SHARED, PROT_WRITE)`s it, draws, and passes
**only the fd** to the compositor over `SCM_RIGHTS`; the compositor maps that
same fd and must see the client's pixels (shared pages, not copy-on-write).

Run live on amd64, `/usr/bin/wlprobe` (source `minix/commands/wlprobe/`)
reports **`wlprobe: ALL PASS`** for the whole chain:

| check | result |
|---|---|
| `shm_open(O_CREAT\|O_EXCL)`, `ftruncate`, `fstat` size | OK |
| `wl_shm: mmap(MAP_SHARED, PROT_WRITE)` + write through it | OK |
| `SCM_RIGHTS`: pass the shm fd to a separate process | OK |
| peer `mmap`s the **received** fd independently | OK |
| peer sees the parent's write (**shared, not COW**) | OK |
| parent sees the peer's write (**bidirectional**) | OK |
| `wl_shm_pool_resize` (ftruncate-grow + re-`mmap`, data kept) | OK |
| `os_create_anonymous_file` (unlink immediately, keep the fd) | OK |

fd-passing itself (`SCM_RIGHTS`) is libc `sendmsg`/`recvmsg` ancillary data
via the UDS server; `minix/tests/test90.c` covers it, and `test150b` covers
the shared-write mmap via a forked child.

### How shared memory works

`shm_open` is a thin libc wrapper over the filesystem, not a bespoke kernel
object — the holder-service + `vm_remap` design once feared was unnecessary:

- **`shm_open`/`shm_unlink`** (`minix/lib/libc/sys/shm_open.c`) open/unlink a
  file under **`/var/shm`**, a `tmpfs` mounted at boot (`etc/rc.minix:168`),
  with `O_CLOEXEC | O_NOFOLLOW`; `/var/shm` is sticky so unlink permissions
  match POSIX shm.
- **Writable `MAP_SHARED` of a file is supported** when the backing FS opts
  in. `tmpfs` advertises `RES_HASMAPWRITE` and implements the map-write hook
  (`FSC_MAPWRITE`); the old blanket `if (MAP_SHARED && PROT_WRITE) return
  ENXIO;` in VM's `mmap.c` is gone (`mmap_file_cont` honours `VMVF_MAPWRITE`).
- **Writes land on the shared page, not a private COW copy.** VM's
  `mappedfile_writable()` (`minix/servers/vm/mem_file.c:264`) returns true for
  `VR_SHARED && PBF_MAPWRITE`, so a store updates the one shared physical page
  (`REQ_MAPWRITE` / `VMVFSREQ_FDMAPWRITE`) instead of faulting private.

## Architecture

`wlcompd` is a lightweight compositor on `libwayland-server` (not a Weston
port): pixman + FreeType + `libfbgui` for output to `/dev/fb0`, and the MINIX
input server (`/dev/kbdmux`, `/dev/mousemux`, raw USB-HID `struct
input_event`) for input — no libinput/evdev, no DRM-KMS, software rendering
only. That was the right call: it avoided Weston's fbdev backend, a GL
renderer and full meson while still running real clients including Qt.

## Open items

The port is done; what remains is desktop polish and a few input bugs —
clipboard/DnD, maximize/minimize/fullscreen, panel exclusive zones, the
mouse Y-direction disagreement between `wlcompd` and `fbcompd`, buttons
beyond the left one, and robustness fixes in `fbcompd`. These are tracked in
**`docs/ROADMAP.md` → "Desktop (wlcompd, fbcompd)"**.
