/* Test 192 - System V message queues: msgget, msgsnd, msgrcv, msgctl.
 *
 * Subtest 1: sending and receiving, msgtyp, IPC_NOWAIT, E2BIG and
 * MSG_NOERROR, bad arguments.  Subtest 2: keys, IPC_CREAT and IPC_EXCL,
 * IPC_RMID.  Subtest 3: blocked senders and receivers.  Subtest 4: a blocked
 * call ends with EIDRM when its queue is removed, with EINTR on a signal, and
 * a blocked receiver or sender that is killed takes or adds no message, even
 * right after waitpid() returns.  Subtest 5:
 * permissions (run as root; skipped otherwise).  Subtest 6: msg_qbytes also
 * bounds the number of messages.  Subtest 7: sysctl (ipcs).  Subtest 8:
 * msgrcv() and msgsnd() are cancellation points.
 */
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define DELAY	300000		/* microseconds for a child to block */

struct mbuf {
	long	mtype;
	char	mtext[64];
};

static int
snd(int id, long type, const char *text, int flag)
{
	struct mbuf m;

	memset(&m, 0, sizeof(m));
	m.mtype = type;
	strlcpy(m.mtext, text, sizeof(m.mtext));
	return msgsnd(id, &m, strlen(text), flag);
}

/* Receive into 'm' (text NUL-terminated); the length, or -1. */
static ssize_t
rcv(int id, struct mbuf *m, size_t len, long type, int flag)
{
	ssize_t r;

	memset(m, 0, sizeof(*m));
	r = msgrcv(id, m, len, type, flag);
	return r;
}

static int
newq(void)
{
	int id;

	if ((id = msgget(IPC_PRIVATE, IPC_CREAT | 0600)) < 0) e(900);
	return id;
}

static void
rmq(int id)
{

	if (msgctl(id, IPC_RMID, NULL) != 0) e(901);
}

/* Wait for child 'pid' and check that it exited with 0. */
static void
reap(pid_t pid, int err)
{
	int st;

	if (waitpid(pid, &st, 0) != pid) e(err);
	else if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) e(err + 1);
}

