/*	minix/u64.h					Author: Kees J. Bot
 *								7 Dec 1995
 * Functions to manipulate 64 bit disk addresses.
 */
#ifndef _MINIX__U64_H
#define _MINIX__U64_H

#include <sys/types.h>

/*
 * The low and high 32 bits of a 64-bit value, and a 64-bit value from them.
 * They return unsigned long (for the printf formats that use them), which is
 * 64 bits on amd64, so they must take the 32 bits themselves: a plain cast
 * gave ex64lo() the whole value there.  A 64-bit value that isn't split in
 * two needs none of these.
 */
static inline unsigned long ex64lo(u64_t i)
{
	return (unsigned long)(u32_t)i;
}

static inline unsigned long ex64hi(u64_t i)
{
	return (unsigned long)(u32_t)(i >> 32);
}

static inline u64_t make64(unsigned long lo, unsigned long hi)
{
	return ((u64_t)(u32_t)hi << 32) | (u64_t)(u32_t)lo;
}

#endif /* _MINIX__U64_H */
