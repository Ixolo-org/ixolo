#ifndef __MFS_CONST_H__
#define __MFS_CONST_H__

/* Tables sizes */
#define V2_NR_DZONES       7	/* # direct zone numbers in a V2 inode */
#define V2_NR_TZONES      10	/* total # zone numbers in a V2 inode */

#define NR_INODES       4096	/* # slots in "in core" inode table; kept equal
				 * to NR_VNODES in vfs so that MFS can back every
				 * vnode VFS may hold open at once.  With fewer
				 * slots, get_inode() returns ENFILE once all are
				 * referenced even though VFS still has room.
				 */

#define INODE_HASH_LOG2   8     /* 2 based logarithm of the inode hash size */
#define INODE_HASH_SIZE   ((unsigned long)1<<INODE_HASH_LOG2)
#define INODE_HASH_MASK   (((unsigned long)1<<INODE_HASH_LOG2)-1)

/* Max. filename length */
#define MFS_NAME_MAX	 MFS_DIRSIZ


/* File system types. */
#define SUPER_MAGIC   0x137F	/* magic number contained in super-block */
#define SUPER_REV     0x7F13	/* magic # when 68000 disk read on PC or vv */
#define SUPER_V2      0x2468	/* magic # for V2 file systems */
#define SUPER_V2_REV  0x6824	/* V2 magic written on PC, read on 68K or vv */
#define SUPER_V3      0x4d5a	/* magic # for V3 file systems */
#define SUPER_V4      0x4d5b	/* magic # for V4 file systems */

#define V2		   2	/* version number of V2 file systems */
#define V3		   3	/* version number of V3 file systems */
#define V4		   4	/* version number of V4 file systems */

/* V4 feature flags (see MFSV4_DESIGN.md).  Three masks, modelled on ext2/UFS2:
 *  - incompat:  an unknown bit here means the FS must not be mounted at all.
 *  - ro_compat: an unknown bit here means the FS may only be mounted read-only.
 *  - compat:    an unknown bit here may be ignored; mount read/write is fine.
 * The driver mounts a V4 FS read/write only if it understands every incompat
 * and ro_compat bit that is set.  Phase 0 defines no features yet, so the
 * supported sets are empty: a plain V4 FS (no flags) behaves like V3.
 */
#define MFS_INCOMPAT_WIDE_INODE	0x00000001 /* 128-byte d4_inode (Phase 1) */
#define MFS_INCOMPAT_JOURNAL	0x00000002 /* metadata journal (future) */
#define MFS_INCOMPAT_XATTR_BLOCK 0x00000004 /* per-inode extended-attribute zone */
#define MFS_INCOMPAT_LARGE	0x00000008 /* triple indirect blocks (files past
					    * 4 GiB at 4 KB blocks) and 32-bit
					    * bitmap block counts in
					    * s_v4_reserved[2..3] (volumes past
					    * 4 TiB); needs WIDE_INODE */

#define MFS_RO_COMPAT_HASHDIR	0x00000001 /* hashed directories (future) */
#define MFS_RO_COMPAT_ORPHAN	0x00000004 /* orphan list: s_orphan_head and the
					    * inode's d4_orphan_next.  An older
					    * MFS would free listed inodes without
					    * unlinking them: it may only read. */
#define MFS_RO_COMPAT_SBX	0x00000002 /* superblock extension: UUID, backup
					    * superblock, CRC-32C.  An older MFS
					    * would zero it when writing the
					    * superblock: it may only read. */

#define MFS_COMPAT_DIR_INDEX_HINT 0x00000001 /* advisory dir hints (future) */
#define MFS_COMPAT_NSEC		0x00000002 /* nanoseconds of atime, mtime, ctime
					    * and birth time in the wide inode.
					    * An older MFS reads whole seconds
					    * and writes the nanoseconds as 0. */

/* Feature bits this driver understands.  A V4 FS with an incompat bit outside
 * this set is refused; with a ro_compat bit outside this set is forced
 * read-only.  Each later phase adds its bit here.
 */
#define MFS_INCOMPAT_SUPPORTED	(MFS_INCOMPAT_WIDE_INODE | MFS_INCOMPAT_JOURNAL | \
				 MFS_INCOMPAT_XATTR_BLOCK | MFS_INCOMPAT_LARGE)
#define MFS_RO_COMPAT_SUPPORTED	(MFS_RO_COMPAT_SBX | MFS_RO_COMPAT_ORPHAN)

/* i_orphan_next of the last inode on the orphan list (0 = not on it). */
#define ORPHAN_TAIL		((u32_t) 0xFFFFFFFF)

/* The largest block size: s_block_size is 16 bits, and a power of two. */
#define MFS_MAX_BLOCK_SIZE	32768

/* At most this many levels of indirect blocks (triple with MFS_INCOMPAT_LARGE). */
#define MFS_MAX_LEVELS		3

/* Miscellaneous constants */
#define NO_BIT   ((bit_t) 0)	/* returned by alloc_bit() to signal failure */

#define LOOK_UP            0 /* tells search_dir to lookup string */
#define ENTER              1 /* tells search_dir to make dir entry */
#define DELETE             2 /* tells search_dir to delete entry */
#define IS_EMPTY           3 /* tells search_dir to ret. OK or ENOTEMPTY */  

/* write_map() args */
#define WMAP_FREE	(1 << 0)

#define IN_CLEAN        0	/* in-block inode and memory copies identical */
#define IN_DIRTY        1	/* in-block inode and memory copies differ */
#define ATIME            002	/* set if atime field needs updating */
#define CTIME            004	/* set if ctime field needs updating */
#define MTIME            010	/* set if mtime field needs updating */

#define ROOT_INODE   ((ino_t) 1)	/* inode number for root directory */
#define BOOT_BLOCK  ((block_t) 0)	/* block number of boot block */
#define SUPER_BLOCK_BYTES  (1024)	/* bytes offset */
#define START_BLOCK ((block_t) 2)	/* first block of FS (not counting SB) */

#define DIR_ENTRY_SIZE       sizeof (struct direct)  /* # bytes/dir entry   */
#define NR_DIR_ENTRIES(b)   ((b)/DIR_ENTRY_SIZE)  /* # dir entries/blk   */
#define SUPER_SIZE      sizeof (struct super_block)  /* super_block size    */

#define FS_BITMAP_CHUNKS(b) ((b)/sizeof (bitchunk_t))/* # map chunks/blk   */
#define FS_BITCHUNK_BITS		(sizeof(bitchunk_t) * CHAR_BIT)
#define FS_BITS_PER_BLOCK(b)	(FS_BITMAP_CHUNKS(b) * FS_BITCHUNK_BITS)

/* Derived sizes pertaining to the V2 file system. */
#define V2_ZONE_NUM_SIZE            sizeof (zone_t)  /* # bytes in V2 zone  */
#define V2_INODE_SIZE             sizeof (d2_inode)  /* bytes in V2 dsk ino */
#define V2_INDIRECTS(b)   ((b)/V2_ZONE_NUM_SIZE)  /* # zones/indir block */
#define V2_INODES_PER_BLOCK(b) ((b)/V2_INODE_SIZE)/* # V2 dsk inodes/blk */

/* Derived sizes pertaining to the V4 (MFS4 wide-inode) file system. */
#define V4_INODE_SIZE             sizeof (d4_inode)  /* bytes in V4 dsk ino */
#define V4_INODES_PER_BLOCK(b) ((b)/V4_INODE_SIZE)/* # V4 dsk inodes/blk */

#endif

