/*
pci_msix.c

Shared MSI-X setup helpers for user-space PCI drivers.  See
<minix/pci_msix.h> for the interface.
*/

#include <minix/syslib.h>
#include <minix/sysutil.h>
#include <minix/vm.h>
#include <minix/pci_msix.h>

#include <machine/pci.h>

#include <machine/vmparam.h>

#include <sys/mman.h>
#include <sys/param.h>
#include <errno.h>
#include <string.h>

/*===========================================================================*
 *				pci_find_capability			     *
 *===========================================================================*/
u8_t pci_find_capability(int devind, u8_t cap_id)
{
	u16_t sr;
	u8_t ptr;
	int guard;

	sr = pci_attr_r16(devind, PCI_SR);
	if (!(sr & PSR_CAPPTR))
		return 0;

	ptr = pci_attr_r8(devind, PCI_CAPPTR) & PCI_CP_MASK;
	for (guard = 0; ptr != 0 && guard < 48; guard++) {
		if (pci_attr_r8(devind, ptr + CAP_TYPE) == cap_id)
			return ptr;
		ptr = pci_attr_r8(devind, ptr + CAP_NEXT) & PCI_CP_MASK;
	}
	return 0;
}

/*===========================================================================*
 *				pci_msix_init				     *
 *===========================================================================*/
int pci_msix_init(int devind, struct pci_msix *mx)
{
	u64_t base, size, phys, tbl_bytes;
	u32_t tbl;
	u16_t ctrl;
	int bir, r, ioflag;
	size_t page_off;
	void *p;
	u8_t cap;

	memset(mx, 0, sizeof(*mx));

	cap = pci_find_capability(devind, PCI_CAP_MSIX);
	if (cap == 0)
		return ENODEV;

	/* Start from a known state: a restarted driver may find MSI-X still
	 * enabled with vectors that point at a hook that no longer exists. */
	ctrl = pci_attr_r16(devind, cap + MSIX_CTRL_OFF);
	ctrl = (ctrl | MSIX_CTRL_FUNC_MASK) & ~MSIX_CTRL_ENABLE;
	pci_attr_w16(devind, cap + MSIX_CTRL_OFF, ctrl);

	/* Locate the MSI-X table: a (BAR index, offset) pair.  The BAR may be
	 * a 64-bit one placed above 4 GB. */
	tbl = pci_attr_r32(devind, cap + MSIX_TABLE_OFF);
	bir = tbl & MSIX_TABLE_BIR_MASK;
	if (bir > 5)
		return EINVAL;

	if ((r = pci_get_bar64(devind, PCI_BAR + bir * 4, &base, &size,
			&ioflag)) != OK)
		return r;
	if (ioflag || size == 0)
		return EINVAL;

	/* The whole table has to lie inside the BAR, or programming its last
	 * vectors would write past it. */
	mx->table_size = (ctrl & MSIX_CTRL_TSIZE_MASK) + 1;
	mx->table_off = tbl & MSIX_TABLE_OFF_MASK;
	tbl_bytes = (u64_t)mx->table_size * MSIX_VEC_SIZE;
	if ((u64_t)mx->table_off > size || tbl_bytes > size - mx->table_off) {
		memset(mx, 0, sizeof(*mx));
		return EINVAL;
	}

	/* Map just the table, not the whole (possibly large) BAR.  Device
	 * registers: uncached, whatever the MTRRs say. */
	phys = base + mx->table_off;
	if (phys + tbl_bytes - 1 > (u64_t)(phys_bytes)-1) {
		memset(mx, 0, sizeof(*mx));
		return EOVERFLOW;
	}
	page_off = (size_t)(phys % PAGE_SIZE);
	mx->map_len = roundup(page_off + (size_t)tbl_bytes, PAGE_SIZE);
	p = vm_map_phys_cached(SELF, (void *)(phys_bytes)(phys - page_off),
	    mx->map_len, VM_MAP_PHYS_UC);
	if (p == MAP_FAILED) {
		memset(mx, 0, sizeof(*mx));
		return ENOMEM;
	}

	mx->map_base = p;
	mx->table = (volatile u8_t *)p + page_off;
	mx->devind = devind;
	mx->cap = cap;
	return OK;
}

/*===========================================================================*
 *				pci_msix_program			     *
 *===========================================================================*/
int pci_msix_program(struct pci_msix *mx, int vec, int *hook_id)
{
	volatile u8_t *entry;
	u32_t msi_addr, msi_data;
	int r;

	if (mx->table == NULL || vec < 0 || vec >= mx->table_size)
		return EINVAL;

	if ((r = sys_irqsetpolicy_msi(IRQ_REENABLE, hook_id, &msi_addr,
			&msi_data)) != OK)
		return r;

	entry = mx->table + (size_t)vec * MSIX_VEC_SIZE;
	*(volatile u32_t *)(entry + MSIX_VEC_ADDR_LO) = msi_addr;
	*(volatile u32_t *)(entry + MSIX_VEC_ADDR_HI) = 0;
	*(volatile u32_t *)(entry + MSIX_VEC_DATA) = msi_data;
	*(volatile u32_t *)(entry + MSIX_VEC_CTRL) = 0;	/* unmask */

	return OK;
}

/*===========================================================================*
 *				pci_msix_enable				     *
 *===========================================================================*/
void pci_msix_enable(struct pci_msix *mx)
{
	u16_t ctrl = pci_attr_r16(mx->devind, mx->cap + MSIX_CTRL_OFF);

	ctrl |= MSIX_CTRL_ENABLE;
	ctrl &= ~MSIX_CTRL_FUNC_MASK;
	pci_attr_w16(mx->devind, mx->cap + MSIX_CTRL_OFF, ctrl);
}

/*===========================================================================*
 *				pci_msix_disable			     *
 *===========================================================================*/
void pci_msix_disable(struct pci_msix *mx)
{
	u16_t ctrl;

	if (mx->table == NULL)
		return;

	ctrl = pci_attr_r16(mx->devind, mx->cap + MSIX_CTRL_OFF);
	ctrl = (ctrl | MSIX_CTRL_FUNC_MASK) & ~MSIX_CTRL_ENABLE;
	pci_attr_w16(mx->devind, mx->cap + MSIX_CTRL_OFF, ctrl);

	vm_unmap_phys(SELF, mx->map_base, mx->map_len);
	memset(mx, 0, sizeof(*mx));
}
