/*
 * test181: static position-independent executables (static PIE).
 *
 * This program is linked with -static -pie --image-base=0 (see the Makefile):
 * it has no interpreter, it is linked at address 0, and it carries its own
 * relative relocations.  VFS loads such a program at a random base, and crt0
 * applies the relocations before anything else runs.  The test checks, in a
 * child that is this program exec'd again:
 *
 * - the program is really a static PIE (ET_DYN, no PT_INTERP, no DT_NEEDED,
 *   no DT_JMPREL/DT_REL, linked at 0), so that a build that quietly pulled in
 *   a shared library or made it fixed-position fails here;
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
 * and, in the parent:
 * - ROUNDS execs did not all get the same base;
 * - a static PIE whose PT_PHDR is not at index 0 and whose .rela.dyn carries
 *   an R_X86_64_NONE entry still starts and relocates properly;
 * - PT_GNU_RELRO is protected read-only after startup (writing to table[] faults
 *   with SIGSEGV);
 * - .rodata lives in a separate non-executable segment (calling into .rodata
 *   faults with SIGSEGV);
 * - the protection checks (RELRO, .rodata not executable, text and .rodata
 *   not writable) hold on both of VFS's exec paths: the test's own copy, run
 *   from the harness's RAM disk, is read into memory that libexec
 *   preallocates, and the installed copy in TESTS_INSTALLED, on another file
 *   system (the CD), is mapped from the file;
 * - malformed static PIEs (non-power-of-two p_align, p_align > 2 MB,
 *   PT_DYNAMIC without PT_PHDR, >1 TB span, >128 TB span, p_filesz > p_memsz,
 *   unmapped PT_PHDR, or high-bit p_offset) are rejected with ENOEXEC.
 */
#include <sys/exec_elf.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <limits.h>
#include <link_elf.h>
#include <signal.h>
#include <stdint.h>
#include <unistd.h>

#include "common.h"

#define ROUNDS		8
#define TESTS_INSTALLED	"/usr/tests/minix-posix/test181"
#define PIE_MIN_BASE	((uintptr_t) 0x100000000UL)	/* 4 GB */

int max_error = 4;

/* The ELF header, at the start of the first segment: the load base. */
extern const char __ehdr_start[];

static int constructed;
static int target;
static int *target_ptr = &target;
static int *unused_reloc __attribute__((__used__)) = &target;
static __thread int tls_var = 42;

static int one(void) { return 1; }
static int two(void) { return 2; }
static int (*const table[])(void) = { one, two };
static const unsigned char rodata_ret[] __attribute__((__aligned__(16))) = {
	0xc3	/* retq */
};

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
	Elf_Dyn dyn;
	off_t dyn_off = 0, dyn_sz = 0, off;
	int fd, i, ok, has_dyn = 0;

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
		else if (ph.p_type == PT_DYNAMIC) {
			has_dyn = 1;
			dyn_off = (off_t) ph.p_offset;
			dyn_sz = (off_t) ph.p_filesz;
		}
	}
	if (ok && has_dyn) {
		for (off = 0; off + (off_t) sizeof(dyn) <= dyn_sz;
		    off += (off_t) sizeof(dyn)) {
			if (pread(fd, &dyn, sizeof(dyn), dyn_off + off) !=
			    sizeof(dyn)) {
				ok = 0;
				break;
			}
			if (dyn.d_tag == DT_NULL)
				break;
			if (dyn.d_tag == DT_NEEDED || dyn.d_tag == DT_JMPREL ||
			    dyn.d_tag == DT_REL) {
				ok = 0;
				break;
			}
		}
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

	if (!is_static_pie(path, &link) || link != 0)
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

static int
run_pie_child(const char *bin, unsigned long *basep, int err_base)
{
	char buf[64];
	int fds[2], status;
	ssize_t n;
	pid_t pid;

	if (pipe(fds) != 0) {
		e(err_base);
		return 0;
	}
	if ((pid = fork()) == -1) {
		close(fds[0]);
		close(fds[1]);
		e(err_base + 1);
		return 0;
	}
	if (pid == 0) {
		close(fds[0]);
		if (dup2(fds[1], STDOUT_FILENO) == -1)
			_exit(1);
		execl(bin, bin, "child", bin, (char *) NULL);
		_exit(1);
	}
	close(fds[1]);
	n = read(fds[0], buf, sizeof(buf) - 1);
	close(fds[0]);
	if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
	    WEXITSTATUS(status) != 0 || n <= 0) {
		/* Crashed or could not report: a startup failure. */
		printf("%s: status 0x%x\n", bin, status);
		e(err_base + 2);
		return 0;
	}
	buf[n] = '\0';
	if (strncmp(buf, "error ", 6) == 0) {
		printf("%s: child check %s", bin, buf + 6);
		e(err_base + 3);
		return 0;
	}
	*basep = strtoul(buf, NULL, 16);
	return 1;
}

