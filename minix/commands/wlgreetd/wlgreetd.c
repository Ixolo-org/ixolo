/*
 * wlgreetd -- graphical login for the Wayland desktop.
 *
 * Runs as root.  It starts the compositor (wlcompd), shows the login screen
 * (wlgreeter, a Qt program run as the unprivileged _greeter account), checks
 * the name and password the greeter sends, and starts the chosen desktop
 * session as that user.  When the session ends it kills whatever the user left
 * running, restarts the compositor so no window survives into the next login,
 * and shows the login screen again.
 *
 * Access to the compositor is access to its socket: VFS lets a process connect
 * to a UNIX socket only with read and write permission on it.  The socket is
 * therefore mode 0600 and owned by whoever is meant to be using the screen --
 * _greeter while the login screen is up, the user during their session.
 *
 * The greeter talks to us over a socketpair on its fd 3:
 *
 *	greeter -> wlgreetd	"login" NUL user NUL password NUL session NUL
 *				"reboot" NUL
 *				"poweroff" NUL
 *	wlgreetd -> greeter	"ok\n"  or  "error <message>\n"
 *
 * After "ok" the greeter exits.
 *
 * During a session, the desktop can ask for the machine to be restarted or
 * powered off by connecting to RUNDIR/control and writing "reboot\n" or
 * "poweroff\n" (Plasma's Restart and Shut Down do this).  Like the
 * compositor's socket, it belongs to the user whose session it is, and the
 * caller's uid is checked too.  The request is carried out once the session
 * has ended and been cleaned up, so the user is logged out properly first.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <login_cap.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define RUNDIR		"/var/run/wlgreetd"	/* wlcompd's runtime dir */
#define SOCKNAME	"wayland-0"
#define SOCKPATH	RUNDIR "/" SOCKNAME
#define CTLPATH		RUNDIR "/control"	/* session -> wlgreetd */
#define USERRUN		"/var/run/user"		/* per-user runtime dirs */
#define WLCOMPD		"/usr/bin/wlcompd"
#define WLCOMPD_LOG	"/var/log/wlcompd.log"
#define GREETER		"/usr/bin/wlgreeter"
#define GREETER_USER	"_greeter"
#define DEFPATH		"/usr/bin:/bin:/usr/pkg/bin:/usr/local/bin"

/* The sessions on offer, in menu order; only the installed ones are shown. */
static const struct session {
	const char *id, *name, *command;
} sessions[] = {
	{ "plasma",	"KDE Plasma",	"/usr/bin/startplasma" },
	{ "lxqt",	"LXQt",		"/usr/bin/startlxqt" },
};
#define NSESSIONS	(sizeof(sessions) / sizeof(sessions[0]))

static pid_t wlcompd_pid = -1;
static int ctl_fd = -1;
static volatile sig_atomic_t quit;
static int debug;

static void
msg(int pri, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	if (debug) {
		vfprintf(stderr, fmt, ap);
		fputc('\n', stderr);
	} else
		vsyslog(pri, fmt, ap);
	va_end(ap);
}

static void reply(int, const char *);

static void
on_term(int sig)
{
	(void)sig;
	quit = 1;
}

/*
 * Wait for a specific child, but keep track of wlcompd if it is the one that
 * goes.  Returns the status of `pid`, or -1 if interrupted by SIGTERM.
 */
static int
wait_for(pid_t pid)
{
	int st;
	pid_t r;

	for (;;) {
		r = waitpid(-1, &st, 0);
		if (r == -1) {
			if (errno == EINTR && !quit)
				continue;
			return -1;
		}
		if (r == wlcompd_pid)
			wlcompd_pid = -1;
		if (r == pid)
			return st;
	}
}

/* Reap anything that has exited without blocking (wlcompd, stragglers). */
static void
reap(void)
{
	pid_t r;
	int st;

	while ((r = waitpid(-1, &st, WNOHANG)) > 0)
		if (r == wlcompd_pid)
			wlcompd_pid = -1;
}

static void
stop_wlcompd(void)
{
	int i;

	if (wlcompd_pid <= 0)
		return;
	kill(wlcompd_pid, SIGTERM);
	for (i = 0; i < 30 && wlcompd_pid > 0; i++) {
		usleep(100000);
		reap();
	}
	if (wlcompd_pid > 0) {
		kill(wlcompd_pid, SIGKILL);
		wait_for(wlcompd_pid);
	}
	wlcompd_pid = -1;
}

