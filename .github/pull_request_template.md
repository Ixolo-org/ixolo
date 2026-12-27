## What and why

<!-- What this changes and the problem it solves. Link the issue or the
     dotPulse task (DP-123) if there is one. -->

## How it was tested

<!-- Which suites you ran (qemutest.py boot / quick / pjdfstest, --smp 1 and 2,
     ATF), and on what. Say so if something was not tested. -->

## Checklist

- [ ] One logical change, based on `main`
- [ ] New or changed behaviour has a test, or the reason it has none is above
- [ ] `distrib/sets` lists updated for added, removed or renamed installed files
- [ ] `qemutest*.xfail` updated if a listed test now passes or a new one is expected to fail
- [ ] Docs and `RELEASE_NOTES.md` ("Unreleased") updated for user-visible changes
- [ ] Naming rules in `docs/NAMING.md` respected (Ixolo the system, MINIX the kernel)