static int
copy_executable(const char *src, const char *dst)
{
	char buf[4096];
	int in, out;
	ssize_t nr, nw, off;

	if ((in = open(src, O_RDONLY)) < 0)
		return 0;
	if ((out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0755)) < 0) {
		close(in);
		return 0;
	}
	while ((nr = read(in, buf, sizeof(buf))) > 0) {
		off = 0;
		while (off < nr) {
			nw = write(out, buf + off, (size_t) (nr - off));
			if (nw <= 0) {
				close(in);
				close(out);
				unlink(dst);
				return 0;
			}
			off += nw;
		}
	}
	close(in);
	if (nr < 0 || close(out) != 0) {
		unlink(dst);
		return 0;
	}
	return 1;
}

/* Exit status of a bad image that was not refused and ran. */
#define NOT_REFUSED	99

static int
expect_enoexec(const char *bin)
{
	pid_t pid;
	int status;

	if ((pid = fork()) == -1)
		return 0;
	if (pid == 0) {
		/* A bad image that runs anyway exits NOT_REFUSED. */
		execl(bin, bin, "notrefused", (char *) NULL);
		_exit(errno == ENOEXEC ? 0 : 1);
	}
	return waitpid(pid, &status, 0) == pid &&
	    WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int
vaddr_to_off(const Elf_Phdr *phs, int phnum, Elf_Addr vaddr, off_t *offp)
{
	int i;

	for (i = 0; i < phnum; i++) {
		if (phs[i].p_type != PT_LOAD)
			continue;
		if (vaddr >= phs[i].p_vaddr &&
		    vaddr - phs[i].p_vaddr < phs[i].p_filesz) {
			*offp = (off_t) (phs[i].p_offset +
			    (vaddr - phs[i].p_vaddr));
			return 1;
		}
	}
	return 0;
}

/*
 * Build a copy where PT_PHDR is moved to phdr[1] (behind PT_NOTE) and one
 * unused R_X86_64_RELATIVE slot is turned into R_X86_64_NONE, then run it.
 */
static int
test_reordered_phdr_and_none_reloc(const char *src, uintptr_t link)
{
	const char *dst = "./t181_alt";
	Elf_Ehdr eh;
	Elf_Phdr phs[32], tmp;
	Elf_Dyn dyn;
	Elf_Rela rela;
	Elf_Addr rela_va = 0, relasz = 0, target_off;
	off_t dyn_off, rela_off, off;
	unsigned long alt_base = 0;
	int fd, i, phdr_idx = -1, note_idx = -1, dyn_idx = -1, patched = 0;

	if (!copy_executable(src, dst))
		return 0;
	if ((fd = open(dst, O_RDWR)) < 0) {
		unlink(dst);
		return 0;
	}
	if (read(fd, &eh, sizeof(eh)) != sizeof(eh) ||
	    eh.e_phentsize != sizeof(Elf_Phdr) || eh.e_phnum > 32 ||
	    pread(fd, phs, (size_t) eh.e_phnum * sizeof(Elf_Phdr),
	    (off_t) eh.e_phoff) != (ssize_t) (eh.e_phnum * sizeof(Elf_Phdr))) {
		close(fd);
		unlink(dst);
		return 0;
	}
	for (i = 0; i < eh.e_phnum; i++) {
		if (phs[i].p_type == PT_PHDR && phdr_idx < 0)
			phdr_idx = i;
		else if (phs[i].p_type == PT_NOTE && note_idx < 0)
			note_idx = i;
		else if (phs[i].p_type == PT_DYNAMIC && dyn_idx < 0)
			dyn_idx = i;
	}
	if (phdr_idx != 0 || note_idx <= 0 || dyn_idx < 0) {
		close(fd);
		unlink(dst);
		return 0;
	}

	dyn_off = (off_t) phs[dyn_idx].p_offset;
	for (off = 0; off + (off_t) sizeof(dyn) <= (off_t) phs[dyn_idx].p_filesz;
	    off += (off_t) sizeof(dyn)) {
		if (pread(fd, &dyn, sizeof(dyn), dyn_off + off) != sizeof(dyn))
			break;
		if (dyn.d_tag == DT_NULL)
			break;
		if (dyn.d_tag == DT_RELA)
			rela_va = dyn.d_un.d_ptr;
		else if (dyn.d_tag == DT_RELASZ)
			relasz = dyn.d_un.d_val;
	}
	if (rela_va == 0 || relasz == 0 ||
	    !vaddr_to_off(phs, eh.e_phnum, rela_va, &rela_off)) {
		close(fd);
		unlink(dst);
		return 0;
	}

	target_off = (Elf_Addr) ((uintptr_t) &unused_reloc -
	    (uintptr_t) __ehdr_start + link);
	for (off = 0; off + (off_t) sizeof(rela) <= (off_t) relasz;
	    off += (off_t) sizeof(rela)) {
		if (pread(fd, &rela, sizeof(rela), rela_off + off) !=
		    sizeof(rela))
			break;
		if (rela.r_offset == target_off &&
		    ELF_R_TYPE(rela.r_info) == R_X86_64_RELATIVE) {
			rela.r_info = 0;	/* R_X86_64_NONE */
			if (pwrite(fd, &rela, sizeof(rela), rela_off + off) ==
			    sizeof(rela))
				patched = 1;
			break;
		}
	}

	tmp = phs[note_idx];
	memmove(&phs[1], &phs[0], (size_t) note_idx * sizeof(phs[0]));
	phs[0] = tmp;

	if (!patched ||
	    pwrite(fd, phs, (size_t) eh.e_phnum * sizeof(Elf_Phdr),
	    (off_t) eh.e_phoff) != (ssize_t) (eh.e_phnum * sizeof(Elf_Phdr))) {
		close(fd);
		unlink(dst);
		return 0;
	}
	close(fd);

	i = run_pie_child(dst, &alt_base, 30) && alt_base >= PIE_MIN_BASE;
	unlink(dst);
	return i;
}

enum bad_pie_kind {
	BAD_NOPHDR,
	BAD_ALIGN,
	BAD_MEMSZ,
	BAD_FILESZ_GT_MEMSZ,
	BAD_PHDR_UNMAPPED,
	BAD_OFFSET_HIGHBIT
};

static int
expect_segv(const char *bin, const char *arg)
{
	pid_t pid;
	int status;

	if ((pid = fork()) == -1)
		return 0;
	if (pid == 0) {
		execl(bin, bin, arg, (char *) NULL);
		_exit(1);
	}
	return waitpid(pid, &status, 0) == pid &&
	    WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV;
}

/* Is the installed copy on another device than 'bin', so that VFS loads it
 * by the other exec path?  (Run from where it is installed, the test has
 * nothing more to check.) */
static int
installed_elsewhere(const char *bin)
{
	struct stat st1, st2;
	uintptr_t link;

	return stat(bin, &st1) == 0 && stat(TESTS_INSTALLED, &st2) == 0 &&
	    st1.st_dev != st2.st_dev && is_static_pie(TESTS_INSTALLED, &link);
}

static int
test_bad_pie(const char *src, const char *dst, enum bad_pie_kind kind,
	Elf64_Xword val)
{
	Elf_Ehdr eh;
	Elf_Phdr ph;
	struct stat st;
	int fd, i, found = 0;

	if (!copy_executable(src, dst))
		return 0;
	if ((fd = open(dst, O_RDWR)) < 0) {
		unlink(dst);
		return 0;
	}
	if (read(fd, &eh, sizeof(eh)) == sizeof(eh) &&
	    fstat(fd, &st) == 0) {
		Elf_Word target_type = (kind == BAD_NOPHDR ||
		    kind == BAD_PHDR_UNMAPPED) ? PT_PHDR : PT_LOAD;

		for (i = 0; i < eh.e_phnum; i++) {
			off_t phoff = (off_t) (eh.e_phoff + i * sizeof(ph));

			if (pread(fd, &ph, sizeof(ph), phoff) != sizeof(ph))
				break;
			if (ph.p_type != target_type)
				continue;
			if (kind == BAD_FILESZ_GT_MEMSZ && ph.p_memsz == 0)
				continue;
			switch (kind) {
			case BAD_NOPHDR:
				ph.p_type = PT_NULL;
				break;
			case BAD_ALIGN:
				ph.p_align = val;
				break;
			case BAD_MEMSZ:
				ph.p_memsz = val;
				break;
			case BAD_FILESZ_GT_MEMSZ:
				ph.p_filesz = ph.p_memsz + 0x2000;
				if ((uint64_t) st.st_size <
				    ph.p_offset + ph.p_filesz &&
				    ftruncate(fd, (off_t) (ph.p_offset +
				    ph.p_filesz)) != 0) {
					close(fd);
					unlink(dst);
					return 0;
				}
				break;
			case BAD_PHDR_UNMAPPED:
				ph.p_vaddr = (Elf_Addr) val;
				break;
			case BAD_OFFSET_HIGHBIT:
				ph.p_offset = (Elf64_Off) val;
				break;
			}
			if (pwrite(fd, &ph, sizeof(ph), phoff) == sizeof(ph))
				found = 1;
			break;
		}
	}
	close(fd);

	i = found && expect_enoexec(dst);
	unlink(dst);
	return i;
}

int
main(int argc, char **argv)
{
	char path[PATH_MAX];
	unsigned long bases[ROUNDS], inst_base = 0;
	uintptr_t link = 0;
	int r, i, distinct;

	if (argc == 3 && strcmp(argv[1], "child") == 0)
		_exit(child(argv[2]));
	if (argc == 2 && strcmp(argv[1], "notrefused") == 0)
		_exit(NOT_REFUSED);
	if (argc == 2 && strcmp(argv[1], "relro") == 0) {
		*(volatile uintptr_t *) (uintptr_t) &table[0] = 0;
		_exit(0);
	}
	/* W^X: code and read-only data are not writable, whether the
	 * loader mapped the file or copied it in (a ramdisk, say). */
	if (argc == 2 && strcmp(argv[1], "rodata_ro") == 0) {
		*(volatile unsigned char *) (uintptr_t) rodata_ret = 0x90;
		_exit(0);
	}
	if (argc == 2 && strcmp(argv[1], "text_ro") == 0) {
		*(volatile unsigned char *) (uintptr_t) one = 0xc3;
		_exit(0);
	}
	if (argc == 2 && strcmp(argv[1], "rodata_nx") == 0) {
		void (*volatile fn)(void) =
		    (void (*)(void)) (uintptr_t) rodata_ret;
		fn();
		_exit(0);
	}

	/* start() changes directory; exec ourselves by an absolute path. */
	if (argc > 0 && argv[0] != NULL && argv[0][0] == '/') {
		if (strlcpy(path, argv[0], sizeof(path)) >= sizeof(path))
			path[0] = '\0';
	} else if (argc == 0 || argv[0] == NULL ||
	    getcwd(path, sizeof(path)) == NULL ||
	    strlcat(path, "/", sizeof(path)) >= sizeof(path) ||
	    strlcat(path, argv[0], sizeof(path)) >= sizeof(path))
		path[0] = '\0';

	start(181);
	if (path[0] == '\0' || !is_static_pie(path, &link)) {
		e(1);
		quit();
	}

	for (r = 0; r < ROUNDS; r++) {
		if (!run_pie_child(path, &bases[r], 2))
			break;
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

	if (!test_reordered_phdr_and_none_reloc(path, link))
		e(7);
	if (!test_bad_pie(path, "./t181_align3", BAD_ALIGN, 3))
		e(8);
	if (!test_bad_pie(path, "./t181_align2tb", BAD_ALIGN,
	    (Elf64_Xword) 1 << 41))
		e(9);
	if (!test_bad_pie(path, "./t181_nophdr", BAD_NOPHDR, 0))
		e(10);
	/* Too big for a static PIE (more than 1 TB from its base). */
	if (!test_bad_pie(path, "./t181_span4tb", BAD_MEMSZ,
	    (Elf64_Xword) 4 << 40))
		e(11);
	/* So big (128 TB) it ends past the stack wherever it goes: the
	 * loader must refuse it before it tears down the old image. */
	if (!test_bad_pie(path, "./t181_span128tb", BAD_MEMSZ,
	    (Elf64_Xword) 1 << 47))
		e(12);
	if (!expect_segv(path, "relro"))
		e(13);
	if (!test_bad_pie(path, "./t181_filesz", BAD_FILESZ_GT_MEMSZ, 0))
		e(14);
	if (!test_bad_pie(path, "./t181_unmapped_phdr", BAD_PHDR_UNMAPPED,
	    (Elf64_Xword) 0xdead00000ULL))
		e(15);
	if (!test_bad_pie(path, "./t181_off_hi", BAD_OFFSET_HIGHBIT,
	    (Elf64_Xword) 1 << 63))
		e(16);
	if (!expect_segv(path, "rodata_nx"))
		e(17);
	if (!expect_segv(path, "rodata_ro"))
		e(18);
	if (!expect_segv(path, "text_ro"))
		e(19);
	/* The same, from the installed copy, by the other exec path. */
	if (installed_elsewhere(path)) {
		/* It starts and runs (relocated, TLS, constructors) there:
		 * the faults below are the checks', not a startup crash. */
		if (!run_pie_child(TESTS_INSTALLED, &inst_base, 40) ||
		    inst_base < PIE_MIN_BASE)
			e(44);
		if (!expect_segv(TESTS_INSTALLED, "relro"))
			e(20);
		if (!expect_segv(TESTS_INSTALLED, "rodata_nx"))
			e(21);
		if (!expect_segv(TESTS_INSTALLED, "rodata_ro"))
			e(22);
		if (!expect_segv(TESTS_INSTALLED, "text_ro"))
			e(23);
	}

	quit();
	return 0;
}
