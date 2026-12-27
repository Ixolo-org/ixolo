#!/usr/bin/env python3
"""Crash tests of the MFS journal's write-ahead order.

A first guest makes a file system on a disk image (c0d1), leaves a
transaction open and is killed: QEMU is terminated, so what reached the
image is what a power cut leaves.  In some cases it is killed while a
command still runs.  A second guest mounts the image (journal recovery),
lists it, runs the case's own check, unmounts it and runs fsck_mfs, which
must find nothing wrong.  The cases' checks: a file that comes back has its
own data; one whose transaction was committed comes back; a rename is all
or nothing.

The image cannot be taken from inside the guest: a mounted device's block
special file is read through the file system that has it mounted, so a copy
holds its cache, uncommitted blocks included.

    releasetools/mfscrash.py --iso minix_amd64.iso [--smp N] [--disk D]
                             [case ...]

A transaction commits after at most 64 requests (fewer on a small volume), so
the disk is 64 MB and each case makes few requests after a sync, or more than
64 where it wants the commit.  A commit is one chunk of the journal, as the
requests are bounded to a quarter of it.  A remove may commit part by part,
but only once it has dirtied a quarter of the cache (256 blocks): freed
indirect blocks are not written, so that is 256 zone bitmap blocks, a file
of 32 GB.  'midfree' crashes during the remove of a 400 MB file, which is
one commit.

The disk is on AHCI by default (--disk, as in releasetools/qemutest.py): the
legacy IDE disk writes some 60 times slower, too slow for 'midfree'.
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemutest as q    # noqa: E402

MP = '/tmp/m'
SETUP = ('mkfs.mfs -B 4096 /dev/c0d1 >/dev/null && mkdir -p %s && '
         'mount /dev/c0d1 %s >/dev/null' % (MP, MP))
# 'n' more requests: past the 64 after which a transaction commits.
MORE = ('i=0; while [ $i -lt %%d ]; do : >%s/t$i; i=$((i+1)); done' % MP)
NAMES = 'd1/f d2/f2 d1/sub d2/sub2'


class Case:
    """steps: commands in the first guest, before the crash; bg: a command
    the first guest is still running when it is killed, 'delay' seconds
    after it was sent; check: a command run in the second guest after the
    recovery, whose output 'verify' judges with the steps' (None: fine)."""

    def __init__(self, steps, bg=None, delay=0.0, disk_mb=64, check=None,
                 verify=None):
        self.steps, self.bg, self.delay = steps, bg, delay
        self.disk_mb, self.check, self.verify = disk_mb, check, verify


def sums(text):
    return [l.strip() for l in text.splitlines() if SUM.match(l.strip())]


def same_sums(before, after):
    """A file that is there after the recovery has the data it had."""
    b, a = sums('\n'.join(before)), sums(after)
    if a and a != b:
        return 'a file came back with other data (cksum %s, was %s)' % (a, b)
    return None


def one_name(before, after):
    """A rename is all or nothing: each pair has exactly one name, and the
    directory that moved still has its file."""
    have = set(re.findall(r'^HAVE (\S+)', after, re.M))
    for old, new in (('d1/f', 'd2/f2'), ('d1/sub', 'd2/sub2')):
        if (old in have) == (new in have):
            return 'after a rename: %s' % (
                'both %s and %s' % (old, new) if old in have
                else 'neither %s nor %s' % (old, new))
    if 'inner' not in after:
        return 'the moved directory lost its file'
    return None


def all_there(before, after):
    """The file is there with its data: the transaction that made it was
    committed, and its data had to be home before that."""
    if not sums(after):
        return 'the file is gone, although its transaction was committed'
    return same_sums(before, after)


CASES = {
    # Reading more blocks than the cache holds while a transaction is open:
    # the cache evicted the oldest blocks, dirty ones too, and evicting one
    # wrote every dirty block home ahead of the commit.
    'evict': Case([SETUP,
                   'dd if=/dev/zero of=%s/big bs=65536 count=64 2>/dev/null '
                   '&& umount /dev/c0d1 >/dev/null && '
                   'mount /dev/c0d1 %s >/dev/null' % (MP, MP),
                   'sync && mkdir %s/e1 %s/e2 && '
                   'dd if=%s/big of=/dev/null bs=4194304 2>/dev/null'
                   % (MP, MP, MP)]),
    # A write after a remove, in the same transaction: the new file got the
    # zones the remove freed, and its data went home ahead of the commit,
    # over the removed file's.
    'reuse': Case([SETUP,
                   'yes 0123456789abcdef | head -c 2097152 >%s/a && '
                   'cksum <%s/a' % (MP, MP),
                   'sync && rm %s/a && '
                   'dd if=/dev/zero of=%s/c bs=2097152 count=1 2>/dev/null'
                   % (MP, MP)],
                  check='[ ! -f %s/a ] || cksum <%s/a' % (MP, MP),
                  verify=same_sums),
    # data=ordered: a new file, then enough requests that its transaction
    # commits.  Its data must have gone home before the commit, or the
    # committed inode points at whatever the zones held.
    'ordered': Case([SETUP,
                     'sync && yes ordered-data-0123456789 | '
                     'head -c 1048576 >%s/d && cksum <%s/d && %s'
                     % (MP, MP, MORE % 80)],
                    check='[ ! -f %s/d ] || cksum <%s/d' % (MP, MP),
                    verify=all_there),
    # Renames across directories, a file and a directory (whose '..' and the
    # two parents' link counts change), with the transaction open.
    'rename': Case([SETUP,
                    'mkdir %s/d1 %s/d2 %s/d1/sub && echo hello >%s/d1/f && '
                    'echo inner >%s/d1/sub/g && sync' % ((MP,) * 5),
                    'mv %s/d1/f %s/d2/f2 && mv %s/d1/sub %s/d2/sub2 && %s'
                    % (MP, MP, MP, MP, MORE % 10)],
                   check='for p in %s; do [ -e %s/$p ] && echo HAVE $p; '
                   'done; cat %s/d*/sub*/g; true' % (NAMES, MP, MP),
                   verify=one_name),
    # An open file removed: it is on the orphan list when the machine dies,
    # and the recovery frees it (fsck: no leaked zones or inode).
    'orphan': Case([SETUP,
                    'yes x | head -c 4194304 >%s/o && sync' % MP,
                    'sleep 3600 <%s/o & sleep 1; rm %s/o && sync' % (MP, MP)]),
    # The machine dies while a large file is being removed, or just after:
    # the remove frees its zones in the running transaction, and the
    # recovery has either the whole file or none of it.  Its remove takes
    # about a quarter of a second.
    'midfree': Case([SETUP,
                     'dd if=/dev/zero of=%s/big bs=1048576 count=400 '
                     '2>/dev/null && sync' % MP],
                    bg='rm %s/big' % MP, delay=0.1, disk_mb=512),
}
CHECK = 'mkdir -p %s && mount /dev/c0d1 %s >/dev/null && ls -lR %s' % (
    MP, MP, MP)
