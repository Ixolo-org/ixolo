# NetBSD 11 sync: handoff and roadmap

Written 2026-12-24 for a session that takes over the sync on another machine.
Everything you need is here, in `README.md` (rules, the tool, manifests,
phase-0 numbers) and in the batch scripts in this directory. Read
`README.md` first: its **Rules** section is binding.

## Where things stand

Phase 1 (the portable parts of libc) is four batches in. Each batch is one
PR, stacked on the previous one; the PRs are open, validated and waiting for
review.

| PR | Branch | Base | What | libc |
|---|---|---|---|---|
| #573 | (merged) | devel | batch 01: `lib/libc/string`, `<string.h>` `<strings.h>` `<wchar.h>`; `releasetools/nbsync.py` | 12.198 |
| #577 | `feat/netbsd11-02-stdio` | devel | batch 02: `lib/libc/stdio`, `<stdio.h>` | 12.198 |
| #580 | `feat/netbsd11-03-stdlib` | #577 | batch 03: `lib/libc/stdlib` (not malloc), `<stdlib.h>` `<monetary.h>` `<fenv.h>`, `sys/sys/rbtree.h` | 12.199 |
| #582 | `feat/netbsd11-04-gen` | #580 | batch 04: `lib/libc/gen`, `lib/libc/include`, `<glob.h>`, `sys/sys/syslog.h` | 12.200 |
| #594 | `feat/enable-libc-gen-tests` | #582 | builds and ships `tests/lib/libc/gen` (never built on MINIX before) | — |
| #593 | `fix/clang-cpp-stdin` | devel | toolchain: every `LC_CTYPE` file was 0 bytes, so no UTF-8 locale worked | — |

**Merge order:** #577 → #580 → #582 → #594. After each one merges,
retarget the next to `devel` (GitHub does it when the base branch is
deleted; otherwise `gh pr edit N --base devel`) and rebase it if devel
moved. #593 is independent and should merge before #594 (#594's
`t_vis strvis_locale` needs real UTF-8 data). #581 (package keyring) is not
part of the sync.

Validation results of the stack (all on `-cpu host,-tsc-deadline`, see
"Traps" below):

