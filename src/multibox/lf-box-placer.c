/*
 * lf-box-placer.c - the placement backends of the box controller
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  See lf-box-placer.h.  The gowl backend follows the
 * gowl-msg skill: name targets explicitly (window ids, output names),
 * float each box at its slot with `window.set_geometry` (that call does
 * not pick an output), send a window that opened on another output
 * with `window.send_to_monitor`, watch events on their own connection
 * instead of polling, and handle errors by code.
 *
 * `layout.apply` is not used.  Its second pass sends a window to the
 * first output whose bounds contain the box center, and a disabled
 * output still counts.  A closed laptop panel at 0,0 covers the top
 * half of a taller panel on the same origin, so the top-row boxes were
 * moved onto the dark panel and disappeared.
 */

#include "librefall.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                            */

guint
lf_box_title_box(const gchar *title)
{
	const gchar *p;
	guint64 value;
	gchar *end;

	if (title == NULL || !g_str_has_prefix(title, LF_BOX_TITLE_PREFIX))
		return 0;
	p = title + strlen(LF_BOX_TITLE_PREFIX);
	if (!g_ascii_isdigit(*p))
		return 0;
	value = g_ascii_strtoull(p, &end, 10);
	if ((*end != ' ' && *end != '\0') || value < 1 || value > 64)
		return 0;
	return (guint)value;
}

LfBoxPlacement *
lf_box_placement_new(
	guint            box,
	GPid             pid,
	const LfBoxSlot *slot
){
	LfBoxPlacement *self;

	g_return_val_if_fail(slot != NULL, NULL);

	self = g_new0(LfBoxPlacement, 1);
	self->box = box;
	self->pid = pid;
	self->slot = *slot;
	self->slot.output = g_strdup(slot->output);
	return self;
}

LfBoxPlacement *
lf_box_placement_copy(const LfBoxPlacement *placement)
{
	g_return_val_if_fail(placement != NULL, NULL);
	return lf_box_placement_new(placement->box, placement->pid, &placement->slot);
}

void
lf_box_placement_free(LfBoxPlacement *placement)
{
	if (placement == NULL)
		return;
	g_free(placement->slot.output);
	g_free(placement);
}

G_DEFINE_BOXED_TYPE(LfBoxPlacement, lf_box_placement, lf_box_placement_copy, lf_box_placement_free)

/* ------------------------------------------------------------------ */
/* The interface                                                      */

enum {
	SIGNAL_CHANGED,
	SIGNAL_FOCUSED,
	N_SIGNALS
};

static guint placer_signals[N_SIGNALS];

G_DEFINE_INTERFACE(LfBoxPlacer, lf_box_placer, G_TYPE_OBJECT)

static void
lf_box_placer_default_init(LfBoxPlacerInterface *iface)
{
	placer_signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_INTERFACE(iface),
	                                              G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                              G_TYPE_NONE, 0);
	placer_signals[SIGNAL_FOCUSED] = g_signal_new("focused", G_TYPE_FROM_INTERFACE(iface),
	                                              G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                              G_TYPE_NONE, 1, G_TYPE_UINT);
}

const gchar *
lf_box_placer_get_name(LfBoxPlacer *self)
{
	g_return_val_if_fail(LF_IS_BOX_PLACER(self), NULL);
	return LF_BOX_PLACER_GET_IFACE(self)->get_name(self);
}

GPtrArray *
lf_box_placer_list_outputs(
	LfBoxPlacer  *self,
	GError      **error
){
	g_return_val_if_fail(LF_IS_BOX_PLACER(self), NULL);
	return LF_BOX_PLACER_GET_IFACE(self)->list_outputs(self, error);
}

gboolean
lf_box_placer_place(
	LfBoxPlacer  *self,
	GPtrArray    *placements,
	GError      **error
){
	g_return_val_if_fail(LF_IS_BOX_PLACER(self), FALSE);
	g_return_val_if_fail(placements != NULL, FALSE);
	return LF_BOX_PLACER_GET_IFACE(self)->place(self, placements, error);
}

gboolean
lf_box_placer_focus(
	LfBoxPlacer  *self,
	guint         box,
	GPid          pid,
	GError      **error
){
	g_return_val_if_fail(LF_IS_BOX_PLACER(self), FALSE);
	return LF_BOX_PLACER_GET_IFACE(self)->focus(self, box, pid, error);
}

gboolean
lf_box_placer_get_positions_windows(LfBoxPlacer *self)
{
	g_return_val_if_fail(LF_IS_BOX_PLACER(self), FALSE);
	return LF_BOX_PLACER_GET_IFACE(self)->get_positions_windows(self);
}

gboolean
lf_box_placer_spawn(
	LfBoxPlacer          *self,
	const gchar * const  *argv,
	const LfBoxSlot      *slot,
	GPid                 *pid,
	GError              **error
){
	LfBoxPlacerInterface *iface;

	g_return_val_if_fail(LF_IS_BOX_PLACER(self), FALSE);
	g_return_val_if_fail(argv != NULL && argv[0] != NULL, FALSE);
	g_return_val_if_fail(slot != NULL, FALSE);
	g_return_val_if_fail(pid != NULL, FALSE);

	iface = LF_BOX_PLACER_GET_IFACE(self);
	if (iface->spawn == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s cannot start programs",
		            lf_box_placer_get_name(self));
		return FALSE;
	}
	return iface->spawn(self, argv, slot, pid, error);
}

