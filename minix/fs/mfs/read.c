#include "fs.h"
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include "buf.h"
#include "inode.h"
#include "super.h"
#include <sys/param.h>
#include <sys/dirent.h>
#include <sys/stat.h>
#include <assert.h>


static struct buf *rahead(struct inode *rip, block_t baseblock, u64_t
	position, unsigned bytes_ahead);
static int rw_chunk(struct inode *rip, u64_t position, unsigned off,
	size_t chunk, unsigned left, int call, struct fsdriver_data *data,
	unsigned buf_off, unsigned int block_size, int *completed);


/*===========================================================================*
 *				fs_readwrite				     *
 *===========================================================================*/
ssize_t fs_readwrite(ino_t ino_nr, struct fsdriver_data *data, size_t nrbytes,
	off_t position, int call)
{
  int r;
  int regular;
  off_t f_size, bytes_left;
  size_t off, cum_io, block_size, chunk;
  mode_t mode_word;
  int completed;
  struct inode *rip;
  
  r = OK;
  
  /* Find the inode referred */
  if ((rip = find_inode(fs_dev, ino_nr)) == NULL)
	return(EINVAL);

  mode_word = rip->i_mode & I_TYPE;
  regular = (mode_word == I_REGULAR);
  
  /* Determine blocksize */
  block_size = rip->i_sp->s_block_size;
  f_size = rip->i_size;

  /* A shared mapping is about to write to the file, within its size. */
  if (call == FSC_MAPWRITE) {
	  if(rip->i_sp->s_rd_only)
		  return EROFS;
	  if (rip->i_flags & (UF_IMMUTABLE | SF_IMMUTABLE | UF_APPEND |
	      SF_APPEND))
		  return(EPERM);
	  if (!regular)
		  return(EINVAL);
  }

  /* The data written goes to its home location before the running
   * transaction commits (data=ordered), and the blocks it gets may be zones
   * that transaction freed: on disk they are still their old files' until the
   * commit.  So commit first.
   */
  if ((call == FSC_WRITE || call == FSC_MAPWRITE) && journal_has_freed() &&
      (r = journal_commit()) != OK)
	  return(r);

  /* If this is file i/o, check we can write */
  if (call == FSC_WRITE) {
  	  if(rip->i_sp->s_rd_only)
		  return EROFS;

	  /* Honour the immutable and append-only file flags (V4).  An immutable
	   * file may not be written at all; an append-only file may only be
	   * written at its current end. */
	  if (rip->i_flags & (UF_IMMUTABLE | SF_IMMUTABLE))
		  return(EPERM);
	  if ((rip->i_flags & (UF_APPEND | SF_APPEND)) &&
	      position != rip->i_size)
		  return(EPERM);

	  /* Check in advance to see if file will grow too big. */
	  if (position > rip->i_sp->s_max_filesize - (off_t) nrbytes)
		  return(EFBIG);

	  /* Clear the zone containing present EOF if hole about
	   * to be created.  This is necessary because all unwritten
	   * blocks prior to the EOF must read as zeros.
	   */
	  if(position > f_size) clear_zone(rip, f_size, 0);
  }

  cum_io = 0;
  /* Split the transfer into chunks that don't span two blocks. */
  while (nrbytes > 0) {
	  off = (size_t) (position % block_size);	/* offset in blk */
	  chunk = block_size - off;
	  if (chunk > nrbytes)
		chunk = nrbytes;

	  if (call != FSC_WRITE) {
		  bytes_left = f_size - position;
		  if (position >= f_size) break;	/* we are beyond EOF */
		  if ((off_t) chunk > bytes_left) chunk = (size_t) bytes_left;
	  }
	  
	  /* Read or write 'chunk' bytes. */
	  r = rw_chunk(rip, (u64_t) position, off, chunk,
		nrbytes, call, data, cum_io, block_size, &completed);

	  if (r != OK) break;

	  /* Update counters and pointers. */
	  nrbytes -= chunk;	/* bytes yet to be read */
	  cum_io += chunk;	/* bytes read so far */
	  position += (off_t) chunk;	/* position within the file */
  }

  /* On write, update file size and access time. */
  if (call == FSC_WRITE) {
	  if (regular || mode_word == I_DIRECTORY) {
		  if (position > f_size) rip->i_size = position;
	  }
  } 

  rip->i_seek = NO_SEEK;

  if (r != OK)
	return r;

  /* even on a ROFS, writing to a device node on it is fine, 
   * just don't update the inode stats for it. And dito for reading.
   */
  if (!rip->i_sp->s_rd_only) {
	  int upd = 0;
	  /* relatime: a read only updates (and dirties) atime when warranted,
	   * so plain reads no longer write the inode back on every call.  A
	   * page brought in for a mapping, and the first write through a shared
	   * one, are references to the file too (POSIX mmap(2)). */
	  if ((call == FSC_READ || call == FSC_PEEK || call == FSC_MAPWRITE) &&
	      update_atime(rip)) {
		  rip->i_update |= ATIME;
		  upd = 1;
	  }
	  if (call == FSC_WRITE || (call == FSC_MAPWRITE && cum_io > 0)) {
		  rip->i_update |= CTIME | MTIME;
		  upd = 1;
	  }
	  if (upd) IN_MARKDIRTY(rip);	/* inode is thus now dirty */
  }
  
  return cum_io;
}