- quick suite, `--smp 1` and `--smp 2`: 175 of 176. Test 51 also fails on devel.
- ATF `lib/libc/gen` + `lib/libc/locale` (#594 on #593): 128 passed,
  15 expected failures, 3 skipped (need an unprivileged user), 0 failed.
- ATF `lib/libc/string`, `stdio`, `stdlib` with their batches: all passed or
  marked.
- pkgsrc smoke test (bash, curl, git-base, python313 cross-built against
  the batch's destdir): passed for 01–04.

### Expected-failure marks owned by other work

#594 marks 15 test cases as expected failures, each with the reason. Most
are MINIX bugs (not libc) that the "security audit follow-up" session is
fixing in PRs of its own against devel: `fcntl(F_MAXFD)` in VFS (t_closefrom),
nice clamping in PM (t_nice), `SI_TIMER` for alarm (t_siginfo sigalarm),
the FPE `si_code` for #MF/#XM (t_siginfo sigfpe_flt, t_fpsetmask unmasked_*),
`execve(NULL)` (t_execve_null), and the posix_spawn scheduling policy
(t_spawnattr). **Whichever PR merges second removes the matching
`atf_tc_expect_fail`.** A mark whose bug is fixed shows up as a kyua
"failed: ... expected to fail but did not".

`t_vis strvis_overflow_mb` is ours: it goes away with batch 07 (below).

## Roadmap

The phases come from the original plan; this is its current form.
Order within phase 1 runs from least to most MINIX-specific.

### Phase 1, the rest of libc

| Batch | Area | Notes |
|---|---|---|
| 05 | `lib/libc/time`, `<time.h>` | 3 conflicts, 8 files without ID (tzcode). MINIX has local time changes; keep them. |
| 06 | `lib/libc/regex`, `<regex.h>` | small |
| 07 | `lib/libc/locale`, `citrus`, `iconv`, `share/locale/ctype` data, `<locale.h>` `<langinfo.h>` | Keep the modules static (Rules). Brings `strerror_r.c` 1.6 (held in batch 01: needs the errlist cache in the locale), `t_strcoll` (deferred in 01), the Unicode 16 ctype tables (drop the `strvis_overflow_mb` mark), the ctype guard page. **Adds the default locale, decided by David: C.UTF-8**, with netbsd-11's `locale.alias` and `: ${LANG:=C.UTF-8}; export LANG` in the default profile. Check that libc honours the alias. Needs #593 merged first. |
| 08 | `lib/libc/compat` | alphasort/scandir signatures |
| 09–12 | `net`, `resolv`, `inet`, `hash`, `db` | `resolv` has 1 conflict |

Then `rpc`, `yp`, `termios`, `softfloat`, `ssp`, `nls` and the rest by the
phase-0 table in `README.md`.

### Phase 2, the headers

`include/`, `sys/sys/`, `sys/netinet/`, `sys/net/`. **Write a proposal and
get David's decision before starting**: some of it touches the ABI, and a
libc major bump is his call. Known questions: the `sigaction` field rename,
`CLOCKS_PER_SEC`, structure layouts that MINIX servers pass around
(`struct stat`, `dirent`, `sigset_t`, socket structures). Additions that
change no layout come first; each layout change is its own PR, with any
server change it needs. `grep` for a header's users under `minix/` before
touching it. `sys/sys/event.h` and `lib/libc/sys/kqueue.2` belong to the
kqueue work: ask before touching them.

### Phases 3–6

3. Libraries other than libc (`lib/`: libutil, libm, libcrypt, libterminfo,
   libedit, …), same method.
4. Utilities that pkgsrc and administration use first: sed, awk, find, xargs,
   grep, install, mtree, pax, patch, diff, m4, stat, env, su, newsyslog,
   cron, syslogd.
5. `libexec/ld.elf_so`, by hand, against #536 and #541 (test182 and the
   shared-library tests).
6. `share/` (`mk` files with great care), terminfo, data.

## How to do a batch

1. Worktree from the top of the stack: `git worktree add -b
   feat/netbsd11-05-time ../minix-nb05 feat/netbsd11-04-gen` (or from devel
   once the stack has merged).
2. `releasetools/nbsync.py report PATH...` to see the work, then
   `merge --conflicts`, and resolve the conflicts by hand. Carry `__minix`
   changes forward; drop them only where netbsd-11 makes them unneeded.
3. New upstream files (`new-upstream`) are decisions: add them with `SRCS`,
   prototypes, set-list entries and man pages (`minix-man/mi`), or leave them
   out and note why.
4. New symbols: bump libc's minor in `lib/libc/shlib_version` and every set
   list that names `libc.so.12.N` (`grep -rn 'libc.so.12\.' distrib/sets`).
5. Write `docs/netbsd-sync/NN-name.sh` (copy `04-libc-gen.sh`) with the
   `--hold` and `--note` decisions; run it to generate `NN-name.tsv` against
   the commit before the batch. Add the row to `README.md`'s table.
6. Build, test (below), commit as `libc: <area> from netbsd-11`, push, open
   the PR stacked on the previous batch, then commit "docs/netbsd-sync:
   batch NN is #N".
7. Enable that area's ATF tests if they were `minix-false` (as #594 did for
   gen), with `atf_tc_expect_fail("MINIX: ...")` under `#ifdef __minix`
   for failures that are MINIX bugs, not libc. Report those bugs.

## Setup on a new machine

- The repository, and NetBSD's git mirror next to it as `../netbsd-src`:
  the recipe is in `README.md` ("Setup"), about 350 MB. Add `/tests/` and
  `/share/` to the sparse set before batches that need them.
- Host: clang 22 (`/usr/bin/clang-22`), python3, QEMU with KVM. MINIX on
  QEMU needs `-cpu host` (it requires FSGSBASE).
- **Build** (a fresh objdir needs `tools` once; later builds add `-u` and
  drop `tools`):

  ```sh
  sh build.sh -c clang-22 -j$(nproc) -mamd64 -O ../build-nb -T ../build-nb/tooldir \
      -U -V MKLLVMCMDS=no -V HOST_CFLAGS="-O -std=gnu17" tools release
  grep -q 'Successful make release' <log> || echo FAILED
  # plain ISO and ATF ISO
  OBJ=../build-nb CREATE_IMAGE_ONLY=1 CROSS_TOOLS=../build-nb/tooldir/bin \
      ALLOW_NO_COMPILER=yes IMG=../build-nb/minix_amd64.iso \
      bash releasetools/amd64_cdimage.sh
  OBJ=../build-nb CREATE_IMAGE_ONLY=1 CROSS_TOOLS=../build-nb/tooldir/bin \
      ALLOW_NO_COMPILER=yes SETS="minix-base minix-man minix-tests tests" \
      IMG=../build-nb/minix_amd64_atf.iso bash releasetools/amd64_cdimage.sh
  ```

  `CREATE_IMAGE_ONLY` and `CROSS_TOOLS` matter: without them the image
  script starts a build of its own. Check each step's exit status before
  testing, or you test the previous ISO.