void
lf_box_placer_emit_changed(LfBoxPlacer *self)
{
	g_return_if_fail(LF_IS_BOX_PLACER(self));
	g_signal_emit(self, placer_signals[SIGNAL_CHANGED], 0);
}

void
lf_box_placer_emit_focused(
	LfBoxPlacer *self,
	guint        box
){
	g_return_if_fail(LF_IS_BOX_PLACER(self));
	g_signal_emit(self, placer_signals[SIGNAL_FOCUSED], 0, box);
}

/* ------------------------------------------------------------------ */
/* gowl                                                               */

/* where we last put a window, and what it refused (a size it cannot
 * take, or an output it would not stay on) */
typedef struct {
	LfBoxRect  target;
	gchar     *output;
	LfBoxRect  refused;
	gboolean   has_refused;
	gchar     *refused_output;
	gboolean   has_refused_output;
} Placed;

struct _LfBoxPlacerGowl {
	GObject        parent_instance;

	LfGowlClient  *client;
	guint          tag;
	gboolean       keep_placed;
	GHashTable    *windows;     /* box -> gint64 window id (boxed in a pointer) */
	GHashTable    *placed;      /* window id (gint64 *) -> Placed */
	GHashTable    *pids;        /* box -> pid from the last placement */
	gulong         event_id;
};

static void lf_box_placer_gowl_iface_init(LfBoxPlacerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfBoxPlacerGowl, lf_box_placer_gowl, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_BOX_PLACER, lf_box_placer_gowl_iface_init))

static void
lf_box_placer_gowl_dispose(GObject *object)
{
	LfBoxPlacerGowl *self;

	self = LF_BOX_PLACER_GOWL(object);
	if (self->client != NULL) {
		if (self->event_id != 0)
			g_signal_handler_disconnect(self->client, self->event_id);
		self->event_id = 0;
		lf_gowl_client_close(self->client);
	}
	g_clear_object(&self->client);
	G_OBJECT_CLASS(lf_box_placer_gowl_parent_class)->dispose(object);
}

static void
lf_box_placer_gowl_finalize(GObject *object)
{
	LfBoxPlacerGowl *self;

	self = LF_BOX_PLACER_GOWL(object);
	g_hash_table_unref(self->windows);
	g_hash_table_unref(self->placed);
	g_hash_table_unref(self->pids);
	G_OBJECT_CLASS(lf_box_placer_gowl_parent_class)->finalize(object);
}

static void
lf_box_placer_gowl_class_init(LfBoxPlacerGowlClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_box_placer_gowl_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_box_placer_gowl_finalize;
}

static void
placed_free(gpointer data)
{
	Placed *placed;

	placed = (Placed *)data;
	g_free(placed->output);
	g_free(placed->refused_output);
	g_free(placed);
}

static void
lf_box_placer_gowl_init(LfBoxPlacerGowl *self)
{
	self->keep_placed = TRUE;
	self->windows = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->placed = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, placed_free);
	self->pids = g_hash_table_new(g_direct_hash, g_direct_equal);
}

static gint
int_member(
	JsonObject  *object,
	const gchar *name
){
	JsonNode *node;

	if (object == NULL || !json_object_has_member(object, name))
		return 0;
	node = json_object_get_member(object, name);
	if (!JSON_NODE_HOLDS_VALUE(node))
		return 0;
	return (gint)json_node_get_int(node);
}

static const gchar *
string_member(
	JsonObject  *object,
	const gchar *name
){
	JsonNode *node;

	if (object == NULL || !json_object_has_member(object, name))
		return NULL;
	node = json_object_get_member(object, name);
	if (!JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_STRING)
		return NULL;
	return json_node_get_string(node);
}

/* which box a gowl window object is, 0 for none: its pid first, then
 * its title */
static guint
window_box(
	LfBoxPlacerGowl *self,
	JsonObject      *window
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gint pid;

	pid = int_member(window, "pid");
	if (pid > 0) {
		g_hash_table_iter_init(&iter, self->pids);
		while (g_hash_table_iter_next(&iter, &key, &value)) {
			if (GPOINTER_TO_INT(value) == pid)
				return GPOINTER_TO_UINT(key);
		}
	}
	return lf_box_title_box(string_member(window, "title"));
}

static void
remember_window(
	LfBoxPlacerGowl *self,
	guint            box,
	gint64           id
){
	gint64 *stored;

	stored = g_new(gint64, 1);
	*stored = id;
	g_hash_table_replace(self->windows, GUINT_TO_POINTER(box), stored);
}

static gboolean
same_rect(
	const LfBoxRect *a,
	const LfBoxRect *b
){
	return a->x == b->x && a->y == b->y && a->width == b->width && a->height == b->height;
}

/* a window that moved: out of its slot (keep-placed puts it back once
 * per new geometry, so a window that cannot take its size is no loop) */
