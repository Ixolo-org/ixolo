# MFS version 4 — design

Status: wide inode, journal, xattrs, ACLs and chflags are done; December 2026
adds files up to 4 TiB and volumes past 4 TiB (`LARGE`) and nanosecond times
(`NSEC`).  See §9 for the December 2026 plan and §10 for other formats that
share the name.
Target milestone: MINIX **4.0.0** (amd64, SMP, IPC fastpath, pthreads/LWPs,
modern toolchain). MFS V4 is the on-disk filesystem story for that release.

## 1. Motivation

MFS V3 has served well but carries a set of limitations that are baked into its
on-disk format and therefore cannot be lifted without a format change:

| Limitation | Where (V3) | Consequence |
|---|---|---|
| **2 GB max file size** | `s_max_size`/`d2_size`/`i_size` are `i32_t` (`super.c:323`, `type.h:12`) | files capped at `INT32_MAX`, even though the inode can *address* ~4.3 GB |
| **Year-2038 cliff** | `d2_atime/mtime/ctime` are `i32_t` (`type.h:13-15`) | on-disk timestamps overflow in Jan 2038 |
| **≤65535 hard links** | `d2_nlinks` is `u16_t`, flagged `HACK!` (`type.h:9`) | link count saturates |
| **16-bit gid** | `d2_gid` is `u16_t`, flagged `HACK!` (`type.h:11`) | gids > 65535 unrepresentable |
| **No inode flags** | no field exists | `chflags` (immutable/append-only) impossible |
| **No extended attributes** | no storage | `extattr`/xattr unsupported |
| **O(n) directory lookup** | linear scan (`path.c:135`) | large directories are slow |
| **No crash recovery** | clean/dirty flag only (`mount.c:39`) | unclean shutdown ⇒ offline `fsck` |

Rather than bumping the format once per fix, V4 introduces these together and —
crucially — does so behind an **extensible feature-flag mechanism**, so V4 is
intended to be the *last* format bump: journaling, xattr, directory indexing,
etc. arrive later as feature *bits*, never as V5.

## 2. Compatibility strategy

V4 uses a **new superblock magic** (`SUPER_V4 = 0x4d5b`) plus three 32-bit
**feature-flag masks** modelled on ext2/3/4 and UFS2:

* `s_feature_compat`    — informational; an implementation that does not know a
  bit may still mount read/write and ignore it.
* `s_feature_ro_compat` — an unknown bit here ⇒ mount **read-only** (the feature
  affects on-disk structures a writer must maintain, but a reader can ignore).
* `s_feature_incompat`  — an unknown bit here ⇒ **refuse to mount** (the layout
  cannot be safely interpreted without understanding the feature).

A single MFS driver supports **both V3 and V4**:

* **V3 volumes** continue to be read and written exactly as today. V4-only
  in-core superblock fields are forced to zero when a V3 superblock is read, so
  uninitialised on-disk bytes from old `mkfs` are never misinterpreted.
* **V4 volumes** are recognised by magic; their feature masks are checked
  against the driver's *supported* sets to decide mount disposition (RW / RO /
  refuse).

### Backward-compatibility note (intentional)

A *new* magic means **older MINIX releases cannot read a V4 volume** — their MFS
sees an unknown magic and declines cleanly (it already rejects non-V3 magics in
`read_super`). This is the accepted trade-off and the standard meaning of
"retro-compatibility" here: **the new MINIX reads old (V3) disks**, not the
reverse. Sites needing to move data to an older MINIX keep using V3 (`mkfs.mfs`
without `-4`). The alternative — keeping the V3 magic and gating everything on
feature flags (ext-style) — preserves more reverse compatibility but blurs the
4.0.0 milestone; we choose the explicit version bump.

## 3. On-disk format

### 3.1 Superblock (`struct super_block`)

