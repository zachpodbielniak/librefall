/*
 * lf-ui-addon-host.c - WoW-style UI addons: discovery, loading, saved
 *                      variables, frame replacement and bindings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The host keeps one record per discovered addon (manifest fields, the
 * `ui:` section, state, scripting context while loaded) plus the
 * registries shared by every owner: templates, saved variables,
 * replacements and bindings.  Every registry entry carries the owner
 * tag that created it, so unloading an owner is one sweep per registry.
 *
 * Scripts call into the host through lf.ui (lf-script-api-ui-addons.c);
 * frame scripts and bindings call back into scripts through
 * lrg_scripting_call_function() with plain string arguments, the
 * portable subset every scripting backend understands.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "ui/addons/lf-ui-addon-host.h"
#include "ui/addons/lf-ui-addon-host-private.h"
#include "ui/addons/lf-ui-layout-private.h"
#include "ui/lf-ui-events.h"
#include "ui/lf-ui-private.h"
#include "config/lf-config-compiler-private.h"
#include "scripting/lf-script-api-private.h"

#include <libregnum.h>
#include <yaml-glib.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfUiAddonState, lf_ui_addon_state,
	G_DEFINE_ENUM_VALUE(LF_UI_ADDON_STATE_DISCOVERED, "discovered"),
	G_DEFINE_ENUM_VALUE(LF_UI_ADDON_STATE_DISABLED, "disabled"),
	G_DEFINE_ENUM_VALUE(LF_UI_ADDON_STATE_LOADED, "loaded"),
	G_DEFINE_ENUM_VALUE(LF_UI_ADDON_STATE_FAILED, "failed"))

G_DEFINE_ENUM_TYPE(LfUiAddonScope, lf_ui_addon_scope,
	G_DEFINE_ENUM_VALUE(LF_UI_ADDON_SCOPE_ACCOUNT, "account"),
	G_DEFINE_ENUM_VALUE(LF_UI_ADDON_SCOPE_CHARACTER, "character"))

/* owner tag of the host's own frames and hook handlers */
#define HOST_OWNER "ui-addon-host"

/* object data key on the manager */
#define HOST_MANAGER_KEY "lf-ui-addon-host"

/* frame script failures in a row before the slot goes quiet */
#define SCRIPT_MAX_FAILURES (3)

/* longest saved variable name */
#define SAVED_KEY_MAX (128)

/* the account file of the enable list */
#define ENABLE_FILE "addons.yaml"

/* the argument bag of the running frame script (single-threaded) */
static LfHookEvent *current_args = NULL;

/* one discovered addon */
typedef struct {
	gchar          *id;
	gchar          *dir;
	gchar          *title;
	gchar          *version;
	gchar          *error;         /* why it failed */
	gboolean        failed;        /* manifest/ui section or a load failed */
	gboolean        loaded;
	gboolean        load_on_demand;
	GPtrArray      *frames;        /* relative frame file paths */
	GPtrArray      *scripts;       /* relative script paths */
	GPtrArray      *dependencies;
	GPtrArray      *optional;
	GPtrArray      *account_names; /* allowed account variables, empty: any */
	GPtrArray      *character_names;
	LrgScripting   *scripting;     /* owned while loaded */
	LfScriptApi    *api;           /* owned while loaded */
} Addon;

/* one replacement */
typedef struct {
	gchar    *name;
	gchar    *replacement;    /* nullable: only hidden */
	gchar    *owner;
	GWeakRef  parent;         /* where the original lived before parking */
	gboolean  parked;
} Replacement;

/* one binding */
typedef struct {
	gchar *owner;
	gchar *function;
} Binding;

struct _LfUiAddonHost {
	GObject        parent_instance;

	LfUiManager   *ui;            /* weak pointer */
	LfConfig      *config;        /* owned */
	LfHookBus     *hooks;         /* owned */
	LfSession     *session;       /* weak pointer */
	LfGame        *game;          /* weak pointer */

	GPtrArray     *search_paths;  /* gchar* */
	gchar         *account_dir;
	gboolean       enabled;
	GPtrArray     *config_disabled;  /* gchar* */
	GHashTable    *user_disabled;    /* id set, from addons.yaml */
	gboolean       user_disabled_read;

	GPtrArray     *addons;        /* Addon*, discovery order */
	GHashTable    *by_id;         /* id -> Addon* (borrowed) */
	GPtrArray     *load_order;    /* gchar* ids, loaded order */
	GPtrArray     *failures;      /* GError*, last load_all() */

	GHashTable    *templates;     /* name -> LfUiSpec* */
	GHashTable    *template_owners; /* name -> owner */

	GHashTable    *account;       /* owner -> (key -> GVariant) */
	GHashTable    *account_read;  /* owner set: file read */
	GHashTable    *account_dirty; /* owner set */
	GHashTable    *character;     /* owner -> (key -> GVariant) */

	GHashTable    *replacements;  /* name -> Replacement* */
	GHashTable    *bindings;      /* binding -> Binding* */
	GHashTable    *script_owners; /* owner -> GWeakRef* (LrgScripting) */

	GArray        *handler_ids;   /* guint hook handlers */
	guint          frame_serial;  /* unnamed CreateFrame names */
};

G_DEFINE_FINAL_TYPE(LfUiAddonHost, lf_ui_addon_host, G_TYPE_OBJECT)

/* =========================================================================
 * Small helpers
 * ========================================================================= */

static void
addon_free(gpointer data)
{
	Addon *addon;

	addon = (Addon *)data;
	g_free(addon->id);
	g_free(addon->dir);
	g_free(addon->title);
	g_free(addon->version);
	g_free(addon->error);
	g_ptr_array_unref(addon->frames);
	g_ptr_array_unref(addon->scripts);
	g_ptr_array_unref(addon->dependencies);
	g_ptr_array_unref(addon->optional);
	g_ptr_array_unref(addon->account_names);
	g_ptr_array_unref(addon->character_names);
	g_clear_object(&addon->api);
	g_clear_object(&addon->scripting);
	g_free(addon);
}

static Addon *
addon_new(
	const gchar *id,
	const gchar *dir
){
	Addon *addon;

	addon = g_new0(Addon, 1);
	addon->id = g_strdup(id);
	addon->dir = g_strdup(dir);
	addon->frames = g_ptr_array_new_with_free_func(g_free);
	addon->scripts = g_ptr_array_new_with_free_func(g_free);
	addon->dependencies = g_ptr_array_new_with_free_func(g_free);
	addon->optional = g_ptr_array_new_with_free_func(g_free);
	addon->account_names = g_ptr_array_new_with_free_func(g_free);
	addon->character_names = g_ptr_array_new_with_free_func(g_free);
	return addon;
}

static void
replacement_free(gpointer data)
{
	Replacement *r;

	r = (Replacement *)data;
	g_free(r->name);
	g_free(r->replacement);
	g_free(r->owner);
	g_weak_ref_clear(&r->parent);
	g_free(r);
}

static void
binding_free(gpointer data)
{
	Binding *b;

	b = (Binding *)data;
	g_free(b->owner);
	g_free(b->function);
	g_free(b);
}

static void
weak_ref_free(gpointer data)
{
	g_weak_ref_clear((GWeakRef *)data);
	g_free(data);
}

/* a table of saved variables: key -> GVariant */
static GHashTable *
variables_new(void)
{
	return g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                             (GDestroyNotify)g_variant_unref);
}

/* TRUE for the variant types saved variables may hold */
static gboolean
is_saved_type(GVariant *value)
{
	return g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ||
	       g_variant_is_of_type(value, G_VARIANT_TYPE_INT64) ||
	       g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE) ||
	       g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN);
}

/* TRUE for a usable variable name */
static gboolean
is_valid_key(const gchar *key)
{
	return key != NULL && key[0] != '\0' && strlen(key) <= SAVED_KEY_MAX &&
	       g_utf8_validate(key, -1, NULL);
}

/* @owner as a file name: anything but [A-Za-z0-9._-] becomes '_' */
static gchar *
owner_file_name(const gchar *owner)
{
	gchar *name;
	gchar *c;

	name = g_strdup_printf("%s.yaml", owner);
	for (c = name; *c != '\0'; c++) {
		if (!g_ascii_isalnum(*c) && *c != '.' && *c != '-' && *c != '_')
			*c = '_';
	}
	if (name[0] == '.')
		name[0] = '_';
	return name;
}

/* a relative path inside an addon: no absolute paths, no "..", not empty */
static gboolean
is_safe_relative(const gchar *path)
{
	g_auto(GStrv) parts = NULL;
	guint i;

	if (path == NULL || path[0] == '\0' || g_path_is_absolute(path) || strchr(path, '\\') != NULL)
		return FALSE;
	parts = g_strsplit(path, "/", -1);
	for (i = 0; parts[i] != NULL; i++) {
		if (g_strcmp0(parts[i], "..") == 0)
			return FALSE;
	}
	return TRUE;
}

static Addon *
find_addon(
	LfUiAddonHost *self,
	const gchar   *id
){
	if (id == NULL)
		return NULL;
	return (Addon *)g_hash_table_lookup(self->by_id, id);
}

/* TRUE when configuration or the account list switched @id off */
static gboolean is_switched_off(LfUiAddonHost *self, const gchar *id);

/* =========================================================================
 * Scripting contexts
 * ========================================================================= */

/* crispy contexts learn the include flags and cache under XDG cache */
static void
prepare_crispy(LrgScripting *scripting)
{
#ifdef LRG_HAS_CRISPY
	if (LRG_IS_SCRIPTING_CRISPY(scripting)) {
		g_autofree gchar *flags = NULL;
		g_autofree gchar *cache_dir = NULL;

		flags = lf_config_compiler_get_include_flags();
		if (flags[0] != '\0')
			lrg_scripting_crispy_add_cflags(LRG_SCRIPTING_CRISPY(scripting), flags);
		cache_dir = g_build_filename(g_get_user_cache_dir(), "librefall", "addons", NULL);
		lrg_scripting_crispy_set_cache_dir(LRG_SCRIPTING_CRISPY(scripting), cache_dir);
	}
#else
	(void)scripting;
#endif
}

/* the scripting context of @owner (an addon or a registered script), not referenced */
static LrgScripting *
scripting_of(
	LfUiAddonHost *self,
	const gchar   *owner
){
	Addon *addon;
	GWeakRef *ref;

	addon = find_addon(self, owner);
	if (addon != NULL && addon->loaded)
		return addon->scripting;
	ref = owner != NULL ? (GWeakRef *)g_hash_table_lookup(self->script_owners, owner) : NULL;
	if (ref != NULL) {
		LrgScripting *scripting;

		/* the context outlives this call: its owner holds it */
		scripting = (LrgScripting *)g_weak_ref_get(ref);
		if (scripting != NULL)
			g_object_unref(scripting);
		return scripting;
	}
	return NULL;
}

void
lf_ui_addon_host_register_script_owner(
	LfUiAddonHost *self,
	const gchar   *owner,
	gpointer       scripting
){
	GWeakRef *ref;

	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));
	g_return_if_fail(owner != NULL);
	g_return_if_fail(scripting == NULL || LRG_IS_SCRIPTING(scripting));

	if (scripting == NULL) {
		g_hash_table_remove(self->script_owners, owner);
		return;
	}
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, scripting);
	g_hash_table_replace(self->script_owners, g_strdup(owner), ref);
}

LfHookEvent *
lf_ui_addon_host_get_current_args(void)
{
	return current_args;
}