static void
window_changed(
	LfBoxPlacerGowl *self,
	JsonObject      *data
){
	JsonObject *window;
	JsonArray *changed;
	LfBoxRect now;
	Placed *placed;
	const gchar *mon;
	gint64 id;
	gboolean geometry;
	gboolean output_changed;
	guint i;

	window = json_object_has_member(data, "window") ? json_object_get_object_member(data, "window") : NULL;
	changed = json_object_has_member(data, "changed") ? json_object_get_array_member(data, "changed") : NULL;
	if (window == NULL || changed == NULL)
		return;
	geometry = FALSE;
	output_changed = FALSE;
	for (i = 0; i < json_array_get_length(changed); i++) {
		const gchar *what;

		what = json_array_get_string_element(changed, i);
		if (g_strcmp0(what, "geometry") == 0 || g_strcmp0(what, "floating") == 0)
			geometry = TRUE;
		else if (g_strcmp0(what, "monitor") == 0)
			output_changed = TRUE;
	}
	id = json_object_get_int_member(window, "id");
	placed = (Placed *)g_hash_table_lookup(self->placed, &id);
	if (placed == NULL || !self->keep_placed || (!geometry && !output_changed))
		return;
	/* a window that left its output (the same rectangle can still match:
	 * layout.apply moves it and then places it).  once per wrong output,
	 * so a move the compositor refuses is not a loop */
	mon = string_member(window, "monitor");
	if (output_changed && placed->output != NULL && mon != NULL &&
	    g_strcmp0(mon, placed->output) != 0) {
		if (placed->has_refused_output && g_strcmp0(mon, placed->refused_output) == 0)
			return;
		g_free(placed->refused_output);
		placed->refused_output = g_strdup(mon);
		placed->has_refused_output = TRUE;
		lf_box_placer_emit_changed(LF_BOX_PLACER(self));
		return;
	}
	if (!geometry)
		return;
	now.x = int_member(window, "x");
	now.y = int_member(window, "y");
	now.width = int_member(window, "width");
	now.height = int_member(window, "height");
	if (same_rect(&now, &placed->target))
		return;
	if (placed->has_refused && same_rect(&now, &placed->refused))
		return;
	placed->refused = now;
	placed->has_refused = TRUE;
	lf_box_placer_emit_changed(LF_BOX_PLACER(self));
}

static void
on_gowl_event(
	LfGowlClient *client,
	const gchar  *name,
	JsonObject   *data,
	gpointer      user_data
){
	LfBoxPlacerGowl *self;

	(void)client;
	self = LF_BOX_PLACER_GOWL(user_data);
	if (data == NULL)
		return;
	if (g_strcmp0(name, "window.added") == 0) {
		JsonObject *window;
		guint box;

		window = json_object_has_member(data, "window") ? json_object_get_object_member(data, "window") : NULL;
		box = window != NULL ? window_box(self, window) : 0;
		if (box > 0) {
			/* a box window opened (or opened again): line it up */
			remember_window(self, box, json_object_get_int_member(window, "id"));
			lf_box_placer_emit_changed(LF_BOX_PLACER(self));
		}
	} else if (g_strcmp0(name, "window.removed") == 0) {
		GHashTableIter iter;
		gpointer key;
		gpointer value;
		gint64 id;

		id = json_object_get_int_member(data, "id");
		g_hash_table_remove(self->placed, &id);
		g_hash_table_iter_init(&iter, self->windows);
		while (g_hash_table_iter_next(&iter, &key, &value)) {
			if (*(gint64 *)value == id) {
				g_hash_table_iter_remove(&iter);
				break;
			}
		}
	} else if (g_strcmp0(name, "window.changed") == 0) {
		window_changed(self, data);
	} else if (g_strcmp0(name, "window.focus") == 0) {
		JsonObject *window;

		window = json_object_has_member(data, "window") &&
		         JSON_NODE_HOLDS_OBJECT(json_object_get_member(data, "window"))
		         ? json_object_get_object_member(data, "window") : NULL;
		lf_box_placer_emit_focused(LF_BOX_PLACER(self), window != NULL ? window_box(self, window) : 0);
	} else if (g_str_has_prefix(name, "monitor.")) {
		lf_box_placer_emit_changed(LF_BOX_PLACER(self));
	}
}

LfBoxPlacerGowl *
lf_box_placer_gowl_new(
	LfGowlClient  *client,
	GError       **error
){
	static const gchar * const patterns[] = {
		"window.added", "window.removed", "window.changed", "window.focus",
		"monitor.added", "monitor.removed", "monitor.changed", NULL
	};
	g_autoptr(LfBoxPlacerGowl) self = NULL;

	g_return_val_if_fail(LF_IS_GOWL_CLIENT(client), NULL);

	if (!lf_gowl_client_connect(client, error))
		return NULL;
	self = (LfBoxPlacerGowl *)g_object_new(LF_TYPE_BOX_PLACER_GOWL, NULL);
	self->client = (LfGowlClient *)g_object_ref(client);
	self->event_id = g_signal_connect(client, "event", G_CALLBACK(on_gowl_event), self);
	if (!lf_gowl_client_subscribe(client, patterns, error))
		return NULL;
	return g_steal_pointer(&self);
}

void
lf_box_placer_gowl_set_tag(
	LfBoxPlacerGowl *self,
	guint            tag
){
	g_return_if_fail(LF_IS_BOX_PLACER_GOWL(self));
	self->tag = MIN(tag, 31u);
}

void
lf_box_placer_gowl_set_keep_placed(
	LfBoxPlacerGowl *self,
	gboolean         keep
){
	g_return_if_fail(LF_IS_BOX_PLACER_GOWL(self));
	self->keep_placed = keep;
}

gint64
lf_box_placer_gowl_get_window(
	LfBoxPlacerGowl *self,
	guint            box
){
	gint64 *id;

	g_return_val_if_fail(LF_IS_BOX_PLACER_GOWL(self), 0);
	id = (gint64 *)g_hash_table_lookup(self->windows, GUINT_TO_POINTER(box));
	return id != NULL ? *id : 0;
}

