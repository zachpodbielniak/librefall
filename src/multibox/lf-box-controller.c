/*
 * lf-box-controller.c - the multibox launcher's controller and the box
 *                       channel's server side
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  The box channel is JSON, one object per line, at most
 * LF_BOX_CHANNEL_LINE_MAX bytes:
 *
 *   client -> controller  {"op":"hello","box":N,"pid":P}
 *                         {"op":"name","name":"Character"}       (or null)
 *                         {"op":"focused"}                       (its window got the focus)
 *                         {"op":"command","id":K,"line":"main 4"}
 *   controller -> client  {"op":"slot","box":N,"slot":S,"main":B,"output":"DP-1",
 *                          "x":..,"y":..,"width":..,"height":..,"scale":..,"fps":..,
 *                          "label":"4 Name","place":B}
 *                         {"op":"focus"}                         (raise yourself)
 *                         {"op":"broadcast","on":B,"off":["group"],"round_robin":B,
 *                          "source":B}
 *                         {"op":"reply","id":K,"ok":B,"text":"..."}
 *
 * A command connection (librefall --box-command, a script) needs no
 * hello.  The socket lives in the user's private multibox directory
 * (0700) and the controller checks each peer's user id, so only the
 * player's own processes reach it.
 */

#include "librefall.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <glib/gstdio.h>
#include <yaml-glib.h>

/* the placer's "changed" settles this long before the boxes line up again */
#define LINEUP_DELAY_MS (150)
/* a command client waits this long for its answer */
#define COMMAND_TIMEOUT (3)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* one connection to the channel */
typedef struct {
	LfBoxController   *owner;      /* borrowed: the controller closes its connections */
	GSocketConnection *connection;
	GDataInputStream  *in;
	GCancellable      *cancel;
	guint              box;        /* 0 until a hello */
	gboolean           broken;     /* a write failed: nothing more is sent */
} Conn;

/* one box */
typedef struct {
	GPid   pid;
	gchar *name;
	gchar *label;
} Box;

struct _LfBoxController {
	GObject          parent_instance;

	gchar           *group;
	guint            count;
	LfBoxLayoutSet  *layouts;
	LfBoxPlacer     *placer;
	gulong           changed_id;
	gulong           focused_id;

	gchar           *layout_name;   /* NULL: automatic */
	gchar           *output_name;   /* NULL: the focused output */
	LfBoxLayout     *layout;        /* the last line-up's */
	GPtrArray       *outputs;       /* LfBoxOutput, the last line-up's order */
	GPtrArray       *slots;         /* LfBoxSlot by slot, the last line-up's */

	guint           *seats;         /* slot -> box (1 ..) */
	Box             *boxes;         /* box - 1 -> Box */
	guint            focused;
	gboolean         focus_follows_main;
	gboolean         main_follows_focus;

	gboolean         broadcast;
	GHashTable      *disabled;      /* key group names switched off */
	gboolean         round_robin;

	GSocketService  *service;
	gchar           *socket_path;
	GPtrArray       *conns;         /* Conn */
	guint            lineup_source;
};

G_DEFINE_FINAL_TYPE(LfBoxController, lf_box_controller, G_TYPE_OBJECT)

static void conn_free(Conn *conn);
static void push_all(LfBoxController *self);

gchar *
lf_box_controller_socket_path(
	const gchar *group,
	const gchar *runtime_dir
){
	g_autofree gchar *directory = NULL;
	g_autofree gchar *file = NULL;

	g_return_val_if_fail(group != NULL, NULL);
	directory = lf_multibox_get_directory(runtime_dir);
	file = g_strdup_printf("%s.boxes.sock", group);
	return g_build_filename(directory, file, NULL);
}

/* ------------------------------------------------------------------ */
/* The object                                                         */

static void
lf_box_controller_dispose(GObject *object)
{
	LfBoxController *self;

	self = LF_BOX_CONTROLLER(object);
	lf_box_controller_close(self);
	if (self->placer != NULL) {
		if (self->changed_id != 0)
			g_signal_handler_disconnect(self->placer, self->changed_id);
		if (self->focused_id != 0)
			g_signal_handler_disconnect(self->placer, self->focused_id);
		self->changed_id = 0;
		self->focused_id = 0;
	}
	g_clear_object(&self->placer);
	g_clear_object(&self->layouts);
	g_clear_object(&self->layout);
	G_OBJECT_CLASS(lf_box_controller_parent_class)->dispose(object);
}

static void
lf_box_controller_finalize(GObject *object)
{
	LfBoxController *self;
	guint i;

	self = LF_BOX_CONTROLLER(object);
	for (i = 0; i < self->count; i++) {
		g_free(self->boxes[i].name);
		g_free(self->boxes[i].label);
	}
	g_free(self->boxes);
	g_free(self->seats);
	g_free(self->group);
	g_free(self->layout_name);
	g_free(self->output_name);
	g_clear_pointer(&self->outputs, g_ptr_array_unref);
	g_clear_pointer(&self->slots, g_ptr_array_unref);
	g_hash_table_unref(self->disabled);
	g_ptr_array_unref(self->conns);
	G_OBJECT_CLASS(lf_box_controller_parent_class)->finalize(object);
}