const gchar *
lf_ui_addon_host_get_addon_dir(
	LfUiAddonHost *self,
	const gchar   *owner
){
	Addon *addon;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	addon = find_addon(self, owner);
	return addon != NULL ? addon->dir : NULL;
}

/*
 * call_script:
 * function(arg0, arg1) in @scripting with @args published for
 * lf.ui.arg(); returns FALSE with @error on failure.
 */
static gboolean
call_script(
	LrgScripting  *scripting,
	const gchar   *function,
	const gchar   *arg0,
	const gchar   *arg1,
	LfHookEvent   *args,
	GError       **error
){
	GValue argv[2] = { G_VALUE_INIT, G_VALUE_INIT };
	GValue ret = G_VALUE_INIT;
	LfHookEvent *previous;
	guint argc;
	gboolean ok;

	g_value_init(&argv[0], G_TYPE_STRING);
	g_value_set_string(&argv[0], arg0 != NULL ? arg0 : "");
	argc = 1;
	if (arg1 != NULL) {
		g_value_init(&argv[1], G_TYPE_STRING);
		g_value_set_string(&argv[1], arg1);
		argc = 2;
	}

	previous = current_args;
	current_args = args;
	ok = lrg_scripting_call_function(scripting, function, &ret, argc, argv, error);
	current_args = previous;

	g_value_unset(&argv[0]);
	if (argc > 1)
		g_value_unset(&argv[1]);
	if (G_IS_VALUE(&ret))
		g_value_unset(&ret);
	return ok;
}

/* =========================================================================
 * Frame scripts
 * ========================================================================= */

/* one bound frame script */
typedef struct {
	GWeakRef  scripting;
	gchar    *function;
	gchar    *owner;
	guint     failures;
	gboolean  silenced;
} FrameScript;

static void
frame_script_free(gpointer data)
{
	FrameScript *script;

	script = (FrameScript *)data;
	g_weak_ref_clear(&script->scripting);
	g_free(script->function);
	g_free(script->owner);
	g_free(script);
}

/*
 * frame_script_run:
 * The LfUiScriptFunc of every script-bound slot.  The slot cannot be
 * cleared from inside its own call (the frame frees the data), so a
 * failing script is silenced instead.
 */
static void
frame_script_run(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	FrameScript *script;
	g_autoptr(LrgScripting) scripting = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) empty = NULL;
	const gchar *detail;

	script = (FrameScript *)user_data;
	if (script->silenced)
		return;
	scripting = (LrgScripting *)g_weak_ref_get(&script->scripting);
	if (scripting == NULL)
		return;

	if (args == NULL) {
		empty = lf_ui_args_new();
		args = empty;
	}
	detail = slot == LF_UI_SCRIPT_ON_EVENT ? lf_hook_event_get_string(args, "event")
	                                       : lf_enum_to_nick(LF_TYPE_UI_SCRIPT, (gint)slot);
	if (call_script(scripting, script->function, lf_ui_frame_get_name(frame), detail, args,
	                &error)) {
		script->failures = 0;
		return;
	}
	script->failures++;
	g_message("addon %s: %s %s of frame %s failed: %s", script->owner,
	          lf_enum_to_nick(LF_TYPE_UI_SCRIPT, (gint)slot), script->function,
	          lf_ui_frame_get_name(frame) != NULL ? lf_ui_frame_get_name(frame) : "(unnamed)",
	          error != NULL ? error->message : "unknown error");
	if (script->failures >= SCRIPT_MAX_FAILURES) {
		g_message("addon %s: silencing %s after %u failures in a row", script->owner,
		          script->function, script->failures);
		script->silenced = TRUE;
	}
}

gboolean
lf_ui_addon_host_bind_script(
	LfUiAddonHost  *self,
	LfUiFrame      *frame,
	LfUiScript      slot,
	const gchar    *owner,
	const gchar    *function,
	GError        **error
){
	LrgScripting *scripting;
	FrameScript *script;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(LF_IS_UI_FRAME(frame), FALSE);

	if (function == NULL) {
		lf_ui_frame_set_script(frame, slot, NULL, NULL, NULL);
		return TRUE;
	}
	scripting = scripting_of(self, owner);
	if (scripting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s has no scripting context for %s", owner != NULL ? owner : "(no owner)",
		            function);
		return FALSE;
	}
	script = g_new0(FrameScript, 1);
	g_weak_ref_init(&script->scripting, scripting);
	script->function = g_strdup(function);
	script->owner = g_strdup(owner);
	lf_ui_frame_set_script(frame, slot, frame_script_run, script, frame_script_free);
	return TRUE;
}

/* the binder handed to lf_ui_spec_instantiate(): @user_data is a BindContext */
typedef struct {
	LfUiAddonHost *host;
	const gchar   *owner;
} BindContext;

static gboolean
bind_from_spec(
	LfUiFrame    *frame,
	LfUiScript    slot,
	const gchar  *function,
	gpointer      user_data,
	GError      **error
){
	BindContext *context;

	context = (BindContext *)user_data;
	return lf_ui_addon_host_bind_script(context->host, frame, slot, context->owner, function,
	                                    error);
}

/* =========================================================================
 * Templates and frame files
 * ========================================================================= */

static const LfUiSpec *
lookup_template(
	const gchar *name,
	gpointer     user_data
){
	return (const LfUiSpec *)g_hash_table_lookup(LF_UI_ADDON_HOST(user_data)->templates, name);
}

/* drops every template of @owner */
static void
remove_templates(
	LfUiAddonHost *self,
	const gchar   *owner
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	g_autoptr(GPtrArray) names = NULL;
	guint i;

	names = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->template_owners);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_strcmp0((const gchar *)value, owner) == 0)
			g_ptr_array_add(names, g_strdup((const gchar *)key));
	}
	for (i = 0; i < names->len; i++) {
		g_hash_table_remove(self->templates, g_ptr_array_index(names, i));
		g_hash_table_remove(self->template_owners, g_ptr_array_index(names, i));
	}
}

/*
 * parse_frames_text:
 * Parses one file and registers its templates under @owner (no clash
 * with other owners' templates), appending its frames to @frames.
 */
static gboolean
parse_frames_text(
	LfUiAddonHost  *self,
	const gchar    *owner,
	const gchar    *text,
	gssize          length,
	const gchar    *origin,
	GPtrArray      *frames,
	GError        **error
){
	g_autoptr(GHashTable) templates = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	templates = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                  (GDestroyNotify)lf_ui_spec_free);
	if (!lf_ui_layout_parse(text, length, origin, templates, frames, error))
		return FALSE;

	/* --- no clash with registered templates, then register --- */
	g_hash_table_iter_init(&iter, templates);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_hash_table_contains(self->templates, key)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: template '%s' is already defined by %s", origin,
			            (const gchar *)key,
			            (const gchar *)g_hash_table_lookup(self->template_owners, key));
			return FALSE;
		}
	}
	g_hash_table_iter_init(&iter, templates);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_hash_table_iter_steal(&iter);
		g_hash_table_insert(self->template_owners, g_strdup((const gchar *)key),
		                    g_strdup(owner));
		g_hash_table_insert(self->templates, key, value);
	}
	return TRUE;
}

/*
 * register_layout_obstacle:
 * A top-level addon frame at background or low strata is a HUD panel
 * (the example HUD).  It stays where its own anchors put it and the
 * flowing pieces keep clear of its rectangle.  A medium or higher frame
 * is a window: registering it would shove the HUD aside whenever it
 * opened.  The piece id is the frame name (the built-in ids are not
 * frame names).  No session, or a frame already registered, is a no-op.
 */
static void
register_layout_obstacle(
	LfUiAddonHost *self,
	LfUiFrame     *frame
){
	LfHud *hud;
	LfHudLayout *layout;
	LfUiPoint point;
	const gchar *name;
	gfloat x;
	gfloat y;

	if (frame == NULL || self->session == NULL || self->ui == NULL)
		return;
	if (lf_ui_frame_get_parent(frame) != lf_ui_manager_get_root(self->ui))
		return;
	if (lf_ui_frame_get_strata(frame) > LF_UI_STRATA_LOW)
		return;
	name = lf_ui_frame_get_name(frame);
	if (name == NULL || *name == '\0')
		return;
	hud = lf_hud_get_for_session(self->session);
	if (hud == NULL)
		return;
	layout = lf_hud_get_layout(hud);
	if (layout == NULL || lf_hud_layout_find_by_frame(layout, name) != NULL)
		return;
	/* LfUiPoint and LrgHudAnchor are the same nine corners, in order */
	point = LF_UI_POINT_TOP_LEFT;
	x = 0.0f;
	y = 0.0f;
	if (lf_ui_frame_get_point_count(frame) > 0)
		lf_ui_frame_get_point(frame, 0, &point, NULL, NULL, &x, &y);
	(void)lf_hud_layout_add_piece(layout, name, name, name, FALSE, (gint)point, x, y);
}

/* resolves and builds each spec of @frames for @owner */
static gboolean
build_frames(
	LfUiAddonHost  *self,
	const gchar    *owner,
	GPtrArray      *frames,
	GError        **error
){
	BindContext context;
	guint i;

	if (self->ui == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "the UI manager is gone");
		return FALSE;
	}
	context.host = self;
	context.owner = owner;
	for (i = 0; i < frames->len; i++) {
		g_autoptr(LfUiSpec) resolved = NULL;
		const LfUiSpec *spec;
		LfUiFrame *built;

		spec = (const LfUiSpec *)g_ptr_array_index(frames, i);
		resolved = lf_ui_spec_resolve(spec, lookup_template, self, error);
		built = resolved != NULL ? lf_ui_spec_instantiate(resolved, self->ui, NULL, NULL, owner,
		                                                  bind_from_spec, &context, error)
		                         : NULL;
		if (built == NULL) {
			g_prefix_error(error, "frame '%s': ",
			               lf_ui_spec_get_name(spec) != NULL ? lf_ui_spec_get_name(spec)
			                                                 : "(unnamed)");
			return FALSE;
		}
		register_layout_obstacle(self, built);
	}
	return TRUE;
}

gboolean
lf_ui_addon_host_load_frames(
	LfUiAddonHost  *self,
	const gchar    *owner,
	const gchar    *text,
	const gchar    *origin,
	GError        **error
){
	g_autoptr(GPtrArray) frames = NULL;
	g_autoptr(GHashTable) before = NULL;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(owner != NULL && text != NULL, FALSE);

	frames = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ui_spec_free);
	before = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	{
		GHashTableIter iter;
		gpointer key;

		/* remember the names that existed, to undo only this file's */
		g_hash_table_iter_init(&iter, self->templates);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			g_hash_table_add(before, g_strdup((const gchar *)key));
	}
	if (!parse_frames_text(self, owner, text, -1, origin != NULL ? origin : "frames", frames,
	                       error))
		return FALSE;
	if (!build_frames(self, owner, frames, error)) {
		GHashTableIter iter;
		gpointer key;

		g_hash_table_iter_init(&iter, self->templates);
		while (g_hash_table_iter_next(&iter, &key, NULL)) {
			if (!g_hash_table_contains(before, key)) {
				g_hash_table_remove(self->template_owners, key);
				g_hash_table_iter_remove(&iter);
			}
		}
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_ui_addon_host_has_template(
	LfUiAddonHost *self,
	const gchar   *name
){
	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	return name != NULL && g_hash_table_contains(self->templates, name);
}

/*
 * lf_ui_addon_host_create_frame:
 * A one-off spec with the templates as inherits, resolved and built
 * like a frame file's.  Unnamed frames get "<owner>Frame<n>" so scripts
 * can reach them by name.
 */
LfUiFrame *
lf_ui_addon_host_create_frame(
	LfUiAddonHost  *self,
	const gchar    *type_name,
	const gchar    *name,
	LfUiFrame      *parent,
	const gchar    *templates,
	const gchar    *owner,
	GError        **error
){
	g_autoptr(LfUiSpec) spec = NULL;
	g_autoptr(LfUiSpec) resolved = NULL;
	g_autofree gchar *generated = NULL;
	LfUiFrame *frame;
	BindContext context;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);
	g_return_val_if_fail(parent == NULL || LF_IS_UI_FRAME(parent), NULL);

	if (self->ui == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "the UI manager is gone");
		return NULL;
	}
	if (name == NULL || *name == '\0') {
		generated = g_strdup_printf("%sFrame%u", owner != NULL ? owner : "Addon",
		                            ++self->frame_serial);
		name = generated;
	}
	spec = lf_ui_spec_new_simple(type_name, name, templates);
	resolved = lf_ui_spec_resolve(spec, lookup_template, self, error);
	if (resolved == NULL)
		return NULL;
	context.host = self;
	context.owner = owner;
	frame = lf_ui_spec_instantiate(resolved, self->ui, parent, NULL, owner, bind_from_spec,
	                               &context, error);
	register_layout_obstacle(self, frame);
	return frame;
}

