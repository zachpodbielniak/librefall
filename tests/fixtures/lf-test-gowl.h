/*
 * lf-test-gowl.h - a stand-in for the gowl compositor's IPC socket
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  Tests never talk to the user's compositor: this mock
 * listens on a socket in a temporary directory, answers the wire
 * protocol's methods the box placer uses (rpc.ping, monitors.list,
 * windows.list, layout.apply, window.set_geometry,
 * window.send_to_monitor, window.set_tags, window.focus,
 * events.subscribe) from its own threads, records the calls, and pushes
 * events to subscribed connections on request.
 */

#ifndef LF_TEST_GOWL_H
#define LF_TEST_GOWL_H

#include <glib.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

typedef struct _LfTestGowl LfTestGowl;

/* starts the mock at @socket_path */
LfTestGowl *
lf_test_gowl_new(const gchar *socket_path);

/* stops it: the listener and every connection close */
void
lf_test_gowl_free(LfTestGowl *self);

/* one output (its area is the whole output unless @bar > 0) */
void
lf_test_gowl_add_monitor(
	LfTestGowl  *self,
	const gchar *name,
	gint         x,
	gint         y,
	gint         width,
	gint         height,
	gint         bar,
	gboolean     focused,
	guint        tags
);

/* drops every output */
void
lf_test_gowl_clear_monitors(LfTestGowl *self);

/* an output the placer should ignore when @enabled is FALSE */
void
lf_test_gowl_set_monitor_enabled(
	LfTestGowl  *self,
	const gchar *name,
	gboolean     enabled
);

/* where a window currently is (NULL is reported as DP-1) */
void
lf_test_gowl_set_window_monitor(
	LfTestGowl  *self,
	gint64       id,
	const gchar *monitor
);

/* one window; returns its id */
gint64
lf_test_gowl_add_window(
	LfTestGowl  *self,
	gint         pid,
	const gchar *title,
	guint        tags
);

/* forgets a window */
void
lf_test_gowl_remove_window(
	LfTestGowl *self,
	gint64      id
);

/* pushes an event to every subscribed connection */
void
lf_test_gowl_push(
	LfTestGowl  *self,
	const gchar *event,
	JsonObject  *data
);

/* a window object as the protocol shows it (transfer full) */
JsonObject *
lf_test_gowl_window_object(
	LfTestGowl *self,
	gint64      id
);

/* the calls of @method so far: their params (transfer full) */
GPtrArray *
lf_test_gowl_calls(
	LfTestGowl  *self,
	const gchar *method
);

/* forgets the recorded calls */
void
lf_test_gowl_clear_calls(LfTestGowl *self);

/* subscribed connections now */
guint
lf_test_gowl_subscribers(LfTestGowl *self);

G_END_DECLS

#endif /* LF_TEST_GOWL_H */