All existing V3 fields keep their current offsets. New on-disk fields are
appended **after** `s_disk_version` (the previous last on-disk field) and before
the in-memory-only region. `LAST_ONDISK_FIELD` in `super.c` moves to the new
final reserved field so the serialised region covers them. The on-disk
superblock lives at offset 1024 within a ≥4 KB block, so there is ample room.

```
  ... existing V3 fields, through:
  char   s_disk_version;        /* format sub-version */
  /* --- V4 extension (meaningful only when s_magic == SUPER_V4) --- */
  u8_t   s_v4_pad8;             /* explicit padding for deterministic layout */
  u16_t  s_v4_pad16;
  u32_t  s_feature_compat;
  u32_t  s_feature_incompat;
  u32_t  s_feature_ro_compat;
  u32_t  s_v4_reserved[5];      /* reserved; must be zero */
```

With `RO_COMPAT_SBX`, an extension follows `s_v4_reserved` (superblock
offsets; the superblock is at byte 1024 of the device):

```
  68   s_uuid[16]        random (version 4) UUID, set by mkfs.mfs
  84   s_backup_block    block holding a copy of the superblock: the last
                         block of the file system, marked in use
  88   s_sbx_reserved[8] must be zero
  120  s_sb_csum         CRC-32C of bytes 0-119; recomputed on every write
```

MFS refuses to mount a superblock whose checksum does not match and names
the backup; `fsck_mfs -b N` copies the backup at block N over it, marked dirty.  It is a
ro_compat feature because an older MFS zeroes everything past the fields it
knows when it writes the superblock.

On read: if `s_magic != SUPER_V4`, the four V4 fields are zeroed in core.
On write: V3 volumes carry zeroes here (harmless; beyond an old driver's read
window). V4 volumes carry their real masks.

### 3.2 Inode (`d4_inode`, 128 bytes) — Phase 1

V4 replaces the 64-byte `d2_inode` with a 128-byte `d4_inode` (selected by the
`INCOMPAT_WIDE_INODE` feature bit — see §4). All fields naturally aligned:

```
  off  field            type     fixes
  0    d4_size          u64_t    large files (>2 GB)
  8    d4_atime         i64_t    Y2038
  16   d4_mtime         i64_t    Y2038
  24   d4_ctime         i64_t    Y2038
  32   d4_crtime        i64_t    birth time (new)
  40   d4_mode          u16_t
  42   d4_pad0          u16_t
  44   d4_nlinks        u32_t    >65535 links
  48   d4_uid           u32_t    32-bit uid
  52   d4_gid           u32_t    32-bit gid
  56   d4_flags         u32_t    chflags (immutable/append/nodump/...)
  60   d4_xattr_zone    u32_t    zone holding xattrs, 0 = none (future)
  64   d4_zone[10]      zone_t   7 direct + single + double, and triple
                                 indirect with INCOMPAT_LARGE (else 0)
  104  d4_atime_ns      u32_t    nanoseconds of the four times, with
  108  d4_mtime_ns      u32_t    COMPAT_NSEC; 0 without it
  112  d4_ctime_ns      u32_t
  116  d4_crtime_ns     u32_t
  120  d4_orphan_next   u32_t    next inode on the orphan list (ORPHAN);
                                 0xFFFFFFFF at the end, 0 = not on it
  124  d4_reserved[1]   u32_t    reserved; must be zero
  128  (end)
```

Byte-order conversion uses the existing `conv2`/`conv4` helpers plus a new
`conv8` for the 64-bit fields (Phase 1).

## 4. Feature-flag catalogue

Bits are assigned as phases land. Phase 0 defines the masks and the *supported*
sets; the driver mounts a V4 volume RW only if it understands every incompat and
ro_compat bit set.

