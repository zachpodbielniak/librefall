/*
 * lf-ui-manager.c - owner of the UI frame tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Owns every LfUiFrame, the active skin and the UI event table; runs
 * the frame loop (update, layout, draw in strata/level/creation order)
 * and routes pointer and key input to the topmost enabled frame.  It
 * also turns the engine's world-ready and space-changed hooks into the
 * PLAYER_ENTERING_WORLD and SPACE_CHANGED UI events.  See
 * docs/ui/frames.org and docs/ui/events.org.
 */

#include "librefall.h"
#include "ui/lf-ui-theme-private.h"
#include "ui/lf-ui-private.h"
#include "hooks/lf-hook-event-private.h"

#include <math.h>
#include <string.h>

/* pointer travel (virtual units) that turns a press into a drag */
#define LF_UI_DRAG_THRESHOLD (3.0f)

/* the classic canvas used without a skin */
#define LF_UI_DEFAULT_CANVAS_WIDTH  (320.0f)
#define LF_UI_DEFAULT_CANVAS_HEIGHT (200.0f)

struct _LfUiManager {
	GObject      parent_instance;

	LfConfig    *config;        /* owned */
	LfHookBus   *hooks;         /* owned */
	LfUiSkin    *skin;          /* owned, nullable */
	LfUiFrame   *root;          /* also in @frames */
	GPtrArray   *frames;        /* owned references, creation order */
	GHashTable  *names;         /* name -> frame (borrowed) */
	GHashTable  *events;        /* event -> GPtrArray of frames (borrowed) */
	guint64      next_serial;

	gfloat       canvas_width;
	gfloat       canvas_height;
	gfloat       canvas_scale;

	LfUiFrame   *hover;         /* borrowed */
	LfUiFrame   *pressed;       /* borrowed */
	gint         pressed_button;
	gfloat       press_x;
	gfloat       press_y;
	gboolean     dragging;
	LfUiFrame   *focus;         /* borrowed */

	guint        world_ready_id;
	guint        space_changed_id;

	/* M14 (U14.5): the live skin switch */
	LfAssets    *assets;        /* owned, nullable: what lf_ui_manager_load_skin() loaded from */
	gint         screen_width;  /* of the last layout, 0 before one */
	gint         screen_height;
	guint        skin_switches; /* lf_ui_manager_get_skin_switch_count() */
};

enum {
	SIGNAL_SKIN_CHANGED,
	SIGNAL_LAID_OUT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfUiManager, lf_ui_manager, G_TYPE_OBJECT)

/* widget type names known to lf_ui_manager_create_frame() */
typedef struct {
	const gchar *name;
	GType      (*get_type)(void);
} LfUiWidgetType;

static const LfUiWidgetType widget_types[] = {
	{ "Frame", lf_ui_frame_get_type },
	{ "Texture", lf_ui_texture_get_type },
	{ "FontString", lf_ui_font_string_get_type },
	{ "Button", lf_ui_button_get_type },
	/* M8 automap lane (applied by the M6 contract): the map views */
	{ "AutomapView", lf_ui_automap_view_get_type },
	/* M10 (U10.1): the map sheets */
	{ "MapView", lf_ui_map_view_get_type },
	{ "HeldMapView", lf_ui_held_map_view_get_type },
	/* M21 (U21.3): the item tooltip overlay */
	{ "ItemTooltip", lf_ui_item_tooltip_frame_get_type }
};

/* --- argument bags --- */

LfHookEvent *
lf_ui_args_new(void)
{
	return lf_hook_event_new(LF_HOOK_UI_EVENT);
}

/* copies each stored GValue by its type (see lf_hook_event_peek_field) */
void
lf_ui_args_copy_fields(
	LfHookEvent *to,
	LfHookEvent *from
){
	g_auto(GStrv) fields = NULL;
	guint i;

	fields = lf_hook_event_list_fields(from);
	for (i = 0; fields[i] != NULL; i++) {
		const GValue *value;

		value = lf_hook_event_peek_field(from, fields[i]);
		if (value == NULL)
			continue;
		if (G_VALUE_HOLDS_STRING(value))
			lf_hook_event_set_string(to, fields[i], g_value_get_string(value));
		else if (G_VALUE_HOLDS_INT64(value))
			lf_hook_event_set_int(to, fields[i], g_value_get_int64(value));
		else if (G_VALUE_HOLDS_DOUBLE(value))
			lf_hook_event_set_double(to, fields[i], g_value_get_double(value));
		else if (G_VALUE_HOLDS_BOOLEAN(value))
			lf_hook_event_set_boolean(to, fields[i], g_value_get_boolean(value));
		else if (G_VALUE_HOLDS_OBJECT(value))
			lf_hook_event_set_object(to, fields[i], g_value_get_object(value));
	}
}

/* --- hooks into UI events --- */