static void
lf_box_controller_class_init(LfBoxControllerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_box_controller_dispose;
	object_class->finalize = lf_box_controller_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_box_controller_init(LfBoxController *self)
{
	self->focus_follows_main = TRUE;
	self->broadcast = TRUE;
	self->disabled = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->conns = g_ptr_array_new_with_free_func((GDestroyNotify)conn_free);
}

static void
emit_changed(LfBoxController *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static gboolean
lineup_later(gpointer user_data)
{
	LfBoxController *self;
	g_autoptr(GError) error = NULL;

	self = LF_BOX_CONTROLLER(user_data);
	self->lineup_source = 0;
	if (!lf_box_controller_lineup(self, &error))
		g_message("multibox: line-up: %s", error->message);
	return G_SOURCE_REMOVE;
}

/* the placer saw an output or a box window change: line up again soon */
static void
on_placer_changed(
	LfBoxPlacer *placer,
	gpointer     user_data
){
	LfBoxController *self;

	(void)placer;
	self = LF_BOX_CONTROLLER(user_data);
	if (self->lineup_source == 0)
		self->lineup_source = g_timeout_add(LINEUP_DELAY_MS, lineup_later, self);
}

static void
box_focused(
	LfBoxController *self,
	guint            box
){
	if (box > self->count || box == self->focused)
		return;
	self->focused = box;
	/* main follows focus: the focused box takes the main slot (the focus
	 * is where it should be already) */
	if (box > 0 && self->main_follows_focus && lf_box_controller_get_main(self) != box) {
		gboolean follows;
		g_autoptr(GError) error = NULL;

		follows = self->focus_follows_main;
		self->focus_follows_main = FALSE;
		if (!lf_box_controller_set_main(self, box, &error))
			g_message("multibox: main follows focus: %s", error->message);
		self->focus_follows_main = follows;
	}
	emit_changed(self);
}

static void
on_placer_focused(
	LfBoxPlacer *placer,
	guint        box,
	gpointer     user_data
){
	(void)placer;
	box_focused(LF_BOX_CONTROLLER(user_data), box);
}

LfBoxController *
lf_box_controller_new(
	const gchar    *group,
	guint           count,
	LfBoxLayoutSet *layouts,
	LfBoxPlacer    *placer
){
	LfBoxController *self;
	guint i;

	g_return_val_if_fail(lf_multibox_group_is_valid(group), NULL);
	g_return_val_if_fail(count >= 1 && count <= LF_MULTIBOX_MAX_CLIENTS, NULL);
	g_return_val_if_fail(LF_IS_BOX_LAYOUT_SET(layouts), NULL);
	g_return_val_if_fail(LF_IS_BOX_PLACER(placer), NULL);

	self = (LfBoxController *)g_object_new(LF_TYPE_BOX_CONTROLLER, NULL);
	self->group = g_strdup(group);
	self->count = count;
	self->layouts = (LfBoxLayoutSet *)g_object_ref(layouts);
	self->placer = (LfBoxPlacer *)g_object_ref(placer);
	self->seats = g_new0(guint, count);
	self->boxes = g_new0(Box, count);
	for (i = 0; i < count; i++)
		self->seats[i] = i + 1;
	self->focused = 1;
	self->changed_id = g_signal_connect(placer, "changed", G_CALLBACK(on_placer_changed), self);
	self->focused_id = g_signal_connect(placer, "focused", G_CALLBACK(on_placer_focused), self);
	return self;
}

guint
lf_box_controller_get_count(LfBoxController *self)
{
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), 0);
	return self->count;
}

LfBoxPlacer *
lf_box_controller_get_placer(LfBoxController *self)
{
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), NULL);
	return self->placer;
}

static gboolean
check_box(
	LfBoxController  *self,
	guint             box,
	GError          **error
){
	if (box >= 1 && box <= self->count)
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "no box %u (1 .. %u)", box, self->count);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* The layout and the line-up                                         */

gboolean
lf_box_controller_set_layout(
	LfBoxController  *self,
	const gchar      *name,
	GError          **error
){
	g_autofree gchar *previous = NULL;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	if (name != NULL && (*name == '\0' || g_strcmp0(name, "auto") == 0))
		name = NULL;
	if (name != NULL && lf_box_layout_set_lookup(self->layouts, name) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no layout '%s'", name);
		return FALSE;
	}
	previous = g_steal_pointer(&self->layout_name);
	self->layout_name = g_strdup(name);
	if (!lf_box_controller_lineup(self, error)) {
		/* the old choice stays */
		g_free(self->layout_name);
		self->layout_name = g_steal_pointer(&previous);
		return FALSE;
	}
	return TRUE;
}

LfBoxLayout *
lf_box_controller_get_layout(LfBoxController *self)
{
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), NULL);
	return self->layout;
}

void
lf_box_controller_set_output(
	LfBoxController *self,
	const gchar     *name
){
	g_return_if_fail(LF_IS_BOX_CONTROLLER(self));
	g_free(self->output_name);
	self->output_name = name != NULL && *name != '\0' ? g_strdup(name) : NULL;
}

/* the outputs in the layout's order: the main output first (the named
 * one, else the focused one, else the first), then the rest as listed */
static GPtrArray *
order_outputs(
	LfBoxController *self,
	GPtrArray       *listed
){
	GPtrArray *ordered;
	guint primary;
	guint i;

	primary = 0;
	for (i = 0; i < listed->len; i++) {
		const LfBoxOutput *output;

		output = (const LfBoxOutput *)g_ptr_array_index(listed, i);
		if (self->output_name != NULL ? g_strcmp0(output->name, self->output_name) == 0
		                              : output->focused) {
			primary = i;
			break;
		}
	}
	ordered = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_output_free);
	g_ptr_array_add(ordered, lf_box_output_copy((const LfBoxOutput *)g_ptr_array_index(listed, primary)));
	for (i = 0; i < listed->len; i++) {
		if (i != primary)
			g_ptr_array_add(ordered, lf_box_output_copy((const LfBoxOutput *)g_ptr_array_index(listed, i)));
	}
	return ordered;
}

gboolean
lf_box_controller_lineup(
	LfBoxController  *self,
	GError          **error
){
	g_autoptr(GPtrArray) listed = NULL;
	g_autoptr(GPtrArray) ordered = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GPtrArray) placements = NULL;
	LfBoxLayout *layout;
	gboolean placed;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	/* --- the outputs and the layout --- */
	listed = lf_box_placer_list_outputs(self->placer, error);
	if (listed == NULL)
		return FALSE;
	if (listed->len == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no output to lay the boxes out on");
		return FALSE;
	}
	ordered = order_outputs(self, listed);
	if (self->layout_name != NULL)
		layout = lf_box_layout_set_lookup(self->layouts, self->layout_name);
	else
		layout = lf_box_layout_set_select(self->layouts, (const LfBoxOutput *)g_ptr_array_index(ordered, 0),
		                                  ordered->len, self->count);
	if (layout == NULL) {
		const LfBoxOutput *main_output;

		main_output = (const LfBoxOutput *)g_ptr_array_index(ordered, 0);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no layout fits %u boxes on %s (%dx%d)",
		            self->count, main_output->name, main_output->area.width, main_output->area.height);
		return FALSE;
	}
	slots = lf_box_layout_solve(layout, ordered, self->count, error);
	if (slots == NULL)
		return FALSE;

	/* --- keep the result, place the windows, tell the clients --- */
	g_set_object(&self->layout, layout);
	g_clear_pointer(&self->outputs, g_ptr_array_unref);
	self->outputs = g_steal_pointer(&ordered);
	g_clear_pointer(&self->slots, g_ptr_array_unref);
	self->slots = g_steal_pointer(&slots);
	placements = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_placement_free);
	for (i = 0; i < self->count; i++) {
		guint box;

		box = self->seats[i];
		g_ptr_array_add(placements, lf_box_placement_new(box, self->boxes[box - 1].pid,
		                                                 (const LfBoxSlot *)g_ptr_array_index(self->slots, i)));
	}
	placed = lf_box_placer_place(self->placer, placements, error);
	push_all(self);
	emit_changed(self);
	return placed;
}