```
INCOMPAT   (unknown ⇒ refuse mount)
  0x0001  WIDE_INODE   128-byte d4_inode: large files, 64-bit time,
                       wide nlink/gid, inode flags          (Phase 1/2/3)
  0x0002  JOURNAL      metadata journal; its location in s_v4_reserved[0..1]
  0x0004  XATTR_BLOCK  xattrs in a dedicated zone format
  0x0008  LARGE        triple indirect blocks (files to 4 TiB at 4 KB
                       blocks) and 32-bit bit map block counts in
                       s_v4_reserved[2..3] (volumes past 4 TiB); the 16-bit
                       counts are kept too when they fit, else 0

RO_COMPAT  (unknown ⇒ mount read-only)
  0x0001  HASHDIR      hashed/indexed directories           (future)
  0x0002  SBX          superblock extension (below): UUID, backup
                       superblock, CRC-32C
  0x0004  ORPHAN       orphan list: head in s_v4_reserved[4]
                       (s_orphan_head), next in d4_orphan_next

COMPAT     (unknown ⇒ ignore, mount RW)
  0x0001  DIR_INDEX_HINT  advisory directory index hints    (future)
  0x0002  NSEC         nanoseconds of the times in the wide inode; an
                       older MFS reads whole seconds and writes 0 there
```

Phase 0 *supported* sets: `INCOMPAT_SUPPORTED = 0`, `RO_COMPAT_SUPPORTED = 0`.
A plain V4 volume (no flags) therefore mounts RW; any incompat bit refuses; any
ro_compat bit forces RO. Each later phase adds its bit to the supported set.

## 5. Phased plan

* **Phase 0 — substrate (this change).** `SUPER_V4` recognition + feature-flag
  machinery in the MFS server; `mkfs.mfs -4` creates a V4 superblock; `fsck.mfs`
  recognises V4. A plain V4 volume behaves exactly like V3 (V3-layout inodes;
  no incompat bits). Validates the version/flag plumbing end-to-end.
* **Phase 1 — wide inode (`INCOMPAT_WIDE_INODE`). DONE.** `d4_inode` (128 B),
  64-bit timestamps (Y2038), 32-bit nlink/uid/gid, inode flags field, `crtime`;
  the in-core inode is widened (`time_t` times, `nlink_t`/`uid_t`/`gid_t`,
  `i_flags`, `i_crtime`) and `rw_inode` dispatches to `new_icopy` (d2) or
  `new_icopy4` (d4) by the feature; `conv8` for the 64-bit fields; geometry
  (`s_inode_size`, inodes/block) chosen from the feature.  `mkfs.mfs -4` now
  creates a wide-inode V4 (sets `INCOMPAT_WIDE_INODE`, 128-byte inodes) via
  format-agnostic inode accessors.  `i_size` stays 32-bit in core (the 2 GB
  cap still holds) — widening it is Phase 2.
  `fsck.mfs` understands the 128-byte inode (`read_inode`/`write_inode`
  convert d2/d4 to a layout-agnostic in-memory inode; geometry is
  feature-aware).
* **Phase 2 — large files. DONE.** In-core `i_size` widened to `off_t`; a new
  in-core `s_max_filesize` is the zone-addressing capacity for a wide-inode FS
  (~4 GB at 4 KB blocks) and `s_max_size` for V2/V3; the grow/truncate checks
  use it.  `rw_chunk` no longer panics on / truncates a >4 GB position
  (`read_map`/`write_map` were already 64-bit).  MFS advertises **`RES_64BIT`**
  on a wide-inode mount so VFS does not clamp positions to `INT_MAX`
  (`req_readwrite_actual`); V3/plain-V4 must not, keeping their 2 GB limit.
  Validated: a 2.5 GB sparse file (write+read at offset 2.5 GB) round-trips and
  persists across remount on V4; the same write is rejected on V3.
* **Phase 3 — file flags.** `chflags`/`fchflags` via `d4_flags`
  (immutable/append-only first).
* **Phase 4+ — larger feature bits**, each on its own flag: hashed directories
  (`HASHDIR`, ro_compat) → extended attributes (`XATTR_BLOCK`) → metadata
  journaling (`JOURNAL`).

