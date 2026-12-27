# Contributing to Ixolo

Pull requests are welcome: bug fixes, drivers, ports, tests and
documentation alike. This page describes how the repository is run.

## Branches

There is one long-lived branch, **`main`**. It is always expected to build,
boot and pass the test suites; CI checks that on every pull request.

| Branch | Purpose |
|---|---|
| `main` | All development. Every change arrives through a pull request. |
| `feat/…`, `fix/…`, `docs/…`, `ci/…`, `test/…`, `chore/…` | Short-lived work branches, cut from `main` and deleted after the merge. |
| `release/X.Y` | Created only when a released version needs fixes while `main` has moved on. See [`docs/RELEASING.md`](docs/RELEASING.md). |

Releases are tags (`vX.Y.Z`) on `main` or on a `release/X.Y` branch, each
with a GitHub Release. There is no separate "stable" branch: the latest tag
is the stable version.

## Making a change

1. Cut a branch from an up-to-date `main`: `git switch -c fix/short-name main`.
2. Keep it to one logical change. A large piece of work goes in as a series
   of pull requests, each of which leaves `main` working. Stacked pull
   requests are fine; say in the description which one each is based on.
3. Build and test locally (below) before opening the pull request.
4. Open the pull request against `main` and fill in the template.
5. CI must pass and the review comments must be resolved before the merge.
6. If `main` has moved, rebase or merge it into your branch; do not leave a
   branch open for weeks.

Work that is not finished must not break `main`. Keep it out of the default
build (a `MK…` variable set to `no`, a driver not started from `rc`, a test
listed in an xfail file with the reason) until it is ready.

## Building and testing

The README has the full instructions. On a running Ixolo system the source
tree is at `/usr/src`. To cross-build from another system, in short:

```sh
sh build.sh -c clang-22 -j16 -mamd64 -O ../build -U tools release
OBJ=../build bash releasetools/amd64_cdimage.sh
python3 releasetools/qemutest.py --iso minix_amd64.iso --suite boot
python3 releasetools/qemutest.py --iso minix_amd64.iso --suite quick \
    --xfail releasetools/qemutest.xfail
```

CI (`.github/workflows/ci.yml`) builds the amd64 release and runs the quick
suite, pjdfstest and the MFS crash tests under QEMU, on one and two CPUs. A
full run takes hours, so run at least the boot test and the tests near your
change before pushing.

- A new feature or a bug fix comes with a test where one is practical.
- If your change makes a test in an xfail list pass, remove it from the list
  in the same pull request: CI fails on an unexpected pass.
- If you add, remove or rename an installed file, update `distrib/sets`.

## Commits

- Subject line: `area: what changed`, in the imperative or as a statement
  of the new behaviour, for example `vfs: FIONREAD on pipes and FIFOs`.
  The area is the component (`kernel`, `vfs`, `pm`, `libc`, `releasetools`,
  `ci`, `docs`, a driver name, ...).
- The body says why, and what was tested.
- For a security fix, name the CWE.
- For imported third-party code, one package per commit, following
  [`docs/THIRD_PARTY.md`](docs/THIRD_PARTY.md).

## Code

- Follow the BSD style (KNF) of the surrounding code. Do not reformat code
  you are not changing: the tree is synchronised with NetBSD, and
  gratuitous differences make every later sync harder.
- For the same reason, do not move or rename directories. The layout
  (`bin`, `sbin`, `usr.bin`, `lib`, `sys`, `external/<licence>/`, `minix/`)
  is NetBSD's, and `build.sh` and the sync tools depend on it. Changes to
  code that comes from NetBSD follow [`docs/netbsd-sync/README.md`](docs/netbsd-sync/README.md).
- Prefer `strlcpy`/`strlcat` to `strcpy`/`strcat`, and `snprintf` to
  `sprintf`.
- Call the system *Ixolo* and the kernel *MINIX*, and never rename the
  identifiers listed in [`docs/NAMING.md`](docs/NAMING.md).

## Reporting bugs

Use [GitHub issues](https://github.com/Ixolo-org/ixolo/issues). Give the
commit or release, the QEMU command line or the hardware, and the serial log
if the system did not boot. Security problems go through the private channel
described in [`SECURITY.md`](SECURITY.md), not a public issue.

## Licence

Ixolo is BSD-3-Clause (see `LICENSE`). By contributing you agree that your
work is released under the same licence. Third-party code keeps its own
licence and lives under `external/` in the directory for that licence.
