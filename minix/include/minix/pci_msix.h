/*
 * Shared PCI MSI-X helper for user-space drivers.
 *
 * Locates a device's MSI-X capability, maps its vector table, and programs
 * individual vectors against kernel-allocated MSI (address, data) pairs.
 * Intended to be reused by storage, network and GPU drivers.
 */
#ifndef _MINIX_PCI_MSIX_H
#define _MINIX_PCI_MSIX_H

#include <sys/types.h>

/* MSI-X PCI capability id and register layout (relative to the capability). */
#define PCI_CAP_MSIX		0x11
#define MSIX_CTRL_OFF		0x02		/* message control (16-bit) */
#define   MSIX_CTRL_TSIZE_MASK	0x07ff		/* table size minus one */
#define   MSIX_CTRL_FUNC_MASK	(1 << 14)	/* function mask */
#define   MSIX_CTRL_ENABLE	(1 << 15)	/* MSI-X enable */
#define MSIX_TABLE_OFF		0x04		/* table offset / BIR (32-bit) */
#define   MSIX_TABLE_BIR_MASK	0x00000007	/* which BAR holds the table */
#define   MSIX_TABLE_OFF_MASK	0xfffffff8	/* offset of the table in it */

/* Layout of one 16-byte MSI-X table entry. */
#define MSIX_VEC_SIZE		16		/* bytes per table entry */
#define   MSIX_VEC_ADDR_LO	0x00
#define   MSIX_VEC_ADDR_HI	0x04
#define   MSIX_VEC_DATA		0x08
#define   MSIX_VEC_CTRL		0x0c
#define     MSIX_VEC_CTRL_MASK	(1 << 0)	/* per-vector mask bit */

/* State for a device's mapped MSI-X table, filled in by pci_msix_init(). */
struct pci_msix {
	int devind;		/* PCI device index */
	u8_t cap;		/* config offset of the MSI-X capability */
	u16_t table_size;	/* number of table entries (vectors) */
	u32_t table_off;	/* table offset within its BAR */
	volatile u8_t *table;	/* mapped MSI-X table (NULL if unmapped) */
	void *map_base;		/* the page-aligned mapping holding it */
	size_t map_len;
};

/*
 * Walk the capability list and return the config-space offset of the
 * capability with the given id, or 0 if the device has no such capability.
 */
u8_t pci_find_capability(int devind, u8_t cap_id);

/*
 * Locate the MSI-X capability, read its table size, and map the table
 * (uncached).  Leaves MSI-X disabled and the function masked, whatever a
 * previous instance of the driver left behind.  Returns OK, ENODEV if the
 * device has no MSI-X capability, or another error if the table is not
 * usable.  On success call pci_msix_program() per vector and
 * pci_msix_enable() once ready; pci_msix_disable() undoes it all.
 */
int pci_msix_init(int devind, struct pci_msix *mx);

/*
 * Allocate an MSI vector from the kernel and program table entry `vec` with
 * the returned (address, data) pair, leaving the entry unmasked. The caller
 * sets *hook_id to the desired IRQ notify-id on entry; it is usable with
 * sys_irqenable() afterwards. Returns OK or an error.
 */
int pci_msix_program(struct pci_msix *mx, int vec, int *hook_id);

/* Set the MSI-X Enable bit and clear the global function mask. */
void pci_msix_enable(struct pci_msix *mx);

/* Disable MSI-X (function masked) and unmap the table: for error paths. */
void pci_msix_disable(struct pci_msix *mx);

#endif /* _MINIX_PCI_MSIX_H */
