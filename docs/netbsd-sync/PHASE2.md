# Phase 2 proposal: the headers

Status: **decided 2026-12-27** (libc.so.13 instead of compat aliases; all four
server PRs allowed; kernel-only headers replaced). Step 1 is #621; step 2 is
`p2-02-headers-fixups`.

Scope: `include/`, `sys/sys/`, `sys/netinet/`, `sys/net/`, compared with
netbsd-11 at 654655e59c0 using `releasetools/nbsync.py report`.

## Summary

None of these headers needs a libc major bump. Each ABI-relevant change can
be handled in one of three ways: a compat symbol (the old name stays and the
new one is added), keeping MINIX's value, or rebuilding a group of servers
and tools together.

Five groups do change what servers exchange with programs:

- statvfs
- the routing socket
- interface media
- UNIX-domain credentials
- kqueue's `struct kevent` (decision 5, added 2026-12-29)

The README rule says the kernel and server ABI "does not change as a side
effect of a sync". These five change it on purpose, in their own PRs,
with the server changes included. That needs your yes or no for each.

| directory | additive (A) | source fix-ups (A′) | ABI-relevant (B) | kernel-only (C) | conflicts |
|---|---|---|---|---|---|
| `include` | 49 | 3 | 6 | 0 | 5 |
| `sys/sys` | 68 | 14 | 15 | 102 | 13 |
| `sys/netinet` | 1 | 6 | 7 | 12 | 1 |
| `sys/net` | 3 | 2 | 5 | 3 | 4 |

- **A** adds prototypes, macros or constants and changes no existing layout,
  value or symbol.
- **A′** has no ABI change, but removes or renames macros that MINIX code
  uses, so that code needs fixing.
- **B** changes a constant, a typedef, a layout or a symbol name.
- **C** covers NetBSD kernel internals that MINIX installs but doesn't use.
  These can be replaced with upstream's files, gated only on the build
  passing.
- `sys/sys/event.h` was first left to the kqueue work; decision 5 brought
  it into this plan as step 11b.

## Since the decision

- Decision 1 was changed in session: libc goes to **libc.so.13** and takes
  netbsd-11's symbols as they are, without compat aliases (step 5, #641).
