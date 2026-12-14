/*
 * MINIX: the Linux-style extended attribute calls of <sys/xattr.h>
 * (setxattr(2) and co.), on top of the BSD ones (extattr_*(2), m_extattr.c),
 * as NetBSD has them, for third-party software that only knows these.
 *
 * A name is "namespace.name": "user.foo" is attribute "foo" in the user
 * namespace, "system.foo" is "foo" in the system namespace, and the
 * "security." and "trusted." ones, which have no BSD namespace of their own,
 * are in the system namespace under their whole name.  listxattr() gives
 * back the names in that form.  Any other name is not supported (ENOTSUP,
 * as Linux has it for an unknown namespace), nor are "system.security.*"
 * and "system.trusted.*", which would be the same attributes as
 * "security.*" and "trusted.*"; a namespace and no name is invalid (EINVAL,
 * as on Linux).
 *
 * setxattr()'s XATTR_CREATE and XATTR_REPLACE go to the file server with
 * the change (the BSD calls have no flags; VFS passes them on), which
 * checks them with it: at once, and without reading the attribute, which
 * may be write-only.
 */
#include <sys/cdefs.h>
#include "namespace.h"
#include <sys/types.h>
#include <sys/extattr.h>
#include <sys/xattr.h>
#include <lib.h>

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* The three ways to name a file. */
enum xtarget { XT_FILE, XT_LINK, XT_FD };

struct xref {
	enum xtarget	how;
	const char	*path;
	int		fd;
};

#define	MATCH(pfx, s)	(strncmp((s), (pfx), sizeof(pfx) - 1) == 0)

/* The BSD namespace and name of an attribute, or -1 (ENOTSUP). */
static int
xname(const char *name, const char **attrname)
{
	int ns;

	if (name == NULL) {
		errno = EFAULT;
		return -1;
	}
	if (MATCH("user.", name)) {
		*attrname = name + sizeof("user.") - 1;
		ns = EXTATTR_NAMESPACE_USER;
	} else if (MATCH("system.", name)) {
		*attrname = name + sizeof("system.") - 1;
		if (MATCH("security.", *attrname) ||
		    MATCH("trusted.", *attrname)) {
			errno = ENOTSUP;
			return -1;
		}
		ns = EXTATTR_NAMESPACE_SYSTEM;
	} else if (MATCH("security.", name) || MATCH("trusted.", name)) {
		*attrname = name;
		ns = EXTATTR_NAMESPACE_SYSTEM;
		if (name[strcspn(name, ".") + 1] == '\0') {
			errno = EINVAL;
			return -1;
		}
		return ns;
	} else {
		errno = ENOTSUP;
		return -1;
	}
	if (**attrname == '\0') {
		errno = EINVAL;
		return -1;
	}
	return ns;
}

static ssize_t
x_get(const struct xref *x, int ns, const char *an, void *v, size_t n)
{

	switch (x->how) {
	case XT_FILE:	return extattr_get_file(x->path, ns, an, v, n);
	case XT_LINK:	return extattr_get_link(x->path, ns, an, v, n);
	default:	return extattr_get_fd(x->fd, ns, an, v, n);
	}
}

