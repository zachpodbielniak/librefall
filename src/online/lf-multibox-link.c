/*
 * lf-multibox-link.c - the local key broadcast between one player's own
 *                      clients on one machine
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  Plain POSIX Unix domain sockets, never blocking, read
 * a little every frame.  The protocol is lines of at most
 * LF_MULTIBOX_LINE_MAX bytes:
 *
 *   leader -> member  "LFMB1 hello <nonce L>"
 *   member -> leader  "auth <profile> <nonce M> <HMAC(secret, member|L|M|group|profile)>"
 *   leader -> member  "ok <HMAC(secret, leader|L|M|group)>"  or  "refused <why>"
 *   leader -> member  "action <name>"                       (after ok)
 *   leader -> member  "hold <name>", "let <name>"           (the gaps unit:
 *                                                            a held key)
 *   member -> leader  "name <display name>" / "name"          (after ok)
 *   member -> leader  "up hold <name>", "up let <name>"     (M22 U22.3: the
 *                     "up rr-hold <name>", "up rr-let <name>" broadcast source
 *                                                            is a member; the
 *                                                            leader replays and
 *                                                            relays; rr-: one
 *                                                            box in turn)
 *
 * Nonces are 32 random bytes in hex; the proofs are HMAC-SHA256 with the
 * secret as the key, compared in constant time.  Anything else, a line
 * too long, a proof that fails, a peer of another user (SO_PEERCRED), or
 * a handshake slower than LF_MULTIBOX_HANDSHAKE_SECONDS closes the
 * connection.
 */

/* struct ucred, accept4(): the build defines _GNU_SOURCE already */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "librefall.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>

#include <glib/gstdio.h>

#define SECRET_BYTES   (32)
#define NONCE_BYTES    (32)
#define HEX_LENGTH     (SECRET_BYTES * 2)
#define SECRET_FILE    "secret"
#define HELLO_PREFIX   "LFMB1 hello "
#define RECONNECT_US   (G_USEC_PER_SEC)
#define OUT_LIMIT      (64 * 1024)
#define READ_CHUNK     (1024)

G_DEFINE_ENUM_TYPE(LfMultiboxRole, lf_multibox_role,
	G_DEFINE_ENUM_VALUE(LF_MULTIBOX_ROLE_LEADER, "leader"),
	G_DEFINE_ENUM_VALUE(LF_MULTIBOX_ROLE_MEMBER, "member"))

/* one connection: a leader's member, or a member's leader */
typedef struct {
	gint      fd;
	gboolean  authed;
	gint64    deadline;      /* the handshake's end, monotonic us */
	gchar     nonce_l[HEX_LENGTH + 1];
	gchar     nonce_m[HEX_LENGTH + 1];
	gchar    *profile;       /* a leader's member: its profile */
	gchar    *name;          /* a leader's member: its display name */
	GString  *in;
	GString  *out;
	guint     serial;        /* M22: a leader's member, for round robin */
} Conn;

struct _LfMultiboxLink {
	GObject         parent_instance;

	LfMultiboxRole  role;
	gchar          *group;
	gchar          *profile;
	gchar          *directory;
	gchar          *socket_path;
	GBytes         *secret;
	gint            listen_fd;     /* a leader's socket, -1 */
	GPtrArray      *conns;         /* Conn*: a leader's members */
	Conn           *leader;        /* a member's connection, NULL while down */
	gint64          next_connect;  /* a member's next attempt, monotonic us */
	gchar          *name;          /* a member's display name */
	guint           refused;
	gchar          *last_refusal;
	/* M22 (U22.3): round robin */
	gboolean        round_robin;
	guint           rr_next;       /* the next target in turn */
	guint           next_serial;   /* the next member's serial (from 1) */
	GHashTable     *rr_held;       /* action -> the serial its hold went to (0: the leader) */
};

G_DEFINE_FINAL_TYPE(LfMultiboxLink, lf_multibox_link, G_TYPE_OBJECT)

