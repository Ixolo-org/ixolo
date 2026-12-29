/* dstest - DS and devman requests that must be refused or must not corrupt
 * state.
 *
 * Started by testds.sh.  The tests run in the init callback; its result is
 * what "minix-service up" returns, so the script sees any failure.
 *
 * - DS: an overwrite that fails (its value grant is bad) leaves the old value
 *   in place.  DS used to free the buffer and keep the entry, so the value
 *   read back was freed memory.
 * - DS: a string value of length 0 is refused with EINVAL (DS used to write
 *   its terminator one byte before the buffer).
 * - devman: a service may delete a device it added, but not the root device.
 */
#include <minix/drivers.h>
#include <minix/ds.h>
#include <minix/devman.h>
#include <minix/com.h>
#include <string.h>

#define KEY	"dstest.value"

static int failures;

static void
fail(const char *what, int r)
{
	printf("dstest: %s: got %d\n", what, r);
	failures++;
}

/* DS_PUBLISH of a value of 'len' bytes whose grant is 'gid'. */
static int
publish_raw(cp_grant_id_t gid, size_t len, int flags)
{
	cp_grant_id_t g_key;
	message m;
	int r;

	g_key = cpf_grant_direct(DS_PROC_NR, (vir_bytes)KEY, strlen(KEY) + 1,
	    CPF_READ);
	if (!GRANT_VALID(g_key))
		return ENOMEM;
	memset(&m, 0, sizeof(m));
	m.m_ds_req.key_grant = g_key;
	m.m_ds_req.key_len = strlen(KEY) + 1;
	m.m_ds_req.val_in.grant = gid;
	m.m_ds_req.val_len = len;
	m.m_ds_req.flags = flags;
	r = _taskcall(DS_PROC_NR, DS_PUBLISH, &m);
	cpf_revoke(g_key);
	return r;
}

static void
test_ds(void)
{
	char val[64];
	int r;

	if ((r = ds_publish_str(KEY, "first", 0)) != OK) {
		fail("publish", r);
		return;
	}

	/* A longer value, so DS needs a new buffer, with a grant that
	 * does not exist: the copy fails. */
	r = publish_raw(GRANT_INVALID, 4096, DSF_TYPE_STR | DSF_OVERWRITE);
	if (r == OK)
		fail("overwrite with a bad grant", r);
	memset(val, 0, sizeof(val));
	if ((r = ds_retrieve_str(KEY, val, sizeof(val))) != OK)
		fail("retrieve after failed overwrite", r);
	else if (strcmp(val, "first") != 0)
		fail("value after failed overwrite changed", -1);

	/* An empty string has no room for its terminator. */
	r = publish_raw(GRANT_INVALID, 0, DSF_TYPE_STR | DSF_OVERWRITE);
	if (r != EINVAL)
		fail("empty string", r);

	/* A good overwrite still works. */
	if ((r = ds_publish_str(KEY, "second, a longer value",
	    DSF_OVERWRITE)) != OK)
		fail("overwrite", r);
	else if ((r = ds_retrieve_str(KEY, val, sizeof(val))) != OK ||
	    strcmp(val, "second, a longer value") != 0)
		fail("value after overwrite", r);

	(void)ds_delete_str(KEY);
}

static int
devman_del(endpoint_t devman_ep, int dev_id)
{
	message m;
	int r;

	memset(&m, 0, sizeof(m));
	m.m_type = DEVMAN_DEL_DEV;
	m.DEVMAN_DEVICE_ID = dev_id;
	if ((r = ipc_sendrec(devman_ep, &m)) != OK)
		return r;
	if (m.m_type != DEVMAN_REPLY)
		return EBADMSG;
	return (int)m.DEVMAN_RESULT;
}

/* DEVMAN_ADD_DEV of a device named 'name' under the root; its id, or a
 * negative error. */
static int
devman_add(endpoint_t devman_ep, const char *name)
{
	static union {
		struct devman_device_info info;
		char buf[sizeof(struct devman_device_info) + 32];
	} u;
	cp_grant_id_t gid;
	message m;
	size_t size;
	int r;

	memset(&u, 0, sizeof(u));
	u.info.count = 0;
	u.info.parent_dev_id = 0;
	u.info.name_offset = sizeof(struct devman_device_info);
	strlcpy(u.buf + u.info.name_offset, name,
	    sizeof(u.buf) - u.info.name_offset);
	size = u.info.name_offset + strlen(name) + 1;

	gid = cpf_grant_direct(devman_ep, (vir_bytes)&u, size, CPF_READ);
	if (!GRANT_VALID(gid))
		return -ENOMEM;
	memset(&m, 0, sizeof(m));
	m.m_type = DEVMAN_ADD_DEV;
	m.DEVMAN_GRANT_ID = gid;
	m.DEVMAN_GRANT_SIZE = size;
	r = ipc_sendrec(devman_ep, &m);
	cpf_revoke(gid);
	if (r != OK)
		return -r;
	if (m.m_type != DEVMAN_REPLY)
		return -EBADMSG;
	if (m.DEVMAN_RESULT != 0)
		return -(int)m.DEVMAN_RESULT;
	return (int)m.DEVMAN_DEVICE_ID;
}

static void
test_devman(void)
{
	/* DS_RETRIEVE_LABEL writes into the key buffer: not a literal. */
	char label[DS_MAX_KEYLEN] = "devman";
	endpoint_t devman_ep;
	int id, r;

	if ((r = ds_retrieve_label_endpt(label, &devman_ep)) != OK) {
		printf("dstest: devman is not running, skipped\n");
		return;
	}

	/* Our own device: we may delete it. */
	if ((id = devman_add(devman_ep, "dstest")) < 0) {
		fail("add device", id);
		return;
	}
	if ((r = devman_del(devman_ep, id)) != OK)
		fail("delete own device", r);

	/* The root device is nobody's to delete.  Last: on a devman without
	 * the check this removes the root. */
	if ((r = devman_del(devman_ep, 0)) != EPERM)
		fail("delete root device", r);
}

static int
sef_cb_init_fresh(int UNUSED(type), sef_init_info_t *UNUSED(info))
{
	test_ds();
	test_devman();

	return failures ? EINVAL : OK;
}

static void
got_signal(int sig)
{

	if (sig == SIGTERM)
		exit(0);
}

int
main(int argc, char **argv)
{
	message m;
	int ipc_status;

	env_setargs(argc, argv);
	sef_setcb_init_fresh(sef_cb_init_fresh);
	sef_setcb_signal_handler(got_signal);
	sef_startup();

	/* Stay up until "minix-service down": RS expects a running service. */
	for (;;)
		if (sef_receive_status(ANY, &m, &ipc_status) != OK)
			break;
	return 0;
}