static gboolean
on_world_ready(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_ui_manager_fire_event(LF_UI_MANAGER(user_data), "PLAYER_ENTERING_WORLD", event);
	return FALSE;
}

static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_ui_manager_fire_event(LF_UI_MANAGER(user_data), "SPACE_CHANGED", event);
	return FALSE;
}

/* --- ui.scale follows the configuration --- */

static void
apply_scale(LfUiManager *self)
{
	gint scale;

	if (self->skin == NULL)
		return;
	scale = 0;
	g_object_get(self->config, "ui-scale", &scale, NULL);
	if (LF_IS_UI_SKIN_CLASSIC(self->skin))
		lf_ui_skin_classic_set_scale(LF_UI_SKIN_CLASSIC(self->skin), scale);
	else if (LF_IS_UI_SKIN_MODERN(self->skin))
		lf_ui_skin_modern_set_scale(LF_UI_SKIN_MODERN(self->skin), scale);
	else if (LF_IS_UI_SKIN_PLUS(self->skin))
		lf_ui_skin_plus_set_scale(LF_UI_SKIN_PLUS(self->skin), scale);
}

static void
on_scale_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	(void)pspec;
	apply_scale(LF_UI_MANAGER(user_data));
}

/* ui.theme: the skins and the HUD read one process-wide palette */
static void
apply_theme(LfUiManager *self)
{
	LfUiTheme theme;

	theme = LF_UI_THEME_ELLESMERE;
	if (self->config != NULL)
		g_object_get(self->config, "ui-theme", &theme, NULL);
	lf_ui_theme_set_active(theme);
}

static void
on_theme_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	(void)pspec;
	apply_theme(LF_UI_MANAGER(user_data));
}

/* --- M14 (U14.5): ui.skin follows the configuration at run time --- */

static void
on_skin_kind_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfUiManager *self;
	g_autoptr(GError) error = NULL;
	LfUiSkinKind kind;

	(void)pspec;
	self = LF_UI_MANAGER(user_data);
	/* before the window loaded a skin the first load picks it up */
	if (self->assets == NULL)
		return;
	kind = LF_UI_SKIN_KIND_CLASSIC;
	g_object_get(config, "ui-skin", &kind, NULL);
	if (!lf_ui_manager_switch_skin(self, kind, &error))
		g_warning("UI skin '%s' could not be switched to (%s); keeping the current skin",
		          lf_enum_to_nick(LF_TYPE_UI_SKIN_KIND, (gint)kind),
		          error != NULL ? error->message : "unknown error");
}

/* --- GObject --- */

static void
lf_ui_manager_dispose(GObject *object)
{
	LfUiManager *self;
	guint i;

	self = LF_UI_MANAGER(object);
	if (self->hooks != NULL) {
		if (self->world_ready_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->world_ready_id);
		if (self->space_changed_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->space_changed_id);
		self->world_ready_id = 0;
		self->space_changed_id = 0;
	}

	/* every frame forgets the manager, children before parents */
	if (self->frames != NULL) {
		for (i = self->frames->len; i > 0; i--)
			lf_ui_frame_detach((LfUiFrame *)g_ptr_array_index(self->frames, i - 1));
		g_ptr_array_set_size(self->frames, 0);
	}
	self->root = NULL;
	self->hover = NULL;
	self->pressed = NULL;
	self->focus = NULL;
	if (self->names != NULL)
		g_hash_table_remove_all(self->names);
	if (self->events != NULL)
		g_hash_table_remove_all(self->events);

	g_clear_object(&self->skin);
	g_clear_object(&self->assets);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_ui_manager_parent_class)->dispose(object);
}

static void
lf_ui_manager_finalize(GObject *object)
{
	LfUiManager *self;

	self = LF_UI_MANAGER(object);
	g_ptr_array_unref(self->frames);
	g_hash_table_unref(self->names);
	g_hash_table_unref(self->events);

	G_OBJECT_CLASS(lf_ui_manager_parent_class)->finalize(object);
}

static void
lf_ui_manager_class_init(LfUiManagerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_ui_manager_dispose;
	object_class->finalize = lf_ui_manager_finalize;

	/* LfUiManager::skin-changed (documented in lf-ui-manager.h) */
	signals[SIGNAL_SKIN_CHANGED] = g_signal_new("skin-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_UI_SKIN);
	/* LfUiManager::laid-out (documented in lf-ui-manager.h) */
	signals[SIGNAL_LAID_OUT] = g_signal_new("laid-out",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 0);
}

static void
lf_ui_manager_init(LfUiManager *self)
{
	self->frames = g_ptr_array_new_with_free_func(g_object_unref);
	self->names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->events = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)g_ptr_array_unref);
	self->canvas_width = LF_UI_DEFAULT_CANVAS_WIDTH;
	self->canvas_height = LF_UI_DEFAULT_CANVAS_HEIGHT;
	self->canvas_scale = 1.0f;
	self->next_serial = 1;
}

