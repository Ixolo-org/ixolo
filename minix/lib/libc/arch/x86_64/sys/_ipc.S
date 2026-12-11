/*
 * x86-64 Minix IPC assembly stubs.
 *
 * Kernel SYSCALL convention (from mpx.S):
 *   %rdi = IPCVEC_UM  (call-type selector for dispatch)
 *   %rax = src_dest   (endpoint)
 *   %rbx = call       (SEND / RECEIVE / SENDREC / NOTIFY / …)
 *   %r10 = msg_ptr    (message pointer)
 *   syscall
 *
 * User-space C calling convention (System V AMD64 ABI):
 *   1st arg → %rdi  (src_dest or dst)
 *   2nd arg → %rsi  (message pointer)
 *   3rd arg → %rdx  (status pointer for SENDREC)
 *
 * %rcx and %r11 are clobbered by SYSCALL/SYSRET; we save them if needed.
 * %rbx is callee-saved; we save/restore it around the syscall.
 */
#include <minix/ipcconst.h>
#include <machine/asm.h>

ENTRY(_ipc_send_intr)
	push	%rbx
	mov	%rdi, %rax		/* rax = dst (src_dest) */
	mov	$SEND, %rbx		/* rbx = call type */
	mov	%rsi, %r10		/* r10 = message pointer */
	mov	$IPCVEC_UM, %rdi	/* rdi = IPC selector */
	syscall
	pop	%rbx
	ret

ENTRY(_ipc_receive_intr)
	push	%rbx
	mov	%rdi, %rax		/* rax = src (src_dest) */
	mov	$RECEIVE, %rbx		/* rbx = call type */
	mov	%rsi, %r10		/* r10 = message pointer */
	mov	$IPCVEC_UM, %rdi	/* rdi = IPC selector */
	syscall
	/* store status (returned in %rbx by kernel) into *status_ptr */
	mov	%rbx, (%rdx)
	pop	%rbx
	ret

ENTRY(_ipc_sendrec_intr)
	push	%rbx
	mov	%rdi, %rax		/* rax = src_dest */
	mov	$SENDREC, %rbx		/* rbx = call type */
	mov	%rsi, %r10		/* r10 = message pointer */
	mov	$IPCVEC_UM, %rdi	/* rdi = IPC selector */
	syscall
	pop	%rbx
	ret

ENTRY(_ipc_notify_intr)
	push	%rbx
	mov	%rdi, %rax		/* rax = dst */
	mov	$NOTIFY, %rbx		/* rbx = call type */
	xor	%r10, %r10		/* no message */
	mov	$IPCVEC_UM, %rdi	/* rdi = IPC selector */
	syscall
	pop	%rbx
	ret

ENTRY(_ipc_sendnb_intr)
	push	%rbx
	mov	%rdi, %rax		/* rax = dst */
	mov	$SENDNB, %rbx		/* rbx = call type */
	mov	%rsi, %r10		/* r10 = message pointer */
	mov	$IPCVEC_UM, %rdi	/* rdi = IPC selector */
	syscall
	pop	%rbx
	ret

ENTRY(_ipc_senda_intr)
	push	%rbx
	mov	%rsi, %rax		/* rax = tabcount (2nd arg) */
	mov	$SENDA, %rbx		/* rbx = call type */
	mov	%rdi, %r10		/* r10 = msgtab pointer (1st arg) */
	mov	$IPCVEC_UM, %rdi	/* rdi = IPC selector */
	syscall
	pop	%rbx
	ret

/*
 * int _ipc_sendrec_cp(endpoint_t src_dest, message *m_ptr,
 *     volatile int *cancelp)
 *
 * SENDREC at a cancellation point (_syscall(), libpthread).  The thread's
 * pending cancellation, '*cancelp', is looked at right before the SYSCALL:
 * the cancellation signal's handler, finding the thread anywhere in
 * [__cp_begin, __cp_end), that is, past that look but before the call, moves
 * it to __cp_cancel, so that a cancellation is either seen here or comes
 * after the call has been made, which the call then returns from (EINTR if
 * it had to wait).  The result is that of SENDREC, or -ECANCELED (NetBSD's
 * 87) when the call was not made.
 */
ENTRY(_ipc_sendrec_cp)
	push	%rbx
	mov	%rdi, %rax		/* rax = src_dest */
	mov	$SENDREC, %rbx		/* rbx = call type */
	mov	%rsi, %r10		/* r10 = message pointer */
	mov	$IPCVEC_UM, %rdi	/* rdi = IPC selector */
	/* Protected: libpthread compares against libc's own addresses. */
	.globl	_C_LABEL(__cp_begin)
	.protected _C_LABEL(__cp_begin)
_C_LABEL(__cp_begin):
	cmpl	$0, (%rdx)
	jne	1f
	syscall
	.globl	_C_LABEL(__cp_end)
	.protected _C_LABEL(__cp_end)
_C_LABEL(__cp_end):
	pop	%rbx
	ret
	.globl	_C_LABEL(__cp_cancel)
	.protected _C_LABEL(__cp_cancel)
_C_LABEL(__cp_cancel):
1:
	mov	$-87, %rax		/* -ECANCELED, checked in syscall.c */
	pop	%rbx
	ret