static int
start_wlcompd(void)
{
	struct stat st;
	int i, fd;

	stop_wlcompd();
	/* A socket left by a wlcompd that died would make it pick wayland-1. */
	(void)unlink(SOCKPATH);
	(void)unlink(SOCKPATH ".lock");

	if ((wlcompd_pid = fork()) == -1) {
		msg(LOG_ERR, "fork: %s", strerror(errno));
		return -1;
	}
	if (wlcompd_pid == 0) {
		closelog();
		if ((fd = open(WLCOMPD_LOG, O_WRONLY | O_CREAT | O_TRUNC,
		    0644)) != -1) {
			dup2(fd, 1);
			dup2(fd, 2);
			if (fd > 2)
				close(fd);
		}
		setsid();
		setenv("XDG_RUNTIME_DIR", RUNDIR, 1);
		/* wayland-0 must not be connectable, even for the moment
		 * before give_screen() narrows it to 0600. */
		umask(077);
		execl(WLCOMPD, "wlcompd", (char *)NULL);
		_exit(127);
	}
	for (i = 0; i < 300; i++) {
		if (stat(SOCKPATH, &st) == 0 && S_ISSOCK(st.st_mode))
			return 0;
		reap();
		if (wlcompd_pid == -1)
			break;
		usleep(100000);
	}
	msg(LOG_ERR, "wlcompd did not come up; see %s", WLCOMPD_LOG);
	stop_wlcompd();
	return -1;
}

/* Give the compositor to `uid`: only it can connect from now on. */
static int
give_screen(uid_t uid, gid_t gid)
{
	if (chown(SOCKPATH, uid, gid) == -1 || chmod(SOCKPATH, 0600) == -1) {
		msg(LOG_ERR, "%s: %s", SOCKPATH, strerror(errno));
		return -1;
	}
	/* The control socket goes with it (see the top of the file). */
	if (ctl_fd != -1 && chown(CTLPATH, uid, gid) == -1)
		msg(LOG_ERR, "%s: %s", CTLPATH, strerror(errno));
	return 0;
}

/* The control socket the session asks for a restart or power-off on. */
static void
open_control(void)
{
	struct sockaddr_un sun;
	mode_t omask;
	int r;

	(void)unlink(CTLPATH);
	if ((ctl_fd = socket(AF_UNIX, SOCK_STREAM, 0)) == -1)
		goto fail;
	memset(&sun, 0, sizeof(sun));
	sun.sun_family = AF_UNIX;
	strlcpy(sun.sun_path, CTLPATH, sizeof(sun.sun_path));
	/* Created 0600 from the start: no window in which it is open. */
	omask = umask(077);
	r = bind(ctl_fd, (struct sockaddr *)&sun, sizeof(sun));
	umask(omask);
	if (r == -1 || chmod(CTLPATH, 0600) == -1 || listen(ctl_fd, 4) == -1)
		goto fail;
	fcntl(ctl_fd, F_SETFD, FD_CLOEXEC);
	return;
fail:
	msg(LOG_ERR, "%s: %s; restart and power-off from the desktop are off",
	    CTLPATH, strerror(errno));
	if (ctl_fd != -1)
		close(ctl_fd);
	ctl_fd = -1;
}

enum action { ACT_NONE, ACT_REBOOT, ACT_POWEROFF };

/*
 * Serve one connection on the control socket: only `uid` (the session's
 * owner) or root may ask.  Returns what was asked for.
 */
static enum action
serve_control(uid_t uid)
{
	char buf[32];
	enum action act = ACT_NONE;
	struct pollfd pfd;
	uid_t peer;
	gid_t pgid;
	ssize_t n;
	int fd;

	if ((fd = accept(ctl_fd, NULL, NULL)) == -1)
		return ACT_NONE;
	if (getpeereid(fd, &peer, &pgid) == -1 || (peer != uid && peer != 0)) {
		reply(fd, "error Not your session\n");
		close(fd);
		return ACT_NONE;
	}
	/* A client that connects and says nothing must not stall us. */
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	pfd.fd = fd;
	pfd.events = POLLIN;
	pfd.revents = 0;
	n = poll(&pfd, 1, 1000) == 1 ? read(fd, buf, sizeof(buf) - 1) : -1;
	if (n > 0) {
		buf[n] = '\0';
		buf[strcspn(buf, "\n")] = '\0';
		if (strcmp(buf, "reboot") == 0)
			act = ACT_REBOOT;
		else if (strcmp(buf, "poweroff") == 0)
			act = ACT_POWEROFF;
	}
	reply(fd, act != ACT_NONE ? "ok\n" : "error Bad request\n");
	close(fd);
	return act;
}