/*===========================================================================*
 *				fs_mapwrite				     *
 *===========================================================================*/
int fs_mapwrite(ino_t ino_nr, size_t nrbytes, off_t position)
{
/* Processes are about to write to the given range of a file through shared
 * mappings: see fsdriver_mapwrite().
 */
  ssize_t r;

  if ((r = fs_readwrite(ino_nr, NULL, nrbytes, position, FSC_MAPWRITE)) < 0)
	return r;
  return (r > 0) ? OK : ENXIO;		/* ENXIO: at or beyond the file end */
}


/*===========================================================================*
 *				rw_chunk				     *
 *===========================================================================*/
static int rw_chunk(rip, position, off, chunk, left, call, data, buf_off,
	block_size, completed)
register struct inode *rip;	/* pointer to inode for file to be rd/wr */
u64_t position;			/* position within file to read or write */
unsigned off;			/* off within the current block */
size_t chunk;			/* number of bytes to read or write */
unsigned left;			/* max number of bytes wanted after position */
int call;			/* FSC_READ, FSC_WRITE, FSC_PEEK, FSC_MAPWRITE */
struct fsdriver_data *data;	/* structure for (remote) user buffer */
unsigned buf_off;		/* offset in user buffer */
unsigned int block_size;	/* block size of FS operating on */
int *completed;			/* number of bytes copied */
{
/* Read or write (part of) a block. */
  struct buf *bp = NULL;
  register int r = OK;
  int n;
  block_t b;
  dev_t dev;
  ino_t ino = VMC_NO_INODE;
  u64_t ino_off = rounddown(position, block_size);

  *completed = 0;

  /* A V4 wide-inode file may exceed 4 GB, so 'position' can use the full
   * 64 bits.  read_map()/write_map() handle 64-bit positions; do not truncate. */
  b = read_map(rip, (off_t) position, 0);
  dev = rip->i_dev;
  ino = rip->i_num;
  assert(ino != VMC_NO_INODE);

  if (b == NO_BLOCK) {
	if (call == FSC_READ) {
		/* Reading from a nonexistent block.  Must read as all zeros.*/
		r = fsdriver_zero(data, buf_off, chunk);
		if(r != OK) {
			printf("MFS: fsdriver_zero failed\n");
		}
		return r;
	} else if (call == FSC_PEEK) {
		/* Peeking a nonexistent block. Report to VM. */
		lmfs_zero_block_ino(dev, ino, ino_off);
		return OK;
	} else {
		/* Writing to a nonexistent block.
		 * Create and enter in inode.
		 */
		if ((bp = new_block(rip, (off_t) position)) == NULL)
			return(err_code);
	}
  } else if (call != FSC_WRITE) {
	/* Read and read ahead if convenient. */
	bp = rahead(rip, b, position, left);
  } else {
	/* Normally an existing block to be partially overwritten is first read
	 * in.  However, a full block need not be read in.  If it is already in
	 * the cache, acquire it, otherwise just acquire a free buffer.
	 */
	n = (chunk == block_size ? NO_READ : NORMAL);
	if (off == 0 && (off_t) position >= rip->i_size)
		n = NO_READ;
	assert(ino != VMC_NO_INODE);
	assert(!(ino_off % block_size));
	if ((r = lmfs_get_block_ino(&bp, dev, b, n, ino, ino_off)) != OK)
		panic("MFS: error getting block (%llu,%u): %d", (unsigned long long)dev, b, r);
  }

  /* In all cases, bp now points to a valid buffer. */
  assert(bp != NULL);
  
  if (call == FSC_WRITE && chunk != block_size &&
      (off_t) position >= rip->i_size && off == 0) {
	zero_block(bp, ZB_DATA);
  }

  if (call == FSC_READ) {
	/* Copy a chunk from the block buffer to user space. */
	r = fsdriver_copyout(data, buf_off, b_data(bp)+off, chunk);
  } else if (call == FSC_WRITE) {
	/* Copy a chunk from user space to the block buffer.  This is regular-file
	 * data, not metadata: under data=ordered it is written to its home
	 * location before the metadata transaction commits, never journalled. */
	r = fsdriver_copyin(data, buf_off, b_data(bp)+off, chunk);
	MARKDIRTY_DATA(bp);
  } else if (call == FSC_MAPWRITE) {
	/* Processes write to the block through shared mappings, in place:
	 * it is dirty from now on, until written out (lmfs_unmapwrite()).
	 */
	MARKDIRTY_DATA(bp);
	r = lmfs_mapwrite(bp);
  }
  
  put_block(bp);

  return(r);
}