/*
 * lf_ui_manager_new:
 * Creates the root frame (UIParent, background stratum, level 0) and
 * connects the hooks that become UI events.
 */
LfUiManager *
lf_ui_manager_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfUiManager *self;
	LfUiFrame *root;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfUiManager *)g_object_new(LF_TYPE_UI_MANAGER, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);

	root = (LfUiFrame *)g_object_new(LF_TYPE_UI_FRAME, NULL);
	lf_ui_frame_attach(root, self, LF_UI_ROOT_NAME, "Frame", NULL, 0);
	lf_ui_frame_set_strata(root, LF_UI_STRATA_BACKGROUND);
	lf_ui_frame_set_level(root, 0);
	g_ptr_array_add(self->frames, root);
	g_hash_table_insert(self->names, g_strdup(LF_UI_ROOT_NAME), root);
	self->root = root;
	lf_ui_manager_layout(self, (gint)LF_UI_DEFAULT_CANVAS_WIDTH,
	                     (gint)LF_UI_DEFAULT_CANVAS_HEIGHT);

	self->world_ready_id = lf_hook_bus_connect(hooks, LF_HOOK_WORLD_READY,
		on_world_ready, self, NULL, 0);
	self->space_changed_id = lf_hook_bus_connect(hooks, LF_HOOK_SPACE_CHANGED,
		on_space_changed, self, NULL, 0);
	g_signal_connect_object(config, "notify::ui-scale",
		G_CALLBACK(on_scale_changed), self, 0);
	g_signal_connect_object(config, "notify::ui-theme",
		G_CALLBACK(on_theme_changed), self, 0);
	apply_theme(self);
	/* M14 (U14.5): the live skin switch */
	g_signal_connect_object(config, "notify::ui-skin",
		G_CALLBACK(on_skin_kind_changed), self, 0);
	return self;
}

LfUiFrame *
lf_ui_manager_get_root(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	return self->root;
}

LfConfig *
lf_ui_manager_get_config(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	return self->config;
}

LfHookBus *
lf_ui_manager_get_hooks(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	return self->hooks;
}

void
lf_ui_manager_set_skin(
	LfUiManager *self,
	LfUiSkin    *skin
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));
	g_return_if_fail(skin == NULL || LF_IS_UI_SKIN(skin));

	if (self->skin == skin)
		return;
	/* M14 (U14.5): replacing a skin is a switch: every frame stays, the
	 * layout follows the new canvas, windows rebuild their contents */
	if (self->skin != NULL && skin != NULL) {
		g_autoptr(LfHookEvent) args = NULL;
		const gchar *nick;

		g_set_object(&self->skin, skin);
		apply_scale(self);
		self->skin_switches++;
		if (self->screen_width > 0 && self->screen_height > 0)
			lf_ui_manager_layout(self, self->screen_width, self->screen_height);
		g_signal_emit(self, signals[SIGNAL_SKIN_CHANGED], 0, skin);
		args = lf_ui_args_new();
		nick = lf_enum_to_nick(LF_TYPE_UI_SKIN_KIND, (gint)lf_ui_skin_get_kind(skin));
		lf_hook_event_set_string(args, "skin", nick != NULL ? nick : "");
		lf_ui_manager_fire_event(self, "SKIN_CHANGED", args);
		return;
	}
	g_set_object(&self->skin, skin);
	apply_scale(self);
}

/*
 * lf_ui_manager_switch_skin:
 * Builds and loads the new skin before anything changes, so a skin that
 * fails to load leaves the current one drawing.
 */
gboolean
lf_ui_manager_switch_skin(
	LfUiManager   *self,
	LfUiSkinKind   kind,
	GError       **error
){
	g_autoptr(LfUiSkin) skin = NULL;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->assets == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "no UI skin is loaded yet (lf_ui_manager_load_skin() runs with the window)");
		return FALSE;
	}
	if (self->skin != NULL && lf_ui_skin_get_kind(self->skin) == kind)
		return TRUE;
	skin = lf_ui_skin_new(kind, error);
	if (skin == NULL)
		return FALSE;
	if (!lf_ui_skin_load(skin, self->assets, error))
		return FALSE;
	lf_ui_manager_set_skin(self, skin);
	return TRUE;
}

guint
lf_ui_manager_get_skin_switch_count(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), 0);

	return self->skin_switches;
}

LfUiSkin *
lf_ui_manager_get_skin(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	return self->skin;
}

/*
 * lf_ui_manager_load_skin:
 * `ui.skin` picks the kind; a kind that cannot be created falls back
 * to classic with a message.  Loading needs the asset
 * store (fonts and art through the VFS).
 */
