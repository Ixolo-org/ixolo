/*
pci_get_bar64.c
*/

#include "pci.h"
#include "syslib.h"
#include <minix/sysutil.h>
#include <string.h>

/*===========================================================================*
 *				pci_get_bar64				     *
 *===========================================================================*/
int pci_get_bar64(devind, port, base, size, ioflag)
int devind;
int port;
u64_t *base;
u64_t *size;
int *ioflag;
{
	int r;
	message m;

	memset(&m, 0, sizeof(m));	/* send no stack garbage */
	m.m_type= BUSC_PCI_GET_BAR64;
	m.m_lsys_pci_busc_get_bar.devind = devind;
	m.m_lsys_pci_busc_get_bar.port = port;

	r= ipc_sendrec(pci_procnr, &m);
	if (r != 0)
		panic("pci_get_bar64: can't talk to PCI: %d", r);

	if (m.m_type == 0)
	{
		*base= m.m_pci_lsys_busc_get_bar64.base;
		*size= m.m_pci_lsys_busc_get_bar64.size;
		*ioflag= m.m_pci_lsys_busc_get_bar64.flags;
	}
	return m.m_type;
}
