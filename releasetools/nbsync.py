#!/usr/bin/env python3
#
# nbsync.py: three-way merge of NetBSD files in this tree with a NetBSD branch.
#
# For each file that carries a $NetBSD$ ID:
#   base   = the NetBSD file at the revision its ID names (what was imported)
#   theirs = the same path on the target branch (netbsd-11 by default)
#   ours   = the file in this tree
# and `git merge-file ours base theirs` carries our changes onto theirs.
#
# It needs a partial clone of NetBSD's git mirror, outside the tree:
#   git clone --filter=blob:none --no-checkout --single-branch -b netbsd-11 \
#       https://github.com/NetBSD/src.git ../netbsd-src
#   git -C ../netbsd-src commit-graph write --reachable --changed-paths
#   git -C ../netbsd-src sparse-checkout set --no-cone /lib/ /include/ ...
#   git -C ../netbsd-src backfill --sparse    # history of those paths, once
#
# Usage:
#   releasetools/nbsync.py report [--manifest FILE] [--rev REV] PATH...
#   releasetools/nbsync.py merge  [--manifest FILE] [--conflicts]
#                                 [--hold PATH=WHY]... PATH...
#
# "report" changes nothing; it writes the manifest (TSV) and a summary.
# "merge" writes the clean results into the tree; with --conflicts it also
# writes conflicted files, with diff3 markers, for resolution by hand.
# Files NetBSD added under PATH are listed as new-upstream, never added.
# Those under an arch/ directory whose platform our tree dropped (it has
# .../arch but no .../arch/NAME) are left out and only counted (dropped-arch).
#
# Statuses:
#   identical        same as on the branch
#   clean-pristine   no local change: the result is NetBSD's file
#   clean-merged     local changes, carried onto NetBSD's file without conflict
#   conflicts        local changes that conflict (note: how many)
#   local-only       local changes, NetBSD unchanged since the import
#   no-base          the revision in our ID is not in the branch's history
#   no-id            no $NetBSD$ ID: a local file, or one that lost its ID
#   removed-upstream NetBSD deleted the file
#   not-in-netbsd    never at this path in NetBSD: a local addition
#   new-upstream     only in NetBSD
#   held             left as it is on purpose (note: why)
#
# Environment: NBSRC (default ../netbsd-src), NBREF (default netbsd-11).

import argparse
import os
import re
import subprocess
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NBSRC = os.path.abspath(os.environ.get("NBSRC", os.path.join(TOP, "..", "netbsd-src")))
NBREF = os.environ.get("NBREF", "netbsd-11")

ID_RE = re.compile(rb"\$NetBSD: ([^ $]+),v ([0-9.]+) (\d{4}/\d\d/\d\d \d\d:\d\d:\d\d) ")


