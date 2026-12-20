#!/usr/bin/env python3
"""Crash tests of the MFS journal's write-ahead order.

A first guest makes a file system on a disk image (c0d1), leaves a
transaction open and is killed: QEMU is terminated, so what reached the
image is what a power cut leaves.  A second guest mounts the image (journal
recovery), lists it, unmounts it and runs fsck_mfs, which must find nothing
wrong; and a removed file that comes back must have its own data.

The image cannot be taken from inside the guest: a mounted device's block
special file is read through the file system that has it mounted, so a copy
holds its cache, uncommitted blocks included.

    releasetools/mfscrash.py --iso minix_amd64.iso [--smp N] [case ...]

A transaction commits after at most 64 requests (fewer on a small volume), so
the disk is 64 MB and each case makes few requests after a sync.
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemutest as q    # noqa: E402

MP = '/tmp/m'
SETUP = ('mkfs.mfs -B 4096 /dev/c0d1 >/dev/null && mkdir -p %s && '
         'mount /dev/c0d1 %s >/dev/null' % (MP, MP))
CASES = {
    # Reading more blocks than the cache holds while a transaction is open:
    # the cache evicted the oldest blocks, dirty ones too, and evicting one
    # wrote every dirty block home ahead of the commit.
    'evict': [SETUP,
              'dd if=/dev/zero of=%s/big bs=65536 count=64 2>/dev/null && '
              'umount /dev/c0d1 >/dev/null && mount /dev/c0d1 %s >/dev/null'
              % (MP, MP),
              'sync && mkdir %s/e1 %s/e2 && '
              'dd if=%s/big of=/dev/null bs=4194304 2>/dev/null'
              % (MP, MP, MP)],
    # A write after a remove, in the same transaction: the new file got the
    # zones the remove freed, and its data went home ahead of the commit, over
    # the removed file's.
    'reuse': [SETUP,
              'yes 0123456789abcdef | head -c 2097152 >%s/a && cksum <%s/a'
              % (MP, MP),
              'sync && rm %s/a && '
              'dd if=/dev/zero of=%s/c bs=2097152 count=1 2>/dev/null'
              % (MP, MP)],
}
CHECK = ['mkdir -p %s && mount /dev/c0d1 %s >/dev/null && ls -l %s && '
         '{ [ ! -f %s/a ] || cksum <%s/a; } && umount /dev/c0d1 >/dev/null'
         % (MP, MP, MP, MP, MP),
         '/sbin/fsck_mfs /dev/c0d1 </dev/null']
BAD = re.compile(r'zone in|in use in|error|missing|wrong|bad |duplicate|'
                 r'out-of-range|not free|nlink|link count|not updated|'
                 r'instead of|not cleared', re.I)
SUM = re.compile(r'\d+ \d+$')


def guest(o, logdir, disk):
    os.makedirs(logdir, exist_ok=True)
    a = argparse.Namespace(iso=o.iso, kernel=None, smp=o.smp, mem=1024,
                           drive=disk, suite='boot', tests=None,
                           boot_retries=2, boot_timeout=300,
                           qemu='qemu-system-x86_64', log_dir=logdir,
                           kvm=q.kvm_usable(), no_kvm=False)
    return q.fresh_guest(a, open(os.path.join(logdir, 'serial.log'), 'wb'))


def run(g, cmds):
    """Run the commands; their output, or None and what went wrong."""
    outs = []
    for c in cmds:
        try:
            rc, out = g.ser.run(c, 600)
        except q.Timeout:
            return None, '%s: no answer' % c
        outs.append(out)
        if rc != 0:
            return None, '%s: exit status %s\n%s' % (c, rc, out)
    return outs, None


def sums(text):
    return [l.strip() for l in text.splitlines() if SUM.match(l.strip())]


def case(o, name):
    """Run one case; None if it passes, else what went wrong."""
    disk = os.path.join(o.log_dir, name + '.img')
    with open(disk, 'wb') as f:
        f.truncate(64 << 20)
    g = guest(o, os.path.join(o.log_dir, name + '-1'), disk)
    if g is None:
        return 'the first guest did not boot'
    outs, err = run(g, CASES[name])
    g.stop()                    # the crash
    if err:
        return err
    before = sums('\n'.join(outs))
    g = guest(o, os.path.join(o.log_dir, name + '-2'), disk)
    if g is None:
        return 'the second guest did not boot'
    outs, err = run(g, CHECK)
    g.stop()
    if err:
        return err
    after = sums(outs[0])
    if after and after != before:
        return 'a removed file came back with other data (cksum %s, was %s)' \
            % (after, before)
    if any(BAD.search(l) for l in outs[1].splitlines()):
        return 'fsck_mfs:\n' + outs[1]
    return None


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--iso', required=True)
    p.add_argument('--smp', type=int, default=1)
    p.add_argument('--log-dir', default='mfscrash-logs')
    p.add_argument('cases', nargs='*', help='default: all (%s)'
                   % ' '.join(sorted(CASES)))
    o = p.parse_args()
    os.makedirs(o.log_dir, exist_ok=True)
    failed = 0
    for name in o.cases or sorted(CASES):
        err = case(o, name)
        print('mfscrash: %-6s %s' % (name, 'ok' if err is None
                                       else 'FAIL: ' + err), flush=True)
        failed += err is not None
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