const LfBoxSlot *
lf_box_controller_get_slot(
	LfBoxController *self,
	guint            box
){
	guint slot;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), NULL);
	slot = lf_box_controller_get_slot_of_box(self, box);
	if (self->slots == NULL || slot >= self->slots->len)
		return NULL;
	return (const LfBoxSlot *)g_ptr_array_index(self->slots, slot);
}

/* ------------------------------------------------------------------ */
/* The seating                                                        */

guint
lf_box_controller_get_box_in_slot(
	LfBoxController *self,
	guint            slot
){
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), 0);
	return slot < self->count ? self->seats[slot] : 0;
}

guint
lf_box_controller_get_slot_of_box(
	LfBoxController *self,
	guint            box
){
	guint i;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), G_MAXUINT);
	for (i = 0; i < self->count; i++) {
		if (self->seats[i] == box)
			return i;
	}
	return G_MAXUINT;
}

guint
lf_box_controller_get_main(LfBoxController *self)
{
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), 0);
	return self->seats[0];
}

/* re-places after a seating change: the windows move, the clients hear;
 * a line-up that cannot run (no outputs yet) leaves the seating changed */
static void
reseat(LfBoxController *self)
{
	g_autoptr(GError) error = NULL;

	if (!lf_box_controller_lineup(self, &error)) {
		g_message("multibox: %s", error->message);
		push_all(self);
		emit_changed(self);
	}
}

gboolean
lf_box_controller_swap(
	LfBoxController  *self,
	guint             a,
	guint             b,
	GError          **error
){
	guint slot_a;
	guint slot_b;
	gboolean main_moved;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	if (!check_box(self, a, error) || !check_box(self, b, error))
		return FALSE;
	if (a == b)
		return TRUE;
	slot_a = lf_box_controller_get_slot_of_box(self, a);
	slot_b = lf_box_controller_get_slot_of_box(self, b);
	self->seats[slot_a] = b;
	self->seats[slot_b] = a;
	main_moved = slot_a == 0 || slot_b == 0;
	reseat(self);
	/* the focus follows the main character to its new window */
	if (main_moved && self->focus_follows_main) {
		g_autoptr(GError) local = NULL;

		if (!lf_box_controller_focus(self, self->seats[0], &local))
			g_debug("multibox: focus: %s", local->message);
	}
	return TRUE;
}

gboolean
lf_box_controller_set_main(
	LfBoxController  *self,
	guint             box,
	GError          **error
){
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	if (!check_box(self, box, error))
		return FALSE;
	return lf_box_controller_swap(self, self->seats[0], box, error);
}

/* ------------------------------------------------------------------ */
/* The focus                                                          */

static Conn *
conn_of_box(
	LfBoxController *self,
	guint            box
){
	guint i;

	for (i = 0; i < self->conns->len; i++) {
		Conn *conn;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		if (conn->box == box)
			return conn;
	}
	return NULL;
}

static void conn_send(Conn *conn, JsonObject *message);

gboolean
lf_box_controller_focus(
	LfBoxController  *self,
	guint             box,
	GError          **error
){
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	if (!check_box(self, box, error))
		return FALSE;
	if (self->main_follows_focus && lf_box_controller_get_main(self) != box) {
		gboolean follows;
		gboolean done;

		follows = self->focus_follows_main;
		self->focus_follows_main = FALSE;
		done = lf_box_controller_set_main(self, box, error);
		self->focus_follows_main = follows;
		if (!done)
			return FALSE;
	}
	if (!lf_box_placer_focus(self->placer, box, self->boxes[box - 1].pid, &local)) {
		Conn *conn;

		/* without a compositor protocol the client raises itself */
		conn = conn_of_box(self, box);
		if (!g_error_matches(local, LF_ERROR, LF_ERROR_UNSUPPORTED) || conn == NULL) {
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
		{
			g_autoptr(JsonObject) message = NULL;

			message = json_object_new();
			json_object_set_string_member(message, "op", "focus");
			conn_send(conn, message);
		}
	}
	self->focused = box;
	emit_changed(self);
	return TRUE;
}

gboolean
lf_box_controller_focus_step(
	LfBoxController  *self,
	gint              step,
	GError          **error
){
	gint from;
	gint next;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	from = self->focused >= 1 && self->focused <= self->count ? (gint)self->focused
	                                                           : (gint)lf_box_controller_get_main(self);
	next = ((from - 1 + (step < 0 ? -1 : 1)) % (gint)self->count + (gint)self->count) % (gint)self->count;
	return lf_box_controller_focus(self, (guint)next + 1, error);
}

guint
lf_box_controller_get_focused(LfBoxController *self)
{
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), 0);
	return self->focused;
}

void
lf_box_controller_set_focus_follows_main(
	LfBoxController *self,
	gboolean         on
){
	g_return_if_fail(LF_IS_BOX_CONTROLLER(self));
	self->focus_follows_main = on;
}

void
lf_box_controller_set_main_follows_focus(
	LfBoxController *self,
	gboolean         on
){
	g_return_if_fail(LF_IS_BOX_CONTROLLER(self));
	self->main_follows_focus = on;
}

/* ------------------------------------------------------------------ */
/* The broadcast                                                      */

gboolean
lf_box_controller_set_broadcast(
	LfBoxController  *self,
	const gchar      *group,
	gboolean          on,
	GError          **error
){
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	if (group == NULL || *group == '\0') {
		self->broadcast = on;
	} else if (!lf_multibox_group_is_valid(group)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "'%s' is not a key group name", group);
		return FALSE;
	} else if (on) {
		g_hash_table_remove(self->disabled, group);
	} else {
		g_hash_table_add(self->disabled, g_strdup(group));
	}
	push_all(self);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_box_controller_get_broadcast(LfBoxController *self)
{
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);
	return self->broadcast;
}

/* sorts a string vector's entries */
static gint
compare_entries(
	const void *a,
	const void *b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

GStrv
lf_box_controller_get_disabled_groups(LfBoxController *self)
{
	g_autofree gpointer *keys = NULL;
	GStrvBuilder *builder;
	GStrv groups;
	guint length;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), NULL);
	keys = g_hash_table_get_keys_as_array(self->disabled, &length);
	builder = g_strv_builder_new();
	for (i = 0; i < length; i++)
		g_strv_builder_add(builder, (const gchar *)keys[i]);
	groups = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	qsort(groups, g_strv_length(groups), sizeof(gchar *), compare_entries);
	return groups;
}

void
lf_box_controller_set_round_robin(
	LfBoxController *self,
	gboolean         on
){
	g_return_if_fail(LF_IS_BOX_CONTROLLER(self));
	self->round_robin = on;
	push_all(self);
	emit_changed(self);
}

gboolean
lf_box_controller_get_round_robin(LfBoxController *self)
{
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);
	return self->round_robin;
}

/* ------------------------------------------------------------------ */
/* The boxes                                                          */