gboolean
lf_ui_manager_load_skin(
	LfUiManager  *self,
	LfAssets     *assets,
	GError      **error
){
	g_autoptr(LfUiSkin) skin = NULL;
	g_autoptr(GError) local = NULL;
	LfUiSkinKind kind;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_ASSETS(assets), FALSE);

	kind = LF_UI_SKIN_KIND_CLASSIC;
	g_object_get(self->config, "ui-skin", &kind, NULL);
	skin = lf_ui_skin_new(kind, &local);
	if (skin == NULL) {
		g_message("UI skin '%s' unavailable (%s); using the classic skin",
		          lf_enum_to_nick(LF_TYPE_UI_SKIN_KIND, (gint)kind), local->message);
		skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, error);
		if (skin == NULL)
			return FALSE;
	}
	if (!lf_ui_skin_load(skin, assets, error))
		return FALSE;
	/* M14 (U14.5): later ui.skin changes switch with these assets */
	g_set_object(&self->assets, assets);
	lf_ui_manager_set_skin(self, skin);
	return TRUE;
}

/* --- frames --- */

/*
 * lf_ui_manager_create_frame:
 * Type lookup, name check, construction, parenting, the
 * ui-frame-created hook, then OnLoad (there is none yet unless a
 * ui-frame-created handler set one).  A handler that destroys the new
 * frame makes creation fail.
 */
LfUiFrame *
lf_ui_manager_create_frame(
	LfUiManager  *self,
	const gchar  *type_name,
	const gchar  *name,
	LfUiFrame    *parent,
	const gchar  *owner,
	GError      **error
){
	g_autoptr(LfHookEvent) created = NULL;
	LfUiFrame *frame;
	GType type;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);
	g_return_val_if_fail(type_name != NULL, NULL);
	g_return_val_if_fail(parent == NULL || LF_IS_UI_FRAME(parent), NULL);

	/* the widget type */
	type = G_TYPE_INVALID;
	for (i = 0; i < G_N_ELEMENTS(widget_types); i++) {
		if (g_strcmp0(widget_types[i].name, type_name) == 0)
			type = widget_types[i].get_type();
	}
	if (type == G_TYPE_INVALID) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "unknown UI widget type '%s' (known: Frame, Texture, FontString, Button, "
		            "AutomapView)",
		            type_name);
		return NULL;
	}

	/* the name and the parent */
	if (name != NULL && *name == '\0')
		name = NULL;
	if (name != NULL && g_hash_table_contains(self->names, name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "a UI frame named '%s' already exists", name);
		return NULL;
	}
	if (parent == NULL)
		parent = self->root;
	if (lf_ui_frame_get_manager(parent) != self) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the parent of '%s' does not belong to this UI manager",
		            name != NULL ? name : type_name);
		return NULL;
	}

	/* construct and link */
	frame = (LfUiFrame *)g_object_new(type, NULL);
	lf_ui_frame_attach(frame, self, name, type_name, owner, self->next_serial++);
	g_ptr_array_add(self->frames, frame);
	if (name != NULL)
		g_hash_table_insert(self->names, g_strdup(name), frame);
	lf_ui_frame_link_child(parent, frame);
	if (type == LF_TYPE_UI_BUTTON)
		lf_ui_frame_set_mouse_enabled(frame, TRUE);

	/* announce, then OnLoad */
	g_object_ref(frame);
	created = lf_hook_event_new(LF_HOOK_UI_FRAME_CREATED);
	lf_hook_event_set_string(created, "type", type_name);
	if (name != NULL)
		lf_hook_event_set_string(created, "name", name);
	if (owner != NULL)
		lf_hook_event_set_string(created, "owner", owner);
	lf_hook_event_set_subject(created, frame);
	lf_hook_bus_emit(self->hooks, created);
	if (!lf_ui_frame_is_destroyed(frame))
		lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_LOAD, NULL);
	if (lf_ui_frame_is_destroyed(frame)) {
		g_object_unref(frame);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the UI frame '%s' was destroyed while it was created",
		            name != NULL ? name : type_name);
		return NULL;
	}
	g_object_unref(frame);
	return frame;
}

LfUiFrame *
lf_ui_manager_get_frame(
	LfUiManager *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	return (LfUiFrame *)g_hash_table_lookup(self->names, name);
}

/* @frame and its descendants, parents before children */
static void
collect_subtree(
	LfUiFrame *frame,
	GPtrArray *out
){
	guint i;

	g_ptr_array_add(out, frame);
	for (i = 0; i < lf_ui_frame_get_child_count(frame); i++)
		collect_subtree(lf_ui_frame_get_child(frame, i), out);
}

/*
 * destroy_subtree:
 * Detaches the subtree (deepest first), forgets names and input state,
 * drops anchors that point into it, then releases the references.
 * Returns the number of frames destroyed.
 */
