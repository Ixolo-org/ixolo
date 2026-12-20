/* This file manages the super block table and the related data structures,
 * namely, the bit maps that keep track of which zones and which inodes are
 * allocated and which are free.  When a new inode or zone is needed, the
 * appropriate bit map is searched for a free entry.
 *
 * The entry points into this file are
 *   alloc_bit:       somebody wants to allocate a zone or inode; find one
 *   free_bit:        indicate that a zone or inode is available for allocation
 *   mounted:         tells if file inode is on mounted (or ROOT) file system
 *   read_super:      read a superblock
 */

#include "fs.h"
#include <string.h>
#include <assert.h>
#include <minix/com.h>
#include <minix/u64.h>
#include <minix/bdev.h>
#include <machine/param.h>
#include <machine/vmparam.h>
#include "buf.h"
#include "inode.h"
#include "crc32c.h"
#include <stddef.h>
#include "super.h"
#include "const.h"

/*===========================================================================*
 *				alloc_bit				     *
 *===========================================================================*/
bit_t alloc_bit(sp, map, origin)
struct super_block *sp;		/* the filesystem to allocate from */
int map;			/* IMAP (inode map) or ZMAP (zone map) */
bit_t origin;			/* number of bit to start searching at */
{
/* Allocate a bit from a bit map and return its bit number. */

  block_t start_block;		/* first bit block */
  block_t block;
  bit_t map_bits;		/* how many bits are there in the bit map? */
  u32_t bit_blocks;		/* how many blocks are there in the bit map? */
  unsigned word, bcount;
  struct buf *bp;
  bitchunk_t *wptr, *wlim, k;
  bit_t i, b;

  if (sp->s_rd_only)
	panic("can't allocate bit on read-only filesys");

  if (map == IMAP) {
	start_block = START_BLOCK;
	map_bits = (bit_t) (sp->s_ninodes + 1);
	bit_blocks = sp->s_imap_nblocks;
  } else {
	start_block = START_BLOCK + sp->s_imap_nblocks;
	map_bits = (bit_t) (sp->s_zones - (sp->s_firstdatazone - 1));
	bit_blocks = sp->s_zmap_nblocks;
  }

  /* Figure out where to start the bit search (depends on 'origin'). */
  if (origin >= map_bits) origin = 0;	/* for robustness */

  /* Locate the starting place. */
  block = (block_t) (origin / FS_BITS_PER_BLOCK(sp->s_block_size));
  word = (origin % FS_BITS_PER_BLOCK(sp->s_block_size)) / FS_BITCHUNK_BITS;

  /* Iterate over all blocks plus one, because we start in the middle. */
  bcount = bit_blocks + 1;
  do {
	bp = get_block(sp->s_dev, start_block + block, NORMAL);
	wlim = &b_bitmap(bp)[FS_BITMAP_CHUNKS(sp->s_block_size)];

	/* Iterate over the words in block. */
	for (wptr = &b_bitmap(bp)[word]; wptr < wlim; wptr++) {

		/* Does this word contain a free bit? */
		if (*wptr == (bitchunk_t) ~0) continue;

		/* Find and allocate the free bit. */
		k = (bitchunk_t) conv4(sp->s_native, (int) *wptr);
		for (i = 0; (k & (1 << i)) != 0; ++i) {}

		/* Bit number from the start of the bit map. */
		b = ((bit_t) block * FS_BITS_PER_BLOCK(sp->s_block_size))
		    + (wptr - &b_bitmap(bp)[0]) * FS_BITCHUNK_BITS
		    + i;

		/* Don't allocate bits beyond the end of the map. */
		if (b >= map_bits) break;

		/* Allocate and return bit number. */
		k |= 1 << i;
		*wptr = (bitchunk_t) conv4(sp->s_native, (int) k);
		MARKDIRTY(bp);
		put_block(bp);
		if(map == ZMAP) {
			used_zones++;
			lmfs_change_blockusage(1);
		}
		return(b);
	}
	put_block(bp);
	if (++block >= (unsigned int) bit_blocks) /* last block, wrap around */
		block = 0;
	word = 0;
  } while (--bcount > 0);
  return(NO_BIT);		/* no bit could be allocated */
}

/*===========================================================================*
 *				free_bit				     *
 *===========================================================================*/