static void
test_basic(void)
{
	struct msqid_ds ds;
	struct mbuf m;
	int id;

	subtest = 1;
	id = newq();
	if (msgctl(id, IPC_STAT, &ds) != 0) e(1);
	if (ds.msg_qnum != 0 || ds.msg_qbytes == 0) e(2);
	if ((ds.msg_perm.mode & 0777) != 0600) e(3);
	if (ds.msg_perm.uid != geteuid() || ds.msg_perm.cuid != geteuid()) e(4);
	if (ds.msg_ctime == 0) e(5);

	if (snd(id, 1, "a", 0) != 0) e(6);
	if (snd(id, 2, "bb", 0) != 0) e(7);
	if (snd(id, 3, "ccc", 0) != 0) e(8);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(9);
	if (ds.msg_qnum != 3 || ds.msg_lspid != getpid()) e(10);
	if (ds.msg_stime == 0) e(11);

	/* msgtyp 0: the first; > 0: the first of that type; < 0: the lowest
	 * type up to its absolute value. */
	if (rcv(id, &m, sizeof(m.mtext), 3, 0) != 3) e(12);
	if (m.mtype != 3 || strcmp(m.mtext, "ccc") != 0) e(13);
	if (rcv(id, &m, sizeof(m.mtext), 0, 0) != 1) e(14);
	if (m.mtype != 1 || strcmp(m.mtext, "a") != 0) e(15);
	if (rcv(id, &m, sizeof(m.mtext), 1, IPC_NOWAIT) != -1 ||
	    errno != ENOMSG) e(16);
	if (rcv(id, &m, sizeof(m.mtext), -5, 0) != 2) e(17);
	if (m.mtype != 2) e(18);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(19);
	if (ds.msg_qnum != 0 || ds.msg_lrpid != getpid()) e(20);
	if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != -1 ||
	    errno != ENOMSG) e(21);

	/* The lowest type first, in order of arrival within it. */
	if (snd(id, 5, "5", 0) != 0) e(22);
	if (snd(id, 3, "3a", 0) != 0) e(23);
	if (snd(id, 4, "4", 0) != 0) e(24);
	if (snd(id, 3, "3b", 0) != 0) e(25);
	if (rcv(id, &m, sizeof(m.mtext), -4, 0) != 2 ||
	    strcmp(m.mtext, "3a") != 0) e(26);
	if (rcv(id, &m, sizeof(m.mtext), -4, 0) != 2 ||
	    strcmp(m.mtext, "3b") != 0) e(27);
	if (rcv(id, &m, sizeof(m.mtext), -4, 0) != 1 || m.mtype != 4) e(28);
	if (rcv(id, &m, sizeof(m.mtext), -4, IPC_NOWAIT) != -1 ||
	    errno != ENOMSG) e(29);
	if (rcv(id, &m, sizeof(m.mtext), LONG_MIN, 0) != 1 || m.mtype != 5)
		e(30);

	/* Too long: E2BIG and the message stays, or MSG_NOERROR cuts it. */
	if (snd(id, 9, "hello", 0) != 0) e(31);
	if (rcv(id, &m, 2, 0, IPC_NOWAIT) != -1 || errno != E2BIG) e(32);
	if (rcv(id, &m, 2, 0, MSG_NOERROR) != 2) e(33);
	if (m.mtype != 9 || strcmp(m.mtext, "he") != 0) e(34);
	if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != -1 ||
	    errno != ENOMSG) e(35);

	/* An empty message. */
	if (snd(id, 1, "", 0) != 0) e(36);
	if (rcv(id, &m, sizeof(m.mtext), 0, 0) != 0 || m.mtype != 1) e(37);

	/* Bad arguments. */
	if (snd(id, 0, "x", 0) != -1 || errno != EINVAL) e(38);
	if (snd(id, -1, "x", 0) != -1 || errno != EINVAL) e(39);
	if (msgsnd(id, &m, ds.msg_qbytes + 1, 0) != -1 || errno != EINVAL)
		e(40);
	if (msgsnd(id, NULL, 1, 0) != -1 || errno != EFAULT) e(41);
	/* The same slot with another sequence number: no such queue. */
	if (snd(id ^ (1 << 16), 1, "x", 0) != -1 || errno != EINVAL) e(42);
	if (snd(-1, 1, "x", 0) != -1 || errno != EINVAL) e(43);
	if (rcv(-1, &m, sizeof(m.mtext), 0, 0) != -1 || errno != EINVAL)
		e(44);
	if (msgctl(id, 12345, &ds) != -1 || errno != EINVAL) e(45);
	if (msgctl(id, IPC_STAT, NULL) != -1 || errno != EFAULT) e(46);
	/* A bad receive buffer: the message stays. */
	if (snd(id, 1, "x", 0) != 0) e(47);
	if (msgrcv(id, NULL, 8, 0, 0) != -1 || errno != EFAULT) e(48);
	if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 1) e(49);

	rmq(id);
	if (msgctl(id, IPC_STAT, &ds) != -1 || errno != EINVAL) e(50);
	if (snd(id, 1, "x", 0) != -1 || errno != EINVAL) e(51);
}

static void
test_keys(void)
{
	key_t key;
	int id, id2;

	subtest = 2;
	key = (key_t)(0x19200000 + getpid());
	(void)msgctl(msgget(key, 0), IPC_RMID, NULL);	/* left over */

	if (msgget(key, 0600) != -1 || errno != ENOENT) e(1);
	if ((id = msgget(key, IPC_CREAT | 0600)) < 0) e(2);
	if (msgget(key, IPC_CREAT | 0600) != id) e(3);
	if (msgget(key, 0) != id) e(4);
	if (msgget(key, IPC_CREAT | IPC_EXCL | 0600) != -1 || errno != EEXIST)
		e(5);
	/* IPC_PRIVATE always makes a new queue. */
	if ((id2 = msgget(IPC_PRIVATE, 0600)) < 0) e(6);
	if (id2 == id) e(7);
	rmq(id2);

	rmq(id);
	if (msgget(key, 0) != -1 || errno != ENOENT) e(8);
	if ((id2 = msgget(key, IPC_CREAT | 0600)) < 0) e(9);
	if (id2 == id) e(10);				/* a new id */
	if (snd(id, 1, "x", IPC_NOWAIT) != -1 || errno != EINVAL) e(11);
	rmq(id2);
}