- One objdir per worktree. Reusing an objdir for another worktree gives
  stale binaries (make compares mtimes): build fresh, or rewrite every path
  in the objdir's text files (`grep -rlIZ OLD . | xargs -0 sed -i s#OLD#NEW#g`)
  and accept the risk. A destdir holding a newer `libc.so.12.N` than the
  tree makes `checkver` fail: delete it first.

## Testing

- **Quick suite:**
  `python3 releasetools/qemutest.py --iso ../build-nb/minix_amd64.iso --suite quick --smp 1 --test-timeout 1500 --boot-retries 8 --log-dir ../qt/smp1`
  and again with `--smp 2`. Compare with devel: test 51 fails there too.
  Until the kernel timer fix lands, run qemutest through a wrapper that
  replaces `-cpu host` with `-cpu host,-tsc-deadline` (see Traps), or use
  `qemutest-kyua.py` with `QT_CMD` for ad-hoc commands.
- **ATF:** `QT_KYUA_DIR="lib/libc/gen lib/libc/locale" releasetools/qemutest-kyua.py --iso ../build-nb/minix_amd64_atf.iso --suite kyua --boot-retries 8 --log-dir ../qt/atf`.
  It prints the verdict counts and every unexpected result, and already uses
  `-tsc-deadline`. (`qemutest.py --suite kyua` alone needs `kyua report-tap`,
  which this kyua lacks.) To run anything else in a booted guest:
  `QT_CMD='...'`; the output lines start with `CHECK$ ` in `serial.log`.
- **pkgsrc smoke test:** cross-build bash, curl, git-base and python313
  with pkgsrc-ng against the batch's `destdir.amd64`, from a fresh
  bootstrap, and compare with the previous batch. The recipe and its traps
  are in `pkgsrc-smoke-nb/HANDOFF.md` on David's machine (`run-smoke.sh`):
  the pkgsrc-ng session ran it for 01–04 and handed it off; batches 05+
  need a new owner, which may be the session doing the batches. Ask David.
  Never publish packages built against a branch's libc.
- A full-image boot and the suite for any batch that changes an ABI.

## Traps

- **Boot stalls and sleep hangs under KVM.** On `-cpu host` the MINIX
  kernel's TSC-deadline LAPIC timer can lose its tick: about 2 boots in 3
  sit forever after "BSP-pre-switch_to_user" (RIP in `halt_cpu`), and
  quick-suite tests that sleep (32, 76, 79, 131, 162) or ATF runs hang. It
  predates the sync (devel's ISOs do it too) and a kernel fix is in progress
  elsewhere (`lapic_restart_timer`, `minix/kernel/arch/x86_64/apic.c`). Use
  `-cpu host,-tsc-deadline` until it lands. On another host it may not show
  at all; if a run hangs, try that first.
- **The build's clang finds its own `<float.h>`**, which does not include
  ours, so `_FLOAT_IEEE754` is undefined unless `<sys/float_ieee754.h>` is
  included. A test that silently compiles to "not available on this
  architecture" is this.
- **Tests that check `__NetBSD__`** take the "other system" branch on MINIX,
  which does not define it. Add `|| defined(__minix)` where our libc
  behaves as NetBSD's.
- **`no-base` files** (revision on a NetBSD branch, not in netbsd-11's
  history): merge by hand against the trunk revision they branched from,
  as batch 04 did for `vis.c`.
- **Set lists:** never delete a line to silence a build error. Mark it
  obsolete or fix the build. Failures from set lists and destdir mistakes
  show up at boot, not at build time.
- **Stale objects** after a big resync of a directory: delete that directory's
  objdir subtree.
- **Hidden consumers:** grep the whole tree before removing a file.

## Coordination

- `minix/lib/libc/sys/` (MINIX's system calls) and the kernel and servers are
  not the sync's; a MINIX bug found by a test goes to David, who routes it.
- Tell the pkgsrc work (via David) when a batch adds functions or headers,
  so its patches can be dropped.
- Commit freely; push and open PRs only when David says so.
- Never put private keys or credentials in the repository or in handoffs.
