#include <assert.h>

#include "smp.h"
#include "interrupt.h"
#include "clock.h"

unsigned ncpus;
unsigned ht_per_core;
unsigned bsp_cpu_id;

struct cpu cpus[CONFIG_MAX_CPUS];

/* info passed to another cpu along with a sched ipi */
struct sched_ipi_data {
	volatile u32_t		flags;
	volatile uintptr_t	data;	/* pointer-sized: 32-bit on i386, 64-bit on amd64 */
};

static struct sched_ipi_data  sched_ipi_data[CONFIG_MAX_CPUS];

#define SCHED_IPI_STOP_PROC	1
#define SCHED_IPI_VM_INHIBIT	2
#define SCHED_IPI_SAVE_CTX	4
#define SCHED_IPI_P_STOP	8

static volatile unsigned ap_cpus_booted;
/* Set when the BSP waits for the APs, with paging on (VM's page tables in
 * use, devices reached through VM's mappings): APs finish booting then. */
volatile int bsp_waits_for_aps;

SPINLOCK_DEFINE(big_kernel_lock)
SPINLOCK_DEFINE(boot_lock)

/*
 * Per-CPU "I hold the BKL" flag.  Lets BKL_UNLOCK() be a no-op when this
 * CPU never acquired the BKL — required so the nested-IPI path on amd64
 * can safely skip BKL_LOCK without making the trailing context_stop(KERNEL)
 * UNLOCK release a lock the CPU never acquired.
 *
 * Reads/writes are per-CPU, so no atomicity needed.
 */
volatile int bkl_held_by_cpu[CONFIG_MAX_CPUS] = { 0 };

void wait_for_APs_to_finish_booting(void)
{
	unsigned n = 0;
	int i;

	/* check how many cpus are actually alive */
	for (i = 0 ; i < ncpus ; i++) {
		if (cpu_test_flag(i, CPU_IS_READY))
			n++;
	}
	if (n != ncpus)
		printf("WARNING only %d out of %d cpus booted\n", n, ncpus);

	/* we must let the other CPUs to run in kernel mode first */
	bsp_waits_for_aps = 1;
	BKL_UNLOCK();
	while (ap_cpus_booted != (n - 1))
		arch_pause();
	/* now we have to take the lock again as we continue execution */
	BKL_LOCK();
}

void ap_boot_finished(unsigned cpu)
{
	ap_cpus_booted++;
}

void smp_ipi_halt_handler(void)
{
	ipi_ack();
	stop_local_timer();
	arch_smp_halt_cpu();
}

void smp_schedule(unsigned cpu)
{
	arch_send_smp_schedule_ipi(cpu);
}

void smp_sched_handler(void);
static void sched_ipi_do(struct proc *p, unsigned flgs);

/*
 * tell another cpu about a task to do and return only after the cpu acks that
 * the task is finished. Also wait before it finishes task sent by another cpu
 * to the same one.
 */
static void smp_schedule_sync(struct proc * p, unsigned task)
{
	unsigned cpu;
	unsigned mycpu = cpuid;

	/*
	 * Tell p's CPU to execute task and wait until it acks.  Re-check
	 * p->p_cpu after every BKL release:
	 * 1) while waiting for an earlier IPI slot to clear, a third CPU may
	 *    take the slot first or migrate p (even to mycpu);
	 * 2) after we post our IPI and drop the BKL, a concurrent migration
	 *    (smp_schedule_migrate_proc) that just finished its own IPI on
	 *    cpu can win the BKL before cpu handles ours, update p->p_cpu,
	 *    and run p on the new CPU while the old cpu handles our IPI.
	 *    If p->p_cpu changed, retry on the new CPU (all SCHED_IPI_*
	 *    actions in sched_ipi_do() are idempotent).
	 */
	for (;;) {
		for (;;) {
			cpu = p->p_cpu;
			if (cpu == mycpu) {
				/* no IPI to ourselves: do it here */
				sched_ipi_do(p, task);
				return;
			}
			if (sched_ipi_data[cpu].flags == 0)
				break;
			BKL_UNLOCK();
			while (sched_ipi_data[cpu].flags != 0) {
				if (sched_ipi_data[mycpu].flags) {
					BKL_LOCK();
					smp_sched_handler();
					BKL_UNLOCK();
				}
			}
			BKL_LOCK();
		}

		sched_ipi_data[cpu].data = (uintptr_t) p;
		sched_ipi_data[cpu].flags |= task;
		__insn_barrier();
		arch_send_smp_schedule_ipi(cpu);

		/* wait until the destination cpu finishes its job */
		BKL_UNLOCK();
		while (sched_ipi_data[cpu].flags != 0) {
			if (sched_ipi_data[mycpu].flags) {
				BKL_LOCK();
				smp_sched_handler();
				BKL_UNLOCK();
			}
		}
		BKL_LOCK();
		if (p->p_cpu == cpu)
			break;
	}
}

/*
 * Set an RTS stop/inhibit flag on p.  Send a synchronous IPI not only when p
 * is runnable, but also if p is still the remote CPU's current proc_ptr
 * (e.g. a non-IPI flag such as RTS_SIGNALED or RTS_NO_QUANTUM was already
 * set while p remained executing on that CPU).
 */