void
lf_box_controller_set_box_pid(
	LfBoxController *self,
	guint            box,
	GPid             pid
){
	g_return_if_fail(LF_IS_BOX_CONTROLLER(self));
	g_return_if_fail(box >= 1 && box <= self->count);
	self->boxes[box - 1].pid = pid;
}

void
lf_box_controller_set_box_name(
	LfBoxController *self,
	guint            box,
	const gchar     *name
){
	Conn *conn;

	g_return_if_fail(LF_IS_BOX_CONTROLLER(self));
	g_return_if_fail(box >= 1 && box <= self->count);
	if (g_strcmp0(self->boxes[box - 1].name, name) == 0)
		return;
	g_free(self->boxes[box - 1].name);
	self->boxes[box - 1].name = name != NULL && *name != '\0' ? g_strdup(name) : NULL;
	/* the overlay shows the name */
	conn = conn_of_box(self, box);
	if (conn != NULL)
		push_all(self);
	emit_changed(self);
}

const gchar *
lf_box_controller_get_box_name(
	LfBoxController *self,
	guint            box
){
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), NULL);
	if (box < 1 || box > self->count)
		return NULL;
	return self->boxes[box - 1].name;
}

gboolean
lf_box_controller_set_label(
	LfBoxController  *self,
	guint             box,
	const gchar      *label,
	GError          **error
){
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	if (!check_box(self, box, error))
		return FALSE;
	if (label != NULL && (strlen(label) > LF_BOX_LABEL_MAX || !g_utf8_validate(label, -1, NULL))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a label is UTF-8 of at most %d bytes", LF_BOX_LABEL_MAX);
		return FALSE;
	}
	g_free(self->boxes[box - 1].label);
	self->boxes[box - 1].label = label != NULL && *label != '\0' ? g_strdup(label) : NULL;
	push_all(self);
	emit_changed(self);
	return TRUE;
}

gchar *
lf_box_controller_get_label(
	LfBoxController *self,
	guint            box
){
	const Box *record;
	const gchar *text;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), NULL);
	if (box < 1 || box > self->count)
		return g_strdup("");
	record = &self->boxes[box - 1];
	text = record->label != NULL ? record->label : record->name;
	return text != NULL ? g_strdup_printf("%u %s", box, text) : g_strdup_printf("%u", box);
}

/* ------------------------------------------------------------------ */
/* Saving the seating                                                 */

static gchar *
default_save_path(LfBoxController *self)
{
	LfProfile *profile;
	g_autofree gchar *file = NULL;
	const gchar *config;

	profile = lf_profile_get_active();
	config = profile != NULL ? lf_profile_get_config_dir(profile) : NULL;
	file = g_strdup_printf("%s-slots.yaml", self->group);
	if (config == NULL)
		return g_build_filename(g_get_user_config_dir(), "librefall", "multibox", file, NULL);
	return g_build_filename(config, "multibox", file, NULL);
}

