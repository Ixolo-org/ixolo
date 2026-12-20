/* The orphan list (MFS_RO_COMPAT_ORPHAN).
 *
 * An inode is on the list while there is work left to do on it that a crash
 * must not lose: it has no links but is not freed yet (a file deleted while
 * still open), or it is being truncated.  The superblock holds the first
 * inode number (s_orphan_head, 0 = empty) and each listed inode the next one
 * (i_orphan_next; ORPHAN_TAIL for the last, 0 = not listed).  Both are
 * journalled with the rest of the request.  At mount, orphan_recover()
 * finishes the work: it frees an inode without links, and frees whatever
 * lies past the size of one with links.
 *
 *   orphan_add:	put an inode on the list
 *   orphan_remove:	take it off again
 *   orphan_recover:	at mount, finish the work of every listed inode
 */

#include "fs.h"
#include <string.h>
#include <stddef.h>
#include "buf.h"
#include "inode.h"
#include "super.h"
#include "clean.h"
#include "crc32c.h"

/*===========================================================================*
 *				orphan_enabled				     *
 *===========================================================================*/
static int orphan_enabled(struct super_block *sp)
{
  /* The next-pointers live in the wide inode: a d2_inode has no room. */
  return((sp->s_feature_ro_compat & MFS_RO_COMPAT_ORPHAN) &&
      (sp->s_feature_incompat & MFS_INCOMPAT_WIDE_INODE) && !sp->s_rd_only);
}

/*===========================================================================*
 *				write_head				     *
 *===========================================================================*/
static void write_head(struct super_block *sp)
{
/* Write the superblock with the new list head as metadata of the running
 * request, so the journal carries it with the inodes it links.  Unlike
 * write_super(), this leaves the rest of block 0 alone and flushes nothing.
 */
  struct buf *bp;
  size_t ondisk;

  ondisk = offsetof(struct super_block, s_sb_csum) + sizeof(sp->s_sb_csum);
  if (sp->s_feature_ro_compat & MFS_RO_COMPAT_SBX)
	sp->s_sb_csum = mfs_crc32c(sp, offsetof(struct super_block,
	    s_sb_csum));
  bp = get_block(sp->s_dev, 0, NORMAL);
  memcpy((char *) b_data(bp) + SUPER_BLOCK_BYTES, sp, ondisk);
  MARKDIRTY(bp);
  put_block(bp);
}

/*===========================================================================*
 *				orphan_listed				     *
 *===========================================================================*/
static int orphan_listed(struct inode *rip)
{
/* Is the inode on the list?  Its next-pointer alone does not say: when MFS
 * drops a damaged list it cannot reach the inodes past the damage, and those
 * keep theirs.  The list is short, so walk it.
 */
  struct super_block *sp = rip->i_sp;
  struct inode *ip;
  u32_t cur, steps;

  cur = sp->s_orphan_head;
  for (steps = 0; cur != 0 && cur != ORPHAN_TAIL && steps <= sp->s_ninodes;
      steps++) {
	if (cur == (u32_t) rip->i_num)
		return(TRUE);
	if (cur <= ROOT_INODE || cur > sp->s_ninodes ||
	    (ip = get_inode(rip->i_dev, (ino_t) cur)) == NULL)
		return(FALSE);
	cur = ip->i_orphan_next;
	put_inode(ip);
  }
  return(FALSE);
}

/*===========================================================================*
 *				orphan_add				     *
 *===========================================================================*/
void orphan_add(struct inode *rip)
{
  struct super_block *sp = rip->i_sp;

  if (!orphan_enabled(sp))
	return;			/* not kept */
  if (rip->i_orphan_next != 0) {
	if (orphan_listed(rip))
		return;		/* already on the list */
	/* Left over from a list that was dropped: not on it, so add it. */
	rip->i_orphan_next = 0;
  }

  rip->i_orphan_next = (sp->s_orphan_head != 0) ? sp->s_orphan_head :
	ORPHAN_TAIL;
  IN_MARKDIRTY(rip);
  sp->s_orphan_head = (u32_t) rip->i_num;
  write_head(sp);
}

/*===========================================================================*
 *				orphan_remove				     *
 *===========================================================================*/