Two improvements are **format-independent** and apply to V3 and V4 alike; they
are tracked separately and may land before/around Phase 1: **noatime/relatime**
mount options and **fdatasync**.

## 6. Boot / root filesystem policy

The boot and root filesystems **stay V3** until V4 is proven and the boot path
(boot monitor / kernel ramdisk / `mkfs` defaults) can read V4. V4 is first
exercised as a **data filesystem** (a second partition / image). The default
`mkfs.mfs` output remains V3; `-4` opts in. The default flips to V4 only once
the full feature set and the boot path are validated.

## 7. Validation strategy

Per phase, in QEMU on amd64:

* `mkfs.mfs -4` a V4 image; mount RW; create/read/write/append/truncate/unlink
  files and directories; unmount; `fsck.mfs` reports clean.
* Confirm a **V3** image still mounts and round-trips unchanged.
* Confirm feature-flag semantics by injecting bits: an unknown **incompat** bit
  ⇒ mount refused; an unknown **ro_compat** bit ⇒ mount forced read-only.
* Host cross-check where possible (structural dump of the V4 superblock/inode).

## 8. Open questions

* Whether `LARGE_FILE` should be ro_compat (readers tolerate, writers maintain)
  or simply implied by `WIDE_INODE` (incompat). Current plan folds it into the
  wide inode (incompat) for simplicity.
* xattr storage layout (inline vs dedicated zone) — deferred to its phase.
* Journaling scope (metadata-only, ordered) — deferred; the `JOURNAL` incompat
  bit reserves the design space.

### Orphan list (RO_COMPAT_ORPHAN)

An inode is on the list while there is work left on it that a crash must not
lose: it has no links but is not freed yet (deleted while still open), or it
is being truncated.  unlink() adds it when the last link goes, and put_inode()
removes it in the transaction that frees it.  A truncate sets the new size,
adds the inode, frees the tail (committing the journal on the way when the
transaction nears the journal's 8192-block buffer) and removes it.  The head
lives in the superblock, which these updates write through the journal (not
write_super(), which flushes everything); mount rereads the superblock after a
journal replay.  At a read-write mount, after replay, MFS finishes each listed
inode: one without links is freed, one with links loses everything past its
size.  fsck.mfs counts the listed inodes and their zones as in use.  It is a
ro_compat feature because an older MFS would free a listed inode without
unlinking it from the list.

## 9. December 2026 plan

Decided 16 December 2026, in priority order, one feature flag and one PR
series each.  `mkfs.mfs` sets every new feature by default: there are no
installations to stay compatible with.

0. Correctness: block sizes are powers of two from 4 to 32 KB; `read_map()`
   bound.
1. and 2. `INCOMPAT_LARGE`: files to 4 TiB, volumes to 16 TiB at 4 KB blocks.
3. `COMPAT_NSEC`: nanosecond times, and birth time in `stat`.
4. A volume UUID, a CRC32C of the superblock and a backup superblock, in an
   extension area after the current superblock fields.  An older driver
   zeroes block 0 past the fields it knows when it writes the superblock,
   so anything stored there must be ro_compat or incompat.
5. An orphan list: files deleted while open and interrupted truncates are
   finished at mount, not left to fsck.
6. Extents with 64-bit block numbers: only once a volume past 16 TiB or
   large-file throughput calls for it.

## 10. Other formats called MFS4

This format is "MFS v4" of Ixolo, recognised by the magic `0x4d5b` in the V3
superblock layout.  Other MINIX derivatives have designed unrelated formats
under the same name; they are not compatible with this one, and neither
driver mounts the other's volumes.  One example, as of December 2026:
eclairdosesleekman/minix, whose "MFS4" has the 8-byte magic `"MFS4FS"` at
byte 1024, fixed 4 KB blocks and its own inode layout
(`minix/include/minix/mfs4_disk.h` there).  Moving data between the two
takes a format both read, such as a tar archive or ext2.
