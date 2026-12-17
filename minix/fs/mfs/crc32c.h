#ifndef __MFS_CRC32C_H__
#define __MFS_CRC32C_H__

/* CRC-32C (Castagnoli: reflected polynomial 0x82F63B78, initial value and
 * final xor 0xFFFFFFFF), without a table: it only covers the superblock.
 * The same function is in mkfs.mfs (minix/usr.sbin/mkfs.mfs/mkfs.c).
 */
static inline u32_t mfs_crc32c(const void *buf, size_t len)
{
  const unsigned char *p = buf;
  u32_t crc = 0xFFFFFFFFU;
  unsigned int k;

  while (len--) {
	crc ^= *p++;
	for (k = 0; k < 8; k++)
		crc = (crc >> 1) ^ (0x82F63B78U & (~(crc & 1) + 1));
  }
  return crc ^ 0xFFFFFFFFU;
}

#endif
