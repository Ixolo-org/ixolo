/*
 * test181: static position-independent executables (static PIE).
 *
 * This program is linked with -static -pie (see the Makefile): it has no
 * interpreter, it is linked at address 0, and it carries its own relocations.
 * VFS loads such a program at a random base, and crt0 applies the
 * relocations before anything else runs.  The test checks, in a child that
 * is this program exec'd again:
 *
 * - the program is really a static PIE (ET_DYN, no PT_INTERP), so that a
 *   build that quietly made it a fixed-position program fails here;
 * - it runs at a base of 4 GB or more, not where it was linked;
 * - pointers in its data were relocated (a pointer to a variable, a table of
 *   function pointers);
 * - dl_iterate_phdr() reports the bias it runs at: where its ELF header is
 *   less where it was linked to be;
 * - its thread-local variable holds its initial value (libc set up TLS:
 *   a static PIE has a _DYNAMIC, and libc must not take it for a dynamic
 *   program, whose TLS ld.elf_so sets up);
 * - its constructor ran, and malloc() works;
 *
 * and, in the parent, that ROUNDS execs did not all get the same base.
 */
#include <sys/exec_elf.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <limits.h>
#include <link_elf.h>
#include <stdint.h>
#include <unistd.h>

#include "common.h"

#define ROUNDS		8
#define PIE_MIN_BASE	((uintptr_t) 0x100000000UL)	/* 4 GB */

int max_error = 4;

/* The ELF header, at the start of the first segment: the load base. */
extern const char __ehdr_start[];

static int constructed;
static int target;
static int *target_ptr = &target;
static __thread int tls_var = 42;

static int one(void) { return 1; }
static int two(void) { return 2; }
static int (*const table[])(void) = { one, two };

__attribute__((constructor)) static void
construct(void)
{
	constructed = 1;
}

static int
phdr_cb(struct dl_phdr_info *info, size_t size, void *arg)
{
	*(uintptr_t *) arg = (uintptr_t) info->dlpi_addr;
	return 1;	/* the program is first; stop there */
}

/*
 * Is the executable at 'path' a static PIE?  If so, store in 'linkp' the
 * address its ELF header was linked at (the segment at file offset 0).
 */
static int
is_static_pie(const char *path, uintptr_t *linkp)
{
	Elf_Ehdr eh;
	Elf_Phdr ph;
	int fd, i, ok;

	*linkp = (uintptr_t) -1;
	if ((fd = open(path, O_RDONLY)) < 0)
		return 0;
	ok = (read(fd, &eh, sizeof(eh)) == sizeof(eh) && eh.e_type == ET_DYN);
	for (i = 0; ok && i < eh.e_phnum; i++) {
		if (pread(fd, &ph, sizeof(ph),
		    (off_t) (eh.e_phoff + i * sizeof(ph))) != sizeof(ph) ||
		    ph.p_type == PT_INTERP)
			ok = 0;
		else if (ph.p_type == PT_LOAD && ph.p_offset == 0)
			*linkp = ph.p_vaddr;
	}
	close(fd);
	return ok && *linkp != (uintptr_t) -1;
}

/*
 * The checks that need the program running: print the base, or "error N"
 * on the first failed check.  Exit 0 either way; a crash is a failure too.
 */
static int
child(const char *path)
{
	uintptr_t base = (uintptr_t) __ehdr_start, link, dl_base = 0;
	char buf[64];
	void *p, *q;
	int n, err = 0;

	if (!is_static_pie(path, &link))
		err = 1;
	else if (base < PIE_MIN_BASE)
		err = 2;
	else if (target_ptr != &target || table[0]() != 1 || table[1]() != 2)
		err = 3;
	else if (dl_iterate_phdr(phdr_cb, &dl_base) != 1 ||
	    dl_base == 0 || dl_base != base - link)
		err = 4;
	else if (tls_var != 42 || (tls_var = 43, tls_var != 43))
		err = 5;
	else if (!constructed)
		err = 6;
	else if ((p = malloc(100)) == NULL || (q = malloc(1 << 20)) == NULL)
		err = 7;
	else {
		memset(p, 1, 100);
		memset(q, 1, 1 << 20);
		free(p);
		free(q);
	}

	if (err != 0)
		n = snprintf(buf, sizeof(buf), "error %d\n", err);
	else
		n = snprintf(buf, sizeof(buf), "%lx\n", (unsigned long) base);
	return (write(STDOUT_FILENO, buf, n) == n) ? 0 : 1;
}

int
main(int argc, char **argv)
{
	char path[PATH_MAX], buf[64];
	unsigned long bases[ROUNDS];
	int r, i, fds[2], status, distinct;
	ssize_t n;
	pid_t pid;

	if (argc == 3 && strcmp(argv[1], "child") == 0)
		_exit(child(argv[2]));

	/* start() changes directory; exec ourselves by an absolute path. */
	if (argv[0][0] == '/') {
		if (strlcpy(path, argv[0], sizeof(path)) >= sizeof(path))
			path[0] = '\0';
	} else if (getcwd(path, sizeof(path)) == NULL ||
	    strlcat(path, "/", sizeof(path)) >= sizeof(path) ||
	    strlcat(path, argv[0], sizeof(path)) >= sizeof(path))
		path[0] = '\0';

	start(181);
	if (path[0] == '\0') {
		e(1);
		quit();
	}

	for (r = 0; r < ROUNDS; r++) {
		if (pipe(fds) != 0) {
			e(2);
			break;
		}
		if ((pid = fork()) == -1) {
			e(3);
			break;
		}
		if (pid == 0) {
			close(fds[0]);
			if (dup2(fds[1], STDOUT_FILENO) == -1)
				_exit(1);
			execl(path, path, "child", path, (char *) NULL);
			_exit(1);
		}
		close(fds[1]);
		n = read(fds[0], buf, sizeof(buf) - 1);
		close(fds[0]);
		if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
		    WEXITSTATUS(status) != 0 || n <= 0) {
			/* Crashed or could not report: a startup failure. */
			printf("round %d: status 0x%x\n", r, status);
			e(4);
			break;
		}
		buf[n] = '\0';
		if (strncmp(buf, "error ", 6) == 0) {
			printf("round %d: child check %s", r, buf + 6);
			e(5);
			break;
		}
		bases[r] = strtoul(buf, NULL, 16);
	}

	/* Each exec draws a base from 2^28 pages: some must differ. */
	if (r == ROUNDS) {
		distinct = 0;
		for (r = 0; r < ROUNDS; r++) {
			for (i = 0; i < r; i++)
				if (bases[i] == bases[r])
					break;
			if (i == r)
				distinct++;
		}
		if (distinct < 2)
			e(6);
	}

	quit();
	return 0;
}
