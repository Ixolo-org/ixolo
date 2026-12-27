# Package signing

Ixolo's binary packages are signed with an OpenPGP key. The base system
carries the public part, so that `pkg_add` can check that a package was
built by the project.

## The key

| part | fingerprint | use | expires |
|---|---|---|---|
| master | `F875 28FD 886F 9339 1721  6D85 BE4C FBF7 0E86 3332` | certifies only | never |
| subkey | `1739 1DEA E6C7 FA8F 3C93  CEC5 FD9E DC69 52B9 4785` | signs packages | 2028-12-21 |

User ID: `Ixolo packages <packages@ixolo.org>`.

Only the public keyring is in this tree (`etc/pkg/ixolo-packages.gpg`).
The project keeps the master key's secret part, outside CI, and uses it
only to extend, add or revoke subkeys. Packages are signed in CI with the
subkey.

## Where the keyring lives

- The base system installs `/etc/pkg/ixolo-packages.gpg`, and
  `/usr/pkg/etc/pkg_install.conf` with
  `GPG_KEYRING_VERIFY=/etc/pkg/ixolo-packages.gpg`.
- The `security/ixolo-keyring` package (pkgsrc-ng) installs newer versions
  of the keyring as `/usr/pkg/share/ixolo-keyring/ixolo-packages.gpg`.
  Its install script points
  `GPG_KEYRING_VERIFY` at that copy, and its deinstall script points it back.
  It only touches the line while it names one of those two paths, so a
  setting of your own is left alone.
- A package never overwrites `/etc/pkg/ixolo-packages.gpg`: that file
  belongs to the base system, and each new image ships the newest keyring.
  An OS upgrade can reset the line in `pkg_install.conf` to `/etc/pkg`,
  which is safe for the same reason. `ixolo-keyring activate` points it
  at the package's copy again (`deactivate` and `status` also exist).

`pkg_install` has no list of keyrings to fall back on: if
`GPG_KEYRING_VERIFY` names a file that does not exist, every verified
`pkg_add` fails. That is why the line is switched, not preset.

## Verification

`VERIFIED_INSTALLATION=never` for now, because the published packages are
not signed yet. It becomes `always` with the first signed release.

## Renewal

`pkg_install` rejects a package once the key that signed it has expired,
even if the signature was made while the key was valid ("Pubkey expired").
Extending the subkey's expiry and shipping the updated keyring makes the
same packages install again. So:

- Extend the subkey once a year, with the master key. The
  fingerprint does not change.
- Publish the new keyring in `security/ixolo-keyring`, signed with the
  current key, at least six months before the old expiry. A system that
  has not updated by then can only be fixed by hand.
- Copy the new keyring to `etc/pkg/ixolo-packages.gpg` here too, so new
  images ship it.

The first extension is due by 2027-12, for the 2028-12-21 expiry.

## Checking the keyring

    gpg --show-keys --with-subkey-fingerprints /etc/pkg/ixolo-packages.gpg

The fingerprints must match the table above.