static void
test_block(void)
{
	struct msqid_ds ds;
	struct mbuf m;
	pid_t pid;
	int id, n;

	subtest = 3;
	id = newq();

	/* A full queue: the sender blocks until a receive makes room. */
	if (msgctl(id, IPC_STAT, &ds) != 0) e(1);
	ds.msg_qbytes = 8;
	if (msgctl(id, IPC_SET, &ds) != 0) e(2);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(3);
	if (ds.msg_qbytes != 8) e(4);
	for (n = 0; snd(id, 1, "abcd", IPC_NOWAIT) == 0; n++)
		;
	if (errno != EAGAIN || n != 2) e(5);

	if ((pid = fork()) == -1) e(6);
	if (pid == 0) {
		if (snd(id, 2, "wxyz", 0) != 0) _exit(1);
		_exit(0);
	}
	usleep(DELAY);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(7);
	if (ds.msg_qnum != 2) e(8);			/* still blocked */
	if (rcv(id, &m, sizeof(m.mtext), 0, 0) != 4) e(9);
	reap(pid, 10);
	if (rcv(id, &m, sizeof(m.mtext), 2, IPC_NOWAIT) != 4 ||
	    strcmp(m.mtext, "wxyz") != 0) e(12);
	if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 4) e(13);

	/* Raising msg_qbytes lets a blocked sender go on too. */
	if (snd(id, 1, "abcd", 0) != 0) e(14);
	if (snd(id, 1, "abcd", 0) != 0) e(15);
	if ((pid = fork()) == -1) e(16);
	if (pid == 0) {
		if (snd(id, 3, "efgh", 0) != 0) _exit(1);
		_exit(0);
	}
	usleep(DELAY);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(17);
	if (ds.msg_qnum != 2) e(18);
	ds.msg_qbytes = 12;
	if (geteuid() == 0) {
		if (msgctl(id, IPC_SET, &ds) != 0) e(19);
	} else {
		/* Only root may raise it: drain one instead. */
		if (rcv(id, &m, sizeof(m.mtext), 0, 0) != 4) e(20);
	}
	reap(pid, 21);
	if (rcv(id, &m, sizeof(m.mtext), 3, IPC_NOWAIT) != 4) e(23);
	while (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) >= 0)
		;

	/* A receiver waits for its type, not for any message. */
	if ((pid = fork()) == -1) e(24);
	if (pid == 0) {
		if (rcv(id, &m, sizeof(m.mtext), 7, 0) != 3) _exit(1);
		if (m.mtype != 7 || strcmp(m.mtext, "sev") != 0) _exit(2);
		_exit(0);
	}
	usleep(DELAY);
	if (snd(id, 6, "six", 0) != 0) e(25);
	usleep(DELAY);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(26);
	if (ds.msg_qnum != 1) e(27);		/* type 6 is not taken */
	if (snd(id, 7, "sev", 0) != 0) e(28);
	reap(pid, 29);
	if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 3 ||
	    m.mtype != 6) e(31);

	/* A message too long for a blocked receiver: E2BIG for it. */
	if ((pid = fork()) == -1) e(32);
	if (pid == 0) {
		if (rcv(id, &m, 2, 0, 0) != -1 || errno != E2BIG) _exit(1);
		_exit(0);
	}
	usleep(DELAY);
	if (snd(id, 1, "long", 0) != 0) e(33);
	reap(pid, 34);
	if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 4) e(36);

	/* Shrinking msg_qbytes below a blocked sender's message fails the
	 * send, which could otherwise never fit, even in an empty queue. */
	while (snd(id, 1, "abcd", IPC_NOWAIT) == 0)
		;
	if (errno != EAGAIN) e(37);
	if ((pid = fork()) == -1) e(38);
	if (pid == 0) {
		if (snd(id, 4, "wxyz", 0) != -1 || errno != EINVAL) _exit(1);
		_exit(0);
	}
	usleep(DELAY);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(39);
	ds.msg_qbytes = 2;
	if (msgctl(id, IPC_SET, &ds) != 0) e(40);
	reap(pid, 41);

	rmq(id);
}

static void
on_alarm(int sig)
{

	(void)sig;
}

