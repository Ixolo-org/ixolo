# Security policy

## Reporting a vulnerability

Please do not open a public issue for a security problem.

Report it privately through GitHub: on the repository page, **Security →
Report a vulnerability**. That opens a private advisory that only the
maintainers can see.

Include what you can of the following:

- the affected component (kernel, a server, a driver, a library, a command)
  and the commit or release you tested;
- how to reproduce it, ideally with a small test program or the QEMU command
  line;
- what an attacker gains (crash, information leak, privilege escalation,
  escape from a driver or server into the kernel, ...).

You should get an acknowledgement within a week. Ixolo is maintained by a
small team, so please allow time for a fix before publishing details; we will
agree a disclosure date with you and credit you in the release notes unless
you prefer otherwise.

## Supported versions

Ixolo is pre-1.0. Security fixes go to `main` and are shipped in the next
release. Older releases are patched only while a `release/X.Y` branch exists
for them; see [`docs/RELEASING.md`](docs/RELEASING.md).

## Third-party code

Bugs in bundled software (`external/`, `crypto/external/`, lwIP, ...) are
best reported to its upstream project as well. Tell us too if Ixolo ships
an affected version; [`docs/THIRD_PARTY.md`](docs/THIRD_PARTY.md) lists what
is bundled and how it is updated.
