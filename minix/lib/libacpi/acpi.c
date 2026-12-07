#define _SYSTEM

#include <errno.h>
#include <string.h>

#include <minix/acpi.h>
#include <minix/com.h>
#include <minix/ds.h>
#include <minix/ipc.h>
#include <minix/log.h>
#include <minix/sysutil.h>

static struct log libacpi_log =
{ .name = "libacpi", .log_level = LEVEL_TRACE, .log_func = default_log };

static endpoint_t acpi_ep = NONE;

int
acpi_init(void)
{
	int res;
	res = ds_retrieve_label_endpt("acpi", &acpi_ep);
	return res;
}

/*===========================================================================*
 *				IRQ handling				     *
 *===========================================================================*/
int
acpi_get_irq(unsigned bus, unsigned dev, unsigned pin)
{
	int err;
	message m;

	if (acpi_ep == NONE) {
		err = acpi_init();
		if (OK != err) {
			panic("libacpi: ds_retrieve_label_endpt failed for 'acpi': %d", err);
		}
		else {
			log_info(&libacpi_log, "resolved acpi to endpoint: %d\n", acpi_ep);
		}
	}

	((struct acpi_get_irq_req *)&m)->hdr.request = ACPI_REQ_GET_IRQ;
	((struct acpi_get_irq_req *)&m)->bus = bus;
	((struct acpi_get_irq_req *)&m)->dev = dev;
	((struct acpi_get_irq_req *)&m)->pin = pin;

	if ((err = ipc_sendrec(acpi_ep, &m)) != OK)
		panic("libacpi: error %d while receiving from ACPI\n", err);

	return ((struct acpi_get_irq_resp *)&m)->irq;
}

/*
 * tells acpi which two busses are connected by this bridge. The primary bus
 * (pbnr) must be already known to acpi and it must map dev as the connection to
 * the secondary (sbnr) bus
 */
void
acpi_map_bridge(unsigned int pbnr, unsigned int dev, unsigned int sbnr)
{
	int err;
	message m;

	if (acpi_ep == NONE) {
		err = acpi_init();
		if (OK != err) {
			panic("libacpi: ds_retrieve_label_endpt failed for 'acpi': %d", err);
		}
	}

	((struct acpi_map_bridge_req *)&m)->hdr.request = ACPI_REQ_MAP_BRIDGE;
	((struct acpi_map_bridge_req *)&m)->primary_bus = pbnr;
	((struct acpi_map_bridge_req *)&m)->secondary_bus = sbnr;
	((struct acpi_map_bridge_req *)&m)->device = dev;

	if ((err = ipc_sendrec(acpi_ep, &m)) != OK)
		panic("libacpi: error %d while receiving from ACPI\n", err);

	if (((struct acpi_map_bridge_resp *)&m)->err != OK)
		printf("libacpi: acpi failed to map pci (%d) to pci (%d) bridge\n",
								pbnr, sbnr);
}

/*===========================================================================*
 *				ECAM / MCFG				     *
 *===========================================================================*/
/*
 * Retrieve the ECAM allocation at the given index from the ACPI MCFG table.
 * Returns the total number of allocations present (so the caller can iterate
 * index 0..n-1), 0 if the firmware exposes no MCFG table, or a negative error.
 * The out parameters are only valid when index < the returned count.
 */
int
acpi_get_mcfg(unsigned index, u64_t *address, u32_t *segment,
	u32_t *start_bus, u32_t *end_bus)
{
	int err;
	message m;

	if (acpi_ep == NONE) {
		err = acpi_init();
		if (OK != err)
			return err;
	}

	memset(&m, 0, sizeof(m));	/* send no stack garbage */
	((struct acpi_get_mcfg_req *)&m)->hdr.request = ACPI_REQ_GET_MCFG;
	((struct acpi_get_mcfg_req *)&m)->index = index;

	if ((err = ipc_sendrec(acpi_ep, &m)) != OK)
		panic("libacpi: error %d while receiving from ACPI\n", err);

	err = ((struct acpi_get_mcfg_resp *)&m)->nr_allocs;
	if (err > 0 && index < (unsigned)err) {
		*address = ((struct acpi_get_mcfg_resp *)&m)->address;
		*segment = ((struct acpi_get_mcfg_resp *)&m)->segment;
		*start_bus = ((struct acpi_get_mcfg_resp *)&m)->start_bus;
		*end_bus = ((struct acpi_get_mcfg_resp *)&m)->end_bus;
	}

	return err;
}