static void
run_shutdown(enum action act)
{
	if (fork() == 0) {
		execl("/sbin/shutdown", "shutdown",
		    act == ACT_REBOOT ? "-r" : "-p", "now", (char *)NULL);
		_exit(127);
	}
}

/*
 * A private runtime dir for `pw`, /var/run/user/<uid>.  Only root can create
 * entries in /var/run/user, so whatever is there was made by us: just make
 * sure it is a directory with the right owner and mode.
 */
static int
make_runtime_dir(const struct passwd *pw, char *buf, size_t len)
{
	struct stat st;

	(void)mkdir(USERRUN, 0755);
	snprintf(buf, len, USERRUN "/%u", (unsigned)pw->pw_uid);
	if (mkdir(buf, 0700) == -1 && errno != EEXIST)
		goto fail;
	if (lstat(buf, &st) == -1 || !S_ISDIR(st.st_mode)) {
		errno = ENOTDIR;
		goto fail;
	}
	if (chown(buf, pw->pw_uid, pw->pw_gid) == -1 || chmod(buf, 0700) == -1)
		goto fail;
	return 0;
fail:
	msg(LOG_ERR, "%s: %s", buf, strerror(errno));
	return -1;
}

/* Drop to `pw` for good: groups, login class, gid, uid. */
static void
become(struct passwd *pw)
{
	login_cap_t *lc;

	lc = login_getclass(pw->pw_class);
	if (setusercontext(lc, pw, pw->pw_uid,
	    LOGIN_SETALL & ~LOGIN_SETPATH) == -1) {
		msg(LOG_ERR, "setusercontext for %s failed", pw->pw_name);
		_exit(1);
	}
	login_close(lc);
	if (getuid() != pw->pw_uid || geteuid() != pw->pw_uid)
		_exit(1);
}

static void
reset_env(struct passwd *pw, const char *runtime)
{
	static char *empty[] = { NULL };
	extern char **environ;

	environ = empty;
	setenv("PATH", DEFPATH, 1);
	setenv("HOME", pw->pw_dir, 1);
	setenv("USER", pw->pw_name, 1);
	setenv("LOGNAME", pw->pw_name, 1);
	setenv("SHELL", pw->pw_shell[0] ? pw->pw_shell : "/bin/sh", 1);
	setenv("XDG_RUNTIME_DIR", runtime, 1);
	setenv("XDG_SESSION_TYPE", "wayland", 1);
	setenv("WAYLAND_DISPLAY", SOCKPATH, 1);
}

static void
logfd(const char *runtime, const char *name)
{
	char path[256];
	int fd;

	snprintf(path, sizeof(path), "%s/%s", runtime, name);
	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600)) == -1)
		fd = open("/dev/null", O_WRONLY);
	if (fd != -1) {
		dup2(fd, 1);
		dup2(fd, 2);
		if (fd > 2)
			close(fd);
	}
}

static const struct session *
find_session(const char *id)
{
	size_t i;

	for (i = 0; i < NSESSIONS; i++)
		if (strcmp(sessions[i].id, id) == 0 &&
		    access(sessions[i].command, X_OK) == 0)
			return &sessions[i];
	return NULL;
}

/* Is `shell` one of /etc/shells (and not one that refuses logins)? */
static int
valid_shell(const char *shell)
{
	const char *s;
	int ok = 0;

	if (*shell == '\0')
		shell = "/bin/sh";
	if (strstr(shell, "nologin") != NULL || strcmp(shell, "/bin/false") == 0)
		return 0;
	setusershell();
	while ((s = getusershell()) != NULL)
		if (strcmp(s, shell) == 0) {
			ok = 1;
			break;
		}
	endusershell();
	return ok;
}

/*
 * Check a name and password the way login(1) does without PAM: an empty
 * password field means no password; a field that crypt() cannot produce
 * ("*", "*LOCKED*") never matches.  Returns NULL and sets *why on failure.
 */
