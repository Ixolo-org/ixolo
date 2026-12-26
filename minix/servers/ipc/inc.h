#define _SYSTEM		1	/* get OK and negative error codes */

#include <minix/callnr.h>
#include <minix/com.h>
#include <minix/config.h>
#include <minix/ipc.h>
#include <minix/endpoint.h>
#include <minix/sysutil.h>
#include <minix/const.h>
#include <minix/type.h>
#include <minix/syslib.h>
#include <minix/rmib.h>
#include <minix/timers.h>

#include <sys/types.h>
#include <sys/param.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/sem.h>
#include <sys/stat.h>
#include <sys/queue.h>
#include <sys/mman.h>
#include <machine/param.h>
#include <machine/vm.h>
#include <machine/vmparam.h>

#include <lib.h>
#include <time.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <assert.h>

/*
 * On NetBSD, these macros are only defined when _KERNEL is set.  However,
 * since ipcs(1) uses IXSEQ_TO_IPCID, NetBSD cannot change these macros without
 * breaking the userland API.  Thus, having a copy of them here is not risky.
 */
#define IPCID_TO_IX(id)		((id) & 0xffff)
#define IPCID_TO_SEQ(id)	(((id) >> 16) & 0xffff)

/* main.c */
void update_sem_sub(int);
void update_mq_sub(int);
void update_psem_sub(int);
void update_psync_sub(int);
void update_msg_sub(int);

/* shm.c */
int do_shmget(message *);
int do_shmat(message *);
int do_shmdt(message *);
int do_shmctl(message *);
ssize_t get_shm_mib_info(struct rmib_oldp *);
int is_shm_nil(void);
void update_refcount_and_destroy(void);

/* mqueue.c */
int do_mq_open(message *);
int do_mq_send(message *);
int do_mq_receive(message *);
int do_mq_getattr(message *);
int do_mq_notify(message *);
int do_mq_unlink(message *);
void mq_process_event(endpoint_t, int);

/* msg.c */
int do_msgget(message *);
int do_msgctl(message *);
int do_msgsnd(message *);
int do_msgrcv(message *);
ssize_t get_msg_mib_info(struct rmib_oldp *);
int is_msg_nil(void);
void msg_process_event(endpoint_t, int);

/* psem.c */
int do_psem_open(message *);
int do_psem_init(message *);
int do_psem_destroy(message *);
int do_psem_unlink(message *);
int do_psem_wait(message *);
int do_psem_post(message *);
int do_psem_getvalue(message *);
void psem_process_event(endpoint_t, int, int);

/* psync.c */
int do_psync_init(message *);
int do_psync_destroy(message *);
int do_psync_wait(message *);
int do_psync_wake(message *);
void psync_process_event(endpoint_t, int);

/* sem.c */
int do_semget(message *);
int do_semctl(message *);
int do_semop(message *);
ssize_t get_sem_mib_info(struct rmib_oldp *);
int is_sem_nil(void);
void sem_process_event(endpoint_t, int);

/* utility.c */
uint64_t ipc_key64(void);
int ipc_token(endpoint_t endpt, int fd, uint64_t *dev, uint64_t *ino,
	int *accp, int *lfdp);
int ipc_token_unlinked(int lfd);

/* The end of a timed wait (utility.c). */
struct ipc_deadline {
	u64_t		due;		/* uptime_ns() it ends at */
	int64_t		rt_ns;		/* rt: the time on CLOCK_REALTIME */
	int		rt;
};
int ipc_deadline(int rt, int64_t sec, long nsec, struct ipc_deadline *dl);
clock_t ipc_deadline_ticks(struct ipc_deadline *dl);
int check_perm(struct ipc_perm *, endpoint_t, int);
void prepare_mib_perm(struct ipc_perm_sysctl *, const struct ipc_perm *);