enum {
	SIGNAL_ACTION,
	SIGNAL_HOLD,
	SIGNAL_PEERS_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ------------------------------------------------------------------ */
/* Names                                                              */

gboolean
lf_multibox_group_is_valid(const gchar *group)
{
	gsize i;

	if (group == NULL || !g_ascii_isalnum(group[0]))
		return FALSE;
	for (i = 0; group[i] != '\0'; i++) {
		if (i >= LF_MULTIBOX_GROUP_MAX)
			return FALSE;
		if (!g_ascii_isalnum(group[i]) && group[i] != '-' && group[i] != '_')
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_multibox_action_is_valid(const gchar *action)
{
	gsize i;

	if (action == NULL || action[0] == '\0')
		return FALSE;
	for (i = 0; action[i] != '\0'; i++) {
		if (i >= 64)
			return FALSE;
		if (!(g_ascii_islower(action[i]) || g_ascii_isdigit(action[i]) || action[i] == '-'))
			return FALSE;
	}
	return TRUE;
}

/* a profile name or a display name on the wire: no spaces in a profile,
 * no control characters in either */
static gboolean
token_ok(
	const gchar *text,
	gboolean     spaces
){
	const gchar *p;

	if (text == NULL || *text == '\0' || strlen(text) > 64 || !g_utf8_validate(text, -1, NULL))
		return FALSE;
	for (p = text; *p != '\0'; p++) {
		if ((guchar)*p < 0x20 || (guchar)*p == 0x7f || (!spaces && *p == ' '))
			return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The private directory and the secret                               */

gchar *
lf_multibox_get_directory(const gchar *runtime_dir)
{
	return g_build_filename(runtime_dir != NULL ? runtime_dir : g_get_user_runtime_dir(),
	                        "librefall", "multibox", NULL);
}

gboolean
lf_multibox_ensure_directory(
	const gchar  *directory,
	GError      **error
){
	struct stat st;

	g_return_val_if_fail(directory != NULL, FALSE);

	if (g_mkdir_with_parents(directory, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: cannot make %s: %s", directory,
		            g_strerror(errno));
		return FALSE;
	}
	/* lstat: a symbolic link planted in its place is refused */
	if (lstat(directory, &st) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: %s: %s", directory, g_strerror(errno));
		return FALSE;
	}
	if (!S_ISDIR(st.st_mode) || st.st_uid != getuid()) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "multibox: %s is not a directory of yours", directory);
		return FALSE;
	}
	if ((st.st_mode & 0077) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "multibox: %s is open to other users (mode %04o); make it 0700",
		            directory, (guint)(st.st_mode & 07777));
		return FALSE;
	}
	return TRUE;
}

/* @n random bytes from the kernel */
static gboolean
random_bytes(
	guint8  *out,
	gsize    n,
	GError **error
){
	gsize got;

	got = 0;
	while (got < n) {
		ssize_t r;

		r = getrandom(out + got, n - got, 0);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: no random bytes: %s",
			            g_strerror(errno));
			return FALSE;
		}
		got += (gsize)r;
	}
	return TRUE;
}

static void
to_hex(
	const guint8 *bytes,
	gsize         n,
	gchar        *out
){
	static const gchar digits[] = "0123456789abcdef";
	gsize i;

	for (i = 0; i < n; i++) {
		out[i * 2] = digits[bytes[i] >> 4];
		out[i * 2 + 1] = digits[bytes[i] & 0x0f];
	}
	out[n * 2] = '\0';
}

static gboolean
from_hex(
	const gchar *text,
	guint8      *out,
	gsize        n
){
	gsize i;

	if (strlen(text) != n * 2)
		return FALSE;
	for (i = 0; i < n; i++) {
		gint hi;
		gint lo;

		hi = g_ascii_xdigit_value(text[i * 2]);
		lo = g_ascii_xdigit_value(text[i * 2 + 1]);
		if (hi < 0 || lo < 0)
			return FALSE;
		out[i] = (guint8)((hi << 4) | lo);
	}
	return TRUE;
}

static gboolean
is_hex(const gchar *text)
{
	guint8 scratch[NONCE_BYTES];

	return text != NULL && from_hex(text, scratch, NONCE_BYTES);
}

GBytes *
lf_multibox_load_secret(
	const gchar  *directory,
	GError      **error
){
	g_autofree gchar *path = NULL;
	guint8 secret[SECRET_BYTES];
	gchar text[HEX_LENGTH + 2];
	struct stat st;
	ssize_t length;
	gint fd;

	g_return_val_if_fail(directory != NULL, NULL);
	path = g_build_filename(directory, SECRET_FILE, NULL);

	/* --- a new secret: created exclusively, 0600 from the start --- */
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd >= 0) {
		gsize written;

		if (!random_bytes(secret, sizeof(secret), error)) {
			close(fd);
			g_unlink(path);
			return NULL;
		}
		to_hex(secret, sizeof(secret), text);
		text[HEX_LENGTH] = '\n';
		written = 0;
		while (written < HEX_LENGTH + 1) {
			ssize_t w;

			w = write(fd, text + written, HEX_LENGTH + 1 - written);
			if (w < 0 && errno == EINTR)
				continue;
			if (w <= 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: cannot write %s: %s", path,
				            g_strerror(errno));
				close(fd);
				g_unlink(path);
				return NULL;
			}
			written += (gsize)w;
		}
		close(fd);
		return g_bytes_new(secret, sizeof(secret));
	}
	if (errno != EEXIST) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: cannot make %s: %s", path,
		            g_strerror(errno));
		return NULL;
	}

	/* --- an existing secret: the user's, private, and well formed --- */
	fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0) {
		/* ELOOP: a symbolic link planted in the secret's place */
		g_set_error(error, LF_ERROR, errno == ELOOP ? LF_ERROR_NOT_ALLOWED : LF_ERROR_IO,
		            "multibox: cannot read %s: %s", path, g_strerror(errno));
		return NULL;
	}
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != getuid()) {
		close(fd);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "multibox: %s is not a file of yours", path);
		return NULL;
	}
	if ((st.st_mode & 0077) != 0) {
		close(fd);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "multibox: %s is readable by other users (mode %04o); make it 0600",
		            path, (guint)(st.st_mode & 07777));
		return NULL;
	}
	length = read(fd, text, sizeof(text) - 1);
	close(fd);
	if (length < HEX_LENGTH) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "multibox: %s is damaged", path);
		return NULL;
	}
	text[HEX_LENGTH] = '\0';
	if (!from_hex(text, secret, sizeof(secret))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "multibox: %s is damaged", path);
		return NULL;
	}
	return g_bytes_new(secret, sizeof(secret));
}

