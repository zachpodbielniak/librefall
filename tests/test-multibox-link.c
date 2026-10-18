/*
 * test-multibox-link.c - the local key broadcast between one player's
 *                        own clients (M16, U16.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every test gives the links a temporary runtime directory.
 * Authenticated members receive the leader's actions; a peer without the
 * secret, a silent one, one that floods a line, and a fake leader are
 * refused; the directory, the secret and the socket are private (0700,
 * 0600, 0600, a Unix socket and nothing else).
 */

#include <librefall.h>

#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <glib/gstdio.h>

typedef struct {
	gchar     *runtime;
	GPtrArray *actions;   /* gchar*: "who:action" */
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	f->runtime = g_dir_make_tmp("lf-multibox-XXXXXX", &error);
	g_assert_no_error(error);
	f->actions = g_ptr_array_new_with_free_func(g_free);
}

static void
remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = g_build_filename(path, name, NULL);

		if (g_file_test(child, G_FILE_TEST_IS_DIR) && !g_file_test(child, G_FILE_TEST_IS_SYMLINK))
			remove_tree(child);
		else
			g_unlink(child);
	}
	g_rmdir(path);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	remove_tree(f->runtime);
	g_free(f->runtime);
	g_ptr_array_unref(f->actions);
}

static void
on_action(
	LfMultiboxLink *link,
	const gchar    *action,
	gpointer        user_data
){
	Fx *f;

	f = (Fx *)user_data;
	g_ptr_array_add(f->actions, g_strdup_printf("%s:%s", (const gchar *)g_object_get_data(G_OBJECT(link), "who"),
	                                            action));
}

static LfMultiboxLink *
member(
	Fx          *f,
	const gchar *profile
){
	g_autoptr(GError) error = NULL;
	LfMultiboxLink *link;

	link = lf_multibox_link_new(LF_MULTIBOX_ROLE_MEMBER, "box", profile, f->runtime, &error);
	g_assert_no_error(error);
	g_assert_nonnull(link);
	g_object_set_data_full(G_OBJECT(link), "who", g_strdup(profile), g_free);
	g_signal_connect(link, "action", G_CALLBACK(on_action), f);
	return link;
}

/* iterates every link until @done or two seconds pass */
static gboolean
pump(
	LfMultiboxLink **links,
	guint            n,
	gboolean       (*done)(LfMultiboxLink **links),
	gdouble          seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	for (;;) {
		guint i;

		for (i = 0; i < n; i++) {
			if (links[i] != NULL)
				lf_multibox_link_iterate(links[i]);
		}
		if (done != NULL && done(links))
			return TRUE;
		if (g_get_monotonic_time() > deadline)
			return done == NULL;
		g_usleep(1000);
	}
}

static gboolean
two_members(LfMultiboxLink **links)
{
	return lf_multibox_link_get_peer_count(links[0]) == 2 && lf_multibox_link_is_connected(links[1]) &&
	       lf_multibox_link_is_connected(links[2]);
}

/* a raw client of the group's socket (no secret) */
static gint
raw_connect(const gchar *path)
{
	struct sockaddr_un address;
	gint fd;

	memset(&address, 0, sizeof(address));
	address.sun_family = AF_UNIX;
	g_strlcpy(address.sun_path, path, sizeof(address.sun_path));
	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	g_assert_cmpint(fd, >=, 0);
	g_assert_cmpint(connect(fd, (struct sockaddr *)&address, sizeof(address)), ==, 0);
	return fd;
}

/* what arrived on a raw socket within @seconds (the leader iterated) */
static gchar *
raw_read(
	gint            fd,
	LfMultiboxLink *leader,
	gdouble         seconds
){
	GString *text;
	gint64 deadline;

	text = g_string_new(NULL);
	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		gchar buffer[512];
		ssize_t r;

		if (leader != NULL)
			lf_multibox_link_iterate(leader);
		r = recv(fd, buffer, sizeof(buffer), MSG_DONTWAIT);
		if (r > 0)
			g_string_append_len(text, buffer, r);
		else if (r == 0)
			break;
		g_usleep(1000);
	}
	return g_string_free(text, FALSE);
}