/* =========================================================================
 * Replacements
 * ========================================================================= */

/* the host's hidden parking frame, created on demand */
static LfUiFrame *
hidden_frame(LfUiAddonHost *self)
{
	LfUiFrame *hidden;

	if (self->ui == NULL)
		return NULL;
	hidden = lf_ui_manager_get_frame(self->ui, LF_UI_ADDON_HIDDEN_NAME);
	if (hidden == NULL) {
		hidden = lf_ui_manager_create_frame(self->ui, "Frame", LF_UI_ADDON_HIDDEN_NAME, NULL,
		                                    HOST_OWNER, NULL);
		if (hidden != NULL) {
			lf_ui_frame_set_all_points(hidden, NULL);
			lf_ui_frame_hide(hidden);
		}
	}
	return hidden;
}

/* parks one replaced frame and mirrors its shown state */
static void
sync_one(
	LfUiAddonHost *self,
	Replacement   *r,
	LfUiFrame     *hidden
){
	LfUiFrame *original;
	LfUiFrame *parent;
	LfUiFrame *replacement;
	gboolean shown;

	original = lf_ui_manager_get_frame(self->ui, r->name);
	if (original == NULL) {
		r->parked = FALSE;
		return;
	}
	parent = lf_ui_frame_get_parent(original);
	if (parent != hidden) {
		g_weak_ref_set(&r->parent, parent);
		lf_ui_frame_set_parent(original, hidden);
		r->parked = TRUE;
	}
	if (r->replacement == NULL)
		return;
	replacement = lf_ui_manager_get_frame(self->ui, r->replacement);
	if (replacement == NULL)
		return;
	shown = lf_ui_frame_is_shown(original);
	if (shown && !lf_ui_frame_is_shown(replacement))
		lf_ui_frame_show(replacement);
	else if (!shown && lf_ui_frame_is_shown(replacement))
		lf_ui_frame_hide(replacement);
}

void
lf_ui_addon_host_sync(LfUiAddonHost *self)
{
	GHashTableIter iter;
	gpointer value;
	LfUiFrame *hidden;

	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));

	if (self->ui == NULL || g_hash_table_size(self->replacements) == 0)
		return;
	hidden = hidden_frame(self);
	if (hidden == NULL)
		return;
	g_hash_table_iter_init(&iter, self->replacements);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		sync_one(self, (Replacement *)value, hidden);
}

/* moves a parked frame home and hides its replacement */
static void
unpark(
	LfUiAddonHost *self,
	Replacement   *r
){
	LfUiFrame *original;
	LfUiFrame *replacement;
	g_autoptr(LfUiFrame) parent = NULL;

	if (self->ui == NULL)
		return;
	original = lf_ui_manager_get_frame(self->ui, r->name);
	if (original != NULL && r->parked) {
		parent = (LfUiFrame *)g_weak_ref_get(&r->parent);
		lf_ui_frame_set_parent(original, parent);
	}
	r->parked = FALSE;
	if (r->replacement != NULL) {
		replacement = lf_ui_manager_get_frame(self->ui, r->replacement);
		if (replacement != NULL)
			lf_ui_frame_hide(replacement);
	}
}

gboolean
lf_ui_addon_host_replace_frame(
	LfUiAddonHost  *self,
	const gchar    *name,
	const gchar    *replacement,
	const gchar    *owner,
	GError        **error
){
	Replacement *r;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	if (g_strcmp0(name, LF_UI_ROOT_NAME) == 0 || g_strcmp0(name, LF_UI_ADDON_HIDDEN_NAME) == 0 ||
	    g_strcmp0(name, LF_UI_ADDON_DRIVER_NAME) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the frame '%s' cannot be replaced", name);
		return FALSE;
	}
	if (replacement != NULL && g_strcmp0(replacement, name) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a frame cannot replace itself ('%s')",
		            name);
		return FALSE;
	}
	if (replacement != NULL && self->ui != NULL &&
	    lf_ui_manager_get_frame(self->ui, replacement) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no replacement frame named '%s'",
		            replacement);
		return FALSE;
	}

	r = (Replacement *)g_hash_table_lookup(self->replacements, name);
	if (r == NULL) {
		r = g_new0(Replacement, 1);
		r->name = g_strdup(name);
		g_weak_ref_init(&r->parent, NULL);
		g_hash_table_insert(self->replacements, g_strdup(name), r);
	} else if (r->replacement != NULL && g_strcmp0(r->replacement, replacement) != 0 &&
	           self->ui != NULL) {
		LfUiFrame *previous;

		/* the swapped-out replacement no longer follows the original */
		previous = lf_ui_manager_get_frame(self->ui, r->replacement);
		if (previous != NULL)
			lf_ui_frame_hide(previous);
	}
	g_free(r->replacement);
	r->replacement = g_strdup(replacement);
	g_free(r->owner);
	r->owner = g_strdup(owner);
	lf_ui_addon_host_sync(self);
	return TRUE;
}

gboolean
lf_ui_addon_host_restore_frame(
	LfUiAddonHost *self,
	const gchar   *name
){
	Replacement *r;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	r = (Replacement *)g_hash_table_lookup(self->replacements, name);
	if (r == NULL)
		return FALSE;
	unpark(self, r);
	g_hash_table_remove(self->replacements, name);
	return TRUE;
}

gboolean
lf_ui_addon_host_get_replacement(
	LfUiAddonHost  *self,
	const gchar    *name,
	const gchar   **out_replacement
){
	Replacement *r;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	r = name != NULL ? (Replacement *)g_hash_table_lookup(self->replacements, name) : NULL;
	if (out_replacement != NULL)
		*out_replacement = r != NULL ? r->replacement : NULL;
	return r != NULL;
}

/* restores every replacement @owner made */
static void
remove_replacements(
	LfUiAddonHost *self,
	const gchar   *owner
){
	g_autoptr(GPtrArray) names = NULL;
	GHashTableIter iter;
	gpointer value;
	guint i;

	names = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->replacements);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Replacement *r;

		r = (Replacement *)value;
		if (owner == NULL || g_strcmp0(r->owner, owner) == 0)
			g_ptr_array_add(names, g_strdup(r->name));
	}
	for (i = 0; i < names->len; i++)
		lf_ui_addon_host_restore_frame(self, g_ptr_array_index(names, i));
}

/* the driver frame's OnUpdate and OnEvent */
static void
driver_script(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	lf_ui_addon_host_sync(LF_UI_ADDON_HOST(user_data));
}

/* creates the driver frame (owner HOST_OWNER, destroyed with the host) */
static void
create_driver(LfUiAddonHost *self)
{
	LfUiFrame *driver;

	driver = lf_ui_manager_create_frame(self->ui, "Frame", LF_UI_ADDON_DRIVER_NAME, NULL,
	                                    HOST_OWNER, NULL);
	if (driver == NULL)
		return;
	lf_ui_frame_set_point(driver, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
	lf_ui_frame_set_size(driver, 0.0f, 0.0f);
	lf_ui_frame_set_script(driver, LF_UI_SCRIPT_ON_UPDATE, driver_script, self, NULL);
	lf_ui_frame_set_script(driver, LF_UI_SCRIPT_ON_EVENT, driver_script, self, NULL);
	lf_ui_frame_register_event(driver, "WINDOW_OPENED");
	lf_ui_frame_register_event(driver, "WINDOW_CLOSED");
}

/* =========================================================================
 * Bindings
 * ========================================================================= */

gboolean
lf_ui_addon_host_set_binding(
	LfUiAddonHost  *self,
	const gchar    *binding,
	const gchar    *owner,
	const gchar    *function,
	GError        **error
){
	Binding *b;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	if (binding == NULL || binding[0] == '\0' ||
	    (g_str_has_prefix(binding, LF_UI_ADDON_KEY_PREFIX) &&
	     binding[strlen(LF_UI_ADDON_KEY_PREFIX)] == '\0')) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "a binding names an input action or \"key:<name>\"");
		return FALSE;
	}
	if (function == NULL) {
		g_hash_table_remove(self->bindings, binding);
		return TRUE;
	}
	if (scripting_of(self, owner) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s has no scripting context for the binding %s",
		            owner != NULL ? owner : "(no owner)", binding);
		return FALSE;
	}
	b = g_new0(Binding, 1);
	b->owner = g_strdup(owner);
	b->function = g_strdup(function);
	g_hash_table_replace(self->bindings, g_strdup(binding), b);
	return TRUE;
}

const gchar *
lf_ui_addon_host_get_binding(
	LfUiAddonHost  *self,
	const gchar    *binding,
	const gchar   **out_owner
){
	Binding *b;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	b = binding != NULL ? (Binding *)g_hash_table_lookup(self->bindings, binding) : NULL;
	if (out_owner != NULL)
		*out_owner = b != NULL ? b->owner : NULL;
	return b != NULL ? b->function : NULL;
}

/* runs binding @name; TRUE when one ran (or tried to) */
static gboolean
run_binding(
	LfUiAddonHost *self,
	const gchar   *name
){
	Binding *b;
	LrgScripting *scripting;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *function = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *copy = NULL;

	b = (Binding *)g_hash_table_lookup(self->bindings, name);
	if (b == NULL)
		return FALSE;
	scripting = scripting_of(self, b->owner);
	if (scripting == NULL)
		return FALSE;

	/* the script may rebind: work on copies */
	function = g_strdup(b->function);
	owner = g_strdup(b->owner);
	copy = g_strdup(name);
	g_object_ref(scripting);
	if (!call_script(scripting, function, copy, NULL, NULL, &error))
		g_message("addon %s: binding %s (%s) failed: %s", owner, copy, function,
		          error != NULL ? error->message : "unknown error");
	g_object_unref(scripting);
	return TRUE;
}

/* input-action: a bound action's press is taken by its binding */
static gboolean
on_input_action(
	LfHookEvent *event,
	gpointer     user_data
){
	const gchar *action;

	action = lf_hook_event_get_string(event, "action");
	if (action == NULL || !lf_hook_event_get_boolean(event, "pressed", FALSE))
		return FALSE;
	return run_binding(LF_UI_ADDON_HOST(user_data), action);
}

gboolean
lf_ui_addon_host_handle_key(
	LfUiAddonHost *self,
	const gchar   *key,
	gboolean       pressed
){
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	if (key == NULL || !pressed)
		return FALSE;
	name = g_strconcat(LF_UI_ADDON_KEY_PREFIX, key, NULL);
	return run_binding(self, name);
}