static guint
destroy_subtree(
	LfUiManager *self,
	LfUiFrame   *frame
){
	g_autoptr(GPtrArray) doomed = NULL;
	guint i;
	guint j;

	doomed = g_ptr_array_new();
	collect_subtree(frame, doomed);

	for (i = doomed->len; i > 0; i--) {
		LfUiFrame *victim;
		const gchar *name;

		victim = (LfUiFrame *)g_ptr_array_index(doomed, i - 1);
		name = lf_ui_frame_get_name(victim);
		if (name != NULL && g_hash_table_lookup(self->names, name) == victim)
			g_hash_table_remove(self->names, name);
		if (self->hover == victim)
			self->hover = NULL;
		if (self->pressed == victim) {
			self->pressed = NULL;
			self->dragging = FALSE;
		}
		if (self->focus == victim)
			self->focus = NULL;
		lf_ui_frame_detach(victim);
	}

	/* anchors of surviving frames into the destroyed subtree */
	for (i = 0; i < self->frames->len; i++) {
		LfUiFrame *other;

		other = (LfUiFrame *)g_ptr_array_index(self->frames, i);
		if (lf_ui_frame_is_destroyed(other))
			continue;
		for (j = 0; j < doomed->len; j++)
			lf_ui_frame_drop_anchors_to(other, (LfUiFrame *)g_ptr_array_index(doomed, j));
	}

	/* release the manager's references (may finalize the frames) */
	for (i = 0; i < doomed->len; i++)
		g_ptr_array_remove(self->frames, g_ptr_array_index(doomed, i));
	return doomed->len;
}

void
lf_ui_manager_destroy_frame(
	LfUiManager *self,
	LfUiFrame   *frame
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));
	g_return_if_fail(LF_IS_UI_FRAME(frame));
	g_return_if_fail(frame != self->root);

	if (lf_ui_frame_get_manager(frame) != self)
		return;
	destroy_subtree(self, frame);
}

/*
 * lf_ui_manager_destroy_owner:
 * Frames are visited in creation order, so an owned parent is
 * destroyed (with its subtree) before its owned children are reached.
 */
guint
lf_ui_manager_destroy_owner(
	LfUiManager *self,
	const gchar *owner
){
	g_autoptr(GPtrArray) owned = NULL;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	owned = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < self->frames->len; i++) {
		LfUiFrame *frame;

		frame = (LfUiFrame *)g_ptr_array_index(self->frames, i);
		if (frame != self->root && g_strcmp0(lf_ui_frame_get_owner(frame), owner) == 0)
			g_ptr_array_add(owned, g_object_ref(frame));
	}

	count = 0;
	for (i = 0; i < owned->len; i++) {
		LfUiFrame *frame;

		frame = (LfUiFrame *)g_ptr_array_index(owned, i);
		if (!lf_ui_frame_is_destroyed(frame))
			count += destroy_subtree(self, frame);
	}
	return count;
}

guint
lf_ui_manager_get_frame_count(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), 0);

	return self->frames->len;
}

/* --- events --- */

void
lf_ui_manager_track_event(
	LfUiManager *self,
	LfUiFrame   *frame,
	const gchar *event,
	gboolean     registered
){
	GPtrArray *frames;

	frames = (GPtrArray *)g_hash_table_lookup(self->events, event);
	if (registered) {
		if (frames == NULL) {
			frames = g_ptr_array_new();
			g_hash_table_insert(self->events, g_strdup(event), frames);
		}
		g_ptr_array_add(frames, frame);
		return;
	}
	if (frames == NULL)
		return;
	g_ptr_array_remove(frames, frame);
	if (frames->len == 0)
		g_hash_table_remove(self->events, event);
}

/*
 * lf_ui_manager_fire_event:
 * One argument bag (an LF_HOOK_UI_EVENT event carrying "event" and a
 * copy of @args' fields) is handed to every registered frame's OnEvent
 * and then emitted on the hook bus.  The registration list is copied
 * so handlers may (un)register or destroy frames.
 */
guint
lf_ui_manager_fire_event(
	LfUiManager *self,
	const gchar *event,
	LfHookEvent *args
){
	g_autoptr(LfHookEvent) bag = NULL;
	g_autoptr(GPtrArray) frames = NULL;
	GPtrArray *registered;
	guint ran;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), 0);
	g_return_val_if_fail(event != NULL, 0);

	bag = lf_ui_args_new();
	if (args != NULL)
		lf_ui_args_copy_fields(bag, args);
	lf_hook_event_set_string(bag, "event", event);

	frames = g_ptr_array_new_with_free_func(g_object_unref);
	registered = (GPtrArray *)g_hash_table_lookup(self->events, event);
	for (i = 0; registered != NULL && i < registered->len; i++)
		g_ptr_array_add(frames, g_object_ref(g_ptr_array_index(registered, i)));

	ran = 0;
	for (i = 0; i < frames->len; i++) {
		LfUiFrame *frame;

		frame = (LfUiFrame *)g_ptr_array_index(frames, i);
		if (lf_ui_frame_is_destroyed(frame) || !lf_ui_frame_is_event_registered(frame, event))
			continue;
		if (lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_EVENT, bag))
			ran++;
	}

	if (self->hooks != NULL)
		lf_hook_bus_emit(self->hooks, bag);
	return ran;
}

