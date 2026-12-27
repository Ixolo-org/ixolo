# Releasing Ixolo

Ixolo is developed on a single branch, `main`, and released by tagging it.
This page describes the version numbers, the steps of a release, and when a
maintenance branch is created.

## Version numbers

Releases are numbered `X.Y.Z` and tagged `vX.Y.Z`.

- **X** (major): 0 until the system is declared stable.
- **Y** (minor): a feature release. Raise it, and `DISTRO_PKG_ABI`, whenever
  the binary interface for packages changes incompatibly.
- **Z** (patch): fixes only, no ABI change.

A release candidate is tagged `vX.Y.Z-rc.N` and published as a prerelease.

The Ixolo version is independent of the MINIX version (`OS_RELEASE`,
`3.4.0`), which identifies the kernel interface and is not changed by an
Ixolo release. See [`NAMING.md`](NAMING.md). The tag `3.4.0` predates the
rename; it is also what keeps the history of the old `master` branch.

The version lives in one place, `DISTRO_RELEASE` in
`minix/include/minix/config.h`. The release workflow refuses a tag that does
not match it.

## Making a release

1. Check that `main` is green and that nothing listed under "Open bugs" in
   [`ROADMAP.md`](ROADMAP.md) blocks the release.
2. Open a pull request, `chore/release-X.Y.Z`, that:
   - sets `DISTRO_RELEASE` (and `DISTRO_PKG_ABI` if the ABI changed) in
     `minix/include/minix/config.h`;
   - renames the "Unreleased" section of `RELEASE_NOTES.md` to
     "Ixolo X.Y.Z (month year)" and adds a new, empty "Unreleased" above it;
   - updates the README where it names the version or its limitations.
3. Merge it once CI passes.
4. Tag the merge commit and push the tag:

   ```sh
   git switch main && git pull
   git tag -a vX.Y.Z -m "Ixolo X.Y.Z"
   git push origin vX.Y.Z
   ```

5. The tag starts `.github/workflows/release.yml`, which builds the full
   release (with the on-target toolchain, which CI leaves out), cuts the
   ISO, boots it under QEMU, and creates a **draft** GitHub Release with the
   ISO and its SHA-256 checksum attached.
6. Review the draft: paste the section from `RELEASE_NOTES.md` above the
   generated list of pull requests, test the ISO once by hand, and publish.
7. Update the web site (download link, roadmap).

Never move or delete a published tag. If a release is bad, fix it and
release `X.Y.Z+1`.

## Maintenance branches

There is no permanent stable branch. A `release/X.Y` branch is created only
when a released version needs a fix and `main` already contains changes that
must not ship with it:

```sh
git switch -c release/X.Y vX.Y.0
git push -u origin release/X.Y
```

- The fix is merged to `main` first, through a normal pull request, and then
  cherry-picked to `release/X.Y` in a second pull request (`git cherry-pick
  -x`). Fixing only the release branch is how fixes get lost.
- CI runs on `release/**` branches as it does on `main`.
- Patch releases are tagged on the branch (`vX.Y.1`, ...), following the
  steps above with the branch in place of `main`.
- When the next minor release is out and the branch is no longer supported,
  delete it. The tags keep its history.

## Snapshots

Every CI run on `main` uploads a test ISO as a workflow artifact, kept for
seven days. It has no on-target compiler and is meant for testing only. A
manual run of the release workflow (Actions → release → Run workflow) builds
a full image from any branch without creating a release. Do one before the
first tag of a release: it is the only check of the full build on GitHub.

## Repository settings to have in place

Check these before a release; they are not stored in the repository.

- Default branch: `main`.
- Branch protection on `main` and `release/**`: pull request required, the
  `build` and `test (…)` checks required, no force pushes, no deletion.
- Tag protection for `v*`: only maintainers can create them.
- "Automatically delete head branches" enabled.
- Private vulnerability reporting enabled (see [`SECURITY.md`](../SECURITY.md)).
