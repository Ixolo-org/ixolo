# Bringing the NetBSD userland up to NetBSD 11

Ixolo's userland comes from NetBSD 7.99.21 (2015). The utilities and the
third-party code have been updated since; libc, the headers and the dynamic
linker have not. This directory tracks the work that brings them to the
`netbsd-11` branch, batch by batch, by three-way merge: never by replacing
files wholesale (`releasetools/netbsd-resync.sh` does that, and loses local
changes that are not marked `__minix`).

Taking over the work: see `HANDOFF.md` (state, roadmap, setup, traps).

## Rules

- Merge, file by file. Never replace a file wholesale, and never rebase the
  tree on NetBSD.
- The MINIX kernel and server ABI does not change as a side effect of a sync.
  Nothing in `sys/` changes except headers.
- Leave `minix/lib/libc/sys/` alone: those are MINIX's system calls.
- Keep jemalloc. Do not resync NetBSD's malloc over it.
- Keep the citrus/iconv modules built into libc (static). MINIX binaries are
  static, and dlopen'd modules would leave them without locales or iconv.
- libc is `libc.so.13` (major bump in phase 2 step 5, decided 2026-12-27).
  New symbols mean a minor bump in `lib/libc/shlib_version`, with the set
  lists updated to match. A major bump is a separate decision; no batch makes
  one on its own.
- `libexec/ld.elf_so` goes last, merged by hand.
- Set lists: never delete a line to silence a build error; fix the build or
  the list entry. New man pages go in `distrib/sets/lists/minix-man/mi`.
- A file that cannot be merged yet is held (`--hold`) with the reason, and
  stays as it is. A local change gets a note in the batch's manifest.
- Each batch is one PR, with its manifest and the script that regenerates it.
  It must pass, before merge:
  - a full `build.sh release` and the ISO;
  - the quick suite (`releasetools/qemutest.py --suite quick`) on `--smp 1`
    and `--smp 2`, with no new failures against devel;
  - the ATF tests of the libc area it touches;
  - a pkgsrc cross-build of bash, curl, python313 and git-base against the
    batch's destdir;
  - a boot of the full image, when the batch changes an ABI.

## The tool: `releasetools/nbsync.py`

For each file with a `$NetBSD$` ID:

- **base**: the NetBSD file at the revision its ID names (what was imported),
- **theirs**: the same path on `netbsd-11`,
- **ours**: the file in this tree,

and `git merge-file --diff3 ours base theirs` carries our changes onto
NetBSD's. The base is found by path history in a clone of NetBSD's git
mirror, which keeps the CVS IDs and the CVS commit times: the commits nearest
the ID's date are tried first, and each candidate is checked by its ID.

### Setup (once, outside the tree)

```sh
cd ..    # next to the tree: the tool looks for ../netbsd-src
git clone --filter=blob:none --no-checkout --single-branch -b netbsd-11 \
    https://github.com/NetBSD/src.git netbsd-src
cd netbsd-src
git commit-graph write --reachable --changed-paths   # fast path history
git sparse-checkout set --no-cone /lib/ /include/ /common/lib/ /sys/sys/ \
    /sys/netinet/ /sys/net/ /libexec/
git checkout netbsd-11
git backfill --sparse   # the history of those paths, so nothing is fetched later
```

About 350 MB. `netbsd-11` contains trunk's history up to the branch point,
so the 2015 revisions are reachable. Add paths to the sparse set (and
backfill again) before working on `bin/`, `usr.bin/`, `share/`, `tests/`;
without that the tool still works, but fetches every blob on demand.

`NBSRC` and `NBREF` override the clone and the branch.

### Use

```sh
releasetools/nbsync.py report [--rev REV] [--manifest F] PATH...  # changes nothing
releasetools/nbsync.py merge [--conflicts] [--hold PATH=WHY] PATH...
```

`merge` writes the clean results into the tree; `--conflicts` also writes the
conflicted files, with diff3 markers, to resolve by hand. Files that only
NetBSD has are listed (`new-upstream`), never added: adding one is a
decision (SRCS, prototypes, set lists, man pages).