LfGowlClient *
lf_box_placer_gowl_get_client(LfBoxPlacerGowl *self)
{
	g_return_val_if_fail(LF_IS_BOX_PLACER_GOWL(self), NULL);
	return self->client;
}

static const gchar *
gowl_get_name(LfBoxPlacer *placer)
{
	(void)placer;
	return "gowl";
}

static GPtrArray *
gowl_list_outputs(
	LfBoxPlacer  *placer,
	GError      **error
){
	LfBoxPlacerGowl *self;
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	JsonArray *list;
	guint i;

	self = LF_BOX_PLACER_GOWL(placer);
	result = lf_gowl_client_call(self->client, "monitors.list", NULL, error);
	if (result == NULL)
		return NULL;
	if (!JSON_NODE_HOLDS_ARRAY(result)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gowl monitors.list: not a list");
		return NULL;
	}
	list = json_node_get_array(result);
	outputs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_output_free);
	for (i = 0; i < json_array_get_length(list); i++) {
		JsonObject *monitor;
		JsonObject *area;
		LfBoxOutput *output;
		const gchar *name;

		monitor = json_array_get_object_element(list, i);
		name = string_member(monitor, "name");
		if (monitor == NULL || name == NULL)
			continue;
		if (json_object_has_member(monitor, "enabled") && !json_object_get_boolean_member(monitor, "enabled"))
			continue;
		/* the usable area (less the bars), else the whole output */
		area = json_object_has_member(monitor, "area") ? json_object_get_object_member(monitor, "area") : monitor;
		output = lf_box_output_new(name, int_member(area, "x"), int_member(area, "y"),
		                           int_member(area, "width"), int_member(area, "height"));
		output->focused = json_object_has_member(monitor, "focused") &&
		                  json_object_get_boolean_member(monitor, "focused");
		if (output->area.width <= 0 || output->area.height <= 0) {
			lf_box_output_free(output);
			continue;
		}
		g_ptr_array_add(outputs, output);
	}
	return g_steal_pointer(&outputs);
}

/* the active tags of each output, by name */
static GHashTable *
active_tags(
	LfBoxPlacerGowl  *self,
	GError          **error
){
	g_autoptr(JsonNode) result = NULL;
	GHashTable *tags;
	JsonArray *list;
	guint i;

	result = lf_gowl_client_call(self->client, "monitors.list", NULL, error);
	if (result == NULL || !JSON_NODE_HOLDS_ARRAY(result))
		return NULL;
	tags = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	list = json_node_get_array(result);
	for (i = 0; i < json_array_get_length(list); i++) {
		JsonObject *monitor;

		monitor = json_array_get_object_element(list, i);
		if (string_member(monitor, "name") != NULL)
			g_hash_table_replace(tags, g_strdup(string_member(monitor, "name")),
			                     GINT_TO_POINTER(int_member(monitor, "tags")));
	}
	return tags;
}

/* window.set_geometry floats and resizes.  It does not choose an
 * output, which is the point: layout.apply's second pass does, by the
 * first output that contains the box center, and a disabled output
 * still counts. */
static gboolean
gowl_set_geometry(
	LfBoxPlacerGowl *self,
	gint64            id,
	const LfBoxRect  *frame,
	GError          **error
){
	g_autoptr(JsonObject) params = NULL;
	g_autoptr(JsonNode) result = NULL;

	params = json_object_new();
	json_object_set_int_member(params, "id", id);
	json_object_set_int_member(params, "x", frame->x);
	json_object_set_int_member(params, "y", frame->y);
	json_object_set_int_member(params, "width", frame->width);
	json_object_set_int_member(params, "height", frame->height);
	json_object_set_string_member(params, "relative_to", "layout");
	result = lf_gowl_client_call(self->client, "window.set_geometry", params, error);
	return result != NULL;
}

/* names the output.  tags 0 lets gowl use whatever that output shows,
 * so the window arrives on the visible view. */
static gboolean
gowl_send_to_output(
	LfBoxPlacerGowl *self,
	gint64            id,
	const gchar      *output,
	gint              tags,
	GError          **error
){
	g_autoptr(JsonObject) params = NULL;
	g_autoptr(JsonNode) result = NULL;

	params = json_object_new();
	json_object_set_int_member(params, "id", id);
	json_object_set_string_member(params, "monitor", output);
	if (tags != 0)
		json_object_set_int_member(params, "tags", tags);
	result = lf_gowl_client_call(self->client, "window.send_to_monitor", params, error);
	return result != NULL;
}