/* drops every binding of @owner */
static void
remove_bindings(
	LfUiAddonHost *self,
	const gchar   *owner
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->bindings);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (g_strcmp0(((Binding *)value)->owner, owner) == 0)
			g_hash_table_iter_remove(&iter);
	}
}

/* =========================================================================
 * Saved variables
 * ========================================================================= */

/* the YAML node of one typed value: { int: 5 } and friends */
static YamlNode *
value_to_yaml(GVariant *value)
{
	g_autoptr(YamlMapping) map = NULL;
	g_autoptr(YamlNode) scalar = NULL;
	g_autofree gchar *text = NULL;
	const gchar *type;

	if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
		type = "string";
		text = g_variant_dup_string(value, NULL);
	} else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64)) {
		type = "int";
		text = g_strdup_printf("%" G_GINT64_FORMAT, g_variant_get_int64(value));
	} else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE)) {
		gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

		type = "double";
		text = g_strdup(g_ascii_dtostr(buffer, sizeof(buffer), g_variant_get_double(value)));
	} else {
		type = "bool";
		text = g_strdup(g_variant_get_boolean(value) ? "true" : "false");
	}
	scalar = yaml_node_new_string(text);
	if (g_strcmp0(type, "string") == 0)
		yaml_node_set_scalar_style(scalar, YAML_SCALAR_STYLE_DOUBLE_QUOTED);
	map = yaml_mapping_new();
	yaml_mapping_set_member(map, type, scalar);
	return yaml_node_new_mapping(map);
}

/* parses { int: 5 } and friends; NULL with @error when malformed */
static GVariant *
value_from_yaml(
	YamlNode     *node,
	const gchar  *origin,
	const gchar  *key,
	GError      **error
){
	YamlMapping *map;
	const gchar *type;
	const gchar *text;
	YamlNode *scalar;

	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING ||
	    yaml_mapping_get_size(yaml_node_get_mapping(node)) != 1)
		goto bad;
	map = yaml_node_get_mapping(node);
	type = yaml_mapping_get_key(map, 0);
	scalar = yaml_mapping_get_value(map, 0);
	if (scalar == NULL || yaml_node_get_node_type(scalar) != YAML_NODE_SCALAR)
		goto bad;
	text = yaml_node_get_scalar(scalar);
	if (g_strcmp0(type, "string") == 0)
		return g_variant_new_string(text != NULL ? text : "");
	if (g_strcmp0(type, "int") == 0) {
		gint64 number;

		if (g_ascii_string_to_signed(text, 10, G_MININT64, G_MAXINT64, &number, NULL))
			return g_variant_new_int64(number);
	} else if (g_strcmp0(type, "double") == 0) {
		gchar *end;
		gdouble number;

		number = g_ascii_strtod(text, &end);
		if (end != text && *end == '\0')
			return g_variant_new_double(number);
	} else if (g_strcmp0(type, "bool") == 0) {
		if (g_strcmp0(text, "true") == 0)
			return g_variant_new_boolean(TRUE);
		if (g_strcmp0(text, "false") == 0)
			return g_variant_new_boolean(FALSE);
	}

bad:
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s: variable '%s' must be one of {string: ..}, {int: ..}, {double: ..}, "
	            "{bool: ..}", origin, key);
	return NULL;
}

/*
 * read_account_file:
 * `<account dir>/<owner>.yaml`: version 1 and a `variables` mapping.  A
 * missing file is an empty scope; a broken one is logged and treated
 * as empty without being overwritten until the owner sets something.
 */
static GHashTable *
read_account_file(
	LfUiAddonHost *self,
	const gchar   *owner
){
	g_autofree gchar *file = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GHashTable) variables = NULL;
	YamlNode *root;
	YamlNode *section;
	YamlMapping *map;
	gsize length;
	guint i;

	variables = variables_new();
	file = owner_file_name(owner);
	path = g_build_filename(self->account_dir, file, NULL);
	if (!g_file_get_contents(path, &text, &length, NULL))
		return (GHashTable *)g_steal_pointer(&variables);

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &error))
		goto broken;
	root = yaml_parser_get_root(parser);
	if (root == NULL || yaml_node_get_node_type(root) != YAML_NODE_MAPPING) {
		g_set_error(&error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a mapping");
		goto broken;
	}
	section = yaml_mapping_get_member(yaml_node_get_mapping(root), "variables");
	if (section == NULL || yaml_node_get_node_type(section) == YAML_NODE_NULL)
		return (GHashTable *)g_steal_pointer(&variables);
	if (yaml_node_get_node_type(section) != YAML_NODE_MAPPING) {
		g_set_error(&error, LF_ERROR, LF_ERROR_INVALID_DATA, "'variables' is not a mapping");
		goto broken;
	}
	map = yaml_node_get_mapping(section);
	for (i = 0; i < yaml_mapping_get_size(map); i++) {
		const gchar *key;
		GVariant *value;

		key = yaml_mapping_get_key(map, i);
		value = value_from_yaml(yaml_mapping_get_value(map, i), path, key, &error);
		if (value == NULL || !is_valid_key(key)) {
			if (value != NULL)
				g_variant_unref(g_variant_ref_sink(value));
			if (error == NULL)
				g_set_error(&error, LF_ERROR, LF_ERROR_INVALID_DATA, "bad name '%s'", key);
			goto broken;
		}
		g_hash_table_replace(variables, g_strdup(key), g_variant_ref_sink(value));
	}
	return (GHashTable *)g_steal_pointer(&variables);

broken:
	g_message("addon %s: ignoring account variables %s: %s", owner, path,
	          error != NULL ? error->message : "unreadable");
	return variables_new();
}

/* the variables of @owner in @scope, created (and for accounts read) on demand */
static GHashTable *
scope_table(
	LfUiAddonHost  *self,
	const gchar    *owner,
	LfUiAddonScope  scope,
	gboolean        create
){
	GHashTable *table;

	if (scope == LF_UI_ADDON_SCOPE_CHARACTER) {
		table = (GHashTable *)g_hash_table_lookup(self->character, owner);
		if (table == NULL && create) {
			table = variables_new();
			g_hash_table_insert(self->character, g_strdup(owner), table);
		}
		return table;
	}
	table = (GHashTable *)g_hash_table_lookup(self->account, owner);
	if (table == NULL && !g_hash_table_contains(self->account_read, owner)) {
		table = read_account_file(self, owner);
		g_hash_table_add(self->account_read, g_strdup(owner));
		g_hash_table_insert(self->account, g_strdup(owner), table);
	}
	return table;
}

gboolean
lf_ui_addon_host_set_saved_variable(
	LfUiAddonHost   *self,
	const gchar     *id,
	LfUiAddonScope   scope,
	const gchar     *key,
	GVariant        *value,
	GError         **error
){
	g_autoptr(GVariant) held = NULL;
	GHashTable *table;
	Addon *addon;
	GPtrArray *allowed;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);

	/* a floating @value is consumed (also when it is refused), a full
	 * one gains a reference for the table */
	if (value != NULL)
		held = g_variant_ref_sink(value);
	if (!is_valid_key(key)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "saved variable names are 1..%d bytes of UTF-8", SAVED_KEY_MAX);
		return FALSE;
	}
	if (value != NULL && !is_saved_type(value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "saved variable %s: only strings, integers, numbers and booleans are kept "
		            "(got %s)", key, g_variant_get_type_string(value));
		return FALSE;
	}

	/* --- an addon that declares its variables may only use those --- */
	addon = find_addon(self, id);
	if (addon != NULL) {
		allowed = scope == LF_UI_ADDON_SCOPE_CHARACTER ? addon->character_names
		                                               : addon->account_names;
		if (allowed->len > 0 &&
		    !g_ptr_array_find_with_equal_func(allowed, key, g_str_equal, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "addon %s does not declare the %s variable '%s'", id,
			            lf_enum_to_nick(LF_TYPE_UI_ADDON_SCOPE, (gint)scope), key);
			return FALSE;
		}
	}

	table = scope_table(self, id, scope, TRUE);
	if (held == NULL)
		g_hash_table_remove(table, key);
	else
		g_hash_table_replace(table, g_strdup(key), g_steal_pointer(&held));
	if (scope == LF_UI_ADDON_SCOPE_ACCOUNT)
		g_hash_table_add(self->account_dirty, g_strdup(id));
	return TRUE;
}

GVariant *
lf_ui_addon_host_get_saved_variable(
	LfUiAddonHost  *self,
	const gchar    *id,
	LfUiAddonScope  scope,
	const gchar    *key
){
	GHashTable *table;
	GVariant *value;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);
	g_return_val_if_fail(id != NULL, NULL);

	if (key == NULL)
		return NULL;
	table = scope_table(self, id, scope, FALSE);
	value = table != NULL ? (GVariant *)g_hash_table_lookup(table, key) : NULL;
	return value != NULL ? g_variant_ref(value) : NULL;
}

gchar **
lf_ui_addon_host_list_saved_variables(
	LfUiAddonHost  *self,
	const gchar    *id,
	LfUiAddonScope  scope
){
	GHashTable *table;
	g_autoptr(GPtrArray) names = NULL;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);
	g_return_val_if_fail(id != NULL, NULL);

	names = g_ptr_array_new_with_free_func(g_free);
	table = scope_table(self, id, scope, FALSE);
	if (table != NULL) {
		g_hash_table_iter_init(&iter, table);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			g_ptr_array_add(names, g_strdup((const gchar *)key));
	}
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&names), FALSE);
}

/* one owner's table as a{sv} */
static GVariant *
table_to_variant(GHashTable *table)
{
	GVariantBuilder builder;
	g_autoptr(GList) keys = NULL;
	GList *l;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	keys = g_list_sort(g_hash_table_get_keys(table), (GCompareFunc)g_strcmp0);
	for (l = keys; l != NULL; l = l->next)
		g_variant_builder_add(&builder, "{sv}", (const gchar *)l->data,
		                      (GVariant *)g_hash_table_lookup(table, l->data));
	return g_variant_builder_end(&builder);
}

GVariant *
lf_ui_addon_host_save_character_variables(LfUiAddonHost *self)
{
	GVariantBuilder builder;
	g_autoptr(GList) owners = NULL;
	GList *l;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	owners = g_list_sort(g_hash_table_get_keys(self->character), (GCompareFunc)g_strcmp0);
	for (l = owners; l != NULL; l = l->next) {
		GHashTable *table;

		table = (GHashTable *)g_hash_table_lookup(self->character, l->data);
		if (g_hash_table_size(table) == 0)
			continue;
		g_variant_builder_add(&builder, "{sv}", (const gchar *)l->data, table_to_variant(table));
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_ui_addon_host_restore_character_variables(
	LfUiAddonHost  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GHashTable) restored = NULL;
	GVariantIter owners;
	const gchar *owner;
	GVariant *inner;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	/* --- validate into a fresh table --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "addon character variables: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	restored = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                 (GDestroyNotify)g_hash_table_unref);
	g_variant_iter_init(&owners, state);
	while (g_variant_iter_next(&owners, "{&sv}", &owner, &inner)) {
		g_autoptr(GVariant) dict = inner;
		g_autoptr(GHashTable) table = NULL;
		GVariantIter values;
		const gchar *key;
		GVariant *value;

		if (!g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "addon character variables of %s: expected a{sv}", owner);
			return FALSE;
		}
		table = variables_new();
		g_variant_iter_init(&values, dict);
		while (g_variant_iter_next(&values, "{&sv}", &key, &value)) {
			if (!is_valid_key(key) || !is_saved_type(value)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "addon character variable %s of %s: bad name or type %s", key,
				            owner, g_variant_get_type_string(value));
				g_variant_unref(value);
				return FALSE;
			}
			g_hash_table_replace(table, g_strdup(key), value);
		}
		g_hash_table_replace(restored, g_strdup(owner), g_steal_pointer(&table));
	}

	/* --- commit and tell the addons --- */
	g_hash_table_unref(self->character);
	self->character = (GHashTable *)g_steal_pointer(&restored);
	if (self->ui != NULL) {
		g_autoptr(LfHookEvent) args = NULL;

		args = lf_ui_args_new();
		lf_hook_event_set_string(args, "scope", "character");
		lf_ui_manager_fire_event(self->ui, LF_UI_EVENT_SAVED_VARIABLES_LOADED, args);
	}
	return TRUE;
}

void
lf_ui_addon_host_clear_character_variables(LfUiAddonHost *self)
{
	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));

	g_hash_table_remove_all(self->character);
}