/* ------------------------------------------------------------------ */

static void
test_names(void)
{
	g_assert_true(lf_multibox_group_is_valid("box"));
	g_assert_true(lf_multibox_group_is_valid("raid_2-b"));
	g_assert_false(lf_multibox_group_is_valid(NULL));
	g_assert_false(lf_multibox_group_is_valid(""));
	g_assert_false(lf_multibox_group_is_valid("-box"));
	g_assert_false(lf_multibox_group_is_valid("../x"));
	g_assert_false(lf_multibox_group_is_valid("a/b"));
	g_assert_false(lf_multibox_group_is_valid("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
	g_assert_true(lf_multibox_action_is_valid("action-bar-1-3"));
	g_assert_false(lf_multibox_action_is_valid("Jump"));
	g_assert_false(lf_multibox_action_is_valid("jump now"));
	g_assert_false(lf_multibox_action_is_valid(""));
}

/* authenticated members get every broadcast; names and profiles listed */
static void
test_broadcast(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) peers = NULL;
	g_auto(GStrv) names = NULL;
	LfMultiboxLink *links[3];

	(void)data;
	links[0] = lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "box-1", f->runtime, &error);
	g_assert_no_error(error);
	g_assert_true(lf_multibox_link_is_connected(links[0]));
	g_assert_cmpint(lf_multibox_link_get_role(links[0]), ==, LF_MULTIBOX_ROLE_LEADER);
	links[1] = member(f, "box-2");
	links[2] = member(f, "box-3");
	g_assert_true(pump(links, 3, two_members, 3.0));
	g_assert_cmpuint(lf_multibox_link_get_refused_count(links[0]), ==, 0);

	/* a second leader of the group is refused; a member of another group
	 * waits alone */
	g_assert_null(lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "x", f->runtime, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* broadcasts reach both members in order; a bad action goes nowhere */
	g_assert_cmpuint(lf_multibox_link_broadcast(links[0], "jump"), ==, 2);
	g_assert_cmpuint(lf_multibox_link_broadcast(links[0], "action-bar-1-2"), ==, 2);
	g_assert_cmpuint(lf_multibox_link_broadcast(links[0], "Bad Action"), ==, 0);
	g_assert_cmpuint(lf_multibox_link_broadcast(links[1], "jump"), ==, 0);
	pump(links, 3, NULL, 0.2);
	g_assert_cmpuint(f->actions->len, ==, 4);
	g_assert_cmpstr(g_ptr_array_index(f->actions, 0), ==, "box-2:jump");
	g_assert_cmpstr(g_ptr_array_index(f->actions, 2), ==, "box-3:jump");
	g_assert_cmpstr(g_ptr_array_index(f->actions, 3), ==, "box-3:action-bar-1-2");

	/* members report their display names */
	lf_multibox_link_set_name(links[1], "Brienne");
	lf_multibox_link_set_name(links[2], "Bad\nName");
	pump(links, 3, NULL, 0.2);
	peers = lf_multibox_link_list_peers(links[0]);
	g_assert_cmpuint(g_strv_length(peers), ==, 2);
	g_assert_cmpstr(peers[0], ==, "box-2=Brienne");
	g_assert_cmpstr(peers[1], ==, "box-3");
	names = lf_multibox_link_list_peer_names(links[0]);
	g_assert_cmpuint(g_strv_length(names), ==, 1);
	g_assert_cmpstr(names[0], ==, "Brienne");

	/* a member that goes is gone; the leader going drops the others, who
	 * reconnect to the next leader */
	g_object_unref(links[2]);
	links[2] = NULL;
	pump(links, 3, NULL, 0.2);
	g_assert_cmpuint(lf_multibox_link_get_peer_count(links[0]), ==, 1);
	g_object_unref(links[0]);
	links[0] = NULL;
	pump(links, 3, NULL, 0.2);
	g_assert_false(lf_multibox_link_is_connected(links[1]));
	links[0] = lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "box-1", f->runtime, &error);
	g_assert_no_error(error);
	pump(links, 2, NULL, 1.5);
	g_assert_true(lf_multibox_link_is_connected(links[1]));
	g_assert_cmpuint(lf_multibox_link_get_peer_count(links[0]), ==, 1);
	g_object_unref(links[0]);
	g_object_unref(links[1]);
}