static gboolean
gowl_place(
	LfBoxPlacer  *placer,
	GPtrArray    *placements,
	GError      **error
){
	LfBoxPlacerGowl *self;
	g_autoptr(JsonNode) listed = NULL;
	g_autoptr(GHashTable) tags = NULL;
	g_autoptr(GHashTable) found = NULL;
	JsonArray *windows;
	guint i;

	self = LF_BOX_PLACER_GOWL(placer);

	/* --- the boxes' pids, then their windows as gowl lists them now --- */
	g_hash_table_remove_all(self->pids);
	for (i = 0; i < placements->len; i++) {
		const LfBoxPlacement *placement;

		placement = (const LfBoxPlacement *)g_ptr_array_index(placements, i);
		if (placement->pid > 0)
			g_hash_table_replace(self->pids, GUINT_TO_POINTER(placement->box),
			                     GINT_TO_POINTER((gint)placement->pid));
	}
	listed = lf_gowl_client_call(self->client, "windows.list", NULL, error);
	if (listed == NULL)
		return FALSE;
	if (!JSON_NODE_HOLDS_ARRAY(listed)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gowl windows.list: not a list");
		return FALSE;
	}
	found = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, (GDestroyNotify)json_object_unref);
	g_hash_table_remove_all(self->windows);
	windows = json_node_get_array(listed);
	for (i = 0; i < json_array_get_length(windows); i++) {
		JsonObject *window;
		guint box;

		window = json_array_get_object_element(windows, i);
		box = window != NULL ? window_box(self, window) : 0;
		/* the first window of a box is its game window (a dialog
		 * would list its parent) */
		if (box == 0 || g_hash_table_contains(found, GUINT_TO_POINTER(box)) ||
		    (json_object_has_member(window, "parent") &&
		     !json_node_is_null(json_object_get_member(window, "parent"))))
			continue;
		g_hash_table_replace(found, GUINT_TO_POINTER(box), json_object_ref(window));
		remember_window(self, box, json_object_get_int_member(window, "id"));
	}

	/* --- each window on its slot's output, then at the slot's rectangle.
	 * a window already there is not sent across.  send_to_monitor carries
	 * the tags, so a window that was on the wrong output is not left on
	 * that output's view. --- */
	tags = self->tag == 0 ? active_tags(self, NULL) : NULL;
	for (i = 0; i < placements->len; i++) {
		const LfBoxPlacement *placement;
		g_autoptr(JsonObject) tag_params = NULL;
		g_autoptr(JsonNode) tagged = NULL;
		g_autoptr(GError) local = NULL;
		JsonObject *window;
		Placed *placed;
		const gchar *on;
		gint64 *key;
		gint64 id;
		gint wanted;
		gboolean sent;

		placement = (const LfBoxPlacement *)g_ptr_array_index(placements, i);
		window = (JsonObject *)g_hash_table_lookup(found, GUINT_TO_POINTER(placement->box));
		if (window == NULL)
			continue;
		id = json_object_get_int_member(window, "id");
		wanted = self->tag > 0 ? (gint)(1u << (self->tag - 1))
		         : tags != NULL && placement->slot.output != NULL
		           ? GPOINTER_TO_INT(g_hash_table_lookup(tags, placement->slot.output)) : 0;
		on = string_member(window, "monitor");
		sent = FALSE;
		if (placement->slot.output != NULL && g_strcmp0(on, placement->slot.output) != 0) {
			if (!gowl_send_to_output(self, id, placement->slot.output, wanted, error))
				return FALSE;
			sent = TRUE;
		}
		if (!gowl_set_geometry(self, id, &placement->slot.frame, error))
			return FALSE;

		placed = (Placed *)g_hash_table_lookup(self->placed, &id);
		/* what a window refused is remembered while its target stays */
		if (placed == NULL || !same_rect(&placed->target, &placement->slot.frame) ||
		    g_strcmp0(placed->output, placement->slot.output) != 0) {
			key = g_new(gint64, 1);
			*key = id;
			placed = g_new0(Placed, 1);
			placed->target = placement->slot.frame;
			placed->output = g_strdup(placement->slot.output);
			g_hash_table_replace(self->placed, key, placed);
		}

		if (sent || wanted == 0 || int_member(window, "tags") == wanted)
			continue;
		tag_params = json_object_new();
		json_object_set_int_member(tag_params, "id", id);
		json_object_set_int_member(tag_params, "tags", wanted);
		tagged = lf_gowl_client_call(self->client, "window.set_tags", tag_params, &local);
		if (tagged == NULL)
			g_message("multibox: box %u's tags: %s", placement->box, local->message);
	}
	return TRUE;
}

static gboolean
gowl_focus(
	LfBoxPlacer  *placer,
	guint         box,
	GPid          pid,
	GError      **error
){
	LfBoxPlacerGowl *self;
	g_autoptr(JsonObject) params = NULL;
	g_autoptr(JsonNode) result = NULL;
	gint64 id;

	self = LF_BOX_PLACER_GOWL(placer);
	if (pid > 0)
		g_hash_table_replace(self->pids, GUINT_TO_POINTER(box), GINT_TO_POINTER((gint)pid));
	id = lf_box_placer_gowl_get_window(self, box);
	if (id == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "box %u has no window open", box);
		return FALSE;
	}
	params = json_object_new();
	json_object_set_int_member(params, "id", id);
	result = lf_gowl_client_call(self->client, "window.focus", params, error);
	return result != NULL;
}

/* gowl's spawn: floating at the slot from the first frame, on the
 * slot's output and (with multibox.tag) on its tag; the caller's
 * environment and directory, since gowl starts it with its own, except
 * the display variables and the runtime directory: the window opens on
 * the compositor that starts it, never on another one.
 *
 * argv[0] of "/proc/self/exe" is rewritten first.  gowl execs that
 * string in the compositor process, and under cmacs --gowl the
 * compositor is emacs, so the literal path opened an emacs frame. */