/* writes one owner's account file atomically */
static gboolean
write_account_file(
	LfUiAddonHost  *self,
	const gchar    *owner,
	GError        **error
){
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlMapping) variables = NULL;
	g_autoptr(YamlNode) root_node = NULL;
	g_autoptr(YamlNode) variables_node = NULL;
	g_autoptr(YamlNode) version = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autoptr(GList) keys = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *path = NULL;
	GHashTable *table;
	GList *l;
	gsize length;

	table = (GHashTable *)g_hash_table_lookup(self->account, owner);
	if (table == NULL)
		return TRUE;
	variables = yaml_mapping_new();
	keys = g_list_sort(g_hash_table_get_keys(table), (GCompareFunc)g_strcmp0);
	for (l = keys; l != NULL; l = l->next) {
		g_autoptr(YamlNode) node = NULL;

		node = value_to_yaml((GVariant *)g_hash_table_lookup(table, l->data));
		yaml_mapping_set_member(variables, (const gchar *)l->data, node);
	}
	root = yaml_mapping_new();
	version = yaml_node_new_string("1");
	yaml_mapping_set_member(root, "version", version);
	variables_node = yaml_node_new_mapping(variables);
	yaml_mapping_set_member(root, "variables", variables_node);
	root_node = yaml_node_new_mapping(root);

	generator = yaml_generator_new();
	yaml_generator_set_root(generator, root_node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	if (g_mkdir_with_parents(self->account_dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", self->account_dir);
		return FALSE;
	}
	file = owner_file_name(owner);
	path = g_build_filename(self->account_dir, file, NULL);
	return g_file_set_contents(path, data, (gssize)length, error);
}

gboolean
lf_ui_addon_host_write_account_variables(
	LfUiAddonHost  *self,
	const gchar    *id,
	GError        **error
){
	g_autoptr(GList) owners = NULL;
	GList *l;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	if (id != NULL) {
		if (!g_hash_table_contains(self->account_dirty, id))
			return TRUE;
		if (!write_account_file(self, id, error))
			return FALSE;
		g_hash_table_remove(self->account_dirty, id);
		return TRUE;
	}
	owners = g_hash_table_get_keys(self->account_dirty);
	for (l = owners; l != NULL; l = l->next) {
		if (!write_account_file(self, (const gchar *)l->data, error))
			return FALSE;
	}
	g_hash_table_remove_all(self->account_dirty);
	return TRUE;
}

/* the save-game section: the host through a weak reference */
static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	g_autoptr(LfUiAddonHost) host = NULL;

	(void)error;
	host = (LfUiAddonHost *)g_weak_ref_get((GWeakRef *)user_data);
	if (host == NULL)
		return g_variant_new("a{sv}", NULL);
	return lf_ui_addon_host_save_character_variables(host);
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(LfUiAddonHost) host = NULL;

	host = (LfUiAddonHost *)g_weak_ref_get((GWeakRef *)user_data);
	if (host == NULL)
		return TRUE;
	return lf_ui_addon_host_restore_character_variables(host, state, error);
}

gboolean
lf_ui_addon_host_attach_save_game(
	LfUiAddonHost *self,
	LfSaveGame    *save_game
){
	GWeakRef *ref;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(LF_IS_SAVE_GAME(save_game), FALSE);

	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, self);
	if (lf_save_game_register_section(save_game, LF_UI_ADDON_SAVE_SECTION, LF_SAVE_VERSION_UI_ADDONS,
	                                  section_save,
	                                  section_load, ref, weak_ref_free))
		return TRUE;
	/* refused (the section exists): the save game did not take the ref */
	weak_ref_free(ref);
	return FALSE;
}

/* =========================================================================
 * Enable state
 * ========================================================================= */

/* reads addons.yaml (`disabled: [ids]`) once */
static void
read_user_disabled(LfUiAddonHost *self)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(YamlParser) parser = NULL;
	YamlNode *root;
	YamlNode *list;
	gsize length;
	guint i;

	if (self->user_disabled_read)
		return;
	self->user_disabled_read = TRUE;
	path = g_build_filename(self->account_dir, ENABLE_FILE, NULL);
	if (!g_file_get_contents(path, &text, &length, NULL))
		return;
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, NULL))
		goto broken;
	root = yaml_parser_get_root(parser);
	if (root == NULL || yaml_node_get_node_type(root) != YAML_NODE_MAPPING)
		goto broken;
	list = yaml_mapping_get_member(yaml_node_get_mapping(root), "disabled");
	if (list == NULL || yaml_node_get_node_type(list) == YAML_NODE_NULL)
		return;
	if (yaml_node_get_node_type(list) != YAML_NODE_SEQUENCE)
		goto broken;
	for (i = 0; i < yaml_sequence_get_length(yaml_node_get_sequence(list)); i++) {
		YamlNode *element;

		element = yaml_sequence_get_element(yaml_node_get_sequence(list), i);
		if (yaml_node_get_node_type(element) == YAML_NODE_SCALAR)
			g_hash_table_add(self->user_disabled, g_strdup(yaml_node_get_scalar(element)));
	}
	return;

broken:
	g_message("ui addons: ignoring %s (expected 'disabled: [ids]')", path);
}

static gboolean
write_user_disabled(
	LfUiAddonHost  *self,
	GError        **error
){
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlSequence) list = NULL;
	g_autoptr(YamlNode) list_node = NULL;
	g_autoptr(YamlNode) root_node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autoptr(GList) ids = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *path = NULL;
	GList *l;
	gsize length;

	list = yaml_sequence_new();
	ids = g_list_sort(g_hash_table_get_keys(self->user_disabled), (GCompareFunc)g_strcmp0);
	for (l = ids; l != NULL; l = l->next) {
		g_autoptr(YamlNode) node = NULL;

		node = yaml_node_new_string((const gchar *)l->data);
		yaml_sequence_add_element(list, node);
	}
	root = yaml_mapping_new();
	list_node = yaml_node_new_sequence(list);
	yaml_mapping_set_member(root, "disabled", list_node);
	root_node = yaml_node_new_mapping(root);
	generator = yaml_generator_new();
	yaml_generator_set_root(generator, root_node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	if (g_mkdir_with_parents(self->account_dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", self->account_dir);
		return FALSE;
	}
	path = g_build_filename(self->account_dir, ENABLE_FILE, NULL);
	return g_file_set_contents(path, data, (gssize)length, error);
}

static gboolean
is_switched_off(
	LfUiAddonHost *self,
	const gchar   *id
){
	read_user_disabled(self);
	return g_ptr_array_find_with_equal_func(self->config_disabled, id, g_str_equal, NULL) ||
	       g_hash_table_contains(self->user_disabled, id);
}

/*
 * read_config:
 * `ui.addons.enabled` / `ui.addons.disabled` when this build's LfConfig
 * has them, plus `mods.disabled` (an addon is a mod).
 */
static void
read_config(LfUiAddonHost *self)
{
	GObjectClass *klass;
	g_auto(GStrv) mods_disabled = NULL;
	g_auto(GStrv) addons_disabled = NULL;
	guint i;

	klass = G_OBJECT_GET_CLASS(self->config);
	g_ptr_array_set_size(self->config_disabled, 0);
	if (g_object_class_find_property(klass, "ui-addons-enabled") != NULL)
		g_object_get(self->config, "ui-addons-enabled", &self->enabled, NULL);
	if (g_object_class_find_property(klass, "ui-addons-disabled") != NULL)
		g_object_get(self->config, "ui-addons-disabled", &addons_disabled, NULL);
	if (g_object_class_find_property(klass, "mods-disabled") != NULL)
		g_object_get(self->config, "mods-disabled", &mods_disabled, NULL);
	for (i = 0; addons_disabled != NULL && addons_disabled[i] != NULL; i++)
		g_ptr_array_add(self->config_disabled, g_strdup(addons_disabled[i]));
	for (i = 0; mods_disabled != NULL && mods_disabled[i] != NULL; i++)
		g_ptr_array_add(self->config_disabled, g_strdup(mods_disabled[i]));
}

/* =========================================================================
 * Discovery
 * ========================================================================= */

/* a manifest value as a list of strings: "a, b", ["a", "b"] */
static gboolean
variant_string_list(
	GVariant     *value,
	const gchar  *key,
	GPtrArray    *out,
	GError      **error
){
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
		g_auto(GStrv) parts = NULL;
		guint i;

		parts = g_strsplit(g_variant_get_string(value, NULL), ",", -1);
		for (i = 0; parts[i] != NULL; i++) {
			g_strstrip(parts[i]);
			if (parts[i][0] != '\0')
				g_ptr_array_add(out, g_strdup(parts[i]));
		}
		return TRUE;
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE("av"))) {
		GVariantIter iter;
		GVariant *element;

		g_variant_iter_init(&iter, value);
		while (g_variant_iter_next(&iter, "v", &element)) {
			g_autoptr(GVariant) owned = element;

			if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_STRING) ||
			    g_variant_get_string(owned, NULL)[0] == '\0') {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "ui.%s must list strings", key);
				return FALSE;
			}
			g_ptr_array_add(out, g_strdup(g_variant_get_string(owned, NULL)));
		}
		return TRUE;
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE("ms")))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ui.%s must be a string or a list", key);
	return FALSE;
}

/* the scalar text of a manifest value, NULL otherwise */
static const gchar *
variant_text(GVariant *value)
{
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
		return g_variant_get_string(value, NULL);
	return NULL;
}

/*
 * parse_ui_section:
 * The `ui:` mapping of a manifest.  Unknown keys are errors; every path
 * must stay inside the addon directory and exist.
 */