gboolean
lf_box_controller_save(
	LfBoxController  *self,
	const gchar      *path,
	GError          **error
){
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlSequence) list = NULL;
	g_autoptr(YamlNode) node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *where = NULL;
	g_autofree gchar *dir = NULL;
	g_autoptr(GError) local = NULL;
	gsize length;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	where = path != NULL ? g_strdup(path) : default_save_path(self);
	list = yaml_sequence_new();
	for (i = 0; i < self->count; i++) {
		g_autoptr(YamlMapping) entry = NULL;
		g_autoptr(YamlNode) entry_node = NULL;
		const Box *record;

		record = &self->boxes[self->seats[i] - 1];
		entry = yaml_mapping_new();
		yaml_mapping_set_int_member(entry, "box", (gint64)self->seats[i]);
		yaml_mapping_set_string_member(entry, "name", record->name != NULL ? record->name : "");
		yaml_mapping_set_string_member(entry, "label", record->label != NULL ? record->label : "");
		entry_node = yaml_node_new_mapping(entry);
		yaml_sequence_add_element(list, entry_node);
	}
	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", 1);
	yaml_mapping_set_string_member(root, "group", self->group);
	yaml_mapping_set_string_member(root, "layout", self->layout_name != NULL ? self->layout_name : "auto");
	yaml_mapping_set_sequence_member(root, "slots", list);
	node = yaml_node_new_mapping(root);
	generator = yaml_generator_new();
	yaml_generator_set_root(generator, node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	dir = g_path_get_dirname(where);
	if (g_mkdir_with_parents(dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", dir);
		return FALSE;
	}
	if (!g_file_set_contents(where, data, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", where, local->message);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_box_controller_restore(
	LfBoxController  *self,
	const gchar      *path,
	GError          **error
){
	g_autofree gchar *where = NULL;
	g_autofree gchar *text = NULL;
	g_autofree guint *seats = NULL;
	g_autofree gboolean *seated = NULL;
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GPtrArray) labels = NULL;
	YamlNode *node;
	YamlMapping *root;
	YamlSequence *list;
	const gchar *layout;
	gsize length;
	guint filled;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	where = path != NULL ? g_strdup(path) : default_save_path(self);
	if (!g_file_get_contents(where, &text, &length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no saved seating: %s", local->message);
		return FALSE;
	}
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &local) ||
	    (node = yaml_parser_get_root(parser)) == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", where,
		            local != NULL ? local->message : "expected a mapping");
		return FALSE;
	}
	root = yaml_node_get_mapping(node);
	if (yaml_mapping_get_int_member(root, "version") != 1 ||
	    (list = yaml_mapping_get_sequence_member(root, "slots")) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: not a version 1 seating", where);
		return FALSE;
	}

	/* --- stage the seating: by name when known, then by number, then
	 * the boxes left over in the slots left over --- */
	seats = g_new0(guint, self->count);
	seated = g_new0(gboolean, self->count + 1);
	labels = g_ptr_array_new_full(self->count + 1, g_free);
	for (i = 0; i <= self->count; i++)
		g_ptr_array_add(labels, NULL);
	for (i = 0; i < yaml_sequence_get_length(list); i++) {
		if (yaml_sequence_get_mapping_element(list, i) == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: slot %u is not a mapping", where, i);
			return FALSE;
		}
	}
	filled = MIN(yaml_sequence_get_length(list), self->count);
	for (i = 0; i < filled; i++) {
		YamlMapping *entry;
		const gchar *name;
		guint k;

		entry = yaml_sequence_get_mapping_element(list, i);
		name = yaml_mapping_get_string_member(entry, "name");
		for (k = 1; name != NULL && *name != '\0' && k <= self->count; k++) {
			if (!seated[k] && g_strcmp0(self->boxes[k - 1].name, name) == 0) {
				seats[i] = k;
				seated[k] = TRUE;
				break;
			}
		}
	}
	for (i = 0; i < filled; i++) {
		gint64 number;

		if (seats[i] != 0)
			continue;
		number = yaml_mapping_get_int_member(yaml_sequence_get_mapping_element(list, i), "box");
		if (number >= 1 && number <= (gint64)self->count && !seated[number]) {
			seats[i] = (guint)number;
			seated[number] = TRUE;
		}
	}
	for (i = 0; i < self->count; i++) {
		guint k;

		if (seats[i] != 0)
			continue;
		for (k = 1; k <= self->count && seated[k]; k++)
			;
		seats[i] = k;
		seated[k] = TRUE;
	}
	/* the labels go with the box seated where they were saved */
	for (i = 0; i < filled; i++) {
		const gchar *label;

		label = yaml_mapping_get_string_member(yaml_sequence_get_mapping_element(list, i), "label");
		if (label != NULL && strlen(label) <= LF_BOX_LABEL_MAX && g_utf8_validate(label, -1, NULL))
			g_ptr_array_index(labels, seats[i]) = g_strdup(label);
	}

	/* --- apply --- */
	memcpy(self->seats, seats, sizeof(guint) * self->count);
	for (i = 1; i <= self->count; i++) {
		if (g_ptr_array_index(labels, i) != NULL) {
			g_free(self->boxes[i - 1].label);
			self->boxes[i - 1].label = *(gchar *)g_ptr_array_index(labels, i) != '\0'
			                           ? g_strdup((const gchar *)g_ptr_array_index(labels, i)) : NULL;
		}
	}
	layout = yaml_mapping_get_string_member(root, "layout");
	g_free(self->layout_name);
	self->layout_name = layout != NULL && lf_box_layout_set_lookup(self->layouts, layout) != NULL
	                    ? g_strdup(layout) : NULL;
	emit_changed(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Commands                                                           */

static gboolean
parse_switch(
	const gchar *word,
	gboolean    *on
){
	if (g_ascii_strcasecmp(word, "on") == 0 || g_ascii_strcasecmp(word, "true") == 0) {
		*on = TRUE;
		return TRUE;
	}
	if (g_ascii_strcasecmp(word, "off") == 0 || g_ascii_strcasecmp(word, "false") == 0) {
		*on = FALSE;
		return TRUE;
	}
	return FALSE;
}

static gboolean
parse_box(
	const gchar *word,
	guint       *box
){
	guint64 value;

	if (word == NULL || !g_ascii_string_to_unsigned(word, 10, 1, 64, &value, NULL))
		return FALSE;
	*box = (guint)value;
	return TRUE;
}

static gboolean
usage(
	GError      **error,
	const gchar  *text
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "usage: /box %s", text);
	return FALSE;
}

gboolean
lf_box_controller_run_command(
	LfBoxController  *self,
	const gchar      *line,
	gchar           **reply,
	GError          **error
){
	g_auto(GStrv) words = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *stripped = NULL;
	const gchar *verb;
	guint n;
	guint box;
	gboolean on;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);
	g_return_val_if_fail(line != NULL, FALSE);

	/* "/box main 4", "box main 4" and "main 4" are the same command */
	stripped = g_strstrip(g_strdup(line));
	words = g_strsplit_set(stripped, " \t", -1);
	{
		GStrvBuilder *builder;
		guint i;

		builder = g_strv_builder_new();
		for (i = 0; words[i] != NULL; i++) {
			if (words[i][0] != '\0')
				g_strv_builder_add(builder, words[i]);
		}
		g_strfreev(words);
		words = g_strv_builder_end(builder);
		g_strv_builder_unref(builder);
	}
	n = g_strv_length(words);
	if (n > 0 && (g_ascii_strcasecmp(words[0], "/box") == 0 || g_ascii_strcasecmp(words[0], "box") == 0)) {
		gchar **rest;

		rest = g_strdupv(words + 1);
		g_strfreev(words);
		words = rest;
		n--;
	}
	verb = n > 0 ? words[0] : "status";

	if (g_ascii_strcasecmp(verb, "main") == 0) {
		if (n != 2 || !parse_box(words[1], &box))
			return usage(error, "main N");
		if (!lf_box_controller_set_main(self, box, error))
			return FALSE;
		text = g_strdup_printf("box %u is main", box);
	} else if (g_ascii_strcasecmp(verb, "swap") == 0) {
		guint other;

		if (n != 3 || !parse_box(words[1], &box) || !parse_box(words[2], &other))
			return usage(error, "swap A B");
		if (!lf_box_controller_swap(self, box, other, error))
			return FALSE;
		text = g_strdup_printf("boxes %u and %u swapped", box, other);
	} else if (g_ascii_strcasecmp(verb, "focus") == 0) {
		if (n != 2 || !parse_box(words[1], &box))
			return usage(error, "focus N");
		if (!lf_box_controller_focus(self, box, error))
			return FALSE;
		text = g_strdup_printf("box %u focused", box);
	} else if (g_ascii_strcasecmp(verb, "next") == 0 || g_ascii_strcasecmp(verb, "previous") == 0 ||
	           g_ascii_strcasecmp(verb, "prev") == 0) {
		if (!lf_box_controller_focus_step(self, g_ascii_strcasecmp(verb, "next") == 0 ? 1 : -1, error))
			return FALSE;
		text = g_strdup_printf("box %u focused", self->focused);
	} else if (g_ascii_strcasecmp(verb, "lineup") == 0) {
		if (!lf_box_controller_lineup(self, error))
			return FALSE;
		text = g_strdup_printf("%u boxes lined up in %s", self->count,
		                       self->layout != NULL ? lf_box_layout_get_name(self->layout) : "?");
	} else if (g_ascii_strcasecmp(verb, "layout") == 0) {
		if (n > 2)
			return usage(error, "layout [NAME|auto]");
		if (n == 2 && !lf_box_controller_set_layout(self, words[1], error))
			return FALSE;
		text = g_strdup_printf("layout %s%s", self->layout != NULL ? lf_box_layout_get_name(self->layout) : "?",
		                       self->layout_name == NULL ? " (automatic)" : "");
	} else if (g_ascii_strcasecmp(verb, "layouts") == 0) {
		g_auto(GStrv) names = NULL;
		g_autofree gchar *joined = NULL;

		names = lf_box_layout_set_list_names(self->layouts);
		joined = g_strjoinv(", ", names);
		text = g_strdup_printf("layouts: %s", joined);
	} else if (g_ascii_strcasecmp(verb, "broadcast") == 0) {
		if ((n != 2 && n != 3) || !parse_switch(words[1], &on))
			return usage(error, "broadcast on|off [GROUP]");
		if (!lf_box_controller_set_broadcast(self, n == 3 ? words[2] : NULL, on, error))
			return FALSE;
		text = n == 3 ? g_strdup_printf("key group %s %s", words[2], on ? "on" : "off")
		              : g_strdup_printf("key broadcast %s", on ? "on" : "off");
	} else if (g_ascii_strcasecmp(verb, "round-robin") == 0) {
		if (n != 2 || !parse_switch(words[1], &on))
			return usage(error, "round-robin on|off");
		lf_box_controller_set_round_robin(self, on);
		text = g_strdup_printf("round robin %s", on ? "on" : "off");
	} else if (g_ascii_strcasecmp(verb, "focus-follows-main") == 0) {
		if (n != 2 || !parse_switch(words[1], &on))
			return usage(error, "focus-follows-main on|off");
		lf_box_controller_set_focus_follows_main(self, on);
		text = g_strdup_printf("focus follows main %s", on ? "on" : "off");
	} else if (g_ascii_strcasecmp(verb, "main-follows-focus") == 0) {
		if (n != 2 || !parse_switch(words[1], &on))
			return usage(error, "main-follows-focus on|off");
		lf_box_controller_set_main_follows_focus(self, on);
		text = g_strdup_printf("main follows focus %s", on ? "on" : "off");
	} else if (g_ascii_strcasecmp(verb, "label") == 0) {
		g_autofree gchar *label = NULL;

		if (n < 2 || !parse_box(words[1], &box))
			return usage(error, "label N [TEXT]");
		label = n > 2 ? g_strjoinv(" ", words + 2) : NULL;
		if (!lf_box_controller_set_label(self, box, label, error))
			return FALSE;
		text = lf_box_controller_get_label(self, box);
	} else if (g_ascii_strcasecmp(verb, "save") == 0) {
		if (!lf_box_controller_save(self, NULL, error))
			return FALSE;
		text = g_strdup("seating saved");
	} else if (g_ascii_strcasecmp(verb, "restore") == 0) {
		if (!lf_box_controller_restore(self, NULL, error))
			return FALSE;
		reseat(self);
		text = g_strdup("seating restored");
	} else if (g_ascii_strcasecmp(verb, "status") == 0) {
		text = lf_box_controller_describe(self);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "unknown /box command '%s' (main, swap, focus, next, previous, lineup, layout, "
		            "layouts, broadcast, round-robin, focus-follows-main, main-follows-focus, label, "
		            "save, restore, status)", verb);
		return FALSE;
	}
	if (reply != NULL)
		*reply = g_steal_pointer(&text);
	return TRUE;
}