static gboolean
gowl_spawn(
	LfBoxPlacer          *placer,
	const gchar * const  *argv,
	const LfBoxSlot      *slot,
	GPid                 *pid,
	GError              **error
){
	LfBoxPlacerGowl *self;
	g_autoptr(JsonObject) params = NULL;
	g_autoptr(JsonNode) result = NULL;
	g_auto(GStrv) environ_copy = NULL;
	g_autofree gchar *cwd = NULL;
	g_autofree gchar *resolved = NULL;
	JsonArray *list;
	JsonObject *env;
	guint i;

	self = LF_BOX_PLACER_GOWL(placer);
	params = json_object_new();
	list = json_array_new();
	if (argv[0] != NULL && strcmp(argv[0], "/proc/self/exe") == 0)
		resolved = lf_box_launch_program(NULL);
	for (i = 0; argv[i] != NULL; i++)
		json_array_add_string_element(list, (i == 0 && resolved != NULL) ? resolved : argv[i]);
	json_object_set_array_member(params, "argv", list);
	cwd = g_get_current_dir();
	json_object_set_string_member(params, "cwd", cwd);
	env = json_object_new();
	environ_copy = g_get_environ();
	for (i = 0; environ_copy[i] != NULL; i++) {
		g_auto(GStrv) pair = g_strsplit(environ_copy[i], "=", 2);

		if (pair[0] == NULL || pair[1] == NULL || !g_utf8_validate(pair[1], -1, NULL) ||
		    g_strcmp0(pair[0], "WAYLAND_DISPLAY") == 0 || g_strcmp0(pair[0], "WAYLAND_SOCKET") == 0 ||
		    g_strcmp0(pair[0], "DISPLAY") == 0 || g_strcmp0(pair[0], "XDG_RUNTIME_DIR") == 0)
			continue;
		json_object_set_string_member(env, pair[0], pair[1]);
	}
	json_object_set_object_member(params, "env", env);
	if (slot->output != NULL)
		json_object_set_string_member(params, "monitor", slot->output);
	if (self->tag > 0)
		json_object_set_int_member(params, "tag", self->tag);
	json_object_set_boolean_member(params, "floating", TRUE);
	json_object_set_int_member(params, "x", slot->frame.x);
	json_object_set_int_member(params, "y", slot->frame.y);
	json_object_set_int_member(params, "width", slot->frame.width);
	json_object_set_int_member(params, "height", slot->frame.height);
	json_object_set_string_member(params, "relative_to", "layout");
	result = lf_gowl_client_call(self->client, "spawn", params, error);
	if (result == NULL)
		return FALSE;
	if (!JSON_NODE_HOLDS_OBJECT(result) || int_member(json_node_get_object(result), "pid") <= 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gowl spawn: no pid");
		return FALSE;
	}
	*pid = (GPid)int_member(json_node_get_object(result), "pid");
	return TRUE;
}

static gboolean
gowl_positions_windows(LfBoxPlacer *placer)
{
	(void)placer;
	return TRUE;
}

static void
lf_box_placer_gowl_iface_init(LfBoxPlacerInterface *iface)
{
	iface->get_name = gowl_get_name;
	iface->list_outputs = gowl_list_outputs;
	iface->place = gowl_place;
	iface->focus = gowl_focus;
	iface->get_positions_windows = gowl_positions_windows;
	iface->spawn = gowl_spawn;
}

/* ------------------------------------------------------------------ */
/* sway                                                               */

struct _LfBoxPlacerSway {
	GObject  parent_instance;
	gchar   *program;
};

static void lf_box_placer_sway_iface_init(LfBoxPlacerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfBoxPlacerSway, lf_box_placer_sway, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_BOX_PLACER, lf_box_placer_sway_iface_init))

static void
lf_box_placer_sway_finalize(GObject *object)
{
	g_free(LF_BOX_PLACER_SWAY(object)->program);
	G_OBJECT_CLASS(lf_box_placer_sway_parent_class)->finalize(object);
}

static void
lf_box_placer_sway_class_init(LfBoxPlacerSwayClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_box_placer_sway_finalize;
}

static void
lf_box_placer_sway_init(LfBoxPlacerSway *self)
{
	(void)self;
}

LfBoxPlacerSway *
lf_box_placer_sway_new(const gchar *program)
{
	LfBoxPlacerSway *self;

	self = (LfBoxPlacerSway *)g_object_new(LF_TYPE_BOX_PLACER_SWAY, NULL);
	self->program = g_strdup(program != NULL ? program : "swaymsg");
	return self;
}

/* runs swaymsg with @args; its standard output on success */
static gchar *
run_swaymsg(
	LfBoxPlacerSway     *self,
	const gchar * const *args,
	GError             **error
){
	g_autoptr(GPtrArray) argv = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autoptr(GError) local = NULL;
	gint status;
	guint i;

	argv = g_ptr_array_new();
	g_ptr_array_add(argv, self->program);
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)args[i]);
	g_ptr_array_add(argv, NULL);
	if (!g_spawn_sync(NULL, (gchar **)argv->pdata, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL,
	                  &out, &err, &status, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->program, local->message);
		return NULL;
	}
	if (!g_spawn_check_wait_status(status, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: %s", self->program,
		            err != NULL && *err != '\0' ? g_strstrip(err) : "failed");
		return NULL;
	}
	return g_steal_pointer(&out);
}

static const gchar *
sway_get_name(LfBoxPlacer *placer)
{
	(void)placer;
	return "sway";
}