void free_bit(sp, map, bit_returned)
struct super_block *sp;		/* the filesystem to operate on */
int map;			/* IMAP (inode map) or ZMAP (zone map) */
bit_t bit_returned;		/* number of bit to insert into the map */
{
/* Return a zone or inode by turning off its bitmap bit. */

  unsigned block, word, bit;
  struct buf *bp;
  bitchunk_t k, mask;
  block_t start_block;

  if (sp->s_rd_only)
	panic("can't free bit on read-only filesys");

  if (map == IMAP) {
	start_block = START_BLOCK;
  } else {
	start_block = START_BLOCK + sp->s_imap_nblocks;
  }
  block = bit_returned / FS_BITS_PER_BLOCK(sp->s_block_size);
  word = (bit_returned % FS_BITS_PER_BLOCK(sp->s_block_size))
  	 / FS_BITCHUNK_BITS;

  bit = bit_returned % FS_BITCHUNK_BITS;
  mask = 1 << bit;

  bp = get_block(sp->s_dev, start_block + block, NORMAL);

  k = (bitchunk_t) conv4(sp->s_native, (int) b_bitmap(bp)[word]);
  if (!(k & mask)) {
  	if (map == IMAP) panic("tried to free unused inode");
  	else panic("tried to free unused block: %u", bit_returned);
  }

  k &= ~mask;
  b_bitmap(bp)[word] = (bitchunk_t) conv4(sp->s_native, (int) k);
  MARKDIRTY(bp);

  put_block(bp);

  if(map == ZMAP) {
	used_zones--;
	lmfs_change_blockusage(-1);
  }
}

/*===========================================================================*
 *				get_block_size				     *
 *===========================================================================*/
unsigned int get_block_size(dev_t dev)
{
  if (dev == NO_DEV)
  	panic("request for block size of NO_DEV");

  return(lmfs_fs_block_size());
}


/*===========================================================================*
 *				rw_super				     *
 *===========================================================================*/
static int rw_super(struct super_block *sp, int writing)
{
/* Read/write a superblock. */
  dev_t save_dev = sp->s_dev;
  struct buf *bp;
  char *sbbuf;
  int r;

/* To keep the 1kb on disk clean, only read/write up to and including
 * this field.  For V4 this covers the feature-flag masks and reserved area;
 * for V3 those trailing bytes are written as zero (harmless, and beyond an
 * old V3-only driver's read window).
 */
#define LAST_ONDISK_FIELD s_sb_csum
  int ondisk_bytes = (int) ((char *) &sp->LAST_ONDISK_FIELD - (char *) sp)
  	+ sizeof(sp->LAST_ONDISK_FIELD);

  assert(ondisk_bytes > 0);
  assert(ondisk_bytes < PAGE_SIZE);
  assert(ondisk_bytes < sizeof(struct super_block));

  if (sp->s_dev == NO_DEV)
  	panic("request for super_block of NO_DEV");

  /* we rely on the cache blocksize, before reading the
   * superblock, being big enough that our complete superblock
   * is in block 0.
   *
   * copy between the disk block and the superblock buffer (depending
   * on direction). mark the disk block dirty if the copy is into the
   * disk block.
   */
  assert(lmfs_fs_block_size() >= sizeof(struct super_block) + SUPER_BLOCK_BYTES);
  assert(SUPER_BLOCK_BYTES >= sizeof(struct super_block));
  assert(SUPER_BLOCK_BYTES >= ondisk_bytes);

  /* Unlike accessing any other block, failure to read the superblock is a
   * somewhat legitimate use case: it may happen when trying to mount a
   * zero-sized partition.  In that case, we'd rather faily cleanly than
   * crash the MFS service.
   */
  if ((r = lmfs_get_block(&bp, sp->s_dev, 0, NORMAL)) != OK) {
	if (writing)
		panic("get_block of superblock failed: %d", r);
	else
		return r;
  }

  /* sbbuf points to the disk block at the superblock offset */
  sbbuf = (char *) b_data(bp) + SUPER_BLOCK_BYTES;

  if(writing) {
	/* The checksum covers everything before it, as it goes to disk. */
	if (sp->s_magic == SUPER_V4 &&
	    (sp->s_feature_ro_compat & MFS_RO_COMPAT_SBX))
		sp->s_sb_csum = mfs_crc32c(sp, offsetof(struct super_block,
		    s_sb_csum));
	else
		sp->s_sb_csum = 0;
  	memset(b_data(bp), 0, lmfs_fs_block_size());
  	memcpy(sbbuf, sp, ondisk_bytes);
	lmfs_markdirty(bp);
  } else {
	memset(sp, 0, sizeof(*sp));
  	memcpy(sp, sbbuf, ondisk_bytes);
  	sp->s_dev = save_dev;
	sp->s_csum_read = mfs_crc32c(sbbuf, offsetof(struct super_block,
	    s_sb_csum));
  }

  put_block(bp);
  lmfs_flushall();

  return OK;
}