static void
test_cancel(void)
{
	struct msqid_ds ds;
	struct sigaction sa;
	struct mbuf m;
	pid_t pid;
	int id, i;

	subtest = 4;
	id = newq();

	/* Removed under a blocked receiver and a blocked sender. */
	if ((pid = fork()) == -1) e(1);
	if (pid == 0) {
		if (rcv(id, &m, sizeof(m.mtext), 0, 0) != -1 || errno != EIDRM)
			_exit(1);
		_exit(0);
	}
	usleep(DELAY);
	rmq(id);
	reap(pid, 2);

	id = newq();
	while (snd(id, 1, "abcdefgh", IPC_NOWAIT) == 0)
		;
	if (errno != EAGAIN) e(4);
	if ((pid = fork()) == -1) e(5);
	if (pid == 0) {
		if (snd(id, 1, "x", 0) != -1 || errno != EIDRM) _exit(1);
		_exit(0);
	}
	usleep(DELAY);
	rmq(id);
	reap(pid, 6);

	/* A signal: EINTR, even with SA_RESTART. */
	id = newq();
	if ((pid = fork()) == -1) e(8);
	if (pid == 0) {
		memset(&sa, 0, sizeof(sa));
		sa.sa_handler = on_alarm;
		sa.sa_flags = SA_RESTART;
		if (sigaction(SIGALRM, &sa, NULL) != 0) _exit(1);
		alarm(1);
		if (rcv(id, &m, sizeof(m.mtext), 0, 0) != -1 || errno != EINTR)
			_exit(2);
		_exit(0);
	}
	reap(pid, 9);

	/* A killed receiver takes nothing: the message is still there. */
	if ((pid = fork()) == -1) e(11);
	if (pid == 0) {
		(void)rcv(id, &m, sizeof(m.mtext), 0, 0);
		_exit(0);
	}
	usleep(DELAY);
	if (kill(pid, SIGKILL) != 0) e(12);
	if (waitpid(pid, NULL, 0) != pid) e(13);
	if (snd(id, 4, "four", 0) != 0) e(14);
	if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 4 ||
	    m.mtype != 4) e(15);

	/* The same, killed at all sorts of moments.  PM tells the parent of
	 * the exit before it tells the IPC server, so a send right after
	 * waitpid() must not complete the receive of the dead child. */
	for (i = 0; i < 200; i++) {
		if ((pid = fork()) == -1) e(16);
		if (pid == 0) {
			(void)rcv(id, &m, sizeof(m.mtext), 0, 0);
			_exit(0);
		}
		if (i % 4 != 0)
			usleep((i % 4) * 500);
		if (kill(pid, SIGKILL) != 0) e(17);
		if (waitpid(pid, NULL, 0) != pid) e(18);
		if (snd(id, 5, "five", 0) != 0) e(19);
		if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 4 ||
		    m.mtype != 5) {
			e(20);
			break;
		}
	}

	/* And a killed sender adds nothing, even when room is made as soon
	 * as waitpid() returns. */
	if (snd(id, 1, "full", 0) != 0) e(21);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(22);
	ds.msg_qbytes = 4;
	if (msgctl(id, IPC_SET, &ds) != 0) e(23);
	for (i = 0; i < 200; i++) {
		if ((pid = fork()) == -1) e(24);
		if (pid == 0) {
			(void)snd(id, 6, "six!", 0);
			_exit(0);
		}
		if (i % 4 != 0)
			usleep((i % 4) * 500);
		if (kill(pid, SIGKILL) != 0) e(25);
		if (waitpid(pid, NULL, 0) != pid) e(26);
		if (rcv(id, &m, sizeof(m.mtext), 1, IPC_NOWAIT) != 4) e(27);
		if (rcv(id, &m, sizeof(m.mtext), 6, IPC_NOWAIT) != -1 ||
		    errno != ENOMSG) {
			e(28);
			break;
		}
		if (snd(id, 1, "full", 0) != 0) e(29);
	}
	rmq(id);
}