static struct passwd *
authenticate(const char *user, const char *pass, const char **why)
{
	struct passwd *pw;
	const char *c;

	*why = "Login incorrect";
	if ((pw = getpwnam(user)) == NULL)
		return NULL;
	if (pw->pw_passwd[0] != '\0') {
		c = crypt(pass, pw->pw_passwd);
		if (c == NULL || strcmp(c, pw->pw_passwd) != 0)
			return NULL;
	}
	if (pw->pw_expire != 0 && time(NULL) >= pw->pw_expire) {
		*why = "Account expired";
		return NULL;
	}
	if (!valid_shell(pw->pw_shell)) {
		*why = "This account cannot log in";
		return NULL;
	}
	return pw;
}

static void
reply(int fd, const char *s)
{
	ssize_t n, len = (ssize_t)strlen(s);

	while (len > 0) {
		n = write(fd, s, (size_t)len);
		if (n == -1) {
			if (errno == EINTR)
				continue;
			return;
		}
		s += n;
		len -= n;
	}
}

/*
 * Read one request: `nfields` NUL-terminated strings into buf.  Returns the
 * number of bytes used, or -1 on EOF/error/overflow.  The first field tells us
 * how many follow, so read field by field.
 */
static ssize_t
read_request(int fd, char *buf, size_t len, int *nfields)
{
	size_t used = 0;
	int fields = 0, want = 1;
	ssize_t n;

	while (fields < want) {
		if (used == len)
			return -1;
		n = read(fd, buf + used, 1);
		if (n == -1 && errno == EINTR && !quit)
			continue;
		if (n <= 0)
			return -1;
		if (buf[used++] == '\0') {
			if (++fields == 1)
				want = strcmp(buf, "login") == 0 ? 4 : 1;
		}
	}
	*nfields = fields;
	return (ssize_t)used;
}

enum outcome { GREET_LOGIN, GREET_FAILED, GREET_SHUTDOWN };
static void free_pw(struct passwd *);

/*
 * Show the login screen until someone logs in.  On success fills *pwp
 * (a copy, getpwnam's buffer is reused) and *sessp.
 */
