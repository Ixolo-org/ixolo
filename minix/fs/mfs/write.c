/* This file is the counterpart of "read.c".  It contains the code for writing
 * insofar as this is not contained in fs_readwrite().
 *
 * The entry points into this file are
 *   write_map:    write a new zone into an inode
 *   clear_zone:   erase a zone in the middle of a file
 *   new_block:    acquire a new block
 *   zero_block:   overwrite a block with zeroes
 *
 */

#include "fs.h"
#include <string.h>
#include <assert.h>
#include <sys/param.h>
#include "buf.h"
#include "inode.h"
#include "super.h"


static void wr_indir(struct buf *bp, int index, zone_t zone);
static int empty_indir(struct buf *, struct super_block *);


/*===========================================================================*
 *				write_map				     *
 *===========================================================================*/
int write_map(rip, position, new_zone, op)
struct inode *rip;		/* pointer to inode to be changed */
off_t position;			/* file address to be mapped */
zone_t new_zone;		/* zone # to be inserted */
int op;				/* special actions */
{
/* Write a new zone into an inode, creating the indirect blocks on the way.
 *
 * If op includes WMAP_FREE, free the data zone corresponding to that position
 * in the inode ('new_zone' is ignored then), and free each indirect block on
 * the way whose last entry that was, from the bottom up.
 */
  unsigned int idx[MFS_MAX_LEVELS];
  struct buf *bp[MFS_MAX_LEVELS];	/* the indirect blocks on the path */
  zone_t z[MFS_MAX_LEVELS];		/* ... and their zone numbers */
  int scale, slot, levels, k, r;
  int changed[MFS_MAX_LEVELS], freed[MFS_MAX_LEVELS];
  int created[MFS_MAX_LEVELS];
  zone_t old_zone, nz;
  u64_t zone;

  IN_MARKDIRTY(rip);
  scale = rip->i_sp->s_log_zone_size;		/* for zone-block conversion */
  zone = ((u64_t) position / rip->i_sp->s_block_size) >> scale;
  if ((r = map_path(rip, zone, &slot, &levels, idx)) != OK)
	return(r);

  /* Is 'position' to be found in the inode itself? */
  if (levels == 0) {
	if (rip->i_zone[slot] != NO_ZONE && (op & WMAP_FREE)) {
		free_zone(rip->i_dev, rip->i_zone[slot]);
		rip->i_zone[slot] = NO_ZONE;
	} else if (!(op & WMAP_FREE)) {
		rip->i_zone[slot] = new_zone;
	}
	return(OK);
  }

  /* Go down the indirect blocks, creating missing ones unless freeing.
   * bp[k] is the indirect block at depth k, z[k] its zone; the pointer to it
   * is i_zone[slot] (k == 0) or entry idx[k-1] of bp[k-1].
   */
  for (k = 0; k < levels; k++) {
	nz = (k == 0) ? rip->i_zone[slot] : rd_indir(bp[k-1], (int) idx[k-1]);
	created[k] = FALSE;
	if (nz == NO_ZONE) {
		if (op & WMAP_FREE) {
			/* Nothing is mapped below here: nothing to free. */
			while (--k >= 0) put_block(bp[k]);
			return(OK);
		}
		if ((nz = alloc_zone(rip->i_dev, rip->i_zone[0])) == NO_ZONE) {
			/* Out of space part way down: unlink and free the
			 * indirect blocks made on the way, or they would stay
			 * allocated past the end of the file, where truncating
			 * never looks.  None of them is dirty or journalled
			 * yet.
			 */
			while (--k >= 0) {
				if (created[k]) {
					if (k == 0)
						rip->i_zone[slot] = NO_ZONE;
					else
						wr_indir(bp[k-1], (int) idx[k-1],
							NO_ZONE);
					put_block(bp[k]);
					free_zone(rip->i_dev, z[k]);
				} else {
					put_block(bp[k]);
				}
			}
			return(err_code);
		}
		created[k] = TRUE;
	}
	z[k] = nz;
	bp[k] = get_block(rip->i_dev, (block_t) nz << scale,
		created[k] ? NO_READ : NORMAL);
	if (created[k]) {
		ASSERT(bp[k]->data);
		memset(b_data(bp[k]), 0, rip->i_sp->s_block_size);
		if (k == 0)
			rip->i_zone[slot] = nz;
		else
			wr_indir(bp[k-1], (int) idx[k-1], nz);
	}
  }

  /* All levels exist: only now mark dirty (and journal) what changed: the
   * block that maps the data zone, each new block, and each block that
   * points at a new one.
   */
  k = levels - 1;			/* the block that maps the data zone */
  if (!(op & WMAP_FREE)) {
	wr_indir(bp[k], (int) idx[k], new_zone);
	for (; k >= 0; k--) {
		if (k == levels - 1 || created[k] ||
		    (k + 1 < levels && created[k + 1]))
			MARKDIRTY(bp[k]);
		put_block(bp[k]);
	}
	return(OK);
  }

  /* Free the data zone, then each indirect block left empty, bottom up.  A
   * block is marked dirty only at the end and only if it was kept: a freed
   * one must never be journalled and written back, since the same transaction
   * may hand its zone out again, as file data.
   */
  for (k = 0; k < levels; k++) changed[k] = freed[k] = FALSE;
  k = levels - 1;
  if ((old_zone = rd_indir(bp[k], (int) idx[k])) != NO_ZONE) {
	free_zone(rip->i_dev, old_zone);
	wr_indir(bp[k], (int) idx[k], NO_ZONE);
	changed[k] = TRUE;
  }
  for (; k >= 0 && empty_indir(bp[k], rip->i_sp); k--) {
	free_zone(rip->i_dev, z[k]);
	freed[k] = TRUE;
	if (k == 0) {
		rip->i_zone[slot] = NO_ZONE;
	} else {
		wr_indir(bp[k-1], (int) idx[k-1], NO_ZONE);
		changed[k-1] = TRUE;
	}
  }
  for (k = levels - 1; k >= 0; k--) {
	if (changed[k] && !freed[k]) MARKDIRTY(bp[k]);
	put_block(bp[k]);
  }

  return(OK);
}