static GPtrArray *
sway_list_outputs(
	LfBoxPlacer  *placer,
	GError      **error
){
	static const gchar * const args[] = { "-t", "get_outputs", "-r", NULL };
	g_autofree gchar *text = NULL;
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(GError) local = NULL;
	JsonNode *root;
	JsonArray *list;
	guint i;

	text = run_swaymsg(LF_BOX_PLACER_SWAY(placer), args, error);
	if (text == NULL)
		return NULL;
	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, text, -1, &local) ||
	    (root = json_parser_get_root(parser)) == NULL || !JSON_NODE_HOLDS_ARRAY(root)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "swaymsg get_outputs: %s",
		            local != NULL ? local->message : "not a list");
		return NULL;
	}
	list = json_node_get_array(root);
	outputs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_output_free);
	for (i = 0; i < json_array_get_length(list); i++) {
		JsonObject *output;
		JsonObject *rect;
		LfBoxOutput *record;

		output = json_array_get_object_element(list, i);
		if (output == NULL || string_member(output, "name") == NULL ||
		    (json_object_has_member(output, "active") && !json_object_get_boolean_member(output, "active")) ||
		    !json_object_has_member(output, "rect"))
			continue;
		rect = json_object_get_object_member(output, "rect");
		record = lf_box_output_new(string_member(output, "name"), int_member(rect, "x"),
		                           int_member(rect, "y"), int_member(rect, "width"),
		                           int_member(rect, "height"));
		record->focused = json_object_has_member(output, "focused") &&
		                  json_object_get_boolean_member(output, "focused");
		if (record->area.width > 0 && record->area.height > 0)
			g_ptr_array_add(outputs, record);
		else
			lf_box_output_free(record);
	}
	return g_steal_pointer(&outputs);
}

/* the criteria naming one box's window */
static gchar *
sway_criteria(
	guint box,
	GPid  pid
){
	if (pid > 0)
		return g_strdup_printf("[pid=%d]", (gint)pid);
	return g_strdup_printf("[title=\"^%s%u \"]", LF_BOX_TITLE_PREFIX, box);
}

gchar *
lf_box_placer_sway_build_command(GPtrArray *placements)
{
	GString *command;
	guint i;

	g_return_val_if_fail(placements != NULL, NULL);

	command = g_string_new(NULL);
	for (i = 0; i < placements->len; i++) {
		const LfBoxPlacement *placement;
		g_autofree gchar *criteria = NULL;

		placement = (const LfBoxPlacement *)g_ptr_array_index(placements, i);
		criteria = sway_criteria(placement->box, placement->pid);
		if (command->len > 0)
			g_string_append(command, "; ");
		g_string_append_printf(command,
		                       "%s floating enable, move absolute position %d %d, resize set %d %d",
		                       criteria, placement->slot.frame.x, placement->slot.frame.y,
		                       placement->slot.frame.width, placement->slot.frame.height);
	}
	return g_string_free(command, FALSE);
}

static gboolean
sway_place(
	LfBoxPlacer  *placer,
	GPtrArray    *placements,
	GError      **error
){
	g_autofree gchar *command = NULL;
	g_autofree gchar *out = NULL;
	const gchar *args[2];

	if (placements->len == 0)
		return TRUE;
	command = lf_box_placer_sway_build_command(placements);
	args[0] = command;
	args[1] = NULL;
	/* a window that is not open yet makes its part fail; the others move */
	out = run_swaymsg(LF_BOX_PLACER_SWAY(placer), args, error);
	return out != NULL;
}

static gboolean
sway_focus(
	LfBoxPlacer  *placer,
	guint         box,
	GPid          pid,
	GError      **error
){
	g_autofree gchar *criteria = NULL;
	g_autofree gchar *command = NULL;
	g_autofree gchar *out = NULL;
	const gchar *args[2];

	criteria = sway_criteria(box, pid);
	command = g_strdup_printf("%s focus", criteria);
	args[0] = command;
	args[1] = NULL;
	out = run_swaymsg(LF_BOX_PLACER_SWAY(placer), args, error);
	return out != NULL;
}

static void
lf_box_placer_sway_iface_init(LfBoxPlacerInterface *iface)
{
	iface->get_name = sway_get_name;
	iface->list_outputs = sway_list_outputs;
	iface->place = sway_place;
	iface->focus = sway_focus;
	iface->get_positions_windows = gowl_positions_windows;
}

/* ------------------------------------------------------------------ */
/* none                                                               */

struct _LfBoxPlacerNone {
	GObject    parent_instance;
	GPtrArray *outputs;
};

static void lf_box_placer_none_iface_init(LfBoxPlacerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfBoxPlacerNone, lf_box_placer_none, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_BOX_PLACER, lf_box_placer_none_iface_init))

static void
lf_box_placer_none_finalize(GObject *object)
{
	g_ptr_array_unref(LF_BOX_PLACER_NONE(object)->outputs);
	G_OBJECT_CLASS(lf_box_placer_none_parent_class)->finalize(object);
}

static void
lf_box_placer_none_class_init(LfBoxPlacerNoneClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_box_placer_none_finalize;
}

static void
lf_box_placer_none_init(LfBoxPlacerNone *self)
{
	self->outputs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_output_free);
}

LfBoxPlacerNone *
lf_box_placer_none_new(GPtrArray *outputs)
{
	LfBoxPlacerNone *self;
	guint i;

	g_return_val_if_fail(outputs != NULL, NULL);

	self = (LfBoxPlacerNone *)g_object_new(LF_TYPE_BOX_PLACER_NONE, NULL);
	for (i = 0; i < outputs->len; i++) {
		LfBoxOutput *copy;

		copy = lf_box_output_copy((const LfBoxOutput *)g_ptr_array_index(outputs, i));
		copy->focused = i == 0;
		g_ptr_array_add(self->outputs, copy);
	}
	return self;
}