/* --- frame loop --- */

/* a snapshot of the live frames (references) */
static GPtrArray *
snapshot_frames(LfUiManager *self)
{
	GPtrArray *frames;
	guint i;

	frames = g_ptr_array_new_full(self->frames->len, g_object_unref);
	for (i = 0; i < self->frames->len; i++)
		g_ptr_array_add(frames, g_object_ref(g_ptr_array_index(self->frames, i)));
	return frames;
}

/* OnUpdate of every visible frame, in creation order, with "delta" */
void
lf_ui_manager_update(
	LfUiManager *self,
	gdouble      delta
){
	g_autoptr(GPtrArray) frames = NULL;
	g_autoptr(LfHookEvent) args = NULL;
	guint i;

	g_return_if_fail(LF_IS_UI_MANAGER(self));

	args = lf_ui_args_new();
	lf_hook_event_set_double(args, "delta", delta);
	frames = snapshot_frames(self);
	for (i = 0; i < frames->len; i++) {
		LfUiFrame *frame;

		frame = (LfUiFrame *)g_ptr_array_index(frames, i);
		if (!lf_ui_frame_is_destroyed(frame) && lf_ui_frame_is_visible(frame))
			lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_UPDATE, args);
	}
}

/*
 * lf_ui_manager_layout:
 * The canvas comes from the skin (classic: the screen divided by the
 * whole UI scale); without a skin it is 320x200 at the largest whole
 * factor that fits.  Every frame is then resolved; unresolvable frames
 * keep an invalid rectangle and are neither drawn nor hit.
 */
void
lf_ui_manager_layout(
	LfUiManager *self,
	gint         screen_width,
	gint         screen_height
){
	LfUiRect canvas;
	guint i;

	g_return_if_fail(LF_IS_UI_MANAGER(self));

	/* M14 (U14.5): a skin switch lays out again at this size */
	self->screen_width = screen_width;
	self->screen_height = screen_height;
	if (self->skin != NULL) {
		lf_ui_skin_get_canvas(self->skin, screen_width, screen_height,
		                      &self->canvas_width, &self->canvas_height,
		                      &self->canvas_scale);
	} else {
		gint scale_x;
		gint scale_y;

		scale_x = (gint)((gfloat)screen_width / LF_UI_DEFAULT_CANVAS_WIDTH);
		scale_y = (gint)((gfloat)screen_height / LF_UI_DEFAULT_CANVAS_HEIGHT);
		self->canvas_width = LF_UI_DEFAULT_CANVAS_WIDTH;
		self->canvas_height = LF_UI_DEFAULT_CANVAS_HEIGHT;
		self->canvas_scale = (gfloat)MAX(1, MIN(scale_x, scale_y));
	}
	if (!(self->canvas_scale > 0.0f))
		self->canvas_scale = 1.0f;

	for (i = 0; i < self->frames->len; i++)
		lf_ui_frame_invalidate_layout((LfUiFrame *)g_ptr_array_index(self->frames, i));
	canvas.x = 0.0f;
	canvas.y = 0.0f;
	canvas.width = self->canvas_width;
	canvas.height = self->canvas_height;
	lf_ui_frame_set_root_rect(self->root, &canvas);
	for (i = 0; i < self->frames->len; i++)
		lf_ui_frame_resolve((LfUiFrame *)g_ptr_array_index(self->frames, i));
	g_signal_emit(self, signals[SIGNAL_LAID_OUT], 0);
}

void
lf_ui_manager_resolve(LfUiManager *self)
{
	LfUiRect canvas;
	guint i;

	g_return_if_fail(LF_IS_UI_MANAGER(self));

	for (i = 0; i < self->frames->len; i++)
		lf_ui_frame_invalidate_layout((LfUiFrame *)g_ptr_array_index(self->frames, i));
	canvas.x = 0.0f;
	canvas.y = 0.0f;
	canvas.width = self->canvas_width;
	canvas.height = self->canvas_height;
	lf_ui_frame_set_root_rect(self->root, &canvas);
	for (i = 0; i < self->frames->len; i++)
		lf_ui_frame_resolve((LfUiFrame *)g_ptr_array_index(self->frames, i));
}

void
lf_ui_manager_get_canvas_size(
	LfUiManager *self,
	gfloat      *width,
	gfloat      *height
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));

	if (width != NULL)
		*width = self->canvas_width;
	if (height != NULL)
		*height = self->canvas_height;
}