/*===========================================================================*
 *				map_path				     *
 *===========================================================================*/
int map_path(rip, zone, slot, levels, idx)
struct inode *rip;		/* inode whose zones are mapped */
u64_t zone;			/* zone number within the file */
int *slot;			/* out: index into i_zone[] */
int *levels;			/* out: indirect blocks to go through (0-3) */
unsigned int idx[MFS_MAX_LEVELS];	/* out: index into each of them */
{
/* Find where a file's zone is mapped: in the inode itself (levels 0), or
 * through one, two or three levels of indirect blocks, starting at i_zone[slot]
 * and taking entry idx[0] of the first indirect block, idx[1] of the next, and
 * so on.  Return EFBIG past the last level the file system has.
 */
  u64_t n, span;
  int l, k;

  if (zone < (u64_t) rip->i_ndzones) {
	*slot = (int) zone;
	*levels = 0;
	return(OK);
  }
  zone -= rip->i_ndzones;
  n = (u64_t) rip->i_nindirs;
  span = n;
  for (l = 1; l <= rip->i_sp->s_nlevels; l++) {
	if (zone < span) {
		*slot = rip->i_ndzones + l - 1;
		*levels = l;
		for (k = l - 1; k >= 0; k--) {
			idx[k] = (unsigned int) (zone % n);
			zone /= n;
		}
		return(OK);
	}
	zone -= span;
	span *= n;
  }
  return(EFBIG);
}


/*===========================================================================*
 *				map_next				     *
 *===========================================================================*/
u64_t map_next(rip, zone)
struct inode *rip;		/* inode whose zones are mapped */
u64_t zone;			/* zone number within the file */
{
/* Return the first zone at or after 'zone' that may be mapped: past every
 * zone under a missing indirect block.  This lets a truncate of a large sparse
 * file skip its holes rather than visit each zone.  Past the last zone the
 * inode can map, nothing is: the answer is then larger than any file offset
 * in zones, which ends the callers' loops.
 */
  unsigned int idx[MFS_MAX_LEVELS];
  int slot, levels, k, j;
  u64_t n, span, off;
  struct buf *bp;
  zone_t z;

  if (map_path(rip, zone, &slot, &levels, idx) != OK)
	return((u64_t) INT64_MAX);
  if (levels == 0)
	return(zone);
  n = (u64_t) rip->i_nindirs;
  z = rip->i_zone[slot];
  for (k = 0; ; k++) {
	if (z == NO_ZONE) {
		/* Nothing under this pointer: n^(levels-k) zones, of which
		 * 'zone' is at offset 'off'. */
		span = 1;
		off = 0;
		for (j = k; j < levels; j++) {
			span *= n;
			off = off * n + idx[j];
		}
		return(zone - off + span);
	}
	if (k == levels)
		return(zone);
	bp = get_block(rip->i_dev,
		(block_t) z << rip->i_sp->s_log_zone_size, NORMAL);
	z = rd_indir(bp, (int) idx[k]);
	put_block(bp);
  }
}