static gboolean
parse_ui_section(
	Addon        *addon,
	GVariant     *ui,
	GError      **error
){
	GVariantIter iter;
	const gchar *key;
	GVariant *raw;
	guint i;

	if (!g_variant_is_of_type(ui, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "'ui' must be a mapping");
		return FALSE;
	}
	g_variant_iter_init(&iter, ui);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &raw)) {
		g_autoptr(GVariant) value = raw;
		const gchar *text;

		text = variant_text(value);
		if (g_strcmp0(key, "title") == 0) {
			if (text == NULL)
				goto not_scalar;
			g_free(addon->title);
			addon->title = g_strdup(text);
		} else if (g_strcmp0(key, "interface") == 0) {
			gint64 version;

			if (text == NULL ||
			    !g_ascii_string_to_signed(text, 10, 1, G_MAXINT, &version, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "ui.interface must be a positive integer");
				return FALSE;
			}
			if (version > LF_UI_ADDON_INTERFACE_VERSION) {
				g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
				            "needs addon interface %" G_GINT64_FORMAT ", this librefall has %d",
				            version, LF_UI_ADDON_INTERFACE_VERSION);
				return FALSE;
			}
		} else if (g_strcmp0(key, "load-on-demand") == 0) {
			if (text == NULL || (g_strcmp0(text, "true") != 0 && g_strcmp0(text, "false") != 0)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "ui.load-on-demand must be true or false");
				return FALSE;
			}
			addon->load_on_demand = g_strcmp0(text, "true") == 0;
		} else if (g_strcmp0(key, "frames") == 0) {
			if (!variant_string_list(value, key, addon->frames, error))
				return FALSE;
		} else if (g_strcmp0(key, "scripts") == 0) {
			if (!variant_string_list(value, key, addon->scripts, error))
				return FALSE;
		} else if (g_strcmp0(key, "dependencies") == 0) {
			if (!variant_string_list(value, key, addon->dependencies, error))
				return FALSE;
		} else if (g_strcmp0(key, "optional-dependencies") == 0) {
			if (!variant_string_list(value, key, addon->optional, error))
				return FALSE;
		} else if (g_strcmp0(key, "saved-variables") == 0) {
			if (!variant_string_list(value, key, addon->account_names, error))
				return FALSE;
		} else if (g_strcmp0(key, "saved-variables-per-character") == 0) {
			if (!variant_string_list(value, key, addon->character_names, error))
				return FALSE;
		} else {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "unknown key ui.%s (title, interface, frames, scripts, dependencies, "
			            "optional-dependencies, load-on-demand, saved-variables, "
			            "saved-variables-per-character)", key);
			return FALSE;
		}
		continue;

not_scalar:
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ui.%s must be a string", key);
		return FALSE;
	}

	/* --- files exist and stay inside the addon --- */
	for (i = 0; i < addon->frames->len + addon->scripts->len; i++) {
		const gchar *relative;
		g_autofree gchar *path = NULL;

		relative = i < addon->frames->len
		           ? (const gchar *)g_ptr_array_index(addon->frames, i)
		           : (const gchar *)g_ptr_array_index(addon->scripts, i - addon->frames->len);
		if (!is_safe_relative(relative)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "'%s' must be a relative path inside the addon", relative);
			return FALSE;
		}
		path = g_build_filename(addon->dir, relative, NULL);
		if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "'%s' does not exist", relative);
			return FALSE;
		}
	}
	for (i = 0; i < addon->dependencies->len; i++) {
		if (g_strcmp0(g_ptr_array_index(addon->dependencies, i), addon->id) == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an addon cannot depend on itself");
			return FALSE;
		}
	}
	return TRUE;
}

/* TRUE when the raw manifest text has a top-level `ui:` key */
static gboolean
text_has_ui_section(const gchar *path)
{
	g_autofree gchar *text = NULL;
	g_auto(GStrv) lines = NULL;
	guint i;

	if (!g_file_get_contents(path, &text, NULL, NULL))
		return FALSE;
	lines = g_strsplit(text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix(lines[i], "ui:"))
			return TRUE;
	}
	return FALSE;
}

/* adds a failed addon named after @dir_name */
static void
add_failed(
	LfUiAddonHost *self,
	const gchar   *id,
	const gchar   *dir,
	const gchar   *message
){
	Addon *addon;

	addon = addon_new(id, dir);
	addon->failed = TRUE;
	addon->error = g_strdup(message);
	g_message("ui addon %s: %s", id, message);
	g_ptr_array_add(self->addons, addon);
	g_hash_table_insert(self->by_id, addon->id, addon);
}

/* one candidate directory */
static void
discover_dir(
	LfUiAddonHost *self,
	const gchar   *dir,
	const gchar   *dir_name
){
	g_autofree gchar *manifest_path = NULL;
	g_autoptr(LrgModManifest) manifest = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) ui = NULL;
	GVariant *extra;
	Addon *addon;
	const gchar *id;

	manifest_path = g_build_filename(dir, "mod.yaml", NULL);
	if (!g_file_test(manifest_path, G_FILE_TEST_IS_REGULAR))
		return;
	manifest = lrg_mod_manifest_new_from_file(manifest_path, &error);
	if (manifest == NULL) {
		/* a broken manifest is an addon's problem only when it has a ui: section */
		if (text_has_ui_section(manifest_path) && !g_hash_table_contains(self->by_id, dir_name))
			add_failed(self, dir_name, dir, error != NULL ? error->message : "bad manifest");
		return;
	}
	extra = lrg_mod_manifest_get_extra(manifest);
	ui = extra != NULL ? g_variant_lookup_value(extra, "ui", NULL) : NULL;
	if (ui == NULL)
		return;
	id = lrg_mod_manifest_get_id(manifest);
	if (g_hash_table_contains(self->by_id, id)) {
		g_debug("ui addon %s: %s ignored, the first one found wins", id, dir);
		return;
	}

	addon = addon_new(id, dir);
	addon->version = g_strdup(lrg_mod_manifest_get_version(manifest));
	addon->title = g_strdup(lrg_mod_manifest_get_name(manifest) != NULL
	                        ? lrg_mod_manifest_get_name(manifest) : id);
	if (!parse_ui_section(addon, ui, &error)) {
		addon->failed = TRUE;
		addon->error = g_strdup(error->message);
		g_message("ui addon %s: %s", id, error->message);
	}
	g_ptr_array_add(self->addons, addon);
	g_hash_table_insert(self->by_id, addon->id, addon);
}

guint
lf_ui_addon_host_discover(
	LfUiAddonHost  *self,
	GError        **error
){
	guint readable;
	guint i;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), 0);

	lf_ui_addon_host_unload_all(self);
	g_hash_table_remove_all(self->by_id);
	g_ptr_array_set_size(self->addons, 0);
	read_config(self);

	readable = 0;
	for (i = 0; i < self->search_paths->len; i++) {
		const gchar *root;
		g_autoptr(GDir) handle = NULL;
		g_autoptr(GPtrArray) names = NULL;
		const gchar *entry;
		guint j;

		root = (const gchar *)g_ptr_array_index(self->search_paths, i);
		handle = g_dir_open(root, 0, NULL);
		if (handle == NULL)
			continue;
		readable++;

		/* sorted, so discovery order does not depend on the file system */
		names = g_ptr_array_new_with_free_func(g_free);
		while ((entry = g_dir_read_name(handle)) != NULL)
			g_ptr_array_add(names, g_strdup(entry));
		g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
		for (j = 0; j < names->len; j++) {
			g_autofree gchar *dir = NULL;

			dir = g_build_filename(root, (const gchar *)g_ptr_array_index(names, j), NULL);
			if (g_file_test(dir, G_FILE_TEST_IS_DIR))
				discover_dir(self, dir, (const gchar *)g_ptr_array_index(names, j));
		}
	}
	if (readable == 0 && self->search_paths->len > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no addon search path is readable");
		return 0;
	}
	return self->addons->len;
}

/* =========================================================================
 * Loading and unloading
 * ========================================================================= */

/* marks @addon failed with @message (kept until the next discovery) */
static void
fail_addon(
	Addon       *addon,
	const gchar *message
){
	g_free(addon->error);
	addon->error = g_strdup(message);
	addon->failed = TRUE;
	g_message("ui addon %s failed: %s", addon->id, message);
}

/* fires an addon lifecycle UI event */
static void
fire_addon_event(
	LfUiAddonHost *self,
	const gchar   *event,
	const gchar   *id
){
	g_autoptr(LfHookEvent) args = NULL;

	if (self->ui == NULL)
		return;
	args = lf_ui_args_new();
	lf_hook_event_set_string(args, "addon", id);
	lf_ui_manager_fire_event(self->ui, event, args);
}

/*
 * release_owner:
 * Everything registered under @owner: replacements restored first (the
 * original frames go home before the replacement frames die), then
 * frames, bindings, templates and hook handlers.
 */
static void
release_owner(
	LfUiAddonHost *self,
	const gchar   *owner
){
	remove_replacements(self, owner);
	if (self->ui != NULL)
		lf_ui_manager_destroy_owner(self->ui, owner);
	remove_bindings(self, owner);
	remove_templates(self, owner);
	lf_hook_bus_disconnect_owner(self->hooks, owner);
}

/* drops the addon's context and API */
static void
drop_scripting(Addon *addon)
{
	if (addon->api != NULL)
		g_object_set_data(G_OBJECT(addon->api), LF_UI_ADDON_HOST_API_KEY, NULL);
	g_clear_object(&addon->api);
	if (addon->scripting != NULL)
		lrg_scripting_reset(addon->scripting);
	g_clear_object(&addon->scripting);
}

/*
 * create_scripting:
 * One context for all of the addon's scripts: the backend of the first
 * script's extension; every other script must use the same language.
 */
static gboolean
create_scripting(
	LfUiAddonHost  *self,
	Addon          *addon,
	GError        **error
){
	LrgScriptingManager *manager;
	LrgScriptLanguage language;
	guint i;

	manager = lrg_scripting_manager_get_default();
	language = lrg_scripting_manager_language_for_path(manager,
		(const gchar *)g_ptr_array_index(addon->scripts, 0));
	for (i = 1; i < addon->scripts->len; i++) {
		if (lrg_scripting_manager_language_for_path(manager,
		        (const gchar *)g_ptr_array_index(addon->scripts, i)) != language) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "all scripts of an addon share one language ('%s' differs)",
			            (const gchar *)g_ptr_array_index(addon->scripts, i));
			return FALSE;
		}
	}
	if (language != LRG_SCRIPT_LANGUAGE_LUA && language != LRG_SCRIPT_LANGUAGE_PYTHON &&
	    language != LRG_SCRIPT_LANGUAGE_GJS && language != LRG_SCRIPT_LANGUAGE_CRISPY) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "unknown script type '%s' (.lua, .py, .js or .c)",
		            (const gchar *)g_ptr_array_index(addon->scripts, 0));
		return FALSE;
	}
	if (!lrg_scripting_manager_is_available(manager, language)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s scripting is not available in this build",
		            lrg_scripting_manager_get_display_name(manager, language));
		return FALSE;
	}
	addon->scripting = lrg_scripting_manager_create_context(manager, language);
	if (addon->scripting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "could not create a %s context",
		            lrg_scripting_manager_get_display_name(manager, language));
		return FALSE;
	}
	lrg_scripting_add_search_path(addon->scripting, addon->dir);
	prepare_crispy(addon->scripting);

	addon->api = lf_script_api_new(self->hooks, self->config, addon->id);
	g_object_set_data(G_OBJECT(addon->api), LF_UI_ADDON_HOST_API_KEY, self);
	if (self->session != NULL)
		lf_script_api_set_session(addon->api, self->session);
	if (self->game != NULL)
		lf_script_api_set_game(addon->api, self->game);
	return lf_script_api_install(addon->api, addon->scripting, error);
}

/*
 * do_load:
 * Scripts first (frame files name their functions), then frame files:
 * every file's templates registered before any frame is built, so files
 * may use each other's templates.
 */