/* a YAML double-quoted scalar */
static void
append_quoted(
	GString     *out,
	const gchar *text
){
	const gchar *p;

	g_string_append_c(out, '"');
	for (p = text != NULL ? text : ""; *p != '\0'; p++) {
		if (*p == '"' || *p == '\\')
			g_string_append_c(out, '\\');
		g_string_append_c(out, *p);
	}
	g_string_append_c(out, '"');
}

gchar *
lf_box_controller_describe(LfBoxController *self)
{
	g_auto(GStrv) off = NULL;
	GString *out;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), NULL);

	out = g_string_new(NULL);
	g_string_append_printf(out, "group: %s\nplacer: %s\nlayout: %s\nlayout-choice: %s\n", self->group,
	                       lf_box_placer_get_name(self->placer),
	                       self->layout != NULL ? lf_box_layout_get_name(self->layout) : "none",
	                       self->layout_name != NULL ? self->layout_name : "auto");
	g_string_append_printf(out, "main: %u\nfocused: %u\nfocus-follows-main: %s\nmain-follows-focus: %s\n",
	                       lf_box_controller_get_main(self), self->focused,
	                       self->focus_follows_main ? "true" : "false",
	                       self->main_follows_focus ? "true" : "false");
	off = lf_box_controller_get_disabled_groups(self);
	g_string_append_printf(out, "broadcast: %s\nround-robin: %s\ngroups-off: [",
	                       self->broadcast ? "true" : "false", self->round_robin ? "true" : "false");
	for (i = 0; off[i] != NULL; i++)
		g_string_append_printf(out, "%s%s", i > 0 ? ", " : "", off[i]);
	g_string_append(out, "]\noutputs:\n");
	for (i = 0; self->outputs != NULL && i < self->outputs->len; i++) {
		const LfBoxOutput *output;

		output = (const LfBoxOutput *)g_ptr_array_index(self->outputs, i);
		g_string_append_printf(out, "  - { name: %s, x: %d, y: %d, width: %d, height: %d }\n", output->name,
		                       output->area.x, output->area.y, output->area.width, output->area.height);
	}
	g_string_append(out, "slots:\n");
	for (i = 0; i < self->count; i++) {
		const LfBoxSlot *slot;
		guint box;

		box = self->seats[i];
		slot = self->slots != NULL && i < self->slots->len ? (const LfBoxSlot *)g_ptr_array_index(self->slots, i)
		                                                    : NULL;
		g_string_append_printf(out, "  - { slot: %u, box: %u, name: ", i, box);
		append_quoted(out, self->boxes[box - 1].name);
		g_string_append_printf(out, ", connected: %s", conn_of_box(self, box) != NULL ? "true" : "false");
		if (slot != NULL)
			g_string_append_printf(out, ", output: %s, x: %d, y: %d, width: %d, height: %d, scale: %g, fps: %d",
			                       slot->output, slot->frame.x, slot->frame.y, slot->frame.width,
			                       slot->frame.height, slot->scale, slot->fps);
		g_string_append(out, " }\n");
	}
	return g_string_free(out, FALSE);
}

/* ------------------------------------------------------------------ */
/* The channel                                                        */

static void
conn_free(Conn *conn)
{
	if (conn == NULL)
		return;
	if (conn->cancel != NULL)
		g_cancellable_cancel(conn->cancel);
	g_clear_object(&conn->cancel);
	if (conn->connection != NULL)
		(void)g_io_stream_close(G_IO_STREAM(conn->connection), NULL, NULL);
	g_clear_object(&conn->in);
	g_clear_object(&conn->connection);
	g_free(conn);
}

static gchar *
to_line(JsonObject *message)
{
	g_autoptr(JsonNode) node = NULL;
	g_autoptr(JsonGenerator) generator = NULL;
	g_autofree gchar *text = NULL;

	node = json_node_new(JSON_NODE_OBJECT);
	json_node_set_object(node, message);
	generator = json_generator_new();
	json_generator_set_root(generator, node);
	text = json_generator_to_data(generator, NULL);
	return g_strconcat(text, "\n", NULL);
}

/* writes one message */
static void
conn_send(
	Conn       *conn,
	JsonObject *message
){
	g_autofree gchar *line = NULL;
	g_autoptr(GError) error = NULL;

	if (conn->connection == NULL || conn->broken)
		return;
	line = to_line(message);
	/* a peer that went away is dropped when its read ends */
	if (!g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(conn->connection)),
	                               line, strlen(line), NULL, NULL, &error)) {
		g_debug("multibox: box channel: %s", error->message);
		conn->broken = TRUE;
	}
}