GPtrArray *
lf_box_parse_screen(
	const gchar  *screen,
	GError      **error
){
	g_autoptr(GPtrArray) outputs = NULL;
	g_auto(GStrv) parts = NULL;
	gint x;
	guint i;

	outputs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_output_free);
	if (screen == NULL || *screen == '\0')
		screen = "1920x1080";
	parts = g_strsplit(screen, ",", -1);
	x = 0;
	for (i = 0; parts[i] != NULL; i++) {
		g_auto(GStrv) size = NULL;
		g_autofree gchar *name = NULL;
		gint64 width;
		gint64 height;

		size = g_strsplit(g_strstrip(parts[i]), "x", -1);
		if (g_strv_length(size) != 2 ||
		    !g_ascii_string_to_signed(size[0], 10, 320, 16384, &width, NULL) ||
		    !g_ascii_string_to_signed(size[1], 10, 200, 16384, &height, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "multibox.screen: '%s' is not WIDTHxHEIGHT (320x200 .. 16384x16384)", parts[i]);
			return NULL;
		}
		name = g_strdup_printf("screen-%u", i + 1);
		g_ptr_array_add(outputs, lf_box_output_new(name, x, 0, (gint)width, (gint)height));
		x += (gint)width;
	}
	if (outputs->len == 0 || outputs->len > LF_BOX_LAYOUT_MAX_OUTPUTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "multibox.screen: 1 .. %d screens", LF_BOX_LAYOUT_MAX_OUTPUTS);
		return NULL;
	}
	((LfBoxOutput *)g_ptr_array_index(outputs, 0))->focused = TRUE;
	return g_steal_pointer(&outputs);
}

static const gchar *
none_get_name(LfBoxPlacer *placer)
{
	(void)placer;
	return "none";
}

static GPtrArray *
none_list_outputs(
	LfBoxPlacer  *placer,
	GError      **error
){
	LfBoxPlacerNone *self;
	GPtrArray *copy;
	guint i;

	(void)error;
	self = LF_BOX_PLACER_NONE(placer);
	copy = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_output_free);
	for (i = 0; i < self->outputs->len; i++)
		g_ptr_array_add(copy, lf_box_output_copy((const LfBoxOutput *)g_ptr_array_index(self->outputs, i)));
	return copy;
}

static gboolean
none_place(
	LfBoxPlacer  *placer,
	GPtrArray    *placements,
	GError      **error
){
	/* the clients size themselves (lf_box_placer_get_positions_windows()) */
	(void)placer;
	(void)placements;
	(void)error;
	return TRUE;
}

static gboolean
none_focus(
	LfBoxPlacer  *placer,
	guint         box,
	GPid          pid,
	GError      **error
){
	(void)placer;
	(void)pid;
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	            "no compositor protocol: box %u asks for the focus itself", box);
	return FALSE;
}

static gboolean
none_positions_windows(LfBoxPlacer *placer)
{
	(void)placer;
	return FALSE;
}

static void
lf_box_placer_none_iface_init(LfBoxPlacerInterface *iface)
{
	iface->get_name = none_get_name;
	iface->list_outputs = none_list_outputs;
	iface->place = none_place;
	iface->focus = none_focus;
	iface->get_positions_windows = none_positions_windows;
}

/* ------------------------------------------------------------------ */
/* Detection                                                          */

LfBoxPlacer *
lf_box_placer_detect(
	const gchar  *mode,
	const gchar  *screen,
	GError      **error
){
	g_autoptr(GPtrArray) outputs = NULL;
	gboolean any;

	if (mode == NULL || *mode == '\0')
		mode = "auto";
	any = g_strcmp0(mode, "auto") == 0;
	if (!any && g_strcmp0(mode, "gowl") != 0 && g_strcmp0(mode, "sway") != 0 &&
	    g_strcmp0(mode, "none") != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "multibox.placement: '%s' is not auto, gowl, sway or none", mode);
		return NULL;
	}

	/* --- gowl: its socket answers --- */
	if (any || g_strcmp0(mode, "gowl") == 0) {
		g_autoptr(LfGowlClient) client = NULL;
		g_autoptr(GError) local = NULL;
		LfBoxPlacerGowl *gowl;

		client = lf_gowl_client_new(NULL);
		gowl = g_file_test(lf_gowl_client_get_socket_path(client), G_FILE_TEST_EXISTS)
		       ? lf_box_placer_gowl_new(client, &local) : NULL;
		if (gowl != NULL)
			return LF_BOX_PLACER(gowl);
		if (!any) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "multibox.placement gowl: %s",
			            local != NULL ? local->message : "no gowl socket");
			return NULL;
		}
	}

	/* --- sway: $SWAYSOCK and swaymsg --- */
	if (any || g_strcmp0(mode, "sway") == 0) {
		g_autofree gchar *program = NULL;

		program = g_find_program_in_path("swaymsg");
		if (program != NULL && g_getenv("SWAYSOCK") != NULL)
			return LF_BOX_PLACER(lf_box_placer_sway_new(program));
		if (!any) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_IO,
			                    "multibox.placement sway: no $SWAYSOCK or swaymsg");
			return NULL;
		}
	}

	/* --- none: the configured screen --- */
	outputs = lf_box_parse_screen(screen, error);
	if (outputs == NULL)
		return NULL;
	return LF_BOX_PLACER(lf_box_placer_none_new(outputs));
}