static gboolean
do_load(
	LfUiAddonHost  *self,
	Addon          *addon,
	GError        **error
){
	g_autoptr(GPtrArray) frames = NULL;
	g_autofree gchar *previous_owner = NULL;
	gboolean ok;
	guint i;

	if (self->ui == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "the UI manager is gone");
		return FALSE;
	}
	previous_owner = g_strdup(lf_hook_bus_get_default_owner(self->hooks));
	lf_hook_bus_set_default_owner(self->hooks, addon->id);
	addon->loaded = TRUE;
	ok = TRUE;

	/* --- scripts --- */
	if (addon->scripts->len > 0)
		ok = create_scripting(self, addon, error);
	for (i = 0; ok && i < addon->scripts->len; i++) {
		g_autofree gchar *path = NULL;

		path = g_build_filename(addon->dir, (const gchar *)g_ptr_array_index(addon->scripts, i),
		                        NULL);
		ok = lrg_scripting_load_file(addon->scripting, path, error);
		if (!ok)
			g_prefix_error(error, "%s: ", (const gchar *)g_ptr_array_index(addon->scripts, i));
	}
	if (ok && addon->scripting != NULL &&
	    lrg_scripting_has_function(addon->scripting, LRG_MOD_HOOK_INIT))
		ok = lrg_scripting_call_function(addon->scripting, LRG_MOD_HOOK_INIT, NULL, 0, NULL,
		                                 error);

	/* --- frame files --- */
	frames = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ui_spec_free);
	for (i = 0; ok && i < addon->frames->len; i++) {
		const gchar *relative;
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;
		gsize length;

		relative = (const gchar *)g_ptr_array_index(addon->frames, i);
		path = g_build_filename(addon->dir, relative, NULL);
		ok = g_file_get_contents(path, &text, &length, error) &&
		     parse_frames_text(self, addon->id, text, (gssize)length, relative, frames, error);
	}
	if (ok)
		ok = build_frames(self, addon->id, frames, error);

	lf_hook_bus_set_default_owner(self->hooks, previous_owner);
	if (!ok) {
		release_owner(self, addon->id);
		drop_scripting(addon);
		addon->loaded = FALSE;
		return FALSE;
	}
	g_ptr_array_add(self->load_order, g_strdup(addon->id));
	fire_addon_event(self, LF_UI_EVENT_ADDON_LOADED, addon->id);
	return TRUE;
}

/* load with dependencies; @visiting detects cycles */
static gboolean
load_recursive(
	LfUiAddonHost  *self,
	Addon          *addon,
	GHashTable     *visiting,
	GError        **error
){
	guint i;

	if (addon->loaded)
		return TRUE;
	if (addon->failed) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s failed: %s", addon->id,
		            addon->error != NULL ? addon->error : "unknown error");
		return FALSE;
	}
	if (is_switched_off(self, addon->id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s is disabled", addon->id);
		return FALSE;
	}
	if (g_hash_table_contains(visiting, addon->id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "dependency cycle through %s", addon->id);
		return FALSE;
	}
	g_hash_table_add(visiting, addon->id);

	/* --- required dependencies --- */
	for (i = 0; i < addon->dependencies->len; i++) {
		const gchar *dep_id;
		Addon *dep;
		g_autoptr(GError) dep_error = NULL;
		g_autofree gchar *message = NULL;

		dep_id = (const gchar *)g_ptr_array_index(addon->dependencies, i);
		dep = find_addon(self, dep_id);
		if (dep == NULL)
			message = g_strdup_printf("missing dependency %s", dep_id);
		else if (!load_recursive(self, dep, visiting, &dep_error))
			message = g_strdup_printf("dependency %s: %s", dep_id, dep_error->message);
		if (message != NULL) {
			g_hash_table_remove(visiting, addon->id);
			fail_addon(addon, message);
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: %s", addon->id, message);
			return FALSE;
		}
	}

	/* --- optional dependencies: best effort, only ordering --- */
	for (i = 0; i < addon->optional->len; i++) {
		Addon *dep;
		g_autoptr(GError) ignored = NULL;

		dep = find_addon(self, (const gchar *)g_ptr_array_index(addon->optional, i));
		if (dep != NULL && !dep->failed && !is_switched_off(self, dep->id) &&
		    !g_hash_table_contains(visiting, dep->id))
			load_recursive(self, dep, visiting, &ignored);
	}

	g_hash_table_remove(visiting, addon->id);
	{
		g_autoptr(GError) local = NULL;

		if (!do_load(self, addon, &local)) {
			fail_addon(addon, local->message);
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: %s", addon->id, local->message);
			return FALSE;
		}
	}
	return TRUE;
}

gboolean
lf_ui_addon_host_load_addon(
	LfUiAddonHost  *self,
	const gchar    *id,
	GError        **error
){
	g_autoptr(GHashTable) visiting = NULL;
	Addon *addon;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);

	addon = find_addon(self, id);
	if (addon == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no addon '%s'", id);
		return FALSE;
	}
	if (addon->loaded)
		return TRUE;
	if (!self->enabled) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "UI addons are disabled (ui.addons.enabled)");
		return FALSE;
	}
	visiting = g_hash_table_new(g_str_hash, g_str_equal);
	return load_recursive(self, addon, visiting, error);
}

gboolean
lf_ui_addon_host_load_all(
	LfUiAddonHost  *self,
	GError        **error
){
	g_autoptr(GString) summary = NULL;
	guint failures;
	guint i;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	g_ptr_array_set_size(self->failures, 0);
	if (!self->enabled)
		return TRUE;
	summary = g_string_new(NULL);
	failures = 0;
	for (i = 0; i < self->addons->len; i++) {
		Addon *addon;
		g_autoptr(GError) local = NULL;

		addon = (Addon *)g_ptr_array_index(self->addons, i);
		if (addon->loaded || addon->load_on_demand || is_switched_off(self, addon->id))
			continue;
		if (addon->failed) {
			g_set_error(&local, LF_ERROR, LF_ERROR_FAILED, "%s: %s", addon->id,
			            addon->error != NULL ? addon->error : "failed");
		} else {
			g_autoptr(GHashTable) visiting = NULL;

			visiting = g_hash_table_new(g_str_hash, g_str_equal);
			if (load_recursive(self, addon, visiting, &local))
				continue;
		}
		g_string_append_printf(summary, "%s%s", failures > 0 ? "; " : "", local->message);
		g_ptr_array_add(self->failures, g_steal_pointer(&local));
		failures++;
	}
	if (failures > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%u UI addon(s) failed: %s", failures,
		            summary->str);
		return FALSE;
	}
	return TRUE;
}

/* TRUE when loaded addon @addon requires @id */
static gboolean
requires(
	Addon       *addon,
	const gchar *id
){
	return g_ptr_array_find_with_equal_func(addon->dependencies, id, g_str_equal, NULL);
}

gboolean
lf_ui_addon_host_unload_addon(
	LfUiAddonHost *self,
	const gchar   *id
){
	Addon *addon;
	g_autoptr(GError) error = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);

	addon = find_addon(self, id);
	if (addon == NULL || !addon->loaded)
		return FALSE;

	/* --- dependents first, latest loaded first; rescan after each --- */
	for (;;) {
		Addon *dependent;

		dependent = NULL;
		for (i = self->load_order->len; i > 0 && dependent == NULL; i--) {
			Addon *other;

			other = find_addon(self, (const gchar *)g_ptr_array_index(self->load_order, i - 1));
			if (other != NULL && other != addon && other->loaded && requires(other, id))
				dependent = other;
		}
		if (dependent == NULL)
			break;
		lf_ui_addon_host_unload_addon(self, dependent->id);
	}

	fire_addon_event(self, LF_UI_EVENT_ADDON_UNLOADED, addon->id);
	if (!lf_ui_addon_host_write_account_variables(self, addon->id, &error))
		g_message("ui addon %s: account variables not written: %s", addon->id, error->message);
	release_owner(self, addon->id);
	drop_scripting(addon);
	addon->loaded = FALSE;
	for (i = 0; i < self->load_order->len; i++) {
		if (g_strcmp0(g_ptr_array_index(self->load_order, i), addon->id) == 0) {
			g_ptr_array_remove_index(self->load_order, i);
			break;
		}
	}
	return TRUE;
}

void
lf_ui_addon_host_unload_all(LfUiAddonHost *self)
{
	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));

	while (self->load_order->len > 0) {
		g_autofree gchar *id = NULL;

		id = g_strdup((const gchar *)g_ptr_array_index(self->load_order,
		                                                self->load_order->len - 1));
		if (!lf_ui_addon_host_unload_addon(self, id))
			g_ptr_array_remove_index(self->load_order, self->load_order->len - 1);
	}
}

/* =========================================================================
 * Queries and enable state
 * ========================================================================= */

gchar **
lf_ui_addon_host_list_addons(LfUiAddonHost *self)
{
	gchar **ids;
	guint i;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	ids = g_new0(gchar *, self->addons->len + 1);
	for (i = 0; i < self->addons->len; i++)
		ids[i] = g_strdup(((Addon *)g_ptr_array_index(self->addons, i))->id);
	return ids;
}

LfUiAddonState
lf_ui_addon_host_get_state(
	LfUiAddonHost *self,
	const gchar   *id
){
	Addon *addon;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), LF_UI_ADDON_STATE_FAILED);

	addon = find_addon(self, id);
	if (addon == NULL)
		return LF_UI_ADDON_STATE_FAILED;
	if (addon->loaded)
		return LF_UI_ADDON_STATE_LOADED;
	if (addon->failed)
		return LF_UI_ADDON_STATE_FAILED;
	if (!self->enabled || is_switched_off(self, id))
		return LF_UI_ADDON_STATE_DISABLED;
	return LF_UI_ADDON_STATE_DISCOVERED;
}

gboolean
lf_ui_addon_host_get_addon_info(
	LfUiAddonHost  *self,
	const gchar    *id,
	const gchar   **out_title,
	const gchar   **out_version,
	const gchar   **out_error,
	gboolean       *out_load_on_demand
){
	Addon *addon;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	addon = find_addon(self, id);
	if (out_title != NULL)
		*out_title = addon != NULL ? addon->title : NULL;
	if (out_version != NULL)
		*out_version = addon != NULL ? addon->version : NULL;
	if (out_error != NULL)
		*out_error = addon != NULL ? addon->error : NULL;
	if (out_load_on_demand != NULL)
		*out_load_on_demand = addon != NULL && addon->load_on_demand;
	return addon != NULL;
}

gchar **
lf_ui_addon_host_get_dependencies(
	LfUiAddonHost *self,
	const gchar   *id,
	gboolean       optional
){
	Addon *addon;
	GPtrArray *list;
	gchar **ids;
	guint i;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	addon = find_addon(self, id);
	if (addon == NULL)
		return NULL;
	list = optional ? addon->optional : addon->dependencies;
	ids = g_new0(gchar *, list->len + 1);
	for (i = 0; i < list->len; i++)
		ids[i] = g_strdup((const gchar *)g_ptr_array_index(list, i));
	return ids;
}

gboolean
lf_ui_addon_host_set_addon_enabled(
	LfUiAddonHost  *self,
	const gchar    *id,
	gboolean        enabled,
	GError        **error
){
	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);

	if (find_addon(self, id) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no addon '%s'", id);
		return FALSE;
	}
	read_user_disabled(self);
	if (enabled) {
		if (g_ptr_array_find_with_equal_func(self->config_disabled, id, g_str_equal, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "%s is disabled by configuration (ui.addons.disabled / mods.disabled)",
			            id);
			return FALSE;
		}
		if (!g_hash_table_remove(self->user_disabled, id))
			return TRUE;
	} else {
		if (!g_hash_table_add(self->user_disabled, g_strdup(id)))
			return TRUE;
		lf_ui_addon_host_unload_addon(self, id);
	}
	return write_user_disabled(self, error);
}

gboolean
lf_ui_addon_host_is_addon_enabled(
	LfUiAddonHost *self,
	const gchar   *id
){
	Addon *addon;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	addon = find_addon(self, id);
	return addon != NULL && self->enabled && !is_switched_off(self, id);
}