/* what a box hears: its slot, label and broadcast role */
static void
push_box(
	LfBoxController *self,
	Conn            *conn
){
	g_autoptr(JsonObject) slot_message = NULL;
	g_autoptr(JsonObject) broadcast = NULL;
	g_autofree gchar *label = NULL;
	g_auto(GStrv) off = NULL;
	const LfBoxSlot *slot;
	JsonArray *groups;
	guint index;
	guint i;

	index = lf_box_controller_get_slot_of_box(self, conn->box);
	slot = lf_box_controller_get_slot(self, conn->box);
	label = lf_box_controller_get_label(self, conn->box);
	slot_message = json_object_new();
	json_object_set_string_member(slot_message, "op", "slot");
	json_object_set_int_member(slot_message, "box", conn->box);
	json_object_set_int_member(slot_message, "slot", index);
	json_object_set_boolean_member(slot_message, "main", index == 0);
	json_object_set_string_member(slot_message, "label", label);
	if (slot != NULL) {
		json_object_set_string_member(slot_message, "output", slot->output);
		json_object_set_int_member(slot_message, "x", slot->frame.x);
		json_object_set_int_member(slot_message, "y", slot->frame.y);
		json_object_set_int_member(slot_message, "width", slot->frame.width);
		json_object_set_int_member(slot_message, "height", slot->frame.height);
		json_object_set_double_member(slot_message, "scale", slot->scale);
		json_object_set_int_member(slot_message, "fps", slot->fps);
	}
	/* without a compositor protocol the client sizes (and moves) itself */
	json_object_set_boolean_member(slot_message, "place", !lf_box_placer_get_positions_windows(self->placer));
	conn_send(conn, slot_message);

	broadcast = json_object_new();
	json_object_set_string_member(broadcast, "op", "broadcast");
	json_object_set_boolean_member(broadcast, "on", self->broadcast);
	groups = json_array_new();
	off = lf_box_controller_get_disabled_groups(self);
	for (i = 0; off[i] != NULL; i++)
		json_array_add_string_element(groups, off[i]);
	json_object_set_array_member(broadcast, "off", groups);
	json_object_set_boolean_member(broadcast, "round_robin", self->round_robin);
	/* the main box's presses are the ones the others replay */
	json_object_set_boolean_member(broadcast, "source", index == 0);
	conn_send(conn, broadcast);
}

static void
push_all(LfBoxController *self)
{
	guint i;

	for (i = 0; i < self->conns->len; i++) {
		Conn *conn;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		if (conn->box > 0)
			push_box(self, conn);
	}
}

static void
reply(
	Conn        *conn,
	gint64       id,
	gboolean     ok,
	const gchar *text
){
	g_autoptr(JsonObject) message = NULL;

	message = json_object_new();
	json_object_set_string_member(message, "op", "reply");
	json_object_set_int_member(message, "id", id);
	json_object_set_boolean_member(message, "ok", ok);
	json_object_set_string_member(message, "text", text != NULL ? text : "");
	conn_send(conn, message);
}

/* one message from a connection; FALSE drops it */
static gboolean
handle_message(
	LfBoxController *self,
	Conn            *conn,
	JsonObject      *message
){
	const gchar *op;

	op = json_object_has_member(message, "op") ? json_object_get_string_member(message, "op") : NULL;
	if (g_strcmp0(op, "hello") == 0) {
		gint64 box;
		Conn *other;

		box = json_object_has_member(message, "box") ? json_object_get_int_member(message, "box") : 0;
		if (box < 1 || box > (gint64)self->count || conn->box != 0)
			return FALSE;
		/* a box that reconnects replaces its old connection */
		other = conn_of_box(self, (guint)box);
		if (other != NULL)
			g_ptr_array_remove(self->conns, other);
		conn->box = (guint)box;
		if (json_object_has_member(message, "pid") && self->boxes[box - 1].pid == 0)
			self->boxes[box - 1].pid = (GPid)json_object_get_int_member(message, "pid");
		push_box(self, conn);
		emit_changed(self);
		return TRUE;
	}
	if (g_strcmp0(op, "name") == 0) {
		JsonNode *name;

		if (conn->box == 0)
			return FALSE;
		name = json_object_get_member(message, "name");
		if (name != NULL && !json_node_is_null(name) &&
		    (json_node_get_value_type(name) != G_TYPE_STRING ||
		     strlen(json_node_get_string(name)) > LF_BOX_LABEL_MAX))
			return FALSE;
		lf_box_controller_set_box_name(self, conn->box,
		                               name != NULL && !json_node_is_null(name) ? json_node_get_string(name) : NULL);
		return TRUE;
	}
	if (g_strcmp0(op, "focused") == 0) {
		if (conn->box == 0)
			return FALSE;
		box_focused(self, conn->box);
		return TRUE;
	}
	if (g_strcmp0(op, "command") == 0) {
		g_autofree gchar *text = NULL;
		g_autoptr(GError) error = NULL;
		const gchar *line;
		gint64 id;

		id = json_object_has_member(message, "id") ? json_object_get_int_member(message, "id") : 0;
		line = json_object_has_member(message, "line") ? json_object_get_string_member(message, "line") : NULL;
		if (line == NULL)
			return FALSE;
		if (lf_box_controller_run_command(self, line, &text, &error))
			reply(conn, id, TRUE, text);
		else
			reply(conn, id, FALSE, error->message);
		return TRUE;
	}
	return FALSE;
}

static void conn_read(Conn *conn);

static void
drop_conn(
	LfBoxController *self,
	Conn            *conn
){
	gboolean had_box;

	had_box = conn->box > 0;
	g_ptr_array_remove(self->conns, conn);
	if (had_box)
		emit_changed(self);
}

/* one line read; the controller outlives its connections (it closes
 * them, cancelling their reads, before it goes) */
static void
on_line(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autofree gchar *line = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonParser) parser = NULL;
	LfBoxController *self;
	Conn *conn;
	JsonNode *root;
	gsize length;

	line = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(source), result, &length, &error);
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return;
	conn = (Conn *)user_data;
	self = conn->owner;
	if (line == NULL || length > LF_BOX_CHANNEL_LINE_MAX) {
		drop_conn(self, conn);
		return;
	}
	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, line, (gssize)length, NULL) ||
	    (root = json_parser_get_root(parser)) == NULL || !JSON_NODE_HOLDS_OBJECT(root) ||
	    !handle_message(self, conn, json_node_get_object(root))) {
		g_debug("multibox: box channel: a bad message, the connection is dropped");
		drop_conn(self, conn);
		return;
	}
	/* the message may have closed the channel */
	if (g_ptr_array_find(self->conns, conn, NULL))
		conn_read(conn);
}