static enum outcome
greet(struct passwd **pwp, const struct session **sessp)
{
	struct passwd *gpw, *pw;
	char runtime[64], list[256], buf[1024];
	const char *user, *pass, *sess, *why;
	const struct session *s;
	int sv[2], nf, st;
	enum outcome out = GREET_FAILED;
	size_t i;
	pid_t pid, r;

	if ((gpw = getpwnam(GREETER_USER)) == NULL) {
		msg(LOG_ERR, "no %s account", GREETER_USER);
		return GREET_FAILED;
	}
	if (make_runtime_dir(gpw, runtime, sizeof(runtime)) == -1 ||
	    give_screen(gpw->pw_uid, gpw->pw_gid) == -1)
		return GREET_FAILED;

	list[0] = '\0';
	for (i = 0; i < NSESSIONS; i++) {
		if (access(sessions[i].command, X_OK) != 0)
			continue;
		if (list[0] != '\0')
			strlcat(list, ";", sizeof(list));
		strlcat(list, sessions[i].id, sizeof(list));
		strlcat(list, "=", sizeof(list));
		strlcat(list, sessions[i].name, sizeof(list));
	}

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == -1) {
		msg(LOG_ERR, "socketpair: %s", strerror(errno));
		return GREET_FAILED;
	}
	if ((pid = fork()) == -1) {
		close(sv[0]);
		close(sv[1]);
		return GREET_FAILED;
	}
	if (pid == 0) {
		/* syslog's descriptor might be 3, which the greeter gets. */
		closelog();
		close(sv[0]);
		if (sv[1] != 3) {
			dup2(sv[1], 3);
			close(sv[1]);
		}
		setsid();
		become(gpw);
		reset_env(gpw, runtime);
		/* _greeter has no home of its own; Qt wants a writable one. */
		setenv("HOME", runtime, 1);
		setenv("WLGREET_SESSIONS", list, 1);
		logfd(runtime, "wlgreeter.log");
		chdir(runtime);
		execl(GREETER, "wlgreeter", (char *)NULL);
		_exit(127);
	}
	close(sv[1]);

	for (;;) {
		if (read_request(sv[0], buf, sizeof(buf), &nf) == -1)
			break;
		if (strcmp(buf, "reboot") == 0 || strcmp(buf, "poweroff") == 0) {
			msg(LOG_NOTICE, "%s requested from the login screen",
			    buf);
			reply(sv[0], "ok\n");
			out = GREET_SHUTDOWN;
			run_shutdown(buf[0] == 'r' ? ACT_REBOOT : ACT_POWEROFF);
			break;
		}
		if (strcmp(buf, "login") != 0 || nf != 4) {
			reply(sv[0], "error Bad request\n");
			continue;
		}
		user = buf + strlen(buf) + 1;
		pass = user + strlen(user) + 1;
		sess = pass + strlen(pass) + 1;

		if ((s = find_session(sess)) == NULL) {
			reply(sv[0], "error No such session\n");
		} else if ((pw = authenticate(user, pass, &why)) == NULL) {
			msg(LOG_NOTICE, "failed login for %s", user);
			explicit_memset(buf, 0, sizeof(buf));
			sleep(2);	/* slow down guessing */
			snprintf(list, sizeof(list), "error %s\n", why);
			reply(sv[0], list);
			continue;
		} else {
			explicit_memset(buf, 0, sizeof(buf));
			*pwp = pw;
			*sessp = s;
			/* Copy: the next getpwnam() reuses pw's storage. */
			if ((*pwp = malloc(sizeof(*pw))) != NULL) {
				**pwp = *pw;
				(*pwp)->pw_name = strdup(pw->pw_name);
				(*pwp)->pw_dir = strdup(pw->pw_dir);
				(*pwp)->pw_shell = strdup(pw->pw_shell);
				(*pwp)->pw_class = strdup(pw->pw_class);
				(*pwp)->pw_passwd = strdup("*");
				(*pwp)->pw_gecos = strdup("");
			}
			if (*pwp == NULL || (*pwp)->pw_name == NULL ||
			    (*pwp)->pw_dir == NULL || (*pwp)->pw_shell == NULL ||
			    (*pwp)->pw_class == NULL) {
				free_pw(*pwp);
				*pwp = NULL;
				reply(sv[0], "error Out of memory\n");
				continue;
			}
			reply(sv[0], "ok\n");
			out = GREET_LOGIN;
			break;
		}
		explicit_memset(buf, 0, sizeof(buf));
	}
	explicit_memset(buf, 0, sizeof(buf));
	close(sv[0]);

	/* The greeter exits after "ok"; make sure it does. */
	for (i = 0; i < 50; i++) {
		/* Reap everything here, not with reap(), which would take
		 * the greeter's status and leave us waiting for it. */
		while ((r = waitpid(-1, &st, WNOHANG)) > 0) {
			if (r == wlcompd_pid)
				wlcompd_pid = -1;
			if (r == pid)
				return out;
		}
		if (r == -1 && errno == ECHILD)
			return out;	/* no children left at all */
		usleep(100000);
	}
	kill(pid, SIGKILL);
	wait_for(pid);
	return out;
}

/*
 * Run the user's session and wait for it to end, serving the control socket
 * meanwhile.  Returns the restart or power-off the session asked for.
 */
