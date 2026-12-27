# Roadmap: the open items

This page lists work that is known to be missing, with enough detail to start
on it. Most items come from the two upstream MINIX 3 wish lists, audited
against this tree in November 2026:

- David van Moolenbroek's TODO list: <https://wiki.minix3.org/doku.php?id=wishlist:david>
- The general project list: <https://wiki.minix3.org/doku.php?id=wishlist:start>

The rest come from testing the installer (November 2026), from reviews and
audits of the code, and from preparing the base system for pkgsrc (December
2026). "Open bugs" lists known problems; the other sections are missing
features, from small to long term.

The roadmap on the web site (<https://www.ixolo.org/en/project/>) summarises
this page. When you finish an item, move it to "Done" here and update the web
site in the same week.

---

## Next release: 0.1.0

The first release under the name Ixolo, and the first that is not marked as
a pre-release on GitHub (`3.4.0`, from May 2026, is one). It goes out when
the NetBSD 11 userland is in `main`:

- the rest of the NetBSD 11 sync, phases 2 to 6 of
  [`netbsd-sync/HANDOFF.md`](netbsd-sync/HANDOFF.md): headers, the libraries
  other than libc, the utilities, `ld.elf_so`, `share/`;
- nothing under "Open bugs" below that blocks a release;
- a manual run of the release workflow that builds and boots the full image.

The steps are in [`RELEASING.md`](RELEASING.md).

## Kernel and core servers

**Redefine `SUSPEND` as `EDONTREPLY`.** Both mean "don't reply now"; VFS
uses `SUSPEND` (34 places in `minix/servers/vfs/`) and most other services
use `EDONTREPLY`. One name would remove a class of mix-ups. It is mostly
mechanical, but each use has to be checked, because a few paths treat the
two differently.

**Keep mounted file systems across a root remount.** Remounting `/` drops
the file systems mounted below it. This is needed before devfs and is an
improvement for procfs. The hard case is a process whose working directory is
on one of those file systems doing `cd ..` during the remount.

**Remove `_SIGN` from errno values.** The error constants still carry the
old sign trick for servers. Removing it touches every server's reply path and
`<sys/errno.h>`.

**Stop killing processes in uninterruptible calls.** A process can be
terminated while a server is half-way through a call for it (a safecopy, a
driver request). The resulting paths are poorly tested. PM should defer the
kill until the call completes, as it already does for some calls.

**Deliver debugger signals only when the process receives them.** `ptrace`
stop signals should take effect when the target actually receives them, not
when they are sent, and the target must not be able to ignore them.

**Call permission ACLs in PM and VFS.** RS already restricts which kernel
calls a service may make (`system.conf`). PM and VFS calls have no such
filter, so any service can make any POSIX call.

**Honour the MADT interrupt source overrides.** In APIC mode the kernel
programs every IRQ below 16 as ISA, edge-triggered and active-high
(`set_irq_redir_low()` in `minix/kernel/arch/x86_64/apic.c`), and it doesn't
read the ACPI MADT's interrupt source overrides. A PCI device whose
interrupt is routed below 16 is level-triggered, so it can lose interrupts
whenever its line stays asserted across the handler. On QEMU's `q35` machine
the PCI interrupts are routed to GSIs 16–23 and this doesn't arise, once
the ACPI service reads the whole routing table. On the `pc` (PIIX) machine
they are routed to IRQs 5, 9, 10 and 11, which the MADT marks level-triggered,
and the network card is on one of them.

**Single-image boot.** Put the kernel and boot modules in one file with the
parameters built in. That allows PXE boot and large RAM disks, and removes the
duplicate module lists in `boot.cfg`, GRUB's configuration and the release
scripts.

## File systems and storage

**Replace `REQ_INHIBREAD` with a read/peek flag.** It is a separate
request (`minix/servers/vfs/open.c`, `libfsdriver`) that exists only to
stop read-ahead. A flag on the read and peek requests would do the same.

**Real vector I/O.** `readv`, `writev`, `sendmsg` and `recvmsg` gather the
vector into one large buffer in libc (`minix/lib/libc/sys/vectorio.c`) and
make one call, which removes the point of using vectors. VFS and the file
system protocol need to carry the vector itself. This must also work for the
copies VFS makes on behalf of other processes.

**Subpage block sizes in libminixfs.** File systems whose blocks are
smaller than a page waste memory in the VM cache and can't be cached properly.
This is the second half of the libminixfs rework. Today such a file system
(isofs, vfat, exFAT, ext2 with 1 KB or 2 KB blocks) runs with VM's secondary
cache off: each buffer still takes a whole page, VM gets the pages of
`mmap()`ed files one at a time and doesn't keep them, so processes don't share
them, and a shared mapping doesn't see later writes to the file. MFS has no
such mode and refuses blocks smaller than a page. Other systems (Linux,
FreeBSD, NetBSD's UBC) cache file pages by file and offset, whatever the
block size.

**Rewrite the VFS pipe code.** Pipe handling in VFS
(`minix/servers/vfs/pipe.c`) is complicated and has corner cases around
partial transfers and select. After that, PFS could grow a pipe's buffer
beyond `PIPE_BUF` when memory allows.

**devfs.** `/dev` is a directory on the root file system, filled by
`MAKEDEV` and by `devmand` for hot-plugged devices. A devfs would make device
nodes appear and disappear with their drivers. It depends on keeping mounts
across a root remount (above). It would also let non-root users get PTYs
without a separate `/dev/pts`.

**libblockdriver: accept character-driver requests.** Opening a block
device's character node (for example `/dev/c0d0` for raw access) through
libblockdriver returns `ENXIO` for `CDEV_OPEN`
(`minix/lib/libblockdriver/driver.c`). Block drivers should serve both.

**TwinFS.** Upstream had an experimental TwinFS (a file system that keeps two
copies of metadata) that was never merged. Evaluate it against MFS version 4,
which now has a metadata journal.

**More file systems.** Done: ext2/3/4, vfat, exFAT, ISO 9660, tmpfs. Not done:
XFS, ZFS, NTFS, btrfs.

**ext2/3/4: the remaining gaps.** The ext2 server (`minix/fs/ext2`) reads
and writes ext2, ext3 and ext4 volumes with extents, 64-bit block numbers,
flexible block groups, metadata checksums and extended attributes and ACLs,
at block sizes from 1 KB. What it lacks:
- **No journal while mounted.** An ext3/ext4 journal is replayed at mount
  (`journal.c`), but changes are not written through it, so a crash while
  mounted read-write can leave the volume needing `fsck`.
- **Read-only for some features.** Volumes with `gdt_csum` (older ext4:
  group descriptor checksums), `orphan_present`, `quota`, `bigalloc` or
  `project` are mounted read-only.
- **Not mounted at all:** `meta_bg`, `inline_data`, `encrypt`, `casefold`,
  `largedir`, `ea_inode`, `mmp` and an external journal (`journal_dev`).
- **No hashed directories.** `dir_index` trees are not used for look-ups
  and are dropped from a directory when it changes (allowed, but slow for
  large directories).
- **No writable shared mappings** (`MAP_SHARED` with `PROT_WRITE`), which
  MFS has (`REQ_MAPWRITE`).
FreeBSD's `ext2fs` (BSD-licensed, ext2/3/4) is the reference to borrow
from; the Linux driver is GPL and built on Linux's VFS, page cache and jbd2.

**GPT: beyond four partitions.** The GPT support above maps only the first
four entries to `p0`–`p3`. Using more needs more minor numbers per disk.

**`gptmbr`: the GPT-aware MBR boot code doesn't build on amd64.** The
amd64 tree now cross-builds the i386 MBR, `biosboot`, `bootxx_minixfs3` and
`cdboot`, but `sys/arch/i386/stand/mbr/gptmbr` still fails: clang's
integrated assembler rejects its 16-bit `loopw`.

## Services and libraries

**Move the code shared by tty and pty into a library.** The console, serial
and pseudo-terminal drivers each have their own line discipline. The
complication is that the console interprets input at a different level from
a pty.

**Rework the DS publish/subscribe API.** Subscriptions use regular
expressions (`regcomp(3)`, which allocates memory). A simpler prefix match
would be lighter. One use case: RMIB wants to see MIB restarts independently
of the main code.

**Make RMIB calls asynchronous.** A MIB request to a deadlocked service
deadlocks MIB, and with it the whole system. This depends on RMIB learning
about service deaths through DS instead of from a failed `ipc_sendrec()`.

**Make RMIB more robust.** It isn't possible to bump the version of an
already-mounted RMIB subtree (such as `net.interface`), to mount a subtree by
name only (`minix.lwip`), or to stop bad name and ID combinations from
corrupting the tree.

**procfs: stop importing other services' headers, then make it optional.**
procfs compiles in the private tables of PM, VFS and others, so a change there
means recompiling procfs. Most of what it provides is now available through
the MIB service (`sysctl`), so procfs could become optional and leave the RAM
disk.

**Document the driver libraries.** `libblockdriver`, `libchardriver`,
`libfsdriver`, `libinputdriver`, `libnetdriver` and `libsockdriver` have no
documentation beyond their source.

**Start the printer and VirtualBox drivers on amd64.** `/usr/etc/rc` started
`printer` and, when the VirtualBox guest device (80EE:CAFE) is present,
`vbox` (time sync) only when `sysenv arch` was `i386`, so on amd64 neither
has ever started. That dead block went with the i386 port; both drivers
still build. Start them on amd64 once each has been tested there.

## Debugging

**A very basic debugger.** Printed stack traces can't be resolved for
dynamically linked programs. Even a minimal `ptrace`-based tool that loads
symbols from shared objects would help.

**Stack traces on ARM.** `kernel/trace(1)` stack traces work on x86 only.

**Debugging guide.** Write up the magic keys (the function keys that dump
process, memory and IPC state on the console) and how to read their output.

## ARM

ARM isn't a current target: the amd64 port is. These stay listed so they
aren't lost:

- Drivers grant themselves access to their memory regions; that should come
  from the system configuration.
- Use the ASID/context ID register to reduce TLB flushes.
- Single-step execution for `PT_STEP`.
- Test the MMC driver; run the BeagleBone Black eMMC in 8-bit mode.
- `system.conf` doesn't scale to several platforms.
- A GPIO example application, and a GPIO library that talks to a server.

## Userland and documentation

**K&R function definitions.** 74 remain, 63 of them in lwIP (`minix/lib/liblwip`).
Convert the rest; leave lwIP until it is updated from upstream.

**Manual pages.** Apart from `wlcompd`, `wlclient`, `fbcompd`, `wlprobe`
and `wlcoreprobe` (see "Done"), about 20 MINIX-specific programs have no
manual page. Find them by checking each `MAN=` in
`minix/commands`, `minix/usr.bin` and `minix/usr.sbin`.

**NetBSD userland.** Some NetBSD utilities are still missing from the
base system. Compare `distrib/sets/lists` with NetBSD's.

**Bluetooth.** There's no Bluetooth stack.

## Desktop (wlcompd, fbcompd)

Found while writing their manual pages (November 2026). Several were fixed
in November 2026 (see "Done"); the rest remain:

- **`wlcompd` gaps:**
  - Drag and drop is accepted and ignored.
  - Clients' `xdg_toplevel` maximize, minimize and fullscreen requests do
    nothing. (The foreign-toplevel/taskbar maximize and the auto-maximize of
    a near-fullscreen window do now honour a panel's exclusive zone, but the
    `xdg_toplevel` requests themselves are still no-ops.)
  - Windows can't be moved to another desktop.
  - `/etc/rc.d/wlcompd` has no `wlcompd_flags`, so there's no way to pick a
    font at boot.

- **Plasma desktop — Linux subsystems stubbed to reach the shell (December
  2026).** The Plasma stack (Qt6/KF6/libplasma, built via
  `releasetools/build-desktop.sh`) assumes Linux kernel services MINIX lacks.
  To get `plasmashell` building these are being stubbed; each is a real
  subsystem to design a MINIX equivalent for later (see the catalog in the
  `reference-plasma-workspace-linux-deps` note for the full map):
  - **Process monitoring** — `libksysguard/processcore` enumerates and groups
    processes via `/proc` and cgroups (`processes_linux_p.cpp`). Stubbed so
    KSysGuard builds but the system monitor / task-manager process views don't
    work. *Future:* a MINIX process backend (procfs-based, or native via PM/VFS)
    so process listing, CPU/memory per process, and app grouping work.
  - **Session & power management** — `libkworkspace` talks to systemd-logind
    (`org.freedesktop.login1`) for seats, sessions, suspend and shutdown.
    Stubbed so the shell builds without suspend/seat-switch/session management.
    *Future:* a MINIX session/power backend — either a minimal
    logind-compatible D-Bus service (seat/session/power) or a MINIX-native
    equivalent the shell can talk to.
  - Smaller Linux-isms (udev device notifications, PAM screen-lock auth, glibc
    locale generation, scattered `/proc`/`/sys` reads) are patched out or
    disabled per component; see the same catalog.
  - **Confirmed stubbed/disabled while porting plasma-workspace 6.3.5** (each a
    `*plasmaworkspace-minix.patch` hunk or a build flag):
    - **kwin** (the X11/Wayland window manager/compositor) — not built; wlcompd
      replaces it. Its three D-Bus-interface cmake packages (`KWinDBusInterface`,
      and the virtual-keyboard interface) are synthesised in-tree
      (`external/kf6/dbus-stubs`). The interfaces have no server at runtime.
    - **kscreenlocker** (lock screen; kwin-greeter + PAM) — not built; a no-op
      `PW::KScreenLocker` (`KSldApp`) stub lets ksmserver link. Locking is inert.
      Also provides `ScreenSaverDBusInterface`. *Future:* a MINIX lock backend.
    - **udev** — `devicenotifications` (device-plug sounds) skipped.
    - **libqalculate** — the calculator KRunner skipped.
    - **libcanberra** — notification/event sounds inert (kcms soundtheme,
      notifications; startkde).
    - **ICU** — Kicker app-grouping and digital-clock timezone features degrade.
    - **Qca-qt6** — `kwalletd` (secure-storage daemon) not built; only the
      KWallet client API links. No wallet backend at runtime until QCA is ported.
    - **X11 session** — `WITH_X11=OFF`; the X11 session, xembed-sni-proxy and
      gmenu-dbusmenu-proxy are skipped; scattered `X11::X11` links guarded.
    - **KTextEditor** — not built (needs Qt6PrintSupport + Qt6TextToSpeech);
      plasma-workspace's interactiveconsole dev tool is skipped. *Future:* port
      ktexteditor (guard printing + text-to-speech).

- **Applications.** The desktop has Plasma's shell, a terminal and little
  else. It needs the everyday applications: a file manager, an office suite,
  an e-mail client, a web browser, image and document viewers, music and
  video players, and video editing. NetBSD's pkgsrc (2026Q3, which
  `pkgsrc-ng` follows) has most of the KDE ones, built for Qt 6 and KDE
  Frameworks 6 like our Plasma:
  - **Files and system:** Dolphin, Konsole, Ark, Filelight, KFind, K3b.
  - **Office and productivity:** Kate, Okular, KCalc, Kontact with KMail,
    KOrganizer and Akregator.
  - **Graphics:** Gwenview, Krita, digiKam.
  - **Multimedia:** Kdenlive, JuK, Dragon Player.
  - **Education:** KStars, Marble.

  Not in pkgsrc: Spectacle (screenshots), Elisa (music), Haruna (video),
  KDE Connect, Calligra and KWrite. For an office suite and a browser
  the choices are harder:
  - LibreOffice in pkgsrc needs GTK 3 and X11; LibreOffice's own Qt 6 backend
    isn't offered there.
  - Firefox and Thunderbird need Rust, which has no MINIX target.
  - VLC is built with Qt 5, and OBS Studio too; GIMP and Inkscape need GTK 3,
    Audacity needs wxGTK.

  So the KDE applications come first, then a GTK 3 with its Wayland backend
  (which would bring GIMP, Inkscape, Evince and, with X11 dropped,
  LibreOffice). Rust comes last.

  Two things to settle before porting any of them:
  - pkgsrc has KDE Frameworks 6.29, Plasma 6.7 and KDE Gear 26.08. The desktop
    built from `external/` has Plasma 6.3, so the applications should come
    from pkgsrc together with the desktop itself (see "Packages" below).
  - Qt and the KDE libraries have had to be linked statically, because
    thread-local storage in shared libraries crashed. `ld.elf_so` has had
    several TLS fixes since (#536). Check whether shared Qt works now,
    because packages are built with shared libraries.

- **Graphics acceleration (low priority).** Nothing drives a GPU: the
  display is the framebuffer (`minix/drivers/video/fb`, or the UEFI one), and
  `wlcompd` composites in software over `wl_shm`. (The AMDGPU libraries that
  `llvm-ar` and `llvm-nm` link are LLVM's code generator for AMD GPUs, not a
  driver.) A real AMD GPU needs a kernel driver (Linux's amdgpu, through a
  Linux-compatibility layer as NetBSD's and FreeBSD's ports do), DRM/KMS,
  libdrm, Mesa's radeonsi, and EGL/GBM buffers in `wlcompd` and Qt. The
  cheaper steps first, each useful on its own:
  1. **Mesa with llvmpipe:** OpenGL on the CPU, through LLVM's x86 back end,
     which the base system ships. This gives applications GL and EGL with no
     driver at all.
  2. **A DRM/KMS interface and libdrm** for the framebuffer alone (a "simple
     KMS" device): mode setting and dumb buffers, so Mesa, `wlcompd` and Qt
     use the interface a GPU driver will later provide.
  3. **virtio-gpu under QEMU:** a small device for which to write the first
     DRM driver, with 2D first and 3D (virgl) later.
  4. **A real GPU:** amdgpu or i915, once the Linux-compatibility layer
     exists.

  The system's priority is servers (databases, web servers and the like);
  this comes after them, together with the work on the desktop's interfaces.

## Open bugs

Problems that are known and reproducible (or were seen at least once), as
opposed to missing features.

### Found while testing the installer (November 2026)

**Intermittent stall at boot under host load.** Booting with `-smp 2`
under KVM sometimes stops after the kernel's `BSP-pre-switch_to_user`
marker, before any server runs. It happened twice in November 2026, both
times while the host was busy (a parallel build, or another VM); the same ISO
boots in about 30 s on an idle host. `qemutest.py` already retries boots
(`--boot-retries`) because of a similar stall under TCG. Running the stalled
guest again with `--kernel` to sample the registers would show where it spins.

**The CD root mount can fail with "non-contiguous memory".** Once, on a
`q35` boot with four extra disks attached, AHCI refused an isofs transfer
(`AHCI0-D2: non-contiguous memory from <isofs>`) and `/dev/c0d2` couldn't be
mounted as root. The same ISO booted normally the next time. A buffer that
isofs hands the driver for one transfer isn't physically contiguous, and the
driver's DMA setup requires each vector element to be. Either the driver
should split such an element into several PRD entries, or the file system
should allocate its buffers contiguously.

**To do: validate `setup` end to end with MFS version 4.** This was flagged in
[upstream issue #386](https://github.com/Stichting-MINIX-Research-Foundation/minix/issues/386)
(December 2026). The author of another amd64 port, which also made MFS v4 its
default, reports that their installer "did not recognize MFS4" until they
fixed it. Ixolo's `mkfs.mfs` also defaults to v4, so our `setup` may have the
same class of bug. After the desktop work, run a full install on a blank disk
and reboot from it: partition, `mkfs.mfs` (v4), mount, copy the sets, reboot,
then `fsck.mfs`. Check every place in `setup` that detects or mounts a file
system type, including re-running `setup` over an existing v4 disk, which
exercises the detection path.


### The installer's package bootstrap

`setup` can install packages from the CD, but the scripts around it still
expect the 2016 package tree:

- `pkgin_cd` looks for `packages/$(uname -r)/$(uname -m)/All`. `uname -m` is
  `amd64`, but the packages are filed under `uname -p`, `x86_64`, as `pkgin`
  and `setup` expect.
- `pkgin_sets` offers `binutils` and `python27`, which are gone; the current
  developer set is `python313`, `cmake`, `ninja-build`, `meson` and
  `pkgconf`.
- `setup` copies only `pkgin`, `pkg_install` and `libarchive` into the new
  system before running `pkg_add`. The 2026Q3 `pkgin` needs more packages
  than that (`sqlite3`, `xz` and others), so the offline install of `pkgin`
  fails.
- `setup` writes the install CD's device (`/dev/c0d0p1`) into
  `rc.package`. After a reboot from an NVMe or virtio disk that name belongs
  to another device.

### Known failures in the test suite

These are the tests that `releasetools/qemutest.xfail` accepts as failing on
amd64. Each is a real bug (or, for the last two, an out-of-date test), not a
flaky test:

- **test 45:** `strtoll()` at the 64-bit limit returns a value instead of
  failing with `ERANGE`.
- **test 53:** the 64-bit helper arithmetic gives wrong results.
- **test 66:** signed division and remainder give wrong results.
- **test 42:** `ptrace` attach (subtests 9 and 19).
- **test 77:** the `d_type` and `stat` fields that ptyfs returns (subtest 7).
- **test 51:** `swapcontext()` doesn't give each context its own FPU
  rounding mode (subtests 9 and 10). The test was not built on amd64 until
  the i386 port was removed.
- **test 75 (flaky):** `getrusage()` reports a user time of 0, because
  accounting is per 60 Hz tick.
- **test 31 (flaky):** writing to a FIFO sometimes fails with `EINVAL`.
- **test 25 (flaky):** the access time doesn't always advance on a re-read
  (`relatime` and the one-second clock).
- **test 71 (flaky):** the storage hierarchy test sometimes hangs.
- **testmfs:** the expected image checksum predates the MFS version 4
  default.
- **testisofs:** fails without a message; not investigated yet.

### Found under load and in CI

- **SQLite WAL mode can die with `SIGBUS` on SMP.** test131 failed this way
  once in CI on 2 CPUs and passed 25 times out of 25 on one. A shared mapping
  that one CPU changes while another uses it is the first suspect; see also
  the batched TLB flush under "Performance".
- **`ld.lld` can crash when it runs from file data not yet written back.**
  With the `minix-comp` set just unpacked onto a fresh MFS disk, the first
  link segfaulted in `ld.lld` 3 runs in 5; with a `sync` before it, it
  passed 2 runs in 2, and later links never failed. So executing or mapping
  a file whose pages are still dirty in the cache can give the process
  wrong contents. The VM/file-cache handover of dirty blocks is the first
  suspect; it may share a cause with the SQLite `SIGBUS` above.
- **The IDE multi-buffer DMA path has no test of its own.** The at_wini DMA
  rework of #526 was checked with raw `dd` reads and VirtualBox installs. Under
  QEMU a single-buffer `dd` read falls back to PIO, so a `blocktest`
  configuration for at_wini that sends several buffers per request is needed.

## Performance

Each of these needs a benchmark before and after; the designs are written up
in the December 2026 review notes.

**PCID.** The kernel detects PCID but flushes the whole TLB on every address
space switch. The tag must belong to the address space (all threads of a
process share it), with a small per-CPU cache of recently used tags and a
generation count, so that no global allocator or cross-CPU flush is needed.

**One TLB flush per range in VM.** `map_protect_range()`,
`map_unmap_region()` and `map_proc_copy()` write one page table entry at a
time, each with its own `SYS_VMCTL` and, on SMP, its own IPIs. A
`VMCTL_FLUSH_RANGE` call made once per operation would cut that to one
IPI per CPU. This is the largest expected gain for programs that call
`mprotect()` often: JIT compilers, Qt, and jemalloc when it returns memory.

**Keep the kernel lock when leaving idle.** A CPU that wakes from idle releases
the big kernel lock and takes it again before it runs a process. Keeping it
saves one round trip per wake-up; it changes lock timing, so the 8-CPU suite
must pass before it goes in.

## Packages (pkgsrc)

Packages come from `Ixolo-org/pkgsrc-ng`, a thin branch of NetBSD's pkgsrc
(2026Q3) with the MINIX changes on top. The base system already has what most
packages need (the `ld.elf_so`, toolchain and libc work of #536 to #542). Still
to do, roughly in order:

- **Fix the installer's bootstrap** (see "Open bugs" above).
- **Cross-build and publish the first two tiers**: the minimal set (`pkgin`,
  `bmake`, `gmake`, `git`, `curl`, `vim`, `openssh`, `bash`) and the
  developer set (`python313`, `perl`, `cmake`, `meson`, `ninja-build`,
  `pkgconf` and others), check them in QEMU on an installed system, and put
  the minimal set on the release CD.
- **Sign the packages**, and have `pkg_install` accept only signed ones.
- **Build the desktop from pkgsrc**, instead of from `external/` with
  `releasetools/build-desktop.sh`. Today the desktop is built twice, in two
  different ways.
- **Send our changes upstream**, to NetBSD's pkgsrc and to GNU
  `config.guess`, so that the quarterly update from NetBSD stays about a day of
  work.

## POSIX and system interfaces

Gaps that ports run into, found while preparing pkgsrc (December 2026):

- **The path of the running program:** there is no `/proc/self/exe`, and no
  `KERN_PROC_PATHNAME` in `sysctl`. Programs that find their own files next
  to the executable need one of them.
- **Time zones:** `zic` and the time zone files need checking against the
  current TZif format.
- **W^X for JIT compilers:** there is no way to map the same memory twice,
  once writable and once executable, which is how JITs live with W^X.

---

## Done

From the wish lists, done in this tree: job control, `mprotect` and VM page
protection, better out-of-memory handling in VM, `SA_RESTART`, `lchown`,
`lchmod`, `fchownat`, `fchmodat` and the other `*at` calls, files over 2 GB
in MFS (MFS version 4), USB mass storage on amd64, ext3/4, vfat, exFAT and
tmpfs.

Done in November 2026:

| Item | What changed |
|------|--------------|
| `dup2()` / `dup3()` as one system call | VFS `fcntl` commands `F_DUP2FD` and `F_DUP2FD_CLOEXEC`. The target descriptor is never free, so a concurrent `open()` can't take it. Test 174. |
| Atomic `pselect()`, `pollts()`/`ppoll()`, `paccept()` | New VFS call `VFS_SIGARM`. A signal caught between installing the mask and the call makes the call fail with `EINTR` instead of blocking (for `paccept()`, unless the signal is `SA_RESTART`). Test 175. |
| `SEM_UNDO` for SysV semaphores | The IPC server keeps the adjustments per process, shared by its threads, and applies them on exit. Test 88d. |
| GPT partition tables | libblockdriver reads the GPT when the MBR is only protective: up to four partitions, with the header and entry CRCs checked and a fallback to the backup header. |
| Manual pages for `wlcompd`, `wlclient`, `fbcompd`, `wlprobe` and `wlcoreprobe` | |
| `hw.ncpu` | #513: the number of CPUs that run, not the configured maximum. |
| Desktop: correct pointer Y | `fbgui_read_mouse()`'s `dy` grows upward (the PS/2 device convention); `fbcompd` used `cy + dy` and ran the pointer upside down. It now matches `wlcompd`'s `cy - dy`. |
| Desktop: right and middle mouse buttons | `fbgui_read_mouse()` decoded only button 1; it now reports all three (bits 0/1/2), and `wlcompd` forwards `BTN_LEFT`/`RIGHT`/`MIDDLE` to the focused client, so context menus work. |
| Desktop: clipboard (`wl_data_device` selection) | `wlcompd` now offers a recorded selection to the focused client and forwards `wl_data_offer.receive` to the source, so copy/paste between clients works. Drag and drop is still ignored. |
| Desktop: panels reserve space | `wlcompd` calls `layer_usable_area()` so a maximised window honours a panel's exclusive zone instead of covering it. |
| Desktop: `fbcompd` robustness | Ignores `SIGPIPE` (a departing client can no longer kill it), and logs to stdout by default with an `O_NOFOLLOW` opt-in `FBCOMPD_LOG` instead of the unsafe fixed `/tmp/COMP`. |

Done in December 2026:

| Item | What changed |
|------|--------------|
| KDE Plasma on `wlcompd`, graphical login (`wlgreetd`) | #521. Log out, restart and shut down work from Plasma. Character devices can be `mmap()`ed, so the framebuffer is presented without copying. |
| Install onto virtio-blk and NVMe disks | #522. |
| Serial console login | #523: `init` no longer runs a second `getty` on a console redirected to a serial line. |
| MFS version 4 | #524: `fsversion()`, `mount` and `printroot` recognise it. |
| VirtualBox | #526: boots and installs with one or several CPUs. Fixed an interrupt storm on edge-triggered lines, the application processors' xAPIC mapping, and IDE DMA, whose descriptors had the wrong size on amd64. That last one is why IDE installs under QEMU took hours: QEMU rejected the DMA and fell back to slow PIO. |
| Static PIE and address space randomisation | #519, #520, #534: the static programs are position independent and load at a random address. |
| W^X | #525: no memory is writable and executable at once, in programs, services, the heap or the VM server's image. |
| Firewall | #518: NAT and interface address tables in NPF. |
| Security and SMP hardening | #529, from the POSIX/SMP audit. |
| POSIX IPC objects | #530: process-shared semaphores, mutexes, condition variables and message queues have unguessable handles, per-user quotas and descriptor checks. Timed waits follow `clock_settime()`. |
| SysV message queues | `msgget()`, `msgsnd()`, `msgrcv()` and `msgctl()` in the IPC server, with `ipcs -q` and `ipcrm -q`. 64 queues of up to 16 KiB; `msgsnd()` and `msgrcv()` are cancellation points. Test 192. |
| Thread cancellation | #527, #531, #535: a thread is cancelled only before a call has done its work, as POSIX requires, and `sem_wait()` is a cancellation point. |
| FPU and spinlocks | #532: the FPU is switched under the kernel lock, with a safe path if the restore fails. #533: a test-and-test-and-set spinlock. |
| Shared libraries as `lld` lays them out | #536, #541: up to eight loadable segments, RELRO, `DT_RUNPATH`, `DT_FLAGS` and dynamic PIEs, so packages no longer need special linker flags. |
| Toolchain | #537: clang has a MINIX target, `lld` is the default linker, and there are cross `readelf` and `ld`. |
| libc | #538, #542: `confstr()`, `aligned_alloc()`, the POSIX `scandir()`, `getlocalename_l()`, extended attributes and `AT_STACKBASE`, with manual pages. |
| Job control on SMP | #539: "Cannot set tty process group" on the first pipeline after login. PM no longer counted a zombie as a member of its process group. |
| kqueue | #540: `udata` is a `void *`, as on NetBSD 10, so ports need no patch for it. |
| A native toolchain | #550: the release ships `ld.lld`, the LLVM binutils (`ar`, `nm`, `objcopy` and the others) and the C++ headers, and the image scripts refuse a release without them. |
| Named POSIX semaphore limits | #558: raised; an unlinked named semaphore gives up its descriptor. |
| SQLite WAL `SIGBUS` | A write through a shared file mapping could get `SIGBUS` (and a `read()` into one `EFAULT`) when the file system took the page's write access back, to write the page out, before VM used it. VM now asks the file system again. Seen in test131. |
| kqueue filters | `EV_CLEAR` is edge-triggered on reads and writes, `EVFILT_TIMER` takes NetBSD 10's units and `NOTE_ABSTIME`, and there are `EVFILT_SIGNAL` and `EVFILT_PROC`. |

Done upstream before the fork: the socket API in VFS, setuid semantics, soft
faults versus partial success, grant generation numbers, the IPC information
calls, `ps(1)` through MIB, PTYs for non-root users (ptyfs), the clock on the
kinfo page, `wait4`, a single ISO 9660 partition on the install CD, objects
for several architectures from one tree, and BeagleBone Black eMMC.