static void
conn_read(Conn *conn)
{
	g_data_input_stream_read_line_async(conn->in, G_PRIORITY_DEFAULT, conn->cancel, on_line, conn);
}

static gboolean
on_incoming(
	GSocketService    *service,
	GSocketConnection *connection,
	GObject           *source,
	gpointer           user_data
){
	LfBoxController *self;
	g_autoptr(GCredentials) credentials = NULL;
	Conn *conn;

	(void)service;
	(void)source;
	self = LF_BOX_CONTROLLER(user_data);
	/* only the player's own processes */
	credentials = g_socket_get_credentials(g_socket_connection_get_socket(connection), NULL);
	if (credentials == NULL || g_credentials_get_unix_user(credentials, NULL) != getuid()) {
		g_message("multibox: box channel: a peer of another user was refused");
		return TRUE;
	}
	conn = g_new0(Conn, 1);
	conn->owner = self;
	conn->connection = (GSocketConnection *)g_object_ref(connection);
	conn->in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(connection)));
	g_data_input_stream_set_newline_type(conn->in, G_DATA_STREAM_NEWLINE_TYPE_LF);
	conn->cancel = g_cancellable_new();
	g_ptr_array_add(self->conns, conn);
	conn_read(conn);
	return TRUE;
}

gboolean
lf_box_controller_listen(
	LfBoxController  *self,
	const gchar      *runtime_dir,
	GError          **error
){
	g_autofree gchar *directory = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), FALSE);

	lf_box_controller_close(self);
	directory = lf_multibox_get_directory(runtime_dir);
	if (!lf_multibox_ensure_directory(directory, error))
		return FALSE;
	path = lf_box_controller_socket_path(self->group, runtime_dir);

	/* a socket that answers is another launcher's; one that does not is
	 * a dead launcher's and goes */
	if (g_file_test(path, G_FILE_TEST_EXISTS)) {
		g_autoptr(GSocketClient) probe = NULL;
		g_autoptr(GSocketConnection) other = NULL;
		g_autoptr(GSocketAddress) probe_address = NULL;

		probe = g_socket_client_new();
		probe_address = g_unix_socket_address_new(path);
		other = g_socket_client_connect(probe, G_SOCKET_CONNECTABLE(probe_address), NULL, NULL);
		if (other != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "another multibox launch of group %s is running (%s)", self->group, path);
			return FALSE;
		}
		(void)g_unlink(path);
	}
	self->service = g_socket_service_new();
	address = g_unix_socket_address_new(path);
	if (!g_socket_listener_add_address(G_SOCKET_LISTENER(self->service), address, G_SOCKET_TYPE_STREAM,
	                                   G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, &local)) {
		g_clear_object(&self->service);
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, local->message);
		return FALSE;
	}
	(void)g_chmod(path, 0600);
	g_signal_connect(self->service, "incoming", G_CALLBACK(on_incoming), self);
	g_socket_service_start(self->service);
	self->socket_path = g_steal_pointer(&path);
	return TRUE;
}

const gchar *
lf_box_controller_get_socket_path(LfBoxController *self)
{
	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), NULL);
	return self->socket_path;
}

guint
lf_box_controller_get_connected(LfBoxController *self)
{
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_CONTROLLER(self), 0);
	count = 0;
	for (i = 0; i < self->conns->len; i++) {
		if (((Conn *)g_ptr_array_index(self->conns, i))->box > 0)
			count++;
	}
	return count;
}

void
lf_box_controller_close(LfBoxController *self)
{
	g_return_if_fail(LF_IS_BOX_CONTROLLER(self));

	if (self->lineup_source != 0)
		g_source_remove(self->lineup_source);
	self->lineup_source = 0;
	if (self->service != NULL) {
		g_socket_service_stop(self->service);
		g_socket_listener_close(G_SOCKET_LISTENER(self->service));
		g_signal_handlers_disconnect_by_data(self->service, self);
		g_clear_object(&self->service);
	}
	if (self->socket_path != NULL)
		(void)g_unlink(self->socket_path);
	g_clear_pointer(&self->socket_path, g_free);
	g_ptr_array_set_size(self->conns, 0);
}

/* ------------------------------------------------------------------ */
/* The command client                                                 */

gboolean
lf_box_send_command(
	const gchar  *group,
	const gchar  *runtime_dir,
	const gchar  *line,
	gchar       **reply_out,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *request = NULL;
	g_autoptr(GSocketClient) client = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(GSocketConnection) connection = NULL;
	g_autoptr(GDataInputStream) in = NULL;
	g_autoptr(JsonObject) message = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(line != NULL, FALSE);

	if (!lf_multibox_group_is_valid(group)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "'%s' is not a multibox group", group);
		return FALSE;
	}
	path = lf_box_controller_socket_path(group, runtime_dir);
	client = g_socket_client_new();
	g_socket_client_set_timeout(client, COMMAND_TIMEOUT);
	address = g_unix_socket_address_new(path);
	connection = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), NULL, &local);
	if (connection == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "no multibox launch of group %s: %s", group, local->message);
		return FALSE;
	}
	message = json_object_new();
	json_object_set_string_member(message, "op", "command");
	json_object_set_int_member(message, "id", 1);
	json_object_set_string_member(message, "line", line);
	request = to_line(message);
	if (!g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(connection)), request,
	                               strlen(request), NULL, NULL, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, local->message);
		return FALSE;
	}
	in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(connection)));
	g_data_input_stream_set_newline_type(in, G_DATA_STREAM_NEWLINE_TYPE_LF);
	for (;;) {
		g_autofree gchar *answer = NULL;
		g_autoptr(JsonParser) parser = NULL;
		JsonNode *root;
		JsonObject *object;
		gsize length;

		answer = g_data_input_stream_read_line(in, &length, NULL, &local);
		if (answer == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path,
			            local != NULL ? local->message : "the controller hung up");
			return FALSE;
		}
		parser = json_parser_new();
		if (!json_parser_load_from_data(parser, answer, (gssize)length, NULL) ||
		    (root = json_parser_get_root(parser)) == NULL || !JSON_NODE_HOLDS_OBJECT(root))
			continue;
		object = json_node_get_object(root);
		if (g_strcmp0(json_object_has_member(object, "op") ? json_object_get_string_member(object, "op")
		                                                   : NULL, "reply") != 0)
			continue;
		if (!json_object_get_boolean_member(object, "ok")) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", json_object_get_string_member(object, "text"));
			return FALSE;
		}
		if (reply_out != NULL)
			*reply_out = g_strdup(json_object_get_string_member(object, "text"));
		return TRUE;
	}
}