void orphan_remove(struct inode *rip)
{
/* Take an inode off the list.  The list is short (open deleted files and
 * running truncations), so the predecessor is found by walking it.
 */
  struct super_block *sp = rip->i_sp;
  struct inode *ip;
  u32_t cur, next, steps;

  if (rip->i_orphan_next == 0 || sp->s_rd_only)
	return;			/* not on the list */

  next = (rip->i_orphan_next == ORPHAN_TAIL) ? 0 : rip->i_orphan_next;
  if (sp->s_orphan_head == (u32_t) rip->i_num) {
	sp->s_orphan_head = next;
	write_head(sp);
  } else {
	cur = sp->s_orphan_head;
	for (steps = 0; cur != 0 && cur != ORPHAN_TAIL &&
	    steps <= sp->s_ninodes; steps++) {
		/* A damaged next-pointer must not reach get_inode(). */
		if (cur <= ROOT_INODE || cur > sp->s_ninodes ||
		    (ip = get_inode(rip->i_dev, (ino_t) cur)) == NULL) {
			cur = 0;
			break;
		}
		if (ip->i_orphan_next == (u32_t) rip->i_num) {
			ip->i_orphan_next = (next != 0) ? next : ORPHAN_TAIL;
			IN_MARKDIRTY(ip);
			put_inode(ip);
			break;
		}
		cur = ip->i_orphan_next;
		put_inode(ip);
	}
	if (cur == 0 || cur == ORPHAN_TAIL || steps > sp->s_ninodes)
		printf("MFS: inode %llu not found on the orphan list\n",
		    (unsigned long long) rip->i_num);
  }
  rip->i_orphan_next = 0;
  IN_MARKDIRTY(rip);
}

/*===========================================================================*
 *				orphan_recover				     *
 *===========================================================================*/
void orphan_recover(struct super_block *sp)
{
/* At a read-write mount, after journal replay: finish the work of each listed
 * inode.  One without links is freed when put_inode() drops the reference
 * taken here; one with links loses everything past its size.  Either way it
 * leaves the list, so the loop always takes the head.
 */
  struct inode *rip;
  u32_t ino, n = 0;

  if (!orphan_enabled(sp))
	return;

  while ((ino = sp->s_orphan_head) != 0 && ino != ORPHAN_TAIL) {
	/* The root is never an orphan: a list that names it is damaged. */
	if (ino <= ROOT_INODE || ino > sp->s_ninodes || n > sp->s_ninodes ||
	    (rip = get_inode(sp->s_dev, (ino_t) ino)) == NULL) {
		printf("MFS: bad orphan list (inode %u); dropping it\n", ino);
		sp->s_orphan_head = 0;
		write_head(sp);
		break;
	}
	if (rip->i_mode == I_NOT_ALLOC) {
		/* A free inode: the list is damaged, and its next-pointer
		 * cannot be trusted either.  fsck_mfs finds what was left. */
		printf("MFS: orphan list names free inode %u; dropping it\n",
		    ino);
		sp->s_orphan_head = 0;
		write_head(sp);
		rip->i_orphan_next = 0;
		put_inode(rip);
		break;
	}
	n++;			/* a real orphan: it is finished below */
	if (rip->i_orphan_next == 0) {
		/* Listed by the head but not marked: repair the list. */
		rip->i_orphan_next = ORPHAN_TAIL;
	}
	if (rip->i_nlinks == NO_LINK) {
		put_inode(rip);		/* frees it and takes it off */
	} else {
		/* A device's zone 0 is its device number, not a block. */
		mode_t ft = rip->i_mode & I_TYPE;
		if (ft != I_CHAR_SPECIAL && ft != I_BLOCK_SPECIAL)
			(void) truncate_tail(rip, rip->i_size,
			    rip->i_sp->s_max_filesize);
		orphan_remove(rip);
		put_inode(rip);
	}
	/* Many orphans can outgrow one transaction; each one's work is safe on
	 * its own. */
	journal_commit_if_full();
  }
  if (n > 0)
	printf("MFS: finished the work of %u orphaned inode%s\n", n,
	    n == 1 ? "" : "s");
  journal_commit();
}