/*===========================================================================*
 *				read_map				     *
 *===========================================================================*/
block_t read_map(rip, position, opportunistic)
register struct inode *rip;	/* ptr to inode to map from */
off_t position;			/* position in file whose blk wanted */
int opportunistic;		/* if nonzero, only use cache for metadata */
{
/* Given an inode and a position within the corresponding file, locate the
 * block (not zone) number in which that position is to be found and return it.
 */
  unsigned int idx[MFS_MAX_LEVELS];
  int scale, boff, slot, levels, k, iomode;
  u64_t block_pos, zone;
  struct buf *bp;
  zone_t z;

  iomode = opportunistic ? PEEK : NORMAL;

  scale = rip->i_sp->s_log_zone_size;	/* for block-zone conversion */
  block_pos = (u64_t) position / rip->i_sp->s_block_size; /* blk # in file */
  zone = block_pos >> scale;	/* position's zone */
  boff = (int) (block_pos - (zone << scale) ); /* relative blk # within zone */

  if (map_path(rip, zone, &slot, &levels, idx) != OK)
	return(NO_BLOCK);	/* past the last level of indirect blocks */

  /* Follow the inode's zone and then 'levels' indirect blocks. */
  z = rip->i_zone[slot];
  for (k = 0; k < levels; k++) {
	if (z == NO_ZONE) return(NO_BLOCK);
	ASSERT(rip->i_dev != NO_DEV);
	bp = get_block(rip->i_dev, (block_t) z << scale, iomode);
	if (bp == NULL)
		return NO_BLOCK;		/* peeking failed */
	z = rd_indir(bp, (int) idx[k]);
	put_block(bp);
  }
  if (z == NO_ZONE) return(NO_BLOCK);
  return((block_t) ((z << scale) + boff));
}

struct buf *get_block_map(register struct inode *rip, u64_t position)
{
	struct buf *bp;
	int r, block_size;
	block_t b = read_map(rip, position, 0);	/* get block number */
	if(b == NO_BLOCK)
		return NULL;
	block_size = get_block_size(rip->i_dev);
	position = rounddown(position, block_size);
	assert(rip->i_num != VMC_NO_INODE);
	if ((r = lmfs_get_block_ino(&bp, rip->i_dev, b, NORMAL, rip->i_num,
	    position)) != OK)
		panic("MFS: error getting block (%llu,%u): %d",
		    (unsigned long long)rip->i_dev, b, r);
	return bp;
}

/*===========================================================================*
 *				rd_indir				     *
 *===========================================================================*/
zone_t rd_indir(bp, index)
struct buf *bp;			/* pointer to indirect block */
int index;			/* index into *bp */
{
  struct super_block *sp;
  zone_t zone;

  if(bp == NULL)
	panic("rd_indir() on NULL");

  sp = &superblock;

  /* read a zone from an indirect block (V4 reuses the V2/V3 layout) */
  assert(sp->s_version == V3 || sp->s_version == V4);
  zone = (zone_t) conv4(sp->s_native, (long) b_v2_ind(bp)[index]);

  if (zone != NO_ZONE &&
		(zone < (zone_t) sp->s_firstdatazone || zone >= sp->s_zones)) {
	printf("Illegal zone number %ld in indirect block, index %d\n",
	       (long) zone, index);
	panic("check file system");
  }
  
  return(zone);
}

/*===========================================================================*
 *				rahead					     *
 *===========================================================================*/