/* extattr_set_*(), and the flags, which they do not have. */
static int
x_set(const struct xref *x, int ns, const char *an, const void *v, size_t n,
    int flags)
{
	message m;

	memset(&m, 0, sizeof(m));
	if (x->how == XT_FD) {
		m.m_lc_vfs_extattr_fd.fd = x->fd;
		m.m_lc_vfs_extattr_fd.name = (vir_bytes)__UNCONST(an);
		m.m_lc_vfs_extattr_fd.name_len = strlen(an) + 1;
		m.m_lc_vfs_extattr_fd.data = (vir_bytes)__UNCONST(v);
		m.m_lc_vfs_extattr_fd.data_len = n;
		m.m_lc_vfs_extattr_fd.namespace = ns;
		m.m_lc_vfs_extattr_fd.flags = flags;
		return _syscall(VFS_PROC_NR, VFS_EXTATTR_SET_FD, &m) < 0 ?
		    -1 : 0;
	}
	if (x->path == NULL) {
		errno = EFAULT;
		return -1;
	}
	m.m_lc_vfs_extattr.path = (vir_bytes)__UNCONST(x->path);
	m.m_lc_vfs_extattr.path_len = strlen(x->path) + 1;
	m.m_lc_vfs_extattr.name = (vir_bytes)__UNCONST(an);
	m.m_lc_vfs_extattr.name_len = strlen(an) + 1;
	m.m_lc_vfs_extattr.data = (vir_bytes)__UNCONST(v);
	m.m_lc_vfs_extattr.data_len = n;
	m.m_lc_vfs_extattr.namespace = ns;
	m.m_lc_vfs_extattr.follow = (x->how == XT_FILE);
	m.m_lc_vfs_extattr.flags = flags;
	return _syscall(VFS_PROC_NR, VFS_EXTATTR_SET, &m) < 0 ? -1 : 0;
}

static ssize_t
x_list(const struct xref *x, int ns, void *v, size_t n)
{

	switch (x->how) {
	case XT_FILE:	return extattr_list_file(x->path, ns, v, n);
	case XT_LINK:	return extattr_list_link(x->path, ns, v, n);
	default:	return extattr_list_fd(x->fd, ns, v, n);
	}
}

static int
x_delete(const struct xref *x, int ns, const char *an)
{

	switch (x->how) {
	case XT_FILE:	return extattr_delete_file(x->path, ns, an);
	case XT_LINK:	return extattr_delete_link(x->path, ns, an);
	default:	return extattr_delete_fd(x->fd, ns, an);
	}
}

static int
xset(const struct xref *x, const char *name, const void *value, size_t size,
    int flags)
{
	const char *an;
	int ns;

	if ((flags & ~(XATTR_CREATE | XATTR_REPLACE)) != 0 ||
	    flags == (XATTR_CREATE | XATTR_REPLACE)) {
		errno = EINVAL;
		return -1;
	}
	if ((ns = xname(name, &an)) == -1)
		return -1;
	return x_set(x, ns, an, value, size, flags);
}

static ssize_t
xget(const struct xref *x, const char *name, void *value, size_t size)
{
	const char *an;
	int ns;

	if ((ns = xname(name, &an)) == -1)
		return -1;
	return x_get(x, ns, an, size == 0 ? NULL : value, size);
}

static int
xremove(const struct xref *x, const char *name)
{
	const char *an;
	int ns;

	if ((ns = xname(name, &an)) == -1)
		return -1;
	return x_delete(x, ns, an);
}

/*
 * Append the names of namespace 'ns' to 'out' ('size' bytes; only counted
 * if NULL) at '*len', NUL-terminated and with their prefix.  A BSD list is a
 * run of names, each a length byte and that many bytes.  Errors other than
 * the namespace being off limits (the system one, for a user) are errors.
 */
