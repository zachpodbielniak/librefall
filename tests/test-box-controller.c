/*
 * test-box-controller.c - the multibox controller: the gowl client and
 *                         placer against a mock gowl socket, swapping
 *                         the main box, the focus, gowl's events, the
 *                         box channel with clients, commands, the saved
 *                         seating, sway and no compositor (M22, U22.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the mock compositor (fixtures/lf-test-gowl.c) and the box
 * channel live in short temporary directories; $GOWL_SOCKET and
 * $SWAYSOCK are cleared so nothing can reach the user's desktop.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-gowl.h"

#define WAIT_US (5 * G_USEC_PER_SEC)

typedef gboolean (*Ready) (gpointer data);

/* turns the main context (and the clients) until @ready or the time is up */
static gboolean
spin(
	GPtrArray *clients,
	Ready      ready,
	gpointer   data
){
	gint64 until;

	until = g_get_monotonic_time() + WAIT_US;
	while (g_get_monotonic_time() < until) {
		guint i;

		for (i = 0; clients != NULL && i < clients->len; i++)
			lf_box_client_iterate(LF_BOX_CLIENT(g_ptr_array_index(clients, i)));
		while (g_main_context_iteration(NULL, FALSE))
			;
		if (ready != NULL && ready(data))
			return TRUE;
		g_usleep(2000);
	}
	return ready == NULL;
}

/* spins a fixed while (for "nothing more happens") */
static void
settle(
	GPtrArray *clients,
	guint      ms
){
	gint64 until;

	until = g_get_monotonic_time() + (gint64)ms * 1000;
	while (g_get_monotonic_time() < until) {
		guint i;

		for (i = 0; clients != NULL && i < clients->len; i++)
			lf_box_client_iterate(LF_BOX_CLIENT(g_ptr_array_index(clients, i)));
		while (g_main_context_iteration(NULL, FALSE))
			;
		g_usleep(2000);
	}
}