static void smp_schedule_set_rts(struct proc * p, unsigned ipi_flag,
	int rts_flag)
{
	if (proc_is_runnable(p) || get_cpu_var(p->p_cpu, proc_ptr) == p)
		smp_schedule_sync(p, ipi_flag);
	else
		RTS_SET(p, rts_flag);
	assert(RTS_ISSET(p, rts_flag));
}

void smp_schedule_stop_proc(struct proc * p)
{
	smp_schedule_set_rts(p, SCHED_IPI_STOP_PROC, RTS_PROC_STOP);
}

void smp_schedule_pstop_proc(struct proc * p)
{
	smp_schedule_set_rts(p, SCHED_IPI_P_STOP, RTS_P_STOP);
}

void smp_schedule_vminhibit(struct proc * p)
{
	smp_schedule_set_rts(p, SCHED_IPI_VM_INHIBIT, RTS_VMINHIBIT);
}

void smp_schedule_stop_proc_save_ctx(struct proc * p)
{
	/*
	 * stop the processes and force the complete context of the process to
	 * be saved (i.e. including FPU state and such)
	 */
	smp_schedule_sync(p, SCHED_IPI_STOP_PROC | SCHED_IPI_SAVE_CTX);
	assert(RTS_ISSET(p, RTS_PROC_STOP));
}

/*
 * Save p's FPU registers into its FPU state if the cpu it is on still holds
 * them (the cpu has not run anything else with the FPU since, an idle one for
 * instance), and let that cpu forget them: before p is moved elsewhere.  Also
 * synchronize if p is still that cpu's current proc_ptr (so p->p_cpu is never
 * changed while p is still executing on its old cpu, even without eager FPU).
 * p must not be runnable, or it could take them back meanwhile.
 */
void smp_schedule_save_fpu(struct proc * p)
{
	assert(!proc_is_runnable(p));
	if (get_cpu_var(p->p_cpu, fpu_owner) != p &&
			get_cpu_var(p->p_cpu, proc_ptr) != p)
		return;
	smp_schedule_sync(p, SCHED_IPI_SAVE_CTX);
	release_fpu(p);
}

void smp_schedule_migrate_proc(struct proc * p, unsigned dest_cpu)
{
	/*
	 * stop the processes and force the complete context of the process to
	 * be saved (i.e. including FPU state and such)
	 */
	smp_schedule_sync(p, SCHED_IPI_STOP_PROC | SCHED_IPI_SAVE_CTX);
	assert(RTS_ISSET(p, RTS_PROC_STOP));
	
	/* assign the new cpu and let the process run again */
	p->p_cpu = dest_cpu;
	RTS_UNSET(p, RTS_PROC_STOP);
}

/* What a sched IPI asks for, done on the cpu p is on (this one). */
static void sched_ipi_do(struct proc *p, unsigned flgs)
{
	if (flgs & SCHED_IPI_STOP_PROC) {
		RTS_SET(p, RTS_PROC_STOP);
	}
	if (flgs & SCHED_IPI_SAVE_CTX) {
		/* all context has been saved already, FPU remains */
		if (proc_used_fpu(p) &&
				get_cpulocal_var(fpu_owner) == p) {
			disable_fpu_exception();
			save_local_fpu(p, FALSE /*retain*/);
			/* we're preparing to migrate somewhere else */
			release_fpu(p);
		}
	}
	if (flgs & SCHED_IPI_VM_INHIBIT) {
		RTS_SET(p, RTS_VMINHIBIT);
	}
	if (flgs & SCHED_IPI_P_STOP) {
		RTS_SET(p, RTS_P_STOP);
	}
}

void smp_sched_handler(void)
{
	unsigned flgs;
	unsigned cpu = cpuid;

	flgs = sched_ipi_data[cpu].flags;

	if (flgs)
		sched_ipi_do((struct proc *)sched_ipi_data[cpu].data, flgs);

	__insn_barrier();
	sched_ipi_data[cpu].flags = 0;
}

/*
 * This function gets always called only after smp_sched_handler() has been
 * already called. It only serves the purpose of acknowledging the IPI and
 * preempting the current process if the CPU was not idle.
 */
void smp_ipi_sched_handler(void)
{
	struct proc * curr;

	/* DBG: emit '<' on receipt + current cpuid digit so we can confirm
	 * the AP actually receives sched IPIs from the BSP. */
#if (defined(__x86_64__) || defined(__amd64__)) && defined(CONFIG_SMP_VERBOSE)
	__asm__ __volatile__("mov $0x3F8, %%dx; mov $'<', %%al; outb %%al, %%dx"
	    : : : "rax", "rdx");
	{
		unsigned _c = cpuid;
		char _d = '0' + (char)(_c & 0xf);
		__asm__ __volatile__("mov $0x3F8, %%dx; outb %%al, %%dx"
		    : : "a"(_d) : "rdx");
	}
#endif

	ipi_ack();

	curr = get_cpulocal_var(proc_ptr);
	if (curr->p_endpoint != IDLE) {
		RTS_SET(curr, RTS_PREEMPTED);
	}
}

