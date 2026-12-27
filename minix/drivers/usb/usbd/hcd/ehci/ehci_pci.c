/*
 * EHCI PCI discovery and MMIO mapping.
 *
 * Walks the PCI bus looking for a USB 2.0 EHCI host controller
 * (class 0x0C / subclass 0x03 / progif 0x20), then maps its MMIO BAR
 * into the driver's address space so the EHCI core can access registers.
 */

#include <limits.h>
#include <stdlib.h>

#include <minix/drivers.h>	/* errno */
#include <minix/com.h>

#include <machine/pci.h>	/* PCI attribute constants */

#include <usbd/hcd_common.h>
#include <usbd/usbd_common.h>

#include "ehci_pci.h"
#include "ehci_regs.h"


/*===========================================================================*
 *    ehci_pci_find                                                          *
 *===========================================================================*/
int
ehci_pci_find(ehci_pci_device *dev)
{
	int devind;
	u16_t vid, did;
	u8_t base_class, sub_class, prog_if;
	u64_t bar, barsz;
	int ioflag;

	DEBUG_DUMP;

	pci_init();

	if (!pci_first_dev(&devind, &vid, &did)) {
		USB_MSG("No PCI devices found");
		return EXIT_FAILURE;
	}

	do {
		base_class = pci_attr_r8(devind, PCI_BCR);
		sub_class  = pci_attr_r8(devind, PCI_SCR);
		prog_if    = pci_attr_r8(devind, PCI_PIFR);

		if (base_class == EHCI_PCI_CLASS  &&
		    sub_class  == EHCI_PCI_SUBCLASS &&
		    prog_if    == EHCI_PCI_PROGIF) {
			u16_t cr;
			USB_MSG("Found EHCI controller: vid=0x%04X did=0x%04X",
				vid, did);
			/* BAR0 may be a 64-bit BAR, which UEFI firmware
			 * can place above 4 GB: its low half alone is
			 * then zero.  Fail closed instead of falling back
			 * to a truncated 32-bit or I/O BAR. */
			if (pci_get_bar64(devind, EHCI_PCI_BAR0, &bar, &barsz,
			    &ioflag) != OK || ioflag || bar == 0 ||
			    barsz < 0x1000 || barsz > (u64_t)ULONG_MAX ||
			    bar > (u64_t)(hcd_addr)-1 - (barsz - 1)) {
				USB_MSG("Skipping EHCI vid=0x%04X did=0x%04X: "
					"unusable BAR0", vid, did);
				continue;
			}
			dev->devind    = devind;
			dev->base_addr = (hcd_addr)bar;
			dev->mmio_size = (unsigned long)barsz;
			dev->irq       = pci_attr_r8(devind, EHCI_PCI_IRQ);
			/* Claim the device so the PCI server grants us its
			 * IRQ/resources (required before sys_irqsetpolicy). */
			pci_reserve(devind);
			cr = pci_attr_r16(devind, PCI_CR);
			pci_attr_w16(devind, PCI_CR,
				     cr | PCI_CR_MAST_EN | PCI_CR_MEM_EN);
			return EXIT_SUCCESS;
		}
	} while (pci_next_dev(&devind, &vid, &did));

	USB_MSG("No EHCI controller found on PCI bus");
	return EXIT_FAILURE;
}


/*===========================================================================*
 *    ehci_pci_map                                                           *
 *===========================================================================*/
int
ehci_pci_map(ehci_pci_device *dev)
{
	hcd_reg1 caplength;

	DEBUG_DUMP;

	if (dev->base_addr == 0) {
		USB_MSG("EHCI BAR0 is zero, cannot map MMIO");
		return EXIT_FAILURE;
	}

	dev->cap_regs = hcd_os_regs_init(dev->base_addr, dev->mmio_size);
	if (dev->cap_regs == NULL) {
		USB_MSG("Failed to map EHCI MMIO at 0x%lx", dev->base_addr);
		return EXIT_FAILURE;
	}

	/*
	 * CAPLENGTH (8-bit register at offset 0) gives the byte offset from
	 * the capability register base to the first operational register.
	 */
	caplength = HCD_RD1(dev->cap_regs, EHCI_CAPLENGTH);
	if (caplength < 0x10 ||
	    (unsigned long)caplength + 0x44UL > dev->mmio_size) {
		USB_MSG("EHCI: CAPLENGTH=%u exceeds BAR0 size 0x%lx",
			(unsigned)caplength, dev->mmio_size);
		ehci_pci_unmap(dev);
		return EXIT_FAILURE;
	}
	dev->op_regs = (void *)((hcd_addr)dev->cap_regs + caplength);

	USB_MSG("EHCI MMIO mapped: cap_regs=%p op_regs=%p (CAPLENGTH=%u)",
		dev->cap_regs, dev->op_regs, (unsigned)caplength);

	return EXIT_SUCCESS;
}


/*===========================================================================*
 *    ehci_pci_unmap                                                         *
 *===========================================================================*/
void
ehci_pci_unmap(ehci_pci_device *dev)
{
	DEBUG_DUMP;

	if (dev->cap_regs != NULL) {
		if (hcd_os_regs_deinit((hcd_addr)dev->cap_regs, dev->mmio_size) != 0)
			USB_MSG("Warning: failed to unmap EHCI MMIO");
		dev->cap_regs = NULL;
		dev->op_regs  = NULL;
	}
}