static gchar *
short_dir(void)
{
	g_autoptr(GError) error = NULL;
	gchar *dir;

	/* sockets need short paths (108 bytes) */
	dir = g_dir_make_tmp("lfbc-XXXXXX", &error);
	g_assert_no_error(error);
	return dir;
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

/* ------------------------------------------------------------------ */
/* The gowl client                                                    */

typedef struct {
	GPtrArray *events;
	gboolean   closed;
} Heard;

static void
on_event(
	LfGowlClient *client,
	const gchar  *name,
	JsonObject   *data,
	gpointer      user_data
){
	(void)client;
	(void)data;
	g_ptr_array_add(((Heard *)user_data)->events, g_strdup(name));
}

static void
on_closed(
	LfGowlClient *client,
	gpointer      user_data
){
	(void)client;
	((Heard *)user_data)->closed = TRUE;
}

static gboolean
heard_one(gpointer data)
{
	return ((Heard *)data)->events->len > 0;
}

static gboolean
heard_closed(gpointer data)
{
	return ((Heard *)data)->closed;
}

static void
test_gowl_client(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(LfGowlClient) client = NULL;
	g_autoptr(LfGowlClient) nobody = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(JsonObject) params = NULL;
	g_autoptr(JsonObject) data = NULL;
	static const gchar * const patterns[] = { "window.*", NULL };
	LfTestGowl *gowl;
	Heard heard;

	dir = short_dir();
	path = g_build_filename(dir, "gowl.sock", NULL);
	gowl = lf_test_gowl_new(path);
	lf_test_gowl_add_monitor(gowl, "DP-1", 0, 0, 2560, 2880, 0, TRUE, 1);

	/* --- the socket from the environment --- */
	g_setenv("GOWL_SOCKET", path, TRUE);
	{
		g_autofree gchar *found = lf_gowl_client_default_socket();

		g_assert_cmpstr(found, ==, path);
	}
	g_unsetenv("GOWL_SOCKET");

	/* --- calls, results and errors by code --- */
	client = lf_gowl_client_new(path);
	g_assert_false(lf_gowl_client_is_connected(client));
	g_assert_true(lf_gowl_client_connect(client, &error));
	g_assert_no_error(error);
	g_assert_true(lf_gowl_client_is_connected(client));
	result = lf_gowl_client_call(client, "monitors.list", NULL, &error);
	g_assert_no_error(error);
	g_assert_true(JSON_NODE_HOLDS_ARRAY(result));
	g_assert_cmpuint(json_array_get_length(json_node_get_array(result)), ==, 1);
	g_assert_null(lf_gowl_client_call(client, "no.such", NULL, &error));
	g_assert_error(error, LF_GOWL_ERROR, LF_GOWL_ERROR_NO_METHOD);
	g_clear_error(&error);
	params = json_object_new();
	json_object_set_int_member(params, "id", 9999);
	g_assert_null(lf_gowl_client_call(client, "window.focus", params, &error));
	g_assert_error(error, LF_GOWL_ERROR, LF_GOWL_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* the connection stays usable after an error answer */
	g_assert_true(lf_gowl_client_connect(client, &error));

	/* --- events on their own connection --- */
	heard.events = g_ptr_array_new_with_free_func(g_free);
	heard.closed = FALSE;
	g_signal_connect(client, "event", G_CALLBACK(on_event), &heard);
	g_signal_connect(client, "closed", G_CALLBACK(on_closed), &heard);
	g_assert_true(lf_gowl_client_subscribe(client, patterns, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_test_gowl_subscribers(gowl), ==, 1);
	data = json_object_new();
	json_object_set_null_member(data, "id");
	lf_test_gowl_push(gowl, "window.focus", data);
	g_assert_true(spin(NULL, heard_one, &heard));
	g_assert_cmpstr(g_ptr_array_index(heard.events, 0), ==, "window.focus");

	/* --- the compositor goes away --- */
	lf_test_gowl_free(gowl);
	g_assert_true(spin(NULL, heard_closed, &heard));
	g_assert_null(lf_gowl_client_call(client, "rpc.ping", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	g_clear_error(&error);
	g_ptr_array_unref(heard.events);

	/* nothing listening */
	nobody = lf_gowl_client_new("/nonexistent/lf-gowl.sock");
	g_assert_false(lf_gowl_client_connect(nobody, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	remove_tree(dir);
}

/* ------------------------------------------------------------------ */
/* The gowl placer and the controller                                 */

typedef struct {
	gchar           *dir;
	LfTestGowl      *gowl;
	LfGowlClient    *client;
	LfBoxPlacer     *placer;
	LfBoxLayoutSet  *layouts;
	LfBoxController *controller;
	gint64           windows[11];   /* by box */
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	guint box;

	(void)data;
	f->dir = short_dir();
	path = g_build_filename(f->dir, "gowl.sock", NULL);
	f->gowl = lf_test_gowl_new(path);
	lf_test_gowl_add_monitor(f->gowl, "DP-1", 0, 0, 2560, 2880, 0, TRUE, 1);
	/* ten box windows: native ones by pid, box 3 an XWayland one known
	 * by its title only, box 9 on another tag */
	for (box = 1; box <= 10; box++) {
		g_autofree gchar *title = g_strdup_printf("librefall-box-%u - Hero %u", box, box);

		f->windows[box] = lf_test_gowl_add_window(f->gowl, box == 3 ? 0 : 5000 + (gint)box, title,
		                                          box == 9 ? 2u : 1u);
	}
	/* somebody else's window is never touched */
	(void)lf_test_gowl_add_window(f->gowl, 77, "foot", 1);

	f->client = lf_gowl_client_new(path);
	f->placer = LF_BOX_PLACER(lf_box_placer_gowl_new(f->client, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_box_placer_get_name(f->placer), ==, "gowl");
	g_assert_true(lf_box_placer_get_positions_windows(f->placer));
	f->layouts = lf_box_layout_set_new();
	f->controller = lf_box_controller_new("box", 10, f->layouts, f->placer);
	for (box = 1; box <= 10; box++) {
		if (box != 3)
			lf_box_controller_set_box_pid(f->controller, box, 5000 + (GPid)box);
	}
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->controller);
	g_clear_object(&f->placer);
	g_clear_object(&f->layouts);
	g_clear_object(&f->client);
	lf_test_gowl_free(f->gowl);
	remove_tree(f->dir);
	g_free(f->dir);
}

/* the frame window.set_geometry last gave window @id */
static gboolean
applied_frame(
	Fx        *f,
	gint64     id,
	LfBoxRect *out
){
	g_autoptr(GPtrArray) calls = NULL;
	gint i;

	calls = lf_test_gowl_calls(f->gowl, "window.set_geometry");
	for (i = (gint)calls->len - 1; i >= 0; i--) {
		JsonObject *params;

		params = (JsonObject *)g_ptr_array_index(calls, (guint)i);
		if (json_object_get_int_member(params, "id") != id)
			continue;
		g_assert_cmpstr(json_object_get_string_member(params, "relative_to"), ==, "layout");
		out->x = (gint)json_object_get_int_member(params, "x");
		out->y = (gint)json_object_get_int_member(params, "y");
		out->width = (gint)json_object_get_int_member(params, "width");
		out->height = (gint)json_object_get_int_member(params, "height");
		return TRUE;
	}
	return FALSE;
}

static void
assert_frame(
	const LfBoxRect *a,
	const LfBoxRect *b
){
	g_assert_cmpint(a->x, ==, b->x);
	g_assert_cmpint(a->y, ==, b->y);
	g_assert_cmpint(a->width, ==, b->width);
	g_assert_cmpint(a->height, ==, b->height);
}

static guint
count_calls(
	Fx          *f,
	const gchar *method
){
	g_autoptr(GPtrArray) calls = lf_test_gowl_calls(f->gowl, method);

	return calls->len;
}

static gint64
last_focus(Fx *f)
{
	g_autoptr(GPtrArray) calls = lf_test_gowl_calls(f->gowl, "window.focus");

	if (calls->len == 0)
		return 0;
	return json_object_get_int_member((JsonObject *)g_ptr_array_index(calls, calls->len - 1), "id");
}

static void
test_lineup_and_swap(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) tagged = NULL;
	LfBoxRect frame;
	LfBoxRect main_frame;
	LfBoxRect slot3_frame;
	guint box;

	(void)data;

	/* --- line up: each box window floated at its slot, no layout.apply
	 * (that call's output hit-test drops the top row onto a disabled
	 * panel that shares the origin) --- */
	g_assert_true(lf_box_controller_lineup(f->controller, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_box_layout_get_name(lf_box_controller_get_layout(f->controller)), ==, "tall-16x18");
	g_assert_cmpuint(count_calls(f, "layout.apply"), ==, 0);
	g_assert_cmpuint(count_calls(f, "window.set_geometry"), ==, 10);
	g_assert_cmpuint(count_calls(f, "window.send_to_monitor"), ==, 0);
	for (box = 1; box <= 10; box++) {
		g_assert_true(applied_frame(f, f->windows[box], &frame));
		assert_frame(&frame, &lf_box_controller_get_slot(f->controller, box)->frame);
		g_assert_cmpint(lf_box_placer_gowl_get_window(LF_BOX_PLACER_GOWL(f->placer), box), ==, f->windows[box]);
	}
	main_frame = lf_box_controller_get_slot(f->controller, 1)->frame;
	g_assert_cmpint(main_frame.y, ==, 1442);
	/* box 9 was on tag 2: moved to the tag DP-1 shows */
	tagged = lf_test_gowl_calls(f->gowl, "window.set_tags");
	g_assert_cmpuint(tagged->len, ==, 1);
	g_assert_cmpint(json_object_get_int_member((JsonObject *)g_ptr_array_index(tagged, 0), "id"), ==, f->windows[9]);
	g_assert_cmpint(json_object_get_int_member((JsonObject *)g_ptr_array_index(tagged, 0), "tags"), ==, 1);

	/* --- make box 4 main: 4 and 1 trade places, the focus follows --- */
	slot3_frame = lf_box_controller_get_slot(f->controller, 4)->frame;
	g_assert_true(lf_box_controller_set_main(f->controller, 4, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_box_controller_get_main(f->controller), ==, 4);
	g_assert_cmpuint(lf_box_controller_get_box_in_slot(f->controller, 3), ==, 1);
	g_assert_cmpuint(lf_box_controller_get_slot_of_box(f->controller, 4), ==, 0);
	g_assert_true(applied_frame(f, f->windows[4], &frame));
	assert_frame(&frame, &main_frame);
	g_assert_true(applied_frame(f, f->windows[1], &frame));
	assert_frame(&frame, &slot3_frame);
	g_assert_cmpint(last_focus(f), ==, f->windows[4]);
	g_assert_cmpuint(lf_box_controller_get_focused(f->controller), ==, 4);

	/* main again: nothing moves */
	g_assert_true(lf_box_controller_set_main(f->controller, 4, &error));
	g_assert_false(lf_box_controller_set_main(f->controller, 11, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* --- the focus: next, previous, wrapping, the XWayland box --- */
	g_assert_true(lf_box_controller_focus_step(f->controller, 1, &error));
	g_assert_cmpint(last_focus(f), ==, f->windows[5]);
	g_assert_true(lf_box_controller_focus(f->controller, 10, &error));
	g_assert_true(lf_box_controller_focus_step(f->controller, 1, &error));
	g_assert_cmpint(last_focus(f), ==, f->windows[1]);
	g_assert_true(lf_box_controller_focus_step(f->controller, -1, &error));
	g_assert_cmpint(last_focus(f), ==, f->windows[10]);
	g_assert_true(lf_box_controller_focus(f->controller, 3, &error));
	g_assert_cmpint(last_focus(f), ==, f->windows[3]);
	g_assert_no_error(error);

	/* --- without focus-follows-main the focus stays --- */
	lf_box_controller_set_focus_follows_main(f->controller, FALSE);
	g_assert_true(lf_box_controller_swap(f->controller, 4, 2, &error));
	g_assert_cmpuint(lf_box_controller_get_main(f->controller), ==, 2);
	g_assert_cmpint(last_focus(f), ==, f->windows[3]);

	/* --- the other window was never placed --- */
	{
		g_autoptr(GPtrArray) calls = lf_test_gowl_calls(f->gowl, "window.set_geometry");
		guint i;

		for (i = 0; i < calls->len; i++) {
			JsonObject *params;
			gboolean ours;
			guint box;

			params = (JsonObject *)g_ptr_array_index(calls, i);
			ours = FALSE;
			for (box = 1; box <= 10; box++) {
				if (json_object_get_int_member(params, "id") == f->windows[box])
					ours = TRUE;
			}
			g_assert_true(ours);
		}
	}
}

static gboolean
applied_more(gpointer data)
{
	Fx *f;
	g_autoptr(GPtrArray) calls = NULL;

	f = (Fx *)data;
	calls = lf_test_gowl_calls(f->gowl, "window.set_geometry");
	return calls->len > 0;
}

static gboolean
main_is_seven(gpointer data)
{
	return lf_box_controller_get_main(((Fx *)data)->controller) == 7;
}

static void
test_gowl_events(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonObject) added = NULL;
	g_autoptr(JsonObject) removed = NULL;
	g_autoptr(JsonObject) monitor = NULL;
	g_autoptr(JsonObject) focus = NULL;
	gint64 reopened;
	LfBoxRect frame;

	(void)data;
	g_assert_true(lf_box_controller_lineup(f->controller, &error));
	/* our own moves come back as window.changed at the target: no loop */
	settle(NULL, 400);
	lf_test_gowl_clear_calls(f->gowl);
	settle(NULL, 300);
	g_assert_cmpuint(count_calls(f, "window.set_geometry"), ==, 0);

	/* --- box 2's window closes and opens again: it is put back --- */
	lf_test_gowl_remove_window(f->gowl, f->windows[2]);
	removed = json_object_new();
	json_object_set_int_member(removed, "id", f->windows[2]);
	lf_test_gowl_push(f->gowl, "window.removed", removed);
	reopened = lf_test_gowl_add_window(f->gowl, 5002, "librefall", 4);
	added = json_object_new();
	json_object_set_int_member(added, "id", reopened);
	json_object_set_object_member(added, "window", lf_test_gowl_window_object(f->gowl, reopened));
	lf_test_gowl_push(f->gowl, "window.added", added);
	g_assert_true(spin(NULL, applied_more, f));
	g_assert_true(applied_frame(f, reopened, &frame));
	assert_frame(&frame, &lf_box_controller_get_slot(f->controller, 2)->frame);

	/* --- moved out of its slot: put back once --- */
	settle(NULL, 300);
	lf_test_gowl_clear_calls(f->gowl);
	{
		g_autoptr(JsonObject) changed = NULL;
		JsonObject *window;
		JsonArray *what;

		window = lf_test_gowl_window_object(f->gowl, f->windows[5]);
		json_object_set_int_member(window, "x", 7);
		changed = json_object_new();
		json_object_set_int_member(changed, "id", f->windows[5]);
		what = json_array_new();
		json_array_add_string_element(what, "geometry");
		json_object_set_array_member(changed, "changed", what);
		json_object_set_object_member(changed, "window", window);
		lf_test_gowl_push(f->gowl, "window.changed", changed);
		g_assert_true(spin(NULL, applied_more, f));
		settle(NULL, 300);
		lf_test_gowl_clear_calls(f->gowl);
		/* the same refusal again is left alone (a window that cannot
		 * take its size is no loop) */
		lf_test_gowl_push(f->gowl, "window.changed", changed);
		settle(NULL, 400);
		g_assert_cmpuint(count_calls(f, "window.set_geometry"), ==, 0);
	}

	/* --- left its output with the slot's rectangle: sent back once --- */
	settle(NULL, 300);
	lf_test_gowl_clear_calls(f->gowl);
	lf_test_gowl_set_window_monitor(f->gowl, f->windows[5], "eDP-1");
	{
		g_autoptr(JsonObject) changed = NULL;
		g_autoptr(GPtrArray) sent = NULL;
		JsonObject *window;
		JsonArray *what;

		window = lf_test_gowl_window_object(f->gowl, f->windows[5]);
		changed = json_object_new();
		json_object_set_int_member(changed, "id", f->windows[5]);
		what = json_array_new();
		json_array_add_string_element(what, "monitor");
		json_object_set_array_member(changed, "changed", what);
		json_object_set_object_member(changed, "window", window);
		lf_test_gowl_push(f->gowl, "window.changed", changed);
		g_assert_true(spin(NULL, applied_more, f));
		sent = lf_test_gowl_calls(f->gowl, "window.send_to_monitor");
		g_assert_cmpuint(sent->len, ==, 1);
		g_assert_cmpint(json_object_get_int_member((JsonObject *)g_ptr_array_index(sent, 0), "id"),
		                ==, f->windows[5]);
		g_assert_cmpstr(json_object_get_string_member((JsonObject *)g_ptr_array_index(sent, 0), "monitor"),
		                ==, "DP-1");
		settle(NULL, 300);
		lf_test_gowl_clear_calls(f->gowl);
		lf_test_gowl_set_window_monitor(f->gowl, f->windows[5], "eDP-1");
		window = lf_test_gowl_window_object(f->gowl, f->windows[5]);
		json_object_set_object_member(changed, "window", window);
		lf_test_gowl_push(f->gowl, "window.changed", changed);
		settle(NULL, 400);
		g_assert_cmpuint(count_calls(f, "window.send_to_monitor"), ==, 0);
	}

	/* --- the monitor changes: the layout follows its new shape --- */
	lf_test_gowl_clear_monitors(f->gowl);
	lf_test_gowl_add_monitor(f->gowl, "DP-1", 0, 0, 2560, 1440, 30, TRUE, 1);
	monitor = json_object_new();
	json_object_set_string_member(monitor, "name", "DP-1");
	lf_test_gowl_push(f->gowl, "monitor.changed", monitor);
	g_assert_true(spin(NULL, applied_more, f));
	g_assert_cmpstr(lf_box_layout_get_name(lf_box_controller_get_layout(f->controller)), ==, "wide-16x9");
	/* the bar's 30 pixels are outside the area */
	g_assert_cmpint(lf_box_controller_get_slot(f->controller, 1)->frame.y, ==, 30);

	/* --- main follows focus: a click on box 7 makes it main --- */
	lf_box_controller_set_main_follows_focus(f->controller, TRUE);
	focus = json_object_new();
	json_object_set_int_member(focus, "id", f->windows[7]);
	json_object_set_object_member(focus, "window", lf_test_gowl_window_object(f->gowl, f->windows[7]));
	lf_test_gowl_push(f->gowl, "window.focus", focus);
	g_assert_true(spin(NULL, main_is_seven, f));
	g_assert_cmpuint(lf_box_controller_get_focused(f->controller), ==, 7);
}

/* a box that opened on another output is sent to its slot's output.
 * a disabled panel at the same origin is not a place to lay out on,
 * and layout.apply is never asked to hit-test the center. */
static void
test_place_wrong_output(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) sent = NULL;
	LfBoxRect frame;
	JsonObject *call;

	(void)data;
	lf_test_gowl_add_monitor(f->gowl, "eDP-1", 0, 0, 2880, 1920, 30, FALSE, 1);
	lf_test_gowl_set_monitor_enabled(f->gowl, "eDP-1", FALSE);
	lf_test_gowl_set_window_monitor(f->gowl, f->windows[2], "eDP-1");
	g_assert_true(lf_box_controller_lineup(f->controller, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_box_layout_get_name(lf_box_controller_get_layout(f->controller)), ==, "tall-16x18");
	g_assert_cmpuint(count_calls(f, "layout.apply"), ==, 0);
	g_assert_cmpuint(count_calls(f, "window.set_geometry"), ==, 10);
	sent = lf_test_gowl_calls(f->gowl, "window.send_to_monitor");
	g_assert_cmpuint(sent->len, ==, 1);
	call = (JsonObject *)g_ptr_array_index(sent, 0);
	g_assert_cmpint(json_object_get_int_member(call, "id"), ==, f->windows[2]);
	g_assert_cmpstr(json_object_get_string_member(call, "monitor"), ==, "DP-1");
	g_assert_cmpint(json_object_get_int_member(call, "tags"), ==, 1);
	g_assert_true(applied_frame(f, f->windows[2], &frame));
	assert_frame(&frame, &lf_box_controller_get_slot(f->controller, 2)->frame);
}

/* the client executable is this process's binary, never the literal
 * /proc/self/exe a compositor would exec as itself */
static void
test_launch_program(void)
{
	g_autofree gchar *program = NULL;
	g_autofree gchar *self_exe = NULL;

	program = lf_box_launch_program("librefall");
	self_exe = g_file_read_link("/proc/self/exe", NULL);
	g_assert_nonnull(program);
	g_assert_cmpstr(program, !=, "/proc/self/exe");
	g_assert_true(g_path_is_absolute(program));
	g_assert_true(g_file_test(program, G_FILE_TEST_IS_EXECUTABLE));
	g_assert_cmpstr(program, ==, self_exe);
}

/* the compositor starts a box floating in its slot (no tiled frame) */
static void
test_spawn(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) calls = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(LfBoxPlacer) none = NULL;
	const gchar *argv[] = { "/usr/bin/librefall", "--profile", "box-3", NULL };
	const LfBoxSlot *slot;
	JsonObject *params;
	JsonObject *env;
	GPid pid;

	(void)data;
	g_assert_true(lf_box_controller_lineup(f->controller, &error));
	slot = lf_box_controller_get_slot(f->controller, 3);
	g_setenv("WAYLAND_DISPLAY", "wayland-elsewhere", TRUE);
	g_setenv("LF_SPAWN_MARK", "kept", TRUE);
	g_assert_true(lf_box_placer_spawn(f->placer, argv, slot, &pid, &error));
	g_assert_no_error(error);
	g_unsetenv("WAYLAND_DISPLAY");
	g_assert_cmpint(pid, ==, 4242);
	calls = lf_test_gowl_calls(f->gowl, "spawn");
	g_assert_cmpuint(calls->len, ==, 1);
	params = (JsonObject *)g_ptr_array_index(calls, 0);
	g_assert_true(json_object_get_boolean_member(params, "floating"));
	g_assert_cmpstr(json_object_get_string_member(params, "relative_to"), ==, "layout");
	g_assert_cmpstr(json_object_get_string_member(params, "monitor"), ==, "DP-1");
	g_assert_cmpint(json_object_get_int_member(params, "x"), ==, slot->frame.x);
	g_assert_cmpint(json_object_get_int_member(params, "y"), ==, slot->frame.y);
	g_assert_cmpint(json_object_get_int_member(params, "width"), ==, slot->frame.width);
	g_assert_cmpint(json_object_get_int_member(params, "height"), ==, slot->frame.height);
	g_assert_cmpstr(json_array_get_string_element(json_object_get_array_member(params, "argv"), 0), ==,
	               "/usr/bin/librefall");
	g_assert_cmpstr(json_array_get_string_element(json_object_get_array_member(params, "argv"), 2), ==, "box-3");
	g_assert_true(json_object_has_member(params, "cwd"));
	/* the caller's environment, never another compositor's display */
	env = json_object_get_object_member(params, "env");
	g_assert_cmpstr(json_object_get_string_member(env, "LF_SPAWN_MARK"), ==, "kept");
	g_assert_false(json_object_has_member(env, "WAYLAND_DISPLAY"));
	g_assert_false(json_object_has_member(env, "XDG_RUNTIME_DIR"));
	g_unsetenv("LF_SPAWN_MARK");

	/* gowl execs argv[0] in the compositor.  /proc/self/exe there is
	 * emacs under cmacs --gowl, so the spawn carries the resolved binary. */
	{
		const gchar *self_argv[] = { "/proc/self/exe", "--profile", "box-3", NULL };
		g_autofree gchar *self_exe = NULL;
		const gchar *spawned;

		self_exe = lf_box_launch_program(NULL);
		lf_test_gowl_clear_calls(f->gowl);
		g_assert_true(lf_box_placer_spawn(f->placer, self_argv, slot, &pid, &error));
		g_assert_no_error(error);
		g_clear_pointer(&calls, g_ptr_array_unref);
		calls = lf_test_gowl_calls(f->gowl, "spawn");
		g_assert_cmpuint(calls->len, ==, 1);
		params = (JsonObject *)g_ptr_array_index(calls, 0);
		spawned = json_array_get_string_element(json_object_get_array_member(params, "argv"), 0);
		g_assert_cmpstr(spawned, ==, self_exe);
		g_assert_cmpstr(spawned, !=, "/proc/self/exe");
		g_assert_true(g_path_is_absolute(spawned));
	}

	/* no compositor protocol: the launcher starts it itself */
	outputs = lf_box_parse_screen(NULL, NULL);
	none = LF_BOX_PLACER(lf_box_placer_none_new(outputs));
	g_assert_false(lf_box_placer_spawn(none, argv, slot, &pid, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
}

/* ------------------------------------------------------------------ */
/* The box channel                                                    */

typedef struct {
	GPtrArray *clients;
	guint      replies;
	gboolean   last_ok;
	gchar     *last_text;
	guint      focus_requests;
} Ch;

static gboolean
all_slotted(gpointer data)
{
	Ch *ch;
	guint i;

	ch = (Ch *)data;
	for (i = 0; i < ch->clients->len; i++) {
		if (!lf_box_client_has_slot(LF_BOX_CLIENT(g_ptr_array_index(ch->clients, i))))
			return FALSE;
	}
	return TRUE;
}

static void
on_reply(
	LfBoxClient *client,
	guint        id,
	gboolean     ok,
	const gchar *text,
	gpointer     user_data
){
	Ch *ch;

	(void)client;
	(void)id;
	ch = (Ch *)user_data;
	ch->replies++;
	ch->last_ok = ok;
	g_free(ch->last_text);
	ch->last_text = g_strdup(text);
}

static void
on_focus_requested(
	LfBoxClient *client,
	gpointer     user_data
){
	(void)client;
	((Ch *)user_data)->focus_requests++;
}

static LfBoxClient *
ch_client(
	Ch    *ch,
	guint  box
){
	return LF_BOX_CLIENT(g_ptr_array_index(ch->clients, box - 1));
}

static gboolean
client3_is_main(gpointer data)
{
	return lf_box_client_is_main(ch_client((Ch *)data, 3)) && !lf_box_client_is_main(ch_client((Ch *)data, 1));
}

static gboolean
got_reply(gpointer data)
{
	return ((Ch *)data)->replies > 0;
}

typedef struct {
	gchar       *runtime;
	const gchar *line;
	gboolean     ok;
	gchar       *reply;
	GError      *error;
	gboolean     done;
} Remote;

static gpointer
remote_thread(gpointer data)
{
	Remote *remote;

	remote = (Remote *)data;
	remote->ok = lf_box_send_command("box", remote->runtime, remote->line, &remote->reply, &remote->error);
	g_atomic_int_set(&remote->done, TRUE);
	return NULL;
}

static gboolean
remote_done(gpointer data)
{
	return g_atomic_int_get(&((Remote *)data)->done);
}

static void
test_channel(void)
{
	g_autofree gchar *runtime = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(LfBoxPlacer) placer = NULL;
	g_autoptr(LfBoxLayoutSet) layouts = NULL;
	g_autoptr(LfBoxController) controller = NULL;
	g_autoptr(LfBoxController) second = NULL;
	g_autoptr(GError) error = NULL;
	LfBoxRect frame;
	gboolean on;
	gboolean source;
	gboolean round_robin;
	const gchar * const *off;
	Ch ch;
	guint box;

	runtime = short_dir();
	outputs = lf_box_parse_screen("2560x2880", &error);
	placer = LF_BOX_PLACER(lf_box_placer_none_new(outputs));
	g_assert_false(lf_box_placer_get_positions_windows(placer));
	layouts = lf_box_layout_set_new();
	controller = lf_box_controller_new("box", 3, layouts, placer);
	g_assert_true(lf_box_controller_listen(controller, runtime, &error));
	g_assert_no_error(error);
	g_assert_true(g_file_test(lf_box_controller_get_socket_path(controller), G_FILE_TEST_EXISTS));
	g_assert_true(lf_box_controller_lineup(controller, &error));

	/* a second launch of the group is refused */
	second = lf_box_controller_new("box", 3, layouts, placer);
	g_assert_false(lf_box_controller_listen(second, runtime, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- three clients connect and hear their slots --- */
	memset(&ch, 0, sizeof(ch));
	ch.clients = g_ptr_array_new_with_free_func(g_object_unref);
	for (box = 1; box <= 3; box++) {
		LfBoxClient *client;

		client = lf_box_client_new("box", box, runtime, &error);
		g_assert_no_error(error);
		g_signal_connect(client, "reply", G_CALLBACK(on_reply), &ch);
		g_signal_connect(client, "focus-requested", G_CALLBACK(on_focus_requested), &ch);
		g_ptr_array_add(ch.clients, client);
	}
	g_assert_null(lf_box_client_new("box", 11, runtime, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(spin(ch.clients, all_slotted, &ch));
	g_assert_cmpuint(lf_box_controller_get_connected(controller), ==, 3);
	g_assert_true(lf_box_client_is_main(ch_client(&ch, 1)));
	g_assert_false(lf_box_client_is_main(ch_client(&ch, 2)));
	/* no compositor protocol: the clients size and move themselves */
	g_assert_true(lf_box_client_get_places_itself(ch_client(&ch, 2)));
	g_assert_true(lf_box_client_get_frame(ch_client(&ch, 2), &frame));
	assert_frame(&frame, &lf_box_controller_get_slot(controller, 2)->frame);
	g_assert_cmpfloat(lf_box_client_get_scale(ch_client(&ch, 1)), ==, 1.0);
	g_assert_cmpfloat(lf_box_client_get_scale(ch_client(&ch, 2)), ==, 0.5);
	g_assert_cmpint(lf_box_client_get_fps(ch_client(&ch, 2)), ==, 30);
	off = lf_box_client_get_broadcast(ch_client(&ch, 1), &on, &source, &round_robin);
	g_assert_true(on);
	g_assert_true(source);
	g_assert_false(round_robin);
	g_assert_cmpuint(g_strv_length((gchar **)off), ==, 0);
	g_assert_cmpstr(lf_box_client_get_label(ch_client(&ch, 2)), ==, "2");

	/* --- names reach the overlay labels --- */
	lf_box_client_set_name(ch_client(&ch, 2), "Aela");
	settle(ch.clients, 100);
	g_assert_cmpstr(lf_box_controller_get_box_name(controller, 2), ==, "Aela");
	g_assert_cmpstr(lf_box_client_get_label(ch_client(&ch, 2)), ==, "2 Aela");

	/* --- the main box moves: roles, scales and the broadcast source --- */
	g_assert_true(lf_box_controller_set_main(controller, 3, &error));
	g_assert_true(spin(ch.clients, client3_is_main, &ch));
	g_assert_cmpfloat(lf_box_client_get_scale(ch_client(&ch, 3)), ==, 1.0);
	g_assert_cmpfloat(lf_box_client_get_scale(ch_client(&ch, 1)), ==, 0.5);
	(void)lf_box_client_get_broadcast(ch_client(&ch, 3), NULL, &source, NULL);
	g_assert_true(source);
	(void)lf_box_client_get_broadcast(ch_client(&ch, 1), NULL, &source, NULL);
	g_assert_false(source);
	/* without a compositor, focus follows main by asking the client */
	g_assert_cmpuint(ch.focus_requests, ==, 1);

	/* --- commands from a client --- */
	g_assert_cmpuint(lf_box_client_send_command(ch_client(&ch, 2), "/box main 2"), ==, 1);
	g_assert_true(spin(ch.clients, got_reply, &ch));
	g_assert_true(ch.last_ok);
	g_assert_cmpstr(ch.last_text, ==, "box 2 is main");
	g_assert_cmpuint(lf_box_controller_get_main(controller), ==, 2);
	ch.replies = 0;
	(void)lf_box_client_send_command(ch_client(&ch, 2), "frobnicate");
	g_assert_true(spin(ch.clients, got_reply, &ch));
	g_assert_false(ch.last_ok);
	g_assert_nonnull(strstr(ch.last_text, "unknown /box command"));
	ch.replies = 0;
	(void)lf_box_client_send_command(ch_client(&ch, 1), "broadcast off bars");
	g_assert_true(spin(ch.clients, got_reply, &ch));
	ch.replies = 0;
	(void)lf_box_client_send_command(ch_client(&ch, 1), "round-robin on");
	g_assert_true(spin(ch.clients, got_reply, &ch));
	settle(ch.clients, 50);
	off = lf_box_client_get_broadcast(ch_client(&ch, 3), &on, NULL, &round_robin);
	g_assert_true(on);
	g_assert_true(round_robin);
	g_assert_cmpuint(g_strv_length((gchar **)off), ==, 1);
	g_assert_cmpstr(off[0], ==, "bars");

	/* --- main follows focus reported by the client itself --- */
	lf_box_controller_set_main_follows_focus(controller, TRUE);
	lf_box_client_report_focus(ch_client(&ch, 1));
	settle(ch.clients, 100);
	g_assert_cmpuint(lf_box_controller_get_main(controller), ==, 1);

	/* --- a command from outside (librefall --box-command) --- */
	{
		Remote remote;
		GThread *thread;

		memset(&remote, 0, sizeof(remote));
		remote.runtime = runtime;
		remote.line = "status";
		thread = g_thread_new("box-command", remote_thread, &remote);
		g_assert_true(spin(ch.clients, remote_done, &remote));
		g_thread_join(thread);
		g_assert_no_error(remote.error);
		g_assert_true(remote.ok);
		g_assert_nonnull(strstr(remote.reply, "placer: none"));
		g_assert_nonnull(strstr(remote.reply, "name: \"Aela\""));
		g_free(remote.reply);

		memset(&remote, 0, sizeof(remote));
		remote.runtime = runtime;
		remote.line = "main 9";
		thread = g_thread_new("box-command", remote_thread, &remote);
		g_assert_true(spin(ch.clients, remote_done, &remote));
		g_thread_join(thread);
		g_assert_false(remote.ok);
		g_assert_error(remote.error, LF_ERROR, LF_ERROR_FAILED);
		g_clear_error(&remote.error);
	}
	g_assert_false(lf_box_send_command("other", runtime, "status", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	g_clear_error(&error);

	/* --- the launcher restarts: the clients come back --- */
	lf_box_controller_close(controller);
	settle(ch.clients, 100);
	g_assert_false(lf_box_client_is_connected(ch_client(&ch, 1)));
	g_assert_true(lf_box_controller_listen(controller, runtime, &error));
	g_assert_no_error(error);
	settle(ch.clients, 1300);
	g_assert_cmpuint(lf_box_controller_get_connected(controller), ==, 3);
	/* the name was told again */
	g_assert_cmpstr(lf_box_controller_get_box_name(controller, 2), ==, "Aela");

	lf_box_controller_close(controller);
	g_ptr_array_unref(ch.clients);
	g_free(ch.last_text);
	remove_tree(runtime);
}

/* ------------------------------------------------------------------ */
/* Seating, commands, sway                                            */

static void
test_seating(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *bad = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(LfBoxPlacer) placer = NULL;
	g_autoptr(LfBoxLayoutSet) layouts = NULL;
	g_autoptr(LfBoxController) controller = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *label = NULL;

	dir = short_dir();
	path = g_build_filename(dir, "seats.yaml", NULL);
	outputs = lf_box_parse_screen("2560x1440", NULL);
	placer = LF_BOX_PLACER(lf_box_placer_none_new(outputs));
	layouts = lf_box_layout_set_new();
	controller = lf_box_controller_new("box", 4, layouts, placer);
	lf_box_controller_set_box_name(controller, 1, "Aela");
	lf_box_controller_set_box_name(controller, 4, "Brynja");
	g_assert_true(lf_box_controller_set_label(controller, 4, "healer", &error));
	g_assert_true(lf_box_controller_set_layout(controller, "fallback", &error));
	g_assert_no_error(error);
	g_assert_true(lf_box_controller_set_main(controller, 4, &error));
	g_assert_true(lf_box_controller_swap(controller, 2, 3, &error));
	g_assert_true(lf_box_controller_save(controller, path, &error));
	g_assert_no_error(error);

	/* --- a fresh controller restores the seating by number --- */
	g_clear_object(&controller);
	controller = lf_box_controller_new("box", 4, layouts, placer);
	g_assert_true(lf_box_controller_restore(controller, path, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_box_controller_get_box_in_slot(controller, 0), ==, 4);
	g_assert_cmpuint(lf_box_controller_get_box_in_slot(controller, 1), ==, 3);
	g_assert_cmpuint(lf_box_controller_get_box_in_slot(controller, 2), ==, 2);
	g_assert_cmpuint(lf_box_controller_get_box_in_slot(controller, 3), ==, 1);
	label = lf_box_controller_get_label(controller, 4);
	g_assert_cmpstr(label, ==, "4 healer");
	g_assert_true(lf_box_controller_lineup(controller, &error));
	g_assert_cmpstr(lf_box_layout_get_name(lf_box_controller_get_layout(controller)), ==, "fallback");

	/* --- by name: Brynja now plays in box 2 --- */
	g_clear_object(&controller);
	controller = lf_box_controller_new("box", 4, layouts, placer);
	lf_box_controller_set_box_name(controller, 2, "Brynja");
	lf_box_controller_set_box_name(controller, 3, "Aela");
	g_assert_true(lf_box_controller_restore(controller, path, &error));
	g_assert_cmpuint(lf_box_controller_get_main(controller), ==, 2);
	g_assert_cmpuint(lf_box_controller_get_box_in_slot(controller, 3), ==, 3);

	/* --- failures change nothing --- */
	bad = g_build_filename(dir, "bad.yaml", NULL);
	g_assert_true(g_file_set_contents(bad, "version: 7\nslots: []\n", -1, NULL));
	g_assert_false(lf_box_controller_restore(controller, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(g_file_set_contents(bad, "[ unclosed\n", -1, NULL));
	g_assert_false(lf_box_controller_restore(controller, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_box_controller_restore(controller, "/nonexistent/seats.yaml", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_box_controller_get_main(controller), ==, 2);

	/* the default place is in the configuration directory */
	g_assert_true(lf_box_controller_run_command(controller, "save", NULL, &error));
	g_assert_no_error(error);
	{
		g_autofree gchar *saved = g_build_filename(g_get_user_config_dir(), "librefall", "multibox",
		                                           "box-slots.yaml", NULL);

		g_assert_true(g_file_test(saved, G_FILE_TEST_EXISTS));
	}
	g_assert_true(lf_box_controller_run_command(controller, "restore", NULL, &error));

	g_unlink(path);
	g_unlink(bad);
	g_rmdir(dir);
}

static void
test_commands(void)
{
	static const gchar * const bad[] = {
		"main", "main x", "main 0", "main 11", "swap 1", "focus", "layout a b", "broadcast maybe",
		"broadcast off ../x", "round-robin", "label", "label 2 0123456789012345678901234567890123456789012345678901",
		"frobnicate", NULL
	};
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(LfBoxPlacer) placer = NULL;
	g_autoptr(LfBoxLayoutSet) layouts = NULL;
	g_autoptr(LfBoxController) controller = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *reply = NULL;
	g_auto(GStrv) off = NULL;
	guint i;

	outputs = lf_box_parse_screen("2560x2880", NULL);
	placer = LF_BOX_PLACER(lf_box_placer_none_new(outputs));
	layouts = lf_box_layout_set_new();
	controller = lf_box_controller_new("box", 10, layouts, placer);

	for (i = 0; bad[i] != NULL; i++) {
		g_assert_false(lf_box_controller_run_command(controller, bad[i], NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	/* an unknown layout keeps the old one */
	g_assert_true(lf_box_controller_run_command(controller, "lineup", &reply, &error));
	g_assert_cmpstr(reply, ==, "10 boxes lined up in tall-16x18");
	g_clear_pointer(&reply, g_free);
	g_assert_false(lf_box_controller_run_command(controller, "/box layout nope", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpstr(lf_box_layout_get_name(lf_box_controller_get_layout(controller)), ==, "tall-16x18");
	/* a layout that cannot hold 10 boxes on one output */
	g_assert_false(lf_box_controller_run_command(controller, "layout dual-monitor", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_box_controller_run_command(controller, "layout", &reply, &error));
	g_assert_cmpstr(reply, ==, "layout tall-16x18 (automatic)");
	g_clear_pointer(&reply, g_free);
	g_assert_true(lf_box_controller_run_command(controller, "box layout fallback", &reply, &error));
	g_assert_cmpstr(reply, ==, "layout fallback");
	g_clear_pointer(&reply, g_free);
	g_assert_true(lf_box_controller_run_command(controller, "layout auto", NULL, &error));
	g_assert_true(lf_box_controller_run_command(controller, "layouts", &reply, &error));
	g_assert_nonnull(strstr(reply, "tall-16x18"));
	g_clear_pointer(&reply, g_free);

	g_assert_true(lf_box_controller_run_command(controller, "main 10", &reply, &error));
	g_assert_cmpuint(lf_box_controller_get_main(controller), ==, 10);
	g_clear_pointer(&reply, g_free);
	g_assert_true(lf_box_controller_run_command(controller, "swap 10 1", NULL, &error));
	g_assert_cmpuint(lf_box_controller_get_main(controller), ==, 1);
	g_assert_true(lf_box_controller_run_command(controller, "broadcast off movement", NULL, &error));
	g_assert_true(lf_box_controller_run_command(controller, "broadcast off bars", NULL, &error));
	g_assert_true(lf_box_controller_run_command(controller, "broadcast on movement", NULL, &error));
	off = lf_box_controller_get_disabled_groups(controller);
	g_assert_cmpuint(g_strv_length(off), ==, 1);
	g_assert_cmpstr(off[0], ==, "bars");
	g_assert_true(lf_box_controller_run_command(controller, "broadcast off", NULL, &error));
	g_assert_false(lf_box_controller_get_broadcast(controller));
	g_assert_true(lf_box_controller_run_command(controller, "round-robin on", NULL, &error));
	g_assert_true(lf_box_controller_get_round_robin(controller));
	g_assert_true(lf_box_controller_run_command(controller, "focus-follows-main off", NULL, &error));
	g_assert_true(lf_box_controller_run_command(controller, "main-follows-focus on", NULL, &error));
	g_assert_true(lf_box_controller_run_command(controller, "label 3 the tank", &reply, &error));
	g_assert_cmpstr(reply, ==, "3 the tank");
	g_clear_pointer(&reply, g_free);
	/* no compositor and no client: the focus cannot be given */
	g_assert_false(lf_box_controller_run_command(controller, "focus 3", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_true(lf_box_controller_run_command(controller, "", &reply, &error));
	g_assert_nonnull(strstr(reply, "main-follows-focus: true"));
	g_assert_nonnull(strstr(reply, "groups-off: [bars]"));
	g_assert_nonnull(strstr(reply, "layout: tall-16x18"));
}

static void
test_sway(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *script = NULL;
	g_autofree gchar *log = NULL;
	g_autofree gchar *logged = NULL;
	g_autofree gchar *command = NULL;
	g_autoptr(GPtrArray) placements = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(LfBoxPlacerSway) sway = NULL;
	g_autoptr(GError) error = NULL;
	LfBoxSlot slot;

	/* --- the command --- */
	memset(&slot, 0, sizeof(slot));
	slot.output = (gchar *)"DP-1";
	slot.frame.x = 10;
	slot.frame.y = 20;
	slot.frame.width = 300;
	slot.frame.height = 200;
	placements = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_placement_free);
	g_ptr_array_add(placements, lf_box_placement_new(1, 4242, &slot));
	slot.frame.x = 310;
	g_ptr_array_add(placements, lf_box_placement_new(2, 0, &slot));
	command = lf_box_placer_sway_build_command(placements);
	g_assert_cmpstr(command, ==,
	                "[pid=4242] floating enable, move absolute position 10 20, resize set 300 200; "
	                "[title=\"^librefall-box-2 \"] floating enable, move absolute position 310 20, "
	                "resize set 300 200");

	/* --- a stand-in swaymsg records what it is asked --- */
	dir = short_dir();
	script = g_build_filename(dir, "swaymsg", NULL);
	log = g_build_filename(dir, "log", NULL);
	{
		g_autofree gchar *body = g_strdup_printf(
			"#!/bin/sh\n"
			"printf '%%s\\n' \"$*\" >> '%s'\n"
			"if [ \"$1\" = -t ]; then\n"
			"  echo '[{\"name\":\"DP-2\",\"active\":true,\"focused\":true,"
			"\"rect\":{\"x\":0,\"y\":0,\"width\":2560,\"height\":2880}},"
			"{\"name\":\"OFF\",\"active\":false,\"rect\":{\"x\":0,\"y\":0,\"width\":1,\"height\":1}}]'\n"
			"fi\n"
			"case \"$1\" in *pid=99*) echo 'no window' >&2; exit 2;; esac\n"
			"exit 0\n", log);

		g_assert_true(g_file_set_contents(script, body, -1, NULL));
		g_chmod(script, 0700);
	}
	sway = lf_box_placer_sway_new(script);
	outputs = lf_box_placer_list_outputs(LF_BOX_PLACER(sway), &error);
	g_assert_no_error(error);
	g_assert_cmpuint(outputs->len, ==, 1);
	g_assert_cmpstr(((LfBoxOutput *)g_ptr_array_index(outputs, 0))->name, ==, "DP-2");
	g_assert_true(((LfBoxOutput *)g_ptr_array_index(outputs, 0))->focused);
	g_assert_true(lf_box_placer_place(LF_BOX_PLACER(sway), placements, &error));
	g_assert_true(lf_box_placer_focus(LF_BOX_PLACER(sway), 1, 4242, &error));
	g_assert_no_error(error);
	g_assert_false(lf_box_placer_focus(LF_BOX_PLACER(sway), 3, 99, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "no window"));
	g_assert_true(g_file_get_contents(log, &logged, NULL, NULL));
	g_assert_nonnull(strstr(logged, "-t get_outputs -r\n"));
	g_assert_nonnull(strstr(logged, command));
	g_assert_nonnull(strstr(logged, "[pid=4242] focus\n"));

	g_unlink(script);
	g_unlink(log);
	g_rmdir(dir);
}

static void
test_detect(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfBoxPlacer) placer = NULL;

	/* nothing answers here: no compositor protocol, the screen given */
	placer = lf_box_placer_detect("auto", "1920x1200", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_box_placer_get_name(placer), ==, "none");
	g_clear_object(&placer);
	g_assert_null(lf_box_placer_detect("gowl", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	g_clear_error(&error);
	g_assert_null(lf_box_placer_detect("sway", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	g_clear_error(&error);
	g_assert_null(lf_box_placer_detect("mutter", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_box_placer_detect("none", "huge", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* ------------------------------------------------------------------ */
/* The control layer's multibox commands (U22.1's registry)           */

typedef struct {
	LfControl   *control;
	const gchar *name;
	JsonObject  *params;
	const gchar *line;
	JsonNode    *result;
	gchar       *text;
	GError      *error;
	gint         done;
} Ctl;

static gpointer
ctl_thread(gpointer data)
{
	Ctl *ctl;

	ctl = (Ctl *)data;
	if (ctl->line != NULL)
		ctl->text = lf_control_run_line(ctl->control, ctl->line, &ctl->error);
	else
		ctl->result = lf_control_call_sync(ctl->control, ctl->name, ctl->params, &ctl->error);
	g_atomic_int_set(&ctl->done, TRUE);
	return NULL;
}

static gboolean
ctl_done(gpointer data)
{
	return g_atomic_int_get(&((Ctl *)data)->done);
}

/* runs a command in a thread while this one serves the box channel */
static void
ctl_run(Ctl *ctl)
{
	GThread *thread;

	ctl->done = FALSE;
	thread = g_thread_new("control", ctl_thread, ctl);
	g_assert_true(spin(NULL, ctl_done, ctl));
	g_thread_join(thread);
}

static void
test_registry(void)
{
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(LfBoxPlacer) placer = NULL;
	g_autoptr(LfBoxLayoutSet) layouts = NULL;
	g_autoptr(LfBoxController) controller = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfControl) control = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonObject) params = NULL;
	JsonObject *result;
	JsonObject *status;
	Ctl ctl;

	/* the launch of group "c" in this test's runtime directory */
	outputs = lf_box_parse_screen("2560x2880", NULL);
	placer = LF_BOX_PLACER(lf_box_placer_none_new(outputs));
	layouts = lf_box_layout_set_new();
	controller = lf_box_controller_new("c", 4, layouts, placer);
	g_assert_true(lf_box_controller_lineup(controller, &error));
	g_assert_true(lf_box_controller_listen(controller, NULL, &error));
	g_assert_no_error(error);

	config = lf_config_new();
	g_object_set(config, "multibox-group", "c", NULL);
	hooks = lf_hook_bus_new();
	control = lf_control_new(config, hooks);
	g_assert_nonnull(lrg_command_registry_lookup(lf_control_get_registry(control), "box.main"));
	g_assert_nonnull(lrg_command_registry_lookup(lf_control_get_registry(control), "box.status"));

	/* --- box.main 3 --- */
	memset(&ctl, 0, sizeof(ctl));
	ctl.control = control;
	ctl.name = "box.main";
	params = json_object_new();
	json_object_set_int_member(params, "box", 3);
	ctl.params = params;
	ctl_run(&ctl);
	g_assert_no_error(ctl.error);
	result = json_node_get_object(ctl.result);
	g_assert_cmpstr(json_object_get_string_member(result, "command"), ==, "main 3");
	g_assert_cmpstr(json_object_get_string_member(result, "reply"), ==, "box 3 is main");
	g_assert_cmpuint(lf_box_controller_get_main(controller), ==, 3);
	g_clear_pointer(&ctl.result, json_node_unref);

	/* --- the text form, box.broadcast off bars --- */
	memset(&ctl, 0, sizeof(ctl));
	ctl.control = control;
	ctl.line = "box.broadcast off bars";
	ctl_run(&ctl);
	g_assert_no_error(ctl.error);
	g_assert_nonnull(strstr(ctl.text, "key group bars off"));
	g_free(ctl.text);

	/* --- box.status as JSON --- */
	memset(&ctl, 0, sizeof(ctl));
	ctl.control = control;
	ctl.name = "box.status";
	ctl_run(&ctl);
	g_assert_no_error(ctl.error);
	status = json_object_get_object_member(json_node_get_object(ctl.result), "status");
	g_assert_nonnull(status);
	g_assert_cmpstr(json_object_get_string_member(status, "layout"), ==, "tall-16x18");
	g_assert_cmpint(json_object_get_int_member(status, "main"), ==, 3);
	g_assert_cmpuint(json_array_get_length(json_object_get_array_member(status, "slots")), ==, 4);
	g_clear_pointer(&ctl.result, json_node_unref);

	/* --- a refusal and no launch --- */
	memset(&ctl, 0, sizeof(ctl));
	ctl.control = control;
	ctl.line = "box main 9";
	ctl_run(&ctl);
	g_assert_null(ctl.text);
	g_assert_nonnull(ctl.error);
	g_assert_nonnull(strstr(ctl.error->message, "no box 9"));
	g_clear_error(&ctl.error);
	lf_box_controller_close(controller);
	memset(&ctl, 0, sizeof(ctl));
	ctl.control = control;
	ctl.line = "box.lineup";
	ctl_run(&ctl);
	g_assert_nonnull(ctl.error);
	g_assert_nonnull(strstr(ctl.error->message, "no multibox launch of group c"));
	g_clear_error(&ctl.error);
	lf_control_close(control);
}

gint
main(
	gint    argc,
	gchar **argv
){
	/* never the user's compositor */
	g_unsetenv("GOWL_SOCKET");
	g_unsetenv("SWAYSOCK");
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/box-controller/gowl-client", test_gowl_client);
	g_test_add("/box-controller/lineup-and-swap", Fx, NULL, fx_setup, test_lineup_and_swap, fx_teardown);
	g_test_add("/box-controller/gowl-events", Fx, NULL, fx_setup, test_gowl_events, fx_teardown);
	g_test_add("/box-controller/wrong-output", Fx, NULL, fx_setup, test_place_wrong_output, fx_teardown);
	g_test_add("/box-controller/spawn", Fx, NULL, fx_setup, test_spawn, fx_teardown);
	g_test_add_func("/box-controller/launch-program", test_launch_program);
	g_test_add_func("/box-controller/channel", test_channel);
	g_test_add_func("/box-controller/seating", test_seating);
	g_test_add_func("/box-controller/commands", test_commands);
	g_test_add_func("/box-controller/sway", test_sway);
	g_test_add_func("/box-controller/detect", test_detect);
	g_test_add_func("/box-controller/registry", test_registry);
	return g_test_run();
}