/* ------------------------------------------------------------------ */
/* Proofs                                                             */

/* HMAC-SHA256(secret, "who\nL\nM\ngroup[\nprofile]") in hex */
static gchar *
proof(
	LfMultiboxLink *self,
	const gchar    *who,
	const gchar    *nonce_l,
	const gchar    *nonce_m,
	const gchar    *profile
){
	g_autoptr(GHmac) hmac = NULL;
	gsize key_length;
	const guint8 *key;

	key = (const guint8 *)g_bytes_get_data(self->secret, &key_length);
	hmac = g_hmac_new(G_CHECKSUM_SHA256, key, key_length);
	g_hmac_update(hmac, (const guchar *)who, -1);
	g_hmac_update(hmac, (const guchar *)"\n", 1);
	g_hmac_update(hmac, (const guchar *)nonce_l, -1);
	g_hmac_update(hmac, (const guchar *)"\n", 1);
	g_hmac_update(hmac, (const guchar *)nonce_m, -1);
	g_hmac_update(hmac, (const guchar *)"\n", 1);
	g_hmac_update(hmac, (const guchar *)self->group, -1);
	if (profile != NULL) {
		g_hmac_update(hmac, (const guchar *)"\n", 1);
		g_hmac_update(hmac, (const guchar *)profile, -1);
	}
	return g_strdup(g_hmac_get_string(hmac));
}

/* equal strings, in time that does not depend on where they differ */
static gboolean
same_proof(
	const gchar *a,
	const gchar *b
){
	gsize length;
	gsize i;
	guint diff;

	length = strlen(a);
	if (length != strlen(b))
		return FALSE;
	diff = 0;
	for (i = 0; i < length; i++)
		diff |= (guint)((guchar)a[i] ^ (guchar)b[i]);
	return diff == 0;
}

static gboolean
new_nonce(gchar *out)
{
	guint8 bytes[NONCE_BYTES];

	if (!random_bytes(bytes, sizeof(bytes), NULL))
		return FALSE;
	to_hex(bytes, sizeof(bytes), out);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Connections                                                        */

static Conn *
conn_new(gint fd)
{
	Conn *conn;

	conn = g_new0(Conn, 1);
	conn->fd = fd;
	conn->in = g_string_new(NULL);
	conn->out = g_string_new(NULL);
	conn->deadline = g_get_monotonic_time() + LF_MULTIBOX_HANDSHAKE_SECONDS * G_USEC_PER_SEC;
	return conn;
}

static void
conn_free(gpointer data)
{
	Conn *conn;

	conn = (Conn *)data;
	if (conn == NULL)
		return;
	if (conn->fd >= 0)
		close(conn->fd);
	g_free(conn->profile);
	g_free(conn->name);
	g_string_free(conn->in, TRUE);
	g_string_free(conn->out, TRUE);
	g_free(conn);
}

static void
refuse(
	LfMultiboxLink *self,
	const gchar    *why
){
	self->refused++;
	g_free(self->last_refusal);
	self->last_refusal = g_strdup(why);
	g_message("multibox %s: refused a peer: %s", self->group, why);
}

/* queues a line; FALSE when the peer does not read (too much queued) */
static gboolean
conn_queue(
	Conn        *conn,
	const gchar *line
){
	if (conn->out->len + strlen(line) + 1 > OUT_LIMIT)
		return FALSE;
	g_string_append(conn->out, line);
	g_string_append_c(conn->out, '\n');
	return TRUE;
}

/* writes what it can; FALSE when the connection broke */
static gboolean
conn_flush(Conn *conn)
{
	while (conn->out->len > 0) {
		ssize_t w;

		w = send(conn->fd, conn->out->str, conn->out->len, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			return errno == EAGAIN || errno == EWOULDBLOCK;
		}
		g_string_erase(conn->out, 0, (gssize)w);
	}
	return TRUE;
}

typedef enum {
	READ_OK,
	READ_CLOSED,     /* the peer closed or the socket broke */
	READ_FLOOD       /* a line longer than the limit, or too much unread */
} ReadResult;

/* reads what arrived, without blocking */
static ReadResult
conn_read(Conn *conn)
{
	gchar buffer[READ_CHUNK];

	for (;;) {
		ssize_t r;

		r = recv(conn->fd, buffer, sizeof(buffer), MSG_DONTWAIT);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			return errno == EAGAIN || errno == EWOULDBLOCK ? READ_OK : READ_CLOSED;
		}
		if (r == 0)
			return READ_CLOSED;
		g_string_append_len(conn->in, buffer, r);
		/* a partial line longer than any line is an attack or a bug */
		if (memchr(conn->in->str, '\n', conn->in->len) == NULL && conn->in->len >= LF_MULTIBOX_LINE_MAX)
			return READ_FLOOD;
		if (conn->in->len > OUT_LIMIT)
			return READ_FLOOD;
	}
}

