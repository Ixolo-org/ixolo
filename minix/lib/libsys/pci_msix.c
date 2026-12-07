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

#include <sys/mman.h>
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
	u32_t tbl, base, size;
	u16_t ctrl;
	int bir, r, ioflag;
	u8_t cap;

	memset(mx, 0, sizeof(*mx));

	cap = pci_find_capability(devind, PCI_CAP_MSIX);
	if (cap == 0)
		return ENODEV;

	ctrl = pci_attr_r16(devind, cap + MSIX_CTRL_OFF);

	/* Locate the MSI-X table: a (BAR index, offset) pair. */
	tbl = pci_attr_r32(devind, cap + MSIX_TABLE_OFF);
	bir = tbl & MSIX_TABLE_BIR_MASK;

	if ((r = pci_get_bar(devind, PCI_BAR + bir * 4, &base, &size,
			&ioflag)) != OK)
		return r;
	if (ioflag)
		return EINVAL;

	/* The whole table has to lie inside the BAR, or programming its last
	 * vectors would write past the mapping. */
	mx->table_size = (ctrl & MSIX_CTRL_TSIZE_MASK) + 1;
	mx->table_off = tbl & MSIX_TABLE_OFF_MASK;
	if (mx->table_off > size || (size_t)mx->table_size * MSIX_VEC_SIZE >
	    size - mx->table_off) {
		memset(mx, 0, sizeof(*mx));
		return EINVAL;
	}

	/* Device registers: uncached, whatever the MTRRs say. */
	mx->table = vm_map_phys_cached(SELF, (void *)(uintptr_t)base, size,
	    VM_MAP_PHYS_UC);
	if (mx->table == MAP_FAILED) {
		memset(mx, 0, sizeof(*mx));
		return ENOMEM;
	}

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

	entry = mx->table + mx->table_off + (size_t)vec * MSIX_VEC_SIZE;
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