static enum action
run_session(struct passwd *pw, const struct session *s)
{
	char runtime[64], argv0[64], cmd[256];
	const char *shell, *base;
	enum action act = ACT_NONE, a;
	struct pollfd pfd;
	pid_t pid, r;
	int st;

	if (make_runtime_dir(pw, runtime, sizeof(runtime)) == -1 ||
	    give_screen(pw->pw_uid, pw->pw_gid) == -1)
		return ACT_NONE;
	msg(LOG_INFO, "%s session for %s", s->id, pw->pw_name);

	if ((pid = fork()) == -1)
		return ACT_NONE;
	if (pid == 0) {
		closelog();
		setsid();
		/*
		 * setlogin(2) applies to the whole session, so it has to come
		 * after setsid(); setusercontext() does it with LOGIN_SETLOGIN.
		 */
		become(pw);
		reset_env(pw, runtime);
		logfd(runtime, "session.log");
		if (chdir(pw->pw_dir) == -1)
			chdir("/");
		shell = pw->pw_shell[0] ? pw->pw_shell : "/bin/sh";
		base = strrchr(shell, '/') ? strrchr(shell, '/') + 1 : shell;
		/* A leading '-' makes it a login shell: it reads the profile. */
		snprintf(argv0, sizeof(argv0), "-%s", base);
		snprintf(cmd, sizeof(cmd), "exec %s", s->command);
		execl(shell, argv0, "-c", cmd, (char *)NULL);
		_exit(127);
	}
	for (;;) {
		r = waitpid(-1, &st, WNOHANG);
		if (r == wlcompd_pid)
			wlcompd_pid = -1;
		if (r == pid || quit)
			break;
		if (r > 0)
			continue;
		if (ctl_fd == -1) {
			usleep(500000);
			continue;
		}
		pfd.fd = ctl_fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		if (poll(&pfd, 1, 500) == 1 && (pfd.revents & POLLIN) &&
		    (a = serve_control(pw->pw_uid)) != ACT_NONE) {
			act = a;
			msg(LOG_NOTICE, "%s requested by %s's session",
			    act == ACT_REBOOT ? "reboot" : "poweroff",
			    pw->pw_name);
		}
	}
	msg(LOG_INFO, "session for %s ended", pw->pw_name);

	/*
	 * Clean up.  For an ordinary user, kill everything they still have
	 * running -- a D-Bus daemon, applications the session started.  For
	 * root that would be everything, so only the session's process group.
	 * Either way, restarting the compositor below disconnects any Wayland
	 * client that is left, and Qt programs exit when that happens.
	 */
	if (pw->pw_uid != 0) {
		if ((pid = fork()) == 0) {
			/* kill(-1) reaches this helper too, once it is
			 * the user: it has to survive its own SIGTERM to
			 * get to the SIGKILL. */
			signal(SIGTERM, SIG_IGN);
			if (setuid(pw->pw_uid) == 0) {
				kill(-1, SIGTERM);
				sleep(2);
				kill(-1, SIGKILL);
			}
			_exit(0);
		}
		if (pid > 0)
			wait_for(pid);
	} else
		kill(-pid, SIGTERM);
	return act;
}

static void
free_pw(struct passwd *pw)
{
	if (pw == NULL)
		return;
	free(pw->pw_name);
	free(pw->pw_dir);
	free(pw->pw_shell);
	free(pw->pw_class);
	free(pw->pw_passwd);
	free(pw->pw_gecos);
	free(pw);
}

int
main(int argc, char **argv)
{
	struct sigaction sa;
	struct passwd *pw;
	const struct session *s;
	enum action act;
	int ch, failures = 0;

	while ((ch = getopt(argc, argv, "d")) != -1) {
		switch (ch) {
		case 'd':
			debug = 1;
			break;
		default:
			fprintf(stderr, "usage: wlgreetd [-d]\n");
			return 1;
		}
	}
	if (geteuid() != 0) {
		fprintf(stderr, "wlgreetd: must run as root\n");
		return 1;
	}
	openlog("wlgreetd", LOG_PID, LOG_AUTH);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_term;
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGHUP, SIG_IGN);

	umask(022);
	if (mkdir(RUNDIR, 0711) == -1 && errno != EEXIST) {
		msg(LOG_ERR, "%s: %s", RUNDIR, strerror(errno));
		return 1;
	}
	chmod(RUNDIR, 0711);
	open_control();

	while (!quit) {
		reap();
		if (wlcompd_pid == -1 && start_wlcompd() == -1) {
			sleep(5);
			continue;
		}
		pw = NULL;
		switch (greet(&pw, &s)) {
		case GREET_LOGIN:
			failures = 0;
			act = run_session(pw, s);
			free_pw(pw);
			if (act != ACT_NONE && !quit) {
				/* Logged out cleanly; now do what was asked. */
				run_shutdown(act);
				pause();
				break;
			}
			/* A fresh compositor for the next login. */
			if (!quit)
				start_wlcompd();
			break;
		case GREET_SHUTDOWN:
			pause();
			break;
		case GREET_FAILED:
			/* The greeter crashed or could not start: back off. */
			if (++failures >= 5) {
				msg(LOG_ERR, "greeter keeps failing; "
				    "see " USERRUN "/<uid>/wlgreeter.log");
				sleep(30);
				failures = 0;
			} else
				sleep(1);
			break;
		}
	}
	stop_wlcompd();
	return 0;
}