static void
test_perm(void)
{
	struct msqid_ds ds;
	struct mbuf m;
	pid_t pid;
	int id, id2, id3;

	subtest = 5;
	if (geteuid() != 0)
		return;				/* needs root */

	id = newq();				/* 0600, owned by root */
	if ((id2 = msgget(IPC_PRIVATE, 0622)) < 0) e(1);
	if (snd(id, 1, "x", 0) != 0) e(2);
	if (snd(id2, 1, "y", 0) != 0) e(3);

	if ((pid = fork()) == -1) e(4);
	if (pid == 0) {
		if (setgid(1234) != 0 || setuid(1234) != 0) _exit(1);
		if (snd(id, 1, "x", IPC_NOWAIT) != -1 || errno != EACCES)
			_exit(2);
		if (rcv(id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != -1 ||
		    errno != EACCES) _exit(3);
		if (msgctl(id, IPC_STAT, &ds) != -1 || errno != EACCES)
			_exit(4);
		if (msgctl(id, IPC_RMID, NULL) != -1 || errno != EPERM)
			_exit(5);
		memset(&ds, 0, sizeof(ds));
		ds.msg_qbytes = 8;
		if (msgctl(id, IPC_SET, &ds) != -1 || errno != EPERM)
			_exit(6);
		/* 0622: others may write, not read. */
		if (snd(id2, 1, "z", IPC_NOWAIT) != 0) _exit(7);
		if (rcv(id2, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != -1 ||
		    errno != EACCES) _exit(8);
		if (msgctl(id2, IPC_STAT, &ds) != -1 || errno != EACCES)
			_exit(9);
		_exit(0);
	}
	reap(pid, 5);
	if (msgctl(id2, IPC_STAT, &ds) != 0) e(7);
	if (ds.msg_qnum != 2) e(8);

	/* 0640, and a caller in the queue's group: it may read, not write. */
	if ((id3 = msgget(IPC_PRIVATE, 0640)) < 0) e(30);
	if (snd(id3, 1, "g", 0) != 0) e(31);
	if ((pid = fork()) == -1) e(32);
	if (pid == 0) {
		if (setgid(getegid()) != 0 || setuid(1234) != 0) _exit(1);
		if (snd(id3, 1, "h", IPC_NOWAIT) != -1 || errno != EACCES)
			_exit(2);
		if (msgctl(id3, IPC_STAT, &ds) != 0) _exit(3);
		if (rcv(id3, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 1)
			_exit(4);
		_exit(0);
	}
	reap(pid, 33);
	rmq(id3);

	/* Give the queue away: the new owner may lower msg_qbytes, not raise
	 * it; root may raise it, but no further than the system's limit. */
	if (msgctl(id, IPC_STAT, &ds) != 0) e(9);
	ds.msg_perm.uid = 1234;
	ds.msg_qbytes = 16;
	if (msgctl(id, IPC_SET, &ds) != 0) e(10);
	if ((pid = fork()) == -1) e(11);
	if (pid == 0) {
		if (setgid(1234) != 0 || setuid(1234) != 0) _exit(1);
		if (msgctl(id, IPC_STAT, &ds) != 0) _exit(2);
		if (ds.msg_qbytes != 16 || ds.msg_perm.uid != 1234) _exit(3);
		ds.msg_qbytes = 32;
		if (msgctl(id, IPC_SET, &ds) != -1 || errno != EPERM) _exit(4);
		ds.msg_qbytes = 8;
		if (msgctl(id, IPC_SET, &ds) != 0) _exit(5);
		ds.msg_qbytes = 0;
		if (msgctl(id, IPC_SET, &ds) != -1 || errno != EINVAL) _exit(6);
		_exit(0);
	}
	reap(pid, 12);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(14);
	if (ds.msg_qbytes != 8) e(15);
	ds.msg_qbytes = INT_MAX;
	if (msgctl(id, IPC_SET, &ds) != 0) e(16);
	if (msgctl(id, IPC_STAT, &ds) != 0) e(17);
	if (ds.msg_qbytes <= 8 || ds.msg_qbytes >= INT_MAX) e(18);

	/* The owner, even if not the creator, may remove it. */
	if ((pid = fork()) == -1) e(19);
	if (pid == 0) {
		if (setgid(1234) != 0 || setuid(1234) != 0) _exit(1);
		if (msgctl(id, IPC_RMID, NULL) != 0) _exit(2);
		_exit(0);
	}
	reap(pid, 20);
	if (msgctl(id, IPC_STAT, &ds) != -1 || errno != EINVAL) e(22);
	rmq(id2);
}

static void
test_count(void)
{
	struct msqid_ds ds;
	struct mbuf m;
	int id, n;

	subtest = 6;
	id = newq();
	if (msgctl(id, IPC_STAT, &ds) != 0) e(1);
	ds.msg_qbytes = 4;
	if (msgctl(id, IPC_SET, &ds) != 0) e(2);
	for (n = 0; n < 10 && snd(id, 1, "", IPC_NOWAIT) == 0; n++)
		;
	if (n != 4 || errno != EAGAIN) e(3);
	if (rcv(id, &m, sizeof(m.mtext), 0, 0) != 0) e(4);
	if (snd(id, 1, "", IPC_NOWAIT) != 0) e(5);
	rmq(id);
}

static void
test_sysctl(void)
{
	struct msg_sysctl_info *info;
	struct msginfo mi;
	size_t len;
	int mib[4], val, id, i, found;

	subtest = 7;
	len = sizeof(val);
	if (sysctlbyname("kern.ipc.sysvmsg", &val, &len, NULL, 0) != 0) e(1);
	if (val != 1) e(2);

	id = newq();
	if (snd(id, 1, "abc", 0) != 0) e(3);

	mib[0] = CTL_KERN;
	mib[1] = KERN_SYSVIPC;
	mib[2] = KERN_SYSVIPC_INFO;
	mib[3] = KERN_SYSVIPC_MSG_INFO;
	len = sizeof(mi);
	if (sysctl(mib, 4, &mi, &len, NULL, 0) != 0) e(4);
	if (mi.msgmni <= 0 || mi.msgmax <= 0 || mi.msgmnb <= 0) e(5);

	len = 0;
	if (sysctl(mib, 4, NULL, &len, NULL, 0) != 0) e(6);
	if (len != sizeof(*info) + (mi.msgmni - 1) * sizeof(info->msgids[0]))
		e(7);
	if ((info = malloc(len)) == NULL) e(8);
	if (sysctl(mib, 4, info, &len, NULL, 0) != 0) e(9);
	found = 0;
	for (i = 0; i < info->msginfo.msgmni; i++)
		if (info->msgids[i].msg_qbytes != 0 &&
		    IXSEQ_TO_IPCID(i, info->msgids[i].msg_perm) == id) {
			found++;
			if (info->msgids[i].msg_qnum != 1 ||
			    info->msgids[i]._msg_cbytes != 3) e(10);
			if (info->msgids[i].msg_lspid != getpid()) e(11);
		}
	if (found != 1) e(12);
	free(info);
	rmq(id);
}

static int cancel_id;

static void *
receiver(void *arg)
{
	struct mbuf m;

	(void)arg;
	(void)msgrcv(cancel_id, &m, sizeof(m.mtext), 0, 0);
	return NULL;				/* not reached */
}

static void *
sender(void *arg)
{

	(void)arg;
	(void)snd(cancel_id, 2, "abcd", 0);
	return NULL;				/* not reached */
}

static void
test_pthread_cancel(void)
{
	struct msqid_ds ds;
	pthread_t t;
	void *ret;
	struct mbuf m;

	subtest = 8;
	cancel_id = newq();
	if (pthread_create(&t, NULL, receiver, NULL) != 0) e(1);
	usleep(DELAY);
	alarm(20);			/* a hang fails the test */
	if (pthread_cancel(t) != 0) e(2);
	if (pthread_join(t, &ret) != 0) e(3);
	alarm(0);
	if (ret != PTHREAD_CANCELED) e(4);
	/* The cancelled receive took nothing. */
	if (snd(cancel_id, 1, "x", 0) != 0) e(5);
	if (rcv(cancel_id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 1) e(6);

	/* And a send blocked on a full queue: the message is not sent. */
	if (msgctl(cancel_id, IPC_STAT, &ds) != 0) e(7);
	ds.msg_qbytes = 4;
	if (msgctl(cancel_id, IPC_SET, &ds) != 0) e(8);
	if (snd(cancel_id, 1, "abcd", 0) != 0) e(9);
	if (pthread_create(&t, NULL, sender, NULL) != 0) e(10);
	usleep(DELAY);
	alarm(20);
	if (pthread_cancel(t) != 0) e(11);
	if (pthread_join(t, &ret) != 0) e(12);
	alarm(0);
	if (ret != PTHREAD_CANCELED) e(13);
	if (rcv(cancel_id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != 4 ||
	    m.mtype != 1) e(14);
	if (rcv(cancel_id, &m, sizeof(m.mtext), 0, IPC_NOWAIT) != -1 ||
	    errno != ENOMSG) e(15);
	rmq(cancel_id);
}

int
main(int argc, char **argv)
{

	start(192);
	test_basic();
	test_keys();
	test_block();
	test_cancel();
	test_perm();
	test_count();
	test_sysctl();
	test_pthread_cancel();
	quit();
	return 0;
}