/* the directory, the secret and the socket are private; nothing listens
 * on the network */
static void
test_private(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMultiboxLink) leader = NULL;
	g_autoptr(GBytes) one = NULL;
	g_autoptr(GBytes) two = NULL;
	g_autofree gchar *directory = NULL;
	g_autofree gchar *secret = NULL;
	struct stat st;

	(void)data;
	leader = lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "box-1", f->runtime, &error);
	g_assert_no_error(error);
	directory = lf_multibox_get_directory(f->runtime);
	g_assert_true(g_str_has_prefix(lf_multibox_link_get_socket_path(leader), directory));

	g_assert_cmpint(lstat(directory, &st), ==, 0);
	g_assert_true(S_ISDIR(st.st_mode));
	g_assert_cmpuint(st.st_mode & 0777, ==, 0700);
	g_assert_cmpint(lstat(lf_multibox_link_get_socket_path(leader), &st), ==, 0);
	g_assert_true(S_ISSOCK(st.st_mode));
	g_assert_cmpuint(st.st_mode & 0777, ==, 0600);
	g_assert_cmpuint(st.st_uid, ==, getuid());
	secret = g_build_filename(directory, "secret", NULL);
	g_assert_cmpint(lstat(secret, &st), ==, 0);
	g_assert_true(S_ISREG(st.st_mode));
	g_assert_cmpuint(st.st_mode & 0777, ==, 0600);

	/* the secret stays the same across loads, and is 32 bytes */
	one = lf_multibox_load_secret(directory, &error);
	two = lf_multibox_load_secret(directory, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(one), ==, 32);
	g_assert_true(g_bytes_equal(one, two));

	/* a Unix socket: the path is the address, there is no port */
	{
		struct sockaddr_un address;
		gint fd;

		fd = raw_connect(lf_multibox_link_get_socket_path(leader));
		memset(&address, 0, sizeof(address));
		{
			socklen_t length = sizeof(address);

			g_assert_cmpint(getpeername(fd, (struct sockaddr *)&address, &length), ==, 0);
		}
		g_assert_cmpint(address.sun_family, ==, AF_UNIX);
		g_assert_cmpstr(address.sun_path, ==, lf_multibox_link_get_socket_path(leader));
		close(fd);
	}

	/* a leader that died leaves a stale socket; the next one replaces it */
	{
		g_autofree gchar *stale_path = NULL;
		g_autoptr(LfMultiboxLink) next = NULL;
		struct sockaddr_un address;
		gint fd;

		stale_path = g_build_filename(directory, "old.sock", NULL);
		memset(&address, 0, sizeof(address));
		address.sun_family = AF_UNIX;
		g_strlcpy(address.sun_path, stale_path, sizeof(address.sun_path));
		fd = socket(AF_UNIX, SOCK_STREAM, 0);
		g_assert_cmpint(bind(fd, (struct sockaddr *)&address, sizeof(address)), ==, 0);
		close(fd);
		next = lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "old", "box-1", f->runtime, &error);
		g_assert_no_error(error);
		g_assert_nonnull(next);
	}
}