/* draw order: stratum, then level, then creation order */
static gint
compare_draw_order(
	gconstpointer a,
	gconstpointer b
){
	LfUiFrame *fa;
	LfUiFrame *fb;
	gint sa;
	gint sb;
	guint64 na;
	guint64 nb;

	fa = *(LfUiFrame * const *)a;
	fb = *(LfUiFrame * const *)b;
	sa = (gint)lf_ui_frame_get_strata(fa);
	sb = (gint)lf_ui_frame_get_strata(fb);
	if (sa != sb)
		return sa < sb ? -1 : 1;
	sa = lf_ui_frame_get_level(fa);
	sb = lf_ui_frame_get_level(fb);
	if (sa != sb)
		return sa < sb ? -1 : 1;
	na = lf_ui_frame_get_serial(fa);
	nb = lf_ui_frame_get_serial(fb);
	if (na != nb)
		return na < nb ? -1 : 1;
	return 0;
}

/* visible frames (borrowed) bottom to top */
static GPtrArray *
draw_order(LfUiManager *self)
{
	GPtrArray *order;
	guint i;

	order = g_ptr_array_new();
	for (i = 0; i < self->frames->len; i++) {
		LfUiFrame *frame;

		frame = (LfUiFrame *)g_ptr_array_index(self->frames, i);
		if (lf_ui_frame_is_visible(frame))
			g_ptr_array_add(order, frame);
	}
	g_ptr_array_sort(order, compare_draw_order);
	return order;
}

GPtrArray *
lf_ui_manager_get_draw_order(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	return draw_order(self);
}

/*
 * lf_ui_manager_draw:
 * Lays out for this screen, then draws every visible frame with a
 * valid rectangle bottom to top through the skin's draw vfunc calls.
 */
void
lf_ui_manager_draw(
	LfUiManager *self,
	gint         screen_width,
	gint         screen_height
){
	g_autoptr(GPtrArray) order = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	guint i;

	g_return_if_fail(LF_IS_UI_MANAGER(self));

	if (self->skin == NULL)
		return;
	skin = (LfUiSkin *)g_object_ref(self->skin);
	lf_ui_manager_layout(self, screen_width, screen_height);
	order = draw_order(self);

	/* M14 (U14.8): high contrast and the colour-blind filter */
	lf_ui_skin_apply_accessibility(skin, self->config, screen_width, screen_height);
	lf_ui_skin_begin(skin, screen_width, screen_height);
	for (i = 0; i < order->len; i++) {
		LfUiFrame *frame;
		LfUiFrameClass *klass;
		LfUiRect rect;

		frame = (LfUiFrame *)g_ptr_array_index(order, i);
		klass = LF_UI_FRAME_GET_CLASS(frame);
		if (klass->draw == NULL || lf_ui_frame_is_destroyed(frame))
			continue;
		if (!lf_ui_frame_get_rect(frame, &rect))
			continue;
		klass->draw(frame, skin, &rect);
	}
	lf_ui_skin_end(skin);
}

/* --- input --- */

LfUiFrame *
lf_ui_manager_get_hover(LfUiManager *self)
{
	return self->hover;
}

/* topmost visible, mouse-enabled frame whose hit test accepts */
LfUiFrame *
lf_ui_manager_get_frame_at(
	LfUiManager *self,
	gfloat       x,
	gfloat       y
){
	g_autoptr(GPtrArray) order = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	order = draw_order(self);
	for (i = order->len; i > 0; i--) {
		LfUiFrame *frame;

		frame = (LfUiFrame *)g_ptr_array_index(order, i - 1);
		if (!lf_ui_frame_get_mouse_enabled(frame))
			continue;
		if (LF_UI_FRAME_GET_CLASS(frame)->hit_test(frame, x, y))
			return frame;
	}
	return NULL;
}

/* script arguments with the pointer position (virtual units) */
static LfHookEvent *
pointer_args(
	gint   button,
	gfloat x,
	gfloat y
){
	LfHookEvent *args;

	args = lf_ui_args_new();
	if (button >= 0)
		lf_hook_event_set_int(args, "button", button);
	lf_hook_event_set_double(args, "x", (gdouble)x);
	lf_hook_event_set_double(args, "y", (gdouble)y);
	return args;
}

/*
 * lf_ui_manager_pointer_move:
 * Screen pixels become virtual units through the last layout's scale.
 * Hover changes run OnLeave on the old frame and OnEnter on the new
 * one; a held press that travels past the drag threshold runs
 * OnDragStart once.
 */
gboolean
lf_ui_manager_pointer_move(
	LfUiManager *self,
	gfloat       x,
	gfloat       y
){
	LfUiFrame *frame;
	gfloat vx;
	gfloat vy;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), FALSE);

	vx = x / self->canvas_scale;
	vy = y / self->canvas_scale;
	frame = lf_ui_manager_get_frame_at(self, vx, vy);

	if (frame != self->hover) {
		g_autoptr(LfHookEvent) args = NULL;
		LfUiFrame *old;

		args = pointer_args(-1, vx, vy);
		old = self->hover;
		self->hover = frame;
		if (old != NULL)
			lf_ui_frame_run_script(old, LF_UI_SCRIPT_ON_LEAVE, args);
		if (frame != NULL && self->hover == frame)
			lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_ENTER, args);
	}

	if (self->pressed != NULL && !self->dragging &&
	    (fabsf(vx - self->press_x) > LF_UI_DRAG_THRESHOLD ||
	     fabsf(vy - self->press_y) > LF_UI_DRAG_THRESHOLD)) {
		g_autoptr(LfHookEvent) args = NULL;

		self->dragging = TRUE;
		args = pointer_args(self->pressed_button, vx, vy);
		lf_ui_frame_run_script(self->pressed, LF_UI_SCRIPT_ON_DRAG_START, args);
	}
	return frame != NULL || self->pressed != NULL;
}