/* the next whole line (transfer full), NULL for none; *too_long when the
 * line is over the limit */
static gchar *
conn_take_line(
	Conn     *conn,
	gboolean *too_long
){
	gchar *newline;
	gchar *line;
	gsize length;

	*too_long = FALSE;
	newline = (gchar *)memchr(conn->in->str, '\n', conn->in->len);
	if (newline == NULL)
		return NULL;
	length = (gsize)(newline - conn->in->str);
	if (length + 1 > LF_MULTIBOX_LINE_MAX) {
		*too_long = TRUE;
		return NULL;
	}
	line = g_strndup(conn->in->str, length);
	g_string_erase(conn->in, 0, (gssize)(length + 1));
	/* a NUL inside a line hides the rest from the checks: refused */
	if (strlen(line) != length) {
		g_free(line);
		*too_long = TRUE;
		return NULL;
	}
	return line;
}

/* the connecting process runs as this user */
static gboolean
same_user(gint fd)
{
	struct ucred cred;
	socklen_t length;

	length = sizeof(cred);
	if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &length) != 0 || length != sizeof(cred))
		return FALSE;
	return cred.uid == getuid();
}

static gboolean
fill_address(
	const gchar        *path,
	struct sockaddr_un *address
){
	memset(address, 0, sizeof(*address));
	address->sun_family = AF_UNIX;
	if (strlen(path) >= sizeof(address->sun_path))
		return FALSE;
	strcpy(address->sun_path, path);
	return TRUE;
}

/* a connected, non-blocking socket to @path, -1 when nobody listens */
static gint
connect_to(const gchar *path)
{
	struct sockaddr_un address;
	gint fd;

	if (!fill_address(path, &address))
		return -1;
	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	if (connect(fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
		close(fd);
		return -1;
	}
	if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

/* ------------------------------------------------------------------ */
/* The leader                                                         */

static gboolean
listen_on(
	LfMultiboxLink  *self,
	GError         **error
){
	struct sockaddr_un address;
	struct stat st;
	gint fd;
	gint attempt;

	if (!fill_address(self->socket_path, &address)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: the socket path %s is too long",
		            self->socket_path);
		return FALSE;
	}
	for (attempt = 0; attempt < 2; attempt++) {
		gint probe;

		fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
		if (fd < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: no socket: %s", g_strerror(errno));
			return FALSE;
		}
		if (bind(fd, (struct sockaddr *)&address, sizeof(address)) == 0)
			break;
		close(fd);
		fd = -1;
		if (errno != EADDRINUSE || attempt > 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: cannot bind %s: %s",
			            self->socket_path, g_strerror(errno));
			return FALSE;
		}
		/* a leader that answers is a leader: one per group */
		probe = connect_to(self->socket_path);
		if (probe >= 0) {
			close(probe);
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "multibox: the group '%s' has a leader already", self->group);
			return FALSE;
		}
		/* a dead leader's socket (ours, and a socket) is replaced */
		if (lstat(self->socket_path, &st) != 0 || !S_ISSOCK(st.st_mode) || st.st_uid != getuid()) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "multibox: %s is not a socket of yours", self->socket_path);
			return FALSE;
		}
		g_unlink(self->socket_path);
	}
	/* the directory is 0700 already; the socket gets no group or other
	 * bits either, in case the directory is ever loosened */
	if (chmod(self->socket_path, 0600) != 0 || listen(fd, LF_MULTIBOX_MAX_PEERS) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox: cannot listen on %s: %s",
		            self->socket_path, g_strerror(errno));
		close(fd);
		g_unlink(self->socket_path);
		return FALSE;
	}
	self->listen_fd = fd;
	return TRUE;
}

static guint
authed_count(LfMultiboxLink *self)
{
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < self->conns->len; i++) {
		if (((Conn *)g_ptr_array_index(self->conns, i))->authed)
			count++;
	}
	return count;
}