The statuses are listed at the top of the script. The ones that need a
person are `conflicts`, `clean-merged` (review the merge: our change may no
longer be needed), `no-base`, `removed-upstream` (check Makefiles, set lists
and other consumers before deleting) and `new-upstream`.

## Manifests

Each batch commits `NN-name.tsv` (the state of its files *before* the batch:
path, our revision, netbsd-11's revision, status, what was done) and
`NN-name.sh`, the command that regenerates it, with the decisions as
`--hold` and `--note`.

| batch | area | PR |
|---|---|---|
| 01 | `lib/libc/string`, `common/lib/libc/string`, x86_64 string asm, `<string.h>` `<strings.h>` `<wchar.h>` | #573 |
| 02 | `lib/libc/stdio`, `<stdio.h>` | #577 |
| 03 | `lib/libc/stdlib` (not malloc), `common/lib/libc/stdlib`, `<stdlib.h>` `<monetary.h>` `<fenv.h>`, `sys/sys/rbtree.h` | #580 |
| 04 | `lib/libc/gen`, `lib/libc/include`, `common/lib/libc/gen`, `<glob.h>`, `sys/sys/syslog.h` | #582 |
| 05 | `lib/libc/time` (tzcode 2013e to 2025b), `lib/libc/compat/time`, `<time.h>` `<tzfile.h>` | #603 |
| 06 | `lib/libc/regex`, `<regex.h>` | #604 |
| 07 | `lib/libc/locale`, `citrus`, `iconv`, `share/locale`, `<locale.h>` `<langinfo.h>` `<uchar.h>` `<iconv.h>`; default locale C.UTF-8 | #610 |
| 08 | `lib/libc/compat`, `<dirent.h>`, `sys/compat/sys/{resource,time_types}.h` | #613 |
| 09 | `lib/libc/net`, `resolv`, `inet`, `nameser`, `isc`, `<netdb.h>` `<resolv.h>` `<arpa/*.h>` | #614 |
| 10 | `lib/libc/db`, `hash` (hmac, SHA-3), `<db.h>` `<sys/sha3.h>` and the hash headers | #617 |
| 11 | `lib/libc/rpc`, `yp`, `<rpc/*.h>` `<rpcsvc/*.h>`; not built on MINIX | #618 |
| 12 | small `lib/libc` dirs: `termios` (tcgetwinsize), `ssp`, `atomic`, `cdb`, `compat-43`, `thread-stub`, `dlfcn`, `misc`, `gmon`, `softfloat`, `include` | #619 |
| 13 | `lib/libc/sys` man pages and glue (MINIX syscalls in `minix/lib/libc/sys` untouched; `kqueue.2` held) | #620 |
| p2-01 | phase 2 step 1: additive headers (`include/`, `sys/sys/`, `sys/netinet/in_systm.h`, ...); unimplemented features stay behind `__minix` | #621 |
| p2-02 | phase 2 step 2: headers that drop macros MINIX used (`sysctl.h` `*_MAXID`, `mount.h`, `queue.h`, `ptrace.h`, `sched.h`, netinet `*_var.h`, ...) and the fixes in lwip, trace, libsockevent, libvtreefs, pfs, traceroute; the IPv6 ND headers and `bpf.h` move to the routing-socket step | #627 |
| p2-03 | phase 2 step 3: the hand merges that keep MINIX's parts (`cdefs.h` `__dso_protected`, `assert.h` `static_assert`, `signal.h` SIGRTMAX 62, `mman.h` MINIX `MAP_*`, `wait.h` without `wait6()`) plus `poll.h`, `time.h`, `ssp.h` (keeping the `__ssp_protected_` rename clang needs); trace no longer needs `WOPTSCHECKED` | #634 |
| p2-04 | phase 2 step 4: `types.h`, `idtype.h` (enum), `stdint.h`, x86 `machine/types.h` (`paddr_t`/`vaddr_t`/`register_t` only for the kernel, `_KERNTYPES` and MINIX system code), the uvm headers, `ktrace.h`, and NetBSD's `_KERNTYPES` build rule | #635 |
| p2-05 | phase 2 step 5: libc.so.13; `sigaction` → `__sigaction_siginfo`, `dup3` → `__dup3100` (plain names kept as weak aliases), no compat aliases for `__sigaction14`; `__NetBSD_Version__` 11.1, dhcpcd keeps its pre-8.0 paths on MINIX | #641 |
| p2-08 | phase 2 step 8: UNIX-domain credentials; `struct sockcred` gains `sc_pid`, `SCM_CREDS` 0x10, `LOCAL_CREDS` 4, `UNP_WANTCRED` 0x20 (`un.h`, `unpcb.h`, the credential part of `socket.h`); the UDS service fills `sc_pid` and still answers `LOCAL_OCREDS` with the old layout | #642 |
| p2-09 | phase 2 step 9: the routing socket and IPv6 ND; `route.h`, `if.h` (`ifa_msghdr` with `ifam_addrflags`), `if_dl.h` (32-byte `sockaddr_dl`), `socket.h` (`NET_RT_IFLIST` 6), `sockio.h` (media still 53/54), `in6_var.h`/`nd6.h`/`nd.h`, the PCB/TCP headers; route, arp, ndp, rtadvd, netstat; lwIP answers both layouts (`NET_RT_OIFLIST`, the old ND ioctls and flags) and gains IPv4 `SIOCGNBRINFO` | #650 |
| p2-09b | phase 2 step 9b: `bpf.h`, `bpfdesc.h`; `BIOC[GS]DIRECTION` (same numbers as `BIOC[GS]SEESENT`, `BPF_D_OUT` new), `bde_direction`; lwIP's BPF device keeps a direction and steps `net.bpf.peers` by the caller's element size | #652 |
| p2-10 | phase 2 step 10: interface media; `SIOC[SG]IFMEDIA` 55/56, `if_media.h` (`IFM_2500_T` 29 and the new subtypes); `MINIX_SIOCGIFMEDIA` keeps 54 and lwIP still answers `SIOCSIFMEDIA` on 53 | #653 |
| p2-11 | phase 2 step 11: statvfs; netbsd-11's struct (64-bit `f_spare`, `f_mntfromlabel`) and the `__*90`/`__*190` names (plain names kept as weak aliases); the VFS requests carry the structure size and VFS serves the old layout to requests without one; `ST_NOTRUNC` moves to bit 32 | #654 |
| p2-11b | phase 2 step 11b: kqueue (option B); netbsd-11's 72-byte `struct kevent` (`ext[4]`), `__kevent100`, `EVFILT_FS`/`EVFILT_EMPTY` defined (refused); the VFS request carries the element size and VFS serves the old 40-byte layout to requests without one; `event.h` and `kqueue.2` leave the held list | #655 |
| p2-12 | phase 2 step 12: ucontext flags (audit SYNC-003, option B); `sys/ucontext.h` from netbsd-11 (`_UC_MD_BIT*`), MINIX's `_UC_IGNSIGM`/`_UC_SWAPPED`/`_UC_IGNFPU` on MD bits 18/21/30 (two sat on `_UC_SETSTACK`/`_UC_CLRSTACK`), `__CTASSERT` against overlap; amd64 `mcontext.h` takes netbsd-11's flags (`_UC_XSAVE` new, `_UC_VM` gone) and keeps MINIX's register layout | #662 |
| p2-12b | phase 2 step 12b: kernel-only headers (PHASE2.md decision 4, class C): 60 `sys/sys` and `sys/netinet` headers that nothing outside `sys/` includes, or whose userland view is unchanged, taken whole from netbsd-11; `disklabel_gpt.h` (MINIX GPT type), `sleepq.h` (needs new `wchan.h`/`sleeptab.h`), `sys/sys/Makefile` and headers new upstream left for later | #669 |
| p2-13 | phase 2 step 13: 15 `sys/sys` and `sys/net` headers whose userland view changes in a few lines (condvar, file, kmem, ksyms, kthread, pcu, percpu, protosw, ptree, resourcevar, rndio, selinfo, tty, pfil, radix), taken whole from netbsd-11 | #670 |
| p3-01 | phase 3 batch 1: small libraries outside libc (libcrypt, libintl, libpci 2.2, libwrap without blocklist, i18n_module, lua modules, libz, libbz2); libform/libmenu wait for libcurses | #672 |
| p3-02 | phase 3 batch 2: libterminfo 2, libcurses 9, libedit, libform 8, libmenu 8 (netbsd-11 majors, decided 2026-12-31) and tic | #674 |
| p3-03 | phase 3 batch 3: libutil 7.25, libprop 1.3 (with common/lib/libprop and its headers), libexecinfo, librmt; `util.h` identical to netbsd-11; libkvm waits for phase 2 headers, libtelnet for the userland phase | #679 |
| p3-04 | phase 3 batch 4: libm 0.14 with <math.h>, <tgmath.h>, amd64 <machine/fenv.h>, x86 <machine/ieee.h>, and tests/lib/libm | #680 |
| p3-05 | phase 3 batch 5: libpthread 1.6, part 1 of 3 (all but the pthread_cancel rework and the cancelstub changes), <machine/lwp_private.h>, and tests/lib/libpthread, which runs on MINIX now | #681 |
| p3-06 | phase 3 batch 6: libpthread part 2 of 3, pthread_cancelstub.c 1.51 (accept4 and tcdrain become cancellation points) and membar_acquire()/membar_release() in libc (x86_64 atomic.S from netbsd-11), with tests/lib/libc/membar | #683 |
| p3-07 | phase 3 batch 7: libpthread part 3 of 3, the pthread_cancel rework (pt_cancel as an atomic word of PT_CANCEL_* bits): pthread.c 1.187.2.1, pthread_cond.c 1.78; MINIX keeps signal-delivered asynchronous cancellation | (PR pending) |
| p2-06 | phase 2 step 6: `errno.h` `EOWNERDEAD` 97, `ENOTRECOVERABLE` 98, `ELAST` 98 (sys_nerr and `sys_errlist` unchanged in size); `nls/C.msg` from netbsd-11 | #638 |
| p2-07 | phase 2 step 7: `exec_elf.h` (`DF_1_NOW`), `link_elf.h`, `disklabel.h`/`dkio.h` with the amd64 `machine/disklabel.h` (end of `__HAVE_OLD_DISKLABEL`), `siginfo.h`, netinet headers without `__packed` (sizes unchanged), amd64 `KERN_ELFSIZE` | #639 |

## Phase 0: the size of the work

Report of devel at 824fa5ff28 against netbsd-11 at 654655e59c0, by status.
Architecture directories other than x86 are left out of the counts.

| area | identical | clean-pristine | clean-merged | conflicts | local-only | no-base | no-id | removed-upstream | not-in-netbsd | new-upstream |
|---|---|---|---|---|---|---|---|---|---|---|
| `lib/libc` | 1080 | 706 | 24 | 34 | 21 | 1 | 89 | 17 | 0 | 250 |
| `common/lib/libc` | 103 | 65 | 2 | 1 | 1 | 0 | 0 | 2 | 0 | 36 |
| `include` | 61 | 65 | 4 | 6 | 0 | 0 | 3 | 3 | 0 | 2 |
| `sys/sys` | 68 | 170 | 20 | 13 | 2 | 0 | 2 | 5 | 0 | 38 |
| `sys/netinet` | 1 | 25 | 1 | 1 | 0 | 0 | 0 | 1 | 0 | 96 |
| `sys/net` | 2 | 10 | 1 | 4 | 0 | 1 | 0 | 0 | 0 | 170 |
| `libexec/ld.elf_so` | 3 | 12 | 1 | 7 | 0 | 0 | 3 | 0 | 0 | 7 |
| `lib (not libc)` | 547 | 474 | 20 | 19 | 11 | 8 | 24 | 12 | 0 | 718 |

| libc dir | identical | clean-pristine | clean-merged | conflicts | local-only | no-base | no-id | removed-upstream | not-in-netbsd | new-upstream |
|---|---|---|---|---|---|---|---|---|---|---|
| gen | 187 | 118 | 3 | 9 | 5 | 1 | 0 | 3 | 0 | 20 |
| sys | 83 | 113 | 0 | 3 | 0 | 0 | 1 | 3 | 0 | 17 |
| stdio | 90 | 56 | 0 | 0 | 1 | 0 | 2 | 0 | 0 | 2 |
| stdlib | 68 | 47 | 0 | 5 | 1 | 0 | 3 | 3 | 0 | 0 |
| string | 68 | 49 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 5 |
| net | 24 | 45 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 12 |
| compat | 97 | 39 | 1 | 2 | 2 | 0 | 1 | 0 | 0 | 27 |
| rpc | 29 | 41 | 0 | 0 | 0 | 0 | 0 | 3 | 0 | 0 |
| gdtoa | 28 | 26 | 1 | 0 | 0 | 0 | 48 | 0 | 0 | 0 |
| locale | 53 | 23 | 2 | 2 | 0 | 0 | 2 | 0 | 0 | 17 |
| db | 31 | 24 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| citrus | 89 | 23 | 2 | 0 | 2 | 0 | 2 | 0 | 0 | 0 |
| time | 2 | 19 | 0 | 3 | 0 | 0 | 8 | 0 | 0 | 9 |
| arch/x86_64 | 39 | 8 | 2 | 3 | 0 | 0 | 0 | 3 | 0 | 64 |
| regex | 2 | 11 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 1 |
| hash | 11 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 7 |
| inet | 10 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| resolv | 7 | 5 | 2 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |
| yp | 5 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| atomic | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| compat-43 | 14 | 5 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 |
| (top) | 1 | 2 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |
| cdb | 1 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| include | 9 | 2 | 1 | 1 | 0 | 0 | 3 | 0 | 0 | 4 |
| softfloat | 37 | 2 | 1 | 1 | 6 | 0 | 4 | 0 | 0 | 0 |
| ssp | 13 | 4 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 1 |
| misc | 0 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| nameser | 4 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| gmon | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| iconv | 1 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| termios | 19 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 3 |
| tls | 0 | 1 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |
| compiler_rt | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| dlfcn | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |
| isc | 4 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| md | 7 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| thread-stub | 2 | 0 | 0 | 1 | 1 | 0 | 0 | 0 | 0 | 0 |
| nls | 7 | 0 | 0 | 0 | 0 | 0 | 13 | 0 | 0 | 0 |
| posix1e | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | 61 |
| quad | 21 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| uuid | 10 | 0 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 |

Read it as: **identical** needs nothing; **clean-pristine** has no local
change and becomes NetBSD's file; **clean-merged** has local changes that
carry over without conflict; **conflicts** is the work by hand. In libc,
more than half of the files are already identical to netbsd-11 (NetBSD
hasn't touched them since 2015 either), most of the rest has no local change, and the conflicts are where MINIX differs
most: `gen/` (directories, sysconf, syslog), `stdlib/` (jemalloc), `time/`,
`tls/`, and the build Makefiles.

For headers, "clean" means only that the text merges: a clean-pristine
`sys/sys` header can still change a structure that MINIX servers or the
system-call layer pass around. Phase 2 checks each one for layout changes
and `grep`s for its users under `minix/` first. Most `new-upstream` files in
`sys/net*` are NetBSD kernel headers that MINIX does not need.

Notes for the next batches:

- A `no-base` file (its revision is on another branch, so not in
  netbsd-11's history) is merged by hand against the trunk revision it
  branched from, as batch 04 did for `lib/libc/gen/vis.c` (1.75.2.1).
- `lib/libc/string/strerror_r.c` 1.6 needs the errlist cache that NetBSD
  added to the locale (`loc->cache->errlistp`): it goes with `locale/`.
- `common/lib/libc/string/memset2.c` needs `__register_t` from
  `<machine/types.h>` (phase 2). No MINIX target builds it.
- Several files in `rpc/`, `stdlib/` (`getopt.c`) and `string/` (`memmem.c`)
  moved to `common/lib/libc/`; the libc Makefiles find them by `.PATH`.