static int
xlist_ns(const struct xref *x, int ns, char *out, size_t size, size_t *len)
{
	unsigned char *buf = NULL, *nbuf;
	const char *pfx;
	ssize_t n;
	size_t i, nl, pl;
	int tries, serrno = errno;

	/* The list may grow between its size and its names: again, then. */
	for (tries = 0; ; tries++) {
		if ((n = x_list(x, ns, NULL, 0)) < 0) {
			if (ns == EXTATTR_NAMESPACE_SYSTEM &&
			    (errno == EPERM || errno == EACCES)) {
				errno = serrno;
				n = 0;
			}
			break;
		}
		if (n == 0)
			break;
		if ((nbuf = realloc(buf, (size_t)n)) == NULL) {
			free(buf);
			return -1;
		}
		buf = nbuf;
		if ((n = x_list(x, ns, buf, (size_t)n)) >= 0 ||
		    errno != ERANGE || tries == 8)
			break;
	}
	if (n <= 0) {
		free(buf);
		return n < 0 ? -1 : 0;
	}
	for (i = 0; i < (size_t)n; i += 1 + nl) {
		nl = buf[i];
		if (i + 1 + nl > (size_t)n)
			break;			/* a short list */
		pfx = (ns == EXTATTR_NAMESPACE_USER) ? "user." : "system.";
		if (ns == EXTATTR_NAMESPACE_SYSTEM &&
		    ((nl >= 9 && memcmp(&buf[i + 1], "security.", 9) == 0) ||
		    (nl >= 8 && memcmp(&buf[i + 1], "trusted.", 8) == 0)))
			pfx = "";
		pl = strlen(pfx);
		if (pl + nl + 1 > SSIZE_MAX - *len) {
			free(buf);
			errno = E2BIG;
			return -1;
		}
		if (out != NULL) {
			if (*len > size || pl + nl + 1 > size - *len) {
				free(buf);
				errno = ERANGE;
				return -1;
			}
			memcpy(out + *len, pfx, pl);
			memcpy(out + *len + pl, &buf[i + 1], nl);
			out[*len + pl + nl] = '\0';
		}
		*len += pl + nl + 1;
	}
	free(buf);
	return 0;
}

static ssize_t
xlist(const struct xref *x, char *list, size_t size)
{
	size_t len = 0;

	if (size == 0)
		list = NULL;			/* just the size needed */
	else if (list == NULL) {
		errno = EFAULT;
		return -1;
	}
	if (xlist_ns(x, EXTATTR_NAMESPACE_USER, list, size, &len) == -1 ||
	    xlist_ns(x, EXTATTR_NAMESPACE_SYSTEM, list, size, &len) == -1)
		return -1;
	return (ssize_t)len;
}

#define	XFILE(p)	{ XT_FILE, (p), -1 }
#define	XLINK(p)	{ XT_LINK, (p), -1 }
#define	XFD(f)		{ XT_FD, NULL, (f) }

int
setxattr(const char *path, const char *name, const void *value, size_t size,
    int flags)
{
	struct xref x = XFILE(path);

	return xset(&x, name, value, size, flags);
}

int
lsetxattr(const char *path, const char *name, const void *value, size_t size,
    int flags)
{
	struct xref x = XLINK(path);

	return xset(&x, name, value, size, flags);
}

int
fsetxattr(int fd, const char *name, const void *value, size_t size, int flags)
{
	struct xref x = XFD(fd);

	return xset(&x, name, value, size, flags);
}

ssize_t
getxattr(const char *path, const char *name, void *value, size_t size)
{
	struct xref x = XFILE(path);

	return xget(&x, name, value, size);
}

ssize_t
lgetxattr(const char *path, const char *name, void *value, size_t size)
{
	struct xref x = XLINK(path);

	return xget(&x, name, value, size);
}

ssize_t
fgetxattr(int fd, const char *name, void *value, size_t size)
{
	struct xref x = XFD(fd);

	return xget(&x, name, value, size);
}

ssize_t
listxattr(const char *path, char *list, size_t size)
{
	struct xref x = XFILE(path);

	return xlist(&x, list, size);
}

ssize_t
llistxattr(const char *path, char *list, size_t size)
{
	struct xref x = XLINK(path);

	return xlist(&x, list, size);
}

ssize_t
flistxattr(int fd, char *list, size_t size)
{
	struct xref x = XFD(fd);

	return xlist(&x, list, size);
}

int
removexattr(const char *path, const char *name)
{
	struct xref x = XFILE(path);

	return xremove(&x, name);
}

int
lremovexattr(const char *path, const char *name)
{
	struct xref x = XLINK(path);

	return xremove(&x, name);
}

int
fremovexattr(int fd, const char *name)
{
	struct xref x = XFD(fd);

	return xremove(&x, name);
}