UMOUNT = 'umount /dev/c0d1 >/dev/null'
FSCK = '/sbin/fsck_mfs /dev/c0d1 </dev/null'
BAD = re.compile(r'zone in|in use in|error|missing|wrong|bad |duplicate|'
                 r'out-of-range|not free|nlink|link count|not updated|'
                 r'instead of|not cleared|new map', re.I)
SUM = re.compile(r'\d+ \d+$')


def guest(o, logdir, disk):
    os.makedirs(logdir, exist_ok=True)
    a = argparse.Namespace(iso=o.iso, kernel=None, smp=o.smp, mem=1024,
                           drive=disk, disk=o.disk, suite='boot', tests=None,
                           boot_retries=2, boot_timeout=300,
                           qemu='qemu-system-x86_64', log_dir=logdir,
                           kvm=q.kvm_usable() and not o.no_kvm,
                           no_kvm=o.no_kvm)
    return q.fresh_guest(a, open(os.path.join(logdir, 'serial.log'), 'wb'))


def dev(g, cmd):
    """The command with the guest's name for the disk (the cases say c0d1)."""
    return cmd.replace('/dev/c0d1', q.disk_dev(g.args))


def run(g, cmds):
    """Run the commands; their output, or None and what went wrong."""
    outs = []
    for c in [dev(g, c) for c in cmds]:
        try:
            rc, out = g.ser.run(c, 600)
        except q.Timeout:
            return None, '%s: no answer' % c
        outs.append(out)
        if rc != 0:
            return None, '%s: exit status %s\n%s' % (c, rc, out)
    return outs, None


def case(o, name):
    """Run one case; None if it passes, else what went wrong."""
    c = CASES[name]
    disk = os.path.join(o.log_dir, name + '.img')
    with open(disk, 'wb') as f:
        f.truncate(c.disk_mb << 20)
    g = guest(o, os.path.join(o.log_dir, name + '-1'), disk)
    if g is None:
        return 'the first guest did not boot'
    before, err = run(g, c.steps)
    if not err and c.bg:
        g.ser.wait_prompt()
        try:
            g.ser.send(dev(g, c.bg) + '\n')
        except q.Timeout as e:
            err = '%s: %s' % (c.bg, e)
        time.sleep(c.delay)
    g.stop()                    # the crash
    if err:
        return err
    g = guest(o, os.path.join(o.log_dir, name + '-2'), disk)
    if g is None:
        return 'the second guest did not boot'
    cmds = [CHECK] + ([c.check] if c.check else []) + [UMOUNT, FSCK]
    after, err = run(g, cmds)
    g.stop()
    if err:
        return err
    if any(BAD.search(l) for l in after[-1].splitlines()):
        return 'fsck_mfs:\n' + after[-1]
    if c.verify:
        return c.verify(before, after[1])
    return None


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--iso', required=True)
    p.add_argument('--smp', type=int, default=1)
    p.add_argument('--no-kvm', action='store_true')
    p.add_argument('--disk', choices=sorted(q.DISKS), default='ahci',
                   help='how the disk is attached (default ahci)')
    p.add_argument('--log-dir', default='mfscrash-logs')
    p.add_argument('cases', nargs='*', help='default: all (%s)'
                   % ' '.join(sorted(CASES)))
    o = p.parse_args()
    os.makedirs(o.log_dir, exist_ok=True)
    failed = 0
    for name in o.cases or sorted(CASES):
        err = case(o, name)
        if err is None:         # a failed case's image stays, to look at
            os.remove(os.path.join(o.log_dir, name + '.img'))
        print('mfscrash: %-8s %s' % (name, 'ok' if err is None
                                       else 'FAIL: ' + err), flush=True)
        failed += err is not None
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