def git(repo, *args, input=None, check=True):
    p = subprocess.run(["git", "-C", repo] + list(args), input=input,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if check and p.returncode != 0:
        raise RuntimeError("git %s: %s" % (" ".join(args), p.stderr.decode(errors="replace")))
    return p


class Blobs:
    """Batched blob reads from a repository (the NetBSD clone by default)."""

    def __init__(self, repo=None):
        self.p = subprocess.Popen(["git", "-C", repo or NBSRC, "cat-file", "--batch"],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def get(self, spec):
        self.p.stdin.write(spec.encode() + b"\n")
        self.p.stdin.flush()
        hdr = self.p.stdout.readline()
        if hdr.endswith(b" missing\n") or hdr.endswith(b" ambiguous\n"):
            return None
        size = int(hdr.split()[2])
        data = self.p.stdout.read(size)
        self.p.stdout.read(1)
        return data


def file_id(data, path):
    """The file's own $NetBSD$ ID: (rev, date) or None."""
    base = os.path.basename(path).encode()
    first = None
    for m in ID_RE.finditer(data):
        if m.group(1) == base:
            return m.group(2).decode(), m.group(3).decode()
        if first is None:
            first = m
    if first is not None:
        return first.group(2).decode(), first.group(3).decode()
    return None


def revkey(rev):
    return tuple(int(x) for x in rev.split("."))


def find_base(blobs, path, rev, date):
    """The NetBSD commit whose version of path carries ID rev."""
    out = git(NBSRC, "log", "--format=%H %at", NBREF, "--", path, check=False)
    if out.returncode != 0:
        return None
    commits = [l.split() for l in out.stdout.decode().splitlines()]
    if not commits:
        return None
    want = datetime.strptime(date, "%Y/%m/%d %H:%M:%S").replace(tzinfo=timezone.utc).timestamp()
    # The conversion keeps the CVS commit time as the author date: try the
    # commits closest to it first, then the rest.
    commits.sort(key=lambda c: abs(int(c[1]) - want))
    for h, _ in commits:
        data = blobs.get("%s:%s" % (h, path))
        if data is None:
            continue
        i = file_id(data, path)
        if i and i[0] == rev:
            return h, data
    return None


def tracked_files(paths, rev=None):
    """Regular files (no symlinks, no submodules) under paths."""
    out = git(TOP, "ls-tree", "-r", "-z", rev or "HEAD", "--", *paths).stdout
    files = []
    for ent in out.decode().split("\0"):
        if not ent:
            continue
        meta, path = ent.split("\t", 1)
        if meta.split()[0] in ("100644", "100755"):
            files.append(path)
    if rev is None:
        # The working tree: what is staged or checked out now.
        out = git(TOP, "ls-files", "-z", "--", *paths).stdout
        now = [p for p in out.decode().split("\0") if p]
        files = [p for p in now if os.path.isfile(os.path.join(TOP, p))
                 and not os.path.islink(os.path.join(TOP, p))]
    return files


def dropped_arch(path, rev=None, cache=None):
    """True if PATH is under .../arch/NAME/ and our tree (at REV, or the
    working tree when REV is None) has .../arch but no NAME directory in it:
    a platform we removed."""
    if cache is None:
        cache = {}
    parts = path.split("/")
    for i in range(len(parts) - 2):
        if parts[i] != "arch":
            continue
        arch_rel = "/".join(parts[:i + 1])
        if rev is None:
            key = (None, "/".join(parts[:i + 2]))
            if key not in cache:
                arch = os.path.join(TOP, *parts[:i + 1])
                cache[key] = os.path.isdir(arch) and \
                    not os.path.isdir(os.path.join(arch, parts[i + 1]))
            if cache[key]:
                return True
        else:
            tkey = (rev, arch_rel)
            if tkey not in cache:
                chk = git(TOP, "cat-file", "-t", "%s:%s" % (rev, arch_rel),
                          check=False)
                if chk.returncode != 0 or chk.stdout.strip() != b"tree":
                    cache[tkey] = None
                else:
                    out = git(TOP, "ls-tree", "-d", "-z", "--name-only", rev,
                              "--", arch_rel + "/", check=False)
                    cache[tkey] = {
                        p.decode() for p in out.stdout.split(b"\0") if p
                    }
            subdirs = cache[tkey]
            if subdirs is not None and "/".join(parts[:i + 2]) not in subdirs:
                return True
    return False


def upstream_files(paths):
    out = git(NBSRC, "ls-tree", "-r", "-z", "--name-only", NBREF, "--", *paths).stdout
    return [p for p in out.decode().split("\0") if p]


def merge3(ours, base, theirs):
    with tempfile.TemporaryDirectory() as d:
        fo, fb, ft = (os.path.join(d, n) for n in ("ours", "base", "theirs"))
        for f, data in ((fo, ours), (fb, base), (ft, theirs)):
            with open(f, "wb") as fh:
                fh.write(data)
        p = subprocess.run(["git", "merge-file", "-p", "--diff3",
                            "-L", "ixolo", "-L", "base", "-L", NBREF, fo, fb, ft],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if p.returncode < 0 or p.returncode > 127:
            raise RuntimeError("merge-file: " + p.stderr.decode())
        return p.returncode, p.stdout


def process(path, blobs, ourblobs, args):
    """Returns (status, ourrev, theirrev, note, result-or-None)."""
    if args.rev:
        ours = ourblobs.get("%s:%s" % (args.rev, path))
    else:
        with open(os.path.join(TOP, path), "rb") as fh:
            ours = fh.read()
    oid = file_id(ours, path)
    if oid is None:
        return "no-id", "", "", "", None
    ourrev, ourdate = oid
    theirs = blobs.get("%s:%s" % (NBREF, path))
    if theirs is None:
        last = git(NBSRC, "log", "-1", "--format=%h %as", NBREF, "--", path,
                   check=False).stdout.decode().strip()
        if last:
            return "removed-upstream", ourrev, "", "removed in " + last, None
        return "not-in-netbsd", ourrev, "", "never at this path", None
    tid = file_id(theirs, path)
    theirrev = tid[0] if tid else "?"
    if theirs == ours:
        return "identical", ourrev, theirrev, "", None
    fb = find_base(blobs, path, ourrev, ourdate)
    if fb is None:
        return "no-base", ourrev, theirrev, "rev %s not found" % ourrev, None
    _, base = fb
    local = base != ours
    if theirrev == ourrev or base == theirs:
        return "local-only", ourrev, theirrev, "upstream unchanged", None
    if not local:
        return "clean-pristine", ourrev, theirrev, "", theirs
    n, result = merge3(ours, base, theirs)
    minix = b"minix" in ours.lower()
    note = "minix" if minix else "unmarked local change"
    if n == 0:
        return "clean-merged", ourrev, theirrev, note, result
    return "conflicts", ourrev, theirrev, "%d; %s" % (n, note), result


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=("report", "merge"))
    ap.add_argument("paths", nargs="+")
    ap.add_argument("--manifest", help="write the manifest here (TSV)")
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count())
    ap.add_argument("--conflicts", action="store_true",
                    help="merge: also write conflicted files, with markers")
    ap.add_argument("--rev", help="report: read our files from this git "
                    "revision instead of the working tree")
    ap.add_argument("--hold", action="append", default=[], metavar="PATH=WHY",
                    help="merge: leave PATH as it is; the manifest says why")
    ap.add_argument("--note", action="append", default=[], metavar="PATH=TEXT",
                    help="add TEXT to PATH's note in the manifest")
    args = ap.parse_args()
    if args.rev and args.mode == "merge":
        ap.error("--rev is for report only")
    holds = dict(h.split("=", 1) for h in args.hold)
    notes = dict(n.split("=", 1) for n in args.note)

    paths = [os.path.relpath(os.path.abspath(p), TOP) for p in args.paths]
    tls = threading.local()

    def one(path):
        if not hasattr(tls, "blobs"):
            tls.blobs = Blobs()
            tls.ourblobs = Blobs(TOP)
        return path, process(path, tls.blobs, tls.ourblobs, args)

    files = tracked_files(paths, args.rev)
    ours_set = set(files)
    rows = []
    with ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for path, (status, orev, trev, note, result) in ex.map(one, files):
            if path in holds:
                note = "held (%s): %s" % (status, holds[path])
                status = "held"
            elif args.mode == "merge" and result is not None and \
                    (status != "conflicts" or args.conflicts):
                with open(os.path.join(TOP, path), "wb") as fh:
                    fh.write(result)
            if path in notes:
                note = "; ".join(x for x in (note, notes[path]) if x)
            rows.append((path, orev, trev, status, note))
    blobs = Blobs()
    dropped = 0
    dropped_cache = {}
    for path in upstream_files(paths):
        if path not in ours_set:
            if path not in holds and path not in notes and \
                    dropped_arch(path, args.rev, dropped_cache):
                dropped += 1
                continue
            data = blobs.get("%s:%s" % (NBREF, path))
            tid = file_id(data, path) if data is not None else None
            note = holds.get(path, notes.get(path, ""))
            rows.append((path, "", tid[0] if tid else "", "new-upstream", note))
    rows.sort()

    out = open(args.manifest, "w") if args.manifest else sys.stdout
    out.write("# nbsync %s of %s against %s (%s)\n" % (args.mode,
              args.rev or "the working tree", NBREF,
              git(NBSRC, "rev-parse", NBREF).stdout.decode().strip()))
    out.write("path\tours\t%s\tstatus\tnote\n" % NBREF)
    for r in rows:
        out.write("\t".join(r) + "\n")
    if out is not sys.stdout:
        out.close()
    counts = {}
    for r in rows:
        counts[r[3]] = counts.get(r[3], 0) + 1
    for k in sorted(counts):
        print("%-18s %5d" % (k, counts[k]), file=sys.stderr)
    if dropped:
        print("%-18s %5d  (not in the manifest)" % ("dropped-arch", dropped),
              file=sys.stderr)


if __name__ == "__main__":
    main()