static void
leader_accept(LfMultiboxLink *self)
{
	for (;;) {
		gint fd;
		Conn *conn;
		g_autofree gchar *hello = NULL;

		fd = accept4(self->listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
		if (fd < 0)
			return;
		if (!same_user(fd)) {
			refuse(self, "a process of another user");
			close(fd);
			continue;
		}
		if (self->conns->len >= LF_MULTIBOX_MAX_PEERS) {
			ssize_t ignored;

			refuse(self, "the group is full");
			/* best effort: the member reads why before the close */
			ignored = send(fd, "refused full\n", 13, MSG_DONTWAIT | MSG_NOSIGNAL);
			(void)ignored;
			close(fd);
			continue;
		}
		conn = conn_new(fd);
		conn->serial = self->next_serial++;
		if (!new_nonce(conn->nonce_l)) {
			conn_free(conn);
			continue;
		}
		hello = g_strconcat(HELLO_PREFIX, conn->nonce_l, NULL);
		conn_queue(conn, hello);
		g_ptr_array_add(self->conns, conn);
	}
}

/* an authenticated member by its serial */
static Conn *
member_by_serial(
	LfMultiboxLink *self,
	guint           serial
){
	guint i;

	for (i = 0; serial != 0 && i < self->conns->len; i++) {
		Conn *conn;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		if (conn->serial == serial && conn->authed)
			return conn;
	}
	return NULL;
}

/*
 * leader_fanout:
 * M22 (U22.3).  A held key (or its release) of the broadcast source: the
 * leader's own (@from NULL) or a member's relayed one (@from that member,
 * which never hears its own key back; the leader replays it too).  With
 * round robin and @rotate, a hold goes to one box in turn (the leader is
 * one of them for a relayed key) and its repeats and its release follow
 * it there.  Returns the boxes it went to.
 */
static guint
leader_fanout(
	LfMultiboxLink *self,
	const gchar    *action,
	gboolean        down,
	Conn           *from,
	gboolean        rotate
){
	g_autofree gchar *line = NULL;
	gpointer stored;
	guint sent;
	guint i;

	line = g_strconcat(down ? "hold " : "let ", action, NULL);
	if (!rotate || !self->round_robin) {
		sent = 0;
		for (i = 0; i < self->conns->len; i++) {
			Conn *conn;

			conn = (Conn *)g_ptr_array_index(self->conns, i);
			if (conn != from && conn->authed && conn_queue(conn, line) && conn_flush(conn))
				sent++;
		}
		if (from != NULL) {
			g_signal_emit(self, signals[SIGNAL_HOLD], 0, action, down);
			sent++;
		}
		return sent;
	}

	/* --- round robin: the box this key went to, else the next in turn --- */
	if (g_hash_table_lookup_extended(self->rr_held, action, NULL, &stored)) {
		guint serial;

		serial = GPOINTER_TO_UINT(stored);
		if (!down)
			g_hash_table_remove(self->rr_held, action);
		if (serial == 0) {
			g_signal_emit(self, signals[SIGNAL_HOLD], 0, action, down);
			return 1;
		}
		if (member_by_serial(self, serial) != NULL &&
		    conn_queue(member_by_serial(self, serial), line) && conn_flush(member_by_serial(self, serial)))
			return 1;
		return 0;
	}
	if (!down)
		return 0;
	{
		g_autoptr(GArray) targets = NULL;
		guint target;

		targets = g_array_new(FALSE, FALSE, sizeof(guint));
		for (i = 0; i < self->conns->len; i++) {
			Conn *conn;

			conn = (Conn *)g_ptr_array_index(self->conns, i);
			if (conn != from && conn->authed)
				g_array_append_val(targets, conn->serial);
		}
		if (from != NULL) {
			guint leader_itself;

			leader_itself = 0;
			g_array_append_val(targets, leader_itself);
		}
		if (targets->len == 0)
			return 0;
		target = g_array_index(targets, guint, self->rr_next % targets->len);
		self->rr_next++;
		g_hash_table_replace(self->rr_held, g_strdup(action), GUINT_TO_POINTER(target));
		if (target == 0) {
			g_signal_emit(self, signals[SIGNAL_HOLD], 0, action, TRUE);
			return 1;
		}
		return conn_queue(member_by_serial(self, target), line) &&
		       conn_flush(member_by_serial(self, target)) ? 1 : 0;
	}
}

/* one line from a member; FALSE drops it */
static gboolean
leader_line(
	LfMultiboxLink *self,
	Conn           *conn,
	const gchar    *line
){
	if (!conn->authed) {
		g_auto(GStrv) words = NULL;
		g_autofree gchar *expected = NULL;
		g_autofree gchar *reply = NULL;
		g_autofree gchar *answer = NULL;

		words = g_strsplit(line, " ", -1);
		if (g_strv_length(words) != 4 || strcmp(words[0], "auth") != 0 ||
		    !token_ok(words[1], FALSE) || !is_hex(words[2]) || !is_hex(words[3])) {
			refuse(self, "not a member's handshake");
			return FALSE;
		}
		g_strlcpy(conn->nonce_m, words[2], sizeof(conn->nonce_m));
		expected = proof(self, "member", conn->nonce_l, conn->nonce_m, words[1]);
		if (!same_proof(expected, words[3])) {
			refuse(self, "a wrong proof of the secret");
			conn_queue(conn, "refused proof");
			conn_flush(conn);
			return FALSE;
		}
		answer = proof(self, "leader", conn->nonce_l, conn->nonce_m, NULL);
		reply = g_strconcat("ok ", answer, NULL);
		conn_queue(conn, reply);
		conn->authed = TRUE;
		conn->profile = g_strdup(words[1]);
		g_signal_emit(self, signals[SIGNAL_PEERS_CHANGED], 0);
		return TRUE;
	}
	if (strcmp(line, "name") == 0) {
		g_clear_pointer(&conn->name, g_free);
		return TRUE;
	}
	if (g_str_has_prefix(line, "name ") && token_ok(line + 5, TRUE) &&
	    strlen(line + 5) <= LF_ONLINE_MAX_DISPLAY_NAME) {
		g_free(conn->name);
		conn->name = g_strdup(line + 5);
		return TRUE;
	}
	/* M22 (U22.3): the broadcast source is this member */
	{
		static const struct {
			const gchar *prefix;
			gboolean     down;
			gboolean     rotate;
		} relays[] = {
			{ "up hold ", TRUE, FALSE },
			{ "up let ", FALSE, FALSE },
			{ "up rr-hold ", TRUE, TRUE },
			{ "up rr-let ", FALSE, TRUE }
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(relays); i++) {
			const gchar *action;

			if (!g_str_has_prefix(line, relays[i].prefix))
				continue;
			action = line + strlen(relays[i].prefix);
			if (!lf_multibox_action_is_valid(action))
				break;
			(void)leader_fanout(self, action, relays[i].down, conn, relays[i].rotate);
			return TRUE;
		}
	}
	refuse(self, "a member broke the protocol");
	return FALSE;
}

static void
leader_iterate(LfMultiboxLink *self)
{
	gint64 now;
	guint i;
	gboolean changed;

	leader_accept(self);
	now = g_get_monotonic_time();
	changed = FALSE;
	i = 0;
	while (i < self->conns->len) {
		Conn *conn;
		gboolean ok;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		switch (conn_read(conn)) {
		case READ_FLOOD:
			refuse(self, "a line too long");
			ok = FALSE;
			break;
		case READ_CLOSED:
			ok = FALSE;
			break;
		case READ_OK:
		default:
			ok = TRUE;
			break;
		}
		while (ok) {
			g_autofree gchar *line = NULL;
			gboolean too_long;

			line = conn_take_line(conn, &too_long);
			if (too_long) {
				refuse(self, "a line too long");
				ok = FALSE;
			}
			if (line == NULL)
				break;
			ok = leader_line(self, conn, line);
		}
		if (ok && !conn->authed && now > conn->deadline) {
			refuse(self, "the handshake timed out");
			ok = FALSE;
		}
		if (ok)
			ok = conn_flush(conn);
		if (!ok) {
			changed |= conn->authed;
			g_ptr_array_remove_index(self->conns, i);
			continue;
		}
		i++;
	}
	if (changed)
		g_signal_emit(self, signals[SIGNAL_PEERS_CHANGED], 0);
}

/* ------------------------------------------------------------------ */
/* A member                                                           */

static void
member_drop(LfMultiboxLink *self)
{
	gboolean was;

	if (self->leader == NULL)
		return;
	was = self->leader->authed;
	g_clear_pointer(&self->leader, conn_free);
	self->next_connect = g_get_monotonic_time() + RECONNECT_US;
	if (was)
		g_signal_emit(self, signals[SIGNAL_PEERS_CHANGED], 0);
}

static void
member_send_name(LfMultiboxLink *self)
{
	g_autofree gchar *line = NULL;

	if (self->leader == NULL || !self->leader->authed)
		return;
	line = self->name != NULL ? g_strconcat("name ", self->name, NULL) : g_strdup("name");
	conn_queue(self->leader, line);
}

/* one line from the leader; FALSE drops it */
static gboolean
member_line(
	LfMultiboxLink *self,
	const gchar    *line
){
	Conn *conn;

	conn = self->leader;
	if (!conn->authed) {
		/* the challenge, then the leader's own proof */
		if (conn->nonce_l[0] == '\0') {
			g_autofree gchar *mine = NULL;
			g_autofree gchar *reply = NULL;

			if (!g_str_has_prefix(line, HELLO_PREFIX) || !is_hex(line + strlen(HELLO_PREFIX))) {
				refuse(self, "not a leader's handshake");
				return FALSE;
			}
			g_strlcpy(conn->nonce_l, line + strlen(HELLO_PREFIX), sizeof(conn->nonce_l));
			if (!new_nonce(conn->nonce_m))
				return FALSE;
			mine = proof(self, "member", conn->nonce_l, conn->nonce_m, self->profile);
			reply = g_strdup_printf("auth %s %s %s", self->profile, conn->nonce_m, mine);
			conn_queue(conn, reply);
			return TRUE;
		}
		if (g_str_has_prefix(line, "ok ")) {
			g_autofree gchar *expected = NULL;

			expected = proof(self, "leader", conn->nonce_l, conn->nonce_m, NULL);
			if (!same_proof(expected, line + 3)) {
				refuse(self, "the leader failed its proof of the secret");
				return FALSE;
			}
			conn->authed = TRUE;
			member_send_name(self);
			g_signal_emit(self, signals[SIGNAL_PEERS_CHANGED], 0);
			return TRUE;
		}
		refuse(self, g_str_has_prefix(line, "refused ") ? line + 8 : "not a leader's answer");
		return FALSE;
	}
	if (g_str_has_prefix(line, "action ") && lf_multibox_action_is_valid(line + 7)) {
		g_signal_emit(self, signals[SIGNAL_ACTION], 0, line + 7);
		return TRUE;
	}
	/* the gaps unit: a key the leader holds down, and lets go */
	if (g_str_has_prefix(line, "hold ") && lf_multibox_action_is_valid(line + 5)) {
		g_signal_emit(self, signals[SIGNAL_HOLD], 0, line + 5, TRUE);
		return TRUE;
	}
	if (g_str_has_prefix(line, "let ") && lf_multibox_action_is_valid(line + 4)) {
		g_signal_emit(self, signals[SIGNAL_HOLD], 0, line + 4, FALSE);
		return TRUE;
	}
	refuse(self, "the leader broke the protocol");
	return FALSE;
}

static void
member_iterate(LfMultiboxLink *self)
{
	gboolean ok;

	if (self->leader == NULL) {
		gint fd;

		if (g_get_monotonic_time() < self->next_connect)
			return;
		fd = connect_to(self->socket_path);
		if (fd < 0) {
			self->next_connect = g_get_monotonic_time() + RECONNECT_US;
			return;
		}
		self->leader = conn_new(fd);
	}

	switch (conn_read(self->leader)) {
	case READ_FLOOD:
		refuse(self, "a line too long");
		ok = FALSE;
		break;
	case READ_CLOSED:
		/* what the leader said before it closed (a refusal) is read first */
		ok = FALSE;
		while (self->leader->in->len > 0) {
			g_autofree gchar *line = NULL;
			gboolean too_long;

			line = conn_take_line(self->leader, &too_long);
			if (line == NULL)
				break;
			if (!member_line(self, line))
				break;
		}
		break;
	case READ_OK:
	default:
		ok = TRUE;
		break;
	}
	while (ok && self->leader != NULL) {
		g_autofree gchar *line = NULL;
		gboolean too_long;

		line = conn_take_line(self->leader, &too_long);
		if (too_long) {
			refuse(self, "a line too long");
			ok = FALSE;
		}
		if (line == NULL)
			break;
		ok = member_line(self, line);
	}
	if (ok && !self->leader->authed && g_get_monotonic_time() > self->leader->deadline) {
		refuse(self, "the handshake timed out");
		ok = FALSE;
	}
	if (ok)
		ok = conn_flush(self->leader);
	if (!ok)
		member_drop(self);
}

/* ------------------------------------------------------------------ */
/* Public                                                             */

LfMultiboxLink *
lf_multibox_link_new(
	LfMultiboxRole   role,
	const gchar     *group,
	const gchar     *profile,
	const gchar     *runtime_dir,
	GError         **error
){
	g_autoptr(LfMultiboxLink) self = NULL;
	g_autofree gchar *file = NULL;

	g_return_val_if_fail(role == LF_MULTIBOX_ROLE_LEADER || role == LF_MULTIBOX_ROLE_MEMBER, NULL);

	if (!lf_multibox_group_is_valid(group)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "multibox: bad group name '%s' (1 .. %d letters, digits, '-' and '_')",
		            group != NULL ? group : "", LF_MULTIBOX_GROUP_MAX);
		return NULL;
	}
	if (profile == NULL)
		profile = lf_profile_get_name(lf_profile_get_active());
	if (!token_ok(profile, FALSE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "multibox: bad profile name");
		return NULL;
	}

	self = (LfMultiboxLink *)g_object_new(LF_TYPE_MULTIBOX_LINK, NULL);
	self->role = role;
	self->group = g_strdup(group);
	self->profile = g_strdup(profile);
	self->directory = lf_multibox_get_directory(runtime_dir);
	if (!lf_multibox_ensure_directory(self->directory, error))
		return NULL;
	self->secret = lf_multibox_load_secret(self->directory, error);
	if (self->secret == NULL)
		return NULL;
	file = g_strconcat(group, ".sock", NULL);
	self->socket_path = g_build_filename(self->directory, file, NULL);
	if (role == LF_MULTIBOX_ROLE_LEADER && !listen_on(self, error))
		return NULL;
	return g_steal_pointer(&self);
}