static struct buf *rahead(rip, baseblock, position, bytes_ahead)
register struct inode *rip;	/* pointer to inode for file to be read */
block_t baseblock;		/* block at current position */
u64_t position;			/* position within file */
unsigned bytes_ahead;		/* bytes beyond position for immediate use */
{
/* Fetch a block from the cache or the device.  If a physical read is
 * required, prefetch as many more blocks as convenient into the cache.
 * This usually covers bytes_ahead and is at least BLOCKS_MINIMUM.
 * The device driver may decide it knows better and stop reading at a
 * cylinder boundary (or after an error).  Rw_scattered() puts an optional
 * flag on all reads to allow this.
 */
/* Minimum number of blocks to prefetch. */
# define BLOCKS_MINIMUM		32
  int r, scale, read_q_size;
  unsigned int blocks_ahead, fragment, block_size;
  block_t block;
  u64_t blocks_left;
  off_t ind1_pos;
  dev_t dev;
  struct buf *bp;
  static block64_t read_q[LMFS_MAX_PREFETCH];
  u64_t position_running;

  dev = rip->i_dev;
  assert(dev != NO_DEV);
  
  block_size = get_block_size(dev);

  block = baseblock;

  fragment = position % block_size;
  position -= fragment;
  position_running = position;
  bytes_ahead += fragment;
  blocks_ahead = (bytes_ahead + block_size - 1) / block_size;

  r = lmfs_get_block_ino(&bp, dev, block, PEEK, rip->i_num, position);
  if (r == OK)
	return(bp);
  if (r != ENOENT)
	panic("MFS: error getting block (%llu,%u): %d", (unsigned long long)dev, block, r);

  /* The best guess for the number of blocks to prefetch:  A lot.
   * It is impossible to tell what the device looks like, so we don't even
   * try to guess the geometry, but leave it to the driver.
   *
   * The floppy driver can read a full track with no rotational delay, and it
   * avoids reading partial tracks if it can, so handing it enough buffers to
   * read two tracks is perfect.  (Two, because some diskette types have
   * an odd number of sectors per track, so a block may span tracks.)
   *
   * The disk drivers don't try to be smart.  With todays disks it is
   * impossible to tell what the real geometry looks like, so it is best to
   * read as much as you can.  With luck the caching on the drive allows
   * for a little time to start the next read.
   *
   * The current solution below is a bit of a hack, it just reads blocks from
   * the current file position hoping that more of the file can be found.  A
   * better solution must look at the already available zone pointers and
   * indirect blocks (but don't call read_map!).
   */

  /* In 64 bits: MFS4 files can be larger than 4 GiB, and a count truncated
   * to 32 bits can be 0, which would wrap blocks_ahead below and overrun
   * read_q.  The block asked for is always read, even at end of file.
   */
  blocks_left = 0;
  if (rip->i_size > (off_t) position)
	blocks_left = ((u64_t) (rip->i_size - (off_t) position) +
	    (block_size - 1)) / block_size;
  if (blocks_left < 1)
	blocks_left = 1;

  /* Go for the first indirect block if we are in its neighborhood. */
  scale = rip->i_sp->s_log_zone_size;
  ind1_pos = (off_t) rip->i_ndzones * (block_size << scale);
  if ((off_t) position <= ind1_pos && rip->i_size > ind1_pos) {
	blocks_ahead++;
	blocks_left++;
  }

  /* Read at least the minimum number of blocks, but not after a seek. */
  if (blocks_ahead < BLOCKS_MINIMUM && rip->i_seek == NO_SEEK)
	blocks_ahead = BLOCKS_MINIMUM;

  /* Can't go past end of file. */
  if (blocks_ahead > blocks_left) blocks_ahead = blocks_left;

  /* No more than the maximum request. */
  if (blocks_ahead > LMFS_MAX_PREFETCH) blocks_ahead = LMFS_MAX_PREFETCH;

  read_q_size = 0;

  /* Acquire block buffers. */
  for (;;) {
  	block_t thisblock;
	read_q[read_q_size++] = block;

	if (--blocks_ahead == 0) break;

	block++;
	position_running += block_size;

	thisblock = read_map(rip, (off_t) position_running, 1);
	if (thisblock != NO_BLOCK) {
		r = lmfs_get_block_ino(&bp, dev, thisblock, PEEK, rip->i_num,
		    position_running);
		block = thisblock;
	} else
		r = lmfs_get_block(&bp, dev, block, PEEK);

	if (r == OK) {
		/* Oops, block already in the cache, get out. */
		put_block(bp);
		break;
	}
	if (r != ENOENT)
		panic("MFS: error getting block (%llu,%u): %d", (unsigned long long)dev, block, r);
  }
  lmfs_prefetch(dev, read_q, read_q_size);

  r = lmfs_get_block_ino(&bp, dev, baseblock, NORMAL, rip->i_num, position);
  if (r != OK)
	panic("MFS: error getting block (%llu,%u): %d", (unsigned long long)dev, baseblock, r);
  return bp;
}