gpointer
lf_ui_addon_host_get_scripting(
	LfUiAddonHost *self,
	const gchar   *id
){
	Addon *addon;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	addon = find_addon(self, id);
	return addon != NULL && addon->loaded ? addon->scripting : NULL;
}

/* =========================================================================
 * Configuration and context
 * ========================================================================= */

void
lf_ui_addon_host_add_search_path(
	LfUiAddonHost *self,
	const gchar   *path
){
	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));
	g_return_if_fail(path != NULL);

	if (!g_ptr_array_find_with_equal_func(self->search_paths, path, g_str_equal, NULL))
		g_ptr_array_add(self->search_paths, g_strdup(path));
}

/*
 * lf_ui_addon_host_add_bundled_search_paths:
 * The shipped addons (data/mods/example-ui-addon) load in a default
 * run: install-data copies data/mods to $(datadir)/librefall/mods, and
 * a development build also finds them in its source tree, as
 * lf_config_find_yaml() finds data/config.yaml.
 */
void
lf_ui_addon_host_add_bundled_search_paths(LfUiAddonHost *self)
{
	g_autofree gchar *installed = NULL;

	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));

	installed = g_build_filename(lf_fs_get_install_data_dir(), "librefall", "mods", NULL);
	if (g_file_test(installed, G_FILE_TEST_IS_DIR))
		lf_ui_addon_host_add_search_path(self, installed);
#ifdef LF_DEV_PROJECT_DIR
	{
		g_autofree gchar *tree = NULL;

		tree = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
		if (g_file_test(tree, G_FILE_TEST_IS_DIR))
			lf_ui_addon_host_add_search_path(self, tree);
	}
#endif
}

gchar **
lf_ui_addon_host_get_search_paths(LfUiAddonHost *self)
{
	gchar **paths;
	guint i;

	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	paths = g_new0(gchar *, self->search_paths->len + 1);
	for (i = 0; i < self->search_paths->len; i++)
		paths[i] = g_strdup((const gchar *)g_ptr_array_index(self->search_paths, i));
	return paths;
}

const gchar *
lf_ui_addon_host_get_account_dir(LfUiAddonHost *self)
{
	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	return self->account_dir;
}

void
lf_ui_addon_host_set_account_dir(
	LfUiAddonHost *self,
	const gchar   *dir
){
	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));
	g_return_if_fail(dir != NULL);

	if (self->load_order->len > 0) {
		g_warning("lf_ui_addon_host_set_account_dir: addons are loaded; unload them first");
		return;
	}
	g_free(self->account_dir);
	self->account_dir = g_strdup(dir);
	g_hash_table_remove_all(self->account);
	g_hash_table_remove_all(self->account_read);
	g_hash_table_remove_all(self->account_dirty);
	g_hash_table_remove_all(self->user_disabled);
	self->user_disabled_read = FALSE;
}

void
lf_ui_addon_host_set_enabled(
	LfUiAddonHost *self,
	gboolean       enabled
){
	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));

	self->enabled = enabled;
}

gboolean
lf_ui_addon_host_get_enabled(LfUiAddonHost *self)
{
	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), FALSE);

	return self->enabled;
}

void
lf_ui_addon_host_set_disabled(
	LfUiAddonHost       *self,
	const gchar * const *ids
){
	guint i;

	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));

	g_ptr_array_set_size(self->config_disabled, 0);
	for (i = 0; ids != NULL && ids[i] != NULL; i++)
		g_ptr_array_add(self->config_disabled, g_strdup(ids[i]));
}

void
lf_ui_addon_host_set_session(
	LfUiAddonHost *self,
	LfSession     *session
){
	guint i;

	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (self->session != session) {
		if (self->session != NULL)
			g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = session;
		if (session != NULL)
			g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	}
	for (i = 0; i < self->addons->len; i++) {
		Addon *addon;

		addon = (Addon *)g_ptr_array_index(self->addons, i);
		if (addon->api != NULL)
			lf_script_api_set_session(addon->api, session);
	}
}

void
lf_ui_addon_host_set_game(
	LfUiAddonHost *self,
	LfGame        *game
){
	guint i;

	g_return_if_fail(LF_IS_UI_ADDON_HOST(self));
	g_return_if_fail(game == NULL || LF_IS_GAME(game));

	if (self->game != game) {
		if (self->game != NULL)
			g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
		self->game = game;
		if (game != NULL)
			g_object_add_weak_pointer(G_OBJECT(game), (gpointer *)&self->game);
	}
	for (i = 0; i < self->addons->len; i++) {
		Addon *addon;

		addon = (Addon *)g_ptr_array_index(self->addons, i);
		if (addon->api != NULL)
			lf_script_api_set_game(addon->api, game);
	}
}

LfUiManager *
lf_ui_addon_host_get_manager(LfUiAddonHost *self)
{
	g_return_val_if_fail(LF_IS_UI_ADDON_HOST(self), NULL);

	return self->ui;
}

LfUiAddonHost *
lf_ui_addon_host_from_manager(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	return (LfUiAddonHost *)g_object_get_data(G_OBJECT(ui), HOST_MANAGER_KEY);
}

/* shutdown: account variables reach the disk even without an unload */
static gboolean
on_shutdown(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;

	(void)event;
	if (!lf_ui_addon_host_write_account_variables(LF_UI_ADDON_HOST(user_data), NULL, &error))
		g_message("ui addons: account variables not written: %s", error->message);
	return FALSE;
}

/* new-game: a new character starts without character variables */
static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_ui_addon_host_clear_character_variables(LF_UI_ADDON_HOST(user_data));
	return FALSE;
}

/* ui-frame-created: a replaced name that appears is parked at once */
static gboolean
on_frame_created(
	LfHookEvent *event,
	gpointer     user_data
){
	LfUiAddonHost *self;
	const gchar *name;

	self = LF_UI_ADDON_HOST(user_data);
	name = lf_hook_event_get_string(event, "name");
	if (name != NULL && g_hash_table_contains(self->replacements, name))
		lf_ui_addon_host_sync(self);
	return FALSE;
}

/* =========================================================================
 * GObject
 * ========================================================================= */

static void
lf_ui_addon_host_dispose(GObject *object)
{
	LfUiAddonHost *self;
	guint i;

	self = LF_UI_ADDON_HOST(object);

	/* --- addons out, account variables written, replacements home --- */
	if (self->load_order != NULL)
		lf_ui_addon_host_unload_all(self);
	if (self->replacements != NULL)
		remove_replacements(self, NULL);
	if (self->account_dirty != NULL && self->account != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_ui_addon_host_write_account_variables(self, NULL, &error))
			g_message("ui addons: account variables not written: %s", error->message);
	}

	/* --- hook handlers, own frames, the manager link --- */
	if (self->hooks != NULL && self->handler_ids != NULL) {
		for (i = 0; i < self->handler_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->handler_ids, guint, i));
		g_array_set_size(self->handler_ids, 0);
	}
	if (self->ui != NULL) {
		lf_ui_manager_destroy_owner(self->ui, HOST_OWNER);
		if (g_object_get_data(G_OBJECT(self->ui), HOST_MANAGER_KEY) == self)
			g_object_set_data(G_OBJECT(self->ui), HOST_MANAGER_KEY, NULL);
		g_object_remove_weak_pointer(G_OBJECT(self->ui), (gpointer *)&self->ui);
		self->ui = NULL;
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->game != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
		self->game = NULL;
	}
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_ui_addon_host_parent_class)->dispose(object);
}

static void
lf_ui_addon_host_finalize(GObject *object)
{
	LfUiAddonHost *self;

	self = LF_UI_ADDON_HOST(object);
	g_ptr_array_unref(self->search_paths);
	g_free(self->account_dir);
	g_ptr_array_unref(self->config_disabled);
	g_hash_table_unref(self->user_disabled);
	g_hash_table_unref(self->by_id);
	g_ptr_array_unref(self->addons);
	g_ptr_array_unref(self->load_order);
	g_ptr_array_unref(self->failures);
	g_hash_table_unref(self->templates);
	g_hash_table_unref(self->template_owners);
	g_hash_table_unref(self->account);
	g_hash_table_unref(self->account_read);
	g_hash_table_unref(self->account_dirty);
	g_hash_table_unref(self->character);
	g_hash_table_unref(self->replacements);
	g_hash_table_unref(self->bindings);
	g_hash_table_unref(self->script_owners);
	g_array_unref(self->handler_ids);

	G_OBJECT_CLASS(lf_ui_addon_host_parent_class)->finalize(object);
}

static void
lf_ui_addon_host_class_init(LfUiAddonHostClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_ui_addon_host_dispose;
	object_class->finalize = lf_ui_addon_host_finalize;
}

static void
lf_ui_addon_host_init(LfUiAddonHost *self)
{
	self->enabled = TRUE;
	self->search_paths = g_ptr_array_new_with_free_func(g_free);
	self->account_dir = lf_profile_build_config_path(lf_profile_get_active(), "addons");
	self->config_disabled = g_ptr_array_new_with_free_func(g_free);
	self->user_disabled = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->addons = g_ptr_array_new_with_free_func(addon_free);
	self->by_id = g_hash_table_new(g_str_hash, g_str_equal);
	self->load_order = g_ptr_array_new_with_free_func(g_free);
	self->failures = g_ptr_array_new_with_free_func((GDestroyNotify)g_error_free);
	self->templates = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                        (GDestroyNotify)lf_ui_spec_free);
	self->template_owners = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->account = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)g_hash_table_unref);
	self->account_read = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->account_dirty = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->character = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                        (GDestroyNotify)g_hash_table_unref);
	self->replacements = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                           replacement_free);
	self->bindings = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, binding_free);
	self->script_owners = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, weak_ref_free);
	self->handler_ids = g_array_new(FALSE, FALSE, sizeof(guint));
}

LfUiAddonHost *
lf_ui_addon_host_new(
	LfUiManager *ui,
	LfConfig    *config,
	LfHookBus   *hooks
){
	LfUiAddonHost *self;
	guint id;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfUiAddonHost *)g_object_new(LF_TYPE_UI_ADDON_HOST, NULL);
	self->ui = ui;
	g_object_add_weak_pointer(G_OBJECT(ui), (gpointer *)&self->ui);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	read_config(self);
	g_object_set_data(G_OBJECT(ui), HOST_MANAGER_KEY, self);

	/* --- frames and hook handlers of the host itself --- */
	create_driver(self);
	id = lf_hook_bus_connect_full(hooks, LF_HOOK_INPUT_ACTION, HOST_OWNER, on_input_action, self,
	                              NULL, LF_HOOK_PRIORITY_EARLY);
	g_array_append_val(self->handler_ids, id);
	id = lf_hook_bus_connect_full(hooks, LF_HOOK_SHUTDOWN, HOST_OWNER, on_shutdown, self, NULL,
	                              LF_HOOK_PRIORITY_DEFAULT);
	g_array_append_val(self->handler_ids, id);
	id = lf_hook_bus_connect_full(hooks, LF_HOOK_NEW_GAME, HOST_OWNER, on_new_game, self, NULL,
	                              LF_HOOK_PRIORITY_EARLY);
	g_array_append_val(self->handler_ids, id);
	id = lf_hook_bus_connect_full(hooks, LF_HOOK_UI_FRAME_CREATED, HOST_OWNER, on_frame_created,
	                              self, NULL, LF_HOOK_PRIORITY_LATE);
	g_array_append_val(self->handler_ids, id);
	return self;
}