/*===========================================================================*
 *				wr_indir				     *
 *===========================================================================*/
static void wr_indir(bp, index, zone)
struct buf *bp;			/* pointer to indirect block */
int index;			/* index into *bp */
zone_t zone;			/* zone to write */
{
/* Given a pointer to an indirect block, write one entry. */

  struct super_block *sp;

  if(bp == NULL)
	panic("wr_indir() on NULL");

  sp = &superblock;

  /* write a zone into an indirect block (V4 reuses the V2/V3 layout) */
  assert(sp->s_version == V3 || sp->s_version == V4);
  b_v2_ind(bp)[index] = (zone_t)  conv4(sp->s_native, (long) zone);
}


/*===========================================================================*
 *				empty_indir				     *
 *===========================================================================*/
static int empty_indir(bp, sb)
struct buf *bp;			/* pointer to indirect block */
struct super_block *sb;		/* superblock of device block resides on */
{
/* Return nonzero if the indirect block pointed to by bp contains
 * only NO_ZONE entries.
 */
  unsigned int i;
  for(i = 0; i < V2_INDIRECTS(sb->s_block_size); i++)
	if( b_v2_ind(bp)[i] != NO_ZONE)
		return(0);

  return(1);
}


/*===========================================================================*
 *				clear_zone				     *
 *===========================================================================*/
void clear_zone(rip, pos, flag)
register struct inode *rip;	/* inode to clear */
off_t pos;			/* the file's old end */
int flag;			/* 1 if called by new_block, 0 otherwise */
{
/* The file is about to grow from 'pos', its present end: zero the rest of the
 * block 'pos' is in, which must read as zeroes once the file covers it.  A
 * shared mapping of the file may have written there, past the end: its page
 * is the block itself.  The zones are a block each (see the assertion), so
 * this is all of the zone there is; new_block() has a fresh, zeroed block.
 */
  struct buf *bp;
  unsigned int off, block_size;

  assert(rip->i_sp->s_log_zone_size == 0);
  if (flag)
	return;
  block_size = rip->i_sp->s_block_size;
  if ((off = pos % block_size) == 0)
	return;
  if ((bp = get_block_map(rip, rounddown(pos, block_size))) == NULL)
	return;				/* a hole: reads as zeroes */
  memset(b_data(bp) + off, 0, block_size - off);
  MARKDIRTY_DATA(bp);
  put_block(bp);
}


/*===========================================================================*
 *				new_block				     *
 *===========================================================================*/
struct buf *new_block(rip, position)
register struct inode *rip;	/* pointer to inode */
off_t position;			/* file pointer */
{
/* Acquire a new block and return a pointer to it.  Doing so may require
 * allocating a complete zone, and then returning the initial block.
 * On the other hand, the current zone may still have some unused blocks.
 */
  struct buf *bp;
  block_t b, base_block;
  zone_t z;
  zone_t zone_size;
  int scale, r;

  /* Is another block available in the current zone? */
  if ( (b = read_map(rip, position, 0)) == NO_BLOCK) {
	if (rip->i_zsearch == NO_ZONE) {
		/* First search for this file. Start looking from
		 * the file's first data zone to prevent fragmentation
		 */
		if ( (z = rip->i_zone[0]) == NO_ZONE) {
		 	/* No first zone for file either, let alloc_zone
		 	 * decide. */
			z = (zone_t) rip->i_sp->s_firstdatazone;
		}
	} else {
		/* searched before, start from last find */
		z = rip->i_zsearch;
	}
	if ( (z = alloc_zone(rip->i_dev, z)) == NO_ZONE) return(NULL);
	rip->i_zsearch = z;	/* store for next lookup */
	if ( (r = write_map(rip, position, z, 0)) != OK) {
		free_zone(rip->i_dev, z);
		err_code = r;
		return(NULL);
	}

	/* If we are not writing at EOF, clear the zone, just to be safe. */
	if ( position != rip->i_size) clear_zone(rip, position, 1);
	scale = rip->i_sp->s_log_zone_size;
	base_block = (block_t) z << scale;
	zone_size = (zone_t) rip->i_sp->s_block_size << scale;
	b = base_block + (block_t)((position % zone_size)/rip->i_sp->s_block_size);
  }

  r = lmfs_get_block_ino(&bp, rip->i_dev, b, NO_READ, rip->i_num,
  	rounddown(position, rip->i_sp->s_block_size));
  if (r != OK)
	panic("MFS: error getting block (%llu,%u): %d", (unsigned long long)rip->i_dev, b, r);
  zero_block(bp, ZB_DATA);
  return(bp);
}


/*===========================================================================*
 *				zero_block				     *
 *===========================================================================*/
void zero_block(bp, kind)
register struct buf *bp;	/* pointer to buffer to zero */
int kind;			/* ZB_META or ZB_DATA (for journalling) */
{
/* Zero a block.  'kind' tells the journal whether this is a metadata block (a
 * new indirect block) or a regular-file data block, so data=ordered handles it
 * correctly. */
  ASSERT(bp->data);
  memset(b_data(bp), 0, lmfs_fs_block_size());
  if (kind == ZB_DATA)
	MARKDIRTY_DATA(bp);
  else
	MARKDIRTY(bp);
}