LfMultiboxRole
lf_multibox_link_get_role(LfMultiboxLink *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), LF_MULTIBOX_ROLE_MEMBER);
	return self->role;
}

const gchar *
lf_multibox_link_get_group(LfMultiboxLink *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), NULL);
	return self->group;
}

const gchar *
lf_multibox_link_get_socket_path(LfMultiboxLink *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), NULL);
	return self->socket_path;
}

void
lf_multibox_link_iterate(LfMultiboxLink *self)
{
	g_return_if_fail(LF_IS_MULTIBOX_LINK(self));
	if (self->role == LF_MULTIBOX_ROLE_LEADER) {
		if (self->listen_fd >= 0)
			leader_iterate(self);
	} else {
		member_iterate(self);
	}
}

guint
lf_multibox_link_broadcast(
	LfMultiboxLink *self,
	const gchar    *action
){
	g_autofree gchar *line = NULL;
	guint sent;
	guint i;

	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), 0);
	if (self->role != LF_MULTIBOX_ROLE_LEADER || !lf_multibox_action_is_valid(action))
		return 0;
	line = g_strconcat("action ", action, NULL);
	sent = 0;
	for (i = 0; i < self->conns->len; i++) {
		Conn *conn;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		/* nothing reaches a peer before it proved itself */
		if (conn->authed && conn_queue(conn, line) && conn_flush(conn))
			sent++;
	}
	return sent;
}