/*===========================================================================*
 *				fs_getdents				     *
 *===========================================================================*/
ssize_t fs_getdents(ino_t ino_nr, struct fsdriver_data *data, size_t bytes,
	off_t *posp)
{
#define GETDENTS_BUFSIZE	(sizeof(struct dirent) + MFS_NAME_MAX + 1)
#define GETDENTS_ENTRIES	8
  static char getdents_buf[GETDENTS_BUFSIZE * GETDENTS_ENTRIES];
  struct fsdriver_dentry fsdentry;
  struct inode *rip, *entrip;
  int r, done;
  unsigned int block_size, len, type;
  off_t pos, off, block_pos, new_pos, ent_pos;
  struct buf *bp;
  struct direct *dp;
  char *cp;

  /* Check whether the position is properly aligned */
  pos = *posp;
  if( (unsigned int) pos % DIR_ENTRY_SIZE)
	  return(ENOENT);
  
  if( (rip = get_inode(fs_dev, ino_nr)) == NULL)
	  return(EINVAL);

  block_size = rip->i_sp->s_block_size;
  off = (pos % block_size);		/* Offset in block */
  block_pos = pos - off;
  done = FALSE;		/* Stop processing directory blocks when done is set */

  fsdriver_dentry_init(&fsdentry, data, bytes, getdents_buf,
	sizeof(getdents_buf));

  /* The default position for the next request is EOF. If the user's buffer
   * fills up before EOF, new_pos will be modified. */
  new_pos = rip->i_size;

  r = 0;

  for(; block_pos < rip->i_size; block_pos += block_size) {
	/* Since directories don't have holes, 'bp' cannot be NULL. */
	bp = get_block_map(rip, block_pos);	/* get a dir block */
	assert(bp != NULL);

	/* Search a directory block. */
	if (block_pos < pos)
		dp = &b_dir(bp)[off / DIR_ENTRY_SIZE];
	else
		dp = &b_dir(bp)[0];
	for (; dp < &b_dir(bp)[NR_DIR_ENTRIES(block_size)]; dp++) {
		if (dp->mfs_d_ino == 0)
			continue;	/* Entry is not in use */

		/* Compute the length of the name */
		cp = memchr(dp->mfs_d_name, '\0', sizeof(dp->mfs_d_name));
		if (cp == NULL)
			len = sizeof(dp->mfs_d_name);
		else
			len = cp - (dp->mfs_d_name);

		/* Need the position of this entry in the directory */
		ent_pos = block_pos + ((char *) dp - (char *) bp->data);

		/* We also need(?) the file type of the target inode. */
		if (!(entrip = get_inode(fs_dev, (ino_t) dp->mfs_d_ino)))
			panic("unexpected get_inode failure");
		type = IFTODT(entrip->i_mode);
		put_inode(entrip);

		/* MFS does not store file types in its directory entries, and
		 * fetching the mode from the inode is seriously expensive.
		 * Userland should always be prepared to receive DT_UNKNOWN.
		 */
		r = fsdriver_dentry_add(&fsdentry, (ino_t) dp->mfs_d_ino,
			dp->mfs_d_name, len, type);

		/* If the user buffer is full, or an error occurred, stop. */
		if (r <= 0) {
			done = TRUE;

			/* Record the position of this entry, it is the
			 * starting point of the next request (unless the
			 * postion is modified with lseek).
			 */
			new_pos = ent_pos;
			break;
		}
	}

	put_block(bp);
	if (done)
		break;
  }

  if (r >= 0 && (r = fsdriver_dentry_finish(&fsdentry)) >= 0) {
	  *posp = new_pos;
	  if(!rip->i_sp->s_rd_only && update_atime(rip)) {
		  rip->i_update |= ATIME;
		  IN_MARKDIRTY(rip);
	  }
  }

  put_inode(rip);		/* release the inode */
  return(r);
}