/* unsafe directories and secret files are refused, never repaired */
static void
test_unsafe(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *directory = NULL;
	g_autofree gchar *secret = NULL;
	g_autofree gchar *target = NULL;
	struct stat st;

	(void)data;
	directory = lf_multibox_get_directory(f->runtime);
	g_assert_cmpint(g_mkdir_with_parents(directory, 0700), ==, 0);

	/* a directory others can enter */
	g_assert_cmpint(g_chmod(directory, 0755), ==, 0);
	g_assert_null(lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "a", f->runtime, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lstat(directory, &st), ==, 0);
	g_assert_cmpuint(st.st_mode & 0777, ==, 0755);
	g_assert_cmpint(g_chmod(directory, 0700), ==, 0);

	/* a secret others can read */
	secret = g_build_filename(directory, "secret", NULL);
	g_assert_true(g_file_set_contents(secret, "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n",
	                                  -1, NULL));
	g_assert_cmpint(g_chmod(secret, 0644), ==, 0);
	g_assert_null(lf_multibox_load_secret(directory, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_multibox_link_new(LF_MULTIBOX_ROLE_MEMBER, "box", "a", f->runtime, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* a damaged one */
	g_assert_cmpint(g_chmod(secret, 0600), ==, 0);
	g_assert_true(g_file_set_contents(secret, "not hex at all", -1, NULL));
	g_assert_cmpint(g_chmod(secret, 0600), ==, 0);
	g_assert_null(lf_multibox_load_secret(directory, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a symbolic link in its place */
	g_unlink(secret);
	target = g_build_filename(f->runtime, "elsewhere", NULL);
	g_assert_true(g_file_set_contents(target, "x", -1, NULL));
	g_assert_cmpint(symlink(target, secret), ==, 0);
	g_assert_null(lf_multibox_load_secret(directory, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_unlink(secret);

	/* bad groups */
	g_assert_null(lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "../up", "a", f->runtime, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* peers without the secret, silent ones and floods get nothing */
static void
test_refused(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMultiboxLink *links[2];
	g_autofree gchar *hello = NULL;
	g_autofree gchar *answer = NULL;
	g_autofree gchar *silent_text = NULL;
	g_autofree gchar *forged = NULL;
	gchar flood[600];
	gint fd;
	gint silent;

	(void)data;
	links[0] = lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "box-1", f->runtime, &error);
	g_assert_no_error(error);
	links[1] = NULL;

	/* --- a peer that does not know the secret --- */
	fd = raw_connect(lf_multibox_link_get_socket_path(links[0]));
	hello = raw_read(fd, links[0], 0.2);
	g_assert_true(g_str_has_prefix(hello, "LFMB1 hello "));
	forged = g_strdup_printf("auth intruder %064d %064d\n", 0, 0);
	g_assert_cmpint(send(fd, forged, strlen(forged), 0), ==, (gssize)strlen(forged));
	answer = raw_read(fd, links[0], 0.3);
	g_assert_true(g_str_has_prefix(answer, "refused"));
	g_assert_cmpuint(lf_multibox_link_get_peer_count(links[0]), ==, 0);
	g_assert_cmpuint(lf_multibox_link_get_refused_count(links[0]), ==, 1);
	g_assert_cmpstr(lf_multibox_link_get_last_refusal(links[0]), ==, "a wrong proof of the secret");
	/* it never hears a broadcast */
	g_assert_cmpuint(lf_multibox_link_broadcast(links[0], "jump"), ==, 0);
	close(fd);

	/* --- a peer that never answers is dropped at the deadline --- */
	silent = raw_connect(lf_multibox_link_get_socket_path(links[0]));
	silent_text = raw_read(silent, links[0], LF_MULTIBOX_HANDSHAKE_SECONDS + 0.5);
	g_assert_true(g_str_has_prefix(silent_text, "LFMB1 hello "));
	g_assert_cmpuint(lf_multibox_link_get_refused_count(links[0]), ==, 2);
	g_assert_cmpstr(lf_multibox_link_get_last_refusal(links[0]), ==, "the handshake timed out");
	close(silent);

	/* --- a line longer than any line --- */
	fd = raw_connect(lf_multibox_link_get_socket_path(links[0]));
	memset(flood, 'a', sizeof(flood));
	g_assert_cmpint(send(fd, flood, sizeof(flood), 0), ==, (gssize)sizeof(flood));
	g_free(raw_read(fd, links[0], 0.3));
	g_assert_cmpuint(lf_multibox_link_get_refused_count(links[0]), ==, 3);
	close(fd);

	/* --- a real member still joins and hears the leader --- */
	links[1] = member(f, "box-2");
	g_assert_true(pump(links, 2, NULL, 0.3));
	g_assert_cmpuint(lf_multibox_link_get_peer_count(links[0]), ==, 1);
	g_assert_cmpuint(lf_multibox_link_broadcast(links[0], "jump"), ==, 1);
	pump(links, 2, NULL, 0.1);
	g_assert_cmpuint(f->actions->len, ==, 1);
	g_object_unref(links[0]);
	g_object_unref(links[1]);
}

/* a fake leader that cannot prove the secret is refused by a member,
 * whatever it sends after */
static void
test_fake_leader(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMultiboxLink) link = NULL;
	g_autofree gchar *directory = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *auth = NULL;
	struct sockaddr_un address;
	const gchar *lie;
	gint listener;
	gint fd;
	gint64 deadline;

	(void)data;
	directory = lf_multibox_get_directory(f->runtime);
	g_assert_true(lf_multibox_ensure_directory(directory, &error));
	path = g_build_filename(directory, "box.sock", NULL);
	memset(&address, 0, sizeof(address));
	address.sun_family = AF_UNIX;
	g_strlcpy(address.sun_path, path, sizeof(address.sun_path));
	listener = socket(AF_UNIX, SOCK_STREAM, 0);
	g_assert_cmpint(bind(listener, (struct sockaddr *)&address, sizeof(address)), ==, 0);
	g_assert_cmpint(listen(listener, 1), ==, 0);

	link = member(f, "box-2");
	lf_multibox_link_iterate(link);
	fd = accept(listener, NULL, NULL);
	g_assert_cmpint(fd, >=, 0);
	lie = "LFMB1 hello 0000000000000000000000000000000000000000000000000000000000000000\n";
	g_assert_cmpint(send(fd, lie, strlen(lie), 0), ==, (gssize)strlen(lie));
	deadline = g_get_monotonic_time() + G_USEC_PER_SEC;
	auth = NULL;
	while (g_get_monotonic_time() < deadline && auth == NULL) {
		gchar buffer[512];
		ssize_t r;

		lf_multibox_link_iterate(link);
		r = recv(fd, buffer, sizeof(buffer) - 1, MSG_DONTWAIT);
		if (r > 0) {
			buffer[r] = '\0';
			auth = g_strdup(buffer);
		}
		g_usleep(1000);
	}
	g_assert_nonnull(auth);
	g_assert_true(g_str_has_prefix(auth, "auth box-2 "));
	lie = "ok 0000000000000000000000000000000000000000000000000000000000000000\naction jump\n";
	g_assert_cmpint(send(fd, lie, strlen(lie), 0), ==, (gssize)strlen(lie));
	deadline = g_get_monotonic_time() + 200 * G_TIME_SPAN_MILLISECOND;
	while (g_get_monotonic_time() < deadline) {
		lf_multibox_link_iterate(link);
		g_usleep(1000);
	}
	g_assert_false(lf_multibox_link_is_connected(link));
	g_assert_cmpuint(lf_multibox_link_get_refused_count(link), ==, 1);
	g_assert_cmpstr(lf_multibox_link_get_last_refusal(link), ==, "the leader failed its proof of the secret");
	g_assert_cmpuint(f->actions->len, ==, 0);
	close(fd);
	close(listener);
	g_unlink(path);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/multibox/link/names", test_names);
	g_test_add("/multibox/link/broadcast", Fx, NULL, fx_setup, test_broadcast, fx_teardown);
	g_test_add("/multibox/link/private", Fx, NULL, fx_setup, test_private, fx_teardown);
	g_test_add("/multibox/link/unsafe", Fx, NULL, fx_setup, test_unsafe, fx_teardown);
	g_test_add("/multibox/link/refused", Fx, NULL, fx_setup, test_refused, fx_teardown);
	g_test_add("/multibox/link/fake-leader", Fx, NULL, fx_setup, test_fake_leader, fx_teardown);
	return g_test_run();
}