guint
lf_multibox_link_broadcast_hold(
	LfMultiboxLink *self,
	const gchar    *action,
	gboolean        down
){
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), 0);
	if (self->role != LF_MULTIBOX_ROLE_LEADER || !lf_multibox_action_is_valid(action))
		return 0;
	return leader_fanout(self, action, down, NULL, FALSE);
}

guint
lf_multibox_link_send_hold(
	LfMultiboxLink *self,
	const gchar    *action,
	gboolean        down,
	gboolean        everyone
){
	g_autofree gchar *line = NULL;

	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), 0);
	if (!lf_multibox_action_is_valid(action))
		return 0;
	if (self->role == LF_MULTIBOX_ROLE_LEADER)
		return leader_fanout(self, action, down, NULL, !everyone);
	/* a member that is the source sends it up; the leader relays */
	if (self->leader == NULL || !self->leader->authed)
		return 0;
	line = g_strconcat(everyone ? (down ? "up hold " : "up let ") : (down ? "up rr-hold " : "up rr-let "),
	                   action, NULL);
	return conn_queue(self->leader, line) && conn_flush(self->leader) ? 1 : 0;
}

void
lf_multibox_link_set_round_robin(
	LfMultiboxLink *self,
	gboolean        on
){
	g_return_if_fail(LF_IS_MULTIBOX_LINK(self));
	self->round_robin = on;
}