/*
 * lf_ui_manager_pointer_button:
 * A press over a mouse-enabled frame is consumed: it becomes the
 * pressed frame (buttons show their pushed state) and, when keyboard
 * enabled, the focus; a press elsewhere clears the focus and is not
 * consumed.  The release is consumed when a press was: over the same
 * frame it clicks (buttons through lf_ui_button_click(), other frames
 * run OnClick), after a drag it runs OnDragStop instead.
 */
gboolean
lf_ui_manager_pointer_button(
	LfUiManager *self,
	gint         button,
	gboolean     pressed,
	gfloat       x,
	gfloat       y
){
	g_autoptr(LfHookEvent) args = NULL;
	LfUiFrame *frame;
	LfUiFrame *target;
	gboolean dragging;
	gfloat vx;
	gfloat vy;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), FALSE);

	vx = x / self->canvas_scale;
	vy = y / self->canvas_scale;
	frame = lf_ui_manager_get_frame_at(self, vx, vy);

	if (pressed) {
		if (frame == NULL) {
			self->focus = NULL;
			return FALSE;
		}
		self->focus = lf_ui_frame_get_keyboard_enabled(frame) ? frame : NULL;
		if (self->pressed == NULL) {
			self->pressed = frame;
			self->pressed_button = button;
			self->press_x = vx;
			self->press_y = vy;
			self->dragging = FALSE;
			if (LF_IS_UI_BUTTON(frame))
				lf_ui_button_set_pressed(LF_UI_BUTTON(frame), TRUE);
		}
		return TRUE;
	}

	/* release */
	if (self->pressed == NULL || button != self->pressed_button)
		return frame != NULL || self->pressed != NULL;
	target = (LfUiFrame *)g_object_ref(self->pressed);
	dragging = self->dragging;
	self->pressed = NULL;
	self->dragging = FALSE;
	if (LF_IS_UI_BUTTON(target))
		lf_ui_button_set_pressed(LF_UI_BUTTON(target), FALSE);

	args = pointer_args(button, vx, vy);
	if (dragging)
		lf_ui_frame_run_script(target, LF_UI_SCRIPT_ON_DRAG_STOP, args);
	else if (frame == target && LF_IS_UI_BUTTON(target))
		lf_ui_button_click_at(LF_UI_BUTTON(target), button, (gdouble)vx, (gdouble)vy);
	else if (frame == target)
		lf_ui_frame_run_script(target, LF_UI_SCRIPT_ON_CLICK, args);
	g_object_unref(target);
	return TRUE;
}

/*
 * lf_ui_manager_key:
 * The focused frame (set by clicking a keyboard-enabled frame) gets
 * OnKeyDown with "key" on presses; while it is visible and keyboard
 * enabled it consumes presses and releases alike.
 */
gboolean
lf_ui_manager_key(
	LfUiManager *self,
	const gchar *key,
	gboolean     pressed
){
	LfUiFrame *focus;

	g_return_val_if_fail(LF_IS_UI_MANAGER(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	focus = self->focus;
	if (focus == NULL || !lf_ui_frame_is_visible(focus) ||
	    !lf_ui_frame_get_keyboard_enabled(focus))
		return FALSE;
	if (pressed) {
		g_autoptr(LfHookEvent) args = NULL;

		args = lf_ui_args_new();
		lf_hook_event_set_string(args, "key", key);
		lf_ui_frame_run_script(focus, LF_UI_SCRIPT_ON_KEY_DOWN, args);
	}
	return TRUE;
}

LfUiFrame *
lf_ui_manager_get_focus(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	return self->focus;
}

/*
 * lf_ui_manager_set_focus:
 * The focus stays a borrowed pointer, cleared when the frame is
 * destroyed, exactly as a click would set it.
 */
void
lf_ui_manager_set_focus(
	LfUiManager *self,
	LfUiFrame   *frame
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));
	g_return_if_fail(frame == NULL || LF_IS_UI_FRAME(frame));

	if (frame == NULL || lf_ui_frame_get_manager(frame) != self ||
	    !lf_ui_frame_get_keyboard_enabled(frame)) {
		self->focus = NULL;
		return;
	}
	self->focus = frame;
}

gfloat
lf_ui_manager_get_canvas_scale(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), 1.0f);

	return self->canvas_scale;
}