/*===========================================================================*
 *				read_super				     *
 *===========================================================================*/
int read_super(struct super_block *sp)
{
  unsigned int magic;
  u64_t offset, max_bblocks;
  int version, native, r;

  if((r=rw_super(sp, 0)) != OK)
  	return r;

  magic = sp->s_magic;		/* determines file system type */

  if(magic == SUPER_V2 || magic == SUPER_MAGIC) {
	printf("MFS: only supports V3 and V4 filesystems.\n");
	return EINVAL;
  }

  /* Get file system version and type - only V3 and V4 are supported. */
  if(magic == SUPER_V3) {
	version = V3;
  } else if(magic == SUPER_V4) {
	version = V4;
  } else {
	return EINVAL;
  }
  native = 1;

  /* If the super block has the wrong byte order, swap the fields; the magic
   * number doesn't need conversion. */
  sp->s_ninodes =           (ino_t) conv4(native, (int) sp->s_ninodes);
  sp->s_nzones =          (zone1_t) conv2(native, (int) sp->s_nzones);
  sp->s_imap_blocks =       (short) conv2(native, (int) sp->s_imap_blocks);
  sp->s_zmap_blocks =       (short) conv2(native, (int) sp->s_zmap_blocks);
  sp->s_firstdatazone_old =(zone1_t)conv2(native,(int)sp->s_firstdatazone_old);
  sp->s_log_zone_size =     (short) conv2(native, (int) sp->s_log_zone_size);
  sp->s_max_size =          (off_t) conv4(native, sp->s_max_size);
  sp->s_zones =             (zone_t)conv4(native, sp->s_zones);

  /* Zones consisting of multiple blocks are longer supported, so fail as early
   * as possible. There is still a lot of code cleanup to do here, though.
   */
  if (sp->s_log_zone_size != 0) {
	printf("MFS: block and zone sizes are different\n");
	return EINVAL;
  }

  /* V4 feature flags.  For V3, the trailing on-disk bytes are not part of the
   * format, so force the V4-only fields to zero in core (a V3 FS made by an old
   * mkfs may have left arbitrary bytes there).  For V4, byte-swap the masks and
   * check them against what this driver understands: an unknown incompat bit is
   * fatal; an unknown ro_compat bit forces a read-only mount.  See
   * MFSV4_DESIGN.md.
   */
  sp->s_force_ro = 0;
  if (version == V4) {
	sp->s_feature_compat = (u32_t) conv4(native, sp->s_feature_compat);
	sp->s_feature_incompat = (u32_t) conv4(native, sp->s_feature_incompat);
	sp->s_feature_ro_compat = (u32_t) conv4(native, sp->s_feature_ro_compat);

	if (sp->s_feature_incompat & ~(u32_t)MFS_INCOMPAT_SUPPORTED) {
		printf("MFS: V4 FS uses unsupported incompat features "
			"(0x%x); cannot mount.\n",
			sp->s_feature_incompat & ~(u32_t)MFS_INCOMPAT_SUPPORTED);
		return EINVAL;
	}
	if (sp->s_feature_ro_compat & ~(u32_t)MFS_RO_COMPAT_SUPPORTED) {
		printf("MFS: V4 FS uses unsupported ro_compat features "
			"(0x%x); mounting read-only.\n",
			sp->s_feature_ro_compat & ~(u32_t)MFS_RO_COMPAT_SUPPORTED);
		sp->s_force_ro = 1;
	}
	/* The superblock extension: its checksum must match, and the backup
	 * must lie in the file system.  A mismatch is refused rather than
	 * mounted: fsck_mfs -b restores the backup. */
	if (sp->s_feature_ro_compat & MFS_RO_COMPAT_SBX) {
		sp->s_backup_block = (u32_t) conv4(native, sp->s_backup_block);
		if ((u32_t) conv4(native, sp->s_sb_csum) != sp->s_csum_read) {
			printf("MFS: superblock checksum mismatch; "
			    "\"fsck_mfs -b %u\" restores the backup\n",
			    sp->s_backup_block);
			return EINVAL;
		}
		/* s_firstdatazone_old is 0 when the real one does not fit. */
		if (sp->s_backup_block == 0 ||
		    sp->s_backup_block < (u32_t) sp->s_firstdatazone_old ||
		    (u64_t) sp->s_backup_block >=
		    ((u64_t) sp->s_zones << sp->s_log_zone_size)) {
			printf("MFS: backup superblock at %u is outside the "
			    "file system\n", sp->s_backup_block);
			return EINVAL;
		}
	}
	/* The journal location lives in two of the reserved words. */
	sp->s_journal_start = (u32_t) conv4(native, sp->s_v4_reserved[0]);
	sp->s_journal_blocks = (u32_t) conv4(native, sp->s_v4_reserved[1]);
	if (sp->s_feature_ro_compat & MFS_RO_COMPAT_ORPHAN)
		sp->s_orphan_head = (u32_t) conv4(native, sp->s_orphan_head);
	else
		sp->s_orphan_head = 0;
  } else {
	sp->s_feature_compat = 0;
	sp->s_feature_incompat = 0;
	sp->s_feature_ro_compat = 0;
	sp->s_journal_start = 0;
	sp->s_journal_blocks = 0;
	sp->s_orphan_head = 0;
  }
  if (!(sp->s_feature_ro_compat & MFS_RO_COMPAT_SBX)) {
	/* No extension: whatever lies there is not ours (V3 trailing bytes). */
	memset(sp->s_uuid, 0, sizeof(sp->s_uuid));
	sp->s_backup_block = 0;
	memset(sp->s_sbx_reserved, 0, sizeof(sp->s_sbx_reserved));
  }

  /* Bit map sizes and indirect levels.  MFS_INCOMPAT_LARGE keeps 32-bit bit
   * map block counts in two more reserved words, since the 16-bit on-disk
   * fields stop at 32767 blocks (about 4 TiB of zones at 4 KB blocks), and
   * adds a third level of indirect blocks through the inode's tenth zone.
   */
  if (sp->s_feature_incompat & MFS_INCOMPAT_LARGE) {
	if (!(sp->s_feature_incompat & MFS_INCOMPAT_WIDE_INODE)) {
		printf("MFS: large-file feature without wide inodes\n");
		return EINVAL;
	}
	sp->s_imap_nblocks = (u32_t) conv4(native, sp->s_v4_reserved[2]);
	sp->s_zmap_nblocks = (u32_t) conv4(native, sp->s_v4_reserved[3]);
	sp->s_nlevels = 3;
  } else {
	sp->s_imap_nblocks = (sp->s_imap_blocks > 0) ? sp->s_imap_blocks : 0;
	sp->s_zmap_nblocks = (sp->s_zmap_blocks > 0) ? sp->s_zmap_blocks : 0;
	sp->s_nlevels = 2;
  }

  /* Calculate some other numbers that depend on the version here too, to
   * hide some of the differences.  A V4 FS with the WIDE_INODE feature uses
   * the 128-byte d4_inode; otherwise (V3, or a plain V4) the 64-byte d2_inode.
   */
  assert(version == V3 || version == V4);
  sp->s_block_size = (unsigned short) conv2(native,(int) sp->s_block_size);
  /* Blocks are a power of two from a page to 32 KB: byte offsets within a
   * block are taken with % and the cache reads a block as at most 20 pages.
   */
  if (sp->s_block_size < PAGE_SIZE || sp->s_block_size > MFS_MAX_BLOCK_SIZE ||
      (sp->s_block_size & (sp->s_block_size - 1)) != 0) {
	printf("MFS: unsupported block size %u\n", sp->s_block_size);
	return EINVAL;
  }
  if (version == V4 && (sp->s_feature_incompat & MFS_INCOMPAT_WIDE_INODE)) {
	sp->s_inode_size = V4_INODE_SIZE;
	sp->s_inodes_per_block = V4_INODES_PER_BLOCK(sp->s_block_size);
  } else {
	sp->s_inode_size = V2_INODE_SIZE;
	sp->s_inodes_per_block = V2_INODES_PER_BLOCK(sp->s_block_size);
  }
  sp->s_ndzones = V2_NR_DZONES;
  sp->s_nindirs = V2_INDIRECTS(sp->s_block_size);

  if ((unsigned) sp->s_log_zone_size > 4)
	return(EINVAL);

  /* The bit maps are addressed with a 32-bit bit_t: no more blocks than
   * that can number.  A larger count (only possible with the 32-bit counts
   * of MFS_INCOMPAT_LARGE) is a corrupt superblock, and would also make
   * mount count free bits for a very long time.
   */
  max_bblocks = ((u64_t) UINT32_MAX / FS_BITS_PER_BLOCK(sp->s_block_size)) + 1;
  if (sp->s_imap_nblocks < 1 || sp->s_zmap_nblocks < 1 ||
      sp->s_imap_nblocks > max_bblocks || sp->s_zmap_nblocks > max_bblocks) {
	printf("MFS: bad bit map size\n");
	return(EINVAL);
  }

  /* Where the metadata ends, in 64 bits so that it cannot wrap. */
  offset = (u64_t) START_BLOCK + sp->s_imap_nblocks + sp->s_zmap_nblocks;
  offset += ((u64_t) sp->s_ninodes + sp->s_inodes_per_block - 1) /
	sp->s_inodes_per_block;

  /* For even larger disks, a similar problem occurs with s_firstdatazone.
   * If the on-disk field contains zero, we assume that the value was too
   * large to fit, and compute it on the fly.  Otherwise the metadata must
   * end before it.
   */
  if (sp->s_firstdatazone_old == 0) {
	u64_t fdz = (offset + (1U << sp->s_log_zone_size) - 1) >>
		sp->s_log_zone_size;
	if (fdz >= sp->s_zones) {
		printf("MFS: metadata larger than the file system\n");
		return(EINVAL);
	}
	sp->s_firstdatazone = (zone_t) fdz;
  } else {
	sp->s_firstdatazone = (zone_t) sp->s_firstdatazone_old;
	if (offset > ((u64_t) sp->s_firstdatazone << sp->s_log_zone_size)) {
		printf("MFS: metadata overlaps the first data zone\n");
		return(EINVAL);
	}
  }

  if (sp->s_block_size < PAGE_SIZE) 
  	return(EINVAL);
  
  if ((sp->s_block_size % 512) != 0) 
  	return(EINVAL);
  
  if (SUPER_SIZE > sp->s_block_size) 
  	return(EINVAL);
  
  if ((sp->s_block_size % sp->s_inode_size) != 0) {
  	return(EINVAL);
  }

  /* Limit s_max_size to INT32_MAX (the on-disk field is 32-bit) */
  if ((uint32_t)sp->s_max_size > INT32_MAX)
	sp->s_max_size = INT32_MAX;

  /* Effective maximum file size.  V2/V3 (and a plain V4) use the 32-bit
   * on-disk d2_size, so the limit is s_max_size (<= 2 GB).  A V4 wide-inode
   * FS stores a 64-bit d4_size, so the real limit is the zone-addressing
   * capacity: direct + single-indirect + double-indirect zones, and triple-
   * indirect ones with MFS_INCOMPAT_LARGE (4 TiB at 4 KB blocks).
   */
  if (sp->s_inode_size == V4_INODE_SIZE) {
	off_t n = (off_t) sp->s_nindirs;
	off_t zones = (off_t) sp->s_ndzones + n + n * n;
	if (sp->s_nlevels == 3)
		zones += n * n * n;
	sp->s_max_filesize = zones * sp->s_block_size;
  } else
	sp->s_max_filesize = (off_t) sp->s_max_size;

  sp->s_isearch = 0;		/* inode searches initially start at 0 */
  sp->s_zsearch = 0;		/* zone searches initially start at 0 */
  sp->s_version = version;
  sp->s_native  = native;

  /* Make a few basic checks to see if super block looks reasonable. */
  if (sp->s_imap_nblocks < 1 || sp->s_zmap_nblocks < 1
				|| sp->s_ninodes < 1 || sp->s_zones < 1
				|| sp->s_firstdatazone <= 4
				|| sp->s_firstdatazone >= sp->s_zones
				|| (unsigned) sp->s_log_zone_size > 4) {
  	printf("not enough imap or zone map blocks, \n");
  	printf("or not enough inodes, or not enough zones, \n"
  		"or invalid first data zone, or zone size too large\n");
	return(EINVAL);
  }


  /* Check any flags we don't understand but are required to. Currently
   * these don't exist so all such unknown bits are fatal.
   */
  if(sp->s_flags & MFSFLAG_MANDATORY_MASK) {
  	printf("MFS: unsupported feature flags on this FS.\n"
		"Please use a newer MFS to mount it.\n");
	return(EINVAL);
  }

  /* A journalled FS must point at a sane, in-bounds journal area. */
  if (sp->s_feature_incompat & MFS_INCOMPAT_JOURNAL) {
	if (sp->s_journal_blocks < 1 ||
	    sp->s_journal_start < sp->s_firstdatazone ||
	    (off_t) sp->s_journal_start + sp->s_journal_blocks >
		(off_t) sp->s_zones) {
		printf("MFS: invalid journal location (%u..+%u, zones %u)\n",
			sp->s_journal_start, sp->s_journal_blocks, sp->s_zones);
		return(EINVAL);
	}
  } else {
	sp->s_journal_start = sp->s_journal_blocks = 0;
  }

  return(OK);
}

/*===========================================================================*
 *				write_super				     *
 *===========================================================================*/
int write_super(struct super_block *sp)
{
  if(sp->s_rd_only)
  	panic("can't write superblock of readonly filesystem");
  return rw_super(sp, 1);
}