gboolean
lf_multibox_link_get_round_robin(LfMultiboxLink *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), FALSE);
	return self->round_robin;
}

void
lf_multibox_link_set_name(
	LfMultiboxLink *self,
	const gchar    *name
){
	g_return_if_fail(LF_IS_MULTIBOX_LINK(self));
	if (name != NULL && (!token_ok(name, TRUE) || strlen(name) > LF_ONLINE_MAX_DISPLAY_NAME))
		name = NULL;
	if (g_strcmp0(name, self->name) == 0)
		return;
	g_free(self->name);
	self->name = g_strdup(name);
	member_send_name(self);
}

gboolean
lf_multibox_link_is_connected(LfMultiboxLink *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), FALSE);
	if (self->role == LF_MULTIBOX_ROLE_LEADER)
		return self->listen_fd >= 0;
	return self->leader != NULL && self->leader->authed;
}

guint
lf_multibox_link_get_peer_count(LfMultiboxLink *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), 0);
	return self->role == LF_MULTIBOX_ROLE_LEADER ? authed_count(self) : 0;
}

gchar **
lf_multibox_link_list_peers(LfMultiboxLink *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), NULL);
	out = g_ptr_array_new();
	for (i = 0; self->role == LF_MULTIBOX_ROLE_LEADER && i < self->conns->len; i++) {
		Conn *conn;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		if (conn->authed)
			g_ptr_array_add(out, conn->name != NULL
			                     ? g_strdup_printf("%s=%s", conn->profile, conn->name)
			                     : g_strdup(conn->profile));
	}
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

gchar **
lf_multibox_link_list_peer_names(LfMultiboxLink *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), NULL);
	out = g_ptr_array_new();
	for (i = 0; self->role == LF_MULTIBOX_ROLE_LEADER && i < self->conns->len; i++) {
		Conn *conn;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		if (conn->authed && conn->name != NULL)
			g_ptr_array_add(out, g_strdup(conn->name));
	}
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

guint
lf_multibox_link_get_refused_count(LfMultiboxLink *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), 0);
	return self->refused;
}

const gchar *
lf_multibox_link_get_last_refusal(LfMultiboxLink *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX_LINK(self), NULL);
	return self->last_refusal;
}

static void
lf_multibox_link_finalize(GObject *object)
{
	LfMultiboxLink *self;

	self = LF_MULTIBOX_LINK(object);
	g_ptr_array_unref(self->conns);
	g_clear_pointer(&self->leader, conn_free);
	if (self->listen_fd >= 0) {
		close(self->listen_fd);
		/* the socket goes with its leader, so the next one binds cleanly */
		if (self->socket_path != NULL)
			g_unlink(self->socket_path);
	}
	g_free(self->group);
	g_free(self->profile);
	g_free(self->directory);
	g_free(self->socket_path);
	g_clear_pointer(&self->secret, g_bytes_unref);
	g_free(self->name);
	g_free(self->last_refusal);
	g_hash_table_unref(self->rr_held);
	G_OBJECT_CLASS(lf_multibox_link_parent_class)->finalize(object);
}

static void
lf_multibox_link_class_init(LfMultiboxLinkClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_multibox_link_finalize;

	signals[SIGNAL_ACTION] = g_signal_new("action", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	signals[SIGNAL_HOLD] = g_signal_new("hold", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_BOOLEAN);
	signals[SIGNAL_PEERS_CHANGED] = g_signal_new("peers-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_multibox_link_init(LfMultiboxLink *self)
{
	self->listen_fd = -1;
	self->conns = g_ptr_array_new_with_free_func(conn_free);
	self->next_serial = 1;
	self->rr_held = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}
