#!/usr/bin/env python3
"""Run the ATF tests of one /usr/tests subdirectory (or any command) in a
MINIX guest, through qemutest.py.

qemutest's own "kyua" suite needs `kyua report-tap`, which this kyua lacks,
and always runs the whole of /usr/tests.  This wrapper boots the image the
same way and replaces that command:

  QT_KYUA_DIR="lib/libc/gen lib/libc/locale"   one or more /usr/tests subdirs
  QT_CMD='...'                                 or a shell command of your own
  QT_CPU=host,-tsc-deadline                    the -cpu value (this default
                                               keeps the guest's LAPIC timer
                                               alive; see below)

All other arguments are qemutest.py's; use --suite kyua and an ISO built with
the tests sets (SETS="minix-base minix-man minix-tests tests"):

  QT_KYUA_DIR=lib/libc/gen releasetools/qemutest-kyua.py \\
      --iso ../build-nb/minix_amd64_atf.iso --suite kyua --boot-retries 8 \\
      --log-dir ../qt/gen

Output lines in the guest are prefixed "CHECK$ ".  When the guest is done,
the wrapper prints the kyua verdict counts and every result that is neither
passed, skipped nor an expected failure, and exits 1 if there is one.
(qemutest itself then reports "kyua ok=0 not-ok=0": ignore that line.)

On `-cpu host` the MINIX kernel's TSC-deadline timer path can lose its tick
under KVM: boots hang after "BSP-pre-switch_to_user" and tests that sleep
hang.  `-tsc-deadline` makes the kernel use the LAPIC one-shot timer.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemutest  # noqa: E402

CPU = os.environ.get("QT_CPU", "host,-tsc-deadline")
DIRS = os.environ.get("QT_KYUA_DIR", "").split()
CMD = os.environ.get("QT_CMD")
if not DIRS and not CMD:
    sys.exit("qemutest-kyua: set QT_KYUA_DIR or QT_CMD")
if not CMD:
    CMD = "; ".join("cd /usr/tests/%s && kyua test" % d for d in DIRS)

_popen = qemutest.subprocess.Popen


def popen(cmd, *a, **k):
    if CPU and isinstance(cmd, list) and "-cpu" in cmd:
        cmd = list(cmd)
        cmd[cmd.index("-cpu") + 1] = CPU
    return _popen(cmd, *a, **k)


qemutest.subprocess.Popen = popen

_run = qemutest.Serial.run


def run(self, cmd, timeout):
    if "kyua test" in cmd:
        cmd = "( %s ) 2>&1 | sed 's/^/CHECK$ /'" % CMD
    elif DIRS and "/usr/tests/Kyuafile" in cmd:
        cmd = cmd.replace("/usr/tests/Kyuafile",
                          "/usr/tests/%s/Kyuafile" % DIRS[0])
    return _run(self, cmd, timeout)


qemutest.Serial.run = run


def summary(logdir):
    path = os.path.join(logdir, "serial.log")
    if not os.path.exists(path):
        return 0
    counts, bad = {}, []
    with open(path, "rb") as f:
        for raw in f:
            line = raw.decode("utf-8", "replace").rstrip("\r\n")
            m = re.match(r"CHECK\$ (\S+)  ->  (\w+)", line)
            if not m:
                continue
            counts[m.group(2)] = counts.get(m.group(2), 0) + 1
            if m.group(2) not in ("passed", "skipped", "expected_failure"):
                bad.append(line[len("CHECK$ "):])
    print("qemutest-kyua: " + ", ".join(
        "%s %d" % kv for kv in sorted(counts.items())) if counts else
        "qemutest-kyua: no kyua results in the transcript")
    for b in bad:
        print("qemutest-kyua: " + b)
    return 1 if bad or not counts else 0


def main():
    rc = qemutest.main()
    logdir = None
    argv = sys.argv[1:]
    for i, a in enumerate(argv):
        if a == "--log-dir" and i + 1 < len(argv):
            logdir = argv[i + 1]
        elif a.startswith("--log-dir="):
            logdir = a.split("=", 1)[1]
    if logdir and QT_KYUA_RESULTS:
        rc = rc or summary(logdir)
    return rc


QT_KYUA_RESULTS = not os.environ.get("QT_CMD")

if __name__ == "__main__":
    sys.exit(main())