- `ucontext.h` flag bits (decision 2) were decided on 2026-12-29: netbsd-11's
  `ucontext.h`, with MINIX's `_UC_SWAPPED` on bit 21 and `_UC_IGNFPU` on
  bit 30, `_UC_IGNSIGM` on bit 18 (step 12, #662).
- **Decision 5, kqueue:** netbsd-11's 72-byte `struct kevent` (`ext[4]`),
  exported only as `__kevent100`; VFS serves the new layout and the old
  40-byte one for old static binaries (step 11b, #655).
- Steps as merged or opened: 6 errno #638, 7 small changes #639, 8
  UNIX-domain credentials #642, 9 routing socket #650 (9b bpf #652),
  10 interface media #653, 11 statvfs #654, 11b kevent #655,
  12 ucontext #662, 12b kernel-only headers #669, 13 small `sys` headers
  #670. The README table has one row per step.

## Decisions needed

1. **No libc major bump.** Renamed symbols get compat aliases: the old name
   stays, the new one is added, and libc gets a minor bump.
   *Recommended: yes.*
2. **Values MINIX keeps.** Changing any of these would break existing
   binaries or MINIX-specific code. *Recommended: keep all of them.*

   | value | MINIX | netbsd-11 |
   |---|---|---|
   | `CLOCKS_PER_SEC` | 1000000 | 100 |
   | `PTHREAD_STACK_MIN` | 16384 | 4096 |
   | `SIGRTMAX` | 62 (63 is `__SIGCANCEL`) | 63 |
   | `ST_NOTRUNC` | 0x00200000 | bit reused as `MNT_NFS4ACLS` |
   | `__NetBSD_Version__` | 799002100 | 1101000000 |
   | `TTYDEF_OFLAG` | keeps `OXTABS` | drops `OXTABS` |
   | `ucontext.h` flag bits | MINIX's (not synced) | needs the amd64 `mcontext.h` work first |

   We would claim the newer `__NetBSD_Version__` only once libc's APIs match
   NetBSD 11.
3. **Server-changing PRs.** Allow each one as its own PR, with the server
   change and a full-image boot plus the suite?
   - **(a) statvfs:** `struct statvfs` grows (`f_spare` uint32→uint64, new
     `f_mntfromlabel[1024]`). `statvfs`, `fstatvfs`, `getvfsstat` and
     `getmntinfo` become `__*90`.
     - Changes: VFS, libfsdriver, every FS server, plus libc, which keeps
       the old symbols by converting from the new layout.
     - *Recommended: yes, last.*
   - **(b) Routing socket:** new `RTM_*ADDR` numbers, `ifa_msghdr` is
     reordered, `sockaddr_dl` grows from 20 to 32 bytes, and
     `ifaddrs.ifa_addrflags` is added.
     - Changes: lwip, getifaddrs, route, netstat, arp, ndp and rtadvd.
     - *Recommended: yes.*
   - **(c) Interface media:** `SIOC[GS]IFMEDIA` 53/54 → 55/56, and the
     `IFM_2500_T` renumbering.
     - Changes: lwip (answering both numbers), igc and ifconfig.
     - *Recommended: yes.*
   - **(d) UNIX-domain credentials:** `struct sockcred` gains `sc_pid` as
     its first field, and `SCM_CREDS`, `LOCAL_CREDS` and `UNP_WANTCRED`
     change value.
     - Changes: the UDS service, which fills `sc_pid` and accepts both old
       and new option numbers.
     - *Recommended: yes.*
4. **Kernel-only headers (C):** replace them with upstream's files when the
   build passes. *Recommended: yes, as one PR near the end.*

## Order of PRs

Each step is one PR, stacked, with build, ATF and the quick suite at 1 and
2 CPUs. The steps that change an ABI also get a full-image boot.

1. **Additive:** the A list below, plus new-upstream `sys/semaphore.h` and
   `stdnoreturn.h`. Prototypes for functions libc doesn't have yet stay
   hidden until they're implemented:
   - `mallocx`
   - `__dl_cxa_refcount`
   - `posix_spawn_file_actions_addchdir`
   - `tcgetwinsize`
2. **Source fix-ups (A′):**
   - Headers: `sysctl.h` (`*_MAXID`), `queue.h`, `mount.h`, `ptrace.h`,
     `pset.h`, `socketvar.h`, `bpf.h`, `if_arp.h`, the netinet `*_var.h`,
     `icmp6.h`, `ip_icmp.h`, `sched.h`, `dumprestore.h`.
   - The MINIX code that uses them: `minix/include/minix/sysctl.h`, trace,
     lwip, ndp.
3. **Hand merges that keep MINIX's parts:** `cdefs.h`, then `ssp/ssp.h`,
   then `assert.h`, `poll.h`, `sched.h`, `mman.h`, `ttycom.h`, `wait.h`,
   `time.h`, `signal.h` and the header Makefiles.
4. **`types.h` together with `idtype.h`:** `idtype_t` becomes an enum of the
   same width.
5. **Compat aliases:** `sigaction` → `__sigaction_siginfo` and `dup3` →
   `__dup3100`. The structs are unchanged, and the old symbols stay.
6. **errno:** `EOWNERDEAD` 97 and `ENOTRECOVERABLE` 98, with a check of
   `sys_errlist`/`sys_nerr`.
7. **Small changes MINIX doesn't depend on:**
   - `exec_elf.h`, with the `DF_1_NOW` fix in ld.elf_so and test182;
   - `link_elf.h`, `disklabel.h` and `dkio.h`, with the amd64
     `<machine/disklabel.h>` (netbsd-11's minor layout) and the end of
     MINIX's `__HAVE_OLD_DISKLABEL` in `<machine/types.h>` (kept in step 4);
   - `siginfo.h`, where the x86_64 layout is unchanged;
   - the netinet `__packed` removals, where sizes are unchanged.
8. Decision 3(d): UNIX-domain credentials.
9. Decision 3(b): routing socket. Also carries the IPv6 neighbour-discovery
   headers moved out of step 2: `netinet6/in6_var.h`, `netinet6/nd6.h`,
   `netinet/icmp6.h`, the new `net/nd.h`, plus `usr.sbin/ndp`. netbsd-11
   renumbers `SIOC[GS]IFINFO_IN6` (108/109 → 113/114), shrinks
   `struct nd_ifinfo`, drops `ND6_IFF_{ACCEPT,OVERRIDE}_RTADV` and the
   prefix/router-list ioctls and sysctls, all of which lwip uses. And
   `net/bpf.h` with `net/bpfdesc.h`: `BIOC[GS]SEESENT` becomes
   `BIOC[GS]DIRECTION` (`BPF_D_IN/INOUT/OUT`), `bde_seesent` becomes
   `bde_direction` (lwip bpfdev, netstat, libpcap). And
   `netinet/tcp_var.h` with `netinet/tcpip.h` and `usr.bin/netstat`.
10. Decision 3(c): interface media.
11. Decision 3(a): statvfs.
12. Decision 4: kernel-only headers, with `include/Makefile` and
    `sys/sys/Makefile` (moved here from step 3: their INCS lists follow the
    kernel headers).

## Headers in the additive PR (A)

- **`include`:** arpa/ftp.h arpa/nameser.h arpa/nameser_compat.h
  arpa/telnet.h bitstring.h bm.h cdbw.h ctype.h db.h dlfcn.h err.h fmtmsg.h
  kvm.h link_aout.h login_cap.h lwp.h malloc.h math.h md2.h mpool.h netdb.h
  nl_types.h nsswitch.h paths.h protocols/{routed,rwhod,talkd,timed}.h
  randomid.h resolv.h rmt.h
  rpc/{auth,auth_unix,clnt,clnt_soc,pmap_clnt,rpc,svc,svc_soc}.h
  rpcsvc/{yp_prot,ypclnt}.h semaphore.h spawn.h ssp/string.h ucontext.h
  util.h utmp.h utmpx.h
- **`sys/sys`:** acct aio ansi aout_mids atomic bitops boot_flag bootblock
  bswap cdefs_aout cdefs_elf chio clockctl common_int_const common_limits
  common_lock cpuio ctype_bits dirent disklabel_acorn disklabel_gpt
  disklabel_rdb endian exec extattr fcntl fd_set fdio featuretest filio
  flashio gmon ieee754 ioccom ioctl ipc malloc md4 md5 msg ras reboot
  resource rmd160 scsiio select sem sha1 sha2 shm sigtypes spawn stat stdarg
  stdint swap syslimits tape termios timepps timex tls trace tree unistd
  uuid vmmeter wdog
- **`sys/net`:** ethertypes.h if_ether.h if_types.h
- **`sys/netinet`:** in_systm.h

Checked for collisions with MINIX's values:

- the new `O_*` and `F_*` bits in `fcntl.h`, against MINIX's `F_FREESP`
  (100 and up);
- the new `_SC_*`/`_PC_*` values in `unistd.h`, against MINIX's 96 and 97.

Neither collides.

Some headers in this list are already in phase 1 batches: `arpa/*`,
`netdb.h` and `resolv.h` go with batch 09, `db.h` with batch 10. They
leave this list once those batches merge.

## Not changed by this plan

- `sys/net/dlt.h`: ours is 1.26, from NetBSD-current via the libpcap 1.10.6
  resync, which is newer than netbsd-11's.
- `include/{locale,monetary,stdlib,time}.h` and
  `sys/sys/{idtype,ioctl_compat,rbtree,syslog}.h`: these files exist only in
  MINIX, and upstream has nothing to merge into them.
- Files removed upstream (`rpc/types.h`, `rpc/xdr.h`, `stddef.h`, `pmc.h`,
  `rndpool.h`, `rndsink.h`, `user.h`, `vadvise.h`): they're handled where
  their new homes are synced, after checking for users under `minix/`.
